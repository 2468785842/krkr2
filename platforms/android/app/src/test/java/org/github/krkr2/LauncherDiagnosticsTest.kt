package org.github.krkr2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

class LauncherDiagnosticsTest {
    @Test
    fun exitLabelsAndSummaryAreEnglishAndStable() {
        assertEquals("Crash", exitReasonLabel(ExitReasons.CRASH))
        assertEquals("Native crash", exitReasonLabel(ExitReasons.CRASH_NATIVE))
        assertEquals("ANR", exitReasonLabel(ExitReasons.ANR))
        assertEquals("Low memory", exitReasonLabel(ExitReasons.LOW_MEMORY))
        assertEquals("Signaled", exitReasonLabel(ExitReasons.SIGNALED))
        assertEquals("User requested", exitReasonLabel(ExitReasons.USER_REQUESTED))
        assertEquals("Unknown", exitReasonLabel(99))
        assertEquals("Exit code", exitStatusLabel(ExitReasons.EXIT_SELF, 3))
        assertEquals("Status", exitStatusLabel(99, 0))
        assertEquals("Signal", exitStatusLabel(ExitReasons.SIGNALED, 11))
        assertEquals("User requested", exitReasonLabel(10))
        assertEquals(1, ExitReasons.EXIT_SELF)

        val info = ExitInfo(ExitReasons.CRASH_NATIVE, 2, 0L, "signal 11")
        assertEquals(
            "Native crash (5), Signal/status (2), 1970-01-01 00:00:00 UTC: signal 11",
            formatExitSummary(info),
        )
    }

    @Test
    fun flatJsonAndEnvironmentSummaryContainEnglishFields() {
        val parsed = FlatJson.parse(
            "{\"version\":\"1.5.0\",\"version_code\":10500,\"configuration\":\"Release " +
                "\\\"M3\\\"\",\"compiler\":\"clang\",\"compiler_version\":\"18\"," +
                "\"commit\":\"abc123\"}"
        )
        assertEquals("Release \"M3\"", parsed["configuration"])
        assertEquals("abc123", parsed["commit"])

        val buildJson = "{" +
            "\"version\":\"1.5.0\",\"version_code\":10500," +
            "\"commit\":\"abc123\",\"platform\":\"Android\",\"target_arch\":\"arm64-v8a\"," +
            "\"configuration\":\"Release\",\"compiler\":\"clang\",\"compiler_version\":\"18\"," +
            "\"cpp_standard\":17,\"cmake_version\":\"3.30.0\",\"ndk_version\":\"r26\"" +
            "}"
        val exit = ExitInfo(ExitReasons.CRASH, 3, 0L, "boom")
        val snapshot = environmentSnapshot(
            buildInfoJson = buildJson,
            architectureFallback = "arm64-v8a",
            gpu = "Adreno 740",
            graphicsBackend = "SDL_GPU",
            presentation = "SDL3",
            configurationFallback = "Release",
            latestExit = exit,
        )
        val summary = snapshot.toEnglishSummary()
        assertTrue(summary.contains("- Version: 1.5.0 (10500)"))
        assertTrue(summary.contains("- Commit: abc123"))
        assertTrue(summary.contains("- Platform: Android"))
        assertTrue(summary.contains("- Architecture: arm64-v8a"))
        assertTrue(summary.contains("- GPU: Adreno 740"))
        assertTrue(summary.contains("- Graphics Backend: SDL_GPU"))
        assertTrue(summary.contains("- Presentation: SDL3"))
        assertTrue(summary.contains("- Configuration: Release"))
        assertTrue(summary.contains("- Last Exit: Crash (4), Status (3)"))
        assertTrue(summary.contains("<details><summary>Build Information</summary>"))
        assertTrue(summary.contains("- Compiler: clang 18"))
        assertTrue(summary.contains("- C++ Standard: C++17"))
        assertTrue(summary.contains("- CMake: 3.30.0"))
        assertTrue(summary.contains("- NDK: r26"))
        assertTrue(summary.contains("</details>"))
    }

