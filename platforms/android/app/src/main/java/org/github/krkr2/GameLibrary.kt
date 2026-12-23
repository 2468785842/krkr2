package org.github.krkr2

import android.app.Application
import android.content.Context
import android.content.Intent
import android.database.Cursor
import android.net.Uri
import android.provider.DocumentsContract
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.LiveData
import androidx.lifecycle.MutableLiveData
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.nio.charset.StandardCharsets
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.security.NoSuchAlgorithmException
import java.util.UUID
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.stream.Collectors

class GameLibrary(app: Application) : AndroidViewModel(app) {
    private val worker: ExecutorService = Executors.newSingleThreadExecutor()
    private val busyLive = MutableLiveData(false)
    private val errorLive = MutableLiveData<String?>()

    private val foundLive = MutableLiveData(0)
    private val progressLive = MutableLiveData<android.util.Pair<Int, Int>>()
    private val indexLive = MutableLiveData<LibraryIndex>()
    private val store = LibraryStore(app.filesDir, app.cacheDir)
    private val scanState = ScanState(File(app.filesDir, "scan-state.json"))

    private val app: Application
        get() = getApplication()

    init {
        worker.execute {
            val grants = LinkedHashSet<String>()
            for (grant in app.contentResolver.persistedUriPermissions) {
                if (grant.isReadPermission && DocumentsContract.isTreeUri(grant.uri)) {
                    grants.add(grant.uri.toString())
                }
            }
            try {
                indexLive.postValue(store.load(grants))
            } catch (failure: Exception) {
                report(failure)
            }
        }
    }

    internal fun index(): LiveData<LibraryIndex> = indexLive
    internal fun busy(): LiveData<Boolean> = busyLive
    internal fun found(): LiveData<Int> = foundLive
    internal fun progress(): LiveData<android.util.Pair<Int, Int>> = progressLive
    internal fun error(): LiveData<String?> = errorLive
    internal fun clearError() {
        errorLive.value = null
    }

    private fun report(failure: Exception) {
        errorLive.postValue(failure.message ?: failure.toString())
    }

    internal fun root(): File = File(app.filesDir, "games")

    internal fun addScanPath(uri: Uri) {
        try {
            app.contentResolver.takePersistableUriPermission(
                uri, Intent.FLAG_GRANT_READ_URI_PERMISSION
            )
            refreshFolder(uri)
        } catch (failure: SecurityException) {
            errorLive.value = app.getString(R.string.scan_denied)
        }
    }

    internal fun removeFolder(uri: Uri) {
        val previous = indexLive.value ?: return
        if (busyLive.value == true) return
        busyLive.value = true
        worker.execute {
            try {
                val next = store.update(previous, uri.toString(), null, emptyList())
                indexLive.postValue(next)
                app.contentResolver.releasePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            } catch (failure: Exception) {
                report(failure)
            } finally {
                busyLive.postValue(false)
            }
        }
    }

    internal fun refreshFolder(uri: Uri) {
        val previous = indexLive.value ?: return
        if (busyLive.value == true) return
        foundLive.value = 0
        busyLive.value = true
        worker.execute {
            try {
                val context = app
                val source = openTree(context, uri)
                scanState.load()
                val ids = HashSet<String>()
                scanDirectory(context, uri, source, Files.createDirectories(root().toPath()), ids)
                scanState.save()
                val entries = ArrayList<File>()
                for (id in ids) {
                    entries.addAll(scanGames(File(root(), id), null))
                }
                val games = ArrayList<Game>()
                for (index in entries.indices) {
                    if (Thread.currentThread().isInterrupted) return@execute
                    progressLive.postValue(android.util.Pair(index, entries.size))
                    val game = inspectGame(entries[index], context.cacheDir)
                    if (game != null) {
                        games.add(game)
                    }
                }
                indexLive.postValue(store.update(previous, uri.toString(), ids, games))
            } catch (failure: Exception) {
                report(failure)
            } finally {
                progressLive.postValue(null)
                busyLive.postValue(false)
            }
        }
    }

