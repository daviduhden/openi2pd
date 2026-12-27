/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterServiceLifecycleTest.
 *
 * Instrumentation tests that bind the non-exported {@link
 * RouterService} through a remote Binder, check page and session
 * isolation, and prove that boot respects the durable stop intent.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.os.IBinder;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.rule.ServiceTestRule;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicLong;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import dev.uhden.i2pd.router.receivers.BootUpReceiver;

/*
 * Instrumentation lifecycle tests. They intentionally never start the
 * native daemon, open sockets or require a network. A device/emulator
 * must still run them in CI.
 *
 * <p>The tests clear the persisted run flag before binding so a
 * previous test or manual session cannot make {@link
 * RouterService#onCreate()} start the router. The literal keys match the
 * service's private preference contract; this is test-only and does not
 * expose the service to UI code.</p>
 */
@RunWith(AndroidJUnit4.class)
public final class RouterServiceLifecycleTest {
    @Rule public final ServiceTestRule serviceRule = new ServiceTestRule();

    private static final class Observer extends IRouterObserver.Stub {
        final CountDownLatch snapshot = new CountDownLatch(1);
        final AtomicLong delivery = new AtomicLong();
        volatile long generation;
        volatile int length;

        @Override
        public void ready(long id, long request, long token, int kind, int size) {
            if (request == 1 && kind == RouterControlOp.SNAPSHOT
                    && delivery.compareAndSet(0, token)) {
                generation = id;
                length = size;
                snapshot.countDown();
            }
        }

        @Override
        public void progress(long id, long request, long bytes) {
        }
    }

