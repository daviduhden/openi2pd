/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: read-only IMAP INBOX over a verified I2P tunnel.
 */

#pragma once

#include "Mail.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <openssl/evp.h>

namespace i2p::mail::imap
{
/// Read a nonempty field separated by a single space. No quoted
/// values or literals are permitted in the numeric inventory.
inline std::string_view Field (std::string_view & line)
{
	const auto space = line.find (' ');
	const auto value = line.substr (0, space);
	Require (!value.empty () && (space == line.npos || space + 1 < line.size ()));
	line.remove_prefix (space == line.npos ? line.size () : space + 1);
	return value;
}

/// UID, UIDVALIDITY and sequence numbers are nonzero uint32 values.
/// A checked UID may be used in a UID FETCH command.
inline std::uint32_t Identifier (std::string_view value)
{
	const auto number = ParseUnsigned (value);
	Require (number && !value.starts_with ('0') && std::in_range<std::uint32_t> (*number));
	return static_cast<std::uint32_t> (*number);
}

inline size_t Octets (std::string_view value)
{
	const auto number = ParseUnsigned (value);
	Require (number && std::in_range<std::int64_t> (*number));
	return *number;
}

inline bool Atom (std::string_view value)
{
	if (value.empty () || value.find_first_of ("(){ %*\"\\]") != value.npos) return false;
	return std::all_of (value.begin (), value.end (), [] (char c)
	{
		const auto byte = static_cast<unsigned char> (c);
		return byte >= 33 && byte <= 126;
	});
}

inline constexpr size_t MaxMailboxName = 256;
inline constexpr size_t MaxMailboxWire = 1024;

inline bool IsInboxMailbox (std::string_view name)
{
	if (name.size () != 5) return false;
	constexpr std::string_view inbox = "inbox";
	for (size_t i = 0; i < inbox.size (); ++i)
	{
		char c = name[i];
		if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
		if (c != inbox[i]) return false;
	}
	return true;
}

/// Shared display-safe predicate: prompt-safe UTF-8 with no U+2065
/// replacement marker and no leading zero-width combining/format
/// unit. Mirrors Mime Display and StoreDrafts Visible.
inline bool DisplaySafe (std::string_view value)
{
	namespace text = i2p::tui::terminal::text;
	return text::IsPromptText (value) && value.find ("\u2065") == value.npos
		&& (value.empty () || text::DisplayUnit (value, 0).width != 0);
}

/// A folder operand is printable display-safe UTF-8 without list
/// wildcards or ambiguous outer spaces. Quotes and backslashes are
/// allowed and escaped by the command serializer; controls, invalid
/// UTF-8, U+2065, leading zero-width units and bidirectional overrides
/// are rejected.
inline bool SafeMailboxName (std::string_view name)
{
	if (name.empty () || name.size () > MaxMailboxName) return false;
	if (name.front () == ' ' || name.back () == ' ') return false;
	if (name.find_first_of ("*%") != name.npos) return false;
	return DisplaySafe (name);
}

/// Canonical client-side mailbox identity. Empty selects the special
/// INBOX, while every other mailbox remains case-sensitive UTF-8.
inline std::string MailboxName (std::string_view name)
{
	if (name.empty ()) return "INBOX";
	Require (SafeMailboxName (name), Reason::InvalidInput);
	return IsInboxMailbox (name) ? std::string ("INBOX") : std::string (name);
}

/// RFC 3501 section 5.1.3 modified UTF-7 for IMAP4rev1. Input is
/// display UTF-8; no control or unsupported scalar is encoded.
inline std::optional<std::string> EncodeMailbox (std::string_view name)
{
	namespace text = i2p::tui::terminal::text;
	if (!SafeMailboxName (name)) return std::nullopt;
	static constexpr std::string_view alphabet =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+,";
	std::string result, run;
	const auto flush = [&] () -> bool
	{
		if (run.empty ()) return true;
		if (result.size () + 1 + ((run.size () + 2) / 3) * 4 + 1 > MaxMailboxWire) return false;
		result += '&';
		for (size_t i = 0; i < run.size (); i += 3)
		{
			const size_t left = run.size () - i;
			const std::uint32_t bits =
				(static_cast<std::uint32_t> (static_cast<unsigned char> (run[i])) << 16)
				| (left > 1 ? static_cast<std::uint32_t> (static_cast<unsigned char> (run[i + 1])) << 8 : 0)
				| (left > 2 ? static_cast<std::uint32_t> (static_cast<unsigned char> (run[i + 2])) : 0);
			const size_t count = left >= 3 ? 4 : left + 1;
			for (size_t j = 0; j < count; ++j)
				result += alphabet[(bits >> (18 - 6 * j)) & 63];
		}
		result += '-';
		run.clear ();
		return true;
	};
	for (size_t offset = 0; offset < name.size ();)
	{
		const auto unit = text::Decode (name, offset);
		offset += unit.length;
		const auto cp = unit.codePoint;
		if (cp >= 0x20 && cp <= 0x7E && cp != '&')
		{
			if (!flush ()) return std::nullopt;
			if (result.size () >= MaxMailboxWire) return std::nullopt;
			result += static_cast<char> (cp);
		}
		else if (cp == '&')
		{
			if (!flush ()) return std::nullopt;
			if (result.size () + 2 > MaxMailboxWire) return std::nullopt;
			result += "&-";
		}
		else
		{
			const auto appendUnit = [&] (std::uint32_t code) -> bool
			{
				if (run.size () + 2 > MaxMailboxWire) return false;
				run += static_cast<char> ((code >> 8) & 0xFF);
				run += static_cast<char> (code & 0xFF);
				return true;
			};
			if (cp <= 0xFFFF)
			{
				if (!appendUnit (cp)) return std::nullopt;
			}
			else
			{
				const auto value = cp - 0x10000;
				if (!appendUnit (0xD800 + (value >> 10))
					|| !appendUnit (0xDC00 + (value & 0x3FF))) return std::nullopt;
			}
		}
	}
	if (!flush () || result.size () > MaxMailboxWire) return std::nullopt;
	return result;
}

/// Serialize an already validated mailbox argument as an IMAP quoted
/// string. Only quote and backslash need escaping; no literal is used.
inline std::string QuoteImapFolder (std::string_view mailbox)
{
	Require (!mailbox.empty () && mailbox.size () <= MaxMailboxWire
		&& DisplaySafe (mailbox), Reason::InvalidInput);
	std::string result;
	result.reserve (mailbox.size () + 2);
	result.push_back ('"');
	for (const char c : mailbox)
	{
		const auto byte = static_cast<unsigned char> (c);
		Require (byte >= 0x20 && byte != 0x7F, Reason::InvalidInput);
		if (c == '"' || c == '\\') result.push_back ('\\');
		result.push_back (c);
	}
	result.push_back ('"');
	return result;
}

enum class Revision { Rev1, Rev2 };

/// IMAP4rev1 and dual-version sessions use modified UTF-7 until
/// ENABLE is implemented. IMAP4rev2 alone uses Net-Unicode UTF-8.
inline std::string MailboxWire (std::string_view name, Revision revision)
{
	const auto canonical = MailboxName (name);
	if (IsInboxMailbox (canonical)) return "INBOX";
	if (revision == Revision::Rev2) return canonical;
	const auto encoded = EncodeMailbox (canonical);
	Require (encoded.has_value (), Reason::InvalidInput);
	return *encoded;
}

/// Only a positive pre-authentication list can authorize PLAIN.
/// A later list can omit authentication mechanisms. Dual-version
/// servers use rev1 rules until ENABLE IMAP4rev2 (RFC 9051).
inline Revision CheckCapabilities (std::string_view code, bool authenticated = false)
{
	Require (Field (code) == "capability");
	std::set<std::string_view> names;
	while (!code.empty ())
	{
		const auto name = Field (code);
		Require (names.size () < MaxCapabilities && name.size () <= MaxCapabilityLine
			&& Atom (name) && names.insert (name).second);
	}
	Require (names.contains ("imap4rev1") || names.contains ("imap4rev2"), Reason::Unsupported);
	if (!authenticated)
		Require (names.contains ("auth=plain") && !names.contains ("starttls") && !names.contains ("logindisabled"),
			Reason::Unsupported);
	return names.contains ("imap4rev1") ? Revision::Rev1 : Revision::Rev2;
}

enum class FlagList { Message, Permanent, Mailbox };

/// Consume the complete parenthesized list. Message keywords are
/// atoms, mailbox attributes require a backslash and the wildcard
/// belongs only to PERMANENTFLAGS. No flags are stored or changed.
inline void CheckFlags (std::string_view list, FlagList kind)
{
	Require (list.starts_with ('(') && list.ends_with (')'));
	list.remove_prefix (1);
	list.remove_suffix (1);
	std::set<std::string_view> seen;
	while (!list.empty ())
	{
		auto flag = Field (list);
		Require (seen.insert (flag).second);
		if (flag == "\\*" && kind == FlagList::Permanent) continue;
		if (flag.starts_with ('\\')) flag.remove_prefix (1);
		else Require (kind != FlagList::Mailbox);
		Require (Atom (flag));
	}
	if (kind == FlagList::Mailbox)
	{
		Require (!seen.contains ("\\noselect") && !seen.contains ("\\nonexistent"), Reason::Stale);
		Require (!(seen.contains ("\\marked") && seen.contains ("\\unmarked"))
			&& !(seen.contains ("\\haschildren") && seen.contains ("\\hasnochildren")), Reason::Stale);
	}
}

/// Parse one IMAP quoted string with only quote and backslash
/// escapes. The surrounding line already forbids controls and NUL.
inline std::string QuotedString (std::string_view & value)
{
	Require (value.starts_with ('"'));
	value.remove_prefix (1);
	std::string result;
	while (!value.empty ())
	{
		const char c = value.front ();
		value.remove_prefix (1);
		if (c == '"') return result;
		if (c == '\\')
		{
			Require (!value.empty ());
			const char escaped = value.front ();
			Require (escaped == '"' || escaped == '\\');
			result += escaped;
			value.remove_prefix (1);
			continue;
		}
		const auto byte = static_cast<unsigned char> (c);
		Require (byte >= 0x20 && byte != 0x7F);
		result += c;
	}
	Require (false);
	return { };
}

/// An EXAMINE response LIST needs no OLDNAME data or literals.
/// Limit structure to a NIL or one quoted hierarchy delimiter and an
/// atom or quoted mailbox name. Folded and raw views have identical
/// offsets; only protocol tokens are folded, so custom mailbox names
/// keep their exact case.
inline void CheckMailboxList (std::string_view folded, std::string_view raw, std::string_view expected)
{
	Require (folded.size () == raw.size ());
	const auto close = folded.find (')');
	Require (close != folded.npos && folded.substr (close).starts_with (") "));
	CheckFlags (folded.substr (0, close + 1), FlagList::Mailbox);
	size_t position = close + 2;
	auto delimiter = folded.substr (position);
	if (delimiter.starts_with ("nil ")) position += 4;
	else
	{
		Require (delimiter.starts_with ('"'));
		const auto parsed = QuotedString (delimiter);
		Require (parsed.size () == 1 && delimiter.starts_with (' '));
		position += folded.size () - position - delimiter.size () + 1;
	}
	Require (position <= raw.size ());
	auto mailbox = raw.substr (position);
	std::string name;
	if (mailbox.starts_with ('"'))
	{
		name = QuotedString (mailbox);
		Require (mailbox.empty ());
	}
	else
	{
		Require (Atom (mailbox));
		name = std::string (mailbox);
	}
	Require (!name.empty ());
	if (IsInboxMailbox (expected))
		Require (IsInboxMailbox (name), Reason::Stale);
	else
		Require (name == expected, Reason::Stale);
}

inline void CheckInbox (std::string_view list)
{
	CheckMailboxList (list, list, "inbox");
}

/// Parse protocol syntax only. Discard human-readable response text.
/// A closed or unstable mailbox invalidates the entire operation.
inline std::string_view ResponseCode (std::string_view reply)
{
	if (!reply.starts_with ('[')) return { };
	const auto end = reply.find (']');
	Require (end != reply.npos && end > 1 && end + 1 < reply.size () && reply[end + 1] == ' ');
	const auto code = reply.substr (1, end - 1);
	const auto name = code.substr (0, code.find (' '));
	Require (Atom (name));
	Require (name != "closed" && name != "uidnotsticky" && name != "read-write"
			&& name != "expungeissued" && name != "corruption", Reason::Stale);
	return code;
}

inline std::string_view StatusCode (std::string_view reply, Reason refusal = Reason::Rejected)
{
	if (reply.starts_with ("no ") || reply.starts_with ("bad ")) throw Failure { refusal };
	Require (reply.starts_with ("ok "));
	return ResponseCode (reply.substr (3));
}

/// Only inventory entries established by this session can supply
/// command operands. The caller owns the channel and must retire it
/// on every failure, including a missing completion after a literal.
template <class Channel> class Session final
{
	Channel & m_Channel;
	unsigned m_Tag = 0;
	std::uint32_t m_Validity = 0;
	MailboxList m_Inbox;
	std::string m_Mailbox = "INBOX";
	Revision m_Revision = Revision::Rev1;
	bool m_Ready = false;

	// Tags are decimal. Validate printable UTF-8 and fold only ASCII
	// protocol syntax; mailbox names retain their exact case in raw.
	std::string Line (std::string * raw = nullptr)
	{
		namespace text = i2p::tui::terminal::text;
		auto line = ReadLine (m_Channel);
		for (size_t offset = 0; offset < line.size ();)
		{
			const auto unit = text::Decode (line, offset);
			if (unit.length == 1 && static_cast<unsigned char> (line[offset]) >= 0x80)
				Require (false);
			Require (unit.codePoint >= 0x20 && unit.codePoint != 0x7F
				&& !(unit.codePoint >= 0x80 && unit.codePoint <= 0x9F));
			offset += unit.length;
		}
		if (raw) *raw = line;
		for (auto & c : line)
			if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + 32);
		return line;
	}

