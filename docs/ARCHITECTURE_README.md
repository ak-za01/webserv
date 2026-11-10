# Webserv Architecture

This document focuses on the HTTP parsing architecture and its boundary with
the rest of the server. The current source tree contains the configuration
model/parser and the HTTP request parser. The socket server, response
generation, and event-loop implementation are still integration work.

## High-level architecture

```mermaid
flowchart TD
    ConfigFile["Configuration file<br/>default.conf"]
    ConfigParser["ConfigParser<br/>read, tokenize, parse"]
    Config["Config"]
    ServerConfig["ServerConfig<br/>host, port, limits, errors"]
    LocationConfig["LocationConfig<br/>path, methods, root, CGI, uploads"]

    Listener["Listening socket<br/>(planned)"]
    EventLoop["Event loop<br/>(planned)"]
    Connection["Per-client connection state<br/>(planned)"]
    HttpParser["HttpParser"]
    HttpRequest["HttpRequest"]
    Router["Location/method routing<br/>(planned)"]
    Handler["Static, upload, redirect, or CGI handler<br/>(planned)"]
    Response["HTTP response<br/>(planned)"]

    ConfigFile --> ConfigParser
    ConfigParser --> Config
    Config --> ServerConfig
    ServerConfig --> LocationConfig
    ServerConfig --> Listener
    Listener --> EventLoop
    EventLoop --> Connection
    Connection --> HttpParser
    HttpParser --> HttpRequest
    HttpRequest --> Router
    Router --> LocationConfig
    Router --> Handler
    Handler --> Response
    Response --> EventLoop
```

The configuration is loaded before accepting clients. Each accepted client
then gets independent connection state, including its own receive buffer and
`HttpParser`. Configuration objects are shared read-only by request handling.

## Repository layers

```text
webserv/
├── inc/http/
│   ├── config.hpp          Configuration data model
│   ├── configParser.hpp    Configuration parser interface
│   └── http.hpp            HttpRequest and HttpParser interface
├── src/http/
│   ├── config.cpp          Configuration validation and accessors
│   ├── configParser.cpp    Configuration file parsing
│   ├── http.cpp            HTTP parser state transitions
│   └── http_helper.cpp     HTTP validation and body-framing helpers
├── tests/
│   ├── http_parser_test.cpp
│   └── http_parser_stress.cpp
├── www/                    Static files, uploads, errors, and CGI files
├── default.conf            Example multi-server configuration
├── test.conf               Minimal configuration example
└── Makefile                Build and test targets
```

## Configuration lifecycle

```mermaid
flowchart LR
    A["Config(filename)"] --> B["ConfigParser"]
    B --> C["readFile()"]
    C --> D["tokenize()"]
    D --> E["parseConfig()"]
    E --> F["parseServer()"]
    F --> G["parse server directives"]
    F --> H["parseLocation()"]
    H --> I["parse location directives"]
    G --> J["Config::addServer()"]
    I --> J
    J --> K["Config::validate()"]
    K --> L["Validated vector<ServerConfig>"]
```

### Configuration objects

`Config` owns a collection of `ServerConfig` objects. Each `ServerConfig`
contains:

- listen port and host
- optional server name
- maximum client body size
- error-page mappings
- one or more `LocationConfig` objects

Each `LocationConfig` describes a URL prefix and its behavior:

- allowed methods: `GET`, `POST`, and/or `DELETE`
- document root and index file
- directory listing (`autoindex`)
- upload enablement and upload directory
- redirects (`return`)
- CGI extension-to-interpreter mappings

Validation happens during construction and rejects invalid or conflicting
configuration, including duplicate server endpoints, duplicate locations,
unsupported methods, invalid redirects, and inconsistent upload settings.

## HTTP parsing architecture

The parser converts an unstructured byte stream into one `HttpRequest`. It is
not a line-at-a-time utility and it does not read from a socket itself. The
connection layer owns the receive buffer; `HttpParser` owns the current
protocol state and the partially built request.

```text
client socket
    | recv()
    v
connection.inputBuffer ------------------+
    |                                     | bytes not consumed yet
    | parse(inputBuffer)                  | remain for the next request
    v                                     |
HttpParser -- builds --> HttpRequest      |
    |                                     |
    +-- COMPLETE: request is ready -------+
    +-- incomplete: wait for recv()
    +-- ERROR: return parser error code
```

