// See the LICENSE file at the top of the project tree for copyright
// and license details. openi2pd isolated IRC session, protocol 1.
package dev.uhden.i2pd.router;

// Synchronous transactions preserve caller identity. This endpoint
// has no route lookup, socket creation or persistent storage operation.
interface IIrcSession {
    boolean begin(int protocol, long generation, in byte[] destination, int port,
            in byte[] nickname, in byte[] channel, boolean allowPlain);
    byte[] exchange(int protocol, long generation, long sequence, int written, in byte[] incoming,
            long selection, in byte[] target, in byte[] command, boolean snapshot);
    void finish(int protocol, long generation);
}
