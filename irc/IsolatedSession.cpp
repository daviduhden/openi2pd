/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: single-stream IPC framing for the optional IRC client.
 */

#include "IsolatedSession.h"

#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <openssl/crypto.h>

namespace openi2pd::irc
{
namespace
{
// Changing the route or protection policy requires a fresh foreground
// review. The typed command surface has no raw protocol or provider slot.
bool Permitted (std::string_view command)
{
	if (!command.starts_with ('/')) return true;
	command.remove_prefix (1);
	const auto action = Fold (TakeWord (command));
	return action != "connect" && action != "reconnect" && action != "network" && action != "server"
		&& action != "otr";
}

std::size_t EventBytes (const Event & event)
{
	// Serial, kind, five 16-bit byte lengths and their UTF-8 payloads.
	return 19 + event.sender.size () + event.target.size () + event.text.size ()
		+ event.time.size () + event.account.size ();
}
}

IsolatedSession::IsolatedSession (Configuration config, Session::Time now) : m_Session (std::move (config))
{
	const auto & selected = m_Session.Config ();
	if (selected.reconnect || (selected.privacy != Privacy::Block && selected.privacy != Privacy::AllowPlain)
		|| !m_Session.Command ("/connect", now))
		return;
	m_Session.Opened (now);
	m_Active = m_Session.State () == Phase::Registering;
}

IsolatedSession::~IsolatedSession () { Clear (); }

void IsolatedSession::Clear () noexcept
{
	if (m_Size) OPENSSL_cleanse (m_Output.data (), m_Size);
	m_Size = 0;
}

void IsolatedSession::Byte (std::uint8_t value)
{
	if (m_Size == MaxReply) throw std::length_error ("IRC reply limit");
	m_Output[m_Size++] = value;
}

void IsolatedSession::Short (std::size_t value)
{
	if (value > 65535) throw std::length_error ("IRC field limit");
	Byte (static_cast<std::uint8_t> (value >> 8));
	Byte (static_cast<std::uint8_t> (value & 255));
}

void IsolatedSession::Long (std::uint64_t value)
{
	for (int shift = 56; shift >= 0; shift -= 8)
		Byte (static_cast<std::uint8_t> ((value >> shift) & 255));
}

void IsolatedSession::Text (std::string_view text)
{
	Short (text.size ());
	if (text.size () > MaxReply - m_Size) throw std::length_error ("IRC text limit");
	if (!text.empty ()) std::memcpy (m_Output.data () + m_Size, text.data (), text.size ());
	m_Size += text.size ();
}

void IsolatedSession::Snapshot ()
{
	const auto & target = m_Session.Target ();
	Text (m_Session.Nick ());
	Text (target);
	Text (m_Session.Topic (target));
	auto names = [this] (const auto & items)
	{
		Short (items.size ());
		for (const auto & item : items) Text (item);
	};
	names (m_Session.Channels ());
	names (m_Session.Queries ());
	names (m_Session.Capabilities ());
	const auto & members = m_Session.Members (target);
	Short (members.size ());
	for (const auto & member : members)
	{
		Text (member.nick);
		Text (member.prefixes);
	}

	// Copy only the newest complete events in the selected conversation.
	// An unrelated channel or query must not spill into another panel.
	std::array<const Event *, MaxEvents> selected { };
	std::size_t count = 0;
	if (MaxReply - m_Size < 2) throw std::length_error ("IRC event limit");
	std::size_t budget = MaxReply - m_Size - 2;
	const auto & events = m_Session.Events ();
	for (auto it = events.rbegin (); it != events.rend () && count < MaxEvents; ++it)
	{
		if (!it->target.empty () && !Equal (it->target, target, m_Session.Mapping ())
			&& it->kind != Kind::Reply && it->kind != Kind::Error)
			continue;
		const auto size = EventBytes (*it);
		if (size > budget) break;
		budget -= size;
		selected[count++] = &*it;
	}
	Short (count);
	while (count)
	{
		const auto & event = *selected[--count];
		Long (event.serial);
		Byte (static_cast<std::uint8_t> (event.kind));
		Text (event.sender);
		Text (event.target);
		Text (event.text);
		Text (event.time);
		Text (event.account);
	}
}

std::span<const std::uint8_t> IsolatedSession::Step (std::uint64_t sequence, std::size_t written,
	std::string_view incoming, std::uint64_t selection, std::string_view target, std::string_view command,
	bool snapshot, Session::Time now)
{
	Clear ();
	if (!std::exchange (m_Active, false) || !sequence || sequence != m_Sequence + 1
		|| sequence > static_cast<std::uint64_t> (std::numeric_limits<std::int64_t>::max ())
		|| (m_Sequence && written != m_Session.Pending ().size ()) || incoming.size () > MaxRead
		|| command.size () > MaxLine || target.size () > 50
		|| (command.empty () && (selection || !target.empty ()))
		|| (!m_Sequence && (written || !incoming.empty () || !command.empty ())))
		return { };
	const auto previous = m_Session.State ();
	if (written) m_Session.Consume (written);
	if (incoming.empty ())
		m_Session.Tick (now);
	else
	{
		if (!m_Session.Feed (incoming, now)) return { };
		m_PartialLine = !incoming.ends_with ('\n');
	}

	// Apply the read first. A PART, KICK or nick change received in this
	// same turn must invalidate the user's previously reviewed selection.
	// An unfinished line may still change that selection. Never retain the
	// command for replay when the remaining bytes arrive. Service traffic
	// takes precedence so a chat line always accompanies its own receipt.
	const bool refused = !command.empty () && (m_PartialLine || !m_Session.Pending ().empty ()
		|| selection != m_Session.SelectionSerial ()
		|| target != m_Session.Target () || !Permitted (command) || !m_Session.Command (command, now));
	const auto phase = m_Session.State ();
	if (phase != Phase::Registering && phase != Phase::Online && phase != Phase::Closing) return { };
	snapshot = snapshot || !m_Sequence || previous != phase || !command.empty ();
	m_Sequence = sequence;

	// Stable network order. The Java decoder checks every count, flag,
	// length and trailing byte before admitting a write or rendering text.
	Byte ('I');
	Byte ('R');
	Byte (Version);
	Byte (static_cast<std::uint8_t> (phase));
	Byte (static_cast<std::uint8_t> ((snapshot ? 1 : 0) | (m_Session.MembersComplete (m_Session.Target ()) ? 2 : 0)
		| (m_Session.Config ().privacy == Privacy::AllowPlain ? 4 : 0) | (refused ? 8 : 0)));
	Long (sequence);
	Long (m_Session.SelectionSerial ());
	Text (m_Session.Pending ());
	if (snapshot) Snapshot ();
	m_Active = true;
	return { m_Output.data (), m_Size };
}
}
