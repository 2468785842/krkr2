package org.github.krkr2;

import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.appcompat.app.AppCompatActivity;
import androidx.lifecycle.MutableLiveData;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.snackbar.Snackbar;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.Locale;
import java.util.Arrays;
import java.util.List;

public final class LauncherActivity extends AppCompatActivity {
    private static final String ARGUMENTS = "engineArguments";
    private static final String SETTING_PREFIX = "setting_";

    private GameLibrary library;
    LauncherSettings settings;

    private final ActivityResultLauncher<android.net.Uri> folderPicker =
            registerForActivityResult(new ActivityResultContracts.OpenDocumentTree(), uri -> {
                if (uri != null) {
                    library.addScanPath(uri);
                }
            });

    private String pendingDiagnosticsJson = "{}";

    private final ActivityResultLauncher<String> diagnosticsSaver =
            registerForActivityResult(new ActivityResultContracts.CreateDocument("application/zip"), uri -> {
                if (uri != null) {
                    writeDiagnostics(uri);
                }
            });

    private boolean launching;
    final MutableLiveData<String> recent = new MutableLiveData<>();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        try {
            settings = new LauncherSettings(new File(getFilesDir(), "settings.json"),
                    getPreferences(MODE_PRIVATE).getAll());
        } catch (Exception failure) {
            new MaterialAlertDialogBuilder(this).setTitle(R.string.error)
                    .setMessage(R.string.settings_invalid)
                    .setPositiveButton(android.R.string.ok, (dialog, which) -> finish())
                    .setOnCancelListener(dialog -> finish()).show();
            return;
        }
        library = new ViewModelProvider(this).get(GameLibrary.class);
        recent.setValue(getPreferences(MODE_PRIVATE).getString("recentPath", null));
        LibraryScreenKt.installLibrary(this, library);
        library.error().observe(this, error -> {
            if (error != null) {
                library.clearError();
                showError(error);
            }
        });
    }

    @Override
    protected void onResume() {
        super.onResume();
        launching = false;
    }

    void addScanPath() {
        folderPicker.launch(null);
    }

    boolean play(String path, String detectedEntry) {
        if (launching) {
            return false;
        }
        try {
            LauncherSettings config = settings.forGame(path);
            String entry = config.read("launchFile", "");
            if (entry.isEmpty()) entry = detectedEntry;
            String target = path;
            if (!entry.isEmpty()) {
                File selected = new File(path, entry);
                if (!GameLibrary.validName(entry) || !selected.isFile()) {
                    showError(getString(R.string.cannot_open, entry));
                    return false;
                }
                target = selected.getAbsolutePath();
            }
            ArrayList<String> arguments = new ArrayList<>(Arrays.asList("--game", target));
            boolean script = entry.toLowerCase(java.util.Locale.ROOT).endsWith(".tjs");
            arguments.addAll(buildArguments(config, script ? entry : ""));
            String[] argv = arguments.toArray(new String[0]);
            EngineSettings.checkLaunch(argv);
            launching = true;
            startActivity(new Intent(this, GameActivity.class)
                    .putExtra(GameActivity.EXTRA_ARGUMENTS, argv));
            getPreferences(MODE_PRIVATE).edit().putString("recentPath", path).apply();
            recent.setValue(path);
            return true;
        } catch (Exception failure) {
            launching = false;
            showError(failure.getMessage());
            return false;
        }
    }

    private static List<String> engineArguments(String text) {
        ArrayList<String> arguments = new ArrayList<>();
        arguments.add("--");
        for (String line : text.split("\\r?\\n")) {
            if (!line.trim().isEmpty()) {
                arguments.add(line);
            }
        }
        return arguments;
    }

    private List<String> buildArguments(LauncherSettings config, String script) {
        ArrayList<String> arguments = new ArrayList<>();
        for (String row : EngineSettings.schema()) {
            String[] fields = row.split("\t", -1);
            if (fields.length < 4) {
                continue;
            }
            String value = config.read(SETTING_PREFIX + fields[0], fields[3]);
            if (fields[2].equals("bool")) {
                if (value.equals("true") || value.equals("1")) {
                    arguments.add(fields[1]);
                }
            } else {
                arguments.add(fields[1]);
                arguments.add(value);
            }
        }
        List<String> extra = engineArguments(config.read(ARGUMENTS, ""));
        if (!script.isEmpty()) {
            extra.removeIf(arg -> arg.startsWith("-startup="));
            extra.add("-startup=" + script);
        }
        arguments.addAll(extra);
        return arguments;
    }

    boolean saveSetting(LauncherSettings config, String key, String value) {
        return saveOption(config, SETTING_PREFIX + key, value);
    }

    boolean saveOption(LauncherSettings config, String key, String value) {
        try {
            config.save(key, value);
        } catch (Exception failure) {
            showError(failure.getMessage());
            return false;
        }
        Snackbar.make(findViewById(android.R.id.content), R.string.saved, Snackbar.LENGTH_SHORT).show();
        return true;
    }

    void editArguments(LauncherSettings config) {
        editText(getString(R.string.engine_arguments), getString(R.string.engine_arguments_hint),
                config.read(ARGUMENTS, ""), true, value -> {
                    try {
                        EngineSettings.checkLaunch(engineArguments(value).toArray(new String[0]));
                        return saveOption(config, ARGUMENTS, value);
                    } catch (RuntimeException failure) {
                        showError(failure.getMessage());
                        return false;
                    }
                });
    }

    interface SaveText {
        boolean save(String value);
    }

    void editText(String title, String description, String value,
                          boolean multiline, SaveText save) {
        TextInputLayout input = field(0, value, multiline);
        var dialog = new MaterialAlertDialogBuilder(this).setTitle(title).setMessage(description)
                .setView(padded(input))
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.save, null).show();
        dialog.getButton(androidx.appcompat.app.AlertDialog.BUTTON_POSITIVE)
                .setOnClickListener(view -> {
                    if (save.save(input.getEditText().getText().toString())) {
                        dialog.dismiss();
                    }
                });
    }

    private TextInputLayout field(int hint, String value, boolean multiline) {
        TextInputLayout layout = new TextInputLayout(this);
        TextInputEditText edit = new TextInputEditText(layout.getContext());
        edit.setInputType(InputType.TYPE_CLASS_TEXT | (multiline
                ? InputType.TYPE_TEXT_FLAG_MULTI_LINE : InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        if (!multiline) {
            edit.setSingleLine(true);
        }
        edit.setText(value);
        layout.addView(edit);
        if (hint != 0) {
            layout.setHint(getString(hint));
        }
        return layout;
    }

    private View padded(View view) {
        LinearLayout wrapper = new LinearLayout(this);
        wrapper.setPadding(dp(24), dp(12), dp(24), 0);
        wrapper.addView(view, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return wrapper;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    String settingLabel(String key) {
        int id = getResources().getIdentifier("setting_" + key, "string", getPackageName());
        return id == 0 ? key : getString(id);
    }

    void showError(String error) {
        new MaterialAlertDialogBuilder(this).setTitle(R.string.error).setMessage(error)
                .setPositiveButton(android.R.string.ok, null).show();
    }

    EnvironmentSnapshot environmentSnapshot() {
        String json;
        try {
            json = EngineSettings.nativeGetBuildInfo();
        } catch (RuntimeException | LinkageError failure) {
            json = "{}";
        }
        String architecture = Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "";
        ExitInfo exit = AndroidExitDiagnostics.INSTANCE.latestGameExit(this, ":game");
        return LauncherDiagnosticsKt.environmentSnapshot(
                json, architecture, "Not available", "SDL_GPU", "SDL3", "Release", exit);
    }

    String environmentSummary() {
        return LauncherDiagnosticsKt.toEnglishSummary(environmentSnapshot(), true);
    }

    void showBuildInfo() {
        showTextDialog(getString(R.string.build_information), environmentSummary());
    }

    void showLogs() {
        LogPreview preview = LauncherDiagnosticsKt.loadLogPreview(getFilesDir(), 32768);
        if (preview == null) {
            showTextDialog(getString(R.string.view_logs), getString(R.string.no_logs));
            return;
        }
        File directory = LauncherDiagnosticsKt.findLatestLogDirectory(getFilesDir());
        List<File> logs = directory == null
                ? new ArrayList<>()
                : LauncherDiagnosticsKt.findConsoleLogFiles(directory);
        String path = logs.isEmpty() ? preview.getFileName() : logs.get(logs.size() - 1).getAbsolutePath();
        showTextDialog(getString(R.string.view_logs) + " - " + preview.getFileName(),
                path + "\n\n" + preview.getContent());
    }

    void copyEnvironmentInfo() {
        ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard == null) {
            return;
        }
        clipboard.setPrimaryClip(ClipData.newPlainText(
                getString(R.string.environment_information), environmentSummary()));
        Toast.makeText(this, R.string.copy_environment_done, Toast.LENGTH_LONG).show();
    }

    void exportDiagnostics() {
        new MaterialAlertDialogBuilder(this)
                .setTitle(R.string.export_diagnostic_report)
                .setMessage(R.string.diagnostic_privacy_warning)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(R.string.export, (dialog, which) -> beginDiagnosticsExport())
                .show();
    }

    private void beginDiagnosticsExport() {
        File directory = LauncherDiagnosticsKt.findLatestLogDirectory(getFilesDir());
        if (directory == null) {
            showError(getString(R.string.no_logs));
            return;
        }
        ExitInfo exit = AndroidExitDiagnostics.INSTANCE.latestGameExit(this, ":game");
        pendingDiagnosticsJson = LauncherDiagnosticsKt.exitDetailsJson(exit);
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        diagnosticsSaver.launch("krkr2-diagnostics-" + stamp + ".zip");
    }

    private void writeDiagnostics(Uri destination) {
        File directory = LauncherDiagnosticsKt.findLatestLogDirectory(getFilesDir());
        if (directory == null) {
            showError(getString(R.string.no_logs));
            return;
        }
        File temporary = new File(getCacheDir(), "diagnostics-export.zip");
        String details = pendingDiagnosticsJson;
        new Thread(() -> {
            try {
                if (temporary.exists() && !temporary.delete()) {
                    throw new IOException("Unable to replace temporary report");
                }
                EngineSettings.nativeExportDiagnostics(
                        directory.getAbsolutePath(), temporary.getAbsolutePath(), details);
                try (FileInputStream input = new FileInputStream(temporary);
                     java.io.OutputStream output = getContentResolver().openOutputStream(destination, "w")) {
                    if (output == null) {
                        throw new IOException("Unable to open destination");
                    }
                    byte[] buffer = new byte[16384];
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        output.write(buffer, 0, count);
                    }
                    output.flush();
                }
                runOnUiThread(() -> Toast.makeText(
                        this, R.string.diagnostics_exported, Toast.LENGTH_LONG).show());
            } catch (Exception | LinkageError failure) {
                String reason = failure.getMessage();
                if (reason == null || reason.isEmpty()) {
                    reason = failure.getClass().getSimpleName();
                }
                final String message = reason;
                runOnUiThread(() -> showError(getString(R.string.diagnostics_export_failed, message)));
            } finally {
                if (temporary.exists()) {
                    temporary.delete();
                }
            }
        }, "diagnostics-export").start();
    }

    void openBugIssue() {
        openIssue(GithubFeedback.INSTANCE.getBug());
    }

    void openCompatibilityIssue() {
        openIssue(GithubFeedback.INSTANCE.getCompatibility());
    }

    void openCrashIssue() {
        openIssue(GithubFeedback.INSTANCE.getCrash());
    }

    private void openIssue(GithubFeedback.IssueTarget target) {
        ExitInfo exit = AndroidExitDiagnostics.INSTANCE.latestGameExit(this, ":game");
        String url = GithubFeedback.INSTANCE.issueUrl(
                target, environmentSummary(), exit,
                "https://github.com/2468785842/krkr2/blob/master/.github/ISSUE_TEMPLATE");
        openUrl(url);
    }

    void openGithubIssues() {
        openUrl(GithubFeedback.ISSUES_URL);
    }

    void openReleases() {
        openUrl(GithubFeedback.RELEASES_URL);
    }

    private void openUrl(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException failure) {
            showError(getString(R.string.open_link_failed));
        }
    }

    private void showTextDialog(String title, String message) {
        TextView text = new TextView(this);
        text.setText(message);
        text.setTextIsSelectable(true);
        text.setTypeface(Typeface.MONOSPACE);
        int padding = Math.round(20 * getResources().getDisplayMetrics().density);
        text.setPadding(padding, padding, padding, padding);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(text);
        new MaterialAlertDialogBuilder(this)
                .setTitle(title)
                .setView(scroll)
                .setPositiveButton(android.R.string.ok, null)
                .show();
    }
}
