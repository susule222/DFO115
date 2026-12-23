// Synthetic directory availability probe, allowed ONLY in an offline Sandbox.
// Fixed loopback directory ports only. No game socket, credentials, key decryption,
// original client execution, service control, database or 100US access.
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include "../src/channel_wire.hpp"

namespace cw = dfo115::channel_wire;
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto timeout = 3s;

void offline_guard() {
    wchar_t username[260]{};
    DWORD count = static_cast<DWORD>(std::size(username));
    if (!GetUserNameW(username, &count) || std::wstring_view(username) != L"WDAGUtilityAccount")
        throw std::runtime_error("directory probe denied outside Windows Sandbox");
    ULONG bytes = 16384;
    std::vector<unsigned char> memory(bytes);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    auto status = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &bytes);
    if (status == ERROR_BUFFER_OVERFLOW) {
        memory.resize(bytes);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        status = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &bytes);
    }
    if (status != NO_ERROR && status != ERROR_NO_DATA)
        throw std::runtime_error("directory probe adapter audit failed");
    if (status == NO_ERROR) for (auto* a = adapters; a; a = a->Next)
        if (a->IfType != IF_TYPE_SOFTWARE_LOOPBACK && a->OperStatus == IfOperStatusUp && a->FirstUnicastAddress)
            throw std::runtime_error("directory probe requires no active nonloopback adapter");
}
struct Network {
    Network() { WSADATA w{}; if (WSAStartup(MAKEWORD(2, 2), &w) != 0) throw std::runtime_error("probe WSAStartup failed"); }
    ~Network() { WSACleanup(); }
};
struct Socket {
    SOCKET value = INVALID_SOCKET;
    explicit Socket(SOCKET s) : value(s) { if (s == INVALID_SOCKET) throw std::runtime_error("probe socket failed"); }
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};
void fail_wsa(const char* operation, int error) {
    throw std::runtime_error(std::string(operation) + ": " + std::to_string(error));
}
void wait_socket(SOCKET socket, bool writing, Clock::time_point deadline) {
    const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - Clock::now()).count();
    if (left <= 0) throw std::runtime_error("directory probe 3000ms deadline exceeded");
    timeval tv{static_cast<long>(left / 1000000), static_cast<long>(left % 1000000)};
    fd_set ready, errors;
    FD_ZERO(&ready); FD_SET(socket, &ready);
    FD_ZERO(&errors); FD_SET(socket, &errors);
    const auto n = select(0, writing ? nullptr : &ready, writing ? &ready : nullptr, &errors, &tv);
    if (n == SOCKET_ERROR) fail_wsa("probe select", WSAGetLastError());
    if (n == 0) throw std::runtime_error("directory probe 3000ms deadline exceeded");
    if (FD_ISSET(socket, &errors)) {
        int error = 0, length = sizeof(error);
        if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) == SOCKET_ERROR)
            fail_wsa("probe socket error query", WSAGetLastError());
        fail_wsa("probe socket exceptional state", error);
    }
}
cw::Bytes request(cw::byte id, std::span<const cw::byte> body = {}) {
    auto frame = cw::response(id, body);
    frame[0] = 0;
    return frame;
}
std::string json_quote(std::string_view value) {
    std::string result = "\"";
    constexpr std::string_view hex = "0123456789abcdef";
    for (const unsigned char c : value) {
        if (c < 0x20) { result += "\\u00"; result += hex[c >> 4]; result += hex[c & 15]; }
        else { if (c == '"' || c == '\\') result += '\\'; result += static_cast<char>(c); }
    }
    return result + '"';
}
struct Result {
    bool success{}, connected{}, eof{};
    std::size_t sent{}, received{};
    unsigned frames{};
    std::array<std::size_t, 3> lengths{};
    long long elapsed_ms{};
    std::string error;
};

