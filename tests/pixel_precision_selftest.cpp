// Real GPU/WARP D3D11 selftest for dfo115_pixel_precision.dll
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

template <typename T>
void safe_release(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

// Build a synthetic 2D pixel-art image with a soft bilinear-blurred diagonal blade,
// crisp vertical UI bars, and flat background regions.
std::vector<std::uint8_t> make_test_image(UINT w, UINT h) {
    std::vector<std::uint8_t> crisp(static_cast<std::size_t>(w) * h * 4, 0);
    auto set_px = [&](UINT x, UINT y, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        const auto idx = (static_cast<std::size_t>(y) * w + x) * 4;
        crisp[idx + 0] = b;
        crisp[idx + 1] = g;
        crisp[idx + 2] = r;
        crisp[idx + 3] = 255;
    };

    for (UINT y = 0; y < h; ++y) {
        for (UINT x = 0; x < w; ++x) {
            // Flat neutral background
            set_px(x, y, 64, 68, 76);
            // Diagonal pixel-art blade (high contrast outline + metallic core)
            const int d = static_cast<int>(x) - static_cast<int>(y);
            if (x >= 120 && x <= 380 && y >= 40 && y <= 300) {
                if (std::abs(d - 80) <= 2) set_px(x, y, 16, 18, 22);
                else if (std::abs(d - 80) <= 10) set_px(x, y, 220, 232, 248);
                else if (std::abs(d - 80) <= 14) set_px(x, y, 24, 30, 42);
            }
            // Stepped vertical/horizontal sprite block
            if (x >= 420 && x < 540 && y >= 80 && y < 240) {
                const bool chk = (((x / 4) + (y / 4)) & 1) != 0;
                if (chk) set_px(x, y, 200, 160, 80);
                else set_px(x, y, 48, 36, 24);
            }
        }
    }

    // Apply mild 3x3 box blur only inside the active art zone to simulate bilinear softening
    std::vector<std::uint8_t> soft = crisp;
    for (UINT y = 1; y < h - 1; ++y) {
        for (UINT x = 1; x < w - 1; ++x) {
            if (x < 100 || x >= 560 || y < 20 || y >= 260) continue; // keep flat border untouched
            int sb = 0, sg = 0, sr = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int wgt = (dx == 0 && dy == 0) ? 4 : ((dx == 0 || dy == 0) ? 2 : 1);
                    const auto idx = (static_cast<std::size_t>(y + dy) * w + (x + dx)) * 4;
                    sb += crisp[idx + 0] * wgt;
                    sg += crisp[idx + 1] * wgt;
                    sr += crisp[idx + 2] * wgt;
                }
            }
            const auto dst = (static_cast<std::size_t>(y) * w + x) * 4;
            soft[dst + 0] = static_cast<std::uint8_t>((sb + 8) / 16);
            soft[dst + 1] = static_cast<std::uint8_t>((sg + 8) / 16);
            soft[dst + 2] = static_cast<std::uint8_t>((sr + 8) / 16);
            soft[dst + 3] = 255;
        }
    }
    return soft;
}

double avg_edge_gradient(const std::vector<std::uint8_t>& img, UINT w, UINT h) {
    (void)h;
    double sum = 0.0;
    std::size_t count = 0;
    auto lum = [&](UINT x, UINT y) {
        const auto idx = (static_cast<std::size_t>(y) * w + x) * 4;
        return 0.114 * img[idx + 0] + 0.587 * img[idx + 1] + 0.299 * img[idx + 2];
    };
    for (UINT y = 40; y < 260; ++y) {
        for (UINT x = 120; x < 540; ++x) {
            const double gx = std::abs(lum(x + 1, y) - lum(x - 1, y));
            const double gy = std::abs(lum(x, y + 1) - lum(x, y - 1));
            const double g = std::max(gx, gy);
            if (g >= 8.0) {
                sum += g;
                ++count;
            }
        }
    }
    return count ? (sum / static_cast<double>(count)) : 0.0;
}

int max_overshoot(const std::vector<std::uint8_t>& before, const std::vector<std::uint8_t>& after, UINT w, UINT h) {
    int worst = 0;
    for (UINT y = 1; y < h - 1; ++y) {
        for (UINT x = 1; x < w - 1; ++x) {
            const auto center = (static_cast<std::size_t>(y) * w + x) * 4;
            for (int c = 0; c < 3; ++c) {
                int mn = 255, mx = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int v = before[(static_cast<std::size_t>(y + dy) * w + (x + dx)) * 4 + c];
                        mn = std::min(mn, v);
                        mx = std::max(mx, v);
                    }
                }
                const int a = after[center + c];
                if (a < mn) worst = std::max(worst, mn - a);
                if (a > mx) worst = std::max(worst, a - mx);
            }
        }
    }
    return worst;
}

