package org.github.krkr2

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.RectF
import java.io.ByteArrayOutputStream
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import java.security.MessageDigest

internal data class Game(val file: File, val title: String, val cover: File?, val background: File?, val entry: String = "")

private val resourcePack = Regex("(patch|savedata|bgm|music|voice|sound|movie|se)([-_]?[0-9]+)?")

internal fun isGameArchive(name: String): Boolean {
    val lower = name.lowercase()
    return lower.substringAfterLast('.', "") in setOf("xp", "xp3") &&
        !resourcePack.matches(lower.substringBeforeLast('.'))
}

private fun archivesIn(root: File) = root.listFiles().orEmpty().filter {
    isGameArchive(it.name) && !Files.isSymbolicLink(it.toPath()) && it.isFile
}.sortedWith(compareBy({ !it.name.equals("data.xp3", true) }, { it.name.lowercase() }, { it.name }))

internal fun detectGame(root: File, archives: List<File> = archivesIn(root),
                        read: (File) -> JSONObject?): Pair<File, JSONObject>? {
    val startup = File(root, "startup.tjs")
    val loose = if (startup.isFile && !Files.isSymbolicLink(startup.toPath())) listOf(root) else emptyList()
    for (target in loose + archives) {
        val result = read(target) ?: continue
        if (result.optString("status") == "confirmed") return target to result
    }
    return null
}

private data class ProbeKey(val path: String, val details: String)

private const val PROBE_CACHE_LIMIT = 64
private val probeCache = LinkedHashMap<ProbeKey, String>(16, 0.75f, true)

private val probeScripts = listOf(
    "startup.tjs", "Config.tjs", "config.tjs", "system/Config.tjs", "system/config.tjs"
)

private fun probeKey(target: File): ProbeKey {
    val details = if (target.isDirectory) {
        probeScripts.joinToString("|") { name ->
            val file = File(target, name)
            if (file.isFile) "$name:${file.length()}:${file.lastModified()}" else "$name:-"
        }
    } else {
        "file:${target.length()}:${target.lastModified()}"
    }
    return ProbeKey(target.path, details)
}

// Keyed by the file stats Probe actually reads, so the hasGameEntry() call made
// during publication can be reused by inspectGame() after the staged copy is
// atomically moved into files/games/.
private fun readProbe(target: File): JSONObject? {
    val key = probeKey(target)
    synchronized(probeCache) { probeCache[key] }?.let { cached ->
        return runCatching { JSONObject(cached) }.getOrNull()
    }
    val text = runCatching {
        EngineSettings.probe(target.path, 0)?.let { String(it, Charsets.UTF_8) }
    }.getOrNull() ?: return null
    val json = runCatching { JSONObject(text) }.getOrNull() ?: return null
    synchronized(probeCache) {
        probeCache[key] = text
        while (probeCache.size > PROBE_CACHE_LIMIT) {
            val iterator = probeCache.entries.iterator()
            if (!iterator.hasNext()) break
            iterator.next()
            iterator.remove()
        }
    }
    return json
}

internal fun rebaseProbeCache(from: File, to: File) {
    val fromPath = from.path
    val prefix = fromPath + File.separator
    val moved = mutableListOf<Pair<ProbeKey, String>>()
    synchronized(probeCache) {
        val iterator = probeCache.entries.iterator()
        while (iterator.hasNext()) {
            val entry = iterator.next()
            val path = entry.key.path
            if (path == fromPath || path.startsWith(prefix)) {
                moved.add(probeKey(File(to.path + path.substring(fromPath.length))) to entry.value)
                iterator.remove()
            }
        }
        for ((key, value) in moved) probeCache[key] = value
    }
}

internal fun dropProbeCache(prefix: File) {
    val path = prefix.path
    val directory = path + File.separator
    synchronized(probeCache) {
        val iterator = probeCache.entries.iterator()
        while (iterator.hasNext()) {
            val key = iterator.next().key.path
            if (key == path || key.startsWith(directory)) iterator.remove()
        }
    }
}

private fun probeImages(path: String, ids: List<Int>): Map<Int, ByteArray> {
    if (ids.isEmpty()) return emptyMap()
    val result = runCatching {
        EngineSettings.probeImages(path, ids.toIntArray())
    }.getOrNull() ?: return emptyMap()
    val images = HashMap<Int, ByteArray>()
    for (index in ids.indices) {
        val bytes: ByteArray? = result.getOrNull(index)
        if (bytes != null && bytes.isNotEmpty()) images[ids[index]] = bytes
    }
    return images
}

internal fun hasGameEntry(root: File) = detectGame(root, read = ::readProbe) != null

private val skipped = setOf("cache", "savedata", "save", "launcher-data", ".git")

internal fun skipFolder(name: String) =
    name.lowercase() in skipped || name.startsWith(".import-")

