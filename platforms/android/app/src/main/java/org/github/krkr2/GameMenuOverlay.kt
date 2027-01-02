package org.github.krkr2

import android.content.Context
import android.util.Log
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.widget.FrameLayout
import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Menu
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.github.krkr2.ui.theme.KrkrTheme
import java.io.File
import kotlin.math.abs
import kotlin.math.roundToInt

// Only the 48 dp child handles touches while collapsed. The parent neither
// resizes SDL's surface nor installs gesture recognizers over the play area.
internal class GameMenuOverlay(private val activity: GameActivity) : FrameLayout(activity) {
    private enum class Page { Home, Game, Settings, Logs, Keyboard }
    private val prefs = activity.getSharedPreferences("game_menu", Context.MODE_PRIVATE)
    private val ball = activity.composeOverlay()
    private val panel = activity.composeOverlay()
    private val slop = ViewConfiguration.get(context).scaledTouchSlop
    private var right = prefs.getBoolean("right", true)
    private var fraction = prefs.getFloat("height", 0.35f)
    private var dragging = false
    private var startX = 0f
    private var startY = 0f
    private var dx = 0f
    private var dy = 0f
    private var page by mutableStateOf<Page?>(null)
    private var menu by mutableStateOf<GameMenu?>(null)
    private var path by mutableStateOf<List<Long>>(emptyList())
    private val transaction = GameSettingsTransaction()
    private var revision by mutableIntStateOf(0)
    val expanded get() = page != null

