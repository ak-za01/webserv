#include "../inc/http/http.hpp"
#include "../inc/http/config.hpp"
#include <iostream>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <cstdlib>
#include <cstdio>
#include <unistd.h>

static size_t checks = 0;
static size_t failures = 0;
static std::string filename;
static const std::string head = "POST / HTTP/1.1\r\nHost: localhost\r\n";
static const std::string chunked = head + "Transfer-Encoding: chunked\r\n\r\n";
static const std::string server = "server { listen 8080; host 127.0.0.1; ";
static const std::string location = "location / { methods GET; root www; ";

static void check(bool ok, const std::string& label){
	checks++;
	if (!ok){
		std::cerr << "FAIL: " << label << '\n';
		failures++;
	}
}

static void chunk_cases(){
	HttpParser parser(100);
	std::string buffer = chunked + "65\r\n";
	parser.parse(buffer);
	check(parser.get_error_code() == HttpParser::CONTENT_TOO_LARGE
		&& parser.get_request().body.empty(), "oversized first chunk rejected without data");
	parser.reset();
	buffer = chunked + "50\r\n" + std::string(80, 'a') + "\r\n1e\r";
	parser.parse(buffer);
	check(!parser.has_error() && parser.get_state() == HttpParser::CHUNK_SIZE,
		"fragmented chunk size waits for LF");
	buffer += '\n';
	parser.parse(buffer);
	check(parser.get_error_code() == HttpParser::CONTENT_TOO_LARGE
		&& parser.get_request().body.size() == 80, "80 plus declared 30 rejected without data");
	parser.reset();
	buffer = chunked + "50\r\n" + std::string(80, 'a') + "\r\n14\r\n";
	parser.parse(buffer);
	check(!parser.has_error() && parser.get_state() == HttpParser::CHUNK_DATA,
		"exact remaining allowance accepted");
	buffer += std::string(20, 'b') + "\r\n0\r\n\r\n";
	parser.parse(buffer);
	check(parser.is_complete() && parser.get_request().body.size() == 100,
		"body at limit including terminating zero chunk accepted");
	HttpParser zero(0);
	buffer = chunked + "0\r\n\r\n";
	zero.parse(buffer);
	check(zero.is_complete(), "empty chunked body with zero limit");
	zero.reset();
	buffer = chunked + "1\r\n";
	zero.parse(buffer);
	check(zero.get_error_code() == HttpParser::CONTENT_TOO_LARGE, "nonzero chunk with zero limit");
	std::ostringstream maximum;
	maximum << std::hex << std::numeric_limits<size_t>::max();
	parser.reset();
	buffer = chunked + maximum.str() + "\r\n";
	parser.parse(buffer);
	check(parser.get_error_code() == HttpParser::CONTENT_TOO_LARGE, "maximum size_t chunk exceeds allowance");
}

static void header_cases(){
	const char *duplicates[] = {
		"Content-Type: text/plain\r\nContent-Type: application/json\r\n",
		"Content-Type: text/plain\r\ncOnTeNt-TyPe: text/plain\r\n",
		"HOST: localhost\r\n"
	};
	for (size_t i = 0; i < sizeof(duplicates) / sizeof(duplicates[0]); i++){
		HttpParser parser(100);
		std::string buffer = head + duplicates[i] + "\r\n";
		parser.parse(buffer);
		check(parser.get_error_code() == HttpParser::BAD_REQUEST, "duplicate singleton header rejected");
	}
	HttpParser parser(100);
	std::string buffer = head + "Content-Type: text/plain\r\nCookie: session_id=abc\r\n"
		"Cookie: theme=dark\r\nX-Test: one\r\nX-Test: two\r\n\r\n";
	parser.parse(buffer);
	HttpRequest request = parser.get_request();
	check(parser.is_complete() && request.headers["content-type"] == "text/plain", "single Content-Type accepted");
	check(request.headers["cookie"] == "session_id=abc; theme=dark"
		&& request.cookies["session_id"] == "abc" && request.cookies["theme"] == "dark",
		"multiple Cookie fields still combined and parsed");
	check(request.headers["x-test"] == "one,two", "generic header combining unchanged");
}

