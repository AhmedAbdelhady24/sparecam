package com.sparecam.android.protocol

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.StandardCharsets

enum class MessageType(val code: Int) {
    Hello(1),
    Video(2),
    Audio(3),
    Control(4),
    Ping(5),
    Pong(6),
    PairReject(7);

    companion object {
        fun from(code: Int): MessageType =
            entries.firstOrNull { it.code == code } ?: error("unknown message type")
    }
}

sealed class StreamMessage {
    data class Hello(val fields: Map<String, JsonValue>) : StreamMessage()
    data class Video(val ptsUs: Long, val width: Int, val height: Int, val jpeg: ByteArray) : StreamMessage()
    data class Audio(val ptsUs: Long, val sampleRate: Int, val channels: Int, val pcm: ByteArray) : StreamMessage()
    data class Control(val fields: Map<String, JsonValue>) : StreamMessage()
    data object Ping : StreamMessage()
    data object Pong : StreamMessage()
    data class PairReject(val reason: String) : StreamMessage()
}

data class ControlState(
    var facing: String = "back",
    var torch: Boolean = false,
    var rotation: Int = 0,
    var zoom: Double = 1.0,
    var ev: Double = 0.0,
    var whiteBalance: String = "auto",
    var preset: String = "balanced",
    var width: Int = 1280,
    var height: Int = 720,
    var fps: Int = 24,
    var jpegQuality: Int = 60,
    var mic: Boolean = true,
    var buffer: String = "latest",
    var mirror: Boolean = false,
    var deskView: Boolean = false,
    var deskPreset: String = "custom",
    var deskX0: Double = 0.0,
    var deskY0: Double = 0.0,
    var deskX1: Double = 1.0,
    var deskY1: Double = 0.0,
    var deskX2: Double = 1.0,
    var deskY2: Double = 1.0,
    var deskX3: Double = 0.0,
    var deskY3: Double = 1.0,
    var deskFallback: Boolean = false,
) {
    fun normalizedRotation(): Int {
        val degrees = ((rotation % 360) + 360) % 360
        return if (degrees == 90 || degrees == 180 || degrees == 270) degrees else 0
    }

    fun applyPreset() {
        when (preset) {
            "latency" -> {
                width = 640
                height = 480
                fps = 15
                jpegQuality = 45
                buffer = "latest"
            }
            "quality" -> {
                width = 1920
                height = 1080
                fps = 30
                jpegQuality = 80
                buffer = "latest"
            }
            else -> {
                preset = "balanced"
                width = 1280
                height = 720
                fps = 24
                jpegQuality = 60
                buffer = "latest"
            }
        }
    }

    fun fields(): List<Pair<String, Any?>> = listOf(
        "type" to "set",
        "facing" to facing,
        "torch" to torch,
        "rotation" to normalizedRotation(),
        "zoom" to zoom,
        "ev" to ev,
        "wb" to whiteBalance,
        "preset" to preset,
        "width" to width,
        "height" to height,
        "fps" to fps,
        "jpegQuality" to jpegQuality,
        "mic" to mic,
        "buffer" to buffer,
        "mirror" to mirror,
        "deskView" to deskView,
        "deskPreset" to deskPreset,
        "deskX0" to deskX0,
        "deskY0" to deskY0,
        "deskX1" to deskX1,
        "deskY1" to deskY1,
        "deskX2" to deskX2,
        "deskY2" to deskY2,
        "deskX3" to deskX3,
        "deskY3" to deskY3,
        "deskFallback" to deskFallback,
    )

    companion object {
        fun fromJson(fields: Map<String, JsonValue>): ControlState {
            val state = ControlState()
            fields["facing"]?.let { state.facing = it.asString() }
            fields["torch"]?.let { state.torch = it.asBool() }
            fields["rotation"]?.let { state.rotation = it.asInt() }
            fields["zoom"]?.let { state.zoom = it.asDouble() }
            fields["ev"]?.let { state.ev = it.asDouble() }
            fields["wb"]?.let { state.whiteBalance = it.asString() }
            fields["preset"]?.let { state.preset = it.asString() }
            fields["width"]?.let { state.width = it.asInt() }
            fields["height"]?.let { state.height = it.asInt() }
            fields["fps"]?.let { state.fps = it.asInt() }
            fields["jpegQuality"]?.let { state.jpegQuality = it.asInt() }
            fields["mic"]?.let { state.mic = it.asBool() }
            fields["buffer"]?.let { state.buffer = it.asString() }
            fields["mirror"]?.let { state.mirror = it.asBool() }
            fields["deskView"]?.let { state.deskView = it.asBool() }
            fields["deskPreset"]?.let { state.deskPreset = it.asString() }
            fields["deskX0"]?.let { state.deskX0 = it.asDouble() }
            fields["deskY0"]?.let { state.deskY0 = it.asDouble() }
            fields["deskX1"]?.let { state.deskX1 = it.asDouble() }
            fields["deskY1"]?.let { state.deskY1 = it.asDouble() }
            fields["deskX2"]?.let { state.deskX2 = it.asDouble() }
            fields["deskY2"]?.let { state.deskY2 = it.asDouble() }
            fields["deskX3"]?.let { state.deskX3 = it.asDouble() }
            fields["deskY3"]?.let { state.deskY3 = it.asDouble() }
            fields["deskFallback"]?.let { state.deskFallback = it.asBool() }
            return state
        }
    }
}

