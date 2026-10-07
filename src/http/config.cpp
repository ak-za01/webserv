#include "../../inc/http/config.hpp"
#include "../../inc/http/configParser.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>


LocationConfig::LocationConfig() : _autoindex(false), _uploadEnable(false), _returnCode(0){}
LocationConfig::~LocationConfig(){}

void LocationConfig::setPath(const std::string& path){
	_path = path;
}

void	LocationConfig::setMethods(const std::vector<std::string>& methods){
	_methods = methods;
}

void LocationConfig::setRoot(const std::string& root){
	_root = root;
}

void LocationConfig::setIndex(const std::string& index){
	_index = index;
}

void	LocationConfig::setAutoindex(const bool autoindex){
	_autoindex = autoindex;
}

void	LocationConfig::setUploadEnable(const bool uploadEnable){
	_uploadEnable = uploadEnable;
}

void	LocationConfig::setUploadStore(const std::string& uploadStore){
	_uploadStore = uploadStore;
}

void	LocationConfig::setReturnCode(const int returnCode){
	_returnCode = returnCode;
}

void	LocationConfig::setReturnTarget(const std::string& returntarget){
	_returnTarget = returntarget;
}

void	LocationConfig::addCgi(const std::string& extension, const std::string& interpreter){
	_cgi[extension] = interpreter;
}



ServerConfig::ServerConfig() : _port(0), _clientMaxBodySize(0) {}
ServerConfig::~ServerConfig(){}


void	ServerConfig::setPort(int port){
	_port = port;
}

void	ServerConfig::setHost(const std::string& host){
	_host = host;
}

void	ServerConfig::setServerName(const std::string& name){
	_serverName = name;
}

void	ServerConfig::setClientMaxBodySize(size_t size){
	_clientMaxBodySize = size;
}

void	ServerConfig::addErrorPage(int code, const std::string& path){
	_errorPages[code] = path;
}

void ServerConfig::addLocation(const LocationConfig& location){
	_locations.push_back(location);
}


Config::Config(const std::string& filename){
	ConfigParser parser(filename);
	parser.parse(*this);
}

Config::~Config(){}


void Config::addServer(const ServerConfig& server){
	_servers.push_back(server);
}