void exchange(Result& result, Clock::time_point deadline, unsigned short port) {
    Network network;
    Socket socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    u_long nonblocking = 1;
    if (ioctlsocket(socket.value, FIONBIO, &nonblocking) == SOCKET_ERROR)
        fail_wsa("probe nonblocking mode", WSAGetLastError());
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    destination.sin_port = htons(port);
    if (connect(socket.value, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) == SOCKET_ERROR) {
        const auto error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS) fail_wsa("probe connect", error);
        wait_socket(socket.value, true, deadline);
        int completed = 0, length = sizeof(completed);
        if (getsockopt(socket.value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&completed), &length) == SOCKET_ERROR)
            fail_wsa("probe connect completion query", WSAGetLastError());
        if (completed != 0) fail_wsa("probe connect completion", completed);
    }
    result.connected = true;
    const cw::Bytes dummy(32, static_cast<cw::byte>('0')); // Public synthetic preface, not a credential.
    auto bytes = request(11, dummy);
    for (const cw::byte id : {cw::byte(9), cw::byte(1)}) {
        const auto next = request(id); bytes.insert(bytes.end(), next.begin(), next.end());
    }
    while (result.sent < bytes.size()) {
        wait_socket(socket.value, true, deadline);
        const auto n = send(socket.value, reinterpret_cast<const char*>(bytes.data() + result.sent),
                            static_cast<int>(bytes.size() - result.sent), 0);
        if (n == SOCKET_ERROR) {
            const auto error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) continue;
            fail_wsa("probe send", error);
        }
        if (n == 0) throw std::runtime_error("directory probe zero-byte send");
        result.sent += static_cast<std::size_t>(n);
    }
    cw::Parser parser(1, 65536, 3);
    constexpr std::array<cw::byte, 3> expected{12, 10, 3};
    while (!result.eof) {
        wait_socket(socket.value, false, deadline);
        std::array<cw::byte, 4096> buf{};
        const auto n = recv(socket.value, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0);
        if (n == SOCKET_ERROR) {
            const auto error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) continue;
            fail_wsa("probe receive", error);
        }
        if (n == 0) { result.eof = true; parser.finish(); break; }
        result.received += static_cast<std::size_t>(n);
        auto frames = parser.feed(std::span<const cw::byte>(buf).first(static_cast<std::size_t>(n)));
        for (auto& frame : frames) {
            if (result.frames >= expected.size() || frame.id != expected[result.frames] ||
                !std::all_of(frame.reserved.begin(), frame.reserved.end(), [](cw::byte b) { return b == 0; }))
                throw std::runtime_error("directory probe response order or reserved fields mismatch");
            if (result.frames == 0) {
                if (frame.body.size() != 36 ||
                    !std::all_of(frame.body.begin(), frame.body.begin() + 4, [](cw::byte b) { return b == 0; }))
                    throw std::runtime_error("directory probe key-response layout mismatch");
                // Validate only wire shape; never use, log or decrypt the returned key.
                if (!std::all_of(frame.body.begin() + 4, frame.body.end(), [](cw::byte b) {
                    return (b >= '0' && b <= '9') || (b >= 'a' && b <= 'f');
                })) throw std::runtime_error("directory probe key-response text shape mismatch");
            } else if (frame.body.empty()) throw std::runtime_error("directory probe empty data response");
            result.lengths[result.frames] = frame.total_bytes();
            ++result.frames;
            SecureZeroMemory(frame.body.data(), frame.body.size());
        }
        SecureZeroMemory(buf.data(), buf.size());
    }
    if (result.frames != 3 || result.sent != 65)
        throw std::runtime_error("directory probe incomplete request or response sequence");
    result.success = true;
}

std::string json(const Result& r, unsigned short port) {
    return "{\"success\":" + std::string(r.success ? "true" : "false") +
        ",\"traffic_source\":\"synthetic_guest_probe_not_DFO\",\"probe_pid\":" + std::to_string(GetCurrentProcessId()) +
        ",\"endpoint\":\"127.0.0.1:" + std::to_string(port) + "\",\"network_timeout_ms\":3000,\"guest_only\":true,"
        "\"original_client_executed\":false,\"game_packets_sent\":false,\"key_decryption\":false,"
        "\"database_access\":false,\"service_control\":false,\"100us_access\":false,\"connected\":" +
        (r.connected ? "true" : "false") + ",\"request_frames\":[11,9,1],\"sent_bytes\":" + std::to_string(r.sent) +
        ",\"received_bytes\":" + std::to_string(r.received) + ",\"received_frame_count\":" + std::to_string(r.frames) +
        ",\"expected_response_frames\":[12,10,3],\"response_total_lengths\":[" + std::to_string(r.lengths[0]) + ',' +
        std::to_string(r.lengths[1]) + ',' + std::to_string(r.lengths[2]) + "],\"eof_observed\":" +
        (r.eof ? "true" : "false") + ",\"elapsed_ms\":" + std::to_string(r.elapsed_ms) +
        ",\"error\":" + json_quote(r.error) + '}';
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        const bool replay=argc==2&&std::wstring_view(argv[1])==L"--offline-sandbox-prologue-replay";
        if (argc != 2 || (!replay&&std::wstring_view(argv[1]) != L"--offline-sandbox"))
            throw std::runtime_error("usage: dfo115_native_directory_live --offline-sandbox | --offline-sandbox-prologue-replay");
        const unsigned short port=replay?31165:31155;
        offline_guard(); // Before WSAStartup, connection or guest receipt write.
        Result result;
        const auto start = Clock::now();
        try { exchange(result, start + timeout, port); }
        catch (const std::exception& e) { result.error = e.what(); }
        result.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        const auto receipt = json(result,port);
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(replay?L"C:\\dfo-evidence\\replay-directory-live.json":L"C:\\dfo-evidence\\native-directory-live.json", std::ios::binary | std::ios::trunc);
        file << receipt << '\n'; file.flush(); file.close();
        std::cout << receipt << '\n';
        return result.success ? 0 : 2;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
