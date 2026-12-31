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
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.Collections;
import java.util.Date;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TimeZone;

/**
 * Bounded plain text projection. No HTML renderer or URI parsing.
 *
 * <p>For untrusted wire input, the parser caps the total message at
 * {@link #LIMIT}, limits MIME parts to 32 and nesting to four levels,
 * bounds headers and lines, rejects duplicate {@code Content-*} fields,
 * and keeps only the first inline text body and the first valid
 * text attachment. Decoded text is sanitized for display. Compose
 * accepts only mail.i2p accounts and a fixed attachment filename.
 * Display text never supplies a recipient or path.</p>
 */
final class MailMessage {
    static final int LIMIT = 256 * 1024;
    static final int ATTACHMENT = 64 * 1024;
    static final int HEADER_LIMIT = 16384;
    static final int SUBJECT_LIMIT = 512;
    static final int BODY_LIMIT = 16384;
    static final int RECIPIENTS = 32;
    static final int ADDRESS_LIMIT = RECIPIENTS * 80;
    private static final int PAGE_LENGTH = 4096;
    private static final String CRLF = "\r\n";
    String from = "", subject = "", body = "";
    String replyAccount = "", to = "", cc = "";
    byte[] attachment;
    private boolean htmlProjection, htmlSeen, textSeen;
    private int parts;

    int pageCount() {
        return pageCount(body);
    }

    String page(int page) {
        return page(body, page);
    }

    static int pageCount(String text) {
        return Math.max(1, (text.length() + PAGE_LENGTH - 1) / PAGE_LENGTH);
    }

    private static int pageBoundary(String text, int offset) {
        if (offset >= text.length())
            return text.length();
        return offset > 0 && Character.isLowSurrogate(text.charAt(offset)) ? offset - 1 : offset;
    }

