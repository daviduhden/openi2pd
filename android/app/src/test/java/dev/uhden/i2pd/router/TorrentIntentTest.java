/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TorrentIntentTest.
 *
 * Pure-JVM regression for external magnet and torrent VIEW intents.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class TorrentIntentTest {
    private static final String HASH = "0123456789abcdef0123456789abcdef01234567";
    private static final String MAGNET = "magnet:?xt=urn:btih:" + HASH + "&dn=Example";

    @Test
    public void acceptsBoundedMagnetViews() {
        TorrentIntent.Incoming incoming =
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, MAGNET, null);
        assertNotNull(incoming);
        assertTrue(incoming.magnet());
        assertEquals(MAGNET, incoming.value());
        TorrentIntent.Incoming typed =
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, MAGNET, TorrentIntent.MIME_TORRENT);
        assertNotNull(typed);
        assertTrue(typed.magnet());
    }

    @Test
    public void acceptsOnlyGrantedContentTorrentDocuments() {
        String uri = "content://provider/torrents/example.torrent";
        TorrentIntent.Incoming incoming =
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, uri, TorrentIntent.MIME_TORRENT);
        assertNotNull(incoming);
        assertFalse(incoming.magnet());
        assertEquals(uri, incoming.value());
        assertNotNull(
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, uri, " application/x-bittorrent "));
    }

    @Test
    public void documentDismissalMatchesOnlyTheSameNonMagnetPayload() {
        String uri = "content://provider/torrents/example.torrent";
        TorrentIntent.Incoming document =
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, uri, TorrentIntent.MIME_TORRENT);
        assertNotNull(document);
        assertTrue(document.matchesDocument(uri));
        assertFalse(document.matchesDocument(uri + ".other"));
        assertFalse(document.matchesDocument(null));
        TorrentIntent.Incoming magnet =
                TorrentIntent.parse(TorrentIntent.ACTION_VIEW, MAGNET, null);
        assertNotNull(magnet);
        assertFalse(magnet.matchesDocument(MAGNET));
    }

    @Test
    public void rejectsOtherActionsSchemesTypesAndMalformedInputs() {
        assertNull(TorrentIntent.parse(null, MAGNET, null));
        assertNull(TorrentIntent.parse("android.intent.action.SEND", MAGNET, null));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW, "", null));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW, "file:///sdcard/example.torrent",
                TorrentIntent.MIME_TORRENT));
        assertNull(TorrentIntent.parse(
                TorrentIntent.ACTION_VIEW, "content://provider/example.torrent", "text/plain"));
        assertNull(TorrentIntent.parse(
                TorrentIntent.ACTION_VIEW, "content://provider/example.torrent", null));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW, "content:///missing-authority",
                TorrentIntent.MIME_TORRENT));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW,
                "content://provider/example.torrent\nnext", TorrentIntent.MIME_TORRENT));
        assertNull(TorrentIntent.parse(
                TorrentIntent.ACTION_VIEW, "content://provider/a b", TorrentIntent.MIME_TORRENT));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW,
                "content://"
                        + "a".repeat(4096),
                TorrentIntent.MIME_TORRENT));
        assertNull(TorrentIntent.parse(
                TorrentIntent.ACTION_VIEW, "magnet:?xt=urn:btih:" + HASH + "\n", null));
        assertNull(TorrentIntent.parse(
                TorrentIntent.ACTION_VIEW, "magnet:?xt=urn:btih:" + HASH + "\u00e9", null));
        assertNull(TorrentIntent.parse(TorrentIntent.ACTION_VIEW,
                "magnet:?xt=urn:btih:" + HASH + "&x="
                        + "a".repeat(2048),
                null));
    }
}
