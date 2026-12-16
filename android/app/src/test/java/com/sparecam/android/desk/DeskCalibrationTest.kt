package com.sparecam.android.desk

import com.sparecam.android.protocol.ControlState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class DeskCalibrationTest {
    @Test
    fun monitorPresetAppliesTrapezoidCorners() {
        val next = ControlState().withDeskPreset(DeskPresets.MONITOR)
        assertEquals(DeskPresets.MONITOR, next.deskPreset)
        assertEquals(0.20, next.deskX0, 0.0)
        assertEquals(0.30, next.deskY0, 0.0)
        assertEquals(0.80, next.deskX1, 0.0)
        assertEquals(0.30, next.deskY1, 0.0)
        assertEquals(0.94, next.deskX2, 0.0)
        assertEquals(0.90, next.deskY2, 0.0)
        assertEquals(0.06, next.deskX3, 0.0)
        assertEquals(0.90, next.deskY3, 0.0)
    }

    @Test
    fun standPresetAppliesLookDownTrapezoid() {
        val next = ControlState().withDeskPreset(DeskPresets.STAND)
        assertEquals(DeskPresets.STAND, next.deskPreset)
        assertEquals(DeskPresets.STAND_CORNERS, next.deskCorners())
    }

    @Test
    fun draggingCornerForcesCustomPreset() {
        val next = ControlState().withDeskPreset(DeskPresets.MONITOR)
            .withDeskCorner(0, DeskCorner(0.15, 0.25))
        assertEquals(DeskPresets.CUSTOM, next.deskPreset)
        assertEquals(0.15, next.deskX0, 0.0)
        assertEquals(0.25, next.deskY0, 0.0)
        assertEquals(0.80, next.deskX1, 0.0)
    }

    @Test
    fun cornerValuesClampToUnitSquare() {
        val next = ControlState().withDeskCorner(2, DeskCorner(1.4, -0.2))
        assertEquals(1.0, next.deskX2, 0.0)
        assertEquals(0.0, next.deskY2, 0.0)
    }

    @Test
    fun nearestCornerPicksClosestHandle() {
        val corners = DeskPresets.MONITOR_CORNERS
        val index = nearestCornerIndex(
            touchX = 0.20f * 1000f,
            touchY = 0.30f * 1000f,
            width = 1000f,
            height = 1000f,
            corners = corners,
            hitRadiusPx = 80f,
        )
        assertEquals(0, index)
        assertNull(
            nearestCornerIndex(
                touchX = 500f,
                touchY = 500f,
                width = 1000f,
                height = 1000f,
                corners = corners,
                hitRadiusPx = 40f,
            ),
        )
    }
}
