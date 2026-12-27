/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Single-use binary LeaseSet access document.
 */
package dev.uhden.i2pd.router;

import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import java.util.function.BooleanSupplier;

/** One transient read. The caller owns and closes the stream. */
final class LeaseDocument {
    static final int LIMIT = 512;

    private LeaseDocument() {
    }

    /**
     * Bound one picker request to one provider open and one handoff.
     * Cancellation can revoke the read until the router admits it.
     * A late cancel cannot roll back a completed import.
     */
    static final class Permit {
        private enum State { READY, READING, CLOSED }
        private State state = State.READY;

        synchronized boolean open() {
            if (state != State.READY)
                return false;
            state = State.READING;
            return true;
        }

        synchronized boolean admit() {
            if (state != State.READING)
                return false;
            state = State.CLOSED;
            return true;
        }

        synchronized boolean cancel() {
            if (state == State.CLOSED)
                return false;
            state = State.CLOSED;
            return true;
        }
    }

    @FunctionalInterface
    interface Receiver {
        /** Borrow the first length bytes synchronously. */
        String accept(byte[] bytes, int length);
    }

    /** Reject overflow before JNI. Scrub even on a failed read. */
    static String consume(InputStream input, BooleanSupplier revoked, Receiver receiver)
            throws IOException {
        byte[] buffer = new byte[LIMIT + 1];
        try {
            int used = 0;
            while (used < buffer.length) {
                if (revoked.getAsBoolean() || Thread.currentThread().isInterrupted())
                    return "failed";
                int read = input.read(buffer, used, buffer.length - used);
                if (read == -1) {
                    if (used == 0 || revoked.getAsBoolean()
                            || Thread.currentThread().isInterrupted())
                        return "failed";
                    return receiver.accept(buffer, used);
                }
                if (read <= 0 || read > buffer.length - used)
                    return "failed";
                used += read;
            }
            return "failed";
        } finally {
            Arrays.fill(buffer, (byte) 0);
        }
    }
}
