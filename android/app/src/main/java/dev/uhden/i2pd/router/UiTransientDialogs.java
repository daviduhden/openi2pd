/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package dev.uhden.i2pd.router;

import android.content.DialogInterface;
import android.view.View;

import androidx.annotation.NonNull;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.DefaultLifecycleObserver;
import androidx.lifecycle.LifecycleOwner;
import androidx.lifecycle.LiveData;
import androidx.lifecycle.Observer;
import androidx.lifecycle.ViewModelProvider;

import java.util.IdentityHashMap;

/**
 * One transient dialog at a time for a foreground service query.
 * Capture a token before the first read. Stopping the view or changing
 * the service connection invalidates late replies as well as clicks.
 * Only the UI thread may use this owner. An admitted write continues
 * independently in the service.
 */
final class UiTransientDialogs implements DefaultLifecycleObserver {
    private final Fragment fragment;
    private final LiveData<Boolean> connected;
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    private final IdentityHashMap<View, UiDialogEpoch.Token> pending = new IdentityHashMap<>();
    private AlertDialog window;

    UiTransientDialogs(Fragment fragment, RouterViewModel model) {
        this(fragment, model.getServiceConnected());
        watchRouter(fragment, model, this::reset);
    }

    UiTransientDialogs(Fragment fragment, LiveData<Boolean> connected) {
        this.fragment = fragment;
        this.connected = connected;
        var owner = fragment.getViewLifecycleOwner();
        owner.getLifecycle().addObserver(this);
        connected.observe(owner, ignored -> reset());
    }

    /** Use the activity's existing session boundary, including counter rollbacks. */
    static void watchRouter(Fragment fragment, RouterViewModel model, Runnable changed) {
        var history = new ViewModelProvider(fragment.requireActivity()).get(LiveTrafficHistory.class);
        var initial = model.getSnapshot().getValue();
        model.getSnapshot().observe(fragment.getViewLifecycleOwner(), new Observer<>() {
            private long generation = history.generation();
            private boolean started = initial != null && initial.nativeStarted();

            @Override
            public void onChanged(RouterSnapshot snapshot) {
                boolean running = snapshot != null && snapshot.nativeStarted();
                if (running != started || generation != history.generation()) {
                    started = running;
                    generation = history.generation();
                    changed.run();
                }
            }
        });
    }

    @Override
    public void onStart(@NonNull LifecycleOwner owner) {
        // LiveData need not redeliver unchanged connectivity on return.
        reset();
    }

    private void reset() {
        retire();
        if (Boolean.TRUE.equals(connected.getValue()))
            dialogs.openView();
        for (var button : pending.keySet())
            update(button);
    }

    @Override
    public void onStop(@NonNull LifecycleOwner owner) {
        retire();
    }

    @Override
    public void onDestroy(@NonNull LifecycleOwner owner) {
        retire();
        pending.clear();
    }

    private void retire() {
        window = null;
        dialogs.retireView();
    }

    UiDialogEpoch.Token token() {
        return dialogs.token();
    }

    boolean current(UiDialogEpoch.Token token) {
        return dialogs.isCurrent(token) && Boolean.TRUE.equals(connected.getValue())
                && fragment.isResumed() && !fragment.isStateSaved();
    }

    void bind(View button) {
        pending.put(button, null);
        update(button);
    }

    private void update(View button) {
        button.setEnabled(Boolean.TRUE.equals(connected.getValue()) && pending.get(button) == null);
    }

    boolean begin(UiDialogEpoch.Token token, View button) {
        if (!current(token) || !button.isEnabled() || !pending.containsKey(button)
                || pending.get(button) != null)
            return false;
        pending.put(button, token);
        update(button);
        return true;
    }

    // A reply from a retired session can release only its original
    // button. It cannot authorize a dialog or a follow-up command.
    boolean finish(UiDialogEpoch.Token token, View button) {
        if (token == null || token != pending.get(button))
            return false;
        pending.put(button, null);
        update(button);
        return current(token);
    }

    boolean owns(UiDialogEpoch.Token token, DialogInterface source) {
        return current(token) && source == window && window != null && window.isShowing();
    }

    void show(UiDialogEpoch.Token token, AlertDialog dialog) {
        if (!current(token))
            return;
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null)
            return;
        window = dialog;
        dialog.setOnDismissListener(ignored -> {
            dialogs.dismissed(registration);
            if (window == dialog)
                window = null;
        });
        dialog.show();
    }
}
