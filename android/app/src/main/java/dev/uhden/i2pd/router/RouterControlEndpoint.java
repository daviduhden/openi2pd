/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlEndpoint.
 */

package dev.uhden.i2pd.router;

import android.net.Uri;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Process;
import android.os.RemoteException;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

/**
 * Non-exported router endpoint. Binder threads only admit work and
 * serve immutable pages. The service main thread owns dispatch, SAF
 * tickets and listener registration. Never call a remote object under
 * the session registry or a page lock.
 *
 * <p><b>Authority.</b> The endpoint is attached to the router service,
 * admits only the application UID and binds every session to the
 * caller PID that opened it. A different PID in the same app cannot use
 * the generation. <b>Lock order:</b> a {@code Session} monitor may
 * enter the shared {@code sessions} map lock, but code holding
 * {@code sessions} never enters a session monitor or calls Binder.</p>
 *
 * <p><b>Binding lifetime.</b> {@link #detach(boolean)} with
 * {@code permanent=false} rejects new sessions while allowing the
 * started service to reopen admission on a later rebind; permanent
 * detachment is final for this instance.</p>
 */
final class RouterControlEndpoint extends IRouterControl.Stub {
    private final RouterService service;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Map<Long, Session> sessions = new HashMap<>();
    private final SecureRandom random = new SecureRandom();
    private boolean accepting;
    private boolean stopped;

    RouterControlEndpoint(RouterService service) {
        this.service = service;
    }

    IBinder attach() {
        synchronized (sessions) {
            accepting = !stopped;
            return this;
        }
    }

    /*
     * Register one bounded session. The death recipient is linked after
     * insertion; if the observer died during linking, the session is
     * retracted before returning 0.
     */
    @Override
    public long open(int protocolVersion, IRouterObserver observer) {
        int pid = Binder.getCallingPid();
        if (Binder.getCallingUid() != Process.myUid() || pid <= 0
                || protocolVersion != RouterControlOp.VERSION || observer == null)
            return 0;
        long id = random.nextLong() & Long.MAX_VALUE;
        Session session = new Session(id, pid, observer);
        synchronized (sessions) {
            if (!accepting || id == 0 || sessions.size() >= 4 || sessions.containsKey(id))
                return 0;
            sessions.put(id, session);
        }
        try {
            observer.asBinder().linkToDeath(session, 0);
            if (session.live())
                return id;
            session.unlink();
        } catch (RemoteException | RuntimeException error) {
            session.binderDied();
        }
        return 0;
    }

    /* Exact UID and PID match against the session that owns id. */
    private Session owner(long id) {
        if (Binder.getCallingUid() != Process.myUid())
            return null;
        synchronized (sessions) {
            Session value = sessions.get(id);
            return value != null && value.pid == Binder.getCallingPid() ? value : null;
        }
    }

    @Override
    public boolean submit(long generation, long request, int operation, int number, int flags,
            String[] arguments) {
        Session session = owner(generation);
        if (session == null || arguments == null || arguments.length > 33)
            return false;
        String[] args = arguments.clone();
        RouterControlOp op = RouterControlOp.decode(operation, number, flags, args);
        return op != null && session.enqueue(request, op, number, flags, args);
    }

    @Override
    public byte[] readPage(long generation, long delivery, int offset) {
        Session session = owner(generation);
        return session == null ? null : session.page(delivery, offset);
    }

    @Override
    public void release(long generation, long delivery) {
        Session session = owner(generation);
        if (session != null)
            session.release(delivery);
    }

    @Override
    public void close(long generation) {
        Session session = owner(generation);
        if (session != null)
            session.binderDied();
    }

    /** Revoke all clients at last unbind or permanent destruction. */
    void detach(boolean permanent) {
        List<Session> retired;
        synchronized (sessions) {
            accepting = false;
            stopped |= permanent;
            retired = new ArrayList<>(sessions.values());
            sessions.clear();
        }
        for (Session session : retired)
            session.retire();
    }

