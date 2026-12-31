/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: scripted POP3 and SMTP conversations.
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
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicInteger;

import org.junit.Test;

/** Synthetic streams only. No router, sockets or real accounts. */
public final class MailProtocolTest {
    private static final String TICKET = "ab".repeat(16);
    private static final String REPLACEMENT = "cd".repeat(16);
    private static final String OK = "+OK\r\n";
    private static final String LOGIN = OK + OK + OK;
    private static final String CAPA = OK + OK + "UIDL\r\nTOP\r\n.\r\n" + OK + OK;
    private static final String HEAD = "Subject: synthetic\r\n\r\n";
    private static final String BODY = HEAD + ".first\r\n";
    private static final String RETR = OK + HEAD + "..first\r\n.\r\n";
    private static final String STAT = "+OK 1 " + BODY.length() + "\r\n";
    private static final String MAILBOX = CAPA + STAT + OK + "1 " + BODY.length() + "\r\n.\r\n"
            + OK + "1 id-1\r\n.\r\n" + OK + HEAD + ".\r\n" + OK;
    private static final String ESMTP = "220 ready\r\n250-host\r\n250-AUTH PLAIN LOGIN\r\n"
            + "250 SIZE 262144\r\n";
    private static final String CHALLENGES = "334 VXNlcm5hbWU6\r\n334 UGFzc3dvcmQ6\r\n";
    private static final String ENVELOPE = "235 ok\r\n250 sender\r\n250 ok\r\n250 ok\r\n250 ok\r\n";

    // Drop credential operands before recording any command. Retain
    // references to AUTH scratch buffers only to check their erasure.
    private static final class Peer extends OutputStream {
        private final ArrayList<String> commands = new ArrayList<>();
        private final ArrayList<byte[]> auth = new ArrayList<>();
        private boolean password;
        private int authRemaining;
        private String message;

        MailWire wire(MailClient.Service service, String ticket, String replies) {
            return new MailWire(service, ticket,
                    new ByteArrayInputStream(replies.getBytes(StandardCharsets.ISO_8859_1)),
                    this, () -> {});
        }

        MailWire pop(String replies) {
            return wire(MailClient.Service.READ, TICKET, replies);
        }

        MailWire smtp(String replies) {
            return wire(MailClient.Service.SEND, TICKET, replies);
        }

        @Override
        public void write(int value) {
            throw new AssertionError();
        }

        @Override
        public void write(byte[] bytes) {
            if (password) {
                password = false;
                return;
            }
            if (authRemaining > 0 && bytes.length > 3 && bytes[0] != '*') {
                auth.add(bytes);
                --authRemaining;
                return;
            }
            String command = new String(bytes, StandardCharsets.US_ASCII);
            if (command.equals("\r\n"))
                return;
            if (command.startsWith("Date: ")) {
                message = command;
                commands.add("MESSAGE");
                return;
            }
            password = command.equals("PASS ");
            if (command.equals("AUTH LOGIN\r\n"))
                authRemaining = 2;
            else if (command.equals("AUTH PLAIN\r\n"))
                authRemaining = 1;
            commands.add(command.trim());
        }

        boolean has(String command) {
            return commands.contains(command);
        }

        void credentials(int count) {
            assertEquals(count, auth.size());
            for (byte[] bytes : auth)
                assertTrue(Arrays.equals(bytes, new byte[bytes.length]));
        }
    }

    private static byte[] secret() {
        return new byte[] {65, 66};
    }

    private static MailMessage.Submission draft() throws IOException {
        return MailMessage.prepare("fixture", "one", "two@mail.i2p", "blind", "主题", "text", null);
    }

    @Test
    public void routeCheckedOnBothSidesOfConnectAndAgainstTheBorrowedGeneration() throws Exception {
        var calls = new AtomicInteger();
        var connections = new AtomicInteger();
        assertThrows(IOException.class, () -> ApplicationRoute.checkedRoute(
                () -> null, null, connections::incrementAndGet));
        assertThrows(IOException.class, () -> ApplicationRoute.checkedRoute(
                () -> REPLACEMENT, TICKET, connections::incrementAndGet));
        assertEquals(0, connections.get());
        assertThrows(IOException.class, () -> ApplicationRoute.checkedRoute(
                () -> calls.getAndIncrement() == 0 ? TICKET : REPLACEMENT, TICKET,
                connections::incrementAndGet));
        assertEquals(1, connections.get());
        assertEquals(2, calls.get());
        assertEquals(TICKET, ApplicationRoute.checkedRoute(() -> TICKET, TICKET, connections::incrementAndGet));
    }

