/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: single-threaded mail terminal rendering.
 */

#pragma once

#include "UiInput.h"
#include <algorithm>
#include <string>
#include <string_view>

namespace i2p::mail::workspace
{
/// A frame is valid only for the dimensions seen at construction.
/// Reserve a final column to avoid wrapping in the lower right cell.
struct Screen
{
	int height = 0, width = 0;

	Screen (std::string_view title, std::string_view narrow)
	{
		term::Dimensions (height, width);
		term::ShowCursor (false);
		term::Clear ();
		std::string header (title);
		if (Ready () && title.find ("openi2pd") == std::string_view::npos)
		{
			auto cells = [] (std::string_view value)
			{
				int columns = 0;
				for (size_t offset = 0; offset < value.size ();)
				{
					const auto grapheme = text::NextGrapheme (value, offset);
					columns += grapheme.width;
					offset += grapheme.length;
				}
				return columns;
			};
			constexpr std::string_view brand = "openi2pd Mail";
			constexpr std::string_view compact = "openi2pd";
			const int room = width - 1;
			const int content = cells (header);
			const int brandWidth = cells (brand);
			const int compactWidth = cells (compact);
			if (content + 2 + brandWidth <= room)
			{
				header.append (static_cast<size_t> (room - content - brandWidth), ' ');
				header.append (brand.data (), brand.size ());
			}
			else if (content + 2 + compactWidth <= room)
			{
				header.append (static_cast<size_t> (room - content - compactWidth), ' ');
				header.append (compact.data (), compact.size ());
			}
		}
		if (Ready ()) Line (0, header, term::ATTR_BOLD);
		else Line (0, narrow, term::ATTR_BOLD);
	}

	bool Ready () const noexcept { return height >= 8 && width >= 28; }
	size_t Page () const noexcept { return Ready () ? static_cast<size_t> (height - 3) : 0; }

	void Line (int row, std::string_view line, int style = term::ATTR_NORMAL) const
	{
		if (row < 0 || row >= height || width < 2) return;
		term::SetAttribute (style);
		term::Move (row, 0);
		term::Put (line, width - 1);
		term::SetAttribute (term::ATTR_NORMAL);
	}

	void Footer (std::string_view status, std::string_view keys) const
	{
		if (!Ready ()) return;
		Line (height - 2, status, term::ATTR_BOLD);
		Line (height - 1, keys);
	}

	/// Position the cursor at an editor boundary. Passwords never
	/// have an editor and must not go through this renderer.
	void Input (int row, const Editor & editor) const
	{
		if (!Ready () || row <= 0 || row >= height - 2) return;
		const auto data = editor.Text ();
		auto start = editor.Cursor ();
		int column = 0;
		while (start)
		{
			const auto previous = editor.Previous (start);
			int cells = 0;
			for (size_t pos = previous; pos < start;)
			{
				const auto unit = text::DisplayUnit (data, pos);
				cells += unit.width;
				pos += unit.length;
			}
			if (column + cells > width - 3) break;
			column += cells;
			start = previous;
		}
		const auto end = start + text::FitLength (data.substr (start), width - 1);
		const auto [first, last] = editor.Selection ();
		const auto a = std::clamp (first, start, end), b = std::clamp (last, start, end);
		term::Move (row, 0);
		term::Put (data.substr (start, a - start));
		term::SetAttribute (term::ATTR_REVERSE);
		term::Put (data.substr (a, b - a));
		term::SetAttribute (term::ATTR_NORMAL);
		term::Put (data.substr (b, end - b));
		term::Move (row, column);
		term::ShowCursor (true);
	}

	/// A discarded byte invalidates the field. A deferred Meta key
	/// cannot become a shortcut in a different page or prompt.
	int Read (int timeout = -1, bool allowMeta = false) const
	{
		term::Refresh ();
		for (;;)
		{
			const int key = term::ReadKey (timeout < 0 ? 200 : timeout);
			if (key == term::KEY_NONE && timeout < 0) continue;
			if (key == term::KEY_NONE || key == term::KEY_RESIZE) return key;
			if (term::IsMetaContinuation () && !allowMeta) continue;
			if (CancelKey (key)) return key;
			int rows, columns;
			term::Dimensions (rows, columns);
			if (!Ready () || rows != height || columns != width) return term::KEY_PASTE_REJECTED;
			return key;
		}
	}
};
}
