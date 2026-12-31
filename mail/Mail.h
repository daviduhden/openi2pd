/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "MailCommon.h"
#include "Mime.h"
#include "Smtp.h"

namespace i2p::mail
{
inline constexpr size_t MaxMessages = 1024;
inline constexpr size_t MaxPageHeaders = 12;
inline constexpr size_t MaxUidlLength = 70;
inline constexpr size_t MaxCapabilities = 64;
inline constexpr size_t MaxCapabilityLine = 256;

inline bool Success (std::string_view line)
{
	return line == "+OK" || line.starts_with ("+OK ");
}

inline bool ErrorReply (std::string_view line)
{
	return line == "-ERR" || line.starts_with ("-ERR ");
}

/// RFC 2449 section 4 limits the greeting and first response
/// lines to 512 octets including CRLF. A malformed status must
/// never authorize a probe or a fallback to full message data.
template <class Channel> std::string ReadStatus (Channel & channel)
{
	auto line = ReadLine (channel);
	Require (line.size () <= 510
		&& std::all_of (line.begin (), line.end (), [] (char c) { return c >= 32 && c <= 126; }));
	return line;
}

template <class Channel> std::string ExpectSuccess (Channel & channel, Reason refused = Reason::Rejected)
{
	auto line = ReadStatus (channel);
	if (ErrorReply (line)) throw Failure { refused };
	Require (Success (line));
	return line;
}

inline std::pair<std::string_view, std::string_view> Pair (std::string_view line)
{
	const auto space = line.find (' ');
	Require (space != line.npos && space && space + 1 < line.size ());
	const auto first = line.substr (0, space);
	const auto second = line.substr (space + 1);
	Require (second.find (' ') == second.npos);
	return { first, second };
}

/// Dot-stuffing is reversed per line. A lone dot terminates.
template <class Channel> std::optional<std::string> NextMultilineLine (Channel & channel)
{
	auto line = ReadLine (channel);
	if (line == ".") return std::nullopt;
	if (line.starts_with ('.'))
	{
		Require (line.starts_with (".."));
		line.erase (0, 1);
	}
	return line;
}

/// RFC 1939 section 11 counts CRLF and excludes stuffing dots.
/// Bound the payload before append, independently of LIST.
template <class Channel> std::string ReadMessageLines (Channel & channel, size_t limit = MaxMessage)
{
	Require (limit <= MaxMessage, Reason::TooLarge);
	std::string message;
	for (;;)
	{
		auto line = NextMultilineLine (channel);
		if (!line) break;
		Require (line->size () + 2 <= limit - message.size (), Reason::TooLarge);
		message.append (*line).append ("\r\n");
	}
	return message;
}

struct Capabilities
{
	bool pipelining = false;
	bool uidl = false;
	bool top = false;
};

struct Status
{
	unsigned count = 0;
	size_t size = 0;
};

struct Listing
{
	unsigned number = 0;
	size_t size = 0;
};

struct UidlEntry
{
	unsigned number = 0;
	std::string id;
};

struct Summary
{
	unsigned number = 0;
	size_t size = 0;
	std::string uid;
	Headers headers;
	std::string account;
	bool hasHeaders = false;
};

/// RFC 1939 UIDLs are opaque and local to one maildrop.
/// Never interpolate them into commands or paths.
inline bool CanonicalUidl (std::string_view id)
{
	return !id.empty () && id.size () <= MaxUidlLength
		&& std::all_of (id.begin (), id.end (), [] (char c) { return c >= 33 && c <= 126; });
}

/// The caller owns a trusted channel for one synchronous session.
/// Discard both on failure. Only the account label survives Login.
/// No operation marks a message for deletion.
template <class Channel> class Pop3Session
{
	Channel & m_Channel;
	Capabilities m_Caps { };
	std::optional<Status> m_Status;
	std::string m_Account;
	bool m_Started = false;
	bool m_ProbeUidl = false, m_ProbeTop = false;

	void CheckNumber (unsigned number) const
	{
		Require (!m_Account.empty ());
		Require (number && number <= MaxMessages, Reason::InvalidInput);
		Require (!m_Status || number <= m_Status->count, Reason::Stale);
	}

	void ReadCapabilities ()
	{
		std::vector<std::string> seen;
		unsigned lines = 0;
		for (;;)
		{
			auto line = NextMultilineLine (m_Channel);
			if (!line) break;
			if (++lines > MaxCapabilities) throw Failure { };
			Require (!line->empty () && line->size () <= MaxCapabilityLine);
			for (char c : *line) Require (c >= 32 && c <= 126);
			const auto space = line->find (' ');
			const auto token = line->substr (0, space);
			Require (!token.empty ());
			const auto lower = detail::Lower (token);
			for (const auto & name : seen) Require (name != lower);
			seen.push_back (lower);
			if (lower == "pipelining" || lower == "uidl" || lower == "top")
				Require (space == line->npos);
			if (lower == "pipelining")
				m_Caps.pipelining = true;
			else if (lower == "uidl")
				m_Caps.uidl = true;
			else if (lower == "top")
				m_Caps.top = true;
		}
	}

	std::string RetrieveBytes (unsigned number, std::optional<size_t> expected = std::nullopt)
	{
		CheckNumber (number);
		const auto id = std::to_string (number);
		m_Channel.Send ("LIST " + id + "\r\n");
		const auto line = ExpectSuccess (m_Channel, Reason::Stale);
		const auto prefix = "+OK " + id + " ";
		Require (line.starts_with (prefix));
		auto size = ParseUnsigned (std::string_view (line).substr (prefix.size ()));
		Require (size.has_value ());
		// Invalidate an old selection before checking the new size so a
		// changed message reports Stale even when its new size is also
		// oversized. Zero is a valid empty-message size.
		Require (!expected || *expected == *size, Reason::Stale);
		Require (*size <= MaxMessage, Reason::TooLarge);
		// A single-message LIST must agree with this transaction's
		// STAT, even for direct reads without a complete inventory.
		if (m_Status)
			Require (*size <= m_Status->size && (m_Status->count != 1 || *size == m_Status->size));
		m_Channel.Send ("RETR " + id + "\r\n");
		ExpectSuccess (m_Channel, Reason::Stale);
		auto data = ReadMessageLines (m_Channel, *size);
		Require (data.size () == *size);
		return data;
	}

public:
	explicit Pop3Session (Channel & channel)
		: m_Channel (channel)
	{
	}
	Pop3Session (const Pop3Session &) = delete;
	Pop3Session & operator= (const Pop3Session &) = delete;

	Capabilities Caps () const { return m_Caps; }

	/// RFC 2449 section 5 permits a direct probe after CAPA -ERR.
	/// A successful capability list or an omitted CAPA leaves no
	/// implicit permission to probe unadvertised commands.
	bool CanCheckUidl () const { return m_Caps.uidl || m_ProbeUidl; }

	/// Send USER and PASS once. Never retain the borrowed password.
	void Login (std::string_view name, std::string_view password, bool probeCapabilities = true)
	{
		Credentials (name, password);
		Require (!std::exchange (m_Started, true));
		ExpectSuccess (m_Channel);
		if (probeCapabilities)
		{
			m_Channel.Send ("CAPA\r\n");
			const auto reply = ReadStatus (m_Channel);
			if (ErrorReply (reply))
				m_ProbeUidl = m_ProbeTop = true;
			else
			{
				Require (Success (reply));
				ReadCapabilities ();
			}
		}
		m_Channel.Send ("USER ");
		m_Channel.Send (name);
		m_Channel.Send ("\r\n");
		ExpectSuccess (m_Channel, Reason::Authentication);
		m_Channel.Send ("PASS ");
		m_Channel.Send (password);
		m_Channel.Send ("\r\n");
		ExpectSuccess (m_Channel, Reason::Authentication);
		m_Account = name;
	}

	Status Stat ()
	{
		Require (!m_Account.empty ());
		m_Channel.Send ("STAT\r\n");
		const auto line = ExpectSuccess (m_Channel);
		Require (line.starts_with ("+OK "));
		const auto [countText, sizeText] = Pair (std::string_view (line).substr (4));
		const auto count = ParseUnsigned (countText);
		const auto size = ParseUnsigned (sizeText);
		Require (count && size);
		Require (*count <= MaxMessages, Reason::TooLarge);
		Require (*count || !*size);
		m_Status = Status { static_cast<unsigned> (*count), *size };
		return *m_Status;
	}

	/// Keep large items visible in a metadata scan without
	/// allocating any payload or changing the RETR ceiling.
	std::vector<Listing> List (bool metadataOnly = false)
	{
		Require (!m_Account.empty ());
		m_Channel.Send ("LIST\r\n");
		ExpectSuccess (m_Channel);
		std::vector<Listing> result;
		for (;;)
		{
			auto line = NextMultilineLine (m_Channel);
			if (!line) break;
			Require (result.size () < MaxMessages);
			const auto [numberText, sizeText] = Pair (*line);
			const auto number = ParseUnsigned (numberText);
			const auto size = ParseUnsigned (sizeText);
			Require (number && *number == result.size () + 1);
			Require (size.has_value ());
			Require (metadataOnly || *size <= MaxMessage, Reason::TooLarge);
			result.push_back ({ static_cast<unsigned> (*number), *size });
		}
		return result;
	}

	/// Probe a legacy server at most once. An explicit refusal
	/// of an advertised UIDL or malformed input aborts the scan.
	std::optional<std::vector<UidlEntry>> Uidl ()
	{
		Require (!m_Account.empty ());
		if (!CanCheckUidl ()) return std::nullopt;
		m_Channel.Send ("UIDL\r\n");
		if (std::exchange (m_ProbeUidl, false))
		{
			const auto reply = ReadStatus (m_Channel);
			if (ErrorReply (reply)) return std::nullopt;
			Require (Success (reply));
		}
		else
			ExpectSuccess (m_Channel, Reason::Stale);
		std::vector<UidlEntry> result;
		for (;;)
		{
			auto line = NextMultilineLine (m_Channel);
			if (!line) break;
			Require (result.size () < MaxMessages);
			const auto [numberText, id] = Pair (*line);
			const auto number = ParseUnsigned (numberText);
			Require (number && *number == result.size () + 1);
			Require (CanonicalUidl (id));
			for (const auto & entry : result) Require (std::string_view (entry.id) != id);
			result.push_back ({ static_cast<unsigned> (*number), std::string (id) });
		}
		m_Caps.uidl = true;
		return result;
	}

private:
	// Only a complete, correctly framed response permits skipping
	// malformed MIME metadata and continuing a mailbox scan.
	std::optional<Headers> LoadHeaders (unsigned number, std::optional<size_t> expected)
	{
		CheckNumber (number);
		const auto id = std::to_string (number);
		if (m_Caps.top || m_ProbeTop)
		{
			m_ProbeTop = false;
			m_Channel.Send ("TOP " + id + " 0\r\n");
			const auto reply = ReadStatus (m_Channel);
			if (Success (reply))
			{
				const auto limit = std::min (expected.value_or (MaxMessage), MaxHeaderBlock + 4);
				auto data = ReadMessageLines (m_Channel, limit);
				const auto end = data.find ("\r\n\r\n");
				// TOP n 0 includes the blank line separating headers
				// from the body, even when there are no headers.
				Require (data == "\r\n" || (!data.starts_with ("\r\n") && end != data.npos && end + 4 == data.size ()));
				m_Caps.top = true;
				return Headers::Parse (data);
			}
			Require (ErrorReply (reply));
			m_Caps.top = false;
		}
		return Headers::Parse (RetrieveBytes (number, expected));
	}

	// Only call with a row from this session's completed LIST.
	void LoadSummary (Summary & item)
	{
		if (!item.size || item.size > MaxMessage) return;
		if (auto fields = LoadHeaders (item.number, item.size))
		{
			item.headers = std::move (*fields);
			item.hasHeaders = true;
		}
	}

public:
	/// TOP n 0 has a separate header budget. When TOP is
	/// unavailable, use RETR with a fresh size check.
	Headers FetchHeaders (unsigned number)
	{
		auto parsed = LoadHeaders (number, std::nullopt);
		Require (parsed.has_value ());
		return std::move (*parsed);
	}

	/// A selection crossing sessions must still designate the same
	/// UIDL at the same ordinal. Abort before RETR on any mismatch.
	Message Retrieve (unsigned number, const Summary * selected = nullptr)
	{
		CheckNumber (number);
		std::optional<size_t> expected;
		if (selected)
		{
			Require (CanCheckUidl () && selected->number == number && selected->account == m_Account
					&& CanonicalUidl (selected->uid),
				Reason::Stale);
			Require (selected->size <= MaxMessage, Reason::TooLarge);
			const auto id = std::to_string (number);
			m_Channel.Send ("UIDL " + id + "\r\n");
			const auto reply = ExpectSuccess (m_Channel, Reason::Stale);
			Require (reply == "+OK " + id + " " + selected->uid, Reason::Stale);
			m_ProbeUidl = false;
			m_Caps.uidl = true;
			expected = selected->size;
		}
		auto parsed = Message::Parse (RetrieveBytes (number, expected));
		Require (parsed.has_value ());
		return std::move (*parsed);
	}

	/// Return an owning snapshot. Borrow only a previous snapshot
	/// from the same route. A renumbered UID can reuse metadata,
	/// while an absent UIDL always disables reuse.
	std::vector<Summary> Summaries (bool includeHeaders = true, std::span<const Summary> previous = { },
		size_t headerLimit = MaxMessages)
	{
		Require (previous.size () <= MaxMessages && headerLimit <= MaxMessages, Reason::InvalidInput);
		const auto status = Stat ();
		auto listings = List (true);
		Require (status.count == listings.size ());
		auto remaining = status.size;
		for (const auto & item : listings)
		{
			Require (item.size <= remaining);
			remaining -= item.size;
		}
		Require (remaining == 0);
		auto uidls = Uidl ();
		if (uidls) Require (uidls->size () == listings.size ());
		std::map<std::string_view, const Summary *> known;
		if (includeHeaders && uidls)
			for (const auto & item : previous)
				if (item.hasHeaders && item.account == m_Account && CanonicalUidl (item.uid))
					Require (known.emplace (item.uid, &item).second, Reason::Stale);
		std::vector<Summary> result;
		result.reserve (listings.size ());
		for (size_t i = 0; i < listings.size (); ++i)
		{
			Summary item;
			item.account = m_Account;
			item.number = listings[i].number;
			item.size = listings[i].size;
			if (uidls)
			{
				Require ((*uidls)[i].number == item.number);
				item.uid = (*uidls)[i].id;
			}
			if (includeHeaders && item.size && item.size <= MaxMessage)
			{
				const auto match = known.find (item.uid);
				if (match != known.end () && match->second->size == item.size)
				{
					item.headers = match->second->headers;
					item.hasHeaders = true;
				}
				else if (listings.size () - i <= headerLimit)
					LoadSummary (item);
			}
			result.push_back (std::move (item));
		}
		return result;
	}

	/// Refresh a contiguous window on the same route. Recheck
	/// every borrowed row before requesting any message data.
	/// A successful result owns the full new mailbox inventory
	/// and headers for eligible rows in the selected window only.
	std::vector<Summary> HeaderPage (std::span<const Summary> requested)
	{
		Require (!requested.empty () && requested.size () <= MaxPageHeaders, Reason::InvalidInput);
		Require (CanCheckUidl (), Reason::Stale);
		auto rows = Summaries (false);
		const auto first = requested.front ().number;
		Require (m_Caps.uidl && first && first <= rows.size () && requested.size () <= rows.size () - (first - 1),
			Reason::Stale);
		auto page = std::span<Summary> (rows).subspan (first - 1, requested.size ());
		for (size_t i = 0; i < page.size (); ++i)
		{
			const auto & item = page[i];
			const auto & prior = requested[i];
			Require (item.account == prior.account && item.number == prior.number
					&& item.uid == prior.uid && item.size == prior.size,
				Reason::Stale);
		}
		for (auto & item : page) LoadSummary (item);
		return rows;
	}

	/// RSET clears transient transaction state. There is no DELE
	/// primitive, so the mailbox is never modified.
	void Reset ()
	{
		Require (!m_Account.empty ());
		m_Channel.Send ("RSET\r\n");
		ExpectSuccess (m_Channel);
		m_Status.reset ();
	}

	void Quit ()
	{
		Require (!m_Account.empty ());
		m_Account.clear ();
		m_Channel.Send ("QUIT\r\n");
		ExpectSuccess (m_Channel);
	}
};

struct MailboxList
{
	Capabilities capabilities;
	std::vector<Summary> messages;
	std::string account;
};

/// Authenticate, list and quit. Limit new header requests to the
/// newest rows. The caller must retire previous on route changes.
template <class Channel>
MailboxList ListMailbox (Channel & channel, std::string_view name, std::string_view password,
	bool includeHeaders = true, const MailboxList * previous = nullptr, size_t headerLimit = MaxMessages)
{
	Require (headerLimit <= MaxMessages && (!previous || previous->messages.size () <= MaxMessages),
		Reason::InvalidInput);
	Pop3Session<Channel> session (channel);
	session.Login (name, password);
	MailboxList result;
	result.account = name;
	std::span<const Summary> known;
	if (previous && previous->account == name) known = previous->messages;
	result.messages = session.Summaries (includeHeaders, known, headerLimit);
	result.capabilities = session.Caps ();
	session.Quit ();
	return result;
}

/// Select by number in the current session. Zero asks for the
/// newest message and the empty mailbox returns zero.
template <class Channel>
std::pair<unsigned, Message> Read (Channel & channel, std::string_view name, std::string_view password, unsigned number)
{
	Require (number <= MaxMessages, Reason::InvalidInput);
	Pop3Session<Channel> session (channel);
	session.Login (name, password, false);
	const auto count = session.Stat ().count;
	if (!count)
	{
		session.Quit ();
		return { };
	}
	if (!number) number = count;
	Require (number <= count, Reason::Stale);
	auto message = session.Retrieve (number);
	session.Quit ();
	return { number, std::move (message) };
}

/// Revalidate a borrowed selection on a fresh trusted channel.
/// A missing UIDL must never fall back to the numeric overload.
/// Zero is a valid size for an empty message.
template <class Channel>
std::pair<unsigned, Message> Read (
	Channel & channel, std::string_view name, std::string_view password, const Summary & selected)
{
	Require (selected.account == name && CanonicalUidl (selected.uid) && selected.number
			&& selected.number <= MaxMessages,
		Reason::Stale);
	Require (selected.size <= MaxMessage, Reason::TooLarge);
	Pop3Session<Channel> session (channel);
	session.Login (name, password);
	Require (session.CanCheckUidl () && selected.number <= session.Stat ().count, Reason::Stale);
	auto message = session.Retrieve (selected.number, &selected);
	session.Quit ();
	return { selected.number, std::move (message) };
}
}
