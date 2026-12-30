/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: one borrowed mail connection.
 */
package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailMessage.require;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/**
 * Single worker, single exchange. The caller must close the client on
 * every exit. The protocol has no resolver or reconnect operation.
 */
final class MailWire {
    interface Check {
        void run() throws IOException;
    }

    final String ticket;
    private final MailClient.Service service;
    private final InputStream input;
    private final OutputStream output;
    private final Check check;
    private boolean started;

    MailWire(MailClient.Service service, String ticket, InputStream input, OutputStream output,
            Check check) {
        this.service = service;
        this.ticket = ticket;
        this.input = input;
        this.output = output;
        this.check = check;
    }

    void begin(MailClient.Service expected, String account, byte[] password) throws IOException {
        require(!started && service == expected && ApplicationRoute.ticket(ticket));
        started = true;
        check.run();
        require(MailMessage.account(account) && password.length > 0 && password.length <= 128);
        for (byte value : password)
            require(value >= 32 && value <= 126);
    }

    // Preserve each octet in one char until MIME decoding. Only
    // message data can exceed the 510-byte status line budget.
    String line(int limit) throws IOException {
        check.run();
        StringBuilder text = new StringBuilder();
        for (;;) {
            int c = input.read();
            if (c == '\r') {
                require(input.read() == '\n');
                return text.toString();
            }
            require(c > 0 && c != '\n' && text.length() < limit);
            text.append((char) c);
        }
    }

    void write(byte[] bytes) throws IOException {
        check.run();
        output.write(bytes);
    }

    void send(String data) throws IOException {
        byte[] bytes = data.getBytes(StandardCharsets.US_ASCII);
        try {
            write(bytes);
        } finally {
            Arrays.fill(bytes, (byte) 0);
        }
    }
}
