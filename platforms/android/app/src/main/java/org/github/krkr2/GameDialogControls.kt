package org.github.krkr2

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ArrowDropDown
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.PopupProperties
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.roundToInt

private fun value(number: Int) = JSONObject().put("value", number)

@Composable
internal fun GameDialogControl(
    dialog: GameDialog, host: GameDialogHost, active: Boolean, item: DialogWidget, layout: DialogLayout,
) {
    val scheme = MaterialTheme.colorScheme
    val shape = MaterialTheme.shapes.small
    val enabled = item.enabled
    val normal = Modifier.fillMaxSize()
    val key = dialog.key
    val id = item.id
    val focus = active && id == dialog.focus
    val border = if (focus) scheme.primary else scheme.outlineVariant
    Box(normal.alpha(if (enabled) 1f else .45f)) {
        when (item.type) {
            "group" -> Box(normal.border(1.dp, scheme.outlineVariant, shape)) {
                Text(item.text, Modifier.padding(horizontal = 8.dp), color = scheme.primary,
                    style = MaterialTheme.typography.labelSmall)
            }
            "button" -> {
                val primary = item.style and 15 == 1
                Surface(
                    modifier = normal.clip(shape).clickable(enabled) { host.send(key, "click", id) }
                        .then(if (focus) Modifier.border(2.dp, border, shape) else Modifier),
                    color = if (primary) scheme.primary else scheme.secondaryContainer,
                    shape = shape,
                ) {
                    DialogLabel(item, layout, center = true)
                }
            }
            "check", "radio" -> {
                val checked = item.data.optInt("check") != 0
                Row(normal.clickable(enabled) {
                    host.send(key, "check", id, value(if (!checked || item.type == "radio") 1 else 0))
                }, verticalAlignment = Alignment.CenterVertically) {
                    if (item.type == "check") Checkbox(checked, null, enabled = enabled)
                    else RadioButton(checked, null, enabled = enabled)
                    DialogLabel(item, layout)
                }
            }
            "edit" -> DialogEdit(dialog, item, host, focus, layout)
            "list", "listview" -> Box(normal.border(1.dp, border, shape).padding(2.dp)) {
                DialogList(dialog, item, host, layout)
            }
            "combo" -> DialogCombo(dialog, item, host, focus, active, layout)
            "tab" -> DialogTabs(dialog, item, host, layout)
            "progress", "slider", "scroll" -> DialogRange(dialog, item, host)
            else -> {
                val notify = item.style and 0x100 != 0
                Box(if (notify) normal.clickable(enabled) { host.send(key, "click", id) } else normal) {
                    DialogPreview(item)
                    if (item.type != "bitmap" || item.draw.isNotEmpty())
                        DialogLabel(item, layout, center = item.style and 31 == 1, multiline = true)
                }
            }
        }
    }
}

// TCS_BOTTOM and TCS_RIGHT are the same bit. The page itself is positioned
// separately by the script. Only the tab strip should consume pointer events.
internal class DialogTabStrip(item: DialogWidget) {
    val vertical = item.style and 0x80 != 0
    val opposite = item.style and 2 != 0
    val width = if (vertical) minOf(108, item.width) else item.width
    val row = if (item.data.optBoolean("ownerDraw"))
        item.data.optInt("itemHeight", 28).coerceAtLeast(1) else 28
    val height = if (vertical) item.height else minOf(row, item.height)
    val x = if (opposite && vertical) item.width - width else 0
    val y = if (opposite && !vertical) item.height - height else 0
}