	std::string ExamineCommand () const
	{
		if (IsInboxMailbox (m_Mailbox)) return "EXAMINE INBOX";
		const auto wire = MailboxWire (m_Mailbox, m_Revision);
		return "EXAMINE " + QuoteImapFolder (wire);
	}

	std::string Begin (std::string_view command)
	{
		const auto tag = std::to_string (++m_Tag);
		m_Channel.Send (tag + " " + std::string (command) + "\r\n");
		return tag;
	}

	// Only the matching tagged OK can commit the requested result.
	// Keep the total line budget independent of any literal lengths.
	template <class Receive>
	std::string Complete (std::string_view tag, size_t limit, Receive receive, Reason refusal = Reason::Rejected)
	{
		for (size_t i = 0; ; ++i)
		{
			std::string raw;
			const auto line = Line (&raw);
			std::string_view reply (line);
			const auto prefix = Field (reply);
			if (prefix == "*")
			{
				Require (i < limit);
				const auto offset = line.size () - reply.size ();
				receive (reply, std::string_view (raw).substr (offset));
				continue;
			}
			Require (prefix == tag);
			return std::string (StatusCode (reply, refusal));
		}
	}

	void Capabilities ()
	{
		const auto greeting = Line ();
		Require (greeting.starts_with ("* ok "), Reason::Unsupported);
		const auto automatic = StatusCode (std::string_view (greeting).substr (2));
		if (!automatic.empty ()) CheckCapabilities (automatic);
		bool found = false;
		const auto code = Complete (Begin ("CAPABILITY"), 1, [&] (std::string_view reply, std::string_view)
		{
			m_Revision = CheckCapabilities (reply);
			found = true;
		});
		if (!code.empty ()) m_Revision = CheckCapabilities (code);
		Require (found, Reason::Unsupported);
	}

