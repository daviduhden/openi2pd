/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterService.
 *
 * Started and bound foreground service that is the sole owner of {@link
 * DaemonWrapper} and the native control boundary. It serialises
 * stop/reload/reseed/log-level work on a worker executor, polls bounded
 * status and log snapshots on a background thread, holds the Wi-Fi
 * multicast lock for SSDP and schedules the graceful-stop deadline on
 * the main handler.
 *
 */

package dev.uhden.i2pd.router;

import static android.app.PendingIntent.FLAG_IMMUTABLE;
import static android.app.PendingIntent.FLAG_UPDATE_CURRENT;

import android.app.ActivityManager;
import android.app.Application;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ServiceInfo;
import android.net.ConnectivityManager;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;

import androidx.core.app.NotificationCompat;
import androidx.core.content.ContextCompat;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.UnaryOperator;

/**
 * Started and bound router service.
 *
 * <p>This class is the single owner of {@link DaemonWrapper}. It keeps
 * the foreground notification, the service-owned graceful-stop deadline
 * and the native control boundary. Start runs on the wrapper's
 * dedicated start thread; stop/status commands are posted to the
 * service worker. The UI only binds with the application context
 * through {@link RouterRepository}; it never sees {@code DaemonWrapper}
 * or {@link I2PD_JNI}.</p>
 *
 * <p>Status and log snapshots are produced on one background executor
 * by polling {@code I2PD_JNI.getStatusSnapshot()} and {@code
 * I2PD_JNI.getRecentLogs(after, 200)}. Polling stops when the last
 * listener unregisters, while the daemon and notification keep running
 * until an explicit stop (or until the scheduled graceful-stop deadline
 * enqueues the native stop on the worker).</p>
 *
 * <p><b>Run-state ownership:</b> the durable intent lives in {@link
 * RouterRunState} inside the {@code router_state} preference file
 * ({@code run_phase}, {@code graceful_deadline_epoch_ms}, {@code
 * run_generation}, plus the legacy {@code should_run} mirror). The
 * graceful deadline is therefore wall-clock data, not process memory:
 * if the process dies during a drain, the next owner either finishes
 * the stop (the deadline passed) or re-arms the remaining window
 * instead of resurrecting a router that was already stopping. {@code
 * Stopped} never starts the daemon.</p>
 *
 * <p><b>Task removal:</b> the manifest declares {@code
 * android:stopWithTask="false"}, so {@link #onTaskRemoved(Intent)} is a
 * UI event and must not stop the daemon or touch the run state; {@link
 * #onDestroy()} retires this service epoch before removing queued main
 * handler messages.</p>
 *
 * <p>SAF work may finish provider cleanup after retirement, but its
 * progress and completion callbacks are fenced at delivery.</p>
 *
 * <p><b>Process model:</b> the non-exported router and its run
 * state live in the router process. UI clients use bounded AIDL
 * requests. Process separation contains crashes and heap pressure
 * but leaves the application UID and its permissions shared.</p>
 */
public class RouterService extends Service {
    private static final String TAG = "RouterService";

    static final String ACTION_FIRST_LAUNCH = "org.openi2pd.router.action.FIRST_LAUNCH";
    public static final String ACTION_START = "org.openi2pd.router.action.START";
    public static final String ACTION_STOP = "org.openi2pd.router.action.STOP";
    public static final String ACTION_RESTART = "org.openi2pd.router.action.RESTART";
    public static final String ACTION_GRACEFUL_STOP = "org.openi2pd.router.action.GRACEFUL_STOP";
    public static final String ACTION_CANCEL_GRACEFUL_STOP =
            "org.openi2pd.router.action.CANCEL_GRACEFUL_STOP";
    public static final String ACTION_RELOAD_TUNNELS = "org.openi2pd.router.action.RELOAD_TUNNELS";

    /*
     * Typed reseed command for callers that cannot bind (the result is
     * not observable through an intent; the binder method reports it).
     * The worker issues at most one native request and the native path
     * is single-flight.
     */
    public static final String ACTION_RESEED = "org.openi2pd.router.action.RESEED";

    /**
     * Typed runtime log-level command for callers that cannot bind. The
     * extra is validated against {@link
     * DaemonWrapper#isRuntimeLogLevel}; an intent with a missing or
     * unknown value is ignored without touching native state.
     */
    public static final String ACTION_SET_RUNTIME_LOG_LEVEL =
            "org.openi2pd.router.action.SET_RUNTIME_LOG_LEVEL";

    /**
     * Bounded runtime log level extra for {@link
     * #ACTION_SET_RUNTIME_LOG_LEVEL}. Only the exact closed set
     * accepted by {@link DaemonWrapper#isRuntimeLogLevel} is forwarded;
     * an intent carrying anything else is ignored.
     */
    public static final String EXTRA_RUNTIME_LOG_LEVEL =
            "org.openi2pd.router.extra.RUNTIME_LOG_LEVEL";

    private static final String CHANNEL_ID = "i2pd_service";
    private static final int NOTIFICATION_ID = 1;
    private static final long POLL_INTERVAL_MS = 1000L;
    private static final int LOG_FETCH_LIMIT = 200;
    private static final int MAX_LOG_ENTRIES = 1000;
    private static final int MAX_ERROR_TEXT = 4096;
    /*
     * Bounded diagnostics counter for task-removal events; never a
     * run-state write.
     */
    private static final int MAX_TASK_REMOVED_EVENTS = 20;
    private static final String PREFERENCES = "router_state";
    /*
     * Distinct published/logged state used when a restore could not
     * reach the foreground. It is prefixed to the snapshot error text
     * until the single bounded retry runs, so the UI never shows a
     * healthy router that does not exist.
     */
    private static final String RESTORE_DEFERRED = "restoreDeferred";
    private static final String RESTORE_DEFERRED_NOTE = RESTORE_DEFERRED
            + ": the persisted run state could not be restored yet; the next bind retries once";
    /*
     * Coarse process-wide flag for components that cannot bind (Quick
     * Settings tile, deprecated connectivity receiver). It only mirrors
     * the daemon state; it is not a service singleton and holds no
     * listener references.
     */
    private static volatile boolean routerRunning;
    private long ownerEpoch;

    public interface Listener {
        /* Called on the main thread with an immutable snapshot. */
        void onRouterSnapshot(RouterSnapshot snapshot);

        /*
         * Called on the main thread when the retained log list changes.
         */
        void onRouterLogs(List<LogEntry> logs);
    }

    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final CopyOnWriteArrayList<Listener> listeners = new CopyOnWriteArrayList<>();
    private final AtomicBoolean pollInFlight = new AtomicBoolean(false);
    private final AtomicBoolean torrentInFlight = new AtomicBoolean(false);
    /*
     * Bounds concurrent reseed requests; the native bootstrap is
     * single-flight too.
     */
    private final AtomicBoolean reseedInFlight = new AtomicBoolean(false);
    private volatile Runnable cancelTorrentImport;
    private volatile RuntimeAdminPolicy.ReseedRead signedRead;
    private volatile Runnable cancelHostsDocument;
    private volatile Runnable cancelLeaseImport;
    private final DeferredRestart.Generation restart = new DeferredRestart.Generation();
    /*
     * Durable generation of the Running intent persisted by the active
     * restart. Its failure completion cannot overwrite a newer Start.
     */
    private volatile long restartIntentGeneration;
    private final RouterControlEndpoint binder = new RouterControlEndpoint(this);

    private final ExecutorService safWorker = TorrentSafTaskExecutor.create();
    private Executor worker;
    private DaemonWrapper daemon;
    private NotificationManager notificationManager;
    /*
     * Android filters Wi-Fi multicast unless a MulticastLock is held.
     * UPnP SSDP discovery needs it while the router is running; the
     * lock is reference-counted explicitly and released on every
     * terminal state.
     */
    private WifiManager.MulticastLock multicastLock;

    private volatile boolean destroyed;
    private volatile boolean foregroundShown;
    private volatile boolean statusSnapshotSupported = true;
    private volatile boolean recentLogsSupported = true;
    private volatile RouterSnapshot lastSnapshot;
    private volatile List<LogEntry> lastLogs = Collections.emptyList();
    /*
     * Only the worker thread writes this; volatile for main-thread
     * snapshots.
     */
    private volatile long lastLogSequence;
    /*
     * Bumped by clearLogs(); an older poll must not republish the
     * cleared list.
     */
    private volatile long logsEpoch;
    private volatile DaemonWrapper.State lastNotificationState;
    private volatile String lastNotificationLocale = "";
    /*
     * Serialises the read-modify-write of the persisted run state so a
     * generation increment cannot be lost between a main-thread command
     * and the daemon state listener.
     */
    private final Object runStateLock = new Object();
    /*
     * One-shot marker set when a restore could not enter the
     * foreground. The next bind consumes it exactly once, so no
     * unbounded retry loop exists.
     */
    private volatile boolean restoreRetryPending;
    /*
     * Remaining drain delay that must be re-armed once a restored
     * daemon reports {@code startedOkay}; {@code -1} when no resume is
     * pending. The native deadline lives only in {@link DaemonWrapper},
     * so a fresh process has to re-arm it after the asynchronous start
     * completes.
     */
    private volatile long pendingDrainResumeMillis = -1L;
    /*
     * Main-thread diagnostics counter; bounded so a swipe loop cannot
     * spam the log.
     */
    private int taskRemovedEvents;

    private final Runnable pollTick = new Runnable() {
        @Override
        public void run() {
            if (destroyed || listeners.isEmpty()) {
                return;
            }
            if (!pollInFlight.compareAndSet(false, true)) {
                return;
            }
            try {
                worker.execute(() -> {
                    PollResult result;
                    try {
                        result = pollBlocking();
                    } catch (Throwable tr) {
                        result = new PollResult(
                                localSnapshotWithError(describe(tr)), lastLogs, false, logsEpoch);
                    }
                    final PollResult published = result;
                    mainHandler.post(() -> {
                        pollInFlight.set(false);
                        if (destroyed) {
                            return;
                        }
                        applyPoll(published);
                        if (!listeners.isEmpty()) {
                            mainHandler.postDelayed(pollTick, POLL_INTERVAL_MS);
                        }
                    });
                });
            } catch (RejectedExecutionException e) {
                pollInFlight.set(false);
                Log.w(TAG, "poll rejected after service owner retired");
            }
        }
    };

    /*
     * The graceful-stop deadline is scheduled on the service main
     * handler and only enqueues the native stop on the single-thread
     * worker. This replaces the legacy timer thread and keeps every
     * JNI-visible transition on the service command path.
     *
     * <p>The terminal intent is persisted before the native stop, so a
     * process death between this callback and the native call cannot
     * resurrect the router: the next owner sees an expired or stopped
     * run state.</p>
     */
    private final Runnable gracefulStopExpired = () -> {
        if (destroyed) {
            return;
        }
        enqueueControl(() -> {
            DaemonWrapper local = daemon;
            if (local == null) {
                return;
            }
            RouterRunState persisted = readRunState();
            long now = wallClockNow();
            switch (persisted.drainTimerDecision(now)) {
            case Ignore -> {
                // A cancel, an explicit stop or a new run request
                // superseded the drain. The durable phase is
                // authoritative; the native wrapper still reporting a
                // schedule must not stop the successor run.
            }
            case Reschedule -> {
                // The timer fired early or the deadline moved to a
                // later window. Re-arming never stops before the
                // persisted wall-clock deadline.
                scheduleGracefulStopExpired();
            }
            case Stop -> {
                pendingDrainResumeMillis = -1L;
                // Only the generation that armed the deadline may
                // become the terminal stop. A concurrent start or
                // cancel already advanced the durable intent.
                if (persistStoppedIfGeneration(persisted.generation())) {
                    local.stopDaemon();
                }
            }
            }
        });
    };

    // Continue monitoring without a bound Activity. At most one sample
    // is outstanding per run. A delayed result cannot stop a restart.
    private volatile long memoryGeneration;
    private volatile Runnable memoryTick;

    private void sampleMemory(long generation) {
        if (destroyed || !routerRunning || generation != memoryGeneration
                || !ServiceOwnerEpoch.isCurrent(ownerEpoch))
            return;
        enqueueControl(() -> {
            if (generation != memoryGeneration || !routerRunning)
                return;
            boolean low = false;
            try {
                ActivityManager manager = getSystemService(ActivityManager.class);
                if (manager != null) {
                    ActivityManager.MemoryInfo info = new ActivityManager.MemoryInfo();
                    manager.getMemoryInfo(info);
                    low = info.lowMemory;
                }
            } catch (RuntimeException ignored) {
                // A missing platform hint must not hide a native failure.
            }
            boolean emergency = false;
            try {
                emergency = I2PD_JNI.memoryPressureNative(low);
            } catch (RuntimeException | LinkageError ignored) {
                // A transient native hint failure must not end the
                // periodic memory-pressure monitoring chain.
            }
            final boolean reachEmergency = emergency;
            mainHandler.post(() -> {
                if (destroyed || generation != memoryGeneration || !routerRunning
                        || !ServiceOwnerEpoch.isCurrent(ownerEpoch))
                    return;
                if (reachEmergency) {
                    stopRouter();
                } else {
                    Runnable tick = memoryTick;
                    if (tick != null && generation == memoryGeneration)
                        mainHandler.postDelayed(tick, 5_000L);
                }
            });
        });
    }

    private final DaemonWrapper.StateUpdateListener daemonStateListener =
            this::onDaemonStateChanged;

