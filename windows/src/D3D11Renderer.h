#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <dxgi1_6.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <atomic>
#include <mutex>
#include <string>
#include <functional>

using Microsoft::WRL::ComPtr;

struct StatsSnapshot;

// ============================================================
//  NV12→BGRA conversion + VSync rendering
// ============================================================
class D3D11Renderer {
public:
    D3D11Renderer();
    ~D3D11Renderer();

    // Initialize D3D11 for the given HWND
    bool Initialize(HWND hwnd);
    void Shutdown();

    // Render a decoded frame; texture may be NV12 or BGRA
    // subresource_index is used for decoder texture arrays
    void RenderFrame(ID3D11Texture2D* texture, UINT subresource_index, int64_t pts_us);

    // Toggle fullscreen
    void ToggleFullscreen();
    void SetFullscreen(bool fs);

    // Resize swap chain (call from WM_SIZE)
    void Resize(UINT width, UINT height);

    // Show stats overlay
    void SetStatsSnapshot(const StatsSnapshot& snap);
    void SetShowStats(bool show) { show_stats_.store(show); }

    ID3D11Device* GetDevice() const { return device_.Get(); }

    bool IsFullscreen() const { return fullscreen_.load(); }

private:
    bool CreateDeviceAndSwapChain(HWND hwnd);
    bool CreateRenderTarget();
    bool CreateNV12Shader();
    bool CreateDWrite();
    void ReleaseRenderTarget();

    // Convert NV12 (or sub-resource) → staging BGRA, then render via full-screen quad
    void DrawTexture(ID3D11Texture2D* src, UINT src_sub);
    void DrawStatsOverlay();

    HWND                            hwnd_{ nullptr };

    ComPtr<ID3D11Device>            device_;
    ComPtr<ID3D11DeviceContext>     ctx_;
    ComPtr<IDXGISwapChain1>         swapchain_;
    ComPtr<ID3D11RenderTargetView>  rtv_;

    // NV12 conversion
    ComPtr<ID3D11PixelShader>       ps_nv12_;
    ComPtr<ID3D11PixelShader>       ps_bgra_;
    ComPtr<ID3D11VertexShader>      vs_fullscreen_;
    ComPtr<ID3D11SamplerState>      sampler_;

    // Shader resource views for Y and UV planes
    ComPtr<ID3D11ShaderResourceView> srv_y_;
    ComPtr<ID3D11ShaderResourceView> srv_uv_;
    ComPtr<ID3D11ShaderResourceView> srv_bgra_;

    // Staging texture for CPU-read-back / conversion path when needed
    ComPtr<ID3D11Texture2D>         staging_tex_;
    UINT                            staging_w_{ 0 };
    UINT                            staging_h_{ 0 };
    DXGI_FORMAT                     staging_fmt_{ DXGI_FORMAT_UNKNOWN };

    // DirectWrite
    ComPtr<IDWriteFactory>          dwrite_factory_;
    ComPtr<IDWriteTextFormat>       text_format_;

    std::atomic<bool>               fullscreen_{ false };
    std::atomic<bool>               show_stats_{ true };
    std::mutex                      stats_mtx_;
    std::string                     stats_text_;

    UINT                            back_buf_w_{ 0 };
    UINT                            back_buf_h_{ 0 };
};
