package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject
import java.util.Base64

internal data class DialogKey(val session: Long, val dialog: Long, val generation: Long)

// Resource numbers and the control IDs used by setItemBitmap occupy different namespaces.
internal data class DialogImageKey(val resource: Long = 0, val control: Int = 0)
internal class DialogPixels(val width: Int, val height: Int, val colors: IntArray)

internal fun JSONArray.objects() = List(length()) { getJSONObject(it) }
internal fun JSONArray.numbers() = List(length()) { getInt(it) }

internal class DialogWidget(val data: JSONObject) {
    val id = data.getInt("id")
    val type = data.getString("type")
    val style = data.optInt("style")
    val enabled = data.optBoolean("enabled", true)
    val visible = data.optBoolean("visible", true)
    val text = data.optString("text")
    val x = data.optInt("x")
    val y = data.optInt("y")
    val width = data.optInt("w").coerceAtLeast(1)
    val simple = type == "combo" && style and 3 == 1
    // A dropdown template reserves space for the *expanded* list.
    val height = data.optInt("h").coerceAtLeast(1).let {
        if (type == "combo" && !simple) it.coerceIn(28, 38) else it
    }
    val draw = data.optJSONArray("draw")?.objects().orEmpty()
    val list = data.optJSONArray("list") ?: JSONArray()
    val selected = data.optJSONArray("selected")?.numbers().orEmpty()

    fun selection(index: Int, range: Boolean): JSONObject {
        val fields = JSONObject().put("value", index)
        if (!data.optBoolean("multiple")) return fields
        val anchor = data.optInt("anchor", -1)
        val extend = range && data.optBoolean("extended") && anchor in 0 until list.length()
        val rows = if (extend) {
            (minOf(anchor, index)..maxOf(anchor, index)).toList()
        } else {
            if (index in selected) selected - index else (selected + index).sorted()
        }
        return fields.put("selected", JSONArray(rows)).put("anchor", if (extend) anchor else index)
    }
}

internal data class GameDialog(
    val key: DialogKey,
    val data: JSONObject,
    val widgets: List<DialogWidget>,
    val images: Map<DialogImageKey, DialogPixels> = emptyMap(),
) {
    val modal = !data.optBoolean("modeless")
    val visible = data.optBoolean("visible", true)
    val focus = data.optInt("focus")
    val imageKeys = buildSet {
        for (widget in widgets) {
            add(DialogImageKey(control = widget.id))
            for (row in widget.draw) {
                val commands = row.optJSONArray("commands") ?: continue
                for (i in 0 until commands.length()) {
                    val resource = commands.getJSONObject(i).optLong("resource")
                    if (resource > 0) add(DialogImageKey(resource))
                }
            }
        }
    }
}

// Input is an ordered stream of v1 JSON events. JNI already supplies a frame
// boundary and process identity, so the first create starts the session.
internal class GameDialogProtocol {
    private var session = 0L
    private var sequence = 0L
    private var request = 0L
    private val dialogs = linkedMapOf<DialogKey, GameDialog>()
    private val generations = mutableMapOf<Long, Long>()
    private val chunks = mutableMapOf<Pair<DialogKey, DialogImageKey>, ImageChunk>()
    private val pendingEdits = mutableMapOf<Pair<DialogKey, Int>, Long>()

    val visible get() = dialogs.values.filter { it.visible }.sortedBy { it.modal }
    val hasDialogs get() = dialogs.isNotEmpty()

    fun clear() {
        dialogs.clear()
        generations.clear()
        chunks.clear()
        pendingEdits.clear()
        sequence = 0
        request = 0
        session = 0
    }

    private fun release(key: DialogKey) {
        dialogs.remove(key)
        chunks.keys.removeAll { it.first == key }
        pendingEdits.keys.removeAll { it.first == key }
    }

    fun raise(key: DialogKey) {
        val current = dialogs.remove(key) ?: return
        dialogs[key] = current
    }

