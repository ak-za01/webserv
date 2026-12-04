# HTTP requests — parser and connection workflow

Reviewed against the current source on 2026-12-04. Read after
[configuration](CONFIG_ARCHITECTURE_README.md) and before
[response execution](HTTP_RESPONSE_GENERATION.md). Build/run instructions remain
in the [root README](../README.md).

## Explain it in 30 seconds

“TCP gives us bytes, not complete requests. Each client has an input buffer and
its own `HttpParser`. The parser keeps a state and counters across receives,
consumes only the current request, validates framing, and decodes its body. The
event loop distinguishes incomplete input, a complete request, and an error. It
then transfers the request to `Execution`, which handles routing and resources.”

## Files and ownership

| Source | Important functions or data |
| --- | --- |
| [http.hpp](../inc/http/http.hpp) | `HttpRequest`, parser states, counters, public API. |
| [http.cpp](../src/http/http.cpp) | `parse()` and the request-line/header/body/chunk state handlers. |
| [http_helper.cpp](../src/http/http_helper.cpp) | Validation, decoding, body framing, `reset()`, `transfer_request()`. |
| [server.cpp](../src/core/server.cpp) | `add_client()`, READ handling, parser-error handling, response completion. |
| [server.hpp](../inc/core/server.hpp) | `Client`, READ/WRITE/WRITE_THEN_CLOSE/WAIT, buffer sizes and timeouts. |

The connection owns `request_buffer`; the parser owns its partially built
request. `parse(std::string&)` erases consumed bytes from the caller's buffer.
The parser never calls `recv()`, `send()`, opens a file, or selects a location.

## From poll to a complete request

1. `add_client()` accepts a socket, sets non-blocking and close-on-exec flags,
   records the listener's local address/port, and installs the parser body ceiling.
2. In READ state, a readable socket is received into a 64 KiB temporary buffer.
   Bytes are appended to `request_buffer`, then passed to `parser.parse()`.
3. A nonterminal parser state means wait for more bytes. A helper returning false
   can mean incomplete input or an error; `has_error()` distinguishes them.
4. On COMPLETE, `transfer_request(client.parsed_req)` transfers the body without
   copying its large string. The event loop then sets `localHost` and `localPort`
   from the listener and calls `Execution::ft_handle_resource()`.
5. On ERROR, `sk_generate_error()` creates an error response and selects
   WRITE_THEN_CLOSE. It does not treat remaining rejected bytes as another request.

`recv() == 0` with an incomplete request produces 400; an idle empty connection
is closed. The current loop closes a client on a negative socket read/write.
Its timeout constants are 30 seconds without progress outside CGI WAIT and
300 seconds for a READ cycle. These timeout paths close the connection; they do
not automatically serialize a 408 response.

## Parser state machine

```mermaid
stateDiagram-v2
    [*] --> REQUEST_LINE
    REQUEST_LINE --> HEADERS: valid complete request line
    HEADERS --> BODY_CONTENT_LENGTH: positive Content-Length
    HEADERS --> CHUNK_SIZE: Transfer-Encoding chunked
    HEADERS --> COMPLETE: no framing or zero Content-Length
    BODY_CONTENT_LENGTH --> COMPLETE: exact length received
    CHUNK_SIZE --> CHUNK_DATA: positive size fits remaining allowance
    CHUNK_DATA --> CHUNK_SIZE: payload and trailing CRLF consumed
    CHUNK_SIZE --> CHUNK_TRAILERS: zero size
    CHUNK_TRAILERS --> COMPLETE: final empty line
    REQUEST_LINE --> ERROR: invalid syntax or unsupported version
    HEADERS --> ERROR: invalid fields or framing or oversized length
    CHUNK_SIZE --> ERROR: invalid size or oversized declaration
    CHUNK_DATA --> ERROR: invalid CRLF or exceeded body allowance
    CHUNK_TRAILERS --> ERROR: malformed trailer
```

Every active state can stop for incomplete input. COMPLETE and ERROR are terminal
until reset. `parse()` loops through states while progress is possible, so one
call can consume a full request or stop midway through any part.

## Request line and decoded path

The request line is `METHOD SP TARGET SP VERSION CRLF`. Method names must be
nonempty HTTP tokens; the parser does not limit them to GET/POST/DELETE. The
selected location's allowed-method list is checked later, producing 405.

Version syntax must be `HTTP/digit.digit`. Malformed syntax produces 400; a valid
version other than HTTP/1.1 produces 505. Targets must start with `/` and contain
no raw spaces/control characters.

For `GET /files/a%20b.txt?name=x%20y HTTP/1.1`:

| Field | Stored value |
| --- | --- |
| `target` | `/files/a%20b.txt?name=x%20y` |
| `OG_path` | `/files/a%20b.txt` |
| `path` | `/files/a b.txt` |
| `queryString` | `name=x%20y` |
| `version` | `HTTP/1.1` |

`decode_path()` decodes `%HH` only in the path. Bad/incomplete escapes and decoded
control bytes, including NUL and DEL, produce 400. Query bytes and plus signs
remain unchanged. The parser does not normalize `.` and `..`; subsequently,
`Execution::ft_validate_path()` collapses empty/`.` segments, resolves `..`, and
returns 403 if it would climb above the URL root. It preserves a trailing slash.

## Headers: current behavior

`parse_headers()` waits for complete CRLF lines. It validates the field name,
rejects a line starting with space/tab (folding), trims surrounding spaces/tabs
from values, and stores lowercase names. Values reject controls other than HTAB,
and reject DEL.

