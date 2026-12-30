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
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.Socket;

/**
 * One socket per operation. The owning task enforces the deadline.
 *
 * <p>The protocol receives the streams only after checking the exact
 * running tunnel on both sides of numeric loopback connect. A saved
 * generation restricts reuse of a mailbox selection. It never grants
 * access by itself.</p>
 */
final class MailClient implements Closeable {
    /*
     * SMTP submission uses local port 7659 and POP3 uses 7660. The
     * ticket identifies the running client service that must stay
     * stable across connect.
     */
    enum Service {
        READ(7660, 110, "pop.postman.i2p"),
        SEND(7659, 25, "smtp.postman.i2p");
        final int port;
        final ApplicationRoute route;
        Service(int port, int remote, String destination) {
            this.port = port;
            route = new ApplicationRoute("mail", port, remote, destination);
        }
    }

    private final Socket socket = new Socket(Proxy.NO_PROXY);

    MailWire connect(Service service, String expected, ApplicationRoute.Lookup lookup,
            MailWire.Check check) throws IOException {
        String ticket = ApplicationRoute.checkedRoute(lookup, expected, () -> {
            check.run();
            var address = InetAddress.getByAddress(new byte[] {127, 0, 0, 1});
            socket.connect(new InetSocketAddress(address, service.port), 5000);
            socket.setSoTimeout(20000);
        });
        check.run();
        return new MailWire(service, ticket, new BufferedInputStream(socket.getInputStream()),
                socket.getOutputStream(), check);
    }

    @Override
    public void close() throws IOException {
        socket.close();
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
}
