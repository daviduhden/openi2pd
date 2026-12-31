/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: structured hosts export filter wire mapping.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

public final class HostsExportFilterTest {
    @Test
    public void buildsTheExistingWireCommandForEachScope() {
        assertEquals("HOSTS-EXPORT a primary *",
                HostsExportFilter.command(HostsExportFilter.Scope.ALL, false, "*"));
        assertEquals("HOSTS-EXPORT f all example.i2p",
                HostsExportFilter.command(HostsExportFilter.Scope.FEEDS, true, "example.i2p"));
        assertEquals("HOSTS-EXPORT u primary mix_1-2.example",
                HostsExportFilter.command(
                        HostsExportFilter.Scope.OTHER, false, "mix_1-2.example"));
    }

    @Test
    public void rejectsUnboundedOrWhitespacePrefixes() {
        assertTrue(HostsExportFilter.validPrefix("*"));
        assertTrue(HostsExportFilter.validPrefix("a".repeat(255)));
        assertFalse(HostsExportFilter.validPrefix(""));
        assertFalse(HostsExportFilter.validPrefix(null));
        assertFalse(HostsExportFilter.validPrefix("a".repeat(256)));
        assertFalse(HostsExportFilter.validPrefix("two words"));
        assertFalse(HostsExportFilter.validPrefix(" example.i2p"));
        assertFalse(HostsExportFilter.validPrefix("example.i2p\n"));
        assertFalse(HostsExportFilter.validPrefix("bad/prefix"));
        assertNull(HostsExportFilter.command(HostsExportFilter.Scope.ALL, false, "two words"));
        assertNull(HostsExportFilter.command(null, false, "*"));
    }
}
