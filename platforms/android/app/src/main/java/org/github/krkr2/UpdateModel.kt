package org.github.krkr2

import android.app.Application
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.FileProvider
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.URL
import javax.net.ssl.HttpsURLConnection

class UpdateFileProvider : FileProvider()

internal sealed interface UpdateState {
    data object Checking : UpdateState
    data class Available(val release: UpdateRelease) : UpdateState
    data class Downloading(val percent: Int) : UpdateState
    data class Ready(val file: File, val open: Boolean = false) : UpdateState
    data class Message(val text: Int) : UpdateState
}

private const val RELEASE_API = "https://api.github.com/repos/2468785842/krkr2/releases"

private suspend fun <T> request(address: String, read: suspend (InputStream) -> T): T {
    var url = URL(address)
    repeat(6) {
        currentCoroutineContext().ensureActive()
        if (url.protocol != "https" || url.userInfo != null) throw IOException()
        val connection = url.openConnection() as HttpsURLConnection
        try {
            connection.connectTimeout = 15000
            connection.readTimeout = 30000
            connection.instanceFollowRedirects = false
            connection.setRequestProperty("User-Agent", "KrKr2-Android")
            when (connection.responseCode) {
                200 -> return connection.inputStream.use { read(it) }
                301, 302, 303, 307, 308 -> url = URL(url, connection.getHeaderField("Location") ?: throw IOException())
                else -> throw IOException()
            }
        } finally {
            connection.disconnect()
        }
    }
    throw IOException()
}

private suspend fun fetchReleases(preview: Boolean): JSONArray {
    val url = if (preview) "$RELEASE_API?per_page=100" else "$RELEASE_API/latest"
    return request(url) { input ->
        val output = ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        while (true) {
            currentCoroutineContext().ensureActive()
            val count = input.read(buffer)
            if (count == -1) break
            if (output.size() + count > 4 * 1024 * 1024) throw IOException()
            output.write(buffer, 0, count)
        }
        val body = output.toString("UTF-8")
        if (preview) JSONArray(body) else JSONArray().put(JSONObject(body))
    }
}

internal class UpdateModel(app: Application, private val saved: SavedStateHandle) : AndroidViewModel(app) {
    private val preferences = app.getSharedPreferences("updates", Context.MODE_PRIVATE)
    private val installed = app.packageManager.getPackageInfo(app.packageName, PackageManager.GET_SIGNING_CERTIFICATES)
    private val directory = File(app.cacheDir, "updates")
    private var job: Job? = null
    private var checkingInBackground = false

    var automaticChecks by mutableStateOf(preferences.getBoolean("automaticChecks", true))
        private set
    var preview by mutableStateOf(preferences.getBoolean("preview", '-' in installed.versionName.orEmpty()))
        private set
    var proxy by mutableStateOf(preferences.getString("proxy", "").orEmpty())
        private set
    var useProxy by mutableStateOf(preferences.getBoolean("useProxy", false))
        private set
    var state by mutableStateOf<UpdateState?>(saved.get<String>("ready")?.let {
        File(directory, it).takeIf { apk -> apk.isFile && apk.name == it }?.let { apk -> UpdateState.Ready(apk) }
    })
        private set

    fun configure(previews: Boolean, custom: Boolean, prefix: String) {
        require(!custom || validProxy(prefix))
        // Do not announce a result fetched from the previous channel.
        if (previews != preview && checkingInBackground) dismiss()
        preferences.edit().putBoolean("preview", previews).putBoolean("useProxy", custom)
            .putString("proxy", prefix).apply()
        preview = previews
        useProxy = custom
        proxy = prefix
    }

    fun setAutomaticChecksEnabled(enabled: Boolean) {
        preferences.edit().putBoolean("automaticChecks", enabled).apply()
        automaticChecks = enabled
        if (!enabled && checkingInBackground) dismiss()
    }

    fun dismiss() {
        job?.cancel()
        checkingInBackground = false
        saved.remove<String>("ready")
        state = null
    }

    fun checkAutomatically() {
        if (state != null || job?.isActive == true) return
        val now = System.currentTimeMillis()
        if (!shouldCheckForUpdate(automaticChecks, preferences.getLong("lastCheckAttempt", 0), now)) return
        startCheck(automatic = true, now = now)
    }

    fun check() {
        // If a startup request is in flight, promote it instead of sending
        // a duplicate request. Manual checks always bypass the time limit.
        if (checkingInBackground && job?.isActive == true) {
            checkingInBackground = false
            state = UpdateState.Checking
            return
        }
        dismiss()
        startCheck(automatic = false, now = System.currentTimeMillis())
    }

    private fun startCheck(automatic: Boolean, now: Long) {
        preferences.edit().putLong("lastCheckAttempt", now).apply()
        checkingInBackground = automatic
        if (!automatic) state = UpdateState.Checking
        val channel = preview
        job = viewModelScope.launch {
            val result = try {
                val update = withContext(Dispatchers.IO) {
                    selectUpdate(fetchReleases(channel), installed.versionName.orEmpty(), channel,
                        Build.SUPPORTED_ABIS.toList())
                }
                if (update == null) UpdateState.Message(R.string.update_current) else UpdateState.Available(update)
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (_: NoSuchElementException) {
                UpdateState.Message(R.string.update_no_apk)
            } catch (_: Exception) {
                UpdateState.Message(R.string.update_check_failed)
            }
            currentCoroutineContext().ensureActive()
            // Automatic checks never interrupt startup with "checking",
            // "already up to date" or network errors. A real update is shown
            // through the existing verified download and installer flow.
            state = if (!checkingInBackground || result is UpdateState.Available) result else null
            checkingInBackground = false
        }
    }

    fun download(release: UpdateRelease) {
        state = UpdateState.Downloading(0)
        job = viewModelScope.launch {
            state = try {
                val url = release.downloadUrl(if (useProxy) proxy else "")
                val apk = withContext(Dispatchers.IO) { downloadVerified(release, url) }
                saved["ready"] = apk.name
                UpdateState.Ready(apk, open = true)
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (_: IllegalArgumentException) {
                UpdateState.Message(R.string.update_invalid)
            } catch (_: Exception) {
                UpdateState.Message(R.string.update_download_failed)
            }
        }
    }

    private suspend fun downloadVerified(release: UpdateRelease, url: String): File {
        directory.mkdirs()
        val apk = File.createTempFile("release-", ".apk", directory)
        try {
            request(url) { input ->
                apk.outputStream().use { output ->
                    release.copyApk(input, output) { percent ->
                        withContext(Dispatchers.Main) { state = UpdateState.Downloading(percent) }
                    }
                }
            }
            val candidate = requireNotNull(getApplication<Application>().packageManager.getPackageArchiveInfo(
                apk.absolutePath, PackageManager.GET_SIGNING_CERTIFICATES))
            val signers = installed.signingInfo?.apkContentsSigners?.toSet().orEmpty()
            require(candidate.packageName == installed.packageName && candidate.versionName == release.version &&
                candidate.longVersionCode > installed.longVersionCode && signers.isNotEmpty() &&
                candidate.signingInfo?.apkContentsSigners?.toSet() == signers)
            currentCoroutineContext().ensureActive()
            directory.listFiles()?.filter { it != apk && it.extension == "apk" }?.forEach { it.delete() }
            return apk
        } catch (failure: Exception) {
            apk.delete()
            throw failure
        }
    }

    fun markOpened(file: File) {
        state = UpdateState.Ready(file)
    }
}
