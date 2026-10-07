#pragma once

#include <string>
#include <vector>
#include <map>

class LocationConfig
{
	private:
		std::string					_path;
		std::vector<std::string>	_methods;
		std::string					_root;
		std::string					_index;
		bool						_autoindex;

		bool						_uploadEnable;
		std::string					_uploadStore;

		int							_returnCode;
		std::string					_returnTarget;

		std::map<std::string, std::string>	_cgi;

	public:
		LocationConfig();
		~LocationConfig();

		void	setPath(const std::string& path);
		void	setMethods(const std::vector<std::string>& methods);
		void	setRoot(const std::string& root);
		void	setIndex(const std::string& index);
		void	setAutoindex(const bool autoindex);

		void	setUploadEnable(const bool uploadEnable);
		void	setUploadStore(const std::string& uploadStore);

		void	setReturnCode(const int returnCode);
		void	setReturnTarget(const std::string& returntarget);

		void	addCgi(const std::string& extension, const std::string& interpreter);
};

class	ServerConfig
{
	private:
		int							_port;
		std::string					_host;
		std::string					_serverName;
		size_t						_clientMaxBodySize;

		std::map<int, std::string>	_errorPages;
		std::vector<LocationConfig>	_locations;

	public:
		ServerConfig();
		~ServerConfig();
		
		void		setPort(int port);
		void		setHost(const std::string& host);
		void		setServerName(const std::string& name);
		void		setClientMaxBodySize(size_t size);
		void		addErrorPage(int code, const std::string& path);
		void		addLocation(const LocationConfig& location);
};

class Config
{
	private:
		std::vector<ServerConfig>	_servers;
	public:
		Config(const std::string& filename);
		~Config();
		void		addServer(const ServerConfig& server);
		void		validate();
};

