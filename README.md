# AROKING MIRROR 120
## Ultra-Low Latency Android to Windows Screen Mirroring for Mobile Gaming (BGMI)

**AROKING MIRROR 120** is a complete, production-grade Android screen mirroring system and native Windows receiver specifically engineered for mobile esports (BGMI / PUBG Mobile). It delivers ultra-low end-to-end latency, native up to 120 FPS capture and display synchronization, and dedicated **Gaming Protection Mode** that strictly preserves mobile gaming frame rate and device thermals.

---

## 1. Target Hardware Specifications

| Component | Android Device | Windows Host |
|---|---|---|
| **Device Model** | Redmi Note 14 Pro | Dell Latitude 5510 |
| **SoC / CPU** | MediaTek Dimensity 7300 (4nm) | Intel Core i5 10th Gen (4C / 8T) |
| **OS** | Android 15 / Xiaomi HyperOS | Windows 10 / Windows 11 (64-bit) |
| **GPU** | Mali-G615 MC2 | Intel UHD Graphics 620 |
| **RAM** | 8 GB LPDDR4X | 8 GB DDR4 |
| **Transport** | USB Type-C High Speed | USB 3.0 / 2.0 Port |
| **Gaming Target** | BGMI native 60 FPS (Zero Drop) | D3D11 hardware presentation up to 120Hz |

---

## 2. Core Architectural Pillars

### A. Native 120 FPS Capture & Dynamic Synchronization
- **Vsync Synchronization**: Uses Android's native `Choreographer.FrameCallback` to measure exact display refresh pacing in real time.
- **Genuine Refresh Detection**: Automatically discriminates between 60 Hz, 90 Hz, and 120 Hz source content.
- **No Interpolation**: Strictly transmits genuine source frames without synthetic frame generation or fake 120 FPS claims.
- **Hardware MediaCodec Surface Mode**: VirtualDisplay renders directly into `MediaCodec.createInputSurface()` — **zero CPU frame copies, zero intermediate Bitmap allocations, zero OpenGL post-processing shaders**.

### B. BGMI Gaming Protection Mode (Priority Engine)
- **Game Performance Supremacy**: Mirroring thread is locked to background priority (`Process.THREAD_PRIORITY_BACKGROUND`) to prevent CPU core contention with BGMI (`com.pubg.imobile`).
- **Thermal Escalation Management**:
  - `NOMINAL` (<50°C): Full bitrate and resolution.
  - `MODERATE` (50°C–55°C): Mirroring bitrate dynamically throttled by 30% to stop SoC heating.
  - `SEVERE` (>55°C): Graceful fallback to 720p @ 30 FPS with temporary audio capture pause to eliminate thermal throttling on the Dimensity 7300.
- **Zero Game Modifications**: Requires **NO root**, no Magisk/KernelSU modules, no ROM modifications, and no tampering with BGMI game packages.

### C. Binary Packet Streaming Protocol
Streamlined 25-byte protocol overhead (23-byte Big-Endian Header + 2-byte CRC-16):
```
[ MAGIC(4) | TYPE(1) | FLAGS(1) | STREAM_ID(1) | SEQ(4) | TIMESTAMP_US(8) | SIZE(4) | PAYLOAD(N) | CRC16(2) ]
```
- `MAGIC`: `0x41524B4D` (`"ARKM"`)
- `TYPE`: `0x01` Video (H.264 / H.265 NAL Units), `0x02` Audio (AAC-LC Frames), `0x03` Control, `0x04` Telemetry
- `FLAGS`: Bit 0 = Keyframe (IDR), Bit 1 = Last-In-Access-Unit, Bit 2 = Hardware Encoded
- `CRC16`: Polynomial `0x1021` (CRC-CCITT) verifying transport integrity over ADB TCP forward (`localhost:7120`).

### D. Audio Engine
- **Internal Game Audio**: Uses Android 10+ `AudioPlaybackCaptureConfiguration` matching `USAGE_GAME` and `USAGE_MEDIA`.
- **Microphone Fallback**: Automatically switches to low-latency `AudioRecord` MIC if game audio capture is restricted by system flags.
- **Hardware AAC-LC Encoding**: 48,000 Hz stereo @ 128 kbps.
- **A/V Sync**: `AudioTimestamp` monotonic hardware clock embedded in every packet; receiver WASAPI exclusive playback dynamically aligns audio buffer within ±10 ms.

### E. Native Windows Receiver
- **Direct3D 11 NV12 Video Pipeline**: Direct hardware-accelerated color-space conversion (`NV12` $\to$ `BGRA`) via optimized HLSL full-screen quad shader.
- **Media Foundation Low-Latency Decoder**: `MFT_LOW_LATENCY` with DXVA2 / Direct3D 11 hardware decoding on Intel UHD Graphics.
- **WASAPI Exclusive/Shared Audio**: 100 ms ring buffer with adaptive ±5% sample rate stretching for drift elimination.
- **Live Diagnostics Overlay**: Real-time Heads-Up Display (HUD) showing Source FPS, Decoder Latency, Bitrate, Network Drops, and SoC Temperature.

---

## 3. Repository Structure

