/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package org.openi2pd.router;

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

/**
 * Router-side transport. Each verification uses a distinct service
 * instance. No blocking Binder call runs on the router's main thread.
 */
@Keep
final class Su3Bridge {
    private static volatile Context application;
    private static final AtomicLong NEXT = new AtomicLong();
    private static final ThreadPoolExecutor WORKER = new ThreadPoolExecutor(
            1, 1, 30, TimeUnit.SECONDS, new ArrayBlockingQueue<>(1));

    private Su3Bridge() {}

    static void configure(Context context) {
        application = context.getApplicationContext();
    }

    private static final class Link implements ServiceConnection {
        final CountDownLatch bound = new CountDownLatch(1);
        final AtomicBoolean retired = new AtomicBoolean();
        final AtomicBoolean registered = new AtomicBoolean();
        volatile ISu3Verifier endpoint;

        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            if (endpoint != null || retired.get()) {
                invalidate();
                return;
            }
            endpoint = ISu3Verifier.Stub.asInterface(binder);
            bound.countDown();
        }

        void invalidate() {
            retired.set(true);
            bound.countDown();
        }

        @Override public void onServiceDisconnected(ComponentName name) { invalidate(); }
        @Override public void onBindingDied(ComponentName name) { invalidate(); }
        @Override public void onNullBinding(ComponentName name) { invalidate(); }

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
            if (retired.get() || Thread.currentThread().isInterrupted()) throw new InterruptedException();
        }
    }

    /** Startup must actually bind, claim the isolated role and reply. */
    static boolean ready() {
        return exchange(null, null, null, false) != null;
    }

    static byte[][] extract(byte[] signer, byte[] key, byte[] archive, boolean fresh) {
        if (signer == null || key == null || archive == null) return null;
        return exchange(signer, key, archive, fresh);
    }

    private static byte[][] exchange(byte[] signer, byte[] key, byte[] archive, boolean fresh) {
        Context context = application;
        long generation = NEXT.incrementAndGet();
        if (context == null || generation <= 0) return null;
        var link = new Link();
        var job = new FutureTask<byte[][]>(() -> {
            link.check();
            var target = new Intent(context, Su3VerifierService.class);
            try {
                boolean accepted = context.bindIsolatedService(target, Context.BIND_AUTO_CREATE,
                        "su3" + generation, context.getMainExecutor(), link);
                link.registered.set(true);
                if (!accepted) return null;
                link.check();
                if (!link.bound.await(8, TimeUnit.SECONDS)) return null;
                link.check();
                ISu3Verifier remote = link.endpoint;
                if (remote == null) return null;
                var client = new Su3Protocol.Client(generation, (epoch, op, index, data) -> {
                    link.check();
                    byte[] answer = remote.step(epoch, op, index, data);
                    link.check();
                    return answer;
                });
                client.hello();
                return archive == null ? new byte[0][] : client.extract(signer, key, archive, fresh);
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
            if (link.registered.get()) context.getMainExecutor().execute(() -> link.release(context));
        }
    }
}
