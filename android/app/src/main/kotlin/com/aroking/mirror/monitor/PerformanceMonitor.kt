package com.aroking.mirror.monitor

import com.aroking.mirror.capture.FpsDetector
import com.aroking.mirror.encoder.VideoEncoder
import com.aroking.mirror.gaming.GamingProtectionController
import com.aroking.mirror.transport.UsbTransport
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Real-time performance monitor.
 *
 * Collects telemetry every 500 ms and emits updates to [stats] StateFlow.
 */
class PerformanceMonitor(
    private val fpsDetector: FpsDetector,
    private val videoEncoder: VideoEncoder,
    private val transport: UsbTransport,
    private val gamingProtection: GamingProtectionController
) {
    data class MirrorStats(
        val sourceFps: Float = 0f,
        val encodedFps: Float = 0f,
        val droppedFrames: Int = 0,
        val bitrateKbps: Long = 0L,
        val encoderLatencyMs: Float = 0f,
        val temperatureC: Float = 0f,
        val thermalState: GamingProtectionController.ThermalState = GamingProtectionController.ThermalState.NOMINAL,
        val hardwareEncoding: Boolean = true
    )

    private val _stats = MutableStateFlow(MirrorStats())
    val stats: StateFlow<MirrorStats> = _stats.asStateFlow()

    private val scope = CoroutineScope(Dispatchers.IO)
    private var job: Job? = null

    private var lastEncodedCount = 0
    private var lastPollTime = System.currentTimeMillis()
    private var droppedAccumulator = 0

    fun start() {
        if (job?.isActive == true) return
        lastEncodedCount = videoEncoder.encodedFrameCount.get()
        lastPollTime = System.currentTimeMillis()
        droppedAccumulator = 0

        job = scope.launch {
            while (isActive) {
                delay(500L)
                collect()
            }
        }
    }

    fun stop() {
        job?.cancel()
        job = null
    }

    private fun collect() {
        val now = System.currentTimeMillis()
        val elapsed = (now - lastPollTime).coerceAtLeast(1L)
        lastPollTime = now

        // Source vsync FPS
        val sourceFps = fpsDetector.refreshRateHz.takeIf { it > 0f }
            ?: fpsDetector.detectedFps.toFloat()

        // Encoded FPS
        val currentEncoded = videoEncoder.encodedFrameCount.get()
        val deltaEncoded = (currentEncoded - lastEncodedCount).coerceAtLeast(0)
        lastEncodedCount = currentEncoded
        val encodedFps = deltaEncoded * 1000f / elapsed

        // Frame drops
        val expected = (sourceFps * elapsed / 1000f).toInt()
        val dropped = (expected - deltaEncoded).coerceAtLeast(0)
        droppedAccumulator += dropped

        // Encoder latency (us -> ms)
        val lastOutputTs = videoEncoder.lastOutputTimestampUs.get()
        val latencyMs = if (lastOutputTs > 0L) {
            (((System.nanoTime() / 1000L) - lastOutputTs) / 1000f).coerceAtLeast(0f)
        } else {
            0f
        }

        val bitrateKbps = transport.currentBitrateKbps
        val tempC = gamingProtection.currentTemperatureC

        _stats.value = MirrorStats(
            sourceFps = sourceFps,
            encodedFps = encodedFps,
            droppedFrames = droppedAccumulator,
            bitrateKbps = bitrateKbps,
            encoderLatencyMs = latencyMs,
            temperatureC = tempC,
            thermalState = gamingProtection.currentThermalState,
            hardwareEncoding = videoEncoder.isHardwareEncoded
        )
    }
}
