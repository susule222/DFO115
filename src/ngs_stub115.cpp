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
std::atomic_bool g_dpi_applied{false};
std::mutex g_mutex;
std::uint64_t g_ret[7]{0, 0, 0, 0, 0, 0, 0};
bool g_plugins_enabled = false;
bool g_fast_channel_select = true;
bool g_high_dpi = true;
bool g_intro_skip_fix = true;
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
                std::snprintf(buf, sizeof(buf), "  RSI=0x%llX RDI=0x%llX RBX=0x%llX RBP=0x%llX RSP=0x%llX",
                              (unsigned long long)ctx->Rsi, (unsigned long long)ctx->Rdi, (unsigned long long)ctx->Rbx,
                              (unsigned long long)ctx->Rbp, (unsigned long long)ctx->Rsp);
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
        } else if (key == "fast_channel_select") {
            g_fast_channel_select = (val != "0");
        } else if (key == "high_dpi") {
            g_high_dpi = (val != "0");
        } else if (key == "intro_skip_fix") {
            g_intro_skip_fix = (val != "0");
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

void apply_high_dpi_awareness() {
    if (!g_high_dpi || g_dpi_applied.exchange(true)) return;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        g_dpi_applied.store(false);
        return;
    }
    using FnSetDpiCtx = BOOL(WINAPI*)(void*);
    auto set_ctx = reinterpret_cast<FnSetDpiCtx>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (set_ctx) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (DPI_AWARENESS_CONTEXT)-4
        if (set_ctx(reinterpret_cast<void*>(static_cast<std::intptr_t>(-4)))) {
            log_line("high_dpi: SetProcessDpiAwarenessContext(PerMonitorV2) succeeded");
            return;
        }
        const DWORD err = GetLastError();
        char msg[128]{};
        std::snprintf(msg, sizeof(msg), "high_dpi: PerMonitorV2 returned false (err=%lu, likely already dpi-aware)",
                      static_cast<unsigned long>(err));
        log_line(msg);
        return;
    }
    using FnSetDpiAware = BOOL(WINAPI*)();
    auto set_aware = reinterpret_cast<FnSetDpiAware>(GetProcAddress(user32, "SetProcessDPIAware"));
    if (set_aware && set_aware()) {
        log_line("high_dpi: SetProcessDPIAware() succeeded");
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
std::uintptr_t g_exe_base = 0;

using FnOnResize = void(__fastcall*)(void*);
using FnInitControl = bool(__fastcall*)(void*, void*, void*);
using FnScene5Update = void(__fastcall*)(void*);
using FnGetVoidPtr = void*(__fastcall*)();
using FnGetBoolFromPtr = bool(__fastcall*)(void*);
using FnGetVec2 = float*(__fastcall*)(float*);
using FnSetLocalPos = void(__fastcall*)(void*, const float*);
using FnSetPos = void(__fastcall*)(void*, float, float);
using FnSetScale = void(__fastcall*)(void*, const float*);
using FnSetBool = void(__fastcall*)(void*, bool);
using FnSetText = void(__fastcall*)(void*, const wchar_t*);
using FnFindChild = void*(__fastcall*)(void*, void*, std::uint32_t);
using FnGetContainer = void*(__fastcall*)(void*);

struct DfoSharedPtr {
    void* ptr = nullptr;
    void* ctrl = nullptr;
};

struct DfoSsoWString {
    wchar_t buf[8]{};
    std::uint64_t size = 0;
    std::uint64_t cap = 7;
};

FnInitControl g_orig_channel_init_control = nullptr;
FnOnResize g_orig_channel_on_resize = nullptr;
FnScene5Update g_orig_scene5_update = nullptr;

bool is_readable(const void* p, std::size_t len) {
    const auto addr = reinterpret_cast<std::uintptr_t>(p);
    if (addr < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(p, &mbi, sizeof(mbi)) &&
           mbi.State == MEM_COMMIT &&
           !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
           (addr + len <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize);
}

void release_dfo_sp(DfoSharedPtr& sp) {
    if (!sp.ctrl || !is_readable(sp.ctrl, 0x10)) {
        sp.ptr = nullptr;
        sp.ctrl = nullptr;
        return;
    }
    auto* strong = reinterpret_cast<volatile LONG*>(static_cast<unsigned char*>(sp.ctrl) + 8);
    if (InterlockedDecrement(strong) == 0) {
        auto** vt = *reinterpret_cast<void***>(sp.ctrl);
        if (vt && is_readable(vt, 0x10)) {
            reinterpret_cast<void(__fastcall*)(void*)>(vt[0])(sp.ctrl);
            auto* weak = reinterpret_cast<volatile LONG*>(static_cast<unsigned char*>(sp.ctrl) + 12);
            if (InterlockedDecrement(weak) == 0) {
                reinterpret_cast<void(__fastcall*)(void*)>(vt[1])(sp.ctrl);
            }
        }
    }
    sp.ptr = nullptr;
    sp.ctrl = nullptr;
}

void apply_channel_window_scale(void* self) {
    if (!g_exe_base || !is_readable(self, 0xD8)) return;
    auto* root = *reinterpret_cast<unsigned char**>(static_cast<unsigned char*>(self) + 0xD0);
    if (!root || !is_readable(root, 0x188)) return;
    auto** root_vtbl = *reinterpret_cast<void***>(root);
    if (!root_vtbl || !is_readable(root_vtbl, 0x88)) return;

    auto set_pos = reinterpret_cast<FnSetPos>(root_vtbl[0x70 / sizeof(void*)]);
    auto set_scale = reinterpret_cast<FnSetScale>(g_exe_base + 0x6FC6B60);
    auto get_logical = reinterpret_cast<FnGetVec2>(g_exe_base + 0x6FB4A40);
    auto get_scale = reinterpret_cast<FnGetVec2>(g_exe_base + 0x6FB47C0);

    float logical[2]{0.0f, 0.0f};
    float scale[2]{1.0f, 1.0f};
    get_logical(logical);
    get_scale(scale);

    const float center_x_logical = (logical[0] > 800.0f) ? (logical[0] - 800.0f) * 0.5f : 0.0f;
    const float pos_x = center_x_logical * scale[0];
    const float pos_y = 18.5f * scale[1];

    if (set_pos) set_pos(root, pos_x, pos_y);
    set_scale(root, scale);

    const std::int32_t align_mode = *reinterpret_cast<const std::int32_t*>(root + 0x184);
    const float root_w = *reinterpret_cast<const float*>(root + 0x98);
    const float root_h = *reinterpret_cast<const float*>(root + 0x9C);

    auto inspect_child = [&](std::uint32_t id, char* out, std::size_t out_sz, void** out_parent = nullptr) {
        if (!is_readable(self, sizeof(void*))) {
            std::snprintf(out, out_sz, "id=0x%X:unreadable_self", id);
            return;
        }
        auto** self_vtbl = *reinterpret_cast<void***>(self);
        if (!self_vtbl || !is_readable(self_vtbl, 0x2D0)) {
            std::snprintf(out, out_sz, "id=0x%X:no_vtbl", id);
            return;
        }
        auto* container = reinterpret_cast<FnGetContainer>(self_vtbl[0x2C8 / sizeof(void*)])(self);
        if (!container || !is_readable(container, sizeof(void*))) {
            std::snprintf(out, out_sz, "id=0x%X:no_container", id);
            return;
        }
        auto find_child = reinterpret_cast<FnFindChild>(g_exe_base + 0x6063440);
        DfoSharedPtr sp{};
        find_child(container, &sp, id);
        auto* c = static_cast<unsigned char*>(sp.ptr);
        if (c && is_readable(c, 0x158)) {
            const float px = *reinterpret_cast<const float*>(c + 0x90);
            const float py = *reinterpret_cast<const float*>(c + 0x94);
            void* parent = *reinterpret_cast<void* const*>(c + 0x110);
            if (out_parent) *out_parent = parent;
            const std::uint16_t f154 = *reinterpret_cast<const std::uint16_t*>(c + 0x154);
            std::snprintf(out, out_sz, "0x%X(%p pos=%.1f,%.1f parent=%p f154=0x%04X)",
                          id, c, px, py, parent, static_cast<unsigned>(f154));
        } else {
            std::snprintf(out, out_sz, "0x%X(null)", id);
        }
        release_dfo_sp(sp);
    };

    char c4b1[128]{}, c4b7[128]{}, cslot0[128]{}, p4b7_buf[96]{"p4b7(null)"};
    void* p4b7 = nullptr;
    inspect_child(0x4B1, c4b1, sizeof(c4b1));
    inspect_child(0x4B7, c4b7, sizeof(c4b7), &p4b7);
    inspect_child(0, cslot0, sizeof(cslot0));
    if (p4b7 && is_readable(p4b7, 0x158)) {
        const auto* pb = static_cast<const unsigned char*>(p4b7);
        std::snprintf(p4b7_buf, sizeof(p4b7_buf), "p4b7(%p pos=%.1f,%.1f parent=%p)",
                      p4b7,
                      *reinterpret_cast<const float*>(pb + 0x90),
                      *reinterpret_cast<const float*>(pb + 0x94),
                      *reinterpret_cast<void* const*>(pb + 0x110));
    }

    char msg[640]{};
    std::snprintf(msg, sizeof(msg),
                  "channel_window_scale: root=%p size=%.1fx%.1f align=%d logical=%.1fx%.1f scale=%.4fx%.4f pos=%.2f,%.2f | %s | %s | %s | %s",
                  root, root_w, root_h, align_mode, logical[0], logical[1], scale[0], scale[1], pos_x, pos_y, c4b1, c4b7, p4b7_buf, cslot0);
    log_line(msg);
}

void fix_channel_page_label(void* self) {
    if (!g_exe_base || !is_readable(self, sizeof(void*))) return;
    auto** self_vtbl = *reinterpret_cast<void***>(self);
    if (!self_vtbl || !is_readable(self_vtbl, 0x2D0)) return;
    auto* container = reinterpret_cast<FnGetContainer>(self_vtbl[0x2C8 / sizeof(void*)])(self);
    if (!container || !is_readable(container, sizeof(void*))) return;

    auto find_child = reinterpret_cast<FnFindChild>(g_exe_base + 0x6063440);
    DfoSharedPtr page_sp{};
    find_child(container, &page_sp, 0x4C4);
    auto* page = static_cast<unsigned char*>(page_sp.ptr);
    if (page && is_readable(page, 0x490)) {
        const auto max_page = *reinterpret_cast<std::int32_t*>(page + 0x358);
        const auto cur_page = *reinterpret_cast<std::int32_t*>(page + 0x35C);
        char msg[224]{};
        if (max_page <= 3 && cur_page == 3) {
            auto* label = *reinterpret_cast<void**>(page + 0x488);
            std::uint64_t lvt_2b0_rva = 0;
            if (label && is_readable(label, sizeof(void*))) {
                auto** lvt = *reinterpret_cast<void***>(label);
                if (lvt && is_readable(lvt, 0x2B8)) {
                    lvt_2b0_rva = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(lvt[0x2B0 / sizeof(void*)]) - g_exe_base);
                    reinterpret_cast<FnSetBool>(lvt[0x10 / sizeof(void*)])(label, true);
                    reinterpret_cast<FnSetText>(lvt[0x2B0 / sizeof(void*)])(label, L"1 / 1");
                }
            }
            auto disable_btn = [](void* btn) {
                if (!btn || !is_readable(btn, sizeof(void*))) return;
                auto** bvt = *reinterpret_cast<void***>(btn);
                if (bvt && is_readable(bvt, 0x20)) {
                    reinterpret_cast<FnSetBool>(bvt[0x18 / sizeof(void*)])(btn, false);
                }
            };
            disable_btn(*reinterpret_cast<void**>(page + 0x3C8)); // prev button
            disable_btn(*reinterpret_cast<void**>(page + 0x3D8)); // next button
            std::snprintf(msg, sizeof(msg),
                          "channel_page_fix: page=%p cur=%d max=%d label=%p vtbl_2B0_rva=0x%llX -> 1 / 1",
                          page, cur_page, max_page, label, static_cast<unsigned long long>(lvt_2b0_rva));
            log_line(msg);
            if (label && is_readable(label, 0x430)) {
                const auto* lb = static_cast<const unsigned char*>(label);
                char dmsg[320]{};
                std::snprintf(dmsg, sizeof(dmsg),
                              "channel_label_diag: vis=%u pos=%.1f,%.1f draw_pos=%.1f,%.1f f154=0x%04X font=%p text_len=%llu color=0x%08X clip=(%d,%d,%d,%d) mode388=%d flag360=%u",
                              static_cast<unsigned>(*(lb + 0x8C)),
                              *reinterpret_cast<const float*>(lb + 0x90),
                              *reinterpret_cast<const float*>(lb + 0x94),
                              *reinterpret_cast<const float*>(lb + 0xA8),
                              *reinterpret_cast<const float*>(lb + 0xAC),
                              static_cast<unsigned>(*reinterpret_cast<const std::uint16_t*>(lb + 0x154)),
                              *reinterpret_cast<void* const*>(lb + 0x368),
                              static_cast<unsigned long long>(*reinterpret_cast<const std::uint64_t*>(lb + 0x3E0)),
                              *reinterpret_cast<const std::uint32_t*>(lb + 0x3F0),
                              *reinterpret_cast<const std::int32_t*>(lb + 0x410),
                              *reinterpret_cast<const std::int32_t*>(lb + 0x414),
                              *reinterpret_cast<const std::int32_t*>(lb + 0x418),
                              *reinterpret_cast<const std::int32_t*>(lb + 0x41C),
                              *reinterpret_cast<const std::int32_t*>(page + 0x388),
                              static_cast<unsigned>(*(page + 0x360)));
                log_line(dmsg);
            }
        } else {
            std::snprintf(msg, sizeof(msg), "channel_page_fix: page=%p cur=%d max=%d (unchanged)", page, cur_page, max_page);
            log_line(msg);
        }
    }
    release_dfo_sp(page_sp);
}

void __fastcall hook_channel_on_resize(void* self) {
    if (g_orig_channel_on_resize) {
        g_orig_channel_on_resize(self);
    }
    apply_channel_window_scale(self);
}

void shift_channel_slots_down(void* self, float delta_y) {
    if (!g_exe_base || !is_readable(self, sizeof(void*))) return;
    auto** self_vtbl = *reinterpret_cast<void***>(self);
    if (!self_vtbl || !is_readable(self_vtbl, 0x2D0)) return;
    auto* container = reinterpret_cast<FnGetContainer>(self_vtbl[0x2C8 / sizeof(void*)])(self);
    if (!container || !is_readable(container, sizeof(void*))) return;

    auto find_child = reinterpret_cast<FnFindChild>(g_exe_base + 0x6063440);
    auto set_local_pos = reinterpret_cast<FnSetLocalPos>(g_exe_base + 0x6FC6AA0);

    std::uint32_t shifted_count = 0;
    float slot0_old_y = 0.0f;
    float slot0_new_y = 0.0f;
    for (std::uint32_t id = 0; id < 64; ++id) {
        DfoSharedPtr sp{};
        find_child(container, &sp, id);
        if (!sp.ptr) {
            release_dfo_sp(sp);
            break;
        }
        if (is_readable(sp.ptr, 0x158)) {
            auto* cb = static_cast<unsigned char*>(sp.ptr);
            float pos[2]{
                *reinterpret_cast<const float*>(cb + 0x90),
                *reinterpret_cast<const float*>(cb + 0x94)
            };
            if (shifted_count == 0) slot0_old_y = pos[1];
            pos[1] += delta_y;
            if (shifted_count == 0) slot0_new_y = pos[1];
            set_local_pos(sp.ptr, pos);
            ++shifted_count;
        }
        release_dfo_sp(sp);
    }

    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "channel_slots_shift: count=%u delta_y=%.1f slot0_y=%.1f->%.1f",
                  shifted_count, delta_y, slot0_old_y, slot0_new_y);
    log_line(msg);
}

