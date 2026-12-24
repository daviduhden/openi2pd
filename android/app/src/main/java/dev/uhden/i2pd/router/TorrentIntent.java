/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentIntent.
 *
 * Validates external magnet and torrent-document VIEW intents before
 * they reach the torrent UI.
 */

package dev.uhden.i2pd.router;

/**
 * Pure parser for exported torrent intents.
 *
 * <p>Only a bounded ASCII magnet link or a user-granted HTTP-style
 * {@code content://} document with the torrent MIME type is accepted.
 * File paths, other schemes and malformed links are ignored so the
 * exported launcher activity cannot be used to submit arbitrary
 * locations or commands to the torrent engine.</p>
 */
final class TorrentIntent {
    static final String ACTION_VIEW = "android.intent.action.VIEW";
    static final String MIME_TORRENT = "application/x-bittorrent";
    private static final int MAX_MAGNET = 2048;
    private static final int MAX_DOCUMENT = 4096;

    private TorrentIntent() {
        // Static parser.
    }

    record Incoming(boolean magnet, String value) {
        Incoming {
            value = value == null ? "" : value;
        }

        /*
         * True only for the same non-magnet document payload. Dialog
         * dismissal and cancellation use this to retire the matching
         * pending item without clearing a newer intent.
         */
        boolean matchesDocument(String document) {
            return !magnet && value.equals(document);
        }
    }

    /*
     * Parse one VIEW intent. A malformed value is rejected rather than
     * trimmed or repaired so the URI shown to the operator matches the
     * exact operand that will be used.
     */
    static Incoming parse(String action, String data, String mimeType) {
        if (!ACTION_VIEW.equals(action) || data == null || data.isEmpty())
            return null;
        if (data.length() <= MAX_MAGNET && data.startsWith("magnet:?")
                && TorrentControl.acceptsMagnet(data)) {
            return new Incoming(true, data);
        }
        if (!MIME_TORRENT.equalsIgnoreCase(mimeType == null ? "" : mimeType.trim())
                || data.length() > MAX_DOCUMENT
                || !data.matches("content://[^\\p{Cc}\\p{Cf} /][^\\p{Cc}\\p{Cf} ]*"))
            return null;
        return new Incoming(false, data);
    }
}
