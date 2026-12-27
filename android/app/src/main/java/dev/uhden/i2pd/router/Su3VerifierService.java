/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package dev.uhden.i2pd.router;

import android.Manifest;
import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Process;

/**
 * An isolated UID receives signed bytes and a public trust anchor only.
 *
 * <p>The manifest runs this service in an isolated process. Binding is
 * refused unless the process UID differs from the application UID and
 * lacks {@code INTERNET}, so a misconfigured build cannot expose SU3
 * verification to a network-capable router process. The first caller
 * PID is pinned for the service instance; every step is serialized on
 * the session monitor, failed steps retire it, and unbind/destroy
 * clears the remaining payload state.</p>
 */
public final class Su3VerifierService extends Service {
    private final Su3Protocol.Session session = new Su3Protocol.Session();
    private int ownerUid, ownerPid;
    private final ISu3Verifier.Stub endpoint = new ISu3Verifier.Stub() {
        @Override
        public byte[] step(long generation, int operation, int index, byte[] data) {
            synchronized (session) {
                int uid = Binder.getCallingUid();
                int pid = Binder.getCallingPid();
                if (ownerUid <= 0 || uid != ownerUid || pid <= 0
                        || (ownerPid != 0 && pid != ownerPid))
                    return Su3Protocol.EMPTY;
                ownerPid = pid;
                return session.step(generation, operation, index, data, I2PD_JNI::extractSu3);
            }
        }
    };

    /*
     * Bind only from the distinct isolated UID, load native crypto and
     * claim the verifier role. Any failure disables the endpoint rather
     * than exposing a partially initialized verifier.
     */
    @Override
    public IBinder onBind(Intent intent) {
        try {
            int appUid = getApplicationInfo().uid;
            if (appUid <= 0 || appUid == Process.myUid()
                    || checkSelfPermission(Manifest.permission.INTERNET)
                            != PackageManager.PERMISSION_DENIED)
                return null;
            I2PD_JNI.loadLibraries();
            if (!I2PD_JNI.initializeSu3Verifier())
                return null;
            synchronized (session) {
                if (ownerUid != 0 && ownerUid != appUid)
                    return null;
                ownerUid = appUid;
            }
            return endpoint;
        } catch (RuntimeException | LinkageError failure) {
            return null;
        }
    }

    /* Drop the pending session state as soon as the last client unbinds. */
    @Override
    public boolean onUnbind(Intent intent) {
        synchronized (session) {
            session.retire();
        }
        return super.onUnbind(intent);
    }

    /* Drop the pending session state before the process goes idle. */
    @Override
    public void onDestroy() {
        synchronized (session) {
            session.retire();
        }
        super.onDestroy();
    }
}
