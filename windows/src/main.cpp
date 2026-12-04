#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <cstdio>
#include <string>
#include <memory>
#include <thread>
#include <atomic>
#include <chrono>

#include "Window.h"
#include "D3D11Renderer.h"
#include "VideoDecoder.h"
#include "AudioDecoder.h"
#include "AudioRenderer.h"
#include "UsbReceiver.h"
#include "StatsOverlay.h"
#include "PacketParser.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace {

int64_t GetCurrentTimeUs() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::microseconds>(now).count();
}

void ParseCommandLine(PWSTR cmd_line, std::string& host, uint16_t& port) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd_line, &argc);
    if (!argv) return;

    for (int i = 0; i < argc; ++i) {
        if (wcscmp(argv[i], L"--port") == 0 && i + 1 < argc) {
            port = static_cast<uint16_t>(_wtoi(argv[++i]));
        } else if (wcscmp(argv[i], L"--host") == 0 && i + 1 < argc) {
            int len = WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, nullptr, 0, nullptr, nullptr);
            if (len > 0) {
                std::string h(len - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, &h[0], len, nullptr, nullptr);
                host = h;
            }
        }
    }
    LocalFree(argv);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR pCmdLine, int nCmdShow) {
    // Default connection parameters
    std::string host = "127.0.0.1";
    uint16_t port = 7120;
    ParseCommandLine(pCmdLine, host, port);

    // Initialize COM for multi-threaded apartment
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        MessageBoxW(nullptr, L"Failed to initialize COM library.", L"AROKING MIRROR 120 Error", MB_ICONERROR | MB_OK);
        return 1;
    }

    // Initialize Media Foundation
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
        MessageBoxW(nullptr, L"Failed to initialize Media Foundation.", L"AROKING MIRROR 120 Error", MB_ICONERROR | MB_OK);
        CoUninitialize();
        return 1;
    }

    // Main window
    auto window = std::make_unique<Window>();
    if (!window->Create(hInstance, nCmdShow)) {
        MessageBoxW(nullptr, L"Failed to create main application window.", L"AROKING MIRROR 120 Error", MB_ICONERROR | MB_OK);
        MFShutdown();
        CoUninitialize();
        return 1;
    }

    // Direct3D 11 Renderer
    auto renderer = std::make_unique<D3D11Renderer>();
    if (!renderer->Initialize(window->GetHWND())) {
        MessageBoxW(window->GetHWND(), L"Failed to initialize Direct3D 11 renderer.", L"AROKING MIRROR 120 Error", MB_ICONERROR | MB_OK);
        MFShutdown();
        CoUninitialize();
        return 1;
    }

    // Video Decoder (MF Hardware / DXVA2)
    auto video_decoder = std::make_unique<VideoDecoder>();
    if (!video_decoder->Initialize(renderer->GetDevice())) {
        MessageBoxW(window->GetHWND(), L"Failed to initialize Media Foundation Video Decoder.", L"AROKING MIRROR 120 Error", MB_ICONWARNING | MB_OK);
    }

    // Audio Decoder (AAC-LC)
    auto audio_decoder = std::make_unique<AudioDecoder>();
    if (!audio_decoder->Initialize()) {
        OutputDebugStringW(L"[AROKING] Audio decoder failed to initialize (optional).\n");
    }

    // Audio Renderer (WASAPI)
    auto audio_renderer = std::make_unique<AudioRenderer>();
    if (!audio_renderer->Initialize()) {
        OutputDebugStringW(L"[AROKING] Audio renderer failed to initialize (optional).\n");
    }

    // Performance & Stats Overlay
    auto stats = std::make_unique<StatsOverlay>();

    // USB / TCP Receiver
    auto usb_receiver = std::make_unique<UsbReceiver>();

    // -------------------------------------------------------------
    // Callback Wiring
    // -------------------------------------------------------------

    // 1. Video frame decoded -> Render to screen and update stats
    video_decoder->SetFrameCallback([&renderer, &stats](const VideoFrame& frame) {
        int64_t display_ts_us = GetCurrentTimeUs();
        renderer->RenderFrame(frame.texture.Get(), frame.subresource_index, frame.pts_us);
        stats->OnFrameDisplayed(frame.pts_us, display_ts_us);
    });

    // 2. Audio frame decoded -> Play via WASAPI and track latency
    audio_decoder->SetPcmCallback([&audio_renderer, &stats](const float* samples, size_t frames, int64_t pts_us) {
        int64_t render_ts_us = GetCurrentTimeUs();
        audio_renderer->WritePcm(samples, frames);
        stats->OnAudioRendered(pts_us, render_ts_us);
    });

    // 3. USB packet received -> Demux and submit to decoder
    usb_receiver->SetPacketCallback([&video_decoder, &audio_decoder, &stats](const Packet& pkt) {
        if (!pkt.valid) return;

        stats->OnBytesReceived(pkt.payload.size() + PACKET_MIN_SIZE);

        if (pkt.header.type == PKT_TYPE_VIDEO) {
            stats->OnVideoPacketReceived(pkt.header.seq, pkt.payload.size(), pkt.header.timestamp_us);
            video_decoder->SubmitPacket(pkt.payload.data(), pkt.payload.size(), pkt.header.timestamp_us);
        } else if (pkt.header.type == PKT_TYPE_AUDIO) {
            audio_decoder->SubmitPacket(pkt.payload.data(), pkt.payload.size(), pkt.header.timestamp_us);
        }
    });

    // 4. Window UI Callbacks
    WindowCallbacks cbs{};
    cbs.OnFullscreenToggle = [&renderer]() {
        renderer->ToggleFullscreen();
    };
    cbs.OnResize = [&renderer](UINT w, UINT h) {
        renderer->Resize(w, h);
    };
    cbs.OnStatsToggle = [&renderer](bool show) {
        renderer->SetShowStats(show);
    };
    cbs.OnReconnect = [&usb_receiver, host, port, &window]() {
        window->SetStatus(L"Reconnecting to " + std::wstring(host.begin(), host.end()) + L"...");
        usb_receiver->Disconnect();
        usb_receiver->Connect(host, port);
    };
    cbs.OnStop = [&usb_receiver, &window]() {
        usb_receiver->Disconnect();
        window->SetStatus(L"Disconnected by user.");
    };
    window->SetCallbacks(std::move(cbs));

    // Initial connection attempt
    window->SetStatus(L"Connecting to " + std::wstring(host.begin(), host.end()) + L":" + std::to_wstring(port) + L"...");
    usb_receiver->Connect(host, port);

    // Background thread for updating status bar & stats snapshot
    std::atomic<bool> stats_thread_running{ true };
    std::thread stats_thread([&]() {
        while (stats_thread_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (!stats_thread_running.load()) break;

            StatsSnapshot snap = stats->GetSnapshot();
            renderer->SetStatsSnapshot(snap);

            bool connected = usb_receiver->IsConnected();
            wchar_t status_buf[256];
            if (connected) {
                swprintf_s(status_buf,
                    L"Connected | Recv: %.1f FPS | Disp: %.1f FPS | Bitrate: %.1f Mbps | Latency: %.1f ms | Drops: %llu",
                    snap.recv_fps,
                    snap.display_fps,
                    snap.bitrate_bps / 1000000.0,
                    snap.decoder_latency_us / 1000.0,
                    static_cast<unsigned long long>(snap.dropped_frames));
            } else {
                swprintf_s(status_buf, L"Waiting for Android connection (Run: adb forward tcp:%u tcp:%u)...", port, port);
            }
            window->SetStatus(status_buf);
        }
    });

    // Main Win32 message loop (blocks until WM_QUIT)
    int exit_code = Window::RunMessageLoop();

    // Clean shutdown sequence
    stats_thread_running.store(false);
    if (stats_thread.joinable()) {
        stats_thread.join();
    }

    usb_receiver->Disconnect();
    video_decoder->Shutdown();
    audio_decoder->Shutdown();
    audio_renderer->Shutdown();
    renderer->Shutdown();
    window->Destroy();

    MFShutdown();
    CoUninitialize();

    return exit_code;
}

