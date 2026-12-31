package org.github.krkr2

import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import org.json.JSONArray
import org.json.JSONObject
import java.io.InputStream
import java.io.OutputStream
import java.net.URI
import java.security.MessageDigest

// Match tools/generate_version.py ordering without deriving an installed version code from a tag.
private val versionPattern = Regex(
    """(0|[1-9]\d*)\.(0|[1-9]\d?)\.(0|[1-9]\d?)(?:-(preview|rc)\.([1-9]\d{0,3}))?"""
)

private data class Version(
    val major: Int, val minor: Int, val patch: Int, val stage: Int, val number: Int,
) : Comparable<Version> {
    val stable get() = stage == 2
    override fun compareTo(other: Version) = compareValuesBy(this, other,
        Version::major, Version::minor, Version::patch, Version::stage, Version::number)
}

private fun parseVersion(text: String): Version? {
    val (major, minor, patch, stage, number) = versionPattern.matchEntire(text)?.destructured ?: return null
    val index = number.toIntOrNull() ?: 0
    if (index > 1999) return null
    return Version(major.toIntOrNull() ?: return null, minor.toInt(), patch.toInt(),
        when (stage) { "preview" -> 0; "rc" -> 1; else -> 2 }, index)
}

// An optional HTTPS proxy prepends its path to the full GitHub download URL.
// Release metadata and digests always come directly from the GitHub API.
internal fun validProxy(prefix: String): Boolean = runCatching {
    val uri = URI(prefix)
    uri.scheme.equals("https", ignoreCase = true) && !uri.host.isNullOrEmpty() &&
        uri.userInfo == null && uri.query == null && uri.fragment == null &&
        (uri.port == -1 || uri.port in 1..65535)
}.getOrDefault(false)

internal data class UpdateRelease(
    val version: String, val abi: String, val size: Long, val digest: String,
    val notes: String = "",
) {
    private val url = "${GithubFeedback.RELEASES_URL}/download/v$version/krkr2-$version-android-$abi.apk"

    fun downloadUrl(prefix: String): String {
        if (prefix.isEmpty()) return url
        require(validProxy(prefix))
        return prefix.trimEnd('/') + "/" + url
    }

    suspend fun copyApk(input: InputStream, output: OutputStream, progress: suspend (Int) -> Unit) {
        val hash = MessageDigest.getInstance("SHA-256")
        val buffer = ByteArray(64 * 1024)
        var total = 0L
        var percent = -1
        while (true) {
            currentCoroutineContext().ensureActive()
            val count = input.read(buffer)
            if (count == -1) break
            total += count
            require(total <= size)
            hash.update(buffer, 0, count)
            output.write(buffer, 0, count)
            val next = (total * 100 / size).toInt()
            if (percent != next) {
                percent = next
                progress(percent)
            }
        }
        require(total == size && hash.digest().joinToString("") { "%02x".format(it) } == digest)
    }
}

internal fun selectUpdate(
    releases: JSONArray, current: String, preview: Boolean, abis: List<String>,
): UpdateRelease? {
    val installed = requireNotNull(parseVersion(current))
    var latest = installed
    var release: JSONObject? = null
    for (index in 0 until releases.length()) {
        val item = releases.getJSONObject(index)
        if (item.optBoolean("draft", true)) continue
        val tag = item.optString("tag_name")
        if (!tag.startsWith('v')) continue
        val version = parseVersion(tag.substring(1)) ?: continue
        if (version <= latest || (!preview && !version.stable)) continue
        if (item.getBoolean("prerelease") == version.stable) continue
        latest = version
        release = item
    }
    val selected = release ?: return null
    val version = selected.getString("tag_name").substring(1)
    val assets = selected.getJSONArray("assets")
    // Display GitHub's body as inert text, never HTML or executable links.
    val notes = if (selected.isNull("body")) "" else selected.optString("body").take(16_384)
    for (abi in abis) {
        for (index in 0 until assets.length()) {
            val asset = assets.getJSONObject(index)
            if (asset.optString("state") != "uploaded" ||
                asset.optString("name") != "krkr2-$version-android-$abi.apk") continue
            val size = asset.optLong("size")
            val hash = asset.optString("digest")
            require(size in 1..512L * 1024 * 1024 && hash.matches(Regex("sha256:[0-9a-f]{64}")))
            val update = UpdateRelease(version, abi, size, hash.substringAfter(':'), notes)
            require(asset.optString("browser_download_url") == update.downloadUrl(""))
            return update
        }
    }
    throw NoSuchElementException()
}
