/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tui terminal.
 *
 * Exercises the shared input decoder, text limits, key codes, colors
 * and presentation helpers without opening a native console.
 *
 */

#include <cassert>
#include <climits>
#include <clocale>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>

#include "Branding.h"
#include "Dashboard.h"
#include "Preferences.h"
#include "ProgressWatch.h"
#include "Terminal.h"
#include "TerminalInput.h"
#include "TerminalText.h"
#include "Theme.h"
#include "TuiProtocol.h"

using namespace i2p::tui::terminal;

static void WriteEnvironment (const char * name, const char * value)
{
#ifdef _WIN32
	assert (_putenv_s (name, value ? value : "") == 0);
#else
	assert ((value ? setenv (name, value, 1) : unsetenv (name)) == 0);
#endif
}

class EnvironmentGuard
{
public:
	explicit EnvironmentGuard (const char * name) : m_Name (name)
	{
#ifdef _MSC_VER
		char * raw = nullptr;
		std::size_t length = 0;
		if (_dupenv_s (&raw, &length, m_Name) == 0 && raw)
		{
			m_WasSet = true;
			m_Value = raw;
		}
		std::free (raw);
#else
		if (const auto * value = std::getenv (m_Name))
		{
			m_WasSet = true;
			m_Value = value;
		}
#endif
	}
	~EnvironmentGuard () { WriteEnvironment (m_Name, m_WasSet ? m_Value.c_str () : nullptr); }
	EnvironmentGuard (const EnvironmentGuard &) = delete;
	EnvironmentGuard & operator= (const EnvironmentGuard &) = delete;

private:
	const char * m_Name;
	bool m_WasSet = false;
	std::string m_Value;
};

// Deterministic terminal capabilities for Theme::Init. The production
// overload still uses the platform terminal wrappers; this fake only
// records pair requests and injects allocation failures.
struct FakeThemeTerminal
{
	bool hasColors = true;
	bool startColor = true;
	bool defaultColors = false;
	bool extendedPairs = false;
	int colors = 8;
	int pairs = 64;
	int rejectFirstAttempts = 0;
	int rejectPair = 0;
	bool rejectExtended = false;

	int hasColorsCalls = 0;
	int startColorCalls = 0;
	int defaultColorCalls = 0;
	int attempts = 0;
	int extendedAttempts = 0;
	int successfulPairs = 0;
	bool sawDefaultForeground = false;
	bool sawDefaultBackground = false;
	int firstForeground = 0;
	int firstBackground = 0;

	bool HasColors ()
	{
		++hasColorsCalls;
		return hasColors;
	}
	bool StartColor ()
	{
		++startColorCalls;
		return startColor;
	}
	int ColorCount () const { return colors; }
	int ColorPairCount () const { return pairs; }
	bool UseDefaultColors ()
	{
		++defaultColorCalls;
		return defaultColors;
	}
	bool SupportsExtendedPairs () const { return extendedPairs; }
	bool InitPair (int pair, int foreground, int background)
	{
		return Allocate (false, pair, foreground, background);
	}
	bool InitExtendedPair (int pair, int foreground, int background)
	{
		return Allocate (true, pair, foreground, background);
	}

private:
	bool Allocate (bool extended, int pair, int foreground, int background)
	{
		++attempts;
		if (extended) ++extendedAttempts;
		if (extended && rejectExtended) return false;
		if (attempts <= rejectFirstAttempts) return false;
		if (rejectPair && pair == rejectPair) return false;
		if (!successfulPairs)
		{
			firstForeground = foreground;
			firstBackground = background;
		}
		++successfulPairs;
		if (foreground == COLOR_DEFAULT) sawDefaultForeground = true;
		if (background == COLOR_DEFAULT) sawDefaultBackground = true;
		return true;
	}
};

static void TestColorFgbgParsing ()
{
	using i2p::tui::theme_detail::IsLightBackground;
	using i2p::tui::theme_detail::ParseColorFgbgBackground;

	const auto light = ParseColorFgbgBackground ("0;15");
	assert (light && *light == 15);
	assert (IsLightBackground (*light));

	const auto dark = ParseColorFgbgBackground ("15;0");
	assert (dark && *dark == 0);
	assert (!IsLightBackground (*dark));

	const auto sequence = ParseColorFgbgBackground ("1;2:3;15");
	assert (sequence && *sequence == 15);
	const auto lastPair = ParseColorFgbgBackground ("0;15:15;0");
	assert (lastPair && *lastPair == 0);
	const auto highestIndex = ParseColorFgbgBackground ("0;255");
	assert (highestIndex && *highestIndex == 255);

	const std::string_view malformed[] = { "", "15", ";15", "0;", "0;;15", "0;15;2", "0;15:", ":0;15", "0;15:2",
		"0;15::2;3", "fg0;15", "0;15tail", " 0;15", "0;15 ", "256;15", "0;256", "999999999999999999999999;15" };
	for (const auto value : malformed) assert (!ParseColorFgbgBackground (value));
}

static void TestKeys ()
{
	static_assert (AdvanceScroll (7, 1) == 8);
	static_assert (AdvanceScroll (7, 10) == 17);
	static_assert (AdvanceScroll (INT_MAX - 9, 10) == INT_MAX);
	static_assert (AdvanceScroll (INT_MAX, 1) == INT_MAX);
	static_assert (AdvanceScroll (INT_MAX, 10) == INT_MAX);

	static_assert (KEY_NONE < 0);
	static_assert (KEY_CTRL_C == 3);

	constexpr int keys[] = { KEY_RESIZE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_PPAGE, KEY_NPAGE,
		KEY_ENTER, KEY_BACKSPACE, KEY_DC, KEY_IC, KEY_BTAB, KEY_POINTER, KEY_MARK, KEY_PASTE, KEY_PASTE_REJECTED, KEY_F1,
		KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12 };
	constexpr size_t count = sizeof (keys) / sizeof (keys[0]);
	for (size_t i = 0; i < count; ++i)
	{
		// Special keys must not collide with a printable byte.
		assert (keys[i] > 0xFF);
		for (size_t j = i + 1; j < count; ++j) assert (keys[i] != keys[j]);
	}
	assert (KEY_F12 > KEY_F1);
}

// A single sequence must not leak any earlier byte as an action.
static int FeedSequence (input::Decoder & decoder, std::string_view sequence)
{
	int event = KEY_NONE;
	for (const char byte : sequence)
	{
		assert (event == KEY_NONE);
		event = decoder.Feed (static_cast<unsigned char> (byte), 24, 80);
	}
	return event;
}

static void TestEditorKeys ()
{
	input::Utf16 utf16;
	assert (utf16.Feed (0x4E2D) == 0x4E2D);
	assert (utf16.Feed (0xD83D) == input::Utf16::Pending);
	assert (utf16.Feed (0xDE00) == 0x1F600);
	assert (utf16.Feed (0xDBFF) == input::Utf16::Pending);
	assert (utf16.Feed (0xDFFF) == 0x10FFFF);
	assert (utf16.Feed (0xDC00) == input::Utf16::Invalid);
	assert (utf16.Feed (0xD800) == input::Utf16::Pending);
	assert (utf16.Feed ('\r') == input::Utf16::Invalid);
	assert (utf16.Feed (0xDC00) == input::Utf16::Invalid);
	assert (utf16.Feed ('a') == 'a');
	assert (utf16.Feed ('a', 0) == input::Utf16::Invalid);
	assert (utf16.Feed (0xD83D, 2) == input::Utf16::Invalid);
	assert (utf16.Feed (0xDE00) == input::Utf16::Invalid);
	assert (utf16.Feed (0xD83D) == input::Utf16::Pending);
	assert (utf16.Feed (0xDE00, 2) == input::Utf16::Invalid);
	assert (utf16.Feed (0xDE00) == input::Utf16::Invalid);
	assert (utf16.Feed ('b', 2) == 'b');

	static_assert (input::MetaLetter ('X', 0, true, false, false) == 'x');
	static_assert (input::MetaLetter ('X', 0, true, false, true) == 'X');
	static_assert (input::MetaLetter ('B', 'f', true, false, false) == 'f');
	static_assert (input::MetaLetter ('Q', '@', true, true, false) == KEY_NONE);
	static_assert (input::MetaLetter ('Q', 0x00F1, true, false, false) == KEY_NONE);
	static_assert (input::MetaLetter ('X', 'x', false, false, false) == KEY_NONE);

	input::Decoder decoder;
	assert (decoder.Feed (0, 24, 80) == KEY_MARK);
	for (int key : { 8, 127, KEY_BACKSPACE, 24, KEY_CTRL_C, 19, 17, KEY_BTAB, KEY_F12 })
		assert (decoder.Feed (key, 24, 80) == key);
	assert (FeedSequence (decoder, "\x1b") == KEY_NONE);
	assert (decoder.AwaitingEscape () && decoder.FlushEscape () == 27);
	assert (decoder.FlushEscape () == KEY_NONE);
	assert (FeedSequence (decoder, "\x1bx") == 27);
	assert (!decoder.IsMetaContinuation ());
	assert (decoder.BeginRead () == 'x' && decoder.IsMetaContinuation ());
	assert (decoder.BeginRead () == KEY_NONE && !decoder.IsMetaContinuation ());
	assert (FeedSequence (decoder, "\x1bO") == KEY_NONE);
	assert (decoder.FlushEscape () == 27 && decoder.BeginRead () == 'O');
	assert (FeedSequence (decoder, "\x1b[A") == KEY_UP);
	assert (FeedSequence (decoder, "\x1bOD") == KEY_LEFT);
	assert (FeedSequence (decoder, "\x1b[3~") == KEY_DC);
	assert (FeedSequence (decoder, "\x1b[6~") == KEY_NPAGE);
	assert (FeedSequence (decoder, "\x1b[Z") == KEY_BTAB);
	assert (FeedSequence (decoder, "\x1bOP") == KEY_F1);
	assert (FeedSequence (decoder, "\x1b[24~") == KEY_F12);
	assert (FeedSequence (decoder, "\x1b[99~") == KEY_NONE);
	assert (FeedSequence (decoder, std::string ("\x1b[") + std::string (60, '1') + "q") == KEY_NONE);
	assert (FeedSequence (decoder, "r") == 'r');
}

