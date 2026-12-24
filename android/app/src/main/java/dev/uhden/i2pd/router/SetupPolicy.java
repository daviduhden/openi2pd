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
 *
 * <p>The completion marker lives in the UI-local {@code
 * router_presentation} preferences. The authoritative {@code
 * router_state} file belongs exclusively to the {@code :router}
 * process; this class never reads or writes it. {@link MainActivity}
 * obtains the existing-run answer from {@link RouterService} through
 * the bounded control session and passes it to {@link #needsSetup}.</p>
 */
final class SetupPolicy {
    static final String PRESENTATION_PREFERENCES = "router_presentation";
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

    /*
     * Decode the router-process answer to the setup query. Only the
     * explicit "0" (no persisted run record) is fresh; a null, empty or
     * unknown reply fails toward the dashboard so a transient control
     * failure cannot interrupt an existing installation with setup.
     */
    static boolean existingRunState(String reply) {
        return !"0".equals(reply);
    }

    static int completedVersion(Context context) {
        Context app = context.getApplicationContext();
        if (app == null)
            app = context;
        SharedPreferences presentation =
                app.getSharedPreferences(PRESENTATION_PREFERENCES, Context.MODE_PRIVATE);
        try {
            return presentation.getInt(PREF_SETUP_VERSION, 0);
        } catch (ClassCastException corrupted) {
            // A corrupt or legacy non-integer value is treated as never
            // completed; the existing-run check still protects upgrades.
            return 0;
        }
    }

    static boolean needsSetup(Context context, boolean existingRunState) {
        return shouldShow(completedVersion(context), existingRunState);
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
