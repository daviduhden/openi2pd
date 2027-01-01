/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: Material settings, window protection and draft recreation.
 */
package dev.uhden.i2pd.router;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.closeSoftKeyboard;
import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.EditText;

import androidx.appcompat.app.AppCompatDelegate;
import androidx.core.os.LocaleListCompat;
import androidx.lifecycle.Lifecycle;
import androidx.preference.ListPreference;
import androidx.preference.Preference;
import androidx.preference.SwitchPreferenceCompat;
import androidx.test.core.app.ActivityScenario;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import com.google.android.material.color.DynamicColors;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.textfield.TextInputLayout;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

/** Synthetic stopped-router fixture. No configuration edits are committed. */
@RunWith(AndroidJUnit4.class)
public final class SettingsAppearanceTest {
    private SharedPreferences presentation;

    @Before
    public void keepRouterStopped() {
        Context context = ApplicationProvider.getApplicationContext();
        assertTrue(context.getSharedPreferences("router_state", Context.MODE_PRIVATE)
                           .edit()
                           .putBoolean("should_run", false)
                           .putString("run_phase", "stopped")
                           .commit());
        presentation = context.getSharedPreferences(
                SetupPolicy.PRESENTATION_PREFERENCES, Context.MODE_PRIVATE);
        assertTrue(presentation.edit()
                           .remove("pending_autostart")
                           .putInt(SetupPolicy.PREF_SETUP_VERSION, SetupPolicy.CURRENT_SETUP_VERSION)
                           .commit());
        resetAppearance();
        var automation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        if (Build.VERSION.SDK_INT >= 33)
            automation.grantRuntimePermission(
                    context.getPackageName(), Manifest.permission.POST_NOTIFICATIONS);
        if (Build.VERSION.SDK_INT >= 37)
            automation.grantRuntimePermission(
                    context.getPackageName(), "android.permission.ACCESS_LOCAL_NETWORK");
    }

    @After
    public void resetAppearance() {
        AppCompatDelegate.setApplicationLocales(LocaleListCompat.getEmptyLocaleList());
        if (presentation != null)
            assertTrue(presentation.edit()
                               .remove(UiAppearance.THEME)
                               .remove(UiAppearance.DYNAMIC)
                               .remove(UiAppearance.CONTRAST)
                               .remove(UiAppearance.REDUCE_MOTION)
                               .remove(UiAppearance.PROTECT)
                               .commit());
    }

    private static SettingsFragment settings(MainActivity activity) {
        var fragment = activity.getSupportFragmentManager().findFragmentByTag("settings");
        assertTrue(fragment instanceof SettingsFragment);
        return (SettingsFragment) fragment;
    }

    private static void openSettings(ActivityScenario<MainActivity> scenario) {
        scenario.onActivity(activity -> {
            activity.openSettings();
            activity.getSupportFragmentManager().executePendingTransactions();
        });
        onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
    }

    private static boolean secure(Window window) {
        return (window.getAttributes().flags & WindowManager.LayoutParams.FLAG_SECURE) != 0;
    }

    private static TextInputLayout inputLayout(View view) {
        for (var parent = view.getParent(); parent != null; parent = parent.getParent())
            if (parent instanceof TextInputLayout layout)
                return layout;
        return null;
    }

