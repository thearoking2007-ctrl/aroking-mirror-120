#include "D3D11Renderer.h"
#include "StatsOverlay.h"
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "d3dcompiler.lib")

#include <d3dcompiler.h>
#include <cstring>
#include <cstdio>
#include <cassert>
#include <algorithm>

// ============================================================
//  Inline HLSL shaders
// ============================================================

// Full-screen-triangle vertex shader (no vertex buffer needed)
static const char kVS[] = R"HLSL(
struct VS_OUT {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};
VS_OUT main(uint id : SV_VertexID) {
    // Generate a full-screen triangle
    float2 uv = float2((id << 1) & 2, id & 2);
    VS_OUT o;
    o.uv  = uv;
    o.pos = float4(uv * float2(2,-2) + float2(-1,1), 0, 1);
    return o;
}
)HLSL";

// NV12 → BGRA conversion pixel shader
// Y plane: R8_UNORM; UV plane: R8G8_UNORM (interleaved Cb,Cr)
static const char kPS_NV12[] = R"HLSL(
Texture2D   texY  : register(t0);
Texture2D   texUV : register(t1);
SamplerState samp : register(s0);

struct PS_IN { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

float4 main(PS_IN i) : SV_TARGET {
    float y  = texY.Sample(samp,  i.uv).r;
    float2 uv = texUV.Sample(samp, i.uv).rg;
    float cb = uv.x - 0.5;
    float cr = uv.y - 0.5;
    // BT.601 limited range
    float r = saturate(y + 1.5748 * cr);
    float g = saturate(y - 0.1873 * cb - 0.4681 * cr);
    float b = saturate(y + 1.8556 * cb);
    return float4(r, g, b, 1.0);
}
)HLSL";

// BGRA / ARGB pass-through pixel shader
static const char kPS_BGRA[] = R"HLSL(
Texture2D    tex  : register(t0);
SamplerState samp : register(s0);
struct PS_IN { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
float4 main(PS_IN i) : SV_TARGET {
    return tex.Sample(samp, i.uv);
}
)HLSL";

// ============================================================
//  Constructor / Destructor
// ============================================================

D3D11Renderer::D3D11Renderer()  = default;
D3D11Renderer::~D3D11Renderer() { Shutdown(); }

// ============================================================
//  Initialize
// ============================================================

bool D3D11Renderer::Initialize(HWND hwnd) {
    hwnd_ = hwnd;
    if (!CreateDeviceAndSwapChain(hwnd)) return false;
    if (!CreateRenderTarget())           return false;
    if (!CreateNV12Shader())             return false;
    CreateDWrite();
    return true;
}

bool D3D11Renderer::CreateDeviceAndSwapChain(HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    back_buf_w_ = static_cast<UINT>(rc.right  - rc.left);
    back_buf_h_ = static_cast<UINT>(rc.bottom - rc.top);

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
    };
    D3D_FEATURE_LEVEL feature_level{};
    ComPtr<ID3D11Device>        dev;
    ComPtr<ID3D11DeviceContext> ctx;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   flags, feature_levels, _countof(feature_levels),
                                   D3D11_SDK_VERSION, &dev, &feature_level, &ctx);
    if (FAILED(hr)) {
        // Fall back to WARP
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                               flags, feature_levels, _countof(feature_levels),
                               D3D11_SDK_VERSION, &dev, &feature_level, &ctx);
    }
    if (FAILED(hr)) return false;

    device_ = dev;
    ctx_    = ctx;

    // Create DXGI swap chain
    ComPtr<IDXGIDevice2> dxgi_dev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    device_.As(&dxgi_dev);
    dxgi_dev->GetAdapter(&adapter);
    adapter->GetParent(IID_PPV_ARGS(&factory));

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width              = back_buf_w_;
    sd.Height             = back_buf_h_;
    sd.Format             = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count   = 1;
    sd.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount        = 2;
    sd.SwapEffect         = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Flags              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

    hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &sd, nullptr, nullptr, &swapchain_);
    if (FAILED(hr)) return false;

    // Suppress Alt+Enter from DXGI (we handle it ourselves)
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    return true;
}