static void TestDiscardedSequences ()
{
	input::Decoder decoder;
	decoder.SetMouse (true);
	for (const auto sequence : { "\x1b[MqX!", "\x1b[[A", "\x1b(0", "\x1b[12\rq", "\x1b[999;1~",
			 "\x1b[S", "\x1b[1P", "\x1bO21~", "\x1bO1Q",
			 "\x1b]0;:quit\r\x07", "\x1bPq\x07y\r\x1b\\", "\x1bXq\x1b\\", "\x1b^s\x1b\\", "\x1b_y\x1b\\",
			 "\x1b\xC3\xB1", "\x1b\xF0\x9F\x98\x80" })
	{
		assert (FeedSequence (decoder, sequence) == KEY_NONE);
		assert (decoder.BeginRead () == KEY_NONE && !decoder.IsMetaContinuation ());
		assert (FeedSequence (decoder, "r") == 'r');
	}
	assert (FeedSequence (decoder, "\x1b]0;") == KEY_NONE);
	assert (decoder.Feed (KEY_RESIZE, 24, 80) == KEY_RESIZE);
	assert (decoder.Pointer ({ 0, 0 }, 24, 80) == KEY_NONE);
	assert (decoder.BeginRead () == KEY_NONE && decoder.FlushEscape () == KEY_NONE);
	assert (FeedSequence (decoder, "q\r\x1b\\") == KEY_NONE);
	assert (FeedSequence (decoder, "\x1b\xE4") == KEY_NONE);
	assert (decoder.Feed (KEY_RESIZE, 24, 80) == KEY_RESIZE);
	assert (FeedSequence (decoder, "\xB8\xAD") == KEY_NONE);
	assert (FeedSequence (decoder, "r") == 'r');
	for (const int introducer : { ']', 'P', 'X', '^', '_' })
	{
		// Expiring Escape cannot turn a delayed title or reply
		// into a new series of keyboard actions.
		assert (decoder.Feed (27, 24, 80) == KEY_NONE && decoder.FlushEscape () == 27);
		assert (decoder.BeginRead (true) == KEY_RESIZE);
		assert (decoder.Feed (introducer, 24, 80) == KEY_NONE);
		assert (FeedSequence (decoder, "q\r\x18\x1Ayes\r") == KEY_NONE);
		assert (decoder.BeginRead () == KEY_NONE);
		assert (decoder.Feed (KEY_CTRL_C, 24, 80) == KEY_PASTE_REJECTED);
		assert (decoder.BeginRead () == KEY_NONE && !decoder.IsMetaContinuation ());
		assert (FeedSequence (decoder, "r") == 'r');
	}
}

static void TestNativeRepeats ()
{
	input::Decoder decoder;
	assert (decoder.RepeatText ('0', 2) == KEY_PASTE);
	const auto value = decoder.TakePaste ();
	assert (value == "00" && decoder.TakePaste ().empty ());
	assert (decoder.BeginRead () == KEY_NONE);
	assert (decoder.RepeatText ('q', 2) == KEY_PASTE);
	assert (decoder.BeginRead () == KEY_NONE && decoder.TakePaste ().empty ());
	assert (decoder.RepeatText (0x4E2D, 2) == KEY_PASTE);
	assert (decoder.TakePaste () == "\xE4\xB8\xAD\xE4\xB8\xAD");
	assert (decoder.BeginRead () == KEY_NONE);
	for (const auto scalar : { 0u, 13u, 27u, 127u, 0xD800u, 0x202Eu, 0x110000u })
	{
		assert (decoder.RepeatText (scalar, 2) == KEY_PASTE_REJECTED);
		assert (decoder.TakePaste ().empty () && decoder.BeginRead () == KEY_NONE);
	}
	assert (decoder.RepeatText ('x', 0) == KEY_PASTE_REJECTED);
	assert (decoder.RepeatText ('x', UINT16_MAX) == KEY_PASTE_REJECTED);
	assert (decoder.RepeatText ('x', 4096) == KEY_PASTE);
	assert (decoder.TakePaste ().size () == text::PromptBuffer::Limit);
	assert (decoder.BeginRead () == KEY_NONE);
	assert (decoder.RepeatText (0x4E2D, 1366) == KEY_PASTE_REJECTED);

	assert (decoder.Feed (27, 24, 80) == KEY_NONE && decoder.FlushEscape () == 27);
	assert (decoder.RepeatText (']', 2) == KEY_NONE);
	assert (FeedSequence (decoder, "q\r\x07") == KEY_NONE);
	assert (FeedSequence (decoder, "r") == 'r');
	decoder.InterruptedEscape ();
	assert (decoder.Feed (KEY_PASTE_REJECTED, 24, 80) == KEY_PASTE_REJECTED);
	assert (decoder.BeginRead () == KEY_NONE && decoder.FlushEscape () == KEY_NONE);
	assert (FeedSequence (decoder, "[200~q") == KEY_NONE);
	decoder.InterruptedEscape ();
	assert (decoder.Feed (KEY_PASTE_REJECTED, 24, 80) == KEY_NONE);
	assert (FeedSequence (decoder, "[201~") == KEY_PASTE_REJECTED);
	assert (decoder.BeginRead () == KEY_NONE && decoder.FlushEscape () == KEY_NONE);
	assert (FeedSequence (decoder, "r") == 'r');
	assert (FeedSequence (decoder, "\x1b[2") == KEY_NONE);
	assert (decoder.RepeatText ('0', 2) == KEY_NONE);
	assert (FeedSequence (decoder, "~1") == KEY_NONE);
	assert (decoder.RepeatText ('0', 2) == KEY_NONE);
	assert (decoder.BeginRead (true) == KEY_RESIZE);
	assert (FeedSequence (decoder, "\x1b[201~") == KEY_PASTE);
	assert (decoder.TakePaste () == "100");
	assert (decoder.BeginRead () == KEY_NONE);
	assert (FeedSequence (decoder, "\x1b[200~a") == KEY_NONE);
	assert (decoder.RepeatText ('b', 4096) == KEY_NONE);
	assert (FeedSequence (decoder, "yes\r\x1b[201~") == KEY_PASTE_REJECTED);
	assert (decoder.TakePaste ().empty ());
	assert (FeedSequence (decoder, "\x1b]title\x1b[2") == KEY_NONE);
	assert (decoder.RepeatText ('0', 2) == KEY_NONE);
	assert (FeedSequence (decoder, "~\x03q\r\x1b[201~") == KEY_PASTE_REJECTED);
	assert (decoder.BeginRead () == KEY_NONE);
	assert (FeedSequence (decoder, "\x1b[") == KEY_NONE);
	assert (decoder.RepeatText ('1', UINT16_MAX) == KEY_NONE);
	assert (FeedSequence (decoder, "~") == KEY_NONE);
	assert (FeedSequence (decoder, "r") == 'r');
}

static void TestPointer ()
{
	input::Decoder decoder;
	assert (!decoder.MouseEnabled ());
	assert (decoder.Pointer ({ 0, 0 }, 24, 80) == KEY_NONE);
	assert (FeedSequence (decoder, "\x1b[<0;1;1M") == KEY_NONE);
	decoder.SetMouse (true);
	assert (decoder.Pointer ({ 33, 99, PointerAction::Activate }, 24, 80, 10, 20) == KEY_POINTER);
	auto event = decoder.LastPointer ();
	assert (event.row == 23 && event.column == 79 && event.action == PointerAction::Activate);
	assert (decoder.BeginRead () == KEY_NONE && decoder.LastPointer ().row < 0);
	assert (decoder.Pointer ({ 9, 20 }, 24, 80, 10, 20) == KEY_NONE);
	assert (decoder.Pointer ({ 10, 19 }, 24, 80, 10, 20) == KEY_NONE);
	assert (decoder.Pointer ({ 10, 100 }, 24, 80, 10, 20) == KEY_NONE);
	assert (decoder.Pointer ({ 34, 20 }, 24, 80, 10, 20) == KEY_NONE);
	assert (decoder.Pointer ({ INT_MIN, INT_MAX }, 24, 80, INT_MIN, 0) == KEY_NONE);
	assert (decoder.Pointer ({ 0, 0 }, 0, 0) == KEY_NONE);
	assert (FeedSequence (decoder, "\x1b[<0;80;24M") == KEY_POINTER);
	event = decoder.LastPointer ();
	assert (event.row == 23 && event.column == 79 && event.action == PointerAction::Select);
	assert (FeedSequence (decoder, "\x1b[<64;1;1M") == KEY_POINTER);
	event = decoder.LastPointer ();
	assert (event.row == 0 && event.column == 0 && event.action == PointerAction::ScrollUp);
	assert (FeedSequence (decoder, "\x1b[<65;4;3M") == KEY_POINTER);
	assert (decoder.LastPointer ().action == PointerAction::ScrollDown);
	for (const auto invalid : { "\x1b[<0;1;1m", "\x1b[<32;1;1M", "\x1b[<1;1;1M", "\x1b[<4;1;1M", "\x1b[<-0;1;1M",
			 "\x1b[<0;81;24M", "\x1b[<0;80;25M", "\x1b[<0;0;1M", "\x1b[<0;1;1;1M", "\x1b[<0;4294967296;1M" })
	{
		assert (decoder.BeginRead () == KEY_NONE);
		assert (FeedSequence (decoder, invalid) == KEY_NONE && decoder.LastPointer ().row < 0);
	}
	decoder.SetMouse (false);
	assert (decoder.Pointer ({ 0, 0 }, 24, 80) == KEY_NONE);
}

