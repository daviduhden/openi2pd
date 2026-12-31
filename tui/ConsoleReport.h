/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * A public projection of one framed response for i2pd-tui.
 */
#ifndef OPENI2PD_TUI_CONSOLE_REPORT_H
#define OPENI2PD_TUI_CONSOLE_REPORT_H

#include "TuiClient.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>

namespace i2p::tui::console
{
	enum class Status { Ok = 0, Unavailable = 1, Rejected = 2, Pending = 3, Unknown = 4 };

	inline std::string_view Token (Status status) noexcept
	{
		switch (status)
		{
		case Status::Ok: return "ok";
		case Status::Unavailable: return "unavailable";
		case Status::Rejected: return "rejected";
		case Status::Pending: return "pending";
		default: return "unknown";
		}
	}

	/// An omitted, unparseable or duplicate value never becomes a zero.
	/// Keep borrowed fields inside the synchronous decode. Only selected
	/// numeric fields and enumerated tokens can reach either renderer.
	class Report
	{
		using View = std::string_view;
		using Raw = std::map<View, View>;
		using Keys = std::initializer_list<View>;
		using Fields = std::map<std::string, std::string>;

	public:
		explicit Report (Status status): m_Status (status) { }
		Status Result () const noexcept { return m_Status; }
		const Fields & Values () const noexcept { return m_Fields; }

		static Report Read (const Operation & operation, View payload)
		{
			Raw raw;
			if (!Collect (raw, payload, operation.Name ())) return Report (Status::Unknown);
			Report report (Status::Ok);
			if (operation.IsWrite ()) return WriteReceipt (operation, payload, raw);
			if (raw.contains ("result") || raw.contains ("admin") || raw.contains ("command.unknown"))
				return Report (Status::Unknown);
			const auto & name = operation.Name ();
			if (operation.Wire () == "STATE")
			{
				if (Get (raw, "protocol") != std::to_string (PROTOCOL_VERSION) || !report.State (name, raw))
					return Report (Status::Unknown);
			}
			else if (name == "netdb")
			{
				if (!report.Numbers (raw, { "netdb.routers", "netdb.floodfills", "netdb.leasesets" })
					|| !report.Bits (raw, { "netdb.reseeding", "router.floodfill", "router.hidden" }))
					return Report (Status::Unknown);
			}
			else if (name == "destinations")
			{
				if (!report.Inventory (raw, "destinations.count", "destinations.total", "destinations.truncated",
						MAX_TUNNEL_RECORDS_PER_REQUEST))
					return Report (Status::Unknown);
			}
			else if (name == "services")
			{
				const auto services = ParseRuntimeServices (payload);
				if (services.empty () || !report.Numbers (raw, { "service.count", "tunnel.service.count" })
					|| !report.Bits (raw, { "service.truncated", "tunnel.service.truncated" }))
					return Report (Status::Unknown);
				for (const auto & service : services)
				{
					report.m_Fields.emplace (service.id + ".running", service.running ? "1" : "0");
					report.m_Fields.emplace (service.id + ".configured", service.configured ? "1" : "0");
				}
			}
			else if (name == "config")
			{
				if (!report.Configuration (raw)) return Report (Status::Unknown);
			}
			else if (name == "torrents" && operation.Tunnel ().empty ())
			{
				if (!report.Inventory (raw, "torrent.tunnels", "torrent.tunnels.total", "torrent.tunnels.truncated",
						MAX_TORRENT_RECORDS_PER_REQUEST))
					return Report (Status::Unknown);
				const auto count = Number (Get (raw, "torrent.tunnels"));
				for (uint64_t i = 0; i < *count; ++i)
				{
					const auto prefix = "torrent.tunnel." + std::to_string (i);
					if (Number (Get (raw, prefix + ".index")) != i || !Number (Get (raw, prefix + ".torrents")))
						return Report (Status::Unknown);
				}
			}
			else if (name == "torrents")
			{
				if (Get (raw, "torrent.tunnel.index") != operation.Tunnel ()) return Report (Status::Unknown);
				if (Get (raw, "page.stale") == "1") return Report (Status::Rejected);
				if (!report.TorrentPage (operation, raw)) return Report (Status::Unknown);
			}
			else return Report (Status::Unknown);
			return report;
		}

