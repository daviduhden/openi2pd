/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local router family names.
 */
#ifndef I2PD_FAMILY_NAME_H
#define I2PD_FAMILY_NAME_H

#include <string_view>

namespace i2p::data
{
	/// Local publication uses the lower-case RouterInfo spelling.
	/// Reject path aliases and punctuation-only labels before lookup.
	constexpr bool IsLocalFamilyName (std::string_view name) noexcept
	{
		if (name.empty () || name.size () > 32 || name.front () == '.' || name.back () == '.'
			|| name.find ("..") != name.npos) return false;
		// Exclude Win32 devices even when an extension is present.
		const auto stem = name.substr (0, name.find ('.'));
		if (stem == "nul" || stem == "con" || stem == "aux" || stem == "prn"
			|| (stem.size () == 4 && (stem.starts_with ("com") || stem.starts_with ("lpt"))
				&& stem.back () >= '0' && stem.back () <= '9')) return false;
		bool label = false;
		for (const char c : name)
		{
			if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) label = true;
			else if (c != '-' && c != '_' && c != '.') return false;
		}
		return label;
	}
}
#endif
