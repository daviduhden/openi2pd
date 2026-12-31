/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.os.SystemClock;

import androidx.fragment.app.Fragment;

import java.io.IOException;
import java.lang.ref.WeakReference;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.nio.ByteBuffer;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.channels.SocketChannel;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.SynchronousQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * One foreground IRC connection. Only this process holds the loopback
 * socket. An independently bound UID parses IRC and issues one bounded
 * frame per exchange. A lost binding or a retired route ends the attempt.
 */
final class IrcClient implements AutoCloseable, ServiceConnection {
    // Ordinals match irc/Session.h and version 1 of the isolated wire format.
    enum Phase { OFFLINE, CONNECTING, REGISTERING, ONLINE, WAITING, CLOSING, CLOSED }
    enum Kind { MESSAGE, ACTION, NOTICE, JOIN, PART, QUIT, NICK, KICK, TOPIC, NAMES,
        MODE, REPLY, ERROR, STATUS, OTR, INVITE }
    enum Failure { ROUTE, UNAVAILABLE, INVALID, LOST, STOPPED }

    record Member(String nick, String prefixes) {}
    record Event(long serial, Kind kind, String sender, String target, String text, String time,
            String account) {}
    record Snapshot(long selection, Phase phase, String nick, String target, String topic,
            boolean complete, List<String> channels, List<String> queries, List<Member> members,
            List<Event> events, List<String> capabilities, boolean allowPlain, boolean refused) {}

    interface Listener {
        void changed(Snapshot view);
        void ended(Failure failure);
    }

    private record Request(long selection, byte[] target, byte[] command) {
        void erase() {
            Arrays.fill(command, (byte) 0);
            Arrays.fill(target, (byte) 0);
        }
    }

    // One physical worker even if a Binder call outlives view recreation.
    private static final ThreadPoolExecutor LANE =
            new ThreadPoolExecutor(1, 1, 30, TimeUnit.SECONDS, new SynchronousQueue<>());
    // At most one close in flight and one waiting. A rejected close runs
    // on the caller instead of being discarded so a rapid replacement or
    // cancel cannot leak the channel descriptor.
    static final ThreadPoolExecutor STOP = new ThreadPoolExecutor(0, 1, 30,
            TimeUnit.SECONDS, new ArrayBlockingQueue<>(1), new ThreadPoolExecutor.CallerRunsPolicy());
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final AtomicLong NEXT = new AtomicLong();
    private final long generation = NEXT.incrementAndGet();
    private final Context context;
    private final WeakReference<RouterViewModel> model;
    private final CountDownLatch bound = new CountDownLatch(1);
    private final AtomicBoolean canceled = new AtomicBoolean();
    private final AtomicReference<SocketChannel> connection = new AtomicReference<>();
    private final AtomicReference<Request> pending = new AtomicReference<>();
    private final AtomicBoolean posting = new AtomicBoolean();
    private final Runnable watchdog = this::checkProgress;
    private volatile long expires;
    private volatile IIrcSession endpoint;
    private volatile Selector selector;

    // Main thread only. No worker holds a Fragment or a copy of the listener.
    private Listener listener;
    private Snapshot latest;
    private boolean registered;
    private boolean busy;

    IrcClient(Fragment owner, RouterViewModel model, Listener listener) {
        context = owner.requireContext().getApplicationContext();
        this.model = new WeakReference<>(model);
        this.listener = listener;
    }

    boolean start(ApplicationRoute route, String nick, String channel, boolean allowPlain) {
        if (!BuildConfig.WITH_IRC || generation <= 0 || registered || canceled.get()
                || route == null || !"irc".equals(route.kind()) || !IrcPresentation.peer(nick)
                || channel == null || (!channel.isEmpty() && !IrcPresentation.channel(channel)))
            return false;
        try {
            expires = SystemClock.elapsedRealtime() + 12000;
            var intent = new Intent(context, IrcSessionService.class);
            registered = true;
            if (context.bindIsolatedService(intent, Context.BIND_AUTO_CREATE, "irc" + generation,
                    context.getMainExecutor(), this)) {
                LANE.execute(() -> connect(route, nick, channel, allowPlain));
                MAIN.postDelayed(watchdog, 1000);
                return true;
            }
        } catch (RuntimeException unavailable) {
            // No second worker or in-process fallback.
        }
        close();
        return false;
    }

