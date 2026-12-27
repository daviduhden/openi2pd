/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailMessage.require;

import android.content.Context;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;

import java.io.Closeable;
import java.io.IOException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.SynchronousQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/**
 * One physical operation across view recreation. A provider that
 * ignores cancellation keeps the admission slot until it returns.
 *
 * <p>The process-wide lane admits one mail operation at a time with no
 * queue, so a second concurrent request is rejected instead of piling
 * up sockets. A scheduled 45 s alarm cancels the operation and posts
 * its timeout callback on the main thread. {@link #cancel()} closes the
 * current socket or descriptor off the task thread and cancels the
 * provider signal; it is idempotent.</p>
 */
final class MailTask {
    private static final ThreadPoolExecutor EXECUTOR =
            new ThreadPoolExecutor(1, 1, 30, TimeUnit.SECONDS, new SynchronousQueue<>());
    private static final ScheduledThreadPoolExecutor STOP = new ScheduledThreadPoolExecutor(2);
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private final AtomicBoolean canceled = new AtomicBoolean();
    private final AtomicReference<Closeable> current = new AtomicReference<>();
    private final CancellationSignal signal = new CancellationSignal();

    static {
        STOP.setRemoveOnCancelPolicy(true);
    }

    /*
     * Run one operation on the single lane. False means the lane was
     * busy or shut down; no callback is posted in that case.
     */
    boolean start(Runnable task, Runnable timeout) {
        try {
            EXECUTOR.execute(() -> {
                var alarm = STOP.schedule(() -> {
                    cancel();
                    MAIN.post(timeout);
                }, 45, TimeUnit.SECONDS);
                try {
                    task.run();
                } finally {
                    alarm.cancel(false);
                    current.set(null);
                }
            });
            return true;
        } catch (RejectedExecutionException ignored) {
            return false;
        }
    }

    void cancel() {
        if (!canceled.compareAndSet(false, true))
            return;
        STOP.execute(() -> {
            Closeable resource = current.getAndSet(null);
            if (resource != null) {
                try {
                    resource.close();
                } catch (IOException | RuntimeException ignored) {
                    // Revocation is final even after a close error.
                }
            }
            signal.cancel();
        });
    }

    void check() throws IOException {
        require(!canceled.get());
    }

    /*
     * Read-only control request. No mail operands cross Binder. The
     * latch is bounded to 10 s; the scan walks at most 16 tunnel pages
     * (offset 0..240) to find the running local client listener.
     */
    private String listener(RouterViewModel model, MailClient.Service service) throws IOException {
        var result = new AtomicReference<String>();
        var ready = new CountDownLatch(1);
        MAIN.post(() -> scan(model, service, 0, ready, result));
        try {
            require(ready.await(10, TimeUnit.SECONDS) && result.get() != null);
        } catch (InterruptedException stopped) {
            Thread.currentThread().interrupt();
            throw new IOException();
        }
        check();
        return result.get();
    }

    private void scan(RouterViewModel model, MailClient.Service service, int offset,
            CountDownLatch ready, AtomicReference<String> result) {
        if (canceled.get()) {
            ready.countDown();
            return;
        }
        model.tunnelAdmin("list", Integer.toString(offset), 0, response -> {
            var inventory = RuntimeAdminPolicy.inventory(response, offset);
            String ticket = service.ticket(inventory);
            if (ticket == null && inventory != null && offset + 16 < inventory.total()
                    && offset < 240) {
                scan(model, service, offset + 16, ready, result);
                return;
            }
            result.set(ticket);
            ready.countDown();
        });
    }

    /*
     * Require the same running listener on both sides of connect, so a
     * tunnel restart cannot swap the endpoint between lookup and use.
     * The client is registered as the cancellable resource before any
     * check.
     */
    void connect(MailClient client, RouterViewModel model, MailClient.Service service)
            throws IOException {
        current.set(client);
        check();
        String ticket = listener(model, service);
        client.connect(service);
        require(ticket.equals(listener(model, service)));
        check();
    }

    /*
     * Only consume a transient picker grant on a background worker.
     * Read mode returns at most MailMessage.ATTACHMENT bytes after text
     * validation. Export mode requires a zero-length document so an
     * existing file is never truncated or overwritten.
     */
    byte[] document(Context context, Uri uri, byte[] export) throws IOException {
        check();
        require(uri != null && "content".equals(uri.getScheme())
                && DocumentsContract.isDocumentUri(context, uri));
        if (export != null)
            MailMessage.validate(export);
        try (var fd = context.getContentResolver().openFileDescriptor(
                     uri, export == null ? "r" : "rw", signal)) {
            require(fd != null);
            current.set(fd);
            check();
            if (export == null) {
                try (var in = new ParcelFileDescriptor.AutoCloseInputStream(fd)) {
                    return MailMessage.readAttachment(in);
                }
            }
            // Never truncate an existing document or follow a sender
            // supplied path. A failed write is never replayed.
            require(fd.getStatSize() == 0);
            try (var out = new ParcelFileDescriptor.AutoCloseOutputStream(fd)) {
                check();
                out.write(export);
                out.flush();
            }
            return null;
        }
    }
}
