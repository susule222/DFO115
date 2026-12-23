// Guest-only passive debugger for the pinned, unmodified x86 launcher.
// Hardware execution breakpoints only: no WriteProcessMemory, software INT3,
// substituted API return, network response, credentials, or game protection work.
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr std::string_view expected_sha =
    "40602e7835046342d5d97ed5b159775bafcd19e16ced0a6e9fc80bd0de303a4a";
constexpr std::array<DWORD, 4> rvas{0x538d0, 0x539e3, 0x539e6, 0x55688};
constexpr DWORD wx86_breakpoint = 0x4000001f;
constexpr DWORD wx86_single_step = 0x4000001e;

class Handle {
    HANDLE h_{};
public:
    explicit Handle(HANDLE h = nullptr) : h_(h) {}
    ~Handle() { if (h_ && h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator HANDLE() const { return h_; }
    bool valid() const { return h_ && h_ != INVALID_HANDLE_VALUE; }
};

std::string q(std::string_view s) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string o = "\"";
    for (const unsigned char c : s) {
        if (c < 32) { o += "\\u00"; o += hex[c >> 4]; o += hex[c & 15]; }
        else { if (c == '"' || c == '\\') o += '\\'; o += static_cast<char>(c); }
    }
    return o + '"';
}

std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    const int n = static_cast<int>(s.size());
    const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        s.data(), n, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), n,
        out.data(), needed, nullptr, nullptr) != needed) return {};
    return out;
}

std::string hexnum(std::uint64_t x) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string s;
    do { s += hex[x & 15]; x >>= 4; } while (x);
    std::reverse(s.begin(), s.end());
    return "0x" + s;
}

std::string hash_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open launcher for hash");
    const auto length = f.tellg();
    if (length != std::streampos(4505128)) throw std::runtime_error("wrong launcher size");
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("cannot read launcher");
    BCRYPT_ALG_HANDLE alg{};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("hash provider unavailable");
    std::array<unsigned char, 32> out{};
    const auto rc = BCryptHash(alg, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()),
        out.data(), static_cast<ULONG>(out.size()));
    BCryptCloseAlgorithmProvider(alg, 0);
    if (rc < 0) throw std::runtime_error("hash failed");
    constexpr std::string_view hex = "0123456789abcdef";
    std::string s;
    for (const auto b : out) { s += hex[b >> 4]; s += hex[b & 15]; }
    return s;
}

void attest_guest() {
    wchar_t user[260]{};
    DWORD count = static_cast<DWORD>(std::size(user));
    if (!GetUserNameW(user, &count) || std::wstring_view(user) != L"WDAGUtilityAccount")
        throw std::runtime_error("launch denied outside Windows Sandbox account");
    ULONG size = 16 * 1024;
    std::vector<unsigned char> memory(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    auto rc = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        memory.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        rc = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &size);
    }
    if (rc != NO_ERROR && rc != ERROR_NO_DATA)
        throw std::runtime_error("cannot attest offline guest");
    if (rc == NO_ERROR) for (auto* a = adapters; a; a = a->Next)
        if (a->IfType != IF_TYPE_SOFTWARE_LOOPBACK && a->OperStatus == IfOperStatusUp && a->FirstUnicastAddress)
            throw std::runtime_error("guest has an active non-loopback adapter");
}

std::filesystem::path stage_guest() {
    const std::filesystem::path source = L"C:\\dfo-original";
    if (hash_file(source / L"NeopleLauncher.exe") != expected_sha)
        throw std::runtime_error("source identity mismatch");
    const auto path = std::filesystem::path(L"C:\\dfo-launcher-trace") /
        (L"run-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directories(path))
        throw std::runtime_error("refusing existing guest staging directory");
    // Minimal no-argument launcher preparation, not a complete DFO installation.
    for (const auto* name : {L"NeopleLauncher.exe", L"steam_api.dll", L"version.ini",
                            L"version.inf", L"launcher_setting.ini", L"DFO.ico"}) {
        if (std::filesystem::is_regular_file(source / name))
            std::filesystem::copy_file(source / name, path / name);
    }
    if (hash_file(path / L"NeopleLauncher.exe") != expected_sha)
        throw std::runtime_error("staged identity mismatch");
    return path;
}

bool read32(HANDLE process, DWORD address, DWORD& out) {
    SIZE_T read = 0;
    return ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)),
        &out, sizeof(out), &read) && read == sizeof(out);
}