    private void onDaemonStateChanged(DaemonWrapper.State oldState, DaemonWrapper.State newState) {
        ServiceOwnerEpoch.runIfCurrent(ownerEpoch, () -> {
            if (destroyed) {
                return;
            }
            routerRunning = newState.isStartedOkay();
            long generation = ++memoryGeneration;
            if (memoryTick != null)
                mainHandler.removeCallbacks(memoryTick);
            if (routerRunning) {
                memoryTick = () -> sampleMemory(generation);
                mainHandler.post(memoryTick);
            }
            if (newState == DaemonWrapper.State.stopped) {
                mainHandler.removeCallbacks(gracefulStopExpired);
                pendingDrainResumeMillis = -1L;
                if (!restart.busy()) {
                    releaseMulticastLock();
                }
            } else if (newState == DaemonWrapper.State.startFailed) {
                releaseMulticastLock();
                if (pendingDrainResumeMillis >= 0L) {
                    // A drain cannot be re-armed against a daemon that
                    // never started. The persisted Draining phase stays
                    // in place so the next owner decides once, from the
                    // wall-clock deadline, instead of retrying in a
                    // loop.
                    pendingDrainResumeMillis = -1L;
                    markRestoreDeferred("daemon start failed during a restored drain");
                }
            }
            if (newState == DaemonWrapper.State.startedOkay) {
                pendingDrainResumeMillis = -1L;
                // The start is asynchronous, so any durable drain is
                // re-armed on the worker from the persisted wall-clock
                // deadline rather than right after startDaemon(), where
                // the wrapper is still in "starting" and would stop the
                // router immediately.
                enqueueControl(this::resumeDrainOnWorker);
            }
            Object ready = restart.awaitingReadiness();
            if (ready != null && newState != DaemonWrapper.State.starting) {
                mainHandler.post(() -> {
                    if (!destroyed && ServiceOwnerEpoch.isCurrent(ownerEpoch))
                        finishRestart(ready, true);
                });
            }
            // A stopped transition does not write the durable intent.
            // Every stop path persists its own terminal state, or the
            // newer Start generation wins when a stop is still
            // unwinding. An explicit restart keeps the intent set
            // until the new start completes, so stopIfIdle() cannot
            // tear the service down between the stop and start phases.
            mainHandler.post(() -> {
                if (destroyed || !ServiceOwnerEpoch.isCurrent(ownerEpoch)) {
                    return;
                }
                updateNotification();
                I2PdQSTileService.requestRefresh(this);
                if (!listeners.isEmpty()) {
                    pollNow();
                }
                stopIfIdle();
            });
        });
    }

    /**
     * Acquire the owner epoch and reconcile the durable run intent
     * once.
     *
     * <p>Runs on the main thread. It creates the owner-scoped view over
     * the single process FIFO (the gate that fences a stale service
     * owner), constructs {@link DaemonWrapper} with {@code
     * autoStart=false} and publishes the first local snapshot. A {@code
     * Stopped} intent does nothing, a running intent starts the daemon,
     * and a drain is either finished (its deadline passed while the
     * process was gone) or re-armed with the remaining wall-clock
     * delay. If the foreground notification cannot be installed the
     * intent is retained and reported as a deferred restore; a router
     * is never started without its notification.</p>
     */
    @Override
    public void onCreate() {
        super.onCreate();
        ownerEpoch = ServiceOwnerEpoch.acquire();
        Application appContext = getApplication();
        TorrentSafStorage.initialize(appContext);
        notificationManager =
                (NotificationManager) appContext.getSystemService(NOTIFICATION_SERVICE);
        // The channel is created and verified inside
        // ensureForeground(); a failure there fails the command closed
        // instead of being swallowed here, where a missing channel
        // would silently disable the foreground service for the rest of
        // the process lifetime.

        // All owners share one process-local FIFO. The owner gate
        // fences stale submissions; NativeCallGuard still serializes
        // JNI entry itself.
        worker = ServiceOwnerEpoch.ownerExecutor(ownerEpoch);

        ConnectivityManager connectivityManager =
                (ConnectivityManager) appContext.getSystemService(CONNECTIVITY_SERVICE);
        // The control worker is also the serial dispatcher for
        // connectivity updates: the native call takes the shared
        // native-call lock, which a reseed can hold for minutes, and
        // the ConnectivityManager callback itself arrives on the main
        // thread.
        daemon = new DaemonWrapper(
                appContext, appContext.getAssets(), connectivityManager, false, worker);
        daemon.addStateChangeListener(daemonStateListener);
        lastSnapshot = localSnapshot();
        routerRunning = false;

        // Reconcile the durable run intent exactly once per owner
        // creation. Stopped never starts; a drain whose deadline passed
        // while the process was gone becomes the terminal stop it was
        // heading for; a drain still inside its window is re-armed with
        // the remaining wall-clock delay.
        RestorePlan plan = reconcilePersistedRunState();
        switch (plan.action()) {
        case STAY_STOPPED -> {
            // Nothing to restore. A binding UI can still start the
            // router.
        }
        case START_RUNNING -> {
            if (ensureForeground()) {
                enqueueControl(this::startDaemonWithMulticast);
            } else {
                // Sticky restart or a fresh bind after process death.
                // If the process is in a state where a foreground
                // service may not be started, keep the persisted intent
                // and publish the deferred restore so the next bind
                // retries once.
                Log.w(TAG, "foreground notification unavailable during restore");
                markRestoreDeferred("foreground unavailable");
                stopSelf();
            }
        }
        case RESUME_DRAIN -> {
            if (ensureForeground()) {
                startDrainRestore(plan.remainingDrainMs());
            } else {
                Log.w(TAG, "foreground notification unavailable while resuming a drain");
                markRestoreDeferred("foreground unavailable");
                stopSelf();
            }
        }
        }
    }

    /**
     * Dispatch one {@link RouterCommand} and decide the service
     * stickiness.
     *
     * <p>Called on the main thread. The sealed command is decoded by
     * {@link RouterCommand#fromAction(String, String)} and matched
     * exhaustively, so a new record fails compilation here instead of
     * being silently ignored. Commands that need the foreground enter
     * it first and fail only their own start id, which satisfies the
     * platform's five-second {@code startForeground()} obligation.
     * Native work is always enqueued on the control worker; no path
     * blocks the main thread. The result is {@code START_STICKY} only
     * while the persisted intent or a started daemon still needs the
     * service, so an explicit stop, an unknown action and a restore
     * that stays stopped are never sticky.</p>
     */
    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent == null ? null : intent.getAction();
        // The extra is read only for its own action, exactly as before:
        // an unrelated intent must never observe a wrong-typed extra
        // that this service does not consume.
        String runtimeLogLevel = intent != null && ACTION_SET_RUNTIME_LOG_LEVEL.equals(action)
                ? intent.getStringExtra(EXTRA_RUNTIME_LOG_LEVEL)
                : null;
        RouterCommand command = RouterCommand.fromAction(action, runtimeLogLevel);

        // Exhaustive over the sealed hierarchy: a new RouterCommand
        // record fails compilation here instead of being silently
        // ignored.
        switch (command) {
        case RouterCommand.Restore ignored -> {
            // START_STICKY restart. Reconcile the durable run state: a
            // stopped router is never restarted, a finished drain stays
            // stopped and a live drain is re-armed with its remaining
            // wall-clock delay.
            RestorePlan plan = reconcilePersistedRunState();
            if (plan.action() == RestoreAction.STAY_STOPPED) {
                clearGracefulDeadline();
                stopSelfResult(startId);
                return START_NOT_STICKY;
            }
            if (!ensureForegroundOrFail(startId)) {
                markRestoreDeferred("foreground unavailable");
                return START_NOT_STICKY;
            }
            if (plan.action() == RestoreAction.RESUME_DRAIN) {
                startDrainRestore(plan.remainingDrainMs());
            } else {
                enqueueControl(this::startDaemonWithMulticast);
            }
            return START_STICKY;
        }
        case RouterCommand.FirstLaunch ignored -> {
            // A delayed permission response must respect any stop that
            // was persisted while the Activity waited for the user.
            if (hasPersistedRunState(this)) {
                stopSelfIfIdle(startId);
            } else {
                if (!ensureForegroundOrFail(startId))
                    return START_NOT_STICKY;
                beginRunRequest();
                enqueueControl(this::startDaemonWithMulticast);
            }
        }
        case RouterCommand.Start ignored -> {
            if (!ensureForegroundOrFail(startId)) {
                return START_NOT_STICKY;
            }
            beginRunRequest();
            enqueueControl(this::startDaemonWithMulticast);
        }
        case RouterCommand.Stop ignored -> {
            persistStopped();
            clearGracefulDeadline();
            // Queue the idempotent native stop before the foreground
            // check: an explicit stop must reach the daemon even when
            // the notification cannot be installed. A
            // startForegroundService() caller still expects
            // startForeground() or stopSelf() within five seconds, and
            // ensureForegroundOrFail() stops this start id on failure.
            enqueueControl(daemon::stopDaemon);
            if (!ensureForegroundOrFail(startId)) {
                return START_NOT_STICKY;
            }
            // An explicit stop is never sticky. If the process dies
            // before the queued native shutdown completes, let the next
            // user action start a clean service rather than
            // resurrecting a stopping one.
            return START_NOT_STICKY;
        }
        case RouterCommand.Restart ignored -> {
            if (!ensureForegroundOrFail(startId)) {
                return START_NOT_STICKY;
            }
            // Persist intent before the worker starts the two-phase
            // restart, so a process death cannot leave a non-sticky
            // half-restarted service behind.
            enqueueRestart();
        }
        case RouterCommand.GracefulStop ignored -> {
            if (!ensureForegroundOrFail(startId)) {
                return START_NOT_STICKY;
            }
            beginGracefulStopRequest();
            stopSelfIfIdle(startId);
        }
        case RouterCommand.CancelGracefulStop ignored -> {
            cancelGracefulStopRequest();
            stopSelfIfIdle(startId);
        }
        case RouterCommand.ReloadTunnels ignored -> {
            enqueueControl(daemon::reloadTunnelsConfigs);
            stopSelfIfIdle(startId);
        }
        case RouterCommand.Reseed ignored -> {
            enqueueControl(() -> {
                DaemonWrapper local = daemon;
                if (local != null) {
                    local.requestReseed();
                }
            });
            stopSelfIfIdle(startId);
        }
        case RouterCommand.SetRuntimeLogLevel(var level) -> handleRuntimeLogLevel(level, startId);
        case RouterCommand.Unknown ignored -> {
            handleUnknownAction(startId);
            // An unrecognised action never makes the service sticky,
            // even if the running daemon would otherwise keep it alive.
            return START_NOT_STICKY;
        }
        }

