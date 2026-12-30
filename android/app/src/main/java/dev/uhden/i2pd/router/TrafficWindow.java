/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded chart projection of observed traffic rates.
 */
package dev.uhden.i2pd.router;

import java.util.Arrays;

/**
 * One chart's reusable working set. Every rolling range fits in sixty
 * points. The summary counts the original observations, so a partially
 * observed group never has the weight of a complete group.
 */
final class TrafficWindow {
    static final int POINTS = 60;

    enum Range {
        MINUTE(60), FIVE_MINUTES(300), FIFTEEN_MINUTES(900), HOUR(3600),
        SIX_HOURS(21600), DAY(86400);

        final int seconds;

        Range(int seconds) {
            this.seconds = seconds;
        }

        static Range restore(int seconds) {
            for (var range : values())
                if (range.seconds == seconds)
                    return range;
            return MINUTE;
        }
    }

    /** A floating-point sum avoids overflowing a long at high aggregate rates. */
    static final class Summary {
        int count;
        long peak = -1;
        private double sum;

        void add(long rate) {
            if (rate < 0)
                return;
            ++count;
            sum += rate;
            peak = Math.max(peak, rate);
        }

        void add(Summary other) {
            count += other.count;
            sum += other.sum;
            peak = Math.max(peak, other.peak);
        }

        long mean() {
            return count == 0 ? -1L : Math.round(sum / count);
        }

        void clear() {
            count = 0;
            sum = 0;
            peak = -1;
        }
    }

    static final class Series {
        final Summary observed = new Summary();
        final Summary point = new Summary();
        final long[] means = new long[POINTS];
        final boolean[] complete = new boolean[POINTS];

        void begin(int points, int previousSize) {
            observed.clear();
            if (points < previousSize) {
                Arrays.fill(means, points, previousSize, -1L);
                Arrays.fill(complete, points, previousSize, false);
            }
        }

        boolean finishPoint(int index, int expected) {
            long mean = point.mean();
            boolean full = point.count == expected;
            boolean changed = means[index] != mean || complete[index] != full;
            means[index] = mean;
            complete[index] = full;
            observed.add(point);
            point.clear();
            return changed;
        }
    }

    final Series down = new Series();
    final Series up = new Series();
    int size;
    boolean changed;

    void begin(int points) {
        changed = size != points;
        down.begin(points, size);
        up.begin(points, size);
        size = points;
    }

    void finishPoint(int index, int expected) {
        changed |= down.finishPoint(index, expected);
        changed |= up.finishPoint(index, expected);
    }

    long peak() {
        return Math.max(down.observed.peak, up.observed.peak);
    }

    void page(long[] received, long[] sent) {
        begin(Math.min(POINTS, Math.min(received.length, sent.length)));
        for (int i = 0; i < size; ++i) {
            down.point.add(received[i]);
            up.point.add(sent[i]);
            finishPoint(i, 1);
        }
    }
}
