/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RuntimeAdminPolicyTest.
 *
 * Pure-JVM tests for the runtime-administration argument bounds, the
 * bounded tunnel/reseed/subscription decoders and the closed typed
 * outcome sets. No Android API, emulator or native library is involved.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.List;

/**
 * Pins the Java side of the runtime-administration JNI contract.
 *
 * <p>Every bound here is applied twice: Java rejects an oversized value
 * before it becomes a UTF-8 string and native code re-checks it. The
 * outcome tokens are protocol vocabulary and must match the daemon's
 * {@code AdminOutcome}/{@code AdminResultCode} spellings exactly.</p>
 */
public class RuntimeAdminPolicyTest {
    @Test
    public void idleProfilesAreOrderedAndScopedToClients() {
        String base = "v4|new|0|app|client|12000|80|example.i2p|0|1|64|3|3|5|5|0|off|";
        for (String valid : new String[] {"0|0", "30|0", "0|86400", "30|31", "86399|86400"})
            assertEquals(base + valid, RuntimeAdminPolicy.managed(base + valid, true).encode());
        for (String bad :
                new String[] {"0", "29|60", "60|60", "61|60", "30|86401", "030|60", "30|60|"})
            assertNull(RuntimeAdminPolicy.managed(base + bad, true));
        String proxy = "v4|new|0|proxy|socks|12000|0|-|1|0|64|3|3|5|5|0|off|30|60";
        assertEquals(proxy, RuntimeAdminPolicy.managed(proxy, true).encode());
        assertNull(
                RuntimeAdminPolicy.managed(proxy.replace("socks|12000|0", "http|12000|80"), true));
    }

    @Test
    public void publishedProfileBindsServiceRecordsAndPostLimits() {
        String record =
                "v3|new|0|web|http|8080|80|-|1|0|64|3|3|5|5|0|off|6|1|60|1200|0|port=80,tls=off";
        assertEquals(record, RuntimeAdminPolicy.managed(record, true).encode());
        for (String bad : new String[] {"token=a", "a=1,a=2", "i2cp.a=1", "a=x|0", "a=x,"})
            assertNull(RuntimeAdminPolicy.managed(record.replace("port=80,tls=off", bad), true));
        assertNull(RuntimeAdminPolicy.managed(record.replace("|60|", "|0|"), true));
        assertNull(RuntimeAdminPolicy.managed(record.replace("|http|", "|irc|"), true));
    }

    @Test
    public void confirmedPagesPreserveResultsAndFenceUncertainDelivery() {
        var entries = new java.util.ArrayList<RuntimeAdminPolicy.Entry>();
        for (int i = 0; i < 33; ++i) {
            entries.add(new RuntimeAdminPolicy.Entry(
                    "item" + i, "client", true, "", "", Integer.toString(i), true));
        }
        var review = new RuntimeAdminPolicy.ServiceReview(entries.subList(0, 17));
        assertEquals(16, review.page().size());
        assertTrue(review.record(0, "asfasfasfasfasfa"));
        assertFalse(review.record(0, "f"));
        assertEquals(1, review.page().size());
        assertTrue(review.record(16, "f"));
        assertEquals("asfasfasfasfasfaf", review.results());

        var partial = new RuntimeAdminPolicy.ServiceReview(entries);
        assertTrue(partial.record(0, "asfasfasfasfasfa"));
        assertFalse(partial.record(16, "a"));
        assertEquals("asfasfasfasfasfa"
                        + "u".repeat(16) + "n",
                partial.results());
        assertTrue(partial.page().isEmpty());
        assertFalse(partial.record(32, "a"));

        entries.set(
                0, new RuntimeAdminPolicy.Entry("udp1", "udpserver", true, "", "group", "a", true));
        entries.set(16,
                new RuntimeAdminPolicy.Entry("udp2", "udpserver", true, "", "group", "b", true));
        var grouped = new RuntimeAdminPolicy.ServiceReview(entries.subList(0, 17));
        assertEquals(15, grouped.page().size());
        assertFalse(grouped.record(0, "accepted"));
        assertEquals("p".repeat(15) + "nn", grouped.results());
    }

    @Test
    public void leaseAdmissionAndListRejectExtraFields() {
        var access = RouterControlOp.LEASE_ACCESS;
        var load = RouterControlOp.LEASE_IMPORT;
        String ticket = "0123456789abcdef".repeat(2);
        assertEquals(access, RouterControlOp.decode(access.code, 0, 0, new String[] {ticket}));
        assertEquals(access, RouterControlOp.decode(access.code, 0, 0, new String[] {"list"}));
        assertEquals(load, RouterControlOp.decode(load.code, 0, 0, new String[] {"content://p/f"}));
        assertTrue(RouterControlOp.decode(load.code, 0, 0, new String[] {"file:///a"}) == null);
        assertTrue(RouterControlOp.decode(access.code, 0, 0, new String[] {"a"}) == null);
        assertTrue(RouterControlOp.decode(access.code, 0, 1, new String[] {ticket}) == null);
        String line = "team|DH|1900000000|" + ticket + "\n";
        assertEquals("team", RuntimeAdminPolicy.accessList("v1\n" + line).get(0).alias());
        assertEquals("LeaseAccess", RuntimeAdminPolicy.accessList("v1\n" + line).get(0).toString());
        assertTrue(RuntimeAdminPolicy.accessList("v1\n").isEmpty());
        for (String invalid : new String[] {line + line, line.replace("DH", "other"),
                     line.replace("team", "team|extra"), line.replace("team", "team\r"),
                     line.replace("1900000000", "18446744073709551616"), line.strip()})
            assertTrue(RuntimeAdminPolicy.accessList("v1\n" + invalid) == null);
    }

    @Test
    public void leasePermitCannotReopenOrReplay() {
        var canceled = new LeaseDocument.Permit();
        assertTrue(canceled.cancel());
        assertFalse(canceled.open());
        var interrupted = new LeaseDocument.Permit();
        assertTrue(interrupted.open());
        assertTrue(interrupted.cancel());
        assertFalse(interrupted.admit());
        var active = new LeaseDocument.Permit();
        assertFalse(active.admit());
        assertTrue(active.open());
        assertFalse(active.open());
        assertTrue(active.admit());
        assertFalse(active.admit());
        assertFalse(active.cancel());
        assertFalse(active.open());
    }

    @Test
    public void leaseDocumentScrubsOnSuccessFailureAndCancellation() throws Exception {
        byte[][] seen = new byte[1][];
        byte[] source = new byte[513];
        java.util.Arrays.fill(source, (byte) 7);
        for (int length : new int[] {0, 512, 513}) {
            seen[0] = null;
            var input = new java.io.ByteArrayInputStream(source, 0, length);
            String outcome = LeaseDocument.consume(input, () -> false, (bytes, count) -> {
                seen[0] = bytes;
                assertEquals(512, count);
                assertEquals(7, bytes[511]);
                return "ok";
            });
            assertEquals(length == 512 ? "ok" : "failed", outcome);
            if (length == 512)
                org.junit.Assert.assertArrayEquals(new byte[513], seen[0]);
            else
                assertTrue(seen[0] == null);
        }
        var input = new java.io.ByteArrayInputStream(source, 0, 32);
        assertEquals("failed",
                LeaseDocument.consume(
                        input, () -> input.available() == 0, (bytes, count) -> "unexpected"));
        try {
            LeaseDocument.consume(new java.io.ByteArrayInputStream(source, 0, 32),
                    () -> false, (bytes, count) -> {
                        seen[0] = bytes;
                        throw new IllegalStateException();
                    });
            org.junit.Assert.fail();
        } catch (IllegalStateException expected) {
            org.junit.Assert.assertArrayEquals(new byte[513], seen[0]);
        }
    }

    @Test
    public void backendShowsOnlyTrustProfileAndClosedStatus() {
        for (String token : new String[] {"idle", "setup", "connect", "timeout", "handshake",
                     "trust", "time", "identity", "verified"}) {
            var status = RuntimeAdminPolicy.backendTLS("backend|private|" + token);
            assertEquals("private", status.source());
            assertEquals(token, status.result());
        }
        assertEquals("off", RuntimeAdminPolicy.backendTLS("backend|off|idle").source());
        assertEquals("system", RuntimeAdminPolicy.backendTLS("backend|system|trust").source());
        for (String bad : new String[] {"backend|off|verified", "backend|private|error",
                     "backend|/ca.pem|setup", "backend|system|identity|example", "backend|system|"})
            assertTrue(RuntimeAdminPolicy.backendTLS(bad) == null);
        assertTrue(RuntimeAdminPolicy.certificate("backend|system|verified") == null);
    }

