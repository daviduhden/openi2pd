/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: launcher shortcut intent routing, manual device CI.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.SystemClock;
import android.view.View;

import androidx.fragment.app.Fragment;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import com.google.android.material.appbar.MaterialToolbar;
import com.google.android.material.navigation.NavigationBarView;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Exercises the explicit static launcher shortcut actions against the
 * real MainActivity. The stopped-router fixture never starts the daemon
 * or opens a network connection; setup is entered through the activity's
 * own setup transition so no cross-process fresh-install reply is
 * required.
 */
@RunWith(AndroidJUnit4.class)
public final class ShortcutIntentDeviceTest {
    private static final String ACTION_OPEN_HOME = "org.openi2pd.router.action.OPEN_HOME";
    private static final String ACTION_OPEN_TORRENTS =
            "org.openi2pd.router.action.OPEN_TORRENTS";
    private static final String ACTION_OPEN_MAIL = "org.openi2pd.router.action.OPEN_MAIL";
    private static final String ACTION_OPEN_IRC = "org.openi2pd.router.action.OPEN_IRC";
    private static final String ACTION_OPEN_SETTINGS =
            "org.openi2pd.router.action.OPEN_SETTINGS";

    @Before
    public void keepRouterStopped() {
        Context context = ApplicationProvider.getApplicationContext();
        SharedPreferences routerState =
                context.getSharedPreferences("router_state", Context.MODE_PRIVATE);
        assertTrue(routerState.edit()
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
    public void launcherShortcutActionsRouteToDestinations() {
        Context context = ApplicationProvider.getApplicationContext();
        String[] actions = {ACTION_OPEN_HOME, ACTION_OPEN_TORRENTS, ACTION_OPEN_MAIL,
                ACTION_OPEN_IRC, ACTION_OPEN_SETTINGS};
        for (String action : actions) {
            try (ActivityScenario<MainActivity> scenario =
                            ActivityScenario.launch(MainActivity.class)) {
                awaitSetupSettled(scenario);
                AtomicReference<Intent> originalIntent = new AtomicReference<>();
                scenario.onActivity(activity -> {
                    originalIntent.set(new Intent(activity.getIntent()));
                    activity.onNewIntent(shortcutIntent(context, action));
                });
                if (ACTION_OPEN_HOME.equals(action)) {
                    awaitDestination(scenario,
                            activity -> pendingShortcutAction(activity) == null
                                    && isHome(activity),
                            "OPEN_HOME did not show Home");
                    scenario.onActivity(activity -> {
                        assertNull("the launch action must be consumed",
                                activity.getIntent().getAction());
                        bar(activity).setSelectedItemId(R.id.nav_network);
                        assertTrue(isRoot(activity, R.id.nav_network, "network",
                                R.string.nav_network));
                        activity.onNewIntent(shortcutIntent(context, ACTION_OPEN_HOME));
                        assertNull(activity.getIntent().getAction());
                        assertNull(pendingShortcutAction(activity));
                        assertTrue("OPEN_HOME must return from another root",
                                isHome(activity));
                    });
                } else if (ACTION_OPEN_TORRENTS.equals(action)) {
                    awaitDestination(scenario,
                            activity -> isRoot(activity, R.id.nav_torrents, "torrents",
                                    R.string.torrent_title),
                            "OPEN_TORRENTS did not show Torrents");
                } else if (ACTION_OPEN_MAIL.equals(action)) {
                    if (BuildConfig.WITH_MAIL)
                        awaitDestination(scenario,
                                activity -> isDetail(activity, "mail", R.string.mail_title,
                                        R.id.nav_mail),
                                "OPEN_MAIL did not show Mail");
                    else
                        awaitDestination(scenario,
                                activity -> pendingShortcutAction(activity) == null
                                        && isHome(activity),
                                "disabled OPEN_MAIL must leave Home");
                } else if (ACTION_OPEN_IRC.equals(action)) {
                    if (BuildConfig.WITH_IRC)
                        awaitDestination(scenario,
                                activity -> isDetail(activity, "irc", R.string.irc_title,
                                        R.id.nav_irc),
                                "OPEN_IRC did not show IRC");
                    else
                        awaitDestination(scenario,
                                activity -> pendingShortcutAction(activity) == null
                                        && isHome(activity),
                                "disabled OPEN_IRC must leave Home");
                } else {
                    awaitDestination(scenario,
                            activity -> isDetail(activity, "settings", R.string.nav_settings,
                                    R.id.nav_settings),
                            "OPEN_SETTINGS did not show Settings");
                }
                scenario.onActivity(activity -> {
                    assertNull("the delivered action must be cleared",
                            activity.getIntent().getAction());
                    assertNull("the shortcut must not remain pending",
                            pendingShortcutAction(activity));
                    assertEquals(BuildConfig.WITH_MAIL,
                            activity.findViewById(R.id.nav_mail).getVisibility()
                                    == View.VISIBLE);
                    assertEquals(BuildConfig.WITH_IRC,
                            activity.findViewById(R.id.nav_irc).getVisibility()
                                    == View.VISIBLE);
                    // Restore the original launch intent so ActivityScenario
                    // tracks the activity lifecycle and can close it.
                    activity.setIntent(originalIntent.get());
                });
            }
        }
    }

    @Test
    public void consumedShortcutActionIsNotReplayedAfterRecreationOrOnNewIntent() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent launch = new Intent(context, MainActivity.class);
        try (ActivityScenario<MainActivity> scenario = ActivityScenario.launch(launch)) {
            awaitSetupSettled(scenario);
            scenario.onActivity(activity ->
                    activity.onNewIntent(shortcutIntent(context, ACTION_OPEN_SETTINGS)));
            awaitDestination(scenario,
                    activity -> isDetail(activity, "settings", R.string.nav_settings,
                            R.id.nav_settings),
                    "OPEN_SETTINGS did not open Settings");
            var consumed = new AtomicReference<Intent>();
            scenario.onActivity(activity -> {
                assertNull(activity.getIntent().getAction());
                consumed.set(new Intent(activity.getIntent()));
                bar(activity).setSelectedItemId(R.id.nav_network);
                assertTrue(isRoot(activity, R.id.nav_network, "network", R.string.nav_network));
                assertEquals(0,
                        activity.getSupportFragmentManager().getBackStackEntryCount());
                // Restore the launch intent for ActivityScenario's recreation
                // tracking; the saved handled marker must still refuse replay.
                activity.setIntent(launch);
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                assertTrue("recreation replayed the consumed shortcut",
                        isRoot(activity, R.id.nav_network, "network", R.string.nav_network));
                assertEquals(0,
                        activity.getSupportFragmentManager().getBackStackEntryCount());
                activity.onNewIntent(consumed.get());
                assertNull(activity.getIntent().getAction());
                assertTrue("a consumed intent must not route again",
                        isRoot(activity, R.id.nav_network, "network", R.string.nav_network));
                activity.onNewIntent(shortcutIntent(context, ACTION_OPEN_TORRENTS));
                assertNull(activity.getIntent().getAction());
                assertNull(pendingShortcutAction(activity));
                assertTrue("a fresh shortcut delivery must route once",
                        isRoot(activity, R.id.nav_torrents, "torrents",
                                R.string.torrent_title));
                bar(activity).setSelectedItemId(R.id.nav_tunnels);
                assertTrue(isRoot(activity, R.id.nav_tunnels, "tunnels",
                        R.string.nav_tunnels));
                // Keep ActivityScenario's launch intent for its recreation
                // tracking; the saved handled marker must still refuse replay.
                activity.setIntent(launch);
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                assertTrue("recreation replayed the last shortcut",
                        isRoot(activity, R.id.nav_tunnels, "tunnels", R.string.nav_tunnels));
                assertEquals(0,
                        activity.getSupportFragmentManager().getBackStackEntryCount());
            });
        }
    }

    @Test
    public void pendingSetupDefersShortcutUntilCompletion() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent launch = new Intent(context, MainActivity.class);
        try (ActivityScenario<MainActivity> scenario = ActivityScenario.launch(launch)) {
            awaitSetupSettled(scenario);
            scenario.onActivity(activity -> {
                enterSetupMode(activity);
                var fragments = activity.getSupportFragmentManager();
                assertTrue(fragments.findFragmentByTag("setup") instanceof SetupFragment);
                activity.onNewIntent(shortcutIntent(context, ACTION_OPEN_SETTINGS));
                assertNull(activity.getIntent().getAction());
                assertEquals(ACTION_OPEN_SETTINGS, pendingShortcutAction(activity));
                assertNull(fragments.findFragmentByTag("settings"));
                assertEquals(0, fragments.getBackStackEntryCount());
                assertEquals(activity.getString(R.string.setup_title),
                        ((MaterialToolbar) activity.findViewById(R.id.toolbar)).getTitle());
                assertEquals(View.GONE, bar(activity).getVisibility());
                // Restore the launch intent for ActivityScenario's recreation
                // tracking; the saved pending action must still survive.
                activity.setIntent(launch);
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                var fragments = activity.getSupportFragmentManager();
                assertTrue(fragments.findFragmentByTag("setup") instanceof SetupFragment);
                assertEquals(ACTION_OPEN_SETTINGS, pendingShortcutAction(activity));
                assertNull(fragments.findFragmentByTag("settings"));
                assertEquals(0, fragments.getBackStackEntryCount());
            });
            scenario.onActivity(activity -> {
                assertTrue(activity.completeSetup());
                activity.getSupportFragmentManager().executePendingTransactions();
                var fragments = activity.getSupportFragmentManager();
                assertTrue(fragments.findFragmentByTag("settings") instanceof SettingsFragment);
                assertEquals(1, fragments.getBackStackEntryCount());
                assertTrue(activity.findViewById(R.id.nav_settings).isSelected());
                assertEquals(activity.getString(R.string.nav_settings),
                        ((MaterialToolbar) activity.findViewById(R.id.toolbar)).getTitle());
                assertNull(pendingShortcutAction(activity));
                assertNull(activity.getIntent().getAction());
                assertFalse(activity.completeSetup());
            });
        }
    }

