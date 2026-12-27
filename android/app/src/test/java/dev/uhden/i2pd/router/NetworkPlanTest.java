/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.*;
import org.junit.Test;
import java.util.Arrays;

public class NetworkPlanTest {
    @Test
    public void revisionAndBoundaries() {
        String data = "policy.active=0/0/0/128/1/1/1/1\npolicy.pending=4/0/0/128/7/8/16/"
                + "16\npolicy.locked=0\n";
        var snapshot = NetworkPlan.snapshot(data);
        assertNotNull(snapshot);
        assertNull(snapshot.rollback());
        String prior = "policy.previous=3/32/0/128/1/1/1/1\n";
        var restored = NetworkPlan.snapshot(data + prior);
        assertNotNull(restored);
        assertEquals("ADMIN NETWORK-POLICY 4/32/0/128/1/1/1/1", restored.rollback().command());
        assertNull(NetworkPlan.snapshot(data + prior + prior));
        assertNull(NetworkPlan.snapshot(data + prior.replace("=3/", "=2/")));
        var pending = snapshot.pending();
        assertEquals("ADMIN NETWORK-POLICY 4/80/1/128/7/8/16/16",
                pending.edit(Arrays.asList("100", "1"), true).command());
        assertNull(pending.edit(Arrays.asList("0", "1"), true));
        assertNull(pending.edit(Arrays.asList("1048577", "1"), true));
        assertNull(NetworkPlan.snapshot(data + "policy.locked=0\n"));
        assertNull(NetworkPlan.snapshot(data).observed());
        String sample = data + "policy.observed=2048/512\n";
        assertEquals("2048/512", NetworkPlan.snapshot(sample).observed());
        assertNull(NetworkPlan.snapshot(sample + "policy.observed=1/2\n"));
        assertNull(NetworkPlan.snapshot(data + "policy.observed=1048577/2\n"));
        assertNull(NetworkPlan.snapshot(data + "policy.observed=0/1\n"));
        assertNull(NetworkPlan.snapshot(data.replace("locked=0", "locked=1")));
        assertNull(NetworkPlan.snapshot(data.replace("/7/", "/8/")));
        assertNull(NetworkPlan.snapshot(data.replace("4/", "4294967296/")));
        assertNull(NetworkPlan.snapshot(data.replace("128", "0128")));
    }
}
