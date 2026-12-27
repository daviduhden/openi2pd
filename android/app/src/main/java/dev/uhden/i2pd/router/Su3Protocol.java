/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated SU3 verification.
 */
package dev.uhden.i2pd.router;

import java.nio.ByteBuffer;
import java.util.Arrays;

/**
 * One Binder owner and one archive per service instance.
 * The generation correlates replies. It grants no caller authority.
 *
 * <p>A session runs {@code HELLO -> BEGIN -> CHUNK... -> EXTRACT ->
 * NEXT... -> FINISH}. The epoch must match the one established by
 * HELLO, chunk indexes are exact sequential offsets and every response
 * echoes {@code (generation, operation, index)}. Any malformed or
 * out-of-order step retires the whole session and returns an empty
 * reply; the client exposes records only after FINISH succeeds.</p>
 */
final class Su3Protocol {
    static final int HELLO = 1, BEGIN = 2, CHUNK = 3, EXTRACT = 4, NEXT = 5, FINISH = 6;
    /* Step payload, archive, record and record-count caps. */
    static final int BLOCK = 8192, ARCHIVE = 8 * 1024 * 1024 + 512, RECORD = 4096, COUNT = 400;
    /* long generation, int operation, int index. */
    private static final int HEADER = 16;
    static final byte[] EMPTY = new byte[0];

    private Su3Protocol() {
    }

    interface Parser {
        byte[][] parse(byte[] signer, byte[] key, byte[] archive, boolean fresh);
    }

    interface Transport {
        byte[] step(long generation, int operation, int index, byte[] data) throws Exception;
    }

    private static void require(boolean valid) {
        if (!valid)
            throw new IllegalArgumentException();
    }

    private static boolean valid(int signer, int key, int archive) {
        return signer > 0 && signer <= 255 && key > 0 && key <= 1024 && archive > 0
                && archive <= ARCHIVE;
    }

    /**
     * The caller serializes access and verifies the Binder UID and PID.
     *
     * <p>{@code step} validates the state transition before allocating
     * archive storage, copies each chunk into one pre-sized buffer, and
     * drops all payload references on retirement. BEGIN carries the
     * archive size, signer length, key length and fresh flag, then the
     * signer and public key; EXTRACT parses through the injected
     * verifier and validates every returned record before publishing
     * its count.</p>
     */
    static final class Session {
        private int expected = HELLO;
        private long generation;
        private byte[] signer, key, archive;
        private int offset, position;
        private boolean fresh;
        private byte[][] records;

        void retire() {
            expected = 0;
            signer = key = archive = null;
            records = null;
            offset = 0;
            position = 0;
            fresh = false;
        }

        byte[] step(long epoch, int op, int index, byte[] data, Parser parser) {
            try {
                require(op != 0 && op == expected && epoch > 0
                        && (op == HELLO || epoch == generation));
                require(data != null && data.length <= BLOCK);
                if (op != BEGIN && op != CHUNK)
                    require(data.length == 0);
                if (op != CHUNK && op != NEXT && op != FINISH)
                    require(index == 0);
                byte[] result = EMPTY;
                switch (op) {
                case HELLO -> {
                    generation = epoch;
                    expected = BEGIN;
                }
                case BEGIN -> {
                    var input = ByteBuffer.wrap(data);
                    int size = input.getInt(), target = input.getInt(), length = input.getInt();
                    byte flag = input.get();
                    require(valid(target, length, size) && (flag == 0 || flag == 1)
                            && input.remaining() == target + length);
                    signer = new byte[target];
                    key = new byte[length];
                    input.get(signer).get(key);
                    archive = new byte[size];
                    fresh = flag == 1;
                    expected = CHUNK;
                }
                case CHUNK -> {
                    require(index == offset
                            && data.length == Math.min(BLOCK, archive.length - offset));
                    System.arraycopy(data, 0, archive, offset, data.length);
                    offset += data.length;
                    if (offset == archive.length)
                        expected = EXTRACT;
                }
                case EXTRACT -> {
                    records = parser.parse(signer, key, archive, fresh);
                    signer = key = archive = null;
                    require(records != null && records.length <= COUNT);
                    for (byte[] record : records)
                        require(record != null && record.length > 0 && record.length <= RECORD);
                    result = ByteBuffer.allocate(4).putInt(records.length).array();
                    expected = records.length == 0 ? FINISH : NEXT;
                }
                case NEXT -> {
                    require(index == position);
                    result = records[position++];
                    if (position == records.length)
                        expected = FINISH;
                }
                case FINISH -> {
                    require(index == position && position == records.length);
                    retire();
                }
                default -> throw new IllegalArgumentException();
                }
                return ByteBuffer.allocate(HEADER + result.length)
                        .putLong(epoch)
                        .putInt(op)
                        .putInt(index)
                        .put(result)
                        .array();
            } catch (RuntimeException | LinkageError failure) {
                retire();
                return EMPTY;
            }
        }
    }

    /**
     * Exposes no records before the exact final acknowledgement.
     *
     * <p>Every call checks the echoed header and shape before returning
     * the payload slice. {@code extract} sends the bounded archive in
     * chunks, collects every record and then sends FINISH; a failure
     * anywhere propagates without returning partial records.</p>
     */
    static final class Client {
        private final long generation;
        private final Transport channel;

        Client(long generation, Transport channel) {
            require(generation > 0 && channel != null);
            this.generation = generation;
            this.channel = channel;
        }

        private byte[] call(int op, int index, byte[] input) throws Exception {
            byte[] answer = channel.step(generation, op, index, input);
            require(answer != null && answer.length >= HEADER && answer.length <= HEADER + RECORD);
            var view = ByteBuffer.wrap(answer);
            require(view.getLong() == generation && view.getInt() == op && view.getInt() == index);
            require(switch (op) {
                case EXTRACT -> view.remaining() == 4;
                case NEXT -> view.remaining() > 0;
                default -> view.remaining() == 0;
            });
            return Arrays.copyOfRange(answer, HEADER, answer.length);
        }

        void hello() throws Exception {
            call(HELLO, 0, EMPTY);
        }

        byte[][] extract(byte[] signer, byte[] key, byte[] archive, boolean fresh)
                throws Exception {
            require(signer != null && key != null && archive != null);
            require(valid(signer.length, key.length, archive.length));
            call(BEGIN, 0,
                    ByteBuffer.allocate(13 + signer.length + key.length)
                            .putInt(archive.length)
                            .putInt(signer.length)
                            .putInt(key.length)
                            .put((byte) (fresh ? 1 : 0))
                            .put(signer)
                            .put(key)
                            .array());
            for (int offset = 0; offset < archive.length; offset += BLOCK)
                call(CHUNK, offset,
                        Arrays.copyOfRange(
                                archive, offset, Math.min(archive.length, offset + BLOCK)));
            int count = ByteBuffer.wrap(call(EXTRACT, 0, EMPTY)).getInt();
            require(count >= 0 && count <= COUNT);
            byte[][] records = new byte[count][];
            for (int index = 0; index < count; index++)
                records[index] = call(NEXT, index, EMPTY);
            call(FINISH, count, EMPTY);
            return records;
        }
    }
}
