#include "../../inc/http/session.hpp"

sessionManager::sessionManager() {
	std::srand(std::time(NULL));
}
sessionManager::~sessionManager() {}

std::string	sessionManager::generateSessionId(){
	std::stringstream	ss;
	const char			hex[] = "0123456789abcdef";
	std::string			id;

	while (true)
	{
		ss.str("");
		ss.clear();
		for (int i = 0; i < 32; i++)
			ss << hex[std::rand() % 16];
		id = ss.str();
		if (sessions.find(id) == sessions.end())
			return id;
	}
}

Session&	sessionManager::createSession(){
	Session		session;
	std::string	id;

	id = generateSessionId();
	session.id = id;
	sessions[id] = session;
	return sessions[id];
}

Session*	sessionManager::findSession(const std::string& id){
	std::map<std::string, Session>::iterator	it;

	it = sessions.find(id);
	if (it == sessions.end())
		return NULL;
	return &it->second;
}

Session&	sessionManager::retreiveSession(const HttpRequest& request, bool& created){
	std::map<std::string, std::string>::const_iterator	it;
	Session*										session;

	created = false;
	it = request.cookies.find("session_id");
	if (it != request.cookies.end() && !it->second.empty()){
		session = findSession(it->second);
		if (session != NULL)
			return *session;
	}
	created = true;
	return createSession();
}
