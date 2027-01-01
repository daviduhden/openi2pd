/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: internal-first router data-directory device regressions.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.ContextWrapper;
import android.os.Process;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import java.io.File;
import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicInteger;

import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Exercises the production data-directory policy with the real app
 * Context, filesystem ownership and lock implementation. Each test
 * creates unique test subdirectories under the app-specific internal
 * and external files roots, so the production open-i2pd directory is
 * never read, created or removed.
 */
@RunWith(AndroidJUnit4.class)
public final class DataDirMigrationDeviceTest {
    @Test
    public void freshInternalSelectionAndLockUseIsolatedAppStorage() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        try (Fixture fixture = new Fixture(base)) {
            DaemonWrapper.DataDirPolicy.Selection resolved =
                    DaemonWrapper.resolveDataDirSelection(fixture.context);
            assertEquals(DaemonWrapper.DataDirStatus.internalFresh, resolved.status());
            assertEquals(fixture.internalData, canonical(resolved.dataDir()));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
            assertFalse(Files.exists(fixture.externalData, LinkOption.NOFOLLOW_LINKS));
            assertEquals(canonical(fixture.internalData.resolve("i2pd.conf").toFile()),
                    canonical(DaemonWrapper.resolveDataFileInDirectory(
                            fixture.internalData.toFile(), "i2pd.conf")));

            DaemonWrapper.DataDirPolicy.Selection prepared =
                    DaemonWrapper.withDataDirLock(fixture.context, () -> {
                        Path lock = fixture.internalBase.resolve(
                                DaemonWrapper.DataDirPolicy.LOCK_NAME);
                        assertTrue(Files.isRegularFile(lock, LinkOption.NOFOLLOW_LINKS));
                        assertTrue(DaemonWrapper.appOwnerCheck().isOwnedByApp(lock));
                        assertEquals(Process.myUid(), ownerUid(lock));
                        return DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                                fixture.externalBase, DaemonWrapper.appOwnerCheck());
                    });
            assertEquals(DaemonWrapper.DataDirStatus.internalFresh, prepared.status());
            assertEquals(fixture.internalData, canonical(prepared.dataDir()));
            assertFalse(Files.exists(fixture.externalData, LinkOption.NOFOLLOW_LINKS));
            Path lock = fixture.internalBase.resolve(DaemonWrapper.DataDirPolicy.LOCK_NAME);
            assertTrue(Files.isRegularFile(lock, LinkOption.NOFOLLOW_LINKS));
            assertTrue(DaemonWrapper.appOwnerCheck().isOwnedByApp(lock));
            assertEquals(DaemonWrapper.DataDirStatus.internalFresh,
                    DaemonWrapper.resolveDataDirSelection(fixture.context).status());
        }
    }

    @Test
    public void legacyExternalMigrationPreservesKeysAndCleansUp() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        try (Fixture fixture = new Fixture(base)) {
            byte[] keys = new byte[] {9, 8, 7, 6, 5, 4, 3, 2, 1};
            byte[] info = new byte[] {4, 4, 2, 2};
            byte[] config = "port=4444\n".getBytes(
                    java.nio.charset.StandardCharsets.US_ASCII);
            byte[] netdb = new byte[] {7, 7, 7};
            write(fixture.externalData.resolve("router.keys"), keys);
            write(fixture.externalData.resolve("router.info"), info);
            write(fixture.externalData.resolve("i2pd.conf"), config);
            write(fixture.externalData.resolve("netDb").resolve("r0")
                            .resolve("routerInfo-x.dat"), netdb);
            assertEquals(Process.myUid(),
                    ownerUid(fixture.externalData.resolve("router.keys")));

            DaemonWrapper.DataDirPolicy.Selection before =
                    DaemonWrapper.resolveDataDirSelection(fixture.context);
            assertEquals(DaemonWrapper.DataDirStatus.legacyExternalFallback, before.status());
            assertEquals(fixture.externalData, canonical(before.dataDir()));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.externalData.resolve("router.keys")));

            DaemonWrapper.DataDirPolicy.Selection migrated =
                    DaemonWrapper.withDataDirLock(fixture.context,
                            () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                                    fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertEquals(DaemonWrapper.DataDirStatus.migrated, migrated.status());
            assertEquals(R.string.data_dir_status_migrated,
                    migrated.status().getStatusStringResourceId());
            assertEquals(fixture.internalData, canonical(migrated.dataDir()));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.internalData.resolve("router.keys")));
            assertArrayEquals(info,
                    Files.readAllBytes(fixture.internalData.resolve("router.info")));
            assertArrayEquals(config,
                    Files.readAllBytes(fixture.internalData.resolve("i2pd.conf")));
            assertArrayEquals(netdb, Files.readAllBytes(fixture.internalData.resolve("netDb")
                    .resolve("r0").resolve("routerInfo-x.dat")));
            assertEquals(Process.myUid(),
                    ownerUid(fixture.internalData.resolve("router.keys")));
            assertFalse(Files.exists(fixture.externalData, LinkOption.NOFOLLOW_LINKS));
            assertFalse(Files.exists(
                    fixture.internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME),
                    LinkOption.NOFOLLOW_LINKS));
            assertFalse(Files.exists(
                    fixture.externalBase.resolve(DaemonWrapper.DataDirPolicy.TOMBSTONE_NAME),
                    LinkOption.NOFOLLOW_LINKS));
            assertNoStagingEntries(fixture.internalBase);

            DaemonWrapper.DataDirPolicy.Selection after =
                    DaemonWrapper.resolveDataDirSelection(fixture.context);
            assertEquals(DaemonWrapper.DataDirStatus.internalExisting, after.status());
            assertEquals(fixture.internalData, canonical(after.dataDir()));
        }
    }

    @Test
    public void cleanupPendingRetryFinishesWithoutKeyLoss() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        try (Fixture fixture = new Fixture(base)) {
            byte[] keys = new byte[] {1, 2, 3, 4};
            byte[] info = new byte[] {5, 5, 5};
            write(fixture.externalData.resolve("router.keys"), keys);
            write(fixture.externalData.resolve("router.info"), info);
            AtomicInteger deletions = new AtomicInteger();
            DaemonWrapper.DataDirPolicy.DeleteObserver failAfterOne = path -> {
                if (deletions.incrementAndGet() == 2)
                    throw new IOException("simulated partial tombstone delete");
            };

            DaemonWrapper.DataDirPolicy.Selection first =
                    DaemonWrapper.withDataDirLock(fixture.context,
                            () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                                    fixture.externalBase, DaemonWrapper.appOwnerCheck(),
                                    DaemonWrapper.DataDirPolicy.DEFAULT_LIMITS, path -> {},
                                    failAfterOne));
            assertEquals(DaemonWrapper.DataDirStatus.migratedCleanupPending, first.status());
            assertEquals(fixture.internalData, canonical(first.dataDir()));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.internalData.resolve("router.keys")));
            assertArrayEquals(info,
                    Files.readAllBytes(fixture.internalData.resolve("router.info")));
            Path tombstone =
                    fixture.externalBase.resolve(DaemonWrapper.DataDirPolicy.TOMBSTONE_NAME);
            Path snapshot =
                    fixture.internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME);
            assertTrue(Files.isDirectory(tombstone, LinkOption.NOFOLLOW_LINKS));
            assertTrue(Files.isRegularFile(snapshot, LinkOption.NOFOLLOW_LINKS));
            assertFalse(Files.exists(fixture.externalData, LinkOption.NOFOLLOW_LINKS));

            DaemonWrapper.DataDirPolicy.Selection retried =
                    DaemonWrapper.withDataDirLock(fixture.context,
                            () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                                    fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertEquals(DaemonWrapper.DataDirStatus.internalExisting, retried.status());
            assertEquals(fixture.internalData, canonical(retried.dataDir()));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.internalData.resolve("router.keys")));
            assertFalse(Files.exists(tombstone, LinkOption.NOFOLLOW_LINKS));
            assertFalse(Files.exists(snapshot, LinkOption.NOFOLLOW_LINKS));
        }
    }

    @Test
    public void boundedLimitsRejectOversizedAndDeepLegacyTrees() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        try (Fixture fixture = new Fixture(base)) {
            byte[] keys = new byte[] {1, 2, 3};
            write(fixture.externalData.resolve("router.keys"), keys);
            DaemonWrapper.DataDirPolicy.Limits tinyBytes =
                    new DaemonWrapper.DataDirPolicy.Limits(100, 2L, 32, 1024L);
            DaemonWrapper.DataDirPolicy.Limits tinySnapshot =
                    new DaemonWrapper.DataDirPolicy.Limits(100, 1024L, 32, 8L);
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck(), tinyBytes));
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck(), tinySnapshot,
                            path -> {}));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.externalData.resolve("router.keys")));

            Files.delete(fixture.externalData.resolve("router.keys"));
            write(fixture.externalData.resolve("a").resolve("b").resolve("c")
                            .resolve("file"), new byte[] {1});
            DaemonWrapper.DataDirPolicy.Limits tinyDepth =
                    new DaemonWrapper.DataDirPolicy.Limits(100, 1024L, 2, 1024L);
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck(), tinyDepth));
        }
    }

    @Test
    public void unsafeTreesForeignOwnershipAndConflictsFailClosed() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        byte[] keys = new byte[] {1, 2, 3};
        try (Fixture fixture = new Fixture(base)) {
            Path outside = fixture.internalBase.resolve("outside-dir");
            Path sentinel = outside.resolve("sentinel.dat");
            write(sentinel, new byte[] {5, 6});
            Files.createSymbolicLink(fixture.internalData, outside);
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertArrayEquals(new byte[] {5, 6}, Files.readAllBytes(sentinel));
        }
        try (Fixture fixture = new Fixture(base)) {
            write(fixture.externalData.resolve("router.keys"), keys);
            DaemonWrapper.DataDirPolicy.OwnerCheck foreign = path ->
                    !path.getFileName().toString().equals("router.keys");
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, foreign));
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, foreign));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
            assertArrayEquals(keys,
                    Files.readAllBytes(fixture.externalData.resolve("router.keys")));
        }
        try (Fixture fixture = new Fixture(base)) {
            write(fixture.internalData.resolve("router.keys"), new byte[] {1});
            write(fixture.externalData.resolve("router.keys"), new byte[] {2});
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertArrayEquals(new byte[] {1},
                    Files.readAllBytes(fixture.internalData.resolve("router.keys")));
            assertArrayEquals(new byte[] {2},
                    Files.readAllBytes(fixture.externalData.resolve("router.keys")));
        }
        try (Fixture fixture = new Fixture(base)) {
            write(fixture.externalData, new byte[] {1});
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.resolve(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
        }
        try (Fixture fixture = new Fixture(base)) {
            write(fixture.externalBase.resolve(DaemonWrapper.DataDirPolicy.TOMBSTONE_NAME)
                            .resolve("stale.keys"), new byte[] {1});
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.DataDirPolicy.prepare(fixture.internalBase,
                            fixture.externalBase, DaemonWrapper.appOwnerCheck()));
            assertFalse(Files.exists(fixture.internalData, LinkOption.NOFOLLOW_LINKS));
        }
        try (Fixture fixture = new Fixture(base)) {
            Path target = fixture.internalBase.resolve("lock-target.dat");
            write(target, new byte[] {1});
            Files.createSymbolicLink(fixture.internalBase.resolve(
                    DaemonWrapper.DataDirPolicy.LOCK_NAME), target);
            assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                    () -> DaemonWrapper.withDataDirLock(
                            fixture.context, () -> Boolean.TRUE));
            assertArrayEquals(new byte[] {1}, Files.readAllBytes(target));
        }
    }

    @Test
    public void statusStringsAndAboutFormattingMatchPolicyStates() throws Exception {
        Context base = ApplicationProvider.getApplicationContext();
        assertEquals(R.string.data_dir_status_pending,
                DaemonWrapper.DataDirStatus.pending.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_internal_fresh,
                DaemonWrapper.DataDirStatus.internalFresh.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_internal_existing,
                DaemonWrapper.DataDirStatus.internalExisting.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_migrated,
                DaemonWrapper.DataDirStatus.migrated.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_cleanup_pending,
                DaemonWrapper.DataDirStatus.migratedCleanupPending.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_legacy_external,
                DaemonWrapper.DataDirStatus.legacyExternalFallback.getStatusStringResourceId());
        assertEquals(R.string.data_dir_status_unsafe,
                DaemonWrapper.DataDirStatus.unsafe.getStatusStringResourceId());
        var seen = new HashSet<Integer>();
        for (DaemonWrapper.DataDirStatus status : DaemonWrapper.DataDirStatus.values()) {
            int id = status.getStatusStringResourceId();
            assertTrue("duplicate data-directory status resource", seen.add(id));
            assertFalse("empty data-directory status string",
                    base.getString(id).trim().isEmpty());
        }
        try (Fixture fixture = new Fixture(base)) {
            Method format = AboutFragment.class.getDeclaredMethod(
                    "formatDataDir", Context.class, String.class, int.class);
            format.setAccessible(true);
            String path = fixture.internalData.toString();
            String rendered = (String) format.invoke(
                    null, fixture.context, path, R.string.data_dir_status_migrated);
            assertEquals(path + "\n"
                            + fixture.context.getString(R.string.data_dir_status_migrated),
                    rendered);
            String unavailable = (String) format.invoke(
                    null, fixture.context, "", R.string.data_dir_status_unsafe);
            assertEquals(fixture.context.getString(R.string.about_data_unavailable) + "\n"
                            + fixture.context.getString(R.string.data_dir_status_unsafe),
                    unavailable);
        }
    }

    private static long ownerUid(Path path) throws IOException {
        try {
            return android.system.Os.lstat(path.toString()).st_uid;
        } catch (android.system.ErrnoException error) {
            throw new IOException("unable to read path owner", error);
        }
    }

    private static Path canonical(File file) throws IOException {
        return file.getCanonicalFile().toPath();
    }

    private static void write(Path path, byte[] bytes) throws IOException {
        Files.createDirectories(path.getParent());
        Files.write(path, bytes);
    }

    private static void assertNoStagingEntries(Path root) throws IOException {
        try (DirectoryStream<Path> entries = Files.newDirectoryStream(root)) {
            for (Path entry : entries) {
                String name = entry.getFileName().toString();
                assertFalse(name.startsWith(DaemonWrapper.DataDirPolicy.STAGING_PREFIX));
                assertFalse(name.startsWith(
                        DaemonWrapper.DataDirPolicy.SNAPSHOT_TEMP_PREFIX));
            }
        }
    }

    private static void deleteTree(Path root) throws IOException {
        if (!Files.exists(root, LinkOption.NOFOLLOW_LINKS))
            return;
        if (Files.isSymbolicLink(root)
                || !Files.isDirectory(root, LinkOption.NOFOLLOW_LINKS)) {
            Files.deleteIfExists(root);
            return;
        }
        try (DirectoryStream<Path> entries = Files.newDirectoryStream(root)) {
            for (Path child : entries)
                deleteTree(child);
        }
        Files.deleteIfExists(root);
    }

    private static final class IsolatedContext extends ContextWrapper {
        private final File filesDir;
        private final File externalFilesDir;

        IsolatedContext(Context base, File filesDir, File externalFilesDir) {
            super(base);
            this.filesDir = filesDir;
            this.externalFilesDir = externalFilesDir;
        }

        @Override
        public Context getApplicationContext() {
            return this;
        }

        @Override
        public File getFilesDir() {
            return filesDir;
        }

        @Override
        public File getExternalFilesDir(String type) {
            return externalFilesDir;
        }
    }

    private static final class Fixture implements AutoCloseable {
        final Context context;
        final File internalRoot;
        final File externalRoot;
        final Path internalBase;
        final Path externalBase;
        final Path internalData;
        final Path externalData;

        Fixture(Context base) throws IOException {
            File files = base.getFilesDir();
            File external = base.getExternalFilesDir(null);
            if (files == null)
                throw new IOException("internal files directory unavailable");
            if (external == null)
                throw new IOException("external files directory unavailable");
            String name = "open-i2pd-data-dir-test-" + UUID.randomUUID();
            internalRoot = new File(files, name);
            externalRoot = new File(external, name);
            if (!internalRoot.mkdirs())
                throw new IOException("unable to create isolated internal test root");
            if (!externalRoot.mkdirs()) {
                deleteTree(internalRoot.toPath());
                throw new IOException("unable to create isolated external test root");
            }
            internalBase = canonical(internalRoot);
            externalBase = canonical(externalRoot);
            internalData = internalBase.resolve("open-i2pd");
            externalData = externalBase.resolve("open-i2pd");
            context = new IsolatedContext(base, internalRoot, externalRoot);
        }

        @Override
        public void close() throws IOException {
            IOException failure = null;
            try {
                deleteTree(internalRoot.toPath());
            } catch (IOException error) {
                failure = error;
            }
            try {
                deleteTree(externalRoot.toPath());
            } catch (IOException error) {
                if (failure == null)
                    failure = error;
                else
                    failure.addSuppressed(error);
            }
            if (failure != null)
                throw failure;
        }
    }
}
