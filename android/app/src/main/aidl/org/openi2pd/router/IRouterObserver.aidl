/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: IRouterObserver.
 */

package org.openi2pd.router;

/** Wake the authorized reader without sending payloads inline. */
oneway interface IRouterObserver {
    void ready(long generation, long request, long delivery, int kind, int size);
    void progress(long generation, long request, long bytes);
}
