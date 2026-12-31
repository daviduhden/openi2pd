/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: scripted IRC exchanges with an explicit monotonic clock.
 */

#include "irc/Session.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include "libi2pd_client/I2PTunnel.h"

namespace
{
using namespace openi2pd::irc;
using namespace std::chrono_literals;
using namespace std::string_view_literals;
constexpr Session::Time Start { };

Configuration Profile ()
{
	return { "chat.test.i2p", 6669, "Client", { "#room" }, false, Privacy::RequireOtr, { } };
}

void Expect (Session & session, std::string_view line)
{
	assert (session.Pending () == line);
	session.Consume (1);
	assert (session.Pending () == line.substr (1));
	session.Consume (line.size () - 1);
}

void Register (Session & session)
{
	assert (session.Command ("/connect", Start));
	assert (session.State () == Phase::Connecting && session.Pending ().empty ());
	session.Opened (Start);
	assert (session.State () == Phase::Registering);
	Expect (session, "CAP LS 302\r\n");
	Expect (session, "NICK Client\r\n");
	Expect (session, "USER guest 0 * :guest\r\n");
	assert (session.Pending ().empty () && !session.Command ("/join #room", Start));
}

void Welcome (Session & session, std::string_view features = { })
{
	assert (session.Feed (":srv 001 Client :Welcome\r", Start));
	assert (session.State () == Phase::Registering && session.Pending ().empty ());
	assert (session.Feed ("\n", Start));
	assert (session.State () == Phase::Online);
	if (!features.empty ()) assert (session.Feed (features, Start));
	Expect (session, "JOIN #room\r\n");
	assert (session.Target ().empty () && !session.Command ("too early", Start));
	assert (session.Feed (":Client!user@host JOIN :#room\r\n:srv 353 Client = #room :Client\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (session.Target () == "#room" && session.Channels ().size () == 1);
	session.Clear ();
}

void Registration ()
{
	auto bad = Profile ();
	bad.privacy = static_cast<Privacy> (99);
	assert (!Valid (bad));
	bad.privacy = Privacy::RequireOtr;
	bad.port = 0;
	assert (!Valid (bad));
	bad.port = 80;
	assert (!Valid (bad));
	bad.port = 6669;
	bad.channels.push_back ("#ROOM");
	assert (!Valid (bad));
	bad.channels.clear ();
	bad.nick = "Client\r\nPASS marker";
	Session refused (bad);
	assert (!refused.Command ("/connect", Start) && refused.State () == Phase::Closed);

	Session early (Profile ());
	assert (early.Command ("/connect", Start));
	early.Opened (Start);
	assert (!early.Feed (":srv 001 Client :Early\r\n", Start));
	assert (early.State () == Phase::Offline && early.Pending ().empty ());

	Session session (Profile ());
	Register (session);
	assert (session.Feed (":srv CAP Other LS :server-time\r\n", Start));
	assert (session.Pending ().empty ());
	assert (session.Feed (":srv CAP * LS * :multi-prefix sasl=PLAIN\r\n", Start));
	assert (session.Pending ().empty ());
	assert (session.Feed ("PING :during registration\r\n:srv CAP * LS :server-time account-tag\r\n", Start));
	Expect (session, "PONG :during registration\r\n");
	assert (session.Feed (":srv CAP * ACK :account-tag multi-prefix server-time\r\n", Start));
	assert (session.Capabilities ().empty ());
	Expect (session, "CAP REQ :account-tag multi-prefix server-time\r\n");
	assert (session.Feed (":srv CAP * ACK :account-tag multi-prefix\r\n", Start));
	assert (session.Capabilities ().empty () && session.Pending ().empty ());
	assert (session.Feed (":srv CAP * ACK :server-time\r\n", Start));
	Expect (session, "CAP END\r\n");
	assert (session.Capabilities ().size () == 3 && !session.Capabilities ().contains ("sasl"));
	assert (session.Feed (":srv 433 * Client :marker\r\n", Start));
	assert (session.Events ().back ().text == "433" && session.Command ("/nick Client", Start));
	Expect (session, "NICK Client\r\n");
	const auto registering = session.SelectionSerial ();
	assert (session.Feed (":srv 001 Client :Welcome\r\n:srv 005 Client CASEMAPPING=ascii NICKLEN=7 "
		"CHANNELLEN=10 CHANTYPES=# PREFIX=(ov)@+ :supported\r\n", Start));
	Expect (session, "JOIN #room\r\n");
	assert (session.Mapping () == CaseMap::Ascii);
	assert (session.SelectionSerial () == registering + 2); // Welcome and new name equivalence.
	assert (session.Feed (":srv 005 Client CASEMAPPING=ascii :supported\r\n", Start));
	assert (session.SelectionSerial () == registering + 2);
	assert (!session.Command ("/nick eight888", Start));
	assert (!session.Command ("/join #longchannel", Start));
	assert (!session.Command ("/join &local", Start));
	assert (session.Feed (":Client JOIN #room\r\n:srv 353 Client = #room :@+Ann +Bob bad!user@host\r\n", Start));
	assert (session.Events ().back ().kind == Kind::Names && session.Events ().back ().text == "@+Ann +Bob");
	assert (session.Feed ("@time=2026-12-30T01:02:03.456Z;account=alice :Ann!user@host PRIVMSG #ROOM :Hi\r\n", Start));
	const auto & chat = session.Events ().back ();
	assert (chat.time == "2026-12-30T01:02:03.456Z" && chat.account == "alice" && chat.sender == "Ann");
	assert (session.Feed (":srv CAP Client DEL :server-time\r\n:srv CAP Client NEW :away-notify sasl\r\n", Start));
	Expect (session, "CAP REQ :away-notify\r\n");
	assert (session.Feed (":srv CAP Client ACK :away-notify\r\n@time=2026-12-30T01:02:03.456Z :Ann AWAY :gone\r\n", Start));
	assert (session.Events ().back ().time.empty () && session.Events ().back ().text == "gone");
	assert (session.Pending ().empty ());

	Session legacy (Profile ());
	Register (legacy);
	assert (legacy.Feed (":srv CAP * LS :sasl unknown\r\n", Start));
	Expect (legacy, "CAP END\r\n");
	Welcome (legacy);
	Session rejected (Profile ());
	Register (rejected);
	assert (rejected.Feed (":srv CAP * LS :account-tag server-time\r\n", Start));
	Expect (rejected, "CAP REQ :account-tag server-time\r\n");
	assert (rejected.Feed (":srv CAP * ACK :account-tag\r\n", Start));
	assert (rejected.Feed (":srv CAP * NAK :server-time\r\n", Start));
	Expect (rejected, "CAP END\r\n");
	assert (rejected.Capabilities ().empty ());
	Welcome (rejected);
	assert (rejected.Feed (":srv CAP Client NEW :multi-prefix\r\n", Start));
	Expect (rejected, "CAP REQ :multi-prefix\r\n");
	assert (rejected.Feed (":srv CAP Client NEW :server-time\r\n:srv CAP Other ACK :multi-prefix\r\n", Start));
	assert (rejected.Pending ().empty () && rejected.Capabilities ().empty ());
	assert (rejected.Feed (":srv CAP Client ACK :multi-prefix\r\n", Start));
	Expect (rejected, "CAP REQ :server-time\r\n");
	assert (rejected.Capabilities ().size () == 1 && rejected.Capabilities ().contains ("multi-prefix"));
	Session withdrawn (Profile ());
	Register (withdrawn);
	assert (withdrawn.Feed (":srv CAP * LS :away-notify\r\n", Start));
	Expect (withdrawn, "CAP REQ :away-notify\r\n");
	assert (withdrawn.Feed (":srv CAP * DEL :away-notify\r\n", Start));
	Expect (withdrawn, "CAP END\r\n");
	assert (withdrawn.Capabilities ().empty ());
	Session renamed (Profile ());
	Register (renamed);
	assert (renamed.Feed (":srv 433 * Client :unavailable\r\n", Start));
	assert (renamed.Command ("/nick Client2", Start));
	Expect (renamed, "NICK Client2\r\n");
	assert (renamed.Feed (":srv CAP Client2 LS :\r\n", Start));
	Expect (renamed, "CAP END\r\n");
	assert (renamed.Feed (":srv 001 Client2 :Welcome\r\n", Start));
	assert (renamed.State () == Phase::Online && renamed.Nick () == "Client2");
	for (const auto line : { ":srv CAP * LS * :multi-prefix\r\n", ":srv CAP * LS :multi-prefix\r\n",
		":srv CAP * LS :\r\n" })
	{
		Session premature (Profile ());
		Register (premature);
		assert (premature.Feed (line, Start));
		assert (!premature.Feed (":srv 001 Client :Early\r\n", Start));
		assert (premature.State () == Phase::Offline && premature.Pending ().empty ());
	}
}

void SplitReplies ()
{
	Session session (Profile ());
	assert (session.Command ("/connect", Start));
	session.Opened (Start);
	assert (session.Feed (":srv CAP * LS :server-", Start));
	Expect (session, "CAP LS 302\r\n");
	Expect (session, "NICK Client\r\n");
	Expect (session, "USER guest 0 * :guest\r\n");
	assert (session.Feed ("time\r\n:srv CAP * LS :multi-prefix\r\n", Start));
	assert (session.Feed (":srv CAP * ACK :multi-", Start));
	Expect (session, "CAP REQ :multi-prefix\r\n");
	assert (session.Feed ("prefix\r\n:Peer!u@host CAP * ACK :multi-prefix\r\n", Start));
	assert (session.Capabilities ().empty () && session.Pending ().empty ());
	assert (session.Feed (":srv CAP * ACK :multi-prefix\r\n", Start));
	Expect (session, "CAP END\r\n");
	assert (session.Feed (":srv 001 Client :Welcome\r\n", Start));
	assert (session.Pending () == "JOIN #room\r\n");
	session.Consume (1);
	assert (session.Feed (":srv 473 Client #room :early\r\n:Client JOIN #ro", Start));
	Expect (session, "OIN #room\r\n");
	assert (session.Feed ("om\r\n:srv 473 Other #room :unrelated\r\n:srv 404 Client #room :unrelated\r\n", Start));
	assert (session.Channels ().empty () && !session.Command ("/join #ROOM", Start));
	assert (session.Feed (":Client JOIN #room\r\n:srv 353 Client = #room :Client\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (session.MembersComplete ("#room"));
	session.Clear ();
	assert (session.Command ("/names", Start) && !session.Command ("/names #ROOM", Start));
	assert (session.Feed (":srv 353 Client = #room :Client Early\r\n:srv 366 Client #ro", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Feed ("om :End\r\n", Start));
	assert (session.Events ().empty () && !session.Command ("/names", Start));
	assert (session.Feed (":srv 353 Client = #room :Client @+Bob\r\n:srv 366 Client #room :End\r\n", Start));
	assert (session.MembersComplete ("#room") && session.Members ("#room").size () == 2);
	assert (session.Members ("#room").back ().prefixes == "@+");
	assert (session.Command ("/nick Other", Start));
	assert (session.Feed (":srv 433 Client Other :too ", Start));
	Expect (session, "NICK Other\r\n");
	assert (session.Feed ("early\r\n", Start) && !session.Command ("/nick Third", Start));
	assert (session.Feed (":srv 433 Client Other :busy\r\n", Start));
	assert (session.Command ("/nick Third", Start));
	Expect (session, "NICK Third\r\n");
	assert (session.Feed (":Client NICK Third\r\n", Start) && session.Nick () == "Third");

	Session early (Profile ());
	assert (early.Command ("/connect", Start));
	early.Opened (Start);
	Expect (early, "CAP LS 302\r\n");
	Expect (early, "NICK Client\r\n");
	assert (early.Feed (":srv 001 Client :Wel", Start));
	Expect (early, "USER guest 0 * :guest\r\n");
	assert (!early.Feed ("come\r\n", Start) && early.State () == Phase::Offline);
}

void CapabilityChanges ()
{
	Session session (Profile ());
	assert (session.Command ("/connect", Start));
	session.Opened (Start);
	assert (session.Feed (":srv CAP * NEW :account-", Start));
	Expect (session, "CAP LS 302\r\n");
	Expect (session, "NICK Client\r\n");
	Expect (session, "USER guest 0 * :guest\r\n");
	assert (session.Feed ("notify\r\n:srv CAP * LS :multi-prefix server-time\r\n"
		"PING :first\r\n:srv CAP * DEL :server-time\r\n", Start));
	// Only the untouched request can be rebuilt after a withdrawal.
	Expect (session, "PONG :first\r\n");
	Expect (session, "CAP REQ :multi-prefix\r\n");
	for (const auto line : { ":srv CAP * ACK :multi-prefix account-tag\r\n",
		":srv CAP * ACK :multi-prefix -multi-prefix\r\n", ":srv CAP * ACK :multi-prefix=value\r\n" })
	{
		assert (session.Feed (line, Start));
		assert (session.Capabilities ().empty () && session.Pending ().empty ());
	}
	assert (session.Feed (":srv CAP * ACK :multi-prefix\r\n:srv CAP * NEW :server-time\r\n", Start));
	Expect (session, "CAP END\r\n");
	assert (session.Feed (":srv CAP Client NEW :account-tag\r\n", Start));
	assert (session.Pending ().empty () && session.Capabilities ().size () == 1);
	assert (session.Feed (":srv 001 Client :Welcome\r\n", Start));
	Expect (session, "CAP REQ :account-tag server-time\r\n");
	Expect (session, "JOIN #room\r\n");
	// DEL must not turn a partial ACK into a complete verdict.
	assert (session.Feed (":srv CAP Client ACK :account-tag\r\n:srv CAP Client DEL :server-time\r\n"
		":srv CAP Client NEW :server-time\r\n", Start));
	assert (session.Capabilities ().size () == 1 && session.Pending ().empty ());
	assert (session.Feed (":srv CAP Client ACK :server-time\r\n", Start));
	assert (session.Capabilities ().contains ("account-tag") && !session.Capabilities ().contains ("server-time"));
	Expect (session, "CAP REQ :server-time\r\n");
	assert (session.Feed (":srv CAP Client NAK :server-time\r\n", Start));
	assert (session.Pending ().empty () && session.Capabilities ().size () == 2);

	Session partial (Profile ());
	Register (partial);
	assert (partial.Feed (":srv CAP * LS :account-tag server-time\r\n", Start));
	partial.Consume (1);
	assert (partial.Feed (":srv CAP * DEL :server-time\r\n:srv CAP * ACK :account-tag\r\n", Start));
	Expect (partial, "AP REQ :account-tag server-time\r\n");
	assert (partial.Feed (":srv CAP * ACK :server-time\r\n", Start));
	assert (partial.Pending ().empty () && partial.Capabilities ().empty ());
	assert (partial.Feed (":srv CAP * ACK :account-tag\r\n", Start));
	assert (partial.Capabilities ().size () == 1 && partial.Capabilities ().contains ("account-tag"));
	Expect (partial, "CAP END\r\n");
	Welcome (partial);
}

void NegotiatedTags ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session);
	constexpr auto tagged = "@time=2012-06-30T23:59:60.419Z;account=alice :Ann PRIVMSG #room :test\r\n"sv;
	assert (session.Feed (":srv CAP Client NEW :account-tag server-time\r\n", Start));
	Expect (session, "CAP REQ :account-tag server-time\r\n");
	assert (session.Feed (":srv CAP Client ACK :account-tag\r\n", Start));
	assert (session.Feed (tagged, Start));
	assert (session.Events ().back ().time.empty () && session.Events ().back ().account.empty ());
	assert (session.Feed (":srv CAP Client ACK :server-time\r\n", Start));
	assert (session.Feed (tagged, Start));
	assert (session.Events ().back ().time == "2012-06-30T23:59:60.419Z" && session.Events ().back ().account == "alice");
	for (const auto invalid : { "2025-02-29T12:34:56.789Z", "2024-13-01T12:34:56.789Z",
		"2024-02-29T24:34:56.789Z", "2024-02-29T12:60:56.789Z", "2024-02-29T12:34:60.789Z" })
	{
		assert (session.Feed (std::string ("@time=") + invalid + ";account=one\\stwo;+account=one"
			" :Ann PRIVMSG #room :valid body\r\n", Start));
		const auto & event = session.Events ().back ();
		assert (event.text == "valid body" && event.time.empty () && event.account.empty ());
	}
	std::string tags = "time=2024-02-29T12:34:56.789Z;account=bob;x=";
	tags.resize (MaxTags, 'a');
	std::string line = "@" + tags + " :Bob PRIVMSG #room :";
	const auto length = MaxLine - line.size ();
	line.append (length, 'b');
	assert (session.Feed (line + "\r\n", Start));
	assert (session.Events ().back ().time == "2024-02-29T12:34:56.789Z" && session.Events ().back ().account == "bob");
	assert (session.Events ().back ().text.size () == length);
	const auto count = session.Events ().size ();
	assert (session.Feed ("@" + tags + "a :Bob PRIVMSG #room :oversize\r\n", Start));
	assert (session.Events ().size () == count);
	assert (session.Feed (":srv CAP Client DEL :account-tag server-time\r\n", Start));
	assert (session.Feed (tagged, Start));
	assert (session.Events ().back ().time.empty () && session.Events ().back ().account.empty ());
}

void ModernCaps ()
{
	Session session (Profile ());
	Register (session);
	assert (session.Feed (":srv CAP * LS :cap-notify message-tags server-time sasl\r\n", Start));
	Expect (session, "CAP REQ :cap-notify message-tags server-time\r\n");
	assert (session.Feed (":srv CAP * ACK :cap-notify message-tags\r\n", Start));
	assert (session.Capabilities ().empty () && session.Pending ().empty ());
	assert (session.Feed (":srv CAP * ACK :server-time\r\n", Start));
	Expect (session, "CAP END\r\n");
	assert (session.Capabilities ().size () == 3 && session.Capabilities ().contains ("cap-notify")
		&& session.Capabilities ().contains ("message-tags") && session.Capabilities ().contains ("server-time"));
	assert (session.Feed (":srv 001 Client :Welcome\r\n", Start));
	Expect (session, "JOIN #room\r\n");
	assert (session.Feed (":Client JOIN #room\r\n:srv 353 Client = #room :Client Ann\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (session.Feed ("@time=2026-12-30T00:00:00.000Z;account=alice;+draft/reply=42 "
		":Ann PRIVMSG #room :tagged\r\n", Start));
	assert (session.Events ().back ().text == "tagged" && session.Events ().back ().sender == "Ann");
	assert (session.Events ().back ().time == "2026-12-30T00:00:00.000Z");
	assert (session.Events ().back ().account.empty ());
}

void ServerFeatures ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session, ":srv 005 Client NICKLEN=6 CHANNELLEN=5 CHANTYPES=# :supported\r\n");
	assert (session.Feed (":srv 005 Other CASEMAPPING=ascii -NICKLEN -CHANNELLEN :ignored\r\n"
		":srv 005 Client PREFIX=(ov)@+ :CASEMAPPING=ascii\r\n"
		":Peer!u@host 332 Client #room :marker\r\n:srv 332 Other #room :marker\r\n"
		":srv 322 Other #room 5 :marker\r\n:srv 324 Other #room +k marker\r\n"
		":srv 442 Other #room :marker\r\n:srv 311 Other Bob u host * :marker\r\n", Start));
	assert (session.Mapping () == CaseMap::Rfc1459 && session.Events ().empty ());
	assert (session.Topic ("#room").empty () && session.MembersComplete ("#room"));
	assert (!session.Command ("/nick Seventh", Start) && !session.Command ("/join #longer", Start));
	assert (session.Command ("/query Seventh", Start));
	assert (!session.Command ("private", Start) && session.Pending ().empty ());
	assert (!session.Command ("/join &one", Start));
	assert (session.Feed (":srv 005 CLIENT NICKLEN=7 CHANNELLEN=7 CHANTYPES :supported\r\n", Start));
	assert (session.Command ("/query Eight888", Start) && !session.Command ("/nick Eight888", Start));
	assert (session.Command ("/otr policy plain", Start) && session.Command ("longer peer", Start));
	Expect (session, "PRIVMSG Eight888 :longer peer\r\n");
	assert (!session.Command ("/join #longer", Start) && session.Command ("/switch #room", Start));
	assert (session.Feed (":srv 005 Client -CHANTYPES -NICKLEN=8 CHANNELLEN=0 :supported\r\n", Start));
	assert (session.Command ("/join &longer", Start) && !session.Command ("/join #longest", Start));
	Expect (session, "JOIN &longer\r\n");
	assert (session.Feed (":srv 473 Client &longer :invite only\r\n", Start));
	assert (session.Command ("/join &longer", Start));
	Expect (session, "JOIN &longer\r\n");
	assert (session.Feed (":Client JOIN &longer\r\n", Start) && session.Channels ().size () == 2);
	assert (!session.Command ("/nick Eight888", Start));
	assert (session.Feed (":srv 005 Client -NICKLEN -CHANNELLEN :supported\r\n", Start));
	assert (session.Command ("/nick Eight888", Start) && session.Command ("/join #longest", Start));
	Expect (session, "NICK Eight888\r\n");
	assert (session.Feed (":srv 433 Client Eight888 :taken\r\n", Start));
	Expect (session, "JOIN #longest\r\n");
	assert (session.Feed (":srv 005 Client NICKLEN=999 CHANNELLEN=999 :supported\r\n", Start));
	assert (!session.Command ("/query " + std::string (MaxNick + 1, 'a'), Start));
	assert (!session.Command ("/join #" + std::string (MaxChannel, 'a'), Start));

	auto config = Profile ();
	config.channels.clear ();
	Session mapping (config);
	Register (mapping);
	assert (mapping.Feed (":srv 001 Client :Welcome\r\n:srv 005 Client CASEMAPPING=ascii :supported\r\n", Start));
	assert (mapping.Mapping () == CaseMap::Ascii);
	assert (mapping.Feed (":srv 005 Client -CASEMAPPING :supported\r\n", Start));
	assert (mapping.Mapping () == CaseMap::Rfc1459);
	assert (mapping.Feed (":srv 005 Client CASEMAPPING=ascii :supported\r\n", Start));
	assert (mapping.Command ("/join #[x]", Start) && mapping.Command ("/join #{x}", Start));
	Expect (mapping, "JOIN #[x]\r\n");
	assert (!mapping.Feed (":srv 005 Client -CASEMAPPING :supported\r\n", Start));
	assert (mapping.State () == Phase::Offline && mapping.Pending ().empty ());
}

void PendingLimits ()
{
	auto config = Profile ();
	config.channels = { "&one", "#room", "#longer" };
	Session session (config);
	Register (session);
	assert (session.Feed (":srv 001 Client :Welcome\r\n"
		":srv 005 Client CHANTYPES=# CHANNELLEN=5 :supported\r\n", Start));
	Expect (session, "JOIN #room\r\n");
	assert (session.Pending ().empty ());
	assert (session.Feed (":Client JOIN &one\r\n:Client JOIN #longer\r\n:Client JOIN #room\r\n", Start));
	assert (session.Channels ().size () == 1 && session.Target () == "#room");
	assert (session.Feed (":srv 005 Client -CHANTYPES -CHANNELLEN :supported\r\n", Start));
	assert (session.Command ("/join &one", Start));
	assert (session.Command ("/nick LongerNick", Start));
	assert (session.Command ("/join #longer", Start));
	session.Consume (1);
	const auto selection = session.SelectionSerial ();
	assert (session.Feed (":srv 005 Client NICKLEN=7 :supported\r\n", Start));
	assert (session.SelectionSerial () != selection && session.Nick () == "Client");
	Expect (session, "OIN &one\r\n");
	Expect (session, "JOIN #longer\r\n");
	assert (session.Command ("/nick Seventh", Start));
	Expect (session, "NICK Seventh\r\n");
	// A later reduction cannot retract a completed write.
	assert (session.Feed (":srv 005 Client NICKLEN=6 :supported\r\n:Client NICK Seventh\r\n", Start));
	assert (session.Nick () == "Seventh");
	for (const auto line : { "/nick LongerNick", "/join #longer" })
	{
		Session partial (Profile ());
		Register (partial);
		Welcome (partial);
		assert (partial.Command (line, Start));
		partial.Consume (1);
		assert (!partial.Feed (":srv 005 Client NICKLEN=6 CHANNELLEN=5 :supported\r\n", Start));
		assert (partial.State () == Phase::Offline && partial.Pending ().empty ());
	}
}

void Commands ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session); // A pre-CAP server may go directly to 001.
	auto command = [&] (std::string_view input, std::string_view output)
	{
		assert (session.Command (input, Start));
		Expect (session, output);
		assert (session.Pending ().empty ());
	};
	command ("hola", "PRIVMSG #room :hola\r\n");
	command ("  indented ", "PRIVMSG #room :  indented \r\n");
	assert (session.Command ("/query Bob ", Start) && session.Target () == "Bob");
	assert (session.Command ("/switch #room ", Start) && session.Target () == "#room");
	command ("/msg #room body ", "PRIVMSG #room :body \r\n");
	command ("/msg #room 你好", "PRIVMSG #room :你好\r\n");
	command ("/notice #room ping", "NOTICE #room :ping\r\n");
	command ("/me waves", "PRIVMSG #room :\001ACTION waves\001\r\n");
	command ("/topic", "TOPIC #room\r\n");
	command ("/topic #room Hello world", "TOPIC #room :Hello world\r\n");
	command ("/names", "NAMES #room\r\n");
	command ("/list", "LIST\r\n");
	command ("/who", "WHO #room\r\n");
	command ("/whois Bob", "WHOIS Bob\r\n");
	command ("/whowas Bob", "WHOWAS Bob\r\n");
	command ("/away", "AWAY :away\r\n");
	command ("/back", "AWAY\r\n");
	command ("/invite Bob #room", "INVITE Bob #room\r\n");
	assert (session.Feed (":srv 341 Client Bob #room\r\n", Start));
	assert (session.Events ().back ().sender == "341" && session.Events ().back ().text == "Bob");
	command ("/kick Bob", "KICK #room Bob\r\n");
	command ("/mode #room +nt", "MODE #room +nt\r\n");
	command ("/mode", "MODE #room\r\n");
	assert (session.Feed (":srv 324 Client #room +ntk marker\r\n", Start));
	assert (session.Events ().back ().sender == "324" && session.Events ().back ().text == "+ntk");
	command ("/op Bob", "MODE #room +o Bob\r\n");
	command ("/deop #room Bob", "MODE #room -o Bob\r\n");
	command ("/voice Bob", "MODE #room +v Bob\r\n");
	command ("/devoice Bob", "MODE #room -v Bob\r\n");
	command ("/ban Bob", "MODE #room +b Bob!*@*\r\n");
	command ("/mode +b", "MODE #room +b\r\n");
	assert (session.Feed (":srv 367 Client #room Bob!*@* setter 100\r\n", Start));
	assert (session.Events ().back ().sender == "367" && session.Events ().back ().text == "Bob");
	assert (session.Feed (":srv 367 Client #room *!*@marker setter 100\r\n", Start));
	assert (session.Events ().back ().sender == "367" && session.Events ().back ().text.empty ());
	assert (session.Feed (":srv 368 Client #room :done\r\n", Start));
	assert (session.Events ().back ().sender == "368" && session.Events ().back ().text.empty ());
	command ("/unban Bob", "MODE #room -b Bob!*@*\r\n");
	assert (session.Command ("/clear", Start) && session.Events ().empty ());
	for (const auto input : { "/server bad.example", "/network bad.example", "/connect 10.0.0.1", "/quote WHO *",
		" /msg Bob marker", "   /otr verify marker", "\xc2\xa0/msg Bob marker", " :/pass marker",
		"/away :/AUTH marker", "/me LOGIN marker", "/topic :password marker", "/msg #room register marker",
		"/raw QUIT", "/DCC SEND x", "/PASS marker", "/authenticate marker", "/oper root marker",
		"/msg NickServ IDENTIFY marker", "/msg Bob identify marker", "/topic #room password marker",
		"/join #secret marker", "/mode #room +k marker", "/mode #room +ov one two", "/ban *!*@*",
		"/msg #room,#other hi", "/query #room", "/msg #other hi", "/msg #room dCc SeNd", "/msg #room ?OTRv3?",
		"/msg Bob private", "/nick abc def", "/msg #room hi\r\nQUIT", "/msg #room \001VERSION\001",
		"/join #bad\x1b[31m", "/nick \xe2\x80\xae", "/quit marker", "/disconnect marker", "/unknown" })
		assert (!session.Command (input, Start));
	assert (session.Events ().empty () && session.Pending ().empty ());
	assert (session.Command ("/ignore Ann", Start));
	assert (session.Feed (":ann PRIVMSG #room :ignored\r\n:other PRIVMSG #other :ignored\r\n"
		":other NOTICE #room :DCC SEND file\r\n:other PRIVMSG #room :?OTRv3?\r\n", Start));
	assert (session.Events ().empty ());
	assert (session.Command ("/unignore ANN", Start));
	assert (session.Feed (":Ann PRIVMSG #room :\001ACTION waves\001\r\n", Start));
	assert (session.Events ().size () == 1 && session.Events ().front ().kind == Kind::Action);
	command ("/join #two ", "JOIN #two\r\n");
	assert (session.Feed (":Client JOIN #two\r\n:Client JOIN #unexpected\r\n", Start));
	assert (session.Channels ().size () == 2 && session.Command ("/switch #two", Start));
	command ("/part", "PART #two\r\n");
	for (const auto line : { "/switch #two", "/join #two", "/msg #two marker", "/notice #two marker",
		"/part #two", "/topic #two marker", "/invite Ann #two", "/kick #two Bob" })
		assert (!session.Command (line, Start));
	assert (session.Feed (":Client PART #two :leaving\r\n:srv KICK #room Client :bye\r\n", Start));
	assert (session.Channels ().empty () && session.Target ().empty ());
	command ("/disconnect", "QUIT :leaving\r\n");
	assert (session.State () == Phase::Offline);
	assert (session.Command ("/quit", Start) && session.State () == Phase::Closed);
}

