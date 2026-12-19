package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** One row per local game, even if several folder grants include the same document. */
internal data class LibraryIndex(
    val folders: Map<String, Set<String>>,
    val games: List<Game>
)

internal class LibraryStore(private val files: File, private val cache: File) {
    private val index = File(files, "library.json")
    private val root = File(files, "games")

    private fun resolve(base: File, relative: String): File {
        require(relative.split('/').none { it.isEmpty() || it == "." || it == ".." })
        return File(base, relative)
    }

    fun load(grants: Set<String>): LibraryIndex {
        val folders = linkedMapOf<String, Set<String>>()
        val games = mutableListOf<Game>()
        if (index.exists()) {
            val json = JSONObject(index.readText())
            require(json.getInt("version") == 1) { "Unsupported library.json version" }
            val paths = json.getJSONArray("folders")
            for (i in 0 until paths.length()) {
                val entry = paths.getJSONObject(i)
                val ids = entry.getJSONArray("ids")
                folders[entry.getString("uri")] = (0 until ids.length()).map { ids.getString(it) }.toSet()
            }
            val rows = json.getJSONArray("games")
            for (i in 0 until rows.length()) {
                val row = rows.getJSONObject(i)
                fun image(key: String) = if (row.isNull(key)) null else resolve(cache, row.getString(key))
                games.add(Game(resolve(root, row.getString("path")), row.getString("title"),
                    image("cover"), image("background"), row.optString("entry")))
            }
        }
        // On upgrade, show existing grants with refresh controls, without enumerating them.
        grants.forEach { folders.putIfAbsent(it, emptySet()) }
        return LibraryIndex(folders, games)
    }

    /** A null membership removes a folder. An empty membership keeps an empty folder. */
    fun update(previous: LibraryIndex, uri: String, ids: Set<String>?, scanned: List<Game>): LibraryIndex {
        val folders = previous.folders.toMutableMap()
        if (ids == null) folders.remove(uri) else folders[uri] = ids.toSet()
        val retained = folders.values.flatten().toSet()
        fun owner(game: Game) = game.file.relativeTo(root).invariantSeparatorsPath.substringBefore('/')
        val games = (previous.games.filter { owner(it) in retained && ids?.contains(owner(it)) != true } +
            scanned).distinctBy { it.file }.sortedBy { it.file.path.lowercase() }

        val paths = JSONArray()
        for ((key, members) in folders) {
            paths.put(JSONObject().put("uri", key).put("ids", JSONArray(members.toList())))
        }
        val rows = JSONArray()
        for (game in games) {
            rows.put(JSONObject()
                .put("path", game.file.relativeTo(root).invariantSeparatorsPath)
                .put("title", game.title).put("entry", game.entry)
                .put("cover", game.cover?.relativeTo(cache)?.invariantSeparatorsPath)
                .put("background", game.background?.relativeTo(cache)?.invariantSeparatorsPath))
        }
        val json = JSONObject().put("version", 1).put("folders", paths).put("games", rows)
        index.replaceAtomically(json.toString(2).toByteArray())
        return LibraryIndex(folders, games)
    }
}
