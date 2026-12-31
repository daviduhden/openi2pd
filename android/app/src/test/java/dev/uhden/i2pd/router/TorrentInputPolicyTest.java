/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: bounded Torrents page jump and search filter parsing.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;

import org.junit.Test;

public final class TorrentInputPolicyTest {
    @Test
    public void pageNumbersMapToBoundedOffsets() {
        assertEquals(0, TorrentInputPolicy.maxPage(0));
        assertEquals(1, TorrentInputPolicy.maxPage(1));
        assertEquals(1, TorrentInputPolicy.maxPage(16));
        assertEquals(2, TorrentInputPolicy.maxPage(17));
        assertEquals(0, TorrentInputPolicy.pageNumber("1", 65));
        assertEquals(64, TorrentInputPolicy.pageNumber("5", 65));
    }

    @Test
    public void rejectsInvalidAndOutOfRangePageNumbers() {
        for (String text : new String[] {null, "", "0", "-1", " 1", "1 ", "1a", "9999999999"})
            assertThrows(IllegalArgumentException.class,
                    () -> TorrentInputPolicy.pageNumber(text, 65));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentInputPolicy.pageNumber("6", 65));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentInputPolicy.pageNumber("1", 0));
    }

    @Test
    public void searchFilterTrimsAndEnforcesTheWireBound() {
        assertEquals("", TorrentInputPolicy.searchFilter(null));
        assertEquals("", TorrentInputPolicy.searchFilter("   "));
        assertEquals("needle", TorrentInputPolicy.searchFilter("  needle  "));
        assertEquals("ñ".repeat(128), TorrentInputPolicy.searchFilter("ñ".repeat(128)));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentInputPolicy.searchFilter("ñ".repeat(129)));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentInputPolicy.searchFilter("line\ntwo"));
        assertThrows(IllegalArgumentException.class,
                () -> TorrentInputPolicy.searchFilter("a".repeat(257)));
    }
}