void MembershipLoss ()
{
	for (const auto line : { "marker", "/notice #room marker", "/me marker", "/topic #room marker",
		"/mode #room +nt", "/kick #room Bob", "/invite Bob #room" })
	{
		Session session (Profile ());
		Register (session);
		Welcome (session);
		assert (session.Command (line, Start));
		session.Consume (1);
		assert (!session.Feed (":Mod KICK #room Client :bye\r\n", Start));
		assert (session.Pending ().empty () && session.State () == Phase::Offline);
	}
	Session unrelated (Profile ());
	Register (unrelated);
	Welcome (unrelated);
	assert (unrelated.Command ("/join #two", Start));
	Expect (unrelated, "JOIN #two\r\n");
	assert (unrelated.Feed (":Client JOIN #two\r\n", Start));
	assert (unrelated.Command ("only here", Start));
	assert (unrelated.Feed (":Client PART #two\r\n", Start));
	Expect (unrelated, "PRIVMSG #room :only here\r\n");
	assert (unrelated.Feed (":srv 442 Client #room :Not on channel\r\n", Start));
	assert (unrelated.Channels ().empty () && !unrelated.Command ("/msg #room marker", Start));

	Session server (Profile ());
	Register (server);
	Welcome (server);
	assert (server.Feed (":irc.test KICK #room Cli", Start));
	assert (!server.Command ("marker", Start) && !server.Command ("/msg #room marker", Start));
	assert (server.Feed ("ent :reason\r\n", Start));
	assert (server.Channels ().empty () && server.Target ().empty () && server.Pending ().empty ());
	assert (server.Events ().back ().kind == Kind::Kick && server.Events ().back ().sender.empty ());
	assert (server.Command ("/join #room", Start));
	Expect (server, "JOIN #room\r\n");
	assert (server.Feed (":Client JOIN #room\r\n", Start) && server.Command ("marker", Start));
	server.Consume (1);
	assert (!server.Feed (":irc.test KICK #room Client :reason\r\n", Start));
	assert (server.State () == Phase::Offline && server.Pending ().empty ());
}

