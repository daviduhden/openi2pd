/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: independent address-book list refresh state.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class AddressBookRefreshTest {
    @Test
    public void refreshStaysActiveUntilBothReadsComplete() {
        var tracker = new AddressBookFragment.RefreshTracker();
        assertFalse(tracker.active());
        assertFalse(tracker.begin(0));
        assertTrue(tracker.begin(2));
        assertFalse(tracker.begin(2));
        assertTrue(tracker.active());
        assertFalse(tracker.complete());
        assertTrue("one outstanding read must keep mutations blocked", tracker.active());
        assertTrue(tracker.complete());
        assertFalse(tracker.active());
        assertTrue(tracker.complete());
        assertFalse(tracker.active());
        assertTrue(tracker.begin(2));
        tracker.reset();
        assertFalse(tracker.active());
    }
}