void fix_channel_start_button(void* self) {
    if (!g_exe_base || !is_readable(self, sizeof(void*))) return;
    auto** self_vtbl = *reinterpret_cast<void***>(self);
    if (!self_vtbl || !is_readable(self_vtbl, 0x2D0)) return;
    auto* container = reinterpret_cast<FnGetContainer>(self_vtbl[0x2C8 / sizeof(void*)])(self);
    if (!container || !is_readable(container, sizeof(void*))) return;

    auto find_child = reinterpret_cast<FnFindChild>(g_exe_base + 0x6063440);
    DfoSharedPtr btn_sp{}, ref_sp{};
    find_child(container, &btn_sp, 0x7D3);
    find_child(container, &ref_sp, 0x7D0);

    auto* btn = static_cast<unsigned char*>(btn_sp.ptr);
    auto* ref = static_cast<unsigned char*>(ref_sp.ptr);
    if (btn && is_readable(btn, 0x6E0)) {
        auto** bvt = *reinterpret_cast<void***>(btn);
        std::uint64_t v2a0_rva = 0;
        if (bvt && is_readable(bvt, 0x2A8)) {
            v2a0_rva = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(bvt[0x2A0 / sizeof(void*)]) - g_exe_base);
        }
        const auto text_len = *reinterpret_cast<const std::uint64_t*>(btn + 0x418);
        const auto c0 = *reinterpret_cast<const std::uint32_t*>(btn + 0x428);
        const auto c1 = *reinterpret_cast<const std::uint32_t*>(btn + 0x42C);
        const auto c2 = *reinterpret_cast<const std::uint32_t*>(btn + 0x430);
        const auto c3 = *reinterpret_cast<const std::uint32_t*>(btn + 0x434);
        const auto align = *reinterpret_cast<const std::int32_t*>(btn + 0x43C);
        const auto off_x = *reinterpret_cast<const float*>(btn + 0x440);
        const auto off_y = *reinterpret_cast<const float*>(btn + 0x444);
        const auto font_q0 = *reinterpret_cast<const std::uint64_t*>(btn + 0x660);

        const bool ref_ok = (ref && is_readable(ref, 0x6E0));
        char msg[512]{};
        std::snprintf(msg, sizeof(msg),
                      "channel_start_btn: ptr=%p v2a0_rva=0x%llX text_len=%llu colors=(0x%08X,0x%08X,0x%08X,0x%08X) align=%d off=(%.1f,%.1f) font_q0=0x%llX | ref7d0=%p ref_colors=(0x%08X,0x%08X) ref_align=%d ref_off=(%.1f,%.1f) ref_font_q0=0x%llX",
                      btn, static_cast<unsigned long long>(v2a0_rva),
                      static_cast<unsigned long long>(text_len),
                      c0, c1, c2, c3, align, off_x, off_y,
                      static_cast<unsigned long long>(font_q0),
                      ref,
                      ref_ok ? *reinterpret_cast<const std::uint32_t*>(ref + 0x428) : 0u,
                      ref_ok ? *reinterpret_cast<const std::uint32_t*>(ref + 0x42C) : 0u,
                      ref_ok ? *reinterpret_cast<const std::int32_t*>(ref + 0x43C) : 0,
                      ref_ok ? *reinterpret_cast<const float*>(ref + 0x440) : 0.0f,
                      ref_ok ? *reinterpret_cast<const float*>(ref + 0x444) : 0.0f,
                      static_cast<unsigned long long>(ref_ok ? *reinterpret_cast<const std::uint64_t*>(ref + 0x660) : 0ULL));
        log_line(msg);

        if (v2a0_rva == 0x6FDABF0 && text_len == 0) {
            if (*reinterpret_cast<const std::uint64_t*>(btn + 0x670) == 0 && font_q0 == 0 && ref_ok) {
                std::memcpy(btn + 0x660, ref + 0x660, 0x70);
            }
            if (c0 == 0) {
                *reinterpret_cast<std::uint32_t*>(btn + 0x428) = 0xFFFFF2CC;
                *reinterpret_cast<std::uint32_t*>(btn + 0x42C) = 0xFFFFFFFF;
                *reinterpret_cast<std::uint32_t*>(btn + 0x430) = 0xFFE8D090;
                *reinterpret_cast<std::uint32_t*>(btn + 0x434) = 0xFF8C8C8C;
                if (ref_ok) {
                    *reinterpret_cast<std::int32_t*>(btn + 0x43C) = *reinterpret_cast<const std::int32_t*>(ref + 0x43C);
                } else {
                    *reinterpret_cast<std::int32_t*>(btn + 0x43C) = 0;
                }
            }
            DfoSsoWString ws{};
            std::memcpy(ws.buf, L"开始游戏", 5 * sizeof(wchar_t));
            ws.size = 4;
            ws.cap = 7;
            reinterpret_cast<void(__fastcall*)(void*, void*)>(bvt[0x2A0 / sizeof(void*)])(btn, &ws);
            log_line("channel_start_btn: set text -> 开始游戏");
        }
    } else {
        char msg[128]{};
        std::snprintf(msg, sizeof(msg), "channel_start_btn: btn=%p unreadable or null", btn);
        log_line(msg);
    }

    release_dfo_sp(ref_sp);
    release_dfo_sp(btn_sp);
}

