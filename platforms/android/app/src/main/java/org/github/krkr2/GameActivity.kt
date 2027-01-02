package org.github.krkr2

import android.content.Context
import android.os.Bundle
import android.os.Looper
import android.os.Process
import android.util.Log
import android.view.ContextThemeWrapper
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.ArrayAdapter
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.annotation.Keep
import androidx.appcompat.app.AlertDialog
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeContentPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.ViewModelStore
import androidx.lifecycle.ViewModelStoreOwner
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.lifecycle.setViewTreeViewModelStoreOwner
import androidx.savedstate.SavedStateRegistry
import androidx.savedstate.SavedStateRegistryController
import androidx.savedstate.SavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import com.google.android.material.button.MaterialButton
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.android.material.textfield.TextInputEditText
import com.google.android.material.textfield.TextInputLayout
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import org.github.krkr2.ui.theme.KrkrTheme
import org.github.krkr2.win32dialog.Win32Dialog
import org.json.JSONArray
import org.libsdl.app.SDLActivity
import org.libsdl.app.SDLSurface
import java.io.File
import java.util.concurrent.CountDownLatch
import kotlin.time.Duration.Companion.milliseconds

class GameActivity : SDLActivity(), LifecycleOwner, ViewModelStoreOwner, SavedStateRegistryOwner {
    override fun attachBaseContext(newBase: Context) {
        super.attachBaseContext(AppAppearance.localizedContext(newBase))
    }

    private val lifecycleRegistry = LifecycleRegistry(this)
    private val viewModelStoreOwner = ViewModelStore()
    private val savedStateController = SavedStateRegistryController.create(this)

    override val lifecycle: Lifecycle get() = lifecycleRegistry
    override val viewModelStore: ViewModelStore get() = viewModelStoreOwner
    override val savedStateRegistry: SavedStateRegistry get() = savedStateController.savedStateRegistry

    private var activeDialog: DialogSession? = null
    private val win32Dialogs = Win32Dialog.Host(this)
    private val gameDialogs = GameDialogHost(this)
    private var resumed = false
    private var loadingOverlay: ComposeView? = null
    private var gameMenu: GameMenuOverlay? = null

    private class DialogSession {
        val dismissed = CountDownLatch(1)
        var result: Array<String>? = null
        var dialog: AlertDialog? = null
    }

    override fun getLibraries(): Array<String> {
        // SDL is linked statically into libkrkr2.
        return arrayOf("krkr2")
    }

    fun launchArguments(): Array<String> {
        return intent.getStringArrayExtra(EXTRA_ARGUMENTS) ?: emptyArray()
    }

    fun launchLogDirectory(): String = intent.getStringExtra(EXTRA_LOG_DIR).orEmpty()

    override fun createSDLSurface(context: Context): SDLSurface =
        GameSurface(context, ::restoreImmersiveMode)

    // The shared Android window stays fullscreen regardless of script window
    // style. SDL 3.4.8's legacy handler also zeros native insets on API 30–34.
    // Intercept the initial request in super.onCreate and all native requests
    // before SDL queues that handler or waits for a resize on the UI thread.
    override fun sendCommand(command: Int, data: Any?): Boolean {
        if (command != COMMAND_CHANGE_WINDOW_STYLE) return super.sendCommand(command, data)
        runOnUiThread { restoreImmersiveMode() }
        return true
    }

    private fun hideSystemBars() {
        WindowCompat.getInsetsController(window, window.decorView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(WindowInsetsCompat.Type.systemBars())
        }
    }

