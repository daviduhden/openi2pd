/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TrustSummary.
 */

package dev.uhden.i2pd.router;

/**
 * Aggregate loader decisions only. No anchor data enters this view.
 *
 * <p>The native replies are line-oriented, bounded text. Parsers here
 * accept only the documented prefix, reject duplicate keys or lines,
 * and treat labels as path-safe identifiers; no key material, anchor
 * or arbitrary path is carried.</p>
 */
record TrustSummary(
        boolean attempted, boolean complete, int loaded, int rejected, int revoked, int warnings) {
    /** Return the verified-at-publication label, "-" or unknown. */
    static String membership(String raw) {
        return label(raw, "membership=");
    }

    /*
     * Decode the single regions= count line, bounded to 262144. A
     * duplicate, malformed or out-of-range line reports unknown (0).
     */
    static int regionCount(String raw) {
        if (raw == null || raw.length() > 1024)
            return 0;
        int count = 0;
        for (String line : raw.split("\n", 24)) {
            if (!line.startsWith("regions="))
                continue;
            if (count != 0 || !line.matches("regions=[1-9][0-9]{0,5}"))
                return 0;
            count = Integer.parseInt(line.substring(8));
        }
        return count <= 262144 ? count : 0;
    }

    /* Persisted membership label, using the same validation rules. */
    static String savedMembership(String raw) {
        return label(raw, "savedMembership=");
    }

    /*
     * A label is "-" or a 1..32 character ASCII identifier with at
     * least one alphanumeric, no leading/trailing dot, no "..", and no
     * Windows reserved device name. This rejects path-like operands.
     */
    static boolean validLabel(String name) {
        if (name == null)
            return false;
        if (name.equals("-"))
            return true;
        return name.matches("[a-z0-9._-]{1,32}") && name.matches(".*[a-z0-9].*")
                && !name.startsWith(".") && !name.endsWith(".") && !name.contains("..")
                && !name.matches("(nul|con|aux|prn|com[0-9]|lpt[0-9])([.].*)?");
    }

    /* Four-token family-save line with two distinct safe labels. */
    static boolean saveCommand(String line) {
        if (!line.startsWith("ADMIN FAMILY-SAVE "))
            return false;
        String[] parts = line.split(" ", 5);
        return parts.length == 4 && validLabel(parts[2]) && validLabel(parts[3])
                && !parts[2].equals(parts[3]);
    }

    /*
     * Extract one uniquely named label line. A duplicate key, malformed
     * label or over-long reply is unknown (null), never the last value.
     */
    private static String label(String raw, String key) {
        if (raw == null || raw.length() > 1024)
            return null;
        String found = null;
        for (String line : raw.split("\n", 24)) {
            if (!line.startsWith(key))
                continue;
            if (found != null)
                return null;
            found = line.substring(key.length());
            if (!validLabel(found))
                return null;
        }
        return found;
    }

    /*
     * Require exactly the six aggregate fields under prefix, each once
     * and numeric; attempted and complete are 0/1. Unrelated lines are
     * ignored; a prefixed malformed line rejects the snapshot.
     */
    static TrustSummary parse(String raw, String prefix) {
        if (raw == null || raw.length() > 1024)
            return null;
        var fields = new java.util.HashMap<String, String>();
        for (String line : raw.split("\n", 24)) {
            if (!line.startsWith(prefix + "."))
                continue;
            int split = line.indexOf('=');
            if (split < prefix.length() + 2 || !line.substring(split + 1).matches("[0-9]{1,9}"))
                return null;
            if (fields.put(line.substring(prefix.length() + 1, split), line.substring(split + 1))
                    != null)
                return null;
        }
        if (fields.size() != 6)
            return null;
        String attempted = fields.get("attempted");
        String complete = fields.get("complete");
        if (attempted == null || !attempted.matches("[01]") || complete == null
                || !complete.matches("[01]"))
            return null;
        try {
            return new TrustSummary(attempted.equals("1"), complete.equals("1"),
                    Integer.parseInt(fields.get("loaded")),
                    Integer.parseInt(fields.get("rejected")),
                    Integer.parseInt(fields.get("revoked")),
                    Integer.parseInt(fields.get("warnings")));
        } catch (NumberFormatException ignored) {
            return null;
        }
    }
}