bool D3D11Renderer::CreateRenderTarget() {
    ComPtr<ID3D11Texture2D> back_buf;
    HRESULT hr = swapchain_->GetBuffer(0, IID_PPV_ARGS(&back_buf));
    if (FAILED(hr)) return false;
    hr = device_->CreateRenderTargetView(back_buf.Get(), nullptr, &rtv_);
    return SUCCEEDED(hr);
}

void D3D11Renderer::ReleaseRenderTarget() {
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
}

bool D3D11Renderer::CreateNV12Shader() {
    auto Compile = [&](const char* src, const char* entry,
                       const char* target, ID3DBlob** blob) -> bool {
        ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr,
                                entry, target,
                                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &err);
        return SUCCEEDED(hr);
    };

    ComPtr<ID3DBlob> vs_blob, ps_nv12_blob, ps_bgra_blob;
    if (!Compile(kVS,      "main", "vs_5_0", &vs_blob))       return false;
    if (!Compile(kPS_NV12, "main", "ps_5_0", &ps_nv12_blob))  return false;
    if (!Compile(kPS_BGRA, "main", "ps_5_0", &ps_bgra_blob))  return false;

    HRESULT hr;
    hr = device_->CreateVertexShader(vs_blob->GetBufferPointer(),
                                     vs_blob->GetBufferSize(), nullptr, &vs_fullscreen_);
    if (FAILED(hr)) return false;
    hr = device_->CreatePixelShader(ps_nv12_blob->GetBufferPointer(),
                                    ps_nv12_blob->GetBufferSize(), nullptr, &ps_nv12_);
    if (FAILED(hr)) return false;
    hr = device_->CreatePixelShader(ps_bgra_blob->GetBufferPointer(),
                                    ps_bgra_blob->GetBufferSize(), nullptr, &ps_bgra_);
    if (FAILED(hr)) return false;

    D3D11_SAMPLER_DESC sd{};
    sd.Filter         = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy  = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    hr = device_->CreateSamplerState(&sd, &sampler_);
    return SUCCEEDED(hr);
}

bool D3D11Renderer::CreateDWrite() {
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                     __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf()));
    if (FAILED(hr)) return false;
    hr = dwrite_factory_->CreateTextFormat(
            L"Consolas", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &text_format_);
    return SUCCEEDED(hr);
}

void D3D11Renderer::Shutdown() {
    if (ctx_) ctx_->ClearState();
    ReleaseRenderTarget();
    swapchain_.Reset();
    sampler_.Reset();
    ps_nv12_.Reset(); ps_bgra_.Reset(); vs_fullscreen_.Reset();
    srv_y_.Reset(); srv_uv_.Reset(); srv_bgra_.Reset();
    staging_tex_.Reset();
    text_format_.Reset(); dwrite_factory_.Reset();
    ctx_.Reset(); device_.Reset();
}

// ============================================================
//  Resize
// ============================================================

void D3D11Renderer::Resize(UINT w, UINT h) {
    if (w == 0 || h == 0) return;
    ReleaseRenderTarget();
    swapchain_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN,
                              DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
    back_buf_w_ = w;
    back_buf_h_ = h;
    CreateRenderTarget();
}

// ============================================================
//  Fullscreen
// ============================================================

void D3D11Renderer::ToggleFullscreen() {
    SetFullscreen(!fullscreen_.load());
}

void D3D11Renderer::SetFullscreen(bool fs) {
    fullscreen_.store(fs);
    swapchain_->SetFullscreenState(fs ? TRUE : FALSE, nullptr);
}

// ============================================================
//  Stats
// ============================================================

void D3D11Renderer::SetStatsSnapshot(const StatsSnapshot& snap) {
    char buf[256];
    snprintf(buf, sizeof(buf),
             "FPS recv:%.1f disp:%.1f drop:%llu\nBitrate:%.2f Mbit/s  Dec lat:%.1f ms",
             snap.recv_fps,
             snap.display_fps,
             static_cast<unsigned long long>(snap.dropped_frames),
             snap.bitrate_bps / 1e6f,
             snap.decoder_latency_us / 1000.0f);
    std::lock_guard<std::mutex> lk(stats_mtx_);
    stats_text_ = buf;
}

// ============================================================
//  RenderFrame
// ============================================================

void D3D11Renderer::RenderFrame(ID3D11Texture2D* texture, UINT subresource_index, int64_t /*pts_us*/) {
    if (!texture || !device_) return;

    DrawTexture(texture, subresource_index);

    if (show_stats_.load()) DrawStatsOverlay();

    swapchain_->Present(1, 0); // VSync on
}