    static String page(String text, int page) {
        if (page < 0 || page >= pageCount(text))
            throw new IllegalArgumentException();
        return text.substring(pageBoundary(text, page * PAGE_LENGTH),
                pageBoundary(text, (page + 1) * PAGE_LENGTH));
    }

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
        for (int i = 0; i < value.length();) {
            int c = value.codePointAt(i);
            i += Character.charCount(c);
            if (multiline && c == '\r' && i < value.length() && value.charAt(i) == '\n')
                continue;
            if (multiline && c == '\n')
                text.append('\n');
            else if (Character.isISOControl(c) || Character.getType(c) == Character.FORMAT
                    || Character.getType(c) == Character.SURROGATE || c == '\u2028'
                    || c == '\u2029')
                text.append(' ');
            else
                text.appendCodePoint(c);
        }
        return text.toString();
    }

    /*
     * Imports and exports accept nonempty UTF-8 plain text files of
     * at most ATTACHMENT bytes. Reject less-than signs and control
     * or format characters except for CRLF and LF line endings.
     * Return a display copy with LF without changing the file.
     */
    static String validate(byte[] bytes) throws IOException {
        require(bytes.length > 0 && bytes.length <= ATTACHMENT);
        String raw = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
        String text = raw.replace("\r\n", "\n");
        require(raw.indexOf('<') < 0 && safe(raw, true).equals(text));
        return text;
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
            try {
                validate(result);
            } catch (IOException invalid) {
                Arrays.fill(result, (byte) 0);
                throw invalid;
            }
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
        if (wire.isEmpty())
            return message;
        try {
            message.part(wire, 0, false);
            require(!message.body.isEmpty() || message.attachment != null
                    || (message.textSeen && !message.htmlSeen));
            return message;
        } catch (IOException | RuntimeException invalid) {
            wipe(message.attachment);
            throw invalid;
        }
    }

    static void wipe(byte[] data) {
        if (data != null)
            Arrays.fill(data, (byte) 0);
    }

    private static String text(byte[] bytes, String charset) throws IOException {
        Charset encoding = switch (charset.toLowerCase(Locale.ROOT)) {
        case "utf-8", "utf8" -> StandardCharsets.UTF_8;
        case "us-ascii", "ascii" -> StandardCharsets.US_ASCII;
        case "iso-8859-1", "latin1" -> StandardCharsets.ISO_8859_1;
        default -> throw new IOException();
        };
        return encoding.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
    }

    // Both SASL and MIME require complete, correctly padded words.
    // Only the MIME caller removes folding whitespace.
    static boolean canonicalBase64(String value) {
        if (value.isEmpty())
            return true;
        if (value.length() % 4 != 0)
            return false;
        int pad = value.endsWith("==") ? 2 : value.endsWith("=") ? 1 : 0;
        String alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        int last = 0;
        for (int i = 0; i < value.length() - pad; ++i) {
            last = alphabet.indexOf(value.charAt(i));
            if (last < 0)
                return false;
        }
        return (last & (pad == 2 ? 15 : pad == 1 ? 3 : 0)) == 0;
    }

    /*
     * Decode one supported MIME body transfer encoding. 7bit/8bit map
     * bytes through ISO-8859-1. Base64 requires complete quartets
     * after stripping whitespace. Quoted-printable accepts only =HH
     * escapes and =CRLF soft breaks.
     */
    private static byte[] decode(String data, String encoding) throws IOException {
        switch (encoding.toLowerCase(Locale.ROOT)) {
        case "", "7bit", "8bit" -> {
            return data.getBytes(StandardCharsets.ISO_8859_1);
        }
        case "base64" -> {
            String compact =
                    data.replace("\r", "").replace("\n", "").replace(" ", "").replace("\t", "");
            require(canonicalBase64(compact));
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

    // Decode one complete RFC 2047 word. Unknown charsets or malformed
    // words remain literal. Never feed their output back to the parser.
    private static String word(String token) {
        if (token.length() > 75 || !token.startsWith("=?") || !token.endsWith("?="))
            return null;
        String[] parts = token.split("\\?", -1);
        if (parts.length != 5 || parts[3].isEmpty())
            return null;
        try {
            byte[] data = switch (parts[2].toLowerCase(Locale.ROOT)) {
            case "b" -> decode(parts[3], "base64");
            case "q" -> decode(parts[3].replace('_', ' '), "quoted-printable");
            default -> throw new IOException();
            };
            return text(data, parts[1]);
        } catch (IOException unsupported) {
            return null;
        }
    }

    private static String heading(String value) {
        var result = new StringBuilder();
        boolean encoded = false;
        for (int i = 0; i < value.length();) {
            int start = i;
            while (i < value.length() && (value.charAt(i) == ' ' || value.charAt(i) == '\t'))
                ++i;
            int end = i;
            while (end < value.length() && value.charAt(end) != ' ' && value.charAt(end) != '\t')
                ++end;
            String token = value.substring(i, end);
            String decoded = word(token);
            if (!encoded || decoded == null)
                result.append(value, start, i);
            encoded = decoded != null;
            result.append(encoded ? decoded
                    : new String(token.getBytes(StandardCharsets.ISO_8859_1), StandardCharsets.UTF_8));
            i = end;
        }
        return DisplayText.bound(safe(result.toString(), false), 1024);
    }

    // Both TOP and RETR must agree about folded or repeated fields.
    private static Map<String, String> fields(String wire, int start) throws IOException {
        require(start > 0 && start <= HEADER_LIMIT);
        String[] lines = wire.substring(0, start).split(CRLF, 102);
        require(lines.length <= 100);
        Map<String, String> fields = new HashMap<>();
        String key = null;
        for (String line : lines) {
            require(line.length() <= 998 && line.matches("[\t -~\\x80-\\xff]*"));
            if (line.startsWith(" ") || line.startsWith("\t")) {
                require(key != null);
                fields.put(key, fields.get(key) + line);
            } else {
                int colon = line.indexOf(':');
                require(colon > 0);
                key = line.substring(0, colon).toLowerCase(Locale.ROOT);
                require(key.matches("[a-z0-9_-]+"));
                require(!fields.containsKey(key) || (!key.startsWith("content-")
                        && !key.equals("from") && !key.equals("reply-to") && !key.equals("subject")
                        && !key.equals("to") && !key.equals("cc")));
                fields.put(key, line.substring(colon + 1).trim());
            }
        }
        return fields;
    }

    record Preview(String from, String subject) {
        @Override
        public String toString() {
            return "MailMessage.Preview";
        }
    }

    static Preview preview(String wire) throws IOException {
        var fields = fields(wire, wire.indexOf("\r\n\r\n"));
        return new Preview(heading(fields.getOrDefault("from", "")),
                heading(fields.getOrDefault("subject", "")));
    }

    // A reply is always a new editable draft. Only an unambiguous raw
    // local mailbox, optionally bearing its own account label, can be
    // suggested. Never derive it from a decoded or clipped heading.
    // Reply All considers only visible, complete local To/Cc operands. The
    // current account must appear there (a misdelivered message must not fan
    // out), the original author becomes the To recipient, and Bcc is never
    // consulted.
    static String replyAllCopies(MailMessage source, String account) throws IOException {
        require(account(account) && account(source.replyAccount));
        String author = source.replyAccount;
        if (author.equalsIgnoreCase(account))
            throw new IOException();
        var seen = new HashSet<String>();
        seen.add(account.toLowerCase(Locale.ROOT));
        if (!seen.add(author.toLowerCase(Locale.ROOT)))
            throw new IOException();
        var copies = new ArrayList<String>();
        boolean visible = false;
        for (String field : new String[] {source.to, source.cc}) {
            if (field.isEmpty())
                continue;
            if (field.length() > 1024)
                throw new IOException();
            for (String item : field.split(",", -1)) {
                String address = mailbox(item);
                require(!address.isEmpty() && account(address));
                if (address.equals(account)) {
                    visible = true;
                    continue;
                }
                String folded = address.toLowerCase(Locale.ROOT);
                if (!seen.add(folded))
                    continue;
                copies.add(address);
                require(copies.size() <= RECIPIENTS);
            }
        }
        require(visible);
        return String.join(", ", copies);
    }

    private static String mailbox(String field) {
        String address = field.trim(), label = "";
        int angle = address.indexOf('<');
        if (angle >= 0) {
            if (!address.endsWith(">") || (angle != 0 && address.charAt(angle - 1) != ' '
                    && address.charAt(angle - 1) != '\t'))
                return "";
            label = address.substring(0, angle).trim();
            address = address.substring(angle + 1, address.length() - 1);
        }
        if (!address.toLowerCase(Locale.ROOT).endsWith("@mail.i2p"))
            return "";
        String local = address.substring(0, address.length() - "@mail.i2p".length());
        return account(local) && (label.isEmpty() || label.equals(local)) ? local : "";
    }

    private static boolean continuation(String key, String name) {
        String prefix = name + "*";
        if (!key.startsWith(prefix) || key.equals(prefix))
            return false;
        String suffix = key.substring(prefix.length());
        if (suffix.endsWith("*"))
            suffix = suffix.substring(0, suffix.length() - 1);
        return suffix.matches("0|[1-9][0-9]?");
    }

    private static boolean extended(Map<String, String> parameters, String name) {
        if (parameters.containsKey(name + "*"))
            return true;
        for (String key : parameters.keySet())
            if (continuation(key, name))
                return true;
        return false;
    }

    private static void validateExtended(Map<String, String> parameters, String name) throws IOException {
        String prefix = name + "*";
        boolean single = parameters.containsKey(prefix);
        var parts = new HashMap<Integer, Boolean>();
        for (var entry : parameters.entrySet()) {
            if (!continuation(entry.getKey(), name))
                continue;
            String suffix = entry.getKey().substring(prefix.length());
            boolean encoded = suffix.endsWith("*");
            if (encoded)
                suffix = suffix.substring(0, suffix.length() - 1);
            require(suffix.matches("0|[1-9][0-9]?"));
            int index = Integer.parseInt(suffix);
            require(index <= 31 && parts.put(index, encoded) == null);
        }
        require(!single || parts.isEmpty());
        if (parts.isEmpty())
            return;
        Boolean encoded = parts.get(0);
        require(encoded != null);
        for (int i = 0; i < parts.size(); ++i)
            require(encoded.equals(parts.get(i)));
        if (encoded) {
            String first = parameters.get(prefix + "0*");
            int quote = first.indexOf('\'');
            require(quote > 0 && first.indexOf('\'', quote + 1) > quote);
        }
    }

    // A quoted parameter can contain semicolons. Treating one as a
    // separator can fabricate a boundary or hide a real attachment.
    private static Map<String, String> parameters(String field) throws IOException {
        var result = new HashMap<String, String>();
        int offset = field.indexOf(';');
        while (offset != -1) {
            ++offset;
            while (offset < field.length() && field.charAt(offset) <= ' ')
                ++offset;
            if (offset == field.length())
                break;
            int equal = field.indexOf('=', offset);
            require(equal > offset && result.size() < 32);
            String key = field.substring(offset, equal).trim().toLowerCase(Locale.ROOT);
            require(key.matches("[a-z0-9_.*-]+") && !result.containsKey(key));
            require(!key.startsWith("filename*") || key.equals("filename*") || continuation(key, "filename"));
            require(!key.startsWith("name*") || key.equals("name*") || continuation(key, "name"));
            offset = equal + 1;
            while (offset < field.length() && field.charAt(offset) <= ' ')
                ++offset;
            require(offset < field.length());
            if (field.charAt(offset) == '"') {
                var value = new StringBuilder();
                ++offset;
                while (offset < field.length() && field.charAt(offset) != '"') {
                    if (field.charAt(offset) == '\\')
                        ++offset;
                    require(offset < field.length());
                    value.append(field.charAt(offset++));
                }
                require(offset < field.length());
                result.put(key, value.toString());
                ++offset;
                while (offset < field.length() && field.charAt(offset) <= ' ')
                    ++offset;
                if (offset == field.length())
                    break;
                require(field.charAt(offset) == ';');
            } else {
                int next = field.indexOf(';', offset);
                String value = field.substring(offset, next < 0 ? field.length() : next).trim();
                require(!value.isEmpty() && value.indexOf('"') < 0);
                result.put(key, value);
                offset = next;
            }
        }
        validateExtended(result, "filename");
        validateExtended(result, "name");
        return result;
    }

    private void part(String wire, int depth, boolean digest) throws IOException {
        require(++parts <= 32 && depth <= 4);
        // A child can omit all MIME fields. In a digest the following
        // headers belong to an encapsulated message, never to the
        // visible body, reply suggestion or outgoing quotation.
        boolean noHeaders = depth > 0 && wire.startsWith(CRLF);
        int separator = wire.indexOf("\r\n\r\n");
        Map<String, String> fields = noHeaders ? Collections.emptyMap() : fields(wire, separator);
        if (depth == 0) {
            from = heading(fields.getOrDefault("from", ""));
            subject = heading(fields.getOrDefault("subject", ""));
            replyAccount = mailbox(fields.getOrDefault("reply-to", fields.getOrDefault("from", "")));
            to = fields.getOrDefault("to", "");
            cc = fields.getOrDefault("cc", "");
        }
        String type = fields.getOrDefault("content-type", digest ? "message/rfc822" : "text/plain");
        String media = type.split(";", 2)[0].trim().toLowerCase(Locale.ROOT);
        String rawDisposition = fields.getOrDefault("content-disposition", "inline");
        String disposition = rawDisposition.split(";", 2)[0].trim();
        var params = parameters(type);
        var names = parameters(rawDisposition);
        boolean named = names.containsKey("filename") || extended(names, "filename")
                || params.containsKey("name") || extended(params, "name");
        boolean inline = disposition.equalsIgnoreCase("inline");
        String data = wire.substring(noHeaders ? 2 : separator + 4);
        String encoding = fields.getOrDefault("content-transfer-encoding", "");
        boolean attachmentPart = disposition.equalsIgnoreCase("attachment");
        // The Unix composer uses octet-stream even for text files.
        // Only an explicit base64 attachment can use this path. Never
        // quote it or derive a filename from the incoming headers.
        boolean opaque = media.equals("application/octet-stream") && attachmentPart
                && encoding.equalsIgnoreCase("base64");
        if (media.startsWith("multipart/") && inline && !named) {
            require(encoding.isEmpty() || encoding.equalsIgnoreCase("7bit")
                    || encoding.equalsIgnoreCase("8bit"));
            multipart(data, params.get("boundary"), depth, media.equals("multipart/digest"));
        } else if (media.equals("text/plain") || opaque) {
            String charset = params.getOrDefault("charset", "UTF-8");
            if ((attachmentPart || (inline && named)) && attachment == null) {
                byte[] candidate = null;
                try {
                    require(charset.equalsIgnoreCase("utf-8") || charset.equalsIgnoreCase("utf8")
                            || charset.equalsIgnoreCase("us-ascii") || charset.equalsIgnoreCase("ascii"));
                    candidate = decode(data, encoding);
                    require(candidate.length <= ATTACHMENT);
                    text(candidate, charset);
                    validate(candidate);
                    attachment = candidate;
                } catch (IOException ignored) {
                    // Unsupported attachments grant no export authority.
                    wipe(candidate);
                }
            } else if (!opaque && inline && !named) {
                textSeen = true;
                if (body.isEmpty() || htmlProjection) {
                    byte[] decoded = decode(data, encoding);
                    try {
                        String plain = safe(text(decoded, charset), true);
                        if (!plain.isEmpty()) {
                            body = plain;
                            htmlProjection = false;
                        }
                    } finally {
                        wipe(decoded);
                    }
                }
            }
        } else if (media.equals("text/html") && inline && !named) {
            htmlSeen = true;
            String charset = params.getOrDefault("charset", "UTF-8");
            byte[] decoded = decode(data, encoding);
            try {
                String projected = MailHtml.text(text(decoded, charset));
                if (!projected.isEmpty() && body.isEmpty()) {
                    body = safe(projected, true);
                    htmlProjection = true;
                }
            } finally {
                wipe(decoded);
            }
        }
    }

    /*
     * Split one multipart body by its single literal boundary. The
     * boundary must be ASCII. Require a part before the closing
     * delimiter and ignore trailing bytes.
     */
    private void multipart(String data, String boundary, int depth, boolean digest) throws IOException {
        require(boundary != null && !boundary.endsWith(" ")
                && boundary.matches("[a-zA-Z0-9'()+_,./:=? -]{1,70}"));
        String delimiter = "--" + boundary;
        int start = -1;
        String finish = delimiter + "--";
        for (int offset = 0; offset < data.length();) {
            int end = data.indexOf(CRLF, offset);
            if (end < 0)
                end = data.length();
            int stop = end;
            while (stop > offset && (data.charAt(stop - 1) == ' ' || data.charAt(stop - 1) == '\t'))
                --stop;
            String line = data.substring(offset, stop);
            if (line.equals(delimiter) || line.equals(finish)) {
                if (start >= 0) {
                    require(offset >= start + 2);
                    part(data.substring(start, offset - 2), depth + 1, digest);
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

    // Keep an immutable envelope for the review and the worker.
    // Blind copies never enter the message headers.
    static final class Submission {
        final String sender, to, cc, bcc, data;
        final List<String> recipients;

        private Submission(String sender, String to, String cc, String bcc, String data,
                List<String> recipients) {
            this.sender = sender;
            this.to = to;
            this.cc = cc;
            this.bcc = bcc;
            this.data = data;
            this.recipients = Collections.unmodifiableList(recipients);
        }
    }

    private static String addresses(String field, String label, StringBuilder headers,
            List<String> recipients, Set<String> seen) throws IOException {
        if (field.isEmpty())
            return "";
        require(field.length() <= ADDRESS_LIMIT && field.matches("[ -~]+"));
        var addresses = new ArrayList<String>();
        for (String item : field.split(",", RECIPIENTS + 1)) {
            String account = item.trim();
            if (account.toLowerCase(Locale.ROOT).endsWith("@mail.i2p"))
                account = account.substring(0, account.length() - "@mail.i2p".length());
            require(account(account) && recipients.size() < RECIPIENTS
                    && seen.add(account.toLowerCase(Locale.ROOT)));
            recipients.add(account);
            addresses.add(account + "@mail.i2p");
        }
        if (label != null)
            headers.append(label).append(" <").append(String.join(">,\r\n <", addresses))
                    .append('>').append(CRLF);
        return String.join(", ", addresses);
    }

    private static String encodedSubject(byte[] title) {
        var result = new StringBuilder("Subject:");
        for (int first = 0; first < title.length;) {
            int end = Math.min(first + 39, title.length);
            // Each encoded word must end on a complete UTF-8 scalar.
            while (end < title.length && (title[end] & 0xc0) == 0x80)
                --end;
            result.append(" =?UTF-8?B?")
                    .append(Base64.getEncoder().encodeToString(Arrays.copyOfRange(title, first, end)))
                    .append("?=").append(CRLF);
            first = end;
        }
        return result.toString();
    }

    static boolean fits(String subject, String body) {
        return subject.getBytes(StandardCharsets.UTF_8).length <= SUBJECT_LIMIT
                && body.getBytes(StandardCharsets.UTF_8).length <= BODY_LIMIT
                && safe(subject, false).equals(subject) && safe(body, true).equals(body);
    }

    static Submission prepare(String account, String to, String cc, String bcc, String subject,
            String body, byte[] file) throws IOException {
        require(account(account) && !subject.isEmpty() && !body.isEmpty() && fits(subject, body));
        byte[] title = subject.getBytes(StandardCharsets.UTF_8);
        var date = new SimpleDateFormat("EEE, dd MMM yyyy HH:mm:ss '+0000'", Locale.US);
        date.setTimeZone(TimeZone.getTimeZone("UTC"));
        var header = new StringBuilder("Date: ").append(date.format(new Date()))
                .append("\r\nFrom: <").append(account).append("@mail.i2p>\r\n");
        var recipients = new ArrayList<String>();
        var seen = new HashSet<String>();
        String visible = addresses(to, "To:", header, recipients, seen);
        String copies = addresses(cc, "Cc:", header, recipients, seen);
        String blind = addresses(bcc, null, header, recipients, seen);
        require(!recipients.isEmpty());
        header.append(encodedSubject(title)).append("MIME-Version: 1.0\r\n");
        String plain = "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: "
                + "base64\r\n\r\n"
                + encode(body.replace("\n", CRLF).getBytes(StandardCharsets.UTF_8));
        if (file == null) {
            header.append(plain);
        } else {
            validate(file);
            // Base64 payload lines cannot start with a dash or dot.
            header.append("Content-Type: multipart/mixed; boundary=mail-part\r\n\r\n--mail-part\r\n")
                    .append(plain).append("--mail-part\r\nContent-Type: text/plain; charset=UTF-8\r\n")
                    .append("Content-Disposition: attachment; filename=\"attachment.txt\"\r\n")
                    .append("Content-Transfer-Encoding: base64\r\n\r\n").append(encode(file))
                    .append("--mail-part--\r\n");
        }
        require(header.length() <= LIMIT && header.indexOf("\r\n.") < 0);
        return new Submission(account, visible, copies, blind, header.toString(), recipients);
    }

    static String compose(String account, String recipient, String subject, String body,
            byte[] file) throws IOException {
        return prepare(account, recipient, "", "", subject, body, file).data;
    }
}
