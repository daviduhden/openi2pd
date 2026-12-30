/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 * openi2pd: manifest component and process authority regressions,
 * manual device CI.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.ComponentName;
import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.security.NetworkSecurityPolicy;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import org.junit.Test;
import org.junit.runner.RunWith;
import dev.uhden.i2pd.router.receivers.BootUpReceiver;

/*
 * Checks the installed manifest rather than only the source tree:
 * only the launcher Activity and the permission-protected tile are
 * exported, the router and SAF broker stay in their own named
 * processes, and cleartext platform traffic is disabled. The router
 * daemon is never started.
 */
@RunWith(AndroidJUnit4.class)
public final class RouterComponentAuthorityTest {
    @Test
    public void exportedComponentsAreMinimalAndProcessScoped() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        PackageManager manager = context.getPackageManager();
        String packageName = context.getPackageName();
        assertEquals("dev.uhden.i2pd", packageName);
        assertEquals("dev.uhden.i2pd.router.RouterService", RouterService.class.getName());
        assertEquals("dev.uhden.i2pd.router.I2PD_JNI", I2PD_JNI.class.getName());

        ServiceInfo router =
                manager.getServiceInfo(new ComponentName(context, RouterService.class), 0);
        assertFalse("RouterService must remain non-exported", router.exported);
        assertEquals(packageName + ":router", router.processName);
        assertEquals("RouterService must keep stopWithTask=false", 0,
                router.flags & ServiceInfo.FLAG_STOP_WITH_TASK);

        ServiceInfo broker = manager.getServiceInfo(
                new ComponentName(context, TorrentSafStorageService.class), 0);
        assertFalse("SAF broker must remain non-exported", broker.exported);
        assertEquals(packageName + ":torrent_storage", broker.processName);
        assertEquals("SAF broker must keep stopWithTask=false", 0,
                broker.flags & ServiceInfo.FLAG_STOP_WITH_TASK);

        ServiceInfo verifier =
                manager.getServiceInfo(new ComponentName(context, Su3VerifierService.class), 0);
        assertFalse("SU3 verifier must remain non-exported", verifier.exported);

        ServiceInfo irc = manager.getServiceInfo(new ComponentName(context, IrcSessionService.class),
                PackageManager.MATCH_DISABLED_COMPONENTS);
        assertFalse("IRC session must remain non-exported", irc.exported);
        assertEquals(BuildConfig.WITH_IRC, irc.enabled);
        assertEquals(packageName + ":irc_session", irc.processName);

        ServiceInfo tile =
                manager.getServiceInfo(new ComponentName(context, I2PdQSTileService.class), 0);
        assertTrue("the system needs the permission-protected tile", tile.exported);
        assertEquals("android.permission.BIND_QUICK_SETTINGS_TILE", tile.permission);
        assertEquals("the tile reads the same-process router flag", packageName + ":router",
                tile.processName);

        ActivityInfo receiver =
                manager.getReceiverInfo(new ComponentName(context, BootUpReceiver.class), 0);
        assertFalse("boot receiver must remain non-exported", receiver.exported);
        assertEquals("android.permission.RECEIVE_BOOT_COMPLETED", receiver.permission);
        assertEquals("boot receiver reads the router-owned run state", packageName + ":router",
                receiver.processName);

        ActivityInfo launcher =
                manager.getActivityInfo(new ComponentName(context, MainActivity.class), 0);
        assertTrue("launcher activity must stay exported", launcher.exported);
    }

    @Test
    public void routerForegroundTypeMatchesTheApiFloor() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ServiceInfo router = context.getPackageManager().getServiceInfo(
                new ComponentName(context, RouterService.class), 0);
        final int types = router.getForegroundServiceType();
        assertTrue("dataSync is the API 29..33 foreground type",
                (types & ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC) != 0);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            assertTrue("specialUse is required on API 34+",
                    (types & ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE) != 0);
        }
    }

    @Test
    public void cleartextPlatformTrafficStaysDisabled() {
        assertFalse(NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted());
    }
}
