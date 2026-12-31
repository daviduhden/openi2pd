/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: capability-based SAF payload and creation broker (protocol v5).
 *
 * Owns document descriptors in a separate process and never exports raw
 * FDs. Authorization is the application UID plus the exact (uid, pid)
 * owner recorded on every root, handle, operation and export token.
 * Admission is bounded and answers with a typed failure instead of
 * throwing across Binder. Data operations escalate in two stages:
 * cancel the provider call first, retire the process only when the same
 * operation is still registered afterwards.
 */
package dev.uhden.i2pd.router;

import android.app.Service;
import android.content.Intent;
import android.content.UriPermission;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.CancellationSignal;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import java.io.IOException;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/*
 * Owns provider descriptors and serves the app-private SAF Binder
 * interface. The separate process runs under the application UID; it is
 * containment, not an independent Android permission boundary. Each
 * root, file, operation and export grant additionally belongs to the
 * creating caller's UID and PID.
 *
 * <p>Provider work is serialized by {@code ioLock}. Cancellation and
 * retirement remain available through a separate control path, and the
 * watchdog is armed only once an admitted operation reaches the
 * provider. Descriptor ownership stays in this service; no descriptor
 * is transferred to the router process.</p>
 */
public class TorrentSafStorageService extends Service {
    /**
     * Wire contract version reported by {@link
     * ITorrentSafStorage#apiVersion()}.
     */
    static final int API_VERSION = ITorrentSafStorage.API_VERSION;
    // Admission bounds. An over-limit request returns its typed failure
    // and never retires the broker process.
    static final int MAX_OPERATIONS = 8;
    static final int MAX_HANDLES = 4096;
    static final int MAX_ROOTS = 128;
    static final int MAX_EXPORTS = 8;
    static final long MAX_FILE = 1L << 40;
    static final long MAX_EXPORT = 8L * 1024 * 1024;
    static final long MAX_TEXT = 8192;
    private static final int MAX_PARTS = 32;
    private static final int MAX_PART = 255;
    private static final int MAX_CHILDREN = 20000;
    /* One-shot lifetime of a prepared export capability. */
    static final long EXPORT_TTL_MS = 30_000;
    /*
     * First watchdog stage: abort the provider call, keep every other
     * handle.
     */
    static final long CANCEL_DEADLINE_MS = 15_000;
    /*
     * Second stage: fence only a provider that ignored cancellation.
     */
    static final long KILL_DEADLINE_MS = 30_000;

    // Creation jobs have their own bounded registry, overall deadline and
    // per-read stall stages; payload watchdog bounds never apply to the
    // whole hashing job.
    static final int MAX_CREATION_JOBS = 2;
    static final int MAX_CREATION_RESULT = 8 * 1024 * 1024;
    static final long CREATION_DEADLINE_MS = 30 * 60 * 1000L;
    static final long CREATION_STALL_CANCEL_MS = 30_000;
    static final long CREATION_STALL_FENCE_MS = 60_000;
    static final long CREATION_STALL_CHECK_MS = 5_000;
    static final long CREATION_TERMINAL_TTL_MS = 120_000;
    static final int CREATION_RUNNING = 0;
    static final int CREATION_READY = 1;
    static final int CREATION_FAILED = 2;
    static final int CREATION_CANCELED = 3;

    /* Exact process identity of one Binder caller. */
    record Caller(int uid, int pid) {}

    private record Root(Uri uri, boolean writable, Caller owner) {}

    private static final class File {
        final long root;
        final Uri uri;
        final ParcelFileDescriptor fd;
        // Declared logical length used for range admission, deletion and
        // export completion; it is not trusted as the observed size.
        final long length;
        // Last verified descriptor size for tree handles. A shorter
        // existing write-mode document may remain partial or
        // provider-rounded up to its declared bound and is updated only
        // after a successful bounded write.
        volatile long verified;
        final boolean writable;
        final String documentId;
        final Caller owner;

        File(long root, Uri uri, ParcelFileDescriptor fd, long length, long verified,
                boolean writable, String documentId, Caller owner) {
            this.root = root;
            this.uri = uri;
            this.fd = fd;
            this.length = length;
            this.verified = verified;
            this.writable = writable;
            this.documentId = documentId;
            this.owner = owner;
        }
    }

    /*
     * Broker process identity. The generation is a non-zero CSPRNG
     * value chosen at service creation; retirement is a one-shot latch
     * so a duplicated, stale or replayed retire(generation) cannot
     * fence a replacement broker. Framework-free so JVM tests can pin
     * the contract.
     */
    static final class BrokerIdentity {
        private final long generation;
        private final AtomicBoolean retired = new AtomicBoolean();

        BrokerIdentity(long candidate) {
            long positive = candidate & Long.MAX_VALUE;
            generation = positive == 0 ? 1 : positive;
        }

        long generation() {
            return generation;
        }

        boolean retired() {
            return retired.get();
        }

        /*
         * One-shot process fence used by the internal watchdog
         * escalation.
         */
        boolean firstRetirement() {
            return retired.compareAndSet(false, true);
        }

        /*
         * One-shot retirement requested by a client for this exact
         * generation.
         */
        boolean claimRetirement(long requested) {
            return requested > 0 && requested == generation && firstRetirement();
        }
    }

    /*
     * Bounded, framework-free operation registry shared with JVM tests.
     * It performs no synchronization of its own: every caller holds the
     * broker's operation lock.
     */
    static final class Admission<T> {
        record Slot<T>(long operation, Caller owner, T value) {}

        private final Map<Long, Slot<T>> slots = new HashMap<>();

        Slot<T> admit(long operation, Caller owner, T value) {
            if (owner == null || operation <= 0 || slots.size() >= MAX_OPERATIONS
                    || slots.containsKey(operation))
                return null;
            Slot<T> slot = new Slot<>(operation, owner, value);
            slots.put(operation, slot);
            return slot;
        }

        Slot<T> find(long operation) {
            return slots.get(operation);
        }

        Slot<T> release(long operation) {
            return slots.remove(operation);
        }

        boolean registered(long operation, T value) {
            Slot<T> slot = slots.get(operation);
            return slot != null && slot.value() == value;
        }

        int size() {
            return slots.size();
        }

        void clear() {
            slots.clear();
        }
    }

    /*
     * One-shot export capabilities. A token authorizes exactly one
     * truncating open of exactly one document identity by exactly one
     * caller. Guarded by the broker's io lock; it performs no
     * synchronization of its own.
     */
    static final class ExportGrants {
        record Grant(Caller owner, String uri, long length, String documentId, long expiresAt) {}

        private final Map<Long, Grant> grants = new HashMap<>();

        boolean prepare(
                long token, Caller owner, String uri, long length, String documentId, long now) {
            prune(now);
            if (owner == null || token <= 0 || uri == null || uri.isEmpty()
                    || uri.length() > MAX_TEXT || length <= 0 || length > MAX_EXPORT
                    || documentId == null || documentId.isEmpty() || grants.size() >= MAX_EXPORTS
                    || grants.containsKey(token))
                return false;
            grants.put(token, new Grant(owner, uri, length, documentId, now + EXPORT_TTL_MS));
            return true;
        }

        /*
         * Looks up one live token without consuming it. Returns null
         * for an unknown, expired or foreign token; a foreign
         * presentation does not burn the owner's capability.
         */
        Grant inspect(long token, Caller caller, long now) {
            prune(now);
            Grant grant = grants.get(token);
            if (grant == null || caller == null || !grant.owner().equals(caller))
                return null;
            return grant;
        }

        /*
         * Consumes one token. Returns null for an unknown, expired or
         * foreign token; a foreign presentation does not burn the
         * owner's capability.
         */
        Grant consume(long token, Caller caller, long now) {
            Grant grant = inspect(token, caller, now);
            if (grant == null)
                return null;
            grants.remove(token);
            return grant;
        }

        boolean contains(long token) {
            return grants.containsKey(token);
        }

        int size() {
            return grants.size();
        }

        void clear() {
            grants.clear();
        }

        private void prune(long now) {
            grants.values().removeIf(grant -> grant.expiresAt() <= now);
        }
    }

    /*
     * One bounded creation job. Provider work runs under ioLock in the
     * creation executor, but only the job authority and result are
     * fenced on deadline or stall; the broker process and unrelated
     * payload handles are never retired for a creation failure.
     */
    static final class CreationJob {
        final long token;
        final long generation;
        final long operation;
        final Caller owner;
        final Object control;
        final String source;
        final boolean tree;
        final int pieceLength;
        final boolean privateTorrent;
        final String[] trackers;
        final int[] trackerTiers;
        final String comment;
        final String createdBy;
        final String[] webSeeds;
        final long deadline;
        volatile int state = CREATION_RUNNING;
        volatile long progress;
        volatile long lastActivityAt;
        volatile long terminalAt;
        volatile boolean fenced;
        volatile boolean stallCanceled;
        volatile boolean started;
        volatile Runnable cancelAction = () -> {
        };
        volatile ScheduledFuture<?> deadlineTask;
        volatile ScheduledFuture<?> stallTask;
        byte[] result;
        int nextOffset;

        CreationJob(long token, long generation, Caller owner, Object control, long operation,
                String source, boolean tree, int pieceLength, boolean privateTorrent,
                String[] trackers, int[] trackerTiers, String comment, String createdBy,
                String[] webSeeds, long deadline, long now) {
            this.token = token;
            this.generation = generation;
            this.owner = owner;
            this.control = control;
            this.operation = operation;
            this.source = source;
            this.tree = tree;
            this.pieceLength = pieceLength;
            this.privateTorrent = privateTorrent;
            this.trackers = trackers.clone();
            this.trackerTiers = trackerTiers == null ? null : trackerTiers.clone();
            this.comment = comment;
            this.createdBy = createdBy;
            this.webSeeds = webSeeds.clone();
            this.deadline = deadline;
            this.lastActivityAt = now;
        }
    }

