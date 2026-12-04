*This project has been created as part of the 42 curriculum by aakritah, mdakni, anktiri.*

# Webserv

## Description

Webserv is a custom HTTP/1.1 server built from scratch in C++98 as part of the 42 curriculum. The project explores the fundamental mechanisms behind web servers, including network communication, I/O multiplexing, HTTP parsing, resource handling, and process management.

Our implementation relies on a single `poll()` event loop to manage multiple client connections concurrently. Its configuration system allows the server to host different websites, define routing rules, control resource access, and customize request handling.

The project also includes an interactive website served by Webserv itself, providing a visual overview of the server's architecture, an HTTP request tester, an uploaded files explorer, and a session demonstration.

### Features

| Area | Implementation |
| --- | --- |
| Networking | TCP sockets, non-blocking I/O, single `poll()` event loop, multiple listening ports, partial reads and writes, connection timeouts |
| HTTP | HTTP/1.1, request-line and header parsing, GET, POST and DELETE methods, Content-Length and chunked request bodies, response generation |
| Configuration | NGINX-inspired configuration, server and location blocks, body-size limits, allowed methods, custom roots, index files, redirects and error pages |
| Resource handling | Static file serving, binary uploads, configurable upload storage, file deletion, automatic directory listings and MIME types |
| CGI | Extension-based interpreter selection, environment variables, bidirectional pipes, process management, execution timeouts and output limits |
| Error handling | HTTP status codes, configurable error pages, malformed request handling and resource cleanup |
| Sessions (bonus) | Cookie-based identification, in-memory session storage, visit tracking, session reset and automatic expiration |
| Multiple CGI types (bonus) | Python and Bash execution, with configurable interpreters for additional extensions |
| Interactive website | Project overview, interactive execution flowchart, HTTP request tester, file gallery and session demonstration |


## Instructions

### Requirements

- Linux or a compatible Unix environment
- A C++ compiler supporting C++98
- GNU Make
- Python 3 and Bash for CGI execution
- A web browser
- curl for HTTP request testing

### Compilation

Compile the project from the root of the repository:

```bash
make
```

The Makefile generates an executable named `webserv`, using the following compilation flags:

```text
-Wall -Wextra -Werror -std=c++98
```

Available Makefile rules:

| Rule | Description |
| --- | --- |
| `make` | Compile the project |
| `make clean` | Remove object files |
| `make fclean` | Remove object files and the executable |
| `make re` | Rebuild the entire project |

### Execution

Start the server using the provided configuration file:

```bash
./webserv default.conf
```

A custom configuration file can also be provided:

```bash
./webserv path/to/config.conf
```

Run the executable from the repository root, as the configuration uses relative filesystem paths.

To stop the server, press `Ctrl+C`.

### Default Configuration

The provided `default.conf` defines two servers:

| Server | Address | Root | Purpose |
| --- | --- | --- | --- |
| Main server | `127.0.0.1:8080` | `www/Our_Site` | Interactive website and HTTP functionality demonstration |
| Testing server | `127.0.0.1:9090` | `www/YoupiBanane` | Compatibility testing with the provided tester |

#### Main Server — Port 8080

Open the following URL in a web browser:

```text
http://localhost:8080/
```

The website provides four interactive sections:

- **Project:** Project introduction, team presentation and interactive execution flowchart.
- **Request Tester:** Send GET, POST and DELETE requests, customize headers and bodies, inspect responses and copy equivalent curl commands.
- **Files:** Browse uploaded files using the server's autoindex functionality, preview resources, download files and prepare deletion requests.
- **Sessions:** Demonstrate cookie-based identification, visit counting and session reset.

The main server provides the following routes:

| Route | Methods | Description |
| --- | --- | --- |
| `/` | GET | Main website and static resources |
| `/uploads` | GET, POST, DELETE | File uploads, retrieval, deletion and directory listings |
| `/old-page` | GET | Permanent redirect to `/` |
| `/cgi-bin` | GET, POST | Python and Bash CGI execution |
| `/session` | GET | Built-in session management endpoint |

The maximum request body size is configured to `10M`.

#### Testing Server — Port 9090

The second server uses the `YoupiBanane` directory and is configured for compatibility testing.

