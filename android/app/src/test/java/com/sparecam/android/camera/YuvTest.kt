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
}
