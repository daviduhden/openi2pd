/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Convert UTF-8 presentation text for the Windows desktop shell.
 */

#ifndef OPENI2PD_WIN32_WINDOW_TEXT_H
#define OPENI2PD_WIN32_WINDOW_TEXT_H

#include <climits>
#include <cstddef>
#include <string_view>
#include <windows.h>

namespace i2p::win32
{
	enum class WindowTextLayout
	{
		SingleLine,
		Multiline
	};

	/// Copy one complete UTF-8 label into a Windows UTF-16 field.
	/// Permit line feeds only in prompts and status reports. Reject
	/// controls that can conceal or reorder part of a command.
	/// Leave the field empty on invalid input or insufficient space.
	template <std::size_t Capacity>
	bool CopyWindowText (wchar_t (&field)[Capacity], std::string_view text,
		WindowTextLayout layout = WindowTextLayout::SingleLine) noexcept
	{
		static_assert (Capacity > 1 && Capacity <= INT_MAX);
		field[0] = L'\0';
		if (text.empty ()) return true;
		if (text.size () > static_cast<std::size_t> (INT_MAX) || text.find ('\0') != std::string_view::npos)
			return false;
		const int length = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, text.data (),
			static_cast<int> (text.size ()), field, static_cast<int> (Capacity - 1));
		// MultiByteToWideChar returns zero on failure and can leave
		// partial output in the destination.
		field[length] = L'\0';
		if (!length) return false;
		for (const auto c : std::wstring_view (field, static_cast<std::size_t> (length)))
		{
			if (c == L'\n' && layout == WindowTextLayout::Multiline) continue;
			if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == 0x061c || c == 0x200e || c == 0x200f
				|| (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069) || c == 0xfeff)
			{
				field[0] = L'\0';
				return false;
			}
		}
		return true;
	}
}

#endif
