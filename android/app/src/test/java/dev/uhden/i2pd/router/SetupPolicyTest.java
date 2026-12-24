/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SetupPolicyTest.
 *
 * Pure-JVM regression for the fresh-install first-run setup predicate.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.Test;

public final class SetupPolicyTest {
    @Test
    public void freshInstallShowsSetupUntilTheCurrentVersionCompletes() {
        assertTrue(SetupPolicy.shouldShow(0, false));
        assertFalse(SetupPolicy.shouldShow(SetupPolicy.CURRENT_SETUP_VERSION, false));
        assertFalse(SetupPolicy.shouldShow(SetupPolicy.CURRENT_SETUP_VERSION + 1, false));
    }

    @Test
    public void existingInstallKeepsTheDashboardFlow() {
        assertFalse(SetupPolicy.shouldShow(0, true));
        assertFalse(SetupPolicy.shouldShow(SetupPolicy.CURRENT_SETUP_VERSION, true));
    }

    @Test
    public void aNegativeOrCorruptMarkerIsRefused() {
        assertTrue(SetupPolicy.shouldShow(-1, false));
        assertFalse(SetupPolicy.shouldShow(-1, true));
    }

    @Test
    public void onlyAnExplicitNoRunReplyAllowsSetup() {
        assertFalse(SetupPolicy.existingRunState("0"));
        assertTrue(SetupPolicy.existingRunState("1"));
        // Missing, empty or malformed answers keep upgrades on the
        // dashboard instead of interrupting them with the wizard.
        assertTrue(SetupPolicy.existingRunState(null));
        assertTrue(SetupPolicy.existingRunState(""));
        assertTrue(SetupPolicy.existingRunState("unknown"));
    }

    @Test
    public void uiNeverReadsOrWritesTheRouterProcessStateFile() throws Exception {
        String policy = Files.readString(moduleSource("SetupPolicy.java"));
        assertFalse(policy.contains("\"router_state\""));
        assertFalse(policy.contains("RUN_STATE_PREFERENCES"));
        assertTrue(policy.contains("router_presentation"));
        String activity = Files.readString(moduleSource("MainActivity.java"));
        assertFalse(activity.contains("\"router_state\""));
    }

    private static Path moduleSource(String name) {
        Path direct = Path.of("src/main/java/dev/uhden/i2pd/router", name);
        if (Files.exists(direct))
            return direct;
        Path nested = Path.of("android/app/src/main/java/dev/uhden/i2pd/router", name);
        if (Files.exists(nested))
            return nested;
        throw new AssertionError("Missing Android source " + name);
    }
}
