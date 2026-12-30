/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: tunnel section parsing over a single owned input.
 */

#ifndef OPENI2PD_TUNNEL_CONFIG_PARSER_H
#define OPENI2PD_TUNNEL_CONFIG_PARSER_H

#include <cstddef>
#include <cstdint>
#include <istream>
#include <span>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <boost/property_tree/ini_parser.hpp>
#include "SecureBytes.h"
#include "TunnelConfigInput.h"
#include "TunnelDestinationCache.h"

namespace i2p::client
{
	inline constexpr std::size_t MAX_TUNNEL_CONFIG_SECTIONS = 1024;

	enum class TunnelParseMode { Startup, Reload };

	/// Query the original fields, including mixed-case aliases. The INI
	/// reader only detects duplicates with identical spelling.
	[[nodiscard]] inline bool ReadTunnelBoolean (
		const boost::property_tree::ptree & section, std::string_view name, bool fallback)
	{
		using i2p::util::TunnelBooleanOption;
		auto setting = TunnelBooleanOption::Unrelated;
		for (const auto & [key, field] : section)
		{
			const auto option = i2p::util::ParseTunnelBooleanOption (key, field.data (), name);
			if (option == TunnelBooleanOption::Unrelated) continue;
			if (option == TunnelBooleanOption::Invalid || setting != TunnelBooleanOption::Unrelated)
				throw std::invalid_argument ("Invalid or duplicate tunnel boolean");
			setting = option;
		}
		return setting == TunnelBooleanOption::Unrelated ? fallback : setting == TunnelBooleanOption::Enabled;
	}

	[[nodiscard]] inline bool IsolatedTorrentStorage (const boost::property_tree::ptree & section)
	{
		return ReadTunnelBoolean (section, i2p::util::TUNNEL_ISOLATED_STORAGE, false);
	}

	/// An explicit empty key has the same meaning as the omitted option
	/// for torrents. A leading zero tells the DHT to keep state in memory.
	[[nodiscard]] inline bool ConfigureTorrentIdentity (std::string & keys, std::string & dhtFileName)
	{
		if (keys.empty ()) keys = "transient";
		if (!UsesTransientTunnelKeys (keys)) return false;
		if (dhtFileName.empty ()) dhtFileName.push_back ('\0');
		return true;
	}

	// Avoid materializing an arbitrarily large number of sections just
	// to reject the file afterward. Like read_ini, ignore empty sections
	// and count a key before the first header as a top-level entry. A
	// malformed file still gets the usual per-section startup recovery.
	inline bool FitsTunnelSectionBudget (std::string_view text, std::size_t remaining)
	{
		bool header = false, populated = false;
		while (!text.empty ())
		{
			const auto end = text.find ('\n');
			const auto line = text.substr (0, end);
			text.remove_prefix (end == text.npos ? text.size () : end + 1);
			const auto first = line.find_first_not_of (" \t\r\v\f");
			if (first == line.npos || line[first] == ';' || line[first] == '#') continue;
			if (line[first] == '[')
			{
				header = true;
				populated = false;
			}
			else if ((!header || !populated) && line.find ('=', first + 1) != line.npos)
			{
				if (!remaining) return false;
				--remaining;
				populated = true;
			}
		}
		return true;
	}

	// Boost reads an istream. Avoid copying tunnel credentials to another
	// owning stringstream. No writer has access to this get area.
	class TunnelSectionBuffer final : public std::streambuf
	{
	public:
		explicit TunnelSectionBuffer (std::span<std::uint8_t> bytes)
		{
			if (bytes.empty ()) return;
			auto * first = reinterpret_cast<char *> (bytes.data ());
			setg (first, first, first + bytes.size ());
		}
	};

	/// Return false for startup recovery. Reload never accepts part of
	/// the file. The caller owns the bytes throughout the synchronous parse.
	inline bool ParseTunnelSections (SecureBytes & source, TunnelParseMode mode,
		boost::property_tree::ptree & output, std::size_t remaining)
	{
		const auto text = source.as_string_view ();
		auto parse = [&] (std::size_t begin, std::size_t size, boost::property_tree::ptree & result)
		{
			TunnelSectionBuffer buffer (source.mutable_view ().subspan (begin, size));
			std::istream input (&buffer);
			// A stream failure must not look like recoverable INI syntax.
			input.exceptions (std::ios::badbit);
			boost::property_tree::read_ini (input, result);
			if (result.size () > remaining) throw std::length_error ("Tunnel section limit");
		};
		if (!FitsTunnelSectionBudget (text, remaining))
		{
			if (mode == TunnelParseMode::Reload) throw std::length_error ("Tunnel section limit");
		}
		else
		{
			try
			{
				parse (0, source.size (), output);
				return true;
			}
			catch (const boost::property_tree::ini_parser_error &)
			{
				if (mode == TunnelParseMode::Reload) throw;
			}
		}

		// Startup historically salvages other sections after a syntax
		// error. Never reread the path, log a section name or expose an
		// exception that may contain input supplied by the administrator.
		output.clear ();
		auto recover = [&] (std::size_t begin, std::size_t end)
		{
			if (begin == end) return;
			// A preamble has no section delimiter. Bound its top-level
			// entries even on the recovery path.
			if (!begin && !FitsTunnelSectionBudget (text.substr (0, end), MAX_TUNNEL_CONFIG_SECTIONS))
				throw std::length_error ("Tunnel section limit");
			boost::property_tree::ptree section;
			try
			{
				parse (begin, end - begin, section);
			}
			catch (const boost::property_tree::ini_parser_error &)
			{
				return;
			}
			for (const auto & field : section) output.push_back (field);
			remaining -= section.size ();
		};
		std::size_t begin = 0;
		for (std::size_t line = 0; line < text.size ();)
		{
			const auto end = text.find ('\n', line);
			const auto part = text.substr (line, end == text.npos ? text.npos : end - line);
			const auto first = part.find_first_not_of (" \t\r\v\f");
			if (first != part.npos && part[first] == '[')
			{
				recover (begin, line);
				begin = line;
			}
			if (end == text.npos) break;
			line = end + 1;
		}
		recover (begin, text.size ());
		return false;
	}
}

#endif
