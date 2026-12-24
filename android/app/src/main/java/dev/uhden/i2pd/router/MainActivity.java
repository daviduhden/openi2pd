/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: MainActivity.
 *
 * Single-activity host for the router screens. Screens, back-stack
 * titles and the service banner follow {@link RouterViewModel} state,
 * so rotation or a theme change never restarts the daemon; the first
 * auto-start waits for the notification and Android 17 local-network
 * permission result.
 *
 */

package dev.uhden.i2pd.router;

import android.Manifest;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.PowerManager;
import android.provider.Settings;
import android.text.TextUtils;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.app.ActionBar;
import androidx.appcompat.app.AppCompatActivity;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.core.view.ViewCompat;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.appbar.MaterialToolbar;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.navigation.NavigationBarView;

import java.util.ArrayList;
import java.util.List;
import java.util.function.BooleanSupplier;

/**
 * Single-activity host for the router screens.
 *
 * <p>State is owned by {@link RouterViewModel} and the router service,
 * so recreating the activity (rotation, theme change, font-scale
 * change) never restarts the daemon. The activity renders snapshots and
 * forwards user actions; its start/stop callbacks enable or pause UI
 * observation, rather than stopping the router. The first autostart
 * waits for the startup permission result before requesting service
 * startup.</p>
 */
public class MainActivity extends AppCompatActivity {
    private static final String STATE_SELECTED_NAV = "selected_nav";
    private static final String STATE_START_AFTER_PERMISSION = "start_after_permission";
    private static final String STATE_SETUP_PENDING = "setup_pending";
    private static final String PREF_PENDING_AUTOSTART = "pending_autostart";
    private static final int REQUEST_STARTUP_PERMISSIONS = 3;
    private static final String PERMISSION_ACCESS_LOCAL_NETWORK =
            "android.permission.ACCESS_LOCAL_NETWORK";

    private static final String TAG_DASHBOARD = "dashboard";
    private static final String TAG_NETWORK = "network";
    private static final String TAG_TUNNELS = "tunnels";
    private static final String TAG_STATISTICS = "statistics";
    private static final String TAG_SETTINGS = "settings";
    private static final String TAG_LOGS = "logs";
    private static final String TAG_ABOUT = "about";
    private static final String TAG_TORRENTS = "torrents";
    private static final String TAG_ADDRESS_BOOK = "address_book";
    private static final String TAG_MAIL = "mail";
    private static final String TAG_RUNTIME_ADMIN = "runtime_admin";
    private static final String TAG_SETUP = "setup";
    private static final String STATE_INCOMING_HANDLED = "incoming_torrent_handled";
    private static final String STATE_INCOMING_MAGNET = "incoming_torrent_magnet";
    private static final String STATE_INCOMING_VALUE = "incoming_torrent_value";

    private RouterViewModel viewModel;
    private boolean setupMode;
    private boolean setupDecisionPending;
    private boolean incomingTorrentHandled;
    private MaterialToolbar toolbar;
    private NavigationBarView navigationView;
    private View serviceBanner;
    private TextView serviceBannerText;

    private int selectedItemId = R.id.nav_home;
    private boolean suppressNavigation;
    private RouterSnapshot lastSnapshot;
    private int lastActionMask = -1;
    private boolean everServiceConnected;
    private boolean serviceBannerTimedOut;
    /*
     * One-shot confirmation authority for this visible foreground
     * interval. A connectivity or native-start session change retires
     * pending dialog authority below, so an old confirmation cannot act
     * on a successor service session.
     */
    private final UiConfirmationAuthority confirmations = new UiConfirmationAuthority();
    private boolean confirmationServiceConnected;
    private boolean confirmationNativeStarted;
    /*
     * Defer the very first auto-start until the permission dialog
     * resolves. The preference flag keeps that hand-off across process
     * death during the system dialog; onStart or the permission result
     * clears it.
     */
    private boolean startAfterPermissionResult;
    private boolean pendingAutostart;

