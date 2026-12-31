/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: SecurityStatus.
 *
 * Pure classification of the installed Android security controls for the
 * read-only About screen and host JVM tests.
 */
package dev.uhden.i2pd.router;

import java.util.Objects;

/**
 * Maps observed security controls to localized status lines.
 *
 * <p>The snapshot contains only non-secret booleans derived from the
 * installed manifest, the platform network policy and the presentation
 * capture preference. It carries no paths, identities, addresses,
 * document grants or credentials. This class has no Android imports so
 * JVM tests can pin every warning and success classification.</p>
 */
final class SecurityStatus {
    private SecurityStatus() {
        // Static classification helpers.
    }

    /**
     * Effective controls observed from the running application.
     *
     * @param debuggable whether the installed build is debuggable
     * @param backupExcluded whether Android backup is disabled
     * @param cleartextBlocked whether platform cleartext traffic is denied
     * @param exportedMinimal whether exported components are only the
     *                        launcher and permission-guarded entries
     * @param processIsolationVerified whether router, SAF broker and
     *                                 isolated helper declarations match
     * @param ircIncluded whether the isolated IRC helper is built in
     * @param captureProtected whether the capture-protection preference is on
     */
    record Snapshot(boolean debuggable, boolean backupExcluded, boolean cleartextBlocked,
            boolean exportedMinimal, boolean processIsolationVerified, boolean ircIncluded,
            boolean captureProtected) {}

    /**
     * Resource identifiers for one complete status report.
     *
     * @param build build hardening line
     * @param backup backup and device-transfer line
     * @param cleartext platform network line
     * @param exports exported-component line
     * @param processes process-isolation line
     * @param capture screen-capture line
     * @param credentials credential-storage line
     */
    record Report(int build, int backup, int cleartext, int exports, int processes, int capture,
            int credentials) {
        int[] resourceIds() {
            return new int[] {build, backup, cleartext, exports, processes, capture, credentials};
        }
    }

    /** Classify one observed snapshot without touching Android APIs. */
    static Report evaluate(Snapshot snapshot) {
        Objects.requireNonNull(snapshot, "snapshot");
        return new Report(
                snapshot.debuggable() ? R.string.about_security_build_debug
                                      : R.string.about_security_build_release,
                snapshot.backupExcluded() ? R.string.about_security_backup_excluded
                                          : R.string.about_security_backup_allowed,
                snapshot.cleartextBlocked() ? R.string.about_security_cleartext_blocked
                                            : R.string.about_security_cleartext_allowed,
                snapshot.exportedMinimal() ? R.string.about_security_exports_ok
                                           : R.string.about_security_exports_unexpected,
                snapshot.processIsolationVerified()
                        ? (snapshot.ircIncluded() ? R.string.about_security_processes_ok
                                                  : R.string.about_security_processes_no_irc)
                        : R.string.about_security_processes_unexpected,
                snapshot.captureProtected() ? R.string.about_security_capture_on
                                            : R.string.about_security_capture_off,
                R.string.about_security_credentials);
    }
}