struct BoundedText { std::string text; bool terminated{}; bool readable{true}; };
BoundedText read_ascii(HANDLE process, DWORD address, std::size_t bound) {
    BoundedText result;
    if (!address) { result.readable = false; return result; }
    for (std::size_t i = 0; i < bound; ++i) {
        if (i > std::numeric_limits<DWORD>::max() - address) { result.readable = false; break; }
        char c{};
        SIZE_T read = 0;
        const auto p = static_cast<std::uintptr_t>(address) + i;
        if (!ReadProcessMemory(process, reinterpret_cast<const void*>(p), &c, 1, &read) || read != 1) {
            result.readable = false; break;
        }
        if (!c) { result.terminated = true; break; }
        result.text += c;
    }
    return result;
}

std::string redacted_url(std::string_view raw) {
    const auto scheme = raw.find("://");
    if (scheme == std::string_view::npos || scheme > 8) return "[unparsed-url]";
    const auto authority_begin = scheme + 3;
    const auto authority_end = raw.find_first_of("/?#", authority_begin);
    const auto end = authority_end == std::string_view::npos ? raw.size() : authority_end;
    const auto at = raw.rfind('@', end ? end - 1 : 0);
    std::string result(raw);
    if (at != std::string_view::npos && at >= authority_begin && at < end)
        result.replace(authority_begin, at - authority_begin + 1, "[userinfo-redacted]@");
    const auto query = result.find_first_of("?#");
    if (query != std::string::npos) result.replace(query, std::string::npos, "?[redacted]");
    return result;
}

std::string executable_basename(std::string_view command) {
    while (!command.empty() && command.front() == ' ') command.remove_prefix(1);
    const bool quoted = !command.empty() && command.front() == '"';
    if (quoted) command.remove_prefix(1);
    const auto end = command.find(quoted ? '"' : ' ');
    command = command.substr(0, end);
    const auto slash = command.find_last_of("/\\");
    if (slash != std::string_view::npos) command.remove_prefix(slash + 1);
    return std::string(command);
}

struct Captions { DWORD pid{}; std::vector<std::string> seen; };
void add_caption(Captions& c, const wchar_t* s, std::size_t n) {
    if (!n || c.seen.size() >= 32) return;
    auto text = utf8(std::wstring_view(s, n));
    if (!text.empty() && std::find(c.seen.begin(), c.seen.end(), text) == c.seen.end())
        c.seen.push_back(std::move(text));
}
BOOL CALLBACK label(HWND h, LPARAM p) {
    auto& c = *reinterpret_cast<Captions*>(p);
    DWORD pid{};
    GetWindowThreadProcessId(h, &pid);
    if (pid != c.pid) return TRUE;
    wchar_t type[32]{}, text[512]{};
    GetClassNameW(h, type, static_cast<int>(std::size(type)));
    if (std::wstring_view(type) != L"Static") return TRUE;
    DWORD_PTR length{};
    if (SendMessageTimeoutW(h, WM_GETTEXT, std::size(text), reinterpret_cast<LPARAM>(text),
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &length) && length < std::size(text))
        add_caption(c, text, static_cast<std::size_t>(length));
    return TRUE;
}
BOOL CALLBACK caption(HWND h, LPARAM p) {
    auto& c = *reinterpret_cast<Captions*>(p);
    DWORD pid{};
    GetWindowThreadProcessId(h, &pid);
    if (pid != c.pid || !IsWindowVisible(h)) return TRUE;
    wchar_t text[400]{};
    const int n = GetWindowTextW(h, text, static_cast<int>(std::size(text)));
    if (n > 0) add_caption(c, text, static_cast<std::size_t>(n));
    EnumChildWindows(h, label, p);
    return TRUE;
}

