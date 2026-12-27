/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RuntimeAdminPolicy.
 *
 * Pure-JVM argument bounds, bounded tunnel-service row decoding and
 * typed outcome sets for the runtime administration bridge.
 * Deliberately free of Android imports so a plain JUnit test can pin
 * every limit and spelling without a device, an emulator or the native
 * library.
 *
 */

package dev.uhden.i2pd.router;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Closed bounds and decoders shared by the runtime-administration
 * bridge.
 *
 * <p>These values are the Java side of the JNI contract: native code
 * applies the same limits before converting a string to UTF-8, and the
 * daemon applies them again when it parses the typed protocol verb.
 * Keeping one source avoids a UI field that accepts more than the
 * boundary will forward.</p>
 */
final class RuntimeAdminPolicy {
    /* Unique configured tunnel service name. */
    static final int MAX_TUNNEL_NAME = 64;
    /*
     * Address-book name (stored names and the add/replace host label).
     */
    static final int MAX_ADDRESS_NAME = 255;
    /* Full base64 destination. */
    static final int MAX_DESTINATION = 1024;
    /* Address-book subscription URL. */
    static final int MAX_SUBSCRIPTION_URL = 512;
    /* Base64 of a 32-byte router identity hash. */
    static final int MAX_ROUTER_HASH = 44;
    /* Router bandwidth classes accepted by the daemon admin verb. */
    private static final String[] BANDWIDTH_CLASSES = {"K", "L", "M", "N", "O", "P", "X"};
    /* Runtime logger levels accepted by the native setter. */
    private static final String[] RUNTIME_LOG_LEVELS = {
            "none", "critical", "error", "warn", "info", "debug"};
    /* Rows kept from the bounded tunnel snapshot. */
    static final int MAX_TUNNEL_ROWS = 200;
    /* Rows kept from the bounded subscription snapshot. */
    static final int MAX_SUBSCRIPTION_ROWS = 32;
    /* Closed built-in protocol service ids and runtime Sybil bounds. */
    static final int MAX_RUNTIME_SERVICES = 4;
    static final int MAX_SYBIL_LIMIT = 200;
    static final int MAX_SYBIL_ROWS = 8;
    private static final String[] RUNTIME_SERVICE_IDS = {"sam", "bob", "i2cp", "i2pcontrol"};
    private static final int SYBIL_MAX_REASONS = 16;
    private static final int SYBIL_MAX_REASON_LENGTH = 160;
    private static final int SYBIL_MAX_RESPONSE = 256 * 1024;

    /* One configured client or server tunnel; public labels only. */
    record TunnelService(
            String name, String kind, boolean running, String endpoint, String destination) {}

    /* One built-in protocol service's live and configured-at-boot state. */
    record RuntimeServiceState(String id, boolean running, boolean configured) {}

    /* One bounded, sanitized Sybil report row. */
    record SybilEntry(String hash, String points, List<String> reasons) {}

    /* Bounded Sybil status summary; rows never carry secrets or HTML. */
    record SybilStatus(boolean available, boolean enabled, boolean running, boolean haveReport,
            boolean blocking, String generation, String lastRun, String entries,
            String overThreshold, String threshold, boolean truncated, List<SybilEntry> rows) {
        static SybilStatus unavailable() {
            return new SybilStatus(false, false, false, false, false, "0", "0", "0", "0", "0.00",
                    false, Collections.emptyList());
        }
    }

    /** ID and revision bind confirmation to a single saved profile. */
    record Managed(String id, int revision, String name, String kind, String local, String remote,
            String destination, boolean dedicated, boolean start, String policy) {
        String encode() {
            String prefix = policy.isEmpty() ? "v1|" : switch (policy.split("\\|", -1).length) {
                case 13 -> "v3|";
                case 9 -> "v4|";
                default -> "v2|";
            };
            return prefix + id + "|" + revision + "|" + name + "|" + kind + "|" + local + "|"
                    + remote + "|" + destination + (dedicated ? "|1" : "|0") + (start ? "|1" : "|0")
                    + (policy.isEmpty() ? "" : "|" + policy);
        }
    }

    /** Native parsing also enforces address and backend authorization. */
    static Managed managed(String raw, boolean allowNew) {
        if (raw == null || raw.length() > 1024)
            return null;
        String[] f = raw.split("\\|", -1);
        boolean v3 = f.length == 23 && "v3".equals(f[0]);
        boolean v4 = f.length == 19 && "v4".equals(f[0]);
        if (v4) {
            if (raw.length() > 320
                    || !f[4].matches("client|ircclient|socks|socksirc|connectclient|httpproxy"))
                return null;
            for (int i = 17; i <= 18; ++i) {
                if (!f[i].matches("0|[1-9][0-9]{0,4}"))
                    return null;
                int seconds = Integer.parseInt(f[i]);
                if (seconds != 0 && (seconds < 30 || seconds > 86400))
                    return null;
            }
            if (!f[18].equals("0") && Integer.parseInt(f[18]) <= Integer.parseInt(f[17]))
                return null;
        } else if (v3 ? !validServerPolicy(f) : raw.length() > 256)
            return null;
        boolean v2 = v4 || v3 || f.length == 17 && "v2".equals(f[0]);
        if (!(v2 || (f.length == 10 && "v1".equals(f[0]))) || !f[2].matches("[0-9]{1,10}")
                || !f[3].matches("[A-Za-z0-9_-]{1,64}") || !f[5].matches("[1-9][0-9]{0,4}")
                || !f[6].matches("0|[1-9][0-9]{0,4}") || Integer.parseInt(f[5]) < 1024
                || Integer.parseInt(f[5]) > 65535 || Integer.parseInt(f[6]) > 65535)
            return null;
        long revision = Long.parseLong(f[2]);
        if (revision > Integer.MAX_VALUE
                || (revision == 0 ? !allowNew || !f[1].equals("new")
                                  : !f[1].matches("[a-f0-9]{32}")))
            return null;
        boolean proxy = switch (f[4]) {
            case "socks", "socksirc", "connectclient", "httpproxy" -> true;
            default -> false;
        };
        if (proxy != "0".equals(f[6]))
            return null;
        boolean route = switch (f[4]) {
            case "irc", "httpbidirserver", "streamrserver" ->
                v2&& f[7].equals("-") && f[8].equals("1");
            case "streamrclient" ->
                v2&& f[8].equals("0") && f[7].matches("[a-z0-9][a-z0-9.-]*\\.i2p")
                        && !f[7].contains("..");
            case "server", "http" -> f[7].equals("-") && f[8].equals("1");
            case "client", "ircclient" ->
                f[7].matches("[a-z0-9][a-z0-9.-]*\\.i2p") && !f[7].contains("..");
            default -> v2 && proxy && f[7].equals("-");
        };
        if (!route)
            return null;
        if (v2) {
            boolean second = "streamrserver".equals(f[4]) || "httpbidirserver".equals(f[4]);
            int sessions = switch (f[4]) {
                case "streamrserver" -> 10;
                case "streamrclient" -> 1;
                default -> 1024;
            };
            int[] high = {sessions, 7, 8, 16, 16, 65535};
            for (int i = 0; i < high.length; i++) {
                String value = f[10 + i];
                if (i == 5 && !second) {
                    if (!value.equals("0"))
                        return null;
                } else if (!value.matches("[1-9][0-9]{0,4}") || Integer.parseInt(value) > high[i]
                        || (i == 5 && (Integer.parseInt(value) < 1024 || value.equals(f[5]))))
                    return null;
            }
            boolean tlsAllowed = switch (f[16]) {
                case "off" -> true;
                case "listener" -> f[4].equals("client") || f[4].equals("ircclient");
                case "system" -> f[4].matches("server|http|irc|httpbidirserver");
                default -> false;
            };
            if (!tlsAllowed)
                return null;
        }
        var item = new Managed(f[1], (int) revision, f[3], f[4], f[5], f[6], f[7], f[8].equals("1"),
                f[9].equals("1"),
                v2 ? String.join("|", java.util.Arrays.copyOfRange(f, 10, f.length)) : "");
        return item.encode().equals(raw) ? item : null;
    }

    private static boolean validServerPolicy(String[] f) {
        if (!f[4].matches("server|http|irc|httpbidirserver") || !"1".equals(f[8]))
            return false;
        String[] defaults = {"6", "0", "60", "1200", "0"};
        for (int i = 0; i < defaults.length; ++i) {
            String value = f[17 + i];
            if (!value.matches("0|[1-9][0-9]{0,4}")
                    || Integer.parseInt(value) > (i < 2 ? 65535 : 86400)
                    || i == 2 && value.equals("0")
                    || !f[4].startsWith("http") && !value.equals(defaults[i]))
                return false;
        }
        if ("-".equals(f[22]))
            return true;
        if (f[22].length() > 640)
            return false;
        var keys = new java.util.HashSet<String>();
        String[] records = f[22].split(",", -1);
        if (records.length > 10)
            return false;
        for (String pair : records) {
            if (pair.length() > 255 || !pair.matches("[A-Za-z0-9_.-]+=[A-Za-z0-9_.:-]+"))
                return false;
            String key = pair.substring(0, pair.indexOf('='));
            String lower = key.toLowerCase(java.util.Locale.ROOT);
            if (!keys.add(key) || lower.startsWith("i2cp.") || lower.startsWith("sam.")
                    || lower.contains("password") || lower.contains("token")
                    || lower.contains("secret") || lower.contains("privatekey")
                    || lower.contains("passphrase") || lower.contains("credential")
                    || lower.contains("apikey"))
                return false;
        }
        return true;
    }

