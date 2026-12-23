// DFO 115US D3D11 Pixel-Art Precision Plugin (dfo115_pixel_precision.dll)
// - Loaded automatically by NGClient64.aes from plugins/ when plugins_enabled=1
// - Zero hardcoded DFO.exe RVAs; uses safe COM vtable hooks on IDXGISwapChain & ID3D11Device
// - Three real-time D3D11 precision enhancements:
//   1) Edge-aware 2D pixel-contour tightening (tightens blurred sprite outlines & UI lines)
//   2) Non-ringing AMD FidelityFX CAS contrast-adaptive sharpening (zero halo overshoot)
//   3) 16x Anisotropic sampler precision upgrade with MipLODBias=-0.5 (POINT samplers untouched)
// - Live hotkeys: F9=ON/OFF, F10=Cycle mode, Ctrl+F11/Ctrl+F12=Sharpness -/+ (saves to INI)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <share.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

namespace {

enum class Mode : int {
    PixelPrecision = 0, // Directional contour tightening + FidelityFX CAS
    CasUltra       = 1, // Pure FidelityFX CAS with boosted strength
    XbrCrisp       = 2, // Diagonal anti-staircase + conservative CAS tightening
};

const char* mode_name(Mode m) {
    switch (m) {
        case Mode::CasUltra: return "cas_ultra";
        case Mode::XbrCrisp: return "xbr_crisp";
        default:             return "pixel_precision";
    }
}

Mode parse_mode(const std::string& s) {
    std::string lower;
    lower.reserve(s.size());
    for (unsigned char ch : s) {
        lower.push_back(static_cast<char>((ch >= 'A' && ch <= 'Z') ? (ch - 'A' + 'a') : ch));
    }
    if (lower == "cas_ultra" || lower == "cas" || lower == "1") return Mode::CasUltra;
    if (lower == "xbr_crisp" || lower == "xbr" || lower == "2") return Mode::XbrCrisp;
    return Mode::PixelPrecision;
}

// Runtime settings
std::atomic_bool g_enabled{true};
std::atomic_int  g_mode{static_cast<int>(Mode::PixelPrecision)};
std::atomic<float> g_sharpness{0.68f};
std::atomic<float> g_edge_tighten{0.45f};
std::atomic_bool g_sampler_aniso{true};
std::atomic_bool g_hotkeys{true};

// Paths & logging
std::filesystem::path g_base_dir;
std::filesystem::path g_ini_path;
std::mutex g_log_mutex;
FILE* g_log = nullptr;
std::atomic_bool g_paths_ready{false};
std::atomic_bool g_hook_init_done{false};
std::atomic_bool g_hook_thread_started{false};
std::mutex g_init_mutex;

void log_line(const char* msg) {
    const std::scoped_lock lock(g_log_mutex);
    if (!g_log && !g_base_dir.empty()) {
        const auto log_path = g_base_dir / L"pixel_precision.log";
        g_log = _wfsopen(log_path.c_str(), L"a", _SH_DENYNO);
    }
    if (g_log) {
        std::fprintf(g_log, "[%llu] %s\n",
                     static_cast<unsigned long long>(GetTickCount64()), msg);
        std::fflush(g_log);
    }
}

void log_fmt(const char* fmt, ...) {
    char buf[512]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    log_line(buf);
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    const auto start = s.find_first_not_of(" \t");
    return (start == std::string::npos) ? std::string{} : s.substr(start);
}

float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

void load_ini() {
    if (g_ini_path.empty()) return;
    std::ifstream f(g_ini_path);
    if (!f) {
        log_line("config: pixel_precision.ini not found, using crisp defaults");
        return;
    }
    std::string line;
    while (std::getline(f, line)) {
        line = trim(std::move(line));
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const auto k = trim(line.substr(0, eq));
        const auto v = trim(line.substr(eq + 1));
        if (k == "enabled") {
            g_enabled.store(v != "0");
        } else if (k == "mode") {
            g_mode.store(static_cast<int>(parse_mode(v)));
        } else if (k == "sharpness") {
            try { g_sharpness.store(clamp01(std::stof(v))); } catch (...) {}
        } else if (k == "edge_tighten") {
            try { g_edge_tighten.store(clamp01(std::stof(v))); } catch (...) {}
        } else if (k == "sampler_aniso") {
            g_sampler_aniso.store(v != "0");
        } else if (k == "hotkeys") {
            g_hotkeys.store(v != "0");
        }
    }
    log_fmt("config: enabled=%d mode=%s sharpness=%.2f edge_tighten=%.2f sampler_aniso=%d hotkeys=%d",
            g_enabled.load() ? 1 : 0,
            mode_name(static_cast<Mode>(g_mode.load())),
            g_sharpness.load(),
            g_edge_tighten.load(),
            g_sampler_aniso.load() ? 1 : 0,
            g_hotkeys.load() ? 1 : 0);
}

void save_ini() {
    if (g_ini_path.empty()) return;
    std::ofstream f(g_ini_path, std::ios::trunc);
    if (!f) return;
    f << "; DFO 115US D3D11 Pixel-Art Precision Plugin\n";
    f << "; Hotkeys: F9=ON/OFF, F10=Switch Mode, Ctrl+F11/F12=Sharpness -/+\n";
    f << "enabled=" << (g_enabled.load() ? 1 : 0) << "\n";
    f << "mode=" << mode_name(static_cast<Mode>(g_mode.load())) << "\n";
    char num[32]{};
    std::snprintf(num, sizeof(num), "%.2f", g_sharpness.load());
    f << "sharpness=" << num << "\n";
    std::snprintf(num, sizeof(num), "%.2f", g_edge_tighten.load());
    f << "edge_tighten=" << num << "\n";
    f << "sampler_aniso=" << (g_sampler_aniso.load() ? 1 : 0) << "\n";
    f << "hotkeys=" << (g_hotkeys.load() ? 1 : 0) << "\n";
}

void init_paths(HMODULE self) {
    if (g_paths_ready.exchange(true)) return;
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(self, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        g_base_dir = std::filesystem::path(buf).parent_path();
        g_ini_path = g_base_dir / L"pixel_precision.ini";
    }
    load_ini();
}

// Embedded HLSL: Fullscreen triangle VS + Pixel-Art Precision PS
constexpr const char* kHlslSource = R"HLSL(
cbuffer ParamsCB : register(b0)
{
    float4 params; // x=sharpness, y=edge_tighten, z=mode_id (0=pixel_precision,1=cas_ultra,2=xbr_crisp), w=reserved
    float4 texel;  // x=1/width, y=1/height, z=width, w=height
};

Texture2D<float4> srcTex : register(t0);

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return o;
}

