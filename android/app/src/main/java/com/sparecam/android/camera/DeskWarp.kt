package com.sparecam.android.camera

import kotlin.math.abs
import kotlin.math.min

/**
 * Desk View crop + perspective warp helpers.
 *
 * Corners are normalized 0–1 in TL→TR→BR→BL order. The warp maps the source
 * quad onto the full output frame (same encode size), then rotates 180°.
 *
 * Production frames use [warpNv21] (CPU reference). [DeskWarpGles] is the
 * hook for a future off-thread GLES path without changing call sites.
 */
object DeskWarp {
    data class Point(val x: Double, val y: Double)

    data class Corners(
        val x0: Double = 0.0,
        val y0: Double = 0.0,
        val x1: Double = 1.0,
        val y1: Double = 0.0,
        val x2: Double = 1.0,
        val y2: Double = 1.0,
        val x3: Double = 0.0,
        val y3: Double = 1.0,
    ) {
        fun points(): List<Point> = listOf(
            Point(x0, y0),
            Point(x1, y1),
            Point(x2, y2),
            Point(x3, y3),
        )

        fun isIdentity(epsilon: Double = 1e-6): Boolean =
            abs(x0 - 0.0) <= epsilon && abs(y0 - 0.0) <= epsilon &&
                abs(x1 - 1.0) <= epsilon && abs(y1 - 0.0) <= epsilon &&
                abs(x2 - 1.0) <= epsilon && abs(y2 - 1.0) <= epsilon &&
                abs(x3 - 0.0) <= epsilon && abs(y3 - 1.0) <= epsilon
    }

    /** 3×3 row-major homography H such that src = H * dst (homogeneous). */
    fun destToSrcHomography(
        corners: Corners,
        width: Int,
        height: Int,
    ): DoubleArray {
        require(width > 0 && height > 0)
        val maxX = (width - 1).toDouble()
        val maxY = (height - 1).toDouble()
        val dst = arrayOf(
            Point(0.0, 0.0),
            Point(maxX, 0.0),
            Point(maxX, maxY),
            Point(0.0, maxY),
        )
        val src = corners.points().map { Point(it.x * maxX, it.y * maxY) }.toTypedArray()
        return homographyFromCorrespondences(dst, src)
    }

    fun mapPoint(h: DoubleArray, x: Double, y: Double): Point {
        require(h.size == 9)
        val w = h[6] * x + h[7] * y + h[8]
        if (abs(w) < 1e-12) return Point(Double.NaN, Double.NaN)
        return Point((h[0] * x + h[1] * y + h[2]) / w, (h[3] * x + h[4] * y + h[5]) / w)
    }

    /**
     * Perspective-warp [nv21] so [corners] fills the frame, then rotate 180°.
     * Output size matches input so JPEG bandwidth stays unchanged.
     */
    fun warpNv21(nv21: ByteArray, width: Int, height: Int, corners: Corners): Yuv.Rotated {
        require(nv21.size >= width * height * 3 / 2)
        val warped = if (corners.isIdentity()) {
            Yuv.Rotated(nv21.copyOf(width * height * 3 / 2), width, height)
        } else {
            perspectiveWarpNv21(nv21, width, height, corners)
        }
        return Yuv.rotateNv21(warped.bytes, warped.width, warped.height, 180)
    }

    private fun perspectiveWarpNv21(
        nv21: ByteArray,
        width: Int,
        height: Int,
        corners: Corners,
    ): Yuv.Rotated {
        val h = destToSrcHomography(corners, width, height)
        val out = ByteArray(width * height * 3 / 2)
        val ySize = width * height
        for (oy in 0 until height) {
            val row = oy * width
            for (ox in 0 until width) {
                val src = mapPoint(h, ox.toDouble(), oy.toDouble())
                out[row + ox] = sampleLuma(nv21, width, height, src.x, src.y)
            }
        }
        val chromaW = width / 2
        val chromaH = height / 2
        for (oy in 0 until chromaH) {
            for (ox in 0 until chromaW) {
                val dst = ySize + (oy * chromaW + ox) * 2
                val src = mapPoint(h, ox * 2.0 + 0.5, oy * 2.0 + 0.5)
                val sample = sampleChroma(nv21, width, height, src.x, src.y)
                out[dst] = sample.first
                out[dst + 1] = sample.second
            }
        }
        return Yuv.Rotated(out, width, height)
    }

    private fun sampleLuma(nv21: ByteArray, width: Int, height: Int, x: Double, y: Double): Byte {
        if (x.isNaN() || y.isNaN()) return 0
        val x0 = floorClamp(x, width - 1)
        val y0 = floorClamp(y, height - 1)
        val x1 = min(x0 + 1, width - 1)
        val y1 = min(y0 + 1, height - 1)
        val fx = (x - x0).coerceIn(0.0, 1.0)
        val fy = (y - y0).coerceIn(0.0, 1.0)
        val p00 = nv21[y0 * width + x0].toInt() and 0xff
        val p10 = nv21[y0 * width + x1].toInt() and 0xff
        val p01 = nv21[y1 * width + x0].toInt() and 0xff
        val p11 = nv21[y1 * width + x1].toInt() and 0xff
        val top = p00 + (p10 - p00) * fx
        val bot = p01 + (p11 - p01) * fx
        return (top + (bot - top) * fy).toInt().coerceIn(0, 255).toByte()
    }

