/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: IRC registration, command dispatch and connection lifetime.
 */

#include "Session.h"
#include "../libi2pd/Modern.h"

#include <algorithm>
#include <charconv>
#include <utility>
#include <openssl/crypto.h>

namespace openi2pd::irc
{
using namespace std::chrono_literals;
namespace
{
void Erase (std::string & value)
{
	if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
	value.clear ();
}

bool Duplicate (const std::vector<std::string> & names, std::string_view value, CaseMap mapping)
{
	return std::ranges::any_of (names, [&] (const auto & name) { return Equal (name, value, mapping); });
}

constexpr std::array<std::string_view, 12> SupportedCaps {
	"multi-prefix", "server-time", "account-notify", "account-tag", "away-notify", "extended-join",
	"cap-notify", "message-tags", "invite-notify", "chghost", "userhost-in-names", "standard-replies"
};
}

bool Valid (const Configuration & config)
{
	switch (config.privacy)
	{
	case Privacy::Block:
	case Privacy::RequireOtr:
	case Privacy::VerifiedOnly:
	case Privacy::Manual:
	case Privacy::Opportunistic:
	case Privacy::AllowPlain: break;
	default: return false;
	}
	if (!IsDestination (config.destination) || config.port < 1024 || !IsPrivatePeer (config.nick)
		|| config.channels.size () > Session::MaxChannels
		|| (!config.altNick.empty () && (!IsPrivatePeer (config.altNick)
			|| Equal (config.altNick, config.nick, CaseMap::Ascii))))
		return false;
	std::set<std::string> seen;
	for (const auto & channel : config.channels)
		if (!IsChannel (channel) || !seen.insert (Fold (channel, CaseMap::Rfc1459)).second) return false;
	return true;
}

Event::~Event () { Erase (text); }
Session::Packet::~Packet () { Erase (bytes); }

Session::Session (Configuration config, PrivateProvider * provider)
	: m_Config (std::move (config)), m_Provider (provider)
{
	if (Valid (m_Config))
		m_Nick = m_Config.nick;
	else
		m_Phase = Phase::Closed;
	m_Line.reserve (MaxLine + 1);
}

Session::~Session ()
{
	ForgetConversations ();
	Erase (m_Line);
}

void Session::Post (Kind kind, std::string_view target, std::string_view sender, std::string_view text, Security security)
{
	if (text.size () > MaxLine || !IsText (text) || text.find ("?OTR") != text.npos) return;
	auto & event = m_Events.emplace_back ();
	event.serial = ++m_EventSerial;
	event.kind = kind;
	event.target = target;
	event.sender = sender;
	event.text = text;
	event.time = m_Time;
	event.account = m_Account;
	event.security = security;
	event.secure = security == Security::Verified || security == Security::Unverified;
	if (m_Events.size () > MaxEvents) m_Events.pop_front ();
}

bool Session::Same (std::string_view left, std::string_view right) const
{
	return Equal (left, right, m_Mapping);
}

void Session::Select (std::string_view target)
{
	if (target == m_Target) return;
	++m_SelectionSerial;
	m_Target = target;
}

bool Session::Joined (std::string_view channel) const
{
	return Duplicate (m_Channels, channel, m_Mapping);
}

bool Session::CanReply (std::uint64_t write) const
{
	// A line that began before the request was fully written cannot
	// confirm it, even if the last fragment arrived after the write.
	return write && write <= m_WritesAtLineStart;
}

bool Session::CanJoin (std::string_view channel) const
{
	return IsChannel (channel) && channel.size () <= m_ChannelLimit && m_Types.find (channel.front ()) != m_Types.npos;
}

bool Session::FinishJoin (std::string_view channel)
{
	return std::erase_if (m_Joining, [&] (const auto & request)
		{ return CanReply (request.second) && Same (request.first, channel); }) != 0;
}

bool Session::Writable (std::string_view channel) const
{
	const auto room = m_Rooms.find (Fold (channel, m_Mapping));
	return room != m_Rooms.end () && !room->second.parting;
}

bool Session::Leave (std::string_view channel)
{
	// Cancel unsent channel lines as part of leaving. A partially written
	// first packet cannot be detached safely, so retain the old guard only
	// for that narrow case.
	for (auto it = m_Output.begin (); it != m_Output.end ();)
	{
		if (!Same (channel, it->target))
		{
			++it;
			continue;
		}
		if (it == m_Output.begin () && m_Offset) return false;
		it = m_Output.erase (it);
	}
	const auto key = Fold (channel, m_Mapping);
	const auto & room = m_Rooms.at (key);
	// A later JOIN would start another unlabeled NAMES reply.
	// Keep the old slot until its 366 arrives or the stream ends.
	if (room.namesWrite) m_DrainingNames.emplace (key, *room.namesWrite);
	std::erase_if (m_Channels, [&] (const auto & name) { return Same (channel, name); });
	m_Rooms.erase (key);
	if (Same (m_Target, channel)) Select ({ });
	return true;
}

void Session::ResetStream ()
{
	++m_Epoch;
	if (m_Provider) m_Provider->Reset ();
	Erase (m_Line);
	m_Output.clear ();
	m_Offset = 0;
	m_Target.clear ();
	m_RequestedNick.clear ();
	m_Channels.clear ();
	m_Rooms.clear ();
	m_Joining.clear ();
	m_DrainingNames.clear ();
	m_Queries.clear ();
	m_Time.clear ();
	m_Account.clear ();
	m_Offered.clear ();
	m_Enabled.clear ();
	m_Requested.clear ();
	m_Acknowledged.clear ();
	m_Withdrawn.clear ();
	m_Mapping = CaseMap::Rfc1459;
	m_NickLimit = MaxNick;
	m_ChannelLimit = MaxChannel;
	m_Types = "#&+!";
	m_Prefixes = "@+";
	m_Roles = "ov";
	m_Groups = { "beI", "k", "l", "imnpst" };
	m_Cap = Negotiation::Initial;
	m_AltAttempted = false;
	m_PingWrite.reset ();
	m_Writes = m_WritesAtLineStart = m_WelcomeWrite = m_NickWrite = m_CapWrite = 0;
	m_Received = m_Sent = 0;
}

void Session::Begin (Time now)
{
	ResetStream ();
	m_Phase = Phase::Connecting;
	m_Deadline = now + 15s;
	m_Nick = m_Config.nick;
}

void Session::Opened (Time now)
{
	if (m_Phase != Phase::Connecting) return;
	if (now >= m_Deadline) return Lost (now);
	m_Now = m_RateStart = now;
	m_Phase = Phase::Registering;
	m_Deadline = now + 60s;
	// IRCv3 CAP LS 302 is followed immediately by ordinary registration.
	// No local host, account name, application version or real name.
	if (!Queue ("CAP LS 302") || !Queue ("NICK " + m_Nick) || !Queue ("USER guest 0 * :guest")) Lost (now);
}

void Session::Finish ()
{
	ResetStream ();
	m_Phase = m_Quit ? Phase::Closed : Phase::Offline;
}

void Session::Lost (Time now)
{
	if (m_Phase == Phase::Closing) return Finish ();
	if (m_Phase != Phase::Online && m_Phase != Phase::Connecting && m_Phase != Phase::Registering) return;
	ResetStream ();
	m_Phase = Phase::Offline;
	if (m_Config.reconnect && m_Attempts < 5)
	{
		m_Deadline = now + std::chrono::seconds (2u << m_Attempts++);
		m_Phase = Phase::Waiting;
	}
}

void Session::Tick (Time now)
{
	m_Now = now;
	if (m_Phase == Phase::Waiting)
	{
		if (now >= m_Deadline) Begin (now);
		return;
	}
	if (m_Phase == Phase::Offline || m_Phase == Phase::Closed) return;
	if ((m_Phase != Phase::Online && now >= m_Deadline) || (!m_Line.empty () && now >= m_LineDeadline)
		|| (!m_Output.empty () && now >= m_Output.front ().deadline))
		return Lost (now);
	if (now - m_RateStart >= 60s)
	{
		m_Received = m_Sent = 0;
		m_RateStart = now;
	}
	if (m_Phase == Phase::Online)
	{
		if (!m_RequestedNick.empty () && now >= m_NickDeadline) return Lost (now);
		if (m_Provider && now >= m_ProviderPoll)
		{
			m_ProviderPoll = now + 1s;
			const auto before = Protection (m_Target);
			m_Provider->Poll ();
			for (auto & pending : m_Provider->TakePendingFrames ())
				if (!QueueProviderFrames (pending.peer, pending.frames)) return Lost (now);
			if (before != Protection (m_Target)) ++m_SelectionSerial;
		}
		// Expiry or a provider reset can retire a queued exchange.
		if (!m_Output.empty () && m_Output.front ().frame
			&& m_Output.front ().security != Protection (m_Output.front ().target)) return Lost (now);
		for (auto & [name, room] : m_Rooms)
			if (room.deadline && now >= *room.deadline) DropNames (room);
		if (now >= m_Deadline) m_Attempts = 0; // A stable minute earns a new retry budget.
		if (now >= m_Idle)
		{
			if (m_PingWrite || !Queue ("PING :keepalive")) return Lost (now);
			m_PingWrite = 0;
			m_Idle = now + 30s;
		}
	}
}

bool Session::Queue (std::string line, std::string_view target, bool frame)
{
	auto erase = i2p::modern::ScopeExit ([&] { Erase (line); });
	if (line.empty () || line.size () > MaxLine || line.find_first_of ("\r\n\0", 0, 3) != line.npos
		|| m_Output.size () >= MaxQueued || m_Sent >= 240)
		return false;
	auto & packet = m_Output.emplace_back ();
	auto rollback = i2p::modern::ScopeExit ([&] { m_Output.pop_back (); });
	packet.bytes.reserve (line.size () + 2);
	packet.bytes.append (line).append ("\r\n");
	packet.target = target;
	packet.frame = frame;
	if (frame) packet.security = Protection (target);
	packet.deadline = m_Now + 30s;
	++m_Sent;
	rollback.dismiss ();
	return true;
}

bool Session::QueueProviderFrames (std::string_view peer, const std::vector<std::string> & frames)
{
	if (frames.empty ()) return true;
	// Pending provider frames (for example an SMP timeout abort) are
	// asynchronous side effects. A peer that was blocked, renamed, left the
	// encrypted state or is temporarily out of output budget must not take
	// down the entire IRC session; discard this bounded group and keep the
	// invalid-frame/queue-failure checks below fatal for provider corruption.
	if (!m_Provider || !m_RequestedNick.empty () || !IsPrivatePeer (peer) || Same (peer, m_Nick)
		|| m_Config.privacy == Privacy::Block || m_Phase != Phase::Online)
		return true;
	const auto security = Protection (peer);
	if (security != Security::Unverified && security != Security::Verified) return true;
	if (frames.size () > MaxQueued - m_Output.size () || frames.size () > 240 - m_Sent) return true;
	for (const auto & frame : frames)
		if (!IsFrame (frame) || (!frame.starts_with ("?OTR:") && !frame.starts_with ("?OTR|")
				&& !frame.starts_with ("?OTR,")))
			return false;
	const auto key = Fold (peer, m_Mapping);
	const auto queued = m_Output.size (), sent = m_Sent;
	for (const auto & frame : frames)
		if (!Queue ("PRIVMSG " + key + " :" + frame, key, true))
		{
			while (m_Output.size () > queued) m_Output.pop_back ();
			m_Sent = sent;
			return false;
		}
	return true;
}

bool Session::CancelUnsent (std::string_view command, std::string_view target)
{
	const auto packet = std::ranges::find_if (m_Output, [&] (const auto & item)
		{ return item.target == target && item.bytes.starts_with (command); });
	if (packet == m_Output.end () || (packet == m_Output.begin () && m_Offset)) return false;
	m_Output.erase (packet);
	return true;
}

bool Session::PendingPrivate (std::string_view peer, bool includeFrames) const
{
	return std::ranges::any_of (m_Output, [&] (const auto & packet)
		{ return (includeFrames || !packet.frame) && Same (packet.target, peer); });
}

std::string_view Session::Pending () const
{
	if (m_Output.empty ()) return { };
	return std::string_view (m_Output.front ().bytes).substr (m_Offset);
}

void Session::Consume (std::size_t bytes)
{
	if (!bytes || bytes > Pending ().size ()) return Lost (m_Now);
	m_Offset += bytes;
	if (m_Offset != m_Output.front ().bytes.size ()) return;
	++m_Writes;
	const auto & line = m_Output.front ().bytes;
	const auto & target = m_Output.front ().target;
	if (line.starts_with ("PING ")) m_PingWrite = m_Writes;
	if (line.starts_with ("CAP LS ") || line.starts_with ("CAP REQ ")) m_CapWrite = m_Writes;
	if (m_Cap == Negotiation::Ending && line == "CAP END\r\n") m_Cap = Negotiation::Complete;
	if (m_Phase == Phase::Registering && (line.starts_with ("USER ")
		|| (m_WelcomeWrite && (line.starts_with ("NICK ") || line == "CAP END\r\n"))))
		m_WelcomeWrite = m_Writes;
	if (m_Phase == Phase::Online && line.starts_with ("NICK ")) m_NickWrite = m_Writes;
	if (m_Phase == Phase::Online && line.starts_with ("JOIN ")) m_Joining.at (target) = m_Writes;
	if (m_Phase == Phase::Online && line.starts_with ("NAMES "))
		BeginNames (m_Rooms.at (Fold (target, m_Mapping)));
	m_Output.pop_front ();
	m_Offset = 0;
	if (m_Phase == Phase::Closing && m_Output.empty ()) Finish ();
}

bool Session::Feed (std::string_view bytes, Time now)
{
	Tick (now);
	if (m_Phase != Phase::Online && m_Phase != Phase::Registering) return false;
	auto fail = [&]
	{
		Lost (now);
		return false;
	};
	if (bytes.size () > 4096) return fail ();
	for (char ch : bytes)
	{
		if (ch == '\n')
		{
			if (!m_Line.ends_with ('\r') || ++m_Received > 4096) return fail ();
			m_Line.pop_back ();
			if (!m_Line.empty ())
			{
				const auto message = Parse (m_Line);
				if (message && !Receive (*message)) return fail ();
				m_Time.clear ();
				m_Account.clear ();
			}
			Erase (m_Line);
			if (!m_PingWrite) m_Idle = now + 180s;
			continue;
		}
		if (!ch || m_Line.ends_with ('\r') || (m_Line.size () >= MaxLine && ch != '\r')) return fail ();
		if (m_Line.empty ())
		{
			m_LineDeadline = now + 30s;
			m_WritesAtLineStart = m_Writes;
		}
		m_Line.push_back (ch);
	}
	return true;
}

bool Session::Cap (const Message & message)
{
	// IRCv3 CAP 302. Retain only implemented capabilities and wait for
	// the final LS fragment before issuing a single bounded request.
	if (message.count < 3 || message.count > 4) return true;
	const auto target = message.parameters[0];
	if (!Same (target, m_Nick) && !(m_Phase == Phase::Registering && (target == "*"
		|| (!m_RequestedNick.empty () && Same (target, m_RequestedNick))))) return true;
	const auto command = Fold (message.parameters[1]);
	const bool more = message.count == 4;
	if (more && (command != "ls" || message.parameters[2] != "*")) return true;
	const bool discovering = m_Cap == Negotiation::Initial || m_Cap == Negotiation::Listing;
	const bool listing = command == "ls" && discovering;
	const bool add = command == "new";
	const bool ack = command == "ack" || command == "nak";
	if (!listing && !add && !ack && command != "del") return true;
	if ((discovering || ack) && !CanReply (m_CapWrite)) return true;
	if (ack && m_Requested.empty ()) return true;
	if (discovering) m_Cap = listing && !more ? Negotiation::Requesting : Negotiation::Listing;
	std::set<std::string> reply;
	auto names = message.Last ();
	while (!names.empty ())
	{
		const auto token = TakeWord (names);
		if (ack)
		{
			// A reply cannot add unrequested capabilities, change
			// their values or acknowledge an unsolicited disable.
			const std::string name (token);
			if (!m_Requested.contains (name)) return true;
			reply.insert (name);
			continue;
		}
		const auto key = token.substr (0, token.find ('='));
		if (std::ranges::find (SupportedCaps, key) == SupportedCaps.end ()) continue;
		const std::string name (key);
		if (listing || add)
			m_Offered.insert (name);
		else if (command == "del" && token == key)
		{
			m_Offered.erase (name);
			if (m_Requested.contains (name)) m_Withdrawn.insert (name);
			if (m_Enabled.erase (name) && name == "multi-prefix") InvalidateRoles ();
		}
	}
	if (ack)
	{
		if (reply.empty ()) return true;
		if (command == "ack")
		{
			m_Acknowledged.insert (reply.begin (), reply.end ());
			if (m_Acknowledged != m_Requested) return true;
		}
		// A DEL followed by NEW needs a fresh REQ even when
		// the original request eventually succeeds.
		for (const auto & name : m_Requested)
		{
			if (m_Withdrawn.contains (name)) continue;
			if (command == "nak") m_Offered.erase (name);
			else if (m_Enabled.insert (name).second && name == "multi-prefix") InvalidateRoles ();
		}
		m_Acknowledged.clear ();
		m_Requested.clear ();
		m_Withdrawn.clear ();
	}
	else if (!m_CapWrite && !m_Withdrawn.empty () && CancelUnsent ("CAP REQ "))
	{
		m_Requested.clear ();
		m_Withdrawn.clear ();
	}
	return RequestCapabilities ();
}

bool Session::RequestCapabilities ()
{
	// Defer NEW during LS, a split ACK or the interval between
	// CAP END and 001. Drain a fully withdrawn request even if
	// registration can already resume.
	if (m_Cap != Negotiation::Requesting && m_Phase != Phase::Online) return true;
	if (!m_Requested.empty ())
	{
		if (m_Cap != Negotiation::Requesting || m_Withdrawn != m_Requested) return true;
		m_Cap = Negotiation::Ending;
		return Queue ("CAP END");
	}
	std::string request;
	for (const auto & name : m_Offered)
		if (!m_Enabled.contains (name))
		{
			m_Requested.insert (name);
			if (!request.empty ()) request += ' ';
			request += name;
		}
	if (!request.empty ())
	{
		m_CapWrite = 0;
		return Queue ("CAP REQ :" + request);
	}
	if (m_Cap == Negotiation::Requesting)
	{
		m_Cap = Negotiation::Ending;
		return Queue ("CAP END");
	}
	return true;
}

bool Session::Support (const Message & message)
{
	// The last 005 parameter is descriptive text, never a setting.
	for (std::size_t i = 1; i + 1 < message.count; ++i)
	{
		auto token = message.parameters[i];
		const bool remove = token.starts_with ('-');
		if (remove) token.remove_prefix (1);
		const auto sep = token.find ('=');
		if (remove && sep != token.npos) continue;
		const auto name = token.substr (0, sep);
		const auto value = sep == token.npos ? std::string_view { } : token.substr (sep + 1);
		if (name == "CASEMAPPING")
		{
			CaseMap mapping;
			if (value == "ascii") mapping = CaseMap::Ascii;
			else if (remove || value == "rfc1459") mapping = CaseMap::Rfc1459;
			else if (value == "strict-rfc1459" || value == "rfc1459-strict") mapping = CaseMap::Strict;
			else continue;
			if (mapping != m_Mapping)
			{
				if (!m_Channels.empty () || !m_DrainingNames.empty () || !m_Target.empty () || !m_Queries.empty ()
					|| !m_RequestedNick.empty ()
					|| std::ranges::any_of (m_Output, [] (const auto & packet)
						{ return !packet.target.empty () && !packet.bytes.starts_with ("JOIN "); }))
					return false;
				// Autojoins can precede the initial 005. Do not merge
				// distinct pending channel names under a new mapping.
				std::set<std::string> pending;
				for (const auto & request : m_Joining)
					if (!pending.insert (Fold (request.first, mapping)).second) return false;
				ForgetConversations ();
				m_Mapping = mapping;
				// A pending command was addressed using the old name equivalence.
				++m_SelectionSerial;
			}
		}
		else if (name == "CHANTYPES")
		{
			m_Types.clear ();
			for (char type : std::string_view ("#&+!"))
				if (remove || value.find (type) != value.npos) m_Types += type;
		}
		else if (name == "PREFIX") Prefixes (remove ? "(ov)@+" : value);
		else if (name == "CHANMODES") ModeGroups (remove ? "beI,k,l,imnpst" : value);
		else if (name == "NICKLEN" || name == "CHANNELLEN")
		{
			const auto maximum = name == "NICKLEN" ? MaxNick : MaxChannel;
			auto & current = name == "NICKLEN" ? m_NickLimit : m_ChannelLimit;
			if (remove) current = maximum;
			if (value.empty ()) continue;
			std::size_t limit = 0;
			const auto end = value.data () + value.size ();
			const auto parsed = std::from_chars (value.data (), end, limit);
			if (parsed.ec != std::errc { } || parsed.ptr != end || !limit) continue;
			current = std::min (maximum, limit);
		}
	}
	// A 005 can follow 001 in the same read. Recheck pending
	// autojoins and nickname changes against the final settings.
	// If a newly invalid line has started, retire the stream.
	for (auto it = m_Joining.begin (); it != m_Joining.end ();)
	{
		if (it->second || CanJoin (it->first)) ++it;
		else
		{
			if (!CancelUnsent ("JOIN ", it->first)) return false;
			it = m_Joining.erase (it);
		}
	}
	if (!m_NickWrite && m_RequestedNick.size () > m_NickLimit)
	{
		if (!CancelUnsent ("NICK ")) return false;
		m_RequestedNick.clear ();
		++m_SelectionSerial;
	}
	return true;
}

bool Session::RetirePeer (std::string_view peer, std::string_view replacement)
{
	const bool self = Same (m_Nick, peer);
	// Unsent private lines cannot follow a retired peer or a nickname
	// replacement. Remove them before changing provider and query state.
	// Only a partially written first packet still requires closing the stream.
	for (auto it = m_Output.begin (); it != m_Output.end ();)
	{
		if (!IsNick (it->target) || !(self || Same (it->target, peer) || Same (it->target, replacement)))
		{
			++it;
			continue;
		}
		if (it == m_Output.begin () && m_Offset) return false;
		it = m_Output.erase (it);
	}
	// A persisted pin can predate the first exchange in this process.
	// Carry its plaintext restriction across a live nickname change.
	const bool known = !replacement.empty () && Protection (peer) == Security::Finished;
	if (self || Locked (peer) || known || (!replacement.empty () && Locked (replacement)))
	{
		if (!replacement.empty () && !self && !Locked (replacement))
		{
			if (m_Protected.size () >= MaxPeers) return false;
			m_Protected.insert (Fold (replacement, CaseMap::Rfc1459));
		}
		if (self) ForgetConversations ();
		else if (m_Provider)
		{
			m_Provider->Forget (Fold (peer, m_Mapping));
			if (!replacement.empty () && !Same (peer, replacement)) m_Provider->Forget (Fold (replacement, m_Mapping));
		}
	}
	if (self) m_Queries.clear ();
	else
	{
		m_Queries.erase (Fold (peer, m_Mapping));
		m_Queries.erase (Fold (replacement, m_Mapping));
	}
	if (self || Same (m_Target, peer) || Same (m_Target, replacement)) Select ({ });
	return true;
}

bool Session::Receive (const Message & message)
{
	const auto & verb = message.verb;
	const auto & p = message.parameters;
	const auto n = message.count;
	const auto sender = message.Sender ();
	const auto last = message.Last ();
	if (m_Enabled.contains ("server-time")) m_Time = message.time;
	if (m_Enabled.contains ("account-tag")) m_Account = message.account;
	// A user mask cannot authorize server replies or keepalives.
	const bool numeric = verb.size () == 3 && verb.front () >= '0' && verb.front () <= '9';
	const bool masked = message.source.find_first_of ("!@") != message.source.npos;
	if (masked && (numeric || verb == "cap" || verb == "ping" || verb == "pong")) return true;
	if (numeric && m_Phase == Phase::Online && (!n || !Same (p[0], m_Nick))) return true;
	if (verb == "ping")
	{
		if (!n || p[0].empty () || p[0].size () > MaxLine - 6) return false;
		return Queue ("PONG :" + std::string (p[0]));
	}
	if (verb == "pong")
	{
		if (m_PingWrite && CanReply (*m_PingWrite) && (n == 1 || n == 2) && last == "keepalive")
			m_PingWrite.reset ();
		return true;
	}
	if (verb == "error") return false;
	if (verb == "cap") return Cap (message);
	if (verb == "001" && m_Phase == Phase::Registering)
	{
		// A legacy server may skip CAP entirely. Once it answers LS,
		// registration is suspended until CAP END has left the queue.
		if (!CanReply (m_WelcomeWrite) || (m_Cap != Negotiation::Initial && m_Cap != Negotiation::Complete)
			|| !n || !IsPrivatePeer (p[0]) || std::ranges::any_of (m_Output, [] (const auto & packet)
				{ return packet.bytes.starts_with ("NICK "); })) return false;
		m_Nick = p[0];
		m_RequestedNick.clear ();
		m_Phase = Phase::Online;
		// Invalidate registration edits even if the server retained
		// our nickname and the selected conversation is still empty.
		++m_SelectionSerial;
		m_Cap = Negotiation::Complete;
		m_Deadline = m_Now + 60s;
		if (!RequestCapabilities ()) return false;
		for (const auto & channel : m_Config.channels)
			if (!ChannelCommand ("join", channel)) return false;
		Post (Kind::Status, { }, m_Nick, m_Config.destination);
		return true;
	}
	if (verb.size () == 3 && verb.front () >= '4' && verb.front () <= '5')
	{
		const bool nicknameError = verb == "432" || verb == "433" || verb == "436" || verb == "437"
			|| verb == "438";
		if (m_Phase == Phase::Registering && nicknameError && n > 1 && !m_AltAttempted
			&& !m_Config.altNick.empty ()
			&& (p[1] == "*" || Same (p[1], m_Nick)))
		{
			if (std::ranges::any_of (m_Output, [] (const auto & packet)
					{ return packet.bytes.starts_with ("NICK "); })
				&& !CancelUnsent ("NICK "))
				return false;
			if (!Queue ("NICK " + m_Config.altNick)) return false;
			m_Nick = m_Config.altNick;
			m_AltAttempted = true;
			++m_SelectionSerial;
		}
		else if (m_Phase == Phase::Online && CanReply (m_NickWrite) && n > 1
			&& Same (p[1], m_RequestedNick) && nicknameError)
		{
			m_RequestedNick.clear ();
			m_NickWrite = 0;
			++m_SelectionSerial;
		}
		if (n > 1 && IsChannel (p[1]))
		{
			// A send or moderation error can name the same channel.
			if (verb == "403" || verb == "405" || verb == "437" || verb == "471" || verb == "473"
				|| verb == "474" || verb == "475" || verb == "476" || verb == "477" || verb == "489")
				FinishJoin (p[1]);
			if ((verb == "403" || verb == "442") && Joined (p[1]) && !Leave (p[1])) return false;
		}
		// Never echo failed commands, password challenges or diagnostics.
		Post (Kind::Error, { }, { }, verb);
		return true;
	}
	if (m_Phase != Phase::Online) return true;
	if (m_Enabled.contains ("standard-replies") && (verb == "fail" || verb == "warn" || verb == "note"))
	{
		// Publish only the reply category and its bounded machine code;
		// command, context and description parameters are not retained.
		if (n >= 2 && p[1].size () <= 64
			&& p[1].find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
				== p[1].npos)
			Post (verb == "fail" ? Kind::Error : Kind::Reply, { }, verb, p[1]);
		return true;
	}
	if (verb == "005") return Support (message);
	if (verb == "privmsg" || verb == "notice") return IncomingChat (message);
	if (verb == "353" && n >= 3 && Joined (p[2]))
	{
		if (n == 4 && (p[1] == "=" || p[1] == "*" || p[1] == "@")) ReadNames (p[2], last);
		else
		{
			auto & room = m_Rooms.at (Fold (p[2], m_Mapping));
			if (room.deadline && room.namesWrite && CanReply (*room.namesWrite)) room.partial = true;
		}
	}
	else if (verb == "366" && n >= 2 && IsChannel (p[1]))
		FinishNames (p[1]);
	else if ((verb == "331" || verb == "332") && n >= 3 && Joined (p[1]))
		SetTopic (p[1], { }, verb == "332" ? last : std::string_view { });
	else if (verb == "322" && n >= 4 && IsChannel (p[1]) && p[2].find_first_not_of ("0123456789") == p[2].npos)
		Post (Kind::Reply, p[1], verb, std::string (p[2]).append (" ").append (last));
	else if (verb == "324" && n >= 3 && Joined (p[1]) && p[2].starts_with ('+') && p[2].size () <= 53
		&& p[2].find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ", 1) == p[2].npos)
		// Channel mode parameters may contain a key. Never copy them.
		Post (Kind::Reply, p[1], verb, p[2]);
	else if (verb == "367" && n >= 3 && Joined (p[1]))
	{
		// Report short nickname bans created by this command set. For
		// arbitrary masks reveal neither the host nor the setter.
		const auto nick = p[2].substr (0, p[2].find ('!'));
		Post (Kind::Reply, p[1], verb, IsNick (nick) && p[2].substr (nick.size ()) == "!*@*" ? nick : std::string_view { });
	}
	else if (verb == "368" && n >= 2 && Joined (p[1]))
		Post (Kind::Reply, p[1], verb, { });
	else if (verb == "341" && n >= 3 && IsNick (p[1]) && Joined (p[2]))
		Post (Kind::Reply, p[2], verb, p[1]);
	else if (verb == "352" && n >= 7 && (p[1] == "*" || IsChannel (p[1])) && IsNick (p[5]))
		Post (Kind::Reply, p[1], verb, std::string (p[5]).append (" ").append (p[6]));
	else if ((verb == "311" || verb == "314" || verb == "319" || verb == "301" || verb == "330")
		&& n >= 3 && IsNick (p[1]))
		Post (Kind::Reply, p[1], verb, verb == "330" ? p[2] : last);
	else if (verb == "305" || verb == "306" || verb == "315" || verb == "318" || verb == "323"
		|| verb == "369")
		Post (Kind::Reply, { }, verb, { });
	else if (verb == "mode" && n >= 2 && Joined (p[0])) ReadModes (message);
	else if (verb == "kick" && n >= 2 && Joined (p[0]) && IsNick (p[1]) && !message.source.empty ()
		&& (IsNick (sender) || !masked))
	{
		// A server can remove us directly. Keep its hostname
		// out of local history and retire queued channel writes.
		Post (Kind::Kick, p[0], IsNick (sender) ? sender : std::string_view { }, p[1]);
		if (Same (m_Nick, p[1])) return Leave (p[0]);
		UpdateMembers (p[0], MemberOp::Leave, p[1]);
	}
	else if (verb == "invite" && m_Enabled.contains ("invite-notify") && n == 2 && IsNick (sender)
		&& Same (p[0], m_Nick) && IsChannel (p[1]))
		Post (Kind::Invite, { }, sender, p[1]);
	else if (IsNick (sender))
	{
		if (verb == "join" && IsChannel (p[0]))
		{
			if (Same (m_Nick, sender) && !Joined (p[0]))
			{
				if (!FinishJoin (p[0])) return true;
				if (m_Channels.size () >= MaxChannels) return false;
				m_Channels.emplace_back (p[0]);
				auto & room = m_Rooms[Fold (p[0], m_Mapping)];
				Apply (room, { MemberOp::Join, std::string (sender), { } });
				BeginNames (room);
				if (m_Target.empty ()) Select (p[0]);
			}
			if (m_Enabled.contains ("extended-join") && n == 3 && IsNick (p[1])) m_Account = p[1];
			if (Joined (p[0]))
			{
				if (!Same (m_Nick, sender)) UpdateMembers (p[0], MemberOp::Join, sender);
				Post (Kind::Join, p[0], sender, { });
			}
		}
		else if (verb == "part" && Joined (p[0]))
		{
			Post (Kind::Part, p[0], sender, { });
			if (Same (m_Nick, sender)) return Leave (p[0]);
			else UpdateMembers (p[0], MemberOp::Leave, sender);
		}
		else if (verb == "nick" && n == 1)
		{
			const bool self = Same (m_Nick, sender);
			if (self && (!IsPrivatePeer (p[0]) || (!m_RequestedNick.empty ()
				&& (!CanReply (m_NickWrite) || !Same (p[0], m_RequestedNick))))) return false;
			// A peer may adopt a name outside our local grammar.
			// Retire the old query before its name can be reused.
			if (!IsNick (p[0]))
			{
				if (!RetirePeer (sender, { })) return false;
				UpdateMembers ({ }, MemberOp::Rename, sender);
				return true;
			}
			if (!RetirePeer (sender, p[0])) return false;
			UpdateMembers ({ }, MemberOp::Rename, sender, p[0]);
			if (self)
			{
				m_Nick = p[0];
				m_RequestedNick.clear ();
				m_NickWrite = 0;
				++m_SelectionSerial;
			}
			Post (Kind::Nick, { }, sender, p[0]);
		}
		else if (verb == "quit")
		{
			if (Same (m_Nick, sender) || !RetirePeer (sender, { })) return false;
			UpdateMembers ({ }, MemberOp::Leave, sender);
			Post (Kind::Quit, { }, sender, { });
		}
		else if (verb == "topic" && n == 2 && Joined (p[0]))
			SetTopic (p[0], sender, last);
		else if ((verb == "away" && n <= 1 && m_Enabled.contains ("away-notify"))
			|| (verb == "account" && n == 1 && (last == "*" || IsNick (last)) && m_Enabled.contains ("account-notify")))
			Post (Kind::Status, sender, verb, last);
		else if (verb == "chghost" && n == 2 && m_Enabled.contains ("chghost"))
		{
			// Host-changing metadata is deliberately not retained or shown.
			Post (Kind::Status, { }, sender, verb);
		}
	}
	return true;
}

bool Session::Locked (std::string_view peer) const
{
	// Use the broadest equivalence class across reconnects. A move
	// between ASCII and RFC1459 must never unlock an earlier peer.
	return m_Protected.contains (Fold (peer, CaseMap::Rfc1459));
}

bool Session::AdmitQuery (std::string_view peer)
{
	const auto name = Fold (peer, m_Mapping);
	if (m_Queries.contains (name)) return true;
	if (m_Queries.size () >= MaxPeers) return false;
	return m_Queries.insert (name).second;
}

void Session::ForgetConversations ()
{
	if (m_Provider) m_Provider->Reset ();
}

Security Session::Protection (std::string_view peer) const
{
	if (!m_Provider || !IsPrivatePeer (peer)) return Security::Unavailable;
	try
	{
		const auto security = m_Provider->State (Fold (peer, m_Mapping));
		return security == Security::Plain && Locked (peer) ? Security::Finished : security;
	}
	catch (...)
	{
		return Security::Failed;
	}
}

std::string Session::Fingerprint (std::string_view peer) const
{
	if (!m_Provider || !m_RequestedNick.empty () || !IsPrivatePeer (peer)) return { };
	try
	{
		auto fingerprint = m_Provider->Fingerprint (Fold (peer, m_Mapping));
		if (fingerprint.size () > 128 || fingerprint.find_first_not_of ("0123456789ABCDEFabcdef: ") != fingerprint.npos)
			return { };
		return fingerprint;
	}
	catch (...)
	{
		return { };
	}
}

SmpStatus Session::Smp (std::string_view peer) const
{
	if (!m_Provider || !m_RequestedNick.empty () || !IsPrivatePeer (peer))
		return { };
	try
	{
		auto status = m_Provider->Smp (Fold (peer, m_Mapping));
		status.progress = std::min (status.progress, 100u);
		if (status.state != SmpState::Requested && status.state != SmpState::InProgress)
			status.question = false;
		return status;
	}
	catch (...)
	{
		return { SmpState::Failed, 0, false };
	}
}

bool Session::PlainAllowed (std::string_view peer) const
{
	if ((m_Config.privacy != Privacy::AllowPlain && m_Config.privacy != Privacy::Manual)
		|| m_Protected.size () >= MaxPeers || Locked (peer))
		return false;
	// A provider bound to a different local nick cannot establish
	// whether this peer has a previously verified fingerprint.
	return !m_Provider || Protection (peer) == Security::Plain;
}

bool Session::EncryptedAllowed (Security security) const
{
	if (m_Config.privacy == Privacy::Block) return false;
	return security == Security::Verified || (security == Security::Unverified && m_Config.privacy != Privacy::VerifiedOnly);
}

bool Session::Private (Operation op, std::string_view peer, std::string_view data)
{
	if (!m_RequestedNick.empty () || !IsPrivatePeer (peer) || Same (peer, m_Nick)
		|| m_Config.privacy == Privacy::Block || m_Phase != Phase::Online
		|| Duplicate (m_Ignored, peer, m_Mapping))
		return false;
	if (op != Operation::Decrypt && op != Operation::Encrypt && PendingPrivate (peer, true)) return false;
	if (!Locked (peer) && m_Protected.size () >= MaxPeers) return false;
	m_Protected.insert (Fold (peer, CaseMap::Rfc1459));
	if (op == Operation::Start && !AdmitQuery (peer)) return false;
	if (op == Operation::End) m_Queries.erase (Fold (peer, m_Mapping));
	if (!m_Provider) return false;
	if (op == Operation::Encrypt && !EncryptedAllowed (Protection (peer))) return false;
	const auto queued = m_Output.size (), sent = m_Sent;
	auto fail = [&]
	{
		// Retire the entire group, including an incompletely allocated
		// packet. Earlier writes retain their position and deadline.
		while (m_Output.size () > queued) m_Output.pop_back ();
		m_Sent = sent;
		// After a rejected exchange, only an explicit query or start
		// can invite a fresh round of provider work for this peer.
		const auto key = Fold (peer, m_Mapping);
		m_Queries.erase (key);
		m_Provider->Forget (key);
		Post (Kind::Otr, peer, { }, { }, Security::Failed);
		return false;
	};
	try
	{
		const auto before = Protection (peer);
		auto result = m_Provider->Process (op, Fold (peer, m_Mapping), data);
		auto erase = i2p::modern::ScopeExit ([&] { if (result.plaintext) Erase (*result.plaintext); });
		const auto security = Protection (peer);
		if (Same (m_Target, peer) && before != security) ++m_SelectionSerial;
		if (security == Security::Changed || (result.plaintext && !EncryptedAllowed (security)))
		{
			// Suppress the text but retain the fingerprint so the operator
			// can compare it independently before choosing to verify.
			Post (Kind::Otr, peer, { }, { }, security);
			return false;
		}
		// Check the complete group before publishing any fragment. No
		// provider-supplied plaintext is ever a wire command or fallback.
		const bool frameOnly = op == Operation::Encrypt || op == Operation::Smp
			|| op == Operation::AbortSmp;
		const bool invalid = !result.ok || result.frames.size () > MaxQueued - m_Output.size ()
			|| result.frames.size () > 240 - m_Sent
			|| (op == Operation::Encrypt && (result.frames.empty () || !EncryptedAllowed (security)))
			|| (result.plaintext && (op != Operation::Decrypt || !IsChatText (*result.plaintext)))
			|| std::ranges::any_of (result.frames, [frameOnly] (const auto & frame)
				{
					if (!IsFrame (frame)) return true;
					return frameOnly && !frame.starts_with ("?OTR:")
						&& !frame.starts_with ("?OTR|") && !frame.starts_with ("?OTR,");
				});
		if (invalid) return fail ();
		for (const auto & frame : result.frames)
			if (!Queue ("PRIVMSG " + std::string (peer) + " :" + frame, peer, true)) return fail ();
		if (result.plaintext) Post (Kind::Message, peer, peer, *result.plaintext, security);
		else if (op != Operation::Encrypt)
			Post (Kind::Otr, peer, { }, { }, security);
		return true;
	}
	catch (...)
	{
		return fail ();
	}
}

bool Session::OtrCommand (std::string_view arguments)
{
	const auto raw = arguments;
	const auto verb = Fold (TakeWord (arguments));
	if (verb == "policy")
	{
		if (arguments.empty ()) return true;
		if (std::ranges::any_of (m_Output, [] (const auto & packet) { return IsNick (packet.target); })) return false;
		if (arguments == "block") m_Config.privacy = Privacy::Block;
		else if (arguments == "plain") m_Config.privacy = Privacy::AllowPlain;
		else if (arguments == "manual") m_Config.privacy = Privacy::Manual;
		else if (arguments == "opportunistic") m_Config.privacy = Privacy::Opportunistic;
		else if (arguments == "required") m_Config.privacy = Privacy::RequireOtr;
		else if (arguments == "verified") m_Config.privacy = Privacy::VerifiedOnly;
		else return false;
		if (m_Config.privacy == Privacy::Block)
		{
			ForgetConversations ();
			m_Queries.clear ();
			if (IsNick (m_Target)) Select ({ });
		}
		return true;
	}
	if (verb == "smp")
	{
		// Preserve the exact bytes after the single separator, including
		// leading and trailing spaces. Only the editor intercepts a
		// normal command; the internal prompt sends one fixed prefix.
		const auto secret = SmpSecret (raw);
		const auto security = Protection (m_Target);
		if (!IsPrivatePeer (m_Target) || Same (m_Nick, m_Target) || !ValidSmpSecret (secret)
			|| (security != Security::Unverified && security != Security::Verified)
			|| Smp (m_Target).state == SmpState::InProgress)
			return false;
		return Private (Operation::Smp, m_Target, secret);
	}
	if (verb == "smp-abort")
	{
		const auto security = Protection (m_Target);
		if (!IsPrivatePeer (m_Target) || Same (m_Nick, m_Target) || !arguments.empty ()
			|| (security != Security::Unverified && security != Security::Verified))
			return false;
		return Private (Operation::AbortSmp, m_Target);
	}
	const bool verify = verb == "verify" || verb == "trust";
	auto peer = std::string_view (m_Target);
	if (!arguments.empty () && (!verify || arguments.find (' ') != arguments.npos))
	{
		auto remaining = arguments;
		const auto first = TakeWord (remaining);
		if (!verify || !IsPrivatePeer (peer) || Fingerprint (peer) != arguments)
		{
			peer = first;
			arguments = remaining;
		}
	}
	if (!IsPrivatePeer (peer) || Same (m_Nick, peer) || (!verify && !arguments.empty ())) return false;
	if (verb == "status" || verb == "fingerprint" || verb == "fingerprints")
	{
		Post (Kind::Otr, peer, { }, Fingerprint (peer), Protection (peer));
		return true;
	}
	if (verify)
	{
		if (arguments.empty () || Fingerprint (peer) != arguments) return false;
		return Private (Operation::Verify, peer, arguments);
	}
	if (verb == "start" || verb == "refresh") return Private (Operation::Start, peer);
	if (verb == "cancel" || verb == "stop") return Private (Operation::End, peer);
	if (verb == "untrust") return Private (Operation::Untrust, peer);
	return false;
}

bool Session::IncomingChat (const Message & message)
{
	if (message.count != 2) return true;
	const auto sender = message.Sender (), target = message.parameters[0], text = message.Last ();
	if (!IsNick (sender) || Duplicate (m_Ignored, sender, m_Mapping)) return true;
	const bool direct = Same (m_Nick, target);
	const bool notice = message.verb == "notice";
	if (direct)
	{
		if (!IsPrivatePeer (sender) || m_Config.privacy == Privacy::Block || Same (sender, m_Nick)) return true;
		const auto peer = Fold (sender, m_Mapping);
		const bool admitted = !notice && m_Queries.contains (peer);
		const bool frame = !message.action && IsFrame (text);
		if (admitted && (!frame || !m_RequestedNick.empty ()) && m_Provider)
			m_Provider->DiscardPartial (peer);
		if (!m_RequestedNick.empty ()) return true;
		if (text.starts_with ("?OTR"))
		{
			if (admitted && frame)
			{
				const auto security = Protection (sender);
				if (m_Config.privacy == Privacy::Manual)
				{
					if (!Locked (sender) || (security != Security::Negotiating && security != Security::Unverified
						&& security != Security::Verified)) return true;
				}
				// Closing drops any previously queued plaintext, including
				// a partially written line, before a new protection epoch.
				if (PendingPrivate (sender, false)) return false;
				const bool pending = PendingPrivate (sender, true);
				Private (Operation::Decrypt, sender, text);
				if (pending && Protection (sender) != security) return false;
			}
			return true;
		}
		if (!PlainAllowed (sender)) return true;
	}
	else if (!Joined (target)) return true;
	if (!IsChatText (text)) return true;
	if (direct && !notice && !m_Queries.contains (Fold (sender, m_Mapping)))
	{
		if (!AdmitQuery (sender)) return true;
	}
	Post (notice ? Kind::Notice : message.action ? Kind::Action : Kind::Message, direct ? sender : target, sender, text);
	return true;
}

bool Session::Chat (Kind kind, std::string_view target, std::string_view text)
{
	if (!IsChatText (text)) return false;
	const bool direct = IsPrivatePeer (target);
	if (direct)
	{
		// NICKLEN limits the nickname we can set. A peer can
		// already have a longer name within our local bound.
		if (!m_RequestedNick.empty () || Same (m_Nick, target)
			|| m_Config.privacy == Privacy::Block || Duplicate (m_Ignored, target, m_Mapping))
			return false;
		if (!PlainAllowed (target))
		{
			// A CTCP ACTION or NOTICE cannot silently become an
			// unencrypted side channel for a protected conversation.
			if (kind != Kind::Message) return false;
			const auto security = Protection (target);
			if (!EncryptedAllowed (security))
			{
				if (m_Config.privacy == Privacy::Opportunistic && security == Security::Plain)
					Private (Operation::Start, target);
				return false;
			}
			if (!Private (Operation::Encrypt, target, text)) return false;
			Post (kind, target, m_Nick, text, Protection (target));
			return true;
		}
	}
	else if (!Writable (target)) return false;
	const std::string_view verb = kind == Kind::Notice ? "NOTICE " : "PRIVMSG ";
	const auto length = verb.size () + target.size () + 2 + text.size () + (kind == Kind::Action ? 9 : 0);
	if (length > MaxLine) return false;
	std::string line;
	line.reserve (MaxLine);
	line.append (verb);
	line.append (target).append (" :");
	if (kind == Kind::Action) line.append ("\001ACTION ");
	line.append (text);
	if (kind == Kind::Action) line += '\001';
	if (!Queue (std::move (line), target)) return false;
	Post (kind, target, m_Nick, text);
	return true;
}

bool Session::ChannelCommand (std::string_view command, std::string_view arguments)
{
	auto channel = std::string_view (m_Target);
	auto rest = arguments;
	const auto first = TakeWord (rest);
	if (command == "join")
	{
		if (!CanJoin (arguments)) return false;
		if (Joined (arguments))
		{
			if (!Writable (arguments)) return false;
			Select (arguments);
			return true;
		}
		if (m_Joining.size () + m_Channels.size () + m_DrainingNames.size () >= MaxChannels
			|| m_DrainingNames.contains (Fold (arguments, m_Mapping))
			|| std::ranges::any_of (m_Joining, [&] (const auto & request) { return Same (request.first, arguments); }))
			return false;
		const auto request = m_Joining.emplace (arguments, 0).first;
		auto rollback = i2p::modern::ScopeExit ([&] { m_Joining.erase (request); });
		if (!Queue ("JOIN " + std::string (arguments), arguments)) return false;
		rollback.dismiss ();
		return true;
	}
	if (command == "list")
		return arguments.empty () ? Queue ("LIST") : IsChannel (arguments) && Queue ("LIST " + std::string (arguments));
	if (command == "invite")
	{
		if (!rest.empty ()) channel = rest;
		return IsNick (first) && Writable (channel)
			&& Queue ("INVITE " + std::string (first) + " " + std::string (channel), channel);
	}
	if (IsChannel (first) && (!IsModeString (first) || (command == "mode" && Writable (first))))
	{
		channel = first;
		arguments = rest;
	}
	if (!Writable (channel)) return false;
	const std::string name (channel);
	auto & room = m_Rooms.at (Fold (channel, m_Mapping));
	const auto write = [&] (std::string line) { return Queue (std::move (line), channel); };
	if (command == "part" || command == "close")
	{
		if (!arguments.empty () || !write ("PART " + name)) return false;
		room.parting = true;
		if (Same (name, m_Target)) Select ({ });
		return true;
	}
	if (command == "names")
	{
		// Consume starts the snapshot after the complete line is sent.
		if (!arguments.empty () || room.namesWrite || !write ("NAMES " + name)) return false;
		room.namesWrite = 0;
		return true;
	}
	if (command == "topic")
	{
		if (arguments.empty ()) return write ("TOPIC " + name);
		if (arguments.starts_with (':')) arguments.remove_prefix (1);
		return (arguments.empty () || IsChatText (arguments))
			&& write ("TOPIC " + name + " :" + std::string (arguments));
	}
	if (command == "kick")
		return IsNick (arguments) && write ("KICK " + name + " " + std::string (arguments));
	std::string mode;
	if (command == "op") mode = "+o";
	else if (command == "deop") mode = "-o";
	else if (command == "voice") mode = "+v";
	else if (command == "devoice") mode = "-v";
	else if (command == "ban") mode = "+b";
	else if (command == "unban") mode = "-b";
	else if (command == "mode")
	{
		if (arguments.empty ()) return write ("MODE " + name);
		mode = TakeWord (arguments);
		if (mode.size () < 2 || mode.size () > 7 || (mode.front () != '+' && mode.front () != '-')) return false;
		if (mode.find_first_not_of ("imnpst", 1) == mode.npos)
			return arguments.empty () && write ("MODE " + name + " " + mode);
		if (mode.size () != 2 || mode.find_first_not_of ("ovb", 1) != mode.npos) return false;
		if (mode == "+b" && arguments.empty ()) return write ("MODE " + name + " +b");
	}
	else return false;
	// Deliberately exclude channel keys, host masks and arbitrary mode
	// parameters. The ban forms only apply to one validated nickname.
	if (!IsNick (arguments) || (mode[1] != 'b' && m_Roles.find (mode[1]) == m_Roles.npos)) return false;
	return write ("MODE " + name + " " + mode + " " + std::string (arguments) + (mode[1] == 'b' ? "!*@*" : ""));
}

bool Session::Command (std::string_view input, Time now)
{
	Tick (now);
	if (input.empty () || input.size () > MaxLine || !IsText (input) || ReservedInput (input)
		|| m_Phase == Phase::Closed) return false;
	if (!input.starts_with ('/'))
		return m_Line.empty () && m_Phase == Phase::Online && Chat (Kind::Message, m_Target, input);
	input.remove_prefix (1);
	if (input.empty () || input.starts_with (' ')) return false;
	const auto command = Fold (TakeWord (input));
	// Completions add a separator after a nickname or channel. Keep
	// free text and the independently supplied fingerprint byte-exact.
	if (command != "msg" && command != "notice" && command != "me" && command != "topic"
		&& command != "away" && command != "otr")
		while (input.ends_with (' ')) input.remove_suffix (1);
	if (command == "quit" || command == "disconnect")
	{
		if (!input.empty ()) return false;
		m_Quit = command == "quit";
		if (m_Phase == Phase::Online && !m_Offset)
		{
			m_Output.clear ();
			if (Queue ("QUIT :leaving"))
			{
				m_Phase = Phase::Closing;
				m_Deadline = now + 3s;
				return true;
			}
		}
		// Never splice QUIT onto a partially written line.
		Finish ();
		return true;
	}
	if (command == "clear" && input.empty ())
	{
		Clear ();
		return true;
	}
	if (m_Phase == Phase::Closing) return false;
	// A partial line may change membership, the selected identity
	// or the private policy that applies to an incoming message.
	if (!m_Line.empty () && command != "reconnect") return false;
	if (command == "server" || command == "network")
	{
		if (!input.empty ()) return false;
		Post (Kind::Status, { }, m_Nick, m_Config.destination);
		return true;
	}
	if (command == "connect" || command == "reconnect")
	{
		if (!input.empty () || (command == "connect" && m_Phase != Phase::Offline && m_Phase != Phase::Waiting))
			return false;
		m_Attempts = 0;
		Begin (now);
		return true;
	}
	if (command == "otr") return OtrCommand (input);
	if (command == "ignore" || command == "unignore")
	{
		if (!IsPrivatePeer (input) || Same (input, m_Nick)) return false;
		if (command == "unignore")
			return std::erase_if (m_Ignored, [&] (const auto & nick) { return Same (nick, input); }) != 0;
		if (m_Ignored.size () >= MaxPeers || Duplicate (m_Ignored, input, m_Mapping)) return false;
		if (!RetirePeer (input, { })) return false;
		m_Ignored.emplace_back (input);
		return true;
	}
	if (command == "nick" && (m_Phase == Phase::Online || m_Phase == Phase::Registering))
	{
		if (m_Phase == Phase::Online)
		{
			// A successful write can change the server-side identity
			// before its NICK confirmation arrives. Keep both sides of
			// that interval clear of private writes and trust actions.
			if (!m_RequestedNick.empty ()
				|| std::ranges::any_of (m_Output, [] (const auto & packet) { return IsNick (packet.target); }))
				return false;
			if (input == m_Nick) return true;
		}
		if (!IsPrivatePeer (input) || input.size () > m_NickLimit || !Queue ("NICK " + std::string (input)))
			return false;
		m_RequestedNick = input;
		m_NickWrite = 0;
		m_NickDeadline = now + 30s;
		++m_SelectionSerial;
		return true;
	}
	if (m_Phase != Phase::Online) return false;
	if (command == "query" || command == "switch")
	{
		if (command == "query")
		{
			if (!IsPrivatePeer (input) || Same (m_Nick, input)
				|| Duplicate (m_Ignored, input, m_Mapping) || m_Config.privacy == Privacy::Block || !AdmitQuery (input))
				return false;
		}
		else if (!Writable (input)) return false;
		Select (input);
		return true;
	}
	if (command == "close" && input.empty () && IsPrivatePeer (m_Target))
	{
		return RetirePeer (m_Target, { });
	}
	if (command == "msg" || command == "notice")
	{
		const auto target = TakeWord (input);
		return Chat (command == "msg" ? Kind::Message : Kind::Notice, target, input);
	}
	if (command == "me") return Chat (Kind::Action, m_Target, input);
	if (command == "away")
		return input.empty () ? Queue ("AWAY :away") : IsChatText (input)
			&& Queue ("AWAY :" + std::string (input));
	if (command == "back") return input.empty () && Queue ("AWAY");
	if (command == "who" || command == "whois" || command == "whowas")
	{
		if (input.empty ()) input = m_Target;
		if (command == "who") return (IsNick (input) || Joined (input)) && Queue ("WHO " + std::string (input));
		return IsNick (input) && Queue (std::string (command == "whois" ? "WHOIS " : "WHOWAS ") + std::string (input));
	}
	return ChannelCommand (command, input);
}
}
