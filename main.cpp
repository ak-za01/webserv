#include <iostream>
#include <map>
#include <vector>
#include "inc/http/config.hpp"

void	printLocation(const LocationConfig& location)
{
	const std::vector<std::string>& methods = location.getMethods();
	const std::map<std::string, std::string>& cgi = location.getCGI();
	size_t i;

	std::cout << "\tlocation " << location.getPath() << " {" << std::endl;

	std::cout << "\t\tmethods";
	i = 0;
	while (i < methods.size())
	{
		std::cout << " " << methods[i];
		i++;
	}
	std::cout << ";" << std::endl;

	if (!location.getRoot().empty())
		std::cout << "\t\troot " << location.getRoot() << ";" << std::endl;

	if (!location.getIndex().empty())
		std::cout << "\t\tindex " << location.getIndex() << ";" << std::endl;

	std::cout << "\t\tautoindex "
		<< (location.getAutoindex() ? "on" : "off")
		<< ";" << std::endl;

	std::cout << "\t\tupload_enable "
		<< (location.getUploadEnable() ? "on" : "off")
		<< ";" << std::endl;

	if (!location.getUploadStore().empty())
		std::cout << "\t\tupload_store "
			<< location.getUploadStore() << ";" << std::endl;

	if (location.getReturnCode() != 0)
	{
		std::cout << "\t\treturn "
			<< location.getReturnCode() << " "
			<< location.getReturnTarget()
			<< ";" << std::endl;
	}

	std::cout << "\tclient_max_body_size "
			<< location.getClientMaxBodySize()
			<< " bytes;" << std::endl;

	std::map<std::string, std::string>::const_iterator it;
	it = cgi.begin();
	while (it != cgi.end())
	{
		std::cout << "\t\tcgi_ext "
			<< it->first << " "
			<< it->second << ";"
			<< std::endl;
		++it;
	}

	std::cout << "\t}" << std::endl;
}

void	printConfig(const Config& config)
{
	const std::vector<ServerConfig>& servers = config.getServers();
	size_t i;

	i = 0;
	while (i < servers.size())
	{
		const ServerConfig& server = servers[i];

		std::cout << "server {" << std::endl;

		std::cout << "\tlisten "
			<< server.getPort() << ";" << std::endl;

		std::cout << "\thost "
			<< server.getIp() << ";" << std::endl;

		// if (!server.getServerName().empty())
		// 	std::cout << "\tserver_name "
		// 		<< server.getServerName() << ";" << std::endl;

		std::cout << "\tclient_max_body_size "
			<< server.getClientMaxBodySize()
			<< " bytes;" << std::endl;

		const std::map<int, std::string>& errors =
			server.getErrorPages();

		std::map<int, std::string>::const_iterator error;
		error = errors.begin();
		while (error != errors.end())
		{
			std::cout << "\terror_page "
				<< error->first << " "
				<< error->second << ";"
				<< std::endl;
			++error;
		}

		const std::vector<LocationConfig>& locations =
			server.getLocations();

		size_t j = 0;
		while (j < locations.size())
		{
			std::cout << std::endl;
			printLocation(locations[j]);
			j++;
		}

		std::cout << "}" << std::endl;

		if (i + 1 < servers.size())
			std::cout << std::endl;

		i++;
	}
}

int main(int ac, char **av)
{
	if (ac != 2)
	{
		std::cerr << "Usage: " << av[0] << " <config_file>" << std::endl;
		return 1;
	}
	try
	{
		Config config(av[1]);
		std::cout << "CONFIG VALID" << std::endl;
		// printConfig(config);
	}
	catch (const std::exception& e)
	{
		std::cerr << "CONFIG ERROR: " << e.what() << std::endl;
		return 1;
	}
	return 0;
}

// #include "inc/http/http.hpp"
// #include <iostream>
// #include <map>
// #include <string>

// void	test_request(const std::string& title, const std::string& raw)
// {
// 	std::cout << "\n--- " << title << " ---\n";

// 	HttpParser	parser(1024 * 1024);
// 	std::string	buffer = raw;

// 	parser.parse(buffer);

// 	const HttpRequest& req = parser.get_request();

// 	std::cout << "raw cookie header: ";

// 	std::map<std::string, std::string>::const_iterator hit;
// 	hit = req.headers.find("cookie");

// 	if (hit == req.headers.end())
// 		std::cout << "(none)\n";
// 	else
// 		std::cout << hit->second << "\n";

// 	std::cout << "parsed cookies:\n";

// 	std::map<std::string, std::string>::const_iterator it;
// 	for (it = req.cookies.begin(); it != req.cookies.end(); ++it)
// 		std::cout << "[" << it->first << "] = [" << it->second << "]\n";
// }

// int	main()
// {
// 	test_request(
// 		"normal cookies",
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: session_id=abc123; theme=dark; language=en\r\n"
// 		"\r\n"
// 	);

