/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: StatisticsFragment.
 *
 * Traffic chart and lifetime counters fed only by published snapshots,
 * with sample history preserved across configuration changes. A sample
 * is appended once per uptime value and the chart is cleared when
 * uptime moves backwards, so a restarted daemon does not inherit stale
 * history.
 *
 */

package dev.uhden.i2pd.router;

import android.os.Bundle;
import android.text.TextUtils;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.annotation.IdRes;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.chip.ChipGroup;

/**
 * Traffic history and lifetime counters. The chart groups the observed
 * rates into equal intervals and presents the original sample counts,
 * means and peaks alongside the plot.
 *
 * <p>The main thread shares {@link LiveTrafficHistory} with Home.
 * Only presentation choices enter the saved instance state. Closed
 * native periods remain separate from the live window.</p>
 */
public class StatisticsFragment extends Fragment {
    private static final String STATE_PERIOD = "chart_period";
    private static final String STATE_RANGE = "chart_range_seconds";
    private static final String STATE_DETAILS = "chart_details";

    private RouterViewModel viewModel;
    private LiveTrafficHistory history;
    private TrafficChartView trafficChart;
    private TextView downloadRate;
    private TextView uploadRate;
    private TextView downloadNow;
    private TextView uploadNow;
    private TextView chartPeak;
    private TextView totalReceived;
    private TextView totalSent;
    private TextView totalTransit;
    private TextView uptime;
    private TextView peers;
    private TextView routers;
    private TextView tunnels;
    private AlertDialog periodDialog;
    private TextView selector;
    private TextView legend;
    private TextView downloadSummary;
    private TextView uploadSummary;
    private TextView samplingHint;
    private ChipGroup ranges;
    private TrafficWindow.Range range = TrafficWindow.Range.MINUTE;
    private int period;
    private int availablePages;
    private TextView window;
    private TextView metrics;
    private View metricsHeading;
    private TextView detailsToggle;
    private boolean detailsOpen;
    private View netDbRefresh;
    private TextView netDbCounts;
    /*
     * Request generation for the on-demand netDb aggregate and the
     * uptime at which it was requested. A new request, view teardown or
     * daemon restart increments the generation so an older callback is
     * ignored and the previous aggregate is cleared.
     */
    private long netDbRequest;
    private long netDbUptime = -1;
    private long netDbGeneration;

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        return inflater.inflate(R.layout.fragment_statistics, container, false);
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        viewModel = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        history = new ViewModelProvider(requireActivity()).get(LiveTrafficHistory.class);

        netDbRefresh = view.findViewById(R.id.netdb_refresh);
        netDbCounts = view.findViewById(R.id.netdb_counts);
        netDbRefresh.setOnClickListener(ignored -> {
            if (getView() == view && isResumed() && !isStateSaved() && netDbRefresh.isEnabled())
                refreshNetDb();
        });
        trafficChart = view.findViewById(R.id.traffic_chart);
        window = view.findViewById(R.id.rate_window);
        metrics = view.findViewById(R.id.operational_metrics);
        metricsHeading = view.findViewById(R.id.operational_heading);
        detailsToggle = view.findViewById(R.id.traffic_details_toggle);
        detailsToggle.setOnClickListener(ignored -> {
            if (getView() != view || !isResumed() || isStateSaved())
                return;
            detailsOpen = !detailsOpen;
            renderDetails(viewModel.getSnapshot().getValue());
        });
        legend = view.findViewById(R.id.chart_legend);
        downloadSummary = view.findViewById(R.id.traffic_download_summary);
        uploadSummary = view.findViewById(R.id.traffic_upload_summary);
        samplingHint = view.findViewById(R.id.traffic_sampling_hint);
        ranges = view.findViewById(R.id.traffic_ranges);
        for (var option : TrafficWindow.Range.values()) {
            ranges.findViewById(rangeChip(option)).setOnClickListener(ignored -> {
                if (getView() != view || !isResumed() || isStateSaved())
                    return;
                period = 0;
                range = option;
                render(viewModel.getSnapshot().getValue());
            });
        }
        selector = view.findViewById(R.id.rate_period);
        selector.setOnClickListener(ignored -> selectPeriod(view));
        downloadRate = view.findViewById(R.id.stat_download_rate);
        uploadRate = view.findViewById(R.id.stat_upload_rate);
        downloadNow = view.findViewById(R.id.stat_download_now);
        uploadNow = view.findViewById(R.id.stat_upload_now);
        chartPeak = view.findViewById(R.id.stat_chart_peak);
        totalReceived = view.findViewById(R.id.stat_total_received);
        totalSent = view.findViewById(R.id.stat_total_sent);
        totalTransit = view.findViewById(R.id.stat_total_transit);
        uptime = view.findViewById(R.id.stat_uptime);
        peers = view.findViewById(R.id.stat_peers);
        routers = view.findViewById(R.id.stat_routers);
        tunnels = view.findViewById(R.id.stat_tunnels);