    @Test
    public void smtpChecksCapabilitiesSizeAndBothEmptyChallengeForms() throws Exception {
        for (String challenges : new String[] {CHALLENGES, "334 \r\n334\r\n", "334\r\n334 \r\n"}) {
            var peer = new Peer();
            var draft = draft();
            var attempt = new MailSmtp();
            byte[] password = secret();
            attempt.submit(peer.smtp(ESMTP + challenges + ENVELOPE + "354 ready\r\n250 accepted\r\n"),
                    draft, password);
            assertTrue(Arrays.equals(password, new byte[password.length]));
            assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
            peer.credentials(2);
            assertTrue(peer.has("MAIL FROM:<fixture@mail.i2p> SIZE=" + draft.data.length()));
            assertTrue(peer.has("RCPT TO:<blind@mail.i2p>"));
            assertFalse(peer.message.contains("blind"));
            assertFalse(peer.message.contains("Bcc:"));
            assertEquals("主题", MailMessage.parse(peer.message).subject);
            assertTrue(peer.has("QUIT"));
        }
    }

    @Test
    public void smtpAuthenticatesPlainWhenLoginIsNotAdvertised() throws Exception {
        var peer = new Peer();
        var attempt = new MailSmtp();
        var draft = draft();
        String plain = "220 ready\r\n250-host\r\n250 AUTH PLAIN\r\n334 \r\n"
                + "235 ok\r\n250 sender\r\n250 ok\r\n250 ok\r\n250 ok\r\n354 ready\r\n250 accepted\r\n";
        attempt.submit(peer.smtp(plain), draft, secret());
        assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
        assertTrue(peer.has("AUTH PLAIN"));
        peer.credentials(1);
        assertTrue(peer.has("MAIL FROM:<fixture@mail.i2p>"));
    }

    @Test
    public void smtpAcceptsForwardingAndUnverifiedRecipientReplies() throws Exception {
        var peer = new Peer();
        var attempt = new MailSmtp();
        String replies = "220 ready\r\n250-host\r\n250 AUTH PLAIN\r\n334 \r\n235 ok\r\n250 sender\r\n"
                + "251 forwarded\r\n252 unverified\r\n354 ready\r\n250 accepted\r\n221 bye\r\n";
        attempt.submit(peer.smtp(replies), MailMessage.prepare("fixture", "one, two", "", "", "s", "b", null),
                secret());
        assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
        assertTrue(peer.has("RCPT TO:<one@mail.i2p>") && peer.has("RCPT TO:<two@mail.i2p>"));
    }

    @Test
    public void senderOnlyDeclaresSizeWhenAdvertised() throws Exception {
        for (String extension : new String[] {"", "250-SIZE\r\n", "250-SIZE 0\r\n",
                     "250-SIZE 18446744073709551615\r\n"}) {
            var peer = new Peer();
            var attempt = new MailSmtp();
            var draft = draft();
            String hello = "220\r\n250-host\r\n250-AUTH=LOGIN\r\n" + extension
                    + "250 aUtH plain LoGiN\r\n";
            attempt.submit(peer.smtp(hello + CHALLENGES + ENVELOPE + "354\r\n250\r\n221\r\n"),
                    draft, secret());
            assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
            assertTrue(peer.has("MAIL FROM:<fixture@mail.i2p>"
                    + (extension.isEmpty() ? "" : " SIZE=" + draft.data.length())));
        }
    }

