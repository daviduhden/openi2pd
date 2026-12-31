/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: map a checked IMAP inventory to the mail workspace.
 */

#pragma once

#include "AppWorkspace.h"
#include "Imap.h"
#include <algorithm>
#include <span>

namespace i2p::mail::workspace
{
/// Bind the listener generation to the canonical mailbox identity.
/// Selection and header reuse cannot cross a mailbox change.
inline std::string ImapGeneration (std::string_view generation, std::string_view mailbox)
{
	const auto identity = imap::MailboxName (mailbox);
	Require (!generation.empty (), Reason::Stale);
	return std::string (generation) + "\n" + identity;
}

/// Publish only a complete inventory. Reuse an earlier header on
/// the same native listener for the same account, mailbox, UIDVALIDITY,
/// UID and exact size. A changed mailbox or epoch forces new requests.
template <class Channel>
Inbox ScanImap (Channel & channel, std::string_view name, std::string_view password, bool headers,
	const Inbox * previous, std::string_view mailbox = { })
{
	const auto generation = ImapGeneration (channel.Generation (), mailbox);
	imap::Session<Channel> session (channel);
	const auto & list = session.Inspect (name, password, 0, mailbox);
	if (headers)
	{
		const bool reuse = previous && previous->uidValidity == session.Validity ()
			&& previous->generation == generation && previous->list.account == name;
		const auto count = std::min (HeaderWindow, list.messages.size ());
		session.LoadHeaders (list.messages.size () - count, count, reuse ? &previous->list : nullptr);
	}
	return { session.Finish (), generation, session.Validity () };
}

/// Validate a frozen selection before login, including every row
/// of a requested page. The generation also binds the listener to
/// the canonical mailbox identity. The wire commands use fresh inventory only.
inline void CheckImapSelection (std::string_view name, std::string_view generation,
	std::string_view selected, std::uint32_t validity, std::span<const Summary> rows)
{
	Require (validity && !generation.empty () && generation == selected && !rows.empty ()
			&& rows.size () <= HeaderWindow, Reason::Stale);
	std::uint32_t previous = 0;
	for (size_t i = 0; i < rows.size (); ++i)
	{
		const auto & row = rows[i];
		Require (row.account == name && row.number && row.number <= MaxMessages
				&& row.number == rows.front ().number + i, Reason::Stale);
		const auto uid = imap::Identifier (row.uid);
		Require (uid > previous, Reason::Stale);
		previous = uid;
	}
}

/// Sequence numbers can change after another client expunges
/// older messages. Match by UID and require every selected row to
/// remain present in order before asking for any message bytes.
inline size_t MatchImapSelection (const MailboxList & list, std::span<const Summary> selected)
{
	Require (!selected.empty (), Reason::Stale);
	const auto & rows = list.messages;
	const auto match = std::ranges::find (rows, selected.front ().uid, &Summary::uid);
	const auto first = static_cast<size_t> (match - rows.begin ());
	Require (selected.size () <= rows.size () - first, Reason::Stale);
	for (size_t i = 0; i < selected.size (); ++i)
	{
		const auto & row = rows[first + i];
		const auto & prior = selected[i];
		Require (prior.uid == row.uid && prior.account == row.account && prior.size == row.size, Reason::Stale);
	}
	return first;
}

/// Recheck the selected page and request only its header sections.
template <class Channel>
Inbox LoadImapPage (Channel & channel, std::string_view name, std::string_view password,
	const HeaderSelection & selected, std::string_view mailbox = { })
{
	const auto generation = ImapGeneration (channel.Generation (), mailbox);
	CheckImapSelection (name, generation, selected.generation, selected.uidValidity, selected.rows);
	imap::Session<Channel> session (channel);
	const auto & list = session.Inspect (name, password, selected.uidValidity, mailbox);
	const auto first = MatchImapSelection (list, selected.rows);
	session.LoadHeaders (first, selected.rows.size ());
	return { session.Finish (), generation, session.Validity () };
}

/// An existing selection has no numeric fallback. Even if its UID
/// moved, keep the number displayed in the original snapshot.
template <class Channel>
std::pair<unsigned, Message> OpenImap (Channel & channel, std::string_view name, std::string_view password,
	const Selection & selected, std::string_view mailbox = { })
{
	const std::span<const Summary> row (&selected.row, 1);
	const auto generation = ImapGeneration (channel.Generation (), mailbox);
	CheckImapSelection (name, generation, selected.generation, selected.uidValidity, row);
	// Zero is a valid empty-message size.
	Require (selected.row.size <= MaxMessage, Reason::TooLarge);
	imap::Session<Channel> session (channel);
	const auto & list = session.Inspect (name, password, selected.uidValidity, mailbox);
	auto message = session.Retrieve (MatchImapSelection (list, row));
	(void)session.Finish ();
	return { selected.row.number, std::move (message) };
}

/// A direct read without a snapshot resolves the ordinal to a UID
/// within this session. Zero always requests the current newest UID.
template <class Channel>
std::pair<unsigned, Message> ReadImap (Channel & channel, std::string_view name, std::string_view password,
	unsigned number, std::string_view mailbox = { })
{
	Require (number <= MaxMessages, Reason::InvalidInput);
	imap::Session<Channel> session (channel);
	const auto & list = session.Inspect (name, password, 0, mailbox);
	if (list.messages.empty ())
	{
		(void)session.Finish ();
		return { };
	}
	if (!number) number = list.messages.back ().number;
	auto message = session.Retrieve (number - 1);
	(void)session.Finish ();
	return { number, std::move (message) };
}
}
