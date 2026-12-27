/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HostsTransferTest.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.*;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import org.junit.Test;

/** Binder cannot inject the worker's transfer authority. */
public final class HostsTransferTest {
    private static final String ID = "f".repeat(32);

    private static RouterControlOp decode(String line) {
        return RouterControlOp.decode(21, 0, 0, new String[] {line});
    }

    private static String preview(String ticket, int size) {
        return "ticket=" + ticket + "\nbytes=" + size
                + "\nrecords=1\nduplicates=0\nconflicts=0\nblocked=0\nmissing=0\n";
    }

    @Test
    public void onlyReviewedOperationsAndTemporaryUris() {
        assertEquals(RouterControlOp.REVIEW, decode("HOSTS-IMPORT content://provider/document/1"));
        assertEquals(
                RouterControlOp.REVIEW, decode("HOSTS-SAVE " + ID + " 42 content://provider/2"));
        assertEquals(RouterControlOp.REVIEW, decode("ADMIN HOSTS-APPLY " + ID));
        assertEquals(RouterControlOp.REVIEW, decode("HOSTS-EXPORT f all *"));
        assertNull(decode("HOSTS-EXPORT p all *"));
        assertNull(decode("HOSTS-IMPORT file:///hosts.txt"));
        assertNull(decode("HOSTS-IMPORT content://provider/1\n"));
        assertNull(decode("@1 HOSTS-CANCEL " + ID));
        assertNull(decode("HOSTS-READ " + ID + " 0"));
        assertNull(decode("HOSTS-BEGIN 100"));
        assertNull(decode("HOSTS-PART " + ID + " 0 41"));
        assertNull(HostsTransfer.parse(preview(ID, 1) + "trailer"));
    }

    @Test
    public void orderedPartsAndFreshReview() throws IOException {
        byte[] bytes = new byte[449];
        java.util.Arrays.fill(bytes, (byte) 'a');
        bytes[448] = '\n';
        String next = "c".repeat(32);
        var result = HostsTransfer.upload(new ByteArrayInputStream(bytes), bytes.length, line -> {
            if (line.equals("HOSTS-BEGIN 449"))
                return preview(ID, 0);
            if (line.equals("HOSTS-PART " + ID + " 0 "
                        + "61".repeat(448)))
                return preview(ID, 448);
            if (line.equals("HOSTS-PART " + ID + " 448 0a"))
                return preview(next, 449);
            return "";
        });
        assertEquals(next, HostsTransfer.parse(result).ticket());
        for (int length : new int[] {448, 449, 450})
            assertThrows(IOException.class,
                    ()
                            -> HostsTransfer.upload(new ByteArrayInputStream(bytes), length,
                                    line
                                    -> preview(ID,
                                            line.startsWith("HOSTS-BEGIN") ? 0
                                                    : line.endsWith("0a")  ? 449
                                                                           : 448)));
    }

    @Test
    public void shortOrCorruptExportNeverReachesOutput() throws IOException {
        var data = HostsTransfer.download(
                ID, 4097, line -> line.endsWith(" 0") ? "a".repeat(4096) : "\n");
        assertEquals(4097, data.length);
        assertThrows(IOException.class, () -> HostsTransfer.download(ID, 4097, line -> "\n"));
        assertThrows(IOException.class, () -> HostsTransfer.download(ID, 1, line -> "x"));
        assertThrows(IOException.class, () -> HostsTransfer.download(ID, 1048577, line -> ""));
    }

    @Test
    public void uploadRejectsOverreadAndCancelsTheTicket() {
        var canceled = new String[] {null};
        var overread = new ByteArrayInputStream(new byte[64]) {
            @Override
            public synchronized int read(byte[] bytes, int offset, int length) {
                return length + 1;
            }
        };
        assertThrows(IOException.class, () -> HostsTransfer.upload(overread, 64, line -> {
            if (line.startsWith("HOSTS-BEGIN "))
                return preview(ID, 0);
            if (line.startsWith("HOSTS-CANCEL ")) {
                canceled[0] = line;
                return "";
            }
            return "";
        }));
        assertEquals("HOSTS-CANCEL " + ID, canceled[0]);
    }
}
