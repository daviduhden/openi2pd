/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: single-line terminal editing.
 */

#ifndef OPENI2PD_TUI_LINE_EDITOR_H
#define OPENI2PD_TUI_LINE_EDITOR_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Terminal.h"
#include "TerminalText.h"

namespace i2p::tui
{
/// Single-owner, single-line editor for a modal prompt. All state,
/// including undo and copied text, belongs to one field on the UI
/// thread. The caller owns rendering, deadlines and submission.
class LineEditor
{
public:
	enum class Profile { Default, Vi, Emacs };
	enum class Result { Changed, Unchanged, Submit, Cancel, Rejected };

	LineEditor () = default;
	LineEditor (const LineEditor &) = delete;
	LineEditor & operator= (const LineEditor &) = delete;
	~LineEditor ()
	{
		WipeField ();
		ClearHistory ();
	}

	/// Open a new field. An invalid prefill rejects the entire field.
	/// A smaller caller limit cannot be raised by an editing command.
	bool Reset (Profile profile = Profile::Default, std::string_view initial = { }, bool sensitive = false,
		std::size_t byteLimit = terminal::text::PromptBuffer::Limit)
	{
		const auto limit = std::min (byteLimit, terminal::text::PromptBuffer::Limit);
		const bool valid = initial.size () <= limit && terminal::text::IsPromptText (initial) && !LeadingMark (initial);
		// Copy before retiring the old field in case initial aliases it.
		Scratch value (sensitive ? limit : 0);
		if (valid && !initial.empty ()) value.text.assign (initial);
		WipeField ();
		ClearHistory ();
		m_Profile = profile;
		m_Sensitive = sensitive;
		m_Limit = limit;
		m_Text = std::move (value.text);
		m_Rejected = !valid;
		m_State = State::Insert;
		m_Mark.reset ();
		m_Yank.reset ();
		m_Typing = false;
		ClearPrefix ();
		m_Scalar.fill (0);
		Index ();
		m_Point = End ();
		return valid;
	}

	/// Adopt a completion or recalled command within the current
	/// field. Never recover a rejected field by replacing its text.
	bool SetText (std::string_view value)
	{
		if (m_Rejected || Pending ()) return false;
		if (value.size () > m_Limit || !terminal::text::IsPromptText (value))
		{
			Reject ();
			return false;
		}
		m_State = State::Insert;
		return Replace (0, End (), value) != Result::Rejected;
	}

	/// Borrow until the next non-const call. The text always contains
	/// complete UTF-8. Only Result::Submit authorizes using the value.
	std::string_view Text () const noexcept { return m_Text; }
	/// Byte offset of the cursor, including the end insertion point.
	std::size_t Cursor () const noexcept { return m_Boundaries[m_Point]; }
	/// True until the field is explicitly cleared or closed.
	bool Rejected () const noexcept { return m_Rejected; }

	/// Adjacent byte boundaries for scrolling using backend widths.
	/// Out-of-range positions clamp to the nearest end of the line.
	std::size_t Previous (std::size_t offset) const
	{
		const auto it = std::ranges::lower_bound (m_Boundaries, offset);
		return it == m_Boundaries.begin () ? 0 : *(it - 1);
	}

	/// Return the next boundary or the byte length at end of line.
	std::size_t Next (std::size_t offset) const
	{
		const auto it = std::ranges::upper_bound (m_Boundaries, offset);
		return it == m_Boundaries.end () ? m_Text.size () : *it;
	}

	/// Half-open byte range for highlighting. Empty without a mark.
	std::pair<std::size_t, std::size_t> Selection () const noexcept
	{
		const auto [first, last] = Region ();
		return { m_Boundaries[first], m_Boundaries[last] };
	}

	/// Stable mode identifiers for translation by the presentation.
	std::string_view Mode () const noexcept
	{
		if (m_Profile == Profile::Emacs) return m_Mark ? "MARK" : "EMACS";
		switch (m_State)
		{
		case State::Normal: return "NORMAL";
		case State::Visual: return "VISUAL";
		case State::Line: return "VISUAL LINE";
		case State::Replace: return "REPLACE";
		default: return "INSERT";
		}
	}

