#include "../../inc/http/response.hpp"

HttpResponseBuilder::HttpResponseBuilder() {
    status_message[200] = "OK";
    status_message[201] = "Created";
    status_message[204] = "No Content";
    status_message[301] = "Moved Permanently";
    status_message[302] = "Found";
    status_message[400] = "Bad Request";
    status_message[403] = "Forbidden";
    status_message[404] = "Not Found";
    status_message[405] = "Method Not Allowed";
    status_message[413] = "Content Too Large";
    status_message[500] = "Internal Server Error";
    status_message[501] = "Not Implemented";
    status_message[505] = "HTTP Version Not Supported";
}

HttpResponseBuilder::~HttpResponseBuilder() {}

std::string HttpResponseBuilder::gen_phrase(int status_code) const{
    std::map<int, std::string>::const_iterator  it;

    it = status_message.find(status_code);
    if (it == status_message.end())
        return "Internal Server Error";
    return it->second;
}

std::string HttpResponseBuilder::build(HttpResponse& response){
    std::string         result;
    std::stringstream   ss;
    std::map<std::string, std::string>::const_iterator  it;

    if (status_message.find(response.status_code) == status_message.end())
        response.status_code = 500;
    result += "HTTP/1.1 ";
    ss << response.status_code;
    result += ss.str();
    result += " ";
    result += gen_phrase(response.status_code);
    result += "\r\n";

    ss.str("");
    ss.clear();
    if (response.status_code == 204){
        response.body.clear();
        response.body_fd = -1;
        response.body_size = 0;
        response.headers.erase("Content-Length");
    }
    if (response.status_code != 204){
        ss << response.body_size;
        response.headers["Content-Length"] = ss.str();
    }

    for (it = response.headers.begin(); it != response.headers.end(); it++){
        result += it->first;
        result += ": ";
        result += it->second;
        result += "\r\n";
    }
    result += "\r\n";
    if (response.body_fd == -1)
        result += response.body;

    return result;
}