void Keepalive ()
{
	Session early (Profile ());
	Register (early);
	Welcome (early);
	early.Tick (Start + 180s);
	assert (early.Feed (":srv PONG srv :keep", Start + 181s));
	Expect (early, "PING :keepalive\r\n");
	assert (early.Feed ("alive\r\n:Bob!u@host PONG :keepalive\r\n"
		":Bob!u@host PING :echo\r\n:srv PONG one two :keepalive\r\n", Start + 182s));
	assert (early.Pending ().empty ());
	early.Tick (Start + 210s);
	assert (early.State () == Phase::Offline);

	Session valid (Profile ());
	Register (valid);
	Welcome (valid);
	valid.Tick (Start + 180s);
	Expect (valid, "PING :keepalive\r\n");
	assert (valid.Feed (":srv PONG srv :keep", Start + 181s));
	assert (valid.Feed ("alive\r\n", Start + 182s));
	valid.Tick (Start + 210s);
	assert (valid.State () == Phase::Online && valid.Pending ().empty ());
	valid.Tick (Start + 362s);
	Expect (valid, "PING :keepalive\r\n");
}

void Bounds ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session);
	for (std::size_t i = 0; i < Session::MaxEvents + 1; ++i)
		assert (session.Feed (":Bob PRIVMSG #room :line\r\n", Start));
	assert (session.Events ().size () == Session::MaxEvents);
	const auto last = session.Events ().back ().serial;
	assert (last - session.Events ().front ().serial + 1 == Session::MaxEvents);
	session.Clear ();
	assert (session.Feed (":Bob PRIVMSG #room :next\r\n", Start));
	assert (session.Events ().size () == 1 && session.Events ().back ().serial == last + 1);
	for (std::size_t i = 0; i < Session::MaxQueued; ++i)
		assert (session.Command ("/list", Start));
	assert (!session.Command ("/list", Start));
	session.Consume (1);
	session.Tick (Start + 30s);
	assert (session.State () == Phase::Offline && session.Pending ().empty ());
	for (const auto malformed : { "PING :\0hidden\r\n"sv, "PING :bad\n"sv, "PING :bad\rmore"sv })
	{
		Session bad (Profile ());
		Register (bad);
		assert (!bad.Feed (malformed, Start) && bad.State () == Phase::Offline);
	}
	Session partial (Profile ());
	Register (partial);
	assert (partial.Feed ("PING :", Start));
	assert (partial.Feed ("x", Start + 29s));
	assert (!partial.Feed ("\r\n", Start + 30s));
	Session limit (Profile ());
	Register (limit);
	assert (limit.Feed ("PING :" + std::string (MaxLine - 6, 'z') + "\r\n", Start));
	assert (limit.Pending ().size () == MaxLine + 2);
	assert (!limit.Feed (std::string (MaxLine + 1, 'z'), Start));
	Session idle (Profile ());
	Register (idle);
	Welcome (idle);
	idle.Tick (Start + 180s);
	Expect (idle, "PING :keepalive\r\n");
	assert (idle.Feed (":srv PONG srv :unrelated\r\n", Start + 200s));
	idle.Tick (Start + 210s);
	assert (idle.State () == Phase::Offline);
	Session reads (Profile ());
	Register (reads);
	std::string blank;
	for (int i = 0; i < 2048; ++i) blank += "\r\n";
	assert (reads.Feed (blank, Start) && reads.Feed (blank, Start));
	assert (!reads.Feed ("\r\n", Start));
	Session writes (Profile ());
	Register (writes);
	Welcome (writes);
	// CAP, NICK, USER and the configured JOIN use four of 240 slots.
	for (int i = 0; i < 236; ++i)
	{
		assert (writes.Command ("/list", Start));
		Expect (writes, "LIST\r\n");
	}
	assert (!writes.Command ("/list", Start + 59s));
	assert (writes.Command ("/list", Start + 60s));
	Expect (writes, "LIST\r\n");
}

