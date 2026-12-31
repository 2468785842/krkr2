package org.github.krkr2

import java.io.File
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Add
import androidx.compose.runtime.livedata.observeAsState
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlin.math.roundToInt

// Engine language follows the app language instead of being edited here.
private val hiddenSettings = setOf("user_language")

internal data class Setting(val key: String, val allowed: String, val default: String) {
    val hint = when (key) {
        "default_font" -> R.string.hint_font
        else -> null
    }

    val presets: List<String>? = when (key) {
        "fps_limit" -> listOf("30", "60", "90", "120", "144", "240")
        "vcursor_scale" -> listOf("0.25", "0.5", "0.75", "1")
        "sr_sharpness" -> listOf("0", "0.25", "0.5", "0.75", "1")
        "fi_target" -> listOf("60")
        else -> if ('|' in allowed) allowed.split('|') else null
    }

    @Composable
    fun display(value: String): String = when {
        value.isEmpty() -> stringResource(R.string.empty_value)
        key == "memusage" -> when (value) {
            "unlimited" -> stringResource(R.string.memory_unlimited)
            "high" -> stringResource(R.string.memory_high)
            "medium" -> stringResource(R.string.memory_medium)
            "low" -> stringResource(R.string.memory_low)
            else -> value
        }
        key == "vcursor_scale" || key == "sr_sharpness" -> value.toFloatOrNull()
            ?.takeIf { it.isFinite() }
            ?.let { "${(it * 100).roundToInt()}%" } ?: value
        key == "sr_mode" -> when (value) {
            "off" -> stringResource(R.string.value_off)
            "fsr1" -> "FSR1"
            "lanczos" -> "Lanczos"
            else -> value
        }
        key == "fi_mode" -> when (value) {
            "off" -> stringResource(R.string.value_off)
            "blend" -> stringResource(R.string.value_blend)
            "flow" -> stringResource(R.string.value_flow)
            else -> value
        }
        key == "fi_target" -> if (value == "60") "60 Hz" else value
        else -> value
    }

    val group = when (key) {
        "show_fps", "fps_limit", "keep_screen_alive",
        "sr_mode", "sr_sharpness", "fi_mode", "fi_target" -> R.string.group_display
        "default_font", "force_default_font" -> R.string.group_font
        else -> R.string.group_advanced
    }
}

internal fun engineOptions(rows: Array<String>): List<Setting> = rows.mapNotNull {
    val fields = it.split('\t')
    if (fields.size < 4 || fields[0] in hiddenSettings) null
    else Setting(fields[0], fields[2], fields[3])
}

