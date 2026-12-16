package com.sparecam.android.desk

import android.content.Context
import android.provider.Settings
import com.sparecam.android.protocol.ControlState

/** Normalized desk-quad corners in raw frame space, order TL → TR → BR → BL. */
data class DeskCorner(val x: Double, val y: Double) {
    fun clamped(): DeskCorner = DeskCorner(x.coerceIn(0.0, 1.0), y.coerceIn(0.0, 1.0))
}

data class DeskCalibration(
    val preset: String = DeskPresets.CUSTOM,
    val corners: List<DeskCorner> = DeskPresets.IDENTITY,
) {
    init {
        require(corners.size == 4) { "desk calibration needs four corners" }
    }
}

object DeskPresets {
    const val CUSTOM = "custom"
    const val MONITOR = "monitor"
    const val STAND = "stand"

    /** Full-frame identity (no crop). */
    val IDENTITY = listOf(
        DeskCorner(0.0, 0.0),
        DeskCorner(1.0, 0.0),
        DeskCorner(1.0, 1.0),
        DeskCorner(0.0, 1.0),
    )

    /**
     * Phone above a monitor bezel: trapezoid wider at the bottom of the image
     * (desk/keyboard area opens toward the user).
     */
    val MONITOR_CORNERS = listOf(
        DeskCorner(0.20, 0.30),
        DeskCorner(0.80, 0.30),
        DeskCorner(0.94, 0.90),
        DeskCorner(0.06, 0.90),
    )

    /**
     * Phone on a stand looking down: slightly taller inset trapezoid for a
     * steeper look-down angle.
     */
    val STAND_CORNERS = listOf(
        DeskCorner(0.24, 0.18),
        DeskCorner(0.76, 0.18),
        DeskCorner(0.92, 0.86),
        DeskCorner(0.08, 0.86),
    )

    fun cornersFor(preset: String): List<DeskCorner> = when (preset) {
        MONITOR -> MONITOR_CORNERS
        STAND -> STAND_CORNERS
        else -> IDENTITY
    }

    fun normalizePreset(value: String): String = when (value) {
        MONITOR, STAND, CUSTOM -> value
        else -> CUSTOM
    }
}

fun ControlState.deskCorners(): List<DeskCorner> = listOf(
    DeskCorner(deskX0, deskY0),
    DeskCorner(deskX1, deskY1),
    DeskCorner(deskX2, deskY2),
    DeskCorner(deskX3, deskY3),
)

fun ControlState.withDeskCalibration(calibration: DeskCalibration): ControlState {
    val corners = calibration.corners.map { it.clamped() }
    return copy(
        deskPreset = DeskPresets.normalizePreset(calibration.preset),
        deskX0 = corners[0].x,
        deskY0 = corners[0].y,
        deskX1 = corners[1].x,
        deskY1 = corners[1].y,
        deskX2 = corners[2].x,
        deskY2 = corners[2].y,
        deskX3 = corners[3].x,
        deskY3 = corners[3].y,
    )
}

fun ControlState.withDeskPreset(preset: String): ControlState {
    val normalized = DeskPresets.normalizePreset(preset)
    return if (normalized == DeskPresets.CUSTOM) {
        copy(deskPreset = DeskPresets.CUSTOM)
    } else {
        withDeskCalibration(DeskCalibration(normalized, DeskPresets.cornersFor(normalized)))
    }
}

fun ControlState.withDeskCorner(index: Int, corner: DeskCorner): ControlState {
    val next = deskCorners().toMutableList()
    next[index.coerceIn(0, 3)] = corner.clamped()
    return withDeskCalibration(DeskCalibration(DeskPresets.CUSTOM, next))
}

fun ControlState.toDeskCalibration(): DeskCalibration =
    DeskCalibration(DeskPresets.normalizePreset(deskPreset), deskCorners())

/**
 * Persists desk calibration per phone (ANDROID_ID). Live sync still goes through
 * [ControlState] on the control channel; this is the device-local restore source.
 */
class DeskCalibrationStore(context: Context) {
    private val app = context.applicationContext
    private val prefs = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun deviceKey(): String {
        val id = Settings.Secure.getString(app.contentResolver, Settings.Secure.ANDROID_ID)
        return id?.takeIf { it.isNotBlank() } ?: "local"
    }

    fun load(deviceKey: String = deviceKey()): DeskCalibration? {
        val prefix = keyPrefix(deviceKey)
        if (!prefs.contains("${prefix}preset")) return null
        val preset = DeskPresets.normalizePreset(prefs.getString("${prefix}preset", DeskPresets.CUSTOM)!!)
        val corners = (0 until 4).map { i ->
            DeskCorner(
                prefs.getFloat("${prefix}x$i", defaultX(i)).toDouble(),
                prefs.getFloat("${prefix}y$i", defaultY(i)).toDouble(),
            ).clamped()
        }
        return DeskCalibration(preset, corners)
    }

    fun save(calibration: DeskCalibration, deviceKey: String = deviceKey()) {
        val prefix = keyPrefix(deviceKey)
        val corners = calibration.corners.map { it.clamped() }
        prefs.edit()
            .putString("${prefix}preset", DeskPresets.normalizePreset(calibration.preset))
            .putFloat("${prefix}x0", corners[0].x.toFloat())
            .putFloat("${prefix}y0", corners[0].y.toFloat())
            .putFloat("${prefix}x1", corners[1].x.toFloat())
            .putFloat("${prefix}y1", corners[1].y.toFloat())
            .putFloat("${prefix}x2", corners[2].x.toFloat())
            .putFloat("${prefix}y2", corners[2].y.toFloat())
            .putFloat("${prefix}x3", corners[3].x.toFloat())
            .putFloat("${prefix}y3", corners[3].y.toFloat())
            .apply()
    }

    fun saveFrom(control: ControlState, deviceKey: String = deviceKey()) {
        save(control.toDeskCalibration(), deviceKey)
    }

    private fun keyPrefix(deviceKey: String): String = "desk.$deviceKey."

    private fun defaultX(index: Int): Float = when (index) {
        0, 3 -> 0f
        else -> 1f
    }

    private fun defaultY(index: Int): Float = when (index) {
        0, 1 -> 0f
        else -> 1f
    }

    companion object {
        private const val PREFS = "sparecam_desk"
    }
}

fun nearestCornerIndex(
    touchX: Float,
    touchY: Float,
    width: Float,
    height: Float,
    corners: List<DeskCorner>,
    hitRadiusPx: Float,
): Int? {
    if (width <= 0f || height <= 0f || corners.size != 4) return null
    var best = -1
    var bestDist = hitRadiusPx * hitRadiusPx
    corners.forEachIndexed { index, corner ->
        val dx = touchX - (corner.x.toFloat() * width)
        val dy = touchY - (corner.y.toFloat() * height)
        val dist = dx * dx + dy * dy
        if (dist <= bestDist) {
            bestDist = dist
            best = index
        }
    }
    return best.takeIf { it >= 0 }
}
