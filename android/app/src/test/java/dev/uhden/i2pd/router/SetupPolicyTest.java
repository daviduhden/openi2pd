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
}
