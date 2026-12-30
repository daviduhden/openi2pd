/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded live traffic history regressions.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.Collections;

/** Synthetic aggregate snapshots exercise the window without a service. */
public final class LiveTrafficHistoryTest {
    private static RouterSnapshot measured(long uptime, long down, long up) {
        return measured(uptime, down, up, 0L, 0L);
    }

    private static RouterSnapshot measured(
            long uptime, long down, long up, long received, long sent) {
        return new RouterSnapshot(DaemonWrapper.State.startedOkay, true, true, "OK", 0, "",
                uptime, 0, 0, 0, 0, 0, false, false, false, 40L, 50L, down, up, received, sent, 0L,
                Collections.emptyList(), ServiceStates.NONE, 0L, "", "");
    }

    @Test
    public void repeatedDeliveryCannotFillMissingSecondsWithTraffic() {
        var history = new LiveTrafficHistory();
        history.record(measured(0, 0, 11));
        history.record(measured(0, 20, 33));
        history.record(measured(3, 10, 0));
        assertEquals(4, history.size());
        assertEquals(0, history.rateAt(0, true));
        assertEquals(11, history.rateAt(0, false));
        for (int i = 1; i < 3; ++i) {
            assertEquals(-1, history.rateAt(i, true));
            assertEquals(-1, history.rateAt(i, false));
        }
        assertEquals(10, history.rateAt(3, true));
        assertEquals(0, history.rateAt(3, false));
    }

    @Test
    public void windowEvictsOldSamplesAndKeepsBothSeriesAligned() {
        var history = new LiveTrafficHistory();
        int capacity = LiveTrafficHistory.CAPACITY;
        for (int i = 1; i <= capacity + 9; ++i)
            history.record(measured(i, i, 2L * i));
        assertEquals(capacity, history.size());
        assertEquals(10, history.rateAt(0, true));

        // The last minute is deliberately misaligned with the block boundary.
        var window = new TrafficWindow();
        int end = capacity + 9;
        for (var range : TrafficWindow.Range.values()) {
            history.project(range, window);
            int step = range.seconds / TrafficWindow.POINTS;
            int first = end - range.seconds + 1;
            assertEquals(60, window.size);
            assertEquals(range.seconds, window.down.observed.count);
            assertEquals(range.seconds, window.up.observed.count);
            assertEquals(first + range.seconds / 2, window.down.observed.mean());
            assertEquals(first + end, window.up.observed.mean());
            assertEquals(end, window.down.observed.peak);
            assertEquals(2L * end, window.up.observed.peak);
            for (int i = 0; i < window.size; ++i) {
                assertTrue(window.down.complete[i]);
                assertTrue(window.up.complete[i]);
                assertEquals(first + i * step + step / 2, window.down.means[i]);
                assertEquals(2L * (first + i * step) + step - 1, window.up.means[i]);
            }
            history.project(range, window);
            assertFalse(window.changed);
        }

        history.record(measured(capacity + 12, 31, 32));
        assertEquals(capacity, history.size());
        assertEquals(13, history.rateAt(0, true));
        assertEquals(26, history.rateAt(0, false));
        assertEquals(-1, history.rateAt(capacity - 3, true));
        assertEquals(-1, history.rateAt(capacity - 2, false));
        assertEquals(32, history.rateAt(capacity - 1, false));
        history.project(TrafficWindow.Range.DAY, window);
        assertEquals(capacity - 2, window.down.observed.count);
        assertTrue(window.down.complete[0]);
        assertFalse(window.up.complete[59]);
    }

    @Test
    public void summariesWeighActualObservationsAndKeepRealZeros() {
        var history = new LiveTrafficHistory();
        history.record(measured(58, 60, -1));
        history.record(measured(63, 0, 0));
        history.record(measured(64, 0, 6));
        history.record(measured(65, -1, 0));
        history.record(measured(66, 0, 0));
        history.record(measured(67, 0, 0));
        var window = new TrafficWindow();
        history.project(TrafficWindow.Range.FIVE_MINUTES, window);
        assertEquals(-1, window.down.means[57]);
        assertEquals(60, window.down.means[58]);
        assertFalse(window.down.complete[58]);
        assertEquals(-1, window.up.means[58]);
        assertEquals(0, window.down.means[59]);
        assertFalse(window.down.complete[59]);
        assertEquals(1, window.up.means[59]);
        assertTrue(window.up.complete[59]);
        assertEquals(5, window.down.observed.count);
        assertEquals(12, window.down.observed.mean());
        assertEquals(60, window.down.observed.peak);
        assertEquals(5, window.up.observed.count);
        assertEquals(6, window.up.observed.peak);
    }