struct Debugger {
    HANDLE process{};
    DWORD pid{};
    DWORD base{};
    std::ofstream& output;
    unsigned installs{};
    unsigned hardware_hits{};
    unsigned startup_breaks{};
    bool seen_download{};
    bool seen_return{};
    bool seen_create{};
    bool exited{};
    unsigned records{};
    void log(const std::string& fields) {
        if (records++ < 256) output << '{' << fields << '}' << std::endl;
    }
    bool install(DWORD tid) {
        if (!base) return false;
        const Handle thread(OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION,
            FALSE, tid));
        if (!thread.valid() || GetProcessIdOfThread(thread) != pid) return false;
        WOW64_CONTEXT c{};
        c.ContextFlags = WOW64_CONTEXT_DEBUG_REGISTERS;
        if (!Wow64GetThreadContext(thread, &c)) {
            log("\"kind\":\"hardware_install_failed\",\"step\":\"get_context\",\"error\":" +
                std::to_string(GetLastError()));
            return false;
        }
        c.Dr0 = base + rvas[0]; c.Dr1 = base + rvas[1];
        c.Dr2 = base + rvas[2]; c.Dr3 = base + rvas[3];
        c.Dr6 = 0; c.Dr7 = 0x55; // Local enables; all execution, 1-byte length.
        if (!Wow64SetThreadContext(thread, &c)) {
            log("\"kind\":\"hardware_install_failed\",\"step\":\"set_context\",\"error\":" +
                std::to_string(GetLastError()));
            return false;
        }
        ++installs;
        return true;
    }
    DWORD exception(const DEBUG_EVENT& e) {
        const DWORD code = e.u.Exception.ExceptionRecord.ExceptionCode;
        if ((code == EXCEPTION_BREAKPOINT || code == wx86_breakpoint) && startup_breaks < 2) {
            ++startup_breaks;
            const bool ok = install(e.dwThreadId);
            log("\"kind\":\"startup_breakpoint\",\"code\":" + q(hexnum(code)) +
                ",\"hardware_installed\":" + (ok ? "true" : "false"));
            return DBG_CONTINUE;
        }
        if (code != EXCEPTION_SINGLE_STEP && code != wx86_single_step) return DBG_EXCEPTION_NOT_HANDLED;
        const Handle thread(OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION,
            FALSE, e.dwThreadId));
        if (!thread.valid() || GetProcessIdOfThread(thread) != pid) return DBG_EXCEPTION_NOT_HANDLED;
        WOW64_CONTEXT c{};
        c.ContextFlags = WOW64_CONTEXT_DEBUG_REGISTERS | WOW64_CONTEXT_CONTROL | WOW64_CONTEXT_INTEGER;
        if (!Wow64GetThreadContext(thread, &c)) return DBG_EXCEPTION_NOT_HANDLED;
        if (c.Eip < base || !(c.Dr6 & 15)) return DBG_EXCEPTION_NOT_HANDLED;
        const auto it = std::find(rvas.begin(), rvas.end(), c.Eip - base);
        if (it == rvas.end()) return DBG_EXCEPTION_NOT_HANDLED;
        ++hardware_hits;
        const std::string prefix = "\"rva\":" + q(hexnum(c.Eip - base)) + ",";
        if (it == rvas.begin()) {
            seen_download = true;
            log(prefix + "\"kind\":\"download_helper_entered\"");
        } else if (it == rvas.begin() + 1) {
            DWORD url_ptr{};
            const bool ptr_ok = c.Esp <= std::numeric_limits<DWORD>::max() - 4 && read32(process, c.Esp + 4, url_ptr);
            const auto url = ptr_ok ? read_ascii(process, url_ptr, 512) : BoundedText{{}, false, false};
            log(prefix + "\"kind\":\"InternetOpenUrlA_call\",\"url\":" +
                q(url.readable ? redacted_url(url.text) : "[unreadable]") +
                ",\"url_complete\":" + (url.terminated ? "true" : "false") +
                ",\"query_and_userinfo\":\"redacted\"");
        } else if (it == rvas.begin() + 2) {
            seen_return = true;
            log(prefix + "\"kind\":\"InternetOpenUrlA_return\",\"handle_null\":" +
                (c.Eax == 0 ? "true" : "false") + ",\"last_error\":null,\"last_error_reason\":\"not_read_from_unverified_teb_offset\"");
        } else {
            seen_create = true;
            DWORD command_ptr{};
            const bool ok = c.Esp <= std::numeric_limits<DWORD>::max() - 4 && read32(process, c.Esp + 4, command_ptr);
            const auto text = ok ? read_ascii(process, command_ptr, 8192) : BoundedText{{}, false, false};
            const auto count = std::count(text.text.begin(), text.text.end(), '?');
            log(prefix + "\"kind\":\"CreateProcessA_call\",\"command_executable_basename\":" +
                q(text.readable ? executable_basename(text.text) : "[unreadable]") +
                ",\"question_delimiters\":" + std::to_string(count) +
                ",\"command_complete\":" + (text.terminated ? "true" : "false") +
                ",\"command_body_retained\":false");
        }
        // Standard resume from an execution hardware breakpoint; no instruction is skipped.
        c.ContextFlags = WOW64_CONTEXT_DEBUG_REGISTERS | WOW64_CONTEXT_CONTROL;
        c.Dr6 = 0;
        c.EFlags |= 0x10000; // RF for the interrupted instruction only.
        if (!Wow64SetThreadContext(thread, &c))
            throw std::runtime_error("cannot resume own hardware breakpoint");
        return DBG_CONTINUE;
    }
    void event(const DEBUG_EVENT& e) {
        if (e.dwProcessId != pid) throw std::runtime_error("unexpected debug process");
        DWORD status = DBG_CONTINUE;
        switch (e.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT: {
            if (e.u.CreateProcessInfo.hFile) CloseHandle(e.u.CreateProcessInfo.hFile);
            const auto image = reinterpret_cast<std::uintptr_t>(e.u.CreateProcessInfo.lpBaseOfImage);
            if (image > std::numeric_limits<DWORD>::max() - rvas.back())
                throw std::runtime_error("not a 32-bit image base");
            base = static_cast<DWORD>(image);
            log("\"kind\":\"debug_process_created\",\"image_base\":" + q(hexnum(base)));
            install(e.dwThreadId);
            break;
        }
        case CREATE_THREAD_DEBUG_EVENT: install(e.dwThreadId); break;
        case LOAD_DLL_DEBUG_EVENT:
            if (e.u.LoadDll.hFile) CloseHandle(e.u.LoadDll.hFile);
            break;
        case EXCEPTION_DEBUG_EVENT: status = exception(e); break;
        case EXIT_PROCESS_DEBUG_EVENT:
            exited = true;
            log("\"kind\":\"debug_process_exited\",\"exit_code\":" + std::to_string(e.u.ExitProcess.dwExitCode));
            break;
        default: break; // OutputDebugString payloads intentionally not read.
        }
        if (!ContinueDebugEvent(e.dwProcessId, e.dwThreadId, status))
            throw std::runtime_error("ContinueDebugEvent failed");
    }
};

