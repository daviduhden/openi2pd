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
 * Destructive actions use the host's session-bound confirmations.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import androidx.annotation.IdRes;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.progressindicator.LinearProgressIndicator;

import java.util.function.Consumer;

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
 * because it is also called once from {@code onViewCreated} with the
 * latest snapshot. Inflation, formatting and dialog construction
 * all happen on that same thread. Only metric IDs and visibility
 * preferences are saved by the editor.</p>
 */
public class DashboardFragment extends Fragment {
    private RouterViewModel viewModel;
    private LiveTrafficHistory history;

    private TextView statusTitle;
    private TextView statusSubtitle;
    private TextView statusDetail;
    private TextView connectivity;
    private TextView transports;
    private TextView trafficRates;
    private TextView trafficWindow;
    private TrafficChartView trafficChart;
    private TextView transferActivity;
    private LinearProgressIndicator statusProgress;
    private MaterialButton buttonStart;
    private MaterialButton buttonStop;
    private MaterialButton buttonRestart;
    private MaterialButton buttonGraceful;
    private MaterialButton buttonNetwork;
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
        history = new ViewModelProvider(requireActivity()).get(LiveTrafficHistory.class);

        statusTitle = view.findViewById(R.id.status_title);
        statusSubtitle = view.findViewById(R.id.status_subtitle);
        statusDetail = view.findViewById(R.id.status_detail);
        connectivity = view.findViewById(R.id.chip_connectivity);
        transports = view.findViewById(R.id.chip_transports);
        trafficRates = view.findViewById(R.id.dashboard_traffic_rates);
        trafficWindow = view.findViewById(R.id.dashboard_traffic_window);
        trafficChart = view.findViewById(R.id.dashboard_traffic_chart);
        transferActivity = view.findViewById(R.id.dashboard_transfer_activity);
        statusProgress = view.findViewById(R.id.status_progress);
        buttonStart = view.findViewById(R.id.button_start);
        buttonStop = view.findViewById(R.id.button_stop);
        buttonRestart = view.findViewById(R.id.button_restart);
        buttonGraceful = view.findViewById(R.id.button_graceful);
        buttonNetwork = view.findViewById(R.id.button_dashboard_network);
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
        if (savedInstanceState != null)
            editing = savedInstanceState.getBoolean("dashboardEditing");
        setupDashboard(view);

        bindAction(view, R.id.button_start, main -> {
            if (!UiFormat.canStart(viewModel.getSnapshot().getValue()))
                return;
            viewModel.startRouter();
            Toast.makeText(requireContext(), R.string.toast_starting, Toast.LENGTH_SHORT).show();
        });
        bindAction(view, R.id.button_stop,
                main -> main.confirm(R.string.confirm_stop_title, R.string.confirm_stop_message,
                        R.string.action_stop, () -> getView() == view && isResumed()
                                && UiFormat.canStop(viewModel.getSnapshot().getValue()),
                        () -> {
                            viewModel.stopRouter();
                            Toast.makeText(main, R.string.toast_stopping, Toast.LENGTH_SHORT)
                                    .show();
                        }));
        bindAction(view, R.id.button_restart,
                main -> main.confirm(R.string.confirm_restart_title,
                        R.string.confirm_restart_message, R.string.action_restart,
                        () -> getView() == view && isResumed()
                                && UiFormat.canRestart(viewModel.getSnapshot().getValue()),
                        () -> {
                            viewModel.restartRouter();
                            Toast.makeText(main, R.string.toast_restarting, Toast.LENGTH_SHORT)
                                    .show();
                        }));
        bindAction(view, R.id.button_graceful, MainActivity::toggleGracefulStop);
        bindAction(view, R.id.button_dashboard_logs, MainActivity::openLogs);
        bindAction(view, R.id.button_dashboard_settings, MainActivity::openSettings);
        bindAction(view, R.id.button_dashboard_reseed, MainActivity::confirmReseed);
        bindAction(view, R.id.button_dashboard_statistics, MainActivity::openStatistics);
        bindAction(view, R.id.button_dashboard_torrents, MainActivity::openTransfers);
        bindAction(view, R.id.button_dashboard_network, MainActivity::openNetwork);