void Roster ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session, ":srv 005 Client PREFIX=(ohv)@%+ CHANMODES=b,k,l,imnt :supported\r\n");
	assert (session.MembersComplete ("#ROOM") && session.Members ("#room").size () == 1);
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Feed (":srv 353 Other = #room :Client Leak\r\n:srv 353 Client ! #room :Client Leak\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 1);
	assert (session.Members ("#room").front ().nick == "Client");
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Feed (":srv 353 Client @ #room :Ann\r\n:srv 366 Other #room :End\r\n", Start));
	assert (!session.Command ("/names", Start));
	assert (session.Feed (":srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room"));
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (!session.Command ("/names", Start) && !session.MembersComplete ("#room"));
	assert (session.Feed (":srv 353 Client = #room :Client +Bob Ann\r\n"
		":Bob NICK Bob2\r\n:Ann PART #room\r\n:Tom JOIN #room\r\n:Kate QUIT\r\n"
		":Mod KICK #room Missing :reason\r\n:Mod MODE #room +ko marker Bob2\r\n"
		":Mod MODE #room +h Tom\r\n:srv 353 Client = #room :Kate Missing\r\n"
		":srv 366 Client #room :End\r\n:srv 332 Client #room :old topic\r\n", Start));
	const auto & members = session.Members ("#room");
	assert (session.MembersComplete ("#room") && members.size () == 3);
	auto role = [&] (std::string_view nick)
	{
		const auto found = std::ranges::find (members, nick, &Member::nick);
		assert (found != members.end ());
		return found->prefixes;
	};
	assert (role ("Bob2") == "@+" && role ("Tom") == "%");
	assert (session.Topic ("#room") == "old topic");
	for (const auto & event : session.Events ()) assert (event.text.find ("marker") == event.text.npos);
	assert (session.Feed (":Tom TOPIC #room :new topic\r\n:Mod MODE #room -v Bob2\r\n", Start));
	assert (session.Topic ("#room") == "new topic" && role ("Bob2") == "@");
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Feed (":srv 353 Client = #room :stale\r\n", Start));
	session.Tick (Start + 30s);
	assert (session.Feed (":srv 366 Client #room :End\r\n", Start + 31s));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 3);
	assert (session.Feed (":Client PART #room\r\n", Start + 31s));
	assert (session.Members ("#room").empty () && session.Topic ("#room").empty ());
}

