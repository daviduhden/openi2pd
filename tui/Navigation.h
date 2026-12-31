/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: presentation state for bounded IPC snapshots.
 */
#ifndef OPENI2PD_TUI_NAVIGATION_H
#define OPENI2PD_TUI_NAVIGATION_H

#include "Keymap.h"
#include "TerminalText.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p::tui::ui
{
/// Fold literal search terms without depending on the locale of the
/// terminal. The supported alphabets share one-to-one mappings here.
/// No regular expression engine or backtracking runs on router input.
inline std::string SearchText (std::string_view input, bool fold)
{
	if (!fold) return std::string (input);
	std::string result;
	result.reserve (input.size ());
	for (size_t offset = 0; offset < input.size ();)
	{
		auto unit = terminal::text::Decode (input, offset);
		offset += unit.length;
		auto cp = unit.codePoint;
		if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7)
			|| (cp >= 0x410 && cp <= 0x42F)) cp += 32;
		else if (cp == 0x401) cp = 0x451;
		if (cp < 128) result.push_back (static_cast<char> (cp));
		else result += terminal::text::Encode (cp);
	}
	return result;
}

struct Row
{
	// An ID is local to a view and a snapshot generation. It is never
	// accepted by an IPC verb. source addresses the already decoded model.
	std::string id;
	std::string label;
	std::string detail;
	size_t source = 0;
	int attributes = 0;

	bool operator== (const Row &) const = default;
};

enum class SortOrder { Server, Ascending, Descending };

// Scrolling a line horizontally or realigning the viewport is not
// consent to target a different row after the old owner disappeared.
constexpr bool SelectsRow (Action action)
{
	using enum Action;
	return action == Up || action == Down || action == First || action == Last || action == Top
		|| action == Middle || action == Bottom || action == PageUp || action == PageDown
		|| action == HalfUp || action == HalfDown;
}

// Only projection state belongs in history. A bookmark cannot recreate
// a ticket, a group of checked items or a pending administration request.
enum class Section { Main, Queues, Events, Leases, Trust, Access, Transfer };
struct Projection
{
	Section section = Section::Main;
	std::string tunnel, hash;
	int transfer = -1;
	unsigned int tab = 0;
	bool lost = false;
};

struct Location
{
	View view = View::Status;
	std::string id;
	int top = 0;
	int pan = 0;
	std::string filter, search;
	bool reverse = false;
	SortOrder order = SortOrder::Server;
	Projection projection { };
};

class Table
{
public:
	// Only the active search or filter editor retains local checks and
	// selection endpoints. Bookmarks and history never restore a batch.
	struct Preview
	{
		Location location;
		std::set<std::string> checked;
		std::vector<std::string> visible;
		int anchor = -1, point = 0;
		Mode mode = Mode::Navigation;
	};

	// Source rows are already bounded by their respective IPC readers.
	// Each adapter provides its own stable, non-secret ID. These IDs
	// never replace a daemon ticket, revision or other authority.
	void Update (std::vector<Row> rows, int page, bool fold, bool follow = false)
	{
		m_Page = std::clamp (page, 1, 4096);
		if (rows != m_Rows || fold != m_Fold)
		{
			const auto previous = Id ();
			if (m_Anchor >= 0)
			{
				// Do not silently include new objects in a reviewed range.
				if (rows.size () != m_Rows.size () ||
					!std::ranges::equal (rows, m_Rows, { }, &Row::id, &Row::id)) CancelRegion ();
			}
			m_Rows = std::move (rows);
			m_Fold = fold;
			Rebuild (previous);
		}
		if (follow && m_Anchor < 0) Select (Count () - 1);
		else Reveal ();
	}

	int Count () const { return static_cast<int> (m_Order.size ()); }
	int Index () const { return m_Index; }
	int Top () const { return m_Top; }
	int Page () const { return m_Page; }
	int Pan () const { return m_Pan; }
	int End () const { return std::min (Count (), m_Top + m_Page); }
	int MatchCount () const { return static_cast<int> (m_Matches.size ()); }
	int MatchNumber () const
	{
		auto it = std::lower_bound (m_Matches.begin (), m_Matches.end (), m_Index);
		return it == m_Matches.end () || *it != m_Index ? 0 : static_cast<int> (it - m_Matches.begin ()) + 1;
	}
	bool Matches (int index) const { return std::binary_search (m_Matches.begin (), m_Matches.end (), index); }
	bool Reverse () const { return m_Reverse; }
	const std::string & Search () const { return m_Search; }
	const std::string & Filter () const { return m_Filter; }
	SortOrder Order () const { return m_Sort; }
	Mode SelectionMode () const { return m_Mode; }
	const Row & At (int index) const { return m_Rows[m_Order[static_cast<size_t> (index)]]; }
	const Row * Selected () const { return Count () ? &At (m_Index) : nullptr; }
	std::string Id () const { return Count () ? At (m_Index).id : std::string (); }

