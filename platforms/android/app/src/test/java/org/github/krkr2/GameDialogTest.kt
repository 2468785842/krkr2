package org.github.krkr2

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test
import java.util.Base64

class GameDialogTest {
    private val channel = GameDialogProtocol()
    private var seq = 0L
    private fun event(kind: String, id: Long = 1, generation: Long = 1, session: Long = 87) =
        JSONObject().put("v", 1).put("session", session).put("seq", ++seq)
            .put("event", kind).put("dialog", id).put("generation", generation)

    private fun frame(
        kind: String = "create", id: Long = 1, generation: Long = 1, modeless: Boolean = false,
    ) = event(kind, id, generation).put("modeless", modeless).put("width", 420).put("height", 360)
        .put("items", JSONArray("""[
            {"type":"edit","id":13,"text":"截图"},
            {"type":"button","id":1,"enabled":true},
            {"type":"button","id":2,"enabled":false},
            {"type":"button","id":3,"visible":false}
        ]"""))

    private fun click(key: DialogKey, id: Int) = channel.command(key, "click", id, JSONObject())

    @Test fun modalIsolationAndReopenedGeneration() {
        channel.accept(frame(modeless = true))
        val parent = channel.visible.single().key
        channel.accept(frame(id = 2))
        val child = channel.visible.last().key
        assertNull(click(parent, 1))
        assertNull(click(child, 2))
        assertNull(click(child, 3))
        val confirm = JSONObject(click(child, 1)!!.decodeToString())
        assertEquals(1L, confirm.getLong("request"))
        assertEquals(87L, confirm.getLong("session"))
        assertEquals(2L, confirm.getLong("dialog"))
        assertEquals(1L, confirm.getLong("generation"))
        channel.accept(event("close", 2))
        channel.accept(event("ack").put("request", 1))
        channel.accept(frame(id = 2, generation = 2))
        channel.accept(event("close", 2))
        assertNull(click(child, 1))
        assertEquals(2L, channel.visible.last().key.generation)
        channel.accept(event("close", 2, 2))
        assertEquals(2L, JSONObject(click(parent, 1)!!.decodeToString()).getLong("request"))
        channel.accept(event("exiting"))
        assertFalse(channel.hasDialogs)
    }

    @Test fun activationVisibilityAndRestart() {
        channel.accept(frame(modeless = true))
        channel.accept(frame(id = 2, modeless = true))
        channel.accept(frame("update", modeless = true).put("activate", true))
        val first = channel.visible.last().key
        assertEquals(1L, first.dialog)
        channel.accept(frame("update", modeless = true).put("visible", false))
        assertEquals(2L, channel.visible.single().key.dialog)
        assertNull(click(first, 1))
        seq = 0
        channel.accept(frame().put("session", 99))
        assertFalse(channel.visible.single().key == first)
        assertNull(click(first, 1))
        assertEquals(1L, JSONObject(click(channel.visible.single().key, 1)!!.decodeToString()).getLong("request"))
        channel.accept(event("close", session = 87))
        assertEquals(99, channel.visible.single().key.session)
    }

    @Test fun editingRetainsLatestRequestDuringPreviousAck() {
        channel.accept(frame())
        val key = channel.visible.single().key
        val text = "保存😀・画像"
        for (next in listOf("保存", text)) {
            val command = JSONObject(channel.command(key, "edit", 13,
                JSONObject().put("text", next).put("caret", next.length))!!.decodeToString())
            assertEquals(next, command.getString("text"))
            assertEquals(next.length, command.getInt("caret"))
        }
        channel.accept(event("ack").put("request", 1))
        assertTrue(channel.pendingEdit(key, 13))
        channel.accept(event("ack").put("request", 2))
        assertFalse(channel.pendingEdit(key, 13))
        assertNull(channel.command(key, "edit", 13, JSONObject().put("text", "字".repeat(22000))))
    }

    private fun image(offset: Int, bytes: ByteArray, resource: Boolean = true) =
        event("image").put("width", 2).put("height", 1).put("offset", offset)
            .put("id", 1).put("data", Base64.getEncoder().encodeToString(bytes))
            .also { if (resource) it.put("resource", 1) }

    @Test fun imagesKeepRgbaOrderAndDistinctResourceAndControlKeys() {
        val template = frame()
        val rows = JSONArray("""[{"text":"OK","commands":[{"op":"image","resource":1}]}]""")
        template.getJSONArray("items").getJSONObject(1).put("draw", rows)
        channel.accept(template)
        val red = byteArrayOf(-1, 0, 0, -1)
        val blue = byteArrayOf(0, 0, -1, -128)
        channel.accept(image(0, red))
        assertTrue(channel.visible.single().images.isEmpty())
        channel.accept(image(4, blue))
        channel.accept(image(0, blue + red, resource = false))
        val images = channel.visible.single().images
        assertArrayEquals(intArrayOf(0xffff0000.toInt(), 0x800000ff.toInt()),
            images.getValue(DialogImageKey(resource = 1)).colors)
        assertArrayEquals(intArrayOf(0x800000ff.toInt(), 0xffff0000.toInt()),
            images.getValue(DialogImageKey(control = 1)).colors)
        channel.accept(frame("update"))
        assertEquals(setOf(DialogImageKey(control = 1)), channel.visible.single().images.keys)
        channel.accept(event("close"))
        channel.accept(frame(generation = 2))
        assertTrue(channel.visible.single().images.isEmpty())
    }