    private static Uri document(String text) {
        Uri uri = Uri.parse(text);
        if (!"content".equals(uri.getScheme()) || uri.getAuthority() == null)
            throw new IllegalArgumentException();
        return uri;
    }

    private record Page(byte[] bytes, Runnable expiry) {}

    private final class Session implements RouterService.Listener, IBinder.DeathRecipient {
        final long id;
        final int pid;
        final IRouterObserver observer;
        final Map<Long, Runnable> requests = new HashMap<>();
        final Map<Long, Page> pages = new HashMap<>();
        long lastRequest, lastDelivery;
        int retained;
        final AtomicBoolean retired = new AtomicBoolean();
        // Only touched by the service main thread.
        long watch, creation, ticket;
        byte[] metadata;
        Runnable cancel;
        TorrentSafStorage.Inbox inbox;

        Session(long id, int pid, IRouterObserver observer) {
            this.id = id;
            this.pid = pid;
            this.observer = observer;
        }

        boolean live() {
            synchronized (sessions) {
                return sessions.get(id) == this;
            }
        }

        @Override
        public void binderDied() {
            synchronized (sessions) {
                if (!sessions.remove(id, this))
                    return;
            }
            main.post(this::retire);
        }

        void unlink() {
            try {
                observer.asBinder().unlinkToDeath(this, 0);
            } catch (RuntimeException ignored) {
                // Already dead or detached before registration.
            }
        }

        /*
         * Runs on the service main thread. Unlink and unregister the
         * listener, close session-owned SAF work and cancellation, then
         * clear timer callbacks and delivery state under its monitor.
         */
        void retire() {
            if (!retired.compareAndSet(false, true))
                return;
            unlink();
            service.unregisterListener(this);
            var ownedInbox = inbox;
            inbox = null;
            if (ownedInbox != null)
                ownedInbox.close();
            var stop = cancel;
            cancel = null;
            if (stop != null)
                stop.run();
            metadata = null;
            watch = 0;
            creation = 0;
            ticket = 0;
            synchronized (this) {
                for (Runnable expiry : requests.values())
                    main.removeCallbacks(expiry);
                for (Page page : pages.values())
                    main.removeCallbacks(page.expiry());
                requests.clear();
                pages.clear();
                retained = 0;
            }
        }

        /*
         * Admit a strictly increasing request id up to the pending cap.
         * Both the deadline and dispatch post must succeed; a failed
         * post rolls the entry back. Dispatch runs on main outside the
         * monitor and rechecks active().
         */
        synchronized boolean enqueue(
                long request, RouterControlOp op, int number, int flags, String[] args) {
            if (!live() || request <= lastRequest || requests.size() >= RouterControlOp.MAX_PENDING)
                return false;
            lastRequest = request;
            Runnable expiry = () -> finish(request, null);
            requests.put(request, expiry);
            if (main.postDelayed(expiry, op.deadlineMillis()) && main.post(() -> {
                    if (!active(request))
                        return;
                    try {
                        dispatch(request, op, number, flags, args);
                    } catch (RuntimeException ignored) {
                        finish(request, null);
                    }
                }))
                return true;
            main.removeCallbacks(expiry);
            requests.remove(request);
            return false;
        }

        synchronized boolean active(long request) {
            return live() && requests.containsKey(request);
        }

        synchronized byte[] page(long delivery, int offset) {
            Page page = pages.get(delivery);
            if (page == null || !live() || offset < 0 || offset >= page.bytes().length
                    || offset % RouterControlOp.PAGE != 0)
                return null;
            return Arrays.copyOfRange(page.bytes(), offset,
                    Math.min(offset + RouterControlOp.PAGE, page.bytes().length));
        }

        synchronized void release(long delivery) {
            Page page = pages.remove(delivery);
            if (page != null) {
                main.removeCallbacks(page.expiry());
                retained -= page.bytes().length;
            }
        }

