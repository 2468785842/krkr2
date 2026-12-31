package org.github.krkr2

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModelProvider

@Composable
internal fun AboutScreen(activity: LauncherActivity, modifier: Modifier) {
    val version = remember { activity.environmentSnapshot().version }
    val updates = remember(activity) { ViewModelProvider(activity)[UpdateModel::class.java] }
    var configuring by rememberSaveable { mutableStateOf(false) }
    if (configuring) UpdateOptions(updates) { configuring = false }
    updates.state?.let { UpdateDialog(activity, updates, it) }
    Column(
        modifier.verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Text("KRKR2", style = MaterialTheme.typography.titleLarge)
        Text(
            version,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(Modifier.height(4.dp))
        SectionTitle(R.string.version_info)
        SectionCard {
            AboutAction(stringResource(R.string.build_information)) { activity.showBuildInfo() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.check_updates)) { updates.check() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            val channel = stringResource(if (updates.preview) R.string.update_preview else R.string.update_stable)
            val source = if (updates.useProxy) stringResource(R.string.update_proxy) else "GitHub"
            AboutAction(stringResource(R.string.update_options), "$channel · $source") { configuring = true }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.changelog)) { activity.openReleases() }
        }

        SectionTitle(R.string.diagnostics)
        SectionCard {
            AboutAction(stringResource(R.string.view_logs)) { activity.showLogs() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(
                label = stringResource(R.string.export_diagnostic_report),
                supporting = stringResource(R.string.diagnostic_privacy_short),
            ) { activity.exportDiagnostics() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.copy_environment)) { activity.copyEnvironmentInfo() }
        }

        SectionTitle(R.string.feedback)
        SectionCard {
            AboutAction(stringResource(R.string.report_bug)) { activity.openBugIssue() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.report_compatibility)) { activity.openCompatibilityIssue() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.report_crash)) { activity.openCrashIssue() }
            HorizontalDivider(color = MaterialTheme.colorScheme.surface)
            AboutAction(stringResource(R.string.github_issues)) { activity.openGithubIssues() }
        }
        Spacer(Modifier.height(12.dp))
    }
}

@Composable
private fun SectionTitle(label: Int) {
    Text(
        stringResource(label),
        Modifier.padding(12.dp, 10.dp, 12.dp, 0.dp),
        style = MaterialTheme.typography.titleSmall,
        color = MaterialTheme.colorScheme.primary,
    )
}

@Composable
private fun SectionCard(content: @Composable ColumnScope.() -> Unit) {
    Surface(shape = RoundedCornerShape(22.dp), color = MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.fillMaxWidth(), content = content)
    }
}

@Composable
private fun AboutAction(
    label: String,
    supporting: String? = null,
    onClick: () -> Unit,
) {
    Row(
        Modifier.fillMaxWidth().clickable(onClick = onClick).heightIn(min = 62.dp)
            .padding(horizontal = 18.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(label)
            if (!supporting.isNullOrBlank()) {
                Text(
                    supporting,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null)
    }
}
