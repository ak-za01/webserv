# HTTP responses — execution, CGI, sessions, and sending

Reviewed against the current source on 2026-12-04. Read after
[configuration](CONFIG_ARCHITECTURE_README.md) and
[request parsing](HTTP_REQUEST_MESSAGE_PARSER.md). The [root README](../README.md)
contains startup commands and the overall project introduction.

## Explain it in 30 seconds

“Once parsing finishes, `Execution` selects the local server and longest matching
location, validates the request against those rules, and prepares `HttpResponse`.
The builder serializes status and headers into `response.responc`. Inline bodies
are appended there; file descriptors are streamed separately by the poll loop.
CGI waits on pipes in that same event loop. Once all output is sent, the client
is reused or closed and its resources are released.”

## Follow these functions

| Source | Functions to locate |
| --- | --- |
| [Exec_Rsp.cpp](../src/Execution/Exec_Rsp.cpp) | `ft_handle_resource()`, GET/POST/DELETE handlers, redirects, errors, `/session`. |
| [Exec_Cgi.cpp](../src/Execution/Exec_Cgi.cpp) | `ft_handle_cgi()`, environment/argv preparation, `ft_cgi_child()`, `ft_cgi_finish()`. |
| [response.cpp](../src/http/response.cpp) | `HttpResponseBuilder::build()`, status table, field validation and framing. |
| [server.cpp](../src/core/server.cpp) | READ/WRITE/WAIT handling, CGI pipe readiness, partial sends, cleanup. |
| [session.cpp](../src/http/session.cpp) | Creation, lookup, inactivity expiration, deletion, periodic cleanup. |

## Dispatch order matters

```mermaid
flowchart TD
    Request["Completed HttpRequest"] --> Server["Select server by localHost/localPort"]
    Server --> Path["Normalize decoded path"]
    Path --> Location["Longest location match at path boundary"]
    Location --> Checks["Exact location body limit, then allowed methods"]
    Checks --> Redirect{"Configured return?"}
    Redirect -->|yes| Response["HttpResponse"]
    Redirect -->|no| Session{"GET /session?"}
    Session -->|yes| Response
    Session -->|no| Root["Check root; resolve filesystem suffix; select CGI extension"]
    Root --> Method{"Method"}
    Method --> Get["GET: file, directory, or CGI"]
    Method --> Post["POST: CGI, echo, or upload"]
    Method --> Delete["DELETE: regular file"]
    Get --> Response
    Post --> Response
    Delete --> Response
    Response --> Build["builder.build: populate rsp.responc"]
    Build --> Send["POLLOUT: serialize bytes first, then any file payload"]
```

`Execution(Client&)` references `client.parsed_req`, closes an old response file
if necessary, and clears response fields/cookies. `ft_handle_resource()` follows
the order above. Failures return immediately. A location body-size failure gives
413 before the method check; a disallowed method gives 405 with `Allow`.
Configured redirects precede `/session`, and `/session` precedes filesystem checks.

Server selection uses the accepting listener, not Host-based virtual hosting.
Path normalization resolves URL dot segments before routing. Filesystem paths
join the selected root with the suffix after the location prefix. The runtime
uses `stat()`/`open()` checks; missing components normally map to 404, permission
failures to 403, and other failures to 500. Do not describe URL normalization as
a complete filesystem sandbox.

## Resource handlers

| Handler / case | Current result |
| --- | --- |
| GET regular file | 200, MIME type, file size, and open `body_fd`; body is streamed later. |
| GET directory without trailing `/` | 301 to the encoded path plus `/`, preserving the query string. |
| GET directory with an available regular index | Serve it, or execute it if its extension maps to CGI. |
| No usable index, autoindex on | Generate inline HTML listing with HTML-escaped labels and URL-encoded links. |
| No usable index, autoindex off | 404 if an index was configured; otherwise 403. |
| POST with a CGI mapping | Run the interpreter; upload handling does not run. |
| Other POST, uploads disabled | 200 echo of request body as `application/octet-stream`, using `swap()`. |
| Upload POST with multipart/form-data | 415; this upload path accepts a raw body, not multipart parsing. |
| Upload POST with no filename | 400 for a trailing slash or the location path itself. |
| Upload POST to a new filename | Write raw bytes under `upload_store`; 201 with encoded Location and an empty body. |
| Upload POST to an existing filename | 409 through `O_CREAT | O_EXCL`; no overwrite. |
| DELETE regular file | Remove it; return 204. Directories/non-regular targets are rejected. |
| Configured redirect | 301/302, configured Location, empty body. |

Uploads check parent paths, write until the body is consumed, and remove a partial
file on write/close failure. DELETE uses the resolved root path; it does not
require `upload_enable`. Method permissions still apply to both operations.

The CGI POST path deliberately allows a missing final script file after checking
its parent path, for the provided tester. GET CGI still requires an existing
regular target. This is a code-specific exception, not general CGI behavior.

