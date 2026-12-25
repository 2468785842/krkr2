package org.github.krkr2

import android.annotation.SuppressLint
import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.os.Build
import java.io.File
import java.io.RandomAccessFile
import java.net.URLEncoder
import java.nio.file.Files
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

data class ExitInfo(
    val reason: Int,
    val status: Int,
    val timestamp: Long,
    val description: String? = null,
    val processName: String? = null,
) {
    val reasonLabel: String get() = exitReasonLabel(reason)
    val statusLabel: String get() = exitStatusLabel(reason, status)
}

object ExitReasons {
    const val EXIT_SELF = 1
    const val SIGNALED = 2
    const val LOW_MEMORY = 3
    const val CRASH = 4
    const val CRASH_NATIVE = 5
    const val ANR = 6
    const val USER_REQUESTED = 10

    fun label(reason: Int): String = exitReasonLabel(reason)
}

fun exitReasonLabel(reason: Int): String = when (reason) {
    ExitReasons.EXIT_SELF -> "Exited"
    ExitReasons.CRASH -> "Crash"
    ExitReasons.CRASH_NATIVE -> "Native crash"
    ExitReasons.ANR -> "ANR"
    ExitReasons.LOW_MEMORY -> "Low memory"
    ExitReasons.SIGNALED -> "Signaled"
    ExitReasons.USER_REQUESTED -> "User requested"
    else -> "Unknown"
}

fun exitStatusLabel(reason: Int, status: Int): String = when {
    reason == ExitReasons.EXIT_SELF -> "Exit code"
    reason == ExitReasons.SIGNALED -> "Signal"
    reason == ExitReasons.CRASH_NATIVE && status > 0 -> "Signal/status"
    else -> "Status"
}

fun formatExitTimestamp(timestamp: Long): String {
    val formatter = SimpleDateFormat("yyyy-MM-dd HH:mm:ss 'UTC'", Locale.US)
    formatter.timeZone = TimeZone.getTimeZone("UTC")
    return formatter.format(Date(timestamp))
}

fun formatExitSummary(info: ExitInfo): String = buildString {
    append(info.reasonLabel).append(" (").append(info.reason).append("), ")
    append(info.statusLabel).append(" (").append(info.status).append("), ")
    append(formatExitTimestamp(info.timestamp))
    if (!info.description.isNullOrBlank()) {
        append(": ").append(info.description.trim())
    }
}

object AndroidExitDiagnostics {
    @SuppressLint("NewApi")
    @Suppress("DEPRECATION")
    fun latestGameExit(context: Context, processSuffix: String = ":game"): ExitInfo? {
        if (Build.VERSION.SDK_INT < 30) return null
        val manager = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager ?: return null
        val packageName = context.packageName
        val processName = if (processSuffix.isEmpty()) packageName else packageName + processSuffix
        val reasons = try {
            manager.getHistoricalProcessExitReasons(packageName, 0, 32)
        } catch (_: RuntimeException) {
            return null
        }
        return reasons
            .asSequence()
            .filter { it.processName == processName }
            .sortedByDescending { it.timestamp }
            .firstOrNull()
            ?.let { info: ApplicationExitInfo ->
                ExitInfo(
                    reason = info.reason,
                    status = info.status,
                    timestamp = info.timestamp,
                    description = info.description,
                    processName = info.processName,
                )
            }
    }
}

data class LogPreview(
    val directoryName: String,
    val fileName: String,
    val content: String,
)

private val consoleLogPattern = Regex("^krkr\\.console(?:\\.([0-9]+))?\\.log$")

fun logFileIndex(name: String): Int? {
    val match = consoleLogPattern.matchEntire(name) ?: return null
    val index = match.groupValues[1]
    return if (index.isEmpty()) 0 else index.toIntOrNull()?.takeIf { it in 1..100 && index[0] != '0' }
}