bool __fastcall hook_channel_init_control(void* self, void* a2, void* a3) {
    const bool ok = g_orig_channel_init_control ? g_orig_channel_init_control(self, a2, a3) : false;
    if (ok) {
        shift_channel_slots_down(self, 26.0f);
        apply_channel_window_scale(self);
        fix_channel_page_label(self);
        fix_channel_start_button(self);
    }
    return ok;
}

void __fastcall hook_scene5_update(void* self) {
    if (g_exe_base && is_readable(self, 0x94)) {
        auto get_net = reinterpret_cast<FnGetVoidPtr>(g_exe_base + 0x6E6FC00);
        auto is_connected_fn = reinterpret_cast<FnGetBoolFromPtr>(g_exe_base + 0x46A7B30);
        auto is_logging_out_fn = reinterpret_cast<FnGetBoolFromPtr>(g_exe_base + 0x6E72220);
        auto is_moving_fn = reinterpret_cast<FnGetBoolFromPtr>(g_exe_base + 0x52EB500);

        void* net = get_net();
        const bool connected = net ? is_connected_fn(net) : false;
        const bool logging_out = net ? is_logging_out_fn(net) : false;
        const bool is_moving = is_moving_fn(nullptr);

        const auto* auto_state_ptr = reinterpret_cast<const std::int32_t*>(g_exe_base + 0xE8E75F0);
        const auto* saved_slot_ptr = reinterpret_cast<const std::int32_t*>(g_exe_base + 0xDE9674C);
        const std::int32_t auto_state = is_readable(auto_state_ptr, sizeof(std::int32_t)) ? *auto_state_ptr : 0;
        const std::int32_t saved_slot = is_readable(saved_slot_ptr, sizeof(std::int32_t)) ? *saved_slot_ptr : -1;

        if (!connected && !logging_out && !is_moving && (auto_state == 0 || saved_slot < 0)) {
            *reinterpret_cast<std::int32_t*>(static_cast<unsigned char*>(self) + 0x90) = 6;
        }
    }
    if (g_orig_scene5_update) {
        g_orig_scene5_update(self);
    }
}