    /*
     * Build the single-activity shell and decide whether a first launch
     * may auto-start the router.
     *
     * <p>Main thread. The activity only wires the Material 3 toolbar,
     * navigation bar/rail and service banner to the ViewModel; it never
     * owns the daemon or native state. A fresh task asks for the
     * startup permissions first and defers the auto-start until the
     * result arrives, while a recreated task restores the selected
     * destination instead.</p>
     */
    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            setRecentsScreenshotEnabled(false);
        }
        setContentView(R.layout.activity_main);

        toolbar = findViewById(R.id.toolbar);
        setSupportActionBar(toolbar);
        toolbar.setTitle(R.string.app_name);
        toolbar.setNavigationOnClickListener(
                ignored -> getOnBackPressedDispatcher().onBackPressed());
        applyToolbarLogo();

        serviceBanner = findViewById(R.id.service_banner);
        serviceBannerText = findViewById(R.id.service_banner_text);
        View retry = findViewById(R.id.service_banner_retry);
        if (retry != null) {
            retry.setOnClickListener(ignored -> {
                if (viewModel != null) {
                    viewModel.refresh();
                }
            });
        }

        navigationView = findViewById(R.id.nav_bottom);
        if (navigationView == null) {
            navigationView = findViewById(R.id.nav_rail);
        }
        if (navigationView != null) {
            navigationView.setOnItemSelectedListener(this::onNavigationSelected);
        }

        viewModel = new ViewModelProvider(this).get(RouterViewModel.class);
        pendingAutostart = getSharedPreferences("router_presentation", MODE_PRIVATE)
                                   .getBoolean(PREF_PENDING_AUTOSTART, false);
        if (savedInstanceState != null) {
            startAfterPermissionResult =
                    savedInstanceState.getBoolean(STATE_START_AFTER_PERMISSION, false);
            incomingTorrentHandled =
                    savedInstanceState.getBoolean(STATE_INCOMING_HANDLED, false);
            String restoredIncoming = savedInstanceState.getString(STATE_INCOMING_VALUE);
            if (restoredIncoming != null)
                viewModel.queueIncomingTorrent(new TorrentIntent.Incoming(
                        savedInstanceState.getBoolean(STATE_INCOMING_MAGNET, false),
                        restoredIncoming));
        }

        FragmentManager fragments = getSupportFragmentManager();
        boolean restoreSetup =
                savedInstanceState != null && fragments.findFragmentByTag(TAG_SETUP) != null;
        boolean restorePending = savedInstanceState != null
                && savedInstanceState.getBoolean(STATE_SETUP_PENDING, false);
        if (restoreSetup) {
            enterSetupMode(false);
        } else if (savedInstanceState == null) {
            showDestination(R.id.nav_home);
            requestSetupDecision();
        } else if (restorePending) {
            selectedItemId = savedInstanceState.getInt(STATE_SELECTED_NAV, R.id.nav_home);
            if (fragments.findFragmentById(R.id.fragment_container) == null) {
                showDestination(selectedItemId);
            } else {
                syncNavigationSelection(selectedItemId);
                updateNavigationState();
            }
            requestSetupDecision();
        } else {
            selectedItemId = savedInstanceState.getInt(STATE_SELECTED_NAV, R.id.nav_home);
            if (fragments.findFragmentById(R.id.fragment_container) == null) {
                showDestination(selectedItemId);
            } else {
                syncNavigationSelection(selectedItemId);
                updateNavigationState();
            }
        }
        if (!incomingTorrentHandled) {
            incomingTorrentHandled = true;
            acceptIncomingTorrent(getIntent());
        }

        fragments.addOnBackStackChangedListener(this::updateNavigationState);

        viewModel.getSnapshot().observe(this, snapshot -> {
            boolean started = snapshot != null && snapshot.nativeStarted();
            if (started != confirmationNativeStarted) {
                confirmationNativeStarted = started;
                confirmations.sessionChanged();
            }
            lastSnapshot = snapshot;
            updateToolbarSubtitle();
            int mask = (UiFormat.gracefulActive(snapshot) ? 1 : 0)
                    | (UiFormat.canGraceful(snapshot) ? 2 : 0)
                    | (UiFormat.isConnected(snapshot) ? 4 : 0)
                    | (UiFormat.canStop(snapshot) ? 8 : 0)
                    | (snapshot != null && snapshot.reseeding() ? 16 : 0);
            if (mask != lastActionMask) {
                lastActionMask = mask;
                invalidateOptionsMenu();
            }
        });

        viewModel.getServiceConnected().observe(this, connected -> {
            boolean isConnected = Boolean.TRUE.equals(connected);
            if (isConnected != confirmationServiceConnected) {
                confirmationServiceConnected = isConnected;
                confirmations.sessionChanged();
            }
            if (isConnected) {
                everServiceConnected = true;
                serviceBannerTimedOut = false;
            }
            updateServiceBanner(isConnected);
        });
        // A failed bind does not publish a transition, so surface the
        // stale state once without waiting forever. A later successful
        // bind hides it.
        if (toolbar != null) {
            toolbar.postDelayed(() -> {
                if (isFinishing() || isDestroyed()) {
                    return;
                }
                serviceBannerTimedOut = true;
                updateServiceBanner(
                        Boolean.TRUE.equals(viewModel.getServiceConnected().getValue()));
            }, 3000L);
        }

        getOnBackPressedDispatcher().addCallback(this, new OnBackPressedCallback(true) {
            @Override
            public void handleOnBackPressed() {
                if (setupMode) {
                    Fragment setup = getSupportFragmentManager().findFragmentByTag(TAG_SETUP);
                    if (setup instanceof SetupFragment wizard && wizard.handleBack())
                        return;
                    finish();
                    return;
                }
                FragmentManager manager = getSupportFragmentManager();
                if (manager.getBackStackEntryCount() > 0) {
                    manager.popBackStack();
                    return;
                }
                if (selectedItemId != R.id.nav_home) {
                    showDestination(R.id.nav_home);
                    return;
                }
                setEnabled(false);
                getOnBackPressedDispatcher().onBackPressed();
            }
        });
        if (!setupMode && !setupDecisionPending && viewModel.peekIncomingTorrent() != null)
            openTransfers();
    }

    /*
     * Resolve first-run setup asynchronously from the router process.
     * Only RouterService reads router_state; this Activity contributes
     * its local router_presentation setup version when the authoritative
     * answer arrives. A failed bind answers with the dashboard-safe
     * fallback, so an upgrade is never interrupted by the wizard.
     */
    private void requestSetupDecision() {
        if (setupMode || setupDecisionPending || viewModel == null)
            return;
        setupDecisionPending = true;
        viewModel.readSetupState(result -> {
            if (isFinishing() || isDestroyed() || !setupDecisionPending)
                return;
            setupDecisionPending = false;
            boolean existingRun = SetupPolicy.existingRunState(result);
            if (SetupPolicy.needsSetup(this, existingRun)) {
                enterSetupMode(true);
            } else {
                beginFirstLaunch(true);
                if (viewModel.peekIncomingTorrent() != null)
                    openTransfers();
            }
        });
    }

    /*
     * Show the fresh-install wizard in the shared fragment container and
     * suppress navigation until it is complete or skipped. Restored
     * wizard fragments retain their own saved step and options.
     */
    private void enterSetupMode(boolean addFragment) {
        setupMode = true;
        if (viewModel != null)
            viewModel.setUiVisible(false);
        if (navigationView != null)
            navigationView.setVisibility(View.GONE);
        View divider = findViewById(R.id.nav_rail_divider);
        if (divider != null)
            divider.setVisibility(View.GONE);
        if (serviceBanner != null)
            serviceBanner.setVisibility(View.GONE);
        if (toolbar != null) {
            toolbar.setTitle(R.string.setup_title);
            toolbar.setSubtitle(null);
        }
        ActionBar actionBar = getSupportActionBar();
        if (actionBar != null)
            actionBar.setDisplayHomeAsUpEnabled(false);
        if (addFragment && !getSupportFragmentManager().isStateSaved()) {
            FragmentTransaction transaction = getSupportFragmentManager().beginTransaction();
            Fragment existing =
                    getSupportFragmentManager().findFragmentById(R.id.fragment_container);
            if (existing != null)
                transaction.remove(existing);
            transaction.add(R.id.fragment_container, new SetupFragment(), TAG_SETUP).commitNow();
        }
        invalidateOptionsMenu();
    }

    /*
     * The setup fragment has stored its chosen options and asks the host
     * to mark onboarding complete and enter the normal first-launch flow.
     * Missing runtime permissions are still requested here: a user who
     * skipped the permissions page must not bypass Android 17's local
     * network admission check or notification permission.
     */
    void completeSetup() {
        if (!setupMode || getSupportFragmentManager().isStateSaved())
            return;
        SetupPolicy.markComplete(this);
        setupMode = false;
        Fragment setup = getSupportFragmentManager().findFragmentByTag(TAG_SETUP);
        if (setup != null) {
            getSupportFragmentManager().beginTransaction().remove(setup).commitNow();
        }
        if (navigationView != null)
            navigationView.setVisibility(View.VISIBLE);
        View divider = findViewById(R.id.nav_rail_divider);
        if (divider != null)
            divider.setVisibility(View.VISIBLE);
        showDestination(R.id.nav_home);
        beginFirstLaunch(true);
        viewModel.setUiVisible(true);
        updateServiceBanner(Boolean.TRUE.equals(viewModel.getServiceConnected().getValue()));
        invalidateOptionsMenu();
        if (viewModel.peekIncomingTorrent() != null)
            openTransfers();
    }

    /*
     * First launch waits for the runtime permission result before
     * starting the daemon so Android 17 does not reject SSDP before the
     * local-network prompt was resolved. Setup completion requests any
     * missing startup permissions before releasing the deferred start.
     */
    private void beginFirstLaunch(boolean requestPermissions) {
        startAfterPermissionResult = requestPermissions && requestStartupPermissions();
        if (startAfterPermissionResult) {
            pendingAutostart = true;
            getSharedPreferences("router_presentation", MODE_PRIVATE)
                    .edit()
                    .putBoolean(PREF_PENDING_AUTOSTART, true)
                    .apply();
        } else {
            pendingAutostart = false;
            getSharedPreferences("router_presentation", MODE_PRIVATE)
                    .edit()
                    .remove(PREF_PENDING_AUTOSTART)
                    .apply();
            viewModel.startOnFirstLaunchIfNeeded();
        }
    }

    /*
     * Validate one external VIEW intent into a queued torrent action.
     * The payload stays in the ViewModel until the torrent screen has an
     * active session and can ask the operator to confirm it.
     */
    private boolean acceptIncomingTorrent(Intent intent) {
        if (intent == null || viewModel == null)
            return false;
        TorrentIntent.Incoming incoming =
                TorrentIntent.parse(intent.getAction(), intent.getDataString(), intent.getType());
        if (incoming == null)
            return false;
        if (!incoming.magnet()
                && (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0)
            return false;
        viewModel.queueIncomingTorrent(incoming);
        return true;
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        incomingTorrentHandled = true;
        if (acceptIncomingTorrent(intent) && !setupMode && !setupDecisionPending)
            openTransfers();
    }

    /*
     * Keep the toolbar title and Up affordance in sync with the top of
     * the back stack. The title is not part of Fragment state, so it
     * must be derived after rotation and after every detail push/pop.
     */
    private void updateNavigationState() {
        if (setupMode) {
            if (toolbar != null)
                toolbar.setTitle(R.string.setup_title);
            ActionBar setupBar = getSupportActionBar();
            if (setupBar != null)
                setupBar.setDisplayHomeAsUpEnabled(false);
            return;
        }
        FragmentManager fragments = getSupportFragmentManager();
        int count = fragments.getBackStackEntryCount();
        boolean detail = count > 0;
        ActionBar actionBar = getSupportActionBar();
        if (actionBar != null) {
            actionBar.setDisplayHomeAsUpEnabled(detail);
        }
        if (detail) {
            String name = fragments.getBackStackEntryAt(count - 1).getName();
            if (TAG_LOGS.equals(name)) {
                toolbar.setTitle(R.string.logs_title);
            } else if (TAG_ABOUT.equals(name)) {
                toolbar.setTitle(R.string.about_title);
            } else if (TAG_TORRENTS.equals(name)) {
                toolbar.setTitle(R.string.torrent_title);
            } else if (TAG_ADDRESS_BOOK.equals(name)) {
                toolbar.setTitle(R.string.address_book_title);
            } else if (TAG_MAIL.equals(name)) {
                toolbar.setTitle(R.string.mail_title);
            } else if (TAG_RUNTIME_ADMIN.equals(name)) {
                toolbar.setTitle(R.string.runtime_admin_title);
            } else {
                toolbar.setTitle(R.string.app_name);
            }
        } else {
            toolbar.setTitle(titleFor(selectedItemId));
        }
        View container = findViewById(R.id.fragment_container);
        if (container != null && toolbar.getTitle() != null)
            ViewCompat.setAccessibilityPaneTitle(container, toolbar.getTitle());
        updateToolbarSubtitle();
        invalidateOptionsMenu();
    }

    private void applyToolbarLogo() {
        Drawable logo = AppCompatResources.getDrawable(this, R.drawable.ic_logo_monochrome);
        if (logo == null) {
            return;
        }
        Drawable tinted = logo.mutate();
        int tint =
                MaterialColors.getColor(toolbar, com.google.android.material.R.attr.colorOnSurface);
        DrawableCompat.setTint(tinted, tint);
        toolbar.setLogo(tinted);
        toolbar.setLogoDescription(R.string.app_name);
    }

    private void updateToolbarSubtitle() {
        if (toolbar == null || setupMode) {
            return;
        }
        CharSequence subtitle = lastSnapshot == null
                ? getString(R.string.status_service_connecting)
                : getString(UiFormat.stateLabelRes(UiFormat.stateOf(lastSnapshot)));
        if (!TextUtils.equals(toolbar.getSubtitle(), subtitle)) {
            toolbar.setSubtitle(subtitle);
        }
    }

    private void updateServiceBanner(boolean connected) {
        if (serviceBanner == null) {
            return;
        }
        if (setupMode) {
            serviceBanner.setVisibility(View.GONE);
            return;
        }
        boolean show = !connected && (everServiceConnected || serviceBannerTimedOut);
        serviceBanner.setVisibility(show ? View.VISIBLE : View.GONE);
        if (show && serviceBannerText != null) {
            UiFormat.setTextIfChanged(
                    serviceBannerText, getString(R.string.service_disconnected_banner));
        }
    }

    @StringRes
    private static int titleFor(int itemId) {
        if (itemId == R.id.nav_network) {
            return R.string.nav_network;
        }
        if (itemId == R.id.nav_tunnels) {
            return R.string.nav_tunnels;
        }
        if (itemId == R.id.nav_stats) {
            return R.string.nav_stats;
        }
        if (itemId == R.id.nav_settings) {
            return R.string.nav_settings;
        }
        return R.string.nav_home;
    }

    private boolean onNavigationSelected(@NonNull MenuItem item) {
        if (suppressNavigation) {
            return true;
        }
        showDestination(item.getItemId());
        return true;
    }

    /*
     * Show one destination as a single hidden-or-resumed fragment
     * transaction.
     *
     * <p>Every known tag is hidden and capped at {@code CREATED} before
     * the target is added or resumed, so exactly one screen (including
     * a secondary detail such as logs or I2PSnark) can be visible and
     * only the visible one keeps a started lifecycle. {@code commitNow}
     * keeps the selection and the navigation widget consistent within
     * this main-thread call.</p>
     */
    private void showDestination(int itemId) {
        String tag = tagFor(itemId);
        if (tag == null) {
            return;
        }

        FragmentManager fragments = getSupportFragmentManager();
        if (fragments.getBackStackEntryCount() > 0) {
            fragments.popBackStackImmediate(null, FragmentManager.POP_BACK_STACK_INCLUSIVE);
        }

        FragmentTransaction transaction = fragments.beginTransaction().setReorderingAllowed(true);
        for (String existingTag :
                new String[] {TAG_DASHBOARD, TAG_NETWORK, TAG_TUNNELS, TAG_STATISTICS, TAG_SETTINGS,
                        TAG_LOGS, TAG_ABOUT, TAG_TORRENTS, TAG_ADDRESS_BOOK, TAG_MAIL, TAG_RUNTIME_ADMIN}) {
            Fragment existing = fragments.findFragmentByTag(existingTag);
            if (existing != null && !existingTag.equals(tag)) {
                transaction.hide(existing);
                transaction.setMaxLifecycle(existing, Lifecycle.State.CREATED);
            }
        }

        Fragment target = fragments.findFragmentByTag(tag);
        if (target == null) {
            target = createFragment(itemId);
            transaction.add(R.id.fragment_container, target, tag);
        } else {
            transaction.show(target);
            transaction.setMaxLifecycle(target, Lifecycle.State.RESUMED);
        }
        transaction.commitNow();

        selectedItemId = itemId;
        syncNavigationSelection(itemId);
        updateNavigationState();
    }

    private void syncNavigationSelection(int itemId) {
        if (navigationView == null || navigationView.getSelectedItemId() == itemId) {
            return;
        }
        suppressNavigation = true;
        try {
            navigationView.setSelectedItemId(itemId);
        } finally {
            suppressNavigation = false;
        }
    }

    @Nullable
    private static String tagFor(int itemId) {
        if (itemId == R.id.nav_home) {
            return TAG_DASHBOARD;
        }
        if (itemId == R.id.nav_network) {
            return TAG_NETWORK;
        }
        if (itemId == R.id.nav_tunnels) {
            return TAG_TUNNELS;
        }
        if (itemId == R.id.nav_stats) {
            return TAG_STATISTICS;
        }
        if (itemId == R.id.nav_settings) {
            return TAG_SETTINGS;
        }
        return null;
    }

    @NonNull
    private static Fragment createFragment(int itemId) {
        if (itemId == R.id.nav_network) {
            return new NetworkFragment();
        }
        if (itemId == R.id.nav_tunnels) {
            return new TunnelsFragment();
        }
        if (itemId == R.id.nav_stats) {
            return new StatisticsFragment();
        }
        if (itemId == R.id.nav_settings) {
            return new SettingsFragment();
        }
        return new DashboardFragment();
    }

    /*
     * Open the log detail from a dashboard quick action. openDetail
     * ignores a duplicate top entry and updates the title before the
     * asynchronous transaction commits.
     */
    public void openLogs() {
        openDetail(new LogsFragment(), TAG_LOGS, R.string.logs_title);
    }

    /*
     * Switch to the settings destination from a dashboard quick action.
     */
    public void openSettings() {
        showDestination(R.id.nav_settings);
    }

    private void openDetail(@NonNull Fragment fragment, @NonNull String tag, @StringRes int title) {
        FragmentManager fragments = getSupportFragmentManager();
        int count = fragments.getBackStackEntryCount();
        if (count > 0 && tag.equals(fragments.getBackStackEntryAt(count - 1).getName())) {
            return;
        }
        fragments.beginTransaction()
                .setReorderingAllowed(true)
                .replace(R.id.fragment_container, fragment, tag)
                .addToBackStack(tag)
                .commit();
        // The back-stack listener updates the title; setting it here
        // avoids a visible stale title until the asynchronous commit
        // completes.
        toolbar.setTitle(title);
        ActionBar actionBar = getSupportActionBar();
        if (actionBar != null) {
            actionBar.setDisplayHomeAsUpEnabled(true);
        }
        invalidateOptionsMenu();
    }

    @Override
    public boolean onCreateOptionsMenu(Menu menu) {
        if (setupMode)
            return false;
        getMenuInflater().inflate(R.menu.main_actions, menu);
        return super.onCreateOptionsMenu(menu);
    }

    @Override
    public boolean onPrepareOptionsMenu(Menu menu) {
        if (setupMode)
            return false;
        MenuItem graceful = menu.findItem(R.id.action_graceful_stop);
        MenuItem reload = menu.findItem(R.id.action_reload_tunnels);
        MenuItem reseed = menu.findItem(R.id.action_reseed);
        MenuItem stop = menu.findItem(R.id.action_stop);

        boolean detail = getSupportFragmentManager().getBackStackEntryCount() > 0;
        // Secondary destinations are entries, not tabs: showing them
        // while a detail is open would replace that detail and lose the
        // back target.
        for (int id : new int[] {R.id.action_logs, R.id.action_about, R.id.action_torrents,
                     R.id.action_address_book, R.id.action_mail, R.id.action_runtime_admin}) {
            MenuItem entry = menu.findItem(id);
            if (entry != null) {
                entry.setVisible(!detail);
            }
        }

        boolean gracefulActive = UiFormat.gracefulActive(lastSnapshot);
        if (graceful != null) {
            graceful.setTitle(gracefulActive ? R.string.action_cancel_graceful_stop
                                             : R.string.action_graceful_stop);
            graceful.setEnabled(gracefulActive || UiFormat.canGraceful(lastSnapshot));
        }
        if (reload != null) {
            reload.setEnabled(UiFormat.isConnected(lastSnapshot));
        }
        if (reseed != null) {
            // A reseed downloads SU3 bundles, so require a connected
            // router and block a second request while the native
            // bootstrap is active.
            reseed.setEnabled(UiFormat.isConnected(lastSnapshot)
                    && !(lastSnapshot != null && lastSnapshot.reseeding()));
        }
        if (stop != null) {
            stop.setEnabled(UiFormat.canStop(lastSnapshot));
        }
        return super.onPrepareOptionsMenu(menu);
    }

    @Override
    public boolean onOptionsItemSelected(@NonNull MenuItem item) {
        if (setupMode)
            return false;
        int id = item.getItemId();
        if (id == android.R.id.home) {
            getOnBackPressedDispatcher().onBackPressed();
            return true;
        }
        if (id == R.id.action_logs) {
            openDetail(new LogsFragment(), TAG_LOGS, R.string.logs_title);
            return true;
        }
        if (id == R.id.action_about) {
            openDetail(new AboutFragment(), TAG_ABOUT, R.string.about_title);
            return true;
        }
        if (id == R.id.action_torrents) {
            openTransfers();
            return true;
        }
        if (id == R.id.action_address_book) {
            openDetail(new AddressBookFragment(), TAG_ADDRESS_BOOK, R.string.address_book_title);
            return true;
        }
        if (id == R.id.action_mail) {
            openDetail(new MailFragment(), TAG_MAIL, R.string.mail_title);
            return true;
        }
        if (id == R.id.action_runtime_admin) {
            openDetail(new RuntimeAdminFragment(), TAG_RUNTIME_ADMIN, R.string.runtime_admin_title);
            return true;
        }
        if (id == R.id.action_battery_optimizations) {
            showBatteryOptimizationOptions();
            return true;
        }
        if (id == R.id.action_reload_tunnels) {
            viewModel.reloadTunnels();
            Toast.makeText(this, R.string.tunnels_reloading, Toast.LENGTH_SHORT).show();
            return true;
        }
        if (id == R.id.action_reseed) {
            confirmReseed();
            return true;
        }
        if (id == R.id.action_graceful_stop) {
            toggleGracefulStop();
            return true;
        }
        if (id == R.id.action_stop) {
            confirm(R.string.confirm_exit_title, R.string.confirm_exit_message,
                    R.string.action_exit, () -> UiFormat.canStop(lastSnapshot), () -> {
                        viewModel.stopRouter();
                        Toast.makeText(this, R.string.toast_stopping, Toast.LENGTH_SHORT).show();
                        finishAndRemoveTask();
                    });
            return true;
        }
        return super.onOptionsItemSelected(item);
    }

    /** Navigate without passing a service ticket to the torrent engine. */
    void openTransfers() {
        if (getSupportFragmentManager().isStateSaved())
            return;
        Fragment existing = getSupportFragmentManager().findFragmentByTag(TAG_TORRENTS);
        openDetail(new TorrentsFragment(), TAG_TORRENTS, R.string.torrent_title);
        if (existing instanceof TorrentsFragment torrents && torrents.isAdded())
            torrents.deliverIncomingTorrent();
    }

    /*
     * Reseeding contacts the configured reseed servers over HTTPS, so
     * it is confirmed first. The native call returns immediately with a
     * typed outcome; the bootstrap itself runs in the NetDb background
     * job. Both Toasts use the application context, so a rotation
     * during the reseed cannot retain the Activity.
     */
    void confirmReseed() {
        final Context appContext = getApplicationContext();
        confirm(R.string.confirm_reseed_title, R.string.confirm_reseed_message,
                R.string.action_reseed,
                ()
                        -> UiFormat.isConnected(lastSnapshot) && lastSnapshot != null
                        && !lastSnapshot.reseeding(),
                () -> viewModel.requestReseed(outcome -> {
                    String token = outcome == null ? "" : outcome;
                    int message = switch (token) {
                        case "started" -> R.string.toast_reseed_started;
                        case "already-running" -> R.string.runtime_admin_reseed_running;
                        case "disabled" -> R.string.runtime_admin_reseed_disabled;
                        default -> R.string.toast_reseed_failed;
                    };
                    Toast.makeText(appContext, message, Toast.LENGTH_SHORT).show();
                }));
    }

    private void toggleGracefulStop() {
        if (UiFormat.gracefulActive(lastSnapshot)) {
            viewModel.cancelGracefulStop();
            Toast.makeText(this, R.string.toast_graceful_cancelled, Toast.LENGTH_SHORT).show();
            return;
        }
        confirm(R.string.confirm_graceful_title, R.string.confirm_graceful_message,
                R.string.action_graceful_stop,
                ()
                        -> UiFormat.canGraceful(lastSnapshot)
                        && !UiFormat.gracefulActive(lastSnapshot),
                () -> {
                    viewModel.beginGracefulStop();
                    Toast.makeText(this, R.string.toast_graceful_started, Toast.LENGTH_SHORT)
                            .show();
                });
    }

    @SuppressLint("BatteryLife")
    private void showBatteryOptimizationOptions() {
        PowerManager powerManager = (PowerManager) getSystemService(POWER_SERVICE);
        if (powerManager != null && powerManager.isIgnoringBatteryOptimizations(getPackageName())) {
            Toast.makeText(
                         this, R.string.battery_optimizations_already_disabled, Toast.LENGTH_SHORT)
                    .show();
            return;
        }

        confirm(R.string.battery_optimizations_enabled,
                R.string.battery_optimizations_enabled_dialog, R.string.action_continue, () -> {
                    Intent request =
                            new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                                    Uri.parse("package:" + getPackageName()));
                    try {
                        startActivity(request);
                    } catch (RuntimeException exception) {
                        openBatteryOptimizationSettings();
                    }
                });
    }

    private void openBatteryOptimizationSettings() {
        try {
            startActivity(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS));
        } catch (RuntimeException exception) {
            Toast.makeText(this,
                         R.string.os_version_does_not_support_battery_optimizations_show_os_dialog_api,
                         Toast.LENGTH_SHORT)
                    .show();
        }
    }

    /* Local seam for confirmations with harmless test callbacks. */
    @Nullable
    androidx.appcompat.app.AlertDialog confirm(@StringRes int title, @StringRes int message,
            @StringRes int positive, @NonNull Runnable action) {
        return confirm(title, message, positive, () -> true, action);
    }

    /*
     * Capture this foreground/service interval before showing a window.
     * The click rechecks command admission and consumes the exact
     * registration before running the action. Framework dismissal and
     * lifecycle teardown cannot reactivate that callback.
     */
    @Nullable
    private androidx.appcompat.app.AlertDialog confirm(@StringRes int title, @StringRes int message,
            @StringRes int positive, @NonNull BooleanSupplier admitted, @NonNull Runnable action) {
        if (!confirmationReady())
            return null;
        var dialog = new MaterialAlertDialogBuilder(this)
                             .setTitle(title)
                             .setMessage(message)
                             .setNegativeButton(R.string.action_cancel, null)
                             .setPositiveButton(positive, null)
                             .create();
        var ticket = confirmations.register(dialog::dismiss);
        if (ticket == null)
            return null;
        dialog.setOnDismissListener(ignored -> confirmations.dismissed(ticket));
        try {
            dialog.show();
        } catch (RuntimeException failure) {
            confirmations.dismissed(ticket);
            throw failure;
        }
        dialog.getButton(android.content.DialogInterface.BUTTON_POSITIVE)
                .setOnClickListener(button -> {
                    if (confirmations.consume(
                                ticket, confirmationReady() && admitted.getAsBoolean()))
                        action.run();
                });
        return dialog;
    }

    private boolean confirmationReady() {
        return !isFinishing() && !isDestroyed()
                && getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED);
    }

    /*
     * Ask once for the runtime permissions that affect a running
     * router. Notifications are separate from routing; local-network
     * access is required by Android 17 before UPnP/SSDP may reach the
     * gateway.
     */
    private boolean requestStartupPermissions() {
        List<String> missing = new ArrayList<>(2);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                        != PackageManager.PERMISSION_GRANTED) {
            missing.add(Manifest.permission.POST_NOTIFICATIONS);
        }
        if (Build.VERSION.SDK_INT >= 37
                && checkSelfPermission(PERMISSION_ACCESS_LOCAL_NETWORK)
                        != PackageManager.PERMISSION_GRANTED) {
            missing.add(PERMISSION_ACCESS_LOCAL_NETWORK);
        }
        if (missing.isEmpty()) {
            return false;
        }
        requestPermissions(missing.toArray(new String[0]), REQUEST_STARTUP_PERMISSIONS);
        return true;
    }

    /*
     * Resolve the startup permission dialog and then release the
     * deferred first-launch start exactly once.
     *
     * <p>Main thread. A denied notification or local-network permission
     * is reported with a localized toast but never blocks the router:
     * the deferred start runs after the dialog resolves, so Android 17
     * does not reject SSDP before local-network access was decided. The
     * pending flag is cleared from preferences so a process restart
     * cannot replay it.</p>
     */
    @Override
    public void onRequestPermissionsResult(
            int requestCode, @NonNull String[] permissions, @NonNull int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQUEST_STARTUP_PERMISSIONS) {
            return;
        }
        for (int i = 0; i < permissions.length && i < grantResults.length; i++) {
            if (grantResults[i] == PackageManager.PERMISSION_GRANTED) {
                continue;
            }
            if (Manifest.permission.POST_NOTIFICATIONS.equals(permissions[i])) {
                Toast.makeText(this, R.string.notification_permission_denied, Toast.LENGTH_LONG)
                        .show();
            } else if (PERMISSION_ACCESS_LOCAL_NETWORK.equals(permissions[i])) {
                Toast.makeText(this, R.string.local_network_permission_denied, Toast.LENGTH_LONG)
                        .show();
            }
        }
        if (startAfterPermissionResult) {
            startAfterPermissionResult = false;
            pendingAutostart = false;
            getSharedPreferences("router_presentation", MODE_PRIVATE)
                    .edit()
                    .remove(PREF_PENDING_AUTOSTART)
                    .apply();
            viewModel.startOnFirstLaunchIfNeeded();
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        confirmations.start();
        if (viewModel != null) {
            viewModel.setUiVisible(!setupMode);
            if (!setupMode && pendingAutostart && !startAfterPermissionResult) {
                pendingAutostart = false;
                getSharedPreferences("router_presentation", MODE_PRIVATE)
                        .edit()
                        .remove(PREF_PENDING_AUTOSTART)
                        .apply();
                viewModel.startOnFirstLaunchIfNeeded();
            }
        }
    }

    /*
     * Leaving the foreground revokes confirmation authority before
     * hiding UI observation; a pending dialog callback cannot act after
     * onStop or onDestroy.
     */
    @Override
    protected void onStop() {
        confirmations.stop();
        if (viewModel != null) {
            viewModel.setUiVisible(false);
        }
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        setupDecisionPending = false;
        confirmations.stop();
        super.onDestroy();
    }

    /**
     * Persist the navigation selection and the permission hand-off flag
     * before the UI is recreated, so the same destination is shown and
     * the first-launch auto-start is not replayed. Router state is not
     * saved here; it belongs to the service and lives in {@link
     * RouterRunState}.
     */
    @Override
    protected void onSaveInstanceState(@NonNull Bundle outState) {
        outState.putInt(STATE_SELECTED_NAV, selectedItemId);
        outState.putBoolean(STATE_START_AFTER_PERMISSION, startAfterPermissionResult);
        outState.putBoolean(STATE_SETUP_PENDING, setupDecisionPending);
        outState.putBoolean(STATE_INCOMING_HANDLED, incomingTorrentHandled);
        TorrentIntent.Incoming pendingIncoming =
                viewModel == null ? null : viewModel.peekIncomingTorrent();
        if (pendingIncoming != null) {
            outState.putBoolean(STATE_INCOMING_MAGNET, pendingIncoming.magnet());
            outState.putString(STATE_INCOMING_VALUE, pendingIncoming.value());
        }
        super.onSaveInstanceState(outState);
    }
}
