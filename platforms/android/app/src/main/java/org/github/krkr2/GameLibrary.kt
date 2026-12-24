package org.github.krkr2

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.LiveData
import androidx.lifecycle.MutableLiveData
import java.io.File
import java.io.IOException
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

class GameLibrary(app: Application) : AndroidViewModel(app) {
    private val worker: ExecutorService = Executors.newSingleThreadExecutor()
    private val busyLive = MutableLiveData(false)
    private val errorLive = MutableLiveData<String?>()

    private val foundLive = MutableLiveData(0)
    private val progressLive = MutableLiveData<android.util.Pair<Int, Int>?>()
    private val indexLive = MutableLiveData<LibraryIndex>()
    private val store = LibraryStore(app.filesDir, app.cacheDir)

    private val app: Application
        get() = getApplication()

    init {
        worker.execute {
            try {
                indexLive.postValue(store.load())
            } catch (failure: Exception) {
                report(failure)
            }
        }
    }

    internal fun index(): LiveData<LibraryIndex> = indexLive
    internal fun busy(): LiveData<Boolean> = busyLive
    internal fun found(): LiveData<Int> = foundLive
    internal fun progress(): LiveData<android.util.Pair<Int, Int>?> = progressLive
    internal fun error(): LiveData<String?> = errorLive
    internal fun clearError() {
        errorLive.value = null
    }

    private fun report(failure: Exception) {
        errorLive.postValue(failure.message ?: failure.toString())
    }

    internal fun addScanPath(path: String) {
        refreshFolder(path)
    }

    internal fun removeFolder(path: String) {
        val folder = normalizeFolderPath(path)
        val previous = indexLive.value ?: return
        if (busyLive.value == true) return
        busyLive.value = true
        worker.execute {
            try {
                indexLive.postValue(store.remove(previous, folder))
            } catch (failure: Exception) {
                report(failure)
            } finally {
                busyLive.postValue(false)
            }
        }
    }

    internal fun refreshFolder(path: String) {
        val folder = normalizeFolderPath(path)
        val previous = indexLive.value ?: return
        if (busyLive.value == true) return
        if (!hasStorageAccess(app)) {
            report(IOException(app.getString(R.string.storage_access_required)))
            return
        }
        val root = File(folder)
        if (!root.isDirectory || !root.canRead()) {
            report(IOException(app.getString(R.string.scan_denied)))
            return
        }
        foundLive.value = 0
        busyLive.value = true
        worker.execute {
            try {
                val context = app
                val candidates = scanGames(root)
                    .sortedWith(compareBy({ it.path.length }, { it.path }))
                val accepted = ArrayList<File>()
                val games = ArrayList<Game>()
                for ((index, candidate) in candidates.withIndex()) {
                    if (Thread.currentThread().isInterrupted) {
                        throw IOException(context.getString(R.string.scan_cancelled))
                    }
                    progressLive.postValue(android.util.Pair(index, candidates.size))
                    if (accepted.any { isInside(candidate, it) }) {
                        continue
                    }
                    val game = inspectGame(candidate, context.cacheDir) ?: continue
                    accepted.add(candidate)
                    games.add(game)
                    foundLive.postValue(games.size)
                }
                if (Thread.currentThread().isInterrupted) return@execute
                indexLive.postValue(store.refresh(previous, folder, games))
            } catch (failure: Exception) {
                report(failure)
            } finally {
                progressLive.postValue(null)
                busyLive.postValue(false)
            }
        }
    }

    override fun onCleared() {
        worker.shutdownNow()
    }

    companion object {
        fun validName(name: String?): Boolean {
            return !name.isNullOrEmpty() && name != "." && name != ".." &&
                name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\u0000') < 0
        }
    }
}