### Error responses

`Execution::ft_handle_error()` first tries the selected server's custom error
page via `ft_error_1()`. It preserves the original error status if that file is
unusable, then falls back to generated HTML via `ft_error_2()`. A 405 includes
the location's allowed methods. Its HEAD error path suppresses the body, but
HEAD is not an allowed configured method or a fully supported success handler.

Parser/transport errors and CGI failures use `ft_handle_error_3()` with generated
HTML, not the server's custom error-page lookup. Parser errors and CGI pipe/
timeout failures go through `sk_generate_error()` and WRITE_THEN_CLOSE. A CGI
output-validation error detected at normal completion becomes a response in the
ordinary WRITE path.

## Response data and serialization

| Member | Meaning |
| --- | --- |
| `status_code` | Intended status; unknown entries in the builder's table become 500. |
| `headers` | Ordinary fields in a string map. |
| `set_cookies` | Vector permitting multiple separate Set-Cookie fields. |
| `body` | Inline bytes before serialization. |
| `body_fd` | `-1` for inline mode; otherwise an open file owned by the response/send lifecycle. |
| `body_size` | Inline byte count or advertised file size. |
| `responc` | Serialized status/headers, plus inline body if present; spelling matches the source. |

`build(HttpResponse&)` now returns **void**. It mutates `response.responc`:

1. Clear previous serialized output; normalize unknown statuses to 500; append
   `HTTP/1.1 <code> <phrase>\r\n`. Numeric formatting uses the classic locale.
2. Remove every case variant of Transfer-Encoding.
3. For 204, clear the body, close any body descriptor, set fd to -1 and size to
   zero, and remove Content-Length.
4. Otherwise, calculate inline size from `body.size()` or retain the file size.
   Remove all Content-Length variants and insert one authoritative length.
5. Serialize valid ordinary headers. Invalid names/values are skipped; controls
   other than HTAB, and DEL, are invalid in values.
6. Serialize each valid `set_cookies` value on its own Set-Cookie line.
7. Append the final CRLF. In inline mode, append `body` and release its storage.

The current table includes 200/201/202/204, 301/302/303/307, common 4xx errors,
and 500–505. The exact table is at the start of `response.cpp`. An accepted
CGI status still must be in that table to survive serialization unchanged.

**Differences from the old docs:** there is no `set_cookie()` helper; callers
populate `set_cookies`. The builder no longer inlines small files. A
`read_body_fd()` helper remains in the source but `build()` does not call it.
Building again is not a replay operation: the first inline build has consumed
`body`. Keep the serialized `responc` and an offset for retries instead.
`HttpResponse` itself has no initializing constructor; normal client/execution
setup initializes its numeric fields before use.

## Sending and ownership in the poll loop

There is one `poll()` loop for listeners, clients, and CGI pipes. Socket/pipe
I/O follows readiness events; regular disk files are read/written directly.
Each client has these application states, separate from the parser states:

| State | Meaning |
| --- | --- |
| READ | Accumulate/parse a request. |
| WAIT | CGI running; its pipe descriptors are monitored while client events are disabled. |
| WRITE | Send a prepared response, then reset for reuse. |
| WRITE_THEN_CLOSE | Send an error response, then remove the connection. |

On POLLOUT, send at most 64 KiB of `rsp.responc` starting at `tw_bytes` and advance
by the actual successful count. For file mode, finish those header bytes first,
then read up to 64 KiB bounded by `fd_bytes_left`. Keep unsent file bytes in
`response_buffer`; only read another block once that buffer is empty.

After file bytes have been sent, close `body_fd` and set it to -1. Completion
requires the serialized output to be sent, no open body fd, and an empty file
buffer. Ordinary WRITE then resets the parser and counters, releases serialized
storage, and preserves pending request bytes. WRITE_THEN_CLOSE removes the client.
The current normal WRITE path does not inspect `Connection: close`; reuse is
controlled by client state and connection events.

On connection removal, close the socket, response fd, and CGI pipes; kill an
unreaped child and queue its PID for non-blocking reaping. Socket/pipe errors and
timeouts also reach cleanup. A negative `send()` currently closes the client;
do not claim a separate EAGAIN retry branch exists.

## CGI: request body in, response bytes out

1. `ft_init_cgi_var()` maps the final filesystem extension to an interpreter.
   `ft_cgi_handle_path()` checks the absolute interpreter is regular and executable.
2. Build environment strings and stable C-string pointer arrays ending in NULL.
   `argv` is the interpreter followed by `./<script filename>`.
3. Create stdin/stdout pipes and `fork()`. The child closes unused ends, uses
   `dup2()`, changes to the script directory, then calls `execve()`.
4. The parent closes its unused ends, saves the PID/descriptors in `CgiState`,
   and puts the client in WAIT. `sk_add_pipes()` makes its pipe ends non-blocking
   and close-on-exec and adds them to the existing poll set.
