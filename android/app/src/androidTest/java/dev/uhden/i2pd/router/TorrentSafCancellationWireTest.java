/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details. openi2pd: out-of-band SAF cancellation IPC
 * regressions for manual device CI.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.*;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import org.junit.Test;
import org.junit.runner.RunWith;

@RunWith(AndroidJUnit4.class)
public final class TorrentSafCancellationWireTest {
    @Test
    public void cancellationNeverWaitsForReplyParcel() throws Exception {
        final long[] received = new long[1];
        final long[] retired = new long[1];
        final int[] calls = new int[1];
        Binder endpoint = new Binder() {
            @Override
            protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
                data.enforceInterface("dev.uhden.i2pd.router.ITorrentSafControl");
                assertEquals(IBinder.FLAG_ONEWAY, flags & IBinder.FLAG_ONEWAY);
                assertNull(reply);
                if (calls[0] == 0)
                    received[0] = data.readLong();
                else
                    retired[0] = data.readLong();
                calls[0]++;
                return true;
            }
        };
        // An un-attached Binder deliberately forces the generated
        // remote proxy path.
        ITorrentSafControl proxy = ITorrentSafControl.Stub.asInterface(endpoint);
        proxy.cancel(74231L);
        proxy.retire(9L);
        assertEquals(74231L, received[0]);
        assertEquals(9L, retired[0]);
        assertEquals(2, calls[0]);
    }
}