## How one HTTP request works

An HTTP request arrives as bytes in this order:

```http
POST /upload/image.txt?overwrite=true HTTP/1.1\r\n
Host: webserv.local:8080\r\n
Content-Type: text/plain\r\n
Content-Length: 11\r\n
\r\n
hello world
```

The blank line (`\r\n`) separates the headers from the body. The parser reads
the request in three logical parts:

```text
Request line:
POST /upload/image.txt?overwrite=true HTTP/1.1\r\n

Headers:
Host: webserv.local:8080\r\n
Content-Type: text/plain\r\n
Content-Length: 11\r\n
\r\n

Body:
hello world
```

### Request line

The request line has this shape:

```text
METHOD SP TARGET SP VERSION CRLF
```

For the example, `parse_request_line()` stores:

| Input | `HttpRequest` field | Value |
|---|---|---|
| `POST` | `method` | `POST` |
| `/upload/image.txt?overwrite=true` | `target` | complete target |
| `/upload/image.txt` | `path` | path before `?` |
| `overwrite=true` | `queryString` | query after `?` |
| `HTTP/1.1` | `version` | protocol version |

The method must contain valid token characters, the target must be non-empty
and start with `/`, and this implementation accepts `HTTP/1.1`. Once the
terminating `CRLF` is available, the parser removes the request line from the
input buffer and changes state to `HEADERS`.

### Headers

`parse_headers()` reads one `name: value` line at a time until it sees the
empty line. Header names are converted to lowercase before storage:

```cpp
request.headers["host"] = "webserv.local:8080";
request.headers["content-type"] = "text/plain";
request.headers["content-length"] = "11";
```

The parser validates header names and values, rejects folded/indented header
lines, requires exactly one `Host` header, and extracts:

```cpp
request.host = "webserv.local";
request.port = "8080";
```

Repeated headers are combined with commas, except `Host`, whose repetition is
an error. The parser does not move to body parsing until the complete header
block (`\r\n\r\n`) has been received.

### Choosing the body format

After the headers, `determine_body_framing()` selects the body state:

```mermaid
flowchart TD
    Headers["Complete headers"] --> Both{"Content-Length and<br/>Transfer-Encoding?"}
    Both -->|yes| Error["ERROR: ambiguous framing"]
    Both -->|no| Transfer{"Transfer-Encoding present?"}
    Transfer -->|yes, exactly chunked| Chunks["CHUNK_SIZE"]
    Transfer -->|yes, unsupported| Error
    Transfer -->|no| Length{"Content-Length present?"}
    Length -->|yes, valid size| Body["BODY_CONTENT_LENGTH"]
    Length -->|no| Complete["COMPLETE: no body"]
```

The parser rejects both framing headers together. A decimal
`Content-Length` tells the parser exactly how many bytes to copy. Without
either header, the request has no body and becomes `COMPLETE`.

### Reading a `Content-Length` body

For `Content-Length: 11`, the parser waits until it has read exactly 11 body
bytes:

```text
body bytes received:  "hello"
request.body:          "hello"       -> wait

more bytes received:   " world"
request.body:           "hello world" -> COMPLETE
```

The body can arrive over many socket reads. The parser appends only the
remaining number of bytes and leaves any extra bytes in the input buffer for
the next request. The configured maximum body size is checked before reading.

### Reading a chunked body

For `Transfer-Encoding: chunked`, the body is framed by hexadecimal sizes:

```http
Transfer-Encoding: chunked\r\n
\r\n
5\r\n
hello\r\n
6\r\n
 world\r\n
0\r\n
\r\n
```

The parser processes this as:

```text
CHUNK_SIZE       "5"  -> chunk_size = 5
CHUNK_DATA       "hello" + CRLF -> append "hello"
CHUNK_SIZE       "6"  -> chunk_size = 6
CHUNK_DATA       " world" + CRLF -> append " world"
CHUNK_SIZE       "0"  -> CHUNK_TRAILERS
CHUNK_TRAILERS   empty line -> COMPLETE
```

