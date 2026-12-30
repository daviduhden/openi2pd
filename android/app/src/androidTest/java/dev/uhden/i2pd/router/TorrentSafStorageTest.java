/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 * openi2pd: SAF capability input regressions, manual device CI only.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.*;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import org.junit.Test;
import org.junit.runner.RunWith;

@RunWith(AndroidJUnit4.class)
public final class TorrentSafStorageTest {
    @Test
    public void canceledSelectionRollsBackOnlyBeforeCommitStarts() {
        var authority = new TorrentSafStorage.MappingAuthority();
        int[] releases = {0};
        Runnable rollback = () -> releases[0]++;
        assertFalse(authority.run(() -> authority.publishSelection("key", () -> false,
                TorrentSafStorageTest::failUnexpectedGrantMutation, () -> fail(), rollback)));
        assertEquals(1, releases[0]);
        assertThrows(SecurityException.class,
                () -> authority.run(() -> authority.publishSelection("key", () -> {
                    throw new SecurityException();
                }, TorrentSafStorageTest::failUnexpectedGrantMutation, () -> fail(), rollback)));
        assertEquals(2, releases[0]);
        assertTrue(authority.run(() -> authority.publishSelection(
                "key", () -> true, () -> true, () -> {}, rollback)));
        assertFalse(authority.run(() -> authority.publishSelection(
                "key", () -> true, () -> false, () -> fail(), rollback)));
        assertEquals(2, releases[0]);
        assertFalse(authority.run(TorrentSafStorageTest::failUnexpectedGrantMutation));
    }

    @Test
    public void backendProbeRequiresOneStableReadableMappingOrConfirmedAbsence() {
        var authority = new TorrentSafStorage.MappingAuthority();
        String[] mapping = {null};
        java.util.function.Supplier<String> lookup = () -> mapping[0];
        assertTrue(authority.matches("key", false, lookup, ignored -> false));
        assertFalse(authority.matches("key", true, lookup, ignored -> true));
        mapping[0] = "content://fixture/tree/one";
        assertFalse(authority.matches("key", false, lookup, ignored -> true));
        assertTrue(authority.matches("key", true, lookup, mapping[0]::equals));
        assertFalse(authority.matches("key", true, lookup, ignored -> false));
        assertFalse(authority.matches("key", true, lookup, uri -> {
            assertFalse(Thread.holdsLock(authority));
            mapping[0] = "content://fixture/tree/two";
            return true;
        }));
        assertFalse(authority.matches("key", true, lookup, ignored -> {
            throw new SecurityException();
        }));
        assertFalse(authority.run(() -> authority.commit("key", () -> false, () -> fail())));
        assertFalse(authority.matches("key", true, lookup, ignored -> true));
        mapping[0] = null;
        assertFalse(authority.matches("key", false, lookup, ignored -> false));
    }

    @Test
    public void failedGrantMutationMasksMemoryAndBlocksDeferredRelease() {
        for (boolean detach : new boolean[] {false, true}) {
            int[] maintenance = {0};
            var authority = new TorrentSafStorage.MappingAuthority(() -> maintenance[0]++);
            var memory = new java.util.HashMap<String, String>();
            memory.put("target", "old");
            assertFalse(authority.run(() -> authority.commit("target", () -> {
                if (detach) {
                    memory.remove("target");
                    return false;
                }
                memory.put("target", "replacement");
                throw new IllegalStateException();
            }, () -> fail("ambiguous result must not publish"))));
            assertEquals(detach ? null : "replacement", memory.get("target"));
            assertTrue(authority.read(null, true, () -> !memory.isEmpty()));
            assertTrue(authority.read("target", true, () -> memory.containsKey("target")));
            assertEquals("unavailable",
                    authority.read("target", "unavailable", () -> memory.get("target")));
            assertEquals("other", authority.read("sibling", "", () -> "other"));
            assertFalse(authority.run(() -> failUnexpectedGrantMutation()));
            assertEquals(1, maintenance[0]);
        }
    }

