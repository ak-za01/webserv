# Configuration architecture — evaluation notes

Reviewed against the current source on 2026-12-04. Use the [root README](../README.md)
for building, running, and the complete default configuration. Read these notes
first, then [HTTP requests](HTTP_REQUEST_MESSAGE_PARSER.md), then
[responses and execution](HTTP_RESPONSE_GENERATION.md).

## Explain it in 30 seconds

“`Config(filename)` reads and tokenizes the file, parses server/location blocks
into C++ objects, applies location body-size defaults, and validates the result.
We reject bad configuration before opening listening sockets. At runtime, the
listener identifies the server and the normalized request path selects the
longest matching location.”

## Files and objects to remember

| Source | What to show the evaluator |
| --- | --- |
| [configParser.cpp](../src/http/configParser.cpp) | Tokenization, grammar, directive dispatch, required arguments, numeric conversion. |
| [config.cpp](../src/http/config.cpp) | Object defaults, inheritance, semantic validation, duplicate endpoints. |
| [config.hpp](../inc/http/config.hpp) | `Config` owns servers; each `ServerConfig` owns locations and error pages; each `LocationConfig` owns its rules. |
| [server.cpp](../src/core/server.cpp) | `main()`, `add_listener()`, and the initial parser body limit. |
| [Exec_Rsp.cpp](../src/Execution/Exec_Rsp.cpp) | `ft_select_server()`, `ft_select_location()`, and the final location body-limit check. |

## Construction flow

```mermaid
flowchart TD
    Main["main: Config cfg(filename)"] --> Read["readFile: file to _content"]
    Read --> Tokens["tokenize: _content to _tokens"]
    Tokens --> Parse["parseConfig / parseServer / parseLocation"]
    Parse --> Defaults["applyLocationDefaults at end of each server"]
    Defaults --> Validate["Config::validate -> ServerConfig::validate -> LocationConfig::validate"]
    Validate -->|valid| Runtime["connection_handler -> add_listener"]
    Validate -->|invalid| Error["throw; main reports error"]
```

`parse()` releases `_content` after tokenization; `_tokens` and `_pos` drive the
remaining parse. `currentToken()` reads, `advance()` moves, and `expect()` checks
an exact grammar token before moving. No configuration text is parsed per request.

### Token rules and directive dispatch

Whitespace separates tokens. `{`, `}`, and `;` are their own tokens. `#` begins a
comment through the newline. Quotes and backslash escapes are rejected.

`hasValue()` requires an available token other than `;`, `{`, or `}`. It guards
every required argument, including a location path and both values of `return`,
`error_page`, and `cgi_ext`. Therefore `root ; ;` fails at the missing root value,
not at a later unrelated directive. EOF while expecting a value also fails.

Two maps associate directive names with member-function pointers:

```cpp
_locationHandlers["root"] = &ConfigParser::parseRoot;
_serverHandlers["listen"] = &ConfigParser::parseListen;
```

The appropriate handler consumes the keyword, arguments, and final semicolon.
Unknown directives are rejected. `methods` alone reads a nonempty list until `;`;
braces cannot be method values. `server_name` is not in the supported grammar.

## Rules by scope

| Scope / directive | Current rule |
| --- | --- |
| Server `listen` | One integer port, 1–65535. |
| Server `host` | Numeric IPv4 with four decimal octets, each 0–255; stored as text and numeric `_ip`. |
| Server/location `client_max_body_size` | Nonnegative integer bytes, optionally `K`, `M`, `G` (case-insensitive), using powers of 1024; invalid digits and overflow fail. |
| Server `error_page` | Code 400–599 and one path; duplicate codes and `.`/`..` path segments fail. |
| `location <path>` | Starts with `/`; no `.`/`..` segments or empty interior segments; no duplicate paths within a server. |
| Location `methods` | At least one of GET, POST, DELETE; duplicates fail. |
| Location `root` / `index` | Root required unless redirecting. Optional index must be a simple filename, not `/...`, `.` or `..`. |
| Location `autoindex` | `on` or `off`; defaults to off. |
| Location `upload_enable` / `upload_store` | Enable defaults to off; enabled uploads require a store, and a store with uploads disabled fails. |
| Location `return` | Explicit code must be 301 or 302 and must have a target. Internal default 0 means absent; explicit `return 0` fails. |
| Location `cgi_ext` | Extension starts with `.`, has a suffix, and has no slash/additional dot. Interpreter starts with `/` and has no `.`/`..` segments. |

