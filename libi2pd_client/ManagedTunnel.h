/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: versioned native tunnel profiles.
 */
#ifndef I2PD_MANAGED_TUNNEL_H
#define I2PD_MANAGED_TUNNEL_H
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include "AddressBook.h"

namespace i2p::client
{
	/// A validated profile has no user-controlled filesystem field.
	/// ID and revision are assigned by the daemon. A create request
	/// must use "new" and revision zero. Parse again before saving.
	struct ManagedTunnel
	{
		struct Client { std::string destination; };
		struct Server {};
		std::variant<Client, Server> route = Server {};
		std::string id, name, kind;
		int32_t revision = 0;
		uint16_t port = 0, remote = 0;
		bool dedicated = false, start = false;

		/// Canonical non-secret control and storage representation.
		std::string Encode () const
		{
			const auto * client = std::get_if<Client> (&route);
			return "v1|" + id + "|" + std::to_string (revision) + "|" + name + "|" + kind + "|"
				+ std::to_string (port) + "|" + std::to_string (remote) + "|"
				+ (client ? client->destination : "-") + (dedicated ? "|1" : "|0") + (start ? "|1" : "|0");
		}

		/// Reject aliases and separators before constructing a path.
		static bool ValidId (std::string_view text)
		{
			return text.size () == 32 && text.find_first_not_of ("0123456789abcdef") == text.npos;
		}

		/// No implicit defaults. Each field must round-trip exactly.
		static std::optional<ManagedTunnel> Parse (std::string_view text)
		{
			if (text.size () > 256) return {};
			std::array<std::string_view, 10> fields;
			auto tail = text;
			for (auto & field : fields)
			{
				auto sep = tail.find ('|');
				field = tail.substr (0, sep);
				if (field.empty ()) return {};
				tail = sep == tail.npos ? std::string_view {} : tail.substr (sep + 1);
			}
			auto number = [] (std::string_view value, auto & out)
			{
				const auto end = value.data () + value.size ();
				const auto [ptr, error] = std::from_chars (value.data (), end, out);
				return error == std::errc {} && ptr == end;
			};
			ManagedTunnel profile;
			profile.id = fields[1];
			profile.name = fields[3];
			profile.kind = fields[4];
			profile.dedicated = fields[8] == "1";
			profile.start = fields[9] == "1";
			if (!number (fields[2], profile.revision) || profile.revision < 0 ||
				(profile.revision ? !ValidId (profile.id) : profile.id != "new") ||
				!number (fields[5], profile.port) || profile.port < 1024 ||
				!number (fields[6], profile.remote) || !profile.remote || profile.name.size () > 64 ||
				profile.name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
					!= profile.name.npos) return {};
			if (profile.kind == "client" || profile.kind == "ircclient")
			{
				const auto destination = fields[7];
				if (destination.find_first_not_of ("abcdefghijklmnopqrstuvwxyz0123456789.-") != destination.npos)
					return {};
				if (destination.ends_with (".b32.i2p"))
				{
					i2p::data::IdentHash hash;
					if (destination.size () != 60 || hash.FromBase32 (destination.substr (0, 52)) != 32 ||
						hash.ToBase32 () != destination.substr (0, 52)) return {};
				}
				else if (!IsValidHostName (destination) || !destination.ends_with (".i2p")) return {};
				profile.route = Client { std::string (destination) };
			}
			else if ((profile.kind != "server" && profile.kind != "http") || !profile.dedicated)
				return {};
			if (profile.Encode () != text) return {};
			return profile;
		}
	};
}
#endif
