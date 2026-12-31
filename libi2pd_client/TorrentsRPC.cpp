/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsRPC.
 *
 * Implements a Transmission-style JSON-RPC endpoint restricted to
 * loopback HTTP, with optional Basic authentication, strict POST and
 * application/json checks, and bounded bodies, fields and torrent IDs.
 * Authenticated JSON requests execute on the torrent service thread.
 * The listener keeps its own deadlines and never waits for the engine.
 *
 */

#ifndef NO_TORRENTS

#include <cstring>
#include <algorithm>
#include <boost/json.hpp>

#include <boost/algorithm/hex.hpp>
#include <vector>
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <map>
#include "Base.h"
#include "Log.h"
#include "HTTP.h"
#include "Timestamp.h"
#include "Torrents.h"
#include "TorrentsControl.h"
#include "TorrentsTunnel.h"
#include "TorrentsRPC.h"
#include "version.h"

namespace i2p
{
namespace torrents
{
	std::string RPCUtf8Path (const std::filesystem::path & path)
	{
		// The Windows narrow encoding need not be UTF-8; paths in JSON must
		// be valid UTF-8 just like config-dir.
		const auto utf8 = path.u8string ();
		return std::string (reinterpret_cast<const char *> (utf8.data ()), utf8.size ());
	}

	struct TorrentsRPCDispatch
	{
		// Stop revokes this borrowed executor under the same lock used
		// to post replies. Pending tickets can outlive the listener.
		std::mutex mutex;
		boost::asio::io_context * replies = nullptr;
		uint64_t generation = 0;
		std::atomic_size_t pending = 0;
	};

	struct TorrentsRPCWork
	{
		explicit TorrentsRPCWork (std::shared_ptr<TorrentsRPCDispatch> gate)
			: dispatch (std::move (gate))
		{
			dispatch->pending.fetch_add (1);
		}
		~TorrentsRPCWork () { dispatch->pending.fetch_sub (1); }
		const std::shared_ptr<TorrentsRPCDispatch> dispatch;
		std::chrono::steady_clock::time_point deadline;
		uint64_t generation = 0;
		bool canceled = false; // Protected by dispatch->mutex.
		bool admitted = false; // Protected by dispatch->mutex.
	};

	// The callback authority is independent of the public facade. A stopped
	// generation is drained before this state can admit another session.
	// `running` gates publication of new sessions; `dispatch` carries the
	// reply executor and generation used to fence queued engine work,
	// while `routes` maps both accepted path spellings to a weakly held
	// tunnel and its optional Basic credential.
	struct TorrentsRPCState
	{
		struct Route
		{
			std::weak_ptr<TorrentsTunnel> tunnel;
			std::string credential;
		};
		explicit TorrentsRPCState (boost::asio::io_context & service, const boost::asio::ip::tcp::endpoint & endpoint)
			: acceptor (service, endpoint)
			, endpoint (acceptor.local_endpoint ())
		{
		}
		boost::asio::ip::tcp::acceptor acceptor;
		const boost::asio::ip::tcp::endpoint endpoint;
		std::mutex mutex;
		bool running = false;
		uint64_t nextId = 0;
		std::map<uint64_t, std::shared_ptr<TorrentsRPCSession>> sessions;
		std::map<std::string, Route, std::less<>> routes;
		std::shared_ptr<TorrentsRPCDispatch> dispatch = std::make_shared<TorrentsRPCDispatch> ();
	};

	namespace
	{
		// The HTTP body cap covers base64 expansion and request fields;
		// decoded metainfo shares the single MAX_TORRENT_METADATA_SIZE
		// ceiling with control/startup import, peer metadata and isolated
		// persistence.
		constexpr size_t MAX_RPC_BODY_SIZE = 32 * 1024 * 1024; // 32 MiB
		constexpr size_t MAX_RPC_METADATA_SIZE = MAX_TORRENT_METADATA_SIZE;
		constexpr size_t MAX_RPC_MAGNET_LENGTH = 2048;
		constexpr size_t MAX_RPC_TRACKERS_PER_REQUEST = 32;
		constexpr size_t MAX_RPC_FIELDS_PER_REQUEST = 64;
		constexpr size_t MAX_RPC_CREDENTIAL_LENGTH = 256;
		// One request must not be able to enqueue an unbounded number of
		// torrent lookups/commands or repeat the same id thousands of times.
		constexpr size_t MAX_RPC_TORRENT_IDS = 1024;

		std::string RPCUtf8GenericPath (const std::filesystem::path & path)
		{
			const auto utf8 = path.generic_u8string ();
			return std::string (reinterpret_cast<const char *> (utf8.data ()), utf8.size ());
		}

		// Derive the Transmission-visible relative file name from the
		// validated metainfo layout stored by Torrent. Never consult the
		// mutable full path: status RPCs must not probe the filesystem,
		// follow symlinks or throw on missing or raced leaves.
		bool RPCFileRelativeName (const Torrent & torrent, const TorrentFile & file, std::string & name)
		{
			std::filesystem::path relative = file.GetMetainfoPath ();
			if (!torrent.IsSingleFile ())
			{
				const auto rootName = TorrentPathFromUtf8 (torrent.GetName ());
				if (!IsSafeRelativePath (rootName)) return false;
				relative = rootName / relative;
			}
			if (!IsSafeRelativePath (relative)) return false;
			name = RPCUtf8GenericPath (relative);
			return !name.empty ();
		}

		bool IsValidCredential (std::string_view credential)
		{
			return !credential.empty () && credential.size () <= MAX_RPC_CREDENTIAL_LENGTH
				&& credential.find ('\0') == std::string_view::npos && credential.find ('\r') == std::string_view::npos
				&& credential.find ('\n') == std::string_view::npos;
		}

		boost::json::value MetainfoTextValue (std::string_view text, size_t maxBytes)
		{
			// Imported bencode strings may contain arbitrary bytes. Keep
			// those bytes in metainfo, but never emit invalid UTF-8 JSON.
			return boost::json::value (IsValidTorrentMetaText (text, maxBytes) ? std::string (text) : std::string { });
		}

		bool SecureEquals (std::string_view a, std::string_view b)
		{
			if (a.size () != b.size ()) return false;
			unsigned char difference = 0;
			for (size_t i = 0; i < a.size (); i++) difference |= (unsigned char)a[i] ^ (unsigned char)b[i];
			return difference == 0;
		}

		boost::asio::ip::tcp::endpoint MakeLoopbackEndpoint (std::string_view address, uint16_t port)
		{
			boost::system::error_code ec;
			auto bindAddress = boost::asio::ip::make_address (std::string (address), ec);
			if (ec || !bindAddress.is_loopback ())
				throw std::invalid_argument ("Torrents RPC address must be a loopback address (127.0.0.1 or ::1)");
			return { bindAddress, port };
		}

		// One RPC service round-trip is bounded by the same interval as the
		// control plane. A stalled or stopped tunnel service must never pin
		// an RPC I/O thread indefinitely.
		constexpr std::chrono::milliseconds RPC_SERVICE_TIMEOUT = CONTROL_DEFAULT_TIMEOUT;
		constexpr std::string_view RPC_SERVICE_FAILURE_ERROR = "Internal error";

		struct DHTStatistics
		{
			size_t numNodes = 0;
			size_t numBuckets = 0;
			size_t numTorrents = 0;
			size_t numHeardFrom = 0;
			size_t numFailedPeers = 0;
		};

		struct SessionStatistics
		{
			size_t torrentCount = 0;
			size_t downloaded = 0;
			size_t uploaded = 0;
			uint64_t downloadRate = 0;
			uint64_t uploadRate = 0;
			int stopped = 0;
		};

		struct TorrentSummary
		{
			std::string name;
			std::string hexHash;
		};

		struct ServiceTaskVoid
		{
		};

