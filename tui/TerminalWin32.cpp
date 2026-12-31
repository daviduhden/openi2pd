/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TerminalWin32.
 *
 * Implements the terminal boundary on the Win32 console using
 * virtual-terminal output and the alternate screen. It enables VT
 * processing, disables line and echo input, diffs a cell buffer into
 * UTF-8 updates, and translates native and VT input records, including
 * surrogate pairs, control chords and optional pointer events.
 * An attached console is required. Redirection fails at startup.
 *
 */

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "Terminal.h"
#include "TerminalInput.h"
#include "TerminalText.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>

namespace i2p
{
namespace tui
{
	namespace terminal
	{
		namespace
		{
			struct Cell
			{
				std::string text;
				int attributes = ATTR_NORMAL;
				int width = 1;
				bool continuation = false;
			};

			struct PairSpec
			{
				int foreground = COLOR_DEFAULT;
				int background = COLOR_DEFAULT;
				bool configured = false;
				bool rgb = false;
			};

			bool AsciiContains (std::string_view value, std::string_view token)
			{
				if (token.empty () || token.size () > value.size ()) return false;
				for (std::size_t offset = 0; offset + token.size () <= value.size (); ++offset)
				{
					bool match = true;
					for (std::size_t index = 0; index < token.size (); ++index)
					{
						char a = value[offset + index];
						char b = token[index];
						if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
						if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
						if (a != b)
						{
							match = false;
							break;
						}
					}
					if (match) return true;
				}
				return false;
			}

			bool EnvironmentText (const char * name, char * value, DWORD size)
			{
				const DWORD length = GetEnvironmentVariableA (name, value, size);
				return length > 0 && length < size;
			}

			bool HasTrueColorHint ()
			{
				char value[128] = { };
				if (EnvironmentText ("COLORTERM", value, static_cast<DWORD> (sizeof (value))))
				{
					const std::string_view hint (value);
					if (AsciiContains (hint, "truecolor") || AsciiContains (hint, "24bit")) return true;
				}
				char session[128] = { };
				return EnvironmentText ("WT_SESSION", session, static_cast<DWORD> (sizeof (session)));
			}

			// One console belongs to the console thread, as with ncurses.
			// These globals guard initialization; they do not synchronize.
			//
			// g_Front is what has been painted on screen, g_Back is the cell
			// grid the application writes. Refresh() diffs back against front
			// and then adopts back as front, so nothing is emitted twice. Both
			// are rebuilt on a size change, which forces a full repaint of the
			// new geometry instead of trying to map the old cells.
			HANDLE g_Output = INVALID_HANDLE_VALUE;
			HANDLE g_Input = INVALID_HANDLE_VALUE;
			DWORD g_SavedOutputMode = 0;
			DWORD g_SavedInputMode = 0;
			bool g_OutputModeSaved = false;
			bool g_InputModeSaved = false;
			bool g_Initialized = false;
			bool g_AltScreen = false;
			bool g_VirtualInput = false;
			bool g_MouseAttempted = false;
			bool g_Redraw = false;
			bool g_TrueColor = false;
			CONSOLE_CURSOR_INFO g_SavedCursor { };
			bool g_CursorSaved = false;
			input::Decoder g_Decoder;
			const char * g_Error = nullptr;

			int g_Height = 0;
			int g_Width = 0;
			int g_Top = 0;
			int g_Left = 0;
			std::vector<Cell> g_Front;
			std::vector<Cell> g_Back;

			int g_Attribute = ATTR_NORMAL;
			int g_CursorRow = 0;
			int g_CursorColumn = 0;
			int g_WantedRow = 0;
			int g_WantedColumn = 0;
			int g_PhysicalRow = 0;
			int g_PhysicalColumn = -1;
			bool g_CursorVisible = false;
			bool g_CursorVisibilityEmitted = false;

			int g_ColorCount = 256;
			int g_ColorPairCount = MAX_PAIR + 1;
			std::array<PairSpec, MAX_PAIR + 1> g_Pairs { };

			// A native record produces at most three UTF-8 tail bytes.
			// Drain these before accepting another record.
			std::array<int, 3> g_PendingKeys { };
			std::size_t g_PendingCount = 0;
			input::Utf16 g_Utf16;

			Cell BlankCell ()
			{
				Cell cell;
				cell.text = " ";
				cell.width = 1;
				return cell;
			}

			// Restoring the terminal must work during allocation failure.
			bool WriteMode (std::wstring_view sequence) noexcept
			{
				while (!sequence.empty ())
				{
					DWORD written = 0;
					if (!WriteConsoleW (g_Output, sequence.data (), static_cast<DWORD> (sequence.size ()), &written,
							nullptr)
						|| !written)
						return false;
					sequence.remove_prefix (written);
				}
				return true;
			}

