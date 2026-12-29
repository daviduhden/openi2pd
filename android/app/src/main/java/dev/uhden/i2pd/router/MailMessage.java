/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Base64;
import java.util.Date;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.TimeZone;

/**
 * Bounded plain text projection. No HTML renderer or URI parsing.
 *
 * <p>Wire input is untrusted: the parser caps the total message at
 * {@link #LIMIT}, limits MIME parts to 32 and nesting to four levels,
 * bounds headers and lines, rejects duplicate {@code Content-*} fields,
 * and keeps only the first inline text body and the first valid
 * text/plain attachment. Decoded text is sanitized for display. Compose
 * accepts only mail.i2p account labels and a fixed attachment filename;
 * parsed sender text is never a destination or path.</p>
 */
final class MailMessage {
    static final int LIMIT = 256 * 1024;
    static final int ATTACHMENT = 64 * 1024;
    private static final String CRLF = "\r\n";
    String from = "", subject = "", body = "";
    byte[] attachment;
    private int parts;

    static void require(boolean valid) throws IOException {
        if (!valid)
            throw new IOException();
    }

    static boolean account(String id) {
        return id != null && id.matches("[a-zA-Z0-9._-]{1,64}") && !id.startsWith(".")
                && !id.endsWith(".") && !id.contains("..");
    }

