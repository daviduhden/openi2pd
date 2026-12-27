/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RuntimeAdminFragment.
 *
 * Material admin screen: tunnel control, bounded reseed,
 * live router controls and in-memory router bans.
 * Every action is a closed typed command through RouterViewModel's
 * worker-backed bridge; the screen never reads keys, filesystem paths
 * or URLs.
 *
 */

package dev.uhden.i2pd.router;

import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

/**
 * Bounded runtime administration.
 *
 * <p>Every control maps to a closed typed command through the
 * service-owned bridge: paginated tunnel inventory and start/stop or
 * batch actions, tunnel configuration preview/apply, listener TLS and
 * certificate inspection, HTTP agent/gzip policy, router
 * directory/pool previews, managed tunnel profiles, temporary lease
 * review, local reseed import/export/cancel, live
 * transit/bandwidth/share setters and in-memory router bans. Live
 * setters never write persisted configuration. There is no generic
 * admin entry point, free-form option or arbitrary path argument. Only
 * typed command fields, bounded tickets and user-picked content URIs
 * cross Binder; results arrive as closed native outcome tokens rendered
 * as localized text.</p>
 *
 * <p>Main thread only. Callbacks capture {@link #generation} and a
 * dialog token so a result from a destroyed view or old session is
 * dropped. Dialog clicks recheck the single-flight mutation gate;
 * {@link #onDestroyView()} revokes dialog authority and increments the
 * generation before releasing the view.</p>
 */
public final class RuntimeAdminFragment extends Fragment {
    /* Bounds shared with the native bridge. */
    private static final int MAX_ROUTER_HASH = RuntimeAdminPolicy.MAX_ROUTER_HASH;

