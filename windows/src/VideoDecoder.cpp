#include "VideoDecoder.h"
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#include <mfapi.h>
#include <mferror.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cassert>
#include <cstring>

// ============================================================
//  Constructor / Destructor
// ============================================================

VideoDecoder::VideoDecoder() = default;
VideoDecoder::~VideoDecoder() { Shutdown(); }

// ============================================================
//  Initialize
// ============================================================

bool VideoDecoder::Initialize(ID3D11Device* d3d_device) {
    if (initialized_.load()) return true;

    if (d3d_device) {
        d3d_device_ = d3d_device;
        // Create DXGI device manager
        HRESULT hr = MFCreateDXGIDeviceManager(&reset_token_, &dxgi_mgr_);
        if (FAILED(hr)) { d3d_device_.Reset(); }
        else {
            hr = dxgi_mgr_->ResetDevice(d3d_device_, reset_token_);
            if (FAILED(hr)) { dxgi_mgr_.Reset(); d3d_device_.Reset(); }
        }
    }

    // Try H.265 first, fall back to H.264
    if (!TryCreateDecoder(MFVideoFormat_HEVC, d3d_device_)) {
        if (!TryCreateDecoder(MFVideoFormat_H264, d3d_device_)) {
            return false;
        }
    }

    ConfigureLowLatency();
    initialized_.store(true);
    return true;
}

bool VideoDecoder::TryCreateDecoder(const GUID& subtype, ID3D11Device* dev) {
    // Enumerate MFTs for this subtype
    MFT_REGISTER_TYPE_INFO input_info{ MFMediaType_Video, subtype };
    UINT32 flags = MFT_ENUM_FLAG_SYNCMFT |
                   MFT_ENUM_FLAG_ASYNCMFT |
                   MFT_ENUM_FLAG_HARDWARE |
                   MFT_ENUM_FLAG_SORTANDFILTER;

    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, flags,
                            &input_info, nullptr, &activates, &count);
    if (FAILED(hr) || count == 0) {
        if (activates) CoTaskMemFree(activates);
        return false;
    }

    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IMFTransform> dec;
        hr = activates[i]->ActivateObject(IID_PPV_ARGS(&dec));
        if (FAILED(hr)) continue;

        // Provide D3D11 device manager
        if (dev && dxgi_mgr_) {
            ComPtr<IMFAttributes> attrs;
            if (SUCCEEDED(dec->GetAttributes(&attrs))) {
                attrs->SetUINT32(MF_SA_D3D11_AWARE, TRUE);
            }
            dec->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                reinterpret_cast<ULONG_PTR>(dxgi_mgr_.Get()));
        }

        // Set input media type
        ComPtr<IMFMediaType> input_type;
        MFCreateMediaType(&input_type);
        input_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        input_type->SetGUID(MF_MT_SUBTYPE,    subtype);
        // Frame size hints (will be overridden by bitstream header)
        MFSetAttributeSize(input_type.Get(), MF_MT_FRAME_SIZE, 1920, 1080);

        // Find valid stream IDs
        DWORD in_id = 0, out_id = 0;
        DWORD in_count = 0, out_count = 0;
        dec->GetStreamCount(&in_count, &out_count);
        if (in_count > 0) {
            std::vector<DWORD> in_ids(in_count), out_ids(out_count);
            if (FAILED(dec->GetStreamIDs(in_count, in_ids.data(),
                                          out_count, out_ids.data()))) {
                in_id  = 0;
                out_id = 0;
            } else {
                in_id  = in_ids[0];
                out_id = out_ids[0];
            }
        }
        in_stream_id_  = in_id;
        out_stream_id_ = out_id;

        hr = dec->SetInputType(in_id, input_type.Get(), 0);
        if (FAILED(hr)) { activates[i]->ShutdownObject(); continue; }

        // Set output to NV12
        ComPtr<IMFMediaType> output_type;
        MFCreateMediaType(&output_type);
        output_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        output_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        hr = dec->SetOutputType(out_id, output_type.Get(), 0);
        if (FAILED(hr)) {
            // Try BGRA
            output_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_ARGB32);
            hr = dec->SetOutputType(out_id, output_type.Get(), 0);
        }
        if (FAILED(hr)) { activates[i]->ShutdownObject(); continue; }

        // Check hardware
        ComPtr<IMFAttributes> dec_attrs;
        if (SUCCEEDED(dec->GetAttributes(&dec_attrs))) {
            UINT32 d3d_aware = 0;
            dec_attrs->GetUINT32(MF_SA_D3D11_AWARE, &d3d_aware);
            hw_accel_.store(d3d_aware != 0 && dev != nullptr);
        }

        decoder_        = dec;
        for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
        CoTaskMemFree(activates);
        return true;
    }

    for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
    CoTaskMemFree(activates);
    return false;
}

