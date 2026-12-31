package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject

internal data class GameMenuItem(
    val id: Long,
    val caption: String,
    val shortcut: String,
    val enabled: Boolean,
    val checked: Boolean,
    val radio: Boolean,
    val separator: Boolean,
    val children: List<GameMenuItem>,
) {
    val selectable get() = enabled && !separator

    companion object {
        fun parse(array: JSONArray): List<GameMenuItem> = List(array.length()) { i ->
            val item = array.getJSONObject(i)
            GameMenuItem(
                item.getLong("id"), item.getString("caption"), item.optString("shortcut"),
                item.optBoolean("enabled", true), item.optBoolean("checked"),
                item.optBoolean("radio"), item.optBoolean("separator"),
                item.optJSONArray("children")?.let { parse(it) }.orEmpty(),
            )
        }
    }
}

internal data class GameMenu(
    val session: Long,
    val window: Long,
    val version: Long,
    val items: List<GameMenuItem>,
    val live: Set<String>,
) {
    // Preserve an open submenu through insertions/reordering. If an ancestor
    // disappears or becomes disabled, return to its live parent.
    fun resolve(path: List<Long>): List<GameMenuItem> {
        var level = items
        val result = mutableListOf<GameMenuItem>()
        for (id in path) {
            val parent = level.find { it.id == id && it.selectable && it.children.isNotEmpty() } ?: break
            result += parent
            level = parent.children
        }
        return result
    }

    companion object {
        fun parse(json: String, previous: GameMenu?): GameMenu {
            val data = JSONObject(json)
            val keys = data.optJSONArray("live")
            return GameMenu(
                data.getLong("session"), data.getLong("window"), data.getLong("version"),
                GameMenuItem.parse(data.getJSONArray("items")),
                if (keys == null) previous?.live.orEmpty()
                else List(keys.length()) { keys.getString(it) }.toSet(),
            )
        }
    }
}

// Commit preferences before crossing JNI, so a failed atomic write cannot
// leave the running game with an unpersisted setting. The engine acknowledges
// a whole batch (including restore-global) or rolls the whole batch back.
internal class GameSettingsTransaction {
    private var rollback: (() -> Unit)? = null
    val pending get() = rollback != null

    fun submit(
        config: LauncherSettings,
        changes: List<Setting>,
        write: () -> Unit,
        enqueue: (Array<String>) -> Boolean,
    ): Boolean {
        if (pending) return false
        val restore = config.checkpoint()
        write()
        if (changes.isEmpty()) return true
        rollback = restore
        val values = changes.flatMap { listOf(it.key, config.read("setting_" + it.key, it.default)) }
        if (enqueue(values.toTypedArray())) return true
        complete(false)
        return false
    }

    fun complete(success: Boolean) {
        val restore = rollback
        rollback = null
        if (!success) restore?.invoke()
    }
}
