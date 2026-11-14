# Webserv Architecture

This document focuses on the HTTP parsing architecture and its boundary with
the rest of the server. The current source tree contains the configuration
model/parser, HTTP request parser, and HTTP response builder. Socket handling,
routing, file transmission, and event-loop integration remain separate work.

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
    Response["HttpResponseBuilder<br/>Response serialization"]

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

```mermaid
flowchart LR
    Repo["webserv/"] --> Include["inc/http/"]
    Include --> ConfigHeader["config.hpp<br/>Configuration data model"]
    Include --> ParserHeader["configParser.hpp<br/>Configuration parser interface"]
    Include --> HttpHeader["http.hpp<br/>HttpRequest and HttpParser interface"]
    Include --> ResponseHeader["response.hpp<br/>HttpResponse and HttpResponseBuilder interface"]
    Repo --> Source["src/http/"]
    Source --> ConfigSource["config.cpp<br/>Configuration validation and accessors"]
    Source --> ParserSource["configParser.cpp<br/>Configuration file parsing"]
    Source --> HttpSource["http.cpp<br/>HTTP parser state transitions"]
    Source --> Helpers["http_helper.cpp<br/>HTTP validation and body-framing helpers"]
    Source --> ResponseSource["response.cpp<br/>Response cleanup and serialization"]
    Repo --> Tests["tests/"]
    Tests --> ParserTest["http_chunk_edges.cpp"]
    Tests --> ResponseTest["http_response_test.cpp"]
    Repo --> Www["www/<br/>Static files, uploads, errors, and CGI files"]
    Repo --> Default["default.conf<br/>Example multi-server configuration"]
    Repo --> TestConfig["test.conf<br/>Minimal configuration example"]
    Repo --> Makefile["Makefile<br/>Build and test targets"]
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

```mermaid
flowchart TD
    Socket["client socket"] -->|recv| Buffer["connection.inputBuffer"]
    Buffer -->|parse inputBuffer| Parser["HttpParser"]
    Parser -->|builds| Request["HttpRequest"]
    Buffer --> Remaining["Unconsumed bytes remain for the next request"]
    Parser --> Complete["COMPLETE: request is ready"]
    Complete --> Remaining
    Parser --> Wait["incomplete: wait for recv()"]
    Parser --> Error["ERROR: return parser error code"]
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

```mermaid
flowchart TD
    First["Receive body bytes: &quot;hello&quot;"]
    First --> Partial["request.body = &quot;hello&quot;"] --> Wait["Wait for more bytes"]
    Wait --> More["Receive more bytes: &quot; world&quot;"]
    More --> Full["request.body = &quot;hello world&quot;"] --> Complete["COMPLETE"]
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

```mermaid
flowchart TD
    Size5["CHUNK_SIZE: &quot;5&quot;<br/>chunk_size = 5"]
    Size5 --> Data5["CHUNK_DATA: &quot;hello&quot; + CRLF<br/>Append &quot;hello&quot;"]
    Data5 --> Size6["CHUNK_SIZE: &quot;6&quot;<br/>chunk_size = 6"]
    Size6 --> Data6["CHUNK_DATA: &quot; world&quot; + CRLF<br/>Append &quot; world&quot;"]
    Data6 --> Zero["CHUNK_SIZE: &quot;0&quot;"]
    Zero --> Trailers["CHUNK_TRAILERS: empty line"] --> Complete["COMPLETE"]
```

`HttpRequest::body` contains the decoded value `"hello world"`; chunk sizes
and framing `CRLF` bytes are not included. Trailer fields are validated for
basic name/value syntax and discarded through the final empty line. They are
not merged into headers and cannot change the original Host or framing.
`HttpRequest` has no trailer map; subsequent request bytes stay in the buffer.

### The parsed result

When parsing completes, the request is represented as:

```mermaid
flowchart LR
    Request["HttpRequest"] --> Method["method: &quot;POST&quot;"]
    Request --> Target["target: &quot;/upload/image.txt?overwrite=true&quot;"]
    Request --> Path["path: &quot;/upload/image.txt&quot;"]
    Request --> Query["queryString: &quot;overwrite=true&quot;"]
    Request --> Version["version: &quot;HTTP/1.1&quot;"]
    Request --> Host["host: &quot;webserv.local&quot;"]
    Request --> Port["port: &quot;8080&quot;"]
    Request --> Headers["headers: normalized header map"]
    Request --> Body["body: &quot;hello world&quot;"]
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
    HEADERS --> ERROR: invalid headers, Host, framing, or announced body too large
    BODY_CONTENT_LENGTH --> ERROR: inconsistent body counter
    CHUNK_SIZE --> ERROR: invalid chunk size
    CHUNK_DATA --> ERROR: invalid framing or body limit
    CHUNK_TRAILERS --> ERROR: invalid trailer
    COMPLETE --> [*]
    ERROR --> [*]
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
7. A zero-sized chunk enters `CHUNK_TRAILERS`; valid trailer lines are erased
   without storage, and the final empty line enters `COMPLETE`.

### Request line

The request line must contain exactly the information needed by the parser:

```text
METHOD SP TARGET SP HTTP-VERSION CRLF
```

The current implementation requires a non-empty token method, a target
starting with `/`, and `HTTP/1.1`. The target is retained in
`HttpRequest::target` and split at `?` into `path` and `queryString`.
Malformed version syntax produces 400; valid `HTTP/digit.digit` versions other
than `HTTP/1.1` produce 505. The path and query are not percent-decoded here.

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
optional trailers. Each trailer line must have a valid name, colon, and value;
valid lines are discarded, including names such as `content-length`,
`transfer-encoding`, and `host`. There is no name-based blacklist. Chunk-extension
text after the first semicolon is ignored without syntax validation.

Only decoded body size is bounded here; request-line/header/trailer sizes and
counts have no parser-level limit. Host literal checks are character checks,
not complete IPv6 validation. See [current parser rules](HTTP_REQUEST_MESSAGE_PARSER.md)
for these limits and the exact buffer/reset behavior.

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
make test-parser
make test-parser-sanitize
```

`make test` and `make test-sanitize` run response checks; the two `test-parser`
targets run request checks. On 2026-11-14, each response run passed 22,620 checks
and each parser run passed 1,027,786 checks, with no sanitizer diagnostics.

The parser tests exercise complete and fragmented requests, body framing,
chunked encoding, limits, parser reset, pipelining, and multiple independent
parser instances. They do not yet test real sockets or event-loop behavior.

## Related documentation

- [`README.md`](./README.md): HTTP parser and event-loop integration diagrams.
- [`HTTP_REQUEST_MESSAGE_PARSER.md`](./HTTP_REQUEST_MESSAGE_PARSER.md):
  parser state-machine details.
- [`CONFIG_ARCHITECTURE_README.md`](./CONFIG_ARCHITECTURE_README.md):
  configuration architecture notes.
- [`HTTP_RESPONSE_GENERATION.md`](./HTTP_RESPONSE_GENERATION.md): response
  framing, header cleanup, file handoff, and verified fixes.
