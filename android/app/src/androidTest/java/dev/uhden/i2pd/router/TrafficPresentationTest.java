/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: presentation of observed aggregate traffic.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Configuration;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import com.google.android.material.chip.Chip;
import com.google.android.material.chip.ChipGroup;
import com.google.android.material.color.MaterialColors;

import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.Locale;

/** Inflate native views with synthetic measurements only. */
@RunWith(AndroidJUnit4.class)
public final class TrafficPresentationTest {
    private static Context themed(String language, int mode) {
        Context base = ApplicationProvider.getApplicationContext();
        var config = new Configuration(base.getResources().getConfiguration());
        config.setLocale(Locale.forLanguageTag(language));
        config.uiMode = (config.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | mode;
        config.fontScale = 2f;
        config.screenWidthDp = 320;
        config.smallestScreenWidthDp = 320;
        return new ContextThemeWrapper(
                base.createConfigurationContext(config), R.style.Theme_OpenI2Pd);
    }

    private static void layout(View root, int widthDp) {
        int width = Math.round(widthDp * root.getResources().getDisplayMetrics().density);
        root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        root.layout(0, 0, width, root.getMeasuredHeight());
    }

    @Test
    @UiThreadTest
    public void shortWindowsKeepFiltersListsAndActionsReachable() {
        for (String language : new String[] {"en", "es", "ru", "zh-CN"}) {
            Context context = themed(language, Configuration.UI_MODE_NIGHT_NO);
            int minimum = context.getResources().getDimensionPixelSize(R.dimen.list_viewport_height);
            float density = context.getResources().getDisplayMetrics().density;
            int width = Math.round(320 * density);
            int height = Math.round(220 * density);
            for (int layout : new int[] {R.layout.fragment_logs, R.layout.fragment_settings}) {
                boolean logs = layout == R.layout.fragment_logs;
                var root = LayoutInflater.from(context).inflate(layout, null, false);
                root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                        View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
                root.layout(0, 0, width, height);
                var list = root.findViewById(logs ? R.id.logs_list : R.id.settings_list);
                var search = root.findViewById(logs ? R.id.logs_search : R.id.settings_search);
                assertTrue(list.getHeight() >= minimum);
                assertTrue(root.canScrollVertically(1));
                assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                        root.getImportantForAutofill());
                assertFalse(search.isSaveEnabled());
                assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO, search.getImportantForAutofill());
            }
            var network = LayoutInflater.from(context).inflate(R.layout.fragment_network, null, false);
            TextView ipv4 = network.findViewById(R.id.chip_ipv4);
            TextView ipv6 = network.findViewById(R.id.chip_ipv6);
            ipv4.setText(R.string.network_ipv4_unavailable);
            ipv6.setText(R.string.network_ipv6_unavailable);
            layout(network, 320);
            assertFalse(ipv4.isClickable());
            assertFalse(ipv6.isClickable());
            assertTrue(ipv6.getTop() >= ipv4.getBottom());
            var tunnels = LayoutInflater.from(context).inflate(R.layout.fragment_tunnels, null, false);
            layout(tunnels, 320);
            var reload = tunnels.findViewById(R.id.button_reload_tunnels);
            var stop = tunnels.findViewById(R.id.button_graceful_stop);
            assertTrue(stop.getTop() >= reload.getBottom());
            assertTrue(reload.getWidth() > 0);
            assertEquals(reload.getWidth(), stop.getWidth());
        }
    }

    @Test
    @UiThreadTest
    public void liveRangesWrapAndRemainSelectableAtLargeText() {
        for (String language : new String[] {"en", "es", "ru", "zh-CN"}) {
            Context context = themed(language, Configuration.UI_MODE_NIGHT_NO);
            int minimum = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
            View root = LayoutInflater.from(context).inflate(R.layout.fragment_statistics, null, false);
            ChipGroup group = root.findViewById(R.id.traffic_ranges);
            assertEquals(6, group.getChildCount());
            assertEquals(R.id.traffic_minute, group.getCheckedChipId());
            assertTrue(group.isSingleSelection());
            assertTrue(group.isSelectionRequired());
            for (int direction : new int[] {View.LAYOUT_DIRECTION_LTR, View.LAYOUT_DIRECTION_RTL}) {
                root.setLayoutDirection(direction);
                for (int i = 0; i < group.getChildCount(); ++i) {
                    Chip chip = (Chip) group.getChildAt(i);
                    chip.performClick();
                    layout(root, 320);
                    assertEquals(chip.getId(), group.getCheckedChipId());
                    assertTrue(chip.isFocusable());
                    assertFalse(chip.isSaveEnabled());
                    assertTrue(chip.getHeight() >= minimum);
                    assertTrue(chip.getWidth() >= minimum);
                    assertTrue(chip.getLeft() >= 0);
                    assertTrue(chip.getRight() <= group.getWidth());
                    assertTrue(chip.getBottom() <= group.getHeight());
                    assertEquals(0, chip.getLayout().getEllipsisCount(0));
                }
                assertTrue(group.getChildAt(5).getTop() > group.getChildAt(0).getTop());
                group.clearCheck();
                assertEquals(View.NO_ID, group.getCheckedChipId());
            }
        }
    }

    @Test
    @UiThreadTest
    public void textAlternativesUseMeasuredCountsAndClearStaleData() {
        for (String language : new String[] {"en", "es", "ru", "zh-CN"}) {
            Context context = themed(language, Configuration.UI_MODE_NIGHT_YES);
            var chart = new TrafficChartView(context);
            assertFalse(chart.isSaveEnabled());
            chart.showPage(new long[] {0, 20, -1}, new long[] {-1, -1, -1});
            String expected = context.getString(R.string.traffic_series_summary,
                    context.getString(R.string.statistics_chart_download),
                    UiFormat.rate(context, 10), UiFormat.rate(context, 20),
                    UiFormat.count(context, 2), UiFormat.count(context, 3));
            assertEquals(expected, chart.summary(true, 3));
            assertTrue(chart.summary(false, 3).contains(context.getString(R.string.value_unknown)));
            chart.setContentDescription(expected);
            chart.clear();
            assertNull(chart.getContentDescription());
            assertEquals(-1L, chart.getPeakBytesPerSecond());
        }
    }

    @Test
    @UiThreadTest
    public void routerStateKeepsItsOwnHeadingAndContainerColors() {
        for (int mode : new int[] {Configuration.UI_MODE_NIGHT_NO, Configuration.UI_MODE_NIGHT_YES}) {
            Context context = themed("en", mode);
            View root = LayoutInflater.from(context).inflate(R.layout.fragment_dashboard, null, false);
            TextView title = root.findViewById(R.id.status_title);
            assertTrue(title.isAccessibilityHeading());
            assertEquals(View.ACCESSIBILITY_LIVE_REGION_POLITE, title.getAccessibilityLiveRegion());
            int color = MaterialColors.getColor(
                    title, com.google.android.material.R.attr.colorOnPrimaryContainer);
            for (int id : new int[] {R.id.status_title, R.id.status_subtitle, R.id.status_detail}) {
                TextView text = root.findViewById(id);
                assertEquals(color, text.getCurrentTextColor());
            }
            View progress = root.findViewById(R.id.status_progress);
            assertEquals(View.GONE, progress.getVisibility());
            assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_NO, progress.getImportantForAccessibility());
            layout(root, 320);
            View card = root.findViewById(R.id.status_card);
            View chart = root.findViewById(R.id.dashboard_traffic_rates);
            assertTrue(card.getWidth() > 0);
            assertTrue(chart.getWidth() > 0);
        }
    }
}
