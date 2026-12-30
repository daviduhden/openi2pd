/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import java.io.IOException;
import java.nio.BufferUnderflowException;
import java.nio.ByteBuffer;
import java.nio.CharBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Versioned, big-endian results from the isolated session. A complete
 * parse precedes any socket write, including the first registration line.
 */
final class IrcWire {
    static final int PROTOCOL = 1;
    static final int READ = 4096;
    static final int LINE = 510;
    static final int REPLY = 65536;
    static final byte[] EMPTY = new byte[0];

    record Reply(byte[] output, IrcClient.Snapshot view) {}

    // Chat never waits behind a protocol line. Require the exact command
    // receipt, selection and wire text before the socket owner can send it.
    static boolean authorized(Reply reply, long selection, byte[] target, byte[] command) {
        var output = reply.output();
        if (output.length == 0)
            return true;
        String line = new String(output, StandardCharsets.UTF_8);
        if (!line.startsWith("PRIVMSG ") && !line.startsWith("NOTICE "))
            return true;
        var view = reply.view();
        if (view == null || view.refused() || selection != view.selection() || command.length == 0)
            return false;
        String to = new String(target, StandardCharsets.UTF_8);
        if (!view.target().equals(to))
            return false;
        String body = new String(command, StandardCharsets.UTF_8);
        String verb = "PRIVMSG ";
        if (body.startsWith("/")) {
            // Match Session::Command and TakeWord. Skip ASCII separators
            // between operands and preserve all trailing message bytes.
            String[] parts = body.split(" +", 2);
            if (parts.length != 2)
                return false;
            if (parts[0].equalsIgnoreCase("/me")) {
                body = "\001ACTION " + parts[1] + "\001";
            } else if (parts[0].equalsIgnoreCase("/msg") || parts[0].equalsIgnoreCase("/notice")) {
                if (parts[0].equalsIgnoreCase("/notice"))
                    verb = "NOTICE ";
                String[] operands = parts[1].split(" +", 2);
                if (operands.length != 2)
                    return false;
                to = operands[0];
                body = operands[1];
            } else {
                return false;
            }
        }
        return line.equals(verb + to + " :" + body + "\r\n");
    }

    private final ByteBuffer input;

    private IrcWire(byte[] data) {
        input = ByteBuffer.wrap(data);
    }

    private static void require(boolean valid) throws IOException {
        if (!valid)
            throw new IOException();
    }

    private int count(int maximum) throws IOException {
        int count = Short.toUnsignedInt(input.getShort());
        require(count <= maximum);
        return count;
    }

    private String text(int maximum) throws IOException {
        int length = count(maximum);
        require(length <= input.remaining());
        var field = input.slice();
        field.limit(length);
        input.position(input.position() + length);
        String result = StandardCharsets.UTF_8.newDecoder().decode(field).toString();
        require(safe(result));
        return result;
    }

    private static boolean safe(String value) {
        for (int i = 0; i < value.length(); i++) {
            char ch = value.charAt(i);
            if (Character.isISOControl(ch) || ch == 0x061c || ch == 0x200e || ch == 0x200f
                    || (ch >= 0x2028 && ch <= 0x202e) || (ch >= 0x2066 && ch <= 0x2069))
                return false;
        }
        return true;
    }

    static byte[] encode(String text, int limit) throws IOException {
        require(text != null && text.length() <= limit && safe(text));
        var buffer = StandardCharsets.UTF_8.newEncoder().encode(CharBuffer.wrap(text));
        try {
            require(buffer.remaining() <= limit);
            byte[] result = new byte[buffer.remaining()];
            buffer.get(result);
            return result;
        } finally {
            if (buffer.hasArray())
                Arrays.fill(buffer.array(), (byte) 0);
        }
    }

    private List<String> names(int maximum, int length) throws IOException {
        int count = count(maximum);
        var names = new ArrayList<String>(count);
        for (int i = 0; i < count; i++)
            names.add(text(length));
        return Collections.unmodifiableList(names);
    }

