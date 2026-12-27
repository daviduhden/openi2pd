/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI bridge to the package-private SSU2 payload codec.
 */

package net.i2p.router.transport.udp;

import com.southernstorm.noise.protocol.ChaChaPolyCipherState;
import com.southernstorm.noise.protocol.CipherStatePair;
import java.lang.reflect.Proxy;
import java.util.Arrays;
import net.i2p.crypto.HKDF;
import net.i2p.router.RouterContext;

/** Exercise the pinned codec without changing its visibility. */
public final class SSU2Record implements AutoCloseable {
    // The pinned null-router test context disables NTP. No initAll().
    private static final RouterContext CONTEXT = new RouterContext(null);
    private final byte[][] headers = new byte[2][32];

    /** Consume a copy of the chaining key as in PeerState2 setup. */
    public CipherStatePair split(byte[] chain, boolean alice) {
        var hkdf = new HKDF(CONTEXT);
        byte[][] keys = new byte[2][32];
        byte[] data = new byte[32];
        var ab = new ChaChaPolyCipherState();
        var ba = new ChaChaPolyCipherState();
        try {
            hkdf.calculate(chain, SSU2Util.ZEROLEN, keys[0], keys[1], 0);
            for (int i = 0; i < 2; i++) {
                hkdf.calculate(keys[i], SSU2Util.ZEROLEN, SSU2Util.INFO_DATA, data, headers[i], 0);
                (i == 0 ? ab : ba).initializeKey(data, 0);
            }
            return alice ? new CipherStatePair(ab, ba) : new CipherStatePair(ba, ab);
        } catch (RuntimeException | Error failure) {
            ab.destroy();
            ba.destroy();
            close();
            throw failure;
        } finally {
            Arrays.fill(chain, (byte) 0);
            Arrays.fill(data, (byte) 0);
            for (byte[] key : keys)
                Arrays.fill(key, (byte) 0);
        }
    }

    /** Mask or recover one short header using the sealed packet tail. */
    public byte[] header(int direction, byte[] header, byte[] sealed, boolean send) {
        if (header.length != SSU2Util.SHORT_HEADER_SIZE
                || sealed.length < SSU2Util.TOTAL_PROT_SAMPLE_LEN)
            throw new AssertionError();
        // Public per-receiver introduction keys for this fixture only.
        byte[] intro = new byte[32];
        Arrays.fill(intro, (byte) (direction + 1));
        var packet = UDPPacket.acquire(CONTEXT, !send);
        try {
            var datagram = packet.getPacket();
            var bytes = datagram.getData();
            System.arraycopy(header, 0, bytes, 0, header.length);
            System.arraycopy(sealed, 0, bytes, header.length, sealed.length);
            datagram.setLength(header.length + sealed.length);
            if (send) {
                SSU2Header.encryptShortHeader(packet, intro, headers[direction]);
                return Arrays.copyOf(bytes, header.length);
            }
            var trial = SSU2Header.trialDecryptShortHeader(packet, intro, headers[direction]);
            if (trial == null)
                throw new AssertionError();
            return trial.data;
        } finally {
            packet.release();
        }
    }

    @Override
    public void close() {
        for (byte[] key : headers)
            Arrays.fill(key, (byte) 0);
    }

    /** Encode a padding record or the final termination. */
    public static byte[] encode(int length, boolean close) {
        byte[] record = new byte[length];
        SSU2Payload.Block block = close ? new SSU2Payload.TerminationBlock(0, 9L)
                                        : new SSU2Payload.PaddingBlock(length - 3);
        if (block.write(record, 0) != length)
            throw new AssertionError();
        return record;
    }

    /** Require exactly one parsed block and the expected close event. */
    public static void verify(byte[] record, boolean close) throws Exception {
        var type = SSU2Payload.PayloadCallback.class;
        boolean[] terminated = {false};
        var callback = (SSU2Payload.PayloadCallback) Proxy.newProxyInstance(
                type.getClassLoader(), new Class<?>[] {type}, (proxy, method, args) -> {
                    if (method.getName().equals("gotTermination")) {
                        if (terminated[0] || !args[0].equals(0) || !args[1].equals(9L))
                            throw new AssertionError();
                        terminated[0] = true;
                    } else if (!method.getName().equals("gotPadding")) {
                        throw new AssertionError(method.getName());
                    }
                    return null;
                });
        if (SSU2Payload.processPayload(null, callback, record, 0, record.length, false, null) != 1
                || terminated[0] != close)
            throw new AssertionError();
    }
}
