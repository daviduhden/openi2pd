/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlClient.
 */

package dev.uhden.i2pd.router;

import android.net.Uri;
import android.os.Binder;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.RemoteException;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;
import java.util.function.LongConsumer;

/**
 * One UI binding. All synchronous Binder calls run on a bounded FIFO.
 * Main-thread callbacks require this binding and the original request.
 * Disconnect fails pending operations without replaying mutations.
 *
 * <p><b>Thread ownership.</b> {@link #pending}, {@code next},
 * {@code watch} and {@code listener} are main-thread state. Only
 * volatile flags, the bounded FIFO and the per-ticket retirement
 * monitor cross threads. {@code closed} is set before clearing the
 * queue, and {@code failed} fences new submissions and fails pending
 * completions after a Binder failure while leaving an already admitted
 * call running.</p>
 *
 * <p><b>Authority.</b> The observer checks the caller UID and current
 * session generation. A request expires without being submitted if it
 * is still queued; an admitted mutation may still take effect, so
 * completion is always reported through the fallback and never replayed
 * automatically.</p>
 */
final class RouterControlClient {
    /* Session-bound ticket; a new binding invalidates the metadata. */
    record ExportTicket(long generation, String id) {}

    /* Completion and timer state for one request; main thread only. */
    private record Pending(Consumer<String> completion, String fallback, LongConsumer progress,
            Runnable expiry, AtomicBoolean retired) {}

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ThreadPoolExecutor io = new ThreadPoolExecutor(1, 1, 0, TimeUnit.MILLISECONDS,
            new ArrayBlockingQueue<>(48), task -> new Thread(task, "router-control"));
    private final Map<Long, Pending> pending = new HashMap<>();
    private final IRouterControl control;
    private final Runnable disconnected;
    private final AtomicBoolean failed = new AtomicBoolean();
    private volatile long generation;
    private volatile boolean closed;
    private long next, watch;
    private RouterService.Listener listener;

    RouterControlClient(IRouterControl control, Runnable disconnected) {
        this.control = control;
        this.disconnected = disconnected;
    }

    /*
     * Oneway callbacks arrive on a Binder thread. Reject a foreign UID
     * or stale generation before touching state; payloads are always
     * fetched on the FIFO from the session-bearing endpoint rather than
     * trusted from the callback arguments.
     */
    private final IRouterObserver observer = new IRouterObserver.Stub() {
        @Override
        public void ready(long id, long request, long delivery, int kind, int size) {
            if (Binder.getCallingUid() != Process.myUid() || closed || id != generation || id == 0)
                return;
            execute(() -> receive(id, request, delivery, kind, size));
        }

        @Override
        public void progress(long id, long request, long bytes) {
            if (Binder.getCallingUid() != Process.myUid() || closed || id != generation || id == 0)
                return;
            main.post(() -> {
                Pending item = pending.get(request);
                if (!closed && item != null && item.progress() != null)
                    item.progress().accept(bytes);
            });
        }
    };

    private void execute(Runnable task) {
        try {
            io.execute(task);
        } catch (RejectedExecutionException full) {
            lost();
        }
    }

    /* Mark the binding unusable once and report disconnect on main. */
    private void lost() {
        // Fence the FIFO before posting teardown to the main thread.
        if (!failed.compareAndSet(false, true))
            return;
        main.post(() -> {
            if (closed)
                return;
            listener = null;
            watch = 0;
            failPending();
            disconnected.run();
        });
    }

    /*
     * Complete every pending request once with its typed fallback. The
     * retired flag is published under the ticket monitor so a queued
     * FIFO admission either observes the retirement or is already
     * admitted; an admitted Binder call may still take effect and is
     * never replayed.
     */
    private void failPending() {
        var outstanding = new ArrayList<>(pending.values());
        pending.clear();
        for (Pending item : outstanding) {
            synchronized (item) {
                item.retired().set(true);
            }
            main.removeCallbacks(item.expiry());
        }
        for (Pending item : outstanding) {
            main.post(() -> {
                try {
                    item.completion().accept(item.fallback());
                } catch (RuntimeException ignored) {
                    // One failed callback must not drop the other waits.
                }
            });
        }
    }

