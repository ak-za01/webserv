#include "../../inc/http/session.hpp"

sessionManager::sessionManager()
{
	std::srand(std::time(NULL));
}

sessionManager::~sessionManager() 
{
}

double sessionManager::get_time(){
  timeval tv;

  gettimeofday(&tv, NULL);

  return ((double)tv.tv_sec * 1000.0) + ((double)tv.tv_usec / 1000.0);
}

std::string	sessionManager::generateSessionId(){

	std::string			id;
	const char			hex[] = "0123456789abcdef";

	while (true)
	{
        id.clear(); // case of a mathing one , so we can genret a new one
		
        for (int i = 0; i < 32; i++)
			id += hex[std::rand() % 16];

		if (ss_total.find(id) == ss_total.end())
			return id;
	}
}

Session&	sessionManager::createSession(){

	Session		ss;

	ss.id = generateSessionId();
    ss.visits=0;
    ss.last_activity=get_time();

	ss_total[ss.id] = ss;

	return ss_total[ss.id];
}

Session*	sessionManager::findSession(const std::string& id)
{
	std::map<std::string, Session>::iterator  it = ss_total.find(id);

	if (it == ss_total.end())
		return NULL;

    double t=get_time();
    if(t -it->second.last_activity >= SS_TIMEOUT)
    {
        ss_total.erase(it);
        return NULL;
    }
     it->second.last_activity= t;


	return &it->second;
}

bool	sessionManager::deletSession(const std::string& id)
{
	std::map<std::string, Session>::iterator  it = ss_total.find(id);

	if (it != ss_total.end())
	{
        ss_total.erase(it);
        return true;
    }

    return false;
}

void	sessionManager::cleanSession()
{
    double t = get_time();
    std::map<std::string, Session>::iterator  it = ss_total.begin();
    
    while(it != ss_total.end())
    {
        if(t -it->second.last_activity >= SS_TIMEOUT)
            ss_total.erase(it++);
        else
            it++;
    }
}