static void TestBracketedPaste ()
{
	static_assert (input::SupportsBracketedPaste ("xterm-256color"));
	static_assert (input::SupportsBracketedPaste ("screen.xterm-256color"));
	static_assert (input::SupportsBracketedPaste ("tmux"));
	static_assert (input::SupportsBracketedPaste ("st-256color"));
	static_assert (input::SupportsBracketedPaste ("vte-256color"));
	static_assert (input::SupportsBracketedPaste ("konsole-256color"));
	static_assert (input::SupportsBracketedPaste ("ghostty"));
	static_assert (input::SupportsBracketedPaste ("rio"));
	static_assert (!input::SupportsBracketedPaste ("linux", "xterm", true));
	static_assert (input::SupportsBracketedPaste ("unknown", "iTerm.app", false));
	static_assert (input::SupportsBracketedPaste ("unknown", "", true));
	static_assert (!input::SupportsBracketedPaste ("dumb"));
	static_assert (!input::SupportsBracketedPaste ("dumb", "xterm", true));
	static_assert (!input::SupportsBracketedPaste ("xtermish"));
	static_assert (!input::SupportsBracketedPaste ("unknown"));

	input::Decoder decoder;
	decoder.SetMouse (true);
	const std::string start = "\x1b[200~";
	const std::string finish = "\x1b[201~";
	const std::string sample = "q:s! \xC3\xB1 \xD0\x94 \xE4\xB8\xAD \xF0\x9F\x98\x80";
	assert (text::IsPromptText (sample) && text::IsPromptText (""));
	assert (!text::IsPromptText ("yes\r\n") && !text::IsPromptText ("\x80"));
	assert (FeedSequence (decoder, start + sample + finish) == KEY_PASTE);
	assert (decoder.TakePaste () == sample && decoder.TakePaste ().empty ());
	// A delayed opener cannot leak the payload even if the native
	// Escape timer already expired or a resize interrupted the frame.
	assert (decoder.Feed (27, 24, 80) == KEY_NONE && decoder.FlushEscape () == 27);
	assert (decoder.BeginRead () == KEY_NONE);
	assert (decoder.Feed (KEY_RESIZE, 24, 80) == KEY_RESIZE);
	assert (FeedSequence (decoder, "[200~q\ry" + finish) == KEY_PASTE_REJECTED);
	assert (FeedSequence (decoder, "\x1b]title" + start + "\x07q\r" + finish) == KEY_PASTE_REJECTED);

	// Split a UTF-8 scalar and the closing sequence over several
	// reads. A resize is visible, the text and pointer are not.
	assert (FeedSequence (decoder, start + "\xE4") == KEY_NONE);
	assert (decoder.BeginRead () == KEY_NONE && decoder.TakePaste ().empty ());
	assert (decoder.BeginRead (true) == KEY_RESIZE && decoder.TakePaste ().empty ());
	assert (decoder.Feed (KEY_RESIZE, 6, 40) == KEY_RESIZE);
	assert (decoder.Pointer ({ 1, 2 }, 6, 40) == KEY_NONE);
	assert (FeedSequence (decoder, "\xB8\xAD\x1b") == KEY_NONE);
	assert (!decoder.AwaitingEscape () && decoder.FlushEscape () == KEY_NONE);
	assert (decoder.BeginRead () == KEY_NONE);
	assert (FeedSequence (decoder, "[201~") == KEY_PASTE);
	assert (decoder.TakePaste () == "\xE4\xB8\xAD");

	const std::string full (text::PromptBuffer::Limit, 'a');
	assert (FeedSequence (decoder, start + full + finish) == KEY_PASTE);
	assert (decoder.TakePaste () == full);
	const std::string invalid[] = { "", "\nq", "yes\r\nS", "q\t", "\x03", "\x18\x03", "\x7F", "\xC2\x85",
		"\xE2\x80\xA8", "\xE2\x80\xAE", "\xE4\xB8", std::string ("a\0b", 3), "\x1b[<0;1;1M", "\x1b[A",
		start + "nested" + finish + "yes\r", full + "yes" };
	for (const auto & value : invalid)
	{
		assert (FeedSequence (decoder, start + value + finish) == KEY_PASTE_REJECTED);
		assert (decoder.TakePaste ().empty () && decoder.BeginRead () == KEY_NONE);
		assert (FeedSequence (decoder, "r") == 'r');
	}
	assert (FeedSequence (decoder, start) == KEY_NONE);
	assert (decoder.Feed (KEY_ENTER, 24, 80) == KEY_NONE);
	assert (FeedSequence (decoder, "yes" + finish) == KEY_PASTE_REJECTED);
	assert (FeedSequence (decoder, start + "prefix") == KEY_NONE);
	decoder.InvalidUnit ();
	assert (FeedSequence (decoder, "suffix" + finish) == KEY_PASTE_REJECTED);
	assert (FeedSequence (decoder, start + "yes") == KEY_NONE);
	assert (decoder.Feed (KEY_PASTE_REJECTED, 24, 80) == KEY_NONE);
	assert (FeedSequence (decoder, finish) == KEY_PASTE_REJECTED);
	assert (decoder.TakePaste ().empty ());
	assert (FeedSequence (decoder, start + "accepted" + finish) == KEY_PASTE);
	// Ignoring an event in normal mode cannot replay it in a prompt.
	assert (decoder.BeginRead () == KEY_NONE && decoder.TakePaste ().empty ());
	assert (FeedSequence (decoder, start + "accepted" + finish) == KEY_PASTE);
	assert (decoder.BeginRead (true) == KEY_RESIZE && decoder.TakePaste ().empty ());
	assert (FeedSequence (decoder, start + "interrupted") == KEY_NONE);
	decoder.Reset ();
	assert (decoder.TakePaste ().empty () && !decoder.MouseEnabled ());
	assert (FeedSequence (decoder, "r") == 'r');
}

static void TestStaleInput ()
{
	input::Decoder decoder;
	assert (FeedSequence (decoder, "\x1b[200~yes\x1b[201~") == KEY_PASTE);
	assert (decoder.DiscardForResize (KEY_PASTE) == KEY_RESIZE && decoder.TakePaste ().empty ());
	assert (decoder.BeginRead (true) == KEY_RESIZE);
	assert (decoder.BeginRead () == KEY_PASTE_REJECTED && !decoder.IsMetaContinuation ());
	assert (decoder.BeginRead () == KEY_NONE);
	assert (FeedSequence (decoder, "\x1bx") == 27);
	assert (decoder.DiscardForResize (27) == KEY_RESIZE);
	assert (decoder.BeginRead () == KEY_PASTE_REJECTED && !decoder.IsMetaContinuation ());
	assert (decoder.BeginRead () == KEY_NONE);
	for (int key : { KEY_NONE, KEY_POINTER, KEY_RESIZE })
	{
		assert (decoder.DiscardForResize (key) == KEY_RESIZE);
		assert (decoder.BeginRead () == KEY_NONE);
	}
}

static void TestAttributes ()
{
	static_assert (ATTR_NORMAL == 0);
	static_assert (ATTR_BOLD == (1 << 0));
	static_assert (ATTR_DIM == (1 << 1));
	static_assert (ATTR_UNDERLINE == (1 << 2));
	static_assert (ATTR_REVERSE == (1 << 3));

	assert ((ATTR_BOLD & ATTR_DIM) == 0);
	assert ((ATTR_BOLD | ATTR_DIM) != ATTR_BOLD);
	assert ((ATTR_BOLD | ATTR_DIM | ATTR_UNDERLINE | ATTR_REVERSE) == 0x0F);

	static_assert (PAIR_SHIFT == 16);
	static_assert (PAIR_MASK == 0xFF);
	static_assert (MAX_PAIR == 255);

	assert (ColorPair (0) == 0);
	assert (ColorPair (1) == (1 << PAIR_SHIFT));
	assert (ColorPair (MAX_PAIR) == (MAX_PAIR << PAIR_SHIFT));
	// Only the low byte is part of the pair field.
	assert (ColorPair (MAX_PAIR + 1) == ColorPair (0));
	assert (ColorPair (-1) == ColorPair (MAX_PAIR));

	// Attributes and colours occupy disjoint bits.
	assert ((ATTR_BOLD & ColorPair (1)) == 0);
	assert ((ATTR_REVERSE | ColorPair (2)) == ((1 << 3) | (2 << PAIR_SHIFT)));

	static_assert (COLOR_DEFAULT == -1);
	assert (COLOR_BLACK == 0 && COLOR_RED == 1 && COLOR_GREEN == 2 && COLOR_YELLOW == 3);
	assert (COLOR_BLUE == 4 && COLOR_MAGENTA == 5 && COLOR_CYAN == 6 && COLOR_WHITE == 7);
}

