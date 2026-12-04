#pragma once

#include "../main.hpp"
#include "../core/server.hpp"

#define SS_TIMEOUT (30.0 * 60 * 1000)

class	sessionManager
{
	friend class Execution;

	private:
		std::map<std::string, Session>	ss_total;

		std::string	generateSessionId();
        double get_time();

	public:
		sessionManager();
		~sessionManager();

		Session&	createSession();
		Session*	findSession(const std::string& id);
		bool	deletSession(const std::string& id);
		void	cleanSession();
};

