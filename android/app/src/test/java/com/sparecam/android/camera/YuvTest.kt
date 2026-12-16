package com.sparecam.android.camera

import org.junit.Assert.assertEquals
import org.junit.Test

class YuvTest {
    @Test
    fun rotate180FlipsLuma() {
        val width = 2
        val height = 2
        val nv21 = byteArrayOf(
            1, 2,
            3, 4,
            9, 8,
        )
        val rotated = Yuv.rotateNv21(nv21, width, height, 180)
        assertEquals(2, rotated.width)
        assertEquals(2, rotated.height)
        assertEquals(4, rotated.bytes[0].toInt())
        assertEquals(3, rotated.bytes[1].toInt())
        assertEquals(2, rotated.bytes[2].toInt())
        assertEquals(1, rotated.bytes[3].toInt())
        assertEquals(9, rotated.bytes[4].toInt())
        assertEquals(8, rotated.bytes[5].toInt())
    }

    @Test
    fun mirrorFlipsLumaHorizontally() {
        val width = 4
        val height = 2
        // NV21: 4x2 Y + 2x1 VU interleaved
        val nv21 = byteArrayOf(
            1, 2, 3, 4,
            5, 6, 7, 8,
            10, 20, 30, 40,
        )
        val mirrored = Yuv.mirrorNv21(nv21, width, height)
        assertEquals(4, mirrored.width)
        assertEquals(2, mirrored.height)
        assertEquals(4, mirrored.bytes[0].toInt())
        assertEquals(3, mirrored.bytes[1].toInt())
        assertEquals(2, mirrored.bytes[2].toInt())
        assertEquals(1, mirrored.bytes[3].toInt())
        assertEquals(8, mirrored.bytes[4].toInt())
        assertEquals(7, mirrored.bytes[5].toInt())
        assertEquals(6, mirrored.bytes[6].toInt())
        assertEquals(5, mirrored.bytes[7].toInt())
        // Chroma pairs reverse left-right: (30,40) then (10,20)
        assertEquals(30, mirrored.bytes[8].toInt())
        assertEquals(40, mirrored.bytes[9].toInt())
        assertEquals(10, mirrored.bytes[10].toInt())
        assertEquals(20, mirrored.bytes[11].toInt())
    }
}
