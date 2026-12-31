/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: DaemonWrapper.
 *
 * Process-wide owner of the native daemon: internal-first router data
 * storage with bounded legacy migration, asset extraction, start on a
 * dedicated thread, stop, restart, tunnel reload, netDb reseed, runtime
 * log level, the graceful-shutdown deadline and connectivity callbacks
 * forwarded to JNI. State transitions are lock-guarded and listeners
 * are invoked after the monitor is released. The owner must unregister
 * its listener when destroyed.
 *
 */

package dev.uhden.i2pd.router;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;

import android.content.Context;
import android.content.res.AssetManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.util.Log;

/**
 * Process-wide owner of the native i2pd daemon.
 *
 * <p>The wrapper uses application-owned resources rather than storing
 * an Activity. Listener registrations are strong references; their
 * owner must remove them, as {@link RouterService} does on destruction.
 * State transitions and the listener set use {@link #lock}, while
 * cancellation and selected observations use atomics or volatile
 * fields. Listeners are copied under the lock and invoked after it is
 * released.</p>
 */
public class DaemonWrapper {
    private static final String TAG = "open-i2pd";
    private static final String DATA_DIR_NAME = "open-i2pd";

    /*
     * Runtime log levels accepted by the native logger, in severity
     * order. The native {@code setRuntimeLogLevel} entry point
     * validates the same exact, case-sensitive closed set before it
     * changes any state.
     */
    private static final String[] RUNTIME_LOG_LEVELS = {
            "none", "critical", "error", "warn", "info", "debug"};

    /*
     * Time transit tunnels are given to drain during a graceful
     * shutdown.
     */
    public static final long GRACEFUL_STOP_DELAY_MILLIS = 10L * 60L * 1000L;

    /**
     * Receives lifecycle transitions of the native daemon.
     *
     * <p>A callback runs on whichever thread performed the transition
     * (the main thread, the dedicated start thread or a control worker)
     * and is invoked after the state monitor has been released, so it
     * must be short, thread-safe and must not re-enter this wrapper or
     * block on a native call. The registration is a strong reference:
     * the owner calls {@link DaemonWrapper#removeStateChangeListener}
     * before it is destroyed.</p>
     */
    public interface StateUpdateListener {
        void daemonStateUpdate(State oldValue, State newValue);
    }

    private record
            StateChange(State oldState, State newState, List<StateUpdateListener> listeners) {}

    /**
     * Outcome of selecting the router data directory. The daemon and
     * the configuration editor share this state so a legacy external
     * installation is never silently orphaned or mixed with internal
     * storage.
     */
    public enum DataDirStatus {
        pending(R.string.data_dir_status_pending),
        internalFresh(R.string.data_dir_status_internal_fresh),
        internalExisting(R.string.data_dir_status_internal_existing),
        migrated(R.string.data_dir_status_migrated),
        migratedCleanupPending(R.string.data_dir_status_cleanup_pending),
        legacyExternalFallback(R.string.data_dir_status_legacy_external),
        unsafe(R.string.data_dir_status_unsafe);

        private final int statusStringResourceId;

        DataDirStatus(int statusStringResourceId) {
            this.statusStringResourceId = statusStringResourceId;
        }

        public int getStatusStringResourceId() {
            return statusStringResourceId;
        }
    }

    /**
     * Lifecycle state published to listeners.
     *
     * <p>{@link #isStartedOkay()} switches over every constant on
     * purpose, so a new state is a compile error instead of an implicit
     * "assume stopped" or "assume running" branch. {@code
     * gracefulShutdownInProgress} still counts as started because the
     * router is draining, not gone.</p>
     */
    public enum State {
        uninitialized(R.string.uninitialized),
        starting(R.string.starting),
        startedOkay(R.string.startedOkay),
        startFailed(R.string.startFailed),
        gracefulShutdownInProgress(R.string.gracefulShutdownInProgress),
        stopping(R.string.state_stopping),
        stopped(R.string.stopped);

        private final int statusStringResourceId;

        State(int statusStringResourceId) {
            this.statusStringResourceId = statusStringResourceId;
        }

        public int getStatusStringResourceId() {
            return statusStringResourceId;
        }

        public boolean isStartedOkay() {
            // Exhaustive on purpose: adding a state must be a compile
            // error rather than silently falling into a false/default
            // branch.
            return switch (this) {
                case startedOkay, gracefulShutdownInProgress -> true;
                case uninitialized, starting, startFailed, stopping, stopped -> false;
            };
        }
    }

    private final Object lock = new Object();
    private final Object stopLock = new Object();
    private final AssetManager assetManager;
    private final ConnectivityManager connectivityManager;
    private final List<File> appStorageRoots;
    private final File internalFilesRoot;
    private final File externalFilesRoot;
    private final File torrentStorage;
    private final Set<StateUpdateListener> stateUpdateListeners = new LinkedHashSet<>();
    private final Object assetsLock = new Object();
    private final AtomicBoolean stopRequested = new AtomicBoolean(false);
    private final AtomicLong gracefulStopDeadlineMillis = new AtomicLong(0L);

    /*
     * Connectivity callbacks are delivered on the main thread, while
     * the native update takes the native-call lock that start, stop and
     * reseed hold. This dispatcher keeps that JNI call off the UI
     * thread and preserves callback order, so a reseed that runs for
     * minutes cannot turn a network change into an ANR. {@link
     * RouterService} passes its serial control worker; the inline
     * fallback preserves the previous behaviour for other callers.
     */
    private final Executor networkStateExecutor;

    private volatile File dataDir;
    private volatile DataDirStatus dataDirStatus = DataDirStatus.pending;
    private volatile State state = State.uninitialized;
    private long leaseGeneration;
    private volatile Throwable lastThrowable;
    private volatile String daemonStartResult = "N/A";
    private volatile boolean startThreadRunning;
    private volatile boolean networkCallbackRegistered;
    private final DeferredRestart deferredRestart =
            new DeferredRestart(lock, () -> !startThreadRunning, this::admitStartLocked);

    private final ConnectivityManager.NetworkCallback networkCallback =
            new ConnectivityManager.NetworkCallback() {
                @Override
                public void onAvailable(Network network) {
                    super.onAvailable(network);
                    notifyNetworkState(true);
                    Log.d(TAG, "network available");
                }

                @Override
                public void onLost(Network network) {
                    super.onLost(network);
                    notifyNetworkState(false);
                    Log.d(TAG, "network lost");
                }

                @Override
                public void onCapabilitiesChanged(
                        Network network, NetworkCapabilities capabilities) {
                    super.onCapabilitiesChanged(network, capabilities);
                    notifyNetworkState(capabilities != null
                            && capabilities.hasCapability(
                                    NetworkCapabilities.NET_CAPABILITY_INTERNET));
                }
            };

    public DaemonWrapper(
            Context context, AssetManager assetManager, ConnectivityManager connectivityManager) {
        this(context, assetManager, connectivityManager, true, null);
    }

    /**
     * @param autoStart when {@code false} the wrapper stays in {@link
     *                  State#stopped} until the owner calls {@link
     *                  #startDaemon()}. {@link RouterService} uses this
     *                  so a stopped router does not spring back to life
     *                  merely because the UI bound the service.
     */
    public DaemonWrapper(Context context, AssetManager assetManager,
            ConnectivityManager connectivityManager, boolean autoStart) {
        this(context, assetManager, connectivityManager, autoStart, null);
    }

    /**
     * @param networkStateExecutor serial executor for the connectivity
     *                             update. Connectivity callbacks arrive
     *                             on the main thread; {@link
     *                             RouterService} passes its control
     *                             worker so the blocking native call
     *                             never runs on the UI thread. {@code
     *                             null} keeps the inline behaviour for
     *                             other callers.
     */
    public DaemonWrapper(Context context, AssetManager assetManager,
            ConnectivityManager connectivityManager, boolean autoStart,
            Executor networkStateExecutor) {
        Objects.requireNonNull(context, "context");
        Context appContext = context.getApplicationContext();
        if (appContext == null) {
            appContext = context;
        }

        Su3Bridge.configure(appContext);
        this.assetManager = assetManager != null ? assetManager : appContext.getAssets();
        this.connectivityManager = connectivityManager;
        this.networkStateExecutor =
                networkStateExecutor != null ? networkStateExecutor : Runnable::run;

        File internalFiles = appContext.getFilesDir();
        if (internalFiles == null) {
            throw new IllegalStateException("internal storage unavailable");
        }
        this.internalFilesRoot = internalFiles;
        this.externalFilesRoot = appContext.getExternalFilesDir(null);
        this.torrentStorage = new File(internalFiles, "torrents");
        List<File> roots = new ArrayList<>(1);
        roots.add(internalFiles);
        this.appStorageRoots = Collections.unmodifiableList(roots);

        // Selection and bounded validation run on the start or
        // diagnostics worker, never on the caller/main thread.
        this.dataDir = null;
        this.dataDirStatus = DataDirStatus.pending;

        if (autoStart) {
            setState(State.starting);
            startDaemonInternal();
        } else {
            setState(State.stopped);
        }
    }

    /**
     * Default app-private data directory. Shared with {@link
     * RouterConfigStore} so configuration edits and the native router
     * always agree on the path.
     *
     * <p>Fresh installations use app-internal {@code getFilesDir()}.
     * An existing legacy external directory is only selected when its
     * validated router data is present and internal storage is absent;
     * migration itself runs on the daemon start worker through {@link
     * DataDirPolicy#prepare}.</p>
     */
    static File defaultDataDir(Context context) throws IOException {
        Objects.requireNonNull(context, "context");
        Context resolved = context.getApplicationContext();
        if (resolved == null) {
            resolved = context;
        }
        final Context appContext = resolved;
        return withDataDirLock(appContext,
                () -> resolveDataDirSelection(appContext).dataDir());
    }

    /*
     * Resolve the selected directory without taking the process/file
     * lock. Callers that read or write router data must hold
     * withDataDirLock across resolution and I/O so migration and the
     * configuration editor cannot interleave.
     */
    static DataDirPolicy.Selection resolveDataDirSelection(Context context) throws IOException {
        Objects.requireNonNull(context, "context");
        Context appContext = context.getApplicationContext();
        if (appContext == null) {
            appContext = context;
        }
        File internal = appContext.getFilesDir();
        if (internal == null) {
            throw new IOException("internal storage unavailable");
        }
        File external = appContext.getExternalFilesDir(null);
        return DataDirPolicy.resolve(
                internal.toPath(),
                external == null ? null : external.toPath(),
                appOwnerCheck());
    }

    static <T> T withDataDirLock(Context context, DataDirPolicy.DataAction<T> action)
            throws IOException {
        Objects.requireNonNull(context, "context");
        Objects.requireNonNull(action, "action");
        Context appContext = context.getApplicationContext();
        if (appContext == null) {
            appContext = context;
        }
        File internal = appContext.getFilesDir();
        if (internal == null) {
            throw new IOException("internal storage unavailable");
        }
        return DataDirPolicy.withLock(internal.toPath(), appOwnerCheck(),
                DataDirPolicy.androidLocker(), action);
    }

    static DataDirPolicy.OwnerCheck appOwnerCheck() {
        final int appUid = android.os.Process.myUid();
        return path -> {
            try {
                android.system.StructStat stat = android.system.Os.lstat(path.toString());
                return stat != null && stat.st_uid == appUid;
            } catch (android.system.ErrnoException error) {
                throw new IOException("unable to verify file owner", error);
            }
        };
    }

    public DataDirStatus getDataDirStatus() {
        return dataDirStatus;
    }

    public int getDataDirStatusResourceId() {
        return dataDirStatus.getStatusStringResourceId();
    }

    public String getDataDirPath() {
        File selected = dataDir;
        return selected == null ? "" : selected.getAbsolutePath();
    }

    public boolean isUsingLegacyExternalStorage() {
        return dataDirStatus == DataDirStatus.legacyExternalFallback;
    }