	/// Borrow a key label until the next edit. Partial UTF-8 never
	/// exposes its bytes to the prompt's status area.
	std::string_view Prefix () const noexcept
	{
		if (m_Used) return "UTF-8";
		return m_Prefix;
	}
	/// The UI can arm its own deadline without blocking a read.
	bool Pending () const noexcept { return !Prefix ().empty (); }

	/// Resolve an incomplete chord at the UI's deadline. A bare
	/// Emacs Escape cancels. An incomplete scalar blocks submission.
	Result ExpirePrefix ()
	{
		if (m_Used) return Reject ();
		if (!Pending ()) return Result::Unchanged;
		const bool cancel = m_Leader == Escape && !m_Count;
		ClearPrefix ();
		m_Yank.reset ();
		return cancel ? Result::Cancel : Result::Changed;
	}

	/// Consume a complete bracketed paste as one insertion. Its
	/// contents can never select an action, motion or confirmation.
	Result Paste (std::string_view value)
	{
		if (m_Rejected || Pending () || m_State != State::Insert || value.size () > m_Limit
			|| !terminal::text::IsPromptText (value))
			return Reject ();
		if (value.empty ()) return Result::Unchanged;
		return Replace (m_Point, m_Point, value);
	}

	/// Consume a terminal event or one UTF-8 byte. Changes include
	/// cursor motion, selection and pending command state. Rejected
	/// input stays modal until Delete clears it or the user cancels.
	Result Handle (int key)
	{
		if (key == terminal::KEY_NONE || key == terminal::KEY_RESIZE) return Result::Unchanged;
		if (key == terminal::KEY_CTRL_C) return Result::Cancel;
		if (m_Rejected)
		{
			if (key == Escape || key == Ctrl ('g')) return Result::Cancel;
			if (key != terminal::KEY_DC) return Result::Rejected;
			Reset (m_Profile, { }, m_Sensitive, m_Limit);
			return Result::Changed;
		}
		if (key == terminal::KEY_PASTE_REJECTED || key == terminal::KEY_PASTE) return Reject ();
		if (key == Ctrl ('g'))
		{
			if (!Pending () && !m_Mark) return Result::Cancel;
			if (m_Used) return Reject ();
			ClearPrefix ();
			if (Visual ()) m_State = State::Normal;
			m_Mark.reset ();
			m_Yank.reset ();
			return Result::Changed;
		}
		if (key == Escape) return OnEscape ();
		if (m_Used || (key >= 0x80 && key <= 0xFF)) return Byte (key);
		if (key == terminal::KEY_ENTER || key == '\r' || key == '\n')
			return Pending () ? ExpirePrefix () : Result::Submit;
		if (key == 8 || key == 127) key = terminal::KEY_BACKSPACE;
		const bool pending = Pending ();
		const char byte = static_cast<char> (key);
		const auto result = Dispatch (key, key >= 32 && key < 127 ? std::string_view (&byte, 1) : std::string_view { });
		return pending && result == Result::Unchanged ? Result::Changed : result;
	}

private:
	enum class State { Insert, Normal, Replace, Visual, Line };
	enum class Kind { Space, Word, Punctuation };
	struct Snapshot
	{
		std::string text;
		std::size_t point;
	};
	struct Yank
	{
		std::size_t first, last, slot;
	};
	static constexpr int Escape = 27;
	static constexpr int Ctrl (char letter) { return letter & 31; }
	static constexpr std::size_t MaxRepeat = 256;
	static constexpr std::size_t MaxUndo = 32;
	static constexpr std::size_t MaxRing = 8;

	// Never retain a rejected prefix. A suffix such as "yes" must
	// not become a new answer after a malformed or oversized paste.
	Result Reject ()
	{
		Reset (m_Profile, { }, m_Sensitive, m_Limit);
		m_Rejected = true;
		return Result::Rejected;
	}

	static void Wipe (std::string & text, std::size_t limit) noexcept
	{
		// Include remnants of deletions and moved-from short strings.
		text.resize (std::min (limit, text.capacity ()));
		volatile char * bytes = text.data ();
		for (std::size_t i = 0; i < text.size (); ++i) bytes[i] = 0;
	}