| Field | What the current code does |
| --- | --- |
| Host | Required exactly once; duplicates produce 400. Splits into `host` and string `port`. |
| Cookie | Repeated fields are joined with `"; "`; retained in the header map. |
| Content-Length | Repeated fields are comma-joined, then every decimal value must agree. |
| Transfer-Encoding | Only one `chunked` coding is supported, case-insensitively. |
| Other fields, including Content-Type | Repeated fields are comma-joined. |

**Important change from the old notes:** duplicate request Content-Type is not
currently rejected. Also, `HttpRequest` no longer has a cookies map and the
parser no longer calls `parse_cookies()`. `/session` reads the combined Cookie
header in the execution layer.

Host validation has limited scope: an empty Host value is accepted; a port is
checked for decimal characters, not numeric range; bracketed literals receive
character checks rather than full IPv6 validation. The local listener endpoint
is separate from these client-supplied values.

## Selecting and reading the body

`determine_body_framing()` runs after the empty header line:

| Input | Result |
| --- | --- |
| Both Transfer-Encoding and Content-Length | 400: ambiguous framing. |
| Transfer-Encoding other than a single `chunked` | 400. |
| Valid Content-Length greater than parser allowance | 413 before body bytes are read. |
| Content-Length zero, or neither framing field | COMPLETE with no body. |
| Positive valid Content-Length | BODY_CONTENT_LENGTH. |
| Valid chunked transfer coding | CHUNK_SIZE. |

Decimal and hexadecimal conversion both check `size_t` overflow before multiplying
and adding a digit. Duplicate lengths such as `04, 4` agree; `4, 5` do not.

For a fixed-length body, `parse_body()` appends only
`min(buffer.size(), content_length - request.body.size())`. Extra bytes remain
for the next request. A fragmented body is normal, not an error.

### Chunked example and size checks

```text
5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n
```

The resulting body is `hello world`. Chunk sizes and framing CRLF are not stored.
The final zero chunk enters CHUNK_TRAILERS; completion requires the final empty
line, not merely `0\r\n`.

`parse_chunk_size()` waits for the complete size line, ignores extension text
after the first semicolon, and parses hexadecimal. Before CHUNK_DATA, it checks:

```cpp
if (request.body.size() > max_body_size)
    return set_error(CONTENT_TOO_LARGE);
if (chunk_size > max_body_size - request.body.size())
    return set_error(CONTENT_TOO_LARGE);
```

The first condition prevents unsigned underflow. With 80 bytes already received
and a 100-byte allowance, a declaration of `1e` (30 bytes) immediately produces
413 even with no chunk payload available. `14` (20 bytes) fits.

`chunk_size` is the declared size; `chunk_received` tracks this chunk's progress.
`parse_chunk_data()` keeps its defensive body-limit check before each append and
waits for the trailing CRLF, even if it arrives separately from the payload.

Trailers are checked for a colon, a valid name, and a valid value, then discarded.
They never overwrite initial headers or become body bytes. Extension/trailer
semantics and request-line/header/trailer byte-count limits are not implemented.
`URI_TOO_LONG`, `HEADER_TOO_LARGE`, and `NOT_IMPLEMENTED` are declared parser
codes but are not emitted by the current parser paths.

The parser limit is the listener-wide ceiling. The exact location limit is
checked after parsing; see [the two checks](CONFIG_ARCHITECTURE_README.md#body-limit-inheritance-and-runtime-enforcement).

## Transfer, reset, and pipelining

`transfer_request()` swaps `request.body` into a temporary, copies the remaining
request fields into the destination, then swaps the body into the destination.
This avoids a second full-body allocation. It does not itself reset parser state.

After the response has been fully sent, the loop returns an ordinary WRITE
client to READ, calls `parser.reset()`, and keeps `request_buffer`. Any already
buffered next request can then be parsed without another successful receive.
Responses are handled sequentially on that connection.

`reset()` releases body storage, assigns `HttpRequest()`, clears parser counters
and error status, and preserves `max_body_size`. The request reference returned
by `get_request()` must not be used as a saved copy across reset.

**Local port detail:** `HttpRequest` currently has no constructor. A standalone
`HttpRequest request;` does not initialize its integer `localPort`. `HttpRequest()`
value-initialization used by reset zeroes it; `Client::parsed_req` is also
value-initialized. The loop explicitly assigns the listener address/port after
request transfer, before execution. Do not repeat the old claim that every
newly declared `HttpRequest` has a constructor initializing its port.

## Questions to rehearse

- **Why a state machine?** A TCP receive can contain part of a line, a full
  request, or multiple requests; state and counters preserve progress.
- **Why is false not always an error?** It also means more input is needed;
  `state == ERROR` and `get_error_code()` identify actual rejection.
- **Why reject Content-Length with Transfer-Encoding?** There must be one
  unambiguous rule for locating the next request.
- **Why keep both chunk counters?** Declared size and received bytes differ
  during fragmented delivery; only the remainder belongs to this chunk.
- **Why check declared chunks early?** Their size is already known; waiting for
  an impossible payload wastes memory and time. Keep append checks too.
- **Who decides 404 and 405?** Execution after routing, not the syntax parser.
- **Why swap the body?** C++98 has no move semantics; swapping transfers the
  string storage instead of copying a potentially large upload.

Rehearse one split Content-Length request and one split chunked request while
pointing to the state, counters, and unconsumed buffer at each step.