    private fun scanDirectory(context: Context, treeUri: Uri, source: Entry, games: Path, ids: MutableSet<String>) {
        if (Thread.currentThread().isInterrupted) {
            throw IOException(context.getString(R.string.scan_cancelled))
        }
        val children = children(context, treeUri, source)
        val candidate = children.any { it.isCandidate() }
        if (candidate && publishGame(context, treeUri, source, children, games, ids)) {
            return
        }
        for (child in children) {
            val name = child.name
            if (name != null && validName(name) && !skipFolder(name) && child.directory) {
                scanDirectory(context, treeUri, child, games, ids)
            }
        }
    }

    private fun publishGame(
        context: Context, treeUri: Uri, source: Entry, children: List<Entry>,
        games: Path, ids: MutableSet<String>,
    ): Boolean {
        // A document can be reached from several overlapping tree grants.
        val identity = source.uri.authority + ":" + source.documentId
        val gameId = UUID.nameUUIDFromBytes(identity.toByteArray(StandardCharsets.UTF_8)).toString()
        val published = games.resolve(gameId)
        if (Files.exists(published)) {
            syncGame(context, treeUri, source, children, games, published, gameId)
            if (ids.add(gameId)) foundLive.postValue(ids.size)
            return true
        }
        val name = source.name
        if (name == null || !validName(name)) {
            throw IOException(context.getString(R.string.invalid_document))
        }
        val staging = Files.createTempDirectory(games, ".import-")
        try {
            val target = staging.resolve(name)
            Files.createDirectory(target)
            val stamps = LinkedHashMap<String, FileStamp>()
            // Reject resource-only directories before copying their subtrees.
            for (child in children) {
                if (!validName(child.name)) {
                    throw IOException(context.getString(R.string.invalid_document))
                }
            }
            for (child in children) {
                if (child.isCandidate()) {
                    val childName = child.name ?: continue
                    copy(context, treeUri, child, target.resolve(childName), childName, stamps)
                }
            }
            if (!hasGameEntry(target.toFile())) return false
            for (child in children) {
                if (!child.isCandidate()) {
                    val childName = child.name ?: continue
                    copy(context, treeUri, child, target.resolve(childName), childName, stamps)
                }
            }
            Files.move(staging, published, StandardCopyOption.ATOMIC_MOVE)
            rebaseProbeCache(target.toFile(), published.resolve(name).toFile())
            scanState.record(gameId, stamps)
            if (ids.add(gameId)) foundLive.postValue(ids.size)
            return true
        } finally {
            dropProbeCache(staging.toFile())
            clearStaging(staging.toFile())
        }
    }

    /**
     * Updates an existing copy in place. Files whose source timestamp and size still
     * match the persisted record are skipped without reading them; otherwise the
     * content hash decides whether the copy needs to be replaced.
     */
    private fun syncGame(
        context: Context, treeUri: Uri, source: Entry, children: List<Entry>,
        games: Path, published: Path, gameId: String,
    ) {
        val name = source.name
        if (name == null || !validName(name)) {
            throw IOException(context.getString(R.string.invalid_document))
        }
        var target = published.resolve(name)
        if (!Files.exists(target)) {
            // Keep the directory name used by an earlier publication if the source was renamed.
            Files.list(published).use { entries ->
                val dirs: List<Path> = entries
                    .filter { Files.isDirectory(it) }
                    .collect(Collectors.toList())
                if (dirs.size == 1) target = dirs[0]
            }
            if (!Files.isDirectory(target)) Files.createDirectory(target)
        }
        val stamps = LinkedHashMap(scanState.files(gameId))
        val staging = Files.createTempDirectory(games, ".import-")
        try {
            for (child in children) {
                val childName = child.name
                if (childName == null || !validName(childName)) {
                    throw IOException(context.getString(R.string.invalid_document))
                }
                sync(
                    context, treeUri, child, target.resolve(childName),
                    childName, stamps, staging
                )
            }
        } finally {
            clearStaging(staging.toFile())
        }
        scanState.record(gameId, stamps)
    }

