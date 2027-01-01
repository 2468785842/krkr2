package org.github.krkr2

import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import java.io.ByteArrayOutputStream

class UpdateReleaseTest {
    private val abis = listOf("arm64-v8a", "x86_64")
    private val digest = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

    private fun release(version: String, architectures: List<String> = abis): JSONObject {
        val assets = JSONArray()
        for (abi in architectures.reversed()) {
            val name = "krkr2-$version-android-$abi.apk"
            assets.put(JSONObject()
                .put("name", name).put("state", "uploaded")
                .put("size", 3).put("digest", "sha256:$digest")
                .put("browser_download_url", "${GithubFeedback.RELEASES_URL}/download/v$version/$name"))
        }
        return JSONObject().put("tag_name", "v$version")
            .put("draft", false).put("prerelease", '-' in version).put("assets", assets)
    }

    @Test
    fun channelFiltersDraftsAndComparesVersionsNumerically() {
        val list = JSONArray()
            .put(release("2.11.0").put("draft", true))
            .put(release("2.10.0-preview.9"))
            .put(release("2.10.0-preview.11"))
            .put(release("2.9.0"))
            .put(release("2.20.0").put("prerelease", true))
            .put(release("2.19.0-rc.1").put("prerelease", false))
            .put(release("2.12.invalid"))
        assertEquals("2.9.0", selectUpdate(list, "2.8.0", false, abis)?.version)
        assertEquals("2.10.0-preview.11", selectUpdate(list, "2.9.0", true, abis)?.version)
        list.put(release("2.10.0-rc.1"))
        assertEquals("2.10.0-rc.1", selectUpdate(list, "2.10.0-preview.11", true, abis)?.version)
        assertNull(selectUpdate(list, "2.10.0", true, abis))
        assertNull(selectUpdate(list, "2.9.0", false, abis))
        list.put(release("2.10.0"))
        assertEquals("2.10.0", selectUpdate(list, "2.10.0-rc.1", true, abis)?.version)
    }

    @Test
    fun notesComeFromTheSelectedChannelAndAreBounded() {
        val list = JSONArray()
            .put(release("2.2.0").put("body", "Stable notes"))
            .put(release("2.3.0-preview.1").put("body", "Preview notes"))
            .put(release("2.4.0").put("draft", true).put("body", "Draft notes"))
        assertEquals("Stable notes", selectUpdate(list, "2.1.0", false, abis)?.notes)
        assertEquals("Preview notes", selectUpdate(list, "2.1.0", true, abis)?.notes)
        val large = release("2.3.0").put("body", "x".repeat(20_000))
        assertEquals(16_384, selectUpdate(JSONArray().put(large), "2.1.0", true, abis)?.notes?.length)
        assertEquals("", selectUpdate(JSONArray().put(release("2.3.0")), "2.1.0", true, abis)?.notes)
        val noBody = release("2.3.0").put("body", JSONObject.NULL)
        assertEquals("", selectUpdate(JSONArray().put(noBody), "2.1.0", true, abis)?.notes)
    }

    @Test
    fun selectsFirstSupportedAbiAndRejectsOtherPackages() {
        val list = JSONArray().put(release("2.1.1"))
        assertEquals(abis.first(), selectUpdate(list, "2.1.0", false, abis)?.abi)
        assertEquals(abis.last(), selectUpdate(list, "2.1.0", false, abis.reversed())?.abi)
        assertThrows(NoSuchElementException::class.java) {
            selectUpdate(list, "2.1.0", false, listOf("x86"))
        }
        val asset = list.getJSONObject(0).getJSONArray("assets").getJSONObject(1)
        asset.put("browser_download_url", "https://example.invalid/other.apk")
        assertThrows(IllegalArgumentException::class.java) { selectUpdate(list, "2.1.0", false, abis) }
        val unsigned = release("2.1.1")
        unsigned.getJSONArray("assets").getJSONObject(1).put("digest", JSONObject.NULL)
        assertThrows(IllegalArgumentException::class.java) {
            selectUpdate(JSONArray().put(unsigned), "2.1.0", false, abis)
        }
    }

    @Test
    fun proxyOnlyChangesDownloadAndRequiresHttps() {
        val update = selectUpdate(JSONArray().put(release("2.1.1")), "2.1.0", false, abis)!!
        val url = "${GithubFeedback.RELEASES_URL}/download/v2.1.1/krkr2-2.1.1-android-arm64-v8a.apk"
        assertEquals(url, update.downloadUrl(""))
        assertEquals("https://mirror.example/path/$url", update.downloadUrl("https://mirror.example/path/"))
        for (bad in listOf("http://mirror.example", "file:///tmp/", "https://@example.org",
            "https://example.org#fragment", "https://example.org?query", "https://", "invalid")) {
            assertFalse(validProxy(bad))
            assertThrows(IllegalArgumentException::class.java) { update.downloadUrl(bad) }
        }
    }

    @Test
    fun copyVerifiesDigestAndStopsAtDeclaredSize() {
        val update = selectUpdate(JSONArray().put(release("2.1.1")), "2.1.0", false, abis)!!
        val result = ByteArrayOutputStream()
        runBlocking { update.copyApk("abc".byteInputStream(), result) {} }
        assertEquals("abc", result.toString("UTF-8"))
        for (invalid in listOf("", "ab", "abcd", "xyz")) {
            val destination = ByteArrayOutputStream()
            assertThrows(IllegalArgumentException::class.java) {
                runBlocking { update.copyApk(invalid.byteInputStream(), destination) {} }
            }
            assertTrue(destination.size() <= update.size)
        }
    }
}
