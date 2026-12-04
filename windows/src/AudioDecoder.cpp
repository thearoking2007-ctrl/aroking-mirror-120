#include "AudioDecoder.h"
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mf.lib")

#include <mfapi.h>
#include <cstring>
#include <cassert>

// ============================================================
//  Constructor / Destructor
// ============================================================

AudioDecoder::AudioDecoder()  = default;
AudioDecoder::~AudioDecoder() { Shutdown(); }

// ============================================================
//  Initialize
// ============================================================

bool AudioDecoder::Initialize() {
    if (initialized_.load()) return true;

    // Enumerate AAC decoders
    MFT_REGISTER_TYPE_INFO input_info{ MFMediaType_Audio, MFAudioFormat_AAC };
    UINT32 flags = MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER;

    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_AUDIO_DECODER, flags,
                            &input_info, nullptr, &activates, &count);
    if (FAILED(hr) || count == 0) {
        if (activates) CoTaskMemFree(activates);
        return false;
    }

    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IMFTransform> dec;
        hr = activates[i]->ActivateObject(IID_PPV_ARGS(&dec));
        if (FAILED(hr)) continue;

        // Get stream IDs
        DWORD in_count = 0, out_count = 0;
        dec->GetStreamCount(&in_count, &out_count);
        DWORD in_id = 0, out_id = 0;
        if (in_count > 0) {
            std::vector<DWORD> in_ids(in_count), out_ids(out_count);
            if (FAILED(dec->GetStreamIDs(in_count, in_ids.data(),
                                          out_count, out_ids.data()))) {
                in_id = out_id = 0;
            } else {
                in_id  = in_ids[0];
                out_id = out_ids[0];
            }
        }

        // Build AAC input media type
        // The HEAACWAVEINFO structure is used as the user data
        // For raw AAC-LC: AudioSpecificConfig in the extra data
        ComPtr<IMFMediaType> in_type;
        MFCreateMediaType(&in_type);
        in_type->SetGUID(MF_MT_MAJOR_TYPE,            MFMediaType_Audio);
        in_type->SetGUID(MF_MT_SUBTYPE,               MFAudioFormat_AAC);
        in_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSampleRate);
        in_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,  kChannels);
        in_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        in_type->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29); // AAC-LC
        in_type->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE,    0); // Raw AAC

        // AudioSpecificConfig for AAC-LC 48kHz stereo:
        // Object type = 2 (AAC-LC), freq index = 3 (48000), channels = 2
        // Bits: 00010 011 0010 000
        //   => 0x1190 as 16-bit big-endian
        static const UINT8 asc[2] = { 0x11, 0x90 };
        // Wrapped in HEAACWAVEINFO
        struct HEAACWAVEINFO {
            WAVEFORMATEX  wfx;
            WORD          wPayloadType;
            WORD          wAudioProfileLevelIndication;
            WORD          wStructType;
            WORD          wReserved1;
            DWORD         dwReserved2;
        };
        HEAACWAVEINFO heaac{};
        heaac.wfx.wFormatTag      = 0x1610; // WAVE_FORMAT_MPEG_HEAAC
        heaac.wfx.nChannels       = static_cast<WORD>(kChannels);
        heaac.wfx.nSamplesPerSec  = kSampleRate;
        heaac.wfx.wBitsPerSample  = 16;
        heaac.wfx.cbSize          = sizeof(HEAACWAVEINFO) - sizeof(WAVEFORMATEX)
                                    + sizeof(asc);
        heaac.wPayloadType        = 0; // raw AAC
        heaac.wAudioProfileLevelIndication = 0x29;

        // Build complete blob: HEAACWAVEINFO + ASC
        std::vector<BYTE> user_data(sizeof(HEAACWAVEINFO) + sizeof(asc));
        std::memcpy(user_data.data(), &heaac, sizeof(HEAACWAVEINFO));
        std::memcpy(user_data.data() + sizeof(HEAACWAVEINFO), asc, sizeof(asc));
        in_type->SetBlob(MF_MT_USER_DATA,
                         user_data.data(), static_cast<UINT32>(user_data.size()));

        hr = dec->SetInputType(in_id, in_type.Get(), 0);
        if (FAILED(hr)) { activates[i]->ShutdownObject(); continue; }

        // Output: PCM float 32-bit stereo 48kHz
        ComPtr<IMFMediaType> out_type;
        MFCreateMediaType(&out_type);
        out_type->SetGUID(MF_MT_MAJOR_TYPE,            MFMediaType_Audio);
        out_type->SetGUID(MF_MT_SUBTYPE,               MFAudioFormat_Float);
        out_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSampleRate);
        out_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,  kChannels);
        out_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
        out_type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,
                            kChannels * sizeof(float));
        out_type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                            kSampleRate * kChannels * sizeof(float));

        hr = dec->SetOutputType(out_id, out_type.Get(), 0);
        if (FAILED(hr)) { activates[i]->ShutdownObject(); continue; }

        in_stream_id_  = in_id;
        out_stream_id_ = out_id;
        decoder_        = dec;

        for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
        CoTaskMemFree(activates);

        decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        initialized_.store(true);
        return true;
    }

    for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
    CoTaskMemFree(activates);
    return false;
}