	Location Save (View view) const { return { view, Id (), m_Top, m_Pan, m_Filter, m_Search, m_Reverse, m_Sort, { } }; }
	bool Restore (const Location & location)
	{
		m_Filter = location.filter;
		m_Search = location.search;
		m_Reverse = location.reverse;
		m_Sort = location.order;
		m_Top = location.top;
		m_Pan = location.pan;
		CancelRegion ();
		return Rebuild (location.id);
	}

	Preview SavePreview (View view, bool lost = false) const
	{
		Preview preview { Save (view), m_Checked, { }, m_Anchor, m_Index, m_Mode };
		preview.location.projection.lost = lost;
		if (m_Anchor >= 0)
		{
			preview.visible.reserve (m_Order.size ());
			for (auto index : m_Order) preview.visible.push_back (m_Rows[index].id);
		}
		return preview;
	}

	// Each keystroke starts from the original marks. Rebuild intersects
	// them with the current snapshot and recomputes hits in display order.
	// Only cancellation can recover a region, and only if every displayed
	// identity is still present in exactly the same order.
	bool RestorePreview (const Preview & preview, bool cancel)
	{
		m_Checked = preview.checked;
		const bool restored = Restore (preview.location);
		if (cancel && restored && preview.point == m_Index && preview.anchor >= 0 && preview.anchor < Count ()
			&& std::ranges::equal (m_Order, preview.visible, { },
				[this] (size_t index) -> const std::string & { return m_Rows[index].id; }))
		{
			m_Anchor = preview.anchor;
			m_Mode = preview.mode;
		}
		return restored;
	}

	// Local lists can reorder their projection without changing a row's
	// source index. Paginated torrent queries keep their daemon-side sort.
	SortOrder CycleSort ()
	{
		const auto previous = Id ();
		m_Sort = m_Sort == SortOrder::Server ? SortOrder::Ascending
			: m_Sort == SortOrder::Ascending ? SortOrder::Descending : SortOrder::Server;
		CancelRegion ();
		Rebuild (previous);
		return m_Sort;
	}

	void Select (int index)
	{
		m_Index = std::clamp (index, 0, std::max (0, Count () - 1));
		Reveal ();
	}

	bool Locate (std::string_view id)
	{
		if (id.empty ()) return false;
		for (int i = 0; i < Count (); ++i)
			if (At (i).id == id) { Select (i); return true; }
		return false;
	}

	bool SetFilter (std::string_view text)
	{
		if (!Valid (text)) return false;
		const auto previous = Id ();
		m_Filter = text;
		CancelRegion ();
		Rebuild (previous);
		return true;
	}

	// Rebuilding a projection can put a different object at the cursor
	// before the next frame captures its previous ID. Clearing a filter
	// must not implicitly approve the first row of a formerly empty view.
	bool FilterWithTarget (std::string_view text, bool & lost)
	{
		const auto previous = Id ();
		if (!SetFilter (text)) return false;
		lost = lost || previous != Id ();
		return true;
	}

	bool Find (std::string_view text, bool reverse)
	{
		if (!Valid (text)) return false;
		m_Search = text;
		m_Reverse = reverse;
		FindMatches ();
		if (text.empty () || Matches (m_Index)) return true;
		return RepeatSearch (false, 1);
	}

	bool RepeatSearch (bool opposite, int count)
	{
		if (m_Matches.empty ()) return false;
		const int matches = MatchCount ();
		int position = 0;
		const int steps = std::clamp (count, 1, Keymap::MaxCount) - 1;
		if (opposite == m_Reverse)
		{
			auto it = std::upper_bound (m_Matches.begin (), m_Matches.end (), m_Index);
			position = (static_cast<int> (it - m_Matches.begin ()) + steps) % matches;
		}
		else
		{
			auto it = std::lower_bound (m_Matches.begin (), m_Matches.end (), m_Index);
			position = (static_cast<int> (it - m_Matches.begin ()) + matches - 1 - steps % matches) % matches;
		}
		Select (m_Matches[static_cast<size_t> (position)]);
		return true;
	}

