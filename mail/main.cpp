/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 *
 * The UI owns all editable state. One modal operation at a time
 * borrows the terminal while a worker owns a fresh local tunnel
 * or performs one explicit local file operation.
 */

#include "AppWorker.h"
#include "AppWorkspace.h"
#include "ImapWorkspace.h"
#include "OpenPgpWorker.h"
#if defined(I2PD_HAVE_OPENPGP)
#include "PgpMime.h"
#endif
#include "StoreAttachments.h"
#include "StoreDrafts.h"
#include "Tunnel.h"
#include "UiScreen.h"
#include "../applications/ConsoleRuntime.h"
#include "I18N.h"
#include "Modern.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::workspace;
using i2p::i18n::tr;
using Clock = std::chrono::steady_clock;
using Route = i2p::app::ApplicationRoute;

struct Cancel { };
enum class Effect { Read, Submit, Publish };

std::string PairLabel (std::string_view name, std::string_view value)
{
	std::string result (name);
	if (!value.empty ()) result.append ("  ").append (value);
	return result;
}

std::string Counter (size_t position, size_t count)
{
	return std::to_string (count ? position + 1 : 0) + "/" + std::to_string (count);
}

std::string FileLabel (size_t index, std::string_view name, size_t bytes)
{
	return "#" + std::to_string (index + 1) + "  " + std::to_string (bytes) + " B  " + std::string (name);
}

std::string ContactLabel (const Contact & item)
{
	const auto address = item.account + "@mail.i2p";
	return item.name.empty () ? address : item.name + " <" + address + ">";
}

Screen Frame (std::string_view label)
{
	return Screen (label, tr ("Terminal too small"));
}

// The reason and the numeric SMTP status are closed vocabularies.
// Neither an exception message nor a server response is a label.
std::string Problem (const Failure & failure)
{
	std::string_view reason = tr ("Mail operation failed");
	switch (failure.reason)
	{
	case Reason::InvalidInput: reason = tr ("Invalid request"); break;
	case Reason::Authentication: reason = tr ("Mail authentication failed"); break;
	case Reason::Unsupported: reason = tr ("Unsupported mail service feature"); break;
	case Reason::Protection: reason = tr ("OpenPGP operation failed. Check the keys and policy."); break;
	case Reason::TooLarge: reason = tr ("Mail limit exceeded"); break;
	case Reason::Recipient: reason = tr ("Recipient refused. No message submitted."); break;
	case Reason::UnsafeReplyAll:
		reason = tr ("Reply all requires your address in To or Cc and an unambiguous local recipient list.");
		break;
	case Reason::Rejected: reason = tr ("Mail request refused"); break;
	case Reason::DeliveryUnknown: reason = tr ("No delivery confirmation. Check before retrying."); break;
	case Reason::Stale: reason = tr ("Mailbox changed. Refresh and select again."); break;
	case Reason::Protocol: break;
	}
	if (!failure.Temporary () && !failure.Permanent ()) return std::string (reason);
	return std::string (reason) + "\nSMTP " + std::to_string (failure.smtpCode) + "  "
		+ std::string (failure.Temporary () ? tr ("Temporary refusal") : tr ("Permanent refusal"));
}

class Console
{
	Options m_Options;
	i2p::app::Endpoint m_Endpoint;
	const PrivateDirectory m_Drafts, m_Files;
	const std::optional<PrivateDirectory::Identity> m_KeyHome;
	Accounts m_Accounts;
	size_t m_Current = 0;
#if defined(I2PD_HAVE_OPENPGP)
	std::unique_ptr<pgp::ProviderWorker> m_Keys;
#endif

	bool ProtectionEnabled () const noexcept
	{
#if defined(I2PD_HAVE_OPENPGP)
		return m_Keys != nullptr;
#else
		return false;
#endif
	}

	std::string_view RouteHint () const
	{
		return m_Options.Incoming () == Service::IMAP
			? tr ("Read-only IMAP on 7661. Send via Postman SMTP on 7659.")
			: tr ("Use only trusted local mail tunnels on ports 7660 and 7659.");
	}

	// Closing a field is distinct from submitting an empty value.
	// Only the latter may request the newest message.
	std::string Input (std::string_view label, size_t limit, std::string_view initial = { },
		std::string_view context = { }) const
	{
		Editor editor;
		Require (editor.Reset (m_Options.profile, initial, true, limit), Reason::InvalidInput);
		auto deadline = Clock::time_point::max ();
		for (;;)
		{
			const auto frame = Frame (label);
			if (frame.Ready ())
			{
				frame.Line (1, context);
				const auto mode = PairLabel (editor.Mode (), editor.Prefix ());
				frame.Footer (editor.Rejected () ? tr ("Input rejected. Delete clears the field. C-g cancels.") : mode,
					tr ("Enter saves · C-g cancels"));
				frame.Input (3, editor);
			}
			const int key = frame.Read (editor.Pending () ? 100 : -1,
				m_Options.profile == Profile::Emacs && editor.Pending ());
			Editor::Result result;
			if (editor.Pending () && Clock::now () >= deadline)
			{
				result = editor.ExpirePrefix ();
				if (result == Editor::Result::Cancel) throw Cancel { };
				if (key != term::KEY_NONE && key != term::KEY_RESIZE)
					(void)editor.Handle (term::KEY_PASTE_REJECTED);
				continue;
			}
			if (key == term::KEY_PASTE)
				result = editor.Paste (term::TakePaste ());
			else
				result = editor.Handle (key);
			if (result == Editor::Result::Cancel) throw Cancel { };
			if (result == Editor::Result::Submit) return std::string (editor.Text ());
			if (editor.Pending () && key != term::KEY_NONE && key != term::KEY_RESIZE)
				deadline = Clock::now () + std::chrono::seconds (1);
		}
	}

	// All rows of a confirmation, including the target, must be
	// rendered in order. Never accept a paste as the answer. A resize
	// invalidates the entire review even on the last page.
	void Confirm (std::string_view question, std::string_view data) const
	{
		std::string document;
		const text::EraseOnExit clear (document);
		document.reserve (question.size () + 2 + data.size ());
		document.append (question).append ("\n\n").append (data);
		Review review;
		Editor answer;
		answer.Reset (m_Options.profile, { }, true, 8);
		for (;;)
		{
			const auto frame = Frame (tr ("Confirm"));
			const auto page = frame.Page () ? frame.Page () - 1 : 0;
			if (review.Resize (frame.height, frame.width) && !answer.Rejected ())
				answer.Reset (m_Options.profile, { }, true, 8);
			const auto lines = Wrap (document, std::max (2, frame.width - 1));
			const bool last = review.Last (lines.size (), page);
			for (size_t i = 0; i < page && review.top + i < lines.size (); ++i)
				frame.Line (1 + static_cast<int> (i), lines[review.top + i]);
			frame.Footer (last ? tr ("Confirm? [y/N]") : tr ("Enter for next page"),
				answer.Rejected () ? tr ("Clear the field or cancel") : tr ("Enter · Esc"));
			if (last) frame.Input (frame.height - 3, answer);
			const int key = frame.Read (review.PollTimeout ());
			if (CancelKey (key)) throw Cancel { };
			if (key == term::KEY_RESIZE)
			{
				review = { };
				if (!answer.Rejected ()) answer.Reset (m_Options.profile, { }, true, 8);
				continue;
			}
			if (key == term::KEY_PASTE_REJECTED || key == term::KEY_PASTE)
			{
				(void)answer.Handle (term::KEY_PASTE_REJECTED);
				continue;
			}
			if (review.Drain (key)) continue;
			if (answer.Rejected ())
			{
				(void)answer.Handle (key);
				continue;
			}
			if (!last)
			{
				if (Enter (key) || key == term::KEY_NPAGE) review.Advance (lines.size (), page);
				if (key == term::KEY_PPAGE) review.Back (page);
				continue;
			}
			if (key == term::KEY_PPAGE && review.top)
			{
				review.Back (page);
				answer.Reset (m_Options.profile, { }, true, 8);
				continue;
			}
			const auto result = answer.Handle (key);
			if (result == Editor::Result::Cancel) throw Cancel { };
			if (result == Editor::Result::Submit)
			{
				if (!Affirmative (answer.Text ())) throw Cancel { };
				return;
			}
		}
	}