    @Test
    public void reviewedMimeSurvivesSubmissionHeaderScanAndRetrieval() throws Exception {
        var sender = new Peer();
        var draft = new MailDraft("fixture", "one", "two", "blind", "检查邮件",
                "línea\n.строка", "文字\r\n".getBytes(StandardCharsets.UTF_8));
        var attempt = new MailSmtp();
        attempt.submit(sender.smtp(ESMTP + CHALLENGES + ENVELOPE + "354\r\n250\r\n221\r\n"),
                draft.prepare(), secret());
        assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
        assertTrue(sender.has("RCPT TO:<blind@mail.i2p>"));
        String data = sender.message;
        assertFalse(data.contains("blind"));
        assertFalse(data.contains("Bcc:"));
        String stat = "+OK 1 " + data.length() + "\r\n";
        String head = data.substring(0, data.indexOf("\r\n\r\n") + 4);
        var receiver = new Peer();
        String listing = CAPA + stat + OK + "1 " + data.length() + "\r\n.\r\n" + OK
                + "1 receipt\r\n.\r\n" + OK + head + ".\r\n" + OK;
        var inbox = MailInbox.list(receiver.pop(listing), "one", secret(), null, 0);
        assertEquals(draft.title(), inbox.rows.get(0).preview().subject());
        assertFalse(receiver.has("RETR 1"));
        String retrieval = CAPA + stat + "+OK 1 receipt\r\n" + stat + OK + data + ".\r\n" + OK;
        var mail = MailInbox.read(receiver.pop(retrieval), "one", secret(), 1, inbox);
        assertEquals(draft.title(), mail.subject);
        assertEquals(draft.body(), mail.body);
        assertArrayEquals(draft.file(), mail.attachment);
        var reply = MailDraft.quote("one", mail, true);
        assertEquals("fixture", reply.to());
        assertTrue(reply.cc().isEmpty() && reply.bcc().isEmpty());
        assertNull(reply.file());
    }

    @Test
    public void cancellationDistinguishesUnsentUncertainAndAccepted() throws Exception {
        for (String after : new String[] {"DATA", "MESSAGE", ".", "QUIT"}) {
            var peer = new Peer();
            var attempt = new MailSmtp();
            String replies = ESMTP + CHALLENGES + ENVELOPE + "354\r\n250\r\n221\r\n";
            var wire = new MailWire(MailClient.Service.SEND, TICKET,
                    new ByteArrayInputStream(replies.getBytes(StandardCharsets.US_ASCII)), peer,
                    () -> {
                        if (peer.has(after)) {
                            attempt.finish();
                            throw new IOException();
                        }
                    });
            if (after.equals("QUIT")) {
                attempt.submit(wire, draft(), secret());
                assertEquals(MailSmtp.Result.ACCEPTED, attempt.finish());
            } else {
                assertThrows(IOException.class, () -> attempt.submit(wire, draft(), secret()));
                assertEquals(after.equals("DATA") ? MailSmtp.Result.NOT_SENT : MailSmtp.Result.UNKNOWN,
                        attempt.finish());
            }
            assertEquals(!after.equals("DATA"), peer.has("MESSAGE"));
            assertEquals(after.equals(".") || after.equals("QUIT"), peer.has("."));
        }
    }

    @Test
    public void capabilityFailureNeverStartsAuthentication() throws Exception {
        for (String reply : new String[] {"250 AUTH LOGIN", "250-host\r\n250 AUTH=LOGIN",
                     "250-host\r\n250 AUTH=PLAIN", "250-host\r\n250 AUTH LOGIN-PLUS",
                     "250-host\r\n250-AUTH LOGIN\r\n250 AUTH LOGIN",
                     "250-host\r\n250-SIZE 1\r\n250 AUTH LOGIN",
                     "250-host\r\n250-SIZE 0\r\n250-SIZE 1\r\n250 AUTH LOGIN",
                     "250-host\r\n250-SIZE 10x\r\n250 AUTH LOGIN",
                     "250-host\r\n250-SIZE 18446744073709551616\r\n250 AUTH LOGIN",
                     "250-host\r\n250-AUTH LOGIN\r\n251 ok",
                     "250-host\r\n250-AUTH LOGIN\r\n250 " + "x".repeat(507),
                     "250-host\r\n250-AUTH LOGIN\r\n250 x\u007f"}) {
            var peer = new Peer();
            var attempt = new MailSmtp();
            assertThrows(IOException.class, () -> attempt.submit(
                    peer.smtp("220 ready\r\n" + reply + "\r\n"), draft(), secret()));
            assertEquals(MailSmtp.Result.NOT_SENT, attempt.finish());
            assertFalse(peer.has("AUTH LOGIN"));
            assertFalse(peer.has("AUTH PLAIN"));
            peer.credentials(0);
        }
    }

