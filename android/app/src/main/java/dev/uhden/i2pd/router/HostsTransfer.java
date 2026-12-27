/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HostsTransfer.
 */

package dev.uhden.i2pd.router;

import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import java.util.function.Function;
import java.util.regex.Pattern;

/**
 * Document bytes stay on the service worker. Never log review IDs.
 *
 * <p>Imports use {@code HOSTS-BEGIN}, a sequence of hex-encoded
 * {@code HOSTS-PART} frames and an implicit final frame whose ticket
 * changes; any failure sends {@code HOSTS-CANCEL}. Exports read the
 * frozen ASCII snapshot page by page and cancel on error. Review
 * records deliberately stringify without their ticket so they cannot
 * leak into diagnostics.</p>
 */
final class HostsTransfer {
    static final int LIMIT = 262144;
    static final int MAX_EXPORT = 1048576;
    private static final String HEX = "0123456789abcdef";
    private static final Pattern REVIEW =
            Pattern.compile("ticket=([0-9a-f]{32})\nbytes=([0-9]{1,7})\n"
                    + "records=([0-9]{1,4})\nduplicates=([0-9]{1,4})\nconflicts=([0-9]{1,4})\n"
                    + "blocked=([0-9]{1,4})\nmissing=([0-9]{1,4})\n");

    private HostsTransfer() {
    }

    record Review(String ticket, int bytes, int records, int duplicates, int conflicts, int blocked,
            int missing) {
        @Override
        public String toString() {
            return "Hosts review";
        }
    }

    /*
     * Parse one exact review/progress record. Every field is bounded
     * and ordered; bytes must not exceed MAX_EXPORT. Null rejects.
     */
    static Review parse(String raw) {
        if (raw == null || raw.length() > 200)
            return null;
        var match = REVIEW.matcher(raw);
        if (!match.matches())
            return null;
        int bytes = Integer.parseInt(match.group(2));
        if (bytes > MAX_EXPORT)
            return null;
        return new Review(match.group(1), bytes, Integer.parseInt(match.group(3)),
                Integer.parseInt(match.group(4)), Integer.parseInt(match.group(5)),
                Integer.parseInt(match.group(6)), Integer.parseInt(match.group(7)));
    }

    /**
     * Reject short, extended or reordered input before any commit.
     *
     * <p>BEGIN must report zero bytes consumed. Each 448-byte chunk is
     * hex encoded and its progress must report the exact cumulative
     * offset. The non-final part must keep the original ticket; the
     * final part must rotate it and is accepted only with no trailing
     * input byte. The scratch buffer is cleared and a failed transfer
     * sends one exact-ticket cancel from finally.</p>
     */
    static String upload(InputStream input, int length, Function<String, String> send)
            throws IOException {
        if (length <= 0 || length > LIMIT)
            throw new IOException();
        byte[] scratch = new byte[448];
        var plan = parse(send.apply("HOSTS-BEGIN " + length));
        if (plan == null || plan.bytes() != 0)
            throw new IOException();
        boolean complete = false;
        try {
            for (int offset = 0; offset < length; offset += scratch.length) {
                int count = Math.min(scratch.length, length - offset);
                int filled = 0;
                while (filled < count) {
                    int got = input.read(scratch, filled, count - filled);
                    if (got <= 0 || got > count - filled)
                        throw new IOException();
                    filled += got;
                }
                boolean last = offset + count == length;
                if (last && input.read() != -1)
                    throw new IOException();
                var part = new StringBuilder("HOSTS-PART ")
                                   .append(plan.ticket())
                                   .append(' ')
                                   .append(offset)
                                   .append(' ');
                for (int pos = 0; pos < count; ++pos) {
                    int value = scratch[pos] & 255;
                    part.append(HEX.charAt(value >> 4)).append(HEX.charAt(value & 15));
                }
                String raw = send.apply(part.toString());
                var progress = parse(raw);
                if (progress == null || progress.bytes() != offset + count
                        || progress.ticket().equals(plan.ticket()) == last)
                    throw new IOException();
                if (last) {
                    complete = true;
                    return raw;
                }
            }
            throw new IOException();
        } finally {
            Arrays.fill(scratch, (byte) 0);
            if (!complete) {
                try {
                    send.apply("HOSTS-CANCEL " + plan.ticket());
                } catch (RuntimeException ignored) {
                    // Preserve the original transfer failure.
                }
            }
        }
    }

    /**
     * Collect the entire frozen ASCII snapshot before opening output.
     *
     * <p>Reads exact 4096-character pages with printable ASCII plus LF,
     * requires the final byte to be a newline, and scrubs the buffer
     * while cancelling the ticket on an I/O or runtime error.</p>
     */
    static byte[] download(String ticket, int size, Function<String, String> send)
            throws IOException {
        if (size <= 0 || size > MAX_EXPORT || !ticket.matches("[0-9a-f]{32}"))
            throw new IOException();
        byte[] data = new byte[size];
        try {
            for (int offset = 0; offset < size; offset += 4096) {
                String page = send.apply("HOSTS-READ " + ticket + " " + offset);
                if (page == null || page.length() != Math.min(4096, size - offset))
                    throw new IOException();
                for (int i = 0; i < page.length(); ++i) {
                    char value = page.charAt(i);
                    if (value != '\n' && (value < 33 || value > 126))
                        throw new IOException();
                    data[offset + i] = (byte) value;
                }
            }
            if (data[size - 1] != '\n')
                throw new IOException();
            return data;
        } catch (IOException | RuntimeException error) {
            Arrays.fill(data, (byte) 0);
            try {
                send.apply("HOSTS-CANCEL " + ticket);
            } catch (RuntimeException ignored) {
                // Preserve the original export failure.
            }
            throw error;
        }
    }
}
