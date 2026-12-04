package com.aroking.mirror.ui

import android.app.Application
import android.content.Intent
import android.media.projection.MediaProjection
import android.util.DisplayMetrics
import android.util.Log
import android.view.WindowManager
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.aroking.mirror.MirrorService
import com.aroking.mirror.capture.FpsDetector
import com.aroking.mirror.capture.ScreenCaptureManager
import com.aroking.mirror.encoder.AudioEncoder
import com.aroking.mirror.encoder.VideoEncoder
import com.aroking.mirror.gaming.GamingProtectionController
import com.aroking.mirror.monitor.PerformanceMonitor
import com.aroking.mirror.transport.UsbTransport
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.launchIn
import kotlinx.coroutines.flow.onEach
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

class MainViewModel(application: Application) : AndroidViewModel(application) {

    companion object {
        private const val TAG = "MainViewModel"
    }

    private val app = application

    // Core streaming components
    val transport = UsbTransport { connected -> onConnectionChanged(connected) }
    val fpsDetector = FpsDetector()
    val videoEncoder = VideoEncoder(transport) { e -> onEncoderError(e) }
    val audioEncoder = AudioEncoder(transport)
    val captureManager = ScreenCaptureManager(app)
    val gamingProtection = GamingProtectionController(app)
    val performanceMonitor = PerformanceMonitor(fpsDetector, videoEncoder, transport, gamingProtection)

    private val _uiState = MutableStateFlow(FullUiState())
    val uiState: StateFlow<FullUiState> = _uiState.asStateFlow()

    private val _settings = MutableStateFlow(MirrorSettings())
    val settings: StateFlow<MirrorSettings> = _settings.asStateFlow()

    init {
        // Wire gaming protection controller events
        gamingProtection.listener = object : GamingProtectionController.GamingProtectionListener {
            override fun onBitrateAdjusted(bps: Int) {
                videoEncoder.setBitrate(bps)
                Log.i(TAG, "Gaming protection adjusted bitrate: ${bps / 1000}kbps")
            }

            override fun onResolutionChanged(width: Int, height: Int, fps: Int) {
                Log.w(TAG, "Gaming protection triggered fallback to ${width}x${height}@${fps}fps")
                _settings.update { it.copy(resolution = Resolution.R_720P, fps = fps) }
            }

            override fun onThermalStateChanged(
                state: GamingProtectionController.ThermalState,
                tempC: Float
            ) {
                Log.i(TAG, "Device thermal: $state @ ${tempC}°C")
            }

            override fun onAudioPauseRequired(pause: Boolean) {
                if (pause) {
                    audioEncoder.pauseCapture()
                } else {
                    audioEncoder.resumeCapture()
                }
            }
        }

        // Forward telemetry to UI
        performanceMonitor.stats.onEach { stats ->
            _uiState.update {
                it.copy(
                    stats = stats,
                    softwareEncoderWarning = !stats.hardwareEncoding
                )
            }
        }.launchIn(viewModelScope)

        transport.onKeyframeRequested = {
            videoEncoder.requestKeyframe()
        }

        com.aroking.mirror.MirrorSession.onStopRequested = {
            viewModelScope.launch(kotlinx.coroutines.Dispatchers.Main) {
                stopMirroringInternal()
            }
        }
    }

    fun connectUsb() {
        _uiState.update { it.copy(connectionState = UiState.Connecting) }
        transport.start()
    }

    fun startMirroring(projection: MediaProjection) {
        val s = _settings.value
        val (w, h) = resolveResolution(s)

        val encConfig = VideoEncoder.Config(
            width = w,
            height = h,
            fps = s.fps,
            bitrateBps = s.bitrateKbps * 1000,
            useH265 = (s.codec == Codec.H265)
        )

        val started = videoEncoder.start(encConfig)
        if (!started) {
            _uiState.update {
                it.copy(
                    connectionState = UiState.Error("Hardware MediaCodec initialization failed"),
                    softwareEncoderWarning = true
                )
            }
            return
        }

        val surface = videoEncoder.inputSurface
        if (surface == null) {
            _uiState.update { it.copy(connectionState = UiState.Error("Encoder input Surface was null")) }
            return
        }

        captureManager.start(projection, surface, w, h)
        captureManager.startOrientationMonitoring { isLandscape ->
            handleOrientationChange(isLandscape)
        }

        if (s.audioEnabled) {
            audioEncoder.start(projection)
        }

        gamingProtection.enabled = s.gamingProtection
        gamingProtection.setBaseBitrate(s.bitrateKbps * 1000)
        gamingProtection.start()
        performanceMonitor.start()

        // Ensure Foreground Service is active
        try {
            val intent = Intent(app, MirrorService::class.java).apply {
                action = MirrorService.ACTION_START
            }
            app.startForegroundService(intent)
        } catch (_: Exception) {}

        _uiState.update { it.copy(connectionState = UiState.Mirroring()) }
        Log.i(TAG, "Mirroring started: ${w}x${h} @ ${s.fps}fps, ${s.bitrateKbps}kbps")
    }

