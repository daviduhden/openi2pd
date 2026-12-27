/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI bridge to the package-private Ratchet payload codec.
 */

package net.i2p.router.crypto.ratchet;

import java.lang.reflect.Proxy;

/** Exercise the pinned codec without changing its visibility. */
public final class RatchetRecord {
    private RatchetRecord() {
    }

    /** Encode a padding record or the final termination. */
    public static byte[] encode(int length, boolean close) {
        byte[] record = new byte[length];
        RatchetPayload.Block block = close ? new RatchetPayload.TerminationBlock(0)
                                           : new RatchetPayload.PaddingBlock(length - 3);
        if (block.write(record, 0) != length)
            throw new AssertionError();
        return record;
    }

    /** Require exactly one parsed block and the expected close event. */
    public static void verify(byte[] record, boolean close) throws Exception {
        var type = RatchetPayload.PayloadCallback.class;
        boolean[] terminated = {false};
        var callback = (RatchetPayload.PayloadCallback) Proxy.newProxyInstance(
                type.getClassLoader(), new Class<?>[] {type}, (proxy, method, args) -> {
                    if (method.getName().equals("gotTermination")) {
                        if (terminated[0] || !args[0].equals(0))
                            throw new AssertionError();
                        terminated[0] = true;
                    } else if (!method.getName().equals("gotPadding")) {
                        throw new AssertionError(method.getName());
                    }
                    return null;
                });
        if (RatchetPayload.processPayload(null, callback, record, 0, record.length, false) != 1
                || terminated[0] != close)
            throw new AssertionError();
    }
}