bool patch_vtable_slot(std::uintptr_t exe, std::uintptr_t slot_rva, std::uintptr_t expected_rva,
                       void* replacement, void** out_orig, const char* label) {
    auto** slot = reinterpret_cast<void**>(exe + slot_rva);
    if (!is_readable(slot, sizeof(void*))) {
        log_line("vtable_patch: unreadable slot");
        return false;
    }
    const auto cur = reinterpret_cast<std::uintptr_t>(*slot);
    if (cur != exe + expected_rva) {
        char msg[192]{};
        std::snprintf(msg, sizeof(msg), "vtable_patch(%s): signature mismatch cur=0x%llX expected=0x%llX",
                      label, static_cast<unsigned long long>(cur),
                      static_cast<unsigned long long>(exe + expected_rva));
        log_line(msg);
        return false;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) return false;
    if (out_orig) *out_orig = *slot;
    *slot = replacement;
    DWORD dummy = 0;
    VirtualProtect(slot, sizeof(void*), old_prot, &dummy);
    char msg[192]{};
    std::snprintf(msg, sizeof(msg), "vtable_patch(%s): applied at RVA 0x%llX",
                  label, static_cast<unsigned long long>(slot_rva));
    log_line(msg);
    return true;
}

std::uint32_t __fastcall poll_intro_skip_keys() {
    static std::atomic_bool logged_iat{false};
    if (!logged_iat.exchange(true) && g_exe_base) {
        const auto iat_slot = g_exe_base + 0x92D2D70;
        std::uintptr_t iat_target = 0;
        if (is_readable(reinterpret_cast<const void*>(iat_slot), sizeof(iat_target))) {
            iat_target = *reinterpret_cast<const std::uintptr_t*>(iat_slot);
        }
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        const auto p_async = user32 ? reinterpret_cast<std::uintptr_t>(GetProcAddress(user32, "GetAsyncKeyState")) : 0;
        const auto p_key = user32 ? reinterpret_cast<std::uintptr_t>(GetProcAddress(user32, "GetKeyState")) : 0;
        const char* match = (iat_target && iat_target == p_async) ? "GetAsyncKeyState"
                          : (iat_target && iat_target == p_key) ? "GetKeyState"
                          : "other";
        char msg[224]{};
        std::snprintf(msg, sizeof(msg),
                      "intro_skip: IAT[0x92D2D70]=0x%llX (%s) async=0x%llX key=0x%llX",
                      static_cast<unsigned long long>(iat_target), match,
                      static_cast<unsigned long long>(p_async),
                      static_cast<unsigned long long>(p_key));
        log_line(msg);
    }

    static std::atomic_uint64_t last_peek_ms{0};
    const std::uint64_t now = GetTickCount64();
    const std::uint64_t prev = last_peek_ms.load(std::memory_order_relaxed);
    if (now - prev >= 16) {
        last_peek_ms.store(now, std::memory_order_relaxed);
        MSG msg{};
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
    }

    const bool esc_down = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    const bool shift_down = ((GetAsyncKeyState(VK_SHIFT) |
                              GetAsyncKeyState(VK_LSHIFT) |
                              GetAsyncKeyState(VK_RSHIFT)) & 0x8000) != 0;

    static std::atomic_uint32_t prev_mask{0xFFFFFFFFu};
    const std::uint32_t mask = (esc_down ? 1u : 0u) | (shift_down ? 2u : 0u);
    if (prev_mask.exchange(mask, std::memory_order_relaxed) != mask) {
        char msg[96]{};
        std::snprintf(msg, sizeof(msg), "intro_skip: esc=%u shift=%u",
                      esc_down ? 1u : 0u, shift_down ? 1u : 0u);
        log_line(msg);
    }

    return (esc_down ? 1u : 0u) | (shift_down ? 0x100u : 0u);
}