	// Reserve before copying a private field so intermediate growth
	// cannot leave a previous allocation containing the operand.
	struct Scratch
	{
		explicit Scratch (std::size_t wipe) : limit (wipe)
		{
			if (limit) text.reserve (limit);
		}
		Scratch (const Scratch &) = delete;
		Scratch & operator= (const Scratch &) = delete;
		~Scratch () { if (limit) Wipe (text, limit); }

		std::string text;
		std::size_t limit;
	};

	void WipeField () noexcept
	{
		Wipe (m_Text, m_Text.capacity ());
		volatile char * partial = m_Scalar.data ();
		for (std::size_t i = 0; i < m_Scalar.size (); ++i) partial[i] = 0;
	}

	void WipeStack (std::deque<Snapshot> & stack) noexcept
	{
		for (auto & snapshot : stack) Wipe (snapshot.text, snapshot.text.capacity ());
		stack.clear ();
	}

	void ClearHistory () noexcept
	{
		WipeStack (m_Undo);
		WipeStack (m_Redo);
		for (auto & item : m_Ring) Wipe (item, item.capacity ());
		m_Ring.clear ();
		m_Yank.reset ();
	}

	Result Byte (int key)
	{
		if (m_Used)
		{
			if (key < 0x80 || key > 0xBF) return Reject ();
		}
		else if (key < 0xC2 || key > 0xF4)
			return Reject ();
		m_Scalar[m_Used++] = static_cast<char> (key);
		const auto lead = static_cast<unsigned char> (m_Scalar[0]);
		const std::size_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
		if (m_Used < length) return Result::Changed;
		m_Used = 0;
		const std::string_view scalar (m_Scalar.data (), length);
		if (!terminal::text::IsPromptText (scalar)) return Reject ();
		const auto result = Dispatch (key, scalar);
		m_Scalar.fill (0);
		return result == Result::Unchanged ? Result::Changed : result;
	}

	static bool Regional (std::uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }
	static bool Extends (const terminal::text::Unit & unit)
	{
		return unit.width == 0 || (unit.codePoint >= 0x1F3FB && unit.codePoint <= 0x1F3FF);
	}

	// The renderer discards an unattached mark at a field boundary.
	// Never submit a hidden prefix, including after Home or a paste.
	static bool LeadingMark (std::string_view value)
	{
		return !value.empty () && terminal::text::DisplayUnit (value, 0).width == 0;
	}

	bool JoinsPrevious (const terminal::text::Unit & unit) const
	{
		if (!m_Point) return false;
		if (Extends (unit)) return true;
		if (!Regional (unit.codePoint)) return false;
		const auto previous = Slice (m_Point - 1, m_Point);
		const auto base = terminal::text::Decode (previous, 0);
		return Regional (base.codePoint) && base.length == previous.size ();
	}

	// Group combining marks, emoji modifiers and flag pairs with
	// their base. The display policy excludes joiner controls.
	// A flag pair is one edit even on a host drawing two symbols.
	void Index ()
	{
		m_Boundaries.clear ();
		bool pair = false;
		for (std::size_t pos = 0; pos < m_Text.size ();)
		{
			const auto unit = terminal::text::DisplayUnit (m_Text, pos);
			const bool regional = Regional (unit.codePoint);
			if (!pos || (!Extends (unit) && !(regional && pair))) m_Boundaries.push_back (pos);
			pair = regional && !pair;
			pos += unit.length;
		}
		m_Boundaries.push_back (m_Text.size ());
	}

	std::size_t End () const { return m_Boundaries.size () - 1; }
	std::size_t Last () const { return End () ? End () - 1 : 0; }
	bool Visual () const { return m_State == State::Visual || m_State == State::Line; }
	bool Normal () const { return m_State == State::Normal || Visual (); }
	std::size_t Position (std::size_t offset) const
	{
		return static_cast<std::size_t> (std::ranges::lower_bound (m_Boundaries, offset) - m_Boundaries.begin ());
	}
	std::string_view Slice (std::size_t first, std::size_t last) const
	{
		return Text ().substr (m_Boundaries[first], m_Boundaries[last] - m_Boundaries[first]);
	}
	std::pair<std::size_t, std::size_t> Region () const
	{
		if (m_State == State::Line) return { 0, End () };
		if (!m_Mark) return { m_Point, m_Point };
		const auto [first, last] = std::minmax (m_Point, *m_Mark);
		return { first, Visual () ? std::min (last + 1, End ()) : last };
	}

