/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 * openi2pd: view-owned dialog lifetime authority.
 */
package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.List;

/*
 * Main-thread authority for one view's dialogs. A token belongs to the
 * view that opened it, so recreating a view cannot revive old click
 * callbacks. Replacement retains one dialog; explicit nesting admits
 * at most eight forms/choices. View retirement revokes all dialog
 * registrations before dismissing them. Callers also
 * check current view availability and mutation admission at click time.
 * No method performs background work or authorizes a daemon operation.
 */
final class UiDialogEpoch {
    static final int MAX_DIALOGS = 8;
    /* Opaque identity, never a reusable generation number. */
    static final class Token {
        private final Object view;

        private Token(Object view) {
            this.view = view;
        }
    }

    /* Exact dialog registration, independent of its view token. */
    static final class Registration {
        private final Runnable dismiss;

        private Registration(Runnable dismiss) {
            this.dismiss = dismiss;
        }
    }

    private Token current;
    private final ArrayList<Registration> visible = new ArrayList<>();
    private boolean closing;
    private long retirementCount;

    /* Retire any old view before admitting dialogs for its successor. */
    void openView() {
        if (closing) {
            return;
        }
        long previousRetirements = retirementCount;
        retireView();
        if (retirementCount != previousRetirements + 1) {
            // A dismissal callback retired the view again; a hidden
            // successor must not be published afterwards.
            return;
        }
        current = new Token(new Object());
    }

    Token token() {
        return current;
    }

    boolean isCurrent(Token token) {
        return token != null && token == current;
    }

    /*
     * An already submitted request still owns its busy flag on the
     * same view after a stop. Its token cannot authorize a new form.
     */
    boolean sameView(Token token) {
        return token != null && current != null && token.view == current.view;
    }

    void changeSession() {
        if (current == null || closing)
            return;
        current = new Token(current.view);
        dismissDialogs();
    }

    /* Recheck mutable admission when the user activates a dialog. */
    boolean maySubmit(Token token, boolean viewReady, boolean busy) {
        return !closing && isCurrent(token) && viewReady && !busy;
    }

    /*
     * Register one dialog before showing it. Stale callers cannot
     * replace the current dialog. The caller installs an on-dismiss
     * listener carrying the returned registration before showing it.
     */
    Registration replace(Token token, Runnable dismiss) {
        if (closing || !isCurrent(token) || dismiss == null)
            return null;
        var previous = new ArrayList<>(visible);
        Registration next = new Registration(dismiss);
        visible.clear();
        close(previous);
        if (!isCurrent(token) || !visible.isEmpty()) {
            // A dismissal callback retired the view; the caller must
            // not show a window whose registration was revoked.
            return null;
        }
        visible.add(next);
        return next;
    }

    /* Keep a parent form while displaying one bounded nested choice. */
    Registration nest(Token token, Runnable dismiss) {
        if (closing || !isCurrent(token) || dismiss == null || visible.size() >= MAX_DIALOGS)
            return null;
        Registration next = new Registration(dismiss);
        visible.add(next);
        return next;
    }

    /* An old dialog's delayed dismissal cannot clear its successor. */
    void dismissed(Registration registration) {
        if (registration != null)
            visible.remove(registration);
    }

    /* Revoke click authority before invoking framework dismissal. */
    void retireView() {
        ++retirementCount;
        current = null;
        dismissDialogs();
    }

    /** Dismiss transient forms without retiring an outstanding system picker. */
    void dismissDialogs() {
        var previous = new ArrayList<>(visible);
        visible.clear();
        close(previous);
    }

    // Children close first. Every registration is already revoked, so
    // dismissal callbacks cannot remove a successor's registration.
    private void close(List<Registration> previous) {
        boolean previousClosing = closing;
        closing = true;
        try {
            for (int i = previous.size() - 1; i >= 0; --i)
                try {
                    previous.get(i).dismiss.run();
                } catch (RuntimeException ignored) {
                    // A failed window teardown must not retain other forms.
                }
        } finally {
            closing = previousClosing;
        }
    }
}