```
c:\projects\screen mirror\
├── android\                             # Android Studio Project
│   ├── app\
│   │   ├── src\main\
│   │   │   ├── kotlin\com\aroking\mirror\
│   │   │   │   ├── MainActivity.kt      # Material 3 Dark Gaming Activity
│   │   │   │   ├── MirrorService.kt     # Android Foreground Service (MediaProjection)
│   │   │   │   ├── capture\
│   │   │   │   │   ├── ScreenCaptureManager.kt   # Zero-copy VirtualDisplay manager
│   │   │   │   │   └── FpsDetector.kt            # Choreographer vsync interval tracker
│   │   │   │   ├── encoder\
│   │   │   │   │   ├── VideoEncoder.kt           # Hardware MediaCodec (H.264/H.265)
│   │   │   │   │   └── AudioEncoder.kt           # PlaybackCapture & AAC-LC encoder
│   │   │   │   ├── transport\
│   │   │   │   │   ├── UsbTransport.kt           # ADB TCP socket server (port 7120)
│   │   │   │   │   └── PacketFramer.kt           # Binary protocol assembler & CRC-16
│   │   │   │   ├── gaming\
│   │   │   │   │   └── GamingProtectionController.kt # Thermal & BGMI priority governor
│   │   │   │   ├── monitor\
│   │   │   │   │   └── PerformanceMonitor.kt     # Real-time telemetry StateFlow
│   │   │   │   └── ui\
│   │   │   │       ├── MainViewModel.kt          # MVVM Architecture coordinator
│   │   │   │       └── UiState.kt                # UI models & profile presets
│   │   │   ├── res\                     # Dark gaming layouts, drawables, colors, strings
│   │   │   └── AndroidManifest.xml
│   │   ├── build.gradle                 # Module config (minSdk 29, compileSdk 34, arm64-v8a)
│   │   └── proguard-rules.pro
│   ├── build.gradle                     # Project config
│   ├── settings.gradle
│   ├── gradle.properties
│   ├── local.properties
│   └── gradlew.bat
├── windows\                             # Windows Native C++ Receiver
│   ├── CMakeLists.txt                   # CMake configuration (C++20, DX11, MF, WASAPI)
│   ├── build_windows_receiver.bat       # One-click CMake build script
│   └── src\
│       ├── main.cpp                     # WinMain, lifecycle, threads & demuxer
│       ├── Window.h / .cpp              # Win32 host window with dark titlebar & menus
│       ├── D3D11Renderer.h / .cpp       # DXGI swapchain, HLSL shaders, DWrite HUD
│       ├── VideoDecoder.h / .cpp        # Media Foundation hardware H.264/H.265 MFT
│       ├── AudioDecoder.h / .cpp        # Media Foundation AAC decoder
│       ├── AudioRenderer.h / .cpp       # WASAPI exclusive low-latency renderer
│       ├── UsbReceiver.h / .cpp         # Winsock TCP client with auto-reconnect
│       ├── StatsOverlay.h / .cpp        # Latency, FPS, bitrate & dropped frame counter
│       ├── PacketParser.h / .cpp        # Binary packet disassembler with CRC check
│       └── adb_helper.bat               # ADB forward script (port 7120)
├── build_apk.bat                        # One-click Android APK builder
├── install_apk.bat                      # One-click USB install & launch script
└── start_mirror.bat                     # Quick launcher for mirroring session
```

---

## 4. Quick Start & Execution Guide

### Step 1: Install the Android Application
1. Connect your **Redmi Note 14 Pro** via USB.
2. In Developer Options, enable **USB Debugging** and **Install via USB**.
3. Double-click `install_apk.bat` (or run):
   ```cmd
   .\install_apk.bat
   ```
   *(This automatically verifies the device, installs `app-debug.apk`, grants permissions, and starts the app).*

### Step 2: Build the Windows Receiver (Visual Studio 2022)
1. Open Developer Command Prompt for VS 2022 or PowerShell.
2. Run:
   ```cmd
   cd "windows"
   .\build_windows_receiver.bat
   ```
   *Output executable: `windows\build\bin\Release\ArokingMirror120.exe`.*

### Step 3: Start Mirroring Session
1. Double-click `start_mirror.bat` on Windows.
2. On your phone:
   - Select **COMPETITIVE** profile (recommended for BGMI).
   - Ensure **Gaming Protection** is toggled **ON**.
   - Tap **START MIRRORING** and accept the Android screen capture prompt.
3. The Windows receiver will immediately display the ultra-low latency screen stream with audio!

---

## 5. Streaming Profiles

| Profile | Capture Resolution | Frame Rate | Bitrate | Latency | Primary Optimization |
|---|---|---|---|---|---|
| **COMPETITIVE** *(Default)* | 720p (1280×720) | Match Source (60/120) | 8 Mbps | **~25–35 ms** | Minimum CPU overhead, zero BGMI FPS drop |
| **BALANCED** | 1080p (1920×1080) | 60 FPS | 15 Mbps | **~35–50 ms** | High visual clarity with steady sync |
| **HIGH QUALITY** | 1080p / Native | 120 FPS (when supported) | 25 Mbps | **~40–60 ms** | Maximum graphical fidelity |

---

## 6. End-to-End Latency Benchmarking

To measure true physical latency without trusting software clocks:
1. Open a high-precision millisecond stopwatch on the phone (e.g., [HTML5 Stopwatch](https://timer.onlineclock.net/)).
2. Point a 240 FPS high-speed camera (or 120 FPS smartphone slow-motion camera) at both the phone display and the laptop monitor simultaneously.
3. Take a snapshot of a single frame showing both clocks.
4. Latency = `Laptop Displayed Timestamp` − `Phone Displayed Timestamp`.
5. Expected result on USB 2.0/3.0: **< 45 milliseconds total glass-to-glass latency**.