int observe() {
    attest_guest(); // Before any guest write, target hash/open, or launch.
    std::ofstream output(L"C:\\dfo-evidence\\launcher-observed.jsonl", std::ios::app);
    if (!output) throw std::runtime_error("guest output unavailable");
    output << "{\"kind\":\"observer_begin\",\"network\":\"no_active_non_loopback\","
        "\"arguments\":\"none\",\"target_sha256\":" << q(expected_sha) <<
        ",\"observation_method\":\"wow64_hardware_execution_breakpoints\",\"target_code_writes\":0}" << std::endl;
    const auto cwd = stage_guest();
    const auto exe = cwd / L"NeopleLauncher.exe";
    std::wstring command = L"\"" + exe.wstring() + L"\"";
    const Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.valid()) throw std::runtime_error("cannot create own-process job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        throw std::runtime_error("cannot configure own-process job");
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
        DEBUG_ONLY_THIS_PROCESS | CREATE_SUSPENDED, nullptr, cwd.c_str(), &start, &info))
        throw std::runtime_error("launcher CreateProcess failed: " + std::to_string(GetLastError()));
    const Handle process(info.hProcess), thread(info.hThread);
    if (!AssignProcessToJobObject(job, process)) {
        TerminateProcess(process, 125);
        throw std::runtime_error("cannot contain own launcher in job");
    }
    if (!DebugSetProcessKillOnExit(TRUE) || ResumeThread(thread) == static_cast<DWORD>(-1)) {
        TerminateProcess(process, 125);
        throw std::runtime_error("cannot start contained debuggee");
    }
    Debugger d{process, info.dwProcessId, 0, output};
    Captions captions{info.dwProcessId, {}};
    auto next_ui = Clock::now();
    const auto until = Clock::now() + 20s;
    while (!d.exited && Clock::now() < until && d.records < 250) {
        DEBUG_EVENT e{};
        if (WaitForDebugEvent(&e, 50)) d.event(e);
        else if (GetLastError() != ERROR_SEM_TIMEOUT)
            throw std::runtime_error("WaitForDebugEvent failed: " + std::to_string(GetLastError()));
        if (Clock::now() >= next_ui) {
            EnumWindows(caption, reinterpret_cast<LPARAM>(&captions));
            next_ui = Clock::now() + 500ms;
        }
    }
    bool stopped = d.exited;
    if (!d.exited) {
        const bool requested = TerminateProcess(process, 125) != FALSE;
        const auto drain_until = Clock::now() + 3s;
        while (!d.exited && Clock::now() < drain_until) {
            DEBUG_EVENT e{};
            if (WaitForDebugEvent(&e, 50)) d.event(e);
        }
        stopped = requested && d.exited;
    }
    for (const auto& text : captions.seen) d.log("\"kind\":\"own_process_caption\",\"text\":" + q(text));
    d.log("\"kind\":\"observer_end\",\"hardware_installs\":" + std::to_string(d.installs) +
        ",\"hardware_hits\":" + std::to_string(d.hardware_hits) +
        ",\"download_helper_observed\":" + (d.seen_download ? "true" : "false") +
        ",\"open_url_return_observed\":" + (d.seen_return ? "true" : "false") +
        ",\"create_process_call_observed\":" + (d.seen_create ? "true" : "false") +
        ",\"own_process_stopped\":" + (stopped ? "true" : "false") +
        ",\"target_code_writes\":0,\"network_responses_provided\":0");
    return stopped && d.hardware_hits != 0 ? 0 : 2;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"--self-test") {
            if (q("\"\n\\") != "\"\\\"\\u000a\\\\\"" ||
                redacted_url("http://u:p@localhost/x?token=x") != "http://[userinfo-redacted]@localhost/x?[redacted]" ||
                executable_basename("\"C:\\test path\\DFO.exe\" user?secret") != "DFO.exe")
                throw std::runtime_error("pure helper self-test failed");
            std::cout << "{\"self_test\":true,\"target_execution\":false}\n";
            return 0;
        }
        if (argc != 1) throw std::runtime_error("usage: dfo115_launcher_observe [--self-test]");
        return observe();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
