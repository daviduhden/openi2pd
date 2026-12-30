/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded tunnel storage preflight.
 */

#ifndef OPENI2PD_TUNNEL_STORAGE_SCAN_H
#define OPENI2PD_TUNNEL_STORAGE_SCAN_H

#include <algorithm>
#include <cstddef>
#include <string_view>
#include "TunnelConfigInput.h"

namespace i2p::util
{
	// An early positive result can reject an unsupported role. An empty
	// result never authorizes a worker. ClientContext still parses each
	// section and the storage worker independently checks its authority.
	inline constexpr std::size_t MAX_TUNNEL_SCAN_BYTES = i2p::fs::MAX_TUNNEL_CONFIG_BYTES;

	inline bool RequestsIsolatedStorage (std::string_view input)
	{
		if (input.size () > MAX_TUNNEL_SCAN_BYTES || input.find ('\0') != input.npos) return false;
		while (!input.empty ())
		{
			const auto end = input.find ('\n');
			const auto line = input.substr (0, end);
			const auto separator = line.find_first_of ("=:");
			if (separator != std::string_view::npos
				&& ParseTunnelStorageOption (line.substr (0, separator), line.substr (separator + 1))
					== TunnelBooleanOption::Enabled)
				return true;
			if (end == std::string_view::npos) break;
			input.remove_prefix (end + 1);
		}
		return false;
	}

	inline bool RequestsIsolatedStorage (const i2p::fs::TunnelConfigSnapshot & snapshot)
	{
		return std::ranges::any_of (snapshot.files,
			[] (const auto & input) { return RequestsIsolatedStorage (input.bytes.as_string_view ()); });
	}
}

#endif
