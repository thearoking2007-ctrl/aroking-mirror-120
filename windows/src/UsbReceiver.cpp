#include "UsbReceiver.h"
#pragma comment(lib, "ws2_32.lib")

#include <cassert>
#include <cstring>
#include <chrono>
#include <thread>
#include <algorithm>

using namespace std::chrono_literals;

// ============================================================
//  Constructor / Destructor
// ============================================================

UsbReceiver::UsbReceiver() {
    // Initialise Winsock once per process via RAII guard
    static struct WsaInit {
        WsaInit() {
            WSADATA wd{};
            WSAStartup(MAKEWORD(2, 2), &wd);
        }
        ~WsaInit() { WSACleanup(); }
    } wsa;

    // Wire internal parser callback to user callback
    parser_.SetCallback([this](const Packet& pkt) {
        PacketCallback cb;
        {
            std::lock_guard<std::mutex> lk(cb_mtx_);
            cb = user_callback_;
        }
        if (cb) cb(pkt);
    });
}

UsbReceiver::~UsbReceiver() {
    Disconnect();
}

// ============================================================
//  Public API
// ============================================================

void UsbReceiver::SetPacketCallback(PacketCallback cb) {
    std::lock_guard<std::mutex> lk(cb_mtx_);
    user_callback_ = std::move(cb);
}

bool UsbReceiver::Connect(const std::string& host, uint16_t port) {
    if (running_.load()) Disconnect();
    host_ = host;
    port_ = port;
    running_.store(true);
    recv_thread_ = std::thread(&UsbReceiver::ReceiveLoop, this);
    // Give it a moment for the first connect attempt
    std::this_thread::sleep_for(50ms);
    return connected_.load();
}

void UsbReceiver::Disconnect() {
    running_.store(false);
    CloseSocket();
    if (recv_thread_.joinable()) recv_thread_.join();
    connected_.store(false);
}

// ============================================================
//  Private helpers
// ============================================================

void UsbReceiver::CloseSocket() {
    std::lock_guard<std::mutex> lk(sock_mtx_);
    if (sock_ != INVALID_SOCKET) {
        shutdown(sock_, SD_BOTH);
        closesocket(sock_);
        sock_ = INVALID_SOCKET;
    }
}

bool UsbReceiver::TryConnect() {
    CloseSocket();

    addrinfo hints{}, *res = nullptr;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    std::string port_str = std::to_string(port_);
    int rc = getaddrinfo(host_.c_str(), port_str.c_str(), &hints, &res);
    if (rc != 0 || !res) return false;

    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); return false; }

    // Set receive buffer to 2 MB
    int rcvbuf = 2 * 1024 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF,
               reinterpret_cast<const char*>(&rcvbuf), sizeof(rcvbuf));

    // Non-blocking connect with timeout via select
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
    freeaddrinfo(res);

    fd_set wfd;
    FD_ZERO(&wfd);
    FD_SET(s, &wfd);
    timeval tv{ 3, 0 }; // 3-second timeout
    int sel = select(0, nullptr, &wfd, nullptr, &tv);
    if (sel <= 0) { closesocket(s); return false; }

    // Verify no socket error
    int err = 0; int elen = sizeof(err);
    getsockopt(s, SOL_SOCKET, SO_ERROR,
               reinterpret_cast<char*>(&err), &elen);
    if (err != 0) { closesocket(s); return false; }

    // Switch back to blocking
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);

    // Set receive timeout 2 s so we can check running_ periodically
    DWORD rtimeout = 2000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&rtimeout), sizeof(rtimeout));

    {
        std::lock_guard<std::mutex> lk(sock_mtx_);
        sock_ = s;
    }
    return true;
}

void UsbReceiver::ReceiveLoop() {
    uint8_t buf[65536];
    int     backoff_sec = 1;

    while (running_.load()) {
        if (!connected_.load()) {
            if (!TryConnect()) {
                connected_.store(false);
                // Exponential backoff
                for (int i = 0; i < backoff_sec * 10 && running_.load(); ++i)
                    std::this_thread::sleep_for(100ms);
                backoff_sec = std::min(backoff_sec * 2, kMaxBackoffSec);
                continue;
            }
            backoff_sec = 1;
            connected_.store(true);
        }

        // Receive loop
        SOCKET s;
        {
            std::lock_guard<std::mutex> lk(sock_mtx_);
            s = sock_;
        }
        if (s == INVALID_SOCKET) { connected_.store(false); continue; }

        int n = recv(s, reinterpret_cast<char*>(buf), static_cast<int>(sizeof(buf)), 0);
        if (n > 0) {
            bytes_received_.fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);
            parser_.PushBytes(buf, static_cast<size_t>(n));
            parser_.Process();
        } else if (n == 0) {
            // Graceful close
            connected_.store(false);
            CloseSocket();
        } else {
            int err = WSAGetLastError();
            if (err == WSAETIMEDOUT || err == WSAEINTR) {
                // Timeout – just loop so we check running_
                continue;
            }
            // Real error
            connected_.store(false);
            CloseSocket();
        }
    }

    connected_.store(false);
    CloseSocket();
}
