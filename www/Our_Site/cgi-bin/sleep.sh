#!/bin/bash

start=$(date +%s)

sleep 10

end=$(date +%s)

printf "Content-Type: text/plain\r\n\r\n"

echo "Delayed CGI Response"
echo "===================="
echo
echo "Process ID: $$"
echo "Execution time: $((end - start)) seconds"
echo
echo "The server remained available during CGI execution."