    private RouterViewModel model;
    private TextView status;
    private TextView reseedStatus;
    private TextView banStatus;
    private String watchedBan = "";
    private int banGeneration;
    private LinearLayout rows;
    private LinearLayout serviceRows;
    private TextView sybilStatus;
    private LinearLayout sybilRows;
    private boolean busy;
    private final java.util.Map<String, RuntimeAdminPolicy.Entry> marked =
            new java.util.LinkedHashMap<>();
    private int serviceOffset, pageGeneration;
    private int servicesGeneration, sybilGeneration;
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    /**
     * View generation. Command and read callbacks run after their JNI
     * call has returned, so each one captures the current value and is
     * dropped once {@link #onDestroyView()} has incremented it; a stale
     * outcome is therefore never shown on a detached view or applied to
     * a recreated screen.
     */
    private int generation;
    private int leasePicker = -1;
    private final androidx.activity.result.ActivityResultLauncher<String[]> leaseSource =
            registerForActivityResult(
                    new androidx.activity.result.contract.ActivityResultContracts.OpenDocument(),
                    source -> {
                        int expected = leasePicker;
                        leasePicker = -1;
                        if (source == null || generation != expected || !isAdded()
                                || status == null)
                            return;
                        var token = dialogs.token();
                        showDialog(token,
                                new MaterialAlertDialogBuilder(requireContext())
                                        .setTitle(R.string.lease_import)
                                        .setMessage(R.string.lease_confirm)
                                        .setNegativeButton(R.string.action_cancel, null)
                                        .setPositiveButton(R.string.lease_import,
                                                (dialog, which) -> {
                                                    if (!maySubmitDialog(token))
                                                        return;
                                                    busy = true;
                                                    model.importLease(source,
                                                            result -> policyResult(token, result));
                                                }),
                                true);
                    });
    private int exportGeneration = -1;
    private final androidx.activity.result.ActivityResultLauncher<String> reseedTarget =
            registerForActivityResult(
                    new androidx.activity.result.contract.ActivityResultContracts.CreateDocument(
                            "application/zip"),
                    target -> {
                        int expected = exportGeneration;
                        exportGeneration = -1;
                        if (target == null || !isAdded() || status == null
                                || generation != expected)
                            return;
                        var token = dialogs.token();
                        if (!maySubmitDialog(token))
                            return;
                        busy = true;
                        model.exportReseed(target, outcome -> {
                            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                return;
                            busy = false;
                            status.setText("ok".equals(outcome) ? R.string.am_reseed_saved
                                                                  : R.string.am_reseed_failure);
                        });
                    });
    private int importGeneration = -1;
    private boolean readingBundle;
    private final androidx.activity.result.ActivityResultLauncher<String[]> signedBundle =
            registerForActivityResult(
                    new androidx.activity.result.contract.ActivityResultContracts.OpenDocument(),
                    source -> {
                        int expected = importGeneration;
                        importGeneration = -1;
                        if (source == null || !isAdded() || status == null
                                || generation != expected)
                            return;
                        var token = dialogs.token();
                        if (!maySubmitDialog(token))
                            return;
                        showDialog(token,
                                new MaterialAlertDialogBuilder(requireContext())
                                        .setTitle(R.string.local_su3)
                                        .setMessage(R.string.local_su3_confirm)
                                        .setNegativeButton(R.string.action_cancel, null)
                                        .setPositiveButton(R.string.local_su3, (dialog, which) -> {
                                            if (!maySubmitDialog(token))
                                                return;
                                            readingBundle = true;
                                            model.importReseed(source, outcome -> {
                                                if (!isAdded() || generation != expected
                                                        || status == null)
                                                    return;
                                                readingBundle = false;
                                                status.setText(reseedOutcomeLabel(outcome));
                                                refresh();
                                            });
                                        }));
                    });

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle state) {
        dialogs.openView();
        model = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        ScrollView scroll = column.scroll();
        LinearLayout content = column.content();

        TextView bounds = new TextView(requireContext());
        bounds.setText(R.string.runtime_admin_bounds);
        content.addView(bounds);

        status = new TextView(requireContext());
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        content.addView(status);

        content.addView(sectionTitle(R.string.runtime_admin_tunnels_title));
        TextView tunnelHint = new TextView(requireContext());
        tunnelHint.setText(R.string.runtime_admin_tunnels_hint);
        content.addView(tunnelHint);
        MaterialButton refresh = UiFactory.button(requireContext());
        refresh.setText(R.string.address_book_refresh);
        refresh.setOnClickListener(ignored -> refresh());
        content.addView(refresh);
        MaterialButton preview = UiFactory.button(requireContext());
        preview.setText(R.string.tunnel_reload_preview);
        preview.setOnClickListener(ignored -> reload(dialogs.token(), "preview", 0, true, 0));
        content.addView(preview);
        var pools = UiFactory.button(requireContext());
        pools.setText(R.string.pool_title);
        pools.setOnClickListener(v -> readPools(dialogs.token(), 0));
        content.addView(pools);
        var directory = UiFactory.button(requireContext());
        directory.setText(R.string.am_directory_title);
        directory.setOnClickListener(v -> routerFilters(dialogs.token()));
        content.addView(directory);
        content.addView(policyButton(R.string.policy_http_reload, "http-reload"));
        content.addView(policyButton(R.string.policy_sam_reload, "sam-reload"));
        content.addView(policyButton(R.string.policy_block_reload, "block-reload"));
        MaterialButton manage = UiFactory.button(requireContext());
        manage.setText(R.string.profile_manage);
        manage.setOnClickListener(ignored -> lookupProfile(dialogs.token()));
        content.addView(manage);
        var gzip = UiFactory.button(requireContext());
        gzip.setText(R.string.service_gzip_main);
        gzip.setOnClickListener(
                v -> showGzip(dialogs.token(), "main", getString(R.string.service_gzip_main)));
        content.addView(gzip);
        var agents = UiFactory.button(requireContext());
        agents.setText(R.string.service_agent_main);
        agents.setOnClickListener(
                v -> showAgents(dialogs.token(), "main", getString(R.string.service_agent_main)));
        content.addView(agents);
        rows = new LinearLayout(requireContext());
        rows.setOrientation(LinearLayout.VERTICAL);
        content.addView(rows);

        content.addView(sectionTitle(R.string.lease_title));
        var grant = UiFactory.button(requireContext());
        grant.setText(R.string.lease_import);
        grant.setOnClickListener(v -> {
            if (busy || leasePicker != -1)
                return;
            leasePicker = generation;
            try {
                leaseSource.launch(new String[] {"*/*"});
            } catch (RuntimeException unavailable) {
                leasePicker = -1;
                status.setText(R.string.runtime_admin_control_failed);
            }
        });
        content.addView(grant);
        var review = UiFactory.button(requireContext());
        review.setText(R.string.lease_review);
        review.setOnClickListener(v -> reviewAccess(dialogs.token()));
        content.addView(review);

        content.addView(sectionTitle(R.string.runtime_admin_reseed_title));
        reseedStatus = new TextView(requireContext());
        content.addView(reseedStatus);
        MaterialButton reseed = UiFactory.button(requireContext());
        reseed.setText(R.string.runtime_admin_reseed_now);
        reseed.setOnClickListener(ignored -> confirmReseed());
        content.addView(reseed);
        MaterialButton local = UiFactory.button(requireContext());
        local.setText(R.string.local_su3);
        local.setOnClickListener(ignored -> {
            if (busy || readingBundle || importGeneration != -1)
                return;
            importGeneration = generation;
            try {
                signedBundle.launch(new String[] {"*/*"});
            } catch (RuntimeException unavailable) {
                importGeneration = -1;
                status.setText(R.string.runtime_admin_control_failed);
            }
        });
        content.addView(local);
        var cancelReseed = UiFactory.button(requireContext());
        cancelReseed.setText(R.string.am_reseed_cancel);
        cancelReseed.setOnClickListener(v -> cancelReseed(dialogs.token()));
        content.addView(cancelReseed);
        var exportZip = UiFactory.button(requireContext());
        exportZip.setText(R.string.am_reseed_export);
        exportZip.setOnClickListener(v -> {
            var token = dialogs.token();
            if (!maySubmitDialog(token) || exportGeneration != -1)
                return;
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setMessage(R.string.zip_disclosure)
                            .setNegativeButton(R.string.action_cancel, null)
                            .setPositiveButton(R.string.am_reseed_export, (dialog, which) -> {
                                if (!maySubmitDialog(token) || exportGeneration != -1)
                                    return;
                                exportGeneration = generation;
                                try {
                                    reseedTarget.launch("i2preseed.zip");
                                } catch (RuntimeException unavailable) {
                                    exportGeneration = -1;
                                    status.setText(R.string.am_reseed_failure);
                                }
                            }));
        });
        content.addView(exportZip);

        content.addView(sectionTitle(R.string.runtime_admin_controls_title));
        TextView controlsHint = new TextView(requireContext());
        controlsHint.setText(R.string.runtime_admin_controls_hint);
        content.addView(controlsHint);
        MaterialButton transit = UiFactory.button(requireContext());
        transit.setText(R.string.runtime_admin_transit_action);
        transit.setOnClickListener(ignored -> transitDialog(true));
        content.addView(transit);
        MaterialButton nonTransit = UiFactory.button(requireContext());
        nonTransit.setText(R.string.runtime_admin_nontransit_action);
        nonTransit.setOnClickListener(ignored -> transitDialog(false));
        content.addView(nonTransit);
        MaterialButton bandwidth = UiFactory.button(requireContext());
        bandwidth.setText(R.string.runtime_admin_bandwidth_action);
        bandwidth.setOnClickListener(ignored -> bandwidthDialog());
        content.addView(bandwidth);
        MaterialButton share = UiFactory.button(requireContext());
        share.setText(R.string.runtime_admin_share_action);
        share.setOnClickListener(ignored -> shareDialog());
        content.addView(share);

        content.addView(sectionTitle(R.string.runtime_admin_services_title));
        TextView servicesHint = new TextView(requireContext());
        servicesHint.setText(R.string.runtime_admin_services_hint);
        content.addView(servicesHint);
        serviceRows = new LinearLayout(requireContext());
        serviceRows.setOrientation(LinearLayout.VERTICAL);
        content.addView(serviceRows);

        content.addView(sectionTitle(R.string.runtime_admin_sybil_title));
        TextView sybilHint = new TextView(requireContext());
        sybilHint.setText(R.string.runtime_admin_sybil_hint);
        content.addView(sybilHint);
        sybilStatus = new TextView(requireContext());
        sybilStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        content.addView(sybilStatus);
        MaterialButton runSybil = UiFactory.button(requireContext());
        runSybil.setText(R.string.runtime_admin_sybil_run);
        runSybil.setOnClickListener(ignored -> confirmSybilRun(false));
        content.addView(runSybil);
        MaterialButton runSybilAll = UiFactory.button(requireContext());
        runSybilAll.setText(R.string.runtime_admin_sybil_run_all);
        runSybilAll.setOnClickListener(ignored -> confirmSybilRun(true));
        content.addView(runSybilAll);
        sybilRows = new LinearLayout(requireContext());
        sybilRows.setOrientation(LinearLayout.VERTICAL);
        content.addView(sybilRows);

        content.addView(sectionTitle(R.string.runtime_admin_bans_title));
        TextView banHint = new TextView(requireContext());
        banHint.setText(R.string.runtime_admin_bans_hint);
        content.addView(banHint);
        banStatus = new TextView(requireContext());
        content.addView(banStatus);
        MaterialButton ban = UiFactory.button(requireContext());
        ban.setText(R.string.runtime_admin_ban_action);
        ban.setOnClickListener(ignored -> banDialog(true));
        content.addView(ban);
        MaterialButton unban = UiFactory.button(requireContext());
        unban.setText(R.string.runtime_admin_unban_action);
        unban.setOnClickListener(ignored -> banDialog(false));
        content.addView(unban);

        return scroll;
    }

    @Override
    public void onResume() {
        super.onResume();
        refresh();
    }

    @Override
    public void onDestroyView() {
        dialogs.retireView();
        marked.clear();
        ++generation;
        readingBundle = false;
        busy = false;
        rows = null;
        serviceRows = null;
        sybilStatus = null;
        sybilRows = null;
        status = null;
        reseedStatus = null;
        banStatus = null;
        watchedBan = "";
        ++banGeneration;
        ++servicesGeneration;
        ++sybilGeneration;
        super.onDestroyView();
    }

    private TextView sectionTitle(int label) {
        TextView title = new TextView(requireContext());
        title.setText(label);
        title.setPadding(0, getResources().getDimensionPixelSize(R.dimen.margin_small), 0, 0);
        return title;
    }

    /*
     * Refresh tunnel page, optional ban watch and reseed status. Each
     * callback is fenced by the view generation so a late reply cannot
     * touch a detached view or a recreated screen.
     */
    private void refresh() {
        if (status == null) {
            return;
        }
        int expected = generation;
        readPage(serviceOffset);
        readRuntimeServices();
        readSybil();
        if (!watchedBan.isEmpty())
            readBanStatus();
        model.readReseedStatus(response -> {
            if (expected != generation || reseedStatus == null || !isAdded()) {
                return;
            }
            renderReseed(response);
        });
    }

    private void cancelReseed(UiDialogEpoch.Token token) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("reseed-job", "0", 0, ticket -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            if (ticket == null || !ticket.matches("(read-)?[a-f0-9]{32}")) {
                status.setText(R.string.reseed_no_job);
                return;
            }
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setMessage(R.string.am_reseed_cancel_confirm)
                            .setNegativeButton(R.string.action_cancel, null)
                            .setPositiveButton(android.R.string.ok, (d, w) -> {
                                if (!maySubmitDialog(token))
                                    return;
                                busy = true;
                                model.tunnelAdmin("reseed-cancel", ticket, 0, result -> {
                                    if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                        return;
                                    policyResult(token, result);
                                    refresh();
                                });
                            }));
        });
    }

    private MaterialButton policyButton(int label, String action) {
        MaterialButton button = UiFactory.button(requireContext());
        button.setText(label);
        button.setOnClickListener(ignored -> {
            var token = dialogs.token();
            if (!maySubmitDialog(token))
                return;
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setMessage(label)
                            .setNegativeButton(R.string.action_cancel, null)
                            .setPositiveButton(android.R.string.ok, (dialog, which) -> {
                                if (!maySubmitDialog(token))
                                    return;
                                busy = true;
                                model.tunnelAdmin(
                                        action, "0", 0, result -> policyResult(token, result));
                            }));
        });
        return button;
    }

    private void policyResult(UiDialogEpoch.Token token, String result) {
        if (!dialogs.isCurrent(token) || status == null || !isAdded())
            return;
        busy = false;
        status.setText(controlOutcomeLabel(result));
    }

    /*
     * Fetch bounded protocol-service rows and the latest Sybil summary.
     * Each read is fenced by the view generation and a per-section
     * request counter so a late reply cannot overwrite a newer refresh.
     */
    private void readRuntimeServices() {
        if (status == null || serviceRows == null)
            return;
        int expected = generation;
        int request = ++servicesGeneration;
        model.tunnelAdmin("runtime-services", "0", 0, response -> {
            if (expected != generation || request != servicesGeneration || status == null
                    || serviceRows == null || !isAdded())
                return;
            renderRuntimeServices(RuntimeAdminPolicy.parseRuntimeServices(response));
        });
    }

    private void readSybil() {
        if (status == null || sybilStatus == null || sybilRows == null)
            return;
        int expected = generation;
        int request = ++sybilGeneration;
        model.tunnelAdmin(
                "sybil", Integer.toString(RuntimeAdminPolicy.MAX_SYBIL_ROWS), 0, response -> {
                    if (expected != generation || request != sybilGeneration || status == null
                            || sybilStatus == null || sybilRows == null || !isAdded())
                        return;
                    renderSybil(RuntimeAdminPolicy.parseSybil(response));
                });
    }

    private void renderRuntimeServices(
            java.util.List<RuntimeAdminPolicy.RuntimeServiceState> services) {
        if (serviceRows == null || status == null || !isAdded())
            return;
        serviceRows.removeAllViews();
        if (services.isEmpty()) {
            TextView unavailable = new TextView(requireContext());
            unavailable.setText(R.string.runtime_admin_services_unavailable);
            serviceRows.addView(unavailable);
            return;
        }
        for (var service : services) {
            LinearLayout row = new LinearLayout(requireContext());
            row.setOrientation(LinearLayout.VERTICAL);
            TextView label = new TextView(requireContext());
            String name = serviceLabel(service.id());
            label.setText(getString(R.string.runtime_admin_service_row, name,
                    getString(service.running() ? R.string.runtime_admin_state_running
                                                : R.string.runtime_admin_state_stopped),
                    getString(service.configured() ? R.string.value_yes : R.string.value_no)));
            row.addView(label);
            MaterialButton toggle = UiFactory.button(requireContext());
            boolean start = !service.running();
            toggle.setText(start ? R.string.runtime_admin_service_start
                                 : R.string.runtime_admin_service_stop);
            toggle.setOnClickListener(ignored -> confirmServiceToggle(service.id(), start));
            row.addView(toggle);
            serviceRows.addView(row);
        }
    }

    private static String serviceLabel(String id) {
        return switch (id == null ? "" : id) {
            case "sam" -> "SAM";
            case "bob" -> "BOB";
            case "i2cp" -> "I2CP";
            case "i2pcontrol" -> "I2PControl";
            default -> "?";
        };
    }

    private void confirmServiceToggle(String id, boolean enabled) {
        var token = dialogs.token();
        if (!maySubmitDialog(token) || status == null)
            return;
        String operand = id + (enabled ? " on" : " off");
        if (!RuntimeAdminPolicy.validServiceSet(operand)) {
            status.setText(R.string.runtime_admin_control_invalid);
            return;
        }
        String name = serviceLabel(id);
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(name)
                        .setMessage(getString(enabled ? R.string.runtime_admin_service_start_confirm
                                                      : R.string.runtime_admin_service_stop_confirm,
                                name))
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(enabled ? R.string.runtime_admin_service_start
                                                   : R.string.runtime_admin_service_stop,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(token))
                                        return;
                                    busy = true;
                                    int expected = generation;
                                    model.tunnelAdmin("service-set", operand, 0, outcome -> {
                                        if (!dialogs.isCurrent(token) || expected != generation
                                                || status == null || !isAdded())
                                            return;
                                        busy = false;
                                        status.setText(serviceOutcomeLabel(outcome));
                                        readRuntimeServices();
                                    });
                                }));
    }

    private int serviceOutcomeLabel(String outcome) {
        return switch (outcome == null ? "" : outcome) {
            case "started" -> R.string.runtime_admin_service_started;
            case "stopped" -> R.string.runtime_admin_service_stopped;
            case "already-running" -> R.string.runtime_admin_service_running;
            case "already-stopped" -> R.string.runtime_admin_service_already_stopped;
            case "invalid" -> R.string.runtime_admin_control_invalid;
            case "busy" -> R.string.runtime_admin_control_busy;
            case "unavailable" -> R.string.value_unknown;
            default -> R.string.runtime_admin_service_failed;
        };
    }

    private void renderSybil(RuntimeAdminPolicy.SybilStatus sybil) {
        if (sybilStatus == null || sybilRows == null || status == null || !isAdded())
            return;
        sybilRows.removeAllViews();
        if (sybil == null || !sybil.available()) {
            sybilStatus.setText(R.string.runtime_admin_sybil_unavailable);
            return;
        }
        StringBuilder text = new StringBuilder();
        text.append(getString(R.string.runtime_admin_sybil_flags,
                getString(sybil.enabled() ? R.string.value_yes : R.string.value_no),
                getString(sybil.running() ? R.string.value_yes : R.string.value_no),
                getString(sybil.blocking() ? R.string.value_yes : R.string.value_no)));
        text.append('\n').append(getString(R.string.runtime_admin_sybil_report,
                getString(sybil.haveReport() ? R.string.value_yes : R.string.value_no),
                sybil.entries(), sybil.overThreshold(), sybil.threshold()));
        if (sybil.truncated()) {
            text.append('\n').append(getString(R.string.runtime_admin_sybil_truncated));
        }
        sybilStatus.setText(text);
        if (sybil.rows().isEmpty()) {
            TextView empty = new TextView(requireContext());
            empty.setText(R.string.runtime_admin_sybil_empty);
            sybilRows.addView(empty);
            return;
        }
        for (var entry : sybil.rows()) {
            TextView row = new TextView(requireContext());
            String reasons = String.join("\n", entry.reasons());
            if (reasons.isEmpty()) {
                row.setText(getString(
                        R.string.runtime_admin_sybil_entry, entry.hash(), entry.points()));
            } else {
                row.setText(getString(R.string.runtime_admin_sybil_entry_reasons, entry.hash(),
                        entry.points(), reasons));
            }
            sybilRows.addView(row);
        }
    }

    private void confirmSybilRun(boolean includeAll) {
        var token = dialogs.token();
        if (!maySubmitDialog(token) || status == null)
            return;
        int title = includeAll ? R.string.runtime_admin_sybil_run_all
                               : R.string.runtime_admin_sybil_run;
        int message = includeAll ? R.string.runtime_admin_sybil_run_all_confirm
                                 : R.string.runtime_admin_sybil_run_confirm;
        String operand = includeAll ? "all" : "0";
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(title)
                        .setMessage(message)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(title, (dialog, which) -> {
                            if (!maySubmitDialog(token))
                                return;
                            busy = true;
                            int expected = generation;
                            model.tunnelAdmin("sybil-run", operand, 0, outcome -> {
                                if (!dialogs.isCurrent(token) || expected != generation
                                        || status == null || !isAdded())
                                    return;
                                busy = false;
                                status.setText(sybilOutcomeLabel(outcome));
                                readSybil();
                            });
                        }));
    }

    private int sybilOutcomeLabel(String outcome) {
        return switch (outcome == null ? "" : outcome) {
            case "started" -> R.string.runtime_admin_sybil_started;
            case "already-running" -> R.string.runtime_admin_sybil_running;
            case "disabled" -> R.string.runtime_admin_sybil_disabled;
            case "busy" -> R.string.runtime_admin_control_busy;
            case "invalid" -> R.string.runtime_admin_control_invalid;
            case "unavailable" -> R.string.value_unknown;
            default -> R.string.runtime_admin_sybil_failed;
        };
    }

    private static String expiryUtc(String seconds) {
        try {
            return java.time.Instant.ofEpochSecond(Long.parseLong(seconds)).toString();
        } catch (NumberFormatException | java.time.DateTimeException unknown) {
            return seconds;
        }
    }

    private void reviewAccess(UiDialogEpoch.Token token) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.leaseAccess("list", raw -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var entries = RuntimeAdminPolicy.accessList(raw);
            if (entries == null || entries.isEmpty()) {
                status.setText(entries == null ? R.string.runtime_admin_control_failed
                                               : R.string.lease_empty);
                return;
            }
            String[] labels = new String[entries.size()];
            for (int i = 0; i < labels.length; ++i) {
                var item = entries.get(i);
                labels[i] = item.alias() + " · " + item.mode() + "\n"
                        + getString(R.string.lease_expiry, expiryUtc(item.expires()));
            }
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setTitle(R.string.lease_review)
                            .setNegativeButton(R.string.action_cancel, null)
                            .setItems(labels,
                                    (ignored, index) -> {
                                        if (!maySubmitDialog(token) || index < 0
                                                || index >= entries.size())
                                            return;
                                        var item = entries.get(index);
                                        showDialog(token,
                                                new MaterialAlertDialogBuilder(requireContext())
                                                        .setTitle(item.alias())
                                                        .setMessage(R.string.lease_revoke_confirm)
                                                        .setNegativeButton(
                                                                R.string.action_cancel, null)
                                                        .setPositiveButton(R.string.lease_revoke,
                                                                (dialog, which) -> {
                                                                    if (!maySubmitDialog(token))
                                                                        return;
                                                                    busy = true;
                                                                    model.leaseAccess(item.ticket(),
                                                                            result
                                                                            -> policyResult(
                                                                                    token, result));
                                                                }),
                                                true);
                                    }),
                    true);
        });
    }

    /*
     * Fetch one 16-row tunnel page. The page generation fence drops an
     * older response when the user pages again; an empty out-of-range
     * page falls back to offset zero.
     */
    private void readPage(int offset) {
        int expected = generation;
        int request = ++pageGeneration;
        model.tunnelAdmin("list", Integer.toString(offset), 0, response -> {
            if (request != pageGeneration || expected != generation || rows == null
                    || status == null || !isAdded())
                return;
            rows.removeAllViews();
            var page = RuntimeAdminPolicy.inventory(response, offset);
            if (page == null) {
                status.setText(R.string.tunnel_reload_unavailable);
                return;
            }
            if (offset > 0 && offset >= page.total()) {
                readPage(0);
                return;
            }
            serviceOffset = offset;
            renderTunnels(page);
        });
    }

    /*
     * Render one page of public tunnel rows. Buttons are enabled from
     * frozen entry state, ticket-bearing actions stay session-scoped,
     * and marked batch selections retain only rows captured under the
     * same page data. Public labels are display-only and never become
     * command operands.
     */
    private void renderTunnels(RuntimeAdminPolicy.Inventory page) {
        if (serviceOffset > 0) {
            var previous = UiFactory.button(requireContext());
            previous.setText(R.string.torrent_previous_page);
            previous.setOnClickListener(v -> readPage(serviceOffset - 16));
            rows.addView(previous);
        }
        var eligible = new java.util.ArrayList<RuntimeAdminPolicy.Entry>();
        for (var service : page.services())
            if (service.controllable())
                eligible.add(service);
        if (!eligible.isEmpty() || !marked.isEmpty()) {
            var batch = UiFactory.button(requireContext());
            batch.setText(R.string.service_group);
            batch.setOnClickListener(v -> chooseGroup(dialogs.token(), eligible));
            rows.addView(batch);
            var clear = UiFactory.button(requireContext());
            clear.setText(R.string.service_clear);
            clear.setOnClickListener(v -> marked.clear());
            rows.addView(clear);
        }
        for (var service : page.services()) {
            LinearLayout row = new LinearLayout(requireContext());
            row.setOrientation(LinearLayout.VERTICAL);
            TextView label = new TextView(requireContext());
            label.setText(
                    getString(R.string.runtime_admin_tunnel_row, service.name(), service.kind(),
                            getString(service.running() ? R.string.runtime_admin_state_running
                                                        : R.string.runtime_admin_state_stopped)));
            int warning = switch (service.offline()) {
                case "soon" -> R.string.offline_soon;
                case "urgent" -> R.string.offline_urgent;
                case "expired" -> R.string.offline_expired;
                default -> 0;
            };
            if (warning != 0)
                label.append("\n" + getString(warning));
            if (service.postDenied() >= 0)
                label.append("\n" + getString(R.string.service_post_denied, service.postDenied()));
            if (!service.demand().isEmpty()) {
                int target = switch (service.demand()) {
                    case "suspended" -> R.string.torrent_idle_suspended;
                    case "reduced" -> R.string.torrent_idle_reduced;
                    default -> R.string.torrent_idle_active;
                };
                label.append("\n" + getString(target));
            }
            if (!service.local().isEmpty())
                label.append("\n" + service.local());
            row.addView(label);
            String address = RuntimeAdminPolicy.publicAddress(service);
            if (!address.isEmpty()) {
                var text = new TextView(requireContext());
                text.setText(address);
                text.setTextIsSelectable(true);
                row.addView(text);
                var share = UiFactory.button(requireContext());
                share.setText(R.string.service_qr);
                share.setOnClickListener(v -> showAddress(dialogs.token(), service));
                row.addView(share);
            }
            if ("httpproxy".equals(service.kind())) {
                var agents = UiFactory.button(requireContext());
                agents.setText(R.string.service_agent);
                agents.setOnClickListener(
                        v -> showAgents(dialogs.token(), service.ticket(), service.name()));
                row.addView(agents);
            }
            if (service.kind().matches("httpproxy|http|httpbidirserver")) {
                var gzip = UiFactory.button(requireContext());
                gzip.setText(R.string.service_gzip);
                gzip.setOnClickListener(
                        v -> showGzip(dialogs.token(), service.ticket(), service.name()));
                row.addView(gzip);
            }
            boolean backend = service.kind().matches("server|http|httpbidirserver|irc");
            if (backend || service.kind().equals("tlsclient")
                    || service.kind().equals("tlsircclient")) {
                var inspect = UiFactory.button(requireContext());
                inspect.setText(backend ? R.string.backend_tls : R.string.service_certificate);
                inspect.setOnClickListener(v -> showCertificate(dialogs.token(), service, backend));
                row.addView(inspect);
            }
            if (service.kind().equals("torrents")) {
                var open = UiFactory.button(requireContext());
                open.setText(R.string.torrent_title);
                open.setOnClickListener(v -> {
                    if (getActivity() instanceof MainActivity main)
                        main.openTransfers();
                });
                row.addView(open);
                rows.addView(row);
                continue;
            }
            LinearLayout actions = new LinearLayout(requireContext());
            actions.setOrientation(LinearLayout.HORIZONTAL);
            MaterialButton start = UiFactory.button(requireContext());
            start.setText(R.string.runtime_admin_tunnel_start);
            start.setContentDescription(
                    getString(R.string.runtime_admin_tunnel_start_named, service.name()));
            start.setEnabled(service.controllable() && !service.running());
            start.setOnClickListener(ignored -> confirmTunnel(service, true));
            actions.addView(start);
            MaterialButton stop = UiFactory.button(requireContext());
            stop.setText(R.string.runtime_admin_tunnel_stop);
            stop.setContentDescription(
                    getString(R.string.runtime_admin_tunnel_stop_named, service.name()));
            stop.setEnabled(service.controllable() && service.running());
            stop.setOnClickListener(ignored -> confirmTunnel(service, false));
            actions.addView(stop);
            row.addView(actions);
            rows.addView(row);
        }
        if (serviceOffset + 16 < page.total()) {
            var next = UiFactory.button(requireContext());
            next.setText(R.string.torrent_next_page);
            next.setOnClickListener(v -> readPage(serviceOffset + 16));
            rows.addView(next);
        }
        if (page.services().isEmpty()) {
            TextView empty = new TextView(requireContext());
            empty.setText(R.string.runtime_admin_tunnels_empty);
            rows.addView(empty);
        }
    }

    /** Render one public label locally, including the QR quiet zone. */
    static android.graphics.Bitmap addressCode(RuntimeAdminPolicy.Entry service) {
        String address = RuntimeAdminPolicy.publicAddress(service);
        if (address.isEmpty())
            return null;
        try {
            var bits = new com.google.zxing.qrcode.QRCodeWriter().encode(
                    address, com.google.zxing.BarcodeFormat.QR_CODE, 384, 384);
            int width = bits.getWidth();
            int height = bits.getHeight();
            int[] pixels = new int[width * height];
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                    pixels[y * width + x] = bits.get(x, y) ? android.graphics.Color.BLACK
                                                           : android.graphics.Color.WHITE;
            return android.graphics.Bitmap.createBitmap(
                    pixels, width, height, android.graphics.Bitmap.Config.ARGB_8888);
        } catch (com.google.zxing.WriterException | IllegalArgumentException unavailable) {
            return null;
        }
    }

    /*
     * Public server address dialog: QR, selectable full address and
     * asynchronous RandomArt/Identicon aids. Visual patterns are aids
     * only, not proof; both responses reuse the worker-backed review
     * path, and callbacks keep the dialog token and view generation.
     */
    private void showAddress(UiDialogEpoch.Token token, RuntimeAdminPolicy.Entry service) {
        if (!maySubmitDialog(token))
            return;
        String address = RuntimeAdminPolicy.publicAddress(service);
        String ticket = service.ticket();
        if (address.isEmpty() || ticket == null || !ticket.matches("[0-9a-f]{32}")) {
            status.setText(R.string.tunnel_reload_unavailable);
            return;
        }
        var image = addressCode(service);
        if (image == null) {
            status.setText(R.string.tunnel_reload_unavailable);
            return;
        }
        final int expected = generation;
        UiFactory.Column column = UiFactory.scrollingColumn(requireContext());
        LinearLayout content = column.content();
        TextView addressView = new TextView(requireContext());
        addressView.setText(address);
        addressView.setTextIsSelectable(true);
        content.addView(addressView);
        var qr = new android.widget.ImageView(requireContext());
        qr.setAdjustViewBounds(true);
        qr.setContentDescription(address);
        qr.setImageBitmap(image);
        content.addView(qr);

        content.addView(sectionTitle(R.string.identity_icon_title));
        IdenticonView icon = new IdenticonView(requireContext());
        icon.setContentDescription(getString(R.string.identity_icon_accessibility, address));
        icon.setVisibility(View.GONE);
        content.addView(icon,
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT));
        TextView iconStatus = new TextView(requireContext());
        content.addView(iconStatus);

        content.addView(sectionTitle(R.string.identity_art_title));
        TextView artHint = new TextView(requireContext());
        artHint.setText(R.string.identity_art_hint);
        content.addView(artHint);
        TextView art = new TextView(requireContext());
        art.setTypeface(android.graphics.Typeface.MONOSPACE);
        art.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 11);
        art.setHorizontallyScrolling(true);
        art.setContentDescription(getString(R.string.identity_art_accessibility, address));
        content.addView(art);
        TextView artStatus = new TextView(requireContext());
        content.addView(artStatus);
        TextView trust = new TextView(requireContext());
        trust.setText(R.string.identity_art_trust_note);
        content.addView(trust);

        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(service.name())
                        .setView(column.scroll())
                        .setPositiveButton(android.R.string.ok, null));

        model.addressReview("IDENTITY-ICON service " + ticket, reply -> {
            if (!dialogs.isCurrent(token) || expected != generation || status == null || !isAdded())
                return;
            var data = RuntimeAdminPolicy.identityIcon(reply);
            if (data == null) {
                icon.setVisibility(View.GONE);
                iconStatus.setText(R.string.identity_icon_unavailable);
                return;
            }
            iconStatus.setText("");
            icon.setIcon(data);
            icon.setVisibility(View.VISIBLE);
        });
        model.addressReview("IDENTITY-ART service " + ticket, reply -> {
            if (!dialogs.isCurrent(token) || expected != generation || status == null || !isAdded())
                return;
            var data = RuntimeAdminPolicy.identityArt(reply);
            if (data == null) {
                artStatus.setText(R.string.identity_art_unavailable);
                return;
            }
            artStatus.setText("");
            art.setText(String.join("\n", data.lines()));
        });
    }

    private void showCertificate(
            UiDialogEpoch.Token token, RuntimeAdminPolicy.Entry service, boolean backend) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("certificate", service.ticket(), 0, response -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            if (backend) {
                var info = RuntimeAdminPolicy.backendTLS(response);
                if (info == null) {
                    status.setText(R.string.tunnel_reload_unavailable);
                    return;
                }
                int label = switch (info.result()) {
                    case "idle" -> R.string.backend_idle;
                    case "setup" -> R.string.backend_setup;
                    case "connect" -> R.string.backend_connect;
                    case "timeout" -> R.string.backend_timeout;
                    case "handshake" -> R.string.backend_handshake;
                    case "trust" -> R.string.backend_trust;
                    case "time" -> R.string.backend_time;
                    case "identity" -> R.string.backend_identity;
                    case "verified" -> R.string.backend_verified;
                    default -> R.string.tunnel_reload_unavailable;
                };
                String body = info.source().equals("off")
                        ? getString(R.string.backend_plain)
                        : getString(info.source().equals("system") ? R.string.backend_system
                                                                   : R.string.backend_private)
                                + "\n" + getString(label);
                showDialog(token,
                        new MaterialAlertDialogBuilder(requireContext())
                                .setTitle(service.name())
                                .setMessage(body)
                                .setPositiveButton(android.R.string.ok, null));
                return;
            }
            var details = RuntimeAdminPolicy.certificate(response);
            if (details == null) {
                status.setText(R.string.tunnel_reload_unavailable);
                return;
            }
            int label = switch (details.validity()) {
                case "current" -> R.string.service_current;
                case "soon" -> R.string.service_soon;
                default -> R.string.service_expired;
            };
            var inspection =
                    new MaterialAlertDialogBuilder(requireContext())
                            .setTitle(service.name())
                            .setMessage(getString(label) + "\nSHA-256\n" + details.digest())
                            .setPositiveButton(android.R.string.ok, null);
            if (service.running()) {
                inspection.setNeutralButton(R.string.service_renew,
                        (dialog, which) -> previewListenerTLS(token, service));
            }
            showDialog(token, inspection);
        });
    }

    private String agentLabel(String id) {
        return getString(switch (id) {
            case "anonymous" -> R.string.agent_anon;
            case "browser" -> R.string.agent_browser;
            case "omit" -> R.string.agent_omit;
            default -> R.string.agent_original;
        });
    }

    private void showAgents(UiDialogEpoch.Token token, String target, String title) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("http-agent", target, 0, response -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var state = RuntimeAdminPolicy.agentReport(response);
            if (state == null || (!target.equals("main") && !target.equals(state.ticket()))) {
                status.setText("accepted".equals(response) ? R.string.runtime_admin_control_queued
                                                             : R.string.tunnel_reload_unavailable);
                return;
            }
            String[] ids = {"anonymous", "browser", "omit"};
            String exit = getString(R.string.agent_exit);
            String[] choices = new String[6];
            for (int i = 0; i < choices.length; ++i)
                choices[i] = (i < 3 ? "I2P" : exit) + " · " + agentLabel(ids[i % 3]);
            String current = title + "\nI2P · " + agentLabel(state.internal()) + "\n" + exit + " · "
                    + agentLabel(state.external());
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setTitle(current)
                            .setNegativeButton(android.R.string.cancel, null)
                            .setItems(choices, (dialog, index) -> {
                                if (!maySubmitDialog(token))
                                    return;
                                String edit = state.ticket() + (index < 3 ? ":i2p:" : ":exit:")
                                        + ids[index % 3];
                                showDialog(token,
                                        new MaterialAlertDialogBuilder(requireContext())
                                                .setTitle(title)
                                                .setMessage(choices[index] + "\n"
                                                        + getString(R.string.agent_warning))
                                                .setNegativeButton(android.R.string.cancel, null)
                                                .setPositiveButton(android.R.string.ok, (confirmation, which) -> {
                                                    if (!maySubmitDialog(token))
                                                        return;
                                                    busy = true;
                                                    model.tunnelAdmin("http-agent", edit, 0, result -> {
                                                        if (!dialogs.isCurrent(token)
                                                                || status == null || !isAdded())
                                                            return;
                                                        busy = false;
                                                        status.setText(
                                                                result == null || result.isEmpty()
                                                                        ? R.string.service_unknown
                                                                        : controlOutcomeLabel(
                                                                                  result));
                                                        readPage(serviceOffset);
                                                    });
                                                }));
                            }));
        });
    }

    private void showGzip(UiDialogEpoch.Token token, String target, String title) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("http-gzip", target, 0, response -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var state = RuntimeAdminPolicy.gzipReport(response);
            if (state == null || (!target.equals("main") && !target.equals(state.ticket()))) {
                status.setText("accepted".equals(response) ? R.string.runtime_admin_control_queued
                                                             : R.string.tunnel_reload_unavailable);
                return;
            }
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setTitle(title)
                            .setMessage(getString(
                                    R.string.service_gzip_bytes, state.plain(), state.encoded()))
                            .setNegativeButton(android.R.string.cancel, null)
                            .setPositiveButton(state.enabled() ? R.string.service_gzip_disable
                                                               : R.string.service_gzip_enable,
                                    (dialog, which) -> {
                                        if (!maySubmitDialog(token))
                                            return;
                                        busy = true;
                                        String edit =
                                                (state.enabled() ? "off:" : "on:") + state.ticket();
                                        model.tunnelAdmin("http-gzip", edit, 0, result -> {
                                            if (!dialogs.isCurrent(token) || status == null
                                                    || !isAdded())
                                                return;
                                            busy = false;
                                            status.setText(result == null || result.isEmpty()
                                                            ? R.string.service_unknown
                                                            : controlOutcomeLabel(result));
                                            readPage(serviceOffset);
                                        });
                                    }));
        });
    }

    private void previewListenerTLS(UiDialogEpoch.Token token, RuntimeAdminPolicy.Entry service) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("tls-preview", service.ticket(), 0, response -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var review = RuntimeAdminPolicy.listenerReview(response);
            if (review == null) {
                status.setText("accepted".equals(response) ? R.string.runtime_admin_control_queued
                                                             : R.string.tunnel_reload_unavailable);
                return;
            }
            showDialog(token,
                    new MaterialAlertDialogBuilder(requireContext())
                            .setTitle(service.name())
                            .setMessage(getString(R.string.service_replace) + "\nSHA-256\n"
                                    + review.digest())
                            .setNegativeButton(android.R.string.cancel, null)
                            .setPositiveButton(android.R.string.ok, (dialog, which) -> {
                                if (!maySubmitDialog(token))
                                    return;
                                busy = true;
                                model.tunnelAdmin("tls-apply", review.ticket(), 0, result -> {
                                    if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                        return;
                                    busy = false;
                                    status.setText(result == null || result.isEmpty()
                                                    ? R.string.service_unknown
                                                    : controlOutcomeLabel(result));
                                    readPage(serviceOffset);
                                });
                            }));
        });
    }

    private void chooseGroup(
            UiDialogEpoch.Token token, java.util.List<RuntimeAdminPolicy.Entry> entries) {
        if (!maySubmitDialog(token))
            return;
        String[] names = new String[entries.size()];
        boolean[] selected = new boolean[entries.size()];
        for (int i = 0; i < entries.size(); ++i) {
            var row = entries.get(i);
            selected[i] = row.equals(marked.get(row.name()));
            names[i] = getString(R.string.runtime_admin_tunnel_row, row.name(), row.kind(),
                    getString(row.running() ? R.string.runtime_admin_state_running
                                            : R.string.runtime_admin_state_stopped));
        }
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.service_group)
                        .setMultiChoiceItems(names, selected,
                                (dialog, index, checked) -> selected[index] = checked)
                        .setNeutralButton(R.string.service_keep,
                                (dialog, which) -> {
                                    if (maySubmitDialog(token))
                                        saveMarks(entries, selected);
                                })
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.action_continue, (dialog, which) -> {
                            if (!maySubmitDialog(token))
                                return;
                            if (!saveMarks(entries, selected))
                                return;
                            var group = new java.util.ArrayList<>(marked.values());
                            if (group.isEmpty()) {
                                status.setText(R.string.runtime_admin_control_invalid);
                                return;
                            }
                            String[] actions = {"start", "stop", "restart"};
                            String[] labels = {getString(R.string.runtime_admin_tunnel_start),
                                    getString(R.string.runtime_admin_tunnel_stop),
                                    getString(R.string.service_restart)};
                            showDialog(token,
                                    new MaterialAlertDialogBuilder(requireContext())
                                            .setTitle(R.string.service_group)
                                            .setItems(labels,
                                                    (d, index)
                                                            -> confirmGroup(token,
                                                                    new RuntimeAdminPolicy
                                                                            .ServiceReview(group),
                                                                    actions[index], labels[index]))
                                            .setNegativeButton(R.string.action_cancel, null));
                        }));
    }

    private boolean saveMarks(
            java.util.List<RuntimeAdminPolicy.Entry> entries, boolean[] selected) {
        var next = new java.util.LinkedHashMap<>(marked);
        for (int i = 0; i < selected.length; ++i) {
            var row = entries.get(i);
            if (selected[i])
                next.put(row.name(), row);
            else
                next.remove(row.name());
        }
        if (next.size() > RuntimeAdminPolicy.ServiceReview.LIMIT) {
            status.setText(R.string.service_limit);
            return false;
        }
        marked.clear();
        marked.putAll(next);
        return true;
    }

    private void confirmGroup(UiDialogEpoch.Token token, RuntimeAdminPolicy.ServiceReview review,
            String action, String title) {
        if (!maySubmitDialog(token))
            return;
        var group = review.page();
        if (group.isEmpty()) {
            status.setText(R.string.runtime_admin_control_invalid);
            return;
        }
        int offset = review.results().length();
        StringBuilder summary = new StringBuilder(getString(R.string.service_group_effect));
        summary.append('\n')
                .append(offset + 1)
                .append('–')
                .append(offset + group.size())
                .append('/')
                .append(review.entries().size());
        StringBuilder command = new StringBuilder(action).append(':');
        for (var item : group) {
            if (command.charAt(command.length() - 1) != ':')
                command.append(',');
            command.append(item.ticket());
            summary.append('\n').append(
                    getString(R.string.runtime_admin_tunnel_row, item.name(), item.kind(),
                            getString(item.running() ? R.string.runtime_admin_state_running
                                                     : R.string.runtime_admin_state_stopped)));
        }
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(title)
                        .setMessage(summary.toString())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(title, (dialog, which) -> {
                            if (!maySubmitDialog(token))
                                return;
                            busy = true;
                            marked.clear();
                            model.tunnelAdmin("batch", command.toString(), 0, response -> {
                                if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                    return;
                                busy = false;
                                readPage(serviceOffset);
                                review.record(offset, response);
                                showGroupResults(token, review, action, title);
                            });
                        }));
    }

    private void showGroupResults(UiDialogEpoch.Token token,
            RuntimeAdminPolicy.ServiceReview review, String action, String title) {
        if (!maySubmitDialog(token))
            return;
        String outcomes = review.results();
        StringBuilder results = new StringBuilder();
        for (int i = 0; i < review.entries().size(); ++i) {
            int result = switch (i < outcomes.length() ? outcomes.charAt(i) : 'n') {
                case 'a' -> R.string.tunnel_reload_applied;
                case 's' -> R.string.service_skipped;
                case 'p' -> R.string.runtime_admin_control_queued;
                case 'u' -> R.string.service_unknown;
                case 'n' -> R.string.service_unsent;
                default -> R.string.tunnel_reload_failed;
            };
            results.append(review.entries().get(i).name())
                    .append(" · ")
                    .append(getString(result))
                    .append('\n');
        }
        var report = new MaterialAlertDialogBuilder(requireContext())
                             .setTitle(title)
                             .setMessage(results.toString())
                             .setNegativeButton(android.R.string.cancel, null);
        if (!review.page().isEmpty()) {
            report.setPositiveButton(R.string.action_continue,
                    (dialog, which) -> confirmGroup(token, review, action, title));
        } else {
            report.setPositiveButton(android.R.string.ok, null);
        }
        showDialog(token, report);
    }

    /*
     * Preview, report or apply one tunnel-configuration reload. The
     * ticket returned by a preview is required for pages and apply, and
     * the page summary is rebuilt from typed change tokens only.
     */
    private void reload(
            UiDialogEpoch.Token token, String action, int ticket, boolean preview, int offset) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin(action, Integer.toString(offset), ticket, response -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            if ("apply".equals(action))
                refresh();
            if ("accepted".equals(response)) {
                status.setText(R.string.tunnel_reload_pending);
                return;
            }
            var page = RuntimeAdminPolicy.reloadPage(response, ticket, preview, offset);
            if (page == null) {
                status.setText(R.string.tunnel_reload_unavailable);
                return;
            }
            StringBuilder message = new StringBuilder();
            message.append(page.total() == 0 ? 0 : offset + 1).append(" / ").append(page.total());
            for (var item : page.rows()) {
                int label = switch (item.token()) {
                    case "keep" -> R.string.tunnel_reload_keep;
                    case "add" -> R.string.tunnel_reload_add;
                    case "replace" -> R.string.tunnel_reload_replace;
                    case "remove" -> R.string.tunnel_reload_remove;
                    case "applied" -> R.string.tunnel_reload_applied;
                    case "failed" -> R.string.tunnel_reload_failed;
                    case "restored" -> R.string.tunnel_reload_restored;
                    case "recovery-failed" -> R.string.tunnel_reload_recovery_failed;
                    case "skipped" -> R.string.tunnel_reload_skipped;
                    default -> R.string.value_unknown;
                };
                message.append('\n').append(getString(label)).append(" · ").append(item.name());
            }
            var builder = new MaterialAlertDialogBuilder(requireContext())
                                  .setTitle(preview ? R.string.tunnel_reload_preview
                                                    : R.string.tunnel_reload_results)
                                  .setMessage(message.toString())
                                  .setNegativeButton(R.string.action_cancel, null);
            if (offset > 0)
                builder.setNeutralButton(R.string.torrent_previous_page,
                        (dialog, which)
                                -> reload(token, "report", page.ticket(), preview, offset - 16));
            if (offset + page.rows().size() < page.total())
                builder.setPositiveButton(R.string.torrent_next_page,
                        (dialog, which)
                                -> reload(token, "report", page.ticket(), preview, offset + 16));
            else if (preview)
                builder.setPositiveButton(
                        R.string.action_reload_tunnels_config, (dialog, which) -> {
                            if (!maySubmitDialog(token))
                                return;
                            showDialog(token,
                                    new MaterialAlertDialogBuilder(requireContext())
                                            .setMessage(R.string.tunnel_reload_confirm)
                                            .setNegativeButton(R.string.action_cancel, null)
                                            .setPositiveButton(
                                                    R.string.action_reload_tunnels_config,
                                                    (d, w)
                                                            -> reload(token, "apply", page.ticket(),
                                                                    false, 0)));
                        });
            showDialog(token, builder);
        });
    }

    private void renderReseed(String response) {
        RuntimeAdminPolicy.ReseedStatus status = RuntimeAdminPolicy.parseReseedStatus(response);
        if (!status.isKnown()) {
            reseedStatus.setText(R.string.value_unknown);
            return;
        }
        int attempts = boundedInt(status.attempts());
        int succeeded = boundedInt(status.succeeded());
        StringBuilder text = new StringBuilder(
                getResources().getQuantityString(R.plurals.runtime_admin_reseed_status, attempts,
                        status.phase(), attempts, succeeded));
        if (!status.lastError().isEmpty()) {
            text.append('\n').append(
                    getString(R.string.runtime_admin_reseed_error, status.lastError()));
        }
        if (!status.imported().isEmpty())
            text.append('\n').append(getString(R.string.local_su3_counts,
                    boundedInt(status.imported()), boundedInt(status.skipped())));
        if (status.isolated())
            text.append('\n').append(getString(R.string.su3_isolated));
        reseedStatus.setText(text.toString());
    }

    private static int boundedInt(String value) {
        if (value == null || value.isEmpty() || value.length() > 9) {
            return 0;
        }
        try {
            return Math.max(0, Integer.parseInt(value));
        } catch (NumberFormatException e) {
            return 0;
        }
    }

    private void confirmReseed() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken)) {
            return;
        }
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.runtime_admin_reseed_title)
                        .setMessage(R.string.runtime_admin_reseed_confirm)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.runtime_admin_reseed_now, (dialog, which) -> {
                            if (!maySubmitDialog(dialogToken))
                                return;
                            busy = true;
                            int expected = generation;
                            model.requestReseed(outcome -> {
                                if (expected != generation || status == null || !isAdded()) {
                                    return;
                                }
                                busy = false;
                                status.setText(reseedOutcomeLabel(outcome));
                                refresh();
                            });
                        }));
    }

    private void transitDialog(boolean enabled) {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(enabled ? R.string.runtime_admin_transit_action
                                          : R.string.runtime_admin_nontransit_action)
                        .setMessage(R.string.runtime_admin_controls_confirm)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(enabled ? R.string.runtime_admin_transit_action
                                                   : R.string.runtime_admin_nontransit_action,
                                (dialog, which) -> {
                                    if (maySubmitDialog(dialogToken))
                                        submitControl(
                                                callback -> model.setTransit(enabled, callback));
                                }));
    }

    private void bandwidthDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        String[] options = getResources().getStringArray(R.array.runtime_admin_bandwidth_options);
        String[] classes = {"K", "L", "M", "N", "O", "P", "X"};
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.runtime_admin_bandwidth_action)
                        .setSingleChoiceItems(options, -1,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(dialogToken))
                                        return;
                                    dialog.dismiss();
                                    submitControl(callback
                                            -> model.setBandwidth(classes[which], callback));
                                })
                        .setNegativeButton(R.string.action_cancel, null));
    }

    private void shareDialog() {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        TextInputLayout layout = new TextInputLayout(requireContext());
        layout.setHint(R.string.runtime_admin_share_hint);
        TextInputEditText input = new TextInputEditText(requireContext());
        input.setInputType(android.text.InputType.TYPE_CLASS_NUMBER);
        input.setFilters(
                new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(3)});
        layout.addView(input);
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.runtime_admin_share_action)
                        .setView(layout)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, (dialog, which) -> {
                            if (!maySubmitDialog(dialogToken))
                                return;
                            int percent = RuntimeAdminPolicy.parseShareRatio(
                                    input.getText() == null ? "" : input.getText().toString());
                            if (percent < 0) {
                                status.setText(R.string.runtime_admin_share_invalid);
                                return;
                            }
                            submitControl(callback -> model.setShareRatio(percent, callback));
                        }));
    }

    private void submitControl(
            java.util.function.Consumer<java.util.function.Consumer<String>> submit) {
        if (busy || status == null)
            return;
        busy = true;
        int expected = generation;
        submit.accept(outcome -> {
            if (expected != generation || status == null || !isAdded())
                return;
            busy = false;
            status.setText(controlOutcomeLabel(outcome));
        });
    }

    private int controlOutcomeLabel(String outcome) {
        return switch (outcome == null ? "" : outcome) {
            case "ok" -> R.string.runtime_admin_control_applied;
            case "accepted" -> R.string.runtime_admin_control_queued;
            case "busy" -> R.string.runtime_admin_control_busy;
            case "invalid" -> R.string.runtime_admin_control_invalid;
            default -> R.string.runtime_admin_control_failed;
        };
    }

    private int reseedOutcomeLabel(String outcome) {
        String token = outcome == null ? "" : outcome;
        return switch (token) {
            case "started" -> R.string.runtime_admin_reseed_started;
            case "already-running" -> R.string.runtime_admin_reseed_running;
            case "disabled" -> R.string.runtime_admin_reseed_disabled;
            default -> R.string.runtime_admin_reseed_failed;
        };
    }

    private void confirmTunnel(RuntimeAdminPolicy.Entry service, boolean start) {
        String name = service.name();
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken) || !service.controllable()) {
            return;
        }
        int message = start ? R.string.runtime_admin_tunnel_start_confirm
                            : R.string.runtime_admin_tunnel_stop_confirm;
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setMessage(getString(message, name))
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(start ? R.string.runtime_admin_tunnel_start
                                                 : R.string.runtime_admin_tunnel_stop,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(dialogToken))
                                        return;
                                    busy = true;
                                    int expected = generation;
                                    model.tunnelAdmin(start ? "start" : "stop", service.ticket(), 0,
                                            outcome -> {
                                                if (expected != generation || status == null
                                                        || !isAdded()) {
                                                    return;
                                                }
                                                busy = false;
                                                status.setText(tunnelOutcomeLabel(outcome));
                                                refresh();
                                            });
                                }));
    }

    private int tunnelOutcomeLabel(String outcome) {
        String token = outcome == null ? "" : outcome;
        return switch (token) {
            case "started" -> R.string.runtime_admin_tunnel_started;
            case "stopped" -> R.string.runtime_admin_tunnel_stopped;
            case "already-running" -> R.string.runtime_admin_tunnel_running;
            case "already-stopped" -> R.string.runtime_admin_tunnel_already_stopped;
            case "unknown" -> R.string.runtime_admin_tunnel_unknown;
            case "accepted" -> R.string.runtime_admin_control_queued;
            case "unavailable" -> R.string.value_unknown;
            default -> R.string.runtime_admin_tunnel_failed;
        };
    }

    private void readBanStatus() {
        int operation = ++banGeneration;
        model.addressReview("NETDB-BAN-STATUS " + watchedBan, reply -> {
            if (operation != banGeneration || banStatus == null || !isAdded())
                return;
            var progress = RuntimeAdminPolicy.BanProgress.parse(reply);
            if (progress == null) {
                banStatus.setText(R.string.runtime_admin_ban_missing);
                return;
            }
            int label = switch (progress.phase()) {
                case "closed" -> R.string.runtime_admin_ban_closed;
                case "pending" -> R.string.runtime_admin_ban_pending;
                default -> R.string.runtime_admin_ban_failure;
            };
            banStatus.setText(getString(R.string.runtime_admin_ban_progress, progress.ticket(),
                    progress.closed(), progress.admitted(), getString(label)));
        });
    }

    private void banDialog(boolean ban) {
        var dialogToken = dialogs.token();
        if (!maySubmitDialog(dialogToken))
            return;
        TextInputLayout layout = new TextInputLayout(requireContext());
        layout.setHint(R.string.runtime_admin_ban_hint);
        TextInputEditText input = new TextInputEditText(requireContext());
        input.setFilters(new android.text.InputFilter[] {
                new android.text.InputFilter.LengthFilter(MAX_ROUTER_HASH)});
        layout.addView(input);
        showDialog(dialogToken,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(ban ? R.string.runtime_admin_ban_action
                                      : R.string.runtime_admin_unban_action)
                        .setView(layout)
                        .setNeutralButton(R.string.runtime_admin_ban_check,
                                (dialog, which) -> {
                                    if (!maySubmitDialog(dialogToken))
                                        return;
                                    String hash = String.valueOf(input.getText()).trim();
                                    if (!hash.matches("[A-Za-z0-9+~/-]{43}=?")) {
                                        status.setText(R.string.runtime_admin_ban_invalid);
                                        return;
                                    }
                                    watchedBan = hash;
                                    banStatus.setText(null);
                                    readBanStatus();
                                })
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.address_book_save, (dialog, which) -> {
                            if (!maySubmitDialog(dialogToken))
                                return;
                            String hash = input.getText() == null
                                    ? ""
                                    : input.getText().toString().trim();
                            if (busy || status == null) {
                                return;
                            }
                            if (!RuntimeAdminPolicy.isValidRouterHash(hash)) {
                                status.setText(R.string.runtime_admin_ban_invalid);
                                return;
                            }
                            busy = true;
                            int expected = generation;
                            watchedBan = "";
                            ++banGeneration;
                            banStatus.setText(null);
                            model.banCommand(hash, ban, outcome -> {
                                if (expected != generation || status == null || !isAdded()) {
                                    return;
                                }
                                busy = false;
                                String token = outcome == null ? "" : outcome;
                                if (ban && ("ok".equals(token) || "accepted".equals(token)))
                                    watchedBan = hash;
                                if ("accepted".equals(token)) {
                                    status.setText(R.string.runtime_admin_ban_queued);
                                } else if ("ok".equals(token)) {
                                    status.setText(ban ? R.string.runtime_admin_ban_ok
                                                       : R.string.runtime_admin_unban_ok);
                                } else if ("invalid".equals(token)) {
                                    status.setText(R.string.runtime_admin_ban_invalid);
                                } else {
                                    status.setText(R.string.runtime_admin_ban_failed);
                                }
                                refresh();
                            });
                        }));
    }

    private TextInputEditText profileField(
            LinearLayout content, int hint, String value, int limit, boolean numeric) {
        var layout = new TextInputLayout(requireContext());
        layout.setHint(getString(hint));
        var input = new TextInputEditText(layout.getContext());
        input.setSingleLine();
        input.setInputType(numeric ? android.text.InputType.TYPE_CLASS_NUMBER
                                   : android.text.InputType.TYPE_CLASS_TEXT
                                | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        // Keep one overflow character so validation rejects a
        // pasted name or port instead of accepting its prefix.
        input.setFilters(new android.text.InputFilter[] {
                new android.text.InputFilter.LengthFilter(limit + 1)});
        input.setText(value);
        layout.addView(input);
        content.addView(layout);
        return input;
    }

    private void routerFilters(UiDialogEpoch.Token token) {
        if (!maySubmitDialog(token))
            return;
        var column = UiFactory.scrollingColumn(requireContext());
        int[] labels = {R.string.am_router_cap, R.string.am_router_sig, R.string.am_router_enc};
        String[][] options = {
                {"all", "ff", "v4", "v6", "reachable", "family", "fast", "legacy", "modern"},
                {"*", "7", "0", "1", "2", "3", "8", "9", "10", "11"},
                {"*", "4", "0", "1", "5", "6", "7"}};
        int[] selected = new int[labels.length];
        for (int i = 0; i < labels.length; ++i) {
            int index = i;
            var button = UiFactory.button(requireContext());
            String prefix = getString(labels[i]) + "  ";
            String initial = prefix + options[i][0];
            button.setText(initial);
            button.setOnClickListener(v -> {
                if (!maySubmitDialog(token))
                    return;
                selected[index] = (selected[index] + 1) % options[index].length;
                String next = prefix + options[index][selected[index]];
                button.setText(next);
            });
            column.content().addView(button);
        }
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.am_directory_title)
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.action_continue,
                                (d, w)
                                        -> readRouterTypes(token,
                                                String.join(":", options[0][selected[0]],
                                                        options[1][selected[1]],
                                                        options[2][selected[2]]),
                                                0, "0")));
    }

    /*
     * Fetch one read-only router-directory page under a filter triple
     * and continuation revision. A stale or malformed page clears the
     * presentation instead of mixing rows from two revisions.
     */
    private void readRouterTypes(
            UiDialogEpoch.Token token, String filter, int offset, String revision) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("router-types", filter + " " + offset + " " + revision, 0, raw -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var page = RuntimeAdminPolicy.routerTypes(raw, offset, revision);
            if (page == null) {
                status.setText(R.string.am_directory_stale);
                return;
            }
            int end = offset + page.rows().size();
            var text = new StringBuilder(filter).append("  ").append(end).append('/').append(
                    page.total());
            if (page.partial())
                text.append('\n').append(getString(R.string.am_directory_partial));
            text.append('\n').append(getString(R.string.am_directory_columns));
            for (int i = 0; i < page.rows().size(); ++i)
                text.append("\n#").append(offset + i + 1).append("  ").append(page.rows().get(i));
            var builder = new MaterialAlertDialogBuilder(requireContext())
                                  .setTitle(R.string.am_directory_title)
                                  .setMessage(text)
                                  .setNegativeButton(R.string.action_cancel, null);
            if (offset > 0)
                builder.setNeutralButton(R.string.torrent_previous_page,
                        (d, w) -> readRouterTypes(token, filter, offset - 200, page.revision()));
            if (end < page.total())
                builder.setPositiveButton(R.string.torrent_next_page,
                        (d, w) -> readRouterTypes(token, filter, end, page.revision()));
            showDialog(token, builder);
        });
    }

    /*
     * Fetch one tunnel-pool page. Read-only/inactive entries remain
     * visible but cannot open an edit; an empty out-of-range page
     * returns to offset zero.
     */
    private void readPools(UiDialogEpoch.Token token, int offset) {
        if (!maySubmitDialog(token))
            return;
        busy = true;
        model.tunnelAdmin("pools", Integer.toString(offset), 0, raw -> {
            if (!dialogs.isCurrent(token) || status == null || !isAdded())
                return;
            busy = false;
            var page = RuntimeAdminPolicy.pools(raw, offset);
            if (page == null) {
                status.setText(R.string.pool_invalid);
                return;
            }
            if (offset > 0 && page.rows().isEmpty()) {
                readPools(token, 0);
                return;
            }
            var column = UiFactory.scrollingColumn(requireContext());
            var hint = new TextView(requireContext());
            hint.setText(page.rows().isEmpty() ? R.string.pool_none : R.string.pool_order);
            column.content().addView(hint);
            for (int i = 0; i < page.rows().size(); ++i) {
                int ordinal = offset + i + 1;
                var item = page.rows().get(i);
                var button = UiFactory.button(requireContext());
                String suffix = item.editable() ? ""
                                                : "  "
                                + getString(item.active() ? R.string.pool_readonly
                                                          : R.string.pool_inactive);
                String label = "#" + ordinal + "  " + item.shape() + suffix;
                button.setText(label);
                button.setEnabled(item.editable());
                button.setOnClickListener(v -> editPool(token, item, ordinal));
                column.content().addView(button);
            }
            var builder = new MaterialAlertDialogBuilder(requireContext())
                                  .setTitle(R.string.pool_title)
                                  .setView(column.scroll())
                                  .setNegativeButton(R.string.action_cancel, null);
            if (offset > 0)
                builder.setNeutralButton(
                        R.string.torrent_previous_page, (d, w) -> readPools(token, offset - 16));
            if (page.more())
                builder.setPositiveButton(
                        R.string.torrent_next_page, (d, w) -> readPools(token, offset + 16));
            showDialog(token, builder);
        });
    }

    /*
     * Edit one pool shape with a two-step preview token. The displayed
     * ordinal is presentation only; the preview token, not the ordinal
     * or a re-resolved index, authorizes the apply.
     */
    private void editPool(UiDialogEpoch.Token token, RuntimeAdminPolicy.Pool item, int ordinal) {
        if (!item.editable() || !maySubmitDialog(token))
            return;
        var column = UiFactory.scrollingColumn(requireContext());
        String title = getString(R.string.pool_title) + " #" + ordinal;
        int[] hints = {R.string.am_pool_hops_in, R.string.am_pool_hops_out, R.string.am_pool_var_in,
                R.string.am_pool_var_out, R.string.am_pool_qty_in, R.string.am_pool_qty_out};
        String[] values = item.shape().split(",", -1);
        var fields = new TextInputEditText[hints.length];
        for (int i = 0; i < hints.length; ++i) {
            fields[i] = profileField(column.content(), hints[i], "", 2, true);
            if (i == 2 || i == 3)
                fields[i].setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                        | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
            fields[i].setText(values[i]);
        }
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(title)
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.action_continue, (dialog, which) -> {
                            if (!maySubmitDialog(token))
                                return;
                            for (int i = 0; i < fields.length; ++i)
                                values[i] = String.valueOf(fields[i].getText());
                            String shape = String.join(",", values);
                            String operand = item.ticket() + ":" + shape;
                            if (!RuntimeAdminPolicy.validPoolEdit(operand)
                                    || item.shape().equals(shape)) {
                                status.setText(R.string.pool_invalid);
                                return;
                            }
                            busy = true;
                            model.tunnelAdmin("pool-preview", operand, 0, result -> {
                                if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                    return;
                                busy = false;
                                if (result == null || !result.matches("[0-9a-f]{32}")) {
                                    status.setText(controlOutcomeLabel(result));
                                    return;
                                }
                                showDialog(token,
                                        new MaterialAlertDialogBuilder(requireContext())
                                                .setTitle(title)
                                                .setMessage(getString(R.string.pool_order) + "\n"
                                                        + item.shape() + "\n→ " + shape + "\n"
                                                        + getString(R.string.pool_warning))
                                                .setNegativeButton(R.string.action_cancel, null)
                                                .setPositiveButton(android.R.string.ok, (d, w) -> {
                                                    if (!maySubmitDialog(token))
                                                        return;
                                                    busy = true;
                                                    model.tunnelAdmin("pool-apply", result, 0,
                                                            reply -> policyResult(token, reply));
                                                }));
                            });
                        }));
    }

    private void lookupProfile(UiDialogEpoch.Token token) {
        if (!maySubmitDialog(token))
            return;
        var column = UiFactory.scrollingColumn(requireContext());
        var label = profileField(column.content(), R.string.profile_name, "", 64, false);
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(R.string.profile_manage)
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.action_continue, (dialog, selected) -> {
                            if (!maySubmitDialog(token))
                                return;
                            String name = String.valueOf(label.getText());
                            if (!name.matches("[A-Za-z0-9_-]{1,64}")) {
                                status.setText(R.string.runtime_admin_control_invalid);
                                return;
                            }
                            busy = true;
                            model.tunnelAdmin("profile", name, 0, response -> {
                                if (!dialogs.isCurrent(token) || status == null || !isAdded())
                                    return;
                                busy = false;
                                if ("new".equals(response)) {
                                    String[] types = {"client", "ircclient", "server", "http",
                                            "socks", "socksirc", "httpproxy", "connectclient",
                                            "irc", "httpbidirserver", "streamrclient",
                                            "streamrserver"};
                                    showDialog(token,
                                            new MaterialAlertDialogBuilder(requireContext())
                                                    .setTitle(name)
                                                    .setItems(types,
                                                            (d, index)
                                                                    -> editProfile(token,
                                                                            new RuntimeAdminPolicy.Managed(
                                                                                    "new", 0, name,
                                                                                    types[index],
                                                                                    "", "", "",
                                                                                    !types[index].equals(
                                                                                            "stream"
                                                                                            + "rcli"
                                                                                            + "en"
                                                                                            + "t"),
                                                                                    false, "")))
                                                    .setNegativeButton(
                                                            R.string.action_cancel, null));
                                    return;
                                }
                                var profile = RuntimeAdminPolicy.managed(response, false);
                                if (profile != null && name.equals(profile.name()))
                                    editProfile(token, profile);
                                else
                                    status.setText(R.string.runtime_admin_control_failed);
                            });
                        }));
    }

    /*
     * Populate a profile form from a decoded managed profile and
     * validate the re-encoded draft locally before confirmation. The
     * native parser independently checks address, backend and policy
     * authorization.
     */
    private void editProfile(UiDialogEpoch.Token token, RuntimeAdminPolicy.Managed item) {
        if (!maySubmitDialog(token))
            return;
        boolean server = item.kind().matches("server|http|irc|httpbidirserver|streamrserver");
        boolean proxy = item.kind().matches("socks|socksirc|httpproxy|connectclient");
        boolean stream = item.kind().startsWith("streamr");
        boolean auxiliary = item.kind().matches("httpbidirserver|streamrserver");
        var column = UiFactory.scrollingColumn(requireContext());
        var content = column.content();
        var local = profileField(content, R.string.profile_local, item.local(), 5, true);
        var remote = proxy ? null
                           : profileField(content, R.string.profile_remote, item.remote(), 5, true);
        var destination = server || proxy ? null
                                          : profileField(content, R.string.profile_destination,
                                                    item.destination(), 255, false);
        var dedicated = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        dedicated.setText(R.string.profile_dedicated);
        dedicated.setChecked(item.dedicated());
        dedicated.setEnabled(!server && !stream && item.revision() == 0);
        content.addView(dedicated);
        var start = new com.google.android.material.checkbox.MaterialCheckBox(requireContext());
        start.setText(R.string.profile_start);
        start.setChecked(item.start());
        content.addView(start);
        String[] base = item.policy().isEmpty()
                ? new String[] {stream ? "1" : "64", "3", "3", "5", "5", "0", "off"}
                : item.policy().split("\\|");
        boolean publish = server && !stream;
        boolean clientIdle = !server && !stream;
        String[] policy = publish && base.length == 7
                ? (String.join("|", base) + "|6|0|60|1200|0|-").split("\\|")
                : clientIdle && base.length == 7 ? (String.join("|", base) + "|0|0").split("\\|")
                                                 : base;
        int[] hints = {R.string.profile_sessions, R.string.am_pool_hops_in,
                R.string.am_pool_hops_out, R.string.am_pool_qty_in, R.string.am_pool_qty_out,
                R.string.profile_aux, R.string.profile_tls,
                clientIdle ? R.string.profile_reduce : R.string.profile_total_posts,
                clientIdle ? R.string.profile_suspend : R.string.profile_peer_posts,
                R.string.profile_window, R.string.profile_ban, R.string.profile_total_ban,
                R.string.profile_records};
        var extra = new TextInputEditText[hints.length];
        for (int i = 0; i < hints.length; i++) {
            if (i >= policy.length || i == 5 && !auxiliary || i == 6 && (proxy || stream)
                    || i >= 7 && i < 12 && !clientIdle && !item.kind().startsWith("http"))
                continue;
            extra[i] = profileField(content, hints[i], policy[i],
                    i == 12 ? 640
                            : i == 6 ? 8
                                     : 5,
                    i != 6 && i != 12);
        }
        var builder =
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(item.name() + " · " + item.kind())
                        .setView(column.scroll())
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(R.string.action_continue, (dialog, selected) -> {
                            if (!maySubmitDialog(token))
                                return;
                            for (int i = 0; i < hints.length; i++)
                                if (extra[i] != null)
                                    policy[i] = String.valueOf(extra[i].getText());
                            var draft = new RuntimeAdminPolicy.Managed(item.id(), item.revision(),
                                    item.name(), item.kind(), String.valueOf(local.getText()),
                                    remote == null ? "0" : String.valueOf(remote.getText()),
                                    destination == null ? "-"
                                                        : String.valueOf(destination.getText()),
                                    dedicated.isChecked(), start.isChecked(),
                                    String.join("|", policy));
                            if (RuntimeAdminPolicy.managed(draft.encode(), true) == null)
                                status.setText(R.string.runtime_admin_control_invalid);
                            else
                                confirmProfile(token, draft, false);
                        });
        if (item.revision() > 0)
            builder.setNeutralButton(R.string.tunnel_reload_remove,
                    (dialog, selected) -> confirmProfile(token, item, true));
        showDialog(token, builder);
    }

    private void confirmProfile(
            UiDialogEpoch.Token token, RuntimeAdminPolicy.Managed item, boolean retire) {
        if (!maySubmitDialog(token))
            return;
        String summary = item.kind() + " · #" + item.revision() + "\n127.0.0.1:" + item.local()
                + " ↔ " + item.destination() + ":" + item.remote() + "\n"
                + getString(R.string.profile_dedicated) + " · "
                + getString(item.dedicated() ? R.string.value_yes : R.string.value_no) + "\n"
                + getString(R.string.profile_start) + " · "
                + getString(item.start() ? R.string.value_yes : R.string.value_no)
                + (item.policy().isEmpty()
                                ? ""
                                : "\n" + getString(R.string.profile_policy) + "\n" + item.policy())
                + (!retire && item.encode().startsWith("v3|")
                                ? "\n" + getString(R.string.profile_visibility)
                                : "")
                + "\n\n"
                + getString(retire ? R.string.profile_retain
                                : item.kind().matches("server|http|irc|httpbidirserver|streamr.*")
                                ? R.string.profile_publish
                                : R.string.profile_client);
        showDialog(token,
                new MaterialAlertDialogBuilder(requireContext())
                        .setTitle(item.name())
                        .setMessage(summary)
                        .setNegativeButton(R.string.action_cancel, null)
                        .setPositiveButton(
                                retire ? R.string.tunnel_reload_remove : R.string.address_book_save,
                                (dialog, selected) -> {
                                    if (!maySubmitDialog(token))
                                        return;
                                    busy = true;
                                    model.tunnelAdmin(retire ? "retire" : "save", item.encode(), 0,
                                            result -> {
                                                if (!dialogs.isCurrent(token) || status == null
                                                        || !isAdded())
                                                    return;
                                                busy = false;
                                                status.setText("ok".equals(result) && !retire
                                                                ? R.string.profile_saved
                                                                : controlOutcomeLabel(result));
                                                if (retire)
                                                    refresh();
                                            });
                                }));
    }

    private boolean maySubmitDialog(UiDialogEpoch.Token token) {
        return dialogs.maySubmit(token, status != null && isAdded(), busy);
    }

    /* Show one dialog owned by the captured view, never its successor. */
    private void showDialog(UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder) {
        showDialog(token, builder, false);
    }

    /*
     * Register a dialog against the captured view token before showing
     * it. Sensitive detail dialogs (lease tickets and similar) carry
     * FLAG_SECURE; replacement or teardown dismisses the prior window.
     */
    private void showDialog(
            UiDialogEpoch.Token token, MaterialAlertDialogBuilder builder, boolean privateDetail) {
        if (!maySubmitDialog(token))
            return;
        var dialog = builder.create();
        if (privateDetail) {
            var window = dialog.getWindow();
            if (window == null)
                return;
            window.addFlags(android.view.WindowManager.LayoutParams.FLAG_SECURE);
        }
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null)
            return;
        dialog.setOnDismissListener(ignored -> dialogs.dismissed(registration));
        dialog.show();
    }
}