    boolean submit(Snapshot view, String line) {
        if (canceled.get() || busy || view == null || latest != view || line == null
                || !(line.startsWith("/") ? IrcPresentation.command(view, line)
                                         : IrcPresentation.message(view, line)))
            return false;
        try {
            var next = new Request(view.selection(), IrcWire.encode(view.target(), 50),
                    IrcWire.encode(line, IrcWire.LINE));
            if (!pending.compareAndSet(null, next)) {
                next.erase();
                return false;
            }
            busy = true;
            wake();
            return true;
        } catch (IOException malformed) {
            return false;
        }
    }

    private void wake() {
        var current = selector;
        if (current != null)
            current.wakeup();
    }

    private void checkProgress() {
        if (canceled.get())
            return;
        if (SystemClock.elapsedRealtime() >= expires)
            end(endpoint == null ? Failure.UNAVAILABLE : Failure.LOST);
        else
            MAIN.postDelayed(watchdog, 1000);
    }

    private void end(Failure failure) {
        var owner = listener;
        close();
        if (owner != null)
            owner.ended(failure);
    }

    @Override
    public void close() {
        if (!canceled.compareAndSet(false, true))
            return;
        MAIN.removeCallbacks(watchdog);
        listener = null;
        latest = null;
        var request = pending.getAndSet(null);
        if (request != null)
            request.erase();
        bound.countDown();
        wake();
        var stream = connection.getAndSet(null);
        if (stream != null)
            closeLater(stream);
        if (registered) {
            registered = false;
            try {
                context.unbindService(this);
            } catch (RuntimeException revoked) {
                // A failed or dead binding is never reused.
            }
        }
        endpoint = null;
    }

    static void closeLater(SocketChannel stream) {
        if (stream == null)
            return;
        STOP.execute(() -> {
            try {
                stream.close();
            } catch (IOException | RuntimeException ignored) {
                // Closing a retired channel cannot reauthorize it.
            }
        });
    }

    @Override
    public void onServiceConnected(ComponentName name, IBinder binder) {
        if (canceled.get())
            return;
        var candidate = IIrcSession.Stub.asInterface(binder);
        if (candidate == null || endpoint != null) {
            end(Failure.UNAVAILABLE);
            return;
        }
        endpoint = candidate;
        bound.countDown();
    }

    @Override
    public void onServiceDisconnected(ComponentName name) {
        end(Failure.LOST);
    }

    @Override
    public void onNullBinding(ComponentName name) {
        end(Failure.UNAVAILABLE);
    }

    @Override
    public void onBindingDied(ComponentName name) {
        end(Failure.LOST);
    }

    private void check() throws IOException {
        if (canceled.get() || Thread.currentThread().isInterrupted()
                || SystemClock.elapsedRealtime() >= expires)
            throw new IOException();
    }

    private void authorize(ApplicationRoute route, SocketChannel stream) throws IOException {
        var router = model.get();
        if (router == null)
            throw new IOException();
        expires = SystemClock.elapsedRealtime() + 27000;
        ApplicationRoute.checkedRoute(() -> ApplicationConnection.listener(router, route, canceled),
                null, () -> {
                    check();
                    var loopback = InetAddress.getByAddress(new byte[] {127, 0, 0, 1});
                    stream.socket().connect(new InetSocketAddress(loopback, route.local()), 5000);
                });
        check();
    }

    private void connect(ApplicationRoute route, String nick, String channel, boolean plain) {
        Failure result = Failure.UNAVAILABLE;
        try {
            if (!bound.await(10, TimeUnit.SECONDS))
                return;
            var worker = endpoint;
            if (worker == null)
                return;
            check();
            if (!worker.begin(IrcWire.PROTOCOL, generation, IrcWire.encode(route.destination(), 67),
                    route.local(), IrcWire.encode(nick, 32), IrcWire.encode(channel, 50), plain)) {
                result = Failure.INVALID;
                return;
            }
            check();
            result = Failure.ROUTE;
            try (var stream = SocketChannel.open(); var ready = Selector.open()) {
                connection.set(stream);
                selector = ready;
                check();
                authorize(route, stream);
                stream.configureBlocking(false);
                var key = stream.register(ready, SelectionKey.OP_READ);
                result = Failure.LOST;
                transfer(worker, plain, stream, ready, key);
                result = Failure.STOPPED;
            } finally {
                selector = null;
                connection.set(null);
            }
            if (!canceled.get())
                worker.finish(IrcWire.PROTOCOL, generation);
        } catch (InterruptedException stopped) {
            Thread.currentThread().interrupt();
        } catch (RemoteException | IOException | RuntimeException failure) {
            // Never put wire content, route details or Binder messages in a log.
        } finally {
            var reason = result;
            MAIN.post(() -> end(reason));
        }
    }

