/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: synthetic IRC framing and identity-policy vectors.
 */

#include "irc/Protocol.h"

#include <cassert>
#include <string>
#include <string_view>

namespace
{
using namespace openi2pd::irc;
using namespace std::string_view_literals;

void Destinations ()
{
	assert (IsDestination ("chat.test.i2p"));
	assert (IsDestination (std::string (63, 'a') + ".i2p"));
	assert (IsDestination (std::string (52, 'a') + ".b32.i2p"));
	assert (IsDestination (std::string (51, '7') + "q.b32.i2p"));
	for (const auto value : { ""sv, "localhost"sv, "127.0.0.1"sv, "127.0.0.1:6667"sv, "::1"sv,
		"irc.example"sv, "irc.example.i2p."sv, "irc.example.i2p:6667"sv, "irc.i2p/path"sv, ".irc.i2p"sv,
		"irc..i2p"sv, "irc..chat.i2p"sv, "-irc.i2p"sv, "irc-.i2p"sv, "IRC.i2p"sv, "irc.i2p@outside"sv,
		" chat.i2p"sv, "one.i2p,two.i2p"sv, "chat\0.i2p"sv, "chat\r\n.i2p"sv, "console.i2p"sv,
		"chat.proxy.i2p"sv, "router.i2p"sv, "b32.i2p"sv, "invalid.b32.i2p"sv, "invalid.b33.i2p"sv })
		assert (!IsDestination (value));
	assert (!IsDestination (std::string (64, 'a') + ".i2p"));
	assert (!IsDestination (std::string (52, 'a') + ".i2p"));
	assert (!IsDestination (std::string (51, 'a') + "b.b32.i2p"));
	assert (!IsDestination (std::string (51, '8') + "q.b32.i2p"));
}

void Names ()
{
	assert (IsNick ("Client_42") && IsNick ("[client]") && IsNick (std::string (32, 't')));
	assert (IsPrivatePeer ("Client_42") && !IsPrivatePeer ("NickServ") && !IsPrivatePeer ("CS"));
	for (const auto value : { "", "-op", "123", "guest!u@host", "guest-other/host", "one,two", "nick name",
		"#channel", ":nick", "bad\nNICK", "$target", "user@host", "*.i2p" })
		assert (!IsNick (value));
	assert (!IsNick (std::string (33, 't')));
	assert (IsChannel ("#测试") && IsChannel ("&local") && IsChannel ("#Canal"));
	assert (IsChannel ("+local") && IsChannel ("!local"));
	assert (IsChannel ("#" + std::string (49, 'x')) && !IsChannel ("#" + std::string (50, 'x')));
	for (const auto value : { "", "#", "target", "0", "#one,#two", "#one key", "#one:two", "#bad\001" })
		assert (!IsChannel (value));
	assert (Fold ("[A]\\~", CaseMap::Ascii) == "[a]\\~");
	assert (Fold ("[A]\\~", CaseMap::Strict) == "{a}|~");
	assert (Fold ("[A]\\~", CaseMap::Rfc1459) == "{a}|^");
	assert (Equal ("[A]\\~", "{a}|^", CaseMap::Rfc1459) && !Equal ("[A]\\~", "{a}|^", CaseMap::Ascii));
}

void Lines ()
{
	// RFC 2812, section 2.3.1. The filter counts every prefix byte.
	const auto line = "PING :" + std::string (MaxLine - 6, 'z');
	assert (Parse (line) && !Parse (line + 'z'));
	assert (Parse ("@" + std::string (MaxTags, 'a') + " PING :x"));
	assert (!Parse ("@" + std::string (MaxTags + 1, 'a') + " PING :x"));
	assert (Parse ("001 1 2 3 4 5 6 7 8 9 10 11 12 13 14 :more fields"));
	assert (!Parse ("001 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16"));
	for (const auto value : { ""sv, ":server"sv, ": PING"sv, " PING"sv, "@onlytag"sv, "@ PING"sv,
		"@; PING"sv, "@a;;b PING"sv, "@=b PING"sv, "A11"sv, "12"sv, "1234"sv, "PI-NG"sv,
		"PING :x\r\n"sv, "PING :\0"sv, "PING :\x1b[31m"sv, "PING :\xc0\x80"sv, "PING :\xed\xa0\x80"sv,
		"PING :\xc2\x9b"sv, "PING :\xe2\x80\xae"sv, "PING :\xe2\x80\xa8"sv })
		assert (!Parse (value));
	const auto chat = Parse ("@time=2026-12-30T00:00:00.123Z;account=alice;+x=y\\sz :Alice!user@host PrIvMsG #room :Hola 世界");
	assert (chat && chat->verb == "privmsg" && chat->count == 2 && chat->Sender () == "Alice");
	assert (chat->time == "2026-12-30T00:00:00.123Z" && chat->account == "alice");
	assert (chat->parameters[0] == "#room" && chat->Last () == "Hola 世界");
	const auto duplicate = Parse ("@account=alice;account=bob;time=bad :server NOTICE user :");
	assert (duplicate && duplicate->account == "bob" && duplicate->time.empty () && duplicate->Last ().empty ());
	const auto action = Parse (":Alice PRIVMSG #room :\001ACTION waves\001");
	assert (action && action->action && action->Last () == "waves");
	for (const auto value : { ":n PRIVMSG me :\001DCC CHAT\001", ":n NOTICE me :\001ACTION waves\001",
		":n PRIVMSG me :\001VERSION\001", ":n PRIVMSG me :\001ACTION \001",
		":n PRIVMSG me :\001ACTION waves\001\001DCC CHAT\001", ":n PRIVMSG me :x\001ACTION waves\001" })
		assert (!Parse (value));
	for (const auto value : { "DCC SEND x", ": XDCC SEND", " dCc chat", "?OTRv23?", "test ?OTR:abc.", "\177" })
		assert (!IsChatText (value));
}

void Frames ()
{
	// Synthetic containers exercise framing only, never OTR authentication.
	assert (IsFrame ("?OTRv3?") && IsFrame ("?OTRv23?"));
	assert (IsFrame ("?OTR:AAAA."));
	assert (IsFrame ("?OTR,1,2,?OTR:AAAA,"));
	assert (IsFrame ("?OTR|0123abcd|00000000,00002,00002,AA==.,"));
	assert (IsFrame ("?OTR|abc|0,00001,00001,?OTR:AA==.,"));
	assert (IsFrame ("?OTR:" + std::string (MaxFrame - 6, 'a') + "."));
	assert (!IsFrame ("?OTR:" + std::string (MaxFrame - 5, 'a') + "."));
	assert (MaxFrame > 350 && IsFrame ("?OTR:" + std::string (400, 'a') + "."));
	for (const auto value : { "plain", "?OTR", "?OTR?", "?OTRv1?", "?OTRv3? message", "?OTRv3?\r\nQUIT",
		"?OTR:.", "?OTR:AAAA", "?OTR:AAAA.\n", "?OTR,0,1,msg,", "?OTR,2,1,msg,", "?OTR,1,65,?OTR:AA,",
		"?OTR,1,2,,", "?OTR,1,1,AA.,", "?OTR,2,2,AA,", "?OTR|bad|zz,1,2,?OTR:AA,",
		"?OTR|000000001|0,1,2,?OTR:AA,", "?OTR,1,2,?OTR,1,2,AA,", "?OTR,2,3,AAAA\r\n," })
		assert (!IsFrame (value));
}

void OperatorInput ()
{
	for (const auto line : { " /msg Peer marker", "   /otr verify marker", "\xc2\xa0/msg Peer marker",
		"\xe3\x80\x80 /notice #room marker", "/PASS marker", " :/AUTHENTICATE marker",
		"/notice NS marker", "/msg nIcKsErV marker", "/msg Bob : identify marker",
		"/msg NickServ@network marker", "/raw PASS marker", "/quote AUTHENTICATE marker",
		"/mode +k marker", "/mode #room -k marker", "/join #room marker", "/topic #room :pass marker",
		"/away password marker", "/me AUTH marker", "/msg #room login\xc2\xa0marker" })
		assert (ReservedInput (line));
	for (const auto line : { "  hello", "passes", "identifiable", "/msg #room hello ", "/query Peer ",
		"/mode #room +o Nick", "/join #room ", "/topic #room :public", "/otr verify AABB CCDD" })
		assert (!ReservedInput (line));
}
}

int main ()
{
	Destinations ();
	Names ();
	Lines ();
	Frames ();
	OperatorInput ();
}
