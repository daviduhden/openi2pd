/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

/**
 * Transient IRC workspace. Only a foreground user action can create a
 * client. The fragment owns the main-thread interface and releases it
 * on stop, independently of router and isolated service lifetimes.
 */
public final class IrcFragment extends Fragment {
    private FrameLayout root;
    private RouterViewModel model;
    private IrcForm form;
    private Session session;
    private final OnBackPressedCallback back = new OnBackPressedCallback(false) {
        @Override
        public void handleOnBackPressed() {
            if (session != null && session.ready())
                session.views.showChat();
        }
    };

    @NonNull
    @Override
    public View onCreateView(
            @NonNull LayoutInflater inflater, @Nullable ViewGroup parent, @Nullable Bundle saved) {
        root = new FrameLayout(requireContext());
        IrcForm.protect(root);
        return root;
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle saved) {
        super.onViewCreated(view, saved);
        UiAppearance.acquirePrivate(requireActivity(), this);
        if (!BuildConfig.WITH_IRC) {
            root.addView(UiFactory.body(requireContext(), getText(R.string.irc_unavailable)));
            return;
        }
        requireActivity().getOnBackPressedDispatcher().addCallback(getViewLifecycleOwner(), back);
        model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        model.getServiceConnected().observe(getViewLifecycleOwner(), connected -> {
            if (!Boolean.TRUE.equals(connected))
                routerChanged();
        });
        UiTransientDialogs.watchRouter(this, model, this::routerChanged);
    }

    @Override
    public void onStart() {
        super.onStart();
        if (BuildConfig.WITH_IRC)
            setup(0);
    }

    private void routerChanged() {
        if (session != null)
            session.ended(IrcClient.Failure.LOST);
    }

    private boolean foreground() {
        return root != null && getView() == root && isAdded() && isResumed() && !isStateSaved();
    }

    private boolean editing(IrcForm owner, View action) {
        return foreground() && session == null && form == owner && action.isAttachedToWindow()
                && action.isEnabled() && action.isShown();
    }

    // Keep an unsuccessful route editable while this view stays in
    // the foreground. Consent expires on every connection attempt.
    private void setup(@StringRes int result) {
        if (form == null) {
            var owner = new IrcForm(root);
            form = owner;
            owner.root.findViewById(R.id.irc_tunnel).setOnClickListener(v -> {
                if (!editing(owner, v))
                    return;
                var route = owner.route();
                if (route != null)
                    ApplicationTunnels.show(this, route);
            });
            owner.root.findViewById(R.id.irc_connect).setOnClickListener(v -> {
                if (editing(owner, v))
                    owner.connect(this::connect);
            });
        }
        root.removeAllViews();
        root.addView(form.root);
        if (result != 0)
            form.outcome(result);
    }

    private void connect(ApplicationRoute route, String nick, String channel, boolean plain) {
        var router = model.getSnapshot().getValue();
        if (!Boolean.TRUE.equals(model.getServiceConnected().getValue())
                || router == null || !router.nativeStarted()) {
            form.outcome(R.string.app_tunnel_unavailable);
            return;
        }
        var owner = new Session(route, nick, plain);
        session = owner;
        form.root.cancelPendingInputEvents();
        form.root.clearFocus();
        root.removeAllViews();
        root.addView(owner.views.root);
        if (!owner.client.start(route, nick, channel, plain))
            owner.ended(IrcClient.Failure.UNAVAILABLE);
    }

    // One callback identity per attempt. A stale completion cannot
    // clear a replacement form or submit against a later generation.
    private final class Session implements IrcClient.Listener, IrcViews.Actions {
        final IrcClient client = new IrcClient(IrcFragment.this, model, this);
        final IrcViews views;

        Session(ApplicationRoute route, String nick, boolean plain) {
            views = new IrcViews(root, route.destination(), nick, plain, this);
        }

        @Override
        public boolean ready() {
            return session == this && foreground();
        }

        @Override
        public void backToChat(boolean enabled) {
            if (session == this)
                back.setEnabled(enabled);
        }

        @Override
        public boolean submit(IrcClient.Snapshot view, String line) {
            return ready() && client.submit(view, line);
        }

        @Override
        public void changed(IrcClient.Snapshot view) {
            if (session != this)
                return;
            if (view.phase() == IrcClient.Phase.ONLINE)
                discardForm();
            views.changed(view);
        }

        @Override
        public void disconnect() {
            if (ready()) {
                discardForm();
                ended(IrcClient.Failure.STOPPED);
            }
        }

        @Override
        public void ended(IrcClient.Failure failure) {
            if (session != this)
                return;
            retire();
            int label = switch (failure) {
                case ROUTE -> R.string.irc_bad_route;
                case INVALID -> R.string.irc_invalid;
                case UNAVAILABLE -> R.string.irc_unavailable;
                case LOST -> R.string.irc_lost;
                case STOPPED -> R.string.irc_closed;
            };
            setup(label);
        }
    }

    private void discardForm() {
        if (form != null)
            form.clear();
        form = null;
    }

    private void retire() {
        var old = session;
        session = null;
        back.setEnabled(false);
        if (old != null) {
            old.client.close();
            old.views.clear();
        }
    }

    @Override
    public void onStop() {
        retire();
        discardForm();
        if (BuildConfig.WITH_IRC)
            root.removeAllViews();
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        retire();
        discardForm();
        root = null;
        model = null;
        UiAppearance.releasePrivate(requireActivity(), this);
        super.onDestroyView();
    }
}