object FrameCodec {
    const val MAX_BODY = 8_000_000

    fun encodeHelloDesktop(name: String, pairing: String, version: Int = 1): ByteArray =
        frame(
            MessageType.Hello,
            json(
                listOf(
                    "role" to "desktop",
                    "name" to name,
                    "version" to version,
                    "pairing" to pairing,
                ),
            ),
        )

    fun encodeHelloPhone(
        name: String,
        width: Int,
        height: Int,
        fps: Int,
        audio: Boolean,
        version: Int = 1,
    ): ByteArray = frame(
        MessageType.Hello,
        json(
            listOf(
                "role" to "phone",
                "name" to name,
                "version" to version,
                "width" to width,
                "height" to height,
                "fps" to fps,
                "audio" to audio,
            ),
        ),
    )

    fun encodeControl(state: ControlState): ByteArray =
        frame(MessageType.Control, json(state.fields()))

    fun encodeVideo(ptsUs: Long, width: Int, height: Int, jpeg: ByteArray): ByteArray {
        val payload = ByteBuffer.allocate(12 + jpeg.size).order(ByteOrder.LITTLE_ENDIAN)
        payload.putLong(ptsUs)
        payload.putShort(width.toShort())
        payload.putShort(height.toShort())
        payload.put(jpeg)
        return frame(MessageType.Video, payload.array())
    }

    fun encodeAudio(ptsUs: Long, sampleRate: Int, channels: Int, pcm: ByteArray): ByteArray {
        val payload = ByteBuffer.allocate(14 + pcm.size).order(ByteOrder.LITTLE_ENDIAN)
        payload.putLong(ptsUs)
        payload.putInt(sampleRate)
        payload.putShort(channels.toShort())
        payload.put(pcm)
        return frame(MessageType.Audio, payload.array())
    }

    fun encodePing(): ByteArray = frame(MessageType.Ping, ByteArray(0))
    fun encodePong(): ByteArray = frame(MessageType.Pong, ByteArray(0))
    fun encodePairReject(reason: String): ByteArray =
        frame(MessageType.PairReject, json(listOf("reason" to reason)))

    fun encodeBeacon(name: String, port: Int, id: String, version: Int = 1): ByteArray =
        FlatJson.encode(
            listOf(
                "app" to "sparecam",
                "v" to version,
                "name" to name,
                "port" to port,
                "id" to id,
            ),
        ).toByteArray(StandardCharsets.UTF_8)

    fun decodeAll(blob: ByteArray): List<StreamMessage> {
        val messages = mutableListOf<StreamMessage>()
        var offset = 0
        while (offset < blob.size) {
            if (offset + 4 > blob.size) error("truncated length")
            val length = ByteBuffer.wrap(blob, offset, 4).order(ByteOrder.LITTLE_ENDIAN).int
            offset += 4
            if (length < 1 || length > MAX_BODY) error("bad length")
            if (offset + length > blob.size) error("truncated body")
            val type = MessageType.from(blob[offset].toInt() and 0xFF)
            val payload = blob.copyOfRange(offset + 1, offset + length)
            offset += length
            messages += decode(type, payload)
        }
        return messages
    }

    fun frame(type: MessageType, payload: ByteArray): ByteArray {
        val rest = 1 + payload.size
        val message = ByteBuffer.allocate(4 + rest).order(ByteOrder.LITTLE_ENDIAN)
        message.putInt(rest)
        message.put(type.code.toByte())
        message.put(payload)
        return message.array()
    }

    private fun json(fields: List<Pair<String, Any?>>): ByteArray =
        FlatJson.encode(fields).toByteArray(StandardCharsets.UTF_8)

    private fun decode(type: MessageType, payload: ByteArray): StreamMessage = when (type) {
        MessageType.Hello -> StreamMessage.Hello(FlatJson.parse(payload.toString(StandardCharsets.UTF_8)))
        MessageType.Control -> StreamMessage.Control(FlatJson.parse(payload.toString(StandardCharsets.UTF_8)))
        MessageType.PairReject -> StreamMessage.PairReject(
            FlatJson.parse(payload.toString(StandardCharsets.UTF_8)).getValue("reason").asString(),
        )
        MessageType.Ping -> StreamMessage.Ping
        MessageType.Pong -> StreamMessage.Pong
        MessageType.Video -> {
            val buffer = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
            val pts = buffer.long
            val width = buffer.short.toInt() and 0xFFFF
            val height = buffer.short.toInt() and 0xFFFF
            val jpeg = ByteArray(payload.size - 12)
            buffer.get(jpeg)
            StreamMessage.Video(pts, width, height, jpeg)
        }
        MessageType.Audio -> {
            val buffer = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
            val pts = buffer.long
            val rate = buffer.int
            val channels = buffer.short.toInt() and 0xFFFF
            val pcm = ByteArray(payload.size - 14)
            buffer.get(pcm)
            StreamMessage.Audio(pts, rate, channels, pcm)
        }
    }
}
