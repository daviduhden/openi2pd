/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: UiContractTest.
 *
 * Read-only layout/accessibility contracts for the native Material
 * screens. Prepared for the manual device lane; no daemon or service is
 * started.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.TypedArray;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.view.ViewCompat;
import androidx.test.annotation.UiThreadTest;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.navigation.NavigationBarView;
import com.google.android.material.textfield.TextInputLayout;

import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Read-only contract checks for the native Material 3 screens.
 *
 * <p>Asserts one-screen-reader-stop rows, visible touch targets, the
 * `w600dp` navigation rail, the semantic brand color roles in both
 * light and dark themes, metric label/value association and the log
 * filter/summary wiring. The daemon and the service are never
 * started, so this says nothing about live router behaviour; device
 * and TalkBack evidence remains the manual UI lane.</p>
 */
@RunWith(AndroidJUnit4.class)
public final class UiContractTest {
    private Context themed() {
        return new android.view.ContextThemeWrapper(
                ApplicationProvider.getApplicationContext(), R.style.Theme_OpenI2Pd);
    }

    private View inflate(int layout) {
        return LayoutInflater.from(themed()).inflate(layout, null, false);
    }

    @Test
    @UiThreadTest
    public void dashboardExposesStatusDetailAndReseed() {
        View view = inflate(R.layout.fragment_dashboard);
        assertNotNull(view.findViewById(R.id.status_detail));
        assertNotNull(view.findViewById(R.id.button_dashboard_reseed));
        assertNotNull(view.findViewById(R.id.dashboard_customize));
        android.view.ViewGroup cards = view.findViewById(R.id.dashboard_metrics);
        assertNull(cards.findViewById(R.id.warning_card));
        assertNull(cards.findViewById(R.id.status_detail));
        assertNull(cards.findViewById(R.id.button_dashboard_reseed));
        int[] metrics = {R.id.metric_uptime, R.id.metric_peers, R.id.metric_routers,
                R.id.metric_tunnels, R.id.metric_download, R.id.metric_upload, R.id.metric_reseed};
        assertEquals(DashboardLayout.DEFAULT.length(), cards.getChildCount());
        for (int i = 0; i < metrics.length; ++i)
            assertNotNull(cards.getChildAt(i).findViewById(metrics[i]));
    }

