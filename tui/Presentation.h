/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: shared cell geometry and incremental terminal presentation.
 */
#ifndef OPENI2PD_TUI_PRESENTATION_H
#define OPENI2PD_TUI_PRESENTATION_H

#include "Terminal.h"
#include "TerminalText.h"
#include "TuiProtocol.h"
#include <algorithm>
#include <concepts>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p::tui::ui
{
enum class Split { None, Right, Below };

/// Borrow one service result until the original reply is retired.
/// Only the TLS preview reaches 96 bytes. The field-specific
/// parser checks the returned token before accepting any ticket.
inline std::string_view ServiceReply (std::string_view payload, std::string_view name) noexcept
{
	if (name.empty () || !payload.starts_with (name)) return { };
	payload.remove_prefix (name.size ());
	if (payload.size () < 3 || payload.size () > 98 || payload.front () != '=' || payload.back () != '\n')
		return { };
	payload.remove_prefix (1);
	payload.remove_suffix (1);
	if (payload.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789|") != payload.npos) return { };
	return payload;
}

/// Assemble one immutable TUNNEL-REPORT in wire order. Each page must
/// describe the same ticket, phase and total. A failed page retires
/// the entire report so a partial review cannot authorize a reload.
class TunnelReport
{
public:
	struct Entry { std::string change, name; };

	TunnelReport () = default;
	TunnelReport (int32_t ticket, bool preview): m_Ticket (ticket > 0 ? ticket : 0), m_Preview (preview) { }

	int32_t Ticket () const noexcept { return m_Ticket; }
	bool Preview () const noexcept { return m_Preview; }
	bool Complete () const noexcept { return m_Total && *m_Total == m_Entries.size (); }
	bool Loading () const noexcept { return m_Ticket && !Complete (); }
	const std::vector<Entry> & Entries () const noexcept { return m_Entries; }

	/// Copy each public label before the frame is released. Only an
	/// explicit zero count with all four metadata fields is empty.
	bool Append (std::string_view payload)
	{
		if (Loading () && DecodePage (payload)) return true;
		*this = { };
		return false;
	}

private:
	bool DecodePage (std::string_view payload)
	{
		if (payload.empty () || payload.size () > MAX_RESPONSE_PAYLOAD) return false;
		const auto offset = m_Entries.size ();
		bool ticket = false, preview = false, position = false, total = false;
		while (!payload.empty ())
		{
			const auto end = payload.find ('\n');
			if (end == payload.npos) return false;
			const auto line = payload.substr (0, end);
			payload.remove_prefix (end + 1);
			const auto split = line.find ('=');
			if (split == line.npos) return false;
			const auto key = line.substr (0, split);
			const auto value = line.substr (split + 1);
			if (key == "ticket")
			{
				if (ticket || value != std::to_string (m_Ticket)) return false;
				ticket = true;
			}
			else if (key == "preview")
			{
				if (preview || value != (m_Preview ? "1" : "0")) return false;
				preview = true;
			}
			else if (key == "offset")
			{
				if (position || value != std::to_string (offset)) return false;
				position = true;
			}
			else if (key == "total")
			{
				const auto count = detail::ParseUnsigned (value);
				if (total || !count || *count > 2048 || value != std::to_string (*count)
					|| (m_Total && *m_Total != *count)) return false;
				m_Total = static_cast<size_t> (*count);
				total = true;
			}
			else if (key == "item")
			{
				if (m_Entries.size () - offset >= 16 || !AddEntry (value)) return false;
			}
			else return false;
		}
		return ticket && preview && position && total && *m_Total >= offset
			&& m_Entries.size () - offset == std::min<size_t> (16, *m_Total - offset);
	}

	bool AddEntry (std::string_view value)
	{
		const auto split = value.find ('|');
		if (split == value.npos) return false;
		const auto change = value.substr (0, split);
		if (change != "keep")
		{
			if (m_Preview)
			{
				if (change != "add" && change != "replace" && change != "remove") return false;
			}
			else if (change != "applied" && change != "failed" && change != "restored"
				&& change != "recovery-failed" && change != "skipped") return false;
		}
		value.remove_prefix (split + 1);
		if (value.empty () || value.size () > 2 * MAX_TUNNEL_SERVICE_NAME_LENGTH) return false;
		auto name = UnescapeValue (value);
		if (!IsReviewableTunnelName (name) || EscapeValue (name) != value) return false;
		if (!m_Names.insert (name).second) return false;
		m_Entries.push_back ({ std::string (change), std::move (name) });
		return true;
	}

	int32_t m_Ticket = 0;
	bool m_Preview = false;
	std::optional<size_t> m_Total;
	std::vector<Entry> m_Entries;
	std::set<std::string> m_Names;
};

/// Keep only the public identity fields needed for confirmation.
/// Selected entries can outlive their page within one list revision.
struct TransferMark
{
	std::string name, hash;

	bool Matches (std::string_view currentName, std::string_view currentHash) const noexcept
	{
		return name == currentName && hash == currentHash;
	}
};

using TransferMarks = std::map<int, TransferMark>;

inline bool MarkTransfer (TransferMarks & marks, int id, std::string_view name, std::string_view hash)
{
	if (id <= 0 || name.size () > 4096 || hash.size () != 40
		|| hash.find_first_not_of ("0123456789abcdefABCDEF") != hash.npos) return false;
	if (const auto found = marks.find (id); found != marks.end ()) return found->second.Matches (name, hash);
	if (marks.size () >= 16) return false;
	marks.emplace (id, TransferMark { std::string (name), std::string (hash) });
	return true;
}

inline std::set<int> MarkedIds (const TransferMarks & marks)
{
	std::set<int> ids;
	for (const auto & entry : marks) ids.insert (entry.first);
	return ids;
}

/// If a suspended editor misses text or an editing operation,
/// the old value must not be submitted after the next redraw.
inline constexpr bool DiscardedEdit (int key) noexcept
{
	return (key >= 0 && key <= 255 && key != '\r' && key != '\n')
		|| key == terminal::KEY_BACKSPACE || key == terminal::KEY_DC || key == terminal::KEY_IC
		|| key == terminal::KEY_PASTE || key == terminal::KEY_PASTE_REJECTED;
}

// The frame must actually pass through the renderer between page turns.
// Coalesced input must not skip the rest of a pending confirmation.
class ReviewPages
{
public:
	void Reset () noexcept { *this = ReviewPages { }; }

	void Layout (int columns, int rows, int lines, int perPage) noexcept
	{
		if (columns < 40 || columns > terminal::MaxColumns || rows < 6 || rows > terminal::MaxRows
			|| lines < 1 || lines > MaxLines || perPage < 1 || perPage > rows - 2)
			return Reset ();
		if (m_Columns != columns || m_Rows != rows || m_Lines != lines || m_PerPage != perPage)
			m_Page = 0;
		m_Columns = columns;
		m_Rows = rows;
		m_Lines = lines;
		m_PerPage = perPage;
		m_Presented = false;
	}

	void Present () noexcept { m_Presented = m_Lines > 0; }

	void Turn (bool forward) noexcept
	{
		if (!m_Presented) return;
		const int next = m_Page + (forward ? 1 : -1);
		if (next < 0 || next >= Count ()) return;
		m_Page = next;
		m_Presented = false;
	}

	bool CanSubmit (int columns, int rows) const noexcept
	{
		return m_Presented && m_Columns == columns && m_Rows == rows && Last ();
	}

	int Page () const noexcept { return m_Page; }
	int Count () const noexcept { return (m_Lines + m_PerPage - 1) / m_PerPage; }
	int Offset () const noexcept { return m_Page * m_PerPage; }
	bool Last () const noexcept { return m_Page + 1 == Count (); }
	static constexpr int MaxLines = 4096;

private:
	int m_Columns = 0, m_Rows = 0, m_Lines = 0, m_PerPage = 1, m_Page = 0;
	bool m_Presented = false;
};

struct Rect
{
	int y = 0, x = 0, height = 0, width = 0;
	bool Contains (int row, int column) const
	{
		return row >= y && row < y + height && column >= x && column < x + width;
	}
};
struct Layout
{
	Rect screen, rail, body, detail;

	// Work exclusively in terminal cells. Modal reviews have the full
	// width, matching the geometry used to authorize their confirmations.
	static Layout Measure (int rows, int columns, bool modal, bool compact, Split split, bool zoom, bool rightFocused)
	{
		Layout layout;
		const int h = std::clamp (rows, 0, terminal::MaxRows);
		const int w = std::clamp (columns, 0, terminal::MaxColumns);
		layout.screen = { 0, 0, h, w };
		if (h < 6 || w < 40) return layout;
		layout.body = { 2, 0, h - 4, w };
		if (modal) return layout;
		if (zoom)
		{
			if (rightFocused && split != Split::None) layout.detail = layout.body;
			return layout;
		}
		if (!compact && h >= 16 && w >= 100)
		{
			layout.rail = { 2, 0, h - 4, w >= 120 ? 21 : 15 };
			layout.body.x = layout.rail.width;
			layout.body.width -= layout.rail.width;
		}
		if (split == Split::None) return layout;
		if ((split == Split::Right && layout.body.width >= 106) || (h < 17 && layout.body.width >= 98))
		{
			const int side = std::clamp (layout.body.width / 3, 32, 54);
			layout.body.width -= side;
			layout.detail = { 2, layout.body.x + layout.body.width, layout.body.height, side };
		}
		else if (h >= 17)
		{
			const int below = std::clamp (layout.body.height / 3, 5, 14);
			layout.body.height -= below;
			layout.detail = { 2 + layout.body.height, layout.body.x, below, layout.body.width };
		}
		else if (rightFocused) layout.detail = layout.body;
		return layout;
	}
};

struct Span
{
	int column, width, attributes;
	std::string text;
	bool operator== (const Span &) const = default;
};

/// The only device-dependent drawing operations. Tests can pass a
/// memory sink with the same interface, including final cursor state.
struct TerminalOutput
{
	void Clear () const { terminal::Clear (); }
	void Erase (int row) const
	{
		terminal::Move (row, 0);
		terminal::ClearToEol ();
	}
	void Write (int row, const Span & span) const
	{
		terminal::Move (row, span.column);
		terminal::SetAttribute (span.attributes);
		terminal::Put (span.text, span.width);
		terminal::SetAttribute (terminal::ATTR_NORMAL);
	}
	void Finish (int y, int x) const
	{
		terminal::ShowCursor (y >= 0);
		if (y >= 0) terminal::Move (y, x);
		terminal::Refresh ();
	}
};

class Frame
{
public:
	void Begin (const Rect & screen, bool ascii)
	{
		if (m_Width != screen.width || m_Height != screen.height || ascii != m_Ascii) Invalidate ();
		m_Width = screen.width;
		m_Height = screen.height;
		m_Ascii = ascii;
		m_Lines.resize (static_cast<size_t> (m_Height));
		for (auto & line : m_Lines) line.clear ();
		m_Y = -1;
		m_X = 0;
	}

	void Invalidate () { m_Presented.clear (); m_Invalid = true; }

	void Cursor (int y, int x)
	{
		if (y < 0 || y >= m_Height || x < 0 || x >= m_Width) return;
		m_Y = y;
		m_X = x;
	}

	void Cover (int row)
	{
		if (row >= 0 && row < m_Height) m_Lines[static_cast<size_t> (row)].clear ();
	}

	void Write (int row, int column, int width, std::string_view text, int attributes)
	{
		if (row < 0 || row >= m_Height || column < 0 || column >= m_Width || width < 1 || text.empty ()) return;
		width = std::min (width, m_Width - column - (row == m_Height - 1 ? 1 : 0));
		if (width <= 0) return;
		std::string clean;
		clean.reserve (std::min (text.size (), static_cast<size_t> (width) * 4));
		int remaining = width;
		for (size_t offset = 0; offset < text.size ();)
		{
			const auto unit = terminal::text::DisplayUnit (text, offset);
			const auto cp = unit.codePoint;
			const int cells = unit.width;
			if (cells > remaining) break;
			// A leading combining mark could affect an adjacent field.
			if (cells || !clean.empty ())
			{
				if (cp <= 126) clean += static_cast<char> (cp);
				else if (m_Ascii && cells) clean.append (static_cast<size_t> (cells), '?');
				else if (!m_Ascii) clean += terminal::text::Encode (cp);
			}
			offset += unit.length;
			remaining -= cells;
		}
		if (!clean.empty ())
			m_Lines[static_cast<size_t> (row)].push_back ({ column, width, attributes, std::move (clean) });
	}

	template <typename Output>
	void Commit (Output & output)
	{
		if (m_Invalid) output.Clear ();
		for (size_t row = 0; row < m_Lines.size (); ++row)
		{
			if (!m_Invalid && m_Lines[row] == m_Presented[row]) continue;
			if (!m_Invalid) output.Erase (static_cast<int> (row));
			for (const auto & span : m_Lines[row]) output.Write (static_cast<int> (row), span);
		}
		output.Finish (m_Y, m_X);
		m_Invalid = false;
		m_Presented.swap (m_Lines);
	}

private:
	std::vector<std::vector<Span>> m_Lines, m_Presented;
	int m_Width = 0, m_Height = 0, m_Y = -1, m_X = 0;
	bool m_Invalid = true, m_Ascii = false;
};
}
#endif