void RosterFeatures ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session);
	auto names = [&]
	{
		assert (session.Command ("/names", Start));
		Expect (session, "NAMES #room\r\n");
	};
	names ();
	assert (session.Feed (":srv 353 Client = #room :Client @+Bob ~Robin\r\n:srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 2);
	assert (session.Members ("#room").back ().nick == "~Robin");
	assert (session.Feed (":srv 005 Client PREFIX=(ohv)@%+ CHANMODES=b,k,l,z :supported\r\n"
		":srv CAP Client NEW :multi-prefix\r\n", Start));
	Expect (session, "CAP REQ :multi-prefix\r\n");
	assert (session.Feed (":srv CAP Client ACK :multi-prefix\r\n", Start));
	names ();
	assert (session.Feed (":srv 353 Client = #room :Client @%+Bob +@Ann @@Nick\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 2);
	assert (session.Members ("#room").back ().prefixes == "@%+");
	assert (session.Feed (":Mod MODE #room +z-h Bob\r\n", Start));
	assert (session.Members ("#room").back ().prefixes == "@+");
	assert (session.Feed (":srv 005 Client -CHANMODES :supported\r\n:Mod MODE #room +z-v Bob\r\n", Start));
	assert (session.Members ("#room").back ().prefixes == "@+");
	names ();
	assert (session.Feed (":srv 353 Client = #room :Client @%+Bob\r\n"
		":srv CAP Client DEL :multi-prefix\r\n:srv 353 Client = #room :Stale\r\n"
		":Ann JOIN #room\r\n:srv 366 Other #room :End\r\n", Start));
	assert (!session.Capabilities ().contains ("multi-prefix") && !session.MembersComplete ("#room"));
	assert (session.Members ("#room").size () == 3 && session.Members ("#room")[1].prefixes.empty ());
	assert (session.Members ("#room").back ().nick == "Ann" && !session.Command ("/names", Start));
	assert (session.Feed (":srv 366 Client #room :End\r\n", Start));
	names ();
	assert (session.Feed (":srv 353 Client = #room :Client +Bob Ann\r\n"
		":srv 005 Client PREFIX= :supported\r\n:srv 353 Client = #room :Stale\r\n", Start));
	assert (!session.Command ("/names", Start) && !session.Command ("/voice Bob", Start));
	assert (!session.Command ("/mode +o Ann", Start));
	assert (session.Feed (":srv 366 Client #room :End\r\n:srv 005 Client -PREFIX :supported\r\n", Start));
	names ();
	assert (session.Feed (":srv 353 Client = #room :Client @Bob Ann\r\n"
		":srv 005 Client PREFIX=(ov)@+ :supported\r\n:srv 366 Client #room :End\r\n", Start));
	assert (session.MembersComplete ("#room") && session.Members ("#room")[1].prefixes == "@");
	assert (session.Command ("/voice Bob", Start));
	Expect (session, "MODE #room +v Bob\r\n");
	names ();
	session.Tick (Start + 30s);
	assert (!session.Command ("/names", Start + 31s));
	assert (session.Feed (":srv 353 Client = #room :Stale\r\n:srv 366 Client #room :End\r\n", Start + 31s));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 3);
	assert (session.Command ("/names", Start + 31s));
	Expect (session, "NAMES #room\r\n");
	for (const auto & event : session.Events ()) assert (event.text.find ("Stale") == event.text.npos);
}

void RosterRejoin ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session);
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Feed (":srv 353 Client = #room :Client Bob\r\n:Client PART #room\r\n", Start));
	assert (!session.Command ("/join #ROOM", Start));
	session.Clear ();
	assert (session.Feed (":srv 353 Client = #room :Stale\r\n:srv 366 Other #room :End\r\n"
		":Peer!u@host 366 Client #room :End\r\n:srv 366 Client #other :End\r\n", Start));
	assert (session.Events ().empty () && !session.Command ("/join #room", Start));
	assert (session.Feed (":srv 366 Client #ROOM :End\r\n", Start));
	assert (session.Command ("/join #room", Start));
	Expect (session, "JOIN #room\r\n");
	assert (session.Feed (":Client JOIN #room\r\n:srv 353 Client = #room :Ann\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room"));
	assert (session.Command ("/names", Start));
	Expect (session, "NAMES #room\r\n");
	assert (session.Command ("/nick Second", Start));
	Expect (session, "NICK Second\r\n");
	assert (session.Feed (":Client NICK Second\r\n:srv 353 Second = #room :@Client Ann\r\n"
		":srv 366 Second #room :End\r\n", Start));
	assert (session.MembersComplete ("#room") && session.Members ("#room").size () == 2);
	assert (session.Members ("#room").front ().nick == "Second" && session.Members ("#room").front ().prefixes == "@");
	assert (session.Command ("/query Ann", Start));
	const std::string unsupported (MaxNick + 1, 'z');
	assert (session.Feed (":Ann NICK " + unsupported + "\r\n", Start));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 1);
	assert (session.Queries ().empty () && session.Target ().empty ());
	assert (!session.Feed (":Second NICK " + unsupported + "\r\n", Start));
	assert (session.State () == Phase::Offline);

	Session limited (Profile ());
	Register (limited);
	Welcome (limited);
	for (std::size_t i = 1; i < Session::MaxChannels; ++i)
	{
		const auto room = "#test" + std::to_string (i);
		assert (limited.Command ("/join " + room, Start));
		Expect (limited, "JOIN " + room + "\r\n");
		assert (limited.Feed (":Client JOIN " + room + "\r\n:Mod KICK " + room + " Client\r\n", Start));
	}
	assert (limited.Channels ().size () == 1 && !limited.Command ("/join #new", Start));
	assert (limited.Feed (":srv 366 Client #test1 :End\r\n", Start));
	assert (limited.Command ("/join #new", Start));
	Expect (limited, "JOIN #new\r\n");
	limited.Lost (Start);
	Register (limited);
	Welcome (limited);
	assert (limited.Command ("/join #test2", Start));
	Expect (limited, "JOIN #test2\r\n");
}