    @Test
    public void absentCountersAndBoundedObservationBreaksRetireTheRightSession() {
        var history = new LiveTrafficHistory();
        var window = new TrafficWindow();
        history.record(measured(1, 4, 8, 200, 300));
        long session = history.generation();
        history.record(measured(120, -1, 0, -1, -1));
        assertEquals(session, history.generation());
        history.project(TrafficWindow.Range.HOUR, window);
        assertEquals(1, window.down.observed.count);
        assertEquals(2, window.up.observed.count);
        assertEquals(-1, history.rateAt(75, true));
        history.record(measured(121, 3, 10, 199, 300));
        assertEquals(session + 1, history.generation());
        history.record(measured(241, 2, 1));
        assertEquals(session + 2, history.generation());
        history.record(measured(-1, 9, 12));
        history.project(TrafficWindow.Range.DAY, window);
        assertEquals(0, window.size);
        assertEquals(-1, window.peak());
        assertEquals(-1, window.down.observed.mean());
    }

    @Test
    public void periodPagesCannotPopulateLiveHistoryOrOverflowTheSummary() {
        var window = new TrafficWindow();
        window.page(new long[] {Long.MAX_VALUE, -1, Long.MAX_VALUE}, new long[] {-1, 0, 0});
        assertEquals(3, window.size);
        assertEquals(Long.MAX_VALUE, window.down.observed.mean());
        assertEquals(Long.MAX_VALUE, window.peak());
        assertEquals(2, window.up.observed.count);
        assertEquals(0, window.up.observed.mean());
        var history = new LiveTrafficHistory();
        history.record(measured(Long.MAX_VALUE, -1, 3));
        history.project(TrafficWindow.Range.DAY, window);
        assertEquals(1, history.size());
        assertEquals(0, window.down.observed.count);
        assertEquals(-1, window.down.observed.mean());
        assertEquals(3, window.peak());
        assertEquals(3, window.up.means[59]);
    }

    @Test
    public void restorationAcceptsOnlyTheSixRollingRanges() {
        assertEquals(TrafficWindow.Range.MINUTE, TrafficWindow.Range.restore(-1));
        assertEquals(TrafficWindow.Range.MINUTE, TrafficWindow.Range.restore(120));
        assertEquals(TrafficWindow.Range.MINUTE, TrafficWindow.Range.restore(Integer.MAX_VALUE));
        int[] seconds = {60, 300, 900, 3600, 21600, 86400};
        assertEquals(seconds.length, TrafficWindow.Range.values().length);
        for (int value : seconds)
            assertEquals(value, TrafficWindow.Range.restore(value).seconds);
    }

    @Test
    public void retiredOrUnobservedSessionsNeverShareAPoint() {
        var history = new LiveTrafficHistory();
        history.record(measured(54, 7, 8));
        history.record(measured(3, 9, 10));
        assertEquals(1, history.size());
        assertEquals(9, history.rateAt(0, true));
        history.record(RouterSnapshot.empty(DaemonWrapper.State.startedOkay, "", "", 0L));
        assertEquals(0, history.size());
        history.record(measured(4, 2, 1));
        history.record(null);
        assertEquals(0, history.size());
        history.record(measured(5, 1, 2));
        history.reset();
        history.record(measured(5, 8, 7));
        assertEquals(1, history.size());
        assertEquals(8, history.rateAt(0, true));
    }

    @Test
    public void gapsLargerThanTheWindowNeverAllocateByUptime() {
        var history = new LiveTrafficHistory();
        history.record(measured(1, 1, 1));
        history.record(measured(LiveTrafficHistory.CAPACITY + 1, 2, 2));
        assertEquals(1, history.size());
        history.record(measured(Long.MAX_VALUE, 3, 3));
        assertEquals(1, history.size());
        assertEquals(3, history.rateAt(0, true));
        history.record(measured(0, 4, 4));
        assertEquals(1, history.size());
        assertEquals(4, history.rateAt(0, false));
    }

    @Test
    public void counterRollbackRetiresHistoryEvenAtTheSameUptime() {
        var history = new LiveTrafficHistory();
        history.record(measured(1, 2, 3, 10, 4));
        long session = history.generation();
        history.record(measured(2, 3, 4, 12, 6));
        assertEquals(session, history.generation());
        history.record(measured(2, 7, 8, 1, 8));
        assertEquals(session + 1, history.generation());
        assertEquals(1, history.size());
        assertEquals(7, history.rateAt(0, true));
        history.record(measured(3, 9, 10, 2, 1));
        assertEquals(session + 2, history.generation());
        assertEquals(1, history.size());
        assertEquals(10, history.rateAt(0, false));
    }
}
