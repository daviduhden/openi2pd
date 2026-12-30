/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: read-only POP3 mailbox and header pages.
 */
package dev.uhden.i2pd.router;

import static dev.uhden.i2pd.router.MailMessage.require;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;

/**
 * One account and listener generation. Rows are in mailbox order.
 * The visible header window ends at the one-based ordinal last.
 * A fresh authenticated exchange rechecks each borrowed selection.
 */
final class MailInbox {
    static final int MAX_MESSAGES = 1024;
    static final int PAGE = 12;

    record Row(int number, long size, String uid, MailMessage.Preview preview) {
        boolean readable() {
            return size > 0 && size <= MailMessage.LIMIT;
        }

        @Override
        public String toString() {
            return "MailInbox.Row";
        }
    }

    final String account, ticket;
    final List<Row> rows;
    final int last;

    private MailInbox(String account, String ticket, List<Row> rows, int last) {
        this.account = account;
        this.ticket = ticket;
        this.rows = Collections.unmodifiableList(rows);
        this.last = last;
    }

    int first() {
        return Math.max(1, last - PAGE + 1);
    }

    boolean stable() {
        return !rows.isEmpty() && rows.get(0).uid() != null;
    }

    private void checkOwner(String user, String current) throws IOException {
        require(account.equals(user) && ticket.equals(current));
    }

    // Blank input alone asks for the current last message. A supplied
    // number must never quietly become the newest shortcut.
    static int index(String value) throws IOException {
        if (value.isEmpty())
            return 0;
        require(value.matches("[1-9][0-9]{0,3}"));
        int number = Integer.parseInt(value);
        require(number <= MAX_MESSAGES);
        return number;
    }

    static MailMessage read(MailWire wire, String user, byte[] password, int number, MailInbox prior)
            throws IOException {
        var session = new Session(wire);
        Row selected = session.login(user, password, Mode.READ, prior, number);
        if (number == 0)
            number = session.count;
        require(number <= session.count);
        if (selected != null) {
            wire.send("UIDL " + number + "\r\n");
            require(session.ok().equals("+OK " + number + " " + selected.uid()));
        }
        String message = number == 0 ? null : session.retrieve(number, selected);
        session.quit();
        return message == null ? null : MailMessage.parse(message);
    }

    /**
     * Load the newest page or an adjacent window in an existing list.
     * Never fetch complete messages while browsing. Without UIDL the
     * displayed numbers can only be used for an explicit numeric read.
     */
    static MailInbox list(MailWire wire, String user, byte[] password, MailInbox prior, int last)
            throws IOException {
        var session = new Session(wire);
        session.login(user, password, Mode.SCAN, prior, last);
        List<Row> rows = session.inventory();
        if (prior == null)
            last = rows.size();
        require(last <= rows.size());
        var inbox = new MailInbox(user, wire.ticket, rows, last);
        if (prior != null) {
            require(prior.rows.size() == rows.size() && prior.stable() == inbox.stable());
            // A typed number can reopen any row from this inventory,
            // including one outside the new window of TOP previews.
            for (int i = 0; i < rows.size(); ++i) {
                Row old = prior.rows.get(i), row = rows.get(i);
                require(old.number() == row.number() && old.size() == row.size()
                        && (!prior.stable() || old.uid().equals(row.uid())));
            }
        }
        if (session.top || session.legacy) {
            for (int i = last - 1; i >= inbox.first() - 1; --i) {
                Row row = rows.get(i);
                if (!row.readable())
                    continue;
                wire.send("TOP " + row.number() + " 0\r\n");
                if (session.status().startsWith("-ERR"))
                    break;
                String data = session.message((int) Math.min(row.size(), MailMessage.HEADER_LIMIT + 4));
                require(data.equals("\r\n") || (!data.startsWith("\r\n")
                        && data.indexOf("\r\n\r\n") == data.length() - 4 && data.length() >= 4));
                try {
                    rows.set(i, new Row(row.number(), row.size(), row.uid(), MailMessage.preview(data)));
                } catch (IOException ignored) {
                    // A complete response with invalid MIME has no preview.
                }
            }
        }
        session.quit();
        return inbox;
    }

    private enum Mode { READ, SCAN }

    private static final class Session {
        final MailWire wire;
        private boolean uidl, top, legacy;
        private int count;
        private long total;

        Session(MailWire wire) {
            this.wire = wire;
        }

        private String status() throws IOException {
            String line = wire.line(510);
            require(line.matches("(\\+OK|-ERR)( [ -~]*)?"));
            return line;
        }

        private String ok() throws IOException {
            String line = status();
            require(line.startsWith("+OK"));
            return line;
        }