`HttpRequest::body` contains the decoded value `"hello world"`; chunk sizes
and framing `CRLF` bytes are not included. Trailer fields are stored in
`HttpRequest::trailers`, while forbidden trailer names such as `Host`,
`Content-Length`, and `Transfer-Encoding` are rejected.

### The parsed result

When parsing completes, the request is represented as:

```text
HttpRequest
├── method:       "POST"
├── target:       "/upload/image.txt?overwrite=true"
├── path:         "/upload/image.txt"
├── queryString:  "overwrite=true"
├── version:      "HTTP/1.1"
├── host:         "webserv.local"
├── port:         "8080"
├── headers:      normalized header map
├── body:         "hello world"
└── trailers:     decoded trailer map
```

The next server layer uses `path`, `method`, headers, and body to select a
configured location and create a response. The parser itself stops at this
boundary: it does not serve files, execute CGI, process uploads, or send a
response.

### One parser per connection

Each client connection needs its own `HttpParser`, input buffer, and body-size
limit. Parser state must not be shared between clients: a partial request from
one client must never be combined with bytes from another client.

The parser consumes bytes by erasing them from the front of the supplied
buffer. It stops before bytes that belong to a following request. This makes
the external buffer the hand-off point between parsing cycles and supports
HTTP pipelining.

## Request-processing lifecycle

```mermaid
sequenceDiagram
    participant C as Client
    participant E as Event loop (planned)
    participant P as HttpParser
    participant R as Router (planned)
    participant H as Handler (planned)

    C->>E: TCP request bytes
    E->>E: append recv() bytes to connection buffer
    E->>P: parse(buffer)
    P-->>E: incomplete, wait for another read
    P-->>E: COMPLETE + HttpRequest
    E->>R: select matching location and method
    R->>H: dispatch static/upload/redirect/CGI work
    H-->>E: response bytes or error response
    E->>C: send() response bytes
```

The parser is deliberately independent of sockets. If a request is fragmented
across several `recv()` calls, the same parser and buffer are used again. The
event loop must call `parse()` again after appending more data whenever the
parser is not complete and has not reported an error.

## Parser state machine

`HttpParser` is a finite-state machine with these states:

```mermaid
stateDiagram-v2
    [*] --> REQUEST_LINE
    REQUEST_LINE --> HEADERS: valid request line
    HEADERS --> BODY_CONTENT_LENGTH: Content-Length
    HEADERS --> CHUNK_SIZE: Transfer-Encoding: chunked
    HEADERS --> COMPLETE: no body
    BODY_CONTENT_LENGTH --> COMPLETE: exact body length read
    CHUNK_SIZE --> CHUNK_DATA: non-zero size
    CHUNK_DATA --> CHUNK_SIZE: chunk and CRLF consumed
    CHUNK_SIZE --> CHUNK_TRAILERS: zero size
    CHUNK_TRAILERS --> COMPLETE: empty trailer line
    REQUEST_LINE --> ERROR: invalid request line
    HEADERS --> ERROR: invalid headers or Host
    BODY_CONTENT_LENGTH --> ERROR: body limit exceeded
    CHUNK_SIZE --> ERROR: invalid chunk size
    CHUNK_DATA --> ERROR: invalid framing or body limit
    CHUNK_TRAILERS --> ERROR: invalid trailer
    COMPLETE --> [*]
    ERROR --> [*]
}
```

The implementation advances through the states in a loop. A parser helper
returns when it needs more bytes, so incomplete input is not an error:

1. `REQUEST_LINE` searches for `CRLF`, then parses `method target version`.
2. `HEADERS` reads lines until the empty line (`CRLF CRLF`).
3. Header names are validated as tokens, normalized to lowercase, and stored
   in `HttpRequest::headers`.
4. The `Host` header is required and is split into `request.host` and
   `request.port` when a port is present.
5. Body framing selects either `BODY_CONTENT_LENGTH`, `CHUNK_SIZE`, or
   `COMPLETE`.
6. Body bytes are appended to `HttpRequest::body` until the selected framing
   is complete.
7. A zero-sized chunk enters `CHUNK_TRAILERS`; the empty trailer line enters
   `COMPLETE`.

### Request line

The request line must contain exactly the information needed by the parser:

```text
METHOD SP TARGET SP HTTP-VERSION CRLF
```