internal fun scanGames(root: File, active: Set<String>? = null): List<File> {
    val games = mutableListOf<File>()
    val pending = ArrayDeque<File>()
    pending.add(root)
    while (pending.isNotEmpty()) {
        val dir = pending.removeLast()
        val files = dir.listFiles()?.filterNot { Files.isSymbolicLink(it.toPath()) } ?: continue
        val hit = files.any {
            it.isFile && (it.name == "startup.tjs" || isGameArchive(it.name))
        }
        if (hit) games.add(dir)
        for (file in files) {
            if (dir == root && active != null && file.name !in active &&
                runCatching { java.util.UUID.fromString(file.name) }.isSuccess) continue
            val name = file.name.lowercase()
            if (file.isDirectory && !skipFolder(name) &&
                !(hit && name == "data")) pending.add(file)
        }
    }
    return games.sortedBy { it.path.lowercase() }
}

private val backgrounds = listOf("title_bg", "titlebg", "title_background", "bg_title",
    "mainmenu_bg", "menu_bg", "background")
private val art = listOf("cover", "poster", "banner", "title")
private val numbered = Regex("title(?:_bg_?|bg)[0-9]{1,3}")

internal fun imageRank(name: String): Int? {
    if (name.substringAfterLast('.').lowercase() !in setOf("png", "jpg", "jpeg", "webp")) return null
    val stem = name.substringBeforeLast('.').lowercase()
    if (numbered.matches(stem)) return 0
    return (backgrounds + art).indexOf(stem).takeIf { it >= 0 }
}

private data class Candidate(val name: String, val rank: Int, val file: File?, val id: Int)
private data class Picture(val file: File, val background: Boolean, val area: Long)

// Mirror launcher/core/src/artwork.rs. Only combine layers from the same XP3 folder.
private fun composite(images: List<JSONObject>, data: Map<Int, ByteArray>): ByteArray? {
    fun JSONObject.stem() = optString("source").substringBeforeLast('.')
    val base = images.firstOrNull { it.stem() == "title@背景%base" } ?: return null
    val group = base.optString("group").ifEmpty { return null }
    fun decode(item: JSONObject): Pair<Bitmap, Int>? {
        val id = item.optInt("id")
        if (id !in 1..9) return null
        val bytes = data[id] ?: return null
        val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
        val edge = maxOf(options.outWidth, options.outHeight)
        if (edge !in 1..32768 || options.outWidth.toLong() * options.outHeight > 32000000) return null
        options.inSampleSize = 1
        while (edge / options.inSampleSize > 1920) options.inSampleSize *= 2
        options.inJustDecodeBounds = false
        options.inMutable = true
        val bitmap = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options) ?: return null
        return bitmap to options.inSampleSize
    }
    val (bitmap, scale) = decode(base) ?: return null
    try {
        val canvas = Canvas(bitmap)
        for (stem in listOf("title@キャラ%layer", "title@ロゴ%layer")) {
            val item = images.firstOrNull { it.optString("group") == group && it.stem() == stem }
                ?: continue
            val offset = item.optJSONArray("offset") ?: continue
            val x = offset.optInt(0, Int.MAX_VALUE)
            val y = offset.optInt(1, Int.MAX_VALUE)
            if (x !in -16384..16384 || y !in -16384..16384) continue
            val (layer, sample) = decode(item) ?: continue
            try {
                val divisor = scale.toFloat()
                val dest = RectF(x / divisor, y / divisor, (x + layer.width * sample) / divisor,
                    (y + layer.height * sample) / divisor)
                canvas.drawBitmap(layer, null, dest, null)
            } finally {
                layer.recycle()
            }
        }
        val output = ByteArrayOutputStream()
        return if (bitmap.compress(Bitmap.CompressFormat.PNG, 100, output)) output.toByteArray() else null
    } finally {
        bitmap.recycle()
    }
}

