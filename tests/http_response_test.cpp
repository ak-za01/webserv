#include "../inc/http/response.hpp"
#include <vector>
#include <limits>
#include <locale>
#include <exception>

// Independent wire checks: do not reuse request-parser helpers as the oracle.
struct Wire {
    int status;
    std::string phrase;
    std::vector<std::pair<std::string, std::string> > headers;
    std::string body;
};
static size_t checks = 0;
static size_t failures = 0;
static size_t group_failures = 0;
static unsigned int random_state = 0x7230u;

static std::string decimal(size_t n){
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << n;
    return out.str();
}
static std::string lower(std::string s){
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] >= 'A' && s[i] <= 'Z')
            s[i] = static_cast<char>(s[i] + 'a' - 'A');
    return s;
}
static bool token(unsigned char c){
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9')
        || std::string("!#$%&'*+-.^_`|~").find(static_cast<char>(c)) != std::string::npos;
}
static bool value_byte(unsigned char c){
    return c == '\t' || (c >= 32 && c != 127);
}
static bool size_value(const std::string& s, size_t& n){
    n = 0;
    if (s.empty()) return false;
    for (size_t i = 0; i < s.size(); i++){
        if (s[i] < '0' || s[i] > '9') return false;
        size_t digit = s[i] - '0';
        if (n > (std::numeric_limits<size_t>::max() - digit) / 10) return false;
        n = n * 10 + digit;
    }
    return true;
}
static bool decode(const std::string& raw, Wire& wire){
    wire.headers.clear();
    wire.body.clear();
    const size_t first = raw.find("\r\n");
    const size_t end = raw.find("\r\n\r\n");
    if (first == std::string::npos || end == std::string::npos || first > end) return false;
    const std::string line = raw.substr(0, first);
    if (line.size() < 13 || line.compare(0, 9, "HTTP/1.1 ") != 0 || line[12] != ' ') return false;
    wire.status = 0;
    for (size_t i = 9; i < 12; i++){
        if (line[i] < '0' || line[i] > '9') return false;
        wire.status = wire.status * 10 + line[i] - '0';
    }
    wire.phrase = line.substr(13);
    for (size_t i = 0; i < wire.phrase.size(); i++)
        if (!value_byte(static_cast<unsigned char>(wire.phrase[i]))) return false;
    for (size_t pos = first + 2; pos < end; ){
        const size_t eol = raw.find("\r\n", pos);
        if (eol == std::string::npos || eol > end) return false;
        const size_t colon = raw.find(':', pos);
        if (colon == std::string::npos || colon == pos || colon >= eol) return false;
        for (size_t i = pos; i < colon; i++)
            if (!token(static_cast<unsigned char>(raw[i]))) return false;
        for (size_t i = colon + 1; i < eol; i++)
            if (!value_byte(static_cast<unsigned char>(raw[i]))) return false;
        size_t start = colon + 1;
        size_t finish = eol;
        while (start < finish && (raw[start] == ' ' || raw[start] == '\t')) start++;
        while (finish > start && (raw[finish - 1] == ' ' || raw[finish - 1] == '\t')) finish--;
        wire.headers.push_back(std::make_pair(lower(raw.substr(pos, colon - pos)), raw.substr(start, finish - start)));
        pos = eol + 2;
    }
    wire.body = raw.substr(end + 4);
    return true;
}
static size_t count(const Wire& wire, const std::string& name){
    size_t n = 0;
    for (size_t i = 0; i < wire.headers.size(); i++)
        if (wire.headers[i].first == name) n++;
    return n;
}
static std::string field(const Wire& wire, const std::string& name){
    for (size_t i = 0; i < wire.headers.size(); i++)
        if (wire.headers[i].first == name) return wire.headers[i].second;
    return "";
}
static bool framed(const std::string& raw, size_t payload_size, bool file_mode){
    Wire wire;
    if (!decode(raw, wire)) return false;
    if (wire.status == 204)
        return count(wire, "content-length") == 0 && count(wire, "transfer-encoding") == 0 && wire.body.empty();
    size_t size;
    return count(wire, "content-length") == 1 && count(wire, "transfer-encoding") == 0
        && size_value(field(wire, "content-length"), size) && size == payload_size
        && (file_mode ? wire.body.empty() : wire.body.size() == size);
}
static void check(bool ok, const std::string& label){
    checks++;
    if (!ok){
        failures++;
        if (group_failures < 8) std::cout << "  FAIL: " << label << '\n';
        group_failures++;
    }
}
static void group(const char *name){
    if (group_failures > 8) std::cout << "  ... " << group_failures - 8 << " further failures in this group\n";
    group_failures = 0;
    std::cout << "\n[" << name << "]\n";
}
static HttpResponse response(int status, const std::string& body){
    HttpResponse r;
    r.status_code = status;
    r.body = body;
    r.body_fd = -1;
    r.body_size = body.size();
    return r;
}
static bool refused(HttpResponseBuilder& builder, HttpResponse& r, std::string& raw){
    try { raw = builder.build(r); }
    catch (const std::exception&) { return true; }
    return raw.empty();
}

