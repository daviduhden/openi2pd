/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Localizes closed presentation vocabularies at the Android boundary.
 */

package dev.uhden.i2pd.router;

import android.content.Context;

import java.text.NumberFormat;
import java.util.Locale;

/*
 * Presentation-only mappings.
 *
 * <p>Protocol tokens remain unchanged in snapshots and commands.
 * Unknown text remains data. Unrecognized verification flags have
 * their own fallback. This mapper does not redact diagnostics, so
 * callers retain responsibility for safe publication.</p>
 *
 * <p>Never apply these mappings to names, paths, comments, tracker URLs
 * or other user data.</p>
 */
final class UiText {
    private UiText() {
    }

    static int adminNotice(AdminReply reply, int success, int rejection) {
        return switch (reply) {
            case OK -> success;
            case ACCEPTED -> R.string.book_queued;
            case REJECTED -> rejection;
            case UNKNOWN -> R.string.admin_unknown;
        };
    }

    /*
     * Canonical preference value for an explicit per-app locale.
     *
     * <p>An explicit Chinese script takes precedence over the region.
     * Hant and unsupported scripts fall back to English; a bare Chinese
     * tag, CN or SG selects Simplified Chinese. The System preference
     * is represented by an empty AppCompat locale list outside this
     * method, not by a synthetic locale.</p>
     */
    static String languageChoice(Locale locale) {
        if (locale == null)
            return "en";
        return switch (locale.getLanguage()) {
            case "en", "es", "ru" -> locale.getLanguage();
            case "zh" -> {
                String script = locale.getScript();
                String region = locale.getCountry();
                if ("Hant".equals(script))
                    yield "en";
                if ("Hans".equals(script))
                    yield "zh-CN";
                if (!script.isEmpty())
                    yield "en";
                yield region.isEmpty() || "CN".equals(region) || "SG".equals(region) ? "zh-CN"
                                                                                     : "en";
            }
            default -> "en";
        };
    }

    /*
     * Translate the closed torrent-state vocabulary at rendering time.
     *
     * <p>Null or empty tokens render as empty text. New tokens remain
     * visible unchanged, without modifying the snapshot value.
     * The supplied context determines resource selection.</p>
     */
    static String torrentStatus(Context context, String token) {
        if (token == null || token.isEmpty())
            return "";
        int resource = switch (token) {
            case "stopped" -> R.string.torrent_status_stopped;
            case "queued-verify" -> R.string.torrent_status_queued_verify;
            case "verifying" -> R.string.torrent_status_verifying;
            case "queued" -> R.string.torrent_status_queued;
            case "downloading" -> R.string.torrent_status_downloading;
            case "queued-seed" -> R.string.torrent_status_queued_seed;
            case "seeding" -> R.string.torrent_status_seeding;
            case "unknown" -> R.string.status_unknown;
            default -> 0;
        };
        return resource == 0 ? token : context.getString(resource);
    }

    /** Render whole-payload verification independently of progress. */
    static String torrentVerification(Context context, String token) {
        if ("1".equals(token))
            return context.getString(R.string.torrent_verified_all);
        if ("0".equals(token))
            return context.getString(R.string.torrent_not_verified_all);
        return context.getString(R.string.torrent_verification_unknown);
    }

    static String routerStatus(Context context, String token) {
        if (token == null || token.isEmpty())
            return "";
        int resource = switch (token) {
            case "OK" -> R.string.state_connected;
            case "Firewalled" -> R.string.router_status_firewalled;
            case "Proxy" -> R.string.router_status_proxy;
            case "Mesh" -> R.string.router_status_mesh;
            case "Unknown" -> R.string.status_unknown;
            default -> 0;
        };
        return resource == 0 ? token : context.getString(resource);
    }

    // Keep each dialog's localized labels indexed by wire rating.
    static String[] commentRatingOptions(String unrated) {
        return new String[] {unrated, "1/5", "2/5", "3/5", "4/5", "5/5"};
    }

