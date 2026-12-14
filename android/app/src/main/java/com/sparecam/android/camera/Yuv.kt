package com.sparecam.android.camera

import android.graphics.ImageFormat
import android.graphics.Rect
import android.graphics.YuvImage
import android.media.Image
import java.io.ByteArrayOutputStream

object Yuv {
    fun imageToJpeg(image: Image, rotation: Int, quality: Int): Triple<ByteArray, Int, Int> {
        val nv21 = yuv420ToNv21(image)
        val rotated = rotateNv21(nv21, image.width, image.height, rotation)
        val jpeg = ByteArrayOutputStream()
        YuvImage(rotated.bytes, ImageFormat.NV21, rotated.width, rotated.height, null)
            .compressToJpeg(Rect(0, 0, rotated.width, rotated.height), quality.coerceIn(30, 95), jpeg)
        return Triple(jpeg.toByteArray(), rotated.width, rotated.height)
    }

    fun yuv420ToNv21(image: Image): ByteArray {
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
        for (row in 0 until chromaHeight) {
            for (col in 0 until chromaWidth) {
                nv21[pos++] = v.get(row * vPlane.rowStride + col * vPlane.pixelStride)
                nv21[pos++] = u.get(row * uPlane.rowStride + col * uPlane.pixelStride)
            }
        }
        return nv21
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
