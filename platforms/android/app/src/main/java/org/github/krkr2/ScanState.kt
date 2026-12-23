package org.github.krkr2

import org.json.JSONObject
import java.io.File

internal data class FileStamp(val hash: String, val time: Long, val size: Long) {
    fun matches(time: Long, size: Long) = time > 0 && this.time == time && this.size == size
}

/**
 * Per-game record of copied source files, persisted so a folder refresh can skip
 * files whose source modification time, size and content are unchanged.
 */
internal class ScanState(private val storage: File) {
    private val games = linkedMapOf<String, MutableMap<String, FileStamp>>()

    fun load() {
        games.clear()
        if (!storage.isFile) return
        val json = runCatching { JSONObject(storage.readText()) }.getOrNull() ?: return
        if (json.optInt("version") != 1) return
        val rows = json.optJSONObject("games") ?: return
        for (game in rows.keys()) {
            val row = rows.optJSONObject(game) ?: continue
            val files = linkedMapOf<String, FileStamp>()
            for (path in row.keys()) {
                val item = row.optJSONObject(path) ?: continue
                val hash = item.optString("hash")
                if (hash.isEmpty()) continue
                files[path] = FileStamp(hash, item.optLong("time"), item.optLong("size"))
            }
            if (files.isNotEmpty()) games[game] = files
        }
    }

    fun files(game: String): Map<String, FileStamp> = games[game].orEmpty()

    fun record(game: String, files: Map<String, FileStamp>) {
        games[game] = LinkedHashMap(files)
    }

    fun save() {
        val rows = JSONObject()
        for (game in games.keys.sorted()) {
            val files = JSONObject()
            val entries = games.getValue(game)
            for (path in entries.keys.sorted()) {
                val stamp = entries.getValue(path)
                files.put(path, JSONObject()
                    .put("hash", stamp.hash)
                    .put("time", stamp.time)
                    .put("size", stamp.size))
            }
            rows.put(game, files)
        }
        val json = JSONObject().put("version", 1).put("games", rows)
        storage.parentFile?.mkdirs()
        storage.replaceAtomically(json.toString(2).toByteArray(Charsets.UTF_8))
    }
}