static void TestThemeRoles ()
{
	using i2p::tui::ThemeRole;
	using namespace i2p::tui::theme_detail;
	static_assert (ThemeRole::Verified == ThemeRole::Success);
	static_assert (ThemeRole::Encrypted == ThemeRole::Primary);
	static_assert (ThemeRole::Unverified == ThemeRole::Warning);
	static_assert (ThemeRole::Focus != ThemeRole::SelectedTab);
	static_assert (ThemeRole::Selection != ThemeRole::SelectedRow);
	static_assert (static_cast<std::size_t> (ThemeRole::Focus) < static_cast<std::size_t> (ThemeRole::Count));
	static_assert (static_cast<std::size_t> (ThemeRole::Selection) < static_cast<std::size_t> (ThemeRole::Count));
	assert (std::string_view (i2p::tui::Theme::RoleName (ThemeRole::Focus)) == "focus");
	assert (std::string_view (i2p::tui::Theme::RoleName (ThemeRole::Selection)) == "selection");

	const auto lightFocus = SpecFor (ThemeRole::Focus, true);
	assert (lightFocus.foreground.r == LightOnSecondary.r && lightFocus.foreground.g == LightOnSecondary.g
		&& lightFocus.foreground.b == LightOnSecondary.b);
	assert (lightFocus.background.r == LightFocus.r && lightFocus.background.g == LightFocus.g
		&& lightFocus.background.b == LightFocus.b);
	const auto darkFocus = SpecFor (ThemeRole::Focus, false);
	assert (darkFocus.foreground.r == DarkOnSecondary.r && darkFocus.foreground.g == DarkOnSecondary.g
		&& darkFocus.foreground.b == DarkOnSecondary.b);
	assert (darkFocus.background.r == DarkFocus.r && darkFocus.background.g == DarkFocus.g
		&& darkFocus.background.b == DarkFocus.b);
	const auto selection = SpecFor (ThemeRole::Selection, true);
	const auto selectedRow = SpecFor (ThemeRole::SelectedRow, true);
	assert (selection.foreground.r == selectedRow.foreground.r && selection.foreground.g == selectedRow.foreground.g
		&& selection.foreground.b == selectedRow.foreground.b);
	assert (selection.background.r == selectedRow.background.r && selection.background.g == selectedRow.background.g
		&& selection.background.b == selectedRow.background.b);
	assert ((MonoAttributes (ThemeRole::Focus) & (ATTR_BOLD | ATTR_UNDERLINE)) == (ATTR_BOLD | ATTR_UNDERLINE));
	assert ((MonoAttributes (ThemeRole::Selection) & (ATTR_BOLD | ATTR_REVERSE)) == (ATTR_BOLD | ATTR_REVERSE));
	const auto ansi = AnsiFor (ThemeRole::Focus, false, true);
	assert (ansi.foreground != ansi.background);
}

static void TestThemeInitialization ()
{
	using i2p::tui::Theme;
	using i2p::tui::ThemeRole;
	using namespace i2p::tui::theme_detail;
	const auto roleCount = static_cast<std::size_t> (ThemeRole::Count);

	EnvironmentGuard noColorGuard ("NO_COLOR");
	EnvironmentGuard backgroundGuard ("COLORFGBG");
	WriteEnvironment ("NO_COLOR", nullptr);
	WriteEnvironment ("COLORFGBG", nullptr);

	// A theme that has not been initialized is safe to query and stays mono.
	{
		Theme theme;
		assert (!theme.HasColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
		assert (theme.Colors () == 0 && theme.ColorPairs () == 0 && !theme.UsesDefaultColors ());
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (theme.Attributes (role) == MonoAttributes (role));
		}
	}

	// The production backend without an opened console stays monochrome.
	{
		Theme theme;
		assert (!theme.Init ());
		assert (!theme.HasColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
	}

	// Unknown background: dark palette with explicit pairs even when the
	// terminal supports default colours.
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (!theme.LightBackground () && !theme.UsesDefaultColors ());
		assert (!fake.sawDefaultForeground && !fake.sawDefaultBackground);
		assert (std::string_view (theme.CapabilityName ()) == "ansi-8");
	}

	// Invalid COLORFGBG is ignored rather than scavenged for a hint.
	WriteEnvironment ("COLORFGBG", "0;bogus");
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (!theme.LightBackground () && !theme.UsesDefaultColors ());
		assert (!fake.sawDefaultForeground && !fake.sawDefaultBackground);
	}

	// A known light background permits default colours and skips LogInfo's
	// pair so ordinary log lines use the terminal defaults.
	WriteEnvironment ("COLORFGBG", "0;15");
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.LightBackground () && theme.UsesDefaultColors ());
		assert (fake.sawDefaultBackground);
		assert (fake.successfulPairs == static_cast<int> (roleCount) - 1);
		assert (theme.Attributes (ThemeRole::LogInfo) == ATTR_NORMAL);
	}

	// Explicit dark/light themes ignore COLORFGBG and use explicit pairs.
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("dark", fake));
		assert (!theme.LightBackground () && !theme.UsesDefaultColors ());
		assert (!fake.sawDefaultForeground && !fake.sawDefaultBackground);
	}
	WriteEnvironment ("COLORFGBG", "15;0");
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("light", fake));
		assert (theme.LightBackground () && !theme.UsesDefaultColors ());
		assert (!fake.sawDefaultForeground && !fake.sawDefaultBackground);
	}

	// "terminal" opts into default colours and basic eight-colour roles
	// even without a background hint.
	WriteEnvironment ("COLORFGBG", nullptr);
	{
		FakeThemeTerminal fake;
		fake.colors = 256;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("terminal", fake));
		assert (theme.HasColors () && theme.UsesDefaultColors ());
		assert (std::string_view (theme.CapabilityName ()) == "ansi-8");
		assert (fake.sawDefaultBackground);
	}

	// "compact" selects automatic colours, not a separate palette.
	WriteEnvironment ("COLORFGBG", "0;15");
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("compact", fake));
		assert (theme.LightBackground () && theme.UsesDefaultColors ());
		assert (std::string_view (theme.CapabilityName ()) == "ansi-8");
	}

	// Reinitializing clears every role and capability from the previous run.
	WriteEnvironment ("COLORFGBG", nullptr);
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors ());
		assert (((theme.Attributes (ThemeRole::Title) >> PAIR_SHIFT) & PAIR_MASK) != 0);
		assert (!theme.Init ("mono", fake));
		assert (!theme.HasColors () && theme.Colors () == 0 && theme.ColorPairs () == 0);
		assert (!theme.UsesDefaultColors ());
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (theme.Attributes (role) == MonoAttributes (role));
		}
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors ());
	}
}

static void TestThemeModes ()
{
	using i2p::tui::Theme;
	using i2p::tui::ThemeRole;
	using namespace i2p::tui::theme_detail;
	const auto roleCount = static_cast<std::size_t> (ThemeRole::Count);

	EnvironmentGuard noColorGuard ("NO_COLOR");
	EnvironmentGuard backgroundGuard ("COLORFGBG");
	WriteEnvironment ("NO_COLOR", nullptr);
	WriteEnvironment ("COLORFGBG", nullptr);

	// Monochrome denies colour before probing the terminal backend.
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (!theme.Init ("mono", fake));
		assert (fake.hasColorsCalls == 0 && fake.startColorCalls == 0 && fake.defaultColorCalls == 0);
		assert (!theme.HasColors () && theme.Colors () == 0 && theme.ColorPairs () == 0);
		assert (!theme.UsesDefaultColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (theme.Attributes (role) == MonoAttributes (role));
		}
	}

	// Contrast uses explicit high-contrast pairs, bold text and the
	// monochrome cues without dim attributes.
	WriteEnvironment ("COLORFGBG", "0;15");
	{
		FakeThemeTerminal fake;
		fake.defaultColors = true;
		Theme theme;
		assert (theme.Init ("contrast", fake));
		assert (theme.HasColors () && theme.LightBackground () && !theme.UsesDefaultColors ());
		assert (!fake.sawDefaultForeground && !fake.sawDefaultBackground);
		assert (fake.firstForeground == COLOR_BLACK && fake.firstBackground == COLOR_WHITE);
		assert (fake.successfulPairs == static_cast<int> (roleCount));
		assert (std::string_view (theme.CapabilityName ()) == "ansi-8");
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			const int attributes = theme.Attributes (role);
			assert ((attributes & ATTR_BOLD) != 0);
			assert ((attributes & ATTR_DIM) == 0);
			assert (((attributes >> PAIR_SHIFT) & PAIR_MASK) != 0);
		}
		assert ((theme.Attributes (ThemeRole::HeaderBar) & ATTR_REVERSE) != 0);
		assert ((theme.Attributes (ThemeRole::Title) & ATTR_REVERSE) != 0);
		assert ((theme.Attributes (ThemeRole::SelectedTab) & ATTR_REVERSE) != 0);
		assert ((theme.Attributes (ThemeRole::Focus) & ATTR_UNDERLINE) != 0);
		assert ((theme.Attributes (ThemeRole::Focus) & ATTR_REVERSE) == 0);
		assert ((theme.Attributes (ThemeRole::Error) & ATTR_UNDERLINE) != 0);
		assert ((theme.Attributes (ThemeRole::Warning) & ATTR_UNDERLINE) == 0);
		assert ((theme.Attributes (ThemeRole::LogCritical) & ATTR_REVERSE) != 0);
	}

	// Dark contrast reverses the explicit black/white pair polarity.
	WriteEnvironment ("COLORFGBG", "15;0");
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (theme.Init ("contrast", fake));
		assert (!theme.LightBackground ());
		assert (fake.firstForeground == COLOR_WHITE && fake.firstBackground == COLOR_BLACK);
	}

	// Unset and empty NO_COLOR permit colour (the Windows CRT removes an
	// empty variable); any non-empty value disables it.
	WriteEnvironment ("COLORFGBG", nullptr);
	WriteEnvironment ("NO_COLOR", nullptr);
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors () && fake.hasColorsCalls == 1 && fake.startColorCalls == 1);
	}
	WriteEnvironment ("NO_COLOR", "");
	assert (i2p::tui::theme_detail::EnvironmentValue ("NO_COLOR").empty ());
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors () && fake.hasColorsCalls == 1 && fake.startColorCalls == 1);
	}
	for (const char * value : { "0", "1", " " })
	{
		WriteEnvironment ("NO_COLOR", value);
		assert (i2p::tui::theme_detail::EnvironmentValue ("NO_COLOR") == value);
		FakeThemeTerminal fake;
		Theme theme;
		assert (!theme.Init ("auto", fake));
		assert (fake.hasColorsCalls == 0 && fake.startColorCalls == 0 && fake.defaultColorCalls == 0);
		assert (!theme.HasColors () && theme.Colors () == 0 && theme.ColorPairs () == 0);
		assert (!theme.UsesDefaultColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (theme.Attributes (role) == MonoAttributes (role));
		}
	}

	// NO_COLOR overrides contrast colour while preserving its text cues.
	WriteEnvironment ("NO_COLOR", "1");
	{
		FakeThemeTerminal fake;
		Theme theme;
		assert (!theme.Init ("contrast", fake));
		assert (fake.hasColorsCalls == 0 && fake.startColorCalls == 0);
		assert (!theme.HasColors () && !theme.UsesDefaultColors ());
		for (std::size_t index = 0; index < roleCount; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			const int attributes = theme.Attributes (role);
			assert ((attributes & ATTR_BOLD) != 0);
			assert ((attributes & ATTR_DIM) == 0);
			assert (((attributes >> PAIR_SHIFT) & PAIR_MASK) == 0);
		}
	}
}