    @Test
    public void badChallengeCancelsBeforeTheCorrespondingOperand() {
        for (String challenge : new String[] {"334-aGk=\r\n334 aGk=", "334 aGk", "334 aGl=",
                     "334 Zh==", "334 x===", "334 **", "334  ", "334\t", "3340"}) {
            for (int step = 0; step < 2; ++step) {
                var peer = new Peer();
                String prefix = step == 0 ? "" : "334 dQ==\r\n";
                assertThrows(IOException.class, () -> new MailSmtp().submit(
                        peer.smtp(ESMTP + prefix + challenge + "\r\n"), draft(), secret()));
                assertTrue(peer.has("*"));
                peer.credentials(step);
            }
        }
    }

    @Test
    public void noPartialSubmissionAndNoReplayAfterData() throws Exception {
        var failed = new Peer();
        var refused = new MailSmtp();
        String early = ESMTP + CHALLENGES + "235\r\n250\r\n250\r\n550 declined\r\n";
        assertThrows(IOException.class, () -> refused.submit(failed.smtp(early), draft(), secret()));
        var replay = new Peer();
        byte[] password = secret();
        assertThrows(IOException.class, () -> refused.submit(replay.smtp(early), draft(), password));
        assertTrue(replay.commands.isEmpty());
        assertTrue(Arrays.equals(password, new byte[password.length]));
        assertEquals(MailSmtp.Result.NOT_SENT, refused.finish());
        assertFalse(failed.has("DATA"));
        for (String reply : new String[] {"", "250-incomplete\r\n", "499 malformed\r\n",
                     "250 bad\u0001\r\n", "354 again\r\n", "450 refused\r\n", "550 refused\r\n"}) {
            var peer = new Peer();
            var attempt = new MailSmtp();
            var wire = peer.smtp(ESMTP + CHALLENGES + ENVELOPE + "354 ready\r\n" + reply);
            if (reply.endsWith("refused\r\n")) {
                attempt.submit(wire, draft(), secret());
                assertEquals(MailSmtp.Result.REJECTED, attempt.finish());
            } else {
                assertThrows(IOException.class, () -> attempt.submit(wire, draft(), secret()));
                assertEquals(MailSmtp.Result.UNKNOWN, attempt.finish());
            }
            assertThrows(IOException.class, () -> attempt.submit(wire, draft(), secret()));
            assertEquals(1, java.util.Collections.frequency(peer.commands, "MESSAGE"));
            assertEquals(1, java.util.Collections.frequency(peer.commands, "."));
        }
    }

    @Test
    public void directReadChecksExactOctetsDotStuffingAndQuitEvenWhenEmpty() throws Exception {
        var empty = new Peer();
        assertNull(MailInbox.read(empty.pop(LOGIN + "+OK 0 0\r\n" + OK), "fixture", secret(), 0, null));
        assertTrue(empty.has("QUIT"));
        assertFalse(empty.has("LIST 1"));
        var peer = new Peer();
        String replies = LOGIN + STAT + STAT + RETR + OK;
        byte[] password = secret();
        var mail = MailInbox.read(peer.pop(replies), "fixture", password, 0, null);
        assertTrue(Arrays.equals(password, new byte[password.length]));
        assertEquals(".first\n", mail.body);
        assertTrue(peer.has("RETR 1"));
        assertTrue(peer.has("QUIT"));
        assertFalse(peer.has("CAPA"));
        for (String invalid : new String[] {LOGIN + "+OK 0 1\r\n" + OK, LOGIN + "+OK 0 0\r\n-ERR\r\n",
                     LOGIN + "+OK 1025 1\r\n", LOGIN + "+OK 1\r\n", LOGIN + "+OK 1 4 extra\r\n",
                     LOGIN + STAT + "+OK 2 " + BODY.length() + "\r\n",
                     replies.replace("..first", ".first"), replies.replace("..first", "..firs"),
                     replies.replace("..first", "..first!"), replies.replace("..first", "..first\n"),
                     LOGIN + STAT + STAT + RETR + "-ERR quit\r\n",
                     LOGIN + STAT + STAT + RETR, LOGIN + STAT + STAT + RETR + "+OK\u007f\r\n"}) {
            assertThrows(IOException.class, () -> MailInbox.read(
                    new Peer().pop(invalid), "fixture", secret(), 0, null));
        }
        for (String stat : new String[] {"+OK 2 1\r\n", "+OK 1 300\r\n"}) {
            var mismatch = new Peer();
            assertThrows(IOException.class, () -> MailInbox.read(
                    mismatch.pop(LOGIN + stat + STAT), "fixture", secret(), 1, null));
            assertFalse(mismatch.has("RETR 1"));
        }
    }