	Result Move (std::size_t position)
	{
		m_Point = std::min (position, Normal () ? Last () : End ());
		m_Typing = false;
		return Result::Changed;
	}

	void Save (std::deque<Snapshot> & stack)
	{
		if (stack.size () == MaxUndo)
		{
			Wipe (stack.front ().text, stack.front ().text.capacity ());
			stack.pop_front ();
		}
		stack.push_back ({ m_Text, m_Point });
	}

	Result Undo (bool redo, std::size_t count)
	{
		auto & from = redo ? m_Redo : m_Undo;
		if (m_Sensitive || from.empty ()) return Result::Unchanged;
		while (count-- && !from.empty ())
		{
			Save (redo ? m_Undo : m_Redo);
			auto snapshot = std::move (from.back ());
			from.pop_back ();
			Wipe (m_Text, m_Text.capacity ());
			m_Text = std::move (snapshot.text);
			m_Point = snapshot.point;
		}
		m_Mark.reset ();
		Index ();
		return Move (m_Point);
	}

	// Check the final byte cost before allocating repeated text.
	// All edits, including paste and yank rotation, use this path.
	Result Replace (std::size_t first, std::size_t last, std::string_view value, std::size_t count = 1,
		bool typing = false)
	{
		const auto offset = m_Boundaries[first];
		const auto erased = m_Boundaries[last] - offset;
		const auto room = m_Limit - (m_Text.size () - erased);
		if (!count) return Result::Unchanged;
		if (value.size () > room / count || (!offset && LeadingMark (value))) return Reject ();
		const auto inserted = count * value.size ();
		if (!m_Sensitive && m_Profile != Profile::Default && (!typing || !m_Typing)) Save (m_Undo);
		WipeStack (m_Redo);
		m_Typing = typing;
		m_Mark.reset ();
		m_Yank.reset ();
		if (value.empty ())
			m_Text.erase (offset, erased);
		else if (count == 1)
			m_Text.replace (offset, erased, value);
		else
		{
			// A repeated character or register never aliases m_Text.
			m_Text.erase (offset, erased);
			for (std::size_t i = 0; i < count; ++i) m_Text.insert (offset, value);
		}
		Index ();
		m_Point = Position (offset + inserted);
		if (Normal ()) m_Point = std::min (m_Point, Last ());
		return Result::Changed;
	}

	void Copy (std::size_t first, std::size_t last)
	{
		if (m_Sensitive || first == last) return;
		if (m_Ring.size () == MaxRing)
		{
			Wipe (m_Ring.back (), m_Ring.back ().capacity ());
			m_Ring.pop_back ();
		}
		m_Ring.emplace_front (Slice (first, last));
	}

	Result Kill (std::size_t first, std::size_t last)
	{
		if (first == last) return Result::Unchanged;
		Copy (first, last);
		return Replace (first, last, { });
	}

	Result YankText (bool rotate)
	{
		if (m_Sensitive || m_Ring.empty () || (rotate && !m_Yank)) return Result::Unchanged;
		const auto first = rotate ? m_Yank->first : m_Point;
		const auto last = rotate ? m_Yank->last : m_Point;
		const auto slot = rotate ? (m_Yank->slot + 1) % m_Ring.size () : 0;
		const auto start = m_Boundaries[first];
		const auto finish = start + m_Ring[slot].size ();
		const auto result = Replace (first, last, m_Ring[slot]);
		// A modifier can join a neighboring character. Never rotate
		// the neighbor out of the user's line along with the yank.
		if (result == Result::Changed && m_Boundaries[first] == start && Cursor () == finish)
			m_Yank = Yank { first, m_Point, slot };
		return result;
	}

