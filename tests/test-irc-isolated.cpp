/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated IRC transfer authority and framing without network access.
 */

#include "irc/IsolatedSession.h"

#include <cassert>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace
{
using namespace openi2pd::irc;
using namespace std::string_view_literals;

constexpr Session::Time Now { };
using Frame = std::span<const std::uint8_t>;

Configuration Profile (Privacy privacy = Privacy::Block)
{
	return { "chat.test.i2p", 6669, "Client", { "#room" }, false, privacy, { } };
}

std::uint64_t Long (Frame data)
{
	assert (data.size () >= 8);
	std::uint64_t result = 0;
	for (const auto byte : data.first (8)) result = (result << 8) | byte;
	return result;
}

struct Connection
{
	explicit Connection (Privacy policy = Privacy::Block) : session (Profile (policy), Now) { }
	IsolatedSession session;
	std::uint64_t sequence = 0, selection = 0;
	std::size_t written = 0;

	std::string_view Step (std::string_view wire, std::string_view incoming = { }, std::string_view target = { },
		std::string_view command = { }, bool refused = false)
	{
		auto reply = session.Step (++sequence, written, incoming, command.empty () ? 0 : selection, target,
			command, true, Now);
		assert (reply.size () >= 23 && reply.size () <= IsolatedSession::MaxReply);
		assert (reply[0] == 'I' && reply[1] == 'R' && reply[2] == 1 && (reply[4] & 1));
		assert (((reply[4] & 8) != 0) == refused);
		assert (Long (reply.subspan (5)) == sequence);
		selection = Long (reply.subspan (13));
		written = std::size_t (reply[21]) * 256 + reply[22];
		assert (written == wire.size () && written <= reply.size () - 23);
		std::string_view bytes (reinterpret_cast<const char *> (reply.data ()) + 23, reply.size () - 23);
		assert (bytes.starts_with (wire));
		return bytes.substr (written);
	}

	void Online ()
	{
		Step ("CAP LS 302\r\n");
		Step ("NICK Client\r\n");
		Step ("USER guest 0 * :guest\r\n");
		Step ("", ":srv 001 Client :Welcome\r");
		auto registering = selection;
		Step ("JOIN #room\r\n", "\n", "", "/nick Other", true);
		assert (registering != selection);
		Step ("", ":Client!user@host JOIN :#room\r\n:srv 353 Client = #room :@Bob Client\r\n"
			":srv 366 Client #room :End\r\n");
	}
};

void Refusal ()
{
	Connection chat;
	chat.Online ();
	chat.Step ("", "", "#room", "/msg Bob private", true);
	chat.Step ("", "", "#room", "/notice Bob private", true);
	chat.Step ("", "", "#room", "/query Bob", true);
	chat.Step ("", "", "#room", "/otr policy plain", true);
	chat.Step ("", "", "#room", "/otr start", true);
	chat.Step ("", "", "#room", "/server elsewhere.i2p", true);
	chat.Step ("", "", "#room", "bad\r\nQUIT", true);
	chat.Step ("", "", "#other", "misdirected", true);
	chat.Step ("PONG :test\r\n", "PING :test\r\n", "#room", "do-not-defer", true);
	chat.Step ("");
	chat.Step ("PRIVMSG #room :hola\r\n", "", "#room", "hola");
	const auto previous = chat.selection;
	chat.Step ("", ":Operator KICK #room Client :bye\r\n", "#room", "former", true);
	assert (chat.selection != previous);
}

void FragmentedSelection ()
{
	Connection chat (Privacy::AllowPlain);
	chat.Online ();
	chat.Step ("", "", "#room", "/query Bob");
	const auto selected = chat.selection;
	chat.Step ("", ":Bob NICK :New", "Bob", "first", true);
	chat.Step ("", "", "Bob", "second", true);
	assert (chat.selection == selected);
	chat.Step ("", "Name\r\n", "Bob", "third", true);
	assert (chat.selection != selected);
	chat.Step ("", "", "", "/switch #room");
	chat.Step ("PRIVMSG #room :ok\r\n", "", "#room", "ok");
}

void Private ()
{
	Connection chat (Privacy::AllowPlain);
	chat.Online ();
	auto channel = chat.Step ("", ":Bob PRIVMSG #room :channel-marker\r\n");
	assert (channel.find ("channel-marker") != std::string_view::npos);
	auto query = chat.Step ("", "", "#room", "/query Bob");
	assert (query.find ("channel-marker") == std::string_view::npos);
	chat.Step ("PRIVMSG Bob :test\r\n", "", "Bob", "test");
	auto privateReply = chat.Step ("", ":Bob PRIVMSG Client :query-marker\r\n");
	assert (privateReply.find ("query-marker") != std::string_view::npos);
	auto room = chat.Step ("", "", "Bob", "/switch #room");
	assert (room.find ("query-marker") == std::string_view::npos);
	assert (room.find ("channel-marker") != std::string_view::npos);
}

void Retire ()
{
	auto start = [] (IsolatedSession & client)
	{
		return client.Step (1, 0, { }, 0, { }, { }, false, Now);
	};
	IsolatedSession wrong (Profile (Privacy::RequireOtr), Now);
	assert (start (wrong).empty ());
	IsolatedSession replay (Profile (), Now);
	assert (!start (replay).empty ());
	assert (start (replay).empty ());
	assert (replay.Step (2, 0, { }, 0, { }, { }, false, Now).empty ());
	IsolatedSession count (Profile (), Now);
	assert (!start (count).empty ());
	assert (count.Step (2, "CAP LS 302\r\n"sv.size () + 1, { }, 0, { }, { }, true, Now).empty ());
	IsolatedSession shortWrite (Profile (), Now);
	assert (!start (shortWrite).empty ());
	assert (shortWrite.Step (2, 1, { }, 0, { }, { }, true, Now).empty ());
	IsolatedSession missing (Profile (), Now);
	assert (!start (missing).empty ());
	assert (missing.Step (2, 0, { }, 0, { }, { }, true, Now).empty ());
	IsolatedSession stray (Profile (), Now);
	assert (stray.Step (1, 0, { }, 1, "#room", { }, true, Now).empty ());
	IsolatedSession large (Profile (), Now);
	assert (!start (large).empty ());
	std::string data (IsolatedSession::MaxRead + 1, 'x');
	assert (large.Step (2, "CAP LS 302\r\n"sv.size (), data, 0, { }, { }, false, Now).empty ());
}
}

int main ()
{
	Refusal ();
	FragmentedSelection ();
	Private ();
	Retire ();
}