    @Test
    public void scanAndReopenRequireTheSameRouteAccountOrdinalUidAndSize() throws Exception {
        var peer = new Peer();
        var inbox = MailInbox.list(peer.pop(MAILBOX), "fixture", secret(), null, 0);
        assertTrue(inbox.stable());
        assertEquals("synthetic", inbox.rows.get(0).preview().subject());
        assertFalse(inbox.rows.get(0).toString().contains("id-1"));
        assertFalse(inbox.rows.get(0).preview().toString().contains("synthetic"));
        assertTrue(peer.has("TOP 1 0"));
        assertFalse(peer.has("RETR 1"));
        String replies = CAPA + STAT + "+OK 1 id-1\r\n" + STAT + RETR + OK;
        var read = new Peer();
        var mail = MailInbox.read(read.pop(replies), "fixture", secret(), 1, inbox);
        assertTrue(read.has("UIDL 1"));
        assertEquals(".first\n", mail.body);
        for (String stale : new String[] {replies.replace("id-1", "id-2"),
                     replies.replace("1 id-1", "2 id-1"), replies.replace("UIDL\r\n", ""),
                     replies.replace(STAT, "+OK 1 1\r\n"), replies.replace(STAT, "+OK 0 0\r\n")}) {
            var changed = new Peer();
            assertThrows(IOException.class, () -> MailInbox.read(
                    changed.pop(stale), "fixture", secret(), 1, inbox));
            assertFalse(changed.has("RETR 1"));
            if (!stale.contains("UIDL\r\n"))
                assertFalse(changed.has("USER fixture"));
        }
        var unauthorized = new Peer();
        byte[] stale = secret();
        assertThrows(IOException.class, () -> MailInbox.read(unauthorized.pop(replies),
                "other", stale, 1, inbox));
        assertTrue(Arrays.equals(stale, new byte[stale.length]));
        byte[] invalidPage = secret();
        assertThrows(IOException.class, () -> MailInbox.list(unauthorized.pop(replies),
                "fixture", invalidPage, inbox, 0));
        assertTrue(Arrays.equals(invalidPage, new byte[invalidPage.length]));
        assertThrows(IOException.class, () -> MailInbox.read(
                unauthorized.wire(MailClient.Service.READ, REPLACEMENT, replies),
                "fixture", secret(), 1, inbox));
        assertThrows(IOException.class, () -> MailInbox.read(unauthorized.smtp(replies),
                "fixture", secret(), 1, inbox));
        assertTrue(unauthorized.commands.isEmpty());
    }