static void TestThemeCapabilities ()
{
	using i2p::tui::Theme;
	using i2p::tui::ThemeRole;
	using namespace i2p::tui::theme_detail;
	const auto roleCount = static_cast<int> (ThemeRole::Count);
	const auto roleCountSize = static_cast<std::size_t> (ThemeRole::Count);

	EnvironmentGuard noColorGuard ("NO_COLOR");
	EnvironmentGuard backgroundGuard ("COLORFGBG");
	WriteEnvironment ("NO_COLOR", nullptr);
	WriteEnvironment ("COLORFGBG", nullptr);

	// Direct colour uses extended pairs and no palette redefinition.
	{
		FakeThemeTerminal fake;
		fake.colors = 0x1000000;
		fake.extendedPairs = true;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors () && theme.UsesTrueColor ());
		assert (std::string_view (theme.CapabilityName ()) == "direct-color");
		assert (theme.Colors () == 0x1000000 && theme.ColorPairs () == 64);
		assert (fake.extendedAttempts > 0 && fake.successfulPairs == roleCount);
		for (std::size_t index = 0; index < roleCountSize; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (((theme.Attributes (role) >> PAIR_SHIFT) & PAIR_MASK) != 0);
		}
	}

	// A failed direct pair allocation degrades to the xterm-256 cube.
	{
		FakeThemeTerminal fake;
		fake.colors = 0x1000000;
		fake.extendedPairs = true;
		fake.rejectExtended = true;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (!theme.UsesTrueColor () && theme.HasColors ());
		assert (std::string_view (theme.CapabilityName ()) == "xterm-256");
		assert (fake.extendedAttempts > 0 && fake.successfulPairs == roleCount);
	}

	// Direct colour is never selected without backend extended-pair support.
	{
		FakeThemeTerminal fake;
		fake.colors = 0x1000000;
		fake.extendedPairs = false;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (!theme.UsesTrueColor () && std::string_view (theme.CapabilityName ()) == "xterm-256");
		assert (fake.extendedAttempts == 0 && fake.successfulPairs == roleCount);
	}

	// A terminal advertising 256 colours but rejecting the first pass falls
	// back to ANSI-16.
	{
		FakeThemeTerminal fake;
		fake.colors = 256;
		fake.rejectFirstAttempts = roleCount;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (std::string_view (theme.CapabilityName ()) == "ansi-16");
		assert (fake.attempts == roleCount * 2 && fake.successfulPairs == roleCount);
	}

	// ANSI-16 pair failure falls back to ANSI-8.
	{
		FakeThemeTerminal fake;
		fake.colors = 16;
		fake.rejectFirstAttempts = roleCount;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (std::string_view (theme.CapabilityName ()) == "ansi-8");
		assert (fake.attempts == roleCount * 2 && fake.successfulPairs == roleCount);
	}

	// Complete ANSI-8 pair failure falls back to monochrome cues and clears
	// the default-colour flag.
	WriteEnvironment ("COLORFGBG", "0;15");
	{
		FakeThemeTerminal fake;
		fake.colors = 8;
		fake.defaultColors = true;
		fake.rejectFirstAttempts = roleCount;
		Theme theme;
		assert (!theme.Init ("auto", fake));
		assert (!theme.HasColors () && !theme.UsesDefaultColors ());
		assert (std::string_view (theme.CapabilityName ()) == "monochrome");
		for (std::size_t index = 0; index < roleCountSize; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			const int attributes = theme.Attributes (role);
			assert (attributes == MonoAttributes (role));
			assert (((attributes >> PAIR_SHIFT) & PAIR_MASK) == 0);
		}
	}
	WriteEnvironment ("COLORFGBG", nullptr);

	// Fewer than eight colours is monochrome and does not probe defaults.
	{
		FakeThemeTerminal fake;
		fake.colors = 4;
		fake.defaultColors = true;
		Theme theme;
		assert (!theme.Init ("auto", fake));
		assert (!theme.HasColors () && !theme.UsesDefaultColors ());
		assert (fake.defaultColorCalls == 0);
		for (std::size_t index = 0; index < roleCountSize; ++index)
		{
			const auto role = static_cast<ThemeRole> (index);
			assert (theme.Attributes (role) == MonoAttributes (role));
		}
	}

	// Colour and start_color failures stay monochrome.
	{
		FakeThemeTerminal fake;
		fake.hasColors = false;
		Theme theme;
		assert (!theme.Init ("auto", fake));
		assert (fake.hasColorsCalls == 1 && fake.startColorCalls == 0 && fake.defaultColorCalls == 0);
		assert (!theme.HasColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
	}
	{
		FakeThemeTerminal fake;
		fake.startColor = false;
		Theme theme;
		assert (!theme.Init ("auto", fake));
		assert (fake.startColorCalls == 1 && fake.defaultColorCalls == 0);
		assert (!theme.HasColors () && std::string_view (theme.CapabilityName ()) == "monochrome");
	}

	// Pair allocation stops at COLOR_PAIRS - 1; later roles keep monochrome
	// attributes.
	{
		FakeThemeTerminal fake;
		fake.pairs = 4;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors () && fake.successfulPairs == 3);
		assert (((theme.Attributes (ThemeRole::HeaderBar) >> PAIR_SHIFT) & PAIR_MASK) == 1);
		assert (((theme.Attributes (ThemeRole::Title) >> PAIR_SHIFT) & PAIR_MASK) == 2);
		assert (((theme.Attributes (ThemeRole::StatusBar) >> PAIR_SHIFT) & PAIR_MASK) == 3);
		assert (theme.Attributes (ThemeRole::SelectedRow) == MonoAttributes (ThemeRole::SelectedRow));
	}

	// A rejected later pair leaves earlier roles coloured and degrades the
	// remaining roles individually.
	{
		FakeThemeTerminal fake;
		fake.rejectPair = 2;
		Theme theme;
		assert (theme.Init ("auto", fake));
		assert (theme.HasColors () && fake.successfulPairs == 1);
		assert (((theme.Attributes (ThemeRole::HeaderBar) >> PAIR_SHIFT) & PAIR_MASK) == 1);
		assert (theme.Attributes (ThemeRole::Title) == MonoAttributes (ThemeRole::Title));
	}
}

