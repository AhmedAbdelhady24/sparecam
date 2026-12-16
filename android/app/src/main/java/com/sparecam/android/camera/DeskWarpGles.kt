package com.sparecam.android.camera

import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES20
import android.util.Log
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer

/**
 * Desk View warp backends. Production uses [GlesRenderer] (EGL pbuffer + GLES2
 * perspective sample + 180°). [Cpu] remains the reference and automatic fallback
 * if GL init or a frame fails.
 */
interface DeskWarpBackend {
    fun warp(nv21: ByteArray, width: Int, height: Int, corners: DeskWarp.Corners): Yuv.Rotated
    fun release() {}
}

object DeskWarpGles {
    private const val TAG = "SpareCamDeskWarp"

    @Volatile
    private var backend: DeskWarpBackend = GlesRenderer()

    fun current(): DeskWarpBackend = backend

    fun install(next: DeskWarpBackend) {
        val prev = backend
        backend = next
        if (prev !== next) prev.release()
    }

    fun resetToCpu() {
        install(Cpu)
    }

    fun release() {
        backend.release()
    }

    object Cpu : DeskWarpBackend {
        override fun warp(
            nv21: ByteArray,
            width: Int,
            height: Int,
            corners: DeskWarp.Corners,
        ): Yuv.Rotated = DeskWarp.warpNv21(nv21, width, height, corners)
    }

    /**
     * Offscreen GLES warp: upload NV21 as Y + VU textures, sample with the
     * dest→src homography (and 180° flip), read RGBA, convert back to NV21.
     */
    class GlesRenderer : DeskWarpBackend {
        private val lock = Any()
        private var eglDisplay: EGLDisplay = EGL14.EGL_NO_DISPLAY
        private var eglContext: EGLContext = EGL14.EGL_NO_CONTEXT
        private var eglSurface: EGLSurface = EGL14.EGL_NO_SURFACE
        private var program = 0
        private var yTex = 0
        private var vuTex = 0
        private var fbo = 0
        private var fboTex = 0
        private var fboWidth = 0
        private var fboHeight = 0
        private var posLoc = -1
        private var hLoc = -1
        private var sizeLoc = -1
        private var ySamplerLoc = -1
        private var vuSamplerLoc = -1
        private var rgbaBuf: ByteBuffer? = null
        private var yUpload: ByteBuffer? = null
        private var vuUpload: ByteBuffer? = null
        private var failed = false
        private val quad: FloatBuffer = ByteBuffer
            .allocateDirect(8 * 4)
            .order(ByteOrder.nativeOrder())
            .asFloatBuffer()
            .put(
                floatArrayOf(
                    -1f, -1f,
                    1f, -1f,
                    -1f, 1f,
                    1f, 1f,
                ),
            )
            .also { it.position(0) }

        override fun warp(
            nv21: ByteArray,
            width: Int,
            height: Int,
            corners: DeskWarp.Corners,
        ): Yuv.Rotated {
            if (failed) return Cpu.warp(nv21, width, height, corners)
            // Identity desk still needs the 180° Desk View rotation; cheap on CPU.
            if (corners.isIdentity()) {
                return Yuv.rotateNv21(nv21, width, height, 180)
            }
            return synchronized(lock) {
                try {
                    ensureContext(width, height)
                    uploadNv21(nv21, width, height)
                    draw(width, height, corners)
                    val rgba = readRgba(width, height)
                    val out = rgbaToNv21(rgba, width, height)
                    Yuv.Rotated(out, width, height)
                } catch (error: Exception) {
                    Log.e(TAG, "GLES desk warp failed; falling back to CPU", error)
                    failed = true
                    releaseLocked()
                    Cpu.warp(nv21, width, height, corners)
                }
            }
        }

        override fun release() {
            synchronized(lock) { releaseLocked() }
        }

        private fun ensureContext(width: Int, height: Int) {
            if (eglDisplay == EGL14.EGL_NO_DISPLAY) {
                initEgl(width, height)
                buildProgram()
                yTex = genTexture()
                vuTex = genTexture()
            }
            if (fbo == 0 || fboWidth != width || fboHeight != height) {
                recreateFbo(width, height)
            }
            if (!EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)) {
                throw IllegalStateException("eglMakeCurrent failed")
            }
        }

