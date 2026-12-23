#pragma once
#include <winsock2.h>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace dfo {
struct HttpError { int status; const char* reason; };
using Fields = std::map<std::string, std::string, std::less<>>;
struct Request {
    std::string method;
    std::string path;
    Fields headers;
    std::string body;
};
struct Response {
    int status;
    std::string json;
};
using Handler = std::function<Response(const Request&)>;
Fields parse_form(const Request& req);
std::string quote(std::string_view text);
void serve(std::uint16_t port, const Handler& handler);
}
