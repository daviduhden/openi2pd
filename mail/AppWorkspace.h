/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: in-memory mail workspace.
 */

#pragma once

#include "Mail.h"
#include "OpenPgp.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p::mail::workspace
{
inline constexpr size_t MaxAccounts = 4;
inline constexpr size_t MaxDrafts = 8;
inline constexpr size_t MaxSent = 8;
inline constexpr size_t HeaderWindow = MaxPageHeaders;

/// Empty input is an explicit request for the newest item. Cancellation
/// never passes through this parser, including after rejected input.
inline unsigned Number (std::string_view input)
{
	if (input.empty ()) return 0;
	const auto value = ParseUnsigned (input);
	Require (input.size () <= 10 && value && *value && *value <= MaxMessages, Reason::InvalidInput);
	return static_cast<unsigned> (*value);
}

/// A selection owns the exact row the reader saw. Keep the listener
/// generation private. Never retry by number if a check fails.
struct Selection
{
	Summary row;
	std::string generation;
	std::uint32_t uidValidity = 0;
};

/// Identity snapshot for the highlighted row and up to eleven
/// older neighbors. Omit header text from the worker request.
struct HeaderSelection
{
	std::vector<Summary> rows;
	std::string generation;
	std::uint32_t uidValidity = 0;
};

struct Inbox
{
	MailboxList list;
	std::string generation;
	// Zero designates POP3. IMAP must supply a nonzero UIDVALIDITY
	// for INBOX, independent of the listener generation.
	std::uint32_t uidValidity = 0;

	bool Stable () const noexcept { return uidValidity || list.capabilities.uidl; }

	Selection Select (size_t index) const
	{
		Require (index < list.messages.size (), Reason::Stale);
		const auto & item = list.messages[index];
		Require (Stable () && CanonicalUidl (item.uid), Reason::Unsupported);
		Require (item.account == list.account && item.number == index + 1 && item.size, Reason::Stale);
		Require (item.size <= MaxMessage, Reason::TooLarge);
		return { item, generation, uidValidity };
	}

	/// Select in mailbox order. The caller must translate any
	/// filtered cursor to the highlighted item's mailbox index.
	HeaderSelection SelectHeaders (size_t index) const
	{
		Require (index < list.messages.size () && list.messages.size () <= MaxMessages, Reason::Stale);
		Require (Stable (), Reason::Unsupported);
		HeaderSelection selected;
		selected.generation = generation;
		selected.uidValidity = uidValidity;
		const auto first = index + 1 - std::min (index + 1, HeaderWindow);
		for (size_t i = first; i <= index; ++i)
		{
			const auto & item = list.messages[i];
			Require (item.account == list.account && item.number == i + 1 && CanonicalUidl (item.uid), Reason::Stale);
			selected.rows.push_back ({ item.number, item.size, item.uid, { }, item.account, false });
		}
		return selected;
	}

	/// Return newest first. Search only already available local fields.
	std::vector<size_t> Filter (std::string_view term) const
	{
		const auto needle = detail::Lower (term);
		std::vector<size_t> result;
		for (size_t i = list.messages.size (); i; --i)
		{
			const auto & h = list.messages[i - 1].headers;
			const auto contains = [&needle] (std::string_view field)
			{ return detail::Lower (field).find (needle) != std::string::npos; };
			if (needle.empty () || contains (h.from) || contains (h.subject) || contains (h.date)
				|| contains (h.to) || contains (h.cc))
				result.push_back (i - 1);
		}
		return result;
	}
};

/// Borrow the previous snapshot only for the same native listener.
/// External tunnels have no generation. A fresh scan never reuses
/// their headers. Bound retained metadata even after UIDL reordering.
template <class Channel>
Inbox Scan (Channel & channel, std::string_view name, std::string_view password, bool headers, const Inbox * previous)
{
	Inbox result;
	result.generation = channel.Generation ();
	const bool reuse = previous && !previous->uidValidity && !result.generation.empty ()
		&& result.generation == previous->generation;
	result.list = ListMailbox (channel, name, password, headers, reuse ? &previous->list : nullptr, HeaderWindow);
	auto & rows = result.list.messages;
	for (size_t i = 0; i + HeaderWindow < rows.size (); ++i)
	{
		rows[i].headers = { };
		rows[i].hasHeaders = false;
	}
	return result;
}

/// Request one page through a fresh channel. The worker borrows
/// the selection until QUIT. Publish no partial result on failure.
template <class Channel>
Inbox LoadPage (Channel & channel, std::string_view name, std::string_view password, const HeaderSelection & selected)
{
	Require (!selected.uidValidity && channel.Generation () == selected.generation && !selected.rows.empty ()
			&& selected.rows.size () <= HeaderWindow,
		Reason::Stale);
	const auto first = selected.rows.front ().number;
	for (size_t i = 0; i < selected.rows.size (); ++i)
	{
		const auto & item = selected.rows[i];
		Require (item.account == name && item.number && item.number <= MaxMessages && item.number == first + i
				&& CanonicalUidl (item.uid),
			Reason::Stale);
	}
	Pop3Session<Channel> session (channel);
	session.Login (name, password);
	Inbox result;
	result.generation = selected.generation;
	result.list.account = name;
	result.list.messages = session.HeaderPage (selected.rows);
	result.list.capabilities = session.Caps ();
	session.Quit ();
	return result;
}

/// Compare before authentication. In explicitly trusted external
/// mode only the account, number, UIDL and size can be verified.
template <class Channel>
std::pair<unsigned, Message> Open (Channel & channel, std::string_view name, std::string_view password,
	const Selection & selected)
{
	Require (!selected.uidValidity && channel.Generation () == selected.generation, Reason::Stale);
	return Read (channel, name, password, selected.row);
}

enum class Response { Reply, ReplyAll, Forward };

/// Propose other visible recipients as Cc (RFC 5322 section 3.6.3).
/// Require the account to appear explicitly in To or Cc. A blind
/// recipient could otherwise reveal their participation to everyone.
inline std::string SuggestedCopies (const ReplyAddresses & reply, std::string_view account)
{
	Require (Account (account) && Account (reply.author) && reply.complete && reply.visible.size () <= MaxRecipients,
		Reason::UnsafeReplyAll);
	std::set<std::string> seen { detail::Lower (account), detail::Lower (reply.author) };
	Require (seen.size () == 2, Reason::UnsafeReplyAll);
	bool visible = false;
	std::string copies;
	for (const auto & address : reply.visible)
	{
		Require (Account (address), Reason::UnsafeReplyAll);
		if (address == account) visible = true;
		if (!seen.insert (detail::Lower (address)).second) continue;
		if (!copies.empty ()) copies += ", ";
		copies += address;
	}
	Require (visible, Reason::UnsafeReplyAll);
	return copies;
}

/// Return an editable suggestion. Only a separate, complete review
/// authorizes submission. Quote projected text without attachments.
inline Outgoing Respond (const Message & source, Response mode, std::string_view account)
{
	Outgoing result;
	const bool forward = mode == Response::Forward;
	if (!forward) result.to = source.reply.author;
	if (mode == Response::ReplyAll) result.cc = SuggestedCopies (source.reply, account);
	const auto prefix = detail::Lower (std::string_view (source.subject).substr (0, 4));
	if (forward)
	{
		if (!prefix.starts_with ("fw:") && prefix != "fwd:") result.subject = "Fwd: ";
	}
	else if (!prefix.starts_with ("re:"))
		result.subject = "Re: ";
	Require (source.subject.size () <= MaxSubject - result.subject.size (), Reason::TooLarge);
	result.subject += source.subject;
	std::string_view body (source.body);
	while (!body.empty ())
	{
		const auto end = body.find ('\n');
		const auto line = body.substr (0, end);
		Require (line.size () + 3 <= MaxBody - result.body.size (), Reason::TooLarge);
		result.body.append ("> ").append (line).push_back ('\n');
		if (end == body.npos) break;
		body.remove_prefix (end + 1);
	}
	return result;
}

inline size_t AttachmentRoom (const Outgoing & draft)
{
	Require (draft.attachments.size () < MaxEnclosures, Reason::TooLarge);
	size_t remaining = MaxOutgoingBytes;
	for (const auto & file : draft.attachments)
	{
		Require (file.data.size () <= remaining, Reason::TooLarge);
		remaining -= file.data.size ();
	}
	return remaining;
}

/// Draft bodies use one LF per line. Reserve the terminator before
/// replacing any bytes so an oversized edit cannot lose old text.
inline void EditLine (std::string & body, size_t offset, bool replace, std::string_view line)
{
	Require (offset <= body.size () && (!offset || body[offset - 1] == '\n')
			&& body.size () <= MaxBody && line.size () < MaxBody && Display (line, false) == line,
		Reason::InvalidInput);
	size_t count = 0;
	if (replace)
	{
		const auto end = body.find ('\n', offset);
		Require (end != body.npos, Reason::InvalidInput);
		count = end + 1 - offset;
	}
	Require (line.size () + 1 <= MaxBody - (body.size () - count), Reason::TooLarge);
	body.replace (offset, count, std::string (line) + '\n');
}

/// Construct a sensitive result in its final storage. Workers hand
/// off the owner by unique_ptr, so a canceled or abandoned job also
/// erases its result before freeing it.
template <class Value> struct MailContent final
{
	Value value;

	template <class Operation> explicit MailContent (Operation operation) : value (operation ()) { }
	MailContent (const MailContent &) = delete;
	MailContent & operator= (const MailContent &) = delete;
	MailContent (MailContent &&) = delete;
	MailContent & operator= (MailContent &&) = delete;
	~MailContent () { Erase (value); }

private:
	static void Erase (Enclosure & file) noexcept
	{
		OPENSSL_cleanse (file.data.data (), file.data.size ());
	}

	static void Erase (pgp::Opened & opened) noexcept
	{
		OPENSSL_cleanse (opened.entity.data (), opened.entity.size ());
	}

	static void Erase (std::pair<unsigned, Message> & received) noexcept
	{
		received.second.ClearContent ();
	}

	static void Erase (detail::Submission & wire) noexcept
	{
		OPENSSL_cleanse (wire.data.data (), wire.data.size ());
		for (auto & address : wire.recipients) OPENSSL_cleanse (address.data (), address.size ());
	}
};

/// A lost final reply locks this draft until the user checks delivery
/// independently. Editing a field cannot clear the uncertainty.
struct Letter
{
	Outgoing content;
	bool uncertain = false;
	pgp::Mode protection = pgp::Mode::Plain;

	explicit Letter (Outgoing value) : content (std::move (value)) { }
	Letter (Letter &&) noexcept = default;
	Letter & operator= (Letter && other) noexcept
	{
		if (this == &other) return *this;
		Clear ();
		content = std::move (other.content);
		uncertain = other.uncertain;
		protection = other.protection;
		return *this;
	}
	~Letter () { Clear (); }

	void RecordFailure (const Failure & failure) noexcept
	{
		if (failure.reason == Reason::DeliveryUnknown) uncertain = true;
	}

	/// Refuse this path even after a failed protection attempt.
	/// Only an explicit policy change can authorize plain mail.
	detail::Submission PreparePlain (std::string_view account) const
	{
		Require (!uncertain, Reason::DeliveryUnknown);
		Require (protection == pgp::Mode::Plain, Reason::Protection);
		return detail::Prepare (account, content);
	}

	/// Validate every field before key selection. Retain only the
	/// ordered envelope for binding, including all blind recipients.
	std::vector<std::string> ProtectedRecipients (std::string_view account, bool available) const
	{
		Require (!uncertain, Reason::DeliveryUnknown);
		Require (available && (pgp::Signs (protection) || pgp::Encrypts (protection)), Reason::Protection);
		MailContent<detail::Submission> plain ([&] { return detail::Prepare (account, content); });
		return std::move (plain.value.recipients);
	}

private:
	// Erase current draft storage on discard, replacement or exit.
	// Earlier editor and library buffers may have independent lifetimes.
	void Clear () noexcept
	{
		auto wipe = [] (std::string & value)
		{
			if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
		};
		wipe (content.to);
		wipe (content.cc);
		wipe (content.bcc);
		wipe (content.subject);
		wipe (content.body);
		for (auto & file : content.attachments)
		{
			wipe (file.filename);
			wipe (file.data);
		}
	}
};

/// The UI owns each account. No login password is part of this model.
/// Keep sent copies local and omit blind addresses from that folder.
struct Maildrop
{
	explicit Maildrop (std::string name) : account (std::move (name))
	{
		// Avoid an allocation on the acceptance path after DATA.
		sent.reserve (MaxSent);
	}
	Maildrop (Maildrop &&) noexcept = default;
	Maildrop & operator= (Maildrop &&) noexcept = default;
	std::string account;
	std::optional<Inbox> inbox;
	std::vector<Letter> drafts;
	std::vector<Outgoing> sent;

	/// An explicit number in a stable snapshot is a selection.
	/// Only a blank request, a missing snapshot or a POP3 list
	/// without UIDL may use the current session's numbering.
	std::optional<size_t> NumberedIndex (unsigned number, Service incoming) const
	{
		Require (incoming == Service::POP3 || incoming == Service::IMAP, Reason::InvalidInput);
		Require (number <= MaxMessages, Reason::InvalidInput);
		if (!number || !inbox) return { };
		Require (inbox->list.account == account && (inbox->uidValidity != 0) == (incoming == Service::IMAP),
			Reason::Stale);
		if (!inbox->Stable ()) return { };
		Require (number <= inbox->list.messages.size (), Reason::InvalidInput);
		return number - 1;
	}

	size_t Create (Outgoing content = { })
	{
		Require (drafts.size () < MaxDrafts, Reason::TooLarge);
		drafts.emplace_back (std::move (content));
		return drafts.size () - 1;
	}

	void Discard (size_t index)
	{
		Require (index < drafts.size (), Reason::Stale);
		drafts.erase (drafts.begin () + static_cast<std::ptrdiff_t> (index));
	}

	/// Only a positive SMTP completion reaches this transition.
	void Accepted (size_t index)
	{
		Require (index < drafts.size (), Reason::Stale);
		Require (!drafts[index].uncertain, Reason::DeliveryUnknown);
		// A Sent copy would expose the plaintext of an encrypted
		// submission. Keep no readable copy in the Sent folder.
		if (pgp::Encrypts (drafts[index].protection)) return Discard (index);
		auto & content = drafts[index].content;
		if (!content.bcc.empty ()) OPENSSL_cleanse (content.bcc.data (), content.bcc.size ());
		content.bcc.clear ();
		if (sent.size () == MaxSent) sent.erase (sent.begin ());
		sent.push_back (std::move (content));
		Discard (index);
	}
};

/// Accounts share the process's routes, never cached data.
/// Indices and references are valid until Add or Forget.
class Accounts
{
public:
	size_t Size () const noexcept { return m_Accounts.size (); }
	Maildrop & At (size_t index) { return m_Accounts.at (index); }

	size_t Add (std::string_view name)
	{
		Require (Account (name), Reason::InvalidInput);
		for (size_t i = 0; i < Size (); ++i)
			if (At (i).account == name) return i;
		Require (Size () < MaxAccounts, Reason::TooLarge);
		m_Accounts.emplace_back (std::string (name));
		return Size () - 1;
	}

	void Forget (size_t index)
	{
		Require (index < Size (), Reason::Stale);
		m_Accounts.erase (m_Accounts.begin () + static_cast<std::ptrdiff_t> (index));
	}

	bool HasDrafts () const
	{
		return std::ranges::any_of (m_Accounts, [] (const Maildrop & box) { return !box.drafts.empty (); });
	}

private:
	std::vector<Maildrop> m_Accounts;
};
}
