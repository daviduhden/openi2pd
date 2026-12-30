/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterStatusParserTest.
 *
 * Pure-JVM tests for the native snapshot and log parsers: valid fields,
 * missing keys, malformed numbers, address caps and log framing. No JNI
 * call or emulator is required.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.List;

/*
 * Pure-JVM tests for the native snapshot and log parsers. They do not
 * call JNI and do not require an emulator.
 */
public class RouterStatusParserTest {
    @Test
    public void samplerRequiresContinuousReceipts() throws Exception {
        var watch = new SamplerWatch();
        var value = parse("progress.sequence=7");
        long receipt =
                RouterControlCodec.snapshot(RouterControlCodec.snapshot(value)).progressSequence();
        assertEquals(7L, receipt);
        for (long now = 0; now < 30000; now += 5000)
            assertEquals(false, watch.observe(now, receipt));
        assertEquals(true, watch.observe(30000, receipt));
        assertEquals(false, watch.observe(30001, 8));
        assertEquals(false, watch.observe(90000, 8));
        assertEquals(false, watch.observe(91000, 1));
        assertEquals(false, watch.observe(92000, 0));
        assertEquals(0L, parse("progress.sequence=9999999999999999999").progressSequence());
        assertEquals(0L, parse("").progressSequence());
    }

    private static RouterSnapshot parse(String text) {
        return RouterStatusParser.parseStatus(
                text, DaemonWrapper.State.startedOkay, ServiceStates.NONE, 0L, "", "ok");
    }

    @Test
    public void chartPeriodUsesIntegerSecondsForAllLocales() {
        int[] seconds = {0, 60, 300, 3600, 21600, 86400};
        for (int i = 0; i < seconds.length; ++i) {
            int value = RouterSnapshot.intervalSeconds(i);
            assertEquals(seconds[i], value);
            assertEquals(
                    Integer.toString(value), String.format(java.util.Locale.ROOT, "%1$d", value));
        }
    }

    @Test
    public void exhaustedPeerTestRoundsSurviveBinderEncoding() throws java.io.IOException {
        String counts = "0/18446744073709551615";
        var snapshot = parse("metric.6=" + counts);
        var decoded = RouterControlCodec.snapshot(RouterControlCodec.snapshot(snapshot));
        assertEquals(counts, decoded.metrics().get(10));
        assertEquals(-1L, decoded.rates(0, 0)[0]);
        assertEquals("-", parse("").metrics().get(10));
        var extra = parse("latency.0=1/2/3/4/5/6\nlatency.1=0/0/0/1/5/8\nssu2.closed=1/2/3/4/"
                + "5\nconnectivity=10/1");
        assertEquals("1/2/3/4/5/6", extra.metrics().get(15));
        assertEquals("0/0/0/1/5/8", extra.metrics().get(16));
        assertEquals("1/2/3/4/5", extra.metrics().get(17));
        assertEquals("10/1", extra.metrics().get(18));
        var choices =
                parse("selection.0=1/2/3/4/5/6/7/8\nselection.1=1/2\nselection.2=9/0/1/2/3/4/5/6");
        assertEquals("1/2/3/4/5/6/7/8", choices.metrics().get(19));
        assertEquals("-", choices.metrics().get(20));
        assertEquals("9/0/1/2/3/4/5/6", choices.metrics().get(21));
        assertTrue(parse("diversity.trend=0/4/3/10/6/3").concentrationRising());
        assertFalse(parse("diversity.trend=0/4/3/10/5/3").concentrationRising());
        assertFalse(parse("diversity.trend=1/6/3/0/7/3").concentrationRising());
        assertEquals("", parse("diversity.trend=1/2/3/11/1/2").diversityTrend());
    }

    @Test
    public void limitsOperationalSnapshot() {
        RouterSnapshot status = parse("queue.stalled=5\nqueue.0=1/10/4\nmetric.1=untrusted");
        assertEquals(5, status.stalled());
        assertEquals("1/10/4", status.metrics().get(0));
        assertEquals("-", status.metrics().get(5));
        assertEquals(0, parse("queue.stalled=16").stalled());
        assertEquals("", parse("hybrid=unknown").hybrid());
        assertEquals("CPCDDD+M-+.-", parse("hybrid=CPCDDD+M-+.-").hybrid());
        assertEquals(0, parse("progress.stalled=128").unresponsive());
        assertEquals(2, parse("memory.pressure=2").memoryPressure());
        String events = "9/1/17/IPv4/2/3,10/2/15/START/0/1";
        assertEquals(2, RouterStatusParser.parseEvents(parse("events=" + events).events()).size());
        assertEquals(0, RouterStatusParser.parseEvents(events.replace("START", "other")).size());
        assertEquals(0, RouterStatusParser.parseEvents(events.replace("10/", "11/")).size());
        assertEquals(9L, RouterStatusParser.parseEvents(events, 0, "ipv4@17").get(0).sequence());
        assertEquals(0, RouterStatusParser.parseEvents(events, 9, "@16").size());
        assertEquals(0, RouterStatusParser.parseEvents(events, 0, "start@bad").size());
        assertEquals(0,
                RouterStatusParser.parseEvents(events.replace("10/", "11/"), 0, "ipv4@0").size());
        assertEquals(0, parse("memory.pressure=4").memoryPressure());
    }

