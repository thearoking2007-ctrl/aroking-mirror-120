#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstddef>
#include <functional>
#include <atomic>
#include <mutex>
#include <vector>

using Microsoft::WRL::ComPtr;

// ============================================================
//  AudioDecoder – MF AAC-LC → PCM float32 stereo 48000 Hz
// ============================================================

using PcmCallback = std::function<void(const float*, size_t frames, int64_t pts_us)>;

class AudioDecoder {
public:
    AudioDecoder();
    ~AudioDecoder();

    bool Initialize();
    void Shutdown();

    // Submit raw AAC-LC frame (ADTS or raw)
    void SubmitPacket(const uint8_t* data, size_t size, int64_t pts_us);

    void SetPcmCallback(PcmCallback cb);

private:
    void DrainOutputs();
    bool SendInputSample(const uint8_t* data, size_t size, int64_t pts_us);

    ComPtr<IMFTransform> decoder_;
    std::atomic<bool>    initialized_{ false };

    PcmCallback          pcm_cb_;
    std::mutex           cb_mtx_;

    DWORD                in_stream_id_{ 0 };
    DWORD                out_stream_id_{ 0 };

    static constexpr int kSampleRate  = 48000;
    static constexpr int kChannels    = 2;
};