	// RFC 4616 PLAIN with an empty authorization identity. Do not
	// assemble a credential-bearing command or retain an encoding.
	void Plain (std::string_view name, std::string_view password)
	{
		Secret raw, encoded;
		raw.used = name.size () + password.size () + 2;
		const auto length = 4 * ((raw.used + 2) / 3);
		Require (raw.used <= raw.bytes.size () && length < encoded.bytes.size ());
		std::copy (name.begin (), name.end (), raw.bytes.data () + 1);
		std::copy (password.begin (), password.end (), raw.bytes.data () + name.size () + 2);
		const int written = EVP_EncodeBlock (reinterpret_cast<unsigned char *> (encoded.bytes.data ()),
			reinterpret_cast<const unsigned char *> (raw.bytes.data ()), static_cast<int> (raw.used));
		Require (written == static_cast<int> (length));
		encoded.used = length;
		m_Channel.Send (encoded.View ());
		m_Channel.Send ("\r\n");
	}

	void Authenticate (std::string_view name, std::string_view password)
	{
		const auto tag = Begin ("AUTHENTICATE PLAIN");
		const auto prompt = Line ();
		if (prompt != "+ ")
		{
			std::string_view reply (prompt);
			Require (Field (reply) == tag);
			(void)StatusCode (reply, Reason::Authentication);
			throw Failure { };
		}
		Plain (name, password);
		// Accept a separate legacy capability update or the tagged
		// response code. Neither authorizes further authentication.
		const auto code = Complete (tag, 1, [this] (std::string_view reply, std::string_view)
			{ m_Revision = CheckCapabilities (reply, true); }, Reason::Authentication);
		if (!code.empty ()) m_Revision = CheckCapabilities (code, true);
	}

