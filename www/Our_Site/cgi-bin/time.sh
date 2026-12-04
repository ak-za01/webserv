#!/bin/bash

printf "Content-Type: text/plain\r\n\r\n"

echo "Webserv - Bash CGI"
echo "=================="
echo
echo "Date: $(date +%Y-%m-%d)"
echo "Time: $(date +%H:%M:%S)"
echo "Timezone: $(date +%Z)"
echo "Process ID: $$"