    @Test
    public void publishGrantOnlyAfterCachedRootRetires() throws Exception {
        var authority = new TorrentSafStorage.MappingAuthority();
        var entered = new java.util.concurrent.CountDownLatch(1);
        var leave = new java.util.concurrent.CountDownLatch(1);
        var worker = java.util.concurrent.Executors.newSingleThreadExecutor();
        String[] cached = {"old"};
        try {
            var result = worker.submit(
                    ()
                            -> authority.run(
                                    ()
                                            -> authority.commit("key",
                                                    ()
                                                            -> {
                                                        entered.countDown();
                                                        try {
                                                            return leave.await(5,
                                                                    java.util.concurrent.TimeUnit
                                                                            .SECONDS);
                                                        } catch (InterruptedException interrupted) {
                                                            Thread.currentThread().interrupt();
                                                            return false;
                                                        }
                                                    },
                                                    () -> {
                                                        assertEquals("",
                                                                authority.read("key", "",
                                                                        () -> cached[0]));
                                                        cached[0] = "new";
                                                    })));
            assertTrue(entered.await(5, java.util.concurrent.TimeUnit.SECONDS));
            assertEquals("", authority.read("key", "", () -> cached[0]));
            leave.countDown();
            assertTrue(result.get(5, java.util.concurrent.TimeUnit.SECONDS));
            assertEquals("new", authority.read("key", "", () -> cached[0]));
            assertTrue(authority.run(() -> true));
        } finally {
            leave.countDown();
            worker.shutdownNow();
            assertTrue(worker.awaitTermination(5, java.util.concurrent.TimeUnit.SECONDS));
        }
    }

    @Test
    public void payloadStorageStatusMapIsClosedAndLocalized() {
        assertEquals(R.string.torrent_storage_status_unavailable,
                TorrentsFragment.storageStatusResource("unavailable"));
        assertEquals(R.string.torrent_storage_status_private,
                TorrentsFragment.storageStatusResource("private"));
        assertEquals(R.string.torrent_storage_status_revoked,
                TorrentsFragment.storageStatusResource("revoked"));
        assertEquals(R.string.torrent_storage_status_read_only,
                TorrentsFragment.storageStatusResource("read-only"));
        assertEquals(R.string.torrent_storage_status_cancelling,
                TorrentsFragment.storageStatusResource("cancelling"));
        assertEquals(R.string.torrent_storage_status_broker_unavailable,
                TorrentsFragment.storageStatusResource("broker-unavailable"));
        assertEquals(R.string.torrent_storage_status_reconnecting,
                TorrentsFragment.storageStatusResource("reconnecting"));
        assertEquals(R.string.torrent_storage_status_connected,
                TorrentsFragment.storageStatusResource("connected"));
        assertEquals(R.string.value_unknown, TorrentsFragment.storageStatusResource(""));
        assertEquals(R.string.value_unknown, TorrentsFragment.storageStatusResource(null));
        assertEquals(R.string.value_unknown,
                TorrentsFragment.storageStatusResource("provider supplied text"));
    }

