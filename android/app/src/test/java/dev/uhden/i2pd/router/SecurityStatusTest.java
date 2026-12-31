/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SecurityStatusTest.
 *
 * Pure-JVM classification checks for the read-only About security
 * surface. No Android Context, JNI call or device is involved.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;

import org.junit.Test;

public final class SecurityStatusTest {
    private static SecurityStatus.Snapshot snapshot(boolean debuggable, boolean backupExcluded,
            boolean cleartextBlocked, boolean exportedMinimal, boolean processIsolationVerified,
            boolean ircIncluded, boolean captureProtected) {
        return new SecurityStatus.Snapshot(debuggable, backupExcluded, cleartextBlocked,
                exportedMinimal, processIsolationVerified, ircIncluded, captureProtected);
    }

    @Test
    public void hardenedReportSelectsOnlySafeLabels() {
        var report = SecurityStatus.evaluate(
                snapshot(false, true, true, true, true, true, true));
        assertEquals(R.string.about_security_build_release, report.build());
        assertEquals(R.string.about_security_backup_excluded, report.backup());
        assertEquals(R.string.about_security_cleartext_blocked, report.cleartext());
        assertEquals(R.string.about_security_exports_ok, report.exports());
        assertEquals(R.string.about_security_processes_ok, report.processes());
        assertEquals(R.string.about_security_capture_on, report.capture());
        assertEquals(R.string.about_security_credentials, report.credentials());
        assertEquals(7, report.resourceIds().length);
    }

    @Test
    public void optionalIrcUsesTheShorterProcessLine() {
        var report = SecurityStatus.evaluate(
                snapshot(false, true, true, true, true, false, false));
        assertEquals(R.string.about_security_processes_no_irc, report.processes());
        assertEquals(R.string.about_security_capture_off, report.capture());
    }

    @Test
    public void eachFailedControlReportsAWarningWithoutPrivateData() {
        var report = SecurityStatus.evaluate(
                snapshot(true, false, false, false, false, true, false));
        assertEquals(R.string.about_security_build_debug, report.build());
        assertEquals(R.string.about_security_backup_allowed, report.backup());
        assertEquals(R.string.about_security_cleartext_allowed, report.cleartext());
        assertEquals(R.string.about_security_exports_unexpected, report.exports());
        assertEquals(R.string.about_security_processes_unexpected, report.processes());
        assertEquals(R.string.about_security_capture_off, report.capture());
        assertEquals(R.string.about_security_credentials, report.credentials());
    }

    @Test
    public void nullSnapshotIsRejected() {
        assertThrows(NullPointerException.class, () -> SecurityStatus.evaluate(null));
    }
}