    private static Intent shortcutIntent(Context context, String action) {
        return new Intent(context, MainActivity.class)
                .setAction(action)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
    }

    private static NavigationBarView bar(MainActivity activity) {
        NavigationBarView bottom = activity.findViewById(R.id.nav_bottom);
        return bottom == null ? activity.findViewById(R.id.nav_rail) : bottom;
    }

    private static boolean isHome(MainActivity activity) {
        return isRoot(activity, R.id.nav_home, "dashboard", R.string.nav_home);
    }

    private static boolean isRoot(MainActivity activity, int navId, String tag, int titleRes) {
        NavigationBarView nav = bar(activity);
        if (nav == null || nav.getSelectedItemId() != navId)
            return false;
        Fragment fragment = activity.getSupportFragmentManager().findFragmentByTag(tag);
        if (fragment == null || !fragment.isAdded() || fragment.getView() == null
                || !fragment.getView().isShown())
            return false;
        MaterialToolbar toolbar = activity.findViewById(R.id.toolbar);
        return toolbar != null && activity.getString(titleRes).contentEquals(toolbar.getTitle());
    }

    private static boolean isDetail(
            MainActivity activity, String tag, int titleRes, int rowId) {
        var fragments = activity.getSupportFragmentManager();
        Fragment fragment = fragments.findFragmentByTag(tag);
        if (fragment == null || !fragment.isAdded() || fragment.getView() == null
                || !fragment.getView().isShown())
            return false;
        if (fragments.getBackStackEntryCount() != 1)
            return false;
        if (!activity.findViewById(rowId).isSelected())
            return false;
        MaterialToolbar toolbar = activity.findViewById(R.id.toolbar);
        return toolbar != null && activity.getString(titleRes).contentEquals(toolbar.getTitle());
    }