fun findConsoleLogFiles(directory: File): List<File> {
    if (!directory.isDirectory) return emptyList()
    return directory.listFiles()
        .orEmpty()
        .asSequence()
        .filter { it.isFile && !Files.isSymbolicLink(it.toPath()) }
        .mapNotNull { file -> logFileIndex(file.name)?.let { index -> index to file } }
        .sortedBy { it.first }
        .map { it.second }
        .toList()
}

fun findLatestLogDirectory(filesDir: File): File? {
    if (!filesDir.isDirectory) return null
    val candidates = mutableListOf<Pair<File, Long>>()
    val stack = ArrayDeque<File>()
    stack.add(filesDir)
    while (stack.isNotEmpty()) {
        val directory = stack.removeLast()
        val files = directory.listFiles().orEmpty()
        val newestLog = files.asSequence()
            .filter { it.isFile && !Files.isSymbolicLink(it.toPath()) && logFileIndex(it.name) != null }
            .maxOfOrNull { it.lastModified() }
        if (newestLog != null) {
            candidates.add(directory to newestLog)
        }
        files.filter { it.isDirectory && !Files.isSymbolicLink(it.toPath()) }.forEach { stack.add(it) }
    }
    return candidates.maxWithOrNull(compareBy<Pair<File, Long>> { it.second }.thenBy { it.first.path })?.first
}

// A session is created by the launcher before native validation or GPU startup.
fun createDiagnosticSession(filesDir: File): File {
    val root = File(filesDir, "logs")
    if (!root.isDirectory && !root.mkdirs()) {
        throw java.io.IOException("Unable to create diagnostic directory")
    }
    return Files.createTempDirectory(root.toPath(), "session-${System.currentTimeMillis()}-").toFile()
}

// Pick a session even when its console log is missing (e.g. native load failure).
// Only fall back to an explicitly selected game's legacy savedata, not arbitrary storage.
fun latestDiagnosticDirectory(filesDir: File, recentGamePath: String?): File? {
    val root = File(filesDir, "logs")
    val session = root.listFiles().orEmpty().asSequence()
        .filter { it.isDirectory && !Files.isSymbolicLink(it.toPath()) && it.name.startsWith("session-") }
        .maxByOrNull { it.name }
    if (session != null) return session
    val legacyPrivate = findLatestLogDirectory(filesDir)
    val legacyGame = recentGamePath?.let { File(it, "savedata") }
        ?.takeIf { !Files.isSymbolicLink(it.toPath()) && findConsoleLogFiles(it).isNotEmpty() }
    return listOfNotNull(legacyPrivate, legacyGame).maxByOrNull { directory ->
        findConsoleLogFiles(directory).maxOfOrNull { it.lastModified() } ?: 0L
    }
}

// Historical process exits can belong to another game/session. Do not attach
// a previous exit to a newly created session that failed before native startup.
fun exitForDiagnosticSession(directory: File?, exit: ExitInfo?): ExitInfo? {
    val started = directory?.name?.takeIf { it.startsWith("session-") }
        ?.removePrefix("session-")?.substringBefore('-')?.toLongOrNull()
    return if (started == null || (exit != null && exit.timestamp >= started)) exit else null
}

fun readLogTail(file: File, maxBytes: Int = 32 * 1024): String {
    if (!file.isFile) return ""
    val length = file.length()
    val bytesToRead = length.coerceAtMost(maxBytes.toLong().coerceAtLeast(0L)).toInt()
    if (bytesToRead == 0) return ""
    val bytes = ByteArray(bytesToRead)
    return try {
        RandomAccessFile(file, "r").use { stream ->
            val actualLength = stream.length()
            val count = minOf(actualLength, bytesToRead.toLong()).toInt()
            stream.seek(actualLength - count)
            stream.readFully(bytes, 0, count)
            bytes.copyOf(count).toString(Charsets.UTF_8)
        }
    } catch (_: java.io.IOException) {
        ""
    }
}

fun loadLogPreview(filesDir: File, maxBytes: Int = 32 * 1024): LogPreview? {
    val directory = findLatestLogDirectory(filesDir) ?: return null
    return loadLogPreviewFromDirectory(directory, maxBytes)
}

