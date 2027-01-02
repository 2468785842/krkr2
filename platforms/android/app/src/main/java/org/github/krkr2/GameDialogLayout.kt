package org.github.krkr2

import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.core.graphics.Insets
import kotlin.math.roundToInt

// The engine already converted dialog units to logical pixels. Apply density
// exactly once at the Compose boundary. Avoid shrinking buttons to fit a short
// landscape viewport or a visible IME. A large template scrolls in both axes.
internal data class DialogLayout(
    val scaleX: Float, val scaleY: Float, val width: Float, val height: Float,
    val viewportWidth: Float, val viewportHeight: Float, val maxDp: Float,
) {
    companion object {
        fun fit(dialog: GameDialog, availableWidth: Float, availableHeight: Float,
                density: Float, fontScale: Float): DialogLayout {
            val items = dialog.widgets.filter { it.visible }
            val w = maxOf(1f, dialog.data.optInt("width").toFloat(),
                items.maxOfOrNull { it.x.toFloat() + it.width } ?: 0f)
            val h = maxOf(1f, dialog.data.optInt("height").toFloat(),
                items.maxOfOrNull { it.y.toFloat() + it.height } ?: 0f)
            val scaleX = (availableWidth / w).coerceIn(.8f, 1.1f) * fontScale.coerceIn(1f, 1.5f)
            val scaleY = maxOf(scaleX, fontScale.coerceIn(1f, 1.5f))
            // Both dimensions must fit Compose's packed Constraints in pixels.
            val maxDp = 30000f / density
            val width = (w * scaleX).coerceAtMost(maxDp)
            val height = (h * scaleY).coerceAtMost(maxDp)
            return DialogLayout(scaleX, scaleY, width, height,
                minOf(availableWidth, width), minOf(availableHeight, height), maxDp)
        }
    }
}

// On a short landscape phone the keyboard can leave just 50 dp. Reserve a
// full edit row before spending any of that space on a title and margins.
internal class DialogViewport(availableHeight: Float) {
    val compact = availableHeight < 48f + 48f + 24f
    val body = if (compact) availableHeight else availableHeight - 48f - 24f
}

