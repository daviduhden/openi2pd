/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;

import org.junit.Test;

public final class ReseedOutcomeTest {
    @Test
    public void onlyExplicitNativeStatesConfirmAdmission() {
        assertEquals(R.string.runtime_admin_reseed_started,
                RuntimeAdminFragment.reseedOutcomeLabel("started"));
        assertEquals(R.string.runtime_admin_reseed_running,
                RuntimeAdminFragment.reseedOutcomeLabel("already-running"));
        assertEquals(R.string.runtime_admin_reseed_disabled,
                RuntimeAdminFragment.reseedOutcomeLabel("disabled"));
        assertEquals(R.string.runtime_admin_control_busy,
                RuntimeAdminFragment.reseedOutcomeLabel("busy"));
        assertEquals(R.string.runtime_admin_control_queued,
                RuntimeAdminFragment.reseedOutcomeLabel("accepted"));
        assertEquals(R.string.runtime_admin_reseed_failed,
                RuntimeAdminFragment.reseedOutcomeLabel("invalid"));
        for (String token : new String[] {null, "", "failed", "unavailable", "unknown", "started "})
            assertEquals(R.string.admin_unknown, RuntimeAdminFragment.reseedOutcomeLabel(token));
    }
}