	// All repeated motions are one bounded index operation, including
	// universal arguments. None iterate the daemon command path.
	bool Move (const Intent & intent)
	{
		const auto count = std::clamp (intent.count, 1, Keymap::MaxCount);
		const auto half = std::max (1, m_Page / 2);
		int target = m_Index;
		using enum Action;
		switch (intent.action)
		{
		case Up: target -= count; break;
		case Down: target += count; break;
		case First: target = intent.counted ? count - 1 : 0; break;
		case Last: target = intent.counted ? count - 1 : Count () - 1; break;
		case PageUp: target -= count * m_Page; break;
		case PageDown: target += count * m_Page; break;
		case HalfUp: target -= count * half; break;
		case HalfDown: target += count * half; break;
		case Top: target = m_Top; break;
		case Middle: target = (m_Top + End ()) / 2; break;
		case Bottom: target = End () - 1; break;
		case AlignTop: m_Top = m_Index; break;
		case Center: m_Top = m_Index - m_Page / 2; break;
		case AlignBottom: m_Top = m_Index - m_Page + 1; break;
		case PanLeft: m_Pan = std::max (0, m_Pan - 8 * count); return true;
		case PanRight: m_Pan = std::min (4096, m_Pan + 8 * count); return true;
		case LineStart: m_Pan = 0; return true;
		case LineEnd: m_Pan = 4096; return true;
		default: return false;
		}
		Select (target);
		return true;
	}

	void BeginRegion (Mode mode)
	{
		if (!Count () || mode == Mode::Navigation || mode == m_Mode) return CancelRegion ();
		m_Mode = mode;
		m_Anchor = m_Index;
	}
	void CancelRegion () { m_Mode = Mode::Navigation; m_Anchor = -1; }
	void Exchange ()
	{
		if (m_Anchor >= 0) { std::swap (m_Index, m_Anchor); Reveal (); }
	}
	bool InRegion (int index) const
	{
		return m_Anchor >= 0 && index >= std::min (m_Anchor, m_Index) && index <= std::max (m_Anchor, m_Index);
	}
	bool Marked (int index) const { return InRegion (index) || m_Checked.contains (At (index).id); }
	void Toggle ()
	{
		if (!Count ()) return;
		const auto start = m_Anchor < 0 ? m_Index : std::min (m_Index, m_Anchor);
		const auto end = std::max (m_Anchor, m_Index);
		const bool remove = m_Checked.contains (At (m_Index).id);
		for (int i = start; i <= end; ++i)
		{
			const auto & id = At (i).id;
			if (id.empty ()) continue;
			if (remove) m_Checked.erase (id);
			else if (m_Checked.size () < MaxChecked) m_Checked.insert (id);
		}
		CancelRegion ();
	}
	size_t MarkedCount () const
	{
		if (m_Anchor < 0) return m_Checked.size ();
		size_t count = 0;
		for (int i = 0; i < Count (); ++i)
			if (Marked (i)) ++count;
		return count;
	}
	void ClearMarks () { CancelRegion (); m_Checked.clear (); }
	// Clear local search, filter and ordinary marks before a session-wide
	// transfer action. The caller separately decides whether a changed
	// selected identity must be marked as lost.
	void ClearProjection ()
	{
		m_Search.clear ();
		m_Reverse = false;
		m_Matches.clear ();
		SetFilter ({ });
		ClearMarks ();
	}
	// The user must explicitly request a copy. Nothing touches a device
	// clipboard, OSC 52, history on disk or unbounded paste buffers.
	std::optional<std::string> Copy () const
	{
		constexpr size_t limit = terminal::text::PromptBuffer::Limit;
		std::string result;
		for (int i = 0; i < Count (); ++i)
		{
			if (!(m_Anchor >= 0 ? InRegion (i) : m_Checked.empty () ? i == m_Index : Marked (i))) continue;
			auto & row = At (i);
			const std::string & source = m_Mode == Mode::Visual || row.detail.empty () ? row.label : row.detail;
			const size_t used = result.size () + (result.empty () ? 0u : 1u);
			if (source.empty () || used > limit || source.size () > limit - used || !terminal::text::IsPromptText (source))
				return std::nullopt;
			if (!result.empty ()) result += ' ';
			result += source;
		}
		if (result.empty ()) return std::nullopt;
		return result;
	}

private:
	static constexpr size_t MaxChecked = 256;
	static bool Valid (std::string_view value) { return value.size () <= 160 && terminal::text::IsPromptText (value); }

