/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: explicit private draft copies for the desktop mail client.
 */

#pragma once

#include "AppWorkspace.h"
#include "StoreAttachments.h"
#include "../tui/TerminalText.h"
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>

namespace i2p::mail::workspace
{
/// A candidate owns the bytes reviewed in the terminal. The file
/// cannot authorize a send or supply a password, policy or path.
/// See docs/user-guide/mail/terminal.md for the version 1 format.
class SavedDraft final
{
	static constexpr std::string_view Header = "openi2pd-draft 1\n";
	std::string m_Account;
	const i2p::tui::terminal::text::EraseOnExit<char> m_ClearAccount { m_Account };
	Letter m_Draft { Outgoing { } };
	bool m_Restored = false;

	// Numbers contain one to six decimal digits and a colon.
	// Bound a field before copying any part of it.
	static size_t ReadNumber (std::string_view & data, size_t limit)
	{
		const auto end = data.substr (0, 7).find (':');
		Require (end != data.npos && end && (end == 1 || data.front () != '0'), Reason::InvalidInput);
		const auto value = ParseUnsigned (data.substr (0, end));
		Require (value.has_value (), Reason::InvalidInput);
		Require (*value <= limit, Reason::TooLarge);
		data.remove_prefix (end + 1);
		return *value;
	}

	static std::string_view ReadField (std::string_view & data, size_t limit)
	{
		const auto length = ReadNumber (data, limit);
		Require (length <= data.size (), Reason::InvalidInput);
		const auto field = data.substr (0, length);
		data.remove_prefix (length);
		return field;
	}

	// Match LineEditor::Reset, including unattached marks that
	// cannot start an editable field, and Display's U+2065 rule.
	static bool Visible (std::string_view value)
	{
		namespace text = i2p::tui::terminal::text;
		return text::IsPromptText (value) && value.find ("\u2065") == value.npos
			&& (value.empty () || text::DisplayUnit (value, 0).width != 0);
	}

	// Empty fields are allowed. Every nonempty field must be
	// editable and safe to show in full before restoration.
	static void Check (const Outgoing & content)
	{
		namespace text = i2p::tui::terminal::text;
		Require (content.subject.size () <= MaxSubject && content.body.size () <= MaxBody
				&& content.attachments.size () <= MaxEnclosures,
			Reason::TooLarge);
		Require (Visible (content.subject), Reason::InvalidInput);
		MailContent<detail::Submission> envelope ([] { return detail::Submission { }; });
		detail::AppendRecipients (envelope.value, content.to, { });
		detail::AppendRecipients (envelope.value, content.cc, { });
		Require (Visible (content.to) && Visible (content.cc), Reason::InvalidInput);
		std::string_view body (content.body);
		while (!body.empty ())
		{
			const auto end = body.find ('\n');
			Require (end != body.npos, Reason::InvalidInput);
			Require (end <= text::PromptBuffer::Limit, Reason::TooLarge);
			Require (Visible (body.substr (0, end)), Reason::InvalidInput);
			body.remove_prefix (end + 1);
		}
		size_t remaining = MaxOutgoingBytes;
		for (const auto & file : content.attachments)
		{
			Require (LocalName (file.filename), Reason::InvalidInput);
			Require (file.data.size () <= remaining, Reason::TooLarge);
			remaining -= file.data.size ();
		}
	}

public:
	static constexpr size_t MaxBytes = 160 * 1024;
	// Reserve before appending private content. Allow seven bytes
	// per length, including the count of attached files.
	static_assert (Header.size () + 64 + 2 * MaxRecipientField + MaxSubject + MaxBody
		+ MaxEnclosures * MaxFilename + MaxOutgoingBytes + 7 * (6 + 2 * MaxEnclosures) <= MaxBytes);
	static_assert (MaxBytes <= MaxMessage);

	/// Refuse the whole save instead of silently omitting a field
	/// or downgrading the user's protection requirement.
	static bool Eligible (const Letter & draft) noexcept
	{
		return !draft.uncertain && draft.protection == pgp::Mode::Plain && draft.content.bcc.empty ();
	}

	/// Borrow the frozen, reviewed draft until publication ends.
	/// A failure after publication never permits automatic retry.
	static bool Save (const PrivateDirectory & store, const std::string & name, std::string_view account,
		const Letter & draft, std::stop_token stop)
	{
		Require (Account (account) && Eligible (draft), Reason::InvalidInput);
		Require (!stop.stop_requested ());
		const auto & content = draft.content;
		Check (content);
		std::string data;
		const i2p::tui::terminal::text::EraseOnExit clear (data);
		data.reserve (MaxBytes);
		data.append (Header);
		const auto number = [&] (size_t value) { data.append (std::to_string (value)).push_back (':'); };
		const auto field = [&] (std::string_view value)
		{
			number (value.size ());
			data.append (value);
		};
		field (account);
		field (content.to);
		field (content.cc);
		field (content.subject);
		field (content.body);
		number (content.attachments.size ());
		for (const auto & file : content.attachments)
		{
			field (file.filename);
			field (file.data);
		}
		Require (data.size () <= MaxBytes, Reason::TooLarge);
		return PrivateFile::Publish (store, name, data, stop);
	}

	/// Reject other versions, accounts and trailing bytes. Validate
	/// the entire record before it can enter the user's workspace.
	SavedDraft (std::string_view account, std::string_view data)
	{
		Require (data.size () <= MaxBytes, Reason::TooLarge);
		Require (Account (account) && data.starts_with (Header), Reason::InvalidInput);
		data.remove_prefix (Header.size ());
		Require (ReadField (data, 64) == account, Reason::InvalidInput);
		m_Account = account;
		auto & content = m_Draft.content;
		content.to = ReadField (data, MaxRecipientField);
		content.cc = ReadField (data, MaxRecipientField);
		content.subject = ReadField (data, MaxSubject);
		content.body = ReadField (data, MaxBody);
		const auto count = ReadNumber (data, MaxEnclosures);
		content.attachments.reserve (count);
		size_t remaining = MaxOutgoingBytes;
		for (size_t i = 0; i < count; ++i)
		{
			auto & file = content.attachments.emplace_back ();
			file.filename = ReadField (data, MaxFilename);
			file.data = ReadField (data, remaining);
			remaining -= file.data.size ();
		}
		Require (data.empty (), Reason::InvalidInput);
		Check (content);
		// An older copy might have been sent after it was saved.
		m_Draft.uncertain = true;
	}

	/// Keep the candidate in one allocation across worker handoff
	/// and review. An abandoned candidate clears its letter.
	static std::unique_ptr<SavedDraft> Open (const PrivateDirectory & store, const std::string & name,
		std::string_view account, std::stop_token stop)
	{
		Require (Account (account), Reason::InvalidInput);
		MailContent<Enclosure> file ([&] { return PrivateFile::Read (store, name, MaxBytes, stop); });
		Require (!stop.stop_requested ());
		auto candidate = std::make_unique<SavedDraft> (account, file.value.data);
		Require (!stop.stop_requested ());
		return candidate;
	}

	const Outgoing & Preview () const noexcept { return m_Draft.content; }

	/// Called once after confirmation. A stale selection or full
	/// folder leaves all existing drafts untouched.
	size_t Restore (Maildrop & box)
	{
		Require (!m_Restored && box.account == m_Account, Reason::InvalidInput);
		Require (box.drafts.size () < MaxDrafts, Reason::TooLarge);
		box.drafts.push_back (std::move (m_Draft));
		m_Restored = true;
		return box.drafts.size () - 1;
	}
};
}
