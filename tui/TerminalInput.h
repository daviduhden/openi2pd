/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: terminal input shared by ncursesw and Win32.
 */

#ifndef OPENI2PD_TUI_TERMINAL_INPUT_H
#define OPENI2PD_TUI_TERMINAL_INPUT_H

#include "Terminal.h"
#include "TerminalText.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace i2p::tui::terminal::input
{
/// Keep the console responsive when a paste or a stream of discarded
/// mouse movements spans more than one poll.
inline constexpr int MaxRecordsPerRead = 4096;

/// Terminals known to support xterm's bracketed paste mode.
/// A terminfo name, program hint or environment flag is advisory only,
/// never a sequence to send. Basic non-VT terminals stay excluded even
/// when a surrounding environment leaks a modern terminal hint.
inline constexpr bool AsciiNameEqual (std::string_view left, std::string_view right) noexcept
{
	if (left.size () != right.size ()) return false;
	for (std::size_t index = 0; index < left.size (); ++index)
	{
		char a = left[index];
		char b = right[index];
		if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
		if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
		if (a != b) return false;
	}
	return true;
}

inline constexpr bool SupportsBracketedPaste (std::string_view name, std::string_view program = { },
	bool environmentHint = false)
{
	const auto family = name.substr (0, name.find_first_of ("-."));
	if (family == "xterm" || family == "screen" || family == "tmux" || family == "rxvt" || family == "urxvt"
		|| family == "foot" || family == "st" || family == "vte" || family == "gnome" || family == "konsole"
		|| family == "mlterm" || family == "contour" || family == "alacritty" || family == "wezterm"
		|| family == "kitty" || family == "ghostty" || family == "mintty" || family == "rio")
		return true;
	if (family == "dumb" || family == "ansi" || family == "linux" || family == "cons25" || family == "vt52"
		|| family == "vt100" || family == "vt102" || family == "vt220" || family == "vt320")
		return false;
	if (!program.empty ())
	{
		const auto programFamily = program.substr (0, program.find_first_of (".-"));
		if (AsciiNameEqual (programFamily, "iterm") || AsciiNameEqual (programFamily, "vscode")
			|| AsciiNameEqual (programFamily, "wezterm") || AsciiNameEqual (programFamily, "mintty")
			|| AsciiNameEqual (programFamily, "ghostty") || AsciiNameEqual (programFamily, "konsole")
			|| AsciiNameEqual (programFamily, "mlterm") || AsciiNameEqual (programFamily, "foot")
			|| AsciiNameEqual (programFamily, "alacritty") || AsciiNameEqual (programFamily, "kitty")
			|| AsciiNameEqual (programFamily, "tmux") || AsciiNameEqual (programFamily, "screen")
			|| AsciiNameEqual (programFamily, "hyper") || AsciiNameEqual (programFamily, "tabby")
			|| AsciiNameEqual (programFamily, "contour") || AsciiNameEqual (programFamily, "rio")
			|| AsciiNameEqual (programFamily, "terminology") || AsciiNameEqual (program, "apple_terminal")
			|| AsciiNameEqual (program, "windows terminal"))
			return true;
	}
	return environmentHint;
}

/// Native Windows Alt letters use the same two bytes as Unix Meta.
/// A Ctrl+Alt event can represent AltGr text on non-US keyboards.
inline constexpr int MetaLetter (int key, int character, bool alt, bool control, bool shift)
{
	if (!alt || control || key < 'A' || key > 'Z') return KEY_NONE;
	if (!character) return key + (shift ? 0 : 'a' - 'A');
	return character >= 32 && character < 127 ? character : KEY_NONE;
}

/// Assemble UTF-16 before dispatching native keys. An interrupted
/// pair invalidates the field, including when Enter follows the lead.
class Utf16
{
public:
	static constexpr std::uint32_t Pending = 0x110000;
	static constexpr std::uint32_t Invalid = 0x110001;

	std::uint32_t Feed (std::uint16_t unit, std::uint16_t count = 1) noexcept
	{
		const auto high = std::exchange (m_High, std::uint16_t { });
		// Native counts describe code units. A repeated half is
		// not a sequence of complete supplementary characters.
		if (!count || (count > 1 && unit >= 0xD800 && unit <= 0xDFFF)) return Invalid;
		if (unit >= 0xDC00 && unit <= 0xDFFF)
			return high ? 0x10000u + ((high - 0xD800u) << 10) + (unit - 0xDC00u) : Invalid;
		if (high) return Invalid;
		if (unit < 0xD800 || unit > 0xDBFF) return unit;
		m_High = unit;
		return Pending;
	}

private:
	std::uint16_t m_High = 0;
};

/// One decoder per console thread. Native keys and ordinary UTF-8 bytes
/// share the same paste fence. A timeout or resize must never release
/// the rest of a paste as commands.
class Decoder
{
public:
	/// Clear even an unfinished paste during terminal shutdown.
	void Reset () noexcept
	{
		ClearPaste ();
		*this = { };
	}

	/// Invalidate old event data even on a forced redraw. Deliver a
	/// deferred Meta character before reading another native record.
	int BeginRead (bool redraw = false)
	{
		m_Pointer = { };
		if (!m_Depth) ClearPaste ();
		if (redraw) return Feed (KEY_RESIZE, 0, 0);
		m_MetaContinuation = m_Deferred != KEY_NONE && m_Deferred != KEY_PASTE_REJECTED;
		return std::exchange (m_Deferred, KEY_NONE);
	}

	/// Discard an event decoded against stale screen geometry. An
	/// editor must learn about a lost byte or paste before another
	/// key can submit a shortened value. Never replay a shortcut.
	int DiscardForResize (int key)
	{
		if (key != KEY_NONE && key != KEY_RESIZE && key != KEY_POINTER)
			m_Deferred = KEY_PASTE_REJECTED;
		return BeginRead (true);
	}

	bool IsMetaContinuation () const noexcept { return m_MetaContinuation; }

	/// Publish the new setting only after the backend changes modes.
	void SetMouse (bool enabled)
	{
		m_Mouse = enabled;
		m_Pointer = m_LastClick = { };
	}

	bool MouseEnabled () const noexcept { return m_Mouse; }
	PointerEvent LastPointer () const noexcept { return m_Pointer; }

	/// Convert a screen-buffer position to a visible cell. Reject
	/// out-of-window events before they can select a clipped row.
	int Pointer (PointerEvent event, int height, int width, int top = 0, int left = 0)
	{
		if (!m_Mouse || m_Depth || m_Prefix != Prefix::None || top < 0 || left < 0 || event.row < top
			|| event.column < left)
			return KEY_NONE;
		event.row -= top;
		event.column -= left;
		if (event.row >= height || event.column >= width) return KEY_NONE;
		m_Pointer = event;
		return KEY_POINTER;
	}

	/// A synchronous borrow avoids an extra copy of private input.
	std::string_view TakePaste () noexcept
	{
		if (!std::exchange (m_Ready, false)) return { };
		return { m_Paste.data (), m_Used };
	}

	/// Discard a malformed native input unit without accepting a
	/// partial value or losing the closing paste delimiter.
	void InvalidUnit ()
	{
		if (m_Depth) RejectPaste ();
	}

	/// An Escape interrupting a UTF-16 pair may be part of a
	/// delimiter. Keep that possibility without replaying the key.
	void InterruptedEscape ()
	{
		(void)Feed (27, 0, 0);
		(void)FlushEscape ();
	}

	/// Turn a coalesced native text record into one bounded insertion.
	/// Enter, shortcuts and approvals cannot be repeated this way.
	int RepeatText (std::uint32_t scalar, std::uint16_t count)
	{
		m_MetaContinuation = false;
		if (count < 2 || scalar > 0x10FFFF || (scalar >= 0xD800 && scalar <= 0xDFFF)
			|| text::DisplayCodePoint (scalar) != scalar)
			return m_Depth ? RejectPaste () : KEY_PASTE_REJECTED;

		const auto key = scalar < 128 ? static_cast<int> (scalar) : 0xFF;
		ResumeEscape (key);
		if (m_Prefix != Prefix::None)
		{
			// A console can group both zeroes in CSI 200~. Feed
			// parameters and control strings without publishing a
			// repeated final byte as a key or a pointer. Beyond this
			// bound parameters are invalid and strings store no data.
			const auto steps = std::min<std::size_t> (count, m_Parameters.size ());
			for (std::size_t i = 0; i < steps; ++i)
			{
				// Only ASCII participates in these delimiters.
				// A full scalar can alias a native key number.
				const auto event = Feed (key, 0, 0);
				if (event != KEY_NONE || m_Prefix == Prefix::None)
				{
					m_Deferred = KEY_NONE;
					if (m_Depth) return RejectPaste ();
					ClearPaste ();
					return KEY_PASTE_REJECTED;
				}
			}
			return KEY_NONE;
		}

		m_LastClick = { };
		if (m_Depth && m_Rejected) return KEY_NONE;
		if (!m_Depth) ClearPaste ();
		std::string bytes;
		bytes.reserve (4);
		text::EraseOnExit clear (bytes);
		text::AppendEncoded (bytes, scalar);
		if (count > (m_Paste.size () - m_Used) / bytes.size () || !text::IsPromptText (bytes))
			return m_Depth ? RejectPaste () : KEY_PASTE_REJECTED;
		for (std::uint16_t i = 0; i < count; ++i)
			for (const char byte : bytes) m_Paste[m_Used++] = byte;
		if (m_Depth) return KEY_NONE;
		m_Ready = true;
		return KEY_PASTE;
	}

	bool AwaitingEscape () const noexcept
	{
		return !m_Depth && (m_Prefix == Prefix::Escape || (m_Prefix == Prefix::Ss3 && !m_Length));
	}

	/// Resolve a lone Escape when the adapter has no following byte.
	int FlushEscape ()
	{
		if (!AwaitingEscape ()) return KEY_NONE;
		// If a slow PTY splits ESC from [200~, the already reported
		// Escape must not expose the remaining frame as ordinary keys.
		m_FlushedEscape = m_Prefix == Prefix::Escape;
		// Escape followed by Vi's 'O' is also an incomplete SS3.
		if (m_Prefix == Prefix::Ss3) m_Deferred = 'O';
		m_Prefix = Prefix::None;
		return 27;
	}

	/// Accept one native key or byte. KEY_NONE asks the caller to
	/// continue within its original timeout and record budget.
	int Feed (int key, int height, int width)
	{
		m_MetaContinuation = false;
		if (key == KEY_NONE) return KEY_NONE;
		if (key == KEY_RESIZE)
		{
			m_LastClick = { };
			return KEY_RESIZE;
		}
		if (key == KEY_PASTE_REJECTED) return m_Depth ? RejectPaste () : KEY_PASTE_REJECTED;
		ResumeEscape (key);
		if (m_Prefix == Prefix::String) return DiscardString (key);
		if (m_DiscardUtf8)
		{
			if (key >= 0x80 && key <= 0xBF)
			{
				--m_DiscardUtf8;
				return KEY_NONE;
			}
			m_DiscardUtf8 = 0;
		}
		if (key == 27)
		{
			if (m_Prefix != Prefix::None && m_Depth) RejectPaste ();
			const bool repeated = !m_Depth && m_Prefix == Prefix::Escape;
			m_Prefix = Prefix::Escape;
			return repeated ? 27 : KEY_NONE;
		}
		if (m_Prefix == Prefix::Escape)
		{
			if (key == '[' || key == 'O')
			{
				m_Prefix = key == '[' ? Prefix::Csi : Prefix::Ss3;
				m_Length = 0;
				return KEY_NONE;
			}
			m_Prefix = Prefix::None;
			if (m_Depth) return RejectPaste ();
			if (StringIntroducer (key))
			{
				// OSC, DCS, SOS, PM and APC carry arbitrary text. A
				// terminal response cannot become a series of shortcuts.
				m_Prefix = Prefix::String;
				m_BellTerminated = key == ']';
				m_Length = 0;
				return KEY_NONE;
			}
			if (key >= 0x20 && key <= 0x2F)
			{
				m_Prefix = Prefix::Intermediate;
				return KEY_NONE;
			}
			if (key >= 0x80 && key <= 0xFF)
			{
				// Meta bindings use ASCII. Consume the entire unsupported
				// scalar here, even if a resize interrupts it.
				if (key >= 0xC2 && key <= 0xF4) m_DiscardUtf8 = key < 0xE0 ? 1 : key < 0xF0 ? 2 : 3;
				return KEY_NONE;
			}
			m_Deferred = key == 0 ? KEY_MARK : key;
			return 27;
		}
		if (m_Prefix == Prefix::LegacyMouse)
		{
			if (!--m_Length) m_Prefix = Prefix::None;
			return KEY_NONE;
		}
		if (m_Prefix == Prefix::Intermediate)
		{
			if (key >= 0x30 && key <= 0x7E) m_Prefix = Prefix::None;
			return KEY_NONE;
		}
		if (m_Prefix != Prefix::None)
		{
			if (key >= 0x20 && key <= 0x3F)
			{
				if (m_Length < m_Parameters.size ()) m_Parameters[m_Length++] = static_cast<char> (key);
				return KEY_NONE;
			}
			// C0 or a native event in an incomplete CSI/SS3 invalidates
			// the whole sequence. Drain through its actual final byte.
			if (key < 0x40 || key > 0x7E)
			{
				m_Length = m_Parameters.size ();
				return m_Depth ? RejectPaste () : KEY_NONE;
			}
			const auto prefix = std::exchange (m_Prefix, Prefix::None);
			// A full parameter buffer is invalid. Keep consuming up
			// to the final byte, never parse a truncated prefix.
			if (m_Length == m_Parameters.size ()) return m_Depth ? RejectPaste () : KEY_NONE;
			const std::string_view parameters (m_Parameters.data (), m_Length);
			if (prefix == Prefix::Csi && key == '~')
			{
				if (parameters == "200")
				{
					if (m_Depth < UINT64_MAX) ++m_Depth;
					if (m_Depth > 1) return RejectPaste ();
					ClearPaste ();
					m_Rejected = false;
					return KEY_NONE;
				}
				if (parameters == "201") return EndPaste ();
			}
			if (m_Depth) return RejectPaste ();
			if (prefix == Prefix::Csi && parameters.empty ())
			{
				if (key == 'M')
				{
					// X10 reports have three trailing bytes after CSI M.
					m_Prefix = Prefix::LegacyMouse;
					m_Length = 3;
					return KEY_NONE;
				}
				if (key == '[')
				{
					// Linux console F1..F5 use CSI [ followed by A..E.
					m_Prefix = Prefix::Intermediate;
					return KEY_NONE;
				}
			}
			if (prefix == Prefix::Csi && key == 'M') return MouseReport (parameters, height, width);
			// A CSI display operation such as scroll-up (S) is not
			// SS3 F4. Tilde-terminated key numbers belong to CSI only.
			if (prefix == Prefix::Csi && key >= 'P' && key <= 'S') return KEY_NONE;
			if (prefix == Prefix::Ss3 && (!parameters.empty () || key == '~' || key == 'Z')) return KEY_NONE;
			return SpecialKey (parameters, key);
		}
		if (!m_Depth)
		{
			m_LastClick = { };
			return key == 0 ? KEY_MARK : key;
		}
		if (key < 32 || key > 255 || key == 127 || m_Used == m_Paste.size ()) return RejectPaste ();
		if (!m_Rejected) m_Paste[m_Used++] = static_cast<char> (key);
		return KEY_NONE;
	}

private:
	enum class Prefix
	{
		None,
		Escape,
		Csi,
		Ss3,
		Intermediate,
		LegacyMouse,
		String
	};

	static constexpr bool StringIntroducer (int key) noexcept
	{
		return key == ']' || key == 'P' || key == 'X' || key == '^' || key == '_';
	}

	void ResumeEscape (int key) noexcept
	{
		if (std::exchange (m_FlushedEscape, false) && (key == '[' || StringIntroducer (key)))
			m_Prefix = Prefix::Escape;
	}

	int DiscardString (int key)
	{
		// Ctrl-C cancels a truncated terminal response without
		// dispatching a key to another layer. Invalidate any partial
		// field. Framed paste has its own recovery delimiter.
		if (key == KEY_CTRL_C)
		{
			m_Prefix = Prefix::None;
			m_Length = 0;
			m_LastClick = { };
			return KEY_PASTE_REJECTED;
		}
		// Never buffer the contents. A paste arriving inside a
		// malformed reply still needs its own closing delimiter,
		// even if a BEL or ST occurs in the pasted text.
		constexpr std::string_view start = "\x1b[200~";
		if ((m_BellTerminated && key == 7) || (m_Length == 1 && key == '\\'))
			m_Prefix = Prefix::None;
		else if (key == 27)
			m_Length = 1;
		else if (key != start[m_Length])
			m_Length = 0;
		else if (++m_Length == start.size ())
		{
			m_Prefix = Prefix::None;
			m_Depth = 1;
			return RejectPaste ();
		}
		return KEY_NONE;
	}

	// Input can belong to a sensitive field. Use one fixed buffer
	// and erase consumed or discarded bytes before its next use.
	void ClearPaste () noexcept
	{
		m_Ready = false;
		volatile char * bytes = m_Paste.data ();
		while (m_Used) bytes[--m_Used] = 0;
	}

	int RejectPaste ()
	{
		ClearPaste ();
		m_Rejected = true;
		return KEY_NONE;
	}

	int EndPaste ()
	{
		if (!m_Depth || --m_Depth) return KEY_NONE;
		m_Parameters.fill (0);
		const std::string_view value (m_Paste.data (), m_Used);
		m_Ready = !m_Rejected && !value.empty () && text::IsPromptText (value);
		if (m_Ready) return KEY_PASTE;
		ClearPaste ();
		return KEY_PASTE_REJECTED;
	}

	// With VT input, Windows encodes keypad keys in CSI or SS3
	// sequences. ncurses normally translates them itself.
	static int SpecialKey (std::string_view parameters, int key)
	{
		if (key == '~')
		{
			if (parameters == "1" || parameters == "7") return KEY_HOME;
			if (parameters == "2") return KEY_IC;
			if (parameters == "3") return KEY_DC;
			if (parameters == "4" || parameters == "8") return KEY_END;
			if (parameters == "5") return KEY_PPAGE;
			if (parameters == "6") return KEY_NPAGE;
			constexpr std::array<std::string_view, 12> codes
				= { "11", "12", "13", "14", "15", "17", "18", "19", "20", "21", "23", "24" };
			for (std::size_t i = 0; i < codes.size (); ++i)
				if (parameters == codes[i]) return KEY_F1 + static_cast<int> (i);
			return KEY_NONE;
		}
		if (!parameters.empty () && parameters != "1") return KEY_NONE;
		switch (key)
		{
		case 'A': return KEY_UP;
		case 'B': return KEY_DOWN;
		case 'C': return KEY_RIGHT;
		case 'D': return KEY_LEFT;
		case 'H': return KEY_HOME;
		case 'F': return KEY_END;
		case 'Z': return KEY_BTAB;
		case 'P': return KEY_F1;
		case 'Q': return KEY_F2;
		case 'R': return KEY_F3;
		case 'S': return KEY_F4;
		default: return KEY_NONE;
		}
	}

	// SGR button presses use one-based x/y. Ignore releases, motion,
	// modifiers, horizontal scrolling and all unsupported buttons.
	int MouseReport (std::string_view parameters, int height, int width)
	{
		if (!m_Mouse || !parameters.starts_with ('<')) return KEY_NONE;
		const char * next = parameters.data () + 1;
		const char * end = parameters.data () + parameters.size ();
		auto number = [&] (int & value, bool last)
		{
			if (next == end || *next < '0' || *next > '9') return false;
			const auto [ptr, error] = std::from_chars (next, end, value);
			if (error != std::errc { }) return false;
			if (last) return ptr == end;
			if (ptr == end || *ptr != ';') return false;
			next = ptr + 1;
			return true;
		};
		int button = 0, column = 0, row = 0;
		if (!number (button, false) || !number (column, false) || !number (row, true) || !row || !column)
			return KEY_NONE;
		const auto action = button == 64 ? PointerAction::ScrollUp
			: button == 65				 ? PointerAction::ScrollDown
										 : PointerAction::Select;
		if (button != 0 && action == PointerAction::Select) return KEY_NONE;
		if (Pointer ({ row - 1, column - 1, action }, height, width) != KEY_POINTER) return KEY_NONE;
		const auto now = std::chrono::steady_clock::now ();
		if (action == PointerAction::Select && m_LastClick.row == m_Pointer.row
			&& m_LastClick.column == m_Pointer.column && now - m_ClickTime <= std::chrono::milliseconds (300))
			m_Pointer.action = PointerAction::Activate;
		m_LastClick = m_Pointer.action == PointerAction::Select ? m_Pointer : PointerEvent { };
		m_ClickTime = now;
		return KEY_POINTER;
	}

	int m_Deferred = KEY_NONE;
	bool m_MetaContinuation = false, m_FlushedEscape = false, m_BellTerminated = false;
	int m_DiscardUtf8 = 0;
	Prefix m_Prefix = Prefix::None;
	std::array<char, 32> m_Parameters { };
	std::size_t m_Length = 0;
	std::uint64_t m_Depth = 0;
	std::array<char, text::PromptBuffer::Limit> m_Paste { };
	std::size_t m_Used = 0;
	bool m_Rejected = false, m_Ready = false;
	bool m_Mouse = false;
	PointerEvent m_Pointer, m_LastClick;
	std::chrono::steady_clock::time_point m_ClickTime { };
};
}

#endif // OPENI2PD_TUI_TERMINAL_INPUT_H