fun loadLogPreviewFromDirectory(directory: File, maxBytes: Int = 32 * 1024): LogPreview? {
    // spdlog rotates the current file to .1; larger suffixes are older.
    val latest = findConsoleLogFiles(directory)
        .maxWithOrNull(compareBy<File> { it.lastModified() }.thenBy { -(logFileIndex(it.name) ?: 0) })
        ?: return null
    return LogPreview(
        directoryName = directory.name,
        fileName = latest.name,
        content = readLogTail(latest, maxBytes),
    )
}

object FlatJson {
    fun parse(json: String): Map<String, String> {
        val result = linkedMapOf<String, String>()
        var index = skipWhitespace(json, 0)
        if (index >= json.length || json[index] != '{') return result
        index += 1
        while (index < json.length) {
            index = skipWhitespace(json, index)
            if (index >= json.length || json[index] == '}') break
            if (json[index] == ',') {
                index += 1
                continue
            }
            val keyResult = readString(json, index) ?: break
            val key = keyResult.first
            index = skipWhitespace(json, keyResult.second)
            if (index >= json.length || json[index] != ':') break
            index = skipWhitespace(json, index + 1)
            val valueResult = readValue(json, index) ?: break
            result[key] = valueResult.first
            index = skipWhitespace(json, valueResult.second)
            if (index < json.length && json[index] == ',') index += 1
        }
        return result
    }

    private fun skipWhitespace(json: String, start: Int): Int {
        var index = start
        while (index < json.length && json[index].isWhitespace()) index += 1
        return index
    }

    private fun readString(json: String, start: Int): Pair<String, Int>? {
        if (start >= json.length || json[start] != '"') return null
        val value = StringBuilder()
        var index = start + 1
        while (index < json.length) {
            val character = json[index]
            when (character) {
                '"' -> return value.toString() to (index + 1)
                '\\' -> {
                    index += 1
                    if (index >= json.length) return null
                    when (val escaped = json[index]) {
                        '"', '\\', '/' -> value.append(escaped)
                        'b' -> value.append('\b')
                        'f' -> value.append('\u000C')
                        'n' -> value.append('\n')
                        'r' -> value.append('\r')
                        't' -> value.append('\t')
                        'u' -> {
                            if (index + 4 >= json.length) return null
                            val hex = json.substring(index + 1, index + 5)
                            val code = hex.toIntOrNull(16) ?: return null
                            value.append(code.toChar())
                            index += 4
                        }
                        else -> value.append(escaped)
                    }
                }
                else -> value.append(character)
            }
            index += 1
        }
        return null
    }

    private fun readValue(json: String, start: Int): Pair<String, Int>? {
        if (start >= json.length) return null
        if (json[start] == '"') return readString(json, start)
        var index = start
        while (index < json.length && json[index] != ',' && json[index] != '}' && !json[index].isWhitespace()) {
            index += 1
        }
        if (index == start) return null
        val raw = json.substring(start, index)
        return when (raw) {
            "null" -> "" to index
            else -> raw to index
        }
    }
}

data class EnvironmentSnapshot(
    val version: String,
    val commit: String,
    val platform: String,
    val architecture: String,
    val gpu: String,
    val graphicsBackend: String,
    val presentation: String,
    val configuration: String,
    val compiler: String,
    val cxxStandard: String,
    val cmake: String,
    val ndk: String,
    val latestExit: ExitInfo? = null,
)

private fun Map<String, String>.firstValue(vararg keys: String): String {
    for (key in keys) {
        val value = this[key]?.trim()
        if (!value.isNullOrEmpty()) return value
    }
    return ""
}

private fun String.ifBlankValue(fallback: String): String = if (isBlank()) fallback else this