    private RuntimeAdminPolicy() {
        // Static helpers.
    }

    /** A feed marker records provenance, not authorship. */
    enum BookSource {
        PUBLIC("a"),
        FEED("f"),
        UNKNOWN("u"),
        PRIVATE("p");
        private final String code;
        BookSource(String code) {
            this.code = code;
        }
        String aliases(String label) {
            if (this == PRIVATE || label == null || !label.matches("[a-z2-7]{51}[aq]"))
                return null;
            return "ADDRESS-ALIASES " + code + " " + label;
        }
        String query(String prefix) {
            if (prefix == null || prefix.length() > (this == PRIVATE ? 67 : 255)
                    || !(prefix.equals("*") || prefix.matches("[A-Za-z0-9_.-]*")))
                return null;
            return "ADDRESS-FIND " + code + " " + (prefix.isEmpty() ? "*" : prefix);
        }
    }

    /** Retry only an expired continuation, never an initial failure. */
    static boolean restartBook(String cursor, String raw) {
        return "revision=0\nnext=\nstale=1\n".equals(raw) && cursor != null
                && cursor.matches("[1-9][0-9]{0,19} [A-Za-z0-9_.-]{1,255}")
                && revision(cursor.substring(0, cursor.indexOf(' ')));
    }

    static boolean bookRevision(String cursor, String header) {
        if (header == null || !header.startsWith("revision="))
            return false;
        String current = header.substring(9);
        return revision(current)
                && ("0 *".equals(cursor) || (cursor != null && cursor.startsWith(current + " ")));
    }

    /** Immutable confirmation operands from one address snapshot. */
    record AddressDecision(String description, String accept, String decline, String label) {}

    /** Keep private text out of diagnostic record rendering. */
    record AddressNote(String revision, String text) {
        @Override
        public String toString() {
            return "AddressNote";
        }
    }

    /** Encode one line without trimming or replacing partial scalars. */
    static String noteToken(String value) {
        if (value == null || value.length() > 255)
            return null;
        if (value.isEmpty())
            return "*";
        for (int i = 0; i < value.length(); ++i) {
            char c = value.charAt(i);
            if (Character.isISOControl(c) || (c >= 0x2028 && c <= 0x202e)
                    || (c >= 0x2066 && c <= 0x2069) || c == 0x200e || c == 0x200f || c == 0x061c)
                return null;
        }
        byte[] bytes = value.getBytes(StandardCharsets.UTF_8);
        if (bytes.length > 255 || !value.equals(new String(bytes, StandardCharsets.UTF_8)))
            return null;
        StringBuilder token = new StringBuilder(2 * bytes.length);
        for (byte b : bytes) {
            token.append(Character.forDigit((b & 255) >> 4, 16));
            token.append(Character.forDigit(b & 15, 16));
        }
        return token.toString();
    }

    /** Accept only an exact, canonical detail response. */
    static AddressNote addressNote(String raw) {
        if (raw == null || raw.length() > 560)
            return null;
        String[] parts = raw.split("\n", -1);
        if (parts.length != 3 || !parts[2].isEmpty() || !parts[0].startsWith("revision=")
                || !revision(parts[0].substring(9)) || !parts[1].startsWith("note="))
            return null;
        String token = parts[1].substring(5);
        String revisionText = parts[0].substring(9);
        if (token.equals("*"))
            return new AddressNote(revisionText, "");
        if (token.length() > 510 || token.length() % 2 != 0 || !token.matches("[0-9a-f]+"))
            return null;
        byte[] bytes = new byte[token.length() / 2];
        for (int i = 0; i < bytes.length; ++i)
            bytes[i] = (byte) Integer.parseInt(token.substring(i * 2, i * 2 + 2), 16);
        String text = new String(bytes, StandardCharsets.UTF_8);
        return token.equals(noteToken(text)) ? new AddressNote(revisionText, text) : null;
    }

    /* Bounded address-book merge-conflict snapshot limits. */
    static final int MAX_ADDRESS_CONFLICTS = 200;
    private static final int MAX_ADDRESS_CONFLICT_RESPONSE = 256 * 1024;
    private static final int MAX_CONFLICT_SOURCE_BYTES = 256;

    /** One validated public conflict row; labels and host sources only. */
    record AddressConflict(String name, String offered, String current, String offeredSource,
            String currentSource) {}

    /** One revision-fenced conflict snapshot validated all-or-nothing. */
    record AddressConflictPage(String revision, boolean truncated, List<AddressConflict> rows) {}

    /**
     * Build the closed conflict-resolution command from captured snapshot
     * operands. Only a nonzero revision, safe host name and canonical
     * 52-character base32 label are accepted.
     */
    static String conflictCommand(String revision, String name, String offered, boolean adopt) {
        if (!validRevision(revision) || !addressHostName(name) || !addressLabel(offered))
            return null;
        return (adopt ? "ADMIN ADDRESS-CONFLICT-ADOPT " : "ADMIN ADDRESS-CONFLICT-KEEP ") + revision
                + " " + name + " " + offered;
    }

    /** Validate the exact conflict command before Binder/JNI dispatch. */
    static boolean validAddressConflictCommand(String line, boolean adopt) {
        if (line == null)
            return false;
        String prefix = adopt ? "ADMIN ADDRESS-CONFLICT-ADOPT " : "ADMIN ADDRESS-CONFLICT-KEEP ";
        if (!line.startsWith(prefix))
            return false;
        String[] parts = line.substring(prefix.length()).split(" ", -1);
        if (parts.length != 3 || !validRevision(parts[0]) || !addressHostName(parts[1])
                || !addressLabel(parts[2]))
            return false;
        return line.equals(conflictCommand(parts[0], parts[1], parts[2], adopt));
    }

    /*
     * Parse one bounded ADDRESS-CONFLICTS response. Any malformed,
     * duplicate, missing, zero/overflowed, oversized, control-bearing or
     * unknown field rejects the entire snapshot, so the UI never binds an
     * action to a partially validated revision.
     */
    static AddressConflictPage addressConflicts(String raw) {
        if (raw == null || raw.isEmpty() || raw.length() > MAX_ADDRESS_CONFLICT_RESPONSE
                || !raw.endsWith("\n"))
            return null;
        String[] lines = raw.split("\n", -1);
        if (lines.length < 4)
            return null;
        String revision = null;
        int count = -1;
        Boolean truncated = null;
        List<AddressConflict> rows = new ArrayList<>();
        var keys = new java.util.HashSet<String>();
        for (int i = 0; i < lines.length - 1; ++i) {
            String line = lines[i];
            if (line.isEmpty())
                return null;
            int split = line.indexOf('=');
            if (split <= 0)
                return null;
            String name = line.substring(0, split);
            String value = unescapeField(line.substring(split + 1));
            if (value == null)
                return null;
            switch (name) {
            case "revision" -> {
                if (revision != null || !validRevision(value))
                    return null;
                revision = value;
            }
            case "conflict.count" -> {
                if (count >= 0 || !value.matches("0|[1-9][0-9]{0,2}"))
                    return null;
                count = Integer.parseInt(value);
                if (count > MAX_ADDRESS_CONFLICTS)
                    return null;
            }
            case "conflict.truncated" -> {
                if (truncated != null || (!value.equals("0") && !value.equals("1")))
                    return null;
                truncated = value.equals("1");
            }
            case "conflict" -> {
                if (rows.size() >= MAX_ADDRESS_CONFLICTS)
                    return null;
                var row = conflictRow(value, keys);
                if (row == null)
                    return null;
                rows.add(row);
            }
            default -> {
                return null;
            }
            }
        }
        if (revision == null || count < 0 || truncated == null || count != rows.size())
            return null;
        return new AddressConflictPage(revision, truncated, Collections.unmodifiableList(rows));
    }

    private static AddressConflict conflictRow(String value, java.util.Set<String> keys) {
        String[] fields = value.split("\\|", -1);
        if (fields.length != 5 || !addressHostName(fields[0]) || !addressLabel(fields[1]))
            return null;
        String current = fields[2];
        if (current.equals("-"))
            current = "";
        else if (!addressLabel(current))
            return null;
        String offeredSource = conflictSource(fields[3]);
        String currentSource = conflictSource(fields[4]);
        if (offeredSource == null || currentSource == null)
            return null;
        if (!keys.add(fields[0] + "|" + fields[1]))
            return null;
        return new AddressConflict(fields[0], fields[1], current, offeredSource, currentSource);
    }

