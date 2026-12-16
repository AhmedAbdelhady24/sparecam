package com.sparecam.android.camera

/**
 * Hook for an off-thread GLES desk warp.
 *
 * The encode path talks to [DeskWarpBackend] so a future EGL/GL renderer can
 * replace the CPU reference without touching [com.sparecam.android.service.StreamService].
 * Until that lands, [Cpu] is the production backend (same math as unit tests).
 */
interface DeskWarpBackend {
    fun warp(nv21: ByteArray, width: Int, height: Int, corners: DeskWarp.Corners): Yuv.Rotated
}

object DeskWarpGles {
    @Volatile
    private var backend: DeskWarpBackend = Cpu

    fun current(): DeskWarpBackend = backend

    /** Swap in a GLES implementation once EGL offscreen warp is ready. */
    fun install(next: DeskWarpBackend) {
        backend = next
    }

    fun resetToCpu() {
        backend = Cpu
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
     * Placeholder for a future GLES path. Keeps the type surface ready; always
     * falls back to [Cpu] so streaming stays stable.
     */
    class GlesRenderer : DeskWarpBackend {
        override fun warp(
            nv21: ByteArray,
            width: Int,
            height: Int,
            corners: DeskWarp.Corners,
        ): Yuv.Rotated = Cpu.warp(nv21, width, height, corners)
    }
}