float3 load_clamped(int2 p, int2 maxCoord)
{
    int2 c = clamp(p, int2(0, 0), maxCoord);
    return srcTex.Load(int3(c, 0)).rgb;
}

float luma(float3 c)
{
    return dot(c, float3(0.299f, 0.587f, 0.114f));
}

float3 apply_cas(float3 a, float3 b, float3 c,
                 float3 d, float3 e, float3 f,
                 float3 g, float3 h, float3 i,
                 float strength,
                 out float3 outMn, out float3 outMx)
{
    // Exact AMD FidelityFX CAS 3x3 soft-min/max formulation (non-ringing)
    float3 mnRGB = min(min(min(d, e), min(f, b)), h);
    float3 mnRGB2 = min(mnRGB, min(min(a, c), min(g, i)));
    mnRGB += mnRGB2;

    float3 mxRGB = max(max(max(d, e), max(f, b)), h);
    float3 mxRGB2 = max(mxRGB, max(max(a, c), max(g, i)));
    mxRGB += mxRGB2;

    // Raw tight 3x3 bounds for strict overshoot clamp
    outMn = min(min(min(a, b), min(c, d)), min(min(e, f), min(min(g, h), i)));
    outMx = max(max(max(a, b), max(c, d)), max(max(e, f), max(max(g, h), i)));

    if (strength <= 0.001f) return e;

    // Smooth reciprocal scaling (guards divide-by-zero on black pixels)
    float3 rcpMx = rcp(max(mxRGB, float3(1e-5f, 1e-5f, 1e-5f)));
    float3 ampRGB = saturate(min(mnRGB, 2.0f - mxRGB) * rcpMx);
    ampRGB = sqrt(ampRGB);

    // Exact AMD FidelityFX CAS peak curve: -1 / lerp(8.0, 5.0, sharpness)
    float peak = -rcp(lerp(8.0f, 5.0f, saturate(strength)));
    float3 wRGB = ampRGB * peak;
    float3 rcpW = rcp(1.0f + 4.0f * wRGB);

    float3 cas = ((b + d + f + h) * wRGB + e) * rcpW;
    return clamp(cas, outMn, outMx);
}