    private fun sampleChroma(
        nv21: ByteArray,
        width: Int,
        height: Int,
        x: Double,
        y: Double,
    ): Pair<Byte, Byte> {
        if (x.isNaN() || y.isNaN()) return 0x80.toByte() to 0x80.toByte()
        val chromaW = width / 2
        val chromaH = height / 2
        val ySize = width * height
        val cx = (x / 2.0).coerceIn(0.0, (chromaW - 1).toDouble())
        val cy = (y / 2.0).coerceIn(0.0, (chromaH - 1).toDouble())
        val x0 = floorClamp(cx, chromaW - 1)
        val y0 = floorClamp(cy, chromaH - 1)
        val x1 = min(x0 + 1, chromaW - 1)
        val y1 = min(y0 + 1, chromaH - 1)
        val fx = (cx - x0).coerceIn(0.0, 1.0)
        val fy = (cy - y0).coerceIn(0.0, 1.0)
        fun pairAt(px: Int, py: Int): Pair<Int, Int> {
            val off = ySize + (py * chromaW + px) * 2
            return (nv21[off].toInt() and 0xff) to (nv21[off + 1].toInt() and 0xff)
        }
        val p00 = pairAt(x0, y0)
        val p10 = pairAt(x1, y0)
        val p01 = pairAt(x0, y1)
        val p11 = pairAt(x1, y1)
        val vTop = p00.first + (p10.first - p00.first) * fx
        val vBot = p01.first + (p11.first - p01.first) * fx
        val uTop = p00.second + (p10.second - p00.second) * fx
        val uBot = p01.second + (p11.second - p01.second) * fx
        val v = (vTop + (vBot - vTop) * fy).toInt().coerceIn(0, 255).toByte()
        val u = (uTop + (uBot - uTop) * fy).toInt().coerceIn(0, 255).toByte()
        return v to u
    }

    private fun floorClamp(value: Double, maxInclusive: Int): Int {
        if (value <= 0.0) return 0
        if (value >= maxInclusive) return maxInclusive
        return value.toInt()
    }

    /**
     * Solve H (3×3, h22=1) mapping dst[i] → src[i] for four correspondences.
     * Uses Direct Linear Transform + Gaussian elimination.
     */
    fun homographyFromCorrespondences(dst: Array<Point>, src: Array<Point>): DoubleArray {
        require(dst.size == 4 && src.size == 4)
        val a = Array(8) { DoubleArray(8) }
        val b = DoubleArray(8)
        for (i in 0 until 4) {
            val x = dst[i].x
            val y = dst[i].y
            val u = src[i].x
            val v = src[i].y
            val r0 = i * 2
            val r1 = r0 + 1
            a[r0][0] = x
            a[r0][1] = y
            a[r0][2] = 1.0
            a[r0][3] = 0.0
            a[r0][4] = 0.0
            a[r0][5] = 0.0
            a[r0][6] = -x * u
            a[r0][7] = -y * u
            b[r0] = u
            a[r1][0] = 0.0
            a[r1][1] = 0.0
            a[r1][2] = 0.0
            a[r1][3] = x
            a[r1][4] = y
            a[r1][5] = 1.0
            a[r1][6] = -x * v
            a[r1][7] = -y * v
            b[r1] = v
        }
        val h = solveLinear(a, b)
        return doubleArrayOf(h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], 1.0)
    }

    private fun solveLinear(aIn: Array<DoubleArray>, bIn: DoubleArray): DoubleArray {
        val n = bIn.size
        val a = Array(n) { row -> aIn[row].copyOf() }
        val b = bIn.copyOf()
        for (col in 0 until n) {
            var pivot = col
            var best = abs(a[col][col])
            for (row in col + 1 until n) {
                val mag = abs(a[row][col])
                if (mag > best) {
                    best = mag
                    pivot = row
                }
            }
            require(best > 1e-12) { "degenerate desk quad" }
            if (pivot != col) {
                val tmp = a[col]
                a[col] = a[pivot]
                a[pivot] = tmp
                val tb = b[col]
                b[col] = b[pivot]
                b[pivot] = tb
            }
            val diag = a[col][col]
            for (j in col until n) a[col][j] /= diag
            b[col] /= diag
            for (row in 0 until n) {
                if (row == col) continue
                val factor = a[row][col]
                if (factor == 0.0) continue
                for (j in col until n) a[row][j] -= factor * a[col][j]
                b[row] -= factor * b[col]
            }
        }
        return b
    }
}
