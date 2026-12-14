package com.sparecam.android.camera

import android.graphics.ImageFormat
import android.graphics.Rect
import android.graphics.YuvImage
import android.media.Image
import android.util.Log
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer

object Yuv {
    fun imageToJpeg(image: Image, rotation: Int, quality: Int, mirror: Boolean = false): Triple<ByteArray, Int, Int> {
        return nv21ToJpeg(yuv420ToNv21(image), image.width, image.height, rotation, quality, mirror)
    }

    fun nv21ToJpeg(
        nv21: ByteArray,
        width: Int,
        height: Int,
        rotation: Int,
        quality: Int,
        mirror: Boolean = false,
    ): Triple<ByteArray, Int, Int> {
        val rotated = rotateNv21(nv21, width, height, rotation)
        val framed = if (mirror) mirrorNv21(rotated.bytes, rotated.width, rotated.height) else rotated
        val jpeg = ByteArrayOutputStream()
        YuvImage(framed.bytes, ImageFormat.NV21, framed.width, framed.height, null)
            .compressToJpeg(Rect(0, 0, framed.width, framed.height), quality.coerceIn(30, 95), jpeg)
        return Triple(jpeg.toByteArray(), framed.width, framed.height)
    }

    private var loggedFastFailure = false

    fun yuv420ToNv21(image: Image): ByteArray {
        return try {
            yuv420ToNv21Fast(image)
        } catch (error: Exception) {
            if (!loggedFastFailure) {
                loggedFastFailure = true
                val y = image.planes[0]
                val u = image.planes[1]
                val v = image.planes[2]
                Log.e(
                    "SpareCam",
                    "yuv fast failed ${image.width}x${image.height} y=${y.rowStride}/${y.pixelStride}/${y.buffer.remaining()} u=${u.rowStride}/${u.pixelStride}/${u.buffer.remaining()} v=${v.rowStride}/${v.pixelStride}/${v.buffer.remaining()} ${error.javaClass.simpleName} ${error.message}",
                )
            }
            yuv420ToNv21Slow(image)
        }
    }

    private fun yuv420ToNv21Fast(image: Image): ByteArray {
        val width = image.width
        val height = image.height
        val nv21 = ByteArray(width * height * 3 / 2)
        val yPlane = image.planes[0]
        val uPlane = image.planes[1]
        val vPlane = image.planes[2]
        if (!copyLuma(yPlane, width, height, nv21)) {
            copyPlane(yPlane, width, height, nv21, 0)
        }
        val chromaWidth = width / 2
        val chromaHeight = height / 2
        val dst = width * height
        val u = uPlane.buffer.duplicate()
        val v = vPlane.buffer.duplicate()
        if (uPlane.pixelStride == 2 && vPlane.pixelStride == 2 && uPlane.rowStride == vPlane.rowStride) {
            when {
                startsInterleavedPair(v, u) -> {
                    copyInterleaved(v, u, chromaWidth * 2, chromaHeight, vPlane.rowStride, nv21, dst)
                    return nv21
                }
                startsInterleavedPair(u, v) -> {
                    copyInterleaved(u, v, chromaWidth * 2, chromaHeight, uPlane.rowStride, nv21, dst)
                    var i = dst
                    val end = dst + chromaWidth * chromaHeight * 2
                    while (i + 1 < end) {
                        val swap = nv21[i]
                        nv21[i] = nv21[i + 1]
                        nv21[i + 1] = swap
                        i += 2
                    }
                    return nv21
                }
            }
        }
        var pos = dst
        for (row in 0 until chromaHeight) {
            for (col in 0 until chromaWidth) {
                nv21[pos++] = v.get(v.position() + row * vPlane.rowStride + col * vPlane.pixelStride)
                nv21[pos++] = u.get(u.position() + row * uPlane.rowStride + col * uPlane.pixelStride)
            }
        }
        return nv21
    }

    private fun yuv420ToNv21Slow(image: Image): ByteArray {
        val width = image.width
        val height = image.height
        val yPlane = image.planes[0]
        val uPlane = image.planes[1]
        val vPlane = image.planes[2]
        val nv21 = ByteArray(width * height * 3 / 2)
        copyPlane(yPlane, width, height, nv21, 0)
        var pos = width * height
        val chromaWidth = width / 2
        val chromaHeight = height / 2
        val u = uPlane.buffer.duplicate()
        val v = vPlane.buffer.duplicate()
        val uPos = u.position()
        val vPos = v.position()
        for (row in 0 until chromaHeight) {
            for (col in 0 until chromaWidth) {
                nv21[pos++] = v.get(vPos + row * vPlane.rowStride + col * vPlane.pixelStride)
                nv21[pos++] = u.get(uPos + row * uPlane.rowStride + col * uPlane.pixelStride)
            }
        }
        return nv21
    }

    private fun copyLuma(plane: Image.Plane, width: Int, height: Int, dst: ByteArray): Boolean {
        if (plane.pixelStride != 1) return false
        val buffer = plane.buffer.duplicate()
        val start = buffer.position()
        if (plane.rowStride == width) {
            buffer.get(dst, 0, width * height)
            return true
        }
        var out = 0
        for (row in 0 until height) {
            buffer.position(start + row * plane.rowStride)
            buffer.get(dst, out, width)
            out += width
        }
        return true
    }

