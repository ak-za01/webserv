# Webserv HTTP Components and Event Loop

This repository contains the HTTP request parser and an initial response builder.
See [HTTP response generation: current flow](HTTP_RESPONSE_GENERATION.md) for the
builder API, file-body handoff, RFC 7230 test coverage, and verified fixes. The
parser is an incremental state machine: a connection appends bytes received
from `recv()` to a buffer, and `HttpParser::parse()` consumes only the bytes
needed for the current request.

> **Implementation status:** the parser is implemented in
> [`src/http/http.cpp`](../src/http/http.cpp) and
> [`src/http/http_helper.cpp`](../src/http/http_helper.cpp). A production socket
> event loop is not present in the current source tree. The event-loop diagram
> below shows how the parser is designed to be integrated.

## Components

```mermaid
flowchart LR
    Client[HTTP client]
    Socket[Listening/client socket]
    Buffer["Per-connection input buffer<br/>std::string"]
    Parser["HttpParser<br/>one instance per connection"]
    Request["HttpRequest<br/>method, target, headers, body"]
    Response[Response handler]
    Close[Close connection]

    Client -->|TCP bytes| Socket
    Socket -->|recv()| Buffer
    Buffer --> Parser
    Parser -->|COMPLETE| Request
    Request --> Response
    Parser -->|ERROR + error code| Response
    Response -->|send()| Socket
    Response --> Close
```

`HttpParser` does not own the socket or the input buffer. This allows parsing
to continue when a request arrives in multiple reads and allows bytes belonging
to the next request to remain in the buffer.

## HTTP request parser state machine

```mermaid
stateDiagram-v2
    [*] --> REQUEST_LINE

    REQUEST_LINE --> REQUEST_LINE: incomplete line / wait for more bytes
    REQUEST_LINE --> ERROR: invalid method, target, or HTTP version
    REQUEST_LINE --> HEADERS: valid request line

    HEADERS --> HEADERS: read another header
    HEADERS --> HEADERS: incomplete header / wait for more bytes
    HEADERS --> ERROR: invalid headers, Host, framing, or announced body too large
    HEADERS --> BODY_CONTENT_LENGTH: valid Content-Length > 0
    HEADERS --> CHUNK_SIZE: Transfer-Encoding: chunked
    HEADERS --> COMPLETE: no request body

    BODY_CONTENT_LENGTH --> BODY_CONTENT_LENGTH: incomplete body / wait
    BODY_CONTENT_LENGTH --> COMPLETE: content_length bytes received
    BODY_CONTENT_LENGTH --> ERROR: inconsistent body counter

    CHUNK_SIZE --> CHUNK_SIZE: incomplete chunk-size line / wait
    CHUNK_SIZE --> ERROR: invalid hexadecimal size
    CHUNK_SIZE --> CHUNK_DATA: chunk size > 0
    CHUNK_SIZE --> CHUNK_TRAILERS: chunk size == 0

    CHUNK_DATA --> CHUNK_DATA: incomplete chunk / wait
    CHUNK_DATA --> ERROR: missing chunk CRLF or body too large
    CHUNK_DATA --> CHUNK_SIZE: chunk payload and CRLF consumed

    CHUNK_TRAILERS --> CHUNK_TRAILERS: validate and discard another trailer
    CHUNK_TRAILERS --> CHUNK_TRAILERS: incomplete trailer / wait
    CHUNK_TRAILERS --> ERROR: invalid trailer syntax
    CHUNK_TRAILERS --> COMPLETE: empty line after trailers

    COMPLETE --> [*]
    ERROR --> [*]
```

### Parser data flow

```mermaid
flowchart TD
    A["buffer passed to parse(buffer)"] --> B{"Current state"}
    B -->|REQUEST_LINE| C["Find CRLF<br/>Parse method, target, version"]
    C --> D["Split target into path and queryString"]
    D --> E[HEADERS]

    B -->|HEADERS| F["Read header lines until CRLF CRLF"]
    F --> G["Validate names and values<br/>lowercase names<br/>combine repeated headers"]
    G --> H["Validate Host"]
    H --> I{"Body framing"}

    I -->|Content-Length| J["Read exactly content_length bytes"]
    I -->|Transfer-Encoding: chunked| K["Read chunk size in hexadecimal"]
    I -->|neither| L[COMPLETE]
    J --> L
    K --> M{"Chunk size"}
    M -->|greater than 0| N["Read chunk data and required CRLF"]
    N --> K
    M -->|zero| O["Validate and discard trailers until empty line"]
    O --> L

    C -->|malformed| X[ERROR]
    F -->|malformed| X
    H -->|malformed| X
    I -->|announced length exceeds limit| X
    K -->|malformed| X
    N -->|malformed| X
    O -->|malformed| X
```