float3 apply_contour_tighten(float3 a, float3 b, float3 c,
                             float3 d, float3 e, float3 f,
                             float3 g, float3 h, float3 i,
                             float3 baseColor, float amount,
                             float3 mn3, float3 mx3)
{
    if (amount <= 0.001f) return baseColor;

    float la = luma(a), lb = luma(b), lc = luma(c);
    float ld = luma(d), le = luma(e), lf = luma(f);
    float lg = luma(g), lh = luma(h), li = luma(i);

    // Directional gradients: Horizontal, Vertical, Diag \, Diag /
    float gH  = abs(lf - ld);
    float gV  = abs(lh - lb);
    float gD1 = abs(li - la);
    float gD2 = abs(lg - lc);

    // Select strongest local edge axis across pixel outline
    float maxG = max(max(gH, gV), max(gD1, gD2));
    if (maxG < 0.03f) return baseColor;

    float3 p0 = d, p1 = f;
    float l0 = ld, l1 = lf;
    float ortho = gV;

    if (gV >= gH && gV >= gD1 && gV >= gD2) {
        p0 = b; p1 = h; l0 = lb; l1 = lh; ortho = gH;
    } else if (gD1 >= gH && gD1 >= gV && gD1 >= gD2) {
        p0 = a; p1 = i; l0 = la; l1 = li; ortho = gD2;
    } else if (gD2 >= gH && gD2 >= gV && gD2 >= gD1) {
        p0 = c; p1 = g; l0 = lc; l1 = lg; ortho = gD1;
    }

    // Only tighten when pixel sits on a genuine transition between p0 and p1
    float loL = min(l0, l1);
    float hiL = max(l0, l1);
    if (le <= loL + 0.01f || le >= hiL - 0.01f) return baseColor;

    float span = max(hiL - loL, 1e-4f);
    float dirRatio = saturate((maxG - ortho * 0.5f) / maxG);
    float t = (le - loL) / span; // 0..1 position inside transition

    // Pull mid-transition pixels softly toward the closer sharp endpoint
    float3 target = (t < 0.5f) ? ((l0 < l1) ? p0 : p1) : ((l0 < l1) ? p1 : p0);
    float midWeight = 1.0f - abs(t * 2.0f - 1.0f); // peaks at 0.5 transition
    float pull = saturate(amount * midWeight * dirRatio * smoothstep(0.03f, 0.25f, maxG));
    return clamp(lerp(baseColor, target, pull), mn3, mx3);
}

float3 apply_xbr_crisp(float3 a, float3 b, float3 c,
                       float3 d, float3 e, float3 f,
                       float3 g, float3 h, float3 i,
                       float3 casColor, float3 mn3, float3 mx3)
{
    // Lightweight diagonal anti-staircase smoothing that keeps H/V UI lines intact
    float lb = luma(b), ld = luma(d), le = luma(e), lf = luma(f), lh = luma(h);
    float3 diag = e;
    float w = 0.0f;
    // Detect clean L-corner pixel staircases
    float tol = 0.04f;
    if (abs(ld - lb) < tol && abs(le - ld) > 0.08f && abs(lh - le) < tol && abs(lf - le) < tol) {
        diag = 0.5f * (d + b); w = 0.35f;
    } else if (abs(lf - lb) < tol && abs(le - lf) > 0.08f && abs(lh - le) < tol && abs(ld - le) < tol) {
        diag = 0.5f * (f + b); w = 0.35f;
    } else if (abs(ld - lh) < tol && abs(le - ld) > 0.08f && abs(lb - le) < tol && abs(lf - le) < tol) {
        diag = 0.5f * (d + h); w = 0.35f;
    } else if (abs(lf - lh) < tol && abs(le - lf) > 0.08f && abs(lb - le) < tol && abs(ld - le) < tol) {
        diag = 0.5f * (f + h); w = 0.35f;
    }
    return clamp(lerp(casColor, diag, w), mn3, mx3);
}

float4 PSMain(VSOut input) : SV_TARGET
{
    int2 maxCoord = int2(max(1.0f, texel.z) - 1.0f, max(1.0f, texel.w) - 1.0f);
    int2 p = int2(input.pos.xy);

    float4 e4 = srcTex.Load(int3(clamp(p, int2(0, 0), maxCoord), 0));
    float3 e = e4.rgb;

    float3 a = load_clamped(p + int2(-1, -1), maxCoord);
    float3 b = load_clamped(p + int2( 0, -1), maxCoord);
    float3 c = load_clamped(p + int2( 1, -1), maxCoord);
    float3 d = load_clamped(p + int2(-1,  0), maxCoord);
    float3 f = load_clamped(p + int2( 1,  0), maxCoord);
    float3 g = load_clamped(p + int2(-1,  1), maxCoord);
    float3 h = load_clamped(p + int2( 0,  1), maxCoord);
    float3 i = load_clamped(p + int2( 1,  1), maxCoord);

    float sharp = saturate(params.x);
    float tighten = saturate(params.y);
    int modeId = (int)(params.z + 0.5f);

    float3 mn3, mx3;
    float casStrength = (modeId == 1) ? min(1.0f, sharp * 1.25f) : sharp;
    float3 res = apply_cas(a, b, c, d, e, f, g, h, i, casStrength, mn3, mx3);

    if (modeId == 0) {
        res = apply_contour_tighten(a, b, c, d, e, f, g, h, i, res, tighten, mn3, mx3);
    } else if (modeId == 2) {
        res = apply_xbr_crisp(a, b, c, d, e, f, g, h, i, res, mn3, mx3);
    }

    return float4(res, e4.a);
}
)HLSL";

