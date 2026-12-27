/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertThrows;

import java.nio.ByteBuffer;
import java.util.Arrays;

import org.junit.Test;

/** Transaction ordering, truncation and correlation without a Binder. */
public final class Su3ProtocolTest {
    private static final byte[] SIGNER = {1}, KEY = {2};
    private static final byte[] ARCHIVE = new byte[Su3Protocol.BLOCK + 13];
    private static final byte[][] RECORDS = {{3}, {4, 5}};

    private static Su3Protocol.Transport fixture(byte[][] records) {
        var session = new Su3Protocol.Session();
        return (generation, op, index, input)
                       -> session.step(
                               generation, op, index, input, (signer, key, archive, fresh) -> {
                                   assertArrayEquals(SIGNER, signer);
                                   assertArrayEquals(KEY, key);
                                   assertArrayEquals(ARCHIVE, archive);
                                   assertEquals(true, fresh);
                                   return records;
                               });
    }

    private static byte[][] exchange(Su3Protocol.Transport transport) throws Exception {
        var client = new Su3Protocol.Client(17, transport);
        client.hello();
        return client.extract(SIGNER, KEY, ARCHIVE, true);
    }

    @Test
    public void exactFinalReplyUnlocksTheBatchOnce() throws Exception {
        var channel = fixture(RECORDS);
        var result = exchange(channel);
        assertEquals(2, result.length);
        assertArrayEquals(RECORDS[1], result[1]);
        assertThrows(IllegalArgumentException.class, () -> exchange(channel));
        assertEquals(0, exchange(fixture(new byte[0][])).length);
    }

    @Test
    public void finalChunkRecordAndCompletionAreEachRequired() {
        for (int drop : new int[] {Su3Protocol.CHUNK, Su3Protocol.NEXT, Su3Protocol.FINISH}) {
            var channel = fixture(RECORDS);
            assertThrows(IllegalArgumentException.class,
                    () -> exchange((generation, op, index, input) -> {
                        byte[] result = channel.step(generation, op, index, input);
                        return op == drop && index > 0 ? Arrays.copyOf(result, 15) : result;
                    }));
        }
        var channel = fixture(RECORDS);
        assertThrows(IllegalArgumentException.class,
                ()
                        -> exchange((generation, op, index, input)
                                            -> channel.step(generation, op, index,
                                                    op == Su3Protocol.CHUNK && index > 0
                                                            ? Arrays.copyOf(input, input.length - 1)
                                                            : input)));
    }

    @Test
    public void strictReplyEnvelopeAndGeneration() {
        for (int corrupt : new int[] {0, 8, 12}) {
            var channel = fixture(RECORDS);
            assertThrows(IllegalArgumentException.class,
                    () -> exchange((generation, op, index, input) -> {
                        byte[] result = channel.step(generation, op, index, input);
                        if (op == Su3Protocol.FINISH)
                            result[corrupt] ^= 1;
                        return result;
                    }));
        }
        for (int bad : new int[] {-1, Su3Protocol.COUNT + 1}) {
            var channel = fixture(RECORDS);
            assertThrows(IllegalArgumentException.class,
                    () -> exchange((generation, op, index, input) -> {
                        byte[] result = channel.step(generation, op, index, input);
                        if (op == Su3Protocol.EXTRACT)
                            ByteBuffer.wrap(result).putInt(16, bad);
                        return result;
                    }));
        }
    }

    @Test
    public void unexpectedRequestPoisonsSessionEvenIfPreviousStepsWereValid() {
        for (int corrupt : new int[] {
                     Su3Protocol.BEGIN, Su3Protocol.CHUNK, Su3Protocol.NEXT, Su3Protocol.FINISH}) {
            var channel = fixture(RECORDS);
            assertThrows(IllegalArgumentException.class,
                    ()
                            -> exchange((generation, op, index, input)
                                                -> channel.step(generation, op,
                                                        op == corrupt ? index + 1 : index, input)));
            assertThrows(IllegalArgumentException.class, () -> exchange(channel));
        }
        assertThrows(IllegalArgumentException.class, () -> exchange(fixture(null)));
        assertThrows(IllegalArgumentException.class,
                () -> exchange(fixture(new byte[][] {new byte[0]})));
        assertThrows(IllegalArgumentException.class,
                () -> exchange(fixture(new byte[][] {new byte[Su3Protocol.RECORD + 1]})));
        assertThrows(IllegalArgumentException.class,
                () -> exchange(fixture(new byte[Su3Protocol.COUNT + 1][])));
    }

    @Test
    public void nullOperandsAndTransportAreRejected() {
        assertThrows(IllegalArgumentException.class,
                () -> new Su3Protocol.Client(0, (generation, op, index, input) -> null));
        assertThrows(IllegalArgumentException.class,
                () -> new Su3Protocol.Client(1, (Su3Protocol.Transport) null));
        var client = new Su3Protocol.Client(1, fixture(RECORDS));
        assertThrows(
                IllegalArgumentException.class, () -> client.extract(null, KEY, ARCHIVE, true));
        assertThrows(
                IllegalArgumentException.class, () -> client.extract(SIGNER, null, ARCHIVE, true));
        assertThrows(IllegalArgumentException.class, () -> client.extract(SIGNER, KEY, null, true));
    }

    @Test
    public void wrongEpochAndOversizedStepPermanentlyRetireSession() {
        Su3Protocol.Parser parser = (signer, key, archive, fresh) -> RECORDS;
        var wrongEpoch = new Su3Protocol.Session();
        assertEquals(
                16, wrongEpoch.step(1, Su3Protocol.HELLO, 0, Su3Protocol.EMPTY, parser).length);
        assertEquals(0, wrongEpoch.step(2, Su3Protocol.BEGIN, 0, Su3Protocol.EMPTY, parser).length);
        assertEquals(0, wrongEpoch.step(1, Su3Protocol.HELLO, 0, Su3Protocol.EMPTY, parser).length);

        var oversized = new Su3Protocol.Session();
        assertEquals(16, oversized.step(1, Su3Protocol.HELLO, 0, Su3Protocol.EMPTY, parser).length);
        assertEquals(0,
                oversized.step(1, Su3Protocol.BEGIN, 0, new byte[Su3Protocol.BLOCK + 1], parser)
                        .length);
        assertEquals(0, oversized.step(1, Su3Protocol.HELLO, 0, Su3Protocol.EMPTY, parser).length);
    }
}