    /*
     * Open the session on the FIFO. A positive generation binds later
     * calls; refusal or failure marks the binding lost once. Connected
     * is posted only while this client is still live.
     */
    void open(Runnable connected) {
        execute(() -> {
            try {
                generation = control.open(RouterControlOp.VERSION, observer);
                if (generation <= 0) {
                    lost();
                    return;
                }
                main.post(() -> {
                    if (!closed && !failed.get())
                        connected.run();
                });
            } catch (RuntimeException | RemoteException ignored) {
                lost();
            }
        });
    }

    /**
     * Release the session on the FIFO, even during an open handshake.
     *
     * <p>Pending timers are retired and every completion receives its
     * typed fallback on the main thread. Clearing the queue skips work
     * not yet started; an already running Binder call cannot be
     * recalled and may still complete at the peer.</p>
     */
    void close() {
        if (closed)
            return;
        closed = true;
        listener = null;
        watch = 0;
        io.getQueue().clear();
        execute(() -> {
            try {
                if (generation > 0)
                    control.close(generation);
            } catch (RuntimeException | RemoteException ignored) {
                // A dead service cannot be asked to release pages.
            }
        });
        io.shutdown();
        failPending();
    }

    /*
     * Assemble one bounded reply from aligned pages on the FIFO, then
     * decode according to kind. A malformed page size, EOF or codec
     * failure completes with null. The delivery is released in finally
     * even when the client closed or the read failed.
     */
    private void receive(long id, long request, long delivery, int kind, int size) {
        try {
            if (closed)
                return;
            if (size < 0 || size > RouterControlOp.MAX_BYTES
                    || (size == 0 ? delivery != 0 : delivery <= 0))
                throw new IOException();
            byte[] data = new byte[size];
            for (int offset = 0; offset < size; offset += RouterControlOp.PAGE) {
                if (closed)
                    return;
                byte[] page = control.readPage(id, delivery, offset);
                if (page == null || page.length != Math.min(RouterControlOp.PAGE, size - offset))
                    throw new IOException();
                System.arraycopy(page, 0, data, offset, page.length);
            }
            switch (kind) {
            case RouterControlOp.SNAPSHOT -> {
                var value = RouterControlCodec.snapshot(data);
                main.post(() -> {
                    if (watch == request && listener != null && !failed.get())
                        listener.onRouterSnapshot(value);
                });
            }
            case RouterControlOp.LOGS -> {
                var value = RouterControlCodec.logs(data);
                main.post(() -> {
                    if (watch == request && listener != null && !failed.get())
                        listener.onRouterLogs(value);
                });
            }
            case RouterControlOp.TEXT -> {
                String value = new String(data, StandardCharsets.UTF_8);
                main.post(() -> complete(request, value));
            }
            default -> main.post(() -> complete(request, null));
            }
        } catch (IOException ignored) {
            main.post(() -> complete(request, null));
        } catch (RuntimeException | RemoteException ignored) {
            lost();
        } finally {
            if (delivery > 0) {
                try {
                    control.release(id, delivery);
                } catch (RuntimeException | RemoteException ignored) {
                    lost();
                }
            }
        }
    }

    private void complete(long request, String value) {
        Pending item = pending.get(request);
        if (item == null || closed)
            return;
        synchronized (item) {
            item.retired().set(true);
        }
        if (!pending.remove(request, item))
            return;
        main.removeCallbacks(item.expiry());
        item.completion().accept(value == null ? item.fallback() : value);
    }

    private void send(RouterControlOp op, Consumer<String> result, String fallback) {
        send(op, result, fallback, 0, 0);
    }

    private void send(RouterControlOp op, Consumer<String> result, String fallback, int number,
            int flags, String... args) {
        enqueue(op, result, fallback, null, number, flags, args);
    }