    /*
     * Bounded comment page decision. The server clamps an offset past the
     * retained set to an empty page; an empty non-zero page is corrected
     * to the last page that still holds a record, as the native TUI does.
     */
    record CommentPage(int offset, int count, int total, boolean truncated, int correctionOffset,
            int newerOffset, int olderOffset) {
        boolean needsCorrection() {
            return correctionOffset >= 0;
        }

        boolean hasNewer() {
            return newerOffset >= 0;
        }

        boolean hasOlder() {
            return olderOffset >= 0;
        }
    }

    /*
     * Normalize one server comment slice before display or paging. The
     * displayed range never exceeds total and the page size stays bounded;
     * a malformed reply cannot produce a negative or overlapping slice.
     */
    static CommentPage commentPage(int offset, int count, int total, boolean truncated) {
        final int page = TorrentControl.COMMENT_PAGE;
        final int maxOffset = 255;
        final int maxTotal = maxOffset + 1;
        int safeTotal = Math.max(0, Math.min(total, maxTotal));
        int safeOffset = Math.max(0, Math.min(offset, maxOffset));
        if (safeOffset > safeTotal)
            safeOffset = safeTotal;
        int safeCount = Math.max(0, Math.min(count, page));
        if (safeOffset <= safeTotal) {
            int remaining = safeTotal - safeOffset;
            if (safeCount > remaining)
                safeCount = remaining;
        }
        int correction = -1;
        if (count == 0 && total > 0 && offset > 0) {
            int last = ((Math.min(total, maxTotal) - 1) / page) * page;
            last = Math.min(Math.max(0, last), maxOffset);
            if (last != offset)
                correction = last;
        }
        int newer = -1;
        int older = -1;
        if (correction < 0) {
            if (safeOffset > 0)
                newer = Math.max(0, safeOffset - page);
            if (truncated && safeCount > 0 && safeOffset + safeCount < safeTotal)
                older = Math.min(maxOffset, safeOffset + safeCount);
        }
        return new CommentPage(
                safeOffset, safeCount, safeTotal, truncated, correction, newer, older);
    }

    /*
     * Map only exact, known diagnostics; remote text is not
     * reinterpreted.
     */
    static String diagnostic(Context context, String text) {
        if (text == null || text.isEmpty())
            return "";
        int resource = diagnosticResource(text);
        return resource == 0 ? text : context.getString(resource);
    }

    // Unknown reply text can include request or provider data. Only
    // publish a recognized diagnostic through the UI resource table.
    static int torrentFailure(String text) {
        if ("control busy".equals(text))
            return R.string.torrent_busy;
        if ("router stopped".equals(text) || "torrent service is stopped".equals(text))
            return R.string.operation_native_unavailable;
        if ("torrent tunnel not found".equals(text))
            return R.string.torrent_invalid_session;
        if ("torrent not found".equals(text))
            return R.string.torrent_invalid_selection;
        if ("paused public torrent required".equals(text))
            return R.string.torrent_tracker_paused;
        int resource = text == null ? 0 : diagnosticResource(text);
        return resource == 0 ? R.string.torrent_operation_failed_generic : resource;
    }