5. Write decoded request-body bytes incrementally to CGI stdin. Close stdin
   when finished so the program sees EOF. Read stdout into `raw_output` while
   other clients continue being served.
6. Check `waitpid(..., WNOHANG)` and stdout EOF. Only after both child reaping
   and output EOF does `ft_cgi_finish()` interpret the collected CGI response.

Key environment values: `REQUEST_METHOD`, raw `QUERY_STRING`, `SCRIPT_NAME`,
`REQUEST_URI`, `PATH_INFO`, `SERVER_PROTOCOL`, listener `SERVER_PORT`, and
`REMOTE_ADDR`. `SERVER_NAME` uses Host when nonempty, otherwise the config host.
`CONTENT_LENGTH` is the decoded body size when a body/framing header is present;
`CONTENT_TYPE` comes from the request header. Permitted other headers become
`HTTP_*` names; framing, hop-by-hop, authorization, proxy-related, and
Connection-nominated headers are filtered.

| Guard | Current value / outcome |
| --- | --- |
| CGI duration | 120 seconds; timeout produces 504. |
| Accumulated stdout | 128 MiB maximum; pipe/output failure produces 502. |
| CGI header section | 16 KiB maximum checked at completion. |
| Exit/output | Nonzero child status, empty output, or malformed response produces 502. |

`ft_cgi_finish()` accepts CRLF-CRLF or LF-LF as the header/body separator. Status
is optional (default 200); an explicit Status must be 200–599. Duplicate Status,
Location, or Content-Type is rejected. Multiple Set-Cookie fields are preserved
in the vector. CGI Transfer-Encoding is rejected; CGI Content-Length and
hop-by-hop fields are discarded so the builder determines final framing.

Without explicit Status, an HTTP(S) Location with an empty body becomes 302;
a local redirect in that form is rejected. Nonempty bodies require Content-Type.
204/205/304 are treated as bodyless by the CGI validator, but 205/304 are not in
the serializer's status table and would become 500. This is a current boundary,
not support for all HTTP statuses. CGI output is buffered in memory, not streamed
directly to the client as it arrives.

## Session bonus: current flow

The special endpoint is `GET /session`, after location limit/method checks.
It can match the normal `/` location; it does not need a dedicated config block.

- `ft_check_existe()` splits the combined Cookie header on `;`, trims pairs, and
  looks for the case-sensitive name **Session**. It is no longer `session_id`.
- `findSession()` looks up the ID, expires it after 30 minutes of inactivity, or
  refreshes its `last_activity` and returns it.
- A missing/expired session creates a 32-character hexadecimal ID using
  `std::rand()`, with collision checks in `ss_total`. It starts with zero visits.
- Exact query `reset=1` deletes a found session and creates a replacement.
- The endpoint increments visits and returns JSON with `session_id` and `visits`,
  plus `Cache-Control: no-store`. New sessions add `Session=<id>; Path=/` to
  `rsp.set_cookies`. This code does not add HttpOnly/Secure/SameSite attributes.
- The event loop calls `cleanSession()` every 60 seconds. Sessions live only in
  this process's map; there is no persistence across restarts.

## Questions to rehearse

- **Builder versus execution versus sender?** Execution decides the resource and
  status; builder formats HTTP; the poll loop tracks transport progress and fds.
- **Why two response body modes?** Generated content fits in a string; files can
  be sent in bounded blocks without loading the entire file into that string.
- **Why remove supplied framing fields?** Exactly one computed Content-Length
  describes the bytes this serializer will send; it does not encode chunked output.
- **Why a cookie vector?** A map cannot retain several values for one exact key,
  and CGI can legitimately return several Set-Cookie lines.
- **Why poll CGI stdin and stdout together?** The child can produce output while
  still consuming input; the parent must make progress on both without blocking
  every other client.
- **Why wait for both exit and EOF?** Child termination alone does not mean all
  buffered pipe output has been collected.
- **Who owns the file descriptor?** A successful file handler transfers it into
  `rsp.body_fd`; the send/cleanup lifecycle closes it. The 204 builder also closes
  an attached descriptor when removing its body.

## Quick walkthrough before the evaluation

With the server already running using `default.conf`, these requests illustrate
the paths above without changing uploaded files:

```sh
curl -i http://127.0.0.1:8080/
curl -i http://127.0.0.1:8080/uploads
curl -i http://127.0.0.1:8080/old-page
curl -i http://127.0.0.1:8080/cgi-bin/hello.py
curl -i --data-binary 'hello' http://127.0.0.1:9090/post_body
curl -i -c /tmp/webserv-session.cookies http://127.0.0.1:8080/session
curl -i -b /tmp/webserv-session.cookies http://127.0.0.1:8080/session
```

Explain which location wins, which handler runs, whether the body is inline or
file-backed, and which event-loop state follows. These are suggested manual
checks, not a claim that they were run during this documentation review. The
old test targets and test-count reports have been removed from these notes
because the current Makefile no longer provides those suites.