// Safe COM release helper
template <typename T>
void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

bool is_supported_format(DXGI_FORMAT fmt) {
    switch (fmt) {
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            return true;
        default:
            return false;
    }
}

struct ParamsCB {
    float params[4];
    float texel[4];
};

// Per-device / per-swapchain D3D11 post-process cache
struct GpuState {
    ID3D11Device* device = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11DepthStencilState* depth = nullptr;
    ID3D11RasterizerState* rast = nullptr;
    ID3D11Texture2D* copy_tex = nullptr;
    ID3D11ShaderResourceView* copy_srv = nullptr;
    UINT width = 0;
    UINT height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    bool shaders_failed = false;

    void release_copy() {
        safe_release(copy_srv);
        safe_release(copy_tex);
        width = 0;
        height = 0;
        format = DXGI_FORMAT_UNKNOWN;
    }

    void release_all() {
        release_copy();
        safe_release(rast);
        safe_release(depth);
        safe_release(blend);
        safe_release(cb);
        safe_release(ps);
        safe_release(vs);
        device = nullptr;
        shaders_failed = false;
    }
};

std::mutex g_gpu_mutex;
GpuState g_gpu;

using FnD3DCompile = HRESULT(WINAPI*)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

bool compile_hlsl(const char* entry, const char* target, ID3DBlob** out_blob) {
    static FnD3DCompile pfn = nullptr;
    if (!pfn) {
        HMODULE mod = GetModuleHandleW(L"D3DCOMPILER_47.dll");
        if (!mod) mod = LoadLibraryW(L"D3DCOMPILER_47.dll");
        if (!mod) {
            log_line("shader: D3DCOMPILER_47.dll not available");
            return false;
        }
        pfn = reinterpret_cast<FnD3DCompile>(GetProcAddress(mod, "D3DCompile"));
        if (!pfn) {
            log_line("shader: D3DCompile export missing");
            return false;
        }
    }
    ID3DBlob* err = nullptr;
    const HRESULT hr = pfn(
        kHlslSource, std::strlen(kHlslSource), "pixel_precision.hlsl",
        nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out_blob, &err);
    if (FAILED(hr)) {
        if (err && err->GetBufferPointer()) {
            log_fmt("shader: compile %s (%s) failed hr=0x%08lX: %s",
                    entry, target, static_cast<unsigned long>(hr),
                    static_cast<const char*>(err->GetBufferPointer()));
        } else {
            log_fmt("shader: compile %s (%s) failed hr=0x%08lX",
                    entry, target, static_cast<unsigned long>(hr));
        }
        safe_release(err);
        return false;
    }
    safe_release(err);
    return true;
}

bool ensure_device_resources(ID3D11Device* dev) {
    if (g_gpu.device == dev && g_gpu.vs && g_gpu.ps && g_gpu.cb && g_gpu.blend && g_gpu.depth && g_gpu.rast) {
        return true;
    }
    if (g_gpu.device != dev) {
        g_gpu.release_all();
        g_gpu.device = dev;
    }
    if (g_gpu.shaders_failed) return false;

    ID3DBlob* vs_blob = nullptr;
    ID3DBlob* ps_blob = nullptr;
    if (!compile_hlsl("VSMain", "vs_4_0", &vs_blob) ||
        !compile_hlsl("PSMain", "ps_4_0", &ps_blob)) {
        safe_release(vs_blob);
        safe_release(ps_blob);
        g_gpu.shaders_failed = true;
        return false;
    }

    if (FAILED(dev->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &g_gpu.vs)) ||
        FAILED(dev->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &g_gpu.ps))) {
        safe_release(vs_blob);
        safe_release(ps_blob);
        g_gpu.release_all();
        g_gpu.shaders_failed = true;
        log_line("shader: CreateVertexShader/CreatePixelShader failed");
        return false;
    }
    safe_release(vs_blob);
    safe_release(ps_blob);

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(ParamsCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, &g_gpu.cb))) {
        g_gpu.release_all();
        g_gpu.shaders_failed = true;
        return false;
    }

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bd, &g_gpu.blend))) {
        g_gpu.release_all();
        g_gpu.shaders_failed = true;
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = FALSE;
    dsd.StencilEnable = FALSE;
    if (FAILED(dev->CreateDepthStencilState(&dsd, &g_gpu.depth))) {
        g_gpu.release_all();
        g_gpu.shaders_failed = true;
        return false;
    }

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;
    rd.ScissorEnable = FALSE;
    if (FAILED(dev->CreateRasterizerState(&rd, &g_gpu.rast))) {
        g_gpu.release_all();
        g_gpu.shaders_failed = true;
        return false;
    }

    log_line("gpu: D3D11 pixel precision shaders & states initialized");
    return true;
}

