# Webserv Config Parser Architecture

This config system converts a `.conf` file into a validated C++ object that the rest of Webserv can use directly.

## Main classes

- `ConfigParser` reads and parses the configuration file.
- `Config` stores all parsed servers.
- `ServerConfig` stores one `server` block.
- `LocationConfig` stores one `location` block.

## Parsing flow

Creating:

```cpp
Config config(filename);
```

automatically runs the complete configuration pipeline.

`ConfigParser` first reads the file into a string, then tokenizes it into values such as:

```text
server
{
listen
8080
;
}
```

Comments beginning with `#` are ignored during tokenization.

The parser walks through the tokens using `_pos`, `currentToken()`, `advance()`, and `expect()`.

## Directive dispatch

Instead of using a large `if / else if` chain, directives are connected to parsing functions using member-function pointer maps.

Example:

```cpp
_serverHandlers["listen"] = &ConfigParser::parseListen;
_locationHandlers["root"] = &ConfigParser::parseRoot;
```

Each directive is therefore sent directly to its dedicated parsing function.

## Object construction

While parsing:

```mermaid
flowchart LR
    ServerBlock["server block"] --> Server["ServerConfig"]
    LocationBlock["location block"] --> Location["LocationConfig"]
```

Each completed location is added to its server, and each completed server is added to `Config`.

The final structure is:

```mermaid
flowchart TD
    Config["Config"] --> Servers["vector&lt;ServerConfig&gt;"]
    Servers --> Locations["vector&lt;LocationConfig&gt;"]
```

## Duplicate handling

Single-value directives such as `listen`, `host`, `root`, and `index` are rejected if they appear more than once.

Repeatable directives such as `error_page` and `cgi_ext` are allowed, but duplicate keys are rejected.

## Value conversion

Some values are converted before being stored.

```conf
listen 8080;
```

stores `8080` as an integer.

```conf
client_max_body_size 20M;
```

is converted to bytes and stored as a `size_t`.

## Validation

After parsing finishes, semantic validation runs:

```mermaid
flowchart TD
    Config["Config::validate()"] --> Server["ServerConfig::validate()"]
    Server --> Location["LocationConfig::validate()"]
```

Validation checks things such as valid HTTP methods, location paths, upload/CGI configuration, required server fields, duplicate locations, and duplicate `host:port` endpoints.

If validation fails, an exception is thrown and the server does not start.

## Runtime access

After parsing and validation succeed, the rest of Webserv accesses the configuration through getters:

```cpp
config.getServers();
server.getPort();
server.getLocations();
location.getMethods();
location.getRoot();
```

This allows the runtime to work with structured C++ objects instead of parsing configuration text again.

## Flow diagram

```mermaid
flowchart TD
    Create["Config(filename)"] --> Parser["ConfigParser"]
    Parser --> Read["readFile()"] --> Tokenize["tokenize()"]
    Tokenize --> ParseConfig["parseConfig()"] --> ParseServer["parseServer()"]
    ParseServer --> ServerDirective{"Server directive?"}
    ParseServer --> LocationFound{"location found?"}
    ServerDirective -->|yes| ParseDirective["parseServerDirective()"]
    ParseDirective --> ServerHandlers["_serverHandlers map"]
    ServerHandlers --> FillServer["Fill ServerConfig"]
    LocationFound -->|yes| ParseLocation["parseLocation()"]
    ParseLocation --> CreateLocation["LocationConfig created"]
    CreateLocation --> LocationDirective["parseLocationDirective()"]
    LocationDirective --> LocationHandlers["_locationHandlers map"]
    LocationHandlers --> FillLocation["Fill LocationConfig"]
    FillLocation --> AddLocation["server.addLocation()"]
    FillServer --> AddServer["config.addServer()"]
    AddLocation --> AddServer
    AddServer --> Config["Config"] --> ValidateConfig["Config::validate()"]
    ValidateConfig --> ValidateServer["ServerConfig::validate()"]
    ValidateServer --> ValidateLocation["LocationConfig::validate()"]
    ValidateLocation --> Valid{"Validation OK?"}
    Valid -->|no| Error["throw error"]
    Valid -->|yes| Ready["Valid Config object"]
    Ready --> Getters["Access via getters"] --> Runtime["Webserv runtime"]
```

## Summary

```mermaid
flowchart TD
    File["Config file"] --> Read["Read"] --> Tokenize["Tokenize"]
    Tokenize --> Parse["Parse"] --> Build["Build objects"]
    Build --> Validate["Validate"] --> Ready["Ready-to-use Config object"]
```
