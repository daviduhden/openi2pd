/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package org.openi2pd.router;

import static org.junit.Assert.*;
import org.junit.Test;
import java.util.Arrays;

public class NetworkPlanTest {
    @Test public void revisionAndBoundaries() {
        String data = "policy.active=0/0/0/128/1/1/1/1\npolicy.pending=4/0/0/128/7/8/16/16\npolicy.locked=0\n";
        var snapshot = NetworkPlan.snapshot(data);
        assertNotNull(snapshot);
        var pending = snapshot.pending();
        assertEquals("ADMIN NETWORK-POLICY 4/80/1/128/7/8/16/16",
                pending.edit(Arrays.asList("100", "1"), true).command());
        assertNull(pending.edit(Arrays.asList("0", "1"), true));
        assertNull(pending.edit(Arrays.asList("1048577", "1"), true));
        assertNull(NetworkPlan.snapshot(data + "policy.locked=0\n"));
        assertNull(NetworkPlan.snapshot(data.replace("locked=0", "locked=1")));
        assertNull(NetworkPlan.snapshot(data.replace("/7/", "/8/")));
        assertNull(NetworkPlan.snapshot(data.replace("4/", "4294967296/")));
        assertNull(NetworkPlan.snapshot(data.replace("128", "0128")));
    }
}