    private static String unescapeField(String value) {
        if (value.indexOf('\\') < 0)
            return value;
        StringBuilder out = new StringBuilder(value.length());
        for (int i = 0; i < value.length(); ++i) {
            char ch = value.charAt(i);
            if (ch != '\\') {
                out.append(ch);
                continue;
            }
            if (++i >= value.length())
                return null;
            char escaped = value.charAt(i);
            if (escaped == 'n')
                out.append('\n');
            else if (escaped == 'r')
                out.append('\r');
            else if (escaped == '\\')
                out.append('\\');
            else
                return null;
        }
        return out.toString();
    }

    private static String conflictSource(String value) {
        if (value.equals("-"))
            return "";
        if (value.isEmpty())
            return null;
        return safeSourceBytes(value) > 0 ? value : null;
    }

    /* Safe printable UTF-8 source label within the native 256-byte bound. */
    private static int safeSourceBytes(String value) {
        int bytes = 0;
        for (int i = 0; i < value.length(); ++i) {
            char ch = value.charAt(i);
            int codePoint;
            if (Character.isHighSurrogate(ch)) {
                if (i + 1 >= value.length() || !Character.isLowSurrogate(value.charAt(i + 1)))
                    return -1;
                codePoint = Character.toCodePoint(ch, value.charAt(++i));
            } else if (Character.isLowSurrogate(ch)) {
                return -1;
            } else {
                codePoint = ch;
            }
            if (Character.isISOControl(codePoint) || codePoint == 0x2028 || codePoint == 0x2029
                    || (codePoint >= 0x202a && codePoint <= 0x202e)
                    || (codePoint >= 0x2066 && codePoint <= 0x2069) || codePoint == 0x200e
                    || codePoint == 0x200f || codePoint == 0x061c
                    || Character.getType(codePoint) == Character.FORMAT)
                return -1;
            if (codePoint < 0x80)
                bytes += 1;
            else if (codePoint < 0x800)
                bytes += 2;
            else if (codePoint < 0x10000)
                bytes += 3;
            else
                bytes += 4;
            if (bytes > MAX_CONFLICT_SOURCE_BYTES)
                return -1;
        }
        return bytes;
    }

    private static char lowerAscii(char ch) {
        return ch >= 'A' && ch <= 'Z' ? (char) (ch - 'A' + 'a') : ch;
    }

    /* Mirror TuiProtocol::AddressHostName for typed resolution operands. */
    private static boolean addressHostName(String value) {
        if (value == null || value.length() < 5 || value.length() > 67)
            return false;
        int size = value.length();
        if (value.charAt(size - 4) != '.' || lowerAscii(value.charAt(size - 3)) != 'i'
                || value.charAt(size - 2) != '2' || lowerAscii(value.charAt(size - 1)) != 'p')
            return false;
        String core = value.substring(0, size - 4);
        if (core.isEmpty() || core.charAt(0) == '.' || core.charAt(core.length() - 1) == '.')
            return false;
        boolean last = false;
        int start = 0;
        while (start <= core.length()) {
            int dot = core.indexOf('.', start);
            int end = dot < 0 ? core.length() : dot;
            last = dot < 0;
            String label = core.substring(start, end);
            if (label.isEmpty() || label.length() > 63 || label.charAt(0) == '-'
                    || label.charAt(label.length() - 1) == '-')
                return false;
            for (int i = 0; i < label.length(); ++i) {
                char folded = lowerAscii(label.charAt(i));
                if (!((folded >= 'a' && folded <= 'z') || (folded >= '0' && folded <= '9')
                            || folded == '-'))
                    return false;
            }
            boolean punycode = label.length() >= 4 && lowerAscii(label.charAt(0)) == 'x'
                    && lowerAscii(label.charAt(1)) == 'n' && label.charAt(2) == '-'
                    && label.charAt(3) == '-';
            if (!punycode && label.contains("--"))
                return false;
            if (last)
                break;
            start = dot + 1;
        }
        if (!last)
            return false;
        StringBuilder folded = new StringBuilder(core.length());
        for (int i = 0; i < core.length(); ++i)
            folded.append(lowerAscii(core.charAt(i)));
        String normalized = folded.toString();
        if (normalized.equals("b32") || normalized.endsWith(".b32") || normalized.endsWith(".b33"))
            return false;
        int lastDot = normalized.lastIndexOf('.');
        String finalLabel = lastDot < 0 ? normalized : normalized.substring(lastDot + 1);
        if (finalLabel.length() == 52)
            return false;
        if (normalized.equals("proxy") || normalized.equals("router")
                || normalized.equals("console"))
            return false;
        return !normalized.endsWith(".proxy") && !normalized.endsWith(".router")
                && !normalized.endsWith(".console");
    }

    /* Mirror TuiProtocol::AddressLabel for canonical base32 labels. */
    private static boolean addressLabel(String value) {
        if (value == null || value.length() != 52)
            return false;
        char tail = value.charAt(51);
        if (tail != 'a' && tail != 'q')
            return false;
        for (int i = 0; i < 52; ++i) {
            char ch = value.charAt(i);
            if (!((ch >= 'a' && ch <= 'z') || (ch >= '2' && ch <= '7')))
                return false;
        }
        return true;
    }

    static List<AddressDecision> decisions(String name, String raw) {
        List<AddressDecision> items = new ArrayList<>();
        if (raw == null || raw.length() > 32768 || name == null)
            return items;
        String primary = null;
        for (String line : raw.split("\n", 34)) {
            if (line.isEmpty())
                continue;
            if (name.isEmpty() && line.startsWith("change=")) {
                String[] row = line.substring(7).split("\\|", -1);
                if (row.length != 6 || !row[0].matches("[0-9a-f]{32}")
                        || !row[1].matches("add|update|adddest|addname|addsubdomain|changedest|"
                                + "changename|remove|removeall")
                        || !row[2].matches("[A-Za-z0-9_.-]{0,255}")
                        || !row[3].matches("[A-Za-z0-9_.-]{0,255}")
                        || !row[4].matches("[0-9]{1,10}") || !row[5].matches("[0-9]{1,20}")
                        || items.size() >= 32)
                    return Collections.emptyList();
                String description = row[1] + " " + row[2]
                        + (row[3].isEmpty() ? "" : " ← " + row[3]) + " (#" + row[4] + ")";
                items.add(new AddressDecision(description, "ADMIN ADDRESS-APPROVE " + row[0],
                        "ADMIN ADDRESS-REJECT " + row[0], ""));
            } else if (name.matches("[A-Za-z0-9_.-]{1,255}") && line.startsWith("choice=")) {
                String label = line.substring(7);
                if (!label.matches("[a-z2-7]{51}[aq]") || items.size() >= 8)
                    return Collections.emptyList();
                for (var item : items)
                    if (label.equals(item.label()))
                        return Collections.emptyList();
                if (primary == null) {
                    primary = label;
                    items.add(new AddressDecision(name + "\n" + label, "", "", label));
                    continue;
                }
                String pair = name + " " + primary + " " + label;
                items.add(new AddressDecision(name + "\n" + primary + "\n→ " + label,
                        "ADMIN ADDRESS-SELECT " + pair, "ADMIN ADDRESS-DROP " + pair, label));
            } else
                return Collections.emptyList();
        }
        return items;
    }

    /*
     * A tunnel service name is one printable, whitespace-free token.
     * The native parser rejects a space outright, so the UI must not
     * offer one either.
     */
    static boolean isValidTunnelName(String name) {
        if (name == null || name.isEmpty() || name.length() > MAX_TUNNEL_NAME) {
            return false;
        }
        for (int i = 0; i < name.length(); ++i) {
            char ch = name.charAt(i);
            if (ch <= 32 || Character.isISOControl(ch)) {
                return false;
            }
        }
        return true;
    }

    /**
     * A host label of at most {@link #MAX_ADDRESS_NAME} characters with
     * no space. The native boundary re-applies the same limit, and the
     * address book applies the full host-name and destination rules.
     */
    static boolean isValidAddressName(String name) {
        return name != null && !name.isEmpty() && name.length() <= MAX_ADDRESS_NAME
                && name.indexOf(' ') < 0 && noISOCntrl(name);
    }

    /**
     * A full base64 destination of at most {@link #MAX_DESTINATION}
     * characters. Only the size and the absent space are checked here;
     * the daemon verifies the base64 identity itself.
     */
    static boolean isValidDestination(String destination) {
        return destination != null && !destination.isEmpty()
                && destination.length() <= MAX_DESTINATION && destination.indexOf(' ') < 0
                && noISOCntrl(destination);
    }

    /*
     * The address book performs the scheme/host validation; bound the
     * size here.
     */
    static boolean isValidSubscriptionUrl(String url) {
        return url != null && !url.isEmpty() && url.length() <= MAX_SUBSCRIPTION_URL
                && url.indexOf(' ') < 0 && noISOCntrl(url);
    }