static void TestBranding ()
{
	using namespace i2p::tui;
	assert (branding::ProductName == "openi2pd");
	assert (branding::BrandStatement == "Private routing for the I2P network.");
	assert (branding::BrandStatement.size () <= 40);
	assert (branding::Logo (true, false) == branding::AsciiLogo);
	assert (branding::Logo (true, true) == branding::CompactAscii);
	assert (branding::Logo (false, false) == branding::UnicodeLogo);
	assert (branding::Logo (false, true) == branding::CompactUnicode);

	// These literals mirror assets/branding/terminal/*.txt, which end in a
	// newline; the embedded marks omit it because the console splits and
	// counts lines from newline separators itself.
	assert (branding::AsciiLogo
		== ".-------------.\n"
		   "|  .-------.  |\n"
		   "|  |   o   |  |\n"
		   "|  '-------'  |\n"
		   "'-------------'\n"
		   "   openi2pd");
	assert (branding::UnicodeLogo
		== "╭─────────────╮\n"
		   "│  ╭───────╮  │\n"
		   "│  │   ●   │  │\n"
		   "│  ╰───────╯  │\n"
		   "╰─────────────╯\n"
		   "   openi2pd");
	assert (branding::CompactAscii == "[o] openi2pd");
	assert (branding::CompactUnicode == "◆ openi2pd");

	auto checkAscii = [] (std::string_view mark, int expectedLines, int expectedColumns)
	{
		assert (!mark.empty () && mark.find ("openi2pd") != mark.npos);
		assert (mark.find ('\x1b') == mark.npos && mark.find ('?') == mark.npos);
		int lines = 1, columns = 0, widest = 0;
		for (const unsigned char byte : mark)
		{
			if (byte == '\n')
			{
				if (columns > widest) widest = columns;
				columns = 0;
				++lines;
				continue;
			}
			assert (byte >= 0x20 && byte <= 0x7E);
			++columns;
		}
		if (columns > widest) widest = columns;
		assert (lines == branding::LineCount (mark));
		assert (lines == expectedLines && widest == expectedColumns);
		// Both marks fit the 40x6 minimum and 80x25 default layouts.
		assert (widest <= 40 && lines <= 6 && widest <= 80 && lines <= 25);
	};
	checkAscii (branding::AsciiLogo, 6, 15);
	checkAscii (branding::CompactAscii, 1, 12);

	auto checkUnicode = [] (std::string_view mark, int expectedLines, int expectedColumns)
	{
		assert (!mark.empty () && mark.find ("openi2pd") != mark.npos);
		assert (mark.find ('\x1b') == mark.npos);
		int lines = 1, columns = 0, widest = 0;
		for (size_t offset = 0; offset < mark.size ();)
		{
			if (mark[offset] == '\n')
			{
				if (columns > widest) widest = columns;
				columns = 0;
				++lines;
				++offset;
				continue;
			}
			const auto unit = terminal::text::Decode (mark, offset);
			assert (terminal::text::Width (unit.codePoint) == 1);
			assert (!terminal::text::IsRegionalIndicator (unit.codePoint));
			assert (!(unit.codePoint >= 0x1F000 && unit.codePoint <= 0x1FAFF));
			++columns;
			offset += unit.length;
		}
		if (columns > widest) widest = columns;
		assert (lines == branding::LineCount (mark));
		assert (lines == expectedLines && widest == expectedColumns);
		// Both marks fit the 40x6 minimum and 80x25 default layouts.
		assert (widest <= 40 && lines <= 6 && widest <= 80 && lines <= 25);
	};
	checkUnicode (branding::UnicodeLogo, 6, 15);
	checkUnicode (branding::CompactUnicode, 1, 10);
}

static void TestAsciiMode ()
{
	using i2p::tui::ui::Preferences;
	Preferences preferences;
	assert (!preferences.ascii);
	assert (i2p::tui::branding::Logo (preferences.ascii, false) == i2p::tui::branding::UnicodeLogo);
	assert (i2p::tui::branding::Logo (preferences.ascii, true) == i2p::tui::branding::CompactUnicode);
	assert (preferences.Set ("ascii") && preferences.ascii);
	// ASCII display selects the pure 7-bit fallback marks tested above.
	assert (i2p::tui::branding::Logo (preferences.ascii, false) == i2p::tui::branding::AsciiLogo);
	assert (i2p::tui::branding::Logo (preferences.ascii, true) == i2p::tui::branding::CompactAscii);
	const std::string serialized = preferences.Serialize ();
	assert (serialized.find ("ascii = true\n") != std::string::npos);
	Preferences loaded;
	assert (loaded.Load (serialized) == 0 && loaded.ascii);
	assert (preferences.Set ("noascii") && !preferences.ascii);
	assert (i2p::tui::branding::Logo (preferences.ascii, false) == i2p::tui::branding::UnicodeLogo);
}

static void TestTextDecoding ()
{
	// Both backends decode UTF-8 independently of the host locale.
	{
		const auto unit = text::Decode ("A", 0);
		assert (unit.codePoint == 'A' && unit.length == 1 && unit.width == 1);
	}
	{
		// U+041D CYRILLIC CAPITAL LETTER EN: two bytes, one column.
		const auto unit = text::Decode ("\xD0\x9D", 0);
		assert (unit.codePoint == 0x041D && unit.length == 2 && unit.width == 1);
	}
	{
		// U+4E2D CJK: three bytes, two columns.
		const auto unit = text::Decode ("\xE4\xB8\xAD", 0);
		assert (unit.codePoint == 0x4E2D && unit.length == 3 && unit.width == 2);
	}
	{
		// U+1F600: four bytes, two columns.
		const auto unit = text::Decode ("\xF0\x9F\x98\x80", 0);
		assert (unit.codePoint == 0x1F600 && unit.length == 4 && unit.width == 2);
	}

	// Malformed input is exactly one replacement unit of width one, so the
	// caller's cursor still advances by one column.
	const std::string_view malformed[] = {
		"\xC0\xAF", // overlong solidus
		"\xC1\xBF", // overlong, two-byte encoding of 0x7F
		"\xE0\x80\xAF", // overlong, three-byte
		"\xF0\x80\x80\xAF", // overlong, four-byte
		"\xED\xA0\x80", // encoded surrogate U+D800
		"\xED\xBF\xBF", // encoded surrogate U+DFFF
		"\xF4\x90\x80\x80", // above U+10FFFF
		"\xF5\x80\x80\x80", // invalid lead byte
		"\xE4\xB8", // truncated tail
		"\xE4"
		"a", // bad continuation
		"\x80", // stray continuation byte
		"\xFF", // never a lead byte
	};
	for (const auto sample : malformed)
	{
		const auto unit = text::Decode (sample, 0);
		assert (unit.codePoint == text::REPLACEMENT_CHARACTER);
		assert (unit.length == 1);
		assert (unit.width == 1);
	}

	// An offset outside the text cannot read past the end.
	{
		const auto unit = text::Decode ("abc", 3);
		assert (unit.codePoint == text::REPLACEMENT_CHARACTER && unit.length == 1);
	}

	// Windows and headless C-locale tests use the portable width table.
	assert (text::Width ('A') == 1);
	assert (text::Width (0x0301) == 0); // combining acute accent
	assert (text::Width (0x0483) == 0);
	assert (text::Width (0x3099) == 0);
	assert (text::Width (0xE0100) == 0);
	assert (text::Width (0x20DD) == 0); // combining enclosing circle
	assert (text::Width (0x041D) == 1);
	assert (text::Width (0x4E2D) == 2);
	assert (text::Width (0xFF21) == 2); // fullwidth A
	assert (text::Width (0x1F600) == 2);
	assert (text::Width (0x1F3FB) == 0); // emoji skin-tone modifier
	assert (text::Width (0x1F1EA) == 1); // regional indicator
	assert (text::Width (0x1F1F8) == 1);
	assert (text::Width (text::REPLACEMENT_CHARACTER) == 1);

	// Emoji modifiers and flag pairs stay whole. U+200D is a sanitized
	// format control and therefore stays a separate visible replacement.
	const std::string_view thumbs ("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBB");
	const auto modifier = text::NextGrapheme (thumbs, 0);
	assert (modifier.length == thumbs.size () && modifier.width == 2);
	const std::string_view flag ("\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8");
	const auto pair = text::NextGrapheme (flag, 0);
	assert (pair.length == flag.size () && pair.width == 2);
	assert (text::FitLength (flag, 1) == 0 && text::FitLength (flag, 2) == flag.size ());
	assert (text::FitLength (thumbs, 1) == 0 && text::FitLength (thumbs, 2) == thumbs.size ());
	const std::string_view joined ("A\xE2\x80\x8D" "B");
	const auto cluster = text::NextGrapheme (joined, 0);
	assert (cluster.length == 1 && cluster.width == 1);
	const auto joiner = text::NextGrapheme (joined, 1);
	assert (joiner.length == 3 && joiner.width == 1);
	assert (text::FitLength (joined, 2) == 4 && text::FitLength (joined, 3) == joined.size ());
	const std::string_view acute ("a\xCC\x81");
	const auto combined = text::NextGrapheme (acute, 0);
	assert (combined.length == acute.size () && combined.width == 1);
	assert (text::FitLength (acute, 1) == acute.size ());
}

static void TestRenderBuffers ()
{
	for (const size_t size : { 0u, 3u, 4096u })
	{
		std::string bytes (size, 'x');
		std::wstring wide (size, L'x');
		{
			text::EraseOnExit clear (bytes);
		}
		assert (bytes == std::string (size, '\0'));
		try
		{
			text::EraseOnExit clear (wide);
			throw 1;
		}
		catch (int)
		{
			assert (wide == std::wstring (size, L'\0'));
		}
	}
}

static void TestControlSanitization ()
{
	// Invisible directional and format controls must not reorder or hide
	// rendered cells; line separators become spaces, and C0/DEL/C1 become
	// a visible replacement in the terminal backstop.
	const std::uint32_t directional[] = { 0x00AD, 0x034F, 0x061C, 0x180E, 0x200B, 0x200C, 0x200D, 0x200E, 0x200F,
		0x202A, 0x202B, 0x202C, 0x202D, 0x202E, 0x2060, 0x2061, 0x2062, 0x2063, 0x2064, 0x2066, 0x2067, 0x2068,
		0x2069, 0x206A, 0x206F, 0xFEFF, 0xFFF9, 0xFFFA, 0xFFFB, 0xE0001, 0xE0020, 0xE007F };
	for (const auto codePoint : directional)
	{
		assert (text::IsDirectionalOrFormatControl (codePoint));
		assert (!text::IsLineSeparator (codePoint));
		assert (text::DisplayCodePoint (codePoint) == '?');
		assert (!text::IsPromptText (text::Encode (codePoint)));
	}
	for (const auto codePoint : { 0x2028U, 0x2029U })
	{
		assert (text::IsLineSeparator (codePoint));
		assert (!text::IsDirectionalOrFormatControl (codePoint));
		assert (text::DisplayCodePoint (codePoint) == ' ');
	}
	for (const auto codePoint : { 0x00U, 0x09U, 0x0AU, 0x0DU, 0x1BU, 0x7FU, 0x85U, 0x9BU })
		assert (text::DisplayCodePoint (codePoint) == '?');
	constexpr std::uint32_t printable[] = { 'A', 0x041D, 0x4E2D, 0x1F600 };
	for (const auto codePoint : printable)
	{
		assert (!text::IsDirectionalOrFormatControl (codePoint));
		assert (!text::IsLineSeparator (codePoint));
		assert (text::DisplayCodePoint (codePoint) == codePoint);
	}
	// Adjacent boundary code points stay outside the stripped ranges.
	for (const auto codePoint :
		{ 0x061BU, 0x180DU, 0x200AU, 0x2010U, 0x2029U, 0x202FU, 0x2065U, 0x2070U, 0xFEFEU, 0x10000U })
	{
		if (codePoint == 0x2029U) continue;
		assert (!text::IsDirectionalOrFormatControl (codePoint));
	}
}

