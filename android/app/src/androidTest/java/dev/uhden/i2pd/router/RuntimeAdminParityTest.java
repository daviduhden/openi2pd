/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RuntimeAdminParityTest.
 *
 * Instrumentation checks for the bounded runtime router-admin parity
 * surface: the log-level preference values must equal the exact closed
 * set accepted by the native logger, and unknown values must be
 * rejected before any native call. No daemon is started and no socket
 * or network is used.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import java.util.Arrays;

import org.junit.Test;
import org.junit.runner.RunWith;

/*
 * Static-consistency regressions for reseed and runtime log-level
 * parity.
 *
 * <p>The preference array is the UI source of the level values; the
 * native setter accepts only the same closed set. This test pins the
 * two together so a future list edit cannot silently make a value
 * unappliable at runtime. It is prepared for the manual Android CI job
 * and is not run locally.</p>
 */
@RunWith(AndroidJUnit4.class)
public final class RuntimeAdminParityTest {
    @Test
    public void publicAddressCodeRoundTrip() throws Exception {
        String hash = "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrsa";
        var entry = new RuntimeAdminPolicy.Entry("site", "http", true, "", hash, "", true);
        var image = RuntimeAdminFragment.addressCode(entry);
        int width = image.getWidth();
        int height = image.getHeight();
        var pixels = new int[width * height];
        image.getPixels(pixels, 0, width, 0, 0, width, height);
        var source = new com.google.zxing.RGBLuminanceSource(width, height, pixels);
        var input = new com.google.zxing.BinaryBitmap(
                new com.google.zxing.common.HybridBinarizer(source));
        assertEquals(hash + ".b32.i2p",
                new com.google.zxing.qrcode.QRCodeReader()
                        .decode(input,
                                java.util.Collections.singletonMap(
                                        com.google.zxing.DecodeHintType.PURE_BARCODE, Boolean.TRUE))
                        .getText());
        assertTrue(RuntimeAdminFragment.addressCode(new RuntimeAdminPolicy.Entry(
                           "client", "client", true, "", hash, "", true))
                == null);
        assertTrue(RuntimeAdminFragment.addressCode(new RuntimeAdminPolicy.Entry(
                           "site", "server", true, "", hash.substring(0, 51) + "b", "", true))
                == null);
        assertTrue(RuntimeAdminFragment.addressCode(new RuntimeAdminPolicy.Entry(
                           "site", "server", true, "", "https://example.invalid", "", true))
                == null);
    }