		// Unsupported torrent-set keys are rejected before any tracker or
		// other session state changes. Known keys return a fixed category
		// message without reflecting arbitrary request text into the reply.
		// These operations stay rejected because no atomic RPC-safe setter
		// exists in the current engine surface:
		// - File priorities need the admin-settings load gate, payload
		//   capacity scheduling and persisted local-state write owned by the
		//   native control path; calling Torrent::SetFilePriorities directly
		//   from RPC would bypass all three and could lose the edit.
		// - Sequential download has no public Torrent setter; m_InOrder is
		//   changed only through the revision-checked control command.
		// - Per-torrent transfer and peer limits have no per-torrent setter;
		//   limits are tunnel-wide with revisioned, asynchronous persistence.
		// - Relocation has no storage API; a tunnel fixes each torrent root.
		// - Per-torrent tracker edits use the private asynchronous metainfo
		//   rewrite path rather than a synchronous batch operation.
		std::string_view TorrentSetUnsupportedFieldError (std::string_view field)
		{
			if (field == "files-wanted" || field == "files-unwanted" || field == "priority-low"
				|| field == "priority-normal" || field == "priority-high")
				return "File priority changes are not supported by the torrents RPC";
			if (field == "labels")
				return "Torrent labels are not supported";
			if (field == "peer-limit")
				return "Per-torrent peer limits are not supported";
			if (field == "queuePosition")
				return "Torrent queues are not supported";
			if (field == "seedRatioLimit" || field == "seedRatioMode" || field == "seedRatioLimited")
				return "Seed ratio limits are not supported";
			if (field == "seedIdleLimit" || field == "seedIdleMode")
				return "Seed idle limits are not supported";
			if (field == "downloadDir")
				return "Torrent relocation is not supported";
			if (field == "bandwidthPriority" || field == "downloadLimit" || field == "downloadLimited"
				|| field == "uploadLimit" || field == "uploadLimited" || field == "honorsSessionLimits")
				return "Per-torrent transfer limits are not supported";
			if (field == "trackerRemove" || field == "trackerReplace" || field == "trackerList")
				return "Per-torrent tracker edits are not supported";
			if (field == "sequentialDownload")
				return "Sequential download is not supported";
			return "Unsupported torrent-set field";
		}

		// JSON dispatch is already on the torrent service thread.
		template <typename F> auto RunEngineOperation (F && operation)
		{
			using OperationResult = std::invoke_result_t<F &>;
			using Result = std::conditional_t<std::is_void_v<OperationResult>, ServiceTaskVoid, OperationResult>;
			struct Outcome
			{
				bool success = false;
				Result value { };
			};

			Outcome outcome;
			try
			{
				if constexpr (std::is_void_v<OperationResult>)
					operation ();
				else
					outcome.value = operation ();
				outcome.success = true;
			}
			catch (...)
			{
				LogPrint (eLogWarning, "TorrentsRPC: Torrent service task failed");
			}
			return outcome;
		}

	}

	class JSONRPCHandler
	{
	public:
		JSONRPCHandler (std::shared_ptr<TorrentsTunnel> tunnel)
			: m_Tunnel (tunnel) { };

		std::string HandleRequest (std::string_view request);

	private:
		std::string SuccessResponse (int64_t tag, boost::json::object && arguments);
		std::string ErrorResponse (int64_t tag, std::string_view message);
		static int64_t GetTag (boost::json::object & jsonRequest);
		static bool GetTorrentIds (boost::json::object & arguments, std::vector<int> & torrentIds);
		boost::json::value GetFieldValue (std::string_view field, std::shared_ptr<Torrent> torrent) const;
		boost::json::object GetTorrentObject (
			std::shared_ptr<Torrent> torrent, int id, const boost::json::array & fields) const;
		boost::json::array GetTorrentTableRow (
			std::shared_ptr<Torrent> torrent, int id, const boost::json::array & fields) const;
		static boost::json::array GetPeers (std::shared_ptr<Torrent> torrent);
		boost::json::array GetTrackers (std::shared_ptr<Torrent> torrent) const;
		boost::json::array GetTrackerStats (std::shared_ptr<Torrent> torrent) const;
		boost::json::array GetFiles (std::shared_ptr<Torrent> torrent) const;
		static boost::json::array GetFileStats (std::shared_ptr<Torrent> torrent);
		static std::string RecognizeClientByPeerID (const PeerConnection::PeerID & peerID);

		std::string HandleTorrentAdd (boost::json::object && jsonRequest);
		std::string HandleTorrentRemove (boost::json::object && jsonRequest);
		std::string HandleTorrentGet (boost::json::object && jsonRequest);
		std::string HandleTorrentStop (boost::json::object && jsonRequest);
		std::string HandleTorrentStart (boost::json::object && jsonRequest);
		std::string HandleSessionGet (boost::json::object && jsonRequest); // for transmission-rpc library
		std::string HandleSessionStats (boost::json::object && jsonRequest);
		std::string HandleTorrentSet (boost::json::object && jsonRequest);
		std::string HandleTorrentReannounce (boost::json::object && jsonRequest);
		std::string HandleDHTStats (boost::json::object && jsonRequest);

	private:
		std::shared_ptr<TorrentsTunnel> m_Tunnel;
	};

	std::string JSONRPCHandler::SuccessResponse (int64_t tag, boost::json::object && arguments)
	{
		boost::json::object response;
		response["result"] = "success";
		response["arguments"] = arguments;
		if (tag) response["tag"] = tag;
		return boost::json::serialize (response);
	}

	std::string JSONRPCHandler::ErrorResponse (int64_t tag, std::string_view message)
	{
		boost::json::object response, arguments;
		if (tag) response["tag"] = tag;
		response["arguments"] = arguments;
		response["result"] = message;
		return boost::json::serialize (response);
	}

	int64_t JSONRPCHandler::GetTag (boost::json::object & jsonRequest)
	{
		if (jsonRequest.contains ("tag"))
		{
			const auto & tag = jsonRequest.at ("tag");
			if (tag.is_int64 ()) return tag.as_int64 ();
		}
		return 0;
	}

	bool JSONRPCHandler::GetTorrentIds (boost::json::object & arguments, std::vector<int> & torrentIds)
	{
		if (!arguments.contains ("ids")) return true;
		const auto & ids = arguments.at ("ids");
		std::unordered_set<int> seen;
		auto addId = [&torrentIds, &seen] (const boost::json::value & value) -> bool
		{
			if (!value.is_int64 ()) return false;
			auto id = value.as_int64 ();
			if (id <= 0 || id > std::numeric_limits<int>::max ()) return false;
			if (seen.insert ((int)id).second)
			{
				if (torrentIds.size () >= MAX_RPC_TORRENT_IDS) return false;
				torrentIds.push_back ((int)id);
			}
			return true;
		};
		if (ids.is_array ())
		{
			if (ids.as_array ().size () > MAX_RPC_TORRENT_IDS) return false;
			for (const auto & it : ids.as_array ())
				if (!addId (it)) return false;
		}
		else if (!addId (ids))
			return false;
		return true;
	}

	std::string JSONRPCHandler::HandleRequest (std::string_view request)
	{
		const static std::map<std::string_view, std::string (JSONRPCHandler::*) (boost::json::object && jsonRequest)>
			methods = { { "torrent-add", &JSONRPCHandler::HandleTorrentAdd },
				{ "torrent-remove", &JSONRPCHandler::HandleTorrentRemove },
				{ "torrent-get", &JSONRPCHandler::HandleTorrentGet },
				{ "torrent-stop", &JSONRPCHandler::HandleTorrentStop },
				{ "torrent-start", &JSONRPCHandler::HandleTorrentStart },
				{ "session-get", &JSONRPCHandler::HandleSessionGet },
				{ "session-stats", &JSONRPCHandler::HandleSessionStats },
				{ "torrent-set", &JSONRPCHandler::HandleTorrentSet },
				{ "torrent-reannounce", &JSONRPCHandler::HandleTorrentReannounce },
				{ "dht-stats", &JSONRPCHandler::HandleDHTStats } };

		try
		{
			boost::json::parse_options options;
			options.max_depth = 32;
			auto parsed = boost::json::parse (request, { }, options);
			if (!parsed.is_object ()) return ErrorResponse (0, "Invalid Request");
			auto & jsonRequest = parsed.as_object ();
			if (!jsonRequest.contains ("method") || !jsonRequest.at ("method").is_string ())
			{
				LogPrint (eLogInfo, "TorrentsRPC: Missing or invalid method");
				return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			}
			const std::string method (jsonRequest.at ("method").as_string ());
			auto it = methods.find (method);
			if (it == methods.end ())
			{
				LogPrint (eLogInfo, "TorrentsRPC: Method not found");
				return ErrorResponse (GetTag (jsonRequest), "Method not found");
			}
			if (jsonRequest.contains ("arguments"))
			{
				if (!jsonRequest.at ("arguments").is_object ())
					return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			}
			else
				jsonRequest["arguments"] = boost::json::object { };
			return (this->*(it->second)) (std::move (jsonRequest));
		}
		catch (const std::exception &)
		{
			LogPrint (eLogInfo, "TorrentsRPC: Request parsing or dispatch failed");
			return ErrorResponse (0, "Parse error");
		}
	}