// 	test_request(
// 		"multiple Cookie headers",
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: session_id=abc123\r\n"
// 		"Cookie: theme=dark\r\n"
// 		"Cookie: language=en\r\n"
// 		"\r\n"
// 	);

// 	test_request(
// 		"value containing equals",
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: token=abc=123=xyz; user=anwar\r\n"
// 		"\r\n"
// 	);

// 	test_request(
// 		"empty cookie value",
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: session_id=; theme=dark\r\n"
// 		"\r\n"
// 	);

// 	test_request(
// 		"no Cookie header",
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"\r\n"
// 	);

// 	return 0;
// }

// #include "inc/http/http.hpp"
// #include "inc/http/session.hpp"
// #include "inc/http/response.hpp"

// #include <iostream>
// #include <string>

// void	print_session(const std::string& client,
// 		Session& session, bool created)
// {
// 	std::cout << client << "\n";
// 	std::cout << "created: " << (created ? "yes" : "no") << "\n";
// 	std::cout << "session id: " << session.id << "\n";
// 	std::cout << "visits: " << session.visits << "\n\n";
// }

// int	main()
// {
// 	sessionManager	manager;
// 	bool			created;

// 	// =====================================================
// 	// CLIENT A - FIRST REQUEST
// 	// =====================================================
// 	std::string raw_a1 =
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"\r\n";

// 	HttpParser parser_a1(1024 * 1024);
// 	parser_a1.parse(raw_a1);

// 	Session& a1 = manager.retreiveSession(
// 		parser_a1.get_request(), created);

// 	a1.visits++;

// 	std::string client_a_id = a1.id;

// 	print_session("=== CLIENT A - REQUEST 1 ===", a1, created);


// 	// =====================================================
// 	// CLIENT B - FIRST REQUEST
// 	// =====================================================
// 	std::string raw_b1 =
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"\r\n";

// 	HttpParser parser_b1(1024 * 1024);
// 	parser_b1.parse(raw_b1);

// 	Session& b1 = manager.retreiveSession(
// 		parser_b1.get_request(), created);

// 	b1.visits++;

// 	std::string client_b_id = b1.id;

// 	print_session("=== CLIENT B - REQUEST 1 ===", b1, created);


// 	// =====================================================
// 	// CLIENT C - FIRST REQUEST
// 	// =====================================================
// 	std::string raw_c1 =
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"\r\n";

// 	HttpParser parser_c1(1024 * 1024);
// 	parser_c1.parse(raw_c1);

// 	Session& c1 = manager.retreiveSession(
// 		parser_c1.get_request(), created);

// 	c1.visits++;

// 	std::string client_c_id = c1.id;

// 	print_session("=== CLIENT C - REQUEST 1 ===", c1, created);


// 	// =====================================================
// 	// CLIENT A - SECOND REQUEST
// 	// =====================================================
// 	std::string raw_a2 =
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: session_id=" + client_a_id + "\r\n"
// 		"\r\n";

// 	HttpParser parser_a2(1024 * 1024);
// 	parser_a2.parse(raw_a2);

// 	Session& a2 = manager.retreiveSession(
// 		parser_a2.get_request(), created);

// 	a2.visits++;

// 	print_session("=== CLIENT A - REQUEST 2 ===", a2, created);


// 	// =====================================================
// 	// CLIENT B - SECOND REQUEST
// 	// =====================================================
// 	std::string raw_b2 =
// 		"GET / HTTP/1.1\r\n"
// 		"Host: localhost\r\n"
// 		"Cookie: session_id=" + client_b_id + "\r\n"
// 		"\r\n";

// 	HttpParser parser_b2(1024 * 1024);
// 	parser_b2.parse(raw_b2);

// 	Session& b2 = manager.retreiveSession(
// 		parser_b2.get_request(), created);

// 	b2.visits++;

// 	print_session("=== CLIENT B - REQUEST 2 ===", b2, created);


// 	// =====================================================
// 	// CHECKS
// 	// =====================================================
// 	std::cout << "=== CHECKS ===\n";

// 	std::cout << "A != B: "
// 			  << (client_a_id != client_b_id ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "A != C: "
// 			  << (client_a_id != client_c_id ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "B != C: "
// 			  << (client_b_id != client_c_id ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "A kept same session: "
// 			  << (a2.id == client_a_id ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "B kept same session: "
// 			  << (b2.id == client_b_id ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "A visits == 2: "
// 			  << (a2.visits == 2 ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "B visits == 2: "
// 			  << (b2.visits == 2 ? "PASS" : "FAIL")
// 			  << "\n";

// 	std::cout << "C visits == 1: "
// 			  << (c1.visits == 1 ? "PASS" : "FAIL")
// 			  << "\n";

// 	return 0;
// }