    /*
     * Read-only diagnostics refresh for the service poll worker. It
     * validates legacy external data under the cross-process lock and
     * fails closed to the unsafe status without touching native state.
     */
    void refreshDataDirSelectionForDiagnostics() {
        if (dataDirStatus != DataDirStatus.pending) {
            return;
        }
        try {
            DataDirPolicy.withLock(
                    internalFilesRoot.toPath(), appOwnerCheck(),
                    DataDirPolicy.androidLocker(),
                    () -> {
                        if (dataDirStatus != DataDirStatus.pending) {
                            return null;
                        }
                        try {
                            DataDirPolicy.Selection selection = DataDirPolicy.resolve(
                                    internalFilesRoot.toPath(),
                                    externalFilesRoot == null
                                            ? null
                                            : externalFilesRoot.toPath(),
                                    appOwnerCheck());
                            publishDataDirSelection(selection);
                        } catch (IOException | RuntimeException failure) {
                            dataDir = null;
                            dataDirStatus = DataDirStatus.unsafe;
                            Log.w(TAG, "router data directory validation failed", failure);
                        }
                        return null;
                    });
        } catch (IOException | RuntimeException failure) {
            if (dataDirStatus == DataDirStatus.pending) {
                dataDir = null;
                dataDirStatus = DataDirStatus.unsafe;
            }
            Log.w(TAG, "router data directory lock failed", failure);
        }
    }

    private void publishDataDirSelection(DataDirPolicy.Selection selection) {
        dataDir = selection.dataDir();
        dataDirStatus = selection.status();
    }

    public void addStateChangeListener(StateUpdateListener listener) {
        if (listener == null) {
            return;
        }
        synchronized (lock) {
            stateUpdateListeners.add(listener);
        }
    }

    public void removeStateChangeListener(StateUpdateListener listener) {
        if (listener == null) {
            return;
        }
        synchronized (lock) {
            stateUpdateListeners.remove(listener);
        }
    }

    public State getState() {
        return state;
    }

    public boolean isStartedOkay() {
        return state.isStartedOkay();
    }

    public Throwable getLastThrowable() {
        return lastThrowable;
    }

    public String getDaemonStartResult() {
        return daemonStartResult;
    }

    public static String getDataDir() { // for the settings INI editor
        try {
            String directory = I2PD_JNI.getDataDir();
            return directory == null ? "" : directory;
        } catch (RuntimeException | LinkageError unavailable) {
            return "";
        }
    }

    /*
     * Resolve a file inside the daemon data directory, refusing paths
     * that escape the application's own storage.
     */
    public static File resolveDataFile(Context context, String fileName) throws IOException {
        Objects.requireNonNull(context, "context");
        Objects.requireNonNull(fileName, "fileName");
        String configuredDir;
        try {
            configuredDir = I2PD_JNI.getDataDir();
        } catch (RuntimeException | LinkageError unavailable) {
            throw new IOException("daemon data directory is unavailable", unavailable);
        }
        if (configuredDir == null || configuredDir.trim().isEmpty()) {
            throw new IOException("daemon data directory is not initialised");
        }

        Context resolved = context.getApplicationContext();
        if (resolved == null) {
            resolved = context;
        }
        final Context appContext = resolved;
        return withDataDirLock(appContext, () -> {
            DataDirPolicy.Selection selection = resolveDataDirSelection(appContext);
            File base = new File(configuredDir).getCanonicalFile();
            File selected = selection.dataDir().getCanonicalFile();
            if (!base.equals(selected)) {
                throw new DataDirPolicy.UnsafeDataException(
                        "daemon data directory does not match selected app storage");
            }
            if (!isInsideAppStorage(appContext, base)) {
                throw new DataDirPolicy.UnsafeDataException(
                        "daemon data directory is outside app-specific storage");
            }
            return resolveDataFileInDirectory(base, fileName, appOwnerCheck());
        });
    }

    /*
     * Resolve one immediate child of an already validated router data
     * directory. Rejects traversal, symbolic links, non-regular entries
     * and foreign-owned directories or files without changing the file.
     */
    static File resolveDataFileInDirectory(File dataDir, String fileName) throws IOException {
        return resolveDataFileInDirectory(dataDir, fileName, appOwnerCheck());
    }