	// A full account and route may span multiple rows. Do not collect
	// a password when that context cannot fit. Never echo its length.
	std::unique_ptr<Secret> Password (const std::string & account, const Route & route, Service service) const
	{
		const bool imap = service == Service::IMAP;
		const auto label = imap ? tr ("IMAP password (hidden)") :
			service == Service::SMTP ? tr ("SMTP password (hidden)") : tr ("Mail password (hidden)");
		auto context = account + (imap ? "\n" : "@mail.i2p\n") + "127.0.0.1:" + std::to_string (route.local)
			+ " -> " + route.destination + ":" + std::to_string (route.remote) + "\n"
			+ std::string (m_Endpoint.external ? tr ("External I2P tunnel. Verify the listener yourself.")
				: tr ("Native route check required"));
		if (imap) context.append ("\n").append (tr ("Use only the password for this IMAP server. No TLS."));
		if (imap && !m_Options.imapFolder.empty ()) context.append ("\n").append (m_Options.imapFolder);
		auto secret = std::make_unique<Secret> ();
		PasswordField field (*secret);
		auto end = Clock::now () + std::chrono::minutes (2);
		for (;;)
		{
			const auto frame = Frame (label);
			const auto lines = Wrap (context, std::max (2, frame.width - 1));
			const bool fits = frame.Page () >= lines.size ();
			if (fits)
				for (size_t i = 0; i < lines.size (); ++i)
					frame.Line (1 + static_cast<int> (i), lines[i]);
			else if (frame.Ready ()) frame.Line (1, tr ("Terminal too small"));
			frame.Footer (field.Rejected () ? tr ("Input rejected. Delete clears the field. C-g cancels.") : label,
				tr ("Enter · Esc"));
			int key = frame.Read (field.PollTimeout (fits));
			if (CancelKey (key)) throw Cancel { };
			if (Clock::now () >= end)
			{
				// Keep late typing out of the parent menu.
				key = term::KEY_PASTE_REJECTED;
				end = Clock::now () + std::chrono::minutes (2);
			}
			const auto result = field.Handle (key, key == term::KEY_PASTE ? term::TakePaste () : std::string_view { }, fits);
			if (result == Editor::Result::Submit) return secret;
		}
	}

	// A bounded worker runs independently of the console. The modal
	// wait prevents edits or account switches until it has joined.
	template <class Result, class Operation>
	Result Wait (Operation operation, Effect effect = Effect::Read) const
	{
		Worker<Result> worker (std::move (operation),
			effect == Effect::Submit ? Reason::DeliveryUnknown : Reason::Protocol);
		bool stopping = false;
		while (!worker.Ready ())
		{
			const auto frame = Frame (tr ("I2P mail"));
			if (frame.Ready ())
				frame.Line (2, stopping ? tr ("Stopping") : tr ("Working · Esc cancels"));
			const int key = frame.Read (100);
			if (CancelKey (key) || key == 'q')
			{
				stopping = true;
				worker.Cancel ();
			}
		}
		try
		{
			auto result = worker.Take ();
			if (stopping && effect == Effect::Read) throw Cancel { };
			return result;
		}
		catch (const Failure & failure)
		{
			if (stopping && effect != Effect::Publish && failure.reason == Reason::Protocol) throw Cancel { };
			throw;
		}
	}

	template <class Result, class Operation>
	Result Transaction (Service service, const std::string & account, Operation operation) const
	{
		const bool smtp = service == Service::SMTP;
		const auto route = m_Options.Route (service);
		Require (service != Service::IMAP || !m_Endpoint.external, Reason::InvalidInput);
		auto password = Password (account, route, service);
		return Wait<Result> ([endpoint = m_Endpoint, route, account, secret = std::move (password),
								job = std::move (operation)] (std::stop_token stop) mutable
			{
				Tunnel channel (endpoint, route, stop);
				Require (!stop.stop_requested ());
				return job (channel, account, secret->View ());
			},
			smtp ? Effect::Submit : Effect::Read);
	}

	// Page and search one owned, display-safe projection. Raw bytes
	// from an attachment never enter the text viewer.
	enum class Reading { Text, Message, Envelope, Protected };
	int View (std::string_view title, std::string_view document, Reading mode = Reading::Text) const
	{
		std::vector<std::string_view> lines;
		int width = 0;
		size_t top = 0;
		std::string needle;
		const text::EraseOnExit clearNeedle (needle);
		bool missing = false;
		for (;;)
		{
			const auto frame = Frame (title);
			const size_t page = frame.Page ();
			if (width != frame.width && frame.Ready ())
			{
				width = frame.width;
				lines = Wrap (document, width - 1);
				top = std::min (top, lines.empty () ? 0 : lines.size () - 1);
			}
			for (size_t i = 0; i < page && top + i < lines.size (); ++i)
				frame.Line (1 + static_cast<int> (i), lines[top + i]);
			const auto status = missing ? std::string (tr ("No matching rows"))
				: PairLabel (Counter (top, lines.size ()), tr ("Mail · Up/Down scroll · q close"));
			const bool message = mode == Reading::Message || mode == Reading::Envelope;
			const bool canOpen = mode == Reading::Envelope && ProtectionEnabled ();
			frame.Footer (status, canOpen ? tr ("p open OpenPGP · x save file · / search · ? help")
				: mode == Reading::Protected ? tr ("x save file · / search · ? help · q close")
				: message ? tr ("r reply · R reply all · f forward · x save file · / search · ? help")
				: tr ("/ search · ? help · q close"));
			const int key = frame.Read ();
			if (CancelKey (key) || key == 'q' || Enter (key)) return 0;
			if (Navigate (m_Options.profile, key, top, lines.size (), page)) continue;
			if (message && (key == 'r' || key == 'R' || key == 'f')) return key;
			if ((canOpen && key == 'p') || (mode != Reading::Text && key == 'x')) return key;
			if (key == '?' || key == term::KEY_F1) { Help (); continue; }
			if (key == '/' || (key == 'n' && !needle.empty ()))
			{
				try
				{
					if (key == '/')
					{
						auto query = Input (tr ("Search"), 128);
						const text::EraseOnExit clearQuery (query);
						OPENSSL_cleanse (needle.data (), needle.size ());
						needle = detail::Lower (query);
					}
				}
				catch (const Cancel &) { continue; }
				missing = !needle.empty ();
				if (missing && !lines.empty ())
				{
					const auto start = top + (key == 'n' ? 1 : 0);
					auto haystack = detail::Lower (document);
					const text::EraseOnExit clearSearch (haystack);
					const auto offset = static_cast<size_t> (lines[start % lines.size ()].data () - document.data ());
					auto pos = haystack.find (needle, offset);
					if (pos == haystack.npos) pos = haystack.find (needle);
					if (pos == haystack.npos) continue;
					top = 0;
					while (top + 1 < lines.size () && lines[top + 1].data () <= document.data () + pos) ++top;
					missing = false;
				}
			}
		}
	}

	void Notice (std::string_view text) const { (void)View (tr ("I2P mail"), text); }

	template <class Action> void Attempt (Action action) const
	{
		try { action (); }
		catch (const Cancel &) { }
		catch (const Failure & failure) { Notice (Problem (failure)); }
	}