	std::string JSONRPCHandler::HandleSessionGet (boost::json::object && jsonRequest)
	{
		boost::json::object units;
		units["memory-bytes"] = 1024;
		units["memory-units"] = boost::json::array { "KiB", "MiB", "GiB", "TiB" };
		units["size-bytes"] = 1000;
		units["size-units"] = boost::json::array { "kB", "MB", "GB", "TB" };
		units["speed-bytes"] = 1000;
		units["speed-units"] = boost::json::array { "kB/s", "MB/s", "GB/s", "TB/s" };

		boost::json::object response;
		response["alt-speed-down"] = 50;
		response["alt-speed-enabled"] = false;
		response["alt-speed-time-begin"] = 540;
		response["alt-speed-time-day"] = 127;
		response["alt-speed-time-enabled"] = false;
		response["alt-speed-time-end"] = 1020;
		response["alt-speed-up"] = 50;
		response["anti-brute-force-enabled"] = false;
		response["anti-brute-force-threshold"] = 100;
		response["blocklist-enabled"] = false;
		response["blocklist-size"] = 0;
		response["blocklist-url"] = "";
		response["cache-size-mb"] = 4;
		response["config-dir"] = i2p::fs::GetUTF8DataDir ();
		response["default-trackers"] = "";

		response["dht-enabled"] = m_Tunnel->SupportsDHT ();
		response["download-dir"] = RPCUtf8Path (m_Tunnel->GetTorrentsDir ());
		// Keep the signed integer field for legacy clients. Capacity is
		// unknown for providers with no filesystem-space operation.
		response["download-dir-free-space"] = -1;
		response["download-queue-enabled"] = false;
		response["download-queue-size"] = 0;
		response["encryption"] = "required";
		response["idle-seeding-limit"] = 30;
		response["idle-seeding-limit-enabled"] = false;
		response["incomplete-dir"] = RPCUtf8Path (m_Tunnel->GetTorrentsDir ());
		response["incomplete-dir-enabled"] = false;
		response["lpd-enabled"] = false;
		response["peer-limit-global"] = MAX_TOTAL_PEERS;
		response["peer-limit-per-torrent"] = m_Tunnel->PeerCeiling ();
		response["peer-port"] = TORRENT_PORT;
		response["peer-port-random-on-start"] = false;
		response["pex-enabled"] = true;
		response["port-forwarding-enabled"] = false;
		response["queue-stalled-enabled"] = false;
		response["queue-stalled-minutes"] = 30;
		response["rename-partial-files"] = true;
		response["rpc-version"] = 17;
		response["rpc-version-minimum"] = 14;
		response["rpc-version-semver"] = "5.3.0";
		response["script-torrent-added-enabled"] = false;
		response["script-torrent-added-filename"] = "";
		response["script-torrent-done-enabled"] = false;
		response["script-torrent-done-filename"] = "";
		response["script-torrent-done-seeding-enabled"] = false;
		response["script-torrent-done-seeding-filename"] = "";
		// Seed-queue controls are not implemented; report the disabled defaults.
		response["seed-queue-enabled"] = false;
		response["seed-queue-size"] = 10;
		response["seedRatioLimit"] = 2;
		response["seedRatioLimited"] = false;
		response["speed-limit-down"] = 100;
		response["speed-limit-down-enabled"] = false;
		response["speed-limit-up"] = 100;
		response["speed-limit-up-enabled"] = false;
		response["start-added-torrents"] = true;
		response["tcp-enabled"] = true;
		response["trash-original-torrent-files"] = false;
		response["units"] = units;
		response["utp-enabled"] = true;
		response["version"] = I2PD_VERSION;
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleTorrentAdd (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		bool hasMetainfo = arguments.contains ("metainfo"), hasFilename = arguments.contains ("filename");
		if (hasMetainfo == hasFilename) // exactly one source is required
			return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
		std::shared_ptr<Torrent> torrent;
		int id = 0;
		bool duplicate = false;
		if (hasMetainfo)
		{
			const auto & metainfo = arguments.at ("metainfo");
			if (!metainfo.is_string ()) return ErrorResponse (GetTag (jsonRequest), "invalid or corrupt torrent file");
			const auto & b64string = metainfo.as_string ();
			std::string_view b64torrent (b64string.data (), b64string.size ());
			if (b64torrent.empty () || b64torrent.size () % 4) // base64 must be non-empty and multiple of 4
				return ErrorResponse (GetTag (jsonRequest), "invalid or corrupt torrent file");
			auto decodedSize = boost::beast::detail::base64::decoded_size (b64torrent.size ());
			if (!decodedSize || decodedSize > MAX_RPC_METADATA_SIZE)
				return ErrorResponse (GetTag (jsonRequest), "invalid or corrupt torrent file");
			std::string torrentFileContent (decodedSize, '\0');
			auto [written, consumed] = boost::beast::detail::base64::decode (
				torrentFileContent.data (), b64torrent.data (), b64torrent.size ());
			if (!written || consumed != b64torrent.size () || written > MAX_RPC_METADATA_SIZE)
				return ErrorResponse (GetTag (jsonRequest), "invalid or corrupt torrent file");
			torrentFileContent.resize (written);
			std::tie (torrent, id) = m_Tunnel->AddTorrent (torrentFileContent, nullptr, &duplicate);
		}
		else
		{
			const auto & filename = arguments.at ("filename");
			if (!filename.is_string ()) return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			const auto & magnetString = filename.as_string ();
			std::string_view magnet (magnetString.data (), magnetString.size ());
			if (magnet.empty () || magnet.size () > MAX_RPC_MAGNET_LENGTH)
				return ErrorResponse (GetTag (jsonRequest), "Invalid magnet link");
			std::tie (torrent, id) = m_Tunnel->AddMagnet (magnet, &duplicate);
		}

		if (torrent)
		{
			boost::json::object response, torrentInfo;
			// Name and hash are owned by the service thread and a magnet can
			// receive its metadata concurrently, so copy them there.
			auto summary = RunEngineOperation (
				[torrent] ()
				{
					TorrentSummary s;
					s.name = std::string (torrent->GetName ());
					boost::algorithm::hex (torrent->GetInfoHash ().begin (), torrent->GetInfoHash ().end (),
						std::back_inserter (s.hexHash));
					return s;
				});
			if (!summary.success) return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);
			torrentInfo["id"] = id;
			torrentInfo["hashString"] = std::move (summary.value.hexHash);
			torrentInfo["name"] = std::move (summary.value.name);
			if (!duplicate)
			{
				response["torrent-added"] = torrentInfo;
				LogPrint (eLogDebug, "TorrentsRPC: Torrent added");
			}
			else
			{
				response["torrent-duplicate"] = torrentInfo;
				LogPrint (eLogWarning, "TorrentsRPC: Duplicate torrent request");
			}
			return SuccessResponse (GetTag (jsonRequest), std::move (response));
		}
		else
			return ErrorResponse (GetTag (jsonRequest), "invalid or corrupt torrent file");
	}

	std::string JSONRPCHandler::HandleTorrentRemove (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		bool deleteFiles = false;
		if (arguments.contains ("delete-local-data"))
		{
			if (!arguments.at ("delete-local-data").is_bool ())
				return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			deleteFiles = arguments.at ("delete-local-data").as_bool ();
		}
		std::vector<int> torrentIds;
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		// The engine already admitted this request on the service thread.
		// Acquire all selected grants together before revoking any ID.
		const auto outcome = RunEngineOperation (
			[&] { return m_Tunnel->RemoveTorrentsFromRpc (torrentIds, !arguments.contains ("ids"), deleteFiles); });
		if (!outcome.success || !outcome.value)
			return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);
		boost::json::object response; // always empty
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleTorrentReannounce (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		std::vector<int> torrentIds;
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		if (arguments.contains ("ids"))
		{
			for (auto id : torrentIds) m_Tunnel->ReannounceTorrent (id);
		}
		else
			m_Tunnel->ReannounceAllTorrents ();
		boost::json::object response; // always empty
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleTorrentGet (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		std::vector<int> torrentIds;
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		if (!arguments.contains ("ids")) torrentIds = m_Tunnel->GetTorrentIDs ();
		if (!arguments.contains ("fields") || !arguments.at ("fields").is_array ())
			return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
		const auto & fields = arguments.at ("fields").as_array ();
		if (fields.size () > MAX_RPC_FIELDS_PER_REQUEST) return ErrorResponse (GetTag (jsonRequest), "Too many fields");
		for (const auto & field : fields)
			if (!field.is_string ()) return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
		bool isTable = false;
		if (arguments.contains ("format"))
		{
			if (!arguments.at ("format").is_string ()) return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			isTable = arguments.at ("format").as_string () == "table";
		}

		boost::json::object response;
		boost::json::array torrents;
		if (isTable)
		{
			// The header has one stable column per requested field even
			// when a value is unavailable for the first torrent.
			boost::json::array header;
			header.push_back ("id");
			for (const auto & field : fields) header.push_back (field);
			torrents.push_back (std::move (header));
		}
		for (auto id : torrentIds)
		{
			auto torrent = m_Tunnel->FindTorrentByID (id);
			if (torrent)
			{
				if (isTable)
				{
					auto outcome = RunEngineOperation ([handler = *this, torrent, id, fields] ()
						{ return handler.GetTorrentTableRow (torrent, id, fields); });
					if (!outcome.success) return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);
					torrents.push_back (std::move (outcome.value));
				}
				else
				{
					auto outcome = RunEngineOperation ([handler = *this, torrent, id, fields] ()
						{ return handler.GetTorrentObject (torrent, id, fields); });
					if (!outcome.success) return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);
					torrents.push_back (std::move (outcome.value));
				}
			}
		}
		response["torrents"] = torrents;
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	boost::json::object JSONRPCHandler::GetTorrentObject (
		std::shared_ptr<Torrent> torrent, int id, const boost::json::array & fields) const
	{
		boost::json::object t;
		t["id"] = id;
		for (const auto & field : fields)
		{
			auto fieldValue = GetFieldValue (field.as_string (), torrent);
			if (!fieldValue.is_null ()) t[field.as_string ()] = fieldValue;
		}
		return t;
	}

