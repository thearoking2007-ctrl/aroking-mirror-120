#include "PacketParser.h"
#include <cstring>

void PacketParser::Feed(const uint8_t* data, size_t len) {
    m_buf.insert(m_buf.end(), data, data + len);
    TryParse();
}

void PacketParser::TryParse() {
    while (true) {
        switch (m_state) {
        case State::SEEK_MAGIC: {
            // Scan for 0x41524B4D ("ARKM")
            const uint8_t magic[4] = {0x41, 0x52, 0x4B, 0x4D};
            while (m_buf.size() >= 4) {
                if (std::memcmp(m_buf.data(), magic, 4) == 0) {
                    m_state = State::READ_HEADER;
                    break;
                }
                m_buf.erase(m_buf.begin());
            }
            if (m_state == State::SEEK_MAGIC) return; // Not enough data
            break;
        }
        case State::READ_HEADER: {
            if (m_buf.size() < PACKET_HEADER_SIZE) return; // Need more
            if (!ReadHeader()) {
                m_corrupt_packets++;
                // Bad header — skip 4 bytes and re-seek
                m_buf.erase(m_buf.begin(), m_buf.begin() + 4);
                m_state = State::SEEK_MAGIC;
                break;
            }
            m_state = State::READ_PAYLOAD;
            break;
        }
        case State::READ_PAYLOAD: {
            size_t totalNeeded = PACKET_HEADER_SIZE + m_hdr.payload_size + PACKET_CRC_SIZE;
            if (m_buf.size() < totalNeeded) return; // Need more
            if (!ReadPayload()) {
                m_corrupt_packets++;
                // CRC mismatch — skip and re-seek
                m_buf.erase(m_buf.begin(), m_buf.begin() + 4);
                m_state = State::SEEK_MAGIC;
                break;
            }
            Dispatch();
            m_buf.erase(m_buf.begin(),
                        m_buf.begin() + PACKET_HEADER_SIZE + m_hdr.payload_size + PACKET_CRC_SIZE);
            m_state = State::SEEK_MAGIC;
            break;
        }
        }
    }
}

bool PacketParser::ReadHeader() {
    const uint8_t* p = m_buf.data();
    m_hdr.magic        = BE32(p);       p += 4;
    m_hdr.type         = *p++;
    m_hdr.flags        = *p++;
    m_hdr.stream_id    = *p++;
    m_hdr.seq          = BE32(p);       p += 4;
    m_hdr.timestamp_us = BE64(p);       p += 8;
    m_hdr.payload_size = BE32(p);

    if (m_hdr.magic != ARKM_MAGIC) return false;
    if (m_hdr.payload_size > 10 * 1024 * 1024) return false; // Sanity limit: max 10MB
    return true;
}

bool PacketParser::ReadPayload() {
    const uint8_t* base   = m_buf.data();
    uint32_t psz          = m_hdr.payload_size;
    const uint8_t* pstart = base + PACKET_HEADER_SIZE;
    const uint8_t* crcptr = pstart + psz;

    // CRC over header[0..22] + payload[0..psz-1]
    uint16_t computedCrc  = Crc16(base, PACKET_HEADER_SIZE + psz);
    uint16_t packetCrc    = (uint16_t(crcptr[0]) << 8) | crcptr[1];

    if (computedCrc != packetCrc) return false;

    m_payload.assign(pstart, pstart + psz);
    return true;
}

void PacketParser::Dispatch() {
    m_total_packets++;
    Packet pkt;
    pkt.header  = m_hdr;
    pkt.payload = m_payload;
    pkt.valid   = true;

    PacketCallback cb;
    {
        std::lock_guard<std::mutex> lock(m_cb_mtx);
        cb = m_callback;
    }
    if (cb) {
        cb(pkt);
    }
}

uint16_t PacketParser::Crc16(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t(data[i]) << 8);
        for (int j = 0; j < 8; j++) {
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
        }
    }
    return crc;
}
