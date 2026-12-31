package org.github.krkr2

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption

internal fun File.replaceAtomically(bytes: ByteArray) {
    val temp = File.createTempFile("krkr", ".tmp", parentFile)
    try {
        temp.outputStream().use {
            it.write(bytes)
            it.fd.sync()
        }
        Files.move(temp.toPath(), toPath(), StandardCopyOption.ATOMIC_MOVE,
            StandardCopyOption.REPLACE_EXISTING)
    } finally {
        temp.delete()
    }
}

class LauncherSettings @JvmOverloads constructor(
    private val file: File,
    legacy: Map<String, *>,
    private val global: LauncherSettings? = null
) {
    var independent by mutableStateOf(global != null && file.exists())
        private set

    fun forGame(path: String): LauncherSettings {
        val id = java.util.UUID.nameUUIDFromBytes(path.toByteArray())
        return LauncherSettings(File(file.parentFile, "launcher-data/games/$id/config.json"),
            emptyMap<String, Any>(), this)
    }

    fun reset() {
        check(global != null)
        Files.deleteIfExists(file.toPath())
        independent = false
    }

    // At most one runtime transaction is outstanding per activity. Keep the
    // whole previous v1 object, including unknown fields and inheritance.
    internal fun checkpoint(): () -> Unit {
        check(global != null)
        val before = if (independent) data else null
        return { if (before == null) reset() else commit(before) }
    }

    private var data = if (file.exists()) JSONObject(file.readText())
        else JSONObject().put("version", 1).put("favorites_only", false)

    init {
        require(data.opt("version") == 1) { "Unsupported settings.json version" }
        require(!data.has("android") || data.optJSONObject("android") != null) {
            "Invalid Android settings"
        }
        if (global == null && !file.exists()) {
            val options = JSONObject()
            legacy.forEach { (key, value) ->
                if (value is String && (key.startsWith("setting_") || key == "engineArguments")) {
                    options.put(key, value)
                }
            }
            if (options.length() > 0) data.put("android", options)
            commit(data)
        }
    }

    val favoritesOnly: Boolean get() = data.opt("favorites_only") == true

    private fun effective() = if (global != null && !independent) global.data else data

    fun read(key: String, fallback: String): String =
        effective().optJSONObject("android")?.opt(key) as? String ?: fallback

    fun save(key: String, value: String) {
        if (read(key, "") == value) return
        val next = if (global != null && !independent) {
            JSONObject().put("version", 1).put("android",
                JSONObject(global.data.optJSONObject("android")?.toString() ?: "{}"))
        } else JSONObject(data.toString())
        val options = next.optJSONObject("android") ?: JSONObject()
        commit(next.put("android", options.put(key, value)))
    }

    fun saveFavoritesOnly(enabled: Boolean) {
        if (favoritesOnly != enabled) commit(JSONObject(data.toString()).put("favorites_only", enabled))
    }

    private fun commit(next: JSONObject) {
        file.parentFile?.mkdirs()
        file.replaceAtomically(next.toString(2).toByteArray())
        data = next
        if (global != null) independent = true
    }
}
