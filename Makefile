CC = c++

CFLAGS = -Wall -Werror -Wextra -std=c++98

SRC = 	src/core/server.cpp\
		src/http/config.cpp\
		src/http/configParser.cpp\
		src/http/http.cpp\
		src/http/http_helper.cpp\
		src/http/response.cpp\
		src/http/session.cpp\
		src/Execution/Exec_Rsp.cpp\
		src/Execution/Exec_Cgi.cpp

OBJ = $(SRC:.cpp=.o)

HEAD = 	inc/core/server.hpp\
		inc/Execution/Execution.hpp\
		inc/http/config.hpp\
		inc/http/configParser.hpp\
		inc/http/http.hpp\
		inc/http/response.hpp\
		inc/http/session.hpp\
		inc/main.hpp

NAME = webserv

all: $(NAME)

$(NAME): $(OBJ)
	$(CC) $(CFLAGS) $(OBJ) -o $(NAME)
	
%.o: %.cpp $(HEAD)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ)

fclean: clean
	rm -rf $(NAME)

re: fclean all

.PHONY: all clean fclean re

