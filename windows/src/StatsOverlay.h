#pragma once
#include <cstdint>
#include <cstddef>
#include <atomic>
#include <mutex>
#include <chrono>
#include <string>

// ============================================================
//  StatsOverlay – per-second statistics
// ============================================================

struct StatsSnapshot {
    float    recv_fps{ 0.0f };
    float    display_fps{ 0.0f };
    uint64_t dropped_frames{ 0 };
    double   bitrate_bps{ 0.0 };       // bits per second
    double   decoder_latency_us{ 0.0 };
    double   audio_latency_us{ 0.0 };
};

class StatsOverlay {
public:
    StatsOverlay();

    // Called when a video packet is received (before decode)
    void OnVideoPacketReceived(uint32_t seq, uint64_t bytes, int64_t packet_ts_us);

    // Called when a decoded frame is displayed
    void OnFrameDisplayed(int64_t packet_ts_us, int64_t display_ts_us);

    // Called when audio PCM is rendered
    void OnAudioRendered(int64_t packet_ts_us, int64_t render_ts_us);

    // Called when bytes are received (transport layer)
    void OnBytesReceived(uint64_t bytes);

    // Returns a snapshot; computed at most once per second
    StatsSnapshot GetSnapshot();

private:
    int64_t NowUs() const;

    // Video receive
    std::atomic<uint64_t>  recv_frame_count_{ 0 };
    std::atomic<uint64_t>  display_frame_count_{ 0 };
    std::atomic<uint64_t>  dropped_frames_{ 0 };
    uint32_t               last_seq_{ 0 };
    bool                   first_seq_{ true };
    std::mutex             seq_mtx_;

    // Bytes for bitrate
    std::atomic<uint64_t>  bytes_this_second_{ 0 };

    // Latency accumulators
    std::atomic<int64_t>   total_decoder_lat_us_{ 0 };
    std::atomic<uint64_t>  decoder_lat_count_{ 0 };
    std::atomic<int64_t>   total_audio_lat_us_{ 0 };
    std::atomic<uint64_t>  audio_lat_count_{ 0 };

    // Snapshot update
    std::mutex             snap_mtx_;
    StatsSnapshot          snapshot_{};
    int64_t                last_snap_us_{ 0 };
    uint64_t               last_recv_count_{ 0 };
    uint64_t               last_disp_count_{ 0 };
};