	// Return only an action from a completed frame. A selected row
	// always carries a text marker, even in a colorless terminal.
	template <class Row>
	int Menu (std::string_view title, std::string_view keys, size_t count, size_t & cursor, Row row,
		std::string_view status = { }, std::string_view empty = { }) const
	{
		cursor = count ? std::min (cursor, count - 1) : 0;
		for (;;)
		{
			const auto frame = Frame (title);
			const auto page = frame.Page ();
			const size_t start = page ? cursor / page * page : 0;
			if (!count && frame.Ready ())
			{
				const auto lines = Wrap (empty.empty () ? tr ("No matching rows") : empty, frame.width - 1);
				for (size_t i = 0; i < page && i < lines.size (); ++i)
					frame.Line (1 + static_cast<int> (i), lines[i]);
			}
			for (size_t i = 0; i < page && start + i < count; ++i)
			{
				const bool active = start + i == cursor;
				frame.Line (1 + static_cast<int> (i), (active ? "> " : "  ") + row (start + i),
					active ? term::ATTR_REVERSE : term::ATTR_NORMAL);
			}
			frame.Footer (PairLabel (Counter (cursor, count), status), keys);
			const int key = frame.Read ();
			if (CancelKey (key) || key == 'q') return 'q';
			if (key == term::KEY_RESIZE || key == term::KEY_PASTE || key == term::KEY_PASTE_REJECTED) continue;
			if (Navigate (m_Options.profile, key, cursor, count, page)) continue;
			if (key == '?' || key == term::KEY_F1)
			{
				Help ();
				continue;
			}
			return Enter (key) ? term::KEY_ENTER : key;
		}
	}

	static std::string_view KeyActions ()
	{
#if defined(I2PD_HAVE_GPGME_IMPORT)
		return tr ("Enter details · / account · e export · i import · q close");
#else
		return tr ("Enter details · / account · e export · q close");
#endif
	}

	std::string_view Retention () const
	{
		return m_Options.drafts.empty () ? tr ("Mail stays in memory until you quit.")
			: tr ("Saved copies remain on disk when you quit or forget an account.");
	}

	void Help () const
	{
		auto document = std::string ("openi2pd Mail\n")
			+ std::string (tr ("I2P mail · r read · w write · q quit")) + "\n"
			+ std::string (tr ("a account · c contacts · x forget · e recovery · l refresh · m sizes only")) + "\n"
			+ std::string (tr ("Enter inbox · d drafts · s sent · ? help")) + "\n\n"
			+ std::string (tr ("Enter open · h headers · / filter · l refresh · r number")) + "\n"
			+ std::string (tr ("r reply · R reply all · f forward · x save file · / search")) + "\n\n"
			+ std::string (tr ("Enter edit · a attach · c contact · x remove file · s send")) + "\n"
			+ std::string (tr ("v preview · q keep draft · D discard")) + "\n"
			+ std::string (tr ("Enter edit · i insert · a append · x remove")) + "\n\n"
			+ std::string (tr ("Contacts and search: c inserts a saved account; filters accept several words.")) + "\n"
			+ std::string (tr ("e checks .openi2pd-mail.part staging files (removes them on Unix).")) + "\n"
			+ std::string (Retention ()) + "\n"
			+ std::string (RouteHint ());
		if (!m_Options.drafts.empty ())
		{
			document.append ("\n\n").append (tr ("Drafts")).append ("\n")
				.append (tr ("b save draft to disk · o open saved draft")).append ("\n")
				.append (tr ("Only plain drafts without Bcc or uncertain delivery can be saved."));
		}
		if (ProtectionEnabled ())
		{
			document.append ("\n\n").append (tr ("p OpenPGP keys on accounts, protection in drafts, open in messages"));
			document.append ("\n").append (KeyActions ());
			document.append ("\n").append (tr ("Headers stay public. Encrypted messages leave no Sent copy."));
		}
		(void)View (tr ("Help"), document);
	}

	void CheckFiles () const
	{
		if (!m_Options.directory.empty ()) return;
		Notice (tr ("File exchange requires --attachments DIR"));
		throw Cancel { };
	}

	// A public-key candidate may contain private or malformed
	// material. Install its cleanup owner before the worker reads.
	std::unique_ptr<MailContent<Enclosure>> ReadFile (const std::string & name, size_t room) const
	{
		return Wait<std::unique_ptr<MailContent<Enclosure>>> (
			[&store = m_Files, name, room] (std::stop_token stop)
			{
				return std::make_unique<MailContent<Enclosure>> (
					[&] { return AttachmentStore::Import (store, name, room, stop); });
			});
	}

	void Attach (Outgoing & draft) const
	{
		CheckFiles ();
		const auto room = AttachmentRoom (draft);
		const auto name = Input (tr ("Local filename"), MaxFilename);
		Require (LocalName (name), Reason::InvalidInput);
		Confirm (tr ("Attach this private file?"), m_Options.directory + "/" + name);
		try
		{
			auto file = ReadFile (name, room);
			draft.attachments.push_back (std::move (file->value));
		}
		catch (const Failure & failure)
		{
			if (failure.reason == Reason::TooLarge) throw;
			Notice (tr ("Cannot read this private file"));
		}
	}

	void Export (const std::vector<Attachment> & files) const
	{
		CheckFiles ();
		if (files.empty ()) return Notice (tr ("No attachments"));
		size_t selected = 0;
		for (;;)
		{
			const auto key = Menu (tr ("Attachments"), tr ("Enter save · q close"), files.size (), selected,
				[&] (size_t i) { return FileLabel (i, files[i].filename, files[i].size); });
			if (key == 'q') return;
			if (key != term::KEY_ENTER) continue;
			const auto & item = files[selected];
			const auto name = Input (tr ("New local filename"), MaxFilename);
			Require (LocalName (name), Reason::InvalidInput);
			Confirm (tr ("Save untrusted data to a new file?"),
				FileLabel (selected, item.filename, item.size) + "\n\n" + m_Options.directory + "/" + name);
			try
			{
				// The modal wait joins before the viewer can release
				// an attachment. Avoid copying decrypted bytes.
				(void)Wait<bool> ([&store = m_Files, name, data = std::string_view (item.data)] (std::stop_token stop)
					{ return AttachmentStore::Export (store, name, data, stop); }, Effect::Publish);
				Notice (tr ("Attachment saved"));
			}
			catch (const Failure &)
			{
				Notice (tr ("Save unconfirmed. Check the directory."));
			}
			return;
		}
	}

#if defined(I2PD_HAVE_OPENPGP)
	// The modal wait owns the proxy until the operation returns. Its
	// lifetime never overlaps an SMTP connection or password prompt.
	template <class Result, class Operation>
	Result WithKeys (const std::string & account, Operation operation, Effect effect = Effect::Read) const
	{
		Require (ProtectionEnabled (), Reason::Protection);
		return Wait<Result> ([this, account, job = std::move (operation)] (std::stop_token stop)
			{
				Require (m_KeyHome && PrivateDirectory::CheckRoots (m_Drafts, m_Files, m_Options.openpgp, stop)
					== m_KeyHome, Reason::Protection);
				auto provider = m_Keys->For (account, stop);
				Require (provider != nullptr, Reason::Protection);
				return job (*provider);
			}, effect);
	}

	static std::string KeyLabel (const pgp::Key & key, bool mailbox)
	{
		std::string details = key.fingerprint;
		if (key.revoked) details.append ("  ").append (tr ("Revoked key"));
		if (key.expired) details.append ("  ").append (tr ("Expired key"));
		if (key.disabled || key.invalid) details.append ("  ").append (tr ("Unavailable key"));
		if (mailbox)
		{
			details.append ("  ").append (key.trusted ? tr ("Trusted address") : tr ("Untrusted address"));
			if (key.Usable (true)) details.append ("  ").append (tr ("Sign mail"));
			if (key.Usable (false)) details.append ("  ").append (tr ("Encrypt mail"));
		}
		return details;
	}

