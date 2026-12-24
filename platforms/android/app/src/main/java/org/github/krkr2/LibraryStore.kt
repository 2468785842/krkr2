package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** One row per game on shared storage, grouped by the deepest scan path that contains it. */
internal data class LibraryIndex(
    val folders: List<String>,
    val games: List<Game>,
)

internal fun normalizeFolderPath(path: String): String {
    val absolute = File(path).absolutePath
    return if (absolute.length > 1) absolute.trimEnd('/') else absolute
}

internal fun isInside(file: File, root: File): Boolean {
    val path = normalizeFolderPath(file.path)
    val base = normalizeFolderPath(root.path)
    return path == base || path.startsWith(if (base == "/") base else "$base${File.separator}")
}

internal class LibraryStore(private val files: File, private val cache: File) {
    private val index = File(files, "library.json")

    private fun resolve(base: File, relative: String): File {
        require(relative.split('/').none { it.isEmpty() || it == "." || it == ".." })
        return File(base, relative)
    }

    private fun imagePath(file: File?): String? {
        if (file == null) return null
        return runCatching { file.relativeTo(cache).invariantSeparatorsPath }
            .getOrElse { file.absolutePath }
    }

    fun load(): LibraryIndex {
        if (!index.exists()) {
            return LibraryIndex(emptyList(), emptyList())
        }
        val json = JSONObject(index.readText())
        val version = json.getInt("version")
        require(version == 2) { "Unsupported library.json version" }
        val folders = ArrayList<String>()
        val folderRows = json.getJSONArray("folders")
        for (i in 0 until folderRows.length()) {
            folders.add(normalizeFolderPath(folderRows.getString(i)))
        }
        val games = ArrayList<Game>()
        val rows = json.getJSONArray("games")
        for (i in 0 until rows.length()) {
            val row = rows.getJSONObject(i)
            fun image(key: String) = if (row.isNull(key)) null else resolve(cache, row.getString(key))
            games.add(
                Game(
                    File(row.getString("path")), row.getString("title"),
                    image("cover"), image("background"), row.optString("entry")
                )
            )
        }
        return LibraryIndex(folders.distinct(), games)
    }

    private fun save(folders: List<String>, games: List<Game>) {
        val folderRows = JSONArray()
        for (folder in folders) {
            folderRows.put(folder)
        }
        val rows = JSONArray()
        for (game in games) {
            val row = JSONObject()
                .put("path", normalizeFolderPath(game.file.path))
                .put("title", game.title)
                .put("entry", game.entry)
            imagePath(game.cover)?.let { row.put("cover", it) } ?: row.put("cover", JSONObject.NULL)
            imagePath(game.background)?.let { row.put("background", it) }
                ?: row.put("background", JSONObject.NULL)
            rows.put(row)
        }
        val json = JSONObject()
            .put("version", 2)
            .put("folders", folderRows)
            .put("games", rows)
        index.replaceAtomically(json.toString(2).toByteArray())
    }

    fun refresh(previous: LibraryIndex, folder: String, scanned: List<Game>): LibraryIndex {
        val key = normalizeFolderPath(folder)
        val root = File(key)
        val folders = (previous.folders + key).distinct()
        val kept = previous.games.filterNot { isInside(it.file, root) }
        val games = (kept + scanned)
            .distinctBy { normalizeFolderPath(it.file.path) }
            .sortedBy { it.file.path.lowercase() }
        save(folders, games)
        return LibraryIndex(folders, games)
    }

    fun remove(previous: LibraryIndex, folder: String): LibraryIndex {
        val key = normalizeFolderPath(folder)
        val folders = previous.folders.filterNot { it == key }
        val roots = folders.map(::File)
        val games = previous.games.filter { game -> roots.any { isInside(game.file, it) } }
        save(folders, games)
        return LibraryIndex(folders, games)
    }
}