    init {
        val size = (48 * resources.displayMetrics.density).roundToInt()
        ball.contentDescription = context.getString(R.string.game_panel)
        ball.setContent {
            KrkrTheme(AppAppearance.isDarkTheme(context)) {
                Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.primary.copy(alpha = .75f), CircleShape),
                    contentAlignment = Alignment.Center) {
                    Icon(Icons.Default.Menu, null, tint = MaterialTheme.colorScheme.onPrimary)
                }
            }
        }
        ball.setOnClickListener { open() }
        ball.setOnTouchListener { _, event -> moveBall(event) }
        addView(ball, LayoutParams(size, size))
        panel.visibility = GONE
        panel.setContent {
            KrkrTheme(AppAppearance.isDarkTheme(context)) {
                page?.let { SidePanel(it) }
            }
        }
        addView(panel, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))
        ViewCompat.setOnApplyWindowInsetsListener(this) { _, insets ->
            post { snap() }
            insets
        }
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)
        if (!dragging) snap()
    }

    private fun bounds(): android.graphics.Rect {
        val safe = ViewCompat.getRootWindowInsets(this)?.getInsets(
            WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout() or
                WindowInsetsCompat.Type.ime() or WindowInsetsCompat.Type.systemGestures()
        )?.let(::localInsets)
        val gap = (6 * resources.displayMetrics.density).roundToInt()
        val left = gap + (safe?.left ?: 0)
        val top = gap + (safe?.top ?: 0)
        return android.graphics.Rect(
            left, top,
            (width - ball.width - gap - (safe?.right ?: 0)).coerceAtLeast(left),
            (height - ball.height - gap - (safe?.bottom ?: 0)).coerceAtLeast(top),
        )
    }

    private fun snap() {
        if (dragging || expanded || ball.width == 0) return
        val area = bounds()
        ball.x = (if (right) area.right else area.left).toFloat()
        ball.y = area.top + fraction.coerceIn(0f, 1f) * area.height()
    }

    private fun moveBall(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                dragging = false
                startX = event.rawX
                startY = event.rawY
                dx = ball.x - startX
                dy = ball.y - startY
            }
            MotionEvent.ACTION_MOVE -> {
                if (abs(event.rawX - startX) > slop || abs(event.rawY - startY) > slop) dragging = true
                if (dragging) {
                    val area = bounds()
                    ball.x = (event.rawX + dx).coerceIn(area.left.toFloat(), area.right.toFloat())
                    ball.y = (event.rawY + dy).coerceIn(area.top.toFloat(), area.bottom.toFloat())
                }
            }
            MotionEvent.ACTION_UP -> if (!dragging) ball.performClick() else {
                dragging = false
                val area = bounds()
                right = ball.x >= area.centerX()
                fraction = (ball.y - area.top) / area.height().coerceAtLeast(1)
                prefs.edit().putBoolean("right", right).putFloat("height", fraction).apply()
                snap()
            }
            MotionEvent.ACTION_CANCEL -> {
                dragging = false
                snap()
            }
        }
        return true
    }

    fun restore() {
        if (!expanded) ball.visibility = VISIBLE
        snap()
    }

    private fun open() {
        if (expanded) return
        activity.hideKeyboard()
        activity.setPanelOpen(true)
        menu = null
        path = emptyList()
        page = Page.Home
        isClickable = true
        ball.visibility = INVISIBLE
        panel.visibility = VISIBLE
    }

    fun close() {
        if (!expanded) return
        page = null
        panel.visibility = GONE
        isClickable = false
        activity.setPanelOpen(false)
        restore()
    }

    fun back() {
        when {
            page == Page.Game && path.isNotEmpty() -> path = path.dropLast(1)
            page == Page.Home -> close()
            else -> page = Page.Home
        }
    }

    fun update(json: String) {
        if (!expanded) return
        val old = menu
        val current = GameMenu.parse(json, old)
        path = if (old?.session != current.session || old.window != current.window) emptyList()
        else current.resolve(path).map { it.id }
        menu = current
    }

    fun settingsApplied(success: Boolean) {
        try {
            transaction.complete(success)
        } catch (problem: Exception) {
            Log.e("KrKr2", "Cannot restore game settings", problem)
            toast(R.string.settings_invalid)
        }
        if (!success) {
            revision++
            toast(R.string.game_setting_error)
        }
    }

    private fun save(config: LauncherSettings, changes: List<Setting>, write: () -> Unit): Boolean {
        val saved = try {
            transaction.submit(config, changes, write, activity::applyGameSettings)
        } catch (problem: Exception) {
            Log.e("KrKr2", "Cannot save game settings", problem)
            false
        }
        if (!saved) toast(R.string.game_setting_error)
        return saved
    }

    private fun toast(message: Int) = Toast.makeText(context, message, Toast.LENGTH_SHORT).show()

    @Composable
    private fun SidePanel(current: Page) {
        val frame = menu
        val parent = frame?.resolve(path)?.lastOrNull()
        val title = when (current) {
            Page.Home -> stringResource(R.string.game_panel)
            Page.Game -> parent?.caption ?: stringResource(R.string.game_actions_title)
            Page.Settings -> stringResource(R.string.engine_settings)
            Page.Logs -> stringResource(R.string.view_logs)
            Page.Keyboard -> stringResource(R.string.game_keyboard)
        }
        Box(Modifier.fillMaxSize()) {
            Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.scrim.copy(alpha = .32f))
                .clickable(onClick = ::close))
            Surface(
                Modifier.align(if (right) Alignment.CenterEnd else Alignment.CenterStart)
                    .widthIn(max = 380.dp).fillMaxWidth().fillMaxHeight(),
                shape = if (right) RoundedCornerShape(topStart = 24.dp, bottomStart = 24.dp)
                    else RoundedCornerShape(topEnd = 24.dp, bottomEnd = 24.dp),
            ) {
                Column(Modifier.safeContentPadding().padding(12.dp, 4.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        if (current != Page.Home) IconButton(::back) {
                            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.back))
                        }
                        Text(title, Modifier.weight(1f).padding(horizontal = 12.dp),
                            style = MaterialTheme.typography.titleLarge, maxLines = 1)
                        IconButton(::close) { Icon(Icons.Default.Close, stringResource(R.string.close)) }
                    }
                    HorizontalDivider()
                    key(current, path) {
                        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState())) {
                            when (current) {
                                Page.Home -> Home()
                                Page.Game -> GameItems(frame, parent?.children ?: frame?.items.orEmpty())
                                Page.Settings -> if (frame != null) Options(frame.live)
                                Page.Logs -> SessionLog()
                                Page.Keyboard -> Keyboard()
                            }
                        }
                    }
                }
            }
        }
    }

    @Composable
    private fun Home() {
        Destination(R.string.game_actions_title, Icons.Default.Menu) { page = Page.Game }
        Destination(R.string.engine_settings, Icons.Default.Settings) { page = Page.Settings }
        HorizontalDivider()
        Text(stringResource(R.string.game_tools), Modifier.padding(14.dp, 8.dp),
            color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
        Destination(R.string.game_keyboard) { page = Page.Keyboard }
        Destination(R.string.view_logs) { page = Page.Logs }
        Destination(R.string.game_hide_ball) {
            close()
            ball.visibility = INVISIBLE
            toast(R.string.game_restore_ball)
        }
        HorizontalDivider()
        OutlinedButton({ close(); activity.requestGameClose() },
            Modifier.fillMaxWidth().padding(8.dp)) {
            Text(stringResource(R.string.game_exit))
        }
    }

    @Composable
    private fun Destination(label: Int, icon: ImageVector? = null, action: () -> Unit) {
        ListItem(
            headlineContent = { Text(stringResource(label)) },
            modifier = Modifier.clickable(onClick = action),
            leadingContent = icon?.let { { Icon(it, null, tint = MaterialTheme.colorScheme.primary) } },
            trailingContent = { Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null) },
        )
    }

    @Composable
    private fun GameItems(frame: GameMenu?, items: List<GameMenuItem>) {
        if (frame == null) return
        if (items.isEmpty()) Text(stringResource(R.string.game_empty_menu), Modifier.padding(16.dp))
        for (item in items) key(item.id) {
            if (item.separator) HorizontalDivider() else {
                val color = MaterialTheme.colorScheme.onSurface.copy(alpha = if (item.enabled) 1f else .38f)
                Row(
                    Modifier.fillMaxWidth().clickable(enabled = item.enabled) {
                        if (page == Page.Game && menu === frame) {
                            if (item.children.isNotEmpty()) path = path + item.id
                            else {
                                activity.selectGameItem(frame.session, frame.window, frame.version, item.id)
                                close()
                            }
                        }
                    }.heightIn(min = 48.dp).padding(horizontal = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Box(Modifier.width(32.dp)) {
                        if (item.radio) RadioButton(item.checked, null, enabled = item.enabled)
                        else if (item.checked) Icon(Icons.Default.Check, null, tint = color)
                    }
                    Text(item.caption, Modifier.weight(1f), color)
                    Text(item.shortcut, Modifier.padding(start = 8.dp), color, style = MaterialTheme.typography.labelMedium)
                    if (item.children.isNotEmpty()) Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null, tint = color)
                }
            }
        }
    }

    @Composable
    private fun Options(live: Set<String>) {
        val config = remember(revision) {
            val game = activity.intent.getStringExtra(GameActivity.EXTRA_GAME_PATH)
            game?.let {
                runCatching {
                    LauncherSettings(File(context.filesDir, "settings.json"), emptyMap<String, Any>()).forGame(it)
                }.getOrNull()
            }
        }
        if (config == null) {
            Text(stringResource(R.string.settings_invalid), Modifier.padding(16.dp))
            return
        }
        val options = remember { engineOptions(EngineSettings.schema()) }
        Text(stringResource(if (config.independent) R.string.independent else R.string.follow_global),
            Modifier.padding(12.dp), style = MaterialTheme.typography.bodySmall)
        if (config.independent) TextButton({
            save(config, options.filter { it.key in live }) { config.reset() }
        }) { Text(stringResource(R.string.reset_game)) }
        key(config, config.independent) {
            for ((group, entries) in options.groupBy { it.group }) {
                Text(stringResource(group), Modifier.padding(12.dp, 8.dp),
                    color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.labelLarge)
                Surface(shape = RoundedCornerShape(18.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
                    Column {
                        for (option in entries) {
                            val hot = option.key in live
                            val note = stringResource(if (hot) R.string.game_live else R.string.game_restart)
                            SettingRow(config, option, note) {
                                save(config, if (hot) listOf(option) else emptyList()) {
                                    config.save("setting_" + option.key, it)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    @Composable
    private fun SessionLog() {
        val directory = activity.launchLogDirectory()
        var tail by remember { mutableStateOf("") }
        LaunchedEffect(directory) {
            if (directory.isEmpty()) return@LaunchedEffect
            while (true) {
                tail = withContext(Dispatchers.IO) { readLogTail(File(directory, "krkr.console.log"), 16 * 1024) }
                delay(750)
            }
        }
        Text(tail.ifEmpty { stringResource(R.string.no_logs) }, Modifier.padding(12.dp),
            style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
    }

    @Composable
    private fun Keyboard() {
        val rows = listOf(
            listOf("Escape", "Return", "Space", "Tab"),
            listOf("Left", "Up", "Down", "Right"),
            listOf("PageUp", "PageDown", "Home", "End"),
            listOf("Left Ctrl", "Left Shift", "Backspace", "Delete"),
        ) + (1..12).map { "F" + it }.chunked(4) +
            "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ".map { it.toString() }.chunked(6)
        for (row in rows) Row {
            for (key in row) TextButton(
                { close(); activity.requestGameKey(key) },
                Modifier.weight(1f),
                contentPadding = PaddingValues(2.dp),
            ) { Text(when (key) {
                "Escape" -> "Esc"
                "Return" -> "↵"
                "Space" -> "␣"
                "Left" -> "←"
                "Up" -> "↑"
                "Down" -> "↓"
                "Right" -> "→"
                "Left Ctrl" -> "Ctrl"
                "Left Shift" -> "Shift"
                "Backspace" -> "⌫"
                "PageUp" -> "PgUp"
                "PageDown" -> "PgDn"
                else -> key
            }) }
        }
    }
}
