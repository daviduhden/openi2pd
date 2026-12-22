// See the LICENSE file at the top of the project tree for copyright
// and license details. openi2pd: broker-bound SAF control capability.

package dev.uhden.i2pd.router;

// Acquired from ITorrentSafStorage by a synchronous, PID-aware call.
// Operations still belong to the process captured at acquisition.
// Oneway calls have no reliable caller PID, so authorization is bound
// only to the control endpoint issued by openControl().
oneway interface ITorrentSafControl {
    // Ask the broker to cancel one admitted operation's provider call.
    // Cancellation is advisory and never rolls back a completed write.
    void cancel(long operation);

    // Retire this broker generation once. A stale or foreign
    // generation cannot fence a replacement broker.
    void retire(long generation);
}