        /*
         * Retain a delivery under the page budget (20 pages, 3 MiB,
         * 30 s expiry). A null or over-budget payload becomes a
         * zero-length FAILURE; an empty payload sends delivery 0. The
         * observer callback runs outside the monitor; a dead binder
         * retires this session.
         */
        void publish(long request, int kind, byte[] bytes) {
            if (!live())
                return;
            long delivery;
            synchronized (this) {
                if (!live())
                    return;
                if (bytes == null || bytes.length > RouterControlOp.MAX_BYTES || pages.size() >= 20
                        || retained + bytes.length > 3 * RouterControlOp.MAX_BYTES
                        || lastDelivery == Long.MAX_VALUE) {
                    kind = RouterControlOp.FAILURE;
                    bytes = new byte[0];
                }
                delivery = bytes.length == 0 ? 0 : ++lastDelivery;
                if (delivery != 0) {
                    Runnable expiry = () -> release(delivery);
                    pages.put(delivery, new Page(bytes, expiry));
                    retained += bytes.length;
                    main.postDelayed(expiry, 30_000L);
                }
            }
            try {
                observer.ready(id, request, delivery, kind, bytes.length);
            } catch (RemoteException | RuntimeException error) {
                binderDied();
            }
        }

        /*
         * Complete one request exactly once on the service main thread.
         * A failed SAF creation runs its cancel hook; a successful one
         * leaves the metadata/ticket pair bound to this session until
         * export, replacement creation or retirement.
         */
        void finish(long request, String value) {
            synchronized (this) {
                Runnable expiry = requests.remove(request);
                if (expiry == null)
                    return;
                main.removeCallbacks(expiry);
            }
            if (creation == request) {
                var stop = value == null ? cancel : null;
                creation = 0;
                cancel = null;
                if (stop != null)
                    stop.run();
            }
            publish(request, RouterControlOp.TEXT,
                    value == null ? null : value.getBytes(StandardCharsets.UTF_8));
        }

        @Override
        public void onRouterSnapshot(RouterSnapshot value) {
            if (watch == 0 || !live())
                return;
            try {
                publish(watch, RouterControlOp.SNAPSHOT, RouterControlCodec.snapshot(value));
            } catch (IOException ignored) {
                publish(watch, RouterControlOp.FAILURE, null);
            }
        }

        @Override
        public void onRouterLogs(List<LogEntry> value) {
            if (watch == 0 || !live())
                return;
            try {
                publish(watch, RouterControlOp.LOGS, RouterControlCodec.logs(value));
            } catch (IOException ignored) {
                publish(watch, RouterControlOp.FAILURE, null);
            }
        }

        void progress(long request, long bytes) {
            if (!active(request))
                return;
            try {
                observer.progress(id, request, bytes);
            } catch (RemoteException | RuntimeException error) {
                binderDied();
            }
        }

