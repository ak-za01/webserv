# HTTP response generation: current flow

This document describes the current `HttpResponseBuilder`, including its
limitations. It does not describe a completed socket sender or routing layer.

Implementation:

- [`inc/http/response.hpp`](../inc/http/response.hpp): response data and builder API.
- [`src/http/response.cpp`](../src/http/response.cpp): status lookup and serialization.
- [`main.cpp`](../main.cpp): six printable examples, not assertion-based tests.
- [`tests/http_response_test.cpp`](../tests/http_response_test.cpp): automated checks.

## Data passed to the builder

| Member | Current meaning |
| --- | --- |
| `status_code` | Intended response status; unmapped values become 500. |
| `headers` | Caller-provided fields in a case-sensitive `std::map`. |
| `body` | Inline payload bytes; can contain NUL and other binary bytes. |
| `body_fd` | `-1` selects inline mode; any other value selects file mode. |
| `body_size` | File length supplied by the caller; overwritten with `body.size()` in inline mode. |

`HttpResponse` has no constructor initializing its numeric members. Always set
`status_code`, `body_fd`, and `body_size` before calling `build()`. The tests do so;
they do not read intentionally uninitialized data.

```cpp
HttpResponse response;
response.status_code = 200;
response.headers["Content-Type"] = "text/plain";
response.body = "hello";
response.body_fd = -1;
response.body_size = response.body.size();

HttpResponseBuilder builder;
std::string output = builder.build(response);
```

This produces the following bytes (escape sequences shown explicitly):

```text
HTTP/1.1 200 OK\r\n
Content-Length: 5\r\n
Content-Type: text/plain\r\n
\r\n
hello
```

Header order follows `std::map` ordering; consumers must not depend on that order.
The builder adds no extra newline after the payload.

## Actual build sequence

```mermaid
flowchart TD
    A[Caller initializes HttpResponse] --> B[build takes a mutable reference]
    B --> C{Status in lookup table?}
    C -->|no| D[Change status_code to 500]
    C -->|yes| E[Append HTTP/1.1 status line and CRLF]
    D --> E
    E --> RemoveTE["Erase all Transfer-Encoding spellings"]
    RemoveTE --> F{Status is 204?}
    F -->|yes| G["Clear body, set fd to -1 and size to 0<br/>Erase all Content-Length spellings"]
    F -->|no| Source{"body_fd equals -1?"}
    Source -->|yes| Size["Set body_size to body.size()"]
    Source -->|no| H["Erase all Content-Length spellings<br/>Insert one Content-Length from body_size"]
    Size --> H
    G --> I["For each header: validate name and value<br/>Append valid fields; skip invalid fields"]
    H --> I
    I --> J[Append final empty line]
    J --> K{body_fd equals -1?}
    K -->|yes| L[Append inline body]
    K -->|no| M[Return headers only]
    L --> N[Return string]
    M --> N
```

The status table contains 200, 201, 204, 301, 302, 400, 403, 404, 405, 413,
500, 501, and 505. Every other code becomes 500, including otherwise valid HTTP
codes such as 202 or 304. This is a project policy, not a requirement of RFC 7230.
The tests distinguish that policy from the RFC's message-format requirements.

The stream uses `std::locale::classic()` so numeric output has no locale-specific
grouping. The call mutates `response`: it can replace `status_code`, erase all
Transfer-Encoding and Content-Length variants, insert one Content-Length,
recalculate the inline size, and clear the body metadata for 204. Repeated builds of the
same already-normalized object are stable with the tested inputs. The builder's
status table does not accumulate request-specific headers or payloads.

## Inline and file bodies

For inline responses, the returned string includes the entire payload.
The builder sets `body_size = body.size()` before generating Content-Length,
so stale caller-supplied sizes are corrected automatically.
Content-Length counts bytes, not characters. For example, UTF-8 text can contain
more bytes than displayed characters.

For file responses, set `body_fd` to the descriptor and `body_size` to the number
of bytes that will be sent. The builder returns only the status line and headers.
It does not read, validate, seek, send, or close the descriptor, and ignores any
nonempty inline `body`. Descriptor 42 in tests is a sentinel; those tests do not
prove that real file reads work or that a file contains the advertised length.

For 204, no body is returned and `body_fd` becomes `-1`. This assignment does not
close a previously supplied descriptor. The caller must retain responsibility
for closing its file resources; do not lose the only reference to an open file
by passing it into a response that will be normalized to 204.

## Header cleanup and validation

`erase_header()` scans the map and compares lowercased names. It safely removes
all casing variants of a field, including multiple entries in the same map.
Every response loses Transfer-Encoding. Non-204 responses receive one freshly
generated Content-Length; 204 responses receive neither framing header.