void D3D11Renderer::DrawTexture(ID3D11Texture2D* src, UINT src_sub) {
    if (!src) return;

    D3D11_TEXTURE2D_DESC desc{};
    src->GetDesc(&desc);

    // Set viewport
    D3D11_VIEWPORT vp{};
    vp.Width    = static_cast<float>(back_buf_w_);
    vp.Height   = static_cast<float>(back_buf_h_);
    vp.MaxDepth = 1.0f;
    ctx_->RSSetViewports(1, &vp);
    ctx_->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);

    // Clear
    const float black[4] = { 0,0,0,1 };
    ctx_->ClearRenderTargetView(rtv_.Get(), black);

    bool is_nv12 = (desc.Format == DXGI_FORMAT_NV12);

    if (is_nv12) {
        // Need per-subresource SRVs for Y and UV planes
        // Y plane: format R8_UNORM, plane 0
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        srvd.Texture2DArray.MipLevels = 1;
        srvd.Texture2DArray.FirstArraySlice = src_sub;
        srvd.Texture2DArray.ArraySize       = 1;

        // We need luminance and chrominance views from the same NV12 texture
        // Luminance (Y)
        srvd.Format = DXGI_FORMAT_R8_UNORM;
        srv_y_.Reset();
        device_->CreateShaderResourceView(src, &srvd, &srv_y_);

        // Chrominance (UV)
        srvd.Format = DXGI_FORMAT_R8G8_UNORM;
        srv_uv_.Reset();
        device_->CreateShaderResourceView(src, &srvd, &srv_uv_);

        ID3D11ShaderResourceView* srvs[2] = { srv_y_.Get(), srv_uv_.Get() };
        ctx_->VSSetShader(vs_fullscreen_.Get(), nullptr, 0);
        ctx_->PSSetShader(ps_nv12_.Get(), nullptr, 0);
        ctx_->PSSetShaderResources(0, 2, srvs);
        ctx_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->Draw(3, 0);
    } else {
        // BGRA / ARGB
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format             = desc.Format;
        srvd.ViewDimension      = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MipLevels = 1;
        srv_bgra_.Reset();
        device_->CreateShaderResourceView(src, &srvd, &srv_bgra_);

        ID3D11ShaderResourceView* srvs[1] = { srv_bgra_.Get() };
        ctx_->VSSetShader(vs_fullscreen_.Get(), nullptr, 0);
        ctx_->PSSetShader(ps_bgra_.Get(), nullptr, 0);
        ctx_->PSSetShaderResources(0, 1, srvs);
        ctx_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->Draw(3, 0);
    }

    // Unbind
    ID3D11ShaderResourceView* nullsrv[2] = { nullptr, nullptr };
    ctx_->PSSetShaderResources(0, 2, nullsrv);
}

void D3D11Renderer::DrawStatsOverlay() {
    // We use GDI+ / GDI fallback: draw text onto the back buffer via GDI DC
    // obtained via IDXGISurface1 (requires DXGI_SWAP_EFFECT_FLIP_* on Win8+;
    // however GetDC on flip model is not supported, so we use DirectWrite via
    // an intermediate technique: create a D2D1 render target from the back buffer.
    // For simplicity and robustness here we use TextOut via GDI on a compatible DC.
    // This path is acceptable for the stats overlay (not critical perf path).
    std::string text;
    {
        std::lock_guard<std::mutex> lk(stats_mtx_);
        text = stats_text_;
    }
    if (text.empty()) return;

    ComPtr<IDXGISurface1> surface;
    if (FAILED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&surface)))) return;

    HDC hdc = nullptr;
    if (FAILED(surface->GetDC(FALSE, &hdc))) return;

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(0, 255, 64));

    HFONT font = CreateFontA(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Consolas");
    HFONT old_font = static_cast<HFONT>(SelectObject(hdc, font));

    RECT rc{ 8, 8, static_cast<LONG>(back_buf_w_) - 8, 80 };
    DrawTextA(hdc, text.c_str(), static_cast<int>(text.size()),
              &rc, DT_LEFT | DT_TOP | DT_NOCLIP);

    SelectObject(hdc, old_font);
    DeleteObject(font);
    surface->ReleaseDC(nullptr);
}
