package com.aroking.mirror.transport

import android.util.Log
import java.io.BufferedOutputStream
import java.io.IOException
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/**
 * High-speed USB transport layer using ADB TCP port forwarding.
 *
 * Android listens on port 7120 via [ServerSocket].
 * Windows receiver connects to 127.0.0.1:7120 after:
 *   adb forward tcp:7120 tcp:7120
 */
class UsbTransport(
    private val port: Int = 7120,
    private val onConnectionChanged: (Boolean) -> Unit = {}
) {
    var onKeyframeRequested: (() -> Unit)? = null

    companion object {
        private const val TAG = "UsbTransport"
        private const val SEND_BUFFER_SIZE = 512 * 1024  // 512 KB TCP buffer
        private const val MAX_QUEUE_DEPTH = 256
        private const val STREAM_VIDEO = 0x01
    }

    private val running = AtomicBoolean(false)
    private val connected = AtomicBoolean(false)

    @Volatile private var serverSocket: ServerSocket? = null
    @Volatile private var clientSocket: Socket? = null
    @Volatile private var outputStream: BufferedOutputStream? = null

    private var acceptThread: Thread? = null
    private var sendThread: Thread? = null

    private val packetQueue = ArrayDeque<ByteArray>(MAX_QUEUE_DEPTH)
    private val queueLock = Object()

    val bytesSentTotal = AtomicLong(0L)
    @Volatile var currentBitrateKbps: Long = 0L
        private set

    private var lastBitrateCalcTime = System.currentTimeMillis()
    private var lastBytesCount = 0L

    val isConnected: Boolean get() = connected.get()

    fun start() {
        if (running.getAndSet(true)) return
        Log.i(TAG, "Starting UsbTransport on port $port")

        acceptThread = Thread({
            acceptLoop()
        }, "aroking-usb-accept").apply {
            priority = Thread.NORM_PRIORITY
            start()
        }
    }

    fun stop() {
        running.set(false)
        connected.set(false)
        try { clientSocket?.close() } catch (_: Exception) {}
        try { serverSocket?.close() } catch (_: Exception) {}
        acceptThread?.interrupt()
        sendThread?.interrupt()
        acceptThread = null
        sendThread = null
        Log.i(TAG, "UsbTransport stopped")
    }

    /** Non-blocking enqueue of pre-built packet. Drops oldest and requests keyframe on backlog. */
    fun send(packet: ByteArray) {
        if (!connected.get()) return
        synchronized(queueLock) {
            if (packetQueue.size >= MAX_QUEUE_DEPTH) {
                packetQueue.removeFirstOrNull()
                onKeyframeRequested?.invoke()
            }
            packetQueue.addLast(packet)
            queueLock.notify()
        }
    }

    /** Zero-copy transmission from ByteBuffer slice. */
    fun sendDirect(
        type: Byte,
        flags: Byte,
        streamId: Int,
        timestampUs: Long,
        buf: ByteBuffer,
        offset: Int,
        size: Int
    ) {
        if (!connected.get()) return
        val packet = PacketFramer.buildPacketDirect(
            type = type,
            flags = flags,
            streamId = streamId,
            timestampUs = timestampUs,
            payload = buf,
            offset = offset,
            size = size
        )
        send(packet)
    }

    private fun acceptLoop() {
        while (running.get()) {
            try {
                val ss = ServerSocket().apply {
                    reuseAddress = true
                    bind(java.net.InetSocketAddress("127.0.0.1", port), 4)
                    soTimeout = 2000
                }
                serverSocket = ss
                Log.i(TAG, "Listening for Windows receiver on 127.0.0.1:$port (USB only)...")

                while (running.get()) {
                    try {
                        val client = ss.accept()
                        client.tcpNoDelay = true
                        client.sendBufferSize = SEND_BUFFER_SIZE
                        clientSocket = client
                        outputStream = BufferedOutputStream(client.getOutputStream(), SEND_BUFFER_SIZE)
                        connected.set(true)
                        Log.i(TAG, "Windows receiver connected: ${client.remoteSocketAddress}")
                        onConnectionChanged(true)
                        onKeyframeRequested?.invoke()

                        startSendThread()
                        monitorConnection(client)

                        connected.set(false)
                        onConnectionChanged(false)
                        Log.i(TAG, "Windows receiver disconnected")
                    } catch (_: java.net.SocketTimeoutException) {
                        // normal accept timeout to check running flag
                    }
                }
                ss.close()
            } catch (e: IOException) {
                if (running.get()) {
                    Log.w(TAG, "Socket accept error: ${e.message}")
                    try { Thread.sleep(1000) } catch (_: InterruptedException) { break }
                }
            }
        }
    }

    private fun startSendThread() {
        sendThread?.interrupt()
        sendThread = Thread({
            sendLoop()
        }, "aroking-usb-send").apply {
            priority = Thread.NORM_PRIORITY - 2 // Below game priority
            start()
        }
    }

    private fun sendLoop() {
        while (connected.get() && !Thread.currentThread().isInterrupted) {
            val packet: ByteArray? = synchronized(queueLock) {
                while (packetQueue.isEmpty() && connected.get()) {
                    queueLock.wait(50)
                }
                packetQueue.removeFirstOrNull()
            }

            packet?.let {
                try {
                    val os = outputStream ?: return@let
                    os.write(it)
                    val hasMore = synchronized(queueLock) { packetQueue.isNotEmpty() }
                    if (!hasMore) {
                        os.flush()
                    }
                    bytesSentTotal.addAndGet(it.size.toLong())
                    trackBandwidth(it.size.toLong())
                } catch (e: IOException) {
                    Log.w(TAG, "Send failed: ${e.message}")
                    connected.set(false)
                    try { clientSocket?.close() } catch (_: Exception) {}
                }
            }
        }
    }

    private fun monitorConnection(socket: Socket) {
        try {
            val input = socket.getInputStream()
            val buf = ByteArray(16)
            while (connected.get() && running.get()) {
                val n = input.read(buf)
                if (n < 0) break // EOF from receiver
                if (n > 0) {
                    // Receiver sent request (e.g. keyframe trigger)
                    onKeyframeRequested?.invoke()
                }
            }
        } catch (_: IOException) {}
    }

    private fun trackBandwidth(bytes: Long) {
        val now = System.currentTimeMillis()
        val elapsed = now - lastBitrateCalcTime
        if (elapsed >= 500) {
            val total = bytesSentTotal.get()
            currentBitrateKbps = (total - lastBytesCount) * 8 / elapsed
            lastBytesCount = total
            lastBitrateCalcTime = now
        }
    }
}
