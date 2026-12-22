/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: IRouterObserver.
 */

package dev.uhden.i2pd.router;

/**
 * Wake the authorized reader without sending payloads inline.
 *
 * <p>Callbacks are oneway and carry no payload or file descriptor. The
 * client filters callbacks by UID and current generation, then matches
 * the request against its pending table before completing it.</p>
 */
oneway interface IRouterObserver {
    // A zero delivery with zero size denotes an empty or failed reply;
    // otherwise the client must fetch the bytes with readPage().
    void ready(long generation, long request, long delivery, int kind, int size);

    // Advisory progress for the named request; never a completion.
    void progress(long generation, long request, long bytes);
}
