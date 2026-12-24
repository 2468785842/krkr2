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

    @Test fun groupByDeepestFolderAndKeepFilesOutsideRemovedFolders() {
        val outer = File(temp.root, "games").apply { mkdirs() }
        val inner = File(outer, "sub").apply { mkdirs() }
        val first = Game(File(outer, "one"), "one", null, null)
        val second = Game(File(inner, "two"), "two", null, null)
        val games = listOf(first, second)
        val folders = listOf(outer.absolutePath, inner.absolutePath)
        val groups = groupGames(folders, games)
        assertEquals(listOf(first), groups[outer.absolutePath])
        assertEquals(listOf(second), groups[inner.absolutePath])
        val innerOnly = groupGames(listOf(inner.absolutePath), games)
        assertEquals(listOf(second), innerOnly[inner.absolutePath])
        assertEquals(listOf(first), innerOnly[null])
    }

    @Test fun exclusionFilters() {
        val flags = listOf(false, true)
        assertEquals(flags, flags.filter(Inclusion.ALL::accepts))
        assertEquals(listOf(false), flags.filter(Inclusion.INCLUDED::accepts))
        assertEquals(listOf(true), flags.filter(Inclusion.EXCLUDED::accepts))
    }

    @Test fun pathContainmentUsesDirectoryBoundaries() {
        val root = File(temp.root, "games")
        assertTrue(isInside(File(root, "a"), root))
        assertTrue(isInside(File(root, "sub/a"), root))
        assertFalse(isInside(File(temp.root, "games2/a"), root))
    }

    @Test fun libraryStoreRefreshAndRemoveKeepSharedFolders() {
        val cache = File(temp.root, "cache")
        val store = LibraryStore(temp.root, cache)
        val left = File(temp.root, "left").apply { mkdirs() }
        val right = File(temp.root, "right").apply { mkdirs() }
        val a = Game(File(left, "game"), "a", null, null)
        val b = Game(File(right, "game"), "b", null, null, "data.xp3")
        val one = store.refresh(store.load(), left.absolutePath, listOf(a))
        val both = store.refresh(one, right.absolutePath, listOf(b))
        assertEquals(listOf(left.absolutePath, right.absolutePath), both.folders)
        assertEquals(listOf(a, b), both.games)
        assertEquals(both, LibraryStore(temp.root, cache).load())
        val refreshed = store.refresh(both, right.absolutePath, listOf(b.copy(title = "new")))
        assertEquals(listOf(a, b.copy(title = "new")), refreshed.games)
        val removed = store.remove(refreshed, left.absolutePath)
        assertEquals(listOf(right.absolutePath), removed.folders)
        assertEquals(listOf(b.copy(title = "new")), removed.games)
        assertEquals(removed, LibraryStore(temp.root, cache).load())
        val cleared = store.refresh(removed, right.absolutePath, emptyList())
        assertTrue(cleared.games.isEmpty())
        assertTrue(cleared.folders.contains(right.absolutePath))
    }

    @Test fun coldStartReadsIndexWithoutGameCopiesOrArtwork() {
        val cache = File(temp.root, "cache")
        val store = LibraryStore(temp.root, cache)
        val initial = store.load()
        assertTrue(initial.games.isEmpty())
        assertTrue(initial.folders.isEmpty())
        val source = File(temp.root, "source").apply { mkdirs() }
        val game = Game(File(source, "game"), "タイトル", File(cache, "cover.img"),
            File(cache, "wide.img"), "main.xp3")
        val saved = store.refresh(initial, source.absolutePath, listOf(game))
        assertFalse(game.file.exists())
        assertEquals(saved, LibraryStore(temp.root, cache).load())
        assertEquals(game.title, saved.games.single().title)
    }

    @Test fun unsupportedLibraryIsNotOverwrittenOnOpen() {
        val file = File(temp.root, "library.json")
        val raw = """{"version":99}"""
        file.writeText(raw)
        val store = LibraryStore(temp.root, File(temp.root, "cache"))
        assertThrows(IllegalArgumentException::class.java) { store.load() }
        assertEquals(raw, file.readText())
    }
}