bool ensure_copy_resources(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC& bb_desc) {
    if (g_gpu.copy_tex && g_gpu.copy_srv &&
        g_gpu.width == bb_desc.Width && g_gpu.height == bb_desc.Height && g_gpu.format == bb_desc.Format) {
        return true;
    }
    g_gpu.release_copy();

    D3D11_TEXTURE2D_DESC td{};
    td.Width = bb_desc.Width;
    td.Height = bb_desc.Height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = bb_desc.Format;
    td.SampleDesc.Count = 1;
    td.SampleDesc.Quality = 0;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, &g_gpu.copy_tex))) {
        log_line("gpu: CreateTexture2D(copy_tex) failed");
        return false;
    }
    if (FAILED(dev->CreateShaderResourceView(g_gpu.copy_tex, nullptr, &g_gpu.copy_srv))) {
        safe_release(g_gpu.copy_tex);
        log_line("gpu: CreateShaderResourceView(copy_srv) failed");
        return false;
    }
    g_gpu.width = bb_desc.Width;
    g_gpu.height = bb_desc.Height;
    g_gpu.format = bb_desc.Format;
    log_fmt("gpu: copy buffer ready %ux%u fmt=%d", td.Width, td.Height, static_cast<int>(td.Format));
    return true;
}

// Live hotkey polling with edge detection (only when game window has focus)
void poll_hotkeys() {
    if (!g_hotkeys.load()) return;
    HWND fg = GetForegroundWindow();
    if (!fg) return;
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    if (fg_pid != GetCurrentProcessId()) return;

    static bool prev_f9 = false;
    static bool prev_f10 = false;
    static bool prev_f11 = false;
    static bool prev_f12 = false;

    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool f9  = (GetAsyncKeyState(VK_F9)  & 0x8000) != 0;
    const bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    const bool f11 = ctrl && (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    const bool f12 = ctrl && (GetAsyncKeyState(VK_F12) & 0x8000) != 0;

    bool changed = false;
    if (f9 && !prev_f9) {
        g_enabled.store(!g_enabled.load());
        log_fmt("hotkey: F9 -> enabled=%d", g_enabled.load() ? 1 : 0);
        changed = true;
    }
    if (f10 && !prev_f10) {
        const int next = (g_mode.load() + 1) % 3;
        g_mode.store(next);
        log_fmt("hotkey: F10 -> mode=%s", mode_name(static_cast<Mode>(next)));
        changed = true;
    }
    if (f11 && !prev_f11) {
        const float next = clamp01(std::round((g_sharpness.load() - 0.10f) * 100.0f) / 100.0f);
        g_sharpness.store(next);
        log_fmt("hotkey: Ctrl+F11 -> sharpness=%.2f", next);
        changed = true;
    }
    if (f12 && !prev_f12) {
        const float next = clamp01(std::round((g_sharpness.load() + 0.10f) * 100.0f) / 100.0f);
        g_sharpness.store(next);
        log_fmt("hotkey: Ctrl+F12 -> sharpness=%.2f", next);
        changed = true;
    }

    if (changed) save_ini();
    prev_f9 = f9;
    prev_f10 = f10;
    prev_f11 = f11;
    prev_f12 = f12;
}

void run_post_process(IDXGISwapChain* sc) {
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&dev))) || !dev) return;

    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        safe_release(dev);
        return;
    }

    ID3D11Texture2D* bb = nullptr;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&bb))) || !bb) {
        safe_release(ctx);
        safe_release(dev);
        return;
    }

    D3D11_TEXTURE2D_DESC bb_desc{};
    bb->GetDesc(&bb_desc);
    if (bb_desc.Width < 320 || bb_desc.Height < 200 || bb_desc.SampleDesc.Count != 1 || !is_supported_format(bb_desc.Format)) {
        safe_release(bb);
        safe_release(ctx);
        safe_release(dev);
        return;
    }

    ID3D11RenderTargetView* bb_rtv = nullptr;
    const HRESULT rtv_hr = dev->CreateRenderTargetView(bb, nullptr, &bb_rtv);
    if (FAILED(rtv_hr) || !bb_rtv) {
        safe_release(bb);
        safe_release(ctx);
        safe_release(dev);
        return;
    }

    // Save full touched D3D11 pipeline state so DFO's renderer is never disturbed
    ID3D11RenderTargetView* old_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView* old_dsv = nullptr;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, old_rtvs, &old_dsv);

    UINT old_vp_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT old_vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ctx->RSGetViewports(&old_vp_count, old_vps);

    UINT old_scissor_count = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_RECT old_scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ctx->RSGetScissorRects(&old_scissor_count, old_scissors);

    ID3D11RasterizerState* old_rast = nullptr;
    ctx->RSGetState(&old_rast);

    ID3D11BlendState* old_blend = nullptr;
    FLOAT old_blend_factor[4]{};
    UINT old_sample_mask = 0xFFFFFFFFu;
    ctx->OMGetBlendState(&old_blend, old_blend_factor, &old_sample_mask);

    ID3D11DepthStencilState* old_depth = nullptr;
    UINT old_stencil_ref = 0;
    ctx->OMGetDepthStencilState(&old_depth, &old_stencil_ref);

    ID3D11VertexShader* old_vs = nullptr;
    ID3D11ClassInstance* old_vs_ci[8]{};
    UINT old_vs_ci_cnt = 8;
    ctx->VSGetShader(&old_vs, old_vs_ci, &old_vs_ci_cnt);

    ID3D11PixelShader* old_ps = nullptr;
    ID3D11ClassInstance* old_ps_ci[8]{};
    UINT old_ps_ci_cnt = 8;
    ctx->PSGetShader(&old_ps, old_ps_ci, &old_ps_ci_cnt);

    ID3D11GeometryShader* old_gs = nullptr;
    ID3D11ClassInstance* old_gs_ci[8]{};
    UINT old_gs_ci_cnt = 8;
    ctx->GSGetShader(&old_gs, old_gs_ci, &old_gs_ci_cnt);

    ID3D11ShaderResourceView* old_srv0 = nullptr;
    ctx->PSGetShaderResources(0, 1, &old_srv0);

    ID3D11Buffer* old_cb0 = nullptr;
    ctx->PSGetConstantBuffers(0, 1, &old_cb0);

    ID3D11InputLayout* old_il = nullptr;
    ctx->IAGetInputLayout(&old_il);

    D3D11_PRIMITIVE_TOPOLOGY old_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ctx->IAGetPrimitiveTopology(&old_topo);

    {
        const std::scoped_lock lock(g_gpu_mutex);
        if (ensure_device_resources(dev) && ensure_copy_resources(dev, bb_desc)) {
            ctx->CopyResource(g_gpu.copy_tex, bb);

            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx->Map(g_gpu.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                auto* cb = static_cast<ParamsCB*>(mapped.pData);
                cb->params[0] = g_sharpness.load();
                cb->params[1] = g_edge_tighten.load();
                cb->params[2] = static_cast<float>(g_mode.load());
                cb->params[3] = 0.0f;
                cb->texel[0] = 1.0f / static_cast<float>(bb_desc.Width);
                cb->texel[1] = 1.0f / static_cast<float>(bb_desc.Height);
                cb->texel[2] = static_cast<float>(bb_desc.Width);
                cb->texel[3] = static_cast<float>(bb_desc.Height);
                ctx->Unmap(g_gpu.cb, 0);
            }

            D3D11_VIEWPORT vp{};
            vp.TopLeftX = 0.0f;
            vp.TopLeftY = 0.0f;
            vp.Width = static_cast<float>(bb_desc.Width);
            vp.Height = static_cast<float>(bb_desc.Height);
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;

            ctx->OMSetRenderTargets(1, &bb_rtv, nullptr);
            ctx->RSSetViewports(1, &vp);
            ctx->RSSetState(g_gpu.rast);
            const FLOAT zero_factor[4]{0.0f, 0.0f, 0.0f, 0.0f};
            ctx->OMSetBlendState(g_gpu.blend, zero_factor, 0xFFFFFFFFu);
            ctx->OMSetDepthStencilState(g_gpu.depth, 0);
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(g_gpu.vs, nullptr, 0);
            ctx->GSSetShader(nullptr, nullptr, 0);
            ctx->PSSetShader(g_gpu.ps, nullptr, 0);
            ctx->PSSetConstantBuffers(0, 1, &g_gpu.cb);
            ctx->PSSetShaderResources(0, 1, &g_gpu.copy_srv);
            ctx->Draw(3, 0);

            ID3D11ShaderResourceView* null_srv = nullptr;
            ctx->PSSetShaderResources(0, 1, &null_srv);

            static std::atomic_bool logged_first_frame{false};
            if (!logged_first_frame.exchange(true)) {
                log_fmt("present: first pixel-precision pass applied (%ux%u mode=%s sharp=%.2f tighten=%.2f)",
                        bb_desc.Width, bb_desc.Height,
                        mode_name(static_cast<Mode>(g_mode.load())),
                        g_sharpness.load(), g_edge_tighten.load());
            }
        }
    }

    // Restore D3D11 state verbatim
    ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, old_rtvs, old_dsv);
    ctx->RSSetViewports(old_vp_count, old_vps);
    ctx->RSSetScissorRects(old_scissor_count, old_scissors);
    ctx->RSSetState(old_rast);
    ctx->OMSetBlendState(old_blend, old_blend_factor, old_sample_mask);
    ctx->OMSetDepthStencilState(old_depth, old_stencil_ref);
    ctx->VSSetShader(old_vs, old_vs_ci, old_vs_ci_cnt);
    ctx->PSSetShader(old_ps, old_ps_ci, old_ps_ci_cnt);
    ctx->GSSetShader(old_gs, old_gs_ci, old_gs_ci_cnt);
    ctx->PSSetShaderResources(0, 1, &old_srv0);
    ctx->PSSetConstantBuffers(0, 1, &old_cb0);
    ctx->IASetInputLayout(old_il);
    ctx->IASetPrimitiveTopology(old_topo);

    // Release saved COM references
    for (auto*& r : old_rtvs) safe_release(r);
    safe_release(old_dsv);
    safe_release(old_rast);
    safe_release(old_blend);
    safe_release(old_depth);
    safe_release(old_vs);
    for (auto*& ci : old_vs_ci) safe_release(ci);
    safe_release(old_ps);
    for (auto*& ci : old_ps_ci) safe_release(ci);
    safe_release(old_gs);
    for (auto*& ci : old_gs_ci) safe_release(ci);
    safe_release(old_srv0);
    safe_release(old_cb0);
    safe_release(old_il);
    safe_release(bb_rtv);
    safe_release(bb);
    safe_release(ctx);
    safe_release(dev);
}

