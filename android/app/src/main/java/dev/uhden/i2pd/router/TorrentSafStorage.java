/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 * openi2pd: bounded SAF Binder client and persisted torrent grants.
 */
package dev.uhden.i2pd.router;

import android.app.Application;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.net.Uri;
import android.os.IBinder;
import android.provider.DocumentsContract;
import java.util.List;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/*
 * Client-side SAF capability registry and Binder adapter for torrent
 * payloads. Local root and file IDs survive a broker replacement, while
 * the remote IDs cached in each entry are valid only for one client
 * binding generation. Paths remain relative to an authorized tree and
 * are resolved by the broker.
 *
 * <p>Binder transactions use a bounded worker queue and typed
 * fallbacks. Calls that can wait for a binding or a provider belong on
 * a worker thread; the main-thread binding check returns unavailable
 * rather than waiting.</p>
 */
final class TorrentSafStorage {
    private static final Object lock = new Object();
    // Independent of Binder capability state. Grant mutation never
    // holds the broker lock across framework calls or preference IO.
    private static final TorrentSafGrantLeases temporaryGrants = new TorrentSafGrantLeases();
    private static final MappingAuthority mappingAuthority =
            new MappingAuthority(temporaryGrants::drain);

    /*
     * One process-local grant mutation. Contention and reentrant calls
     * are rejected rather than waiting on a provider that might call
     * back into the application. No callback may extend this authority
     * beyond the synchronous action.
     */
    static final class MappingAuthority {
        private final java.util.concurrent.locks.ReentrantLock mutex =
                new java.util.concurrent.locks.ReentrantLock();
        private final Runnable maintenance;
        // A failed commit can still change the in-memory map. Keep
        // the affected key fenced until process restart. A subsequent
        // write could flush the entire ambiguous map to disk, and
        // lease cleanup could revoke a still-needed grant.
        private String uncertainKey;

        synchronized<T> T read(String key, T unavailable, java.util.function.Supplier<T> lookup) {
            if (uncertainKey != null && (key == null || uncertainKey.equals(key)))
                return unavailable;
            return lookup.get();
        }

        // The native probe holds the mapping lease. Keep framework
        // permission IPC outside this monitor and verify the same URI
        // is still visible before allowing the document operation.
        boolean matches(String key, boolean documents, java.util.function.Supplier<String> lookup,
                java.util.function.Predicate<String> readable) {
            try {
                String uri = read(key, "", lookup);
                if (!documents)
                    return uri == null;
                return uri != null && !uri.isEmpty() && readable.test(uri)
                        && uri.equals(read(key, "", lookup));
            } catch (RuntimeException unavailable) {
                return false;
            }
        }

        // A provider can outlive the requesting service. Before commit,
        // release only the new modes from this attempt. After commit
        // starts, its in-memory or durable outcome may be uncertain.
        boolean publishSelection(String key, java.util.function.BooleanSupplier approved,
                java.util.function.BooleanSupplier save, Runnable invalidate, Runnable rollback) {
            boolean committing = false;
            try {
                if (!approved.getAsBoolean())
                    return false;
                committing = true;
                return commit(key, save, invalidate);
            } finally {
                if (!committing)
                    rollback.run();
            }
        }

        // Readers may hold the broker lock. Never hold this monitor
        // across a commit or while acquiring the broker lock.
        boolean commit(String key, java.util.function.BooleanSupplier save, Runnable invalidate) {
            if (!mutex.isHeldByCurrentThread() || key == null)
                return false;
            synchronized (this) {
                if (uncertainKey != null)
                    return false;
                uncertainKey = key;
            }
            try {
                if (!save.getAsBoolean())
                    return false;
                invalidate.run();
                synchronized (this) {
                    uncertainKey = null;
                }
                return true;
            } catch (RuntimeException failed) {
                return false;
            }
        }

        MappingAuthority() {
            this(() -> {});
        }

        MappingAuthority(Runnable maintenance) {
            this.maintenance = maintenance;
        }

        boolean run(java.util.function.BooleanSupplier action) {
            if (mutex.isHeldByCurrentThread() || !mutex.tryLock())
                return false;
            try {
                if (uncertainKey != null)
                    return false;
                // Closed tokens stay bounded when an earlier cleanup
                // lost authority to a concurrent provider operation.
                maintenance.run();
                return action.getAsBoolean();
            } finally {
                mutex.unlock();
            }
        }
    }
    private static final android.os.Handler main =
            new android.os.Handler(android.os.Looper.getMainLooper());
    private static volatile Application context;
    private static ITorrentSafStorage remote;
    private static long generation, nextId = 1, nextOperation = 1;
    // Broker generation returned by handshake(). It is deliberately
    // separate from `generation`, which fences this client's own
    // bindings: a broker replacement never reuses the previous process
    // generation.
    private record BrokerAuthority(long generation, ITorrentSafControl control) {}
    // Guarded by lock and scoped to the current client binding.
    private static BrokerAuthority brokerAuthority;
    private static volatile IBinder retiringBinder;
    private static final int REQUIRED_API = ITorrentSafStorage.API_VERSION;
    // A bind is awaited at most this long before the typed fallback is
    // returned.
    private static final long BIND_WAIT_MS = 5000;
    // Client deadline for one transaction. The broker has its own 15 s
    // cancel and 30 s fence stages; the client never kills the broker
    // for a deadline.
    private static final long OPERATION_TIMEOUT_MS = 5000;
    // Upper bound on the "retiring" state: a lost oneway retire() or a
    // provider that keeps the broker unresponsive must not prevent
    // rebinding forever.
    private static final long RETIREMENT_BOUND_MS = 5000;
    // Bounded bind-retry state. Guarded by `lock`.
    private static final BindBudget budget = new BindBudget();
    private static boolean bound, retryScheduled;
    private static final java.util.Map<String, Long> authorized = new java.util.HashMap<>();
    /*
     * Framework-free bind-retry budget. A permanently broken policy
     * must not spawn and kill the broker process forever, while a
     * transient crash must not disable SAF storage until the
     * application restarts. Guarded by the enclosing client lock; it
     * performs no synchronization of its own.
     */
    static final class BindBudget {
        static final int MAX_ATTEMPTS = 6;
        // A binding that lived less than this is not evidence of a
        // healthy broker, and an explicit re-arm is honoured at most
        // once per window.
        static final long STABLE_BINDING_MS = 30_000;
        private static final long BASE_DELAY_MS = 250, MAX_DELAY_MS = 10_000;
        private int attempts;
        private long connectedAt, retriedAt;
        private boolean connected, retried, exhausted;

        /*
         * Charges one attempt and returns its backoff; -1 means
         * exhausted.
         */
        long charge() {
            if (exhausted)
                return -1;
            if (attempts >= MAX_ATTEMPTS) {
                exhausted = true;
                return -1;
            }
            return Math.min(MAX_DELAY_MS, BASE_DELAY_MS << Math.min(attempts++, 5));
        }

        boolean exhausted() {
            return exhausted;
        }

        int attempts() {
            return attempts;
        }

        /*
         * Records a successful connection. The latch is always cleared;
         * the attempt budget is restored only when the previous binding
         * was stable, so a broker that connects and immediately dies
         * stays bounded.
         */
        void connected(long now) {
            exhausted = false;
            if (!connected || now - connectedAt >= STABLE_BINDING_MS)
                attempts = 0;
            connected = true;
            connectedAt = now;
        }

        /*
         * A completed transaction is proof of a usable binding, but it
         * restores the budget only for a binding past the stability
         * floor.
         */
        void answered(long now) {
            if (!connected || now - connectedAt < STABLE_BINDING_MS)
                return;
            attempts = 0;
            exhausted = false;
        }

        /*
         * Explicit recovery: clears the exhausted latch at most once
         * per stability window. Returns true when a bind attempt may be
         * scheduled.
         */
        boolean rearm(long now) {
            if (!exhausted)
                return true;
            if (retried && now - retriedAt < STABLE_BINDING_MS)
                return false;
            retried = true;
            retriedAt = now;
            exhausted = false;
            attempts = 0;
            return true;
        }

