package com.aroking.mirror.capture

import android.content.Context
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.projection.MediaProjection
import android.util.DisplayMetrics
import android.util.Log
import android.view.Surface

/**
 * Manages [MediaProjection] + [VirtualDisplay] for screen capture.
 *
 * Feeds frames directly into the hardware [MediaCodec] input [Surface]
 * without intermediate bitmap copy or GPU shader steps.
 */
class ScreenCaptureManager(private val context: Context) {

    companion object {
        private const val TAG = "ScreenCaptureManager"
        private const val VIRTUAL_DISPLAY_NAME = "ArokingMirror"
    }

    @Volatile private var virtualDisplay: VirtualDisplay? = null
    @Volatile private var mediaProjection: MediaProjection? = null

    @Volatile var captureWidth: Int = 0
        private set
    @Volatile var captureHeight: Int = 0
        private set

    val isActive: Boolean get() = virtualDisplay != null

    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            Log.w(TAG, "MediaProjection revoked externally")
            stop()
        }
    }

    /**
     * Start screen capture into the provided encoder input [Surface].
     *
     * @param projection Granted [MediaProjection] token from system permission dialog
     * @param surface MediaCodec input surface
     * @param width Frame width (e.g. 1280 or 1920)
     * @param height Frame height (e.g. 720 or 1080)
     * @param dpi Screen density DPI
     */
    fun start(
        projection: MediaProjection,
        surface: Surface,
        width: Int,
        height: Int,
        dpi: Int = context.resources.displayMetrics.densityDpi
    ) {
        stop()

        mediaProjection = projection
        projection.registerCallback(
            projectionCallback,
            android.os.Handler(android.os.Looper.getMainLooper())
        )

        captureWidth = width
        captureHeight = height

        Log.i(TAG, "Creating VirtualDisplay ${width}x${height} @ ${dpi}dpi")

        virtualDisplay = projection.createVirtualDisplay(
            VIRTUAL_DISPLAY_NAME,
            width,
            height,
            dpi,
            DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
            surface,
            object : VirtualDisplay.Callback() {
                override fun onPaused()  { Log.d(TAG, "VirtualDisplay paused") }
                override fun onResumed() { Log.d(TAG, "VirtualDisplay resumed") }
                override fun onStopped() { Log.d(TAG, "VirtualDisplay stopped") }
            },
            null
        )

        Log.i(TAG, "VirtualDisplay created: ${virtualDisplay != null}")
    }

    fun updateDisplay(newSurface: Surface, newWidth: Int, newHeight: Int, dpi: Int = context.resources.displayMetrics.densityDpi) {
        captureWidth = newWidth
        captureHeight = newHeight
        try {
            virtualDisplay?.surface = newSurface
            virtualDisplay?.resize(newWidth, newHeight, dpi)
            Log.i(TAG, "VirtualDisplay resized to ${newWidth}x${newHeight} for orientation switch")
        } catch (e: Exception) {
            Log.w(TAG, "Failed to resize VirtualDisplay: ${e.message}")
        }
    }

    private var displayListener: DisplayManager.DisplayListener? = null

    fun startOrientationMonitoring(onOrientationChanged: (isLandscape: Boolean) -> Unit) {
        val dm = context.getSystemService(DisplayManager::class.java) ?: return
        val wm = context.getSystemService(android.view.WindowManager::class.java) ?: return
        var lastIsLandscape: Boolean? = null

        val listener = object : DisplayManager.DisplayListener {
            override fun onDisplayChanged(displayId: Int) {
                if (displayId == android.view.Display.DEFAULT_DISPLAY) {
                    val metrics = DisplayMetrics()
                    wm.defaultDisplay.getRealMetrics(metrics)
                    val isLandscape = metrics.widthPixels > metrics.heightPixels
                    if (lastIsLandscape == null) {
                        lastIsLandscape = isLandscape
                    } else if (lastIsLandscape != isLandscape) {
                        lastIsLandscape = isLandscape
                        Log.i(TAG, "Display orientation switched to: ${if (isLandscape) "LANDSCAPE" else "PORTRAIT"}")
                        onOrientationChanged(isLandscape)
                    }
                }
            }
            override fun onDisplayAdded(displayId: Int) {}
            override fun onDisplayRemoved(displayId: Int) {}
        }
        dm.registerDisplayListener(listener, android.os.Handler(android.os.Looper.getMainLooper()))
        displayListener = listener
    }

    /** Stop capture and release VirtualDisplay. */
    fun stop() {
        displayListener?.let {
            val dm = context.getSystemService(DisplayManager::class.java)
            try { dm?.unregisterDisplayListener(it) } catch (_: Exception) {}
            displayListener = null
        }

        try {
            virtualDisplay?.release()
        } catch (e: Exception) {
            Log.w(TAG, "Error releasing VirtualDisplay: ${e.message}")
        }
        virtualDisplay = null

        try {
            mediaProjection?.unregisterCallback(projectionCallback)
            mediaProjection?.stop()
        } catch (_: Exception) {}
        mediaProjection = null

        Log.i(TAG, "VirtualDisplay and MediaProjection released")
    }
}
