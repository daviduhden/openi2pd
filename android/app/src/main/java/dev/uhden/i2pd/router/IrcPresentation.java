/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Pattern;

/**
 * Pure input and display policy for one foreground IRC session. Reject
 * ambiguous input before crossing Binder. The native session owns the
 * negotiated limits, case mapping, channel membership and final admission.
 */
final class IrcPresentation {
    static final int LINE = IrcWire.LINE;
    static final int CHANNEL = 50;
    static final int NICK = 32;
    private static final String SPECIAL = "[]\\\u0060_^{}|~-";
    private static final Pattern RESERVED = Pattern.compile(
            "^[\\p{Z}:/]*(?:identify|register|pass|password|authenticate|oper|login|auth|"
                    + "nickserv|chanserv|dcc|xdcc)(?:\\p{Z}|$)", Pattern.CASE_INSENSITIVE);

    private IrcPresentation() {}

    static int port(String value, int minimum) {
        if (value == null || !value.matches("0|[1-9][0-9]{0,4}"))
            return -1;
        int parsed = Integer.parseInt(value);
        return parsed >= minimum && parsed <= 65535 ? parsed : -1;
    }

    private static boolean nickCharacter(char c) {
        return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9'
                || SPECIAL.indexOf(c) >= 0;
    }

    static boolean peer(String value) {
        if (value == null || value.isEmpty() || value.length() > NICK
                || value.charAt(0) == '-' || Character.isDigit(value.charAt(0)))
            return false;
        for (int i = 0; i < value.length(); ++i)
            if (!nickCharacter(value.charAt(i)))
                return false;
        String lower = value.toLowerCase(Locale.ROOT);
        return !lower.endsWith("serv") && switch (lower) {
            case "ns", "cs", "os", "hs", "ms", "bs", "q", "x" -> false;
            default -> true;
        };
    }

    private static int bytes(String value) {
        int size = 0;
        for (int i = 0; i < value.length();) {
            int cp = value.codePointAt(i);
            size += cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
            i += Character.charCount(cp);
        }
        return size;
    }

    // Never repair a wire operand to make it fit. DisplayText also
    // rejects unpaired surrogates by changing their representation.
    private static boolean clean(String value, int limit) {
        return value != null && !value.isEmpty() && value.length() <= limit
                && value.indexOf('\u034f') < 0 && value.equals(DisplayText.sanitize(value, limit))
                && bytes(value) <= limit;
    }

    static boolean channel(String value) {
        return clean(value, CHANNEL) && value.length() >= 2
                && (value.startsWith("#") || value.startsWith("&")
                    || value.startsWith("+") || value.startsWith("!"))
                && value.indexOf(',') < 0 && value.indexOf(':') < 0
                && value.codePoints().noneMatch(Character::isSpaceChar);
    }

    static boolean sameSelection(IrcClient.Snapshot before, IrcClient.Snapshot after) {
        return before != null && after != null && before.selection() == after.selection()
                && before.phase() == after.phase() && before.allowPlain() == after.allowPlain()
                && before.target().equals(after.target()) && before.nick().equals(after.nick());
    }

    static boolean canChat(IrcClient.Snapshot view) {
        return view != null && view.phase() == IrcClient.Phase.ONLINE
                && (channel(view.target()) || view.allowPlain() && peer(view.target()));
    }

    private static boolean sensitive(String text) {
        return text.contains("?OTR") || RESERVED.matcher(text).find();
    }

    private static boolean body(String text) {
        int first = 0;
        while (first < text.length()
                && (Character.isSpaceChar(text.charAt(first)) || text.charAt(first) == ':'))
            ++first;
        return first < text.length() && text.charAt(first) != '/' && !sensitive(text);
    }

    // A pasted command can contain confidential operands. Do not
    // leave it in the chat field after refusing the submission.
    static boolean discardAfterRefusal(String text) {
        return sensitive(text) || !body(text);
    }

    // An explicit /msg can quote a single slash word. Do not forward
    // an embedded command with operands, even in this editor.
    private static boolean explicitBody(String text) {
        return body(text) || text.length() > 1 && text.startsWith("/") && !sensitive(text)
                && text.codePoints().noneMatch(Character::isSpaceChar);
    }

    /** A chat field can never enqueue a command, even after indentation. */
    static boolean message(IrcClient.Snapshot view, String text) {
        return canChat(view) && clean(text, LINE) && body(text)
                && bytes(text) + bytes(view.target()) + 10 <= LINE;
    }

    static boolean target(String value, boolean allowPlain) {
        return channel(value) || allowPlain && peer(value);
    }

    // The isolated parser has no socket. Check the actual recipient and
    // plaintext policy again in the process that owns the transport.
    static boolean outboundChat(String arguments, boolean allowPlain, boolean notice) {
        int separator = arguments.indexOf(" :");
        if (separator <= 0 || !target(arguments.substring(0, separator), allowPlain))
            return false;
        String text = arguments.substring(separator + 2);
        if (!notice && text.startsWith("\001ACTION ") && text.endsWith("\001") && text.length() > 9) {
            String action = text.substring(8, text.length() - 1);
            return clean(action, LINE) && body(action);
        }
        return clean(text, LINE) && explicitBody(text.trim());
    }