    @Test fun damagedChunksAndOversizedImagesAreRejected() {
        channel.accept(frame())
        val bytes = byteArrayOf(0, 0, 0, -1)
        assertThrows(IllegalArgumentException::class.java) {
            channel.accept(image(0, bytes, false).put("width", Int.MAX_VALUE))
        }
        channel.accept(image(0, bytes, false))
        assertThrows(IllegalArgumentException::class.java) {
            channel.accept(image(6, bytes, false))
        }
    }

    @Test fun touchTogglesMultipleAndLongPressExtendsFromAnchor() {
        val widget = DialogWidget(JSONObject("""{
            "id":31,"type":"list","multiple":true,"extended":true,
            "list":["甲","乙","丙","丁"],"anchor":1,"selected":[0,1]}"""))
        val toggle = widget.selection(0, false)
        assertEquals(listOf(1), toggle.getJSONArray("selected").numbers())
        assertEquals(0, toggle.getInt("anchor"))
        val range = widget.selection(3, true)
        assertEquals(listOf(1, 2, 3), range.getJSONArray("selected").numbers())
        assertEquals(1, range.getInt("anchor"))
    }

    @Test fun shortLandscapeImeLeavesRoomForAnEditRow() {
        // 960x540 at 2x, with a 392px keyboard and a 48px gesture inset.
        val ime = DialogViewport((540 - 392 - 48) / 2f)
        assertTrue(ime.compact)
        assertEquals(50f, ime.body)
        assertFalse(DialogViewport(246f).compact)
        for (dp in 48..420) assertTrue(DialogViewport(dp.toFloat()).body >= 48f)
    }

    @Test fun logicalTemplateFitsLandscapeAndScrollsWhenImeReducesHeight() {
        channel.accept(frame())
        val dialog = channel.visible.single()
        val full = DialogLayout.fit(dialog, 780f, 398f, 3f, 1f)
        assertEquals(462f, full.width, .01f)
        assertEquals(full.height, full.viewportHeight)
        val ime = DialogLayout.fit(dialog, 780f, 105f, 3f, 1f)
        assertEquals(full.height, ime.height)
        assertEquals(full.width, ime.width)
        assertEquals(105f, ime.viewportHeight)
        val small = DialogLayout.fit(dialog, 264f, 200f, 2f, 1.5f)
        assertEquals(264f, small.viewportWidth)
        assertTrue(small.width > small.viewportWidth)
        assertTrue(small.height > small.viewportHeight)
    }

    @Test fun variableRowsDropdownAndSimpleComboHaveSeparateGeometry() {
        channel.accept(frame())
        val layout = DialogLayout.fit(channel.visible.single(), 420f, 360f, 2.5f, 1f)
        val data = JSONObject("""{"type":"combo","id":4,"style":2,"h":110,
            "draw":[{"height":20},{"height":26}]}""")
        val drop = DialogWidget(data)
        assertEquals(38, drop.height)
        assertEquals(20f, rowHeight(drop, 0, layout))
        assertEquals(26f, rowHeight(drop, 1, layout))
        assertEquals(110, DialogWidget(data.put("style", 1)).height)
    }

    @Test fun mailboxRetriesInOrderAndCancelsOnlyOnce() {
        val box = DialogMailbox()
        assertEquals(-1, box.post(byteArrayOf(0)))
        box.resume()
        repeat(32) { assertEquals(1, box.post(byteArrayOf(it.toByte()))) }
        assertEquals(0, box.post(byteArrayOf(32)))
        assertArrayEquals(byteArrayOf(0), box.read())
        assertEquals(1, box.post(byteArrayOf(32)))
        repeat(32) { assertArrayEquals(byteArrayOf((it + 1).toByte()), box.read()) }
        assertNull(box.read())
        box.enqueue(byteArrayOf(12))
        box.reset(alive = true, pause = true)
        assertArrayEquals(ByteArray(0), box.poll())
        assertNull(box.poll())
        box.resume()
        assertEquals(1, box.post(byteArrayOf(33)))
        box.enqueue(byteArrayOf(34))
        assertArrayEquals(byteArrayOf(34), box.poll())
        assertArrayEquals(byteArrayOf(33), box.read())
    }

    @Test fun pauseBetweenWindowsKeepsTheActiveSessionSequence() {
        val box = DialogMailbox()
        box.resume()
        channel.accept(frame())
        val key = channel.visible.single().key
        assertNotNull(click(key, 1))
        channel.accept(event("close"))
        channel.accept(event("ack").put("request", 1))
        assertFalse(box.reset(channel.hasDialogs, pause = true))
        assertNull(box.poll())
        box.resume()
        channel.accept(frame(generation = 2))
        val command = JSONObject(click(channel.visible.single().key, 1)!!.decodeToString())
        assertEquals(2L, command.getLong("request"))
        assertEquals(2L, command.getLong("generation"))
    }

