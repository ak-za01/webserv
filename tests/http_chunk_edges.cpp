#include "../inc/http/http.hpp"
#include <iostream>
#include <sstream>

static size_t checks = 0;
static size_t failures = 0;
static unsigned int seed = 0x42u;
static const std::string head = "POST /upload HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\n\r\n";
static const std::string next = "GET /next HTTP/1.1\r\nHost: localhost\r\n\r\n";

static void check(bool ok, const char *label){
    checks++;
    if (!ok){
        if (failures < 20)
            std::cerr << "FAIL: " << label << '\n';
        failures++;
    }
}

static std::string hex(size_t value){
    std::ostringstream out;
    out << std::hex << value;
    return out.str();
}

static unsigned int random_number(){
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

static void finished(HttpParser& parser, std::string& buffer,
    const std::string& body, const std::string& leftover){
    check(parser.is_complete() && !parser.has_error()
        && parser.get_error_code() == HttpParser::NO_ERROR, "completed request");
    check(parser.get_request().body == body, "body is exact, framing excluded");
    check(buffer == leftover, "following bytes untouched");
    parser.parse(buffer);
    check(parser.is_complete() && buffer == leftover, "COMPLETE remains terminal");
}

static void split_valid(const std::string& wire, const std::string& body){
    for (size_t split = 0; split <= wire.size(); split++){
        HttpParser parser(body.size());
        std::string buffer = wire.substr(0, split);
        parser.parse(buffer);
        check(!parser.has_error() && parser.is_complete() == (split == wire.size()), "no premature completion");
        buffer += wire.substr(split) + next;
        parser.parse(buffer);
        finished(parser, buffer, body, next);
        parser.reset();
        parser.parse(buffer);
        check(parser.is_complete() && parser.get_request().path == "/next" && buffer.empty(), "pipeline after reset");
    }
}

static void rejected_trailer(const std::string& prefix, const std::string& fields,
    const std::string& body){
    const std::string wire = prefix + fields + next;
    // Includes splitting the first trailer byte from the second byte.
    for (size_t split = 0; split <= wire.size(); split++){
        HttpParser parser(body.size());
        std::string buffer = wire.substr(0, split);
        parser.parse(buffer);
        buffer += wire.substr(split);
        parser.parse(buffer);
        check(parser.has_error() && parser.get_error_code() == HttpParser::BAD_REQUEST,
            "malformed trailer rejected with 400");
        check(parser.get_request().body == body, "trailer never added to body");
        check(buffer == fields + next, "rejected trailer and following request not consumed");
        check(parser.get_request().host == "localhost"
            && parser.get_request().headers.find("x-trailer") == parser.get_request().headers.end(),
            "trailer never alters initial headers");
        parser.parse(buffer);
        check(parser.has_error() && buffer == fields + next, "error stays terminal");
    }
}

static bool token_char(unsigned int c){
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9')
        || std::string("!#$%&'*+-.^_`|~").find(static_cast<char>(c)) != std::string::npos;
}

static void exhaustive_terminators(){
    // All two-byte field lines, including the empty-section CRLF boundary.
    for (size_t body_case = 0; body_case < 2; body_case++){
        const std::string body = body_case ? "data" : "";
        const std::string prefix = head + (body_case ? "4\r\ndata\r\n0\r\n" : "0\r\n");
        for (unsigned int a = 0; a < 256; a++){
            for (unsigned int b = 0; b < 256; b++){
                const std::string pair = std::string(1, static_cast<char>(a)) + static_cast<char>(b);
                const bool empty = a == '\r' && b == '\n';
                const bool field = token_char(a) && b == ':';
                const std::string suffix = "\r\n\r\n" + next;
                for (size_t fragmented = 0; fragmented < 2; fragmented++){
                    HttpParser parser(body.size());
                    std::string buffer = prefix;
                    if (fragmented){
                        buffer += pair[0];
                        parser.parse(buffer);
                        check(!parser.is_complete() && !parser.has_error(), "partial trailer line waits");
                        buffer += pair[1];
                    }
                    else
                        buffer += pair;
                    buffer += suffix;
                    parser.parse(buffer);
                    if (empty || field)
                        finished(parser, buffer, body, empty ? suffix : next);
                    else{
                        check(parser.has_error() && parser.get_error_code() == HttpParser::BAD_REQUEST,
                            "malformed two-byte field line rejected");
                        check(buffer == pair + suffix, "bad field line not consumed");
                        check(parser.get_request().body == body, "field line not body data");
                    }
                }
            }
        }
    }
    std::cout << "Exhaustive two-byte trailer lines: 262144 parser runs\n";
}

static void trailer_cases(){
    const char *fields[] = {
        "X-Trailer: value\r\n\r\n",
        "X-Trailer: one\r\nX-Trailer: two\r\n\r\n",
        "Content-Length: 999\r\n\r\n", "Transfer-Encoding: gzip\r\n\r\n",
        "Host: attacker\r\n\r\n", "X-Trailer:\r\n\r\n",
        "Bad@: value\r\n\r\n", "MissingColon\r\n\r\n",
        " Fold: value\r\n\r\n", "\tFold: value\r\n\r\n",
        "X-Trailer: va\001lue\r\n\r\n", "X-Trailer: value\n\n"
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++){
        if (i < 6){
            split_valid(head + "0\r\n" + fields[i], "");
            split_valid(head + "4\r\ndata\r\n0\r\n" + fields[i], "data");
        }
        else{
            rejected_trailer(head + "0\r\n", fields[i], "");
            rejected_trailer(head + "4\r\ndata\r\n0\r\n", fields[i], "data");
        }
    }
    const std::string announced = "POST /upload HTTP/1.1\r\nHost: localhost\r\n"
        "Transfer-Encoding: chunked\r\nTrailer: X-Trailer\r\n\r\n";
    split_valid(announced + "0\r\nX-Trailer: value\r\n\r\n", "");
    split_valid(announced + "0\r\n\r\n", "");
    // Large fields and many fields are consumed without storing metadata.
    std::string huge = "X-Trailer: " + std::string(1024 * 1024, 'a') + "\r\n\r\n";
    HttpParser parser(4);
    std::string buffer = head + "4\r\ndata\r\n0\r\n" + huge + next;
    parser.parse(buffer);
    finished(parser, buffer, "data", next);
    check(parser.get_request().headers.count("x-trailer") == 0, "1 MiB trailer discarded");
    huge.clear();
    for (size_t i = 0; i < 10000; i++)
        huge += "X-Trailer: value\r\n";
    huge += "\r\n";
    parser.reset();
    buffer = head + "0\r\n" + huge + next;
    parser.parse(buffer);
    finished(parser, buffer, "", next);
    check(parser.get_request().headers.count("x-trailer") == 0, "10000 trailer fields discarded");
    parser.reset();
    buffer = head + "0\r\nHost: attacker\r\nContent-Length: 999\r\nTransfer-Encoding: gzip\r\n\r\n" + next;
    parser.parse(buffer);
    finished(parser, buffer, "", next);
    check(parser.get_request().host == "localhost"
        && parser.get_request().headers.find("host")->second == "localhost"
        && parser.get_request().headers.count("content-length") == 0
        && parser.get_request().headers.find("transfer-encoding")->second == "chunked",
        "discarded fields do not override original headers or framing");
    std::cout << "Trailer cases: announced/unannounced, multiple, malformed, oversized\n";
}

static void framing_cases(){
    split_valid(head + "0\r\n\r\n", "");
    split_valid(head + "0000\r\n\r\n", "");
    split_valid(head + "0;name=value\r\n\r\n", "");
    split_valid(head + "4\r\ndata\r\n0\r\n\r\n", "data");
    split_valid(head + "1\r\na\r\n1\r\nb\r\n0\r\n\r\n", "ab");
    std::string binary = "0\r\n\r\nX-Trailer: value\r\n" + next;
    binary += '\0';
    binary += static_cast<char>(255);
    split_valid(head + hex(binary.size()) + "\r\n" + binary + "\r\n0\r\n\r\n", binary);
    // Text after the final empty line is subsequent input, not a trailer.
    HttpParser parser(4);
    std::string suffix = "X-Trailer: value\r\n\r\n" + next;
    std::string buffer = head + "4\r\ndata\r\n0\r\n\r\n" + suffix;
    parser.parse(buffer);
    finished(parser, buffer, "data", suffix);
    parser.reset();
    parser.parse(buffer);
    check(parser.has_error() && parser.get_error_code() == HttpParser::BAD_REQUEST,
        "stray field after completed request is an invalid next request");
    parser.reset();
    buffer = "POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 4\r\n\r\ndata" + suffix;
    parser.parse(buffer);
    finished(parser, buffer, "data", suffix);
    const char *prefixes[] = {"", "0", "0\r", "0\r\n", "0\r\n\r", "4\r\ndata", "4\r\ndata\r", "0\r\nX-Partial: yes\r\n", "0\r\nX-Partial: yes"};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++){
        parser.reset();
        buffer = head + prefixes[i];
        parser.parse(buffer);
        const std::string saved = buffer;
        for (size_t n = 0; n < 10; n++)
            parser.parse(buffer);
        check(!parser.has_error() && !parser.is_complete() && buffer == saved,
            "incomplete framing waits without consuming extra bytes");
    }
    const char *sizes[] = {"g", "-1", "+1", "0x1", " 0", "0 ", "", "ffffffffffffffffffffffffffffffff"};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++){
        parser.reset();
        buffer = head + sizes[i] + "\r\n\r\n";
        parser.parse(buffer);
        check(parser.has_error() && parser.get_error_code() == HttpParser::BAD_REQUEST, "bad chunk size");
    }
    parser.reset();
    buffer = head + "3\r\nabc\r\n2\r\nde\r\n0\r\nX-Trailer: yes\r\n\r\n";
    parser.parse(buffer);
    check(parser.get_error_code() == HttpParser::CONTENT_TOO_LARGE, "413 occurs before later trailer rejection");
    std::cout << "Framing cases: binary payload, truncation, sizes, body limits, extra bytes\n";
}

