/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: TrustSummary.
 */

package org.openi2pd.router;

/** Aggregate loader decisions only. No anchor data enters this view. */
record TrustSummary(boolean attempted, boolean complete, int loaded, int rejected,
        int revoked, int warnings) {
    /** Return the verified-at-publication label, "-" or unknown. */
    static String membership(String raw) {
        if (raw == null || raw.length() > 1024) return null;
        String found = null;
        for (String line : raw.split("\n", 24)) {
            if (!line.startsWith("membership=")) continue;
            if (found != null) return null;
            found = line.substring("membership=".length());
            if (!found.equals("-") && (!found.matches("[a-z0-9._-]{1,32}")
                    || !found.matches(".*[a-z0-9].*") || found.startsWith(".")
                    || found.endsWith(".") || found.contains(".."))) return null;
        }
        return found;
    }

    static TrustSummary parse(String raw, String prefix) {
        if (raw == null || raw.length() > 1024) return null;
        var fields = new java.util.HashMap<String, String>();
        for (String line : raw.split("\n", 24)) {
            if (!line.startsWith(prefix + ".")) continue;
            int split = line.indexOf('=');
            if (split < prefix.length() + 2 || !line.substring(split + 1).matches("[0-9]{1,9}"))
                return null;
            if (fields.put(line.substring(prefix.length() + 1, split), line.substring(split + 1))
                    != null) return null;
        }
        if (fields.size() != 6) return null;
        String attempted = fields.get("attempted");
        String complete = fields.get("complete");
        if (attempted == null || !attempted.matches("[01]") || complete == null
                || !complete.matches("[01]")) return null;
        try {
            return new TrustSummary(attempted.equals("1"), complete.equals("1"),
                    Integer.parseInt(fields.get("loaded")), Integer.parseInt(fields.get("rejected")),
                    Integer.parseInt(fields.get("revoked")), Integer.parseInt(fields.get("warnings")));
        } catch (NumberFormatException ignored) {
            return null;
        }
    }
}