    private class Entry(
        val documentId: String,
        val uri: Uri,
        val name: String?,
        val directory: Boolean,
        val lastModified: Long,
        val size: Long,
    ) {
        fun isCandidate(): Boolean =
            !directory && name != null &&
                ("startup.tjs" == name || isGameArchive(name))
    }

    companion object {
        fun validName(name: String?): Boolean {
            return !name.isNullOrEmpty() && name != "." && name != ".." &&
                name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\u0000') < 0
        }

        private val DOCUMENT_PROJECTION = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_LAST_MODIFIED,
            DocumentsContract.Document.COLUMN_SIZE,
        )

        private fun openTree(context: Context, treeUri: Uri): Entry {
            if (!DocumentsContract.isTreeUri(treeUri) ||
                context.checkCallingOrSelfUriPermission(
                    treeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION
                ) != android.content.pm.PackageManager.PERMISSION_GRANTED
            ) {
                throw IOException(context.getString(R.string.scan_denied))
            }
            val documentId = DocumentsContract.getTreeDocumentId(treeUri)
            if (documentId.isNullOrEmpty()) {
                throw IOException(context.getString(R.string.scan_denied))
            }
            val document = DocumentsContract.buildDocumentUriUsingTree(treeUri, documentId)
            context.contentResolver.query(document, DOCUMENT_PROJECTION, null, null, null).use { cursor ->
                if (cursor == null || !cursor.moveToFirst()) {
                    throw IOException(context.getString(R.string.scan_denied))
                }
                return readEntry(treeUri, cursor, documentId)
                    ?: throw IOException(context.getString(R.string.scan_denied))
            }
        }

        private fun readEntry(treeUri: Uri, cursor: Cursor, fallbackId: String?): Entry? {
            val idIndex = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val id = if (idIndex >= 0 && !cursor.isNull(idIndex)) cursor.getString(idIndex) else fallbackId
            if (id.isNullOrEmpty()) return null
            val nameIndex = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val name = if (nameIndex >= 0 && !cursor.isNull(nameIndex)) cursor.getString(nameIndex) else null
            val mimeIndex = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
            val mime = if (mimeIndex >= 0 && !cursor.isNull(mimeIndex)) cursor.getString(mimeIndex) else null
            val timeIndex = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
            val time = if (timeIndex >= 0 && !cursor.isNull(timeIndex)) cursor.getLong(timeIndex) else 0L
            val sizeIndex = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
            val size = if (sizeIndex >= 0 && !cursor.isNull(sizeIndex)) cursor.getLong(sizeIndex) else 0L
            val uri = DocumentsContract.buildDocumentUriUsingTree(treeUri, id)
            return Entry(
                id, uri, name,
                DocumentsContract.Document.MIME_TYPE_DIR == mime, time, size
            )
        }