    /**
     * A deleted-host pattern mirrors the native anchored glob grammar:
     * one printable hostname-like token ending in {@code .i2p}. It is
     * validated at the Binder boundary before crossing JNI.
     */
    static boolean isValidBlockedPattern(String pattern) {
        if (pattern == null || pattern.length() < 5 || pattern.length() > MAX_ADDRESS_NAME
                || !pattern.regionMatches(true, pattern.length() - 4, ".i2p", 0, 4)
                || pattern.charAt(0) == '.' || pattern.charAt(0) == '-' || pattern.contains("..")
                || pattern.contains(".-") || pattern.contains("-."))
            return false;
        for (int i = 0; i < pattern.length(); ++i) {
            char ch = pattern.charAt(i);
            boolean allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                    || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '*' || ch == '_'
                    || ch == '~';
            if (!allowed)
                return false;
        }
        return true;
    }

    private static boolean noISOCntrl(String value) {
        for (int i = 0; i < value.length(); ++i)
            if (Character.isISOControl(value.charAt(i)))
                return false;
        return true;
    }

    /*
     * A router hash is exactly one base64 identity hash; the daemon
     * re-verifies it.
     */
    static boolean isValidRouterHash(String hash) {
        if (hash == null || hash.isEmpty() || hash.length() > MAX_ROUTER_HASH) {
            return false;
        }
        for (int i = 0; i < hash.length(); ++i) {
            char ch = hash.charAt(i);
            boolean allowed = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                    || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/' || ch == '=' || ch == '-'
                    || ch == '~';
            if (!allowed) {
                return false;
            }
        }
        return true;
    }

    /** A ticket acknowledges closure only after both owners retire. */
    record BanProgress(String ticket, String phase, String closed, String admitted) {
        static BanProgress parse(String reply) {
            if (reply == null || reply.length() > 80
                    || !reply.matches("[1-9][0-9]{0,19}[|](pending|closed|failed)[|][0-9]{1,20}[|]["
                            + "0-9]{1,20}"))
                return null;
            String[] fields = reply.split("[|]", -1);
            try {
                Long.parseUnsignedLong(fields[0]);
                int order = Long.compareUnsigned(
                        Long.parseUnsignedLong(fields[2]), Long.parseUnsignedLong(fields[3]));
                if (order > 0 || (fields[1].equals("closed") && order != 0))
                    return null;
                return new BanProgress(fields[0], fields[1], fields[2], fields[3]);
            } catch (NumberFormatException malformed) {
                return null;
            }
        }
    }

    /* Accept only the exact one-character bandwidth classes. */
    static boolean isValidBandwidthClass(String value) {
        if (value == null) {
            return false;
        }
        for (String candidate : BANDWIDTH_CLASSES) {
            if (candidate.equals(value)) {
                return true;
            }
        }
        return false;
    }

    /* Share is a decimal percentage in the daemon's 0..100 range. */
    static boolean isValidShareRatio(int value) {
        return value >= 0 && value <= 100;
    }

