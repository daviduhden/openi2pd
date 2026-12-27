/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailMessage.require;

import java.io.BufferedInputStream;
import java.io.Closeable;
import java.io.IOException;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;

/**
 * One socket per operation. The owning task enforces the deadline.
 *
 * <p>POP3 and SMTP run directly against the local I2P tunnel services
 * on loopback; credentials are ASCII only and never logged. Every line
 * is length-bounded, server diagnostics are discarded, and a submission
 * whose reply is lost is never retried.</p>
 */
final class MailClient implements Closeable {
    /*
     * Tunnel service local endpoints: 7659 is SMTP submission and 7660
     * is POP3. The ticket identifies the running configured client
     * service that must stay stable across connect.
     */
    enum Service {
        READ(7660),
        SEND(7659);
        final int port;
        Service(int port) {
            this.port = port;
        }

        String ticket(RuntimeAdminPolicy.Inventory inventory) {
            if (inventory == null)
                return null;
            for (var entry : inventory.services()) {
                if (entry.running() && entry.kind().equals("client")
                        && entry.local().equals("127.0.0.1:" + port))
                    return entry.ticket();
            }
            return null;
        }
    }

    private final MailTask task;
    MailClient(MailTask task) {
        this.task = task;
    }

    private final Socket socket = new Socket(Proxy.NO_PROXY);
    private BufferedInputStream input;
    private OutputStream output;

    /*
     * Direct loopback connection, no proxy, 5 s connect and 20 s read
     * timeout. MailTask can close the socket concurrently to abort a
     * blocked read.
     */
    void connect(Service service) throws IOException {
        var address = InetAddress.getByAddress(new byte[] {127, 0, 0, 1});
        socket.connect(new InetSocketAddress(address, service.port), 5000);
        socket.setSoTimeout(20000);
        input = new BufferedInputStream(socket.getInputStream());
        output = socket.getOutputStream();
    }

    @Override
    public void close() throws IOException {
        socket.close();
    }

    /*
     * Read one CRLF-terminated reply line of at most 2048 characters.
     * A NUL or bare LF fails the operation; server diagnostics never
     * reach UI or logs.
     */
    private String line() throws IOException {
        StringBuilder text = new StringBuilder();
        while (text.length() <= 2048) {
            int c = input.read();
            if (c == '\r') {
                require(input.read() == '\n');
                return text.toString();
            }
            require(c > 0 && c != '\n');
            text.append((char) c);
        }
        throw new IOException();
    }

    private void send(String data) throws IOException {
        task.check();
        output.write(data.getBytes(StandardCharsets.US_ASCII));
    }

    private String pop() throws IOException {
        String reply = line();
        require(reply.equals("+OK") || reply.startsWith("+OK "));
        return reply;
    }

    /*
     * Printable ASCII, 1..128 characters, returned in a buffer the
     * caller must clear after use. The value is never logged.
     */
    static byte[] password(CharSequence value) throws IOException {
        require(value.length() > 0 && value.length() <= 128);
        for (int i = 0; i < value.length(); i++)
            require(value.charAt(i) >= 32 && value.charAt(i) <= 126);
        byte[] bytes = new byte[value.length()];
        for (int i = 0; i < bytes.length; i++)
            bytes[i] = (byte) value.charAt(i);
        return bytes;
    }

    private static int number(String value) throws IOException {
        require(value.matches("[0-9]{1,9}"));
        return Integer.parseInt(value);
    }

    /*
     * Zero selects the newest message in this POP3 session. LIST limits
     * the size to MailMessage.LIMIT, RETR unstuffs leading dots, and
     * QUIT is sent only after the complete message was accepted.
     */
    MailMessage read(String name, byte[] password, int index) throws IOException {
        require(MailMessage.account(name) && index >= 0);
        pop();
        send("USER " + name + "\r\n");
        pop();
        send("PASS ");
        task.check();
        output.write(password);
        send("\r\n");
        pop();
        send("STAT\r\n");
        var stat = pop().split(" ", 3);
        require(stat.length >= 2);
        int count = number(stat[1]);
        if (count == 0)
            return null;
        if (index == 0)
            index = count;
        require(index <= count);
        send("LIST " + index + "\r\n");
        var list = pop().split(" ", 4);
        require(list.length >= 3 && number(list[1]) == index);
        int size = number(list[2]);
        require(size > 0 && size <= MailMessage.LIMIT);
        send("RETR " + index + "\r\n");
        pop();
        StringBuilder data = new StringBuilder();
        for (;;) {
            String row = line();
            if (row.equals("."))
                break;
            if (row.startsWith(".")) {
                require(row.startsWith(".."));
                row = row.substring(1);
            }
            require(data.length() + row.length() + 2 <= MailMessage.LIMIT);
            data.append(row).append("\r\n");
        }
        send("QUIT\r\n");
        return MailMessage.parse(data.toString());
    }

    /*
     * Consume one SMTP or POP3 reply, including at most 31 '-'
     * continued lines. Every continuation repeats the same reply code.
     */
    private void expect(String code) throws IOException {
        for (int i = 0; i < 32; ++i) {
            String reply = line();
            require(reply.startsWith(code));
            if (reply.length() == 3 || reply.charAt(3) == ' ')
                return;
            require(reply.charAt(3) == '-');
        }
        throw new IOException();
    }

    /*
     * Submit one message, never retrying an ambiguous submission: after
     * DATA or the final dot the server may have accepted it even if the
     * reply fails. The AUTH LOGIN password response is scrubbed in
     * finally and only sent to the loopback tunnel.
     */
    void submit(String name, byte[] password, String to, String subject, String body, byte[] file)
            throws IOException {
        String draft = MailMessage.compose(name, to, subject, body, file);
        expect("220");
        send("EHLO localhost\r\n");
        expect("250");
        send("AUTH LOGIN\r\n");
        expect("334");
        send(Base64.getEncoder().encodeToString(name.getBytes(StandardCharsets.US_ASCII)) + "\r\n");
        expect("334");
        byte[] encoded = Base64.getEncoder().encode(password);
        try {
            task.check();
            output.write(encoded);
        } finally {
            Arrays.fill(encoded, (byte) 0);
        }
        send("\r\n");
        expect("235");
        send("MAIL FROM:<" + name + "@mail.i2p>\r\n");
        expect("250");
        send("RCPT TO:<" + to + "@mail.i2p>\r\n");
        expect("250");
        send("DATA\r\n");
        expect("354");
        send(draft);
        send(".\r\n");
        expect("250");
    }
}