static void local_port_cases(){
	HttpRequest request;
	check(request.localPort == 0, "new request localPort is zero");
	HttpParser parser(100);
	check(parser.get_request().localPort == 0, "new parser localPort is zero");
	const char *inputs[] = {"", "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n", "BAD\r\n"};
	for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++){
		std::string buffer = inputs[i];
		parser.parse(buffer);
		// The underlying parser is mutable; simulate the later networking assignment.
		HttpRequest& stored = const_cast<HttpRequest&>(parser.get_request());
		stored.localPort = 8080;
		parser.reset();
		check(parser.get_request().localPort == 0, "reset clears assigned localPort");
	}
}

static void write_config(const std::string& content){
	std::ofstream file(filename.c_str(), std::ios::binary);
	file << content;
	file.close();
	if (!file)
		throw std::runtime_error("Could not write test config");
}

static void config_case(const std::string& content, bool valid,
	const std::string& label, const std::string& expected_error = ""){
	write_config(content);
	try{
		Config config(filename);
		check(valid, label + " (accepted)");
	}
	catch (const std::exception& e){
		check(!valid && (expected_error.empty() || expected_error == e.what()),
			label + " (" + e.what() + ")");
	}
}

static void missing_value_cases(){
	const char *directives[] = {"root", "index", "autoindex", "upload_enable", "upload_store",
		"return", "return 302", "client_max_body_size", "cgi_ext", "cgi_ext .py", "methods", "methods GET"};
	const char *errors[] = {"Expected root path", "Expected index path", "Expected autoindex state",
		"Expected upload_enable state", "Expected upload_store path", "Expected return path",
		"Expected return target", "Expected client max body size", "Expected CGI extension",
		"Expected CGI interpreter", "Expected methods", "Expected method"};
	const char *tokens[] = {";", "{", "}"};
	for (size_t i = 0; i < sizeof(directives) / sizeof(directives[0]); i++){
		const std::string prefix = server + "location / { " + directives[i] + " ";
		for (size_t j = 0; j < 3; j++){
			if (i == 11 && j == 0)
				continue; // Semicolon validly terminates a nonempty method list.
			config_case(prefix + tokens[j] + " ; } }", false, directives[i], errors[i]);
		}
		config_case(prefix, false, std::string(directives[i]) + " EOF",
			i == 11 ? "Missing ';' after methods" : errors[i]);
	}
	const char *server_directives[] = {"listen", "host", "client_max_body_size", "error_page", "error_page 404", "location"};
	const char *server_errors[] = {"Expected port", "Expected host", "Expected client max body size",
		"Expected error status code", "Expected error page path", "Expected location paath"};
	for (size_t i = 0; i < sizeof(server_directives) / sizeof(server_directives[0]); i++){
		const std::string prefix = std::string("server { ") + server_directives[i] + " ";
		for (size_t j = 0; j < 3; j++)
			config_case(prefix + tokens[j] + " ; }", false, server_directives[i], server_errors[i]);
		config_case(prefix, false, std::string(server_directives[i]) + " EOF", server_errors[i]);
	}
	config_case(server + "location / { methods GET POST DELETE; root www; index index.html; "
		"autoindex on; upload_enable on; upload_store www/uploads; client_max_body_size 100; "
		"cgi_ext .py /usr/bin/python3; } }", true, "normal directive values and multiple methods");
}