    /* Parse a bounded percentage; return -1 when invalid. */
    static int parseShareRatio(String text) {
        if (text == null || text.isEmpty() || text.length() > 3) {
            return -1;
        }
        for (int i = 0; i < text.length(); ++i) {
            if (text.charAt(i) < '0' || text.charAt(i) > '9') {
                return -1;
            }
        }
        try {
            int value = Integer.parseInt(text);
            return isValidShareRatio(value) ? value : -1;
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    /*
     * True only for the exact success token of an administrative verb.
     */
    static boolean isOk(String outcome) {
        return "ok".equals(outcome);
    }

    /* The closed runtime logger level vocabulary. */
    static boolean isRuntimeLogLevel(String level) {
        if (level == null)
            return false;
        for (String candidate : RUNTIME_LOG_LEVELS)
            if (candidate.equals(level))
                return true;
        return false;
    }

    /* True for the typed "the name already exists" add result. */
    static boolean isExists(String outcome) {
        return "exists".equals(outcome);
    }

    /*
     * True only for the two tokens that mean a reseed job is now
     * running.
     */
    static boolean isReseedActive(String outcome) {
        return "started".equals(outcome) || "already-running".equals(outcome);
    }

    /*
     * True only for the tokens that report a real tunnel state change.
     */
    static boolean isTunnelStateChange(String outcome) {
        return "started".equals(outcome) || "stopped".equals(outcome)
                || "already-running".equals(outcome) || "already-stopped".equals(outcome);
    }

    /**
     * Decode {@code name|kind|running|endpoint|destination} rows.
     *
     * <p>Malformed, over-long and unnamed rows are skipped rather than
     * shown as partial state; the caller never sees more than {@link
     * #MAX_TUNNEL_ROWS} entries.</p>
     */
    static List<TunnelService> parseTunnelServices(String raw) {
        if (raw == null || raw.isEmpty()) {
            return Collections.emptyList();
        }
        List<TunnelService> services = new ArrayList<>();
        for (String line : raw.split("\n")) {
            if (line.isEmpty()) {
                continue;
            }
            String[] fields = line.split("\\|", -1);
            if (fields.length != 5 || !isValidTunnelName(fields[0])) {
                continue;
            }
            services.add(new TunnelService(fields[0], bound(fields[1], 16), "1".equals(fields[2]),
                    bound(fields[3], 128), bound(fields[4], 256)));
            if (services.size() >= MAX_TUNNEL_ROWS) {
                break;
            }
        }
        return services;
    }

    /* Exact lower-case built-in service id accepted by SERVICE-SET. */
    private static boolean serviceId(String value) {
        if (value == null)
            return false;
        for (String candidate : RUNTIME_SERVICE_IDS)
            if (candidate.equals(value))
                return true;
        return false;
    }

    /* Closed "<service> <on|off>" operand for the runtime toggle. */
    static boolean validServiceSet(String argument) {
        if (argument == null || argument.length() > 32)
            return false;
        String[] fields = argument.split(" ", -1);
        return fields.length == 2 && serviceId(fields[0])
                && (fields[1].equals("on") || fields[1].equals("off"));
    }

    /* Native Sybil row limit: canonical decimal 1..200. */
    static boolean validSybilLimit(String value) {
        if (value == null || value.length() > 3 || !value.matches("[1-9][0-9]{0,2}"))
            return false;
        int limit = Integer.parseInt(value);
        return limit >= 1 && limit <= MAX_SYBIL_LIMIT;
    }

    /*
     * Decode bounded id|running|configured rows. Malformed, duplicate and
     * over-limit rows are skipped; the caller never sees more than four.
     */
    static List<RuntimeServiceState> parseRuntimeServices(String raw) {
        if (raw == null || raw.isEmpty() || raw.length() > 1024)
            return Collections.emptyList();
        List<RuntimeServiceState> services = new ArrayList<>();
        for (String line : raw.split("\n")) {
            if (line.isEmpty())
                continue;
            String[] fields = line.split("\\|", -1);
            if (fields.length != 3 || !serviceId(fields[0]) || !isFlag(fields[1])
                    || !isFlag(fields[2]))
                continue;
            boolean duplicate = false;
            for (var service : services)
                if (service.id().equals(fields[0]))
                    duplicate = true;
            if (duplicate)
                continue;
            services.add(new RuntimeServiceState(
                    fields[0], fields[1].equals("1"), fields[2].equals("1")));
            if (services.size() >= MAX_RUNTIME_SERVICES)
                break;
        }
        return Collections.unmodifiableList(services);
    }

    private static boolean isFlag(String value) {
        return "0".equals(value) || "1".equals(value);
    }

    private static boolean unsignedDecimal(String value) {
        return value != null && value.matches("0|[1-9][0-9]{0,19}")
                && (value.length() < 20 || value.compareTo("18446744073709551615") <= 0);
    }

    private static boolean fixed2(String value) {
        return value != null && value.length() <= 32 && value.matches("-?[0-9]{1,13}\\.[0-9]{2}");
    }

    /*
     * Decode the bounded key=value Sybil payload. Unknown keys are
     * ignored for forward compatibility; malformed known fields reject the
     * whole record. Report rows are capped and every reason is sanitized
     * as plain text for TextView rendering.
     */
    static SybilStatus parseSybil(String raw) {
        if (raw == null || raw.length() > SYBIL_MAX_RESPONSE)
            return null;
        String available = null, enabled = null, running = null, haveReport = null;
        String blocking = null, generation = null, lastRun = null, entries = null;
        String overThreshold = null, threshold = null, listed = null, truncated = null;
        List<SybilEntry> rows = new ArrayList<>();
        boolean extraRows = false;
        for (String line : raw.split("\n")) {
            if (line.isEmpty())
                continue;
            int split = line.indexOf('=');
            if (split <= 0)
                return null;
            String key = line.substring(0, split);
            String value = line.substring(split + 1);
            switch (key) {
            case "sybil.available" -> {
                if (available != null || !isFlag(value))
                    return null;
                available = value;
            }
            case "sybil.enabled" -> {
                if (enabled != null || !isFlag(value))
                    return null;
                enabled = value;
            }
            case "sybil.running" -> {
                if (running != null || !isFlag(value))
                    return null;
                running = value;
            }
            case "sybil.have-report" -> {
                if (haveReport != null || !isFlag(value))
                    return null;
                haveReport = value;
            }
            case "sybil.blocking" -> {
                if (blocking != null || !isFlag(value))
                    return null;
                blocking = value;
            }
            case "sybil.generation" -> {
                if (generation != null || !unsignedDecimal(value))
                    return null;
                generation = value;
            }
            case "sybil.last-run" -> {
                if (lastRun != null || !unsignedDecimal(value))
                    return null;
                lastRun = value;
            }
            case "sybil.entries" -> {
                if (entries != null || !unsignedDecimal(value))
                    return null;
                entries = value;
            }
            case "sybil.overthreshold" -> {
                if (overThreshold != null || !unsignedDecimal(value))
                    return null;
                overThreshold = value;
            }
            case "sybil.threshold" -> {
                if (threshold != null || !fixed2(value))
                    return null;
                threshold = value;
            }
            case "sybil.listed" -> {
                if (listed != null || !unsignedDecimal(value))
                    return null;
                listed = value;
            }
            case "sybil.truncated" -> {
                if (truncated != null || !isFlag(value))
                    return null;
                truncated = value;
            }
            case "sybil.entry" -> {
                if (rows.size() >= MAX_SYBIL_ROWS) {
                    extraRows = true;
                    continue;
                }
                SybilEntry entry = sybilEntry(value);
                if (entry != null)
                    rows.add(entry);
            }
            default -> {
                // Unknown additive keys are ignored, never displayed.
            }
            }
        }
        if (available == null)
            return null;
        if (!available.equals("1"))
            return SybilStatus.unavailable();
        if (enabled == null || running == null || haveReport == null || blocking == null
                || generation == null || lastRun == null || entries == null || overThreshold == null
                || threshold == null)
            return null;
        boolean cut = extraRows || "1".equals(truncated);
        return new SybilStatus(true, enabled.equals("1"), running.equals("1"),
                haveReport.equals("1"), blocking.equals("1"), generation, lastRun, entries,
                overThreshold, threshold, cut, Collections.unmodifiableList(rows));
    }

    private static SybilEntry sybilEntry(String value) {
        if (value == null || value.length() > 4096)
            return null;
        String[] fields = value.split("\\|", -1);
        if (fields.length < 2 || !fields[0].matches("[A-Za-z0-9+/]{43}=") || !fixed2(fields[1]))
            return null;
        List<String> reasons = new ArrayList<>();
        for (int i = 2; i < fields.length && reasons.size() < SYBIL_MAX_REASONS; i++) {
            if (fields[i].isEmpty())
                continue;
            String reason = DisplayText.sanitize(fields[i], SYBIL_MAX_REASON_LENGTH);
            if (!reason.isEmpty())
                reasons.add(reason);
        }
        return new SybilEntry(fields[0], fields[1], Collections.unmodifiableList(reasons));
    }

    /** Freeze one review. Keep shared UDP owners on the same page. */
    static final class ServiceReview {
        static final int LIMIT = 64;
        private final List<Entry> entries;
        private final StringBuilder results = new StringBuilder(LIMIT);

        private static String key(Entry row) {
            return "udpserver".equals(row.kind()) ? row.address() : "";
        }

        ServiceReview(List<Entry> selected) {
            if (selected.isEmpty() || selected.size() > LIMIT)
                throw new IllegalArgumentException();
            var copy = new ArrayList<>(selected);
            copy.sort(java.util.Comparator.comparing(ServiceReview::key));
            entries = Collections.unmodifiableList(copy);
        }

        List<Entry> entries() {
            return entries;
        }
        String results() {
            return results.toString();
        }

        List<Entry> page() {
            int first = results.length();
            int end = Math.min(first + 16, entries.size());
            if (end < entries.size() && !key(entries.get(end)).isEmpty()) {
                while (end > first && key(entries.get(end - 1)).equals(key(entries.get(end))))
                    --end;
            }
            return entries.subList(first, end);
        }

        /** An uncertain delivery consumes the page and fences all successors. */
        boolean record(int offset, String response) {
            int count = page().size();
            if (offset != results.length() || count == 0)
                return false;
            if (response == null || response.length() != count || !response.matches("[asf]+")) {
                for (int i = 0; i < count; ++i)
                    results.append("accepted".equals(response) ? 'p' : 'u');
                while (results.length() < entries.size())
                    results.append('n');
                return false;
            }
            results.append(response);
            return true;
        }
    }

    /** Enforce the native selection limit before crossing Binder. */
    static boolean validBatch(String input) {
        if (input == null || input.length() > 535)
            return false;
        int split = input.indexOf(':');
        if (split < 0 || !input.substring(0, split).matches("start|stop|restart"))
            return false;
        String[] ids = input.substring(split + 1).split(",", -1);
        if (ids.length > 16)
            return false;
        var seen = new java.util.HashSet<String>();
        for (String id : ids)
            if (!id.matches("[0-9a-f]{32}") || !seen.add(id))
                return false;
        return true;
    }

    /** Display only the alias, authentication mode and expiry. */
    record Access(String alias, String mode, String expires, String ticket) {
        @Override
        public String toString() {
            return "LeaseAccess";
        }
    }

    static List<Access> accessList(String data) {
        if (data == null || data.length() > 1536 || !data.startsWith("v1\n")
                || !data.endsWith("\n"))
            return null;
        var entries = new ArrayList<Access>();
        var tickets = new java.util.HashSet<String>();
        var aliases = new java.util.HashSet<String>();
        String[] lines = data.split("\n", -1);
        if (lines.length > 18)
            return null;
        for (int i = 1; i < lines.length - 1; ++i) {
            String[] fields = lines[i].split("\\|", -1);
            if (fields.length != 4 || !fields[0].matches("[a-zA-Z0-9_-]{1,24}")
                    || !fields[1].matches("DH|PSK") || !fields[2].matches("[1-9][0-9]{0,19}")
                    || (fields[2].length() == 20 && fields[2].compareTo("18446744073709551615") > 0)
                    || !fields[3].matches("[0-9a-f]{32}") || !aliases.add(fields[0])
                    || !tickets.add(fields[3]))
                return null;
            entries.add(new Access(fields[0], fields[1], fields[2], fields[3]));
        }
        return Collections.unmodifiableList(entries);
    }

    record BackendTLS(String source, String result) {}

    static BackendTLS backendTLS(String data) {
        if (data == null || data.length() > 32)
            return null;
        if ("backend|off|idle".equals(data))
            return new BackendTLS("off", "idle");
        String[] parts = data.split("\\|", -1);
        if (parts.length != 3 || !parts[0].equals("backend") || !parts[1].matches("system|private")
                || !parts[2].matches(
                        "idle|setup|connect|timeout|handshake|trust|time|identity|verified"))
            return null;
        return new BackendTLS(parts[1], parts[2]);
    }

    /** Public leaf data only. No subject, file or private key. */
    record Certificate(String validity, String digest) {}

    /** Keep unsigned byte counts exact on API 29. */
    record AgentReport(String ticket, String internal, String external) {}

    static AgentReport agentReport(String data) {
        if (data == null || data.length() > 52)
            return null;
        String[] parts = data.split("\\|", -1);
        String ids = "anonymous|browser|omit|original";
        if (parts.length != 3 || !parts[0].matches("[0-9a-f]{32}") || !parts[1].matches(ids)
                || !parts[2].matches(ids))
            return null;
        return new AgentReport(parts[0], parts[1], parts[2]);
    }

    record GzipReport(String ticket, boolean enabled, String plain, String encoded) {}

    static GzipReport gzipReport(String data) {
        if (data == null || data.length() < 38 || data.length() > 76)
            return null;
        String[] parts = data.split("[|]", -1);
        if (parts.length != 4 || !parts[0].matches("[0-9a-f]{32}") || !parts[1].matches("[01]"))
            return null;
        for (int i = 2; i < 4; ++i) {
            if (!parts[i].matches("0|[1-9][0-9]{0,19}")
                    || (parts[i].length() == 20 && parts[i].compareTo("18446744073709551615") > 0))
                return null;
        }
        return new GzipReport(parts[0], parts[1].equals("1"), parts[2], parts[3]);
    }

    /** Keep the one-use ticket out of the displayed digest. */
    record ListenerReview(String ticket, String digest) {}

    static ListenerReview listenerReview(String data) {
        if (data == null || data.length() != 96 || !data.matches("[0-9a-f]{96}"))
            return null;
        return new ListenerReview(data.substring(0, 32), data.substring(32));
    }

    static Certificate certificate(String data) {
        if (data == null || data.length() > 72
                || !data.matches("(current|soon|invalid)\\|[0-9a-f]{64}"))
            return null;
        int split = data.indexOf('|');
        return new Certificate(data.substring(0, split), data.substring(split + 1));
    }

    record Entry(String name, String kind, boolean running, String local, String address,
            String ticket, boolean controllable, String offline, long postDenied, String demand) {
        Entry(String name, String kind, boolean running, String local, String address,
                String ticket, boolean controllable) {
            this(name, kind, running, local, address, ticket, controllable, "", -1, "");
        }
    }
    /** Only our server hash can be shared as a public address. */
    static String publicAddress(Entry entry) {
        if (entry == null || entry.kind() == null || entry.address() == null
                || !entry.address().matches("[a-z2-7]{51}[aq]"))
            return "";
        return switch (entry.kind()) {
            case "server", "http", "irc", "httpbidirserver", "udpserver", "streamrserver" ->
                entry.address() + ".b32.i2p";
            default -> "";
        };
    }

    /*
     * Public identity visual aids. Both payloads are strict, bounded,
     * all-or-nothing decoders that mirror the native wire contract.
     * Patterns are aids for comparison, never identity proof; the
     * dialog keeps the full public address visible. No markup, vector
     * document, embedded browser or remote resource is involved.
     */
    static final int IDENTITY_ART_LINES = 11;
    static final int IDENTITY_ART_COLUMNS = 19;
    static final int IDENTITY_ART_MAX_BYTES = 8 * 1024;
    static final int IDENTITY_ICON_PATCHES = 9;
    static final int IDENTITY_ICON_MAX_BYTES = 8 * 1024;
    static final int IDENTITY_ICON_MIN_SIZE = 16;
    static final int IDENTITY_ICON_MAX_SIZE = 512;

    /** Validated ASCII RandomArt lines; immutable once parsed. */
    record IdentityArt(String subject, String identity, List<String> lines) {
        IdentityArt {
            lines = Collections.unmodifiableList(new ArrayList<>(lines));
        }
    }

    /** One bounded polygon point in quarter-block grid units 0..4. */
    record IdentityIconPoint(int x, int y) {}

    /** One draw-ready block geometry record; vertices are immutable. */
    record IdentityIconPatch(int type, int rotation, boolean invert, boolean stroked,
            int vertexCount, List<IdentityIconPoint> vertices) {
        IdentityIconPatch {
            vertices = Collections.unmodifiableList(new ArrayList<>(vertices));
        }
    }

    /** Validated icon descriptor; patches are immutable row-major blocks. */
    record IdentityIcon(String subject, String identity, int size, int foreground, int background,
            boolean stroke, int strokeColor, List<IdentityIconPatch> patches) {
        IdentityIcon {
            patches = Collections.unmodifiableList(new ArrayList<>(patches));
        }
    }

    private static boolean identityPayloadAscii(String raw) {
        for (int i = 0; i < raw.length(); ++i) {
            char ch = raw.charAt(i);
            if (ch != '\n' && (ch < 0x20 || ch > 0x7e))
                return false;
        }
        return true;
    }

    private static boolean validIdentityFieldName(String name) {
        if (name.isEmpty() || name.length() > 64)
            return false;
        for (int i = 0; i < name.length(); ++i) {
            char ch = name.charAt(i);
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')
                        || ch == '.' || ch == '_' || ch == '-'))
                return false;
        }
        return true;
    }