	boost::json::array JSONRPCHandler::GetTorrentTableRow (
		std::shared_ptr<Torrent> torrent, int id, const boost::json::array & fields) const
	{
		boost::json::array row;
		row.push_back (id);
		for (const auto & field : fields) row.push_back (GetFieldValue (field.as_string (), torrent));
		return row;
	}

	boost::json::value JSONRPCHandler::GetFieldValue (std::string_view field, std::shared_ptr<Torrent> torrent) const
	{
		// Per-torrent downloadDir follows the tunnel's configured storage
		// root rather than a static placeholder.
		if (field == "downloadDir") return boost::json::value (RPCUtf8Path (m_Tunnel->GetTorrentsDir ()));
		const static std::map<std::string_view, std::function<boost::json::value (std::shared_ptr<Torrent>)>> fields = {
			{ "name", [] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetName ()); } },
			{ "status", [] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetStatus ()); } },
			{ "isFinished",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->IsComplete ()); } },
			{ "sizeWhenDone", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetSelectedWantedBytes ()); } },
			{ "leftUntilDone",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetLeft ()); } },
			{ "rateDownload",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetDownloadRate ()); } },
			{ "rateUpload",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetUploadRate ()); } },
			{ "peer-limit",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->PeerLimit ()); } },
			{ "peersGettingFromUs", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetNumUploadingToPeers ()); } },
			{ "peersSendingToUs", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetNumDownloadingFromPeers ()); } },
			{ "pieceCount",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetNumPieces ()); } },
			{ "pieceSize",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetPieceLength ()); } },
			{ "totalSize",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetLength ()); } },
			{ "percentDone",
				[] (std::shared_ptr<Torrent> torrent)
				{
					const auto wanted = torrent->GetSelectedWantedBytes ();
					if (!wanted) return boost::json::value (0.0);
					return boost::json::value ((float)torrent->GetSelectedVerifiedBytes () / (float)wanted);
				} },
			{ "hashString",
				[] (std::shared_ptr<Torrent> torrent)
				{
					std::string hexHash;
					boost::algorithm::hex (
						torrent->GetInfoHash ().begin (), torrent->GetInfoHash ().end (), std::back_inserter (hexHash));
					return boost::json::value (hexHash);
				} },
			{ "magnetLink",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (BuildTorrentMagnet (*torrent)); } },
			{ "pieces",
				[] (std::shared_ptr<Torrent> torrent)
				{
					auto [bitfield, have] = torrent->CreateBitfield (BitfieldUse::Advertise);
					std::string b64pieces;
					b64pieces.resize (boost::beast::detail::base64::encoded_size (bitfield.size ()));
					boost::beast::detail::base64::encode (b64pieces.data (), bitfield.data (), bitfield.size ());
					return boost::json::value (b64pieces);
				} },
			// Additive field: the union of the established peers' advertised
			// bitfields, clamped to the local piece count and encoded exactly
			// like "pieces". It reports swarm availability only; "pieces"
			// keeps reporting what this client can serve.
			{ "piecesAvailable",
				[] (std::shared_ptr<Torrent> torrent)
				{
					auto available = torrent->CreateAvailableBitfield ();
					std::string b64available;
					b64available.resize (boost::beast::detail::base64::encoded_size (available.size ()));
					boost::beast::detail::base64::encode (b64available.data (), available.data (), available.size ());
					return boost::json::value (b64available);
				} },
			{ "wanted",
				[] (std::shared_ptr<Torrent> torrent)
				{
					boost::json::array wanted;
					const auto & files = torrent->GetFiles ();
					for (size_t i = 0; i < files.size (); ++i)
						if (!files[i]->IsPadding ()) wanted.push_back (torrent->GetFilePriority (i) > 0 ? 1 : 0);
					if (files.empty ()) wanted.resize (1);
					return wanted;
				} },
			{ "priorities",
				[] (std::shared_ptr<Torrent> torrent)
				{
					boost::json::array priorities;
					const auto & files = torrent->GetFiles ();
					for (size_t i = 0; i < files.size (); ++i)
						if (!files[i]->IsPadding ()) priorities.push_back (torrent->GetFilePriority (i));
					if (files.empty ()) priorities.resize (1);
					return priorities;
				} },
			{ "error", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetError () ? 3 : 0); } }, // local error or no error
			{ "errorString",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetErrorStr ()); } },
			{ "eta",
				[] (std::shared_ptr<Torrent> torrent)
				{
					auto downloadRate = torrent->GetDownloadRate ();
					return boost::json::value (downloadRate ? (int64_t)(torrent->GetLeft () / downloadRate) : -2);
				} },
			{ "uploadRatio",
				[] (std::shared_ptr<Torrent> torrent)
				{
					float ratio = torrent->GetDownloaded ()
						? static_cast<float> (torrent->GetUploaded ()) / static_cast<float> (torrent->GetDownloaded ())
						: 1.0f;
					return boost::json::value (ratio);
				} },
			{ "metadataPercentComplete", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetLength () ? 1.0 : 0.0); } },
			{ "haveValid", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetSelectedVerifiedBytes ()); } },
			{ "uploadedEver",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetUploaded ()); } },
			{ "downloadedEver",
				[] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->GetDownloaded ()); } },
			{ "isPrivate", [] (std::shared_ptr<Torrent> torrent) { return boost::json::value (torrent->IsPrivate ()); } },
			{ "dateCreated",
				[] (std::shared_ptr<Torrent> torrent) -> boost::json::value
				{
					const auto & createdAt = torrent->GetCreationDate ();
					return createdAt ? boost::json::value (*createdAt) : boost::json::value ();
				} },
			{ "peersFrom",
				[] (std::shared_ptr<Torrent> torrent)
				{
					uint64_t fromTracker = 0, fromIncoming = 0, fromPex = 0, fromDht = 0;
					for (const auto & connection : torrent->GetConnections ())
					{
						if (!connection) continue;
						switch (connection->GetOrigin ())
						{
						case ePeerConnectionOriginTracker: ++fromTracker; break;
						case ePeerConnectionOriginIncoming: ++fromIncoming; break;
						case ePeerConnectionOriginPEX: ++fromPex; break;
						case ePeerConnectionOriginDHT: ++fromDht; break;
						}
					}
					boost::json::object peersFrom;
					peersFrom["fromTracker"] = fromTracker;
					peersFrom["fromIncoming"] = fromIncoming;
					peersFrom["fromPex"] = fromPex;
					peersFrom["fromDht"] = fromDht;
					// The engine has no LPD or manual peer source.
					peersFrom["fromLpd"] = 0;
					peersFrom["fromManual"] = 0;
					return boost::json::value (std::move (peersFrom));
				} },
			// Unsupported telemetry (isStalled, labels, queuePosition and
			// seed-ratio settings) is omitted instead of inventing values.
			{ "recheckProgress", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->Verification ().Fraction ()); } },

			{ "webseedsSendingToUs", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->IsWebSeedActive () ? 1 : 0); } },
			{ "peers", &JSONRPCHandler::GetPeers },
			{ "peersConnected", [] (std::shared_ptr<Torrent> torrent)
				{ return boost::json::value (torrent->GetConnections ().size ()); } },
			{ "fileStats", &JSONRPCHandler::GetFileStats },
			// Copy metainfo strings on the torrent service thread. JSON owns
			// them after the engine task completes; no borrowed views escape.
			{ "comment", [] (std::shared_ptr<Torrent> torrent)
				{ return MetainfoTextValue (torrent->GetMetaComment (), 1024); } },
			{ "creator",
				[] (std::shared_ptr<Torrent> torrent) { return MetainfoTextValue (torrent->GetCreatedBy (), 255); } }
		};
		if (torrent)
		{
			if (field == "trackers") return GetTrackers (torrent);
			if (field == "trackerStats") return GetTrackerStats (torrent);
			if (field == "files") return GetFiles (torrent);
			auto it = fields.find (field);
			if (it != fields.end ()) return it->second (torrent);
		}
		return boost::json::value ();
	}

	boost::json::array JSONRPCHandler::GetPeers (std::shared_ptr<Torrent> torrent)
	{
		boost::json::array peers;
		auto conns = torrent->GetConnections ();
		for (const auto & it : conns)
		{
			if (it->IsEstablished ())
			{
				boost::json::object peer;
				std::string flags;
				auto stream = it->GetStream ();
				bool isIncoming = stream ? stream->IsIncoming () : false;
				// An established peer normally carries its remote identity,
				// but a stream whose identity is unavailable or already
				// released must yield an empty address instead of a null
				// dereference while formatting the response.
				auto identity = stream ? stream->GetRemoteIdentity () : nullptr;
				std::string identHashStr;
				if (identity) identHashStr = identity->GetIdentHash ().ToBase64 ();
				peer["address"] = identHashStr.substr (0, 4);
				peer["port"] = TORRENT_PORT;
				peer["identHash"] = identHashStr;
				peer["clientName"] = it->GetRemoteName ().empty () ? RecognizeClientByPeerID (it->GetRemotePeerID ())
																   : it->GetRemoteName ();
				peer["isDownloadingFrom"] = it->IsDownloading ();
				peer["isUploadingTo"] = it->IsUploading ();
				peer["rateToClient"] = it->GetDownloadRate ();
				peer["rateToPeer"] = it->GetUploadRate ();
				peer["isIncoming"] = isIncoming;
				peer["clientIsChoked"] = it->IsChoked ();
				peer["peerIsChoked"] = it->IsRemoteChoked ();
				peer["clientIsInterested"] = it->IsInterested ();
				peer["peerIsInterested"] = it->IsRemoteInterested ();
				if (it->IsDownloading ())
					flags.push_back ('D');
				else if (it->IsInterested ())
					flags.push_back ('d');
				else if (!it->IsChoked ())
					flags.push_back ('K');
				if (it->IsUploading ())
					flags.push_back ('U');
				else if (it->IsRemoteInterested ())
					flags.push_back ('u');
				else if (!it->IsRemoteChoked ())
					flags.push_back ('?');
				switch (it->GetOrigin ())
				{
				case ePeerConnectionOriginIncoming: flags.push_back ('I'); break;
				case ePeerConnectionOriginPEX: flags.push_back ('X'); break;
				case ePeerConnectionOriginDHT: flags.push_back ('H'); break;
				default:;
				};
				peer["flagStr"] = flags;
				const auto & remoteBitfield = it->GetRemoteBitfield ();
				peer["progress"]
					= remoteBitfield.size () ? ((float)remoteBitfield.count ()) / ((float)remoteBitfield.size ()) : 0.0;
				peers.push_back (peer);
			}
		}
		return peers;
	}

	boost::json::array JSONRPCHandler::GetTrackers (std::shared_ptr<Torrent> torrent) const
	{
		boost::json::array trackers;
		for (size_t i = 0; i < m_Tunnel->GetNumTrackers (); i++)
		{
			// Use the engine's membership rule so a paused torrent still
			// lists its explicit trackers and a private swarm never exposes
			// a secondary tier. A released slot reports no membership.
			const auto tier = m_Tunnel->GetTorrentTrackerTier (i, *torrent);
			if (!tier) continue;
			const auto announce = m_Tunnel->GetTrackerAnnounce (i);
			if (announce.empty ()) continue;
			boost::json::object tracker;
			tracker["id"] = i;
			tracker["announce"] = TorrentsTunnel::TrackerLabel (announce);
			tracker["tier"] = *tier;
			trackers.push_back (tracker);
		}
		return trackers;
	}

	boost::json::array JSONRPCHandler::GetTrackerStats (std::shared_ptr<Torrent> torrent) const
	{
		boost::json::array trackers;
		auto ts = i2p::util::GetMonotonicMilliseconds ();
		auto tsSinceEpoch = i2p::util::GetMillisecondsSinceEpoch ();
		for (size_t i = 0; i < m_Tunnel->GetNumTrackers (); i++)
		{
			const auto tier = m_Tunnel->GetTorrentTrackerTier (i, *torrent);
			if (!tier) continue;
			const auto announce = m_Tunnel->GetTrackerAnnounce (i);
			if (announce.empty ()) continue;
			boost::json::object tracker;
			tracker["id"] = i;
			tracker["announce"] = TorrentsTunnel::TrackerLabel (announce);
			i2p::http::URL announceURL;
			announceURL.parse (announce);
			tracker["host"] = announceURL.host;
			const auto lastAnnounce = torrent->GetLastTrackerUpdateTime (i);
			const auto trackerError = torrent->GetTrackerError (i);
			const auto nextRequestTime = torrent->GetNextTrackerRequestTime (i);
			// announceState is a Transmission enum: 0 inactive, 1 waiting,
			// 2 queued, 3 active. Only stopped/no-schedule and waiting are
			// observable here; never invent queued or active states.
			tracker["announceState"] = (!torrent->IsStopped () && nextRequestTime > ts) ? 1 : 0;
			tracker["hasAnnounced"] = lastAnnounce != 0;
			tracker["isBackup"] = false;
			tracker["downloadCount"] = -1;
			tracker["tier"] = *tier;
			tracker["seederCount"] = torrent->GetNumSeeders (i);
			tracker["leecherCount"] = torrent->GetNumLeechers (i);
			tracker["lastAnnouncePeerCount"] = torrent->GetNumPeers (i);
			if (!trackerError.empty ())
			{
				tracker["lastAnnounceResult"] = trackerError;
				tracker["lastAnnounceSucceeded"] = false;
			}
			else if (!lastAnnounce)
			{
				tracker["lastAnnounceResult"] = "";
				tracker["lastAnnounceSucceeded"] = false;
			}
			else
			{
				tracker["lastAnnounceResult"] = "Success";
				tracker["lastAnnounceSucceeded"] = true;
			}
			// No scrape implementation or per-request start/timeout state is
			// stored, so omit scrapeState, hasScraped, lastScrape*,
			// nextScrapeTime, lastScrapeSucceeded, lastScrapeTimedOut,
			// lastAnnounceStartTime and lastAnnounceTimedOut rather than
			// fabricating placeholders.
			// Only a future monotonic schedule maps to a meaningful Unix
			// time; an unset or overdue deadline reports 0 instead of
			// claiming the announce is scheduled for right now.
			if (nextRequestTime > ts)
				tracker["nextAnnounceTime"]
					= static_cast<int64_t> ((tsSinceEpoch + (nextRequestTime - ts)) / 1000);
			else
				tracker["nextAnnounceTime"] = int64_t { 0 };
			tracker["lastAnnounceTime"] = lastAnnounce;
			trackers.push_back (tracker);
		}
		return trackers;
	}

	boost::json::array JSONRPCHandler::GetFiles (std::shared_ptr<Torrent> torrent) const
	{
		boost::json::array files;
		const auto & torrentFiles = torrent->GetFiles ();
		auto filesCompleted = torrent->GetFilesCompleted ();
		size_t ind = 0;
		for (const auto & it : torrentFiles)
		{
			// BEP 47 padding entries have no user-visible payload file, but
			// their index still participates in the completed-bytes vector.
			std::string name;
			if (it && !it->IsPadding () && RPCFileRelativeName (*torrent, *it, name))
			{
				boost::json::object file;
				file["name"] = std::move (name);
				file["length"] = it->GetFileLength ();
				file["bytesCompleted"] = (ind < filesCompleted.size ()) ? filesCompleted[ind] : 0;
				files.push_back (std::move (file));
			}
			ind++;
		}
		return files;
	}

	boost::json::array JSONRPCHandler::GetFileStats (std::shared_ptr<Torrent> torrent)
	{
		// Transmission fileStats, wanted and priorities align one-to-one
		// with the visible files in "files": BEP 47 padding entries are
		// omitted from all user-facing file arrays while core indexing
		// retains every metainfo file. Priority is reported in
		// Transmission's -1/0/1 scale and wanted is derived from the
		// engine's skip/normal/high selection.
		boost::json::array files;
		auto filesCompleted = torrent->GetFilesCompleted ();
		const auto & torrentFiles = torrent->GetFiles ();
		size_t ind = 0;
		for (const auto & entry : torrentFiles)
		{
			if (!entry->IsPadding ())
			{
				boost::json::object file;
				file["bytesCompleted"] = (ind < filesCompleted.size ()) ? filesCompleted[ind] : 0;
				const int priority = torrent->GetFilePriority (ind);
				file["priority"] = priority > 0 ? priority - 1 : -1;
				file["wanted"] = priority > 0;
				files.push_back (file);
			}
			ind++;
		}
		return files;
	}

	std::string JSONRPCHandler::RecognizeClientByPeerID (const PeerConnection::PeerID & peerID)
	{
		static constexpr std::array<uint8_t, 12> i2psnark { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
			0x03, 0x03 };
		static const std::map<std::string_view, std::string_view> twoChars
			= { { "qB", "qBittorrent" }, { "XD", "XD" }, { "BI", "BiglyBT" }, { "AZ", "Vuze" }, { "LT", "libtorrent" },
				  { "IO", "insulaocculta" }, { "KT", "KTorrent" }, { "ET", "EepTorrent" }, { "TR", "Transmission" },
				  { "DE", "Deluge" }, { "CV", "Clove" } };

		if (peerID.size () >= i2psnark.size () && !memcmp (peerID.data (), i2psnark.data (), i2psnark.size ()))
			return "I2PSnark";

		std::string_view peerIDStr ((const char *)peerID.data (), peerID.size ());
		if (peerIDStr.substr (0, 6) == "-I2PD-") return "i2pd";
		if (!peerIDStr.empty () && peerIDStr[0] == '-')
		{
			auto it = twoChars.find (peerIDStr.substr (1, 2));
			if (it != twoChars.end ()) return std::string (it->second);
		}
		else if (peerIDStr.substr (0, 3) == "TIX")
			return "Tixati";

		std::string unknown ("Unknown (");
		for (auto ch : peerIDStr) unknown.push_back (std::isprint (static_cast<unsigned char> (ch)) ? ch : '?');
		unknown.push_back (')');
		return unknown;
	}

	std::string JSONRPCHandler::HandleTorrentStop (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		std::vector<int> torrentIds;
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		if (arguments.contains ("ids"))
		{
			for (auto id : torrentIds) m_Tunnel->StopTorrent (id);
		}
		else
			m_Tunnel->StopAllTorrents ();
		boost::json::object response; // always empty
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleTorrentStart (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		std::vector<int> torrentIds;
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		if (arguments.contains ("ids"))
		{
			for (auto id : torrentIds) m_Tunnel->StartTorrent (id);
		}
		else
			m_Tunnel->StartAllTorrents ();
		boost::json::object response; // always empty
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleSessionStats (boost::json::object && jsonRequest)
	{
		// Counters and peer maps belong to the tunnel service thread.
		// Aggregate them there instead of walking live connections from the
		// RPC thread.
		auto outcome = RunEngineOperation (
			[tunnel = m_Tunnel] ()
			{
				SessionStatistics statistics;
				auto torrents = tunnel->GetTorrents ();
				statistics.torrentCount = torrents.size ();
				for (auto it : torrents)
				{
					statistics.downloaded += it->GetDownloaded ();
					statistics.uploaded += it->GetUploaded ();
					statistics.downloadRate += it->GetDownloadRate ();
					statistics.uploadRate += it->GetUploadRate ();
					if (it->IsStopped ()) statistics.stopped++;
				}
				return statistics;
			});
		if (!outcome.success) return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);

		boost::json::object response, stats;
		stats["downloadedBytes"] = outcome.value.downloaded;
		stats["uploadedBytes"] = outcome.value.uploaded;
		stats["downloadSpeed"] = outcome.value.downloadRate;
		stats["uploadSpeed"] = outcome.value.uploadRate;
		stats["sessionCount"] = 1;
		// Session-scoped file-add and active-time counters are not tracked.
		stats["filesAdded"] = 0;
		stats["secondsActive"] = 0;
		response["torrentCount"] = outcome.value.torrentCount;
		response["pausedTorrentCount"] = outcome.value.stopped;
		response["activeTorrentCount"] = outcome.value.torrentCount - outcome.value.stopped;
		response["current-stats"] = stats;
		response["cumulative-stats"] = stats;
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleDHTStats (boost::json::object && jsonRequest)
	{
		boost::json::object response;
		bool isDHTSupported = m_Tunnel->SupportsDHT ();
		response["supported"] = isDHTSupported;
		if (isDHTSupported)
		{
			auto outcome = RunEngineOperation (
				[tunnel = m_Tunnel] ()
				{
					DHTStatistics stats;
					const auto & dht = tunnel->GetDHT ();
					if (dht)
					{
						stats.numNodes = dht->GetNumNodes ();
						stats.numBuckets = dht->GetNumBuckets ();
						stats.numTorrents = dht->GetNumTorrents ();
						stats.numHeardFrom = dht->GetNumHeardFrom ();
						stats.numFailedPeers = dht->GetNumFailedPeers ();
					}
					return stats;
				});
			if (!outcome.success) return ErrorResponse (GetTag (jsonRequest), RPC_SERVICE_FAILURE_ERROR);
			response["numNodes"] = outcome.value.numNodes;
			response["numBuckets"] = outcome.value.numBuckets;
			response["numTorrents"] = outcome.value.numTorrents;
			response["numHeardFrom"] = outcome.value.numHeardFrom;
			response["numFailedPeers"] = outcome.value.numFailedPeers;
		}
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	std::string JSONRPCHandler::HandleTorrentSet (boost::json::object && jsonRequest)
	{
		auto arguments = jsonRequest.at ("arguments").as_object ();
		const bool hasTrackerAdd = arguments.contains ("trackerAdd");
		std::vector<std::string_view> validatedTrackers;
		if (hasTrackerAdd)
		{
			if (!arguments.at ("trackerAdd").is_array ())
				return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
			const auto & trackers = arguments.at ("trackerAdd").as_array ();
			if (trackers.size () > MAX_RPC_TRACKERS_PER_REQUEST)
				return ErrorResponse (GetTag (jsonRequest), "Too many trackers");
			validatedTrackers.reserve (trackers.size ());
			for (const auto & it : trackers)
			{
				if (!it.is_string ()) return ErrorResponse (GetTag (jsonRequest), "Invalid Request");
				const auto & announceString = it.as_string ();
				std::string_view announce (announceString.data (), announceString.size ());
				if (announce.empty () || announce.size () > MAX_TRACKER_ANNOUNCE_LENGTH
					|| !IsValidTorrentMetaText (announce, MAX_TRACKER_ANNOUNCE_LENGTH)
					|| std::any_of (
						announce.begin (), announce.end (), [] (unsigned char c) { return c <= 32 || c == 127; }))
					return ErrorResponse (GetTag (jsonRequest), "Invalid tracker");
				const i2p::http::URL url (announce);
				if ((url.schema != "http" && url.schema != "udp") || !IsI2PTrackerHost (url.host) || !url.user.empty ()
					|| !url.pass.empty () || url.ipv6)
					return ErrorResponse (GetTag (jsonRequest), "Tracker is not a valid I2P announce URL");
				validatedTrackers.push_back (announce);
			}
		}
		std::vector<int> torrentIds;
		const bool hasIds = arguments.contains ("ids");
		if (!GetTorrentIds (arguments, torrentIds)) return ErrorResponse (GetTag (jsonRequest), "Invalid torrent ids");
		bool selectionNoop = false;
		if (hasTrackerAdd && !validatedTrackers.empty () && hasIds)
		{
			// trackerAdd edits the tunnel-wide common tracker list, not an
			// individual torrent membership. An empty or all-missing selection
			// is a no-op; a partial selection must not widen to every torrent.
			if (torrentIds.empty ())
				selectionNoop = true;
			else
			{
				std::unordered_set<int> selectedIds (torrentIds.begin (), torrentIds.end ());
				const auto currentIds = m_Tunnel->GetTorrentIDs ();
				bool selectsAny = false, selectsAll = !currentIds.empty ();
				for (auto id : currentIds)
				{
					if (selectedIds.contains (id))
						selectsAny = true;
					else
						selectsAll = false;
				}
				if (selectsAny && !selectsAll)
					return ErrorResponse (GetTag (jsonRequest), "trackerAdd applies to all torrents");
				if (!selectsAny) selectionNoop = true;
			}
		}
		// Reject every unsupported field before mutating the tracker registry.
		// Only trackerAdd and ids are understood.
		for (const auto & entry : arguments)
		{
			const auto key = entry.key ();
			const std::string_view field (key.data (), key.size ());
			if (field == "trackerAdd" || field == "ids") continue;
			return ErrorResponse (GetTag (jsonRequest), TorrentSetUnsupportedFieldError (field));
		}
		if (!hasTrackerAdd || validatedTrackers.empty () || selectionNoop)
		{
			boost::json::object response; // no tracker update requested or selected
			return SuccessResponse (GetTag (jsonRequest), std::move (response));
		}
		if (!m_Tunnel->AddCommonTrackers (validatedTrackers))
			return ErrorResponse (GetTag (jsonRequest), "Tracker registry is full");
		boost::json::object response; // always empty
		return SuccessResponse (GetTag (jsonRequest), std::move (response));
	}

	TorrentsRPCSession::TorrentsRPCSession (
		const std::shared_ptr<TorrentsRPCState> & state, uint64_t id, boost::asio::ip::tcp::socket && socket)
		: m_State (state)
		, m_Id (id)
		, m_Socket (std::move (socket))
		, m_Deadline (m_Socket.get_executor ())
		, m_ReceiveBuffer (MAX_RPC_BODY_SIZE + 8192)
	{
		m_RequestParser.body_limit (MAX_RPC_BODY_SIZE);
		m_RequestParser.header_limit (8192);
	}

	// Idempotent teardown. Cancels any queued engine work under the
	// dispatch mutex, closes both socket and timer, and removes only
	// this session id from the listener map. Must run on the service
	// thread or after its join.
	void TorrentsRPCSession::Close ()
	{
		if (std::exchange (m_Closed, true)) return;
		if (auto work = std::exchange (m_EngineWork, nullptr))
		{
			std::lock_guard lock (work->dispatch->mutex);
			work->canceled = true;
		}
		boost::system::error_code ignored;
		m_Socket.cancel (ignored);
		m_Socket.close (ignored);
		// cancel() is portable across the supported Boost range. Close the
		// socket first so a timer-service error cannot strand the resource.
		try
		{
			m_Deadline.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
		if (auto state = m_State.lock ())
		{
			std::lock_guard lock (state->mutex);
			state->sessions.erase (m_Id);
		}
	}

	void TorrentsRPCSession::ArmDeadline ()
	{
		m_Deadline.expires_after (std::chrono::seconds (30));
		m_Deadline.async_wait (
			[self = shared_from_this ()] (const boost::system::error_code & error)
			{
				if (!error) self->Close ();
			});
	}

	void TorrentsRPCSession::ReceiveRequest ()
	{
		ArmDeadline ();
		boost::beast::http::async_read (m_Socket, m_ReceiveBuffer, m_RequestParser,
			boost::beast::bind_front_handler (&TorrentsRPCSession::HandleRequest, shared_from_this ()));
	}

	// Process one parsed POST. Route lookup and credential comparison
	// happen before JSON parsing; a matched route requires an
	// application/json media type and a nonempty body. Dispatch reserves
	// one of MAX_SESSIONS pending jobs under the generation lock, then
	// posts to the tunnel executor and bounds the round trip by
	// RPC_SERVICE_TIMEOUT. A timeout after admission answers 504 because
	// the operation outcome is unknown; before admission it answers 503.
	// Late completions are rejected by the deadline, generation, canceled
	// flag and work identity checks.
	void TorrentsRPCSession::HandleRequest (const boost::system::error_code & ecode, size_t)
	{
		if (m_Closed) return;
		if (ecode)
		{
			if (ecode == boost::beast::http::error::body_limit)
				SendResponse (boost::beast::http::status::payload_too_large);
			else if (ecode != boost::beast::http::error::end_of_stream
				&& ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogDebug, "TorrentsRPC: Failed to read request: ", ecode.message ());
			if (ecode != boost::beast::http::error::body_limit) Close ();
			return;
		}

		auto & request = m_RequestParser.get ();
		if (request.method () != boost::beast::http::verb::post)
		{
			// GET, HEAD, OPTIONS and every other method are not resources here.
			SendResponse (boost::beast::http::status::method_not_allowed);
			return;
		}

		auto path = request.target ();
		std::string_view pathView (path.data (), path.size ());
		std::shared_ptr<TorrentsTunnel> tunnel;
		std::string authString;
		bool stopped = false;
		if (auto state = m_State.lock ())
		{
			std::lock_guard lock (state->mutex);
			if (!state->running)
				stopped = true;
			else if (auto route = state->routes.find (pathView); route != state->routes.end ())
			{
				tunnel = route->second.tunnel.lock ();
				authString = route->second.credential;
			}
		}
		if (stopped)
		{
			Close ();
			return;
		}
		if (!tunnel)
		{
			LogPrint (eLogDebug, "TorrentsRPC: Unknown request path");
			SendResponse (boost::beast::http::status::not_found);
			return;
		}

		if (!authString.empty ())
		{
			auto auth = request[boost::beast::http::field::authorization];
			std::string_view authView (auth.data (), auth.size ());
			if (authString.empty () || !SecureEquals (authView, authString))
			{
				SendUnauthorizedResponse ();
				return;
			}
		}

		auto contentTypeHeader = request[boost::beast::http::field::content_type];
		std::string_view contentType (contentTypeHeader.data (), contentTypeHeader.size ());
		static constexpr std::string_view appjson { "application/json" };
		if (!contentType.starts_with (appjson))
		{
			SendResponse (boost::beast::http::status::unsupported_media_type);
			return;
		}
		auto parameters = contentType.substr (appjson.size ());
		size_t pos = 0;
		while (pos < parameters.size () && (parameters[pos] == ' ' || parameters[pos] == '\t')) pos++;
		if (pos < parameters.size () && parameters[pos] != ';')
		{
			SendResponse (boost::beast::http::status::unsupported_media_type);
			return;
		}
		if (request.body ().empty ())
		{
			SendResponse (boost::beast::http::status::bad_request);
			return;
		}

		auto state = m_State.lock ();
		if (!state) return Close ();
		auto dispatch = state->dispatch;
		const auto run = tunnel->ControlGeneration ();
		if (!run) return SendResponse (boost::beast::http::status::service_unavailable);
		try
		{
			const auto expires = std::chrono::steady_clock::now () + RPC_SERVICE_TIMEOUT;
			{
				std::lock_guard lock (dispatch->mutex);
				if (dispatch->replies && dispatch->pending.load () < TorrentsRPCServer::MAX_SESSIONS)
				{
					m_EngineWork = std::make_shared<TorrentsRPCWork> (dispatch);
					m_EngineWork->generation = dispatch->generation;
					m_EngineWork->deadline = expires;
				}
			}
			if (!m_EngineWork) return SendResponse (boost::beast::http::status::service_unavailable);

			m_Deadline.expires_at (expires);
			m_Deadline.async_wait (
				[weak = weak_from_this ()] (const boost::system::error_code & error)
				{
					if (error) return;
					auto session = weak.lock ();
					if (!session || !session->m_EngineWork) return;
					auto work = std::exchange (session->m_EngineWork, nullptr);
					bool started;
					{
						std::lock_guard lock (work->dispatch->mutex);
						work->canceled = true;
						started = work->admitted;
					}
					const auto status = started ? boost::beast::http::status::gateway_timeout
												: boost::beast::http::status::service_unavailable;
					try
					{
						session->SendResponse (
							status, started ? "Torrent operation outcome unknown" : "Torrent operation did not start");
					}
					catch (...)
					{
						session->Close ();
					}
				});
			// The queued job owns its bytes and reservation, and borrows the
			// tunnel to avoid a cycle with its executor.
			boost::asio::post (tunnel->GetService (),
				[weak = weak_from_this (), target = std::weak_ptr<TorrentsTunnel> (tunnel), work = m_EngineWork,
					run, body = std::move (request.body ())] ()
				{
					auto engine = target.lock ();
					if (!engine || engine->ControlGeneration () != run) return;
					auto & gate = *work->dispatch;
					{
						std::lock_guard lock (gate.mutex);
						if (!gate.replies || gate.generation != work->generation || work->canceled
							|| std::chrono::steady_clock::now () >= work->deadline)
							return;
						work->admitted = true;
					}
					try
					{
						auto response = JSONRPCHandler (std::move (engine)).HandleRequest (body);
						std::lock_guard lock (gate.mutex);
						if (!gate.replies || gate.generation != work->generation || work->canceled) return;
						boost::asio::post (*gate.replies,
							[weak, work, response = std::move (response)] ()
							{
								auto session = weak.lock ();
								if (!session || session->m_Closed || session->m_EngineWork != work
									|| std::chrono::steady_clock::now () >= work->deadline)
									return;
								session->m_EngineWork.reset ();
								try
								{
									session->SendResponse (boost::beast::http::status::ok, response);
								}
								catch (...)
								{
									session->Close ();
								}
							});
					}
					catch (...)
					{
						LogPrint (eLogWarning, "TorrentsRPC: Failed to complete engine request");
					}
				});
		}
		catch (...)
		{
			Close ();
		}
	}

	void TorrentsRPCSession::SendResponse (boost::beast::http::status result, std::string_view data)
	{
		if (m_Closed) return;
		ArmDeadline ();
		m_Response.version (11); // HTTP/1.1
		m_Response.result (result);
		m_Response.keep_alive (false);
		m_Response.set (boost::beast::http::field::server, "i2pd torrents RPC");
		m_Response.set (boost::beast::http::field::cache_control, "no-store");
		if (result == boost::beast::http::status::method_not_allowed)
			m_Response.set (boost::beast::http::field::allow, "POST");
		m_Response.set (boost::beast::http::field::content_type,
			(result == boost::beast::http::status::ok) ? "application/json; charset=UTF-8"
													   : "text/plain; charset=UTF-8");
		m_Response.body () = data;
		m_Response.prepare_payload ();
		boost::beast::http::async_write (m_Socket, m_Response,
			[s = shared_from_this ()] (const boost::system::error_code & ecode, size_t)
			{
				if (ecode) LogPrint (eLogWarning, "TorrentsRPC: Failed to send response: ", ecode.message ());
				s->Close ();
			});
	}

	void TorrentsRPCSession::SendUnauthorizedResponse ()
	{
		if (m_Closed) return;
		ArmDeadline ();
		m_Response.version (11); // HTTP/1.1
		m_Response.result (boost::beast::http::status::unauthorized);
		m_Response.keep_alive (false);
		m_Response.set (boost::beast::http::field::server, "i2pd torrents RPC");
		m_Response.set (boost::beast::http::field::cache_control, "no-store");
		m_Response.set (boost::beast::http::field::www_authenticate, "Basic realm=\"i2pd torrents RPC\"");
		m_Response.set (boost::beast::http::field::content_type, "text/plain; charset=UTF-8");
		m_Response.body () = "Unauthorized";
		m_Response.prepare_payload ();
		boost::beast::http::async_write (m_Socket, m_Response,
			[s = shared_from_this ()] (const boost::system::error_code & ecode, size_t)
			{
				if (ecode) LogPrint (eLogWarning, "TorrentsRPC: Failed to send response: ", ecode.message ());
				s->Close ();
			});
	}

	TorrentsRPCServer::TorrentsRPCServer (std::string_view address, uint16_t port)
		: RunnableServiceWithWork ("TRPC")
		, m_State (std::make_shared<TorrentsRPCState> (GetService (), MakeLoopbackEndpoint (address, port)))
	{
	}

	TorrentsRPCServer::~TorrentsRPCServer ()
	{
		Stop ();
	}

	boost::asio::ip::tcp::endpoint TorrentsRPCServer::GetEndpoint () const
	{
		return m_State->endpoint;
	}

	size_t TorrentsRPCServer::GetSessionCount () const
	{
		std::lock_guard lock (m_State->mutex);
		return m_State->sessions.size ();
	}

	// Listener lifecycle is serialized by m_LifecycleMutex. The acceptor
	// is reused across restarts after a clean stop; every new run bumps
	// the dispatch generation and publishes the reply executor before
	// starting the worker service, revoking it on failure. Failure
	// unwinds by clearing admission before joining, then drains the
	// stopped executor.
	void TorrentsRPCServer::Start ()
	{
		std::lock_guard lifecycle (m_LifecycleMutex);
		std::unique_lock admission (m_State->mutex);
		if (m_State->running) return;
		if (!m_State->acceptor.is_open ())
		{
			try
			{
				m_State->acceptor.open (m_State->endpoint.protocol ());
				m_State->acceptor.set_option (boost::asio::socket_base::reuse_address (true));
				m_State->acceptor.bind (m_State->endpoint);
				m_State->acceptor.listen ();
			}
			catch (...)
			{
				boost::system::error_code ignored;
				m_State->acceptor.close (ignored);
				throw;
			}
		}
		m_State->running = true;
		{
			std::lock_guard lock (m_State->dispatch->mutex);
			m_State->dispatch->replies = &GetService ();
		}
		try
		{
			StartIOService ();
			Accept (m_State);
		}
		catch (...)
		{
			m_State->running = false;
			{
				std::lock_guard lock (m_State->dispatch->mutex);
				m_State->dispatch->replies = nullptr;
				++m_State->dispatch->generation;
			}
			// No session can publish while admission is locked. Release it
			// before joining a worker that may be waiting at this barrier.
			admission.unlock ();
			StopIOService ();
			boost::system::error_code ignored;
			m_State->acceptor.cancel (ignored);
			m_State->acceptor.close (ignored);
			GetService ().restart ();
			GetService ().poll ();
			GetService ().stop ();
			throw;
		}
	}

	void TorrentsRPCServer::Stop ()
	{
		// Lifecycle ownership belongs to the control thread. Closing sockets
		// after the join avoids concurrent operations on the same Asio object.
		std::lock_guard lifecycle (m_LifecycleMutex);
		{
			std::lock_guard admission (m_State->mutex);
			m_State->running = false;
			std::lock_guard lock (m_State->dispatch->mutex);
			m_State->dispatch->replies = nullptr;
			++m_State->dispatch->generation;
		}
		StopIOService ();
		std::map<uint64_t, std::shared_ptr<TorrentsRPCSession>> sessions;
		{
			std::lock_guard admission (m_State->mutex);
			sessions.swap (m_State->sessions);
		}
		boost::system::error_code ignored;
		m_State->acceptor.cancel (ignored);
		m_State->acceptor.close (ignored);
		for (const auto & entry : sessions) entry.second->Close ();
		// io_context::stop does not drain handlers. Deliver canceled accepts,
		// reads, writes and timers while their state and executor still exist.
		GetService ().restart ();
		GetService ().poll ();
		GetService ().stop ();
	}

	// Register both `/path/rpc` and `/path/rpc/` atomically so the
	// trailing-slash spelling cannot bypass authentication. The stored
	// route keeps a weak tunnel reference and either an empty credential
	// or a bounded, precomputed Basic Authorization value.
	void TorrentsRPCServer::AddTunnel (std::string_view path, std::shared_ptr<TorrentsTunnel> tunnel, bool auth,
		const std::string & user, const std::string & pass)
	{
		if (auth && (!IsValidCredential (user) || !IsValidCredential (pass)))
		{
			LogPrint (eLogError, "TorrentsRPC: RPC authentication requires non-empty, bounded rpcuser and rpcpass");
			return;
		}
		std::string rpcPath ("/");
		if (!path.empty ()) rpcPath += std::string (path) + "/";
		rpcPath += "rpc";
		TorrentsRPCState::Route route { tunnel,
			auth ? i2p::http::CreateBasicAuthorizationString (user, pass) : std::string { } };
		std::lock_guard lock (m_State->mutex);
		m_State->routes.insert_or_assign (rpcPath, route);
		m_State->routes.insert_or_assign (rpcPath + "/", std::move (route));
	}

	std::pair<boost::asio::ip::tcp::endpoint, std::string> TorrentsRPCServer::GetTunnelEndpoint (
		std::shared_ptr<TorrentsTunnel> tunnel) const
	{
		std::lock_guard lock (m_State->mutex);
		for (const auto & [path, route] : m_State->routes)
			if (route.tunnel.lock () == tunnel) return { m_State->endpoint, path };
		return { };
	}

	std::shared_ptr<TorrentsTunnel> TorrentsRPCServer::GetTunnel (std::string_view path) const
	{
		std::lock_guard lock (m_State->mutex);
		auto route = m_State->routes.find (path);
		return route == m_State->routes.end () ? nullptr : route->second.tunnel.lock ();
	}

	std::pair<bool, std::string> TorrentsRPCServer::GetAuth (std::string_view path) const
	{
		std::lock_guard lock (m_State->mutex);
		auto route = m_State->routes.find (path);
		if (route == m_State->routes.end ()) return { false, { } };
		return { !route->second.credential.empty (), route->second.credential };
	}

	void TorrentsRPCServer::Accept (const std::shared_ptr<TorrentsRPCState> & state)
	{
		state->acceptor.async_accept (
			[state] (const boost::system::error_code & error, boost::asio::ip::tcp::socket socket)
			{
				std::shared_ptr<TorrentsRPCSession> session;
				{
					// Publication and shutdown admission share this barrier.
					std::lock_guard admission (state->mutex);
					if (!state->running) return;
					if (!error && state->sessions.size () < MAX_SESSIONS)
					{
						const auto id = ++state->nextId;
						session = std::make_shared<TorrentsRPCSession> (state, id, std::move (socket));
						state->sessions.emplace (id, session);
					}
					if (error == boost::asio::error::operation_aborted) return;
					Accept (state);
				}
				if (session) session->ReceiveRequest ();
			});
	}
}
}

#endif
