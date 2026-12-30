/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

/** A single session in an isolated UID. Strings use standard UTF-8 bytes throughout. */
final class IrcNative {
    private IrcNative() {
    }

    static void load() {
        System.loadLibrary("openi2pd_irc");
    }

    static native boolean begin(long generation, byte[] destination, int port, byte[] nickname,
            byte[] channel, boolean allowPlain);

    static native byte[] exchange(long generation, long sequence, int written, byte[] incoming,
            long selection, byte[] target, byte[] command, boolean snapshot);

    static native void finish(long generation);
}
