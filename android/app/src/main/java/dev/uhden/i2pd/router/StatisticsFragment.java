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

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

/**
 * Traffic history and lifetime counters. The chart is a bounded custom
 * view; samples are appended only when the service publishes a
 * snapshot.
 *
 * <p>Sample rule: one chart point per distinct observed uptime value,
 * so a faster poll interval cannot manufacture fake history and a
 * repeated snapshot is a no-op. A snapshot whose uptime is lower than
 * the last sample means the daemon restarted (or the counter wrapped),
 * so the chart is cleared first instead of appending a stale point to
 * the new run.</p>
 *
 * <p>Main thread only: {@link #lastSampleUptime} and the chart history
 * are plain fields with no synchronization. They survive a
 * configuration change through {@code onSaveInstanceState} (two long
 * arrays bounded by {@code TrafficChartView.MAX_SAMPLES} plus the last
 * uptime), not through a process death. Every value is display-only;
 * nothing here authors router state and no JNI is called.</p>
 */
public class StatisticsFragment extends Fragment {
    private static final String STATE_CHART_DOWNLOAD = "chart_download";
    private static final String STATE_CHART_UPLOAD = "chart_upload";
    private static final String STATE_LAST_SAMPLE_UPTIME = "chart_last_uptime";
    private static final String STATE_PERIOD = "chart_period";

    private RouterViewModel viewModel;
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
    private long lastSampleUptime = -1L;
    private int period;
    private TextView window;
    private TextView metrics;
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

