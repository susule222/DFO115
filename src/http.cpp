#include "http.hpp"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace dfo {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t max_headers = 8192;
constexpr std::size_t max_body = 4096;
constexpr int deadline_ms = 3000;
std::atomic_bool stopped{false};

BOOL WINAPI stop_handler(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stopped = true;
    return TRUE;
}

class Socket final {
public:
    explicit Socket(SOCKET value): value_(value) {}
    ~Socket() { if (value_ != INVALID_SOCKET) closesocket(value_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    SOCKET get() const { return value_; }
private:
    SOCKET value_;
};

class Network final {
public:
    Network() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2,2), &data) != 0) throw std::runtime_error("WSAStartup failed");
    }
    ~Network() { WSACleanup(); }
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;
};

void check(int result, const char* step) {
    if (result == SOCKET_ERROR) throw std::runtime_error(std::string(step) + ": WinSock " + std::to_string(WSAGetLastError()));
}
bool ascii_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 'a' - 'A');
    return out;
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}
bool read_more(SOCKET sock, std::string& buffer, Clock::time_point deadline) {
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (remaining <= 0) throw HttpError{408,"request_timeout"};
    const DWORD timeout = static_cast<DWORD>(remaining + 1);
    check(setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)), "receive timeout");
    char chunk[2048];
    const int n = recv(sock, chunk, sizeof(chunk), 0);
    if (n == 0) return false;
    if (n == SOCKET_ERROR) throw HttpError{408,"request_timeout"};
    buffer.append(chunk, static_cast<std::size_t>(n));
    return true;
}
Request read_request(SOCKET sock, std::string_view host) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(deadline_ms);
    std::string buffer;
    std::size_t head_end;
    while ((head_end = buffer.find("\r\n\r\n")) == std::string::npos) {
        if (buffer.size() >= max_headers) throw HttpError{431,"headers_too_large"};
        if (!read_more(sock, buffer, deadline)) {
            if (buffer.empty()) return {};
            throw HttpError{400,"short_request"};
        }
    }
    if (head_end + 4 > max_headers) throw HttpError{431,"headers_too_large"};
    const auto first_end = buffer.find("\r\n");
    const std::string_view line(buffer.data(), first_end);
    const auto m = line.find(' ');
    const auto p = (m == line.npos ? line.npos : line.find(' ', m+1));
    if (p == line.npos || line.substr(p+1) != "HTTP/1.1")
        throw HttpError{400,"invalid_request_line"};
    Request req{std::string(line.substr(0,m)), std::string(line.substr(m+1,p-m-1)), {}, {}};
    if (req.method != "GET" && req.method != "POST") throw HttpError{405,"invalid_method"};
    if (req.path.empty() || req.path.size() > 128 || req.path.front() != '/' ||
        !std::all_of(req.path.begin(),req.path.end(),[](char c){return ascii_alnum(c) || c=='/' || c=='-';}))
        throw HttpError{400,"invalid_path"};
    auto at = first_end + 2;
    while (at < head_end) {
        const auto eol = buffer.find("\r\n",at);
        const auto header = std::string_view(buffer).substr(at,eol-at);
        const auto colon = header.find(':');
        const auto name = header.substr(0,colon);
        if (colon == header.npos || name.empty() ||
            !std::all_of(name.begin(),name.end(),[](char c){return ascii_alnum(c)||c=='-';}))
            throw HttpError{400,"invalid_header"};
        const auto value = trim(header.substr(colon+1));
        for (unsigned char c : value) if (c < 32 || c == 127) throw HttpError{400,"invalid_header"};
        if (!req.headers.emplace(lower(name), value).second) throw HttpError{400,"duplicate_header"};
        at = eol + 2;
    }
    const auto found = req.headers.find("host");
    if (found == req.headers.end() || found->second != host || req.headers.contains("origin") ||
        req.headers.contains("proxy-connection") || req.headers.contains("upgrade") ||
        req.headers.contains("expect") || req.headers.contains("transfer-encoding"))
        throw HttpError{400,"unsupported_host_or_transport"};
    std::size_t expected = 0;
    if (const auto it = req.headers.find("content-length"); it != req.headers.end()) {
        const auto* end = it->second.data() + it->second.size();
        const auto result = std::from_chars(it->second.data(),end,expected);
        if (result.ec != std::errc{} || result.ptr != end) throw HttpError{400,"invalid_length"};
    }
    if (expected > max_body) throw HttpError{413,"body_too_large"};
    if (req.method == "GET" && expected != 0) throw HttpError{400,"unexpected_get_body"};
    const auto body_begin = head_end + 4;
    while (buffer.size() < body_begin + expected)
        if (!read_more(sock,buffer,deadline)) throw HttpError{400,"short_body"};
    if (buffer.size() != body_begin + expected) throw HttpError{400,"unexpected_trailing_bytes"};
    req.body = buffer.substr(body_begin);
    return req;
}
int hex(char c) {
    if (c >= '0' && c <= '9') return c-'0';
    if (c >= 'a' && c <= 'f') return c-'a'+10;
    if (c >= 'A' && c <= 'F') return c-'A'+10;
    return -1;
}
std::string decode(std::string_view s) {
    std::string value;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (i + 2 >= s.size() || hex(s[i+1]) < 0 || hex(s[i+2]) < 0) throw HttpError{400,"invalid_escape"};
            c = static_cast<char>(hex(s[i+1])*16+hex(s[i+2]));
            i += 2;
        }
        if (static_cast<unsigned char>(c) < 32 || c == 127)
            throw HttpError{400,"invalid_form_value"};
        value += c;
    }
    return value;
}
const char* phrase(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 431: return "Request Header Fields Too Large";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    default: return "Internal Server Error";
    }
}
void send_response(SOCKET sock, const Response& r) {
    const DWORD timeout = 1000;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    const std::string data = "HTTP/1.1 " + std::to_string(r.status) + " " + phrase(r.status) +
        "\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nContent-Length: " + std::to_string(r.json.size()) + "\r\n\r\n" + r.json;
    std::size_t offset = 0;
    while (offset < data.size()) {
        const int sent = send(sock, data.data()+offset, static_cast<int>(data.size()-offset), 0);
        if (sent <= 0) break;
        offset += static_cast<std::size_t>(sent);
    }
    shutdown(sock, SD_SEND);
}
void client(SOCKET sock, const Handler& handler, std::string_view host) {
    const Socket own(sock);
    try {
        auto request = read_request(sock, host);
        if (!request.method.empty()) send_response(sock,handler(request));
    } catch (const HttpError& error) {
        send_response(sock,{error.status,"{\"error\":" + quote(error.reason) + "}"});
    } catch (...) {
        send_response(sock,{500,"{\"error\":\"internal_failure\"}"});
    }
}
}

