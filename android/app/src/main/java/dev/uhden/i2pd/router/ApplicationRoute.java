/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: expected application tunnel for one loopback connection.
 */
package dev.uhden.i2pd.router;

import java.io.IOException;

/** Match the bounded APP-ROUTE grammar before crossing Binder.
 * The native listener registry remains authoritative. */
record ApplicationRoute(String kind, int local, int remote, String destination) {
    ApplicationRoute {
        if (!("irc".equals(kind) || "mail".equals(kind)) || local < 1024 || local > 65535
                || remote < 0 || remote > 65535 || !validDestination(destination))
            throw new IllegalArgumentException();
    }

    String encode() {
        return kind + " " + local + " " + remote + " " + destination;
    }

    static boolean accepts(String input) {
        if (input == null || input.length() > 84)
            return false;
        var fields = input.split(" ", -1);
        if (fields.length != 4)
            return false;
        try {
            return new ApplicationRoute(fields[0], Integer.parseInt(fields[1]),
                    Integer.parseInt(fields[2]), fields[3]).encode().equals(input);
        } catch (IllegalArgumentException invalid) {
            return false;
        }
    }

    static boolean validDestination(String host) {
        if (host == null || host.length() < 5 || host.length() > 67 || !host.endsWith(".i2p"))
            return false;
        if (host.endsWith(".b32.i2p"))
            return host.matches("[a-z2-7]{51}[aq]\\.b32\\.i2p");
        var labels = host.substring(0, host.length() - 4).split("\\.", -1);
        for (String label : labels) {
            if (!label.matches("[a-z0-9-]+") || label.startsWith("-") || label.endsWith("-")
                    || label.startsWith("xn--"))
                return false;
        }
        String last = labels[labels.length - 1];
        return last.length() != 52 && !last.matches("b32|b33|proxy|router|console");
    }

    static boolean ticket(String response) {
        return response != null && response.length() == 32 && response.matches("[0-9a-f]{32}");
    }

    interface Lookup {
        String ticket() throws IOException;
    }

    interface Connect {
        void open() throws IOException;
    }

    /** The caller owns the socket and closes it on any failed observation. */
    static String checkedRoute(Lookup lookup, String expected, Connect connect) throws IOException {
        String first = lookup.ticket();
        if (!ticket(first) || (expected != null && !expected.equals(first)))
            throw new IOException();
        connect.open();
        if (!first.equals(lookup.ticket()))
            throw new IOException();
        return first;
    }
}
