/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Single-operation client for the authenticated local TUI channel.
 */
#ifndef OPENI2PD_TUI_CONSOLE_REQUEST_H
#define OPENI2PD_TUI_CONSOLE_REQUEST_H

#include "TuiProtocol.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace i2p::tui::console
{
	/// Only this closed vocabulary may be passed on the command line.
	/// Do not accept credentials, paths, arbitrary IPC lines or shell syntax.
	class Operation
	{
	public:
		static std::optional<Operation> Parse (bool write, std::string_view input)
		{
			if (input.empty () || input.size () > 96
				|| input.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-:")
					!= input.npos)
				return { };
			std::array<std::string_view, 4> fields { };
			size_t count = 0;
			for (;;)
			{
				const auto end = input.find (':');
				if (count == fields.size () || end == 0 || input.empty ()) return { };
				fields[count++] = input.substr (0, end);
				if (end == input.npos) break;
				input.remove_prefix (end + 1);
			}
			const auto [name, first, second, third] = fields;
			std::string wire;
			if (!write && count == 1)
			{
				if (name == "status" || name == "info" || name == "peers" || name == "tunnels" || name == "stats"
					|| name == "diagnostics" || name == "isolation")
					wire = "STATE";
				else if (name == "config") wire = "CONFIG";
				else if (name == "netdb") wire = "NETDB";
				else if (name == "destinations") wire = "DESTINATIONS";
				else if (name == "services") wire = "SERVICES";
				else if (name == "torrents") wire = "TORRENT-TUNNELS";
			}
			else if (!write && name == "torrents" && (count == 2 || count == 4))
			{
				wire = "TORRENT-PAGE " + std::string (first) + " 0 list ";
				wire += count == 2 ? "0 16 0" : std::string (second) + " 16 " + std::string (third);
			}
			else if (write && count == 4 && (name == "torrent-start" || name == "torrent-stop"))
			{
				wire = "TORRENT-BATCH " + std::string (first) + " " + std::string (second)
					+ (name == "torrent-start" ? " start " : " stop ") + std::string (third);
			}
			else if (write && count == 1)
			{
				if (name == "log-reopen") wire = "ADMIN LOG-REOPEN";
				else if (name == "reload-http-accounts") wire = "ADMIN HTTP-ACCOUNTS-RELOAD";
				else if (name == "reload-sam-accounts") wire = "ADMIN SAM-ACCOUNTS-RELOAD";
				else if (name == "reload-blocklist") wire = "ADMIN BLOCKLIST-RELOAD";
			}
			else if (write && count == 2)
			{
				if ((name == "online" || name == "transit") && (first == "on" || first == "off"))
				{
					wire = name == "online" ? "ADMIN ONLINE " : "ADMIN TRANSIT ";
					wire += first == "on" ? "ON" : "OFF";
				}
				else if (name == "share") wire = "ADMIN SHARE " + std::string (first);
				else if (name == "bandwidth") wire = "ADMIN BANDWIDTH " + std::string (first);
				else if (name == "loglevel") wire = "ADMIN LOGLEVEL " + std::string (first);
				else if (name == "peertest") wire = "ADMIN PEERTEST " + std::string (first);
			}
			else if (write && name == "service" && count == 3 && (second == "on" || second == "off"))
				wire = "ADMIN SERVICE-SET " + std::string (first) + (second == "on" ? " ON" : " OFF");
			if (wire.empty ()) return { };

			// Share the daemon's exact range checks and grammar. ParseRequest
			// may return views, so keep the full frame alive until copied.
			const auto line = std::string (PROTOCOL_NAME) + "/" + std::to_string (PROTOCOL_VERSION) + " " + wire;
			const auto request = ParseRequest (line);
			if (!request) return { };
			Operation operation;
			operation.m_Write = write;
			operation.m_Name.assign (name);
			operation.m_Wire = std::move (wire);
			if (request->type == RequestType::TorrentPage || request->type == RequestType::TorrentBatch)
			{
				operation.m_Tunnel = std::to_string (request->tunnelIndex);
				operation.m_Revision = request->pageRevision;
				operation.m_Offset = request->pageOffset;
				if (request->type == RequestType::TorrentBatch)
				{
					if (request->selected.size () != 1) return { };
					operation.m_Id = request->selected.front ();
				}
			}
			return operation;
		}

		bool IsWrite () const noexcept { return m_Write; }
		const std::string & Name () const noexcept { return m_Name; }
		const std::string & Wire () const noexcept { return m_Wire; }
		const std::string & Tunnel () const noexcept { return m_Tunnel; }
		uint64_t Revision () const noexcept { return m_Revision; }
		uint32_t Offset () const noexcept { return m_Offset; }
		int Id () const noexcept { return m_Id; }

	private:
		Operation () = default;
		std::string m_Name, m_Wire, m_Tunnel;
		uint64_t m_Revision = 0;
		uint32_t m_Offset = 0;
		int m_Id = 0;
		bool m_Write = false;
	};
}

#endif