Before serializing each field, `valid_header_name()` checks for a nonempty token
name and `valid_header_value()` rejects CR, LF, control bytes other than HTAB,
and DEL. Invalid fields are silently omitted from the output; they remain in
`response.headers` unless removed by the framing cleanup. The builder does not
change the status to 500 when it skips a field.

This is a fixed-length serializer: supply payload bytes, not already chunked or
otherwise transfer-encoded bytes. Removing Transfer-Encoding does not decode
the body. A syntactically valid field can still have an inappropriate value for
its application purpose; routing/CGI code must validate those semantics.

## Integration with the rest of the server

The intended next steps outside this builder are:

1. Routing/response handling decides the status, application headers, and body
   source. Parser errors become responses through this layer; the builder does
   not inspect an `HttpParser` or a request.
2. Initialize all response members and call `build()` once.
3. Dev 1 queues the returned bytes and tracks an offset for partial `send()`
   results. Send only when the event loop reports socket write readiness.
4. In file mode, finish sending the headers, then send exactly `body_size` file
   bytes in order, retaining file/send progress between events.
5. Finish one response before the next queued response. Apply the connection
   policy and release file resources when done or when the client disconnects.

The builder does not create default error pages, choose MIME types, perform
redirect routing, run CGI, enforce allowed methods, or decide keep-alive.
It preserves caller headers such as Location, Allow, Content-Type, and
Connection. CGI headers must not be copied blindly without validation and a
clear choice of framing.

## RFC 7230 references and test boundaries

| Reference | What the response tests check |
| --- | --- |
| [Section 3](https://www.rfc-editor.org/rfc/rfc7230.html#section-3) | CRLF framing and separation of headers from arbitrary payload bytes. |
| [Section 3.1.2](https://www.rfc-editor.org/rfc/rfc7230.html#section-3.1.2) | HTTP version, three-digit status, spaces, reason phrase syntax. Exact phrase wording is a project check. |
| [Sections 3.2 and 3.2.4](https://www.rfc-editor.org/rfc/rfc7230.html#section-3.2) | Case-insensitive field identity, valid names/values, no generated line folding or injected lines. |
| [Section 3.3.1](https://www.rfc-editor.org/rfc/rfc7230.html#section-3.3.1) | Transfer-Encoding restrictions, particularly for 204. |
| [Sections 3.3.2 and 3.3.3](https://www.rfc-editor.org/rfc/rfc7230.html#section-3.3.2) | Decimal Content-Length, byte counts, no conflicting framing, and bodyless 204 responses. |
| [Section 9.4](https://www.rfc-editor.org/rfc/rfc7230.html#section-9.4) | Header text cannot create additional headers or responses. |

This fixed-length builder has no request-method parameter and no chunk encoder.
HEAD, CONNECT, upgrades, streaming chunked responses, and true 1xx/304 responses
are not claimed as implemented or covered. Unsupported statuses are tested as
500 fallback, not falsely treated as successful 1xx/304 support. Date-header and
application/status semantics belong to additional specifications and integration
work, not this RFC 7230 serializer test pass.

## Verified results and fixed regressions

Run on 2026-11-14:

| Command | Result |
| --- | --- |
| `make` | Pass with `-Wall -Wextra -Werror -std=c++98`. |
| `make test` | 22,620 checks; **zero failures**. |
| `make test-sanitize` | 22,620 checks; zero failures; no sanitizer diagnostics. |
| `make test-parser` | 1,027,786 checks; zero failures. |
| `make test-parser-sanitize` | 1,027,786 checks; zero failures; no sanitizer diagnostics. |

The test expectations are unchanged. All 237 previously failing assertions now
pass with the updated response implementation.

Basic supported statuses, canonical 204 handling, consistent inline/file inputs,
2 MiB binary content, 20,000 generated responses, and boundaries across 1,000
concatenated responses pass. These are in-memory checks, not live network tests.

| Previous failure group | Checks now passing | Current behavior |
| --- | ---: | --- |
| Inline size mismatch | 5 | Derive inline length from `body.size()`. |
| Content-Length casing and duplicates | 7 | Erase all variants before inserting one length or handling 204. |
| Transfer-Encoding conflicts | 7 | Remove all variants for inline, file, and 204 responses. |
| Header syntax and injection | 217 | Skip invalid fields during serialization. |
| Numeric locale | 1 | Format with the classic C++ locale. |

The remaining integration boundaries are real file reads, partial socket writes,
connection lifetime, descriptor ownership, and application-specific headers.
The map still cannot represent repeated identical keys such as multiple
Set-Cookie fields, and ordinary fields other than the two framing headers are
not deduplicated case-insensitively. The byte-validation tests run with the
default C character locale: `std::isalnum` and `std::tolower` remain dependent
on that locale, independently of the stream's numeric locale.