// Vtable hook storage
using FnPresent = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using FnResizeBuffers = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using FnCreateSamplerState = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_SAMPLER_DESC*, ID3D11SamplerState**);

FnPresent g_orig_present = nullptr;
FnResizeBuffers g_orig_resize = nullptr;
FnCreateSamplerState g_orig_create_sampler = nullptr;

std::atomic_uint32_t g_aniso_upgrades{0};
thread_local bool t_in_present = false;

HRESULT STDMETHODCALLTYPE hook_present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (!t_in_present && g_orig_present) {
        t_in_present = true;
        poll_hotkeys();
        if (g_enabled.load() && sc) {
            run_post_process(sc);
        }
        t_in_present = false;
    }
    return g_orig_present ? g_orig_present(sc, sync, flags) : E_FAIL;
}

HRESULT STDMETHODCALLTYPE hook_resize_buffers(IDXGISwapChain* sc, UINT count, UINT width, UINT height,
                                              DXGI_FORMAT fmt, UINT flags) {
    {
        const std::scoped_lock lock(g_gpu_mutex);
        g_gpu.release_copy();
    }
    return g_orig_resize ? g_orig_resize(sc, count, width, height, fmt, flags) : E_FAIL;
}

HRESULT STDMETHODCALLTYPE hook_create_sampler(ID3D11Device* dev, const D3D11_SAMPLER_DESC* desc,
                                              ID3D11SamplerState** out_state) {
    if (g_sampler_aniso.load() && desc && desc->Filter == D3D11_FILTER_MIN_MAG_MIP_LINEAR && g_orig_create_sampler) {
        D3D11_SAMPLER_DESC up = *desc;
        up.Filter = D3D11_FILTER_ANISOTROPIC;
        up.MaxAnisotropy = 16;
        if (up.MipLODBias == 0.0f) up.MipLODBias = -0.5f;
        const HRESULT hr = g_orig_create_sampler(dev, &up, out_state);
        if (SUCCEEDED(hr)) {
            const auto n = g_aniso_upgrades.fetch_add(1) + 1;
            if (n <= 3 || (n % 50) == 0) {
                log_fmt("sampler: upgraded LINEAR -> ANISOTROPIC 16x bias=%.2f (count=%u)", up.MipLODBias, n);
            }
            return hr;
        }
        // Clean fallback to original descriptor if hardware rejects anisotropy
    }
    return g_orig_create_sampler ? g_orig_create_sampler(dev, desc, out_state) : E_FAIL;
}