    @Test fun byteBudgetAndPendingPauseProtectTheNextSession() {
        val box = DialogMailbox()
        box.resume()
        val frame = ByteArray(1024 * 1024)
        repeat(4) { assertEquals(1, box.post(frame)) }
        assertEquals(0, box.post(byteArrayOf(1)))
        assertTrue(box.reset(alive = false, pause = true))
        assertNull(box.read())
        assertEquals(-1, box.post(frame))
        assertNull(box.poll())
        box.resume()
        assertEquals(1, box.post(frame))
        assertSame(frame, box.read())
    }

    @Test fun overloadedInputRetainsConfirmationAndDoesNotAdvanceRejectedEdits() {
        val box = DialogMailbox()
        box.resume()
        channel.accept(frame())
        val key = channel.visible.single().key
        val full = ByteArray(64 * 1024)
        repeat(15) { assertTrue(box.enqueue(full)) }
        assertNull(channel.command(key, "edit", 13, JSONObject().put("text", "abc")) { box.enqueue(it) })
        assertFalse(channel.pendingEdit(key, 13))
        val click = channel.command(key, "click", 1, JSONObject()) { box.enqueue(it, priority = true) }
        assertEquals(1L, JSONObject(click!!.decodeToString()).getLong("request"))
        repeat(15) { assertSame(full, box.poll()) }
        assertSame(click, box.poll())
        repeat(224) { assertTrue(box.enqueue(byteArrayOf(1))) }
        assertFalse(box.enqueue(byteArrayOf(2)))
        repeat(32) { assertTrue(box.enqueue(byteArrayOf(3), priority = true)) }
        assertFalse(box.enqueue(byteArrayOf(4), priority = true))
    }

    @Test fun verticalProgressFillsFromBottomAndTrackbarIncreasesDownward() {
        val data = JSONObject("""{"id":11,"type":"progress","style":4,"min":-10,"max":30,"pos":0,"page":10}""")
        val progress = DialogRangeMetrics(DialogWidget(data))
        assertTrue(progress.vertical && progress.bottomUp)
        assertEquals(.25f, progress.position, .001f)
        val track = DialogRangeMetrics(DialogWidget(data.put("type", "slider").put("style", 2)))
        assertTrue(track.vertical)
        assertFalse(track.bottomUp)
        assertEquals(-10, track.valueAt(0f, 100f, 20f))
        assertEquals(0, track.valueAt(30f, 100f, 20f))
        assertEquals(30, track.valueAt(100f, 100f, 20f))
    }

    @Test fun scrollbarThumbAndMaximumArePageAware() {
        val data = JSONObject("""{"id":12,"type":"scroll","style":1,"min":10,"max":109,"pos":90,"page":20}""")
        val bar = DialogRangeMetrics(DialogWidget(data))
        assertTrue(bar.vertical)
        assertEquals(40f, bar.thumb(200f, 12f), .001f)
        assertEquals(1f, bar.position, .001f)
        assertEquals(90, bar.valueAt(200f, 200f, 40f))
        val fixed = DialogRangeMetrics(DialogWidget(data.put("page", 100)))
        assertEquals(0L, fixed.travel)
        assertEquals(200f, fixed.thumb(200f, 12f), .001f)
        val full = DialogRangeMetrics(DialogWidget(data.put("page", 0)
            .put("min", Int.MIN_VALUE).put("max", Int.MAX_VALUE)))
        assertEquals(4294967295L, full.travel)
        assertEquals(Int.MAX_VALUE, full.valueAt(100f, 100f, 10f))
    }

    @Test fun tabsUseTopBottomLeftAndRightTemplateEdges() {
        val data = JSONObject("""{"id":13,"type":"tab","w":200,"h":110,"style":0}""")
        fun strip(style: Int) = DialogTabStrip(DialogWidget(data.put("style", style)))
        assertEquals(0, strip(0).y)
        assertEquals(82, strip(2).y)
        assertEquals(0, strip(128).x)
        assertEquals(92, strip(130).x)
        assertEquals(108, strip(130).width)
        data.put("ownerDraw", true).put("itemHeight", 22)
        assertEquals(88, strip(2).y)
    }

    @Test fun listAndDropdownRespectExplicitTopBeforeRevealingCaret() {
        val data = JSONObject("""{"id":14,"type":"list","multiple":true,"topIndex":2,"caret":5}""")
        val state = DialogListPosition()
        assertEquals(2 to true, state.update(DialogWidget(data), 10))
        assertNull(state.update(DialogWidget(data), 10))
        assertEquals(6 to false, state.update(DialogWidget(data.put("caret", 6)), 10))
        data.put("type", "combo").put("multiple", false).put("sel", 1)
        assertEquals(1 to false, state.update(DialogWidget(data), 10))
        assertEquals(0 to true, state.update(DialogWidget(data.put("topIndex", 0)), 10))
    }
}
