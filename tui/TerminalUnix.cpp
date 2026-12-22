/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TerminalUnix.
 *
 * Implements the terminal boundary with ncursesw: initialises cbreak,
 * no-echo keypad input, maps ncurses keys to stable shared codes and
 * exposes colour-pair and timeout-based read operations. It is compiled
 * only on non-Windows targets and translates resize and keypad input
 * for the shared TUI loop.
 *
 */

#ifndef _WIN32

#include "Terminal.h"
#include "TerminalText.h"

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <string>

#include <ncurses.h>

// Terminal.h deliberately uses stable, platform-neutral key values.
// ncurses also exposes KEY_* names as macros; capture the native values
// before undefining them so TranslateKey can compare getch() results
// without making the shared identifiers macro-dependent.
namespace
{
constexpr int NC_KEY_RESIZE = KEY_RESIZE;
constexpr int NC_KEY_UP = KEY_UP;
constexpr int NC_KEY_DOWN = KEY_DOWN;
constexpr int NC_KEY_LEFT = KEY_LEFT;
constexpr int NC_KEY_RIGHT = KEY_RIGHT;
constexpr int NC_KEY_HOME = KEY_HOME;
constexpr int NC_KEY_END = KEY_END;
constexpr int NC_KEY_PPAGE = KEY_PPAGE;
constexpr int NC_KEY_NPAGE = KEY_NPAGE;
constexpr int NC_KEY_ENTER = KEY_ENTER;
constexpr int NC_KEY_BACKSPACE = KEY_BACKSPACE;
constexpr int NC_KEY_DC = KEY_DC;
constexpr int NC_KEY_IC = KEY_IC;
constexpr int NC_KEY_BTAB = KEY_BTAB;
constexpr int NC_KEY_F1 = KEY_F (1);
constexpr int NC_KEY_F2 = KEY_F (2);
constexpr int NC_KEY_F3 = KEY_F (3);
constexpr int NC_KEY_F4 = KEY_F (4);
constexpr int NC_KEY_F5 = KEY_F (5);
constexpr int NC_KEY_F6 = KEY_F (6);
constexpr int NC_KEY_F7 = KEY_F (7);
constexpr int NC_KEY_F8 = KEY_F (8);
constexpr int NC_KEY_F9 = KEY_F (9);
constexpr int NC_KEY_F10 = KEY_F (10);
constexpr int NC_KEY_F11 = KEY_F (11);
constexpr int NC_KEY_F12 = KEY_F (12);
}
#undef KEY_RESIZE
#undef KEY_UP
#undef KEY_DOWN
#undef KEY_LEFT
#undef KEY_RIGHT
#undef KEY_HOME
#undef KEY_END
#undef KEY_PPAGE
#undef KEY_NPAGE
#undef KEY_ENTER
#undef KEY_BACKSPACE
#undef KEY_DC
#undef KEY_IC
#undef KEY_BTAB
#undef KEY_F
#undef KEY_F1
#undef KEY_F2
#undef KEY_F3
#undef KEY_F4
#undef KEY_F5
#undef KEY_F6
#undef KEY_F7
#undef KEY_F8
#undef KEY_F9
#undef KEY_F10
#undef KEY_F11
#undef KEY_F12

namespace i2p
{
namespace tui
{
	namespace terminal
	{
		namespace
		{
			// ncurses keeps its screen and input state in process globals, so
			// this backend does the same: there is exactly one terminal, owned
			// by the console thread. Init, Shutdown and every drawing call must
			// run on that thread; the flags below are deliberately not atomic
			// and guard initialization rather than synchronizing calls.
			//
			// Init is idempotent: a second call succeeds without re-entering
			// initscr(). A failed call leaves the guard clear to allow retries.
			bool g_Initialized = false;
			const char * g_Error = nullptr;

			int MapAttributes (int attributes)
			{
				int result = A_NORMAL;
				if (attributes & ATTR_BOLD) result |= A_BOLD;
				if (attributes & ATTR_DIM) result |= A_DIM;
				if (attributes & ATTR_UNDERLINE) result |= A_UNDERLINE;
				if (attributes & ATTR_REVERSE) result |= A_REVERSE;
				const int pair = (attributes >> PAIR_SHIFT) & PAIR_MASK;
				if (pair != 0) result |= COLOR_PAIR (pair);
				return result;
			}

			int TranslateKey (int key)
			{
				switch (key)
				{
				case ERR: return KEY_NONE;
				case NC_KEY_RESIZE: return KEY_RESIZE;
				case NC_KEY_UP: return KEY_UP;
				case NC_KEY_DOWN: return KEY_DOWN;
				case NC_KEY_LEFT: return KEY_LEFT;
				case NC_KEY_RIGHT: return KEY_RIGHT;
				case NC_KEY_HOME: return KEY_HOME;
				case NC_KEY_END: return KEY_END;
				case NC_KEY_PPAGE: return KEY_PPAGE;
				case NC_KEY_NPAGE: return KEY_NPAGE;
				case NC_KEY_ENTER: return KEY_ENTER;
				case NC_KEY_BACKSPACE: return KEY_BACKSPACE;
				case NC_KEY_DC: return KEY_DC;
				case NC_KEY_IC: return KEY_IC;
				case NC_KEY_BTAB: return KEY_BTAB;
				case NC_KEY_F1: return KEY_F1;
				case NC_KEY_F2: return KEY_F2;
				case NC_KEY_F3: return KEY_F3;
				case NC_KEY_F4: return KEY_F4;
				case NC_KEY_F5: return KEY_F5;
				case NC_KEY_F6: return KEY_F6;
				case NC_KEY_F7: return KEY_F7;
				case NC_KEY_F8: return KEY_F8;
				case NC_KEY_F9: return KEY_F9;
				case NC_KEY_F10: return KEY_F10;
				case NC_KEY_F11: return KEY_F11;
				case NC_KEY_F12: return KEY_F12;
				default: break;
				}
				// Printable input and Ctrl combinations stay as bytes.  The
				// application already treats Ctrl-C (3) as a stop key.
				if (key >= 0 && key <= 0xFF) return key;
				return KEY_NONE;
			}
		}