    @Test
    public void identityQrCarriesLocalizedAccessibleDescription() {
        Context context = ApplicationProvider.getApplicationContext();
        String address = "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrsa.b32.i2p";
        String[] description = new String[1];
        int[] important = new int[1];
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            var image = new android.widget.ImageView(context);
            RuntimeAdminFragment.applyQrAccessibility(image, address);
            description[0] = String.valueOf(image.getContentDescription());
            important[0] = image.getImportantForAccessibility();
        });
        assertEquals(context.getString(R.string.identity_qr_accessibility, address),
                description[0]);
        assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_YES, important[0]);
    }

    @Test
    public void identiconCanvasIsDeterministic() {
        String identity = repeat('a', 52);
        StringBuilder payload = new StringBuilder();
        payload.append("icon.subject=service\nicon.identity=")
                .append(identity)
                .append("\nicon.size=128\nicon.foreground=123456\n")
                .append("icon.background=ffffff\nicon.stroke=1\n")
                .append("icon.strokecolor=edcba9\n");
        for (int i = 0; i < 9; ++i)
            payload.append("icon.patch.").append(i).append("=1,2,1,1,3,0:4,4:0,0:0\n");
        var icon = RuntimeAdminPolicy.identityIcon(payload.toString());
        assertTrue(icon != null);
        Context context = ApplicationProvider.getApplicationContext();
        Bitmap[] rendered = new Bitmap[1];
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            var view = new IdenticonView(context);
            view.setIcon(icon);
            int spec = View.MeasureSpec.makeMeasureSpec(240, View.MeasureSpec.AT_MOST);
            view.measure(spec, spec);
            view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
            assertTrue(view.getMeasuredWidth() > 0);
            Bitmap first = Bitmap.createBitmap(
                    view.getMeasuredWidth(), view.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
            view.draw(new Canvas(first));
            Bitmap second = Bitmap.createBitmap(
                    view.getMeasuredWidth(), view.getMeasuredHeight(), Bitmap.Config.ARGB_8888);
            view.draw(new Canvas(second));
            assertTrue(first.sameAs(second));
            rendered[0] = first;
        });
        assertTrue(rendered[0] != null);
    }

    @Test
    public void preferenceValuesAreRuntimeLogLevels() {
        Context context = ApplicationProvider.getApplicationContext();
        String[] values = context.getResources().getStringArray(R.array.pref_loglevel_values);
        assertTrue("no log level values", values.length > 0);
        for (String value : values) {
            assertTrue("preference value is not a runtime log level: " + value,
                    DaemonWrapper.isRuntimeLogLevel(value));
        }
    }

    @Test
    public void runtimeLogLevelSetIsClosedAndExact() {
        for (String level : new String[] {"none", "critical", "error", "warn", "info", "debug"}) {
            assertTrue(level, DaemonWrapper.isRuntimeLogLevel(level));
        }
        for (String level : new String[] {
                     "", " ", "INFO", "Warning", "warn ", " verbose", "critical2", "off"}) {
            assertFalse(level, DaemonWrapper.isRuntimeLogLevel(level));
        }
        assertFalse(DaemonWrapper.isRuntimeLogLevel(null));
    }

    @Test
    public void stoppedRouterRejectsRuntimeAdminCalls() {
        // No test in this suite starts the daemon; skip instead of
        // failing if a future test leaves one running in the shared
        // instrumentation process.
        org.junit.Assume.assumeFalse("router already running", RouterService.isRouterRunning());
        // The library is loaded here only to prove the JNI entry points
        // fail closed while no daemon is running; nothing is
        // initialised or started. Router-only entry points still require
        // the router process role before they read state or return a
        // stopped-state result.
        I2PD_JNI.loadLibraries();
        I2PD_JNI.claimRouterProcessRole();
        assertEquals("unavailable", I2PD_JNI.requestReseed());
        assertEquals("unavailable", I2PD_JNI.setTransit(true));
        assertEquals("unavailable", I2PD_JNI.setBandwidth("K"));
        assertEquals("unavailable", I2PD_JNI.setShareRatio(0));
        assertEquals("", I2PD_JNI.getReseedStatus());
        assertEquals("", I2PD_JNI.getTunnelServices());
        assertEquals("unavailable", I2PD_JNI.startTunnel("unused"));
        assertEquals("unavailable", I2PD_JNI.stopTunnel("unused"));
        assertEquals("unavailable", I2PD_JNI.addAddressWithResult("unused.i2p", "AAAA", false));
        assertEquals("", I2PD_JNI.getSubscriptions());
        assertEquals("unavailable", I2PD_JNI.addSubscription("http://unused.i2p/hosts.txt"));
        assertEquals("unavailable", I2PD_JNI.removeSubscription("http://unused.i2p/hosts.txt"));
        assertEquals(
                "unavailable", I2PD_JNI.banRouter("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
        assertEquals("unavailable",
                I2PD_JNI.unbanRouter("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
        // Even a valid level is rejected: the daemon, not the name, is
        // missing.
        assertFalse(I2PD_JNI.setRuntimeLogLevel("debug"));
        assertFalse(I2PD_JNI.setRuntimeLogLevel("verbose"));
    }

    @Test
    public void oversizedArgumentsAreRejectedBeforeAnyNativeWork() {
        // Direct JNI callers must reach the native length guards even
        // when no daemon is available to process valid arguments.
        org.junit.Assume.assumeFalse("router already running", RouterService.isRouterRunning());
        I2PD_JNI.loadLibraries();
        I2PD_JNI.claimRouterProcessRole();
        // A supplementary character uses two UTF-16 units and four
        // UTF-8 bytes. This input fits the cap exactly and needs heap
        // storage in the native converter.
        String tunnelAtLimit = repeat('a', 62) + "\uD83D\uDE00";
        assertEquals("unavailable", I2PD_JNI.startTunnel(tunnelAtLimit));
        assertEquals("invalid", I2PD_JNI.startTunnel(tunnelAtLimit + "a"));
        assertEquals("invalid", I2PD_JNI.stopTunnel(tunnelAtLimit + "a"));
        assertEquals("invalid", I2PD_JNI.stopTunnel("a\0b"));
        assertEquals("invalid", I2PD_JNI.stopTunnel("a\uD83D"));
        assertEquals("invalid", I2PD_JNI.banRouter(repeat('A', 45)));
        assertEquals("invalid", I2PD_JNI.addSubscription(repeat('a', 513)));
        assertEquals("invalid", I2PD_JNI.addAddressWithResult("n.i2p", repeat('A', 1025), false));
        assertEquals("invalid", I2PD_JNI.setBandwidth("KL"));
        assertEquals("invalid", I2PD_JNI.setBandwidth("k"));
        assertEquals("invalid", I2PD_JNI.setShareRatio(-1));
        assertEquals("invalid", I2PD_JNI.setShareRatio(101));
    }

    private static String repeat(char value, int count) {
        char[] units = new char[count];
        Arrays.fill(units, value);
        return new String(units);
    }

    @Test
    public void bandwidthPickerMatchesNativeClosedSet() {
        Context context = ApplicationProvider.getApplicationContext();
        String[] options =
                context.getResources().getStringArray(R.array.runtime_admin_bandwidth_options);
        String[] classes = {"K", "L", "M", "N", "O", "P", "X"};
        assertEquals(classes.length, options.length);
        for (String value : classes) {
            assertTrue(value, RuntimeAdminPolicy.isValidBandwidthClass(value));
        }
    }
}
