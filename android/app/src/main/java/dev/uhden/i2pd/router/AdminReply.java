/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import java.util.HashSet;
import java.util.Locale;

/**
 * Outcome of a typed administrative write after native frame decoding.
 * A queued command may still take effect after the IPC wait expires.
 */
enum AdminReply {
    OK,
    ACCEPTED,
    REJECTED,
    UNKNOWN;

    // This JNI operation returns a token instead of an ADMIN frame.
    // Binder can return "unavailable" on timeout. DaemonWrapper also
    // uses "failed" when JNI supplies no result after admission.
    static AdminReply subscription(String token) {
        return switch (token == null ? "" : token) {
            case "ok" -> OK;
            case "accepted" -> ACCEPTED;
            case "busy", "invalid" -> REJECTED;
            default -> UNKNOWN;
        };
    }

    static AdminReply read(String request, String payload) {
        if (request == null || !request.startsWith("ADMIN ") || payload == null
                || payload.isEmpty() || payload.length() > 8192 || !payload.endsWith("\n")
                || payload.indexOf('\r') >= 0 || payload.indexOf('\0') >= 0)
            return UNKNOWN;
        int end = request.indexOf(' ', 6);
        if (end < 7 || end > 64)
            return UNKNOWN;
        String action = request.substring(6, end);
        String expected = switch (action) {
            case "PRIVATE-BIND", "PRIVATE-REMOVE" -> "private-binding";
            case "ADDRESS-CAS" -> "address-replace";
            case "ADDRESS-APPROVE", "ADDRESS-REJECT", "ADDRESS-NOTE", "ADDRESS-SELECT",
                    "ADDRESS-DROP", "ADDRESS-CONFLICT-ADOPT", "ADDRESS-CONFLICT-KEEP",
                    "FAMILY-SAVE", "HOSTS-APPLY", "LOG-WINDOW", "NETWORK-POLICY", "PEERTEST" ->
                action.toLowerCase(Locale.ROOT);
            default -> "";
        };
        if (expected.isEmpty())
            return UNKNOWN;

        var names = new HashSet<String>();
        String admin = "", result = "", code = "", outcome = null;
        for (int offset = 0; offset < payload.length();) {
            int newline = payload.indexOf('\n', offset);
            int separator = payload.indexOf('=', offset);
            if (separator <= offset || separator >= newline || separator - offset > 64
                    || names.size() >= 32)
                return UNKNOWN;
            String name = payload.substring(offset, separator);
            if (!name.matches("[A-Za-z0-9._-]+") || !names.add(name))
                return UNKNOWN;
            String value = payload.substring(separator + 1, newline);
            switch (name) {
                case "admin" -> admin = value;
                case "result" -> result = value;
                case "code" -> code = value;
                case "outcome" -> outcome = value;
                case "tunnel", "command.unknown", "page.stale", "batch.failed", "batch.outcomes",
                        "batch.revision" -> {
                    return UNKNOWN;
                }
                case "message" -> {
                    if ("command outcome unknown".equals(value))
                        return UNKNOWN;
                }
                default -> {
                    // Unknown extension fields cannot confirm a write.
                }
            }
            offset = newline + 1;
        }
        if ("error".equals(result) && names.size() == 1)
            return REJECTED;
        if (!expected.equals(admin))
            return UNKNOWN;
        // Of the review verbs above, only AddressAdd (ADDRESS-CAS)
        // returns a discrete outcome. Service transitions belong to
        // the separate runtime administration channel.
        if (outcome != null && !("address-replace".equals(admin) && "exists".equals(outcome)
                && "error".equals(result) && "failed".equals(code)))
            return UNKNOWN;
        return switch (code) {
            case "ok" -> "ok".equals(result) ? OK : UNKNOWN;
            case "accepted" -> "accepted".equals(result) ? ACCEPTED : UNKNOWN;
            case "queue-full", "unavailable", "invalid", "failed" ->
                "error".equals(result) ? REJECTED : UNKNOWN;
            default -> UNKNOWN;
        };
    }
}
