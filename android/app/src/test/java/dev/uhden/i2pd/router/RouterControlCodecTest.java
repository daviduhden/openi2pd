/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlCodecTest.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;

import org.junit.Test;

/** JVM fixtures for the closed AIDL grammar and versioned copies. */
public final class RouterControlCodecTest {
    @Test
    public void fullSnapshotRequiresEveryFieldAndNoTrailer() throws Exception {
        var value = new RouterSnapshot(DaemonWrapper.State.uninitialized, true, false, "status", 3,
                "error", 44, 5, 6, 7, 8, 9, true, false, true, 10, 11, 12, 13, 14, 15, 16,
                List.of(new AddressInfo("NTCP2", "host", 9, true)),
                new ServiceStates(true, false, true, true, false), 17, "text", "result",
                List.of("one", "two", "three"),
                List.of("1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14",
                        "15", "16", "17", "18", "6/7", "1/2/3/4/5/6/7/8", "2/3/4/5/6/7/8/9",
                        "3/4/5/6/7/8/9/0", "1/1/2/6/1/2"),
                8, "CPDAM+CPDAM+", 9, 2, true, "event", "42/7");
        assertEquals(RouterSnapshot.METRIC_ROWS, value.metrics().size());
        assertEquals("6/7", value.metrics().get(18));
        assertEquals("3/4/5/6/7/8/9/0", value.metrics().get(21));
        assertEquals("1/1/2/6/1/2", value.diversityTrend());
        byte[] bytes = RouterControlCodec.snapshot(value);
        assertEquals(value, RouterControlCodec.snapshot(bytes));
        assertThrows(IOException.class,
                () -> RouterControlCodec.snapshot(Arrays.copyOf(bytes, bytes.length - 1)));
        assertThrows(IOException.class,
                () -> RouterControlCodec.snapshot(Arrays.copyOf(bytes, bytes.length + 1)));
    }

    @Test
    public void newestWholeLogsSurviveThePageLimit() throws Exception {
        var rows = new java.util.ArrayList<LogEntry>();
        String line = "x".repeat(16_384);
        for (int i = 1; i <= 100; ++i)
            rows.add(new LogEntry(i, i, "info", line));
        byte[] bytes = RouterControlCodec.logs(rows);
        assertTrue(
                bytes.length > RouterControlOp.PAGE && bytes.length <= RouterControlOp.MAX_BYTES);
        var decoded = RouterControlCodec.logs(bytes);
        assertTrue(decoded.size() > 0 && decoded.size() < rows.size());
        assertEquals(rows.subList(rows.size() - decoded.size(), rows.size()), decoded);
        assertArrayEquals(bytes, RouterControlCodec.logs(decoded));
    }

    @Test
    public void netDbSummaryCannotRequestDetailsOrLeakExtraFields() {
        int op = RouterControlOp.REVIEW.code;
        String check = "NETDB-BAN-STATUS "
                + "A".repeat(43) + "=";
        assertEquals(
                RouterControlOp.REVIEW, RouterControlOp.decode(op, 0, 0, new String[] {check}));
        for (String invalid :
                List.of(check + " 1", check + "\n", "NETDB-BAN-STATUS *", "NETDB-BAN-STATUS AAAA"))
            assertNull(RouterControlOp.decode(op, 0, 0, new String[] {invalid}));
        assertEquals(RouterControlOp.REVIEW,
                RouterControlOp.decode(op, 0, 0, new String[] {"NETDB-COUNTS"}));
        for (String request : List.of("NETDB-COUNTS 1", "NETDB-COUNTS\n", "NETDB-LEASESETS",
                     "NETDB-ROUTERS", "NETDB-COUNTS *"))
            assertNull(RouterControlOp.decode(op, 0, 0, new String[] {request}));

        String valid = "v1/1/0/4095/0/0/0/0/0/1/0/0/0/0/0/0/0/3/1/2/3/4/0"
                + "/0".repeat(15);
        var counts = NetDbCounts.parse(valid);
        assertTrue(counts.routersPartial());
        assertTrue(!counts.leasesPartial());
        assertEquals(4095, counts.rows().get(0).recent());
        assertEquals(1, counts.rows().get(1).withinHour());
        assertEquals(3, counts.rows().get(2).unknown());
        assertEquals(10, counts.rows().get(3).total());
        assertEquals(4, counts.rows().get(3).future());
        assertEquals(7, counts.rows().size());
        String full = "v1/0/1"
                + "/0".repeat(34) + "/4096";
        assertTrue(NetDbCounts.parse(full).leasesPartial());
        for (String invalid : List.of(valid + "/destination", valid.replace("v1", "v2"),
                     valid.replace("4095", "4094"), valid.replace("4095", "4096"),
                     valid.replace("4095", "-1"), valid.replace("4095", "00"),
                     "v1/0/0"
                             + "/0".repeat(10) + "/1"
                             + "/0".repeat(24),
                     full.replace("4096", "4097"), full.substring(0, full.length() - 5)))
            assertNull(NetDbCounts.parse(invalid));
    }

