/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 */
package dev.uhden.i2pd.router;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import java.util.List;

import org.junit.Test;

/** Synthetic snapshots only. No router, Binder, native session or network. */
public final class IrcPresentationTest {
    private static IrcClient.Snapshot view(
            long selection, IrcClient.Phase phase, String nick, String target, boolean plain) {
        return new IrcClient.Snapshot(selection, phase, nick, target, "", true,
                List.of("#garden"), plain ? List.of("Robin") : List.of(), List.of(),
                List.of(), List.of(), plain, false);
    }

    private static IrcClient.Snapshot online(String target, boolean plain) {
        return view(1, IrcClient.Phase.ONLINE, "Finch", target, plain);
    }

    private static IrcClient.Event event(long id, IrcClient.Kind kind, String text) {
        return new IrcClient.Event(id, kind, "Robin", "#garden", text, "", "");
    }

    @Test
    public void routeFieldsKeepExactAsciiSyntaxAndPortZero() {
        assertEquals(1024, IrcPresentation.port("1024", 1024));
        assertEquals(65535, IrcPresentation.port("65535", 1024));
        assertEquals(0, IrcPresentation.port("0", 0));
        assertEquals(-1, IrcPresentation.port("1023", 1024));
        assertEquals(-1, IrcPresentation.port("0", 1024));
        for (String value : new String[] {null, "", "00", "06667", " 6667", "+6667", "6667\n",
                     "−1", "６６６７", "65536", "123456789012345"})
            assertEquals(-1, IrcPresentation.port(value, 0));
    }

    @Test
    public void validateAliasesAndChannelBytesBeforeAdmission() {
        for (String nick : List.of("Finch", "[bird]", "bird_2", "A".repeat(32)))
            assertTrue(IrcPresentation.peer(nick));
        for (String nick : new String[] {null, "", "-name", "1bird", "A".repeat(33), "bird host",
                     "IRCSeRV", "ns", "CS", "os", "hs", "ms", "bS", "Q", "x", "鳥"})
            assertFalse(IrcPresentation.peer(nick));
        assertTrue(IrcPresentation.channel("#" + "界".repeat(16) + "a"));
        assertTrue(IrcPresentation.channel("&сад"));
        assertTrue(IrcPresentation.channel("+room"));
        assertTrue(IrcPresentation.channel("!room"));
        for (String value : new String[] {null, "", "#", "room", "#a,b", "#a:b", "#a b",
                     "#a\u00a0b", "#a\u202eb", "#a\u0000b", "#a\ud800", "#a\udc00",
                     "#" + "界".repeat(16) + "ab", "#" + "a".repeat(50)})
            assertFalse(IrcPresentation.channel(value));
    }

    @Test
    public void chatPreservesWireOverheadAndRejectsCommandsAndControls() {
        var channel = online("#a", false);
        // PRIVMSG plus the two-byte target and trailing delimiter.
        String exact = "🌿".repeat(124) + "ab";
        assertTrue(IrcPresentation.message(channel, exact));
        assertFalse(IrcPresentation.message(channel, exact + "c"));
        assertTrue(IrcPresentation.message(channel, "Здравствуй, 世界"));
        assertTrue(IrcPresentation.discardAfterRefusal(" /msg Robin test"));
        assertTrue(IrcPresentation.discardAfterRefusal("  :identify"));
        assertFalse(IrcPresentation.discardAfterRefusal(exact + "c"));
        for (String text : List.of("", "   ", "/join #a", " /msg Robin test",
                     "\u2007/notice #a test", ": /topic", "pass", ":iDeNtIfY\u00a0",
                     "register", "DCC SEND", "xDcc", "abc?OTR", "one\ntwo", "one\rtwo",
                     "\u0001ACTION", "\u009f", "\u2066", "\u2029", "\u034f", "\ud800"))
            assertFalse(IrcPresentation.message(channel, text));
        assertFalse(IrcPresentation.message(online("", true), "Hello"));
        assertFalse(IrcPresentation.message(online("Robin", false), "Hello"));
        assertTrue(IrcPresentation.message(online("Robin", true), "Hello"));
    }