    /*
     * Framework-free creation job table. All state transitions are
     * serialized here; no method calls provider or external callbacks
     * while holding this monitor. A token is owner/generation bound and
     * result chunks are contiguous, exact and capped at 16 KiB.
     */
    static final class Creations {
        private final Map<Long, CreationJob> jobs = new HashMap<>();

        synchronized CreationJob admit(long token, long generation, Caller owner, Object control,
                long operation, String source, boolean tree, int pieceLength,
                boolean privateTorrent, String[] trackers, int[] trackerTiers, String comment,
                String createdBy, String[] webSeeds, long deadline, long now) {
            pruneLocked(now);
            if (token <= 0 || generation <= 0 || owner == null || control == null || operation <= 0
                    || source == null || source.isEmpty() || source.length() > MAX_TEXT
                    || !TorrentSafCreator.validPieceLength(pieceLength) || trackers == null
                    || trackers.length > TorrentControl.MAX_SAF_TRACKERS || webSeeds == null
                    || webSeeds.length > TorrentControl.MAX_CREATE_WEB_SEEDS || comment == null
                    || comment.length() > TorrentControl.MAX_CREATE_COMMENT_BYTES
                    || createdBy == null
                    || createdBy.length() > TorrentControl.MAX_CREATE_CREATED_BY_BYTES
                    || deadline <= now || jobs.size() >= MAX_CREATION_JOBS
                    || jobs.containsKey(token))
                return null;
            for (String tracker : trackers)
                if (tracker == null || tracker.isEmpty() || tracker.length() > 2048)
                    return null;
            if (trackerTiers != null && trackerTiers.length != trackers.length)
                return null;
            for (String seed : webSeeds)
                if (seed == null || seed.isEmpty()
                        || seed.length() > TorrentControl.MAX_CREATE_WEB_SEED_LENGTH)
                    return null;
            try {
                TorrentControl.trackerTiers(trackers, trackerTiers, privateTorrent);
            } catch (RuntimeException invalid) {
                return null;
            }
            CreationJob job = new CreationJob(token, generation, owner, control, operation, source,
                    tree, pieceLength, privateTorrent, trackers, trackerTiers, comment, createdBy,
                    webSeeds, deadline, now);
            jobs.put(token, job);
            return job;
        }

        synchronized boolean contains(long token) {
            return jobs.containsKey(token);
        }

        synchronized int size() {
            return jobs.size();
        }

        synchronized CreationJob owned(long token, long generation, Caller caller, Object control) {
            CreationJob job = jobs.get(token);
            if (job == null || job.generation != generation || control == null
                    || job.control != control || !sameOwner(job.owner, caller))
                return null;
            return job;
        }

        synchronized List<CreationJob> cancelForControl(Object control, long now) {
            var dropped = new ArrayList<CreationJob>();
            if (control == null)
                return dropped;
            var entries = jobs.values().iterator();
            while (entries.hasNext()) {
                CreationJob job = entries.next();
                if (job.control != control)
                    continue;
                job.result = null;
                job.nextOffset = 0;
                job.fenced = true;
                if (job.state == CREATION_RUNNING)
                    job.state = CREATION_CANCELED;
                job.terminalAt = now;
                entries.remove();
                dropped.add(job);
            }
            return dropped;
        }

        synchronized CreationJob findByOperation(
                long operation, Object control, Caller owner, long generation) {
            for (CreationJob job : jobs.values())
                if (job.operation == operation && control != null && job.control == control
                        && job.generation == generation && sameOwner(job.owner, owner))
                    return job;
            return null;
        }

        synchronized boolean markRunning(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || job.fenced || now >= job.deadline)
                return false;
            job.lastActivityAt = now;
            job.stallCanceled = false;
            job.started = true;
            return true;
        }