	std::optional<std::uint32_t> Examine ()
	{
		std::optional<size_t> count, recent;
		std::optional<std::uint32_t> next, unseen;
		bool flags = false, permanent = false, listed = false;
		const auto expected = MailboxWire (m_Mailbox, m_Revision);
		const auto completion = Complete (Begin (ExamineCommand ()), 32,
			[&] (std::string_view reply, std::string_view raw)
		{
			if (reply.starts_with ("ok "))
			{
				auto code = StatusCode (reply);
				if (code.empty ()) return;
				const auto key = Field (code);
				if (key == "uidvalidity")
				{
					Require (!m_Validity);
					m_Validity = Identifier (code);
				}
				else if (key == "uidnext")
				{
					Require (!next);
					next = Identifier (code);
				}
				else if (key == "permanentflags")
				{
					Require (!std::exchange (permanent, true));
					CheckFlags (code, FlagList::Permanent);
				}
				else if (key == "unseen")
				{
					Require (!unseen);
					unseen = Identifier (code);
				}
				return;
			}
			if (reply.starts_with ("flags "))
			{
				Require (!std::exchange (flags, true));
				CheckFlags (reply.substr (6), FlagList::Message);
				return;
			}
			if (reply.starts_with ("list "))
			{
				Require (!std::exchange (listed, true));
				Require (raw.size () >= 5 && reply.size () == raw.size ());
				CheckMailboxList (reply.substr (5), raw.substr (5), expected);
				return;
			}
			const auto value = ParseUnsigned (Field (reply));
			Require (value.has_value ());
			Require (*value <= MaxMessages, Reason::TooLarge);
			if (reply == "recent")
			{
				// Required by rev1. Tolerate a legacy count from
				// a rev2 server (RFC 9051 section 6.3.2).
				Require (!recent);
				recent = *value;
				return;
			}
			Require (reply == "exists" && !count);
			count = *value;
		});
		Require (completion == "read-only" && count && m_Validity && flags, Reason::Unsupported);
		// RFC 3501 permits legacy defaults for missing UIDNEXT,
		// UNSEEN and PERMANENTFLAGS. Never infer a UIDVALIDITY.
		if (m_Revision == Revision::Rev2)
			Require (listed && permanent && next, Reason::Unsupported);
		else
			Require (recent.has_value (), Reason::Unsupported);
		Require (recent.value_or (0) <= *count && unseen.value_or (0) <= *count, Reason::Stale);
		m_Inbox.messages.resize (*count);
		return next;
	}