        private fun initEgl(width: Int, height: Int) {
            val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            if (display == EGL14.EGL_NO_DISPLAY) throw IllegalStateException("no EGL display")
            val version = IntArray(2)
            if (!EGL14.eglInitialize(display, version, 0, version, 1)) {
                throw IllegalStateException("eglInitialize failed")
            }
            val attribList = intArrayOf(
                EGL14.EGL_RED_SIZE, 8,
                EGL14.EGL_GREEN_SIZE, 8,
                EGL14.EGL_BLUE_SIZE, 8,
                EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                EGL14.EGL_NONE,
            )
            val configs = arrayOfNulls<EGLConfig>(1)
            val num = IntArray(1)
            if (!EGL14.eglChooseConfig(display, attribList, 0, configs, 0, 1, num, 0) || num[0] == 0) {
                throw IllegalStateException("eglChooseConfig failed")
            }
            val config = configs[0]!!
            val ctxAttribs = intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE)
            val context = EGL14.eglCreateContext(display, config, EGL14.EGL_NO_CONTEXT, ctxAttribs, 0)
            if (context == EGL14.EGL_NO_CONTEXT) throw IllegalStateException("eglCreateContext failed")
            val surfaceAttribs = intArrayOf(
                EGL14.EGL_WIDTH, width.coerceAtLeast(1),
                EGL14.EGL_HEIGHT, height.coerceAtLeast(1),
                EGL14.EGL_NONE,
            )
            val surface = EGL14.eglCreatePbufferSurface(display, config, surfaceAttribs, 0)
            if (surface == EGL14.EGL_NO_SURFACE) throw IllegalStateException("eglCreatePbufferSurface failed")
            if (!EGL14.eglMakeCurrent(display, surface, surface, context)) {
                throw IllegalStateException("eglMakeCurrent failed")
            }
            eglDisplay = display
            eglContext = context
            eglSurface = surface
        }

        private fun buildProgram() {
            val vs = compile(GLES20.GL_VERTEX_SHADER, VERTEX)
            val fs = compile(GLES20.GL_FRAGMENT_SHADER, FRAGMENT)
            program = GLES20.glCreateProgram()
            GLES20.glAttachShader(program, vs)
            GLES20.glAttachShader(program, fs)
            GLES20.glLinkProgram(program)
            val link = IntArray(1)
            GLES20.glGetProgramiv(program, GLES20.GL_LINK_STATUS, link, 0)
            if (link[0] == 0) {
                val log = GLES20.glGetProgramInfoLog(program)
                GLES20.glDeleteProgram(program)
                throw IllegalStateException("link failed: $log")
            }
            GLES20.glDeleteShader(vs)
            GLES20.glDeleteShader(fs)
            posLoc = GLES20.glGetAttribLocation(program, "aPos")
            hLoc = GLES20.glGetUniformLocation(program, "uH")
            sizeLoc = GLES20.glGetUniformLocation(program, "uSize")
            ySamplerLoc = GLES20.glGetUniformLocation(program, "uY")
            vuSamplerLoc = GLES20.glGetUniformLocation(program, "uVU")
        }

        private fun recreateFbo(width: Int, height: Int) {
            if (fboTex != 0) {
                GLES20.glDeleteTextures(1, intArrayOf(fboTex), 0)
                fboTex = 0
            }
            if (fbo != 0) {
                GLES20.glDeleteFramebuffers(1, intArrayOf(fbo), 0)
                fbo = 0
            }
            val tex = IntArray(1)
            GLES20.glGenTextures(1, tex, 0)
            fboTex = tex[0]
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, fboTex)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexImage2D(
                GLES20.GL_TEXTURE_2D,
                0,
                GLES20.GL_RGBA,
                width,
                height,
                0,
                GLES20.GL_RGBA,
                GLES20.GL_UNSIGNED_BYTE,
                null,
            )
            val fb = IntArray(1)
            GLES20.glGenFramebuffers(1, fb, 0)
            fbo = fb[0]
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, fbo)
            GLES20.glFramebufferTexture2D(
                GLES20.GL_FRAMEBUFFER,
                GLES20.GL_COLOR_ATTACHMENT0,
                GLES20.GL_TEXTURE_2D,
                fboTex,
                0,
            )
            val status = GLES20.glCheckFramebufferStatus(GLES20.GL_FRAMEBUFFER)
            if (status != GLES20.GL_FRAMEBUFFER_COMPLETE) {
                throw IllegalStateException("FBO incomplete: $status")
            }
            fboWidth = width
            fboHeight = height
            rgbaBuf = ByteBuffer.allocateDirect(width * height * 4).order(ByteOrder.nativeOrder())
            yUpload = ByteBuffer.allocateDirect(width * height).order(ByteOrder.nativeOrder())
            vuUpload = ByteBuffer.allocateDirect(width * height / 2).order(ByteOrder.nativeOrder())
        }

        private fun uploadNv21(nv21: ByteArray, width: Int, height: Int) {
            val ySize = width * height
            val yBuf = yUpload!!
            yBuf.clear()
            yBuf.put(nv21, 0, ySize)
            yBuf.position(0)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, yTex)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexImage2D(
                GLES20.GL_TEXTURE_2D,
                0,
                GLES20.GL_LUMINANCE,
                width,
                height,
                0,
                GLES20.GL_LUMINANCE,
                GLES20.GL_UNSIGNED_BYTE,
                yBuf,
            )

            val vuBuf = vuUpload!!
            vuBuf.clear()
            vuBuf.put(nv21, ySize, width * height / 2)
            vuBuf.position(0)
            GLES20.glActiveTexture(GLES20.GL_TEXTURE1)
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, vuTex)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            GLES20.glTexImage2D(
                GLES20.GL_TEXTURE_2D,
                0,
                GLES20.GL_LUMINANCE_ALPHA,
                width / 2,
                height / 2,
                0,
                GLES20.GL_LUMINANCE_ALPHA,
                GLES20.GL_UNSIGNED_BYTE,
                vuBuf,
            )
        }

        private fun draw(width: Int, height: Int, corners: DeskWarp.Corners) {
            val h = DeskWarp.destToSrcHomography(corners, width, height)
            // Column-major for GLSL mat3; values are dest-pixel → src-pixel.
            val mat = floatArrayOf(
                h[0].toFloat(), h[3].toFloat(), h[6].toFloat(),
                h[1].toFloat(), h[4].toFloat(), h[7].toFloat(),
                h[2].toFloat(), h[5].toFloat(), h[8].toFloat(),
            )
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, fbo)
            GLES20.glViewport(0, 0, width, height)
            GLES20.glUseProgram(program)
            GLES20.glUniformMatrix3fv(hLoc, 1, false, mat, 0)
            GLES20.glUniform2f(sizeLoc, (width - 1).toFloat(), (height - 1).toFloat())
            GLES20.glUniform1i(ySamplerLoc, 0)
            GLES20.glUniform1i(vuSamplerLoc, 1)
            GLES20.glEnableVertexAttribArray(posLoc)
            GLES20.glVertexAttribPointer(posLoc, 2, GLES20.GL_FLOAT, false, 0, quad)
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
            GLES20.glDisableVertexAttribArray(posLoc)
            checkGl("draw")
        }

        private fun readRgba(width: Int, height: Int): ByteArray {
            val buf = rgbaBuf!!
            buf.clear()
            GLES20.glReadPixels(0, 0, width, height, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, buf)
            checkGl("readPixels")
            val out = ByteArray(width * height * 4)
            buf.position(0)
            buf.get(out)
            // GL origin is bottom-left; flip vertically to match image space.
            flipRgbaVertically(out, width, height)
            return out
        }

        private fun releaseLocked() {
            if (eglDisplay != EGL14.EGL_NO_DISPLAY) {
                EGL14.eglMakeCurrent(
                    eglDisplay,
                    EGL14.EGL_NO_SURFACE,
                    EGL14.EGL_NO_SURFACE,
                    EGL14.EGL_NO_CONTEXT,
                )
                if (program != 0) {
                    GLES20.glDeleteProgram(program)
                    program = 0
                }
                if (yTex != 0) {
                    GLES20.glDeleteTextures(1, intArrayOf(yTex), 0)
                    yTex = 0
                }
                if (vuTex != 0) {
                    GLES20.glDeleteTextures(1, intArrayOf(vuTex), 0)
                    vuTex = 0
                }
                if (fboTex != 0) {
                    GLES20.glDeleteTextures(1, intArrayOf(fboTex), 0)
                    fboTex = 0
                }
                if (fbo != 0) {
                    GLES20.glDeleteFramebuffers(1, intArrayOf(fbo), 0)
                    fbo = 0
                }
                if (eglSurface != EGL14.EGL_NO_SURFACE) {
                    EGL14.eglDestroySurface(eglDisplay, eglSurface)
                    eglSurface = EGL14.EGL_NO_SURFACE
                }
                if (eglContext != EGL14.EGL_NO_CONTEXT) {
                    EGL14.eglDestroyContext(eglDisplay, eglContext)
                    eglContext = EGL14.EGL_NO_CONTEXT
                }
                EGL14.eglTerminate(eglDisplay)
                eglDisplay = EGL14.EGL_NO_DISPLAY
            }
            fboWidth = 0
            fboHeight = 0
            rgbaBuf = null
            yUpload = null
            vuUpload = null
            failed = false
        }

        private companion object {
            const val VERTEX = """
                attribute vec2 aPos;
                varying vec2 vUv;
                void main() {
                    // aPos is clip space; map to 0..1 image UV (top-left origin after flip).
                    vUv = vec2(aPos.x * 0.5 + 0.5, 1.0 - (aPos.y * 0.5 + 0.5));
                    gl_Position = vec4(aPos, 0.0, 1.0);
                }
            """

            // Homography maps dest pixel → src pixel. Apply 180° by flipping dest first.
            const val FRAGMENT = """
                precision mediump float;
                varying vec2 vUv;
                uniform mat3 uH;
                uniform vec2 uSize;
                uniform sampler2D uY;
                uniform sampler2D uVU;
                void main() {
                    vec2 flipped = vec2(1.0 - vUv.x, 1.0 - vUv.y);
                    vec3 dst = vec3(flipped.x * uSize.x, flipped.y * uSize.y, 1.0);
                    vec3 src = uH * dst;
                    if (abs(src.z) < 1e-5) {
                        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
                        return;
                    }
                    vec2 sp = src.xy / src.z;
                    vec2 yUv = vec2(sp.x / uSize.x, sp.y / uSize.y);
                    float y = texture2D(uY, yUv).r;
                    vec2 vu = texture2D(uVU, yUv).ra;
                    float v = vu.x;
                    float u = vu.y;
                    float r = clamp(y + 1.402 * (v - 0.5), 0.0, 1.0);
                    float g = clamp(y - 0.344136 * (u - 0.5) - 0.714136 * (v - 0.5), 0.0, 1.0);
                    float b = clamp(y + 1.772 * (u - 0.5), 0.0, 1.0);
                    gl_FragColor = vec4(r, g, b, 1.0);
                }
            """

            fun compile(type: Int, source: String): Int {
                val shader = GLES20.glCreateShader(type)
                GLES20.glShaderSource(shader, source)
                GLES20.glCompileShader(shader)
                val ok = IntArray(1)
                GLES20.glGetShaderiv(shader, GLES20.GL_COMPILE_STATUS, ok, 0)
                if (ok[0] == 0) {
                    val log = GLES20.glGetShaderInfoLog(shader)
                    GLES20.glDeleteShader(shader)
                    throw IllegalStateException("shader compile failed: $log")
                }
                return shader
            }

            fun genTexture(): Int {
                val ids = IntArray(1)
                GLES20.glGenTextures(1, ids, 0)
                return ids[0]
            }

            fun checkGl(where: String) {
                val err = GLES20.glGetError()
                if (err != GLES20.GL_NO_ERROR) {
                    throw IllegalStateException("GL error after $where: $err")
                }
            }

            fun flipRgbaVertically(rgba: ByteArray, width: Int, height: Int) {
                val stride = width * 4
                val tmp = ByteArray(stride)
                for (y in 0 until height / 2) {
                    val top = y * stride
                    val bot = (height - 1 - y) * stride
                    System.arraycopy(rgba, top, tmp, 0, stride)
                    System.arraycopy(rgba, bot, rgba, top, stride)
                    System.arraycopy(tmp, 0, rgba, bot, stride)
                }
            }

            fun rgbaToNv21(rgba: ByteArray, width: Int, height: Int): ByteArray {
                val out = ByteArray(width * height * 3 / 2)
                var yi = 0
                for (y in 0 until height) {
                    var i = y * width * 4
                    for (x in 0 until width) {
                        val r = rgba[i].toInt() and 0xff
                        val g = rgba[i + 1].toInt() and 0xff
                        val b = rgba[i + 2].toInt() and 0xff
                        out[yi++] = ((66 * r + 129 * g + 25 * b + 128) shr 8).plus(16).coerceIn(0, 255).toByte()
                        i += 4
                    }
                }
                var ci = width * height
                var y = 0
                while (y < height) {
                    var x = 0
                    while (x < width) {
                        var r = 0
                        var g = 0
                        var b = 0
                        var count = 0
                        for (dy in 0..1) {
                            val yy = y + dy
                            if (yy >= height) continue
                            for (dx in 0..1) {
                                val xx = x + dx
                                if (xx >= width) continue
                                val i = (yy * width + xx) * 4
                                r += rgba[i].toInt() and 0xff
                                g += rgba[i + 1].toInt() and 0xff
                                b += rgba[i + 2].toInt() and 0xff
                                count++
                            }
                        }
                        if (count == 0) count = 1
                        r /= count
                        g /= count
                        b /= count
                        val v = ((112 * r - 94 * g - 18 * b + 128) shr 8).plus(128).coerceIn(0, 255)
                        val u = ((-38 * r - 74 * g + 112 * b + 128) shr 8).plus(128).coerceIn(0, 255)
                        out[ci++] = v.toByte()
                        out[ci++] = u.toByte()
                        x += 2
                    }
                    y += 2
                }
                return out
            }
        }
    }
}