        void dispatch(
                long request, RouterControlOp operation, int number, int flags, String[] args) {
            Consumer<String> result = value -> finish(request, value);
            Consumer<Boolean> ok = success -> result.accept(success ? "1" : "0");
            boolean enabled = (flags & 1) != 0;
            switch (operation) {
            case WATCH -> {
                watch = request;
                service.registerListener(this);
                result.accept("");
            }
            case UNWATCH -> {
                watch = 0;
                service.unregisterListener(this);
                result.accept("");
            }
            case REFRESH -> {
                service.refresh();
                result.accept("");
            }
            case SETUP -> service.readSetupState(result);
            case CLEAR_LOGS -> {
                service.clearLogs();
                result.accept("");
            }
            case LEASE_IMPORT ->
                service.importLease(document(args[0]), () -> !active(request), result);
            case LEASE_ACCESS -> service.leaseAccess(args[0], () -> !active(request), result);
            case LOCAL_RESEED ->
                service.importReseed(document(args[0]), () -> !active(request), result);
            case RESEED_EXPORT ->
                service.exportReseed(document(args[0]),
                        ()
                                -> !active(request),
                        exported -> result.accept(exported ? "ok" : "failed"));
            case RESEED -> service.requestReseed(result);
            case TRANSIT -> service.setTransit(enabled, result);
            case BANDWIDTH -> service.setBandwidth(args[0], result);
            case SHARE -> service.setShareRatio(number, result);
            case RESEED_STATUS -> service.readReseedStatus(result);
            case SERVICES -> service.readTunnelServices(result);
            case TUNNEL_ADMIN -> service.tunnelAdmin(args[0], args[1], number, result);
            case TUNNEL -> service.tunnelCommand(args[0], enabled, result);
            case BAN -> service.banCommand(args[0], enabled, result);
            case LOG_LEVEL -> service.applyRuntimeLogLevel(args[0], ok);
            case BOOK -> service.readAddressBook(result);
            case REVIEW -> {
                // Host-document reviews carry one content URI, so
                // split them here. Other host actions get this
                // session's owner prefix before dispatch.
                String owner = "@" + id + " ";
                String line = args[0];
                if (line.startsWith("HOSTS-IMPORT ")) {
                    service.hostsDocument(document(line.substring(13)), owner, "", 0,
                            () -> !active(request), result);
                } else if (line.startsWith("HOSTS-SAVE ")) {
                    String[] parts = line.split(" ", 4);
                    service.hostsDocument(document(parts[3]), owner, parts[1],
                            Integer.parseInt(parts[2]), () -> !active(request), result);
                } else if (line.startsWith("HOSTS-") || line.startsWith("ADMIN HOSTS-")) {
                    service.addressReview(owner + line, result);
                } else {
                    service.addressReview(line, result);
                }
            }
            case BLOCKED -> service.readBlockedAddresses(result);
            case BLOCK -> service.blockAddress(args[0], ok);
            case UNBLOCK -> service.unblockAddress(args[0], ok);
            case REMOVE -> service.removeAddress(args[0], ok);
            case ADD -> service.addAddressChecked(args[0], args[1], enabled, result);
            case SUBSCRIPTIONS -> service.readSubscriptions(result);
            case SUBSCRIBE -> service.subscriptionCommand(args[0], enabled, result);
            case TORRENT -> service.torrentCommand(args[0], result);
            case CREATE -> {
                // One creation per session; ticket is request id.
                if (creation != 0) {
                    result.accept(null);
                    return;
                }
                creation = request;
                metadata = null;
                cancel = service.createSafTorrent(document(args[0]), enabled, number,
                        Arrays.copyOfRange(args, 1, args.length), (flags & 2) != 0,
                        bytes -> progress(request, bytes), data -> {
                            if (!active(request))
                                return;
                            metadata = data;
                            ticket = request;
                            result.accept(data == null ? null : Long.toString(request));
                        });
            }
            case CANCEL_CREATE -> {
                long pending = creation;
                if (pending != 0)
                    finish(pending, null);
                else {
                    var stop = cancel;
                    cancel = null;
                    if (stop != null)
                        stop.run();
                }
                result.accept("");
            }
            case EXPORT -> {
                if (metadata == null || !Long.toString(ticket).equals(args[1]))
                    ok.accept(false);
                else
                    service.exportTorrent(document(args[0]), metadata, () -> !active(request), ok);
            }
            case INBOX -> {
                // A URI starts or replaces the session's scan; a
                // numeric action approves one entry; close ends it.
                if (args[1].startsWith("content://")) {
                    var previous = inbox;
                    inbox = null;
                    if (previous != null)
                        previous.close();
                    inbox = new TorrentSafStorage.Inbox(args[0], number);
                }
                var owner = inbox;
                if (owner == null || !owner.selection.equals(args[0]) || owner.tunnel != number) {
                    result.accept("");
                } else if (args[1].equals("close")) {
                    inbox = null;
                    owner.close();
                    result.accept("");
                } else {
                    service.readInbox(owner, args[1], () -> !active(request), result);
                }
            }
            case IMPORT ->
                service.importTorrent(number, document(args[0]), () -> !active(request), result);
            case TREE ->
                service.selectPayloadTree(
                        new TorrentControl.PayloadTarget(
                                number, args[0], args[3], args[1], Long.parseLong(args[4])),
                        document(args[2]), () -> !active(request), ok);
            case DETACH -> service.detachPayload(args[0], args[1], ok);
            case STORAGE -> service.readTorrentStorageStatus(args[0], args[1], result);
            }
        }
    }
}