    @Test
    public void commandEditorCannotEnableDirectMessagesOrCarryKeys() {
        var blocked = online("#garden", false);
        var allowed = online("#garden", true);
        for (String line : List.of("/join #garden", "/switch #garden", "/close", "/names",
                     "/list", "/who #garden", "/mode", "/mode #garden", "/mode #garden +im",
                     "/mode +o Robin",
                     "/topic :Flowers", "/me waves", "/msg #garden hello", "/msg #garden /hello",
                     "/clear"))
            assertTrue(IrcPresentation.command(blocked, line));
        for (String line : List.of("/query Robin", "/msg Robin hello", "/NoTiCe Robin hi")) {
            assertFalse(IrcPresentation.command(blocked, line));
            assertTrue(IrcPresentation.command(allowed, line));
        }
        for (String line : List.of("/connect", "/reconnect", "/server", "/network",
                     "/otr policy plain", "/raw", "/quote", "/DCC", "/msg NickServ test",
                     "/msg Robin :identify", "/msg Robin /pass", "/msg #garden /join #other",
                     "/me login", "/away /oper", "/topic #room :pass",
                     "/join #garden extra", "/mode #garden +k extra", "/MODE +ks", "/mode -k",
                     "/join #a\n/part", "/join #a\u202e", " /list", "hello", "/unknown"))
            assertFalse(IrcPresentation.command(allowed, line));
        var registering = view(1, IrcClient.Phase.REGISTERING, "Finch", "", false);
        assertTrue(IrcPresentation.command(registering, "/nick Robin"));
        assertFalse(IrcPresentation.command(registering, "/join #garden"));
        assertFalse(IrcPresentation.canChat(registering));
    }

    @Test
    public void aRepeatedLabelCannotReviveAnOldEditor() {
        var before = online("#garden", false);
        assertTrue(IrcPresentation.sameSelection(before, online("#garden", false)));
        assertFalse(IrcPresentation.sameSelection(null, before));
        assertFalse(IrcPresentation.sameSelection(before, online("#other", false)));
        assertFalse(IrcPresentation.sameSelection(before, online("#garden", true)));
        assertFalse(IrcPresentation.sameSelection(before,
                view(2, IrcClient.Phase.ONLINE, "Finch", "#garden", false)));
        assertFalse(IrcPresentation.sameSelection(before,
                view(1, IrcClient.Phase.ONLINE, "Robin", "#garden", false)));
        assertFalse(IrcPresentation.sameSelection(before,
                view(1, IrcClient.Phase.CLOSING, "Finch", "#garden", false)));
    }

    @Test
    public void mentionIsAnAsciiNicknameTokenNotAnArbitrarySubstring() {
        assertTrue(IrcPresentation.mentions("Hello, @FiNcH!", "Finch"));
        assertTrue(IrcPresentation.mentions("[bird], доброе утро", "[Bird]"));
        assertFalse(IrcPresentation.mentions("goldfinch", "Finch"));
        assertFalse(IrcPresentation.mentions("Finch_2", "Finch"));
        assertFalse(IrcPresentation.mentions("Finch-bird", "Finch"));
        assertFalse(IrcPresentation.mentions("Finch", ""));
    }

    @Test
    public void filteringCannotProbeSuppressedTextOrUntrustedErrorDetails() {
        var message = event(1, IrcClient.Kind.MESSAGE, "Листья 🌿");
        var secret = event(2, IrcClient.Kind.NOTICE, ":AUTH");
        var error = event(3, IrcClient.Kind.ERROR, "detail");
        var frame = event(4, IrcClient.Kind.MESSAGE, "prefix ?OTR");
        var events = List.of(message, secret, error, frame);
        assertSame(events, IrcPresentation.matching(events, ""));
        assertEquals(4, IrcPresentation.matching(events, "robin").size());
        assertEquals(1, IrcPresentation.matching(events, "ЛИСТЬЯ").size());
        assertSame(message, IrcPresentation.matching(events, "🌿").get(0));
        for (String query : List.of("auth", "detail", "OTR"))
            assertTrue(IrcPresentation.matching(events, query).isEmpty());
        assertEquals("433", IrcPresentation.eventBody(event(5, IrcClient.Kind.ERROR, "433")));
        assertEquals("", IrcPresentation.eventBody(event(6, IrcClient.Kind.OTR, "hidden")));
        assertEquals("#other", IrcPresentation.eventBody(event(7, IrcClient.Kind.INVITE, "#other")));
        assertEquals("a b🌿", IrcPresentation.visible("a\u202e\nb🌿"));
    }
}