fun environmentSnapshot(
    buildInfoJson: String,
    architectureFallback: String = "",
    gpu: String = "Not available",
    graphicsBackend: String = "SDL_GPU",
    presentation: String = "Not available",
    configurationFallback: String = "Not available",
    latestExit: ExitInfo? = null,
): EnvironmentSnapshot {
    val fields = FlatJson.parse(buildInfoJson)
    val version = fields.firstValue("version", "version_name").ifBlankValue("Unknown")
    val versionCode = fields.firstValue("version_code")
    val versionText = if (versionCode.isEmpty()) version else "$version ($versionCode)"
    val compilerName = fields.firstValue("compiler")
    val compilerVersion = fields.firstValue("compiler_version", "compiler_id")
    val compiler = when {
        compilerName.isNotEmpty() && compilerVersion.isNotEmpty() -> "$compilerName $compilerVersion"
        compilerName.isNotEmpty() -> compilerName
        compilerVersion.isNotEmpty() -> compilerVersion
        else -> "Unknown"
    }
    val rawCxxStandard = fields.firstValue("cxx_standard", "cpp_standard", "standard")
    val cxxStandard = if (rawCxxStandard.isNotEmpty() && rawCxxStandard.all { it.isDigit() }) {
        "C++$rawCxxStandard"
    } else {
        rawCxxStandard.ifBlankValue("Unknown")
    }
    return EnvironmentSnapshot(
        version = versionText,
        commit = fields.firstValue("commit", "git_commit", "revision").ifBlankValue("Unknown"),
        platform = fields.firstValue("platform", "os").ifBlankValue("Android"),
        architecture = fields.firstValue("architecture", "arch", "abi").ifBlankValue(architectureFallback.ifBlankValue("Unknown")),
        gpu = gpu.ifBlankValue("Not available"),
        graphicsBackend = graphicsBackend.ifBlankValue("SDL_GPU"),
        presentation = presentation.ifBlankValue("Not available"),
        configuration = fields.firstValue("configuration", "build_type").ifBlankValue(configurationFallback),
        compiler = compiler,
        cxxStandard = cxxStandard,
        cmake = fields.firstValue("cmake_version", "cmake").ifBlankValue("Unknown"),
        ndk = fields.firstValue("ndk_version", "ndk").ifBlankValue("Unknown"),
        latestExit = latestExit,
    )
}

fun EnvironmentSnapshot.toEnglishSummary(includeExit: Boolean = true): String = buildString {
    append("- Version: ").append(version).append('\n')
    append("- Commit: ").append(commit).append('\n')
    append("- Platform: ").append(platform).append('\n')
    append("- Architecture: ").append(architecture).append('\n')
    append("- GPU: ").append(gpu).append('\n')
    append("- Graphics Backend: ").append(graphicsBackend).append('\n')
    append("- Presentation: ").append(presentation).append('\n')
    append("- Configuration: ").append(configuration).append('\n')
    if (includeExit && latestExit != null) {
        append("- Last Exit: ").append(formatExitSummary(latestExit)).append('\n')
    }
    append("<details><summary>Build Information</summary>\n\n")
    append("- Compiler: ").append(compiler).append('\n')
    append("- C++ Standard: ").append(cxxStandard).append('\n')
    append("- CMake: ").append(cmake).append('\n')
    append("- NDK: ").append(ndk).append('\n')
    append("</details>")
}

object GithubFeedback {
    const val REPOSITORY_URL = "https://github.com/2468785842/krkr2"
    const val ISSUES_URL = "$REPOSITORY_URL/issues"
    const val RELEASES_URL = "$REPOSITORY_URL/releases"
    const val PRIVACY_WARNING = "Diagnostic reports are shared manually and are never uploaded automatically. Review the report before sharing: logs may contain local file paths, game text, or personal information. Do not include game assets, saves, account details, or other private data."

    data class IssueTarget(
        val titlePrefix: String,
        val template: String,
        val label: String,
        val headings: String,
    )

