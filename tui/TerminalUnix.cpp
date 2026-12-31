/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TerminalUnix.
 *
 * Maps ncursesw keys, resize and optional mouse reports to shared
 * events. Raw input keeps the editor's control chords intact.
 *
 */

#ifndef _WIN32

#include "Terminal.h"
#include "TerminalInput.h"
#include "TerminalText.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>

#include <poll.h>
#include <unistd.h>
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
#undef KEY_MARK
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
			// Only the console thread enters or leaves the screen.
			bool g_Initialized = false;
			SCREEN * g_Screen = nullptr;
			const char * g_Error = nullptr;
			input::Decoder g_Input;
			bool g_BracketedPaste = false;
			bool g_Redraw = false;
			int g_ViewHeight = 0;
			int g_ViewWidth = 0;

			void QueryDimensions (int & height, int & width)
			{
				height = 0;
				width = 0;
				if (!g_Initialized || stdscr == nullptr) return;
				getmaxyx (stdscr, height, width);
				height = std::min (height, MaxRows);
				width = std::min (width, MaxColumns);
			}

			int Deliver (int key, int height, int width)
			{
				if (key == KEY_RESIZE) return key;
				if (height == g_ViewHeight && width == g_ViewWidth) return key;
				return g_Input.DiscardForResize (key);
			}

			bool EnvironmentPresent (const char * name)
			{
				const char * value = std::getenv (name);
				return value && *value;
			}
#if defined(KEY_MOUSE) && defined(BUTTON1_CLICKED) && defined(BUTTON1_DOUBLE_CLICKED)
			mmask_t g_PreviousMouseMask = 0;

			int ReadMouse (int height, int width)
			{
				// ncurses can convert a pasted escape sequence into a
				// native mouse event. Never silently omit it from a field.
				g_Input.InvalidUnit ();
				MEVENT event { };
				if (getmouse (&event) != OK) return KEY_NONE;
				PointerAction action;
				switch (event.bstate)
				{
				case BUTTON1_CLICKED: action = PointerAction::Select; break;
				case BUTTON1_DOUBLE_CLICKED: action = PointerAction::Activate; break;
#if defined(BUTTON4_PRESSED) && defined(BUTTON5_PRESSED)
				case BUTTON4_PRESSED: action = PointerAction::ScrollUp; break;
				case BUTTON5_PRESSED: action = PointerAction::ScrollDown; break;
#endif
				default: return KEY_NONE;
				}
				return g_Input.Pointer ({ event.y, event.x, action }, height, width);
			}