    @Test
    public void trustSummaryCannotRequestOrRenderCertificateDetails() {
        int op = RouterControlOp.REVIEW.code;
        assertEquals(
                RouterControlOp.REVIEW, RouterControlOp.decode(op, 0, 0, new String[] {"TRUST"}));
        assertNull(RouterControlOp.decode(op, 0, 0, new String[] {"TRUST 0"}));
        String rows = "family.attempted=1\nfamily.complete=1\nfamily.loaded=3\n"
                + "family.rejected=2\nfamily.revoked=1\nfamily.warnings=0\n";
        assertEquals(new TrustSummary(true, true, 3, 2, 1, 0), TrustSummary.parse(rows, "family"));
        assertNull(TrustSummary.parse(rows, "reseed"));
        assertEquals("team", TrustSummary.membership(rows + "membership=team\n"));
        assertEquals("-", TrustSummary.membership("membership=-"));
        assertNull(TrustSummary.membership("membership=../key"));
        assertNull(TrustSummary.membership("membership=a\nmembership=b"));
        assertNull(RouterControlOp.decode(op, 0, 0, new String[] {"ADMIN FAMILY-SET - team"}));
        assertEquals("-", TrustSummary.savedMembership("membership=team\nsavedMembership=-"));
        assertNull(TrustSummary.savedMembership("savedMembership=con.txt"));
        assertNull(TrustSummary.savedMembership("savedMembership=a\nsavedMembership=b"));
        assertEquals(RouterControlOp.REVIEW,
                RouterControlOp.decode(op, 0, 0, new String[] {"ADMIN FAMILY-SAVE - team"}));
        assertEquals(RouterControlOp.REVIEW,
                RouterControlOp.decode(op, 0, 0, new String[] {"ADMIN FAMILY-SAVE team -"}));
        for (String invalid : List.of("- -", "team team", "team ../key", "- team other",
                     "- example..test", "- com1.name", "- TEAM",
                     "- "
                             + "x".repeat(33))) {
            assertNull(RouterControlOp.decode(
                    op, 0, 0, new String[] {"ADMIN FAMILY-SAVE " + invalid}));
        }
        assertNull(TrustSummary.parse(rows + "family.loaded=bad", "family"));
    }

