/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: Settings restart confirmation admission policy.
 */

package dev.uhden.i2pd.router;

/**
 * Pure admission rules for the Settings restart prompt.
 *
 * <p>The editor or list dialog belongs to the change that was just
 * saved and may still be closing. Only the restart confirmation's view
 * token, foreground state and router state authorize the prompt; an
 * editor being absent is now the normal case for switches and list
 * choices rather than a requirement.</p>
 */
final class SettingsRestart {
    private SettingsRestart() {
        // Static policy helpers.
    }

    static boolean canConfirm(boolean tokenCurrent, boolean resumed, boolean stateSaved,
            boolean viewAvailable, boolean routerCanRestart) {
        return tokenCurrent && resumed && !stateSaved && viewAvailable && routerCanRestart;
    }

    static boolean canOffer(boolean canConfirm, boolean editorShowing, boolean dialogShowing) {
        return canConfirm && !editorShowing && !dialogShowing;
    }

    static boolean shouldDefer(boolean canConfirm, boolean editorShowing, boolean dialogShowing) {
        return canConfirm && editorShowing && !dialogShowing;
    }
}