        synchronized boolean activity(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || job.fenced || now >= job.deadline)
                return false;
            job.lastActivityAt = now;
            return true;
        }

        synchronized void progress(CreationJob job, long bytes, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || bytes < 0
                    || bytes > TorrentSafCreator.MAX_BYTES)
                return;
            if (bytes > job.progress)
                job.progress = bytes;
            job.lastActivityAt = now;
        }

        synchronized boolean publishResult(CreationJob job, byte[] metadata, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || job.fenced || !job.started
                    || now >= job.deadline || metadata == null || metadata.length <= 0
                    || metadata.length > MAX_CREATION_RESULT)
                return false;
            job.result = metadata;
            job.nextOffset = 0;
            job.state = CREATION_READY;
            job.terminalAt = now;
            return true;
        }

        synchronized boolean fail(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING)
                return false;
            job.result = null;
            job.nextOffset = 0;
            job.state = CREATION_FAILED;
            job.fenced = true;
            job.terminalAt = now;
            return true;
        }

        synchronized boolean cancel(CreationJob job, long now) {
            if (!current(job))
                return false;
            job.result = null;
            job.nextOffset = 0;
            job.state = CREATION_CANCELED;
            job.fenced = true;
            job.terminalAt = now;
            jobs.remove(job.token, job);
            return true;
        }

        synchronized boolean finish(CreationJob job, long now) {
            if (job == null || !jobs.remove(job.token, job))
                return false;
            if (job.state == CREATION_RUNNING) {
                job.state = CREATION_CANCELED;
                job.fenced = true;
            }
            job.result = null;
            job.nextOffset = 0;
            job.terminalAt = now;
            return true;
        }

        synchronized long[] status(CreationJob job) {
            if (!current(job))
                return null;
            long length = job.state == CREATION_READY && job.result != null ? job.result.length : 0;
            return new long[] {job.state, job.progress, length};
        }

        synchronized byte[] read(CreationJob job, int offset, int count) {
            if (job == null || !current(job) || job.state != CREATION_READY || job.result == null
                    || offset < 0 || count < 1 || count > TorrentSafPolicy.MAX_TRANSFER
                    || offset != job.nextOffset || offset > job.result.length - count)
                return null;
            byte[] part = Arrays.copyOfRange(job.result, offset, offset + count);
            job.nextOffset = offset + count;
            return part;
        }

        synchronized boolean markExpired(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || now < job.deadline)
                return false;
            job.result = null;
            job.nextOffset = 0;
            job.state = CREATION_FAILED;
            job.fenced = true;
            job.terminalAt = now;
            return true;
        }

        synchronized boolean markStalled(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || job.fenced
                    || now - job.lastActivityAt < CREATION_STALL_FENCE_MS)
                return false;
            job.result = null;
            job.nextOffset = 0;
            job.state = CREATION_FAILED;
            job.fenced = true;
            job.terminalAt = now;
            return true;
        }

        synchronized boolean requestStallCancel(CreationJob job, long now) {
            if (!current(job) || job.state != CREATION_RUNNING || job.fenced || job.stallCanceled
                    || now - job.lastActivityAt < CREATION_STALL_CANCEL_MS)
                return false;
            job.stallCanceled = true;
            return true;
        }

        synchronized List<CreationJob> takeAll() {
            var dropped = new ArrayList<>(jobs.values());
            for (CreationJob job : dropped) {
                job.result = null;
                job.fenced = true;
                if (job.state == CREATION_RUNNING)
                    job.state = CREATION_CANCELED;
            }
            jobs.clear();
            return dropped;
        }

        private boolean current(CreationJob job) {
            return job != null && jobs.get(job.token) == job;
        }

        private void pruneLocked(long now) {
            var entries = jobs.values().iterator();
            while (entries.hasNext()) {
                CreationJob job = entries.next();
                if (job.state != CREATION_RUNNING && job.terminalAt > 0
                        && now - job.terminalAt >= CREATION_TERMINAL_TTL_MS) {
                    job.result = null;
                    entries.remove();
                }
            }
        }
    }

    /* One admitted operation and its two watchdog stages. */
    private static final class Operation {
        final long token;
        final Caller owner;
        final Control control;
        final CancellationSignal signal = new CancellationSignal();
        ScheduledFuture<?> cancelDeadline;
        ScheduledFuture<?> killDeadline;

        Operation(long token, Caller owner, Control control) {
            this.token = token;
            this.owner = owner;
            this.control = control;
        }
    }

    private static final ThreadFactory WATCHDOG_THREADS = runnable -> {
        Thread thread = new Thread(runnable, "saf-watchdog");
        thread.setDaemon(true);
        return thread;
    };

    // Lock order: ioLock may take operationLock; nothing takes ioLock
    // while holding operationLock. Control transactions never take
    // ioLock. The creation registry is a leaf monitor: no code holds it
    // while taking ioLock or operationLock.
    private final Object ioLock = new Object(), operationLock = new Object();
    private final SecureRandom random = new SecureRandom();
    private final BrokerIdentity identity = new BrokerIdentity(random.nextLong());
    private final Admission<Operation> admission = new Admission<>();
    private final Creations creations = new Creations();
    // Control-table state below is guarded by ioLock.
    private final ExportGrants exports = new ExportGrants();
    // A provider can expose one document through several grants.
    // Keep ownership across descriptor eviction until root revocation.
    // Calls are serialized by ioLock, including export admission.
    static final class DocumentClaims {
        private record Identity(long device, long inode) {}
        private record Document(String authority, String id) {}
        private record Target(long root, String relative) {}
        private record Claim(Identity identity, Document document, Target target, int cost) {}
        private static final int LIMIT = 65536, TEXT_LIMIT = 4 * 1024 * 1024;
        private final Map<Identity, Claim> inodes = new HashMap<>();
        private final Map<Document, Claim> documents = new HashMap<>();
        private final Map<Target, Claim> names = new HashMap<>();
        private int text;

        // A provider can expose one inode through different document
        // IDs or rebind one document ID to a different inode. An exact
        // reopen must match all three indexes, even within one tree.
        boolean admissible(
                long root, String relative, String authority, String id, StructStat stat) {
            if (root < 0 || !OsConstants.S_ISREG(stat.st_mode) || authority == null
                    || authority.isEmpty() || authority.length() > MAX_TEXT || id == null
                    || id.isEmpty() || id.length() > MAX_TEXT
                    || (root != 0 && !validPath(relative)))
                return false;
            var identity = new Identity(stat.st_dev, stat.st_ino);
            var document = new Document(authority, id);
            if (root == 0)
                return !inodes.containsKey(identity) && !documents.containsKey(document);
            var target = new Target(root, relative);
            Claim existing = names.get(target);
            if (existing != null)
                return existing == inodes.get(identity) && existing == documents.get(document);
            int cost = authority.length() + id.length() + relative.length();
            return names.size() < LIMIT && cost <= TEXT_LIMIT - text
                    && !inodes.containsKey(identity) && !documents.containsKey(document);
        }

        boolean admit(long root, String relative, String authority, String id, StructStat stat) {
            if (!admissible(root, relative, authority, id, stat))
                return false;
            if (root == 0)
                return true;
            var identity = new Identity(stat.st_dev, stat.st_ino);
            var document = new Document(authority, id);
            var target = new Target(root, relative);
            if (names.containsKey(target))
                return true;
            int cost = authority.length() + id.length() + relative.length();
            var claim = new Claim(identity, document, target, cost);
            names.put(target, claim);
            inodes.put(identity, claim);
            documents.put(document, claim);
            text += cost;
            return true;
        }

        void release(long root) {
            var entries = names.values().iterator();
            while (entries.hasNext()) {
                var claim = entries.next();
                if (claim.target().root() != root)
                    continue;
                entries.remove();
                removeClaim(claim);
            }
        }

        /*
         * Release one deleted document claim so a later creation under the
         * same relative name can be admitted with a new provider identity.
         * Only the exact stored claim is removed from the identity and
         * document indexes.
         */
        void release(long root, String relative) {
            if (root == 0 || !validPath(relative))
                return;
            var claim = names.remove(new Target(root, relative));
            if (claim != null)
                removeClaim(claim);
        }

        /* Release a deleted document selected by its provider identity. */
        void releaseDocument(String authority, String id) {
            if (authority == null || authority.isEmpty() || id == null || id.isEmpty())
                return;
            var claim = documents.remove(new Document(authority, id));
            if (claim != null) {
                names.remove(claim.target(), claim);
                inodes.remove(claim.identity(), claim);
                text -= claim.cost();
            }
        }

        private void removeClaim(Claim claim) {
            inodes.remove(claim.identity(), claim);
            documents.remove(claim.document(), claim);
            text -= claim.cost();
        }
    }

    private final DocumentClaims claims = new DocumentClaims();
    private final Map<Long, Root> roots = new HashMap<>();
    private final Map<Long, File> files = new ConcurrentHashMap<>();
    // Two watchdog threads so a provider listener that blocks inside
    // cancel() cannot delay the second stage that fences the process.
    private final ScheduledThreadPoolExecutor watchdog =
            new ScheduledThreadPoolExecutor(2, WATCHDOG_THREADS);
    private final ExecutorService reaper = Executors.newSingleThreadExecutor(runnable -> {
        Thread thread = new Thread(runnable, "saf-close-reaper");
        thread.setDaemon(true);
        return thread;
    });
    private final ExecutorService creationExecutor = TorrentSafTaskExecutor.createBrokerWorker();
    // Guarded by operationLock. Only this endpoint can affect live work.
    private Control activeControl;

    static boolean sameOwner(Caller owner, Caller caller) {
        return owner != null && owner.equals(caller);
    }

    /*
     * A control endpoint belongs to the exact (uid, pid) process that
     * opened it. Same-process reauthentication may replace it; another
     * process of the same application UID cannot displace or retire an
     * active owner. A null active owner admits the first opener.
     */
    static boolean mayReplaceControl(Caller activeOwner, Caller caller) {
        return caller != null && (activeOwner == null || sameOwner(activeOwner, caller));
    }

    /*
     * One-shot latch plus process death; death fences every old writer.
     */
    private void retireProcess() {
        identity.firstRetirement();
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    /*
     * Registers one bounded operation. Returns null when the broker is
     * already retiring, the token is invalid or duplicated, or every
     * slot is taken; the caller then answers with its typed failure.
     *
     * <p>The two provider deadlines are deliberately NOT armed here. An
     * operation that is still queued behind another one has not touched
     * any document, so charging it would let a single stalled provider
     * abort or fence every later operation. {@link #armWatchdog} starts
     * the deadlines once this operation owns {@code ioLock},
     * immediately before it can query, open, read, write, sync or
     * delete.
     */
    private Operation begin(long token, Caller owner) {
        synchronized (operationLock) {
            if (identity.retired())
                return null;
            Control control = activeControl;
            Operation operation = new Operation(
                    token, owner, control != null && control.owner.equals(owner) ? control : null);
            if (admission.admit(token, owner, operation) == null)
                return null;
            return operation;
        }
    }

    /*
     * A provider deadline may only be charged once the operation owns
     * the provider lock. Framework-free so the ordering contract is
     * testable.
     */
    static boolean providerDeadlineApplies(boolean holdsProviderLock, boolean registered) {
        return holdsProviderLock && registered;
    }

    /*
     * Arms the 15 s cancel and 30 s fence stages for one admitted
     * operation. Called under {@code ioLock}, i.e. only when the
     * operation is about to hold the provider; returns false when the
     * broker is retiring or the operation is no longer registered, and
     * the caller then answers with its typed fallback instead of
     * entering a provider call.
     */
    private boolean armWatchdog(Operation operation) {
        synchronized (operationLock) {
            if (operation.cancelDeadline != null || operation.killDeadline != null)
                return true;
            // Reached only from inside `synchronized (ioLock)`, so the
            // provider lock is held by construction; the predicate
            // keeps that ordering an explicit, testable contract
            // instead of an implicit convention.
            Admission.Slot<Operation> slot = admission.find(operation.token);
            if (!providerDeadlineApplies(true, slot != null && slot.value() == operation))
                return false;
            if (identity.retired())
                return false;
            try {
                operation.cancelDeadline = watchdog.schedule(
                        () -> escalateCancel(operation), CANCEL_DEADLINE_MS, TimeUnit.MILLISECONDS);
                operation.killDeadline = watchdog.schedule(
                        () -> escalateRetire(operation), KILL_DEADLINE_MS, TimeUnit.MILLISECONDS);
            } catch (RejectedExecutionException gone) {
                return false;
            }
            return true;
        }
    }

    /*
     * Cancels both watchdog stages; a completed operation is never
     * escalated.
     */
    private void end(Operation operation) {
        if (operation == null)
            return;
        synchronized (operationLock) {
            admission.release(operation.token);
            if (operation.cancelDeadline != null)
                operation.cancelDeadline.cancel(false);
            if (operation.killDeadline != null)
                operation.killDeadline.cancel(false);
        }
    }

    /*
     * First stage: abort the provider call. This never retires the
     * broker, so a single slow document cannot drop every unrelated
     * torrent descriptor.
     */
    private void escalateCancel(Operation operation) {
        try {
            operation.signal.cancel();
        } catch (RuntimeException ignored) {
        }
    }

    /*
     * Second stage: fence the process only when the same operation is
     * still registered 15 s after cancellation, because a provider that
     * ignored cancellation may still be writing the descriptor.
     */
    private void escalateRetire(Operation operation) {
        synchronized (operationLock) {
            if (!admission.registered(operation.token, operation))
                return;
            admission.release(operation.token);
        }
        if (identity.firstRetirement())
            retireProcess();
    }

    private Caller caller() {
        int uid = Binder.getCallingUid();
        if (uid != android.os.Process.myUid())
            throw new SecurityException("Foreign storage caller");
        return new Caller(uid, Binder.getCallingPid());
    }

    /*
     * Framework-free admission portion of prepareExport. Bounds and
     * caller/URI/document validation happen before the provider query,
     * while capacity is decided only by ExportGrants.prepare after it
     * prunes expired tokens atomically. A stale token count therefore
     * cannot wedge a new export.
     */
    static long prepareExportGrant(ExportGrants exports, long token, Caller owner, String text,
            long length, String documentId, long now) {
        if (exports == null || text == null || text.length() > MAX_TEXT || length <= 0
                || length > MAX_EXPORT || documentId == null || documentId.isEmpty())
            return 0;
        return exports.prepare(token, owner, text, length, documentId, now) ? token : 0;
    }

    // Unique among roots, handles and live export tokens. Called under
    // ioLock.
    private long id() {
        long value;
        do {
            value = random.nextLong() & Long.MAX_VALUE;
        } while (value == 0 || roots.containsKey(value) || files.containsKey(value)
                || exports.contains(value) || creations.contains(value));
        return value;
    }

    /*
     * Releases one handle without any caller check; internal
     * transitions only.
     */
    private void releaseHandle(long handle) {
        File file = files.remove(handle);
        if (file == null)
            return;
        // Return promptly; close after any in-flight data operation
        // releases ioLock. Closing one handle must not block the
        // control plane.
        try {
            reaper.execute(() -> {
                synchronized (ioLock) {
                    try {
                        file.fd.close();
                    } catch (IOException ignored) {
                    }
                }
            });
        } catch (RejectedExecutionException gone) {
            // onDestroy already stopped the reaper; the descriptor dies
            // with the process and never left it.
        }
    }

    /*
     * Releases every handle of this owner that aliases a deleted
     * document.
     */
    private void releaseAliases(Uri uri, Caller owner) {
        for (long key : new ArrayList<>(files.keySet())) {
            File alias = files.get(key);
            if (alias != null && alias.uri.equals(uri) && sameOwner(alias.owner, owner))
                releaseHandle(key);
        }
    }

    private boolean documentAlias(Uri uri, String id, StructStat stat)
            throws android.system.ErrnoException {
        if (stat.st_nlink != 1 || uri.getAuthority() == null)
            return false;
        for (File open : files.values()) {
            if (open.root == 0
                    && ((uri.getAuthority().equals(open.uri.getAuthority())
                                && open.documentId.equals(id))
                            || sameDocumentIdentity(stat, Os.fstat(open.fd.getFileDescriptor()))))
                return false;
        }
        return true;
    }

    private boolean documentAdmissible(long root, String relative, Uri uri, String id,
            StructStat stat) throws android.system.ErrnoException {
        return documentAlias(uri, id, stat)
                && claims.admissible(root, relative, uri.getAuthority(), id, stat);
    }

    private boolean admitDocument(long root, String relative, Uri uri, String id, StructStat stat)
            throws android.system.ErrnoException {
        return documentAlias(uri, id, stat)
                && claims.admit(root, relative, uri.getAuthority(), id, stat);
    }

    // Only the broker retains provider IDs and content digests.
    // The control endpoint is part of the authority even after a
    // same-process rebind. Provider work remains under ioLock.
    private record InboxItem(String id, String label, int size, long payload, byte[] digest) {}

    private static final class Inbox {
        final long token;
        final Control control;
        final Uri tree;
        final long expires = SystemClock.elapsedRealtime() + 120_000L;
        final ArrayList<InboxItem> items = new ArrayList<>();
        final boolean[] consumed = new boolean[8];
        byte[] approved;
        int nextOffset, selected;
        volatile ScheduledFuture<?> expiry;

        Inbox(long token, Control control, Uri tree) {
            this.token = token;
            this.control = control;
            this.tree = tree;
        }
    }

    private final java.util.concurrent.atomic.AtomicReference<Inbox> inbox =
            new java.util.concurrent.atomic.AtomicReference<>();

    private void retireInbox(Inbox current) {
        if (current != null && inbox.compareAndSet(current, null) && current.expiry != null)
            current.expiry.cancel(false);
    }

    private boolean ownsInbox(Inbox current, Operation op) {
        synchronized (operationLock) {
            return current != null && current == inbox.get() && current.control == op.control
                    && activeControl == op.control && !identity.retired() && !op.signal.isCanceled()
                    && SystemClock.elapsedRealtime() < current.expires;
        }
    }

    private byte[] inboxDocument(Inbox current, String id, int maximum, Operation op)
            throws IOException {
        if (!ownsInbox(current, op) || !documentGrant(current.tree, false))
            throw new IOException();
        Uri uri = DocumentsContract.buildDocumentUriUsingTree(current.tree, id);
        if (uri.toString().length() > MAX_TEXT || !documentGrant(uri, false))
            throw new IOException();
        var fd = getContentResolver().openFileDescriptor(uri, "r", op.signal);
        if (fd == null)
            throw new IOException();
        try (var stream = new ParcelFileDescriptor.AutoCloseInputStream(fd)) {
            return TorrentDocumentReader.read(stream, maximum, () -> !ownsInbox(current, op));
        }
    }

    private boolean enumerateInbox(Inbox current, Operation op) throws Exception {
        String root = DocumentsContract.getTreeDocumentId(current.tree);
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(current.tree, root);
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE};
        var seen = new java.util.HashSet<String>();
        var budget = new TorrentDocumentReader.ScanBudget();
        int offset = 0;
        for (int page = 0;
                page < 8 && offset < 64 && current.items.size() < 8 && budget.remaining() > 0;
                ++page) {
            if (!ownsInbox(current, op))
                return false;
            var options = new android.os.Bundle();
            options.putInt(android.content.ContentResolver.QUERY_ARG_OFFSET, offset);
            options.putInt(android.content.ContentResolver.QUERY_ARG_LIMIT, 64 - offset);
            int before = seen.size();
            try (Cursor rows = getContentResolver().query(children, columns, options, op.signal)) {
                if (rows == null)
                    return false;
                int idColumn = rows.getColumnIndexOrThrow(columns[0]);
                int nameColumn = rows.getColumnIndexOrThrow(columns[1]);
                int mimeColumn = rows.getColumnIndexOrThrow(columns[2]);
                int sizeColumn = rows.getColumnIndex(columns[3]);
                while (offset < 64 && current.items.size() < 8 && budget.remaining() > 0
                        && rows.moveToNext()) {
                    if (!ownsInbox(current, op))
                        return false;
                    ++offset;
                    String id = rows.getString(idColumn);
                    String label = rows.getString(nameColumn);
                    if (id == null || id.isEmpty() || id.length() > 1024 || id.equals(root)
                            || !seen.add(id)
                            || DocumentsContract.Document.MIME_TYPE_DIR.equals(
                                    rows.getString(mimeColumn))
                            || !TorrentDocumentReader.inboxLabel(label)
                            || (sizeColumn >= 0 && !rows.isNull(sizeColumn)
                                    && rows.getLong(sizeColumn) > budget.remaining()))
                        continue;
                    byte[] data = inboxDocument(current, id, budget.remaining(), op);
                    byte[] digest = budget.charge(data);
                    if (digest == null)
                        continue;
                    long payload = I2PD_JNI.previewInbox(data);
                    if (payload != 0)
                        current.items.add(new InboxItem(id, label, data.length, payload, digest));
                }
            }
            // Providers may ignore paging. Never reread their rows.
            if (before == seen.size())
                break;
        }
        return documentGrant(current.tree, false) && ownsInbox(current, op);
    }

    private final ITorrentSafStorage.Stub binder = new ITorrentSafStorage.Stub() {
        @Override
        public String[] scanInbox(String tree, long operation) {
            Operation op = begin(operation, caller());
            if (op == null)
                return null;
            Inbox current = null;
            boolean published = false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(op) || op.control == null || tree == null
                            || tree.length() > MAX_TEXT)
                        return null;
                    Uri uri = Uri.parse(tree);
                    if (!"content".equals(uri.getScheme()) || !DocumentsContract.isTreeUri(uri)
                            || !documentGrant(uri, false))
                        return null;
                    Inbox old = inbox.get();
                    synchronized (operationLock) {
                        if (activeControl != op.control || op.signal.isCanceled())
                            return null;
                    }
                    retireInbox(old);
                    current = new Inbox(id(), op.control, uri);
                    inbox.set(current);
                    if (!enumerateInbox(current, op))
                        return null;
                    String[] result = new String[current.items.size() + 1];
                    result[0] = Long.toString(current.token);
                    for (int i = 0; i < current.items.size(); ++i) {
                        var item = current.items.get(i);
                        result[i + 1] = item.size() + " " + item.payload() + " " + item.label();
                    }
                    final Inbox expiring = current;
                    current.expiry =
                            watchdog.schedule(() -> retireInbox(expiring), 120, TimeUnit.SECONDS);
                    published = true;
                    return result;
                }
            } catch (Exception failure) {
                return null;
            } finally {
                if (!published)
                    retireInbox(current);
                end(op);
            }
        }

        @Override
        public byte[] readInbox(long token, int index, int offset, long operation) {
            Operation op = begin(operation, caller());
            if (op == null)
                return null;
            try {
                synchronized (ioLock) {
                    Inbox current = inbox.get();
                    if (!armWatchdog(op) || !ownsInbox(current, op) || current.token != token
                            || index < 0 || index >= current.items.size() || offset < 0)
                        return null;
                    if (offset == 0) {
                        if (current.consumed[index])
                            return null;
                        current.consumed[index] = true;
                        current.approved = null;
                        var item = current.items.get(index);
                        byte[] bytes = inboxDocument(current, item.id(), item.size(), op);
                        if (bytes.length != item.size()
                                || !TorrentDocumentReader.ScanBudget.same(item.digest(), bytes))
                            return null;
                        current.selected = index;
                        current.nextOffset = 0;
                        current.approved = bytes;
                    }
                    if (current.selected != index || current.nextOffset != offset
                            || current.approved == null || !documentGrant(current.tree, false)
                            || !ownsInbox(current, op))
                        return null;
                    int end = Math.min(
                            offset + TorrentSafPolicy.MAX_TRANSFER, current.approved.length);
                    byte[] part = java.util.Arrays.copyOfRange(current.approved, offset, end);
                    current.nextOffset = end;
                    if (end == current.approved.length)
                        current.approved = null;
                    return part;
                }
            } catch (Exception failure) {
                return null;
            } finally {
                end(op);
            }
        }

        @Override
        public void closeInbox(long token) {
            Caller owner = caller();
            Inbox current = inbox.get();
            if (current != null && token == current.token && current.control.owner.equals(owner))
                retireInbox(current);
        }

        @Override
        public long beginCreation(String source, boolean tree, int pieceLength,
                boolean privateTorrent, String[] trackers, int[] trackerTiers, String comment,
                String createdBy, String[] webSeeds, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return 0;
            final CancellationSignal signal = new CancellationSignal();
            CreationJob job = null;
            try {
                synchronized (ioLock) {
                    if (identity.retired() || current.control == null || current.signal.isCanceled()
                            || source == null || source.isEmpty() || source.length() > MAX_TEXT
                            || trackers == null || trackers.length > TorrentControl.MAX_SAF_TRACKERS
                            || comment == null
                            || comment.length() > TorrentControl.MAX_CREATE_COMMENT_BYTES
                            || createdBy == null
                            || createdBy.length() > TorrentControl.MAX_CREATE_CREATED_BY_BYTES
                            || webSeeds == null
                            || webSeeds.length > TorrentControl.MAX_CREATE_WEB_SEEDS
                            || !TorrentSafCreator.validPieceLength(pieceLength))
                        return 0;
                    Uri uri;
                    try {
                        uri = Uri.parse(source);
                        if (!"content".equals(uri.getScheme())
                                || (tree && !DocumentsContract.isTreeUri(uri)))
                            return 0;
                        TorrentControl.metadataBytes(comment,
                                TorrentControl.MAX_CREATE_COMMENT_BYTES,
                                R.string.torrent_create_comment_invalid);
                        TorrentControl.metadataBytes(createdBy,
                                TorrentControl.MAX_CREATE_CREATED_BY_BYTES,
                                R.string.torrent_create_created_by_invalid);
                        TorrentControl.validateCreationWebSeeds(
                                java.util.Arrays.asList(webSeeds), privateTorrent);
                        TorrentControl.trackerTiers(trackers, trackerTiers, privateTorrent);
                    } catch (RuntimeException invalid) {
                        return 0;
                    }
                    if (!documentGrant(uri, false) || current.signal.isCanceled())
                        return 0;
                    long now = SystemClock.elapsedRealtime();
                    synchronized (operationLock) {
                        if (activeControl != current.control || identity.retired()
                                || current.signal.isCanceled())
                            return 0;
                        long token = id();
                        CreationJob admitted = creations.admit(token, identity.generation(), owner,
                                current.control, operation, source, tree, pieceLength,
                                privateTorrent, trackers, trackerTiers, comment, createdBy,
                                webSeeds, now + CREATION_DEADLINE_MS, now);
                        if (admitted == null)
                            return 0;
                        admitted.cancelAction = signal::cancel;
                        job = admitted;
                    }
                }
            } catch (RuntimeException failure) {
                return 0;
            } finally {
                end(current);
            }
            if (job == null)
                return 0;
            startCreation(job, signal);
            return job.token;
        }

        @Override
        public long[] creationStatus(long token, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return null;
            try {
                CreationJob job =
                        creations.owned(token, identity.generation(), owner, current.control);
                if (job == null)
                    return null;
                expireCreation(job);
                return creations.status(job);
            } finally {
                end(current);
            }
        }

        @Override
        public byte[] readCreation(long token, int offset, int count, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return null;
            try {
                CreationJob job =
                        creations.owned(token, identity.generation(), owner, current.control);
                if (job == null)
                    return null;
                expireCreation(job);
                return creations.read(job, offset, count);
            } finally {
                end(current);
            }
        }

        @Override
        public boolean finishCreation(long token, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                CreationJob job =
                        creations.owned(token, identity.generation(), owner, current.control);
                if (job == null)
                    return false;
                boolean wasRunning = job.state == CREATION_RUNNING;
                if (!creations.finish(job, SystemClock.elapsedRealtime()))
                    return false;
                stopCreationTimers(job);
                if (wasRunning)
                    requestCreationCancel(job);
                return true;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean cancelCreation(long token, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                CreationJob job =
                        creations.owned(token, identity.generation(), owner, current.control);
                if (job == null)
                    return false;
                if (!creations.cancel(job, SystemClock.elapsedRealtime()))
                    return false;
                stopCreationTimers(job);
                requestCreationCancel(job);
                return true;
            } finally {
                end(current);
            }
        }
        @Override
        public long handshake() {
            caller();
            return identity.generation();
        }

        @Override
        public int apiVersion() {
            caller();
            // Qualified so the value is the broker constant, not the
            // generated interface field of the same name.
            return TorrentSafStorageService.API_VERSION;
        }

        @Override
        public long prepareExport(String text, long length, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return 0;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return 0;
                    if (text == null || text.length() > MAX_TEXT || length <= 0
                            || length > MAX_EXPORT)
                        return 0;
                    Uri uri = Uri.parse(text);
                    if (!"content".equals(uri.getScheme()) || !documentGrant(uri, true))
                        return 0;
                    current.signal.throwIfCanceled();
                    String documentId = currentDocumentId(uri, current.signal);
                    if (documentId == null || documentId.isEmpty())
                        return 0;
                    long token = id();
                    // The grant binds caller, URI, declared length and
                    // the document identity observed now; it authorizes
                    // one truncating open and nothing else.
                    return prepareExportGrant(exports, token, owner, text, length, documentId,
                            SystemClock.elapsedRealtime());
                }
            } catch (Exception failure) {
                return 0;
            } finally {
                end(current);
            }
        }

        @Override
        public long openExport(long token, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return 0;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return 0;
                    // Refused admission (handle capacity, unknown or
                    // foreign token, grant loss or changed document)
                    // leaves the one-shot token live. Only a token
                    // whose admission checks passed is consumed, before
                    // the descriptor open, so a failed open cannot
                    // truncate twice.
                    long now = SystemClock.elapsedRealtime();
                    ExportGrants.Grant grant = exports.inspect(token, owner, now);
                    if (grant == null || files.size() >= MAX_HANDLES)
                        return 0;
                    Uri uri = Uri.parse(grant.uri());
                    if (!documentGrant(uri, true)
                            || !TorrentSafPolicy.documentIdentityMatches(
                                    grant.documentId(), currentDocumentId(uri, current.signal)))
                        return 0;
                    grant = exports.consume(token, owner, SystemClock.elapsedRealtime());
                    if (grant == null)
                        return 0;
                    ParcelFileDescriptor fd = null;
                    try {
                        fd = getContentResolver().openFileDescriptor(uri, "rw", current.signal);
                        if (fd == null
                                || !admitDocument(0, "", uri, grant.documentId(),
                                        Os.fstat(fd.getFileDescriptor())))
                            return 0;
                        current.signal.throwIfCanceled();
                        Os.lseek(fd.getFileDescriptor(), 0, OsConstants.SEEK_SET);
                        // Only the prepared document is truncated, and
                        // only after the caller, the grant, the
                        // identity and the length matched. Start empty
                        // rather than pre-sizing: a failed first write
                        // must not leave a full-length zero file.
                        Os.ftruncate(fd.getFileDescriptor(), 0);
                        long key = id();
                        files.put(key,
                                new File(0, uri, fd, grant.length(), 0, true,
                                        grant.documentId(), owner));
                        fd = null;
                        return key;
                    } catch (Exception failure) {
                        return 0;
                    } finally {
                        if (fd != null)
                            try {
                                fd.close();
                            } catch (IOException ignored) {
                            }
                    }
                }
            } catch (Exception failure) {
                return 0;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean finishExport(long handle, boolean success, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return false;
                    File file = files.get(handle);
                    if (file == null || file.root != 0 || !sameOwner(file.owner, owner))
                        return false;
                    boolean ok = false;
                    try {
                        current.signal.throwIfCanceled();
                        if (success) {
                            if (!authorized(file, true, current.signal))
                                throw new IOException("Export target changed");
                            ok = Os.fstat(file.fd.getFileDescriptor()).st_size == file.length;
                            if (!ok)
                                Os.ftruncate(file.fd.getFileDescriptor(), 0);
                        } else {
                            Os.ftruncate(file.fd.getFileDescriptor(), 0);
                            ok = true;
                        }
                    } catch (Exception failure) {
                        try {
                            Os.ftruncate(file.fd.getFileDescriptor(), 0);
                        } catch (Exception ignored) {
                        }
                    } finally {
                        files.remove(handle);
                        try {
                            file.fd.close();
                        } catch (IOException ignored) {
                        }
                    }
                    return ok;
                }
            } catch (Exception failure) {
                return false;
            } finally {
                end(current);
            }
        }

        @Override
        public long authorizeTree(String text, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return 0;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return 0;
                    current.signal.throwIfCanceled();
                    if (text == null || text.length() > MAX_TEXT || roots.size() >= MAX_ROOTS)
                        return 0;
                    Uri uri = Uri.parse(text);
                    if (!"content".equals(uri.getScheme()) || !DocumentsContract.isTreeUri(uri))
                        return 0;
                    for (UriPermission permission :
                            getContentResolver().getPersistedUriPermissions()) {
                        if (permission.getUri().equals(uri) && permission.isReadPermission()) {
                            long key = id();
                            roots.put(key, new Root(uri, permission.isWritePermission(), owner));
                            return key;
                        }
                    }
                    return 0;
                }
            } catch (Exception failure) {
                return 0;
            } finally {
                end(current);
            }
        }

        @Override
        public long openFile(
                long rootId, String relative, long length, boolean create, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return 0;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return 0;
                    current.signal.throwIfCanceled();
                    Root root = roots.get(rootId);
                    if (root == null || !sameOwner(root.owner, owner) || create && !root.writable
                            || files.size() >= MAX_HANDLES || length < 0 || length > MAX_FILE
                            || !validPath(relative))
                        return 0;
                    ParcelFileDescriptor fd = null;
                    try {
                        Uri doc = resolve(root.uri, relative, create, current.signal);
                        if (doc == null)
                            return 0;
                        fd = getContentResolver().openFileDescriptor(
                                doc, create ? "rw" : "r", current.signal);
                        if (fd == null)
                            return 0;
                        final ParcelFileDescriptor opened = fd;
                        // Reject pipes and providers without random
                        // access. No unbounded staging fallback.
                        Os.lseek(opened.getFileDescriptor(), 0, OsConstants.SEEK_SET);
                        StructStat stat = Os.fstat(opened.getFileDescriptor());
                        String documentId = currentDocumentId(doc, current.signal);
                        if (!TorrentSafPolicy.documentIdentityMatches(
                                    DocumentsContract.getDocumentId(doc), documentId))
                            throw new IOException("Document unavailable for this root");
                        if (!documentAdmissible(rootId, relative, doc, documentId, stat))
                            throw new IOException("Document unavailable for this root");
                        // Validate the declared bound and cancellation before
                        // any irreversible provider mutation. A timing-out or
                        // cancelled open that loses the race after ftruncate
                        // closes the descriptor and publishes nothing; it does
                        // not claim the document was rolled back.
                        long verified = prepareOpenLength(create, length, stat.st_size,
                                current.signal::isCanceled,
                                declared -> Os.ftruncate(opened.getFileDescriptor(), declared),
                                () -> Os.fstat(opened.getFileDescriptor()).st_size);
                        if (verified < 0)
                            throw new IOException("Document unavailable for this root");
                        current.signal.throwIfCanceled();
                        // Claim only after all fallible validation and
                        // extension completed, then publish immediately.
                        if (!admitDocument(rootId, relative, doc, documentId, stat))
                            throw new IOException("Document unavailable for this root");
                        long key = id();
                        files.put(key,
                                new File(rootId, doc, opened, length, verified, create, documentId,
                                        owner));
                        fd = null;
                        return key;
                    } catch (Exception failure) {
                        return 0;
                    } finally {
                        if (fd != null)
                            try {
                                fd.close();
                            } catch (IOException ignored) {
                            }
                    }
                }
            } catch (Exception failure) {
                return 0;
            } finally {
                end(current);
            }
        }

        @Override
        public byte[] read(long handle, long offset, int count, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return null;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return null;
                    current.signal.throwIfCanceled();
                    File file = files.get(handle);
                    if (file == null || !sameOwner(file.owner, owner))
                        return null;
                    if (!range(file, offset, count) || !authorized(file, false, current.signal))
                        return null;
                    byte[] result = new byte[count];
                    try {
                        if (!TorrentSafTransfer.exact(offset, count,
                                    current.signal::throwIfCanceled,
                                    (done, remaining, position)
                                            -> Os.pread(file.fd.getFileDescriptor(), result, done,
                                                    remaining, position)))
                            return null;
                        return result;
                    } catch (Exception failure) {
                        releaseHandle(handle);
                        return null;
                    }
                }
            } catch (Exception failure) {
                return null;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean write(long handle, long offset, byte[] bytes, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return false;
                    current.signal.throwIfCanceled();
                    File file = files.get(handle);
                    if (file == null || !sameOwner(file.owner, owner) || bytes == null
                            || !range(file, offset, bytes.length) || !file.writable
                            || !authorized(file, true, current.signal))
                        return false;
                    try {
                        if (!TorrentSafTransfer.exact(offset, bytes.length,
                                    current.signal::throwIfCanceled,
                                    (done, remaining, position)
                                            -> Os.pwrite(file.fd.getFileDescriptor(), bytes, done,
                                                    remaining, position)))
                            return false;
                        Os.fsync(file.fd.getFileDescriptor());
                        long observed = Os.fstat(file.fd.getFileDescriptor()).st_size;
                        long verified = verifiedWriteSize(
                                file.length, file.verified, offset, bytes.length, observed);
                        if (verified < 0)
                            throw new IOException("Document size changed");
                        file.verified = verified;
                        return true;
                    } catch (Exception failure) {
                        releaseHandle(handle);
                        return false;
                    }
                }
            } catch (Exception failure) {
                return false;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean deleteFile(long handle, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return false;
                    current.signal.throwIfCanceled();
                    File file = files.get(handle);
                    // A read-only descriptor may authorize deletion
                    // only when the persisted root grant also grants
                    // write. Never delete a tree and never delete a
                    // user-chosen single-document export.
                    if (file == null || file.root == 0 || !sameOwner(file.owner, owner)
                            || !authorized(file, true, current.signal))
                        return false;
                    try {
                        // Reject directories even if a provider changes
                        // document type.
                        try (Cursor cursor = getContentResolver().query(file.uri,
                                     new String[] {DocumentsContract.Document.COLUMN_MIME_TYPE},
                                     null, null, null, current.signal)) {
                            if (cursor == null || !cursor.moveToFirst()
                                    || DocumentsContract.Document.MIME_TYPE_DIR.equals(
                                            cursor.getString(0)))
                                return false;
                        }
                        // A provider may replace an existing document
                        // ID. Compare a freshly opened descriptor with
                        // the registered object.
                        try (ParcelFileDescriptor fresh = getContentResolver().openFileDescriptor(
                                     file.uri, "r", current.signal)) {
                            if (fresh == null)
                                return false;
                            if (!sameDocument(Os.fstat(file.fd.getFileDescriptor()),
                                        Os.fstat(fresh.getFileDescriptor()), file.verified))
                                return false;
                        }
                        current.signal.throwIfCanceled();
                        boolean removed =
                                DocumentsContract.deleteDocument(getContentResolver(), file.uri);
                        if (removed) {
                            // Invalidate aliases to the same document
                            // before later IO and release the exact
                            // identity claim so a fresh document under the
                            // same name can be admitted later.
                            claims.releaseDocument(file.uri.getAuthority(), file.documentId);
                            releaseAliases(file.uri, owner);
                        }
                        return removed;
                    } catch (Exception failure) {
                        return false;
                    }
                }
            } catch (Exception failure) {
                return false;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean deleteByRelative(long rootId, String relative, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return false;
                    current.signal.throwIfCanceled();
                    Root root = roots.get(rootId);
                    if (root == null || !sameOwner(root.owner, owner) || !root.writable
                            || !validPath(relative))
                        return false;
                    Uri doc = resolve(root.uri, relative, false, current.signal);
                    if (doc == null || !regularDocument(doc, current.signal))
                        return false;
                    // Identity must survive the resolution: a provider
                    // may rebind the display name to a different
                    // document between the two opens, so compare
                    // device/inode across both descriptors.
                    try (ParcelFileDescriptor opened = getContentResolver().openFileDescriptor(
                                 doc, "r", current.signal)) {
                        if (opened == null)
                            return false;
                        StructStat first = Os.fstat(opened.getFileDescriptor());
                        String documentId = currentDocumentId(doc, current.signal);
                        if (!TorrentSafPolicy.documentIdentityMatches(
                                    DocumentsContract.getDocumentId(doc), documentId)
                                || !admitDocument(rootId, relative, doc, documentId, first))
                            return false;
                        try (ParcelFileDescriptor fresh = getContentResolver().openFileDescriptor(
                                     doc, "r", current.signal)) {
                            if (fresh == null
                                    || !sameDocumentIdentity(
                                            first, Os.fstat(fresh.getFileDescriptor())))
                                return false;
                        }
                        current.signal.throwIfCanceled();
                        boolean removed =
                                DocumentsContract.deleteDocument(getContentResolver(), doc);
                        if (removed) {
                            claims.release(rootId, relative);
                            releaseAliases(doc, owner);
                        }
                        return removed;
                    } catch (Exception failure) {
                        return false;
                    }
                }
            } catch (Exception failure) {
                return false;
            } finally {
                end(current);
            }
        }

        @Override
        public boolean removeEmptyDirectory(long rootId, String relative, long operation) {
            Caller owner = caller();
            Operation current = begin(operation, owner);
            if (current == null)
                return false;
            try {
                synchronized (ioLock) {
                    if (!armWatchdog(current))
                        return false;
                    current.signal.throwIfCanceled();
                    Root root = roots.get(rootId);
                    if (root == null || !sameOwner(root.owner, owner) || !root.writable
                            || !validPath(relative))
                        return false;
                    Uri doc = resolve(root.uri, relative, false, current.signal);
                    // Only an empty directory may be removed: a
                    // provider is allowed to delete recursively, so
                    // enumerate first.
                    if (doc == null || !emptyDirectory(root.uri, doc, current.signal))
                        return false;
                    current.signal.throwIfCanceled();
                    boolean removed = DocumentsContract.deleteDocument(getContentResolver(), doc);
                    if (removed)
                        releaseAliases(doc, owner);
                    return removed;
                }
            } catch (Exception failure) {
                return false;
            } finally {
                end(current);
            }
        }

        @Override
        public void closeFile(long handle) {
            Caller owner = caller();
            File file = files.get(handle);
            if (file == null || !sameOwner(file.owner, owner))
                return;
            releaseHandle(handle);
        }

        @Override
        public void revokeTree(long rootId) {
            Caller owner = caller();
            try {
                synchronized (ioLock) {
                    Root root = roots.get(rootId);
                    if (root == null || !sameOwner(root.owner, owner))
                        return;
                    roots.remove(rootId);
                    claims.release(rootId);
                    for (long key : new ArrayList<>(files.keySet())) {
                        File file = files.get(key);
                        if (file != null && file.root == rootId && sameOwner(file.owner, owner))
                            releaseHandle(key);
                    }
                }
            } catch (RuntimeException ignored) {
                // A revocation is best effort; the grant is already
                // revoked.
            }
        }

        @Override
        public ITorrentSafControl openControl(long generation) {
            Caller owner = caller();
            Control previous = null;
            Control opened;
            synchronized (operationLock) {
                if (owner.pid() <= 0 || identity.retired() || generation != identity.generation())
                    return null;
                Caller activeOwner = activeControl == null ? null : activeControl.owner;
                if (!mayReplaceControl(activeOwner, owner))
                    return null;
                previous = activeControl;
                opened = new Control(owner);
                activeControl = opened;
            }
            if (previous != null && previous != opened)
                cancelCreationsForControl(previous);
            return opened;
        }
    };

    /**
     * Asynchronous control authority captured by a synchronous transaction.
     * Remote oneway calls supply a UID but no caller PID.
     */
    private final class Control extends ITorrentSafControl.Stub {
        private final Caller owner;

        private Control(Caller owner) {
            this.owner = owner;
        }

        @Override
        public void cancel(long operation) {
            Operation current;
            synchronized (operationLock) {
                if (activeControl != this || Binder.getCallingUid() != owner.uid())
                    return;
                Admission.Slot<Operation> slot = admission.find(operation);
                current = slot == null ? null : slot.value();
                if (current != null && (current.control != this || !current.owner.equals(owner)))
                    current = null;
            }
            // Hold the exact signal and invoke it beyond operationLock.
            if (current != null) {
                try {
                    current.signal.cancel();
                } catch (RuntimeException ignored) {
                }
            }
            CreationJob job =
                    creations.findByOperation(operation, this, owner, identity.generation());
            if (job != null && creations.cancel(job, SystemClock.elapsedRealtime())) {
                stopCreationTimers(job);
                requestCreationCancel(job);
            }
        }

        @Override
        public void retire(long generation) {
            synchronized (operationLock) {
                if (activeControl != this || Binder.getCallingUid() != owner.uid()
                        || !identity.claimRetirement(generation))
                    return;
                activeControl = null;
            }
            retireProcess();
        }
    }

    private boolean isCreationControlActive(Object control) {
        synchronized (operationLock) {
            return control != null && activeControl == control && !identity.retired();
        }
    }

    private void cancelCreationsForControl(Object control) {
        List<CreationJob> dropped =
                creations.cancelForControl(control, SystemClock.elapsedRealtime());
        for (CreationJob job : dropped) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        }
    }

    private static void closeCreationResource(Object value) {
        if (value instanceof AutoCloseable closeable) {
            try {
                closeable.close();
            } catch (Exception ignored) {
            }
        }
    }

    private void startCreation(CreationJob job, CancellationSignal signal) {
        try {
            creationExecutor.execute(() -> runCreation(job, signal));
        } catch (RejectedExecutionException fullOrStopped) {
            failCreationJob(job);
        }
    }

    private void failCreationJob(CreationJob job) {
        if (creations.fail(job, SystemClock.elapsedRealtime())) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        }
    }

    private void expireCreation(CreationJob job) {
        long now = SystemClock.elapsedRealtime();
        if (now >= job.deadline && creations.markExpired(job, now)) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        }
    }

    private void creationDeadline(CreationJob job) {
        long now = Math.max(SystemClock.elapsedRealtime(), job.deadline);
        if (creations.markExpired(job, now)) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        }
    }

    private void checkCreationStall(CreationJob job) {
        long now = SystemClock.elapsedRealtime();
        if (creations.markExpired(job, now) || creations.markStalled(job, now)) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        } else if (creations.requestStallCancel(job, now)) {
            requestCreationCancel(job);
        }
    }

    private static void stopCreationTimers(CreationJob job) {
        ScheduledFuture<?> deadline = job.deadlineTask;
        job.deadlineTask = null;
        if (deadline != null)
            deadline.cancel(false);
        ScheduledFuture<?> stall = job.stallTask;
        job.stallTask = null;
        if (stall != null)
            stall.cancel(false);
    }

    private static void requestCreationCancel(CreationJob job) {
        try {
            job.cancelAction.run();
        } catch (RuntimeException ignored) {
        }
    }

    private void stopCreations() {
        List<CreationJob> dropped = creations.takeAll();
        for (CreationJob job : dropped) {
            stopCreationTimers(job);
            requestCreationCancel(job);
        }
        creationExecutor.shutdownNow();
    }

    /*
     * Provider enumeration, reads and hashing run only here in the
     * broker process. The gate checks job authority, deadline and the
     * URI grant before each provider call and serializes calls with
     * ioLock. A stall fences only this job; unrelated handles remain.
     */
    private void runCreation(CreationJob job, CancellationSignal signal) {
        final List<List<String>> tiers;
        try {
            tiers = TorrentControl.trackerTiers(job.trackers, job.trackerTiers, job.privateTorrent);
        } catch (RuntimeException invalid) {
            failCreationJob(job);
            return;
        }
        long now = SystemClock.elapsedRealtime();
        if (!creations.markRunning(job, now)) {
            expireCreation(job);
            return;
        }
        try {
            job.deadlineTask = watchdog.schedule(()
                                                         -> creationDeadline(job),
                    Math.max(1L, job.deadline - now), TimeUnit.MILLISECONDS);
            // Check elapsed time once after a process freeze.
            // Replaying missed ticks would delay other watchdogs.
            job.stallTask = watchdog.scheduleWithFixedDelay(()
                                                                    -> checkCreationStall(job),
                    CREATION_STALL_CHECK_MS, CREATION_STALL_CHECK_MS, TimeUnit.MILLISECONDS);
        } catch (RejectedExecutionException gone) {
            failCreationJob(job);
            return;
        }
        final Uri source = Uri.parse(job.source);
        TorrentSafCreator.ProviderGate gate = new TorrentSafCreator.ProviderGate() {
            @Override
            public <T> T call(TorrentSafCreator.ProviderCall<T> call) throws Exception {
                long at = SystemClock.elapsedRealtime();
                if (!creations.activity(job, at) || !isCreationControlActive(job.control)
                        || !documentGrant(source, false))
                    throw new IOException();
                signal.throwIfCanceled();
                synchronized (ioLock) {
                    if (!creations.activity(job, SystemClock.elapsedRealtime())
                            || !isCreationControlActive(job.control)
                            || !documentGrant(source, false))
                        throw new IOException();
                    T value = call.call();
                    if (!creations.activity(job, SystemClock.elapsedRealtime())
                            || !isCreationControlActive(job.control)
                            || !documentGrant(source, false)) {
                        closeCreationResource(value);
                        throw new IOException();
                    }
                    return value;
                }
            }
        };
        byte[] metadata = null;
        try {
            metadata = TorrentSafCreator.create(getContentResolver(), source, job.tree, signal,
                    value
                    -> creations.progress(job, value, SystemClock.elapsedRealtime()),
                    job.pieceLength, tiers, job.privateTorrent, job.comment, job.createdBy,
                    job.webSeeds, gate);
            if (!creations.publishResult(job, metadata, SystemClock.elapsedRealtime()))
                metadata = null;
        } catch (Throwable ignored) {
            // Provider diagnostics can disclose document names or
            // account identifiers; failures remain typed job states.
            metadata = null;
        } finally {
            stopCreationTimers(job);
            if (metadata == null)
                failCreationJob(job);
        }
    }

    /*
     * Resolves (and optionally creates) every component of a bounded
     * relative path below the tree root. Each created component is
     * validated before it becomes a parent, so a provider that returns
     * another name or type cannot redirect the walk.
     */
    private Uri resolve(Uri tree, String relative, boolean create, CancellationSignal signal)
            throws IOException {
        Uri doc = DocumentsContract.buildDocumentUriUsingTree(
                tree, DocumentsContract.getTreeDocumentId(tree));
        String[] parts = relative.split("/", -1);
        for (int i = 0; i < parts.length; i++) {
            boolean directory = i + 1 < parts.length;
            Uri child = find(tree, doc, parts[i], directory, signal);
            signal.throwIfCanceled();
            if (child == null && create) {
                signal.throwIfCanceled();
                child = DocumentsContract.createDocument(getContentResolver(), doc,
                        directory ? DocumentsContract.Document.MIME_TYPE_DIR
                                  : "application/octet-stream",
                        parts[i]);
                if (child != null) {
                    try (Cursor cursor = getContentResolver().query(child,
                                 new String[] {DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                                         DocumentsContract.Document.COLUMN_MIME_TYPE},
                                 null, null, null, signal)) {
                        boolean matches = cursor != null && cursor.moveToFirst()
                                && parts[i].equals(cursor.getString(0))
                                && directory
                                        == DocumentsContract.Document.MIME_TYPE_DIR.equals(
                                                cursor.getString(1));
                        // A mismatched result may refer to another
                        // owner's document. Never delete that result.
                        if (!matches)
                            throw new IOException("Created document mismatch");
                    }
                }
            }
            if (child == null)
                return null;
            doc = child;
        }
        return doc;
    }

    static boolean validPath(String path) {
        // Display names may legally contain ':' and '\\' on Android;
        // they are not POSIX path separators here and must not be
        // treated as traversal.
        if (path == null || path.isEmpty() || path.length() > MAX_TEXT)
            return false;
        String[] parts = path.split("/", -1);
        if (parts.length > MAX_PARTS)
            return false;
        for (String part : parts) {
            if (part.isEmpty() || part.equals(".") || part.equals("..") || part.length() > MAX_PART)
                return false;
            for (int i = 0; i < part.length(); i++)
                if (Character.isISOControl(part.charAt(i)))
                    return false;
        }
        return true;
    }

    private static boolean range(File file, long offset, int count) {
        return file != null && validRange(file.length, offset, count);
    }

    static boolean validRange(long length, long offset, int count) {
        return TorrentSafPolicy.validRange(length, offset, count);
    }

    /*
     * Open admission separates the declared logical length from the
     * descriptor size observed from the provider. A read must match the
     * declared length exactly; a write may start shorter, but never
     * oversized. Negative or out-of-bound declarations fail closed.
     */
    static boolean openSizeAllowed(boolean create, long declared, long actual) {
        return declared >= 0 && declared <= MAX_FILE && actual >= 0 && actual <= declared
                && (create || actual == declared);
    }

    @FunctionalInterface
    interface OpenExtend {
        void extend(long declared) throws Exception;
    }

    @FunctionalInterface
    interface OpenMeasure {
        long measure() throws Exception;
    }

    /*
     * Validate an open before any document mutation and return the
     * verified descriptor size, or -1 on refusal. A write-mode extension
     * happens only after the final cancellation and size checks.
     * Cancellation racing ftruncate suppresses publication and leaves the
     * irreversible provider mutation in place; no rollback is attempted.
     */
    static long prepareOpenLength(boolean create, long declared, long actual,
            java.util.function.BooleanSupplier canceled, OpenExtend extend, OpenMeasure measure)
            throws Exception {
        if (canceled == null || extend == null || measure == null
                || !openSizeAllowed(create, declared, actual) || canceled.getAsBoolean())
            return -1;
        long verified = actual;
        if (TorrentSafPolicy.canExtendExisting(create, actual, declared)) {
            extend.extend(declared);
            if (canceled.getAsBoolean())
                return -1;
            long after = measure.measure();
            if (!openSizeAllowed(create, declared, after) || after < actual)
                return -1;
            verified = after;
        }
        return canceled.getAsBoolean() ? -1 : verified;
    }

    // Tree handles verify the exact observed extent tracked separately
    // from the declared range bound; an unexpected growth, shrink or
    // oversized provider value fails closed.
    static boolean treeSizeAuthorized(long declared, long expected, long actual) {
        return declared >= 0 && declared <= MAX_FILE && expected >= 0 && expected <= declared
                && actual == expected;
    }

    /*
     * A successful bounded write may extend a partial file up to its
     * declared length; provider rounding is accepted only when the
     * observed size still covers the written range and never exceeds the
     * declared bound. Zero-length writes must leave the verified extent
     * unchanged.
     */
    static long verifiedWriteSize(
            long declared, long previous, long offset, int count, long observed) {
        if (declared < 0 || declared > MAX_FILE || previous < 0 || previous > declared
                || offset < 0 || count < 0 || !validRange(declared, offset, count)
                || observed < 0 || observed > declared)
            return -1;
        if (count == 0)
            return observed == previous ? observed : -1;
        long end = offset + count;
        return observed >= previous && observed >= end ? observed : -1;
    }

    private boolean authorized(File file, boolean write, CancellationSignal signal) {
        Root root = roots.get(file.root);
        if (file.root == 0) {
            try {
                return documentGrant(file.uri, true)
                        && ((file.documentId == null || file.documentId.isEmpty())
                                || documentIdentity(file, signal))
                        && Os.fstat(file.fd.getFileDescriptor()).st_nlink == 1
                        && TorrentSafPolicy.exportSizeAllowed(
                                file.length, Os.fstat(file.fd.getFileDescriptor()).st_size);
            } catch (Exception failure) {
                return false;
            }
        }
        if (root == null || !sameOwner(root.owner, file.owner))
            return false;
        boolean granted = false;
        for (UriPermission grant : getContentResolver().getPersistedUriPermissions())
            if (grant.getUri().equals(root.uri) && grant.isReadPermission()
                    && (!write || grant.isWritePermission()))
                granted = true;
        if (!granted)
            return false;
        try {
            StructStat stat = Os.fstat(file.fd.getFileDescriptor());
            return documentIdentity(file, signal) && stat.st_nlink == 1
                    && treeSizeAuthorized(file.length, file.verified, stat.st_size);
        } catch (Exception failure) {
            return false;
        }
    }

    private boolean documentIdentity(File file, CancellationSignal signal) {
        try (Cursor cursor = getContentResolver().query(file.uri,
                     new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID}, null, null, null,
                     signal)) {
            return cursor != null && cursor.moveToFirst()
                    && TorrentSafPolicy.documentIdentityMatches(
                            file.documentId, cursor.getString(0));
        } catch (Exception failure) {
            return false;
        }
    }

    @FunctionalInterface
    interface DocumentIdQuery {
        Cursor query(Uri uri, String[] columns, CancellationSignal signal) throws Exception;
    }

    /*
     * Provider-observed document identity. A failed or null query is
     * refused instead of falling back to the URI-derived ID, so a
     * provider that cannot report the current identity never
     * authorizes prepare, open, delete or IO.
     */
    static String observedDocumentId(Uri uri, CancellationSignal signal, DocumentIdQuery query) {
        try (Cursor cursor = query.query(
                     uri, new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID}, signal)) {
            if (cursor == null || !cursor.moveToFirst())
                return null;
            return cursor.getString(0);
        } catch (Exception failure) {
            return null;
        }
    }

    private String currentDocumentId(Uri uri, CancellationSignal signal) {
        return observedDocumentId(uri, signal,
                (target, columns, cancel)
                        -> getContentResolver().query(target, columns, null, null, null, cancel));
    }

    /*
     * True when the resolved document exists and is not a directory.
     */
    private boolean regularDocument(Uri doc, CancellationSignal signal) {
        try (Cursor cursor = getContentResolver().query(doc,
                     new String[] {DocumentsContract.Document.COLUMN_MIME_TYPE}, null, null, null,
                     signal)) {
            return cursor != null && cursor.moveToFirst()
                    && !DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(0));
        } catch (Exception failure) {
            return false;
        }
    }

    /*
     * True only for an existing directory whose child listing is empty.
     */
    private boolean emptyDirectory(Uri tree, Uri doc, CancellationSignal signal) {
        try (Cursor cursor = getContentResolver().query(doc,
                     new String[] {DocumentsContract.Document.COLUMN_MIME_TYPE}, null, null, null,
                     signal)) {
            if (cursor == null || !cursor.moveToFirst()
                    || !DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(0)))
                return false;
        } catch (Exception failure) {
            return false;
        }
        try (Cursor children = getContentResolver().query(
                     DocumentsContract.buildChildDocumentsUriUsingTree(
                             tree, DocumentsContract.getDocumentId(doc)),
                     new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID}, null, null, null,
                     signal)) {
            return children != null && !children.moveToFirst();
        } catch (Exception failure) {
            return false;
        }
    }

    private Uri find(Uri tree, Uri parent, String name, boolean directory,
            CancellationSignal signal) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(
                tree, DocumentsContract.getDocumentId(parent));
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE};
        try (Cursor cursor =
                        getContentResolver().query(children, columns, null, null, null, signal)) {
            if (cursor == null)
                throw new IOException("Document listing unavailable");
            int visited = 0;
            Uri found = null;
            while (cursor.moveToNext()) {
                signal.throwIfCanceled();
                if (++visited > MAX_CHILDREN)
                    throw new IOException("Directory listing limit");
                if (!name.equals(cursor.getString(1)))
                    continue;
                if (found != null
                        || directory
                                != DocumentsContract.Document.MIME_TYPE_DIR.equals(
                                        cursor.getString(2)))
                    throw new IOException("Ambiguous document");
                found = DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(0));
            }
            return found;
        }
    }

    static boolean sameDocument(StructStat opened, StructStat current, long length) {
        return opened.st_dev == current.st_dev && opened.st_ino == current.st_ino
                && current.st_size == length && opened.st_size == length
                && OsConstants.S_ISREG(opened.st_mode) && OsConstants.S_ISREG(current.st_mode);
    }

    /*
     * Size-independent identity check used by deletion: a failed or
     * partial write legitimately changes the length, but the
     * device/inode pair and the regular-file type must still match the
     * document that was opened twice under the same grant.
     */
    static boolean sameDocumentIdentity(StructStat opened, StructStat current) {
        return opened.st_dev == current.st_dev && opened.st_ino == current.st_ino
                && OsConstants.S_ISREG(opened.st_mode) && OsConstants.S_ISREG(current.st_mode);
    }

    private boolean documentGrant(Uri uri, boolean write) {
        return checkUriPermission(uri, android.os.Process.myPid(), android.os.Process.myUid(),
                       write ? Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                             : Intent.FLAG_GRANT_READ_URI_PERMISSION)
                == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    private boolean restricted;

    /**
     * Claim the storage-broker process role before serving any Binder
     * call.
     *
     * <p>The claim is irreversible and installs the broker sandbox.
     * When the library cannot be loaded, or this process already owns
     * the router role, the service stops itself here so {@link #onBind}
     * never exposes a broker that could perform document IO inside a
     * router process.</p>
     */
    @Override
    public void onCreate() {
        super.onCreate();
        watchdog.setRemoveOnCancelPolicy(true);
        restricted = I2PD_JNI.tryLoadLibraries() && I2PD_JNI.restrictSafStorageProcess();
        if (!restricted)
            stopSelf();
    }

    /**
     * Serve the app-private broker interface, or {@code null} when the
     * role claim in {@link #onCreate()} failed. The service is not
     * exported, and each transaction is additionally authenticated
     * against the exact {@code (uid, pid)} recorded when its root,
     * handle or token was created.
     */
    @Override
    public IBinder onBind(Intent intent) {
        return restricted ? binder : null;
    }

    /*
     * Fence the broker when the last client unbinds. Retirement is
     * process death, so a later client must rebind, repeat the
     * handshake and receive a new generation instead of reusing any
     * earlier handle or export token.
     */
    @Override
    public boolean onUnbind(Intent intent) {
        stopCreations();
        retireProcess();
        return false;
    }

    /*
     * Release the process-owned resources: pending watchdog stages,
     * creation results and queued descriptor closes are dropped, and the
     * process is fenced. A close that was still queued is abandoned, but
     * the descriptor dies with the process and never left it.
     */
    @Override
    public void onDestroy() {
        stopCreations();
        reaper.shutdownNow();
        watchdog.shutdownNow();
        retireProcess();
        super.onDestroy();
    }
}