        if (savedInstanceState != null) {
            period = Math.max(0, Math.min(savedInstanceState.getInt(STATE_PERIOD, 0), 5));
            range = TrafficWindow.Range.restore(savedInstanceState.getInt(STATE_RANGE, 0));
            detailsOpen = savedInstanceState.getBoolean(STATE_DETAILS, false);
        }

        render(viewModel.getSnapshot().getValue());
        viewModel.getSnapshot().observe(getViewLifecycleOwner(), this::render);
    }

    @IdRes
    private static int rangeChip(TrafficWindow.Range range) {
        return switch (range) {
            case MINUTE -> R.id.traffic_minute;
            case FIVE_MINUTES -> R.id.traffic_five_minutes;
            case FIFTEEN_MINUTES -> R.id.traffic_fifteen_minutes;
            case HOUR -> R.id.traffic_hour;
            case SIX_HOURS -> R.id.traffic_six_hours;
            case DAY -> R.id.traffic_day;
        };
    }

    private String intervalLabel(int index) {
        if (index != 0)
            return getString(R.string.traffic_closed_range,
                    getString(R.string.statistics_period, RouterSnapshot.intervalSeconds(index)));
        TextView selected = ranges.findViewById(rangeChip(range));
        return getString(R.string.traffic_live_range, selected.getText(),
                range.seconds / TrafficWindow.POINTS);
    }

    /* A selection is valid only for the same view and available pages.
     * The choice changes presentation and never requests new traffic. */
    private void selectPeriod(View owner) {
        if (getView() != owner || !isResumed() || isStateSaved() || periodDialog != null)
            return;
        var sample = viewModel.getSnapshot().getValue();
        if (!UiFormat.hasLiveMetrics(sample) || sample.ratePages().isEmpty())
            return;
        String[] labels = new String[sample.ratePages().size() + 1];
        for (int i = 0; i < labels.length; ++i)
            labels[i] = intervalLabel(i);
        var dialog = UiFactory.dialog(requireContext())
                             .setTitle(R.string.statistics_change_period)
                             .setSingleChoiceItems(labels, period, (choice, which) -> {
                                 if (getView() != owner || !isResumed() || isStateSaved()
                                         || choice != periodDialog || !periodDialog.isShowing())
                                     return;
                                 choice.dismiss();
                                 var current = viewModel.getSnapshot().getValue();
                                 if (UiFormat.hasLiveMetrics(current) && which >= 0
                                         && which <= current.ratePages().size()) {
                                     period = which;
                                     render(current);
                                 }
                             })
                             .setNegativeButton(R.string.action_cancel, null)
                             .create();
        periodDialog = dialog;
        dialog.setOnDismissListener(ignored -> {
            if (periodDialog == dialog)
                periodDialog = null;
        });
        dialog.show();
    }

    @Override
    public void onStop() {
        dismissPeriod();
        ++netDbRequest;
        if (netDbUptime >= 0 && !netDbRefresh.isEnabled()) {
            netDbRefresh.setEnabled(true);
            UiFormat.setTextIfChanged(netDbCounts, "");
        }
        super.onStop();
    }

    private void dismissPeriod() {
        var retiring = periodDialog;
        periodDialog = null;
        if (retiring != null)
            retiring.dismiss();
    }

    /** Fetch on demand. A stopped or restarted router invalidates
     * the outstanding request and any previous aggregate.
     */
    private void refreshNetDb() {
        if (netDbUptime < 0 || !netDbRefresh.isEnabled())
            return;
        long expected = ++netDbRequest;
        netDbRefresh.setEnabled(false);
        netDbCounts.setText(R.string.logs_loading);
        viewModel.addressReview("NETDB-COUNTS", reply -> {
            if (netDbRequest != expected || getView() == null || !isAdded())
                return;
            netDbRefresh.setEnabled(true);
            var counts = NetDbCounts.parse(reply);
            if (counts == null) {
                netDbCounts.setText(R.string.about_data_unavailable);
                return;
            }
            String[] types = {getString(R.string.netdb_regular), "Floodfill", "LeaseSet",
                    "LeaseSet2", "EncryptedLeaseSet", "MetaLeaseSet",
                    getString(R.string.netdb_other)};
            int[] ages = {R.string.netdb_recent, R.string.netdb_hour, R.string.netdb_older,
                    R.string.netdb_future, R.string.netdb_unknown};
            var text = new StringBuilder(getString(R.string.netdb_publication));
            if (counts.routersPartial())
                text.append('\n').append(getString(R.string.netdb_router_cap));
            if (counts.leasesPartial())
                text.append('\n').append(getString(R.string.netdb_lease_cap));
            for (int i = 0; i < types.length; ++i) {
                var row = counts.rows().get(i);
                text.append("\n\n").append(types[i]).append(" · ").append(
                        UiFormat.count(requireContext(), row.total()));
                int[] values = {
                        row.recent(), row.withinHour(), row.older(), row.future(), row.unknown()};
                for (int j = 0; j < values.length; ++j) {
                    if (values[j] == 0)
                        continue;
                    text.append('\n')
                            .append(getString(ages[j]))
                            .append(" · ")
                            .append(UiFormat.count(requireContext(), values[j]));
                }
            }
            netDbCounts.setText(text);
        });
    }

    @Override
    public void onDestroyView() {
        dismissPeriod();
        ++netDbRequest;
        netDbUptime = -1;
        netDbRefresh = null;
        netDbCounts = null;
        trafficChart = null;
        ranges = null;
        downloadSummary = uploadSummary = samplingHint = detailsToggle = null;
        selector = window = legend = metrics = null;
        metricsHeading = null;
        downloadRate = uploadRate = downloadNow = uploadNow = chartPeak = null;
        totalReceived = totalSent = totalTransit = null;
        uptime = peers = routers = tunnels = null;
        viewModel = null;
        history = null;
        super.onDestroyView();
    }

    /*
     * Render one snapshot and extend the chart history.
     *
     * <p>Main thread, attached view only (it calls {@code
     * requireContext()}). Without live metrics every counter is
     * replaced by "unknown" and no sample is appended, so an
     * unavailable status bridge cannot flatten the chart to zero.</p>
     */
    private void render(@Nullable RouterSnapshot snapshot) {
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);
        history.record(snapshot);
        int pages = hasData ? snapshot.ratePages().size() : 0;
        if (availablePages != pages) {
            dismissPeriod();
            availablePages = pages;
        }
        if (hasData && period > pages)
            period = 0;
        selector.setEnabled(pages > 0);
        long observed = hasData ? snapshot.uptimeSeconds() : -1;
        if (!hasData || (netDbUptime < 0 && observed >= 0) || observed < netDbUptime
                || netDbGeneration != history.generation()) {
            dismissPeriod();
            ++netDbRequest;
            UiFormat.setTextIfChanged(netDbCounts, "");
            netDbRefresh.setEnabled(observed >= 0);
        }
        if (observed < 0)
            netDbRefresh.setEnabled(false);
        netDbUptime = observed;
        netDbGeneration = history.generation();
        renderDetails(snapshot);
        renderTraffic(snapshot);
        renderTotals(snapshot);
    }

    private void renderDetails(@Nullable RouterSnapshot snapshot) {
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);
        boolean available = hasData
                && (snapshot.metrics().size() == RouterSnapshot.METRIC_ROWS || period != 0);
        detailsToggle.setVisibility(available ? View.VISIBLE : View.GONE);
        UiFormat.setTextIfChanged(detailsToggle, getString(detailsOpen
                        ? R.string.traffic_hide_details : R.string.traffic_show_details));
        if (!available || !detailsOpen) {
            UiFormat.setTextIfChanged(metrics, "");
            metrics.setVisibility(View.GONE);
            metricsHeading.setVisibility(View.GONE);
            return;
        }
        StringBuilder rows = new StringBuilder();
        if (snapshot.metrics().size() == RouterSnapshot.METRIC_ROWS) {
            int[] names = {R.string.dashboard_queue_netdb, R.string.dashboard_queue_tunnel,
                    R.string.dashboard_queue_build, R.string.dashboard_queue_log,
                    R.string.network_ntcp2, R.string.dashboard_queue_tunnel,
                    R.string.dashboard_queue_netdb, R.string.services_sam, R.string.services_i2cp,
                    R.string.services_sam, R.string.network_ssu2,
                    R.string.dashboard_service_ntcp2_ssu2,
                    R.string.dashboard_service_ntcp2_ssu2, R.string.dashboard_queue_tunnel,
                    R.string.dashboard_queue_tunnel, R.string.dashboard_service_ntcp2_ssu2,
                    R.string.term_routerinfo, R.string.network_ssu2};
            int[] labels = {R.string.router_metric_1, 0, 0, 0, R.string.router_metric_2,
                    R.string.router_metric_3, R.string.router_metric_4, R.string.router_metric_5, 0,
                    R.string.router_metric_6, R.string.router_metric_7, R.string.router_metric_8,
                    R.string.router_metric_9, R.string.router_metric_10, R.string.router_metric_11,
                    R.string.router_metric_12, R.string.router_metric_13,
                    R.string.router_metric_14};
            int[] reasons = {R.string.router_path_0, R.string.router_path_1, R.string.router_path_2,
                    R.string.router_path_3, R.string.router_path_4, R.string.router_path_5,
                    R.string.router_path_6, R.string.router_path_7, R.string.router_path_8,
                    R.string.router_path_9, R.string.router_path_10};
            String[] path = snapshot.metrics().get(18).split("/", -1);
            if (path.length == 2) {
                for (int i = 0; i < path.length; ++i) {
                    int code = path[i].matches("[0-9]|10") ? Integer.parseInt(path[i]) : 0;
                    rows.append(getString(
                                      i == 0 ? R.string.network_ipv4 : R.string.network_ipv6))
                            .append(' ')
                            .append(getString(reasons[code]))
                            .append('\n');
                }
            }
            for (int i = 0; i < names.length; ++i) {
                if (labels[i] != 0)
                    rows.append(getString(labels[i])).append('\n');
                rows.append(getString(names[i]))
                        .append("  ")
                        .append(snapshot.metrics().get(i))
                        .append('\n');
            }
            int[] selection = {
                    R.string.select_profile, R.string.select_tunnel, R.string.select_transport};
            for (int i = 0; i < selection.length; ++i) {
                rows.append(getString(selection[i])).append('\n');
                rows.append(snapshot.metrics().get(19 + i)).append('\n');
            }
        }
        if (period > 3) {
            int[] labels = {R.string.statistics_chart_download, R.string.statistics_chart_upload,
                    R.string.statistics_total_transit};
            for (int i = 0; i < labels.length; ++i) {
                rows.append(getString(labels[i])).append('\n');
                for (long value : snapshot.rates(period - 1, i)) {
                    rows.append(value < 0 ? getString(R.string.value_unknown)
                                          : UiFormat.rate(requireContext(), value))
                            .append('\n');
                }
            }
        } else if (period != 0) {
            int[] delayLabels = {R.string.delay_rtt, R.string.delay_db, R.string.delay_tunnels};
            for (int i = 0; i < delayLabels.length; ++i) {
                rows.append(getString(delayLabels[i])).append(" (ms)\n");
                for (long value : snapshot.rates(period - 1, i + 3)) {
                    rows.append(value < 0 ? "—" : UiFormat.count(requireContext(), value))
                            .append(' ');
                }
                rows.append('\n');
            }
        }
        UiFormat.setTextIfChanged(metrics, rows.toString());
        metrics.setVisibility(rows.length() == 0 ? View.GONE : View.VISIBLE);
        metricsHeading.setVisibility(metrics.getVisibility());
    }

    private void renderTraffic(@Nullable RouterSnapshot snapshot) {
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);
        String download = trafficChart.rate(hasData ? snapshot.inRate15() : -1L);
        String upload = trafficChart.rate(hasData ? snapshot.outRate15() : -1L);

        UiFormat.setTextIfChanged(downloadRate, download);
        UiFormat.setTextIfChanged(uploadRate, upload);
        String downloadCurrent = trafficChart.rate(hasData ? snapshot.inRate() : -1L);
        String uploadCurrent = trafficChart.rate(hasData ? snapshot.outRate() : -1L);
        UiFormat.setTextIfChanged(
                downloadNow, getString(R.string.statistics_now_format, downloadCurrent));
        UiFormat.setTextIfChanged(
                uploadNow, getString(R.string.statistics_now_format, uploadCurrent));
        boolean closed = period != 0 && hasData;
        if (closed && ranges.getCheckedChipId() != View.NO_ID)
            ranges.clearCheck();
        else if (!closed && ranges.getCheckedChipId() != rangeChip(range))
            ranges.check(rangeChip(range));
        String interval = intervalLabel(closed ? period : 0);
        UiFormat.setTextIfChanged(window, interval);
        UiFormat.setTextIfChanged(samplingHint, getString(
                closed ? R.string.traffic_closed_hint : R.string.traffic_range_hint));
        int expected;
        if (closed) {
            long[] received = snapshot.rates(period - 1, 0);
            long[] sent = snapshot.rates(period - 1, 1);
            trafficChart.showPage(received, sent);
            int latest = received.length - 1;
            download = trafficChart.rate(received[latest]);
            upload = trafficChart.rate(sent[latest]);
            expected = trafficChart.getSampleCount();
        } else {
            trafficChart.showLive(history, range);
            expected = range.seconds;
        }
        boolean measured = hasData && trafficChart.getPeakBytesPerSecond() >= 0;
        trafficChart.setVisibility(measured ? View.VISIBLE : View.GONE);
        downloadSummary.setVisibility(measured ? View.VISIBLE : View.GONE);
        uploadSummary.setVisibility(measured ? View.VISIBLE : View.GONE);
        UiFormat.setTextIfChanged(downloadSummary, measured ? trafficChart.summary(true, expected) : "");
        UiFormat.setTextIfChanged(uploadSummary, measured ? trafficChart.summary(false, expected) : "");
        UiFormat.setTextIfChanged(legend, measured
                        ? getString(R.string.dashboard_traffic_rates, download, upload)
                        : getString(R.string.about_data_unavailable));
        legend.setImportantForAccessibility(
                measured ? View.IMPORTANT_FOR_ACCESSIBILITY_NO : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);
        CharSequence chartDescription = measured
                ? interval + ". " + getString(R.string.statistics_chart_description, download, upload)
                : null;
        if (!TextUtils.equals(trafficChart.getContentDescription(), chartDescription)) {
            trafficChart.setContentDescription(chartDescription);
        }

        UiFormat.setTextIfChanged(chartPeak, measured
                        ? getString(R.string.statistics_chart_peak_format,
                                UiFormat.rate(requireContext(), trafficChart.getPeakBytesPerSecond()))
                        : getString(R.string.statistics_chart_peak_unknown));
    }

    private String bytes(long value) {
        return value < 0 ? getString(R.string.value_unknown)
                         : UiFormat.bytes(requireContext(), value);
    }

    private void renderTotals(@Nullable RouterSnapshot snapshot) {
        if (UiFormat.hasLiveMetrics(snapshot)) {
            UiFormat.setTextIfChanged(totalReceived, bytes(snapshot.totalReceived()));
            UiFormat.setTextIfChanged(totalSent, bytes(snapshot.totalSent()));
            UiFormat.setTextIfChanged(totalTransit, bytes(snapshot.totalTransit()));
            UiFormat.setTextIfChanged(uptime, snapshot.uptimeSeconds() < 0
                            ? getString(R.string.value_unknown)
                            : UiFormat.duration(requireContext(), snapshot.uptimeSeconds()));
            UiFormat.setTextIfChanged(peers, UiFormat.count(requireContext(), snapshot.peers()));
            UiFormat.setTextIfChanged(
                    routers, UiFormat.count(requireContext(), snapshot.routers()));
            long totalTunnels = (long) snapshot.inboundTunnels() + snapshot.outboundTunnels()
                    + snapshot.transitTunnels();
            UiFormat.setTextIfChanged(tunnels, UiFormat.count(requireContext(), totalTunnels));
        } else {
            UiFormat.setTextIfChanged(totalReceived, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(totalSent, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(totalTransit, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(uptime, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(peers, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(routers, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(tunnels, getString(R.string.value_unknown));
        }
    }

    @Override
    public void onSaveInstanceState(@NonNull Bundle outState) {
        outState.putInt(STATE_PERIOD, period);
        outState.putInt(STATE_RANGE, range.seconds);
        outState.putBoolean(STATE_DETAILS, detailsOpen);
        super.onSaveInstanceState(outState);
    }
}
