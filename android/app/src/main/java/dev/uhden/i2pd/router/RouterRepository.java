/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterRepository.
 *
 */

package dev.uhden.i2pd.router;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;

import androidx.lifecycle.LiveData;
import androidx.lifecycle.MutableLiveData;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * Presentation-facing bridge to {@link RouterService}.
 *
 * <p>The ViewModel owns the application-context binding across
 * Activity recreation. This repository exposes snapshots and logs
 * through LiveData. Closing it releases observation and the binding;
 * the started service owns the daemon lifecycle.</p>
 *
 * <p>Commands that must create/maintain the started foreground service
 * are delivered as explicit service intents. Observation and commands
 * directed to the bound service use a versioned AIDL session.</p>
 */
public final class RouterRepository implements RouterService.Listener {
    private static final String TAG = "RouterRepository";

    private final Context appContext;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final MutableLiveData<RouterSnapshot> snapshot = new MutableLiveData<>();
    private final MutableLiveData<List<LogEntry>> logs =
            new MutableLiveData<>(Collections.emptyList());
    private final MutableLiveData<Boolean> serviceConnected = new MutableLiveData<>(false);

    private volatile RouterControlClient service;
    private RouterControlClient opening;
    private java.util.function.Consumer<String> pendingSetup;
    private boolean retryPending;
    private int retries;
    private volatile List<LogEntry> allLogs = Collections.emptyList();
    private volatile String logFilterLevel;
    private boolean binding;
    private boolean bound;
    private boolean closed;
    /*
     * Listener registration follows UI visibility on the main thread.
     */
    private boolean uiVisible;
    private boolean listening;
    private RouterSnapshot lastSnapshot;

    private Binding connection;
    private final Runnable stable = () -> retries = 0;

    /** A retired registration cannot detach or open its successor. */
    private final class Binding implements ServiceConnection {
        final Runnable timeout = () -> {
            if (connection == this && service == null)
                bindingFailed();
        };

        void arm() {
            mainHandler.removeCallbacks(timeout);
            mainHandler.postDelayed(timeout, 10_000L);
        }

        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            if (closed || connection != this || (!binding && !bound))
                return;
            binding = false;
            bound = true;
            detachClient();
            if (closed || connection != this)
                return;
            arm();
            var client = new RouterControlClient(IRouterControl.Stub.asInterface(binder), () -> {
                if (connection == this)
                    bindingFailed();
            });
            opening = client;
            client.open(() -> {
                if (closed || connection != this || opening != client)
                    return;
                mainHandler.removeCallbacks(timeout);
                opening = null;
                service = client;
                // A crash loop must exhaust the same bounded budget.
                mainHandler.postDelayed(stable, 30_000L);
                var setup = pendingSetup;
                pendingSetup = null;
                if (setup != null)
                    client.readSetupState(setup);
                if (uiVisible && !listening) {
                    client.registerListener(RouterRepository.this);
                    listening = true;
                }
                serviceConnected.setValue(true);
            });
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            if (connection != this)
                return;
            // Keep the registration while Android restarts the
            // process, with a deadline if the callback never comes.
            arm();
            detachClient();
        }

        @Override
        public void onBindingDied(ComponentName name) {
            if (connection == this)
                bindingFailed();
        }

