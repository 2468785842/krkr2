package org.github.krkr2

import android.content.Context
import android.os.Build
import android.util.Log
import android.view.View
import android.view.WindowInsets
import androidx.core.graphics.Insets
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import org.libsdl.app.SDLActivity
import org.libsdl.app.SDLSurface

// Insets are window pixels. Exclude space already removed by the decor or
// adjustResize before reporting the remaining overlap in local view pixels.
internal fun Insets.overlap(
    windowWidth: Int, windowHeight: Int, x: Int, y: Int, width: Int, height: Int,
): Insets = Insets.of(
    (left - x).coerceIn(0, width),
    (top - y).coerceIn(0, height),
    (right - (windowWidth - x - width)).coerceIn(0, width),
    (bottom - (windowHeight - y - height)).coerceIn(0, height),
)

internal fun View.localInsets(insets: Insets): Insets {
    val origin = IntArray(2)
    getLocationInWindow(origin)
    return insets.overlap(rootView.width, rootView.height, origin[0], origin[1], width, height)
}

internal class GameSurface(context: Context, private val onImeHidden: () -> Unit) :
    SDLSurface(context) {
    private var lastSafe: Insets? = null
    private var lastReport: String? = null

    override fun onApplyWindowInsets(view: View, insets: WindowInsets): WindowInsets {
        // SDLSurface 3.4.8 combines even transparent Back gesture zones into
        // the safe area. Replace that report, keeping SDL's IME notification.
        val current = ViewCompat.getRootWindowInsets(this)
            ?: WindowInsetsCompat.toWindowInsetsCompat(insets, this)
        val ime = current.isVisible(WindowInsetsCompat.Type.ime())
        if (ime != mKeyboardVisible) {
            mKeyboardVisible = ime
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                if (ime) SDLActivity.onNativeScreenKeyboardShown()
                else SDLActivity.onNativeScreenKeyboardHidden()
            }
            if (!ime) post { onImeHidden() }
        }
        updateSafeArea(current)
        return insets
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)
        if (changed) ViewCompat.getRootWindowInsets(this)?.let(::updateSafeArea)
    }

    private fun updateSafeArea(insets: WindowInsetsCompat) {
        if (width <= 0 || height <= 0) return
        val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
        val cutout = insets.getInsets(WindowInsetsCompat.Type.displayCutout())
        val ime = insets.getInsets(WindowInsetsCompat.Type.ime())
        val safe = localInsets(Insets.max(Insets.max(bars, cutout), ime))
        if (safe != lastSafe) {
            lastSafe = safe
            SDLActivity.onNativeInsetsChanged(safe.left, safe.right, safe.top, safe.bottom)
        }
        val report = "window=${rootView.width}x${rootView.height} surface=${width}x$height " +
            "status=${insets.isVisible(WindowInsetsCompat.Type.statusBars())} " +
            "nav=${insets.isVisible(WindowInsetsCompat.Type.navigationBars())} " +
            "bars=$bars cutout=$cutout ime=$ime " +
            "gestures=${insets.getInsets(WindowInsetsCompat.Type.systemGestures())} safe=$safe"
        if (report != lastReport) {
            lastReport = report
            Log.d("KrKr2", "[SafeArea] $report")
        }
    }
}