		bool Init ()
		{
			g_Error = nullptr;
			if (g_Initialized) return true;
			if (initscr () == nullptr)
			{
				g_Error = "unable to initialize the ncurses terminal";
				return false;
			}
			cbreak ();
			noecho ();
			keypad (stdscr, TRUE);
			curs_set (0);
			timeout (200);
			g_Initialized = true;
			return true;
		}

		void Shutdown ()
		{
			if (!g_Initialized) return;
			curs_set (1);
			endwin ();
			g_Initialized = false;
		}

		const char * LastError ()
		{
			return g_Error;
		}

		void Dimensions (int & height, int & width)
		{
			height = 0;
			width = 0;
			if (!g_Initialized || stdscr == nullptr) return;
			getmaxyx (stdscr, height, width);
		}

		void Clear ()
		{
			if (g_Initialized) erase ();
		}

		void Move (int row, int column)
		{
			if (g_Initialized) move (row, column);
		}

		void Put (std::string_view text, int limit)
		{
			if (!g_Initialized || text.empty () || limit == 0) return;
			// limit is a terminal-column budget, not a byte count. Decode each
			// UTF-8 sequence so a wide CJK glyph or a combining mark cannot be
			// split or consume the wrong number of cells.
			//
			// Each iteration starts from a fresh mbstate_t, which is only
			// correct for a stateless encoding: the startup LC_CTYPE check
			// exists so the locale is always UTF-8-like. The bounded prefix is
			// built first so addnstr() is called once with whole sequences,
			// never with a partial one that ncursesw would swallow.
			std::string copy;
			int columns = 0;
			size_t offset = 0;
			// A zero-width mark still belongs to its base at the cell limit.
			while (offset < text.size ())
			{
				std::mbstate_t state { };
				wchar_t character = 0;
				const size_t consumed = std::mbrtowc (&character, text.data () + offset, text.size () - offset, &state);
				// An embedded NUL terminates addnstr even when given
				// an explicit byte count. Consume it as one cell.
				if (consumed == 0)
				{
					if (limit >= 0 && columns == limit) break;
					copy.push_back ('?');
					if (limit >= 0) ++columns;
					++offset;
					continue;
				}
				const bool invalid = consumed == static_cast<size_t> (-1) || consumed == static_cast<size_t> (-2);
				const auto codePoint = invalid ? 0u : static_cast<std::uint32_t> (character);
				const auto displayed = terminal::text::DisplayCodePoint (codePoint);
				const int width = invalid ? -1 : ::wcwidth (static_cast<wchar_t> (displayed));
				const int cells = width < 0 ? 1 : width;
				if (limit >= 0 && cells > limit - columns) break;
				// Never pass undecodable bytes or control sequences
				// to ncurses.
				if (invalid || width < 0)
					copy.push_back ('?');
				else if (displayed != codePoint)
					copy += terminal::text::Encode (displayed);
				else
					copy.append (text.substr (offset, consumed));
				if (limit >= 0) columns += cells;
				offset += invalid ? 1 : consumed;
			}
			if (!copy.empty ()) addnstr (copy.c_str (), static_cast<int> (copy.size ()));
		}

		void ClearToEol ()
		{
			if (g_Initialized) clrtoeol ();
		}

		void SetAttribute (int attributes)
		{
			if (g_Initialized) attrset (MapAttributes (attributes));
		}

		void Refresh ()
		{
			if (g_Initialized) refresh ();
		}

		void ShowCursor (bool visible)
		{
			if (g_Initialized) curs_set (visible ? 1 : 0);
		}

		int ReadKey (int timeoutMilliseconds)
		{
			// timeout() is global ncurses state that Init seeds with 200 ms;
			// every call re-arms it, so a poll (0) or a block (negative) here
			// does not leak into the next read. Errors and special keys the
			// translation table does not name (mouse, keypad) become KEY_NONE,
			// i.e. an idle tick.
			if (!g_Initialized) return KEY_NONE;
			timeout (timeoutMilliseconds);
			return TranslateKey (getch ());
		}

		bool HasColors ()
		{
			return g_Initialized && has_colors () == TRUE;
		}

		bool StartColor ()
		{
			return g_Initialized && start_color () != ERR;
		}

		int ColorCount ()
		{
			return g_Initialized ? COLORS : 0;
		}

		int ColorPairCount ()
		{
			return g_Initialized ? COLOR_PAIRS : 0;
		}

		bool UseDefaultColors ()
		{
			return g_Initialized && use_default_colors () != ERR;
		}

		bool InitPair (int pair, int foreground, int background)
		{
			if (!g_Initialized || pair <= 0 || pair >= COLOR_PAIRS) return false;
			return init_pair (
					   static_cast<short> (pair), static_cast<short> (foreground), static_cast<short> (background))
				!= ERR;
		}

		bool InitExtendedPair (int pair, int foreground, int background)
		{
#if defined(NCURSES_EXT_COLORS) && defined(NCURSES_EXT_FUNCS)
			if (!g_Initialized || pair <= 0) return false;
			return init_extended_pair (pair, foreground, background) == OK;
#else
			(void)pair;
			(void)foreground;
			(void)background;
			return false;
#endif
		}
	}
}
}

#endif // _WIN32
