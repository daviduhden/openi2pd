/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: dashboard preferences regression.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class DashboardLayoutTest {
    @Test
    public void savedOrderIsStableAcrossRotationAndMigration() {
        DashboardLayout layout = DashboardLayout.restore("Pp?xrR");
        assertEquals("PrUTDAS", layout.save());
        assertFalse(layout.visible(1));
        assertEquals(2, layout.card(1));
        layout = DashboardLayout.restore(layout.move(1, -1).save());
        assertEquals("rPUTDAS", layout.save());
        assertTrue(layout.toggle(0).visible(0));
        assertSame(layout, layout.move(0, -1));
        assertSame(layout, layout.move(6, 1));
        assertSame(layout, layout.move(3, 2));
    }

    @Test
    public void malformedStateFallsBackAndAllOptionalCardsCanBeHidden() {
        assertEquals(DashboardLayout.DEFAULT, DashboardLayout.restore(null).save());
        assertEquals(DashboardLayout.DEFAULT, DashboardLayout.restore("p".repeat(33)).save());
        DashboardLayout hidden = DashboardLayout.restore("uprtdas");
        for (int i = 0; i < DashboardLayout.DEFAULT.length(); ++i) {
            assertFalse(hidden.visible(i));
            assertEquals(i, hidden.card(i));
        }
    }
}