bool flat_region_preserved(const std::vector<std::uint8_t>& before, const std::vector<std::uint8_t>& after, UINT w, UINT h) {
    for (UINT y = 300; y < h - 10; ++y) {
        for (UINT x = 10; x < 90; ++x) {
            const auto idx = (static_cast<std::size_t>(y) * w + x) * 4;
            for (int c = 0; c < 4; ++c) {
                if (before[idx + c] != after[idx + c]) return false;
            }
        }
    }
    return true;
}

std::vector<std::uint8_t> read_backbuffer(ID3D11Device* dev, ID3D11DeviceContext* ctx, IDXGISwapChain* sc, UINT w, UINT h) {
    ID3D11Texture2D* bb = nullptr;
    require(SUCCEEDED(sc->GetBuffer(0, IID_PPV_ARGS(&bb))) && bb, "GetBuffer failed");
    D3D11_TEXTURE2D_DESC td{};
    bb->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    require(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &staging)) && staging, "Create staging failed");
    ctx->CopyResource(staging, bb);
    D3D11_MAPPED_SUBRESOURCE map{};
    require(SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map)), "Map staging failed");
    std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * h * 4);
    for (UINT y = 0; y < h; ++y) {
        std::memcpy(out.data() + static_cast<std::size_t>(y) * w * 4,
                    static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(y) * map.RowPitch,
                    static_cast<std::size_t>(w) * 4);
    }
    ctx->Unmap(staging, 0);
    safe_release(staging);
    safe_release(bb);
    return out;
}

void write_backbuffer(ID3D11DeviceContext* ctx, IDXGISwapChain* sc, const std::vector<std::uint8_t>& img, UINT w, UINT h) {
    ID3D11Texture2D* bb = nullptr;
    require(SUCCEEDED(sc->GetBuffer(0, IID_PPV_ARGS(&bb))) && bb, "GetBuffer(write) failed");
    ctx->UpdateSubresource(bb, 0, nullptr, img.data(), w * 4, 0);
    (void)h;
    safe_release(bb);
}

} // namespace

