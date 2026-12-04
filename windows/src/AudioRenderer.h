#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstddef>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include <chrono>

using Microsoft::WRL::ComPtr;

// ============================================================
//  AudioRenderer – WASAPI exclusive low-latency audio output
//  Input: PCM float32 stereo 48000 Hz
//  Ring buffer: 100ms
// ============================================================
class AudioRenderer {
public:
    AudioRenderer();
    ~AudioRenderer();

    bool Initialize();
    void Shutdown();

    // Write decoded PCM into the ring buffer
    void WritePcm(const float* samples, size_t frames);

    bool IsRunning() const { return running_.load(); }

    // Current A/V offset in microseconds (positive = audio ahead of video)
    void SetAvOffset(int64_t offset_us) { av_offset_us_.store(offset_us); }

private:
    bool TryExclusive();
    bool TryShared();
    void RenderLoop();

    // Ring buffer (sample-level)
    bool RingPush(const float* src, size_t frames);
    size_t RingPop(float* dst, size_t frames); // returns frames actually popped

    ComPtr<IMMDeviceEnumerator>  enumerator_;
    ComPtr<IMMDevice>            device_;
    ComPtr<IAudioClient>         audio_client_;
    ComPtr<IAudioRenderClient>   render_client_;

    WAVEFORMATEXTENSIBLE         mix_format_{};
    UINT32                       buffer_frames_{ 0 };

    std::atomic<bool>            running_{ false };
    std::atomic<bool>            exclusive_{ false };
    std::thread                  render_thread_;

    // Ring buffer storage
    std::vector<float>           ring_;
    size_t                       ring_head_{ 0 };
    size_t                       ring_tail_{ 0 };
    size_t                       ring_capacity_{ 0 };   // in float samples (not frames)
    mutable std::mutex           ring_mtx_;

    // A/V sync – adjust by rate-stretching ±5%
    std::atomic<int64_t>         av_offset_us_{ 0 };

    static constexpr int         kSampleRate       = 48000;
    static constexpr int         kChannels         = 2;
    static constexpr double      kRingMs           = 100.0;   // ring buffer duration
    static constexpr double      kMaxSpeedAdjust   = 0.05;    // ±5%
    static constexpr int64_t     kSyncThresholdUs  = 10000;   // 10ms
};