    @Test
    fun logDiscoveryChoosesNewestSessionAndSortsRotatedLogs() {
        val root = Files.createTempDirectory("krkr2-diagnostics-test").toFile()
        try {
            val oldDirectory = File(root, "old").apply { mkdirs() }
            val oldLog = File(oldDirectory, "krkr.console.5.log").apply {
                writeText("old session")
                assertTrue(setLastModified(1_000_000L))
            }
            assertTrue(oldLog.isFile)

            val recentDirectory = File(root, "sessions/newest").apply { mkdirs() }
            File(recentDirectory, "krkr.console.log").apply {
                writeText("first session")
                assertTrue(setLastModified(3_000_000L))
            }
            File(recentDirectory, "krkr.console.1.log").apply {
                writeText("rotated session")
                assertTrue(setLastModified(4_000_000L))
            }
            val latest = File(recentDirectory, "krkr.console.2.log").apply {
                writeText("second session line")
                assertTrue(setLastModified(5_000_000L))
            }
            File(recentDirectory, "notes.txt").writeText("ignore me")

            assertEquals(recentDirectory, findLatestLogDirectory(root))
            assertEquals(
                listOf("krkr.console.log", "krkr.console.1.log", "krkr.console.2.log"),
                findConsoleLogFiles(recentDirectory).map { it.name },
            )
            assertNull(logFileIndex("notes.txt"))
            assertEquals(2, logFileIndex("krkr.console.2.log"))
            assertEquals(0, logFileIndex("krkr.console.log"))

            assertEquals("line", readLogTail(latest, 4))
            val preview = loadLogPreview(root, 4096)
            assertNotNull(preview)
            assertEquals("newest", preview!!.directoryName)
            assertEquals("krkr.console.2.log", preview.fileName)
            assertEquals("second session line", preview.content)
            assertFalse(preview.content.contains("old session"))
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun launcherSessionWinsEvenWithoutLogsAndLegacySavedataStillWorks() {
        val root = Files.createTempDirectory("krkr2-diagnostic-session").toFile()
        try {
            val files = File(root, "files").apply { mkdirs() }
            val game = File(root, "game").apply { mkdirs() }
            val savedata = File(game, "savedata").apply { mkdirs() }
            File(savedata, "krkr.console.log").writeText("legacy")
            assertEquals(savedata, latestDiagnosticDirectory(files, game.absolutePath))
            val session = createDiagnosticSession(files)
            assertEquals(session, latestDiagnosticDirectory(files, game.absolutePath))
            assertNull(loadLogPreviewFromDirectory(session))
            val started = session.name.removePrefix("session-").substringBefore('-').toLong()
            assertNull(exitForDiagnosticSession(session, ExitInfo(ExitReasons.CRASH, 0, started - 1)))
            val currentExit = ExitInfo(ExitReasons.EXIT_SELF, 1, started + 1)
            assertEquals(currentExit, exitForDiagnosticSession(session, currentExit))
            File(session, "krkr.console.2.log").apply {
                writeText("old rotation")
                assertTrue(setLastModified(1_000_000L))
            }
            File(session, "krkr.console.log").apply {
                writeText("current error")
                assertTrue(setLastModified(2_000_000L))
            }
            File(session, "private.ksd").writeText("not diagnostics")
            assertEquals("current error", loadLogPreviewFromDirectory(session)?.content)
            assertEquals(2, findConsoleLogFiles(session).size)
            assertNull(logFileIndex("krkr.console.00.log"))
            assertNull(logFileIndex("krkr.console.101.log"))
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun diagnosticDetailsAreUsefulWithoutExitOrConsoleLog() {
        val json = org.json.JSONObject(diagnosticDetailsJson(null, "Vendor", "Model", "10", 29))
        val device = json.getJSONObject("device")
        assertEquals("Vendor", device.getString("manufacturer"))
        assertEquals("Model", device.getString("model"))
        assertEquals(29, device.getInt("sdk"))
        assertFalse(json.has("exit"))
        val exit = ExitInfo(ExitReasons.EXIT_SELF, 1, 0)
        val details = org.json.JSONObject(diagnosticDetailsJson(exit, "Vendor", "Model", "12", 31))
        assertEquals(1, details.getJSONObject("exit").getInt("status"))
        assertEquals("Exit code", details.getJSONObject("exit").getString("status_label"))
    }

    @Test
    fun githubIssuesUseEnglishTitlesTemplatesLabelsAndPrivacyGuidance() {
        val summary = "- Version: 1.5.0 (10500)\n- Platform: Android"
        val exit = ExitInfo(ExitReasons.CRASH_NATIVE, 2, 0L, "signal 11")

        val bugUrl = GithubFeedback.issueUrl(GithubFeedback.bug, summary, exit)
        assertTrue(bugUrl.startsWith("${GithubFeedback.REPOSITORY_URL}/issues/new?"))
        assertTrue(bugUrl.contains("template=bug_report.yml"))
        assertTrue(bugUrl.contains("labels=bug"))
        assertTrue(bugUrl.contains("title=%5BBug%5D%20"))

        val compatibilityUrl = GithubFeedback.issueUrl(GithubFeedback.compatibility, summary, exit)
        assertTrue(compatibilityUrl.contains("template=compatibility.yml"))
        assertTrue(compatibilityUrl.contains("labels=compatibility"))
        assertTrue(compatibilityUrl.contains("title=%5BCompatibility%5D%20"))

        val crashUrl = GithubFeedback.issueUrl(GithubFeedback.crash, summary, exit)
        assertTrue(crashUrl.contains("template=crash_report.yml"))
        assertTrue(crashUrl.contains("labels=crash"))
        assertTrue(crashUrl.contains("title=%5BCrash%5D%20"))

        val body = GithubFeedback.issueBody(GithubFeedback.crash, summary, exit)
        assertTrue(body.contains("## Crash details"))
        assertTrue(body.contains("Latest Android exit reason: Native crash (5), Signal/status (2)"))
        assertTrue(body.contains("## Environment"))
        assertTrue(body.contains(summary))
        assertTrue(body.contains("Review exported diagnostics before sharing"))
        assertTrue(body.contains("Never include game assets, saves, account details, or other private data."))
        assertTrue(GithubFeedback.PRIVACY_WARNING.contains("shared manually"))
        assertTrue(GithubFeedback.PRIVACY_WARNING.contains("never uploaded automatically"))
        assertTrue(GithubFeedback.PRIVACY_WARNING.contains("Review the report before sharing"))
    }

    @Test
    fun exitDetailsJsonIsFlatAndEscaped() {
        assertEquals("{}", exitDetailsJson(null))
        val info = ExitInfo(
            reason = ExitReasons.ANR,
            status = 3,
            timestamp = 1234L,
            description = "line1\n\"quoted\"",
            processName = "org.github.krkr2:game",
        )
        val json = exitDetailsJson(info)
        assertTrue(json.contains("\"reason\":6"))
        assertTrue(json.contains("\"reason_label\":\"ANR\""))
        assertTrue(json.contains("\"status_label\":\"Status\""))
        assertTrue(json.contains("\"timestamp_ms\":1234"))
        assertTrue(json.contains("line1\\n\\\"quoted\\\""))
        assertTrue(json.contains("\"process\":\"org.github.krkr2:game\""))
    }
}
