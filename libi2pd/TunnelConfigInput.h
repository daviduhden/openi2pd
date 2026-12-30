/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded tunnel configuration inputs.
 */

#ifndef OPENI2PD_TUNNEL_CONFIG_INPUT_H
#define OPENI2PD_TUNNEL_CONFIG_INPUT_H

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "SecureBytes.h"

namespace i2p::fs
{
	inline constexpr std::size_t MAX_TUNNEL_CONFIG_FILES = 256;
	inline constexpr std::size_t MAX_TUNNEL_CONFIG_BYTES = 4 * 1024 * 1024;
	inline constexpr std::size_t MAX_TUNNEL_KEY_BYTES = 64 * 1024;

	/// Read an operator-named destination key. An absent key returns
	/// empty bytes. Existing files must be nonempty, singly linked and
	/// regular. Failures throw before a caller can request creation.
	[[nodiscard]] SecureBytes ReadTunnelKeyInput (const std::string & path);

	struct TunnelConfigInput
	{
		// Directory enumeration can return a name outside the Windows
		// narrow code page. Open that exact native name.
		std::filesystem::path path;
		SecureBytes bytes;
	};

	struct TunnelConfigSnapshot
	{
		std::vector<TunnelConfigInput> files;
		// Expanding an imported filter consumes the same byte allowance.
		std::size_t remaining = MAX_TUNNEL_CONFIG_BYTES;
	};

	/// Collect the optional main file and regular .conf fragments, then
	/// read each once. Empty files are valid. A partial traversal, refused
	/// input or exhausted budget throws before any section is applied.
	/// A successful read does not lock the directory against later edits.
	[[nodiscard]] TunnelConfigSnapshot ReadTunnelConfigInputs (
		const std::string & mainFile, const std::string & directory);
}

namespace i2p::util
{
	enum class TunnelBooleanOption { Unrelated, Disabled, Enabled, Invalid };
	inline constexpr std::string_view TUNNEL_ISOLATED_STORAGE = "isolatedstorage";

	// Use the same exact, ASCII-only spelling at role admission and when
	// creating the torrent tunnel. An invalid value must never select
	// direct storage via a defaulted bool conversion.
	[[nodiscard]] inline TunnelBooleanOption ParseTunnelBooleanOption (
		std::string_view key, std::string_view value, std::string_view expectedKey)
	{
		auto matches = [] (std::string_view field, std::string_view expected)
		{
			constexpr std::string_view space = " \t\r\v\f";
			const auto first = field.find_first_not_of (space);
			if (first == field.npos) return false;
			field = field.substr (first, field.find_last_not_of (space) - first + 1);
			const auto lower = [] (char c)
			{
				return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
			};
			return std::ranges::equal (field, expected, {}, lower, lower);
		};
		if (!matches (key, expectedKey)) return TunnelBooleanOption::Unrelated;
		if (matches (value, "true") || matches (value, "1") || matches (value, "yes"))
			return TunnelBooleanOption::Enabled;
		if (matches (value, "false") || matches (value, "0") || matches (value, "no"))
			return TunnelBooleanOption::Disabled;
		return TunnelBooleanOption::Invalid;
	}

	[[nodiscard]] inline TunnelBooleanOption ParseTunnelStorageOption (
		std::string_view key, std::string_view value)
	{
		return ParseTunnelBooleanOption (key, value, TUNNEL_ISOLATED_STORAGE);
	}
}

#endif