Fields parse_form(const Request& req) {
    const auto kind = req.headers.find("content-type");
    if (kind == req.headers.end() || kind->second != "application/x-www-form-urlencoded")
        throw HttpError{415,"expected_form_body"};
    Fields fields;
    std::string_view input(req.body);
    while (!input.empty()) {
        const auto end = input.find('&');
        const auto item = input.substr(0,end);
        const auto equals = item.find('=');
        if (equals == item.npos || equals == 0 || fields.size() >= 8)
            throw HttpError{400,"invalid_form"};
        if (!fields.emplace(decode(item.substr(0,equals)),decode(item.substr(equals+1))).second)
            throw HttpError{400,"duplicate_form_key"};
        if (end == input.npos) break;
        input.remove_prefix(end+1);
        if (input.empty()) throw HttpError{400,"invalid_form"};
    }
    return fields;
}

std::string quote(std::string_view text) {
    std::string result{"\""};
    for (const char c : text) {
        if (c == '\\' || c == '"') result += '\\';
        if (static_cast<unsigned char>(c) < 32) {
            constexpr std::string_view digits = "0123456789abcdef";
            result += "\\u00";
            result += digits[static_cast<unsigned char>(c) >> 4];
            result += digits[static_cast<unsigned char>(c) & 15];
        } else result += c;
    }
    return result + '"';
}

void serve(std::uint16_t port, const Handler& handler) {
    const Network net;
    const Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.get() == INVALID_SOCKET) throw std::runtime_error("cannot create local listener");
    const BOOL exclusive = TRUE;
    check(setsockopt(listener.get(),SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)), "exclusive bind");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    check(bind(listener.get(),reinterpret_cast<const sockaddr*>(&address),sizeof(address)), "loopback bind");
    check(listen(listener.get(),32), "listen");
    int len = sizeof(address);
    check(getsockname(listener.get(),reinterpret_cast<sockaddr*>(&address),&len), "getsockname");
    const auto host = "127.0.0.1:" + std::to_string(ntohs(address.sin_port));
    if (!SetConsoleCtrlHandler(stop_handler,TRUE)) throw std::runtime_error("cannot install Ctrl+C handler");
    std::mutex mu;
    std::condition_variable cv;
    std::deque<SOCKET> pending;
    bool done = false;
    std::vector<std::jthread> workers;
    const auto close_queue = [&] {
        {
            const std::scoped_lock lock(mu);
            done = true;
            for (const auto sock : pending) closesocket(sock);
            pending.clear();
        }
        cv.notify_all();
    };
    try {
        for (int i = 0; i < 4; ++i) workers.emplace_back([&]{
            for (;;) {
                SOCKET sock;
                {
                    std::unique_lock lock(mu);
                    cv.wait(lock,[&]{return done || !pending.empty();});
                    if (done) return;
                    sock = pending.front();
                    pending.pop_front();
                }
                client(sock,handler,host);
            }
        });
        std::cout << "READY http://" << host << " local-dev-api/1 native_dfo=unverified" << std::endl;
        while (!stopped) {
            fd_set reads;
            FD_ZERO(&reads);
            FD_SET(listener.get(), &reads);
            timeval timeout{0,250000};
            const int result = select(0,&reads,nullptr,nullptr,&timeout);
            check(result,"select");
            if (!result) continue;
            const SOCKET sock = accept(listener.get(),nullptr,nullptr);
            if (sock == INVALID_SOCKET) continue;
            {
                const std::scoped_lock lock(mu);
                if (pending.size() >= 16) {
                    closesocket(sock);
                    continue;
                }
                pending.push_back(sock);
            }
            cv.notify_one();
        }
    } catch (...) {
        close_queue();
        throw;
    }
    close_queue();
}
}