	void PublicKeys (const std::string & account) const
	{
		std::string filter = account;
		size_t selected = 0;
		for (;;)
		{
			const auto keys = WithKeys<std::vector<pgp::Key>> (account,
				[&] (pgp::Provider & provider) { return provider.Keys (filter); });
			const auto title = PairLabel ("OpenPGP", account + "@mail.i2p");
			const auto label = filter.empty () ? std::string (tr ("All public keys"))
				: PairLabel (tr ("Search"), filter + "@mail.i2p");
			for (;;)
			{
				const auto action = Menu (title, KeyActions (), keys.size (), selected,
					[&] (size_t i) { return KeyLabel (keys[i], !filter.empty ()); },
					label, tr ("No matching rows"));
				if (action == 'q') return;
				if (action == '/')
				{
					auto value = Input (tr ("Account without @mail.i2p"), 64, filter, tr ("Empty shows all public keys"));
					Require (value.empty () || Account (value), Reason::InvalidInput);
					filter = std::move (value);
					selected = 0;
					break;
				}
#if defined(I2PD_HAVE_GPGME_IMPORT)
				if (action == 'i')
				{
					CheckFiles ();
					const auto name = Input (tr ("Local filename"), MaxFilename);
					Require (LocalName (name), Reason::InvalidInput);
					Confirm (tr ("Inspect this public key?"), m_Options.directory + "/" + name);
					auto file = ReadFile (name, pgp::MaxKeyBytes);
					Require (pgp::PublicArmor (file->value.data), Reason::Protection);
					const auto key = WithKeys<pgp::Key> (account,
						[&] (pgp::Provider & provider) { return provider.Inspect (file->value.data); });
					Confirm (tr ("Compare the fingerprint. Import without granting trust?"),
						title + "\n" + KeyLabel (key, false));
					(void)WithKeys<bool> (account, [&] (pgp::Provider & provider)
						{
							provider.Import (file->value.data, key.fingerprint);
							return true;
						}, Effect::Publish);
					file.reset ();
					Notice (tr ("Public key imported"));
					filter.clear ();
					selected = 0;
					break;
				}
#endif
				if (keys.empty ()) continue;
				const auto & item = keys[selected];
				if (action == term::KEY_ENTER) Notice (title + "\n" + label + "\n" + KeyLabel (item, !filter.empty ()));
				if (action != 'e') continue;
				CheckFiles ();
				const auto name = Input (tr ("New local filename"), MaxFilename);
				Require (LocalName (name), Reason::InvalidInput);
				Confirm (tr ("Export this public key and its identities?"),
					title + "\n" + item.fingerprint + "\n" + m_Options.directory + "/" + name);
				auto armor = WithKeys<std::string> (account,
					[&] (pgp::Provider & provider) { return provider.Export (item.fingerprint); });
				Require (pgp::PublicArmor (armor), Reason::Protection);
				try
				{
					(void)Wait<bool> ([&store = m_Files, name, armor = std::move (armor)] (std::stop_token stop)
						{ return AttachmentStore::Export (store, name, armor, stop); }, Effect::Publish);
					Notice (tr ("Public key exported"));
				}
				catch (const Failure &) { Notice (tr ("Save unconfirmed. Check the directory.")); }
			}
		}
	}

	void ReadProtected (const std::string & account, const std::string & envelope) const
	{
		auto opened = WithKeys<std::unique_ptr<MailContent<pgp::Opened>>> (account,
			[&] (pgp::Provider & provider)
			{
				return std::make_unique<MailContent<pgp::Opened>> ([&] { return pgp::Open (provider, envelope); });
			});
		auto parsed = Message::Parse (opened->value.entity, Message::Context::ProtectedEntity);
		Require (parsed.has_value (), Reason::Protection);
		const auto clear = i2p::modern::ScopeExit ([&] { parsed->ClearContent (); });
		const auto signature = std::move (opened->value.signature);
		opened.reset ();
		const auto status = signature.fingerprint.empty () ? tr ("Decrypted · unsigned")
			: signature.trusted ? tr ("Valid signature · trusted key") : tr ("Valid signature · untrusted key");
		std::string document (status);
		const text::EraseOnExit clearDocument (document);
		if (!signature.fingerprint.empty ())
			document.append ("\n").append (signature.fingerprint);
		document.append ("\n").append (tr ("The sender and subject are outside the protected content."));
		if (parsed->htmlProjection) document.append ("\n").append (tr ("Text extracted from HTML"));
		for (size_t i = 0; i < parsed->attachments.size (); ++i)
		{
			const auto & file = parsed->attachments[i];
			document.append ("\n").append (FileLabel (i, file.filename, file.size));
		}
		document.append ("\n\n").append (parsed->body);
		while (View (status, document, Reading::Protected) == 'x')
			Attempt ([&]
			{
				if (!parsed->attachments.empty ())
					Confirm (tr ("Save a readable copy outside OpenPGP?"), status);
				Export (parsed->attachments);
			});
	}
#endif

	void Show (Maildrop & box, const std::pair<unsigned, Message> & result) const
	{
		if (!result.first) return Notice (tr ("Empty mailbox"));
		const auto & message = result.second;
		const auto & h = message.headers;
		std::string document;
		const text::EraseOnExit clearDocument (document);
		if (!message.protectedMime.empty ())
			document = std::string (tr ("OpenPGP envelope · unverified preview")) + "\n\n";
		document += PairLabel (tr ("From"), h.from) + "\n" + PairLabel (tr ("To"), h.to)
			+ "\n" + PairLabel ("Cc", h.cc) + "\n" + PairLabel ("Reply-To", h.replyTo)
			+ "\n" + PairLabel (tr ("Date"), h.date) + "\n" + PairLabel (tr ("Subject"), h.subject);
		if (message.htmlProjection) document += "\n" + std::string (tr ("Text extracted from HTML"));
		if (!message.attachments.empty ())
		{
			document += "\n\n" + std::string (tr ("Attachments"));
			for (size_t i = 0; i < message.attachments.size (); ++i)
			{
				const auto & file = message.attachments[i];
				document += "\n" + FileLabel (i, file.filename, file.size) + "  " + file.contentType;
			}
		}
		document.append ("\n\n").append (message.body);
		for (;;)
		{
			const int key = View (box.account + "  #" + std::to_string (result.first), document,
				message.protectedMime.empty () ? Reading::Message : Reading::Envelope);
			if (!key) return;
			Attempt ([&]
			{
				if (key == 'x') return Export (message.attachments);
#if defined(I2PD_HAVE_OPENPGP)
				if (key == 'p') return ReadProtected (box.account, message.protectedMime);
#endif
				const auto mode = key == 'R' ? Response::ReplyAll : key == 'f' ? Response::Forward : Response::Reply;
				auto content = Respond (message, mode, box.account);
				content.to = Input (tr ("Check the unverified recipient"), MaxRecipientField, content.to);
				if (mode == Response::ReplyAll && !content.cc.empty ())
					content.cc = Input ("Cc", MaxRecipientField, content.cc, tr ("Check the unverified recipient"));
				const auto index = box.Create (std::move (content));
				Compose (box, index);
			});
		}
	}

	// Both routes can return a signed preview. Keep its cleanup
	// owner through the modal wait and every nested viewer.
	template <class Reader> void Receive (Maildrop & box, Service service, Reader reader) const
	{
		using Received = MailContent<std::pair<unsigned, Message>>;
		auto received = Transaction<std::unique_ptr<Received>> (service, box.account,
			[read = std::move (reader)] (Tunnel & channel, std::string_view account, std::string_view password)
			{
				return std::make_unique<Received> ([&] { return read (channel, account, password); });
			});
		Show (box, received->value);
	}

