# HTTP Request Parser – Architecture and Defense Notes

## 1. Goal of the parser

The purpose of the HTTP parser is to transform the raw bytes received from the client into a structured `HttpRequest`.

The parser does not manage sockets itself.

The connection layer receives data using `recv()`, stores it inside a client buffer, and passes that buffer to:

```cpp
void	HttpParser::parse(std::string& buffer);
```

The parser then consumes only the bytes that belong to the current HTTP request.

This separation is important:

```text
Socket / recv()
      ↓
Client buffer
      ↓
HttpParser
      ↓
HttpRequest
      ↓
Routing / Response / CGI
```

So the parser is responsible only for understanding the HTTP message structure.

---

# 2. Why I used a state machine

An HTTP request does not necessarily arrive in a single `recv()`.

For example, the server might receive:

```text
recv 1:
POST /upload HTTP/1.1\r\n
Host: localhost\r\n
Content-Length: 10\r\n
\r\n
hello
```

and later:

```text
recv 2:
world
```

Because of this, I cannot assume that the complete request is available when `parse()` is called.

The parser therefore keeps its progress using states.

The main states are:

```cpp
REQUEST_LINE
HEADERS
BODY_CONTENT_LENGTH
CHUNK_SIZE
CHUNK_DATA
CHUNK_TRAILERS
COMPLETE
ERROR
```

Each state represents the next part of the HTTP message that the parser expects.

The parser can stop when more bytes are needed and continue from the same state when the next `recv()` arrives.

---

# 3. HTTP request structure

A normal HTTP request has this general structure:

```text
Request-Line\r\n
Header: value\r\n
Header: value\r\n
\r\n
Optional body
```

Example:

```http
POST /upload?user=42 HTTP/1.1
Host: localhost:8080
Content-Length: 5

hello
```

My parser separates this into:

```text
method       = POST
target       = /upload?user=42
path         = /upload
queryString  = user=42
version      = HTTP/1.1

host         = localhost
port         = 8080

body         = hello
```

The headers are also stored in a map.

---

# 4. REQUEST_LINE state

The first state is:

```cpp
REQUEST_LINE
```

The parser waits until it finds:

```text
\r\n
```

If it does not exist yet, the request line is incomplete.

This is not considered an error.

The parser simply returns and waits for more network data.

Once the complete line exists, it extracts:

```text
METHOD SP TARGET SP VERSION
```

For example:

```text
GET /index.html HTTP/1.1
```

becomes:

```text
method  = GET
target  = /index.html
version = HTTP/1.1
```

The implementation also validates:

- method syntax
- request target
- HTTP version syntax

Malformed request-line syntax produces:

```text
400 Bad Request
```

A syntactically valid HTTP version that the server does not support produces:

```text
505 HTTP Version Not Supported
```

The current implementation accepts only:

```text
HTTP/1.1
```

The parser then separates the target into path and query string.

Example:

```text
/products?id=10
```

becomes:

```text
path        = /products
queryString = id=10
```

After successful parsing:

```text
REQUEST_LINE
      ↓
HEADERS
```

The current parser explicitly performs these request-line checks before moving to `HEADERS`.

---

# 5. HEADERS state

In the `HEADERS` state, the parser processes one complete CRLF-terminated line at a time.

Example:

```http
Host: localhost
Content-Length: 5
```

Each header is separated into:

```text
field-name : field-value
```

The parser validates:

- that `:` exists
- the header name
- the header value
- invalid folded lines
- duplicate `Host`

Header names are converted to lowercase.

For example:

```text
HOST
Host
host
```

all become:

```text
host
```

This simplifies later lookups.

The parser also trims optional whitespace around the field value.

Example:

```http
Content-Length:      5
```

is stored as:

```text
5
```

The `Host` header receives extra validation because it is required by the HTTP/1.1 parser.

At the end of headers, the parser encounters:

```text
\r\n
```

meaning:

```text
end of header section
```

Then it calls:

```cpp
determine_body_framing();
```

The header parser performs these validations before body framing is selected.

---

# 6. How body framing is selected

After the headers are parsed, the parser has to determine whether a body exists and how its size is determined.

There are three important cases.

## Case 1 — No body framing header

Example:

```http
GET / HTTP/1.1
Host: localhost

```

There is no `Content-Length` and no supported `Transfer-Encoding`.

The parser considers the request complete:

```text
HEADERS
   ↓
COMPLETE
```

---

## Case 2 — Content-Length

Example:

```http
POST /upload HTTP/1.1
Host: localhost
Content-Length: 5

hello
```

The parser reads:

```text
Content-Length = 5
```

and enters:

```cpp
BODY_CONTENT_LENGTH
```

---

## Case 3 — chunked

Example:

```http
POST /upload HTTP/1.1
Host: localhost
Transfer-Encoding: chunked

```

The parser enters:

```cpp
CHUNK_SIZE
```

because chunked messages do not provide the final body size in advance.

---

# 7. BODY_CONTENT_LENGTH state

When the parser enters:

```cpp
BODY_CONTENT_LENGTH
```

it knows exactly how many bytes it must consume.

For example:

```text
Content-Length: 10
```

means:

```text
exactly 10 body bytes
```

Suppose only 4 bytes have arrived:

```text
test
```

The parser appends them to:

```cpp
request.body
```

and returns because the body is incomplete.

When the next `recv()` provides the remaining bytes, parsing continues.

So the parser behaves like:

```text
expected = 10

recv 1: 4 bytes
body = 4
wait

recv 2: 6 bytes
body = 10
COMPLETE
```

The current implementation consumes only the remaining body size and leaves extra bytes in the external buffer.

This is important for requests that may already be followed by another request in the buffer.

---

# 8. client_max_body_size

The parser also receives a maximum allowed body size:

```cpp
HttpParser(size_t max_body_size);
```

For `Content-Length`, the announced size is checked before reading the body.

For chunked bodies, the decoded size is checked while chunks are appended.

If the body exceeds the configured maximum:

```text
413 Content Too Large
```

is stored as the parser error.

For chunked data, the implementation checks the size before appending more bytes.

---

# 9. Chunked body parsing

Chunked bodies are different from `Content-Length`.

Example:

```text
5\r\n
hello\r\n
6\r\n
 world\r\n
0\r\n
\r\n
```

The decoded body is:

```text
hello world
```

The number before each chunk is hexadecimal.

So:

```text
5
```

means:

```text
5 bytes
```

and:

```text
A
```

means:

```text
10 bytes
```

Chunked parsing uses two main states:

```text
CHUNK_SIZE
CHUNK_DATA
```

---

# 10. CHUNK_SIZE state

The parser reads the line containing the hexadecimal chunk size.

Example:

```text
5\r\n
```

The parser converts:

```text
"5"
```

into:

```text
chunk_size = 5
```

If:

```text
chunk_size > 0
```

the next state becomes:

```text
CHUNK_DATA
```

If:

```text
chunk_size == 0
```

the body has ended and the parser moves to:

```text
CHUNK_TRAILERS
```

The chunk-size parser performs this state transition directly.

---

# 11. CHUNK_DATA state

The parser now expects exactly:

```text
chunk_size
```

bytes.

It may receive the full chunk at once or only part of it.

For that reason, it keeps:

```cpp
chunk_received
```

Example:

```text
chunk_size = 10
```

First recv:

```text
abcd
```

Now:

```text
chunk_received = 4
```

Second recv:

```text
efghij
```

Now:

```text
chunk_received = 10
```

After receiving the complete chunk, the parser expects:

```text
\r\n
```

Then it resets:

```text
chunk_size = 0
chunk_received = 0
```

and returns to:

```text
CHUNK_SIZE
```

This creates the chunk parsing loop:

```text
CHUNK_SIZE
     ↓
CHUNK_DATA
     ↓
CHUNK_SIZE
     ↓
CHUNK_DATA
     ↓
...
```

The implementation also verifies the CRLF after the chunk and rejects malformed data with `400`.

---

# 12. Final zero chunk

The last chunk has size:

```text
0
```

Example:

```text
0\r\n
```

This tells the parser:

```text
there is no more body data
```

The parser enters:

```cpp
CHUNK_TRAILERS
```

The normal case with no actual trailers is:

```text
0\r\n
\r\n
```

Once the final empty line is consumed:

```text
COMPLETE
```

The current implementation can also parse trailer-style fields before that final empty line.

---

# 13. Error handling

Instead of only storing:

```cpp
state = ERROR;
```

the parser also stores an error code.

The important parser-level errors are:

```text
400 Bad Request
413 Content Too Large
505 HTTP Version Not Supported
```

The helper:

```cpp
set_error(...)
```

sets both:

```text
error_code
state = ERROR
```

This keeps error handling centralized.

Conceptually:

```text
Malformed request
      ↓
set_error(BAD_REQUEST)
      ↓
state = ERROR
      ↓
parse() stops
      ↓
response layer reads error_code
```

This is important because the parser itself should not generate the HTTP response.

Its responsibility is only to report:

```text
what went wrong
```

The response layer later decides how to serialize:

```http
HTTP/1.1 400 Bad Request
```

---

# 14. Difference between incomplete data and an error

This is one of the most important concepts to explain during defense.

When a parsing function returns `false`, it does **not always mean an error**.

There are two possibilities.

## Need more data

Example:

```text
GET / HTTP/1.
```

