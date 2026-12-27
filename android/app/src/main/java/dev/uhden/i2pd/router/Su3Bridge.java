/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package dev.uhden.i2pd.router;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;

import androidx.annotation.Keep;

import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.FutureTask;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Router-side transport. Each verification uses a distinct service
 * instance. No blocking Binder call runs on the router's main thread.
 *
 * <p>Every exchange calls {@code bindIsolatedService} with a unique
 * binding name, waits up to 8 s for the connection and 20 s overall,
 * then always unbinds. The single worker accepts at most one running
 * and one queued verification; a saturated executor fails closed. A
 * late or duplicate service connection is rejected because its
 * retirement flag is already set.</p>
 */
@Keep
final class Su3Bridge {
    private static volatile Context application;
    private static final AtomicLong NEXT = new AtomicLong();
    private static final ThreadPoolExecutor WORKER =
            new ThreadPoolExecutor(1, 1, 30, TimeUnit.SECONDS, new ArrayBlockingQueue<>(1));

    private Su3Bridge() {
    }

    /* Stores only the application context at wrapper creation. */
    static void configure(Context context) {
        application = context.getApplicationContext();
    }

    /*
     * One isolated binding attempt. The bound latch is released by
     * connection, death, null binding or invalidation so the worker
     * never waits for a dead callback that may not arrive. Endpoint
     * publication is one-shot and refused once retired.
     */
    private static final class Link implements ServiceConnection {
        final CountDownLatch bound = new CountDownLatch(1);
        final AtomicBoolean retired = new AtomicBoolean();
        final AtomicBoolean registered = new AtomicBoolean();
        final AtomicReference<ISu3Verifier> endpoint = new AtomicReference<>();

        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            if (binder == null || retired.get()) {
                invalidate();
                return;
            }
            var candidate = ISu3Verifier.Stub.asInterface(binder);
            if (candidate == null || retired.get() || !endpoint.compareAndSet(null, candidate)) {
                invalidate();
                return;
            }
            bound.countDown();
        }

        void invalidate() {
            retired.set(true);
            bound.countDown();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            invalidate();
        }
        @Override
        public void onBindingDied(ComponentName name) {
            invalidate();
        }
        @Override
        public void onNullBinding(ComponentName name) {
            invalidate();
        }

        void release(Context context) {
            if (registered.compareAndSet(true, false)) {
                try {
                    context.unbindService(this);
                } catch (RuntimeException ignored) {
                    // Binding already revoked. Never reuse this slot.
                }
            }
        }

        void check() throws InterruptedException {
            if (retired.get() || Thread.currentThread().isInterrupted())
                throw new InterruptedException();
        }
    }

    /** Startup must actually bind, claim the isolated role and reply. */
    static boolean ready() {
        return exchange(null, null, null, false) != null;
    }

    static byte[][] extract(byte[] signer, byte[] key, byte[] archive, boolean fresh) {
        if (signer == null || key == null || archive == null || signer.length < 1
                || signer.length > 255 || key.length < 1 || key.length > 1024 || archive.length < 1
                || archive.length > Su3Protocol.ARCHIVE)
            return null;
        return exchange(signer, key, archive, fresh);
    }

    /*
     * Run one complete bind, HELLO, transfer and FINISH exchange. The
     * finally path invalidates the link and cancels the queued job; a
     * synchronous Binder call can outlive interruption, so unbind is
     * also scheduled on the main executor. All failures return null.
     */
    private static byte[][] exchange(byte[] signer, byte[] key, byte[] archive, boolean fresh) {
        Context context = application;
        long generation = NEXT.incrementAndGet();
        if (context == null || generation <= 0)
            return null;
        var link = new Link();
        var job = new FutureTask<byte[][]>(() -> {
            link.check();
            var target = new Intent(context, Su3VerifierService.class);
            try {
                link.registered.set(true);
                boolean accepted = context.bindIsolatedService(target, Context.BIND_AUTO_CREATE,
                        "su3" + generation, context.getMainExecutor(), link);
                if (!accepted)
                    return null;
                link.check();
                if (!link.bound.await(8, TimeUnit.SECONDS))
                    return null;
                link.check();
                ISu3Verifier remote = link.endpoint.get();
                if (remote == null)
                    return null;
                var client = new Su3Protocol.Client(generation, (epoch, op, index, data) -> {
                    link.check();
                    byte[] answer = remote.step(epoch, op, index, data);
                    link.check();
                    return answer;
                });
                client.hello();
                return archive == null ? new byte[0][]
                                       : client.extract(signer, key, archive, fresh);
            } finally {
                link.invalidate();
                link.release(context);
            }
        });
        try {
            WORKER.execute(job);
            return job.get(20, TimeUnit.SECONDS);
        } catch (InterruptedException stopped) {
            Thread.currentThread().interrupt();
            return null;
        } catch (Exception failure) {
            return null;
        } finally {
            link.invalidate();
            job.cancel(true);
            // A synchronous Binder call can outlive interruption.
            // Revoke its binding independently of the worker thread.
            try {
                if (link.registered.get())
                    context.getMainExecutor().execute(() -> link.release(context));
            } catch (RuntimeException ignored) {
                // The binding is already being torn down.
            }
        }
    }
}
