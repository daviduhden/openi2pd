/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Bounded aggregate netDb display.
 */
package org.openi2pd.router;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Seven fixed types, each grouped by publication age. */
record NetDbCounts(boolean routersPartial, boolean leasesPartial, List<Row> rows) {
    private static final int CAP = 4096;

    NetDbCounts {
        rows = Collections.unmodifiableList(new ArrayList<>(rows));
    }

    record Row(int recent, int withinHour, int older, int future, int unknown) {
        int total() {
            return recent + withinHour + older + future + unknown;
        }
    }

    /** Reject extra fields and partial flags without a full sample. */
    static NetDbCounts parse(String data) {
        if (data == null || data.length() > 192) return null;
        String[] parts = data.split("/", -1);
        if (parts.length != 38 || !parts[0].equals("v1")
                || !parts[1].matches("[01]") || !parts[2].matches("[01]")) return null;
        boolean routersPartial = parts[1].equals("1");
        boolean leasesPartial = parts[2].equals("1");
        var rows = new ArrayList<Row>();
        int routers = 0;
        int leases = 0;
        for (int index = 3; index < parts.length; index += 5) {
            int[] n = new int[5];
            for (int i = 0; i < n.length; ++i) {
                String value = parts[index + i];
                if (!value.matches("0|[1-9][0-9]{0,3}")) return null;
                n[i] = Integer.parseInt(value);
            }
            var row = new Row(n[0], n[1], n[2], n[3], n[4]);
            if (rows.size() == 2 && row.total() != row.unknown()) return null;
            if (rows.size() < 2) routers += row.total();
            else leases += row.total();
            rows.add(row);
        }
        if (routers > CAP || leases > CAP || (routersPartial && routers != CAP)
                || (leasesPartial && leases != CAP)) return null;
        return new NetDbCounts(routersPartial, leasesPartial, rows);
    }
}