    /* Mirror the native field-value unescape so escaped controls fail. */
    private static String unescapeIdentityValue(String value) {
        StringBuilder decoded = new StringBuilder(value.length());
        for (int i = 0; i < value.length(); ++i) {
            char ch = value.charAt(i);
            if (ch != '\\' || i + 1 >= value.length()) {
                decoded.append(ch);
                continue;
            }
            char next = value.charAt(++i);
            switch (next) {
            case 'n' -> decoded.append('\n');
            case 'r' -> decoded.append('\r');
            case '\\' -> decoded.append('\\');
            default -> decoded.append('\\').append(next);
            }
        }
        return decoded.toString();
    }

    private static int identityDecimal(String text, int maximum) {
        if (text == null || text.isEmpty() || text.length() > 10)
            return -1;
        if (text.length() > 1 && text.charAt(0) == '0')
            return -1;
        long value = 0;
        for (int i = 0; i < text.length(); ++i) {
            char ch = text.charAt(i);
            if (ch < '0' || ch > '9')
                return -1;
            value = value * 10 + (ch - '0');
            if (value > maximum)
                return -1;
        }
        return (int) value;
    }

    private static int identityColor(String text) {
        if (text == null || text.length() != 6)
            return -1;
        int color = 0;
        for (int i = 0; i < 6; ++i) {
            char ch = text.charAt(i);
            int digit;
            if (ch >= '0' && ch <= '9')
                digit = ch - '0';
            else if (ch >= 'a' && ch <= 'f')
                digit = ch - 'a' + 10;
            else
                return -1;
            color = (color << 4) | digit;
        }
        return color;
    }

    private static int identityBase64Index(char ch) {
        if (ch >= 'A' && ch <= 'Z')
            return ch - 'A';
        if (ch >= 'a' && ch <= 'z')
            return ch - 'a' + 26;
        if (ch >= '0' && ch <= '9')
            return ch - '0' + 52;
        if (ch == '-')
            return 62;
        if (ch == '~')
            return 63;
        return -1;
    }

    /* Same canonical identity contract as IdentityArtResponse in TuiProtocol. */
    static boolean validIdentity(String subject, String identity) {
        if (subject == null || identity == null)
            return false;
        if ("router".equals(subject)) {
            if (identity.length() != 44 || identity.charAt(43) != '=')
                return false;
            for (int i = 0; i < 43; ++i)
                if (identityBase64Index(identity.charAt(i)) < 0)
                    return false;
            return identityBase64Index(identity.charAt(42)) % 4 == 0;
        }
        if ("service".equals(subject)) {
            if (identity.length() != 52)
                return false;
            char last = identity.charAt(51);
            if (last != 'a' && last != 'q')
                return false;
            for (int i = 0; i < 52; ++i) {
                char ch = identity.charAt(i);
                if (!((ch >= 'a' && ch <= 'z') || (ch >= '2' && ch <= '7')))
                    return false;
            }
            return true;
        }
        return false;
    }

    private static boolean validIdentityArtLine(String line) {
        if (line.length() != IDENTITY_ART_COLUMNS)
            return false;
        for (int i = 0; i < line.length(); ++i) {
            char ch = line.charAt(i);
            if (ch < 0x20 || ch > 0x7e)
                return false;
        }
        return true;
    }

    /** Strictly parse an IDENTITY-ART payload; null on any malformed field. */
    static IdentityArt identityArt(String raw) {
        if (raw == null || raw.length() > IDENTITY_ART_MAX_BYTES || !raw.endsWith("\n")
                || !identityPayloadAscii(raw))
            return null;
        String[] data = raw.split("\n", -1);
        if (data.length < 2)
            return null;
        boolean haveSubject = false, haveIdentity = false, haveCount = false;
        boolean[] haveLine = new boolean[IDENTITY_ART_LINES];
        String subject = "", identity = "";
        String[] lines = new String[IDENTITY_ART_LINES];
        int fields = 0;
        for (int i = 0; i < data.length - 1; ++i) {
            String line = data[i];
            int equals = line.indexOf('=');
            if (equals <= 0 || equals > 64)
                return null;
            String name = line.substring(0, equals);
            if (!validIdentityFieldName(name))
                return null;
            String value = unescapeIdentityValue(line.substring(equals + 1));
            ++fields;
            if (fields > IDENTITY_ART_LINES + 3)
                return null;
            if (name.equals("art.subject")) {
                if (haveSubject || (!value.equals("router") && !value.equals("service")))
                    return null;
                subject = value;
                haveSubject = true;
            } else if (name.equals("art.identity")) {
                if (haveIdentity)
                    return null;
                identity = value;
                haveIdentity = true;
            } else if (name.equals("art.count")) {
                if (haveCount || !value.equals(Integer.toString(IDENTITY_ART_LINES)))
                    return null;
                haveCount = true;
            } else if (name.startsWith("art.line.")) {
                int index = identityDecimal(name.substring(9), IDENTITY_ART_LINES - 1);
                if (index < 0 || haveLine[index] || !validIdentityArtLine(value))
                    return null;
                lines[index] = value;
                haveLine[index] = true;
            } else {
                return null;
            }
        }
        if (!haveSubject || !haveIdentity || !haveCount || fields != IDENTITY_ART_LINES + 3)
            return null;
        for (boolean seen : haveLine)
            if (!seen)
                return null;
        if (!validIdentity(subject, identity))
            return null;
        return new IdentityArt(subject, identity, java.util.Arrays.asList(lines));
    }