    private IrcClient.Snapshot snapshot(long selection, IrcClient.Phase phase, int flags)
            throws IOException {
        String nick = text(32);
        String target = text(50);
        String topic = text(LINE);
        var channels = names(16, 50);
        var queries = names(64, 32);
        var capabilities = names(32, 64);
        boolean plain = (flags & 4) != 0;
        require(IrcPresentation.peer(nick) && (plain || queries.isEmpty()));
        require(target.isEmpty() || IrcPresentation.target(target, plain));
        for (String channel : channels)
            require(IrcPresentation.channel(channel));
        for (String peer : queries)
            require(IrcPresentation.peer(peer));
        int size = count(512);
        var members = new ArrayList<IrcClient.Member>(size);
        for (int i = 0; i < size; i++)
            members.add(new IrcClient.Member(text(32), text(8)));
        int rows = count(32);
        var events = new ArrayList<IrcClient.Event>(rows);
        long previous = 0;
        var kinds = IrcClient.Kind.values();
        for (int i = 0; i < rows; i++) {
            long id = input.getLong();
            int kind = Byte.toUnsignedInt(input.get());
            require(id > previous && kind < kinds.length && kinds[kind] != IrcClient.Kind.OTR);
            String sender = text(LINE);
            String recipient = text(LINE);
            if (kinds[kind] == IrcClient.Kind.MESSAGE || kinds[kind] == IrcClient.Kind.ACTION
                    || kinds[kind] == IrcClient.Kind.NOTICE)
                require(IrcPresentation.target(recipient, plain));
            events.add(new IrcClient.Event(id, kinds[kind], sender, recipient, text(LINE),
                    text(24), text(LINE)));
            previous = id;
        }
        return new IrcClient.Snapshot(selection, phase, nick, target, topic, (flags & 2) != 0,
                channels, queries, Collections.unmodifiableList(members),
                Collections.unmodifiableList(events), capabilities, plain, (flags & 8) != 0);
    }

    // Session.cpp emits canonical uppercase verbs without tags or prefixes.
    // The only control bytes permitted inside a line delimit a CTCP ACTION.
    private static boolean outbound(String line, IrcClient.Phase phase, boolean plain) {
        if (phase == IrcClient.Phase.CLOSING)
            return line.equals("QUIT :leaving");
        int split = line.indexOf(' ');
        String verb = split < 0 ? line : line.substring(0, split);
        String args = split < 0 ? "" : line.substring(split + 1);
        boolean online = phase == IrcClient.Phase.ONLINE;
        if (verb.equals("PRIVMSG") || verb.equals("NOTICE"))
            return online && IrcPresentation.outboundChat(args, plain, verb.equals("NOTICE"));
        if (!safe(line))
            return false;
        return switch (verb) {
            case "CAP" -> args.equals("LS 302") || args.equals("END") || args.startsWith("REQ :");
            case "NICK" -> IrcPresentation.peer(args);
            case "USER" -> !online && args.equals("guest 0 * :guest");
            case "PONG" -> args.startsWith(":") && args.length() > 1;
            case "PING" -> online && args.equals(":keepalive");
            case "JOIN", "PART", "NAMES" -> online && IrcPresentation.channel(args);
            case "LIST" -> online && (args.isEmpty() || IrcPresentation.channel(args));
            case "WHO" -> online && IrcPresentation.target(args, true);
            case "WHOIS", "WHOWAS" -> online && IrcPresentation.peer(args);
            default -> online && IrcPresentation.outboundControl(verb, args);
        };
    }

    private Reply read(long sequence, boolean allowPlain, boolean expectView) throws IOException {
        require(input.get() == 'I' && input.get() == 'R' && input.get() == PROTOCOL);
        int state = Byte.toUnsignedInt(input.get());
        var phases = IrcClient.Phase.values();
        require(state < phases.length);
        var phase = phases[state];
        require(phase == IrcClient.Phase.ONLINE || phase == IrcClient.Phase.REGISTERING
                || phase == IrcClient.Phase.CLOSING);
        int flags = Byte.toUnsignedInt(input.get());
        require((flags & ~15) == 0 && ((flags & 4) != 0) == allowPlain);
        require((flags & 1) != 0 || (!expectView && (flags & 8) == 0));
        require(sequence > 0 && input.getLong() == sequence);
        long selection = input.getLong();
        require(selection >= 0);
        int size = count(LINE + 2);
        int start = input.position();
        require(size <= input.remaining());
        if (size != 0) {
            require(size >= 3 && input.get(start + size - 2) == '\r'
                    && input.get(start + size - 1) == '\n');
            var line = input.slice();
            line.limit(size - 2);
            require(outbound(StandardCharsets.UTF_8.newDecoder().decode(line).toString(),
                    phase, allowPlain));
        }
        input.position(start + size);
        var view = (flags & 1) != 0 ? snapshot(selection, phase, flags) : null;
        require(!input.hasRemaining());
        return new Reply(Arrays.copyOfRange(input.array(), start, start + size), view);
    }

    static Reply decode(byte[] result, long sequence, boolean allowPlain, boolean expectView)
            throws IOException {
        if (result == null)
            throw new IOException();
        try {
            require(result.length <= REPLY);
            return new IrcWire(result).read(sequence, allowPlain, expectView);
        } catch (BufferUnderflowException malformed) {
            throw new IOException();
        } finally {
            Arrays.fill(result, (byte) 0);
        }
    }
}
