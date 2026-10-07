#include <iostream>
#include "inc/http/config.hpp"

int main(int ac, char **av)
{
	if (ac != 2){
		std::cerr << "Usage: ./webserv <config>" << std::endl;
		return 1;
	}

	try{
        Config  configFile(av[1]);
	}
	catch (const std::exception& e)
	{
		std::cerr << "Error: " << e.what() << std::endl;
		return 1;
	}

	return 0;
}
