package org.github.krkr2

import androidx.core.graphics.Insets
import org.junit.Assert.assertEquals
import org.junit.Test

class GameSurfaceTest {
    @Test
    fun fullscreenKeepsAsymmetricInsetsInBothOrientations() {
        val cutoutLeft = Insets.of(100, 0, 0, 24)
        val cutoutRight = Insets.of(0, 0, 100, 24)
        for (insets in listOf(cutoutLeft, cutoutRight)) {
            assertEquals(insets, insets.overlap(2400, 1080, 0, 0, 2400, 1080))
        }
    }

    @Test
    fun decorAndKeyboardSpaceAlreadyTakenByLayoutIsNotSubtractedTwice() {
        val insets = Insets.of(90, 40, 60, 400)
        assertEquals(Insets.NONE, insets.overlap(2400, 1080, 90, 40, 2250, 640))
        assertEquals(Insets.of(40, 20, 20, 100), insets.overlap(2400, 1080, 50, 20, 2310, 760))
    }

    @Test
    fun oversizedInsetsDuringResizeStayWithinTheNewSurface() {
        val stale = Insets.of(0, 0, 1200, 800)
        assertEquals(Insets.of(0, 0, 960, 540), stale.overlap(960, 540, 0, 0, 960, 540))
    }
}
