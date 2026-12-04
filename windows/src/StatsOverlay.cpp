#include "StatsOverlay.h"
#include <chrono>
#include <cmath>
#include <algorithm>

using namespace std::chrono;

// ============================================================
//  Constructor
// ============================================================

StatsOverlay::StatsOverlay() {
    last_snap_us_ = NowUs();
}

int64_t StatsOverlay::NowUs() const {
    auto tp = steady_clock::now().time_since_epoch();
    return duration_cast<microseconds>(tp).count();
}

// ============================================================
//  Event ingestion
// ============================================================

void StatsOverlay::OnVideoPacketReceived(uint32_t seq, uint64_t /*bytes*/, int64_t /*packet_ts_us*/) {
    {
        std::lock_guard<std::mutex> lk(seq_mtx_);
        if (first_seq_) {
            first_seq_ = false;
            last_seq_  = seq;
        } else {
            uint32_t expected = last_seq_ + 1;
            if (seq != expected) {
                uint64_t gap = (seq > expected)
                    ? static_cast<uint64_t>(seq - expected)
                    : 1; // wrap or reorder – count as 1 drop
                dropped_frames_.fetch_add(gap, std::memory_order_relaxed);
            }
            last_seq_ = seq;
        }
    }
    recv_frame_count_.fetch_add(1, std::memory_order_relaxed);
}

void StatsOverlay::OnFrameDisplayed(int64_t packet_ts_us, int64_t display_ts_us) {
    display_frame_count_.fetch_add(1, std::memory_order_relaxed);
    int64_t lat = display_ts_us - packet_ts_us;
    if (lat > 0) {
        total_decoder_lat_us_.fetch_add(lat, std::memory_order_relaxed);
        decoder_lat_count_.fetch_add(1, std::memory_order_relaxed);
    }
}

void StatsOverlay::OnAudioRendered(int64_t packet_ts_us, int64_t render_ts_us) {
    int64_t lat = render_ts_us - packet_ts_us;
    if (lat > 0) {
        total_audio_lat_us_.fetch_add(lat, std::memory_order_relaxed);
        audio_lat_count_.fetch_add(1, std::memory_order_relaxed);
    }
}

void StatsOverlay::OnBytesReceived(uint64_t bytes) {
    bytes_this_second_.fetch_add(bytes, std::memory_order_relaxed);
}

// ============================================================
//  Snapshot – computed at most once per second
// ============================================================

StatsSnapshot StatsOverlay::GetSnapshot() {
    int64_t now = NowUs();
    std::lock_guard<std::mutex> lk(snap_mtx_);

    double elapsed_s = static_cast<double>(now - last_snap_us_) / 1e6;
    if (elapsed_s < 0.5) return snapshot_; // too soon

    uint64_t rc = recv_frame_count_.load(std::memory_order_acquire);
    uint64_t dc = display_frame_count_.load(std::memory_order_acquire);
    uint64_t bytes = bytes_this_second_.exchange(0, std::memory_order_acq_rel);

    snapshot_.recv_fps    = static_cast<float>((rc - last_recv_count_) / elapsed_s);
    snapshot_.display_fps = static_cast<float>((dc - last_disp_count_) / elapsed_s);
    snapshot_.dropped_frames = dropped_frames_.load(std::memory_order_acquire);
    snapshot_.bitrate_bps    = static_cast<double>(bytes * 8) / elapsed_s;

    uint64_t dlc = decoder_lat_count_.exchange(0, std::memory_order_acq_rel);
    int64_t  dlt = total_decoder_lat_us_.exchange(0, std::memory_order_acq_rel);
    snapshot_.decoder_latency_us = dlc > 0
        ? static_cast<double>(dlt) / static_cast<double>(dlc)
        : 0.0;

    uint64_t alc = audio_lat_count_.exchange(0, std::memory_order_acq_rel);
    int64_t  alt = total_audio_lat_us_.exchange(0, std::memory_order_acq_rel);
    snapshot_.audio_latency_us = alc > 0
        ? static_cast<double>(alt) / static_cast<double>(alc)
        : 0.0;

    last_recv_count_ = rc;
    last_disp_count_ = dc;
    last_snap_us_    = now;

    return snapshot_;
}