    static boolean outboundControl(String verb, String args) {
        int split = args.indexOf(' ');
        String first = split < 0 ? args : args.substring(0, split);
        String tail = split < 0 ? "" : args.substring(split + 1);
        return switch (verb) {
            case "AWAY" -> args.isEmpty() || args.startsWith(":") && body(args.substring(1));
            case "INVITE" -> peer(first) && channel(tail);
            case "KICK" -> channel(first) && peer(tail);
            case "TOPIC" -> channel(first) && (split < 0 || tail.equals(":")
                    || tail.startsWith(":") && body(tail.substring(1)));
            // Session expands the validated nickname in a ban to a fixed mask.
            case "MODE" -> channel(first) && (mode(tail)
                    || (tail.startsWith("+b ") || tail.startsWith("-b ")) && tail.endsWith("!*@*")
                    && tail.length() > 7 && peer(tail.substring(3, tail.length() - 4)));
            default -> false;
        };
    }

    /**
     * Commands have their own editor. Preserve the original input on
     * submission. Split off operands only for local refusal, including
     * passwords, channel keys and unavailable private conversations.
     */
    static boolean command(IrcClient.Snapshot view, String line) {
        if (view == null || !clean(line, LINE) || !line.startsWith("/") || sensitive(line))
            return false;
        int separator = line.indexOf(' ');
        String verb = (separator < 0 ? line : line.substring(0, separator)).toLowerCase(Locale.ROOT);
        String rest = separator < 0 ? "" : line.substring(separator + 1).trim();
        if (verb.equals("/nick"))
            return (view.phase() == IrcClient.Phase.ONLINE
                    || view.phase() == IrcClient.Phase.REGISTERING) && peer(rest);
        if (view.phase() != IrcClient.Phase.ONLINE)
            return false;
        int split = rest.indexOf(' ');
        String first = split < 0 ? rest : rest.substring(0, split);
        String tail = split < 0 ? "" : rest.substring(split + 1).trim();
        String args = split >= 0 && channel(first)
                && !first.matches("[+-][ovb]|[+-][imnpst]+") ? tail : rest;
        return switch (verb) {
            case "/join", "/switch" -> channel(rest);
            case "/query" -> view.allowPlain() && peer(rest);
            case "/ignore", "/unignore" -> peer(rest);
            case "/close", "/part", "/names", "/list" -> rest.isEmpty() || channel(rest);
            case "/clear", "/back" -> rest.isEmpty();
            case "/who" -> rest.isEmpty() || channel(rest) || peer(rest);
            case "/whois", "/whowas" -> rest.isEmpty() || peer(rest);
            case "/me" -> canChat(view) && body(rest);
            case "/away" -> rest.isEmpty() || body(rest);
            case "/msg", "/notice" -> target(first, view.allowPlain()) && explicitBody(tail);
            case "/topic" -> args.isEmpty() || args.equals(":") || body(args);
            case "/invite" -> peer(first) && (tail.isEmpty() || channel(tail));
            case "/op", "/deop", "/voice", "/devoice", "/ban", "/unban", "/kick" -> peer(args);
            case "/mode" -> modeCommand(view, rest);
            default -> false;
        };
    }

    private static boolean modeCommand(IrcClient.Snapshot view, String input) {
        if (input.isEmpty())
            return true;
        int split = input.indexOf(' ');
        String first = split < 0 ? input : input.substring(0, split);
        String tail = split < 0 ? "" : input.substring(split + 1).trim();
        boolean modeLike = first.matches("[+-][A-Za-z]+");
        boolean joinedPlusChannel = first.startsWith("+") && modeLike
                && view.channels().stream().anyMatch(joined -> joined.equalsIgnoreCase(first));
        if (channel(first) && (!modeLike || joinedPlusChannel))
            return tail.isEmpty() || mode(tail);
        return mode(input);
    }

    private static boolean mode(String args) {
        if (args.isEmpty() || args.equals("+b") || args.matches("[+-][imnpst]{1,6}"))
            return true;
        return args.length() > 3 && args.substring(0, 3).matches("[+-][ovb] ")
                && peer(args.substring(3));
    }

    // A conservative visual cue only. An IRC nickname is never proof
    // of identity and the UI cannot infer negotiated case equivalences.
    static boolean mentions(String text, String nick) {
        if (!peer(nick) || text == null || text.length() > LINE)
            return false;
        for (int i = 0; i < text.length();) {
            if (!nickCharacter(text.charAt(i))) {
                ++i;
                continue;
            }
            int start = i;
            while (i < text.length() && nickCharacter(text.charAt(i)))
                ++i;
            if (i - start == nick.length() && text.regionMatches(true, start, nick, 0, nick.length()))
                return true;
        }
        return false;
    }

    /** Suppress credential-like operands, frames and raw error details. */
    static String visible(String text) {
        String safe = DisplayText.sanitize(text, LINE);
        return sensitive(safe) ? "" : safe;
    }

    static String eventBody(IrcClient.Event event) {
        return switch (event.kind()) {
            case OTR -> "";
            case INVITE -> visible(event.text());
            case ERROR -> event.text().matches("[45][0-9]{2}") ? event.text() : "";
            default -> visible(event.text());
        };
    }

    /** Search only the text available on screen, never a hidden operand. */
    static List<IrcClient.Event> matching(List<IrcClient.Event> events, String query) {
        if (query.isEmpty())
            return events;
        String key = query.toLowerCase(Locale.ROOT);
        var matches = new ArrayList<IrcClient.Event>();
        for (var event : events) {
            String sender = DisplayText.sanitize(event.sender(), NICK);
            if (sender.toLowerCase(Locale.ROOT).contains(key)
                    || eventBody(event).toLowerCase(Locale.ROOT).contains(key))
                matches.add(event);
        }
        return matches;
    }
}
