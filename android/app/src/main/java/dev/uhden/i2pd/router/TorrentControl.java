/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentControl.
 *
 * Decoder and command builder for the bounded desktop-compatible
 * torrent control protocol. Responses are checked against their
 * declared UTF-8 length, field counts and key lengths are capped,
 * duplicate fields are rejected and magnet links are validated before
 * being embedded in a command. Tracker hints for a not-yet-created SAF
 * torrent use a creation-scoped validator that applies the same
 * I2P-only URL rules without an engine id.
 *
 */

package dev.uhden.i2pd.router;

import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/*
 * Bounded desktop-compatible torrent snapshots; no engine handles reach
 * the UI.
 */
final class TorrentControl {
    /*
     * A validation failure whose text is a UI resource. Diagnostic
     * exceptions keep their English message because they describe wire
     * data; only the cases an operator can fix carry a translated
     * message id.
     */
    static final class UserMessageException extends IllegalArgumentException {
        private final int messageRes;

        UserMessageException(int messageRes) {
            super("torrent input rejected");
            this.messageRes = messageRes;
        }

        int messageRes() {
            return messageRes;
        }
    }

    static final int MAX_IMPORT_BYTES = 8 * 1024 * 1024;
    /* Comment records one TORRENT-DETAIL response emits. */
    static final int COMMENT_PAGE = 16;
    /* Highest comment record offset the daemon accepts. */
    private static final int MAX_COMMENT_OFFSET = 255;
    /* Creation bounds shared with the daemon request parser. */
    static final int MIN_CREATE_PIECE_BYTES = 16 * 1024;
    static final int MAX_CREATE_PIECE_BYTES = 64 * 1024 * 1024;
    private static final int MAX_CREATE_TRACKER_RECORDS = 100;
    private static final int MAX_CREATE_TOKEN_LENGTH = 2048;
    static final int MAX_CREATE_COMMENT_BYTES = 1024;
    static final int MAX_CREATE_CREATED_BY_BYTES = 255;
    static final int MAX_CREATE_WEB_SEEDS = 32;
    static final int MAX_CREATE_WEB_SEED_LENGTH = 2048;
    private static final int MAX_CREATE_WEB_SEED_LIST_BYTES = 16 * 1024;
    private static final int MAX_REQUEST_LINE = 4096;
    private static final int REQUEST_PREFIX_LENGTH = "I2PDTUI/1 ".length();
    /*
     * The Binder CREATE operation carries the source URI plus up to 32
     * tracker strings. To carry optional SAF metadata through that
     * existing closed envelope without changing its opcode grammar, the
     * first tracker argument is prefixed by one of these printable
     * tokens. Their hex and URL fields survive the no-control-character
     * check and never collide with a validated I2P tracker URL. The v2
     * token separates web seeds with ';', which is outside the I2P HTTP
     * seed grammar, and is emitted only when seeds are present so older
     * commands keep the v1 form.
     */
    private static final String SAF_METADATA_FAMILY = "!openi2pd-saf-meta-";
    private static final String SAF_METADATA_PREFIX = "!openi2pd-saf-meta-v1:";
    private static final String SAF_METADATA_PREFIX_V2 = "!openi2pd-saf-meta-v2:";
    private static final String SAF_METADATA_PREFIX_V3 = "!openi2pd-saf-meta-v3:";
    private static final int MAX_SAF_ARGUMENT_LENGTH = 8192;
    static final int MAX_SAF_TRACKERS = 32;
    static final int CREATION_MESSAGE_LIMIT = 512;
    private TorrentControl() {
    }

    /**
     * Decode a bounded {@code I2PDTUI/1} snapshot into immutable
     * fields. The frame length is a UTF-8 byte count, not a Java
     * character count; enforcing it before splitting fields detects
     * truncated or extra payloads.
     *
     * @param response complete header and payload from the native
     *                 control path
     * @return parsed key/value fields, preserving their wire order
     * @throws IllegalArgumentException if the frame, fields or
     *                                  operation fail
     */
    static Map<String, String> fields(String response) {
        var snapshot = decode(response, false);
        if (snapshot.containsKey("result") || snapshot.containsKey("command.unknown"))
            throw new UserMessageException(R.string.torrent_invalid_response);
        return snapshot;
    }

    // Keep a write's fields intact until both success and refusal can
    // be bound to the reviewed transfer. A stale refusal clears marks.
    private static Map<String, String> decode(String response, boolean write) {
        if (response == null || response.length() > 262272) {
            throw new IllegalArgumentException("Invalid control response");
        }
        int newline = response.indexOf('\n');
        if (newline < 0 || newline > 128)
            throw new IllegalArgumentException("Invalid control header");
        String[] header = response.substring(0, newline).split(" ", -1);
        boolean ok = header.length == 3 && "OK".equals(header[1]);
        boolean error = header.length == 4 && "ERR".equals(header[1]);
        if ((!ok && !error) || !"I2PDTUI/1".equals(header[0])
                || !header[header.length - 1].matches("[0-9]{1,6}")
                || (error && !header[2].matches("[0-9]{1,3}"))) {
            throw new IllegalArgumentException("Invalid control header");
        }
        int size;
        try {
            size = Integer.parseInt(header[header.length - 1]);
        } catch (NumberFormatException exception) {
            throw new IllegalArgumentException("Invalid response length");
        }
        String payload = response.substring(newline + 1);
        if (size < 0 || size > 262144 || payload.getBytes(StandardCharsets.UTF_8).length != size) {
            throw new IllegalArgumentException("Invalid response length");
        }
        if (error && write) {
            // Codes 1..4 reject before dispatch. A missing Binder
            // callback also synthesizes ERR 6, even after admission.
            if (header[2].matches("[1-4]"))
                throw new UserMessageException(UiText.torrentFailure(payload));
            throw new UserMessageException(R.string.torrent_command_unknown);
        }
        if (error)
            throw new UserMessageException(UiText.torrentFailure(payload));
        Map<String, String> result = new LinkedHashMap<>();
        if (payload.isEmpty())
            return java.util.Collections.emptyMap();
        if (!payload.endsWith("\n") || payload.indexOf('\r') >= 0 || payload.indexOf('\0') >= 0)
            throw new IllegalArgumentException("Invalid control payload");
        int limit = write ? 32 : 16384;
        for (String line : payload.substring(0, payload.length() - 1).split("\n", limit + 1)) {
            int equals = line.indexOf('=');
            if (equals <= 0 || equals > 64 || result.size() >= limit) {
                throw new IllegalArgumentException("Invalid response field");
            }
            String key = line.substring(0, equals);
            if (!validFieldName(key))
                throw new IllegalArgumentException("Invalid response field");
            if (result.put(key, unescape(line.substring(equals + 1))) != null) {
                throw new IllegalArgumentException("Duplicate response field");
            }
        }
        return java.util.Collections.unmodifiableMap(result);
    }