    private fun startsInterleavedPair(first: ByteBuffer, second: ByteBuffer): Boolean {
        if (first.remaining() < 3 || second.remaining() < 2) return false
        val firstAt = first.position()
        val secondAt = second.position()
        return first.get(firstAt + 1) == second.get(secondAt) && second.get(secondAt + 1) == first.get(firstAt + 2)
    }

    private fun copyInterleaved(
        primary: ByteBuffer,
        secondary: ByteBuffer,
        rowBytes: Int,
        rows: Int,
        rowStride: Int,
        dst: ByteArray,
        dstOffset: Int,
    ) {
        val buffer = primary.duplicate()
        val start = buffer.position()
        val available = buffer.remaining()
        val other = secondary.duplicate()
        val otherStart = other.position()
        var out = dstOffset
        for (row in 0 until rows) {
            val rowStart = row * rowStride
            val have = (available - rowStart).coerceAtLeast(0)
            val n = minOf(rowBytes, have)
            if (n > 0) {
                buffer.position(start + rowStart)
                buffer.get(dst, out, n)
            }
            if (n < rowBytes) {
                val missing = rowBytes - n
                if (missing != 1) throw java.nio.BufferUnderflowException()
                dst[out + n] = other.get(otherStart + rowStart + n - 1)
            }
            out += rowBytes
        }
    }

    fun mirrorNv21(nv21: ByteArray, width: Int, height: Int): Rotated {
        val out = ByteArray(nv21.size)
        for (y in 0 until height) {
            val row = y * width
            for (x in 0 until width) {
                out[row + x] = nv21[row + (width - 1 - x)]
            }
        }
        val chromaWidth = width / 2
        val chromaHeight = height / 2
        val ySize = width * height
        for (y in 0 until chromaHeight) {
            for (x in 0 until chromaWidth) {
                val src = ySize + (y * chromaWidth + (chromaWidth - 1 - x)) * 2
                val dst = ySize + (y * chromaWidth + x) * 2
                out[dst] = nv21[src]
                out[dst + 1] = nv21[src + 1]
            }
        }
        return Rotated(out, width, height)
    }

    fun rotateNv21(nv21: ByteArray, width: Int, height: Int, rotation: Int): Rotated {
        val degrees = ((rotation % 360) + 360) % 360
        if (degrees == 0) return Rotated(nv21, width, height)
        val out = ByteArray(nv21.size)
        val ySize = width * height
        when (degrees) {
            90 -> {
                var i = 0
                for (x in 0 until width) {
                    for (y in height - 1 downTo 0) {
                        out[i++] = nv21[y * width + x]
                    }
                }
                rotateChroma(nv21, out, width / 2, height / 2, ySize, 90)
                return Rotated(out, height, width)
            }
            180 -> {
                var i = 0
                for (y in height - 1 downTo 0) {
                    for (x in width - 1 downTo 0) {
                        out[i++] = nv21[y * width + x]
                    }
                }
                rotateChroma(nv21, out, width / 2, height / 2, ySize, 180)
                return Rotated(out, width, height)
            }
            270 -> {
                var i = 0
                for (x in width - 1 downTo 0) {
                    for (y in 0 until height) {
                        out[i++] = nv21[y * width + x]
                    }
                }
                rotateChroma(nv21, out, width / 2, height / 2, ySize, 270)
                return Rotated(out, height, width)
            }
            else -> return Rotated(nv21, width, height)
        }
    }

    private fun rotateChroma(
        src: ByteArray,
        dst: ByteArray,
        chromaWidth: Int,
        chromaHeight: Int,
        ySize: Int,
        degrees: Int,
    ) {
        var i = ySize
        when (degrees) {
            90 -> {
                for (x in 0 until chromaWidth) {
                    for (y in chromaHeight - 1 downTo 0) {
                        val offset = ySize + (y * chromaWidth + x) * 2
                        dst[i++] = src[offset]
                        dst[i++] = src[offset + 1]
                    }
                }
            }
            180 -> {
                for (y in chromaHeight - 1 downTo 0) {
                    for (x in chromaWidth - 1 downTo 0) {
                        val offset = ySize + (y * chromaWidth + x) * 2
                        dst[i++] = src[offset]
                        dst[i++] = src[offset + 1]
                    }
                }
            }
            270 -> {
                for (x in chromaWidth - 1 downTo 0) {
                    for (y in 0 until chromaHeight) {
                        val offset = ySize + (y * chromaWidth + x) * 2
                        dst[i++] = src[offset]
                        dst[i++] = src[offset + 1]
                    }
                }
            }
        }
    }

    private fun copyPlane(plane: Image.Plane, width: Int, height: Int, dst: ByteArray, dstOffset: Int) {
        val buffer = plane.buffer.duplicate()
        var pos = dstOffset
        for (row in 0 until height) {
            for (col in 0 until width) {
                dst[pos++] = buffer.get(row * plane.rowStride + col * plane.pixelStride)
            }
        }
    }

    data class Rotated(val bytes: ByteArray, val width: Int, val height: Int)
}