    private static int diagnosticResource(String text) {
        return switch (text) {
            case "Permission denied" -> R.string.operation_permission_denied;
            case "I/O operation failed", "request failed" -> R.string.operation_io_failed;
            case "Operation timed out", "No response", "command timed out" ->
                R.string.operation_timed_out;
            case "command outcome unknown" -> R.string.torrent_command_unknown;
            case "removal unavailable" -> R.string.torrent_removal_unavailable;
            case "payload storage unavailable" -> R.string.torrent_error_location;
            case "recheck payload storage before resuming" -> R.string.torrent_storage_recheck;
            case "Operation cancelled" -> R.string.operation_cancelled;
            case "Service is stopping" -> R.string.operation_service_stopping;
            case "Native router unavailable" -> R.string.operation_native_unavailable;
            case "Invalid operation" -> R.string.operation_invalid;
            case "Operation failed" -> R.string.operation_failed;
            case "Malformed metaInfo" -> R.string.torrent_error_metainfo;
            case "Torrent storage location unavailable" -> R.string.torrent_error_location;
            case "Non-supported version" -> R.string.torrent_error_version;
            case "Filesystem error" -> R.string.torrent_error_filesystem;
            case "Random source failure" -> R.string.torrent_error_random;
            case "Invalid magnet link" -> R.string.torrent_invalid_magnet;
            case "Invalid torrent selection", "Invalid comment selection", "Invalid comment ID" ->
                R.string.torrent_invalid_selection;
            case "Invalid metainfo text" -> R.string.torrent_invalid_metainfo;
            case "Invalid I2P tracker URL",
                    "Use an http:// or udp:// I2P tracker without credentials" ->
                R.string.torrent_invalid_tracker;
            case "Invalid comment or rating", "Invalid comment page" ->
                R.string.torrent_invalid_comment;
            case "Invalid torrent session" -> R.string.torrent_invalid_session;
            case "invalid comment view", "visible local comment and rating 0-5 required",
                    "comment ID not found", "comment ID not found or visible comment budget full",
                    "comments disabled, duplicate, invalid or full",
                    "invalid or oversized comment" ->
                R.string.torrent_invalid_comment;
            case "comments disabled for private torrents" -> R.string.torrent_comments_private;
            case "Invalid control response", "Invalid control header", "Invalid control payload",
                    "Invalid response length", "Invalid response field", "Duplicate response field",
                    "malformed response", "oversized response" ->
                R.string.torrent_invalid_response;
            case "clock-skew", "Clock skew" -> R.string.router_error_clock;
            case "offline", "Offline" -> R.string.status_offline;
            case "symmetric-nat", "Symmetric NAT" -> R.string.router_error_symmetric_nat;
            case "full-cone-nat", "Full cone NAT" -> R.string.router_error_full_cone_nat;
            case "no-descriptors", "No descriptors" -> R.string.router_error_descriptors;
            default -> 0;
        };
    }

    /*
     * Format a whole percentage after clamping it to the display range.
     *
     * <p>Formatters are created per call rather than shared: mutable
     * NumberFormat instances must not carry locale or synchronization
     * state between independently rendered snapshots.</p>
     */
    static String percent(Context context, int value) {
        return NumberFormat.getPercentInstance(locale(context))
                .format(Math.max(0, Math.min(value, 100)) / 100.0);
    }

    /*
     * Numeric control fields use invariant wire syntax until rendering.
     */
    static String counter(Context context, String token) {
        if (token == null)
            return context.getString(R.string.value_unknown);
        try {
            return UiFormat.count(context, Long.parseLong(token));
        } catch (NumberFormatException ignored) {
            return context.getString(R.string.value_unknown);
        }
    }

    /*
     * Parse invariant peer progress, then format in the context locale.
     *
     * <p>Malformed or non-finite input becomes the unknown-value label.
     * Finite values are clamped to 0..100 and shown with at most one
     * decimal. Localized output is never a command operand.</p>
     */
    static String peerProgress(Context context, String token) {
        if (token == null)
            return context.getString(R.string.value_unknown);
        try {
            double value = Double.parseDouble(token);
            if (Double.isNaN(value) || Double.isInfinite(value))
                return context.getString(R.string.value_unknown);
            NumberFormat format = NumberFormat.getPercentInstance(locale(context));
            format.setMaximumFractionDigits(1);
            return format.format(Math.max(0.0, Math.min(value, 100.0)) / 100.0);
        } catch (NumberFormatException ignored) {
            return context.getString(R.string.value_unknown);
        }
    }

    private static Locale locale(Context context) {
        var locales = context.getResources().getConfiguration().getLocales();
        return locales.isEmpty() ? Locale.ENGLISH : locales.get(0);
    }
}
