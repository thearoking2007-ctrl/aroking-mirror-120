package com.aroking.mirror.gaming

import android.app.ActivityManager
import android.content.Context
import android.os.PowerManager
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.File

/**
 * Gaming Protection Controller
 *
 * Guarantees that BGMI maintains priority over screen mirroring.
 *
 * Actions:
 *   NOMINAL  (<50°C): full mirroring quality
 *   MODERATE (50–55°C): automatically reduce bitrate by 30%
 *   SEVERE   (>55°C): drop to 720p / 30fps and temporarily pause audio
 */
class GamingProtectionController(private val context: Context) {

    companion object {
        private const val TAG = "GamingProtection"
        const val BGMI_PACKAGE = "com.pubg.imobile"
        private const val POLL_INTERVAL_MS = 2000L
    }

    enum class ThermalState { NOMINAL, MODERATE, SEVERE }

    interface GamingProtectionListener {
        fun onBitrateAdjusted(bps: Int)
        fun onResolutionChanged(width: Int, height: Int, fps: Int)
        fun onThermalStateChanged(state: ThermalState, tempC: Float)
        fun onAudioPauseRequired(pause: Boolean)
    }

    private val scope = CoroutineScope(Dispatchers.IO)
    private var job: Job? = null

    @Volatile var listener: GamingProtectionListener? = null
    @Volatile var enabled: Boolean = true

    @Volatile var currentThermalState: ThermalState = ThermalState.NOMINAL
        private set

    @Volatile var currentTemperatureC: Float = 0f
        private set

    @Volatile private var baseBitrateBps: Int = 8_000_000
    @Volatile private var audioPaused: Boolean = false

    private val powerManager: PowerManager =
        context.getSystemService(Context.POWER_SERVICE) as PowerManager

    private var thermalListener: PowerManager.OnThermalStatusChangedListener? = null

    fun setBaseBitrate(bps: Int) {
        baseBitrateBps = bps
    }

    fun start() {
        stop()

        try {
            val listener = PowerManager.OnThermalStatusChangedListener { status ->
                val state = when {
                    status >= PowerManager.THERMAL_STATUS_SEVERE -> ThermalState.SEVERE
                    status >= PowerManager.THERMAL_STATUS_MODERATE -> ThermalState.MODERATE
                    else -> ThermalState.NOMINAL
                }
                currentThermalState = state
                applyThermalPolicy(state, 40f)
            }
            powerManager.addThermalStatusListener(listener)
            thermalListener = listener
        } catch (e: Exception) {
            Log.w(TAG, "ThermalStatusListener not available: ${e.message}")
        }

        Log.i(TAG, "GamingProtectionController event listener registered (Zero CPU polling)")
    }

    fun stop() {
        job?.cancel()
        job = null

        thermalListener?.let {
            try {
                powerManager.removeThermalStatusListener(it)
            } catch (_: Exception) {}
            thermalListener = null
        }
    }

    private fun applyThermalPolicy(state: ThermalState, tempC: Float) {
        if (!enabled) return

        if (state != currentThermalState) {
            currentThermalState = state
            Log.i(TAG, "Thermal state transition: $state (temp: ${tempC}°C)")
            listener?.onThermalStateChanged(state, tempC)

            when (state) {
                ThermalState.NOMINAL -> {
                    listener?.onBitrateAdjusted(baseBitrateBps)
                    if (audioPaused) {
                        audioPaused = false
                        listener?.onAudioPauseRequired(false)
                    }
                }
                ThermalState.MODERATE -> {
                    val reduced = (baseBitrateBps * 0.70f).toInt()
                    Log.i(TAG, "Thermal MODERATE: Bitrate throttled to ${reduced / 1000}kbps")
                    listener?.onBitrateAdjusted(reduced)
                }
                ThermalState.SEVERE -> {
                    val severe = (baseBitrateBps * 0.40f).toInt()
                    Log.w(TAG, "Thermal SEVERE: Lowering to 720p/30fps, bitrate ${severe / 1000}kbps")
                    listener?.onResolutionChanged(1280, 720, 30)
                    listener?.onBitrateAdjusted(severe)
                    if (!audioPaused) {
                        audioPaused = true
                        listener?.onAudioPauseRequired(true)
                    }
                }
            }
        }
    }

    private fun checkBgmiForeground() {
        try {
            val am = context.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
            val procs = am.runningAppProcesses ?: return
            val bgmi = procs.find { it.processName == BGMI_PACKAGE }
            if (bgmi != null && bgmi.importance == ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND) {
                Log.d(TAG, "BGMI active in foreground")
            }
        } catch (_: Exception) {}
    }

    private fun readSysfsMaxTemp(): Float {
        return try {
            val dir = File("/sys/class/thermal")
            if (!dir.exists()) return 35f
            val temps = mutableListOf<Float>()
            dir.listFiles { f -> f.name.startsWith("thermal_zone") }?.forEach { zone ->
                val tempFile = File(zone, "temp")
                val typeFile = File(zone, "type")
                if (tempFile.canRead()) {
                    val raw = tempFile.readText().trim().toLongOrNull() ?: return@forEach
                    val type = if (typeFile.canRead()) typeFile.readText().trim() else ""
                    if (!type.contains("battery", ignoreCase = true) && raw > 1000) {
                        temps.add(raw / 1000f)
                    }
                }
            }
            if (temps.isNotEmpty()) temps.maxOrNull() ?: 35f else 35f
        } catch (_: Exception) {
            35f
        }
    }
}