	// Either the visible label or the expanded detail may contain the
	// translated name. Match once per row and never span the separator.
	bool Contains (const Row & row, std::string_view needle) const
	{
		return SearchText (row.label, m_Fold).find (needle) != std::string::npos
			|| (!row.detail.empty () && row.detail != row.label
				&& SearchText (row.detail, m_Fold).find (needle) != std::string::npos);
	}

	bool Rebuild (std::string_view previous)
	{
		// Update checked the source IDs. A changed label or case policy
		// can still move a row into or out of a filtered or sorted region.
		std::vector<size_t> before;
		if (m_Anchor >= 0) before.swap (m_Order);
		else m_Order.clear ();
		const auto filter = SearchText (m_Filter, m_Fold);
		for (size_t i = 0; i < m_Rows.size (); ++i)
		{
			const auto & row = m_Rows[i];
			if (!filter.empty () && !Contains (row, filter)) continue;
			m_Order.push_back (i);
		}
		if (m_Sort != SortOrder::Server && m_Order.size () > 1)
		{
			// Fold once per visible label. Ties keep their input order
			// in both directions, independently of the process locale.
			std::vector<std::string> keys (m_Rows.size ());
			for (auto index : m_Order) keys[index] = SearchText (m_Rows[index].label, m_Fold);
			std::stable_sort (m_Order.begin (), m_Order.end (), [&] (size_t left, size_t right)
			{
				return m_Sort == SortOrder::Ascending ? keys[left] < keys[right] : keys[right] < keys[left];
			});
		}
		std::set<std::string> retained;
		int next = -1;
		for (int i = 0; i < Count (); ++i)
		{
			const auto & id = At (i).id;
			if (!id.empty () && id == previous) next = i;
			if (m_Checked.contains (id)) retained.insert (id);
		}
		m_Checked = std::move (retained);
		if (m_Anchor >= 0 && (next < 0 || next != m_Index || before != m_Order)) CancelRegion ();
		if (next >= 0) m_Index = next;
		m_Index = std::clamp (m_Index, 0, std::max (0, Count () - 1));
		Reveal ();
		FindMatches ();
		return next >= 0;
	}
	void FindMatches ()
	{
		m_Matches.clear ();
		if (m_Search.empty ()) return;
		const auto search = SearchText (m_Search, m_Fold);
		for (int i = 0; i < Count (); ++i)
		{
			const auto & row = At (i);
			if (Contains (row, search)) m_Matches.push_back (i);
		}
	}
	void Reveal ()
	{
		m_Top = std::clamp (m_Top, 0, std::max (0, Count () - m_Page));
		if (m_Index < m_Top) m_Top = m_Index;
		if (m_Index >= m_Top + m_Page) m_Top = m_Index - m_Page + 1;
	}

	std::vector<Row> m_Rows;
	std::vector<size_t> m_Order;
	std::vector<int> m_Matches;
	std::set<std::string> m_Checked;
	std::string m_Search, m_Filter;
	int m_Index = 0, m_Top = 0, m_Page = 1, m_Pan = 0, m_Anchor = -1;
	Mode m_Mode = Mode::Navigation;
	SortOrder m_Sort = SortOrder::Server;
	bool m_Fold = true, m_Reverse = false;
};

class Navigation
{
public:
	void Visit (Location location)
	{
		Push (m_Back, std::move (location));
		m_Forward.clear ();
	}
	std::optional<Location> Jump (bool back, Location current)
	{
		auto & source = back ? m_Back : m_Forward;
		if (source.empty ()) return std::nullopt;
		Push (back ? m_Forward : m_Back, std::move (current));
		auto result = std::move (source.back ());
		source.pop_back ();
		return result;
	}
	bool Mark (char letter, Location location)
	{
		if (letter < 'a' || letter > 'z') return false;
		m_Marks[static_cast<size_t> (letter - 'a')] = std::move (location);
		return true;
	}
	std::optional<Location> Recall (char letter) const
	{
		if (letter < 'a' || letter > 'z') return std::nullopt;
		return m_Marks[static_cast<size_t> (letter - 'a')];
	}
private:
	static void Push (std::deque<Location> & list, Location location)
	{
		if (list.size () == 32) list.pop_front ();
		list.push_back (std::move (location));
	}
	std::deque<Location> m_Back, m_Forward;
	std::array<std::optional<Location>, 26> m_Marks;
};
}
#endif
