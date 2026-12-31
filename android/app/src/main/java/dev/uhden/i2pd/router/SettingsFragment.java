/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SettingsFragment.
 *
 * {@link PreferenceFragmentCompat} over a validated subset of {@code
 * i2pd.conf}; keys naming key material or passwords are deliberately
 * absent.
 *
 * File reads and writes run on a single daemon background executor with
 * results applied back on the main thread. Each change reports whether
 * it is hot, needs a restart or needs a tunnel reload.
 *
 */

package dev.uhden.i2pd.router;

import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Toast;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatDelegate;
import androidx.core.app.NotificationManagerCompat;
import androidx.core.content.ContextCompat;
import androidx.core.os.LocaleListCompat;
import androidx.lifecycle.ViewModel;
import androidx.lifecycle.ViewModelProvider;
import androidx.preference.EditTextPreference;
import androidx.preference.ListPreference;
import androidx.preference.Preference;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.PreferenceGroup;
import androidx.preference.SwitchPreferenceCompat;

import com.google.android.material.color.DynamicColors;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Grouped, validated settings backed by {@link RouterConfigStore}.
 *
 * <p>Only safe configuration keys are shown. Key files, passwords and other
 * secret material are intentionally not exposed. Changes report whether
 * they are hot, require a restart, or require a tunnel reload.</p>
 *
 * <p>The configuration file is read and written on one background
 * executor. Only the main thread updates the preferences. Appearance and
 * language are separate local choices that never touch that file.</p>
 */
public class SettingsFragment extends PreferenceFragmentCompat {
    // PreferenceFragmentCompat saves even nonpersistent EditTextPreference
    // values in this child bundle. Router settings must come from the store.
    private static final String PREFERENCE_HIERARCHY = "android:preferences";
    private static final String PERMISSION_ACCESS_LOCAL_NETWORK =
            "android.permission.ACCESS_LOCAL_NETWORK";

    private static final ExecutorService CONFIG_IO = Executors.newSingleThreadExecutor(runnable -> {
        Thread thread = new Thread(runnable, "i2pd-settings-io");
        thread.setDaemon(true);
        return thread;
    });

    private enum Kind { TEXT, ADDRESS, ROUTER_PORT, PORT, POSITIVE_INTEGER }

    /**
     * Fragment-scoped, bounded state across configuration changes. Never
     * persist searches, drafts, dialog authority or restart consent.
     */
    public static final class Draft extends ViewModel {
        private String query = "";
        private String key;
        private String text;
        private int cursor;

        private void close() {
            key = null;
            text = null;
            cursor = 0;
        }
    }

    private final Handler mainHandler = new Handler(Looper.getMainLooper());

