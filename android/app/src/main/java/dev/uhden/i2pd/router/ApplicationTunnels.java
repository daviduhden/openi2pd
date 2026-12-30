/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.view.View;

import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.snackbar.Snackbar;

/**
 * Opt-in setup for application listeners. One dialog owner per view keeps
 * the original screen and router session in charge of the entire review.
 * Reads never open sockets. A saved profile still needs an explicit reload.
 */
final class ApplicationTunnels {
    enum Profile { MAIL }

    private final Fragment fragment;
    private final RouterViewModel model;
    private final UiTransientDialogs dialogs;
    private Object writing;

    private ApplicationTunnels(Fragment owner) {
        fragment = owner;
        model = new ViewModelProvider(owner.requireActivity()).get(RouterViewModel.class);
        dialogs = new UiTransientDialogs(owner, model);
    }

    private static ApplicationTunnels forView(Fragment owner) {
        View view = owner.requireView();
        if (view.getTag(R.id.application_tunnels) instanceof ApplicationTunnels existing)
            return existing;
        var created = new ApplicationTunnels(owner);
        view.setTag(R.id.application_tunnels, created);
        return created;
    }

    static void show(Fragment owner, Profile profile) {
        switch (profile) {
            case MAIL -> forView(owner).mail();
        }
    }

    static void show(Fragment owner, ApplicationRoute route) {
        if (!ApplicationProfile.canManage(route)) {
            Snackbar.make(owner.requireView(), R.string.app_tunnel_custom, Snackbar.LENGTH_LONG)
                    .show();
            return;
        }
        forView(owner).review(new ApplicationProfile(route));
    }

    private UiDialogEpoch.Token ready() {
        var token = dialogs.token();
        var snapshot = model.getSnapshot().getValue();
        if (dialogs.current(token) && snapshot != null && snapshot.nativeStarted()) {
            if (writing == null)
                return token;
            Snackbar.make(fragment.requireView(), R.string.runtime_admin_control_busy,
                            Snackbar.LENGTH_LONG).show();
        } else {
            Snackbar.make(fragment.requireView(), R.string.app_tunnel_unavailable,
                            Snackbar.LENGTH_LONG).show();
        }
        return null;
    }

    // Review builders guard posted button clicks. Every new dialog
    // also needs its own capture policy before its first frame.
    private void present(UiDialogEpoch.Token token, AlertDialog dialog) {
        UiAppearance.protect(dialog);
        dialogs.show(token, dialog);
    }

    private void mail() {
        var token = ready();
        if (token == null)
            return;
        String[] labels = {fragment.getString(R.string.app_pop_route),
                fragment.getString(R.string.app_smtp_route)};
        present(token, UiFactory.review(fragment.requireContext())
                .setTitle(R.string.app_mail_routes)
                .setItems(labels, (window, index) -> {
                    if (dialogs.owns(token, window) && index >= 0 && index < labels.length)
                        review(new ApplicationProfile(index == 0 ? MailClient.Service.READ.route
                                                                  : MailClient.Service.SEND.route));
                })
                .setNegativeButton(R.string.action_cancel, null).create());
    }

    private void review(ApplicationProfile profile) {
        var token = ready();
        if (token == null)
            return;
        var progress = UiFactory.review(fragment.requireContext()).setTitle(profile.name())
                .setMessage(R.string.app_tunnel_reading)
                .setNegativeButton(R.string.action_cancel, null).create();
        present(token, progress);
        model.tunnelAdmin("profile", profile.name(), 0, saved -> {
            if (!dialogs.owns(token, progress))
                return;
            if (saved == null || saved.isEmpty()) {
                result(token, profile, R.string.app_tunnel_unavailable);
                return;
            }
            model.tunnelAdmin("app-route", profile.route().encode(), 0, ticket -> {
                if (!dialogs.owns(token, progress))
                    return;
                boolean listening = ApplicationRoute.ticket(ticket);
                if (!listening && !"".equals(ticket)) {
                    result(token, profile, R.string.app_tunnel_unavailable);
                    return;
                }
                confirm(token, profile, saved, listening);
            });
        });
    }

    private void confirm(UiDialogEpoch.Token token, ApplicationProfile profile, String saved,
            boolean listening) {
        var route = profile.route();
        var form = UiFactory.review(fragment.requireContext()).setTitle(profile.name());
        String address = "127.0.0.1:" + route.local() + " → " + route.destination()
                + ":" + route.remote();
        String status = fragment.getString(listening ? R.string.app_tunnel_live
                                                     : R.string.app_tunnel_inactive);
        var item = profile.offer(saved, listening);
        if (item == null) {
            form.setMessage(address + "\n\n" + status + "\n\n"
                                    + fragment.getString(R.string.app_tunnel_custom))
                    .setPositiveButton(android.R.string.ok, null);
        } else {
            boolean create = item.revision() == 0;
            form.setMessage(address + "\n\n" + status + "\n\n" + fragment.getString(
                                create ? R.string.app_tunnel_consent : R.string.app_tunnel_retire))
                    .setNegativeButton(R.string.action_cancel, null)
                    .setPositiveButton(create ? R.string.app_tunnel_save : R.string.app_tunnel_remove,
                            (window, ignored) -> {
                                if (writing != null || !dialogs.owns(token, window))
                                    return;
                                // The same foreground token can own several
                                // successive edits, each with its own reply.
                                var request = new Object();
                                writing = request;
                                model.tunnelAdmin(create ? "save" : "retire", item.encode(), 0,
                                        outcome -> {
                                            if (writing != request)
                                                return;
                                            writing = null;
                                            if (dialogs.current(token))
                                                result(token, profile, outcomeLabel(create, outcome));
                                        });
                            });
        }
        present(token, form.create());
    }

    static int outcomeLabel(boolean create, String outcome) {
        return switch (outcome == null ? "" : outcome) {
            case "ok" -> create ? R.string.profile_saved : R.string.runtime_admin_control_applied;
            case "accepted" -> R.string.runtime_admin_control_queued;
            case "busy" -> R.string.runtime_admin_control_busy;
            case "invalid" -> R.string.runtime_admin_control_invalid;
            default -> R.string.admin_unknown;
        };
    }

    private void result(UiDialogEpoch.Token token, ApplicationProfile profile, int message) {
        AlertDialog dialog = UiFactory.review(fragment.requireContext()).setTitle(profile.name())
                .setMessage(message).setPositiveButton(android.R.string.ok, null).create();
        present(token, dialog);
    }
}