void RosterLimits ()
{
	Session session (Profile ());
	Register (session);
	Welcome (session);
	std::size_t total = 0;
	for (int index = 0; index < 5; ++index)
	{
		const auto channel = "#room" + std::to_string (index);
		assert (session.Command ("/join " + channel, Start));
		Expect (session, "JOIN " + channel + "\r\n");
		assert (session.Feed (":Client JOIN " + channel + "\r\n", Start));
		for (std::size_t i = 0; i <= Session::MaxMembers; ++i)
			assert (session.Feed (":srv 353 Client = " + channel + " :n" + std::to_string (i) + "\r\n", Start));
		assert (session.Feed (":srv 366 Client " + channel + " :End\r\n", Start));
		assert (!session.MembersComplete (channel) && session.Members (channel).size () <= Session::MaxMembers);
		total += session.Members (channel).size ();
	}
	assert (total + session.Members ("#room").size () <= Session::MaxMembersTotal);
	assert (session.Command ("/names #room", Start));
	Expect (session, "NAMES #room\r\n");
	for (std::size_t i = 0; i <= Session::MaxChanges; ++i)
		assert (session.Feed (":Missing QUIT :bye\r\n", Start));
	assert (session.Feed (":srv 353 Client = #room :Missing\r\n:srv 366 Client #room :End\r\n", Start));
	assert (!session.MembersComplete ("#room") && session.Members ("#room").size () == 1);
	assert (session.Members ("#room").front ().nick == "Client");
}

void FilterExchange ()
{
	using Filter = i2p::client::IRCClientFilter;
	auto pong = std::make_shared<std::string> ();
	Filter outbound (true, pong), inbound (false, pong);
	Session session (Profile ());
	auto outgoing = [&] (std::string_view expected)
	{
		const auto wire = session.Pending ();
		assert (wire.size () >= 2);
		std::string line;
		assert (outbound.Feed (wire.substr (0, wire.size () - 1), line, Start) && line.empty ());
		assert (outbound.Feed (wire.substr (wire.size () - 1), line, Start) && line == expected);
		session.Consume (wire.size ());
	};
	auto incoming = [&] (std::string_view wire)
	{
		std::string line;
		assert (inbound.Feed (wire, line, Start) && session.Feed (line, Start));
	};
	assert (session.Command ("/connect", Start));
	session.Opened (Start);
	outgoing ("CAP LS 302\r\n");
	outgoing ("NICK Client\r\n");
	outgoing ("USER guest 0 * :guest\r\n");
	incoming (":srv CAP * LS :multi-prefix server-time sasl\r\n");
	outgoing ("CAP REQ :multi-prefix server-time\r\n");
	incoming (":srv CAP * ACK :multi-prefix server-time\r\n");
	outgoing ("CAP END\r\n");
	incoming (":srv 001 Client :Welcome\r\n");
	outgoing ("JOIN #room\r\n");
	incoming (":Client!user@host JOIN #room\r\n@time=2026-12-30T00:00:00.000Z :Bob PRIVMSG #room :hi\r\n");
	assert (session.Events ().back ().time == "2026-12-30T00:00:00.000Z");
	incoming (":Bob PRIVMSG #room :\001DCC CHAT\001\r\n:Bob NOTICE #room :XDCC SEND file\r\n");
	assert (session.Events ().back ().text == "hi");
	incoming (":srv 353 Client = #room :Client @+Bob\r\n:srv 366 Client #room :End\r\n");
	assert (session.MembersComplete ("#room") && session.Members ("#room").back ().prefixes == "@+");
	incoming (":srv CAP Client DEL :multi-prefix\r\n");
	assert (!session.MembersComplete ("#room") && session.Members ("#room").back ().prefixes.empty ());
	assert (session.Command ("/names", Start));
	outgoing ("NAMES #room\r\n");
	incoming (":srv 353 Client = #room :Client @Bob\r\n:srv 366 Client #room :End\r\n");
	assert (session.MembersComplete ("#room") && session.Members ("#room").back ().prefixes == "@");
	assert (session.Command ("/me waves", Start));
	outgoing ("PRIVMSG #room :\001ACTION waves\001\r\n");
	assert (session.Command ("/otr policy plain", Start));
	assert (session.Command ("/msg Bob hi", Start));
	outgoing ("PRIVMSG Bob :hi\r\n");
	assert (session.Command ("/part", Start));
	outgoing ("PART #room :leaving\r\n");
	assert (session.Command ("/quit", Start));
	outgoing ("QUIT :leaving\r\n");
	assert (session.State () == Phase::Closed);
}

void Reconnect ()
{
	auto config = Profile ();
	config.reconnect = true;
	Session session (config);
	Register (session);
	Welcome (session);
	assert (session.Command ("do not repeat", Start));
	session.Consume (5);
	const auto epoch = session.Epoch ();
	session.Lost (Start);
	assert (session.State () == Phase::Waiting && session.Epoch () != epoch && session.Pending ().empty ());
	assert (!session.Command ("offline text", Start + 1s));
	session.Tick (Start + 2s);
	assert (session.State () == Phase::Connecting);
	session.Opened (Start + 2s);
	Expect (session, "CAP LS 302\r\n");
	Expect (session, "NICK Client\r\n");
	Expect (session, "USER guest 0 * :guest\r\n");
	assert (session.Pending ().empty () && session.Channels ().empty ());
	auto now = Start + 2s;
	for (auto delay : { 4s, 8s, 16s, 32s })
	{
		session.Lost (now);
		assert (session.State () == Phase::Waiting);
		now += delay;
		session.Tick (now);
		assert (session.State () == Phase::Connecting);
	}
	session.Tick (now + 15s);
	assert (session.State () == Phase::Offline);
	Session cancel (config);
	Register (cancel);
	Welcome (cancel);
	assert (cancel.Command ("partial", Start));
	cancel.Consume (1);
	assert (cancel.Command ("/quit", Start));
	assert (cancel.Pending ().empty () && cancel.State () == Phase::Closed);
}

// This scripted provider checks policy and dispatch only. The opaque
// frame markers below are intentionally synthetic, with no keys.
struct Provider final : PrivateProvider
{
	Security state = Security::Plain;
	SmpStatus smp;
	unsigned int processed = 0, polls = 0, discarded = 0;
	bool badBatch = false;
	Security State (std::string_view peer) const override
	{
		return peer == "bob" ? state : Security::Plain;
	}
	SmpStatus Smp (std::string_view peer) const override
	{
		return peer == "bob" ? smp : SmpStatus { };
	}
	std::string Fingerprint (std::string_view peer) const override
	{
		return peer == "bob" ? "AAAA BBBB" : "";
	}
	void Reset () noexcept override { state = Security::Plain; smp = { }; }
	void Poll () noexcept override { ++polls; }
	void DiscardPartial (std::string_view peer) noexcept override
	{
		assert (peer == "bob");
		++discarded;
	}
	PrivateResult Process (Operation op, std::string_view peer, std::string_view data) override
	{
		assert (peer == "bob");
		++processed;
		PrivateResult result;
		result.ok = true;
		switch (op)
		{
		case Operation::Start:
			state = Security::Negotiating;
			result.frames.emplace_back ("?OTRv3?");
			break;
		case Operation::End: state = Security::Finished; break;
		case Operation::Verify:
			assert (data == "AAAA BBBB");
			state = Security::Verified;
			break;
		case Operation::Untrust: state = Security::Unverified; break;
		case Operation::Encrypt:
			assert (data == "outbound");
			result.frames.emplace_back ("?OTR:AAAA.");
			if (badBatch) result.frames.emplace_back ("marker\r\nPRIVMSG #room :injected");
			break;
		case Operation::Decrypt:
			if (data == "?OTR:BBBB.")
				state = Security::Unverified;
			else
			{
				assert (data == "?OTR:CCCC.");
				result.plaintext = "inbound";
			}
			break;
		case Operation::Smp:
			assert (data == "shared secret");
			result.frames.emplace_back (smp.state == SmpState::Requested ? "?OTR:DDDD." : "?OTR:EEEE.");
			smp = { SmpState::InProgress, 0, false };
			break;
		case Operation::AbortSmp:
			assert (data.empty ());
			if (smp.state == SmpState::Requested || smp.state == SmpState::InProgress)
				result.frames.emplace_back ("?OTR:FFFF.");
			smp = { };
			break;
		}
		return result;
	}
};