        render(viewModel.getSnapshot().getValue());
        renderTransferActivity();
        viewModel.getSnapshot().observe(getViewLifecycleOwner(), this::render);
        viewModel.getSafCreation().observe(getViewLifecycleOwner(), ignored -> renderTransferActivity());
        viewModel.getTorrentImportResult().observe(
                getViewLifecycleOwner(), ignored -> renderTransferActivity());
    }

    private void bindAction(View owner, @IdRes int id, Consumer<MainActivity> action) {
        owner.findViewById(id).setOnClickListener(button -> {
            if (getView() == owner && isResumed() && !isStateSaved() && button.isEnabled()
                    && getActivity() instanceof MainActivity main)
                action.accept(main);
        });
    }

    /* Show only known work. Never consume a transfer result or display
     * a torrent name, provider URI, ticket or error payload here. */
    private void renderTransferActivity() {
        var creation = viewModel.getSafCreation().getValue();
        String text = creation != null && creation.running()
                ? getString(R.string.torrent_creation_progress, creation.bytes())
                : viewModel.isImportingTorrent() ? getString(R.string.torrent_importing) : "";
        UiFormat.setTextIfChanged(transferActivity, text);
        transferActivity.setVisibility(text.isEmpty() ? View.GONE : View.VISIBLE);
    }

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

    @Override
    public void onStop() {
        samplerWatch.reset();
        dismissEditor();
        super.onStop();
    }

    private void dismissEditor() {
        AlertDialog retiring = editorDialog;
        editorDialog = null;
        if (retiring != null)
            retiring.dismiss();
    }

    @Override
    public void onDestroyView() {
        samplerWatch.reset();
        dismissEditor();
        statusTitle = statusSubtitle = statusDetail = textWarning = null;
        warningCard = null;
        connectivity = transports = trafficRates = trafficWindow = transferActivity = null;
        trafficChart = null;
        statusProgress = null;
        buttonStart = buttonStop = buttonRestart = buttonGraceful = null;
        buttonNetwork = buttonReseed = null;
        metricUptime = metricPeers = metricRouters = metricTunnels = null;
        metricReseed = metricDownload = metricUpload = null;
        viewModel = null;
        history = null;
        super.onDestroyView();
    }

    // Only explicit edits move cards. A status refresh never tears
    // down a focused row, a dialog or a critical warning.
    private void setupDashboard(View root) {
        Context context = root.getContext();
        var preferences = context.getSharedPreferences("dashboard", Context.MODE_PRIVATE);
        Object saved = preferences.getAll().get("metrics");
        dashboard = DashboardLayout.restore(saved instanceof String ids ? ids : null);
        AdaptiveGrid metrics = root.findViewById(R.id.dashboard_metrics);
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
                if (getView() != root || !editing || !isResumed() || isStateSaved()
                        || editorDialog != null)
                    return;
                var actions = new java.util.ArrayList<String>();
                actions.add(getString(dashboard.visible(position) ? R.string.dashboard_hide
                                                                  : R.string.dashboard_show));
                if (position > 0)
                    actions.add(getString(R.string.dashboard_move_up));
                if (position + 1 < rows.length)
                    actions.add(getString(R.string.dashboard_move_down));
                editorDialog = UiFactory.dialog(context)
                                       .setTitle(labels[dashboard.card(position)])
                                       .setItems(actions.toArray(new String[0]),
                                               (dialog, which) -> {
                                                   if (getView() != root || !isResumed()
                                                           || isStateSaved() || !editing
                                                           || editorDialog != dialog
                                                           || !editorDialog.isShowing())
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
            if (getView() == root && editing && isResumed() && !isStateSaved()) {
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
            if (getView() == root && isResumed() && !isStateSaved()) {
                editing = !editing;
                showEditor.run();
            }
        });
    }

    /*
     * Apply one published snapshot to the views.
     *
     * <p>Runs on the main thread from the {@code LiveData} observer and
     * once before the first publish. {@code null} and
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
        if (!isAdded() || getView() == null) {
            return;
        }
        android.content.Context context = requireContext();
        UiFormat.RouterState state = UiFormat.stateOf(snapshot);
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);

        UiFormat.setTextIfChanged(statusTitle, getString(UiFormat.stateLabelRes(state)));
        UiFormat.setTextIfChanged(statusSubtitle, UiFormat.statusSubtitle(context, snapshot));
        String detail = UiFormat.routerDetail(requireContext(), snapshot);
        if (UiFormat.hasLiveMetrics(snapshot) && snapshot.stalled() != 0) {
            int[] queues = {R.string.dashboard_queue_netdb, R.string.dashboard_queue_tunnel,
                    R.string.dashboard_queue_build, R.string.dashboard_queue_log};
            StringBuilder warning = new StringBuilder(getString(R.string.router_metric_0));
            for (int i = 0; i < queues.length; ++i)
                if ((snapshot.stalled() & (1 << i)) != 0)
                    warning.append(' ').append(getString(queues[i]));
            detail = detail.isEmpty() ? warning.toString() : detail + "\n" + warning;
        }
        boolean staleSampler = samplerWatch.observe(android.os.SystemClock.elapsedRealtime(),
                hasData ? snapshot.progressSequence() : 0L);
        if (staleSampler) {
            String warning = getString(R.string.sampler_stalled);
            detail = detail.isEmpty() ? warning : detail + "\n" + warning;
        } else if (hasData && snapshot.unresponsive() != 0) {
            int[] services = {R.string.dashboard_service_ntcp2_ssu2, R.string.services_sam,
                    R.string.services_i2cp, R.string.dashboard_queue_netdb,
                    R.string.dashboard_queue_tunnel, R.string.dashboard_queue_build,
                    R.string.dashboard_queue_log};
            StringBuilder warning = new StringBuilder(getString(R.string.progress_stalled));
            for (int i = 0; i < services.length; ++i)
                if ((snapshot.unresponsive() & (1 << i)) != 0)
                    warning.append(' ').append(getString(services[i]));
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
        UiFormat.setTextIfChanged(connectivity, getString(R.string.traffic_connectivity,
                getString(R.string.nav_network), UiFormat.connectivity(context, snapshot)));
        UiFormat.setTextIfChanged(transports, UiFormat.transports(context, snapshot));

        // The text remains authoritative. The service supplies the drain
        // countdown, so no activity clock or animation estimates progress.
        boolean busy = snapshot != null && (snapshot.state() == DaemonWrapper.State.starting
                || snapshot.state() == DaemonWrapper.State.stopping);
        statusProgress.setVisibility(
                busy && UiAppearance.motionEnabled(context) ? View.VISIBLE : View.GONE);

        String warning = UiFormat.warningText(context, snapshot);
        if (warning == null || warning.isEmpty()) {
            warningCard.setVisibility(View.GONE);
        } else {
            warningCard.setVisibility(View.VISIBLE);
            UiFormat.setTextIfChanged(textWarning, warning);
        }

        history.record(snapshot);
        var plotted = trafficChart.showLive(history, TrafficWindow.Range.MINUTE);
        boolean measured = hasData && plotted.peak() >= 0;
        trafficChart.setVisibility(measured ? View.VISIBLE : View.GONE);
        trafficWindow.setVisibility(trafficChart.getVisibility());
        trafficRates.setImportantForAccessibility(
                measured ? View.IMPORTANT_FOR_ACCESSIBILITY_NO : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);
        String down = trafficChart.rate(hasData ? snapshot.inRate15() : -1L);
        String up = trafficChart.rate(hasData ? snapshot.outRate15() : -1L);
        UiFormat.setTextIfChanged(trafficRates, measured
                        ? getString(R.string.dashboard_traffic_rates, down, up)
                        : getString(R.string.dashboard_traffic_waiting));
        String chart = measured ? getString(R.string.statistics_chart_description, down, up)
                + "\n" + trafficChart.summary(true, TrafficWindow.Range.MINUTE.seconds)
                + "\n" + trafficChart.summary(false, TrafficWindow.Range.MINUTE.seconds) : null;
        if (!TextUtils.equals(trafficChart.getContentDescription(), chart))
            trafficChart.setContentDescription(chart);
        if (hasData) {
            var services = snapshot.services();
            int running = (services.httpProxy() ? 1 : 0) + (services.socksProxy() ? 1 : 0)
                    + (services.bob() ? 1 : 0) + (services.sam() ? 1 : 0)
                    + (services.i2cp() ? 1 : 0);
            UiFormat.setTextIfChanged(buttonNetwork, getString(R.string.dashboard_services, running, 5));
            UiFormat.setTextIfChanged(metricUptime, snapshot.uptimeSeconds() >= 0
                            ? UiFormat.duration(context, snapshot.uptimeSeconds())
                            : getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricPeers, UiFormat.count(context, snapshot.peers()));
            UiFormat.setTextIfChanged(metricRouters, UiFormat.count(context, snapshot.routers()));
            UiFormat.setTextIfChanged(metricTunnels,
                    getString(R.string.metric_tunnels_value, snapshot.inboundTunnels(),
                            snapshot.outboundTunnels(), snapshot.transitTunnels()));
            UiFormat.setTextIfChanged(metricReseed, UiFormat.yesNo(context, snapshot.reseeding()));
            UiFormat.setTextIfChanged(metricDownload, down);
            UiFormat.setTextIfChanged(metricUpload, up);
        } else {
            UiFormat.setTextIfChanged(buttonNetwork, getString(R.string.network_services_title));
            UiFormat.setTextIfChanged(metricUptime, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricPeers, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricRouters, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricTunnels, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricReseed, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricDownload, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(metricUpload, getString(R.string.value_unknown));
        }

        boolean start = UiFormat.canStart(snapshot);
        buttonStart.setVisibility(start || !UiFormat.canStop(snapshot) ? View.VISIBLE : View.GONE);
        buttonStop.setVisibility(UiFormat.canStop(snapshot) ? View.VISIBLE : View.GONE);
        buttonStart.setEnabled(start);
        buttonStop.setEnabled(UiFormat.canStop(snapshot));
        buttonRestart.setEnabled(UiFormat.canRestart(snapshot));
        buttonRestart.setVisibility(UiFormat.canRestart(snapshot) ? View.VISIBLE : View.GONE);
        buttonReseed.setEnabled(UiFormat.canReseed(snapshot));

        boolean gracefulActive = UiFormat.gracefulActive(snapshot);
        UiFormat.setTextIfChanged(buttonGraceful, getString(gracefulActive
                        ? R.string.action_cancel_graceful_stop
                        : R.string.action_graceful_stop));
        buttonGraceful.setEnabled(gracefulActive || UiFormat.canGraceful(snapshot));
        buttonGraceful.setVisibility(buttonGraceful.isEnabled() ? View.VISIBLE : View.GONE);
    }
}