			enum class WriteResult { Complete, Interrupted, Failed };

			WriteResult WriteUtf8 (std::string_view text)
			{
				if (text.empty ()) return WriteResult::Complete;
				if (!g_Output || g_Output == INVALID_HANDLE_VALUE || text.size () > static_cast<std::size_t> (INT_MAX))
					return WriteResult::Failed;
				const auto bytes = static_cast<int> (text.size ());
				const int length = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, text.data (), bytes, nullptr, 0);
				if (length <= 0) return WriteResult::Failed;
				std::wstring wide (static_cast<std::size_t> (length), L'\0');
				terminal::text::EraseOnExit eraseWide (wide);
				if (MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, text.data (), bytes, wide.data (), length) != length)
					return WriteResult::Failed;
				auto high = [] (wchar_t unit) { return unit >= 0xD800 && unit <= 0xDBFF; };
				std::size_t offset = 0;
				while (offset < wide.size ())
				{
					DWORD chunk = static_cast<DWORD> (std::min<std::size_t> (wide.size () - offset, 32768));
					if (high (wide[offset + chunk - 1])) --chunk;
					if (!chunk) return WriteResult::Failed;
					DWORD written = 0;
					if (!WriteConsoleW (g_Output, wide.data () + offset, chunk, &written, nullptr))
						return GetLastError () == ERROR_OPERATION_ABORTED ? WriteResult::Interrupted : WriteResult::Failed;
					if (!written || written > chunk || high (wide[offset + written - 1])) return WriteResult::Failed;
					offset += written;
				}
				return WriteResult::Complete;
			}

			bool SameWindow (const SMALL_RECT & window)
			{
				return g_Height > 0 && g_Width > 0 && window.Top == g_Top && window.Left == g_Left
					&& std::min (window.Bottom - g_Top + 1, MaxRows) == g_Height
					&& std::min (window.Right - g_Left + 1, MaxColumns) == g_Width;
			}

			// A window can scroll inside the buffer without a size
			// notification. Never dispatch against a different viewport.
			int Deliver (int key)
			{
				if (key == KEY_RESIZE) return key;
				CONSOLE_SCREEN_BUFFER_INFO info { };
				if (!GetConsoleScreenBufferInfo (g_Output, &info))
				{
					if (GetLastError () == ERROR_OPERATION_ABORTED) return g_Decoder.DiscardForResize (key);
					throw std::runtime_error ("Terminal geometry unavailable");
				}
				return SameWindow (info.srWindow) ? key : g_Decoder.DiscardForResize (key);
			}

			bool UpdateSize ()
			{
				CONSOLE_SCREEN_BUFFER_INFO info { };
				if (!GetConsoleScreenBufferInfo (g_Output, &info)) return false;
				if (SameWindow (info.srWindow)) return true;
				// Console windows use signed shorts. Never allocate a
				// pair of native grids for rows the layout cannot draw.
				const int width = std::min (info.srWindow.Right - info.srWindow.Left + 1, MaxColumns);
				const int height = std::min (info.srWindow.Bottom - info.srWindow.Top + 1, MaxRows);
				if (width < 1 || height < 1) return false;
				if (width == g_Width && height == g_Height) g_Redraw = true;
				g_Width = width;
				g_Height = height;
				g_Top = info.srWindow.Top;
				g_Left = info.srWindow.Left;
				try
				{
					// Empty front cells differ from real spaces. A resize
					// must erase stale text even on newly blank rows.
					const auto cells = static_cast<std::size_t> (width) * height;
					g_Front.assign (cells, Cell { });
					g_Back.assign (cells, BlankCell ());
				}
				catch (...)
				{
					g_Width = 0;
					g_Height = 0;
					g_Front.clear ();
					g_Back.clear ();
					return false;
				}
				g_CursorRow = std::clamp (g_CursorRow, 0, g_Height - 1);
				g_CursorColumn = std::clamp (g_CursorColumn, 0, g_Width - 1);
				g_WantedRow = std::clamp (g_WantedRow, 0, g_Height - 1);
				g_WantedColumn = std::clamp (g_WantedColumn, 0, g_Width - 1);
				g_PhysicalRow = 0;
				g_PhysicalColumn = -1;
				return true;
			}