    private static IdentityIconPatch identityIconPatch(String value) {
        if (value == null)
            return null;
        String[] tokens = value.split(",", -1);
        if (tokens.length < 5)
            return null;
        int type = identityDecimal(tokens[0], 15);
        int rotation = identityDecimal(tokens[1], 3);
        int invert = identityDecimal(tokens[2], 1);
        int stroked = identityDecimal(tokens[3], 1);
        int vertexCount = identityDecimal(tokens[4], 7);
        if (type < 0 || rotation < 0 || invert < 0 || stroked < 0 || vertexCount < 3
                || tokens.length != 5 + vertexCount)
            return null;
        var vertices = new ArrayList<IdentityIconPoint>(vertexCount);
        for (int i = 0; i < vertexCount; ++i) {
            String token = tokens[5 + i];
            if (token.length() != 3 || token.charAt(1) != ':')
                return null;
            int x = identityDecimal(token.substring(0, 1), 4);
            int y = identityDecimal(token.substring(2), 4);
            if (x < 0 || y < 0)
                return null;
            vertices.add(new IdentityIconPoint(x, y));
        }
        return new IdentityIconPatch(
                type, rotation, invert == 1, stroked == 1, vertexCount, vertices);
    }

    /** Strictly parse an IDENTITY-ICON payload; null on malformed fields. */
    static IdentityIcon identityIcon(String raw) {
        if (raw == null || raw.length() > IDENTITY_ICON_MAX_BYTES || !raw.endsWith("\n")
                || !identityPayloadAscii(raw))
            return null;
        String[] data = raw.split("\n", -1);
        if (data.length < 2)
            return null;
        boolean haveSubject = false, haveIdentity = false, haveSize = false;
        boolean haveForeground = false, haveBackground = false, haveStroke = false;
        boolean haveStrokeColor = false;
        boolean[] havePatch = new boolean[IDENTITY_ICON_PATCHES];
        IdentityIconPatch[] patches = new IdentityIconPatch[IDENTITY_ICON_PATCHES];
        String subject = "", identity = "";
        int size = 0, foreground = 0, background = 0, strokeColor = 0;
        boolean stroke = false;
        int fields = 0;
        for (int i = 0; i < data.length - 1; ++i) {
            String line = data[i];
            int equals = line.indexOf('=');
            if (equals <= 0 || equals > 64)
                return null;
            String name = line.substring(0, equals);
            if (!validIdentityFieldName(name))
                return null;
            String value = unescapeIdentityValue(line.substring(equals + 1));
            ++fields;
            if (fields > IDENTITY_ICON_PATCHES + 7)
                return null;
            if (name.equals("icon.subject")) {
                if (haveSubject || (!value.equals("router") && !value.equals("service")))
                    return null;
                subject = value;
                haveSubject = true;
            } else if (name.equals("icon.identity")) {
                if (haveIdentity)
                    return null;
                identity = value;
                haveIdentity = true;
            } else if (name.equals("icon.size")) {
                int parsed = identityDecimal(value, IDENTITY_ICON_MAX_SIZE);
                if (haveSize || parsed < IDENTITY_ICON_MIN_SIZE)
                    return null;
                size = parsed;
                haveSize = true;
            } else if (name.equals("icon.foreground") || name.equals("icon.background")
                    || name.equals("icon.strokecolor")) {
                int parsed = identityColor(value);
                if (parsed < 0)
                    return null;
                if (name.equals("icon.foreground")) {
                    if (haveForeground)
                        return null;
                    foreground = parsed;
                    haveForeground = true;
                } else if (name.equals("icon.background")) {
                    if (haveBackground)
                        return null;
                    background = parsed;
                    haveBackground = true;
                } else {
                    if (haveStrokeColor)
                        return null;
                    strokeColor = parsed;
                    haveStrokeColor = true;
                }
            } else if (name.equals("icon.stroke")) {
                if (haveStroke)
                    return null;
                if (value.equals("0"))
                    stroke = false;
                else if (value.equals("1"))
                    stroke = true;
                else
                    return null;
                haveStroke = true;
            } else if (name.startsWith("icon.patch.")) {
                int index = identityDecimal(name.substring(11), IDENTITY_ICON_PATCHES - 1);
                if (index < 0 || havePatch[index])
                    return null;
                IdentityIconPatch patch = identityIconPatch(value);
                if (patch == null)
                    return null;
                patches[index] = patch;
                havePatch[index] = true;
            } else {
                return null;
            }
        }
        if (!haveSubject || !haveIdentity || !haveSize || !haveForeground || !haveBackground
                || !haveStroke)
            return null;
        if (haveStrokeColor != stroke)
            return null;
        if (fields != IDENTITY_ICON_PATCHES + (haveStrokeColor ? 7 : 6))
            return null;
        for (boolean seen : havePatch)
            if (!seen)
                return null;
        if (!validIdentity(subject, identity))
            return null;
        for (IdentityIconPatch patch : patches)
            if (patch.stroked() != stroke)
                return null;
        return new IdentityIcon(subject, identity, size, foreground, background, stroke,
                strokeColor, java.util.Arrays.asList(patches));
    }

    /** A document read ends at cancellation or JNI handoff, once. */
    static final class ReseedRead {
        private final String ticket =
                "read-" + java.util.UUID.randomUUID().toString().replace("-", "");
        private final java.util.concurrent.atomic.AtomicBoolean open =
                new java.util.concurrent.atomic.AtomicBoolean(true);
        private final Runnable interrupt;

        ReseedRead(Runnable interrupt) {
            this.interrupt = interrupt;
        }
        String pending() {
            return open.get() ? ticket : "";
        }
        boolean handoff() {
            return open.compareAndSet(true, false);
        }
        boolean cancel(String expected) {
            if (!ticket.equals(expected) || !handoff())
                return false;
            try {
                interrupt.run();
            } catch (RuntimeException ignored) {
                // Provider cancellation is advisory. Admission is closed.
            }
            return true;
        }
    }

    record RouterTypes(String revision, int total, boolean partial, List<String> rows) {}

    private static boolean revision(String text) {
        return text.matches("[1-9][0-9]{0,19}")
                && (text.length() < 20 || text.compareTo("18446744073709551615") <= 0);
    }

    /* Canonical unsigned 64-bit revision shared with review commands. */
    static boolean validRevision(String text) {
        return text != null && revision(text);
    }

    static boolean validRouterQuery(String query) {
        if (query == null || query.length() > 64)
            return false;
        var fields = query.split(" ", -1);
        if (fields.length != 3
                || !fields[0].matches("(all|ff|v4|v6|reachable|family|fast|legacy|modern):([*"
                        + "013789]|10|11):[*014567]")
                || !fields[1].matches("0|[1-9][0-9]{0,3}"))
            return false;
        int offset = Integer.parseInt(fields[1]);
        return offset < 8192 && offset % 200 == 0
                && ((offset == 0 && fields[2].equals("0")) || revision(fields[2]));
    }

    /** Refuse stale cursors or an incomplete, non-numeric projection. */
    static RouterTypes routerTypes(String raw, int offset, String expected) {
        if (raw == null || raw.length() > 8192 || offset < 0 || offset >= 8192 || offset % 200 != 0)
            return null;
        var lines = raw.split("\n", -1);
        if (lines.length < 6 || lines.length > 206 || !lines[lines.length - 1].isEmpty()
                || !lines[0].startsWith("page.revision=")
                || !lines[1].matches("page[.]partial=[01]") || !lines[2].equals("page.stale=0")
                || !lines[3].matches("page[.]total=[0-9]{1,4}"))
            return null;
        String actual = lines[0].substring("page.revision=".length());
        if (!revision(actual)
                || (!(offset == 0 && "0".equals(expected)) && !actual.equals(expected)))
            return null;
        int total = Integer.parseInt(lines[3].substring("page.total=".length()));
        int count = lines.length - 6;
        if (total > 8192 || (offset > 0 && offset >= total)
                || count != Math.min(200, total - offset)
                || !lines[4].equals("netdb.routers.listed=" + count))
            return null;
        var rows = new ArrayList<String>(count);
        for (int i = 5; i < lines.length - 1; ++i) {
            if (!lines[i].matches("types=[0-9]{1,5}/[0-9]{1,5}/[0-9]{1,3}"))
                return null;
            String row = lines[i].substring(6);
            var parts = row.split("/");
            if (Integer.parseInt(parts[0]) > 65535 || Integer.parseInt(parts[1]) > 65535
                    || Integer.parseInt(parts[2]) > 255)
                return null;
            rows.add(row);
        }
        return new RouterTypes(
                actual, total, lines[1].endsWith("1"), Collections.unmodifiableList(rows));
    }

    record Pool(String ticket, boolean active, boolean editable, String shape) {}
    record PoolPage(boolean more, List<Pool> rows) {}

    /** Match the native PoolEdit grammar, including the inbound spare record. */
    static boolean validPoolEdit(String input) {
        if (input == null || input.length() < 44 || input.length() > 48
                || !input.matches("[0-9a-f]{32}:[1-7],[1-8],(0|-?[1-6]),(0|-?[1-7]),([1-9]|1[0-6]),"
                        + "([1-9]|1[0-6])"))
            return false;
        String[] parts = input.substring(33).split(",");
        int in = Integer.parseInt(parts[0]) + Integer.parseInt(parts[2]);
        int out = Integer.parseInt(parts[1]) + Integer.parseInt(parts[3]);
        return in >= 1 && in <= 7 && out >= 1 && out <= 8;
    }

