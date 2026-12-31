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

import androidx.core.content.ContextCompat;
import androidx.core.graphics.ColorUtils;
import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.loadingindicator.LoadingIndicator;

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
                             UiFactory.textButton(context), UiFactory.dangerButton(context),
                             UiFactory.dangerTonalButton(context),
                             UiFactory.dangerOutlinedButton(context)}) {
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
    public void factoryComponentsExposeSemanticsErrorsAndDangerRoles() {
        for (boolean night : new boolean[] {false, true}) {
            Context context = themed("en", night);
            var status = UiFactory.statusText(context, context.getString(R.string.torrent_loading));
            assertEquals(View.ACCESSIBILITY_LIVE_REGION_POLITE, status.getAccessibilityLiveRegion());
            var supporting = UiFactory.supportingText(
                    context, context.getString(R.string.pref_reduce_motion_summary));
            assertFalse(supporting.isAccessibilityHeading());
            var empty = UiFactory.emptyState(
                    context, context.getString(R.string.address_book_empty));
            assertTrue(empty.isScreenReaderFocusable());
            assertEquals(android.view.Gravity.CENTER, empty.getGravity());
            var emptyWithIcon = UiFactory.emptyState(
                    context, context.getString(R.string.address_book_empty), R.drawable.ic_info);
            assertTrue(emptyWithIcon.isScreenReaderFocusable());
            assertNotNull(emptyWithIcon.getCompoundDrawablesRelative()[1]);

            var loading = UiFactory.loadingRow(context, context.getString(R.string.torrent_loading));
            boolean progressFound = false;
            for (int i = 0; i < loading.getChildCount(); ++i) {
                var child = loading.getChildAt(i);
                if (child instanceof LoadingIndicator progress) {
                    progressFound = true;
                    assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_NO,
                            progress.getImportantForAccessibility());
                    int expected = context.getResources().getDimensionPixelSize(
                            R.dimen.progress_indicator_size);
                    assertEquals(expected, progress.getIndicatorSize());
                    assertEquals(expected, progress.getContainerWidth());
                    assertEquals(expected, progress.getContainerHeight());
                }
            }
            assertTrue(progressFound);

            var field = UiFactory.field(
                    context, R.string.address_book_name, RuntimeAdminPolicy.MAX_ADDRESS_NAME,
                    false);
            assertTrue(field.layout().getHint().length() > 0);
            UiFactory.setFieldError(field, context.getString(R.string.address_book_invalid));
            assertEquals(context.getString(R.string.address_book_invalid),
                    String.valueOf(field.layout().getError()));
            UiFactory.clearFieldError(field);
            assertNull(field.layout().getError());

            var choices = UiFactory.choiceGroup(context,
                    new CharSequence[] {context.getString(R.string.hosts_scope_all),
                            context.getString(R.string.hosts_scope_feeds)},
                    0, null);
            // MaterialButtonGroup always owns a trailing GONE overflow
            // button, even with overflow disabled; only the labels are
            // selectable choices and new buttons insert before it.
            assertEquals(3, choices.group().getChildCount());
            assertEquals(choices.buttons()[0], choices.group().getChildAt(0));
            assertEquals(choices.buttons()[1], choices.group().getChildAt(1));
            assertEquals(View.GONE, choices.group().getChildAt(2).getVisibility());
            choices.buttons()[1].performClick();
            assertFalse(choices.buttons()[0].isChecked());
            assertTrue(choices.buttons()[1].isChecked());
            assertNull(choices.buttons()[0].getIcon());
            assertNotNull(choices.buttons()[1].getIcon());

            MaterialButton danger = UiFactory.dangerButton(context);
            assertEquals(MaterialColors.getColor(
                                 danger, androidx.appcompat.R.attr.colorError),
                    danger.getBackgroundTintList().getDefaultColor());
            assertEquals(MaterialColors.getColor(
                                 danger, com.google.android.material.R.attr.colorOnError),
                    danger.getCurrentTextColor());
            MaterialButton tonal = UiFactory.dangerTonalButton(context);
            assertEquals(MaterialColors.getColor(tonal,
                                 com.google.android.material.R.attr.colorErrorContainer),
                    tonal.getBackgroundTintList().getDefaultColor());
            assertEquals(MaterialColors.getColor(tonal,
                                 com.google.android.material.R.attr.colorOnErrorContainer),
                    tonal.getCurrentTextColor());
            MaterialButton outlined = UiFactory.dangerOutlinedButton(context);
            assertEquals(MaterialColors.getColor(
                                 outlined, androidx.appcompat.R.attr.colorError),
                    outlined.getCurrentTextColor());
        }
    }

    @Test
    @UiThreadTest
    public void focusAndDisabledRolesUseCanonicalBrandTokens() {
        for (boolean night : new boolean[] {false, true}) {
            Context context = themed("en", night);
            int focus = context.getColor(R.color.brand_focus);
            int disabled = context.getColor(R.color.brand_disabled);
            var outlined = ContextCompat.getColorStateList(context, R.color.outlined_button_stroke);
            assertNotNull(outlined);
            assertEquals(focus, outlined.getColorForState(
                    new int[] {android.R.attr.state_enabled, android.R.attr.state_focused}, 0));
            assertEquals(disabled, outlined.getColorForState(
                    new int[] {-android.R.attr.state_enabled}, 0));
            assertEquals(context.getColor(R.color.brand_primary), outlined.getColorForState(
                    new int[] {android.R.attr.state_enabled, android.R.attr.state_checked}, 0));
            var secondary =
                    ContextCompat.getColorStateList(context, R.color.secondary_button_stroke);
            assertNotNull(secondary);
            assertEquals(focus, secondary.getColorForState(
                    new int[] {android.R.attr.state_enabled, android.R.attr.state_focused}, 0));
            var danger =
                    ContextCompat.getColorStateList(context, R.color.danger_outlined_button_text);
            assertNotNull(danger);
            assertEquals(disabled, danger.getColorForState(
                    new int[] {-android.R.attr.state_enabled}, 0));
            var dangerStroke =
                    ContextCompat.getColorStateList(context, R.color.danger_outlined_button_stroke);
            assertNotNull(dangerStroke);
            assertEquals(focus, dangerStroke.getColorForState(
                    new int[] {android.R.attr.state_enabled, android.R.attr.state_focused}, 0));
            assertEquals(disabled, dangerStroke.getColorForState(
                    new int[] {-android.R.attr.state_enabled}, 0));
            int dim = MaterialColors.getColor(
                    context, com.google.android.material.R.attr.colorSurfaceDim, 0);
            int bright = MaterialColors.getColor(
                    context, com.google.android.material.R.attr.colorSurfaceBright, 0);
            assertEquals(context.getColor(R.color.brand_surface_dim), dim);
            assertEquals(context.getColor(R.color.brand_surface_bright), bright);
            assertEquals(context.getColor(R.color.brand_fixed_primary),
                    MaterialColors.getColor(
                            context, com.google.android.material.R.attr.colorPrimaryFixed, 0));
            assertEquals(context.getColor(R.color.brand_fixed_secondary),
                    MaterialColors.getColor(
                            context, com.google.android.material.R.attr.colorSecondaryFixed, 0));
            assertEquals(context.getColor(R.color.brand_fixed_tertiary),
                    MaterialColors.getColor(
                            context, com.google.android.material.R.attr.colorTertiaryFixed, 0));
        }
        Context day = themed("en", false);
        Context night = themed("en", true);
        assertTrue(day.getColor(R.color.brand_focus) != night.getColor(R.color.brand_focus));
        assertTrue(day.getColor(R.color.brand_disabled) != night.getColor(R.color.brand_disabled));
        assertEquals(day.getColor(R.color.brand_fixed_primary),
                night.getColor(R.color.brand_fixed_primary));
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
            for (int attr : new int[] {
                         com.google.android.material.R.attr.motionDurationShort1,
                         com.google.android.material.R.attr.motionDurationShort2,
                         com.google.android.material.R.attr.motionDurationMedium1,
                         com.google.android.material.R.attr.motionDurationMedium4,
                         com.google.android.material.R.attr.motionDurationLong1,
                         com.google.android.material.R.attr.motionDurationExtraLong4}) {
                var duration = new TypedValue();
                assertTrue(theme.resolveAttribute(attr, duration, true));
                assertEquals(0, duration.data);
            }
            var spring = new TypedValue();
            assertTrue(theme.resolveAttribute(
                    com.google.android.material.R.attr.motionSpringFastSpatial, spring, true));
            assertEquals(R.style.Motion_OpenI2Pd_ReducedMotion_Spring, spring.resourceId);
            var button = UiFactory.primaryButton(context);
            int background = button.getBackgroundTintList().getDefaultColor();
            assertTrue(ColorUtils.calculateContrast(button.getCurrentTextColor(), background) >= 7);
            var body = UiFactory.body(context, context.getString(R.string.pref_theme));
            int surface = MaterialColors.getColor(body, com.google.android.material.R.attr.colorSurface);
            int dim = MaterialColors.getColor(body,
                    com.google.android.material.R.attr.colorSurfaceDim);
            int bright = MaterialColors.getColor(body,
                    com.google.android.material.R.attr.colorSurfaceBright);
            assertTrue(ColorUtils.calculateContrast(body.getCurrentTextColor(), surface) >= 7);
            assertTrue(ColorUtils.calculateContrast(body.getCurrentTextColor(), dim) >= 7);
            assertTrue(ColorUtils.calculateContrast(body.getCurrentTextColor(), bright) >= 7);
            if (night) {
                assertEquals(Color.BLACK, surface);
                assertEquals(Color.BLACK, dim);
                assertEquals(Color.BLACK, bright);
            }
        }
    }
}
