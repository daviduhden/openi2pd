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
import static org.junit.Assert.assertTrue;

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
    public void htmlProjectionIsPlainTextAndNeverActive() throws Exception {
        String wire = "Content-Type: text/html; charset=UTF-8\r\n\r\n"
                + "<p>A &amp; B</p><a href='https://invalid/'>link</a><br>"
                + "<script>secret()</script><a href='javascript:alert(1)'>bad</a>"
                + "<img src='https://remote.example/x'>";
        var mail = MailMessage.parse(wire);
        assertEquals("A & B\nlink [https://invalid/]\nbad", mail.body);
        String preferred = "Content-Type: multipart/alternative; boundary=z\r\n\r\n--z\r\n"
                + "Content-Type: text/html\r\n\r\n<b>html</b>\r\n"
                + "--z\r\nContent-Type: text/plain\r\n\r\nplain\r\n--z--\r\n";
        assertEquals("plain", MailMessage.parse(preferred).body);
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Type: text/html\r\n\r\n<script>unclosed"));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Type: text/html\r\n\r\n<a href=\"unfinished>"));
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
    public void attachmentPreviewPreservesBytesAndCompleteCharacters() throws Exception {
        String original = "x".repeat(4095) + "🌐\r\nsegunda línea\n";
        byte[] file = original.getBytes(StandardCharsets.UTF_8);
        String text = MailMessage.validate(file);
        assertEquals(2, MailMessage.pageCount(text));
        assertEquals(original.replace("\r\n", "\n"),
                MailMessage.page(text, 0) + MailMessage.page(text, 1));
        assertTrue(MailMessage.page(text, 1).startsWith("🌐"));
        assertArrayEquals(original.getBytes(StandardCharsets.UTF_8), file);
        assertThrows(IllegalArgumentException.class, () -> MailMessage.page(text, -1));
        assertThrows(IOException.class, () -> MailMessage.validate(
                "first\rsecond".getBytes(StandardCharsets.UTF_8)));
        assertEquals("first second", MailMessage.safe("first\rsecond", true));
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
    public void localAccountNamesAreBoundedAsciiAndCannotInjectAnOperand() {
        assertTrue(MailMessage.account("abc.123-A_B"));
        assertTrue(MailMessage.account("x".repeat(64)));
        for (String invalid : new String[] {null, "", ".a", "a.", "a..b", "a@external.test",
                     "a\r\nQUIT", "ac count", "a\t", "x".repeat(65), "é", "Ａ"})
            assertFalse(MailMessage.account(invalid));
    }

    @Test
    public void blindCopiesOnlyEnterTheEnvelopeAndAllAddressesAreDistinct() throws Exception {
        var draft = MailMessage.prepare("a", "One, two@MAIL.i2p", "three", "four", "test",
                "body", null);
        assertEquals(4, draft.recipients.size());
        assertTrue(draft.data.contains("To: <One@mail.i2p>,\r\n <two@mail.i2p>\r\n"));
        assertTrue(draft.data.contains("Cc: <three@mail.i2p>\r\n"));
        assertFalse(draft.data.contains("four"));
        assertFalse(draft.data.contains("Bcc:"));
        assertThrows(UnsupportedOperationException.class, () -> draft.recipients.add("x"));
        var blind = MailMessage.prepare("a", "", "", "only", "s", "b", null);
        assertFalse(blind.data.contains("only@mail.i2p"));
        for (String invalid : new String[] {"one", "TWO@mail.i2p", "b,", "b,,c", "a@external.test",
                     "b\r\nCc: e", "a@b@mail.i2p", " b\n", "<a@mail.i2p>"})
            assertThrows(IOException.class, () -> MailMessage.prepare(
                    "a", "one", "two", invalid, "s", "body", null));
        var many = new StringBuilder("acct0");
        for (int i = 1; i < MailMessage.RECIPIENTS; ++i)
            many.append(",acct").append(i);
        assertEquals(MailMessage.RECIPIENTS, MailMessage.prepare(
                "a", many.toString(), "", "", "s", "b", null).recipients.size());
        assertThrows(IOException.class, () -> MailMessage.prepare(
                "a", many.toString(), "", "extra", "s", "b", null));
    }

    @Test
    public void foldedWordsAndMessagePagesPreserveCompleteUnicodeScalars() throws Exception {
        String title = "a".repeat(38) + "🌐" + "主题".repeat(75);
        String body = "a".repeat(4095) + "🌐" + "привет";
        String wire = MailMessage.compose("from", "to", title, body, null);
        var mail = MailMessage.parse(wire);
        assertEquals(title, mail.subject);
        assertEquals(2, mail.pageCount());
        assertEquals(body, mail.page(0) + mail.page(1));
        assertTrue(mail.page(1).startsWith("🌐"));
        assertThrows(IllegalArgumentException.class, () -> mail.page(2));
        assertThrows(IOException.class, () -> MailMessage.compose(
                "a", "b", "题".repeat(171), "ok", null));
        assertThrows(IOException.class, () -> MailMessage.compose("a", "b", "s", "\ud800", null));
        assertThrows(IOException.class, () -> MailMessage.compose(
                "a", "b", "s", "text\udb40\udc01", null));
        String heading = "Subject: =?UTF-8?Q?caf=C3=A9_?=\r\n =?UTF-8?B?5LiW55WM?=\r\n";
        String text = "Content-Type: text/plain; charset=\"iso-8859-1\"\r\n"
                + "Content-Transfer-Encoding: quoted-printable\r\n\r\ncaf=E9";
        var mixed = MailMessage.parse(heading + text);
        assertEquals("café 世界", mixed.subject);
        assertEquals("café", mixed.body);
        assertThrows(IOException.class, () -> MailMessage.parse(text.replace("iso-8859-1", "utf-8")));
    }

    @Test
    public void continuedRfc2231FilenameIsAcceptedForNamedAttachment() throws Exception {
        String wire = "Content-Type: application/octet-stream\r\n"
                + "Content-Disposition: attachment;\r\n filename*0*=UTF-8''safe; filename*1*=.txt\r\n"
                + "Content-Transfer-Encoding: base64\r\n\r\nc2FmZQ==\r\n";
        var mail = MailMessage.parse(wire);
        assertArrayEquals("safe".getBytes(StandardCharsets.UTF_8), mail.attachment);
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Disposition: attachment; filename*=UTF-8''a; filename*0=b\r\n\r\nx"));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Disposition: attachment; filename*0=a; filename*2=b\r\n\r\nx"));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Disposition: attachment; filename*0=a; filename*1*=b\r\n\r\nx"));
    }

    @Test
    public void emptyMessagesAndDuplicateVisibleFieldHeadersAreBounded() throws Exception {
        assertTrue(MailMessage.parse("").body.isEmpty());
        var headerOnly = MailMessage.parse("Subject: empty\r\nContent-Type: text/plain\r\n\r\n");
        assertEquals("empty", headerOnly.subject);
        assertTrue(headerOnly.body.isEmpty());
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Type: text/html\r\n\r\n<object>hidden</object>"));
        var alternative = MailMessage.parse("Content-Type: multipart/alternative; boundary=z\r\n\r\n"
                + "--z\r\nContent-Type: text/html\r\n\r\n<b>keep</b>\r\n"
                + "--z\r\nContent-Type: text/plain\r\n\r\n\r\n--z--\r\n");
        assertEquals("keep", alternative.body);
        assertThrows(IOException.class, () -> MailMessage.parse(
                "From: a@mail.i2p\r\nTo: b@mail.i2p\r\nTo: c@mail.i2p\r\n\r\nbody"));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "From: a@mail.i2p\r\nCc: b@mail.i2p\r\nCc: c@mail.i2p\r\n\r\nbody"));
    }

    @Test
    public void digestDefaultsKeepEncapsulatedMailOutOfReplies() throws Exception {
        String prefix = "From: author@mail.i2p\r\nContent-Type: multipart/digest;"
                + " boundary=\"digest parts\"\r\n\r\n--digest parts\r\n";
        String hidden = "\r\nFrom: enclosed@mail.i2p\r\nSubject: enclosed\r\n\r\nprivate\r\n";
        String visible = "--digest parts\r\nContent-Type: text/plain\r\n\r\nsummary\r\n";
        String end = "--digest parts--\r\n";
        for (String part : new String[] {hidden, "Content-Description: message\r\n" + hidden}) {
            assertThrows(IOException.class, () -> MailMessage.parse(prefix + part + end));
            var message = MailMessage.parse(prefix + part + visible + end);
            assertEquals("summary", message.body);
            assertEquals("author", message.replyAccount);
            assertEquals("\n\n> summary", MailDraft.quote("reader", message, true).body());
            assertNull(message.attachment);
        }
        String mixed = prefix.replace("multipart/digest", "multipart/mixed")
                + "\r\nordinary text\r\n" + end;
        assertEquals("ordinary text", MailMessage.parse(mixed).body);
        for (String encoding : new String[] {"base64", "quoted-printable", "invalid"})
            assertThrows(IOException.class, () -> MailMessage.parse(
                    "Content-Transfer-Encoding: " + encoding + "\r\n" + mixed));
    }

    @Test
    public void namedPartsStayOutOfTheBodyAndReplies() throws Exception {
        byte[] file = "safe".getBytes(StandardCharsets.UTF_8);
        String wire = MailMessage.compose("author", "reader", "hi", "text", file)
                .replace("attachment; filename=", "inline; filename=")
                .replace("boundary=mail-part", "note=\"a;boundary=fake\"; boundary=mail-part")
                .replace("--mail-part\r\n", "--mail-part \t\r\n");
        var mail = MailMessage.parse(wire);
        assertEquals("text", mail.body);
        assertArrayEquals(file, mail.attachment);
        var reply = MailDraft.quote("reader", mail, true);
        assertEquals("author", reply.to());
        assertEquals("\n\n> text", reply.body());
        assertNull(reply.file());
        assertTrue(reply.bcc().isEmpty());
        var forward = MailDraft.quote("reader", mail, false);
        assertTrue(forward.to().isEmpty());
        assertNull(forward.file());
        assertThrows(IOException.class, () -> MailMessage.parse(
                wire.replace("boundary=mail-part", "boundary=x; boundary=mail-part")));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Transfer-Encoding: base64\r\n\r\nZh=="));
        var named = MailMessage.parse("Content-Type: text/plain; name=first\r\n\r\nfile\r\n");
        assertTrue(named.body.isEmpty());
        assertArrayEquals("file\r\n".getBytes(StandardCharsets.UTF_8), named.attachment);
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Type: text/plain; name=first\r\n\r\n<html>\r\n"));
        assertThrows(IOException.class, () -> MailMessage.parse(
                "From: one@mail.i2p\r\nFrom: two@mail.i2p\r\n\r\nbody"));
    }

    @Test
    public void unixOctetStreamFilesRequireExplicitDispositionAndTheSameTextLimits() throws Exception {
        String header = "Content-Type: application/octet-stream\r\n"
                + "Content-Disposition: attachment;\r\n filename=\"attachment.bin\";\r\n"
                + " filename*=UTF-8''%2Ftmp%2Fignored.txt\r\nContent-Transfer-Encoding: base64\r\n\r\n";
        String prefix = "Content-Type: multipart/mixed; boundary=\"=_mixed_part\"\r\n\r\n"
                + "--=_mixed_part\r\nContent-Type: text/plain; charset=UTF-8\r\n"
                + "Content-Transfer-Encoding: base64\r\n\r\ndGV4dA==\r\n--=_mixed_part\r\n";
        String suffix = "\r\n--=_mixed_part--\r\n";
        var mail = MailMessage.parse(prefix + header + "c2FmZQ==" + suffix);
        assertEquals("text", mail.body);
        assertArrayEquals("safe".getBytes(StandardCharsets.UTF_8), mail.attachment);
        for (String part : new String[] {header.replace("attachment;", "inline;") + "c2FmZQ==",
                     header.replace("base64", "7bit") + "safe", header + "/w==", header + "AA==",
                     header + "PGh0bWw+", header + "YWFh".repeat(22000)}) {
            var refused = MailMessage.parse(prefix + part + suffix);
            assertNull(refused.attachment);
            assertEquals("text", refused.body);
        }
        assertThrows(IOException.class, () -> MailMessage.parse(
                "Content-Type: application/octet-stream\r\nContent-Transfer-Encoding: base64\r\n"
                + "\r\nc2FmZQ=="));
    }

    @Test
    public void replyAllUsesOnlyVisibleCompleteLocalRecipients() throws Exception {
        var mail = MailMessage.parse(
                "From: sender@mail.i2p\r\nTo: reader@mail.i2p, other@mail.i2p\r\n"
                + "Cc: third@mail.i2p, OTHER@mail.i2p\r\n\r\nbody");
        var all = MailDraft.quoteAll("reader", mail);
        assertEquals("sender", all.to());
        assertEquals("other, third", all.cc());
        assertEquals("Re: ", all.title());
        assertEquals("\n\n> body", all.body());
        var absent = MailMessage.parse(
                "From: sender@mail.i2p\r\nTo: other@mail.i2p\r\n\r\nbody");
        assertThrows(IOException.class, () -> MailDraft.quoteAll("reader", absent));
        var ambiguous = MailMessage.parse(
                "From: sender@mail.i2p\r\nTo: reader@mail.i2p, bad@external.test\r\n\r\nbody");
        assertThrows(IOException.class, () -> MailDraft.quoteAll("reader", ambiguous));
        var self = MailMessage.parse(
                "From: reader@mail.i2p\r\nTo: reader@mail.i2p\r\n\r\nbody");
        assertThrows(IOException.class, () -> MailDraft.quoteAll("reader", self));
    }

    @Test
    public void onlyAnExactRawLocalAddressCanSuggestAReply() throws Exception {
        for (String invalid : new String[] {"<a@external.test>", "a@mail.i2p, b@mail.i2p",
                     "b <a@mail.i2p>", "=?UTF-8?Q?a=40mail.i2p?=", "a <a@mail.i2p> trailing"}) {
            var mail = MailMessage.parse(
                    "From: sender@mail.i2p\r\nReply-To: " + invalid + "\r\n\r\nok");
            assertTrue(mail.replyAccount.isEmpty());
        }
        var mail = MailMessage.parse(
                "From: sender@mail.i2p\r\nReply-To: other <other@mail.i2p>\r\n\r\nok");
        assertEquals("other", mail.replyAccount);
        mail.body = "x".repeat(MailMessage.BODY_LIMIT);
        assertThrows(IOException.class, () -> MailDraft.quote("reader", mail, true));
    }

    @Test
    public void mailRequiresTheExpectedRouteAndExactListenerGeneration() {
        assertEquals("mail 7660 110 pop.postman.i2p", MailClient.Service.READ.route.encode());
        assertEquals("mail 7659 25 smtp.postman.i2p", MailClient.Service.SEND.route.encode());
        String ticket = "ab".repeat(16);
        assertTrue(ApplicationRoute.ticket(ticket));
        for (String invalid : new String[] {null, "", "unavailable", ticket.substring(1),
                     ticket + "\n", "AA".repeat(16), "tunnel.service=" + ticket})
            assertFalse(ApplicationRoute.ticket(invalid));
    }

    @Test
    public void rejectAmbiguousRouteArgumentsAtBinderAdmission() {
        var op = RouterControlOp.TUNNEL_ADMIN;
        for (String valid : new String[] {"irc 1024 0 test.i2p", "mail 65535 65535 x.y.i2p",
                     "mail 7660 110 " + "a".repeat(52) + ".b32.i2p"}) {
            String[] args = {"app-route", valid};
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, args));
            assertNull(RouterControlOp.decode(op.code, 1, 0, args));
        }
        for (String invalid : new String[] {"smtp 7660 110 a.i2p", "mail 0 25 a.i2p",
                     "mail 7660 -1 test.i2p", "irc 65536 0 test.i2p", "irc 07660 0 test.i2p",
                     "mail 7659 25 domain.test", "mail 7659 25 .i2p", "irc 1024 1 host.i2p other",
                     "irc 1024 0 router.i2p", "mail 7660 110 " + "b".repeat(52) + ".b32.i2p"})
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"app-route", invalid}));
    }
}
