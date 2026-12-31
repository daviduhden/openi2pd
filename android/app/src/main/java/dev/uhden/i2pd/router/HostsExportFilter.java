/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: structured hosts export filter wire mapping.
 */

package dev.uhden.i2pd.router;

/**
 * Maps the Address book export controls to the bounded {@code
 * HOSTS-EXPORT} wire command without exposing protocol letters in the
 * UI.
 */
final class HostsExportFilter {
    private HostsExportFilter() {
        // Static policy helpers.
    }

    enum Scope {
        ALL('a'), FEEDS('f'), OTHER('u');

        final char wire;

        Scope(char wire) {
            this.wire = wire;
        }
    }

    /*
     * The daemon accepts a single bounded prefix token or the universal
     * separator. Reject whitespace, controls and longer values before
     * the command can be built.
     */
    static boolean validPrefix(String value) {
        return "*".equals(value)
                || (value != null && value.matches("[A-Za-z0-9_.-]{1,255}"));
    }

    /** Return the exact wire command, or {@code null} when the prefix is invalid. */
    static String command(Scope scope, boolean alternatives, String prefix) {
        if (scope == null || !validPrefix(prefix))
            return null;
        return "HOSTS-EXPORT " + scope.wire + (alternatives ? " all " : " primary ") + prefix;
    }
}