    // At most one unsolicited snapshot in the main queue. A command
    // receipt always reaches the editor before another command can enter.
    private boolean publish(Snapshot view, boolean receipt) {
        if (!receipt && !posting.compareAndSet(false, true))
            return false;
        MAIN.post(() -> {
            if (!receipt)
                posting.set(false);
            if (listener == null)
                return;
            if (receipt)
                busy = false;
            if (receipt || !view.equals(latest)) {
                latest = view;
                listener.changed(view);
            }
        });
        return true;
    }

    private void write(SocketChannel stream, Selector ready, SelectionKey key, byte[] bytes)
            throws IOException {
        var remaining = ByteBuffer.wrap(bytes);
        long limit = SystemClock.elapsedRealtime() + 5000;
        while (remaining.hasRemaining()) {
            check();
            long wait = limit - SystemClock.elapsedRealtime();
            if (wait <= 0)
                throw new IOException();
            if (stream.write(remaining) == 0) {
                key.interestOps(SelectionKey.OP_WRITE);
                ready.select(wait);
                ready.selectedKeys().clear();
                key.interestOps(SelectionKey.OP_READ);
            }
        }
    }

    private void transfer(IIrcSession worker, boolean plain, SocketChannel stream,
            Selector ready, SelectionKey key) throws IOException, RemoteException {
        var buffer = ByteBuffer.allocate(IrcWire.READ);
        long sequence = 0;
        int written = 0;
        boolean dirty = true;
        long refresh = 0;
        try {
            while (true) {
                check();
                expires = SystemClock.elapsedRealtime() + 12000;
                if (sequence != 0 && written == 0 && pending.get() == null) {
                    ready.select(dirty ? 100 : 1000);
                    ready.selectedKeys().clear();
                }
                check();
                int read = sequence == 0 ? 0 : stream.read(buffer);
                if (read < 0)
                    throw new IOException();
                var input = read == 0 ? IrcWire.EMPTY : Arrays.copyOf(buffer.array(), read);
                buffer.clear();
                dirty |= read > 0;
                var request = pending.getAndSet(null);
                boolean snapshot = request != null || (dirty && !posting.get()
                        && SystemClock.elapsedRealtime() >= refresh);
                IrcWire.Reply reply;
                try {
                    check();
                    ++sequence;
                    long selection = request == null ? 0 : request.selection();
                    byte[] target = request == null ? IrcWire.EMPTY : request.target();
                    byte[] command = request == null ? IrcWire.EMPTY : request.command();
                    reply = IrcWire.decode(worker.exchange(IrcWire.PROTOCOL, generation,
                            sequence, written, input, selection, target, command, snapshot),
                            sequence, plain, snapshot);
                    if (!IrcWire.authorized(reply, selection, target, command)) {
                        Arrays.fill(reply.output(), (byte) 0);
                        throw new IOException();
                    }
                } finally {
                    Arrays.fill(input, (byte) 0);
                    Arrays.fill(buffer.array(), 0, read, (byte) 0);
                    if (request != null)
                        request.erase();
                }
                byte[] output = reply.output();
                try {
                    check();
                    if (reply.view() != null) {
                        dirty = !publish(reply.view(), request != null);
                        refresh = SystemClock.elapsedRealtime() + 100;
                    }
                    write(stream, ready, key, output);
                    written = output.length;
                    if (reply.view() != null && reply.view().phase() == Phase.CLOSING)
                        return;
                } finally {
                    Arrays.fill(output, (byte) 0);
                }
            }
        } finally {
            Arrays.fill(buffer.array(), (byte) 0);
        }
    }
}
