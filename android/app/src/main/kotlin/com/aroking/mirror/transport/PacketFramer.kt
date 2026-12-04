package com.aroking.mirror.transport

import java.io.OutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicInteger

/**
 * Binary packet framer for AROKING MIRROR 120 streaming protocol.
 *
 * Frame layout (23-byte header + N-byte payload + 2-byte CRC16):
 * [ MAGIC(4) | TYPE(1) | FLAGS(1) | STREAM_ID(1) | SEQ(4) | TIMESTAMP_US(8) | SIZE(4) | PAYLOAD(N) | CRC16(2) ]
 *
 * MAGIC = 0x41524B4D ("ARKM")
 */
class PacketFramer(private val outputStream: OutputStream) {

    companion object {
        const val MAGIC: Int = 0x41524B4D

        const val TYPE_VIDEO:   Byte = 0x01
        const val TYPE_AUDIO:   Byte = 0x02
        const val TYPE_CONTROL: Byte = 0x03
        const val TYPE_STATS:   Byte = 0x04

        const val FLAG_KEYFRAME:            Byte = 0x01
        const val FLAG_LAST_IN_ACCESS_UNIT: Byte = 0x02
        const val FLAG_HARDWARE_ENCODED:    Byte = 0x04

        const val HEADER_SIZE = 23
        const val TRAILER_SIZE = 2

        private val seqVideo = AtomicInteger(0)
        private val seqAudio = AtomicInteger(0)

        fun crc16(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Int {
            var crc = 0xFFFF
            val end = offset + length
            for (i in offset until end) {
                crc = crc xor ((data[i].toInt() and 0xFF) shl 8)
                repeat(8) {
                    crc = if (crc and 0x8000 != 0) (crc shl 1) xor 0x1021 else crc shl 1
                    crc = crc and 0xFFFF
                }
            }
            return crc
        }

        fun buildPacketDirect(
            type: Byte,
            flags: Byte,
            streamId: Int,
            timestampUs: Long,
            payload: ByteBuffer,
            offset: Int,
            size: Int
        ): ByteArray {
            val totalSize = HEADER_SIZE + size + TRAILER_SIZE
            val buf = ByteBuffer.allocate(totalSize).order(ByteOrder.BIG_ENDIAN)

            val seq = if (type == TYPE_VIDEO) seqVideo.getAndIncrement() else seqAudio.getAndIncrement()

            // Header
            buf.putInt(MAGIC)
            buf.put(type)
            buf.put(flags)
            buf.put(streamId.toByte())
            buf.putInt(seq)
            buf.putLong(timestampUs)
            buf.putInt(size)

            // Payload
            val savedPos = payload.position()
            val savedLimit = payload.limit()
            payload.position(offset)
            payload.limit(offset + size)
            buf.put(payload)
            payload.position(savedPos)
            payload.limit(savedLimit)

            // CRC16 over Header + Payload
            val crc = crc16(buf.array(), 0, HEADER_SIZE + size)
            buf.putShort(crc.toShort())

            return buf.array()
        }

        fun buildPacket(
            payload: ByteArray,
            offset: Int,
            size: Int,
            type: Byte,
            flags: Byte,
            streamId: Int,
            timestampUs: Long
        ): ByteArray {
            val totalSize = HEADER_SIZE + size + TRAILER_SIZE
            val buf = ByteBuffer.allocate(totalSize).order(ByteOrder.BIG_ENDIAN)

            val seq = if (type == TYPE_VIDEO) seqVideo.getAndIncrement() else seqAudio.getAndIncrement()

            buf.putInt(MAGIC)
            buf.put(type)
            buf.put(flags)
            buf.put(streamId.toByte())
            buf.putInt(seq)
            buf.putLong(timestampUs)
            buf.putInt(size)

            buf.put(payload, offset, size)

            val crc = crc16(buf.array(), 0, HEADER_SIZE + size)
            buf.putShort(crc.toShort())

            return buf.array()
        }
    }

    fun writePacket(
        type: Byte,
        flags: Byte,
        streamId: Int,
        timestampUs: Long,
        payload: ByteArray,
        offset: Int,
        size: Int
    ) {
        val bytes = buildPacket(payload, offset, size, type, flags, streamId, timestampUs)
        outputStream.write(bytes)
    }

    fun flush() {
        outputStream.flush()
    }
}