static void TestDisplayUnits ()
{
	const std::string_view input ("a\0\x80\x1b\xC2\x85\xE2\x80\xAE\xE2\x80\xA8", 12);
	std::string displayed;
	for (size_t offset = 0; offset < input.size ();)
	{
		const auto unit = text::DisplayUnit (input, offset);
		assert (unit.width == 1);
		displayed += text::Encode (unit.codePoint);
		offset += unit.length;
	}
	assert (displayed == "a????? ");
	assert (text::DiagnosticLine (input) == displayed);
	assert (text::DiagnosticLine ("x\r\ny\x1b[2J") == "x??y?[2J");
	assert (text::DiagnosticLine (std::string (600, 'x')) == std::string (512, 'x'));
	const std::string boundary (511, 'a');
	assert (text::DiagnosticLine (boundary + "\xE4\xB8\xAD") == boundary);
	assert (text::FitLength (input, 6) == 9);
	assert (text::FitLength ("a\xCD\x8F", 1) == 1);
#ifndef _WIN32
	// Exercise the actual ncurses width policy without a device.
	const std::string original (std::setlocale (LC_CTYPE, nullptr));
	for (const auto * locale : { "", "C.UTF-8", "en_US.UTF-8", "UTF-8" })
		if (std::setlocale (LC_CTYPE, locale) && text::HasUtf8Locale ()) break;
	assert (text::HasUtf8Locale ());
	for (const auto cp : { 0x0301U, 0x0483U, 0x4E2DU, 0x1F600U, 0x10FFFFU })
	{
		const auto value = text::Encode (cp);
		const auto unit = text::DisplayUnit (value, 0);
		const int columns = ::wcwidth (static_cast<wchar_t> (cp));
		assert (unit.length == value.size () && unit.width == (columns < 0 ? 1 : columns));
		assert (unit.codePoint == (columns < 0 ? '?' : cp));
		assert (text::IsPromptText (value) == (columns >= 0));
		assert (text::FitLength ("a" + value, 1 + unit.width) == 1 + value.size ());
		assert (text::FitLength ("a" + value, unit.width) == (unit.width ? 1u : 0u));
	}
	assert (std::setlocale (LC_CTYPE, original.c_str ()));
#endif
}

static void TestTextEncoding ()
{
	// Encoding is total: a value that has no UTF-8 form becomes the
	// replacement character instead of a four-byte sequence whose lead
	// byte would exceed 0xF4.
	assert (text::Encode ('A') == "A");
	assert (text::Encode (0x041D) == "\xD0\x9D");
	assert (text::Encode (0x4E2D) == "\xE4\xB8\xAD");
	assert (text::Encode (0x1F600) == "\xF0\x9F\x98\x80");
	assert (text::Encode (0xD800) == "\xEF\xBF\xBD");
	assert (text::Encode (0xDFFF) == "\xEF\xBF\xBD");
	assert (text::Encode (0x110000) == "\xEF\xBF\xBD");
	assert (text::Encode (0xFFFFFFFF) == "\xEF\xBF\xBD");

	// Every encode/decode round trip keeps the code point and its width.
	const std::uint32_t scalars[]
		= { 'A', 0x7F, 0x80, 0x7FF, 0x800, 0x041D, 0x4E2D, 0xFF21, 0xFFFD, 0x10000, 0x1F600, 0x10FFFF };
	for (const auto scalar : scalars)
	{
		const std::string encoded = text::Encode (scalar);
		assert (!encoded.empty () && encoded.size () <= 4);
		const auto unit = text::Decode (encoded, 0);
		assert (unit.codePoint == scalar);
		assert (unit.length == encoded.size ());
		assert (unit.width == text::Width (scalar));
	}
}

static void TestColumnBudget ()
{
	// Put()'s limit is a terminal-column budget, not a byte count. The
	// Windows previously used byte length, truncating translated labels
	// early and charging three columns for a two-column CJK glyph.
	assert (text::FitLength ("abc", 3) == 3);
	assert (text::FitLength ("abc", 2) == 2);
	assert (text::FitLength ("abc", 0) == 0);
	assert (text::FitLength ("abc", -1) == 3);
	assert (text::FitLength ("", 4) == 0);

	// Two Cyrillic capitals: four bytes, two columns.
	const std::string_view cyrillic = "\xD0\x9D\xD0\xB0";
	assert (text::FitLength (cyrillic, 2) == 4);
	assert (text::FitLength (cyrillic, 1) == 2);
	assert (text::FitLength (cyrillic, 3) == 4);

	// Two wide glyphs: six bytes, four columns. A wide glyph is never
	// split across the budget.
	const std::string_view wide = "\xE4\xB8\xAD\xE4\xB8\xAD";
	assert (text::FitLength (wide, 0) == 0);
	assert (text::FitLength (wide, 1) == 0);
	assert (text::FitLength (wide, 2) == 3);
	assert (text::FitLength (wide, 3) == 3);
	assert (text::FitLength (wide, 4) == 6);

	// A combining mark costs no column and stays attached to a fitting
	// base at the exact budget. A zero budget must still emit no bytes.
	const std::string_view combining = "e\xCC\x81";
	assert (text::FitLength (combining, 0) == 0);
	assert (text::FitLength (combining, 1) == 3);
	assert (text::FitLength (combining, 2) == 3);

	// Simulate repeated shrinking and growing of one localized row.
	// The combining mark follows its base and the wide glyph is atomic.
	const std::string_view mixed = "e\xCC\x81\xE4\xB8\xAD"
								   "A";
	assert (text::FitLength (mixed, 4) == 7);
	assert (text::FitLength (mixed, 2) == 3);
	assert (text::FitLength (mixed, 3) == 6);
	assert (text::FitLength (mixed, 1) == 3);
	assert (text::FitLength (mixed, 4) == 7);

	// A malformed byte occupies one column, so a hostile sequence cannot
	// stall the row by costing zero.
	assert (text::FitLength ("\xC0\xAF", 1) == 1);
	assert (text::FitLength ("\xC0\xAF", 0) == 0);

	// The invariant behind the fix: the fitting prefix never exceeds the
	// budget when measured in columns, and it stops only where the next
	// unit would not fit.
	const std::string_view samples[] = { "openi2pd TUI", cyrillic, wide, combining, "Espa\xC3\xB1ol",
		"T\xC3\xBCrk\xC3\xA7"
		"e",
		"\xE4\xB8\xAD"
		"abc" };
	for (const auto sample : samples)
	{
		for (int limit = 0; limit <= 8; ++limit)
		{
			const auto length = text::FitLength (sample, limit);
			assert (length <= sample.size ());
			int columns = 0;
			std::size_t offset = 0;
			while (offset < length)
			{
				const auto unit = text::Decode (sample, offset);
				assert (offset + unit.length <= length);
				columns += unit.width;
				offset += unit.length;
			}
			assert (columns <= limit);
			if (length < sample.size ())
			{
				// Except for an explicitly empty budget, the next unit must
				// exceed the available columns; combining marks stay attached.
				const auto next = text::Decode (sample, length);
				if (limit == 0)
					assert (length == 0);
				else
					assert (columns + next.width > limit);
			}
		}
	}
}

static void TestUtf8Backspace ()
{
	const std::string_view scalars[]
		= { "A", "\xC3\xB1", "\xD0\xAF", "\xE4\xB8\xAD", "\xF0\x9F\x98\x80", "\xEF\xBF\xBD" };
	for (const auto scalar : scalars)
	{
		assert (text::IsValidUtf8 (scalar));
		std::string input = "prefix" + std::string (scalar);
		text::EraseLastUnit (input);
		assert (input == "prefix");
	}
	std::string combined = "e\xCC\x81";
	assert (text::IsValidUtf8 (combined));
	text::EraseLastUnit (combined);
	assert (combined == "e");
	text::EraseLastUnit (combined);
	assert (combined.empty ());
	assert (text::IsValidUtf8 (combined));
	text::EraseLastUnit (combined);
	assert (combined.empty ());

	// Invalid/truncated input cannot consume an unrelated valid prefix.
	for (const std::string_view suffix : { "\x80", "\xE4\xB8", "\xED\xA0\x80", "\xF4\x90\x80\x80" })
	{
		assert (!text::IsValidUtf8 (suffix));
		std::string input = "prefix" + std::string (suffix);
		for (size_t remaining = suffix.size (); remaining > 0; --remaining)
		{
			const auto previous = input.size ();
			text::EraseLastUnit (input);
			assert (input.size () == previous - 1);
		}
		assert (input == "prefix");
	}
}