| Route | Methods | Description |
| --- | --- | --- |
| `/` | GET | Static files with `index.html` as the default index |
| `/directory` | GET, POST | Static resources and CGI execution for `.bla` files |
| `/post_body` | POST | Request body handling with a 100-byte body limit |

Before starting the server on another machine, update the absolute path to `cgi_tester` in `default.conf` to match the repository's location.

Ensure that the tester binaries have execution permissions:

```bash
chmod +x www/tester www/cgi_tester
```

Run the tester against the second server:

```bash
./www/tester http://127.0.0.1:9090
```

### Configuration File

Webserv uses an NGINX-inspired configuration format consisting of `server` and `location` blocks.

#### Supported Directives

| Directive | Description |
| --- | --- |
| `host` | IP address on which the server listens |
| `listen` | Listening port |
| `client_max_body_size` | Maximum accepted request body size |
| `error_page` | Custom HTML page associated with an HTTP error status |
| `location` | Defines configuration rules for a URL path |
| `methods` | HTTP methods permitted within a location |
| `root` | Filesystem directory associated with a location |
| `index` | Default file served when requesting a directory |
| `autoindex` | Enables or disables automatic directory listings |
| `upload_enable` | Enables or disables file uploads |
| `upload_store` | Directory where uploaded files are stored |
| `return` | Defines an HTTP redirect |
| `cgi_ext` | Associates a file extension with a CGI interpreter |

#### Configuration Example

```nginx
server {
    host 127.0.0.1;
    listen 8080;
    client_max_body_size 10M;

    error_page 404 www/Our_Site/errors/404.html;
    error_page 500 www/Our_Site/errors/500.html;

    location / {
        methods GET;
        root www/Our_Site;
        index index.html;
    }

    location /uploads {
        methods GET POST DELETE;
        root www/Our_Site/uploads;
        upload_enable on;
        upload_store www/Our_Site/uploads;
        autoindex on;
    }

    location /old-page {
        methods GET;
        return 301 /;
    }

    location /cgi-bin {
        methods GET POST;
        root www/Our_Site/cgi-bin;
        cgi_ext .py /usr/bin/python3;
        cgi_ext .sh /bin/bash;
    }
}
```

## Architecture

Webserv separates its implementation into three main layers: network communication, HTTP protocol processing, and resource handling. These components work together through a single `poll()` event loop.

```text
                    Configuration
                          |
                          v
                   Bind and listen
                          |
                          v
              +----------------------+
              |  poll() event loop   |<-------------------+
              +----------------------+                    |
                   |            |                         |
             Client sockets   CGI pipes                   |
                   |            |                         |
                   v            |                         |
              HTTP parser       |                         |
                   |            |                         |
                   v            |                         |
              HttpRequest       |                         |
                   |            |                         |
                   v            |                         |
            Resource handling   |                         |
                   |            |                         |
        +----------+------------+-----------+             |
        |          |            |           |             |
       GET        POST        DELETE     Sessions         |
        |          |            |           |             |
        +----------+------------+-----------+             |
                   |            |                         |
              Static files     CGI                        |
              and generated    execution                  |
              content           |                         |
                   |            |                         |
                   +-----+------+                         |
                         |                                |
                    HttpResponse                          |
                         |                                |
                  Response builder                        |
                         |                                |
                    Send response                         |
                         |                                |
                         +--------------------------------+
```

Socket and CGI pipe operations are driven by readiness events. Regular disk files are accessed directly, as permitted by the Webserv subject (version 24.0, section IV.1).

### Core Components

| Component | Responsibilities |
| --- | --- |
| `src/core/server.cpp` | Socket initialization, connection management, I/O multiplexing, client timeouts, CGI pipe monitoring and child process cleanup |
| `src/http/config.cpp` | Server and location configuration structures and validation |
| `src/http/configParser.cpp` | Configuration file parsing and directive processing |
| `src/http/http.cpp` | Incremental HTTP request parsing, request validation and body processing |
| `src/http/http_helper.cpp` | HTTP parsing utilities and supporting functions |
| `src/http/response.cpp` | HTTP response serialization, status codes, headers, cookies and body framing |
| `src/Execution/Exec_Rsp.cpp` | Server and location selection, path resolution, GET, POST, DELETE, redirects, autoindex and resource error handling |
| `src/Execution/Exec_Cgi.cpp` | CGI environment construction, interpreter execution, pipe initialization and CGI response parsing |
| `src/http/session.cpp` | Session creation, cookie identification, session lookup, expiration and memory cleanup |