    @Test
    public void distinguishesListenerPolicyFromMissingMeasurements() {
        RouterSnapshot snapshot = parse("metric.3=1/1/0/18446744073709551615\nmetric.4=0/1/1/0");
        assertEquals(new RouterSnapshot.Listener(true, true, false, "18446744073709551615"),
                snapshot.listener(true));
        assertEquals(new RouterSnapshot.Listener(false, true, true, "0"), snapshot.listener(false));
        assertEquals(new RouterSnapshot.Listener(false, false, false, "0"),
                parse("metric.3=0/0/0/0").listener(true));
        for (String invalid : new String[] {"", "0/0/1/0", "0/1/1/1", "1/2/0/0", "1/0/0/00",
                     "1/1/1/18446744073709551616", "1/1/1/1/1"}) {
            org.junit.Assert.assertNull(parse("metric.4=" + invalid).listener(false));
        }
    }

    @Test
    public void preservesMissingRateWindows() throws java.io.IOException {
        String row = "-,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14";
        RouterSnapshot snapshot = parse("rates1=" + row + "|" + row + "|" + row);
        assertEquals(-1L, snapshot.rates(0, 0)[0]);
        assertEquals(0L, snapshot.rates(0, 0)[1]);
        assertEquals(14L, snapshot.rates(0, 1)[15]);
        assertEquals(-1L, snapshot.rates(0, 3)[15]);
        var six = parse("rates1=" + String.join("|", row, row, row, row, row, row));
        var restored = RouterControlCodec.snapshot(RouterControlCodec.snapshot(six));
        assertEquals(-1L, restored.rates(0, 3)[0]);
        assertEquals(0L, restored.rates(0, 4)[1]);
        assertEquals(14L, restored.rates(0, 5)[15]);
        assertEquals(-1L, snapshot.rates(2, 1)[15]);
        var partial = parse("rates2=" + row + "|" + row + "|" + row);
        var decoded = RouterControlCodec.snapshot(RouterControlCodec.snapshot(partial));
        assertEquals(-1L, decoded.rates(0, 1)[15]);
        assertEquals(-1L, decoded.rates(1, 0)[0]);
        assertEquals(0L, decoded.rates(1, 0)[1]);
        assertEquals(14L, decoded.rates(1, 1)[15]);
        assertEquals(-1L, decoded.rates(2, 1)[15]);
        assertEquals(3, decoded.ratePages().size());
        var rates = String.join("|", row, row, row);
        var history = parse("rates4=" + rates + "\nrates5=" + rates);
        var archive = RouterControlCodec.snapshot(RouterControlCodec.snapshot(history));
        assertEquals(5, archive.ratePages().size());
        assertEquals(-1L, archive.rates(3, 0)[0]);
        assertEquals(14L, archive.rates(4, 2)[15]);
        assertEquals(-1L, archive.rates(4, 3)[15]);
        assertEquals(3, parse("rates4=" + rates).ratePages().size());
    }

    @Test
    public void parsesValidSnapshot() {
        RouterSnapshot snapshot =
                parse(String.join("\n", "status=OK", "statusCode=0", "error=none", "uptime=3600",
                        "online=1", "ntcp2=1", "ssu2=0", "peers=12", "routers=250", "inbound=1",
                        "outbound=2", "transit=3", "reseeding=0", "inRate=1024", "outRate=2048",
                        "inRate15=1000", "outRate15=2000", "totalIn=100000", "totalOut=90000",
                        "totalTransit=5000", "ipv4=NTCP2|192.0.2.1|1234|1;SSU2|192.0.2.1|1234|0",
                        "ipv6=NTCP2|[2001:db8::1]|1234|1", "unknown=future"));

        assertEquals(DaemonWrapper.State.startedOkay, snapshot.state());
        assertEquals("OK", snapshot.routerStatus());
        assertEquals(3600L, snapshot.uptimeSeconds());
        assertEquals(12, snapshot.peers());
        assertEquals(250, snapshot.routers());
        assertEquals(1, snapshot.inboundTunnels());
        assertEquals(2, snapshot.outboundTunnels());
        assertEquals(3, snapshot.transitTunnels());
        assertTrue(snapshot.online());
        assertTrue(snapshot.ntcp2());
        assertFalse(snapshot.ssu2());
        assertEquals("", snapshot.routerError());
        assertEquals(3, snapshot.addresses().size());
        assertEquals("2001:db8::1", snapshot.addresses().get(2).host());
        assertTrue(snapshot.addresses().get(2).published());
    }

