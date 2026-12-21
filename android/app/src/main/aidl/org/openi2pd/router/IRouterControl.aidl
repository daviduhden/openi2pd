/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: IRouterControl.
 */

package org.openi2pd.router;

import org.openi2pd.router.IRouterObserver;

/** Private router control. A positive generation binds UID and PID. */
interface IRouterControl {
    long open(int protocolVersion, IRouterObserver observer);
    boolean submit(long generation, long request, int operation,
            int number, int flags, in String[] arguments);
    byte[] readPage(long generation, long delivery, int offset);
    void release(long generation, long delivery);
    void close(long generation);
}
