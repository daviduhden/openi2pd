/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: read-only projection of console settings.
 */

#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "Expected.h"

namespace i2p::tui::detail
{
struct ConsoleConfig
{
	std::string datadir, socket, language;
};

/// Return only the final path component for a user-facing configuration
/// diagnostic without copying a private directory.
inline std::string ConsoleConfigName (const std::filesystem::path & path)
{
	try
	{
		const auto bytes = path.filename ().u8string ();
		if (!bytes.empty ())
			return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	}
	catch (...)
	{
	}
	return "configuration file";
}

/// Match the daemon's top-level keys, dotted keys and [tui] section.
/// A private client-only file can also supply [tui] language or lang.
/// Do not import an unrelated section's datadir or retain its operands.
inline i2p::expected<ConsoleConfig, std::string> ReadConfigValues (const std::filesystem::path & path)
{
	std::ifstream config (path);
	if (!config) return i2p::unexpected ("can't open " + ConsoleConfigName (path));
	auto trim = [] (std::string_view value)
	{
		const auto first = value.find_first_not_of (" \t\r");
		if (first == value.npos) return std::string_view { };
		return value.substr (first, value.find_last_not_of (" \t\r") - first + 1);
	};

	ConsoleConfig values;
	std::string language, line;
	bool global = true, tui = false;
	while (config.peek () != std::char_traits<char>::eof ())
	{
		// Avoid an unlimited allocation on a malformed configuration.
		line.clear ();
		for (char ch; config.get (ch) && ch != '\n';)
		{
			if (!ch || line.size () == 1024 * 1024) return i2p::unexpected ("invalid configuration line");
			line.push_back (ch);
		}
		auto text = trim (std::string_view (line).substr (0, line.find ('#')));
		if (text.empty ()) continue;
		if (text.front () == '[' && text.back () == ']')
		{
			const auto section = trim (text.substr (1, text.size () - 2));
			global = section.empty ();
			tui = section == "tui";
			continue;
		}
		const auto equals = text.find ('=');
		if (equals == text.npos) continue;
		const auto key = trim (text.substr (0, equals));
		const auto value = trim (text.substr (equals + 1));
		if (global && key == "datadir" && values.datadir.empty ()) values.datadir = value;
		else if (global && key == "lang") language = value;
		else if ((tui && key == "socket") || (global && key == "tui.socket")) values.socket = value;
		else if (tui && (key == "language" || key == "lang")) values.language = value;
	}
	if (config.bad ()) return i2p::unexpected ("can't read " + ConsoleConfigName (path));
	if (values.language.empty ()) values.language = language;
	return values;
}
}