#endif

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
				// Pass all bytes, including NUL and Ctrl-C, to the decoder.
				if (key >= 0 && key <= 0xFF) return key;
				return KEY_NONE;
			}
		}

		bool Init ()
		{
			g_Error = nullptr;
			if (g_Initialized) return true;
			// Leave SIGWINCH to ncurses. Its input loop updates stdscr
			// before returning KEY_RESIZE, including over an SSH PTY.
			// newterm allows a clean failure on missing terminfo.
			if (!text::HasUtf8Locale () || !isatty (STDIN_FILENO) || !isatty (STDOUT_FILENO)
				|| !(g_Screen = newterm (nullptr, stdout, stdin)))
			{
				g_Error = "unable to initialize the ncurses terminal";
				return false;
			}
			g_Initialized = true;
			if (raw () == ERR || noecho () == ERR || nonl () == ERR || keypad (stdscr, TRUE) == ERR
				|| meta (stdscr, TRUE) == ERR)
			{
				g_Error = "unable to initialize the ncurses terminal";
				Shutdown ();
				return false;
			}
#if defined(NCURSES_EXT_FUNCS) && NCURSES_VERSION_MAJOR >= 6
			// Keep an explicit SSH delay. Return raw BS/DEL when a
			// terminal maps Ctrl-H to its backspace capability.
			// A user can request a shorter wait, but a long ESCDELAY
			// must not stall application timers on a partial sequence.
			set_escdelay (std::clamp (get_escdelay (), 0, 75));
			if (key_defined ("\b") == NC_KEY_BACKSPACE) keyok (NC_KEY_BACKSPACE, FALSE);
#endif
			curs_set (0);
			timeout (200);
			const char * term = std::getenv ("TERM");
			const char * program = std::getenv ("TERM_PROGRAM");
			const bool environmentHint
				= EnvironmentPresent ("KONSOLE_VERSION") || EnvironmentPresent ("VTE_VERSION")
				  || EnvironmentPresent ("WEZTERM_EXECUTABLE");
			if (input::SupportsBracketedPaste (term ? std::string_view (term) : std::string_view { },
					program ? std::string_view (program) : std::string_view { }, environmentHint))
			{
				// Only these fixed input-mode controls bypass the cell
				// renderer. Neither terminfo names nor text are echoed.
				g_BracketedPaste = true;
				if (std::fputs ("\x1b[?2004h", stdout) == EOF || std::fflush (stdout) == EOF)
				{
					g_Error = "unable to initialize the ncurses terminal";
					Shutdown ();
					return false;
				}
			}
			QueryDimensions (g_ViewHeight, g_ViewWidth);
			return true;
		}

		void Shutdown ()
		{
			if (!g_Initialized) return;
			EnableMouse (false);
			g_Input.Reset ();
			g_Redraw = false;
			g_ViewHeight = 0;
			g_ViewWidth = 0;
			if (g_BracketedPaste)
			{
				std::fputs ("\x1b[?2004l", stdout);
				std::fflush (stdout);
				g_BracketedPaste = false;
			}
			curs_set (1);
			endwin ();
			delscreen (g_Screen);
			g_Screen = nullptr;
			g_Initialized = false;
		}

		const char * LastError ()
		{
			return g_Error;
		}

		void Dimensions (int & height, int & width)
		{
			QueryDimensions (height, width);
			if (!g_Initialized) return;
			g_ViewHeight = height;
			g_ViewWidth = width;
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
			// Build one safe UTF-8 prefix. Embedded NUL, malformed
			// bytes and controls must never reach ncurses. A mark
			// cannot attach to a cell in a previous field.
			text = text.substr (0, terminal::text::FitLength (text, limit));
			std::string copy;
			// Private drafts may pass through this renderer. Each
			// substitution only removes bytes or replaces them in
			// place, so no intermediate allocation holds a copy.
			copy.reserve (text.size ());
			terminal::text::EraseOnExit eraseCopy (copy);
			for (std::size_t offset = 0; offset < text.size ();)
			{
				const auto unit = terminal::text::DisplayUnit (text, offset);
				if (unit.codePoint < 0x80)
					copy.push_back (static_cast<char> (unit.codePoint));
				else if (unit.width || !copy.empty ())
					copy.append (text.substr (offset, unit.length));
				offset += unit.length;
			}
			if (!copy.empty () && addstr (copy.c_str ()) == ERR)
				throw std::runtime_error ("Terminal output failed");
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
			if (!g_Initialized) return;
			int rows, columns;
			getmaxyx (stdscr, rows, columns);
			errno = 0;
			const int result = refresh ();
			const int error = errno;
			int height, width;
			getmaxyx (stdscr, height, width);
			if (rows != height || columns != width || (result == ERR && error == EINTR))
			{
				// A partial frame must be redrawn before reading a key.
				if (error == EINTR) std::clearerr (stdout);
				clearok (stdscr, TRUE);
				g_Redraw = true;
				return;
			}
			if (result == ERR || std::ferror (stdout)) throw std::runtime_error ("Terminal output failed");
		}

		void ShowCursor (bool visible)
		{
			if (g_Initialized) curs_set (visible ? 1 : 0);
		}

		int ReadKey (int timeoutMilliseconds)
		{
			if (!g_Initialized) return KEY_NONE;
			int height = 0, width = 0;
			const auto pending = g_Input.BeginRead (std::exchange (g_Redraw, false));
			if (pending != KEY_NONE)
			{
				QueryDimensions (height, width);
				return Deliver (pending, height, width);
			}
			// ncurses has already waited for the rest of a function
			// key when it returns Escape. Drain only queued bytes after
			// the initial wait, preserving partial paste delimiters.
			const auto start = std::chrono::steady_clock::now ();
			timeout (timeoutMilliseconds);
			for (int n = 0; n < input::MaxRecordsPerRead; ++n)
			{
				if (n && timeoutMilliseconds > 0
					&& std::chrono::steady_clock::now () - start >= std::chrono::milliseconds (timeoutMilliseconds))
					return KEY_NONE;
				errno = 0;
				const int native = getch ();
				QueryDimensions (height, width);
				if (native == ERR)
				{
					if (errno == EINTR) return Deliver (KEY_NONE, height, width);
					if (errno == EBADF || errno == EIO) throw std::runtime_error ("Terminal input failed");
					// Some curses versions also return ERR at EOF
					// without setting errno. Do not spin forever on
					// a disconnected PTY or deliver a stale Escape.
					pollfd device { STDIN_FILENO, POLLIN, 0 };
					if (::poll (&device, 1, 0) > 0 && (device.revents & (POLLERR | POLLHUP | POLLNVAL)))
						throw std::runtime_error ("Terminal input failed");
					return Deliver (g_Input.FlushEscape (), height, width);
				}
				if (!n) timeout (0);
#if defined(KEY_MOUSE) && defined(BUTTON1_CLICKED) && defined(BUTTON1_DOUBLE_CLICKED)
				if (native == KEY_MOUSE) return Deliver (ReadMouse (height, width), height, width);
#endif
				const auto translated = TranslateKey (native);
				if (translated == KEY_NONE) g_Input.InvalidUnit ();
				const int key = g_Input.Feed (translated, height, width);
				if (key != KEY_NONE) return Deliver (key, height, width);
			}
			return KEY_NONE;
		}

		bool IsMetaContinuation ()
		{
			return g_Input.IsMetaContinuation ();
		}

		bool EnableMouse (bool enabled)
		{
			if (!g_Initialized) return false;
			if (g_Input.MouseEnabled () == enabled) return true;
#if defined(KEY_MOUSE) && defined(BUTTON1_CLICKED) && defined(BUTTON1_DOUBLE_CLICKED)
			if (enabled)
			{
				mmask_t mask = BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED;
#if defined(BUTTON4_PRESSED) && defined(BUTTON5_PRESSED)
				mask |= BUTTON4_PRESSED | BUTTON5_PRESSED;
#endif
				if (!(mousemask (mask, &g_PreviousMouseMask) & BUTTON1_CLICKED))
				{
					mousemask (g_PreviousMouseMask, nullptr);
					return false;
				}
			}
			else
				mousemask (g_PreviousMouseMask, nullptr);
			g_Input.SetMouse (enabled);
			return true;
#else
			return false;
#endif
		}

		PointerEvent LastPointer ()
		{
			return g_Input.LastPointer ();
		}

		std::string_view TakePaste ()
		{
			return g_Input.TakePaste ();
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

		bool SupportsExtendedPairs ()
		{
#if defined(NCURSES_EXT_COLORS) && defined(NCURSES_EXT_FUNCS) \
	&& (NCURSES_VERSION_MAJOR > 6 || (NCURSES_VERSION_MAJOR == 6 && NCURSES_VERSION_MINOR >= 1))
			return g_Initialized;
#else
			return false;
#endif
		}

		bool InitExtendedPair (int pair, int foreground, int background)
		{
			// Earlier headers can define both extensions without
			// declaring init_extended_pair, which arrived in ncurses 6.1.
#if defined(NCURSES_EXT_COLORS) && defined(NCURSES_EXT_FUNCS) \
	&& (NCURSES_VERSION_MAJOR > 6 || (NCURSES_VERSION_MAJOR == 6 && NCURSES_VERSION_MINOR >= 1))
			if (!g_Initialized || pair <= 0 || pair >= COLOR_PAIRS) return false;
			if (foreground < COLOR_DEFAULT || foreground > 0xFFFFFF) return false;
			if (background < COLOR_DEFAULT || background > 0xFFFFFF) return false;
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