    static File resolveDataFileInDirectory(
            File dataDir, String fileName, DataDirPolicy.OwnerCheck owner) throws IOException {
        Objects.requireNonNull(dataDir, "dataDir");
        Objects.requireNonNull(fileName, "fileName");
        Objects.requireNonNull(owner, "owner");
        if (fileName.isEmpty() || fileName.equals(".") || fileName.equals("..")
                || fileName.indexOf('/') >= 0 || fileName.indexOf('\\') >= 0) {
            throw new DataDirPolicy.UnsafeDataException(
                    "refusing unsafe daemon data file name");
        }
        try {
            if (Files.isSymbolicLink(dataDir.toPath())) {
                throw new DataDirPolicy.UnsafeDataException(
                        "refusing symbolic-link daemon data directory");
            }
            File base = dataDir.getCanonicalFile();
            Path basePath = base.toPath();
            boolean directoryExists = Files.exists(basePath, LinkOption.NOFOLLOW_LINKS);
            Path checkedDirectory;
            if (directoryExists) {
                BasicFileAttributes attrs = readAttributesNoFollow(basePath);
                if (attrs.isSymbolicLink() || !attrs.isDirectory()) {
                    throw new DataDirPolicy.UnsafeDataException(
                            "router data directory is not a regular directory");
                }
                checkedDirectory = basePath;
            } else {
                Path parent = basePath.getParent();
                if (parent == null) {
                    throw new DataDirPolicy.UnsafeDataException(
                            "router data directory has no parent");
                }
                BasicFileAttributes parentAttrs = readAttributesNoFollow(parent);
                if (parentAttrs.isSymbolicLink() || !parentAttrs.isDirectory()) {
                    throw new DataDirPolicy.UnsafeDataException(
                            "router data parent is not a regular directory");
                }
                verifiedOwner(parent, owner);
                if (Files.exists(basePath, LinkOption.NOFOLLOW_LINKS)) {
                    throw new DataDirPolicy.UnsafeDataException(
                            "router data directory changed during validation");
                }
                checkedDirectory = parent;
            }
            if (directoryExists) {
                verifiedOwner(checkedDirectory, owner);
            }
            File file = new File(base, fileName).getCanonicalFile();
            if (!base.equals(file.getParentFile())) {
                throw new DataDirPolicy.UnsafeDataException(
                        "refusing file outside the daemon data directory");
            }
            Path path = file.toPath();
            if (Files.exists(path, LinkOption.NOFOLLOW_LINKS)) {
                BasicFileAttributes attrs = readAttributesNoFollow(path);
                if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                    throw new DataDirPolicy.UnsafeDataException(
                            "refusing unsafe daemon data file");
                }
                verifiedOwner(path, owner);
            }
            return file;
        } catch (DataDirPolicy.UnsafeDataException unsafe) {
            throw unsafe;
        } catch (RuntimeException failure) {
            throw new DataDirPolicy.UnsafeDataException(
                    "router data path validation failed", failure);
        }
    }

    private static BasicFileAttributes readAttributesNoFollow(Path path) throws IOException {
        try {
            return Files.readAttributes(
                    path, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
        } catch (IOException failure) {
            throw new DataDirPolicy.UnsafeDataException(
                    "unable to inspect router data path", failure);
        } catch (RuntimeException failure) {
            throw new DataDirPolicy.UnsafeDataException(
                    "unable to inspect router data path", failure);
        }
    }

    private static void verifiedOwner(Path path, DataDirPolicy.OwnerCheck owner)
            throws IOException {
        final boolean owned;
        try {
            owned = owner.isOwnedByApp(path);
        } catch (IOException | RuntimeException failure) {
            throw new DataDirPolicy.UnsafeDataException(
                    "unable to verify router data owner", failure);
        }
        if (!owned) {
            throw new DataDirPolicy.UnsafeDataException(
                    "router data is not owned by this application");
        }
    }

    static boolean isInsideAppStorage(Context context, File candidate) throws IOException {
        String candidatePath = candidate.getCanonicalPath();
        List<File> roots = new ArrayList<>(2);
        File internal = context.getFilesDir();
        if (internal != null) {
            roots.add(internal);
        }
        File external = context.getExternalFilesDir(null);
        if (external != null) {
            roots.add(external);
        }
        for (File root : roots) {
            String rootPath = root.getCanonicalPath();
            if (candidatePath.equals(rootPath)
                    || candidatePath.startsWith(rootPath + File.separator)) {
                return true;
            }
        }
        return false;
    }

    /*
     * Change the native data directory. Only app-internal storage is
     * accepted so an explicit path change cannot re-enable external
     * key storage. Returns {@code false} when the path is rejected.
     */
    public boolean changeDataDir(String newDataDir, Boolean updateAssets) {
        if (newDataDir == null || newDataDir.trim().isEmpty()) {
            Log.w(TAG, "refusing empty data directory");
            return false;
        }
        final File candidate;
        try {
            final File raw = new File(newDataDir);
            if (Files.isSymbolicLink(raw.toPath())) {
                Log.w(TAG, "refusing symbolic-link data directory");
                return false;
            }
            candidate = raw.getCanonicalFile();
            if (!isInsideOwnStorage(candidate)) {
                Log.w(TAG, "refusing data directory outside app-internal storage");
                return false;
            }
            if (Files.exists(candidate.toPath(), LinkOption.NOFOLLOW_LINKS)
                    && !Files.isDirectory(candidate.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                Log.w(TAG, "refusing non-directory data path");
                return false;
            }
        } catch (IOException e) {
            Log.w(TAG, "refusing invalid data directory", e);
            return false;
        }

        try {
            synchronized (lock) {
                I2PD_JNI.setDataDir(candidate.getAbsolutePath());
                dataDir = candidate;
                dataDirStatus = Files.isDirectory(candidate.toPath(), LinkOption.NOFOLLOW_LINKS)
                        ? DataDirStatus.internalExisting
                        : DataDirStatus.internalFresh;
            }
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "unable to set data directory", e);
            return false;
        }
        if (Boolean.TRUE.equals(updateAssets)) {
            processAssets();
        }
        return true;
    }

    private boolean isInsideOwnStorage(File candidate) throws IOException {
        String candidatePath = candidate.getCanonicalPath();
        for (File root : appStorageRoots) {
            String rootPath = root.getCanonicalPath();
            if (candidatePath.equals(rootPath)
                    || candidatePath.startsWith(rootPath + File.separator)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Stop the daemon.
     *
     * <p>The start-cancellation token is published before any monitor
     * is acquired. Native startup holds the native-call guard, while
     * the Java state lock is released before entering it. Publishing
     * {@link I2PD_JNI#requestStop()} first allows startup to observe
     * cancellation without waiting for the native guard.</p>
     *
     * <p>{@link #stopLock} still serialises two concurrent stop calls,
     * so the native teardown is never entered twice for the same
     * router.</p>
     */
    public void stopDaemon() {
        // Publish cancellation before waiting for either state or
        // native teardown. Startup can hold the native guard for its
        // entire transition.
        stopRequested.set(true);
        I2PD_JNI.requestStop();
        deferredRestart.cancel();

        StateChange finishChange = null;
        synchronized (stopLock) {
            // A restart can register its ticket while this call waits
            // for stopLock. Cancel again inside the serialized gate.
            deferredRestart.cancel();
            final boolean callNative;
            final StateChange beginChange;
            synchronized (lock) {
                // A concurrent restart may have admitted a start while
                // this stop waited for the serialized teardown gate.
                stopRequested.set(true);
                cancelGracefulStopLocked();
                callNative = state.isStartedOkay();
                beginChange = setStateLocked(callNative ? State.stopping : State.stopped);
            }
            // Publish Stopping before entering native teardown. A
            // status poll that cannot take the native-call lock can
            // then say that the router is going away instead of reading
            // a stale Running state.
            notifyListeners(beginChange);
            if (callNative) {
                try {
                    I2PD_JNI.stopDaemon();
                } catch (Throwable tr) {
                    Log.e(TAG, "native stop failed", tr);
                }
                synchronized (lock) {
                    finishChange = setStateLocked(State.stopped);
                }
            }
            unregisterNetworkCallback();
        }
        notifyListeners(finishChange);
    }

    /**
     * Request a start and return immediately; the native initialisation
     * runs on the dedicated {@code i2pdDaemonStart} thread.
     *
     * <p>A call while a start thread is still running, or while the
     * daemon is already past {@link State#stopped}/{@link
     * State#startFailed}, is ignored rather than queued. Callers
     * therefore observe the published state and the listener callbacks
     * instead of assuming that this call performed a start.</p>
     */
    public void startDaemon() {
        startDaemonInternal();
    }

    /**
     * Stop, then queue a start once the previous start has fully
     * unwound. The control executor is never polled or slept on.
     * A later stop/restart cancels the pending ticket, even after its
     * continuation was queued. An already admitted start remains
     * subject to the normal stop-cancellation token.
     *
     * @param executor owner-scoped serial control executor
     * @param authority synchronous gate that runs admission at most once
     *                  for a current owner; it must not retain the action
     *                  or perform JNI while holding the gate
     * @param completion nonblocking result consumer; true means a new
     *                   start thread was launched, not native readiness
     */
    public void restartDaemon(Executor executor, java.util.function.Predicate<Runnable> authority,
            java.util.function.Consumer<Boolean> completion) {
        synchronized (stopLock) {
            stopDaemon();
            deferredRestart.request(executor, authority, completion);
        }
    }

    private void startDaemonInternal() {
        java.util.function.BooleanSupplier launch;
        synchronized (lock) {
            launch = admitStartLocked();
        }
        if (launch != null)
            launch.getAsBoolean();
    }

    // Called only under lock. The returned action publishes and starts
    // outside it, so listeners cannot run under the state monitor.
    private java.util.function.BooleanSupplier admitStartLocked() {
        if (startThreadRunning
                || (state != State.stopped && state != State.starting
                        && state != State.startFailed))
            return null;
        startThreadRunning = true;
        stopRequested.set(false);
        daemonStartResult = "N/A";
        StateChange change = setStateLocked(State.starting);
        return () -> launchStart(change);
    }

    private boolean launchStart(StateChange change) {
        notifyListeners(change);
        try {
            Thread thread = new Thread(this::startDaemonBlocking, "i2pdDaemonStart");
            thread.setDaemon(true);
            thread.start();
            return true;
        } catch (RuntimeException | Error failure) {
            lastThrowable = failure;
            StateChange failed;
            synchronized (lock) {
                failed = setStateLocked(stopRequested.get() ? State.stopped : State.startFailed);
            }
            finishStart(failed, false);
            return false;
        }
    }

    private void finishStart(StateChange change, boolean started) {
        try {
            notifyListeners(change);
            if (started)
                registerNetworkCallback();
        } finally {
            synchronized (lock) {
                startThreadRunning = false;
            }
            deferredRestart.ready();
        }
    }

    private void startDaemonBlocking() {
        lastThrowable = null;
        StateChange change = null;
        File startupDataDir = null;
        try {
            DataDirPolicy.Selection prepared = prepareDataDirForStart();
            startupDataDir = prepared.dataDir();
            processAssets(startupDataDir);
            prepareTorrentSession(startupDataDir);
            I2PD_JNI.loadLibraries();
            // Claim the router process role before the first
            // router-capable native entry point. A process already
            // bound to the SAF storage broker throws here and this
            // start fails closed instead of initialising a second
            // router.
            I2PD_JNI.claimRouterProcessRole();
            if (!I2PD_JNI.installSafStorageBridge(TorrentSafStorage.class)
                    && TorrentSafStorage.hasAnyGrant())
                throw new IllegalStateException("SAF storage bridge initialization failed");
        } catch (Throwable tr) {
            lastThrowable = tr;
            synchronized (lock) {
                change = setStateLocked(stopRequested.get() ? State.stopped : State.startFailed);
            }
            finishStart(change, false);
            return;
        }

        boolean started = false;
        boolean stopAfterCanceledStart = false;
        try {
            // Do not hold the state monitor across the native start: a
            // stop must be able to publish its token and its state
            // while this thread is still waiting for assets or inside
            // Daemon.init(). The token, not the monitor, is what
            // excludes a start that is still running.
            final boolean proceed;
            synchronized (lock) {
                proceed = !stopRequested.get();
            }
            String result = null;
            if (proceed) {
                if (startupDataDir == null) {
                    throw new IOException("router data directory unavailable");
                }
                I2PD_JNI.setDataDir(startupDataDir.getAbsolutePath());
                result = I2PD_JNI.startDaemon();
            }
            synchronized (lock) {
                final boolean canceled =
                        stopRequested.get() || I2PD_JNI.START_CANCELED.equals(result);
                final boolean ok = "ok".equals(result);
                started = ok && !canceled;
                // A router that did start but lost the race with a stop
                // request is torn down below, outside the monitor.
                stopAfterCanceledStart = ok && !started;
                if (result != null) {
                    daemonStartResult = result;
                }
                change = setStateLocked(started ? State.startedOkay
                                : canceled      ? State.stopped
                                                : State.startFailed);
            }
        } catch (Throwable tr) {
            lastThrowable = tr;
            synchronized (lock) {
                change = setStateLocked(stopRequested.get() ? State.stopped : State.startFailed);
            }
        } finally {
            // Tear down a started-but-cancelled router before the
            // thread is reported idle, so a deferred restart cannot
            // overlap the teardown.
            if (stopAfterCanceledStart) {
                try {
                    I2PD_JNI.stopDaemon();
                } catch (Throwable tr) {
                    Log.e(TAG, "native stop after cancelled start failed", tr);
                }
            }
        }

        finishStart(change, started);
    }

    /*
     * Run on the daemon start worker before any native call or asset
     * write. Fresh installs select internal storage; an existing
     * validated legacy external directory is migrated atomically, or
     * remains selected only as an owner-checked fallback when the copy
     * cannot complete.
     */
    private DataDirPolicy.Selection prepareDataDirForStart() throws IOException {
        try {
            return DataDirPolicy.withLock(
                    internalFilesRoot.toPath(), appOwnerCheck(),
                    DataDirPolicy.androidLocker(),
                    () -> {
                        try {
                            DataDirPolicy.Selection selection = DataDirPolicy.prepare(
                                    internalFilesRoot.toPath(),
                                    externalFilesRoot == null
                                            ? null
                                            : externalFilesRoot.toPath(),
                                    appOwnerCheck());
                            publishDataDirSelection(selection);
                            Log.i(TAG, "router data directory status: " + dataDirStatus);
                            return selection;
                        } catch (IOException | RuntimeException failure) {
                            dataDir = null;
                            dataDirStatus = DataDirStatus.unsafe;
                            if (failure instanceof IOException io) {
                                throw io;
                            }
                            throw new IOException(
                                    "router data directory preparation failed", failure);
                        }
                    });
        } catch (IOException | RuntimeException failure) {
            dataDir = null;
            dataDirStatus = DataDirStatus.unsafe;
            if (failure instanceof IOException io) {
                throw io;
            }
            throw new IOException("router data directory lock failed", failure);
        }
    }

    public void reloadTunnelsConfigs() {
        if (state.isStartedOkay()) {
            I2PD_JNI.reloadTunnelsConfigs();
        }
    }

    /*
     * Bounded address-book rows; empty when the daemon is not running.
     */
    public String getAddressBook() {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return "";
        }
        try {
            return I2PD_JNI.getAddressBook();
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native address-book read failed", e);
            return "";
        }
    }

    /** Forward a native address review without retaining its operands. */
    public String addressReview(String request) {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return "";
        }
        try {
            return I2PD_JNI.addressReview(request);
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "address review unavailable");
            return "";
        }
    }

    /* Remove one name; false when absent or invalid. */
    public boolean removeAddress(String name) {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return false;
        }
        try {
            return I2PD_JNI.removeAddress(name);
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native address-book remove failed", e);
            return false;
        }
    }

    /* Block a subscription name or wildcard pattern. */
    public boolean blockAddress(String name) {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return false;
        }
        try {
            return I2PD_JNI.blockAddress(name);
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native address-block failed", e);
            return false;
        }
    }

    /* Remove one blocked subscription pattern. */
    public boolean unblockAddress(String name) {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return false;
        }
        try {
            return I2PD_JNI.unblockAddress(name);
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native address-unblock failed", e);
            return false;
        }
    }

    /* Bounded deleted-host patterns, one per line. */
    public String getBlockedAddresses() {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return "";
        }
        try {
            return I2PD_JNI.getBlockedAddresses();
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native blocked-address read failed", e);
            return "";
        }
    }

    /**
     * Exact, case-sensitive check against the closed runtime log level
     * set. Shared by {@link RouterService}'s binder and intent paths so
     * an invalid value is rejected before any native call is attempted.
     */
    public static boolean isRuntimeLogLevel(String level) {
        if (level == null) {
            return false;
        }
        for (String candidate : RUNTIME_LOG_LEVELS) {
            if (candidate.equals(level)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Ask the running netDb to reseed from the configured reseed
     * servers.
     *
     * <p>This is only valid while the daemon is started. The native
     * call is non-blocking: it starts the owned NetDb job and returns
     * the typed outcome, so the service worker is not held for the
     * length of a bootstrap.</p>
     *
     * @return {@code started}, {@code already-running}, {@code
     *                disabled}, {@code accepted}, {@code busy}, {@code
     *                unavailable} or {@code failed}
     */
    public String requestReseed() {
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = I2PD_JNI.requestReseed();
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native reseed request failed", e);
            return "failed";
        }
    }

    /* Apply live transit acceptance without changing config. */
    public String setTransit(boolean enabled) {
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = I2PD_JNI.setTransit(enabled);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native transit control failed");
            return "failed";
        }
    }

    /* Apply one allowlisted router bandwidth class at runtime. */
    public String setBandwidth(String bandwidthClass) {
        if (!RuntimeAdminPolicy.isValidBandwidthClass(bandwidthClass)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = I2PD_JNI.setBandwidth(bandwidthClass);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native bandwidth control failed");
            return "failed";
        }
    }

    /* Apply a bounded transit-share percentage. */
    public String setShareRatio(int percent) {
        if (!RuntimeAdminPolicy.isValidShareRatio(percent)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = I2PD_JNI.setShareRatio(percent);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native transit share control failed");
            return "failed";
        }
    }

    /*
     * Bounded reseed phase/attempt/error record, or an empty string
     * while the router is not running. It never waits for the job and
     * carries no URL.
     */
    public String getReseedStatus() {
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "";
            }
        }
        try {
            String status = I2PD_JNI.getReseedStatus();
            return status == null ? "" : status;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native reseed status read failed", e);
            return "";
        }
    }

    /*
     * Configured client/server tunnels as bounded {@code
     * name|kind|running|...} rows.
     */
    public String getTunnelServices() {
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "";
            }
        }
        try {
            String rows = I2PD_JNI.getTunnelServices();
            return rows == null ? "" : rows;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native tunnel service read failed", e);
            return "";
        }
    }

    /** Run only on the service worker. Never retry an accepted write. */
    String tunnelAdmin(String action, String argument, int revision) {
        synchronized (lock) {
            if (!state.isStartedOkay())
                return "";
        }
        try {
            String page = I2PD_JNI.tunnelAdmin(action, argument, revision);
            return page == null ? "" : page;
        } catch (RuntimeException | LinkageError failure) {
            return "";
        }
    }

    /** Capture authority before the SAF read or worker submission. */
    long leaseEpoch() {
        synchronized (lock) {
            return state.isStartedOkay() ? leaseGeneration : -1;
        }
    }

    /* Serialize only the short ring operation with state transitions.
     * Never hold this lock while reading the document provider.
     */
    String importLease(long expected, byte[] bytes, int length, LeaseDocument.Permit permit,
            java.util.function.BooleanSupplier stale) {
        synchronized (lock) {
            if (leaseGeneration != expected || !state.isStartedOkay() || stopRequested.get()
                    || stale.getAsBoolean() || !permit.admit())
                return "failed";
            return I2PD_JNI.importLease(bytes, length);
        }
    }

    String leaseAccess(long expected, String ticket) {
        synchronized (lock) {
            if (leaseGeneration != expected || !state.isStartedOkay() || stopRequested.get())
                return "failed";
            try {
                return I2PD_JNI.leaseAccess(ticket);
            } catch (RuntimeException | LinkageError failure) {
                return "failed";
            }
        }
    }

    /* Start one configured tunnel by its bounded service name. */
    public String startTunnel(String name) {
        return tunnelCommand(name, true);
    }

    /* Stop one configured tunnel by its bounded service name. */
    public String stopTunnel(String name) {
        return tunnelCommand(name, false);
    }

    private String tunnelCommand(String name, boolean start) {
        if (!RuntimeAdminPolicy.isValidTunnelName(name)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = start ? I2PD_JNI.startTunnel(name) : I2PD_JNI.stopTunnel(name);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native tunnel command failed", e);
            return "failed";
        }
    }

    /**
     * Add or replace one address-book name with the typed result.
     *
     * @return {@code ok}, {@code exists}, {@code invalid}, {@code
     *                unavailable} or {@code failed}
     */
    public String addAddressChecked(String name, String destination, boolean replace) {
        if (!RuntimeAdminPolicy.isValidAddressName(name)
                || !RuntimeAdminPolicy.isValidDestination(destination)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = I2PD_JNI.addAddressWithResult(name, destination, replace);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native address-book update failed", e);
            return "failed";
        }
    }

    /* Address-book subscription sources, one bounded URL per line. */
    public String getSubscriptions() {
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "";
            }
        }
        try {
            String rows = I2PD_JNI.getSubscriptions();
            return rows == null ? "" : rows;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native subscription read failed", e);
            return "";
        }
    }

    /*
     * Add one validated subscription source; returns the typed outcome
     * token.
     */
    public String addSubscription(String url) {
        return subscriptionCommand(url, true);
    }

    /* Remove one subscription source by its exact URL. */
    public String removeSubscription(String url) {
        return subscriptionCommand(url, false);
    }

    private String subscriptionCommand(String url, boolean add) {
        if (!RuntimeAdminPolicy.isValidSubscriptionUrl(url)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = add ? I2PD_JNI.addSubscription(url) : I2PD_JNI.removeSubscription(url);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native subscription update failed", e);
            return "failed";
        }
    }

    /* Ban one base64 router identity until the router restarts. */
    public String banRouter(String hash) {
        return banCommand(hash, true);
    }

    /* Remove one in-memory router ban. */
    public String unbanRouter(String hash) {
        return banCommand(hash, false);
    }

    private String banCommand(String hash, boolean ban) {
        if (!RuntimeAdminPolicy.isValidRouterHash(hash)) {
            return "invalid";
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return "unavailable";
            }
        }
        try {
            String outcome = ban ? I2PD_JNI.banRouter(hash) : I2PD_JNI.unbanRouter(hash);
            return outcome == null || outcome.isEmpty() ? "failed" : outcome;
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native router ban update failed", e);
            return "failed";
        }
    }

    /**
     * Apply a runtime log level to the running logger without
     * restarting the daemon. The value is validated here and again in
     * native code; this path never writes {@code i2pd.conf}, so
     * persisting a preference stays a separate, explicit step.
     *
     * @return {@code true} only when the running logger accepted the
     *                level
     */
    public boolean applyRuntimeLogLevel(String level) {
        if (!isRuntimeLogLevel(level)) {
            Log.w(TAG, "refusing unknown runtime log level");
            return false;
        }
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                return false;
            }
        }
        try {
            return I2PD_JNI.setRuntimeLogLevel(level);
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native log level update failed", e);
            return false;
        }
    }

    /**
     * Transit tunnel count used by the graceful-shutdown decision.
     *
     * <p>Returns {@code 0} when the native library is unavailable: the
     * graceful path must degrade to an immediate stop instead of
     * throwing {@link LinkageError} out of a lifecycle method.</p>
     */
    public int getTransitTunnelsCount() {
        try {
            return I2PD_JNI.getTransitTunnelsCount();
        } catch (RuntimeException | LinkageError e) {
            Log.e(TAG, "native transit-tunnel count unavailable", e);
            return 0;
        }
    }

    /**
     * Start a graceful shutdown: stop accepting transit tunnels and
     * give the remaining ones time to drain. Scheduling belongs to
     * RouterService so the eventual native stop is enqueued on its
     * worker; this wrapper owns only the state and the deadline.
     *
     * @return the delay that the caller must schedule, or {@code 0}
     *             when the stop was already performed immediately
     */
    public long beginGracefulShutdown(long delayMillis) {
        StateChange change = null;
        boolean stopImmediately = false;
        long scheduledDelay = 0L;
        synchronized (lock) {
            if (!state.isStartedOkay()) {
                stopImmediately = true;
            } else {
                long deadline = gracefulStopDeadlineMillis.get();
                if (deadline != 0L) {
                    return Math.max(0L, deadline - System.currentTimeMillis());
                }

                change = setStateLocked(State.gracefulShutdownInProgress);
                I2PD_JNI.stopAcceptingTunnels();

                long delay = Math.max(0L, delayMillis);
                if (delay == 0L || getTransitTunnelsCount() <= 0) {
                    stopImmediately = true;
                } else {
                    gracefulStopDeadlineMillis.set(System.currentTimeMillis() + delay);
                    scheduledDelay = delay;
                }
            }
        }
        notifyListeners(change);
        if (stopImmediately) {
            stopDaemon();
        }
        return scheduledDelay;
    }

    /**
     * Cancel a scheduled graceful shutdown and resume accepting transit
     * tunnels. Only a {@link State#gracefulShutdownInProgress} router
     * changes; the deadline is cleared either way.
     *
     * <p>The delayed native stop is scheduled by {@link RouterService},
     * so cancelling the deadline here is not enough on its own: the
     * service also drops its pending stop when it handles the cancel
     * command.</p>
     */
    public void cancelGracefulShutdown() {
        StateChange change = null;
        synchronized (lock) {
            cancelGracefulStopLocked();
            if (state == State.gracefulShutdownInProgress) {
                change = setStateLocked(State.startedOkay);
                I2PD_JNI.startAcceptingTunnels();
            }
        }
        notifyListeners(change);
    }

    public boolean isGracefulShutdownScheduled() {
        return gracefulStopDeadlineMillis.get() > 0L;
    }

    public long getGracefulStopRemainingMillis() {
        long deadline = gracefulStopDeadlineMillis.get();
        if (deadline == 0L) {
            return 0L;
        }
        return Math.max(0L, deadline - System.currentTimeMillis());
    }

    private void cancelGracefulStopLocked() {
        gracefulStopDeadlineMillis.set(0L);
    }

    private StateChange setState(State newState) {
        StateChange change;
        synchronized (lock) {
            change = setStateLocked(newState);
        }
        notifyListeners(change);
        return change;
    }

    private StateChange setStateLocked(State newState) {
        Objects.requireNonNull(newState, "newState");
        State oldState = state;
        if (oldState == newState) {
            return null;
        }
        ++leaseGeneration;
        state = newState;
        return new StateChange(oldState, newState, new ArrayList<>(stateUpdateListeners));
    }

    private void notifyListeners(StateChange change) {
        if (change == null) {
            return;
        }
        Log.d(TAG, "daemon state change: " + change.newState());
        for (StateUpdateListener listener : change.listeners()) {
            try {
                listener.daemonStateUpdate(change.oldState(), change.newState());
            } catch (Throwable tr) {
                Log.e(TAG, "exception in listener ignored", tr);
            }
        }
    }

    private void notifyNetworkState(boolean connected) {
        // Do not call into JNI before the daemon is up or after it
        // stopped.
        if (!state.isStartedOkay()) {
            return;
        }
        // The callback arrives on the main thread; hand the blocking
        // JNI call to the serial dispatcher described above. The state
        // is re-checked there so a queued update cannot reach a router
        // that has just stopped.
        try {
            networkStateExecutor.execute(() -> {
                if (!state.isStartedOkay()) {
                    return;
                }
                try {
                    I2PD_JNI.onNetworkStateChanged(connected);
                } catch (Throwable tr) {
                    Log.e(TAG, "native network state update failed", tr);
                }
            });
        } catch (RejectedExecutionException e) {
            Log.w(TAG, "network state update rejected after shutdown", e);
        }
    }

    private void registerNetworkCallback() {
        ConnectivityManager manager = connectivityManager;
        if (manager == null) {
            return;
        }
        synchronized (lock) {
            if (!state.isStartedOkay() || networkCallbackRegistered) {
                return;
            }
            try {
                manager.registerDefaultNetworkCallback(networkCallback);
                networkCallbackRegistered = true;
            } catch (RuntimeException e) {
                Log.w(TAG, "unable to register network callback", e);
            }
        }
    }

    private void unregisterNetworkCallback() {
        ConnectivityManager manager = connectivityManager;
        final boolean registered;
        synchronized (lock) {
            registered = networkCallbackRegistered;
            networkCallbackRegistered = false;
        }
        if (manager == null || !registered) {
            return;
        }
        try {
            manager.unregisterNetworkCallback(networkCallback);
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to unregister network callback", e);
        }
    }

    /*
     * Install a native session once, without enabling JSON-RPC or a web
     * listener.
     */
    private void prepareTorrentSession(File targetDir) throws IOException {
        if (targetDir == null) {
            throw new IOException("Router data directory unavailable");
        }
        synchronized (assetsLock) {
            File directory = new File(targetDir, "tunnels.d");
            if (!directory.exists() && !directory.mkdirs()) {
                throw new IOException("Unable to create tunnel configuration directory");
            }
            if (isSymbolicLink(directory) || !isInsideDataDir(targetDir, directory)) {
                throw new IOException("Unsafe torrent configuration directory");
            }
            // Piece storage stays app-private. SAF export/import
            // requires a separate bounded storage broker and is not
            // emulated with paths.
            File downloads = torrentStorage;
            if (!downloads.exists() && !downloads.mkdirs()) {
                throw new IOException("Unable to create torrent storage directory");
            }
            if (isSymbolicLink(downloads)) {
                throw new IOException("Unsafe torrent storage directory");
            }
            File config = new File(directory, "AndroidTorrents.conf");
            String content = "# Copyright (c) 2026, David Uhden Collado\n"
                    + "# SPDX-License-Identifier: BSD-3-Clause\n"
                    + "[AndroidTorrents]\ntype = torrents\nkeys = android-torrents.dat\n"
                    + "torrentsdir = " + downloads.getAbsolutePath() + "\ndht = true\n";
            java.io.FileDescriptor descriptor = null;
            try {
                int openFlags = android.system.OsConstants.O_CREAT
                        | android.system.OsConstants.O_EXCL | android.system.OsConstants.O_WRONLY
                        | android.system.OsConstants.O_NOFOLLOW
                        | android.system.OsConstants.O_CLOEXEC;
                descriptor = android.system.Os.open(config.getAbsolutePath(), openFlags, 0600);
                FileOutputStream output = new FileOutputStream(descriptor);
                descriptor = null;
                try (output) {
                    output.write(content.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                    output.getFD().sync();
                }
            } catch (android.system.ErrnoException existing) {
                if (existing.errno != android.system.OsConstants.EEXIST) {
                    throw new IOException("Unable to install torrent configuration", existing);
                }
                // Preserve user changes, including a deliberately
                // disabled session.
                try {
                    if (!android.system.OsConstants.S_ISREG(
                                android.system.Os.lstat(config.getAbsolutePath()).st_mode)) {
                        throw new IOException("Unsafe torrent configuration file", existing);
                    }
                } catch (android.system.ErrnoException error) {
                    throw new IOException("Unable to inspect torrent configuration", error);
                }
            } finally {
                if (descriptor != null) {
                    try {
                        android.system.Os.close(descriptor);
                    } catch (android.system.ErrnoException ignored) {
                        // Best effort after the stream is closed.
                    }
                }
            }
        }
    }

    private static boolean isSymbolicLink(File file) throws IOException {
        try {
            return android.system.OsConstants.S_ISLNK(
                    android.system.Os.lstat(file.getAbsolutePath()).st_mode);
        } catch (android.system.ErrnoException error) {
            throw new IOException("Unable to inspect torrent directory", error);
        }
    }

    /*
     * Install the bundled configuration and asset trees once per
     * application version.
     *
     * <p>{@code assets.ready} holding the current version name is the
     * marker. Existing files are never overwritten, so operator edits
     * survive an upgrade; only the regenerated {@code certificates}
     * tree is replaced. Asset failures are logged and leave a partial
     * tree instead of aborting the start. Runs on the daemon start
     * thread or on the caller of {@link #changeDataDir}.</p>
     */
    private void processAssets() {
        processAssets(dataDir);
    }

    private void processAssets(File targetDir) {
        if (targetDir == null) {
            Log.e(TAG, "Asset installation skipped: router data directory unavailable");
            return;
        }
        synchronized (assetsLock) {
            try {
                new BundledAssets(assetManager::list, assetManager::open)
                        .install(targetDir, BuildConfig.VERSION_NAME);
            } catch (IOException | SecurityException error) {
                Log.e(TAG, "Asset installation incomplete, will retry on next start", error);
            }
        }
    }

    private static boolean isInsideDataDir(File baseDir, File file) {
        if (baseDir == null || file == null) {
            return false;
        }
        try {
            String base = baseDir.getCanonicalPath();
            String candidate = file.getCanonicalPath();
            return candidate.equals(base) || candidate.startsWith(base + File.separator);
        } catch (IOException e) {
            return false;
        }
    }

    /*
     * Internal-first storage policy for router keys, configuration and
     * netDb. Fresh installs stay in app-internal storage. Existing
     * legacy external data is selected only after an owner check and
     * bounded tree validation, and is migrated with a synced staging
     * tree plus an atomic directory rename. On copy failure the
     * untouched external directory remains selected rather than
     * creating a second identity in internal storage.
     */
    static final class DataDirPolicy {
        static final String SNAPSHOT_NAME = ".open-i2pd-legacy-snapshot";
        static final String SNAPSHOT_TEMP_PREFIX = ".open-i2pd-snapshot-tmp-";
        static final String STAGING_PREFIX = ".open-i2pd-migrate-";
        static final String LOCK_NAME = ".open-i2pd-data-dir.lock";
        static final String TOMBSTONE_NAME = ".open-i2pd-cleanup";
        static final String SNAPSHOT_MAGIC = "openi2pd-legacy-snapshot-v1\n";
        static final Limits DEFAULT_LIMITS = new Limits(
                100_000, 256L * 1024L * 1024L, 32, 32L * 1024L * 1024L);
        private static final Object PROCESS_LOCK = new Object();

        record Limits(int maxEntries, long maxBytes, int maxDepth, long maxSnapshotBytes) {
            Limits {
                if (maxEntries <= 0 || maxBytes <= 0 || maxDepth <= 0
                        || maxSnapshotBytes <= 0) {
                    throw new IllegalArgumentException("invalid router data limits");
                }
            }
        }

        @FunctionalInterface
        interface OwnerCheck {
            boolean isOwnedByApp(Path path) throws IOException;
        }

        @FunctionalInterface
        interface Locker {
            LockHandle acquire(Path lockFile, OwnerCheck owner) throws IOException;
        }

        @FunctionalInterface
        interface LockHandle extends AutoCloseable {
            @Override
            void close() throws IOException;
        }

        @FunctionalInterface
        interface DataAction<T> {
            T run() throws IOException;
        }

        @FunctionalInterface
        interface CopyObserver {
            void beforeCopy(Path source) throws IOException;
        }

        @FunctionalInterface
        interface DeleteObserver {
            void beforeDelete(Path path) throws IOException;
        }

        record Selection(File dataDir, DataDirStatus status) {}

        private record EntryStamp(boolean directory, long size, String digest) {}

        private record TreeSnapshot(byte[] bytes, Map<String, EntryStamp> entries) {}

        static final class UnsafeDataException extends IOException {
            UnsafeDataException(String message) {
                super(message);
            }

            UnsafeDataException(String message, Throwable cause) {
                super(message, cause);
            }
        }

        private static final class Counter {
            long entries;
            long bytes;
        }

        private static final CopyObserver NO_COPY_OBSERVER = source -> {};
        private static final DeleteObserver NO_DELETE_OBSERVER = path -> {};

        private DataDirPolicy() {}

        static <T> T withLock(Path internalBase, OwnerCheck owner, Locker locker,
                DataAction<T> action) throws IOException {
            Objects.requireNonNull(owner, "owner");
            Objects.requireNonNull(locker, "locker");
            Objects.requireNonNull(action, "action");
            try {
                synchronized (PROCESS_LOCK) {
                    Path root = requireRoot(internalBase, "internal");
                    Path lockFile = root.resolve(LOCK_NAME);
                    try (LockHandle handle = locker.acquire(lockFile, owner)) {
                        return action.run();
                    }
                }
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException(
                        "router data directory lock or action failed", failure);
            }
        }

        static Locker androidLocker() {
            return DataDirPolicy::acquireChannelLock;
        }

        static Locker nioLocker() {
            return DataDirPolicy::acquireChannelLock;
        }

        /*
         * Cross-process lock using a writable FileChannel opened with
         * O_NOFOLLOW plus owner/regular validation. The lock file stays
         * app-internal; retaining it avoids unlink/recreate races.
         */
        private static LockHandle acquireChannelLock(Path lockFile, OwnerCheck owner)
                throws IOException {
            FileChannel channel = null;
            try {
                channel = FileChannel.open(lockFile,
                        StandardOpenOption.CREATE, StandardOpenOption.READ,
                        StandardOpenOption.WRITE, LinkOption.NOFOLLOW_LINKS);
                BasicFileAttributes attrs = Files.readAttributes(
                        lockFile, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
                if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                    throw new UnsafeDataException("unsafe router data lock file");
                }
                verifiedOwner(lockFile, owner);
                final FileChannel lockedChannel = channel;
                final FileLock lock = lockedChannel.lock();
                return () -> {
                    IOException failure = null;
                    try {
                        lock.release();
                    } catch (IOException error) {
                        failure = error;
                    }
                    try {
                        lockedChannel.close();
                    } catch (IOException error) {
                        if (failure == null) {
                            failure = error;
                        }
                    }
                    if (failure != null) {
                        throw failure;
                    }
                };
            } catch (UnsafeDataException unsafe) {
                closeChannelQuietly(channel);
                throw unsafe;
            } catch (IOException | RuntimeException failure) {
                closeChannelQuietly(channel);
                throw new UnsafeDataException(
                        "unable to open router data lock", failure);
            }
        }

        private static void closeChannelQuietly(FileChannel channel) {
            if (channel == null) {
                return;
            }
            try {
                channel.close();
            } catch (IOException ignored) {
                // Preserve the original coordination failure.
            }
        }

        static Selection resolve(Path internalBase, Path externalBase, OwnerCheck owner)
                throws IOException {
            return resolve(internalBase, externalBase, owner, DEFAULT_LIMITS);
        }

        static Selection resolve(Path internalBase, Path externalBase, OwnerCheck owner,
                Limits limits) throws IOException {
            Objects.requireNonNull(owner, "owner");
            Objects.requireNonNull(limits, "limits");
            try {
                Path internalRoot = requireRoot(internalBase, "internal");
                Path internalData = internalRoot.resolve(DATA_DIR_NAME);
                Path snapshotFile = internalRoot.resolve(SNAPSHOT_NAME);
                boolean internalExists = inspectDirectory(internalData, owner);
                Path externalData = null;
                boolean externalHasData = false;
                if (externalBase != null) {
                    Path externalRoot = requireRoot(externalBase, "external");
                    externalData = externalRoot.resolve(DATA_DIR_NAME);
                    if (inspectDirectory(externalData, owner)) {
                        externalHasData = hasEntries(externalData, limits);
                    }
                }
                boolean snapshotExists = inspectSnapshotFile(snapshotFile, owner, limits);
                if (internalExists) {
                    if (externalHasData) {
                        if (!snapshotExists || externalData == null) {
                            throw new UnsafeDataException(
                                    "both internal and legacy external router data directories contain data");
                        }
                        byte[] snapshotBytes = readSnapshotFile(snapshotFile, owner, limits);
                        TreeSnapshot current = snapshotTree(externalData, owner, limits);
                        if (!java.util.Arrays.equals(current.bytes(), snapshotBytes)) {
                            throw new UnsafeDataException(
                                    "legacy external router data changed after migration");
                        }
                    }
                    return new Selection(
                            internalData.toFile(), DataDirStatus.internalExisting);
                }
                if (externalHasData && externalData != null) {
                    validateTree(externalData, owner, limits);
                    return new Selection(
                            externalData.toFile(), DataDirStatus.legacyExternalFallback);
                }
                return new Selection(internalData.toFile(), DataDirStatus.internalFresh);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException(
                        "router data directory validation failed", failure);
            }
        }

        static Selection prepare(Path internalBase, Path externalBase, OwnerCheck owner)
                throws IOException {
            return prepare(internalBase, externalBase, owner, DEFAULT_LIMITS,
                    NO_COPY_OBSERVER, NO_DELETE_OBSERVER);
        }

        static Selection prepare(Path internalBase, Path externalBase, OwnerCheck owner,
                Limits limits, CopyObserver observer) throws IOException {
            return prepare(internalBase, externalBase, owner, limits, observer,
                    NO_DELETE_OBSERVER);
        }

        static Selection prepare(Path internalBase, Path externalBase, OwnerCheck owner,
                Limits limits, CopyObserver copyObserver, DeleteObserver deleteObserver)
                throws IOException {
            Objects.requireNonNull(owner, "owner");
            Objects.requireNonNull(limits, "limits");
            Objects.requireNonNull(copyObserver, "copyObserver");
            Objects.requireNonNull(deleteObserver, "deleteObserver");
            try {
                return prepareChecked(internalBase, externalBase, owner, limits,
                        copyObserver, deleteObserver);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException(
                        "router data directory preparation failed", failure);
            }
        }

        private static Selection prepareChecked(Path internalBase, Path externalBase,
                OwnerCheck owner, Limits limits, CopyObserver observer,
                DeleteObserver deleteObserver) throws IOException {
            Path internalRoot = requireRoot(internalBase, "internal");
            Path internalData = internalRoot.resolve(DATA_DIR_NAME);
            Path snapshotFile = internalRoot.resolve(SNAPSHOT_NAME);
            Path externalData = null;
            Path externalTombstone = null;
            if (externalBase != null) {
                Path externalRoot = requireRoot(externalBase, "external");
                externalData = externalRoot.resolve(DATA_DIR_NAME);
                externalTombstone = externalRoot.resolve(TOMBSTONE_NAME);
            }

            reclaimStaleStaging(internalRoot, owner, limits);
            boolean internalExists = inspectDirectory(internalData, owner);
            if (internalExists) {
                validateTree(internalData, owner, limits);
            }
            boolean snapshotExists = inspectSnapshotFile(snapshotFile, owner, limits);
            boolean externalExists = inspectDirectory(externalData, owner);
            boolean externalHasData = externalExists && hasEntries(externalData, limits);
            boolean tombstoneExists = inspectDirectory(externalTombstone, owner);
            boolean tombstoneHasData =
                    tombstoneExists && hasEntries(externalTombstone, limits);

            if (!internalExists) {
                if (snapshotExists) {
                    removeSnapshotFile(snapshotFile, owner, limits, internalRoot);
                    snapshotExists = false;
                }
                if (tombstoneExists) {
                    throw new UnsafeDataException(
                            "legacy cleanup tombstone exists without internal router data");
                }
                if (!externalHasData || externalData == null) {
                    return new Selection(internalData.toFile(), DataDirStatus.internalFresh);
                }
                return migrateLegacyExternal(internalRoot, internalData, externalData,
                        externalTombstone, snapshotFile, owner, limits, observer,
                        deleteObserver);
            }

            if (tombstoneExists && externalHasData) {
                throw new UnsafeDataException(
                        "legacy external router data and cleanup tombstone both exist");
            }
            if (tombstoneExists) {
                if (!snapshotExists) {
                    throw new UnsafeDataException(
                            "legacy cleanup tombstone exists without migration snapshot");
                }
                if (!tombstoneHasData) {
                    boolean cleaned = removeEmptyTombstone(
                            externalTombstone, owner, limits, deleteObserver);
                    if (!cleaned) {
                        return new Selection(internalData.toFile(),
                                DataDirStatus.migratedCleanupPending);
                    }
                    return finishSnapshotRemoval(snapshotFile, internalRoot, owner, limits,
                            internalData);
                }
                byte[] snapshotBytes = readSnapshotFile(snapshotFile, owner, limits);
                boolean cleaned = cleanupTombstoneVerified(externalTombstone, snapshotFile,
                        internalRoot, snapshotBytes, owner, limits, deleteObserver);
                return new Selection(internalData.toFile(),
                        cleaned ? DataDirStatus.internalExisting
                                : DataDirStatus.migratedCleanupPending);
            }
            if (externalHasData) {
                if (!snapshotExists) {
                    throw new UnsafeDataException(
                            "both internal and legacy external router data directories contain data");
                }
                byte[] snapshotBytes = readSnapshotFile(snapshotFile, owner, limits);
                boolean cleaned = cleanupVerifiedExternal(externalData, externalTombstone,
                        snapshotFile, internalRoot, snapshotBytes, owner, limits,
                        deleteObserver);
                return new Selection(internalData.toFile(),
                        cleaned ? DataDirStatus.internalExisting
                                : DataDirStatus.migratedCleanupPending);
            }
            if (snapshotExists) {
                return finishSnapshotRemoval(snapshotFile, internalRoot, owner, limits,
                        internalData);
            }
            return new Selection(internalData.toFile(), DataDirStatus.internalExisting);
        }

        private static Selection migrateLegacyExternal(Path internalRoot, Path internalData,
                Path externalData, Path externalTombstone, Path snapshotFile,
                OwnerCheck owner, Limits limits, CopyObserver observer,
                DeleteObserver deleteObserver) throws IOException {
            final TreeSnapshot snapshot;
            try {
                snapshot = snapshotTree(externalData, owner, limits);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                Log.w(TAG, "legacy router data validation failed", failure);
                validateTree(externalData, owner, limits);
                return new Selection(externalData.toFile(),
                        DataDirStatus.legacyExternalFallback);
            }

            Path staging = null;
            boolean sidecarWritten = false;
            boolean moved = false;
            try {
                staging = createStaging(internalRoot, owner);
                copyTree(externalData, staging, owner, limits, snapshot.entries(),
                        observer, new Counter(), 0, "");
                verifyTreeBytes(staging, snapshot.bytes(), owner, limits);
                syncTreeDirectories(staging);
                writeSnapshotAtomic(snapshotFile, snapshot.bytes(), owner, limits);
                sidecarWritten = true;
                verifyTreeBytes(externalData, snapshot.bytes(), owner, limits);
                try {
                    Files.move(staging, internalData, StandardCopyOption.ATOMIC_MOVE);
                } catch (AtomicMoveNotSupportedException unavailable) {
                    throw new IOException("atomic router data migration is unavailable",
                            unavailable);
                }
                staging = null;
                moved = true;
            } catch (UnsafeDataException unsafe) {
                if (!moved) {
                    deleteStagingQuietly(staging);
                    if (sidecarWritten) {
                        removeSnapshotQuietly(snapshotFile, owner, limits, internalRoot);
                    }
                    if (Files.exists(internalData, LinkOption.NOFOLLOW_LINKS)) {
                        throw new UnsafeDataException(
                                "internal router data directory appeared during migration",
                                unsafe);
                    }
                }
                throw unsafe;
            } catch (IOException failure) {
                if (!moved) {
                    deleteStagingQuietly(staging);
                    if (sidecarWritten) {
                        removeSnapshotQuietly(snapshotFile, owner, limits, internalRoot);
                    }
                    if (Files.exists(internalData, LinkOption.NOFOLLOW_LINKS)) {
                        throw new UnsafeDataException(
                                "internal router data directory appeared during migration",
                                failure);
                    }
                    Log.w(TAG, "legacy router data migration failed; revalidating external directory",
                            failure);
                    validateTree(externalData, owner, limits);
                    return new Selection(externalData.toFile(),
                            DataDirStatus.legacyExternalFallback);
                }
                throw new UnsafeDataException(
                        "router data migration failed after committing internal data", failure);
            } finally {
                if (staging != null) {
                    deleteStagingQuietly(staging);
                }
            }

            try {
                syncDirectoryOrThrow(internalRoot);
            } catch (IOException failure) {
                Log.w(TAG, "internal router data directory sync failed; skipping legacy cleanup",
                        failure);
                return new Selection(internalData.toFile(),
                        DataDirStatus.migratedCleanupPending);
            }
            boolean cleaned = cleanupVerifiedExternal(externalData, externalTombstone,
                    snapshotFile, internalRoot, snapshot.bytes(), owner, limits,
                    deleteObserver);
            return new Selection(internalData.toFile(),
                    cleaned ? DataDirStatus.migrated
                            : DataDirStatus.migratedCleanupPending);
        }

        private static Selection finishSnapshotRemoval(Path snapshotFile, Path internalRoot,
                OwnerCheck owner, Limits limits, Path internalData) throws IOException {
            try {
                removeSnapshotFile(snapshotFile, owner, limits, internalRoot);
                return new Selection(internalData.toFile(), DataDirStatus.internalExisting);
            } catch (IOException failure) {
                Log.w(TAG, "unable to remove router migration snapshot marker", failure);
                return new Selection(internalData.toFile(),
                        DataDirStatus.migratedCleanupPending);
            }
        }

        private static boolean cleanupVerifiedExternal(Path externalData, Path externalTombstone,
                Path snapshotFile, Path internalRoot, byte[] snapshotBytes,
                OwnerCheck owner, Limits limits, DeleteObserver deleteObserver)
                throws IOException {
            TreeSnapshot current;
            try {
                current = snapshotTree(externalData, owner, limits);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw new UnsafeDataException(
                        "unable to verify legacy external router data", failure);
            }
            if (!java.util.Arrays.equals(current.bytes(), snapshotBytes)) {
                throw new UnsafeDataException(
                        "legacy external router data changed after migration");
            }
            try {
                syncDirectoryOrThrow(internalRoot);
            } catch (IOException failure) {
                Log.w(TAG, "internal router data directory sync failed; skipping cleanup",
                        failure);
                return false;
            }
            if (externalTombstone == null) {
                return false;
            }
            if (Files.exists(externalTombstone, LinkOption.NOFOLLOW_LINKS)) {
                throw new UnsafeDataException(
                        "legacy cleanup tombstone already exists before rename");
            }
            try {
                Files.move(externalData, externalTombstone, StandardCopyOption.ATOMIC_MOVE);
            } catch (IOException failure) {
                Log.w(TAG, "unable to rename legacy external router data for cleanup", failure);
                return false;
            }
            try {
                syncDirectoryOrThrow(externalTombstone.getParent());
            } catch (IOException failure) {
                Log.w(TAG, "legacy cleanup rename was not durable; keeping keys", failure);
                return false;
            }
            final TreeSnapshot tombstoneSnapshot;
            try {
                tombstoneSnapshot = snapshotTree(externalTombstone, owner, limits);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw new UnsafeDataException(
                        "unable to verify legacy cleanup tree", failure);
            }
            if (!java.util.Arrays.equals(tombstoneSnapshot.bytes(), snapshotBytes)) {
                throw new UnsafeDataException(
                        "legacy cleanup tree changed after rename");
            }
            try {
                deleteTree(externalTombstone, owner, limits, deleteObserver);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                Log.w(TAG, "legacy external router data cleanup incomplete", failure);
                return false;
            }
            try {
                syncDirectoryOrThrow(externalTombstone.getParent());
            } catch (IOException failure) {
                Log.w(TAG, "legacy cleanup deletion was not durable; keeping marker", failure);
                return false;
            }
            try {
                removeSnapshotFile(snapshotFile, owner, limits, internalRoot);
            } catch (IOException failure) {
                Log.w(TAG, "unable to remove router migration snapshot marker", failure);
                return false;
            }
            return true;
        }

        private static boolean cleanupTombstoneVerified(Path tombstone, Path snapshotFile,
                Path internalRoot, byte[] snapshotBytes, OwnerCheck owner, Limits limits,
                DeleteObserver deleteObserver) throws IOException {
            final TreeSnapshot current;
            try {
                current = snapshotTree(tombstone, owner, limits);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw new UnsafeDataException(
                        "unable to verify legacy cleanup tombstone", failure);
            }
            if (!isSnapshotSubset(current.entries(), parseSnapshot(snapshotBytes, limits))) {
                throw new UnsafeDataException(
                        "legacy cleanup tombstone changed after migration");
            }
            try {
                syncDirectoryOrThrow(internalRoot);
            } catch (IOException failure) {
                Log.w(TAG, "internal router data directory sync failed; skipping cleanup",
                        failure);
                return false;
            }
            try {
                deleteTree(tombstone, owner, limits, deleteObserver);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                Log.w(TAG, "legacy cleanup tombstone removal incomplete", failure);
                return false;
            }
            try {
                syncDirectoryOrThrow(tombstone.getParent());
            } catch (IOException failure) {
                Log.w(TAG, "legacy cleanup tombstone deletion was not durable; keeping marker",
                        failure);
                return false;
            }
            try {
                removeSnapshotFile(snapshotFile, owner, limits, internalRoot);
            } catch (IOException failure) {
                Log.w(TAG, "unable to remove router migration snapshot marker", failure);
                return false;
            }
            return true;
        }

        private static boolean removeEmptyTombstone(Path tombstone, OwnerCheck owner,
                Limits limits, DeleteObserver deleteObserver) {
            try {
                deleteTree(tombstone, owner, limits, deleteObserver);
                syncDirectoryOrThrow(tombstone.getParent());
                return true;
            } catch (IOException | RuntimeException failure) {
                Log.w(TAG, "empty legacy cleanup tombstone removal failed", failure);
                return false;
            }
        }

        private static Path requireRoot(Path base, String label) throws IOException {
            if (base == null) {
                throw new UnsafeDataException(label + " storage root is unavailable");
            }
            try {
                Path root = base.toFile().getCanonicalFile().toPath();
                if (!Files.isDirectory(root, LinkOption.NOFOLLOW_LINKS)) {
                    throw new UnsafeDataException(label + " storage root is unavailable");
                }
                return root;
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException(label + " storage root is unavailable", failure);
            }
        }

        private static boolean inspectDirectory(Path dataDir, OwnerCheck owner)
                throws IOException {
            if (dataDir == null || !Files.exists(dataDir, LinkOption.NOFOLLOW_LINKS)) {
                return false;
            }
            BasicFileAttributes attrs = readAttrs(dataDir);
            if (attrs.isSymbolicLink() || !attrs.isDirectory()) {
                throw new UnsafeDataException(
                        "router data directory is not a regular directory");
            }
            verifiedOwner(dataDir, owner);
            return true;
        }

        private static boolean hasEntries(Path directory, Limits limits) throws IOException {
            Objects.requireNonNull(limits, "limits");
            try (DirectoryStream<Path> children = Files.newDirectoryStream(directory)) {
                try {
                    return children.iterator().hasNext();
                } catch (RuntimeException failure) {
                    throw new UnsafeDataException(
                            "unable to inspect router data directory", failure);
                }
            } catch (IOException failure) {
                throw new UnsafeDataException(
                        "unable to inspect router data directory", failure);
            }
        }

        private static List<Path> listChildren(Path directory) throws IOException {
            List<Path> children = new ArrayList<>();
            try (DirectoryStream<Path> stream = Files.newDirectoryStream(directory)) {
                for (Path child : stream) {
                    children.add(child);
                }
            } catch (RuntimeException failure) {
                throw new UnsafeDataException(
                        "unable to list router data directory", failure);
            } catch (IOException failure) {
                throw new UnsafeDataException(
                        "unable to list router data directory", failure);
            }
            children.sort(Comparator.comparing(path -> path.getFileName().toString()));
            return children;
        }

        private static BasicFileAttributes readAttrs(Path path) throws IOException {
            try {
                return Files.readAttributes(
                        path, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException("unable to inspect router data", failure);
            }
        }

        private static void verifiedOwner(Path path, OwnerCheck owner) throws IOException {
            final boolean owned;
            try {
                owned = owner.isOwnedByApp(path);
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException(
                        "unable to verify router data owner", failure);
            }
            if (!owned) {
                throw new UnsafeDataException(
                        "router data is not owned by this application");
            }
        }

        private static boolean inspectSnapshotFile(
                Path snapshotFile, OwnerCheck owner, Limits limits) throws IOException {
            if (!Files.exists(snapshotFile, LinkOption.NOFOLLOW_LINKS)) {
                return false;
            }
            BasicFileAttributes attrs = readAttrs(snapshotFile);
            if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                throw new UnsafeDataException(
                        "router migration snapshot is not a regular file");
            }
            verifiedOwner(snapshotFile, owner);
            if (attrs.size() < 0L || attrs.size() > limits.maxSnapshotBytes()) {
                throw new UnsafeDataException(
                        "router migration snapshot exceeds size limit");
            }
            return true;
        }

        private static byte[] readSnapshotFile(
                Path snapshotFile, OwnerCheck owner, Limits limits) throws IOException {
            byte[] bytes = readBoundedFile(
                    snapshotFile, owner, limits.maxSnapshotBytes(), "migration snapshot");
            byte[] magic = SNAPSHOT_MAGIC.getBytes(
                    java.nio.charset.StandardCharsets.US_ASCII);
            if (bytes.length < magic.length) {
                throw new UnsafeDataException("invalid router migration snapshot");
            }
            for (int i = 0; i < magic.length; i++) {
                if (bytes[i] != magic[i]) {
                    throw new UnsafeDataException("invalid router migration snapshot");
                }
            }
            return bytes;
        }

        private static Map<String, EntryStamp> parseSnapshot(byte[] bytes, Limits limits)
                throws IOException {
            if (bytes == null) {
                throw new UnsafeDataException("missing router migration snapshot");
            }
            String text = new String(
                    bytes, java.nio.charset.StandardCharsets.US_ASCII);
            if (!text.startsWith(SNAPSHOT_MAGIC)) {
                throw new UnsafeDataException("invalid router migration snapshot");
            }
            String body = text.substring(SNAPSHOT_MAGIC.length());
            if (body.isEmpty() || !body.endsWith("\n")) {
                throw new UnsafeDataException("invalid router migration snapshot");
            }
            String[] lines = body.substring(0, body.length() - 1).split("\n", -1);
            if (lines.length == 0 || lines.length > limits.maxEntries()) {
                throw new UnsafeDataException("invalid router migration snapshot");
            }
            Map<String, EntryStamp> entries = new HashMap<>();
            for (String line : lines) {
                if (line.isEmpty()) {
                    throw new UnsafeDataException("invalid router migration snapshot line");
                }
                final String encoded;
                final EntryStamp stamp;
                if (line.startsWith("D ")) {
                    encoded = line.substring(2);
                    stamp = new EntryStamp(true, 0L, "");
                } else if (line.startsWith("F ")) {
                    String[] parts = line.split(" ", 4);
                    if (parts.length != 4 || parts[1].isEmpty() || parts[2].isEmpty()
                            || parts[3].isEmpty()) {
                        throw new UnsafeDataException("invalid router migration snapshot file");
                    }
                    final long size;
                    try {
                        size = Long.parseLong(parts[1]);
                    } catch (NumberFormatException malformed) {
                        throw new UnsafeDataException(
                                "invalid router migration snapshot size", malformed);
                    }
                    if (size < 0L || size > limits.maxBytes()) {
                        throw new UnsafeDataException("invalid router migration snapshot size");
                    }
                    if (!parts[2].matches("[0-9a-f]{64}")) {
                        throw new UnsafeDataException("invalid router migration snapshot digest");
                    }
                    encoded = parts[3];
                    stamp = new EntryStamp(false, size, parts[2]);
                } else {
                    throw new UnsafeDataException("invalid router migration snapshot entry");
                }
                if (encoded.isEmpty()) {
                    throw new UnsafeDataException("invalid router migration snapshot path");
                }
                final String relative;
                try {
                    relative = new String(Base64.getUrlDecoder().decode(encoded),
                            java.nio.charset.StandardCharsets.UTF_8);
                } catch (IllegalArgumentException malformed) {
                    throw new UnsafeDataException(
                            "invalid router migration snapshot path", malformed);
                }
                if (relative.isEmpty() || entries.put(relative, stamp) != null) {
                    throw new UnsafeDataException("invalid router migration snapshot path");
                }
            }
            return entries;
        }

        private static boolean isSnapshotSubset(
                Map<String, EntryStamp> current, Map<String, EntryStamp> expected) {
            if (current == null || expected == null || current.isEmpty()) {
                return false;
            }
            for (Map.Entry<String, EntryStamp> item : current.entrySet()) {
                EntryStamp allowed = expected.get(item.getKey());
                if (allowed == null) {
                    return false;
                }
                EntryStamp actual = item.getValue();
                if (actual == null || actual.directory() != allowed.directory()) {
                    return false;
                }
                if (!actual.directory()
                        && (actual.size() != allowed.size()
                                || !actual.digest().equals(allowed.digest()))) {
                    return false;
                }
            }
            return true;
        }

        private static byte[] readBoundedFile(Path file, OwnerCheck owner, long maxBytes,
                String label) throws IOException {
            BasicFileAttributes attrs = readAttrs(file);
            if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                throw new UnsafeDataException(label + " is not a regular file");
            }
            verifiedOwner(file, owner);
            if (attrs.size() < 0L || attrs.size() > maxBytes) {
                throw new UnsafeDataException(label + " exceeds size limit");
            }
            long total = 0L;
            byte[] buffer = new byte[8192];
            java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
            try (InputStream input = Files.newInputStream(file, LinkOption.NOFOLLOW_LINKS)) {
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (count <= 0 || count > buffer.length) {
                        throw new UnsafeDataException(label + " read count invalid");
                    }
                    total += count;
                    if (total > maxBytes) {
                        throw new UnsafeDataException(label + " exceeds size limit");
                    }
                    output.write(buffer, 0, count);
                }
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException("unable to read " + label, failure);
            }
            if (total != attrs.size()) {
                throw new UnsafeDataException(label + " changed during read");
            }
            return output.toByteArray();
        }

        private static void writeSnapshotAtomic(Path snapshotFile, byte[] bytes,
                OwnerCheck owner, Limits limits) throws IOException {
            if (bytes.length > limits.maxSnapshotBytes()) {
                throw new UnsafeDataException("router migration snapshot exceeds limit");
            }
            Path temporary = null;
            try {
                temporary = Files.createTempFile(
                        snapshotFile.getParent(), SNAPSHOT_TEMP_PREFIX, ".tmp");
                BasicFileAttributes attrs = readAttrs(temporary);
                if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                    throw new UnsafeDataException("unsafe migration snapshot temporary");
                }
                verifiedOwner(temporary, owner);
                try (FileOutputStream output = new FileOutputStream(temporary.toFile())) {
                    output.write(bytes);
                    output.flush();
                    output.getFD().sync();
                }
                try {
                    Files.move(temporary, snapshotFile, StandardCopyOption.ATOMIC_MOVE);
                } catch (AtomicMoveNotSupportedException unavailable) {
                    throw new IOException(
                            "atomic router migration snapshot rename is unavailable",
                            unavailable);
                }
                temporary = null;
                syncDirectoryOrThrow(snapshotFile.getParent());
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException(
                        "unable to persist router migration snapshot", failure);
            } finally {
                if (temporary != null) {
                    try {
                        Files.deleteIfExists(temporary);
                    } catch (IOException | RuntimeException ignored) {
                        // Best effort before the next stale-staging reclaim.
                    }
                }
            }
        }

        private static void removeSnapshotFile(Path snapshotFile, OwnerCheck owner,
                Limits limits, Path internalRoot) throws IOException {
            if (!Files.exists(snapshotFile, LinkOption.NOFOLLOW_LINKS)) {
                return;
            }
            BasicFileAttributes attrs = readAttrs(snapshotFile);
            if (attrs.isSymbolicLink() || !attrs.isRegularFile()) {
                throw new UnsafeDataException(
                        "router migration snapshot is not a regular file");
            }
            verifiedOwner(snapshotFile, owner);
            if (attrs.size() < 0L || attrs.size() > limits.maxSnapshotBytes()) {
                throw new UnsafeDataException(
                        "router migration snapshot exceeds size limit");
            }
            try {
                Files.delete(snapshotFile);
                syncDirectoryOrThrow(internalRoot);
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException(
                        "unable to remove router migration snapshot", failure);
            }
        }

        private static void removeSnapshotQuietly(Path snapshotFile, OwnerCheck owner,
                Limits limits, Path internalRoot) {
            try {
                removeSnapshotFile(snapshotFile, owner, limits, internalRoot);
            } catch (IOException | RuntimeException failure) {
                Log.w(TAG, "unable to remove stale router migration snapshot", failure);
            }
        }

        private static void reclaimStaleStaging(
                Path internalRoot, OwnerCheck owner, Limits limits) throws IOException {
            boolean changed = false;
            for (Path child : listChildren(internalRoot)) {
                String name = child.getFileName().toString();
                if (!name.startsWith(STAGING_PREFIX)
                        && !name.startsWith(SNAPSHOT_TEMP_PREFIX)) {
                    continue;
                }
                BasicFileAttributes attrs = readAttrs(child);
                if (attrs.isSymbolicLink()) {
                    throw new UnsafeDataException("unsafe stale migration entry");
                }
                if (attrs.isDirectory()) {
                    validateTree(child, owner, limits);
                    deleteTree(child, owner, limits);
                } else if (attrs.isRegularFile()) {
                    verifiedOwner(child, owner);
                    if (attrs.size() < 0L || attrs.size() > limits.maxBytes()) {
                        throw new UnsafeDataException(
                                "stale migration entry exceeds size limit");
                    }
                    try {
                        Files.delete(child);
                    } catch (IOException | RuntimeException failure) {
                        throw new UnsafeDataException(
                                "unable to reclaim stale migration entry", failure);
                    }
                } else {
                    throw new UnsafeDataException("unsafe stale migration entry type");
                }
                changed = true;
            }
            if (changed) {
                try {
                    syncDirectoryOrThrow(internalRoot);
                } catch (IOException failure) {
                    throw new UnsafeDataException(
                            "unable to sync reclaimed migration staging", failure);
                }
            }
        }

        private static void validateTree(Path root, OwnerCheck owner, Limits limits)
                throws IOException {
            validateEntry(root, owner, new Counter(), 0, limits);
        }

        private static void validateEntry(Path path, OwnerCheck owner, Counter counter,
                int depth, Limits limits) throws IOException {
            BasicFileAttributes attrs = checkedAttributes(path, owner, counter, depth, limits);
            if (attrs.isDirectory()) {
                for (Path child : listChildren(path)) {
                    validateEntry(child, owner, counter, depth + 1, limits);
                }
                return;
            }
            counter.bytes += attrs.size();
            if (counter.bytes < 0L || counter.bytes > limits.maxBytes()) {
                throw new UnsafeDataException("router data exceeds maximum size");
            }
        }

        private static BasicFileAttributes checkedAttributes(Path path, OwnerCheck owner,
                Counter counter, int depth, Limits limits) throws IOException {
            if (depth > limits.maxDepth()) {
                throw new UnsafeDataException("router data exceeds maximum depth");
            }
            counter.entries++;
            if (counter.entries > limits.maxEntries()) {
                throw new UnsafeDataException("router data exceeds maximum entry count");
            }
            BasicFileAttributes attrs = readAttrs(path);
            if (attrs.isSymbolicLink()) {
                throw new UnsafeDataException("router data contains a symbolic link");
            }
            verifiedOwner(path, owner);
            if (!attrs.isDirectory() && !attrs.isRegularFile()) {
                throw new UnsafeDataException(
                        "router data contains an unsupported file type");
            }
            if (attrs.isRegularFile()
                    && (attrs.size() < 0L || attrs.size() > limits.maxBytes())) {
                throw new UnsafeDataException("router data exceeds maximum size");
            }
            return attrs;
        }

        static byte[] snapshotForTest(Path root, OwnerCheck owner, Limits limits)
                throws IOException {
            return snapshotTree(root, owner, limits).bytes();
        }

        private static TreeSnapshot snapshotTree(
                Path root, OwnerCheck owner, Limits limits) throws IOException {
            Map<String, EntryStamp> entries = new HashMap<>();
            java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
            output.write(SNAPSHOT_MAGIC.getBytes(
                    java.nio.charset.StandardCharsets.US_ASCII));
            snapshotEntry(root, root, owner, limits, new Counter(), 0, entries, output);
            if (output.size() > limits.maxSnapshotBytes()) {
                throw new UnsafeDataException("router data snapshot exceeds maximum size");
            }
            return new TreeSnapshot(output.toByteArray(), entries);
        }

        private static void snapshotEntry(Path root, Path path, OwnerCheck owner,
                Limits limits, Counter counter, int depth, Map<String, EntryStamp> entries,
                java.io.ByteArrayOutputStream output) throws IOException {
            BasicFileAttributes attrs = checkedAttributes(path, owner, counter, depth, limits);
            String relative = relativePath(root, path);
            String encoded = Base64.getUrlEncoder().withoutPadding().encodeToString(
                    relative.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            if (attrs.isDirectory()) {
                entries.put(relative, new EntryStamp(true, 0L, ""));
                writeAscii(output, "D " + encoded + "\n");
                for (Path child : listChildren(path)) {
                    snapshotEntry(root, child, owner, limits, counter, depth + 1,
                            entries, output);
                }
            } else {
                String digest = hashFile(path, attrs, limits, counter);
                entries.put(relative, new EntryStamp(false, attrs.size(), digest));
                writeAscii(output, "F " + attrs.size() + " " + digest + " " + encoded + "\n");
            }
            if (output.size() > limits.maxSnapshotBytes()) {
                throw new UnsafeDataException("router data snapshot exceeds maximum size");
            }
        }

        private static void writeAscii(java.io.ByteArrayOutputStream output, String line)
                throws IOException {
            output.write(line.getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        }

        private static String relativePath(Path root, Path path) {
            String value = root.relativize(path).toString();
            if (File.separatorChar != '/') {
                value = value.replace(File.separatorChar, '/');
            }
            return value.isEmpty() ? "." : value;
        }

        private static String hashFile(Path path, BasicFileAttributes attrs,
                Limits limits, Counter counter) throws IOException {
            final MessageDigest digest;
            try {
                digest = MessageDigest.getInstance("SHA-256");
            } catch (NoSuchAlgorithmException unavailable) {
                throw new UnsafeDataException("SHA-256 unavailable", unavailable);
            }
            long total = 0L;
            byte[] buffer = new byte[8192];
            try (InputStream input = Files.newInputStream(path, LinkOption.NOFOLLOW_LINKS)) {
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (count <= 0 || count > buffer.length) {
                        throw new UnsafeDataException("router data read count invalid");
                    }
                    digest.update(buffer, 0, count);
                    total += count;
                    counter.bytes += count;
                    if (total > limits.maxBytes() || counter.bytes < 0L
                            || counter.bytes > limits.maxBytes()) {
                        throw new UnsafeDataException("router data exceeds maximum size");
                    }
                }
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException("unable to read router data", failure);
            }
            if (total != attrs.size()) {
                throw new IOException("router data changed during validation");
            }
            return hex(digest.digest());
        }

        private static String hex(byte[] bytes) {
            StringBuilder result = new StringBuilder(bytes.length * 2);
            for (byte value : bytes) {
                result.append(Character.forDigit((value >>> 4) & 0x0f, 16));
                result.append(Character.forDigit(value & 0x0f, 16));
            }
            return result.toString();
        }

        private static void verifyTreeBytes(Path root, byte[] expected,
                OwnerCheck owner, Limits limits) throws IOException {
            TreeSnapshot current = snapshotTree(root, owner, limits);
            if (!java.util.Arrays.equals(current.bytes(), expected)) {
                throw new IOException("router data changed during migration");
            }
        }

        private static Path createStaging(Path internalRoot, OwnerCheck owner)
                throws IOException {
            Path staging;
            try {
                staging = Files.createTempDirectory(internalRoot, STAGING_PREFIX);
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException("unable to create migration staging", failure);
            }
            try {
                BasicFileAttributes attrs = readAttrs(staging);
                if (attrs.isSymbolicLink() || !attrs.isDirectory()) {
                    throw new UnsafeDataException("unsafe migration staging directory");
                }
                verifiedOwner(staging, owner);
                return staging;
            } catch (IOException failure) {
                deleteStagingQuietly(staging);
                throw failure;
            }
        }

        private static void copyTree(Path sourceDir, Path targetDir,
                OwnerCheck owner, Limits limits, Map<String, EntryStamp> expected,
                CopyObserver observer, Counter counter, int depth, String prefix)
                throws IOException {
            for (Path child : listChildren(sourceDir)) {
                BasicFileAttributes attrs =
                        checkedAttributes(child, owner, counter, depth + 1, limits);
                String name = child.getFileName().toString();
                if (name.isEmpty() || name.equals(".") || name.equals("..")) {
                    throw new UnsafeDataException("invalid router data name");
                }
                String relative = prefix.isEmpty() ? name : prefix + "/" + name;
                EntryStamp stamp = expected.get(relative);
                if (stamp == null || stamp.directory() != attrs.isDirectory()) {
                    throw new IOException("router data changed during copy");
                }
                Path target = targetDir.resolve(name);
                if (attrs.isDirectory()) {
                    try {
                        Files.createDirectory(target);
                    } catch (IOException failure) {
                        throw failure;
                    } catch (RuntimeException failure) {
                        throw new UnsafeDataException(
                                "unable to create migration directory", failure);
                    }
                    copyTree(child, target, owner, limits, expected,
                            observer, counter, depth + 1, relative);
                } else {
                    observer.beforeCopy(child);
                    copyFile(child, target, attrs, stamp, limits, counter);
                }
            }
        }

        private static void copyFile(Path source, Path target, BasicFileAttributes attrs,
                EntryStamp stamp, Limits limits, Counter counter) throws IOException {
            if (Files.exists(target, LinkOption.NOFOLLOW_LINKS)) {
                throw new IOException("duplicate router data target");
            }
            if (stamp == null || stamp.directory()
                    || stamp.size() != attrs.size()) {
                throw new IOException("router data changed during copy");
            }
            final MessageDigest digest;
            try {
                digest = MessageDigest.getInstance("SHA-256");
            } catch (NoSuchAlgorithmException unavailable) {
                throw new UnsafeDataException("SHA-256 unavailable", unavailable);
            }
            long copied = 0L;
            try (InputStream input = Files.newInputStream(source, LinkOption.NOFOLLOW_LINKS);
                    FileOutputStream output = new FileOutputStream(target.toFile())) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (count <= 0 || count > buffer.length) {
                        throw new UnsafeDataException("router data read count invalid");
                    }
                    copied += count;
                    counter.bytes += count;
                    if (copied > limits.maxBytes() || counter.bytes < 0L
                            || counter.bytes > limits.maxBytes()) {
                        throw new UnsafeDataException("router data exceeds maximum size");
                    }
                    digest.update(buffer, 0, count);
                    output.write(buffer, 0, count);
                }
                output.flush();
                output.getFD().sync();
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException failure) {
                throw failure;
            } catch (RuntimeException failure) {
                throw new UnsafeDataException("unable to copy router data", failure);
            }
            if (copied != attrs.size() || copied != stamp.size()
                    || !hex(digest.digest()).equals(stamp.digest())) {
                throw new IOException("router data changed during copy");
            }
        }

        private static void syncTreeDirectories(Path directory) throws IOException {
            BasicFileAttributes attrs = readAttrs(directory);
            if (attrs.isSymbolicLink() || !attrs.isDirectory()) {
                throw new UnsafeDataException("unsafe migration staging directory");
            }
            for (Path child : listChildren(directory)) {
                BasicFileAttributes childAttrs = readAttrs(child);
                if (childAttrs.isSymbolicLink()) {
                    throw new UnsafeDataException("unsafe migration staging entry");
                }
                if (childAttrs.isDirectory()) {
                    syncTreeDirectories(child);
                } else if (!childAttrs.isRegularFile()) {
                    throw new UnsafeDataException("unsafe migration staging entry type");
                }
            }
            syncDirectoryOrThrow(directory);
        }

        private static void syncDirectoryOrThrow(Path directory) throws IOException {
            try (FileChannel channel = FileChannel.open(directory, StandardOpenOption.READ)) {
                channel.force(true);
            } catch (IOException | RuntimeException failure) {
                throw new IOException("unable to sync router data directory", failure);
            }
        }

        private static void deleteTree(Path root, OwnerCheck owner, Limits limits)
                throws IOException {
            deleteTree(root, owner, limits, NO_DELETE_OBSERVER);
        }

        private static void deleteTree(Path root, OwnerCheck owner, Limits limits,
                DeleteObserver observer) throws IOException {
            Objects.requireNonNull(observer, "observer");
            deleteEntry(root, owner, new Counter(), 0, limits, observer);
        }

        private static void deleteEntry(Path path, OwnerCheck owner, Counter counter,
                int depth, Limits limits, DeleteObserver observer) throws IOException {
            BasicFileAttributes attrs = checkedAttributes(path, owner, counter, depth, limits);
            if (attrs.isDirectory()) {
                for (Path child : listChildren(path)) {
                    deleteEntry(child, owner, counter, depth + 1, limits, observer);
                }
            }
            observer.beforeDelete(path);
            try {
                Files.delete(path);
            } catch (UnsafeDataException unsafe) {
                throw unsafe;
            } catch (IOException | RuntimeException failure) {
                throw new UnsafeDataException("unable to delete router data entry", failure);
            }
        }

        private static void deleteStagingQuietly(Path staging) {
            if (staging == null) {
                return;
            }
            try {
                if (!Files.exists(staging, LinkOption.NOFOLLOW_LINKS)) {
                    return;
                }
                deleteStagingEntry(staging);
            } catch (IOException | RuntimeException failure) {
                Log.w(TAG, "unable to remove migration staging directory", failure);
            }
        }

        private static void deleteStagingEntry(Path path) throws IOException {
            BasicFileAttributes attrs = readAttrs(path);
            if (attrs.isSymbolicLink()) {
                throw new UnsafeDataException("unsafe migration staging entry");
            }
            if (attrs.isDirectory()) {
                for (Path child : listChildren(path)) {
                    deleteStagingEntry(child);
                }
            }
            Files.deleteIfExists(path);
        }
    }

}