    /** Parse the entire page before exposing any editable ticket. */
    static PoolPage pools(String raw, int offset) {
        if (raw == null || raw.length() > 4096 || offset < 0 || offset > 65535)
            return null;
        String[] lines = raw.split("\n", -1);
        if (lines.length < 4 || lines.length > 20 || !lines[lines.length - 1].isEmpty()
                || !lines[0].equals("offset=" + offset)
                || !lines[1].equals("count=" + (lines.length - 4))
                || !lines[2].matches("more=[01]"))
            return null;
        boolean more = lines[2].equals("more=1");
        if (more && (lines.length != 20 || offset + 16 > 65535))
            return null;
        var rows = new ArrayList<Pool>();
        var unique = new java.util.HashSet<String>();
        for (int i = 3; i < lines.length - 1; ++i) {
            if (!lines[i].startsWith("pool="))
                return null;
            String[] parts = lines[i].substring(5).split("\\|", -1);
            if (parts.length != 4 || !parts[0].matches("[0-9a-f]{32}") || !unique.add(parts[0])
                    || !parts[1].matches("[01]") || !parts[2].matches("[01]")
                    || !parts[3].matches("-?[0-9]{1,10}(,-?[0-9]{1,10}){5}"))
                return null;
            boolean active = parts[1].equals("1");
            boolean editable = parts[2].equals("1");
            if (editable && (!active || !validPoolEdit(parts[0] + ":" + parts[3])))
                return null;
            rows.add(new Pool(parts[0], active, editable, parts[3]));
        }
        return new PoolPage(more, Collections.unmodifiableList(rows));
    }

    record Inventory(int total, List<Entry> services) {}

    /** A truncated page never authorizes a partial selection. */
    static Inventory inventory(String raw, int offset) {
        if (raw == null || raw.length() > 8192 || !raw.endsWith("\n"))
            return null;
        String[] data = raw.split("\n", -1);
        if (data.length < 3 || !data[0].equals("offset=" + offset)
                || !data[1].matches("total=[0-9]{1,5}"))
            return null;
        int total = Integer.parseInt(data[1].substring(6));
        if (total > 65536 || offset < 0 || offset > 65535
                || data.length != 3 + Math.max(0, Math.min(16, total - offset)))
            return null;
        List<Entry> rows = new ArrayList<>();
        var tickets = new java.util.HashSet<String>();
        for (int i = 2; i < data.length - 1; ++i) {
            if (!data[i].startsWith("tunnel.service="))
                return null;
            String[] f = data[i].substring(15).replace("\\\\", "\\").split("\\|", -1);
            boolean demand = f.length == 9 && f[2].equals("1")
                    && f[1].matches("client|ircclient|tlsclient|tlsircclient|socksproxy|socksirc|"
                            + "connectclient|httpproxy")
                    && f[8].matches("active|reduced|suspended");
            if (f.length < 7 || f.length > 9
                    || (f.length == 8 && !f[7].matches("valid|soon|urgent|expired"))
                    || (f.length == 9 && !f[7].matches("online|valid|soon|urgent|expired"))
                    || (f.length == 9 && !demand
                            && (!f[1].matches("http|httpbidirserver")
                                    || !f[8].matches("0|[1-9][0-9]{0,9}")
                                    || Long.parseLong(f[8]) > 4294967295L))
                    || f[0].isEmpty() || f[0].length() > MAX_TUNNEL_NAME
                    || data[i].matches("(?s).*[\\p{Cc}\\p{Cf}].*") || !f[1].matches("[a-z]{1,24}")
                    || !f[2].matches("[01]") || f[3].length() > 128
                    || (!f[4].isEmpty() && !f[4].matches("[a-z2-7]{52}"))
                    || !f[5].matches("[0-9a-f]{32}") || !tickets.add(f[5]) || !f[6].matches("[01]")
                    || (f[1].equals("torrents") && f[6].equals("1")))
                return null;
            rows.add(new Entry(f[0], f[1], f[2].equals("1"), f[3], f[4], f[5], f[6].equals("1"),
                    f.length >= 8 ? f[7] : "", f.length == 9 && !demand ? Long.parseLong(f[8]) : -1,
                    demand ? f[8] : ""));
        }
        return new Inventory(total, Collections.unmodifiableList(rows));
    }

    record Change(String token, String name) {}
    record ReloadPage(int ticket, boolean preview, int offset, int total, List<Change> rows) {}

    /** Validate the entire bounded snapshot before offering apply. */
    static ReloadPage reloadPage(String raw, int ticket, boolean preview, int offset) {
        if (raw == null || raw.length() > 4096 || !raw.endsWith("\n"))
            return null;
        String[] data = raw.split("\n", -1);
        if (data.length < 5 || !data[0].matches("ticket=[0-9]{1,10}")
                || !data[1].equals(preview ? "preview=1" : "preview=0")
                || !data[2].equals("offset=" + offset) || !data[3].matches("total=[0-9]{1,4}"))
            return null;
        int revision;
        try {
            revision = Integer.parseInt(data[0].substring(7));
        } catch (NumberFormatException failure) {
            return null;
        }
        int total = Integer.parseInt(data[3].substring(6));
        if (revision <= 0 || (ticket != 0 && ticket != revision) || total > 2048 || offset < 0
                || offset > total || data.length != 5 + Math.min(total - offset, 16))
            return null;
        List<Change> rows = new ArrayList<>();
        for (int i = 4; i < data.length - 1; ++i) {
            int split = data[i].indexOf('|');
            if (!data[i].startsWith("item=") || split < 6)
                return null;
            String token = data[i].substring(5, split);
            String name = data[i].substring(split + 1).replace("\\\\", "\\");
            if (name.isEmpty() || name.length() > MAX_TUNNEL_NAME
                    || name.matches("(?s).*[\\p{Cc}\\p{Cf}|].*"))
                return null;
            boolean known = switch (token) {
                case "keep" -> true;
                case "add", "replace", "remove" -> preview;
                case "applied", "failed", "restored", "recovery-failed", "skipped" -> !preview;
                default -> false;
            };
            if (!known)
                return null;
            rows.add(new Change(token, name));
        }
        return new ReloadPage(revision, preview, offset, total, Collections.unmodifiableList(rows));
    }

    /**
     * Typed reseed snapshot. The fields stay strings because the daemon
     * protocol is textual and deliberately bounded; the UI converts the
     * two counters itself. {@link #UNKNOWN} is the explicit absent
     * value instead of a seven-element list whose size the caller must
     * remember to check.
     */
    record ReseedStatus(String phase, String enabled, String attempts, String succeeded,
            String lastAttemptMs, String lastSuccessMs, String lastError, String imported,
            String skipped, boolean isolated) {
        static final ReseedStatus UNKNOWN =
                new ReseedStatus("", "", "", "", "", "", "", "", "", false);

        boolean isKnown() {
            return !phase.isEmpty();
        }
    }

    /**
     * Decode the ordered fields phase, enabled, attempts, succeeded,
     * lastAttemptMs, lastSuccessMs, lastError and optional local counts.
     * An isolated job also carries a final literal isolation marker.
     * An empty or malformed record yields {@link ReseedStatus#UNKNOWN}
     * so the UI shows the unknown state instead of invented counters.
     */
    static ReseedStatus parseReseedStatus(String raw) {
        if (raw == null || raw.isEmpty() || raw.length() > 1024) {
            return ReseedStatus.UNKNOWN;
        }
        String[] fields = raw.split("\\|", -1);
        boolean isolated = (fields.length == 8 || fields.length == 10)
                && fields[fields.length - 1].equals("isolated");
        int length = fields.length - (isolated ? 1 : 0);
        boolean local = length == 9;
        if (local ? !fields[7].matches("[0-9]{1,3}") || !fields[8].matches("[0-9]{1,3}")
                  : length != 7) {
            return ReseedStatus.UNKNOWN;
        }
        return new ReseedStatus(bound(fields[0], 16), bound(fields[1], 1), bound(fields[2], 9),
                bound(fields[3], 9), bound(fields[4], 16), bound(fields[5], 16),
                bound(fields[6], 128), local ? fields[7] : "", local ? fields[8] : "", isolated);
    }

    /*
     * Decode bounded subscription rows, skipping empty or over-long
     * values.
     */
    static List<String> parseSubscriptions(String raw) {
        if (raw == null || raw.isEmpty()) {
            return Collections.emptyList();
        }
        List<String> urls = new ArrayList<>();
        for (String line : raw.split("\n")) {
            String url = line.trim();
            if (!isValidSubscriptionUrl(url)) {
                continue;
            }
            urls.add(url);
            if (urls.size() >= MAX_SUBSCRIPTION_ROWS) {
                break;
            }
        }
        return urls;
    }

    private static String bound(String value, int maximum) {
        if (value == null) {
            return "";
        }
        return DisplayText.bound(value, maximum);
    }
}
