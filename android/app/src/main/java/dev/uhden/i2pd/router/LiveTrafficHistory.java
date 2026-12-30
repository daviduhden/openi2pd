/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: activity-scoped traffic samples.
 */
package dev.uhden.i2pd.router;

import androidx.annotation.Nullable;
import androidx.lifecycle.ViewModel;

import java.util.Arrays;

/**
 * Holds one day of observed aggregate rates on the main thread.
 * The activity feeds the existing foreground snapshot stream. The chart
 * screens can also submit the current snapshot before initial rendering.
 * Repeated uptime values never create extra points.
 *
 * <p>Each index represents one second of router uptime. A negative rate
 * marks an unobserved second. Missing status or uptime, a retired
 * connection, a counter rollback or a two-minute observation break
 * retires the session. Only aggregate live rates survive rotation.
 * Archived pages and saved instance state never supply samples.</p>
 *
 * <p>Minute blocks are allocated as observations arrive. Full blocks
 * have cached summaries so the longest chart never walks 86,400
 * samples per refresh. The two boundary blocks may both be partial.</p>
 */
public final class LiveTrafficHistory extends ViewModel {
    static final int SESSION_GAP_SECONDS = 120;
    static final int CAPACITY = TrafficWindow.Range.DAY.seconds;
    private static final int MINUTE = 60;
    private final Block[] blocks = new Block[CAPACITY / MINUTE + 1];
    private int size;
    private long lastUptime = -1;
    private long lastReceived;
    private long lastSent;
    private long generation;

    private static final class Block {
        final long minute;
        final long[] received = new long[MINUTE];
        final long[] sent = new long[MINUTE];
        final TrafficWindow.Summary down = new TrafficWindow.Summary();
        final TrafficWindow.Summary up = new TrafficWindow.Summary();

        Block(long minute) {
            this.minute = minute;
            Arrays.fill(received, -1L);
            Arrays.fill(sent, -1L);
        }

        void record(int second, long download, long upload) {
            received[second] = download;
            sent[second] = upload;
            down.add(download);
            up.add(upload);
        }

        void expirePrefix(int limit) {
            Arrays.fill(received, 0, limit, -1L);
            Arrays.fill(sent, 0, limit, -1L);
            // Only a partial suffix of this minute can still be displayed.
            down.clear();
            up.clear();
        }

        void collect(TrafficWindow window, int offset, int count) {
            if (count == MINUTE) {
                window.down.point.add(down);
                window.up.point.add(up);
                return;
            }
            for (int i = offset; i < offset + count; ++i) {
                window.down.point.add(received[i]);
                window.up.point.add(sent[i]);
            }
        }
    }

    void record(@Nullable RouterSnapshot snapshot) {
        if (snapshot == null || !snapshot.hasLiveMetrics() || snapshot.uptimeSeconds() < 0) {
            reset();
            return;
        }
        long uptime = snapshot.uptimeSeconds();
        // A restart while the UI was hidden may already have reached the
        // old uptime when observation resumes. Lifetime counters can still
        // identify a new session before we deduplicate that second.
        if (uptime < lastUptime
                || (snapshot.totalReceived() >= 0 && snapshot.totalReceived() < lastReceived)
                || (snapshot.totalSent() >= 0 && snapshot.totalSent() < lastSent)
                || (lastUptime >= 0 && uptime - lastUptime >= SESSION_GAP_SECONDS))
            reset();
        if (snapshot.totalReceived() >= 0)
            lastReceived = snapshot.totalReceived();
        if (snapshot.totalSent() >= 0)
            lastSent = snapshot.totalSent();
        if (uptime == lastUptime)
            return;
        int elapsed = size == 0 ? 1 : (int) (uptime - lastUptime);
        if (size + elapsed > CAPACITY)
            expire(size + elapsed - CAPACITY);
        long minute = uptime / MINUTE;
        if (lastUptime >= 0) {
            for (long skipped = lastUptime / MINUTE + 1; skipped < minute; ++skipped)
                blocks[index(skipped)] = null;
        }
        int index = index(minute);
        if (blocks[index] == null || blocks[index].minute != minute)
            blocks[index] = new Block(minute);
        blocks[index].record((int) (uptime % MINUTE), snapshot.inRate15(), snapshot.outRate15());
        size = Math.min(size + elapsed, CAPACITY);
        lastUptime = uptime;
    }

    /** Retire the exact expired seconds even when a day straddles two partial blocks. */
    private void expire(int seconds) {
        long start = lastUptime - size + 1;
        while (seconds > 0) {
            long minute = start / MINUTE;
            int offset = (int) (start % MINUTE);
            int count = Math.min(seconds, MINUTE - offset);
            int index = index(minute);
            var block = blocks[index];
            if (block != null && block.minute == minute) {
                if (offset + count == MINUTE)
                    blocks[index] = null;
                else
                    block.expirePrefix(offset + count);
            }
            start += count;
            seconds -= count;
        }
    }

    void reset() {
        if (size == 0)
            return;
        Arrays.fill(blocks, null);
        size = 0;
        lastUptime = -1;
        lastReceived = lastSent = 0L;
        ++generation;
    }

    private int index(long minute) {
        return (int) (minute % blocks.length);
    }

    /** Project the exact trailing range, preserving partial points and unobserved seconds. */
    void project(TrafficWindow.Range range, TrafficWindow window) {
        window.begin(size == 0 ? 0 : TrafficWindow.POINTS);
        int width = range.seconds / TrafficWindow.POINTS;
        for (int i = 0; i < window.size; ++i) {
            long end = lastUptime - (window.size - 1 - i) * width;
            int remaining = (int) Math.max(0L, Math.min(width, end - (lastUptime - size)));
            while (remaining > 0) {
                long start = end - remaining + 1;
                long minute = start / MINUTE;
                int offset = (int) (start % MINUTE);
                int count = Math.min(remaining, MINUTE - offset);
                var block = blocks[index(minute)];
                if (block != null && block.minute == minute)
                    block.collect(window, offset, count);
                remaining -= count;
            }
            window.finishPoint(i, width);
        }
    }

    int size() {
        return size;
    }

    long generation() {
        return generation;
    }

    long rateAt(int index, boolean download) {
        if (index < 0 || index >= size)
            throw new IndexOutOfBoundsException();
        long uptime = lastUptime - (size - 1 - index);
        long minute = uptime / MINUTE;
        var block = blocks[index(minute)];
        return block == null || block.minute != minute ? -1L
                : (download ? block.received : block.sent)[(int) (uptime % MINUTE)];
    }
}