    fun accept(event: JSONObject) {
        require(event.getInt("v") == 1)
        val kind = event.getString("event")
        val incoming = event.getLong("session")
        val seq = event.getLong("seq")
        if (session != incoming) {
            if (kind != "create") return
            clear()
            session = incoming
        }
        if (seq <= sequence) return
        require(seq == sequence + 1)
        sequence = seq
        when (kind) {
            "ack", "error" -> {
                val acknowledged = event.getLong("request")
                pendingEdits.values.remove(acknowledged)
                return
            }
            "exiting" -> return clear()
        }
        val key = DialogKey(session, event.getLong("dialog"), event.getLong("generation"))
        if (kind == "create") {
            if (key.generation <= (generations[key.dialog] ?: 0L)) return
            generations[key.dialog] = key.generation
            dialogs.keys.firstOrNull { it.dialog == key.dialog }?.let(::release)
        } else if (key !in dialogs) return
        when (kind) {
            "create", "update" -> {
                val widgets = event.getJSONArray("items").objects().map(::DialogWidget)
                val previous = dialogs[key]
                val next = GameDialog(key, event, widgets)
                chunks.keys.removeAll { it.first == key && it.second !in next.imageKeys }
                dialogs[key] = if (previous == null || previous.images.isEmpty()) next
                    else next.copy(images = previous.images.filterKeys { it in next.imageKeys })
                if (event.optBoolean("activate")) raise(key)
            }
            "close" -> release(key)
            "image" -> receiveImage(dialogs.getValue(key), event)
            else -> error("Unknown dialog frame")
        }
    }

    private class ImageChunk(val width: Int, val height: Int) {
        val pixels = IntArray(width * height)
        var offset = 0
    }

    private fun receiveImage(dialog: GameDialog, event: JSONObject) {
        val key = if (event.has("resource")) DialogImageKey(resource = event.getLong("resource"))
            else DialogImageKey(control = event.getInt("id"))
        if (key !in dialog.imageKeys) return
        val w = event.getInt("width")
        val h = event.getInt("height")
        require(w > 0 && h > 0 && w.toLong() * h <= 4 * 1024 * 1024)
        val slot = dialog.key to key
        val offset = event.getInt("offset")
        if (offset == 0) chunks[slot] = ImageChunk(w, h)
        val image = chunks.getValue(slot)
        require(w == image.width && h == image.height && offset == image.offset)
        val bytes = Base64.getDecoder().decode(event.getString("data"))
        require(bytes.isNotEmpty() && bytes.size % 4 == 0 && bytes.size <= w * h * 4 - offset)
        for (i in bytes.indices step 4) {
            image.pixels[(offset + i) / 4] = (bytes[i + 3].toInt() shl 24) or
                ((bytes[i].toInt() and 255) shl 16) or ((bytes[i + 1].toInt() and 255) shl 8) or
                (bytes[i + 2].toInt() and 255)
        }
        image.offset += bytes.size
        if (image.offset == w * h * 4) {
            chunks.remove(slot)
            val pixels = DialogPixels(w, h, image.pixels)
            dialogs[dialog.key] = dialog.copy(images = dialog.images + (key to pixels))
        }
    }

    fun pendingEdit(key: DialogKey, id: Int) = (key to id) in pendingEdits

    fun command(
        key: DialogKey, name: String, id: Int?, fields: JSONObject,
        enqueue: (ByteArray) -> Boolean = { true },
    ): ByteArray? {
        val dialog = dialogs[key] ?: return null
        val modal = dialogs.values.lastOrNull { it.modal && it.visible }
        if (!dialog.visible || (modal != null && modal.key != key)) return null
        if (id != null && dialog.widgets.none { it.id == id && it.visible && it.enabled }) return null
        val data = fields.put("v", 1).put("session", session).put("request", request + 1)
            .put("dialog", key.dialog).put("generation", key.generation).put("command", name)
        if (id != null) data.put("id", id)
        val bytes = data.toString().toByteArray()
        if (bytes.size > 64 * 1024 || !enqueue(bytes)) return null
        ++request
        if (id != null && (name == "edit" || name == "selectText")) pendingEdits[key to id] = request
        return bytes
    }
}
