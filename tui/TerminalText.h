/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TerminalText.
 *
 * Portable UTF-8 unit decoding, encoding, column measurement and
 * column-budget fitting shared by the Windows console backend and its
 * compile-free regression. It carries no platform API, so the column
 * contract documented in Terminal.h can be tested on any host.
 *
 */

#ifndef OPENI2PD_TUI_TERMINAL_TEXT_H
#define OPENI2PD_TUI_TERMINAL_TEXT_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace i2p
{
namespace tui
{
	namespace terminal
	{
		/// Limit exchange to one local filename. Windows devices
		/// retain their special meaning even with a .txt suffix.
		inline bool HostsFilename (std::string_view name)
		{
			if (name.size () < 5 || name.size () > 100 || !name.ends_with (".txt")) return false;
			name.remove_suffix (4);
			if (name.find_first_not_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")
				!= name.npos)
				return false;
			std::string stem (name);
			for (auto & c : stem)
				if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + ('a' - 'A'));
			return stem != "con" && stem != "nul" && stem != "aux" && stem != "prn"
				&& !(stem.size () == 4 && (stem.starts_with ("com") || stem.starts_with ("lpt")) && stem.back () >= '0'
					&& stem.back () <= '9');
		}

		/*
		 * Terminal-column policy for UTF-8 text.
		 *
		 * Terminal.h defines `Put(text, limit)` as a column budget and
		 * requires a sequence never to be split. The ncurses backend
		 * measures that with the locale (mbrtowc/wcwidth); the Windows
		 * backend decodes UTF-8 itself, so the policy it applies lives
		 * here and can be verified without a console.
		 *
		 * The decoder is deliberately strict: an overlong form, an
		 * encoded UTF-16 surrogate, a code point above U+10FFFF, a bad
		 * continuation byte and a truncated tail all become exactly one
		 * U+FFFD unit of length one and width one.
		 *
		 * One unit per rejected byte keeps the caller's cursor advancing,
		 * matching ncurses behavior for an undecodable byte. It also keeps
		 * hostile sequences out of the VT stream and cell buffer, where
		 * the console might reinterpret them.
		 */
		namespace text
		{
			/// Unicode replacement character, emitted for malformed input.
			inline constexpr std::uint32_t REPLACEMENT_CHARACTER = 0xFFFD;

			/// Unicode line and paragraph separators are layout controls,
			/// not visible comment or label text.
			inline constexpr bool IsLineSeparator (std::uint32_t codePoint)
			{
				return codePoint == 0x2028 || codePoint == 0x2029;
			}

			/// Invisible directional and format controls that can reorder
			/// or hide neighbouring cells. They are stripped from display
			/// text rather than rendered.
			inline constexpr bool IsDirectionalOrFormatControl (std::uint32_t codePoint)
			{
				return codePoint == 0x061C || codePoint == 0x180E || (codePoint >= 0x200B && codePoint <= 0x200F)
					|| (codePoint >= 0x202A && codePoint <= 0x202E) || (codePoint >= 0x2060 && codePoint <= 0x2064)
					|| (codePoint >= 0x2066 && codePoint <= 0x206F) || codePoint == 0xFEFF
					|| (codePoint >= 0xFFF9 && codePoint <= 0xFFFB);
			}

			/// Terminal-cell backstop for a decoded code point. C0, DEL and
			/// C1 controls become a visible replacement, line separators
			/// become a space and invisible format controls become a
			/// replacement so they cannot reach the VT stream.
			inline constexpr std::uint32_t DisplayCodePoint (std::uint32_t codePoint)
			{
				if (codePoint < 0x20 || codePoint == 0x7F || (codePoint >= 0x80 && codePoint <= 0x9F)) return '?';
				if (IsLineSeparator (codePoint)) return ' ';
				if (IsDirectionalOrFormatControl (codePoint)) return '?';
				return codePoint;
			}

			/// One decoded UTF-8 unit.
			struct Unit
			{
				std::uint32_t codePoint = REPLACEMENT_CHARACTER;
				std::size_t length = 1;
				int width = 1;
			};

			/*
			 * Column width of a code point.
			 *
			 * A fixed table rather than wcwidth() because the Windows
			 * console has no locale-backed width function for the
			 * virtual-terminal stream it receives. Zero-width combining
			 * ranges count zero columns, East Asian wide/fullwidth ranges
			 * and emoji count two, and everything else counts one: an
			 * unknown glyph is charged one column, matching the fallback
			 * documented in Terminal.h.
			 *
			 * @param codePoint decoded code point.
			 * @return 0, 1 or 2 columns.
			 */
			inline int Width (std::uint32_t codePoint)
			{
				if ((codePoint >= 0x0300 && codePoint <= 0x036F) || (codePoint >= 0x1AB0 && codePoint <= 0x1AFF)
					|| (codePoint >= 0x1DC0 && codePoint <= 0x1DFF) || (codePoint >= 0x20D0 && codePoint <= 0x20FF)
					|| (codePoint >= 0xFE00 && codePoint <= 0xFE0F) || (codePoint >= 0xFE20 && codePoint <= 0xFE2F))
					return 0;
				if ((codePoint >= 0x1100 && codePoint <= 0x115F) || codePoint == 0x2329 || codePoint == 0x232A
					|| (codePoint >= 0x2E80 && codePoint <= 0xA4CF && codePoint != 0x303F)
					|| (codePoint >= 0xAC00 && codePoint <= 0xD7A3) || (codePoint >= 0xF900 && codePoint <= 0xFAFF)
					|| (codePoint >= 0xFE10 && codePoint <= 0xFE19) || (codePoint >= 0xFE30 && codePoint <= 0xFE6F)
					|| (codePoint >= 0xFF00 && codePoint <= 0xFF60) || (codePoint >= 0xFFE0 && codePoint <= 0xFFE6)
					|| (codePoint >= 0x1F300 && codePoint <= 0x1FAFF) || (codePoint >= 0x20000 && codePoint <= 0x3FFFD))
					return 2;
				return 1;
			}

			/*
			 * Decode one UTF-8 unit at `offset`.
			 *
			 * Overlong forms (C0/C1 and their three/four-byte
			 * equivalents), encoded surrogates (ED A0..BF), values above
			 * U+10FFFF (F4 90 and above), stray continuation bytes and a
			 * truncated tail are rejected as one U+FFFD unit.
			 *
			 * @param text UTF-8 text; must outlive the call.
			 * @param offset start byte; an out-of-range offset yields the
			 * replacement unit.
			 * @return decoded unit, never an invalid code point.
			 */
			inline Unit Decode (std::string_view text, std::size_t offset)
			{
				Unit unit;
				if (offset >= text.size ()) return unit;

				const auto lead = static_cast<unsigned char> (text[offset]);
				if (lead < 0x80)
				{
					unit.codePoint = lead;
					return unit;
				}

				std::size_t needed = 0;
				std::uint32_t value = 0;
				// The second byte carries the shortest-form and scalar
				// constraints; the remaining continuations are 80..BF.
				unsigned char secondMinimum = 0x80;
				unsigned char secondMaximum = 0xBF;
				if (lead >= 0xC2 && lead <= 0xDF)
				{
					needed = 1;
					value = lead & 0x1F;
				}
				else if (lead >= 0xE0 && lead <= 0xEF)
				{
					needed = 2;
					value = lead & 0x0F;
					if (lead == 0xE0)
						secondMinimum = 0xA0; // overlong below U+0800
					else if (lead == 0xED)
						secondMaximum = 0x9F; // encoded surrogates
				}
				else if (lead >= 0xF0 && lead <= 0xF4)
				{
					needed = 3;
					value = lead & 0x07;
					if (lead == 0xF0)
						secondMinimum = 0x90; // overlong below U+10000
					else if (lead == 0xF4)
						secondMaximum = 0x8F; // above U+10FFFF
				}
				else
					return unit; // C0/C1, F5..FF or a stray continuation

				if (offset + needed >= text.size ()) return unit;
				for (std::size_t index = 1; index <= needed; ++index)
				{
					const auto next = static_cast<unsigned char> (text[offset + index]);
					if (index == 1)
					{
						if (next < secondMinimum || next > secondMaximum) return unit;
					}
					else if ((next & 0xC0) != 0x80)
						return unit;
					value = (value << 6) | (next & 0x3F);
				}

				unit.codePoint = value;
				unit.length = needed + 1;
				unit.width = Width (value);
				return unit;
			}

			/*
			 * Encode one code point as UTF-8.
			 *
			 * A surrogate or a value above U+10FFFF cannot be encoded;
			 * it becomes U+FFFD so the result is always well-formed UTF-8
			 * and never contains a five-byte form.
			 *
			 * @param codePoint code point to encode.
			 * @return 1 to 4 UTF-8 bytes.
			 */
			inline std::string Encode (std::uint32_t codePoint)
			{
				if (codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF))
					codePoint = REPLACEMENT_CHARACTER;
				std::string result;
				if (codePoint < 0x80)
					result.push_back (static_cast<char> (codePoint));
				else if (codePoint < 0x800)
				{
					result.push_back (static_cast<char> (0xC0 | (codePoint >> 6)));
					result.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
				else if (codePoint < 0x10000)
				{
					result.push_back (static_cast<char> (0xE0 | (codePoint >> 12)));
					result.push_back (static_cast<char> (0x80 | ((codePoint >> 6) & 0x3F)));
					result.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
				else
				{
					result.push_back (static_cast<char> (0xF0 | (codePoint >> 18)));
					result.push_back (static_cast<char> (0x80 | ((codePoint >> 12) & 0x3F)));
					result.push_back (static_cast<char> (0x80 | ((codePoint >> 6) & 0x3F)));
					result.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
				return result;
			}

			/*
			 * Whether a byte range contains only complete UTF-8 scalars.
			 *
			 * @param text Input bytes; empty input is valid.
			 * @return False for invalid, overlong or truncated encodings.
			 */
			inline bool IsValidUtf8 (std::string_view text)
			{
				std::size_t offset = 0;
				while (offset < text.size ())
				{
					const auto unit = Decode (text, offset);
					if (unit.length == 1 && static_cast<unsigned char> (text[offset]) >= 0x80) return false;
					offset += unit.length;
				}
				return true;
			}

			/*
			 * Remove the final UTF-8 scalar without retaining its lead byte.
			 *
			 * Malformed suffixes lose only their final byte, so unrelated
			 * preceding text is preserved and repeated deletion progresses.
			 *
			 * Combining marks are separate scalars, not whole graphemes.
			 *
			 * @param value Mutable UTF-8 input; empty input is a no-op.
			 */
			inline void EraseLastUnit (std::string & value)
			{
				if (value.empty ()) return;
				std::size_t first = value.size () - 1;
				while (first > 0 && value.size () - first < 4
					&& (static_cast<unsigned char> (value[first]) & 0xC0) == 0x80)
					--first;
				const auto unit = Decode (value, first);
				if (first + unit.length == value.size ())
					value.erase (first);
				else
					value.pop_back ();
			}

			/// Modal input keeps overflow sticky until an explicit
			/// reset. A valid UTF-8 prefix can still name the wrong
			/// destination or file after a paste exceeds the cap.
			class PromptBuffer
			{
			public:
				static constexpr std::size_t Limit = 4096;

				/// Reject an oversized initial value in full.
				bool Reset (std::string_view initial = { })
				{
					m_Overflow = initial.size () > Limit;
					if (m_Overflow || initial.empty ())
						m_Value.clear ();
					else
						m_Value.assign (initial);
					return !m_Overflow;
				}

				/// Keep swallowing input until reset after overflow.
				void Append (char byte)
				{
					if (m_Overflow) return;
					if (m_Value.size () == Limit)
					{
						m_Overflow = true;
						m_Value.clear ();
					}
					else
						m_Value.push_back (byte);
				}

				void Backspace () { EraseLastUnit (m_Value); }
				bool Overflowed () const noexcept { return m_Overflow; }

				/// Borrow until the next edit. Before submitting,
				/// check overflow and validate complete UTF-8.
				std::string_view View () const noexcept { return m_Value; }

			private:
				std::string m_Value;
				bool m_Overflow = false;
			};

			/*
			 * Length in bytes of the prefix that fits a column budget.
			 *
			 * Mirrors the ncurses backend: whole sequences only, a wide
			 * glyph that would exceed the budget is not written at all,
			 * and a negative budget means "whole string". A malformed
			 * byte occupies one column, so rejected input still advances
			 * the cursor instead of stalling the row.
			 * Trailing combining marks remain with their fitting base even
			 * at the exact budget; a zero budget always returns no bytes.
			 * @param text UTF-8 text; must outlive the call.
			 * @param limit column budget, or a negative value for none.
			 * @return byte length of the fitting prefix (0..text.size()).
			 */
			inline std::size_t FitLength (std::string_view text, int limit)
			{
				if (limit == 0) return 0;
				int columns = 0;
				std::size_t offset = 0;
				while (offset < text.size ())
				{
					const Unit unit = Decode (text, offset);
					if (limit >= 0 && columns + unit.width > limit) break;
					columns += unit.width;
					offset += unit.length;
				}
				return offset;
			}
		}
	}
}
}

#endif // OPENI2PD_TUI_TERMINAL_TEXT_H
