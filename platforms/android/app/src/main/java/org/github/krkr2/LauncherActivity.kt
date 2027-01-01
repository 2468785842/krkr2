package org.github.krkr2

import android.Manifest
import android.app.LocaleManager
import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.LocaleList
import android.os.storage.StorageManager
import android.provider.Settings
import android.text.InputType
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.core.view.WindowCompat
import androidx.lifecycle.MutableLiveData
import androidx.lifecycle.ViewModelProvider
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.android.material.snackbar.Snackbar
import com.google.android.material.textfield.TextInputEditText
import com.google.android.material.textfield.TextInputLayout
import java.io.File
import java.io.FileInputStream
import java.io.IOException
import java.nio.file.Files
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class LauncherActivity : AppCompatActivity() {
    private var library: GameLibrary? = null
    lateinit var settings: LauncherSettings
    // AppCompat can update Resources in place without dispatching the change
    // to the Compose view on API 32 and below. Publish a distinct snapshot.
    internal val launcherConfiguration = mutableStateOf(Configuration())
    internal val settingsRevision = mutableIntStateOf(0)
    internal val updates by lazy { ViewModelProvider(this)[UpdateModel::class.java] }

    private var pendingStorageAction: (() -> Unit)? = null
    private var storageDialog: AlertDialog? = null
    private var folderDialog: AlertDialog? = null

    private val legacyPermissionLauncher: ActivityResultLauncher<Array<String>> =
        registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
            if (hasStorageAccess(this)) {
                val action = pendingStorageAction
                pendingStorageAction = null
                action?.invoke()
            } else {
                pendingStorageAction = null
            }
        }

    private var pendingDiagnosticsJson = "{}"
    private var pendingDiagnosticsDirectory = ""
    private var exportingDiagnostics = false

    private val diagnosticsSaver: ActivityResultLauncher<String> =
        registerForActivityResult(ActivityResultContracts.CreateDocument("application/zip")) { uri ->
            if (uri != null) {
                writeDiagnostics(uri)
            } else {
                pendingDiagnosticsDirectory = ""
                pendingDiagnosticsJson = "{}"
            }
        }

    private var launching = false
    val recent: MutableLiveData<String> = MutableLiveData()

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        // Let Compose draw behind the system bars. NavigationBar/Scaffold
        // supply their own safe insets rather than a second solid system strip.
        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.statusBarColor = Color.TRANSPARENT
        window.navigationBarColor = Color.TRANSPARENT
        if (Build.VERSION.SDK_INT >= 29) {
            window.isNavigationBarContrastEnforced = false
            window.isStatusBarContrastEnforced = false
        }
        pendingDiagnosticsDirectory = state?.getString("diagnosticDirectory").orEmpty()
        pendingDiagnosticsJson = state?.getString("diagnosticJson") ?: "{}"
        try {
            settings = LauncherSettings(
                File(filesDir, "settings.json"),
                getPreferences(MODE_PRIVATE).all
            )
        } catch (failure: Exception) {
            MaterialAlertDialogBuilder(this).setTitle(R.string.error)
                .setMessage(R.string.settings_invalid)
                .setPositiveButton(R.string.ok) { _, _ -> finish() }
                .setOnCancelListener { finish() }
                .show()
            return
        }
        val library = ViewModelProvider(this)[GameLibrary::class.java]
        this.library = library
        recent.value = getPreferences(MODE_PRIVATE).getString("recentPath", null)
        launcherConfiguration.value = Configuration(resources.configuration)
        installLibrary(this, library)
        library.error().observe(this) { error ->
            if (error != null) {
                library.clearError()
                showError(error)
            }
        }
        if (state == null && !hasStorageAccess(this)) {
            showStorageAccessDialog()
        }
    }

    override fun onResume() {
        super.onResume()
        // The independent :game process can replace or delete a game config.
        settingsRevision.intValue++
        launching = false
        if (::settings.isInitialized) updates.checkAutomatically()
        if (pendingStorageAction != null && hasStorageAccess(this)) {
            val action = pendingStorageAction
            pendingStorageAction = null
            action?.invoke()
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        launcherConfiguration.value = Configuration(resources.configuration)
        // API 33+ also permits language changes from Android Settings.
        // Preserve the launcher and its Compose state across locale changes,
        // and mirror the selection (including system default) for :game.
        if (Build.VERSION.SDK_INT >= 33) {
            appPreferences().edit().putString(KrkrApplication.KEY_LANGUAGE, appLanguage()).apply()
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        outState.putString("diagnosticDirectory", pendingDiagnosticsDirectory)
        outState.putString("diagnosticJson", pendingDiagnosticsJson)
        super.onSaveInstanceState(outState)
    }

    override fun onDestroy() {
        storageDialog?.dismiss()
        folderDialog?.dismiss()
        super.onDestroy()
    }

    fun addScanPath() {
        if (!hasStorageAccess(this)) {
            requestStorageAccess { chooseFolder() }
            return
        }
        chooseFolder()
    }

    fun refreshFolder(path: String) {
        if (!hasStorageAccess(this)) {
            requestStorageAccess { library?.refreshFolder(path) }
            return
        }
        library?.refreshFolder(path)
    }

    private fun requestStorageAccess(onGranted: () -> Unit) {
        if (hasStorageAccess(this)) {
            onGranted()
            return
        }
        pendingStorageAction = onGranted
        showStorageAccessDialog()
    }

    private fun showStorageAccessDialog() {
        if (storageDialog?.isShowing == true) return
        storageDialog = MaterialAlertDialogBuilder(this)
            .setTitle(R.string.storage_access_title)
            .setMessage(R.string.storage_access_message)
            .setNegativeButton(android.R.string.cancel) { _, _ -> pendingStorageAction = null }
            .setPositiveButton(R.string.storage_access_grant) { _, _ -> openStorageAccessSettings() }
            .setOnCancelListener { pendingStorageAction = null }
            .show()
    }

    private fun openStorageAccessSettings() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                startActivity(
                    Intent(
                        Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:$packageName")
                    )
                )
            } catch (_: ActivityNotFoundException) {
                try {
                    startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION))
                } catch (_: ActivityNotFoundException) {
                    startActivity(
                        Intent(
                            Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                            Uri.parse("package:$packageName")
                        )
                    )
                }
            }
        } else {
            legacyPermissionLauncher.launch(
                arrayOf(
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE
                )
            )
        }
    }

    private fun chooseFolder() {
        val roots = storageRoots()
        if (roots.isEmpty()) {
            showError(getString(R.string.scan_denied))
            return
        }
        if (roots.size == 1) {
            showFolderBrowser(roots[0], roots[0])
        } else {
            showStorageRootPicker(roots)
        }
    }

    private fun storageRoots(): List<File> {
        val candidates = LinkedHashSet<File>()
        Environment.getExternalStorageDirectory()?.let { candidates.add(it) }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            val manager = getSystemService(StorageManager::class.java)
            manager?.storageVolumes?.forEach { volume ->
                volume.directory?.let { candidates.add(it) }
            }
        } else {
            getExternalFilesDirs(null).filterNotNull().forEach { dir ->
                val path = dir.absolutePath
                val cut = path.indexOf("/Android/")
                if (cut > 0) candidates.add(File(path.substring(0, cut)))
            }
        }
        if (candidates.isEmpty()) {
            File("/storage").listFiles()?.filter { it.isDirectory && it.canRead() }
                ?.forEach(candidates::add)
        }
        val roots = ArrayList<File>()
        val seen = HashSet<String>()
        for (candidate in candidates) {
            if (!candidate.isDirectory || !candidate.canRead()) continue
            val key = runCatching { candidate.canonicalPath }.getOrDefault(candidate.absolutePath)
            if (seen.add(key)) roots.add(candidate)
        }
        return roots
    }

    private fun showStorageRootPicker(roots: List<File>) {
        val layout = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(12), dp(20), 0)
        }
        layout.addView(
            ListView(this).apply {
                adapter = ArrayAdapter(
                    this@LauncherActivity, android.R.layout.simple_list_item_1,
                    roots.map { it.absolutePath }
                )
                setOnItemClickListener { _, _, position, _ ->
                    showFolderBrowser(roots[position], roots[position])
                }
            },
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(320))
        )
        folderDialog?.dismiss()
        folderDialog = MaterialAlertDialogBuilder(this)
            .setTitle(R.string.choose_storage)
            .setView(layout)
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun showFolderBrowser(root: File, current: File) {
        val children = current.listFiles()
            ?.filter {
                it.isDirectory && !Files.isSymbolicLink(it.toPath()) && !it.name.startsWith(".")
            }
            ?.sortedWith(compareBy({ it.name.lowercase(Locale.ROOT) }, { it.name }))
            .orEmpty()
        val layout = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(12), dp(20), 0)
            addView(TextView(this@LauncherActivity).apply {
                text = current.absolutePath
                setTextIsSelectable(true)
                textSize = 14f
            })
            addView(
                ListView(this@LauncherActivity).apply {
                    adapter = ArrayAdapter(
                        this@LauncherActivity, android.R.layout.simple_list_item_1,
                        children.map { it.name }
                    )
                    setOnItemClickListener { _, _, position, _ ->
                        showFolderBrowser(root, children[position])
                    }
                },
                LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(320))
            )
        }
        val builder = MaterialAlertDialogBuilder(this)
            .setTitle(R.string.choose_scan_folder)
            .setView(layout)
            .setPositiveButton(R.string.select_folder) { _, _ ->
                library?.addScanPath(current.absolutePath)
            }
            .setNegativeButton(android.R.string.cancel, null)
        if (normalizeFolderPath(current.path) != normalizeFolderPath(root.path)) {
            val parent = current.parentFile
            if (parent != null) {
                builder.setNeutralButton(R.string.parent_folder) { _, _ ->
                    showFolderBrowser(root, parent)
                }
            }
        }
        folderDialog?.dismiss()
        folderDialog = builder.show()
    }

    private fun appPreferences() = getSharedPreferences(KrkrApplication.PREFS, MODE_PRIVATE)

    fun appLanguage(): String {
        if (Build.VERSION.SDK_INT >= 33) {
            try {
                val manager = getSystemService(LocaleManager::class.java)
                val locales: LocaleList? = manager?.applicationLocales
                if (locales != null) {
                    return if (locales.isEmpty) "" else AppAppearance.canonicalLanguage(locales[0].toLanguageTag())
                }
            } catch (_: RuntimeException) {
            }
        }
        return AppAppearance.savedLanguage(this)
    }

    fun setAppLanguage(tag: String?) {
        val language = AppAppearance.canonicalLanguage(tag)
        if (language == appLanguage()) return
        appPreferences().edit().putString(KrkrApplication.KEY_LANGUAGE, language).apply()
        KrkrApplication.applyLanguage(language)
    }

    fun appTheme(): String = AppAppearance.savedTheme(this)

    fun setAppTheme(theme: String?) {
        val value = if ("light" == theme || "dark" == theme) theme ?: "" else ""
        appPreferences().edit().putString(KrkrApplication.KEY_THEME, value).apply()
        KrkrApplication.applyTheme(value)
    }

    private fun engineLanguage(): String {
        val selected = appLanguage()
        val locale = if (selected.isNotEmpty()) {
            Locale.forLanguageTag(selected)
        } else {
            resources.configuration.locales[0]
        }
        val language = locale.language.lowercase(Locale.ROOT)
        if (language.isEmpty()) {
            return ""
        }
        // The core embeds en_us, zh_cn, ja_jp and ko_kr tables; keep the region
        // canonical so zh-TW/zh-HK system locales still use the zh_cn table.
        return when (language) {
            "zh" -> "zh_cn"
            "en" -> "en_us"
            "ja" -> "ja_jp"
            "ko" -> "ko_kr"
            else -> {
                val country = locale.country.lowercase(Locale.ROOT)
                if (country.isEmpty()) language else "${language}_$country"
            }
        }
    }

    fun play(path: String, detectedEntry: String, title: String?): Boolean {
        if (launching) {
            return false
        }
        if (!hasStorageAccess(this)) {
            requestStorageAccess { }
            return false
        }
        if (!File(path).isDirectory) {
            showError(getString(R.string.cannot_open, File(path).name))
            return false
        }
        val logDirectory = gameLogDirectory(path)
        // Track failed launch attempts too; do not change the recent-played UI.
        getPreferences(MODE_PRIVATE).edit()
            .putString("diagnosticGamePath", path)
            .putLong("diagnosticLaunchTime", System.currentTimeMillis())
            .apply()
        try {
            val config = settings.forGame(path)
            var entry = config.read("launchFile", "")
            if (entry.isEmpty()) entry = detectedEntry
            var target = path
            if (entry.isNotEmpty()) {
                val selected = File(path, entry)
                if (!GameLibrary.validName(entry) || !selected.isFile) {
                    appendLauncherLog(logDirectory, "Invalid game entry: $entry")
                    showError(getString(R.string.cannot_open, entry))
                    return false
                }
                target = selected.absolutePath
            }
            val arguments = arrayListOf("--game", target, "--log-dir", logDirectory.absolutePath)
            val script = entry.lowercase(Locale.ROOT).endsWith(".tjs")
            arguments.addAll(buildArguments(config, if (script) entry else ""))
            val argv = arguments.toTypedArray()
            try {
                EngineSettings.checkLaunch(argv)
            } catch (failure: LinkageError) {
                appendLauncherLog(logDirectory, "Native launcher unavailable: ${failure.message}")
                showError(failure.message)
                return false
            }
            launching = true
            val intent = Intent(this, GameActivity::class.java)
                .putExtra(GameActivity.EXTRA_GAME_PATH, path)
                .putExtra(GameActivity.EXTRA_ARGUMENTS, argv)
                .putExtra(GameActivity.EXTRA_TITLE, title ?: "")
                .putExtra(GameActivity.EXTRA_LOG_DIR, logDirectory.absolutePath)
            startActivity(intent)
            getPreferences(MODE_PRIVATE).edit().putString("recentPath", path).apply()
            recent.value = path
            return true
        } catch (failure: Exception) {
            launching = false
            appendLauncherLog(logDirectory, "Launch failed: ${failure.message}")
            showError(failure.message)
            return false
        }
    }

    private fun buildArguments(config: LauncherSettings, script: String): List<String> {
        val arguments = ArrayList<String>()
        for (row in EngineSettings.schema()) {
            val fields = row.split('\t')
            if (fields.size < 4) {
                continue
            }
            // Engine language follows the app language.
            if (fields[0] == "user_language") {
                continue
            }
            val value = config.read(SETTING_PREFIX + fields[0], fields[3])
            if (fields[2] == "bool") {
                if (value == "true" || value == "1") {
                    arguments.add(fields[1])
                }
            } else {
                arguments.add(fields[1])
                arguments.add(value)
            }
        }
        val language = engineLanguage()
        if (language.isNotEmpty()) {
            arguments.add("--user-language")
            arguments.add(language)
        }
        val extra = engineArguments(config.read(ARGUMENTS, "")).toMutableList()
        // Keep the launcher-managed log location and early startup record.
        extra.removeAll {
            it.substringBefore('=') in setOf("-log-dir", "--log-dir", "-forcelog", "--forcelog")
        }
        if (script.isNotEmpty()) {
            extra.removeAll { it.startsWith("-startup=") }
            extra.add("-startup=$script")
        }
        arguments.addAll(extra)
        return arguments
    }

    fun saveSetting(config: LauncherSettings, key: String, value: String): Boolean {
        return saveOption(config, SETTING_PREFIX + key, value)
    }

    fun saveOption(config: LauncherSettings, key: String, value: String): Boolean {
        try {
            config.save(key, value)
        } catch (failure: Exception) {
            showError(failure.message)
            return false
        }
        Snackbar.make(findViewById(android.R.id.content), R.string.saved, Snackbar.LENGTH_SHORT).show()
        return true
    }

    fun editArguments(config: LauncherSettings) {
        editText(
            getString(R.string.engine_arguments), getString(R.string.engine_arguments_hint),
            config.read(ARGUMENTS, ""), true
        ) { value ->
            try {
                EngineSettings.checkLaunch(engineArguments(value).toTypedArray())
                saveOption(config, ARGUMENTS, value)
            } catch (failure: RuntimeException) {
                showError(failure.message)
                false
            }
        }
    }

    fun interface SaveText {
        fun save(value: String): Boolean
    }

    fun editText(
        title: String, description: String, value: String,
        multiline: Boolean, save: SaveText,
    ) {
        val input = field(0, value, multiline)
        val dialog = MaterialAlertDialogBuilder(this).setTitle(title).setMessage(description)
            .setView(padded(input))
            .setNegativeButton(android.R.string.cancel, null)
            .setPositiveButton(R.string.save, null).show()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE)
            .setOnClickListener {
                if (save.save(input.editText?.text?.toString() ?: "")) {
                    dialog.dismiss()
                }
            }
    }

    private fun field(hint: Int, value: String, multiline: Boolean): TextInputLayout {
        val layout = TextInputLayout(this)
        val edit = TextInputEditText(layout.context)
        edit.inputType = InputType.TYPE_CLASS_TEXT or (
            if (multiline) InputType.TYPE_TEXT_FLAG_MULTI_LINE else InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            )
        if (!multiline) {
            edit.isSingleLine = true
        }
        edit.setText(value)
        layout.addView(edit)
        if (hint != 0) {
            layout.hint = getString(hint)
        }
        return layout
    }

    private fun padded(view: View): View {
        val wrapper = LinearLayout(this)
        wrapper.setPadding(dp(24), dp(12), dp(24), 0)
        wrapper.addView(
            view,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)
        )
        return wrapper
    }

    private fun dp(value: Int): Int {
        return Math.round(value * resources.displayMetrics.density)
    }

    fun showError(error: String?) {
        MaterialAlertDialogBuilder(this).setTitle(R.string.error).setMessage(error)
            .setPositiveButton(R.string.ok, null).show()
    }

    fun environmentSnapshot(): EnvironmentSnapshot {
        val json = try {
            EngineSettings.nativeGetBuildInfo() ?: "{}"
        } catch (failure: RuntimeException) {
            "{}"
        } catch (failure: LinkageError) {
            "{}"
        }
        val architecture = if (Build.SUPPORTED_ABIS.isNotEmpty()) Build.SUPPORTED_ABIS[0] else ""
        val exit = AndroidExitDiagnostics.latestGameExit(this, ":game")
        return org.github.krkr2.environmentSnapshot(
            json, architecture, "Not probed", "SDL_GPU", "SDL3", "Release", exit
        )
    }

    fun environmentSummary(): String {
        return environmentSnapshot().toEnglishSummary(true)
    }

    fun showBuildInfo() {
        showTextDialog(getString(R.string.build_information), environmentSummary())
    }

    private fun diagnosticDirectory(): File? {
        val prefs = getPreferences(MODE_PRIVATE)
        return latestDiagnosticDirectory(
            prefs.getString("diagnosticGamePath", null) ?: prefs.getString("recentPath", null)
        )
    }

    fun showLogs() {
        val directory = diagnosticDirectory()
        val preview = directory?.let { loadLogPreviewFromDirectory(it, 32768) }
        if (preview == null) {
            showTextDialog(getString(R.string.view_logs), getString(R.string.no_logs))
            return
        }
        showTextDialog(
            getString(R.string.view_logs) + " - " + preview.fileName,
            File(requireNotNull(directory), preview.fileName).absolutePath + "\n\n" + preview.content
        )
    }

    fun copyEnvironmentInfo() {
        val clipboard = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        if (clipboard == null) {
            return
        }
        clipboard.setPrimaryClip(
            ClipData.newPlainText(getString(R.string.environment_information), environmentSummary())
        )
        Toast.makeText(this, R.string.copy_environment_done, Toast.LENGTH_LONG).show()
    }

    fun exportDiagnostics() {
        MaterialAlertDialogBuilder(this)
            .setTitle(R.string.export_diagnostic_report)
            .setMessage(R.string.diagnostic_privacy_warning)
            .setNegativeButton(android.R.string.cancel, null)
            .setPositiveButton(R.string.export) { _, _ -> beginDiagnosticsExport() }
            .show()
    }

    private fun beginDiagnosticsExport() {
        if (exportingDiagnostics) return
        // Pin the selected session across the document picker and Activity recreation.
        val directory = diagnosticDirectory()
        pendingDiagnosticsDirectory = directory?.absolutePath.orEmpty()
        val exit = exitForDiagnosticLaunch(
            getPreferences(MODE_PRIVATE).getLong("diagnosticLaunchTime", 0L),
            AndroidExitDiagnostics.latestGameExit(this, ":game")
        )
        pendingDiagnosticsJson = diagnosticDetailsJson(
            exit, Build.MANUFACTURER, Build.MODEL, Build.VERSION.RELEASE, Build.VERSION.SDK_INT
        )
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
        diagnosticsSaver.launch("krkr2-diagnostics-$stamp.zip")
    }

    private fun writeDiagnostics(destination: Uri) {
        if (exportingDiagnostics) return
        exportingDiagnostics = true
        val directory = pendingDiagnosticsDirectory
        val details = pendingDiagnosticsJson
        pendingDiagnosticsDirectory = ""
        pendingDiagnosticsJson = "{}"
        fun fail(failure: Throwable) {
            val reason = failure.message?.takeIf { it.isNotEmpty() } ?: failure.javaClass.simpleName
            runOnUiThread { showError(getString(R.string.diagnostics_export_failed, reason)) }
        }
        Thread({
            var temporaryDirectory: File? = null
            try {
                val staging = Files.createTempDirectory(cacheDir.toPath(), "diagnostics-export-").toFile()
                temporaryDirectory = staging
                val temporary = File(staging, "diagnostics.zip")
                EngineSettings.nativeExportDiagnostics(directory, temporary.absolutePath, details)
                FileInputStream(temporary).use { input ->
                    val output = contentResolver.openOutputStream(destination, "wt")
                        ?: throw IOException("Unable to open destination")
                    output.use { out -> input.copyTo(out) }
                }
                runOnUiThread {
                    Toast.makeText(this, R.string.diagnostics_exported, Toast.LENGTH_LONG).show()
                }
            } catch (failure: Exception) {
                fail(failure)
            } catch (failure: LinkageError) {
                fail(failure)
            } finally {
                temporaryDirectory?.deleteRecursively()
                runOnUiThread { exportingDiagnostics = false }
            }
        }, "diagnostics-export").start()
    }

    fun openBugIssue() {
        openIssue(GithubFeedback.bug)
    }

    fun openCompatibilityIssue() {
        openIssue(GithubFeedback.compatibility)
    }

    fun openCrashIssue() {
        openIssue(GithubFeedback.crash)
    }

    private fun openIssue(target: GithubFeedback.IssueTarget) {
        val exit = AndroidExitDiagnostics.latestGameExit(this, ":game")
        val url = GithubFeedback.issueUrl(
            target, environmentSummary(), exit,
            "https://github.com/2468785842/krkr2/blob/master/.github/ISSUE_TEMPLATE"
        )
        openUrl(url)
    }

    fun openGithubIssues() {
        openUrl(GithubFeedback.ISSUES_URL)
    }

    fun openReleases() {
        openUrl(GithubFeedback.RELEASES_URL)
    }

    private fun openUrl(url: String) {
        try {
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
        } catch (failure: ActivityNotFoundException) {
            showError(getString(R.string.open_link_failed))
        }
    }

    private fun showTextDialog(title: String, message: String) {
        val text = TextView(this)
        text.text = message
        text.setTextIsSelectable(true)
        text.typeface = Typeface.MONOSPACE
        val padding = Math.round(20 * resources.displayMetrics.density)
        text.setPadding(padding, padding, padding, padding)
        val scroll = ScrollView(this)
        scroll.addView(text)
        MaterialAlertDialogBuilder(this)
            .setTitle(title)
            .setView(scroll)
            .setPositiveButton(R.string.ok, null)
            .show()
    }

    companion object {
        private const val ARGUMENTS = "engineArguments"
        private const val SETTING_PREFIX = "setting_"

        private fun engineArguments(text: String): List<String> {
            val arguments = ArrayList<String>()
            arguments.add("--")
            for (line in text.split(Regex("\\r?\\n"))) {
                if (line.trim().isNotEmpty()) {
                    arguments.add(line)
                }
            }
            return arguments
        }
    }
}