        return readShouldRun() || daemon.isStartedOkay() ? START_STICKY : START_NOT_STICKY;
    }

    /*
     * Enter the foreground for the current command or fail the command.
     *
     * <p>A {@code startForegroundService()} caller expects {@code
     * startForeground()} or {@code stopSelf()} within five seconds, so
     * a missing notification fails only this start id; the caller then
     * returns {@link #START_NOT_STICKY}. The daemon never runs without
     * its notification.</p>
     */
    private boolean ensureForegroundOrFail(int startId) {
        if (ensureForeground()) {
            return true;
        }
        stopSelfResult(startId);
        return false;
    }

    /*
     * Forward one runtime log level to the control worker. A null or
     * unknown value is rejected before any native state is touched; the
     * command then keeps the service's current stickiness, like the
     * shared return used by the other non-terminal actions.
     */
    private void handleRuntimeLogLevel(String level, int startId) {
        if (DaemonWrapper.isRuntimeLogLevel(level)) {
            enqueueControl(() -> {
                DaemonWrapper local = daemon;
                if (local != null) {
                    local.applyRuntimeLogLevel(level);
                }
            });
            stopSelfIfIdle(startId);
            return;
        }
        Log.w(TAG, "ignoring runtime log level request with an invalid value");
        stopSelfIfIdle(startId);
    }

    /*
     * Ignore an unrecognised action and release the service when it is
     * idle.
     */
    private void handleUnknownAction(int startId) {
        Log.w(TAG, "ignoring unknown service action");
        stopSelfIfIdle(startId);
    }

    /*
     * Stop only this start id when neither the persisted run intent nor
     * a started daemon still needs the service. This is the
     * command-scoped counterpart of {@link #stopIfIdle()} and must not
     * tear down a restart that is still between its two phases.
     */
    private void stopSelfIfIdle(int startId) {
        if (!readShouldRun() && !daemon.isStartedOkay()) {
            stopSelfResult(startId);
        }
    }

    /** The only bound entry point is the private AIDL endpoint. */
    @Override
    public IBinder onBind(Intent intent) {
        return binder.attach();
    }

    /*
     * Safety net for a client that died without unregistering:
     * observation stops, while the daemon, the notification and the
     * persisted run state keep running. A retained started service
     * reopens admission when the next binding arrives.
     */
    @Override
    public boolean onUnbind(Intent intent) {
        binder.detach(false);
        // The repository unregisters explicitly; this is the safety net
        // for a client that died without doing so.
        listeners.clear();
        mainHandler.removeCallbacks(pollTick);
        return true;
    }

    @Override
    public void onRebind(Intent intent) {
        binder.attach();
    }

    /*
     * The manifest contract is {@code android:stopWithTask="false"}, so
     * removing the task is a UI event and not a router command. The
     * foreground service, the daemon and the persisted run state are
     * left untouched; only the notification is republished and one
     * bounded diagnostics counter moves. An OEM that force-stops the
     * process still relies on START_STICKY plus the persisted run
     * state, never on this callback.
     */
    @Override
    public void onTaskRemoved(Intent rootIntent) {
        if (!destroyed) {
            if (taskRemovedEvents < MAX_TASK_REMOVED_EVENTS) {
                taskRemovedEvents++;
                Log.i(TAG,
                        "task removed; the router keeps running (" + taskRemovedEvents + "/"
                                + MAX_TASK_REMOVED_EVENTS + ")");
            }
            // Refresh the notification text without changing any state.
            publishNotification();
        }
        super.onTaskRemoved(rootIntent);
    }

    /*
     * Tear down this service owner without losing the run intent.
     *
     * <p>Runs on the main thread. Retirement and the mandatory native
     * stop are queued atomically, so work already accepted by this
     * owner drains ahead of the stop and no later submission from it
     * can run. The SAF lane is shut down, the pending import cancel
     * hook is invoked and the main-handler messages are purged.</p>
     *
     * <p>In-flight providers may continue cleanup, while epoch-fenced
     * callbacks cannot publish after retirement. Persisted run state is
     * kept so {@code START_STICKY} can restore the router.</p>
     */
    @Override
    public void onDestroy() {
        binder.detach(true);
        ServiceOwnerEpoch.retireAndQueueStop(ownerEpoch,
                wasCurrentOwner
                -> {
                    destroyed = true;
                    if (wasCurrentOwner) {
                        routerRunning = false;
                    }
                },
                () -> {
                    if (daemon == null) {
                        return;
                    }
                    try {
                        daemon.stopDaemon();
                    } catch (Throwable tr) {
                        Log.w(TAG, "shutdown task failed", tr);
                    }
                });
        Runnable cancelImport = cancelTorrentImport;
        if (cancelImport != null)
            cancelImport.run();
        Runnable hostsCancel = cancelHostsDocument;
        if (hostsCancel != null)
            hostsCancel.run();
        Runnable leaseCancel = cancelLeaseImport;
        if (leaseCancel != null)
            leaseCancel.run();
        safWorker.shutdownNow();
        if (memoryTick != null)
            mainHandler.removeCallbacks(memoryTick);
        mainHandler.removeCallbacks(pollTick);
        mainHandler.removeCallbacks(gracefulStopExpired);
        pendingDrainResumeMillis = -1L;
        if (daemon != null) {
            daemon.removeStateChangeListener(daemonStateListener);
        }
        // Native shutdown is never performed on the main thread.
        // Stopping unconditionally also cancels a start that is still
        // in progress: checking only isStartedOkay() would let that
        // start thread finish after the service and its notification
        // are gone. The persisted run state is intentionally not
        // cleared, so START_STICKY can still restore the router after a
        // system-initiated destruction.
        releaseMulticastLock();
        stopForegroundCompat();
        // Destruction only: remove messages currently in this handler,
        // including SAF deadlines.
        //
        // SAF callback delivery checks the retired epoch, covering
        // completions queued after this purge.
        // A plain stop keeps queued callbacks so work can report.
        mainHandler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    /*
     * Android 15+ calls this when a time-limited foreground service
     * type exceeds its budget. The router uses specialUse, which has no
     * such limit, but dataSync on API 29..33 and any future type change
     * still get a graceful, fail-closed shutdown instead of a crashed
     * service.
     */
    @Override
    public void onTimeout(int startId, int fgsType) {
        Log.w(TAG, "foreground service timeout for type " + fgsType);
        persistStopped();
        clearGracefulDeadline();
        enqueueControl(daemon::stopDaemon);
        // The platform requires a timed-out dataSync service to stop
        // itself. onDestroy repeats the native stop request, which is
        // idempotent.
        stopSelf(startId);
    }

    // -----------------------------------------------------------------
    // Main-thread operations behind the Binder endpoint
    // -----------------------------------------------------------------

    /*
     * Register an observation listener and publish the current snapshot
     * and log list immediately, then start the one-second poll.
     *
     * <p>Safe to call from any thread: all work is posted to the main
     * thread, so the listener callbacks always arrive there.
     * Registering is also the single documented retry point for a
     * restore that could not reach the foreground on the first attempt,
     * which keeps a stuck restore bounded.</p>
     */
    public void registerListener(Listener listener) {
        if (listener == null) {
            return;
        }
        runOnMain(() -> {
            if (destroyed) {
                return;
            }
            if (!listeners.contains(listener)) {
                listeners.add(listener);
            }
            RouterSnapshot snapshot = lastSnapshot;
            if (snapshot == null || snapshot.state() != daemon.getState()) {
                snapshot = localSnapshot();
            }
            listener.onRouterSnapshot(snapshot);
            listener.onRouterLogs(lastLogs);
            // A bind is the documented retry point for a restore that
            // could not reach the foreground; the marker allows exactly
            // one attempt.
            retryDeferredRestore();
            pollNow();
        });
    }

    /*
     * Remove one listener; removing the last one stops status/log
     * polling.
     */
    public void unregisterListener(Listener listener) {
        if (listener == null) {
            return;
        }
        runOnMain(() -> {
            listeners.remove(listener);
            if (listeners.isEmpty()) {
                mainHandler.removeCallbacks(pollTick);
            }
        });
    }

    public RouterSnapshot getLastSnapshot() {
        RouterSnapshot snapshot = lastSnapshot;
        return snapshot != null ? snapshot : localSnapshot();
    }

    public List<LogEntry> getLastLogs() {
        return lastLogs;
    }

    public void refresh() {
        runOnMain(this::pollNow);
    }

    /*
     * Answer the UI's first-run setup query from the router process.
     * Only this process owns router_state; the UI keeps its own
     * router_presentation marker. The reply is "1" when any run record
     * exists so an upgrade or stopped router keeps the dashboard flow,
     * and "0" only for a genuinely fresh install.
     */
    public void readSetupState(java.util.function.Consumer<String> callback) {
        if (callback == null) {
            return;
        }
        runOnMain(() -> callback.accept(hasPersistedRunState(this) ? "1" : "0"));
    }

    /*
     * Request a start and persist the running intent before the worker
     * is asked. Main-thread safe; the wrapper rejects a start while one
     * is already running, so repeated taps cannot create a second
     * daemon.
     */
    public void startRouter() {
        runOnMain(() -> {
            if (destroyed || !ensureForeground()) {
                if (!destroyed) {
                    Log.w(TAG, "unable to start foreground notification");
                }
                return;
            }
            beginRunRequest();
            enqueueControl(this::startDaemonWithMulticast);
        });
    }

    /*
     * Terminal stop: persist {@code Stopped}, clear the graceful
     * deadline and enqueue the native stop on the control worker. The
     * caller is never blocked and the daemon is never stopped on the
     * main thread.
     */
    public void stopRouter() {
        runOnMain(() -> {
            if (destroyed) {
                return;
            }
            persistStopped();
            clearGracefulDeadline();
            enqueueControl(daemon::stopDaemon);
        });
    }

    /* Restart through the wrapper's ordered stop-then-start path. */
    public void restartRouter() {
        runOnMain(() -> {
            if (destroyed || !ensureForeground()) {
                if (!destroyed) {
                    Log.w(TAG, "unable to start foreground notification");
                }
                return;
            }
            enqueueRestart();
        });
    }

    /*
     * Reserve once on the main thread before updating RouterRunState.
     * A duplicate does not advance the durable run generation or stop
     * a successor that is still starting.
     */
    private void enqueueRestart() {
        Object requestGeneration = restart.begin();
        if (requestGeneration == null)
            return;
        beginRunRequest();
        restartIntentGeneration = readRunState().generation();
        if (!enqueueControl(() -> performRestart(requestGeneration)))
            finishRestart(requestGeneration, false);
    }

    private void performRestart(Object requestGeneration) {
        final long requestOwnerEpoch = ownerEpoch;
        if (!restart.current(requestGeneration))
            return;
        if (!readShouldRun()) {
            restart.retire(requestGeneration);
            return;
        }
        acquireMulticastLock();
        mainHandler.removeCallbacks(gracefulStopExpired);
        pendingDrainResumeMillis = -1L;
        java.util.function.Consumer<Boolean> completion = restarted
                -> TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command
                        -> mainHandler.post(command),
                        () -> finishRestart(requestGeneration, restarted));
        try {
            daemon.restartDaemon(
                    worker, admission -> ServiceOwnerEpoch.runIfCurrent(requestOwnerEpoch, () -> {
                        if (!destroyed)
                            restart.admit(requestGeneration, admission);
                    }), completion);
        } catch (RuntimeException e) {
            Log.e(TAG, "unable to restart the router", e);
            completion.accept(false);
        }
    }

    private void finishRestart(Object requestGeneration, boolean launched) {
        // Publish the waiter before sampling the state. If native start
        // raced ahead, the sample observes its terminal outcome.
        if (launched && !restart.launched(requestGeneration))
            return;
        DaemonWrapper.State state = daemon.getState();
        if (launched && state == DaemonWrapper.State.starting)
            return;
        if (!restart.retire(requestGeneration))
            return;
        if (!launched || !state.isStartedOkay()) {
            if (state == DaemonWrapper.State.stopped || state == DaemonWrapper.State.startFailed) {
                releaseMulticastLock();
                if (!persistStoppedIfGeneration(restartIntentGeneration)) {
                    // A newer Start advanced the durable intent while
                    // this restart was unwinding; keep it Running.
                    stopIfIdle();
                    return;
                }
            }
            Log.w(TAG, "restart did not complete");
        }
        stopIfIdle();
    }

    public void beginGracefulStop() {
        runOnMain(() -> {
            if (destroyed || !ensureForeground()) {
                if (!destroyed) {
                    Log.w(TAG, "unable to start foreground notification");
                }
                return;
            }
            beginGracefulStopRequest();
        });
    }

    /*
     * Persist an explicit start intent and drop any graceful-stop
     * deadline.
     *
     * <p>Starting while a drain is in progress must also cancel the
     * native graceful shutdown; otherwise the deadline would stop a
     * router the operator just asked to keep running. The cancel is
     * enqueued before the caller's start command, so the control worker
     * keeps its ordering.</p>
     */
    private void beginRunRequest() {
        updateRunState(state -> state.running(wallClockNow()));
        mainHandler.removeCallbacks(gracefulStopExpired);
        pendingDrainResumeMillis = -1L;
        // Always cancel an in-flight or scheduled drain before the
        // start command. A graceful-stop command whose durable phase
        // was still Running may have armed the native deadline on the
        // worker; the generation-fenced drain write then refuses to
        // overwrite this Running intent.
        enqueueControl(() -> {
            DaemonWrapper local = daemon;
            if (local != null) {
                local.cancelGracefulShutdown();
            }
        });
    }

    /*
     * Persist the intent to stop when draining and schedule the
     * deadline.
     */
    private void beginGracefulStopRequest() {
        // A stop supersedes even a queued restart that has not yet
        // admitted its native successor.
        restart.cancel();
        // Keep the current intent: a stopped router must not gain a
        // transient Running record that a process death could restore.
        // The worker decides whether the native router can drain and
        // persists Draining or the terminal stop from this captured
        // generation.
        long[] expectedGeneration = {0L};
        updateRunState(state -> {
            expectedGeneration[0] = state.generation();
            return state;
        });
        clearGracefulDeadline();
        beginGracefulStopCommand(expectedGeneration[0]);
    }

    /*
     * Cancel a drain. A stacked or repeated cancel never resurrects a
     * stopped router, and the persisted phase only moves Draining to
     * Running.
     */
    private void cancelGracefulStopRequest() {
        // A cancel on a Running or Draining intent advances the durable
        // generation. An in-flight graceful-stop command that still
        // believed the phase was Running therefore cannot publish
        // Draining after the cancel. A stopped router stays stopped.
        boolean[] ensureRunning = {false};
        updateRunState(state -> {
            RouterRunState next = switch (state.phase()) {
                case Draining -> state.cancelGraceful();
                case Running -> state.running(wallClockNow());
                case Stopped -> state;
            };
            ensureRunning[0] = next.phase() == RouterRunState.Phase.Running;
            return next;
        });
        clearGracefulDeadline();
        enqueueControl(() -> {
            DaemonWrapper local = daemon;
            if (local != null) {
                local.cancelGracefulShutdown();
            }
        });
        if (ensureRunning[0]) {
            // A stale graceful-stop worker may have canceled an
            // in-progress native start before this cancel landed.
            // Starting is idempotent here and recovers that case.
            enqueueControl(this::startDaemonWithMulticast);
        }
    }

    /*
     * Stop accepting transit tunnels and arm the service-owned
     * deadline.
     *
     * <p>The deadline is persisted before the delayed callback is
     * posted, so a process death during the drain is recoverable from
     * the wall clock. If the window already closed while this command
     * was queued, the terminal stop is persisted first and the native
     * stop is issued immediately; a finished drain is never turned back
     * into a running router.</p>
     */
    private void beginGracefulStopCommand(long expectedGeneration) {
        long requestedDelay = DaemonWrapper.GRACEFUL_STOP_DELAY_MILLIS;
        enqueueControl(() -> beginGracefulShutdownOnWorker(requestedDelay, expectedGeneration));
    }

    /*
     * Worker-side counterpart of {@link #beginGracefulStopCommand()}.
     */
    private void beginGracefulShutdownOnWorker(long requestedDelayMs, long expectedGeneration) {
        DaemonWrapper local = daemon;
        if (local == null) {
            return;
        }
        if (readRunState().generation() != expectedGeneration) {
            // The durable intent moved before this task reached the
            // native wrapper; do not touch its current start/drain.
            return;
        }
        long delay = local.beginGracefulShutdown(Math.max(0L, requestedDelayMs));
        if (delay > 0L) {
            long now = wallClockNow();
            long deadline = RouterRunState.sanitizeDeadline(now + delay, now);
            if (deadline <= now) {
                // Corrupt or already-closed window: keep the terminal
                // stop only while this command still owns the newest
                // intent generation.
                if (persistStoppedIfGeneration(expectedGeneration)) {
                    enqueueControl(this::stopDaemonOnWorker);
                }
                return;
            }
            if (!persistDrainingIfGeneration(expectedGeneration, deadline)) {
                // A concurrent start, cancel or stop advanced the
                // durable intent. Its queued native command clears or
                // stops the schedule this request just armed.
                return;
            }
            scheduleGracefulStopExpired();
            return;
        }
        // Either the router drained immediately or a previous deadline
        // had already expired. Persist the terminal intent before the
        // stop so a process death cannot resurrect a finished drain.
        boolean owned = persistStoppedIfGeneration(expectedGeneration);
        if (owned && local.isGracefulShutdownScheduled()) {
            enqueueControl(this::stopDaemonOnWorker);
        }
    }

    /*
     * Replace the single posted drain deadline. The schedule is
     * published on the main thread after checking the current owner so
     * a late worker completion cannot leave a long-delayed callback
     * retaining a retired service.
     */
    private void scheduleGracefulStopExpired() {
        Runnable schedule = () -> {
            if (destroyed || !ServiceOwnerEpoch.isCurrent(ownerEpoch)) {
                return;
            }
            long now = wallClockNow();
            RouterRunState persisted = readRunState();
            if (!persisted.isDraining()) {
                // A cancel or new run already revoked this deadline;
                // never retain a delayed callback for a stale drain.
                mainHandler.removeCallbacks(gracefulStopExpired);
                return;
            }
            long remaining = persisted.remainingDrainMs(now);
            mainHandler.removeCallbacks(gracefulStopExpired);
            mainHandler.postDelayed(gracefulStopExpired, Math.max(1L, remaining));
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            schedule.run();
        } else {
            mainHandler.post(schedule);
        }
    }

    /*
     * Finish a persisted graceful drain after the restored native
     * start reports startedOkay.
     *
     * <p>The durable deadline remains authoritative: a stop or cancel
     * that happened while startup was in flight wins, an already
     * expired deadline goes straight to the terminal stop, and a live
     * drain re-arms only the remaining wall-clock window.</p>
     */
    private void resumeDrainOnWorker() {
        DaemonWrapper local = daemon;
        if (local == null) {
            return;
        }
        RouterRunState persisted = readRunState();
        long now = wallClockNow();
        switch (persisted.drainTimerDecision(now)) {
        case Ignore -> {
            // The persisted intent was stopped, cancelled or replaced
            // while the restored start was in progress.
        }
        case Stop -> {
            if (persistStoppedIfGeneration(persisted.generation())) {
                local.stopDaemon();
            }
        }
        case Reschedule ->
            beginGracefulShutdownOnWorker(persisted.remainingDrainMs(now), persisted.generation());
        }
    }

    /*
     * Enqueue the idempotent native stop; the daemon may already be
     * gone.
     */
    private void stopDaemonOnWorker() {
        DaemonWrapper local = daemon;
        if (local != null) {
            local.stopDaemon();
        }
    }

    public void cancelGracefulStop() {
        runOnMain(() -> {
            if (destroyed) {
                return;
            }
            cancelGracefulStopRequest();
        });
    }

    public void reloadTunnels() {
        runOnMain(() -> {
            if (!destroyed) {
                enqueueControl(daemon::reloadTunnelsConfigs);
            }
        });
    }

    /*
     * Request a NetDb reseed without restarting the router.
     *
     * <p>The native call is single-flight and non-blocking: it starts
     * the owned NetDb job and returns the typed outcome, so the service
     * worker stays ordered with stop and reload. The callback is
     * invoked on the main thread with {@code started}, {@code
     * already-running}, {@code disabled}, {@code accepted}, {@code
     * busy}, {@code unavailable} or {@code failed}.</p>
     */
    public void requestReseed(java.util.function.Consumer<String> callback) {
        if (destroyed || !reseedInFlight.compareAndSet(false, true)) {
            mainHandler.post(() -> callback.accept("busy"));
            return;
        }
        Executor executor = worker;
        try {
            if (executor == null) {
                throw new RejectedExecutionException();
            }
            executor.execute(() -> {
                String outcome = "failed";
                try {
                    DaemonWrapper local = daemon;
                    outcome = local == null ? "unavailable" : local.requestReseed();
                } catch (RuntimeException | LinkageError error) {
                    outcome = "failed";
                } finally {
                    reseedInFlight.set(false);
                }
                String result = outcome;
                mainHandler.post(() -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            reseedInFlight.set(false);
            mainHandler.post(() -> callback.accept("unavailable"));
        }
    }

    /* Apply live transit acceptance on the service worker. */
    public void setTransit(boolean enabled, java.util.function.Consumer<String> callback) {
        runRuntimeAdmin(
                () -> daemon == null ? "unavailable" : daemon.setTransit(enabled), callback);
    }

    /* Apply one closed bandwidth class at runtime. */
    public void setBandwidth(String bandwidthClass, java.util.function.Consumer<String> callback) {
        if (destroyed || !RuntimeAdminPolicy.isValidBandwidthClass(bandwidthClass)) {
            mainHandler.post(() -> callback.accept("invalid"));
            return;
        }
        runRuntimeAdmin(
                ()
                        -> daemon == null ? "unavailable" : daemon.setBandwidth(bandwidthClass),
                callback);
    }

    /* Apply a bounded live share percentage. */
    public void setShareRatio(int percent, java.util.function.Consumer<String> callback) {
        if (destroyed || !RuntimeAdminPolicy.isValidShareRatio(percent)) {
            mainHandler.post(() -> callback.accept("invalid"));
            return;
        }
        runRuntimeAdmin(
                () -> daemon == null ? "unavailable" : daemon.setShareRatio(percent), callback);
    }

    private void runRuntimeAdmin(java.util.function.Supplier<String> command,
            java.util.function.Consumer<String> callback) {
        if (destroyed) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        runOnWorker(() -> {
            String outcome = "failed";
            try {
                outcome = command.get();
            } catch (RuntimeException | LinkageError error) {
                outcome = "failed";
            }
            String result = outcome;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("unavailable"));
    }

    /*
     * Bounded reseed status record on the control worker; empty when
     * stopped.
     */
    public void readReseedStatus(java.util.function.Consumer<String> callback) {
        runOnWorker(() -> {
            String status = "";
            try {
                DaemonWrapper local = daemon;
                status = local == null ? "" : local.getReseedStatus();
            } catch (RuntimeException | LinkageError error) {
                status = "";
            }
            String result = status;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept(""));
    }

    /*
     * Configured tunnel rows on the control worker; empty when stopped.
     */
    public void readTunnelServices(java.util.function.Consumer<String> callback) {
        runOnWorker(() -> {
            String rows = "";
            try {
                DaemonWrapper local = daemon;
                rows = local == null ? "" : local.getTunnelServices();
            } catch (RuntimeException | LinkageError error) {
                rows = "";
            }
            String result = rows;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept(""));
    }

    void tunnelAdmin(String action, String argument, int revision,
            java.util.function.Consumer<String> callback) {
        runOnWorker(() -> {
            var read = signedRead;
            if (revision == 0 && "reseed-job".equals(action) && read != null) {
                String pending = read.pending();
                if (!pending.isEmpty()) {
                    mainHandler.post(() -> callback.accept(pending));
                    return;
                }
            }
            if (revision == 0 && "reseed-cancel".equals(action) && argument.startsWith("read-")) {
                boolean cancelled = read != null && read.cancel(argument);
                mainHandler.post(() -> callback.accept(cancelled ? "ok" : "failed"));
                return;
            }
            DaemonWrapper local = daemon;
            String result = local == null ? "" : local.tunnelAdmin(action, argument, revision);
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept(""));
    }

    /*
     * Start or stop one configured tunnel; the callback receives the
     * outcome token.
     */
    public void tunnelCommand(
            String name, boolean start, java.util.function.Consumer<String> callback) {
        if (destroyed || !RuntimeAdminPolicy.isValidTunnelName(name)) {
            mainHandler.post(() -> callback.accept("invalid"));
            return;
        }
        runOnWorker(() -> {
            String outcome = "failed";
            try {
                DaemonWrapper local = daemon;
                outcome = local == null
                        ? "unavailable"
                        : (start ? local.startTunnel(name) : local.stopTunnel(name));
            } catch (RuntimeException | LinkageError error) {
                outcome = "failed";
            }
            String result = outcome;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("unavailable"));
    }

    /*
     * Add/replace one address-book name; the callback receives the
     * outcome token.
     */
    public void addAddressChecked(String name, String destination, boolean replace,
            java.util.function.Consumer<String> callback) {
        runOnWorker(() -> {
            String outcome = "failed";
            try {
                DaemonWrapper local = daemon;
                outcome = local == null ? "unavailable"
                                        : local.addAddressChecked(name, destination, replace);
            } catch (RuntimeException | LinkageError error) {
                outcome = "failed";
            }
            String result = outcome;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("unavailable"));
    }

    /* Address-book subscription sources, one bounded URL per line. */
    public void readSubscriptions(java.util.function.Consumer<String> callback) {
        runOnWorker(() -> {
            String rows = "";
            try {
                DaemonWrapper local = daemon;
                rows = local == null ? "" : local.getSubscriptions();
            } catch (RuntimeException | LinkageError error) {
                rows = "";
            }
            String result = rows;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept(""));
    }

    /*
     * Add or remove one subscription source; the callback receives the
     * outcome token.
     */
    public void subscriptionCommand(
            String url, boolean add, java.util.function.Consumer<String> callback) {
        if (destroyed || !RuntimeAdminPolicy.isValidSubscriptionUrl(url)) {
            mainHandler.post(() -> callback.accept("invalid"));
            return;
        }
        runOnWorker(() -> {
            String outcome = "failed";
            try {
                DaemonWrapper local = daemon;
                outcome = local == null
                        ? "unavailable"
                        : (add ? local.addSubscription(url) : local.removeSubscription(url));
            } catch (RuntimeException | LinkageError error) {
                outcome = "failed";
            }
            String result = outcome;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("unavailable"));
    }

    /*
     * Ban or unban one base64 router hash; the callback receives the
     * outcome token.
     */
    public void banCommand(String hash, boolean ban, java.util.function.Consumer<String> callback) {
        if (destroyed || !RuntimeAdminPolicy.isValidRouterHash(hash)) {
            mainHandler.post(() -> callback.accept("invalid"));
            return;
        }
        runOnWorker(() -> {
            String outcome = "failed";
            try {
                DaemonWrapper local = daemon;
                outcome = local == null ? "unavailable"
                                        : (ban ? local.banRouter(hash) : local.unbanRouter(hash));
            } catch (RuntimeException | LinkageError error) {
                outcome = "failed";
            }
            String result = outcome;
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("unavailable"));
    }

    /*
     * Run one bounded native command on the control worker or report
     * unavailability.
     */
    private void runOnWorker(Runnable work, Runnable unavailable) {
        Executor executor = worker;
        if (destroyed || executor == null) {
            mainHandler.post(unavailable);
            return;
        }
        try {
            executor.execute(work);
        } catch (RejectedExecutionException error) {
            mainHandler.post(unavailable);
        }
    }

    /*
     * Apply one runtime log level to the running logger on the control
     * worker. The caller persists any preference separately; this path
     * only changes the live logger and never writes {@code i2pd.conf}.
     */
    public void applyRuntimeLogLevel(String level, java.util.function.Consumer<Boolean> callback) {
        if (destroyed || !DaemonWrapper.isRuntimeLogLevel(level)) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        Executor executor = worker;
        try {
            if (executor == null) {
                throw new RejectedExecutionException();
            }
            executor.execute(() -> {
                boolean applied = false;
                try {
                    DaemonWrapper local = daemon;
                    applied = local != null && local.applyRuntimeLogLevel(level);
                } catch (RuntimeException | LinkageError error) {
                    applied = false;
                }
                boolean result = applied;
                mainHandler.post(() -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(false));
        }
    }

    public void clearLogs() {
        runOnMain(() -> enqueueControl(() -> {
            ++logsEpoch;
            // Keep the sequence cursor: resetting it would replay every
            // retained native record on the next poll and undo the
            // clear.
            lastLogs = Collections.emptyList();
            mainHandler.post(() -> publishLogs(Collections.emptyList()));
        }));
    }

    // -----------------------------------------------------------------
    // Commands used by receivers/tile without binding.
    // -----------------------------------------------------------------

    /*
     * Coarse process-wide mirror for components that cannot bind (Quick
     * Settings tile, deprecated receivers). It reflects the last
     * published daemon state and is not a singleton handle: it carries
     * no listener, no native pointer and no run-state write.
     */
    public static boolean isRouterRunning() {
        return routerRunning;
    }

    /*
     * Deliver a start intent from a caller that cannot bind its own
     * service.
     *
     * <p>A user action (the Quick Settings tile) always requests a run,
     * so it persists the running intent before the daemon starts.</p>
     */
    public static boolean requestStart(Context context) {
        return sendCommand(context, ACTION_START, true);
    }

    /**
     * Deliver the sticky-restore command from a caller that cannot bind
     * its own service (the boot and package-replace receiver).
     *
     * <p>The intent deliberately carries no action, so the service runs
     * {@link #reconcilePersistedRunState()} exactly as a {@code
     * START_STICKY} restart does: a stopped router is never started, an
     * expired drain becomes the terminal stop it was already heading
     * for and a live drain is re-armed with its remaining wall-clock
     * delay. A broadcast therefore cannot turn a persisted stop, or a
     * finished drain, into a fresh run: only an explicit start action
     * may do that.</p>
     *
     * @return whether the platform accepted the service start
     */
    public static boolean requestRestore(Context context) {
        return sendCommand(context, null, true);
    }

    public static boolean requestStop(Context context) {
        // ACTION_STOP is idempotent. It must also be deliverable while
        // the router is starting or stuck in startFailed; gating on
        // startedOkay left Quick Settings unable to cancel that state.
        return sendCommand(context, ACTION_STOP, false);
    }

    /*
     * True when the persisted run intent still asks for a running
     * router at the current wall-clock instant. A fresh install has no
     * record at all and auto-starts once; after an explicit stop, an
     * expired drain, or the service having started at boot/from the
     * tile, a later Activity launch or broadcast must not silently
     * restart a deliberately stopped daemon.
     */
    public static boolean isStartRequested(Context context) {
        if (context == null)
            return false;
        Context appContext = context.getApplicationContext();
        if (appContext == null)
            appContext = context;
        return loadRunState(appContext).shouldRunAt(wallClockNow());
    }

    static boolean hasPersistedRunState(Context context) {
        if (context == null) {
            return false;
        }
        Context appContext = context.getApplicationContext();
        if (appContext == null) {
            appContext = context;
        }
        return RouterRunState.hasPersisted(
                appContext.getSharedPreferences(PREFERENCES, MODE_PRIVATE));
    }

    private static boolean sendCommand(Context context, String action, boolean foreground) {
        if (context == null) {
            return false;
        }
        Context appContext = context.getApplicationContext();
        if (appContext == null) {
            appContext = context;
        }
        Intent intent = new Intent(appContext, RouterService.class).setAction(action);
        try {
            if (foreground) {
                ContextCompat.startForegroundService(appContext, intent);
            } else {
                appContext.startService(intent);
            }
            return true;
        } catch (RuntimeException e) {
            // Never fall back to startForegroundService() for commands
            // that do not enter the foreground themselves: that would
            // create a five-second startForeground() obligation for a
            // no-op command.
            Log.w(TAG, "unable to deliver service command " + describeCommand(action), e);
            return false;
        }
    }

    /* Non-secret label for one command action in a diagnostic. */
    private static String describeCommand(String action) {
        return action == null ? "RESTORE" : action;
    }

    // -----------------------------------------------------------------
    // Polling and publication
    // -----------------------------------------------------------------

    private record PollResult(
            RouterSnapshot snapshot, List<LogEntry> logs, boolean logsChanged, long logsEpoch) {}

    private void pollNow() {
        if (destroyed || listeners.isEmpty()) {
            return;
        }
        mainHandler.removeCallbacks(pollTick);
        mainHandler.post(pollTick);
    }

    private PollResult pollBlocking() {
        final long epoch = logsEpoch;
        DaemonWrapper local = daemon;
        if (local == null) {
            return new PollResult(
                    RouterSnapshot.empty(DaemonWrapper.State.uninitialized, "", "", 0L), lastLogs,
                    false, logsEpoch);
        }

        if (local.getDataDirStatus() == DaemonWrapper.DataDirStatus.pending) {
            local.refreshDataDirSelectionForDiagnostics();
        }
        DaemonWrapper.State state = local.getState();
        String errorText = describe(local.getLastThrowable());
        ServiceStates services = ServiceStates.NONE;
        String rawStatus = null;

        if (!state.isStartedOkay()) {
            // The native log ring may restart its sequence with a new
            // daemon. Re-read from zero on the next start; mergeLogs()
            // de-duplicates against the retained presentation list.
            lastLogSequence = 0L;
        }

        if (state.isStartedOkay()) {
            try {
                services = new ServiceStates(I2PD_JNI.getHTTPProxyState(),
                        I2PD_JNI.getSOCKSProxyState(), I2PD_JNI.getBOBState(),
                        I2PD_JNI.getSAMState(), I2PD_JNI.getI2CPState());
            } catch (UnsatisfiedLinkError e) {
                errorText = mergeError(errorText, e);
            } catch (RuntimeException e) {
                errorText = mergeError(errorText, e);
            }

            if (statusSnapshotSupported) {
                try {
                    rawStatus = I2PD_JNI.getStatusSnapshot();
                } catch (UnsatisfiedLinkError e) {
                    // Older native builds do not export the method.
                    // Keep the service usable and avoid logging this
                    // every second.
                    statusSnapshotSupported = false;
                    Log.w(TAG, "status snapshot unavailable in native library", e);
                } catch (RuntimeException e) {
                    errorText = mergeError(errorText, e);
                }
            }
        }

        RouterSnapshot snapshot;
        long grace = local.getGracefulStopRemainingMillis();
        errorText = deferredRestoreErrorText(errorText);
        if (rawStatus == null || rawStatus.isEmpty()) {
            snapshot = RouterSnapshot.empty(state, errorText, local.getDaemonStartResult(), grace);
        } else {
            snapshot = RouterStatusParser.parseStatus(
                    rawStatus, state, services, grace, errorText, local.getDaemonStartResult());
        }
        snapshot = snapshot.withDataDir(local.getDataDirStatus(), local.getDataDirPath());

        List<LogEntry> logs = lastLogs;
        boolean logsChanged = false;
        if (state.isStartedOkay() && recentLogsSupported) {
            try {
                String rawLogs = I2PD_JNI.getRecentLogs(lastLogSequence, LOG_FETCH_LIMIT);
                List<LogEntry> parsed = RouterStatusParser.parseLogs(rawLogs, lastLogSequence);
                if (!parsed.isEmpty()) {
                    logs = mergeLogs(parsed);
                    logsChanged = true;
                }
            } catch (UnsatisfiedLinkError e) {
                recentLogsSupported = false;
                Log.w(TAG, "recent logs unavailable in native library", e);
            } catch (RuntimeException e) {
                Log.w(TAG, "unable to read recent logs", e);
            }
        }

        return new PollResult(snapshot, logs, logsChanged, epoch);
    }

    private List<LogEntry> mergeLogs(List<LogEntry> parsed) {
        List<LogEntry> current = new ArrayList<>(lastLogs);
        long maximum = current.isEmpty() ? 0L : current.get(current.size() - 1).sequence();

        if (!current.isEmpty() && parsed.get(0).sequence() < current.get(0).sequence()) {
            // The native ring restarted with lower sequence numbers.
            // Drop the old list instead of showing stale records
            // forever.
            current.clear();
            maximum = 0L;
        }

        for (LogEntry entry : parsed) {
            if (entry.sequence() > maximum) {
                current.add(entry);
                maximum = entry.sequence();
            }
        }

        if (current.size() > MAX_LOG_ENTRIES) {
            current = new ArrayList<>(
                    current.subList(current.size() - MAX_LOG_ENTRIES, current.size()));
        }
        lastLogSequence = maximum;
        return Collections.unmodifiableList(current);
    }

    private void applyPoll(PollResult result) {
        lastSnapshot = result.snapshot();
        if (result.logsChanged() && result.logsEpoch() == logsEpoch) {
            lastLogs = result.logs();
            publishLogs(result.logs());
        }
        for (Listener listener : listeners) {
            try {
                listener.onRouterSnapshot(result.snapshot());
            } catch (RuntimeException e) {
                Log.w(TAG, "listener snapshot callback failed", e);
            }
        }
        updateNotification();
    }

    private void publishLogs(List<LogEntry> logs) {
        if (destroyed) {
            return;
        }
        lastLogs = logs;
        for (Listener listener : listeners) {
            try {
                listener.onRouterLogs(logs);
            } catch (RuntimeException e) {
                Log.w(TAG, "listener log callback failed", e);
            }
        }
    }

    private RouterSnapshot localSnapshot() {
        DaemonWrapper local = daemon;
        if (local == null) {
            return RouterSnapshot.empty(
                    DaemonWrapper.State.uninitialized, deferredRestoreErrorText(""), "", 0L);
        }
        return RouterSnapshot.empty(local.getState(),
                deferredRestoreErrorText(describe(local.getLastThrowable())),
                local.getDaemonStartResult(), local.getGracefulStopRemainingMillis())
                .withDataDir(local.getDataDirStatus(), local.getDataDirPath());
    }

    private RouterSnapshot localSnapshotWithError(String errorText) {
        String merged = deferredRestoreErrorText(errorText);
        DaemonWrapper local = daemon;
        if (local == null) {
            return RouterSnapshot.empty(DaemonWrapper.State.uninitialized, merged, "", 0L);
        }
        return RouterSnapshot.empty(local.getState(), merged, local.getDaemonStartResult(),
                local.getGracefulStopRemainingMillis())
                .withDataDir(local.getDataDirStatus(), local.getDataDirPath());
    }

    // -----------------------------------------------------------------
    // Foreground notification
    // -----------------------------------------------------------------

    private boolean ensureForeground() {
        if (destroyed) {
            return false;
        }
        if (foregroundShown) {
            updateNotification();
            return true;
        }
        if (!ensureNotificationChannel()) {
            // A post to a missing channel is dropped, so the service
            // would run without its notification. Fail closed instead
            // of disabling the foreground service silently for the rest
            // of the process.
            Log.e(TAG, "notification channel unavailable; refusing to run the router");
            return false;
        }
        try {
            Notification notification = buildNotification();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                // specialUse is the only unrestricted long-running type
                // that fits a router. dataSync is capped at six hours
                // per day on Android 15 and cannot be started from
                // BOOT_COMPLETED.
                startForeground(NOTIFICATION_ID, notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
            } else {
                // The Android 10 floor guarantees the typed dataSync
                // overload.
                startForeground(NOTIFICATION_ID, notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
            }
            foregroundShown = true;
            lastNotificationState = daemon.getState();
            lastNotificationLocale = notificationLocale();
            return true;
        } catch (RuntimeException e) {
            // Includes ForegroundServiceStartNotAllowedException on
            // newer Android releases. The caller decides whether to
            // stop the service; the daemon must not run without its
            // notification.
            Log.e(TAG, "unable to enter the foreground", e);
            return false;
        }
    }

    /*
     * Create the notification channel when it is missing and verify it
     * exists. The create is retried exactly once here rather than being
     * swallowed at service creation, where a transient failure would
     * leave the foreground service permanently unavailable.
     */
    private boolean ensureNotificationChannel() {
        if (notificationManager == null) {
            Log.e(TAG, "notification manager unavailable");
            return false;
        }
        if (notificationManager.getNotificationChannel(CHANNEL_ID) != null) {
            return true;
        }
        createNotificationChannel();
        return notificationManager.getNotificationChannel(CHANNEL_ID) != null;
    }

    private void updateNotification() {
        if (!foregroundShown || destroyed || notificationManager == null) {
            return;
        }
        DaemonWrapper local = daemon;
        DaemonWrapper.State state =
                local == null ? DaemonWrapper.State.uninitialized : local.getState();
        if (state == lastNotificationState && lastNotificationLocale.equals(notificationLocale())) {
            return;
        }
        publishNotification();
    }

    /*
     * Republish the foreground notification unconditionally. Used when
     * the daemon state did not change (task removal) but the
     * notification must be kept current; the call is bounded and never
     * touches the run state.
     */
    private void publishNotification() {
        if (!foregroundShown || destroyed || notificationManager == null) {
            return;
        }
        try {
            if (!lastNotificationLocale.equals(notificationLocale())) {
                // Refresh the existing channel's localized name without
                // replacing the user's importance settings.
                createNotificationChannel();
            }
            notificationManager.notify(NOTIFICATION_ID, buildNotification());
            DaemonWrapper local = daemon;
            lastNotificationState =
                    local == null ? DaemonWrapper.State.uninitialized : local.getState();
            lastNotificationLocale = notificationLocale();
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to publish router notification", e);
        }
    }

    private Notification buildNotification() {
        // On API 29-32, a Service context does not inherit Activity
        // locales. Resolve them through the supported AndroidX adapter.
        Context localized = ContextCompat.getContextForLanguage(this);
        DaemonWrapper local = daemon;
        DaemonWrapper.State state =
                local == null ? DaemonWrapper.State.uninitialized : local.getState();
        CharSequence text = localized.getText(state.getStatusStringResourceId());

        NotificationCompat.Builder builder =
                new NotificationCompat.Builder(this, CHANNEL_ID)
                        .setOngoing(true)
                        .setSmallIcon(R.drawable.ic_logo_monochrome)
                        .setPriority(NotificationCompat.PRIORITY_DEFAULT)
                        .setCategory(NotificationCompat.CATEGORY_SERVICE)
                        .setForegroundServiceBehavior(
                                NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
                        .setOnlyAlertOnce(true)
                        .setVisibility(NotificationCompat.VISIBILITY_PRIVATE)
                        .setShowWhen(false)
                        .setTicker(text)
                        .setContentTitle(localized.getText(R.string.app_name))
                        .setContentText(text)
                        .addAction(R.drawable.ic_stop, localized.getText(R.string.action_stop),
                                PendingIntent.getService(this, 1,
                                        new Intent(this, RouterService.class)
                                                .setAction(ACTION_STOP),
                                        FLAG_IMMUTABLE | FLAG_UPDATE_CURRENT));
        // One drain action, never both: a running router offers
        // Graceful stop, an already-draining one offers Cancel. Keeping
        // the stale label would let the notification promise an action
        // the drain state rejects.
        boolean draining = state == DaemonWrapper.State.gracefulShutdownInProgress;
        builder.addAction(R.drawable.ic_graceful,
                localized.getText(draining ? R.string.action_cancel_graceful_stop
                                           : R.string.action_graceful_stop),
                PendingIntent.getService(this, draining ? 3 : 2,
                        new Intent(this, RouterService.class)
                                .setAction(draining ? ACTION_CANCEL_GRACEFUL_STOP
                                                    : ACTION_GRACEFUL_STOP),
                        FLAG_IMMUTABLE | FLAG_UPDATE_CURRENT));

        Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (launch != null) {
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            PendingIntent contentIntent = PendingIntent.getActivity(
                    this, 0, launch, FLAG_IMMUTABLE | FLAG_UPDATE_CURRENT);
            builder.setContentIntent(contentIntent);
        }
        return builder.build();
    }

    private String notificationLocale() {
        return ContextCompat.getContextForLanguage(this)
                .getResources()
                .getConfiguration()
                .getLocales()
                .toLanguageTags();
    }

    private void createNotificationChannel() {
        if (notificationManager == null) {
            return;
        }
        try {
            Context localized = ContextCompat.getContextForLanguage(this);
            NotificationChannel channel = new NotificationChannel(CHANNEL_ID,
                    localized.getText(R.string.notification_channel_name),
                    NotificationManager.IMPORTANCE_LOW);
            channel.setDescription(localized.getString(R.string.notification_channel_description));
            channel.setLockscreenVisibility(Notification.VISIBILITY_PRIVATE);
            channel.setShowBadge(false);
            notificationManager.createNotificationChannel(channel);
        } catch (RuntimeException e) {
            // ensureNotificationChannel() verifies the result and fails
            // the foreground transition closed, so this is diagnostic
            // only.
            Log.e(TAG, "unable to create notification channel", e);
        }
    }

    private void stopForegroundCompat() {
        if (!foregroundShown) {
            return;
        }
        foregroundShown = false;
        lastNotificationState = null;
        lastNotificationLocale = "";
        if (notificationManager != null) {
            notificationManager.cancel(NOTIFICATION_ID);
        }
        try {
            stopForeground(STOP_FOREGROUND_REMOVE);
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to leave the foreground", e);
        }
    }

    // -----------------------------------------------------------------
    // Lifecycle helpers
    // -----------------------------------------------------------------

    /*
     * One outstanding torrent operation bounds both the queue and JNI
     * work.
     */
    public void torrentCommand(String request, java.util.function.Consumer<String> callback) {
        if (request == null || request.length() > 4096
                || !torrentInFlight.compareAndSet(false, true)) {
            mainHandler.post(() -> callback.accept("I2PDTUI/1 ERR 4 12\ncontrol busy"));
            return;
        }
        Executor executor = worker;
        try {
            if (executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                String response;
                try {
                    response = I2PD_JNI.torrentCommand(
                            request.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (LinkageError | RuntimeException error) {
                    response = "I2PDTUI/1 ERR 6 14\ncontrol failed";
                } finally {
                    torrentInFlight.set(false);
                }
                String result = response;
                mainHandler.post(() -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            torrentInFlight.set(false);
            mainHandler.post(() -> callback.accept("I2PDTUI/1 ERR 6 14\nrouter stopped"));
        }
    }

    /* Bounded address-book rows on the control worker. */
    public void readAddressBook(java.util.function.Consumer<String> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                String result = "";
                try {
                    DaemonWrapper local = daemon;
                    result = local == null ? "" : local.getAddressBook();
                } catch (RuntimeException | LinkageError error) {
                    result = "";
                }
                String response = result;
                mainHandler.post(() -> callback.accept(response));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(""));
        }
    }

    /** Forward a bounded address decision or network request. */
    public void addressReview(String request, java.util.function.Consumer<String> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                String result = "";
                try {
                    DaemonWrapper local = daemon;
                    result = local == null ? "" : local.addressReview(request);
                } catch (RuntimeException | LinkageError error) {
                    result = "";
                }
                String response = result;
                mainHandler.post(() -> callback.accept(response));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(""));
        }
    }

    /* Read deleted-host patterns on the control worker. */
    public void readBlockedAddresses(java.util.function.Consumer<String> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                String result = "";
                try {
                    DaemonWrapper local = daemon;
                    result = local == null ? "" : local.getBlockedAddresses();
                } catch (RuntimeException | LinkageError error) {
                    result = "";
                }
                String response = result;
                mainHandler.post(() -> callback.accept(response));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(""));
        }
    }

    /*
     * Block a validated subscription name or wildcard on the control
     * worker.
     */
    public void blockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                boolean result = false;
                try {
                    DaemonWrapper local = daemon;
                    result = local != null && local.blockAddress(name);
                } catch (RuntimeException | LinkageError error) {
                    result = false;
                }
                boolean blocked = result;
                mainHandler.post(() -> callback.accept(blocked));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(false));
        }
    }

    /* Remove one exact deleted-host pattern on the control worker. */
    public void unblockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                boolean result = false;
                try {
                    DaemonWrapper local = daemon;
                    result = local != null && local.unblockAddress(name);
                } catch (RuntimeException | LinkageError error) {
                    result = false;
                }
                boolean unblocked = result;
                mainHandler.post(() -> callback.accept(unblocked));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(false));
        }
    }

    /* Remove one validated address-book name on the control worker. */
    public void removeAddress(String name, java.util.function.Consumer<Boolean> callback) {
        Executor executor = worker;
        try {
            if (destroyed || executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                boolean result = false;
                try {
                    DaemonWrapper local = daemon;
                    result = local != null && local.removeAddress(name);
                } catch (RuntimeException | LinkageError error) {
                    result = false;
                }
                boolean removed = result;
                mainHandler.post(() -> callback.accept(removed));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.post(() -> callback.accept(false));
        }
    }

    /*
     * Persist or release a SAF payload tree off the main thread. Both
     * operations commit the grant map to disk and may talk to the
     * provider, so they must never run in an Activity or picker
     * callback. The SAF worker owns the authority; the callback is
     * delivered on the main thread and may be invoked after the calling
     * view is destroyed.
     */
    public void selectPayloadTree(TorrentControl.PayloadTarget target, android.net.Uri tree,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<Boolean> callback) {
        // A picker can outlive a session or ID. Resolve the original
        // row again before taking any provider permission. The grant
        // always uses the original key, even if the list changes later.
        runSafGrantOperation(() -> {
            if (!torrentInFlight.compareAndSet(false, true))
                return false;
            try {
                return changePayloadMapping(ticket -> {
                    if (!target.confirm(() -> !destroyed && !revoked.getAsBoolean(),
                                I2PD_JNI::torrentCommand)
                            || !I2PD_JNI.prepareSafMappingChange(ticket, target.tunnel(),
                                    Integer.parseInt(target.id()), target.revision())
                            || destroyed || revoked.getAsBoolean())
                        return false;
                    return TorrentSafStorage.select(
                            getApplicationContext(), target.name(), target.hash(), tree,
                            () -> !destroyed && !revoked.getAsBoolean());
                });
            } catch (LinkageError unavailable) {
                return false;
            } finally {
                // Keep the command slot until the provider and the grant
                // writer have finished, even after the picker is gone.
                torrentInFlight.set(false);
            }
        }, callback);
    }

    // The disk worker owns implicit grant retirement after removal.
    // Explicit mapping edits must exclude all sources of removal,
    // including the RPC listener and a command with a lost reply.
    private boolean changePayloadMapping(java.util.function.LongPredicate operation) {
        return TorrentControl.changeMapping(I2PD_JNI::beginSafMappingChange,
                ticket -> !destroyed && operation.test(ticket), I2PD_JNI::endSafMappingChange);
    }

    /* Explicitly release one persisted mapping, keeping the files. */
    public void detachPayload(
            String tunnel, String hash, java.util.function.Consumer<Boolean> callback) {
        runSafGrantOperation(() -> {
            try {
                return changePayloadMapping(
                        ticket -> TorrentSafStorage.detach(getApplicationContext(), tunnel, hash));
            } catch (LinkageError unavailable) {
                return false;
            }
        }, callback);
    }

    /**
     * Read one torrent's bounded payload-storage diagnostic on the SAF
     * worker.
     *
     * <p>{@link TorrentSafStorage#status} reads the persisted grant map
     * and asks the system for live URI permissions. It may re-arm a
     * bounded broker bind, so it must never run on the main thread. The
     * callback runs on the main thread, receives a closed diagnostic
     * token (never a URI, document name or account identifier) and is
     * dropped once this owner is destroyed.</p>
     */
    public void readTorrentStorageStatus(
            String tunnel, String hash, java.util.function.Consumer<String> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        if (callback == null) {
            return;
        }
        if (destroyed || tunnel == null || tunnel.isEmpty() || hash == null
                || !hash.matches("[0-9a-fA-F]{40}")) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(""));
            return;
        }
        try {
            safWorker.execute(() -> {
                String status = "";
                try {
                    status = TorrentSafStorage.status(tunnel, hash);
                } catch (RuntimeException error) {
                    status = "";
                }
                String result = status;
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(""));
        }
    }

    /*
     * Commit one grant mutation on the bounded SAF lane.
     *
     * <p>Queue rejection and provider failure complete with false while
     * this service owner remains current. Owner retirement suppresses
     * every delivery, including queued main-handler callbacks.</p>
     */
    private void runSafGrantOperation(java.util.concurrent.Callable<Boolean> operation,
            java.util.function.Consumer<Boolean> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        if (destroyed || callback == null) {
            if (callback != null) {
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(false));
            }
            return;
        }
        try {
            safWorker.execute(() -> {
                boolean result = false;
                try {
                    result = Boolean.TRUE.equals(operation.call());
                } catch (Exception ignored) {
                    // A provider or preference failure is a typed false
                    // result.
                }
                boolean accepted = result;
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(accepted));
            });
        } catch (RejectedExecutionException error) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(false));
        }
    }

    /*
     * Import bounded metainfo from a user-granted content URI on the
     * SAF worker. JNI receives the bytes, never the provider path. The
     * deadline requests cancellation; it cannot force a blocked
     * provider stream to return. The response is posted to the main
     * handler.
     */
    public void importTorrent(int tunnel, android.net.Uri document,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        importDocument(tunnel, document, false, revoked, callback);
    }

    // One SAF job shares import admission. No temporary tree grant
    // becomes a durable payload capability.
    void readInbox(TorrentSafStorage.Inbox owner, String action,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        if (destroyed || revoked.getAsBoolean() || !torrentInFlight.compareAndSet(false, true)) {
            callback.accept("");
            return;
        }
        long epoch = ownerEpoch;
        long deadline = android.os.SystemClock.elapsedRealtime() + 30_000L;
        java.util.function.BooleanSupplier stale = ()
                -> destroyed || !ServiceOwnerEpoch.isCurrent(epoch) || revoked.getAsBoolean()
                || android.os.SystemClock.elapsedRealtime() >= deadline;
        Runnable cancel = owner::close;
        cancelTorrentImport = cancel;
        try {
            if (!mainHandler.postDelayed(cancel, 30_000L))
                throw new RejectedExecutionException();
            safWorker.execute(() -> {
                String output = "";
                try {
                    if (!stale.getAsBoolean())
                        output = action.startsWith("content://")
                                ? owner.scan(action, stale)
                                : owner.approve(Integer.parseInt(action), stale);
                } catch (RuntimeException | LinkageError failure) {
                    // Provider diagnostics may contain document identifiers.
                } finally {
                    mainHandler.removeCallbacks(cancel);
                    cancelTorrentImport = null;
                    torrentInFlight.set(false);
                }
                String result = stale.getAsBoolean() ? "" : output;
                TorrentSafCallbackPublisher.post(
                        epoch, command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException failed) {
            mainHandler.removeCallbacks(cancel);
            cancelTorrentImport = null;
            torrentInFlight.set(false);
            callback.accept("");
        }
    }

    void leaseAccess(String ticket, java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        var local = daemon;
        long epoch = local == null ? -1 : local.leaseEpoch();
        runOnWorker(() -> {
            String result = epoch < 0 || revoked.getAsBoolean() ? "failed"
                                                                : local.leaseAccess(epoch, ticket);
            mainHandler.post(() -> callback.accept(result));
        }, () -> callback.accept("failed"));
    }

    /**
     * The main lane admits one temporary grant. No durable URI lease
     * is acquired. Only the SAF worker reads or closes the descriptor.
     */
    void importLease(android.net.Uri source, java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        var local = daemon;
        long epoch = local == null ? -1 : local.leaseEpoch();
        if (epoch < 0 || destroyed || cancelLeaseImport != null || revoked.getAsBoolean()
                || source == null || !"content".equals(source.getScheme())) {
            callback.accept("failed");
            return;
        }
        long owner = ownerEpoch;
        long deadline = android.os.SystemClock.elapsedRealtime() + 20_000L;
        var signal = new android.os.CancellationSignal();
        var permit = new LeaseDocument.Permit();
        Runnable cancel = () -> {
            if (permit.cancel())
                signal.cancel();
        };
        java.util.function.BooleanSupplier stale = ()
                -> destroyed || signal.isCanceled()
                || android.os.SystemClock.elapsedRealtime() >= deadline
                || !ServiceOwnerEpoch.isCurrent(owner) || revoked.getAsBoolean();
        if (!mainHandler.postDelayed(cancel, 20_000L)) {
            callback.accept("failed");
            return;
        }
        cancelLeaseImport = cancel;
        try {
            safWorker.execute(() -> {
                String outcome;
                try {
                    if (stale.getAsBoolean() || !permit.open())
                        throw new java.io.IOException();
                    try (var fd = getContentResolver().openFileDescriptor(source, "r", signal)) {
                        if (fd == null || stale.getAsBoolean())
                            throw new java.io.IOException();
                        var stat = android.system.Os.fstat(fd.getFileDescriptor());
                        if (!android.system.OsConstants.S_ISREG(stat.st_mode) || stat.st_size <= 0
                                || stat.st_size > LeaseDocument.LIMIT)
                            throw new java.io.IOException();
                        try (var input = new android.os.ParcelFileDescriptor.AutoCloseInputStream(
                                     fd)) {
                            outcome = LeaseDocument.consume(input, stale,
                                    (bytes, length)
                                            -> length == stat.st_size && !stale.getAsBoolean()
                                            ? local.importLease(epoch, bytes, length, permit, stale)
                                            : "failed");
                        }
                    }
                } catch (Exception | LinkageError failure) {
                    // Provider diagnostics can contain the document URI.
                    outcome = "failed";
                } finally {
                    permit.cancel();
                    mainHandler.removeCallbacks(cancel);
                    cancelLeaseImport = null;
                }
                String result = outcome;
                TorrentSafCallbackPublisher.post(
                        owner, command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException rejected) {
            permit.cancel();
            mainHandler.removeCallbacks(cancel);
            cancelLeaseImport = null;
            callback.accept("failed");
        }
    }

    /**
     * Admit one temporary document grant on the main lane. Transfer
     * only on the SAF worker. The session, service and time limit
     * must all still authorize each JNI call and provider write.
     */
    void hostsDocument(android.net.Uri document, String session, String ticket, int bytes,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        var local = daemon;
        if (local == null || destroyed || cancelHostsDocument != null || revoked.getAsBoolean()
                || !"content".equals(document.getScheme()) || bytes < 0
                || bytes > HostsTransfer.MAX_EXPORT) {
            callback.accept("");
            return;
        }
        long owner = ownerEpoch;
        long deadline = android.os.SystemClock.elapsedRealtime() + 20_000L;
        var signal = new android.os.CancellationSignal();
        Runnable cancel = signal::cancel;
        java.util.function.BooleanSupplier stale = ()
                -> destroyed || signal.isCanceled()
                || android.os.SystemClock.elapsedRealtime() >= deadline
                || !ServiceOwnerEpoch.isCurrent(owner) || revoked.getAsBoolean();
        if (!mainHandler.postDelayed(cancel, 20_000L)) {
            callback.accept("");
            return;
        }
        cancelHostsDocument = cancel;
        try {
            safWorker.execute(() -> {
                String outcome;
                try {
                    java.util.function.Function<String, String> send =
                            line -> stale.getAsBoolean() ? "" : local.addressReview(session + line);
                    if (stale.getAsBoolean())
                        throw new java.io.IOException();
                    boolean save = !ticket.isEmpty();
                    byte[] data = save ? HostsTransfer.download(ticket, bytes, send) : null;
                    try (var fd = getContentResolver().openFileDescriptor(
                                 document, save ? "rw" : "r", signal)) {
                        if (fd == null || stale.getAsBoolean())
                            throw new java.io.IOException();
                        var stat = android.system.Os.fstat(fd.getFileDescriptor());
                        if (!android.system.OsConstants.S_ISREG(stat.st_mode))
                            throw new java.io.IOException();
                        if (save) {
                            if (stat.st_size != 0 || stale.getAsBoolean())
                                throw new java.io.IOException();
                            try (var output = new android.os.ParcelFileDescriptor
                                            .AutoCloseOutputStream(fd)) {
                                output.write(data);
                                output.flush();
                                if (fd.getStatSize() != bytes)
                                    throw new java.io.IOException();
                            }
                            outcome = "ok";
                        } else {
                            if (stat.st_size <= 0 || stat.st_size > HostsTransfer.LIMIT)
                                throw new java.io.IOException();
                            try (var input = new android.os.ParcelFileDescriptor
                                            .AutoCloseInputStream(fd)) {
                                outcome = HostsTransfer.upload(input, (int) stat.st_size, send);
                            }
                        }
                    } finally {
                        if (data != null)
                            java.util.Arrays.fill(data, (byte) 0);
                    }
                } catch (Exception | LinkageError error) {
                    outcome = "";
                } finally {
                    mainHandler.removeCallbacks(cancel);
                    cancelHostsDocument = null;
                }
                String result = stale.getAsBoolean() ? "" : outcome;
                TorrentSafCallbackPublisher.post(
                        owner, command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.removeCallbacks(cancel);
            cancelHostsDocument = null;
            callback.accept("");
        }
    }

    /** The caller supplies session revocation, never a storage path. */
    void importReseed(android.net.Uri source, java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        importDocument(0, source, true, revoked, token -> {
            if (token == null || token.isEmpty())
                callback.accept("unknown");
            else if (token.startsWith("I2PDTUI/"))
                callback.accept(token.startsWith("I2PDTUI/1 ERR 4 ") ? "invalid" : "unknown");
            else
                callback.accept(token);
        });
    }

    private void importDocument(int tunnel, android.net.Uri document, boolean reseed,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<String> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        var cancellation = new android.os.CancellationSignal();
        final RuntimeAdminPolicy.ReseedRead read;
        try {
            read = new RuntimeAdminPolicy.ReseedRead(cancellation::cancel);
        } catch (RuntimeException unavailable) {
            mainHandler.post(() -> callback.accept("I2PDTUI/1 ERR 4 13\nimport failed"));
            return;
        }
        if (destroyed || tunnel < 0 || document == null || !"content".equals(document.getScheme())
                || !torrentInFlight.compareAndSet(false, true)) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command
                    -> mainHandler.post(command),
                    () -> callback.accept("I2PDTUI/1 ERR 4 15\ninvalid request"));
            return;
        }
        signedRead = reseed ? read : null;
        // The worker owns the descriptor through try-with-resources.
        // The canceller must never close a descriptor another thread is
        // reading: the released fd number can be reused and return
        // unrelated bytes.
        Runnable cancel = () -> read.cancel(read.pending());
        cancelTorrentImport = cancel;
        mainHandler.postDelayed(cancel, 20_000L);
        // Import reads a provider and must not occupy the serialized
        // daemon control lane used by start/stop/reseed. The SAF worker
        // is the dedicated document lane; JNI still takes its own
        // native-call guard.
        Executor executor = safWorker != null ? safWorker : worker;
        try {
            if (executor == null)
                throw new RejectedExecutionException();
            executor.execute(() -> {
                String response;
                boolean dispatched = false;
                byte[] metadata = null;
                TorrentSafGrantLeases.Token grantLease = null;
                try {
                    if (destroyed || revoked.getAsBoolean() || cancellation.isCanceled()
                            || !ServiceOwnerEpoch.isCurrent(requestOwnerEpoch))
                        throw new java.io.IOException("Service stopped");
                    android.content.ContentResolver resolver = getContentResolver();
                    grantLease = TorrentSafStorage.acquireTransientGrant(getApplicationContext(),
                            document, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    if (grantLease == null || revoked.getAsBoolean() || cancellation.isCanceled())
                        throw new java.io.IOException("Document grant unavailable");
                    try (android.content.res.AssetFileDescriptor opened =
                                    resolver.openAssetFileDescriptor(document, "r", cancellation)) {
                        if (opened == null)
                            throw new java.io.IOException("Document unavailable");
                        cancellation.throwIfCanceled();
                        if (opened.getLength() > TorrentControl.MAX_IMPORT_BYTES) {
                            throw new java.io.IOException("Torrent too large");
                        }
                        try (java.io.InputStream input = opened.createInputStream()) {
                            metadata = TorrentDocumentReader.read(input,
                                    () -> cancellation.isCanceled() || revoked.getAsBoolean());
                        }
                    }
                    // Closing a provider may throw. Finish that work before
                    // racing cancellation for the one native submission.
                    cancellation.throwIfCanceled();
                    if (destroyed || revoked.getAsBoolean()
                            || !ServiceOwnerEpoch.isCurrent(requestOwnerEpoch) || !read.handoff())
                        throw new java.io.IOException();
                    dispatched = true;
                    response = reseed ? I2PD_JNI.importReseed(metadata)
                                      : I2PD_JNI.importTorrent(tunnel, metadata);
                } catch (Throwable error) {
                    // Provider exception text may contain document
                    // names and credentials; do not log or propagate it
                    // to peers/UI.
                    response = dispatched ? "I2PDTUI/1 ERR 6 13\nimport failed"
                                          : "I2PDTUI/1 ERR 4 13\nimport failed";
                } finally {
                    if (metadata != null)
                        java.util.Arrays.fill(metadata, (byte) 0);
                    read.handoff();
                    signedRead = null;
                    mainHandler.removeCallbacks(cancel);
                    cancelTorrentImport = null;
                    TorrentSafStorage.releaseTemporaryGrant(grantLease);
                    torrentInFlight.set(false);
                }
                String result = response;
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            read.handoff();
            signedRead = null;
            mainHandler.removeCallbacks(cancel);
            cancelTorrentImport = null;
            torrentInFlight.set(false);
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command
                    -> mainHandler.post(command),
                    () -> callback.accept("I2PDTUI/1 ERR 6 14\nrouter stopped"));
        }
    }

    /**
     * Hash a selected SAF source and produce metadata on the SAF
     * worker.
     *
     * <p>The final byte array is posted to the main handler, as is byte
     * progress when the caller supplies a consumer. Null denotes
     * failure.</p>
     *
     * <p>The 30-minute deadline requests cancellation. A provider that
     * ignores cancellation cannot be forced to return.</p>
     *
     * <p>The result is metadata only and does not establish payload
     * seeding authority.</p>
     *
     * The progress consumer is optional. Optional creation metadata and
     * BEP 19 web seeds are decoded from the closed CREATE argument
     * envelope before provider work starts; invalid input fails without
     * retaining the source.
     *
     * @return operation-specific cancellation or null when busy
     */
    Runnable createSafTorrent(android.net.Uri source, boolean tree, int pieceLength,
            String[] trackers, boolean privateTorrent, java.util.function.LongConsumer progress,
            java.util.function.Consumer<byte[]> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        final TorrentControl.SafCreation options;
        try {
            options = TorrentControl.decodeSafCreationArguments(trackers);
        } catch (IllegalArgumentException error) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(null));
            return null;
        }
        return createSafTorrent(source, tree, pieceLength, options.trackerTiers(), privateTorrent,
                options.comment(), options.createdBy(), options.webSeeds(), progress, callback);
    }

    /*
     * Compatibility entry point for decoded flat trackers. Legacy
     * one-tracker-per-tier meaning is preserved; new callers pass tiers.
     * Callers pass validated UTF-8 metadata and BEP 19 seeds;
     * TorrentSafCreator and JNI recheck both before provider work.
     */
    Runnable createSafTorrent(android.net.Uri source, boolean tree, int pieceLength,
            String[] trackers, boolean privateTorrent, String comment, String createdBy,
            String[] webSeeds, java.util.function.LongConsumer progress,
            java.util.function.Consumer<byte[]> callback) {
        java.util.List<java.util.List<String>> tiers;
        try {
            tiers = TorrentControl.legacyTrackerTiers(trackers);
        } catch (IllegalArgumentException invalid) {
            TorrentSafCallbackPublisher.post(
                    ownerEpoch, command -> mainHandler.post(command), () -> callback.accept(null));
            return null;
        }
        return createSafTorrent(source, tree, pieceLength, tiers, privateTorrent, comment,
                createdBy, webSeeds, progress, callback);
    }

    /*
     * SAF creation runs as a broker job. The router SAF worker only
     * holds the temporary grant lease, polls bounded status/chunks and
     * publishes epoch-fenced progress/result callbacks; provider IO and
     * hashing never run here. Cancellation wakes the loop, which cancels
     * the broker job on its original binding without replay.
     */
    Runnable createSafTorrent(android.net.Uri source, boolean tree, int pieceLength,
            java.util.List<java.util.List<String>> trackerTiers, boolean privateTorrent,
            String comment, String createdBy, String[] webSeeds,
            java.util.function.LongConsumer progress,
            java.util.function.Consumer<byte[]> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        if (callback == null)
            return null;
        if (destroyed || source == null || !"content".equals(source.getScheme())
                || !torrentInFlight.compareAndSet(false, true)) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(null));
            return null;
        }
        try {
            TorrentSafCreator.validateCreation(
                    pieceLength, trackerTiers, privateTorrent, comment, createdBy, webSeeds);
        } catch (Exception invalid) {
            torrentInFlight.set(false);
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(null));
            return null;
        }
        // Progress is optional reporting, not a precondition for the
        // creation itself: a caller that does not want it must not turn
        // an otherwise valid request into a failure on the SAF worker.
        final java.util.function.LongConsumer sink = progress == null ? ignored -> {
        } : progress;
        final var owner = new TorrentSafStorage.Creation(
                () -> destroyed || !ServiceOwnerEpoch.isCurrent(requestOwnerEpoch));
        final Runnable cancel = owner::cancel;
        cancelTorrentImport = cancel;
        try {
            if (destroyed)
                throw new RejectedExecutionException();
            safWorker.execute(() -> {
                byte[] metadata = null;
                TorrentSafGrantLeases.Token grantLease = null;
                try {
                    grantLease = TorrentSafStorage.acquireTemporaryGrant(
                            getApplicationContext(), source, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    if (grantLease == null)
                        throw new java.io.IOException("Source grant unavailable");
                    metadata = TorrentSafStorage.createTorrent(source, tree, pieceLength,
                            privateTorrent, trackerTiers, comment, createdBy, webSeeds, value -> {
                                if (owner.canceled())
                                    return;
                                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                                        command -> mainHandler.post(command), () -> {
                                            if (!owner.canceled())
                                                sink.accept(value);
                                        });
                            }, owner);
                } catch (Throwable ignored) {
                    // Provider diagnostics may disclose document names
                    // or account identifiers.
                } finally {
                    TorrentSafStorage.releaseTemporaryGrant(grantLease);
                    if (cancelTorrentImport == cancel)
                        cancelTorrentImport = null;
                    torrentInFlight.set(false);
                }
                byte[] result = metadata;
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            owner.cancel();
            if (cancelTorrentImport == cancel)
                cancelTorrentImport = null;
            torrentInFlight.set(false);
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(null));
        }
        // Bind cancellation to this operation, never to the next
        // import or export admitted after worker completion.
        return cancel;
    }

    /*
     * Export bounded metainfo through the broker's one-shot document
     * grant. Completion is posted to the main handler. On failure the
     * broker is asked to truncate the incomplete export, then the
     * handle is closed; the user-selected document is not deleted and
     * cleanup can itself fail.
     */
    public void exportTorrent(android.net.Uri target, byte[] metadata,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<Boolean> callback) {
        exportDocument(target, metadata, false, revoked, callback);
    }

    /** Sample the cache only after acquiring a temporary grant. */
    void exportReseed(android.net.Uri target, java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<Boolean> callback) {
        exportDocument(target, null, true, revoked, callback);
    }

    private void exportDocument(android.net.Uri target, byte[] metadata, boolean reseed,
            java.util.function.BooleanSupplier revoked,
            java.util.function.Consumer<Boolean> callback) {
        final long requestOwnerEpoch = ownerEpoch;
        if (target == null || !"content".equals(target.getScheme()) || destroyed
                || (!reseed
                        && (metadata == null || metadata.length > TorrentControl.MAX_IMPORT_BYTES))
                || !torrentInFlight.compareAndSet(false, true)) {
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(false));
            return;
        }
        long deadline = android.os.SystemClock.elapsedRealtime() + 20_000L;
        var owner = new TorrentSafTransfer.Export(()
                                                          -> destroyed
                        || !ServiceOwnerEpoch.isCurrent(requestOwnerEpoch) || revoked.getAsBoolean()
                        || android.os.SystemClock.elapsedRealtime() >= deadline);
        Runnable cancel = owner::cancel;
        cancelTorrentImport = cancel;
        if (!mainHandler.postDelayed(cancel, 20_000L))
            owner.cancel();
        try {
            if (destroyed)
                throw new RejectedExecutionException();
            safWorker.execute(() -> {
                boolean success = false;
                TorrentSafGrantLeases.Token grantLease = null;
                try {
                    if (owner.canceled())
                        throw new java.io.IOException();
                    grantLease =
                            TorrentSafStorage.acquireTemporaryGrant(getApplicationContext(), target,
                                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                                            | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                    if (grantLease == null)
                        throw new java.io.IOException("Target grant unavailable");
                    if (owner.canceled())
                        throw new java.io.IOException();
                    byte[] bytes = reseed ? I2PD_JNI.exportReseed() : metadata;
                    if (reseed && (bytes == null || bytes.length < 22 || bytes.length > 63 * 1024))
                        throw new java.io.IOException();
                    success = !owner.canceled() && TorrentSafStorage.export(target, bytes, owner)
                            && !owner.canceled();
                } catch (Throwable ignored) {
                } finally {
                    TorrentSafStorage.releaseTemporaryGrant(grantLease);
                    mainHandler.removeCallbacks(cancel);
                    cancelTorrentImport = null;
                    torrentInFlight.set(false);
                }
                boolean result = success;
                TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                        command -> mainHandler.post(command), () -> callback.accept(result));
            });
        } catch (RejectedExecutionException error) {
            mainHandler.removeCallbacks(cancel);
            cancelTorrentImport = null;
            torrentInFlight.set(false);
            TorrentSafCallbackPublisher.post(requestOwnerEpoch,
                    command -> mainHandler.post(command), () -> callback.accept(false));
        }
    }

    private boolean enqueueControl(Runnable command) {
        Executor executor = worker;
        if (executor == null || destroyed || !ServiceOwnerEpoch.isCurrent(ownerEpoch)) {
            return false;
        }
        try {
            executor.execute(() -> {
                if (destroyed || !ServiceOwnerEpoch.isCurrent(ownerEpoch)) {
                    return;
                }
                try {
                    command.run();
                } catch (Throwable tr) {
                    Log.e(TAG, "router command failed", tr);
                } finally {
                    mainHandler.post(this::onControlFinished);
                }
            });
            return true;
        } catch (RejectedExecutionException e) {
            Log.w(TAG, "router command rejected after shutdown", e);
            return false;
        }
    }

    /*
     * Start the router on the worker with the SSDP multicast lock held.
     */
    private void startDaemonWithMulticast() {
        DaemonWrapper local = daemon;
        if (local == null) {
            return;
        }
        acquireMulticastLock();
        DaemonWrapper.State state = local.getState();
        if (state == DaemonWrapper.State.stopped || state == DaemonWrapper.State.startFailed) {
            // Use the wrapper's deferred-start ticket when the previous
            // start thread may still be unwinding a canceled start. A
            // plain startDaemon() would be ignored while that thread
            // finishes, leaving a persisted Running intent with no live
            // router.
            restart.cancel();
            try {
                local.restartDaemon(
                        worker, admission -> ServiceOwnerEpoch.runIfCurrent(ownerEpoch, () -> {
                            if (!destroyed) {
                                admission.run();
                            }
                        }), launched -> {
                            if (launched) {
                                acquireMulticastLock();
                            } else if (!destroyed) {
                                Log.w(TAG, "deferred router start did not launch");
                            }
                        });
            } catch (RuntimeException e) {
                releaseMulticastLock();
                throw e;
            }
            return;
        }
        try {
            local.startDaemon();
        } catch (RuntimeException e) {
            releaseMulticastLock();
            throw e;
        }
    }

    private synchronized void acquireMulticastLock() {
        if (destroyed || multicastLock != null) {
            return;
        }
        boolean upnpEnabled = true;
        try {
            upnpEnabled =
                    RouterConfigStore.get(getApplicationContext()).getBoolean("upnp.enabled", true);
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to read the UPnP setting; using the default", e);
        }
        if (!upnpEnabled) {
            return;
        }
        WifiManager wifiManager =
                (WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
        if (wifiManager == null) {
            return;
        }
        WifiManager.MulticastLock lock = wifiManager.createMulticastLock("openi2pd-upnp");
        lock.setReferenceCounted(false);
        try {
            lock.acquire();
            multicastLock = lock;
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to acquire the SSDP multicast lock", e);
        }
    }

    private synchronized void releaseMulticastLock() {
        WifiManager.MulticastLock lock = multicastLock;
        multicastLock = null;
        if (lock == null || !lock.isHeld()) {
            return;
        }
        try {
            lock.release();
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to release the SSDP multicast lock", e);
        }
    }

    private void onControlFinished() {
        if (destroyed) {
            return;
        }
        if (!listeners.isEmpty()) {
            pollNow();
        }
        stopIfIdle();
    }

    private void stopIfIdle() {
        if (destroyed) {
            return;
        }
        DaemonWrapper local = daemon;
        boolean stopped = local != null && local.getState() == DaemonWrapper.State.stopped;
        if (!readShouldRun() && stopped) {
            stopForegroundCompat();
            stopSelf();
        }
    }

    private void runOnMain(Runnable action) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            action.run();
        } else {
            mainHandler.post(action);
        }
    }

    private boolean readShouldRun() {
        return readRunState().shouldRun();
    }

    // -----------------------------------------------------------------
    // Persisted run state
    // -----------------------------------------------------------------

    private static long wallClockNow() {
        return System.currentTimeMillis();
    }

    private SharedPreferences runStatePreferences() {
        return getSharedPreferences(PREFERENCES, MODE_PRIVATE);
    }

    private static RouterRunState loadRunState(Context appContext) {
        return RouterRunState.load(
                appContext.getSharedPreferences(PREFERENCES, MODE_PRIVATE), wallClockNow());
    }

    /*
     * Persisted run intent with the graceful deadline sanitised against
     * now.
     */
    private RouterRunState readRunState() {
        return RouterRunState.load(runStatePreferences(), wallClockNow());
    }

    /*
     * Apply one durable run-state transition.
     *
     * <p>The read-modify-write is serialised so the generation truly
     * increases even when a main-thread command races a worker or timer
     * transition.</p>
     */
    private RouterRunState updateRunState(UnaryOperator<RouterRunState> transition) {
        synchronized (runStateLock) {
            RouterRunState previous = readRunState();
            RouterRunState next = transition.apply(previous);
            if (next.equals(previous)) {
                return previous;
            }
            SharedPreferences.Editor editor = runStatePreferences().edit();
            next.save(editor);
            editor.apply();
            return previous;
        }
    }

    private void persistStopped() {
        // Fence a restart already queued behind another control task,
        // before the asynchronous native stop itself reaches the FIFO.
        restart.cancel();
        restoreRetryPending = false;
        updateRunState(RouterRunState::stop);
    }

    /*
     * Persist the terminal stop only when the caller still follows the
     * latest durable generation. A stale worker or timer must never
     * overwrite a newer Running or Draining intent.
     */
    private boolean persistStoppedIfGeneration(long expectedGeneration) {
        boolean[] saved = {false};
        updateRunState(state -> {
            if (state.generation() != expectedGeneration) {
                return state;
            }
            restoreRetryPending = false;
            saved[0] = true;
            return state.stop();
        });
        return saved[0];
    }

    /*
     * Publish Draining only for the generation on which the command
     * was admitted. A concurrent cancel/start/stop leaves the durable
     * state untouched and lets its queued native command win.
     */
    private boolean persistDrainingIfGeneration(long expectedGeneration, long deadlineEpochMs) {
        boolean[] saved = {false};
        updateRunState(state -> {
            if (state.generation() != expectedGeneration) {
                return state;
            }
            saved[0] = true;
            return state.draining(deadlineEpochMs);
        });
        return saved[0];
    }

    /* Cancel the scheduled expiry and any pending drain resume. */
    private void clearGracefulDeadline() {
        mainHandler.removeCallbacks(gracefulStopExpired);
        pendingDrainResumeMillis = -1L;
    }

    // -----------------------------------------------------------------
    // Restore reconciliation
    // -----------------------------------------------------------------

    private enum RestoreAction {
        /* No router is wanted; never start the daemon. */
        STAY_STOPPED,
        /* A running router was interrupted; start it normally. */
        START_RUNNING,
        /*
         * A graceful drain is still inside its window; start and re-arm
         * it.
         */
        RESUME_DRAIN
    }

    private record RestorePlan(RestoreAction action, long remainingDrainMs) {}

    /*
     * Reconcile the persisted run state with a freshly created service
     * owner.
     *
     * <p>The only side effect is persisting the terminal stop for a
     * drain whose deadline passed while the process was gone: that
     * drain was already stopping, so the next owner must not restart
     * the router. The writer lock keeps the decision and that terminal
     * write atomic against a concurrent worker transition.</p>
     */
    private RestorePlan reconcilePersistedRunState() {
        synchronized (runStateLock) {
            long now = wallClockNow();
            SharedPreferences preferences = runStatePreferences();
            long storedDeadline = RouterRunState.persistedDeadline(preferences);
            RouterRunState persisted = RouterRunState.load(preferences, now);
            if (persisted.isDraining()
                    && !RouterRunState.isPlausibleDeadline(storedDeadline, now)) {
                Log.w(TAG, "persisted graceful-stop deadline was implausible; clamped or dropped");
            }
            if (persisted.phase() == RouterRunState.Phase.Stopped) {
                return new RestorePlan(RestoreAction.STAY_STOPPED, 0L);
            }
            if (persisted.isDrainExpired(now)) {
                persistStopped();
                clearGracefulDeadline();
                return new RestorePlan(RestoreAction.STAY_STOPPED, 0L);
            }
            if (persisted.isDraining()) {
                return new RestorePlan(RestoreAction.RESUME_DRAIN, persisted.remainingDrainMs(now));
            }
            return new RestorePlan(RestoreAction.START_RUNNING, 0L);
        }
    }

    /*
     * Continue a persisted drain after a process death.
     *
     * <p>The daemon and its in-memory deadline are gone, so the
     * remaining wall-clock delay is posted here as a backstop and
     * re-armed against the native wrapper once the asynchronous start
     * reports {@code startedOkay}. Re-arming earlier would see the
     * wrapper in "starting" and stop the router before it ever ran.</p>
     */
    private void startDrainRestore(long remainingMs) {
        long delayMs = Math.max(0L, Math.min(remainingMs, RouterRunState.MAX_DRAIN_WINDOW_MILLIS));
        pendingDrainResumeMillis = delayMs;
        scheduleGracefulStopExpired();
        enqueueControl(this::startDaemonWithMulticast);
    }

    /*
     * Publish and record a restore that could not start the daemon, and
     * leave a one-shot retry marker. The marker is consumed by the next
     * bind (or by the next successful foreground transition), which
     * retries exactly once, so the router is never left sticky with no
     * daemon and no signal.
     */
    private void markRestoreDeferred(String reason) {
        restoreRetryPending = true;
        Log.w(TAG, RESTORE_DEFERRED + ": " + reason);
        // Publish the distinct state immediately: a bound client must
        // not read a healthy snapshot for a router that does not exist.
        lastSnapshot = localSnapshot();
        if (!listeners.isEmpty()) {
            mainHandler.post(this::pollNow);
        }
    }

    /*
     * Consume the deferred-restore marker. The persisted phase decides
     * the action, exactly as in {@link #reconcilePersistedRunState()}:
     * a stopped router is never started and an expired drain only
     * persists its terminal stop when no newer intent superseded it.
     */
    private void retryDeferredRestore() {
        if (!restoreRetryPending || destroyed) {
            return;
        }
        restoreRetryPending = false;
        long now = wallClockNow();
        RouterRunState persisted = readRunState();
        if (persisted.phase() == RouterRunState.Phase.Stopped) {
            return;
        }
        if (persisted.isDrainExpired(now)) {
            if (persistStoppedIfGeneration(persisted.generation())) {
                clearGracefulDeadline();
            }
            return;
        }
        DaemonWrapper local = daemon;
        if (local == null || local.isStartedOkay()
                || local.getState() == DaemonWrapper.State.starting) {
            return;
        }
        if (!ensureForeground()) {
            Log.w(TAG, "deferred restore retry could not enter the foreground");
            return;
        }
        Log.i(TAG, "retrying the deferred router restore once");
        if (persisted.isDraining()) {
            startDrainRestore(persisted.remainingDrainMs(now));
        } else {
            enqueueControl(this::startDaemonWithMulticast);
        }
    }

    /*
     * Extra snapshot text while a deferred restore has not been retried
     * yet.
     */
    private String deferredRestoreErrorText(String existing) {
        return restoreRetryPending ? mergeErrorText(existing, RESTORE_DEFERRED_NOTE) : existing;
    }

    private static String mergeError(String existing, Throwable tr) {
        return mergeErrorText(existing, describe(tr));
    }

    private static String mergeErrorText(String existing, String extra) {
        if (extra == null || extra.isEmpty()) {
            return existing;
        }
        if (existing == null || existing.isEmpty()) {
            return extra;
        }
        if (existing.contains(extra)) {
            return existing;
        }
        String combined = existing + "\n" + extra;
        return DisplayText.bound(combined, MAX_ERROR_TEXT);
    }

    private static String describe(Throwable tr) {
        return RouterErrorText.describe(tr);
    }
}