        private fun children(context: Context, treeUri: Uri, parent: Entry): List<Entry> {
            val uri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parent.documentId)
            val result = ArrayList<Entry>()
            context.contentResolver.query(uri, DOCUMENT_PROJECTION, null, null, null).use { cursor ->
                if (cursor == null) return result
                while (cursor.moveToNext()) {
                    val child = readEntry(treeUri, cursor, null)
                    if (child != null) result.add(child)
                }
            }
            return result
        }

        private fun sync(
            context: Context, treeUri: Uri, source: Entry, target: Path, relative: String,
            stamps: MutableMap<String, FileStamp>, staging: Path,
        ) {
            if (Thread.currentThread().isInterrupted) {
                throw IOException(context.getString(R.string.scan_cancelled))
            }
            val name = source.name
            if (name == null || !validName(name)) {
                throw IOException(context.getString(R.string.invalid_document))
            }
            if (source.directory) {
                if (!Files.isDirectory(target)) Files.createDirectory(target)
                for (child in children(context, treeUri, source)) {
                    val childName = child.name
                    if (childName == null || !validName(childName)) {
                        throw IOException(context.getString(R.string.invalid_document))
                    }
                    sync(
                        context, treeUri, child, target.resolve(childName),
                        "$relative/$childName", stamps, staging
                    )
                }
                return
            }
            val time = source.lastModified
            val size = source.size
            val previous = stamps[relative]
            if (previous != null && previous.matches(time, size) && Files.isRegularFile(target)) {
                return
            }
            val temp = Files.createTempFile(staging, "sync", ".tmp")
            val digest = sha256()
            open(context, source).use { input ->
                Files.newOutputStream(
                    temp,
                    java.nio.file.StandardOpenOption.WRITE,
                    java.nio.file.StandardOpenOption.TRUNCATE_EXISTING
                ).use { output ->
                    transfer(context, input, output, digest)
                }
            }
            val current = FileStamp(hex(digest.digest()), time, size)
            if (previous != null && previous.hash == current.hash && Files.isRegularFile(target)) {
                Files.deleteIfExists(temp)
            } else {
                Files.createDirectories(target.parent)
                try {
                    Files.move(
                        temp, target, StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING
                    )
                } catch (failure: AtomicMoveNotSupportedException) {
                    Files.move(temp, target, StandardCopyOption.REPLACE_EXISTING)
                }
            }
            stamps[relative] = current
        }

        private fun copy(
            context: Context, treeUri: Uri, source: Entry, target: Path, relative: String,
            stamps: MutableMap<String, FileStamp>,
        ) {
            if (Thread.currentThread().isInterrupted) {
                throw IOException(context.getString(R.string.scan_cancelled))
            }
            if (source.directory) {
                Files.createDirectory(target)
                for (child in children(context, treeUri, source)) {
                    val childName = child.name
                    if (childName == null || !validName(childName)) {
                        throw IOException(context.getString(R.string.invalid_document))
                    }
                    copy(
                        context, treeUri, child, target.resolve(childName),
                        "$relative/$childName", stamps
                    )
                }
                return
            }
            val time = source.lastModified
            val size = source.size
            val digest = sha256()
            open(context, source).use { input ->
                Files.newOutputStream(
                    target,
                    java.nio.file.StandardOpenOption.CREATE_NEW,
                    java.nio.file.StandardOpenOption.WRITE
                ).use { output ->
                    transfer(context, input, output, digest)
                }
            }
            stamps[relative] = FileStamp(hex(digest.digest()), time, size)
        }

        private fun open(context: Context, source: Entry): InputStream {
            return context.contentResolver.openInputStream(source.uri)
                ?: throw IOException(context.getString(R.string.cannot_open, source.name ?: ""))
        }

        private fun transfer(
            context: Context, input: InputStream, output: OutputStream, digest: MessageDigest,
        ) {
            val buffer = ByteArray(128 * 1024)
            while (true) {
                val length = input.read(buffer)
                if (length == -1) break
                if (Thread.currentThread().isInterrupted) {
                    throw IOException(context.getString(R.string.scan_cancelled))
                }
                digest.update(buffer, 0, length)
                output.write(buffer, 0, length)
            }
        }

        private fun sha256(): MessageDigest {
            try {
                return MessageDigest.getInstance("SHA-256")
            } catch (failure: NoSuchAlgorithmException) {
                throw IOException(failure)
            }
        }

        private fun hex(bytes: ByteArray): String {
            val text = StringBuilder(bytes.size * 2)
            for (value in bytes) {
                text.append(Character.forDigit((value.toInt() shr 4) and 0xf, 16))
                text.append(Character.forDigit(value.toInt() and 0xf, 16))
            }
            return text.toString()
        }

        private fun clearStaging(file: File) {
            val children = file.listFiles()
            if (children != null) {
                for (child in children) {
                    clearStaging(child)
                }
            }
            if (file.exists() && !file.delete()) android.util.Log.w("KrKr2", "Staging cleanup failed")
        }
    }

    override fun onCleared() {
        worker.shutdownNow()
    }
}
