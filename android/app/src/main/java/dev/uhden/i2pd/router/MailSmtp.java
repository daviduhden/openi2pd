/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SMTP submission through a checked I2P tunnel.
 */
package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailMessage.require;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/**
 * One reviewed submission. Only a complete 250 after DATA establishes
 * acceptance. An uncertain result requires a separate user review.
 */
final class MailSmtp {
    enum Result { READY, NOT_SENT, UNKNOWN, REJECTED, ACCEPTED }

    private final AtomicBoolean attempted = new AtomicBoolean();
    private final AtomicReference<Result> result = new AtomicReference<>(Result.READY);

    // Cancellation on the UI thread or deadline must win before the
    // DATA write starts, or report a potentially accepted submission.
    Result finish() {
        result.compareAndSet(Result.READY, Result.NOT_SENT);
        return result.get();
    }

    private static final class Extensions {
        private boolean auth, login, plain, size;
        private long limit;

        void add(String line) throws IOException {
            require(line.indexOf('\t') < 0);
            int space = line.indexOf(' ');
            String key = (space < 0 ? line : line.substring(0, space)).toLowerCase(Locale.ROOT);
            // A legacy AUTH= line never grants permission to log in.
            if (key.startsWith("auth="))
                return;
            require(key.matches("[a-z0-9][a-z0-9-]*"));
            String args = space < 0 ? "" : line.substring(space + 1).trim();
            if (key.equals("auth")) {
                require(!auth && !args.isEmpty());
                auth = true;
                for (String mechanism : args.split(" +")) {
                    require(mechanism.matches("[A-Za-z0-9_-]{1,20}"));
                    if (mechanism.equalsIgnoreCase("login"))
                        login = true;
                    else if (mechanism.equalsIgnoreCase("plain"))
                        plain = true;
                }
            } else if (key.equals("size")) {
                require(!size);
                size = true;
                if (!args.isEmpty()) {
                    require(args.matches("[0-9]{1,20}"));
                    try {
                        limit = Long.parseUnsignedLong(args);
                    } catch (NumberFormatException invalid) {
                        throw new IOException();
                    }
                }
            }
        }
    }

    private static int reply(MailWire wire, Extensions extensions) throws IOException {
        int code = 0;
        for (int i = 0; i < 32; ++i) {
            String line = wire.line(510);
            require(line.length() >= 3 && line.substring(0, 3).matches("[2-5][0-5][0-9]"));
            int current = Integer.parseInt(line.substring(0, 3));
            require(i == 0 || current == code);
            code = current;
            if (line.length() == 3)
                return code;
            require(line.charAt(3) == ' ' || line.charAt(3) == '-');
            String value = line.substring(4);
            require(value.matches("[\t -~]*"));
            // The first EHLO line is a greeting, never a capability.
            if (extensions != null && i != 0 && code == 250)
                extensions.add(value);
            if (line.charAt(3) == ' ')
                return code;
        }
        throw new IOException();
    }

    private static void expect(MailWire wire, int code) throws IOException {
        require(reply(wire, null) == code);
    }

    private static void response(MailWire wire, byte[] value) throws IOException {
        String challenge = wire.line(510);
        require(challenge.startsWith("334"));
        // RFC 4954 sends an empty challenge as "334 ". Tolerate a
        // bare code per RFC 5321 section 4.2, as the Unix reader does.
        if (challenge.length() > 3 && (challenge.charAt(3) != ' '
                || !MailMessage.canonicalBase64(challenge.substring(4)))) {
            wire.send("*\r\n");
            throw new IOException();
        }
        byte[] encoded = Base64.getEncoder().encode(value);
        try {
            wire.write(encoded);
        } finally {
            Arrays.fill(encoded, (byte) 0);
        }
        wire.send("\r\n");
    }

    // Both protocols consume a one-use password buffer. The caller
    // also clears it on every exit, including a failed route lookup.
    void submit(MailWire wire, MailMessage.Submission draft, byte[] password) throws IOException {
        var extensions = new Extensions();
        // The entire MIME representation is ASCII, including CRLF.
        int size = draft.data.length();
        try {
            require(attempted.compareAndSet(false, true) && result.get() == Result.READY);
            wire.begin(MailClient.Service.SEND, draft.sender, password);
            expect(wire, 220);
            wire.send("EHLO localhost\r\n");
            require(reply(wire, extensions) == 250 && (extensions.login || extensions.plain));
            require(extensions.limit == 0 || Long.compareUnsigned(extensions.limit, size) >= 0);
            byte[] account = draft.sender.getBytes(StandardCharsets.US_ASCII);
            try {
                if (extensions.login) {
                    wire.send("AUTH LOGIN\r\n");
                    response(wire, account);
                    response(wire, password);
                } else {
                    wire.send("AUTH PLAIN\r\n");
                    // SASL PLAIN: authzid NUL authcid NUL password. The
                    // leading NUL leaves authorization to the account.
                    byte[] plain = new byte[account.length + password.length + 2];
                    System.arraycopy(account, 0, plain, 1, account.length);
                    System.arraycopy(password, 0, plain, account.length + 2, password.length);
                    try {
                        response(wire, plain);
                    } finally {
                        Arrays.fill(plain, (byte) 0);
                    }
                }
            } finally {
                Arrays.fill(account, (byte) 0);
            }
        } finally {
            MailMessage.wipe(password);
        }
        expect(wire, 235);
        wire.send("MAIL FROM:<" + draft.sender + "@mail.i2p>"
                + (extensions.size ? " SIZE=" + size : "") + "\r\n");
        expect(wire, 250);
        for (String recipient : draft.recipients) {
            wire.send("RCPT TO:<" + recipient + "@mail.i2p>\r\n");
            int code = reply(wire, null);
            require(code == 250 || code == 251 || code == 252);
        }
        wire.send("DATA\r\n");
        expect(wire, 354);
        require(result.compareAndSet(Result.READY, Result.UNKNOWN));
        wire.send(draft.data);
        wire.send(".\r\n");
        int finalCode = reply(wire, null);
        if (finalCode >= 400) {
            result.set(Result.REJECTED);
            return;
        }
        require(finalCode == 250);
        result.set(Result.ACCEPTED);
        try {
            wire.send("QUIT\r\n");
            expect(wire, 221);
        } catch (IOException ignored) {
            // A failed QUIT or close cannot reverse acceptance.
        }
    }
}
