/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SetupFragment.
 *
 * First-run setup wizard shown before the dashboard on fresh installs.
 */

package dev.uhden.i2pd.router;

import android.Manifest;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.OnBackPressedCallback;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.appcompat.widget.SwitchCompat;
import androidx.core.content.ContextCompat;
import androidx.core.widget.TextViewCompat;
import androidx.fragment.app.Fragment;
import androidx.lifecycle.Lifecycle;

import com.google.android.material.button.MaterialButton;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Guided fresh-install setup: welcome, optional permissions, background
 * reliability and a final hand-off to the dashboard.
 *
 * <p>The wizard never starts the router itself. It stores the optional
 * start-at-boot choice off the UI thread on completion, then asks
 * {@link MainActivity} to mark setup complete and begin the normal
 * first-launch flow. Skipping leaves the existing start-at-boot marker
 * untouched. Back moves to the previous step, and Back on the welcome
 * step exits without marking setup complete.</p>
 */
public final class SetupFragment extends Fragment {
    private static final int PAGE_COUNT = 4;
    private static final int PAGE_WELCOME = 0;
    private static final int PAGE_PERMISSIONS = 1;
    private static final int PAGE_BACKGROUND = 2;
    private static final int PAGE_READY = 3;
    private static final String STATE_STEP = "setup_step";
    private static final String STATE_AUTOSTART = "setup_autostart";
    private static final String STATE_AUTOSTART_LOADED = "setup_autostart_loaded";
    private static final String STATE_PENDING_FINISH = "setup_pending_finish";
    private static final String STATE_PENDING_COMPLETION = "setup_pending_completion";
    private static final String PERMISSION_ACCESS_LOCAL_NETWORK =
            "android.permission.ACCESS_LOCAL_NETWORK";

    private static final ExecutorService SETUP_IO = Executors.newSingleThreadExecutor(runnable -> {
        Thread thread = new Thread(runnable, "i2pd-setup-io");
        thread.setDaemon(true);
        return thread;
    });

    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Runnable completionAttempt = this::attemptPendingCompletion;
    private final ActivityResultLauncher<String[]> permissionRequest = registerForActivityResult(
            new ActivityResultContracts.RequestMultiplePermissions(), ignored -> render());

    private final OnBackPressedCallback backCallback = new OnBackPressedCallback(true) {
        @Override
        public void handleOnBackPressed() {
            if (!isAdded() || viewDestroyed || saving)
                return;
            if (handleBack())
                return;
            setEnabled(false);
            if (getActivity() != null)
                getActivity().finish();
        }
    };

    /**
     * Move to the previous step when possible.
     *
     * @return whether the event was consumed by an earlier wizard step
     */
    boolean handleBack() {
        if (saving)
            return true;
        if (!isAdded() || viewDestroyed || step <= 0)
            return false;
        pendingFinish = false;
        step--;
        render();
        return true;
    }

    private int step;
    private int generation;
    private int autostartReadGeneration;
    private boolean autoStart;
    private boolean autoStartLoaded;
    private boolean bindingAutostart;
    private boolean pendingFinish;
    private boolean saving;
    private boolean pendingCompletion;
    private boolean viewDestroyed;

    private View root;
    private TextView stepLabel;
    private LinearLayout[] pages;
    private TextView permissionNotificationStatus;
    private TextView permissionLocalStatus;
    private MaterialButton grantPermissions;
    private TextView batteryStatus;
    private MaterialButton batteryButton;
    private SwitchCompat startAtBoot;
    private MaterialButton backButton;
    private MaterialButton skipButton;
    private MaterialButton nextButton;

