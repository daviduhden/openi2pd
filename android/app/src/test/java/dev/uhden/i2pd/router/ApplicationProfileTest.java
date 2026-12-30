/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

/** The recipe grants no generic tunnel replacement or blind retry. */
public final class ApplicationProfileTest {
    private static final String ID = "abcd1234".repeat(4);

    @Test
    public void mailChoicesMatchBothListenersAndNativeManagement() {
        for (var service : MailClient.Service.values()) {
            assertTrue(ApplicationProfile.canManage(service.route));
            var profile = new ApplicationProfile(service.route);
            var expected = service == MailClient.Service.READ
                    ? "ADMailRead|client|7660|110|pop.postman.i2p|0|1"
                    : "ADMailSend|client|7659|25|smtp.postman.i2p|0|1";
            String draft = profile.offer("new", false).encode();
            assertEquals("v1|new|0|" + expected, draft);
            var op = RouterControlOp.TUNNEL_ADMIN;
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"save", draft}));
            assertNull(RouterControlOp.decode(op.code, 0, 0, new String[] {"retire", draft}));
            assertNull(profile.offer("new", true));
            assertNull(profile.offer(draft, false));

            String record = "v1|" + ID + "|18|" + expected;
            assertEquals(op, RouterControlOp.decode(op.code, 0, 0, new String[] {"retire", record}));
            assertEquals(record, profile.offer(record, true).encode());
            assertEquals(record, profile.offer(record, false).encode());
            assertNull(profile.offer(record.replace("|0|1", "|1|1"), true));
            assertNull(profile.offer(record.replace("|0|1", "|0|0"), false));
            assertNull(profile.offer(record.replace("|client|", "|ircclient|"), false));
            assertNull(profile.offer(record.replace("postman", "example"), true));
            assertNull(profile.offer(record.replace("ADMail", "Other"), false));
            assertNull(profile.offer(record.replace("|18|", "|018|"), false));
            assertNull(profile.offer(record.replace("v1|", "v2|") + "|1|2|3|4|5|0|off", true));
            assertNull(profile.offer(null, true));
            assertNull(profile.offer("", false));
        }
    }

    @Test
    public void customIrcRouteCannotRetireAnotherNetworkOrSendMail() {
        var route = new ApplicationRoute("irc", 6668, 6667, "chat.example.i2p");
        assertTrue(ApplicationProfile.canManage(route));
        assertFalse(ApplicationProfile.canManage(null));
        assertFalse(ApplicationProfile.canManage(new ApplicationRoute("irc", 6668, 0, "chat.i2p")));
        assertFalse(ApplicationProfile.canManage(
                new ApplicationRoute("mail", 7660, 25, "pop.postman.i2p")));
        var profile = new ApplicationProfile(route);
        String draft = profile.offer("new", false).encode();
        assertTrue(draft.endsWith("|ADIrc6668|ircclient|6668|6667|chat.example.i2p|0|1"));
        assertEquals(draft, RuntimeAdminPolicy.managed(draft, true).encode());
        String saved = draft.replace("new|0", ID + "|1");
        assertNull(profile.offer(saved.replace("chat.", "other."), true));
        assertNull(profile.offer(saved.replace("6667", "6697"), true));
        assertThrows(IllegalArgumentException.class, () -> new ApplicationProfile(
                new ApplicationRoute("mail", 7660, 110, "other.i2p")));
        assertThrows(IllegalArgumentException.class, () -> new ApplicationProfile(
                new ApplicationRoute("irc", 6668, 0, "chat.i2p")));
    }

    @Test
    public void timeoutIsNotProofOfFailureOrSuccess() {
        assertEquals(R.string.profile_saved, ApplicationTunnels.outcomeLabel(true, "ok"));
        assertEquals(R.string.runtime_admin_control_applied,
                ApplicationTunnels.outcomeLabel(false, "ok"));
        assertEquals(R.string.runtime_admin_control_queued,
                ApplicationTunnels.outcomeLabel(false, "accepted"));
        for (var token : new String[] {null, "", "unavailable", "failed", "ok\n"})
            assertEquals(R.string.admin_unknown, ApplicationTunnels.outcomeLabel(true, token));
    }
}