		/// All identifiers come from the closed request grammar or fixed
		/// field tables. No free text, escape sequences or raw errors here.
		std::string Json (const Operation & operation) const
		{
			std::string json = "{\"operation\":\"" + operation.Name () + "\",\"status\":\"";
			json += Token (m_Status);
			json += "\",\"fields\":{";
			bool first = true;
			for (const auto & [key, value] : m_Fields)
			{
				if (!first) json += ',';
				first = false;
				json += "\"" + key + "\":\"" + value + "\"";
			}
			json += "}}\n";
			return json;
		}

	private:
		static bool Collect (Raw & raw, View payload, View operation)
		{
			if (payload.empty () || payload.size () > MAX_RESPONSE_PAYLOAD
				|| payload.find_first_of ("\r\0", 0, 2) != View::npos)
				return false;
			// Count repeated private rows without copying their contents
			// into a report. A scalar count cannot substitute for rows.
			size_t services = 0, tunnels = 0, destinations = 0;
			while (!payload.empty ())
			{
				const auto end = payload.find ('\n');
				if (end == View::npos) return false;
				const auto line = payload.substr (0, end);
				payload.remove_prefix (end + 1);
				const auto sep = line.find ('=');
				const auto key = line.substr (0, sep);
				if (sep == View::npos || !ValidFieldName (key)) return false;
				// SERVICES repeats private profile rows. SERVICE-SET echoes
				// one closed service ID, which must remain a unique scalar.
				if (key == "service" && operation != "service")
				{
					if (operation != "services" || ++services > MAX_SERVICE_RECORDS_PER_REQUEST) return false;
					continue;
				}
				if (key == "tunnel.service")
				{
					if (operation != "services" || ++tunnels > MAX_SERVICE_RECORDS_PER_REQUEST) return false;
					continue;
				}
				if (key == "runtime.service" && operation == "services") continue;
				if (key == "destination")
				{
					if (operation != "destinations" || ++destinations > MAX_TUNNEL_RECORDS_PER_REQUEST) return false;
					continue;
				}
				if (raw.size () >= 1024 || !raw.emplace (key, line.substr (sep + 1)).second) return false;
			}
			if (operation == "services")
				return Number (Get (raw, "service.count")) == services
					&& Number (Get (raw, "tunnel.service.count")) == tunnels;
			if (operation == "destinations") return Number (Get (raw, "destinations.count")) == destinations;
			return true;
		}

		static View Get (const Raw & raw, View name)
		{
			const auto item = raw.find (name);
			return item == raw.end () ? View { } : item->second;
		}

		static std::optional<uint64_t> Number (View value)
		{
			if (value.size () > 20 || (value.size () > 1 && value.front () == '0')) return { };
			const auto parsed = detail::ParseUnsigned (value);
			if (!parsed) return { };
			return *parsed;
		}

		bool Numbers (const Raw & raw, Keys keys)
		{
			for (auto key : keys)
			{
				const auto value = Get (raw, key);
				if (!Number (value)) return false;
				m_Fields.emplace (key, value);
			}
			return true;
		}

		bool Choice (const Raw & raw, View key, Keys tokens)
		{
			const auto value = Get (raw, key);
			if (std::ranges::find (tokens, value) == tokens.end ()) return false;
			m_Fields.emplace (key, value);
			return true;
		}

		bool Bits (const Raw & raw, Keys keys)
		{
			for (const auto key : keys)
				if (!Choice (raw, key, { "0", "1" })) return false;
			return true;
		}

		bool Inventory (const Raw & raw, View countKey, View totalKey, View truncatedKey, size_t limit)
		{
			const auto count = Number (Get (raw, countKey));
			const auto total = Number (Get (raw, totalKey));
			return count && total && *count == std::min<uint64_t> (*total, limit)
				&& Get (raw, truncatedKey) == (*total > *count ? "1" : "0")
				&& Numbers (raw, { countKey, totalKey, truncatedKey });
		}

