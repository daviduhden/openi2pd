/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.os.Handler;
import android.os.Looper;

import java.io.IOException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Foreground mail and IRC operations request listener identity without sending user content. */
final class ApplicationConnection {
    private static final Handler MAIN = new Handler(Looper.getMainLooper());

    private ApplicationConnection() {
    }

    /** Worker thread only. Cancellation also ends the wait for a missing router callback. */
    static String listener(RouterViewModel model, ApplicationRoute route, AtomicBoolean canceled)
            throws IOException {
        var result = new AtomicReference<String>();
        var ready = new CountDownLatch(1);
        if (Looper.myLooper() == Looper.getMainLooper() || canceled.get() || !MAIN.post(() -> {
            if (canceled.get()) {
                ready.countDown();
                return;
            }
            model.tunnelAdmin("app-route", route.encode(), 0, response -> {
                if (!canceled.get() && ApplicationRoute.ticket(response))
                    result.set(response);
                ready.countDown();
            });
        }))
            throw new IOException();
        try {
            long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(10);
            while (!ready.await(100, TimeUnit.MILLISECONDS))
                if (canceled.get() || System.nanoTime() - end >= 0)
                    throw new IOException();
            if (canceled.get() || result.get() == null || System.nanoTime() - end >= 0)
                throw new IOException();
            return result.get();
        } catch (InterruptedException stopped) {
            Thread.currentThread().interrupt();
            throw new IOException();
        }
    }
}