    @Test
    public void retiredLeaseDrainsAtNextAuthorityEntryAfterContention() throws Exception {
        var leases = new TorrentSafGrantLeases();
        var authority = new TorrentSafStorage.MappingAuthority(leases::drain);
        int[] released = {0};
        var token = leases.acquire("content://fixture/document", 1,
                () -> 0, modes -> {}, () -> false, modes -> released[0]++);
        var entered = new java.util.concurrent.CountDownLatch(1);
        var leave = new java.util.concurrent.CountDownLatch(1);
        var worker = java.util.concurrent.Executors.newSingleThreadExecutor();
        var operation = worker.submit(() -> authority.run(() -> {
            entered.countDown();
            try {
                return leave.await(5, java.util.concurrent.TimeUnit.SECONDS);
            } catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
                return false;
            }
        }));
        try {
            // Hold the first grant mutation across retirement so the
            // next admitted operation must drain the deferred release.
            assertTrue(entered.await(5, java.util.concurrent.TimeUnit.SECONDS));
            assertTrue(leases.retire(token));
            assertFalse(authority.run(() -> failUnexpectedGrantMutation()));
            assertEquals(0, released[0]);
            leave.countDown();
            assertTrue(operation.get(5, java.util.concurrent.TimeUnit.SECONDS));
            assertTrue(authority.run(() -> true));
            assertEquals(1, released[0]);
            assertFalse(leases.retire(token));
        } finally {
            leave.countDown();
            worker.shutdownNow();
            assertTrue(worker.awaitTermination(5, java.util.concurrent.TimeUnit.SECONDS));
        }
    }

    private static boolean failUnexpectedGrantMutation() {
        fail("busy grant authority must not run the mutation");
        return false;
    }

    @Test
    public void replacingTreeReleasesBothOldModesAndPreservesSharedGrants() {
        String oldTree = "content://dev.uhden.i2pd.fixture/tree/old";
        String newReadOnlyTree = "content://dev.uhden.i2pd.fixture/tree/read-only";
        var grants = new java.util.HashMap<String, String>();
        grants.put("replaced", newReadOnlyTree);
        java.util.List<android.net.Uri> released = new java.util.ArrayList<>();
        java.util.List<Integer> modes = new java.util.ArrayList<>();
        java.util.function.BiConsumer<android.net.Uri, Integer> release = (uri, flags) -> {
            released.add(uri);
            modes.add(flags);
        };

        grants.put("other-torrent", oldTree);
        assertFalse(TorrentSafStorage.releaseUnreferencedGrant(
                () -> grants, oldTree, "replaced", release));
        assertTrue(released.isEmpty());

        grants.remove("other-torrent");
        assertTrue(TorrentSafStorage.releaseUnreferencedGrant(
                () -> grants, oldTree, "replaced", release));
        assertEquals(java.util.Collections.singletonList(android.net.Uri.parse(oldTree)), released);
        assertEquals(java.util.Collections.singletonList(
                             android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION
                             | android.content.Intent.FLAG_GRANT_WRITE_URI_PERMISSION),
                modes);
    }

    @Test
    public void grantReleaseFailureRemainsBoundedAndDoesNotAlterMappings() {
        String oldTree = "content://dev.uhden.i2pd.fixture/tree/old";
        String newTree = "content://dev.uhden.i2pd.fixture/tree/new";
        var grants = new java.util.HashMap<String, String>();
        grants.put("replaced", newTree);
        int[] attempts = {0};
        assertFalse(TorrentSafStorage.releaseUnreferencedGrant(
                () -> grants, oldTree, "replaced", (uri, flags) -> {
                    attempts[0]++;
                    throw new SecurityException();
                }));
        assertEquals(1, attempts[0]);
        assertEquals(newTree, grants.get("replaced"));
    }

    @Test
    public void grantAuthorityRejectsConcurrentAndReentrantMutation() throws Exception {
        var authority = new TorrentSafStorage.MappingAuthority();
        assertTrue(authority.run(() -> {
            assertFalse(authority.run(() -> {
                fail("reentrant grant mutation must not run");
                return true;
            }));
            return true;
        }));

        var entered = new java.util.concurrent.CountDownLatch(1);
        var release = new java.util.concurrent.CountDownLatch(1);
        var worker = java.util.concurrent.Executors.newSingleThreadExecutor();
        var active = worker.submit(() -> authority.run(() -> {
            entered.countDown();
            try {
                return release.await(5, java.util.concurrent.TimeUnit.SECONDS);
            } catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
                return false;
            }
        }));
        try {
            assertTrue(entered.await(5, java.util.concurrent.TimeUnit.SECONDS));
            assertFalse(authority.run(() -> {
                fail("concurrent grant mutation must not run");
                return true;
            }));
            release.countDown();
            assertTrue(active.get(5, java.util.concurrent.TimeUnit.SECONDS));
            assertTrue(authority.run(() -> true));
        } finally {
            release.countDown();
            worker.shutdownNow();
            assertTrue(worker.awaitTermination(5, java.util.concurrent.TimeUnit.SECONDS));
        }
    }

    @Test
    public void frameworkReleaseCannotReenterWithAStaleSnapshot() {
        String oldTree = "content://dev.uhden.i2pd.fixture/tree/old";
        var grants = new java.util.HashMap<String, String>();
        int[] reads = {0}, releases = {0};
        assertTrue(TorrentSafStorage.releaseUnreferencedGrant(
                ()
                        -> {
                    reads[0]++;
                    return grants;
                },
                oldTree, null,
                (uri, flags) -> {
                    releases[0]++;
                    assertFalse(TorrentSafStorage.releaseUnreferencedGrant(
                            ()
                                    -> {
                                fail("a reentrant snapshot read must not run");
                                return grants;
                            },
                            oldTree, null,
                            (nestedUri, nestedModes) -> fail("nested release must not run")));
                }));
        assertEquals(1, reads[0]);
        assertEquals(1, releases[0]);
    }

    @Test
    public void rejectsTraversalAndAmbiguousNames() {
        for (String path :
                new String[] {"", "/file", "a/../file", "a//file", "a/./b", "a\u0000b", "a/"})
            assertFalse(path, TorrentSafStorageService.validPath(path));
        assertTrue(TorrentSafStorageService.validPath("torrent/subdirectory/file.bin"));
        assertTrue(TorrentSafStorageService.validPath("日本語/part.bin"));
        // Android display names may legally contain these; they are not
        // POSIX separators here.
        assertTrue(TorrentSafStorageService.validPath("Album/Track 1: Intro.flac"));
        assertTrue(TorrentSafStorageService.validPath("weird\\name.bin"));
    }
    @Test
    public void rejectsOverflowAndOversizeTransfers() {
        assertTrue(TorrentSafStorageService.validRange(32768, 16384, 16384));
        assertTrue(TorrentSafStorageService.validRange(0, 0, 0));
        assertFalse(TorrentSafStorageService.validRange(32768, 16384, 16385));
        assertFalse(TorrentSafStorageService.validRange(Long.MAX_VALUE, Long.MAX_VALUE, 1));
        assertFalse(TorrentSafStorageService.validRange(1, -1, 1));
        assertFalse(TorrentSafStorageService.validRange(1, 0, -1));
        assertFalse(TorrentSafStorageService.validRange(10, 11, 0));
    }
    @Test
    public void deletionRejectsReplacedDocumentWithSameLength() throws Exception {
        java.io.File directory =
                androidx.test.platform.app.InstrumentationRegistry.getInstrumentation()
                        .getTargetContext()
                        .getCacheDir();
        java.io.File source = java.io.File.createTempFile("saf-delete", ".bin", directory);
        java.io.File replacement = java.io.File.createTempFile("saf-replaced", ".bin", directory);
        try {
            try (var data = new java.io.RandomAccessFile(source, "rw")) {
                data.setLength(16);
            }
            try (var data = new java.io.RandomAccessFile(replacement, "rw")) {
                data.setLength(16);
            }
            try (var opened = android.os.ParcelFileDescriptor.open(
                         source, android.os.ParcelFileDescriptor.MODE_READ_ONLY)) {
                var original = android.system.Os.fstat(opened.getFileDescriptor());
                assertTrue(TorrentSafStorageService.sameDocument(original, original, 16));
                assertFalse(TorrentSafStorageService.sameDocument(original, original, 17));
                android.system.Os.rename(replacement.getAbsolutePath(), source.getAbsolutePath());
                try (var fresh = android.os.ParcelFileDescriptor.open(
                             source, android.os.ParcelFileDescriptor.MODE_READ_ONLY)) {
                    assertFalse(TorrentSafStorageService.sameDocument(
                            original, android.system.Os.fstat(fresh.getFileDescriptor()), 16));
                }
            }
        } finally {
            source.delete();
            replacement.delete();
        }
    }
    @Test
    public void rejectsUnboundedPaths() {
        assertFalse(TorrentSafStorageService.validPath(repeat("x", 256)));
        assertFalse(TorrentSafStorageService.validPath(repeat("a/", 33) + "file"));
    }
    @Test
    public void nestedFixturePathsFollowThePathPolicy() {
        // The multi-file fixture layout is exactly what the engine
        // opens.
        for (String path : new String[] {
                     "torrent/part-00001.bin", "torrent/sub/part-00002.bin", "torrent/empty.bin"})
            assertTrue(path, TorrentSafStorageService.validPath(path));
        for (String path : new String[] {"/torrent/part-00001.bin", "torrent/../part-00001.bin",
                     "torrent//part-00001.bin", "torrent/./part-00001.bin", "torrent/",
                     "torrent/part-00001.bin\u0000", "torrent/part-00001.bin\n",
                     "torrent/part-00001.bin\t"})
            assertFalse(path, TorrentSafStorageService.validPath(path));
    }
    @Test
    public void exactSizeRulesAreEnforcedOnOpen() {
        // A read-only open must match the declared length exactly; only
        // a write-mode open may extend an existing shorter document.
        assertFalse(TorrentSafPolicy.canExtendExisting(false, 0, 16384));
        assertTrue(TorrentSafPolicy.canExtendExisting(true, 0, 16384));
        assertTrue(TorrentSafPolicy.canExtendExisting(true, 12000, 16384));
        assertFalse(TorrentSafPolicy.canExtendExisting(true, 16384, 16384));
        assertFalse(TorrentSafPolicy.canExtendExisting(true, 16385, 16384));
        // The final commit of an export still requires the exact size.
        assertTrue(TorrentSafPolicy.exportSizeAllowed(16384, 0));
        assertTrue(TorrentSafPolicy.exportSizeAllowed(16384, 16384));
        assertFalse(TorrentSafPolicy.exportSizeAllowed(16384, 16385));
    }
    @Test
    public void zeroLengthDocumentsTransferNothing() {
        assertTrue(TorrentSafStorageService.validRange(0, 0, 0));
        assertFalse(TorrentSafStorageService.validRange(0, 0, 1));
        assertFalse(TorrentSafStorageService.validRange(0, 1, 0));
    }
    // String.repeat is API 33; instrumentation must still run on API
    // 29.
    private static String repeat(String value, int count) {
        StringBuilder result = new StringBuilder(value.length() * count);
        for (int i = 0; i < count; ++i)
            result.append(value);
        return result.toString();
    }
}