	// Use a stable word grammar across platform locales. A Vi WORD
	// joins punctuation and letters until the next space.
	Kind Class (std::size_t pos, bool big = false) const
	{
		const auto cp = terminal::text::Decode (m_Text, m_Boundaries[pos]).codePoint;
		if (cp == ' ' || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F
			|| cp == 0x205F || cp == 0x3000)
			return Kind::Space;
		if (big) return Kind::Word;
		if (cp < 128)
			return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9') || cp == '_'
				? Kind::Word
				: Kind::Punctuation;
		if ((cp >= 0xA1 && cp <= 0xBF) || (cp >= 0x2010 && cp <= 0x206F) || (cp >= 0x2190 && cp <= 0x2BFF)
			|| (cp >= 0x3001 && cp <= 0x303F) || (cp >= 0xFF01 && cp <= 0xFF0F) || (cp >= 0xFF1A && cp <= 0xFF20)
			|| (cp >= 0xFF3B && cp <= 0xFF40) || (cp >= 0xFF5B && cp <= 0xFF65) || (cp >= 0x1F000 && cp <= 0x1FAFF))
			return Kind::Punctuation;
		return Kind::Word;
	}

	std::size_t SkipSpace (std::size_t pos) const
	{
		while (pos < End () && Class (pos) == Kind::Space) ++pos;
		return pos;
	}

	std::size_t RunEnd (std::size_t pos, bool big = false) const
	{
		if (pos == End ()) return pos;
		const auto kind = Class (pos, big);
		do
			++pos;
		while (pos < End () && Class (pos, big) == kind);
		return pos;
	}

	std::size_t BackWord (std::size_t pos, bool emacs, bool big = false) const
	{
		while (pos && (emacs ? Class (pos - 1) != Kind::Word : Class (pos - 1) == Kind::Space)) --pos;
		if (!pos) return 0;
		const auto kind = Class (pos - 1, big);
		while (pos && Class (pos - 1, big) == kind) --pos;
		return pos;
	}

	std::size_t EmacsWord (bool forward, std::size_t count) const
	{
		auto pos = m_Point;
		while (count--)
		{
			if (forward)
			{
				while (pos < End () && Class (pos) != Kind::Word) ++pos;
				pos = RunEnd (pos);
			}
			else
				pos = BackWord (pos, true);
		}
		return pos;
	}