@Composable
private fun DialogTabs(
    dialog: GameDialog, item: DialogWidget, host: GameDialogHost, layout: DialogLayout,
) {
    val strip = DialogTabStrip(item)
    val width = (strip.width * layout.scaleX).coerceAtMost(layout.maxDp)
    val height = (strip.height * layout.scaleY).coerceAtMost(layout.maxDp)
    val modifier = Modifier.absoluteOffset((strip.x * layout.scaleX).dp, (strip.y * layout.scaleY).dp)
        .size(width.dp, height.dp)
    val labels: @Composable () -> Unit = {
        for (i in 0 until item.list.length()) {
            val selected = item.data.optInt("sel", -1) == i
            val w = if (strip.vertical) width else (width / item.list.length()).coerceAtLeast(64f)
            val h = if (strip.vertical) (strip.row * layout.scaleY).coerceAtMost(layout.maxDp) else height
            Box(Modifier.size(w.dp, h.dp).clip(MaterialTheme.shapes.small)
                .clickable(item.enabled) { host.send(dialog.key, "select", item.id, value(i)) }) {
                DialogLabel(item, layout, i, item.list.getString(i), center = true, selected = selected)
            }
        }
    }
    if (strip.vertical) Column(modifier.verticalScroll(rememberScrollState())) { labels() }
    else Row(modifier.horizontalScroll(rememberScrollState())) { labels() }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun DialogEdit(
    dialog: GameDialog, item: DialogWidget, host: GameDialogHost, focus: Boolean, layout: DialogLayout,
) {
    val data = item.data
    val selection = data.optJSONArray("editSelection")
    val remote = TextFieldValue(item.text, TextRange(
        (selection?.optInt(0) ?: 0).coerceIn(0, item.text.length),
        (selection?.optInt(1) ?: 0).coerceIn(0, item.text.length),
    ))
    val multi = item.type == "edit" && item.style and 4 != 0
    val password = item.type == "edit" && item.style and 0x20 != 0
    val readOnly = item.type == "edit" && item.style and 0x800 != 0
    var field by remember { mutableStateOf(remote) }
    val requester = remember { FocusRequester() }
    val intoView = remember { BringIntoViewRequester() }
    val scheme = MaterialTheme.colorScheme
    // Keep an active IME composing range intact across acknowledgements.
    LaunchedEffect(data) {
        if (!host.pendingEdit(dialog.key, item.id) &&
            (field.text != remote.text || field.selection != remote.selection)) field = remote
    }
    LaunchedEffect(focus, layout.viewportHeight) {
        if (focus && item.enabled && !readOnly) {
            requester.requestFocus()
            intoView.bringIntoView()
        }
    }
    BasicTextField(
        value = field,
        onValueChange = { next ->
            val limit = data.optInt("limit")
            val textChanged = next.text != field.text
            if (textChanged && ((limit > 0 && next.text.length > limit) || '\u0000' in next.text))
                return@BasicTextField
            val start = next.selection.min
            val end = next.selection.max
            if (textChanged && !host.send(dialog.key, "edit", item.id,
                    JSONObject().put("text", next.text).put("caret", end))) return@BasicTextField
            if ((textChanged && start != end) || (!textChanged && field.selection != next.selection))
                host.send(dialog.key, "selectText", item.id, JSONObject().put("start", start).put("end", end))
            field = next
        },
        singleLine = !multi,
        enabled = item.enabled,
        readOnly = readOnly,
        keyboardOptions = if (password) KeyboardOptions(keyboardType = KeyboardType.Password)
            else KeyboardOptions.Default,
        visualTransformation = if (password) PasswordVisualTransformation() else VisualTransformation.None,
        textStyle = MaterialTheme.typography.bodyMedium.copy(color = scheme.onSurface),
        cursorBrush = SolidColor(scheme.primary),
        modifier = Modifier.fillMaxSize().focusRequester(requester).bringIntoViewRequester(intoView)
            .onFocusChanged {
                if (it.isFocused && !focus) host.send(dialog.key, "focus", item.id)
            }.border(if (focus) 2.dp else 1.dp, if (focus) scheme.primary else scheme.outline,
                MaterialTheme.shapes.small).padding(horizontal = 8.dp, vertical = 3.dp),
        decorationBox = { content ->
            Box(contentAlignment = if (multi) Alignment.TopStart else Alignment.CenterStart) { content() }
        },
    )
}

// A changed topIndex takes precedence over the caret. Replaying a snapshot
// with the same indices must not undo the user's manual scrolling.
internal class DialogListPosition {
    private var top = 0
    private var caret = -1

    fun update(item: DialogWidget, count: Int): Pair<Int, Boolean>? {
        val index = item.data.optInt("topIndex")
        val focus = item.data.optInt(when {
            item.type == "listview" -> "row"
            item.data.optBoolean("multiple") -> "caret"
            else -> "sel"
        }, -1)
        val move = when {
            index != top && index in 0 until count -> index to true
            focus != caret && focus in 0 until count -> focus to false
            else -> null
        }
        top = if (index in 0 until count) index else 0
        caret = if (focus in 0 until count) focus else -1
        return move
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun DialogList(
    dialog: GameDialog, item: DialogWidget, host: GameDialogHost, layout: DialogLayout,
) {
    val data = item.data
    val view = item.type == "listview"
    val rows = if (view) data.optJSONArray("rows") ?: JSONArray() else item.list
    val count = rows.length()
    val position = remember { DialogListPosition() }
    val state = rememberLazyListState()
    LaunchedEffect(data) {
        val (index, alignTop) = position.update(item, count) ?: return@LaunchedEffect
        val info = state.layoutInfo
        val target = info.visibleItemsInfo.firstOrNull { it.index == index }
        if (alignTop || target == null || target.offset < info.viewportStartOffset ||
            target.size >= info.viewportEndOffset - info.viewportStartOffset) {
            state.scrollToItem(index)
        } else if (target.offset + target.size > info.viewportEndOffset) {
            state.scrollBy((target.offset + target.size - info.viewportEndOffset).toFloat())
        }
    }
    Column(Modifier.fillMaxSize()) {
        val columns = data.optJSONArray("columns")
        if (view && columns != null && columns.length() > 0 && item.style and 0x4000 == 0) {
            Box(Modifier.fillMaxWidth().height(22.dp).background(MaterialTheme.colorScheme.surfaceVariant)) {
                DialogCells(columns, item, layout)
            }
        }
        LazyColumn(Modifier.fillMaxSize(), state = state) {
            items(count) { i ->
                val selected = if (data.optBoolean("multiple")) i in item.selected
                    else i == data.optInt(if (view) "row" else "sel", -1)
                val height = rowHeight(item, i, layout)
                Box(Modifier.fillMaxWidth().height(height.dp).combinedClickable(
                    enabled = item.enabled,
                    onClick = { host.send(dialog.key, "select", item.id, item.selection(i, false)) },
                    onLongClick = if (!data.optBoolean("extended")) null else {
                        { host.send(dialog.key, "select", item.id, item.selection(i, true)) }
                    },
                )) {
                    if (view && item.draw.isEmpty()) {
                        val bg = if (selected) MaterialTheme.colorScheme.primaryContainer
                            else MaterialTheme.colorScheme.surface
                        Box(Modifier.fillMaxSize().background(bg)) {
                            DialogCells(rows.getJSONArray(i), item, layout)
                        }
                    } else {
                        DialogLabel(item, layout, i, if (view) "" else item.list.getString(i), selected = selected)
                    }
                }
            }
        }
    }
}

@Composable
private fun DialogCells(row: JSONArray, item: DialogWidget, layout: DialogLayout) {
    val widths = item.data.optJSONArray("widths")
    Row(Modifier.fillMaxSize(), verticalAlignment = Alignment.CenterVertically) {
        for (c in 0 until row.length()) {
            val width = widths?.optInt(c) ?: 0
            Text(row.optString(c),
                (if (width > 0) Modifier.width((width * layout.scaleX).coerceAtMost(layout.maxDp).dp)
                    else Modifier.weight(1f)).padding(horizontal = 5.dp),
                style = MaterialTheme.typography.bodyMedium, maxLines = 1)
        }
    }
}

internal fun rowHeight(item: DialogWidget, index: Int, layout: DialogLayout): Float {
    val height = item.draw.getOrNull(index)?.optInt("height") ?: item.data.optInt("itemHeight")
    return if (height > 0 && item.draw.isNotEmpty())
        (height * layout.scaleY).coerceIn(1f, layout.maxDp) else 36f * layout.scaleY
}

@Composable
private fun DialogCombo(
    dialog: GameDialog, item: DialogWidget, host: GameDialogHost, focus: Boolean, active: Boolean,
    layout: DialogLayout,
) {
    val selected = item.data.optInt("sel", -1)
    val expanded = item.data.optBoolean("dropped")
    val edit = item.data.optBoolean("editable")
    fun toggle() { host.send(dialog.key, "popup", item.id, value(if (expanded) 0 else 1)) }
    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().height(if (item.simple) 36.dp else (item.height * layout.scaleY).dp)
            .then(if (!edit) Modifier.clickable(item.enabled) { toggle() }
                .border(1.dp, MaterialTheme.colorScheme.outline, MaterialTheme.shapes.small)
                else Modifier), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.weight(1f)) {
                if (edit) DialogEdit(dialog, item, host, focus, layout)
                else DialogLabel(item, layout, selected, item.list.optString(selected, item.text))
            }
            if (!item.simple) Icon(Icons.Default.ArrowDropDown, item.text,
                Modifier.size(36.dp).clickable(item.enabled) { toggle() })
        }
        if (item.simple) {
            DialogList(dialog, item, host, layout)
        } else if (active && expanded) {
            val position = remember { DialogListPosition() }
            val scroll = rememberScrollState()
            val density = LocalDensity.current
            DropdownMenu(expanded = true, scrollState = scroll, onDismissRequest = {
                host.send(dialog.key, "popup", item.id, value(0))
            }, properties = PopupProperties(focusable = !edit)) {
                LaunchedEffect(item.data) {
                    val (target, alignTop) = position.update(item, item.list.length())
                        ?: return@LaunchedEffect
                    fun pixels(i: Int) = with(density) { rowHeight(item, i, layout).dp.roundToPx() }
                    val y = (0 until target).sumOf { pixels(it).toLong() }.coerceAtMost(Int.MAX_VALUE.toLong())
                    val end = y + pixels(target)
                    if (alignTop || y < scroll.value || pixels(target) >= scroll.viewportSize)
                        scroll.scrollTo(y.toInt())
                    else if (end > scroll.value + scroll.viewportSize)
                        scroll.scrollTo((end - scroll.viewportSize).toInt())
                }
                for (i in 0 until item.list.length()) {
                    Box(Modifier.width((item.width * layout.scaleX).coerceIn(112f, 480f).dp)
                        .height(rowHeight(item, i, layout).dp).clickable(item.enabled) {
                            host.send(dialog.key, "select", item.id, value(i))
                        }) {
                        DialogLabel(item, layout, i, item.list.getString(i), selected = selected == i)
                    }
                }
            }
        }
    }
}

