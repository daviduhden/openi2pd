/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import org.junit.Test;

/** Version 1 of the isolated IRC bridge uses standard UTF-8 and network order. */
public final class IrcWireTest {
    private static void text(DataOutputStream data, String field) throws IOException {
        var bytes = field.getBytes(StandardCharsets.UTF_8);
        data.writeShort(bytes.length);
        data.write(bytes);
    }

    private static byte[] frame(String line, int flags, String body) throws IOException {
        return frame(line, flags, body, "#开发", "#开发");
    }

    private static byte[] frame(String line, int flags, String body, String selection,
            String recipient) throws IOException {
        var bytes = new ByteArrayOutputStream();
        try (var data = new DataOutputStream(bytes)) {
            data.writeBytes("IR");
            data.writeByte(1);
            data.writeByte(3);
            data.writeByte(flags);
            data.writeLong(31);
            data.writeLong(17);
            text(data, line);
            if ((flags & 1) != 0) {
                text(data, "Client");
                text(data, selection);
                text(data, "Topic");
                data.writeShort(1);
                text(data, "#开发");
                data.writeShort(0);
                data.writeShort(1);
                text(data, "account-tag");
                data.writeShort(1);
                text(data, "Bob");
                text(data, "@");
                data.writeShort(1);
                data.writeLong(19);
                data.writeByte(0);
                text(data, "Bob");
                text(data, recipient);
                text(data, body);
                text(data, "");
                text(data, "example");
            }
        }
        return bytes.toByteArray();
    }

    @Test
    public void completeReplyBindsSelectionAndClearsInput() throws IOException {
        var bytes = frame("PRIVMSG #开发 :hola\r\n", 3, "Привет");
        var reply = IrcWire.decode(bytes, 31, false, true);
        assertArrayEquals(new byte[bytes.length], bytes);
        assertEquals("PRIVMSG #开发 :hola\r\n", new String(reply.output(), StandardCharsets.UTF_8));
        var view = reply.view();
        assertEquals(IrcClient.Phase.ONLINE, view.phase());
        assertEquals(17, view.selection());
        assertEquals("#开发", view.target());
        assertTrue(view.complete());
        assertFalse(view.allowPlain());
        assertEquals("@", view.members().get(0).prefixes());
        assertEquals("account-tag", view.capabilities().get(0));
        assertEquals("Привет", view.events().get(0).text());
        var target = IrcWire.encode("#开发", 50);
        var message = IrcWire.encode("hola", 510);
        assertTrue(IrcWire.authorized(reply, 17, target, message));
        assertFalse(IrcWire.authorized(reply, 16, target, message));
        assertFalse(IrcWire.authorized(reply, 17, IrcWire.encode("#other", 50), message));
        assertFalse(IrcWire.authorized(reply, 17, target, IrcWire.encode("other", 510)));
        assertFalse(IrcWire.authorized(reply, 17, target, IrcWire.EMPTY));
        var refused = IrcWire.decode(frame("PRIVMSG #开发 :hola\r\n", 9, ""), 31, false, true);
        assertFalse(IrcWire.authorized(refused, 17, target, message));
        var action = IrcWire.decode(frame("PRIVMSG #开发 :\001ACTION waves hello \001\r\n",
                1, ""), 31, false, true);
        assertTrue(IrcWire.authorized(action, 17, target, IrcWire.encode("/Me  waves hello ", 510)));
        var direct = IrcWire.decode(frame("NOTICE Bob :hello\r\n", 5, ""), 31, true, true);
        assertTrue(IrcWire.authorized(direct, 17, target, IrcWire.encode("/NoTice  Bob  hello", 510)));
        assertFalse(IrcWire.authorized(direct, 17, target, IrcWire.encode("/msg Bob hello", 510)));
        assertFalse(IrcWire.authorized(direct, 17, target, IrcWire.encode("/notice Eve hello", 510)));
        assertFalse(IrcWire.authorized(direct, 17, target, IrcWire.encode("hello", 510)));
        assertThrows(UnsupportedOperationException.class, () -> view.events().clear());
        assertNull(IrcWire.decode(frame("", 0, ""), 31, false, false).view());
        assertTrue(IrcWire.decode(frame("", 13, ""), 31, true, true).view().refused());
        for (String line : new String[] {"PRIVMSG Bob :hello\r\n", "NOTICE Bob :hello\r\n",
                     "PRIVMSG Bob :\001ACTION waves\001\r\n", "PRIVMSG #开发 :/hello \r\n",
                     "MODE #开发 +b Bob!*@*\r\n", "MODE #开发 +o Bob\r\n", "TOPIC #开发 :\r\n",
                     "INVITE Bob #开发\r\n", "AWAY :away\r\n", "KICK #开发 Bob\r\n"}) {
            assertArrayEquals(line.getBytes(StandardCharsets.UTF_8),
                    IrcWire.decode(frame(line, 4, ""), 31, true, false).output());
        }
    }