void VideoDecoder::ConfigureLowLatency() {
    if (!decoder_) return;
    ComPtr<IMFAttributes> attrs;
    if (SUCCEEDED(decoder_->GetAttributes(&attrs))) {
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
        // Limit output queue to 1 frame
        attrs->SetUINT32(MF_SA_MINIMUM_OUTPUT_SAMPLE_COUNT, 1);
    }
    decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
}

void VideoDecoder::Shutdown() {
    if (!initialized_.load()) return;
    initialized_.store(false);
    if (decoder_) {
        decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        decoder_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        decoder_.Reset();
    }
    dxgi_mgr_.Reset();
    d3d_device_.Reset();
}

// ============================================================
//  Callback
// ============================================================

void VideoDecoder::SetFrameCallback(VideoFrameCallback cb) {
    std::lock_guard<std::mutex> lk(cb_mtx_);
    frame_cb_ = std::move(cb);
}

// ============================================================
//  SubmitPacket
// ============================================================

void VideoDecoder::SubmitPacket(const uint8_t* data, size_t size, int64_t pts_us) {
    if (!initialized_.load() || !decoder_ || !data || size == 0) return;
    if (SendInputSample(data, size, pts_us)) DrainOutputs();
}

bool VideoDecoder::SendInputSample(const uint8_t* data, size_t size, int64_t pts_us) {
    ComPtr<IMFSample>      sample;
    ComPtr<IMFMediaBuffer> buffer;

    HRESULT hr = MFCreateSample(&sample);
    if (FAILED(hr)) return false;

    hr = MFCreateMemoryBuffer(static_cast<DWORD>(size), &buffer);
    if (FAILED(hr)) return false;

    BYTE* dst = nullptr;
    buffer->Lock(&dst, nullptr, nullptr);
    std::memcpy(dst, data, size);
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(size));

    sample->AddBuffer(buffer.Get());

    // PTS in 100-ns units
    sample->SetSampleTime(pts_us * 10);
    sample->SetSampleDuration(166667); // ~1/60s in 100-ns

    hr = decoder_->ProcessInput(in_stream_id_, sample.Get(), 0);
    return SUCCEEDED(hr) || hr == MF_E_NOTACCEPTING;
}

void VideoDecoder::DrainOutputs() {
    if (!decoder_) return;

    for (;;) {
        // Query output stream info
        MFT_OUTPUT_STREAM_INFO stream_info{};
        decoder_->GetOutputStreamInfo(out_stream_id_, &stream_info);

        bool decoder_allocates =
            (stream_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;

        MFT_OUTPUT_DATA_BUFFER output{};
        output.dwStreamID = out_stream_id_;

        ComPtr<IMFSample>      out_sample;
        ComPtr<IMFMediaBuffer> out_buffer;

        if (!decoder_allocates) {
            MFCreateSample(&out_sample);
            MFCreateMemoryBuffer(stream_info.cbSize, &out_buffer);
            out_sample->AddBuffer(out_buffer.Get());
            output.pSample = out_sample.Get();
        }

        DWORD status = 0;
        HRESULT hr = decoder_->ProcessOutput(0, 1, &output, &status);

        if (output.pEvents) { output.pEvents->Release(); output.pEvents = nullptr; }

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) break;
        if (FAILED(hr)) break;

        // We have an output sample
        IMFSample* result = decoder_allocates ? output.pSample : out_sample.Get();
        if (!result) break;

        // Extract D3D11 texture if available
        LONGLONG sample_time = 0;
        result->GetSampleTime(&sample_time);
        int64_t pts_us = sample_time / 10;

        ComPtr<IMFMediaBuffer> mb;
        if (SUCCEEDED(result->GetBufferByIndex(0, &mb))) {
            ComPtr<IMFDXGIBuffer> dxgi_buf;
            if (SUCCEEDED(mb.As(&dxgi_buf))) {
                ComPtr<ID3D11Texture2D> tex;
                UINT subidx = 0;
                dxgi_buf->GetSubresourceIndex(&subidx);
                if (SUCCEEDED(dxgi_buf->GetResource(IID_PPV_ARGS(&tex)))) {
                    VideoFrame frame;
                    frame.texture          = tex;
                    frame.pts_us           = pts_us;
                    frame.subresource_index = subidx;

                    VideoFrameCallback cb;
                    {
                        std::lock_guard<std::mutex> lk(cb_mtx_);
                        cb = frame_cb_;
                    }
                    if (cb) cb(frame);
                }
            }
        }

        if (decoder_allocates && output.pSample) {
            output.pSample->Release();
            output.pSample = nullptr;
        }
    }
}