When a required `CRLF` or body byte is not available, the parser returns
without entering `ERROR`. The caller waits for the next socket read and calls
`parse()` again with the same buffer. On success, the parsed request is
available through `get_request()`. On failure, `get_error_code()` identifies
the HTTP-oriented error.

Trailer fields are discarded after syntax validation; `HttpRequest` has no
trailer map. The final empty line is consumed, while subsequent request bytes
remain in the connection buffer. See [current parser rules](HTTP_REQUEST_MESSAGE_PARSER.md)
for version handling, host validation limits, and reset behavior.

## Event-loop integration

The following is the intended non-blocking server flow. It is the integration
point for the parser once socket setup and readiness polling are added.

```mermaid
flowchart TD
    Start["Create listening socket"] --> NonBlocking["Set socket non-blocking"]
    NonBlocking --> Register["Register listener with poll/epoll/kqueue"]
    Register --> Wait["Wait for readable/writable events"]

    Wait --> Listener{"Listener readable?"}
    Listener -->|yes| Accept["accept() client"]
    Accept --> ClientState["Create connection state:<br/>socket, input buffer, HttpParser"]
    ClientState --> RegisterClient["Register client for read events"]
    RegisterClient --> Wait

    Wait --> ClientReadable{"Client readable?"}
    ClientReadable -->|yes| Read["recv() into temporary buffer"]
    Read --> Closed{"recv() result"}
    Closed -->|> 0 bytes| Append["Append bytes to connection buffer"]
    Append --> Parse["parser.parse(input_buffer)"]
    Parse --> Parsed{"Parser state"}
    Parsed -->|incomplete| Wait
    Parsed -->|COMPLETE| Dispatch["Build/dispatch response"]
    Parsed -->|ERROR| ErrorResponse["Build HTTP error response"]
    Dispatch --> EnableWrite["Queue response<br/>enable writable event"]
    ErrorResponse --> EnableWrite
    EnableWrite --> Wait
    Closed -->|0| Close["Peer closed; remove connection"]
    Closed -->|error other than EAGAIN/EWOULDBLOCK| Close
    Close --> Wait

    Wait --> ClientWritable{"Client writable?"}
    ClientWritable -->|yes| Send["send() queued response bytes"]
    Send --> More{"Bytes remain?"}
    More -->|yes| Wait
    More -->|no| KeepAlive{"Keep-alive?"}
    KeepAlive -->|yes| Reset["reset parser/request state<br/>retain any pipelined bytes"]
    Reset --> Parse
    KeepAlive -->|no| Close
```

### Connection state

Each client connection should own the following state:

```mermaid
flowchart TD
    Connection["Connection"] --> Socket["socket file descriptor"]
    Connection --> Input["input buffer"]
    Connection --> Parser["HttpParser"]
    Connection --> Output["response/output buffer"]
    Connection --> Readiness["readiness state: read or write"]
```

Important event-loop rules:

1. Never assume one `recv()` contains one complete HTTP request.
2. Keep the input buffer across readiness events.
3. Treat an incomplete parser state as normal; wait for more bytes.
4. Stop parsing on `COMPLETE` or `ERROR`.
5. Preserve unconsumed bytes for a possible pipelined request.
6. Handle partial `send()` results by retaining unsent response bytes.
7. Treat `EAGAIN`/`EWOULDBLOCK` as “try again on the next readiness event”.

## Source map

- [`inc/http/http.hpp`](../inc/http/http.hpp): `HttpRequest`, parser states, and
  parser API.
- [`src/http/http.cpp`](../src/http/http.cpp): request-line, headers, body, and
  state-machine control flow.
- [`src/http/http_helper.cpp`](../src/http/http_helper.cpp): validation,
  framing, chunked parsing helpers, and error handling.
- [`tests/http_chunk_edges.cpp`](../tests/http_chunk_edges.cpp): parser
  behavior and incremental-input tests.

## Running parser tests

```sh
make test-parser
make test-parser-sanitize
```

On 2026-11-14, both parser targets passed 1,027,786 checks with zero failures
and no sanitizer diagnostics. Response checks run separately with `make test`
and `make test-sanitize`; both passed 22,620 checks.
