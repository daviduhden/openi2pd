/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: RouterDataDirPolicyTest.
 *
 * Pure-JVM tests for the internal-first router data-directory policy:
 * bounded validation, persistent snapshot checks, atomic migration
 * without key loss, external cleanup, stale staging recovery, marker
 * collision, owner checks, and cross-process lock behavior. The
 * Android Context is never constructed or called.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

public class RouterDataDirPolicyTest {
    @Rule public final TemporaryFolder folder = new TemporaryFolder();

    private static final DaemonWrapper.DataDirPolicy.OwnerCheck OWNED = path -> true;
    private static final DaemonWrapper.DataDirPolicy.CopyObserver NO_OBSERVER = path -> {};

    private static Path canonical(File file) throws IOException {
        return file.getCanonicalFile().toPath();
    }

    private static void write(Path path, byte[] bytes) throws IOException {
        Files.createDirectories(path.getParent());
        Files.write(path, bytes);
    }

    @Test
    public void freshInstallSelectsInternalStorage() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());

        DaemonWrapper.DataDirPolicy.Selection selection =
                DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED);

        assertEquals(DaemonWrapper.DataDirStatus.internalFresh, selection.status());
        assertEquals(internalData, canonical(selection.dataDir()));
        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(externalData, LinkOption.NOFOLLOW_LINKS));

        DaemonWrapper.DataDirPolicy.Selection prepared =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED);
        assertEquals(DaemonWrapper.DataDirStatus.internalFresh, prepared.status());
        assertEquals(internalData, canonical(prepared.dataDir()));
        assertFalse(Files.exists(externalData, LinkOption.NOFOLLOW_LINKS));
    }

    @Test
    public void existingExternalDataIsValidatedAndSelectedUntilMigration() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        write(externalData.resolve("router.keys"), new byte[] {1, 2, 3, 4});

        DaemonWrapper.DataDirPolicy.Selection resolved =
                DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED);
        assertEquals(DaemonWrapper.DataDirStatus.legacyExternalFallback, resolved.status());
        assertEquals(externalData, canonical(resolved.dataDir()));
        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(new byte[] {1, 2, 3, 4},
                Files.readAllBytes(externalData.resolve("router.keys")));
    }

    @Test
    public void prepareMigratesLegacyExternalDataWithoutKeyLossAndMarkerCollision()
            throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {9, 8, 7, 6, 5};
        byte[] collision = new byte[] {4, 2, 4, 2};
        write(externalData.resolve("router.keys"), keys);
        write(externalData.resolve("router.info"), new byte[] {4, 4});
        write(externalData.resolve("i2pd.conf"), new byte[] {'a', '=', '1', '\n'});
        write(externalData.resolve("netDb").resolve("r0").resolve("routerInfo-x.dat"),
                new byte[] {7, 7, 7});
        write(externalData.resolve(".legacy-external-migrated"), collision);

        DaemonWrapper.DataDirPolicy.Selection prepared =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED);

        assertEquals(DaemonWrapper.DataDirStatus.migrated, prepared.status());
        assertEquals(internalData, canonical(prepared.dataDir()));
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
        assertArrayEquals(new byte[] {4, 4},
                Files.readAllBytes(internalData.resolve("router.info")));
        assertArrayEquals(new byte[] {'a', '=', '1', '\n'},
                Files.readAllBytes(internalData.resolve("i2pd.conf")));
        assertArrayEquals(new byte[] {7, 7, 7},
                Files.readAllBytes(internalData.resolve("netDb").resolve("r0")
                        .resolve("routerInfo-x.dat")));
        assertArrayEquals(collision,
                Files.readAllBytes(internalData.resolve(".legacy-external-migrated")));
        assertFalse(Files.exists(externalData, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(
                internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME),
                LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(
                externalBase.resolve(DaemonWrapper.DataDirPolicy.TOMBSTONE_NAME),
                LinkOption.NOFOLLOW_LINKS));

        try (var entries = Files.list(internalBase)) {
            assertTrue(entries.noneMatch(path -> {
                String name = path.getFileName().toString();
                return name.startsWith(DaemonWrapper.DataDirPolicy.STAGING_PREFIX)
                        || name.startsWith(DaemonWrapper.DataDirPolicy.SNAPSHOT_TEMP_PREFIX);
            }));
        }
        assertEquals(DaemonWrapper.DataDirStatus.internalExisting,
                DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED)
                        .status());
    }

    @Test
    public void postMoveConcurrentEditBlocksCleanupRetryUntilRestored() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {1, 3, 5, 7};
        write(externalData.resolve("router.keys"), keys);
        DaemonWrapper.DataDirPolicy.OwnerCheck ownerAfterMove = path ->
                !Files.exists(internalData, LinkOption.NOFOLLOW_LINKS);

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(
                        internalBase, externalBase, ownerAfterMove));

        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
        assertArrayEquals(keys, Files.readAllBytes(externalData.resolve("router.keys")));
        Path snapshot = internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME);
        assertTrue(Files.isRegularFile(snapshot, LinkOption.NOFOLLOW_LINKS));

        byte[] edited = new byte[] {9, 9, 9};
        write(externalData.resolve("router.keys"), edited);
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(
                        internalBase, externalBase, OWNED));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(
                        internalBase, externalBase, OWNED));
        assertArrayEquals(edited, Files.readAllBytes(externalData.resolve("router.keys")));
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
        assertTrue(Files.isRegularFile(snapshot, LinkOption.NOFOLLOW_LINKS));

        write(externalData.resolve("router.keys"), keys);
        DaemonWrapper.DataDirPolicy.Selection retried =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED);
        assertEquals(DaemonWrapper.DataDirStatus.internalExisting, retried.status());
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
        assertFalse(Files.exists(externalData, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(snapshot, LinkOption.NOFOLLOW_LINKS));
    }

    @Test
    public void resolveAndPrepareRejectUnsafeLegacySubtree() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {1, 2};
        write(externalData.resolve("router.keys"), keys);
        Path outside = folder.newFolder("outside").toPath();
        Files.write(outside.resolve("sentinel"), new byte[] {5});
        Files.createSymbolicLink(externalData.resolve("linked"), outside.resolve("sentinel"));

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED));
        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(externalData.resolve("router.keys")));
        assertArrayEquals(new byte[] {5}, Files.readAllBytes(outside.resolve("sentinel")));
    }

    @Test
    public void foreignOwnerInLegacySubtreeFailsClosedWithoutMovingKeys() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {2, 4, 6, 8};
        write(externalData.resolve("router.keys"), keys);
        write(externalData.resolve("netDb").resolve("foreign.dat"), new byte[] {3});
        DaemonWrapper.DataDirPolicy.OwnerCheck foreignChild = path ->
                !path.getFileName().toString().equals("foreign.dat");

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(
                        internalBase, externalBase, foreignChild));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(
                        internalBase, externalBase, foreignChild));
        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(externalData.resolve("router.keys")));
    }

    @Test
    public void boundedLimitsRejectOversizedAndDeepLegacyTrees() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        write(externalData.resolve("router.keys"), new byte[] {1, 2, 3});
        DaemonWrapper.DataDirPolicy.Limits tinyBytes =
                new DaemonWrapper.DataDirPolicy.Limits(100, 2L, 32, 1024L);
        DaemonWrapper.DataDirPolicy.Limits tinyEntries =
                new DaemonWrapper.DataDirPolicy.Limits(1, 1024L, 32, 1024L);
        DaemonWrapper.DataDirPolicy.Limits tinySnapshot =
                new DaemonWrapper.DataDirPolicy.Limits(100, 1024L, 32, 8L);

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(
                        internalBase, externalBase, OWNED, tinyBytes));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(
                        internalBase, externalBase, OWNED, tinyEntries));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED,
                        tinySnapshot, NO_OBSERVER));

        Path deep = externalData.resolve("a").resolve("b").resolve("c");
        write(deep.resolve("file"), new byte[] {1});
        Files.delete(externalData.resolve("router.keys"));
        DaemonWrapper.DataDirPolicy.Limits tinyDepth =
                new DaemonWrapper.DataDirPolicy.Limits(100, 1024L, 2, 1024L);
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(
                        internalBase, externalBase, OWNED, tinyDepth));
    }

    @Test
    public void copyFailureRevalidatesAndFallsBackToValidatedExternalTree() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {6, 5, 4, 3};
        write(externalData.resolve("router.keys"), keys);
        DaemonWrapper.DataDirPolicy.CopyObserver failFirst = path -> {
            if (path.getFileName().toString().equals("router.keys")) {
                throw new IOException("simulated copy failure");
            }
        };

        DaemonWrapper.DataDirPolicy.Selection fallback =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED,
                        DaemonWrapper.DataDirPolicy.DEFAULT_LIMITS, failFirst);

        assertEquals(DaemonWrapper.DataDirStatus.legacyExternalFallback, fallback.status());
        assertEquals(externalData, canonical(fallback.dataDir()));
        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(
                internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME),
                LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(externalData.resolve("router.keys")));
        try (var entries = Files.list(internalBase)) {
            assertTrue(entries.noneMatch(path ->
                    path.getFileName().toString().startsWith(
                            DaemonWrapper.DataDirPolicy.STAGING_PREFIX)));
        }
    }

    @Test
    public void copyFailureWithUnsafeExternalSubtreeFailsClosed() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        write(externalData.resolve("router.keys"), new byte[] {8, 8, 8});
        Path outside = folder.newFolder("outside").toPath();
        Path target = outside.resolve("target");
        Files.write(target, new byte[] {1});
        DaemonWrapper.DataDirPolicy.CopyObserver unsafeAfterFailure = path -> {
            if (path.getFileName().toString().equals("router.keys")) {
                Files.delete(path);
                Files.createSymbolicLink(path, target);
                throw new IOException("simulated copy failure");
            }
        };

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED,
                        DaemonWrapper.DataDirPolicy.DEFAULT_LIMITS, unsafeAfterFailure));

        assertFalse(Files.exists(internalData, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(new byte[] {1}, Files.readAllBytes(target));
        assertTrue(Files.isSymbolicLink(externalData.resolve("router.keys")));
    }

    @Test
    public void partialTombstoneDeletionRetryFinishesWithoutStuckUnsafe() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {1, 2, 3, 4};
        write(externalData.resolve("router.keys"), keys);
        write(externalData.resolve("router.info"), new byte[] {5, 5, 5});
        AtomicInteger deleteCalls = new AtomicInteger();
        DaemonWrapper.DataDirPolicy.DeleteObserver failAfterOne = path -> {
            if (deleteCalls.incrementAndGet() == 2) {
                throw new IOException("simulated partial tombstone delete");
            }
        };

        DaemonWrapper.DataDirPolicy.Selection first =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED,
                        DaemonWrapper.DataDirPolicy.DEFAULT_LIMITS, NO_OBSERVER,
                        failAfterOne);

        assertEquals(DaemonWrapper.DataDirStatus.migratedCleanupPending, first.status());
        assertEquals(internalData, canonical(first.dataDir()));
        Path tombstone = externalBase.resolve(DaemonWrapper.DataDirPolicy.TOMBSTONE_NAME);
        Path snapshot = internalBase.resolve(DaemonWrapper.DataDirPolicy.SNAPSHOT_NAME);
        assertTrue(Files.exists(tombstone, LinkOption.NOFOLLOW_LINKS));
        assertTrue(Files.isRegularFile(snapshot, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));

        DaemonWrapper.DataDirPolicy.Selection retried =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED);

        assertEquals(DaemonWrapper.DataDirStatus.internalExisting, retried.status());
        assertEquals(internalData, canonical(retried.dataDir()));
        assertFalse(Files.exists(tombstone, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(snapshot, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
    }

    @Test
    public void androidLockerUsesWritableChannelAndPublishesSelectionUnderLock()
            throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        byte[] keys = new byte[] {4, 3, 2, 1};
        write(externalData.resolve("router.keys"), keys);
        AtomicReference<DaemonWrapper.DataDirPolicy.Selection> published =
                new AtomicReference<>();

        DaemonWrapper.DataDirPolicy.Selection prepared =
                DaemonWrapper.DataDirPolicy.withLock(
                        internalBase, OWNED, DaemonWrapper.DataDirPolicy.androidLocker(),
                        () -> {
                            DaemonWrapper.DataDirPolicy.Selection selection =
                                    DaemonWrapper.DataDirPolicy.prepare(
                                            internalBase, externalBase, OWNED);
                            published.set(selection);
                            return selection;
                        });

        assertEquals(DaemonWrapper.DataDirStatus.migrated, prepared.status());
        assertEquals(prepared, published.get());
        assertEquals(internalData, canonical(prepared.dataDir()));
        assertFalse(Files.exists(externalData, LinkOption.NOFOLLOW_LINKS));
        assertArrayEquals(keys, Files.readAllBytes(internalData.resolve("router.keys")));
        assertTrue(Files.isRegularFile(
                internalBase.resolve(DaemonWrapper.DataDirPolicy.LOCK_NAME),
                LinkOption.NOFOLLOW_LINKS));

        DaemonWrapper.DataDirPolicy.Selection later =
                DaemonWrapper.DataDirPolicy.withLock(
                        internalBase, OWNED, DaemonWrapper.DataDirPolicy.androidLocker(),
                        () -> DaemonWrapper.DataDirPolicy.resolve(
                                internalBase, externalBase, OWNED));
        assertEquals(DaemonWrapper.DataDirStatus.internalExisting, later.status());
        assertEquals(internalData, canonical(later.dataDir()));
    }

    @Test
    public void staleStagingWithCopiedKeysIsReclaimedAtPrepareStart() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path staging = internalBase.resolve(
                DaemonWrapper.DataDirPolicy.STAGING_PREFIX + "stale");
        write(staging.resolve("router.keys"), new byte[] {1});
        Path tempSnapshot = internalBase.resolve(
                DaemonWrapper.DataDirPolicy.SNAPSHOT_TEMP_PREFIX + "stale.tmp");
        write(tempSnapshot, new byte[] {2});

        DaemonWrapper.DataDirPolicy.Selection prepared =
                DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED);

        assertEquals(DaemonWrapper.DataDirStatus.internalFresh, prepared.status());
        assertFalse(Files.exists(staging, LinkOption.NOFOLLOW_LINKS));
        assertFalse(Files.exists(tempSnapshot, LinkOption.NOFOLLOW_LINKS));
    }

    @Test
    public void unsafeStaleStagingFailsClosed() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path staging = internalBase.resolve(
                DaemonWrapper.DataDirPolicy.STAGING_PREFIX + "unsafe");
        Files.createDirectories(staging);
        Path outside = folder.newFolder("outside").toPath();
        Files.write(outside.resolve("target"), new byte[] {1});
        Files.createSymbolicLink(staging.resolve("escape"), outside.resolve("target"));

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED));
        assertTrue(Files.isSymbolicLink(staging.resolve("escape")));
    }

    @Test
    public void existingInternalTreeIsBoundedAndOwnerValidated() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        write(internalData.resolve("router.keys"), new byte[] {1});
        Path outside = folder.newFolder("outside").toPath();
        Files.write(outside.resolve("target"), new byte[] {2});
        Files.createSymbolicLink(internalData.resolve("link"), outside.resolve("target"));

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED));

        Files.delete(internalData.resolve("link"));
        DaemonWrapper.DataDirPolicy.OwnerCheck foreign =
                path -> !path.getFileName().toString().equals("router.keys");
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(
                        internalBase, externalBase, foreign));
    }

    @Test
    public void conflictingInternalAndExternalDataFailsClosed() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path internalData = canonical(internalBase.resolve("open-i2pd").toFile());
        Path externalData = canonical(externalBase.resolve("open-i2pd").toFile());
        write(internalData.resolve("router.keys"), new byte[] {1});
        write(externalData.resolve("router.keys"), new byte[] {2});

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED));
        assertArrayEquals(new byte[] {1},
                Files.readAllBytes(internalData.resolve("router.keys")));
        assertArrayEquals(new byte[] {2},
                Files.readAllBytes(externalData.resolve("router.keys")));
    }

    @Test
    public void symbolicLinkDataDirectoryIsRejected() throws IOException {
        Path internalBase = folder.newFolder("files").toPath();
        Path externalBase = folder.newFolder("external").toPath();
        Path outside = folder.newFolder("outside").toPath();
        Files.createSymbolicLink(internalBase.resolve("open-i2pd"), outside);

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.resolve(internalBase, externalBase, OWNED));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.prepare(internalBase, externalBase, OWNED));
    }

    @Test
    public void configFileResolutionRejectsTraversalSymlinksAndForeignOwners() throws IOException {
        Path dataDir = folder.newFolder("data").toPath();
        Path outside = folder.newFolder("outside").toPath();
        Files.write(outside.resolve("target"), new byte[] {1});

        File resolved = DaemonWrapper.resolveDataFileInDirectory(
                dataDir.toFile(), "i2pd.conf", OWNED);
        assertEquals(canonical(dataDir.resolve("i2pd.conf").toFile()),
                canonical(resolved));
        write(dataDir.resolve("i2pd.conf"), new byte[] {3});
        assertEquals(canonical(dataDir.resolve("i2pd.conf").toFile()),
                canonical(DaemonWrapper.resolveDataFileInDirectory(
                        dataDir.toFile(), "i2pd.conf", OWNED)));

        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                dataDir.toFile(), "../escape", OWNED));
        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                dataDir.toFile(), "nested/config", OWNED));
        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                dataDir.toFile(), "", OWNED));

        Files.createDirectory(dataDir.resolve("directory.conf"));
        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                dataDir.toFile(), "directory.conf", OWNED));

        Path linkedData = folder.newFolder("linked-data").toPath();
        Files.createSymbolicLink(linkedData.resolve("i2pd.conf"), outside.resolve("target"));
        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                linkedData.toFile(), "i2pd.conf", OWNED));

        Path linkedDir = folder.getRoot().toPath().resolve("linked-dir");
        Files.createSymbolicLink(linkedDir, dataDir);
        assertThrows(IOException.class, () -> DaemonWrapper.resolveDataFileInDirectory(
                linkedDir.toFile(), "i2pd.conf", OWNED));

        DaemonWrapper.DataDirPolicy.OwnerCheck foreignDir = path ->
                !path.getFileName().toString().equals("data");
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.resolveDataFileInDirectory(
                        dataDir.toFile(), "i2pd.conf", foreignDir));

        DaemonWrapper.DataDirPolicy.OwnerCheck foreignFile = path ->
                !path.getFileName().toString().equals("i2pd.conf");
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.resolveDataFileInDirectory(
                        dataDir.toFile(), "i2pd.conf", foreignFile));
    }

    @Test
    public void dataDirLockSerializesActionsAndRejectsUnsafeLockEntries() throws Exception {
        Path internalBase = folder.newFolder("files").toPath();
        CountDownLatch firstEntered = new CountDownLatch(1);
        CountDownLatch releaseFirst = new CountDownLatch(1);
        CountDownLatch secondEntered = new CountDownLatch(1);
        AtomicInteger active = new AtomicInteger();
        AtomicInteger maximum = new AtomicInteger();
        AtomicReference<Throwable> failure = new AtomicReference<>();

        Thread first = new Thread(() -> {
            try {
                DaemonWrapper.DataDirPolicy.withLock(
                        internalBase, OWNED, DaemonWrapper.DataDirPolicy.nioLocker(), () -> {
                            maximum.accumulateAndGet(active.incrementAndGet(), Math::max);
                            firstEntered.countDown();
                            try {
                                if (!releaseFirst.await(5, TimeUnit.SECONDS)) {
                                    throw new IOException("timeout");
                                }
                            } catch (InterruptedException interrupted) {
                                Thread.currentThread().interrupt();
                                throw new IOException(interrupted);
                            }
                            active.decrementAndGet();
                            return null;
                        });
            } catch (Throwable thrown) {
                failure.compareAndSet(null, thrown);
            }
        });
        Thread second = new Thread(() -> {
            try {
                DaemonWrapper.DataDirPolicy.withLock(
                        internalBase, OWNED, DaemonWrapper.DataDirPolicy.nioLocker(), () -> {
                            maximum.accumulateAndGet(active.incrementAndGet(), Math::max);
                            active.decrementAndGet();
                            secondEntered.countDown();
                            return null;
                        });
            } catch (Throwable thrown) {
                failure.compareAndSet(null, thrown);
            }
        });

        first.start();
        assertTrue(firstEntered.await(5, TimeUnit.SECONDS));
        second.start();
        assertFalse(secondEntered.await(200, TimeUnit.MILLISECONDS));
        releaseFirst.countDown();
        assertTrue(secondEntered.await(5, TimeUnit.SECONDS));
        first.join(5000);
        second.join(5000);
        assertNull(failure.get());
        assertEquals(1, maximum.get());

        Path outside = folder.newFolder("outside").toPath();
        Files.write(outside.resolve("target"), new byte[] {1});
        Path unsafeBase = folder.newFolder("unsafe-files").toPath();
        Files.createSymbolicLink(
                unsafeBase.resolve(DaemonWrapper.DataDirPolicy.LOCK_NAME),
                outside.resolve("target"));
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.withLock(
                        unsafeBase, OWNED, DaemonWrapper.DataDirPolicy.nioLocker(), () -> null));

        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.withLock(
                        internalBase, OWNED, DaemonWrapper.DataDirPolicy.nioLocker(), () -> {
                            throw new RuntimeException("action failure");
                        }));
        DaemonWrapper.DataDirPolicy.withLock(
                internalBase, OWNED, DaemonWrapper.DataDirPolicy.nioLocker(), () -> null);

        Path foreignBase = folder.newFolder("foreign-files").toPath();
        assertThrows(DaemonWrapper.DataDirPolicy.UnsafeDataException.class,
                () -> DaemonWrapper.DataDirPolicy.withLock(
                        foreignBase, path -> false,
                        DaemonWrapper.DataDirPolicy.nioLocker(), () -> null));
    }

    @Test
    public void snapshotCodecPropagatesDataDirStatusAndPath() throws IOException {
        RouterSnapshot snapshot = RouterSnapshot.empty(
                        DaemonWrapper.State.stopped, "", "", 0L)
                .withDataDir(DaemonWrapper.DataDirStatus.legacyExternalFallback,
                        "/app-specific/open-i2pd");
        RouterSnapshot decoded = RouterControlCodec.snapshot(
                RouterControlCodec.snapshot(snapshot));
        assertEquals(DaemonWrapper.DataDirStatus.legacyExternalFallback,
                decoded.dataDirStatus());
        assertEquals("/app-specific/open-i2pd", decoded.dataDirPath());
        assertThrows(IOException.class, () -> {
            byte[] bytes = RouterControlCodec.snapshot(snapshot);
            RouterControlCodec.snapshot(java.util.Arrays.copyOf(bytes, bytes.length - 1));
        });
    }
}
