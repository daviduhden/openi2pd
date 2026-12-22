/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local dashboard metric order and visibility.
 */

package dev.uhden.i2pd.router;

/**
 * Compact UI-only order. Lowercase hides a metric in its original
 * position. Alerts and router controls have no ID in this model.
 */
final class DashboardLayout {
    static final String DEFAULT = "UPRTDAS";
    private final String order;

    private DashboardLayout(String order) {
        this.order = order;
    }

    /** Ignore retired IDs and append new metrics in default order. */
    static DashboardLayout restore(String saved) {
        StringBuilder ids = new StringBuilder();
        if (saved != null && saved.length() <= 32) {
            for (int i = 0; i < saved.length(); ++i) {
                char id = saved.charAt(i);
                if (id > 127)
                    continue;
                char upper = Character.toUpperCase(id);
                if (DEFAULT.indexOf(upper) >= 0 && ids.indexOf(String.valueOf(upper)) < 0
                        && ids.indexOf(String.valueOf(Character.toLowerCase(upper))) < 0)
                    ids.append(id);
            }
        }
        for (int i = 0; i < DEFAULT.length(); ++i) {
            char id = DEFAULT.charAt(i);
            if (ids.indexOf(String.valueOf(id)) < 0
                    && ids.indexOf(String.valueOf(Character.toLowerCase(id))) < 0)
                ids.append(id);
        }
        return new DashboardLayout(ids.toString());
    }

    String save() {
        return order;
    }

    /** Index in the fixed card/label table, independent of visibility. */
    int card(int position) {
        return DEFAULT.indexOf(Character.toUpperCase(order.charAt(position)));
    }

    boolean visible(int position) {
        return Character.isUpperCase(order.charAt(position));
    }

    DashboardLayout toggle(int position) {
        char[] updated = order.toCharArray();
        updated[position] = visible(position) ? Character.toLowerCase(updated[position])
                                              : Character.toUpperCase(updated[position]);
        return new DashboardLayout(new String(updated));
    }

    DashboardLayout move(int position, int delta) {
        if ((delta != -1 && delta != 1) || position < 0 || position >= DEFAULT.length()
                || position + delta < 0 || position + delta >= DEFAULT.length())
            return this;
        char[] updated = order.toCharArray();
        char selected = updated[position];
        updated[position] = updated[position + delta];
        updated[position + delta] = selected;
        return new DashboardLayout(new String(updated));
    }
}
