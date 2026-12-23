package org.github.krkr2

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LibraryTest {
    @get:Rule val temp = TemporaryFolder()

    @Test fun scanFindsNestedGameCandidatesWithoutSaveOrDataDuplicates() {
        fun entry(name: String): File {
            val file = File(temp.root, name)
            val parent = requireNotNull(file.parentFile)
            parent.mkdirs()
            file.createNewFile()
            return parent
        }
        val first = entry("a/startup.tjs")
        entry("a/data/startup.tjs")
        entry("a/data.xp3")
        entry("a/save/data.xp3")
        entry("a/cache/startup.tjs")
        entry(".import-tmp/data.xp3")
        val third = entry("b/resource.xp3")
        val second = entry("b/sub/data.xp3")
        assertEquals(listOf(first, third, second), scanGames(temp.root))
    }

    @Test fun selectsOnlyConfirmedRootAndSkipsResourcePacks() {
        for (name in listOf("PATCH_02.XP3", "savedata.xp", "bgm.xp3", "a.xp3", "b.XP"))
            File(temp.root, name).createNewFile()
        val calls = mutableListOf<String>()
        val hit = detectGame(temp.root) {
            calls.add(it.name)
            JSONObject().put("status", if (it.name == "b.XP") "confirmed" else "unknown")
        }
        assertEquals(listOf("a.xp3", "b.XP"), calls)
        assertEquals("b.XP", hit?.first?.name)
    }

    @Test fun imageRules() {
        assertEquals(0, imageRank("Title_BG_003.PNG"))
        assertTrue(imageRank("background.webp")!! < imageRank("poster.jpeg")!!)
        assertNull(imageRank("title_bg_1234.png"))
        assertTrue(imageRank("title.png")!! > imageRank("cover.jpg")!!)
        assertNull(imageRank("mainmenu.jpg"))
    }

    @Test fun desktopSettingsRoundTrip() {
        val file = temp.newFile("settings.json")
        file.writeText("""{"version":1,"favorites_only":true,"extra":42}""")
        val settings = LauncherSettings(file, emptyMap<String, Any>())
        assertTrue(settings.favoritesOnly)
        settings.save("setting_show_fps", "1")
        settings.saveFavoritesOnly(false)
        val json = JSONObject(file.readText())
        assertEquals(42, json.getInt("extra"))
        assertFalse(json.getBoolean("favorites_only"))
        assertEquals(1, json.getInt("version"))
        assertEquals("1", json.getJSONObject("android").getString("setting_show_fps"))
    }

    @Test fun migrateOnceAndRejectUnknownVersion() {
        val file = File(temp.root, "settings.json")
        val legacy = mapOf("engineArguments" to "first", "recentPath" to "private")
        val settings = LauncherSettings(file, legacy)
        assertEquals("first", settings.read("engineArguments", ""))
        assertFalse(file.readText().contains("recentPath"))
        settings.save("engineArguments", "new")
        assertEquals("new", LauncherSettings(file, legacy).read("engineArguments", ""))
        val invalid = """{"version":2}"""
        file.writeText(invalid)
        assertThrows(IllegalArgumentException::class.java) { LauncherSettings(file, legacy) }
        assertEquals(invalid, file.readText())
    }

    @Test fun gameSettingsSnapshotOnlyOnChange() {
        val global = LauncherSettings(File(temp.root, "settings.json"), emptyMap<String, Any>())
        global.save("setting_fps_limit", "60")
        val first = global.forGame("a")
        first.save("setting_fps_limit", "60")
        assertFalse(File(temp.root, "launcher-data").exists())
        global.save("setting_fps_limit", "30")
        assertEquals("30", first.read("setting_fps_limit", ""))
        first.save("launchFile", "entry.tjs")
        global.save("setting_fps_limit", "90")
        val saved = global.forGame("a")
        assertTrue(saved.independent)
        assertEquals("30", saved.read("setting_fps_limit", ""))
        assertEquals("entry.tjs", saved.read("launchFile", ""))
        assertEquals("", global.forGame("b").read("launchFile", ""))
        saved.reset()
        assertFalse(saved.independent)
        assertEquals("90", saved.read("setting_fps_limit", ""))
        assertEquals("", saved.read("launchFile", ""))
    }

    @Test fun groupByDeepestFolderAndRemoveWithoutDeleting() {
        val a = java.util.UUID.randomUUID().toString()
        val b = java.util.UUID.randomUUID().toString()
        val games = listOf(a, b).map { Game(File(temp.root, "$it/game"), it, null, null) }
        val folders = mapOf("root" to setOf(a, b), "root/sub" to setOf(b))
        val groups = groupGames(temp.root, folders, games) { it.length }
        assertEquals(listOf(games.first()), groups["root"])
        assertEquals(listOf(games.last()), groups["root/sub"])
        assertEquals(games, groupGames(temp.root, folders - "root/sub", games) { it.length }["root"])
        assertTrue(groupGames(temp.root, folders - "root" - "root/sub", games) { it.length }.isEmpty())
    }

    @Test fun exclusionFilters() {
        val flags = listOf(false, true)
        assertEquals(flags, flags.filter(Inclusion.ALL::accepts))
        assertEquals(listOf(false), flags.filter(Inclusion.INCLUDED::accepts))
        assertEquals(listOf(true), flags.filter(Inclusion.EXCLUDED::accepts))
    }

    @Test fun removedFolderSkipsCachedCopiesButKeepsSaves() {
        val id = java.util.UUID.randomUUID().toString()
        val game = File(temp.root, "$id/game")
        game.mkdirs()
        File(game, "data.xp3").createNewFile()
        val save = File(game, "save.bin")
        save.writeText("state")
        assertEquals(listOf(game), scanGames(temp.root, setOf(id)))
        assertTrue(scanGames(temp.root, emptySet()).isEmpty())
        assertEquals("state", save.readText())
    }

    @Test fun coldStartReadsIndexWithoutGameCopiesOrArtwork() {
        val cache = File(temp.root, "cache")
        val store = LibraryStore(temp.root, cache)
        val initial = store.load(setOf("first", "second"))
        assertTrue(initial.games.isEmpty())
        assertEquals(setOf("first", "second"), initial.folders.keys)
        val game = Game(File(temp.root, "games/id/one"), "タイトル", File(cache, "cover.img"),
            File(cache, "wide.img"), "main.xp3")
        val saved = store.update(initial, "first", setOf("id"), listOf(game))
        assertFalse(game.file.exists())
        assertEquals(saved, LibraryStore(temp.root, cache).load(emptySet()))
        assertEquals(game.title, saved.games.single().title)
    }

    @Test fun refreshAndRemovePreserveOtherFoldersAndSharedEntries() {
        val store = LibraryStore(temp.root, File(temp.root, "cache"))
        fun game(id: String) = Game(File(temp.root, "games/$id/game"), id, null, null)
        val a = game("a")
        val b = game("b")
        val one = store.update(store.load(emptySet()), "one", setOf("a", "b"), listOf(a, b))
        val both = store.update(one, "two", setOf("b"), listOf(b))
        assertEquals(listOf(a, b), both.games)
        val removed = store.update(both, "two", null, emptyList())
        assertEquals(listOf(a, b), store.load(emptySet()).games)
        assertEquals(setOf("one"), removed.folders.keys)
        val refreshed = store.update(removed, "one", setOf("a"), listOf(a.copy(title = "new")))
        assertEquals("new", refreshed.games.single().title)
        assertEquals(refreshed, store.load(emptySet()))
        store.update(refreshed, "one", emptySet(), emptyList())
        assertTrue(store.load(emptySet()).games.isEmpty())
        assertTrue(store.load(emptySet()).folders.containsKey("one"))
    }

    @Test fun unsupportedLibraryIsNotOverwrittenOnOpen() {
        val file = temp.newFile("library.json")
        val raw = """{"version":99}"""
        file.writeText(raw)
        val store = LibraryStore(temp.root, File(temp.root, "cache"))
        assertThrows(IllegalArgumentException::class.java) { store.load(emptySet()) }
        assertEquals(raw, file.readText())
    }

    @Test fun scanStatePersistsFileHashTimeAndSkipsUnchangedFiles() {
        val file = File(temp.root, "scan-state.json")
        val state = ScanState(file)
        state.record("game", mapOf(
            "data.xp3" to FileStamp("abc123", 1000L, 42L),
            "system/Config.tjs" to FileStamp("def456", 2000L, 7L),
        ))
        state.save()
        val json = JSONObject(file.readText())
        assertEquals(1, json.getInt("version"))
        val row = json.getJSONObject("games").getJSONObject("game")
        assertEquals("abc123", row.getJSONObject("data.xp3").getString("hash"))
        assertEquals(1000L, row.getJSONObject("data.xp3").getLong("time"))
        assertEquals(42L, row.getJSONObject("data.xp3").getLong("size"))

        val loaded = ScanState(file)
        loaded.load()
        val stamp = loaded.files("game").getValue("data.xp3")
        assertEquals(FileStamp("abc123", 1000L, 42L), stamp)
        assertTrue(stamp.matches(1000L, 42L))
        assertFalse(stamp.matches(1001L, 42L))
        assertFalse(stamp.matches(1000L, 43L))
        assertFalse(FileStamp("abc123", 0L, 42L).matches(0L, 42L))
        assertTrue(loaded.files("missing").isEmpty())
    }

    @Test fun scanStateIgnoresUnreadableOrUnknownState() {
        val file = File(temp.root, "scan-state.json")
        file.writeText("{")
        val state = ScanState(file)
        state.load()
        assertTrue(state.files("game").isEmpty())
        file.writeText("""{"version":2,"games":{"game":{"a":{"hash":"x","time":1,"size":2}}}}""")
        state.load()
        assertTrue(state.files("game").isEmpty())
        state.record("game", mapOf("a" to FileStamp("x", 1L, 2L)))
        state.save()
        assertEquals(1, JSONObject(file.readText()).getInt("version"))
    }
}
