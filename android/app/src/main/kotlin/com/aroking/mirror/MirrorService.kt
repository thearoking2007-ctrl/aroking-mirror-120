package com.aroking.mirror

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.IBinder
import android.util.Log

object MirrorSession {
    @Volatile var onProjectionReady: ((MediaProjection) -> Unit)? = null
    @Volatile var onStopRequested: (() -> Unit)? = null
}

/**
 * Foreground service required for MediaProjection on Android 10+.
 *
 * In Android 14+ (HyperOS), getMediaProjection() MUST be invoked strictly after
 * startForeground(..., FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION) has succeeded.
 */
class MirrorService : Service() {

    companion object {
        private const val TAG             = "ArokingService"
        const val ACTION_START            = "com.aroking.mirror.START"
        const val ACTION_STOP             = "com.aroking.mirror.STOP"
        const val EXTRA_RESULT_CODE       = "extra_result_code"
        const val EXTRA_RESULT_DATA       = "extra_result_data"
        private const val NOTIFICATION_ID = 7120
        private const val CHANNEL_ID     = "aroking_mirror_channel"
    }

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
        Log.i(TAG, "MirrorService created")
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                val notification = buildNotification()
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    startForeground(
                        NOTIFICATION_ID,
                        notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
                    )
                } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    startForeground(
                        NOTIFICATION_ID,
                        notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
                    )
                } else {
                    startForeground(NOTIFICATION_ID, notification)
                }
                Log.i(TAG, "Foreground service started with MEDIA_PROJECTION and MICROPHONE types")

                val resultCode = intent.getIntExtra(EXTRA_RESULT_CODE, Activity.RESULT_CANCELED)
                val resultData = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    intent.getParcelableExtra(EXTRA_RESULT_DATA, Intent::class.java)
                } else {
                    @Suppress("DEPRECATION")
                    intent.getParcelableExtra(EXTRA_RESULT_DATA)
                }

                if (resultCode != Activity.RESULT_CANCELED && resultData != null) {
                    try {
                        val mpManager = getSystemService(MediaProjectionManager::class.java)
                        val projection = mpManager.getMediaProjection(resultCode, resultData)
                        if (projection != null) {
                            Log.i(TAG, "MediaProjection successfully acquired in foreground service")
                            MirrorSession.onProjectionReady?.invoke(projection)
                        } else {
                            Log.e(TAG, "MediaProjectionManager returned null")
                        }
                    } catch (e: Exception) {
                        Log.e(TAG, "Failed to getMediaProjection inside service: ${e.message}", e)
                    }
                }
            }
            ACTION_STOP -> {
                MirrorSession.onStopRequested?.invoke()
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf()
                Log.i(TAG, "Foreground service stopped")
            }
        }
        return START_NOT_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        super.onDestroy()
        MirrorSession.onStopRequested?.invoke()
        try {
            stopForeground(STOP_FOREGROUND_REMOVE)
        } catch (_: Exception) {}
        Log.i(TAG, "MirrorService destroyed")
    }

    private fun createNotificationChannel() {
        val channel = NotificationChannel(
            CHANNEL_ID,
            "AROKING MIRROR 120",
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            description = "Screen mirroring session active"
            setShowBadge(false)
        }
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(channel)
    }

    private fun buildNotification(): Notification {
        val stopIntent = Intent(this, MirrorService::class.java).apply { action = ACTION_STOP }
        val stopPi = PendingIntent.getService(
            this, 0, stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
        val openIntent = Intent(this, MainActivity::class.java)
        val openPi = PendingIntent.getActivity(
            this, 0, openIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        return Notification.Builder(this, CHANNEL_ID)
            .setContentTitle("AROKING MIRROR 120")
            .setContentText("Screen mirroring active (120 FPS)")
            .setSmallIcon(android.R.drawable.ic_media_play)
            .setContentIntent(openPi)
            .addAction(
                Notification.Action.Builder(
                    android.R.drawable.ic_delete,
                    "Stop",
                    stopPi
                ).build()
            )
            .setOngoing(true)
            .build()
    }
}