	// Simple one-to-one mappings for the cased official languages.
	// Do not apply a byte-oriented C locale operation to UTF-8.
	static std::uint32_t LetterCase (std::uint32_t cp, bool upper)
	{
		if (upper)
		{
			if ((cp >= 'a' && cp <= 'z') || (cp >= 0xE0 && cp <= 0xF6) || (cp >= 0xF8 && cp <= 0xFE)
				|| (cp >= 0x430 && cp <= 0x44F))
				return cp - 32;
			if (cp == 0x451) return 0x401;
			if (cp == 0xFF) return 0x178;
		}
		else
		{
			if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xD6) || (cp >= 0xD8 && cp <= 0xDE)
				|| (cp >= 0x410 && cp <= 0x42F))
				return cp + 32;
			if (cp == 0x401) return 0x451;
			if (cp == 0x178) return 0xFF;
		}
		return cp;
	}

	Result ChangeCase (int key, std::size_t count)
	{
		const auto end = EmacsWord (true, count);
		if (m_Point == end) return Result::Unchanged;
		Scratch changed (m_Sensitive ? m_Limit : 0);
		bool first = true;
		for (auto pos = m_Point; pos < end; ++pos)
		{
			const auto glyph = Slice (pos, pos + 1);
			const auto unit = terminal::text::Decode (glyph, 0);
			changed.text += terminal::text::Encode (LetterCase (unit.codePoint, key == 'u' || (key == 'c' && first)));
			changed.text.append (glyph.substr (unit.length));
			first = Class (pos) != Kind::Word;
		}
		return Replace (m_Point, end, changed.text);
	}

	Result Transpose (bool words)
	{
		if (!m_Point || End () < 2) return Result::Unchanged;
		auto right = std::min (m_Point, Last ());
		auto left = right - 1;
		auto middle = right;
		auto end = right + 1;
		if (words)
		{
			end = EmacsWord (true, 1);
			right = BackWord (end, true);
			if (!right) return Result::Unchanged;
			end = RunEnd (right);
			left = BackWord (right, true);
			if (Class (left) != Kind::Word) return Result::Unchanged;
			middle = RunEnd (left);
		}
		Scratch result (m_Sensitive ? m_Limit : 0);
		result.text.append (Slice (right, end));
		result.text.append (Slice (middle, right));
		result.text.append (Slice (left, middle));
		return Replace (left, end, result.text);
	}

	void ClearPrefix ()
	{
		m_Prefix.clear ();
		m_Leader = 0;
		m_Before = 1;
		m_Count.reset ();
		m_Universal = false;
		m_Used = 0;
	}

	Result ShowPrefix ()
	{
		m_Prefix.clear ();
		if (m_Profile == Profile::Vi)
		{
			if (m_Before > 1) m_Prefix += std::to_string (m_Before);
			if (m_Leader) m_Prefix.push_back (static_cast<char> (m_Leader));
			if (m_Count) m_Prefix += std::to_string (*m_Count);
		}
		else
		{
			if (m_Count) m_Prefix = "C-u " + std::to_string (*m_Count);
			if (m_Leader && m_Count) m_Prefix += ' ';
			if (m_Leader) m_Prefix += m_Leader == Escape ? "M-" : "C-x";
		}
		return Result::Changed;
	}

	Result Digit (int key)
	{
		const auto base = m_Universal ? 0 : m_Count.value_or (0);
		m_Count = std::min (MaxRepeat, base * 10 + static_cast<std::size_t> (key - '0'));
		m_Universal = false;
		return ShowPrefix ();
	}

	Result OnEscape ()
	{
		m_Typing = false;
		if (m_Used) return Result::Cancel;
		if (m_Profile == Profile::Emacs && !m_Leader)
		{
			m_Leader = Escape;
			return ShowPrefix ();
		}
		if (Pending ()) return ExpirePrefix ();
		if (m_Profile != Profile::Vi || m_State == State::Normal) return Result::Cancel;
		if (!Visual () && m_Point) --m_Point;
		m_Mark.reset ();
		m_State = State::Normal;
		return Result::Changed;
	}

	Result Dispatch (int key, std::string_view scalar)
	{
		if (scalar.empty ()) m_Typing = false;
		if (Normal ()) return Vi (key, scalar);
		if (m_Profile == Profile::Emacs)
		{
			if (key != 'y' || m_Leader != Escape) m_Yank.reset ();
			if (!m_Leader && key == Ctrl ('u'))
			{
				m_Count = std::min (MaxRepeat, m_Count.value_or (1) * 4);
				m_Universal = true;
				return ShowPrefix ();
			}
			if (!m_Leader && m_Count && key >= '0' && key <= '9') return Digit (key);
			if (!m_Leader && key == Ctrl ('x'))
			{
				m_Leader = Ctrl ('x');
				return ShowPrefix ();
			}
			const auto count = m_Count.value_or (1);
			const int leader = m_Leader;
			ClearPrefix ();
			if (!count) return Result::Changed;
			if (leader || key < 32 || key == terminal::KEY_MARK)
				return Emacs (leader, key, count);
			return Insert (key, scalar, count);
		}
		return Insert (key, scalar, 1);
	}

	Result Insert (int key, std::string_view scalar, std::size_t count)
	{
		const auto left = m_Point - std::min (count, m_Point);
		const auto right = std::min (End (), m_Point + count);
		switch (key)
		{
		case terminal::KEY_HOME: return Move (0);
		case terminal::KEY_END: return Move (End ());
		case terminal::KEY_LEFT: return Move (left);
		case terminal::KEY_RIGHT: return Move (right);
		case terminal::KEY_BACKSPACE:
			return left == m_Point ? Result::Unchanged : Replace (left, m_Point, { });
		case terminal::KEY_DC:
			if (m_Profile == Profile::Default) return Replace (0, End (), { });
			return right == m_Point ? Result::Unchanged : Replace (m_Point, right, { });
		case terminal::KEY_IC:
			if (m_Profile != Profile::Vi) return Result::Unchanged;
			m_State = m_State == State::Replace ? State::Insert : State::Replace;
			return Result::Changed;
		default: break;
		}
		if (scalar.empty ()) return Result::Unchanged;
		const bool overwrite = m_State == State::Replace && !JoinsPrevious (terminal::text::DisplayUnit (scalar, 0));
		return Replace (m_Point, overwrite ? right : m_Point, scalar, count, true);
	}

	Result Emacs (int leader, int key, std::size_t count)
	{
		const auto [first, last] = Region ();
		if (leader == Escape)
		{
			switch (key)
			{
			case 'b': return Move (EmacsWord (false, count));
			case 'f': return Move (EmacsWord (true, count));
			case 'd': return Kill (m_Point, EmacsWord (true, count));
			case terminal::KEY_BACKSPACE: return Kill (EmacsWord (false, count), m_Point);
			case 'w':
				Copy (first, last);
				m_Mark.reset ();
				return Result::Changed;
			case 'y': return YankText (true);
			case 't': return Transpose (true);
			case 'u':
			case 'l':
			case 'c': return ChangeCase (key, count);
			default: return Result::Changed;
			}
		}
		if (leader == Ctrl ('x'))
		{
			if (key == 'u') return Undo (false, count);
			if (key == Ctrl ('x') && m_Mark) std::swap (m_Point, *m_Mark);
			return Result::Changed;
		}
		switch (key)
		{
		case Ctrl ('a'): return Move (0);
		case Ctrl ('e'): return Move (End ());
		case Ctrl ('b'): return Insert (terminal::KEY_LEFT, { }, count);
		case Ctrl ('f'): return Insert (terminal::KEY_RIGHT, { }, count);
		case Ctrl ('d'): return Insert (terminal::KEY_DC, { }, count);
		case Ctrl ('k'): return Kill (m_Point, End ());
		case Ctrl ('w'):
			return m_Mark ? Kill (first, last) : Kill (EmacsWord (false, count), m_Point);
		case Ctrl ('y'): return YankText (false);
		case Ctrl ('t'): return Transpose (false);
		case Ctrl ('_'): return Undo (false, count);
		case terminal::KEY_MARK:
			m_Mark = m_Point;
			return Result::Changed;
		default: return Result::Unchanged;
		}
	}

	std::optional<std::size_t> Motion (int key, std::size_t count, bool change) const
	{
		switch (key)
		{
		case '0':
		case terminal::KEY_HOME: return 0;
		case '^': return SkipSpace (0);
		case '$':
		case terminal::KEY_END: return End ();
		case 'h':
		case terminal::KEY_BACKSPACE:
		case terminal::KEY_LEFT: return m_Point - std::min (count, m_Point);
		case 'l':
		case terminal::KEY_RIGHT: return std::min (End (), m_Point + count);
		default: break;
		}
		const bool big = key == 'W' || key == 'B' || key == 'E';
		auto pos = m_Point;
		while (count--)
		{
			switch (key)
			{
			case 'b':
			case 'B': pos = BackWord (pos, false, big); break;
			case 'w':
			case 'W':
				// cw changes the current word without absorbing the
				// following separator. dw includes that separator.
				if (pos == End ()) return pos;
				if (change && !count && Class (pos) != Kind::Space) return RunEnd (pos, big);
				pos = SkipSpace (RunEnd (pos, big));
				break;
			case 'e':
			case 'E':
				if (pos >= Last ()) return Last ();
				pos = SkipSpace (pos + 1);
				if (pos == End ()) return Last ();
				pos = RunEnd (pos, big) - 1;
				break;
			default: return std::nullopt;
			}
		}
		return pos;
	}

	Result Operate (int op, std::size_t first, std::size_t last)
	{
		m_Mark.reset ();
		m_State = op == 'c' ? State::Insert : State::Normal;
		if (op == 'y')
		{
			Copy (first, last);
			return Move (first);
		}
		if (first == last) return Move (first);
		const auto result = Kill (first, last);
		// Treat a change and the subsequent insertion as one undo.
		m_Typing = op == 'c';
		return result;
	}

	Result StartInsert (std::size_t position, bool overwrite = false)
	{
		m_State = overwrite ? State::Replace : State::Insert;
		m_Mark.reset ();
		return Move (position);
	}

	Result Put (bool after, std::size_t count)
	{
		if (m_Ring.empty () || m_Sensitive) return Result::Unchanged;
		const auto at = std::min (m_Point + (after ? 1 : 0), End ());
		const auto [first, last] = Visual () ? Region () : std::pair { at, at };
		m_State = State::Normal;
		const auto finish = m_Boundaries[first] + count * m_Ring.front ().size ();
		const auto result = Replace (first, last, m_Ring.front (), count);
		if (result == Result::Changed) m_Point = Position (finish) - 1;
		return result;
	}

	Result Vi (int key, std::string_view scalar)
	{
		if (m_Leader != 'r' && key >= '0' && key <= '9' && (key != '0' || m_Count)) return Digit (key);
		const auto count = std::min (MaxRepeat, m_Before * m_Count.value_or (1));
		const auto leader = m_Leader;
		ClearPrefix ();
		if (leader == 'r')
		{
			if (scalar.empty () || count > End () - m_Point) return Result::Changed;
			const auto finish = Cursor () + scalar.size () * count;
			const auto result = Replace (m_Point, m_Point + count, scalar, count);
			if (result == Result::Changed) m_Point = Position (finish) - 1;
			return result;
		}
		if (leader && key == leader) return Operate (leader, 0, End ());
		if (const auto to = Motion (key, count, leader == 'c'))
		{
			if (!leader) return Move (*to);
			const auto finish = key == 'e' || key == 'E' ? std::min (*to + 1, End ()) : *to;
			return Operate (leader, std::min (m_Point, finish), std::max (m_Point, finish));
		}
		if (leader) return Result::Changed;
		if (key == 'v' || key == 'V')
		{
			const auto state = key == 'v' ? State::Visual : State::Line;
			if (m_State == state)
			{
				m_Mark.reset ();
				m_State = State::Normal;
			}
			else
			{
				if (!m_Mark) m_Mark = m_Point;
				m_State = state;
			}
			return Result::Changed;
		}
		if (key == 'p' || key == 'P') return Put (key == 'p', count);
		if (Visual ())
		{
			const auto [first, last] = Region ();
			switch (key)
			{
			case 'o':
			case 'O':
				std::swap (m_Point, *m_Mark);
				return Result::Changed;
			case 'd':
			case 'x':
			case terminal::KEY_DC: return Operate ('d', first, last);
			case 'c':
			case 'y': return Operate (key, first, last);
			case 'I': return StartInsert (first);
			case 'A': return StartInsert (last);
			default: return Result::Unchanged;
			}
		}
		switch (key)
		{
		case 'i':
		case terminal::KEY_IC: return StartInsert (m_Point);
		case 'I': return StartInsert (SkipSpace (0));
		case 'a': return StartInsert (std::min (m_Point + 1, End ()));
		case 'A':
		case 'o': return StartInsert (End ());
		case 'O': return StartInsert (0);
		case 'R': return StartInsert (m_Point, true);
		case 'r':
		case 'd':
		case 'c':
		case 'y':
			m_Before = count;
			m_Leader = key;
			return ShowPrefix ();
		case 'x':
		case terminal::KEY_DC: return Operate ('d', m_Point, std::min (End (), m_Point + count));
		case 'X': return Operate ('d', m_Point - std::min (m_Point, count), m_Point);
		case 'D': return Operate ('d', m_Point, End ());
		case 'C': return Operate ('c', m_Point, End ());
		case 'u': return Undo (false, count);
		case Ctrl ('r'): return Undo (true, count);
		default: return Result::Unchanged;
		}
	}

	Profile m_Profile = Profile::Default;
	State m_State = State::Insert;
	std::string m_Text;
	std::size_t m_Limit = terminal::text::PromptBuffer::Limit;
	bool m_Sensitive = false, m_Rejected = false, m_Typing = false;
	// Internally, positions index the ordered byte boundaries.
	std::vector<std::size_t> m_Boundaries { 0 };
	std::size_t m_Point = 0;
	std::optional<std::size_t> m_Mark;
	std::deque<Snapshot> m_Undo, m_Redo;
	std::deque<std::string> m_Ring;
	std::optional<Yank> m_Yank;
	std::array<char, 4> m_Scalar { };
	std::size_t m_Used = 0;
	std::string m_Prefix;
	int m_Leader = 0;
	std::size_t m_Before = 1;
	std::optional<std::size_t> m_Count;
	bool m_Universal = false;
};
}

#endif // OPENI2PD_TUI_LINE_EDITOR_H
