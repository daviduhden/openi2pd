/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: DashboardFragment.
 *
 * Overview screen that derives every label, metric and button state
 * from the published {@link RouterSnapshot}, showing unknown metrics
 * until the native status has actually been parsed.
 *
 * Start, stop, restart and graceful-stop are confirmed by dialog and
 * only forward commands through {@link RouterViewModel}.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.os.Bundle;
import android.widget.LinearLayout;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.app.AlertDialog;
import androidx.core.content.ContextCompat;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.chip.Chip;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.progressindicator.LinearProgressIndicator;

/**
 * Router overview. Every control is enabled from the published snapshot
 * and destructive actions require confirmation.
 *
 * <p>Display-only: this screen never calls JNI, binds the service or
 * owns a native handle. Start, stop, restart and graceful stop are
 * forwarded to the {@link RouterViewModel} that owns the worker hop,
 * and a refused command is reported by that path rather than here.</p>
 *
 * <p><b>Threading.</b> Every method below runs on the main thread. The
 * snapshot is consumed from a {@code LiveData} observer registered with
 * {@code getViewLifecycleOwner()}, so it stops arriving when the view
 * is destroyed; {@link #render} still re-checks {@code isAdded()}
 * because it is also called once from {@code onViewCreated} with a
 * {@code null} snapshot. Inflation, formatting and dialog construction
 * all happen on that same thread. Only metric IDs and visibility
 * preferences are saved by the editor.</p>
 */
public class DashboardFragment extends Fragment {
    private RouterViewModel viewModel;