	void OpenSelected (Maildrop & box, size_t index) const
	{
		Require (box.inbox.has_value (), Reason::Stale);
		const auto service = m_Options.Incoming ();
		try
		{
			Receive (box, service,
				[service, folder = m_Options.imapFolder, selected = box.inbox->Select (index)]
				(Tunnel & channel, std::string_view account, std::string_view password)
				{
					if (service == Service::IMAP)
						return OpenImap (channel, account, password, selected, folder);
					return Open (channel, account, password, selected);
				});
		}
		catch (const Failure & failure)
		{
			if (failure.reason == Reason::Stale) box.inbox.reset ();
			throw;
		}
	}

	void ByNumber (Maildrop & box) const
	{
		const auto number = Number (Input (tr ("Message number (empty for newest)"), 10, { }, box.account));
		const auto service = m_Options.Incoming ();
		if (const auto index = box.NumberedIndex (number, service)) return OpenSelected (box, *index);
		Receive (box, service,
			[service, number, folder = m_Options.imapFolder]
			(Tunnel & channel, std::string_view account, std::string_view password)
			{
				if (service == Service::IMAP)
					return ReadImap (channel, account, password, number, folder);
				return Read (channel, account, password, number);
			});
	}

	void Refresh (Maildrop & box, bool headers) const
	{
		const auto service = m_Options.Incoming ();
		box.inbox = Transaction<Inbox> (service, box.account,
			[service, headers, folder = m_Options.imapFolder, previous = box.inbox]
			(Tunnel & channel, std::string_view account, std::string_view password)
			{
				const auto * snapshot = previous ? &*previous : nullptr;
				if (service == Service::IMAP)
					return ScanImap (channel, account, password, headers, snapshot, folder);
				return Scan (channel, account, password, headers, snapshot);
			});
	}

	void Browse (Maildrop & box) const
	{
		if (!box.inbox) Refresh (box, true);
		size_t cursor = 0;
		std::string filter;
		for (;;)
		{
			if (!box.inbox || box.inbox->list.messages.empty ()) return Notice (tr ("Empty mailbox"));
			const auto & inbox = *box.inbox;
			const auto rows = inbox.Filter (filter);
			const auto folder = m_Options.Incoming () == Service::IMAP && !m_Options.imapFolder.empty ()
				? std::string_view (m_Options.imapFolder) : std::string_view (tr ("Inbox"));
			const auto key = Menu (PairLabel (folder, box.account),
				tr ("Enter open · h headers · / filter · l refresh · r number"), rows.size (), cursor,
				[&] (size_t i)
				{
					const auto & item = inbox.list.messages[rows[i]];
					const auto text = item.hasHeaders ? PairLabel (item.headers.from, item.headers.subject) : "-";
					return FileLabel (item.number - 1, text, item.size);
				}, inbox.Stable () ? std::string_view (filter) : tr ("No UIDL. Read by number."));
			if (key == 'q') return;
			Attempt ([&]
			{
				if (key == 'r') return ByNumber (box);
				if (key == 'l' || key == 'm')
				{
					Refresh (box, key == 'l');
					cursor = 0;
					return;
				}
				if (key == '/')
				{
					filter = Input (tr ("Filter"), 128, filter);
					cursor = 0;
					return;
				}
				if ((key != term::KEY_ENTER && key != 'h') || rows.empty ()) return;
				if (!inbox.Stable ()) return Notice (tr ("No UIDL. Read by number."));
				const auto index = rows[cursor];
				if (key != 'h') return OpenSelected (box, index);
				const auto service = m_Options.Incoming ();
				try
				{
					auto page = Transaction<Inbox> (service, box.account,
						[service, folder = m_Options.imapFolder,
							selected = inbox.SelectHeaders (index)] (Tunnel & channel,
							std::string_view account, std::string_view password)
						{
							if (service == Service::IMAP)
								return LoadImapPage (channel, account, password, selected, folder);
							return LoadPage (channel, account, password, selected);
						});
					// Either end of the inventory can change on refresh.
					const auto & items = page.list.messages;
					const auto current = std::ranges::find (items, inbox.list.messages[index].uid, &Summary::uid);
					Require (current != items.end (), Reason::Stale);
					cursor = static_cast<size_t> (items.end () - current - 1);
					filter.clear ();
					box.inbox = std::move (page);
				}
				catch (const Failure & failure)
				{
					if (failure.reason == Reason::Stale) box.inbox.reset ();
					throw;
				}
			});
			if (!box.inbox) return;
		}
	}

	void InsertLines (std::string & body, size_t offset) const
	{
		for (;;)
		{
			const auto line = Input (tr ("Message · single dot ends input · Esc cancels"),
				text::PromptBuffer::Limit, { }, std::to_string (MaxBody - body.size ()) + " B");
			if (line == ".") return;
			EditLine (body, offset, false, line);
			offset += line.size () + 1;
		}
	}

	void Body (std::string & body) const
	{
		if (body.empty ()) return InsertLines (body, 0);
		size_t cursor = 0;
		for (;;)
		{
			std::vector<size_t> rows;
			for (size_t pos = 0; pos < body.size ();)
			{
				rows.push_back (pos);
				const auto end = body.find ('\n', pos);
				Require (end != body.npos);
				pos = end + 1;
			}
			const auto line = [&] (size_t i)
			{ return body.substr (rows[i], body.find ('\n', rows[i]) - rows[i]); };
			const auto key = Menu (tr ("Message body"), tr ("Enter edit · i insert · a append · x remove"),
				rows.size (), cursor, line, std::to_string (body.size ()) + " / " + std::to_string (MaxBody) + " B");
			if (key == 'q') return;
			Attempt ([&]
			{
				if (key == 'a' || (rows.empty () && (key == 'i' || key == term::KEY_ENTER)))
					return InsertLines (body, body.size ());
				if (rows.empty ()) return;
				const auto start = rows[cursor];
				if (key == 'i') return InsertLines (body, start);
				if (key == 'x')
				{
					Confirm (tr ("Remove this line?"), line (cursor));
					body.erase (start, body.find ('\n', start) + 1 - start);
				}
				if (key == term::KEY_ENTER)
				{
					const auto replacement = Input (tr ("Message body"), text::PromptBuffer::Limit, line (cursor));
					EditLine (body, start, true, replacement);
				}
			});
		}
	}

	// Review incomplete drafts as entered. A submission instead
	// shows every validated envelope address on a separate line.
	static void AppendReview (std::string & result, const std::string & sender, const Outgoing & content,
		bool envelope = false)
	{
		result += PairLabel (tr ("From"), sender + "@mail.i2p");
		const auto recipients = [&] (std::string_view label, std::string_view field)
		{
			if (!envelope && !field.empty ())
			{
				result += "\n" + PairLabel (label, field);
				return;
			}
			while (!field.empty ())
			{
				const auto end = field.find (',');
				const auto recipient = detail::Trim (field.substr (0, end));
				result += "\n" + PairLabel (label, recipient);
				if (recipient.find ('@') == recipient.npos) result += "@mail.i2p";
				if (end == field.npos) break;
				field.remove_prefix (end + 1);
			}
		};
		recipients (tr ("To"), content.to);
		recipients ("Cc", content.cc);
		recipients ("Bcc", content.bcc);
		for (size_t i = 0; i < content.attachments.size (); ++i)
		{
			const auto & item = content.attachments[i];
			result += "\n" + FileLabel (i, item.filename, item.data.size ());
		}
		result.append ("\n\n").append (PairLabel (tr ("Subject"), content.subject)).append ("\n\n").append (content.body);
	}

	enum class DraftReview { Preview, Discard, Unlock };
	void ReviewLetter (std::string_view title, const std::string & account, const Outgoing & content,
		DraftReview mode) const
	{
		std::string document;
		const text::EraseOnExit clear (document);
		if (mode == DraftReview::Discard && !m_Options.drafts.empty ()) document.append (Retention ()).append ("\n\n");
		AppendReview (document, account, content, mode == DraftReview::Unlock);
		if (mode == DraftReview::Preview) (void)View (title, document);
		else Confirm (title, document);
	}

