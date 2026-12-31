/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: MainActivityNavigationTest.
 *
 * Root, detail and saved navigation regressions. The fixture keeps the
 * router stopped and uses harmless callbacks for confirmation checks.
 *
 */

package dev.uhden.i2pd.router;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isAssignableFrom;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.core.view.ViewCompat;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.ViewModelProvider;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.window.layout.FoldingFeature;
import androidx.window.testing.layout.DisplayFeatureTesting;
import androidx.window.testing.layout.WindowLayoutInfoPublisherRule;
import androidx.window.testing.layout.WindowLayoutInfoTesting;

import com.google.android.material.appbar.MaterialToolbar;
import com.google.android.material.navigation.NavigationBarView;

import java.util.Collections;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Instrumentation navigation smoke test. It deliberately persists
 * {@code should_run=false} before launch so opening the activity
 * exercises the service binding and screen transitions without starting
 * the native daemon.
 *
 * <p>This test is prepared for a device/emulator CI job; it is not
 * executed by the static local workflow.</p>
 */
@RunWith(AndroidJUnit4.class)
public final class MainActivityNavigationTest {
    @Rule
    public final WindowLayoutInfoPublisherRule windows = new WindowLayoutInfoPublisherRule();

    @Before
    public void keepRouterStopped() {
        Context context = ApplicationProvider.getApplicationContext();
        assertTrue(context.getSharedPreferences("router_state", Context.MODE_PRIVATE)
                           .edit()
                           .putBoolean("should_run", false)
                           .putString("run_phase", "stopped")
                           .commit());
        assertTrue(context.getSharedPreferences(SetupPolicy.PRESENTATION_PREFERENCES,
                                  Context.MODE_PRIVATE)
                           .edit()
                           .remove("pending_autostart")
                           .putInt(SetupPolicy.PREF_SETUP_VERSION, SetupPolicy.CURRENT_SETUP_VERSION)
                           .commit());
        var automation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        if (Build.VERSION.SDK_INT >= 33)
            automation.grantRuntimePermission(
                    context.getPackageName(), Manifest.permission.POST_NOTIFICATIONS);
        if (Build.VERSION.SDK_INT >= 37)
            automation.grantRuntimePermission(
                    context.getPackageName(), "android.permission.ACCESS_LOCAL_NETWORK");
    }

    private static NavigationBarView bar(MainActivity activity) {
        NavigationBarView bottom = activity.findViewById(R.id.nav_bottom);
        return bottom == null ? activity.findViewById(R.id.nav_rail) : bottom;
    }