    @Test
    public void malformedSnapshotIsBoundedAndSafe() {
        RouterSnapshot snapshot = parse(String.join("\n", "status=Error", "statusCode=-1",
                "error=snapshot-failed", "online=0", "uptime=-5", "peers=999999999999999999999",
                "ipv4=broken", "ipv6=SSU2|example.com|0|0"));

        assertEquals("Error", snapshot.routerStatus());
        assertEquals(-1L, snapshot.uptimeSeconds());
        assertEquals(0, snapshot.peers());
        assertEquals(0, snapshot.addresses().size());
        assertFalse(snapshot.online());
    }

    @Test
    public void missingStatusCodeIsNotReportedAsObserved() {
        RouterSnapshot snapshot = parse(String.join("\n", "status=OK", "online=1", "uptime=1"));

        assertEquals(-1, snapshot.routerStatusCode());
        assertFalse(snapshot.hasStatus());
        assertFalse(snapshot.hasLiveMetrics());
        for (String invalid : new String[] {
                     "-4294967296", "2147483648", "4294967296", "-0", "+0", "00", "０"}) {
            var malformed = parse("status=OK\nstatusCode=" + invalid);
            assertEquals(-1, malformed.routerStatusCode());
            assertFalse(malformed.hasLiveMetrics());
            assertFalse(malformed.online());
        }
    }

    @Test
    public void missingMeasurementsStayDistinctFromZeroAcrossBinder() throws java.io.IOException {
        var partial = parse("status=OK\nstatusCode=0\ninRate15=0\noutRate=9\ntotalTransit=0");
        var decoded = RouterControlCodec.snapshot(RouterControlCodec.snapshot(partial));
        assertTrue(decoded.hasLiveMetrics());
        assertEquals(-1L, decoded.uptimeSeconds());
        assertEquals(0L, decoded.inRate15());
        assertEquals(-1L, decoded.outRate15());
        assertEquals(-1L, decoded.inRate());
        assertEquals(9L, decoded.outRate());
        assertEquals(-1L, decoded.totalReceived());
        assertEquals(-1L, decoded.totalSent());
        assertEquals(0L, decoded.totalTransit());
        assertEquals(Long.MAX_VALUE, parse("inRate15=9223372036854775807").inRate15());
        for (String invalid : new String[] {
                     "", "-0", "+0", "00", "-42", "1.5", "9223372036854775808", "０"}) {
            var sample = parse("uptime=" + invalid + "\ninRate15=" + invalid
                    + "\ntotalIn=" + invalid);
            assertEquals(-1L, sample.uptimeSeconds());
            assertEquals(-1L, sample.inRate15());
            assertEquals(-1L, sample.totalReceived());
        }
        String row = "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,+0";
        assertEquals(-1L, parse("rates1=" + String.join("|", row, row, row)).rates(0, 0)[15]);
    }

    @Test
    public void parsesBoundedLogRecords() {
        List<LogEntry> logs = RouterStatusParser.parseLogs("10|1700000000|2|error text|with pipe\n"
                        + "9|1699999999|4|older\n"
                        + "11|1700000001|5|debug\n"
                        + "broken\n"
                        + "12|1700000002|9|future-level",
                9);

        assertEquals(3, logs.size());
        assertEquals(10L, logs.get(0).sequence());
        assertEquals("error", logs.get(0).level());
        assertEquals("error text|with pipe", logs.get(0).message());
        assertEquals("debug", logs.get(1).level());
        assertEquals("9", logs.get(2).level());
    }

    @Test
    public void rejectsOversizedRawInput() {
        String huge = "status="
                + "x".repeat(129 * 1024);
        RouterSnapshot snapshot = parse(huge);
        assertEquals("Unknown", snapshot.routerStatus());
        assertEquals(0, snapshot.peers());
        assertTrue(RouterStatusParser.parseLogs(huge, 0).isEmpty());
    }

    @Test
    public void duplicateKeysUseTheLastValueAndIgnoreMalformedLines() {
        RouterSnapshot snapshot =
                parse(String.join("\n", "peers=1", "peers=7", "  status = Firewalled  ",
                        "not a key value line", "=orphan", "routers=not-a-number", "outbound=-4"));

        assertEquals(7, snapshot.peers());
        assertEquals("Firewalled", snapshot.routerStatus());
        assertEquals(0, snapshot.routers());
        assertEquals(0, snapshot.outboundTunnels());
    }