	Summary & FetchRow (std::string_view & reply)
	{
		const auto number = Identifier (Field (reply));
		Require (number <= m_Inbox.messages.size () && reply.starts_with ("fetch ("), Reason::Stale);
		reply.remove_prefix (7);
		return m_Inbox.messages[number - 1];
	}

	void Inventory (std::optional<std::uint32_t> next)
	{
		auto & rows = m_Inbox.messages;
		if (rows.empty ()) return;
		const auto code = Complete (Begin ("UID FETCH 1:* (UID RFC822.SIZE)"), rows.size (),
			[&] (std::string_view reply, std::string_view)
			{
				auto & row = FetchRow (reply);
				Require (row.uid.empty () && reply.ends_with (')'));
				reply.remove_suffix (1);
				const auto first = Field (reply);
				const auto value = Field (reply);
				const auto second = Field (reply);
				if (first == "uid" && second == "rfc822.size")
				{
					row.uid = value;
					row.size = Octets (reply);
				}
				else
				{
					Require (first == "rfc822.size" && second == "uid");
					row.uid = reply;
					row.size = Octets (value);
				}
				(void)Identifier (row.uid);
			});
		Require (code.empty ());
		std::uint32_t prior = 0;
		for (size_t i = 0; i < rows.size (); ++i)
		{
			auto & row = rows[i];
			Require (!row.uid.empty (), Reason::Stale);
			const auto uid = Identifier (row.uid);
			Require (uid > prior && (!next || uid < *next), Reason::Stale);
			row.number = static_cast<unsigned> (i + 1);
			row.account = m_Inbox.account;
			prior = uid;
		}
	}

