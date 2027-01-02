package org.github.krkr2

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import org.json.JSONObject
import kotlin.math.roundToInt

private val DialogImages = compositionLocalOf<Map<DialogImageKey, ImageBitmap>> { emptyMap() }

@Composable
internal fun WithDialogImages(dialog: GameDialog, content: @Composable () -> Unit) {
    // All controls sharing one resource also share its Android bitmap.
    val images = mutableMapOf<DialogImageKey, ImageBitmap>()
    for ((id, pixels) in dialog.images) key(id) {
        images[id] = remember(pixels) {
            Bitmap.createBitmap(pixels.colors, pixels.width, pixels.height, Bitmap.Config.ARGB_8888)
                .asImageBitmap()
        }
    }
    CompositionLocalProvider(DialogImages provides images, content = content)
}

@Composable
internal fun DialogPreview(item: DialogWidget) {
    val bitmap = DialogImages.current[DialogImageKey(control = item.id)] ?: return
    Image(bitmap, item.text, Modifier.fillMaxSize(), contentScale = ContentScale.Fit,
        filterQuality = FilterQuality.None)
}

private fun JSONObject.color(name: String, fallback: Color): Color {
    val rgb = optInt(name, -1)
    return if (rgb == -1) fallback else Color(rgb or 0xff000000.toInt())
}

@Composable
internal fun DialogLabel(
    item: DialogWidget, layout: DialogLayout, index: Int = 0, text: String = item.text,
    center: Boolean = false, selected: Boolean = false, multiline: Boolean = false,
) {
    val scheme = MaterialTheme.colorScheme
    val draw = item.draw.getOrNull(index)
    val fg = if (selected) scheme.onPrimaryContainer else LocalContentColor.current
    val bg = if (selected) scheme.primaryContainer else Color.Transparent
    val alignment = when {
        center -> Alignment.Center
        item.type == "static" && item.style and 31 == 2 -> Alignment.CenterEnd
        multiline -> Alignment.TopStart
        else -> Alignment.CenterStart
    }
    Box(Modifier.fillMaxSize().clipToBounds().background(draw?.color("background", bg) ?: bg),
        contentAlignment = alignment) {
        val commands = draw?.optJSONArray("commands")
        if (commands != null) {
            val resources = DialogImages.current
            Canvas(Modifier.fillMaxSize()) {
                val sx = layout.scaleX * density
                val sy = layout.scaleY * density
                for (i in 0 until commands.length()) {
                    val op = commands.getJSONObject(i)
                    val x = op.optInt("x") * sx
                    val y = op.optInt("y") * sy
                    val width = op.optInt("width") * sx
                    val height = op.optInt("height") * sy
                    val stroke = op.optInt("stroke", 1) * minOf(sx, sy)
                    val border = op.color("color", Color.Transparent)
                    when (op.optString("op")) {
                        "image" -> {
                            val image = resources[DialogImageKey(op.getLong("resource"))] ?: continue
                            drawImage(image, dstOffset = IntOffset(x.roundToInt(), y.roundToInt()),
                                dstSize = IntSize(width.roundToInt().coerceAtLeast(1),
                                    height.roundToInt().coerceAtLeast(1)), filterQuality = FilterQuality.None)
                        }
                        "rect" -> {
                            val fill = op.color("fill", Color.Transparent)
                            drawRect(fill, Offset(x, y), Size(width, height))
                            if (2 * stroke >= minOf(width, height)) {
                                drawRect(border, Offset(x, y), Size(width, height))
                            } else {
                                drawRect(border, Offset(x + stroke / 2, y + stroke / 2),
                                    Size(width - stroke, height - stroke), style = Stroke(stroke))
                            }
                        }
                        "line" -> drawLine(border,
                            Offset((op.getInt("x1") + .5f) * sx, (op.getInt("y1") + .5f) * sy),
                            Offset((op.getInt("x2") + .5f) * sx, (op.getInt("y2") + .5f) * sy),
                            stroke, cap = StrokeCap.Square)
                    }
                }
            }
        }
        Text(draw?.optString("text", text) ?: text, Modifier.padding(horizontal = 4.dp),
            color = draw?.color("foreground", fg) ?: fg, style = MaterialTheme.typography.bodyMedium,
            maxLines = if (multiline) Int.MAX_VALUE else 1, overflow = TextOverflow.Ellipsis)
    }
}