void AudioDecoder::Shutdown() {
    if (!initialized_.load()) return;
    initialized_.store(false);
    if (decoder_) {
        decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        decoder_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        decoder_.Reset();
    }
}

void AudioDecoder::SetPcmCallback(PcmCallback cb) {
    std::lock_guard<std::mutex> lk(cb_mtx_);
    pcm_cb_ = std::move(cb);
}

// ============================================================
//  SubmitPacket
// ============================================================

void AudioDecoder::SubmitPacket(const uint8_t* data, size_t size, int64_t pts_us) {
    if (!initialized_.load() || !decoder_ || !data || size == 0) return;
    if (SendInputSample(data, size, pts_us)) DrainOutputs();
}

bool AudioDecoder::SendInputSample(const uint8_t* data, size_t size, int64_t pts_us) {
    ComPtr<IMFSample>      sample;
    ComPtr<IMFMediaBuffer> buffer;
    MFCreateSample(&sample);
    MFCreateMemoryBuffer(static_cast<DWORD>(size), &buffer);

    BYTE* dst = nullptr;
    buffer->Lock(&dst, nullptr, nullptr);
    std::memcpy(dst, data, size);
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(size));
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(pts_us * 10);

    HRESULT hr = decoder_->ProcessInput(in_stream_id_, sample.Get(), 0);
    return SUCCEEDED(hr) || hr == MF_E_NOTACCEPTING;
}

void AudioDecoder::DrainOutputs() {
    if (!decoder_) return;

    for (;;) {
        MFT_OUTPUT_STREAM_INFO stream_info{};
        decoder_->GetOutputStreamInfo(out_stream_id_, &stream_info);

        bool dec_alloc = (stream_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;

        MFT_OUTPUT_DATA_BUFFER output{};
        output.dwStreamID = out_stream_id_;

        ComPtr<IMFSample>      out_sample;
        ComPtr<IMFMediaBuffer> out_buffer;
        if (!dec_alloc) {
            DWORD buf_size = stream_info.cbSize ? stream_info.cbSize
                           : static_cast<DWORD>(kSampleRate * kChannels * sizeof(float) / 10);
            MFCreateSample(&out_sample);
            MFCreateMemoryBuffer(buf_size, &out_buffer);
            out_sample->AddBuffer(out_buffer.Get());
            output.pSample = out_sample.Get();
        }

        DWORD status = 0;
        HRESULT hr = decoder_->ProcessOutput(0, 1, &output, &status);

        if (output.pEvents) { output.pEvents->Release(); output.pEvents = nullptr; }

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) break;
        if (FAILED(hr)) break;

        IMFSample* result = dec_alloc ? output.pSample : out_sample.Get();
        if (!result) break;

        LONGLONG sample_time = 0;
        result->GetSampleTime(&sample_time);
        int64_t pts_us = sample_time / 10;

        ComPtr<IMFMediaBuffer> mb;
        BYTE* pcm_data = nullptr;
        DWORD current_len = 0;
        if (SUCCEEDED(result->ConvertToContiguousBuffer(&mb)) &&
            SUCCEEDED(mb->Lock(&pcm_data, nullptr, &current_len))) {
            size_t frames = current_len / (kChannels * sizeof(float));
            PcmCallback cb;
            {
                std::lock_guard<std::mutex> lk(cb_mtx_);
                cb = pcm_cb_;
            }
            if (cb && frames > 0)
                cb(reinterpret_cast<const float*>(pcm_data), frames, pts_us);
            mb->Unlock();
        }

        if (dec_alloc && output.pSample) {
            output.pSample->Release();
            output.pSample = nullptr;
        }
    }
}