    static String safe(String value, boolean multiline) {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            if (multiline && c == '\r')
                continue;
            if (multiline && c == '\n')
                text.append(c);
            else if (Character.isISOControl(c) || Character.getType(c) == Character.FORMAT
                    || c == '\u2028' || c == '\u2029')
                text.append(' ');
            else
                text.append(c);
        }
        return text.toString();
    }

    /*
     * Only small UTF-8 plain text files are transferable: 1..ATTACHMENT
     * bytes, no less-than character, no control/format characters other
     * than CRLF/LF, and strictly valid UTF-8. The same rule applies to
     * imported attachments and user-selected export files.
     */
    static void validate(byte[] bytes) throws IOException {
        require(bytes.length > 0 && bytes.length <= ATTACHMENT);
        String raw = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
        require(raw.indexOf('<') < 0 && safe(raw, true).equals(raw.replace("\r\n", "\n")));
    }

    /*
     * Read at most ATTACHMENT bytes plus one overflow witness. The
     * scratch buffer is scrubbed on every path, including rejection.
     */
    static byte[] readAttachment(InputStream in) throws IOException {
        byte[] buffer = new byte[ATTACHMENT + 1];
        try {
            int length = 0;
            while (length < buffer.length) {
                int count = in.read(buffer, length, buffer.length - length);
                if (count == -1)
                    break;
                require(count > 0 && count <= buffer.length - length);
                length += count;
            }
            byte[] result = Arrays.copyOf(buffer, length);
            validate(result);
            return result;
        } finally {
            Arrays.fill(buffer, (byte) 0);
        }
    }

    /*
     * Parse one bounded message. A message with neither a visible body
     * nor an accepted attachment is rejected rather than shown empty.
     */
    static MailMessage parse(String wire) throws IOException {
        require(wire.length() <= LIMIT && wire.indexOf('\0') == -1);
        var message = new MailMessage();
        message.part(wire, 0);
        require(!message.body.isEmpty() || message.attachment != null);
        return message;
    }

    private static String text(byte[] bytes) {
        return new String(bytes, StandardCharsets.UTF_8);
    }

    /*
     * Decode one supported MIME body transfer encoding. 7bit/8bit map
     * bytes through ISO-8859-1; base64 requires a complete quartet
     * after stripping whitespace; quoted-printable handles only =HH and
     * =CRLF soft breaks and rejects other escapes.
     */
    private static byte[] decode(String data, String encoding) throws IOException {
        switch (encoding.toLowerCase(Locale.ROOT)) {
        case "", "7bit", "8bit" -> {
            return data.getBytes(StandardCharsets.ISO_8859_1);
        }
        case "base64" -> {
            String compact =
                    data.replace("\r", "").replace("\n", "").replace(" ", "").replace("\t", "");
            require(compact.length() % 4 == 0);
            try {
                return Base64.getDecoder().decode(compact);
            } catch (IllegalArgumentException ignored) {
                throw new IOException();
            }
        }
        case "quoted-printable" -> {
            var out = new ByteArrayOutputStream();
            for (int i = 0; i < data.length(); ++i) {
                if (data.charAt(i) != '=')
                    out.write(data.charAt(i));
                else {
                    require(i + 2 < data.length());
                    if (!data.startsWith(CRLF, i + 1)) {
                        int hi = Character.digit(data.charAt(i + 1), 16);
                        int lo = Character.digit(data.charAt(i + 2), 16);
                        require(hi >= 0 && lo >= 0);
                        out.write(hi * 16 + lo);
                    }
                    i += 2;
                }
            }
            return out.toByteArray();
        }
        default -> throw new IOException();
        }
    }

    /*
     * Decode the single RFC 2047 UTF-8 base64 word form used in From
     * and Subject headings; other text is interpreted as ISO-8859-1 and
     * sanitized as a single line.
     */
    private static String heading(String value) throws IOException {
        if (value.length() >= 12 && value.regionMatches(true, 0, "=?UTF-8?B?", 0, 10)
                && value.endsWith("?="))
            return safe(text(decode(value.substring(10, value.length() - 2), "base64")), false);
        return safe(text(value.getBytes(StandardCharsets.ISO_8859_1)), false);
    }

    /*
     * Parse one entity: bounded total parts and depth, a nonempty
     * header block up to 16 KiB, at most 100 unfolded lines of 998
     * characters, and folded continuations only after a header key.
     * Duplicate Content-* headers are rejected so a later field cannot
     * override an earlier disposition. Nested multipart requires inline
     * disposition; attachments are only considered for text/plain and
     * the first accepted one wins. Invalid attachments are ignored
     * rather than failing the message.
     */
    private void part(String wire, int depth) throws IOException {
        require(++parts <= 32 && depth <= 4);
        int start = wire.indexOf("\r\n\r\n");
        require(start > 0 && start <= 16384);
        String[] lines = wire.substring(0, start).split(CRLF, 102);
        require(lines.length <= 100);
        Map<String, String> fields = new HashMap<>();
        String key = null;
        for (String line : lines) {
            require(line.length() <= 998);
            if (line.startsWith(" ") || line.startsWith("\t")) {
                require(key != null);
                fields.put(key, fields.get(key) + line);
            } else {
                int colon = line.indexOf(':');
                require(colon > 0);
                key = line.substring(0, colon).toLowerCase(Locale.ROOT);
                require(key.matches("[a-z0-9_-]+"));
                require(!fields.containsKey(key) || !key.startsWith("content-"));
                fields.put(key, line.substring(colon + 1).trim());
            }
        }
        if (depth == 0) {
            from = heading(fields.getOrDefault("from", ""));
            subject = heading(fields.getOrDefault("subject", ""));
        }
        String type = fields.getOrDefault("content-type", "text/plain");
        String media = type.split(";", 2)[0].trim().toLowerCase(Locale.ROOT);
        String disposition =
                fields.getOrDefault("content-disposition", "inline").split(";", 2)[0].trim();
        String data = wire.substring(start + 4);
        if (media.startsWith("multipart/") && disposition.equalsIgnoreCase("inline")) {
            multipart(data, type, depth);
        } else if (media.equals("text/plain")) {
            String encoding = fields.getOrDefault("content-transfer-encoding", "");
            if (disposition.equalsIgnoreCase("attachment") && attachment == null) {
                try {
                    byte[] candidate = decode(data, encoding);
                    validate(candidate);
                    attachment = candidate;
                } catch (IOException ignored) {
                    // Unsupported attachments grant no export authority.
                }
            } else if (disposition.equalsIgnoreCase("inline") && body.isEmpty()) {
                body = safe(text(decode(data, encoding)), true);
            }
        }
    }

    /*
     * Split one multipart body by its single literal boundary. The
     * boundary grammar is ASCII-restricted; parts before the closing
     * delimiter are required, and trailing bytes after it are ignored.
     */
    private void multipart(String data, String type, int depth) throws IOException {
        String delimiter = null;
        for (String field : type.split(";", 34)) {
            var pair = field.split("=", 2);
            if (pair.length != 2 || !pair[0].trim().equalsIgnoreCase("boundary"))
                continue;
            String value = pair[1].trim();
            if (value.length() > 1 && value.startsWith("\"") && value.endsWith("\""))
                value = value.substring(1, value.length() - 1);
            require(delimiter == null && value.matches("[a-zA-Z0-9'()+_,./:=?-]{1,70}"));
            delimiter = "--" + value;
        }
        require(delimiter != null);
        int start = -1;
        String finish = delimiter + "--";
        for (int offset = 0; offset < data.length();) {
            int end = data.indexOf(CRLF, offset);
            if (end < 0)
                end = data.length();
            String line = data.substring(offset, end);
            if (line.equals(delimiter) || line.equals(finish)) {
                if (start >= 0) {
                    require(offset >= start + 2);
                    part(data.substring(start, offset - 2), depth + 1);
                }
                if (line.equals(finish)) {
                    require(start >= 0);
                    return;
                }
                start = end + 2;
            }
            offset = end + 2;
        }
        throw new IOException();
    }

    private static String encode(byte[] bytes) {
        return Base64.getMimeEncoder(76, new byte[] {13, 10}).encodeToString(bytes) + CRLF;
    }

    /**
     * No external addresses or provider-supplied filenames.
     *
     * <p>Both addresses are mail.i2p account labels. Subject is limited
     * to 45 UTF-8 bytes and body to 16 KiB; controls are rejected. The
     * fixed boundary and base64-only payload prevent header or MIME
     * injection, and an attachment is always named "attachment.txt".
     * </p>
     */
    static String compose(String account, String recipient, String subject, String body,
            byte[] file) throws IOException {
        require(account(account) && account(recipient) && !subject.isEmpty() && !body.isEmpty());
        byte[] title = subject.getBytes(StandardCharsets.UTF_8);
        require(title.length <= 45 && safe(subject, false).equals(subject)
                && body.getBytes(StandardCharsets.UTF_8).length <= 16384
                && safe(body, true).equals(body));
        var date = new SimpleDateFormat("EEE, dd MMM yyyy HH:mm:ss '+0000'", Locale.US);
        date.setTimeZone(TimeZone.getTimeZone("UTC"));
        String header = "Date: " + date.format(new Date()) + "\r\nFrom: <" + account
                + "@mail.i2p>\r\nTo: <" + recipient + "@mail.i2p>\r\nSubject: =?UTF-8?B?"
                + Base64.getEncoder().encodeToString(title) + "?=\r\nMIME-Version: 1.0\r\n";
        String plain = "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: "
                + "base64\r\n\r\n"
                + encode(body.replace("\n", CRLF).getBytes(StandardCharsets.UTF_8));
        if (file == null)
            return header + plain;
        validate(file);
        // Base64 payload lines cannot start with a dash.
        return header + "Content-Type: multipart/mixed; boundary=mail-part\r\n\r\n--mail-part\r\n"
                + plain + "--mail-part\r\nContent-Type: text/plain; charset=UTF-8\r\n"
                + "Content-Disposition: attachment; filename=\"attachment.txt\"\r\n"
                + "Content-Transfer-Encoding: base64\r\n\r\n" + encode(file)
                + "--mail-part--\r\n";
    }
}
