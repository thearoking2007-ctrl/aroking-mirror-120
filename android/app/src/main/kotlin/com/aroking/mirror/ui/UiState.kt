package com.aroking.mirror.ui

import com.aroking.mirror.monitor.PerformanceMonitor

sealed class UiState {
    object Disconnected : UiState()
    object Connecting : UiState()
    data class Connected(val deviceName: String = "Windows Receiver") : UiState()
    data class Mirroring(val deviceName: String = "Windows Receiver") : UiState()
    data class Error(val message: String) : UiState()
}

enum class MirrorProfile {
    COMPETITIVE,
    BALANCED,
    HIGH_QUALITY
}

enum class Resolution(val width: Int, val height: Int, val label: String) {
    R_720P(1280, 720, "720p"),
    R_1080P(1920, 1080, "1080p"),
    R_NATIVE(0, 0, "Native")
}

enum class Codec(val label: String) {
    H264("H.264"),
    H265("H.265")
}

data class MirrorSettings(
    val profile: MirrorProfile = MirrorProfile.COMPETITIVE,
    val resolution: Resolution = Resolution.R_720P,
    val fps: Int = 60,
    val bitrateKbps: Int = 8_000,
    val codec: Codec = Codec.H264,
    val audioEnabled: Boolean = true,
    val gamingProtection: Boolean = true
) {
    companion object {
        val COMPETITIVE = MirrorSettings(
            profile = MirrorProfile.COMPETITIVE,
            resolution = Resolution.R_720P,
            fps = 60,
            bitrateKbps = 8_000,
            codec = Codec.H264,
            audioEnabled = true,
            gamingProtection = true
        )
        val BALANCED = MirrorSettings(
            profile = MirrorProfile.BALANCED,
            resolution = Resolution.R_1080P,
            fps = 60,
            bitrateKbps = 15_000,
            codec = Codec.H264,
            audioEnabled = true,
            gamingProtection = false
        )
        val HIGH_QUALITY = MirrorSettings(
            profile = MirrorProfile.HIGH_QUALITY,
            resolution = Resolution.R_1080P,
            fps = 120,
            bitrateKbps = 25_000,
            codec = Codec.H264,
            audioEnabled = true,
            gamingProtection = false
        )
    }
}

data class FullUiState(
    val connectionState: UiState = UiState.Disconnected,
    val settings: MirrorSettings = MirrorSettings(),
    val stats: PerformanceMonitor.MirrorStats = PerformanceMonitor.MirrorStats(),
    val softwareEncoderWarning: Boolean = false
)
