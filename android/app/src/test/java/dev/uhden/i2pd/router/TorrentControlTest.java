/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentControlTest.
 *
 * Pure-JVM tests for the torrent control protocol decoder and magnet
 * builder, covering UTF-8 escapes, declared-length mismatches,
 * duplicate fields and rejected input. No native library is loaded.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import java.nio.charset.StandardCharsets;
import org.junit.Test;

public class TorrentControlTest {
    @Test
    public void payloadGrantMatchesTheOriginalSessionRowAndHash() {
        String hash = "ab".repeat(20);
        var target = new TorrentControl.PayloadTarget(2, "Túnel", "7", hash, 23);
        assertTrue(target.inSession(2, "Túnel"));
        assertFalse(target.inSession(3, "Túnel"));
        assertFalse(target.inSession(2, "túnel"));
        assertThrows(IllegalArgumentException.class,
                () -> new TorrentControl.PayloadTarget(2, "Túnel", "07", hash, 23));
        assertThrows(IllegalArgumentException.class,
                () -> new TorrentControl.PayloadTarget(2, "Túnel", "7", hash, 0));
        var fields = java.util.Map.of("torrent.tunnel.index", "2", "torrent.tunnel.name", "Túnel",
                "detail.id", "7", "detail.hash", "AB".repeat(20), "detail.listRevision", "23");
        assertTrue(target.matches(fields));
        for (String key : fields.keySet()) {
            var stale = new java.util.HashMap<>(fields);
            stale.remove(key);
            assertFalse(target.matches(stale));
            stale.put(key, switch (key) {
                case "torrent.tunnel.index" -> "3";
                case "torrent.tunnel.name" -> "Other";
                case "detail.id" -> "8";
                case "detail.listRevision" -> "24";
                default -> "bc".repeat(20);
            });
            assertFalse(target.matches(stale));
        }
    }

    @Test
    public void payloadGrantRechecksTheNativeRowAndRequestAfterPicking() {
        String hash = "ab".repeat(20);
        var target = new TorrentControl.PayloadTarget(2, "Túnel", "7", hash, 23);
        String payload = "torrent.tunnel.index=2\ntorrent.tunnel.name=Túnel\n"
                + "detail.id=7\ndetail.hash=" + hash + "\ndetail.listRevision=23\n"
                + "detail.status=stopped\ndetail.recoveryHeld=0\ndetail.checkActive=0\n";
        assertTrue(target.confirm(() -> true, request -> {
            assertEquals("I2PDTUI/1 TORRENT-DETAIL 2 7", new String(request, StandardCharsets.UTF_8));
            return frame(payload);
        }));
        assertFalse(target.confirm(() -> true,
                request -> frame(payload.replace(hash, "cd".repeat(20)))));
        assertFalse(target.confirm(() -> true,
                request -> frame(payload.replace("listRevision=23", "listRevision=24"))));
        assertFalse(target.confirm(() -> true,
                request -> frame(payload.replace("listRevision", "policyRevision"))));
        for (String stale : java.util.List.of(payload.replace("stopped", "downloading"),
                     payload.replace("recoveryHeld=0", "recoveryHeld=1"),
                     payload.replace("checkActive=0", "checkActive=1"),
                     payload.replace("detail.checkActive=0\n", "")))
            assertFalse(target.confirm(() -> true, request -> frame(stale)));
        assertFalse(target.confirm(() -> false, request -> {
            throw new AssertionError("Retired request reached the native lookup");
        }));
        var active = new java.util.concurrent.atomic.AtomicBoolean(true);
        assertFalse(target.confirm(active::get, request -> {
            active.set(false);
            return frame(payload);
        }));
        assertThrows(IllegalArgumentException.class,
                () -> target.confirm(() -> true, request -> frame(payload + "detail.id=8\n")));
        assertThrows(IllegalArgumentException.class, () -> target.confirm(
                () -> true, request -> "I2PDTUI/1 ERR 6 14\nrouter stopped"));
    }

    @Test
    public void filePriorityBatchKeepsAbsoluteIndicesAndOneRevision() {
        var page = new TorrentControl.Page(TorrentControl.Section.FILES, 1001, 992, 9, 0, 53);
        var chosen = new java.util.TreeSet<>(java.util.List.of(0, 1000));
        assertEquals("TORRENT-FILES-SET 2 7 53 files 0:2 1000:2",
                page.priorities(2, "7", chosen, 2, false));
        assertEquals("TORRENT-FILES-SET 2 7 53 folder 1000:0",
                page.priorities(2, "7", java.util.Set.of(1000), 0, true));
        assertThrows(
                IllegalArgumentException.class, () -> page.priorities(2, "7", chosen, 2, true));
        assertThrows(IllegalArgumentException.class,
                () -> page.priorities(2, "7", java.util.Set.of(0), 1, true));
        chosen.add(1001);
        assertThrows(
                IllegalArgumentException.class, () -> page.priorities(2, "7", chosen, 2, false));
    }

