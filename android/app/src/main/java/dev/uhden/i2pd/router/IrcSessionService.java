/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import android.Manifest;
import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Process;

import java.util.Arrays;

/**
 * Owns one transient IRC session with an isolated UID. The foreground
 * client retains the already authorized transport. The router is never
 * loaded here. A disconnect or a malformed exchange retires the session.
 */
public final class IrcSessionService extends Service {
    private final Object lock = new Object();
    private int ownerUid, ownerPid;
    private long active;
    private boolean retired;

    private boolean authorized(int protocol) {
        return !retired && ownerUid > 0 && Binder.getCallingUid() == ownerUid
                && Binder.getCallingPid() > 0 && (ownerPid == 0 || Binder.getCallingPid() == ownerPid)
                && protocol == IrcWire.PROTOCOL;
    }

    private void retire() {
        retired = true;
        if (active != 0) {
            IrcNative.finish(active);
            active = 0;
        }
    }

    private final IIrcSession.Stub endpoint = new IIrcSession.Stub() {
        @Override
        public boolean begin(int protocol, long generation, byte[] destination, int port,
                byte[] nickname, byte[] channel, boolean allowPlain) {
            synchronized (lock) {
                if (!authorized(protocol) || generation <= 0 || active != 0)
                    return false;
                ownerPid = Binder.getCallingPid();
                if (destination == null || destination.length > 67 || nickname == null
                        || nickname.length > 32 || channel == null || channel.length > 50
                        || !IrcNative.begin(generation, destination, port, nickname, channel,
                                allowPlain)) {
                    retire();
                    return false;
                }
                active = generation;
                return true;
            }
        }

        @Override
        public byte[] exchange(int protocol, long generation, long sequence, int written,
                byte[] incoming, long selection, byte[] target, byte[] command, boolean snapshot) {
            try {
                synchronized (lock) {
                    if (!authorized(protocol) || active == 0 || generation != active)
                        return null;
                    if (incoming == null || incoming.length > IrcWire.READ || target == null
                            || target.length > 50 || command == null || command.length > IrcWire.LINE
                            || written < 0 || written > IrcWire.LINE + 2 || sequence <= 0
                            || selection < 0) {
                        retire();
                        return null;
                    }
                    var reply = IrcNative.exchange(generation, sequence, written, incoming,
                            selection, target, command, snapshot);
                    if (reply == null || reply.length > IrcWire.REPLY) {
                        retire();
                        return null;
                    }
                    return reply;
                }
            } finally {
                if (incoming != null)
                    Arrays.fill(incoming, (byte) 0);
                if (command != null)
                    Arrays.fill(command, (byte) 0);
            }
        }

        @Override
        public void finish(int protocol, long generation) {
            synchronized (lock) {
                if (authorized(protocol) && generation == active)
                    retire();
            }
        }
    };

    /** Refuse an ordinary application process or a process with Internet permission. */
    @Override
    public IBinder onBind(Intent intent) {
        synchronized (lock) {
            int uid = getApplicationInfo().uid;
            if (!BuildConfig.WITH_IRC || retired || uid <= 0 || uid == Process.myUid()
                    || checkSelfPermission(Manifest.permission.INTERNET)
                            != PackageManager.PERMISSION_DENIED)
                return null;
            try {
                IrcNative.load();
                ownerUid = uid;
                return endpoint;
            } catch (RuntimeException | LinkageError unavailable) {
                retired = true;
                return null;
            }
        }
    }

    @Override
    public boolean onUnbind(Intent intent) {
        synchronized (lock) {
            retire();
        }
        return super.onUnbind(intent);
    }

    @Override
    public void onDestroy() {
        synchronized (lock) {
            retire();
        }
        super.onDestroy();
    }
}
