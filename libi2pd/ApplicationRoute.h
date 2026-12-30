/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: expected routes for local application listeners.
 */

#pragma once

#include "Decimal.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace i2p::app
{
/// A strict subset of address book names. This is a comparison key,
/// never a host name for the system resolver.
inline bool ValidDestination (std::string_view value)
{
	if (value.size () < 5 || value.size () > 67 || !value.ends_with (".i2p")) return false;
	if (value.ends_with (".b32.i2p"))
	{
		value.remove_suffix (8);
		// 256 bits require 52 base32 digits, with four zero padding bits.
		return value.size () == 52 && (value.back () == 'a' || value.back () == 'q')
			&& value.find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") == value.npos;
	}
	value.remove_suffix (4);
	for (;;)
	{
		const auto dot = value.find ('.');
		const auto label = value.substr (0, dot);
		if (label.empty () || label.starts_with ('-') || label.ends_with ('-') || label.starts_with ("xn--")
			|| label.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789-") != label.npos)
			return false;
		if (dot == value.npos)
			return label.size () != 52 && label != "b32" && label != "b33" && label != "proxy"
				&& label != "router" && label != "console";
		value.remove_prefix (dot + 1);
	}
}

/// An equality check against one existing listener. The remote port
/// can be zero for I2P streaming. Zero never means a wildcard here.
struct ApplicationRoute
{
	enum class Kind { Irc, Mail };
	Kind kind;
	std::uint16_t local, remote;
	std::string destination;

	bool Valid () const
	{
		return (kind == Kind::Irc || kind == Kind::Mail) && local >= 1024 && ValidDestination (destination);
	}

	std::string Encode () const
	{
		if (!Valid ()) return { };
		return (kind == Kind::Irc ? "irc " : "mail ") + std::to_string (local) + " " + std::to_string (remote)
			+ " " + destination;
	}

	static std::optional<ApplicationRoute> Parse (std::string_view value)
	{
		if (value.size () > 84) return { };
		ApplicationRoute route { };
		if (value.starts_with ("irc "))
		{
			route.kind = Kind::Irc;
			value.remove_prefix (4);
		}
		else if (value.starts_with ("mail "))
		{
			route.kind = Kind::Mail;
			value.remove_prefix (5);
		}
		else return { };

		auto port = [&value] (std::uint16_t & result)
		{
			const auto space = value.find (' ');
			if (space > 5 || !i2p::util::ReadCanonicalDecimal (value.substr (0, space), result)) return false;
			value.remove_prefix (space + 1);
			return true;
		};
		if (!port (route.local) || !port (route.remote)) return { };
		route.destination = value;
		if (!route.Valid ()) return { };
		return route;
	}
};
}