There is no complete `\r\n` request line yet.

The parser:

```text
returns
keeps REQUEST_LINE state
waits for another recv()
```

No error is generated.

---

## Invalid data

Example:

```text
GET / SOMETHING\r\n
```

The parser knows the line is complete, but the HTTP version is invalid.

Then:

```text
state = ERROR
error_code = 400
```

So the distinction is:

```text
not enough bytes
      !=
invalid bytes
```

This distinction is essential for a non-blocking server.

---

# 15. Buffer ownership

The parser does not keep its own copy of the network buffer.

The client/connection layer owns:

```cpp
std::string buffer;
```

The parser receives it by reference:

```cpp
parse(std::string& buffer);
```

When something has been parsed successfully, the parser removes those bytes:

```cpp
buffer.erase(0, consumed);
```

This means the parser behaves like a consumer of the connection buffer.

Example:

```text
buffer before:

[HTTP REQUEST 1][HTTP REQUEST 2]
```

After request 1 is complete:

```text
buffer after:

[HTTP REQUEST 2]
```

The next request is not lost.

This is also why the parser does not need a second internal receive buffer.

---

# 16. Parser reset

One `HttpParser` can be associated with one connection.

After one request is completely handled, the parser can be reset.

Reset clears request-specific state such as:

```text
request
content_length
chunk_size
chunk_received
error_code
```

and returns to:

```text
REQUEST_LINE
```

The configured:

```text
max_body_size
```

is preserved.

This allows the same connection to process another request.

---

# 17. What the parser does NOT do

It is important to separate HTTP parsing from other server responsibilities.

The parser does not decide:

```text
Does the requested file exist?
Is GET allowed on this route?
Should CGI execute?
Should a directory listing be generated?
Should this request redirect?
```

Those checks happen after parsing.

For example:

```http
BANANA / HTTP/1.1
Host: localhost
```

can contain a syntactically valid method token.

The parser's job is syntax.

Whether the server implements that method is a later decision.

So the architecture is:

```text
HTTP syntax
    ↓
HttpParser

route/config decisions
    ↓
Router / server logic

filesystem / CGI
    ↓
execution layer

HTTP response
    ↓
Response generator
```

Keeping these responsibilities separate makes the code easier to test and maintain.

---

# 18. Important defense questions

### Why do you need states?

Because TCP does not preserve HTTP-message boundaries and a complete request may arrive through multiple `recv()` calls.

The state tells the parser what it is currently waiting for.

---

### Why doesn't `false` always mean an error?

Because `false` can simply mean:

```text
I need more bytes.
```

The parser enters `ERROR` only when it has enough information to know that the message is malformed.

---

### Why do you erase parsed bytes from the buffer?

Because the client buffer may contain:

```text
current request + next request
```

The parser consumes only the current request and leaves remaining data untouched.

---

### Why store `chunk_received`?

A chunk can arrive over multiple `recv()` calls.

`chunk_received` tells the parser how much of the current chunk has already been consumed.

---

### Why isn't chunked body stored with the chunk metadata?

Because the final `HttpRequest::body` should contain the decoded body only.

For example:

```text
5\r\nhello\r\n
6\r\n world\r\n
0\r\n\r\n
```

becomes:

```text
hello world
```

This is especially useful for CGI, because CGI should receive the decoded request body rather than HTTP chunk framing.

---

### Why check both Content-Length and Transfer-Encoding?

They both describe message framing.

The parser must know exactly how the body ends.

If conflicting framing information is received, the request is rejected.

---

### Why is max body size checked while parsing chunked data?

With `Content-Length`, the total size is known before reading the body.

With chunked encoding, the final total size is not known in advance.

So the parser checks the accumulated decoded body size while receiving chunks.

---

### Why does the parser not handle 404 or 405?

Because those are not HTTP message syntax errors.

For example:

```text
404
```

means the request was parsed correctly, but the resource was not found.

```text
405
```

means the request was parsed correctly, but the method is not allowed for that route.

Those belong to the routing/response layer.

---

# 19. Parsing-stage diagram