bool patch_vtable_entry(void** vtbl, std::size_t index, void* replacement, void** out_orig, const char* label) {
    if (!vtbl) return false;
    void* cur = vtbl[index];
    if (cur == replacement) return true;
    if (out_orig && *out_orig == nullptr) {
        *out_orig = cur;
    } else if (out_orig && *out_orig != cur) {
        // Distinct vtable pointing to a different implementation; skip to avoid corrupting dispatch
        log_fmt("hook: skipping distinct %s vtbl[%zu]=%p (orig=%p)", label, index, cur, *out_orig);
        return false;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect(&vtbl[index], sizeof(void*), PAGE_READWRITE, &old_prot)) {
        log_fmt("hook: VirtualProtect failed for %s err=%lu", label, static_cast<unsigned long>(GetLastError()));
        return false;
    }
    InterlockedExchangePointer(&vtbl[index], replacement);
    DWORD dummy = 0;
    VirtualProtect(&vtbl[index], sizeof(void*), old_prot, &dummy);
    log_fmt("hook: patched %s vtbl[%zu] (%p -> %p)", label, index, cur, replacement);
    return true;
}

void install_hooks_internal() {
    const std::scoped_lock lock(g_init_mutex);
    if (g_hook_init_done.load()) return;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"DFO115PixelPrecisionDummyWnd";
    RegisterClassExW(&wc);

    HWND dummy = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummy) {
        log_line("hook: CreateWindowExW dummy failed");
        return;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = 128;
    sd.BufferDesc.Height = 128;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummy;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 3,
        D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 3,
            D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    }

    if (SUCCEEDED(hr) && sc && dev) {
        auto** sc_vtbl = *reinterpret_cast<void***>(sc);
        auto** dev_vtbl = *reinterpret_cast<void***>(dev);
        patch_vtable_entry(sc_vtbl, 8, reinterpret_cast<void*>(&hook_present),
                           reinterpret_cast<void**>(&g_orig_present), "IDXGISwapChain::Present");
        patch_vtable_entry(sc_vtbl, 13, reinterpret_cast<void*>(&hook_resize_buffers),
                           reinterpret_cast<void**>(&g_orig_resize), "IDXGISwapChain::ResizeBuffers");
        patch_vtable_entry(dev_vtbl, 23, reinterpret_cast<void*>(&hook_create_sampler),
                           reinterpret_cast<void**>(&g_orig_create_sampler), "ID3D11Device::CreateSamplerState");

        // Probe flip-model swapchain vtable in case DFO uses CreateSwapChainForHwnd
        IDXGIDevice* dxgi_dev = nullptr;
        if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&dxgi_dev))) && dxgi_dev) {
            IDXGIAdapter* adapter = nullptr;
            if (SUCCEEDED(dxgi_dev->GetAdapter(&adapter)) && adapter) {
                IDXGIFactory2* fac2 = nullptr;
                if (SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&fac2))) && fac2) {
                    DXGI_SWAP_CHAIN_DESC1 sd1{};
                    sd1.Width = 128;
                    sd1.Height = 128;
                    sd1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    sd1.SampleDesc.Count = 1;
                    sd1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                    sd1.BufferCount = 2;
                    sd1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                    IDXGISwapChain1* sc1 = nullptr;
                    if (SUCCEEDED(fac2->CreateSwapChainForHwnd(dev, dummy, &sd1, nullptr, nullptr, &sc1)) && sc1) {
                        auto** sc1_vtbl = *reinterpret_cast<void***>(sc1);
                        if (sc1_vtbl != sc_vtbl) {
                            patch_vtable_entry(sc1_vtbl, 8, reinterpret_cast<void*>(&hook_present),
                                               reinterpret_cast<void**>(&g_orig_present), "IDXGISwapChain1::Present");
                            patch_vtable_entry(sc1_vtbl, 13, reinterpret_cast<void*>(&hook_resize_buffers),
                                               reinterpret_cast<void**>(&g_orig_resize), "IDXGISwapChain1::ResizeBuffers");
                        }
                        sc1->Release();
                    }
                    fac2->Release();
                }
                adapter->Release();
            }
            dxgi_dev->Release();
        }
        g_hook_init_done.store(true);
        log_line("hook: D3D11 pixel precision plugin ready");
    } else {
        log_fmt("hook: D3D11CreateDeviceAndSwapChain failed hr=0x%08lX", static_cast<unsigned long>(hr));
    }

    safe_release(ctx);
    safe_release(dev);
    safe_release(sc);
    DestroyWindow(dummy);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

DWORD WINAPI hook_init_thread(LPVOID) {
    Sleep(50);
    install_hooks_internal();
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl dfo115_pixel_precision_init_sync() {
    install_hooks_internal();
    return g_hook_init_done.load() ? 1 : 0;
}

extern "C" __declspec(dllexport) void __cdecl dfo115_pixel_precision_set_params(
    int enabled, int mode, float sharpness, float edge_tighten) {
    g_enabled.store(enabled != 0);
    g_mode.store(std::max(0, std::min(2, mode)));
    g_sharpness.store(clamp01(sharpness));
    g_edge_tighten.store(clamp01(edge_tighten));
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        init_paths(hinst);
        log_line("dfo115_pixel_precision attached");
        if (!g_hook_thread_started.exchange(true)) {
            if (HANDLE t = CreateThread(nullptr, 0, hook_init_thread, nullptr, 0, nullptr)) {
                CloseHandle(t);
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        const std::scoped_lock lock(g_gpu_mutex);
        g_gpu.release_all();
    }
    return TRUE;
}