    @Test
    public void certificateOnlyAdmitsPublicDigestAndValidity() {
        String digest = "0123456789abcdef".repeat(4);
        assertEquals(digest, RuntimeAdminPolicy.certificate("soon|" + digest).digest());
        assertTrue(RuntimeAdminPolicy.certificate("current|" + digest + "|private") == null);
        assertTrue(RuntimeAdminPolicy.certificate("current|../tunnel.key") == null);
        assertTrue(RuntimeAdminPolicy.certificate("invalid|short") == null);
    }

    @Test
    public void agentEditsAreRouteScopedAndCannotForwardOriginal() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String ticket = "ab".repeat(16);
        for (String edit :
                new String[] {"main", ticket, ticket + ":i2p:anonymous", ticket + ":exit:omit"}) {
            String[] args = {"http-agent", edit};
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, args));
            assertNull(RouterControlOp.decode(op.code, 0, 1, args));
        }
        for (String edit : new String[] {"main:exit:omit", ticket + ":i2p:original",
                     ticket + ":exit:default", ticket + ":proxy:browser", ticket + ":exit:omit\n"})
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"http-agent", edit}));
        assertEquals(new RuntimeAdminPolicy.AgentReport(ticket, "original", "browser"),
                RuntimeAdminPolicy.agentReport(ticket + "|original|browser"));
        assertNull(RuntimeAdminPolicy.agentReport(ticket + "|omit|browser|"));
        assertNull(RuntimeAdminPolicy.agentReport(ticket + "|custom|anonymous"));
    }

    @Test
    public void gzipEditsRequireServiceAuthorityAndBoundedCounters() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String ticket = "ab".repeat(16);
        String[] edits = {"main", ticket, "on:" + ticket, "off:" + ticket};
        for (String edit : edits) {
            String[] args = {"http-gzip", edit};
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, args));
            assertNull(RouterControlOp.decode(op.code, 0, 1, args));
        }
        for (String edit : new String[] {"on:main", "off:", ticket + " ", "toggle:" + ticket})
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"http-gzip", edit}));
        String max = "18446744073709551615";
        assertEquals(new RuntimeAdminPolicy.GzipReport(ticket, true, max, max),
                RuntimeAdminPolicy.gzipReport(ticket + "|1|" + max + "|" + max));
        for (String suffix :
                new String[] {"|0|0|18446744073709551616", "|0|01|0", "|2|0|0", "|1|1|2|"})
            assertNull(RuntimeAdminPolicy.gzipReport(ticket + suffix));
    }

    @Test
    public void listenerReviewBindsOnlyTheTicketToTheApplyRequest() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String ticket = "ab".repeat(16);
        String digest = "cd".repeat(32);
        var review = RuntimeAdminPolicy.listenerReview(ticket + digest);
        assertEquals(ticket, review.ticket());
        assertEquals(digest, review.digest());
        assertNull(RuntimeAdminPolicy.listenerReview("accepted"));
        assertNull(RuntimeAdminPolicy.listenerReview(ticket + digest + "a"));
        assertNull(RuntimeAdminPolicy.listenerReview(ticket + digest.substring(1) + "G"));
        for (String action : new String[] {"tls-preview", "tls-apply"}) {
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {action, ticket}));
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {action, digest}));
            assertNull(RouterControlOp.decode(op.code, 0, 1, new String[] {action, ticket}));
            assertNull(RouterControlOp.decode(op.code, 1, 0, new String[] {action, ticket}));
        }
    }

    @Test
    public void serviceBatchRejectsDuplicatesAndUnknownActions() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String id = "0123456789abcdef0123456789abcdef";
        assertEquals(
                op, RouterControlOp.decode(op.code, 0, 0, new String[] {"batch", "restart:" + id}));
        for (String invalid : new String[] {"start:", "stop:" + id + ",", "delete:" + id,
                     "start:" + id + "," + id, "restart:web", "stop:" + id + " "})
            assertTrue(
                    RouterControlOp.decode(op.code, 0, 0, new String[] {"batch", invalid}) == null);
    }

    @Test
    public void reseedExportRequiresAnAcknowledgedDocument() {
        var op = RouterControlOp.RESEED_EXPORT;
        String target = "content://test/export";
        String ack = "ACK-CACHE-DISCLOSURE";
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {target, ack}));
        for (String[] bad : new String[][] {{target}, {target, "yes"}, {"file:///test", ack},
                     {target + "\n", ack}, {null, ack}, {"content://", ack}}) {
            assertTrue(RouterControlOp.decode(op.code, 0, 0, bad) == null);
        }
    }

    @Test
    public void reseedCancellationCannotCrossTheDocumentHandoff() {
        int[] stops = {0};
        var read = new RuntimeAdminPolicy.ReseedRead(() -> stops[0]++);
        String old = read.pending();
        var op = RouterControlOp.TUNNEL_ADMIN;
        assertEquals(
                op, RouterControlOp.decode(op.code, 0, 0, new String[] {"reseed-cancel", old}));
        assertTrue(
                RouterControlOp.decode(op.code, 0, 0, new String[] {"reseed-cancel", "0"}) == null);
        assertTrue(read.cancel(old));
        assertTrue(!read.handoff() && !read.cancel(old));
        var next = new RuntimeAdminPolicy.ReseedRead(() -> stops[0]++);
        String current = next.pending();
        assertTrue(!next.cancel(old) && next.handoff());
        assertTrue(!next.cancel(current) && next.pending().isEmpty());
        assertEquals(1, stops[0]);
    }

    @Test
    public void routerQueriesRejectChangedRevisionsAndUnexpectedIdentities() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String cursor = "18446744073709551615";
        assertEquals(op,
                RouterControlOp.decode(
                        op.code, 0, 0, new String[] {"router-types", "ff:7:4 200 " + cursor}));
        for (String bad : new String[] {
                     "all:*:* 1 4", "v4:7:4 200 0", "v4:07:4 0 0", "ff:7:4 200 " + cursor + "0"})
            assertTrue(RouterControlOp.decode(op.code, 0, 0, new String[] {"router-types", bad})
                    == null);
        String raw = "page.revision=" + cursor + "\npage.partial=1\npage.stale=0\npage.total=201\n"
                + "netdb.routers.listed=1\ntypes=7/4/255\n";
        var page = RuntimeAdminPolicy.routerTypes(raw, 200, cursor);
        assertTrue(page.partial());
        assertEquals("7/4/255", page.rows().get(0));
        assertTrue(RuntimeAdminPolicy.routerTypes(raw, 200, "1") == null);
        assertTrue(RuntimeAdminPolicy.routerTypes(raw, 0, "0") == null);
        assertTrue(RuntimeAdminPolicy.routerTypes(raw.replace("stale=0", "stale=1"), 200, cursor)
                == null);
        assertTrue(
                RuntimeAdminPolicy.routerTypes(raw.replace("7/4/255", "hash|7/4/255"), 200, cursor)
                == null);
    }

    @Test
    public void poolEditsRequireCompleteRowsAndBoundedLengths() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String id = "0123456789abcdef0123456789abcdef";
        String shape = "7,8,-6,-7,16,16";
        String page = "offset=0\ncount=1\nmore=0\npool=" + id + "|1|1|" + shape + "\n";
        assertEquals(shape, RuntimeAdminPolicy.pools(page, 0).rows().get(0).shape());
        assertTrue(RuntimeAdminPolicy.pools(page, 16) == null);
        assertTrue(RuntimeAdminPolicy.pools(page.replace("count=1", "count=2"), 0) == null);
        assertTrue(RuntimeAdminPolicy.pools(page.replace("|1|1|", "|0|1|"), 0) == null);
        assertEquals(op,
                RouterControlOp.decode(
                        op.code, 0, 0, new String[] {"pool-preview", id + ":" + shape}));
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"pool-apply", id}));
        for (String invalid :
                new String[] {"7,8,1,0,1,1", "1,8,0,1,1,1", "1,1,0,-1,1,1", "3,3,0,0,2,17"})
            assertTrue(RouterControlOp.decode(
                               op.code, 0, 0, new String[] {"pool-preview", id + ":" + invalid})
                    == null);
    }

    @Test
    public void pagedTicketsRejectPartialOrTransferAuthority() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String ticket = "0123456789abcdef0123456789abcdef";
        String row = "tunnel.service=app|udpclient|1|127.0.0.1:8080||" + ticket + "|1\n";
        String raw = "offset=16\ntotal=17\n" + row;
        assertTrue(RuntimeAdminPolicy.inventory(raw, 16).services().get(0).controllable());
        String urgent = raw.replace("|1\n", "|1|urgent\n");
        assertEquals(
                "urgent", RuntimeAdminPolicy.inventory(urgent, 16).services().get(0).offline());
        assertEquals(-1L, RuntimeAdminPolicy.inventory(raw, 16).services().get(0).postDenied());
        for (String demand : new String[] {"active", "reduced", "suspended"}) {
            String client = urgent.replace("udpclient", "tlsircclient")
                                    .replace("urgent", "urgent|" + demand);
            var service = RuntimeAdminPolicy.inventory(client, 16).services().get(0);
            assertEquals(demand, service.demand());
            assertEquals(-1L, service.postDenied());
            assertEquals("urgent", service.offline());
            assertNull(RuntimeAdminPolicy.inventory(client.replace("tlsircclient", "server"), 16));
            assertNull(RuntimeAdminPolicy.inventory(client.replace(demand, "unknown"), 16));
        }
        String http = urgent.replace("udpclient", "http").replace("urgent", "urgent|4294967295");
        var entry = RuntimeAdminPolicy.inventory(http, 16).services().get(0);
        assertEquals(4294967295L, entry.postDenied());
        assertEquals("urgent", entry.offline());
        String paired = http.replace("|http|", "|httpbidirserver|")
                                .replace("urgent|4294967295", "online|0");
        assertEquals(0L, RuntimeAdminPolicy.inventory(paired, 16).services().get(0).postDenied());
        for (String invalid : new String[] {"", "-1", "01", "4294967296", "0|2"})
            assertTrue(
                    RuntimeAdminPolicy.inventory(http.replace("4294967295", invalid), 16) == null);
        assertTrue(RuntimeAdminPolicy.inventory(http.replace("|http|", "|server|"), 16) == null);
        assertTrue(RuntimeAdminPolicy.inventory(urgent.replace("urgent", "other"), 16) == null);
        assertTrue(RuntimeAdminPolicy.inventory(raw, 0) == null);
        assertTrue(RuntimeAdminPolicy.inventory(raw.replace("17", "18"), 16) == null);
        assertTrue(RuntimeAdminPolicy.inventory(raw.replace("udpclient", "torrents"), 16) == null);
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"start", ticket}));
        assertTrue(RouterControlOp.decode(op.code, 0, 0, new String[] {"start", "app"}) == null);
    }

    @Test
    public void profileCreationAndRetirementUseDifferentAuthority() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        String proxy = "v2|new|0|test|socks|8080|0|-|0|0|64|3|3|5|5|0|off";
        assertEquals(proxy, RuntimeAdminPolicy.managed(proxy, true).encode());
        assertNull(RuntimeAdminPolicy.managed(proxy.replace("off", "listener"), true));
        assertNull(RuntimeAdminPolicy.managed(proxy.replace("|64|", "|1025|"), true));
        assertNull(RuntimeAdminPolicy.managed(proxy.replace("|5|5|", "|0|5|"), true));
        String create = "v1|new|0|test|client|8080|80|example.i2p|0|0";
        String existing = create.replace("new|0", "0123456789abcdef0123456789abcdef|2");
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"save", create}));
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"retire", existing}));
        assertTrue(RouterControlOp.decode(op.code, 0, 0, new String[] {"retire", create}) == null);
        assertTrue(
                RouterControlOp.decode(op.code, 0, 0, new String[] {"profile", "../test"}) == null);
        assertEquals(existing, RuntimeAdminPolicy.managed(existing, false).encode());
        for (String invalid : new String[] {existing.replace("|2|", "|2147483648|"),
                     existing.replace("|2|", "|02|"), existing.replace("8080", "22"),
                     existing.replace("8080", "65536"), existing.replace("example.i2p", "../x.i2p"),
                     existing.replace("client", "server"), existing + "|"}) {
            assertTrue(RuntimeAdminPolicy.managed(invalid, true) == null);
        }
        String server = "v1|new|0|web|http|8080|80|-|1|0";
        assertTrue(RuntimeAdminPolicy.managed(server, true) != null);
        assertTrue(RuntimeAdminPolicy.managed(server.replace("|1|", "|0|"), true) == null);
    }

    @Test
    public void reloadArgumentsAreClosedAcrossBinder() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        assertEquals(op, RouterControlOp.decode(op.code, 7, 0, new String[] {"apply", "0"}));
        assertEquals(op, RouterControlOp.decode(op.code, 7, 0, new String[] {"report", "16"}));
        for (String action : new String[] {"sam-reload", "http-reload", "block-reload"}) {
            assertTrue(RouterControlOp.decode(op.code, 0, 0, new String[] {action, "0"}) == op);
            assertTrue(RouterControlOp.decode(op.code, 1, 0, new String[] {action, "0"}) == null);
            assertTrue(
                    RouterControlOp.decode(op.code, 0, 0, new String[] {action, "path"}) == null);
        }
        assertTrue(RouterControlOp.decode(op.code, 7, 0, new String[] {"preview", "0"}) == null);
        assertTrue(RouterControlOp.decode(op.code, 0, 0, new String[] {"apply", "0"}) == null);
        assertTrue(RouterControlOp.decode(op.code, 7, 0, new String[] {"report", "2049"}) == null);
        assertTrue(RouterControlOp.decode(op.code, 7, 1, new String[] {"apply", "0"}) == null);
    }

    @Test
    public void tunnelReportsRequireCompleteMatchingPages() {
        String list = "ticket=42\npreview=1\noffset=0\ntotal=1\nitem=add|first\n";
        var page = RuntimeAdminPolicy.reloadPage(list, 0, true, 0);
        assertEquals(42, page.ticket());
        assertEquals("first", page.rows().get(0).name());
        assertTrue(RuntimeAdminPolicy.reloadPage(list, 10, true, 0) == null);
        assertTrue(RuntimeAdminPolicy.reloadPage(list, 42, false, 0) == null);
        assertTrue(RuntimeAdminPolicy.reloadPage(list, 42, true, 1) == null);
        for (String invalid :
                List.of(list.replace("add", "applied"), list.replace("add", "unknown"),
                        list.replace("42", "4294967295"), list.replace("total=1", "total=2"),
                        list.replace("first", "a|b"), list.replace("first", "a\u202eb")))
            assertTrue(RuntimeAdminPolicy.reloadPage(invalid, 0, true, 0) == null);
        String result = list.replace("preview=1", "preview=0").replace("add", "recovery-failed");
        assertEquals("recovery-failed",
                RuntimeAdminPolicy.reloadPage(result, 42, false, 0).rows().get(0).token());
    }

    @Test
    public void reviewBindsPrimaryAndRejectsMalformedSelections() {
        String primary = "a".repeat(52);
        String next = "b".repeat(51) + "q";
        String rows = "choice=" + primary + "\nchoice=" + next;
        var choices = RuntimeAdminPolicy.decisions("site.i2p", rows);
        assertEquals(2, choices.size());
        assertEquals(primary, choices.get(0).label());
        assertTrue(choices.get(0).accept().isEmpty());
        assertEquals(next, choices.get(1).label());
        assertEquals(
                "ADMIN ADDRESS-SELECT site.i2p " + primary + " " + next, choices.get(1).accept());
        assertTrue(RuntimeAdminPolicy.decisions("site.i2p", rows + "\nchoice=" + next).isEmpty());
        assertTrue(RuntimeAdminPolicy.decisions("site.i2p", "choice=bad\n" + rows).isEmpty());
        String id = "a".repeat(32);
        var signed = RuntimeAdminPolicy.decisions("", "change=" + id + "|remove|site.i2p||1|1000");
        assertEquals("ADMIN ADDRESS-REJECT " + id, signed.get(0).decline());
        assertTrue(RuntimeAdminPolicy.decisions("", "change=invalid|add|site.i2p||1|0").isEmpty());
    }

    @Test
    public void searchRestartsOnlyAnExpiredContinuation() {
        String expired = "revision=0\nnext=\nstale=1\n";
        String cursor = "24 site.i2p";
        assertTrue(RuntimeAdminPolicy.restartBook(cursor, expired));
        assertFalse(RuntimeAdminPolicy.restartBook("0 *", expired));
        assertFalse(RuntimeAdminPolicy.restartBook(cursor, expired + "entry=unexpected\n"));
        assertFalse(RuntimeAdminPolicy.restartBook(cursor, "revision=0\nnext=\n"));
        assertTrue(RuntimeAdminPolicy.bookRevision(cursor, "revision=24"));
        assertFalse(RuntimeAdminPolicy.bookRevision(cursor, "revision=2"));
        assertFalse(RuntimeAdminPolicy.bookRevision(cursor, "revision=25"));
        assertTrue(RuntimeAdminPolicy.bookRevision("0 *", "revision=25"));
        assertFalse(RuntimeAdminPolicy.bookRevision("0 *", "revision=18446744073709551616"));
        assertEquals("ADDRESS-FIND a *", RuntimeAdminPolicy.BookSource.PUBLIC.query(""));
        assertEquals("ADDRESS-FIND f one", RuntimeAdminPolicy.BookSource.FEED.query("one"));
        assertEquals("ADDRESS-FIND u *", RuntimeAdminPolicy.BookSource.UNKNOWN.query("*"));
        assertEquals("ADDRESS-FIND p one", RuntimeAdminPolicy.BookSource.PRIVATE.query("one"));
        assertEquals(null, RuntimeAdminPolicy.BookSource.PRIVATE.query("a".repeat(68)));
        assertEquals(null, RuntimeAdminPolicy.BookSource.FEED.query("u *"));
        String hash = "a".repeat(52);
        assertEquals("ADDRESS-ALIASES f " + hash, RuntimeAdminPolicy.BookSource.FEED.aliases(hash));
        assertEquals(null, RuntimeAdminPolicy.BookSource.PRIVATE.aliases(hash));
        assertEquals(null, RuntimeAdminPolicy.BookSource.UNKNOWN.aliases(hash + ".i2p"));
    }

    @Test
    public void privateNoteIsBoundedCanonicalAndAbsentFromDiagnostics() {
        String text = " 注 "
                + "x".repeat(250);
        String encoded = RuntimeAdminPolicy.noteToken(text);
        assertEquals(510, encoded.length());
        String raw = "revision=34\nnote=" + encoded + "\n";
        var note = RuntimeAdminPolicy.addressNote(raw);
        assertEquals(text, note.text());
        assertEquals("34", note.revision());
        assertFalse(note.toString().contains(text));
        assertEquals("", RuntimeAdminPolicy.addressNote("revision=1\nnote=*\n").text());
        assertEquals("*", RuntimeAdminPolicy.noteToken(""));
        assertEquals(null, RuntimeAdminPolicy.noteToken(text + "x"));
        assertEquals(null, RuntimeAdminPolicy.noteToken("\ud800"));
        assertEquals(null, RuntimeAdminPolicy.addressNote(raw + "note=*\n"));
        assertEquals(null, RuntimeAdminPolicy.addressNote("revision=0\nnote=*\n"));
        for (String invalid :
                List.of("00", "0a", "C1", "f", "ff", "e280ae", "c280", "20".repeat(256)))
            assertEquals(
                    null, RuntimeAdminPolicy.addressNote("revision=1\nnote=" + invalid + "\n"));
    }

    @Test
    public void tunnelNameBoundMatchesTheNativeVerb() {
        assertTrue(RuntimeAdminPolicy.isValidTunnelName("web"));
        assertTrue(RuntimeAdminPolicy.isValidTunnelName(repeat('a', 64)));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName(repeat('a', 65)));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName(""));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName(null));
        // One line, no whitespace: the protocol verb is one token.
        assertFalse(RuntimeAdminPolicy.isValidTunnelName("two words"));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName("tab\tname"));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName("line\nbreak"));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName("ctrl\u0001name"));
        // Names are opaque protocol tokens; a slash does not make this
        // path authority.
        assertTrue(RuntimeAdminPolicy.isValidTunnelName("/etc/i2pd/tunnels.conf"));
    }

    @Test
    public void addressAndDestinationBounds() {
        assertTrue(RuntimeAdminPolicy.isValidAddressName("site.i2p"));
        assertTrue(RuntimeAdminPolicy.isValidAddressName(repeat('a', 255)));
        assertFalse(RuntimeAdminPolicy.isValidAddressName(repeat('a', 256)));
        assertFalse(RuntimeAdminPolicy.isValidAddressName(""));
        assertFalse(RuntimeAdminPolicy.isValidAddressName("two words"));

        assertTrue(RuntimeAdminPolicy.isValidDestination("AAAA"));
        assertTrue(RuntimeAdminPolicy.isValidDestination(repeat('A', 1024)));
        assertFalse(RuntimeAdminPolicy.isValidDestination(repeat('A', 1025)));
        assertFalse(RuntimeAdminPolicy.isValidDestination(""));
    }

    @Test
    public void subscriptionAndRouterHashBounds() {
        assertTrue(RuntimeAdminPolicy.isValidSubscriptionUrl("http://reg.i2p/hosts.txt"));
        assertTrue(RuntimeAdminPolicy.isValidSubscriptionUrl(repeat('a', 512)));
        assertFalse(RuntimeAdminPolicy.isValidSubscriptionUrl(repeat('a', 513)));
        assertFalse(RuntimeAdminPolicy.isValidSubscriptionUrl("http://a i2p/hosts.txt"));

        String hash = repeat('A', 43) + "=";
        assertEquals(44, hash.length());
        assertTrue(RuntimeAdminPolicy.isValidRouterHash(hash));
        assertTrue(RuntimeAdminPolicy.isValidRouterHash("AAAA"));
        assertFalse(RuntimeAdminPolicy.isValidRouterHash(repeat('A', 45)));
        assertFalse(RuntimeAdminPolicy.isValidRouterHash(""));
        // A space or a shell metacharacter is never a router hash.
        assertFalse(RuntimeAdminPolicy.isValidRouterHash("AAAA AAAA"));
        assertFalse(RuntimeAdminPolicy.isValidRouterHash("AAAA;shutdown"));
        assertFalse(RuntimeAdminPolicy.isValidRouterHash("AAAA/../../etc"));
    }

    @Test
    public void closureAcknowledgementRequiresCompleteCounts() {
        assertEquals("pending", RuntimeAdminPolicy.BanProgress.parse("7|pending|1|2").phase());
        assertEquals("closed", RuntimeAdminPolicy.BanProgress.parse("7|closed|2|2").phase());
        assertEquals("closed", RuntimeAdminPolicy.BanProgress.parse("8|closed|0|0").phase());
        assertEquals("failed", RuntimeAdminPolicy.BanProgress.parse("9|failed|1|1").phase());
        for (String bad : new String[] {"none", "0|closed|0|0", "7|closed|1|2", "7|pending|2|1",
                     "7|pending|0|0|extra", "8|ok|0|0", "18446744073709551616|closed|2|2"})
            assertNull(RuntimeAdminPolicy.BanProgress.parse(bad));
    }

    @Test
    public void liveRouterControlsUseClosedValues() {
        for (String value : new String[] {"K", "L", "M", "N", "O", "P", "X"}) {
            assertTrue(RuntimeAdminPolicy.isValidBandwidthClass(value));
        }
        for (String value : new String[] {"", "k", "Q", "KL", "X ", null}) {
            assertFalse(RuntimeAdminPolicy.isValidBandwidthClass(value));
        }

        assertTrue(RuntimeAdminPolicy.isValidShareRatio(0));
        assertTrue(RuntimeAdminPolicy.isValidShareRatio(100));
        assertFalse(RuntimeAdminPolicy.isValidShareRatio(-1));
        assertFalse(RuntimeAdminPolicy.isValidShareRatio(101));
        assertEquals(0, RuntimeAdminPolicy.parseShareRatio("0"));
        assertEquals(100, RuntimeAdminPolicy.parseShareRatio("100"));
        for (String value : new String[] {"", "-1", "+1", "101", "0000", "1.0", " 1", null}) {
            assertEquals(-1, RuntimeAdminPolicy.parseShareRatio(value));
        }
    }

    @Test
    public void outcomeVocabularyIsClosed() {
        assertTrue(RuntimeAdminPolicy.isOk("ok"));
        assertFalse(RuntimeAdminPolicy.isOk("OK"));
        assertFalse(RuntimeAdminPolicy.isOk("started"));
        assertTrue(RuntimeAdminPolicy.isExists("exists"));
        assertFalse(RuntimeAdminPolicy.isExists("ok"));

        assertTrue(RuntimeAdminPolicy.isReseedActive("started"));
        assertTrue(RuntimeAdminPolicy.isReseedActive("already-running"));
        assertFalse(RuntimeAdminPolicy.isReseedActive("disabled"));
        assertFalse(RuntimeAdminPolicy.isReseedActive("failed"));

        assertTrue(RuntimeAdminPolicy.isTunnelStateChange("started"));
        assertTrue(RuntimeAdminPolicy.isTunnelStateChange("stopped"));
        assertTrue(RuntimeAdminPolicy.isTunnelStateChange("already-running"));
        assertTrue(RuntimeAdminPolicy.isTunnelStateChange("already-stopped"));
        assertFalse(RuntimeAdminPolicy.isTunnelStateChange("unknown"));
        assertFalse(RuntimeAdminPolicy.isTunnelStateChange("invalid"));
    }

    @Test
    public void parseTunnelServiceRows() {
        List<RuntimeAdminPolicy.TunnelService> services =
                RuntimeAdminPolicy.parseTunnelServices("web|client|1|127.0.0.1:4444|site.i2p\n"
                        + "irc|server|0|i2p:6668|abcd\n");
        assertEquals(2, services.size());
        assertEquals("web", services.get(0).name());
        assertEquals("client", services.get(0).kind());
        assertTrue(services.get(0).running());
        assertEquals("127.0.0.1:4444", services.get(0).endpoint());
        assertEquals("site.i2p", services.get(0).destination());
        assertFalse(services.get(1).running());

        // Malformed, unnamed and short rows are skipped instead of
        // shown.
        assertTrue(RuntimeAdminPolicy.parseTunnelServices("").isEmpty());
        assertTrue(RuntimeAdminPolicy.parseTunnelServices(null).isEmpty());
        assertTrue(RuntimeAdminPolicy.parseTunnelServices("only|four|fields|here").isEmpty());
        assertTrue(RuntimeAdminPolicy.parseTunnelServices("|client|1|e|d").isEmpty());
        assertTrue(RuntimeAdminPolicy.parseTunnelServices("bad name|client|1|e|d").isEmpty());

        // The row cap is enforced even for a hostile snapshot.
        StringBuilder many = new StringBuilder();
        for (int i = 0; i < RuntimeAdminPolicy.MAX_TUNNEL_ROWS + 10; ++i) {
            many.append("t").append(i).append("|client|0|e|d\n");
        }
        assertEquals(RuntimeAdminPolicy.MAX_TUNNEL_ROWS,
                RuntimeAdminPolicy.parseTunnelServices(many.toString()).size());
    }

    @Test
    public void parseReseedStatusRecord() {
        RuntimeAdminPolicy.ReseedStatus status = RuntimeAdminPolicy.parseReseedStatus(
                "failed|1|3|1|1700000000000|1699999999000|no server");
        assertTrue(status.isKnown());
        assertEquals("failed", status.phase());
        assertEquals("1", status.enabled());
        assertEquals("3", status.attempts());
        assertEquals("1", status.succeeded());
        assertEquals("1700000000000", status.lastAttemptMs());
        assertEquals("1699999999000", status.lastSuccessMs());
        assertEquals("no server", status.lastError());
        assertEquals("", status.imported());
        var local = RuntimeAdminPolicy.parseReseedStatus("succeeded|1|1|1|1|2||17|2");
        assertEquals("17", local.imported());
        assertEquals("2", local.skipped());
        assertFalse(local.isolated());
        assertTrue(RuntimeAdminPolicy.parseReseedStatus("running|1|0|0|1|0||isolated").isolated());
        assertTrue(RuntimeAdminPolicy.parseReseedStatus("succeeded|1|1|1|1|2||17|2|isolated")
                        .isolated());
        assertFalse(RuntimeAdminPolicy.parseReseedStatus("running|1|0|0|1|0||worker").isKnown());
        assertFalse(RuntimeAdminPolicy.parseReseedStatus("failed|1|1|0|1|0|file|bad|2").isKnown());

        assertFalse(RuntimeAdminPolicy.parseReseedStatus("").isKnown());
        assertFalse(RuntimeAdminPolicy.parseReseedStatus(null).isKnown());
        assertFalse(RuntimeAdminPolicy.parseReseedStatus("failed|1|3").isKnown());
        // Values are bounded: an oversized phase or error cannot grow
        // the view.
        RuntimeAdminPolicy.ReseedStatus bounded = RuntimeAdminPolicy.parseReseedStatus(
                repeat('p', 100) + "|1|1|0|0|0|" + repeat('e', 500));
        assertTrue(bounded.isKnown());
        assertEquals(16, bounded.phase().length());
        assertEquals(128, bounded.lastError().length());
    }

    @Test
    public void parseSubscriptionsRows() {
        List<String> urls = RuntimeAdminPolicy.parseSubscriptions(
                "http://reg.i2p/hosts.txt\n\nhttp://a.i2p/h\n");
        assertEquals(2, urls.size());
        assertEquals("http://reg.i2p/hosts.txt", urls.get(0));
        assertTrue(RuntimeAdminPolicy.parseSubscriptions("").isEmpty());
        assertTrue(RuntimeAdminPolicy.parseSubscriptions(null).isEmpty());
        assertTrue(RuntimeAdminPolicy.parseSubscriptions(repeat('a', 600)).isEmpty());
    }

    @Test
    public void boundedValidatorsRejectControlsAndMalformedPatterns() {
        assertTrue(RuntimeAdminPolicy.isValidTunnelName("web"));
        assertFalse(RuntimeAdminPolicy.isValidTunnelName("web\u0085"));
        assertFalse(RuntimeAdminPolicy.isValidAddressName("site.i2p\n"));
        assertFalse(RuntimeAdminPolicy.isValidDestination("AAAA\t"));
        assertFalse(RuntimeAdminPolicy.isValidSubscriptionUrl("http://reg.i2p/hosts.txt\n"));

        assertTrue(RuntimeAdminPolicy.isValidBlockedPattern("*.site.i2p"));
        assertTrue(RuntimeAdminPolicy.isValidBlockedPattern("Sub.Example.I2P"));
        for (String bad : new String[] {"site.i2p ", "site.i2p\n", ".site.i2p", "-site.i2p",
                     "a..b.i2p", "a.-b.i2p", "a-.b.i2p", "a.i2", "*.example.com", "a/b.i2p", null})
            assertFalse(RuntimeAdminPolicy.isValidBlockedPattern(bad));

        assertTrue(RuntimeAdminPolicy.isRuntimeLogLevel("debug"));
        assertTrue(RuntimeAdminPolicy.isRuntimeLogLevel("critical"));
        for (String bad : new String[] {"", "DEBUG", "Warning", "warn ", "verbose", null})
            assertFalse(RuntimeAdminPolicy.isRuntimeLogLevel(bad));

        assertTrue(RuntimeAdminPolicy.validRevision("18446744073709551615"));
        for (String bad : new String[] {"0", "01", "18446744073709551616", "1\n", "", null})
            assertFalse(RuntimeAdminPolicy.validRevision(bad));

        var note = RuntimeAdminPolicy.addressNote("revision=18446744073709551615\nnote=*\n");
        assertEquals("18446744073709551615", note.revision());
        assertEquals(
                null, RuntimeAdminPolicy.addressNote("revision=18446744073709551616\nnote=*\n"));
        assertFalse(
                RuntimeAdminPolicy.parseReseedStatus("p".repeat(2000) + "|1|1|0|0|0|").isKnown());
    }

    @Test
    public void runtimeServicesDecodeRowsAndTogglesAreClosed() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        for (String id : new String[] {"sam", "bob", "i2cp", "i2pcontrol"}) {
            for (String mode : new String[] {"on", "off"}) {
                String operand = id + " " + mode;
                assertTrue(RuntimeAdminPolicy.validServiceSet(operand));
                assertEquals(op,
                        RouterControlOp.decode(
                                op.code, 0, 0, new String[] {"service-set", operand}));
                assertNull(RouterControlOp.decode(
                        op.code, 0, 1, new String[] {"service-set", operand}));
                assertNull(RouterControlOp.decode(
                        op.code, 1, 0, new String[] {"service-set", operand}));
            }
        }
        for (String bad :
                new String[] {"", "sam", "sam ", " sam on", "sam  on", "sam on ", "sam ON",
                        "SAM on", "sam yes", "sam\ton", "sam on\n", "i2pcontrol off\n", null})
            assertFalse(RuntimeAdminPolicy.validServiceSet(bad));
        assertEquals(
                op, RouterControlOp.decode(op.code, 0, 0, new String[] {"runtime-services", "0"}));
        for (String[] bad : new String[][] {{"runtime-services", "1"}, {"runtime-services", "0\n"},
                     {"service-set", "sam maybe"}})
            assertNull(RouterControlOp.decode(op.code, 0, 0, bad));
        assertNull(RouterControlOp.decode(op.code, 1, 0, new String[] {"runtime-services", "0"}));

        var rows = RuntimeAdminPolicy.parseRuntimeServices(
                "sam|1|1\nbob|0|0\ni2cp|1|0\ni2pcontrol|0|1\n");
        assertEquals(4, rows.size());
        assertEquals("sam", rows.get(0).id());
        assertTrue(rows.get(0).running());
        assertTrue(rows.get(0).configured());
        assertEquals("i2pcontrol", rows.get(3).id());
        assertFalse(rows.get(3).running());
        assertTrue(rows.get(3).configured());
        var filtered = RuntimeAdminPolicy.parseRuntimeServices(
                "sam|1|1\nsam|0|0\nunknown|1|1\nbob|2|0\nbob|0|1\n"
                + "i2cp|1|0\ni2pcontrol|0|1\nextra|1|1\n");
        assertEquals(4, filtered.size());
        assertEquals("sam", filtered.get(0).id());
        assertTrue(filtered.get(0).running());
        assertTrue(filtered.get(0).configured());
        assertEquals("bob", filtered.get(1).id());
        assertFalse(filtered.get(1).running());
        assertTrue(filtered.get(1).configured());
        assertEquals("i2cp", filtered.get(2).id());
        assertEquals("i2pcontrol", filtered.get(3).id());
        assertTrue(RuntimeAdminPolicy.parseRuntimeServices(null).isEmpty());
        assertTrue(RuntimeAdminPolicy.parseRuntimeServices("").isEmpty());
        String atLimit = "sam|1|1\n".repeat(128);
        assertEquals(1024, atLimit.length());
        assertEquals(1, RuntimeAdminPolicy.parseRuntimeServices(atLimit).size());
        assertTrue(RuntimeAdminPolicy.parseRuntimeServices(atLimit + "\n").isEmpty());
        assertTrue(RuntimeAdminPolicy.parseRuntimeServices("sam|1|1\n".repeat(200)).isEmpty());
        assertTrue(RuntimeAdminPolicy.parseRuntimeServices("x".repeat(2048) + "sam|1|1").isEmpty());
    }

    @Test
    public void sybilLimitsRowsAndSanitizationStayBounded() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"sybil", "8"}));
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"sybil", "200"}));
        for (String bad :
                new String[] {"0", "201", "01", "001", "-1", "+1", "1 ", " 1", "1\n", "", null}) {
            assertFalse(RuntimeAdminPolicy.validSybilLimit(bad));
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"sybil", bad}));
        }
        assertNull(RouterControlOp.decode(op.code, 0, 1, new String[] {"sybil", "8"}));
        assertNull(RouterControlOp.decode(op.code, 1, 0, new String[] {"sybil", "8"}));

        String first = "A".repeat(43) + "=";
        String second = "B".repeat(43) + "=";
        var status = RuntimeAdminPolicy.parseSybil(sybilHeader() + "sybil.entry=" + first
                + "|61.25|Same IP as us|Bad family \"router\"\n"
                + "sybil.entry=" + second + "|12.01|safe\u0007\u202etext\n"
                + "sybil.secret=hidden\n");
        assertTrue(status.available());
        assertTrue(status.enabled());
        assertFalse(status.running());
        assertTrue(status.haveReport());
        assertTrue(status.blocking());
        assertEquals("7", status.generation());
        assertEquals("1700000000000", status.lastRun());
        assertEquals("2", status.entries());
        assertEquals("1", status.overThreshold());
        assertEquals("50.00", status.threshold());
        assertFalse(status.truncated());
        assertEquals(2, status.rows().size());
        assertEquals(first, status.rows().get(0).hash());
        assertEquals("61.25", status.rows().get(0).points());
        assertEquals(2, status.rows().get(0).reasons().size());
        assertEquals("Same IP as us", status.rows().get(0).reasons().get(0));
        assertEquals("Bad family \"router\"", status.rows().get(0).reasons().get(1));
        assertEquals("safe text", status.rows().get(1).reasons().get(0));
        assertFalse(status.toString().contains("hidden"));

        // Plain HTML-looking text is never converted or interpreted.
        var literal = RuntimeAdminPolicy.parseSybil(
                sybilHeader() + "sybil.entry=" + first + "|1.00|<b>plain</b>\n");
        assertEquals("<b>plain</b>", literal.rows().get(0).reasons().get(0));

        // Row, reason and reason-length caps are enforced.
        StringBuilder many = new StringBuilder(sybilHeader());
        for (int i = 0; i < 12; ++i)
            many.append("sybil.entry=").append(first).append("|1.00|row ").append(i).append('\n');
        var limited = RuntimeAdminPolicy.parseSybil(many.toString());
        assertEquals(RuntimeAdminPolicy.MAX_SYBIL_ROWS, limited.rows().size());
        assertTrue(limited.truncated());
        StringBuilder reasons = new StringBuilder(sybilHeader() + "sybil.entry=" + first + "|1.00");
        for (int i = 0; i < 20; ++i)
            reasons.append('|').append("r".repeat(200));
        reasons.append('\n');
        var capped = RuntimeAdminPolicy.parseSybil(reasons.toString());
        assertEquals(16, capped.rows().get(0).reasons().size());
        assertEquals(160, capped.rows().get(0).reasons().get(0).length());

        // Malformed rows are skipped; malformed headers reject the record.
        var skipped =
                RuntimeAdminPolicy.parseSybil(sybilHeader() + "sybil.entry=short|1.00|reason\n"
                        + "sybil.entry=" + first + "|notapoint|reason\n"
                        + "sybil.entry=" + first + "|1.00|ok\n");
        assertEquals(1, skipped.rows().size());
        assertEquals("ok", skipped.rows().get(0).reasons().get(0));

        var unavailable = RuntimeAdminPolicy.parseSybil("sybil.available=0\n");
        assertFalse(unavailable.available());
        assertTrue(RuntimeAdminPolicy.parseSybil("") == null);
        assertTrue(RuntimeAdminPolicy.parseSybil(null) == null);
        assertTrue(RuntimeAdminPolicy.parseSybil("sybil.available=2\n") == null);
        assertTrue(RuntimeAdminPolicy.parseSybil(sybilHeader()
                                   .replace("sybil.threshold=50.00\n", "")
                                   .replace("sybil.listed=2\n", ""))
                == null);
        assertTrue(RuntimeAdminPolicy.parseSybil(
                           sybilHeader().replace("sybil.generation=7\n", "sybil.generation=07\n"))
                == null);
        assertTrue(RuntimeAdminPolicy.parseSybil(sybilHeader().replace(
                           "sybil.enabled=1\n", "sybil.enabled=1\nsybil.enabled=0\n"))
                == null);
        assertTrue(RuntimeAdminPolicy.parseSybil(
                           sybilHeader().replace("sybil.threshold=50.00\n", "sybil.threshold=50\n"))
                == null);
        assertTrue(RuntimeAdminPolicy.parseSybil("x".repeat(300 * 1024)) == null);
    }

    @Test
    public void sybilRunUsesOnlyTheClosedOperandSet() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        for (String operand : new String[] {"0", "all"})
            assertEquals(
                    op, RouterControlOp.decode(op.code, 0, 0, new String[] {"sybil-run", operand}));
        for (String bad : new String[] {"", "ALL", "1", "on", "all ", " 0", "0\n", "all\n", null})
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"sybil-run", bad}));
        assertNull(RouterControlOp.decode(op.code, 1, 0, new String[] {"sybil-run", "0"}));
        assertNull(RouterControlOp.decode(op.code, 0, 1, new String[] {"sybil-run", "all"}));
    }

    @Test
    public void conflictSnapshotsValidateEveryFieldTogether() {
        String offered = "a".repeat(52);
        String current = "b".repeat(51) + "q";
        var page = RuntimeAdminPolicy.addressConflicts(
                "revision=18446744073709551615\nconflict.count=1\n"
                + "conflict.truncated=0\nconflict=site.i2p|" + offered + "|" + current
                + "|feed.example.i2p|-\n");
        assertEquals("18446744073709551615", page.revision());
        assertFalse(page.truncated());
        assertEquals(1, page.rows().size());
        var parsed = page.rows().get(0);
        assertEquals("site.i2p", parsed.name());
        assertEquals(offered, parsed.offered());
        assertEquals(current, parsed.current());
        assertEquals("feed.example.i2p", parsed.offeredSource());
        assertEquals("", parsed.currentSource());

        var empty = RuntimeAdminPolicy.addressConflicts(
                "revision=1\nconflict.count=0\nconflict.truncated=0\n");
        assertTrue(empty.rows().isEmpty());
        assertFalse(empty.truncated());
        var truncated = RuntimeAdminPolicy.addressConflicts(
                "revision=2\nconflict.count=0\nconflict.truncated=1\n");
        assertTrue(truncated.rows().isEmpty());
        assertTrue(truncated.truncated());

        var missing = RuntimeAdminPolicy.addressConflicts(
                "revision=3\nconflict.count=1\nconflict.truncated=0\n"
                + "conflict=site.i2p|" + offered + "|-|-|-\n");
        assertEquals("", missing.rows().get(0).current());
        assertEquals("", missing.rows().get(0).offeredSource());
        assertEquals("", missing.rows().get(0).currentSource());

        String longestName = "a".repeat(63) + ".i2p";
        String longestSource = "x".repeat(256);
        var boundary = RuntimeAdminPolicy.addressConflicts(
                "revision=4\nconflict.count=1\nconflict.truncated=0\nconflict=" + longestName + "|"
                + offered + "|-|" + longestSource + "|-\n");
        assertEquals(longestName, boundary.rows().get(0).name());
        assertEquals(longestSource, boundary.rows().get(0).offeredSource());

        StringBuilder full =
                new StringBuilder("revision=7\nconflict.count=200\nconflict.truncated=0\n");
        String alphabet = "abcdefghijklmnopqrstuvwxyz234567";
        for (int i = 0; i < 200; ++i) {
            String label = "" + alphabet.charAt(i / 32) + alphabet.charAt(i % 32) + "a".repeat(50);
            full.append("conflict=site")
                    .append(i)
                    .append(".i2p|")
                    .append(label)
                    .append("|-|feed.example.i2p|-\n");
        }
        var fullPage = RuntimeAdminPolicy.addressConflicts(full.toString());
        assertEquals(200, fullPage.rows().size());
        assertEquals("site199.i2p", fullPage.rows().get(199).name());
        assertNull(RuntimeAdminPolicy.addressConflicts(
                full.toString().replace("conflict.count=200", "conflict.count=201")));
        assertNull(RuntimeAdminPolicy.addressConflicts(
                full.toString() + "conflict=extra.i2p|" + offered + "|-|-|-\n"));

        String secondOffered = "b".repeat(51) + "q";
        var multi = RuntimeAdminPolicy.addressConflicts(
                "revision=9\nconflict.count=2\nconflict.truncated=0\n"
                + "conflict=site.i2p|" + offered + "|-|-|-\n"
                + "conflict=site.i2p|" + secondOffered + "|-|-|-\n");
        assertEquals(2, multi.rows().size());

        var escapedSlash = RuntimeAdminPolicy.addressConflicts(
                "revision=5\nconflict.count=1\nconflict.truncated=0\n"
                + "conflict=site.i2p|" + offered + "|-|feed\\\\example.i2p|-\n");
        assertEquals("feed\\example.i2p", escapedSlash.rows().get(0).offeredSource());

        String valid = "revision=42\nconflict.count=1\nconflict.truncated=0\n"
                + "conflict=site.i2p|" + offered + "|-|feed.example.i2p|-\n";
        for (String invalid : new String[] {null, "", "revision=1\nconflict.count=0\n",
                     valid.substring(0, valid.length() - 1),
                     valid.replace("revision=42", "revision=0"),
                     valid.replace("revision=42", "revision=042"),
                     valid.replace("revision=42", "revision=18446744073709551616"),
                     valid.replace("conflict.count=1", "conflict.count=0"),
                     valid.replace("conflict.count=1", "conflict.count=2"),
                     valid.replace("conflict.count=1", "conflict.count=01"),
                     valid.replace("conflict.count=1", "conflict.count=201"),
                     valid.replace("conflict.truncated=0", "conflict.truncated=2"),
                     valid.replace("conflict.truncated=0\n", ""),
                     valid.replace("conflict.count=1\n", ""), valid.replace("revision=42\n", ""),
                     valid + "revision=43\n", valid + "conflict.count=1\n",
                     valid + "conflict.truncated=0\n", valid + "unknown=1\n",
                     valid.replace("revision=42\n", "revision=42\n\n"),
                     valid.replace("conflict.count=1\n", "conflict.count=1\nbroken\n"),
                     valid.replace("|-|feed.example.i2p|-", "|-|feed.example.i2p"),
                     valid.replace("site.i2p", "a".repeat(64) + ".i2p"),
                     valid.replace("site.i2p", "site.i2p."),
                     valid.replace("site.i2p", "site.b32.i2p"),
                     valid.replace("site.i2p", "proxy.i2p"), valid.replace("site.i2p", "a--b.i2p"),
                     valid.replace("site.i2p", "-site.i2p"),
                     valid.replace("site.i2p", "site.i2p\n"),
                     valid.replace(offered, "a".repeat(51) + "b"),
                     valid.replace(offered, "A".repeat(52)),
                     valid.replace(offered, "a".repeat(51) + "1"),
                     valid.replace(offered, offered + "a"),
                     valid.replace(offered, offered.substring(1)),
                     valid.replace("|feed.example.i2p|",
                             "|"
                                     + "x".repeat(257) + "|"),
                     valid.replace("|feed.example.i2p|", "|feed\u0001.example.i2p|"),
                     valid.replace("|feed.example.i2p|", "|feed\u202e.example.i2p|"),
                     valid.replace("|feed.example.i2p|", "|feed\u2028.example.i2p|"),
                     valid.replace("|feed.example.i2p|", "|feed\ud800.example.i2p|"),
                     valid.replace("|feed.example.i2p|", "||"),
                     valid.replace("|-|feed.example.i2p|-", "|not-a-label|feed.example.i2p|-"),
                     valid.replace("|-|feed.example.i2p|-", "||feed.example.i2p|-"),
                     valid.replace("|feed.example.i2p|-", "|feed.example.i2p|-|extra"),
                     "revision=42\nconflict.count=2\nconflict.truncated=0\n"
                             + "conflict=site.i2p|" + offered + "|-|-|-\n"
                             + "conflict=site.i2p|" + offered + "|-|-|-\n",
                     "revision=42\nconflict.count=2\nconflict.truncated=0\n"
                             + "conflict=site.i2p|" + offered + "|-|-|-\n"
                             + "conflict=bad|" + offered + "|-|-|-\n",
                     "revision=42\nconflict.count=1\nconflict.truncated=0\n"
                             + "conflict=site.i2p|" + offered + "|-|feed\\.example.i2p|-\n",
                     "revision=42\nconflict.count=0\nconflict.truncated=0\n"
                             + "x".repeat(256 * 1024)})
            assertNull(RuntimeAdminPolicy.addressConflicts(invalid));
    }

    @Test
    public void conflictCommandsUseOnlyCapturedSnapshotOperands() {
        String label = "a".repeat(52);
        String adopt = RuntimeAdminPolicy.conflictCommand("42", "site.i2p", label, true);
        String keep = RuntimeAdminPolicy.conflictCommand(
                "18446744073709551615", "Site.I2P", label, false);
        assertEquals("ADMIN ADDRESS-CONFLICT-ADOPT 42 site.i2p " + label, adopt);
        assertEquals("ADMIN ADDRESS-CONFLICT-KEEP 18446744073709551615 Site.I2P " + label, keep);
        assertTrue(RuntimeAdminPolicy.validAddressConflictCommand(adopt, true));
        assertFalse(RuntimeAdminPolicy.validAddressConflictCommand(adopt, false));
        assertTrue(RuntimeAdminPolicy.validAddressConflictCommand(keep, false));
        assertFalse(RuntimeAdminPolicy.validAddressConflictCommand(keep, true));
        assertNull(RuntimeAdminPolicy.conflictCommand("0", "site.i2p", label, true));
        assertNull(RuntimeAdminPolicy.conflictCommand(
                "18446744073709551616", "site.i2p", label, true));
        assertNull(RuntimeAdminPolicy.conflictCommand("42", "site", label, true));
        assertNull(RuntimeAdminPolicy.conflictCommand("42", "site.i2p", "A".repeat(52), true));
        assertFalse(RuntimeAdminPolicy.validAddressConflictCommand(adopt + " extra", true));
        assertFalse(RuntimeAdminPolicy.validAddressConflictCommand(adopt + "\n", true));
        assertFalse(RuntimeAdminPolicy.validAddressConflictCommand(
                "ADDRESS-CONFLICT-ADOPT 42 site.i2p " + label, true));
    }

    private static String sampleIdentityArt(String subject, String identity) {
        String line = "+--[ SHA  256]----+";
        String middle = "|"
                + ".".repeat(17) + "|";
        String bottom = "+"
                + "-".repeat(17) + "+";
        StringBuilder payload = new StringBuilder();
        payload.append("art.subject=").append(subject).append('\n');
        payload.append("art.identity=").append(identity).append('\n');
        payload.append("art.count=11\n");
        payload.append("art.line.0=").append(line).append('\n');
        for (int i = 1; i <= 9; ++i)
            payload.append("art.line.").append(i).append('=').append(middle).append('\n');
        payload.append("art.line.10=").append(bottom).append('\n');
        return payload.toString();
    }

    private static String sampleIdentityIcon(String subject, String identity, boolean stroke) {
        String row = stroke ? "1,2,1,1,3,0:4,4:0,0:0" : "1,2,1,0,3,0:4,4:0,0:0";
        StringBuilder payload = new StringBuilder();
        payload.append("icon.subject=").append(subject).append('\n');
        payload.append("icon.identity=").append(identity).append('\n');
        payload.append("icon.size=128\n");
        payload.append("icon.foreground=123456\n");
        payload.append("icon.background=ffffff\n");
        payload.append("icon.stroke=").append(stroke ? '1' : '0').append('\n');
        if (stroke)
            payload.append("icon.strokecolor=edcba9\n");
        for (int i = 0; i < 9; ++i)
            payload.append("icon.patch.").append(i).append('=').append(row).append('\n');
        return payload.toString();
    }

    @Test
    public void identityArtParserAcceptsOnlyStrictCanonicalPayloads() {
        String router = "A".repeat(43) + "=";
        String service = "a".repeat(52);
        String payload = sampleIdentityArt("service", service);
        var parsed = RuntimeAdminPolicy.identityArt(payload);
        assertEquals("service", parsed.subject());
        assertEquals(service, parsed.identity());
        assertEquals(11, parsed.lines().size());
        assertEquals("+--[ SHA  256]----+", parsed.lines().get(0));
        assertEquals("+"
                        + "-".repeat(17) + "+",
                parsed.lines().get(10));
        assertThrows(UnsupportedOperationException.class, () -> parsed.lines().set(0, "x"));
        assertEquals(router,
                RuntimeAdminPolicy.identityArt(sampleIdentityArt("router", router)).identity());

        for (String bad : new String[] {null, "", payload.substring(0, payload.length() - 1),
                     payload.replace("art.count=11\n", ""),
                     payload.replace("art.count=11\n", "art.count=12\n"),
                     payload.replace("art.count=11\n", "art.count=011\n"),
                     payload.replace("art.subject=service\n", "art.subject=bad\n"),
                     payload.replace("art.subject=service\n", "art.subject=router\n"),
                     payload.replace(service, "A".repeat(52)),
                     payload.replace(service, "a".repeat(51) + "b"),
                     payload.replace("art.line.0=", "art.line.00="),
                     payload.replace("art.line.0=", "art.line.9="),
                     payload.replace("art.line.10=", "art.line.11="), payload + "unknown=1\n",
                     payload.replace(
                             "art.subject=service\n", "art.subject=service\nart.subject=service\n"),
                     payload.replace("art.line.0=", "extra=1\nart.line.0="),
                     payload.replace(
                             "art.line.0=+--[ SHA  256]----+", "art.line.0=+--[ SHA  256]---"),
                     payload.replace("art.line.0=+--[ SHA  256]----+",
                             "art.line.0=+--[ SHA  256]----+"
                                     + "x"),
                     payload.replace("art.line.1=|", "art.line.1=\u001b"),
                     payload.replace("art.line.1=|", "art.line.1=\u202e"),
                     payload.replace("\n", "\r\n"),
                     payload.replace("art.subject=service\n", "art.subject=service\r\n"),
                     payload + "\n", "x".repeat(RuntimeAdminPolicy.IDENTITY_ART_MAX_BYTES + 1),
                     payload.replace("art.identity=" + service, "art.identity=" + service + " ")})
            assertNull(RuntimeAdminPolicy.identityArt(bad));
    }

    @Test
    public void identityIconParserValidatesGeometryColorsAndBounds() {
        String router = "A".repeat(43) + "=";
        String service = "a".repeat(52);
        String payload = sampleIdentityIcon("service", service, true);
        var icon = RuntimeAdminPolicy.identityIcon(payload);
        assertEquals("service", icon.subject());
        assertEquals(service, icon.identity());
        assertEquals(128, icon.size());
        assertEquals(0x123456, icon.foreground());
        assertEquals(0xffffff, icon.background());
        assertTrue(icon.stroke());
        assertEquals(0xedcba9, icon.strokeColor());
        assertEquals(9, icon.patches().size());
        assertThrows(UnsupportedOperationException.class, () -> icon.patches().clear());
        var patch = icon.patches().get(0);
        assertEquals(1, patch.type());
        assertEquals(2, patch.rotation());
        assertTrue(patch.invert());
        assertTrue(patch.stroked());
        assertEquals(3, patch.vertexCount());
        assertEquals(List.of(new RuntimeAdminPolicy.IdentityIconPoint(0, 4),
                             new RuntimeAdminPolicy.IdentityIconPoint(4, 0),
                             new RuntimeAdminPolicy.IdentityIconPoint(0, 0)),
                patch.vertices());
        assertThrows(UnsupportedOperationException.class, () -> patch.vertices().clear());
        assertEquals(router,
                RuntimeAdminPolicy.identityIcon(sampleIdentityIcon("router", router, false))
                        .identity());
        String plainPayload = sampleIdentityIcon("service", service, false);
        var plain = RuntimeAdminPolicy.identityIcon(plainPayload);
        assertFalse(plain.stroke());
        assertEquals(0, plain.strokeColor());
        assertTrue(RuntimeAdminPolicy.identityIcon(payload).patches().get(8).stroked());

        String patchRow = "1,2,1,1,3,0:4,4:0,0:0";
        for (String bad : new String[] {null, "", payload.substring(0, payload.length() - 1),
                     payload.replace("icon.subject=service\n", ""),
                     payload.replace("icon.identity=" + service + "\n", ""),
                     payload.replace("icon.size=128\n", ""),
                     payload.replace("icon.foreground=123456\n", ""),
                     payload.replace("icon.background=ffffff\n", ""),
                     payload.replace("icon.stroke=1\n", ""),
                     payload.replace("icon.stroke=1\n", "icon.stroke=2\n"),
                     payload.replace("icon.stroke=1\n", "icon.stroke=0\n"),
                     payload.replace("icon.strokecolor=edcba9\n", ""),
                     payload.replace("icon.size=128\n", "icon.size=15\n"),
                     payload.replace("icon.size=128\n", "icon.size=513\n"),
                     payload.replace("icon.size=128\n", "icon.size=0128\n"),
                     payload.replace("icon.size=128\n", "icon.size=128 \n"),
                     payload.replace("icon.subject=service\n", "icon.subject=router\n"),
                     payload.replace("icon.subject=service\n", "icon.subject=bad\n"),
                     payload.replace(service, "A".repeat(52)),
                     payload.replace(service, "a".repeat(51) + "b"),
                     payload.replace(service, "a".repeat(51) + "1"),
                     payload.replace(service, "a".repeat(53)),
                     payload.replace("icon.foreground=123456\n", "icon.foreground=ABCDEF\n"),
                     payload.replace("icon.foreground=123456\n", "icon.foreground=12345\n"),
                     payload.replace("icon.foreground=123456\n", "icon.foreground=#12345\n"),
                     payload.replace("icon.foreground=123456\n", "icon.foreground=1234567\n"),
                     payload.replace("icon.background=ffffff\n", "icon.background=GGGGGG\n"),
                     payload.replace("icon.strokecolor=edcba9\n", "icon.strokecolor=edcba\n"),
                     payload.replace("icon.patch.0=", "icon.patch.9="),
                     payload.replace("icon.patch.0=", "icon.patch.00="),
                     payload.replace("icon.patch.8=", "icon.patch.09="),
                     payload.replace("icon.patch.8=" + patchRow + "\n", ""),
                     payload + "icon.patch.0=" + patchRow + "\n", payload + "unknown=1\n",
                     payload.replace("icon.subject=service\n",
                             "icon.subject=service\nicon.subject=service\n"),
                     payload.replace(patchRow, "1,2,1,1,3,0:4,4:0,5:0"),
                     payload.replace(patchRow, "1,2,1,1,3,0:4,4:0"),
                     payload.replace(patchRow, patchRow + ",0:0"),
                     payload.replace(patchRow, "1,2,1,1,2,0:4,4:0"),
                     payload.replace(patchRow, "1,2,1,1,8,0:4,4:0,0:0,1:1,2:2,3:3,4:4,0:0"),
                     payload.replace(patchRow, "16,2,1,1,3,0:4,4:0,0:0"),
                     payload.replace(patchRow, "1,4,1,1,3,0:4,4:0,0:0"),
                     payload.replace(patchRow, "1,2,2,1,3,0:4,4:0,0:0"),
                     payload.replace(patchRow, "1,2,1,0,3,0:4,4:0,0:0"),
                     payload.replace(patchRow, "1,2,1,1,3,0,4:4:0,0:0"),
                     payload.replace(patchRow, "1,2,1,1,3,00:4,4:0,0:0"),
                     payload.replace("\n", "\r\n"),
                     payload.replace("icon.subject=service\n", "icon.subject=service\r\n"),
                     payload.replace("icon.subject=service\n", "icon.subject=\u001b\n"),
                     payload.replace(
                             "icon.identity=" + service, "icon.identity=" + service + "\u202e"),
                     payload + "\n", "x".repeat(RuntimeAdminPolicy.IDENTITY_ICON_MAX_BYTES + 1)})
            assertNull(RuntimeAdminPolicy.identityIcon(bad));

        assertNull(RuntimeAdminPolicy.identityIcon(plainPayload.replace(
                "icon.stroke=0\n", "icon.stroke=0\nicon.strokecolor=000000\n")));
        assertNull(RuntimeAdminPolicy.identityIcon(
                plainPayload.replace("icon.stroke=0\n", "icon.stroke=1\n")));
        assertNull(
                RuntimeAdminPolicy.identityIcon(payload.replace("icon.strokecolor=edcba9\n", "")));
        assertNull(RuntimeAdminPolicy.identityIcon(payload.replace("icon.strokecolor=edcba9\n",
                "icon.strokecolor=edcba9\nicon.strokecolor=edcba9\n")));
    }

    private static String sybilHeader() {
        return "sybil.available=1\n"
                + "sybil.enabled=1\n"
                + "sybil.running=0\n"
                + "sybil.have-report=1\n"
                + "sybil.blocking=1\n"
                + "sybil.generation=7\n"
                + "sybil.last-run=1700000000000\n"
                + "sybil.entries=2\n"
                + "sybil.overthreshold=1\n"
                + "sybil.threshold=50.00\n"
                + "sybil.listed=2\n"
                + "sybil.truncated=0\n";
    }

    private static String repeat(char value, int count) {
        StringBuilder builder = new StringBuilder(count);
        for (int i = 0; i < count; ++i) {
            builder.append(value);
        }
        return builder.toString();
    }
}
