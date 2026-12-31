/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TerminalText.
 *
 * UTF-8 decoding, encoding and column measurement shared by the
 * editor, the renderer and both terminal backends.
 *
 */

#ifndef OPENI2PD_TUI_TERMINAL_TEXT_H
#define OPENI2PD_TUI_TERMINAL_TEXT_H

#include <cstddef>
#include <cstdint>
#ifndef _WIN32
#include <cstdlib>
#include <cwchar>
#endif
#include <string>
#include <string_view>
#include "../libi2pd/TextScalar.h"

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
		 * requires a sequence never to be split. Decode is independent
		 * of the process locale. DisplayUnit measures the sanitized
		 * scalar with the backend's column policy.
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
			/// Scrub a borrowed text buffer on every exit. Reserve
			/// its final size before copying any private text.
			template <typename Char>
			class EraseOnExit
			{
			public:
				explicit EraseOnExit (std::basic_string<Char> & value) noexcept : m_Value (value) { }
				EraseOnExit (const EraseOnExit &) = delete;
				EraseOnExit & operator= (const EraseOnExit &) = delete;
				~EraseOnExit ()
				{
					volatile Char * bytes = m_Value.data ();
					for (std::size_t i = 0; i < m_Value.size (); ++i) bytes[i] = 0;
				}

			private:
				std::basic_string<Char> & m_Value;
			};

			/// Decode returns this scalar for each malformed byte.
			inline constexpr std::uint32_t REPLACEMENT_CHARACTER = 0xFFFD;

			using i2p::utf8::IsLineSeparator;
			using i2p::utf8::IsDirectionalOrFormatControl;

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

			/// A regional indicator symbol; two adjacent scalars form a
			/// flag cluster in the editor as well as in this module.
			inline constexpr bool IsRegionalIndicator (std::uint32_t codePoint) noexcept
			{
				return codePoint >= 0x1F1E6 && codePoint <= 0x1F1FF;
			}

			/// An emoji skin-tone modifier modifies the preceding base.
			inline constexpr bool IsEmojiModifier (std::uint32_t codePoint) noexcept
			{
				return codePoint >= 0x1F3FB && codePoint <= 0x1F3FF;
			}

			/// One displayed scalar joins its cluster without consuming a
			/// new cell boundary.
			inline constexpr bool IsGraphemeExtend (const Unit & unit) noexcept
			{
				return unit.width == 0 || IsEmojiModifier (unit.codePoint);
			}

			/*
			 * Column width of a code point.
			 *
			 * A fixed table rather than wcwidth() because the Windows
			 * console has no locale-backed width function for the
			 * virtual-terminal stream it receives. Zero-width combining
			 * ranges and emoji modifiers count zero columns, a regional
			 * indicator counts one so a pair occupies two, East Asian
			 * wide/fullwidth ranges and other emoji count two, and
			 * everything else counts one: an unknown glyph is charged one
			 * column, matching the fallback documented in Terminal.h.
			 *
			 * @param codePoint decoded code point.
			 * @return 0, 1 or 2 columns.
			 */
			inline int Width (std::uint32_t codePoint)
			{
				if (IsEmojiModifier (codePoint)) return 0;
				if (IsRegionalIndicator (codePoint)) return 1;
				if ((codePoint >= 0x0300 && codePoint <= 0x036F) || (codePoint >= 0x0483 && codePoint <= 0x0489)
					|| (codePoint >= 0x1AB0 && codePoint <= 0x1AFF)
					|| (codePoint >= 0x1DC0 && codePoint <= 0x1DFF) || (codePoint >= 0x20D0 && codePoint <= 0x20FF)
					|| codePoint == 0x3099 || codePoint == 0x309A || (codePoint >= 0xFE00 && codePoint <= 0xFE0F)
					|| (codePoint >= 0xFE20 && codePoint <= 0xFE2F) || (codePoint >= 0xE0100 && codePoint <= 0xE01EF))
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

				if (needed >= text.size () - offset) return unit;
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

#ifndef _WIN32
			/// Check LC_CTYPE before starting ncurses. A multibyte
			/// legacy encoding cannot safely consume a UTF-8 frame.
			inline bool HasUtf8Locale ()
			{
				std::mbstate_t state { };
				wchar_t character = 0;
				return std::mbrtowc (&character, "\xE4\xB8\xAD", 3, &state) == 3 && character == 0x4E2D;
			}
#endif

			/// Return the scalar to paint, its original byte length and
			/// its width. Use the same result for layout and output.
			/// POSIX sessions require a UTF-8 locale. A memory sink in
			/// the initial C locale uses the portable width table.
			inline Unit DisplayUnit (Unit unit)
			{
				if (unit.length == 1 && unit.codePoint == REPLACEMENT_CHARACTER) unit.codePoint = '?';
				unit.codePoint = DisplayCodePoint (unit.codePoint);
				if (unit.codePoint < 0x80)
					unit.width = 1;
				else if (IsEmojiModifier (unit.codePoint))
					unit.width = 0;
				else if (IsRegionalIndicator (unit.codePoint))
					unit.width = 1;
#ifndef _WIN32
				else if (MB_CUR_MAX > 1)
				{
					const int width = ::wcwidth (static_cast<wchar_t> (unit.codePoint));
					if (width < 0)
					{
						unit.codePoint = '?';
						unit.width = 1;
					}
					else
						unit.width = width;
				}
#endif
				return unit;
			}

			/// Decode one scalar at a byte boundary before measuring it.
			inline Unit DisplayUnit (std::string_view text, std::size_t offset)
			{
				return DisplayUnit (Decode (text, offset));
			}

			/// One grapheme cluster's byte length and display columns.
			struct Grapheme
			{
				std::size_t length = 0;
				int width = 0;
			};

			/*
			 * Return the next display cluster at `offset`.
			 *
			 * Combining marks, emoji modifiers and regional-indicator pairs
			 * stay with their base so truncation and wrapping never cut a
			 * valid cluster. The predicates match the editor's grouping
			 * policy; format controls including U+200D are sanitized to a
			 * visible replacement by DisplayUnit before layout measures
			 * them and therefore never join arbitrary text.
			 *
			 * @param text UTF-8 text; must outlive the call.
			 * @param offset start byte; out-of-range yields an empty
			 * cluster.
			 * @return cluster byte length and column width.
			 */
			inline Grapheme NextGrapheme (std::string_view text, std::size_t offset)
			{
				Grapheme result;
				if (offset >= text.size ()) return result;
				bool regionalOpen = false;
				while (offset + result.length < text.size ())
				{
					const auto position = offset + result.length;
					const auto raw = Decode (text, position);
					const auto display = DisplayUnit (text, position);
					const bool first = result.length == 0;
					const bool regional = IsRegionalIndicator (raw.codePoint);
					const bool regionalPair = !first && regionalOpen && regional;
					const bool include = first || IsGraphemeExtend (display) || regionalPair;
					if (!include) break;
					regionalOpen = first ? regional : false;
					result.length += display.length;
					result.width += display.width;
				}
				return result;
			}

			/*
			 * Encode one code point as UTF-8.
			 *
			 * A surrogate or a value above U+10FFFF cannot be encoded;
			 * it becomes U+FFFD so the result is always well-formed UTF-8
			 * and never contains a five-byte form.
			 *
			 * @param result Destination for the 1 to 4 UTF-8 bytes.
			 * @param codePoint code point to encode.
			 */
			inline void AppendEncoded (std::string & result, std::uint32_t codePoint)
			{
				if (codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF))
					codePoint = REPLACEMENT_CHARACTER;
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
			}

			/// Encode a display scalar. Private input uses AppendEncoded
			/// to write directly into the caller's guarded scratch buffer.
			inline std::string Encode (std::uint32_t codePoint)
			{
				std::string result;
				AppendEncoded (result, codePoint);
				return result;
			}

			/// Before the terminal opens, stderr can still be a VT stream.
			/// Limit bytes, including combining marks, at scalar boundaries.
			inline std::string DiagnosticLine (std::string_view input)
			{
				constexpr std::size_t limit = 512;
				std::string line;
				for (std::size_t offset = 0; offset < input.size ();)
				{
					const auto unit = DisplayUnit (input, offset);
					const auto bytes = Encode (unit.codePoint);
					if (bytes.size () > limit - line.size ()) break;
					line.append (bytes);
					offset += unit.length;
				}
				return line;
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

			/// Prompts accept complete, single-line UTF-8 that the
			/// renderer can show without replacing any scalar.
			/// Check the destination's byte budget separately.
			inline bool IsPromptText (std::string_view value)
			{
				for (std::size_t offset = 0; offset < value.size ();)
				{
					const auto unit = Decode (value, offset);
					if (DisplayUnit (unit).codePoint != unit.codePoint) return false;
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
			 * Mirrors the ncurses backend: whole clusters only, a cluster
			 * that would exceed the budget is not written at all, and a
			 * negative budget means "whole string". A malformed byte
			 * occupies one column, so rejected input still advances the
			 * cursor instead of stalling the row. Trailing combining
			 * marks, emoji modifiers and flag pairs stay with their
			 * fitting base even at the exact budget; a zero budget always
			 * returns no bytes.
			 * @param text UTF-8 text; must outlive the call.
			 * @param limit column budget, or a negative value for none.
			 * @return byte length of the fitting prefix (0..text.size()).
			 */
			inline std::size_t FitLength (std::string_view text, int limit)
			{
				if (limit < 0) return text.size ();
				if (limit == 0) return 0;
				std::size_t offset = 0;
				while (offset < text.size ())
				{
					const auto grapheme = NextGrapheme (text, offset);
					if (grapheme.width > limit) break;
					limit -= grapheme.width;
					offset += grapheme.length;
				}
				return offset;
			}
		}
	}
}
}

#endif // OPENI2PD_TUI_TERMINAL_TEXT_H