    @Test
    public void numericLogLevelsMapToTheDocumentedNames() {
        List<LogEntry> logs = RouterStatusParser.parseLogs("1|10|0|none\n"
                        + "2|11|1|critical\n"
                        + "3|12|2|error\n"
                        + "4|13|3|warning\n"
                        + "5|14|4|information\n"
                        + "6|15|5|debug\n"
                        + "7|16|unknown|future",
                0);

        assertEquals("none", logs.get(0).level());
        assertEquals("error", logs.get(1).level());
        assertEquals("error", logs.get(2).level());
        assertEquals("warn", logs.get(3).level());
        assertEquals("info", logs.get(4).level());
        assertEquals("debug", logs.get(5).level());
        assertEquals("unknown", logs.get(6).level());
        assertEquals(10L, logs.get(0).timestampSeconds());
    }

    @Test
    public void parsesBoundedClockDiagnostics() throws java.io.IOException {
        RouterSnapshot snapshot =
                parse(String.join("\n", "clock.synchronized=1", "clock.applied_ms=-1500",
                        "clock.target_ms=2500", "clock.consensus=1", "clock.consensus_age_s=60"));
        assertEquals(new RouterSnapshot.ClockInfo(true, true, -1500L, 2500L, true, 60L),
                snapshot.clock());
        assertEquals(RouterSnapshot.ClockInfo.UNKNOWN, parse("").clock());
        assertEquals(RouterSnapshot.ClockInfo.UNKNOWN,
                parse("clock.synchronized=1\nclock.applied_ms=bad\nclock.target_ms=0\n").clock());
        assertEquals(RouterSnapshot.ClockInfo.UNKNOWN,
                parse("clock.synchronized=true\nclock.applied_ms=0\nclock.target_ms=0\n").clock());
        assertEquals(new RouterSnapshot.ClockInfo(true, false, 0L, 0L, false, 0L),
                parse("clock.synchronized=0\nclock.applied_ms=99\nclock.target_ms=-99\n").clock());
        assertEquals(new RouterSnapshot.ClockInfo(true, true, 0L, 0L, false, 0L),
                parse("clock.synchronized=1\nclock.applied_ms=0\nclock.target_ms=0\nclock."
                        + "consensus=1\nclock.consensus_age_s=bad")
                        .clock());
        assertEquals(
                new RouterSnapshot.ClockInfo(true, true, -259200000L, 259200000L, true, 345600L),
                parse("clock.synchronized=1\nclock.applied_ms=-999999999999999999999999\n"
                        + "clock.target_ms=999999999999999999999999\n"
                        + "clock.consensus=1\nclock.consensus_age_s=999999999999999999999999")
                        .clock());

        var decoded = RouterControlCodec.snapshot(
                RouterControlCodec.snapshot(parse("clock.synchronized=1\nclock.applied_ms=-5\n"
                        + "clock.target_ms=7\nclock.consensus=1\nclock.consensus_age_s=9")));
        assertEquals(new RouterSnapshot.ClockInfo(true, true, -5L, 7L, true, 9L), decoded.clock());
        assertEquals(RouterSnapshot.METRIC_ROWS, decoded.metrics().size());
        assertEquals(RouterSnapshot.ClockInfo.UNKNOWN, parse("").clock());
        assertEquals(RouterSnapshot.METRIC_ROWS, parse("").metrics().size());
        assertEquals(
                new RouterSnapshot.ClockInfo(true, true, -259200000L, 259200000L, true, 345600L),
                new RouterSnapshot.ClockInfo(
                        true, true, Long.MIN_VALUE, Long.MAX_VALUE, true, Long.MAX_VALUE));
        assertEquals(new RouterSnapshot.ClockInfo(false, false, 0L, 0L, false, 0L),
                new RouterSnapshot.ClockInfo(false, true, 5L, -5L, true, 9L));
    }

    @Test
    public void addressesAreBoundedAndUnbracketed() {
        StringBuilder ipv4 = new StringBuilder();
        for (int i = 0; i < 64; i++) {
            if (i > 0) {
                ipv4.append(';');
            }
            ipv4.append("NTCP2|192.0.2.").append(i % 250 + 1).append("|1234|1");
        }
        RouterSnapshot snapshot = parse("ipv4=" + ipv4);

        assertEquals(32, snapshot.addresses().size());
        assertEquals("192.0.2.1", snapshot.addresses().get(0).host());
        assertTrue(RouterStatusParser.parseLogs(null, 0).isEmpty());
    }
}
