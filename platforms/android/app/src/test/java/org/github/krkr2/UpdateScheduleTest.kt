package org.github.krkr2

import org.junit.Assert.*
import org.junit.Test

class UpdateScheduleTest {
    private val last = 1_700_000_000_000L

    @Test
    fun firstLaunchAndDisabledSetting() {
        assertTrue(shouldCheckForUpdate(true, 0, last))
        assertFalse(shouldCheckForUpdate(false, 0, last))
        assertFalse(shouldCheckForUpdate(false, last, last + UPDATE_CHECK_INTERVAL_MS))
    }

    @Test
    fun persistsOneAttemptPer24HoursAcrossLaunches() {
        assertFalse(shouldCheckForUpdate(true, last, last))
        assertFalse(shouldCheckForUpdate(true, last, last + UPDATE_CHECK_INTERVAL_MS - 1))
        assertTrue(shouldCheckForUpdate(true, last, last + UPDATE_CHECK_INTERVAL_MS))
        assertTrue(shouldCheckForUpdate(true, last, last + UPDATE_CHECK_INTERVAL_MS * 2))
    }

    @Test
    fun clockRollbackDoesNotDisableUpdatesForever() {
        assertTrue(shouldCheckForUpdate(true, last, last - 1))
        assertFalse(shouldCheckForUpdate(false, last, last - 1))
        // Once the corrected time is stored, the next launch is throttled.
        assertFalse(shouldCheckForUpdate(true, last - 1, last))
    }
}