static void repeated_random_receives(){
    const std::string wire = head + "2\r\nab\r\n2\r\ncd\r\n0\r\n\r\n";
    HttpParser parser(4);
    for (size_t trial = 0; trial < 20000; trial++){
        parser.reset();
        const bool reject = trial % 3 == 2;
        const std::string tail = reject ? "MissingColon\r\n\r\n"
            : (trial % 3 == 1 ? "X-Trailer: v\r\n\r\n" : "\r\n");
        const std::string message = wire.substr(0, wire.size() - 2) + tail + next;
        std::string buffer;
        for (size_t offset = 0; offset < message.size(); ){
            size_t n = 1 + random_number() % 23;
            if (n > message.size() - offset)
                n = message.size() - offset;
            buffer.append(message, offset, n);
            offset += n;
            parser.parse(buffer);
        }
        if (reject){
            check(parser.has_error() && parser.get_error_code() == HttpParser::BAD_REQUEST,
                "random receives reject malformed trailer");
            check(parser.get_request().body == "abcd" && buffer == tail + next, "random rejected remainder");
        }
        else{
            finished(parser, buffer, "abcd", next);
            parser.reset();
            parser.parse(buffer);
            check(parser.is_complete() && buffer.empty(), "random pipeline reuse");
        }
    }
    std::cout << "Random receives: 20000 requests, seed 0x42, reset after success/error\n";
}

