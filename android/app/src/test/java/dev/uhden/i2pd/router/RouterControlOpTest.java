/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlOpTest.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;

import org.junit.Test;

/** JVM fixtures for the closed Binder operation grammar. */
public final class RouterControlOpTest {
    private static final String HASH = "0123456789abcdef0123456789abcdef01234567";
    private static final String LABEL = "a".repeat(52);

    @Test
    public void documentAndStorageOperandsAreClosed() {
        var local = RouterControlOp.LOCAL_RESEED;
        assertEquals(local,
                RouterControlOp.decode(local.code, 0, 0, new String[] {"content://provider/file"}));
        for (String bad : new String[] {"file:///file", "content://", "content:///file",
                     "content://provider/a b", "content://provider/a\nb"})
            assertNull(RouterControlOp.decode(local.code, 0, 0, new String[] {bad}));

        var export = RouterControlOp.EXPORT;
        assertEquals(export,
                RouterControlOp.decode(
                        export.code, 0, 0, new String[] {"content://provider/out", "1"}));
        assertEquals(export,
                RouterControlOp.decode(export.code, 0, 0,
                        new String[] {"content://provider/out", "9223372036854775807"}));
        for (String[] bad : new String[][] {{"file:///out", "1"}, {"content://provider/out", "0"},
                     {"content://provider/out", "01"},
                     {"content://provider/out", "9223372036854775808"},
                     {"content://provider/out", "1\n"}})
            assertNull(RouterControlOp.decode(export.code, 0, 0, bad));

        var importOp = RouterControlOp.IMPORT;
        assertEquals(importOp,
                RouterControlOp.decode(
                        importOp.code, 3, 0, new String[] {"content://provider/file"}));
        assertNull(RouterControlOp.decode(
                importOp.code, -1, 0, new String[] {"content://provider/file"}));
        assertNull(RouterControlOp.decode(importOp.code, 0, 0, new String[] {"content://"}));

        for (var storage :
                new RouterControlOp[] {RouterControlOp.DETACH, RouterControlOp.STORAGE}) {
            assertEquals(storage, RouterControlOp.decode(
                                          storage.code, 0, 0, new String[] {"Torrents", HASH}));
            assertNull(RouterControlOp.decode(
                    storage.code, 1, 0, new String[] {"Torrents", HASH}));
            for (String[] bad : new String[][] {{"", HASH}, {"bad\ntunnel", HASH},
                         {"Torrents", HASH.substring(1)}, {"Torrents", HASH + "0"},
                         {"Torrents", "g".repeat(40)}})
                assertNull(RouterControlOp.decode(storage.code, 0, 0, bad));
        }

        var torrent = RouterControlOp.TORRENT;
        assertEquals(torrent,
                RouterControlOp.decode(
                        torrent.code, 0, 0, new String[] {"I2PDTUI/1 TORRENT-START 0 7"}));
        assertNull(RouterControlOp.decode(torrent.code, 0, 0, new String[] {"TORRENT-START 0 7"}));
        assertNull(RouterControlOp.decode(
                torrent.code, 0, 0, new String[] {"I2PDTUI/1 TORRENT-COMMENT-ADD 0 7 0 a|b\nc"}));
        assertNull(RouterControlOp.decode(torrent.code, 0, 0,
                new String[] {"I2PDTUI/1 "
                        + "x".repeat(4087)}));

        var create = RouterControlOp.CREATE;
        assertEquals(create,
                RouterControlOp.decode(create.code, 262144, 3,
                        new String[] {"content://provider/source", "http://tracker.i2p/announce"}));
        assertNull(RouterControlOp.decode(create.code, 262144, 3,
                new String[] {"content://provider/source", "http://tracker.i2p/announce\nx"}));
        assertNull(RouterControlOp.decode(create.code, 262144, 3, new String[] {"file:///source"}));
    }

