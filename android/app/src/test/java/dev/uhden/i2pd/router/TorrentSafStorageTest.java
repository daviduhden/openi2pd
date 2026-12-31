/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentSafStorageTest.
 *
 * Pure-JVM regressions for SAF open admission, write-mode extension
 * cancellation and the separation between declared length and verified
 * descriptor size. No provider, Binder stub or device is required.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import java.io.IOException;
import java.util.concurrent.atomic.AtomicBoolean;
import org.junit.Test;

public class TorrentSafStorageTest {
    @Test
    public void openSizeSeparatesDeclaredLengthFromObservedProviderSize() {
        assertTrue(TorrentSafStorageService.openSizeAllowed(false, 16384, 16384));
        assertTrue(TorrentSafStorageService.openSizeAllowed(false, 0, 0));
        assertFalse("a read open must match the declared length",
                TorrentSafStorageService.openSizeAllowed(false, 16384, 12000));
        assertFalse(TorrentSafStorageService.openSizeAllowed(false, 16384, 16385));

        assertTrue(TorrentSafStorageService.openSizeAllowed(true, 16384, 0));
        assertTrue(TorrentSafStorageService.openSizeAllowed(true, 16384, 12000));
        assertTrue(TorrentSafStorageService.openSizeAllowed(true, 16384, 16384));
        assertFalse("a write open must never accept an oversized document",
                TorrentSafStorageService.openSizeAllowed(true, 16384, 16385));
        assertFalse(TorrentSafStorageService.openSizeAllowed(true, -1, 0));
        assertFalse(TorrentSafStorageService.openSizeAllowed(false, -1, -1));
        assertFalse(TorrentSafStorageService.openSizeAllowed(
                true, TorrentSafStorageService.MAX_FILE + 1, 0));
    }

    @Test
    public void openCancellationPrecedesExtensionAndRaceNeverRollsBack() throws Exception {
        AtomicBoolean canceled = new AtomicBoolean(true);
        int[] extendsCount = {0};
        int[] measures = {0};
        assertEquals(-1,
                TorrentSafStorageService.prepareOpenLength(true, 16384, 12000, canceled::get,
                        declared -> extendsCount[0]++, () -> {
                            measures[0]++;
                            return 16384;
                        }));
        assertEquals("cancellation before mutation must not truncate", 0, extendsCount[0]);
        assertEquals(0, measures[0]);

        canceled.set(false);
        long result = TorrentSafStorageService.prepareOpenLength(true, 16384, 12000,
                canceled::get,
                declared -> {
                    extendsCount[0]++;
                    canceled.set(true);
                },
                () -> {
                    measures[0]++;
                    return 16384;
                });
        assertEquals("cancellation racing ftruncate suppresses publication", -1, result);
        assertEquals("the irreversible extension is not replayed or rolled back", 1,
                extendsCount[0]);
        assertEquals(0, measures[0]);

        canceled.set(false);
        long[] mutated = {0};
        long accepted = TorrentSafStorageService.prepareOpenLength(true, 16384, 12000,
                canceled::get, declared -> mutated[0] = declared, () -> 16384);
        assertEquals(16384, accepted);
        assertEquals(16384, mutated[0]);

        canceled.set(false);
        long readOnly = TorrentSafStorageService.prepareOpenLength(false, 16384, 16384,
                canceled::get, declared -> fail("read open must not extend"), () -> {
                    fail("read open must not measure");
                    return -1;
                });
        assertEquals(16384, readOnly);
        assertEquals(-1,
                TorrentSafStorageService.prepareOpenLength(false, 16384, 12000, canceled::get,
                        declared -> fail("short read must fail before mutation"), () -> {
                            fail("short read must not measure");
                            return -1;
                        }));
    }

    @Test
    public void extensionAcceptsBoundedPartialResultsAndRejectsUnexpectedSizes() throws Exception {
        AtomicBoolean canceled = new AtomicBoolean(false);
        // A provider may report a shorter or rounded existing document;
        // the declared bound still caps the handle.
        assertEquals(12288,
                TorrentSafStorageService.prepareOpenLength(true, 16384, 12000, canceled::get,
                        declared -> {}, () -> 12288));
        assertEquals(-1,
                TorrentSafStorageService.prepareOpenLength(true, 16384, 12000, canceled::get,
                        declared -> {}, () -> 16385));
        assertEquals(-1,
                TorrentSafStorageService.prepareOpenLength(true, 16384, 12000, canceled::get,
                        declared -> {}, () -> 8192));
        canceled.set(false);
        long afterMeasureCancel = TorrentSafStorageService.prepareOpenLength(true, 16384, 12000,
                canceled::get, declared -> {}, () -> {
                    canceled.set(true);
                    return 16384;
                });
        assertEquals(-1, afterMeasureCancel);
    }

    @Test
    public void authorizedSizeUsesVerifiedExtentWithinDeclaredBound() {
        assertTrue(TorrentSafStorageService.treeSizeAuthorized(16384, 16384, 16384));
        assertTrue(TorrentSafStorageService.treeSizeAuthorized(16384, 12000, 12000));
        assertTrue(TorrentSafStorageService.treeSizeAuthorized(0, 0, 0));
        assertFalse(TorrentSafStorageService.treeSizeAuthorized(16384, 12000, 16384));
        assertFalse(TorrentSafStorageService.treeSizeAuthorized(16384, 12000, 8192));
        assertFalse(TorrentSafStorageService.treeSizeAuthorized(16384, 16384, 16385));
        assertFalse(TorrentSafStorageService.treeSizeAuthorized(16384, 16385, 16385));
    }

    @Test
    public void writeVerificationTracksGrowthAndRejectsShrinkOrOversize() {
        assertEquals(16384, TorrentSafStorageService.verifiedWriteSize(
                16384, 12000, 16384 - 1000, 1000, 16384));
        assertEquals(12288, TorrentSafStorageService.verifiedWriteSize(
                16384, 12000, 0, 4096, 12288));
        assertEquals(12000,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 100, 0, 12000));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 100, 0, 12001));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 100, 100, 16385));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 100, 100, 11000));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 500, 100, 550));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 16384, 1, 16385));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, -1, 1, 12000));
        assertEquals(-1,
                TorrentSafStorageService.verifiedWriteSize(16384, 12000, 0, 16385, 16385));
    }

    @Test
    public void providerMutationFailureIsPropagatedWithoutPublication() throws Exception {
        AtomicBoolean canceled = new AtomicBoolean(false);
        try {
            TorrentSafStorageService.prepareOpenLength(true, 16384, 12000, canceled::get,
                    declared -> {
                        throw new IOException("provider truncate failed");
                    }, () -> {
                        fail("failed extension must not be measured");
                        return -1;
                    });
            fail("provider mutation failure must propagate");
        } catch (IOException expected) {
            assertEquals("provider truncate failed", expected.getMessage());
        }
    }
}
