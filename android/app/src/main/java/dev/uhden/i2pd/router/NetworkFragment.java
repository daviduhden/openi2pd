/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: NetworkFragment.
 *
 * Native network screen showing connectivity, per-family transport
 * addresses, NTCP2/SSU2 and the optional HTTP, SOCKS, BOB, SAM and I2CP
 * services. All values come from the service snapshot and render as
 * unknown until live status has been observed.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.chip.Chip;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;
import androidx.appcompat.app.AlertDialog;

/**
 * Network and client-service status. All values come from the
 * service-owned snapshot; missing values are rendered as an em dash
 * instead of invented state.
 *
 * <p>Peer tests and startup edits use typed service requests.
 * The next-start policy requires explicit review. Addresses, transport names and service flags
 * are copied from the native snapshot into display strings; the host
 * text is treated as opaque and is never resolved, opened or
 * interpreted here.</p>
 *
 * <p>Runs on the main thread. The observer uses {@code
 * getViewLifecycleOwner()} so it stops at view destruction, and {@link
 * #render} requires the attached view: it calls {@code
 * requireContext()}. The address list is already bounded by {@link
 * RouterStatusParser} (at most 32 entries), and each family is rendered
 * from that bounded list rather than from a live query.</p>
 */
public class NetworkFragment extends Fragment {
    private RouterViewModel viewModel;

