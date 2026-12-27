/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.List;

/**
 * Immutable numeric startup policy exchanged with the router.
 *
 * <p>The wire value is {@code revision/value0/.../value6}: revision
 * followed by seven bounded numeric policy fields in native order.
 * Parsing rejects unknown lines, duplicate fields, out-of-range values
 * and non-canonical decimal spellings; the command builder always emits
 * the canonical form.</p>
 */
record NetworkPlan(long revision, List<Integer> values) {
    private static final int[] LOW = {0, 0, 128, 1, 1, 1, 1};
    private static final int[] HIGH = {1048576, 1048576, 65536, 7, 8, 16, 16};

    NetworkPlan {
        values = java.util.Collections.unmodifiableList(new ArrayList<>(values));
    }

    /*
     * Parsed admin reply. The previous policy is optional, but when
     * present it must be the revision immediately before pending.
     * Rollback reuses previous values with the pending revision so the
     * daemon can accept the edit as the next revision.
     */
    record Snapshot(
            NetworkPlan active, NetworkPlan pending, NetworkPlan previous, String observed) {
        /*
         * Return previous values as a draft at the pending revision, or
         * null when the daemon did not report a previous policy.
         */
        NetworkPlan rollback() {
            return previous == null ? null : new NetworkPlan(pending.revision(), previous.values());
        }
    }

    /*
     * Require a writable reply with one active and one pending policy,
     * no duplicate or unknown line, and observed rates within the
     * download ceiling. Any malformed line rejects the whole snapshot.
     */
    static Snapshot snapshot(String reply) {
        if (reply == null || reply.length() > 512)
            return null;
        NetworkPlan active = null;
        NetworkPlan pending = null;
        NetworkPlan previous = null;
        boolean writable = false;
        String observed = null;
        for (String line : reply.split("\n")) {
            if (line.equals("policy.locked=0") && !writable)
                writable = true;
            else if (line.startsWith("policy.active=") && active == null) {
                active = parse(line.substring("policy.active=".length()));
                if (active == null)
                    return null;
            } else if (line.startsWith("policy.pending=") && pending == null) {
                pending = parse(line.substring("policy.pending=".length()));
                if (pending == null)
                    return null;
            } else if (line.startsWith("policy.previous=") && previous == null) {
                previous = parse(line.substring("policy.previous=".length()));
                if (previous == null)
                    return null;
            } else if (line.startsWith("policy.observed=") && observed == null) {
                observed = line.substring("policy.observed=".length());
                if (!observed.matches("[1-9][0-9]{0,6}/[1-9][0-9]{0,6}"))
                    return null;
                for (String rate : observed.split("/"))
                    if (Integer.parseInt(rate) > HIGH[0])
                        return null;
            } else
                return null;
        }
        return writable && active != null && pending != null && pending.revision >= active.revision
                        && (previous == null || previous.revision + 1 == pending.revision)
                ? new Snapshot(active, pending, previous, observed)
                : null;
    }

    /*
     * Parse one eight-field canonical policy. Revision fits unsigned
     * 32-bit range; each value must be within its table bounds.
     */
    static NetworkPlan parse(String wire) {
        if (wire == null || wire.length() > 100)
            return null;
        String[] parts = wire.split("/", -1);
        if (parts.length != 8)
            return null;
        var values = new ArrayList<Integer>();
        for (int i = 0; i < parts.length; ++i) {
            if (!parts[i].matches("0|[1-9][0-9]{0,9}"))
                return null;
            long value = Long.parseLong(parts[i]);
            if (i == 0) {
                if (value > 4294967295L)
                    return null;
            } else {
                if (value < LOW[i - 1] || value > HIGH[i - 1])
                    return null;
                values.add((int) value);
            }
        }
        return new NetworkPlan(Long.parseLong(parts[0]), values);
    }

    /* Display range; guided edits require explicit positive rates. */
    static String range(int i, boolean guide) {
        return (guide ? 1 : LOW[i]) + "…" + HIGH[i];
    }

    /*
     * Build a draft from either seven raw fields or two guided rate
     * fields. Guided mode asks for nominal down/up rates and subtracts
     * one fifth from each as the policy rate, preserving the remaining
     * five fields.
     */
    NetworkPlan edit(List<String> fields, boolean guide) {
        if (fields.size() != (guide ? 2 : 7))
            return null;
        var wire = new StringBuilder().append(revision);
        for (int i = 0; i < 7; ++i) {
            String field = i < fields.size() ? fields.get(i) : Integer.toString(values.get(i));
            if (guide && i < 2) {
                if (!field.matches("[1-9][0-9]{0,6}"))
                    return null;
                int rate = Integer.parseInt(field);
                if (rate > HIGH[i])
                    return null;
                field = Integer.toString(rate - rate / 5);
            }
            wire.append('/').append(field);
        }
        return parse(wire.toString());
    }

    /* Closed typed admin line consumed only by the native parser. */
    String command() {
        var line = new StringBuilder("ADMIN NETWORK-POLICY ").append(revision);
        for (int value : values)
            line.append('/').append(value);
        return line.toString();
    }
}