internal class DialogRangeMetrics(item: DialogWidget) {
    val progress = item.type == "progress"
    val scrollbar = item.type == "scroll"
    val vertical = item.style and when (item.type) {
        "progress" -> 4
        "slider" -> 2
        else -> 1
    } != 0
    // Only vertical progress indicators grow from the bottom. Trackbars
    // and scrollbars place their minimum at the top, like Win32.
    val bottomUp = progress && vertical
    val min = item.data.optInt("min")
    val count = (item.data.optInt("max").toLong() - min + 1).coerceAtLeast(1)
    val page = if (scrollbar) item.data.optLong("page").coerceIn(1L, count) else 1L
    val travel = count - page
    val position = ((item.data.optInt("pos").toLong() - min) / travel.coerceAtLeast(1).toFloat())
        .coerceIn(0f, 1f)

    fun thumb(length: Float, minimum: Float): Float {
        val extent = if (scrollbar) length * page / count else 0f
        return maxOf(minimum, extent).coerceAtMost(length)
    }

    fun valueAt(coordinate: Float, length: Float, thumb: Float): Int {
        val fraction = if (length <= thumb) 0.0 else
            ((coordinate - thumb / 2) / (length - thumb)).toDouble().coerceIn(0.0, 1.0)
        return (min + travel * fraction).roundToInt()
    }
}