    private TextView networkState;
    private Chip chipIpv4;
    private Chip chipIpv6;
    private TextView textIpv4;
    private TextView textIpv6;
    private TextView textNtcp2;
    private TextView textSsu2;
    private TextView statusHttp;
    private TextView statusSocks;
    private TextView statusBob;
    private TextView statusSam;
    private TextView statusI2cp;
    private boolean trendAlert;

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        return inflater.inflate(R.layout.fragment_network, container, false);
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        viewModel = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);

        networkState = view.findViewById(R.id.text_network_state);
        chipIpv4 = view.findViewById(R.id.chip_ipv4);
        chipIpv6 = view.findViewById(R.id.chip_ipv6);
        textIpv4 = view.findViewById(R.id.text_ipv4);
        textIpv6 = view.findViewById(R.id.text_ipv6);
        textNtcp2 = view.findViewById(R.id.text_ntcp2);
        textSsu2 = view.findViewById(R.id.text_ssu2);
        statusHttp = view.findViewById(R.id.status_http);
        statusSocks = view.findViewById(R.id.status_socks);
        statusBob = view.findViewById(R.id.status_bob);
        statusSam = view.findViewById(R.id.status_sam);
        statusI2cp = view.findViewById(R.id.status_i2cp);
        android.widget.CompoundButton alerts = view.findViewById(R.id.trend_alert);
        alerts.setChecked(trendAlert);
        alerts.setOnCheckedChangeListener((ignored, checked) -> {
            trendAlert = checked;
            render(viewModel.getSnapshot().getValue());
        });

        view.findViewById(R.id.button_refresh_network)
                .setOnClickListener(ignored -> viewModel.refresh());

        view.findViewById(R.id.peer_test_v4)
                .setOnClickListener(button -> requestTest(view, button, 4));
        view.findViewById(R.id.peer_test_v6)
                .setOnClickListener(button -> requestTest(view, button, 6));
        view.findViewById(R.id.network_settings).setOnClickListener(button -> {
            button.setEnabled(false);
            viewModel.addressReview("NETWORK-POLICY", raw -> {
                if (!isAdded() || getView() != view)
                    return;
                button.setEnabled(true);
                var snapshot = NetworkPlan.snapshot(raw);
                if (snapshot == null)
                    notice(R.string.plan_fail);
                else
                    editPlan(view, snapshot, false);
            });
        });
        render(null);
        viewModel.getSnapshot().observe(getViewLifecycleOwner(), this::render);
    }

    private AlertDialog editor;
    private static final int[] LABELS = {R.string.plan_down, R.string.plan_up, R.string.plan_burst,
            R.string.plan_in, R.string.plan_out, R.string.plan_iq, R.string.plan_oq};

    @Override
    public void onDestroyView() {
        var old = editor;
        editor = null;
        if (old != null)
            old.dismiss();
        super.onDestroyView();
    }

    private void notice(int message) {
        android.widget.Toast.makeText(requireContext(), message, android.widget.Toast.LENGTH_LONG)
                .show();
    }

    private void editPlan(View owner, NetworkPlan.Snapshot snapshot, boolean guided) {
        var column = UiFactory.scrollingColumn(requireContext());
        var fields = new java.util.ArrayList<TextInputEditText>();
        for (int i = 0; i < (guided ? 2 : LABELS.length); i++) {
            var box = new TextInputLayout(requireContext());
            box.setHint(getString(LABELS[i]));
            box.setHelperText(NetworkPlan.range(i, guided));
            if (guided && i == 0 && snapshot.observed() != null)
                box.setHelperText(NetworkPlan.range(i, true) + "\n"
                        + getString(R.string.plan_observed) + " " + snapshot.observed());
            var field = new TextInputEditText(box.getContext());
            field.setInputType(android.text.InputType.TYPE_CLASS_NUMBER);
            field.setFilters(
                    new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(7)});
            if (!guided)
                field.setText(UiFormat.numericInput(snapshot.pending().values().get(i)));
            box.addView(field);
            fields.add(field);
            column.content().addView(box);
        }
        var builder = new MaterialAlertDialogBuilder(requireContext())
                              .setTitle(guided ? R.string.plan_speed : R.string.plan_title)
                              .setView(column.scroll())
                              .setNegativeButton(R.string.action_cancel, null)
                              .setPositiveButton(R.string.plan_review, null);
        if (!guided)
            builder.setNeutralButton(R.string.plan_speed, (source, which) -> {
                if (source == editor && getView() == owner)
                    editPlan(owner, snapshot, true);
            });
        var dialog = builder.create();
        if (!guided && snapshot.previous() != null) {
            var restore = UiFactory.button(requireContext());
            restore.setText(R.string.plan_previous);
            column.content().addView(restore);
            restore.setOnClickListener(v -> {
                if (editor != dialog || !dialog.isShowing() || getView() != owner)
                    return;
                dialog.dismiss();
                reviewPlan(owner, snapshot, snapshot.rollback());
            });
        }
        editor = dialog;
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (editor != dialog || getView() != owner)
                return;
            var inputs = new java.util.ArrayList<String>();
            for (var field : fields)
                inputs.add(String.valueOf(field.getText()));
            var draft = snapshot.pending().edit(inputs, guided);
            if (draft == null) {
                notice(R.string.plan_invalid);
                return;
            }
            dialog.dismiss();
            reviewPlan(owner, snapshot, draft);
        });
    }

    private void reviewPlan(View owner, NetworkPlan.Snapshot snapshot, NetworkPlan draft) {
        var text = new StringBuilder(getString(R.string.plan_warn))
                           .append("\n\n")
                           .append(getString(R.string.plan_current))
                           .append(" / ")
                           .append(getString(R.string.plan_next))
                           .append(" / ")
                           .append(getString(R.string.plan_review));
        for (int i = 0; i < LABELS.length; i++) {
            text.append("\n")
                    .append(getString(LABELS[i]))
                    .append("  ")
                    .append(snapshot.active().values().get(i))
                    .append(" / ")
                    .append(snapshot.pending().values().get(i))
                    .append(" / ")
                    .append(draft.values().get(i));
        }
        editor = new MaterialAlertDialogBuilder(requireContext())
                         .setTitle(R.string.plan_review)
                         .setMessage(text)
                         .setNegativeButton(R.string.action_cancel, null)
                         .setPositiveButton(R.string.plan_save,
                                 (source, which) -> {
                                     if (source != editor || getView() != owner)
                                         return;
                                     editor = null;
                                     viewModel.addressReview(draft.command(), reply -> {
                                         if (!isAdded() || getView() != owner)
                                             return;
                                         viewModel.addressReview("NETWORK-POLICY", raw -> {
                                             if (!isAdded() || getView() != owner)
                                                 return;
                                             var observed = NetworkPlan.snapshot(raw);
                                             boolean saved = reply != null
                                                     && reply.contains("result=ok\n")
                                                     && observed != null
                                                     && observed.pending().revision()
                                                             == draft.revision() + 1
                                                     && observed.pending().values().equals(
                                                             draft.values());
                                             notice(saved ? R.string.plan_saved
                                                          : R.string.plan_fail);
                                         });
                                     });
                                 })
                         .show();
    }

    private void requestTest(View owner, View button, int family) {
        button.setEnabled(false);
        viewModel.addressReview("ADMIN PEERTEST " + family, reply -> {
            if (!isAdded() || getView() != owner)
                return;
            button.setEnabled(true);
            android.widget.Toast
                    .makeText(requireContext(),
                            reply != null && reply.contains("result=ok\n")
                                    ? R.string.peer_scheduled
                                    : R.string.peer_unavailable,
                            android.widget.Toast.LENGTH_SHORT)
                    .show();
            viewModel.refresh();
        });
    }

    private static String diagnostic(String[] fields, int index) {
        long age = 0;
        try {
            age = Long.parseLong(fields[index + 3]);
        } catch (NumberFormatException ignored) {
            // Unknown observation.
        }
        return " E" + fields[index + 1] + " PeerTest " + fields[index + 2] + " "
                + (age > 0 ? (age - 1) + "s" : "-") + " MTU " + fields[index + 4];
    }

    /*
     * Render one snapshot, or the unknown placeholders for {@code
     * null}.
     *
     * <p>Main thread, attached view only. {@code hasData} gates every
     * metric so the zero-initialised defaults of a start-in-progress
     * snapshot are shown as unknown rather than as "offline"/"no
     * addresses"; the IPv4/IPv6 chips are additionally gated on the
     * published address list being non-empty. A snapshot is display
     * input only and never implies that a client service is actually
     * reachable.</p>
     */
    private void render(@Nullable RouterSnapshot snapshot) {
        Context context = requireContext();
        boolean hasData = UiFormat.hasLiveMetrics(snapshot);
        boolean hasAddresses =
                hasData && snapshot.addresses() != null && !snapshot.addresses().isEmpty();

        if (hasData) {
            String state = UiFormat.connectivity(context, snapshot);
            String clock = clockSummary(context, snapshot);
            if (!clock.isEmpty())
                state += "\n" + clock;
            UiFormat.setTextIfChanged(networkState, state);
        } else {
            UiFormat.setTextIfChanged(networkState,
                    snapshot == null
                            ? getString(R.string.value_unknown)
                            : getString(UiFormat.stateLabelRes(UiFormat.stateOf(snapshot))));
        }

        boolean ipv4 = hasAddresses && UiFormat.hasAddress(snapshot.addresses(), false);
        boolean ipv6 = hasAddresses && UiFormat.hasAddress(snapshot.addresses(), true);
        UiFormat.setTextIfChanged(chipIpv4,
                hasData ? getString(ipv4 ? R.string.network_ipv4_available
                                         : R.string.network_ipv4_unavailable)
                        : getString(R.string.value_unknown));
        UiFormat.setTextIfChanged(chipIpv6,
                hasData ? getString(ipv6 ? R.string.network_ipv6_available
                                         : R.string.network_ipv6_unavailable)
                        : getString(R.string.value_unknown));

        if (hasData) {
            UiFormat.setTextIfChanged(
                    textIpv4, UiFormat.addressList(context, snapshot.addresses(), false));
            UiFormat.setTextIfChanged(
                    textIpv6, UiFormat.addressList(context, snapshot.addresses(), true));
            String codes = snapshot.hybrid();
            String tcp = UiFormat.transport(context, snapshot, true);
            String udp = UiFormat.transport(context, snapshot, false);
            if (!codes.isEmpty()) {
                tcp += "\nIPv4 " + codes.substring(0, 3) + " · IPv6 " + codes.substring(3, 6);
                udp += "\nIPv4 " + codes.substring(6, 9) + " · IPv6 " + codes.substring(9) + "\n"
                        + getString(R.string.hybrid_codes) + "\n"
                        + getString(R.string.hybrid_marks);
            }
            String[] net = snapshot.reachability().split("/", 14);
            if (net.length == 13) {
                udp += "\nUPnP " + net[0] + "/" + net[1] + " " + net[2] + "s"
                        + "\nIPv4 " + net[3] + diagnostic(net, 3) + "\nIPv6 " + net[8]
                        + diagnostic(net, 8);
            }
            if (snapshot.concentrationWarning()) {
                tcp += "\n" + getString(R.string.diversity_notice);
            }
            String trend = snapshot.diversityTrend();
            if (!trend.isEmpty()) {
                String[] parts = trend.split("/");
                tcp += "\n" + getString(R.string.trend_order) + "\n"
                        + getString(R.string.trend_windows) + "\n"
                        + String.join("/", parts[0], parts[1], parts[2]) + " → "
                        + String.join("/", parts[3], parts[4], parts[5]);
                if (trendAlert && snapshot.concentrationRising())
                    tcp += "\n" + getString(R.string.am_trend_rising);
            }
            UiFormat.setTextIfChanged(textNtcp2, tcp);
            UiFormat.setTextIfChanged(textSsu2, udp);
        } else {
            UiFormat.setTextIfChanged(textIpv4, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(textIpv6, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(textNtcp2, getString(R.string.value_unknown));
            UiFormat.setTextIfChanged(textSsu2, getString(R.string.value_unknown));
        }

        ServiceStates services = snapshot == null ? null : snapshot.services();
        boolean serviceData = hasData && services != null;
        setService(statusHttp, R.string.services_http_proxy,
                serviceData ? services.httpProxy() : null, context);
        setService(statusSocks, R.string.services_socks_proxy,
                serviceData ? services.socksProxy() : null, context);
        setService(statusBob, R.string.services_bob, serviceData ? services.bob() : null, context);
        setService(statusSam, R.string.services_sam, serviceData ? services.sam() : null, context,
                serviceData ? snapshot.listener(true) : null);
        setService(statusI2cp, R.string.services_i2cp, serviceData ? services.i2cp() : null,
                context, serviceData ? snapshot.listener(false) : null);
    }

    private String clockSummary(@NonNull Context context, @Nullable RouterSnapshot snapshot) {
        RouterSnapshot.ClockInfo clock =
                snapshot == null ? RouterSnapshot.ClockInfo.UNKNOWN : snapshot.clock();
        if (!clock.valid())
            return getString(R.string.network_clock_unknown);
        if (!clock.synchronizedClock())
            return getString(R.string.network_clock_unsynchronized);
        String offset = getString(R.string.network_clock_offset, Long.toString(clock.appliedMs()),
                Long.toString(clock.targetMs()));
        String consensus = clock.consensus()
                ? getString(R.string.network_clock_consensus,
                          UiFormat.count(context, clock.consensusAgeSeconds()))
                : getString(R.string.network_clock_consensus_unknown);
        return getString(R.string.network_clock_synchronized) + "\n" + offset + "\n" + consensus;
    }

    private void setService(@NonNull TextView view, int labelRes, @Nullable Boolean running,
            @NonNull Context context) {
        setService(view, labelRes, running, context, null);
    }

    private void setService(@NonNull TextView view, int labelRes, @Nullable Boolean running,
            @NonNull Context context, @Nullable RouterSnapshot.Listener policy) {
        String label = getString(R.string.network_service_format, getString(labelRes),
                running == null ? getString(R.string.value_unknown)
                                : UiFormat.serviceState(context, running));
        if (Boolean.TRUE.equals(running) && policy != null) {
            label += "\n"
                    + getString(R.string.listener_policy,
                            getString(policy.authenticated() ? R.string.value_yes
                                                             : R.string.value_no),
                            getString(policy.tls() ? R.string.value_enabled
                                                   : R.string.value_disabled),
                            policy.failures());
            if (policy.tls()) {
                label += "\n"
                        + getString(R.string.listener_validity,
                                getString(
                                        policy.current() ? R.string.value_yes : R.string.value_no));
            }
        }
        UiFormat.setTextIfChanged(view, label);
    }
}
