/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package dev.uhden.i2pd.router;

/**
 * UI-thread observer for successive status deliveries. An interval
 * without samples may reflect sleep or UI suspension and starts a
 * fresh observation window. No lifecycle action follows a warning.
 *
 * <p>The native progress sequence identifies the sampler generation,
 * not an application run. A changed sequence, time moving backwards or
 * a gap over six seconds restarts the window; only 30 seconds of
 * uninterrupted identical-sequence polling reports a stalled sampler.
 * The warning is presentation only and never triggers a control
 * action.</p>
 */
final class SamplerWatch {
    private long previous;
    private long changed;
    private long sequence;

    /* Drop the sequence; next valid delivery starts a new window. */
    void reset() {
        sequence = 0;
    }

    /*
     * Advance the window with the receipt monotonic time and native
     * sampler sequence. Invalid readings reset and never warn.
     */
    boolean observe(long now, long receipt) {
        if (receipt <= 0 || now < 0) {
            reset();
            return false;
        }
        if (sequence != receipt || now < previous || now - previous > 6000L) {
            sequence = receipt;
            changed = now;
        }
        previous = now;
        return now - changed >= 30000L;
    }
}