@Composable
private fun DialogRange(dialog: GameDialog, item: DialogWidget, host: GameDialogHost) {
    val metrics = DialogRangeMetrics(item)
    val vertical = metrics.vertical
    val scheme = MaterialTheme.colorScheme
    val fill = when (item.data.optInt("progressState")) {
        2 -> Color(0xffcf3733)
        3 -> Color(0xffd99b18)
        else -> scheme.primary
    }
    val input = if (metrics.progress || !item.enabled || metrics.travel == 0L) Modifier else
        Modifier.pointerInput(metrics.min, metrics.count, metrics.page, vertical) {
            awaitEachGesture {
                var point = awaitFirstDown()
                val pointer = point.id
                val length = (if (vertical) size.height else size.width).toFloat()
                val cross = minOf(size.width, size.height).toFloat()
                val thumb = metrics.thumb(length, minOf(cross, 20.dp.toPx()))
                var last: Int? = null
                while (point.pressed) {
                    point.consume()
                    val coordinate = if (vertical) point.position.y else point.position.x
                    val next = metrics.valueAt(coordinate, length, thumb)
                    if (next != last) host.send(dialog.key, "scroll", item.id, value(next))
                    last = next
                    point = awaitPointerEvent().changes.firstOrNull { it.id == pointer } ?: break
                }
            }
        }
    Canvas(Modifier.fillMaxSize().then(input)) {
        val length = if (vertical) size.height else size.width
        val thickness = minOf(size.minDimension, if (metrics.progress) 12.dp.toPx() else 6.dp.toPx())
        fun point(at: Float) = if (vertical) Offset(center.x, at) else Offset(at, center.y)
        val start = if (metrics.bottomUp) length - thickness / 2 else thickness / 2
        val end = length - start
        drawLine(scheme.surfaceVariant, point(start), point(end), thickness, StrokeCap.Round)
        if (metrics.scrollbar) {
            val thumb = metrics.thumb(length, minOf(size.minDimension, 20.dp.toPx()))
            val edge = (length - thumb) * metrics.position
            val width = minOf(size.minDimension, 12.dp.toPx())
            drawLine(fill, point(edge + width / 2), point(edge + thumb - width / 2), width, StrokeCap.Round)
        } else {
            val radius = minOf(size.minDimension / 2, 10.dp.toPx())
            val tip = if (metrics.progress) start + (end - start) * metrics.position
                else radius + (length - 2 * radius) * metrics.position
            if (metrics.position > 0f) drawLine(fill, point(start), point(tip), thickness, StrokeCap.Round)
            if (!metrics.progress) drawCircle(fill, radius, point(tip))
        }
    }
}
