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

+------------------------------------------------------+
|                 Connection / recv()                  |
|  Accumulate bytes into external std::string buffer   |
+------------------------------+-----------------------+
                               |
                               v
                    +----------------------+
                    | HttpParser::parse()  |
                    +----------------------+
                               |
                               v
                 +-----------------------------+
                 | state == REQUEST_LINE ?     |
                 +-----------------------------+
                      | yes
                      v
            +---------------------------+
            | parse_request_line()      |
            | - method                  |
            | - target                  |
            | - version                 |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | success
               v
                 +-----------------------------+
                 | state = HEADERS             |
                 +-----------------------------+
                               |
                               v
            +---------------------------+
            | parse_headers()           |
            | - read each header line   |
            | - validate names/values   |
            | - store headers           |
            | - validate Host           |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | success
               v
         +---------------------------------------+
         | determine_body_framing()              |
         |                                       |
         | if chunked        -> CHUNK_SIZE       |
         | else if length    -> BODY_CONTENT...  |
         | else              -> COMPLETE         |
         +---------------------------------------+

                 BODY_CONTENT_LENGTH branch
                 --------------------------

            +---------------------------+
            | parse_body()              |
            | - read body bytes         |
            | - append incrementally    |
            | - stop at content_length  |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | done ----------> COMPLETE


                 CHUNKED branch
                 --------------

            +---------------------------+
            | parse_chunk_size()        |
            | - read hex chunk size     |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | size > 0
               v
            +---------------------------+
            | parse_chunk_data()        |
            | - read chunk payload      |
            | - append to body          |
            | - expect trailing CRLF    |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | success
               v
            +---------------------------+
            | state = CHUNK_SIZE        |
            +---------------------------+
               | loop until chunk size 0
               v

            +---------------------------+
            | final chunk size == 0     |
            | state = CHUNK_TRAILERS    |
            +---------------------------+
                               |
                               v
            +---------------------------+
            | parse_chunk_trailers()    |
            | - parse trailer lines     |
            | - stop at empty line      |
            +---------------------------+
               | need more data -> return
               | error ---------> ERROR
               | success
               v
                     +----------------+
                     |   COMPLETE     |
                     +----------------+

Error path:
-----------
Any parse_* function
        |
        v
+------------------------------+
| set_error(code)              |
| - error_code = ...           |
| - state = ERROR              |
+------------------------------+
        |
        v
+------------------------------+
| caller stops parsing         |
| response layer builds        |
| matching HTTP error reply    |
+------------------------------+