    @Test
    public void payloadGrantRequiresTheSelectedTunnelAndCanonicalTorrentId() {
        var op = RouterControlOp.TREE;
        String uri = "content://provider/tree/folder";
        String[] valid = {"Torrents", HASH, uri, "2147483647", "9223372036854775807"};
        assertEquals(op, RouterControlOp.decode(op.code, 0, 0, valid));
        assertEquals(op, RouterControlOp.decode(op.code, 7, 0, valid));
        assertNull(RouterControlOp.decode(op.code, -1, 0, valid));
        assertNull(RouterControlOp.decode(op.code, 7, 1, valid));
        // A pre-upgrade request lacks a row or a list revision.
        assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"Torrents", HASH, uri}));
        assertNull(RouterControlOp.decode(
                op.code, 0, 0, new String[] {"Torrents", HASH, uri, "1"}));
        for (String revision : new String[] {"", "0", "01", "-1", "9223372036854775808", "1\n"})
            assertNull(RouterControlOp.decode(
                    op.code, 0, 0, new String[] {"Torrents", HASH, uri, "1", revision}));
        for (String id : new String[] {"", "0", "01", "2147483648", "-1", "1\n", "1 2"})
            assertNull(RouterControlOp.decode(
                    op.code, 0, 0, new String[] {"Torrents", HASH, uri, id, "1"}));
        for (String[] bad : new String[][] {{"", HASH, uri, "1", "1"},
                     {"bad\ntunnel", HASH, uri, "1", "1"},
                     {"t".repeat(1025), HASH, uri, "1", "1"},
                     {"Torrents", HASH.substring(1), uri, "1", "1"},
                     {"Torrents", "g".repeat(40), uri, "1", "1"},
                     {"Torrents", HASH, "content://", "1", "1"},
                     {"Torrents", HASH, "file:///tmp", "1", "1"}})
            assertNull(RouterControlOp.decode(op.code, 0, 0, bad));
    }

    @Test
    public void adminOperandsAreClosed() {
        var tunnel = RouterControlOp.TUNNEL;
        assertEquals(tunnel, RouterControlOp.decode(tunnel.code, 0, 1, new String[] {"web"}));
        assertNull(RouterControlOp.decode(tunnel.code, 0, 0, new String[] {"two words"}));
        assertNull(RouterControlOp.decode(tunnel.code, 0, 0, new String[] {"web\n"}));
        assertNull(RouterControlOp.decode(tunnel.code, 0, 2, new String[] {"web"}));

        var ban = RouterControlOp.BAN;
        String routerHash = "A".repeat(43) + "=";
        assertEquals(ban, RouterControlOp.decode(ban.code, 0, 0, new String[] {routerHash}));
        assertNull(RouterControlOp.decode(ban.code, 0, 0, new String[] {routerHash + " "}));

        var bandwidth = RouterControlOp.BANDWIDTH;
        assertEquals(bandwidth, RouterControlOp.decode(bandwidth.code, 0, 0, new String[] {"K"}));
        assertNull(RouterControlOp.decode(bandwidth.code, 0, 0, new String[] {"k"}));

        var share = RouterControlOp.SHARE;
        assertEquals(share, RouterControlOp.decode(share.code, 0, 0, new String[0]));
        assertEquals(share, RouterControlOp.decode(share.code, 100, 0, new String[0]));
        assertNull(RouterControlOp.decode(share.code, -1, 0, new String[0]));
        assertNull(RouterControlOp.decode(share.code, 101, 0, new String[0]));

        var level = RouterControlOp.LOG_LEVEL;
        assertEquals(level, RouterControlOp.decode(level.code, 0, 0, new String[] {"debug"}));
        assertNull(RouterControlOp.decode(level.code, 0, 0, new String[] {"DEBUG"}));
        assertNull(RouterControlOp.decode(level.code, 0, 0, new String[] {"verbose"}));

        for (var block : new RouterControlOp[] {RouterControlOp.BLOCK, RouterControlOp.UNBLOCK}) {
            assertEquals(
                    block, RouterControlOp.decode(block.code, 0, 0, new String[] {"*.site.i2p"}));
            for (String bad : new String[] {"site.i2p ", "site.i2p\n", ".site.i2p", "-site.i2p",
                         "a..b.i2p", "a.i2", "*.example.com", "a/b.i2p"})
                assertNull(RouterControlOp.decode(block.code, 0, 0, new String[] {bad}));
        }

        var remove = RouterControlOp.REMOVE;
        assertEquals(remove, RouterControlOp.decode(remove.code, 0, 0, new String[] {"site.i2p"}));
        assertNull(RouterControlOp.decode(remove.code, 0, 0, new String[] {"site.i2p\n"}));
        var add = RouterControlOp.ADD;
        assertEquals(
                add, RouterControlOp.decode(add.code, 0, 0, new String[] {"site.i2p", "AAAA"}));
        assertNull(RouterControlOp.decode(add.code, 0, 0, new String[] {"site.i2p", "AA\tAA"}));
        var subscribe = RouterControlOp.SUBSCRIBE;
        assertEquals(subscribe,
                RouterControlOp.decode(
                        subscribe.code, 0, 1, new String[] {"http://reg.i2p/hosts.txt"}));
        assertNull(RouterControlOp.decode(
                subscribe.code, 0, 0, new String[] {"http://reg.i2p/hosts.txt\n"}));
    }

    @Test
    public void conflictReviewsAndResolutionsAreClosed() {
        var review = RouterControlOp.REVIEW;
        String name = "site.i2p";
        String label = "a".repeat(52);
        for (String line :
                new String[] {"ADDRESS-CONFLICTS", "ADDRESS-CONFLICTS 1", "ADDRESS-CONFLICTS 200",
                        "ADMIN ADDRESS-CONFLICT-ADOPT 42 " + name + " " + label,
                        "ADMIN ADDRESS-CONFLICT-KEEP 18446744073709551615 Site.I2P " + label})
            assertEquals(review, RouterControlOp.decode(review.code, 0, 0, new String[] {line}));
        for (String line : new String[] {"ADDRESS-CONFLICTS 0", "ADDRESS-CONFLICTS 01",
                     "ADDRESS-CONFLICTS 201", "ADDRESS-CONFLICTS 1 extra",
                     "ADDRESS-CONFLICTS 200\n",
                     "ADMIN ADDRESS-CONFLICT-ADOPT 0 " + name + " " + label,
                     "ADMIN ADDRESS-CONFLICT-KEEP 0 " + name + " " + label,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 18446744073709551616 " + name + " " + label,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 01 " + name + " " + label,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 " + name,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 " + name + " " + label + " extra",
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42  " + name + " " + label,
                     "ADDRESS-CONFLICT-ADOPT 42 " + name + " " + label,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 site " + label,
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 http://site.i2p " + label,
                     "ADMIN ADDRESS-CONFLICT-KEEP 42 proxy.i2p " + label,
                     "ADMIN ADDRESS-CONFLICT-KEEP 42 a--b.i2p " + label,
                     "ADMIN ADDRESS-CONFLICT-KEEP 42 site.i2p "
                             + "A".repeat(52),
                     "ADMIN ADDRESS-CONFLICT-KEEP 42 site.i2p "
                             + "a".repeat(51) + "b",
                     "ADMIN ADDRESS-CONFLICT-KEEP 42 site.i2p "
                             + "a".repeat(51) + "1",
                     "ADMIN ADDRESS-CONFLICT-ADOPT 42 " + name + " " + label + "\n"})
            assertNull(RouterControlOp.decode(review.code, 0, 0, new String[] {line}));
    }

    @Test
    public void identityVisualReviewsAreClosed() {
        var review = RouterControlOp.REVIEW;
        String ticket = "0123456789abcdef".repeat(2);
        for (String line : new String[] {"IDENTITY-ART router", "IDENTITY-ART service " + ticket,
                     "IDENTITY-ICON router", "IDENTITY-ICON service " + ticket})
            assertEquals(review, RouterControlOp.decode(review.code, 0, 0, new String[] {line}));
        String marker = "SECRET_OPERAND_MARKER";
        String upperTicket = "A".repeat(32);
        String b32 = "a".repeat(52);
        String base64 = "A".repeat(43) + "=";
        for (String command : new String[] {"IDENTITY-ART", "IDENTITY-ICON"}) {
            for (String bad : new String[] {"", "router ", " router", "ROUTER", "service",
                         "service " + ticket + " extra", "service " + ticket + " ",
                         "service " + upperTicket, "service " + ticket.substring(1),
                         "service " + ticket + "0", "service " + b32, "service " + base64,
                         "service " + marker, "service " + ticket + "\n", "@1 router",
                         "@1 service " + ticket}) {
                assertNull(command + " " + bad,
                        RouterControlOp.decode(
                                review.code, 0, 0, new String[] {command + " " + bad}));
            }
        }
        assertNull(RouterControlOp.decode(
                review.code, 0, 0, new String[] {"IDENTITY-ICON service " + ticket + " extra"}));
        assertNull(RouterControlOp.decode(
                review.code, 0, 0, new String[] {"@1 IDENTITY-ICON router"}));
    }

    @Test
    public void reviewRevisionAndOperandBoundsStayCanonical() {
        var review = RouterControlOp.REVIEW;
        assertEquals(review,
                RouterControlOp.decode(review.code, 0, 0,
                        new String[] {"ADMIN ADDRESS-NOTE 18446744073709551615 site.i2p " + LABEL
                                + " *"}));
        assertNull(RouterControlOp.decode(review.code, 0, 0,
                new String[] {"ADMIN ADDRESS-NOTE 18446744073709551616 site.i2p " + LABEL + " *"}));
        assertNull(RouterControlOp.decode(
                review.code, 0, 0, new String[] {"ADMIN ADDRESS-NOTE 0 site.i2p " + LABEL + " *"}));
        assertEquals(review,
                RouterControlOp.decode(
                        review.code, 0, 0, new String[] {"ADDRESS-NOTE site.i2p " + LABEL}));
        assertNull(RouterControlOp.decode(review.code, 0, 0,
                new String[] {"ADMIN PRIVATE-BIND 18446744073709551616 strict site.i2p "
                        + "A".repeat(516)}));
        assertNull(RouterControlOp.decode(review.code, 0, 0,
                new String[] {"ADMIN ADDRESS-CAS 18446744073709551616 site.i2p "
                        + "A".repeat(516)}));
    }
}