			void RestoreConsole ()
			{
				// Idempotent by construction: every flag is cleared as its
				// effect is undone, so the normal Shutdown path, an error path
				// after a partially successful Init and a fatal read/write
				// error can all call it once. The console modes are restored
				// last because the VT sequences need them still enabled, and
				// the alternate-screen exit is emitted only when this run
				// actually entered it.
				if (g_AltScreen)
				{
					if (g_MouseAttempted) WriteMode (L"\x1b[?1000l\x1b[?1006l");
					if (g_VirtualInput) WriteMode (L"\x1b[?2004l");
					WriteMode (L"\x1b[0m\x1b[?25h\x1b[?7h\x1b[?1049l");
				}
				g_AltScreen = false;
				g_VirtualInput = false;
				g_MouseAttempted = false;
				g_Redraw = false;
				g_TrueColor = false;
				g_Decoder.Reset ();
				g_PendingKeys.fill (0);
				g_PendingCount = 0;
				g_Utf16 = { };
				if (g_CursorSaved)
				{
					SetConsoleCursorInfo (g_Output, &g_SavedCursor);
					g_CursorSaved = false;
				}
				if (g_InputModeSaved && g_Input != INVALID_HANDLE_VALUE)
				{
					// Quick Edit and Insert mode changes require the
					// extended flag. Restore those bits before restoring
					// a caller's mode word that omits the flag.
					if (!(g_SavedInputMode & ENABLE_EXTENDED_FLAGS))
						SetConsoleMode (g_Input, g_SavedInputMode | ENABLE_EXTENDED_FLAGS);
					SetConsoleMode (g_Input, g_SavedInputMode);
					g_InputModeSaved = false;
				}
				if (g_OutputModeSaved && g_Output != INVALID_HANDLE_VALUE)
				{
					SetConsoleMode (g_Output, g_SavedOutputMode);
					g_OutputModeSaved = false;
				}
				g_Initialized = false;
				g_Front.clear ();
				g_Back.clear ();
				g_Height = 0;
				g_Width = 0;
			}

			std::string CursorTo (int row, int column)
			{
				return "\x1b[" + std::to_string (row + 1) + ";" + std::to_string (column + 1) + "H";
			}

			int BlankTailStart (int row)
			{
				const int rowOffset = row * g_Width;
				int column = g_Width;
				while (column > 0)
				{
					const Cell & cell = g_Back[rowOffset + column - 1];
					if (cell.continuation || cell.width != 1 || cell.attributes != ATTR_NORMAL || cell.text != " ")
						break;
					--column;
				}
				return column;
			}

			void AppendColor (std::string & sequence, int index, bool foreground, bool rgb)
			{
				if (index < 0) return;
				if (rgb)
				{
					sequence += foreground ? ";38;2;" : ";48;2;";
					sequence += std::to_string ((index >> 16) & 0xFF);
					sequence += ';';
					sequence += std::to_string ((index >> 8) & 0xFF);
					sequence += ';';
					sequence += std::to_string (index & 0xFF);
				}
				else if (g_ColorCount >= 256)
				{
					sequence += foreground ? ";38;5;" : ";48;5;";
					sequence += std::to_string (index & 0xFF);
				}
				else if (g_ColorCount >= 16)
				{
					const int value = index & 15;
					int code = 0;
					if (foreground)
						code = value >= 8 ? 90 + (value - 8) : 30 + value;
					else
						code = value >= 8 ? 100 + (value - 8) : 40 + value;
					sequence += ";" + std::to_string (code);
				}
				else if (g_ColorCount >= 8)
				{
					const int code = (foreground ? 30 : 40) + (index & 7);
					sequence += ";" + std::to_string (code);
				}
			}

			std::string BuildSgr (int attributes)
			{
				std::string sequence = "\x1b[0";
				if (attributes & ATTR_BOLD) sequence += ";1";
				if (attributes & ATTR_DIM) sequence += ";2";
				if (attributes & ATTR_UNDERLINE) sequence += ";4";
				if (attributes & ATTR_REVERSE) sequence += ";7";
				const int pair = (attributes >> PAIR_SHIFT) & PAIR_MASK;
				if (pair > 0 && pair <= MAX_PAIR && g_Pairs[pair].configured)
				{
					AppendColor (sequence, g_Pairs[pair].foreground, true, g_Pairs[pair].rgb);
					AppendColor (sequence, g_Pairs[pair].background, false, g_Pairs[pair].rgb);
				}
				sequence += "m";
				return sequence;
			}

			using text::Encode;

			void QueueTail (int key)
			{
				if (g_PendingCount >= g_PendingKeys.size ()) throw std::runtime_error ("Invalid terminal key");
				g_PendingKeys[g_PendingCount++] = key;
			}