    fun stopMirroring() {
        stopMirroringInternal()
        val intent = Intent(app, MirrorService::class.java).apply {
            action = MirrorService.ACTION_STOP
        }
        try {
            app.startService(intent)
        } catch (_: Exception) {}
        try {
            app.stopService(intent)
        } catch (_: Exception) {}
    }

    private fun stopMirroringInternal() {
        com.aroking.mirror.MirrorSession.onProjectionReady = null
        captureManager.stop()
        videoEncoder.stop()
        audioEncoder.stop()
        fpsDetector.stop()
        gamingProtection.stop()
        performanceMonitor.stop()

        val isConn = transport.isConnected
        _uiState.update {
            it.copy(connectionState = if (isConn) UiState.Connected() else UiState.Disconnected)
        }
        Log.i(TAG, "Mirroring stopped completely")
    }

    fun setProfile(profile: MirrorProfile) {
        val preset = when (profile) {
            MirrorProfile.COMPETITIVE  -> MirrorSettings.COMPETITIVE
            MirrorProfile.BALANCED     -> MirrorSettings.BALANCED
            MirrorProfile.HIGH_QUALITY -> MirrorSettings.HIGH_QUALITY
        }
        _settings.value = preset
        _uiState.update { it.copy(settings = preset) }
    }

    fun setGamingProtection(enabled: Boolean) {
        _settings.update { it.copy(gamingProtection = enabled) }
        gamingProtection.enabled = enabled
    }

    fun setBitrate(kbps: Int) {
        _settings.update { it.copy(bitrateKbps = kbps) }
        videoEncoder.setBitrate(kbps * 1000)
    }

    fun setResolution(resolution: Resolution) {
        _settings.update { it.copy(resolution = resolution) }
    }

    fun setFps(fps: Int) {
        _settings.update { it.copy(fps = fps) }
    }

    fun setAudioEnabled(enabled: Boolean) {
        _settings.update { it.copy(audioEnabled = enabled) }
    }

    private fun onConnectionChanged(connected: Boolean) {
        _uiState.update { current ->
            val newState = when {
                current.connectionState is UiState.Mirroring && !connected -> UiState.Disconnected
                connected && current.connectionState is UiState.Mirroring -> current.connectionState
                connected -> UiState.Connected()
                else -> UiState.Disconnected
            }
            current.copy(connectionState = newState)
        }
        if (connected) {
            videoEncoder.requestKeyframe()
        }
    }

    private fun onEncoderError(e: Exception) {
        _uiState.update {
            it.copy(
                connectionState = UiState.Error("Encoder failure: ${e.message}"),
                softwareEncoderWarning = true
            )
        }
    }

    private fun handleOrientationChange(isLandscape: Boolean) {
        val s = _settings.value
        val (w, h) = if (isLandscape) {
            when (s.resolution) {
                Resolution.R_720P -> 1280 to 720
                Resolution.R_1080P -> 1920 to 1080
                Resolution.R_NATIVE -> resolveResolution(s)
            }
        } else {
            when (s.resolution) {
                Resolution.R_720P -> 720 to 1280
                Resolution.R_1080P -> 1080 to 1920
                Resolution.R_NATIVE -> resolveResolution(s)
            }
        }

        val encConfig = VideoEncoder.Config(
            width = w,
            height = h,
            fps = s.fps,
            bitrateBps = s.bitrateKbps * 1000,
            useH265 = (s.codec == Codec.H265)
        )

        val started = videoEncoder.start(encConfig)
        if (started) {
            val surface = videoEncoder.inputSurface
            if (surface != null) {
                captureManager.updateDisplay(surface, w, h)
                videoEncoder.requestKeyframe()
                Log.i(TAG, "Orientation switch applied: ${w}x${h} (Landscape=$isLandscape)")
            }
        }
    }

    private fun resolveResolution(s: MirrorSettings): Pair<Int, Int> {
        val wm = app.getSystemService(WindowManager::class.java)
        val metrics = DisplayMetrics().also { wm.defaultDisplay.getRealMetrics(it) }
        val isPortrait = metrics.heightPixels > metrics.widthPixels

        val (w, h) = when (s.resolution) {
            Resolution.R_720P -> if (isPortrait) 720 to 1280 else 1280 to 720
            Resolution.R_1080P -> if (isPortrait) 1080 to 1920 else 1920 to 1080
            Resolution.R_NATIVE -> Pair(metrics.widthPixels, metrics.heightPixels)
        }
        // Align to multiples of 16 for hardware encoder macroblock partitioner
        val alignedW = (w / 16) * 16
        val alignedH = (h / 16) * 16
        return Pair(alignedW, alignedH)
    }

    override fun onCleared() {
        super.onCleared()
        stopMirroring()
        transport.stop()
    }
}