static void status_and_body_tests(){
    group("Supported status lines and inline bodies: RFC 7230 3, 3.1.2, 3.3.2");
    HttpResponseBuilder builder;
    const int codes[] = {200,201,204,301,302,400,403,404,405,413,500,501,505};
    const char *phrases[] = {"OK","Created","No Content","Moved Permanently","Found","Bad Request",
        "Forbidden","Not Found","Method Not Allowed","Content Too Large","Internal Server Error",
        "Not Implemented","HTTP Version Not Supported"};
    for (size_t i = 0; i < 13; i++){
        HttpResponse r = response(codes[i], "example");
        const std::string raw = builder.build(r);
        Wire wire;
        const bool parsed = decode(raw, wire);
        check(parsed && wire.status == codes[i] && wire.phrase == phrases[i], "mapped status and project reason phrase");
        check(framed(raw, codes[i] == 204 ? 0 : 7, false), "supported status framing");
        check(parsed && wire.body == (codes[i] == 204 ? "" : "example"), "exact payload");
    }
    // This fallback is a project policy, not an RFC requirement.
    const int unknown[] = {-1,0,99,100,101,202,304,418,599,600,799,1000};
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++){
        HttpResponse r = response(unknown[i], "fallback");
        Wire wire;
        check(decode(builder.build(r), wire) && wire.status == 500
            && r.status_code == 500 && wire.body == "fallback", "unmapped status falls back to 500");
    }
    const std::string special[] = {"", "a", "\r\n\r\nHTTP/1.1 200 OK\r\nX: value\r\n", "0\r\n\r\n", "caf\xc3\xa9"};
    for (size_t i = 0; i < sizeof(special) / sizeof(special[0]); i++){
        HttpResponse r = response(200, special[i]);
        Wire wire;
        const std::string raw = builder.build(r);
        check(framed(raw, special[i].size(), false), "empty/text/UTF-8/framing-like body octet count");
        check(decode(raw, wire) && wire.body == special[i], "body is not interpreted as framing");
    }
    std::string bytes;
    for (unsigned int c = 0; c < 256; c++) bytes += static_cast<char>(c);
    std::string large;
    for (size_t i = 0; i < 8192; i++) large += bytes;
    HttpResponse r = response(200, large);
    Wire wire;
    std::string raw = builder.build(r);
    check(framed(raw, large.size(), false) && decode(raw, wire) && wire.body == large, "2 MiB binary body with every byte value");
}

static void file_and_reuse_tests(){
    group("File-body contract, 204 normalization, headers, builder reuse");
    HttpResponseBuilder builder;
    const size_t sizes[] = {0,1,4096,2147483647u,std::numeric_limits<size_t>::max()};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++){
        HttpResponse r = response(200, "inline bytes must not be appended in file mode");
        r.body_fd = 42; // Sentinel: builder must never read/close this descriptor.
        r.body_size = sizes[i];
        check(framed(builder.build(r), sizes[i], true), "file size advertised; only headers returned");
        check(r.body_fd == 42 && r.body_size == sizes[i], "file metadata preserved");
    }
    HttpResponse r = response(204, "discard");
    r.body_fd = 42;
    r.headers["Content-Length"] = "999";
    check(framed(builder.build(r), 0, false), "204 has no payload or Content-Length");
    check(r.body.empty() && r.body_fd == -1 && r.body_size == 0, "204 clears body metadata (caller owns old fd)");
    const int statuses[] = {301,302,405,200};
    const char *names[] = {"Location","Location","Allow","Connection"};
    const char *values[] = {"/new?a=1", "https://example.test/path", "GET, POST, DELETE", "close"};
    for (size_t i = 0; i < 4; i++){
        r = response(statuses[i], "");
        r.headers[names[i]] = values[i];
        Wire wire;
        check(decode(builder.build(r), wire) && field(wire, lower(names[i])) == values[i], "caller response headers preserved");
    }
    r = response(200, "data");
    r.headers["Content-Length"] = "999";
    check(framed(builder.build(r), 4, false), "canonical Content-Length overwritten");
    std::string first = builder.build(r);
    check(builder.build(r) == first, "repeat build of same response is stable");
    r = response(404, "missing");
    r.headers["X-Old"] = "old";
    builder.build(r);
    r = response(200, "new");
    Wire wire;
    check(decode(builder.build(r), wire) && count(wire,"x-old") == 0 && wire.body == "new", "builder state does not leak across responses");
}