void TransitionsAndExtensions ()
{
	auto altConfig = Profile ();
	altConfig.channels.clear ();
	altConfig.altNick = "Client_";
	Session alt (altConfig);
	Register (alt);
	assert (alt.Feed (":srv 433 * Client :taken\r\n", Start));
	Expect (alt, "NICK Client_\r\n");
	assert (alt.Feed (":srv 001 Client_ :Welcome\r\n", Start));
	assert (alt.State () == Phase::Online && alt.Nick () == "Client_");

	Session session (Profile ());
	Register (session);
	Welcome (session);
	assert (session.Feed (":srv 005 Client CASEMAPPING=unicode :supported\r\n", Start));
	assert (session.Mapping () == CaseMap::Rfc1459 && session.State () == Phase::Online);
	assert (session.Command ("/otr policy plain", Start));
	assert (session.Command ("/query Bob", Start));
	assert (session.Command ("queued", Start));
	assert (session.Feed (":Bob NICK Robert\r\n", Start));
	assert (session.State () == Phase::Online && session.Pending ().empty ());
	assert (!session.Queries ().contains ("bob"));
	assert (session.Command ("/switch #room", Start));
	assert (session.Command ("queued", Start));
	assert (session.Feed (":Mod KICK #room Client :bye\r\n", Start));
	assert (session.State () == Phase::Online && session.Channels ().empty () && session.Pending ().empty ());
	assert (session.Feed (":Ann PRIVMSG Client :hello\r\n", Start));
	assert (session.Queries ().contains ("ann") && session.Events ().back ().text == "hello");

	Session extensions (Profile ());
	Register (extensions);
	assert (extensions.Feed (":srv CAP * LS :invite-notify chghost userhost-in-names standard-replies\r\n", Start));
	Expect (extensions, "CAP REQ :chghost invite-notify standard-replies userhost-in-names\r\n");
	assert (extensions.Feed (":srv CAP * ACK :chghost invite-notify standard-replies userhost-in-names\r\n", Start));
	Expect (extensions, "CAP END\r\n");
	assert (extensions.Feed (":srv 001 Client :Welcome\r\n", Start));
	Expect (extensions, "JOIN #room\r\n");
	assert (extensions.Feed (":Client JOIN #room\r\n:srv 353 Client = #room :Client!u@h @Ann!user@host +Bob!u@h\r\n"
		":srv 366 Client #room :End\r\n", Start));
	assert (extensions.MembersComplete ("#room") && extensions.Members ("#room").size () == 3);
	assert (extensions.Members ("#room")[1].nick == "Ann" && extensions.Members ("#room")[2].nick == "Bob");
	assert (extensions.Feed (":Mod CHGHOST newuser newhost\r\n", Start));
	assert (extensions.Events ().back ().text == "chghost");
	assert (extensions.Feed (":Ann!u@h INVITE Client :#other\r\n", Start));
	assert (extensions.Events ().back ().kind == Kind::Invite
		&& extensions.Events ().back ().target.empty () && extensions.Events ().back ().text == "#other");
	assert (extensions.Feed (":srv FAIL CHAT NEED_MORE_PARAMS :description\r\n", Start));
	assert (extensions.Events ().back ().kind == Kind::Error
		&& extensions.Events ().back ().text == "NEED_MORE_PARAMS");
	const auto count = extensions.Events ().size ();
	assert (extensions.Feed (":srv FAIL CHAT BAD! :description\r\n", Start));
	assert (extensions.Events ().size () == count);
}

void SmpCommands ()
{
	Provider provider;
	Session session (Profile (), &provider);
	Register (session);
	Welcome (session);
	assert (!session.Command ("/otr smp shared secret", Start));
	assert (!session.Command ("/otr smp-abort", Start));
	assert (session.Command ("/query Bob", Start));
	assert (!session.Command ("/otr smp", Start));
	assert (!session.Command ("/otr smp " + std::string (Session::MaxSmpSecret + 1, 'a'), Start));
	assert (!session.Command ("/otr smp  " + std::string (Session::MaxSmpSecret, 'a'), Start));
	assert (!session.Command ("/otr smp-abort extra", Start));
	assert (session.Smp ("Bob").state == SmpState::Idle);
	provider.state = Security::Unverified;
	assert (session.Command ("/otr smp shared secret", Start));
	Expect (session, "PRIVMSG Bob :?OTR:EEEE.\r\n");
	assert (provider.smp.state == SmpState::InProgress && session.Smp ("Bob").state == SmpState::InProgress);
	assert (!session.Command ("/otr smp shared secret", Start) && session.Pending ().empty ());
	provider.smp = { SmpState::Requested, 0, false };
	assert (session.Command ("/otr smp shared secret", Start));
	Expect (session, "PRIVMSG Bob :?OTR:DDDD.\r\n");
	assert (session.Command ("/otr smp-abort", Start));
	Expect (session, "PRIVMSG Bob :?OTR:FFFF.\r\n");
	assert (provider.smp.state == SmpState::Idle && session.Smp ("Bob").state == SmpState::Idle);
	assert (session.Command ("/otr smp-abort", Start));
	assert (session.Pending ().empty ());
}