```text
                  CLIENT / SOCKET
                        |
                        | recv()
                        v
              +--------------------+
              |  Client RX Buffer  |
              +--------------------+
                        |
                        | reference
                        v
              +--------------------+
              | HttpParser::parse  |
              +--------------------+
                        |
                        v

              +====================+
              |    REQUEST_LINE    |
              +====================+
                        |
              complete CRLF line?
                   /         \
                 no           yes
                 |             |
                 |             v
                 |    parse method / target /
                 |         HTTP version
                 |             |
                 |       valid syntax?
                 |        /        \
                 |      no          yes
                 |      |            |
                 |      v            v
                 |   +-------+    +=========+
                 |   | ERROR |    | HEADERS |
                 |   |  400  |    +=========+
                 |   +-------+         |
                 |                     |
                 +---- wait recv()     v


              +====================+
              |      HEADERS       |
              +====================+
                        |
                 complete line?
                   /        \
                 no          yes
                 |            |
                 |            v
                 |    validate name/value
                 |    normalize name
                 |    validate Host
                 |            |
                 |       valid header?
                 |        /       \
                 |      no         yes
                 |      |           |
                 |      v           |
                 |   +-------+      |
                 |   | ERROR |      |
                 |   |  400  |      |
                 |   +-------+      |
                 |                  |
                 +-- wait recv()    |
                                    |
                           empty header line?
                              /       \
                            no         yes
                            |           |
                            +-----------+
                                        |
                                        v
                         +---------------------------+
                         | determine_body_framing()  |
                         +---------------------------+
                            /          |          \
                           /           |           \
                          /            |            \
                    no body       Content-Length    chunked
                       |               |               |
                       v               v               v
                 +----------+   +================+  +=============+
                 | COMPLETE |   | BODY_CONTENT   |  | CHUNK_SIZE  |
                 +----------+   +================+  +=============+


        CONTENT-LENGTH BODY

              +======================+
              | BODY_CONTENT_LENGTH  |
              +======================+
                        |
                  bytes remaining?
                    /       \
                  yes        no
                  |           |
                  v           v
            consume available  +----------+
            body bytes         | COMPLETE |
                  |             +----------+
                  |
          all bytes available?
              /       \
            no         yes
            |           |
            v           v
       wait recv()   COMPLETE


             CHUNKED BODY LOOP

              +=============+
              | CHUNK_SIZE  |
              +=============+
                     |
             complete size line?
                /          \
              no            yes
              |              |
              v              v
          wait recv()   parse hexadecimal
                             |
                         valid size?
                          /      \
                        no        yes
                        |          |
                        v          |
                    +-------+      |
                    | ERROR |      |
                    |  400  |      |
                    +-------+      |
                                   |
                         chunk_size == 0?
                           /          \
                         yes           no
                         |              |
                         v              v
                 +================+  +============+
                 | CHUNK_TRAILERS |  | CHUNK_DATA |
                 +================+  +============+
                                         |
                                  consume chunk bytes
                                         |
                                 complete chunk?
                                   /         \
                                 no           yes
                                 |             |
                                 v             v
                            wait recv()    expect CRLF
                                               |
                                         valid CRLF?
                                          /      \
                                        no        yes
                                        |          |
                                        v          |
                                     +-------+     |
                                     | ERROR |     |
                                     |  400  |     |
                                     +-------+     |
                                                   |
                                                   v
                                             CHUNK_SIZE
                                                   ^
                                                   |
                                            loop repeats


             MAX BODY SIZE CHECK

       Content-Length body
               |
       announced size > max?
           /          \
         yes           no
         |              |
         v              v
   +-------------+    continue
   | ERROR 413   |
   +-------------+


       Chunked body
            |
      append next bytes
            |
      decoded body > max?
          /         \
        yes          no
        |             |
        v             v
   +-------------+  continue
   | ERROR 413   |
   +-------------+


             FINAL CHUNK

              chunk_size == 0
                     |
                     v
              +================+
              | CHUNK_TRAILERS |
              +================+
                     |
              parse until empty
                 CRLF line
                     |
             valid trailer data?
                /          \
              no            yes
              |              |
              v              v
          +-------+      final empty line
          | ERROR |            |
          |  400  |            v
          +-------+       +----------+
                          | COMPLETE |
                          +----------+


             GLOBAL ERROR FLOW

        Any parsing function detects
             malformed input
                    |
                    v
          +-------------------+
          | set_error(code)   |
          +-------------------+
             |             |
             v             v
      error_code = X   state = ERROR
             \             /
              \           /
               v         v
             parse() stops
                    |
                    v
             Response layer
              reads error
                    |
          +---------+---------+
          |         |         |
          v         v         v
        400       413       505
     Bad Request  Too Large  Unsupported
                           HTTP Version


             MAIN PARSE LOOP

              +----------------+
              |    parse()     |
              +----------------+
                      |
                      v
             while state !=
          COMPLETE && state != ERROR
                      |
                      v
                inspect state
                      |
         +------------+-------------+
         |            |             |
         v            v             v
   REQUEST_LINE    HEADERS       BODY/CHUNK
         |            |             |
         v            v             v
   corresponding parsing function
         |            |             |
         +------------+-------------+
                      |
            +---------+---------+
            |         |         |
            v         v         v
       need data   success    ERROR
            |         |         |
            v         v         v
          return   next state  stop
                      |
                      +-------> loop again
```