    private static void reject(byte[] bytes) {
        assertThrows(IOException.class, () -> IrcWire.decode(bytes, 31, false, true));
        assertArrayEquals(new byte[bytes.length], bytes);
    }

    @Test
    public void noPartialOrUnreviewedFrameReachesTheSocket() throws IOException {
        var bytes = frame("PONG :test\r\n", 1, "hello");
        for (int end = 0; end < bytes.length; end++)
            reject(Arrays.copyOf(bytes, end));
        reject(Arrays.copyOf(bytes, bytes.length + 1));
        reject(new byte[IrcWire.REPLY + 1]);
        reject(frame("PONG :a\r\nQUIT\r\n", 1, ""));
        reject(frame("PONG :a\n", 1, ""));
        for (String line : new String[] {"PRIVMSG Bob :hello\r\n", "NOTICE Bob :hello\r\n",
                     "PRIVMSG Bob :\001ACTION waves\001\r\n", "PRIVMSG #开发,Bob :hello\r\n",
                     "PRIVMSG #开发 :\001DCC CHAT\001\r\n", "NOTICE #开发 :\001ACTION hi\001\r\n",
                     "PRIVMSG #开发 :\001ACTION hi\r\nQUIT\001\r\n", "PRIVMSG #开发 :?OTR\r\n",
                     "JOIN #开发 key\r\n", "MODE #开发 +k key\r\n", "MODE #开发 +b *!*@*\r\n",
                     "PASS hidden\r\n", "@id=x PRIVMSG Bob :hello\r\n"}) {
            reject(frame(line, 1, ""));
            assertThrows(IOException.class, () -> IrcWire.decode(frame(line, 0, ""), 31, false, false));
        }
        reject(frame("", 1, "hidden", "Bob", "#开发"));
        reject(frame("", 1, "hidden", "#开发", "Bob"));
        var brokenLine = frame("PONG :x\r\n", 1, "");
        brokenLine[23 + "PONG :".length()] = (byte) 0xff;
        reject(brokenLine);
        reject(frame("", 0, ""));
        reject(frame("", 5, ""));
        reject(frame("", 17, ""));
        reject(frame("", 1, "\u202e"));
        reject(frame("", 1, "\u001b[0m"));
        var corrupt = bytes.clone();
        corrupt[corrupt.length - 1] = (byte) 0xff;
        reject(corrupt);
        var replay = frame("", 1, "");
        assertThrows(IOException.class, () -> IrcWire.decode(replay, 32, false, true));
        assertArrayEquals(new byte[replay.length], replay);
    }

    @Test
    public void wireLimitsCountOctetsAndRejectBrokenCharacters() throws IOException {
        assertEquals(4, IrcWire.encode("😀", 4).length);
        assertThrows(IOException.class, () -> IrcWire.encode("😀", 3));
        assertThrows(IOException.class, () -> IrcWire.encode("\ud800", 8));
        assertThrows(IOException.class, () -> IrcWire.encode("\r\n", 8));
        assertThrows(IOException.class, () -> IrcWire.encode("\u2066", 8));
    }
}
