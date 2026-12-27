/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Bounded aggregate netDb display.
 */
package dev.uhden.i2pd.router;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Seven fixed types, each grouped by publication age.
 *
 * <p>Rows are non-floodfill routers, floodfill routers, and the
 * LeaseSet, standard LeaseSet2, encrypted LeaseSet2, MetaLeaseSet and
 * other lease groups. The two partial flags mean the native snapshot
 * hit its 4096-entry sample cap. The LeaseSet row has no
 * publication timestamp, so all of its entries are counted as
 * unknown.</p>
 */
record NetDbCounts(boolean routersPartial, boolean leasesPartial, List<Row> rows) {
    private static final int CAP = 4096;

    NetDbCounts {
        rows = Collections.unmodifiableList(new ArrayList<>(rows));
    }

    /* Non-negative counts; publication ages are windows in order. */
    record Row(int recent, int withinHour, int older, int future, int unknown) {
        int total() {
            return recent + withinHour + older + future + unknown;
        }
    }

    /**
     * Reject extra fields and partial flags without a full sample.
     *
     * <p>The wire form is {@code v1/partialRouters/partialLeases}
     * followed by 35 bounded decimal counts. A partial flag requires
     * exactly 4096 routers or leases, the LeaseSet row must place every
     * entry in the unknown column, and both totals must stay within the
     * cap.</p>
     */
    static NetDbCounts parse(String data) {
        if (data == null || data.length() > 192)
            return null;
        String[] parts = data.split("/", -1);
        if (parts.length != 38 || !parts[0].equals("v1") || !parts[1].matches("[01]")
                || !parts[2].matches("[01]"))
            return null;
        boolean routersPartial = parts[1].equals("1");
        boolean leasesPartial = parts[2].equals("1");
        var rows = new ArrayList<Row>();
        int routers = 0;
        int leases = 0;
        for (int index = 3; index < parts.length; index += 5) {
            int[] n = new int[5];
            for (int i = 0; i < n.length; ++i) {
                String value = parts[index + i];
                if (!value.matches("0|[1-9][0-9]{0,3}"))
                    return null;
                n[i] = Integer.parseInt(value);
            }
            var row = new Row(n[0], n[1], n[2], n[3], n[4]);
            if (rows.size() == 2 && row.total() != row.unknown())
                return null;
            if (rows.size() < 2)
                routers += row.total();
            else
                leases += row.total();
            rows.add(row);
        }
        if (routers > CAP || leases > CAP || (routersPartial && routers != CAP)
                || (leasesPartial && leases != CAP))
            return null;
        return new NetDbCounts(routersPartial, leasesPartial, rows);
    }
}