    @Test
    public void pendingViewDoesNotReplaceRestoredNavigationOrReplayAfterConsumption() {
        Context context = ApplicationProvider.getApplicationContext();
        String magnet = "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567";
        var launch = new Intent(context, MainActivity.class)
                             .setAction(Intent.ACTION_VIEW)
                             .setData(Uri.parse(magnet))
                             .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        var pending = new AtomicReference<TorrentIntent.Incoming>();
        try (ActivityScenario<MainActivity> scenario = ActivityScenario.launch(launch)) {
            // Wait for the asynchronous setup decision. The stopped router
            // has no active torrent session, so the launch remains queued.
            long deadline = SystemClock.elapsedRealtime() + 10_000L;
            do {
                scenario.onActivity(activity -> {
                    if (bar(activity).getSelectedItemId() == R.id.nav_torrents) {
                        var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                        pending.set(model.peekIncomingTorrent());
                    }
                });
                if (pending.get() != null)
                    break;
                SystemClock.sleep(20L);
            } while (SystemClock.elapsedRealtime() < deadline);
            assertNotNull(pending.get());
            assertEquals(magnet, pending.get().value());
            scenario.onActivity(activity -> bar(activity).setSelectedItemId(R.id.nav_more));
            scenario.recreate();
            scenario.onActivity(activity -> {
                assertEquals(R.id.nav_more, bar(activity).getSelectedItemId());
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                assertSame(pending.get(), model.takeIncomingTorrent());
                var uri = Uri.parse("content://provider/example.torrent");
                var view = new Intent(Intent.ACTION_VIEW)
                                   .setDataAndType(uri, TorrentIntent.MIME_TORRENT);
                activity.onNewIntent(view);
                assertNull(model.peekIncomingTorrent());
                assertEquals(R.id.nav_more, bar(activity).getSelectedItemId());
                activity.onNewIntent(
                        new Intent(view).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
                assertEquals(R.id.nav_torrents, bar(activity).getSelectedItemId());
                var document = model.takeIncomingTorrent();
                assertNotNull(document);
                assertTrue(document.matchesDocument(uri.toString()));
                // Restore the launch intent so ActivityScenario can track
                // the recreated activity after onNewIntent updates it.
                activity.setIntent(launch);
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                assertNull(model.peekIncomingTorrent());
            });
        }
    }

    @Test
    public void dashboardQuickActionOpensLogsAndBackReturnsHome() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                var button = activity.findViewById(R.id.button_dashboard_logs);
                assertTrue(button.performClick());
                assertTrue(button.performClick());
                var manager = activity.getSupportFragmentManager();
                manager.executePendingTransactions();
                assertEquals(1, manager.getBackStackEntryCount());
            });
            onView(withId(R.id.logs_search)).check(matches(isAssignableFrom(TextView.class)));
            // The empty state must be a TextView even when logs arrive.
            onView(withId(R.id.logs_empty_text)).check(matches(isAssignableFrom(TextView.class)));

            pressBack();
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
        }
    }

    @Test
    public void dashboardShortcutKeepsItsOriginAcrossSplitListResizes() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
            var search = new AtomicReference<View>();
            scenario.onActivity(activity -> {
                assertTrue(activity.findViewById(R.id.button_dashboard_logs).performClick());
                activity.getSupportFragmentManager().executePendingTransactions();
                search.set(activity.findViewById(R.id.logs_search));
                assertNotNull(search.get());
            });
            resizeTool(scenario, true);
            resizeTool(scenario, false);
            resizeTool(scenario, true);
            scenario.onActivity(activity -> {
                assertSame(search.get(), activity.findViewById(R.id.logs_search));
                assertTrue(activity.findViewById(R.id.nav_logs).isSelected());
                assertTrue(activity.findViewById(R.id.nav_stats).performClick());
                var manager = activity.getSupportFragmentManager();
                manager.executePendingTransactions();
                assertEquals(1, manager.getBackStackEntryCount());
                assertEquals(R.id.nav_home, bar(activity).getSelectedItemId());
                assertNotNull(activity.findViewById(R.id.traffic_chart));

                View root = activity.findViewById(R.id.main_coordinator);
                var params = root.getLayoutParams();
                params.width = ViewGroup.LayoutParams.MATCH_PARENT;
                root.setLayoutParams(params);
            });
            pressBack();
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
        }
    }

    // Exercise both sides of the actual split threshold, even on a
    // phone. This resizes the content view within one configuration.
    private static void resizeTool(ActivityScenario<MainActivity> scenario, boolean split) {
        var target = new AtomicInteger();
        scenario.onActivity(activity -> {
            var resources = activity.getResources();
            int list = resources.getDimensionPixelSize(R.dimen.navigation_list_width);
            int detail = resources.getDimensionPixelSize(R.dimen.navigation_detail_width);
            int available = list + detail - (split ? 0 : 1);
            View root = activity.findViewById(R.id.main_coordinator);
            View content = activity.findViewById(R.id.navigation_content);
            var params = root.getLayoutParams();
            params.width = root.getWidth() - content.getWidth() + available;
            root.setLayoutParams(params);
            target.set(split ? detail : available);
        });
        awaitPane(scenario, area -> area.width() == target.get());
        scenario.onActivity(activity -> {
            assertEquals(split, activity.findViewById(R.id.more_list).isShown());
            assertEquals(R.id.nav_home, bar(activity).getSelectedItemId());
            assertEquals(1, activity.getSupportFragmentManager().getBackStackEntryCount());
        });
    }

    @Test
    public void detailSurvivesRecreationAndBackReturnsToListThenHome() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                bar(activity).setSelectedItemId(R.id.nav_more);
                assertTrue(activity.findViewById(R.id.more_list).isShown());
                assertTrue(activity.findViewById(R.id.nav_stats).performClick());
                activity.getSupportFragmentManager().executePendingTransactions();
                assertStatistics(activity);
            });
            scenario.recreate();
            scenario.onActivity(MainActivityNavigationTest::assertStatistics);
            pressBack();
            onView(withId(R.id.more_list)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                assertEquals(R.id.nav_more, bar(activity).getSelectedItemId());
                assertEquals(0, activity.getSupportFragmentManager().getBackStackEntryCount());
                assertFalse(activity.findViewById(R.id.fragment_container).isShown());
            });
            pressBack();
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
        }
    }

    @Test
    public void foldingAndUnfoldingMovesThePaneWithoutReplacingItsView() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            onView(withId(R.id.status_title)).check(matches(isDisplayed()));
            var chart = new AtomicReference<View>();
            var fold = new AtomicReference<FoldingFeature>();
            scenario.onActivity(activity -> {
                bar(activity).setSelectedItemId(R.id.nav_more);
                assertTrue(activity.findViewById(R.id.nav_stats).performClick());
                activity.getSupportFragmentManager().executePendingTransactions();
                assertStatistics(activity);
                chart.set(activity.findViewById(R.id.traffic_chart));
            });
            onView(withId(R.id.fragment_container)).check(matches(isDisplayed()));
            var flat = new AtomicReference<android.graphics.Rect>();
            scenario.onActivity(activity -> {
                var area = bounds(activity.findViewById(R.id.fragment_container));
                flat.set(area);
                fold.set(DisplayFeatureTesting.createFoldingFeature(activity,
                        area.centerX(), 0, FoldingFeature.State.HALF_OPENED,
                        FoldingFeature.Orientation.VERTICAL));
            });
            windows.overrideWindowLayoutInfo(WindowLayoutInfoTesting.createWindowLayoutInfo(
                    Collections.singletonList(fold.get())));
            int cut = fold.get().getBounds().left;
            awaitPane(scenario, area -> area.right <= cut || area.left >= cut);
            // The publisher does not replay the last event on restart.
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            awaitPane(scenario, area ->
                    area.left == flat.get().left && area.right == flat.get().right);
            scenario.onActivity(activity -> fold.set(DisplayFeatureTesting.createFoldingFeature(
                    activity, flat.get().centerY(), 12, FoldingFeature.State.FLAT,
                    FoldingFeature.Orientation.HORIZONTAL)));
            windows.overrideWindowLayoutInfo(WindowLayoutInfoTesting.createWindowLayoutInfo(
                    Collections.singletonList(fold.get())));
            var hinge = fold.get().getBounds();
            awaitPane(scenario, area -> area.bottom <= hinge.top || area.top >= hinge.bottom);
            windows.overrideWindowLayoutInfo(WindowLayoutInfoTesting.createWindowLayoutInfo());
            // The service banner may change height independently.
            awaitPane(scenario, area -> area.top < hinge.top && area.bottom > hinge.bottom);
            scenario.onActivity(activity -> {
                assertSame(chart.get(), activity.findViewById(R.id.traffic_chart));
                assertStatistics(activity);
            });
        }
    }

    private static android.graphics.Rect bounds(View view) {
        int[] location = new int[2];
        view.getLocationInWindow(location);
        return new android.graphics.Rect(location[0], location[1],
                location[0] + view.getWidth(), location[1] + view.getHeight());
    }

    private static void awaitPane(ActivityScenario<MainActivity> scenario,
            java.util.function.Predicate<android.graphics.Rect> expected) {
        var matches = new AtomicBoolean();
        long deadline = SystemClock.elapsedRealtime() + 5_000L;
        do {
            scenario.onActivity(activity -> {
                View root = activity.findViewById(R.id.main_coordinator);
                var area = bounds(activity.findViewById(R.id.fragment_container));
                matches.set(!root.isLayoutRequested() && !area.isEmpty() && expected.test(area));
            });
            if (matches.get())
                return;
            SystemClock.sleep(20L);
        } while (SystemClock.elapsedRealtime() < deadline);
        assertTrue("The detail pane did not follow the window change", matches.get());
    }

    private static void assertStatistics(MainActivity activity) {
        assertEquals(R.id.nav_more, bar(activity).getSelectedItemId());
        assertEquals(1, activity.getSupportFragmentManager().getBackStackEntryCount());
        assertTrue(activity.findViewById(R.id.nav_stats).isSelected());
        assertNotNull(activity.findViewById(R.id.traffic_chart));
        MaterialToolbar toolbar = activity.findViewById(R.id.toolbar);
        assertEquals(activity.getString(R.string.nav_stats), toolbar.getTitle());
        assertEquals(toolbar.getTitle(), ViewCompat.getAccessibilityPaneTitle(
                                                activity.findViewById(R.id.fragment_container)));
    }

    @Test
    public void switchingRootsRetiresVisibleConfirmationAndRestoresHomeEditor() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                assertTrue(activity.findViewById(R.id.dashboard_customize).performClick());
                int[] submitted = {0};
                var dialog = activity.confirm(R.string.confirm_stop_title,
                        R.string.confirm_stop_message, R.string.action_stop, () -> ++submitted[0]);
                assertNotNull(dialog);
                var stale = dialog.getButton(DialogInterface.BUTTON_POSITIVE);
                bar(activity).setSelectedItemId(R.id.nav_network);
                assertFalse(dialog.isShowing());
                stale.performClick();
                assertEquals(0, submitted[0]);
                assertEquals(R.id.nav_network, bar(activity).getSelectedItemId());
            });
            pressBack();
            scenario.onActivity(activity -> {
                assertEquals(R.id.nav_home, bar(activity).getSelectedItemId());
                TextView customize = activity.findViewById(R.id.dashboard_customize);
                assertEquals(activity.getString(R.string.dashboard_done), customize.getText());
            });
        }
    }
}
