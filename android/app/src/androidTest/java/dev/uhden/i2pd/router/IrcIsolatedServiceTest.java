/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import java.nio.charset.StandardCharsets;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.Test;
import org.junit.runner.RunWith;

/** Exercise the installed AIDL and JNI boundary with no network or router. */
@RunWith(AndroidJUnit4.class)
public final class IrcIsolatedServiceTest {
    private static byte[] bytes(String value) {
        return value.getBytes(StandardCharsets.UTF_8);
    }

    private static final class Link implements ServiceConnection {
        final CountDownLatch bound = new CountDownLatch(1);
        final AtomicReference<IIrcSession> service = new AtomicReference<>();

        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            service.set(IIrcSession.Stub.asInterface(binder));
            bound.countDown();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            service.set(null);
            bound.countDown();
        }

        @Override
        public void onNullBinding(ComponentName name) {
            bound.countDown();
        }
    }

    private static boolean begin(IIrcSession worker, int version, long generation)
            throws Exception {
        return worker.begin(version, generation, bytes("chat.test.i2p"), 6669, bytes("Client"),
                bytes("#room"), false);
    }

    private static byte[] exchange(IIrcSession worker, long generation, long sequence, int written,
            String wire) throws Exception {
        return worker.exchange(1, generation, sequence, written, bytes(wire),
                0, IrcWire.EMPTY, IrcWire.EMPTY, true);
    }

    private static int check(IIrcSession worker, long generation, long sequence, int written,
            String input, String expected) throws Exception {
        var reply = IrcWire.decode(exchange(worker, generation, sequence, written, input),
                sequence, false, true);
        assertArrayEquals(bytes(expected), reply.output());
        assertEquals("Client", reply.view().nick());
        assertFalse(reply.view().allowPlain());
        return reply.output().length;
    }

    private static void refused(IIrcSession worker, long generation, long sequence, long selection,
            String incoming, String command) throws Exception {
        var reply = IrcWire.decode(worker.exchange(1, generation, sequence, 0, bytes(incoming),
                selection, bytes("#room"), bytes(command), true), sequence, false, true);
        assertTrue(reply.view().refused());
        assertEquals(0, reply.output().length);
    }

    @Test
    public void oneIsolatedSessionPerBindingAndNoReplay() throws Exception {
        if (!BuildConfig.WITH_IRC)
            return;
        Context context = ApplicationProvider.getApplicationContext();
        for (long generation = 10; generation <= 12; generation++) {
            var link = new Link();
            try {
                assertTrue(context.bindIsolatedService(new Intent(context, IrcSessionService.class),
                        Context.BIND_AUTO_CREATE, "ircTest" + generation, context.getMainExecutor(), link));
                assertTrue(link.bound.await(15, TimeUnit.SECONDS));
                var worker = link.service.get();
                assertNotNull(worker);
                assertNull(worker.asBinder().queryLocalInterface(
                        "dev.uhden.i2pd.router.IIrcSession"));
                assertFalse(begin(worker, 2, generation));
                assertTrue(begin(worker, 1, generation));
                assertFalse(begin(worker, 1, generation + 1));
                assertNull(exchange(worker, generation + 1, 1, 0, ""));
                int sent = check(worker, generation, 1, 0, "", "CAP LS 302\r\n");
                if (generation == 12) {
                    assertNull(exchange(worker, generation, 2, sent - 1, ""));
                    assertNull(exchange(worker, generation, 2, sent, ""));
                    continue;
                }
                sent = check(worker, generation, 2, sent, "", "NICK Client\r\n");
                sent = check(worker, generation, 3, sent, "", "USER guest 0 * :guest\r\n");
                sent = check(worker, generation, 4, sent, ":srv 001 Client :hi\r", "");
                sent = check(worker, generation, 5, sent, "\n", "JOIN #room\r\n");
                if (generation == 10) {
                    var joined = IrcWire.decode(exchange(worker, generation, 6, sent,
                            ":Client JOIN :#room\r\n"), 6, false, true);
                    assertEquals(0, joined.output().length);
                    assertEquals("#room", joined.view().target());
                    long selection = joined.view().selection();
                    refused(worker, generation, 7, selection, "", "/msg Bob test");
                    refused(worker, generation, 8, selection, ":Op KICK #room ", "first");
                    refused(worker, generation, 9, selection, "Client :bye\r\n", "second");
                    refused(worker, generation, 10, selection, "", "third");
                    assertNull(exchange(worker, generation, 10, 0, ""));
                    assertNull(exchange(worker, generation, 11, 0, ""));
                } else {
                    worker.finish(1, generation);
                    assertNull(exchange(worker, generation, 6, sent, ""));
                }
                assertFalse(begin(worker, 1, generation));
            } finally {
                context.unbindService(link);
            }
        }
    }
}
