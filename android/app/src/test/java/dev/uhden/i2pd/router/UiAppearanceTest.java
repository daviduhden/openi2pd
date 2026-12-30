/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: presentation preference decoding without Android services.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import java.util.Map;

import org.junit.Test;

public final class UiAppearanceTest {
    @Test
    public void overlappingPrivateViewsCannotClearAnotherClaim() {
        Object mail = new Object();
        Object chat = new Object();
        var claims = new UiAppearance.PrivateViews(false);
        claims.acquire(mail);
        claims.acquire(chat);
        claims.acquire(chat);
        assertFalse(claims.release(mail));
        assertFalse(claims.release(mail));
        assertFalse(claims.mayClear(false));
        assertTrue(claims.release(chat));
        assertFalse(claims.mayClear(true));
        assertTrue(claims.mayClear(false));
        var protectedHost = new UiAppearance.PrivateViews(true);
        protectedHost.acquire(mail);
        assertTrue(protectedHost.release(mail));
        assertFalse(protectedHost.mayClear(false));
    }

    @Test
    public void defaultsFollowSystemWithBrandColorsAndCaptureOptIn() {
        var defaults = UiAppearance.Choices.from(Map.of());
        assertEquals(UiAppearance.Theme.SYSTEM, defaults.theme());
        assertFalse(defaults.dynamic());
        assertFalse(defaults.contrast());
        assertFalse(defaults.reduceMotion());
        assertFalse(defaults.protect());
        for (var theme : UiAppearance.Theme.values())
            assertEquals(theme, UiAppearance.Theme.from(theme.key));
    }

    @Test
    public void oledUsesAnIndependentValueAndKeepsTheDynamicChoice() {
        var choices = UiAppearance.Choices.from(Map.of(
                UiAppearance.THEME, "oled", UiAppearance.DYNAMIC, true));
        assertEquals(UiAppearance.Theme.OLED, choices.theme());
        assertFalse(choices.useDynamic(false));
        assertTrue(choices.useDynamic(true));
        assertFalse(choices.protect());
        assertEquals(UiAppearance.Theme.SYSTEM, UiAppearance.Theme.from("OLED"));
    }

    @Test
    public void systemOrAppCanRequestReducedMotion() {
        var defaults = UiAppearance.Choices.from(Map.of());
        assertTrue(defaults.motionEnabled(true));
        assertFalse(defaults.motionEnabled(false));
        var reduced = UiAppearance.Choices.from(Map.of(UiAppearance.REDUCE_MOTION, true));
        assertFalse(reduced.motionEnabled(true));
        assertFalse(reduced.motionEnabled(false));
        assertFalse(UiAppearance.Choices.from(Map.of(UiAppearance.REDUCE_MOTION, false))
                            .motionEnabled(false));
        assertFalse(UiAppearance.Choices.from(Map.of(UiAppearance.REDUCE_MOTION, "false"))
                            .motionEnabled(true));
    }

    @Test
    public void malformedPreferencesCannotDisableAnExistingCaptureMarker() {
        var choices = UiAppearance.Choices.from(Map.of(UiAppearance.THEME, 3,
                UiAppearance.DYNAMIC, "true", UiAppearance.CONTRAST, "false",
                UiAppearance.PROTECT, "false"));
        assertEquals(UiAppearance.Theme.SYSTEM, choices.theme());
        assertEquals(UiAppearance.Theme.SYSTEM, UiAppearance.Theme.from("Dark"));
        assertFalse(choices.dynamic());
        assertFalse(choices.contrast());
        assertTrue(choices.protect());
        assertFalse(UiAppearance.Choices.from(Map.of(UiAppearance.PROTECT, false)).protect());
    }

    @Test
    public void highContrastTemporarilyOverridesDynamicColors() {
        var dynamic = UiAppearance.Choices.from(
                Map.of(UiAppearance.THEME, "light", UiAppearance.DYNAMIC, true));
        assertEquals(UiAppearance.Theme.LIGHT, dynamic.theme());
        assertFalse(dynamic.useDynamic(false));
        assertTrue(dynamic.useDynamic(true));
        var contrast = UiAppearance.Choices.from(Map.of(UiAppearance.THEME, "dark",
                UiAppearance.CONTRAST, true, UiAppearance.DYNAMIC, true, UiAppearance.PROTECT, true));
        assertEquals(UiAppearance.Theme.DARK, contrast.theme());
        assertTrue(contrast.dynamic());
        assertFalse(contrast.useDynamic(true));
        assertFalse(contrast.useDynamic(false));
        assertTrue(contrast.protect());
    }
}
