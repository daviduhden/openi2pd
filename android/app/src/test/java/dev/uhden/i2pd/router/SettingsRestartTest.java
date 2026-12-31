/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: Settings restart confirmation admission.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class SettingsRestartTest {
    @Test
    public void switchAndListSavesNeedNoEditorToOfferRestart() {
        assertTrue(SettingsRestart.canConfirm(true, true, false, true, true));
        assertTrue(SettingsRestart.canOffer(true, false, false));
        assertFalse(SettingsRestart.canOffer(true, false, true));
        assertFalse(SettingsRestart.shouldDefer(true, false, false));
    }

    @Test
    public void staleOrBackgroundViewsCannotConfirmRestart() {
        assertFalse(SettingsRestart.canConfirm(false, true, false, true, true));
        assertFalse(SettingsRestart.canConfirm(true, false, false, true, true));
        assertFalse(SettingsRestart.canConfirm(true, true, true, true, true));
        assertFalse(SettingsRestart.canConfirm(true, true, false, false, true));
        assertFalse(SettingsRestart.canConfirm(true, true, false, true, false));
    }

    @Test
    public void closingEditorDefersAndShowingDialogPreventsStacking() {
        assertTrue(SettingsRestart.shouldDefer(true, true, false));
        assertFalse(SettingsRestart.canOffer(true, true, false));
        assertFalse(SettingsRestart.canOffer(true, false, true));
        assertFalse(SettingsRestart.shouldDefer(true, false, true));
        assertFalse(SettingsRestart.shouldDefer(true, true, true));
        assertFalse(SettingsRestart.canOffer(false, false, false));
        assertFalse(SettingsRestart.shouldDefer(false, true, false));
    }
}
