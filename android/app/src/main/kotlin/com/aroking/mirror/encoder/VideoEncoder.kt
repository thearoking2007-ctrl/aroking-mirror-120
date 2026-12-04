package com.aroking.mirror.encoder

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import android.view.Surface
import com.aroking.mirror.transport.PacketFramer
import com.aroking.mirror.transport.UsbTransport
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

/**
 * Hardware H.264 / H.265 video encoder using MediaCodec asynchronous callback API.
 *
 * Pipeline:
 *   VirtualDisplay -> [inputSurface] -> Hardware MediaCodec -> PacketFramer -> UsbTransport
 *
 * Direct hardware encoding path:
 *   - No bitmap allocations
 *   - No CPU image conversions
 *   - CBR bitrate mode for deterministic latency
 *   - Zero B-frames, 1-second I-frame interval
 */
class VideoEncoder(
    private val transport: UsbTransport,
    private val onEncoderError: (Exception) -> Unit = {}
) {
    companion object {
        private const val TAG = "VideoEncoder"
        private const val STREAM_ID = 0x01
        const val DEFAULT_BITRATE = 8_000_000
        const val DEFAULT_FPS = 60
        const val DEFAULT_WIDTH = 1280
        const val DEFAULT_HEIGHT = 720
    }

    data class Config(
        val width: Int = DEFAULT_WIDTH,
        val height: Int = DEFAULT_HEIGHT,
        val fps: Int = DEFAULT_FPS,
        val bitrateBps: Int = DEFAULT_BITRATE,
        val useH265: Boolean = false
    )

    private val running = AtomicBoolean(false)
    @Volatile private var codec: MediaCodec? = null

    @Volatile var inputSurface: Surface? = null
        private set

    val encodedFrameCount = AtomicInteger(0)
    val lastOutputTimestampUs = AtomicLong(0L)

    var isHardwareEncoded: Boolean = true
        private set

    @Volatile private var cachedCodecConfig: ByteArray? = null
    @Volatile private var encoderThread: HandlerThread? = null

    private var currentConfig = Config()

    /**
     * Checks if a genuine hardware encoder is available for the given MIME type.
     */
    fun findHardwareEncoder(mimeType: String): String? {
        val list = MediaCodecList(MediaCodecList.REGULAR_CODECS)
        for (info in list.codecInfos) {
            if (!info.isEncoder) continue
            if (info.isSoftwareOnly) continue
            if (info.supportedTypes.contains(mimeType)) {
                Log.i(TAG, "Hardware encoder detected: ${info.name} for $mimeType")
                return info.name
            }
        }
        return null
    }

    fun start(config: Config = Config()): Boolean {
        stop()
        currentConfig = config
        encodedFrameCount.set(0)

        val preferredMime = if (config.useH265) MediaFormat.MIMETYPE_VIDEO_HEVC
                            else MediaFormat.MIMETYPE_VIDEO_AVC

        val hwCodecName = findHardwareEncoder(preferredMime)
            ?: findHardwareEncoder(MediaFormat.MIMETYPE_VIDEO_AVC)

        val mime = if (hwCodecName != null && hwCodecName.contains("hevc", ignoreCase = true)) {
            MediaFormat.MIMETYPE_VIDEO_HEVC
        } else {
            MediaFormat.MIMETYPE_VIDEO_AVC
        }

        isHardwareEncoded = (hwCodecName != null)

        val mediaCodec: MediaCodec = try {
            if (hwCodecName != null) {
                MediaCodec.createByCodecName(hwCodecName)
            } else {
                Log.w(TAG, "Hardware encoder not found; creating default encoder for $mime")
                MediaCodec.createEncoderByType(mime)
            }
        } catch (e: Exception) {
            Log.e(TAG, "Failed to instantiate MediaCodec: ${e.message}")
            onEncoderError(e)
            return false
        }

        val format = MediaFormat.createVideoFormat(mime, config.width, config.height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, config.bitrateBps)
            setInteger(MediaFormat.KEY_FRAME_RATE, config.fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
            setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR)
            setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0)

            if (mime == MediaFormat.MIMETYPE_VIDEO_AVC) {
                setInteger(MediaFormat.KEY_PROFILE, MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline)
                setInteger(MediaFormat.KEY_LEVEL, MediaCodecInfo.CodecProfileLevel.AVCLevel41)
            }

            // Instruct hardware encoder to prepend SPS/PPS headers to every sync/IDR frame
            try { setInteger(MediaFormat.KEY_PREPEND_HEADER_TO_SYNC_FRAMES, 1) } catch (_: Exception) {}
            try { setInteger("prepend-sps-pps-to-idr-frames", 1) } catch (_: Exception) {}

            // Priority hint: 0 = realtime priority for screen mirroring display
            setInteger(MediaFormat.KEY_PRIORITY, 0)
            try { setInteger("latency", 0) } catch (_: Exception) {}
        }

        // Dedicated background HandlerThread ensures zero UI thread jitter on frame dispatch
        val thread = HandlerThread("aroking-video-enc", Process.THREAD_PRIORITY_URGENT_DISPLAY)
        thread.start()
        encoderThread = thread
        val handler = Handler(thread.looper)

        mediaCodec.setCallback(object : MediaCodec.Callback() {
            override fun onInputBufferAvailable(codec: MediaCodec, index: Int) {
                // Input is driven via Surface
            }

            override fun onOutputBufferAvailable(
                codec: MediaCodec,
                index: Int,
                info: MediaCodec.BufferInfo
            ) {
                if (!running.get()) {
                    codec.releaseOutputBuffer(index, false)
                    return
                }

                val buf = codec.getOutputBuffer(index)
                if (buf == null || info.size == 0) {
                    codec.releaseOutputBuffer(index, false)
                    return
                }

                val isKeyframe = (info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0
                val isConfig = (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0

                if (isConfig) {
                    // Cache SPS/PPS parameter sets for standalone keyframe assembly
                    val configBytes = ByteArray(info.size)
                    val origPos = buf.position()
                    buf.position(info.offset)
                    buf.get(configBytes)
                    buf.position(origPos)
                    cachedCodecConfig = configBytes
                    Log.i(TAG, "Cached SPS/PPS codec config: ${configBytes.size} bytes")

                    // DO NOT send isConfig alone over the wire as a video frame.
                    // Parameter sets are prepended to the actual IDR picture frame below.
                    codec.releaseOutputBuffer(index, false)
                    return
                }

                var flags: Byte = PacketFramer.FLAG_LAST_IN_ACCESS_UNIT
                if (isKeyframe) flags = (flags.toInt() or PacketFramer.FLAG_KEYFRAME.toInt()).toByte()
                if (isHardwareEncoded) flags = (flags.toInt() or PacketFramer.FLAG_HARDWARE_ENCODED.toInt()).toByte()

                val cfg = cachedCodecConfig
                val needPrepend = isKeyframe && cfg != null && !hasSps(buf, info.offset, info.size)

                if (needPrepend && cfg != null) {
                    // Prepend SPS/PPS to IDR frame for guaranteed single-packet keyframe decoding
                    val totalSize = cfg.size + info.size
                    val merged = ByteArray(totalSize)
                    System.arraycopy(cfg, 0, merged, 0, cfg.size)
                    val origPos = buf.position()
                    buf.position(info.offset)
                    buf.get(merged, cfg.size, info.size)
                    buf.position(origPos)

                    val packet = PacketFramer.buildPacket(
                        payload = merged,
                        offset = 0,
                        size = totalSize,
                        type = PacketFramer.TYPE_VIDEO,
                        flags = flags,
                        streamId = STREAM_ID,
                        timestampUs = info.presentationTimeUs
                    )
                    transport.send(packet)
                } else {
                    transport.sendDirect(
                        type = PacketFramer.TYPE_VIDEO,
                        flags = flags,
                        streamId = STREAM_ID,
                        timestampUs = info.presentationTimeUs,
                        buf = buf,
                        offset = info.offset,
                        size = info.size
                    )
                }

                encodedFrameCount.incrementAndGet()
                lastOutputTimestampUs.set(info.presentationTimeUs)
                codec.releaseOutputBuffer(index, false)
            }

            override fun onError(codec: MediaCodec, e: MediaCodec.CodecException) {
                Log.e(TAG, "MediaCodec runtime error: ${e.message}")
                onEncoderError(e)
            }

            override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) {
                Log.i(TAG, "Encoder output format changed: $format")
            }
        }, handler)

        try {
            mediaCodec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            inputSurface = mediaCodec.createInputSurface()
            mediaCodec.start()
            codec = mediaCodec
            running.set(true)

            // Set background priority to keep game smooth
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND)

            Log.i(TAG, "VideoEncoder successfully started: ${config.width}x${config.height} @ ${config.fps}fps, ${config.bitrateBps / 1000}kbps")
            return true
        } catch (e: Exception) {
            Log.e(TAG, "Failed to start MediaCodec: ${e.message}", e)
            mediaCodec.release()
            onEncoderError(e)
            return false
        }
    }

    fun setBitrate(bps: Int) {
        currentConfig = currentConfig.copy(bitrateBps = bps)
        if (!running.get()) return
        val bundle = Bundle().apply {
            putInt(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, bps)
        }
        try {
            codec?.setParameters(bundle)
            Log.d(TAG, "Runtime bitrate updated: ${bps / 1000} kbps")
        } catch (e: Exception) {
            Log.w(TAG, "setBitrate failed: ${e.message}")
        }
    }

    fun requestKeyframe() {
        if (!running.get()) return
        val bundle = Bundle().apply {
            putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
        }
        try {
            codec?.setParameters(bundle)
        } catch (_: Exception) {}
    }

    private fun hasSps(buf: java.nio.ByteBuffer, offset: Int, size: Int): Boolean {
        val searchLen = minOf(size - 4, 64)
        if (searchLen <= 0) return false
        val orig = buf.position()
        try {
            buf.position(offset)
            val temp = ByteArray(searchLen + 4)
            buf.get(temp, 0, temp.size)
            for (i in 0 until searchLen) {
                if (temp[i] == 0.toByte() && temp[i + 1] == 0.toByte()) {
                    val nal = if (temp[i + 2] == 1.toByte()) {
                        temp[i + 3].toInt() and 0x1F
                    } else if (temp[i + 2] == 0.toByte() && temp[i + 3] == 1.toByte() && i + 4 < temp.size) {
                        temp[i + 4].toInt() and 0x1F
                    } else {
                        -1
                    }
                    if (nal == 7) return true // Found SPS
                }
            }
        } catch (_: Exception) {
        } finally {
            buf.position(orig)
        }
        return false
    }

    fun stop() {
        if (!running.compareAndSet(true, false)) return
        cachedCodecConfig = null
        try {
            codec?.stop()
            codec?.release()
        } catch (e: Exception) {
            Log.w(TAG, "Error stopping codec: ${e.message}")
        }
        codec = null
        try {
            inputSurface?.release()
        } catch (_: Exception) {}
        inputSurface = null

        encoderThread?.quitSafely()
        encoderThread = null

        Log.i(TAG, "VideoEncoder stopped")
    }
}