The current implementation requires a non-empty token method, a target
starting with `/`, and `HTTP/1.1`. The target is retained in
`HttpRequest::target` and split at `?` into `path` and `queryString`.

### Headers

Headers are parsed one line at a time:

```text
field-name ":" optional-whitespace field-value CRLF
```

Leading whitespace on a new header line is rejected. Header names must contain
valid token characters; control characters in values are rejected. Repeated
headers are joined with commas, except that a repeated `Host` header is an
error. The header block must contain `Host`.

### Body framing

The parser rejects requests containing both `Content-Length` and
`Transfer-Encoding`. For `Content-Length`, all comma-separated values must be
valid decimal numbers and must agree with each other. The configured
`max_body_size` is checked before reading the body.

For `Transfer-Encoding`, the current implementation accepts only a single
`chunked` coding. Each chunk has this structure:

```text
hex-size [; extensions] CRLF
chunk-data CRLF
```

Chunk data is decoded into `HttpRequest::body`; chunk-size lines and framing
CRLF are not included in the body. The zero-sized chunk is followed by
optional trailers. Forbidden trailer names such as `content-length`,
`transfer-encoding`, and `host` are rejected.

### Incomplete input, completion, and errors

`parse()` has three externally meaningful outcomes:

| Parser result | Meaning | Connection action |
|---|---|---|
| `REQUEST_LINE`, `HEADERS`, body, or chunk state | More bytes are required | Keep the buffer and wait for another read |
| `COMPLETE` | `get_request()` contains a complete request | Route and generate a response |
| `ERROR` | `get_error_code()` identifies a parse failure | Send an error response or close |

The parser does not treat an empty buffer as a failure. The connection layer
must separately handle EOF and timeouts, because a peer that disconnects while
the parser is waiting has sent an incomplete request.

After the completed request has been copied or dispatched, `reset()` returns
the parser to `REQUEST_LINE`. The connection must retain any unconsumed bytes
before parsing a subsequent request.

### Parser API and ownership

```cpp
HttpParser parser(max_body_size);
std::string inputBuffer;

parser.parse(inputBuffer);

if (parser.is_complete()) {
    const HttpRequest& request = parser.get_request();
    // Copy or dispatch request before parser.reset().
} else if (parser.has_error()) {
    HttpParser::ErrorCode code = parser.get_error_code();
    // Build an error response or close the connection.
}
```

`get_request()` returns a reference owned by the parser. It is valid until
the parser is reset or destroyed, so response handling must not retain that
reference across `reset()`.

## Parser and event-loop boundary

The event loop supplies bytes and reacts to parser state; it does not interpret
HTTP syntax. The parser supplies a completed request or an error code; it does
not open sockets, select a location, generate a response, or write to a
client. Keeping this boundary clear prevents transport logic from being mixed
with request validation.

## Planned event-loop responsibilities

The event loop should own readiness and connection lifetime, not HTTP syntax:

1. Create and configure a non-blocking listening socket.
2. Register the listener with `poll`, `epoll`, or `kqueue`.
3. Accept clients when the listener is readable.
4. Maintain one connection object per client.
5. Read until the socket would block, appending bytes to that connection's
   input buffer.
6. Call `HttpParser::parse()` and distinguish incomplete, complete, and error
   states.
7. Route complete requests using the validated configuration.
8. Queue responses and handle partial writes.
9. Preserve pipelined input or reset the parser for the next request.
10. Close clients on EOF, fatal socket errors, timeouts, or unrecoverable
    protocol errors.

## Build and tests

The Makefile builds with C++98 and strict warnings:

```sh
make
make test
make test-sanitize
```

The parser tests exercise complete and fragmented requests, body framing,
chunked encoding, limits, parser reset, pipelining, and multiple independent
parser instances. They do not yet test real sockets or event-loop behavior.

## Related documentation

- [`README.md`](./README.md): HTTP parser and event-loop integration diagrams.
- [`docs/HTTP_REQUEST_MESSAGE_PARSER.md`](./docs/HTTP_REQUEST_MESSAGE_PARSER.md):
  parser state-machine details.
- [`docs/CONFIG_ARCHITECTURE_README.md`](./docs/CONFIG_ARCHITECTURE_README.md):
  configuration architecture notes.
