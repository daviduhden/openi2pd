/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentDocumentReaderTest.
 *
 * Pure-JVM tests for the SAF metadata reader: acceptance at the exact
 * limit and rejection of empty, oversized and non-progressing streams.
 * Plain {@code ByteArrayInputStream} and {@code InputStream} stand-ins
 * replace a real content provider.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.assertThrows;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.concurrent.atomic.AtomicBoolean;
import org.junit.Test;

public class TorrentDocumentReaderTest {
    @Test
    public void inboxNeverImportsAChangedDocumentAndChargesDuplicates() throws Exception {
        var budget = new TorrentDocumentReader.ScanBudget();
        byte[] data = {7, 8, 9};
        var digest = budget.charge(data);
        assertTrue(TorrentDocumentReader.ScanBudget.same(digest, data));
        assertTrue(budget.charge(data) == null);
        assertEquals(TorrentControl.MAX_IMPORT_BYTES - 6, budget.remaining());
        data[1] = 9;
        assertFalse(TorrentDocumentReader.ScanBudget.same(digest, data));
        budget.charge(new byte[budget.remaining()]);
        assertEquals(0, budget.remaining());
        assertThrows(IllegalArgumentException.class, () -> budget.charge(data));
    }

    @Test
    public void inboxPreviewRefusesProviderPathsAndControlCharacters() {
        var row = TorrentDocumentReader.preview("128 -4096 example name.torrent");
        assertEquals(-4096L, row.payload());
        assertEquals("example name.torrent", row.label());
        for (String invalid : new String[] {"1 2 ../file.torrent", "1 2 \u202eabc.torrent",
                     "4 0 test.torrent", "8388609 9 test.torrent", "1 2 name?key=abc.torrent",
                     "1 2 content://p.torrent", "1 2 name.torrent\n", "1 2 .torrent"})
            assertThrows(
                    IllegalArgumentException.class, () -> TorrentDocumentReader.preview(invalid));
    }

    @Test
    public void inboxControlRejectsStaleShapes() {
        int code = RouterControlOp.INBOX.code;
        String ticket = "a".repeat(32);
        for (String action : new String[] {"0", "7", "close", "content://provider/tree/test"})
            assertEquals(RouterControlOp.INBOX,
                    RouterControlOp.decode(code, 1, 0, new String[] {ticket, action}));
        for (String action :
                new String[] {"8", "00", "-1", "file:///test", "content://bad\nrequest"})
            assertTrue(RouterControlOp.decode(code, 1, 0, new String[] {ticket, action}) == null);
        assertTrue(RouterControlOp.decode(code, 1, 0, new String[] {"", "0"}) == null);
    }
    @Test
    public void acceptsBinaryMetadataAtTheExactLimit() throws Exception {
        byte[] content = {0, -1, 'd', 'e'};
        assertArrayEquals(content,
                TorrentDocumentReader.read(new ByteArrayInputStream(content), content.length));
    }

    @Test
    public void rejectsEmptyOversizedAndUnresponsiveStreams() {
        assertThrows(IOException.class,
                () -> TorrentDocumentReader.read(new ByteArrayInputStream(new byte[0]), 4));
        assertThrows(IOException.class,
                () -> TorrentDocumentReader.read(new ByteArrayInputStream(new byte[5]), 4));
        assertThrows(IOException.class, () -> TorrentDocumentReader.read(new InputStream() {
            @Override
            public int read() {
                return 0;
            }
            @Override
            public int read(byte[] bytes, int offset, int length) {
                return 0;
            }
        }, 4));
    }

    @Test
    public void rejectsImpossibleProviderCountsBeforeCopying() {
        for (boolean overread : new boolean[] {false, true}) {
            var input = new ByteArrayInputStream(new byte[0]) {
                @Override
                public synchronized int read(byte[] bytes, int offset, int length) {
                    return overread ? length + 1 : -2;
                }
            };
            // An overreported chunk can still fit the total document budget.
            assertThrows(IOException.class, () -> TorrentDocumentReader.read(input, 16384));
        }
    }

    @Test
    public void propagatesProviderReadFailures() {
        assertThrows(IOException.class, () -> TorrentDocumentReader.read(new InputStream() {
            @Override
            public int read() throws IOException {
                throw new IOException("Provider unavailable");
            }
        }, 4));
    }

    @Test
    public void preexistingInterruptPreventsProviderReadAndPreservesFlag() {
        int[] reads = {0};
        InputStream input = new InputStream() {
            @Override
            public int read() {
                reads[0]++;
                return 'd';
            }
        };
        try {
            Thread.currentThread().interrupt();
            assertThrows(IOException.class, () -> TorrentDocumentReader.read(input, 4));
            assertEquals(0, reads[0]);
            assertTrue(Thread.currentThread().isInterrupted());
        } finally {
            Thread.interrupted();
        }
    }

    @Test
    public void interruptAtEofCannotPublishCompletedMetadata() {
        InputStream input = new ByteArrayInputStream(new byte[] {'d', 'e'}) {
            @Override
            public synchronized int read(byte[] bytes, int offset, int length) {
                int count = super.read(bytes, offset, length);
                if (count == -1)
                    Thread.currentThread().interrupt();
                return count;
            }
        };
        try {
            assertThrows(IOException.class, () -> TorrentDocumentReader.read(input, 4));
            assertTrue(Thread.currentThread().isInterrupted());
        } finally {
            Thread.interrupted();
        }
    }

    @Test
    public void callerCancellationAfterReadRejectsBytesWithoutClosingStream() {
        AtomicBoolean canceled = new AtomicBoolean();
        AtomicBoolean closed = new AtomicBoolean();
        int[] reads = {0};
        InputStream input = new InputStream() {
            @Override
            public int read() {
                throw new AssertionError("bulk read expected");
            }
            @Override
            public int read(byte[] bytes, int offset, int length) {
                reads[0]++;
                bytes[offset] = 'd';
                canceled.set(true);
                return 1;
            }
            @Override
            public void close() {
                closed.set(true);
            }
        };
        assertThrows(IOException.class, () -> TorrentDocumentReader.read(input, 4, canceled::get));
        assertEquals(1, reads[0]);
        assertFalse(closed.get());
    }

    @Test
    public void alreadyCanceledSignalPreventsFirstRead() {
        InputStream input = new InputStream() {
            @Override
            public int read() {
                throw new AssertionError("a canceled import must not read");
            }
        };
        assertThrows(IOException.class, () -> TorrentDocumentReader.read(input, 4, () -> true));
    }
}
