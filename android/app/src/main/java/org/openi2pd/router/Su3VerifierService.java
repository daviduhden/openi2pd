/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package org.openi2pd.router;

import android.Manifest;
import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Process;

/** An isolated UID receives signed bytes and a public trust anchor only. */
public final class Su3VerifierService extends Service {
    private final Su3Protocol.Session session = new Su3Protocol.Session();
    private int ownerUid, ownerPid;
    private final ISu3Verifier.Stub endpoint = new ISu3Verifier.Stub() {
        @Override public byte[] step(long generation, int operation, int index, byte[] data) {
            synchronized (session) {
                int pid = Binder.getCallingPid();
                if (Binder.getCallingUid() != ownerUid || pid <= 0 || (ownerPid != 0 && pid != ownerPid))
                    return Su3Protocol.EMPTY;
                ownerPid = pid;
                return session.step(generation, operation, index, data, I2PD_JNI::extractSu3);
            }
        }
    };

    @Override public IBinder onBind(Intent intent) {
        try {
            ownerUid = getApplicationInfo().uid;
            if (ownerUid <= 0 || ownerUid == Process.myUid()
                    || checkSelfPermission(Manifest.permission.INTERNET) != PackageManager.PERMISSION_DENIED)
                return null;
            I2PD_JNI.loadLibraries();
            return I2PD_JNI.initializeSu3Verifier() ? endpoint : null;
        } catch (RuntimeException | LinkageError failure) {
            return null;
        }
    }

    @Override public void onDestroy() {
        synchronized (session) {
            session.retire();
        }
        super.onDestroy();
    }
}