internal fun inspectGame(file: File, cache: File): Game? {
    val root = if (file.isDirectory) file else file.parentFile ?: return null
    val loose = listOf("", "bgimage", "image", "system", "title").flatMap { sub ->
        val dir = File(root, sub)
        if (Files.isSymbolicLink(dir.toPath())) emptyList() else dir.listFiles().orEmpty().filter {
            !Files.isSymbolicLink(it.toPath()) && it.isFile && imageRank(it.name) != null
        }
    }.sortedBy { it.path }
    val archives = if (file.isFile) listOf(file) else archivesIn(root)
    val inputs = if (file.isFile) listOf(file) else
        listOf("startup.tjs", "Config.tjs", "config.tjs", "system/Config.tjs", "system/config.tjs")
            .map { File(root, it) } + archives
    val signature = (inputs + loose).joinToString("|") { "${it.path}:${it.length()}:${it.lastModified()}" }
    val key = MessageDigest.getInstance("SHA-256").digest(signature.toByteArray())
        .joinToString("") { "%02x".format(it) }
    val folder = File(cache, "probes/v3/$key")
    val marker = File(folder, "metadata.json")
    fun resolve(json: JSONObject, field: String): File? {
        val index = json.optInt(field, -1)
        return if (index < 0) null else File(folder, "$index.img")
    }
    if (marker.isFile) {
        val saved = runCatching { JSONObject(marker.readText()) }.getOrNull()
        if (saved != null && saved.optBoolean("confirmed", false)) {
            val cover = resolve(saved, "cover")
            val wide = resolve(saved, "wide")
            if (cover?.isFile != false && wide?.isFile != false) {
                val title = saved.optString("title").ifBlank { root.name }
                return Game(root, title, cover ?: wide, wide, saved.optString("entry"))
            }
        }
    }
    val (target, probe) = detectGame(root, archives, ::readProbe) ?: return null
    val entry = if (target == root) "" else target.name
    val metadata = probe.optJSONObject("metadata") ?: JSONObject()
    val title = metadata.optString("title").ifBlank { root.name }
    val choices = loose.map { Candidate(it.name, imageRank(it.name)!!, it, 0) }.toMutableList()
    val layers = mutableListOf<JSONObject>()
    metadata.optJSONArray("images")?.let { images ->
        for (i in 0 until minOf(9, images.length())) {
            val item = images.getJSONObject(i)
            val name = item.getString("source")
            if (name.startsWith("title@")) layers.add(item)
            imageRank(name)?.let { choices.add(Candidate(name, it, null, item.getInt("id"))) }
        }
    }
    if (layers.isNotEmpty()) choices.add(Candidate("composite", -1, null, -1))
    val needed = LinkedHashSet<Int>()
    for (item in choices) if (item.id > 0) needed.add(item.id)
    for (layer in layers) {
        val id = layer.optInt("id")
        if (id in 1..9) needed.add(id)
    }
    val probed = if (needed.isNotEmpty() && target.isFile) {
        probeImages(target.path, needed.toList())
    } else emptyMap()
    folder.mkdirs()
    var wide: Picture? = null
    var cover: Picture? = null
    var count = 0
    for (item in choices.sortedWith(compareBy({ it.rank }, { it.name }))) {
        if (count >= 9 || Thread.currentThread().isInterrupted) break
        // A plain title image may include menu buttons. Use it only as a fallback.
        if (item.rank == backgrounds.size + art.lastIndex && (wide != null || cover != null)) break
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        val bytes = try {
            if (item.id == -1) composite(layers, probed) ?: continue
            else if (item.file != null) {
                if (item.file.length() > 16 * 1024 * 1024) continue
                item.file.readBytes()
            } else probed[item.id] ?: continue
        } catch (_: Exception) { continue }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        val w = bounds.outWidth
        val h = bounds.outHeight
        if (w <= 0 || h <= 0 || w.toLong() * h > 32000000) continue
        val picture = Picture(File(folder, "${count++}.img"), item.rank < backgrounds.size, w.toLong() * h)
        val old = if (w > h) wide else cover
        if (old != null && (old.background && !picture.background ||
                old.background == picture.background && old.area >= picture.area)) continue
        try {
            picture.file.replaceAtomically(bytes)
        } catch (_: java.io.IOException) { continue }
        if (w > h) wide = picture else cover = picture
    }
    val json = JSONObject().put("title", title)
        .put("confirmed", true).put("entry", entry)
        .put("cover", cover?.file?.nameWithoutExtension?.toInt())
        .put("wide", wide?.file?.nameWithoutExtension?.toInt())
    try {
        marker.replaceAtomically(json.toString().toByteArray())
    } catch (_: java.io.IOException) { /* Cache eviction must not hide the game. */ }
    return Game(root, title, cover?.file ?: wide?.file, wide?.file, entry)
}


// Existing imports without a source UUID remain visible in the ungrouped section.
internal fun <T> groupGames(root: File, folders: Map<T, Set<String>>, games: List<Game>,
                            depth: (T) -> Int): Map<T?, List<Game>> {
    val owners = mutableMapOf<String, T>()
    for (folder in folders.keys.sortedBy(depth)) {
        for (id in folders.getValue(folder)) owners[id] = folder
    }
    val groups = linkedMapOf<T?, MutableList<Game>>()
    folders.keys.forEach { groups[it] = mutableListOf() }
    for (game in games) {
        val id = game.file.relativeTo(root).path.substringBefore(File.separatorChar)
        val owner = owners[id]
        if (owner == null && runCatching { java.util.UUID.fromString(id) }.isSuccess) continue
        groups.getOrPut(owner) { mutableListOf() }.add(game)
    }
    return groups
}

internal enum class Inclusion {
    ALL, EXCLUDED, INCLUDED;

    fun accepts(excluded: Boolean) = when (this) {
        ALL -> true
        EXCLUDED -> excluded
        INCLUDED -> !excluded
    }
}