	// FETCH attributes may arrive in either order. The sequence
	// number selects a candidate only. Require its exact UID too.
	std::string Literal (std::string_view reply, const Summary & row, bool headers)
	{
		const bool leading = reply.starts_with ("uid ");
		if (leading)
		{
			reply.remove_prefix (4);
			Require (Field (reply) == row.uid, Reason::Stale);
		}
		Require (Field (reply) == (headers ? "body[header]" : "body[]"));
		Require (reply.starts_with ('{') && reply.ends_with ('}'));
		const auto length = Octets (reply.substr (1, reply.size () - 2));
		const auto limit = headers ? std::min (row.size, MaxHeaderBlock + 4) : row.size;
		Require (length <= limit && length <= MaxMessage, Reason::TooLarge);
		Require (headers || length == row.size);
		auto data = m_Channel.Literal (length);
		Require (data.size () == length && data.find ('\0') == data.npos);
		const auto tail = Line ();
		Require (tail == (leading ? ")" : " uid " + row.uid + ")"), Reason::Stale);
		if (headers)
		{
			const auto separator = data.find ("\r\n\r\n");
			Require (data == "\r\n" || (!data.starts_with ("\r\n") && separator != data.npos
				&& separator + 4 == data.size ()));
		}
		return data;
	}

public:
	/// Borrow a fresh checked channel for one synchronous operation.
	explicit Session (Channel & channel) : m_Channel (channel) { }
	Session (const Session &) = delete;
	Session & operator= (const Session &) = delete;

