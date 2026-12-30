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
 * provider signal. Repeated cancellation has no effect.</p>
 */
final class MailTask {
    enum Kind { LIST, READ, SEND, IMPORT, EXPORT }

    final Kind kind;
    final MailSmtp submission;

    MailTask(Kind kind) {
        this.kind = kind;
        submission = kind == Kind.SEND ? new MailSmtp() : null;
    }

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
     * busy or shut down and no callback will be posted.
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
        if (submission != null)
            submission.finish();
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
     * Require the same running listener on both sides of connect, so a
     * tunnel restart cannot swap the endpoint between lookup and use.
     * The client is registered as the cancellable resource before any
     * check.
     */
    MailWire connect(MailClient client, RouterViewModel model, MailClient.Service service,
            String expected) throws IOException {
        require(service == MailClient.Service.SEND ? kind == Kind.SEND
                : kind == Kind.READ || kind == Kind.LIST);
        current.set(client);
        check();
        if (!BuildConfig.WITH_MAIL)
            throw new IOException();
        return client.connect(service, expected,
                () -> ApplicationConnection.listener(model, service.route, canceled), this::check);
    }

    /*
     * Only consume a transient picker grant on a background worker.
     * Read mode returns at most MailMessage.ATTACHMENT bytes after text
     * validation. Export mode requires a zero-length document so an
     * existing file is never truncated or overwritten.
     */
    byte[] document(Context context, Uri uri, byte[] export) throws IOException {
        check();
        require(uri != null && "content".equals(uri.getScheme()) && !DocumentsContract.isTreeUri(uri)
                && DocumentsContract.isDocumentUri(context, uri));
        return transfer((access, cancellation) -> context.getContentResolver()
                                .openFileDescriptor(uri, access, cancellation), export);
    }

    interface Document {
        ParcelFileDescriptor open(String access, CancellationSignal cancellation) throws IOException;
    }

    // Borrow one reviewed document capability. Close its descriptor
    // before returning any result to the UI, including on failure.
    byte[] transfer(Document document, byte[] export) throws IOException {
        check();
        require(export == null ? kind == Kind.IMPORT : kind == Kind.EXPORT);
        if (export != null)
            MailMessage.validate(export);
        byte[] imported = null;
        try (var fd = document.open(export == null ? "r" : "rw", signal)) {
            require(fd != null);
            current.set(fd);
            check();
            if (export == null) {
                long size = fd.getStatSize();
                require(size == -1 || (size > 0 && size <= MailMessage.ATTACHMENT));
                try (var in = new ParcelFileDescriptor.AutoCloseInputStream(fd)) {
                    // A pipe has no stat size. For a regular document
                    // check both the starting offset and the final size.
                    require(size == -1 || in.getChannel().position() == 0);
                    imported = MailMessage.readAttachment(in);
                    require(size == -1 || (imported.length == size && fd.getStatSize() == size));
                    check();
                    return imported;
                }
            }
            // Never truncate an existing document or follow a sender
            // supplied path. A failed write is never replayed.
            require(fd.getStatSize() == 0);
            try (var out = new ParcelFileDescriptor.AutoCloseOutputStream(fd)) {
                require(out.getChannel().position() == 0);
                check();
                out.write(export);
                out.flush();
                require(fd.getStatSize() == export.length);
                check();
            }
            return null;
        } catch (IOException | RuntimeException error) {
            MailMessage.wipe(imported);
            throw error;
        }
    }
}
