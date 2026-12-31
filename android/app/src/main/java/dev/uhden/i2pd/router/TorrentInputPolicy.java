/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: bounded torrent page and search input parsing.
 */

package dev.uhden.i2pd.router;

/**
 * Pure input parsing shared by the Torrents page-jump and filter
 * dialogs. Errors are signalled with {@link IllegalArgumentException}
 * so the dialog can render an inline field message without changing
 * the retained filter or page.
 */
final class TorrentInputPolicy {
    private TorrentInputPolicy() {
        // Static policy helpers.
    }

    static int maxPage(int total) {
        return total <= 0 ? 0 : 1 + (total - 1) / 16;
    }

    static int pageNumber(String text, int total) {
        if (text == null || text.isEmpty() || text.length() > 9)
            throw new IllegalArgumentException("Invalid page number");
        for (int i = 0; i < text.length(); ++i) {
            char value = text.charAt(i);
            if (value < '0' || value > '9')
                throw new IllegalArgumentException("Invalid page number");
        }
        int number;
        try {
            number = Integer.parseInt(text);
        } catch (NumberFormatException overflow) {
            throw new IllegalArgumentException("Invalid page number");
        }
        return TorrentControl.ListQuery.jump(number, total);
    }

    static String searchFilter(String text) {
        String value = text == null ? "" : text.trim();
        if (!TorrentControl.ListQuery.validFilter(value))
            throw new IllegalArgumentException("Invalid filter");
        return value;
    }
}