    private RouterViewModel viewModel;
    private RouterConfigStore store;
    private Map<String, String> configValues = Collections.emptyMap();
    private String storedPortValue = "auto";
    private Draft draft;
    private AlertDialog editor;
    private AlertDialog restartDialog;
    private boolean restartPending;
    private TextInputEditText field;
    private final Map<String, Kind> editKinds = new HashMap<>();
    private boolean viewDestroyed;
    private final UiDialogEpoch dialogs = new UiDialogEpoch();
    private final ActivityResultLauncher<String> localNetworkPermission =
            registerForActivityResult(new ActivityResultContracts.RequestPermission(), granted -> {
                if (!isAdded() || getView() == null || viewDestroyed || !isResumed())
                    return;
                refreshLocalNetworkPermission();
                Toast.makeText(requireContext(),
                             granted ? R.string.pref_local_network_granted
                                     : R.string.pref_local_network_denied,
                             Toast.LENGTH_SHORT)
                        .show();
            });
    /*
     * View generation. Every asynchronous configuration load or save
     * captures the current value and is applied only while it still
     * matches and the view exists, so a result that arrives after
     * {@link #onDestroyView()} cannot touch a detached view.
     */
    private int loadGeneration;
    private int autostartGeneration;
    private int autostartReadGeneration;

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        setPreferencesFromResource(R.xml.preferences_root, rootKey);
        var screen = getPreferenceScreen();
        for (int i = 0; i < screen.getPreferenceCount(); i++) {
            var group = (PreferenceGroup) screen.getPreference(i);
            group.setSingleLineTitle(false);
            for (int j = 0; j < group.getPreferenceCount(); j++) {
                var row = group.getPreference(j);
                row.setSingleLineTitle(false);
                if (row instanceof SwitchPreferenceCompat)
                    row.setWidgetLayoutResource(R.layout.settings_switch);
            }
        }
    }

    @Override
    @NonNull
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        var root = inflater.inflate(R.layout.fragment_settings, container, false);
        ViewGroup host = root.findViewById(R.id.settings_list);
        host.addView(super.onCreateView(inflater, host, savedInstanceState));
        return root;
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        // Ignore a hierarchy saved by an older version as well. Leave other
        // Fragment state and the caller's Bundle intact.
        Bundle state = savedInstanceState;
        if (state != null && state.containsKey(PREFERENCE_HIERARCHY)) {
            state = new Bundle(state);
            state.remove(PREFERENCE_HIERARCHY);
        }
        super.onViewCreated(view, state);
        if (!UiAppearance.motionEnabled(requireContext()))
            getListView().setItemAnimator(null);
        dialogs.openView();
        viewModel = new ViewModelProvider(requireActivity()).get(RouterViewModel.class);
        draft = new ViewModelProvider(this).get(Draft.class);
        viewDestroyed = false;
        bindSearch(view);
        bindAppearance();
        bindLanguagePreference();
        bindLocalNetworkPermission();
        enableConfigRows(false);
        // Autostart is an app-private marker, not RouterConfigStore state.
        // Register its listener without touching the filesystem on the UI
        // thread, then read the marker on CONFIG_IO. Keep the row usable
        // before the configuration load and if that load fails.
        bindAutostart(false);
        refreshAutostart();
        loadPreferences();
    }

    @Override
    public void onSaveInstanceState(@NonNull Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.remove(PREFERENCE_HIERARCHY);
    }

    // Keep only draft text and cursor across a foreground change. A
    // replacement editor must obtain its own submission authority.
    private void closeEditor() {
        if (editor != null && !editor.isShowing()) {
            draft.close();
        } else if (field != null && editor != null) {
            draft.text = String.valueOf(field.getText());
            draft.cursor = field.getSelectionEnd();
        }
        editor = null;
        field = null;
        restartPending = false;
        dialogs.dismissDialogs();
        if (restartDialog != null && restartDialog.isShowing())
            restartDialog.dismiss();
        restartDialog = null;
    }

    @Override
    public void onStop() {
        closeEditor();
        super.onStop();
    }

    @Override
    public void onDestroyView() {
        closeEditor();
        dialogs.retireView();
        viewDestroyed = true;
        loadGeneration++;
        autostartGeneration++;
        autostartReadGeneration++;
        store = null;
        editKinds.clear();
        configValues = Collections.emptyMap();
        mainHandler.removeCallbacksAndMessages(null);
        super.onDestroyView();
    }

    @Override
    public void onResume() {
        super.onResume();
        refreshAutostart();
        bindNotificationSettings();
        refreshLocalNetworkPermission();
        restoreEditor();
    }

    private void bindAppearance() {
        var choices = UiAppearance.read(requireContext());
        ListPreference theme = findPreference(UiAppearance.THEME);
        theme.setValue(choices.theme().key);
        theme.setSummaryProvider(ListPreference.SimpleSummaryProvider.getInstance());
        theme.setOnPreferenceChangeListener((row, value) -> isResumed() && !isStateSaved()
                && getActivity() instanceof MainActivity activity
                && UiAppearance.changeTheme(activity, value));

        var dynamic = appearanceSwitch(UiAppearance.DYNAMIC, choices.dynamic());
        boolean available = DynamicColors.isDynamicColorAvailable();
        dynamic.setEnabled(available && !choices.contrast());
        dynamic.setSummary(!available ? R.string.pref_dynamic_unavailable
                                      : choices.contrast() ? R.string.pref_dynamic_paused
                                                           : R.string.pref_dynamic_summary);
        appearanceSwitch(UiAppearance.CONTRAST, choices.contrast());
        appearanceSwitch(UiAppearance.REDUCE_MOTION, choices.reduceMotion());
        appearanceSwitch(UiAppearance.PROTECT, choices.protect());
    }

    private SwitchPreferenceCompat appearanceSwitch(String key, boolean checked) {
        SwitchPreferenceCompat preference = findPreference(key);
        preference.setChecked(checked);
        preference.setOnPreferenceChangeListener((row, value) -> isResumed() && !isStateSaved()
                && getActivity() instanceof MainActivity activity
                && UiAppearance.changeSwitch(activity, key, value));
        return preference;
    }

    // The configuration executor may still be reading the file. Local
    // controls remain available while those rows have no backing store.
    private void enableConfigRows(boolean enabled) {
        var screen = getPreferenceScreen();
        for (int i = 0; i < screen.getPreferenceCount(); i++) {
            var group = (PreferenceGroup) screen.getPreference(i);
            for (int j = 0; j < group.getPreferenceCount(); j++) {
                var row = group.getPreference(j);
                if (row.isSelectable() && !"notificationSettings".equals(row.getKey())
                        && !"autostartEnabled".equals(row.getKey())
                        && !"localNetworkPermission".equals(row.getKey())
                        && !"uiLanguagePreference".equals(row.getKey())
                        && !row.getKey().startsWith("ui_"))
                    row.setEnabled(enabled);
            }
        }
    }

    private void bindSearch(View root) {
        TextInputEditText search = root.findViewById(R.id.settings_search);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            root.setImportantForContentCapture(
                    View.IMPORTANT_FOR_CONTENT_CAPTURE_NO_EXCLUDE_DESCENDANTS);
        search.setText(draft.query);
        search.setSelection(draft.query.length());
        var token = dialogs.token();
        filter(root, draft.query);
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence value, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence value, int start, int before, int count) {
            }

            @Override
            public void afterTextChanged(Editable value) {
                if (!dialogs.isCurrent(token))
                    return;
                draft.query = value.toString();
                filter(root, draft.query);
                getListView().scrollToPosition(0);
            }
        });
    }

    // Only localized names participate in search. Values, draft text and
    // dynamic summaries can contain private addresses or service names.
    private void filter(View root, String query) {
        var screen = getPreferenceScreen();
        String term = query.trim().toLowerCase(Locale.ROOT);
        boolean any = false;
        for (int i = 0; i < screen.getPreferenceCount(); i++) {
            var group = (PreferenceGroup) screen.getPreference(i);
            boolean category = matches(group.getTitle(), term);
            boolean visible = false;
            for (int j = 0; j < group.getPreferenceCount(); j++) {
                var row = group.getPreference(j);
                boolean match = term.isEmpty() || category || matches(row.getTitle(), term);
                row.setVisible(match);
                visible |= match;
            }
            group.setVisible(visible);
            any |= visible;
        }
        root.findViewById(R.id.settings_empty).setVisibility(any ? View.GONE : View.VISIBLE);
    }

    private static boolean matches(CharSequence title, String term) {
        return title != null && title.toString().toLowerCase(Locale.ROOT).contains(term);
    }

    /**
     * Build Material editors for both preference types. Only a new,
     * visible dialog can submit a restored draft. A saved search or an
     * asynchronous read never authorizes a configuration change.
     */
    @Override
    public void onDisplayPreferenceDialog(@NonNull Preference preference) {
        var token = dialogs.token();
        if (!dialogs.maySubmit(token, isResumed() && !isStateSaved() && preference.isEnabled(),
                    editor != null)
                || findPreference(preference.getKey()) != preference)
            return;
        if (preference instanceof ListPreference list) {
            var values = list.getEntryValues();
            var dialog = UiFactory.dialog(requireContext())
                                 .setTitle(list.getTitle())
                                 .setSingleChoiceItems(list.getEntries(),
                                         list.findIndexOfValue(list.getValue()), (source, index) -> {
                                             if (!mayEdit(token, source) || index < 0
                                                     || index >= values.length)
                                                 return;
                                             String value = values[index].toString();
                                             if (!value.equals(list.getValue())
                                                     && list.callChangeListener(value))
                                                 list.setValue(value);
                                             draft.close();
                                             source.dismiss();
                                         })
                                 .setNegativeButton(R.string.action_cancel, null)
                                 .create();
            openEditor(token, list, dialog, null);
        } else if (preference instanceof EditTextPreference edit) {
            Kind kind = editKinds.get(edit.getKey());
            if (kind != null)
                editText(token, edit, kind);
        }
    }

    private void restoreEditor() {
        if (editor != null || draft.key == null || !isResumed())
            return;
        Preference row = findPreference(draft.key);
        if (row != null && row.isEnabled())
            onDisplayPreferenceDialog(row);
    }

    private boolean mayEdit(UiDialogEpoch.Token token, DialogInterface source) {
        return dialogs.maySubmit(token, isResumed() && !isStateSaved(), false)
                && editor != null && editor == source && editor.isShowing();
    }

    private boolean openEditor(UiDialogEpoch.Token token, Preference preference, AlertDialog dialog,
            @Nullable TextInputEditText input) {
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null)
            return false;
        draft.key = preference.getKey();
        editor = dialog;
        field = input;
        dialog.setOnDismissListener(ignored -> {
            dialogs.dismissed(registration);
            if (dialogs.isCurrent(token) && dialog == editor) {
                editor = null;
                field = null;
                draft.close();
                if (restartPending) {
                    restartPending = false;
                    mainHandler.post(() -> {
                        if (!viewDestroyed && isAdded() && isResumed())
                            showRestartDialog();
                    });
                }
            }
        });
        dialog.show();
        return true;
    }

    private void editText(UiDialogEpoch.Token token, EditTextPreference preference, Kind kind) {
        var column = UiFactory.scrollingColumn(requireContext());
        var box = new TextInputLayout(requireContext());
        box.setHint(preference.getTitle());
        switch (kind) {
        case ROUTER_PORT -> box.setHelperText(getString(R.string.pref_port_summary));
        case ADDRESS, PORT -> box.setHelperText(getString(R.string.pref_client_guidance));
        case TEXT -> box.setHelperText(getString(R.string.pref_upnp_name_summary));
        case POSITIVE_INTEGER -> box.setHelperText(getString(R.string.pref_transit_limit_summary));
        }
        var input = UiFactory.technicalField(
                box, 512, kind == Kind.POSITIVE_INTEGER || kind == Kind.PORT);
        input.setId(android.R.id.edit);
        boolean restored = preference.getKey().equals(draft.key) && draft.text != null;
        input.setText(restored ? draft.text : preference.getText());
        input.setSelection(restored ? Math.max(0, Math.min(draft.cursor, input.length()))
                                    : input.length());
        box.addView(input);
        column.content().addView(box);
        var dialog = UiFactory.dialog(requireContext())
                             .setView(column.scroll())
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(R.string.pref_save, null)
                             .create();
        if (!openEditor(token, preference, dialog, input))
            return;
        input.requestFocus();
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(button -> {
            if (!mayEdit(token, dialog) || !preference.isEnabled())
                return;
            String value = UiFactory.trimmed(String.valueOf(input.getText()), 512);
            if (!isValid(value, kind)) {
                box.setError(getString(validationMessage(kind)));
                return;
            }
            box.setError(null);
            boolean changed = !value.equals(preference.getText());
            boolean normalizeUnchangedPort = kind == Kind.ROUTER_PORT
                    && "auto".equalsIgnoreCase(value)
                    && !"0".equals(storedPortValue == null ? "" : storedPortValue.trim());
            if (changed || normalizeUnchangedPort) {
                if (!preference.callChangeListener(value))
                    return;
                preference.setText(value);
            }
            draft.close();
            dialog.dismiss();
        });
    }

    private void loadPreferences() {
        Context appContext = requireContext().getApplicationContext();
        if (appContext == null) {
            appContext = requireContext();
        }
        final Context context = appContext;
        final int generation = ++loadGeneration;

        CONFIG_IO.execute(() -> {
            RouterConfigStore localStore = RouterConfigStore.get(context);
            Map<String, String> values = new HashMap<>();
            values.put("ipv4", localStore.getString("ipv4", "true"));
            values.put("ipv6", localStore.getString("ipv6", "false"));
            values.put("ntcp2.enabled", localStore.getString("ntcp2.enabled", "true"));
            values.put("ntcp2.published", localStore.getString("ntcp2.published", "true"));
            values.put("privsep.reseedverifier",
                    localStore.getString("privsep.reseedverifier", "false"));
            values.put("ssu2.enabled", localStore.getString("ssu2.enabled", "true"));
            values.put("notransit", localStore.getString("notransit", "false"));
            values.put("floodfill", localStore.getString("floodfill", "false"));
            values.put("trafficarchive", localStore.getString("trafficarchive", "false"));
            values.put(
                    "limits.transittunnels", localStore.getString("limits.transittunnels", "3000"));
            values.put("bandwidth", localStore.getString("bandwidth", "L"));
            values.put("log", localStore.getString("log", "info"));
            values.put("httpproxy.enabled", localStore.getString("httpproxy.enabled", "true"));
            values.put("httpproxy.address", localStore.getString("httpproxy.address", "127.0.0.1"));
            values.put("httpproxy.port", localStore.getString("httpproxy.port", "4444"));
            values.put("socksproxy.enabled", localStore.getString("socksproxy.enabled", "false"));
            values.put(
                    "socksproxy.address", localStore.getString("socksproxy.address", "127.0.0.1"));
            values.put("socksproxy.port", localStore.getString("socksproxy.port", "4447"));
            values.put("sam.enabled", localStore.getString("sam.enabled", "false"));
            values.put("sam.address", localStore.getString("sam.address", "127.0.0.1"));
            values.put("sam.port", localStore.getString("sam.port", "7656"));
            values.put("upnp.enabled", localStore.getString("upnp.enabled", "true"));
            values.put("upnp.name", localStore.getString("upnp.name", "openi2pd"));
            final String loadedPort = localStore.getString("port", "auto");
            values.put("port", RouterConfigStore.displayRouterPort(loadedPort));

            mainHandler.post(() -> {
                if (viewDestroyed || !isAdded() || generation != loadGeneration) {
                    return;
                }
                store = localStore;
                storedPortValue = loadedPort;
                configValues = values;
                bindPreferences();
                enableConfigRows(true);
                restoreEditor();
            });
        });
    }

    private void bindPreferences() {
        bindNotificationSettings();

        bindSwitch("ipv4EnablePreference", "ipv4", true);
        bindSwitch("ipv6EnablePreference", "ipv6", false);
        bindSwitch("ntcp2EnablePreference", "ntcp2.enabled", true);
        bindSwitch("ntcp2PublishPreference", "ntcp2.published", true);
        bindSwitch("isolatedReseed", "privsep.reseedverifier", false);
        bindSwitch("ssuEnablePreference", "ssu2.enabled", true);
        bindText("portPreference", "port", "auto", Kind.ROUTER_PORT);

        bindSwitch("noTransitPreference", "notransit", false);
        bindSwitch("floodfillPreference", "floodfill", false);
        bindSwitch("trafficArchivePreference", "trafficarchive", false);
        bindText("transitTunnelPreference", "limits.transittunnels", "3000", Kind.POSITIVE_INTEGER);

        bindList("bandwidthPreference", "bandwidth", "L");
        bindLogLevel();

        bindSwitch("httpProxyEnablePreference", "httpproxy.enabled", true);
        bindText("httpProxyAddressPreference", "httpproxy.address", "127.0.0.1", Kind.ADDRESS);
        bindText("httpProxyPortPreference", "httpproxy.port", "4444", Kind.PORT);

        bindSwitch("socksProxyEnablePreference", "socksproxy.enabled", false);
        bindText("socksProxyAddressPreference", "socksproxy.address", "127.0.0.1", Kind.ADDRESS);
        bindText("socksProxyPortPreference", "socksproxy.port", "4447", Kind.PORT);

        bindSwitch("samEnablePreference", "sam.enabled", false);
        bindText("samAddressPreference", "sam.address", "127.0.0.1", Kind.ADDRESS);
        bindText("samPortPreference", "sam.port", "7656", Kind.PORT);

        bindSwitch("upnpEnablePreference", "upnp.enabled", true);
        bindText("upnpForwardNamePreference", "upnp.name", "openi2pd", Kind.TEXT);
    }

    private void bindNotificationSettings() {
        Preference preference = findPreference("notificationSettings");
        if (preference == null)
            return;
        boolean enabled =
                NotificationManagerCompat.from(requireContext()).areNotificationsEnabled();
        preference.setSummary(enabled ? R.string.pref_notifications_enabled
                                      : R.string.pref_notifications_disabled);
        preference.setOnPreferenceClickListener(ignored -> {
            if (!isResumed() || isStateSaved())
                return false;
            Intent intent = new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                                    .putExtra(Settings.EXTRA_APP_PACKAGE,
                                            requireContext().getPackageName());
            try {
                startActivity(intent);
            } catch (RuntimeException unavailable) {
                Toast.makeText(requireContext(), R.string.pref_notifications_unavailable,
                             Toast.LENGTH_SHORT)
                        .show();
            }
            return true;
        });
    }

    /*
     * Android 17 asks for local-network access before UPnP/SSDP can
     * reach the gateway. The startup prompt runs once; this row keeps a
     * discoverable status and lets the operator request the permission
     * again or jump to the app's system settings after a denial.
     */
    private void bindLocalNetworkPermission() {
        Preference preference = findPreference("localNetworkPermission");
        if (preference == null)
            return;
        refreshLocalNetworkPermission();
        preference.setOnPreferenceClickListener(ignored -> {
            if (!isResumed() || isStateSaved())
                return false;
            if (Build.VERSION.SDK_INT < 37) {
                Toast.makeText(requireContext(), R.string.pref_local_network_not_required,
                             Toast.LENGTH_SHORT)
                        .show();
                return true;
            }
            if (hasLocalNetworkPermission()) {
                Toast.makeText(requireContext(), R.string.pref_local_network_granted,
                             Toast.LENGTH_SHORT)
                        .show();
                return true;
            }
            showLocalNetworkDialog();
            return true;
        });
    }

    private void refreshLocalNetworkPermission() {
        if (getPreferenceScreen() == null)
            return;
        Preference preference = findPreference("localNetworkPermission");
        if (preference == null)
            return;
        int summary;
        if (Build.VERSION.SDK_INT < 37)
            summary = R.string.pref_local_network_not_required;
        else if (hasLocalNetworkPermission())
            summary = R.string.pref_local_network_granted;
        else
            summary = R.string.pref_local_network_denied;
        preference.setSummary(summary);
    }

    private boolean hasLocalNetworkPermission() {
        return Build.VERSION.SDK_INT >= 37
                && ContextCompat.checkSelfPermission(
                           requireContext(), PERMISSION_ACCESS_LOCAL_NETWORK)
                        == PackageManager.PERMISSION_GRANTED;
    }

    private void showLocalNetworkDialog() {
        var token = dialogs.token();
        if (!dialogs.isCurrent(token) || !isResumed() || isStateSaved())
            return;
        var dialog = UiFactory.review(requireContext())
                             .setTitle(R.string.pref_local_network_title)
                             .setMessage(R.string.pref_local_network_dialog)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setNeutralButton(R.string.pref_local_network_open_settings,
                                     (source, which) -> openAppSettings())
                             .setPositiveButton(R.string.pref_local_network_request,
                                     (source, which) -> requestLocalNetworkPermission())
                             .create();
        UiAppearance.protect(dialog);
        var registration = dialogs.replace(token, dialog::dismiss);
        if (registration == null)
            return;
        dialog.setOnDismissListener(ignored -> dialogs.dismissed(registration));
        try {
            dialog.show();
        } catch (RuntimeException failure) {
            dialogs.dismissed(registration);
            throw failure;
        }
    }

    private void requestLocalNetworkPermission() {
        if (!isAdded() || isStateSaved())
            return;
        try {
            localNetworkPermission.launch(PERMISSION_ACCESS_LOCAL_NETWORK);
        } catch (RuntimeException unavailable) {
            Toast.makeText(requireContext(), R.string.pref_local_network_unavailable,
                         Toast.LENGTH_SHORT)
                    .show();
        }
    }

    private void openAppSettings() {
        if (!isAdded() || isStateSaved())
            return;
        Intent intent = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                Uri.parse("package:" + requireContext().getPackageName()));
        try {
            startActivity(intent);
        } catch (RuntimeException unavailable) {
            Toast.makeText(requireContext(), R.string.pref_local_network_unavailable,
                         Toast.LENGTH_SHORT)
                    .show();
        }
    }

    private void bindAutostart(boolean enabled) {
        SwitchPreferenceCompat preference = findPreference("autostartEnabled");
        if (preference == null) {
            return;
        }
        final int generation = ++autostartGeneration;
        ++autostartReadGeneration;
        preference.setEnabled(true);
        preference.setChecked(enabled);
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            if (!(newValue instanceof Boolean enabledValue) || !preference.isEnabled()
                    || !isResumed() || isStateSaved()) {
                return false;
            }
            boolean previous = preference.isChecked();
            preference.setEnabled(false);
            ++autostartReadGeneration;
            Context appContext = requireContext().getApplicationContext();
            if (appContext == null) {
                appContext = requireContext();
            }
            final Context markerContext = appContext;
            Runnable task = () -> {
                boolean applied;
                try {
                    applied = AutoStartController.setEnabled(markerContext, enabledValue, false);
                } catch (RuntimeException unavailable) {
                    applied = false;
                }
                final boolean result = applied;
                mainHandler.post(() -> {
                    if (viewDestroyed || !isAdded() || generation != autostartGeneration) {
                        return;
                    }
                    preference.setEnabled(true);
                    if (!result) {
                        Toast.makeText(requireContext(), R.string.pref_autostart_failed,
                                     Toast.LENGTH_SHORT)
                                .show();
                        preference.setChecked(previous);
                        return;
                    }
                    if (enabledValue && isResumed() && !isStateSaved()) {
                        try {
                            AutoStartController.openVendorAutostartSettings(requireContext());
                        } catch (RuntimeException ignored) {
                            // The marker is already saved; the vendor screen is optional.
                        }
                    }
                });
            };
            try {
                CONFIG_IO.execute(task);
            } catch (RuntimeException unavailable) {
                preference.setEnabled(true);
                preference.setChecked(previous);
                Toast.makeText(requireContext(), R.string.pref_autostart_failed, Toast.LENGTH_SHORT)
                        .show();
                return false;
            }
            return true;
        });
    }

    private void refreshAutostart() {
        if (getPreferenceScreen() == null) {
            return;
        }
        SwitchPreferenceCompat preference = findPreference("autostartEnabled");
        if (preference == null) {
            return;
        }
        Context appContext = requireContext().getApplicationContext();
        if (appContext == null) {
            appContext = requireContext();
        }
        final Context markerContext = appContext;
        final int expected = ++autostartReadGeneration;
        Runnable task = () -> {
            boolean enabled = false;
            boolean readable = true;
            try {
                enabled = AutoStartController.isEnabled(markerContext);
            } catch (RuntimeException unavailable) {
                readable = false;
            }
            final boolean value = enabled;
            final boolean success = readable;
            mainHandler.post(() -> {
                if (viewDestroyed || !isAdded() || expected != autostartReadGeneration) {
                    return;
                }
                SwitchPreferenceCompat current = findPreference("autostartEnabled");
                if (current == null) {
                    return;
                }
                if (!success) {
                    if (current.isEnabled()) {
                        Toast.makeText(requireContext(), R.string.pref_autostart_read_failed,
                                     Toast.LENGTH_SHORT)
                                .show();
                    }
                    return;
                }
                if (current.isEnabled()) {
                    current.setChecked(value);
                }
            });
        };
        try {
            CONFIG_IO.execute(task);
        } catch (RuntimeException unavailable) {
            if (!viewDestroyed && isAdded() && preference.isEnabled()) {
                Toast.makeText(requireContext(), R.string.pref_autostart_read_failed,
                             Toast.LENGTH_SHORT)
                        .show();
            }
        }
    }

    private void bindSwitch(@NonNull String key, @NonNull String configKey, boolean defaultValue) {
        SwitchPreferenceCompat preference = findPreference(key);
        if (preference == null) {
            return;
        }
        preference.setChecked(
                RouterConfigStore.parseBoolean(configValues.get(configKey), defaultValue));
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            if (!(newValue instanceof Boolean value)) {
                return false;
            }
            boolean previous = preference.isChecked();
            return persist(preference, configKey, Boolean.toString(value),
                    () -> showApplyMode(configKey), () -> preference.setChecked(previous));
        });
    }

    private void bindList(
            @NonNull String key, @NonNull String configKey, @NonNull String defaultValue) {
        ListPreference preference = findPreference(key);
        if (preference == null) {
            return;
        }
        preference.setValue(configValues.getOrDefault(configKey, defaultValue));
        describeChoice(preference, R.string.pref_bandwidth_summary);
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            if (newValue == null) {
                return false;
            }
            String value = newValue.toString().trim();
            if (!RouterConfigStore.isSafeValue(value) || preference.findIndexOfValue(value) < 0) {
                Toast.makeText(requireContext(), R.string.pref_save_failed, Toast.LENGTH_SHORT)
                        .show();
                return false;
            }
            String previous = preference.getValue();
            return persist(preference, configKey, value,
                    () -> showApplyMode(configKey), () -> preference.setValue(previous));
        });
    }

    private static void describeChoice(ListPreference preference, @StringRes int guidance) {
        Preference.SummaryProvider<ListPreference> provider = row -> {
            CharSequence selected = row.getEntry();
            String description = row.getContext().getString(guidance);
            return selected == null ? description : selected + "\n" + description;
        };
        preference.setSummaryProvider(provider);
    }

    /*
     * Per-app language selection. AppCompat stores the choice without
     * touching the device locale; an empty locale list follows the
     * system. This is the only runtime locale override allowed in the
     * app.
     */
    private void bindLanguagePreference() {
        ListPreference preference = findPreference("uiLanguagePreference");
        if (preference == null) {
            return;
        }
        LocaleListCompat locales = AppCompatDelegate.getApplicationLocales();
        String tag = locales.isEmpty() ? "system" : UiText.languageChoice(locales.get(0));
        if (!Arrays.asList(preference.getEntryValues()).contains(tag)) {
            tag = "system";
        }
        preference.setValue(tag);
        updateLanguageSummary(preference, tag);
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            if (!(newValue instanceof String value) || preference.findIndexOfValue(value) < 0
                    || !isResumed() || isStateSaved()) {
                return false;
            }
            if ("system".equals(value)) {
                AppCompatDelegate.setApplicationLocales(LocaleListCompat.getEmptyLocaleList());
            } else {
                AppCompatDelegate.setApplicationLocales(LocaleListCompat.forLanguageTags(value));
            }
            updateLanguageSummary(preference, value);
            return true;
        });
    }

    private static void updateLanguageSummary(ListPreference preference, String value) {
        CharSequence[] values = preference.getEntryValues();
        CharSequence[] labels = preference.getEntries();
        for (int i = 0; i < values.length && i < labels.length; i++) {
            if (value.contentEquals(values[i])) {
                preference.setSummary(labels[i]);
                return;
            }
        }
    }

    /*
     * Runtime apply control for the log level.
     *
     * <p>The preference file keeps the value for the next start; a
     * running router is updated through the service's typed worker
     * action so the new level takes effect without a restart. The
     * accepted values come from the same {@code pref_loglevel_values}
     * array used by the list, which mirrors the exact closed set the
     * native logger accepts.</p>
     */
    private void bindLogLevel() {
        ListPreference preference = findPreference("logLevelPreference");
        if (preference == null) {
            return;
        }
        final String[] accepted = getResources().getStringArray(R.array.pref_loglevel_values);
        String current = configValues.get("log");
        if (current != null && isAcceptedLogLevel(accepted, current)) {
            preference.setValue(current);
        }
        describeChoice(preference, R.string.pref_log_level_summary);
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            if (newValue == null) {
                return false;
            }
            String value = newValue.toString().trim();
            if (!isAcceptedLogLevel(accepted, value)) {
                Toast.makeText(requireContext(), R.string.pref_invalid_value, Toast.LENGTH_SHORT)
                        .show();
                return false;
            }
            String previous = preference.getValue();
            return persist(preference, "log", value,
                    () -> applyRuntimeLogLevel(value), () -> preference.setValue(previous));
        });
    }

    private static boolean isAcceptedLogLevel(@NonNull String[] accepted, @NonNull String value) {
        for (String candidate : accepted) {
            if (candidate.equals(value)) {
                return true;
            }
        }
        return false;
    }

    /*
     * Hand the saved level to the running logger. A stopped router
     * keeps the value in the file and applies it on the next start; a
     * running router that rejects it is reported as a failure instead
     * of looking applied.
     */
    private void applyRuntimeLogLevel(@NonNull String level) {
        RouterViewModel local = viewModel;
        if (local == null) {
            // Without a view model there is no service bridge, so the
            // saved value can only take effect at the next start.
            Toast.makeText(requireContext(), R.string.pref_apply_restart, Toast.LENGTH_SHORT)
                    .show();
            return;
        }
        final int generation = loadGeneration;
        local.applyRuntimeLogLevel(level, applied -> {
            if (viewDestroyed || !isAdded() || generation != loadGeneration) {
                return;
            }
            if (Boolean.TRUE.equals(applied)) {
                Toast.makeText(
                             requireContext(), R.string.pref_log_level_applied, Toast.LENGTH_SHORT)
                        .show();
                return;
            }
            RouterSnapshot snapshot = local.getSnapshot().getValue();
            Toast.makeText(requireContext(),
                         snapshot != null && snapshot.nativeStarted()
                                 ? R.string.pref_log_level_failed
                                 : R.string.pref_apply_restart,
                         Toast.LENGTH_SHORT)
                    .show();
        });
    }

    private void bindText(@NonNull String key, @NonNull String configKey,
            @NonNull String defaultValue, @NonNull Kind kind) {
        EditTextPreference preference = findPreference(key);
        if (preference == null) {
            return;
        }
        editKinds.put(key, kind);
        String current = configValues.get(configKey);
        preference.setText(current == null ? defaultValue : current);
        preference.setSummaryProvider(EditTextPreference.SimpleSummaryProvider.getInstance());
        preference.setOnPreferenceChangeListener((changed, newValue) -> {
            String value = newValue == null ? "" : newValue.toString().trim();
            if (!isValid(value, kind)) {
                Toast.makeText(requireContext(), validationMessage(kind), Toast.LENGTH_SHORT)
                        .show();
                return false;
            }
            String storedValue = kind == Kind.ROUTER_PORT
                    ? RouterConfigStore.normalizeRouterPortForStorage(value)
                    : value;
            String displayValue = kind == Kind.ROUTER_PORT
                    ? RouterConfigStore.displayRouterPort(storedValue)
                    : value;
            String previous = preference.getText();
            return persist(preference, configKey, storedValue,
                    () -> {
                        if (kind == Kind.ROUTER_PORT) {
                            storedPortValue = storedValue;
                            preference.setText(displayValue);
                        }
                        showApplyMode(configKey);
                    },
                    () -> preference.setText(previous));
        });
    }

    /*
     * Serialize a configuration write and fence its UI completion.
     *
     * <p>Admission occurs on the main thread. The worker borrows the
     * captured store and values; completion callbacks run on the main
     * thread only while the same view generation is current. Disable
     * just the saving row to prevent a delayed rollback from undoing
     * another accepted edit to the same option.</p>
     *
     * <p>View teardown does not cancel a write already admitted to the
     * executor. Generation fencing prevents stale widget changes, not
     * persistence, so callbacks must not be the sole owners of required
     * file cleanup or other background-operation resources.</p>
     */
    private boolean persist(@NonNull Preference row, @NonNull String key, @NonNull String value,
            @NonNull Runnable onSuccess, @NonNull Runnable onFailure) {
        RouterConfigStore localStore = store;
        if (localStore == null || !row.isEnabled() || !isResumed() || isStateSaved())
            return false;
        row.setEnabled(false);
        final int generation = loadGeneration;
        CONFIG_IO.execute(() -> {
            boolean saved = localStore.setOption(key, value);
            mainHandler.post(() -> {
                if (viewDestroyed || !isAdded() || generation != loadGeneration) {
                    return;
                }
                row.setEnabled(true);
                if (saved) {
                    onSuccess.run();
                } else {
                    Toast.makeText(requireContext(), R.string.pref_save_failed, Toast.LENGTH_SHORT)
                            .show();
                    onFailure.run();
                }
            });
        });
        return true;
    }

    private boolean isValid(@NonNull String value, @NonNull Kind kind) {
        if (value.isEmpty() || value.length() > 512 || !RouterConfigStore.isSafeValue(value)) {
            return false;
        }
        return switch (kind) {
            case ROUTER_PORT -> "auto".equalsIgnoreCase(value) || isPort(value);
            case PORT -> isPort(value);
            case ADDRESS -> isAddress(value);
            case POSITIVE_INTEGER -> isPositiveInteger(value);
            case TEXT -> true;
        };
    }

    private static boolean isPort(@NonNull String value) {
        return RouterConfigStore.isValidPort(value);
    }

    private static boolean isPositiveInteger(@NonNull String value) {
        if (value.isEmpty() || value.length() > 7) {
            return false;
        }
        for (int i = 0; i < value.length(); i++) {
            if (value.charAt(i) < '0' || value.charAt(i) > '9') {
                return false;
            }
        }
        int parsed = Integer.parseInt(value);
        return parsed > 0 && parsed <= 1_000_000;
    }

    private static boolean isAddress(@NonNull String value) {
        if (value.length() > 255) {
            return false;
        }
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            boolean allowed = Character.isLetterOrDigit(c) || c == '.' || c == ':' || c == '-'
                    || c == '_' || c == '[' || c == ']' || c == '%';
            if (!allowed) {
                return false;
            }
        }
        return true;
    }

    @StringRes
    private int validationMessage(@NonNull Kind kind) {
        return switch (kind) {
            case ROUTER_PORT -> R.string.pref_port_summary;
            case PORT -> R.string.pref_invalid_port;
            case ADDRESS -> R.string.pref_invalid_address;
            case POSITIVE_INTEGER -> R.string.pref_invalid_positive;
            case TEXT -> R.string.pref_invalid_value;
        };
    }

    private void showApplyMode(@NonNull String configKey) {
        RouterConfigStore localStore = store;
        if (localStore == null) {
            return;
        }
        RouterConfigStore.ApplyMode mode = localStore.applyModeFor(configKey);
        if (mode == null) {
            return;
        }
        switch (mode) {
        case HOT ->
            Toast.makeText(requireContext(), R.string.pref_apply_hot, Toast.LENGTH_SHORT).show();
        case RELOAD_TUNNELS ->
            Toast.makeText(requireContext(), R.string.pref_apply_reload, Toast.LENGTH_SHORT).show();
        case RESTART -> {
            Toast.makeText(requireContext(), R.string.pref_apply_restart, Toast.LENGTH_SHORT)
                    .show();
            showRestartDialog();
        }
        }
    }

    /*
     * Delegate the one-shot confirmation to its foreground service
     * session. Never displace a newer editor or start a stopped router.
     */
    private void showRestartDialog() {
        var token = dialogs.token();
        if (!(getActivity() instanceof MainActivity activity) || !dialogs.isCurrent(token))
            return;
        boolean canConfirm = canRestart(token);
        boolean editorShowing = editor != null && editor.isShowing();
        boolean dialogShowing = restartDialog != null && restartDialog.isShowing();
        if (SettingsRestart.shouldDefer(canConfirm, editorShowing, dialogShowing)) {
            restartPending = true;
            return;
        }
        if (!SettingsRestart.canOffer(canConfirm, editorShowing, dialogShowing))
            return;
        restartPending = false;
        var dialog = activity.confirm(R.string.pref_restart_required_title,
                R.string.pref_restart_required_message, R.string.pref_restart_now,
                () -> canRestart(token), viewModel::restartRouter);
        if (dialog != null) {
            restartDialog = dialog;
            dialog.getButton(DialogInterface.BUTTON_NEGATIVE).setText(R.string.pref_later);
        }
    }

    private boolean canRestart(UiDialogEpoch.Token token) {
        RouterViewModel local = viewModel;
        boolean routerCanRestart =
                local != null && UiFormat.canRestart(local.getSnapshot().getValue());
        return SettingsRestart.canConfirm(dialogs.isCurrent(token), isResumed(), isStateSaved(),
                isAdded() && getView() != null && local != null, routerCanRestart);
    }
}