    @Test
    @UiThreadTest
    public void aboutExposesTheReadOnlySecurityStatusCard() {
        View view = inflate(R.layout.fragment_about);
        TextView security = view.findViewById(R.id.text_security_status);
        assertNotNull(security);
        assertNotNull(view.findViewById(R.id.text_trust));
        assertNotNull(view.findViewById(R.id.text_data_directory));
        View logo = view.findViewById(R.id.about_logo);
        assertNotNull(logo);
        assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_NO,
                logo.getImportantForAccessibility());
        assertNull(logo.getContentDescription());
        assertNotNull(logo.getBackground());
    }

    @Test
    @UiThreadTest
    public void statisticsExposesNowAndPeakLabels() {
        View view = inflate(R.layout.fragment_statistics);
        assertNotNull(view.findViewById(R.id.stat_download_now));
        assertNotNull(view.findViewById(R.id.stat_upload_now));
        assertNotNull(view.findViewById(R.id.stat_chart_peak));
        assertNotNull(view.findViewById(R.id.chart_legend));
        TextView interval = view.findViewById(R.id.rate_period);
        assertEquals(view.getContext().getString(R.string.statistics_change_period),
                interval.getText().toString());
        MaterialButton refresh = view.findViewById(R.id.netdb_refresh);
        assertEquals(
                view.getContext().getString(R.string.netdb_refresh), refresh.getText().toString());
        TextView counts = view.findViewById(R.id.netdb_counts);
        assertEquals(View.ACCESSIBILITY_LIVE_REGION_POLITE, counts.getAccessibilityLiveRegion());
        assertTrue(!counts.isSaveEnabled());
    }

    @Test
    @UiThreadTest
    public void missingSamplesDoNotBecomeMeasuredZeros() {
        var chart = new TrafficChartView(themed());
        chart.showPage(new long[] {-1, -1}, new long[] {-1, -1});
        assertEquals(2, chart.getSampleCount());
        assertEquals(-1L, chart.getPeakBytesPerSecond());
        chart.showPage(new long[] {-1, 0}, new long[] {-1, -1});
        assertEquals(0L, chart.getPeakBytesPerSecond());
        chart.showPage(new long[] {1, -1, 2}, new long[] {0, 3, 0});
        assertEquals(3L, chart.getPeakBytesPerSecond());
        chart.clear();
        assertEquals(0, chart.getSampleCount());
        assertEquals(-1L, chart.getPeakBytesPerSecond());
    }

    @Test
    @UiThreadTest
    public void logsFiltersWrapAndSummaryIsAnnounced() {
        View view = inflate(R.layout.fragment_logs);
        View filters = view.findViewById(R.id.logs_filter_group);
        assertNotNull(filters);
        assertTrue(!(filters.getParent() instanceof android.widget.HorizontalScrollView));
        TextView summary = view.findViewById(R.id.logs_summary);
        assertEquals(View.ACCESSIBILITY_LIVE_REGION_POLITE, summary.getAccessibilityLiveRegion());
    }

    @Test
    @UiThreadTest
    public void logRowIsOneScreenReaderStop() {
        View row = inflate(R.layout.item_log);
        assertTrue(row.isScreenReaderFocusable());
        for (int id : new int[] {R.id.log_time, R.id.log_level, R.id.log_message}) {
            assertEquals("log child must stay out of the accessibility tree",
                    View.IMPORTANT_FOR_ACCESSIBILITY_NO,
                    row.findViewById(id).getImportantForAccessibility());
        }
    }

    @Test
    public void themeExposesBrandRolesInBothModes() {
        Context day = resolution(Configuration.UI_MODE_NIGHT_NO);
        int daySurface =
                MaterialColors.getColor(day, com.google.android.material.R.attr.colorSurface, 0);
        assertEquals(day.getColor(R.color.brand_surface), daySurface);

        Context night = resolution(Configuration.UI_MODE_NIGHT_YES);
        int nightSurface =
                MaterialColors.getColor(night, com.google.android.material.R.attr.colorSurface, 0);
        assertEquals(night.getColor(R.color.brand_surface), nightSurface);
        assertTrue(
                "the night surface must differ from the day surface", daySurface != nightSurface);
    }

    @Test
    @UiThreadTest
    public void aboutPlateAndMonochromeMarksStayAvailableInBothModes() {
        for (int mode : new int[] {Configuration.UI_MODE_NIGHT_NO,
                     Configuration.UI_MODE_NIGHT_YES}) {
            Context context = resolution(mode);
            assertEquals(Color.WHITE, context.getColor(R.color.ic_launcher_background));
            assertNotNull(AppCompatResources.getDrawable(context, R.drawable.ic_logo));
            assertNotNull(AppCompatResources.getDrawable(context, R.drawable.ic_logo_monochrome));
            assertNotNull(AppCompatResources.getDrawable(context, R.drawable.ic_launcher_foreground));
            assertNotNull(
                    AppCompatResources.getDrawable(context, R.drawable.ic_launcher_monochrome));
            assertNotNull(AppCompatResources.getDrawable(context, R.drawable.bg_logo_plate));
        }
    }

    @Test
    @UiThreadTest
    public void settingsEmptyStateKeepsTextAndDecorativeIcon() {
        View view = inflate(R.layout.settings_content);
        TextView empty = view.findViewById(R.id.settings_empty);
        assertNotNull(empty);
        assertEquals(View.ACCESSIBILITY_LIVE_REGION_POLITE, empty.getAccessibilityLiveRegion());
        assertNotNull(empty.getCompoundDrawablesRelative()[1]);
        assertTrue(empty.getText().length() > 0);
    }

    @Test
    @UiThreadTest
    public void wideLayoutUsesNavigationRail() {
        for (View wide : new View[] {inflateSized(R.layout.activity_main, 800, 1000),
                     inflateSized(R.layout.activity_main, 540, 300)}) {
            assertNavigation(wide, R.id.nav_rail);
            assertNull(wide.findViewById(R.id.nav_bottom));
        }
        View compact = inflateSized(R.layout.activity_main, 360, 800);
        assertNavigation(compact, R.id.nav_bottom);
        assertNull(compact.findViewById(R.id.nav_rail));
    }

    private static void assertNavigation(View root, int barId) {
        NavigationBarView bar = root.findViewById(barId);
        assertNotNull(bar);
        int[] primary = {R.id.nav_home, R.id.nav_network, R.id.nav_tunnels, R.id.nav_torrents,
                R.id.nav_more};
        assertEquals(primary.length, bar.getMenu().size());
        for (int i = 0; i < primary.length; ++i) {
            var item = bar.getMenu().getItem(i);
            assertEquals(primary[i], item.getItemId());
            assertTrue(item.getTitle().length() > 0);
            assertNotNull(item.getIcon());
        }
        View list = root.findViewById(R.id.more_list);
        for (int id : new int[] {R.id.nav_stats, R.id.nav_logs, R.id.nav_address_book, R.id.nav_mail,
                     R.id.nav_settings, R.id.nav_admin, R.id.nav_about}) {
            MaterialButton tool = list.findViewById(id);
            assertNotNull(tool);
            assertTrue(tool.getText().length() > 0);
            assertTrue(tool.isFocusable());
        }
    }

    @Test
    @UiThreadTest
    public void largeTextKeepsDashboardActionsReachable() {
        Context base = ApplicationProvider.getApplicationContext();
        Configuration configuration = new Configuration(base.getResources().getConfiguration());
        configuration.fontScale = 2.0f;
        configuration.screenWidthDp = 360;
        configuration.smallestScreenWidthDp = 360;
        Context context = new android.view.ContextThemeWrapper(
                base.createConfigurationContext(configuration), R.style.Theme_OpenI2Pd);
        View dashboard =
                LayoutInflater.from(context).inflate(R.layout.fragment_dashboard, null, false);
        int target = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
        int width = Math.round(360 * context.getResources().getDisplayMetrics().density);
        dashboard.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        dashboard.layout(0, 0, width, dashboard.getMeasuredHeight());
        AdaptiveGrid cards = dashboard.findViewById(R.id.dashboard_metrics);
        assertTrue(cards.getChildAt(1).getTop() >= cards.getChildAt(0).getBottom());

        for (int id : new int[] {R.id.button_start, R.id.button_dashboard_logs,
                     R.id.button_dashboard_settings, R.id.button_dashboard_torrents,
                     R.id.button_dashboard_statistics, R.id.button_dashboard_network,
                     R.id.button_dashboard_reseed}) {
            View action = dashboard.findViewById(id);
            assertNotNull(action);
            assertEquals(View.VISIBLE, action.getVisibility());
            assertTrue(action.isFocusable());
            assertTrue(action.getMeasuredHeight() >= target);
            assertTrue(action.getMeasuredWidth() >= target);
            assertTrue(action.getMeasuredWidth() <= width);
        }
    }

    @Test
    @UiThreadTest
    public void adaptiveCardsWrapHiddenItemsAndKeepLogicalOrder() {
        Context context = themed();
        var grid = new AdaptiveGrid(context, null);
        for (int i = 0; i < 4; ++i)
            grid.addView(UiFactory.button(context));
        int width = Math.round(1200 * context.getResources().getDisplayMetrics().density);
        for (int direction : new int[] {View.LAYOUT_DIRECTION_LTR, View.LAYOUT_DIRECTION_RTL}) {
            grid.setLayoutDirection(direction);
            grid.getChildAt(1).setVisibility(View.VISIBLE);
            layoutGrid(grid, width);
            assertEquals(grid.getChildAt(0).getTop(), grid.getChildAt(2).getTop());
            assertTrue(grid.getChildAt(3).getTop() > grid.getChildAt(2).getBottom());
            assertEquals(width, grid.getChildAt(3).getWidth());
            grid.getChildAt(1).setVisibility(View.GONE);
            layoutGrid(grid, width);
            assertEquals(grid.getChildAt(0).getTop(), grid.getChildAt(3).getTop());
            assertTrue(direction == View.LAYOUT_DIRECTION_RTL
                            ? grid.getChildAt(0).getLeft() > grid.getChildAt(3).getLeft()
                            : grid.getChildAt(0).getLeft() < grid.getChildAt(3).getLeft());
        }
    }

    private static void layoutGrid(AdaptiveGrid grid, int width) {
        grid.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        grid.layout(0, 0, width, grid.getMeasuredHeight());
    }

    @Test
    @UiThreadTest
    public void wideNavigationRailFollowsLayoutDirection() {
        for (int direction : new int[] {View.LAYOUT_DIRECTION_LTR, View.LAYOUT_DIRECTION_RTL}) {
            View root = inflateSized(R.layout.activity_main, 800, 600);
            root.setLayoutDirection(direction);
            float density = root.getResources().getDisplayMetrics().density;
            int width = Math.round(800 * density);
            int height = Math.round(600 * density);
            root.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
            root.layout(0, 0, width, height);

            View rail = root.findViewById(R.id.nav_rail);
            View content = root.findViewById(R.id.navigation_content);
            assertNotNull(rail);
            assertNotNull(content);
            assertTrue(rail.getWidth() > 0);
            assertTrue(content.getWidth() > 0);
            assertTrue(direction == View.LAYOUT_DIRECTION_RTL
                            ? content.getRight() <= rail.getLeft()
                            : rail.getRight() <= content.getLeft());
        }
    }

    @Test
    @UiThreadTest
    public void windowOwnsSurfaceWithoutDuplicateRootBackgrounds() {
        for (int mode :
                new int[] {Configuration.UI_MODE_NIGHT_NO, Configuration.UI_MODE_NIGHT_YES}) {
            Context context = resolution(mode);
            TypedArray attributes =
                    context.obtainStyledAttributes(new int[] {android.R.attr.windowBackground});
            try {
                Drawable background = attributes.getDrawable(0);
                assertTrue(background instanceof ColorDrawable);
                assertEquals(MaterialColors.getColor(
                                     context, com.google.android.material.R.attr.colorSurface, 0),
                        ((ColorDrawable) background).getColor());
            } finally {
                attributes.recycle();
            }

            // Resolve both layout variants independently of the device.
            for (int width : new int[] {400, 800}) {
                Configuration configuration =
                        new Configuration(context.getResources().getConfiguration());
                configuration.screenWidthDp = width;
                configuration.smallestScreenWidthDp = width;
                configuration.orientation = Configuration.ORIENTATION_PORTRAIT;
                Context sized = new android.view.ContextThemeWrapper(
                        context.createConfigurationContext(configuration), R.style.Theme_OpenI2Pd);
                View root = LayoutInflater.from(sized).inflate(R.layout.activity_main, null, false);
                assertNull(root.getBackground());
            }
        }
    }

    @Test
    @UiThreadTest
    public void administrativeFieldsRejectOverlongAndMixedPastesWithoutSavingThem() {
        var box = new TextInputLayout(themed());
        var field = UiFactory.technicalField(box, 3, true);
        box.addView(field);
        assertFalse(field.isSaveEnabled());
        assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                box.getImportantForAutofill());
        assertEquals(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                field.getImportantForAutofill());
        for (String paste : new String[] {"1000", "1a0", "100  x", "100\uD83D\uDD12"}) {
            field.setText(paste);
            String text = UiFactory.trimmed(String.valueOf(field.getText()), 3);
            assertEquals(-1, RuntimeAdminPolicy.parseShareRatio(text));
        }
        field.setText("100");
        assertEquals(100, RuntimeAdminPolicy.parseShareRatio(String.valueOf(field.getText())));
        assertEquals("a", UiFactory.trimmed(" a ", 3));
    }

    @Test
    @UiThreadTest
    public void programmaticRowMeetsTouchTargetAndSpeaksOnce() {
        Context context = themed();
        MaterialButton button = UiFactory.button(context);
        int target = context.getResources().getDimensionPixelSize(R.dimen.touch_target);
        assertTrue(button.getMinHeight() >= target);
        assertTrue(button.getMinWidth() >= target);

        UiFactory.applyRowSemantics(button, "example, Seeding, 100%");
        assertEquals("example, Seeding, 100%", button.getContentDescription());
        assertTrue(button.isScreenReaderFocusable());
        assertNull(ViewCompat.getStateDescription(button));
    }

    @Test
    @UiThreadTest
    public void metricLabelsAreAssociatedWithValueViews() {
        assertLabelFor(inflate(R.layout.fragment_dashboard), R.id.metric_uptime, R.id.metric_peers,
                R.id.metric_routers, R.id.metric_tunnels, R.id.metric_download, R.id.metric_upload,
                R.id.metric_reseed);
        assertLabelFor(inflate(R.layout.fragment_statistics), R.id.stat_download_rate,
                R.id.stat_upload_rate, R.id.stat_total_received, R.id.stat_total_sent,
                R.id.stat_total_transit, R.id.stat_tunnels, R.id.stat_uptime, R.id.stat_peers,
                R.id.stat_routers);
        assertLabelFor(inflate(R.layout.fragment_tunnels), R.id.text_tunnels_in,
                R.id.text_tunnels_out, R.id.text_tunnels_transit, R.id.text_tunnels_total);
        assertLabelFor(inflate(R.layout.fragment_network), R.id.text_ipv4, R.id.text_ipv6);
    }

    /*
     * Each label points to its value through labelFor, rather than the
     * reverse. Labels need no ID, so inspect the complete hierarchy and
     * require exactly one nonempty TextView label for each value.
     */
    private static void assertLabelFor(View root, int... valueIds) {
        for (int id : valueIds) {
            View value = root.findViewById(id);
            assertNotNull("missing metric value view " + id, value);
            int labels = 0;
            var pending = new java.util.ArrayDeque<View>();
            pending.add(root);
            while (!pending.isEmpty()) {
                View candidate = pending.remove();
                if (candidate.getLabelFor() == id) {
                    assertTrue("a metric must not label itself", candidate != value);
                    assertTrue("metric label must be a TextView", candidate instanceof TextView);
                    assertTrue("label text must not be empty",
                            ((TextView) candidate).getText().toString().trim().length() > 0);
                    ++labels;
                }
                if (candidate instanceof android.view.ViewGroup group)
                    for (int child = 0; child < group.getChildCount(); ++child)
                        pending.add(group.getChildAt(child));
            }
            assertEquals("expected exactly one android:labelFor for @id/" + id, 1, labels);
        }
    }

    private static Context resolution(int nightMode) {
        Configuration configuration = new Configuration(
                ApplicationProvider.getApplicationContext().getResources().getConfiguration());
        configuration.uiMode =
                (configuration.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | nightMode;
        return new android.view.ContextThemeWrapper(
                ApplicationProvider.getApplicationContext().createConfigurationContext(
                        configuration),
                R.style.Theme_OpenI2Pd);
    }

    private static View inflateSized(int layout, int widthDp, int heightDp) {
        Configuration configuration = new Configuration(
                ApplicationProvider.getApplicationContext().getResources().getConfiguration());
        configuration.screenWidthDp = widthDp;
        configuration.screenHeightDp = heightDp;
        configuration.smallestScreenWidthDp = Math.min(widthDp, heightDp);
        configuration.orientation = widthDp > heightDp ? Configuration.ORIENTATION_LANDSCAPE
                                                     : Configuration.ORIENTATION_PORTRAIT;
        Context wide = ApplicationProvider.getApplicationContext().createConfigurationContext(
                configuration);
        return LayoutInflater
                .from(new android.view.ContextThemeWrapper(wide, R.style.Theme_OpenI2Pd))
                .inflate(layout, null, false);
    }
}
