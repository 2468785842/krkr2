package org.github.krkr2

import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import androidx.lifecycle.withResumed
import java.io.File

@Composable
private fun Choice(label: String, selected: Boolean, select: () -> Unit) {
    Row(Modifier.fillMaxWidth().selectable(selected, role = Role.RadioButton, onClick = select)
        .heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected, null)
        Text(label, Modifier.padding(start = 12.dp))
    }
}

@Composable
internal fun UpdateOptions(model: UpdateModel, dismiss: () -> Unit) {
    var preview by rememberSaveable { mutableStateOf(model.preview) }
    var custom by rememberSaveable { mutableStateOf(model.useProxy) }
    var prefix by rememberSaveable { mutableStateOf(model.proxy) }
    val valid = !custom || validProxy(prefix.trim())
    AlertDialog(
        onDismissRequest = dismiss,
        title = { Text(stringResource(R.string.update_options)) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                Text(stringResource(R.string.update_channel), color = MaterialTheme.colorScheme.primary)
                Choice(stringResource(R.string.update_stable), !preview) { preview = false }
                Choice(stringResource(R.string.update_preview), preview) { preview = true }
                Spacer(Modifier.height(12.dp))
                Text(stringResource(R.string.update_source), color = MaterialTheme.colorScheme.primary)
                Choice("GitHub", !custom) { custom = false }
                Choice(stringResource(R.string.update_proxy), custom) { custom = true }
                if (custom) OutlinedTextField(
                    value = prefix, onValueChange = { prefix = it }, singleLine = true,
                    placeholder = { Text("https://mirror.example/") },
                    supportingText = { Text(stringResource(R.string.update_proxy_hint)) },
                    isError = prefix.isNotBlank() && !valid,
                )
            }
        },
        confirmButton = {
            TextButton({
                model.configure(preview, custom, prefix.trim())
                dismiss()
            }, enabled = valid) { Text(stringResource(R.string.save)) }
        },
        dismissButton = { TextButton(dismiss) { Text(stringResource(android.R.string.cancel)) } },
    )
}

@Composable
internal fun UpdateDialog(activity: LauncherActivity, model: UpdateModel, state: UpdateState) {
    val ready = state as? UpdateState.Ready
    var allowed by remember(ready?.file) { mutableStateOf(activity.packageManager.canRequestPackageInstalls()) }
    fun install(apk: File) {
        try {
            check(apk.isFile)
            val uri = FileProvider.getUriForFile(activity, activity.packageName + ".updates", apk)
            activity.startActivity(Intent(Intent.ACTION_VIEW)
                .setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
        } catch (_: RuntimeException) {
            activity.showError(activity.getString(R.string.update_install_failed))
        }
    }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        allowed = activity.packageManager.canRequestPackageInstalls()
        if (allowed && ready != null) install(ready.file)
    }
    if (ready?.open == true) LaunchedEffect(ready) {
        activity.lifecycle.withResumed {
            model.markOpened(ready.file)
            if (allowed) install(ready.file)
        }
    }
    val message = when (state) {
        UpdateState.Checking -> stringResource(R.string.update_checking)
        is UpdateState.Available -> stringResource(R.string.update_available, state.release.version,
            state.release.abi, state.release.size / 1048576.0)
        is UpdateState.Downloading -> stringResource(R.string.update_downloading, state.percent)
        is UpdateState.Ready -> stringResource(if (allowed) R.string.update_ready else R.string.update_permission)
        is UpdateState.Message -> stringResource(state.text)
    }
    AlertDialog(
        onDismissRequest = model::dismiss,
        title = { Text(stringResource(R.string.check_updates)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(message)
                when (state) {
                    is UpdateState.Available -> if (state.release.notes.isNotBlank()) {
                        Text(stringResource(R.string.changelog), style = MaterialTheme.typography.titleSmall)
                        Text(state.release.notes, Modifier.heightIn(max = 280.dp)
                            .verticalScroll(rememberScrollState()), style = MaterialTheme.typography.bodySmall)
                    } else Unit
                    UpdateState.Checking -> LinearProgressIndicator(Modifier.fillMaxWidth())
                    is UpdateState.Downloading -> LinearProgressIndicator(
                        progress = { state.percent / 100f }, modifier = Modifier.fillMaxWidth())
                    else -> Unit
                }
            }
        },
        confirmButton = {
            when (state) {
                is UpdateState.Available -> TextButton({ model.download(state.release) }) {
                    Text(stringResource(R.string.update_download))
                }
                is UpdateState.Ready -> TextButton({
                    if (allowed) install(state.file)
                    else try {
                        permission.launch(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:${activity.packageName}")))
                    } catch (_: RuntimeException) {
                        activity.showError(activity.getString(R.string.update_install_failed))
                    }
                }) { Text(stringResource(if (allowed) R.string.update_install else R.string.storage_access_grant)) }
                else -> Unit
            }
        },
        dismissButton = {
            TextButton(model::dismiss) {
                Text(stringResource(if (state is UpdateState.Message) R.string.close else android.R.string.cancel))
            }
        },
    )
}