static void version_cases(){
    const char *versions[] = {"HTTP/1.1", "HTTP/1.0", "HTTP/2.0", "HTTP/x.y", "", "HTTP/1.1 extra"};
    const HttpParser::ErrorCode expected[] = {
        HttpParser::NO_ERROR, HttpParser::HTTP_VERSION_NOT_SUPPORTED,
        HttpParser::HTTP_VERSION_NOT_SUPPORTED, HttpParser::BAD_REQUEST,
        HttpParser::BAD_REQUEST, HttpParser::BAD_REQUEST
    };
    for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); i++){
        HttpParser parser(0);
        std::string buffer = std::string("GET / ") + versions[i] + "\r\nHost: localhost\r\n\r\n";
        parser.parse(buffer);
        check((i == 0 ? parser.is_complete() : parser.has_error())
            && parser.get_error_code() == expected[i], "HTTP version status");
    }
}

static void split_error(const std::string& wire, HttpParser::ErrorCode expected,
    size_t limit, const char *label){
    for (size_t split = 0; split <= wire.size(); split++){
        HttpParser parser(limit);
        std::string buffer = wire.substr(0, split);
        parser.parse(buffer);
        buffer += wire.substr(split);
        parser.parse(buffer);
        check(parser.has_error() && parser.get_error_code() == expected, label);
        const std::string saved = buffer;
        parser.parse(buffer);
        check(buffer == saved && parser.has_error(), "error does not consume more bytes");
    }
}

