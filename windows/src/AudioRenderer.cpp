#include "AudioRenderer.h"
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")

#include <functiondiscoverykeys_devpkey.h>
#include <cstring>
#include <cmath>
#include <cassert>
#include <algorithm>

using namespace std::chrono_literals;

// ============================================================
//  Constructor / Destructor
// ============================================================

AudioRenderer::AudioRenderer() {
    // 100ms ring buffer: 48000 * 2ch * 100ms = 9600 stereo frames = 19200 floats
    ring_capacity_ = static_cast<size_t>(kSampleRate * kChannels * kRingMs / 1000.0 + 0.5);
    ring_.resize(ring_capacity_ * 2, 0.0f); // extra headroom
    ring_capacity_ = ring_.size();
}

AudioRenderer::~AudioRenderer() { Shutdown(); }

// ============================================================
//  Initialize
// ============================================================

bool AudioRenderer::Initialize() {
    if (running_.load()) return true;

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                  CLSCTX_ALL, IID_PPV_ARGS(&enumerator_));
    if (FAILED(hr)) return false;

    hr = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device_);
    if (FAILED(hr)) return false;

    // Try exclusive mode first, then shared
    if (!TryExclusive()) {
        if (!TryShared()) return false;
    }

    running_.store(true);
    render_thread_ = std::thread(&AudioRenderer::RenderLoop, this);
    return true;
}

bool AudioRenderer::TryExclusive() {
    ComPtr<IAudioClient> ac;
    HRESULT hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    if (FAILED(hr)) return false;

    // Build WAVEFORMATEXTENSIBLE for float32 stereo 48kHz
    WAVEFORMATEXTENSIBLE wfex{};
    wfex.Format.wFormatTag          = WAVE_FORMAT_EXTENSIBLE;
    wfex.Format.nChannels           = kChannels;
    wfex.Format.nSamplesPerSec      = kSampleRate;
    wfex.Format.wBitsPerSample      = 32;
    wfex.Format.nBlockAlign         = kChannels * sizeof(float);
    wfex.Format.nAvgBytesPerSec     = kSampleRate * wfex.Format.nBlockAlign;
    wfex.Format.cbSize              = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfex.Samples.wValidBitsPerSample = 32;
    wfex.dwChannelMask              = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    wfex.SubFormat                  = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

    // Check if format is supported in exclusive mode
    WAVEFORMATEX* closest = nullptr;
    hr = ac->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
                               &wfex.Format, nullptr);
    if (FAILED(hr)) return false;

    // 10ms buffer in exclusive mode
    REFERENCE_TIME req_duration = 100000LL; // 100000 * 100ns = 10ms
    REFERENCE_TIME def_period = 0, min_period = 0;
    ac->GetDevicePeriod(&def_period, &min_period);
    req_duration = max(req_duration, min_period);

    hr = ac->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE,
                        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                        req_duration, req_duration,
                        &wfex.Format, nullptr);
    if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
        // Re-query and retry with aligned size
        UINT32 num_frames = 0;
        ac->GetBufferSize(&num_frames);
        req_duration = static_cast<REFERENCE_TIME>(
            10000.0 * 1000 * num_frames / kSampleRate + 0.5);
        hr = ac->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE,
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            req_duration, req_duration,
                            &wfex.Format, nullptr);
    }
    if (FAILED(hr)) return false;

    hr = ac->GetService(IID_PPV_ARGS(&render_client_));
    if (FAILED(hr)) return false;

    ac->GetBufferSize(&buffer_frames_);
    mix_format_   = wfex;
    audio_client_ = ac;
    exclusive_.store(true);
    return true;
}

bool AudioRenderer::TryShared() {
    ComPtr<IAudioClient> ac;
    HRESULT hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &ac);
    if (FAILED(hr)) return false;

    WAVEFORMATEX* pwfx = nullptr;
    hr = ac->GetMixFormat(&pwfx);
    if (FAILED(hr)) return false;

    // We want 48kHz float stereo – try to force it
    WAVEFORMATEXTENSIBLE wfex{};
    wfex.Format.wFormatTag          = WAVE_FORMAT_EXTENSIBLE;
    wfex.Format.nChannels           = kChannels;
    wfex.Format.nSamplesPerSec      = kSampleRate;
    wfex.Format.wBitsPerSample      = 32;
    wfex.Format.nBlockAlign         = kChannels * sizeof(float);
    wfex.Format.nAvgBytesPerSec     = kSampleRate * wfex.Format.nBlockAlign;
    wfex.Format.cbSize              = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfex.Samples.wValidBitsPerSample = 32;
    wfex.dwChannelMask              = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    wfex.SubFormat                  = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    CoTaskMemFree(pwfx);

    REFERENCE_TIME def_period = 0, min_period = 0;
    ac->GetDevicePeriod(&def_period, &min_period);

    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, 0,
                        def_period, 0, &wfex.Format, nullptr);
    if (FAILED(hr)) return false;

    hr = ac->GetService(IID_PPV_ARGS(&render_client_));
    if (FAILED(hr)) return false;

    ac->GetBufferSize(&buffer_frames_);
    mix_format_   = wfex;
    audio_client_ = ac;
    exclusive_.store(false);
    return true;
}

