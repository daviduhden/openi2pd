/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterConfigStoreTest.
 *
 * Pure-JVM tests for the static INI key and value validation used by
 * the settings editor, covering accepted daemon spellings and rejected
 * injection or boundary values. The Android Context is never
 * constructed or called.
 *
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

/*
 * Pure-JVM tests for INI value validation. The Android Context is never
 * constructed or called, so these run without an emulator.
 */
public class RouterConfigStoreTest {
    @Test
    public void acceptsValuesTheDaemonCanParse() {
        assertTrue(RouterConfigStore.isSafeValue("true"));
        assertTrue(RouterConfigStore.isSafeValue("127.0.0.1"));
        assertTrue(RouterConfigStore.isSafeValue("[2001:db8::1]"));
        assertTrue(RouterConfigStore.isSafeValue("3000"));
        assertTrue(RouterConfigStore.isSafeValue("L"));
        assertTrue(RouterConfigStore.isSafeValue("I2Pd"));
    }

    @Test
    public void rejectsIniInjectionAndUnboundedValues() {
        assertFalse(RouterConfigStore.isSafeValue(null));
        assertFalse(RouterConfigStore.isSafeValue(""));
        assertFalse(RouterConfigStore.isSafeValue(" value"));
        assertFalse(RouterConfigStore.isSafeValue("value "));
        assertFalse(RouterConfigStore.isSafeValue("a=b"));
        assertFalse(RouterConfigStore.isSafeValue("a#b"));
        assertFalse(RouterConfigStore.isSafeValue("a;b"));
        assertFalse(RouterConfigStore.isSafeValue("a\nb"));
        assertFalse(RouterConfigStore.isSafeValue("a\rb"));
        assertFalse(RouterConfigStore.isSafeValue("a\tb"));
        assertFalse(RouterConfigStore.isSafeValue("x".repeat(513)));
    }

    @Test
    public void acceptsTheMaximumBoundedValueLength() {
        assertTrue(RouterConfigStore.isSafeValue("x".repeat(512)));
    }

    @Test
    public void normalizesListeningPortAutoAndZeroRoundTrip() {
        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage("auto"));
        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage("AUTO"));
        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage("0"));
        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage("0000"));
        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage("000000"));
        assertEquals("4444", RouterConfigStore.normalizeRouterPortForStorage("04444"));
        assertEquals("4444", RouterConfigStore.normalizeRouterPortForStorage("00004444"));
        assertEquals("000065536", RouterConfigStore.normalizeRouterPortForStorage("000065536"));
        assertEquals("65535", RouterConfigStore.normalizeRouterPortForStorage("65535"));
        assertEquals("", RouterConfigStore.normalizeRouterPortForStorage(null));

        assertTrue(RouterConfigStore.isValidPort("0"));
        assertTrue(RouterConfigStore.isValidPort("000000"));
        assertTrue(RouterConfigStore.isValidPort("00004444"));
        assertTrue(RouterConfigStore.isValidPort("65535"));
        assertFalse(RouterConfigStore.isValidPort("000065536"));
        assertFalse(RouterConfigStore.isValidPort("65536"));
        assertFalse(RouterConfigStore.isValidPort("auto"));
        assertFalse(RouterConfigStore.isValidPort("-1"));
        assertFalse(RouterConfigStore.isValidPort(""));
        assertFalse(RouterConfigStore.isValidPort(null));

        assertEquals("auto", RouterConfigStore.displayRouterPort("0"));
        assertEquals("auto", RouterConfigStore.displayRouterPort("0000"));
        assertEquals("auto", RouterConfigStore.displayRouterPort("000000"));
        assertEquals("auto", RouterConfigStore.displayRouterPort(null));
        assertEquals("auto", RouterConfigStore.displayRouterPort(""));
        assertEquals("auto", RouterConfigStore.displayRouterPort("auto"));
        assertEquals("auto", RouterConfigStore.displayRouterPort("AUTO"));
        assertEquals("4444", RouterConfigStore.displayRouterPort("4444"));
        assertEquals("4444", RouterConfigStore.displayRouterPort("00004444"));

        assertEquals("0", RouterConfigStore.normalizeRouterPortForStorage(
                RouterConfigStore.displayRouterPort("0")));
        assertEquals("auto", RouterConfigStore.displayRouterPort(
                RouterConfigStore.normalizeRouterPortForStorage("auto")));
        assertEquals("auto", RouterConfigStore.displayRouterPort(
                RouterConfigStore.normalizeRouterPortForStorage(
                        RouterConfigStore.displayRouterPort("0"))));
        assertEquals("4444", RouterConfigStore.displayRouterPort(
                RouterConfigStore.normalizeRouterPortForStorage("4444")));
        assertTrue(RouterConfigStore.isSafeValue(
                RouterConfigStore.normalizeRouterPortForStorage("auto")));
    }

    @Test
    public void parsesTheIniBooleanSpellings() {
        assertTrue(RouterConfigStore.parseBoolean("1", false));
        assertTrue(RouterConfigStore.parseBoolean(" true ", false));
        assertTrue(RouterConfigStore.parseBoolean("YES", false));
        assertTrue(RouterConfigStore.parseBoolean("on", false));
        assertFalse(RouterConfigStore.parseBoolean("0", true));
        assertFalse(RouterConfigStore.parseBoolean("False", true));
        assertFalse(RouterConfigStore.parseBoolean("no", true));
        assertFalse(RouterConfigStore.parseBoolean("off", true));
        assertTrue(RouterConfigStore.parseBoolean(null, true));
        assertFalse(RouterConfigStore.parseBoolean(null, false));
        assertTrue(RouterConfigStore.parseBoolean("garbage", true));
        assertFalse(RouterConfigStore.parseBoolean("garbage", false));
    }
}