    @Test
    public void trackerChangesUseOneRevisionAndNeverEchoAStoredUrl() {
        assertEquals("TORRENT-TRACKER-EDIT 0 7 11 2 0 1",
                TorrentControl.editTracker(0, "7", 11, 2, 0, true, false, ""));
        assertEquals("TORRENT-TRACKER-EDIT 0 7 11 2 0 2",
                TorrentControl.editTracker(0, "7", 11, 2, 0, false, true, ""));
        assertEquals("TORRENT-TRACKER-EDIT 0 7 11 2 1 1 http://a.i2p/announce",
                TorrentControl.editTracker(0, "7", 11, 2, 1, true, false, "http://a.i2p/announce"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.editTracker(0, "7", 11, 0, 0, true, false, ""));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.editTracker(0, "7", 0, 2, 0, true, false, ""));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.editTracker(
                                0, "7", 11, 2, 0, true, false, "http://localhost/"));
    }

    @Test
    public void verificationProgressIsScopedAndMonotone() {
        var fields = new java.util.HashMap<>(java.util.Map.of("detail.checkJob", "3",
                "detail.checkActive", "1", "detail.checkTotal", "8", "detail.checkDone", "2",
                "detail.checkInvalid", "1", "detail.checkErrors", "1"));
        var first = TorrentControl.Check.read(fields);
        fields.put("detail.checkDone", "8");
        fields.put("detail.checkActive", "0");
        var last = TorrentControl.Check.read(fields);
        org.junit.Assert.assertTrue(last.follows(first));
        org.junit.Assert.assertFalse(first.follows(last));
        fields.put("detail.checkJob", "4");
        org.junit.Assert.assertFalse(TorrentControl.Check.read(fields).follows(first));
        fields.put("detail.checkErrors", "8");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.Check.read(fields));
    }

    @Test
    public void orderedQueryPinsCursorAndNeverRepeatsFilter() {
        var first = new TorrentControl.ListQuery(3, 0, 0);
        assertEquals("TORRENT-PAGE 3 0 list 0 16 0 0 ratio desc two words",
                first.ordered("ratio", true, "two words"));
        assertTrue(TorrentControl.ListQuery.validFilter("ñ".repeat(128)));
        assertThrows(IllegalArgumentException.class,
                () -> first.ordered("name", false, "ñ".repeat(129)));
        assertThrows(IllegalArgumentException.class, () -> first.ordered("name", false, "a\nb"));
        assertThrows(IllegalArgumentException.class, () -> first.ordered("unknown", false, ""));
        var next = new TorrentControl.ListQuery(3, 16, 42, 789);
        assertEquals(
                "TORRENT-PAGE 3 0 list 16 16 42 789 ratio desc", next.ordered("ratio", true, ""));
        assertThrows(
                IllegalArgumentException.class, () -> next.ordered("ratio", true, "two words"));
        var page = new TorrentControl.Page(TorrentControl.Section.LIST, 17, 16, 1, 0, 42);
        assertEquals(789, next.resultCursor(java.util.Map.of("page.cursor", "789"), page));
        assertThrows(IllegalArgumentException.class,
                () -> next.resultCursor(java.util.Map.of("page.cursor", "790"), page));
        assertThrows(
                IllegalArgumentException.class, () -> next.resultCursor(java.util.Map.of(), page));
        var empty = new TorrentControl.Page(TorrentControl.Section.LIST, 0, 0, 0, 0, 42);
        assertEquals(0, next.resultCursor(java.util.Map.of("page.stale", "1"), empty));
        assertEquals(64, TorrentControl.ListQuery.jump(5, 65));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.ListQuery.jump(5, 64));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.ListQuery.jump(Integer.MAX_VALUE, 17));
    }

    @Test
    public void listQueryRequiresOwnerAndWindowBeforeRendering() {
        var query = new TorrentControl.ListQuery(3, 16, 42);
        assertEquals("TORRENT-PAGE 3 0 list 16 16 42", query.command());
        var fields = new java.util.HashMap<>(java.util.Map.of("torrent.tunnel.index", "3",
                "torrent.count", "1", "torrent.0.index", "16", "page.total", "17", "page.offset",
                "16", "page.count", "1", "page.next", "0", "page.revision", "42"));
        assertEquals(16, query.read(3, fields).offset());
        assertThrows(IllegalArgumentException.class, () -> query.read(4, fields));
        fields.put("torrent.tunnel.index", "4");
        assertThrows(IllegalArgumentException.class, () -> query.read(3, fields));
        fields.put("torrent.tunnel.index", "3");
        fields.put("torrent.count", "0");
        assertThrows(IllegalArgumentException.class, () -> query.read(3, fields));
        fields.put("torrent.count", "1");
        fields.put("page.revision", "43");
        assertThrows(IllegalArgumentException.class, () -> query.read(3, fields));
        fields.put("page.stale", "1");
        assertThrows(IllegalArgumentException.class, () -> query.read(3, fields));
        fields.put("page.total", "1");
        fields.put("page.offset", "0");
        fields.put("torrent.0.index", "0");
        assertEquals(43, query.read(3, fields).revision());
        fields.remove("page.stale");
        assertThrows(IllegalArgumentException.class, () -> query.read(3, fields));
    }

    @Test
    public void filePageUsesAbsoluteIndexAndCapturedRevision() {
        var files = TorrentControl.Section.FILES;
        assertEquals("TORRENT-PAGE 1 7 files 1000 16 42", files.query(1, "7", 1000, 42));
        var fields = new java.util.HashMap<>(
                java.util.Map.of("page.total", "1001", "page.offset", "1000", "page.count", "1",
                        "page.next", "0", "page.revision", "42", "file.0.index", "1000"));
        var page = TorrentControl.Page.read(files, fields);
        assertEquals("TORRENT-FILE-SET 1 7 42 1000 2", page.setPriority(1, "7", 0, 2));
        assertThrows(IllegalArgumentException.class, () -> page.setPriority(1, "7", 1, 1));
        assertThrows(IllegalArgumentException.class, () -> files.query(1, "7", 1000, 0));
        fields.put("file.0.index", "0");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.Page.read(files, fields));
        fields.put("page.offset", "2147483647");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.Page.read(files, fields));
    }

    @Test
    public void catalogKeepsRevisionAndRejectsCredentialFields() {
        var catalog = TorrentControl.Catalog.read(
                java.util.Map.of("catalog.revision", "27", "catalog.pending", "0", "catalog.count",
                        "1", "catalog.0", "http://test.i2p/announce", "catalog.0.id", "7",
                        "catalog.0.label", "Test", "catalog.0.scope", "private"));
        assertEquals("TORRENT-CATALOG 0 27 put 7 manual Test http://test.i2p/announce",
                catalog.put(0,
                        new TorrentControl.CatalogEntry(
                                7, "manual", "Test", "http://test.i2p/announce")));
        var addresses = new String[] {"http://TEST.i2p:80/announce"};
        catalog.checkSelection(addresses, true, 27);
        assertThrows(
                IllegalArgumentException.class, () -> catalog.checkSelection(addresses, false, 27));
        assertThrows(
                IllegalArgumentException.class, () -> catalog.checkSelection(addresses, true, 28));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> catalog.put(0,
                                new TorrentControl.CatalogEntry(
                                        0, "common", "Test", "http://other.i2p/announce")));
        assertEquals("TORRENT-CATALOG 0 27 remove 0", catalog.edit(0, 0, ""));
        assertThrows(IllegalArgumentException.class, () -> catalog.edit(0, 1, ""));
        assertThrows(IllegalArgumentException.class,
                () -> catalog.edit(0, -1, "http://test.i2p/announce?a=b"));
    }

    @Test
    public void searchMovesOnlyPastUnmatchedPagesOfOneRevision() {
        var list = TorrentControl.Section.LIST;
        var first = new TorrentControl.Page(list, 33, 0, 16, 16, 7);
        var middle = new TorrentControl.Page(list, 33, 16, 16, 32, 7);
        var last = new TorrentControl.Page(list, 33, 32, 1, 0, 7);
        assertEquals(16, first.continuation(1, false));
        assertEquals(32, middle.continuation(1, false));
        assertEquals(0, middle.continuation(-1, false));
        assertEquals(-1, middle.continuation(1, true));
        assertEquals(-1, middle.continuation(0, false));
        assertEquals(-1, first.continuation(-1, false));
        assertEquals(-1, last.continuation(1, false));
        assertEquals(true, last.matches(32, 7));
        assertEquals(false, last.matches(32, 8));
        assertEquals(false, last.matches(16, 7));
        var duplicate = java.util.Map.of("torrent.0.id", "1", "torrent.1.id", "1");
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.visible(duplicate, 2, "no match", true));
    }

    @Test
    public void batchFreezesCrossPageIdsAndRequiresAllResults() {
        var marked = new java.util.LinkedHashSet<>(java.util.List.of("17", "2", "33"));
        var batch = new TorrentControl.Batch(1, 42, true, marked);
        assertEquals("TORRENT-BATCH 1 42 start 2 17 33", batch.command());
        assertEquals(true, batch.current(1, 42, marked));
        assertEquals(false, batch.current(1, 43, marked));
        assertEquals(false, batch.current(0, 42, marked));
        marked.remove("2");
        assertEquals(false, batch.current(1, 42, marked));
        assertEquals("TORRENT-BATCH 1 42 start 2 17 33", batch.command());
        var fields = new java.util.HashMap<>(TorrentControl.reply(batch.command(),
                frame("result=ok\ntunnel=1\nid=0\nbatch.revision=42\n"
                        + "batch.outcomes=2:accepted 17:unchanged 33:missing\nbatch.failed=33\n")));
        var report = batch.report(fields);
        assertEquals(true, report.get("2").confirmed());
        assertEquals(true, report.get("17").confirmed());
        assertEquals(false, report.get("33").confirmed());
        fields.remove("batch.failed");
        assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        fields.put("batch.failed", "2 33");
        assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        fields.put("batch.outcomes", "2:accepted 17:unchanged 33:accepted");
        assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        fields.remove("batch.failed");
        assertEquals(3, batch.report(fields).size());
        fields.put("batch.outcomes", "2:busy 17:unknown 33:blocked");
        fields.put("batch.failed", "2 17 33");
        for (var outcome : batch.report(fields).values())
            assertEquals(false, outcome.confirmed());
        fields.put("batch.revision", "43");
        assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        fields.put("batch.revision", "42");
        fields.put("tunnel", "0");
        assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        fields.put("tunnel", "1");
        for (String invalid : java.util.List.of("", "2:accepted 17:busy",
                     "2:busy 2:blocked 33:busy", "2:busy 17:other 33:busy",
                     "2:busy 17:busy 34:accepted", "2:busy 33:busy 17:busy")) {
            fields.put("batch.outcomes", invalid);
            assertThrows(IllegalArgumentException.class, () -> batch.report(fields));
        }
    }

    @Test
    public void onlyMarkedIdsEnterBatch() {
        var fields = java.util.Map.of("torrent.0.id", "1", "torrent.0.name", "Zoo", "torrent.1.id",
                "2", "torrent.1.name", "apple");
        assertEquals(2, TorrentControl.visible(fields, 2, "", false).size());
        assertEquals("2", TorrentControl.visible(fields, 2, "", true).get(0).id());
        assertEquals("1", TorrentControl.visible(fields, 2, "ZOO", false).get(0).id());
        assertEquals("TORRENT-BATCH 1 7 stop 17",
                TorrentControl.batch(1, 7, false, java.util.Set.of("17")));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.batch(0, 0, true, java.util.Set.of("1")));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.batch(0, 2, true, java.util.Set.of()));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.batch(0, 2, true, java.util.Set.of("1", "01")));
    }

    @Test
    public void transferPolicyPreservesUnsignedHistoryAndRevision() {
        var fields = new java.util.HashMap<>(java.util.Map.of("detail.policyRevision", "11",
                "detail.inOrder", "0", "detail.historyEnabled", "1", "detail.uploadedHistory",
                "18446744073709551615", "detail.activityHour", "1", "detail.uploaded", "42",
                "detail.settingsPending", "0", "detail.settingsError", "0"));
        fields.put("detail.addedHour", "1");
        fields.put("detail.completedHour", "2");
        var policy = TorrentControl.TransferPolicy.read(fields);
        assertEquals("1", policy.added());
        assertEquals("2", policy.completed());
        assertEquals("18446744073709551615", policy.uploaded());
        assertEquals("TORRENT-POLICY 0 7 11 sequence-on", policy.command(0, "7", 0));
        assertEquals("TORRENT-POLICY 0 7 11 history-off", policy.command(0, "7", 1));
        assertEquals("TORRENT-POLICY 0 7 11 history-clear", policy.command(0, "7", 2));
        assertEquals("TORRENT-POLICY 0 7 11 rating 98 0", policy.rate(0, "7", "98", 0));
        for (int mask = 0; mask <= 3; mask++)
            assertEquals("TORRENT-POLICY 0 7 11 comment-view " + mask,
                    policy.commentView(0, "7", (mask & 1) != 0, (mask & 2) != 0));
        assertThrows(IllegalArgumentException.class, () -> policy.commentView(0, "0", true, true));
        assertThrows(IllegalArgumentException.class, () -> policy.rate(0, "7", "0", 2));
        assertThrows(IllegalArgumentException.class, () -> policy.rate(0, "7", "98", 6));
        fields.put("detail.activityHour", "-1");
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.TransferPolicy.read(fields));
        fields.put("detail.activityHour", "2");
        fields.put("detail.policyRevision", "0");
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.TransferPolicy.read(fields));
    }

    @Test
    public void idlePolicyRequiresExclusiveOwnerOrDeactivation() {
        var fields = new java.util.HashMap<>(
                java.util.Map.of("session.idleRevision", "33", "session.idleAvailable", "0",
                        "session.demand", "active", "session.idleEnabled", "0"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.IdlePolicy.read(fields).toggle(0));
        fields.put("session.idleAvailable", "1");
        assertEquals("TORRENT-IDLE 0 33 on", TorrentControl.IdlePolicy.read(fields).toggle(0));
        fields.put("session.idleEnabled", "1");
        fields.put("session.idleAvailable", "0");
        assertEquals("TORRENT-IDLE 0 33 off", TorrentControl.IdlePolicy.read(fields).toggle(0));
        fields.put("session.demand", "unknown");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.IdlePolicy.read(fields));
    }

    @Test
    public void fetchRequiresI2pAndConfirmedPreview() {
        var job = TorrentControl.Fetch.read(
                java.util.Map.of("fetch.job", "17", "fetch.phase", "idle"));
        assertEquals("TORRENT-FETCH 0 17 http://a.i2p/b", job.start(0, "http://a.i2p/b"));
        for (String bad : new String[] {"http://a.org/b", "http://x@a.i2p/b", "http://a.i2p/b?x"})
            assertThrows(IllegalArgumentException.class, () -> job.start(0, bad));
        assertThrows(IllegalArgumentException.class, () -> job.finish(0, true));
        var preview = TorrentControl.Fetch.read(
                java.util.Map.of("fetch.job", "18", "fetch.phase", "ready", "fetch.host", "a.i2p",
                        "fetch.bytes", "20", "fetch.payload", "30", "fetch.hash", "a".repeat(40)));
        assertEquals("TORRENT-FETCH-CONFIRM 0 18", preview.finish(0, true));
        assertEquals("TORRENT-FETCH-CANCEL 0 18", preview.finish(0, false));
    }

    @Test
    public void webSourcesBindToPolicyAndPage() {
        var section = TorrentControl.Section.WEB;
        assertEquals("TORRENT-PAGE 1 4 web 16 16 19", section.query(1, "4", 16, 19));
        var page = new TorrentControl.Page(section, 17, 16, 1, 0, 19);
        var fields = new java.util.HashMap<>(java.util.Map.of("detail.policyRevision", "19",
                "detail.webHost", "site.i2p:8080", "detail.private", "0", "detail.webActive", "0",
                "detail.webEnabled", "1", "detail.webSlot", "1", "detail.webTotal", "17",
                "web.0.slot", "17", "web.0.host", "other.i2p", "web.0.retry", "15"));
        var item = TorrentControl.WebChoice.read(page, fields, 0);
        assertEquals(15, item.retrySeconds());
        assertEquals("TORRENT-POLICY 1 4 19 web-select 17", item.command(1, "4"));
        fields.put("detail.webSlot", "17");
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.WebChoice.read(page, fields, 0));
        fields.put("detail.webHost", "other.i2p");
        assertEquals("TORRENT-POLICY 1 4 19 web-off",
                TorrentControl.WebChoice.read(page, fields, 0).command(1, "4"));
        fields.put("web.0.host", "other.i2p/path");
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.WebChoice.read(page, fields, 0));
        fields.put("web.0.host", "other.i2p");
        fields.put("detail.policyRevision", "20");
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.WebChoice.read(page, fields, 0));
    }

    @Test
    public void webSeedRejectsPrivateOrMissingOrigin() {
        var fields = new java.util.HashMap<>(
                java.util.Map.of("detail.policyRevision", "19", "detail.webHost", "site.i2p:8080",
                        "detail.private", "0", "detail.webActive", "0", "detail.webEnabled", "0"));
        assertEquals("TORRENT-POLICY 1 4 19 web-on",
                TorrentControl.WebSource.read(fields).toggle(1, "4"));
        fields.put("detail.private", "1");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.WebSource.read(fields));
        fields.put("detail.private", "0");
        fields.remove("detail.webHost");
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.WebSource.read(fields));
    }

    @Test
    public void sessionPeerBudgetRequiresRevisionAndCompleteCounters() {
        var fields = new java.util.HashMap<>(
                java.util.Map.of("session.peerCeiling", "40", "session.minEffective", "4",
                        "session.maxEffective", "16", "session.metadataUploaded",
                        "18446744073709551615", "session.metadataRejected", "2"));
        var budget = TorrentControl.PeerBudget.read(fields, true);
        assertEquals(4, budget.minimum());
        assertEquals(16, budget.maximum());
        assertEquals("18446744073709551615", budget.sent());
        assertEquals(
                "TORRENT-LIMITS-SET 1 4 0 1 2 40", budget.update(1, 4, false, "0", "1", "2", "40"));
        assertEquals(
                "TORRENT-LIMITS-SAVE 1 4 0 1 2 1", budget.update(1, 4, true, "0", "1", "2", "1"));
        for (String invalid : new String[] {"0", "41", "2 4", "-1"})
            assertThrows(IllegalArgumentException.class,
                    () -> budget.update(1, 4, true, "0", "1", "2", invalid));
        assertThrows(IllegalArgumentException.class,
                () -> budget.update(1, 0, false, "0", "1", "2", "1"));
        fields.put("session.minEffective", "0");
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.PeerBudget.read(fields, true));
        fields.put("session.maxEffective", "0");
        assertEquals(0, TorrentControl.PeerBudget.read(fields, true).maximum());
        fields.remove("session.metadataRejected");
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.PeerBudget.read(fields, true));
        var detail = TorrentControl.PeerBudget.read(
                java.util.Map.of("detail.effectivePeers", "6", "detail.metadataUploaded", "65536",
                        "detail.metadataRejected", "3"),
                false);
        assertEquals(6, detail.maximum());
        assertEquals("3", detail.rejected());
    }

    @Test
    public void sessionLimitsRequireBoundedDecimalFields() {
        var snapshot = TorrentControl.SessionLimits.read(
                java.util.Map.of("session.downloadKiB", "0", "session.uploadKiB", "1048576",
                        "session.uploadSlots", "200", "session.activeUploadSlots", "2"));
        assertEquals(2, snapshot.active());
        assertEquals(
                "TORRENT-STARTUP 1 77 pause", TorrentControl.SessionLimits.startup(1, 77, "pause"));
        assertEquals("TORRENT-STARTUP 1 77 history-on",
                TorrentControl.SessionLimits.startup(1, 77, "history-on"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.SessionLimits.startup(1, 77, "history"));
        assertEquals("TORRENT-LIMITS-SAVE 1 42 3 4 5",
                TorrentControl.SessionLimits.save(1, 42, "3", "4", "5"));
        assertEquals("TORRENT-LIMITS 1 0 1048576 200",
                TorrentControl.SessionLimits.command(1, "0", "1048576", "200"));
        for (String bad : new String[] {"", "-1", "2 4", "1048577", "٣", "12345678"})
            assertThrows(TorrentControl.UserMessageException.class,
                    () -> TorrentControl.SessionLimits.command(1, bad, "1", "1"));
        for (String slots : new String[] {"0", "201"})
            assertThrows(TorrentControl.UserMessageException.class,
                    () -> TorrentControl.SessionLimits.command(1, "0", "0", slots));
        assertThrows(TorrentControl.UserMessageException.class,
                ()
                        -> TorrentControl.SessionLimits.read(
                                java.util.Map.of("session.uploadSlots", "1")));
    }

    @Test
    public void admissionTotalsRequireBothFields() {
        var stats =
                TorrentControl.ProtocolRefusals.read(java.util.Map.of("session.protocolRejected",
                        "18446744073709551615", "session.protocolWindowSeconds", "900"));
        assertEquals("18446744073709551615", stats.total());
        assertEquals(900, stats.seconds());
        assertEquals(null, TorrentControl.ProtocolRefusals.read(java.util.Map.of()));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.ProtocolRefusals.read(
                                java.util.Map.of("session.protocolRejected", "1")));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.ProtocolRefusals.read(
                                java.util.Map.of("session.protocolRejected", "18446744073709551616",
                                        "session.protocolWindowSeconds", "900")));
    }

    private String frame(String payload) {
        return "I2PDTUI/1 OK " + payload.getBytes(StandardCharsets.UTF_8).length + "\n" + payload;
    }

    @Test
    public void decodesBoundedUtf8AndEscapes() {
        assertEquals(
                "pièce\nfile", TorrentControl.fields(frame("name=pièce\\nfile\n")).get("name"));
        assertEquals("\\x", TorrentControl.unescape("\\x"));
        assertEquals(0, TorrentControl.fields(frame("")).size());
    }

    @Test
    public void matchingReceiptsAreRequiredOnlyForWrites() {
        String read = frame("page.count=0\n");
        assertEquals("0", TorrentControl.reply("TORRENT-PAGE 3 0 list 0 16 0", read).get("page.count"));
        assertEquals("0", TorrentControl.reply("TORRENT-MAGNET 3 5 1 1", read).get("page.count"));
        String write = "TORRENT-PAUSE 3 5";
        String ok = "result=ok\ntunnel=3\nid=5\n";
        assertEquals("5", TorrentControl.reply(write, frame(ok)).get("id"));
        assertEquals(R.string.torrent_invalid_response,
                rejectionResource(() -> TorrentControl.reply("TORRENT-DETAIL 3 5",
                        frame("result=error\ntunnel=3\nid=5\npage.stale=1\n"))));
        for (String invalid : new String[] {"", "page.count=0\n", "result=ok\ntunnel=3\n",
                     ok.replace("tunnel=3", "tunnel=0"), ok.substring(0, ok.length() - 1),
                     ok + "\n", ok.replace("result=ok", "result=accepted"), ok + "code=ok\n",
                     ok + "outcome=started\n", ok + "command.unknown=1\n",
                     ok + "message=command outcome unknown\n", ok + "bad name=x\n",
                     ok + "result=error\n", ok + "tunnel=3\n", ok + "admin=peertest\n"})
            assertEquals(R.string.torrent_command_unknown,
                    rejectionResource(() -> TorrentControl.reply(write, frame(invalid))));
    }

    @Test
    public void staleAndSuccessfulWritesRequireTheOriginalTransfer() {
        String command = "TORRENT-REMOVE 3 5 if-revision 7";
        String ok = "result=ok\ntunnel=3\nid=5\n";
        String stale = "result=error\ntunnel=3\nid=5\npage.stale=1\n";
        assertEquals("5", TorrentControl.reply(command, frame(ok)).get("id"));
        assertEquals(R.string.torrent_page_stale,
                rejectionResource(() -> TorrentControl.reply(command, frame(stale))));
        for (String invalid : new String[] {ok.replace("id=5", "id=6"), ok + "page.stale=1\n",
                     ok + "batch.failed=5\n", ok + "result=error\n", ok + "command.unknown=1\n",
                     stale.replace("id=5", "id=6"), stale.replace("tunnel=3", "tunnel=1"),
                     stale.replace("stale=1", "stale=0"), stale + "command.unknown=1\n",
                     stale + "outcome=started\n", stale + "message=command outcome unknown\n"})
            assertEquals(R.string.torrent_command_unknown,
                    rejectionResource(() -> TorrentControl.reply(command, frame(invalid))));
        String session = frame("result=ok\ntunnel=3\nid=0\n");
        assertEquals("0", TorrentControl.reply("TORRENT-START-ALL 3", session).get("id"));
        assertEquals(R.string.torrent_command_unknown,
                rejectionResource(() -> TorrentControl.reply("TORRENT-START-ALL 3", frame(ok))));
        assertEquals(R.string.torrent_command_unknown,
                rejectionResource(() -> TorrentControl.reply("TORRENT-ADD-FILE 3 file", session)));
        assertEquals(R.string.torrent_command_unknown,
                rejectionResource(() -> TorrentControl.reply("TORRENT-INBOX 3 1 scan", session)));
    }

    @Test
    public void importsDistinguishAdmissionFailureFromLostReplies() {
        String imported = "result=ok\ntunnel=0\nid=1\n";
        assertEquals("1", TorrentControl.receipt("0", frame(imported)).get("id"));
        assertEquals("1", TorrentControl.reply("TORRENT-FETCH-CONFIRM 0 7", frame(imported)).get("id"));
        for (String response : new String[] {null, "", "I2PDTUI/1 ERR 6 14\nrouter stopped",
                     "I2PDTUI/1 ERR 6 14\ncontrol failed", "I2PDTUI/1 ERR 6 13\nimport failed",
                     "I2PDTUI/1 OK 1\n",
                     frame(imported + "id=1\n"), frame(imported.replace("id=1", "id=0")),
                     frame(imported.replace("id=1", "id=2147483648")),
                     frame(imported.replace("tunnel=0", "tunnel=1")),
                     frame("result=error\ntunnel=0\nid=0\ncommand.unknown=1\n"),
                     frame("result=error\ntunnel=0\nid=0\nmessage=command outcome unknown\n")})
            assertEquals(R.string.torrent_command_unknown,
                    rejectionResource(() -> TorrentControl.receipt("0", response)));
        assertEquals(R.string.torrent_operation_failed_generic,
                rejectionResource(() -> TorrentControl.receipt("0", "I2PDTUI/1 ERR 4 13\nimport failed")));
        assertEquals(R.string.torrent_operation_failed_generic,
                rejectionResource(() -> TorrentControl.receipt("0",
                        frame("result=error\ntunnel=0\nid=0\nmessage=unrecognized provider text\n"))));
    }

    @Test
    public void rejectsMalformedLengthsAndDuplicateKeys() {
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.fields("I2PDTUI/1 OK 999999\nx=y\n"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.fields("I2PDTUI/1 OK 4\nx=y\nextra"));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.fields(frame("x=y\nx=z\n")));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.fields("I2PDTUI/1 OK -1\n"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.fields("I2PDTUI/1 ERR 4 4\nnope"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.fields(frame("result=error\nmessage=Invalid magnet\n")));
    }

    @Test
    public void magnetPreviewRequiresSelectedSourcesAndRevision() {
        String hash = "a".repeat(40);
        // The daemon's TORRENTS snapshot already appends &xl=<total>.
        String base = "magnet:?xt=urn:btih:" + hash + "&dn=A%26B&xl=5";
        var fields = new java.util.HashMap<>(java.util.Map.of(
                "id", "3", "hash", hash, "magnet", base, "private", "0", "total", "5"));
        var row = TorrentRow.from(fields, "");
        assertTrue(TorrentControl.minimalMagnet(row));
        assertTrue(TorrentControl.minimalMagnet(TorrentRow.from(
                new java.util.HashMap<>(java.util.Map.of("id", "3", "hash", hash, "magnet",
                        "magnet:?xt=urn:btih:" + hash, "private", "0", "total", "5")),
                "")));
        assertTrue(!TorrentControl.minimalMagnet(TorrentRow.from(
                new java.util.HashMap<>(java.util.Map.of("id", "3", "hash", hash, "magnet",
                        "magnet:?xt=urn:btih:" + hash + "&xl=4", "private", "0", "total", "5")),
                "")));
        var slots = new java.util.LinkedHashSet<>(java.util.List.of(2, 1));
        assertEquals("TORRENT-MAGNET 0 3 77 2 1", TorrentControl.previewMagnet(0, "3", 77, slots));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.previewMagnet(0, "3", 0, slots));
        slots.add(513);
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.previewMagnet(0, "3", 77, slots));
        String uri = base + "&tr=http%3A%2F%2Ftwo.i2p%2Fannounce&tr=udp%3A%2F%2Fone.i2p%3A6969%2F";
        var response = java.util.Map.of("magnet.state", "ok", "magnet.id", "3", "magnet.hash", hash,
                "magnet.revision", "77", "magnet.uri", uri);
        var endpoints = java.util.List.of("http://two.i2p/announce", "udp://one.i2p:6969/");
        assertEquals(uri, TorrentControl.checkedMagnet(row, 77, endpoints, response));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.checkedMagnet(row, 76, endpoints, response));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.checkedMagnet(
                                row, 77, java.util.List.of("http://two.i2p/announce"), response));
        fields.put("private", "1");
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.checkedMagnet(
                                TorrentRow.from(fields, ""), 77, endpoints, response));
        for (String endpoint : java.util.List.of("http://x@two.i2p/announce",
                     "http://two.i2p/key/announce", "http://two.i2p/announce?token=x",
                     "http://two.i2p/announce#x", "http://two.example/"))
            assertTrue(!TorrentControl.publicSource(endpoint));
    }

    @Test
    public void magnetPreventsControlInjectionAndBoundsArguments() {
        String magnet = "magnet:?xt=urn:btih:"
                + "a".repeat(40);
        assertEquals("TORRENT-ADD-MAGNET 0 " + magnet, TorrentControl.magnet(0, magnet));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.magnet(0, magnet + "\nQUIT"));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.magnet(0, magnet + "\u0000"));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.magnet(0, magnet + "é"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.magnet(0, magnet + "a".repeat(2048)));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.magnet(-1, magnet));
        for (String value :
                new String[] {"f".repeat(40), "A".repeat(40), "a".repeat(32), "7".repeat(32)}) {
            assertEquals("TORRENT-ADD-MAGNET 0 magnet:?xt=urn:btih:" + value,
                    TorrentControl.magnet(0, value));
            String legacy = "maggot://" + value;
            assertEquals(value, TorrentControl.importTopic(legacy));
            assertEquals(TorrentControl.magnet(0, value),
                    TorrentControl.magnet(0, legacy + ":" + "f".repeat(40)));
            for (String suffix : new String[] {":", ":bad", ":" + "g".repeat(40),
                         "?tr=http://example.i2p/", ":1234:5678", " "}) {
                assertThrows(IllegalArgumentException.class,
                        () -> TorrentControl.magnet(0, legacy + suffix));
            }
            assertThrows(
                    IllegalArgumentException.class, () -> TorrentControl.magnet(0, value + " "));
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.magnet(0, value + "&tr=test"));
        }
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.magnet(0, "0".repeat(32)));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.magnet(0, "g".repeat(40)));
    }

    @Test
    public void recheckBuildsBoundedCommand() {
        assertEquals("TORRENT-RECHECK 0 7", TorrentControl.recheck(0, "7"));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.recheck(-1, "7"));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.recheck(0, "0"));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.recheck(0, "abc"));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.recheck(0, "2147483648"));
    }

    @Test
    public void removeAndMetainfoCommandsRejectInjection() {
        var owner = new TorrentControl.ListOwner(0, 123);
        assertEquals("TORRENT-REMOVE 0 7 if-revision 123", owner.remove("7", false));
        assertEquals("TORRENT-REMOVE 0 7 if-revision 123 files", owner.remove("7", true));
        assertThrows(IllegalArgumentException.class, () -> owner.remove("0", true));
        assertThrows(IllegalArgumentException.class, () -> owner.remove("7 files", true));
        assertThrows(IllegalArgumentException.class, () -> new TorrentControl.ListOwner(-1, 123));
        assertThrows(IllegalArgumentException.class, () -> new TorrentControl.ListOwner(0, 0));
        assertEquals(
                "TORRENT-META-COMMENT 0 7 Useful", TorrentControl.metaComment(0, "7", "Useful"));
        assertEquals("TORRENT-META-CREATED-BY 0 7 openi2pd",
                TorrentControl.metaCreatedBy(0, "7", "openi2pd"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.metaComment(0, "7", "bad\ncontrol"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.metaCreatedBy(0, "7", "x".repeat(256)));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.metaComment(0, "0", "text"));
    }

    @Test
    public void trackerCommandsRemainI2pOnlyAndRejectControlInjection() {
        String tracker = "http://tracker.example.i2p/announce";
        assertEquals("TORRENT-TRACKER-ADD 0 7 " + tracker,
                TorrentControl.tracker(true, 0, "7", tracker));
        assertEquals("TORRENT-TRACKER-REMOVE 0 7 " + tracker,
                TorrentControl.tracker(false, 0, "7", tracker));
        assertEquals("TORRENT-TRACKER-ADD 0 7 udp://tracker.i2p:6969/announce",
                TorrentControl.tracker(true, 0, "7", "udp://tracker.i2p:6969/announce"));
        for (String invalid :
                new String[] {"http://example.com/announce", "http://127.0.0.1/announce",
                        "http://tracker.i2p:0/announce", "http://user:secret@tracker.i2p/announce",
                        "http://tracker.i2p/announce\nQUIT", "http://tracker.i2p./announce",
                        "https://tracker.i2p/announce", "http://tracker.i2p/announce#secret"}) {
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.tracker(true, 0, "7", invalid));
        }
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.tracker(true, 0, "2147483648", tracker));
    }

    @Test
    public void creationAcceptsOnlyImmediateStorageChildren() {
        assertEquals("TORRENT-CREATE 0 My files", TorrentControl.create(0, "My files"));
        for (String invalid : new String[] {"", ".", "..", "../escape", "/absolute", "nested/file",
                     "nested\\file", "name\nQUIT"}) {
            assertThrows(IllegalArgumentException.class, () -> TorrentControl.create(0, invalid));
        }
    }

    @Test
    public void createV1BuildsExactCommandWithBoundedOptions() {
        assertEquals("TORRENT-CREATE-V1 0 0 public 0 My files",
                TorrentControl.createV1(0, 0, false, java.util.List.of(), "My files"));
        assertEquals("TORRENT-CREATE-V1 2 1048576 private 3 0:http://a.i2p/announce "
                        + "0:http://b.i2p/announce 1:udp://c.i2p:6969/announce payload",
                TorrentControl.createV1(2, 1024 * 1024, true,
                        java.util.List.of(
                                java.util.List.of("http://a.i2p/announce", "http://b.i2p/announce"),
                                java.util.List.of("udp://c.i2p:6969/announce")),
                        "payload"));
        for (int size : new int[] {16 * 1024, 32 * 1024, 64 * 1024 * 1024}) {
            assertEquals("TORRENT-CREATE-V1 1 " + size + " public 0 payload",
                    TorrentControl.createV1(1, size, false, java.util.List.of(), "payload"));
        }
    }

    @Test
    public void createV1RejectsInvalidPiecesTiersTrackersAndInjection() {
        String tracker = "http://tracker.i2p/announce";
        for (int size : new int[] {-1, 1, 8192, 16383, 16385, 3 * 1024 * 1024, 64 * 1024 * 1024 + 1,
                     Integer.MIN_VALUE}) {
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.createV1(0, size, false, java.util.List.of(), "payload"));
        }
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.createV1(-1, 0, false, java.util.List.of(), "payload"));
        for (String invalid : new String[] {"", ".", "..", "../escape", "/absolute", "nested/file",
                     "nested\\file", "name\nQUIT", "é"}) {
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.createV1(0, 0, false, java.util.List.of(), invalid));
        }
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.createV1(0, 0, false, null, "payload"));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(0, 0, false,
                                java.util.Arrays.asList((java.util.List<String>) null), "payload"));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(
                                0, 0, false, java.util.List.of(java.util.List.of()), "payload"));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(0, 0, false,
                                java.util.List.of(java.util.Arrays.asList((String) null)),
                                "payload"));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(0, 0, false,
                                java.util.List.of(java.util.List.of(tracker), java.util.List.of()),
                                "payload"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.createV1(0, 0, true, java.util.List.of(), "payload"));
        for (String invalid : new String[] {"", "http://example.com/announce",
                     "https://tracker.i2p/announce", "http://user:secret@tracker.i2p/announce",
                     "http://tracker.i2p/announce\nQUIT", "http://tracker.i2p/announce ",
                     "http://tracker.i2p:0/announce", "http://tracker.i2p/announce#secret",
                     "udp://tracker.i2p/announce\rQUIT"}) {
            assertThrows(IllegalArgumentException.class,
                    ()
                            -> TorrentControl.createV1(0, 0, false,
                                    java.util.List.of(java.util.List.of(invalid)), "payload"));
        }
        String longestUrl = "http://a.i2p/"
                + "a".repeat(2033);
        assertEquals(2048, longestUrl.length() + 2);
        assertEquals("TORRENT-CREATE-V1 0 0 public 1 0:" + longestUrl + " payload",
                TorrentControl.createV1(
                        0, 0, false, java.util.List.of(java.util.List.of(longestUrl)), "payload"));
        String tooLongUrl = "http://a.i2p/"
                + "a".repeat(2034);
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(0, 0, false,
                                java.util.List.of(java.util.List.of(tooLongUrl)), "payload"));

        var hundred = new java.util.ArrayList<String>();
        for (int i = 0; i < 100; ++i)
            hundred.add("http://a.i2p/x");
        TorrentControl.createV1(0, 0, false, java.util.List.of(hundred), "payload");
        hundred.add("http://a.i2p/x");
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.createV1(0, 0, false, java.util.List.of(hundred), "payload"));

        var longTrackers = new java.util.ArrayList<String>();
        String longTracker = "http://a.i2p/"
                + "a".repeat(30);
        for (int i = 0; i < 100; ++i)
            longTrackers.add(longTracker);
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.createV1(
                                0, 0, false, java.util.List.of(longTrackers), "payload"));
    }

    private static int rejectionResource(org.junit.function.ThrowingRunnable action) {
        return assertThrows(TorrentControl.UserMessageException.class, action).messageRes();
    }

    @Test
    public void createV2EncodesMetadataAsBoundedLowercaseHex() {
        assertEquals("TORRENT-CREATE-V2 0 0 public 0 - - My files",
                TorrentControl.createV2(0, 0, false, java.util.List.of(), null, "", "My files"));
        assertEquals(
                "TORRENT-CREATE-V2 2 1048576 private 1 0:http://a.i2p/announce 68690a 61 payload",
                TorrentControl.createV2(2, 1024 * 1024, true,
                        java.util.List.of(java.util.List.of("http://a.i2p/announce")), "hi\n", "a",
                        "payload"));
        assertEquals("TORRENT-CREATE-V2 1 0 public 0 c3a9 f09f9880 payload",
                TorrentControl.createV2(
                        1, 0, false, java.util.List.of(), "\u00e9", "\uD83D\uDE00", "payload"));
        // V1 remains available and unchanged for compatibility.
        assertEquals("TORRENT-CREATE-V1 1 0 public 0 payload",
                TorrentControl.createV1(1, 0, false, java.util.List.of(), "payload"));
    }

    @Test
    public void createV2RejectsInvalidMetadataAndSelectsResourceErrors() {
        String tracker = "http://tracker.i2p/announce";
        String source = "payload";
        int commentRes =
                rejectionResource(()
                                          -> TorrentControl.createV2(0, 0, false,
                                                  java.util.List.of(), "\r", null, source));
        int createdRes =
                rejectionResource(()
                                          -> TorrentControl.createV2(0, 0, false,
                                                  java.util.List.of(), null, "\u007f", source));
        int pieceRes = rejectionResource(()
                                                 -> TorrentControl.createV2(0, 1, false,
                                                         java.util.List.of(), null, null, source));
        int sourceRes =
                rejectionResource(()
                                          -> TorrentControl.createV2(0, 0, false,
                                                  java.util.List.of(), null, null, "bad/name"));
        int trackerRes = rejectionResource(
                ()
                        -> TorrentControl.createV2(0, 0, false,
                                java.util.List.of(java.util.List.of("https://tracker.example/")),
                                null, null, source));
        assertTrue(commentRes != 0 && createdRes != 0);
        assertEquals(commentRes,
                rejectionResource(()
                                          -> TorrentControl.createV2(0, 0, false,
                                                  java.util.List.of(), "\uD800", null, source)));
        for (String invalid : new String[] {"\u0000", "\r", "\u001f", "\u007f", "\u0080", "\u009f",
                     "\uD800", "\uDC00", "\uD800a", "\uDE00\uD83D"}) {
            assertEquals(commentRes,
                    rejectionResource(()
                                              -> TorrentControl.createV2(0, 0, false,
                                                      java.util.List.of(), invalid, null, source)));
            assertEquals(createdRes,
                    rejectionResource(()
                                              -> TorrentControl.createV2(0, 0, false,
                                                      java.util.List.of(), null, invalid, source)));
        }
        assertEquals(commentRes,
                rejectionResource(
                        ()
                                -> TorrentControl.createV2(0, 0, false, java.util.List.of(),
                                        "a".repeat(1025), null, source)));
        assertEquals(createdRes,
                rejectionResource(
                        ()
                                -> TorrentControl.createV2(0, 0, false, java.util.List.of(), null,
                                        "a".repeat(256), source)));
        // Metadata limits count UTF-8 bytes, not Java UTF-16 characters.
        String longestComment = "a".repeat(1024);
        assertEquals("TORRENT-CREATE-V2 0 0 public 0 "
                        + "61".repeat(1024) + " - " + source,
                TorrentControl.createV2(
                        0, 0, false, java.util.List.of(), longestComment, null, source));
        TorrentControl.createV2(
                0, 0, false, java.util.List.of(), "\u00e9".repeat(512), null, source);
        assertEquals(commentRes,
                rejectionResource(
                        ()
                                -> TorrentControl.createV2(0, 0, false, java.util.List.of(),
                                        "\u00e9".repeat(513), null, source)));
        String longestCreated = "\u00e9".repeat(127) + "a";
        assertEquals("TORRENT-CREATE-V2 0 0 public 0 - "
                        + "c3a9".repeat(127) + "61 " + source,
                TorrentControl.createV2(
                        0, 0, false, java.util.List.of(), null, longestCreated, source));
        assertEquals(createdRes,
                rejectionResource(
                        ()
                                -> TorrentControl.createV2(0, 0, false, java.util.List.of(), null,
                                        "\u00e9".repeat(128), source)));
        // The complete request line bound includes metadata and the prefix.
        String longestUrl = "http://a.i2p/"
                + "a".repeat(2033);
        int tooLongRes =
                rejectionResource(()
                                          -> TorrentControl.createV2(0, 0, false,
                                                  java.util.List.of(java.util.List.of(longestUrl)),
                                                  longestComment, longestCreated, source));
        assertEquals(6,
                java.util.Set
                        .of(pieceRes, sourceRes, trackerRes, commentRes, createdRes, tooLongRes)
                        .size());
        // A maximum-length tracker still fits with short metadata.
        for (String url : java.util.List.of(tracker, longestUrl)) {
            assertEquals("TORRENT-CREATE-V2 0 0 public 1 0:" + url + " 61 62 " + source,
                    TorrentControl.createV2(0, 0, false, java.util.List.of(java.util.List.of(url)),
                            "a", "b", source));
        }
    }

    @Test
    public void creationWebSeedValidatorMirrorsNativeGrammar() {
        for (String accepted :
                new String[] {"http://a.i2p/x", "http://a.i2p/", "http://a.i2p:65535/path%20file",
                        "http://A.I2P/Path_-.~", "http://a.i2p/%2F%2f",
                        "http://"
                                + "a".repeat(249) + ".i2p/x",
                        "http://a.i2p/"
                                + "a".repeat(2035)}) {
            TorrentControl.creationWebSeed(accepted);
        }
        for (String rejected : new String[] {"", "https://a.i2p/x", "HTTP://a.i2p/x",
                     "http://a.i2p", "http://a.i2p//x", "http://example.com/x", "http://a..i2p/x",
                     "http://.a.i2p/x", "http://a.i2p./x", "http://u:p@a.i2p/x", "http://a.i2p/x?q",
                     "http://a.i2p/x#f", "http://a.i2p/%zz", "http://a.i2p/%2", "http://a.i2p/%2G",
                     "http://a.i2p:0/x", "http://a.i2p:65536/x", "http://a.i2p:/x",
                     "http://a.i2p:8x/x", "http://a.i2p:80:90/x", "http://a.i2p/x\n",
                     " http://a.i2p/x", "http://a.i2p/x|y", "http://a.i2p/x;y", "http://a.i2p/x\\y",
                     "http://a.i2p/\u00e9",
                     "http://"
                             + "a".repeat(250) + ".i2p/x",
                     "http://a.i2p/"
                             + "a".repeat(2036)}) {
            assertThrows(
                    IllegalArgumentException.class, () -> TorrentControl.creationWebSeed(rejected));
        }
    }

    @Test
    public void parseCreationWebSeedsSplitsLinesAndRejectsMalformed() {
        assertTrue(TorrentControl.parseCreationWebSeeds(null).isEmpty());
        assertTrue(TorrentControl.parseCreationWebSeeds(" \n ").isEmpty());
        assertEquals(java.util.List.of("http://a.i2p/x", "http://b.i2p/y"),
                TorrentControl.parseCreationWebSeeds(" http://a.i2p/x \r\nhttp://b.i2p/y\n"));
        int invalidRes = rejectionResource(
                () -> TorrentControl.parseCreationWebSeeds("http://a.i2p/x\n\nhttp://b.i2p/y"));
        assertEquals(R.string.torrent_create_web_seed_invalid, invalidRes);
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.parseCreationWebSeeds("http://a.i2p/x http://b.i2p/y"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.parseCreationWebSeeds("http://a.i2p/x\nhttp://a.i2p/x"));
        StringBuilder many = new StringBuilder();
        for (int i = 0; i < 33; ++i) {
            if (i > 0)
                many.append('\n');
            many.append("http://a.i2p/").append(i);
        }
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(() -> TorrentControl.parseCreationWebSeeds(many.toString())));
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(()
                                          -> TorrentControl.parseCreationWebSeeds("http://a.i2p/"
                                                  + "a".repeat(2036))));
    }

    @Test
    public void createV3EmitsWebSeedsAndPreservesV1V2() {
        assertEquals("TORRENT-CREATE-V3 0 0 public 0 - - 0 My files",
                TorrentControl.createV3(0, 0, false, java.util.List.of(), null, "",
                        java.util.List.of(), "My files"));
        assertEquals("TORRENT-CREATE-V3 2 1048576 public 2 0:http://t1.i2p/announce "
                        + "1:udp://t2.i2p:6969/announce 68690a 61 2 http://w1.i2p/x "
                        + "http://w2.i2p/y payload",
                TorrentControl.createV3(2, 1024 * 1024, false,
                        java.util.List.of(java.util.List.of("http://t1.i2p/announce"),
                                java.util.List.of("udp://t2.i2p:6969/announce")),
                        "hi\n", "a", java.util.List.of("http://w1.i2p/x", "http://w2.i2p/y"),
                        "payload"));
        assertEquals("TORRENT-CREATE-V3 0 0 private 1 0:http://t.i2p/announce - - 0 payload",
                TorrentControl.createV3(0, 0, true,
                        java.util.List.of(java.util.List.of("http://t.i2p/announce")), null, null,
                        java.util.List.of(), "payload"));
        assertEquals("TORRENT-CREATE-V2 0 0 public 0 - - My files",
                TorrentControl.createV2(0, 0, false, java.util.List.of(), null, "", "My files"));
        assertEquals("TORRENT-CREATE-V1 0 0 public 0 My files",
                TorrentControl.createV1(0, 0, false, java.util.List.of(), "My files"));
    }

    @Test
    public void createV3RejectsPrivateInvalidAndTooLongWebSeeds() {
        String tracker = "http://t.i2p/announce";
        int privateRes = rejectionResource(
                ()
                        -> TorrentControl.createV3(0, 0, true,
                                java.util.List.of(java.util.List.of(tracker)), null, null,
                                java.util.List.of("http://w.i2p/x"), "payload"));
        int invalidRes = rejectionResource(
                ()
                        -> TorrentControl.createV3(0, 0, false, java.util.List.of(), null, null,
                                java.util.List.of("http://example.com/x"), "payload"));
        assertEquals(R.string.torrent_create_web_seeds_private, privateRes);
        assertEquals(R.string.torrent_create_web_seed_invalid, invalidRes);
        String first = "http://a.i2p/"
                + "a".repeat(2035);
        String second = "http://a.i2p/"
                + "a".repeat(2034) + "b";
        assertEquals(2048, first.length());
        assertEquals(2048, second.length());
        int tooLongRes = rejectionResource(
                ()
                        -> TorrentControl.createV3(0, 0, false, java.util.List.of(), null, null,
                                java.util.List.of(first, second), "payload"));
        assertEquals(R.string.torrent_create_too_long, tooLongRes);
        assertEquals(3, java.util.Set.of(privateRes, invalidRes, tooLongRes).size());
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(
                        ()
                                -> TorrentControl.createV3(0, 0, false, java.util.List.of(), null,
                                        null, null, "payload")));
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(
                        ()
                                -> TorrentControl.createV3(0, 0, false, java.util.List.of(), null,
                                        null, java.util.List.of("http://a.i2p/x", "http://a.i2p/x"),
                                        "payload")));
        var tooMany = new java.util.ArrayList<String>();
        for (int i = 0; i < 33; ++i)
            tooMany.add("http://a.i2p/" + i);
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(
                        ()
                                -> TorrentControl.createV3(0, 0, false, java.util.List.of(), null,
                                        null, tooMany, "payload")));
    }

    @Test
    public void safCreationMetadataRoundTripsThroughClosedEnvelope() {
        String tracker = "http://a.i2p/announce";
        String[] plain = TorrentControl.safCreationArguments(new String[] {tracker}, null, "");
        assertArrayEquals(new String[] {tracker}, plain);
        var empty = TorrentControl.decodeSafCreationArguments(plain);
        assertArrayEquals(new String[] {tracker}, empty.trackers());
        assertEquals("", empty.comment());
        assertEquals("", empty.createdBy());
        String[] encoded =
                TorrentControl.safCreationArguments(new String[] {tracker}, "hello\t\u00e9", "me");
        assertEquals(1, encoded.length);
        assertTrue(!encoded[0].equals(tracker));
        var decoded = TorrentControl.decodeSafCreationArguments(encoded);
        assertArrayEquals(new String[] {tracker}, decoded.trackers());
        assertEquals("hello\t\u00e9", decoded.comment());
        assertEquals("me", decoded.createdBy());
        String[] metadataOnly = TorrentControl.safCreationArguments(new String[0], "a", null);
        assertEquals(1, metadataOnly.length);
        var only = TorrentControl.decodeSafCreationArguments(metadataOnly);
        assertEquals(0, only.trackers().length);
        assertEquals("a", only.comment());
        assertEquals("", only.createdBy());
        String[] many = new String[32];
        for (int i = 0; i < many.length; ++i)
            many[i] = "http://a.i2p/announce" + i;
        String[] withMetadata = TorrentControl.safCreationArguments(many, "hi", "a");
        assertEquals(32, withMetadata.length);
        var full = TorrentControl.decodeSafCreationArguments(withMetadata);
        assertArrayEquals(many, full.trackers());
        assertEquals("hi", full.comment());
        assertEquals(0, TorrentControl.safCreationArguments(new String[0], "", null).length);
    }

    @Test
    public void safCreationMetadataRejectsMalformedEnvelopeAndBytes() {
        assertTrue(TorrentControl.validMetadataBytes(
                "a\tb\n".getBytes(StandardCharsets.UTF_8), 1024));
        assertTrue(!TorrentControl.validMetadataBytes(new byte[] {(byte) 0xc3, 0x28}, 1024));
        assertTrue(!TorrentControl.validMetadataBytes(new byte[] {0x00}, 1024));
        assertTrue(!TorrentControl.validMetadataBytes(new byte[] {0x7f}, 1024));
        assertTrue(!TorrentControl.validMetadataBytes(
                new byte[] {(byte) 0xed, (byte) 0xa0, (byte) 0x80}, 1024));
        assertTrue(!TorrentControl.validMetadataBytes(new byte[1025], 1024));
        int commentRes = rejectionResource(
                () -> TorrentControl.safCreationArguments(new String[0], "\u0001", null));
        int createdRes = rejectionResource(
                () -> TorrentControl.safCreationArguments(new String[0], null, "\u0080"));
        assertTrue(commentRes != 0 && createdRes != 0 && commentRes != createdRes);
        String token = TorrentControl.safCreationArguments(new String[0], "a", "b")[0];
        String[] mutations = {token.replace(":62", ":6A"), token.replace(":62", ":6"),
                token.replace(":62", ":00"), token.replace(":62", ":ed"),
                token.replace(":62", ":c328"), token + ":00",
                token.replace(":62",
                        ":"
                                + "6a".repeat(256)),
                token.replace("61:62", "61"), token.replace("61:62", "61:62:63")};
        for (String mutation : mutations) {
            assertTrue(!mutation.equals(token));
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.decodeSafCreationArguments(new String[] {mutation}));
        }
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.decodeSafCreationArguments(null));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.decodeSafCreationArguments(new String[] {(String) null}));
    }

    @Test
    public void safCreationWebSeedsRoundTripAndKeepLegacyV1() {
        String seed1 = "http://a.i2p/x";
        String seed2 = "http://b.i2p/y";
        String[] tokenOnly = TorrentControl.safCreationArguments(
                new String[0], "", "", new String[] {seed1, seed2});
        assertEquals(1, tokenOnly.length);
        assertTrue(tokenOnly[0].startsWith("!openi2pd-saf-meta-v2:-:-:"));
        var decoded = TorrentControl.decodeSafCreationArguments(tokenOnly);
        assertEquals(0, decoded.trackers().length);
        assertEquals("", decoded.comment());
        assertEquals("", decoded.createdBy());
        assertArrayEquals(new String[] {seed1, seed2}, decoded.webSeeds());
        String[] exposed = decoded.webSeeds();
        exposed[0] = "http://changed.i2p/x";
        assertArrayEquals(new String[] {seed1, seed2}, decoded.webSeeds());
        String tracker = "http://t.i2p/announce";
        String trailer = "http://t2.i2p/announce";
        String[] withTracker = TorrentControl.safCreationArguments(
                new String[] {tracker, trailer}, "hi", "me", new String[] {seed1});
        var full = TorrentControl.decodeSafCreationArguments(withTracker);
        assertArrayEquals(new String[] {tracker, trailer}, full.trackers());
        assertEquals("hi", full.comment());
        assertEquals("me", full.createdBy());
        assertArrayEquals(new String[] {seed1}, full.webSeeds());
        String[] v1 = TorrentControl.safCreationArguments(
                new String[] {tracker}, "hi", "me", new String[0]);
        assertTrue(v1[0].startsWith("!openi2pd-saf-meta-v1:"));
        assertArrayEquals(new String[0], TorrentControl.decodeSafCreationArguments(v1).webSeeds());
        var legacy = TorrentControl.decodeSafCreationArguments(
                new String[] {"!openi2pd-saf-meta-v1:61:62"});
        assertEquals("a", legacy.comment());
        assertEquals("b", legacy.createdBy());
        assertArrayEquals(new String[0], legacy.webSeeds());
    }

    @Test
    public void safCreationWebSeedsRejectMalformedTamperAndCaps() {
        String seed = "http://a.i2p/x";
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(()
                                          -> TorrentControl.safCreationArguments(new String[0], "",
                                                  "", new String[] {"http://a.i2p/x|y"})));
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(()
                                          -> TorrentControl.safCreationArguments(new String[0], "",
                                                  "", new String[] {"http://a.i2p/x;y"})));
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(()
                                          -> TorrentControl.safCreationArguments(new String[0], "",
                                                  "", new String[] {seed, seed})));
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(
                        () -> TorrentControl.safCreationArguments(new String[0], "", "", null)));
        assertEquals(R.string.torrent_create_web_seeds_private,
                rejectionResource(
                        () -> TorrentControl.validateCreationWebSeeds(new String[] {seed}, true)));
        StringBuilder multiple = new StringBuilder("!openi2pd-saf-meta-v2:-:-:");
        for (int i = 0; i < 33; ++i) {
            if (i > 0)
                multiple.append(';');
            multiple.append("http://a.i2p/").append(i);
        }
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.decodeSafCreationArguments(
                                new String[] {multiple.toString()}));
        String path = "a".repeat(2034);
        String[] three = new String[] {"http://a.i2p/" + path + "a", "http://a.i2p/" + path + "b",
                "http://a.i2p/" + path + "c"};
        assertEquals(3,
                TorrentControl
                        .decodeSafCreationArguments(
                                TorrentControl.safCreationArguments(new String[0], "", "", three))
                        .webSeeds()
                        .length);
        String[] four = new String[] {"http://a.i2p/" + path + "a", "http://a.i2p/" + path + "b",
                "http://a.i2p/" + path + "c", "http://a.i2p/" + path + "d"};
        assertEquals(R.string.torrent_create_too_long,
                rejectionResource(
                        () -> TorrentControl.safCreationArguments(new String[0], "", "", four)));
        String[] seven = java.util.Arrays.copyOf(three, 7);
        seven[3] = "http://a.i2p/" + path + "d";
        seven[4] = "http://a.i2p/" + path + "e";
        seven[5] = "http://a.i2p/" + path + "f";
        seven[6] = "http://a.i2p/" + path + "g";
        TorrentControl.validateCreationWebSeeds(seven, false);
        String[] eight = java.util.Arrays.copyOf(seven, 8);
        eight[7] = "http://a.i2p/" + path + "h";
        assertEquals(R.string.torrent_create_web_seed_invalid,
                rejectionResource(() -> TorrentControl.validateCreationWebSeeds(eight, false)));
        String base = TorrentControl.safCreationArguments(
                new String[0], "a", "b", new String[] {seed})[0];
        String[] mutations = {base.replace(":" + seed, ":"), base + ";",
                base.replace(seed, seed + ";" + seed), base.replace("http://", "https://"),
                base.replace(seed, seed + "?q"), base.replace(seed, seed + ":extra"),
                base.replace("!openi2pd-saf-meta-v2:", "!openi2pd-saf-meta-v3:"),
                base.replace(seed, seed + "\n"),
                base.replace(seed,
                        "http://a.i2p/"
                                + "a".repeat(2036)),
                "!openi2pd-saf-meta-v2:-:-:", "!openi2pd-saf-meta-v2:61:62:63:" + seed,
                "!openi2pd-saf-meta-v2:-:-:" + seed + ";;" + seed};
        for (String mutation : mutations) {
            assertTrue(!mutation.equals(base));
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.decodeSafCreationArguments(new String[] {mutation}));
        }
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.decodeSafCreationArguments(
                                new String[] {seed + " ".repeat(8193)}));
    }

    @Test
    public void creationTrackerTiersParseFlatAndExplicitSyntax() {
        assertTrue(TorrentControl.parseCreationTrackerTiers("  ").isEmpty());
        var flat = TorrentControl.parseCreationTrackerTiers(
                "http://a.i2p/announce\n udp://b.i2p:6969/announce ");
        assertEquals(1, flat.size());
        assertEquals(java.util.List.of("http://a.i2p/announce", "udp://b.i2p:6969/announce"),
                flat.get(0));
        var explicit = TorrentControl.parseCreationTrackerTiers(
                "0:http://a.i2p/announce\n0:http://b.i2p/announce\n1:udp://c.i2p/announce");
        assertEquals(2, explicit.size());
        assertEquals(java.util.List.of("http://a.i2p/announce", "http://b.i2p/announce"),
                explicit.get(0));
        assertEquals(java.util.List.of("udp://c.i2p/announce"), explicit.get(1));
        var reordered = TorrentControl.parseCreationTrackerTiers(
                "1:udp://c.i2p/announce\n0:http://a.i2p/announce");
        assertEquals(java.util.List.of("http://a.i2p/announce"), reordered.get(0));
        assertEquals(java.util.List.of("udp://c.i2p/announce"), reordered.get(1));
        for (String invalid : new String[] {"http://a.i2p/announce\n0:http://b.i2p/announce",
                     "1:http://a.i2p/announce", "0:http://a.i2p/announce\n2:http://b.i2p/announce",
                     "http://a.i2p/announce\n\nhttp://b.i2p/announce",
                     "0:", "x:http://a.i2p/announce", "100:http://a.i2p/announce",
                     "http://example.com/announce"}) {
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.parseCreationTrackerTiers(invalid));
        }
        StringBuilder lines = new StringBuilder();
        for (int i = 0; i < 100; ++i)
            lines.append(i == 0 ? "" : "\n").append("http://a.i2p/announce");
        assertEquals(1, TorrentControl.parseCreationTrackerTiers(lines.toString()).size());
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.parseCreationTrackerTiers(
                                lines.toString() + "\nhttp://a.i2p/announce"));
    }

    @Test
    public void safCreationTierEnvelopePreservesGroupsAndLegacyFlatMeaning() {
        String a = "http://a.i2p/announce";
        String b = "http://b.i2p/announce";
        String c = "udp://c.i2p:6969/announce";
        var grouped = java.util.List.of(java.util.List.of(a, b), java.util.List.of(c));
        String[] encoded = TorrentControl.safCreationArguments(
                grouped, "hi\t\u00e9", "me", new String[] {"http://seed.i2p/x"});
        assertEquals(3, encoded.length);
        assertTrue(encoded[0].startsWith("!openi2pd-saf-meta-v3:"));
        var decoded = TorrentControl.decodeSafCreationArguments(encoded);
        assertArrayEquals(new String[] {a, b, c}, decoded.trackers());
        assertEquals(2, decoded.trackerTiers().size());
        assertEquals(java.util.List.of(a, b), decoded.trackerTiers().get(0));
        assertEquals(java.util.List.of(c), decoded.trackerTiers().get(1));
        assertEquals("hi\t\u00e9", decoded.comment());
        assertEquals("me", decoded.createdBy());
        assertArrayEquals(new String[] {"http://seed.i2p/x"}, decoded.webSeeds());
        // A flat new-UI field is still one tier; explicit tier rows keep
        // their contiguous grouping.
        var flatTier = TorrentControl.safCreationArguments(
                java.util.List.of(java.util.List.of(a, b)), "", "", new String[0]);
        var flatDecoded = TorrentControl.decodeSafCreationArguments(flatTier);
        assertEquals(1, flatDecoded.trackerTiers().size());
        assertEquals(java.util.List.of(a, b), flatDecoded.trackerTiers().get(0));
        var metadataOnly =
                TorrentControl.safCreationArguments(java.util.List.of(), "a", "b", new String[0]);
        assertEquals(1, metadataOnly.length);
        assertTrue(metadataOnly[0].startsWith("!openi2pd-saf-meta-v3:61:62:0:-"));
        var only = TorrentControl.decodeSafCreationArguments(metadataOnly);
        assertEquals(0, only.trackers().length);
        assertEquals(0, only.trackerTiers().size());
        assertEquals("a", only.comment());
        assertEquals("b", only.createdBy());
        assertEquals(0,
                TorrentControl.safCreationArguments(java.util.List.of(), "", "", new String[0])
                        .length);
        // Legacy raw and v1/v2 arguments keep one tracker per tier and
        // are never reinterpreted as grouped rows.
        var legacy = TorrentControl.decodeSafCreationArguments(new String[] {a, b});
        assertEquals(2, legacy.trackerTiers().size());
        assertEquals(java.util.List.of(a), legacy.trackerTiers().get(0));
        assertEquals(java.util.List.of(b), legacy.trackerTiers().get(1));
        var legacyV2 =
                TorrentControl.decodeSafCreationArguments(TorrentControl.safCreationArguments(
                        new String[] {a, b}, "x", "y", new String[] {"http://seed.i2p/x"}));
        assertEquals(2, legacyV2.trackerTiers().size());
        assertArrayEquals(new String[] {a, b}, legacyV2.trackers());
        // Tier index/validation helpers enforce contiguous rows and
        // the 32-tracker SAF ceiling.
        assertArrayEquals(new int[] {0, 0, 1}, TorrentControl.trackerTierIndexes(grouped));
        assertEquals(1,
                TorrentControl.trackerTiers(new String[] {a, b}, new int[] {0, 0}, false).size());
        assertEquals(2, TorrentControl.trackerTiers(new String[] {a, b}, null, false).size());
        for (int[] invalid : new int[][] {{1}, {0, 2}, {0, -1}}) {
            String[] trackers = invalid.length == 1 ? new String[] {a} : new String[] {a, b};
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.trackerTiers(trackers, invalid, false));
        }
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.validateTrackerTiers(
                                java.util.List.of(), true, TorrentControl.MAX_SAF_TRACKERS));
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.validateTrackerTiers(
                                java.util.List.of(java.util.List.of()), false,
                                TorrentControl.MAX_SAF_TRACKERS));
        var tooMany = new java.util.ArrayList<String>();
        for (int i = 0; i < 33; ++i)
            tooMany.add("http://a.i2p/" + i);
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.safCreationArguments(
                                java.util.List.of(tooMany), "", "", new String[0]));
        // Malformed v3 counts, missing trackers, oversized counts and
        // invalid seeds/metadata fail closed without echoing operands.
        String[] invalidTokens = {"!openi2pd-saf-meta-v3:-:-:1:-",
                "!openi2pd-saf-meta-v3:-:-:0:- " + a, "!openi2pd-saf-meta-v3:-:-:2:- " + a,
                "!openi2pd-saf-meta-v3:-:-:1,0:- " + a, "!openi2pd-saf-meta-v3:-:-:33:-",
                "!openi2pd-saf-meta-v3:-:-:01:- " + a,
                "!openi2pd-saf-meta-v3:-:-:1:https://a.i2p/x " + a,
                "!openi2pd-saf-meta-v3:61:62:1:- "
                        + "http://example.com/announce"};
        for (String token : invalidTokens) {
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentControl.decodeSafCreationArguments(new String[] {token}));
        }
        assertThrows(IllegalArgumentException.class,
                ()
                        -> TorrentControl.safCreationArguments(
                                grouped, "", "", new String[] {"http://a.i2p/x;y"}));
    }

    @Test
    public void cancelCreateBuildsExactCommandAndRejectsNegativeSession() {
        assertEquals("TORRENT-CREATE-CANCEL 0", TorrentControl.cancelCreate(0));
        assertEquals("TORRENT-CREATE-CANCEL 12", TorrentControl.cancelCreate(12));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.cancelCreate(-1));
    }

    @Test
    public void creationStatusClampsFieldsAndDetectsCancellation() {
        var fields = new java.util.HashMap<String, String>();
        fields.put("creation.pending", "1");
        fields.put("creation.success", "0");
        fields.put("creation.bytesDone", "12");
        fields.put("creation.totalBytes", "10");
        fields.put("creation.filesDone", "5");
        fields.put("creation.totalFiles", "3");
        fields.put("creation.torrentId", "999999999999");
        fields.put("creation.message", "x".repeat(600));
        var creation = TorrentControl.Creation.read(fields);
        assertTrue(creation.pending());
        assertTrue(!creation.success());
        assertEquals(10, creation.bytesDone());
        assertEquals(10, creation.totalBytes());
        assertEquals(3, creation.filesDone());
        assertEquals(3, creation.totalFiles());
        assertEquals(Integer.MAX_VALUE, creation.torrentId());
        assertEquals(TorrentControl.CREATION_MESSAGE_LIMIT, creation.message().length());
        assertTrue(!creation.cancelled());
        fields.put("creation.bytesDone", "18446744073709551615");
        fields.put("creation.totalBytes", "18446744073709551615");
        fields.put("creation.filesDone", "not-a-number");
        fields.put("creation.totalFiles", "-1");
        fields.put("creation.torrentId", "7");
        fields.put("creation.pending", "true");
        fields.put("creation.success", "false");
        var saturated = TorrentControl.Creation.read(fields);
        assertEquals(Long.MAX_VALUE, saturated.bytesDone());
        assertEquals(Long.MAX_VALUE, saturated.totalBytes());
        assertEquals(0, saturated.filesDone());
        assertEquals(0, saturated.totalFiles());
        assertEquals(7, saturated.torrentId());
        assertTrue(saturated.pending());
        fields.put("creation.pending", "0");
        fields.put("creation.bytesDone", "0");
        fields.put("creation.totalBytes", "0");
        fields.put("creation.filesDone", "0");
        fields.put("creation.totalFiles", "0");
        fields.put("creation.message", "creation cancelled");
        assertTrue(TorrentControl.Creation.read(fields).cancelled());
        fields.put("creation.message", "creation cancelled by shutdown");
        assertTrue(TorrentControl.Creation.read(fields).cancelled());
        fields.put("creation.message", "hashing source files");
        assertTrue(!TorrentControl.Creation.read(fields).cancelled());
        fields.put("creation.success", "1");
        fields.put("creation.torrentId", "5");
        var success = TorrentControl.Creation.read(fields);
        assertTrue(success.success());
        assertEquals(5, success.torrentId());
        var empty = TorrentControl.Creation.read(java.util.Map.of());
        assertTrue(!empty.pending());
        assertEquals(0, empty.bytesDone());
        assertTrue(!empty.cancelled());
    }

    @Test
    public void commentsPreserveUnicodeWithoutPublishingAnImplicitIdentity() {
        assertEquals("TORRENT-COMMENT-ADD 0 7 5 |Useful \uD83D\uDE00",
                TorrentControl.comment(0, "7", 5, "", "Useful \uD83D\uDE00"));
        assertEquals("TORRENT-COMMENT-ADD 0 7 0 pseudonym|Text",
                TorrentControl.comment(0, "7", 0, "pseudonym", "Text"));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.comment(0, "7", 0, "", ""));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "0", 5, "", "Text"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 6, "", "Text"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 0, "a|b", "Text"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 0, "", "Text\nQUIT"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 0, "", "\uD800"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 0, "x".repeat(33), "Text"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.comment(0, "7", 0, "", "x".repeat(513)));
    }

    @Test
    public void commentIdCommands() {
        org.junit.Assert.assertEquals(
                "TORRENT-COMMENT-HIDE 2 7 42", TorrentControl.commentId(2, "7", "42", true));
        org.junit.Assert.assertEquals(
                "TORRENT-COMMENT-UNHIDE 2 7 42", TorrentControl.commentId(2, "7", "42", false));
        try {
            TorrentControl.commentId(2, "0", "42", true);
            throw new AssertionError("accepted torrent id 0");
        } catch (IllegalArgumentException expected) {
        }
        try {
            TorrentControl.commentId(2, "7", "0", false);
            throw new AssertionError("accepted comment id 0");
        } catch (IllegalArgumentException expected) {
        }
    }

    @Test
    public void commentPagingIsBoundedAndKeepsTheHistoricDetailLine() {
        // The daemon emits at most 16 comment records per
        // TORRENT-DETAIL response; offset 0 with the default page
        // reproduces the historic request line so older daemons keep
        // working.
        assertEquals(16, TorrentControl.COMMENT_PAGE);
        assertEquals("TORRENT-DETAIL 2 7", TorrentControl.commentPage(2, "7", 0, 16));
        assertEquals("TORRENT-DETAIL 2 7 16 16", TorrentControl.commentPage(2, "7", 16, 16));
        assertEquals("TORRENT-DETAIL 2 7 240 1", TorrentControl.commentPage(2, "7", 240, 1));
        assertEquals("TORRENT-DETAIL 0 1 255 16", TorrentControl.commentPage(0, "1", 255, 16));
        // Both bounds are strict: the engine retains 256 records and
        // the wire page is 1..16, so nothing else is expressible.
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7", -1, 16));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7", 256, 16));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7", 0, 0));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7", 0, 17));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7", 0, -1));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(-1, "7", 0, 16));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "0", 0, 16));
        assertThrows(
                IllegalArgumentException.class, () -> TorrentControl.commentPage(2, "7\n", 0, 16));
    }

    @Test
    public void bulkCommandsAreFixedAndRejectNegativeSessions() {
        org.junit.Assert.assertEquals(
                "TORRENT-START-ALL 0", TorrentControl.bulk(0, TorrentControl.Bulk.START_ALL));
        org.junit.Assert.assertEquals(
                "TORRENT-STOP-ALL 2", TorrentControl.bulk(2, TorrentControl.Bulk.STOP_ALL));
        org.junit.Assert.assertEquals("TORRENT-REANNOUNCE-ALL 3",
                TorrentControl.bulk(3, TorrentControl.Bulk.REANNOUNCE_ALL));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.bulk(-1, TorrentControl.Bulk.START_ALL));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.bulk(0, null));
    }

    @Test
    public void singleLifecycleCommandsUseBoundedIds() {
        assertEquals(
                "TORRENT-START 0 7", TorrentControl.single(0, "7", TorrentControl.Action.START));
        assertEquals("TORRENT-STOP 2 9", TorrentControl.single(2, "9", TorrentControl.Action.STOP));
        assertEquals("TORRENT-REANNOUNCE 1 3",
                TorrentControl.single(1, "3", TorrentControl.Action.REANNOUNCE));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.single(-1, "7", TorrentControl.Action.START));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.single(0, "0", TorrentControl.Action.START));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.single(0, "abc", TorrentControl.Action.START));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.single(0, "2147483648", TorrentControl.Action.START));
        assertThrows(IllegalArgumentException.class, () -> TorrentControl.single(0, "7", null));
    }

    @Test
    public void creationTrackerValidatesWithoutAnEngineId() {
        TorrentControl.creationTracker("http://tracker.example.i2p/announce");
        TorrentControl.creationTracker("udp://tracker.i2p:6969/announce");
        for (String invalid : new String[] {null, "", "http://clearnet.example.com/announce",
                     "https://tracker.i2p/announce", "http://user:secret@tracker.i2p/announce",
                     "http://tracker.i2p/announce\nQUIT", "http://tracker.i2p:0/announce",
                     "http://tracker.i2p/announce#fragment"}) {
            assertThrows(
                    IllegalArgumentException.class, () -> TorrentControl.creationTracker(invalid));
        }
        // A creation hint never becomes an admin tracker command for id
        // 0.
        assertThrows(IllegalArgumentException.class,
                () -> TorrentControl.tracker(true, 0, "0", "http://tracker.i2p/announce"));
    }

    @Test
    public void removalAcknowledgmentMustMatchTheOriginalRow() {
        var owner = new TorrentControl.ListOwner(2, 41);
        var accepted = java.util.Map.of("result", "ok", "tunnel", "2", "id", "7");
        owner.requireRemoval(accepted, "7");
        owner.requireRemoval(java.util.Map.of("result", "ok", "tunnel", "2", "id", "0"), null);
        assertThrows(IllegalArgumentException.class, () -> owner.requireRemoval(accepted, null));
        assertThrows(IllegalArgumentException.class, () -> owner.requireRemoval(accepted, "8"));
        assertThrows(IllegalArgumentException.class,
                () -> new TorrentControl.ListOwner(1, 41).requireRemoval(accepted, "7"));
        assertThrows(IllegalArgumentException.class,
                () -> owner.requireRemoval(java.util.Map.of("result", "error", "tunnel", "2"), null));
        assertThrows(IllegalArgumentException.class,
                () -> owner.requireRemoval(java.util.Map.of("result", "ok"), null));
    }

    @Test
    public void mappingWriterIsReleasedOnlyAfterTheMutationEnds() {
        var calls = new java.util.ArrayList<Long>();
        java.util.function.LongPredicate release = ticket -> calls.add(ticket);
        assertFalse(TorrentControl.changeMapping(() -> 0L, ticket -> calls.add(99L), release));
        assertTrue(calls.isEmpty());
        assertTrue(TorrentControl.changeMapping(() -> 7L, ticket -> calls.add(-ticket), release));
        assertFalse(TorrentControl.changeMapping(() -> 8L, ticket -> false, release));
        assertThrows(SecurityException.class,
                () -> TorrentControl.changeMapping(() -> 9L, ticket -> {
                    throw new SecurityException();
                }, release));
        assertEquals(java.util.List.of(-7L, 7L, 8L, 9L), calls);
        assertFalse(TorrentControl.changeMapping(() -> 10L, ticket -> true, ticket -> false));
    }

    @Test
    public void removeAllBulkVariantsAreExact() {
        var owner = new TorrentControl.ListOwner(4, Long.MAX_VALUE);
        assertTrue(owner.current(4, Long.MAX_VALUE));
        assertFalse(owner.current(5, Long.MAX_VALUE));
        assertFalse(owner.current(4, 1));
        assertEquals("TORRENT-REMOVE-ALL 4 if-revision 9223372036854775807",
                owner.removeAll(false));
        assertEquals("TORRENT-REMOVE-ALL 4 if-revision 9223372036854775807 files",
                owner.removeAll(true));
    }
}