void AudioRenderer::Shutdown() {
    running_.store(false);
    if (render_thread_.joinable()) render_thread_.join();
    if (audio_client_) audio_client_->Stop();
    render_client_.Reset();
    audio_client_.Reset();
    device_.Reset();
    enumerator_.Reset();
}

// ============================================================
//  Ring buffer
// ============================================================

bool AudioRenderer::RingPush(const float* src, size_t samples) {
    std::lock_guard<std::mutex> lk(ring_mtx_);
    size_t avail = ring_capacity_ - ((ring_head_ - ring_tail_) % ring_capacity_);
    if (samples > avail) return false; // overflow – drop
    for (size_t i = 0; i < samples; ++i) {
        ring_[ring_head_ % ring_capacity_] = src[i];
        ++ring_head_;
    }
    return true;
}

size_t AudioRenderer::RingPop(float* dst, size_t samples) {
    std::lock_guard<std::mutex> lk(ring_mtx_);
    size_t avail = (ring_head_ - ring_tail_) % (ring_capacity_ + 1);
    // Fix: compute properly
    size_t stored = (ring_head_ >= ring_tail_)
                  ? (ring_head_ - ring_tail_)
                  : (ring_capacity_ - ring_tail_ + ring_head_);
    size_t n = std::min(stored, samples);
    for (size_t i = 0; i < n; ++i) {
        dst[i] = ring_[ring_tail_ % ring_capacity_];
        ++ring_tail_;
    }
    if (n < samples)
        std::memset(dst + n, 0, (samples - n) * sizeof(float));
    return n;
    (void)avail;
}

// ============================================================
//  WritePcm
// ============================================================

void AudioRenderer::WritePcm(const float* samples, size_t frames) {
    if (!running_.load()) return;
    // A/V sync: if audio is running far ahead, drop some frames; if behind, pad
    int64_t offset = av_offset_us_.load();
    if (offset > kSyncThresholdUs) {
        // Audio is ahead: slow down by dropping ~5% of samples
        size_t drop = static_cast<size_t>(frames * kMaxSpeedAdjust);
        frames -= drop;
    } else if (offset < -kSyncThresholdUs) {
        // Audio is behind: speed up – just push all frames (we'll play back faster effectively)
        // We could duplicate but simplest is to just not drop
    }
    RingPush(samples, frames * kChannels);
}

// ============================================================
//  RenderLoop
// ============================================================

void AudioRenderer::RenderLoop() {
    // Boost thread priority
    DWORD task_index = 0;
    HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_index);

    audio_client_->Start();

    static thread_local std::vector<float> tmp;

    while (running_.load()) {
        UINT32 padding = 0;
        if (!exclusive_.load()) {
            audio_client_->GetCurrentPadding(&padding);
        }
        UINT32 frames_available = buffer_frames_ - padding;
        if (frames_available == 0) {
            std::this_thread::sleep_for(1ms);
            continue;
        }

        BYTE* buf = nullptr;
        HRESULT hr = render_client_->GetBuffer(frames_available, &buf);
        if (FAILED(hr)) { std::this_thread::sleep_for(1ms); continue; }

        tmp.resize(frames_available * kChannels);
        RingPop(tmp.data(), frames_available * kChannels);
        std::memcpy(buf, tmp.data(), frames_available * kChannels * sizeof(float));

        render_client_->ReleaseBuffer(frames_available, 0);

        // In exclusive mode, sleep for the buffer duration
        if (exclusive_.load()) {
            double sleep_ms = static_cast<double>(frames_available) / kSampleRate * 1000.0 * 0.9;
            std::this_thread::sleep_for(
                std::chrono::microseconds(static_cast<int64_t>(sleep_ms * 1000)));
        } else {
            std::this_thread::sleep_for(1ms);
        }
    }

    if (task) AvRevertMmThreadCharacteristics(task);
}