void apply_115us_ngs_start_patch() {
    if (g_ngs_patched.exchange(true)) return;
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return;
    g_exe_base = reinterpret_cast<std::uintptr_t>(exe);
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

    auto patch_verified = [&](std::uintptr_t rva, const unsigned char* expected, std::size_t exp_len,
                              std::size_t patch_off, const unsigned char* repl, std::size_t repl_len, const char* label) {
        auto* p = reinterpret_cast<unsigned char*>(exe) + rva;
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(p, &m, sizeof(m)) || m.State != MEM_COMMIT) return;
        if (std::memcmp(p, expected, exp_len) != 0) {
            char msg[160]{};
            std::snprintf(msg, sizeof(msg), "channel_select_patch(%s): signature mismatch at RVA 0x%llX", label, (unsigned long long)rva);
            log_line(msg);
            return;
        }
        DWORD oldp = 0;
        if (VirtualProtect(p + patch_off, repl_len, PAGE_EXECUTE_READWRITE, &oldp)) {
            std::memcpy(p + patch_off, repl, repl_len);
            DWORD d = 0;
            VirtualProtect(p + patch_off, repl_len, oldp, &d);
            FlushInstructionCache(GetCurrentProcess(), p + patch_off, repl_len);
            char msg[160]{};
            std::snprintf(msg, sizeof(msg), "channel_select_patch(%s): applied at RVA 0x%llX", label, (unsigned long long)(rva + patch_off));
            log_line(msg);
        }
    };

    // 0) Keep global g_CodePage (437) intact so WideCharToMultiByte callers with non-null
    //    lpUsedDefaultChar keep working (fixes font init). Patch only the 5 MultiByteToWideChar
    //    helpers (dwFlags=0) to decode UTF-8 (65001 = 0xFDE9) cleanly.
    static constexpr unsigned char kMbtwcUtf8[6] = { 0xB9, 0xE9, 0xFD, 0x00, 0x00, 0x90 }; // mov ecx, 65001; nop
    static constexpr unsigned char kMbtwcExp1[6] = { 0x8B, 0x0D, 0x7F, 0x38, 0x45, 0x08 };
    static constexpr unsigned char kMbtwcExp2[6] = { 0x8B, 0x0D, 0xD8, 0x37, 0x45, 0x08 };
    static constexpr unsigned char kMbtwcExp3[6] = { 0x8B, 0x0D, 0xE2, 0x36, 0x45, 0x08 };
    static constexpr unsigned char kMbtwcExp4[6] = { 0x8B, 0x0D, 0xE8, 0x35, 0x45, 0x08 };
    static constexpr unsigned char kMbtwcExp5[6] = { 0x8B, 0x0D, 0xF2, 0x34, 0x45, 0x08 };
    patch_verified(0x6F8AA4B, kMbtwcExp1, sizeof(kMbtwcExp1), 0, kMbtwcUtf8, sizeof(kMbtwcUtf8), "mbtwc_utf8_1");
    patch_verified(0x6F8AAF2, kMbtwcExp2, sizeof(kMbtwcExp2), 0, kMbtwcUtf8, sizeof(kMbtwcUtf8), "mbtwc_utf8_2");
    patch_verified(0x6F8ABE8, kMbtwcExp3, sizeof(kMbtwcExp3), 0, kMbtwcUtf8, sizeof(kMbtwcUtf8), "mbtwc_utf8_3");
    patch_verified(0x6F8ACE2, kMbtwcExp4, sizeof(kMbtwcExp4), 0, kMbtwcUtf8, sizeof(kMbtwcUtf8), "mbtwc_utf8_4");
    patch_verified(0x6F8ADD8, kMbtwcExp5, sizeof(kMbtwcExp5), 0, kMbtwcUtf8, sizeof(kMbtwcUtf8), "mbtwc_utf8_5");

    // Fix Season 11 opening intro hotkey polling (RVA 0x5A80897..0x5A80912, 124 bytes):
    //   Original code checks only VK_LSHIFT (0xA0), compares ax with exact 0x8000/0x8001,
    //   and spins 20s with no PeekMessage. Redirect to poll_intro_skip_keys() returning
    //   sil = esc ? 1 : 0 and bl = (LSHIFT|RSHIFT|SHIFT) ? 1 : 0.
    if (g_intro_skip_fix) {
        static constexpr unsigned char kIntroKeyExp[124] = {
            0x32, 0xDB, 0xB9, 0x1B, 0x00, 0x00, 0x00, 0xFF, 0x15, 0xCC, 0x24, 0x85, 0x03, 0x66, 0x85, 0xC0,
            0x75, 0x05, 0x40, 0x32, 0xF6, 0xEB, 0x28, 0x66, 0x3B, 0xC6, 0x75, 0x05, 0x40, 0xB6, 0x01, 0xEB,
            0x1E, 0xB9, 0x01, 0x80, 0xFF, 0xFF, 0x66, 0x3B, 0xC1, 0x75, 0x05, 0x40, 0xB6, 0x02, 0xEB, 0x0F,
            0x0F, 0xB6, 0xF3, 0x66, 0x83, 0xF8, 0x01, 0xB8, 0x03, 0x00, 0x00, 0x00, 0x0F, 0x44, 0xF0, 0xB9,
            0xA0, 0x00, 0x00, 0x00, 0xFF, 0x15, 0x8F, 0x24, 0x85, 0x03, 0x66, 0x85, 0xC0, 0x74, 0x2D, 0xB9,
            0x00, 0x80, 0xFF, 0xFF, 0x66, 0x3B, 0xC1, 0x75, 0x04, 0xB3, 0x01, 0xEB, 0x1F, 0xB9, 0x01, 0x80,
            0xFF, 0xFF, 0x66, 0x3B, 0xC1, 0x75, 0x04, 0xB3, 0x02, 0xEB, 0x11, 0x32, 0xC9, 0x0F, 0xB6, 0xD9,
            0x66, 0x83, 0xF8, 0x01, 0xB8, 0x03, 0x00, 0x00, 0x00, 0x0F, 0x44, 0xD8
        };
        unsigned char intro_rep[sizeof(kIntroKeyExp)];
        std::memset(intro_rep, 0x90, sizeof(intro_rep));
        intro_rep[0] = 0x48; intro_rep[1] = 0xB8; // mov rax, imm64
        const std::uintptr_t fn_addr = reinterpret_cast<std::uintptr_t>(&poll_intro_skip_keys);
        std::memcpy(intro_rep + 2, &fn_addr, sizeof(fn_addr));
        intro_rep[10] = 0xFF; intro_rep[11] = 0xD0; // call rax
        intro_rep[12] = 0x0F; intro_rep[13] = 0xB6; intro_rep[14] = 0xF0; // movzx esi, al
        intro_rep[15] = 0xC1; intro_rep[16] = 0xE8; intro_rep[17] = 0x08; // shr eax, 8
        intro_rep[18] = 0x0F; intro_rep[19] = 0xB6; intro_rep[20] = 0xD8; // movzx ebx, al
        patch_verified(0x5A80897, kIntroKeyExp, sizeof(kIntroKeyExp), 0, intro_rep, sizeof(intro_rep), "intro_skip_keys");
    }

    if (!g_fast_channel_select) return;
    // 1) CNSelectChannelModule::Update (vtable RVA 0xAA19090 -> 0x55F5AE0):
    //    Keep DFO.exe's native retry threshold (6) intact so channel-move reconnects
    //    never spuriously fire CMD 3 + Disconnect on the newly opened channel socket.
    //    Only fast-forward [self+0x90] = 6 when disconnected and no auto-login move is active.
    patch_vtable_slot(g_exe_base, 0xAA19090, 0x55F5AE0,
                      reinterpret_cast<void*>(&hook_scene5_update),
                      reinterpret_cast<void**>(&g_orig_scene5_update), "scene5_Update");

    // 2) CNSelectChannelModule::AutoSelectChannel (RVA 0x55F5190): call MinimumUserSelectChannel -> xor eax, eax; nop*3
    //    Prevents AutoSelectChannel from auto-connecting to a random 127.0.0.2 channel before opening 0x145.
    //    (Leaves MinimumUserSelectChannel 0x1455F52F0 intact for manual Quick-Join button inside 0x145.)
    static constexpr unsigned char kMinCallExp[5] = { 0xE8, 0x5B, 0x01, 0x00, 0x00 };
    static constexpr unsigned char kMinCallRep[5] = { 0x31, 0xC0, 0x90, 0x90, 0x90 };
    patch_verified(0x55F5190, kMinCallExp, sizeof(kMinCallExp), 0, kMinCallRep, sizeof(kMinCallRep), "auto_skip_min_user");

    // 3) SelectServerWindow::OnServerSelected (RVA 0x6AB8E2C..0x6AB8E4C, 33 bytes):
    //    Keep AutoSelectChannel (0x55F51C2/0x55F52C0) unpatched at 0x50E so game entry opens
    //    SelectServerWindow (0x50E) first; once the player confirms a server in 0x50E, open
    //    SelectChannelWindow2017 (0x145) directly before 0x6AB8E9B closes 0x50E.
    static constexpr unsigned char kSrvToChExp[33] = {
        0xE8, 0xBF, 0x68, 0x69, 0xF9,                               // call 0x14014f6f0
        0x84, 0xC0,                                                 // test al, al
        0x0F, 0x84, 0xA7, 0x00, 0x00, 0x00,                         // je   0x146ab8ee0
        0x48, 0x8B, 0x0D, 0x90, 0x6F, 0xE1, 0x07,                   // mov  rcx, [rip+0x7e16f90]
        0xE8, 0xFB, 0x05, 0x8A, 0xFB,                               // call 0x142359440
        0x48, 0x8B, 0xC8,                                           // mov  rcx, rax
        0xE8, 0x43, 0xDA, 0xB3, 0xFE                                // call 0x1455f6890
    };
    static constexpr unsigned char kSrvToChRep[33] = {
        0x45, 0x33, 0xC9,                                           // xor  r9d, r9d
        0x45, 0x33, 0xC0,                                           // xor  r8d, r8d
        0xBA, 0x45, 0x01, 0x00, 0x00,                               // mov  edx, 0x145
        0x48, 0x8B, 0x0D, 0xF2, 0xEB, 0xE2, 0x07,                   // mov  rcx, [rip+0x7e2ebf2] (g_WindowManager @ 0xE8E7A30)
        0xE8, 0x0D, 0xC3, 0xCC, 0xFF,                               // call 0x146785150 (WindowManager::OpenWindow)
        0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90  // nop * 10
    };
    patch_verified(0x6AB8E2C, kSrvToChExp, sizeof(kSrvToChExp), 0, kSrvToChRep, sizeof(kSrvToChRep), "server_select_open_0x145");

    // 4) SelectChannelWindow2017::RefreshPageControl (RVA 0x52C0025):
    //    In 115US, PageControl (0x4C4) counts two empty decoration children as PAGE[0] & PAGE[1], placing
    //    all normal channel slots (0..14) on PAGE[2] (1-based cur_page=3) while leaving cur_page=1 (blank).
    //    Since 0x142091E80 (IsVisible) preserves rcx=PageControl, replace the 14 bytes at 0x52C0025..0x52C0032:
    //      lea edx, [rsi - 1]; mov [rcx + 0x35c], edx; call 0x146C21850 (SetMaxPage -> UpdatePages)
    //    so PAGE[2] (containing all 8 channels) is selected and visible immediately on open/refresh.
    static constexpr unsigned char kPageExp[14] = {
        0x8D, 0x56, 0x01, 0x48, 0x8B, 0x4C, 0x24, 0x40, 0xE8, 0x1E, 0x18, 0x96, 0x01, 0x90
    };
    static constexpr unsigned char kPageRep[14] = {
        0x8D, 0x56, 0xFF, 0x89, 0x91, 0x5C, 0x03, 0x00, 0x00, 0xE8, 0x1D, 0x18, 0x96, 0x01
    };
    patch_verified(0x52C0025, kPageExp, sizeof(kPageExp), 0, kPageRep, sizeof(kPageRep), "channel_page_show_slots");

    // 5) SelectChannelWindow2017::InitControl (RVA 0x52BEBFD..0x52BEC0C):
    //    Replace call 0x146FC66B0 (SetAbsolutePos, sets [slot+0x154]=0x0101 bypassing parent scale)
    //    with call 0x146FC7070 (SetLocalPos, clears [slot+0x154]=0x0000 so cards scale with panel).
    static constexpr unsigned char kSlotAbsExp[16] = {
        0xE8, 0x1E, 0x4C, 0xD0, 0x01, 0x48, 0x8B, 0xD0, 0x48, 0x8B, 0xCB, 0xE8, 0xA3, 0x7A, 0xD0, 0x01
    };
    static constexpr unsigned char kSlotRelRep[5] = {
        0xE8, 0x63, 0x84, 0xD0, 0x01
    };
    patch_verified(0x52BEBFD, kSlotAbsExp, sizeof(kSlotAbsExp), 11, kSlotRelRep, sizeof(kSlotRelRep), "channel_slots_parent_relative");

    // 6) SelectChannelWindow2017 (0x145) vtable hooks (RVA 0xA94AD40):
    //    Center & scale the 800x600 UI inside 16:9 viewport on InitControl and OnResize,
    //    and fix single-page "3 / 3" -> "1 / 1". (vtbl[+0x18] is per-frame Update, do not hook.)
    patch_vtable_slot(g_exe_base, 0xA94AD80, 0x689F5A0,
                      reinterpret_cast<void*>(&hook_channel_on_resize),
                      reinterpret_cast<void**>(&g_orig_channel_on_resize), "0x145_OnResize");
    patch_vtable_slot(g_exe_base, 0xA94AD68, 0x52BE410,
                      reinterpret_cast<void*>(&hook_channel_init_control),
                      reinterpret_cast<void**>(&g_orig_channel_init_control), "0x145_InitControl");
}
} // namespace

extern "C" {
std::uint64_t __cdecl ngs_fn1(std::uint64_t a1, std::uint64_t a2, std::uint64_t a3, std::uint64_t a4, std::uint64_t a5) {
    apply_high_dpi_awareness();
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
        apply_high_dpi_awareness();
        log_line("ngs_stub115 attached");
        AddVectoredExceptionHandler(1, veh_logger);
    }
    return TRUE;
}