static void content_length_cases(){
    const std::string post = "POST /upload HTTP/1.1\r\nHost: localhost\r\n";
    split_valid(post + "Content-Length: 0\r\n\r\n", "");
    split_valid(post + "Content-Length: 04, 4\r\nContent-Length: 004\r\n\r\ndata", "data");
    std::string binary;
    for (unsigned int i = 0; i < 256; i++)
        binary += static_cast<char>(i);
    split_valid(post + "Content-Length: 256\r\n\r\n" + binary, binary);
    const char *bad_lengths[] = {"", "-1", "+1", "1x", "1 0", "1,2", "1,", ",1", "1,,1"};
    for (size_t i = 0; i < sizeof(bad_lengths) / sizeof(bad_lengths[0]); i++)
        split_error(post + "Content-Length: " + bad_lengths[i] + "\r\n\r\n",
            HttpParser::BAD_REQUEST, 4, "invalid Content-Length");
    std::ostringstream maximum;
    maximum << std::numeric_limits<size_t>::max();
    split_error(post + "Content-Length: " + maximum.str() + "0\r\n\r\n",
        HttpParser::BAD_REQUEST, 4, "decimal overflow");
    split_error(post + "Content-Length: " + maximum.str() + "\r\n\r\n",
        HttpParser::CONTENT_TOO_LARGE, 4, "maximum size_t exceeds configured limit");
    split_error(post + "Content-Length: 5\r\n\r\n",
        HttpParser::CONTENT_TOO_LARGE, 4, "body limit checked before payload arrives");
    split_error(post + "Content-Length: 1\r\n\r\nx",
        HttpParser::CONTENT_TOO_LARGE, 0, "zero body limit");
    split_error(post + "Content-Length: 4\r\nContent-Length: 5\r\n\r\n",
        HttpParser::BAD_REQUEST, 4, "conflicting duplicate Content-Length");
    split_error(post + "Content-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n",
        HttpParser::BAD_REQUEST, 4, "Content-Length with Transfer-Encoding");
    std::cout << "Content-Length: duplicate values, binary bytes, overflow, limits, split reads\n";
}