        netDbRefresh = view.findViewById(R.id.netdb_refresh);
        netDbCounts = view.findViewById(R.id.netdb_counts);
        netDbRefresh.setOnClickListener(ignored -> refreshNetDb());
        trafficChart = view.findViewById(R.id.traffic_chart);
        window = view.findViewById(R.id.rate_window);
        metrics = view.findViewById(R.id.operational_metrics);
        TextView selector = view.findViewById(R.id.rate_period);
        selector.setText(R.string.statistics_change_period);
        /*
         * Cycle through period 0 (live chart) and the available rate
         * pages: 0..3 with three pages, 0..5 with five. Switching
         * clears the chart and forces a fresh sample baseline.
         */
        selector.setOnClickListener(ignored -> {
            var sample = viewModel.getSnapshot().getValue();
            period = (period + 1) % (sample != null && sample.ratePages().size() == 5 ? 6 : 4);
            trafficChart.clear();
            lastSampleUptime = -1L;
            render(viewModel.getSnapshot().getValue());
        });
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
            trafficChart.restoreHistory(savedInstanceState.getLongArray(STATE_CHART_DOWNLOAD),
                    savedInstanceState.getLongArray(STATE_CHART_UPLOAD));
            lastSampleUptime = savedInstanceState.getLong(STATE_LAST_SAMPLE_UPTIME, -1L);
            period = Math.max(0, Math.min(savedInstanceState.getInt(STATE_PERIOD, 0), 5));
        }

        render(viewModel.getSnapshot().getValue());
        viewModel.getSnapshot().observe(getViewLifecycleOwner(), this::render);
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
        ++netDbRequest;
        netDbUptime = -1;
        netDbRefresh = null;
        netDbCounts = null;
        super.onDestroyView();
    }

    /*
     * Render one snapshot and extend the chart history.
     *
     * <p>Main thread, attached view only (it calls {@code
     * requireContext()}). Without live metrics every counter is
     * replaced by "unknown" and no sample is appended, so an
     * unavailable status bridge cannot flatten the chart to zero.
     * {@link #lastSampleUptime} is only advanced when a sample was
     * actually appended.</p>
     */
    private void render(@Nullable RouterSnapshot snapshot) {
        if (snapshot != null && period > 3 && snapshot.ratePages().size() != 5) {
            period = 0;
            trafficChart.clear();
            lastSampleUptime = -1L;
        }
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);
        long observed = hasData ? snapshot.uptimeSeconds() : -1;
        if (!hasData || netDbUptime < 0 || observed < netDbUptime) {
            ++netDbRequest;
            netDbRefresh.setEnabled(hasData);
            UiFormat.setTextIfChanged(netDbCounts, "");
        }
        netDbUptime = observed;
        StringBuilder rows = new StringBuilder();
        if (hasData && snapshot.metrics().size() == RouterSnapshot.METRIC_ROWS) {
            String[] names = {"netDb", "Tunnel", "Build", "Log", "NTCP2", "Tunnel", "netDb", "SAM",
                    "I2CP", "SAM", "SSU2", "NTCP2/SSU2", "NTCP2/SSU2", "Tunnel", "Tunnel",
                    "NTCP2/SSU2", "RouterInfo", "SSU2"};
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
                    rows.append(i == 0 ? "IPv4 " : "IPv6 ")
                            .append(getString(reasons[code]))
                            .append('\n');
                }
            }
            for (int i = 0; i < names.length; ++i) {
                if (labels[i] != 0)
                    rows.append(getString(labels[i])).append('\n');
                rows.append(names[i]).append("  ").append(snapshot.metrics().get(i)).append('\n');
            }
            int[] selection = {
                    R.string.select_profile, R.string.select_tunnel, R.string.select_transport};
            for (int i = 0; i < selection.length; ++i) {
                rows.append(getString(selection[i])).append('\n');
                rows.append(snapshot.metrics().get(19 + i)).append('\n');
            }
        }
        if (hasData && period > 3) {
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
        } else if (hasData && period != 0) {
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
        String download = hasData ? UiFormat.rate(requireContext(), snapshot.inRate15())
                                  : getString(R.string.value_unknown);
        String upload = hasData ? UiFormat.rate(requireContext(), snapshot.outRate15())
                                : getString(R.string.value_unknown);

        UiFormat.setTextIfChanged(downloadRate, download);
        UiFormat.setTextIfChanged(uploadRate, upload);
        String downloadCurrent = hasData ? UiFormat.rate(requireContext(), snapshot.inRate())
                                         : getString(R.string.value_unknown);
        String uploadCurrent = hasData ? UiFormat.rate(requireContext(), snapshot.outRate())
                                       : getString(R.string.value_unknown);
        UiFormat.setTextIfChanged(
                downloadNow, getString(R.string.statistics_now_format, downloadCurrent));
        UiFormat.setTextIfChanged(
                uploadNow, getString(R.string.statistics_now_format, uploadCurrent));
        int seconds = RouterSnapshot.intervalSeconds(period);
        String interval = seconds == 0 ? getString(R.string.statistics_chart_window)
                                       : getString(R.string.statistics_period, seconds);
        UiFormat.setTextIfChanged(window, interval);
        if (hasData && period != 0) {
            long[] received = snapshot.rates(period - 1, 0);
            long[] sent = snapshot.rates(period - 1, 1);
            trafficChart.showPage(received, sent);
            download = received[15] < 0 ? getString(R.string.value_unknown)
                                        : UiFormat.rate(requireContext(), received[15]);
            upload = sent[15] < 0 ? getString(R.string.value_unknown)
                                  : UiFormat.rate(requireContext(), sent[15]);
        }
        CharSequence chartDescription = interval + ". "
                + getString(R.string.statistics_chart_description, download, upload);
        if (!TextUtils.equals(trafficChart.getContentDescription(), chartDescription)) {
            trafficChart.setContentDescription(chartDescription);
        }

        if (hasData && period == 0) {
            if (snapshot.uptimeSeconds() < lastSampleUptime) {
                // The daemon restarted or the counter wrapped; do not
                // append a stale-history sample to the new run.
                trafficChart.clear();
                lastSampleUptime = -1L;
            }
            if (snapshot.uptimeSeconds() != lastSampleUptime) {
                trafficChart.addSample(snapshot.inRate15(), snapshot.outRate15());
                lastSampleUptime = snapshot.uptimeSeconds();
            }
        }

        if (hasData) {
            UiFormat.setTextIfChanged(chartPeak,
                    getString(R.string.statistics_chart_peak_format,
                            UiFormat.rate(requireContext(), trafficChart.getPeakBytesPerSecond())));
            UiFormat.setTextIfChanged(
                    totalReceived, UiFormat.bytes(requireContext(), snapshot.totalReceived()));
            UiFormat.setTextIfChanged(
                    totalSent, UiFormat.bytes(requireContext(), snapshot.totalSent()));
            UiFormat.setTextIfChanged(
                    totalTransit, UiFormat.bytes(requireContext(), snapshot.totalTransit()));
            UiFormat.setTextIfChanged(
                    uptime, UiFormat.duration(requireContext(), snapshot.uptimeSeconds()));
            UiFormat.setTextIfChanged(peers, UiFormat.count(requireContext(), snapshot.peers()));
            UiFormat.setTextIfChanged(
                    routers, UiFormat.count(requireContext(), snapshot.routers()));
            long totalTunnels = (long) snapshot.inboundTunnels() + snapshot.outboundTunnels()
                    + snapshot.transitTunnels();
            UiFormat.setTextIfChanged(tunnels, UiFormat.count(requireContext(), totalTunnels));
        } else {
            UiFormat.setTextIfChanged(chartPeak, getString(R.string.statistics_chart_peak_unknown));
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
        if (trafficChart != null && period == 0) {
            outState.putLongArray(STATE_CHART_DOWNLOAD, trafficChart.copyDownloadHistory());
            outState.putLongArray(STATE_CHART_UPLOAD, trafficChart.copyUploadHistory());
        }
        outState.putLong(STATE_LAST_SAMPLE_UPTIME, lastSampleUptime);
        outState.putInt(STATE_PERIOD, period);
        super.onSaveInstanceState(outState);
    }
}
