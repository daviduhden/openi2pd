/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: transfer dialog and picker ownership on a stopped router.
 */
package dev.uhden.i2pd.router;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.scrollTo;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withText;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.os.Build;
import android.os.SystemClock;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.ViewModelProvider;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

@RunWith(AndroidJUnit4.class)
public final class TorrentDialogLifecycleTest {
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

    @Test
    public void sameViewCannotReopenAStoppedReview() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(MainActivity::openTransfers);
            openLocalChoice();
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            onView(withText(R.string.torrent_create_private_file)).check(doesNotExist());
            openLocalChoice();
            pressBack();
        }
    }

    private static void openLocalChoice() {
        onView(withText(R.string.torrent_create)).perform(scrollTo(), click());
        onView(withText(R.string.torrent_create_private_file))
                .inRoot(isDialog())
                .check(matches(isDisplayed()));
    }

    @Test
    public void stoppingTheViewCancelsDelayedTorrentCallbacks() {
        var fragment = new AtomicReference<TorrentsFragment>();
        var fired = new AtomicBoolean();
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var torrents = new TorrentsFragment();
                fragment.set(torrents);
                activity.getSupportFragmentManager()
                        .beginTransaction()
                        .replace(R.id.fragment_container, torrents, "delayed-torrents")
                        .commitNow();
                torrents.delayedCallbacks.postDelayed(() -> fired.set(true), 500L);
                assertFalse(torrents.delayedCallbacks.isEmpty());
            });
            scenario.moveToState(Lifecycle.State.CREATED);
            InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
                assertTrue("view stop must clear delayed callbacks",
                        fragment.get().delayedCallbacks.isEmpty());
            });
            InstrumentationRegistry.getInstrumentation().waitForIdleSync();
            SystemClock.sleep(600L);
            assertFalse("canceled callbacks must not update the retired view", fired.get());
        }
    }

    @Test
    public void stoppingForASystemPickerKeepsOnlyTheRetainedSelection() {
        var target = new TorrentControl.PayloadTarget(
                0, "Transfers", "7", "0123456789abcdef0123456789abcdef01234567", 23);
        String selection = "0123456789abcdef0123456789abcdef";
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                model.saveInboxPicker(0, "", selection);
                activity.openTransfers();
                assertTrue(model.beginPayloadPicker(target));
            });
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            scenario.recreate();
            scenario.onActivity(activity -> {
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                assertNotNull(model.inboxPicker());
                assertEquals(selection, model.inboxPicker().id());
                assertSame(target, model.takePayloadPicker());
                assertNull(model.takePayloadPicker());
            });
        }
    }
}
