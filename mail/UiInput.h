/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: terminal input and page layout for mail.
 */

#pragma once

#include "MailCommon.h"
#include "Imap.h"
#include "ApplicationRoute.h"
#include "../applications/PrivateStorage.h"
#include "../tui/LineEditor.h"
#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace i2p::mail::workspace
{
namespace term = i2p::tui::terminal;
namespace text = term::text;
using Editor = i2p::tui::LineEditor;
using Profile = Editor::Profile;

struct Options
{
	std::string socket, directory, language, imap, imapFolder, openpgp, drafts;
	Profile profile = Profile::Default;
	bool external = false;

	static bool Absolute (std::string_view value)
	{
		return i2p::app::IsAbsoluteLocalPath (value) && text::IsPromptText (value);
	}

	Service Incoming () const noexcept { return imap.empty () ? Service::POP3 : Service::IMAP; }

	/// Bind each action to the selected service before prompting.
	/// IMAP requires the native router and an explicit I2P route.
	app::ApplicationRoute Route (Service service) const
	{
		using Kind = app::ApplicationRoute::Kind;
		if (service == Service::SMTP) return { Kind::Mail, 7659, 25, "smtp.postman.i2p" };
		Require (service == Incoming (), Reason::InvalidInput);
		if (service == Service::POP3) return { Kind::Mail, 7660, 110, "pop.postman.i2p" };
		Require (!external && app::ValidDestination (imap), Reason::InvalidInput);
		return { Kind::Mail, 7661, 143, imap };
	}

	/// Parse the full argument list, excluding the program name.
	/// The IMAP destination is a comparison key for APP-ROUTE.
	/// No credentials, system resolver or alternate endpoint.
	static std::optional<Options> Parse (std::span<const std::string_view> args)
	{
		Options options;
		bool keymap = false;
		while (!args.empty ())
		{
			const auto key = args.front ();
			args = args.subspan (1);
			if (key == "--trust-external-tunnel")
			{
				if (options.external || !options.socket.empty () || !options.imap.empty ()
					|| !options.imapFolder.empty ()) return { };
				options.external = true;
				continue;
			}
			if (args.empty ()) return { };
			const auto value = args.front ();
			args = args.subspan (1);
			if (value.empty () || value.size () > 4096 || value.find ('\0') != value.npos) return { };
			if (key == "--socket" && !options.external && options.socket.empty () && Absolute (value))
				options.socket = value;
			else if (key == "--imap" && !options.external && options.imap.empty () && app::ValidDestination (value))
				options.imap = value;
			else if (key == "--imap-folder" && !options.external && options.imapFolder.empty ()
				&& !value.starts_with ('-') && i2p::mail::imap::EncodeMailbox (value).has_value ())
				options.imapFolder = value;
			else if (key == "--attachments" && options.directory.empty () && Absolute (value))
				options.directory = value;
			else if (key == "--drafts" && options.drafts.empty () && Absolute (value))
				options.drafts = value;
#if defined(I2PD_HAVE_OPENPGP)
			else if (key == "--openpgp" && options.openpgp.empty () && Absolute (value))
				options.openpgp = value;
#endif
			else if (key == "--lang" && options.language.empty () && value.size () <= 32
				&& value.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == value.npos
				&& !value.starts_with ('-'))
				options.language = value;
			else if (key == "--keymap" && !keymap)
			{
				keymap = true;
				if (value == "vi") options.profile = Profile::Vi;
				else if (value == "emacs") options.profile = Profile::Emacs;
				else if (value != "default") return { };
			}
			else return { };
		}
		// Never offer a keyring or draft in the attachment chooser.
		// Dedicated roots must be outside one another's trees.
		const auto overlap = [] (const std::string & first, const std::string & second)
		{
			return !first.empty () && !second.empty () && i2p::app::PathsOverlap (first, second);
		};
		if (overlap (options.openpgp, options.directory) || overlap (options.openpgp, options.drafts)
			|| overlap (options.drafts, options.directory)
			|| overlap (options.socket, options.directory) || overlap (options.socket, options.drafts)
			|| overlap (options.socket, options.openpgp)) return { };
		if (!options.imapFolder.empty () && options.imap.empty ()) return { };
		return options;
	}
};

inline bool Enter (int key) { return key == term::KEY_ENTER || key == '\r' || key == '\n'; }
inline bool CancelKey (int key) { return key == 27 || key == term::KEY_CTRL_C || key == 7; }

/// Never put a password into an editor string, history, undo state,
/// clipboard or label. Invalid input poisons the entire field. Keep
/// consuming events until an explicit reset or cancellation.
class PasswordField final
{
	Secret & m_Value;
	bool m_Rejected = false, m_Ready = false;

	Editor::Result Reject ()
	{
		OPENSSL_cleanse (m_Value.bytes.data (), m_Value.bytes.size ());
		m_Value.used = 0;
		m_Rejected = true;
		return Editor::Result::Rejected;
	}

public:
	/// Borrow empty fixed storage until submit or cancellation.
	explicit PasswordField (Secret & value) : m_Value (value) { Require (!value.used); }
	bool Rejected () const noexcept { return m_Rejected; }

	/// Drain preexisting input only while the whole prompt fits.
	/// Poll periodically otherwise so cancellation remains possible.
	int PollTimeout (bool visible) const noexcept { return visible && !m_Ready ? 0 : 200; }

	/// Only an empty poll on a complete frame opens the field.
	/// A forced redraw can precede queued input. Losing the route
	/// display invalidates a password already being entered.
	Editor::Result Handle (int key, std::string_view paste = { }, bool visible = true)
	{
		using Result = Editor::Result;
		if (CancelKey (key))
		{
			Reject ();
			return Result::Cancel;
		}
		if (!visible)
		{
			m_Ready = false;
			if (m_Value.used || (key != term::KEY_NONE && key != term::KEY_RESIZE)) return Reject ();
			return Result::Unchanged;
		}
		if (key == term::KEY_RESIZE) return Result::Unchanged;
		if (key == term::KEY_NONE)
		{
			m_Ready = true;
			return Result::Unchanged;
		}
		if (!m_Ready) return Reject ();
		if (m_Rejected)
		{
			if (key != term::KEY_DC) return Result::Rejected;
			m_Rejected = false;
			return Result::Changed;
		}
		if (Enter (key)) return m_Value.used ? Result::Submit : Reject ();
		if (key == term::KEY_BACKSPACE || key == 127 || key == 8)
		{
			if (m_Value.used) m_Value.bytes[--m_Value.used] = 0;
			return Result::Changed;
		}
		if (key == term::KEY_PASTE)
		{
			if (paste.empty () || paste.size () > 128 - m_Value.used) return Reject ();
			for (const auto c : paste)
				if (c < 32 || c > 126) return Reject ();
			for (const auto c : paste) m_Value.bytes[m_Value.used++] = c;
		}
		else
		{
			if (key < 32 || key > 126 || m_Value.used >= 128) return Reject ();
			m_Value.bytes[m_Value.used++] = static_cast<char> (key);
		}
		return Result::Changed;
	}
};

inline bool Affirmative (std::string_view answer)
{
	return answer == "y" || answer == "Y" || answer == "yes" || answer == "s" || answer == "S"
		|| answer == "si" || answer == "sí" || answer == "д" || answer == "Д" || answer == "да"
		|| answer == "ДА" || answer == "是" || answer == "好";
}

/// Clamp using the actual drawable item count. Every profile
/// retains the ordinary arrow, page and endpoint keys.
inline bool Navigate (Profile profile, int key, size_t & index, size_t count, size_t page)
{
	const size_t last = count ? count - 1 : 0;
	index = std::min (index, last);
	const bool vi = profile == Profile::Vi, emacs = profile == Profile::Emacs;
	if (key == term::KEY_UP || (vi && key == 'k') || (emacs && key == 16))
		index -= index ? 1 : 0;
	else if (key == term::KEY_DOWN || (vi && key == 'j') || (emacs && key == 14))
		index += index < last ? 1 : 0;
	else if (key == term::KEY_HOME || (vi && key == 'g') || (emacs && key == 1))
		index = 0;
	else if (key == term::KEY_END || (vi && key == 'G') || (emacs && key == 5))
		index = last;
	else if (key == term::KEY_PPAGE || (vi && key == 2))
		index -= std::min (page, index);
	else if (key == term::KEY_NPAGE || (vi && key == 6) || (emacs && key == 22))
		index += std::min (page, last - index);
	else return false;
	return true;
}

/// Lay out sanitized text using the same scalar widths as ncurses.
/// Views borrow the source. Cap each segment even on combining marks.
inline std::vector<std::string_view> Wrap (std::string_view data, int width)
{
	Require (width >= 2, Reason::InvalidInput);
	std::vector<std::string_view> result;
	while (!data.empty ())
	{
		int remaining = width;
		size_t length = 0;
		while (length < data.size () && length < 4096 && data[length] != '\n')
		{
			const auto unit = text::DisplayUnit (data, length);
			if (unit.width > remaining) break;
			remaining -= unit.width;
			length += unit.length;
		}
		Require (length || data.starts_with ('\n'));
		result.push_back (data.substr (0, length));
		data.remove_prefix (length);
		if (data.starts_with ('\n')) data.remove_prefix (1);
	}
	return result;
}

/// Only consecutive pages of the same review can authorize the
/// final question. Reflow starts at the beginning again.
struct Review
{
	size_t top = 0;
	int height = 0, width = 0;
	bool waiting = true;

	/// Each page must be visible before it can consume a decision.
	/// Drain any keys queued at the preceding screen. Cancellation
	/// and rejected pastes still take precedence in the caller.
	int PollTimeout () const noexcept { return waiting ? 0 : -1; }

	bool Drain (int key) noexcept
	{
		if (!waiting) return false;
		if (key == term::KEY_NONE) waiting = false;
		return true;
	}

	/// Invalidate both page position and any pending approval on
	/// a geometry change, even without an explicit resize event.
	bool Resize (int rows, int columns)
	{
		if (height == rows && width == columns) return false;
		top = 0;
		waiting = true;
		height = rows;
		width = columns;
		return true;
	}

	bool Last (size_t lines, size_t page) const
	{
		return page && lines && top < lines && lines - top <= page;
	}

	void Advance (size_t lines, size_t page)
	{
		if (page && top < lines && page < lines - top)
		{
			top += page;
			waiting = true;
		}
	}

	void Back (size_t page)
	{
		if (!page || !top) return;
		top -= std::min (page, top);
		waiting = true;
	}
};
}
