/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI bridge to the package-private NTCP2 payload codec.
 */

package net.i2p.router.transport.ntcp;

import java.lang.reflect.Proxy;

/** Exercise the pinned codec without changing its visibility. */
public final class NTCP2Record {
    private NTCP2Record() {
    }

    /** Encode a padding record or the final termination. */
    public static byte[] encode(int length, boolean close) {
        byte[] record = new byte[length];
        NTCP2Payload.Block block = close ? new NTCP2Payload.TerminationBlock(0, 3L)
                                         : new NTCP2Payload.PaddingBlock(length - 3);
        if (block.write(record, 0) != length)
            throw new AssertionError();
        return record;
    }

    /** Require exactly one parsed block and the expected close event. */
    public static void verify(byte[] record, boolean close) throws Exception {
        var type = NTCP2Payload.PayloadCallback.class;
        boolean[] terminated = {false};
        var callback = (NTCP2Payload.PayloadCallback) Proxy.newProxyInstance(
                type.getClassLoader(), new Class<?>[] {type}, (proxy, method, args) -> {
                    if (method.getName().equals("gotTermination")) {
                        if (terminated[0] || !args[0].equals(0) || !args[1].equals(3L))
                            throw new AssertionError();
                        terminated[0] = true;
                    } else if (!method.getName().equals("gotPadding")) {
                        throw new AssertionError(method.getName());
                    }
                    return null;
                });
        if (NTCP2Payload.processPayload(null, callback, record, 0, record.length, false) != 1
                || terminated[0] != close)
            throw new AssertionError();
    }
}