	void SaveDraft (const Maildrop & box, size_t index) const
	{
		const auto & draft = box.drafts.at (index);
		if (!SavedDraft::Eligible (draft))
			return Notice (tr ("Only plain drafts without Bcc or uncertain delivery can be saved."));
		const auto name = Input (tr ("New local filename"), MaxFilename);
		Require (LocalName (name), Reason::InvalidInput);
		std::string review;
		const text::EraseOnExit clear (review);
		review.reserve (SavedDraft::MaxBytes);
		review.append (m_Options.drafts).append ("/").append (name).append ("\n\n");
		AppendReview (review, box.account, draft.content);
		Confirm (tr ("Save an unencrypted draft copy?"), review);
		try
		{
			// The modal wait joins before an edit or account change.
			(void)Wait<bool> ([&store = m_Drafts, name, account = box.account, &draft] (std::stop_token stop)
				{ return SavedDraft::Save (store, name, account, draft, stop); }, Effect::Publish);
		}
		catch (const Failure & failure)
		{
			if (failure.reason != Reason::Protocol) throw;
			return Notice (tr ("Save unconfirmed. Check the directory."));
		}
		Notice (tr ("Draft saved. This copy stays on disk until you remove it."));
	}

	size_t OpenDraft (Maildrop & box) const
	{
		Require (box.drafts.size () < MaxDrafts, Reason::TooLarge);
		const auto files = Wait<std::vector<std::string>> (
			[&store = m_Drafts] (std::stop_token stop) { return PrivateFile::List (store, stop); });
		if (files.empty ())
		{
			Notice (tr ("No saved drafts"));
			throw Cancel { };
		}
		size_t selected = 0;
		std::string name;
		for (;;)
		{
			const auto key = Menu (PairLabel (tr ("Saved drafts"), box.account),
				tr ("Enter open · q close"), files.size (), selected,
				[&] (size_t i) { return files[i]; });
			if (key == 'q') throw Cancel { };
			if (key == term::KEY_ENTER)
			{
				name = files[selected];
				break;
			}
		}
		const auto path = m_Options.drafts + "/" + name;
		Confirm (tr ("Read this saved draft?"), box.account + "@mail.i2p\n\n" + path);
		auto candidate = Wait<std::unique_ptr<SavedDraft>> (
			[&store = m_Drafts, name, account = box.account] (std::stop_token stop)
			{ return SavedDraft::Open (store, name, account, stop); });
		std::string review;
		const text::EraseOnExit clear (review);
		review.reserve (SavedDraft::MaxBytes);
		review.append (tr ("Check delivery before unlocking. The saved copy stays on disk.")).append ("\n\n")
			.append (path).append ("\n\n");
		AppendReview (review, box.account, candidate->Preview ());
		Confirm (tr ("Restore this copy as a locked draft?"), review);
		return candidate->Restore (box);
	}

	void Contacts (Maildrop & box) const
	{
		size_t cursor = 0;
		for (;;)
		{
			const auto key = Menu (PairLabel (tr ("Contacts"), box.account),
				tr ("a add · x remove · q close"), box.contacts.size (), cursor,
				[&] (size_t i) { return ContactLabel (box.contacts[i]); }, { }, tr ("No contacts"));
			if (key == 'q') return;
			Attempt ([&]
			{
				if (key == 'a')
				{
					auto name = Input (tr ("Contact name (optional)"), MaxContactName);
					const auto account = Input (tr ("Account without @mail.i2p"), 64);
					cursor = box.SaveContact (std::move (name), account);
				}
				else if (key == 'x' && !box.contacts.empty ())
				{
					Confirm (tr ("Remove this contact?"), ContactLabel (box.contacts[cursor]));
					box.RemoveContact (cursor);
				}
			});
		}
	}

	bool PickContact (const Maildrop & box, std::string & field) const
	{
		if (box.contacts.empty ())
		{
			Notice (tr ("No contacts"));
			return false;
		}
		size_t selected = 0;
		for (;;)
		{
			const auto key = Menu (PairLabel (tr ("Contacts"), box.account),
				tr ("Enter add · q close"), box.contacts.size (), selected,
				[&] (size_t i) { return ContactLabel (box.contacts[i]); });
			if (key == 'q') return false;
			if (key == term::KEY_ENTER)
			{
				if (!AppendContact (field, box.contacts[selected].account))
					Notice (tr ("Contact already in this recipient field"));
				return true;
			}
		}
	}

	void RecoverStages () const
	{
		const bool drafts = !m_Options.drafts.empty ();
		const bool files = !m_Options.directory.empty ();
		if (!drafts && !files)
		{
			Notice (tr ("No private drafts or attachment directory configured."));
			return;
		}
		const auto present = Wait<std::array<bool, 2>> (
			[&draftsStore = m_Drafts, &filesStore = m_Files, drafts, files] (std::stop_token stop)
			{
				std::array<bool, 2> found { };
				if (drafts) found[0] = PrivateFile::HasStage (draftsStore, stop);
				if (files) found[1] = PrivateFile::HasStage (filesStore, stop);
				return found;
			});
		if (!present[0] && !present[1])
		{
			Notice (tr ("No interrupted staging file found."));
			return;
		}
		std::string review;
		const text::EraseOnExit clear (review);
		if (present[0])
			review.append (m_Options.drafts).append ("/").append (PrivateFile::StageName ()).append ("\n");
		if (present[1])
			review.append (m_Options.directory).append ("/").append (PrivateFile::StageName ()).append ("\n");
		if (!PrivateFile::CanRemoveStage)
		{
			review.append ("\n").append (tr ("Remove .openi2pd-mail.part from the private directory manually."));
			Notice (review);
			return;
		}
		Confirm (tr ("Remove these interrupted staging files?"), review);
		(void)Wait<bool> ([&draftsStore = m_Drafts, &filesStore = m_Files, present] (std::stop_token stop)
		{
			if (present[0]) (void)PrivateFile::RemoveStage (draftsStore, stop);
			if (present[1]) (void)PrivateFile::RemoveStage (filesStore, stop);
			return true;
		}, Effect::Publish);
		Notice (tr ("Staging files removed. Check saved files yourself."));
	}

#if defined(I2PD_HAVE_OPENPGP)
	static std::string_view Policy (pgp::Mode mode)
	{
		switch (mode)
		{
		case pgp::Mode::Plain: return tr ("Plain mail");
		case pgp::Mode::Sign: return tr ("Sign mail");
		case pgp::Mode::Encrypt: return tr ("Encrypt mail");
		case pgp::Mode::SignEncrypt: return tr ("Sign and encrypt");
		}
		throw Failure { Reason::Protection };
	}

	void SelectPolicy (Letter & draft) const
	{
		Require (ProtectionEnabled (), Reason::Protection);
		static constexpr std::array choices { pgp::Mode::Plain, pgp::Mode::Sign,
			pgp::Mode::Encrypt, pgp::Mode::SignEncrypt };
		auto selected = static_cast<size_t> (draft.protection);
		for (;;)
		{
			const auto key = Menu ("OpenPGP", tr ("Enter select · q close"), choices.size (), selected,
				[&] (size_t i) { return std::string (Policy (choices[i])); }, Policy (draft.protection));
			if (key == 'q') return;
			if (key == term::KEY_ENTER) break;
		}
		const auto target = choices[selected];
		if (draft.protection == target) return;
		auto review = std::string (Policy (draft.protection)) + " -> " + std::string (Policy (target))
			+ "\n\n" + std::string (tr ("Headers stay public. Encrypted messages leave no Sent copy."));
		if (!m_Options.drafts.empty ()) review.append ("\n\n").append (Retention ());
		Confirm (tr ("Change protection for this draft?"), review);
		draft.protection = target;
	}