			int QueueUtf8 (std::uint32_t codePoint)
			{
				std::string encoded;
				encoded.reserve (4);
				text::EraseOnExit eraseEncoded (encoded);
				text::AppendEncoded (encoded, codePoint);
				for (std::size_t i = encoded.size (); i > 1; --i)
					QueueTail (static_cast<unsigned char> (encoded[i - 1]));
				return static_cast<unsigned char> (encoded[0]);
			}

			int TranslateMouse (const MOUSE_EVENT_RECORD & event)
			{
				if (!g_Decoder.MouseEnabled ()
					|| (event.dwControlKeyState
						& (SHIFT_PRESSED | LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED | LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)))
					return KEY_NONE;
				PointerAction action;
				if (event.dwEventFlags == MOUSE_WHEELED)
				{
					const auto delta = static_cast<SHORT> (HIWORD (event.dwButtonState));
					if (!delta || LOWORD (event.dwButtonState)) return KEY_NONE;
					action = delta > 0 ? PointerAction::ScrollUp : PointerAction::ScrollDown;
				}
				else if ((event.dwEventFlags == 0 || event.dwEventFlags == DOUBLE_CLICK)
					&& event.dwButtonState == FROM_LEFT_1ST_BUTTON_PRESSED)
					action = event.dwEventFlags == DOUBLE_CLICK ? PointerAction::Activate : PointerAction::Select;
				else
					return KEY_NONE;

				return g_Decoder.Pointer (
					{ event.dwMousePosition.Y, event.dwMousePosition.X, action }, g_Height, g_Width, g_Top, g_Left);
			}