@Composable
internal fun SettingsScreen(activity: LauncherActivity, library: GameLibrary, modifier: Modifier,
                            game: File?, onOpenAbout: () -> Unit = {}) {
    val config = remember(game, if (game != null) activity.settingsRevision.intValue else 0) {
        runCatching { if (game == null) activity.settings else activity.settings.forGame(game.path) }
            .getOrNull()
    }
    if (config == null) {
        Text(stringResource(R.string.settings_invalid), modifier)
        return
    }
    val groups = remember {
        engineOptions(EngineSettings.schema()).groupBy { it.group }
    }
    Column(modifier.verticalScroll(rememberScrollState()).padding(16.dp)) {
        if (game == null) {
            ScanFolders(activity, library)
            AppOptions(activity)
        } else key(config) { GameOptions(activity, config, game) }
        key(config, config.independent) {
            for (group in listOf(R.string.group_display, R.string.group_font, R.string.group_advanced)) {
                val options = groups[group].orEmpty()
                if (options.isEmpty() && group != R.string.group_advanced) continue
                Text(stringResource(group), Modifier.padding(12.dp, 10.dp),
                    style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
                Surface(shape = RoundedCornerShape(22.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
                    Column {
                        options.forEachIndexed { index, option ->
                            if (index > 0) HorizontalDivider(color = MaterialTheme.colorScheme.surface)
                            SettingRow(config, option) { activity.saveSetting(config, option.key, it) }
                        }
                        if (group == R.string.group_advanced) {
                            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
                            SettingLine(stringResource(R.string.engine_arguments), { activity.editArguments(config) }) {
                                Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
                            }
                        }
                    }
                }
                Spacer(Modifier.height(12.dp))
            }
        }
        if (game == null) {
            Text(stringResource(R.string.about_feedback), Modifier.padding(12.dp, 10.dp),
                style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
            Surface(shape = RoundedCornerShape(22.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
                SettingLine(stringResource(R.string.about_feedback), onOpenAbout) {
                    Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
                }
            }
            Spacer(Modifier.height(12.dp))
        }
    }
}

@Composable
private fun SettingLine(label: String, click: () -> Unit, note: String? = null, trailing: @Composable () -> Unit) {
    Row(Modifier.fillMaxWidth().clickable(onClick = click).heightIn(min = 62.dp)
        .padding(horizontal = 18.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(label)
            if (note != null) Text(note, style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        trailing()
    }
}

@Composable
internal fun SettingRow(config: LauncherSettings, option: Setting, note: String? = null,
                        onSave: (String) -> Boolean) {
    val context = LocalContext.current
    val id = context.resources.getIdentifier("setting_${option.key}", "string", context.packageName)
    val label = if (id == 0) option.key else stringResource(id)
    var value by remember { mutableStateOf(config.read("setting_" + option.key, option.default)) }
    var choosing by remember { mutableStateOf(false) }
    fun save(next: String): Boolean {
        if (next == value) return true
        if (!onSave(next)) return false
        value = next
        return true
    }
    val toggle = option.allowed == "bool" || option.allowed == "0|1"
    val checked = value == "1" || value == "true"
    val presets = option.presets
    SettingLine(label, {
        when {
            toggle -> save(if (checked) "0" else "1")
            else -> choosing = true
        }
    }, note) {
        if (toggle) Switch(checked, null)
        else {
            Text(option.display(value),
                Modifier.widthIn(max = 140.dp), maxLines = 1, overflow = TextOverflow.Ellipsis,
                color = MaterialTheme.colorScheme.primary)
            Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
        }
    }
    if (choosing && presets == null) {
        var text by remember { mutableStateOf(value) }
        AlertDialog(
            onDismissRequest = { choosing = false },
            title = { Text(label) },
            text = {
                OutlinedTextField(text, { text = it }, singleLine = true, supportingText = {
                    Text(option.hint?.let { stringResource(it) } ?: option.allowed)
                })
            },
            confirmButton = { TextButton({ if (save(text)) choosing = false }) { Text(stringResource(R.string.save)) } },
            dismissButton = { TextButton({ choosing = false }) { Text(stringResource(android.R.string.cancel)) } },
        )
    }
    if (choosing && presets != null) AlertDialog(
        onDismissRequest = { choosing = false },
        title = { Text(label) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                val choices = when {
                    value in presets -> presets
                    value.isEmpty() -> presets
                    else -> presets + value
                }
                for (choice in choices) {
                    SettingLine(option.display(choice), { if (save(choice)) choosing = false }) {
                        RadioButton(choice == value, null)
                    }
                }
            }
        },
        confirmButton = {
            TextButton({ choosing = false }) { Text(stringResource(android.R.string.cancel)) }
        }
    )
}

@Composable
private fun AppOptions(activity: LauncherActivity) {
    var language by remember(LocalConfiguration.current) { mutableStateOf(activity.appLanguage()) }
    var theme by remember { mutableStateOf(activity.appTheme()) }
    var choosingLanguage by remember { mutableStateOf(false) }
    var choosingTheme by remember { mutableStateOf(false) }
    val languageOptions = listOf(
        "" to stringResource(R.string.follow_system),
        "en" to stringResource(R.string.language_english),
        "zh-CN" to stringResource(R.string.language_chinese),
        "ja" to stringResource(R.string.language_japanese),
        "ko" to stringResource(R.string.language_korean),
    )
    val themeOptions = listOf(
        "" to stringResource(R.string.follow_system),
        "light" to stringResource(R.string.theme_light),
        "dark" to stringResource(R.string.theme_dark),
    )
    fun label(options: List<Pair<String, String>>, value: String) =
        options.firstOrNull { it.first == value }?.second ?: options.first().second
    Text(stringResource(R.string.group_app), Modifier.padding(12.dp, 10.dp),
        style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
    Surface(shape = RoundedCornerShape(22.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
        Column {
            SettingLine(stringResource(R.string.app_language), { choosingLanguage = true }) {
                Text(label(languageOptions, language), Modifier.widthIn(max = 160.dp), maxLines = 1,
                    overflow = TextOverflow.Ellipsis, color = MaterialTheme.colorScheme.primary)
                Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
            }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            SettingLine(stringResource(R.string.app_theme), { choosingTheme = true }) {
                Text(label(themeOptions, theme), Modifier.widthIn(max = 140.dp), maxLines = 1,
                    overflow = TextOverflow.Ellipsis, color = MaterialTheme.colorScheme.primary)
                Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
            }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            val updates = activity.updates
            SettingLine(stringResource(R.string.update_auto_check),
                { updates.setAutomaticChecksEnabled(!updates.automaticChecks) },
                stringResource(R.string.update_auto_check_hint)) {
                Switch(updates.automaticChecks, null)
            }
        }
    }
    if (choosingLanguage) AlertDialog(
        onDismissRequest = { choosingLanguage = false },
        title = { Text(stringResource(R.string.app_language)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                for ((value, name) in languageOptions) {
                    SettingLine(name, {
                        language = value
                        choosingLanguage = false
                        activity.setAppLanguage(value)
                    }) { RadioButton(value == language, null) }
                }
            }
        },
        confirmButton = {
            TextButton({ choosingLanguage = false }) { Text(stringResource(android.R.string.cancel)) }
        }
    )
    if (choosingTheme) AlertDialog(
        onDismissRequest = { choosingTheme = false },
        title = { Text(stringResource(R.string.app_theme)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                for ((value, name) in themeOptions) {
                    SettingLine(name, {
                        theme = value
                        choosingTheme = false
                        activity.setAppTheme(value)
                    }) { RadioButton(value == theme, null) }
                }
            }
        },
        confirmButton = {
            TextButton({ choosingTheme = false }) { Text(stringResource(android.R.string.cancel)) }
        }
    )
    Spacer(Modifier.height(12.dp))
}

@Composable
private fun ScanFolders(activity: LauncherActivity, library: GameLibrary) {
    val snapshot by library.index().observeAsState()
    val folders = remember(snapshot) { snapshot?.folders.orEmpty() }
    val busy by library.busy().observeAsState(false)
    val found by library.found().observeAsState(0)
    Text(stringResource(R.string.scan_paths), Modifier.padding(12.dp, 10.dp),
        style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
    Surface(shape = RoundedCornerShape(22.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.fillMaxWidth()) {
            for (path in folders) {
                val name = File(path).name.ifEmpty { path }
                Row(Modifier.padding(start = 18.dp, end = 6.dp),
                    verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f).padding(vertical = 12.dp)) {
                        Text(name, style = MaterialTheme.typography.titleMedium)
                        if (path != name) Text(path, style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    IconButton({ library.removeFolder(path) }, enabled = !busy) {
                        Icon(Icons.Default.Delete, stringResource(R.string.remove_folder),
                            Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
                HorizontalDivider(Modifier.padding(horizontal = 18.dp), color = MaterialTheme.colorScheme.surface)
            }
            TextButton(activity::addScanPath, Modifier.padding(horizontal = 6.dp), enabled = snapshot != null && !busy) {
                Icon(Icons.Default.Add, null, Modifier.size(20.dp))
                Spacer(Modifier.width(8.dp))
                Text(stringResource(R.string.add_scan_path))
            }
            if (busy) Text(stringResource(R.string.importing, found), Modifier.padding(16.dp, 8.dp))
        }
    }
    Spacer(Modifier.height(12.dp))
}

@Composable
private fun GameOptions(activity: LauncherActivity, config: LauncherSettings, game: File) {
    var choosing by remember { mutableStateOf(false) }
    var selected by remember(config.independent) { mutableStateOf(config.read("launchFile", "")) }
    Text(stringResource(if (config.independent) R.string.independent else R.string.follow_global),
        color = MaterialTheme.colorScheme.primary)
    if (config.independent) TextButton({
        try {
            config.reset()
        } catch (failure: Exception) {
            activity.showError(failure.message)
        }
    }) { Text(stringResource(R.string.reset_game)) }
    SettingLine(stringResource(R.string.launch_file), { choosing = true }) {
        Text(selected.ifEmpty { stringResource(R.string.empty_value) },
            Modifier.widthIn(max = 160.dp), maxLines = 1, overflow = TextOverflow.Ellipsis)
        Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
    }
    if (choosing) {
        val choices = remember(game) {
            listOf("") + game.listFiles().orEmpty().filter {
                it.isFile && it.extension.lowercase() in setOf("xp3", "xp", "tjs")
            }.map { it.name }.sorted()
        }
        AlertDialog(onDismissRequest = { choosing = false },
            title = { Text(stringResource(R.string.launch_file)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    for (name in choices) {
                        SettingLine(name.ifEmpty { stringResource(R.string.empty_value) }, {
                            if (selected == name || activity.saveOption(config, "launchFile", name)) {
                                selected = name
                                choosing = false
                            }
                        }) { RadioButton(selected == name, null) }
                    }
                }
            },
            confirmButton = {
                TextButton({ choosing = false }) { Text(stringResource(android.R.string.cancel)) }
            })
    }
}
