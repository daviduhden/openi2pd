/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded IRC membership, mode and topic state.
 */

#include "Session.h"

#include <algorithm>
#include <utility>

namespace openi2pd::irc
{
namespace
{
constexpr std::string_view Letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

bool Unique (std::string_view token)
{
	for (std::size_t i = 0; i < token.size (); ++i)
		if (token.find (token[i], i + 1) != token.npos) return false;
	return true;
}

std::string Ranked (std::string_view prefixes, std::string_view order)
{
	std::string result;
	for (char mark : order)
		if (prefixes.find (mark) != prefixes.npos) result += mark;
	return result;
}
}

const std::vector<Member> & Session::Members (std::string_view channel) const
{
	static const std::vector<Member> empty;
	if (!IsChannel (channel)) return empty;
	const auto room = m_Rooms.find (Fold (channel, m_Mapping));
	return room == m_Rooms.end () ? empty : room->second.members;
}

bool Session::MembersComplete (std::string_view channel) const
{
	if (!IsChannel (channel)) return false;
	const auto room = m_Rooms.find (Fold (channel, m_Mapping));
	return room != m_Rooms.end () && room->second.complete;
}

std::string_view Session::Topic (std::string_view channel) const
{
	if (!IsChannel (channel)) return { };
	const auto room = m_Rooms.find (Fold (channel, m_Mapping));
	if (room == m_Rooms.end ()) return { };
	return room->second.topic;
}

void Session::SetTopic (std::string_view channel, std::string_view sender, std::string_view topic)
{
	if (topic.find ("?OTR") != topic.npos) return;
	m_Rooms.at (Fold (channel, m_Mapping)).topic = topic;
	Post (Kind::Topic, channel, sender, topic);
}

std::size_t Session::MemberLimit (const Room & room, bool staging) const
{
	// Published membership and in-progress replies have independent
	// global budgets. Recheck the published budget at commit time.
	auto available = MaxMembersTotal;
	for (const auto & [name, other] : m_Rooms)
		if (&room != &other) available -= staging ? other.staging.size () : other.members.size ();
	return std::min (MaxMembers, available);
}

void Session::BeginNames (Room & room)
{
	DropNames (room);
	room.namesWrite = m_Writes;
	room.deadline = m_Now + std::chrono::seconds (30);
	room.partial = false;
}

void Session::DropNames (Room & room)
{
	// A 353 has no request ID. Drain an abandoned reply through its
	// 366 before allowing another snapshot for the same channel.
	room.deadline.reset ();
	room.staging.clear ();
	room.changes.clear ();
	room.complete = false;
}

void Session::ReadNames (std::string_view channel, std::string_view names)
{
	auto & room = m_Rooms.at (Fold (channel, m_Mapping));
	if (!room.deadline || !room.namesWrite || !CanReply (*room.namesWrite)) return;
	if (names.empty ()) room.partial = true;
	const auto limit = MemberLimit (room, true);
	const bool multiple = m_Enabled.contains ("multi-prefix");
	std::string accepted;
	while (!names.empty ())
	{
		const auto full = TakeWord (names);
		const auto count = full.find_first_not_of (m_Prefixes);
		if (count == full.npos || count > m_Prefixes.size () || (count > 1 && !multiple)
			|| (count > 1 && full.substr (0, count) != Ranked (full.substr (0, count), m_Prefixes)))
		{
			room.partial = true;
			continue;
		}
		auto nick = full.substr (count);
		if (const auto bang = nick.find ('!'); bang != nick.npos)
		{
			if (!m_Enabled.contains ("userhost-in-names") || !bang || nick.size () > MaxNick + 256)
			{
				room.partial = true;
				continue;
			}
			const auto at = nick.find ('@', bang + 1);
			if (at == nick.npos || at + 1 >= nick.size ())
			{
				room.partial = true;
				continue;
			}
			nick = nick.substr (0, bang);
		}
		if (!IsNick (nick))
		{
			room.partial = true;
			continue;
		}
		const auto prefixes = full.substr (0, count);
		const auto found = std::ranges::find_if (room.staging, [&] (const auto & member) { return Same (member.nick, nick); });
		if (found != room.staging.end ())
			found->prefixes = prefixes;
		else if (room.staging.size () < limit)
			room.staging.push_back ({ std::string (nick), std::string (prefixes) });
		else
		{
			room.partial = true;
			continue;
		}
		if (!accepted.empty ()) accepted += ' ';
		accepted.append (prefixes).append (nick);
	}
	if (!accepted.empty ()) Post (Kind::Names, channel, { }, accepted);
}

void Session::FinishNames (std::string_view channel)
{
	const auto key = Fold (channel, m_Mapping);
	if (const auto drain = m_DrainingNames.find (key); drain != m_DrainingNames.end ())
	{
		if (CanReply (drain->second)) m_DrainingNames.erase (drain);
		return;
	}
	const auto active = m_Rooms.find (key);
	if (active == m_Rooms.end ()) return;
	auto & room = active->second;
	if (!room.namesWrite || !CanReply (*room.namesWrite)) return;
	room.namesWrite.reset ();
	if (!room.deadline) return;
	room.deadline.reset ();
	// A lone end marker must not erase the last published roster.
	if (room.staging.empty ()) return DropNames (room);
	const auto limit = MemberLimit (room, false);
	room.complete = !room.partial && room.staging.size () <= limit;
	if (room.staging.size () > limit) room.staging.resize (limit);
	room.members = std::move (room.staging);
	room.staging.clear ();
	// A later 353 can still describe a departed or renamed user. Replay
	// live changes in their original order over the complete reply.
	for (const auto & change : room.changes) Apply (room, change);
	room.changes.clear ();
	// Our NICK may precede a late row bearing our old name.
	// Check the final membership after replaying that change.
	if (std::ranges::none_of (room.members, [&] (const auto & member) { return Same (member.nick, m_Nick); }))
		room.complete = false;
	Post (Kind::Reply, channel, "366", { });
}

void Session::UpdateMembers (std::string_view channel, MemberOp op, std::string_view nick, std::string_view value)
{
	const Change change { op, std::string (nick), std::string (value) };
	const auto key = Fold (channel, m_Mapping);
	for (auto & [name, room] : m_Rooms)
	{
		if (!channel.empty () && name != key) continue;
		Apply (room, change);
		if (!room.deadline) continue;
		if (room.changes.size () == MaxChanges) DropNames (room);
		else room.changes.push_back (change);
	}
}

void Session::Apply (Room & room, const Change & change)
{
	auto find = [&] (std::string_view nick)
	{
		return std::ranges::find_if (room.members, [&] (const auto & member) { return Same (member.nick, nick); });
	};
	const auto old = find (change.nick);
	if (change.op == MemberOp::Join)
	{
		if (old != room.members.end ()) return;
		if (room.members.size () >= MemberLimit (room, false))
			room.complete = false;
		else
			room.members.push_back ({ change.nick, { } });
		return;
	}
	if (old == room.members.end ()) return;
	if (change.op == MemberOp::Leave)
		room.members.erase (old);
	else if (change.op == MemberOp::Rename)
	{
		// An unsupported replacement leaves a gap in the list.
		if (change.value.empty ())
		{
			room.members.erase (old);
			room.complete = false;
			return;
		}
		const auto replacement = find (change.value);
		if (replacement != room.members.end () && replacement != old)
			room.members.erase (old);
		else
			old->nick = change.value;
	}
	else if (change.op == MemberOp::Grant)
		old->prefixes = Ranked (old->prefixes + change.value, m_Prefixes);
	else
		std::erase (old->prefixes, change.value.front ());
}

void Session::InvalidateRoles ()
{
	// Never combine replies from different PREFIX or multi-prefix
	// settings. Keep published names available for display.
	for (auto & [name, room] : m_Rooms)
	{
		DropNames (room);
		for (auto & member : room.members) member.prefixes.clear ();
	}
}

void Session::Prefixes (std::string_view value)
{
	// An advertised empty PREFIX explicitly disables member modes.
	std::string_view roles, marks;
	if (!value.empty ())
	{
		const auto end = value.find (')');
		if (!value.starts_with ('(') || end == value.npos || end < 2 || end > 9 || value.size () != 2 * end) return;
		roles = value.substr (1, end - 1);
		marks = value.substr (end + 1);
		if (marks.find_first_not_of ("~&@%+!*") != marks.npos || roles.find_first_not_of (Letters) != roles.npos
			|| roles.find ('k') != roles.npos || !Unique (marks) || !Unique (roles))
			return;
	}
	if (roles == m_Roles && marks == m_Prefixes) return;
	InvalidateRoles ();
	m_Prefixes = marks;
	m_Roles = roles;
}

void Session::ModeGroups (std::string_view value)
{
	if (value.size () > 55) return;
	std::array<std::string, 4> groups;
	std::string seen;
	for (std::size_t i = 0; i < groups.size (); ++i)
	{
		const auto end = value.find (',');
		if ((end == value.npos) != (i == groups.size () - 1)) return;
		groups[i] = value.substr (0, end);
		if (groups[i].find_first_not_of (Letters) != groups[i].npos) return;
		seen += groups[i];
		if (end != value.npos) value.remove_prefix (end + 1);
	}
	if (Unique (seen)) m_Groups = std::move (groups);
}

void Session::ReadModes (const Message & message)
{
	const auto & p = message.parameters;
	const auto channel = p[0], modes = p[1];
	if (modes.empty () || modes.size () > 64 || (modes.front () != '+' && modes.front () != '-')) return;
	std::vector<Change> changes;
	std::size_t next = 2;
	bool add = true;
	for (char mode : modes)
	{
		if (mode == '+' || mode == '-')
		{
			add = mode == '+';
			continue;
		}
		// Treat k as a key even under inconsistent server declarations.
		if (mode == 'k')
		{
			if (++next > message.count) return;
			continue;
		}
		const auto role = m_Roles.find (mode);
		if (role != m_Roles.npos)
		{
			if (next >= message.count || !IsNick (p[next])) return;
			changes.push_back ({ add ? MemberOp::Grant : MemberOp::Revoke, std::string (p[next++]),
				std::string (1, m_Prefixes[role]) });
			continue;
		}
		// ISUPPORT CHANMODES groups A and B always consume a parameter,
		// group C only when adding. Skip keys and masks without copying.
		const auto group = std::ranges::find_if (m_Groups, [mode] (const auto & flags)
			{ return flags.find (mode) != flags.npos; });
		if (group == m_Groups.end ()) return;
		const auto type = group - m_Groups.begin ();
		if ((type < 2 || (type == 2 && add)) && ++next > message.count) return;
	}
	if (next != message.count) return;
	for (const auto & change : changes) UpdateMembers (channel, change.op, change.nick, change.value);
	const auto sender = message.Sender ();
	Post (Kind::Mode, channel, IsNick (sender) ? sender : std::string_view { }, modes);
}
}