    @Test
    public void remoteControlRejectsStaleSessionsAndForeignPages() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        assertTrue(context.getSharedPreferences("router_state", Context.MODE_PRIVATE)
                        .edit()
                        .putBoolean("should_run", false)
                        .putString("run_phase", "stopped")
                        .commit());
        IBinder binder = serviceRule.bindService(new Intent(context, RouterService.class));
        assertNotNull(binder);
        try {
            // Even the same app UID must cross the actual process boundary.
            assertNull(binder.queryLocalInterface(binder.getInterfaceDescriptor()));
            var remote = IRouterControl.Stub.asInterface(binder);
            var observer = new Observer();
            assertEquals(0, remote.open(-1, observer));
            long session = remote.open(RouterControlOp.VERSION, observer);
            assertTrue(session > 0);
            String[] empty = new String[0];
            int watch = RouterControlOp.WATCH.code;
            assertFalse(remote.submit(0, 1, watch, 0, 0, empty));
            assertFalse(remote.submit(session, 1, -1, 0, 0, empty));
            assertTrue(remote.submit(session, 1, watch, 0, 0, empty));
            assertFalse(remote.submit(session, 1, watch, 0, 0, empty));
            assertTrue(observer.snapshot.await(10, TimeUnit.SECONDS));
            assertEquals(session, observer.generation);
            long page = observer.delivery.get();
            assertTrue(page > 0);
            long second = remote.open(RouterControlOp.VERSION, new Observer());
            assertTrue(second > 0 && second != session);
            assertNull(remote.readPage(second, page, 0));
            assertNull(remote.readPage(session, page, -1));
            assertNull(remote.readPage(session, page, 1));
            byte[] data = remote.readPage(session, page, 0);
            assertNotNull(data);
            assertEquals(observer.length, data.length);
            assertFalse(RouterControlCodec.snapshot(data).nativeStarted());
            remote.release(session, page);
            assertNull(remote.readPage(session, page, 0));
            remote.close(session);
            assertFalse(remote.submit(session, 2, watch, 0, 0, empty));
            remote.close(second);
        } finally {
            serviceRule.unbindService();
        }
    }

    @Test
    public void expiredDrainIsNotARequestedRunForBroadcastRestore() {
        Context context = ApplicationProvider.getApplicationContext();
        var state = context.getSharedPreferences("router_state", Context.MODE_PRIVATE);
        try {
            long now = System.currentTimeMillis();
            assertTrue(state.edit()
                            .putBoolean("should_run", true)
                            .putString("run_phase", "draining")
                            .putLong("graceful_deadline_epoch_ms", now - 1_000L)
                            .commit());
            assertFalse("an expired drain is already terminal",
                    RouterService.isStartRequested(context));
            assertTrue(state.edit().putLong("graceful_deadline_epoch_ms", now + 60_000L).commit());
            assertTrue("a live drain still requests its remaining window",
                    RouterService.isStartRequested(context));
        } finally {
            state.edit()
                    .putBoolean("should_run", false)
                    .putString("run_phase", "stopped")
                    .putLong("graceful_deadline_epoch_ms", 0L)
                    .commit();
        }
    }

    /* Exercise the receiver callback without sending a protected broadcast. */
    @Test
    public void bootBroadcastNeverRestartsAStoppedRouter() {
        Context context = ApplicationProvider.getApplicationContext();
        var state = context.getSharedPreferences("router_state", Context.MODE_PRIVATE);
        var receiverContext = new ReceiverContext(context);
        var boot = new Intent(Intent.ACTION_BOOT_COMPLETED);
        var receiver = new BootUpReceiver();
        boolean previousAutostart = AutoStartController.isEnabled(context);
        try {
            assertTrue(AutoStartController.setEnabled(context, true, false));
            assertTrue(state.edit()
                            .putBoolean("should_run", false)
                            .putString("run_phase", "stopped")
                            .putLong("graceful_deadline_epoch_ms", 0L)
                            .commit());
            receiver.onReceive(receiverContext, boot);
            assertNull("stopped router must not request service start", receiverContext.request);
            assertFalse(
                    "the persisted run must stay stopped", RouterService.isStartRequested(context));
            assertEquals("stopped", state.getString("run_phase", null));

            // A running intent with the same enabled marker reaches the
            // interceptor and carries the sticky-restore command.
            assertTrue(state.edit()
                            .putBoolean("should_run", true)
                            .putString("run_phase", "running")
                            .commit());
            receiver.onReceive(receiverContext, boot);
            assertNotNull("running intent must request service restore", receiverContext.request);
            assertEquals(new ComponentName(context, RouterService.class),
                    receiverContext.request.getComponent());
            assertNull("restore must not carry an explicit start action",
                    receiverContext.request.getAction());
        } finally {
            state.edit().putBoolean("should_run", false).putString("run_phase", "stopped").commit();
            AutoStartController.setEnabled(context, previousAutostart, false);
        }
    }

    /** Model death after submit, before the service acknowledges it. */
    @Test
    public void lostMutationIsNotReplayedOnReplacement() throws Exception {
        var main = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation();
        var submissions = new AtomicLong();
        var generations = new AtomicLong();
        var callback = new CountDownLatch(1);
        var connected = new CountDownLatch(1);
        var replacement = new CountDownLatch(1);
        var pending = new AtomicLong();
        var control = new IRouterControl.Stub() {
            @Override
            public long open(int version, IRouterObserver observer) {
                return generations.incrementAndGet();
            }

            @Override
            public boolean submit(long session, long request, int op, int number, int flags,
                    String[] args) throws android.os.RemoteException {
                submissions.incrementAndGet();
                if (op == RouterControlOp.CLEAR_LOGS.code) {
                    throw new android.os.DeadObjectException();
                }
                return false;
            }

            @Override
            public byte[] readPage(long session, long id, int offset) {
                return null;
            }

            @Override
            public void release(long session, long id) {
            }

            @Override
            public void close(long session) {
            }
        };
        var context = new ContextWrapper(ApplicationProvider.getApplicationContext()) {
            android.content.ServiceConnection original;

            @Override
            public Context getApplicationContext() {
                return this;
            }

            @Override
            public boolean bindService(
                    Intent intent, android.content.ServiceConnection connection, int flags) {
                if (original == null)
                    original = connection;
                connection.onServiceConnected(intent.getComponent(), control);
                return true;
            }

            @Override
            public void unbindService(android.content.ServiceConnection connection) {
            }
        };
        var repository = new RouterRepository(context);
        androidx.lifecycle.Observer<Boolean> listener = active -> {
            if (!Boolean.TRUE.equals(active))
                return;
            if (generations.get() == 1)
                connected.countDown();
            else
                replacement.countDown();
        };
        try {
            main.runOnMainSync(() -> {
                repository.getServiceConnected().observeForever(listener);
                repository.bind();
            });
            assertTrue(connected.await(10, TimeUnit.SECONDS));
            main.runOnMainSync(() -> {
                repository.onRouterSnapshot(RouterSnapshot.empty(null, "", "", 0));
                repository.onRouterLogs(
                        java.util.Collections.singletonList(new LogEntry(1, 1, "info", "old")));
                assertNotNull(repository.getSnapshot().getValue());
                assertEquals(1, repository.getLogs().getValue().size());
                repository.clearLogs();
                repository.torrentCommand("TORRENT-STOP 0 1", response -> {
                    pending.incrementAndGet();
                    callback.countDown();
                });
            });
            assertTrue(callback.await(10, TimeUnit.SECONDS));
            assertTrue(replacement.await(10, TimeUnit.SECONDS));
            main.runOnMainSync(() -> {
                var name = new ComponentName(context, RouterService.class);
                context.original.onServiceDisconnected(name);
                context.original.onBindingDied(name);
                context.original.onServiceConnected(name, control);
                assertEquals(Boolean.TRUE, repository.getServiceConnected().getValue());
                assertNull(repository.getSnapshot().getValue());
                assertEquals(java.util.Collections.emptyList(), repository.getLogs().getValue());
            });
            assertEquals(2, generations.get());
            assertEquals(1, submissions.get());
            assertEquals(1, pending.get());
        } finally {
            main.runOnMainSync(() -> {
                repository.getServiceConnected().removeObserver(listener);
                repository.close();
            });
        }
    }

    private static final class ReceiverContext extends ContextWrapper {
        private Intent request;

        ReceiverContext(Context base) {
            super(base);
        }

        @Override
        public Context getApplicationContext() {
            return this;
        }

        @Override
        public ComponentName startForegroundService(Intent intent) {
            return startService(intent);
        }

        @Override
        public ComponentName startService(Intent intent) {
            assertNull("receiver must request service start at most once", request);
            request = new Intent(intent);
            return intent.getComponent();
        }
    }
}
