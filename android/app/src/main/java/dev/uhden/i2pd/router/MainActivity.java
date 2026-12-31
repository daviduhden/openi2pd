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
import androidx.annotation.IdRes;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.appcompat.app.ActionBar;
import androidx.appcompat.app.AppCompatActivity;
import androidx.appcompat.app.AppCompatDelegate;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.appbar.MaterialToolbar;
import com.google.android.material.color.MaterialColors;
import com.google.android.material.navigation.NavigationBarView;

import java.util.ArrayList;
import java.util.List;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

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
    private static final String TAG_TORRENTS = "torrents";
    private static final String TAG_MORE = "more";
    private static final String TAG_SETUP = "setup";
    private static final String STATE_INCOMING_HANDLED = "incoming_torrent_handled";
    private static final String STATE_SHORTCUT_HANDLED = "shortcut_action_handled";
    private static final String STATE_PENDING_SHORTCUT = "pending_shortcut_action";
    private static final String ACTION_OPEN_HOME = "org.openi2pd.router.action.OPEN_HOME";
    private static final String ACTION_OPEN_TORRENTS = "org.openi2pd.router.action.OPEN_TORRENTS";
    private static final String ACTION_OPEN_MAIL = "org.openi2pd.router.action.OPEN_MAIL";
    private static final String ACTION_OPEN_IRC = "org.openi2pd.router.action.OPEN_IRC";
    private static final String ACTION_OPEN_SETTINGS =
            "org.openi2pd.router.action.OPEN_SETTINGS";

    /*
     * The same actions back a full-width list and a persistent list pane.
     * Stable back-stack names survive width, locale and theme changes.
     * The factory is used only on an explicit navigation action.
     */
    private enum Tool {
        STATISTICS(R.id.nav_stats, R.string.nav_stats, "statistics", StatisticsFragment::new),
        LOGS(R.id.nav_logs, R.string.logs_title, "logs", LogsFragment::new),
        ADDRESS_BOOK(R.id.nav_address_book, R.string.address_book_title, "address_book",
                AddressBookFragment::new),
        MAIL(R.id.nav_mail, R.string.mail_title, "mail", MailFragment::new),
        IRC(R.id.nav_irc, R.string.irc_title, "irc", IrcFragment::new),
        SETTINGS(R.id.nav_settings, R.string.nav_settings, "settings", SettingsFragment::new),
        ADMIN(R.id.nav_admin, R.string.runtime_admin_title, "runtime_admin",
                RuntimeAdminFragment::new),
        ABOUT(R.id.nav_about, R.string.about_title, "about", AboutFragment::new);

        @IdRes final int id;
        @StringRes final int title;
        final String tag;
        final Supplier<Fragment> create;

        Tool(@IdRes int id, @StringRes int title, String tag, Supplier<Fragment> create) {
            this.id = id;
            this.title = title;
            this.tag = tag;
            this.create = create;
        }
    }

    private RouterViewModel viewModel;
    private boolean setupMode;
    private boolean setupDecisionPending;
    private boolean setupDecisionDeferred;
    private boolean incomingTorrentHandled;
    private boolean shortcutActionHandled;
    @Nullable
    private String pendingShortcutAction;
    private MaterialToolbar toolbar;
    private NavigationBarView navigationView;
    private UiWindowLayout windowLayout;
    private View navigationContent;
    private View moreList;
    private View fragmentContainer;
    private boolean openingDetail;
    private Tool currentTool;
    private View serviceBanner;
    private TextView serviceBannerText;

    private int selectedItemId = R.id.nav_home;
    private boolean suppressNavigation;
    private RouterSnapshot lastSnapshot;
    private int lastActionMask = -1;
    private boolean everServiceConnected;
    private boolean serviceBannerTimedOut;
    private final Runnable serviceTimeout = () -> {
        if (isFinishing() || isDestroyed())
            return;
        serviceBannerTimedOut = true;
        updateServiceBanner(Boolean.TRUE.equals(viewModel.getServiceConnected().getValue()));
    };

    /*
     * The system handles Back from Home and AndroidX FragmentManager
     * owns detail gestures, including cancellation. The wizard has its
     * own view-lifecycle callback. Only a secondary root needs this one.
     */
    private final OnBackPressedCallback returnHome = new OnBackPressedCallback(false) {
        @Override
        public void handleOnBackPressed() {
            showDestination(R.id.nav_home);
        }
    };
    /*
     * One-shot confirmation authority for this visible foreground
     * interval. A connectivity or native-start session change retires
     * pending dialog authority below, so an old confirmation cannot act
     * on a successor service session.
     */
    private final UiConfirmationAuthority confirmations = new UiConfirmationAuthority();
    private boolean confirmationServiceConnected;
    private boolean confirmationNativeStarted;
    private long confirmationGeneration;
    /*
     * Defer the very first auto-start until the permission dialog
     * resolves. The preference flag keeps that hand-off across process
     * death during the system dialog; onStart or the permission result
     * clears it.
     */
    private boolean startAfterPermissionResult;
    private boolean pendingAutostart;

    @Override
    protected void attachBaseContext(Context base) {
        // AppCompat reads the process default night mode while deriving the
        // activity override configuration. Set it before the superclass
        // creates its delegate and attaches this base context.
        AppCompatDelegate.setDefaultNightMode(nightMode(UiAppearance.read(base).theme()));
        super.attachBaseContext(base);
    }

    private static int nightMode(UiAppearance.Theme theme) {
        return switch (theme) {
            case SYSTEM -> AppCompatDelegate.MODE_NIGHT_FOLLOW_SYSTEM;
            case LIGHT -> AppCompatDelegate.MODE_NIGHT_NO;
            case DARK, OLED -> AppCompatDelegate.MODE_NIGHT_YES;
        };
    }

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
        UiAppearance.prepare(this);
        super.onCreate(savedInstanceState);
        UiAppearance.protect(this);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            setRecentsScreenshotEnabled(false);
        }
        WindowCompat.enableEdgeToEdge(getWindow());
        setContentView(R.layout.activity_main);
        windowLayout = new UiWindowLayout(this);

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
            navigationView.setOnItemReselectedListener(item -> {
                if (!suppressNavigation)
                    showDestination(item.getItemId());
            });
        }
        getOnBackPressedDispatcher().addCallback(this, returnHome);
        navigationContent = findViewById(R.id.navigation_content);
        moreList = findViewById(R.id.more_list);
        fragmentContainer = findViewById(R.id.fragment_container);
        for (Tool tool : Tool.values()) {
            View row = moreList.findViewById(tool.id);
            if ((tool == Tool.IRC && !BuildConfig.WITH_IRC)
                    || (tool == Tool.MAIL && !BuildConfig.WITH_MAIL)) {
                row.setVisibility(View.GONE);
                continue;
            }
            row.setOnClickListener(v -> {
                // A tool can open above any visible root.
                if (moreList.isShown())
                    openDetail(tool);
            });
        }

        viewModel = new ViewModelProvider(this).get(RouterViewModel.class);
        var history = new ViewModelProvider(this).get(LiveTrafficHistory.class);
        viewModel.getSnapshot().observe(this, history::record);
        pendingAutostart = getSharedPreferences("router_presentation", MODE_PRIVATE)
                                   .getBoolean(PREF_PENDING_AUTOSTART, false);
        if (savedInstanceState != null) {
            startAfterPermissionResult =
                    savedInstanceState.getBoolean(STATE_START_AFTER_PERMISSION, false);
            // Legacy state without a marker cannot authorize a fresh VIEW.
            incomingTorrentHandled = savedInstanceState.getBoolean(STATE_INCOMING_HANDLED, true);
            shortcutActionHandled =
                    savedInstanceState.getBoolean(STATE_SHORTCUT_HANDLED, true);
            pendingShortcutAction = savedInstanceState.getString(STATE_PENDING_SHORTCUT);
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
        } else {
            selectedItemId = savedInstanceState.getInt(STATE_SELECTED_NAV, R.id.nav_home);
            if (tagFor(selectedItemId) == null) {
                showDestination(R.id.nav_home);
            } else if (fragments.findFragmentById(R.id.fragment_container) == null) {
                showDestination(selectedItemId);
            } else {
                syncNavigationSelection(selectedItemId);
                updateNavigationState();
            }
            if (restorePending)
                requestSetupDecision();
        }
        if (!incomingTorrentHandled)
            consumeIncomingTorrent(getIntent());
        if (!shortcutActionHandled)
            consumeShortcutAction(getIntent());
        applyPendingShortcut();

        fragments.addOnBackStackChangedListener(this::updateNavigationState);

        viewModel.getSnapshot().observe(this, snapshot -> {
            boolean started = snapshot != null && snapshot.nativeStarted();
            if (started != confirmationNativeStarted
                    || history.generation() != confirmationGeneration) {
                confirmationNativeStarted = started;
                confirmationGeneration = history.generation();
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
            if (!isConnected)
                history.reset();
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
        toolbar.postDelayed(serviceTimeout, 3000L);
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
            if (getSupportFragmentManager().isStateSaved()) {
                setupDecisionDeferred = true;
                return;
            }
            boolean existingRun = SetupPolicy.existingRunState(result);
            if (SetupPolicy.needsSetup(this, existingRun)) {
                enterSetupMode(true);
            } else {
                beginFirstLaunch(true);
                if (viewModel.peekIncomingTorrent() != null)
                    openTransfers();
                applyPendingShortcut();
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
        confirmations.sessionChanged();
        returnHome.setEnabled(false);
        updatePanes();
        ViewCompat.setAccessibilityPaneTitle(fragmentContainer, getString(R.string.setup_title));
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
            FragmentManager fragments = getSupportFragmentManager();
            if (openingDetail || fragments.getBackStackEntryCount() > 0)
                fragments.popBackStackImmediate(null, FragmentManager.POP_BACK_STACK_INCLUSIVE);
            fragments.beginTransaction()
                    .replace(R.id.fragment_container, new SetupFragment(), TAG_SETUP)
                    .commitNow();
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
    boolean completeSetup() {
        if (!setupMode || getSupportFragmentManager().isStateSaved())
            return false;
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
        applyPendingShortcut();
        return true;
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
    private void consumeIncomingTorrent(Intent intent) {
        incomingTorrentHandled = true;
        if (intent == null || viewModel == null)
            return;
        TorrentIntent.Incoming incoming =
                TorrentIntent.parse(intent.getAction(), intent.getDataString(), intent.getType());
        if (incoming == null)
            return;
        if (!incoming.magnet() && (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0)
            return;
        viewModel.queueIncomingTorrent(incoming);
        // A retained request can wait for a session while the user visits
        // another screen. Only a new delivery or setup completion navigates.
        if (!setupMode && !setupDecisionPending && !setupDecisionDeferred)
            openTransfers();
    }

    /*
     * Launcher shortcuts deliver explicit actions to this activity. Take
     * the action once, clear it from the intent and keep only one pending
     * destination so task recreation cannot replay it.
     */
    private void consumeShortcutAction(@Nullable Intent intent) {
        shortcutActionHandled = true;
        String action = takeShortcutAction(intent);
        if (action == null)
            return;
        pendingShortcutAction = action;
        applyPendingShortcut();
    }

    @Nullable
    private static String takeShortcutAction(@Nullable Intent intent) {
        if (intent == null)
            return null;
        String action = intent.getAction();
        if (!isShortcutAction(action))
            return null;
        intent.setAction(null);
        return action;
    }

    private static boolean isShortcutAction(@Nullable String action) {
        return ACTION_OPEN_HOME.equals(action) || ACTION_OPEN_TORRENTS.equals(action)
                || ACTION_OPEN_MAIL.equals(action) || ACTION_OPEN_IRC.equals(action)
                || ACTION_OPEN_SETTINGS.equals(action);
    }

    /*
     * Apply the pending shortcut only once navigation can commit. While
     * setup or its asynchronous decision is pending, keep the wizard or
     * current screen intact; setup completion retries the action.
     */
    private void applyPendingShortcut() {
        if (pendingShortcutAction == null)
            return;
        FragmentManager fragments = getSupportFragmentManager();
        if (setupMode || setupDecisionPending || setupDecisionDeferred || fragments.isStateSaved())
            return;
        String action = pendingShortcutAction;
        pendingShortcutAction = null;
        switch (action) {
            case ACTION_OPEN_HOME -> showDestination(R.id.nav_home);
            case ACTION_OPEN_TORRENTS -> openTransfers();
            case ACTION_OPEN_MAIL -> {
                if (BuildConfig.WITH_MAIL)
                    openDetail(Tool.MAIL);
            }
            case ACTION_OPEN_IRC -> {
                if (BuildConfig.WITH_IRC)
                    openDetail(Tool.IRC);
            }
            case ACTION_OPEN_SETTINGS -> openDetail(Tool.SETTINGS);
            default -> {
                // Unknown actions are consumed without navigation.
            }
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        consumeIncomingTorrent(intent);
        shortcutActionHandled = true;
        String shortcut = takeShortcutAction(intent);
        if (shortcut != null) {
            pendingShortcutAction = shortcut;
            applyPendingShortcut();
        }
    }

    /*
     * Keep the toolbar title and Up affordance in sync with the top of
     * the back stack. The title is not part of Fragment state, so it
     * must be derived after rotation and after every detail push/pop.
     */
    private void updateNavigationState() {
        openingDetail = false;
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
        String name = count == 0 ? null : fragments.getBackStackEntryAt(count - 1).getName();
        Tool previous = currentTool;
        currentTool = null;
        for (Tool tool : Tool.values()) {
            boolean selected = tool.tag.equals(name);
            moreList.findViewById(tool.id).setSelected(selected);
            if (selected)
                currentTool = tool;
        }
        if (previous != currentTool)
            confirmations.sessionChanged();
        boolean detail = count != 0;
        returnHome.setEnabled(!detail && selectedItemId != R.id.nav_home);
        ActionBar actionBar = getSupportActionBar();
        if (actionBar != null) {
            actionBar.setDisplayHomeAsUpEnabled(detail);
        }
        toolbar.setTitle(currentTool == null ? titleFor(selectedItemId) : currentTool.title);
        ViewCompat.setAccessibilityPaneTitle(fragmentContainer, toolbar.getTitle());
        updatePanes();
        if (!navigationContent.isInTouchMode() && previous != currentTool) {
            if (previous != null && !detail && moreList.isShown())
                moreList.findViewById(previous.id).requestFocus();
            else if (currentTool != null)
                fragmentContainer.requestFocus(View.FOCUS_FORWARD);
        }
        updateToolbarSubtitle();
        invalidateOptionsMenu();
    }

    /*
     * The list persists beside a tool only if the actual remaining width
     * can accommodate both panes. Resizing changes geometry, never the
     * fragment transaction or the user's place in a form.
     */
    private void updatePanes() {
        if (setupMode)
            windowLayout.show(UiPanes.Screen.SETUP);
        else if (currentTool != null)
            windowLayout.show(UiPanes.Screen.TOOL);
        else
            windowLayout.show(selectedItemId == R.id.nav_more
                    ? UiPanes.Screen.MORE : UiPanes.Screen.ROOT);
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
        if (itemId == R.id.nav_torrents) {
            return R.string.torrent_title;
        }
        if (itemId == R.id.nav_more) {
            return R.string.nav_more;
        }
        return R.string.nav_home;
    }

    private boolean onNavigationSelected(@NonNull MenuItem item) {
        if (suppressNavigation) {
            return true;
        }
        return showDestination(item.getItemId());
    }

    /*
     * Show one destination as a single hidden-or-resumed fragment
     * transaction.
     *
     * <p>Cap hidden roots at CREATED so LiveData observers release their
     * views. More is a local action list and needs no fragment or polling.
     * A reselected root dismisses a detail without duplicating either.</p>
     */
    private boolean showDestination(int itemId) {
        String tag = tagFor(itemId);
        FragmentManager fragments = getSupportFragmentManager();
        if (tag == null || setupMode || fragments.isStateSaved())
            return false;
        if (openingDetail || fragments.getBackStackEntryCount() > 0) {
            fragments.popBackStackImmediate(null, FragmentManager.POP_BACK_STACK_INCLUSIVE);
        }
        if (selectedItemId != itemId)
            confirmations.sessionChanged();

        FragmentTransaction transaction = fragments.beginTransaction().setReorderingAllowed(true);
        for (Fragment existing : fragments.getFragments()) {
            if (existing.getId() == R.id.fragment_container && !tag.equals(existing.getTag())) {
                transaction.hide(existing);
                transaction.setMaxLifecycle(existing, Lifecycle.State.CREATED);
            }
        }

        if (itemId != R.id.nav_more) {
            Fragment target = fragments.findFragmentByTag(tag);
            if (target == null) {
                transaction.add(R.id.fragment_container, createFragment(itemId), tag);
            } else {
                transaction.show(target);
                transaction.setMaxLifecycle(target, Lifecycle.State.RESUMED);
            }
        }
        transaction.commitNow();

        selectedItemId = itemId;
        syncNavigationSelection(itemId);
        updateNavigationState();
        return true;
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
        if (itemId == R.id.nav_torrents) {
            return TAG_TORRENTS;
        }
        if (itemId == R.id.nav_more) {
            return TAG_MORE;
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
        if (itemId == R.id.nav_torrents) {
            return new TorrentsFragment();
        }
        return new DashboardFragment();
    }

    /** Open logs with the current destination as the return target. */
    public void openLogs() {
        openDetail(Tool.LOGS);
    }

    /** Keep a Home shortcut independent of the More menu history. */
    public void openSettings() {
        openDetail(Tool.SETTINGS);
    }

    void openStatistics() {
        openDetail(Tool.STATISTICS);
    }

    void openNetwork() {
        showDestination(R.id.nav_network);
    }

    /*
     * Keep one detail above the selected root. A second selection in the
     * split list replaces that detail, so Back returns to the original
     * root. An outstanding commit owns the next back-stack change.
     */
    private void openDetail(@NonNull Tool tool) {
        FragmentManager fragments = getSupportFragmentManager();
        if (setupMode || openingDetail || fragments.isStateSaved() || tool == currentTool)
            return;
        if (fragments.getBackStackEntryCount() > 0)
            fragments.popBackStackImmediate();
        confirmations.sessionChanged();
        openingDetail = true;
        var transaction = fragments.beginTransaction().setReorderingAllowed(true);
        if (UiAppearance.motionEnabled(this))
            transaction.setCustomAnimations(R.animator.navigation_enter, 0,
                    R.animator.navigation_enter, 0);
        transaction.replace(R.id.fragment_container, tool.create.get(), tool.tag)
                .addToBackStack(tool.tag)
                .commit();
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
        MenuItem logs = menu.findItem(R.id.action_logs);
        if (logs != null)
            logs.setVisible(!detail && selectedItemId != R.id.nav_more);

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
            reseed.setEnabled(UiFormat.canReseed(lastSnapshot));
        }
        if (stop != null) {
            stop.setEnabled(UiFormat.canStop(lastSnapshot));
        }
        return super.onPrepareOptionsMenu(menu);
    }

    @Override
    public boolean onOptionsItemSelected(@NonNull MenuItem item) {
        if (!confirmationReady() || !item.isEnabled())
            return false;
        int id = item.getItemId();
        if (id == android.R.id.home) {
            getOnBackPressedDispatcher().onBackPressed();
            return true;
        }
        if (id == R.id.action_logs) {
            openLogs();
            return true;
        }
        if (id == R.id.action_battery_optimizations) {
            showBatteryOptimizationOptions();
            return true;
        }
        if (id == R.id.action_reload_tunnels) {
            if (!UiFormat.isConnected(lastSnapshot))
                return true;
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
        if (!showDestination(R.id.nav_torrents))
            return;
        Fragment existing = getSupportFragmentManager().findFragmentByTag(TAG_TORRENTS);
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
                () -> UiFormat.canReseed(lastSnapshot),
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

    void toggleGracefulStop() {
        if (!confirmationReady())
            return;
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
    androidx.appcompat.app.AlertDialog confirm(@StringRes int title, @StringRes int message,
            @StringRes int positive, @NonNull BooleanSupplier admitted, @NonNull Runnable action) {
        if (!confirmationReady())
            return null;
        var dialog = UiFactory.dialog(this)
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
                    // The framework posts onDismiss after hiding the
                    // window. A queued click must fail in that gap.
                    if (!dialog.isShowing())
                        return;
                    if (confirmations.consume(
                                ticket, confirmationReady() && admitted.getAsBoolean()))
                        action.run();
                });
        return dialog;
    }

    private boolean confirmationReady() {
        return !setupMode && !isFinishing() && !isDestroyed()
                && !getSupportFragmentManager().isStateSaved()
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
        windowLayout.start();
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

    @Override
    protected void onResume() {
        super.onResume();
        UiAppearance.protect(this);
    }

    @Override
    protected void onResumeFragments() {
        super.onResumeFragments();
        if (setupDecisionDeferred) {
            setupDecisionDeferred = false;
            requestSetupDecision();
        }
        applyPendingShortcut();
    }

    /*
     * Leaving the foreground revokes confirmation authority before
     * hiding UI observation; a pending dialog callback cannot act after
     * onStop or onDestroy.
     */
    @Override
    protected void onStop() {
        confirmations.stop();
        windowLayout.stop();
        if (viewModel != null) {
            viewModel.setUiVisible(false);
        }
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        setupDecisionPending = false;
        if (toolbar != null)
            toolbar.removeCallbacks(serviceTimeout);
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
        outState.putBoolean(STATE_SETUP_PENDING, setupDecisionPending || setupDecisionDeferred);
        // The ViewModel retains a pending grant or magnet across rotation.
        // Never persist its URI or replay a launch intent after process death.
        outState.putBoolean(STATE_INCOMING_HANDLED, incomingTorrentHandled);
        outState.putBoolean(STATE_SHORTCUT_HANDLED, shortcutActionHandled);
        if (pendingShortcutAction != null)
            outState.putString(STATE_PENDING_SHORTCUT, pendingShortcutAction);
        else
            outState.remove(STATE_PENDING_SHORTCUT);
        super.onSaveInstanceState(outState);
    }
}