	pgp::Binding ChooseKey (const std::string & home, const std::string & mailbox, bool signing) const
	{
		auto keys = WithKeys<std::vector<pgp::Key>> (home,
			[&] (pgp::Provider & provider) { return provider.Keys (mailbox); });
		std::erase_if (keys, [signing] (const pgp::Key & key) { return !key.Usable (signing); });
		if (keys.empty ())
		{
			Notice (PairLabel (tr ("No usable trusted key for"), mailbox + "@mail.i2p"));
			throw Cancel { };
		}
		size_t selected = 0;
		const auto label = PairLabel (signing ? tr ("Sign mail") : tr ("Encrypt mail"), mailbox + "@mail.i2p");
		for (;;)
		{
			const int key = Menu (label, tr ("Enter select · q close"), keys.size (), selected,
				[&] (size_t i) { return keys[i].fingerprint; });
			if (key == 'q') throw Cancel { };
			if (key == term::KEY_ENTER) return { mailbox, keys[selected].fingerprint };
		}
	}
#endif

	using Submission = MailContent<detail::Submission>;

	std::unique_ptr<Submission> PrepareMail (const std::string & account, const Letter & draft) const
	{
		std::string review;
		const text::EraseOnExit clear (review);
		if (draft.protection == pgp::Mode::Plain)
		{
			auto plain = std::make_unique<Submission> ([&] { return draft.PreparePlain (account); });
			if (ProtectionEnabled ()) review.append (tr ("Plain mail")).append ("\n");
			AppendReview (review, account, draft.content, true);
			Confirm (tr ("Submit this message and all listed files?"), review);
			return plain;
		}
#if defined(I2PD_HAVE_OPENPGP)
		const auto recipients = draft.ProtectedRecipients (account, ProtectionEnabled ());
		pgp::Plan plan;
		plan.mode = draft.protection;
		review.append (Policy (plan.mode));
		review.append ("\n").append (tr ("Headers stay public. Encrypted messages leave no Sent copy."));
		auto binding = [&] (const std::string & address, bool signing)
		{
			auto selected = ChooseKey (account, address, signing);
			review.append ("\n\n").append (signing ? tr ("Sign mail") : tr ("Encrypt mail"))
				.append ("  ").append (address).append ("@mail.i2p\n").append (selected.fingerprint);
			return selected;
		};
		if (pgp::Signs (plan.mode)) plan.signer = binding (account, true);
		if (pgp::Encrypts (plan.mode))
			for (const auto & address : recipients) plan.recipients.push_back (binding (address, false));
		review.append ("\n\n");
		AppendReview (review, account, draft.content, true);
		Confirm (tr ("Check the fingerprints and send?"), review);
		return WithKeys<std::unique_ptr<Submission>> (account, [&] (pgp::Provider & provider)
		{
			return std::make_unique<Submission> (
				[&] { return pgp::Protect (provider, account, draft.content, plan); });
		});
#else
		throw Failure { Reason::Protection };
#endif
	}

	bool Submit (Maildrop & box, size_t index) const
	{
		auto & draft = box.drafts.at (index);
		if (draft.uncertain)
		{
			// Unlocking and submitting are two distinct user actions.
			ReviewLetter (tr ("Checked delivery independently? Unlock draft?"), box.account, draft.content,
				DraftReview::Unlock);
			draft.uncertain = false;
			return false;
		}
		// Prepare and confirm all message bytes before the network
		// worker exists. It receives no key or unprotected source draft.
		auto submission = PrepareMail (box.account, draft);
		try
		{
			(void)Transaction<bool> (Service::SMTP, box.account,
				[wire = std::move (submission)] (Tunnel & channel, std::string_view account, std::string_view password)
				{
					detail::Transmit (channel, account, password, wire->value);
					return true;
				});
		}
		catch (const Failure & failure)
		{
			draft.RecordFailure (failure);
			throw;
		}
		box.Accepted (index);
		Notice (tr ("Mail accepted by server"));
		return true;
	}

	void Compose (Maildrop & box, size_t index) const
	{
		auto & draft = box.drafts.at (index);
		auto & content = draft.content;
		size_t cursor = 0;
		for (;;)
		{
			auto title = PairLabel (tr ("Drafts"), box.account);
#if defined(I2PD_HAVE_OPENPGP)
			if (ProtectionEnabled ()) title = PairLabel (PairLabel ("p", Policy (draft.protection)), title);
#endif
			const auto key = Menu (title,
				tr ("Enter edit · a attach · c contact · x remove file · s send"), 5 + content.attachments.size (), cursor,
				[&] (size_t row)
				{
					switch (row)
					{
					case 0: return PairLabel (tr ("To"), content.to);
					case 1: return PairLabel ("Cc", content.cc);
					case 2: return PairLabel ("Bcc", content.bcc);
					case 3: return PairLabel (tr ("Subject"), content.subject);
					case 4: return PairLabel (tr ("Message body"), std::to_string (content.body.size ()) + " B");
					default:
						const auto & item = content.attachments[row - 5];
						return FileLabel (row - 5, item.filename, item.data.size ());
					}
				}, draft.uncertain ? tr ("Delivery unknown · s review") : tr ("v preview · q keep draft · D discard"));
			if (key == 'q') return;
			bool finished = false;
			Attempt ([&]
			{
				if (key == 'D')
				{
					ReviewLetter (tr ("Discard this draft?"), box.account, content, DraftReview::Discard);
					box.Discard (index);
					finished = true;
				}
				else if (key == 's') finished = Submit (box, index);
				else if (key == 'v')
					ReviewLetter (tr ("Drafts"), box.account, content, DraftReview::Preview);
				else if (key == 'b')
				{
					if (!m_Options.drafts.empty ()) SaveDraft (box, index);
					else Notice (tr ("Saving drafts requires --drafts DIR"));
				}
				else if (draft.uncertain) Notice (tr ("No delivery confirmation. Check before retrying."));
#if defined(I2PD_HAVE_OPENPGP)
				else if (key == 'p')
				{
					if (ProtectionEnabled ()) SelectPolicy (draft);
					else Notice (tr ("OpenPGP requires --openpgp DIR"));
				}
#else
				else if (key == 'p') Notice (tr ("OpenPGP is not available in this build"));
#endif
				else if (key == 'c' && cursor < 3)
					(void)PickContact (box, cursor == 0 ? content.to : cursor == 1 ? content.cc : content.bcc);
				else if (key == 'a') Attach (content);
				else if (key == 'x' && cursor >= 5)
				{
					const auto & item = content.attachments[cursor - 5];
					Confirm (tr ("Remove this attachment?"), FileLabel (cursor - 5, item.filename, item.data.size ()));
					content.attachments.erase (content.attachments.begin () + static_cast<std::ptrdiff_t> (cursor - 5));
				}
				else if (key == term::KEY_ENTER)
				{
					switch (cursor)
					{
					case 0: content.to = Input (tr ("To"), MaxRecipientField, content.to); break;
					case 1: content.cc = Input ("Cc", MaxRecipientField, content.cc); break;
					case 2: content.bcc = Input ("Bcc", MaxRecipientField, content.bcc); break;
					case 3: content.subject = Input (tr ("Subject"), MaxSubject, content.subject); break;
					case 4: Body (content.body); break;
					default:
						const auto & item = content.attachments[cursor - 5];
						Notice (FileLabel (cursor - 5, item.filename, item.data.size ()));
					}
				}
			});
			if (finished) return;
		}
	}

	void Write (Maildrop & box) const
	{
		Require (box.drafts.size () < MaxDrafts, Reason::TooLarge);
		Outgoing mail;
		mail.to = Input (tr ("To"), MaxRecipientField, { }, tr ("Comma-separated accounts at mail.i2p"));
		const auto index = box.Create (std::move (mail));
		auto & draft = box.drafts[index].content;
		Attempt ([&]
		{
			draft.subject = Input (tr ("Subject"), MaxSubject);
			InsertLines (draft.body, 0);
		});
		Compose (box, index);
	}

