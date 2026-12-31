package org.github.krkr2

internal const val UPDATE_CHECK_INTERVAL_MS = 24 * 60 * 60 * 1000L

// Persist attempt time, not just success time: offline starts and HTTP errors
// must not generate a request every time the app enters the foreground.
// A clock rollback invalidates a future timestamp rather than suppressing
// automatic checks indefinitely. Manual checks do not use this gate.
internal fun shouldCheckForUpdate(enabled: Boolean, lastAttempt: Long, now: Long): Boolean =
    enabled && (lastAttempt <= 0L || now < lastAttempt || now - lastAttempt >= UPDATE_CHECK_INTERVAL_MS)
