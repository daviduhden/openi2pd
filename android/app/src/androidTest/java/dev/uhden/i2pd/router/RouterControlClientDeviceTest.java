/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlClientDeviceTest.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import android.net.Uri;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Device-only lifecycle checks for the client request table. A fake
 * local endpoint fails a submitted request without crossing a real
 * service process; the test observes that every pending request gets
 * its typed fallback once and that a later request is not replayed.
 */
@RunWith(AndroidJUnit4.class)
public final class RouterControlClientDeviceTest {
    @Test
    public void binderFailureFailsPendingOnceAndFencesLaterRequests() throws Exception {
        var main = InstrumentationRegistry.getInstrumentation();
        var disconnected = new CountDownLatch(1);
        var completed = new CountDownLatch(1);
        var secondDone = new CountDownLatch(1);
        var results = new AtomicInteger();
        var submits = new AtomicInteger();
        var secondResult = new AtomicReference<String>();
        var clientRef = new AtomicReference<RouterControlClient>();
        var control = new IRouterControl.Stub() {
            @Override
            public long open(int version, IRouterObserver observer) {
                return 7;
            }

            @Override
            public boolean submit(
                    long session, long request, int op, int number, int flags, String[] args) {
                submits.incrementAndGet();
                throw new IllegalStateException("endpoint died");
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
        try {
            main.runOnMainSync(() -> {
                var client = new RouterControlClient(control, disconnected::countDown);
                clientRef.set(client);
                client.open(
                        () -> client.importLease(Uri.parse("content://provider/lease"), outcome -> {
                            if ("failed".equals(outcome))
                                results.incrementAndGet();
                            completed.countDown();
                        }));
            });
            assertTrue(disconnected.await(5, TimeUnit.SECONDS));
            assertTrue(completed.await(5, TimeUnit.SECONDS));
            assertEquals(1, results.get());
            assertEquals(1, submits.get());
            main.runOnMainSync(() -> clientRef.get().requestReseed(outcome -> {
                secondResult.set(outcome);
                secondDone.countDown();
            }));
            assertTrue(secondDone.await(5, TimeUnit.SECONDS));
            assertEquals("unavailable", secondResult.get());
            assertEquals(1, submits.get());
        } finally {
            RouterControlClient client = clientRef.get();
            if (client != null)
                main.runOnMainSync(client::close);
        }
    }
}