@Composable
internal fun GameDialogWindows(windows: List<GameDialog>, host: GameDialogHost, safe: Insets) {
    val top = windows.lastOrNull() ?: return
    // Keep the modal scrim edge-to-edge. Only the panels avoid the keyboard
    // and system gesture areas, including on an immersive landscape surface.
    val panel = with(LocalDensity.current) {
        Modifier.fillMaxSize().absolutePadding(safe.left.toDp(), safe.top.toDp(),
            safe.right.toDp(), safe.bottom.toDp()).padding(horizontal = 8.dp)
    }
    Box(Modifier.fillMaxSize()) {
        for (window in windows) key(window.key) {
            if (window.modal) {
                Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.scrim.copy(alpha = .4f))
                    .pointerInput(Unit) { detectTapGestures { } })
            }
            WithDialogImages(window) {
                BoxWithConstraints(panel,
                    contentAlignment = Alignment.Center) {
                    if (maxWidth < 32.dp) return@BoxWithConstraints
                    val density = LocalDensity.current
                    val space = DialogViewport(maxHeight.value)
                    val width = (maxWidth - 16.dp).value
                    val height = space.body
                    val layout = remember(window.data, width, height, density) {
                        DialogLayout.fit(window, width, height, density.density, density.fontScale)
                    }
                    // Core's prompt and input use reserved IDs. Reflow these on
                    // phones rather than requiring horizontal pan to reach OK.
                    val prompt = window.widgets.firstOrNull { it.id == 0x7ffe }?.takeIf {
                        window.widgets.all { item ->
                            item.id == 0x7ffe || item.id == 0x7fff || item.type == "button"
                        }
                    }
                    val panelWidth = if (prompt != null) minOf(480f, width)
                        else minOf(width, maxOf(196f, layout.viewportWidth))
                    val panelHeight = if (prompt != null) height else layout.viewportHeight
                    val maxX = with(density) { ((width - panelWidth).dp / 2f).toPx().coerceAtLeast(0f) }
                    val maxY = with(density) { ((height - panelHeight).dp / 2f).toPx().coerceAtLeast(0f) }
                    var offset by remember { mutableStateOf(Offset.Zero) }
                    Surface(
                        modifier = Modifier.width((panelWidth + 16).dp).offset {
                            IntOffset(offset.x.coerceIn(-maxX, maxX).roundToInt(),
                                offset.y.coerceIn(-maxY, maxY).roundToInt())
                        }.pointerInput(window.key) {
                            awaitEachGesture {
                                awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                                host.raise(window.key)
                            }
                        },
                        shape = MaterialTheme.shapes.large,
                        color = MaterialTheme.colorScheme.surfaceContainerHigh,
                        shadowElevation = 8.dp,
                    ) {
                        Column {
                            if (!space.compact) Row(Modifier.fillMaxWidth().height(48.dp)
                                .pointerInput(maxX, maxY) {
                                    detectDragGestures { change, amount ->
                                        change.consume()
                                        offset = Offset((offset.x + amount.x).coerceIn(-maxX, maxX),
                                            (offset.y + amount.y).coerceIn(-maxY, maxY))
                                    }
                                }.padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                                Text(window.data.optString("title"), Modifier.weight(1f),
                                    style = MaterialTheme.typography.titleMedium,
                                    maxLines = 1, overflow = TextOverflow.Ellipsis)
                                IconButton({ host.send(window.key, "cancel") }) {
                                    Icon(Icons.Default.Close, stringResource(R.string.close))
                                }
                            }
                            val active = window.key == top.key
                            val viewport = Modifier.padding(start = 8.dp, end = 8.dp,
                                bottom = if (space.compact) 0.dp else 8.dp)
                                .heightIn(max = panelHeight.dp).verticalScroll(rememberScrollState())
                            if (prompt != null) {
                                PromptBody(window, host, active, prompt, layout, viewport)
                            } else {
                                Box(viewport.fillMaxWidth().horizontalScroll(rememberScrollState()),
                                    contentAlignment = Alignment.TopCenter) {
                                    TemplateBody(window, host, active, layout)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PromptBody(
    dialog: GameDialog, host: GameDialogHost, active: Boolean, prompt: DialogWidget,
    layout: DialogLayout, modifier: Modifier,
) {
    Column(modifier.padding(horizontal = 8.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(prompt.text, style = MaterialTheme.typography.bodyMedium)
        val items = dialog.widgets.filter { it.visible }
        items.firstOrNull { it.id == 0x7fff }?.let {
            Box(Modifier.fillMaxWidth().height(48.dp)) {
                GameDialogControl(dialog, host, active, it, layout)
            }
        }
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val buttons = items.filter { it.type == "button" }
            val columns = (maxWidth / 112.dp).toInt().coerceIn(1, 4)
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                for (line in buttons.chunked(columns)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        for (button in line) {
                            Box(Modifier.weight(1f).height(48.dp)) {
                                GameDialogControl(dialog, host, active, button, layout)
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun TemplateBody(
    dialog: GameDialog, host: GameDialogHost, active: Boolean, layout: DialogLayout,
) {
    Box(Modifier.size(layout.width.dp, layout.height.dp)) {
        val ordered = remember(dialog.widgets) {
            dialog.widgets.sortedBy { it.type != "group" && it.type != "tab" }
        }
        for ((index, item) in ordered.withIndex()) {
            if (!item.visible) continue
            key(item.id, item.type, if (item.id == -1) index else 0) {
                val x = (item.x * layout.scaleX).coerceIn(-layout.maxDp, layout.maxDp)
                val y = (item.y * layout.scaleY).coerceIn(-layout.maxDp, layout.maxDp)
                Box(Modifier.absoluteOffset(x.dp, y.dp).size(
                    (item.width * layout.scaleX).coerceAtMost(layout.maxDp).dp,
                    (item.height * layout.scaleY).coerceAtMost(layout.maxDp).dp,
                )) {
                    GameDialogControl(dialog, host, active, item, layout)
                }
            }
        }
    }
}
