#include <iostream>
#include <map>
#include <string>
#include "inc/http/http.hpp"
#include "inc/http/response.hpp"

// int main(){
//     HttpResponseBuilder response;
//     std::map<std::string, std::string>  headers;
//     headers["Content-Length"] = "30";
//     HttpResponse    strct;
//     strct.status_code = 305;
//     // strct.headers["Content-Length"] = "3023";
//     // strct.headers["Content-Type"] = "text/plain";
//     strct.body = "THIS SHOULD NOT APPEAR";
//     strct.body_fd = -1;
//     strct.body_size = strct.body.size();
//     std::cout << response.build(strct) << std::endl;
    
//     return 0;
// }

static void	print_test(const std::string& name, const std::string& response)
{
	std::cout << "\n========== " << name << " ==========\n";
	std::cout << response;
	std::cout << "\n=====================================\n";
}

int	main(void)
{
	HttpResponseBuilder	builder;
	HttpResponse		response;
	std::string		result;

	// TEST 1: Simple 200 with inline body
	response.status_code = 200;
	response.headers.clear();
	response.headers["Content-Type"] = "text/plain";
    response.headers["content-length"] = "999";
    response.headers["CONTENT-LENGTH"] = "888";
    response.headers["cOnTeNt-LeNgTh"] = "777";
	response.body = "hello wolrd!";
	response.body_fd = -1;
	response.body_size = response.body.size();

	result = builder.build(response);
	print_test("200 INLINE BODY", result);


	// TEST 2: 200 with file descriptor body
	response.status_code = 200;
	response.headers.clear();
	response.headers["Content-Type"] = "image/png";
	response.body.clear();
	response.body_fd = 42;
	response.body_size = 1234;

	result = builder.build(response);
	print_test("200 BODY FD", result);


	// TEST 3: 204 No Content
	response.status_code = 204;
	response.headers.clear();
	response.body = "this should disappear";
	response.body_fd = -1;
	response.body_size = response.body.size();

	result = builder.build(response);
	print_test("204 NO CONTENT", result);


	// TEST 4: Redirect
	response.status_code = 301;
	response.headers.clear();
	response.headers["Location"] = "/new-page";
	response.body.clear();
	response.body_fd = -1;
	response.body_size = 0;

	result = builder.build(response);
	print_test("301 REDIRECT", result);


	// TEST 5: Existing 404 body
	response.status_code = 404;
	response.headers.clear();
	response.headers["Content-Type"] = "text/html";
	response.body = "<h1>404 Not Found</h1>";
	response.body_fd = -1;
	response.body_size = response.body.size();

	result = builder.build(response);
	print_test("404 WITH BODY", result);


	// TEST 6: Unknown status -> 500
	response.status_code = 799;
	response.headers.clear();
	response.body = "internal error";
	response.body_fd = -1;
	response.body_size = response.body.size();

	result = builder.build(response);
	print_test("UNKNOWN STATUS", result);

	return 0;
}