    /*
     * Admit one request on the main thread. The decoded operation must
     * match the raised method, the pending table has a hard cap and the
     * request id must be strictly increasing. The timer starts before
     * submission; FIFO admission and timer/close retirement share the
     * ticket monitor, so a retired queued mutation never starts and an
     * admitted call is never replayed.
     */
    private void enqueue(RouterControlOp op, Consumer<String> result, String fallback,
            LongConsumer progress, int number, int flags, String[] args) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            main.post(() -> enqueue(op, result, fallback, progress, number, flags, args));
            return;
        }
        if (closed || failed.get() || generation <= 0 || next == Long.MAX_VALUE
                || pending.size() >= RouterControlOp.MAX_PENDING
                || RouterControlOp.decode(op.code, number, flags, args) != op) {
            main.post(() -> result.accept(fallback));
            return;
        }
        long request = ++next;
        if (op == RouterControlOp.WATCH)
            watch = request;
        Runnable expiry = () -> complete(request, null);
        var retired = new AtomicBoolean();
        Pending item = new Pending(result, fallback, progress, expiry, retired);
        pending.put(request, item);
        main.postDelayed(expiry, op.deadlineMillis());
        execute(() -> {
            try {
                // An expired queued mutation has no authority to start.
                // Synchronizing on the ticket makes the admission check
                // mutually exclusive with timer or close retirement.
                synchronized (item) {
                    if (closed || failed.get() || retired.get())
                        return;
                }
                // An admitted call may still take effect and is never
                // replayed after a timeout or disconnect.
                if (!control.submit(generation, request, op.code, number, flags, args))
                    main.post(() -> complete(request, null));
            } catch (RuntimeException | RemoteException ignored) {
                lost();
            }
        });
    }

    void registerListener(RouterService.Listener value) {
        listener = value;
        send(RouterControlOp.WATCH, reply -> {
            if (reply == null)
                lost();
        }, null);
    }

    void unregisterListener(RouterService.Listener value) {
        if (listener != value)
            return;
        listener = null;
        watch = 0;
        send(RouterControlOp.UNWATCH, reply -> {
            if (reply == null)
                lost();
        }, null);
    }

    /*
     * Request metadata creation from one SAF source. Source and tracker
     * validation are repeated at the endpoint and natively; the ticket
     * is bound to this client generation so a new binding cannot export
     * metadata created under an old session.
     */
    void createSafTorrent(Uri source, boolean tree, int pieceLength, String[] trackers,
            boolean privateTorrent, LongConsumer progress, Consumer<ExportTicket> callback) {
        if (trackers == null || trackers.length > 32 || source == null) {
            main.post(() -> callback.accept(null));
            return;
        }
        String[] args = new String[1 + trackers.length];
        args[0] = source.toString();
        System.arraycopy(trackers, 0, args, 1, trackers.length);
        enqueue(RouterControlOp.CREATE,
                token
                -> callback.accept(token == null ? null : new ExportTicket(generation, token)),
                null, progress, pieceLength, (tree ? 1 : 0) | (privateTorrent ? 2 : 0), args);
    }

    /* Export only metadata whose ticket matches this session. */
    void exportTorrent(Uri target, ExportTicket ticket, Consumer<Boolean> result) {
        if (target == null || ticket == null || ticket.generation() != generation) {
            main.post(() -> result.accept(false));
            return;
        }
        send(RouterControlOp.EXPORT,
                value
                -> result.accept("1".equals(value)),
                "0", 0, 0, target.toString(), ticket.id());
    }

    void refresh() {
        send(RouterControlOp.REFRESH, ignored -> {}, "");
    }

    /*
     * Ask the router process whether it already owns a persisted run
     * record. The fallback "1" fails toward the dashboard so a missing
     * session cannot interrupt an upgrade with the setup wizard.
     */
    void readSetupState(Consumer<String> result) {
        send(RouterControlOp.SETUP, result, "1");
    }

    void clearLogs() {
        send(RouterControlOp.CLEAR_LOGS, ignored -> {}, "");
    }

    void cancelSafCreation() {
        send(RouterControlOp.CANCEL_CREATE, ignored -> {}, "");
    }

    void importLease(Uri source, Consumer<String> result) {
        send(RouterControlOp.LEASE_IMPORT, result, "failed", 0, 0,
                source == null ? null : source.toString());
    }

    void leaseAccess(String ticket, Consumer<String> result) {
        send(RouterControlOp.LEASE_ACCESS, result, "failed", 0, 0, ticket);
    }

    void exportReseed(Uri target, Consumer<String> result) {
        send(RouterControlOp.RESEED_EXPORT, result, "failed", 0, 0,
                target == null ? null : target.toString(), "ACK-CACHE-DISCLOSURE");
    }

    void importReseed(Uri source, Consumer<String> result) {
        send(RouterControlOp.LOCAL_RESEED, result, "unavailable", 0, 0,
                source == null ? null : source.toString());
    }

    void requestReseed(Consumer<String> result) {
        send(RouterControlOp.RESEED, result, "unavailable");
    }

    void setTransit(boolean enabled, Consumer<String> result) {
        send(RouterControlOp.TRANSIT, result, "unavailable", 0, enabled ? 1 : 0);
    }

    void setBandwidth(String bandwidth, Consumer<String> result) {
        send(RouterControlOp.BANDWIDTH, result, "unavailable", 0, 0, bandwidth);
    }

    void setShareRatio(int percent, Consumer<String> result) {
        send(RouterControlOp.SHARE, result, "unavailable", percent, 0);
    }

    void readReseedStatus(Consumer<String> result) {
        send(RouterControlOp.RESEED_STATUS, result, "");
    }

    void readTunnelServices(Consumer<String> result) {
        send(RouterControlOp.SERVICES, result, "");
    }

    void tunnelAdmin(String action, String argument, int revision, Consumer<String> result) {
        send(RouterControlOp.TUNNEL_ADMIN, result, "", revision, 0, action, argument);
    }

    void tunnelCommand(String name, boolean start, Consumer<String> result) {
        send(RouterControlOp.TUNNEL, result, "unavailable", 0, start ? 1 : 0, name);
    }

    void banCommand(String hash, boolean ban, Consumer<String> result) {
        send(RouterControlOp.BAN, result, "unavailable", 0, ban ? 1 : 0, hash);
    }

    void applyRuntimeLogLevel(String level, Consumer<Boolean> result) {
        send(RouterControlOp.LOG_LEVEL,
                value -> result.accept("1".equals(value)), "0", 0, 0, level);
    }

    void readAddressBook(Consumer<String> result) {
        send(RouterControlOp.BOOK, result, "");
    }

    void addressReview(String request, Consumer<String> result) {
        send(RouterControlOp.REVIEW, result, "", 0, 0, request);
    }

    void readBlockedAddresses(Consumer<String> result) {
        send(RouterControlOp.BLOCKED, result, "");
    }

    void blockAddress(String name, Consumer<Boolean> result) {
        send(RouterControlOp.BLOCK, value -> result.accept("1".equals(value)), "0", 0, 0, name);
    }

    void unblockAddress(String name, Consumer<Boolean> result) {
        send(RouterControlOp.UNBLOCK, value -> result.accept("1".equals(value)), "0", 0, 0, name);
    }

    void removeAddress(String name, Consumer<Boolean> result) {
        send(RouterControlOp.REMOVE, value -> result.accept("1".equals(value)), "0", 0, 0, name);
    }

    void addAddressChecked(
            String name, String destination, boolean replace, Consumer<String> result) {
        send(RouterControlOp.ADD, result, "unavailable", 0, replace ? 1 : 0, name, destination);
    }

    void readSubscriptions(Consumer<String> result) {
        send(RouterControlOp.SUBSCRIPTIONS, result, "");
    }

    void subscriptionCommand(String url, boolean add, Consumer<String> result) {
        send(RouterControlOp.SUBSCRIBE, result, "unavailable", 0, add ? 1 : 0, url);
    }

    void torrentCommand(String request, Consumer<String> result) {
        send(RouterControlOp.TORRENT, result, RouterControlOp.STOPPED, 0, 0, request);
    }

    void torrentInbox(int tunnel, String selection, String action, Consumer<String> result) {
        send(RouterControlOp.INBOX, result, "", tunnel, 0, selection, action);
    }

    void importTorrent(int tunnel, Uri document, Consumer<String> result) {
        send(RouterControlOp.IMPORT, result, RouterControlOp.STOPPED, tunnel, 0,
                document == null ? null : document.toString());
    }

    void selectPayloadTree(TorrentControl.PayloadTarget target, Uri tree, Consumer<Boolean> result) {
        send(RouterControlOp.TREE,
                value
                -> result.accept("1".equals(value)),
                "0", target.tunnel(), 0, target.name(), target.hash(),
                tree == null ? null : tree.toString(), target.id(), Long.toString(target.revision()));
    }

    void detachPayload(String tunnel, String hash, Consumer<Boolean> result) {
        send(RouterControlOp.DETACH,
                value -> result.accept("1".equals(value)), "0", 0, 0, tunnel, hash);
    }

    void readTorrentStorageStatus(String tunnel, String hash, Consumer<String> result) {
        send(RouterControlOp.STORAGE, result, "", 0, 0, tunnel, hash);
    }
}