        @Override
        public void onNullBinding(ComponentName name) {
            if (connection == this)
                bindingFailed();
        }
    }

    private void releaseBinding() {
        Binding current = connection;
        connection = null;
        bound = false;
        binding = false;
        if (current == null)
            return;
        mainHandler.removeCallbacks(current.timeout);
        try {
            appContext.unbindService(current);
        } catch (RuntimeException ignored) {
            Log.i(TAG, "binding already released");
        }
    }

    private void detachClient() {
        mainHandler.removeCallbacks(stable);
        if (opening != null)
            opening.close();
        opening = null;
        if (service != null)
            service.close();
        service = null;
        listening = false;
        lastSnapshot = null;
        allLogs = Collections.emptyList();
        snapshot.setValue(null);
        logs.setValue(allLogs);
        serviceConnected.setValue(false);
    }

    private void completePendingSetup(String fallback) {
        var pending = pendingSetup;
        pendingSetup = null;
        if (pending != null)
            pending.accept(fallback);
    }

    private void bindingFailed() {
        if (closed || retryPending)
            return;
        retryPending = true;
        releaseBinding();
        detachClient();
        completePendingSetup("1");
        if (closed || retries >= 4) {
            retryPending = false;
            return;
        }
        mainHandler.postDelayed(() -> {
            retryPending = false;
            ensureBound();
        }, 250L << retries++);
    }

    public RouterRepository(Context context) {
        Context app = context.getApplicationContext();
        this.appContext = app == null ? context : app;
    }

    /*
     * Bind once; safe to call repeatedly and after a configuration
     * change.
     */
    public void bind() {
        runOnMain(this::ensureBound);
    }

    public LiveData<RouterSnapshot> getSnapshot() {
        return snapshot;
    }

    public LiveData<List<LogEntry>> getLogs() {
        return logs;
    }

    public LiveData<Boolean> getServiceConnected() {
        return serviceConnected;
    }

    /*
     * Keep the binding available for commands while the UI is hidden.
     * Removing the last listener stops periodic status and log polling.
     */
    public void setUiVisible(boolean visible) {
        runOnMain(() -> {
            if (closed || uiVisible == visible) {
                return;
            }
            uiVisible = visible;
            RouterControlClient local = service;
            if (local == null) {
                return;
            }
            if (visible && !listening) {
                local.registerListener(this);
                listening = true;
            } else if (!visible && listening) {
                local.unregisterListener(this);
                listening = false;
            }
        });
    }

    public void refresh() {
        RouterControlClient local = service;
        if (local != null) {
            local.refresh();
        } else {
            runOnMain(() -> {
                if (closed || opening != null || retryPending)
                    return;
                retries = 0;
                if (bound)
                    bindingFailed();
                else
                    ensureBound();
            });
        }
    }

    /*
     * Ask the router service whether it owns a persisted run record.
     * The answer is produced in the :router process; the UI never
     * opens router_state itself. Queue the query across an in-flight
     * bind and complete with the dashboard-safe "1" when the binding
     * fails or this repository closes.
     */
    public void readSetupState(java.util.function.Consumer<String> callback) {
        if (callback == null) {
            return;
        }
        runOnMain(() -> {
            if (closed) {
                callback.accept("1");
                return;
            }
            RouterControlClient local = service;
            if (local != null) {
                local.readSetupState(callback);
                return;
            }
            pendingSetup = callback;
            if (!bound && !binding && !retryPending) {
                ensureBound();
            }
        });
    }

    /**
     * Run one bounded torrent control request through the service.
     *
     * <p>{@code request} is the typed {@code I2PDTUI/1} line built by
     * {@link TorrentControl}; the service validates it and the native
     * side re-validates it again. The callback always runs on the main
     * thread and receives a protocol response, including the fixed
     * {@code I2PDTUI/1 ERR 6 14 router stopped} refusal when no service
     * is bound, so a caller never has to distinguish "no answer" from
     * failure.</p>
     */
    public void torrentCommand(String request, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("I2PDTUI/1 ERR 6 14\nrouter stopped"));
            return;
        }
        local.torrentCommand(request, callback);
    }

    public void readAddressBook(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readAddressBook(callback);
    }

    /** Forward a bounded address decision or network request. */
    public void addressReview(String request, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.addressReview(request, callback);
    }

    public void readBlockedAddresses(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readBlockedAddresses(callback);
    }

    public void blockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.blockAddress(name, callback);
    }

    public void unblockAddress(String name, java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.unblockAddress(name, callback);
    }

    public void removeAddress(String name, java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.removeAddress(name, callback);
    }

    public void createSafTorrent(android.net.Uri source, boolean tree, int pieceLength,
            String[] trackers, boolean privateTorrent, java.util.function.LongConsumer progress,
            java.util.function.Consumer<RouterControlClient.ExportTicket> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            callback.accept(null);
            return;
        }
        local.createSafTorrent(
                source, tree, pieceLength, trackers, privateTorrent, progress, callback);
    }
    public void cancelSafCreation() {
        RouterControlClient local = service;
        if (local != null)
            local.cancelSafCreation();
    }
    public void exportTorrent(android.net.Uri target, RouterControlClient.ExportTicket metadata,
            java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            callback.accept(false);
            return;
        }
        local.exportTorrent(target, metadata, callback);
    }

    /*
     * Import bounded metainfo from a user-granted {@code content} URI.
     * Only the bytes cross into the engine; a provider path and display
     * name are never trusted or converted, and the result is a typed
     * control response.
     */
    public void importTorrent(
            int tunnel, android.net.Uri document, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("I2PDTUI/1 ERR 6 14\nrouter stopped"));
            return;
        }
        local.importTorrent(tunnel, document, callback);
    }

    void torrentInbox(int tunnel, String selection, String action,
            java.util.function.Consumer<String> result) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> result.accept(""));
            return;
        }
        local.torrentInbox(tunnel, selection, action, result);
    }

    /*
     * Persist a selected SAF payload tree on the service's SAF worker.
     */
    public void selectPayloadTree(TorrentControl.PayloadTarget target, android.net.Uri tree,
            java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.selectPayloadTree(target, tree, callback);
    }

    /*
     * Release a persisted SAF payload grant on the service's SAF
     * worker.
     */
    public void detachPayload(
            String tunnel, String hash, java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.detachPayload(tunnel, hash, callback);
    }

    /*
     * Bounded payload-storage diagnostic for one torrent, produced on
     * the service's SAF worker. The callback runs on the main thread.
     */
    public void readTorrentStorageStatus(
            String tunnel, String hash, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readTorrentStorageStatus(tunnel, hash, callback);
    }

    /*
     * Start the router. Always goes through startForegroundService() so
     * the service is in the started (START_STICKY) state even if it is
     * currently only bound.
     */
    public void startRouter() {
        bind();
        sendCommand(RouterService.ACTION_START, true);
    }

    public void stopRouter() {
        sendCommand(RouterService.ACTION_STOP, false);
    }

    public void restartRouter() {
        bind();
        sendCommand(RouterService.ACTION_RESTART, true);
    }

    public void beginGracefulStop() {
        bind();
        sendCommand(RouterService.ACTION_GRACEFUL_STOP, true);
    }

    public void cancelGracefulStop() {
        sendCommand(RouterService.ACTION_CANCEL_GRACEFUL_STOP, false);
    }

    public void reloadTunnels() {
        sendCommand(RouterService.ACTION_RELOAD_TUNNELS, false);
    }

    /*
     * Submit one user-selected local reseed bundle. Only the content
     * URI crosses Binder; the service reads bounded bytes on its SAF
     * worker and queues the single-flight native job. The callback runs
     * on the main thread with a typed outcome; a missing binding is
     * reported as unavailable.
     */
    public void importReseed(android.net.Uri source, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.importReseed(source, callback);
    }

    /*
     * Export the bounded local reseed cache into one user-selected
     * document after consent. Only a content URI goes to the service;
     * the broker truncates and writes it in bounded chunks.
     */
    void exportReseed(android.net.Uri target, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("failed"));
            return;
        }
        local.exportReseed(target, callback);
    }

    void importLease(android.net.Uri source, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("failed"));
            return;
        }
        local.importLease(source, callback);
    }

    void leaseAccess(String ticket, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("failed"));
            return;
        }
        local.leaseAccess(ticket, callback);
    }

    public void requestReseed(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.requestReseed(callback);
    }

    public void setTransit(boolean enabled, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.setTransit(enabled, callback);
    }

    public void setBandwidth(String bandwidthClass, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.setBandwidth(bandwidthClass, callback);
    }

    public void setShareRatio(int percent, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.setShareRatio(percent, callback);
    }

    /*
     * Bounded reseed status record; empty when the router is not
     * running.
     */
    public void readReseedStatus(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readReseedStatus(callback);
    }

    /* Configured tunnel rows; empty when the router is not running. */
    public void readTunnelServices(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readTunnelServices(callback);
    }

    void tunnelAdmin(String action, String argument, int revision,
            java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.tunnelAdmin(action, argument, revision, callback);
    }

    public void tunnelCommand(
            String name, boolean start, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.tunnelCommand(name, start, callback);
    }

    public void addAddressChecked(String name, String destination, boolean replace,
            java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.addAddressChecked(name, destination, replace, callback);
    }

    public void readSubscriptions(java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(""));
            return;
        }
        local.readSubscriptions(callback);
    }

    public void subscriptionCommand(
            String url, boolean add, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.subscriptionCommand(url, add, callback);
    }

    public void banCommand(String hash, boolean ban, java.util.function.Consumer<String> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept("unavailable"));
            return;
        }
        local.banCommand(hash, ban, callback);
    }

    /*
     * Apply one runtime log level to the running logger. Persisting the
     * value is the caller's explicit, separate step.
     */
    public void applyRuntimeLogLevel(String level, java.util.function.Consumer<Boolean> callback) {
        RouterControlClient local = service;
        if (closed || local == null) {
            mainHandler.post(() -> callback.accept(false));
            return;
        }
        local.applyRuntimeLogLevel(level, callback);
    }

    /** The service checks its own durable state at dispatch time. */
    public void startOnFirstLaunchIfNeeded() {
        bind();
        sendCommand(RouterService.ACTION_FIRST_LAUNCH, false);
    }

    public void clearLogs() {
        RouterControlClient local = service;
        if (local != null) {
            local.clearLogs();
        }
    }

    /*
     * Optional presentation filter. {@code null} or "all" shows every
     * retained record; "debug", "info", "warn" and "error" apply a
     * minimum severity. The service always retains the full bounded
     * list.
     */
    public void setLogFilterLevel(String level) {
        String normalized = normalizeFilter(level);
        logFilterLevel = normalized;
        runOnMain(() -> logs.setValue(applyFilter(allLogs)));
    }

    /**
     * Release the service binding and stop observation. Idempotent and
     * main-thread safe; {@link RouterViewModel#onCleared()} calls it so
     * a finished UI never leaks a connection.
     */
    public void close() {
        runOnMain(() -> {
            if (closed) {
                return;
            }
            closed = true;
            releaseBinding();
            detachClient();
            completePendingSetup("1");
        });
    }

    // RouterService.Listener
    // -------------------------------------------------

    @Override
    public void onRouterSnapshot(RouterSnapshot value) {
        // RouterControlClient verifies the watch on the main thread.
        // A later postValue could resurrect an expired generation.
        if (Looper.myLooper() != Looper.getMainLooper() || closed || service == null
                || value == null || value.equals(lastSnapshot))
            return;
        lastSnapshot = value;
        snapshot.setValue(value);
    }

    @Override
    public void onRouterLogs(List<LogEntry> value) {
        if (Looper.myLooper() != Looper.getMainLooper() || closed || service == null)
            return;
        allLogs = value == null ? Collections.emptyList() : value;
        logs.setValue(applyFilter(allLogs));
    }

    // Internals
    // -------------------------------------------------------------

    private void ensureBound() {
        if (closed || bound || binding || retryPending) {
            return;
        }
        binding = true;
        Binding attempt = new Binding();
        connection = attempt;
        attempt.arm();
        try {
            Intent intent = new Intent(appContext, RouterService.class);
            if (!appContext.bindService(intent, attempt, Context.BIND_AUTO_CREATE)
                    && connection == attempt)
                bindingFailed();
        } catch (RuntimeException e) {
            Log.e(TAG, "unable to bind router service", e);
            if (connection == attempt)
                bindingFailed();
        }
    }

    private void sendCommand(String action, boolean foreground) {
        Intent intent = new Intent(appContext, RouterService.class).setAction(action);
        try {
            if (foreground) {
                androidx.core.content.ContextCompat.startForegroundService(appContext, intent);
            } else {
                appContext.startService(intent);
            }
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to deliver router command " + action, e);
        }
    }

    private List<LogEntry> applyFilter(List<LogEntry> source) {
        String filter = logFilterLevel;
        if (filter == null || source.isEmpty()) {
            return source;
        }
        int minimum = rank(filter);
        if (minimum <= 0) {
            return source;
        }
        List<LogEntry> filtered = new ArrayList<>(source.size());
        for (LogEntry entry : source) {
            if (rank(entry.level()) >= minimum) {
                filtered.add(entry);
            }
        }
        return Collections.unmodifiableList(filtered);
    }

    private static String normalizeFilter(String level) {
        if (level == null) {
            return null;
        }
        String lower = level.trim().toLowerCase(Locale.ROOT);
        return switch (lower) {
            case "", "all", "none" -> null;
            case "debug" -> "debug";
            case "info" -> "info";
            case "warn", "warning" -> "warn";
            case "error", "critical" -> "error";
            default -> null;
        };
    }

    private static int rank(String level) {
        if (level == null) {
            return 0;
        }
        return switch (level.trim().toLowerCase(Locale.ROOT)) {
            case "debug", "trace" -> 0;
            case "info", "information" -> 1;
            case "warn", "warning" -> 2;
            case "error", "critical", "err" -> 3;
            case "none" -> 4;
            default -> 0;
        };
    }

    private void runOnMain(Runnable action) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            action.run();
        } else {
            mainHandler.post(action);
        }
    }
}
