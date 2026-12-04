#pragma once

#include <iostream>
#include <set>
#include <map>
#include <ctime>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <fstream>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <stdexcept>
#include <limits>
#include <exception>
#include <algorithm>
#include <csignal>
#include <utility>
#include <cstddef>
#include <unistd.h>
#include <poll.h>
#include <fcntl.h>
#include <dirent.h>
#include <stdint.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/poll.h>
#include <sys/select.h>
#include <sys/socket.h>

#define ft_log_(x) std::cout << x
#define ft_log(x) std::cout << x << std::endl
#define ft_log_r(x) std::cerr << x << std::endl
