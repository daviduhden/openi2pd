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
#include "ManagedServerPolicy.h"
#include "ManagedIdlePolicy.h"
#include "LeaseSet.h"
#include "util.h"
#include "TunnelPool.h"

namespace i2p::client
{
	/// A validated profile has no user-controlled filesystem field.
	/// ID and revision are assigned by the daemon. A create request
	/// must use "new" and revision zero. Parse again before saving.
	struct ManagedTunnel
	{
		struct Client { std::string destination; };
		struct Proxy {};
		struct Server {};
		std::variant<Client, Proxy, Server> route = Server {};
		std::string id, name, kind;
		int32_t revision = 0;
		uint16_t port = 0, remote = 0;
		bool dedicated = false, start = false;
		// Editing a v1 record does not implicitly opt it into v2.
		bool extended = false;
		uint16_t sessions = 1024, auxiliary = 0;
		i2p::tunnel::PoolShape pool { 3, 3, 0, 0, 5, 5 };
		std::string tls = "off";
		std::optional<ManagedServerPolicy> publication;
		std::optional<ManagedIdlePolicy> idle;

		/// Expand a validated profile into literal section entries.
		/// Only the daemon chooses I2CP option names and ordinals.
		i2p::util::Mapping ServerOptions () const
		{
			i2p::util::Mapping options;
			if (!publication) return options;
			const auto & policy = *publication;
			for (size_t i = 0; i < policy.records.size (); ++i)
				options.Insert (std::string (i2p::data::LeaseSetServiceRecords::Prefix) + std::to_string (i),
					policy.records[i]);
			if (kind == "http" || kind == "httpbidirserver")
			{
				options.Insert ("maxTotalPosts", std::to_string (policy.total));
				options.Insert ("maxPosts", std::to_string (policy.perOrigin));
				options.Insert ("postCheckTime", std::to_string (policy.window));
				options.Insert ("postBanTime", std::to_string (policy.originBan));
				options.Insert ("postTotalBanTime", std::to_string (policy.totalBan));
			}
			return options;
		}

		/// The local TCP listener may be the paired proxy.
		uint16_t Listener () const
		{
			if (kind == "httpbidirserver") return auxiliary;
			if (kind == "streamrclient" || std::holds_alternative<Server> (route)) return 0;
			return port;
		}

		/// Canonical non-secret control and storage representation.
		std::string Encode () const
		{
			const auto * client = std::get_if<Client> (&route);
			auto record = (idle ? "v4|" : publication ? "v3|" : extended ? "v2|" : "v1|") + id + "|" + std::to_string (revision)
				+ "|" + name + "|" + kind + "|"
				+ std::to_string (port) + "|" + std::to_string (remote) + "|"
				+ (client ? client->destination : "-") + (dedicated ? "|1" : "|0") + (start ? "|1" : "|0");
			if (extended)
				record += "|" + std::to_string (sessions) + "|" + std::to_string (pool.inboundHops)
					+ "|" + std::to_string (pool.outboundHops) + "|" + std::to_string (pool.inboundQuantity)
					+ "|" + std::to_string (pool.outboundQuantity) + "|" + std::to_string (auxiliary) + "|" + tls;
			if (publication) record += publication->Encode ();
			if (idle) record += idle->Encode ();
			return record;
		}

		/// Reject aliases and separators before constructing a path.
		static bool ValidId (std::string_view text)
		{
			return text.size () == 32 && text.find_first_not_of ("0123456789abcdef") == text.npos;
		}

		/// No implicit defaults. Each field must round-trip exactly.
		static std::optional<ManagedTunnel> Parse (std::string_view text)
		{
			ManagedTunnel profile;
			const bool v4 = text.starts_with ("v4|");
			if (v4)
			{
				profile.idle = ManagedIdlePolicy::Parse (text);
				if (!profile.idle) return {};
			}
			const bool v3 = text.starts_with ("v3|");
			if (v3)
			{
				profile.publication = ManagedServerPolicy::Parse (text);
				if (!profile.publication) return {};
			}
			const bool v2 = v4 || v3 || text.starts_with ("v2|");
			if ((!v4 && !v3 && text.size () > 256) || (!v2 && !text.starts_with ("v1|"))) return {};
			std::array<std::string_view, 17> fields {};
			auto tail = text;
			for (size_t i = 0; i < (v2 ? 17u : 10u); ++i)
			{
				auto & field = fields[i];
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
			profile.extended = v2;
			profile.id = fields[1];
			profile.name = fields[3];
			profile.kind = fields[4];
			profile.dedicated = fields[8] == "1";
			profile.start = fields[9] == "1";
			if (!number (fields[2], profile.revision) || profile.revision < 0 ||
				(profile.revision ? !ValidId (profile.id) : profile.id != "new") ||
				!number (fields[5], profile.port) || profile.port < 1024 ||
				!number (fields[6], profile.remote) || profile.name.size () > 64 ||
				profile.name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
					!= profile.name.npos) return {};
			const auto & type = profile.kind;
			const bool tcpClient = type == "client" || type == "ircclient";
			const bool tcpServer = type == "server" || type == "http" || (v2 && (type == "irc" || type == "httpbidirserver"));
			const bool proxy = v2 && (type == "socks" || type == "socksirc" || type == "httpproxy" || type == "connectclient");
			if (proxy != (profile.remote == 0)) return {};
			if (v2)
			{
				profile.tls = fields[16];
				auto & shape = profile.pool;
				if (!number (fields[10], profile.sessions) || !profile.sessions || profile.sessions > 1024 ||
					!number (fields[11], shape.inboundHops) || !number (fields[12], shape.outboundHops) ||
					!number (fields[13], shape.inboundQuantity) || !number (fields[14], shape.outboundQuantity) ||
					!shape.Valid () || !number (fields[15], profile.auxiliary)) return {};
				if (type == "streamrserver" || type == "httpbidirserver")
				{
					if (profile.auxiliary < 1024 || profile.auxiliary == profile.port) return {};
				}
				else if (profile.auxiliary) return {};
				if (profile.tls != "off" && !(tcpClient && profile.tls == "listener")
					&& !(tcpServer && profile.tls == "system")) return {};
				if ((type == "streamrserver" && profile.sessions > 10) ||
					(type == "streamrclient" && (profile.dedicated || profile.sessions != 1))) return {};
			}
			if (tcpClient || (v2 && type == "streamrclient"))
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
			else if (proxy) profile.route = Proxy {};
			else if ((!tcpServer && !(v2 && type == "streamrserver")) || !profile.dedicated)
				return {};
			if (profile.Encode () != text) return {};
			return profile;
		}
	};
}
#endif