	void Folder (Maildrop & box, bool sent) const
	{
		const auto title = sent ? tr ("Sent") : tr ("Drafts");
		const bool copies = !sent && !m_Options.drafts.empty ();
		size_t cursor = 0;
		std::string filter;
		for (;;)
		{
			const auto count = sent ? box.sent.size () : box.drafts.size ();
			const auto letter = [&] (size_t i) -> const Outgoing &
			{ return sent ? box.sent[i] : box.drafts[i].content; };
			std::vector<size_t> rows;
			for (size_t i = count; i; --i)
				if (LocalMatch (letter (i - 1), filter))
					rows.push_back (i - 1);
			const int key = Menu (PairLabel (title, box.account), tr ("Enter open · / filter · q close"),
				rows.size (), cursor, [&] (size_t i)
				{
					const auto index = rows[i];
					const auto & item = letter (index);
					const bool uncertain = !sent && box.drafts[index].uncertain;
					return (uncertain ? "! " : "") + PairLabel (item.subject, item.to);
				}, copies ? PairLabel (tr ("b save draft to disk · o open saved draft"), filter) : filter);
			if (key == 'q') return;
			Attempt ([&]
			{
				if (key == '/')
				{
					filter = Input (tr ("Filter"), 128, filter);
					cursor = 0;
				}
				else if (copies && key == 'o')
				{
					const auto index = OpenDraft (box);
					filter.clear ();
					cursor = 0;
					Compose (box, index);
				}
				else if (key == 'b' && !sent)
				{
					if (copies && !rows.empty ()) SaveDraft (box, rows[cursor]);
					else if (!copies) Notice (tr ("Saving drafts requires --drafts DIR"));
				}
				else if (key == 'o' && !sent && !copies) Notice (tr ("Saving drafts requires --drafts DIR"));
				else if (key == term::KEY_ENTER && !rows.empty ())
				{
					if (sent) ReviewLetter (title, box.account, letter (rows[cursor]), DraftReview::Preview);
					else Compose (box, rows[cursor]);
				}
			});
		}
	}

public:
	Console (Options options, i2p::app::Endpoint endpoint)
		: m_Options (std::move (options)), m_Endpoint (std::move (endpoint)),
		  m_Drafts (m_Options.drafts), m_Files (m_Options.directory),
		  m_KeyHome (PrivateDirectory::CheckRoots (m_Drafts, m_Files, m_Options.openpgp))
	{
	}

#if defined(I2PD_HAVE_OPENPGP)
	void SetKeys (std::unique_ptr<pgp::ProviderWorker> keys) { m_Keys = std::move (keys); }
#endif

	void Run ()
	{
		const auto label = tr ("I2P mail · r read · w write · q quit");
		auto title = m_Options.Incoming () == Service::IMAP ? PairLabel ("IMAP", label) : std::string (label);
		if (ProtectionEnabled ()) title.append (" · p OpenPGP");
		for (;;)
		{
			const int key = Menu (title,
				tr ("a account · c contacts · x forget · e recovery · l refresh · m sizes only"), m_Accounts.Size (), m_Current,
				[&] (size_t i)
				{
					const auto & box = m_Accounts.At (i);
					return box.account + "@mail.i2p  " + PairLabel (tr ("Drafts"), std::to_string (box.drafts.size ()))
						+ "  " + PairLabel (tr ("Sent"), std::to_string (box.sent.size ()));
				}, tr ("Enter inbox · d drafts · s sent · ? help"),
				m_Endpoint.external ? tr ("External I2P tunnel. Verify the listener yourself.")
					: RouteHint ());
			if (key == 'q')
			{
				try
				{
					if (m_Accounts.HasDrafts ()) Confirm (tr ("Quit and discard all drafts?"), Retention ());
					return;
				}
				catch (const Cancel &) { continue; }
			}
			Attempt ([&]
			{
				if (key == 'x' && m_Accounts.Size ())
				{
					auto review = m_Accounts.At (m_Current).account;
					if (!m_Options.drafts.empty ()) review.append ("\n\n").append (Retention ());
					Confirm (tr ("Forget this account and all local mail?"), review);
					m_Accounts.Forget (m_Current);
					m_Current = 0;
					return;
				}
				if (key == 'p')
				{
#if defined(I2PD_HAVE_OPENPGP)
					if (ProtectionEnabled () && m_Accounts.Size ())
						PublicKeys (m_Accounts.At (m_Current).account);
					else if (!ProtectionEnabled ())
						Notice (tr ("OpenPGP requires --openpgp DIR"));
#else
					Notice (tr ("OpenPGP is not available in this build"));
#endif
					return;
				}
				if (key != 'r' && key != 'w' && key != 'l' && key != 'm' && key != 'd'
					&& key != 's' && key != term::KEY_ENTER && key != 'a' && key != 'c' && key != 'e') return;
				if (key == 'e')
				{
					RecoverStages ();
					return;
				}
				if (key == 'a' || !m_Accounts.Size ())
					m_Current = m_Accounts.Add (Input (tr ("Account without @mail.i2p"), 64));
				auto & box = m_Accounts.At (m_Current);
				if (key == 'r') ByNumber (box);
				else if (key == 'w') Write (box);
				else if (key == 'c') Contacts (box);
				else if (key == 'd' || key == 's') Folder (box, key == 's');
				else if (key != 'a')
				{
					if (key != term::KEY_ENTER) Refresh (box, key == 'l');
					Browse (box);
				}
			});
		}
	}
};
}

int main (int argc, char ** argv)
{
	try
	{
		const auto arguments = i2p::app::CommandLineArguments (argc, argv);
		if (arguments.empty ()) return 1;
		if (arguments.size () == 2 && arguments[1] == "--help")
		{
			std::puts ("openi2pd Mail - optional local I2P mail client");
			std::puts ("i2pd-mail [[--socket ENDPOINT] [--imap DESTINATION.i2p [--imap-folder NAME]]\n"
				"           | --trust-external-tunnel]\n"
				"          [--attachments DIR] [--drafts DIR]\n"
#if defined(I2PD_HAVE_OPENPGP)
				"          [--openpgp DIR]\n"
#endif
				"          [--keymap default|vi|emacs] [--lang en|es|ru|zh-Hans]");
			return 0;
		}
		if (arguments.size () > 17) return 2;
		// Never read credentials through a redirected POSIX descriptor.
		// Disable dumps before entering the terminal or opening IPC.
		i2p::app::ConsoleProcess process;
		if (!process.Prepare () || !process.SetUtf8Locale ()) return 1;
		std::vector<std::string_view> args;
		for (std::size_t i = 1; i < arguments.size (); ++i) args.emplace_back (arguments[i]);
		auto options = Options::Parse (args);
		if (!options) return 2;
#if defined(I2PD_HAVE_OPENPGP)
		std::unique_ptr<pgp::ProviderWorker> keys;
		if (!options->openpgp.empty ())
			keys = std::make_unique<pgp::ProviderWorker> (options->openpgp);
#endif
		i2p::i18n::SetLanguage (options->language);
		auto endpoint = i2p::app::ResolveEndpoint (options->socket, options->external);
		if (!endpoint) return 2;
		// Pin the file roots after the optional provider has initialized
		// and before the terminal accepts any user input or credentials.
		Console console (std::move (*options), std::move (*endpoint));
		auto shutdown = i2p::modern::ScopeExit ([]
		{
			try
			{
				term::Clear ();
				term::Refresh ();
			}
			catch (...) { }
			term::Shutdown ();
		});
		if (!term::Init ()) return 1;
#if defined(I2PD_HAVE_OPENPGP)
		console.SetKeys (std::move (keys));
#endif
		console.Run ();
		return 0;
	}
	catch (...)
	{
		// No credentials, account names, file paths or remote text.
		return 1;
	}
}