        /*
         * An explicit selection or daemon start begins a fresh episode.
         */
        void reset() {
            attempts = 0;
            exhausted = false;
            retried = false;
            connected = false;
            connectedAt = 0;
        }
    }
    private static final java.util.Map<Long, Root> roots = new java.util.HashMap<>();
    private static final java.util.Map<Long, File> files = new java.util.HashMap<>();
    private static final class Root {
        final String uri;
        long generation, remoteId;
        Root(String uri) {
            this.uri = uri;
        }
    }
    private static final class File {
        final long root;
        final String path;
        final long length;
        final boolean create;
        long generation, remoteId;
        File(long root, String path, long length, boolean create) {
            this.root = root;
            this.path = path;
            this.length = length;
            this.create = create;
        }
    }
    record Session(ITorrentSafStorage remote, long generation, long operation) {}
    private interface Operation<T> {
        T run(Session session) throws Exception;
    }

    /*
     * Client-side owner authority for one broker creation job. Canceling
     * wakes the waiting worker without Binder under this monitor; the
     * worker performs the owner-scoped cancel on the captured binding.
     * A broker rebind changes the local generation, so an old job token
     * is never sent to a replacement process and provider work is never
     * replayed.
     */
    static final class Creation {
        record Binding(Session session, long token) {}

        private final java.util.function.BooleanSupplier revoked;
        private volatile boolean canceled;
        private boolean abandoned;
        private long generation = -1;
        private Session session;
        private long job;

        Creation(java.util.function.BooleanSupplier revoked) {
            this.revoked = revoked == null ? () -> false : revoked;
        }

        boolean canceled() {
            return canceled || revoked.getAsBoolean();
        }

        void cancel() {
            synchronized (this) {
                if (canceled)
                    return;
                canceled = true;
                notifyAll();
            }
        }

        boolean bind(Session admitted, long token) {
            if (admitted == null || token <= 0)
                return false;
            synchronized (this) {
                if (canceled() || abandoned || session != null
                        || (generation >= 0 && generation != admitted.generation))
                    return false;
                generation = admitted.generation;
                session = admitted;
                job = token;
                notifyAll();
                return true;
            }
        }

        synchronized Binding binding() {
            return session != null && job > 0 ? new Binding(session, job) : null;
        }

        /*
         * The caller is leaving the operation and no later bind may
         * publish a late token. Returns the already-bound token, if any,
         * so the caller can cancel it on the admitting broker. A bind
         * that happens after abandonment is refused and its worker
         * cancels the token itself.
         */
        synchronized Binding abandon() {
            abandoned = true;
            notifyAll();
            return binding();
        }

        synchronized Session session() {
            return session;
        }

        synchronized long job() {
            return session == null ? 0 : job;
        }

        synchronized boolean isBound() {
            return session != null && job > 0;
        }

        boolean await(long millis) throws InterruptedException {
            synchronized (this) {
                if (canceled())
                    return false;
                wait(millis);
                return !canceled();
            }
        }
    }

    /*
     * Bounded client reassembly for one creation result. Every chunk
     * must match the exact remaining slice (final chunk shorter only by
     * the result length); truncation, oversize and ordering mistakes
     * fail without returning partial metadata.
     */
    static final class CreationAssembly {
        private final int length;
        private final byte[] bytes;
        private int offset;

        private CreationAssembly(int length) {
            this.length = length;
            this.bytes = new byte[length];
        }

        static CreationAssembly create(int length) {
            if (length <= 0 || length > TorrentSafStorageService.MAX_CREATION_RESULT)
                return null;
            return new CreationAssembly(length);
        }

        int offset() {
            return offset;
        }

        int remaining() {
            return length - offset;
        }

        boolean complete() {
            return offset == length;
        }

        boolean append(byte[] part) {
            if (part == null || complete())
                return false;
            int expected = Math.min(TorrentSafPolicy.MAX_TRANSFER, length - offset);
            if (part.length != expected)
                return false;
            System.arraycopy(part, 0, bytes, offset, part.length);
            offset += part.length;
            return true;
        }

        byte[] take() {
            return complete() ? bytes : null;
        }
    }

    /*
     * Why a transaction produced its fallback; the caller decides what
     * to do.
     */
    private enum Failure { NONE, UNAVAILABLE, BUSY, TIMEOUT, PROTOCOL }

    private record Outcome<T>(T value, Failure failure) {
        static <T> Outcome<T> of(T value, Failure failure) {
            return new Outcome<>(value, failure);
        }
    }

    private static boolean retryable(Failure failure) {
        return failure == Failure.BUSY || failure == Failure.TIMEOUT
                || failure == Failure.UNAVAILABLE;
    }