    private static boolean validFieldName(String name) {
        for (int i = 0; i < name.length(); ++i) {
            char ch = name.charAt(i);
            if (!(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z')
                    && !(ch >= '0' && ch <= '9') && ch != '.' && ch != '-' && ch != '_')
                return false;
        }
        return true;
    }

    // The native read verbs return a snapshot. All writes, including
    // imports through the document broker, require a matching receipt.
    static Map<String, String> reply(String request, String response) {
        if (request == null || request.length() > MAX_REQUEST_LINE)
            throw new UserMessageException(R.string.torrent_command_unknown);
        String[] parts = request.split(" ", 4);
        return switch (parts[0]) {
            case "TORRENT-TUNNELS", "TORRENTS", "TORRENT-PAGE", "TORRENT-MAGNET",
                    "TORRENT-DETAIL", "TORRENT-SESSION", "TORRENT-DHT" -> fields(response);
            case "TORRENT-START", "TORRENT-STOP", "TORRENT-PAUSE", "TORRENT-RESUME",
                    "TORRENT-REANNOUNCE", "TORRENT-RECHECK", "TORRENT-REMOVE", "TORRENT-POLICY",
                    "TORRENT-TRACKER-EDIT", "TORRENT-TRACKER-ADD", "TORRENT-TRACKER-REMOVE",
                    "TORRENT-COMMENTS", "TORRENT-COMMENT-ADD", "TORRENT-COMMENT-HIDE",
                    "TORRENT-COMMENT-UNHIDE", "TORRENT-FILE-SET", "TORRENT-FILES-SET",
                    "TORRENT-FILE-PRIORITY", "TORRENT-META-COMMENT", "TORRENT-META-CREATED-BY" -> {
                if (parts.length < 3 || !positiveId(parts[2]))
                    throw new UserMessageException(R.string.torrent_command_unknown);
                yield receipt(parts[1], response, parts[2], false);
            }
            case "TORRENT-START-ALL", "TORRENT-STOP-ALL", "TORRENT-REANNOUNCE-ALL",
                    "TORRENT-REMOVE-ALL", "TORRENT-BATCH", "TORRENT-STARTUP", "TORRENT-IDLE",
                    "TORRENT-LIMITS", "TORRENT-LIMITS-SET", "TORRENT-LIMITS-SAVE",
                    "TORRENT-CATALOG", "TORRENT-FETCH", "TORRENT-FETCH-CANCEL",
                    "TORRENT-CREATE", "TORRENT-CREATE-V1", "TORRENT-CREATE-V2",
                    "TORRENT-CREATE-V3", "TORRENT-CREATE-CANCEL" -> {
                if (parts.length < 2)
                    throw new UserMessageException(R.string.torrent_command_unknown);
                yield receipt(parts[1], response, "0", "TORRENT-BATCH".equals(parts[0]));
            }
            case "TORRENT-ADD-MAGNET", "TORRENT-FETCH-CONFIRM" -> {
                if (parts.length < 3)
                    throw new UserMessageException(R.string.torrent_command_unknown);
                yield receipt(parts[1], response);
            }
            default -> throw new UserMessageException(R.string.torrent_command_unknown);
        };
    }

    private static boolean positiveId(String id) {
        return id != null && id.matches("[1-9][0-9]{0,9}") && Long.parseLong(id) <= Integer.MAX_VALUE;
    }

    // Imports allocate an ID on success and carry zero on refusal.
    static Map<String, String> receipt(String tunnel, String response) {
        return receipt(tunnel, response, null, false);
    }

    private static Map<String, String> receipt(
            String tunnel, String response, String expectedId, boolean batch) {
        final Map<String, String> result;
        try {
            result = decode(response, true);
        } catch (UserMessageException refusal) {
            throw refusal;
        } catch (IllegalArgumentException malformed) {
            throw new UserMessageException(R.string.torrent_command_unknown);
        }
        boolean ok = "ok".equals(result.get("result"));
        boolean error = "error".equals(result.get("result"));
        String id = result.get("id");
        boolean matches = expectedId != null ? expectedId.equals(id)
                : ok ? positiveId(id) : "0".equals(id);
        boolean hasBatch = result.containsKey("batch.outcomes") || result.containsKey("batch.failed")
                || result.containsKey("batch.revision");
        if ((!ok && !error) || !matches || !("0".equals(tunnel) || positiveId(tunnel))
                || !tunnel.equals(result.get("tunnel")) || result.containsKey("admin")
                || result.containsKey("code") || result.containsKey("outcome")
                || hasBatch != (batch && ok)
                || (result.containsKey("page.stale")
                        && (!error || expectedId == null || !"1".equals(result.get("page.stale")))))
            throw new UserMessageException(R.string.torrent_command_unknown);
        if (result.containsKey("command.unknown")
                || "command outcome unknown".equals(result.get("message")))
            throw new UserMessageException(R.string.torrent_command_unknown);
        if (error) {
            if (result.containsKey("page.stale"))
                throw new UserMessageException(R.string.torrent_page_stale);
            throw new UserMessageException(UiText.torrentFailure(result.get("message")));
        }
        return result;
    }

    /** A check is scoped to the current detail page and instance. */
    record Check(long generation, boolean active, int total, int done, int invalid, int errors) {
        static Check read(Map<String, String> fields) {
            long job = Long.parseLong(fields.getOrDefault("detail.checkJob", "0"));
            if (job == 0)
                return null;
            boolean running = switch (fields.getOrDefault("detail.checkActive", "")) {
                case "0" -> false;
                case "1" -> true;
                default ->
                    throw new UserMessageException(R.string.torrent_operation_failed_generic);
            };
            int total = Integer.parseInt(fields.getOrDefault("detail.checkTotal", "-1"));
            int done = Integer.parseInt(fields.getOrDefault("detail.checkDone", "-1"));
            int invalid = Integer.parseInt(fields.getOrDefault("detail.checkInvalid", "-1"));
            int errors = Integer.parseInt(fields.getOrDefault("detail.checkErrors", "-1"));
            if (job < 0 || total < 0 || total > 1048576 || done < 0 || done > total || invalid < 0
                    || invalid > done || errors < 0 || errors > done - invalid)
                throw new UserMessageException(R.string.torrent_operation_failed_generic);
            return new Check(job, running, total, done, invalid, errors);
        }

        boolean follows(Check earlier) {
            return earlier.active && generation == earlier.generation && total == earlier.total
                    && done >= earlier.done && invalid >= earlier.invalid
                    && errors >= earlier.errors;
        }
    }

    /** A preview job belongs to a specific session and expires in the engine. */
    record Fetch(long job, String phase, String host, String hash, int bytes, long payload) {
        static Fetch read(Map<String, String> fields) {
            long job = Long.parseLong(fields.getOrDefault("fetch.job", "0"));
            String phase = fields.getOrDefault("fetch.phase", "");
            String host = fields.getOrDefault("fetch.host", "");
            String hash = fields.getOrDefault("fetch.hash", "");
            int bytes = Integer.parseInt(fields.getOrDefault("fetch.bytes", "0"));
            long payload = Long.parseLong(fields.getOrDefault("fetch.payload", "0"));
            if (job <= 0 || !phase.matches("idle|failed|reading|ready") || host.length() > 253
                    || (!"idle".equals(phase) && !host.matches("[A-Za-z0-9.-]+[.][iI]2[pP]"))
                    || ("ready".equals(phase)
                            && (!hash.matches("[a-f0-9]{40}") || payload < 0 || bytes <= 0
                                    || bytes > 8388608)))
                throw new UserMessageException(R.string.torrent_fetch_failed);
            return new Fetch(job, phase, host, hash, bytes, payload);
        }

        String start(int tunnel, String resource) {
            if (tunnel < 0 || resource == null || resource.length() > 2048
                    || !resource.matches(
                            "http://[A-Za-z0-9.-]+[.][iI]2[pP](:[0-9]{1,5})?/[A-Za-z0-9._~%/-]*"))
                throw new UserMessageException(R.string.torrent_fetch_invalid);
            return "TORRENT-FETCH " + tunnel + " " + job + " " + resource;
        }

        String finish(int tunnel, boolean confirm) {
            if (tunnel < 0 || (confirm && !"ready".equals(phase)))
                throw new UserMessageException(R.string.torrent_fetch_failed);
            return (confirm ? "TORRENT-FETCH-CONFIRM " : "TORRENT-FETCH-CANCEL ") + tunnel + " "
                    + job;
        }
    }

    /*
     * Bounded engine creation snapshot. Numeric fields are clamped so a
     * malformed or foreign reply cannot overflow the display, and done
     * counts never exceed their totals.
     */
    record Creation(boolean pending, boolean success, int torrentId, long bytesDone,
            long totalBytes, long filesDone, long totalFiles, String message) {
        static Creation read(Map<String, String> fields) {
            boolean pending = flag(fields.get("creation.pending"));
            boolean success = flag(fields.get("creation.success"));
            int torrentId = boundedInt(fields.get("creation.torrentId"));
            long totalBytes = boundedLong(fields.get("creation.totalBytes"));
            long bytesDone = Math.min(boundedLong(fields.get("creation.bytesDone")), totalBytes);
            long totalFiles = boundedLong(fields.get("creation.totalFiles"));
            long filesDone = Math.min(boundedLong(fields.get("creation.filesDone")), totalFiles);
            String message = DisplayText.bound(
                    fields.getOrDefault("creation.message", ""), CREATION_MESSAGE_LIMIT);
            return new Creation(pending, success, torrentId, bytesDone, totalBytes, filesDone,
                    totalFiles, message == null ? "" : message);
        }

        boolean cancelled() {
            return !pending && !success
                    && ("creation cancelled".equals(message)
                            || "creation cancelled by shutdown".equals(message));
        }

        private static boolean flag(String value) {
            return "1".equals(value) || "true".equals(value);
        }

        private static long boundedLong(String value) {
            if (value == null || value.isEmpty())
                return 0;
            long result = 0;
            for (int i = 0; i < value.length(); ++i) {
                char c = value.charAt(i);
                if (c < '0' || c > '9')
                    return 0;
                int digit = c - '0';
                if (result > (Long.MAX_VALUE - digit) / 10)
                    return Long.MAX_VALUE;
                result = result * 10 + digit;
            }
            return result;
        }

        private static int boundedInt(String value) {
            long parsed = boundedLong(value);
            return parsed > Integer.MAX_VALUE ? Integer.MAX_VALUE : (int) parsed;
        }
    }

    /** A local label never grants permission to use a private tracker. */
    record CatalogEntry(int id, String scope, String label, String endpoint) {
        CatalogEntry {
            if (id < 0 || id > 16 || label == null || label.isEmpty()
                    || label.getBytes(java.nio.charset.StandardCharsets.UTF_8).length > 48
                    || label.codePoints().anyMatch(c
                            -> c <= 32 || (c >= 127 && c <= 160) || (c >= 0x2000 && c <= 0x207f)
                                    || c == 0xfeff || c == 0x61c || "@?#=:/\\".indexOf(c) >= 0)
                    || !("manual".equals(scope) || "private".equals(scope)
                            || "common".equals(scope)))
                throw new UserMessageException(R.string.torrent_catalog_error);
            Catalog.validate(endpoint);
        }

        boolean allows(boolean restricted) {
            return "manual".equals(scope) || "private".equals(scope) == restricted;
        }

        private static int port(java.net.URI uri) {
            return uri.getPort() > 0                             ? uri.getPort()
                    : "http".equalsIgnoreCase(uri.getScheme()) ? 80
                                                                 : 6969;
        }

        boolean matches(String tracker) {
            var a = java.net.URI.create(endpoint);
            var b = java.net.URI.create(tracker);
            return a.getScheme().equalsIgnoreCase(b.getScheme())
                    && a.getHost().equalsIgnoreCase(b.getHost()) && port(a) == port(b)
                    && a.getRawPath().equals(b.getRawPath());
        }
    }

    /** Only common entries are defaults for future public transfers. */
    record Catalog(
            long revision, java.util.List<CatalogEntry> entries, boolean pending, boolean failed) {
        private static void validate(String endpoint) {
            validateTracker(endpoint);
            if (endpoint.length() > 384
                    || !(endpoint.startsWith("http://") || endpoint.startsWith("udp://")))
                throw new IllegalArgumentException("Invalid catalog endpoint");
            int slash = endpoint.indexOf('/', endpoint.indexOf("://") + 3);
            String path = slash < 0 ? "" : endpoint.substring(slash);
            if (!("/announce".equals(path) || "/".equals(path)) || endpoint.indexOf('?') >= 0)
                throw new IllegalArgumentException("Invalid catalog path");
        }

        static Catalog read(Map<String, String> fields) {
            long revision = Long.parseLong(fields.getOrDefault("catalog.revision", "0"));
            int count = Integer.parseInt(fields.getOrDefault("catalog.count", "-1"));
            if (revision <= 0 || count < 0 || count > 16)
                throw new UserMessageException(R.string.torrent_catalog_pending);
            var entries = new java.util.ArrayList<CatalogEntry>();
            for (int i = 0; i < count; ++i) {
                String key = "catalog." + i;
                int id = Integer.parseInt(fields.getOrDefault(key + ".id", "0"));
                var entry = new CatalogEntry(id, fields.get(key + ".scope"),
                        fields.get(key + ".label"), fields.get(key));
                if (id == 0
                        || entries.stream().anyMatch(
                                old -> old.id() == id || old.label().equals(entry.label())))
                    throw new UserMessageException(R.string.torrent_catalog_error);
                entries.add(entry);
            }
            return new Catalog(revision, java.util.Collections.unmodifiableList(entries),
                    !"0".equals(fields.get("catalog.pending")),
                    "1".equals(fields.get("catalog.error")));
        }

        String put(int tunnel, CatalogEntry entry) {
            if (tunnel < 0 || pending || (entry.id() == 0 && entries.size() >= 16)
                    || (entry.id() != 0
                            && entries.stream().noneMatch(old -> old.id() == entry.id()))
                    || entries.stream().anyMatch(old
                            -> old.id() != entry.id()
                                    && (old.label().equals(entry.label())
                                            || old.matches(entry.endpoint()))))
                throw new UserMessageException(R.string.torrent_catalog_error);
            return "TORRENT-CATALOG " + tunnel + " " + revision + " put " + entry.id() + " "
                    + entry.scope() + " " + entry.label() + " " + entry.endpoint();
        }

        void checkSelection(String[] trackers, boolean restricted, long selectedRevision) {
            if (pending || selectedRevision != revision)
                throw new UserMessageException(R.string.torrent_page_stale);
            for (String tracker : trackers) {
                creationTracker(tracker);
                for (var entry : entries)
                    if (entry.matches(tracker) && !entry.allows(restricted))
                        throw new UserMessageException(R.string.torrent_catalog_error);
            }
        }

        String edit(int tunnel, int index, String endpoint) {
            if (tunnel < 0 || pending || index < -2 || index >= entries.size())
                throw new UserMessageException(R.string.torrent_catalog_pending);
            String prefix = "TORRENT-CATALOG " + tunnel + " " + revision + " ";
            if (index == -1) {
                validate(endpoint);
                return prefix + "add " + endpoint;
            }
            return prefix + (index == -2 ? "reset" : "remove " + index);
        }
    }

    /** A session-scoped toggle with a closed set of demand labels. */
    record IdlePolicy(long revision, boolean available, boolean enabled, int stateLabel) {
        private static boolean flag(Map<String, String> fields, String key) {
            return switch (fields.getOrDefault("session." + key, "")) {
                case "0" -> false;
                case "1" -> true;
                default -> throw new IllegalArgumentException("Invalid idle flag");
            };
        }

        static IdlePolicy read(Map<String, String> fields) {
            long revision = Long.parseLong(fields.getOrDefault("session.idleRevision", "0"));
            if (revision <= 0)
                throw new IllegalArgumentException("Invalid idle revision");
            int state = switch (fields.getOrDefault("session.demand", "")) {
                case "active" -> R.string.torrent_idle_active;
                case "reduced" -> R.string.torrent_idle_reduced;
                case "suspended" -> R.string.torrent_idle_suspended;
                default -> throw new IllegalArgumentException("Invalid idle state");
            };
            return new IdlePolicy(
                    revision, flag(fields, "idleAvailable"), flag(fields, "idleEnabled"), state);
        }

        String toggle(int tunnel) {
            if (tunnel < 0 || (!enabled && !available))
                throw new UserMessageException(R.string.torrent_idle_unavailable);
            return "TORRENT-IDLE " + tunnel + " " + revision + (enabled ? " off" : " on");
        }
    }

    /** Aggregate only. Older daemon snapshots omit both fields. */
    record ProtocolRefusals(String total, int seconds) {
        static ProtocolRefusals read(Map<String, String> fields) {
            String total = fields.get("session.protocolRejected");
            String seconds = fields.get("session.protocolWindowSeconds");
            if (total == null && seconds == null)
                return null;
            if (total == null || !total.matches("[0-9]{1,20}") || seconds == null
                    || !seconds.matches("[1-9][0-9]{0,4}"))
                throw new UserMessageException(R.string.torrent_limits_invalid);
            Long.parseUnsignedLong(total);
            return new ProtocolRefusals(total, Integer.parseInt(seconds));
        }
    }

    /** No metric group on older snapshots, otherwise require it whole. */
    record PeerBudget(int ceiling, int minimum, int maximum, String sent, String rejected) {
        static PeerBudget read(Map<String, String> fields, boolean session) {
            String prefix = session ? "session." : "detail.";
            String sent = fields.get(prefix + "metadataUploaded");
            String rejected = fields.get(prefix + "metadataRejected");
            String cap = fields.get(session ? "session.peerCeiling" : "detail.effectivePeers");
            String min = session ? fields.get("session.minEffective") : cap;
            String max = session ? fields.get("session.maxEffective") : cap;
            if (sent == null && rejected == null && cap == null && min == null && max == null)
                return null;
            if (sent == null || !sent.matches("[0-9]{1,20}") || rejected == null
                    || !rejected.matches("[0-9]{1,20}"))
                throw new UserMessageException(R.string.torrent_limits_invalid);
            Long.parseUnsignedLong(sent);
            Long.parseUnsignedLong(rejected);
            int ceiling = SessionLimits.number(cap, 1, 40);
            int low = SessionLimits.number(min, 0, ceiling);
            int high = SessionLimits.number(max, low, low == 0 ? 0 : ceiling);
            return new PeerBudget(ceiling, low, high, sent, rejected);
        }

        String update(int tunnel, long revision, boolean persist, String down, String up,
                String slots, String peers) {
            if (revision <= 0 || tunnel < 0)
                throw new UserMessageException(R.string.torrent_limits_invalid);
            int requested;
            try {
                requested = SessionLimits.number(peers, 1, 40);
            } catch (UserMessageException invalid) {
                throw new UserMessageException(R.string.torrent_limits_peers);
            }
            return (persist ? "TORRENT-LIMITS-SAVE " : "TORRENT-LIMITS-SET ") + tunnel + " "
                    + revision + " " + SessionLimits.number(down, 0, 1048576) + " "
                    + SessionLimits.number(up, 0, 1048576) + " "
                    + SessionLimits.number(slots, 1, 200) + " " + requested;
        }
    }

    /** A validated session snapshot, including the current grant count. */
    record SessionLimits(int down, int up, int slots, int active) {
        static String startup(int tunnel, long revision, String value) {
            if (tunnel < 0 || revision <= 0)
                throw new UserMessageException(R.string.torrent_limits_invalid);
            String policy = switch (value) {
                case "pause", "history-on", "history-off" -> value;
                default -> Integer.toString(number(value, 0, 1440));
            };
            return "TORRENT-STARTUP " + tunnel + " " + revision + " " + policy;
        }

        static String save(int tunnel, long revision, String down, String up, String slots) {
            if (revision <= 0 || tunnel < 0)
                throw new UserMessageException(R.string.torrent_limits_invalid);
            return "TORRENT-LIMITS-SAVE " + tunnel + " " + revision + " " + number(down, 0, 1048576)
                    + " " + number(up, 0, 1048576) + " " + number(slots, 1, 200);
        }

        static SessionLimits read(Map<String, String> fields) {
            int slots = number(fields.get("session.uploadSlots"), 1, 200);
            return new SessionLimits(number(fields.get("session.downloadKiB"), 0, 1048576),
                    number(fields.get("session.uploadKiB"), 0, 1048576), slots,
                    number(fields.get("session.activeUploadSlots"), 0, slots));
        }

        private static int number(String text, int min, int max) {
            if (text == null || !text.matches("[0-9]{1,7}"))
                throw new UserMessageException(R.string.torrent_limits_invalid);
            int value = Integer.parseInt(text);
            if (value < min || value > max)
                throw new UserMessageException(R.string.torrent_limits_invalid);
            return value;
        }

        static String command(int tunnel, String download, String upload, String slots) {
            if (tunnel < 0)
                throw new UserMessageException(R.string.torrent_limits_invalid);
            return "TORRENT-LIMITS " + tunnel + " " + number(download, 0, 1048576) + " "
                    + number(upload, 0, 1048576) + " " + number(slots, 1, 200);
        }
    }

    /** Consent binds to the displayed authority and torrent instance. */
    record WebSource(long revision, String host, boolean enabled, boolean active) {
        static WebSource read(Map<String, String> fields) {
            String host = fields.getOrDefault("detail.webHost", "");
            long revision = Long.parseLong(fields.getOrDefault("detail.policyRevision", "0"));
            if (revision <= 0 || !"0".equals(fields.get("detail.private")) || !validWebHost(host))
                throw new UserMessageException(R.string.torrent_web_unavailable);
            return new WebSource(revision, host, TransferPolicy.flag(fields, "webEnabled"),
                    TransferPolicy.flag(fields, "webActive"));
        }

        String toggle(int tunnel, String id) {
            selection(tunnel, id);
            return "TORRENT-POLICY " + tunnel + " " + id + " " + revision
                    + (enabled ? " web-off" : " web-on");
        }
    }

    /** A redacted HTTP source from one revision of a public torrent. */
    record WebChoice(long revision, int slot, String host, long retrySeconds, boolean enabled,
            boolean active) {
        static WebChoice read(Page page, Map<String, String> fields, int index) {
            WebSource current = WebSource.read(fields);
            int selected = Integer.parseInt(fields.getOrDefault("detail.webSlot", "0"));
            int total = Integer.parseInt(fields.getOrDefault("detail.webTotal", "0"));
            String prefix = "web." + index + ".";
            String host = fields.getOrDefault(prefix + "host", "");
            int slot = Integer.parseInt(fields.getOrDefault(prefix + "slot", "0"));
            long retry = Long.parseLong(fields.getOrDefault(prefix + "retry", "-1"));
            if (page.section() != Section.WEB || current.revision() != page.revision()
                    || selected <= 0 || selected > total || total != page.total() || total > 32
                    || index < 0 || index >= page.count() || retry < 0
                    || slot != page.offset() + index + 1 || !validWebHost(host)
                    || (slot == selected && !current.host().equals(host)))
                throw new UserMessageException(R.string.torrent_invalid_response);
            return new WebChoice(page.revision(), slot, host, retry,
                    slot == selected && current.enabled(), slot == selected && current.active());
        }

        String command(int tunnel, String id) {
            selection(tunnel, id);
            if (revision <= 0 || slot <= 0 || slot > 32)
                throw new IllegalArgumentException("Invalid web source");
            return "TORRENT-POLICY " + tunnel + " " + id + " " + revision
                    + (enabled ? " web-off" : " web-select " + slot);
        }
    }

    private static boolean validWebHost(String host) {
        return host.length() <= 259 && host.matches("[A-Za-z0-9.-]+[.][iI]2[pP](:[0-9]{1,5})?");
    }

    /** Local settings edits are bound to one observed transfer revision. */
    record TransferPolicy(long revision, boolean sequential, boolean history, String session,
            String uploaded, String hour, String added, String completed, boolean pending,
            boolean failed) {
        private static boolean flag(Map<String, String> fields, String key) {
            return switch (fields.getOrDefault("detail." + key, "")) {
                case "0" -> false;
                case "1" -> true;
                default -> throw new IllegalArgumentException("Invalid transfer flag");
            };
        }

        private static String counter(Map<String, String> fields, String key) {
            String value = fields.getOrDefault("detail." + key, "");
            if (!value.matches("[0-9]{1,20}"))
                throw new IllegalArgumentException("Invalid transfer count");
            Long.parseUnsignedLong(value);
            return value;
        }

        static TransferPolicy read(Map<String, String> fields) {
            long revision = Long.parseLong(fields.getOrDefault("detail.policyRevision", "0"));
            if (revision <= 0)
                throw new UserMessageException(R.string.torrent_page_stale);
            return new TransferPolicy(revision, flag(fields, "inOrder"),
                    flag(fields, "historyEnabled"), counter(fields, "uploaded"),
                    counter(fields, "uploadedHistory"), counter(fields, "activityHour"),
                    counter(fields, "addedHour"), counter(fields, "completedHour"),
                    flag(fields, "settingsPending"), flag(fields, "settingsError"));
        }

        String commentView(int tunnel, String id, boolean text, boolean ratings) {
            selection(tunnel, id);
            if (revision <= 0)
                throw new UserMessageException(R.string.torrent_page_stale);
            int mask = (text ? 1 : 0) | (ratings ? 2 : 0);
            return "TORRENT-POLICY " + tunnel + " " + id + " " + revision + " comment-view " + mask;
        }

        String rate(int tunnel, String id, String comment, int rating) {
            selection(tunnel, id);
            validateCommentId(comment);
            if (revision <= 0 || rating < 0 || rating > 5)
                throw new IllegalArgumentException("Invalid rating");
            return "TORRENT-POLICY " + tunnel + " " + id + " " + revision + " rating " + comment
                    + " " + rating;
        }

        String command(int tunnel, String id, int choice) {
            selection(tunnel, id);
            String action = switch (choice) {
                case 0 -> sequential ? "sequence-off" : "sequence-on";
                case 1 -> history ? "history-off" : "history-on";
                case 2 -> "history-clear";
                default -> throw new IllegalArgumentException("Invalid transfer setting");
            };
            return "TORRENT-POLICY " + tunnel + " " + id + " " + revision + " " + action;
        }
    }

    enum Section {
        LIST("list", "torrent"),
        FILES("files", "file"),
        PEERS("peers", "peer"),
        TRACKERS("trackers", "tracker"),
        WEB("web", "web");

        final String token;
        final String row;
        Section(String token, String row) {
            this.token = token;
            this.row = row;
        }

        String query(int tunnel, String id, int offset, long revision) {
            if (tunnel < 0 || offset < 0 || revision < 0 || (offset > 0 && revision == 0))
                throw new IllegalArgumentException("Invalid page target");
            if (this != LIST)
                selection(tunnel, id);
            else if (!"0".equals(id))
                throw new IllegalArgumentException("Invalid list target");
            return "TORRENT-PAGE " + tunnel + " " + id + " " + token + " " + offset + " 16 "
                    + revision;
        }
    }

    /** Preserve wire order for ordered pages. Legacy callers may sort locally. */
    static java.util.List<TorrentRow> visible(
            Map<String, String> fields, int count, String filter, boolean byName) {
        if (count < 0 || count > 16 || filter.length() > 256)
            throw new IllegalArgumentException("Invalid list filter");
        String term = filter.toLowerCase(java.util.Locale.ROOT);
        var visible = new java.util.ArrayList<TorrentRow>();
        var seen = new java.util.HashSet<String>();
        for (int i = 0; i < count; ++i) {
            var row = TorrentRow.from(fields, "torrent." + i + ".");
            selection(0, row.id());
            if (!Integer.toString(Integer.parseInt(row.id())).equals(row.id())
                    || !seen.add(row.id()))
                throw new IllegalArgumentException("Invalid list ID");
            if (row.name().toLowerCase(java.util.Locale.ROOT).contains(term)
                    || row.hash().toLowerCase(java.util.Locale.ROOT).contains(term))
                visible.add(row);
        }
        if (byName)
            visible.sort(java.util.Comparator.comparing(
                    TorrentRow::name, String.CASE_INSENSITIVE_ORDER));
        return visible;
    }

    enum Outcome {
        ACCEPTED,
        UNCHANGED,
        MISSING,
        BUSY,
        BLOCKED,
        UNKNOWN;

        boolean confirmed() {
            return this == ACCEPTED || this == UNCHANGED;
        }
    }

    /** Freeze marked owners before opening the confirmation dialog. */
    record Batch(int tunnel, long revision, boolean start, java.util.Set<String> ids) {
        Batch {
            if (revision <= 0 || ids.isEmpty() || ids.size() > 16)
                throw new IllegalArgumentException("Invalid batch");
            var ordered = new java.util.TreeSet<String>(
                    java.util.Comparator.comparingInt(Integer::parseInt));
            for (String id : ids) {
                selection(tunnel, id);
                if (!Integer.toString(Integer.parseInt(id)).equals(id))
                    throw new IllegalArgumentException("Invalid batch ID");
                ordered.add(id);
            }
            ids = java.util.Collections.unmodifiableSet(ordered);
        }

        boolean current(int session, long version, java.util.Set<String> marked) {
            return tunnel == session && revision == version && ids.equals(marked);
        }

        String command() {
            StringBuilder command = new StringBuilder("TORRENT-BATCH ")
                                            .append(tunnel)
                                            .append(' ')
                                            .append(revision)
                                            .append(start ? " start" : " stop");
            for (String id : ids)
                command.append(' ').append(id);
            return command.toString();
        }

        /** Require every ID in numeric order before clearing any mark. */
        Map<String, Outcome> report(Map<String, String> fields) {
            String wire = fields.getOrDefault("batch.outcomes", "");
            if (!"ok".equals(fields.get("result"))
                    || !Integer.toString(tunnel).equals(fields.get("tunnel"))
                    || !Long.toString(revision).equals(fields.get("batch.revision"))
                    || wire.length() > 512)
                throw new UserMessageException(R.string.torrent_unconfirmed);
            String[] items = wire.split(" ", -1);
            if (items.length != ids.size())
                throw new UserMessageException(R.string.torrent_unconfirmed);
            var results = new LinkedHashMap<String, Outcome>();
            var failed = new java.util.StringJoiner(" ");
            for (String id : ids) {
                String item = items[results.size()];
                if (!item.startsWith(id + ":"))
                    throw new UserMessageException(R.string.torrent_unconfirmed);
                results.put(id, switch (item.substring(id.length() + 1)) {
                    case "accepted" -> Outcome.ACCEPTED;
                    case "unchanged" -> Outcome.UNCHANGED;
                    case "missing" -> Outcome.MISSING;
                    case "busy" -> Outcome.BUSY;
                    case "blocked" -> Outcome.BLOCKED;
                    case "unknown" -> Outcome.UNKNOWN;
                    default -> throw new UserMessageException(R.string.torrent_unconfirmed);
                });
                if (!results.get(id).confirmed())
                    failed.add(id);
            }
            // The summary is omitted only when every ID succeeded.
            // Do not clear any mark if the two reports disagree.
            if (failed.length() == 0 ? fields.containsKey("batch.failed")
                                     : !failed.toString().equals(fields.get("batch.failed")))
                throw new UserMessageException(R.string.torrent_unconfirmed);
            return java.util.Collections.unmodifiableMap(results);
        }
    }

    static String batch(int tunnel, long revision, boolean start, java.util.Set<String> ids) {
        return new Batch(tunnel, revision, start, ids).command();
    }

    /** Bind a list response to its original tunnel and page window. */
    record ListQuery(int tunnel, int offset, long revision, long cursor) {
        ListQuery(int tunnel, int offset, long revision) {
            this(tunnel, offset, revision, 0);
        }

        // Send the filter only once, outside the printable query record.
        String ordered(String order, boolean descending, String filter) {
            if (!order.matches("id|name|status|progress|down|up|peers|size|ratio") || cursor < 0
                    || (cursor == 0 ? revision != 0 || offset != 0
                                    : revision <= 0 || !filter.isEmpty())
                    || !validFilter(filter))
                throw new IllegalArgumentException("Invalid list query");
            return command() + " " + cursor + " " + order + (descending ? " desc" : " asc")
                    + (filter.isEmpty() ? "" : " " + filter);
        }

        static boolean validFilter(String filter) {
            return filter.length() <= 256
                    && filter.getBytes(java.nio.charset.StandardCharsets.UTF_8).length <= 256
                    && filter.chars().noneMatch(Character::isISOControl);
        }

        long resultCursor(Map<String, String> fields, Page page) {
            long result = Long.parseLong(fields.getOrDefault("page.cursor", "0"));
            boolean stale = "1".equals(fields.get("page.stale"));
            if (stale ? cursor == 0 || result != 0 || page.total() != 0
                      : result <= 0 || (cursor != 0 && result != cursor))
                throw new IllegalArgumentException("Invalid list cursor");
            return result;
        }

        static int jump(int number, int total) {
            if (number <= 0 || total <= 0 || number - 1 > (total - 1) / 16)
                throw new IllegalArgumentException("Invalid page number");
            return (number - 1) * 16;
        }

        String command() {
            return Section.LIST.query(tunnel, "0", offset, revision);
        }

        Page read(int activeTunnel, Map<String, String> fields) {
            if (tunnel != activeTunnel
                    || !Integer.toString(tunnel).equals(fields.get("torrent.tunnel.index")))
                throw new IllegalArgumentException("Invalid list owner");
            var page = Page.read(Section.LIST, fields);
            if (Integer.parseInt(fields.getOrDefault("torrent.count", "0")) != page.count())
                throw new IllegalArgumentException("Invalid list count");
            boolean stale = "1".equals(fields.get("page.stale"));
            if (stale ? page.offset() != 0 : !page.matches(offset, revision))
                throw new IllegalArgumentException("Invalid list window");
            return page;
        }
    }

    /** One validated window. Row keys are local to the reply. */
    record Page(Section section, int total, int offset, int count, int next, long revision) {
        static Page read(Section section, Map<String, String> fields) {
            int total = Integer.parseInt(fields.get("page.total"));
            int offset = Integer.parseInt(fields.get("page.offset"));
            int count = Integer.parseInt(fields.get("page.count"));
            int next = Integer.parseInt(fields.get("page.next"));
            long revision = Long.parseLong(fields.getOrDefault("page.revision", "0"));
            if (total < 0 || offset < 0 || offset > total || count < 0 || count > 16
                    || (count == 0 && total > 0) || count > total - offset || revision <= 0
                    || next != (offset + count < total ? offset + count : 0))
                throw new IllegalArgumentException("Invalid page range");
            for (int i = 0; i < count; ++i) {
                if (!Integer.toString(offset + i)
                                .equals(fields.get(section.row + "." + i + ".index")))
                    throw new IllegalArgumentException("Invalid page index");
            }
            return new Page(section, total, offset, count, next, revision);
        }

        /** Never consume a successor window as the requested one. */
        boolean matches(int requestedOffset, long requestedRevision) {
            return offset == requestedOffset
                    && (requestedRevision == 0 ? requestedOffset == 0
                                               : requestedRevision == revision);
        }

        /** A search stops at a match, cancellation or collection edge. */
        int continuation(int direction, boolean found) {
            if (section != Section.LIST || found || count == 0)
                return -1;
            if (direction > 0 && next > offset)
                return next;
            if (direction < 0 && offset > 0)
                return Math.max(0, offset - 16);
            return -1;
        }

        /** Absolute indices may span pages of this file revision. */
        String priorities(int tunnel, String id, java.util.Set<Integer> indices, int priority,
                boolean folder) {
            selection(tunnel, id);
            if (section != Section.FILES || revision <= 0 || priority < 0 || priority > 2
                    || indices.isEmpty() || indices.size() > (folder ? 1 : 128))
                throw new UserMessageException(R.string.torrent_invalid_response);
            var command = new StringBuilder("TORRENT-FILES-SET ")
                                  .append(tunnel)
                                  .append(' ')
                                  .append(id)
                                  .append(' ')
                                  .append(revision)
                                  .append(folder ? " folder" : " files");
            for (int index : indices) {
                if (index < 0 || index >= total || index >= 10000
                        || (folder && (index < offset || index >= offset + count)))
                    throw new UserMessageException(R.string.torrent_invalid_response);
                command.append(' ').append(index).append(':').append(priority);
            }
            return command.toString();
        }

        String setPriority(int tunnel, String id, int row, int priority) {
            selection(tunnel, id);
            if (section != Section.FILES || row < 0 || row >= count || offset + row >= 10000
                    || priority < 0 || priority > 2 || revision <= 0)
                throw new IllegalArgumentException("Invalid priority target");
            return "TORRENT-FILE-SET " + tunnel + " " + id + " " + revision + " " + (offset + row)
                    + " " + priority;
        }
    }

    static String previewMagnet(
            int tunnel, String id, long revision, java.util.Set<Integer> slots) {
        selection(tunnel, id);
        if (revision <= 0 || slots.isEmpty() || slots.size() > 16)
            throw new IllegalArgumentException("Invalid source selection");
        StringBuilder text = new StringBuilder("TORRENT-MAGNET ")
                                     .append(tunnel)
                                     .append(' ')
                                     .append(id)
                                     .append(' ')
                                     .append(revision);
        for (int slot : slots) {
            if (slot < 1 || slot > 512)
                throw new IllegalArgumentException("Invalid source slot");
            text.append(' ').append(slot);
        }
        return text.toString();
    }

    // Reject stale or substituted sources before offering ACTION_SEND.
    static String checkedMagnet(TorrentRow row, long revision, java.util.List<String> endpoints,
            Map<String, String> fields) {
        if ("too-long".equals(fields.get("magnet.state")))
            throw new UserMessageException(R.string.torrent_magnet_too_long);
        if (row.privateTorrent() || !minimalMagnet(row) || revision <= 0 || endpoints.isEmpty()
                || endpoints.size() > 16 || !"ok".equals(fields.get("magnet.state"))
                || !row.id().equals(fields.get("magnet.id"))
                || !row.hash().equals(fields.get("magnet.hash"))
                || !Long.toString(revision).equals(fields.get("magnet.revision")))
            throw new UserMessageException(R.string.torrent_detail_stale);
        StringBuilder expected = new StringBuilder(row.magnet());
        if (!expected.toString().contains("&xl=") && row.total() > 0)
            expected.append("&xl=").append(row.total());
        for (String endpoint : endpoints) {
            if (!publicSource(endpoint))
                throw new UserMessageException(R.string.torrent_invalid_response);
            expected.append("&tr=").append(endpoint.replace(":", "%3A").replace("/", "%2F"));
        }
        if (expected.length() > 2048 || !expected.toString().equals(fields.get("magnet.uri")))
            throw new UserMessageException(R.string.torrent_invalid_response);
        return expected.toString();
    }

    static boolean publicSource(String endpoint) {
        return endpoint != null && endpoint.length() <= 300
                && endpoint.matches("(?i)(http|udp)://[a-z0-9.-]+[.]i2p(:[0-9]{1,5})?/(announce)?");
    }

    static boolean minimalMagnet(TorrentRow row) {
        String base = "magnet:?xt=urn:btih:" + row.hash();
        String uri = row.magnet();
        if (row.privateTorrent() || !row.hash().matches("[a-f0-9]{40}") || uri.length() > 2048
                || !uri.startsWith(base))
            return false;
        String suffix = uri.substring(base.length());
        if (!suffix.matches("(?:&dn=[a-zA-Z0-9._~%\\-]+)?(?:&xl=\\d+)?"))
            return false;
        return !suffix.contains("&xl=") || suffix.endsWith("&xl=" + row.total());
    }

    static boolean bareInfoHash(String value) {
        return value != null
                && ((value.length() == 40 && value.matches("[0-9a-fA-F]{40}"))
                        || (value.length() == 32 && value.matches("[A-Za-z2-7]{32}")));
    }

    // Both forms need the same pre-discovery confirmation. Like I2PSnark,
    // import only the v1 topic, never the optional metainfo digest.
    static String importTopic(String value) {
        if (bareInfoHash(value))
            return value;
        if (value == null || value.length() > 90 || !value.startsWith("maggot://"))
            return null;
        String topic = value.substring("maggot://".length());
        int colon = topic.indexOf(':');
        if (colon >= 0) {
            if (!topic.substring(colon + 1).matches("[0-9a-fA-F]{40}"))
                return null;
            topic = topic.substring(0, colon);
        }
        return bareInfoHash(topic) ? topic : null;
    }

    static boolean acceptsMagnet(String magnet) {
        if (importTopic(magnet) != null)
            return true;
        return magnet != null && magnet.startsWith("magnet:?") && magnet.length() <= 2048
                && magnet.getBytes(StandardCharsets.UTF_8).length <= 2048
                && magnet.chars().noneMatch(value -> value <= 32 || value >= 127);
    }

    static String magnet(int tunnel, String magnet) {
        String topic = importTopic(magnet);
        if (topic != null)
            magnet = "magnet:?xt=urn:btih:" + topic;
        if (tunnel < 0 || !acceptsMagnet(magnet)) {
            throw new IllegalArgumentException("Invalid magnet link");
        }
        return "TORRENT-ADD-MAGNET " + tunnel + " " + magnet;
    }

    /*
     * Decode the control protocol's field escaping: {@code \n}, {@code
     * \r} and {@code \\} become their literal characters and any other
     * backslash sequence is preserved verbatim, so an unknown escape
     * never loses bytes. The result is still untrusted display text;
     * callers bound and sanitise it.
     */
    static String unescape(String value) {
        StringBuilder text = new StringBuilder(value.length());
        for (int i = 0; i < value.length(); ++i) {
            char c = value.charAt(i);
            if (c == '\\' && i + 1 < value.length()) {
                char next = value.charAt(++i);
                switch (next) {
                case 'n' -> text.append('\n');
                case 'r' -> text.append('\r');
                case '\\' -> text.append('\\');
                default -> text.append('\\').append(next);
                }
            } else
                text.append(c);
        }
        return text.toString();
    }

    static String recheck(int tunnel, String torrentId) {
        selection(tunnel, torrentId);
        return "TORRENT-RECHECK " + tunnel + " " + torrentId;
    }

    /**
     * The same positive list revision scopes a row removal and a whole
     * session removal. A section's page revision belongs to that section.
     * Old servers reject the extra operand. Never retry without it.
     */
    record ListOwner(int tunnel, long revision) {
        ListOwner {
            if (tunnel < 0 || revision <= 0)
                throw new IllegalArgumentException("Invalid list owner");
        }

        boolean current(int activeTunnel, long activeRevision) {
            return activeTunnel == tunnel && activeRevision == revision;
        }

        private String guard(boolean deleteFiles) {
            return " if-revision " + revision + (deleteFiles ? " files" : "");
        }

        String remove(String torrentId, boolean deleteFiles) {
            selection(tunnel, torrentId);
            return "TORRENT-REMOVE " + tunnel + " " + torrentId + guard(deleteFiles);
        }

        String removeAll(boolean deleteFiles) {
            return "TORRENT-REMOVE-ALL " + tunnel + guard(deleteFiles);
        }

        void requireRemoval(Map<String, String> fields, String id) {
            if (!"ok".equals(fields.get("result"))
                    || !Integer.toString(tunnel).equals(fields.get("tunnel"))
                    || !(id == null ? "0" : id).equals(fields.get("id")))
                throw new IllegalArgumentException("Invalid removal response");
        }
    }

    /** The native lease spans lookup, persistence and grant retirement. */
    static boolean changeMapping(java.util.function.LongSupplier begin,
            java.util.function.LongPredicate mutation, java.util.function.LongPredicate end) {
        long ticket = begin.getAsLong();
        if (ticket <= 0)
            return false;
        boolean committed;
        boolean retired;
        try {
            committed = mutation.test(ticket);
        } finally {
            retired = end.test(ticket);
        }
        return committed && retired;
    }

    /**
     * Identity of the row whose payload directory the operator chose.
     * The grant key uses the tunnel name and infohash. The index and ID
     * let the service verify that the displayed row still has that key.
     * Its list revision also excludes a replacement with the same key.
     */
    record PayloadTarget(int tunnel, String name, String id, String hash, long revision) {
        PayloadTarget {
            if (revision <= 0 || !valid(tunnel, name, id, hash))
                throw new IllegalArgumentException("Invalid payload target");
        }

        static boolean valid(int tunnel, String name, String id, String hash) {
            return tunnel >= 0 && name != null && !name.isEmpty() && name.length() <= 1024
                    && name.chars().noneMatch(Character::isISOControl) && id != null
                    && id.matches("[1-9][0-9]{0,9}")
                    && (id.length() < 10 || id.compareTo("2147483647") <= 0) && hash != null
                    && hash.matches("[0-9a-fA-F]{40}");
        }

        boolean inSession(int index, String currentName) {
            return tunnel == index && name.equals(currentName);
        }

        String detailRequest() {
            return "TORRENT-DETAIL " + tunnel + " " + id;
        }

        boolean matches(Map<String, String> fields) {
            return Integer.toString(tunnel).equals(fields.get("torrent.tunnel.index"))
                    && name.equals(fields.get("torrent.tunnel.name"))
                    && Long.toString(revision).equals(fields.get("detail.listRevision"))
                    && id.equals(fields.get("detail.id"))
                    && hash.equalsIgnoreCase(fields.get("detail.hash"));
        }

        static boolean paused(Map<String, String> fields) {
            return "stopped".equals(fields.get("detail.status"))
                    && "0".equals(fields.get("detail.recoveryHeld"))
                    && "0".equals(fields.get("detail.checkActive"));
        }

        /** Check the original request on both sides of the SAF worker's native lookup. */
        boolean confirm(java.util.function.BooleanSupplier active,
                java.util.function.Function<byte[], String> lookup) {
            if (!active.getAsBoolean())
                return false;
            byte[] request = ("I2PDTUI/1 " + detailRequest()).getBytes(StandardCharsets.UTF_8);
            var detail = fields(lookup.apply(request));
            return matches(detail) && paused(detail) && active.getAsBoolean();
        }
    }

    /*
     * Single-torrent lifecycle verbs. The selection is validated with
     * the same bounded id rules as pause/resume/recheck, so no request
     * can name the engine's "not found" sentinel or a non-numeric id.
     */
    enum Action { START, STOP, REANNOUNCE }

    static String single(int tunnel, String torrentId, Action action) {
        if (action == null)
            throw new IllegalArgumentException("Invalid torrent selection");
        selection(tunnel, torrentId);
        return switch (action) {
            case START -> "TORRENT-START " + tunnel + " " + torrentId;
            case STOP -> "TORRENT-STOP " + tunnel + " " + torrentId;
            case REANNOUNCE -> "TORRENT-REANNOUNCE " + tunnel + " " + torrentId;
        };
    }

    /*
     * A torrent id must be a positive engine id bound to the selected
     * tunnel.
     */
    private static void selection(int tunnel, String torrentId) {
        if (tunnel < 0 || torrentId == null || !torrentId.matches("[0-9]{1,10}"))
            throw new IllegalArgumentException("Invalid torrent selection");
        try {
            // Torrent ids start at 1 in the native engine; 0 is the
            // "not found" sentinel and must never be sent as a command
            // target.
            if (Integer.parseInt(torrentId) <= 0)
                throw new IllegalArgumentException("Invalid torrent selection");
        } catch (NumberFormatException error) {
            throw new IllegalArgumentException("Invalid torrent selection");
        }
    }

    static String metaComment(int tunnel, String torrentId, String text) {
        return meta(tunnel, torrentId, text, false);
    }

    static String metaCreatedBy(int tunnel, String torrentId, String text) {
        return meta(tunnel, torrentId, text, true);
    }

    private static String meta(int tunnel, String torrentId, String text, boolean createdBy) {
        int max = createdBy ? 255 : 1024;
        selection(tunnel, torrentId);
        if (text == null || text.isEmpty() || text.getBytes(StandardCharsets.UTF_8).length > max
                || !safeCommentText(text)) {
            throw new IllegalArgumentException("Invalid metainfo text");
        }
        return (createdBy ? "TORRENT-META-CREATED-BY " : "TORRENT-META-COMMENT ") + tunnel + " "
                + torrentId + " " + text;
    }

    /** A zero slot adds a tracker. A blank URL keeps the real,
     * possibly credential-bearing endpoint behind its numeric slot.
     */
    static String editTracker(int tunnel, String id, long revision, int slot, int tier,
            boolean primary, boolean remove, String address) {
        selection(tunnel, id);
        if (revision <= 0 || slot < 0 || slot > 512 || tier < 0 || tier > 512
                || (remove && (primary || slot == 0 || tier != 0 || !address.isEmpty()))
                || (address.isEmpty() && (slot == 0 || (!remove && !primary && tier == 0))))
            throw new UserMessageException(R.string.torrent_invalid_tracker);
        if (!address.isEmpty())
            validateTracker(address);
        return "TORRENT-TRACKER-EDIT " + tunnel + " " + id + " " + revision + " " + slot + " "
                + tier + " "
                + (remove ? 2
                                : primary ? 1
                                          : 0)
                + (address.isEmpty() ? "" : " " + address);
    }

    static String tracker(boolean add, int tunnel, String torrentId, String tracker) {
        selection(tunnel, torrentId);
        validateTracker(tracker);
        return (add ? "TORRENT-TRACKER-ADD " : "TORRENT-TRACKER-REMOVE ") + tunnel + " " + torrentId
                + " " + tracker;
    }

    /*
     * Creation-scoped tracker hint. A torrent created from a SAF
     * document has no engine id yet, so the administrative selection
     * check cannot apply; the I2P-only URL, length and
     * control-character rules are still enforced by the shared
     * validator.
     */
    static void creationTracker(String tracker) {
        validateTracker(tracker);
    }

    private static void validateTracker(String tracker) {
        if (tracker == null || tracker.length() > 2048
                || tracker.chars().anyMatch(value -> value <= 32 || value >= 127)) {
            throw new IllegalArgumentException("Invalid I2P tracker URL");
        }
        try {
            java.net.URI uri = new java.net.URI(tracker);
            String host = uri.getHost();
            if (!("http".equalsIgnoreCase(uri.getScheme())
                        || "udp".equalsIgnoreCase(uri.getScheme()))
                    || host == null || !host.toLowerCase(java.util.Locale.ROOT).endsWith(".i2p")
                    || host.length() <= 4 || uri.getRawUserInfo() != null || uri.getPort() == 0
                    || uri.getPort() > 65535 || uri.getRawFragment() != null) {
                throw new IllegalArgumentException(
                        "Use an http:// or udp:// I2P tracker without credentials");
            }
        } catch (java.net.URISyntaxException error) {
            throw new IllegalArgumentException("Invalid I2P tracker URL");
        }
    }

    private static boolean validCreateSource(String source) {
        return source != null && !source.isEmpty() && source.length() <= 2048 && !source.equals(".")
                && !source.equals("..") && source.indexOf('/') < 0 && source.indexOf('\\') < 0
                && source.chars().allMatch(value -> value >= 32 && value < 127);
    }

    static String create(int tunnel, String source) {
        if (tunnel < 0 || !validCreateSource(source)) {
            throw new UserMessageException(R.string.torrent_create_source_invalid);
        }
        return "TORRENT-CREATE " + tunnel + " " + source;
    }

    private static boolean allDigits(String text, int end) {
        if (end <= 0)
            return false;
        for (int i = 0; i < end; ++i) {
            char c = text.charAt(i);
            if (c < '0' || c > '9')
                return false;
        }
        return true;
    }

    private static int parseCreateTier(String text, int end) {
        if (end <= 0 || end > 3 || !allDigits(text, end))
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        int tier = 0;
        for (int i = 0; i < end; ++i)
            tier = tier * 10 + (text.charAt(i) - '0');
        if (tier >= MAX_CREATE_TRACKER_RECORDS)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        return tier;
    }

    private static String validateCreationTracker(String tracker) {
        try {
            creationTracker(tracker);
        } catch (IllegalArgumentException error) {
            throw new UserMessageException(R.string.torrent_invalid_tracker);
        }
        return tracker;
    }

    /*
     * Parse the creation dialog tracker field into tiers. Flat
     * newline-separated URLs form one tier (tier 0); explicit tier:URL
     * lines address contiguous tiers from 0. Mixing both forms, empty
     * lines and tier gaps are rejected.
     */
    static List<List<String>> parseCreationTrackerTiers(String value) {
        String text = value == null ? "" : value.trim();
        if (text.isEmpty())
            return java.util.Collections.emptyList();
        String[] rawLines = text.split("\\R", -1);
        if (rawLines.length > MAX_CREATE_TRACKER_RECORDS)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        var lines = new java.util.ArrayList<String>(rawLines.length);
        boolean explicit = false;
        boolean flat = false;
        for (String raw : rawLines) {
            String line = raw.trim();
            if (line.isEmpty())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            int colon = line.indexOf(':');
            if (colon > 0 && allDigits(line, colon))
                explicit = true;
            else
                flat = true;
            lines.add(line);
        }
        if (explicit && flat)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        if (flat) {
            var tier = new java.util.ArrayList<String>(lines.size());
            for (String line : lines)
                tier.add(validateCreationTracker(line));
            var tiers = new java.util.ArrayList<List<String>>(1);
            tiers.add(java.util.Collections.unmodifiableList(tier));
            return java.util.Collections.unmodifiableList(tiers);
        }
        var grouped = new java.util.TreeMap<Integer, List<String>>();
        for (String line : lines) {
            int colon = line.indexOf(':');
            int tier = parseCreateTier(line, colon);
            String url = line.substring(colon + 1);
            if (url.isEmpty())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            validateCreationTracker(url);
            var entries = grouped.get(tier);
            if (entries == null) {
                entries = new java.util.ArrayList<>();
                grouped.put(tier, entries);
            }
            entries.add(url);
        }
        for (int tier = 0; tier < grouped.size(); ++tier)
            if (!grouped.containsKey(tier))
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        var tiers = new java.util.ArrayList<List<String>>(grouped.size());
        for (var entry : grouped.entrySet())
            tiers.add(java.util.Collections.unmodifiableList(entry.getValue()));
        return java.util.Collections.unmodifiableList(tiers);
    }

    static String createV1(int tunnel, int pieceBytes, boolean privateTorrent,
            List<List<String>> trackerTiers, String source) {
        return buildCreateCommand(
                "V1", tunnel, pieceBytes, privateTorrent, trackerTiers, null, null, null, source);
    }

    /*
     * V2 appends strict lowercase metadata hex tokens (or "-" when
     * blank) immediately before the source name. Comment and created-by
     * limits count UTF-8 bytes, not Java characters.
     */
    static String createV2(int tunnel, int pieceBytes, boolean privateTorrent,
            List<List<String>> trackerTiers, String comment, String createdBy, String source) {
        return buildCreateCommand("V2", tunnel, pieceBytes, privateTorrent, trackerTiers, comment,
                createdBy, null, source);
    }

    /*
     * V3 appends a web-seed count and that many BEP 19 web-seed URLs
     * between the metadata tokens and the source name. Private torrents
     * reject non-empty seeds; an empty list emits count 0 with no URL
     * tokens.
     */
    static String createV3(int tunnel, int pieceBytes, boolean privateTorrent,
            List<List<String>> trackerTiers, String comment, String createdBy,
            List<String> webSeeds, String source) {
        return buildCreateCommand("V3", tunnel, pieceBytes, privateTorrent, trackerTiers, comment,
                createdBy, webSeeds, source);
    }

    private static String buildCreateCommand(String version, int tunnel, int pieceBytes,
            boolean privateTorrent, List<List<String>> trackerTiers, String comment,
            String createdBy, List<String> webSeeds, String source) {
        if (tunnel < 0)
            throw new IllegalArgumentException("Invalid torrent session");
        if (pieceBytes != 0
                && (pieceBytes < MIN_CREATE_PIECE_BYTES || pieceBytes > MAX_CREATE_PIECE_BYTES
                        || (pieceBytes & (pieceBytes - 1)) != 0))
            throw new UserMessageException(R.string.torrent_create_piece_invalid);
        if (!validCreateSource(source))
            throw new UserMessageException(R.string.torrent_create_source_invalid);
        boolean v3 = "V3".equals(version);
        if (v3)
            validateCreationWebSeeds(webSeeds, privateTorrent);
        else if (webSeeds != null)
            throw new IllegalArgumentException("Invalid creation options");
        if (trackerTiers == null)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        var tokens = new java.util.ArrayList<String>();
        for (int tier = 0; tier < trackerTiers.size(); ++tier) {
            List<String> entries = trackerTiers.get(tier);
            if (entries == null || entries.isEmpty())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            for (String url : entries) {
                validateCreationTracker(url);
                String token = tier + ":" + url;
                if (token.length() > MAX_CREATE_TOKEN_LENGTH
                        || tokens.size() >= MAX_CREATE_TRACKER_RECORDS)
                    throw new UserMessageException(R.string.torrent_create_trackers_invalid);
                tokens.add(token);
            }
        }
        if (privateTorrent && tokens.isEmpty())
            throw new UserMessageException(R.string.torrent_create_tracker_required);
        String commentToken = null;
        String createdByToken = null;
        if (!"V1".equals(version)) {
            commentToken = encodeMetadataHex(
                    comment, MAX_CREATE_COMMENT_BYTES, R.string.torrent_create_comment_invalid);
            createdByToken = encodeMetadataHex(createdBy, MAX_CREATE_CREATED_BY_BYTES,
                    R.string.torrent_create_created_by_invalid);
        }
        StringBuilder command = new StringBuilder("TORRENT-CREATE-")
                                        .append(version)
                                        .append(' ')
                                        .append(tunnel)
                                        .append(' ')
                                        .append(pieceBytes)
                                        .append(' ')
                                        .append(privateTorrent ? "private" : "public")
                                        .append(' ')
                                        .append(tokens.size());
        for (String token : tokens)
            command.append(' ').append(token);
        if (commentToken != null)
            command.append(' ').append(commentToken).append(' ').append(createdByToken);
        if (v3) {
            command.append(' ').append(webSeeds.size());
            for (String seed : webSeeds)
                command.append(' ').append(seed);
        }
        command.append(' ').append(source);
        if (command.length() > MAX_REQUEST_LINE - REQUEST_PREFIX_LENGTH)
            throw new UserMessageException(R.string.torrent_create_too_long);
        return command.toString();
    }

    /*
     * Shared I2P HTTP web-seed validator mirroring the native
     * TorrentHttpResource::Parse and IsValidTorrentCreationWebSeeds
     * bounds. Only printable ASCII with an exact lowercase http://
     * prefix, an I2P host without credentials, an optional numeric port
     * and an origin-form path without query or fragment is accepted.
     * Errors are generic and never echo the rejected URL.
     */
    static void creationWebSeed(String url) {
        if (url == null || url.isEmpty() || url.length() > MAX_CREATE_WEB_SEED_LENGTH)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        for (int i = 0; i < url.length(); ++i) {
            char c = url.charAt(i);
            if (c <= 0x20 || c >= 0x7f)
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        }
        if (!url.startsWith("http://"))
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        int slash = url.indexOf('/', 7);
        if (slash < 0)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        String authority = url.substring(7, slash);
        String path = url.substring(slash);
        if (path.startsWith("//"))
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        int colon = authority.indexOf(':');
        String host = colon < 0 ? authority : authority.substring(0, colon);
        if (host.length() > 253 || host.startsWith(".") || !isI2pSeedHost(host))
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        if (colon >= 0) {
            String port = authority.substring(colon + 1);
            if (port.isEmpty() || port.length() > 5)
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
            int value = 0;
            for (int i = 0; i < port.length(); ++i) {
                char c = port.charAt(i);
                if (c < '0' || c > '9')
                    throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
                value = value * 10 + (c - '0');
            }
            if (value == 0 || value > 65535)
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        }
        for (int i = 0; i < path.length(); ++i) {
            char c = path.charAt(i);
            if (isAsciiAlphaNum(c) || c == '/' || c == '.' || c == '-' || c == '_' || c == '~')
                continue;
            if (c != '%' || i + 2 >= path.length() || !isAsciiHex(path.charAt(i + 1))
                    || !isAsciiHex(path.charAt(i + 2)))
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
            i += 2;
        }
    }

    private static boolean isAsciiAlphaNum(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

    private static boolean isAsciiHex(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }

    private static boolean isI2pSeedHost(String host) {
        if (host.length() <= 4 || host.indexOf("..") >= 0)
            return false;
        if (!host.regionMatches(true, host.length() - 4, ".i2p", 0, 4))
            return false;
        for (int i = 0; i < host.length(); ++i) {
            char c = host.charAt(i);
            if (!isAsciiAlphaNum(c) && c != '-' && c != '.')
                return false;
        }
        return true;
    }

    /*
     * Validate a bounded list of distinct public web seeds and the raw
     * 16 KiB url-list budget. A private torrent rejects any seed before
     * per-seed parsing; diagnostics remain generic.
     */
    static void validateCreationWebSeeds(List<String> seeds, boolean privateTorrent) {
        if (seeds == null)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        if (privateTorrent && !seeds.isEmpty())
            throw new UserMessageException(R.string.torrent_create_web_seeds_private);
        if (seeds.size() > MAX_CREATE_WEB_SEEDS)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        var distinct = new java.util.HashSet<String>();
        int encoded = 2;
        for (String seed : seeds) {
            creationWebSeed(seed);
            if (!distinct.add(seed))
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
            int digits = 1;
            for (int value = seed.length(); value >= 10; value /= 10)
                ++digits;
            int entry = digits + 1 + seed.length();
            if (entry > MAX_CREATE_WEB_SEED_LIST_BYTES - encoded)
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
            encoded += entry;
        }
    }

    static void validateCreationWebSeeds(String[] seeds, boolean privateTorrent) {
        if (seeds == null)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        validateCreationWebSeeds(java.util.Arrays.asList(seeds), privateTorrent);
    }

    /*
     * Parse the dialog's optional web-seed field: one URL per line, outer
     * whitespace trimmed, blank lines between URLs rejected, maximum 32
     * distinct URLs. A blank field yields an empty list.
     */
    static List<String> parseCreationWebSeeds(String value) {
        String text = value == null ? "" : value.trim();
        if (text.isEmpty())
            return java.util.Collections.emptyList();
        String[] rawLines = text.split("\\R", -1);
        if (rawLines.length > MAX_CREATE_WEB_SEEDS)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        var seeds = new java.util.ArrayList<String>(rawLines.length);
        for (String raw : rawLines) {
            String line = raw.trim();
            if (line.isEmpty())
                throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
            seeds.add(line);
        }
        validateCreationWebSeeds(seeds, false);
        return java.util.Collections.unmodifiableList(seeds);
    }

    /*
     * Validate optional creation metadata text and encode it as UTF-8.
     * Tab and LF are allowed; other C0 controls, DEL, C1 controls and
     * unpaired UTF-16 surrogates are refused. The limit is measured in
     * UTF-8 bytes.
     */
    static byte[] metadataBytes(String value, int maxBytes, int errorRes) {
        if (value == null || value.isEmpty())
            return new byte[0];
        int bytes = 0;
        for (int i = 0; i < value.length();) {
            char current = value.charAt(i);
            int codePoint;
            if (Character.isHighSurrogate(current)) {
                if (i + 1 >= value.length() || !Character.isLowSurrogate(value.charAt(i + 1)))
                    throw new UserMessageException(errorRes);
                codePoint = Character.toCodePoint(current, value.charAt(i + 1));
                i += 2;
            } else if (Character.isLowSurrogate(current)) {
                throw new UserMessageException(errorRes);
            } else {
                codePoint = current;
                ++i;
            }
            if ((codePoint < 0x20 && codePoint != '\t' && codePoint != '\n') || codePoint == 0x7f
                    || (codePoint >= 0x80 && codePoint <= 0x9f))
                throw new UserMessageException(errorRes);
            bytes += codePoint < 0x80 ? 1 : codePoint < 0x800 ? 2 : codePoint < 0x10000 ? 3 : 4;
            if (bytes > maxBytes)
                throw new UserMessageException(errorRes);
        }
        return value.getBytes(StandardCharsets.UTF_8);
    }

    private static String encodeMetadataHex(String value, int maxBytes, int errorRes) {
        byte[] data = metadataBytes(value, maxBytes, errorRes);
        if (data.length == 0)
            return "-";
        final char[] digits = "0123456789abcdef".toCharArray();
        StringBuilder hex = new StringBuilder(data.length * 2);
        for (byte item : data) {
            int unsigned = item & 0xff;
            hex.append(digits[unsigned >>> 4]).append(digits[unsigned& 0xf]);
        }
        return hex.toString();
    }

    /*
     * Strict UTF-8 and control policy for already encoded metadata
     * bytes. Mirrors the native metainfo validator so Binder-supplied
     * arguments cannot bypass the dialog checks.
     */
    static boolean validMetadataBytes(byte[] data, int maxBytes) {
        if (data == null || data.length > maxBytes)
            return false;
        int index = 0;
        while (index < data.length) {
            int first = data[index++] & 0xff;
            int codePoint;
            int extra;
            if (first < 0x80) {
                codePoint = first;
                extra = 0;
            } else if (first >= 0xc2 && first <= 0xdf) {
                codePoint = first & 0x1f;
                extra = 1;
            } else if (first >= 0xe0 && first <= 0xef) {
                codePoint = first & 0x0f;
                extra = 2;
            } else if (first >= 0xf0 && first <= 0xf4) {
                codePoint = first & 0x07;
                extra = 3;
            } else {
                return false;
            }
            if (data.length - index < extra)
                return false;
            for (int i = 0; i < extra; ++i) {
                int next = data[index++] & 0xff;
                if ((next & 0xc0) != 0x80)
                    return false;
                codePoint = (codePoint << 6) | (next & 0x3f);
            }
            if ((extra == 1 && codePoint < 0x80) || (extra == 2 && codePoint < 0x800)
                    || (extra == 3 && codePoint < 0x10000) || codePoint > 0x10ffff
                    || (codePoint >= 0xd800 && codePoint <= 0xdfff))
                return false;
            if ((codePoint < 0x20 && codePoint != '\t' && codePoint != '\n') || codePoint == 0x7f
                    || (codePoint >= 0x80 && codePoint <= 0x9f))
                return false;
        }
        return true;
    }

    private static byte[] decodeMetadataHex(String token, int maxBytes, int errorRes) {
        if ("-".equals(token))
            return new byte[0];
        if (token == null || token.isEmpty() || (token.length() & 1) != 0
                || token.length() > maxBytes * 2)
            throw new UserMessageException(errorRes);
        byte[] data = new byte[token.length() / 2];
        for (int i = 0; i < data.length; ++i) {
            int high = hexDigit(token.charAt(i * 2));
            int low = hexDigit(token.charAt(i * 2 + 1));
            if (high < 0 || low < 0)
                throw new UserMessageException(errorRes);
            data[i] = (byte) ((high << 4) | low);
        }
        if (!validMetadataBytes(data, maxBytes))
            throw new UserMessageException(errorRes);
        return data;
    }

    private static int hexDigit(char value) {
        if (value >= '0' && value <= '9')
            return value - '0';
        if (value >= 'a' && value <= 'f')
            return value - 'a' + 10;
        return -1;
    }

    /*
     * Split the flat tracker argument list into legacy singleton tiers.
     * The old JNI encoder made every SAF tracker its own tier; keeping
     * that representation here preserves legacy v1/v2/plain arguments
     * without reinterpreting their flat text.
     */
    static List<List<String>> legacyTrackerTiers(String[] trackers) {
        if (trackers == null || trackers.length == 0)
            return java.util.Collections.emptyList();
        var tiers = new java.util.ArrayList<List<String>>(trackers.length);
        for (String tracker : trackers) {
            if (tracker == null)
                throw new IllegalArgumentException("Invalid creation trackers");
            tiers.add(java.util.Collections.singletonList(tracker));
        }
        return java.util.Collections.unmodifiableList(tiers);
    }

    static List<String> flattenTrackerTiers(List<List<String>> tiers) {
        if (tiers == null)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        var flat = new java.util.ArrayList<String>();
        for (List<String> tier : tiers) {
            if (tier == null || tier.isEmpty())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            flat.addAll(tier);
        }
        return java.util.Collections.unmodifiableList(flat);
    }

    static int[] trackerTierIndexes(List<List<String>> tiers) {
        if (tiers == null || tiers.size() > MAX_SAF_TRACKERS)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        int total = 0;
        for (List<String> tier : tiers) {
            if (tier == null || tier.isEmpty() || total > MAX_SAF_TRACKERS - tier.size())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            total += tier.size();
        }
        int[] indexes = new int[total];
        int offset = 0;
        for (int tier = 0; tier < tiers.size(); ++tier)
            for (int i = 0; i < tiers.get(tier).size(); ++i)
                indexes[offset++] = tier;
        return indexes;
    }

    /*
     * Validate a bounded SAF creation tracker list. Tiers are contiguous
     * rows from 0 and the total stays at the SAF envelope ceiling of 32.
     * Errors are generic resources and never echo a URL.
     */
    static void validateTrackerTiers(
            List<List<String>> tiers, boolean privateTorrent, int maxTrackers) {
        if (tiers == null || maxTrackers < 1 || maxTrackers > MAX_SAF_TRACKERS)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        int total = 0;
        for (List<String> tier : tiers) {
            if (tier == null || tier.isEmpty())
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            for (String tracker : tier) {
                if (++total > maxTrackers)
                    throw new UserMessageException(R.string.torrent_create_trackers_invalid);
                validateCreationTracker(tracker);
            }
        }
        if (privateTorrent && total == 0)
            throw new UserMessageException(R.string.torrent_create_tracker_required);
    }

    /*
     * Convert flattened trackers and contiguous nondecreasing tier
     * indexes into immutable tiers. Null indexes mean the legacy one
     * tracker per tier form.
     */
    static List<List<String>> trackerTiers(String[] trackers, int[] tierIndexes) {
        if (trackers == null || trackers.length > MAX_SAF_TRACKERS)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        if (trackers.length == 0) {
            if (tierIndexes == null || tierIndexes.length == 0)
                return java.util.Collections.emptyList();
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        }
        int[] indexes = tierIndexes;
        if (indexes == null) {
            indexes = new int[trackers.length];
            for (int i = 0; i < indexes.length; ++i)
                indexes[i] = i;
        }
        if (indexes.length != trackers.length)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        var tiers = new java.util.ArrayList<List<String>>();
        int current = -1;
        for (int i = 0; i < trackers.length; ++i) {
            int tier = indexes[i];
            if (tier < 0 || tier > MAX_SAF_TRACKERS - 1)
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            if (i == 0) {
                if (tier != 0)
                    throw new UserMessageException(R.string.torrent_create_trackers_invalid);
                current = 0;
                tiers.add(new java.util.ArrayList<>());
            } else if (tier == current + 1) {
                current = tier;
                tiers.add(new java.util.ArrayList<>());
            } else if (tier != current) {
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            }
            if (trackers[i] == null)
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
            tiers.get(tiers.size() - 1).add(trackers[i]);
        }
        var immutable = new java.util.ArrayList<List<String>>(tiers.size());
        for (List<String> tier : tiers)
            immutable.add(java.util.Collections.unmodifiableList(tier));
        return java.util.Collections.unmodifiableList(immutable);
    }

    static List<List<String>> trackerTiers(
            String[] trackers, int[] tierIndexes, boolean privateTorrent) {
        List<List<String>> tiers = trackerTiers(trackers, tierIndexes);
        validateTrackerTiers(tiers, privateTorrent, MAX_SAF_TRACKERS);
        return tiers;
    }

    /** Decoded SAF creation arguments, independent of Binder storage. */
    record SafCreation(String[] trackers, String comment, String createdBy, String[] webSeeds,
            List<List<String>> trackerTiers) {
        SafCreation {
            trackers = trackers == null ? new String[0] : trackers.clone();
            comment = comment == null ? "" : comment;
            createdBy = createdBy == null ? "" : createdBy;
            webSeeds = webSeeds == null ? new String[0] : webSeeds.clone();
            if (trackerTiers == null) {
                trackerTiers = legacyTrackerTiers(trackers);
            } else {
                var copy = new java.util.ArrayList<List<String>>(trackerTiers.size());
                for (var tier : trackerTiers) {
                    if (tier == null)
                        throw new IllegalArgumentException("Invalid creation trackers");
                    copy.add(java.util.Collections.unmodifiableList(
                            new java.util.ArrayList<>(tier)));
                }
                trackerTiers = java.util.Collections.unmodifiableList(copy);
            }
        }

        SafCreation(String[] trackers, String comment, String createdBy, String[] webSeeds) {
            this(trackers, comment, createdBy, webSeeds, legacyTrackerTiers(trackers));
        }

        SafCreation(String[] trackers, String comment, String createdBy) {
            this(trackers, comment, createdBy, new String[0]);
        }

        @Override
        public String[] trackers() {
            return trackers.clone();
        }

        @Override
        public String[] webSeeds() {
            return webSeeds.clone();
        }

        @Override
        public List<List<String>> trackerTiers() {
            var copy = new java.util.ArrayList<List<String>>(trackerTiers.size());
            for (var tier : trackerTiers)
                copy.add(java.util.Collections.unmodifiableList(new java.util.ArrayList<>(tier)));
            return java.util.Collections.unmodifiableList(copy);
        }
    }

    private static String safCreationToken(String comment, String createdBy, String[] webSeeds) {
        String commentHex = encodeMetadataHex(
                comment, MAX_CREATE_COMMENT_BYTES, R.string.torrent_create_comment_invalid);
        String createdByHex = encodeMetadataHex(
                createdBy, MAX_CREATE_CREATED_BY_BYTES, R.string.torrent_create_created_by_invalid);
        if (webSeeds == null || webSeeds.length == 0) {
            if ("-".equals(commentHex) && "-".equals(createdByHex))
                return null;
            return SAF_METADATA_PREFIX + commentHex + ":" + createdByHex;
        }
        StringBuilder seeds = new StringBuilder();
        for (int i = 0; i < webSeeds.length; ++i) {
            if (i > 0)
                seeds.append(';');
            seeds.append(webSeeds[i]);
        }
        return SAF_METADATA_PREFIX_V2 + commentHex + ":" + createdByHex + ":" + seeds;
    }

    /*
     * Encode optional metadata and web seeds into the SAF CREATE tracker
     * argument list. The token is fused into the first tracker slot so
     * the existing 32-argument ceiling is preserved; with no seeds the
     * legacy v1 token is unchanged.
     */
    static String[] safCreationArguments(
            String[] trackers, String comment, String createdBy, String[] webSeeds) {
        if (trackers == null || trackers.length > 32)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        for (String tracker : trackers)
            if (tracker == null || tracker.length() > MAX_SAF_ARGUMENT_LENGTH)
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        if (webSeeds == null)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        if (webSeeds.length > 0)
            validateCreationWebSeeds(java.util.Arrays.asList(webSeeds), false);
        String token = safCreationToken(comment, createdBy, webSeeds);
        if (token == null)
            return trackers.clone();
        if (token.length() > MAX_SAF_ARGUMENT_LENGTH)
            throw new UserMessageException(R.string.torrent_create_too_long);
        String[] encoded = new String[Math.max(1, trackers.length)];
        if (trackers.length == 0) {
            encoded[0] = token;
        } else {
            System.arraycopy(trackers, 0, encoded, 0, trackers.length);
            encoded[0] = token + " " + trackers[0];
        }
        if (encoded[0].length() > MAX_SAF_ARGUMENT_LENGTH)
            throw new UserMessageException(R.string.torrent_create_too_long);
        return encoded;
    }

    static String[] safCreationArguments(String[] trackers, String comment, String createdBy) {
        return safCreationArguments(trackers, comment, createdBy, new String[0]);
    }

    /*
     * Version 3 keeps explicit contiguous tier boundaries beside the v2
     * metadata/web-seed payload. Legacy v1/v2/plain arguments keep their
     * old flat meaning (one tracker per tier).
     */
    static String[] safCreationArguments(
            List<List<String>> trackerTiers, String comment, String createdBy, String[] webSeeds) {
        if (trackerTiers == null)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        validateTrackerTiers(trackerTiers, false, MAX_SAF_TRACKERS);
        if (webSeeds == null)
            throw new UserMessageException(R.string.torrent_create_web_seed_invalid);
        if (webSeeds.length > 0)
            validateCreationWebSeeds(java.util.Arrays.asList(webSeeds), false);
        List<String> flat = flattenTrackerTiers(trackerTiers);
        String commentHex = encodeMetadataHex(
                comment, MAX_CREATE_COMMENT_BYTES, R.string.torrent_create_comment_invalid);
        String createdByHex = encodeMetadataHex(
                createdBy, MAX_CREATE_CREATED_BY_BYTES, R.string.torrent_create_created_by_invalid);
        if (flat.isEmpty() && webSeeds.length == 0 && "-".equals(commentHex)
                && "-".equals(createdByHex))
            return new String[0];
        StringBuilder counts = new StringBuilder();
        if (trackerTiers.isEmpty()) {
            counts.append('0');
        } else {
            for (int i = 0; i < trackerTiers.size(); ++i) {
                if (i > 0)
                    counts.append(',');
                counts.append(trackerTiers.get(i).size());
            }
        }
        StringBuilder seeds = new StringBuilder();
        if (webSeeds.length == 0) {
            seeds.append('-');
        } else {
            for (int i = 0; i < webSeeds.length; ++i) {
                if (i > 0)
                    seeds.append(';');
                seeds.append(webSeeds[i]);
            }
        }
        String token = SAF_METADATA_PREFIX_V3 + commentHex + ":" + createdByHex + ":" + counts + ":"
                + seeds;
        if (token.length() > MAX_SAF_ARGUMENT_LENGTH)
            throw new UserMessageException(R.string.torrent_create_too_long);
        if (flat.isEmpty())
            return new String[] {token};
        String[] encoded = flat.toArray(new String[0]);
        encoded[0] = token + " " + flat.get(0);
        if (encoded[0].length() > MAX_SAF_ARGUMENT_LENGTH)
            throw new UserMessageException(R.string.torrent_create_too_long);
        return encoded;
    }

    static String[] safCreationArguments(
            List<List<String>> trackerTiers, String comment, String createdBy) {
        return safCreationArguments(trackerTiers, comment, createdBy, new String[0]);
    }

    private static int[] parseSafTierCounts(String token) {
        if ("0".equals(token))
            return new int[0];
        if (token == null || token.isEmpty())
            throw new IllegalArgumentException("Invalid creation trackers");
        String[] pieces = token.split(",", -1);
        if (pieces.length > MAX_SAF_TRACKERS)
            throw new IllegalArgumentException("Invalid creation trackers");
        int[] counts = new int[pieces.length];
        int total = 0;
        for (int i = 0; i < pieces.length; ++i) {
            String piece = pieces[i];
            if (piece.isEmpty() || piece.length() > 2
                    || (piece.length() > 1 && piece.charAt(0) == '0')
                    || !piece.chars().allMatch(c -> c >= '0' && c <= '9'))
                throw new IllegalArgumentException("Invalid creation trackers");
            int count = Integer.parseInt(piece);
            if (count < 1 || count > MAX_SAF_TRACKERS - total)
                throw new IllegalArgumentException("Invalid creation trackers");
            total += count;
            counts[i] = count;
        }
        return counts;
    }

    private static List<List<String>> groupedTrackerTiers(String[] trackers, int[] counts) {
        if (trackers == null || counts == null || trackers.length > MAX_SAF_TRACKERS)
            throw new IllegalArgumentException("Invalid creation trackers");
        int total = 0;
        for (int count : counts) {
            if (count < 1 || count > MAX_SAF_TRACKERS - total)
                throw new IllegalArgumentException("Invalid creation trackers");
            total += count;
        }
        if (total != trackers.length)
            throw new IllegalArgumentException("Invalid creation trackers");
        var tiers = new java.util.ArrayList<List<String>>(counts.length);
        int offset = 0;
        for (int count : counts) {
            var tier = new java.util.ArrayList<String>(count);
            for (int i = 0; i < count; ++i) {
                String tracker = trackers[offset++];
                if (tracker == null)
                    throw new IllegalArgumentException("Invalid creation trackers");
                validateCreationTracker(tracker);
                tier.add(tracker);
            }
            tiers.add(java.util.Collections.unmodifiableList(tier));
        }
        return java.util.Collections.unmodifiableList(tiers);
    }

    static SafCreation decodeSafCreationArguments(String[] arguments) {
        if (arguments == null || arguments.length > 32)
            throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        for (String argument : arguments)
            if (argument == null || argument.length() > MAX_SAF_ARGUMENT_LENGTH)
                throw new UserMessageException(R.string.torrent_create_trackers_invalid);
        if (arguments.length == 0 || !arguments[0].startsWith(SAF_METADATA_FAMILY))
            return new SafCreation(arguments, "", "", new String[0]);
        String first = arguments[0];
        int space = first.indexOf(' ');
        String token = space < 0 ? first : first.substring(0, space);
        String tracker = space < 0 ? "" : first.substring(space + 1);
        String comment;
        String createdBy;
        String[] webSeeds = new String[0];
        List<List<String>> tiers = null;
        if (token.startsWith(SAF_METADATA_PREFIX_V3)) {
            String body = token.substring(SAF_METADATA_PREFIX_V3.length());
            int firstSeparator = body.indexOf(':');
            int secondSeparator = firstSeparator < 0 ? -1 : body.indexOf(':', firstSeparator + 1);
            int thirdSeparator = secondSeparator < 0 ? -1 : body.indexOf(':', secondSeparator + 1);
            if (firstSeparator < 0 || secondSeparator < 0 || thirdSeparator < 0)
                throw new IllegalArgumentException("Invalid creation metadata");
            String countsToken = body.substring(secondSeparator + 1, thirdSeparator);
            int[] counts = parseSafTierCounts(countsToken);
            String seedList = body.substring(thirdSeparator + 1);
            if (!"-".equals(seedList)) {
                if (seedList.isEmpty())
                    throw new IllegalArgumentException("Invalid creation metadata");
                String[] parts = seedList.split(";", -1);
                if (parts.length > MAX_CREATE_WEB_SEEDS)
                    throw new IllegalArgumentException("Invalid creation metadata");
                for (String part : parts)
                    if (part.isEmpty())
                        throw new IllegalArgumentException("Invalid creation metadata");
                validateCreationWebSeeds(java.util.Arrays.asList(parts), false);
                webSeeds = parts;
            }
            comment = new String(
                    decodeMetadataHex(body.substring(0, firstSeparator), MAX_CREATE_COMMENT_BYTES,
                            R.string.torrent_create_comment_invalid),
                    StandardCharsets.UTF_8);
            createdBy = new String(
                    decodeMetadataHex(body.substring(firstSeparator + 1, secondSeparator),
                            MAX_CREATE_CREATED_BY_BYTES,
                            R.string.torrent_create_created_by_invalid),
                    StandardCharsets.UTF_8);
            String[] rest;
            if (tracker.isEmpty()) {
                rest = new String[arguments.length - 1];
                System.arraycopy(arguments, 1, rest, 0, rest.length);
            } else {
                rest = arguments.clone();
                rest[0] = tracker;
            }
            tiers = groupedTrackerTiers(rest, counts);
            return new SafCreation(rest, comment, createdBy, webSeeds, tiers);
        } else if (token.startsWith(SAF_METADATA_PREFIX_V2)) {
            String body = token.substring(SAF_METADATA_PREFIX_V2.length());
            int firstSeparator = body.indexOf(':');
            int secondSeparator = firstSeparator < 0 ? -1 : body.indexOf(':', firstSeparator + 1);
            if (firstSeparator < 0 || secondSeparator < 0)
                throw new IllegalArgumentException("Invalid creation metadata");
            String seedList = body.substring(secondSeparator + 1);
            if (seedList.isEmpty())
                throw new IllegalArgumentException("Invalid creation metadata");
            String[] parts = seedList.split(";", -1);
            if (parts.length > MAX_CREATE_WEB_SEEDS)
                throw new IllegalArgumentException("Invalid creation metadata");
            for (String part : parts)
                if (part.isEmpty())
                    throw new IllegalArgumentException("Invalid creation metadata");
            validateCreationWebSeeds(java.util.Arrays.asList(parts), false);
            comment = new String(
                    decodeMetadataHex(body.substring(0, firstSeparator), MAX_CREATE_COMMENT_BYTES,
                            R.string.torrent_create_comment_invalid),
                    StandardCharsets.UTF_8);
            createdBy = new String(
                    decodeMetadataHex(body.substring(firstSeparator + 1, secondSeparator),
                            MAX_CREATE_CREATED_BY_BYTES,
                            R.string.torrent_create_created_by_invalid),
                    StandardCharsets.UTF_8);
            webSeeds = parts;
        } else if (token.startsWith(SAF_METADATA_PREFIX)) {
            if (token.length() > SAF_METADATA_PREFIX.length() + MAX_CREATE_COMMENT_BYTES * 2 + 1
                            + MAX_CREATE_CREATED_BY_BYTES * 2)
                throw new IllegalArgumentException("Invalid creation metadata");
            String body = token.substring(SAF_METADATA_PREFIX.length());
            int separator = body.indexOf(':');
            if (separator < 0 || body.indexOf(':', separator + 1) >= 0)
                throw new IllegalArgumentException("Invalid creation metadata");
            comment = new String(
                    decodeMetadataHex(body.substring(0, separator), MAX_CREATE_COMMENT_BYTES,
                            R.string.torrent_create_comment_invalid),
                    StandardCharsets.UTF_8);
            createdBy = new String(
                    decodeMetadataHex(body.substring(separator + 1), MAX_CREATE_CREATED_BY_BYTES,
                            R.string.torrent_create_created_by_invalid),
                    StandardCharsets.UTF_8);
        } else {
            throw new IllegalArgumentException("Invalid creation metadata");
        }
        if (tracker.isEmpty()) {
            String[] rest = new String[arguments.length - 1];
            System.arraycopy(arguments, 1, rest, 0, rest.length);
            return new SafCreation(rest, comment, createdBy, webSeeds);
        }
        String[] rest = arguments.clone();
        rest[0] = tracker;
        return new SafCreation(rest, comment, createdBy, webSeeds);
    }

    static String cancelCreate(int tunnel) {
        if (tunnel < 0)
            throw new IllegalArgumentException("Invalid torrent session");
        return "TORRENT-CREATE-CANCEL " + tunnel;
    }

    /**
     * Bounded comment page request. The daemon retains up to 256
     * comment records (64 of them hidden) but emits at most {@link
     * #COMMENT_PAGE} records per TORRENT-DETAIL response, so paging is
     * an explicit request: offset is the first retained record (0..255)
     * and limit the page size (1..16). Anything else is rejected here
     * exactly as the daemon rejects it, so an out-of-range page never
     * reaches the wire. Offset 0 with the default page keeps the
     * historic {@code TORRENT-DETAIL <tunnel> <id>} line.
     */
    static String commentPage(int tunnel, String torrentId, int offset, int limit) {
        selection(tunnel, torrentId);
        if (offset < 0 || offset > MAX_COMMENT_OFFSET || limit < 1 || limit > COMMENT_PAGE)
            throw new IllegalArgumentException("Invalid comment page");
        if (offset == 0 && limit == COMMENT_PAGE)
            return "TORRENT-DETAIL " + tunnel + " " + torrentId;
        return "TORRENT-DETAIL " + tunnel + " " + torrentId + " " + offset + " " + limit;
    }

    private static void validateCommentId(String commentId) {
        if (commentId == null || !commentId.matches("[0-9]{1,19}"))
            throw new IllegalArgumentException("Invalid comment selection");
        try {
            if (Long.parseLong(commentId) <= 0)
                throw new IllegalArgumentException("Invalid comment selection");
        } catch (NumberFormatException error) {
            throw new IllegalArgumentException("Invalid comment selection");
        }
    }

    static String commentId(int tunnel, String torrentId, String commentId, boolean hide) {
        selection(tunnel, torrentId);
        validateCommentId(commentId);
        return (hide ? "TORRENT-COMMENT-HIDE " : "TORRENT-COMMENT-UNHIDE ") + tunnel + " "
                + torrentId + " " + commentId;
    }

    static String comment(int tunnel, String torrentId, int rating, String owner, String text) {
        selection(tunnel, torrentId);
        if (rating < 0 || rating > 5 || owner == null || text == null || owner.length() > 32
                || text.length() > 512 || owner.indexOf('|') >= 0 || (text.isEmpty() && rating == 0)
                || !safeCommentText(owner) || !safeCommentText(text)
                || (owner + "|" + text).getBytes(StandardCharsets.UTF_8).length > 2046) {
            throw new IllegalArgumentException("Invalid comment or rating");
        }
        return "TORRENT-COMMENT-ADD " + tunnel + " " + torrentId + " " + rating + " " + owner + "|"
                + text;
    }

    private static boolean safeCommentText(String text) {
        return text.codePoints().noneMatch(
                value -> Character.isISOControl(value) || (value >= 0xD800 && value <= 0xDFFF));
    }

    enum Bulk { START_ALL, STOP_ALL, REANNOUNCE_ALL }

    static String bulk(int tunnel, Bulk action) {
        if (tunnel < 0 || action == null)
            throw new IllegalArgumentException("Invalid torrent session");
        return switch (action) {
            case START_ALL -> "TORRENT-START-ALL " + tunnel;
            case STOP_ALL -> "TORRENT-STOP-ALL " + tunnel;
            case REANNOUNCE_ALL -> "TORRENT-REANNOUNCE-ALL " + tunnel;
        };
    }
}