### Request Lifecycle

1. Load and validate the configuration file.
2. Initialize listening sockets for the configured servers.
3. Monitor sockets and CGI pipes through `poll()`.
4. Accept incoming client connections.
5. Receive and incrementally parse HTTP requests.
6. Select the appropriate server and longest matching location.
7. Validate the request path, method and applicable body-size limit.
8. Process the requested resource, execute CGI, or handle session requests.
9. Construct the HTTP response.
10. Send the response using readiness-driven socket operations.
11. Reuse or close the client connection as appropriate and release associated resources.

### CGI Architecture

CGI allows Webserv to execute external programs and return dynamically generated HTTP content.

```text
                   Webserv
                      |
              Prepare CGI environment
                      |
                    fork()
                      |
         +------------+------------+
         |                         |
    Parent process            Child process
         |                         |
         |                    CGI interpreter
         |                         |
         +---- stdin pipe -------->|
         |                         |
         |<--- stdout pipe --------+
         |                         |
    Collect output            Execute script
         |                         |
    Parse response             Terminate
         |
    Reap child process
         |
    Build HTTP response
```

The parent process manages CGI communication using non-blocking pipes monitored by the main event loop. CGI execution does not require a separate event loop.

Execution timeouts, output limits and child process cleanup prevent failed CGI programs from indefinitely occupying server resources.

### Session Management

The session system demonstrates how state can be maintained across otherwise stateless HTTP requests.

- Sessions are stored in memory using a server-side map.
- Each session receives a unique 32-character hexadecimal identifier.
- The identifier is transmitted through a `Session` cookie.
- Existing sessions are recognized by their cookie.
- Sessions track visits and last activity.
- Inactive sessions expire after 30 minutes.
- Automatic cleanup runs every 60 seconds.


## Resources

### References

- 42 Webserv subject, version 24.0 — project requirements, configuration and evaluation scope.
- [Beej's Guide to Network Programming](https://beej.us/guide/bgnet/html/#intro) — Socket programming and network communication.
- [CGI Programming on the World Wide Web — O'Reilly](https://www.oreilly.com/openbook/cgi/) — CGI fundamentals and execution.
- [RFC 7230 — HTTP/1.1: Message Syntax and Routing](https://datatracker.ietf.org/doc/html/rfc7230) — HTTP message structure, parsing and body framing.
- [RFC 3875 — Common Gateway Interface (CGI/1.1)](https://datatracker.ietf.org/doc/html/rfc3875) — CGI specifications and environment variables.
- [IANA HTTP Status Code Registry](https://www.iana.org/assignments/http-status-codes/) — HTTP response status codes.
- Linux manual pages — [poll(2)](https://man7.org/linux/man-pages/man2/poll.2.html), [socket(2)](https://man7.org/linux/man-pages/man2/socket.2.html), [fcntl(2)](https://man7.org/linux/man-pages/man2/fcntl.2.html), [execve(2)](https://man7.org/linux/man-pages/man2/execve.2.html), [waitpid(2)](https://man7.org/linux/man-pages/man2/waitpid.2.html).
- [NGINX HTTP Core Module Documentation](https://nginx.org/en/docs/http/ngx_http_core_module.html) — Server configuration and routing concepts.
- [What Happens Before the Backend Gets the Request](https://www.youtube.com/watch?v=gSQoA4SYhJY) — Network communication and the journey of an HTTP request before reaching the backend.
- [Deep Dive on How Static Files Are Served with HTTP](https://www.youtube.com/watch?v=rIcahiIklSk) — Understanding static file serving, kernel operations, sockets, filesystem access, memory management and zero-copy techniques.

### Use of AI

- Understanding HTTP semantics, routing, filesystem handling, CGI communication and session lifecycles.
- Planning the resource-handling flow and discussing integration between the server event loop, HTTP parser and response builder.
- Preparing stress tests, memory leak tests and functional tests to verify server stability and correctness.

