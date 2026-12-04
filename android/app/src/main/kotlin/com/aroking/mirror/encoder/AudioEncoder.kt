package com.aroking.mirror.encoder

import android.annotation.SuppressLint
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.AudioTimestamp
import android.media.MediaRecorder
import android.media.projection.MediaProjection
import android.os.Process
import android.util.Log
import com.aroking.mirror.transport.PacketFramer
import com.aroking.mirror.transport.UsbTransport
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Ultra-low latency, zero-CPU audio streaming via direct raw PCM capture.
 *
 * Captures 16-bit 48kHz stereo PCM via [AudioPlaybackCaptureConfiguration] (API 29+)
 * targeting game and media playback, and streams raw PCM directly over USB.
 *
 * Eliminates all software AAC encoding overhead on the Android CPU.
 */
class AudioEncoder(private val transport: UsbTransport) {

    companion object {
        private const val TAG = "AudioEncoder"
        private const val STREAM_ID = 0x02
        const val SAMPLE_RATE = 48000
        const val CHANNELS = 2
        // 20ms chunk = 48000 * 2 channels * 2 bytes * 0.02s = 1920 bytes
        private const val CHUNK_SIZE = 1920
    }

    private val running = AtomicBoolean(false)
    private var captureThread: Thread? = null

    @Volatile private var audioRecord: AudioRecord? = null
    @Volatile private var currentProjection: MediaProjection? = null

    var isUsingPlaybackCapture: Boolean = false
        private set

    @SuppressLint("MissingPermission")
    fun start(projection: MediaProjection?) {
        stop()
        currentProjection = projection

        val minBuf = AudioRecord.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_IN_STEREO,
            AudioFormat.ENCODING_PCM_16BIT
        )
        val bufferSize = maxOf(minBuf * 2, CHUNK_SIZE * 8)

        val record = tryPlaybackCapture(projection, bufferSize)
            ?: tryMicrophoneCapture(bufferSize)
            ?: run {
                Log.e(TAG, "AudioRecord could not be initialized")
                return
            }

        audioRecord = record
        running.set(true)

        try {
            record.startRecording()
        } catch (e: Exception) {
            Log.e(TAG, "Failed to start AudioRecord: ${e.message}")
            record.release()
            audioRecord = null
            running.set(false)
            return
        }

        captureThread = Thread({
            audioLoop(record, bufferSize)
        }, "aroking-audio-pcm").apply {
            priority = Thread.NORM_PRIORITY
            start()
        }

        Log.i(TAG, "Zero-overhead PCM audio streaming active (PlaybackCapture=$isUsingPlaybackCapture)")
    }

    private fun tryPlaybackCapture(projection: MediaProjection?, bufferSize: Int): AudioRecord? {
        if (projection == null) return null
        return try {
            val config = AudioPlaybackCaptureConfiguration.Builder(projection)
                .addMatchingUsage(AudioAttributes.USAGE_GAME)
                .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
                .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
                .build()

            val record = AudioRecord.Builder()
                .setAudioPlaybackCaptureConfig(config)
                .setAudioFormat(
                    AudioFormat.Builder()
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(SAMPLE_RATE)
                        .setChannelMask(AudioFormat.CHANNEL_IN_STEREO)
                        .build()
                )
                .setBufferSizeInBytes(bufferSize)
                .build()

            if (record.state == AudioRecord.STATE_INITIALIZED) {
                isUsingPlaybackCapture = true
                record
            } else {
                record.release()
                null
            }
        } catch (e: Exception) {
            Log.w(TAG, "AudioPlaybackCapture not supported: ${e.message}")
            null
        }
    }

    @SuppressLint("MissingPermission")
    private fun tryMicrophoneCapture(bufferSize: Int): AudioRecord? {
        return try {
            val record = AudioRecord(
                MediaRecorder.AudioSource.MIC,
                SAMPLE_RATE,
                AudioFormat.CHANNEL_IN_STEREO,
                AudioFormat.ENCODING_PCM_16BIT,
                bufferSize
            )
            if (record.state == AudioRecord.STATE_INITIALIZED) {
                isUsingPlaybackCapture = false
                record
            } else {
                record.release()
                null
            }
        } catch (e: Exception) {
            Log.w(TAG, "Microphone AudioRecord failed: ${e.message}")
            null
        }
    }

    private fun audioLoop(initialRecord: AudioRecord, bufferSize: Int) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_MORE_FAVORABLE)
        val pcm = ByteArray(CHUNK_SIZE)
        val timestamp = AudioTimestamp()
        var record = initialRecord
        var consecutiveErrors = 0

        while (running.get() && !Thread.currentThread().isInterrupted) {
            val read = try {
                record.read(pcm, 0, CHUNK_SIZE, AudioRecord.READ_BLOCKING)
            } catch (_: Exception) {
                -1
            }

            if (read <= 0) {
                consecutiveErrors++
                if (consecutiveErrors >= 30) {
                    consecutiveErrors = 0
                    Log.w(TAG, "AudioRecord consecutive read failures detected. Attempting recovery...")
                    val newRecord = tryPlaybackCapture(currentProjection, bufferSize)
                        ?: tryMicrophoneCapture(bufferSize)
                    if (newRecord != null) {
                        try {
                            record.stop()
                            record.release()
                        } catch (_: Exception) {}
                        try {
                            newRecord.startRecording()
                            record = newRecord
                            audioRecord = newRecord
                            Log.i(TAG, "AudioRecord successfully recovered!")
                        } catch (e: Exception) {
                            Log.e(TAG, "Failed to start recovered AudioRecord: ${e.message}")
                        }
                    }
                }
                try { Thread.sleep(20) } catch (_: InterruptedException) { break }
                continue
            }

            consecutiveErrors = 0

            val timestampUs = if (record.getTimestamp(timestamp, AudioTimestamp.TIMEBASE_MONOTONIC) == AudioRecord.SUCCESS) {
                timestamp.nanoTime / 1000
            } else {
                System.nanoTime() / 1000
            }

            // Stream raw PCM bytes directly with zero encoding delay
            val packet = PacketFramer.buildPacket(
                payload = pcm,
                offset = 0,
                size = read,
                type = PacketFramer.TYPE_AUDIO,
                flags = PacketFramer.FLAG_LAST_IN_ACCESS_UNIT,
                streamId = STREAM_ID,
                timestampUs = timestampUs
            )
            transport.send(packet)
        }
    }

    fun pauseCapture() {
        try {
            audioRecord?.stop()
        } catch (_: Exception) {}
    }

    fun resumeCapture() {
        if (running.get()) {
            try {
                audioRecord?.startRecording()
            } catch (_: Exception) {}
        }
    }

    fun stop() {
        running.set(false)
        captureThread?.interrupt()
        captureThread = null

        try {
            audioRecord?.stop()
            audioRecord?.release()
        } catch (_: Exception) {}
        audioRecord = null
        currentProjection = null

        Log.i(TAG, "AudioEncoder stopped")
    }
}