    @Test
    public void pageInventoryPrecedesAnyHeaderRequest() throws Exception {
        int size = BODY.length();
        int count = MailInbox.PAGE + 1;
        var listing = new StringBuilder(CAPA).append("+OK ").append(count).append(' ')
                .append(count * size).append("\r\n").append(OK);
        var ids = new StringBuilder(OK);
        for (int i = 1; i <= count; ++i) {
            listing.append(i).append(' ').append(size).append("\r\n");
            ids.append(i).append(" uid-").append(i).append("\r\n");
        }
        String base = listing + ".\r\n" + ids + ".\r\n";
        String top = OK + HEAD + ".\r\n";
        var latest = new Peer();
        var inbox = MailInbox.list(latest.pop(base + top.repeat(MailInbox.PAGE) + OK),
                "fixture", secret(), null, 0);
        assertEquals(2, inbox.first());
        assertFalse(latest.has("TOP 1 0"));
        assertTrue(latest.has("TOP 2 0"));
        var older = new Peer();
        var page = MailInbox.list(older.pop(base + top + OK), "fixture", secret(), inbox, 1);
        assertEquals(1, page.last);
        assertTrue(older.has("TOP 1 0"));
        assertFalse(older.has("TOP 2 0"));
        // A replaced row outside the requested page must not become
        // the authority for a later numeric read of the previous row.
        var offPage = new Peer();
        assertThrows(IOException.class, () -> MailInbox.list(offPage.pop(
                base.replace("uid-2\r\n", "replacement\r\n") + top + OK),
                "fixture", secret(), inbox, 1));
        assertFalse(offPage.has("TOP 1 0"));
        var changed = new Peer();
        assertThrows(IOException.class, () -> MailInbox.list(changed.pop(
                base.replace("uid-2\r\n", "other\r\n") + top), "fixture", secret(), inbox, count));
        assertFalse(changed.has("TOP 13 0"));
        for (String invalid : new String[] {base.replace("uid-2\r\n", "uid-1\r\n"),
                     base.replace("uid-2\r\n", "id with spaces\r\n"),
                     base.replace("uid-2\r\n", "x".repeat(71) + "\r\n"),
                     base.replace("1 " + size + "\r\n", "1 0\r\n")}) {
            var malformed = new Peer();
            assertThrows(IOException.class, () -> MailInbox.list(
                    malformed.pop(invalid + top), "fixture", secret(), null, 0));
            assertFalse(malformed.has("TOP 13 0"));
        }
    }

    @Test
    public void optionalCommandsCannotAuthorizeUnrequestedBodyDownloads() throws Exception {
        String listing = STAT + OK + "1 " + BODY.length() + "\r\n.\r\n";
        var limited = new Peer();
        var page = MailInbox.list(limited.pop(OK + OK + "USER\r\n.\r\n" + OK + OK + listing + OK),
                "fixture", secret(), null, 0);
        assertFalse(page.stable());
        assertFalse(limited.has("UIDL"));
        assertFalse(limited.has("TOP 1 0"));
        assertFalse(limited.has("RETR 1"));
        var legacy = new Peer();
        String probe = OK + "-ERR legacy\r\n" + OK + OK + listing + "-ERR\r\n-ERR\r\n" + OK;
        assertFalse(MailInbox.list(legacy.pop(probe), "fixture", secret(), null, 0).stable());
        assertTrue(legacy.has("UIDL"));
        assertTrue(legacy.has("TOP 1 0"));
        assertFalse(legacy.has("RETR 1"));
        String old = OK + "-ERR legacy\r\n" + OK + OK;
        var supported = new Peer();
        var probed = MailInbox.list(supported.pop(MAILBOX.replace(CAPA, old)),
                "fixture", secret(), null, 0);
        assertTrue(probed.stable());
        assertEquals("synthetic", probed.rows.get(0).preview().subject());
        assertFalse(supported.has("RETR 1"));
        assertEquals(".first\n", MailInbox.read(supported.pop(old + STAT + "+OK 1 id-1\r\n"
                + STAT + RETR + OK), "fixture", secret(), 1, probed).body);
        assertTrue(supported.has("UIDL 1"));
        for (String invalid : new String[] {CAPA + listing + "-ERR\r\n" + OK,
                     MAILBOX.replace(HEAD, HEAD + "body\r\n"), MAILBOX.replace(HEAD, "Subject: x\r\n"),
                     MAILBOX.replace("TOP\r\n", "top\r\nTOP\r\n"),
                     MAILBOX.replace("UIDL\r\n", "UIDL wrong\r\n"),
                     MAILBOX.replace("TOP\r\n", "T".repeat(257) + "\r\n"),
                     MAILBOX.substring(0, MAILBOX.length() - OK.length())}) {
            var denied = new Peer();
            assertThrows(IOException.class, () -> MailInbox.list(
                    denied.pop(invalid), "fixture", secret(), null, 0));
            assertFalse(denied.has("RETR 1"));
        }
        for (String invalid : new String[] {"0", "00", "-1", "1 ", "1\n", "1025", "10245"})
            assertThrows(IOException.class, () -> MailInbox.index(invalid));
        assertEquals(0, MailInbox.index(""));
        assertEquals(1024, MailInbox.index("1024"));
    }
}