static void framing_robustness_tests(){
    group("Framing edge cases: RFC 7230 3.2, 3.3.1, 3.3.2, 3.3.3");
    HttpResponseBuilder builder;
    const size_t stale[] = {0,1,3,5,999};
    for (size_t i = 0; i < 5; i++){
        HttpResponse r = response(200, "data");
        r.body_size = stale[i];
        std::string raw;
        check(refused(builder,r,raw) || framed(raw,4,false), "inline body_size mismatch " + decimal(stale[i]) + " must not produce incorrect wire length");
    }
    const char *length_names[] = {"content-length","CONTENT-LENGTH","cOnTeNt-LeNgTh"};
    for (size_t i = 0; i < 3; i++){
        HttpResponse r = response(200,"data");
        r.headers[length_names[i]] = "999";
        std::string raw;
        check(refused(builder,r,raw) || framed(raw,4,false), "case-insensitive Content-Length: " + std::string(length_names[i]));
        r = response(204,"data");
        r.headers[length_names[i]] = "4";
        check(refused(builder,r,raw) || framed(raw,0,false), "204 removes Content-Length in every casing: " + std::string(length_names[i]));
    }
    HttpResponse r = response(200,"data");
    r.headers["Content-Length"] = "4";
    r.headers["content-length"] = "4";
    std::string raw;
    check(refused(builder,r,raw) || framed(raw,4,false), "sender emits one Content-Length even for equal duplicate values");
    const char *te_names[] = {"Transfer-Encoding","transfer-encoding","TRANSFER-ENCODING"};
    for (size_t i = 0; i < 3; i++){
        r = response(200,"data");
        r.headers[te_names[i]] = "chunked";
        check(refused(builder,r,raw) || framed(raw,4,false), "fixed-length builder rejects/removes unsupported TE: " + std::string(te_names[i]));
        r = response(204,"data");
        r.headers[te_names[i]] = "chunked";
        check(refused(builder,r,raw) || framed(raw,0,false), "204 must not contain Transfer-Encoding: " + std::string(te_names[i]));
    }
    r = response(200,"data");
    r.body_fd = 42;
    r.headers["transfer-encoding"] = "gzip";
    check(refused(builder,r,raw) || framed(raw,4,true), "file response cannot contain TE plus Content-Length");
}

