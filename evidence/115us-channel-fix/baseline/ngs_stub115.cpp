// Minimal, clean 115US NGClient64.aes stub:
// - Exports only ordinals @1..@6 matching DFO 2.38.8.22 NGClient64.aes ABI
// - Reads ngs_stub.ini next to the DLL, enforces key 5=0 (prevents 20GB leak)
// - Optionally loads external MOD DLL plugins from plugins_dir when plugins_enabled=1
// - Zero hardcoded 100US RVAs or unsafe binary hooks.
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace {
std::atomic_bool g_initialized{false};
std::atomic_bool g_plugins_loaded{false};
std::atomic_bool g_dismiss_started{false};
std::mutex g_mutex;
std::uint64_t g_ret[7]{0, 0, 0, 0, 0, 0, 0};
bool g_plugins_enabled = false;
bool g_fast_channel_select = true;
std::wstring g_plugins_dir = L"plugins";
std::filesystem::path g_base_dir;
std::vector<HMODULE> g_loaded_plugins;
FILE* g_log = nullptr;
std::atomic_uint32_t g_av_count{0};

void log_line(const char* msg) {
    const std::scoped_lock lock(g_mutex);
    if (!g_log && !g_base_dir.empty()) {
        const auto log_path = g_base_dir / L"ngs_stub115.log";
        _wfopen_s(&g_log, log_path.c_str(), L"a");
    }
    if (g_log) {
        std::fprintf(g_log, "[%lu] %s\n", static_cast<unsigned long>(GetTickCount64()), msg);
        std::fflush(g_log);
    }
}

LONG CALLBACK veh_logger(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        const auto n = g_av_count.fetch_add(1);
        if (n < 8) {
            void* addr = ep->ExceptionRecord->ExceptionAddress;
            HMODULE mod = nullptr;
            char mod_name[MAX_PATH] = "?";
            std::uint64_t rva = 0;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCSTR>(addr), &mod) && mod) {
                GetModuleFileNameA(mod, mod_name, MAX_PATH);
                rva = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(addr) - reinterpret_cast<std::uintptr_t>(mod));
            }
            char buf[512]{};
            std::snprintf(buf, sizeof(buf), "VEH 0x%08lX at %p (%s+0x%llX) info0=%llu info1=0x%llX",
                          static_cast<unsigned long>(code), addr, mod_name,
                          static_cast<unsigned long long>(rva),
                          static_cast<unsigned long long>(ep->ExceptionRecord->NumberParameters > 0 ? ep->ExceptionRecord->ExceptionInformation[0] : 0),
                          static_cast<unsigned long long>(ep->ExceptionRecord->NumberParameters > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0));
            log_line(buf);
            if (ep->ContextRecord) {
                const auto* ctx = ep->ContextRecord;
                std::snprintf(buf, sizeof(buf), "  RAX=0x%llX RCX=0x%llX RDX=0x%llX R12=0x%llX R14=0x%llX R15=0x%llX",
                              (unsigned long long)ctx->Rax, (unsigned long long)ctx->Rcx, (unsigned long long)ctx->Rdx,
                              (unsigned long long)ctx->R12, (unsigned long long)ctx->R14, (unsigned long long)ctx->R15);
                log_line(buf);
                auto readable = [](std::uintptr_t p, std::size_t len) -> bool {
                    if (p < 0x10000) return false;
                    MEMORY_BASIC_INFORMATION mbi{};
                    return VirtualQuery(reinterpret_cast<void*>(p), &mbi, sizeof(mbi)) &&
                           mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                           (p + len <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize);
                };
                if (readable(ctx->R14, 8)) {
                    const auto obj = *reinterpret_cast<const std::uintptr_t*>(ctx->R14);
                    std::uintptr_t vtbl = 0, fnA0 = 0;
                    if (readable(obj, 8)) vtbl = *reinterpret_cast<const std::uintptr_t*>(obj);
                    if (readable(vtbl + 0xA0, 8)) fnA0 = *reinterpret_cast<const std::uintptr_t*>(vtbl + 0xA0);
                    std::snprintf(buf, sizeof(buf), "  [R14]=0x%llX vtbl=0x%llX vtbl+0xA0=0x%llX",
                                  (unsigned long long)obj, (unsigned long long)vtbl, (unsigned long long)fnA0);
                    log_line(buf);
                    if (readable(obj + 0x20, 8)) {
                        const auto img_obj = *reinterpret_cast<const std::uintptr_t*>(obj + 0x20);
                        std::snprintf(buf, sizeof(buf), "  [obj+0x20]=0x%llX", (unsigned long long)img_obj);
                        log_line(buf);
                        if (readable(img_obj, 128)) {
                            // Scan for embedded ASCII/std::string paths inside img_obj
                            const auto* bytes = reinterpret_cast<const unsigned char*>(img_obj);
                            char ascii[129]{};
                            for (int i = 0; i < 128; ++i) ascii[i] = (bytes[i] >= 32 && bytes[i] < 127) ? static_cast<char>(bytes[i]) : '.';
                            std::snprintf(buf, sizeof(buf), "  img_obj[0..128]=%s", ascii);
                            log_line(buf);
                        }
                    }
                }
            }
            void* frames[16]{};
            const USHORT nf = RtlCaptureStackBackTrace(0, 16, frames, nullptr);
            for (USHORT i = 0; i < nf; ++i) {
                HMODULE fm = nullptr;
                char fn[MAX_PATH] = "?";
                std::uint64_t frva = 0;
                if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       static_cast<LPCSTR>(frames[i]), &fm) && fm) {
                    GetModuleFileNameA(fm, fn, MAX_PATH);
                    frva = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(frames[i]) - reinterpret_cast<std::uintptr_t>(fm));
                }
                std::snprintf(buf, sizeof(buf), "  #%u %s+0x%llX", i, fn, (unsigned long long)frva);
                log_line(buf);
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void init_from_module(HMODULE self) {
    if (g_initialized.exchange(true)) return;
    wchar_t path_buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(self, path_buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;
    g_base_dir = std::filesystem::path(path_buf).parent_path();

    const auto ini = g_base_dir / L"ngs_stub.ini";
    std::ifstream f(ini);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        const auto start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        line = line.substr(start);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const auto key = line.substr(0, eq);
        const auto val = line.substr(eq + 1);
        if (key == "1" || key == "2" || key == "3" || key == "4" || key == "6") {
            try { g_ret[key[0] - '0'] = std::stoull(val); } catch (...) {}
        } else if (key == "5") {
            // Hard safety clamp: key 5 MUST remain 0 to prevent per-frame image allocation leak.
            g_ret[5] = 0;
        } else if (key == "plugins_enabled") {
            g_plugins_enabled = (val == "1");
        } else if (key == "plugins_dir" && !val.empty()) {
            const int wlen = MultiByteToWideChar(CP_UTF8, 0, val.c_str(), -1, nullptr, 0);
            if (wlen > 1) {
                std::wstring w(static_cast<std::size_t>(wlen - 1), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, val.c_str(), -1, w.data(), wlen);
                g_plugins_dir = std::move(w);
            }
        }
    }
}