    @Test
    public void protectionIsImmediateAndCoversSeparateDialogWindows() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                SwitchPreferenceCompat dynamic = fragment.findPreference(UiAppearance.DYNAMIC);
                assertEquals(DynamicColors.isDynamicColorAvailable(), dynamic.isEnabled());
                var widget = activity.getLayoutInflater().inflate(
                        dynamic.getWidgetLayoutResource(), fragment.getListView(), false);
                assertTrue(widget instanceof MaterialSwitch);
                assertEquals(R.id.switchWidget, widget.getId());
                assertFalse(widget.isClickable());
                Preference privacy = fragment.findPreference(UiAppearance.PROTECT);
                assertFalse(UiAppearance.read(activity).protect());
                assertTrue(privacy.callChangeListener(true));
                assertTrue(secure(activity.getWindow()));
                var dialog = UiFactory.dialog(activity).setTitle(R.string.pref_theme).create();
                assertTrue(secure(dialog.getWindow()));
                dialog.dismiss();
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                SwitchPreferenceCompat privacy = settings(activity).findPreference(UiAppearance.PROTECT);
                assertTrue(privacy.isChecked());
                assertTrue(secure(activity.getWindow()));
                var dialog = UiFactory.dialog(activity).setTitle(R.string.pref_theme).show();
                assertTrue(secure(dialog.getWindow()));
                dialog.dismiss();
                assertTrue(privacy.callChangeListener(false));
                assertFalse(UiAppearance.read(activity).protect());
            });
            onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                assertFalse(secure(activity.getWindow()));
                activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
                UiAppearance.protect(activity);
                assertTrue(secure(activity.getWindow()));
                assertFalse(UiAppearance.protectedScreen(activity));
                var dialog = UiFactory.dialog(activity).setTitle(R.string.pref_theme).create();
                assertTrue(secure(dialog.getWindow()));
                dialog.dismiss();
                assertTrue(secure(activity.getWindow()));
            });
        }
    }

    @Test
    public void logsClaimCaptureProtectionWhileVisible() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            scenario.onActivity(activity -> {
                assertFalse(UiAppearance.read(activity).protect());
                assertFalse(secure(activity.getWindow()));
                activity.openLogs();
                activity.getSupportFragmentManager().executePendingTransactions();
                assertTrue("logs must be protected even when the global preference is off",
                        secure(activity.getWindow()));
                activity.getSupportFragmentManager().popBackStackImmediate();
                activity.getSupportFragmentManager().executePendingTransactions();
                assertFalse("leaving logs must release the window claim",
                        secure(activity.getWindow()));
            });
        }
    }

    @Test
    public void darkContrastAndLocalizedSectionFilterSurviveRecreation() {
        assertTrue(presentation.edit()
                           .putString(UiAppearance.THEME, "dark")
                           .putBoolean(UiAppearance.CONTRAST, true)
                           .putBoolean(UiAppearance.DYNAMIC, true)
                           .commit());
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                EditText search = activity.findViewById(R.id.settings_search);
                assertFalse(search.isSaveEnabled());
                search.setText("127.0.0.1");
                assertEquals(View.VISIBLE, activity.findViewById(R.id.settings_empty).getVisibility());
                search.setText(R.string.pref_category_appearance);
                assertEquals(View.GONE, activity.findViewById(R.id.settings_empty).getVisibility());
                assertFalse(fragment.findPreference("httpProxyPortPreference").isVisible());
            });
            scenario.recreate();
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                assertEquals(Configuration.UI_MODE_NIGHT_YES,
                        activity.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK);
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(fragment.requireView(),
                                androidx.appcompat.R.attr.colorPrimary));
                SwitchPreferenceCompat dynamic = fragment.findPreference(UiAppearance.DYNAMIC);
                assertTrue(dynamic.isChecked());
                assertFalse(dynamic.isEnabled());
                EditText search = activity.findViewById(R.id.settings_search);
                assertEquals(activity.getString(R.string.pref_category_appearance),
                        search.getText().toString());
                assertFalse(fragment.findPreference("httpProxyPortPreference").isVisible());
                search.setText("");
                assertTrue(fragment.findPreference("httpProxyPortPreference").isVisible());
            });
        }
    }

    @Test
    public void oledAndReducedMotionKeepTheBrandAndAnEditableThemeChoice() {
        assertTrue(presentation.edit()
                           .putString(UiAppearance.THEME, "oled")
                           .putBoolean(UiAppearance.DYNAMIC, true)
                           .putBoolean(UiAppearance.REDUCE_MOTION, true)
                           .commit());
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                var root = fragment.requireView();
                assertEquals(Configuration.UI_MODE_NIGHT_YES,
                        activity.getResources().getConfiguration().uiMode
                                & Configuration.UI_MODE_NIGHT_MASK);
                assertEquals(Color.BLACK, MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurface));
                assertEquals(activity.getColor(R.color.brand_primary),
                        MaterialColors.getColor(root, androidx.appcompat.R.attr.colorPrimary));
                assertEquals(activity.getColor(R.color.brand_primary_container),
                        MaterialColors.getColor(root,
                                com.google.android.material.R.attr.colorPrimaryContainer));
                ListPreference theme = fragment.findPreference(UiAppearance.THEME);
                assertEquals(activity.getString(R.string.pref_theme_oled), theme.getEntry());
                SwitchPreferenceCompat motion = fragment.findPreference(UiAppearance.REDUCE_MOTION);
                assertTrue(motion.isChecked());
                assertFalse(UiAppearance.motionEnabled(activity));
                assertNull(fragment.getListView().getItemAnimator());
                assertFalse(UiFactory.scrollingColumn(activity).scroll().isSmoothScrollingEnabled());
                var dialog = UiFactory.dialog(activity).setTitle(R.string.pref_theme).create();
                assertEquals(0, dialog.getWindow().getAttributes().windowAnimations);
                dialog.dismiss();
                assertFalse(theme.callChangeListener("unknown"));
                assertTrue(theme.callChangeListener("dark"));
            });
            onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                var root = settings(activity).requireView();
                assertEquals(UiAppearance.Theme.DARK, UiAppearance.read(activity).theme());
                assertTrue(MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurface) != Color.BLACK);
                assertFalse(UiAppearance.motionEnabled(activity));
            });
        }
    }

    @Test
    public void highContrastSwitchRecreatesActivityAndReachesDialogs() {
        assertTrue(presentation.edit()
                           .putString(UiAppearance.THEME, "dark")
                           .putBoolean(UiAppearance.DYNAMIC, true)
                           .remove(UiAppearance.CONTRAST)
                           .commit());
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                assertFalse(UiAppearance.read(activity).contrast());
                var fragment = settings(activity);
                SwitchPreferenceCompat contrast =
                        fragment.findPreference(UiAppearance.CONTRAST);
                SwitchPreferenceCompat dynamic =
                        fragment.findPreference(UiAppearance.DYNAMIC);
                assertFalse(contrast.isChecked());
                assertTrue(dynamic.isChecked());
                assertEquals(DynamicColors.isDynamicColorAvailable(), dynamic.isEnabled());
                assertEquals(activity.getColor(R.color.brand_primary),
                        MaterialColors.getColor(fragment.requireView(),
                                androidx.appcompat.R.attr.colorPrimary));
                if (!DynamicColors.isDynamicColorAvailable())
                    assertEquals(activity.getColor(R.color.brand_surface),
                            MaterialColors.getColor(fragment.requireView(),
                                    com.google.android.material.R.attr.colorSurface));
                var dialog = UiFactory.dialog(activity)
                                     .setTitle(R.string.pref_theme)
                                     .create();
                assertEquals(activity.getColor(R.color.brand_primary),
                        MaterialColors.getColor(dialog.getContext(),
                                androidx.appcompat.R.attr.colorPrimary, 0));
                dialog.dismiss();
                assertTrue(contrast.callChangeListener(true));
            });
            // The control itself recreates the Activity with the overlay.
            onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                assertTrue(UiAppearance.read(activity).contrast());
                var fragment = settings(activity);
                SwitchPreferenceCompat contrast =
                        fragment.findPreference(UiAppearance.CONTRAST);
                SwitchPreferenceCompat dynamic =
                        fragment.findPreference(UiAppearance.DYNAMIC);
                assertTrue(contrast.isChecked());
                assertTrue(dynamic.isChecked());
                assertFalse(dynamic.isEnabled());
                assertEquals(activity.getString(DynamicColors.isDynamicColorAvailable()
                                                       ? R.string.pref_dynamic_paused
                                                       : R.string.pref_dynamic_unavailable),
                        String.valueOf(dynamic.getSummary()));
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(fragment.requireView(),
                                androidx.appcompat.R.attr.colorPrimary));
                assertEquals(activity.getColor(R.color.brand_surface_container_lowest),
                        MaterialColors.getColor(fragment.requireView(),
                                com.google.android.material.R.attr.colorSurface));
                assertEquals(activity.getColor(R.color.brand_on_surface),
                        MaterialColors.getColor(fragment.requireView(),
                                com.google.android.material.R.attr.colorOnSurfaceVariant));
                var dialog = UiFactory.dialog(activity)
                                     .setTitle(R.string.pref_theme)
                                     .create();
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(dialog.getContext(),
                                androidx.appcompat.R.attr.colorPrimary, 0));
                assertEquals(activity.getColor(R.color.brand_on_surface),
                        MaterialColors.getColor(dialog.getContext(),
                                com.google.android.material.R.attr.colorOnSurfaceVariant, 0));
                dialog.dismiss();
                assertTrue(contrast.callChangeListener(false));
            });
            onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                assertFalse(UiAppearance.read(activity).contrast());
                var fragment = settings(activity);
                SwitchPreferenceCompat contrast =
                        fragment.findPreference(UiAppearance.CONTRAST);
                SwitchPreferenceCompat dynamic =
                        fragment.findPreference(UiAppearance.DYNAMIC);
                assertFalse(contrast.isChecked());
                assertEquals(DynamicColors.isDynamicColorAvailable(), dynamic.isEnabled());
                assertEquals(activity.getString(DynamicColors.isDynamicColorAvailable()
                                                       ? R.string.pref_dynamic_summary
                                                       : R.string.pref_dynamic_unavailable),
                        String.valueOf(dynamic.getSummary()));
                assertEquals(activity.getColor(R.color.brand_primary),
                        MaterialColors.getColor(fragment.requireView(),
                                androidx.appcompat.R.attr.colorPrimary));
                if (!DynamicColors.isDynamicColorAvailable())
                    assertEquals(activity.getColor(R.color.brand_surface),
                            MaterialColors.getColor(fragment.requireView(),
                                    com.google.android.material.R.attr.colorSurface));
                var dialog = UiFactory.dialog(activity)
                                     .setTitle(R.string.pref_theme)
                                     .create();
                assertEquals(activity.getColor(R.color.brand_primary),
                        MaterialColors.getColor(dialog.getContext(),
                                androidx.appcompat.R.attr.colorPrimary, 0));
                dialog.dismiss();
                ListPreference theme = fragment.findPreference(UiAppearance.THEME);
                assertEquals(activity.getString(R.string.pref_theme_dark), theme.getEntry());
            });
        }
    }

    @Test
    public void oledContrastChoiceRecreatesActivityAndStylesDialogs() {
        assertTrue(presentation.edit()
                           .putString(UiAppearance.THEME, "dark")
                           .putBoolean(UiAppearance.CONTRAST, true)
                           .remove(UiAppearance.DYNAMIC)
                           .commit());
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                assertEquals(UiAppearance.Theme.DARK, UiAppearance.read(activity).theme());
                assertTrue(UiAppearance.read(activity).contrast());
                var root = settings(activity).requireView();
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(root, androidx.appcompat.R.attr.colorPrimary));
                assertEquals(activity.getColor(R.color.brand_surface_container_lowest),
                        MaterialColors.getColor(root,
                                com.google.android.material.R.attr.colorSurface));
                assertEquals(activity.getColor(R.color.brand_surface_container_high),
                        MaterialColors.getColor(root,
                                com.google.android.material.R.attr.colorSurfaceContainerHigh));
                var dialog = UiFactory.dialog(activity)
                                     .setTitle(R.string.pref_theme)
                                     .create();
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(dialog.getContext(),
                                androidx.appcompat.R.attr.colorPrimary, 0));
                assertEquals(activity.getColor(R.color.brand_on_surface),
                        MaterialColors.getColor(dialog.getContext(),
                                com.google.android.material.R.attr.colorOnSurfaceVariant, 0));
                dialog.dismiss();
                ListPreference theme = settings(activity).findPreference(UiAppearance.THEME);
                assertEquals("dark", theme.getValue());
                assertTrue(theme.callChangeListener("oled"));
            });
            onView(withId(R.id.settings_search)).check(matches(isDisplayed()));
            scenario.onActivity(activity -> {
                assertEquals(UiAppearance.Theme.OLED, UiAppearance.read(activity).theme());
                assertTrue(UiAppearance.read(activity).contrast());
                assertEquals(Configuration.UI_MODE_NIGHT_YES,
                        activity.getResources().getConfiguration().uiMode
                                & Configuration.UI_MODE_NIGHT_MASK);
                var root = settings(activity).requireView();
                assertEquals(Color.BLACK, MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurface));
                assertEquals(Color.BLACK, MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurfaceDim));
                assertEquals(Color.BLACK, MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurfaceBright));
                assertEquals(Color.BLACK, MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurfaceContainerLowest));
                int raised = MaterialColors.getColor(root,
                        com.google.android.material.R.attr.colorSurfaceContainerHigh);
                assertEquals(activity.getColor(R.color.brand_surface_container_high), raised);
                assertTrue("raised OLED containers must stay distinct from black",
                        raised != Color.BLACK);
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(root, androidx.appcompat.R.attr.colorPrimary));
                assertEquals(activity.getColor(R.color.brand_on_surface),
                        MaterialColors.getColor(root,
                                com.google.android.material.R.attr.colorOnSurfaceVariant));
                var dialog = UiFactory.dialog(activity)
                                     .setTitle(R.string.pref_theme)
                                     .create();
                assertEquals(activity.getColor(R.color.brand_on_primary_container),
                        MaterialColors.getColor(dialog.getContext(),
                                androidx.appcompat.R.attr.colorPrimary, 0));
                assertEquals(Color.BLACK,
                        MaterialColors.getColor(dialog.getContext(),
                                com.google.android.material.R.attr.colorSurface, 0));
                assertEquals(activity.getColor(R.color.brand_surface_container_high),
                        MaterialColors.getColor(dialog.getContext(),
                                com.google.android.material.R.attr.colorSurfaceContainerHigh, 0));
                assertEquals(activity.getColor(R.color.brand_on_surface),
                        MaterialColors.getColor(dialog.getContext(),
                                com.google.android.material.R.attr.colorOnSurfaceVariant, 0));
                dialog.dismiss();
                ListPreference theme = settings(activity).findPreference(UiAppearance.THEME);
                assertEquals(activity.getString(R.string.pref_theme_oled), theme.getEntry());
                assertTrue(((SwitchPreferenceCompat) settings(activity)
                                    .findPreference(UiAppearance.CONTRAST)).isChecked());
            });
        }
    }

    @Test
    public void searchHidesUnmatchedGuidanceRowsUntilCategoryMatches() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                Preference guidance = fragment.findPreference("networkGuidance");
                Preference row = fragment.findPreference("ipv4EnablePreference");
                assertNotNull(guidance);
                assertNotNull(row);
                EditText search = activity.findViewById(R.id.settings_search);
                assertTrue(guidance.isVisible());
                search.setText(activity.getString(R.string.pref_ipv4_title));
                assertTrue(row.isVisible());
                assertFalse("guidance rows must follow the search filter",
                        guidance.isVisible());
                search.setText(activity.getString(R.string.pref_category_network));
                assertTrue(guidance.isVisible());
                assertTrue(row.isVisible());
                search.setText("");
                assertTrue(guidance.isVisible());
            });
        }
    }

    @Test
    public void themeModesAndLocaleRecreationKeepTheSelectedConfiguration() {
        try {
            for (String theme : new String[] {"system", "light", "dark", "oled"}) {
                assertTrue(presentation.edit().putString(UiAppearance.THEME, theme).commit());
                try (var scenario = ActivityScenario.launch(MainActivity.class)) {
                    assertTheme(scenario, theme);
                    scenario.recreate();
                    assertTheme(scenario, theme);
                }
            }
            AppCompatDelegate.setApplicationLocales(
                    LocaleListCompat.forLanguageTags("es"));
            try (var scenario = ActivityScenario.launch(MainActivity.class)) {
                scenario.onActivity(activity -> assertEquals("es",
                        activity.getResources().getConfiguration().getLocales().get(0)
                                .getLanguage()));
                scenario.recreate();
                scenario.onActivity(activity -> assertEquals("es",
                        activity.getResources().getConfiguration().getLocales().get(0)
                                .getLanguage()));
            }
        } finally {
            AppCompatDelegate.setApplicationLocales(LocaleListCompat.getEmptyLocaleList());
        }
    }

    private static void assertTheme(ActivityScenario<MainActivity> scenario, String theme) {
        scenario.onActivity(activity -> {
            int night = activity.getResources().getConfiguration().uiMode
                    & Configuration.UI_MODE_NIGHT_MASK;
            int surface = MaterialColors.getColor(activity,
                    com.google.android.material.R.attr.colorSurface, 0);
            switch (theme) {
            case "light" -> assertEquals(Configuration.UI_MODE_NIGHT_NO, night);
            case "dark" -> {
                assertEquals(Configuration.UI_MODE_NIGHT_YES, night);
                assertTrue(surface != Color.BLACK);
            }
            case "oled" -> {
                assertEquals(Configuration.UI_MODE_NIGHT_YES, night);
                assertEquals(Color.BLACK, surface);
            }
            default -> assertEquals(ApplicationProvider.getApplicationContext()
                                            .getResources()
                                            .getConfiguration()
                                            .uiMode
                                    & Configuration.UI_MODE_NIGHT_MASK,
                    night);
            }
            assertEquals(UiAppearance.Theme.from(theme), UiAppearance.read(activity).theme());
        });
    }

    @Test
    public void settingsExcludePreferenceValuesFromTheSavedHierarchy() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            awaitConfiguration(scenario);
            scenario.onActivity(activity -> {
                var fragment = settings(activity);
                var snapshot = new Bundle();
                fragment.getPreferenceScreen().saveHierarchyState(snapshot);
                assertTrue(snapshot.containsKey("httpProxyAddressPreference"));
                var state = new Bundle();
                state.putBoolean("other", true);
                fragment.onSaveInstanceState(state);
                assertTrue(state.getBoolean("other"));
                assertFalse(state.containsKey("android:preferences"));
            });
        }
    }

    @Test
    public void invalidPortStaysEditableAcrossRecreationWithoutSaving() {
        try (var scenario = ActivityScenario.launch(MainActivity.class)) {
            openSettings(scenario);
            awaitConfiguration(scenario);
            scenario.onActivity(activity -> {
                var settings = settings(activity);
                settings.onDisplayPreferenceDialog(settings.findPreference("portPreference"));
            });
            onView(withId(android.R.id.edit)).inRoot(isDialog())
                    .perform(replaceText("99999"), closeSoftKeyboard());
            onView(withText(R.string.pref_save)).inRoot(isDialog()).perform(click());
            var old = new AtomicReference<View>();
            onView(withId(android.R.id.edit)).inRoot(isDialog()).check((view, failure) -> {
                assertNotNull(view);
                var layout = inputLayout(view);
                assertNotNull(layout);
                assertNotNull(layout.getError());
                old.set(view);
            });
            scenario.moveToState(Lifecycle.State.CREATED);
            scenario.moveToState(Lifecycle.State.RESUMED);
            onView(withId(android.R.id.edit)).inRoot(isDialog()).check((view, failure) -> {
                assertNotNull(view);
                assertNotSame(old.get(), view);
                assertFalse(old.get().isAttachedToWindow());
                assertEquals("99999", ((EditText) view).getText().toString());
            });
            scenario.recreate();
            awaitConfiguration(scenario);
            onView(withId(android.R.id.edit)).inRoot(isDialog()).check(matches(withText("99999")));
            onView(withText(R.string.action_cancel)).inRoot(isDialog()).perform(click());
        }
    }

    private static void awaitConfiguration(ActivityScenario<MainActivity> scenario) {
        var ready = new AtomicBoolean();
        long deadline = SystemClock.elapsedRealtime() + 5_000;
        do {
            scenario.onActivity(activity
                    -> ready.set(settings(activity).findPreference("portPreference").isEnabled()));
            if (ready.get())
                return;
            SystemClock.sleep(20);
        } while (SystemClock.elapsedRealtime() < deadline);
        assertTrue("The settings worker did not bind the router configuration", ready.get());
    }
}
