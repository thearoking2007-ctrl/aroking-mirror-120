#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <thread>
#include <functional>
#include <string>
#include <chrono>

#include "PacketParser.h"

// ============================================================
//  UsbReceiver – TCP client on 127.0.0.1:7120 (after ADB forward)
// ============================================================
class UsbReceiver {
public:
    UsbReceiver();
    ~UsbReceiver();

    // Set packet callback before calling Connect()
    void SetPacketCallback(PacketCallback cb);

    // Connect; returns true if connection succeeded immediately
    bool Connect(const std::string& host = "127.0.0.1", uint16_t port = 7120);

    // Disconnect and stop receive loop
    void Disconnect();

    bool IsConnected() const { return connected_.load(); }

    // Statistics passthrough
    uint64_t TotalPackets()   const { return parser_.TotalPackets(); }
    uint64_t CorruptPackets() const { return parser_.CorruptPackets(); }
    uint64_t BytesReceived()  const { return bytes_received_.load(); }

private:
    void ReceiveLoop();
    bool TryConnect();
    void CloseSocket();

    PacketParser             parser_;
    PacketCallback           user_callback_;
    std::mutex               cb_mtx_;

    SOCKET                   sock_{ INVALID_SOCKET };
    std::mutex               sock_mtx_;

    std::string              host_;
    uint16_t                 port_{ 7120 };

    std::atomic<bool>        connected_{ false };
    std::atomic<bool>        running_{ false };

    std::thread              recv_thread_;

    std::atomic<uint64_t>    bytes_received_{ 0 };

    static constexpr int     kMaxBackoffSec = 30;
};
