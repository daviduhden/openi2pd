/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: IRouterControl.
 */

package dev.uhden.i2pd.router;

import dev.uhden.i2pd.router.IRouterObserver;

/**
 * Private router control. A positive generation binds UID and PID.
 *
 * <p>Only the router application UID may open a session, and the
 * endpoint admits at most four live sessions. The generation is a
 * random non-zero value rather than a counter, so a stale or replayed
 * call cannot name a successor session. {@code open},
 * {@code submit}, {@code readPage}, {@code release} and
 * {@code close} return refusal or false instead of throwing across
 * Binder.</p>
 */
interface IRouterControl {
    // Returns a positive session generation, or 0 for a wrong
    // protocol version, foreign caller or full session table.
    long open(int protocolVersion, IRouterObserver observer);

    // Request numbers must strictly increase. True only means the
    // command was queued; completion arrives through the observer.
    boolean submit(long generation, long request, int operation,
            int number, int flags, in String[] arguments);

    // Returns one 16 KiB page at an aligned offset, or null after a
    // missing, expired or foreign delivery.
    byte[] readPage(long generation, long delivery, int offset);

    // Releases a delivery early; pages also expire after 30 seconds.
    void release(long generation, long delivery);

    // Revokes the session, its observer and its pending deliveries.
    void close(long generation);
}