    private TextView statusTitle;
    private TextView statusSubtitle;
    private TextView statusDetail;
    private Chip chipConnectivity;
    private Chip chipTransports;
    private LinearProgressIndicator statusProgress;
    private MaterialButton buttonStart;
    private MaterialButton buttonStop;
    private MaterialButton buttonRestart;
    private MaterialButton buttonGraceful;
    private MaterialButton buttonLogs;
    private MaterialButton buttonSettings;
    private MaterialButton buttonReseed;
    private MaterialCardView warningCard;
    private TextView textWarning;
    private TextView metricUptime;
    private TextView metricPeers;
    private TextView metricRouters;
    private TextView metricTunnels;
    private TextView metricReseed;
    private TextView metricDownload;
    private TextView metricUpload;
    private DashboardLayout dashboard;
    private AlertDialog editorDialog;
    private boolean editing;

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        return inflater.inflate(R.layout.fragment_dashboard, container, false);
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        viewModel = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);

        statusTitle = view.findViewById(R.id.status_title);
        statusSubtitle = view.findViewById(R.id.status_subtitle);
        statusDetail = view.findViewById(R.id.status_detail);
        chipConnectivity = view.findViewById(R.id.chip_connectivity);
        chipTransports = view.findViewById(R.id.chip_transports);
        statusProgress = view.findViewById(R.id.status_progress);
        buttonStart = view.findViewById(R.id.button_start);
        buttonStop = view.findViewById(R.id.button_stop);
        buttonRestart = view.findViewById(R.id.button_restart);
        buttonGraceful = view.findViewById(R.id.button_graceful);
        buttonLogs = view.findViewById(R.id.button_dashboard_logs);
        buttonSettings = view.findViewById(R.id.button_dashboard_settings);
        buttonReseed = view.findViewById(R.id.button_dashboard_reseed);
        warningCard = view.findViewById(R.id.warning_card);
        textWarning = view.findViewById(R.id.text_warning);
        metricUptime = view.findViewById(R.id.metric_uptime);
        metricPeers = view.findViewById(R.id.metric_peers);
        metricRouters = view.findViewById(R.id.metric_routers);
        metricTunnels = view.findViewById(R.id.metric_tunnels);
        metricReseed = view.findViewById(R.id.metric_reseed);
        metricDownload = view.findViewById(R.id.metric_download);
        metricUpload = view.findViewById(R.id.metric_upload);
        editing = savedInstanceState != null && savedInstanceState.getBoolean("dashboardEditing");
        setupDashboard(view);

        buttonStart.setOnClickListener(ignored -> {
            viewModel.startRouter();
            Toast.makeText(requireContext(), R.string.toast_starting, Toast.LENGTH_SHORT).show();
        });
        buttonStop.setOnClickListener(ignored
                -> confirm(R.string.confirm_stop_title, R.string.confirm_stop_message,
                        R.string.action_stop, () -> {
                            viewModel.stopRouter();
                            Toast.makeText(requireContext(), R.string.toast_stopping,
                                         Toast.LENGTH_SHORT)
                                    .show();
                        }));
        buttonRestart.setOnClickListener(ignored
                -> confirm(R.string.confirm_restart_title, R.string.confirm_restart_message,
                        R.string.action_restart, () -> {
                            viewModel.restartRouter();
                            Toast.makeText(requireContext(), R.string.toast_restarting,
                                         Toast.LENGTH_SHORT)
                                    .show();
                        }));
        buttonLogs.setOnClickListener(ignored -> {
            if (requireActivity() instanceof MainActivity main) {
                main.openLogs();
            }
        });
        buttonSettings.setOnClickListener(ignored -> {
            if (requireActivity() instanceof MainActivity main) {
                main.openSettings();
            }
        });
        buttonReseed.setOnClickListener(ignored -> {
            if (requireActivity() instanceof MainActivity main) {
                main.confirmReseed();
            }
        });
        buttonGraceful.setOnClickListener(ignored -> {
            if (UiFormat.gracefulActive(lastSnapshot)) {
                viewModel.cancelGracefulStop();
                Toast.makeText(requireContext(), R.string.toast_graceful_cancelled,
                             Toast.LENGTH_SHORT)
                        .show();
            } else {
                confirm(R.string.confirm_graceful_title, R.string.confirm_graceful_message,
                        R.string.action_graceful_stop, () -> {
                            viewModel.beginGracefulStop();
                            Toast.makeText(requireContext(), R.string.toast_graceful_started,
                                         Toast.LENGTH_SHORT)
                                    .show();
                        });
            }
        });

        render(null);
        viewModel.getSnapshot().observe(getViewLifecycleOwner(), this::render);
    }

    /*
     * Last snapshot handed to {@link #render}, kept only so the
     * graceful button can choose between "begin" and "cancel". Main
     * thread only; a stale value cannot start work because every
     * command still goes through the service and is re-validated there.
     */
    private RouterSnapshot lastSnapshot;
    /*
     * Watches the native progress sequence across polls. The 30 s
     * stalled-sampler warning is presentation-only; leaving or
     * recreating the view resets the window so a pause in polling is
     * not mistaken for a frozen router.
     */
    private final SamplerWatch samplerWatch = new SamplerWatch();

    @Override
    public void onSaveInstanceState(@NonNull Bundle out) {
        super.onSaveInstanceState(out);
        out.putBoolean("dashboardEditing", editing);
    }

    /* Tear down the transient editor dialog before detaching views. */
    @Override
    public void onDestroyView() {
        samplerWatch.reset();
        AlertDialog retiring = editorDialog;
        editorDialog = null;
        if (retiring != null)
            retiring.dismiss();
        super.onDestroyView();
    }

    // Only explicit edits move cards. A status refresh never tears
    // down a focused row, a dialog or a critical warning.
    private void setupDashboard(View root) {
        Context context = root.getContext();
        var preferences = context.getSharedPreferences("dashboard", Context.MODE_PRIVATE);
        Object saved = preferences.getAll().get("metrics");
        dashboard = DashboardLayout.restore(saved instanceof String ids ? ids : null);
        LinearLayout metrics = root.findViewById(R.id.dashboard_metrics);
        LinearLayout editor = root.findViewById(R.id.dashboard_editor);
        MaterialButton customize = root.findViewById(R.id.dashboard_customize);
        int[] labels = {R.string.metric_uptime, R.string.metric_peers, R.string.metric_routers,
                R.string.metric_tunnels_label, R.string.metric_download, R.string.metric_upload,
                R.string.metric_reseed};
        View[] cards = new View[labels.length];
        MaterialButton[] rows = new MaterialButton[labels.length];
        for (int i = 0; i < labels.length; ++i) {
            cards[i] = metrics.getChildAt(i);
            rows[i] = UiFactory.button(context);
            editor.addView(rows[i]);
        }
        Runnable refresh = () -> {
            metrics.removeAllViews();
            for (int i = 0; i < labels.length; ++i) {
                int card = dashboard.card(i);
                boolean visible = dashboard.visible(i);
                cards[card].setVisibility(visible ? View.VISIBLE : View.GONE);
                metrics.addView(cards[card]);
                rows[i].setText(getString(visible ? R.string.dashboard_metric_visible
                                                  : R.string.dashboard_metric_hidden,
                        getString(labels[card])));
                UiFactory.applyRowSemantics(rows[i], rows[i].getText());
            }
        };
        refresh.run();
        Runnable save = () -> {
            preferences.edit().putString("metrics", dashboard.save()).apply();
            refresh.run();
        };
        for (int i = 0; i < rows.length; ++i) {
            int position = i;
            rows[i].setOnClickListener(v -> {
                if (getView() != root || editorDialog != null)
                    return;
                var actions = new java.util.ArrayList<String>();
                actions.add(getString(dashboard.visible(position) ? R.string.dashboard_hide
                                                                  : R.string.dashboard_show));
                if (position > 0)
                    actions.add(getString(R.string.dashboard_move_up));
                if (position + 1 < rows.length)
                    actions.add(getString(R.string.dashboard_move_down));
                editorDialog = new MaterialAlertDialogBuilder(context)
                                       .setTitle(labels[dashboard.card(position)])
                                       .setItems(actions.toArray(new String[0]),
                                               (dialog, which) -> {
                                                   if (getView() != root || editorDialog != dialog)
                                                       return;
                                                   int delta = which == 0
                                                           ? 0
                                                           : (position > 0 && which == 1 ? -1 : 1);
                                                   dashboard = delta == 0
                                                           ? dashboard.toggle(position)
                                                           : dashboard.move(position, delta);
                                                   save.run();
                                                   rows[position + delta].requestFocus();
                                               })
                                       .create();
                editorDialog.setOnDismissListener(dialog -> {
                    if (editorDialog == dialog)
                        editorDialog = null;
                });
                editorDialog.show();
            });
        }
        MaterialButton reset = UiFactory.button(context);
        reset.setText(R.string.dashboard_restore);
        reset.setOnClickListener(v -> {
            if (getView() == root) {
                dashboard = DashboardLayout.restore(null);
                save.run();
            }
        });
        editor.addView(reset);
        Runnable showEditor = () -> {
            editor.setVisibility(editing ? View.VISIBLE : View.GONE);
            customize.setText(editing ? R.string.dashboard_done : R.string.dashboard_customize);
        };
        showEditor.run();
        customize.setOnClickListener(v -> {
            if (getView() == root) {
                editing = !editing;
                showEditor.run();
            }
        });
    }

    /*
     * Apply one published snapshot to the views.
     *
     * <p>Runs on the main thread from the {@code LiveData} observer and
     * once with {@code null} before the first publish. {@code null} and
     * a snapshot without live metrics both render the "unknown"
     * placeholders, because the zero-initialised counters of {@link
     * RouterSnapshot#empty} are not observed values. Text is written
     * through {@code UiFormat.setTextIfChanged} so a repeated poll with
     * identical values does not invalidate the layout.</p>
     *
     * <p>Only presentation is derived here: which buttons the operator
     * may press is recomputed from the snapshot on every call, and the
     * actual start/stop decision stays in {@link RouterService}.</p>
     */
    private void render(@Nullable RouterSnapshot snapshot) {
        lastSnapshot = snapshot;
        if (!isAdded()) {
            return;
        }
        android.content.Context context = requireContext();
        UiFormat.RouterState state = UiFormat.stateOf(snapshot);
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);

        UiFormat.setTextIfChanged(statusTitle, getString(UiFormat.stateLabelRes(state)));
        statusTitle.setTextColor(ContextCompat.getColor(context, UiFormat.stateColorRes(state)));
        UiFormat.setTextIfChanged(statusSubtitle, UiFormat.statusSubtitle(context, snapshot));
        String detail = UiFormat.routerDetail(requireContext(), snapshot);
        if (UiFormat.hasLiveMetrics(snapshot) && snapshot.stalled() != 0) {
            String[] queues = {"netDb", "Tunnel", "Build", "Log"};
            StringBuilder warning = new StringBuilder(getString(R.string.router_metric_0));
            for (int i = 0; i < queues.length; ++i)
                if ((snapshot.stalled() & (1 << i)) != 0)
                    warning.append(' ').append(queues[i]);
            detail = detail.isEmpty() ? warning.toString() : detail + "\n" + warning;
        }
        boolean staleSampler = samplerWatch.observe(android.os.SystemClock.elapsedRealtime(),
                hasData ? snapshot.progressSequence() : 0L);
        if (staleSampler) {
            String warning = getString(R.string.sampler_stalled);
            detail = detail.isEmpty() ? warning : detail + "\n" + warning;
        } else if (hasData && snapshot.unresponsive() != 0) {
            String[] services = {"NTCP2/SSU2", "SAM", "I2CP", "netDb", "Tunnel", "Build", "Log"};
            StringBuilder warning = new StringBuilder(getString(R.string.progress_stalled));
            for (int i = 0; i < services.length; ++i)
                if ((snapshot.unresponsive() & (1 << i)) != 0)
                    warning.append(' ').append(services[i]);
            detail = detail.isEmpty() ? warning.toString() : detail + "\n" + warning;
        }
        if (UiFormat.hasLiveMetrics(snapshot) && snapshot.memoryPressure() > 0) {
            String warning = getString(switch (snapshot.memoryPressure()) {
                case 3 -> R.string.memory_emergency;
                case 2 -> R.string.memory_critical;
                default -> R.string.memory_elevated;
            });
            detail = detail.isEmpty() ? warning : detail + "\n" + warning;
        }
        statusDetail.setVisibility(detail.isEmpty() ? View.GONE : View.VISIBLE);
        if (!detail.isEmpty())
            UiFormat.setTextIfChanged(statusDetail, detail);
        UiFormat.setTextIfChanged(chipConnectivity, UiFormat.connectivity(context, snapshot));
        UiFormat.setTextIfChanged(chipTransports, UiFormat.transports(context, snapshot));

        boolean busy = snapshot == null || state == UiFormat.RouterState.STARTING
                || state == UiFormat.RouterState.STOPPING;
        statusProgress.setVisibility(busy ? View.VISIBLE : View.GONE);
        statusProgress.setContentDescription(
                getString(state == UiFormat.RouterState.STOPPING ? R.string.state_stopping
                                                                 : R.string.state_starting));

        String warning = UiFormat.warningText(context, snapshot);
        if (warning == null || warning.isEmpty()) {
            warningCard.setVisibility(View.GONE);
        } else {
            warningCard.setVisibility(View.VISIBLE);
            UiFormat.setTextIfChanged(textWarning, warning);
        }

        if (hasData) {
            UiFormat.setTextIfChanged(
                    metricUptime, UiFormat.duration(context, snapshot.uptimeSeconds()));
            UiFormat.setTextIfChanged(metricPeers, UiFormat.count(context, snapshot.peers()));
            UiFormat.setTextIfChanged(metricRouters, UiFormat.count(context, snapshot.routers()));
            UiFormat.setTextIfChanged(metricTunnels,
                    getString(R.string.metric_tunnels_value, snapshot.inboundTunnels(),
                            snapshot.outboundTunnels(), snapshot.transitTunnels()));
            UiFormat.setTextIfChanged(metricReseed, UiFormat.yesNo(context, snapshot.reseeding()));
            UiFormat.setTextIfChanged(metricDownload, UiFormat.rate(context, snapshot.inRate15()));
            UiFormat.setTextIfChanged(metricUpload, UiFormat.rate(context, snapshot.outRate15()));
        } else {
            UiFormat.setTextIfChanged(metricUptime, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricPeers, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricRouters, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricTunnels, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricReseed, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricDownload, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricUpload, getString(R.string.value_unknown));
        }

        buttonStart.setEnabled(UiFormat.canStart(snapshot));
        buttonStop.setEnabled(UiFormat.canStop(snapshot));
        buttonRestart.setEnabled(UiFormat.canRestart(snapshot));
        buttonReseed.setEnabled(UiFormat.canReseed(snapshot));

        boolean gracefulActive = UiFormat.gracefulActive(snapshot);
        buttonGraceful.setText(gracefulActive ? R.string.action_cancel_graceful_stop
                                              : R.string.action_graceful_stop);
        buttonGraceful.setEnabled(gracefulActive || UiFormat.canGraceful(snapshot));
    }

    /*
     * Show the confirmation dialog for a destructive command.
     *
     * <p>The {@code action} runs on the main thread only after the
     * positive button is pressed; cancelling the dialog or dismissing
     * it leaves the service untouched. The lambda captures the
     * fragment, so it must stay a short-lived dialog callback and never
     * outlive the view.</p>
     */
    private void confirm(@StringRes int title, @StringRes int message, @StringRes int positive,
            @NonNull Runnable action) {
        new MaterialAlertDialogBuilder(requireContext())
                .setTitle(title)
                .setMessage(message)
                .setNegativeButton(R.string.action_cancel, null)
                .setPositiveButton(positive, (dialog, which) -> action.run())
                .show();
    }
}