			int TranslateKey (const KEY_EVENT_RECORD & key)
			{
				// Ctrl-letter arrives as the matching C0 byte, so Ctrl-C is 3
				// and the main loop sees the same value as under ncurses. The
				// C0 mapping requires control without alt because AltGr reports
				// Ctrl+Alt on many layouts and must still produce text. A high
				// surrogate is remembered until its low half arrives and is
				// cleared by any other key, so a lost half can never pair with
				// an unrelated character later.
				const DWORD state = key.dwControlKeyState;
				const bool shift = (state & SHIFT_PRESSED) != 0;
				const bool control = (state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
				const bool alt = (state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0;
				const WORD virtualKey = key.wVirtualKeyCode;
				const wchar_t character = key.uChar.UnicodeChar;
				const auto scalar = g_Utf16.Feed (static_cast<std::uint16_t> (character), key.wRepeatCount);
				if (scalar == input::Utf16::Pending) return KEY_NONE;
				if (scalar == input::Utf16::Invalid)
				{
					// Keep a possible frame delimiter, but never let
					// an interrupting key submit the remaining prefix.
					if (character == 27 || virtualKey == VK_ESCAPE) g_Decoder.InterruptedEscape ();
					return KEY_PASTE_REJECTED;
				}
				if (scalar > 0xFFFF) return QueueUtf8 (scalar);

				// Treat text as a single bounded insertion. A held key
				// cannot repeat a submission or advance a review page.
				// Reject ambiguous edits before the field can submit.
				if (key.wRepeatCount > 1)
				{
					if (!character && (virtualKey == VK_SHIFT || virtualKey == VK_CONTROL || virtualKey == VK_MENU))
						return KEY_NONE;
					if (virtualKey == VK_CANCEL || character == KEY_CTRL_C) return KEY_CTRL_C;
					if (virtualKey == VK_ESCAPE || character == 27) return 27;
					if (virtualKey == VK_UP || virtualKey == VK_DOWN || virtualKey == VK_LEFT || virtualKey == VK_RIGHT)
						return virtualKey == VK_UP ? KEY_UP : virtualKey == VK_DOWN ? KEY_DOWN
							: virtualKey == VK_LEFT ? KEY_LEFT : KEY_RIGHT;
					if (control != alt || virtualKey == VK_DELETE || virtualKey == VK_INSERT
						|| virtualKey == VK_RETURN || virtualKey == VK_BACK || virtualKey == VK_TAB)
						return KEY_PASTE_REJECTED;
					return g_Decoder.RepeatText (scalar, key.wRepeatCount);
				}

				switch (virtualKey)
				{
				case VK_UP: return KEY_UP;
				case VK_DOWN: return KEY_DOWN;
				case VK_LEFT: return KEY_LEFT;
				case VK_RIGHT: return KEY_RIGHT;
				case VK_HOME: return KEY_HOME;
				case VK_END: return KEY_END;
				case VK_PRIOR: return KEY_PPAGE;
				case VK_NEXT: return KEY_NPAGE;
				case VK_INSERT: return KEY_IC;
				case VK_DELETE: return KEY_DC;
				case VK_BACK: return KEY_BACKSPACE;
				case VK_RETURN: return KEY_ENTER;
				case VK_ESCAPE: return 27;
				case VK_CANCEL: return 3; // Ctrl-Break follows the Ctrl-C path
				case VK_TAB: return shift ? KEY_BTAB : '\t';
				case VK_F1: return KEY_F1;
				case VK_F2: return KEY_F2;
				case VK_F3: return KEY_F3;
				case VK_F4: return KEY_F4;
				case VK_F5: return KEY_F5;
				case VK_F6: return KEY_F6;
				case VK_F7: return KEY_F7;
				case VK_F8: return KEY_F8;
				case VK_F9: return KEY_F9;
				case VK_F10: return KEY_F10;
				case VK_F11: return KEY_F11;
				case VK_F12: return KEY_F12;
				default: break;
				}

				// Ctrl-letter arrives as the matching C0 byte.  Ctrl-C is
				// therefore 3 and is handled by the shared main loop.
				if (control && !alt && virtualKey >= 'A' && virtualKey <= 'Z')
					return static_cast<int> (virtualKey - 'A' + 1);
				if (control && !alt && (virtualKey == VK_SPACE || (!character && virtualKey == '2')))
					return KEY_MARK;
				if (const int meta = input::MetaLetter (virtualKey, character, alt, control, shift); meta != KEY_NONE)
				{
					QueueTail (meta);
					return 27;
				}

				// VT text records carry no native key code. A zero
				// byte here is data, unlike a bare modifier key.
				if (character == 0) return g_VirtualInput && !virtualKey ? KEY_MARK : KEY_NONE;
				if (character < 0x80) return static_cast<int> (character);
				return QueueUtf8 (static_cast<std::uint32_t> (character));
			}
		}

		bool Init ()
		{
			g_Error = nullptr;
			if (g_Initialized) return true;

			g_Output = GetStdHandle (STD_OUTPUT_HANDLE);
			g_Input = GetStdHandle (STD_INPUT_HANDLE);
			if (!g_Output || g_Output == INVALID_HANDLE_VALUE)
			{
				g_Error = "standard output is not available";
				return false;
			}
			if (!g_Input || g_Input == INVALID_HANDLE_VALUE)
			{
				g_Error = "standard input is not available";
				return false;
			}
			if (!GetConsoleMode (g_Output, &g_SavedOutputMode))
			{
				g_Error = "standard output is redirected; a console is required";
				g_Output = INVALID_HANDLE_VALUE;
				return false;
			}
			g_OutputModeSaved = true;
			g_CursorSaved = GetConsoleCursorInfo (g_Output, &g_SavedCursor) != FALSE;
			if (!GetConsoleMode (g_Input, &g_SavedInputMode))
			{
				g_Error = "standard input is redirected; a console is required";
				RestoreConsole ();
				return false;
			}
			g_InputModeSaved = true;

			// Do not allocate a console: a redirected or detached process
			// must fail instead of taking over the parent's terminal.
			if (!SetConsoleMode (
					g_Output, g_SavedOutputMode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
			{
				g_Error = "the console does not support virtual terminal processing";
				RestoreConsole ();
				return false;
			}

			DWORD inputMode = g_SavedInputMode;
			inputMode &= ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT | ENABLE_QUICK_EDIT_MODE
				| ENABLE_MOUSE_INPUT);
			inputMode |= ENABLE_EXTENDED_FLAGS | ENABLE_WINDOW_INPUT;
			// VT-enabled consoles expose the paste delimiters as key
			// records. Keep ReadConsoleInputW for resize and native
			// records on both paths. Older hosts retain native keys.
#ifdef ENABLE_VIRTUAL_TERMINAL_INPUT
			inputMode &= ~ENABLE_VIRTUAL_TERMINAL_INPUT;
			g_VirtualInput = SetConsoleMode (g_Input, inputMode | ENABLE_VIRTUAL_TERMINAL_INPUT) != FALSE;
#endif
			if (!g_VirtualInput && !SetConsoleMode (g_Input, inputMode))
			{
				g_Error = "unable to configure console input";
				RestoreConsole ();
				return false;
			}

			if (!UpdateSize ())
			{
				g_Error = "unable to size the console screen buffer";
				RestoreConsole ();
				return false;
			}

			g_TrueColor = HasTrueColorHint ();
			g_ColorCount = g_TrueColor ? 0x1000000 : 256;
			g_ColorPairCount = MAX_PAIR + 1;
			g_Pairs.fill (PairSpec { });
			g_Attribute = ATTR_NORMAL;
			g_CursorRow = 0;
			g_CursorColumn = 0;
			g_WantedRow = 0;
			g_WantedColumn = 0;
			g_PhysicalRow = 0;
			g_PhysicalColumn = -1;
			g_CursorVisible = false;
			g_CursorVisibilityEmitted = false;
			g_PendingKeys.fill (0);
			g_PendingCount = 0;
			g_Utf16 = { };

			g_AltScreen = true;
			if (!WriteMode (L"\x1b[?1049h\x1b[?7l\x1b[?25l\x1b[2J\x1b[H")
				|| (g_VirtualInput && !WriteMode (L"\x1b[?2004h")))
			{
				g_Error = "unable to write to the console";
				RestoreConsole ();
				return false;
			}

			g_Initialized = true;
			return true;
		}

		void Shutdown ()
		{
			if (!g_Initialized && !g_AltScreen && !g_OutputModeSaved && !g_InputModeSaved) return;
			RestoreConsole ();
		}

		const char * LastError ()
		{
			return g_Error;
		}

		void Dimensions (int & height, int & width)
		{
			height = 0;
			width = 0;
			// A failed query cannot authorize a prompt on old geometry.
			if (!g_Initialized || !UpdateSize ()) return;
			height = g_Height;
			width = g_Width;
		}

		void Clear ()
		{
			if (!g_Initialized) return;
			g_Back.assign (static_cast<std::size_t> (g_Width) * g_Height, BlankCell ());
		}

		void Move (int row, int column)
		{
			if (!g_Initialized || g_Width <= 0 || g_Height <= 0) return;
			g_CursorRow = std::clamp (row, 0, g_Height - 1);
			g_CursorColumn = std::clamp (column, 0, g_Width - 1);
			g_WantedRow = g_CursorRow;
			g_WantedColumn = g_CursorColumn;
		}

		void Put (std::string_view text, int limit)
		{
			// A wide glyph occupies a lead and a continuation cell.
			// Marks belong only to a base written in this call, even
			// when that base exactly fills the column budget.
			if (!g_Initialized || text.empty () || limit == 0 || g_Width <= 0 || g_Height <= 0) return;
			if (limit > 0) text = text.substr (0, terminal::text::FitLength (text, limit));
			Cell * base = nullptr;
			std::size_t offset = 0;
			while (offset < text.size ())
			{
				const auto unit = terminal::text::DisplayUnit (text, offset);
				offset += unit.length;

				const int width = unit.width;
				if (width == 0)
				{
					if (base) base->text += Encode (unit.codePoint);
					continue;
				}

				if (g_CursorRow >= g_Height || width > g_Width) break;
				if (g_CursorColumn >= g_Width)
				{
					g_CursorColumn = 0;
					++g_CursorRow;
				}
				if (width == 2 && g_CursorColumn + 1 >= g_Width)
				{
					g_CursorColumn = 0;
					++g_CursorRow;
				}
				if (g_CursorRow >= g_Height) break;

				// An overlay can intersect either half of an earlier
				// glyph. Clear any other half outside the new span.
				base = &g_Back[g_CursorRow * g_Width + g_CursorColumn];
				if (g_CursorColumn && base->continuation) base[-1] = BlankCell ();
				if (g_CursorColumn + width < g_Width && base[width].continuation) base[width] = BlankCell ();
				*base = { Encode (unit.codePoint), g_Attribute, width, false };
				if (width == 2) base[1] = { { }, g_Attribute, 0, true };
				g_CursorColumn += width;
			}
			g_WantedRow = std::clamp (g_CursorRow, 0, g_Height - 1);
			g_WantedColumn = std::clamp (g_CursorColumn, 0, g_Width - 1);
		}

		void ClearToEol ()
		{
			if (!g_Initialized || g_Width <= 0 || g_CursorRow >= g_Height || g_CursorColumn >= g_Width) return;
			const int rowOffset = g_CursorRow * g_Width;
			if (g_CursorColumn && g_Back[rowOffset + g_CursorColumn].continuation)
				g_Back[rowOffset + g_CursorColumn - 1] = BlankCell ();
			for (int column = g_CursorColumn; column < g_Width; ++column)
				g_Back[rowOffset + column] = BlankCell ();
		}

		void SetAttribute (int attributes)
		{
			g_Attribute = attributes;
		}

		void Refresh ()
		{
			// One batched WriteUtf8 per frame: the whole diff is assembled
			// first so a slow console cannot interleave a half-painted screen.
			// The cursor is only moved when the next changed cell is not the
			// current physical position, SGR state is tracked so a reset is
			// emitted only on a real attribute change, and a blank row tail
			// becomes one clear-to-end-of-line. g_Front is adopted only after
			// the write succeeded. Retry a resize or interrupted output
			// in full and fail closed on permanent console errors.
			if (!g_Initialized) return;
			std::string output;
			text::EraseOnExit eraseOutput (output);
			int currentAttributes = -1;
			int physicalRow = g_PhysicalRow;
			int physicalColumn = g_PhysicalColumn;
			bool cursorVisibility = g_CursorVisibilityEmitted;

			for (int row = 0; row < g_Height; ++row)
			{
				const int rowOffset = row * g_Width;
				const int blankTail = BlankTailStart (row);
				for (int column = 0; column < g_Width; ++column)
				{
					const Cell & next = g_Back[rowOffset + column];
					const Cell & previous = g_Front[rowOffset + column];
					if (next.continuation) continue;
					if (previous.continuation == next.continuation && previous.text == next.text
						&& previous.attributes == next.attributes && previous.width == next.width)
						continue;

					if (physicalRow != row || physicalColumn != column)
					{
						output += CursorTo (row, column);
						physicalRow = row;
						physicalColumn = column;
					}
					if (column >= blankTail)
					{
						// Clear-to-end-of-line is cheaper than a run of
						// spaces and keeps the buffered diff exact: every
						// remaining cell in this row is already blank.
						if (currentAttributes != ATTR_NORMAL)
						{
							output += BuildSgr (ATTR_NORMAL);
							currentAttributes = ATTR_NORMAL;
						}
						output += "\x1b[K";
						physicalColumn = -1;
						break;
					}
					if (currentAttributes != next.attributes)
					{
						output += BuildSgr (next.attributes);
						currentAttributes = next.attributes;
					}
					output += next.text;
					physicalColumn += next.width;
					if (physicalColumn >= g_Width) physicalColumn = -1;
				}
			}

			if (g_CursorVisible)
			{
				const int wantedRow = std::clamp (g_WantedRow, 0, std::max (0, g_Height - 1));
				const int wantedColumn = std::clamp (g_WantedColumn, 0, std::max (0, g_Width - 1));
				if (physicalRow != wantedRow || physicalColumn != wantedColumn)
				{
					output += CursorTo (wantedRow, wantedColumn);
					physicalRow = wantedRow;
					physicalColumn = wantedColumn;
				}
			}

			if (cursorVisibility != g_CursorVisible)
			{
				output += g_CursorVisible ? "\x1b[?25h" : "\x1b[?25l";
				cursorVisibility = g_CursorVisible;
			}
			if (output.empty ()) return;
			if (const auto result = WriteUtf8 (output); result != WriteResult::Complete)
			{
				const auto rows = g_Height, columns = g_Width, top = g_Top, left = g_Left;
				if (UpdateSize () && (result == WriteResult::Interrupted || rows != g_Height || columns != g_Width
						|| top != g_Top || left != g_Left))
				{
					g_Front.assign (g_Back.size (), Cell { });
					g_PhysicalColumn = -1;
					g_CursorVisibilityEmitted = !g_CursorVisible;
					g_Redraw = true;
					return;
				}
				g_Error = "failed to write to the console";
				throw std::runtime_error (g_Error);
			}
			g_Front = g_Back;
			g_PhysicalRow = physicalRow;
			g_PhysicalColumn = physicalColumn;
			g_CursorVisibilityEmitted = cursorVisibility;
		}

		void ShowCursor (bool visible)
		{
			g_CursorVisible = visible;
		}

		int ReadKey (int timeoutMilliseconds)
		{
			if (!g_Initialized) return KEY_NONE;
			const auto pending = g_Decoder.BeginRead (std::exchange (g_Redraw, false));
			if (pending != KEY_NONE) return Deliver (pending);
			const ULONGLONG deadline
				= timeoutMilliseconds < 0 ? 0 : GetTickCount64 () + static_cast<ULONGLONG> (timeoutMilliseconds);

			for (int n = 0; n < input::MaxRecordsPerRead; ++n)
			{
				int key = KEY_NONE;
				if (g_PendingCount)
				{
					// Queue tails of UTF-8 and Alt letters through the same
					// decoder as the first byte, even during a paste.
					key = std::exchange (g_PendingKeys[--g_PendingCount], 0);
				}
				else
				{
					// Discarded mouse movements and key-up records must
					// never renew the original wait.
					const auto now = GetTickCount64 ();
					if (n && timeoutMilliseconds >= 0 && now >= deadline) return KEY_NONE;
					DWORD wait = timeoutMilliseconds < 0 ? INFINITE
						: now < deadline				 ? static_cast<DWORD> (deadline - now)
														 : 0;
					if (g_Decoder.AwaitingEscape ()) wait = std::min<DWORD> (wait, 40);
					const DWORD result = WaitForSingleObject (g_Input, wait);
					if (result == WAIT_TIMEOUT) return Deliver (g_Decoder.FlushEscape ());
					if (result != WAIT_OBJECT_0) throw std::runtime_error ("Terminal wait failed");

					INPUT_RECORD record { };
					DWORD count = 0;
					if (!ReadConsoleInputW (g_Input, &record, 1, &count))
					{
						if (GetLastError () == ERROR_OPERATION_ABORTED) return KEY_NONE;
						throw std::runtime_error ("Terminal input failed");
					}
					if (!count) return KEY_NONE;
					if (record.EventType == WINDOW_BUFFER_SIZE_EVENT)
						key = KEY_RESIZE;
					else if (record.EventType == MOUSE_EVENT)
					{
						key = TranslateMouse (record.Event.MouseEvent);
						if (key == KEY_POINTER) return Deliver (key);
					}
					else if (record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown)
					{
						key = TranslateKey (record.Event.KeyEvent);
					}
					if (record.EventType == KEY_EVENT) SecureZeroMemory (&record, sizeof (record));
				}
				const auto translated = g_Decoder.Feed (key, g_Height, g_Width);
				if (translated != KEY_NONE) return Deliver (translated);
			}
			return KEY_NONE;
		}

		bool IsMetaContinuation ()
		{
			return g_Decoder.IsMetaContinuation ();
		}

		bool EnableMouse (bool enabled)
		{
			if (!g_Initialized) return false;
			if (g_Decoder.MouseEnabled () == enabled) return true;
			DWORD previous = 0;
			if (!GetConsoleMode (g_Input, &previous)) return false;
			const DWORD mode = enabled ? previous | ENABLE_MOUSE_INPUT : previous & ~ENABLE_MOUSE_INPUT;
			if (!SetConsoleMode (g_Input, mode)) return false;
			if (g_VirtualInput && enabled) g_MouseAttempted = true;
			if (g_VirtualInput && !WriteMode (enabled ? L"\x1b[?1006h\x1b[?1000h" : L"\x1b[?1000l\x1b[?1006l"))
			{
				// Restore both layers after a partial VT write.
				WriteMode (enabled ? L"\x1b[?1000l\x1b[?1006l" : L"\x1b[?1006h\x1b[?1000h");
				SetConsoleMode (g_Input, previous);
				return false;
			}
			g_Decoder.SetMouse (enabled);
			return true;
		}

		PointerEvent LastPointer ()
		{
			return g_Decoder.LastPointer ();
		}

		std::string_view TakePaste ()
		{
			return g_Decoder.TakePaste ();
		}

		bool HasColors ()
		{
			return g_Initialized && g_ColorCount >= 8;
		}

		bool StartColor ()
		{
			return g_Initialized && g_ColorCount >= 8;
		}

		int ColorCount ()
		{
			return g_Initialized ? g_ColorCount : 0;
		}

		int ColorPairCount ()
		{
			return g_Initialized ? g_ColorPairCount : 0;
		}

		bool UseDefaultColors ()
		{
			return g_Initialized;
		}

		bool InitPair (int pair, int foreground, int background)
		{
			if (!g_Initialized || pair <= 0 || pair > MAX_PAIR) return false;
			if (foreground < COLOR_DEFAULT || foreground > 255) return false;
			if (background < COLOR_DEFAULT || background > 255) return false;
			g_Pairs[pair] = { foreground, background, true, false };
			return true;
		}

		bool SupportsExtendedPairs ()
		{
			return g_Initialized && g_TrueColor;
		}

		bool InitExtendedPair (int pair, int foreground, int background)
		{
			// 24-bit SGR is advertised only when the host sets COLORTERM
			// or Windows Terminal's WT_SESSION hint; other VT consoles
			// keep the existing 256-colour fallback.
			if (!g_Initialized || !g_TrueColor || pair <= 0 || pair > MAX_PAIR) return false;
			if (foreground < COLOR_DEFAULT || foreground > 0xFFFFFF) return false;
			if (background < COLOR_DEFAULT || background > 0xFFFFFF) return false;
			g_Pairs[pair] = { foreground, background, true, true };
			return true;
		}
	}
}
}

#endif // _WIN32