    @Test
    public void networkReviewIsClosedAndVersioned() {
        int review = RouterControlOp.REVIEW.code;
        String binding = "site.i2p "
                + "a".repeat(52);
        for (String line : List.of("NETWORK-POLICY", "ADMIN PEERTEST 4", "ADMIN PEERTEST 6",
                     "ADDRESS-ALIASES a "
                             + "a".repeat(52) + " 0 *",
                     "ADDRESS-NOTE " + binding, "ADMIN ADDRESS-NOTE 1 " + binding + " *",
                     "ADMIN ADDRESS-NOTE 2 " + binding + " "
                             + "20".repeat(255),
                     "LOG-WINDOWS", "ADMIN LOG-WINDOW 4 5 300", "ADMIN LOG-WINDOW 7 4 300",
                     "ADDRESS-FIND f * 0 *", "ADDRESS-FIND p * 0 *",
                     "ADMIN PRIVATE-REMOVE 1 strict site.i2p",
                     "ADMIN PRIVATE-BIND 1 shadow site.i2p "
                             + "A".repeat(516),
                     "ADMIN ADDRESS-CAS 1 site.i2p "
                             + "A".repeat(516),
                     "ADMIN NETWORK-POLICY 1/100/100/200/3/3/2/2", "ADDRESS-PENDING",
                     "ADDRESS-CONFLICTS", "ADDRESS-CONFLICTS 200",
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 site.i2p "
                             + "a".repeat(52),
                     "ADMIN ADDRESS-CONFLICT-KEEP 1 site.i2p "
                             + "a".repeat(52),
                     "ADMIN ADDRESS-APPROVE "
                             + "f".repeat(32),
                     "IDENTITY-ART router", "IDENTITY-ICON router",
                     "IDENTITY-ART service "
                             + "a".repeat(32),
                     "IDENTITY-ICON service "
                             + "0123456789abcdef".repeat(2))) {
            assertEquals(RouterControlOp.REVIEW,
                    RouterControlOp.decode(review, 0, 0, new String[] {line}));
        }
        for (String line : List.of("ADMIN PEERTEST 5", "NETWORK-POLICY\n", "ADMIN STOP",
                     "ADDRESS-ALIASES a * 0 *",
                     "ADDRESS-NOTE site.i2p "
                             + "b".repeat(52),
                     "ADMIN PRIVATE-REMOVE 0 strict site.i2p",
                     "ADMIN PRIVATE-BIND 1 shadow site.i2p",
                     "ADMIN ADDRESS-NOTE 0 " + binding + " *",
                     "ADMIN ADDRESS-NOTE 1 " + binding + " f",
                     "ADMIN ADDRESS-NOTE 1 " + binding + " "
                             + "20".repeat(256),
                     "ADMIN ADDRESS-CAS 0 site.i2p "
                             + "A".repeat(516),
                     "ADMIN LOG-WINDOW 4 5 901", "ADMIN LOG-WINDOW 8 5 300",
                     "ADMIN NETWORK-POLICY 1/100/100/200/3/3/2",
                     "ADMIN NETWORK-POLICY 1/100/100/200/3/3/2/2/2",
                     "ADMIN NETWORK-POLICY 1/100/100/200/-3/3/2/2", "ADDRESS-CONFLICTS 0",
                     "ADDRESS-CONFLICTS 201",
                     "ADMIN ADDRESS-CONFLICT-ADOPT 0 site.i2p "
                             + "a".repeat(52),
                     "ADMIN ADDRESS-CONFLICT-KEEP 18446744073709551616 site.i2p "
                             + "a".repeat(52),
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 site.i2p "
                             + "A".repeat(52),
                     "IDENTITY-ART service "
                             + "A".repeat(32),
                     "IDENTITY-ICON service "
                             + "a".repeat(31),
                     "IDENTITY-ICON service "
                             + "a".repeat(32) + " extra",
                     "IDENTITY-ICON service "
                             + "a".repeat(52),
                     "IDENTITY-ART "
                             + "a".repeat(52))) {
            assertNull(RouterControlOp.decode(review, 0, 0, new String[] {line}));
        }
    }

    @Test
    public void opcodesAndOperandShapesAreClosed() {
        var visited = new java.util.HashSet<Integer>();
        for (RouterControlOp op : RouterControlOp.values())
            assertTrue(visited.add(op.code));
        int code = RouterControlOp.CREATE.code;
        assertNull(RouterControlOp.decode(-1, 0, 0, new String[0]));
        assertNull(RouterControlOp.decode(code, 1, 4, new String[] {"content://x"}));
        assertNull(RouterControlOp.decode(code, 1, 3, new String[34]));
        assertNull(RouterControlOp.decode(code, 1, 3, new String[] {"a\0b"}));
        assertNull(RouterControlOp.decode(code, 1, 3, new String[] {"x".repeat(8193)}));
        assertEquals(RouterControlOp.CREATE,
                RouterControlOp.decode(code, 1, 3, new String[] {"content://x"}));
    }

    @Test
    public void codecRejectsMissingAndMalformedFramesWithIoFailure() {
        assertThrows(IOException.class, () -> RouterControlCodec.snapshot((RouterSnapshot) null));
        assertThrows(IOException.class, () -> RouterControlCodec.snapshot((byte[]) null));
        assertThrows(IOException.class, () -> RouterControlCodec.logs((List<LogEntry>) null));
        assertThrows(IOException.class, () -> RouterControlCodec.logs((byte[]) null));
        byte[] badState = {0, 4, 98, 97, 100, 120};
        assertThrows(IOException.class, () -> RouterControlCodec.snapshot(badState));
        assertThrows(IOException.class, () -> RouterControlCodec.logs(new byte[] {0, 0, 0, 1}));
    }
}