static void redirect_cases(){
	const char *codes[] = {"0", "200", "404", "500", "300", "303", "-1"};
	for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++)
		config_case(server + location + "return " + codes[i] + " /target; } }", false,
			std::string("return ") + codes[i], "Invalid redirect status code");
	const char *targets[] = {"/login", "http://example.com/path", "https://example.com/",
		"HTTP://example.com/path", "http://example.com:8080/path", "http://[::1]/", "http"};
	for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++){
		config_case(server + location + "return 301 " + targets[i] + "; } }", true, targets[i]);
		config_case(server + location + "return 302 " + targets[i] + "; } }", true, targets[i]);
	}
	const char *invalid[] = {"http://", "https://", "http:///path", "http://?query",
		"http://:80/path", "https://user@/path", "http://[]/", "http://[::1/path", "http:/example.com"};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
		config_case(server + location + "return 302 " + invalid[i] + "; } }", false, invalid[i]);
	// Whitespace is tokenized by the existing grammar; never change its quote/escape policy.
	config_case(server + location + "return 302 /safe\r\nInjected: value; } }", false, "config CRLF injection");
	for (unsigned int c = 0; c <= 127; c++){
		if (c >= 32 && c != 127)
			continue;
		if (c == '\t')
			continue; // Existing header-value safety permits HTAB.
		const std::string target = std::string("/safe") + static_cast<char>(c) + "Injected";
		config_case(server + location + "return 302 " + target + "; } }", false, "config control byte");
		// Exercise the validator itself for CR/LF and other whitespace split by tokenize().
		LocationConfig redirect;
		redirect.setPath("/");
		redirect.setMethods(std::vector<std::string>(1, "GET"));
		redirect.setReturnCode(302);
		redirect.setReturnTarget(target);
		try{
			redirect.validate();
			check(false, "redirect validator rejects control byte");
		}
		catch (const std::runtime_error& e){
			check(std::string(e.what()) == "Unsafe redirect target", "redirect validator rejects control byte");
		}
	}
}

static void error_page_cases(){
	const int codes[] = {400, 404, 500, 599, 200, 301, 399, 600, -1};
	for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++){
		std::ostringstream directive;
		directive << "error_page " << codes[i] << " www/errors/error.html; ";
		config_case(server + directive.str() + location + "} }", i < 4, directive.str(),
			i < 4 ? "" : "Error page status code out of range");
	}
	config_case(server + "error_page 404 a.html; error_page 404 b.html; " + location + "} }",
		false, "duplicate error page remains rejected", "Duplicate error_page_code: 404");
	config_case(server + "error_page 404 www/../404.html; " + location + "} }",
		false, "error page dot-segment path remains rejected");
}

static void cgi_cases(){
	const char *paths[] = {"/usr/bin/python3", "/usr/bin/php-cgi", "/nonexistent/dev3/python3",
		"python3", "usr/bin/python3", "./python3", "/usr/../bin/python3", "/usr/./bin/python3"};
	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++)
		config_case(server + location + "cgi_ext .py " + paths[i] + "; } }", i < 3, paths[i]);
	const char *extensions[] = {"py", ".", ".p/y", ".p.y"};
	for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++)
		config_case(server + location + "cgi_ext " + extensions[i] + " /usr/bin/python3; } }",
			false, "existing CGI extension validation");
	config_case(server + location + "cgi_ext .py /usr/bin/python3; cgi_ext .py /bin/python; } }",
		false, "duplicate CGI extension remains rejected", "Duplicate cgi_ext: .py");
}

int main(){
	char path[] = "/tmp/webserv-dev3-XXXXXX";
	int fd = mkstemp(path);
	if (fd == -1){
		std::cerr << "Could not create test config\n";
		return 1;
	}
	close(fd);
	filename = path;
	try{
		chunk_cases();
		header_cases();
		local_port_cases();
		missing_value_cases();
		redirect_cases();
		error_page_cases();
		cgi_cases();
	}
	catch (const std::exception& e){
		check(false, e.what());
	}
	std::remove(filename.c_str());
	std::cout << "Dev3 checks: " << checks << "; failures: " << failures << '\n';
	return failures != 0;
}
