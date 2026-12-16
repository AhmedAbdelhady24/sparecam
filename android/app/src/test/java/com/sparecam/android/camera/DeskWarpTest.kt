package com.sparecam.android.camera

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs
import kotlin.math.hypot

class DeskWarpTest {
    @Test
    fun identityCornersFlag() {
        assertTrue(DeskWarp.Corners().isIdentity())
        assertFalse(DeskWarp.Corners(x0 = 0.1).isIdentity())
    }

    @Test
    fun identityHomographyMapsRectangleCornersToThemselves() {
        val width = 100
        val height = 80
        val h = DeskWarp.destToSrcHomography(DeskWarp.Corners(), width, height)
        val maxX = (width - 1).toDouble()
        val maxY = (height - 1).toDouble()
        assertNear(DeskWarp.Point(0.0, 0.0), DeskWarp.mapPoint(h, 0.0, 0.0))
        assertNear(DeskWarp.Point(maxX, 0.0), DeskWarp.mapPoint(h, maxX, 0.0))
        assertNear(DeskWarp.Point(maxX, maxY), DeskWarp.mapPoint(h, maxX, maxY))
        assertNear(DeskWarp.Point(0.0, maxY), DeskWarp.mapPoint(h, 0.0, maxY))
        assertNear(DeskWarp.Point(maxX / 2, maxY / 2), DeskWarp.mapPoint(h, maxX / 2, maxY / 2))
    }

    @Test
    fun parallelogramHomographyMapsKnownCorrespondences() {
        // Source parallelogram in normalized coords (TL→TR→BR→BL).
        val corners = DeskWarp.Corners(
            x0 = 0.2, y0 = 0.1,
            x1 = 0.8, y1 = 0.2,
            x2 = 0.9, y2 = 0.9,
            x3 = 0.1, y3 = 0.8,
        )
        val width = 200
        val height = 100
        val maxX = (width - 1).toDouble()
        val maxY = (height - 1).toDouble()
        val h = DeskWarp.destToSrcHomography(corners, width, height)

        assertNear(DeskWarp.Point(0.2 * maxX, 0.1 * maxY), DeskWarp.mapPoint(h, 0.0, 0.0))
        assertNear(DeskWarp.Point(0.8 * maxX, 0.2 * maxY), DeskWarp.mapPoint(h, maxX, 0.0))
        assertNear(DeskWarp.Point(0.9 * maxX, 0.9 * maxY), DeskWarp.mapPoint(h, maxX, maxY))
        assertNear(DeskWarp.Point(0.1 * maxX, 0.8 * maxY), DeskWarp.mapPoint(h, 0.0, maxY))
    }

    @Test
    fun parallelogramCenterMapsToCornerAverage() {
        // Affine parallelogram: dest center maps to the average of the four corners.
        val corners = DeskWarp.Corners(
            x0 = 0.2, y0 = 0.1,
            x1 = 0.8, y1 = 0.1,
            x2 = 0.9, y2 = 0.9,
            x3 = 0.3, y3 = 0.9,
        )
        val width = 41
        val height = 41
        val maxX = (width - 1).toDouble()
        val maxY = (height - 1).toDouble()
        val h = DeskWarp.destToSrcHomography(corners, width, height)
        val mapped = DeskWarp.mapPoint(h, maxX / 2, maxY / 2)
        val expectedX = (0.2 + 0.8 + 0.9 + 0.3) / 4.0 * maxX
        val expectedY = (0.1 + 0.1 + 0.9 + 0.9) / 4.0 * maxY
        assertNear(DeskWarp.Point(expectedX, expectedY), mapped, epsilon = 1e-6)
    }

    @Test
    fun identityWarpThenRotate180MatchesRotate180() {
        val width = 4
        val height = 2
        val nv21 = byteArrayOf(
            1, 2, 3, 4,
            5, 6, 7, 8,
            10, 20, 30, 40,
        )
        val warped = DeskWarp.warpNv21(nv21, width, height, DeskWarp.Corners())
        val rotated = Yuv.rotateNv21(nv21, width, height, 180)
        assertEquals(rotated.width, warped.width)
        assertEquals(rotated.height, warped.height)
        for (i in 0 until width * height * 3 / 2) {
            assertEquals("byte $i", rotated.bytes[i], warped.bytes[i])
        }
    }

    @Test
    fun warpKeepsEncodeDimensions() {
        val width = 8
        val height = 4
        val nv21 = ByteArray(width * height * 3 / 2) { idx -> (idx % 97).toByte() }
        val corners = DeskWarp.Corners(
            x0 = 0.1, y0 = 0.05,
            x1 = 0.9, y1 = 0.1,
            x2 = 0.85, y2 = 0.95,
            x3 = 0.15, y3 = 0.9,
        )
        val out = DeskWarp.warpNv21(nv21, width, height, corners)
        assertEquals(width, out.width)
        assertEquals(height, out.height)
        assertEquals(width * height * 3 / 2, out.bytes.size)
    }

    @Test
    fun cpuBackendMatchesReferenceWarp() {
        val width = 8
        val height = 4
        val nv21 = ByteArray(width * height * 3 / 2) { idx -> (idx % 97).toByte() }
        val corners = DeskWarp.Corners(
            x0 = 0.1, y0 = 0.05,
            x1 = 0.9, y1 = 0.1,
            x2 = 0.85, y2 = 0.95,
            x3 = 0.15, y3 = 0.9,
        )
        val viaBackend = DeskWarpGles.Cpu.warp(nv21, width, height, corners)
        val direct = DeskWarp.warpNv21(nv21, width, height, corners)
        assertEquals(direct.width, viaBackend.width)
        assertEquals(direct.height, viaBackend.height)
        for (i in direct.bytes.indices) {
            assertEquals("byte $i", direct.bytes[i], viaBackend.bytes[i])
        }
    }

    private fun assertNear(expected: DeskWarp.Point, actual: DeskWarp.Point, epsilon: Double = 1e-6) {
        val dist = hypot(expected.x - actual.x, expected.y - actual.y)
        assertTrue(
            "expected $expected got $actual (dist=$dist)",
            dist <= epsilon || (abs(expected.x - actual.x) <= epsilon && abs(expected.y - actual.y) <= epsilon),
        )
    }
}