    @Nullable
    @Override
    public View onCreateView(@NonNull LayoutInflater inflater, @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        if (savedInstanceState != null) {
            step = Math.max(0, Math.min(savedInstanceState.getInt(STATE_STEP, 0), PAGE_COUNT - 1));
            autoStart = savedInstanceState.getBoolean(STATE_AUTOSTART, false);
            autoStartLoaded =
                    savedInstanceState.getBoolean(STATE_AUTOSTART_LOADED, false);
            pendingFinish = savedInstanceState.getBoolean(STATE_PENDING_FINISH, false);
            pendingCompletion =
                    savedInstanceState.getBoolean(STATE_PENDING_COMPLETION, false);
        } else {
            step = PAGE_WELCOME;
            autoStart = false;
            autoStartLoaded = false;
        }
        Context context = requireContext();
        UiFactory.Column column = UiFactory.scrollingColumn(context);
        root = column.scroll();
        LinearLayout content = column.content();
        content.addView(label(
                context, R.string.setup_title, R.style.TextAppearance_OpenI2Pd_SectionTitle, true));
        stepLabel =
                label(context, R.string.setup_step, R.style.TextAppearance_OpenI2Pd_Label, false);
        stepLabel.setId(R.id.setup_step_label);
        stepLabel.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        content.addView(stepLabel);

        pages = new LinearLayout[PAGE_COUNT];
        for (int i = 0; i < PAGE_COUNT; ++i) {
            LinearLayout page = new LinearLayout(context);
            page.setOrientation(LinearLayout.VERTICAL);
            page.setLayoutParams(new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            pages[i] = page;
            content.addView(page);
        }

        pages[PAGE_WELCOME].addView(label(context, R.string.setup_welcome_title,
                R.style.TextAppearance_OpenI2Pd_SectionTitle, true));
        pages[PAGE_WELCOME].addView(body(context, R.string.setup_welcome_body));

        pages[PAGE_PERMISSIONS].addView(label(context, R.string.setup_permissions_title,
                R.style.TextAppearance_OpenI2Pd_SectionTitle, true));
        pages[PAGE_PERMISSIONS].addView(body(context, R.string.setup_permissions_body));
        pages[PAGE_PERMISSIONS].addView(body(context, R.string.setup_permission_notifications));
        permissionNotificationStatus = label(context, R.string.setup_permission_denied,
                R.style.TextAppearance_OpenI2Pd_Label, false);
        permissionNotificationStatus.setAccessibilityLiveRegion(
                View.ACCESSIBILITY_LIVE_REGION_POLITE);
        pages[PAGE_PERMISSIONS].addView(permissionNotificationStatus);
        pages[PAGE_PERMISSIONS].addView(body(context, R.string.setup_permission_local_network));
        permissionLocalStatus = label(context, R.string.setup_permission_denied,
                R.style.TextAppearance_OpenI2Pd_Label, false);
        permissionLocalStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        pages[PAGE_PERMISSIONS].addView(permissionLocalStatus);
        grantPermissions = UiFactory.button(context);
        grantPermissions.setText(R.string.setup_permissions_grant);
        grantPermissions.setOnClickListener(ignored -> requestMissingPermissions());
        pages[PAGE_PERMISSIONS].addView(grantPermissions);

        pages[PAGE_BACKGROUND].addView(label(context, R.string.setup_background_title,
                R.style.TextAppearance_OpenI2Pd_SectionTitle, true));
        pages[PAGE_BACKGROUND].addView(body(context, R.string.setup_background_body));
        startAtBoot = new SwitchCompat(context);
        startAtBoot.setText(R.string.setup_start_on_boot);
        startAtBoot.setMinHeight(
                context.getResources().getDimensionPixelSize(R.dimen.touch_target));
        startAtBoot.setChecked(autoStart);
        startAtBoot.setOnCheckedChangeListener((button, checked) -> {
            if (bindingAutostart)
                return;
            autoStart = checked;
            autoStartLoaded = true;
            ++autostartReadGeneration;
        });
        pages[PAGE_BACKGROUND].addView(startAtBoot);
        batteryStatus = label(context, R.string.setup_battery_checking,
                R.style.TextAppearance_OpenI2Pd_Label, false);
        batteryStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        pages[PAGE_BACKGROUND].addView(batteryStatus);
        batteryButton = UiFactory.button(context);
        batteryButton.setText(R.string.setup_battery_action);
        batteryButton.setOnClickListener(ignored -> requestBatteryExemption());
        pages[PAGE_BACKGROUND].addView(batteryButton);

        pages[PAGE_READY].addView(label(context, R.string.setup_ready_title,
                R.style.TextAppearance_OpenI2Pd_SectionTitle, true));
        pages[PAGE_READY].addView(body(context, R.string.setup_ready_body));

        nextButton = UiFactory.button(context);
        nextButton.setId(R.id.setup_next);
        nextButton.setText(R.string.setup_next);
        nextButton.setOnClickListener(ignored -> next());
        content.addView(nextButton);

        LinearLayout secondary = new LinearLayout(context);
        secondary.setOrientation(LinearLayout.HORIZONTAL);
        backButton = UiFactory.button(context);
        backButton.setId(R.id.setup_back);
        backButton.setText(R.string.setup_back);
        backButton.setOnClickListener(ignored -> {
            if (step > 0 && !saving) {
                pendingFinish = false;
                step--;
                render();
            }
        });
        secondary.addView(backButton, weighted());
        skipButton = UiFactory.button(context);
        skipButton.setId(R.id.setup_skip);
        skipButton.setText(R.string.setup_skip);
        skipButton.setOnClickListener(ignored -> {
            if (!saving)
                completeSetup();
        });
        secondary.addView(skipButton, weighted());
        content.addView(secondary);
        return root;
    }

    @Override
    public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);
        viewDestroyed = false;
        requireActivity().getOnBackPressedDispatcher().addCallback(
                getViewLifecycleOwner(), backCallback);
        render();
        if (!autoStartLoaded)
            refreshAutostart();
    }

    @Override
    public void onStart() {
        super.onStart();
        schedulePendingCompletion();
    }

    @Override
    public void onResume() {
        super.onResume();
        if (viewDestroyed || !isAdded())
            return;
        schedulePendingCompletion();
        render();
    }

    @Override
    public void onStop() {
        mainHandler.removeCallbacks(completionAttempt);
        super.onStop();
    }

    /*
     * Completion commits a Fragment transaction, which is illegal after the
     * parent state is saved. Wait for RESUMED and a clean parent manager; only
     * a resumed fragment retries while state remains saved.
     */
    private void schedulePendingCompletion() {
        if (viewDestroyed || !isAdded() || !pendingCompletion || saving)
            return;
        mainHandler.removeCallbacks(completionAttempt);
        mainHandler.post(completionAttempt);
    }

    private void attemptPendingCompletion() {
        if (viewDestroyed || !isAdded() || !pendingCompletion || saving)
            return;
        if (!getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.RESUMED)
                || getParentFragmentManager().isStateSaved()) {
            if (getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.RESUMED))
                mainHandler.postDelayed(completionAttempt, 100L);
            return;
        }
        if (completeSetup())
            pendingCompletion = false;
    }

    @Override
    public void onSaveInstanceState(@NonNull Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putInt(STATE_STEP, step);
        outState.putBoolean(STATE_AUTOSTART, autoStart);
        outState.putBoolean(STATE_AUTOSTART_LOADED, autoStartLoaded);
        outState.putBoolean(STATE_PENDING_FINISH, pendingFinish);
        outState.putBoolean(STATE_PENDING_COMPLETION, pendingCompletion);
    }

    @Override
    public void onDestroyView() {
        viewDestroyed = true;
        saving = false;
        pendingFinish = false;
        pendingCompletion = false;
        bindingAutostart = false;
        generation++;
        ++autostartReadGeneration;
        mainHandler.removeCallbacksAndMessages(null);
        root = null;
        pages = null;
        stepLabel = null;
        permissionNotificationStatus = null;
        permissionLocalStatus = null;
        grantPermissions = null;
        batteryStatus = null;
        batteryButton = null;
        startAtBoot = null;
        backButton = null;
        skipButton = null;
        nextButton = null;
        super.onDestroyView();
    }

    private static LinearLayout.LayoutParams weighted() {
        return new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
    }

    private static TextView label(Context context, int text, int appearance, boolean heading) {
        TextView view = new TextView(context);
        TextViewCompat.setTextAppearance(view, appearance);
        view.setText(text);
        if (heading)
            view.setAccessibilityHeading(true);
        view.setLayoutParams(new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return view;
    }

    private static TextView body(Context context, int text) {
        TextView view = label(context, text, R.style.TextAppearance_OpenI2Pd_Body, false);
        int top = context.getResources().getDimensionPixelSize(R.dimen.margin_small);
        view.setPadding(0, top, 0, top);
        return view;
    }

    private void render() {
        if (viewDestroyed || !isAdded() || pages == null)
            return;
        stepLabel.setText(getString(R.string.setup_step, step + 1, PAGE_COUNT));
        for (int i = 0; i < pages.length; ++i)
            pages[i].setVisibility(i == step ? View.VISIBLE : View.GONE);
        renderPermissions();
        renderBattery();
        backButton.setVisibility(step > 0 ? View.VISIBLE : View.GONE);
        skipButton.setVisibility(step < PAGE_COUNT - 1 ? View.VISIBLE : View.GONE);
        nextButton.setText(step == PAGE_COUNT - 1 ? R.string.setup_finish : R.string.setup_next);
        nextButton.setEnabled(!saving);
        backButton.setEnabled(!saving);
        skipButton.setEnabled(!saving);
        startAtBoot.setEnabled(!saving);
        batteryButton.setEnabled(!saving);
    }

    private void renderPermissions() {
        boolean notificationRequired = Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU;
        boolean notificationGranted = !notificationRequired
                || ContextCompat.checkSelfPermission(
                           requireContext(), Manifest.permission.POST_NOTIFICATIONS)
                        == android.content.pm.PackageManager.PERMISSION_GRANTED;
        permissionNotificationStatus.setText(!notificationRequired
                        ? R.string.setup_permission_not_required
                        : (notificationGranted ? R.string.setup_permission_granted
                                               : R.string.setup_permission_denied));
        boolean localRequired = Build.VERSION.SDK_INT >= 37;
        boolean localGranted = !localRequired
                || ContextCompat.checkSelfPermission(
                           requireContext(), PERMISSION_ACCESS_LOCAL_NETWORK)
                        == android.content.pm.PackageManager.PERMISSION_GRANTED;
        permissionLocalStatus.setText(!localRequired
                        ? R.string.setup_permission_not_required
                        : (localGranted ? R.string.setup_permission_granted
                                        : R.string.setup_permission_denied));
        grantPermissions.setVisibility(missingPermissions().isEmpty() ? View.GONE : View.VISIBLE);
        grantPermissions.setEnabled(!saving);
    }

    private void renderBattery() {
        if (batteryStatus == null || batteryButton == null)
            return;
        PowerManager powerManager =
                (PowerManager) requireContext().getSystemService(Context.POWER_SERVICE);
        boolean exempt = powerManager != null
                && powerManager.isIgnoringBatteryOptimizations(requireContext().getPackageName());
        batteryStatus.setText(
                exempt ? R.string.setup_battery_exempt : R.string.setup_battery_optimized);
        batteryButton.setVisibility(exempt ? View.GONE : View.VISIBLE);
    }

    private List<String> missingPermissions() {
        List<String> missing = new ArrayList<>(2);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && ContextCompat.checkSelfPermission(
                           requireContext(), Manifest.permission.POST_NOTIFICATIONS)
                        != android.content.pm.PackageManager.PERMISSION_GRANTED)
            missing.add(Manifest.permission.POST_NOTIFICATIONS);
        if (Build.VERSION.SDK_INT >= 37
                && ContextCompat.checkSelfPermission(
                           requireContext(), PERMISSION_ACCESS_LOCAL_NETWORK)
                        != android.content.pm.PackageManager.PERMISSION_GRANTED)
            missing.add(PERMISSION_ACCESS_LOCAL_NETWORK);
        return missing;
    }

    private void requestMissingPermissions() {
        if (saving)
            return;
        List<String> missing = missingPermissions();
        if (missing.isEmpty()) {
            render();
            return;
        }
        try {
            permissionRequest.launch(missing.toArray(new String[0]));
        } catch (RuntimeException unavailable) {
            Toast.makeText(requireContext(), R.string.setup_permission_failed, Toast.LENGTH_SHORT)
                    .show();
        }
    }

    @SuppressLint("BatteryLife")
    private void requestBatteryExemption() {
        if (saving)
            return;
        Intent request = new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                Uri.parse("package:" + requireContext().getPackageName()));
        try {
            startActivity(request);
        } catch (RuntimeException unavailable) {
            try {
                startActivity(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS));
            } catch (RuntimeException alsoUnavailable) {
                Toast.makeText(requireContext(), R.string.setup_battery_unavailable,
                             Toast.LENGTH_SHORT)
                        .show();
            }
        }
    }

    private void next() {
        if (saving)
            return;
        if (step < PAGE_COUNT - 1) {
            step++;
            render();
            return;
        }
        finishSetup();
    }

    private void refreshAutostart() {
        final int expected = ++autostartReadGeneration;
        final Context app = requireContext().getApplicationContext();
        final Runnable task = () -> {
            boolean enabled = false;
            boolean readable = true;
            try {
                enabled = AutoStartController.isEnabled(app);
            } catch (RuntimeException unavailable) {
                readable = false;
            }
            final boolean value = enabled;
            final boolean success = readable;
            mainHandler.post(() -> {
                if (viewDestroyed || !isAdded() || expected != autostartReadGeneration)
                    return;
                bindingAutostart = true;
                startAtBoot.setChecked(success && value);
                bindingAutostart = false;
                autoStart = success && value;
                autoStartLoaded = true;
                if (!success) {
                    Toast.makeText(requireContext(), R.string.setup_autostart_failed,
                            Toast.LENGTH_LONG).show();
                }
                if (pendingFinish && !saving && step == PAGE_COUNT - 1) {
                    pendingFinish = false;
                    finishSetup();
                }
            });
        };
        try {
            SETUP_IO.execute(task);
        } catch (RuntimeException unavailable) {
            autoStartLoaded = true;
            Toast.makeText(requireContext(), R.string.setup_autostart_failed, Toast.LENGTH_LONG)
                    .show();
            if (pendingFinish && !saving && step == PAGE_COUNT - 1) {
                pendingFinish = false;
                finishSetup();
            }
        }
    }

    private void finishSetup() {
        if (saving)
            return;
        if (!autoStartLoaded) {
            pendingFinish = true;
            return;
        }
        saving = true;
        render();
        final boolean enabled = autoStart;
        final int expected = generation;
        final Context app = requireContext().getApplicationContext();
        final Runnable task = () -> {
            boolean savedValue;
            try {
                savedValue = AutoStartController.setEnabled(app, enabled, false);
            } catch (RuntimeException unavailable) {
                savedValue = false;
            }
            final boolean saved = savedValue;
            mainHandler.post(() -> {
                if (viewDestroyed || !isAdded() || expected != generation)
                    return;
                saving = false;
                if (!saved) {
                    pendingCompletion = false;
                    render();
                    Toast.makeText(requireContext(), R.string.setup_save_failed, Toast.LENGTH_LONG)
                            .show();
                    return;
                }
                if (!getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED)
                        || getParentFragmentManager().isStateSaved()) {
                    pendingCompletion = true;
                    schedulePendingCompletion();
                    render();
                    return;
                }
                render();
                if (!completeSetup())
                    pendingCompletion = true;
            });
        };
        try {
            SETUP_IO.execute(task);
        } catch (RuntimeException unavailable) {
            saving = false;
            pendingCompletion = false;
            render();
            Toast.makeText(requireContext(), R.string.setup_save_failed, Toast.LENGTH_LONG).show();
        }
    }

    private boolean completeSetup() {
        if (getActivity() instanceof MainActivity main)
            return main.completeSetup();
        return false;
    }
}