    private fun restoreImmersiveMode() {
        if (!resumed || !hasWindowFocus() || mBrokenLibraries || isFinishing || isDestroyed) return
        val insets = ViewCompat.getRootWindowInsets(window.decorView)
        if (insets?.isVisible(WindowInsetsCompat.Type.ime()) != true) hideSystemBars()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) restoreImmersiveMode()
    }

    @Suppress("DEPRECATION")
    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        savedStateController.performRestore(state)
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_CREATE)
        if (!mBrokenLibraries) {
            // The theme covers the starting window. Switch to one controller
            // before first layout so FLAG_FULLSCREEN cannot suppress IME insets.
            window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
            WindowCompat.setDecorFitsSystemWindows(window, false)
            hideSystemBars()
            // SDLActivity is not a ComponentActivity. WindowRecomposer looks
            // up the owner from the content root, above nested ComposeViews.
            window.decorView.setViewTreeLifecycleOwner(this)
            window.decorView.setViewTreeViewModelStoreOwner(this)
            window.decorView.setViewTreeSavedStateRegistryOwner(this)
            showLoadingOverlay()
        } else {
            val directory = launchLogDirectory()
            if (directory.isNotEmpty()) {
                appendLauncherLog(File(directory), "Native libraries failed to load")
            }
        }
    }

    internal fun composeOverlay(): ComposeView {
        val view = ComposeView(this)
        view.id = View.generateViewId()
        view.setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnDetachedFromWindow)
        return view
    }

    private fun showLoadingOverlay() {
        val root = findViewById<ViewGroup>(android.R.id.content) ?: return
        val view = composeOverlay()
        val title = intent.getStringExtra(EXTRA_TITLE).orEmpty()
        val logDir = intent.getStringExtra(EXTRA_LOG_DIR)
        val logFile = if (!logDir.isNullOrEmpty()) {
            File(logDir, "krkr.console.log")
        } else {
            null
        }
        val darkTheme = AppAppearance.isDarkTheme(this)
        view.setContent {
            KrkrTheme(darkTheme = darkTheme) {
                GameLoadingOverlay(title, logFile)
            }
        }
        loadingOverlay = view
        root.addView(
            view,
            ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
    }

    private fun hideLoadingOverlay() {
        val overlay = loadingOverlay
        loadingOverlay = null
        (overlay?.parent as? ViewGroup)?.removeView(overlay)
    }

    fun onFirstFramePresented() {
        runOnUiThread {
            if (isFinishing || isDestroyed || gameMenu != null) return@runOnUiThread
            hideLoadingOverlay()
            val root = findViewById<ViewGroup>(android.R.id.content) ?: return@runOnUiThread
            gameMenu = GameMenuOverlay(this).also {
                it.visibility = if (resumed && activeDialog == null && !gameDialogs.modal) View.VISIBLE else View.GONE
                root.addView(it, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
            }
            gameDialogs.bringToFront()
        }
    }

    fun onGameMenu(json: String) {
        runOnUiThread {
            try {
                gameMenu?.update(json)
            } catch (failure: Exception) {
                Log.e("KrKr2", "Cannot decode game menu", failure)
                gameMenu?.close()
            }
        }
    }

    fun onGameSettingsApplied(success: Boolean) {
        runOnUiThread { gameMenu?.settingsApplied(success) }
    }

    external fun setPanelOpen(open: Boolean)
    external fun selectGameItem(session: Long, window: Long, version: Long, id: Long)
    external fun applyGameSettings(pairs: Array<String>): Boolean
    external fun requestGameKey(name: String): Boolean
    external fun requestGameClose()

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        if (gameDialogs.dispatchMotion(event)) return true
        val menu = gameMenu
        if (menu?.expanded != true) return super.dispatchGenericMotionEvent(event)
        menu.dispatchGenericMotionEvent(event)
        return true
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK &&
            !event.isFromSource(InputDevice.SOURCE_MOUSE)
        ) {
            if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) {
                onBackPressed()
            }
            return true
        }
        if (gameMenu?.expanded == true && event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN &&
            event.keyCode != KeyEvent.KEYCODE_VOLUME_UP
        ) {
            if (event.keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP &&
                !event.isCanceled) gameMenu?.back()
            return true
        }
        if (event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN && event.keyCode != KeyEvent.KEYCODE_VOLUME_UP &&
            gameDialogs.dispatchKey(event)) return true
        return super.dispatchKeyEvent(event)
    }

    internal fun hideKeyboard() {
        WindowInsetsControllerCompat(window, window.decorView).hide(WindowInsetsCompat.Type.ime())
    }

    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (gameMenu?.expanded == true) {
            gameMenu?.back()
            return
        }
        val decor = window.decorView
        val insets = ViewCompat.getRootWindowInsets(decor)
        if (insets != null && insets.isVisible(WindowInsetsCompat.Type.ime())) {
            WindowInsetsControllerCompat(window, decor).hide(WindowInsetsCompat.Type.ime())
            return
        }
        if (gameDialogs.back()) return
        // Back follows the original touch-player mapping: deliver ESC to the
        // game so KAG can open its menu / return to the previous page instead
        // of closing the process immediately.
        if (SDLActivity.mBrokenLibraries || !requestGameKey("Escape")) {
            super.onBackPressed()
        }
    }

    override fun onStart() {
        super.onStart()
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_START)
    }

    override fun onResume() {
        win32Dialogs.resume()
        gameDialogs.resume()
        super.onResume()
        resumed = true
        restoreImmersiveMode()
        gameMenu?.apply {
            visibility = View.VISIBLE
            restore()
        }
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_RESUME)
    }

    override fun onPause() {
        resumed = false
        gameDialogs.pause()
        win32Dialogs.pause()
        gameMenu?.apply {
            close()
            visibility = View.GONE
        }
        activeDialog?.let { complete(it, -1, "") }
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_PAUSE)
        super.onPause()
    }

    override fun onStop() {
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_STOP)
        super.onStop()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        savedStateController.performSave(outState)
        super.onSaveInstanceState(outState)
    }

    override fun onDestroy() {
        gameDialogs.pause()
        win32Dialogs.pause()
        hideLoadingOverlay()
        gameMenu?.let { (it.parent as? ViewGroup)?.removeView(it) }
        gameMenu = null
        activeDialog?.let { complete(it, -1, "") }
        lifecycleRegistry.handleLifecycleEvent(Lifecycle.Event.ON_DESTROY)
        viewModelStoreOwner.clear()
        super.onDestroy()
        // Never reuse process-wide TJS/runtime state for a second game.
        Process.killProcess(Process.myPid())
    }

    // Called by Win32DialogBackend_android.cpp on SDL's engine thread.
    fun createWin32Dialog(title: String, width: Int, height: Int, pointSize: Int): Win32Dialog =
        win32Dialogs.create(title, width, height, pointSize)

    // JNI passes complete UTF-8 v1 frames without a line delimiter. A full
    // mailbox returns zero, so the engine retains the frame until retry.
    @Keep fun postDialogFrame(frame: ByteArray): Int = gameDialogs.post(frame)
    @Keep fun pollDialogCommand(): ByteArray? = gameDialogs.poll()

    internal fun dialogModalChanged(modal: Boolean) {
        if (modal) gameMenu?.close()
        loadingOverlay?.importantForAccessibility = if (modal) View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
            else View.IMPORTANT_FOR_ACCESSIBILITY_AUTO
        gameMenu?.visibility = if (resumed && activeDialog == null && !modal) View.VISIBLE else View.GONE
    }

    internal fun restoreGameFocus() {
        hideKeyboard()
        if (resumed) mSurface?.requestFocus()
    }

    // Called synchronously on SDL's native thread. Only the Android UI thread
    // owns Android views. Pause/destroy always release the waiting engine.
    fun showEngineDialog(
        mode: Int, title: String?, text: String?,
        initial: String?, buttons: Array<String>?,
    ): Array<String>? {
        if (Looper.getMainLooper().isCurrentThread) {
            return null
        }
        val session = DialogSession()
        runOnUiThread {
            if (!resumed || isFinishing || activeDialog != null) {
                complete(session, -1, "")
                return@runOnUiThread
            }
            activeDialog = session
            gameMenu?.apply {
                close()
                visibility = View.GONE
            }
            try {
                if (mode == OPEN || mode == SAVE) {
                    val named = File(initial ?: "")
                    var folder = if (named.isAbsolute) named.parentFile else File(text ?: "")
                    if (folder == null || !folder.isAbsolute || !folder.isDirectory) {
                        folder = filesDir
                    }
                    showFiles(session, title ?: "", folder, named.name, mode == SAVE)
                } else {
                    showPrompt(
                        session, mode, title ?: "", text ?: "",
                        initial ?: "", buttons ?: emptyArray()
                    )
                }
            } catch (failure: RuntimeException) {
                Log.e("KrKr2", "Cannot open engine dialog", failure)
                complete(session, -1, "")
            }
        }
        return try {
            session.dismissed.await()
            session.result
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
            runOnUiThread { complete(session, -1, "") }
            null
        }
    }

    private fun complete(session: DialogSession, index: Int, value: String) {
        if (session.result != null) {
            return
        }
        session.result = arrayOf(index.toString(), value)
        if (activeDialog === session) {
            activeDialog = null
            if (resumed && !gameDialogs.modal) gameMenu?.visibility = View.VISIBLE
        }
        dismissForReplacement(session)
        session.dismissed.countDown()
    }

    private fun dismissForReplacement(session: DialogSession) {
        session.dialog?.let { dialog ->
            dialog.setOnDismissListener(null)
            dialog.dismiss()
        }
        session.dialog = null
    }

    private fun show(session: DialogSession, builder: MaterialAlertDialogBuilder) {
        val dialog = builder.create()
        session.dialog = dialog
        dialog.setOnDismissListener { complete(session, -1, "") }
        dialog.show()
    }

    private fun showPrompt(
        session: DialogSession, mode: Int, title: String, text: String,
        initial: String, suppliedButtons: Array<String>,
    ) {
        val builder = MaterialAlertDialogBuilder(this).setTitle(title)
        if (mode == MENU) {
            showPopup(session, title, GameMenuItem.parse(JSONArray(text)))
            return
        }
        val buttons = if (suppliedButtons.isEmpty()) {
            arrayOf(getString(R.string.ok))
        } else {
            suppliedButtons
        }
        val body = body()
        val edit = if (mode == TEXT) addInput(body, 0, initial) else null
        if (buttons.size <= 3) {
            builder.setMessage(text)
            if (edit != null) {
                builder.setView(body)
            }
            builder.setPositiveButton(buttons[0]) { _, _ -> choose(session, 0, edit) }
            if (buttons.size >= 2) {
                builder.setNegativeButton(buttons[1]) { _, _ -> choose(session, 1, edit) }
            }
            if (buttons.size == 3) {
                builder.setNeutralButton(buttons[2]) { _, _ -> choose(session, 2, edit) }
            }
        } else {
            val description = TextView(body.context)
            description.text = text
            body.addView(description, 0)
            for (i in buttons.indices) {
                val index = i
                val button = MaterialButton(body.context)
                button.text = buttons[i]
                button.setOnClickListener { choose(session, index, edit) }
                body.addView(
                    button,
                    LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                )
            }
            val scroll = ScrollView(this)
            scroll.addView(body)
            builder.setView(scroll)
        }
        show(session, builder)
    }

    private fun showPopup(
        session: DialogSession, title: String, items: List<GameMenuItem>,
        previous: (() -> Unit)? = null,
    ) {
        val labels = items.map { item ->
            if (item.separator) "────────" else buildString {
                if (item.radio) append(if (item.checked) "◉ " else "○ ")
                else if (item.checked) append("✓ ")
                append(item.caption)
                if (item.shortcut.isNotEmpty()) append("   ").append(item.shortcut)
                if (item.children.isNotEmpty()) append("  ›")
            }
        }
        val adapter = object : ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, labels) {
            override fun areAllItemsEnabled() = false
            override fun isEnabled(position: Int) = items[position].selectable
            override fun getView(position: Int, convertView: View?, parent: ViewGroup): View =
                super.getView(position, convertView, parent).apply { isEnabled = items[position].selectable }
        }
        val builder = MaterialAlertDialogBuilder(this).setTitle(title).setAdapter(adapter) { _, index ->
            val item = items[index]
            if (item.children.isEmpty()) complete(session, 0, item.id.toString())
            else {
                dismissForReplacement(session)
                showPopup(session, item.caption, item.children) { showPopup(session, title, items, previous) }
            }
        }
        if (previous != null) builder.setNegativeButton(R.string.back) { _, _ ->
            dismissForReplacement(session)
            previous()
        }
        show(session, builder)
    }

    private fun choose(session: DialogSession, index: Int, text: TextInputEditText?) {
        complete(session, index, text?.text?.toString() ?: "")
    }

    private fun showFiles(
        session: DialogSession, title: String, folder: File,
        filename: String, save: Boolean,
    ) {
        val entries = ArrayList<File>()
        val labels = ArrayList<String>()
        val parent = folder.parentFile
        if (parent != null && parent.canRead()) {
            entries.add(parent)
            labels.add("↑ " + getString(R.string.parent_folder))
        }
        val files = folder.listFiles { file -> file.isDirectory || file.isFile }
        if (files != null) {
            files.sortWith(
                compareBy<File> { it.isFile }.thenBy(String.CASE_INSENSITIVE_ORDER) { it.name }
            )
            for (file in files) {
                entries.add(file)
                labels.add(file.name + if (file.isDirectory) "/" else "")
            }
        }

        val builder = MaterialAlertDialogBuilder(this)
            .setTitle(title.ifEmpty { getString(R.string.choose_file) })
            .setNegativeButton(android.R.string.cancel, null)

        val body = body()
        val path = TextView(body.context)
        path.text = folder.absolutePath
        body.addView(path)
        val name = if (save) addInput(body, R.string.file_name, filename) else null

        // List item callbacks dismiss their original dialog. Detach its dismiss
        // listener before opening the next directory or overwrite prompt.
        builder.setView(body).setItems(labels.toTypedArray()) { _, index ->
            val file = entries[index]
            dismissForReplacement(session)
            if (file.isDirectory) {
                showFiles(session, title, file, filename, save)
            } else if (save) {
                confirmOverwrite(session, file)
            } else {
                complete(session, 0, file.absolutePath)
            }
        }
        if (save) {
            builder.setPositiveButton(R.string.save, null)
        }
        show(session, builder)
        if (save) {
            val input = name ?: return
            session.dialog?.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
                val value = input.text.toString()
                if (!GameLibrary.validName(value)) {
                    input.error = getString(R.string.invalid_file_name)
                    return@setOnClickListener
                }
                val file = File(folder, value)
                if (file.isDirectory) {
                    input.error = getString(R.string.invalid_file_name)
                } else if (file.exists()) {
                    dismissForReplacement(session)
                    confirmOverwrite(session, file)
                } else {
                    complete(session, 0, file.absolutePath)
                }
            }
        }
    }

    private fun confirmOverwrite(session: DialogSession, file: File) {
        show(
            session,
            MaterialAlertDialogBuilder(this).setTitle(R.string.overwrite_file)
                .setMessage(file.name)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.replace) { _, _ ->
                    complete(session, 0, file.absolutePath)
                }
        )
    }

    private fun body(): LinearLayout {
        val context = ContextThemeWrapper(this, R.style.Theme_KrKr2)
        val layout = LinearLayout(context)
        layout.orientation = LinearLayout.VERTICAL
        val margin = Math.round(24 * resources.displayMetrics.density)
        layout.setPadding(margin, margin / 2, margin, 0)
        return layout
    }

    private fun addInput(body: LinearLayout, hint: Int, initial: String): TextInputEditText {
        val layout = TextInputLayout(body.context)
        val field = TextInputEditText(layout.context)
        field.isSingleLine = true
        field.setText(initial)
        if (hint != 0) {
            layout.hint = getString(hint)
        }
        layout.addView(field)
        body.addView(
            layout,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        )
        return field
    }

    companion object {
        const val EXTRA_ARGUMENTS = "org.github.krkr2.launchArguments"
        const val EXTRA_TITLE = "org.github.krkr2.gameTitle"
        const val EXTRA_GAME_PATH = "org.github.krkr2.gamePath"
        const val EXTRA_LOG_DIR = "org.github.krkr2.logDir"

        private const val MESSAGE = 0
        private const val TEXT = 1
        private const val MENU = 2
        private const val OPEN = 3
        private const val SAVE = 4
    }
}

