package com.sparecam.android.protocol

import java.io.File
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FrameCodecTest {
    @Test
    fun goldenFixtureRoundTrips() {
        val golden = listOf(
            File("../../protocol/fixtures/golden.bin"),
            File("protocol/fixtures/golden.bin"),
            File("../protocol/fixtures/golden.bin"),
        ).first { it.exists() }.readBytes()
        val messages = FrameCodec.decodeAll(golden)
        assertEquals(8, messages.size)

        val desktop = messages[0] as StreamMessage.Hello
        assertEquals("desktop", desktop.fields.getValue("role").asString())
        assertEquals("123456", desktop.fields.getValue("pairing").asString())

        val phone = messages[1] as StreamMessage.Hello
        assertEquals("Pixel", phone.fields.getValue("name").asString())
        assertEquals(1280, phone.fields.getValue("width").asInt())
        assertTrue(phone.fields.getValue("audio").asBool())

        val control = messages[2] as StreamMessage.Control
        val state = ControlState.fromJson(control.fields)
        assertEquals("back", state.facing)
        assertFalse(state.torch)
        assertEquals(1.0, state.zoom, 0.0)
        assertEquals("latest", state.buffer)
        assertFalse(state.mirror)

        val video = messages[3] as StreamMessage.Video
        assertEquals(1_000_000L, video.ptsUs)
        assertEquals(640, video.width)
        assertEquals(480, video.height)
        assertArrayEquals(byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 0xFF.toByte(), 0xD9.toByte()), video.jpeg)

        val audio = messages[4] as StreamMessage.Audio
        assertEquals(2_000_000L, audio.ptsUs)
        assertEquals(48000, audio.sampleRate)
        assertEquals(1, audio.channels)
        assertArrayEquals(byteArrayOf(0x00, 0x00, 0xFF.toByte(), 0x7F), audio.pcm)

        assertTrue(messages[5] is StreamMessage.Ping)
        assertTrue(messages[6] is StreamMessage.Pong)
        assertEquals("bad-code", (messages[7] as StreamMessage.PairReject).reason)

        val rebuilt = FrameCodec.encodeHelloDesktop("SpareCam", "123456") +
            FrameCodec.encodeHelloPhone("Pixel", 1280, 720, 24, true) +
            FrameCodec.encodeControl(state) +
            FrameCodec.encodeVideo(video.ptsUs, video.width, video.height, video.jpeg) +
            FrameCodec.encodeAudio(audio.ptsUs, audio.sampleRate, audio.channels, audio.pcm) +
            FrameCodec.encodePing() +
            FrameCodec.encodePong() +
            FrameCodec.encodePairReject("bad-code")
        assertArrayEquals(golden, rebuilt)
    }

    @Test
    fun mirrorRoundTrips() {
        val state = ControlState(mirror = true)
        val decoded = FrameCodec.decodeAll(FrameCodec.encodeControl(state)).single() as StreamMessage.Control
        assertTrue(ControlState.fromJson(decoded.fields).mirror)
    }

    @Test
    fun deskViewRoundTrips() {
        val state = ControlState(
            deskView = true,
            deskPreset = "monitor",
            deskX0 = 0.1,
            deskY0 = 0.2,
            deskX1 = 0.9,
            deskY1 = 0.2,
            deskX2 = 0.8,
            deskY2 = 0.9,
            deskX3 = 0.2,
            deskY3 = 0.9,
            deskFallback = true,
        )
        val decoded = FrameCodec.decodeAll(FrameCodec.encodeControl(state)).single() as StreamMessage.Control
        val next = ControlState.fromJson(decoded.fields)
        assertTrue(next.deskView)
        assertEquals("monitor", next.deskPreset)
        assertEquals(0.1, next.deskX0, 0.0)
        assertEquals(0.2, next.deskY0, 0.0)
        assertEquals(0.9, next.deskX1, 0.0)
        assertEquals(0.2, next.deskY1, 0.0)
        assertEquals(0.8, next.deskX2, 0.0)
        assertEquals(0.9, next.deskY2, 0.0)
        assertEquals(0.2, next.deskX3, 0.0)
        assertEquals(0.9, next.deskY3, 0.0)
        assertTrue(next.deskFallback)
    }
}