int main() try {
    wchar_t exe_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    const auto dll_path = std::filesystem::path(exe_buf).parent_path() / L"dfo115_pixel_precision.dll";
    HMODULE mod = LoadLibraryW(dll_path.c_str());
    require(mod != nullptr, "Failed to load dfo115_pixel_precision.dll");

    using FnInit = int(__cdecl*)();
    using FnSetParams = void(__cdecl*)(int, int, float, float);
    auto init_sync = reinterpret_cast<FnInit>(GetProcAddress(mod, "dfo115_pixel_precision_init_sync"));
    auto set_params = reinterpret_cast<FnSetParams>(GetProcAddress(mod, "dfo115_pixel_precision_set_params"));
    require(init_sync && set_params, "Plugin exports missing");
    require(init_sync() == 1, "dfo115_pixel_precision_init_sync failed");

    // Create test window + D3D11 device + swapchain
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"DFO115PixelPrecisionSelfTestWnd";
    RegisterClassExW(&wc);
    const UINT W = 640, H = 360;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    require(hwnd != nullptr, "CreateWindowExW failed");

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = W;
    sd.BufferDesc.Height = H;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    require(SUCCEEDED(hr) && sc && dev && ctx, "WARP D3D11CreateDeviceAndSwapChain failed");

    // 1. Sampler precision upgrade verification (LINEAR -> ANISOTROPIC 16x, POINT untouched)
    D3D11_SAMPLER_DESC sdesc{};
    sdesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sdesc.AddressU = sdesc.AddressV = sdesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sdesc.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11SamplerState* ss_lin = nullptr;
    require(SUCCEEDED(dev->CreateSamplerState(&sdesc, &ss_lin)) && ss_lin, "CreateSamplerState(linear) failed");
    D3D11_SAMPLER_DESC got_lin{};
    ss_lin->GetDesc(&got_lin);
    require(got_lin.Filter == D3D11_FILTER_ANISOTROPIC && got_lin.MaxAnisotropy == 16 && std::abs(got_lin.MipLODBias + 0.5f) < 1e-4f,
            "LINEAR sampler was not upgraded to ANISOTROPIC 16x bias=-0.5");

    sdesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    ID3D11SamplerState* ss_pt = nullptr;
    require(SUCCEEDED(dev->CreateSamplerState(&sdesc, &ss_pt)) && ss_pt, "CreateSamplerState(point) failed");
    D3D11_SAMPLER_DESC got_pt{};
    ss_pt->GetDesc(&got_pt);
    require(got_pt.Filter == D3D11_FILTER_MIN_MAG_MIP_POINT, "POINT sampler must stay untouched");

    // 2. Bind sentinel pipeline state to verify exact restoration
    ID3D11Texture2D* bb0 = nullptr;
    require(SUCCEEDED(sc->GetBuffer(0, IID_PPV_ARGS(&bb0))) && bb0, "GetBuffer(bb0) failed");
    ID3D11RenderTargetView* sentinel_rtv = nullptr;
    require(SUCCEEDED(dev->CreateRenderTargetView(bb0, nullptr, &sentinel_rtv)) && sentinel_rtv, "Create sentinel RTV failed");
    safe_release(bb0);
    D3D11_VIEWPORT sentinel_vp{10.0f, 20.0f, 300.0f, 200.0f, 0.25f, 0.75f};
    ctx->OMSetRenderTargets(1, &sentinel_rtv, nullptr);
    ctx->RSSetViewports(1, &sentinel_vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    const auto input = make_test_image(W, H);
    const double base_grad = avg_edge_gradient(input, W, H);
    double mode0_gain = 0.0;
    int worst_halo = 0;

    for (int mode = 0; mode < 3; ++mode) {
        set_params(1, mode, 0.68f, 0.45f);
        write_backbuffer(ctx, sc, input, W, H);
        const HRESULT phr = sc->Present(0, 0);
        require(SUCCEEDED(phr), "Present failed");

        // Verify pipeline state restored verbatim
        if (mode == 0) {
            ID3D11RenderTargetView* cur_rtv = nullptr;
            ID3D11DepthStencilView* cur_dsv = nullptr;
            ctx->OMGetRenderTargets(1, &cur_rtv, &cur_dsv);
            UINT vcnt = 1;
            D3D11_VIEWPORT cur_vp{};
            ctx->RSGetViewports(&vcnt, &cur_vp);
            D3D11_PRIMITIVE_TOPOLOGY cur_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
            ctx->IAGetPrimitiveTopology(&cur_topo);
            const bool restored = (cur_rtv == sentinel_rtv) &&
                                  (cur_topo == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) &&
                                  (vcnt == 1 && cur_vp.TopLeftX == 10.0f && cur_vp.Width == 300.0f);
            safe_release(cur_rtv);
            safe_release(cur_dsv);
            require(restored, "D3D11 pipeline state was not restored after Present");
        }

        const auto output = read_backbuffer(dev, ctx, sc, W, H);
        const double out_grad = avg_edge_gradient(output, W, H);
        const double gain = out_grad / std::max(base_grad, 1e-6);
        const int halo = max_overshoot(input, output, W, H);
        worst_halo = std::max(worst_halo, halo);
        std::fprintf(stderr, "mode=%d base_grad=%.2f out_grad=%.2f gain=%.3f halo=%d flat_ok=%d\n",
                     mode, base_grad, out_grad, gain, halo, flat_region_preserved(input, output, W, H) ? 1 : 0);

        const double min_gain = (mode == 2) ? 1.00 : 1.10;
        require(gain >= min_gain, "Edge sharpness gain below threshold");
        require(halo <= 1, "Detected halo overshoot beyond local min/max");
        require(flat_region_preserved(input, output, W, H), "Flat background region modified");

        if (mode == 0) mode0_gain = gain;
    }

    // 3. Test ResizeBuffers followed by Present (mode 0)
    set_params(1, 0, 0.68f, 0.45f);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    safe_release(sentinel_rtv);
    require(SUCCEEDED(sc->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, 0)), "ResizeBuffers failed");
    const auto input2 = make_test_image(800, 450);
    write_backbuffer(ctx, sc, input2, 800, 450);
    require(SUCCEEDED(sc->Present(0, 0)), "Present after ResizeBuffers failed");
    const auto output2 = read_backbuffer(dev, ctx, sc, 800, 450);
    require(avg_edge_gradient(output2, 800, 450) > avg_edge_gradient(input2, 800, 450) * 1.10,
            "Post-resize sharpness gain below threshold");

    safe_release(ss_pt);
    safe_release(ss_lin);
    safe_release(ctx);
    safe_release(dev);
    safe_release(sc);
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    std::printf("{\"self_test\":true,\"modes_verified\":3,\"sharpness_gain\":%.3f,\"max_halo_lsb\":%d,\"sampler_aniso\":16,\"point_untouched\":true,\"state_restored\":true,\"resize_ok\":true}\n",
                mode0_gain, worst_halo);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "PIXEL_PRECISION_SELFTEST_FAIL: " << e.what() << "\n";
    return 1;
}