    val bug = IssueTarget("[Bug]", "bug_report.yml", "bug", "## Summary\n\n## Steps to reproduce\n\n1. \n2. \n3. \n\n## Expected behavior\n\n## Actual behavior")
    val compatibility = IssueTarget("[Compatibility]", "compatibility.yml", "compatibility", "## Game and engine details\n\n## What does not work\n\n## Steps to reproduce\n\n1. \n2. \n3. ")
    val crash = IssueTarget("[Crash]", "crash_report.yml", "crash", "## What happened\n\n## Steps to reproduce\n\n1. \n2. \n3. \n\n## Crash details\n\n")

    fun issueUrl(
        target: IssueTarget,
        summary: String,
        latestExit: ExitInfo? = null,
        templatePath: String = "https://github.com/2468785842/krkr2/blob/master/.github/ISSUE_TEMPLATE",
    ): String {
        val crashDetails = if (latestExit != null) {
            "\n\nLatest Android exit reason: ${formatExitSummary(latestExit)}"
        } else {
            "\n\nLatest Android exit reason: Not available"
        }
        val body = buildString {
            append(target.headings)
            if (target === crash) append(crashDetails)
            append("\n\n## Environment\n\n")
            append(summary)
            append("\n\n## Diagnostics\n\n")
            append("If useful, attach a diagnostic report exported from the app after reviewing it. ")
            append("Never include game assets, saves, or personal data. ")
            append("Template: ").append(templatePath).append('/').append(target.template)
        }
        return "$REPOSITORY_URL/issues/new?template=${encode(target.template)}" +
            "&title=${encode(target.titlePrefix + " ")}" +
            "&labels=${encode(target.label)}" +
            "&body=${encode(body)}"
    }

    fun issueBody(target: IssueTarget, summary: String, latestExit: ExitInfo? = null): String {
        val crashDetails = if (latestExit != null) "\n\nLatest Android exit reason: ${formatExitSummary(latestExit)}" else ""
        return buildString {
            append(target.headings)
            if (target === crash) append(crashDetails)
            append("\n\n## Environment\n\n").append(summary)
            append("\n\n## Diagnostics\n\n")
            append("Review exported diagnostics before sharing. Logs may contain local file paths, game text, or personal information. ")
            append("Never include game assets, saves, account details, or other private data.")
        }
    }

    private fun encode(value: String): String = URLEncoder.encode(value, "UTF-8").replace("+", "%20")
}

fun exitDetailsJson(info: ExitInfo?): String {
    if (info == null) return "{}"
    return buildString {
        append('{')
        append("\"reason\":").append(info.reason)
        append(",\"reason_label\":\"").append(jsonEscape(info.reasonLabel)).append('"')
        append(",\"status\":").append(info.status)
        append(",\"status_label\":\"").append(jsonEscape(info.statusLabel)).append('"')
        append(",\"timestamp_ms\":").append(info.timestamp)
        append(",\"timestamp\":\"").append(jsonEscape(formatExitTimestamp(info.timestamp))).append('"')
        if (!info.description.isNullOrBlank()) {
            append(",\"description\":\"").append(jsonEscape(info.description)).append('"')
        }
        if (!info.processName.isNullOrBlank()) {
            append(",\"process\":\"").append(jsonEscape(info.processName)).append('"')
        }
        append('}')
    }
}

fun diagnosticDetailsJson(info: ExitInfo?, manufacturer: String, model: String,
                          androidVersion: String, sdk: Int): String = buildString {
    append("{\"device\":{\"manufacturer\":\"").append(jsonEscape(manufacturer))
    append("\",\"model\":\"").append(jsonEscape(model))
    append("\",\"android_version\":\"").append(jsonEscape(androidVersion))
    append("\",\"sdk\":").append(sdk).append('}')
    if (info != null) append(",\"exit\":").append(exitDetailsJson(info))
    append('}')
}

private fun jsonEscape(value: String): String = buildString {
    for (character in value) {
        when (character) {
            '\\' -> append("\\\\")
            '"' -> append("\\\"")
            '\n' -> append("\\n")
            '\r' -> append("\\r")
            '\t' -> append("\\t")
            else -> if (character < ' ') append(String.format(Locale.US, "\\u%04x", character.code)) else append(character)
        }
    }
}
