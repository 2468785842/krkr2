package org.github.krkr2;

import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.provider.DocumentsContract;
import android.net.Uri;

import androidx.documentfile.provider.DocumentFile;
import androidx.lifecycle.AndroidViewModel;
import androidx.lifecycle.LiveData;
import androidx.lifecycle.MutableLiveData;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class GameLibrary extends AndroidViewModel {
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final MutableLiveData<Boolean> busy = new MutableLiveData<>(false);
    private final MutableLiveData<String> error = new MutableLiveData<>();

    private final MutableLiveData<Integer> found = new MutableLiveData<>(0);
    private final MutableLiveData<android.util.Pair<Integer, Integer>> progress = new MutableLiveData<>();
    private final MutableLiveData<LibraryIndex> index = new MutableLiveData<>();
    private final LibraryStore store;

    public GameLibrary(Application app) {
        super(app);
        store = new LibraryStore(app.getFilesDir(), app.getCacheDir());
        worker.execute(() -> {
            Set<String> grants = new LinkedHashSet<>();
            for (UriPermission grant : app.getContentResolver().getPersistedUriPermissions()) {
                if (grant.isReadPermission() && DocumentsContract.isTreeUri(grant.getUri())) {
                    grants.add(grant.getUri().toString());
                }
            }
            try {
                index.postValue(store.load(grants));
            } catch (Exception failure) {
                report(failure);
            }
        });
    }

    LiveData<LibraryIndex> index() { return index; }
    LiveData<Boolean> busy() { return busy; }
    LiveData<Integer> found() { return found; }
    LiveData<android.util.Pair<Integer, Integer>> progress() { return progress; }
    LiveData<String> error() { return error; }
    void clearError() { error.setValue(null); }

    private void report(Exception failure) {
        String message = failure.getMessage();
        error.postValue(message == null ? failure.toString() : message);
    }

    File root() {
        return new File(getApplication().getFilesDir(), "games");
    }

    void addScanPath(Uri uri) {
        try {
            getApplication().getContentResolver().takePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            refreshFolder(uri);
        } catch (SecurityException failure) {
            error.setValue(getApplication().getString(R.string.scan_denied));
        }
    }

    void removeFolder(Uri uri) {
        LibraryIndex previous = index.getValue();
        if (previous == null || Boolean.TRUE.equals(busy.getValue())) return;
        busy.setValue(true);
        worker.execute(() -> {
            try {
                LibraryIndex next = store.update(previous, uri.toString(), null, Collections.emptyList());
                index.postValue(next);
                getApplication().getContentResolver().releasePersistableUriPermission(
                        uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (Exception failure) {
                report(failure);
            } finally {
                busy.postValue(false);
            }
        });
    }

    void refreshFolder(Uri uri) {
        LibraryIndex previous = index.getValue();
        if (previous == null || Boolean.TRUE.equals(busy.getValue())) return;
        found.setValue(0);
        busy.setValue(true);
        worker.execute(() -> {
            try {
                Context context = getApplication();
                DocumentFile source = DocumentFile.fromTreeUri(context, uri);
                if (source == null || !source.canRead()) {
                    throw new IOException(context.getString(R.string.scan_denied));
                }
                Set<String> ids = new HashSet<>();
                scanDirectory(context, source, Files.createDirectories(root().toPath()), ids);
                List<File> entries = new ArrayList<>();
                for (String id : ids) {
                    entries.addAll(GameScannerKt.scanGames(new File(root(), id), null));
                }
                List<Game> games = new ArrayList<>();
                for (int index = 0; index < entries.size(); index++) {
                    if (Thread.currentThread().isInterrupted()) return;
                    progress.postValue(android.util.Pair.create(index, entries.size()));
                    Game game = GameScannerKt.inspectGame(entries.get(index), context.getCacheDir());
                    if (game != null) {
                        games.add(game);
                    }
                }
                index.postValue(store.update(previous, uri.toString(), ids, games));
            } catch (Exception failure) {
                report(failure);
            } finally {
                progress.postValue(null);
                busy.postValue(false);
            }
        });
    }

    static boolean validName(String name) {
        return name != null && !name.isEmpty() && !name.equals(".") && !name.equals("..")
                && name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\0') < 0;
    }

    private void scanDirectory(Context context, DocumentFile source, Path games, Set<String> ids)
            throws IOException {
        if (Thread.currentThread().isInterrupted()) {
            throw new IOException(context.getString(R.string.scan_cancelled));
        }
        DocumentFile[] children = source.listFiles();
        boolean candidate = false;
        for (DocumentFile child : children) {
            String name = child.getName();
            if (name != null && child.isFile() &&
                    ("startup.tjs".equals(name) ||
                            GameScannerKt.isGameArchive(name))) {
                candidate = true;
                break;
            }
        }
        if (candidate && publishGame(context, source, children, games, ids)) {
            return;
        }
        for (DocumentFile child : children) {
            String name = child.getName();
            if (validName(name) && !GameScannerKt.skipFolder(name) && child.isDirectory()) {
                scanDirectory(context, child, games, ids);
            }
        }
    }

    private boolean publishGame(Context context, DocumentFile source, DocumentFile[] children,
                                Path games, Set<String> ids)
            throws IOException {
        // A document can be reached from several overlapping tree grants.
        Uri uri = source.getUri();
        String identity = uri.getAuthority() + ":" + DocumentsContract.getDocumentId(uri);
        Path published = games.resolve(UUID.nameUUIDFromBytes(
                identity.getBytes(StandardCharsets.UTF_8)).toString());
        if (Files.exists(published)) {
            if (ids.add(published.getFileName().toString())) found.postValue(ids.size());
            return true;
        }
        String name = source.getName();
        if (!validName(name)) throw new IOException(context.getString(R.string.invalid_document));
        Path staging = Files.createTempDirectory(games, ".import-");
        try {
            Path target = staging.resolve(name);
            Files.createDirectory(target);
            // Reject resource-only directories before copying their subtrees.
            for (boolean candidates : new boolean[]{true, false}) {
                for (DocumentFile child : children) {
                    String file = child.getName();
                    if (!validName(file)) {
                        throw new IOException(context.getString(R.string.invalid_document));
                    }
                    boolean entry = child.isFile() &&
                            ("startup.tjs".equals(file) || GameScannerKt.isGameArchive(file));
                    if (entry == candidates) copy(context, child, target.resolve(file));
                }
                if (candidates && !GameScannerKt.hasGameEntry(target.toFile())) return false;
            }
            Files.move(staging, published, StandardCopyOption.ATOMIC_MOVE);
            if (ids.add(published.getFileName().toString())) found.postValue(ids.size());
            return true;
        } finally {
            clearStaging(staging.toFile());
        }
    }

    private static void copy(Context context, DocumentFile source, Path target)
            throws IOException {
        if (Thread.currentThread().isInterrupted()) {
            throw new IOException(context.getString(R.string.scan_cancelled));
        }
        if (source.isDirectory()) {
            Files.createDirectory(target);
            for (DocumentFile child : source.listFiles()) {
                String name = child.getName();
                if (!validName(name)) {
                    throw new IOException(context.getString(R.string.invalid_document));
                }
                copy(context, child, target.resolve(name));
            }
            return;
        }
        try (InputStream input = context.getContentResolver().openInputStream(source.getUri())) {
            if (input == null) {
                throw new IOException(context.getString(R.string.cannot_open, source.getName()));
            }
            try (OutputStream output = Files.newOutputStream(target,
                    java.nio.file.StandardOpenOption.CREATE_NEW,
                    java.nio.file.StandardOpenOption.WRITE)) {
                byte[] buffer = new byte[128 * 1024];
                for (int length; (length = input.read(buffer)) != -1; ) {
                    if (Thread.currentThread().isInterrupted()) {
                        throw new IOException(context.getString(R.string.scan_cancelled));
                    }
                    output.write(buffer, 0, length);
                }
            }
        }
    }

    private static void clearStaging(File file) {
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) {
                clearStaging(child);
            }
        }
        if (file.exists() && !file.delete()) android.util.Log.w("KrKr2", "Staging cleanup failed");
    }

    @Override
    protected void onCleared() {
        worker.shutdownNow();
    }
}