        private void capabilities() throws IOException {
            wire.send("CAPA\r\n");
            if (status().startsWith("-ERR")) {
                // RFC 2449 permits a probe after an explicit refusal.
                legacy = true;
                return;
            }
            var seen = new HashSet<String>();
            for (;;) {
                String line = wire.line(256);
                if (line.equals("."))
                    return;
                require(line.matches("[!-~][ -~]*") && seen.size() < 64);
                String key = line.split(" ", 2)[0].toLowerCase(Locale.ROOT);
                require(key.indexOf('.') < 0 && seen.add(key));
                if (key.equals("uidl") || key.equals("top") || key.equals("pipelining"))
                    require(line.indexOf(' ') < 0);
                uidl |= key.equals("uidl");
                top |= key.equals("top");
            }
        }

        private static long size(String field) throws IOException {
            require(field.matches("[0-9]{1,19}"));
            try {
                return Long.parseLong(field);
            } catch (NumberFormatException invalid) {
                throw new IOException();
            }
        }

        // Check the selection before even reading the greeting. A
        // stale request also consumes its one-use password buffer.
        private Row login(String user, byte[] password, Mode mode, MailInbox prior, int ordinal)
                throws IOException {
            Row selected = null;
            try {
                boolean guarded = prior != null && prior.stable();
                if (prior == null) {
                    require(mode == Mode.SCAN ? ordinal == 0 : ordinal >= 0 && ordinal <= MAX_MESSAGES);
                } else {
                    prior.checkOwner(user, wire.ticket);
                    require(ordinal > 0 && ordinal <= prior.rows.size());
                    if (mode == Mode.READ && guarded) {
                        selected = prior.rows.get(ordinal - 1);
                        require(selected.readable());
                    }
                }
                wire.begin(MailClient.Service.READ, user, password);
                ok();
                if (mode == Mode.SCAN || guarded)
                    capabilities();
                require(!guarded || uidl || legacy);
                wire.send("USER " + user + "\r\n");
                ok();
                wire.send("PASS ");
                wire.write(password);
            } finally {
                MailMessage.wipe(password);
            }
            wire.send("\r\n");
            ok();
            wire.send("STAT\r\n");
            var stat = ok().split(" ", -1);
            require(stat.length == 3);
            long messages = size(stat[1]);
            total = size(stat[2]);
            require(messages <= MAX_MESSAGES && (messages != 0 || total == 0));
            count = (int) messages;
            return selected;
        }

        private List<Row> inventory() throws IOException {
            wire.send("LIST\r\n");
            ok();
            var rows = new ArrayList<Row>(count);
            long remaining = total;
            for (int i = 1; i <= count; ++i) {
                String line = wire.line(510);
                String prefix = i + " ";
                require(line.startsWith(prefix));
                long bytes = size(line.substring(prefix.length()));
                require(bytes <= remaining);
                remaining -= bytes;
                rows.add(new Row(i, bytes, null, null));
            }
            require(remaining == 0 && wire.line(510).equals("."));
            if (count == 0 || !(uidl || legacy))
                return rows;
            wire.send("UIDL\r\n");
            if (status().startsWith("-ERR")) {
                require(legacy);
                return rows;
            }
            var seen = new HashSet<String>();
            for (int i = 1; i <= count; ++i) {
                String line = wire.line(510);
                String prefix = i + " ";
                require(line.startsWith(prefix));
                String id = line.substring(prefix.length());
                require(id.matches("[!-~]{1,70}") && seen.add(id));
                rows.set(i - 1, new Row(i, rows.get(i - 1).size(), id, null));
            }
            require(wire.line(510).equals("."));
            return rows;
        }

        // RFC 1939 counts CRLF but excludes stuffing dots.
        private String message(int limit) throws IOException {
            var data = new StringBuilder();
            for (;;) {
                String row = wire.line(2048);
                if (row.equals("."))
                    return data.toString();
                if (row.startsWith(".")) {
                    require(row.startsWith(".."));
                    row = row.substring(1);
                }
                require(row.length() + 2 <= limit - data.length());
                data.append(row).append("\r\n");
            }
        }

        private String retrieve(int number, Row selected) throws IOException {
            wire.send("LIST " + number + "\r\n");
            String line = ok();
            String prefix = "+OK " + number + " ";
            require(line.startsWith(prefix));
            long bytes = size(line.substring(prefix.length()));
            require(bytes > 0 && bytes <= MailMessage.LIMIT && bytes <= total
                    && (count != 1 || bytes == total) && (selected == null || bytes == selected.size()));
            wire.send("RETR " + number + "\r\n");
            ok();
            String data = message((int) bytes);
            require(data.length() == bytes);
            return data;
        }

        private void quit() throws IOException {
            wire.send("QUIT\r\n");
            ok();
        }
    }
}
