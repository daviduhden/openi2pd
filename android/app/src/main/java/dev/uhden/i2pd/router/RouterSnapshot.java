/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterSnapshot.
 *
 * Immutable record of everything the UI may display: daemon state,
 * parsed status, counters, addresses, client-service flags and error
 * text. The compact constructor bounds counters and copies the address
 * list, while {@link #hasStatus()} lets screens distinguish observed
 * metrics from zero-initialised defaults.
 *
 */

package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Immutable, presentation-safe view of the router.
 *
 * <p>The service publishes this object to the UI on the main thread. It
 * holds counters and status strings rather than native handles or
 * sockets. The diagnostic strings can include exception details;
 * consumers must not assume they have been redacted.</p>
 *
 * <p>The compact constructor is the only place that normalises a
 * snapshot. Missing uptime, rates and byte totals use {@code -1} in
 * the existing signed Binder fields. Other counters are clamped to zero, {@code null}
 * state/services fall back to {@code uninitialized}/{@code
 * ServiceStates.NONE} and the address list is copied into an
 * unmodifiable list, so a publisher that keeps mutating its own list
 * cannot change an already published snapshot. A record is immutable
 * but not deep: {@link AddressInfo} and {@link ServiceStates} must stay
 * immutable for that guarantee to hold.</p>
 *
 * <p>{@code routerStatusCode} is the discriminator for observed state:
 * only a recognised status with a non-negative code makes the counters
 * meaningful.</p>
 */
public record RouterSnapshot(DaemonWrapper.State state, boolean nativeStarted, boolean online,
        String routerStatus, int routerStatusCode, String routerError, long uptimeSeconds,
        int peers, int routers, int inboundTunnels, int outboundTunnels, int transitTunnels,
        boolean reseeding, boolean ntcp2, boolean ssu2, long inRate, long outRate, long inRate15,
        long outRate15, long totalReceived, long totalSent, long totalTransit,
        List<AddressInfo> addresses, ServiceStates services, long graceRemainingMillis,
        String errorText, String startResult, List<String> ratePages, List<String> metrics,
        int stalled, String hybrid, int unresponsive, int memoryPressure,
        boolean concentrationWarning, String events, String reachability,
        DaemonWrapper.DataDirStatus dataDirStatus, String dataDirPath) {
    /** Legacy fixed diagnostics before the clock rows were appended. */
    static final int BASE_METRIC_ROWS = 24;

    /** Fixed-size local diagnostics, in RouterStatusParser order. */
    static final int METRIC_ROWS = BASE_METRIC_ROWS + 5;

    /** Three-day offset bound shared with ProtocolClock. */
    static final long CLOCK_MAX_OFFSET_MS = 259_200_000L;

    /** Four-day consensus age saturation bound. */
    static final long CLOCK_MAX_CONSENSUS_AGE_SECONDS = 345_600L;

    /**
     * Bounded read-only clock diagnostics decoded from fixed metric rows.
     * Unknown or malformed rows never report a synchronized clock. These
     * values are presentation-only; routing authority is not derived from
     * them.
     */
    public record ClockInfo(boolean valid, boolean synchronizedClock, long appliedMs, long targetMs,
            boolean consensus, long consensusAgeSeconds) {
        static final ClockInfo UNKNOWN = new ClockInfo(false, false, 0L, 0L, false, 0L);

        public ClockInfo {
            if (!valid) {
                synchronizedClock = false;
                consensus = false;
            }
            if (!synchronizedClock) {
                appliedMs = 0L;
                targetMs = 0L;
                consensus = false;
            }
            appliedMs = Math.max(-CLOCK_MAX_OFFSET_MS, Math.min(CLOCK_MAX_OFFSET_MS, appliedMs));
            targetMs = Math.max(-CLOCK_MAX_OFFSET_MS, Math.min(CLOCK_MAX_OFFSET_MS, targetMs));
            if (!consensus)
                consensusAgeSeconds = 0L;
            else {
                consensusAgeSeconds = Math.max(
                        0L, Math.min(CLOCK_MAX_CONSENSUS_AGE_SECONDS, consensusAgeSeconds));
            }
        }
    }

    /** Parse a bounded signed offset row or return null. */
    private static Long clockOffset(String value) {
        if (value == null || !value.matches("-?(0|[1-9][0-9]{0,9})") || "-0".equals(value)) {
            return null;
        }
        try {
            long parsed = Long.parseLong(value);
            if (parsed < -CLOCK_MAX_OFFSET_MS || parsed > CLOCK_MAX_OFFSET_MS)
                return null;
            return parsed;
        } catch (NumberFormatException unavailable) {
            return null;
        }
    }

    /** Parse a bounded unsigned consensus age row or return null. */
    private static Long clockAge(String value) {
        if (value == null || !value.matches("0|[1-9][0-9]{0,8}"))
            return null;
        try {
            long parsed = Long.parseLong(value);
            return parsed <= CLOCK_MAX_CONSENSUS_AGE_SECONDS ? parsed : null;
        } catch (NumberFormatException unavailable) {
            return null;
        }
    }

    /**
     * Read the clock diagnostic rows. Missing, legacy or malformed rows
     * degrade to {@link ClockInfo#UNKNOWN}; a valid synchronized report
     * carries clamped offsets and an optional consensus age.
     */
    public ClockInfo clock() {
        if (metrics.size() != METRIC_ROWS)
            return ClockInfo.UNKNOWN;
        String state = metrics.get(BASE_METRIC_ROWS);
        String applied = metrics.get(BASE_METRIC_ROWS + 1);
        String target = metrics.get(BASE_METRIC_ROWS + 2);
        String consensus = metrics.get(BASE_METRIC_ROWS + 3);
        String age = metrics.get(BASE_METRIC_ROWS + 4);
        if ("0".equals(state)) {
            if (!"-".equals(applied) || !"-".equals(target) || !"-".equals(consensus)
                    || !"-".equals(age))
                return ClockInfo.UNKNOWN;
            return new ClockInfo(true, false, 0L, 0L, false, 0L);
        }
        if (!"1".equals(state))
            return ClockInfo.UNKNOWN;
        Long appliedMs = clockOffset(applied);
        Long targetMs = clockOffset(target);
        if (appliedMs == null || targetMs == null)
            return ClockInfo.UNKNOWN;
        if ("1".equals(consensus)) {
            Long ageSeconds = clockAge(age);
            if (ageSeconds == null)
                return ClockInfo.UNKNOWN;
            return new ClockInfo(true, true, appliedMs, targetMs, true, ageSeconds);
        }
        if ("0".equals(consensus) && "-".equals(age)) {
            return new ClockInfo(true, true, appliedMs, targetMs, false, 0L);
        }
        return ClockInfo.UNKNOWN;
    }

    /** Zero marks an absent, retired or unreadable sampler. */
    long progressSequence() {
        if (metrics.size() != METRIC_ROWS)
            return 0L;
        try {
            long sequence = Long.parseLong(metrics.get(23));
            return Math.max(0L, sequence);
        } catch (NumberFormatException unavailable) {
            return 0L;
        }
    }

    /** Previous then current deciles for family, IPv4 and IPv6. */
    String diversityTrend() {
        if (metrics.size() != METRIC_ROWS)
            return "";
        String row = metrics.get(22);
        return row.matches("(10|[0-9])(/(10|[0-9])){5}") ? row : "";
    }

    /** Report an increase of two deciles into a majority share. */
    boolean concentrationRising() {
        String trend = diversityTrend();
        if (trend.isEmpty())
            return false;
        String[] parts = trend.split("/");
        for (int i = 0; i < 3; ++i) {
            int previous = Integer.parseInt(parts[i]);
            int current = Integer.parseInt(parts[i + 3]);
            if (previous > 0 && current > 5 && current >= previous + 2)
                return true;
        }
        return false;
    }

    /** Backward-compatible constructor with pending data-directory status. */
    public RouterSnapshot(DaemonWrapper.State state, boolean nativeStarted, boolean online,
            String routerStatus, int routerStatusCode, String routerError, long uptimeSeconds,
            int peers, int routers, int inboundTunnels, int outboundTunnels, int transitTunnels,
            boolean reseeding, boolean ntcp2, boolean ssu2, long inRate, long outRate,
            long inRate15, long outRate15, long totalReceived, long totalSent, long totalTransit,
            List<AddressInfo> addresses, ServiceStates services, long graceRemainingMillis,
            String errorText, String startResult, List<String> ratePages, List<String> metrics,
            int stalled, String hybrid, int unresponsive, int memoryPressure,
            boolean concentrationWarning, String events, String reachability) {
        this(state, nativeStarted, online, routerStatus, routerStatusCode, routerError,
                uptimeSeconds, peers, routers, inboundTunnels, outboundTunnels, transitTunnels,
                reseeding, ntcp2, ssu2, inRate, outRate, inRate15, outRate15, totalReceived,
                totalSent, totalTransit, addresses, services, graceRemainingMillis, errorText,
                startResult, ratePages, metrics, stalled, hybrid, unresponsive, memoryPressure,
                concentrationWarning, events, reachability,
                DaemonWrapper.DataDirStatus.pending, "");
    }

    /** Copy this snapshot with the current router data-directory diagnostics. */
    public RouterSnapshot withDataDir(
            DaemonWrapper.DataDirStatus status, String path) {
        return new RouterSnapshot(state, nativeStarted, online, routerStatus, routerStatusCode,
                routerError, uptimeSeconds, peers, routers, inboundTunnels, outboundTunnels,
                transitTunnels, reseeding, ntcp2, ssu2, inRate, outRate, inRate15, outRate15,
                totalReceived, totalSent, totalTransit, addresses, services,
                graceRemainingMillis, errorText, startResult, ratePages, metrics, stalled,
                hybrid, unresponsive, memoryPressure, concentrationWarning, events,
                reachability, status, path);
    }

    /** Build a snapshot from a producer without aggregate traffic history. */
    public RouterSnapshot(DaemonWrapper.State state, boolean nativeStarted, boolean online,
            String routerStatus, int routerStatusCode, String routerError, long uptimeSeconds,
            int peers, int routers, int inboundTunnels, int outboundTunnels, int transitTunnels,
            boolean reseeding, boolean ntcp2, boolean ssu2, long inRate, long outRate,
            long inRate15, long outRate15, long totalReceived, long totalSent, long totalTransit,
            List<AddressInfo> addresses, ServiceStates services, long graceRemainingMillis,
            String errorText, String startResult) {
        this(state, nativeStarted, online, routerStatus, routerStatusCode, routerError,
                uptimeSeconds, peers, routers, inboundTunnels, outboundTunnels, transitTunnels,
                reseeding, ntcp2, ssu2, inRate, outRate, inRate15, outRate15, totalReceived,
                totalSent, totalTransit, addresses, services, graceRemainingMillis, errorText,
                startResult, Collections.emptyList(), Collections.emptyList(), 0, "", 0, 0, false,
                "", "", DaemonWrapper.DataDirStatus.pending, "");
    }

    /** Duration of one closed native bucket. Live ranges are separate. */
    static int intervalSeconds(int period) {
        return switch (period) {
            case 1 -> 60;
            case 2 -> 300;
            case 3 -> 3600;
            case 4 -> 21600;
            case 5 -> 86400;
            default -> 0;
        };
    }

    /** Accept canonical nonnegative native decimal measurements within a signed long. */
    static long measurement(String raw) {
        if (raw == null || raw.isEmpty() || raw.length() > 19
                || (raw.length() > 1 && raw.charAt(0) == '0'))
            return -1L;
        long value = 0L;
        for (int i = 0; i < raw.length(); ++i) {
            int digit = raw.charAt(i) - '0';
            if (digit < 0 || digit > 9 || value > (Long.MAX_VALUE - digit) / 10L)
                return -1L;
            value = value * 10L + digit;
        }
        return value;
    }

    /** Return a fixed page with negative markers for absent samples. */
    long[] rates(int page, int column) {
        long[] result = new long[16];
        java.util.Arrays.fill(result, -1L);
        if (page < 0 || page >= ratePages.size() || column < 0 || column >= 6)
            return result;
        String packed = ratePages.get(page);
        if (packed == null || packed.length() > 1024)
            return result;
        String[] series = packed.split("\\|", 7);
        if ((series.length != 3 && series.length != 6) || column >= series.length)
            return result;
        String[] samples = series[column].split(",", 17);
        if (samples.length != result.length)
            return result;
        for (int i = 0; i < samples.length; ++i)
            result[i] = measurement(samples[i]);
        return result;
    }

    /** Snapshot of listener policy. Current refers only to the leaf validity window. */
    record Listener(boolean authenticated, boolean tls, boolean current, String failures) {}

    /** Return no policy when a row is missing, contradictory or outside the native width. */
    Listener listener(boolean sam) {
        if (metrics.size() != METRIC_ROWS)
            return null;
        String row = metrics.get(sam ? 7 : 8);
        if (row == null || !row.matches("[01]/[01]/[01]/(0|[1-9][0-9]{0,19})"))
            return null;
        String failures = row.substring(6);
        boolean auth = row.charAt(0) == '1';
        boolean tls = row.charAt(2) == '1';
        boolean current = row.charAt(4) == '1';
        if ((!tls && current) || (!auth && !failures.equals("0"))
                || (failures.length() == 20 && failures.compareTo("18446744073709551615") > 0)) {
            return null;
        }
        return new Listener(auth, tls, current, failures);
    }

    /** Preserve positional gaps and keep every row safe for Binder writeUTF. */
    private static List<String> rows(List<String> source, int count, int limit, String missing) {
        if (source == null || source.size() != count)
            return Collections.emptyList();
        var result = new ArrayList<String>(count);
        for (String item : source) {
            result.add(item == null || item.length() > limit ? missing : item);
        }
        return Collections.unmodifiableList(result);
    }

    public RouterSnapshot {
        // Older same-app senders have no progress receipt or clock rows.
        if (metrics != null
                && (metrics.size() == BASE_METRIC_ROWS - 1 || metrics.size() == BASE_METRIC_ROWS)) {
            var padded = new ArrayList<>(metrics);
            while (padded.size() < METRIC_ROWS)
                padded.add("-");
            metrics = padded;
        }
        metrics = rows(metrics, METRIC_ROWS, 168, "-");
        if (stalled < 0 || stalled > 15)
            stalled = 0;
        if (unresponsive < 0 || unresponsive > 127)
            unresponsive = 0;
        if (events == null || events.length() > 3072)
            events = "";
        if (reachability == null || reachability.length() > 192 || !reachability.matches("[0-9/]+"))
            reachability = "";
        if (dataDirStatus == null)
            dataDirStatus = DaemonWrapper.DataDirStatus.pending;
        if (dataDirPath == null || dataDirPath.length() > 1024
                || dataDirPath.indexOf('\n') >= 0 || dataDirPath.indexOf('\r') >= 0)
            dataDirPath = "";
        if (memoryPressure < 0 || memoryPressure > 3)
            memoryPressure = 0;
        if (hybrid == null || !hybrid.matches("[CPDAM+.-]{12}"))
            hybrid = "";
        ratePages = rows(ratePages, ratePages != null && ratePages.size() == 5 ? 5 : 3, 1024, "");
        state = state == null ? DaemonWrapper.State.uninitialized : state;
        routerStatus = routerStatus == null ? "" : routerStatus;
        routerError = routerError == null ? "" : routerError;
        errorText = errorText == null ? "" : errorText;
        startResult = startResult == null ? "" : startResult;
        uptimeSeconds = Math.max(-1L, uptimeSeconds);
        peers = Math.max(0, peers);
        routers = Math.max(0, routers);
        inboundTunnels = Math.max(0, inboundTunnels);
        outboundTunnels = Math.max(0, outboundTunnels);
        transitTunnels = Math.max(0, transitTunnels);
        inRate = Math.max(-1L, inRate);
        outRate = Math.max(-1L, outRate);
        inRate15 = Math.max(-1L, inRate15);
        outRate15 = Math.max(-1L, outRate15);
        totalReceived = Math.max(-1L, totalReceived);
        totalSent = Math.max(-1L, totalSent);
        totalTransit = Math.max(-1L, totalTransit);
        graceRemainingMillis = Math.max(0L, graceRemainingMillis);
        services = services == null ? ServiceStates.NONE : services;
        if (addresses == null || addresses.isEmpty()) {
            addresses = Collections.emptyList();
        } else {
            addresses = Collections.unmodifiableList(new ArrayList<>(addresses));
        }
    }

    /*
     * True when the native status snapshot has actually been parsed.
     * The daemon can be started while the status bridge is still
     * unavailable (for example on an older native build or immediately
     * after start); callers must not present the zero-initialised
     * counters as observed metrics.
     */
    public boolean hasStatus() {
        return nativeStarted && routerStatusCode >= 0 && !routerStatus.isEmpty()
                && !"Unknown".equalsIgnoreCase(routerStatus);
    }

    /**
     * True when this snapshot contains live, observed router metrics.
     *
     * <p>Intentionally an alias of {@link #hasStatus()}: screens ask
     * this question, and keeping a separate name lets a future metric
     * source (for example a cached sample plus a differential) change
     * without touching every caller. A {@code false} answer means the
     * counters are placeholders, not zeros.</p>
     */
    public boolean hasLiveMetrics() {
        return hasStatus();
    }

    /**
     * Snapshot without native counters. Safe to build on the main
     * thread: it only reads already-cached Java state from {@link
     * DaemonWrapper}.
     *
     * <p>{@code nativeStarted} follows {@link
     * DaemonWrapper.State#isStartedOkay} but {@code online} stays
     * false, so this placeholder never claims observed metrics; {@link
     * #hasStatus()} is therefore false until the worker replaces it
     * with a parsed snapshot.</p>
     */
    public static RouterSnapshot empty(DaemonWrapper.State state, String errorText,
            String startResult, long graceRemainingMillis) {
        DaemonWrapper.State safeState = state == null ? DaemonWrapper.State.uninitialized : state;
        return new RouterSnapshot(safeState, safeState.isStartedOkay(), false, "", 0, "", 0L, 0, 0,
                0, 0, 0, false, false, false, 0L, 0L, 0L, 0L, 0L, 0L, 0L, Collections.emptyList(),
                ServiceStates.NONE, graceRemainingMillis, errorText, startResult);
    }
}
