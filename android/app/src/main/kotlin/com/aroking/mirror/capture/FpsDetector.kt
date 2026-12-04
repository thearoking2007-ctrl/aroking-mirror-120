package com.aroking.mirror.capture

import android.view.Choreographer
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

/**
 * Uses [Choreographer.FrameCallback] to measure the actual display vsync interval
 * and compute a running FPS average over the last 60 frames.
 *
 * Usage:
 *   val detector = FpsDetector()
 *   detector.start()          // must be called on a Looper thread
 *   ...
 *   val fps = detector.detectedFps
 *   detector.stop()
 *
 * [detectedFps] snaps to the nearest standard rate: 30, 60, 90, 120.
 * [refreshRateHz] is the raw computed value.
 */
class FpsDetector {

    companion object {
        private const val WINDOW_SIZE      = 60      // frames to average
        private const val MIN_SAMPLES      = 5       // need at least this many before reporting
        private val STANDARD_RATES = intArrayOf(30, 60, 90, 120)

        /**
         * Snap [rawHz] to the nearest standard refresh rate.
         * Uses a ±10 Hz tolerance window so that e.g. 59.94 → 60.
         */
        fun snapToStandard(rawHz: Float): Int {
            var best = STANDARD_RATES[0]
            var bestDist = Math.abs(rawHz - best)
            for (rate in STANDARD_RATES) {
                val d = Math.abs(rawHz - rate)
                if (d < bestDist) { bestDist = d; best = rate }
            }
            return best
        }
    }

    // --- Public properties ---
    @Volatile var refreshRateHz: Float = 0f
        private set

    @Volatile var detectedFps: Int = 60
        private set

    // --- Internal state ---
    private val frameTimestampsNs = LongArray(WINDOW_SIZE)
    private val writeIdx          = AtomicInteger(0)
    private val sampleCount       = AtomicInteger(0)
    private val lastFrameNs       = AtomicLong(0L)

    @Volatile private var active = false
    private var choreographer: Choreographer? = null

    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!active) return
            onFrame(frameTimeNanos)
            choreographer?.postFrameCallback(this)
        }
    }

    /**
     * Start vsync sampling. Must be called on a thread that has a [Looper]
     * (e.g. main thread, or a HandlerThread).
     */
    fun start() {
        if (active) return
        active = true
        choreographer = Choreographer.getInstance()
        choreographer?.postFrameCallback(frameCallback)
    }

    /**
     * Stop vsync sampling. Safe to call from any thread.
     */
    fun stop() {
        active = false
        choreographer?.removeFrameCallback(frameCallback)
        choreographer = null
    }

    // ----- Internal -----

    private fun onFrame(nowNs: Long) {
        val prevNs = lastFrameNs.getAndSet(nowNs)
        if (prevNs == 0L) return   // first frame — no interval yet

        val idx = writeIdx.getAndUpdate { (it + 1) % WINDOW_SIZE }
        frameTimestampsNs[idx] = nowNs

        val samples = sampleCount.incrementAndGet()
        if (samples < MIN_SAMPLES) return

        // Compute average interval over min(samples, WINDOW_SIZE) entries
        val count = minOf(samples, WINDOW_SIZE)
        recomputeFps(count, nowNs)
    }

    private fun recomputeFps(count: Int, latestNs: Long) {
        // Walk backwards through the ring buffer to find the oldest usable timestamp
        val current = writeIdx.get()
        val oldestIdx = if (count < WINDOW_SIZE) {
            // Buffer not full yet — oldest is index 0
            (current - count + 1 + WINDOW_SIZE) % WINDOW_SIZE
        } else {
            // Full buffer — oldest is one past current writer
            (current + 1) % WINDOW_SIZE
        }
        val oldestNs = frameTimestampsNs[oldestIdx]
        if (oldestNs == 0L || oldestNs >= latestNs) return

        val elapsedNs = latestNs - oldestNs
        val intervals  = count - 1
        if (intervals <= 0) return

        val avgIntervalNs = elapsedNs.toDouble() / intervals
        val rawHz         = 1_000_000_000.0 / avgIntervalNs

        refreshRateHz = rawHz.toFloat()
        detectedFps   = snapToStandard(rawHz.toFloat())
    }
}
