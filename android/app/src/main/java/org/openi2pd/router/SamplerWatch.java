/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package org.openi2pd.router;

/**
 * UI-thread observer for successive status deliveries. An interval
 * without samples may reflect sleep or UI suspension and starts a
 * fresh observation window. No lifecycle action follows a warning.
 */
final class SamplerWatch {
    private long previous;
    private long changed;
    private long sequence;

    void reset() {
        sequence = 0;
    }

    /** Report a frozen sampler only during uninterrupted polling. */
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
