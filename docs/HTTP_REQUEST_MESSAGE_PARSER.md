# HTTP Request Parser Architecture

## Overview

This module is responsible for transforming a raw HTTP request message received from a socket into a fully parsed `HttpRequest` object.

The parser is designed for the **42 Webserv** project and follows a **state-machine architecture**.  
It supports:

- request line parsing
- header parsing
- `Host` validation
- `Content-Length` body parsing
- `Transfer-Encoding: chunked` body parsing
- incremental parsing across multiple `recv()` calls
- parser-level error handling with HTTP-oriented error codes

The parser does **not** own the socket buffer.  
It receives the accumulated buffer from the connection layer, consumes only the bytes that belong to the current request, and leaves the rest untouched.

---

## Main Idea

The parser works as an **incremental finite-state machine**.

Each client connection owns one `HttpParser`.

The parser receives:

```cpp
void HttpParser::parse(std::string& buffer);
```

## Request line and headers

```mermaid
flowchart TD
    Connection["Connection / recv()<br/>Accumulate bytes into external std::string buffer"]
    Connection --> Parse["HttpParser::parse()"] --> State{"Current state"}
    State -->|REQUEST_LINE| Line["parse_request_line()<br/>method, target, version"]
    Line -->|need more data| Wait["Return and wait for more data"]
    Line -->|error| Error["ERROR"]
    Line -->|success| Headers["HEADERS"]
    State -->|HEADERS| Headers
    Headers --> ParseHeaders["parse_headers()<br/>Read each header line<br/>Validate names/values<br/>Store headers<br/>Validate Host"]
    ParseHeaders -->|need more data| Wait
    ParseHeaders -->|error| Error
    ParseHeaders -->|success| Framing["determine_body_framing()"]
    Framing -->|chunked| Chunk["CHUNK_SIZE"]
    Framing -->|positive length| Body["BODY_CONTENT_LENGTH"]
    Framing -->|no framing or zero length| Complete["COMPLETE"]
    State -->|BODY_CONTENT_LENGTH| Body
    State -->|CHUNK_SIZE / CHUNK_DATA / CHUNK_TRAILERS| Resume["Resume current chunk state"]
```

## Content-Length body

```mermaid
flowchart TD
    Body["BODY_CONTENT_LENGTH"] --> Parse["parse_body()<br/>Read body bytes<br/>Append incrementally<br/>Stop at content_length"]
    Parse -->|need more data| Wait["Return and wait for more data"]
    Parse -->|error| Error["ERROR"]
    Parse -->|done| Complete["COMPLETE"]
```

## Chunked body

```mermaid
flowchart TD
    Size["CHUNK_SIZE"] --> ParseSize["parse_chunk_size()<br/>Read hex chunk size"]
    ParseSize -->|need more data| Wait["Return and wait for more data"]
    ParseSize -->|error| Error["ERROR"]
    ParseSize -->|size greater than zero| Data["CHUNK_DATA"]
    Data --> ParseData["parse_chunk_data()<br/>Read chunk payload<br/>Append to body<br/>Expect trailing CRLF"]
    ParseData -->|need more data| Wait
    ParseData -->|error| Error
    ParseData -->|success| Size
    ParseSize -->|size is zero| Trailers["CHUNK_TRAILERS"]
    Trailers --> ParseTrailers["parse_chunk_trailers()<br/>Validate and discard trailer lines<br/>Stop at empty line"]
    ParseTrailers -->|need more data| Wait
    ParseTrailers -->|error| Error
    ParseTrailers -->|success| Complete["COMPLETE"]
```

## Error path

```mermaid
flowchart TD
    Parse["Any parse_* function"] --> SetError["set_error(code)<br/>error_code = code<br/>state = ERROR"]
    SetError --> Caller["Caller stops parsing"]
    Caller --> Response["Response layer builds matching HTTP error reply"]
```

## Current validation and consumption rules

The implementation checked on 2026-11-14 has these behaviors:

- Request-line parsing first validates the `HTTP/digit.digit` syntax. Malformed
  or empty versions produce 400; syntactically valid versions other than
  `HTTP/1.1` produce 505. Method names must be nonempty tokens, and targets must
  start with `/` and contain no spaces or control bytes. The first `?` separates
  `path` from `queryString`; neither is percent-decoded here.
- Header names are validated and stored in lowercase; values have surrounding
  spaces/tabs trimmed. A duplicate Host is rejected. Other repeated fields are
  comma-joined. Exactly one Host field is required, though its value may be empty.
- Bracketed host literals are extracted without brackets. Their current check
  accepts only a nonempty sequence of hex digits, colons, and dots; it does not
  validate full IPv6 structure. Ports are checked for decimal characters, with
  no numeric range check; an empty port is accepted.
- Content-Length values must be decimal, fit in `size_t`, and agree across all
  duplicate/comma-separated values. A size above `max_body_size` produces 413
  before reading body bytes. Zero length completes immediately.
- Transfer-Encoding accepts only one `chunked` coding, case-insensitively after
  trimming. Other coding lists and requests containing both framing headers
  produce 400. With neither framing header, the request completes after headers.
- Chunk sizes are checked for hexadecimal syntax and overflow. Text after the
  first semicolon is ignored rather than validated as extension syntax. Chunk
  data is appended incrementally, with the body limit checked before each
  append. The trailing CRLF can arrive in a later receive.

`URI_TOO_LONG`, `HEADER_TOO_LARGE`, and `NOT_IMPLEMENTED` are declared error
codes but are not currently emitted by the parser. Request-line, header,
chunk-extension, and trailer byte/count limits are not implemented here.

## Trailer handling and the next request

The zero chunk ends body data, but does not complete the request until the final
empty line has been consumed. `parse_chunk_trailers()` checks each complete
nonempty line for a colon, a valid field name, and a valid field value, then
erases it from the connection buffer. Malformed lines produce 400.

Trailer fields are not stored, merged into `request.headers`, or appended to
`request.body`. `HttpRequest` has no trailer map. No name-based blacklist or
matching against the initial Trailer header is applied: even syntactically valid
Host, Content-Length, and Transfer-Encoding trailers are discarded without
changing the original host or body framing.

```mermaid
flowchart TD
    Zero["Zero chunk consumed"] --> Trailers["CHUNK_TRAILERS"]
    Trailers --> Line{"Complete CRLF line available?"}
    Line -->|no| Wait["Return; keep incomplete bytes for next recv"]
    Line -->|yes| Empty{"Empty line?"}
    Empty -->|no| Valid{"Valid name, colon, and value?"}
    Valid -->|no| Error["ERROR 400"]
    Valid -->|yes| Discard["Erase trailer line; store nothing"] --> Line
    Empty -->|yes| Complete["Consume final CRLF; COMPLETE"]
    Complete --> Remaining["Leave subsequent request bytes in caller buffer"]
```

The caller handles the completed request, then calls `reset()` before parsing
the next one. Reset clears request/state/error/body counters and preserves the
configured body limit; it does not clear the caller's buffer. Copy any request
data that must outlive reset. On malformed or truncated input, connection error
handling and timeouts belong to the socket layer.

## Verification and response handoff

`make test-parser` and `make test-parser-sanitize` each pass 1,027,786 checks
with zero failures on 2026-11-14; no sanitizer diagnostics were reported. See
[request test coverage](../tests/HTTP_REQUEST_TESTS.md) for fragmented-input,
trailer, reset, and pipelining cases.

The parser does not serialize replies. Routing/error handling fills `HttpResponse`
and passes it to `HttpResponseBuilder`. The updated builder corrects inline
lengths, removes conflicting framing headers case-insensitively, skips malformed
output headers, and formats numbers with the classic locale. See
[response generation](HTTP_RESPONSE_GENERATION.md) for its Mermaid flow, file
handoff, and passing response tests.