static void request_and_header_cases(){
    const char *invalid[] = {
        "GET\r\n", "GET /\r\n", " / HTTP/1.1\r\n", "GE@T / HTTP/1.1\r\n",
        "GET relative HTTP/1.1\r\n", "GET /a\tb HTTP/1.1\r\n",
        "GET / HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nHOST: b\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: []\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: [::g]\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: [::1]:abc\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nFolded\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\n X: value\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nBad@: value\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nX: va\001lue\r\n\r\n"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
        split_error(invalid[i], HttpParser::BAD_REQUEST, 4, "malformed request/header");
    const std::string wire = "BANANA /item?a=1&b=2 HTTP/1.1\r\n"
        "hOsT:\t[2001:db8::1]:8080 \t\r\nX-Test: one\r\nx-test:\ttwo \t\r\n\r\n";
    split_valid(wire, "");
    HttpParser parser(0);
    std::string buffer = wire;
    parser.parse(buffer);
    const HttpRequest& request = parser.get_request();
    check(request.method == "BANANA" && request.target == "/item?a=1&b=2"
        && request.path == "/item" && request.queryString == "a=1&b=2", "method/target/query extraction");
    check(request.host == "2001:db8::1" && request.port == "8080", "bracketed host and port");
    std::map<std::string, std::string>::const_iterator it = request.headers.find("x-test");
    check(it != request.headers.end() && it->second == "one,two", "header normalization, OWS, duplicate combination");
    const char *encodings[] = {"", "gzip", "gzip,chunked", "chunked,chunked", "chunked,gzip", "chunked,"};
    for (size_t i = 0; i < sizeof(encodings) / sizeof(encodings[0]); i++)
        split_error(std::string("POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: ")
            + encodings[i] + "\r\n\r\n", HttpParser::BAD_REQUEST, 4, "unsupported/malformed Transfer-Encoding");
    std::cout << "Requests/headers: syntax, Host, custom methods, normalization, Transfer-Encoding\n";
}

static void reset_and_mixed_pipeline(){
    const char *prefixes[] = {
        "GE", "GET / HTTP/1.1\r\nHost: loc",
        "POST / HTTP/1.1\r\nHost: a\r\nContent-Length: 4\r\n\r\nab"
    };
    std::vector<std::string> inputs(prefixes, prefixes + 3);
    inputs.push_back(head + "4");
    inputs.push_back(head + "4\r\nab");
    inputs.push_back(head + "4\r\ndata\r\n0\r\nX-Test: partial");
    inputs.push_back(next);
    inputs.push_back("BAD\r\n");
    for (size_t i = 0; i < inputs.size(); i++){
        HttpParser parser(4);
        std::string buffer = inputs[i];
        parser.parse(buffer);
        const std::string saved = buffer;
        parser.reset();
        const HttpRequest& request = parser.get_request();
        check(buffer == saved && parser.get_state() == HttpParser::REQUEST_LINE
            && parser.get_error_code() == HttpParser::NO_ERROR, "reset preserves caller buffer and clears state/error");
        check(request.method.empty() && request.target.empty() && request.path.empty()
            && request.queryString.empty() && request.version.empty() && request.headers.empty()
            && request.body.empty() && request.host.empty() && request.port.empty(), "reset clears every request field");
        // Explicitly discard cancelled input; reset itself must never do this.
        buffer = head + "4\r\ndata\r\n0\r\n\r\n";
        parser.parse(buffer);
        finished(parser, buffer, "data", "");
        parser.reset();
        buffer = head + "5\r\nabcde";
        parser.parse(buffer);
        check(parser.get_error_code() == HttpParser::CONTENT_TOO_LARGE, "reset retains body-size configuration");
    }
    const std::string requests[] = {next,
        "POST /upload HTTP/1.1\r\nHost: a\r\nContent-Length: 4\r\n\r\ndata",
        "DELETE /file HTTP/1.1\r\nHost: a\r\n\r\n",
        head + "2\r\nab\r\n2\r\ncd\r\n0\r\nX-Trailer: ignored\r\n\r\n"};
    const char *methods[] = {"GET", "POST", "DELETE", "POST"};
    const char *bodies[] = {"", "data", "", "abcd"};
    std::string wire;
    for (size_t i = 0; i < 1000; i++)
        wire += requests[i % 4];
    HttpParser parser(4);
    std::string buffer;
    size_t completed = 0;
    for (size_t offset = 0; offset < wire.size(); ){
        size_t n = 1 + random_number() % 127;
        if (n > wire.size() - offset)
            n = wire.size() - offset;
        buffer.append(wire, offset, n);
        offset += n;
        while (true){
            parser.parse(buffer);
            check(!parser.has_error(), "mixed pipeline accepted");
            if (!parser.is_complete())
                break;
            check(parser.get_request().method == methods[completed % 4]
                && parser.get_request().body == bodies[completed % 4], "mixed pipeline stays in order");
            completed++;
            parser.reset();
        }
    }
    check(completed == 1000 && buffer.empty(), "all 1000 mixed requests consumed exactly");
    std::cout << "Lifecycle: reset in every state and 1000 mixed pipelined requests\n";
}

int main()
{
    content_length_cases();
    request_and_header_cases();
    reset_and_mixed_pipeline();
    version_cases();
    exhaustive_terminators();
    trailer_cases();
    framing_cases();
    repeated_random_receives();
    std::cout << "Checks: " << checks << "; failures: " << failures << '\n';
    return failures != 0;
}
