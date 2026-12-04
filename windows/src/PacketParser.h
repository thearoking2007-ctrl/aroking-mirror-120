#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>
#include <deque>
#include <mutex>
#include <atomic>

// ============================================================
// AROKING MIRROR 120 — Packet Protocol Definition
// Packet layout (all big-endian):
//   MAGIC(4) | TYPE(1) | FLAGS(1) | STREAM_ID(1) | SEQ(4) |
//   TIMESTAMP_US(8) | SIZE(4) | PAYLOAD(N) | CRC16(2)
//   Header = 23 bytes, CRC16 appended after payload
// ============================================================

constexpr uint32_t ARKM_MAGIC       = 0x41524B4Du; // "ARKM"
constexpr uint8_t  PKT_TYPE_VIDEO   = 0x01;
constexpr uint8_t  PKT_TYPE_AUDIO   = 0x02;
constexpr uint8_t  PKT_TYPE_CONTROL = 0x03;
constexpr uint8_t  PKT_TYPE_STATS   = 0x04;

constexpr uint8_t  PKT_FLAG_KEYFRAME         = 0x01;
constexpr uint8_t  PKT_FLAG_LAST_IN_AU       = 0x02;
constexpr uint8_t  PKT_FLAG_HARDWARE_ENCODED = 0x04;

constexpr int      PACKET_HEADER_SIZE = 23;
constexpr int      PACKET_CRC_SIZE    = 2;
constexpr int      PACKET_MIN_SIZE    = PACKET_HEADER_SIZE + PACKET_CRC_SIZE;

#pragma pack(push, 1)
struct PacketHeader {
    uint32_t magic;         // 4
    uint8_t  type;          // 1
    uint8_t  flags;         // 1
    uint8_t  stream_id;     // 1
    uint32_t seq;           // 4 (big-endian)
    int64_t  timestamp_us;  // 8 (big-endian)
    uint32_t payload_size;  // 4 (big-endian)
                            // = 23 bytes
};
#pragma pack(pop)

struct Packet {
    PacketHeader header;
    std::vector<uint8_t> payload;
    bool valid{ false };    // CRC passed
};

// ============================================================
// PacketParser: reassembles stream bytes into Packets
// ============================================================
class PacketParser {
public:
    using PacketCallback = std::function<void(const Packet&)>;

    PacketParser() = default;
    explicit PacketParser(PacketCallback cb)
        : m_callback(std::move(cb)) {}

    void SetCallback(PacketCallback cb) {
        std::lock_guard<std::mutex> lock(m_cb_mtx);
        m_callback = std::move(cb);
    }

    // Feed raw bytes from the TCP stream
    void Feed(const uint8_t* data, size_t len);

    uint64_t TotalPackets() const { return m_total_packets.load(); }
    uint64_t CorruptPackets() const { return m_corrupt_packets.load(); }

    // CRC-CCITT (poly 0x1021, init 0xFFFF)
    static uint16_t Crc16(const uint8_t* data, size_t len);

private:
    PacketCallback m_callback;
    mutable std::mutex m_cb_mtx;

    std::vector<uint8_t> m_buf;   // Accumulation buffer

    enum class State {
        SEEK_MAGIC,
        READ_HEADER,
        READ_PAYLOAD
    } m_state = State::SEEK_MAGIC;

    PacketHeader m_hdr{};
    std::vector<uint8_t> m_payload;

    std::atomic<uint64_t> m_total_packets{ 0 };
    std::atomic<uint64_t> m_corrupt_packets{ 0 };

    void TryParse();
    bool ReadHeader();
    bool ReadPayload();
    void Dispatch();

    // Big-endian helpers
    static uint32_t BE32(const uint8_t* p) {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
               (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
    }
    static int64_t BE64(const uint8_t* p) {
        int64_t v = 0;
        for (int i = 0; i < 8; i++) v = (v << 8) | p[i];
        return v;
    }
};
