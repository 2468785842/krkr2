package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class GameMenuTest {
    @get:Rule val temp = TemporaryFolder()

    @Test fun resolvesStableIdsAcrossReorderingAndDropsInvalidAncestors() {
        val first = JSONObject("""{
            "session":1798707045405021,"window":7,"version":12,"live":["show_fps"],
            "items":[{"id":3,"caption":"Tools","children":[
                {"id":4,"caption":"深色","radio":true,"checked":true,"shortcut":"Ctrl+T"},
                {"id":5,"caption":"-","separator":true}
            ]}]
        }""")
        val menu = GameMenu.parse(first.toString(), null)
        assertEquals(1798707045405021L, menu.session)
        val parent = menu.resolve(listOf(3L)).single()
        assertEquals("深色", parent.children.first().caption)
        assertTrue(parent.children.first().checked)
        assertTrue(parent.children.first().radio)
        assertEquals("Ctrl+T", parent.children.first().shortcut)
        assertFalse(parent.children.last().selectable)
        first.remove("live")
        val item = first.getJSONArray("items").getJSONObject(0)
        first.put("items", JSONArray().put(JSONObject("""{"id":6,"caption":"New"}""")).put(item))
        val moved = GameMenu.parse(first.toString(), menu)
        assertEquals(listOf(parent), moved.resolve(listOf(3L, 4L)))
        assertEquals(setOf("show_fps"), moved.live)
        item.put("enabled", false)
        assertTrue(GameMenu.parse(first.toString(), menu).resolve(listOf(3L)).isEmpty())
        first.put("items", JSONArray())
        assertTrue(GameMenu.parse(first.toString(), menu).resolve(listOf(3L)).isEmpty())
    }

    @Test fun failedRuntimeChangeRestoresInheritanceAndDoesNotTouchOtherGames() {
        val global = LauncherSettings(File(temp.root, "settings.json"), emptyMap<String, Any>())
        global.save("setting_fps_limit", "60")
        val config = global.forGame("A")
        val transaction = GameSettingsTransaction()
        val option = Setting("fps_limit", "positive integer", "60")
        assertTrue(transaction.submit(config, listOf(option), { config.save("setting_fps_limit", "30") }) {
            assertArrayEquals(arrayOf("fps_limit", "30"), it)
            true
        })
        assertTrue(transaction.pending)
        assertFalse(transaction.submit(config, listOf(option), { fail() }) { true })
        assertEquals("30", global.forGame("A").read("setting_fps_limit", ""))
        assertFalse(global.forGame("B").independent)
        transaction.complete(false)
        assertFalse(config.independent)
        assertFalse(global.forGame("A").independent)
        assertEquals("60", config.read("setting_fps_limit", ""))
    }

    @Test fun globalRestoreIsABatchAndFailureRetainsIndependentSnapshot() {
        val global = LauncherSettings(File(temp.root, "settings.json"), emptyMap<String, Any>())
        val config = global.forGame("A")
        config.save("setting_show_fps", "1")
        config.save("launchFile", "main.xp3")
        val options = engineOptions(arrayOf(
            "user_language\t--user-language\tlocale\t",
            "show_fps\t--show-fps\tbool\tfalse",
            "fps_limit\t--fps-limit\tpositive integer\t60",
        ))
        val transaction = GameSettingsTransaction()
        assertFalse(transaction.submit(config, options, config::reset) {
            assertArrayEquals(arrayOf("show_fps", "false", "fps_limit", "60"), it)
            false
        })
        assertEquals("main.xp3", global.forGame("A").read("launchFile", ""))
        assertTrue(config.independent)
        assertTrue(transaction.submit(config, options, config::reset) { true })
        transaction.complete(true)
        assertFalse(global.forGame("A").independent)
    }

    @Test fun failedWriteNeverQueuesRuntimeChanges() {
        val global = LauncherSettings(File(temp.root, "settings.json"), emptyMap<String, Any>())
        val config = global.forGame("A")
        File(temp.root, "launcher-data").createNewFile()
        val transaction = GameSettingsTransaction()
        assertThrows(java.io.IOException::class.java) {
            transaction.submit(config, listOf(Setting("show_fps", "bool", "false")),
                { config.save("setting_show_fps", "1") }) {
                fail()
                true
            }
        }
        assertFalse(transaction.pending)
        assertFalse(config.independent)
    }
}