    // A blocked Binder transaction can occupy only this single thread.
    // Recovery never creates a replacement executor or accumulates
    // queued operations.
    private static final ThreadPoolExecutor calls =
            new ThreadPoolExecutor(1, 1, 0, TimeUnit.SECONDS, new ArrayBlockingQueue<>(1), task -> {
                Thread thread = new Thread(task, "torrent-saf-ipc");
                thread.setDaemon(true);
                return thread;
            });
    private static final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            Session accepted = null, replaced = null;
            synchronized (lock) {
                if (retiringBinder != null)
                    return;
                if (remote != null) {
                    if (remote.asBinder() == binder)
                        return;
                    // A replacement callback is not proof that the
                    // previous process has stopped touching its
                    // authorized documents.
                    replaced = new Session(remote, generation, 0);
                } else {
                    remote = ITorrentSafStorage.Stub.asInterface(binder);
                    generation++;
                    brokerAuthority = null;
                    // A successful connection ends the failed-bind
                    // episode: a provider/service crash must never
                    // disable SAF storage until the application
                    // restarts. The budget is restored only for a
                    // binding that stayed up, so a connect/crash loop
                    // is still bounded by MAX_ATTEMPTS.
                    budget.connected(android.os.SystemClock.elapsedRealtime());
                    long current = generation;
                    try {
                        binder.linkToDeath(() -> brokerDied(current, binder), 0);
                    } catch (android.os.RemoteException dead) {
                        brokerDied(current, binder);
                    }
                    accepted = remote == null ? null : new Session(remote, current, 0);
                    lock.notifyAll();
                }
            }
            if (replaced != null)
                retire(replaced);
            else if (accepted != null)
                authenticate(accepted);
        }
        @Override
        public void onServiceDisconnected(ComponentName name) {
            connectionLost();
        }
        @Override
        public void onBindingDied(ComponentName name) {
            connectionLost();
        }
        @Override
        public void onNullBinding(ComponentName name) {
            connectionLost();
        }
    };
    private static void connectionLost() {
        Session lost;
        synchronized (lock) {
            if (remote == null) {
                scheduleBind();
                return;
            }
            lost = new Session(remote, generation, 0);
        }
        // Lifecycle callbacks alone do not prove death. Retire and
        // fence the actual binder; only its death recipient permits a
        // replacement.
        retire(lost);
        if (!lost.remote.asBinder().isBinderAlive())
            brokerDied(lost.generation, lost.remote.asBinder());
    }
    private static void brokerDied(long expected, IBinder binder) {
        synchronized (lock) {
            if (retiringBinder == binder)
                retiringBinder = null;
            disconnected(expected);
            if (remote == null)
                scheduleBind();
        }
    }
    /*
     * Binds the broker identity (apiVersion + generation) on the single
     * IPC thread so the service main thread never waits for a saturated
     * broker. The next transaction re-checks it, so a rejected
     * submission only defers it.
     */
    private static void authenticate(Session session) {
        try {
            calls.execute(() -> ensureBroker(session));
        } catch (java.util.concurrent.RejectedExecutionException busy) {
            // The IPC thread is occupied; the next call resolves it
            // first.
        }
    }
    /*
     * Acquires the broker generation and control endpoint for this binding.
     * Refuses a broker from another build, for example a process that
     * survived an in-place update and does not implement this protocol.
     */
    private static boolean ensureBroker(Session session) {
        synchronized (lock) {
            if (TorrentSafStorage.generation != session.generation || remote != session.remote)
                return false;
            if (brokerAuthority != null)
                return true;
        }
        BrokerAuthority authority;
        try {
            if (session.remote.apiVersion() != REQUIRED_API) {
                retire(session);
                return false;
            }
            long broker = session.remote.handshake();
            ITorrentSafControl control = broker > 0 ? session.remote.openControl(broker) : null;
            if (control == null) {
                retire(session);
                return false;
            }
            authority = new BrokerAuthority(broker, control);
        } catch (android.os.RemoteException | RuntimeException broken) {
            // A failed transaction can leave the remote process alive.
            // Keep its writer fence until Binder death is observed.
            IBinder binder = session.remote.asBinder();
            if (binder.isBinderAlive())
                retire(session);
            else
                brokerDied(session.generation, binder);
            return false;
        }
        synchronized (lock) {
            if (TorrentSafStorage.generation != session.generation || remote != session.remote)
                return false;
            brokerAuthority = authority;
            return true;
        }
    }
    private static void retire(Session session) {
        BrokerAuthority authority;
        synchronized (lock) {
            if (generation != session.generation || remote != session.remote)
                return;
            retiringBinder = session.remote.asBinder();
            authority = brokerAuthority;
            brokerAuthority = null;
            remote = null;
            generation++;
            lock.notifyAll();
        }
        // The retire request is generation-fenced and one-shot, so a
        // delayed or duplicated frame cannot fence a replacement broker
        // process.
        try {
            if (authority != null)
                authority.control().retire(authority.generation());
        } catch (android.os.RemoteException | RuntimeException dead) {
            if (!session.remote.asBinder().isBinderAlive())
                brokerDied(session.generation, session.remote.asBinder());
        }
        IBinder binder = session.remote.asBinder();
        main.postDelayed(() -> finishRetirement(session.generation, binder), RETIREMENT_BOUND_MS);
    }
    private static void finishRetirement(long expected, IBinder binder) {
        if (!binder.isBinderAlive()) {
            brokerDied(expected, binder);
            return;
        }
        synchronized (lock) {
            if (retiringBinder != binder || !bound || context == null)
                return;
            bound = false;
        }
        // The broker fences itself on last unbind. Keep the death
        // recipient and retain retiringBinder until death is observed.
        try {
            context.unbindService(connection);
        } catch (IllegalArgumentException ignored) {
        }
    }
    private static void disconnected(long expected) {
        synchronized (lock) {
            if (expected >= 0 && expected != generation)
                return;
            remote = null;
            brokerAuthority = null;
            generation++;
            lock.notifyAll();
            scheduleBind();
        }
    }
    private static void scheduleBind() {
        // A live retired broker keeps replacement writers fenced out.
        if (context == null || retryScheduled || retiringBinder != null)
            return;
        long delay = budget.charge();
        if (delay < 0)
            // The budget is closed: a permanently failing policy or
            // service must not spawn and kill the broker process every
            // few seconds forever. initialize()/select()/status() can
            // re-arm it explicitly.
            return;
        retryScheduled = true;
        main.postDelayed(() -> {
            synchronized (lock) {
                retryScheduled = false;
                if (remote != null || retiringBinder != null)
                    return;
                if (bound) {
                    try {
                        context.unbindService(connection);
                    } catch (IllegalArgumentException ignored) {
                    }
                    bound = false;
                }
                try {
                    bound = context.bindService(new Intent(context, TorrentSafStorageService.class),
                            connection, Context.BIND_AUTO_CREATE);
                } catch (RuntimeException unavailable) {
                    bound = false;
                }
                if (!bound)
                    scheduleBind();
            }
        }, delay);
    }
    /**
     * Explicit, bounded recovery from a transient bind failure. Called
     * by {@link #initialize}, by an explicit tree selection and by the
     * status refresh the UI performs; a permanently broken policy still
     * stops after {@link BindBudget#MAX_ATTEMPTS} attempts plus at most
     * one manual re-arm per stability window, so no unbounded
     * spawn/kill loop is possible.
     */
    static void retryBinding() {
        synchronized (lock) {
            retryBindingLocked();
        }
    }
    // Caller holds lock.
    private static void retryBindingLocked() {
        if (context == null || remote != null || retiringBinder != null || retryScheduled)
            return;
        if (!budget.rearm(android.os.SystemClock.elapsedRealtime()))
            return;
        scheduleBind();
    }
    /**
     * Install the application context and begin a fresh bind episode.
     *
     * <p>Called from {@link RouterService#onCreate()} on the main
     * thread. It only records the context and schedules a broker bind;
     * library loading and the native bridge installation stay on the
     * daemon start worker. Resetting the retry budget here means a
     * transient bind failure cannot keep SAF storage disabled for the
     * rest of the process lifetime.</p>
     */
    static void initialize(Application app) {
        synchronized (lock) {
            if (context == null)
                context = app;
            // Every daemon start begins a fresh bind episode, so a
            // transient bind failure never keeps SAF storage disabled
            // for the rest of the process lifetime.
            budget.reset();
        }
        retryBinding();
        // Library load and bridge installation run on the daemon start
        // worker, not on the service main thread. Binding alone only
        // starts the broker.
    }
    /**
     * Persist a torrent-to-tree mapping after obtaining at least read
     * access. A read-only grant may seed existing content, but cannot
     * authorize writes. Existing mappings sharing a URI keep their
     * grant when this one changes.
     *
     * @return whether the grant and mapping were stored successfully;
     *         false also denotes busy or reentrant grant authority
     */
    static boolean select(Context app, String tunnel, String hash, Uri tree,
            java.util.function.BooleanSupplier active) {
        if (app == null || tunnel == null || tunnel.isEmpty() || tunnel.length() > 1024
                || hash == null || !hash.matches("[0-9a-fA-F]{40}") || tree == null
                || !"content".equals(tree.getScheme()) || !DocumentsContract.isTreeUri(tree))
            return false;
        String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
        if (!mappingAuthority.run(() -> selectGrantLocked(app, key, tree, active)))
            return false;
        synchronized (lock) {
            budget.reset();
        }
        retryBinding();
        return true;
    }

    private static boolean selectGrantLocked(
            Context app, String key, Uri tree, java.util.function.BooleanSupplier active) {
        try {
            var prefs = app.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE);
            String previous = prefs.getString(key, null);
            final int readFlag = Intent.FLAG_GRANT_READ_URI_PERMISSION;
            final int writeFlag = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
            int retained = 0;
            for (var permission : app.getContentResolver().getPersistedUriPermissions()) {
                if (!tree.equals(permission.getUri()))
                    continue;
                if (permission.isReadPermission())
                    retained |= readFlag;
                if (permission.isWritePermission())
                    retained |= writeFlag;
            }
            if (!active.getAsBoolean())
                return false;
            int flags = readFlag | writeFlag;
            try {
                app.getContentResolver().takePersistableUriPermission(tree, flags);
            } catch (SecurityException writeDenied) {
                // A provider may expose a read-only tree. Seeding
                // existing documents only needs read authority;
                // creation/download then fails closed at the broker's
                // writable-root check.
                flags = readFlag;
                app.getContentResolver().takePersistableUriPermission(tree, flags);
            }
            int acquired = flags & ~retained;
            java.util.function.BooleanSupplier approved = () -> {
                for (var grant : app.getContentResolver().getPersistedUriPermissions())
                    if (tree.equals(grant.getUri()) && grant.isReadPermission())
                        return active.getAsBoolean();
                return false;
            };
            if (!mappingAuthority.publishSelection(key, approved,
                        () -> prefs.edit().putString(key, tree.toString()).commit(),
                        () -> invalidateMapping(key),
                        () -> releaseUnmappedLocked(app, tree, acquired)))
                return false;
            if (previous != null && !previous.equals(tree.toString()))
                releaseUnreferencedGrantLocked(prefs.getAll(), previous, key,
                        (uri, modes)
                                -> app.getContentResolver().releasePersistableUriPermission(
                                        uri, modes));
            return true;
        } catch (Exception failure) {
            return false;
        }
    }

    // Called under mapping authority after failed acquisition.
    // Retain grants after ambiguous preference commits.
    private static void releaseUnmappedLocked(Context app, Uri tree, int flags) {
        if (flags == 0)
            return;
        String uri = tree.toString();
        for (Object value : app.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE)
                        .getAll()
                        .values())
            if (uri.equals(value))
                return;
        if (temporaryGrants.deferRelease(uri, flags))
            return;
        try {
            app.getContentResolver().releasePersistableUriPermission(tree, flags);
        } catch (RuntimeException ignored) {
        }
    }

    /*
     * Acquire an opaque process-wide transient grant lease. Every
     * borrower gets a token, even if another service owner obtained
     * all modes earlier. Null means admission or acquisition failed.
     * Keep the token through provider IO and retire it in finally.
     * The registry retains only the Application context, never Service.
     */
    static TorrentSafGrantLeases.Token acquireTemporaryGrant(Context app, Uri uri, int requested) {
        return acquireGrant(app, uri, requested, false);
    }

    /*
     * Read-only borrower for a transient URI grant delivered with an
     * external VIEW intent. Never calls takePersistableUriPermission;
     * the provider still enforces the caller's actual URI grant.
     */
    static TorrentSafGrantLeases.Token acquireTransientGrant(Context app, Uri uri, int requested) {
        return acquireGrant(app, uri, requested, true);
    }

    private static TorrentSafGrantLeases.Token acquireGrant(
            Context app, Uri uri, int requested, boolean transientOnly) {
        if (app == null || uri == null)
            return null;
        Context application = app.getApplicationContext();
        var resolver = application.getContentResolver();
        TorrentSafGrantLeases.Token[] acquired = {null};
        mappingAuthority.run(() -> {
            if (transientOnly) {
                acquired[0] = temporaryGrants.acquireTransient(uri.toString(), requested,
                        ()
                                -> TorrentSafGrants.referenced(
                                        application
                                                .getSharedPreferences(
                                                        "torrent-saf-grants", Context.MODE_PRIVATE)
                                                .getAll(),
                                        uri.toString(), null),
                        modes -> resolver.releasePersistableUriPermission(uri, modes));
                return acquired[0] != null;
            }
            acquired[0] = temporaryGrants.acquire(uri.toString(), requested,
                    ()
                            -> {
                        int retained = 0;
                        for (var permission : resolver.getPersistedUriPermissions()) {
                            if (!uri.equals(permission.getUri()))
                                continue;
                            if (permission.isReadPermission())
                                retained |= Intent.FLAG_GRANT_READ_URI_PERMISSION;
                            if (permission.isWritePermission())
                                retained |= Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
                        }
                        return retained;
                    },
                    modes
                    -> resolver.takePersistableUriPermission(uri, modes),
                    ()
                            -> TorrentSafGrants.referenced(
                                    application
                                            .getSharedPreferences(
                                                    "torrent-saf-grants", Context.MODE_PRIVATE)
                                            .getAll(),
                                    uri.toString(), null),
                    modes -> resolver.releasePersistableUriPermission(uri, modes));
            return acquired[0] != null;
        });
        return acquired[0];
    }

    /*
     * Retire exactly this operation token on its provider worker. Never
     * wait for contended grant authority or revoke another borrower:
     * busy authority defers bounded cleanup until the next operation.
     * Framework release itself may block. Service retirement does not
     * retire a token whose provider call is still using its grant.
     */
    static void releaseTemporaryGrant(TorrentSafGrantLeases.Token token) {
        if (temporaryGrants.retire(token))
            mappingAuthority.run(() -> true);
    }

    /**
     * Release both persisted modes of an obsolete tree only after the
     * mapping commit and when no other torrent references it. Modes
     * belong to the old tree: a read-only replacement must not leave
     * the old write permission behind. Framework failure is best
     * effort. Snapshot acquisition, reference checking and release
     * share process-local mapping authority with select and detach;
     * a concurrent or reentrant mutation is rejected. This does not
     * synchronize writers in another process or external grant users.
     *
     * @param grants reads the committed map while authority is held
     * @param uri obsolete tree URI, or null when no mapping existed
     * @param exceptKey replaced or removed mapping
     * @param release framework permission-release operation
     * @return whether an unreferenced grant was released successfully;
     *         false includes busy authority or a framework failure
     */
    static boolean releaseUnreferencedGrant(
            java.util.function.Supplier<java.util.Map<String, ?>> grants, String uri,
            String exceptKey, java.util.function.BiConsumer<Uri, Integer> release) {
        if (grants == null)
            return false;
        return mappingAuthority.run(
                () -> releaseUnreferencedGrantLocked(grants.get(), uri, exceptKey, release));
    }

    // Only callers holding mappingAuthority may supply this snapshot.
    private static boolean releaseUnreferencedGrantLocked(java.util.Map<String, ?> grants,
            String uri, String exceptKey, java.util.function.BiConsumer<Uri, Integer> release) {
        if (grants == null || uri == null || release == null
                || TorrentSafGrants.referenced(grants, uri, exceptKey))
            return false;
        int modes = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
        if (temporaryGrants.deferRelease(uri, modes))
            return false;
        try {
            release.accept(Uri.parse(uri), modes);
            return true;
        } catch (RuntimeException ignored) {
            return false;
        }
    }

    /**
     * Remove one persisted mapping and release its tree permission only
     * when no remaining mapping references that URI. A failed
     * preference commit leaves the permission intact.
     *
     * @return whether removal of the mapping was committed;
     *         false also denotes busy or reentrant grant authority
     */
    static boolean detach(Context app, String tunnel, String hash) {
        if (app == null || tunnel == null || hash == null || !hash.matches("[0-9a-fA-F]{40}"))
            return false;
        String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
        return mappingAuthority.run(() -> detachGrantLocked(app, key));
    }

    /**
     * The native lease excludes picker changes during a disk probe or
     * removal. An unavailable or uncertain grant cannot authorize a
     * backend switch or deletion. The broker separately checks write
     * access for every mutation.
     */
    public static boolean matchesBackend(String tunnel, String hash, boolean documents) {
        var app = context;
        if (app == null || tunnel == null || hash == null || !hash.matches("[0-9a-fA-F]{40}"))
            return false;
        String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
        return mappingAuthority.matches(key, documents,
                () -> app.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE)
                                .getString(key, null),
                uri -> {
                    for (var grant : app.getContentResolver().getPersistedUriPermissions())
                        if (grant.isReadPermission() && uri.equals(grant.getUri().toString()))
                            return true;
                    return false;
                });
    }

    /**
     * Called on the native disk worker while the old owner is still
     * reserved. A missing grant requires no provider or preference write.
     */
    public static boolean retire(String tunnel, String hash) {
        return matchesBackend(tunnel, hash, false) || detach(context, tunnel, hash);
    }

    private static void invalidateMapping(String key) {
        Long old;
        synchronized (lock) {
            old = authorized.remove(key);
        }
        // A replaced or retired tree must also revoke cached file
        // tokens. Binder may wait, so the broker lock is released first.
        if (old != null)
            release(old);
    }

    private static boolean detachGrantLocked(Context app, String key) {
        var prefs = app.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE);
        String previous = prefs.getString(key, null);
        if (!mappingAuthority.commit(
                    key, () -> prefs.edit().remove(key).commit(), () -> invalidateMapping(key)))
            return false;
        releaseUnreferencedGrantLocked(prefs.getAll(), previous, key,
                (uri, modes)
                        -> app.getContentResolver().releasePersistableUriPermission(uri, modes));
        return true;
    }
    // Called only from native disk workers, never the main thread. A
    // selected but revoked/unavailable mapping remains selected and
    // fails closed.
    /**
     * True for any mapping or an uncertain mapping inventory.
     *
     * <p>Called from {@link DaemonWrapper}'s start worker through the
     * native bridge, never from the main thread. A mapping counts even
     * when its grant was revoked or the broker is unavailable: the
     * torrent stays selected and fails closed instead of reverting to
     * private filesystem storage.</p>
     */
    static boolean hasAnyGrant() {
        return mappingAuthority.read(null, true,
                ()
                        -> context == null
                        || !context.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE)
                                .getAll()
                                .isEmpty());
    }
    /**
     * Whether the native backend must treat this torrent as
     * provider-backed.
     *
     * <p>This is the fail-closed answer for native callers: a missing
     * context reports {@code true} because claiming "not configured"
     * would let a selected torrent fall back to an ordinary filesystem
     * path. A missing grant then makes {@link #root(String, String)}
     * return zero, so the payload stays unavailable rather than
     * silently changing storage authority.</p>
     *
     * @param tunnel persistent tunnel name
     * @param hash lowercase or uppercase 40-character infohash
     */
    public static boolean configured(String tunnel, String hash) {
        // A missing context must fail closed for the native backend:
        // claiming "not configured" would let a selected torrent fall
        // back to an ordinary filesystem path. SafPayload.root() then
        // returns zero.
        if (context == null)
            return true;
        if (tunnel == null || hash == null)
            return true;
        String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
        return mappingAuthority.read(key, true,
                ()
                        -> context.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE)
                                .contains(key));
    }
    /**
     * Create or return the local tree capability for one torrent's
     * grant.
     *
     * <p>A local ID is stable across broker replacements; the remote
     * root ID is cached per binding generation and re-authorized after
     * a reconnect. The cap {@link TorrentSafStorageService#MAX_ROOTS}
     * and an exhausted ID space both answer zero, and a torrent without
     * a persisted grant gets no capability at all. Pending or ambiguous
     * writes mask even a cached ID for the affected key.</p>
     *
     * @return a non-zero local tree ID, or {@code 0} when unavailable
     */
    public static long root(String tunnel, String hash) {
        synchronized (lock) {
            if (context == null || tunnel == null || hash == null)
                return 0;
            String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
            return mappingAuthority.read(key, 0L, () -> mappedRootLocked(key));
        }
    }

    private static long mappedRootLocked(String key) {
        Long existing = authorized.get(key);
        if (existing != null)
            return existing;
        String uri = context.getSharedPreferences("torrent-saf-grants", Context.MODE_PRIVATE)
                             .getString(key, null);
        if (uri == null || roots.size() >= TorrentSafStorageService.MAX_ROOTS
                || nextId == Long.MAX_VALUE)
            return 0;
        long id = nextId++;
        roots.put(id, new Root(uri));
        authorized.put(key, id);
        return id;
    }
    private static long rootId(Session session, long id) throws Exception {
        Root root;
        synchronized (lock) {
            root = roots.get(id);
            if (root == null)
                return 0;
            if (root.generation == session.generation && root.remoteId != 0)
                return root.remoteId;
        }
        // A late result belongs to the admitting broker, even if the
        // local root or binding was retired while Binder was blocked.
        return TorrentSafAdmission.acquire(
                () -> session.remote.authorizeTree(root.uri, session.operation), admitted -> {
                    synchronized (lock) {
                        if (generation != session.generation || remote != session.remote
                                || roots.get(id) != root)
                            return false;
                        root.generation = session.generation;
                        root.remoteId = admitted;
                        return true;
                    }
                }, session.remote::revokeTree);
    }
    private static long fileId(Session session, long id) throws Exception {
        File file;
        synchronized (lock) {
            file = files.get(id);
            if (file == null)
                return 0;
            if (file.generation == session.generation && file.remoteId != 0)
                return file.remoteId;
        }
        long root = rootId(session, file.root);
        if (root == 0)
            return 0;
        return TorrentSafAdmission.acquire(
                ()
                        -> session.remote.openFile(
                                root, file.path, file.length, file.create, session.operation),
                admitted
                -> {
                    synchronized (lock) {
                        if (generation != session.generation || remote != session.remote
                                || files.get(id) != file)
                            return false;
                        file.generation = session.generation;
                        file.remoteId = admitted;
                        return true;
                    }
                },
                session.remote::closeFile);
    }
    /**
     * Create a local file capability and open it through the current
     * broker.
     *
     * @param root local tree capability returned by {@link
     *             #root(String, String)}
     * @param relative path below that tree, validated by the broker
     * @param length expected file length in bytes
     * @param create whether the broker may create or extend the
     *               document
     * @return a nonzero local handle, or zero if opening fails
     */
    public static long open(long root, String relative, long length, boolean create) {
        long id;
        synchronized (lock) {
            if (!roots.containsKey(root) || files.size() >= TorrentSafStorageService.MAX_HANDLES
                    || nextId == Long.MAX_VALUE)
                return 0;
            id = nextId++;
            files.put(id, new File(root, relative, length, create));
        }
        if (!Boolean.TRUE.equals(run(session -> fileId(session, id) != 0, false).value())) {
            // Cancellation is advisory: fileId retires a later result.
            // If publication already won, close retires that exact ID.
            close(id);
            return 0;
        }
        return id;
    }
    /**
     * Read an exact bounded range through the broker.
     * @return exactly {@code count} bytes, or {@code null} on refusal
     *                 or failure
     */
    public static byte[] read(long handle, long offset, int count) {
        if (offset < 0 || count < 0 || count > 16384)
            return null;
        Outcome<byte[]> outcome = run(session -> {
            long id = fileId(session, handle);
            return id == 0 ? null : session.remote.read(id, offset, count, session.operation);
        }, null);
        byte[] result = outcome.value();
        if (result != null && result.length == count)
            return result;
        if (result == null && retryable(outcome.failure()))
            // Busy queue or client deadline: keep the capability and
            // let the caller retry. Native invalidation remains
            // caller-driven, so a queued read never destroys a piece.
            return null;
        invalidate(handle);
        return null;
    }
    /**
     * Write a bounded range; the copied buffer belongs to this
     * transaction. Ambiguous failed writes are reported to the engine
     * and are not replayed.
     * @return whether the broker completed the write
     */
    public static boolean write(long handle, long offset, byte[] bytes) {
        if (offset < 0 || bytes == null || bytes.length > 16384)
            return false;
        byte[] owned = bytes.clone();
        // A write interrupted by death or a broker-side deadline is
        // ambiguous: return failure and let the engine
        // invalidate/reverify the piece. Never replay it here, and
        // never invalidate it for a busy local queue.
        Outcome<Boolean> outcome = run(session -> {
            long id = fileId(session, handle);
            return id != 0 && session.remote.write(id, offset, owned, session.operation);
        }, false);
        if (Boolean.TRUE.equals(outcome.value()))
            return true;
        if (retryable(outcome.failure()))
            return false;
        invalidate(handle);
        return false;
    }
    private static int creationState(long value) {
        if (value < TorrentSafStorageService.CREATION_RUNNING
                || value > TorrentSafStorageService.CREATION_CANCELED)
            return -1;
        return (int) value;
    }

    private static <T> Outcome<T> creationCall(Creation owner, Operation<T> action, T fallback) {
        if (owner == null)
            return Outcome.of(fallback, Failure.UNAVAILABLE);
        boolean canceled = owner.canceled();
        Session session;
        synchronized (lock) {
            Session bound = owner.session();
            if (canceled || bound == null || remote == null || remote != bound.remote
                    || generation != bound.generation || nextOperation == Long.MAX_VALUE)
                return Outcome.of(fallback, Failure.UNAVAILABLE);
            session = sessionLocked();
        }
        if (session == null)
            return Outcome.of(fallback, Failure.BUSY);
        return execute(session, action, fallback,
                android.os.SystemClock.elapsedRealtime() + OPERATION_TIMEOUT_MS, true);
    }

    /** Validated metadata and flattened tracker tiers for one job. */
    private record CreationSpec(String[] trackers, int[] tierIndexes, String[] webSeeds,
            String comment, String createdBy) {}

    private static CreationSpec prepareCreation(int pieceLength, boolean privateTorrent,
            List<List<String>> trackerTiers, String comment, String createdBy, String[] webSeeds) {
        String commentText = comment == null ? "" : comment;
        String createdByText = createdBy == null ? "" : createdBy;
        try {
            TorrentSafCreator.validateCreation(pieceLength, trackerTiers, privateTorrent,
                    commentText, createdByText, webSeeds);
            List<String> flat = TorrentControl.flattenTrackerTiers(trackerTiers);
            return new CreationSpec(flat.toArray(new String[0]),
                    TorrentControl.trackerTierIndexes(trackerTiers), webSeeds.clone(), commentText,
                    createdByText);
        } catch (Exception invalid) {
            return null;
        }
    }

    /**
     * Submit one broker-owned creation job and assemble its bounded
     * metadata result from consecutive chunks. The broker enumerates
     * and reads documents and computes piece hashes. A lost reply
     * never triggers a replay. The caller holds the temporary URI
     * grant lease for the job lifetime.
     *
     * @return complete metadata bytes, or null on refusal, failure,
     *     cancellation, broker death or protocol mismatch
     */
    static byte[] createTorrent(Uri source, boolean tree, int pieceLength, boolean privateTorrent,
            List<List<String>> trackerTiers, String comment, String createdBy, String[] webSeeds,
            java.util.function.LongConsumer progress, Creation owner) {
        if (source == null || !"content".equals(source.getScheme()) || owner == null
                || owner.canceled())
            return null;
        CreationSpec spec = prepareCreation(
                pieceLength, privateTorrent, trackerTiers, comment, createdBy, webSeeds);
        if (spec == null)
            return null;
        try {
            TorrentSafCreationBudget.uri(source.toString());
        } catch (Exception invalid) {
            return null;
        }
        final java.util.function.LongConsumer progressSink = progress == null ? ignored -> {
        } : progress;
        final String[] trackers = spec.trackers();
        final int[] tierIndexes = spec.tierIndexes();
        final String[] seedList = spec.webSeeds();
        final String commentText = spec.comment();
        final String createdByText = spec.createdBy();
        boolean finished = false;
        try {
            Outcome<Long> begin = run(session -> {
                if (owner.canceled())
                    return 0L;
                long token = session.remote.beginCreation(source.toString(), tree, pieceLength,
                        privateTorrent, trackers, tierIndexes, commentText, createdByText, seedList,
                        session.operation);
                if (token <= 0)
                    return 0L;
                if (!owner.bind(session, token)) {
                    cancelCreationOnIpc(session, token);
                    return 0L;
                }
                return token;
            }, 0L);
            Creation.Binding admitted = owner.binding();
            if (begin.failure() != Failure.NONE || begin.value() == null || begin.value() <= 0
                    || admitted == null || admitted.token() != begin.value())
                return null;
            final long jobToken = admitted.token();
            long deadline = android.os.SystemClock.elapsedRealtime()
                    + TorrentSafStorageService.CREATION_DEADLINE_MS;
            long lastProgress = -1;
            for (;;) {
                if (owner.canceled() || android.os.SystemClock.elapsedRealtime() >= deadline)
                    return null;
                Outcome<long[]> statusOutcome = creationCall(owner,
                        session
                        -> session.remote.creationStatus(jobToken, session.operation),
                        null);
                long[] status = statusOutcome.value();
                if (statusOutcome.failure() != Failure.NONE || status == null || status.length != 3)
                    return null;
                if (owner.canceled() || android.os.SystemClock.elapsedRealtime() >= deadline)
                    return null;
                int state = creationState(status[0]);
                long hashed = status[1];
                long resultLength = status[2];
                if (state < 0 || hashed < 0 || hashed > TorrentSafCreator.MAX_BYTES
                        || hashed < lastProgress || resultLength < 0
                        || resultLength > TorrentSafStorageService.MAX_CREATION_RESULT)
                    return null;
                if (hashed != lastProgress) {
                    lastProgress = hashed;
                    if (!owner.canceled())
                        progressSink.accept(hashed);
                }
                if (state == TorrentSafStorageService.CREATION_READY) {
                    if (resultLength <= 0
                            || resultLength > TorrentSafStorageService.MAX_CREATION_RESULT)
                        return null;
                    CreationAssembly assembly = CreationAssembly.create((int) resultLength);
                    if (assembly == null)
                        return null;
                    while (!assembly.complete()) {
                        if (owner.canceled()
                                || android.os.SystemClock.elapsedRealtime() >= deadline)
                            return null;
                        final int offset = assembly.offset();
                        final int count =
                                Math.min(TorrentSafPolicy.MAX_TRANSFER, assembly.remaining());
                        Outcome<byte[]> partOutcome = creationCall(owner,
                                session
                                -> session.remote.readCreation(
                                        jobToken, offset, count, session.operation),
                                null);
                        byte[] part = partOutcome.value();
                        if (partOutcome.failure() != Failure.NONE || part == null
                                || part.length != count || !assembly.append(part))
                            return null;
                    }
                    Outcome<Boolean> finishOutcome = creationCall(owner,
                            session
                            -> session.remote.finishCreation(jobToken, session.operation),
                            false);
                    if (finishOutcome.failure() != Failure.NONE
                            || !Boolean.TRUE.equals(finishOutcome.value()))
                        return null;
                    finished = true;
                    return assembly.take();
                }
                if (state == TorrentSafStorageService.CREATION_FAILED
                        || state == TorrentSafStorageService.CREATION_CANCELED)
                    return null;
                if (resultLength != 0)
                    return null;
                try {
                    owner.await(200);
                } catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    return null;
                }
            }
        } finally {
            Creation.Binding abandoned = owner.abandon();
            if (!finished && abandoned != null)
                cancelCreationQueued(abandoned.session(), abandoned.token());
        }
    }

    static boolean export(Uri target, byte[] metadata, TorrentSafTransfer.Export owner) {
        if (target == null || !"content".equals(target.getScheme()) || metadata == null
                || metadata.length == 0 || metadata.length > 8 * 1024 * 1024 || owner.canceled())
            return false;
        byte[] owned = metadata.clone();
        // Each chunk is its own bounded Binder operation. A
        // multi-megabyte export must not consume one broker deadline
        // and then destroy every unrelated torrent handle. The
        // truncating open is authorized by a one-shot capability that
        // binds this caller, this URI, this length and this document
        // identity.
        long token = exportCall(owner,
                session
                -> session.remote.prepareExport(target.toString(), owned.length, session.operation),
                0L);
        if (token == 0)
            return false;
        long handle = exportCall(
                owner, session -> session.remote.openExport(token, session.operation), 0L);
        if (handle == 0)
            return false;
        boolean committed = false;
        try {
            for (int offset = 0; offset < owned.length; offset += 16384) {
                if (owner.canceled())
                    return false;
                final int at = offset;
                byte[] chunk =
                        java.util.Arrays.copyOfRange(owned, at, Math.min(owned.length, at + 16384));
                if (!exportCall(owner,
                            session
                            -> session.remote.write(handle, at, chunk, session.operation),
                            false))
                    return false;
            }
            committed = exportCall(owner,
                    session -> session.remote.finishExport(handle, true, session.operation), false);
            return committed;
        } finally {
            if (!committed) {
                try {
                    // Cancellation stops writes but must not suppress
                    // cleanup of a known handle on its original broker.
                    call(session
                            -> owner.canAbort(session.generation)
                                    && session.remote.finishExport(
                                            handle, false, session.operation),
                            false);
                } catch (RuntimeException ignored) {
                }
            }
        }
    }
    public static boolean remove(long root, String path, long length) {
        if (!TorrentSafStorageService.validPath(path) || length < 0)
            return false;
        // Deletion is size-independent: after a failed or partial
        // export/write the document no longer matches the declared size
        // and openFile() would refuse to resolve it. The relative
        // resolution still requires the persisted tree grant, the exact
        // document identity and the same caller. `length` remains part
        // of the native call contract; it is not trusted.
        return Boolean.TRUE.equals(run(session -> {
            long id = rootId(session, root);
            return id != 0 && session.remote.deleteByRelative(id, path, session.operation);
        }, false).value());
    }
    /*
     * Removes one empty directory below a tree root. Prepared for
     * engine cleanup of a fully removed torrent; the broker refuses a
     * directory with children.
     */
    static boolean removeEmptyDirectory(long root, String path) {
        if (!TorrentSafStorageService.validPath(path))
            return false;
        return Boolean.TRUE.equals(run(session -> {
            long id = rootId(session, root);
            return id != 0 && session.remote.removeEmptyDirectory(id, path, session.operation);
        }, false).value());
    }
    /**
     * Human-readable payload-storage state for the torrent list.
     *
     * <p>Worker threads only. It reads the persisted grant map, queries
     * the live {@code UriPermission} set through the system service and
     * may re-arm a bounded broker bind, so a main-thread caller would
     * block on IPC: {@link RouterService#readTorrentStorageStatus} is
     * the UI-facing entry point that runs this on the SAF lane.</p>
     *
     * <p>Strings are closed presentation tokens (no URI, document name
     * or account data) and double as the bounded UI recovery path: an
     * exhausted bind budget is re-armed at most once per stability
     * window, so a refresh can recover a transient failure without
     * letting a broken provider spawn and kill a broker on every tick.
     * The main thread maps them to localized resources. Reports
     * {@link #STATUS_PRIVATE} when the torrent has no mapping.</p>
     */
    static final String STATUS_UNAVAILABLE = "unavailable";
    static final String STATUS_PRIVATE = "private";
    static final String STATUS_REVOKED = "revoked";
    static final String STATUS_READ_ONLY = "read-only";
    static final String STATUS_CANCELLING = "cancelling";
    static final String STATUS_BROKER_UNAVAILABLE = "broker-unavailable";
    static final String STATUS_RECONNECTING = "reconnecting";
    static final String STATUS_CONNECTED = "connected";

    static String status(String tunnel, String hash) {
        if (tunnel == null || tunnel.isEmpty() || hash == null || !hash.matches("[0-9a-fA-F]{40}"))
            return STATUS_UNAVAILABLE;
        synchronized (lock) {
            if (context == null)
                return STATUS_UNAVAILABLE;
            String key = tunnel + ":" + hash.toLowerCase(java.util.Locale.ROOT);
            String uri = mappingAuthority.read(key, "",
                    ()
                            -> context
                                    .getSharedPreferences(
                                            "torrent-saf-grants", Context.MODE_PRIVATE)
                                    .getString(key, null));
            if ("".equals(uri))
                return STATUS_UNAVAILABLE;
            if (uri == null)
                return STATUS_PRIVATE;
            boolean readPermission = false, writePermission = false;
            for (android.content.UriPermission grant :
                    context.getContentResolver().getPersistedUriPermissions())
                if (grant.getUri().toString().equals(uri)) {
                    readPermission |= grant.isReadPermission();
                    writePermission |= grant.isWritePermission();
                }
            if (!readPermission)
                return STATUS_REVOKED;
            if (!writePermission)
                return STATUS_READ_ONLY;
            if (retiringBinder != null)
                return STATUS_CANCELLING;
            if (budget.exhausted()) {
                // A status refresh is the bounded UI recovery path: a
                // transient bind failure must not require an
                // application restart, while the stability floor keeps
                // a broken policy from spawning and killing a broker on
                // every refresh.
                retryBindingLocked();
                if (budget.exhausted())
                    return STATUS_BROKER_UNAVAILABLE;
            }
            if (remote == null)
                return STATUS_RECONNECTING;
            return STATUS_CONNECTED;
        }
    }
    /*
     * Drops a local capability whose broker descriptor can no longer be
     * used. Only an authoritative failure reaches this path: a busy
     * local queue or a client deadline keeps the capability and leaves
     * the piece to the caller.
     */
    private static void invalidate(long handle) {
        File file;
        Session session;
        long remoteId;
        synchronized (lock) {
            file = files.remove(handle);
            if (file == null || file.remoteId == 0 || remote == null
                    || file.generation != generation)
                return;
            remoteId = file.remoteId;
            session = sessionLocked();
        }
        if (session == null)
            return;
        final long id = remoteId;
        execute(session, current -> {
            current.remote.closeFile(id);
            return true;
        }, false, android.os.SystemClock.elapsedRealtime() + OPERATION_TIMEOUT_MS, false);
    }
    public static void close(long handle) {
        Session session;
        long remoteId;
        synchronized (lock) {
            File file = files.remove(handle);
            // Local teardown must never wait for a broker which no
            // longer owns this descriptor, or trigger recovery just to
            // close a dead token.
            if (file == null || remote == null || file.generation != generation
                    || file.remoteId == 0)
                return;
            remoteId = file.remoteId;
            session = sessionLocked();
        }
        if (session == null)
            return;
        final long id = remoteId;
        execute(session, current -> {
            current.remote.closeFile(id);
            return true;
        }, false, android.os.SystemClock.elapsedRealtime() + OPERATION_TIMEOUT_MS, false);
    }
    public static void release(long root) {
        Session session;
        long remoteId;
        synchronized (lock) {
            Root entry = roots.remove(root);
            authorized.entrySet().removeIf(item -> item.getValue() == root);
            files.entrySet().removeIf(item -> item.getValue().root == root);
            if (entry == null || remote == null || entry.generation != generation
                    || entry.remoteId == 0)
                return;
            remoteId = entry.remoteId;
            session = sessionLocked();
        }
        if (session == null)
            return;
        final long id = remoteId;
        execute(session, current -> {
            current.remote.revokeTree(id);
            return true;
        }, false, android.os.SystemClock.elapsedRealtime() + OPERATION_TIMEOUT_MS, false);
    }
    // Caller holds lock. Tokens are never reused, including across
    // generations.
    private static Session sessionLocked() {
        if (nextOperation == Long.MAX_VALUE)
            return null;
        return new Session(remote, generation, nextOperation++);
    }
    /** One read-only scan owned by a router control session. Only
     * the SAF worker reads or imports bytes. Closing cancels the
     * admitted operation and cannot undo a submitted native import. */
    static final class Inbox {
        final String selection;
        final int tunnel;
        private final int[] sizes = new int[8];
        private volatile boolean closed;
        private volatile Session active;
        private volatile long token;
        private long binding;
        private String revision;

        Inbox(String selection, int tunnel) {
            this.selection = selection;
            this.tunnel = tunnel;
        }

        private String sessionRevision() {
            String request = "I2PDTUI/1 TORRENT-SESSION " + tunnel;
            var fields = TorrentControl.fields(I2PD_JNI.torrentCommand(
                    request.getBytes(java.nio.charset.StandardCharsets.UTF_8)));
            String value = fields.getOrDefault("session.startupRevision", "");
            if (!value.matches("[1-9][0-9]{0,18}"))
                throw new IllegalArgumentException();
            return value;
        }

        private <T> T transaction(Operation<T> action, java.util.function.BooleanSupplier stale) {
            return call(session -> {
                active = session;
                try {
                    if (closed || stale.getAsBoolean()
                            || (binding != 0 && binding != session.generation))
                        return null;
                    binding = session.generation;
                    T value = action.run(session);
                    return closed || stale.getAsBoolean() ? null : value;
                } finally {
                    active = null;
                }
            }, null);
        }

        String scan(String tree, java.util.function.BooleanSupplier stale) {
            token = 0;
            revision = sessionRevision();
            String[] rows = transaction(session -> {
                var response = session.remote.scanInbox(tree, session.operation);
                if (response == null || response.length < 1 || response.length > 9
                        || response[0] == null || !response[0].matches("[1-9][0-9]{0,18}"))
                    return null;
                final long admitted;
                try {
                    admitted = Long.parseLong(response[0]);
                } catch (NumberFormatException invalid) {
                    return null;
                }
                if (admitted <= 0)
                    return null;
                token = admitted;
                if (closed)
                    session.remote.closeInbox(admitted);
                return response;
            }, stale);
            if (rows == null || token <= 0)
                return "";
            int remaining = TorrentControl.MAX_IMPORT_BYTES;
            var text = new StringBuilder("ready");
            for (int i = 1; i < rows.length; i++) {
                var row = TorrentDocumentReader.preview(rows[i]);
                if (row.size() > remaining)
                    return "";
                remaining -= row.size();
                sizes[i - 1] = row.size();
                text.append('\n').append(rows[i]);
            }
            return text.toString();
        }

        String approve(int index, java.util.function.BooleanSupplier stale) {
            if (closed || token <= 0 || index < 0 || index >= sizes.length || sizes[index] <= 0)
                return "";
            byte[] data = new byte[sizes[index]];
            sizes[index] = 0;
            for (int offset = 0; offset < data.length;) {
                final int start = offset;
                byte[] part = transaction(session
                        -> session.remote.readInbox(token, index, start, session.operation),
                        stale);
                if (part == null
                        || part.length
                                != Math.min(data.length - offset, TorrentSafPolicy.MAX_TRANSFER))
                    return "";
                System.arraycopy(part, 0, data, offset, part.length);
                offset += part.length;
            }
            if (closed || stale.getAsBoolean() || revision == null
                    || !revision.equals(sessionRevision()))
                return "";
            // This check commits admission against close and rebind.
            // Neither lock may be held across the native import.
            synchronized (lock) {
                if (binding != generation || remote == null || closed || stale.getAsBoolean())
                    return "";
            }
            return I2PD_JNI.importTorrent(tunnel, data);
        }

        void close() {
            synchronized (lock) {
                if (closed)
                    return;
                closed = true;
            }
            Session operation = active;
            if (operation != null)
                cancelOperation(operation);
            final long ticket = token;
            if (ticket <= 0)
                return;
            try {
                calls.execute(() -> {
                    ITorrentSafStorage selected;
                    synchronized (lock) {
                        if (binding != generation || remote == null)
                            return;
                        selected = remote;
                    }
                    try {
                        selected.closeInbox(ticket);
                    } catch (android.os.RemoteException | RuntimeException ignored) {
                        // Broker death or expiry also drops the ticket.
                    }
                });
            } catch (java.util.concurrent.RejectedExecutionException busy) {
                // Local authority is gone. The broker bounds retention.
            }
        }
    }

    private static <T> T call(Operation<T> action, T fallback) {
        return run(action, fallback).value();
    }
    private static <T> T exportCall(
            TorrentSafTransfer.Export owner, Operation<T> action, T fallback) {
        if (owner.canceled())
            return fallback;
        return call(session -> {
            Runnable cancel = () -> cancelOperation(session);
            if (!owner.begin(session.generation, cancel))
                return fallback;
            try {
                return action.run(session);
            } finally {
                owner.end(cancel);
            }
        }, fallback);
    }
    private static <T> Outcome<T> run(Operation<T> action, T fallback) {
        Session session;
        long deadline = android.os.SystemClock.elapsedRealtime() + BIND_WAIT_MS;
        synchronized (lock) {
            while (remote == null) {
                scheduleBind();
                long remaining = deadline - android.os.SystemClock.elapsedRealtime();
                if (remaining <= 0
                        || android.os.Looper.myLooper() == android.os.Looper.getMainLooper())
                    return Outcome.of(fallback, Failure.UNAVAILABLE);
                try {
                    lock.wait(remaining);
                } catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    return Outcome.of(fallback, Failure.UNAVAILABLE);
                }
            }
            session = sessionLocked();
        }
        if (session == null)
            return Outcome.of(fallback, Failure.BUSY);
        return execute(session, action, fallback,
                android.os.SystemClock.elapsedRealtime() + OPERATION_TIMEOUT_MS, true);
    }
    /*
     * One bounded transaction on the single IPC thread. Only death or
     * an unusable frame may replace the broker: a busy local queue, a
     * slow provider and a client deadline return a typed retryable
     * fallback.
     */
    private static <T> Outcome<T> execute(
            Session session, Operation<T> action, T fallback, long deadline, boolean recover) {
        java.util.concurrent.Future<Outcome<T>> future = null;
        try {
            if (deadline - android.os.SystemClock.elapsedRealtime() <= 0)
                return Outcome.of(fallback, Failure.TIMEOUT);
            future = calls.submit(() -> {
                synchronized (lock) {
                    if (generation != session.generation || remote != session.remote)
                        return Outcome.of(fallback, Failure.UNAVAILABLE);
                }
                // Never send a payload frame before the broker identity
                // for this binding has been authenticated.
                if (!ensureBroker(session))
                    return Outcome.of(fallback, Failure.PROTOCOL);
                // Authentication itself can consume the caller's deadline.
                // Admit the payload only while this binding is current.
                synchronized (lock) {
                    if (generation != session.generation || remote != session.remote
                            || Thread.currentThread().isInterrupted())
                        return Outcome.of(fallback, Failure.UNAVAILABLE);
                    if (deadline - android.os.SystemClock.elapsedRealtime() <= 0)
                        return Outcome.of(fallback, Failure.TIMEOUT);
                }
                return Outcome.of(action.run(session), Failure.NONE);
            });
            long remaining = deadline - android.os.SystemClock.elapsedRealtime();
            if (remaining <= 0)
                throw new java.util.concurrent.TimeoutException();
            Outcome<T> outcome = future.get(remaining, TimeUnit.MILLISECONDS);
            synchronized (lock) {
                if (generation != session.generation || remote != session.remote)
                    return Outcome.of(fallback, Failure.UNAVAILABLE);
                budget.answered(android.os.SystemClock.elapsedRealtime());
            }
            return outcome;
        } catch (java.util.concurrent.RejectedExecutionException busy) {
            // The IPC thread is occupied by an earlier call. Answer
            // with the typed fallback and let the caller retry; nothing
            // is retired.
            return Outcome.of(fallback, Failure.BUSY);
        } catch (java.util.concurrent.TimeoutException timeout) {
            if (future != null)
                future.cancel(true);
            // Advisory cancellation only. The broker owns its own
            // deadlines and process lifetime; the client must not
            // retire over a slow provider.
            cancelOperation(session);
            return Outcome.of(fallback, Failure.TIMEOUT);
        } catch (java.util.concurrent.ExecutionException failed) {
            if (future != null)
                future.cancel(true);
            Throwable cause = failed.getCause();
            boolean ambiguous = cause instanceof android.os.RemoteException
                    || !session.remote.asBinder().isBinderAlive();
            if (ambiguous && recover)
                // Retire this session on an ambiguous Binder failure.
                // A replacement remains fenced until Binder death.
                retire(session);
            return Outcome.of(fallback, ambiguous ? Failure.PROTOCOL : Failure.UNAVAILABLE);
        } catch (InterruptedException interrupted) {
            if (future != null)
                future.cancel(true);
            Thread.currentThread().interrupt();
            // The executor interruption cannot cancel a remote provider.
            cancelOperation(session);
            return Outcome.of(fallback, Failure.UNAVAILABLE);
        }
    }
    @FunctionalInterface
    interface CreationCancelCall {
        boolean cancel(Session session, long token, long operation) throws Exception;
    }
    /*
     * Dispatch one creation-token cancellation on the single IPC lane.
     * The admitting binding is rechecked both before queueing and when
     * the queued task runs so a replacement broker never receives an old
     * token. A saturated or retired lane refuses the task instead of
     * calling Binder on the caller thread.
     */
    static boolean queueCreationCancel(java.util.concurrent.Executor lane, Session captured,
            long token, long operation, java.util.function.BooleanSupplier currentBinding,
            CreationCancelCall call) {
        if (lane == null || captured == null || token <= 0 || operation <= 0
                || currentBinding == null || call == null || !currentBinding.getAsBoolean())
            return false;
        try {
            lane.execute(() -> {
                if (!currentBinding.getAsBoolean())
                    return;
                try {
                    call.cancel(captured, token, operation);
                } catch (Exception ignored) {
                }
            });
            return true;
        } catch (java.util.concurrent.RejectedExecutionException busy) {
            return false;
        }
    }
    // Caller holds no monitor; allocate a fresh operation token only while
    // the captured binding is still current.
    private static long nextCancelOperation(Session captured) {
        synchronized (lock) {
            if (captured == null || captured.remote == null || remote != captured.remote
                    || generation != captured.generation || nextOperation == Long.MAX_VALUE)
                return 0;
            return nextOperation++;
        }
    }
    // Already on the single IPC thread: generation-fence the captured
    // token then present the cancellation on that same broker.
    private static void cancelCreationOnIpc(Session session, long token) {
        if (session == null || session.remote == null || token <= 0)
            return;
        long operation = nextCancelOperation(session);
        if (operation <= 0)
            return;
        try {
            session.remote.cancelCreation(token, operation);
        } catch (android.os.RemoteException | RuntimeException failure) {
            if (!session.remote.asBinder().isBinderAlive())
                brokerDied(session.generation, session.remote.asBinder());
        }
    }
    private static void cancelCreationQueued(Session captured, long token) {
        if (captured == null || captured.remote == null || token <= 0)
            return;
        long operation = nextCancelOperation(captured);
        if (operation <= 0)
            return;
        queueCreationCancel(calls, captured, token, operation,
                () -> {
                    synchronized (lock) {
                        return remote == captured.remote && generation == captured.generation;
                    }
                },
                (session, value, cancel) -> {
                    try {
                        return session.remote.cancelCreation(value, cancel);
                    } catch (android.os.RemoteException | RuntimeException failure) {
                        if (!session.remote.asBinder().isBinderAlive()) {
                            brokerDied(session.generation, session.remote.asBinder());
                        }
                        return false;
                    }
                });
    }
    private static void cancelOperation(Session session) {
        BrokerAuthority authority;
        synchronized (lock) {
            if (generation != session.generation || remote != session.remote)
                return;
            authority = brokerAuthority;
        }
        try {
            if (authority != null)
                authority.control().cancel(session.operation);
        } catch (android.os.RemoteException | RuntimeException failure) {
            if (!session.remote.asBinder().isBinderAlive())
                brokerDied(session.generation, session.remote.asBinder());
        }
    }
    private TorrentSafStorage() {
    }
}