static void TestPromptLimit ()
{
	text::PromptBuffer buffer;
	const std::string full (text::PromptBuffer::Limit, 'a');
	assert (buffer.Reset (full));
	assert (buffer.View () == full);
	buffer.Append ('b');
	assert (buffer.Overflowed () && buffer.View ().empty ());
	// No suffix or backspace may turn overflow into confirmation.
	buffer.Backspace ();
	buffer.Append ('y');
	assert (buffer.Overflowed () && buffer.View ().empty ());
	assert (!buffer.Reset (full + "b"));
	assert (buffer.Overflowed () && buffer.View ().empty ());
	assert (buffer.Reset ());
	assert (!buffer.Overflowed () && buffer.View ().empty ());

	const auto prefix = full.substr (0, text::PromptBuffer::Limit - 3);
	const std::string scalar = "\xE4\xB8\xAD";
	assert (buffer.Reset (prefix));
	for (char byte : scalar) buffer.Append (byte);
	assert (!buffer.Overflowed () && buffer.View () == prefix + scalar);
	buffer.Backspace ();
	assert (buffer.View () == prefix);
	assert (buffer.Reset (prefix + "x"));
	for (char byte : scalar) buffer.Append (byte);
	assert (buffer.Overflowed () && buffer.View ().empty ());
}

static void TestStatusClockDetail ()
{
	std::string payload;
	i2p::tui::AppendField (payload, "clock.synchronized", "1");
	i2p::tui::AppendField (payload, "clock.applied_ms", "-1250");
	i2p::tui::AppendField (payload, "clock.target_ms", "750");
	i2p::tui::AppendField (payload, "clock.consensus", "1");
	i2p::tui::AppendField (payload, "clock.consensus_age_s", "90");
	auto report = i2p::tui::ClockReport::ParsePayload (payload);
	assert (report.known && report.synchronized && report.consensus);
	assert (report.appliedMs == -1250 && report.targetMs == 750);
	assert (report.consensusAgeSeconds == 90);
	// Unknown and unsynchronized snapshots never render as synchronized.
	report = i2p::tui::ClockReport::ParsePayload ("");
	assert (!report.known && !report.synchronized && !report.consensus);
	report = i2p::tui::ClockReport::ParsePayload ("clock.synchronized=0\n");
	assert (report.known && !report.synchronized && !report.consensus);
	report = i2p::tui::ClockReport::ParsePayload ("clock.synchronized=1\nclock.applied_ms=bad\nclock.target_ms=0\n");
	assert (!report.known && !report.synchronized);
	// Detail labels use display columns, not byte counts.
	const std::string label = "Clock offset applied / target (ms)";
	assert (text::FitLength (label, 26) == 26);
	// The clock detail payload itself must stay a bounded frame field.
	assert (payload.size () < i2p::tui::MAX_RESPONSE_PAYLOAD);
}

static void TestIdentityArtPresentation ()
{
	using i2p::tui::EncodeIdentityArtPayload;
	using i2p::tui::IdentityArtDisplayLine;
	using i2p::tui::IdentityArtFits;
	using i2p::tui::IdentityArtResponse;
	using i2p::tui::IdentityArtSubject;
	using i2p::tui::IdentityArtView;
	using i2p::tui::ParseIdentityArtPayload;

	static_assert (i2p::tui::IDENTITY_ART_LINE_COUNT == 11);
	static_assert (i2p::tui::IDENTITY_ART_LINE_COLUMNS == 19);
	static_assert (i2p::tui::IDENTITY_ART_REQUIRED_COLUMNS == 21);

	std::string rendered = "+--[ SHA  256]----+\n";
	for (int i = 0; i < 9; ++i) rendered += "|" + std::string (17, '.') + "|\n";
	rendered += "+" + std::string (17, '-') + "+\n";
	const std::string identity (52, 'a');
	auto payload = EncodeIdentityArtPayload (IdentityArtSubject::Service, identity, rendered);
	assert (payload && payload->size () <= i2p::tui::IDENTITY_ART_MAX_RESPONSE_BYTES);
	auto parsed = ParseIdentityArtPayload (*payload);
	assert (parsed && parsed->subject == IdentityArtSubject::Service && parsed->identity == identity);

	// Fixed 11x19 layout: each display row is exactly 21 columns (two
	// prefix columns plus the 19 art columns), never wrapped or clipped.
	for (const auto & line : parsed->lines)
	{
		const auto display = IdentityArtDisplayLine (line);
		assert (display.size () == i2p::tui::IDENTITY_ART_REQUIRED_COLUMNS);
		assert (display.compare (0, 2, "  ") == 0);
		assert (display.compare (2, 19, line) == 0);
		assert (display.find ('\n') == std::string::npos);
	}
	assert (IdentityArtDisplayLine ("short").empty ());
	assert (IdentityArtDisplayLine (std::string (20, '.')).empty ());
	std::string ansi = "|";
	ansi.append (16, '.');
	ansi.push_back ('\x1b');
	ansi.push_back ('|');
	assert (ansi.size () == 19 && !IdentityArtResponse::ValidLine (ansi));
	const std::string html = "|" + std::string (17, '<') + "|";
	assert (IdentityArtResponse::ValidLine (html));
	assert (IdentityArtDisplayLine (html) == "  " + html);

	// Narrow/short terminals fall back; identity wrapping consumes extra
	// rows, and the art rows are never squeezed.
	assert (IdentityArtFits (21, 15));
	assert (!IdentityArtFits (20, 15));
	assert (!IdentityArtFits (21, 14));
	assert (!IdentityArtFits (21, -1));
	assert (IdentityArtFits (40, 16, 2));
	assert (!IdentityArtFits (40, 15, 2));
	assert (!IdentityArtFits (40, 20, 0));

	// Modal close and resize contract. Resizing leaves the loaded art in
	// place; the next draw recomputes the fit and may show the fallback.
	IdentityArtView view;
	assert (!view.Open () && !view.CloseOnKey (27));
	view.Show (*parsed);
	assert (view.Open () && view.Get () && view.Get ()->identity == identity);
	assert (!view.CloseOnKey ('x') && view.Open ());
	assert (!view.CloseOnKey (KEY_DOWN) && view.Open ());
	assert (!IdentityArtFits (18, 20) && view.Open ());
	assert (IdentityArtFits (40, 20) && view.Open ());
	assert (view.CloseOnKey (27) && !view.Open () && !view.Get ());
	view.Show (*parsed);
	assert (view.CloseOnKey ('q') && !view.Open ());
	view.Show (*parsed);
	assert (view.CloseOnKey ('Q') && !view.Open ());
}

int main ()
{
	i2p::tui::Dashboard layout;
	{
		using namespace std::chrono_literals;
		i2p::tui::ProgressWatch observer;
		i2p::tui::ProgressWatch::Clock::time_point start { };
		assert (observer.Observe (start, 1, false) == "sampling");
		for (int i = 1; i < 15; ++i)
			assert (observer.Observe (start + i * 2s, 1, false) == (i < 5 ? "progress" : "sampler-late"));
		assert (observer.Observe (start + 30s, 1, false) == "sampler-stalled");
		assert (observer.Observe (start + 45s, 1, false) == "observer-gap");
		assert (observer.Observe (start + 47s, 2, true) == "service-stalled");
		assert (observer.Observe (start + 49s, 0, false) == "unavailable");
		assert (observer.Observe (start + 51s, 7, false) == "sampling");
	}
	static_assert (i2p::tui::Dashboard::PinnedAlerts (4, 2, true) == 0);
	static_assert (i2p::tui::Dashboard::PinnedAlerts (4, 2, false) == 1);
	static_assert (i2p::tui::Dashboard::PinnedAlerts (4, 6, true) == 4);
	static_assert (i2p::tui::Dashboard::PinnedAlerts (2, 20, false) == 2);
	assert (layout.Set ("TPR") && layout.Order () == "TPR");
	for (const auto invalid : { "", "RBPTLCR", "PP", "X", "0T", "U", "TP R" })
		assert (!layout.Set (invalid) && layout.Order () == "TPR");
	assert (layout.Set ("0") && layout.Order () == "RBPTLC");
	assert (HostsFilename ("hosts.txt"));
	assert (HostsFilename ("hosts-export_v1.txt"));
	assert (HostsFilename (std::string (96, 'x') + ".txt"));
	assert (!HostsFilename (std::string (97, 'x') + ".txt"));
	assert (!HostsFilename (std::string ("x\0y.txt", 7)));
	for (const auto name : { ".txt", "..", "a/hosts.txt", "a\\hosts.txt", "a:x.txt", "Com1.txt", "LPT9.txt", "NUL.txt",
			 "prn.txt", "aux.txt", "con.txt", ".hidden.txt", "a .txt" })
		assert (!HostsFilename (name));
	TestColorFgbgParsing ();
	TestKeys ();
	TestEditorKeys ();
	TestDiscardedSequences ();
	TestNativeRepeats ();
	TestPointer ();
	TestBracketedPaste ();
	TestStaleInput ();
	TestAttributes ();
	TestThemeRoles ();
	TestThemeInitialization ();
	TestThemeModes ();
	TestThemeCapabilities ();
	TestBranding ();
	TestAsciiMode ();
	TestTextDecoding ();
	TestRenderBuffers ();
	TestControlSanitization ();
	TestDisplayUnits ();
	TestTextEncoding ();
	TestColumnBudget ();
	TestUtf8Backspace ();
	TestPromptLimit ();
	TestStatusClockDetail ();
	TestIdentityArtPresentation ();
	return 0;
}
