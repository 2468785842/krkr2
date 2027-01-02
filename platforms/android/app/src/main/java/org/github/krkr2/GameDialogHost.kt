package org.github.krkr2

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.Toast
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.graphics.Insets
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import org.github.krkr2.ui.theme.KrkrTheme
import org.json.JSONObject

// The engine thread only touches this mailbox. No lock is held during JSON
// parsing, Compose updates or TJS callbacks. A full inbox asks JNI to retry.
internal class DialogMailbox {
    private val frames = ArrayDeque<ByteArray>()
    private val commands = ArrayDeque<ByteArray>()
    private var bytes = 0
    private var commandBytes = 0
    private var running = false
    private var cancel = false

    @Synchronized fun resume() { running = true }

    @Synchronized fun reset(alive: Boolean, pause: Boolean): Boolean {
        running = !pause
        cancel = cancel || alive || frames.isNotEmpty() || commands.isNotEmpty()
        frames.clear()
        commands.clear()
        bytes = 0
        commandBytes = 0
        return cancel
    }

    @Synchronized fun post(frame: ByteArray): Int {
        if (!running || cancel) {
            cancel = false // -1 has the same meaning as polling the cancellation marker.
            return -1
        }
        if (frames.size >= 32 || bytes + frame.size > 4 * 1024 * 1024) return 0
        frames.addLast(frame)
        bytes += frame.size
        return 1
    }

    @Synchronized fun read(): ByteArray? {
        val frame = frames.removeFirstOrNull() ?: return null
        bytes -= frame.size
        return frame
    }

    // Reserve room for explicit button presses and cancellation even if
    // the engine has stopped polling during a stream of slider updates.
    @Synchronized fun enqueue(bytes: ByteArray, priority: Boolean = false): Boolean {
        val limit = if (priority) 1024 * 1024 else 960 * 1024
        val count = if (priority) 256 else 224
        if (!running || cancel || commands.size >= count || bytes.size > limit - commandBytes)
            return false
        commands.addLast(bytes)
        commandBytes += bytes.size
        return true
    }

    @Synchronized fun poll(): ByteArray? {
        if (cancel) {
            cancel = false
            return ByteArray(0)
        }
        val command = commands.removeFirstOrNull() ?: return null
        commandBytes -= command.size
        return command
    }
}

// SDL uses adjustResize. Only subtract the part of the window insets that
// still overlaps this view, including after a rotation or a keyboard resize.
private class DialogOverlay(activity: GameActivity) : FrameLayout(activity) {
    var safe by mutableStateOf(Insets.NONE)
        private set

    init {
        ViewCompat.setOnApplyWindowInsetsListener(this) { _, insets ->
            applySafeArea(insets)
            insets
        }
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)
        if (changed) ViewCompat.getRootWindowInsets(this)?.let(::applySafeArea)
    }

    private fun applySafeArea(insets: WindowInsetsCompat) {
        if (width <= 0 || height <= 0) return
        val mask = WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout() or
            WindowInsetsCompat.Type.ime() or WindowInsetsCompat.Type.systemGestures()
        safe = localInsets(insets.getInsets(mask))
    }
}

internal class GameDialogHost(private val activity: GameActivity) {
    private val handler = Handler(Looper.getMainLooper())
    private val mailbox = DialogMailbox()
    private val protocol = GameDialogProtocol()
    private var view: DialogOverlay? = null
    private var nextBusyNotice = 0L
    private var windows by mutableStateOf<List<GameDialog>>(emptyList())
    val modal get() = windows.lastOrNull()?.modal == true

    fun post(frame: ByteArray): Int {
        val result = mailbox.post(frame)
        if (result == 1) handler.post(::accept)
        return result
    }

    fun poll() = mailbox.poll()
    fun resume() = mailbox.resume()

    fun pause() {
        // An idle channel survives a pause. Its next create continues the
        // protocol sequence and request numbers from the previous window.
        if (mailbox.reset(protocol.hasDialogs, pause = true)) protocol.clear()
        render()
    }

    private fun accept() {
        val frame = mailbox.read() ?: return
        try {
            protocol.accept(JSONObject(frame.toString(Charsets.UTF_8)))
            render()
        } catch (failure: Exception) {
            Log.e("KrKr2", "Cannot display game dialog", failure)
            mailbox.reset(alive = true, pause = false)
            protocol.clear()
            render()
        }
    }

    private fun render() {
        val wasModal = modal
        windows = protocol.visible
        if (wasModal != modal) activity.dialogModalChanged(modal)
        if (windows.isEmpty()) {
            val overlay = view ?: return
            view = null
            val focused = overlay.hasFocus()
            (overlay.parent as? ViewGroup)?.removeView(overlay)
            if (focused) activity.restoreGameFocus()
            return
        }
        if (view == null) {
            val root = activity.findViewById<ViewGroup>(android.R.id.content)
            val overlay = DialogOverlay(activity)
            view = overlay
            val content = activity.composeOverlay()
            content.setContent {
                KrkrTheme(AppAppearance.isDarkTheme(activity)) {
                    GameDialogWindows(windows, this, overlay.safe)
                }
            }
            overlay.addView(content, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            root.addView(overlay, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        }
        view?.isClickable = modal
    }

    fun bringToFront() = view?.bringToFront()

    fun raise(key: DialogKey) {
        if (!modal && windows.lastOrNull()?.key != key) {
            protocol.raise(key)
            render()
        }
    }

    fun pendingEdit(key: DialogKey, id: Int) = protocol.pendingEdit(key, id)

    fun send(key: DialogKey, name: String, id: Int? = null, fields: JSONObject = JSONObject()): Boolean {
        return protocol.command(key, name, id, fields) { bytes ->
            val ok = mailbox.enqueue(bytes, name == "click" || name == "cancel")
            if (!ok && SystemClock.uptimeMillis() >= nextBusyNotice) {
                nextBusyNotice = SystemClock.uptimeMillis() + 2000
                Toast.makeText(activity, R.string.game_dialog_busy, Toast.LENGTH_SHORT).show()
            }
            ok
        } != null
    }

    fun back(): Boolean {
        val dialog = windows.lastOrNull() ?: return false
        val popup = dialog.widgets.firstOrNull { it.data.optBoolean("dropped") }
        if (popup != null) send(dialog.key, "popup", popup.id, JSONObject().put("value", 0))
        else send(dialog.key, "cancel")
        return true
    }

    fun dispatchKey(event: KeyEvent): Boolean {
        if (!modal && view?.hasFocus() != true) return false
        if (event.keyCode == KeyEvent.KEYCODE_ESCAPE) {
            if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) back()
            return true
        }
        if (view?.hasFocus() == true && view?.dispatchKeyEvent(event) == true) return true
        if (event.keyCode == KeyEvent.KEYCODE_ENTER || event.keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER) {
            val dialog = windows.lastOrNull() ?: return false
            val target = dialog.widgets.firstOrNull {
                it.enabled && it.visible && it.type == "button" &&
                    (it.id == dialog.focus || it.style and 15 == 1)
            }
            if (target != null) {
                if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) send(dialog.key, "click", target.id)
                return true
            }
        }
        return modal
    }

    fun dispatchMotion(event: MotionEvent): Boolean {
        if (!modal) return false
        view?.dispatchGenericMotionEvent(event)
        return true
    }
}
