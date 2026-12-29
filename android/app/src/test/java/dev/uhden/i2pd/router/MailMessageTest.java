/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import org.junit.Test;

/** Pure protocol and attachment fixtures. No socket or Android provider. */
public final class MailMessageTest {
    @Test
    public void multipartRoundTripAndUntrustedFields() throws Exception {
        byte[] file = "hello\n".getBytes(StandardCharsets.UTF_8);
        var wire = MailMessage.compose("alice", "bob", "主题", "привет\nmundo", file);
        var mail = MailMessage.parse(wire);
        assertEquals("主题", mail.subject);
        assertEquals("привет\nmundo", mail.body);
        assertArrayEquals(file, mail.attachment);
        assertFalse(MailMessage.account("bob@invalid"));
        assertThrows(
                IOException.class, () -> MailMessage.compose("a", "b", "x\r\nTo: c", "ok", null));
        assertThrows(IOException.class,
                () -> MailMessage.parse(wire.substring(0, wire.lastIndexOf("--mail-part"))));
        assertThrows(IOException.class,
                () -> MailMessage.parse(wire.replace("boundary=mail-part", "boundary=x")));
        assertThrows(IOException.class, () -> MailMessage.parse("x".repeat(MailMessage.LIMIT + 1)));
    }

    @Test
    public void noHtmlFallbackOrRemoteAttachments() throws Exception {
        String html = "Content-Type: text/html\r\n\r\n<img src=\"http://invalid/\">";
        assertThrows(IOException.class, () -> MailMessage.parse(html));
        String multipart = "Content-Type: multipart/alternative; boundary=Z\r\n\r\n--Z\r\n" + html
                + ("\r\n--Z\r\nContent-Type: text/plain\r\nContent-Transfer-Encoding: "
                        + "quoted-printable\r\n")
                + "\r\nhello=20there=1B\r\n--Z--\r\n";
        var mail = MailMessage.parse(multipart);
        assertEquals("hello there ", mail.body);
        assertNull(mail.attachment);
        assertThrows(IOException.class, () -> MailMessage.parse(multipart.replace("=1B", "=XX")));
        assertThrows(IOException.class,
                ()
                        -> MailMessage.parse("Content-Type: multipart/mixed; boundary=z\r\n\r\n"
                                + "--z\r\nContent-Type: text/plain\r\n\r\nok\r\n".repeat(32)
                                + "--z--\r\n"));
    }

    @Test
    public void oneBoundedTextDocument() throws Exception {
        byte[] text = new byte[MailMessage.ATTACHMENT];
        Arrays.fill(text, (byte) 'a');
        assertArrayEquals(text, MailMessage.readAttachment(new ByteArrayInputStream(text)));
        assertThrows(IOException.class,
                ()
                        -> MailMessage.readAttachment(
                                new ByteArrayInputStream(Arrays.copyOf(text, text.length + 1))));
        assertThrows(IOException.class, () -> MailMessage.validate(new byte[0]));
        assertThrows(IOException.class, () -> MailMessage.validate(new byte[] {(byte) 0xff}));
        assertThrows(IOException.class, () -> MailMessage.validate(new byte[] {'a', 0}));
        assertThrows(IOException.class,
                () -> MailMessage.validate("<html>".getBytes(StandardCharsets.UTF_8)));
        assertThrows(IOException.class, () -> MailClient.password("a\n"));
        assertThrows(IOException.class, () -> MailClient.password("a".repeat(129)));
    }

    @Test
    public void malformedReadCannotTerminateAValidAttachmentPrefix() {
        var input = new ByteArrayInputStream(new byte[] {'a'}) {
            @Override
            public synchronized int read(byte[] bytes, int offset, int length) {
                return available() == 0 ? -2 : super.read(bytes, offset, length);
            }
        };
        assertThrows(IOException.class, () -> MailMessage.readAttachment(input));
    }

    @Test
    public void missingStoppedOrWrongListenerCannotAuthorizeMail() {
        var read = MailClient.Service.READ;
        String ticket = "ab".repeat(16);
        String page =
                "offset=0\ntotal=1\ntunnel.service=pop|client|1|127.0.0.1:7660||" + ticket + "|1\n";
        assertEquals(ticket, read.ticket(RuntimeAdminPolicy.inventory(page, 0)));
        assertNull(read.ticket(null));
        assertNull(MailClient.Service.SEND.ticket(RuntimeAdminPolicy.inventory(page, 0)));
        assertNull(
                read.ticket(RuntimeAdminPolicy.inventory(page.replace("client|1", "client|0"), 0)));
        assertNull(read.ticket(RuntimeAdminPolicy.inventory(page.replace("client", "server"), 0)));
        assertNull(
                read.ticket(RuntimeAdminPolicy.inventory(page.replace("127.0.0.1", "0.0.0.0"), 0)));
    }
}
