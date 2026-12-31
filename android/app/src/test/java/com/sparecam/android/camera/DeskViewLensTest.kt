package com.sparecam.android.camera

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class DeskViewLensTest {
    @Test
    fun picksShortestFocalWhenMultipleRearLensesExist() {
        val lenses = listOf(
            DeskViewLens.RearLens("0", 4.2f),
            DeskViewLens.RearLens("2", 1.8f),
            DeskViewLens.RearLens("3", 6.5f),
        )
        assertEquals("2", DeskViewLens.pickUltraWideId(lenses))
    }

    @Test
    fun returnsNullWhenOnlyOneRearLens() {
        assertNull(DeskViewLens.pickUltraWideId(listOf(DeskViewLens.RearLens("0", 4.2f))))
    }

    @Test
    fun returnsNullWhenEmpty() {
        assertNull(DeskViewLens.pickUltraWideId(emptyList()))
    }

    @Test
    fun returnsNullWhenAllFocalsMatch() {
        val lenses = listOf(
            DeskViewLens.RearLens("0", 4.2f),
            DeskViewLens.RearLens("1", 4.2f),
        )
        assertNull(DeskViewLens.pickUltraWideId(lenses))
    }
}