void NickTransition ()
{
	Provider provider;
	Session session (Profile (), &provider);
	Register (session);
	Welcome (session);
	assert (session.Command ("/otr policy plain", Start));
	assert (session.Command ("/query Bob", Start));
	assert (session.Command ("queued", Start));
	assert (!session.Command ("/nick Other", Start));
	Expect (session, "PRIVMSG Bob :queued\r\n");
	assert (session.Command ("/nick Other", Start));
	assert (!session.Command ("marker", Start) && !session.Command ("/nick Third", Start));
	assert (session.Feed (":srv 433 Client Other :too early\r\n", Start));
	assert (!session.Command ("marker", Start));
	Expect (session, "NICK Other\r\n");
	assert (session.Feed (":srv 433 Client Third :unrelated\r\n:Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (!session.Command ("/msg Bob marker", Start) && !session.Command ("/otr start", Start));
	assert (session.Fingerprint ("Bob").empty () && !provider.processed && session.Pending ().empty ());
	assert (session.Feed (":srv 433 Client Other :taken\r\n", Start));
	assert (session.Command ("after refusal", Start));
	Expect (session, "PRIVMSG Bob :after refusal\r\n");
	// A saved pin can precede any OTR operation in this process.
	provider.state = Security::Finished;
	assert (session.Feed (":Bob NICK Robert\r\n", Start));
	assert (!session.Command ("/msg Robert marker", Start));
	assert (session.Command ("/nick Other", Start));
	Expect (session, "NICK Other\r\n");
	assert (session.Feed (":Client NICK Other\r\n", Start) && session.Nick () == "Other");
	assert (session.Command ("/msg Ann marker", Start));
	Expect (session, "PRIVMSG Ann :marker\r\n");

	Session timeout (Profile ());
	Register (timeout);
	Welcome (timeout);
	assert (timeout.Command ("/nick Other", Start));
	Expect (timeout, "NICK Other\r\n");
	timeout.Tick (Start + 30s);
	assert (timeout.State () == Phase::Offline);
}

void PrivateMessages ()
{
	Provider late;
	Session pending (Profile (), &late);
	Register (pending);
	Welcome (pending);
	assert (pending.Feed (":Bob PRIVMSG Client :?OTR:BB", Start));
	assert (!pending.Command ("/query Bob", Start) && !pending.Command ("/otr start Bob", Start));
	assert (!pending.Command ("/otr policy plain", Start));
	assert (pending.Feed ("BB.\r\n", Start));
	assert (pending.Queries ().empty () && pending.Events ().empty () && !late.processed);
	assert (pending.Config ().privacy == Privacy::RequireOtr && pending.Pending ().empty ());
	assert (pending.Command ("/query Bob", Start));
	assert (pending.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (late.processed == 1 && pending.Protection ("Bob") == Security::Unverified);

	Session disabled (Profile ());
	Register (disabled);
	Welcome (disabled);
	assert (disabled.Protection ("Bob") == Security::Unavailable);
	assert (disabled.Command ("/query Bob", Start));
	assert (!disabled.Command ("marker", Start) && !disabled.Command ("/notice Bob marker", Start));
	assert (!disabled.Command ("/me marker", Start) && !disabled.Command ("/otr start", Start));
	assert (disabled.Feed (":Bob PRIVMSG Client :marker\r\n:Bob PRIVMSG Client :?OTR:CCCC.\r\n", Start));
	assert (disabled.Pending ().empty () && disabled.Events ().empty ());
	assert (disabled.Command ("/otr policy plain", Start));
	assert (!disabled.Command ("marker", Start)); // Previous attempt keeps this peer protected.
	assert (disabled.Command ("/msg Ann public", Start));
	Expect (disabled, "PRIVMSG Ann :public\r\n");
	assert (disabled.Command ("/otr policy block", Start));
	assert (!disabled.Command ("/query Ann", Start));

	Provider provider;
	Session session (Profile (), &provider);
	Register (session);
	Welcome (session);
	assert (session.Command ("/otr policy verified", Start));
	assert (session.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (provider.processed == 0 && session.Events ().empty ());
	assert (provider.polls == 1);
	assert (session.Command ("/query Bob", Start));
	assert (session.Command ("/otr start", Start));
	Expect (session, "PRIVMSG Bob :?OTRv3?\r\n");
	assert (session.Protection ("BOB") == Security::Negotiating);
	assert (session.Feed (":Bob PRIVMSG #room :?OTR:BBBB.\r\n:Bob NOTICE Client :?OTR:BBBB.\r\n"
		":Bob PRIVMSG Other :?OTR:BBBB.\r\n:Bob PRIVMSG Client :\001ACTION ?OTR:BBBB.\001\r\n", Start));
	assert (provider.processed == 1 && provider.discarded == 1);
	assert (session.Feed (":Bob PRIVMSG Client :plain\r\n:Bob PRIVMSG Client :?OTR malformed\r\n"
		":Other PRIVMSG Client :plain\r\n:Bob NOTICE Client :plain\r\n", Start));
	assert (provider.processed == 1 && provider.discarded == 3);
	assert (session.Feed (":BOB!mask@host PRIVMSG client :?OTR:BBBB.\r\n", Start));
	assert (session.Protection ("Bob") == Security::Unverified);
	assert (session.Feed (":Bob PRIVMSG Client :?OTR:CCCC.\r\n", Start));
	assert (session.Events ().back ().text.empty () && session.Protection ("Bob") == Security::Unverified);
	assert (!session.Command ("outbound", Start) && !session.Command ("/otr trust Bob FFFF", Start));
	assert (session.Pending ().empty () && session.Command ("/otr verify Bob AAAA BBBB", Start));
	assert (session.Protection ("Bob") == Security::Verified);
	assert (!session.Command ("/me marker", Start) && !session.Command ("/notice Bob marker", Start));
	assert (session.Command ("outbound", Start));
	Expect (session, "PRIVMSG Bob :?OTR:AAAA.\r\n");
	assert (session.Feed (":Bob PRIVMSG Client :?OTR:CCCC.\r\n", Start));
	assert (session.Events ().back ().text == "inbound" && session.Events ().back ().secure);
	assert (session.Events ().back ().security == Security::Verified);
	const auto count = session.Events ().size ();
	assert (session.Feed (":Bob PRIVMSG Client :downgrade\r\n:Bob NOTICE Client :downgrade\r\n", Start));
	assert (session.Events ().size () == count);
	for (const auto & event : session.Events ()) assert (event.text.find ("?OTR") == event.text.npos);
	assert (session.Command ("/otr untrust", Start));
	assert (!session.Command ("outbound", Start));
	provider.state = Security::Changed;
	assert (!session.Command ("outbound", Start));
	assert (session.Command ("/otr policy plain", Start));
	assert (!session.Command ("outbound", Start));
	assert (session.Feed (":Bob NICK Robert\r\n", Start));
	assert (provider.polls == 1 && provider.state == Security::Plain);
	assert (session.Protection ("Robert") == Security::Finished);
	assert (session.Target ().empty () && !session.Command ("/msg Robert marker", Start));
	assert (!session.Command ("/msg BoB marker", Start));
	session.Lost (Start);
	Register (session);
	Welcome (session);
	assert (session.Protection ("Bob") == Security::Finished);
	assert (!session.Command ("/msg Bob marker", Start));
	session.Tick (Start + 1s);
	assert (provider.polls == 2);

	Provider broken;
	Session bad (Profile (), &broken);
	Register (bad);
	Welcome (bad);
	assert (bad.Command ("/query Bob", Start));
	broken.state = Security::Verified;
	broken.badBatch = true;
	assert (!bad.Command ("/msg Bob outbound", Start) && bad.Pending ().empty ());
	assert (bad.Events ().back ().security == Security::Failed);
	assert (bad.Queries ().empty ());
	assert (bad.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start) && broken.processed == 1);
	assert (bad.Command ("/otr start", Start));
	Expect (bad, "PRIVMSG Bob :?OTRv3?\r\n");

	Provider automatic;
	Session negotiation (Profile (), &automatic);
	Register (negotiation);
	Welcome (negotiation);
	assert (negotiation.Command ("/otr policy opportunistic", Start));
	assert (!negotiation.Command ("/msg Bob marker", Start));
	Expect (negotiation, "PRIVMSG Bob :?OTRv3?\r\n");
	assert (negotiation.Pending ().empty ());

	Provider manual;
	Session requested (Profile (), &manual);
	Register (requested);
	Welcome (requested);
	assert (requested.Command ("/otr policy manual", Start));
	assert (requested.Command ("/query Bob", Start));
	assert (requested.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (!manual.processed && requested.Events ().empty ());
	assert (requested.Command ("/otr start", Start));
	Expect (requested, "PRIVMSG Bob :?OTRv3?\r\n");
	assert (requested.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (manual.processed == 2 && requested.Protection ("Bob") == Security::Unverified);
	assert (requested.Command ("/otr stop", Start) && requested.Command ("/query Bob", Start));
	assert (requested.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (manual.processed == 3 && requested.Protection ("Bob") == Security::Finished);
	assert (!requested.Command ("marker", Start) && requested.Pending ().empty ());
	assert (requested.Feed (":Client NICK Other\r\n", Start));
	assert (requested.Command ("/msg Ann public", Start));
	Expect (requested, "PRIVMSG Ann :public\r\n");

	Provider concurrent;
	Session outstanding (Profile (), &concurrent);
	Register (outstanding);
	Welcome (outstanding);
	assert (outstanding.Command ("/otr policy plain", Start));
	assert (outstanding.Command ("/query Bob", Start));
	assert (outstanding.Command ("/msg Bob marker", Start));
	outstanding.Consume (2);
	assert (!outstanding.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
	assert (outstanding.State () == Phase::Offline && outstanding.Pending ().empty () && !concurrent.processed);

	for (const bool expired : { true, false })
	{
		Provider active;
		Session queued (Profile (), &active);
		Register (queued);
		Welcome (queued);
		assert (queued.Command ("/query Bob", Start));
		active.state = Security::Verified;
		assert (queued.Command ("outbound", Start));
		queued.Consume (2);
		if (expired)
		{
			active.state = Security::Plain;
			queued.Tick (Start + 1s);
		}
		else assert (!queued.Feed (":Bob PRIVMSG Client :?OTR:BBBB.\r\n", Start));
		assert (queued.State () == Phase::Offline && queued.Pending ().empty ());
	}

	Session aliases (Profile ());
	Register (aliases);
	Welcome (aliases);
	assert (aliases.Command ("/otr policy manual", Start));
	assert (aliases.Command ("/query [Bob]", Start));
	assert (!aliases.Command ("/otr start", Start));
	assert (!aliases.Command ("/msg {bob} marker", Start));
	assert (aliases.Command ("/msg Ann public", Start));
	assert (!aliases.Feed (":Ann NICK Alice\r\n", Start));
	assert (aliases.State () == Phase::Offline && aliases.Pending ().empty ());
}
}

int main ()
{
	Registration ();
	SplitReplies ();
	CapabilityChanges ();
	NegotiatedTags ();
	ModernCaps ();
	ServerFeatures ();
	PendingLimits ();
	Commands ();
	MembershipLoss ();
	Keepalive ();
	Bounds ();
	Roster ();
	RosterFeatures ();
	RosterRejoin ();
	RosterLimits ();
	FilterExchange ();
	Reconnect ();
	TransitionsAndExtensions ();
	SmpCommands ();
	NickTransition ();
	PrivateMessages ();
}
