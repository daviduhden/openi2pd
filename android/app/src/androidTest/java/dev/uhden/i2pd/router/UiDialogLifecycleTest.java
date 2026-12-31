/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 * openi2pd: view-owned Material dialog regressions, manual device CI.
 */
package dev.uhden.i2pd.router;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withText;
import static org.junit.Assert.*;

import android.Manifest;
import android.content.Context;
import android.content.DialogInterface;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.MutableLiveData;
import androidx.lifecycle.ViewModelProvider;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import java.lang.reflect.Field;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Opens only local forms and never submits administrative commands.
 * The router stays stopped. Each fragment instance loses and recreates
 * its view, exercising the case where isAdded becomes true again but
 * old dialog authority must remain retired.
 */
@RunWith(AndroidJUnit4.class)
public final class UiDialogLifecycleTest {
    @Before
    public void keepRouterStoppedAndAvoidStartupPermissionPrompts() {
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
    public void addressBookDialogRetiresBeforeSameFragmentViewRecreation() {
        assertDialogRetirement(new AddressBookFragment(), R.string.address_book_add);
    }

    @Test
    public void runtimeShareDialogRetiresBeforeSameFragmentViewRecreation() {
        assertDialogRetirement(new RuntimeAdminFragment(), R.string.runtime_admin_share_action);
    }

    @Test
    public void logQuerySurvivesRotationInMemoryOnly() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                activity.openLogs();
                var fragments = activity.getSupportFragmentManager();
                fragments.executePendingTransactions();
                var logs = fragments.findFragmentByTag("logs");
                assertTrue(logs instanceof LogsFragment);
                TextView search = logs.requireView().findViewById(R.id.logs_search);
                assertFalse(search.isSaveEnabled());
                search.setText("synthetic-filter");
                logs.requireView().findViewById(R.id.filter_warn).performClick();
                var state = new Bundle();
                logs.onSaveInstanceState(state);
                assertFalse(state.containsKey("log_query"));
                assertEquals(R.id.filter_warn, state.getInt("log_filter"));
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                TextView search = activity.findViewById(R.id.logs_search);
                assertEquals("synthetic-filter", search.getText().toString());
                android.widget.CompoundButton warning = activity.findViewById(R.id.filter_warn);
                assertTrue(warning.isChecked());
            });
        }
    }

    @Test
    public void queuedReviewButtonCannotActAfterDismissalOnTheSameView() {
        var actions = new AtomicInteger();
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var previous = UiFactory.review(activity)
                                       .setPositiveButton(R.string.action_continue,
                                               (source, which) -> actions.addAndGet(10))
                                       .create();
                UiAppearance.protect(previous);
                previous.show();
                previous.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
                // AppCompat has posted the click, but its handler has
                // not run yet. Simulate replacement on this same turn.
                previous.dismiss();
                var next = UiFactory.review(activity)
                                   .setNeutralButton(R.string.action_continue,
                                           (source, which) -> actions.incrementAndGet())
                                   .create();
                UiAppearance.protect(next);
                next.show();
                next.getButton(DialogInterface.BUTTON_NEUTRAL).performClick();
            });
            InstrumentationRegistry.getInstrumentation().waitForIdleSync();
            assertEquals(1, actions.get());
        }
    }

    @Test
    public void foregroundAndConnectionOwnTheReviewButTheRequestKeepsItsButton() {
        var owner = new AtomicReference<UiTransientDialogs>();
        var token = new AtomicReference<UiDialogEpoch.Token>();
        var window = new AtomicReference<AlertDialog>();
        var action = new AtomicReference<View>();
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var fragment = new Fragment(R.layout.fragment_network);
                activity.getSupportFragmentManager()
                        .beginTransaction()
                        .replace(R.id.fragment_container, fragment, "query-lifecycle")
                        .commitNow();
                var connected = new MutableLiveData<>(false);
                var dialogs = new UiTransientDialogs(fragment, connected);
                var button = fragment.requireView().findViewById(R.id.network_settings);
                dialogs.bind(button);
                assertFalse(button.isEnabled());
                connected.setValue(true);
                var old = dialogs.token();
                assertTrue(dialogs.begin(old, button));
                assertFalse(dialogs.begin(old, button));
                connected.setValue(false);
                connected.setValue(true);
                assertFalse(button.isEnabled());
                assertFalse(dialogs.finish(old, button));
                assertTrue(button.isEnabled());
                assertFalse(dialogs.begin(old, button));
                var first = UiFactory.dialog(activity).setTitle(R.string.plan_review).create();
                var current = dialogs.token();
                dialogs.show(current, first);
                assertTrue(dialogs.owns(current, first));
                first.dismiss();
                assertFalse(dialogs.owns(current, first));
                var next = UiFactory.dialog(activity).setTitle(R.string.plan_review).create();
                dialogs.show(current, next);
                assertTrue(dialogs.owns(current, next));
                assertTrue(dialogs.begin(current, button));
                owner.set(dialogs);
                token.set(current);
                window.set(next);
                action.set(button);
            });
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            scenario.onActivity(activity -> {
                var dialogs = owner.get();
                assertFalse(window.get().isShowing());
                assertFalse(dialogs.current(token.get()));
                assertFalse(action.get().isEnabled());
                assertFalse(dialogs.finish(token.get(), action.get()));
                assertTrue(dialogs.begin(dialogs.token(), action.get()));
                assertFalse(dialogs.finish(token.get(), action.get()));
                assertTrue(dialogs.finish(dialogs.token(), action.get()));
            });
        }
    }

    @Test
    public void payloadPickerSurvivesRotationAndCanOnlyBeConsumedOnce() {
        var target = new TorrentControl.PayloadTarget(
                2, "Torrents", "7", "0123456789abcdef0123456789abcdef01234567", 23L);
        var other = new TorrentControl.PayloadTarget(
                2, "Torrents", "8", "89abcdef0123456789abcdef0123456789abcdef", 23L);
        try (ActivityScenario<MainActivity> scenario =
                        ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                assertNull(model.takePayloadPicker());
                assertTrue(model.beginPayloadPicker(target));
                assertFalse(model.beginPayloadPicker(other));
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                var model = new ViewModelProvider(activity).get(RouterViewModel.class);
                assertSame(target, model.takePayloadPicker());
                assertNull(model.takePayloadPicker());
                assertTrue(model.beginPayloadPicker(other));
                assertSame(other, model.takePayloadPicker());
            });
        }
    }

    @Test
    public void stateSavedSetupCompletionRetriesAfterSavedStateClears() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        SharedPreferences routerState =
                context.getSharedPreferences("router_state", Context.MODE_PRIVATE);
        SharedPreferences presentation = context.getSharedPreferences(
                SetupPolicy.PRESENTATION_PREFERENCES, Context.MODE_PRIVATE);
        assertTrue(presentation.edit()
                           .putInt(SetupPolicy.PREF_SETUP_VERSION, 0)
                           .remove("pending_autostart")
                           .commit());
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            var setup = new AtomicReference<SetupFragment>();
            scenario.onActivity(activity -> {
                try {
                    Field mode = MainActivity.class.getDeclaredField("setupMode");
                    mode.setAccessible(true);
                    mode.setBoolean(activity, true);
                } catch (ReflectiveOperationException failure) {
                    throw new AssertionError(failure);
                }
                var fragment = new SetupFragment();
                setup.set(fragment);
                activity.getSupportFragmentManager()
                        .beginTransaction()
                        .replace(R.id.fragment_container, fragment, "setup")
                        .commitNow();
                FragmentManager manager = activity.getSupportFragmentManager();
                try {
                    Field pending =
                            SetupFragment.class.getDeclaredField("pendingCompletion");
                    pending.setAccessible(true);
                    pending.setBoolean(fragment, true);
                    Field saved = FragmentManager.class.getDeclaredField("mStateSaved");
                    saved.setAccessible(true);
                    saved.setBoolean(manager, true);
                    fragment.onResume();
                } catch (ReflectiveOperationException failure) {
                    throw new AssertionError(failure);
                }
            });
            SystemClock.sleep(250L);
            assertEquals(0, SetupPolicy.completedVersion(context));

            scenario.onActivity(activity -> {
                try {
                    Field saved = FragmentManager.class.getDeclaredField("mStateSaved");
                    saved.setAccessible(true);
                    saved.setBoolean(activity.getSupportFragmentManager(), false);
                } catch (ReflectiveOperationException failure) {
                    throw new AssertionError(failure);
                }
            });
            boolean completed = false;
            long deadline = SystemClock.elapsedRealtime() + 5_000L;
            do {
                if (SetupPolicy.completedVersion(context) == SetupPolicy.CURRENT_SETUP_VERSION) {
                    completed = true;
                    break;
                }
                SystemClock.sleep(20L);
            } while (SystemClock.elapsedRealtime() < deadline);
            assertTrue("pending setup completion did not retry", completed);
            scenario.onActivity(activity -> assertNull(
                    activity.getSupportFragmentManager().findFragmentByTag("setup")));
        } finally {
            assertTrue(routerState.edit()
                               .putBoolean("should_run", false)
                               .putString("run_phase", "stopped")
                               .commit());
            assertTrue(presentation.edit()
                               .putInt(SetupPolicy.PREF_SETUP_VERSION,
                                       SetupPolicy.CURRENT_SETUP_VERSION)
                               .remove("pending_autostart")
                               .commit());
        }
    }

    @Test
    public void torrentRowMenuRetainsSingleReannounceWhenSharingIsHidden() {
        var publicMenu = TorrentsFragment.RowAction.menu(true);
        var privateMenu = TorrentsFragment.RowAction.menu(false);
        var withoutShare = new java.util.ArrayList<>(publicMenu);
        assertTrue(withoutShare.remove(TorrentsFragment.RowAction.SHARE));
        assertEquals(withoutShare, privateMenu);
        for (var menu : java.util.Arrays.asList(publicMenu, privateMenu)) {
            assertEquals(1, java.util.Collections.frequency(
                                    menu, TorrentsFragment.RowAction.REANNOUNCE));
            assertEquals(R.string.torrent_reannounce, TorrentsFragment.RowAction.REANNOUNCE.label);
            assertEquals(TorrentsFragment.RowAction.REMOVE, menu.get(menu.size() - 2));
            assertEquals(TorrentsFragment.RowAction.REMOVE_FILES, menu.get(menu.size() - 1));
            for (var action : menu)
                assertNotEquals(R.string.torrent_reannounce_all, action.label);
        }
    }

    @Test
    public void nestedMaterialChoicesKeepParentUntilViewRetires() {
        try (ActivityScenario<MainActivity> scenario =
                        ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                var dialogs = new UiDialogEpoch();
                dialogs.openView();
                var token = dialogs.token();
                var parent =
                        new com.google.android.material.dialog.MaterialAlertDialogBuilder(activity)
                                .setTitle(R.string.torrent_create_saf_title)
                                .create();
                var child =
                        new com.google.android.material.dialog.MaterialAlertDialogBuilder(activity)
                                .setTitle(R.string.torrent_piece_size_title)
                                .create();
                var parentRegistration = dialogs.replace(token, parent::dismiss);
                parent.setOnDismissListener(ignored -> dialogs.dismissed(parentRegistration));
                parent.show();
                var childRegistration = dialogs.nest(token, child::dismiss);
                child.setOnDismissListener(ignored -> dialogs.dismissed(childRegistration));
                child.show();
                assertTrue(parent.isShowing());
                assertTrue(child.isShowing());
                dialogs.retireView();
                assertFalse(parent.isShowing());
                assertFalse(child.isShowing());
                assertFalse(dialogs.maySubmit(token, true, false));
            });
        }
    }

    private void assertDialogRetirement(Fragment fragment, int actionLabel) {
        try (ActivityScenario<MainActivity> scenario =
                        ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                activity.getSupportFragmentManager()
                        .beginTransaction()
                        .replace(R.id.fragment_container, fragment, "dialog-lifecycle")
                        .commitNow();
            });
            clickWhenReady(scenario, fragment, actionLabel);
            onView(withText(R.string.address_book_save))
                    .inRoot(isDialog())
                    .check(matches(isDisplayed()));
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            onView(withText(R.string.address_book_save)).check(doesNotExist());
            clickWhenReady(scenario, fragment, actionLabel);
            onView(withText(R.string.address_book_save))
                    .inRoot(isDialog())
                    .check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                var manager = activity.getSupportFragmentManager();
                manager.beginTransaction().detach(fragment).commitNow();
                manager.beginTransaction().attach(fragment).commitNow();
            });
            onView(withText(R.string.address_book_save)).check(doesNotExist());
            clickWhenReady(scenario, fragment, actionLabel);
            onView(withText(R.string.address_book_save))
                    .inRoot(isDialog())
                    .check(matches(isDisplayed()));
            pressBack();
        }
    }

    private static void clickWhenReady(
            ActivityScenario<MainActivity> scenario, Fragment fragment, int actionLabel) {
        if (fragment instanceof AddressBookFragment) {
            // onResume starts an asynchronous refresh. Observe its final
            // status before invoking the action exactly once.
            var loading = new AtomicBoolean(true);
            long deadline = SystemClock.elapsedRealtime() + 5_000;
            do {
                scenario.onActivity(activity
                        -> loading.set(
                                findLabel(fragment.requireView(),
                                        activity.getString(R.string.address_book_loading), false)
                                != null));
                if (!loading.get())
                    break;
                SystemClock.sleep(20);
            } while (SystemClock.elapsedRealtime() < deadline);
            assertFalse("Address book refresh did not complete", loading.get());
        }
        scenario.onActivity(
                activity -> clickLabel(fragment.requireView(), activity.getString(actionLabel)));
    }

    private static void clickLabel(View root, String label) {
        View action = findLabel(root, label, true);
        assertNotNull("missing dialog action", action);
        assertTrue(action.performClick());
    }

    private static View findLabel(View view, String label, boolean clickable) {
        if (view instanceof TextView text && view.isClickable() == clickable
                && label.contentEquals(text.getText()))
            return view;
        if (view instanceof ViewGroup group)
            for (int i = 0; i < group.getChildCount(); ++i) {
                View child = findLabel(group.getChildAt(i), label, clickable);
                if (child != null)
                    return child;
            }
        return null;
    }
}