		bool State (View name, const Raw & raw)
		{
			if (name == "status")
			{
				if (!Numbers (raw, { "router.uptime", "connections.count" })
					|| !Bits (raw, { "transport.online", "network.v4", "network.v6", "router.accepts_tunnels" }))
					return false;
				for (const auto key : { "network.status4", "network.status6" })
					if (!Choice (raw, key, { "OK", "Firewalled", "Unknown", "Proxy", "Mesh", "Stan" })) return false;
				return true;
			}
			if (name == "info")
			{
				for (const auto key : { "router.version", "router.i2p_version" })
				{
					const auto value = Get (raw, key);
					if (value.empty () || value.size () > 32 || value.find_first_not_of ("0123456789.") != View::npos
						|| value.starts_with ('.') || value.ends_with ('.') || value.find ("..") != View::npos)
						return false;
					m_Fields.emplace (key, value);
				}
				return Numbers (raw, { "protocol", "router.netid", "router.bandwidth_limit" })
					&& Bits (raw, { "router.floodfill", "transport.ntcp2", "transport.ssu2" });
			}
			if (name == "peers")
				return Numbers (raw, { "peers.count", "connections.count", "netdb.routers", "netdb.floodfills" });
			if (name == "tunnels")
				return Numbers (raw, { "tunnels.inbound", "tunnels.outbound", "tunnels.transit", "tunnels.success",
					"tunnels.queue", "tunnels.build_queue" });
			if (name == "stats")
				return Numbers (raw, { "traffic.received", "traffic.sent", "traffic.transit", "bandwidth.in",
					"bandwidth.out", "bandwidth.transit", "bandwidth.in15", "bandwidth.out15" });
			if (name == "isolation")
			{
				if (!Choice (raw, "router.signer", { "0", "1", "2" })
					|| !Numbers (raw, { "router.signer.rejects", "log.worker.confirmed", "log.worker.unknown" })
					|| !Bits (raw, { "router.signer.ssu2", "storage.fixed.writer", "storage.artifact.writer" })
					|| (raw.contains ("storage.fixed.delegated") && !Bits (raw, { "storage.fixed.delegated" })))
					return false;
				// security.* is optional for compatibility with older daemons.
				// When present, validate the closed platform/isolation
				// vocabulary and every core/worker bit before display.
				if (!raw.contains ("security.platform")) return true;
				return Choice (raw, "security.platform",
						   { "Linux", "OpenBSD", "FreeBSD", "NetBSD", "Windows", "ReactOS", "Android", "macOS",
							   "FreeDOS", "Unknown" })
					&& Choice (raw, "security.isolation", { "partial", "monolithic" })
					&& Bits (raw, { "security.core.network", "security.core.persistent_write", "security.worker.log",
						"security.worker.artifacts", "security.worker.router_storage", "security.worker.signer",
						"security.worker.reseed", "security.worker.network_udp", "security.worker.network_tcp" });
			}
			if (name == "diagnostics")
			{
				for (const auto key : { "network.error4", "network.error6" })
					if (!Choice (raw, key, { "none", "clock-skew", "offline", "symmetric-nat", "full-cone-nat",
							"no-descriptors", "unknown" }))
						return false;
				return Numbers (raw, { "log.level", "log.dropped", "log.local.dropped", "log.worker.dropped",
					"admin.queue.pending", "admin.queue.capacity" })
					&& Bits (raw, { "admin.queue.running", "admin.queue.busy", "network.testing4", "network.testing6" });
			}
			return false;
		}