static void header_syntax_tests(){
    group("Header syntax and response splitting: RFC 7230 3.2, 3.2.4, 9.4");
    HttpResponseBuilder builder;
    for (unsigned int c = 0; c < 256; c++){
        HttpResponse r = response(200,"data");
        const std::string name = "X" + std::string(1,static_cast<char>(c)) + "Test";
        r.headers[name] = "value";
        std::string raw;
        const bool rejected = refused(builder,r,raw);
        Wire wire;
        const bool parsed = !rejected && decode(raw,wire);
        if (token(static_cast<unsigned char>(c)))
            check(parsed && field(wire,lower(name)) == "value" && framed(raw,4,false), "valid field-name byte " + decimal(c));
        else
            check(rejected || (parsed && framed(raw,4,false) && wire.headers.size() == 1), "invalid field-name byte " + decimal(c) + " must be rejected/omitted");
    }
    for (unsigned int c = 0; c < 256; c++){
        HttpResponse r = response(200,"data");
        const std::string value = "a" + std::string(1,static_cast<char>(c)) + "b";
        r.headers["X-Test"] = value;
        std::string raw;
        const bool rejected = refused(builder,r,raw);
        Wire wire;
        const bool parsed = !rejected && decode(raw,wire);
        if (value_byte(static_cast<unsigned char>(c)))
            check(parsed && field(wire,"x-test") == value && framed(raw,4,false), "valid field-value byte " + decimal(c));
        else
            check(rejected || (parsed && framed(raw,4,false) && count(wire,"x-test") == 0), "invalid field-value byte " + decimal(c) + " must be rejected/omitted");
    }
    const char *names[] = {"", "Bad Name", "X: injected", "X\r\nInjected"};
    for (size_t i = 0; i < 4; i++){
        HttpResponse r = response(200,"data");
        r.headers[names[i]] = "value";
        std::string raw;
        Wire wire;
        check(refused(builder,r,raw) || (decode(raw,wire) && framed(raw,4,false) && wire.headers.size() == 1), "invalid header name example " + decimal(i));
    }
    HttpResponse r = response(302,"");
    r.headers["Location"] = "/safe\r\nInjected: yes";
    std::string raw;
    Wire wire;
    check(refused(builder,r,raw) || (decode(raw,wire) && framed(raw,0,false) && count(wire,"injected") == 0), "CRLF in Location cannot inject another header");
    r = response(200,"data");
    r.headers["X-Test"] = "safe\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    check(refused(builder,r,raw) || (decode(raw,wire) && framed(raw,4,false) && wire.body == "data"), "header value cannot inject a second response");
}

class GroupedNumbers : public std::numpunct<char> {
protected:
    char do_thousands_sep() const { return ','; }
    std::string do_grouping() const { return "\3"; }
};
static void locale_tests(){
    group("Decimal framing remains valid under a changed C++ locale");
    const std::locale saved = std::locale();
    std::locale::global(std::locale(std::locale::classic(),new GroupedNumbers));
    HttpResponseBuilder builder;
    HttpResponse r = response(200,std::string(1234,'x'));
    std::string raw = builder.build(r);
    std::locale::global(saved);
    check(framed(raw,1234,false), "Content-Length must be ASCII digits, not 1,234");
}

static void stress_tests(){
    group("Deterministic binary stress and concatenated response boundaries");
    HttpResponseBuilder builder;
    std::string pipeline;
    std::vector<std::string> expected;
    const int codes[] = {200,201,204,301,302,400,403,404,405,413,500,501,505};
    for (size_t trial = 0; trial < 20000; trial++){
        random_state = random_state * 1664525u + 1013904223u;
        const size_t n = random_state % 1025;
        std::string body;
        for (size_t i = 0; i < n; i++){
            random_state = random_state * 1664525u + 1013904223u;
            body += static_cast<char>(random_state >> 24);
        }
        HttpResponse r = response(codes[trial % 13],body);
        r.headers["Content-Type"] = "application/octet-stream";
        const std::string raw = builder.build(r);
        Wire wire;
        const std::string want = r.status_code == 204 ? "" : body;
        check(decode(raw,wire) && wire.body == want && framed(raw,want.size(),false), "generated binary response framing");
        if (trial < 1000){ pipeline += raw; expected.push_back(want); }
    }
    // Independent recipient-side framing, not socket send simulation.
    size_t offset = 0;
    for (size_t i = 0; i < expected.size(); i++){
        const size_t end = pipeline.find("\r\n\r\n",offset);
        if (end == std::string::npos){ check(false,"pipeline header terminator"); break; }
        Wire wire;
        const bool parsed = decode(pipeline.substr(offset,end + 4 - offset),wire);
        size_t length = 0;
        const bool size_ok = parsed && (wire.status == 204 || size_value(field(wire,"content-length"),length));
        check(size_ok && length <= pipeline.size() - end - 4, "pipeline declared length is available");
        if (!size_ok || length > pipeline.size() - end - 4) break;
        check(pipeline.substr(end + 4,length) == expected[i], "pipeline body order and boundaries");
        offset = end + 4 + length;
    }
    check(offset == pipeline.size(), "no leftover bytes after 1000 responses");
}

int main(){
    status_and_body_tests();
    file_and_reuse_tests();
    framing_robustness_tests();
    header_syntax_tests();
    locale_tests();
    stress_tests();
    group("Summary");
    std::cout << "Checks: " << checks << "; failures: " << failures << '\n';
    return failures != 0;
}