    private static void awaitDestination(ActivityScenario<MainActivity> scenario,
            java.util.function.Predicate<MainActivity> expected, String message) {
        var matched = new AtomicBoolean();
        long deadline = SystemClock.elapsedRealtime() + 10_000L;
        do {
            scenario.onActivity(activity -> {
                activity.getSupportFragmentManager().executePendingTransactions();
                matched.set(expected.test(activity));
            });
            if (matched.get())
                return;
            SystemClock.sleep(20L);
        } while (SystemClock.elapsedRealtime() < deadline);
        assertTrue(message, matched.get());
    }

    private static void awaitSetupSettled(ActivityScenario<MainActivity> scenario) {
        var settled = new AtomicBoolean();
        long deadline = SystemClock.elapsedRealtime() + 15_000L;
        do {
            scenario.onActivity(activity -> settled.set(!setupDecisionPending(activity)));
            if (settled.get())
                return;
            SystemClock.sleep(20L);
        } while (SystemClock.elapsedRealtime() < deadline);
        assertTrue("the asynchronous setup decision did not settle", settled.get());
    }

    private static String pendingShortcutAction(MainActivity activity) {
        try {
            Field field = MainActivity.class.getDeclaredField("pendingShortcutAction");
            field.setAccessible(true);
            return (String) field.get(activity);
        } catch (ReflectiveOperationException failure) {
            throw new AssertionError(failure);
        }
    }

    private static boolean setupDecisionPending(MainActivity activity) {
        try {
            Field field = MainActivity.class.getDeclaredField("setupDecisionPending");
            field.setAccessible(true);
            return field.getBoolean(activity);
        } catch (ReflectiveOperationException failure) {
            throw new AssertionError(failure);
        }
    }

    private static void enterSetupMode(MainActivity activity) {
        try {
            Method method =
                    MainActivity.class.getDeclaredMethod("enterSetupMode", boolean.class);
            method.setAccessible(true);
            method.invoke(activity, true);
        } catch (ReflectiveOperationException failure) {
            throw new AssertionError(failure);
        }
    }
}
