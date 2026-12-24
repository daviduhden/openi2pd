/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SetupPolicy.
 *
 * Persisted first-run setup state and the fresh-install predicate.
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.content.SharedPreferences;

/**
 * Versioned first-run setup marker.
 *
 * <p>Fresh installs see the guided setup once. Existing installs that
 * already persisted router run state keep their current startup flow
 * and are not interrupted by the wizard. The decision is a pure
 * predicate over the stored version and install state so JVM tests can
 * cover it without Android.</p>
 */
final class SetupPolicy {
    static final String PRESENTATION_PREFERENCES = "router_presentation";
    static final String RUN_STATE_PREFERENCES = "router_state";
    static final String PREF_SETUP_VERSION = "setup_version";
    static final int CURRENT_SETUP_VERSION = 1;

    private SetupPolicy() {
        // Static policy helpers.
    }

    /*
     * Show setup when this version has not been completed and the app
     * has no persisted router state from an earlier install. An existing
     * run state makes the install pre-existing even if the wizard never
     * ran, so an upgrade cannot suddenly block the dashboard.
     */
    static boolean shouldShow(int completedVersion, boolean existingRunState) {
        return completedVersion < CURRENT_SETUP_VERSION && !existingRunState;
    }

    static boolean needsSetup(Context context) {
        Context app = context.getApplicationContext();
        if (app == null)
            app = context;
        SharedPreferences presentation =
                app.getSharedPreferences(PRESENTATION_PREFERENCES, Context.MODE_PRIVATE);
        SharedPreferences state =
                app.getSharedPreferences(RUN_STATE_PREFERENCES, Context.MODE_PRIVATE);
        int version;
        try {
            version = presentation.getInt(PREF_SETUP_VERSION, 0);
        } catch (ClassCastException corrupted) {
            // A corrupt or legacy non-integer value is treated as never
            // completed; the existing-run check still protects upgrades.
            version = 0;
        }
        boolean existingRun = state.contains("should_run") || state.contains("run_phase");
        return shouldShow(version, existingRun);
    }

    static void markComplete(Context context) {
        Context app = context.getApplicationContext();
        if (app == null)
            app = context;
        app.getSharedPreferences(PRESENTATION_PREFERENCES, Context.MODE_PRIVATE)
                .edit()
                .putInt(PREF_SETUP_VERSION, CURRENT_SETUP_VERSION)
                .apply();
    }
}