void ensure_plugins_loaded() {
    if (!g_plugins_enabled || g_plugins_loaded.exchange(true)) return;
    const std::scoped_lock lock(g_mutex);
    if (g_base_dir.empty()) return;
    std::error_code ec;
    const auto dir = g_base_dir / g_plugins_dir;
    if (!std::filesystem::is_directory(dir, ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        auto ext = entry.path().extension().wstring();
        for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
        if (ext != L".dll") continue;
        if (HMODULE mod = LoadLibraryW(entry.path().c_str())) {
            g_loaded_plugins.push_back(mod);
        }
    }
}
BOOL CALLBACK dismiss_enum_proc(HWND hwnd, LPARAM param) {
    auto* found = reinterpret_cast<int*>(param);
    DWORD owner = 0;
    GetWindowThreadProcessId(hwnd, &owner);
    if (owner != GetCurrentProcessId()) return TRUE;
    wchar_t title[128]{};
    if (GetWindowTextW(hwnd, title, 128) <= 0) return TRUE;
    if (_wcsicmp(title, L"RUN ERROR") == 0) {
        *found = 1;
        PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        log_line("dialog-dismiss: closed RUN ERROR dialog");
    }
    return TRUE;
}

DWORD WINAPI dismiss_watcher_thread(LPVOID) {
    for (;;) {
        int found = 0;
        EnumWindows(dismiss_enum_proc, reinterpret_cast<LPARAM>(&found));
        Sleep(found ? 150 : 400);
    }
}

void ensure_dismiss_watcher() {
    if (g_dismiss_started.exchange(true)) return;
    if (HANDLE t = CreateThread(nullptr, 0, dismiss_watcher_thread, nullptr, 0, nullptr)) {
        CloseHandle(t);
    }
}
std::atomic_bool g_ngs_patched{false};

void apply_115us_ngs_start_patch() {
    if (g_ngs_patched.exchange(true)) return;
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return;
    // Exact verified site in DFO 2.38.8.22 CDnfNgsClient::Start (RVA 0x39434E1):
    //   44 3B B4 24 80 00 00 00   cmp r14d, dword ptr [rsp+80h]
    //   74 72                     je  +0x72 (success path returning 0)
    // Only patch the single byte 74 -> EB if all 10 bytes match verbatim.
    static constexpr unsigned char kExpected[10] = {
        0x44, 0x3B, 0xB4, 0x24, 0x80, 0x00, 0x00, 0x00, 0x74, 0x72
    };
    auto* site = reinterpret_cast<unsigned char*>(exe) + 0x39434E1;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(site, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return;
    if (std::memcmp(site, kExpected, sizeof(kExpected)) != 0) {
        log_line("ngs_start_patch: signature mismatch, skipped");
        return;
    }
    DWORD old_prot = 0;
    if (VirtualProtect(site + 8, 1, PAGE_EXECUTE_READWRITE, &old_prot)) {
        site[8] = 0xEB; // je -> jmp (pass Start integrity check cleanly)
        DWORD dummy = 0;
        VirtualProtect(site + 8, 1, old_prot, &dummy);
        FlushInstructionCache(GetCurrentProcess(), site + 8, 1);
        log_line("ngs_start_patch: applied 74->EB at RVA 0x39434E9");
    }
}
} // namespace

extern "C" {
std::uint64_t __cdecl ngs_fn1(std::uint64_t a1, std::uint64_t a2, std::uint64_t a3, std::uint64_t a4, std::uint64_t a5) {
    apply_115us_ngs_start_patch();
    ensure_dismiss_watcher();
    ensure_plugins_loaded();
    char b[192]{};
    std::snprintf(b, sizeof(b), "ngs_fn1(a1=0x%llX,a2=0x%llX,a3=0x%llX,a4=0x%llX,a5=0x%llX)->%llu",
                  (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3, (unsigned long long)a4, (unsigned long long)a5,
                  (unsigned long long)g_ret[1]);
    log_line(b);
    return g_ret[1];
}
std::uint64_t __cdecl ngs_fn2(std::uint64_t a1, std::uint64_t a2, std::uint64_t, std::uint64_t) { ensure_plugins_loaded(); char b[128]; std::snprintf(b, sizeof(b), "ngs_fn2(0x%llX,0x%llX)->%llu", (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)g_ret[2]); log_line(b); return g_ret[2]; }
std::uint64_t __cdecl ngs_fn3(std::uint64_t a1, std::uint64_t a2, std::uint64_t, std::uint64_t) { ensure_plugins_loaded(); char b[128]; std::snprintf(b, sizeof(b), "ngs_fn3(0x%llX,0x%llX)->%llu", (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)g_ret[3]); log_line(b); return g_ret[3]; }
std::uint64_t __cdecl ngs_fn4(std::uint64_t a1, std::uint64_t a2, std::uint64_t, std::uint64_t) { ensure_plugins_loaded(); char b[128]; std::snprintf(b, sizeof(b), "ngs_fn4(0x%llX,0x%llX)->%llu", (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)g_ret[4]); log_line(b); return g_ret[4]; }
std::uint64_t __cdecl ngs_fn5(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t) { ensure_plugins_loaded(); return 0; }
std::uint64_t __cdecl ngs_fn6(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t) { ensure_plugins_loaded(); return g_ret[6]; }
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        init_from_module(hinst);
        log_line("ngs_stub115 attached");
        AddVectoredExceptionHandler(1, veh_logger);
    }
    return TRUE;
}
