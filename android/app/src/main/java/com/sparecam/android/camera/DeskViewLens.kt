@file:OptIn(androidx.camera.camera2.interop.ExperimentalCamera2Interop::class)

package com.sparecam.android.camera

import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.os.Build
import androidx.camera.camera2.interop.Camera2CameraInfo
import androidx.camera.core.CameraSelector

/**
 * Picks the widest rear lens for Desk View from Camera2 focal lengths.
 * Pure selection helpers stay unit-testable without CameraX.
 */
object DeskViewLens {
    data class RearLens(
        val cameraId: String,
        val minFocalLengthMm: Float,
    )

    /**
     * Among rear lenses with at least two distinct focal lengths, return the
     * camera id with the shortest focal length (ultra-wide). Otherwise null.
     */
    fun pickUltraWideId(lenses: List<RearLens>): String? {
        if (lenses.size < 2) return null
        val distinctFocals = lenses.map { it.minFocalLengthMm }.distinct()
        if (distinctFocals.size < 2) return null
        return lenses.minByOrNull { it.minFocalLengthMm }?.cameraId
    }

    fun listRearLenses(manager: CameraManager): List<RearLens> {
        val lenses = mutableListOf<RearLens>()
        val seen = mutableSetOf<String>()
        for (id in manager.cameraIdList) {
            appendRearLens(manager, id, lenses, seen)
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.P) continue
            val chars = try {
                manager.getCameraCharacteristics(id)
            } catch (_: Exception) {
                continue
            }
            for (physicalId in chars.physicalCameraIds) {
                appendRearLens(manager, physicalId, lenses, seen)
            }
        }
        return lenses
    }

    fun selectorForCameraId(cameraId: String): CameraSelector =
        CameraSelector.Builder()
            .addCameraFilter { infos ->
                infos.filter { Camera2CameraInfo.from(it).cameraId == cameraId }
            }
            .build()

    private fun appendRearLens(
        manager: CameraManager,
        cameraId: String,
        out: MutableList<RearLens>,
        seen: MutableSet<String>,
    ) {
        if (!seen.add(cameraId)) return
        val chars = try {
            manager.getCameraCharacteristics(cameraId)
        } catch (_: Exception) {
            return
        }
        if (chars.get(CameraCharacteristics.LENS_FACING) != CameraCharacteristics.LENS_FACING_BACK) {
            return
        }
        val focals = chars.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS) ?: return
        val minFocal = focals.minOrNull() ?: return
        out += RearLens(cameraId, minFocal)
    }
}
