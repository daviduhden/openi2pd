/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: shared Material Views styles, focus and font scaling.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Color;
import android.util.TypedValue;
import android.view.ContextThemeWrapper;
import android.view.View;

import androidx.core.graphics.ColorUtils;
import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.color.MaterialColors;

import java.util.Locale;

import org.junit.Test;
import org.junit.runner.RunWith;

/** Inflate local styles without starting an activity or the router. */
@RunWith(AndroidJUnit4.class)
public final class UiStyleTest {
    private static Context themed(String language, boolean dark) {
        Context base = ApplicationProvider.getApplicationContext();
        var config = new Configuration(base.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        config.fontScale = 2.0f;
        int night = dark ? Configuration.UI_MODE_NIGHT_YES : Configuration.UI_MODE_NIGHT_NO;
        config.uiMode = (config.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | night;
        return new ContextThemeWrapper(base.createConfigurationContext(config), R.style.Theme_OpenI2Pd);
    }

    @Test
    @UiThreadTest
    public void longButtonTextWrapsAndKeyboardFocusIsVisibleInEveryLocale() {
        for (String locale : new String[] {"en", "es", "ru", "zh-CN"}) {
            for (boolean night : new boolean[] {false, true}) {
                Context context = themed(locale, night);
                var heading = UiFactory.heading(context, context.getString(R.string.pref_theme));
                assertTrue(heading.isAccessibilityHeading());
                var body = UiFactory.body(context, context.getString(R.string.pref_reduce_motion_summary));
                assertFalse(body.isAccessibilityHeading());
                var card = UiFactory.card(context);
                card.addView(body);
                assertEquals(MaterialColors.getColor(card,
                                     com.google.android.material.R.attr.colorSurfaceContainerLow),
                        card.getCardBackgroundColor().getDefaultColor());
                for (MaterialButton button : new MaterialButton[] {UiFactory.primaryButton(context),
                             UiFactory.button(context), UiFactory.outlinedButton(context),
                             UiFactory.textButton(context)}) {
                    button.setText(body.getText());
                    assertButton(context, button);
                }
            }
        }
    }

    private static void assertButton(Context context, MaterialButton button) {
        int target = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
        assertTrue(button.getMinWidth() >= target);
        assertTrue(button.getMinHeight() >= target);
        assertTrue(button.isFocusable());
        assertNull(button.getEllipsize());
        int width = Math.round(272 * context.getResources().getDisplayMetrics().density);
        button.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        button.layout(0, 0, width, button.getMeasuredHeight());
        assertTrue(button.getLineCount() > 1);
        assertEquals(button.getText().length(),
                button.getLayout().getLineEnd(button.getLineCount() - 1));
        var stroke = button.getStrokeColor();
        assertNotNull(stroke);
        int normal = stroke.getColorForState(new int[] {android.R.attr.state_enabled}, 0);
        int focused = stroke.getColorForState(
                new int[] {android.R.attr.state_enabled, android.R.attr.state_focused}, 0);
        assertTrue(focused != normal);
        assertEquals(255, Color.alpha(focused));
    }

    @Test
    @UiThreadTest
    public void contrastAndMotionOverlaysKeepReadableSurfacesAndStaticShapes() {
        for (boolean night : new boolean[] {false, true}) {
            Context context = themed("en", night);
            var theme = context.getTheme();
            var shape = new TypedValue();
            assertTrue(theme.resolveAttribute(R.attr.openi2pdActionShape, shape, true));
            assertEquals(R.xml.action_shape, shape.resourceId);
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_HighContrast, true);
            if (night)
                theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_Oled, true);
            theme.applyStyle(R.style.ThemeOverlay_OpenI2Pd_ReducedMotion, true);
            assertTrue(theme.resolveAttribute(R.attr.openi2pdActionShape, shape, true));
            assertEquals(com.google.android.material.R.style.ShapeAppearance_Material3_Corner_Full,
                    shape.resourceId);
            var duration = new TypedValue();
            assertTrue(theme.resolveAttribute(
                    com.google.android.material.R.attr.motionDurationMedium4, duration, true));
            assertEquals(0, duration.data);
            var button = UiFactory.primaryButton(context);
            int background = button.getBackgroundTintList().getDefaultColor();
            assertTrue(ColorUtils.calculateContrast(button.getCurrentTextColor(), background) >= 7);
            var body = UiFactory.body(context, context.getString(R.string.pref_theme));
            int surface = MaterialColors.getColor(body, com.google.android.material.R.attr.colorSurface);
            assertTrue(ColorUtils.calculateContrast(body.getCurrentTextColor(), surface) >= 7);
            if (night)
                assertEquals(Color.BLACK, surface);
        }
    }
}