Each server requires `listen`, `host`, and at least one location. A config requires
at least one server. Most directives cannot repeat in the same block. `error_page`
and `cgi_ext` can repeat with distinct keys. `Config::validate()` rejects duplicate
numeric `(IP, port)` endpoints, even if their textual IP spellings differ.

Configuration validation does not open roots, error-page files, or interpreters.
The execution layer checks the relevant files when serving a request. For CGI,
`ft_cgi_handle_path()` then checks that the interpreter is a regular executable file.

**Redirect validation is deliberately limited in this code:** `validateReturn()`
rejects empty targets and literal CR/LF. For lowercase `http://` or `https://`, it
rejects a missing first authority character or one equal to `/`, `?`, `#`, or `:`.
It is not a complete URL validator or a general control-byte validator. Do not
claim that every malformed absolute URL is rejected. The tokenizer handles
whitespace and `#` before this check.

## Body-limit inheritance and runtime enforcement

`ServerConfig` and `LocationConfig` start with a limit of 0. A location also has
`_hasMaxBodySize`, initially false. Parsing a location's explicit limit sets it
true, including an explicit `0`. At the end of the server block,
`applyLocationDefaults()` copies the server limit only into locations where this
flag is false. It works even if the server directive appears after its locations.

```nginx
server {
    listen 9090;
    host 127.0.0.1;
    client_max_body_size 1M;
    location / { methods GET; root www/YoupiBanane; }
    location /post_body {
        methods POST;
        root www/YoupiBanane;
        client_max_body_size 100;
    }
}
```

Here `/` inherits 1,048,576 bytes; `/post_body` keeps 100 bytes. An explicit zero
allows no body bytes; it does not mean unlimited.

There are **two runtime checks**:

1. `add_listener()` takes the maximum of the server limit and all its effective
   location limits. `add_client()` gives that ceiling to `parser.setMaxBodySize()`.
   The parser can reject an oversized Content-Length or chunk declaration early.
2. After a full request is parsed and its location selected,
   `ft_handle_resource()` compares the body with that location's exact limit and
   returns 413 when it is too large.

The larger parser ceiling permits locations with larger overrides. A request
exceeding a smaller location limit can therefore be fully buffered before the
execution check rejects it. Neither check changes the configured inheritance.

## How the configuration becomes a route

`ft_select_server()` matches `req.localHost` and `req.localPort`, which the event
loop supplies from the accepting listener. It does not select a virtual host from
the client's Host header. There is no `server_name` routing.

`ft_validate_path()` normalizes the decoded request path before location lookup.
`ft_select_location()` chooses the longest prefix that ends at a path boundary:
`/uploads` matches `/uploads/a.txt`, but not `/uploadsXYZ`.

The matched location prefix is removed before joining the remaining URL suffix
with `root`. For example:

```text
location /uploads, root www/Our_Site/uploads
request /uploads/a.txt -> www/Our_Site/uploads/a.txt
```

Uploads use the same suffix with `upload_store`; they do not simply append the
entire request path to the store. Config paths are resolved from the process's
working directory unless they are absolute.

## Questions to rehearse

- **Why separate parsing and validation?** Parsing checks grammar and builds
  objects; validation checks whether the assembled rules are usable together.
- **Why member-function maps?** They keep directive dispatch separate from each
  directive's argument parser, in C++98 without external libraries.
- **Why a flag in addition to the body limit?** Otherwise omitted and explicitly
  configured zero would be indistinguishable during inheritance.
- **Why validate redirect/error codes while parsing?** An explicit `return 0`
  cannot hide behind the internal “no redirect” default; invalid error codes are
  rejected before storage.
- **Does CGI config validation prove execution will succeed?** No. It checks the
  mapping's syntax; existence and executability are checked at request time.
- **Does Host choose the server?** No. This implementation uses the local listener
  endpoint; Host is parsed separately and is also useful to CGI.

For a short review, trace `Config::Config()`, `parseServer()`, `hasValue()`,
`applyLocationDefaults()`, and the two runtime body-limit checks in that order.