		bool Configuration (const Raw & raw)
		{
			const auto count = Number (Get (raw, "config.count"));
			if (Get (raw, "config.schema") != "1" || Get (raw, "config.readonly") != "1" || !count
				|| *count > MAX_CONFIG_RECORDS_PER_REQUEST)
				return false;
			std::set<View> names;
			for (uint64_t i = 0; i < *count; ++i)
			{
				const auto prefix = "config.option." + std::to_string (i);
				const auto name = Get (raw, prefix + ".name");
				if (name.empty () || !names.insert (name).second || Get (raw, prefix + ".type").empty ()
					|| !raw.contains (prefix + ".value")) return false;
				const auto * option = FindConfigOption (name);
				if (!option || (option->kind != ConfigValueKind::Bool && name != "share" && name != "netid"))
					continue;
				const auto value = Get (raw, prefix + ".value");
				std::string canonical;
				if (Get (raw, prefix + ".type") != ConfigTypeName (option->kind)
					|| !ParseConfigValue (*option, value, canonical) || canonical != value
					|| !m_Fields.emplace (option->name, canonical).second)
					return false;
			}
			return !m_Fields.empty ();
		}

		bool TorrentPage (const Operation & operation, const Raw & raw)
		{
			const auto count = Number (Get (raw, "page.count"));
			const auto total = Number (Get (raw, "page.total"));
			const auto revision = Number (Get (raw, "page.revision"));
			const uint64_t offset = operation.Offset ();
			if (!count || *count > 16 || !total || *total < offset || *count > *total - offset
				|| (*total && !*count) || !revision || !*revision
				|| (operation.Revision () && operation.Revision () != *revision)
				|| Get (raw, "page.stale") != "0" || Number (Get (raw, "torrent.count")) != count
				|| Number (Get (raw, "page.offset")) != offset
				|| Number (Get (raw, "page.next")) != (offset + *count < *total ? offset + *count : 0))
				return false;
			if (!Numbers (raw, { "torrent.tunnel.index", "page.count", "page.total", "page.offset", "page.revision",
					"page.next" }))
				return false;
			std::set<uint64_t> ids;
			for (uint64_t i = 0; i < *count; ++i)
			{
				const auto prefix = "torrent." + std::to_string (i) + ".";
				const auto id = Number (Get (raw, prefix + "id"));
				if (!id || !*id || *id > 2147483647 || !ids.emplace (*id).second
					|| Number (Get (raw, prefix + "index")) != offset + i
					|| !Numbers (raw, { prefix + "id", prefix + "total", prefix + "have", prefix + "wanted" })
					|| !Choice (raw, prefix + "status", { "stopped", "queued-verify", "verifying", "queued",
						"downloading", "queued-seed", "seeding", "unknown" }))
					return false;
			}
			return true;
		}

		static Report WriteReceipt (const Operation & operation, View payload, const Raw & raw)
		{
			const auto disposition = ClientDisposition (payload, operation.Tunnel (),
				operation.Tunnel ().empty () ? View (operation.Wire ()) : View { });
			if (disposition == CommandDisposition::Unknown) return Report (Status::Unknown);
			if (disposition == CommandDisposition::Accepted) return Report (Status::Pending);
			if (disposition == CommandDisposition::Error) return Report (Status::Rejected);
			Report report (Status::Ok);
			if (operation.Tunnel ().empty ())
			{
				const auto & name = operation.Name ();
				if (name == "online" || name == "transit" || name == "service")
				{
					const auto key = name == "service" ? "running" : name;
					report.m_Fields.emplace (key, Get (raw, key));
				}
				return report;
			}
			// A batch frame can be successful even if its only item was
			// refused. Correlate that item before reporting any outcome.
			const auto revision = Number (Get (raw, "batch.revision"));
			if (!revision || raw.contains ("page.stale")) return Report (Status::Unknown);
			std::optional<View> failures;
			if (raw.contains ("batch.failed")) failures = Get (raw, "batch.failed");
			const auto results = BatchReceipt (Get (raw, "batch.outcomes"), *revision,
				operation.Revision (), { operation.Id () }, failures);
			if (results.size () != 1) return Report (Status::Unknown);
			const auto & value = results.front ().second;
			const bool failed = value != "accepted" && value != "unchanged";
			if (value == "unknown") report.m_Status = Status::Unknown;
			else if (failed) report.m_Status = Status::Rejected;
			else if (value == "accepted") report.m_Status = Status::Pending;
			report.m_Fields.emplace ("outcome", value);
			report.m_Fields.emplace ("id", std::to_string (operation.Id ()));
			return report;
		}

		Status m_Status;
		Fields m_Fields;

	};
}

#endif
