/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CommentPresentationTest.
 *
 * Pure-JVM tests for comment rating labels and bounded paging.
 * No Android Context, emulator or native library is used.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import org.junit.Test;

public final class CommentPresentationTest {
    private static final int PAGE = TorrentControl.COMMENT_PAGE;

    @Test
    public void ratingLabelsRetainTheDialogLocaleAndWireOrder() {
        String[] first = UiText.commentRatingOptions("Unrated");
        String[] second = UiText.commentRatingOptions("Sin valorar");
        assertEquals("Unrated", first[0]);
        assertEquals("Sin valorar", second[0]);
        assertEquals(6, second.length);
        for (int rating = 1; rating <= 5; ++rating)
            assertEquals(rating + "/5", second[rating]);
    }

    @Test
    public void newestAndOlderPagesExposeBothDirections() {
        var newest = UiText.commentPage(0, 16, 17, true);
        assertEquals(0, newest.offset());
        assertEquals(16, newest.count());
        assertEquals(17, newest.total());
        assertTrue(newest.truncated());
        assertFalse(newest.hasNewer());
        assertTrue(newest.hasOlder());
        assertEquals(16, newest.olderOffset());
        assertFalse(newest.needsCorrection());

        var last = UiText.commentPage(16, 1, 17, false);
        assertEquals(16, last.offset());
        assertEquals(1, last.count());
        assertTrue(last.hasNewer());
        assertEquals(0, last.newerOffset());
        assertFalse(last.hasOlder());
        assertFalse(last.needsCorrection());

        var middle = UiText.commentPage(16, 16, 48, true);
        assertTrue(middle.hasNewer());
        assertEquals(0, middle.newerOffset());
        assertTrue(middle.hasOlder());
        assertEquals(32, middle.olderOffset());
    }

    @Test
    public void staleEmptyPageCorrectsToLastRetainedPage() {
        var stale = UiText.commentPage(32, 0, 17, false);
        assertTrue(stale.needsCorrection());
        assertEquals(16, stale.correctionOffset());
        assertEquals(17, stale.offset());
        assertEquals(0, stale.count());
        assertFalse(stale.hasNewer());
        assertFalse(stale.hasOlder());

        var single = UiText.commentPage(16, 0, 16, false);
        assertTrue(single.needsCorrection());
        assertEquals(0, single.correctionOffset());

        var newestEmpty = UiText.commentPage(0, 0, 17, false);
        assertFalse(newestEmpty.needsCorrection());
        assertFalse(newestEmpty.hasNewer());
        assertFalse(newestEmpty.hasOlder());
    }

    @Test
    public void displayedRangeIsClampedAndNeverExceedsTotal() {
        var malformed = UiText.commentPage(10, 16, 12, true);
        assertEquals(10, malformed.offset());
        assertEquals(2, malformed.count());
        assertEquals(12, malformed.total());
        assertTrue(malformed.offset() + malformed.count() <= malformed.total());
        assertFalse(malformed.hasOlder());
        assertTrue(malformed.hasNewer());

        var capped = UiText.commentPage(0, 16, 300, true);
        assertEquals(256, capped.total());
        assertEquals(16, capped.count());
        assertTrue(capped.hasOlder());

        var beyond = UiText.commentPage(255, 16, 256, false);
        assertEquals(255, beyond.offset());
        assertEquals(1, beyond.count());
        assertTrue(beyond.offset() + beyond.count() <= beyond.total());
        assertEquals(Math.max(0, 255 - PAGE), beyond.newerOffset());
    }
}