private const val LOG_POLL_MS = 400L

@Composable
private fun GameLoadingOverlay(title: String, logFile: File?) {
    var showLogs by remember { mutableStateOf(false) }
    var logText by remember { mutableStateOf("") }
    val logScroll = rememberScrollState()
    val emptyLog = stringResource(R.string.no_logs)
    LaunchedEffect(showLogs, logFile) {
        if (!showLogs) return@LaunchedEffect
        while (isActive) {
            val tail = if (logFile == null) "" else readLogTail(logFile, 16 * 1024)
            logText = tail.ifEmpty { emptyLog }
            delay(LOG_POLL_MS.milliseconds)
        }
    }
    LaunchedEffect(logText, showLogs) {
        if (showLogs) {
            withFrameNanos { }
            logScroll.scrollTo(logScroll.maxValue)
        }
    }
    Box(
        Modifier.fillMaxSize().background(MaterialTheme.colorScheme.surface),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            Modifier.safeContentPadding().padding(32.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            CircularProgressIndicator(
                Modifier.size(48.dp),
                color = MaterialTheme.colorScheme.primary,
            )
            if (title.isNotEmpty()) {
                Text(
                    title,
                    Modifier.padding(top = 20.dp),
                    color = MaterialTheme.colorScheme.onSurface,
                    fontSize = 22.sp,
                    fontWeight = FontWeight.Bold,
                    textAlign = TextAlign.Center,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Text(
                stringResource(R.string.loading_game),
                Modifier.padding(top = 8.dp),
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Text(
                stringResource(if (showLogs) R.string.logs_hide else R.string.logs_show),
                Modifier
                    .padding(top = 24.dp)
                    .clickable { showLogs = !showLogs }
                    .padding(12.dp),
                color = MaterialTheme.colorScheme.primary,
            )
            if (showLogs) {
                Box(
                    Modifier.fillMaxWidth().height(160.dp).verticalScroll(logScroll)
                ) {
                    Text(
                        logText,
                        Modifier.fillMaxWidth(),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        fontSize = 11.sp,
                        fontFamily = FontFamily.Monospace,
                    )
                }
            }
        }
    }
}
