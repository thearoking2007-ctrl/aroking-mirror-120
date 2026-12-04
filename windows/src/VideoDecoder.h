#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <wmcodecdsp.h>
#include <codecapi.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstddef>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <vector>

using Microsoft::WRL::ComPtr;

// ============================================================
//  VideoDecoder – MF H.264/H.265 with DXVA2/D3D11 HW accel
// ============================================================

struct VideoFrame {
    ComPtr<ID3D11Texture2D> texture;
    int64_t                 pts_us{ 0 };
    UINT                    subresource_index{ 0 };
};

using VideoFrameCallback = std::function<void(const VideoFrame&)>;

class VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();

    // Call once; pass nullptr for software-only decode
    bool Initialize(ID3D11Device* d3d_device);
    void Shutdown();

    // Submit NAL unit data (Annex-B, may contain one or more NAL units)
    void SubmitPacket(const uint8_t* data, size_t size, int64_t pts_us);

    void SetFrameCallback(VideoFrameCallback cb);

    bool IsHardwareAccelerated() const { return hw_accel_; }

private:
    bool TryCreateDecoder(const GUID& subtype, ID3D11Device* dev);
    void ConfigureLowLatency();
    void DrainOutputs();
    bool SendInputSample(const uint8_t* data, size_t size, int64_t pts_us);

    ComPtr<IMFTransform>        decoder_;
    ComPtr<IMFDXGIDeviceManager> dxgi_mgr_;
    ComPtr<ID3D11Device>        d3d_device_;
    UINT                        reset_token_{ 0 };

    std::atomic<bool>           hw_accel_{ false };
    std::atomic<bool>           initialized_{ false };

    VideoFrameCallback          frame_cb_;
    std::mutex                  cb_mtx_;

    // Input / output stream IDs
    DWORD in_stream_id_{ 0 };
    DWORD out_stream_id_{ 0 };
};