	/// The caller binds the account and generation before Inspect.
	/// Return a view valid until logout. A selected UIDVALIDITY must
	/// match before any inventory or body request. An empty mailbox
	/// selects INBOX; all other names require a validated display name.
	const MailboxList & Inspect (std::string_view name, std::string_view password,
		std::uint32_t expected = 0, std::string_view mailbox = { })
	{
		Credentials (name, password);
		Require (!m_Tag && !m_Channel.Generation ().empty (), Reason::Stale);
		m_Mailbox = MailboxName (mailbox);
		Capabilities ();
		Authenticate (name, password);
		m_Inbox.account = name;
		const auto next = Examine ();
		Require (!expected || expected == m_Validity, Reason::Stale);
		Inventory (next);
		m_Ready = true;
		return m_Inbox;
	}

	std::uint32_t Validity () const noexcept { return m_Validity; }

	/// Load a single header window. Cache reuse requires the caller
	/// to confirm the same listener, mailbox and UIDVALIDITY.
	void LoadHeaders (size_t first, size_t count, const MailboxList * previous = nullptr)
	{
		auto & rows = m_Inbox.messages;
		Require (m_Ready && first <= rows.size () && count <= rows.size () - first && count <= MaxPageHeaders);
		std::set<std::string_view> pending;
		std::string ids;
		for (auto & row : std::span<Summary> (rows).subspan (first, count))
		{
			if (!row.size || row.size > MaxMessage) continue;
			if (previous && previous->account == m_Inbox.account)
			{
				const auto & prior = previous->messages;
				const auto match = std::ranges::find (prior, row.uid, &Summary::uid);
				if (match != prior.end () && match->hasHeaders && match->account == row.account
					&& match->size == row.size)
				{
					row.headers = match->headers;
					row.hasHeaders = true;
					continue;
				}
			}
			pending.insert (row.uid);
			if (!ids.empty ()) ids += ',';
			ids += row.uid;
		}
		if (pending.empty ()) return;
		const auto code = Complete (Begin ("UID FETCH " + ids + " (UID BODY.PEEK[HEADER])"), pending.size (),
			[&] (std::string_view reply, std::string_view)
			{
				auto & row = FetchRow (reply);
				Require (pending.erase (row.uid) == 1, Reason::Stale);
				const auto data = Literal (reply, row, true);
				if (auto fields = Headers::Parse (data))
				{
					row.headers = std::move (*fields);
					row.hasHeaders = true;
				}
			});
		Require (code.empty () && pending.empty (), Reason::Stale);
	}

	/// Read only the requested UID from the current inventory.
	Message Retrieve (size_t index)
	{
		Require (m_Ready && index < m_Inbox.messages.size (), Reason::Stale);
		const auto & row = m_Inbox.messages[index];
		Require (row.size <= MaxMessage, Reason::TooLarge);
		std::string data;
		bool received = false;
		const auto code = Complete (Begin ("UID FETCH " + row.uid + " (UID BODY.PEEK[])"), 1,
			[&] (std::string_view reply, std::string_view)
			{
				Require (&FetchRow (reply) == &row, Reason::Stale);
				data = Literal (reply, row, false);
				received = true;
			});
		Require (received && code.empty (), Reason::Stale);
		auto message = Message::Parse (data);
		Require (message.has_value ());
		return std::move (*message);
	}

	/// Only a BYE followed by the tagged OK releases the snapshot.
	MailboxList Finish ()
	{
		Require (std::exchange (m_Ready, false));
		bool bye = false;
		const auto code = Complete (Begin ("LOGOUT"), 1, [&] (std::string_view reply, std::string_view)
		{
			Require (reply.starts_with ("bye "));
			(void)ResponseCode (reply.substr (4));
			bye = true;
		});
		Require (bye && code.empty ());
		return std::move (m_Inbox);
	}
};
}
