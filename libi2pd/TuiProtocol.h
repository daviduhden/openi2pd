/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiProtocol.
 *
 * Defines the I2PDTUI v1 request/response codec: typed request fields,
 * error codes, and bounded parsing/serialization helpers shared by the
 * daemon server and the terminal client. These limits are part of the
 * local-IPC trust boundary.
 *
 */

#ifndef TUI_PROTOCOL_H__
#define TUI_PROTOCOL_H__

#include <array>
#include "Decimal.h"
#include <concepts>
#include <cstdint>
#include <algorithm>
#include "Expected.h"
#include "ApplicationRoute.h"
#include "TextScalar.h"
#include "NetworkPlan.h"
#include "FamilyName.h"
#include "ManagedServerPolicy.h"
#include "ManagedIdlePolicy.h"
#include "SupervisedRestart.h"
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

/*
 * Line-framed protocol between the router and i2pd-tui over a
 * local UNIX stream socket.
 *
 * Request:   I2PDTUI/1 &lt;COMMAND&gt; [arguments]\n
 * Response:  I2PDTUI/1 OK &lt;payload-length&gt;\n&lt;payload&gt;
 *            I2PDTUI/1 ERR &lt;error-code&gt; &lt;message-length&gt;\n
 *            &lt;message&gt;
 *
 * Payloads contain "key=escaped-value\n" fields. Lengths are explicit
 * and bounded; the receiver validates each before allocating from it.
 * Torrent commands are validated here, then mediated by the tunnel's
 * service thread. The IPC thread never touches mutable engine state.
 * Configuration snapshots are read-only and restricted to a server-side
 * allowlist; version 1 has no configuration writer. Router-wide writes
 * use typed ADMIN operations: reseed, cancel, reload, and start/stop
 * for one configured client or
 * server tunnel, bandwidth class, share percentage, transit acceptance,
 * daemon log level, bounded address-book edits, explicit conflict
 * resolution, subscription or ban-list edits, and ephemeral runtime
 * start/stop of the built-in SAM, BOB, I2CP and I2PControl services
 * (ADMIN SERVICE-SET).
 * Each request maps to a bounded daemon command. Requests cannot carry
 * generic option names, arbitrary filesystem paths, unbounded URLs or
 * shell strings; path and URL operands are limited to command-specific,
 * bounded fields validated by the daemon (for example torrent import and
 * creation paths and address-book subscription URLs). ADMIN
 * replies use typed fields: admin=&lt;action&gt;,
 * result=ok|accepted|error, code=&lt;reason&gt;, value=&lt;integer&gt;,
 * message=&lt;text&gt;, and discrete outcomes use outcome=&lt;token&gt;
 * (started|stopped|already-running|already-stopped|unknown|disabled|
 * exists).
 * Reseed replies immediately with started, already-running or disabled;
 * it never waits for bootstrap completion.
 * TORRENT-DETAIL accepts an optional trailing comment page
 * (`[offset] [limit]`, offset 0..255, limit 1..16). Without arguments,
 * it returns the newest page supported by existing clients.
 */
namespace i2p
{
namespace tui
{
	/*
	 * Framing invariants shared by the daemon and the console.
	 *
	 * A request is exactly one line; a response is a header line followed
	 * by exactly `payload-size` bytes. There are no request ids and no
	 * pipelining, so a receiver must consume the declared payload before
	 * it can read the next header. The header bounds are inclusive (4096
	 * bytes for a request, 128 bytes for a response header), and the 256
	 * KiB payload ceiling is what makes the `uint32_t` conversion of a
	 * parsed length safe in ParseResponseHeader.
	 *
	 * Every constant below is the wire contract, mirrored by
	 * docs/tui-ipc.md. A producer must clamp to them before serializing
	 * because the receiver rejects an oversized frame instead of
	 * truncating it; a limit is a ceiling for one response, never an
	 * invitation to emit a full page of every collection in a single
	 * message.
	 */
	inline constexpr std::string_view PROTOCOL_NAME = "I2PDTUI";
	inline constexpr uint32_t PROTOCOL_VERSION = 1;

	// Requests are single lines. A malicious client cannot make the daemon
	// buffer without bound: the accumulator is bounded by
	// MAX_REQUEST_LINE.
	inline constexpr size_t MAX_REQUEST_LINE = 4096;
	inline constexpr size_t MAX_RESPONSE_PAYLOAD = 256 * 1024;
	inline constexpr size_t MAX_RESEED_EXPORT = 63 * 1024;
	inline constexpr size_t MAX_FIELD_NAME = 64;
	inline constexpr size_t MAX_LOG_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_PEER_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_CONNECTION_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_NETDB_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_ADDRESS_BOOK_RECORDS_PER_REQUEST = 200;
	// Address-book subscription URLs are capped by the address book
	// itself; the protocol refuses to page beyond that fixed bound.
	inline constexpr size_t MAX_SUBSCRIPTION_RECORDS_PER_REQUEST = 16;
	inline constexpr size_t MAX_BLOCKLIST_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_SYBIL_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_SUBSCRIPTION_URL_LENGTH = 512;
	inline constexpr size_t MAX_ROUTER_HASH_TEXT_LENGTH = 64; // base64 of a 32-byte hash
	// A configured tunnel service name is printable, whitespace-free text.
	// The bound matches ClientContext::I2P_TUNNEL_SERVICE_NAME_MAX_LENGTH
	// so a name the client context can never hold is also rejected at the
	// wire.
	inline constexpr size_t MAX_TUNNEL_SERVICE_NAME_LENGTH = 64;
	// Address-book administration: a stored name is bounded by the address
	// book, an added/replaced name additionally has to be a host label,
	// and a destination is one full base64 identity.
	inline constexpr size_t MAX_ADDRESS_NAME_LENGTH = 255;
	inline constexpr size_t MAX_ADDRESS_ADD_NAME_LENGTH = 67;
	inline constexpr size_t MAX_ADDRESS_DESTINATION_LENGTH = 1024;
	inline constexpr size_t MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_TUNNEL_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_SERVICE_RECORDS_PER_REQUEST = 200;

	// Bounds shared with TorrentsComments. The engine performs the same
	// checks as defense in depth; the wire parser validates them before
	// dispatch.
	inline constexpr size_t MAX_TORRENT_COMMENT_OWNER_UNITS = 32;
	inline constexpr size_t MAX_TORRENT_COMMENT_TEXT_UNITS = 512;
	inline constexpr uint64_t MAX_TORRENT_COMMENT_ID = static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) - 1;

	namespace detail
	{
		using i2p::utf8::Utf8Scalar;
		using i2p::utf8::DecodeUtf8Scalar;
		using i2p::utf8::IsUnsafeControl;
		inline bool IsSafeUtf8Text (std::string_view text) noexcept
		{
			for (size_t offset = 0; offset < text.size ();)
			{
				const auto scalar = DecodeUtf8Scalar (text, offset);
				if (!scalar.valid || IsUnsafeControl (scalar.codePoint)) return false;
				offset += scalar.length;
			}
			return true;
		}

		// Validate one display text and count UTF-16 code units, matching
		// the engine comment bounds without depending on libi2pd_client.
		inline std::optional<size_t> SafeUtf16Units (std::string_view text, size_t maximum) noexcept
		{
			size_t units = 0;
			for (size_t offset = 0; offset < text.size ();)
			{
				const auto scalar = DecodeUtf8Scalar (text, offset);
				if (!scalar.valid || IsUnsafeControl (scalar.codePoint)) return std::nullopt;
				units += scalar.codePoint >= 0x10000 ? 2 : 1;
				if (units > maximum) return std::nullopt;
				offset += scalar.length;
			}
			return units;
		}

		// Replace unsafe controls with spaces, invalid bytes with U+FFFD and
		// stop on a scalar boundary at an optional byte budget.
		inline std::string SafeDisplayText (std::string_view text, size_t maxBytes = 0)
		{
			constexpr std::string_view replacement = "\xEF\xBF\xBD";
			std::string result;
			result.reserve (maxBytes ? std::min (text.size (), maxBytes) : text.size ());
			for (size_t offset = 0; offset < text.size ();)
			{
				const auto scalar = DecodeUtf8Scalar (text, offset);
				if (!scalar.valid)
				{
					if (maxBytes && result.size () + replacement.size () > maxBytes) break;
					result.append (replacement);
					++offset;
					continue;
				}
				if (IsUnsafeControl (scalar.codePoint))
				{
					if (maxBytes && result.size () + 1 > maxBytes) break;
					result.push_back (' ');
				}
				else
				{
					if (maxBytes && result.size () + scalar.length > maxBytes) break;
					result.append (text.substr (offset, scalar.length));
				}
				offset += scalar.length;
			}
			return result;
		}
	}

	/// Copy one public service field for pipe-delimited TUI/JNI rows.
	/// Bound before allocating and never split a valid UTF-8 scalar.
	/// Invalid UTF-8 becomes U+FFFD; controls, C1 and '|' become spaces.
	inline std::string ServiceField (std::string_view text)
	{
		std::string field = detail::SafeDisplayText (text, 256);
		for (auto & ch : field)
			if (ch == '|') ch = ' ';
		return field;
	}

	/// A preview authorizes changes to these exact labels. A display
	/// substitution that is safe for inventory would authorize an alias.
	inline bool IsReviewableTunnelName (std::string_view name) noexcept
	{
		if (name.size () > MAX_TUNNEL_SERVICE_NAME_LENGTH || name.find_first_not_of (' ') == name.npos
			|| name.find ('|') != name.npos)
			return false;
		for (size_t offset = 0; offset < name.size ();)
		{
			const auto scalar = detail::DecodeUtf8Scalar (name, offset);
			if (!scalar.valid || detail::IsUnsafeControl (scalar.codePoint)
				|| i2p::utf8::IsLineSeparator (scalar.codePoint)
				|| i2p::utf8::IsDirectionalOrFormatControl (scalar.codePoint))
				return false;
			offset += scalar.length;
		}
		return true;
	}

	inline constexpr size_t MAX_TORRENT_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_TORRENT_FILE_RECORDS_PER_REQUEST = 1000;
	inline constexpr size_t MAX_TORRENT_PEER_RECORDS_PER_REQUEST = 200;
	inline constexpr size_t MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST = 100;
	// One TORRENT-DETAIL response emits at most this many comment records
	// even though a torrent retains up to MAX_COMMENT_COUNT (256) records,
	// of which at most MAX_COMMENT_HIDDEN_COUNT (64) are hidden. Clients
	// page with the optional `[offset] [limit]` arguments instead of the
	// daemon growing the single-response bound. The offset bound is the
	// highest record index the retained store can have.
	inline constexpr size_t MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST = 16;
	inline constexpr size_t MAX_TORRENT_COMMENT_OFFSET = 255;
	inline constexpr size_t MAX_TORRENT_ARGUMENT_LENGTH = 2048;
	// Creation bounds mirror the torrent engine (MAX_PIECE_LENGTH and the
	// metainfo comment/created-by byte limits) without depending on
	// libi2pd_client from this shared protocol header.
	inline constexpr uint64_t MAX_TORRENT_CREATE_PIECE_LENGTH = 64ULL * 1024 * 1024;
	inline constexpr size_t MAX_TORRENT_CREATE_COMMENT_BYTES = 1024;
	inline constexpr size_t MAX_TORRENT_CREATE_CREATED_BY_BYTES = 255;
	inline constexpr size_t MAX_TORRENT_CREATE_COMMENT_HEX_LENGTH = MAX_TORRENT_CREATE_COMMENT_BYTES * 2;
	inline constexpr size_t MAX_TORRENT_CREATE_CREATED_BY_HEX_LENGTH = MAX_TORRENT_CREATE_CREATED_BY_BYTES * 2;
	// TORRENT-CREATE-V3 web seed token bounds mirror the engine
	// IsValidTorrentCreationWebSeeds contract; the engine validates URL
	// syntax, uniqueness and the raw 16 KiB url-list cap.
	inline constexpr size_t MAX_TORRENT_CREATE_WEB_SEEDS = 32;
	inline constexpr size_t MAX_TORRENT_CREATE_WEB_SEED_LENGTH = 2048;
	// CONFIG returns an allowlisted, typed snapshot. Both the number of
	// options and each string value are bounded so a misconfigured router
	// cannot turn the snapshot into an unbounded response.
	inline constexpr size_t MAX_CONFIG_RECORDS_PER_REQUEST = 128;
	inline constexpr size_t MAX_CONFIG_VALUE_LENGTH = 512;
	inline constexpr size_t MAX_CONFIG_KEY_LENGTH = 64;
	inline constexpr size_t MAX_CONFIG_PREVIEW_TICKETS = 32;
	inline constexpr uint32_t CONFIG_PREVIEW_TICKET_TTL_SECONDS = 30;
	// Maximum ADMIN LOGLEVEL token length only. Other ADMIN operands use
	// their own typed bounds: subscription URLs 512, address destinations
	// 1024, managed tunnel profile records 1024, tunnel service names 64.
	inline constexpr size_t MAX_ADMIN_ARGUMENT_LENGTH = 16;
	inline constexpr size_t MAX_ADMIN_BANDWIDTH_TOKEN_LENGTH = 1;

	enum class AdminShutdownMode : uint8_t
	{
		Graceful = 0,
		Immediate,
		Cancel
	};

	// IDENTITY-ART response bounds: fixed 11x19 ASCII lines and a
	// bounded frame payload well below MAX_RESPONSE_PAYLOAD.
	inline constexpr size_t IDENTITY_ART_LINE_COUNT = 11;
	inline constexpr size_t IDENTITY_ART_LINE_COLUMNS = 19;
	inline constexpr size_t IDENTITY_ART_MAX_RENDERED_BYTES = 4096;
	inline constexpr size_t IDENTITY_ART_MAX_RESPONSE_BYTES = 8 * 1024;
	inline constexpr size_t IDENTITY_ART_PREFIX_COLUMNS = 2;
	inline constexpr size_t IDENTITY_ART_REQUIRED_COLUMNS = IDENTITY_ART_PREFIX_COLUMNS + IDENTITY_ART_LINE_COLUMNS;
	inline constexpr size_t IDENTITY_ART_CHROME_ROWS = 4; // title, identity, note, hint
	static_assert (IDENTITY_ART_MAX_RENDERED_BYTES <= IDENTITY_ART_MAX_RESPONSE_BYTES,
		"RandomArt output must fit the response payload bound");
	static_assert (IDENTITY_ART_MAX_RESPONSE_BYTES < MAX_RESPONSE_PAYLOAD,
		"identity art response must fit the protocol payload ceiling");

	// IDENTITY-ICON response bounds: fixed 3x3 patch rows with at most
	// seven quarter-grid vertices each and a bounded frame payload below
	// MAX_RESPONSE_PAYLOAD. The geometry is derived by the daemon from the
	// native renderer; clients only validate and draw the resolved paths.
	inline constexpr int32_t IDENTITY_ICON_MIN_SIZE = 16;
	inline constexpr int32_t IDENTITY_ICON_MAX_SIZE = 512;
	inline constexpr int32_t IDENTITY_ICON_SIZE = 128;
	inline constexpr size_t IDENTITY_ICON_PATCH_COUNT = 9;
	inline constexpr size_t IDENTITY_ICON_MAX_VERTICES = 7;
	inline constexpr uint8_t IDENTITY_ICON_MAX_COORDINATE = 4;
	inline constexpr size_t IDENTITY_ICON_MAX_RESPONSE_BYTES = 8 * 1024;
	inline constexpr size_t IDENTITY_ICON_REQUIRED_FIELDS = 6;
	inline constexpr size_t IDENTITY_ICON_MIN_FIELDS = IDENTITY_ICON_REQUIRED_FIELDS + IDENTITY_ICON_PATCH_COUNT;
	inline constexpr size_t IDENTITY_ICON_MAX_FIELDS = IDENTITY_ICON_MIN_FIELDS + 1;
	static_assert (IDENTITY_ICON_MAX_RESPONSE_BYTES < MAX_RESPONSE_PAYLOAD,
		"identity icon response must fit the protocol payload ceiling");
	static_assert (IDENTITY_ICON_SIZE >= IDENTITY_ICON_MIN_SIZE && IDENTITY_ICON_SIZE <= IDENTITY_ICON_MAX_SIZE,
		"identity icon size must be inside the clamped range");

	/// Public identity subjects accepted by IDENTITY-ART/IDENTITY-ICON.
	enum class IdentityArtSubject : uint8_t
	{
		Router = 0,
		Service
	};

	inline std::string_view IdentityArtSubjectName (IdentityArtSubject subject) noexcept
	{
		return subject == IdentityArtSubject::Router ? "router" : "service";
	}

	/// Only public server tunnel kinds publish a destination identity.
	inline bool IsPublicIdentityArtServiceKind (std::string_view kind) noexcept
	{
		return kind == "server" || kind == "http" || kind == "irc" || kind == "httpbidirserver" || kind == "udpserver"
			|| kind == "streamrserver";
	}

	/// Closed set of built-in client services addressable by ADMIN SERVICE-SET.
	/// Runtime state is ephemeral until restart and never rewrites configuration.
	enum class AdminServiceId : uint8_t
	{
		Sam = 0,
		Bob,
		I2CP,
		I2PControl
	};

	inline std::string_view AdminServiceName (AdminServiceId service) noexcept
	{
		switch (service)
		{
		case AdminServiceId::Sam: return "sam";
		case AdminServiceId::Bob: return "bob";
		case AdminServiceId::I2CP: return "i2cp";
		case AdminServiceId::I2PControl: return "i2pcontrol";
		default: return "";
		}
	}

	inline std::optional<AdminServiceId> ParseAdminServiceId (std::string_view value) noexcept
	{
		if (value == "sam") return AdminServiceId::Sam;
		if (value == "bob") return AdminServiceId::Bob;
		if (value == "i2cp") return AdminServiceId::I2CP;
		if (value == "i2pcontrol") return AdminServiceId::I2PControl;
		return std::nullopt;
	}

	struct RuntimeServiceRow
	{
		std::string id;
		bool running;
		bool configured;
	};

	// SERVICES has a bounded runtime inventory separate from both the
	// proxy rows and the ticket-bearing tunnel page. Never synthesize a
	// configured state or a writable row from a truncated inventory.
	inline std::vector<RuntimeServiceRow> ParseRuntimeServices (std::string_view payload)
	{
		std::vector<RuntimeServiceRow> rows;
		bool complete = false;
		constexpr std::string_view prefix = "runtime.service=";
		while (!payload.empty ())
		{
			const auto end = payload.find ('\n');
			auto line = payload.substr (0, end);
			payload.remove_prefix (end == payload.npos ? payload.size () : end + 1);
			if (line.starts_with ("runtime.service.count="))
			{
				if (complete || line != "runtime.service.count=4") return { };
				complete = true;
				continue;
			}
			if (!line.starts_with (prefix)) continue;
			line.remove_prefix (prefix.size ());
			const auto split = line.find ('|');
			const auto id = line.substr (0, split);
			if (split == line.npos || !ParseAdminServiceId (id) || line.size () != split + 4
				|| line[split + 2] != '|' || (line[split + 1] != '0' && line[split + 1] != '1')
				|| (line.back () != '0' && line.back () != '1')
				|| std::ranges::find (rows, id, &RuntimeServiceRow::id) != rows.end ())
				return { };
			rows.push_back ({ std::string (id), line[split + 1] == '1', line.back () == '1' });
		}
		if (!complete || rows.size () != 4) return { };
		return rows;
	}

	enum class RequestType
	{
		State,
		Progress,
		Peers,
		Connections,
		Tunnels,
		NetDb,
		NetDbBanStatus,
		NetDbRouters,
		NetDbLeaseSets,
		Destinations,
		Services,
		IdentityArt,
		IdentityIcon,
		Logs,
		Config, // bounded, typed snapshot of allowlisted options
		ConfigPreview, // validate one live or restart option without writing
		AdminTransit,
		AdminOnline,
		AdminLogReopen,
		AdminLogLevel,
		AdminLogWindow,
		LogWindows,
		AdminReseed,
		AdminCancelReseed,
		AdminExportReseed,
		AdminHttpAccountsReload,
		AdminSamAccountsReload,
		AdminServiceSet,
		AdminSybilRun,
		AdminBlocklistReload,
		AccessList,
		AccessPrepare,
		AdminAccess,
		AdminSetFamily,
		AdminPeerTest,
		NetworkPolicy,
		AdminNetworkPolicy,
		AdminShutdown,
		AdminRestart,
		AdminReloadTunnels,
		TunnelInventory,
		PoolList,
		AdminPoolPreview,
		AdminPoolApply,
		AdminHTTPAgent,
		AdminHTTPGzip,
		AdminListenerTLSPreview,
		AdminListenerTLSApply,
		TunnelCertificate,
		TunnelOffline,
		AdminTunnelSet,
		AdminTunnelBatch,
		AdminSaveTunnel,
		AdminRetireTunnel,
		TunnelProfile,
		AdminPreviewTunnels,
		AdminApplyTunnels,
		TunnelReport,
		AdminBandwidth,
		AdminShare,
		AdminConfigApply,
		AdminTunnelStart,
		AdminTunnelStop,
		AdminAddressAdd,
		AdminAddressReplace,
		AdminAddressRemove,
		AdminAddressBlock,
		AdminAddressUnblock,
		AdminNetDbBan,
		AdminNetDbUnban,
		AdminAddressSubAdd,
		AdminAddressSubRemove,
		AddressBook,
		AddressBookBlocked,
		AddressConflicts,
		Trust,
		HostsBegin,
		HostsPart,
		HostsExport,
		HostsRead,
		HostsCancel,
		AdminHostsApply,
		AddressPending,
		AddressChoices,
		AddressFind,
		AddressAliases,
		AddressNote,
		AdminAddressNote,
		AdminPrivateBinding,
		AdminAddressReview,
		AdminAddressChoice,
		AdminAddressConflict,
		AddressBookSubscriptions,
		Blocklist,
		Sybil,
		Ping,
		Quit,
		Torrents,
		TorrentDetail,
		TorrentStart,
		TorrentStop,
		TorrentPause,
		TorrentResume,
		TorrentReannounce,
		TorrentRecheck,
		TorrentRemove,
		TorrentRemoveAll,
		TorrentBatch,
		TorrentStartAll,
		TorrentStopAll,
		TorrentReannounceAll,
		TorrentAddTracker,
		TorrentRemoveTracker,
		TorrentEditTracker,
		TorrentCreate,
		TorrentCreateV1,
		TorrentCreateV2,
		TorrentCreateV3,
		TorrentCreateCancel,
		TorrentCommentsEnable,
		TorrentCommentAdd,
		TorrentCommentHide,
		TorrentCommentUnhide,
		TorrentFilePriority,
		TorrentSetComment,
		TorrentSetCreatedBy,
		TorrentAddMagnet,
		TorrentAddFile,
		TorrentSession,
		TorrentLimits,
		TorrentStartup,
		TorrentInbox,
		TorrentCatalog,
		TorrentIdle,
		TorrentFetch,
		TorrentFetchCancel,
		TorrentFetchConfirm,
		TorrentPage,
		TorrentPolicy,
		TorrentFileSet,
		TorrentDht,
		TorrentTunnels,
		ApplicationRoute
	};

	struct Request
	{
		RequestType type;
		std::optional<i2p::app::ApplicationRoute> route { };
		uint64_t after = 0; // LOGS: last sequence seen by the client
		// Record count for LOGS/PEERS/CONNECTIONS/NETDB-*/ADDRESSBOOK,
		// ADDRESS-CONFLICTS and TORRENTS.
		uint32_t limit = 0;
		uint32_t tunnelIndex = 0; // TORRENT-*: index into the sorted tunnel snapshot
		uint32_t pageOffset = 0;
		std::vector<std::pair<uint32_t, uint32_t>> filePriorities { };
		bool fileFolder = false;
		uint32_t trackerSlot = 0, trackerTier = 0;
		bool trackerPrimary = false, trackerDelete = false;
		uint64_t pageRevision = 0, listCursor = 0;
		std::string listOrder { }, listFilter { };
		std::vector<uint32_t> magnetSlots { };
		bool listDescending = false;
		std::vector<int> selected { };
		uint32_t downloadKiB = 0, uploadKiB = 0, uploadSlots = 0;
		uint32_t peerCeiling = 0;
		bool persistLimits = false;
		int torrentId = 0; // TORRENT-*: engine-assigned torrent id
		// Both removal forms use an optional "if-revision N" guard
		// followed by the independent, case-sensitive "files" opt-in.
		bool deleteFiles = false;
		// ADMIN TRANSIT/ONLINE/SERVICE-SET: requested state.
		// ADMIN ADDRESS-CONFLICT-ADOPT/KEEP: true adopts, false keeps.
		bool enabled = false;
		AdminShutdownMode shutdownMode = AdminShutdownMode::Graceful; // ADMIN SHUTDOWN
		AdminServiceId adminService = AdminServiceId::Sam; // ADMIN SERVICE-SET
		// IDENTITY-ART/IDENTITY-ICON public identity subject.
		IdentityArtSubject identityArtSubject = IdentityArtSubject::Router;
		// ADMIN BANDWIDTH: ASCII class; ADMIN SHARE: percent;
		// ADMIN LOGLEVEL: zero-based index into the fixed level table.
		uint32_t adminValue = 0;
		// Command-specific bounded operand (e.g. names, hashes, service names,
		// tickets, subscription URLs, torrent arguments).
		std::string argument;
		// e.g. ADMIN ADDRESS-ADD/ADDRESS-REPLACE: full base64 identity.
		// ADMIN ADDRESS-CONFLICT-*: name in argument and canonical
		// 52-character offered label in argument2.
		// CONFIG-PREVIEW: key in argument and value in argument2.
		std::string argument2;
		// TORRENT-DETAIL: first retained comment record to emit (0..255) and
		// the page size (1..16). The defaults reproduce the paging-free
		// response every existing client already understands.
		uint32_t commentOffset = 0;
		uint32_t commentLimit = static_cast<uint32_t> (MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
		uint32_t createPieceLength = 0;
		bool createPrivate = false;
		std::vector<std::vector<std::string>> createTrackers;
		// TORRENT-CREATE-V2/V3 decoded UTF-8 metadata; empty means absent.
		std::string createComment;
		std::string createCreatedBy;
		// TORRENT-CREATE-V3 structurally bounded web seed candidates; the
		// engine validates I2P HTTP authority, uniqueness and privacy.
		std::vector<std::string> createWebSeeds;
	};

	enum class ErrorCode : uint32_t
	{
		None = 0,
		MalformedRequest = 1,
		UnsupportedVersion = 2,
		UnknownCommand = 3,
		BadArgument = 4,
		ResponseTooLarge = 5,
		Internal = 6
	};

	inline std::string_view ErrorCodeName (ErrorCode code)
	{
		switch (code)
		{
		case ErrorCode::None: return "none";
		case ErrorCode::MalformedRequest: return "malformed-request";
		case ErrorCode::UnsupportedVersion: return "unsupported-version";
		case ErrorCode::UnknownCommand: return "unknown-command";
		case ErrorCode::BadArgument: return "bad-argument";
		case ErrorCode::ResponseTooLarge: return "response-too-large";
		case ErrorCode::Internal: return "internal";
		default: return "unknown";
		}
	}

	struct ProtocolError
	{
		ErrorCode code;
		std::string_view message;
	};

	enum class ResponseStatus
	{
		Ok,
		Error
	};

	struct ResponseHeader
	{
		ResponseStatus status;
		uint32_t payloadSize;
		ErrorCode errorCode;
	};

	/// Tickets are generation identifiers, never names or paths.
	inline bool TunnelTicket (std::string_view text)
	{
		return text.size () == 32 && text.find_first_not_of ("0123456789abcdef") == text.npos;
	}

	/// A configuration preview ticket is a one-time random identifier.
	/// Only the live daemon may issue and consume it.
	inline bool ConfigTicket (std::string_view text)
	{
		return TunnelTicket (text);
	}

	/// The built-in proxy alias only authorizes a fresh review.
	inline bool HTTPCompressionOperand (std::string_view text)
	{
		if (text == "main") return true;
		if (text.starts_with ("on:"))
			text.remove_prefix (3);
		else if (text.starts_with ("off:"))
			text.remove_prefix (4);
		return TunnelTicket (text);
	}

	/// The original browser identity is read-only legacy state.
	/// A write chooses one safe route profile on one reviewed proxy.
	struct HTTPAgent
	{
		std::string_view ticket, first, second;

		static bool Selectable (std::string_view token)
		{
			return token == "anonymous" || token == "browser" || token == "omit";
		}

		/// Views borrow the whole input through submission or display.
		static std::optional<HTTPAgent> Parse (std::string_view input, bool report = false)
		{
			if (!report && (input == "main" || TunnelTicket (input))) return HTTPAgent { input, { }, { } };
			const char delimiter = report ? '|' : ':';
			if (input.size () < 39 || input.size () > 52 || !TunnelTicket (input.substr (0, 32))
				|| input[32] != delimiter)
				return { };
			const auto split = input.find (delimiter, 33);
			if (split == input.npos) return { };
			HTTPAgent item { input.substr (0, 32), input.substr (33, split - 33), input.substr (split + 1) };
			if (report)
			{
				if ((!Selectable (item.first) && item.first != "original")
					|| (!Selectable (item.second) && item.second != "original"))
					return { };
			}
			else if ((item.first != "i2p" && item.first != "exit") || !Selectable (item.second))
				return { };
			return item;
		}
	};

	/// Views borrow the original response through display only.
	struct HTTPGzipReport
	{
		std::string_view ticket, plain, encoded;
		bool enabled;
		static std::optional<HTTPGzipReport> Parse (std::string_view text)
		{
			if (text.size () < 38 || text.size () > 76 || !TunnelTicket (text.substr (0, 32)) || text[32] != '|'
				|| text[34] != '|' || (text[33] != '0' && text[33] != '1'))
				return { };
			const auto split = text.find ('|', 35);
			if (split == text.npos) return { };
			const auto plainBytes = text.substr (35, split - 35), encodedBytes = text.substr (split + 1);
			uint64_t bytes { };
			if (!i2p::util::ReadCanonicalDecimal (plainBytes, bytes)
				|| !i2p::util::ReadCanonicalDecimal (encodedBytes, bytes))
				return { };
			return HTTPGzipReport { text.substr (0, 32), plainBytes, encodedBytes, text[33] == '1' };
		}
	};

	/// Parse a view ticket and six comma-separated values. Mirror
	/// the core limits here without linking the TUI to router code.
	struct PoolEdit
	{
		std::string_view ticket;
		std::array<int, 6> values { };
		static std::optional<PoolEdit> Parse (std::string_view input)
		{
			PoolEdit result;
			if (input.size () < 44 || input.size () > 48 || input[32] != ':') return { };
			result.ticket = input.substr (0, 32);
			if (!TunnelTicket (result.ticket)) return { };
			input.remove_prefix (33);
			for (size_t i = 0; i < result.values.size (); ++i)
			{
				const auto end = input.find (',');
				if ((end == input.npos) != (i == 5)) return { };
				const auto field = input.substr (0, end);
				if (field.size () > 2 || !i2p::util::ReadCanonicalDecimal (field, result.values[i])) return { };
				if (end != input.npos) input.remove_prefix (end + 1);
			}
			const auto & [in, out, vi, vo, qi, qo] = result.values;
			if (in < 1 || in > 7 || out < 1 || out > 8 || in + vi < 1 || in + vi > 7 || out + vo < 1 || out + vo > 8
				|| qi < 1 || qi > 16 || qo < 1 || qo > 16)
				return { };
			return result;
		}
	};

	/// Borrow a single bounded operand for immediate submission.
	struct TunnelBatch
	{
		std::string_view action;
		std::array<std::string_view, 16> tickets { };
		size_t count = 0;

		static std::optional<TunnelBatch> Parse (std::string_view input)
		{
			TunnelBatch result;
			const auto colon = input.find (':');
			if (colon == input.npos || input.size () > 535) return { };
			result.action = input.substr (0, colon);
			if (result.action != "start" && result.action != "stop" && result.action != "restart") return { };
			input.remove_prefix (colon + 1);
			for (;;)
			{
				const auto comma = input.find (',');
				const auto ticket = input.substr (0, comma);
				if (!TunnelTicket (ticket) || result.count == result.tickets.size ()) return { };
				for (size_t i = 0; i < result.count; ++i)
					if (result.tickets[i] == ticket) return { };
				result.tickets[result.count++] = ticket;
				if (comma == input.npos) return result;
				input.remove_prefix (comma + 1);
			}
		}
	};

	/// Local review state. Each IPC request still carries at most
	/// 16 tickets. Sort by UDP group before choosing page breaks.
	struct ServiceReview
	{
		static constexpr size_t Limit = 64;
		std::string results;

		/// Return the exclusive end of the next page, or the cursor
		/// if an oversized group cannot be submitted as a unit.
		template <typename Rows, typename Group> size_t End (const Rows & rows, Group group) const
		{
			if (rows.size () > Limit || results.size () >= rows.size ()) return results.size ();
			size_t end = std::min (rows.size (), results.size () + 16);
			if (end < rows.size () && !group (rows[end]).empty ())
				while (end > results.size () && group (rows[end - 1]) == group (rows[end])) --end;
			return end;
		}

		/// Never replay an ambiguous page. Preserve earlier outcomes
		/// and distinguish unknown entries from unsent successors.
		bool Record (size_t total, size_t end, std::string_view reply)
		{
			if (total > Limit || end > total || end <= results.size () || end - results.size () > 16) return false;
			if (reply.size () != end - results.size () || reply.find_first_not_of ("asf") != reply.npos)
			{
				results.resize (end, reply == "accepted" ? 'p' : 'u');
				results.resize (total, 'n');
				return false;
			}
			results.append (reply);
			return true;
		}
	};

	/// Bounded profile lookup accepts a service label, never a path.
	inline bool ManagedLabel (std::string_view name)
	{
		return !name.empty () && name.size () <= 64
			&& name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == name.npos;
	}

	/// Validate control framing before copying into the queue. The
	/// client owner also checks every typed field and the revision.
	inline bool ManagedRecord (std::string_view text)
	{
		if (text.starts_with ("v4|")) return i2p::client::ManagedIdlePolicy::Parse (text).has_value ();
		if (text.starts_with ("v3|")) return i2p::client::ManagedServerPolicy::Parse (text).has_value ();
		const auto separators = std::count (text.begin (), text.end (), '|');
		return ((text.starts_with ("v1|") && separators == 9) || (text.starts_with ("v2|") && separators == 16))
			&& text.size () <= 256 && !text.ends_with ('|') && text.find ("||") == text.npos
			&& text.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.|")
			== text.npos;
	}

	/// Accepted client inventory labels. Server rows carry quotas.
	inline bool ClientDemand (std::string_view kind, std::string_view token)
	{
		return (kind == "client" || kind == "ircclient" || kind == "tlsclient" || kind == "tlsircclient"
				   || kind == "httpproxy" || kind == "connectclient" || kind == "socksproxy" || kind == "socksirc")
			&& (token == "active" || token == "reduced" || token == "suspended");
	}

	/// Recognize a bare v1 topic before adding URI syntax.
	/// The engine independently decodes the resulting magnet.
	constexpr bool IsBareInfoHash (std::string_view text)
	{
		if (text.size () == 40) return text.find_first_not_of ("0123456789abcdefABCDEF") == text.npos;
		return text.size () == 32
			&& text.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ234567") == text.npos;
	}

	namespace detail
	{
		inline i2p::expected<uint64_t, ProtocolError> ParseUnsigned (std::string_view text)
		{
			if (text.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "empty numeric argument" });
			uint64_t value = 0;
			if (!i2p::util::ReadDecimal (text, value))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid numeric argument" });
			return value;
		}

		inline i2p::expected<uint32_t, ProtocolError> ParseVersion (std::string_view & rest)
		{
			const auto space = rest.find (' ');
			if (space == std::string_view::npos)
				return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "missing command" });
			auto version = ParseUnsigned (rest.substr (0, space));
			if (!version)
				return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "invalid protocol version" });
			rest.remove_prefix (space + 1);
			if (*version != PROTOCOL_VERSION)
				return i2p::unexpected (
					ProtocolError { ErrorCode::UnsupportedVersion, "unsupported protocol version" });
			return static_cast<uint32_t> (*version);
		}

		inline std::string_view NextToken (std::string_view & rest)
		{
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			const auto space = rest.find (' ');
			if (space == std::string_view::npos)
			{
				auto token = rest;
				rest = { };
				return token;
			}
			auto token = rest.substr (0, space);
			rest.remove_prefix (space + 1);
			return token;
		}

		inline i2p::expected<uint32_t, ProtocolError> ParseIndex (std::string_view text)
		{
			auto value = ParseUnsigned (text);
			if (!value) return i2p::unexpected (value.error ());
			if (*value > std::numeric_limits<uint32_t>::max ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "index out of range" });
			return static_cast<uint32_t> (*value);
		}

		inline i2p::expected<int, ProtocolError> ParseTorrentId (std::string_view text)
		{
			auto value = ParseUnsigned (text);
			if (!value) return i2p::unexpected (value.error ());
			if (!*value || *value > static_cast<uint64_t> (std::numeric_limits<int>::max ()))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "torrent id out of range" });
			return static_cast<int> (*value);
		}

		inline i2p::expected<uint32_t, ProtocolError> ParseLimit (std::string_view text, uint32_t maximum)
		{
			auto value = ParseUnsigned (text);
			if (!value) return i2p::unexpected (value.error ());
			if (!*value) return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "limit must be positive" });
			return static_cast<uint32_t> (std::min<uint64_t> (*value, maximum));
		}

		// Consumes the rest of the request as one bounded argument. This is
		// used for magnets and paths, where spaces are part of the value.
		inline i2p::expected<std::string, ProtocolError> ParseRestOfLine (std::string_view rest)
		{
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			if (rest.empty ()) return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing argument" });
			if (rest.size () > MAX_TORRENT_ARGUMENT_LENGTH)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "argument too long" });
			if (rest.find ('\0') != std::string_view::npos || rest.find ('\r') != std::string_view::npos
				|| rest.find ('\n') != std::string_view::npos)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid argument character" });
			if (!IsSafeUtf8Text (rest))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid argument character" });
			return std::string (rest);
		}

		inline std::optional<ProtocolError> RejectTrailing (std::string_view rest)
		{
			while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
			if (!rest.empty ()) return ProtocolError { ErrorCode::BadArgument, "unexpected trailing arguments" };
			return std::nullopt;
		}

		// Mirrors IsValidTorrentMetaText without linking libi2pd_client.
		// Tab and LF are accepted; other C0, DEL, C1 and malformed UTF-8
		// are refused. The engine validates the decoded string again.
		inline bool IsValidMetainfoText (std::string_view text, size_t maxBytes) noexcept
		{
			if (text.size () > maxBytes) return false;
			for (size_t offset = 0; offset < text.size ();)
			{
				const auto scalar = DecodeUtf8Scalar (text, offset);
				if (!scalar.valid) return false;
				const auto cp = scalar.codePoint;
				if (cp < 0x20 && cp != '\t' && cp != '\n') return false;
				if (cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) return false;
				offset += scalar.length;
			}
			return true;
		}

		// Strict lowercase even-length hex of validated UTF-8 metadata.
		// The exact "-" token encodes absence; no error echoes the token.
		inline i2p::expected<std::string, ProtocolError> DecodeMetainfoHex (std::string_view token, size_t maxBytes)
		{
			const auto invalid = []
			{ return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid creation metadata" }); };
			if (token == "-") return std::string { };
			if (token.empty () || token.size () % 2 || token.size () > maxBytes * 2) return invalid ();
			auto hex = [] (char ch) -> int
			{
				if (ch >= '0' && ch <= '9') return ch - '0';
				if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
				return -1;
			};
			std::string decoded;
			decoded.reserve (token.size () / 2);
			for (size_t i = 0; i < token.size (); i += 2)
			{
				const auto high = hex (token[i]), low = hex (token[i + 1]);
				if (high < 0 || low < 0) return invalid ();
				decoded.push_back (static_cast<char> ((high << 4) | low));
			}
			if (!IsValidMetainfoText (decoded, maxBytes)) return invalid ();
			return decoded;
		}

		inline bool IsAdminLogLevel (std::string_view value)
		{
			return value == "none" || value == "critical" || value == "error" || value == "warn" || value == "info"
				|| value == "debug";
		}

		inline std::optional<uint32_t> AdminLogLevelIndex (std::string_view value)
		{
			if (value == "none") return 0;
			if (value == "critical") return 1;
			if (value == "error") return 2;
			if (value == "warn") return 3;
			if (value == "info") return 4;
			if (value == "debug") return 5;
			return std::nullopt;
		}

		// Only the router's documented bandwidth classes are accepted. The
		// token is an exact one-byte capability letter; ranges, suffixes and
		// free-form configuration values are deliberately not expressible.
		inline bool IsAdminBandwidthToken (std::string_view value)
		{
			if (value.size () != MAX_ADMIN_BANDWIDTH_TOKEN_LENGTH) return false;
			switch (value.front ())
			{
			case 'K':
			case 'L':
			case 'M':
			case 'N':
			case 'O':
			case 'P':
			case 'X': return true;
			default: return false;
			}
		}

		inline std::optional<AdminShutdownMode> ParseAdminShutdownMode (std::string_view value)
		{
			if (value == "GRACEFUL") return AdminShutdownMode::Graceful;
			if (value == "IMMEDIATE") return AdminShutdownMode::Immediate;
			if (value == "CANCEL") return AdminShutdownMode::Cancel;
			return std::nullopt;
		}

		inline bool IsSafeAdminText (std::string_view value, size_t maximum)
		{
			if (value.empty () || value.size () > maximum) return false;
			if (!IsSafeUtf8Text (value)) return false;
			for (size_t offset = 0; offset < value.size ();)
			{
				const auto scalar = DecodeUtf8Scalar (value, offset);
				if (!scalar.valid || scalar.codePoint <= 0x20 || scalar.codePoint == 0x7F) return false;
				offset += scalar.length;
			}
			return true;
		}
	}

	enum class ConfigValueKind : uint8_t
	{
		Bool,
		Int,
		UInt16,
		UInt32,
		String
	};

	enum class ConfigValueParser : uint8_t
	{
		Bool,
		SignedInteger,
		UnsignedInteger,
		BandwidthClass,
		LogLevel,
		FamilyName
	};

	enum class ConfigAction : uint8_t
	{
		Live,
		RestartRequired
	};

	/// Compiled allowlist metadata for one configuration option.
	/// The fields are validated by ParseConfigValue and never grant a
	/// generic option writer.
	struct ConfigOptionDescriptor
	{
		const char * name;
		ConfigValueKind kind;
		ConfigValueParser parser;
		ConfigAction action;
		int64_t minimum;
		int64_t maximum;
		size_t maximumLength;
	};

	inline constexpr ConfigOptionDescriptor CONFIG_OPTIONS[] = {
		{ "bandwidth", ConfigValueKind::String, ConfigValueParser::BandwidthClass, ConfigAction::Live, 0, 0, 1 },
		{ "share", ConfigValueKind::Int, ConfigValueParser::SignedInteger, ConfigAction::Live, 0, 100, 0 },
		{ "netid", ConfigValueKind::Int, ConfigValueParser::SignedInteger, ConfigAction::RestartRequired, 0, 255, 0 },
		{ "floodfill", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "notransit", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::Live, 0, 1, 0 },
		{ "nat", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ipv4", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ipv6", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired, 0, 65535,
			0 },
		{ "loglevel", ConfigValueKind::String, ConfigValueParser::LogLevel, ConfigAction::Live, 0, 0, 16 },
		{ "logclftime", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "family", ConfigValueKind::String, ConfigValueParser::FamilyName, ConfigAction::RestartRequired, 0, 0, 32 },
		{ "reservedrange", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "stan", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ntcp2.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ntcp2.published", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ntcp2.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired, 0,
			65535, 0 },
		{ "ssu2.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ssu2.published", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ssu2.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired, 0,
			65535, 0 },
		{ "ssu2.firewalled4", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "ssu2.firewalled6", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "upnp.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "nettime.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "reseed.verify", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "addressbook.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1,
			0 },
		{ "persist.profiles", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "persist.addressbook", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1,
			0 },
		{ "tui.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "limits.transittunnels", ConfigValueKind::UInt32, ConfigValueParser::UnsignedInteger,
			ConfigAction::RestartRequired, 0, 4294967295LL, 0 },
		// Service switches and public listen ports are bounded numbers
		// or booleans; paths, credentials and upstream endpoints stay
		// outside the snapshot.
		{ "httpproxy.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "httpproxy.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired,
			0, 65535, 0 },
		{ "socksproxy.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1,
			0 },
		{ "socksproxy.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired,
			0, 65535, 0 },
		{ "sam.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "sam.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired, 0,
			65535, 0 },
		{ "bob.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "bob.allowgetkeys", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "i2cp.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "i2cp.port", ConfigValueKind::UInt16, ConfigValueParser::UnsignedInteger, ConfigAction::RestartRequired, 0,
			65535, 0 },
		{ "i2pcontrol.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1,
			0 },
		{ "privsep.enabled", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "privsep.log", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "trafficarchive", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1, 0 },
		{ "netdb.adaptiveadmission", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0,
			1, 0 },
		{ "netdb.correctfloodfill", ConfigValueKind::Bool, ConfigValueParser::Bool, ConfigAction::RestartRequired, 0, 1,
			0 },
	};

	inline constexpr size_t CONFIG_OPTION_COUNT = sizeof (CONFIG_OPTIONS) / sizeof (CONFIG_OPTIONS[0]);
	static_assert (
		CONFIG_OPTION_COUNT <= MAX_CONFIG_RECORDS_PER_REQUEST, "TUI configuration allowlist exceeds protocol limit");

	inline std::string_view ConfigTypeName (ConfigValueKind kind) noexcept
	{
		switch (kind)
		{
		case ConfigValueKind::Bool: return "bool";
		case ConfigValueKind::Int: return "int";
		case ConfigValueKind::UInt16: return "uint16";
		case ConfigValueKind::UInt32: return "uint32";
		case ConfigValueKind::String: return "string";
		default: return "string";
		}
	}

	inline std::string_view ConfigActionName (ConfigAction action) noexcept
	{
		return action == ConfigAction::Live ? "live" : "restart-required";
	}

	inline const ConfigOptionDescriptor * FindConfigOption (std::string_view name) noexcept
	{
		for (const auto & option : CONFIG_OPTIONS)
			if (name == option.name) return &option;
		return nullptr;
	}

	/// Parse one allowlisted value with its typed grammar and bounds.
	/// @param option Descriptor from the compiled allowlist.
	/// @param input Nonempty, whitespace-free candidate token.
	/// @param normalized Canonical value for comparison and live apply.
	/// @return true when the value is valid for this option.
	inline bool ParseConfigValue (
		const ConfigOptionDescriptor & option, std::string_view input, std::string & normalized)
	{
		normalized.clear ();
		if (input.empty () || input.size () > MAX_CONFIG_VALUE_LENGTH) return false;
		if (option.maximumLength && input.size () > option.maximumLength) return false;
		for (const auto ch : input)
		{
			const auto byte = static_cast<unsigned char> (ch);
			if (byte <= 0x20 || byte >= 0x7F) return false;
		}
		switch (option.parser)
		{
		case ConfigValueParser::Bool:
			if (input == "1" || input == "true" || input == "on" || input == "yes")
			{
				normalized = "1";
				return true;
			}
			if (input == "0" || input == "false" || input == "off" || input == "no")
			{
				normalized = "0";
				return true;
			}
			return false;
		case ConfigValueParser::SignedInteger:
		{
			int64_t value = 0;
			if (!i2p::util::ReadDecimal (input, value)) return false;
			if (value < option.minimum || value > option.maximum) return false;
			normalized = std::to_string (value);
			return true;
		}
		case ConfigValueParser::UnsignedInteger:
		{
			uint64_t value = 0;
			if (!i2p::util::ReadDecimal (input, value)) return false;
			if (value < static_cast<uint64_t> (option.minimum) || value > static_cast<uint64_t> (option.maximum))
				return false;
			normalized = std::to_string (value);
			return true;
		}
		case ConfigValueParser::BandwidthClass:
			if (input.size () != 1) return false;
			switch (input.front ())
			{
			case 'K':
			case 'L':
			case 'M':
			case 'N':
			case 'O':
			case 'P':
			case 'X': normalized.assign (input); return true;
			default: return false;
			}
		case ConfigValueParser::LogLevel:
			if (input != "none" && input != "critical" && input != "error" && input != "warn" && input != "info"
				&& input != "debug")
				return false;
			normalized.assign (input);
			return true;
		case ConfigValueParser::FamilyName:
			if (input == "-")
			{
				normalized.clear ();
				return true;
			}
			if (!i2p::data::IsLocalFamilyName (input)) return false;
			normalized.assign (input);
			return true;
		default: return false;
		}
	}

	/// Local matching for legacy responses without an ordered cursor.
	/// ASCII folds for both fields. UTF-8 bytes otherwise match exactly.
	inline bool TorrentMatchesFilter (std::string_view filter, std::string_view name, std::string_view hash)
	{
		auto fold = [] (char ch) { return ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch; };
		auto matches = [&] (std::string_view field)
		{
			return std::search (field.begin (), field.end (), filter.begin (), filter.end (),
					   [&] (char a, char b) { return fold (a) == fold (b); })
				!= field.end ();
		};
		return filter.empty () || matches (name) || matches (hash);
	}

	/// Bound a page walk to the current revision and reject
	/// non-progressing or inconsistent continuation offsets.
	inline std::optional<uint64_t> NextTorrentPage (
		bool forward, uint64_t revision, uint64_t offset, uint64_t count, uint64_t total, uint64_t next)
	{
		if (!revision || !count || count > 16 || offset >= total || count > total - offset) return { };
		if (!forward)
		{
			if (!offset) return { };
			return offset > 16 ? offset - 16 : 0;
		}
		if (next != offset + count || next >= total) return { };
		return next;
	}

	/// Reject partial, stale or foreign results before changing marks.
	/// Return owned tokens in ascending ID order or an empty vector
	/// when the result cannot be correlated with the full selection.
	inline std::vector<std::pair<int, std::string>> ParseTorrentOutcomes (
		std::string_view input, uint64_t revision, uint64_t expectedRevision, const std::set<int> & selected)
	{
		if (!revision || revision != expectedRevision || selected.empty () || selected.size () > 16) return { };
		std::vector<std::pair<int, std::string>> result;
		for (const int id : selected)
		{
			const auto item = detail::NextToken (input);
			const auto colon = item.find (':');
			if (id <= 0 || colon == std::string_view::npos || item.substr (0, colon) != std::to_string (id)) return { };
			const auto status = item.substr (colon + 1);
			if (status != "accepted" && status != "unchanged" && status != "missing" && status != "busy"
				&& status != "blocked" && status != "unknown")
				return { };
			result.emplace_back (id, status);
		}
		if (!input.empty ()) return { };
		return result;
	}

	/// Stable IPC tokens shared by the parser and keyboard navigation.
	inline constexpr std::array<std::string_view, 9> RouterFilters { "all", "ff", "v4", "v6", "reachable", "family",
		"fast", "legacy", "modern" };
	inline constexpr std::array<std::string_view, 7> LeaseFilters { "all", "valid", "expired", "ls1", "ls2",
		"encrypted", "meta" };

	/// Router queries may refine a capability with identity key
	/// types. The numeric values are I2P identity codes, independent
	/// of transport versions or local provider support.
	struct RouterFilter
	{
		inline static constexpr std::array<std::string_view, 10> signatures { "*", "7", "0", "1", "2", "3", "8", "9",
			"10", "11" };
		inline static constexpr std::array<std::string_view, 7> encryption { "*", "4", "0", "1", "5", "6", "7" };
		std::string_view capability = "all";
		int signature = -1, crypto = -1;

		/// The returned capability refers to the static vocabulary.
		static std::optional<RouterFilter> Parse (std::string_view filter)
		{
			RouterFilter result;
			const auto split = filter.find (':');
			const auto cap = std::ranges::find (RouterFilters, filter.substr (0, split));
			if (cap == RouterFilters.end ()) return { };
			result.capability = *cap;
			if (split == filter.npos) return result;
			filter.remove_prefix (split + 1);
			const auto colon = filter.find (':');
			if (colon == filter.npos) return { };
			const auto decode = [] (const auto & values, std::string_view token, int & output)
			{
				if (token == "*") return true;
				if (std::ranges::find (values, token) == values.end ()) return false;
				return i2p::util::ReadDecimal (token, output);
			};
			if (!decode (signatures, filter.substr (0, colon), result.signature)
				|| !decode (encryption, filter.substr (colon + 1), result.crypto))
				return { };
			return result;
		}

		bool Matches (uint16_t signing, uint16_t cipher) const noexcept
		{
			return (signature < 0 || signature == signing) && (crypto < 0 || crypto == cipher);
		}
	};

	constexpr std::span<const std::string_view> DirectoryFilters (bool routers)
	{
		if (routers) return RouterFilters;
		return LeaseFilters;
	}

	constexpr std::string_view NextDirectoryFilter (bool routers, std::string_view current)
	{
		const auto options = DirectoryFilters (routers);
		auto item = std::find (options.begin (), options.end (), current);
		if (item == options.end () || ++item == options.end ()) return options.front ();
		return *item;
	}

	/// Match a canonical 256-bit lowercase Base32 label.
	inline bool AddressLabel (std::string_view value) noexcept
	{
		return value.size () == 52 && (value.back () == 'a' || value.back () == 'q')
			&& value.find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") == value.npos;
	}

	/// Match one bounded safe .i2p host name for typed admin operands.
	/// Accepts ASCII DNS labels and punycode spellings; URL/path
	/// separators, full destinations and reserved b32/b33 names fail.
	inline bool AddressHostName (std::string_view value)
	{
		if (value.size () < 5 || value.size () > MAX_ADDRESS_ADD_NAME_LENGTH) return false;
		const auto lower
			= [] (char ch) noexcept { return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch - 'A' + 'a') : ch; };
		const auto size = value.size ();
		if (value[size - 4] != '.' || lower (value[size - 3]) != 'i' || value[size - 2] != '2'
			|| lower (value[size - 1]) != 'p')
			return false;
		const auto core = value.substr (0, size - 4);
		if (core.empty () || core.front () == '.' || core.back () == '.') return false;
		bool last = false;
		size_t start = 0;
		while (start <= core.size ())
		{
			const auto dot = core.find ('.', start);
			const auto end = dot == std::string_view::npos ? core.size () : dot;
			last = dot == std::string_view::npos;
			const auto label = core.substr (start, end - start);
			if (label.empty () || label.size () > 63 || label.front () == '-' || label.back () == '-') return false;
			for (const auto ch : label)
			{
				const auto folded = lower (ch);
				if (!((folded >= 'a' && folded <= 'z') || (folded >= '0' && folded <= '9') || folded == '-'))
					return false;
			}
			bool punycode = label.size () >= 4 && lower (label[0]) == 'x' && lower (label[1]) == 'n' && label[2] == '-'
				&& label[3] == '-';
			if (!punycode && label.find ("--") != std::string_view::npos) return false;
			if (last) break;
			start = dot + 1;
		}
		if (!last) return false;
		std::string normalized;
		normalized.reserve (core.size ());
		for (const auto ch : core) normalized.push_back (lower (ch));
		if (normalized == "b32" || normalized.ends_with (".b32") || normalized.ends_with (".b33")) return false;
		const auto lastDot = normalized.rfind ('.');
		const auto finalLabel = lastDot == std::string::npos ? normalized : normalized.substr (lastDot + 1);
		if (finalLabel.size () == 52) return false;
		const auto reserved
			= [] (std::string_view label) { return label == "proxy" || label == "router" || label == "console"; };
		if (reserved (normalized)) return false;
		const std::array<std::string_view, 3> reservedSuffixes { ".proxy", ".router", ".console" };
		for (const auto suffix : reservedSuffixes)
			if (normalized.ends_with (suffix)) return false;
		return true;
	}

	/// Lowercase hex preserves document line endings on one IPC line.
	inline std::string EncodeHostsPart (std::string_view bytes)
	{
		if (bytes.empty () || bytes.size () > 448) return { };
		constexpr std::string_view digits = "0123456789abcdef";
		std::string result;
		result.reserve (2 * bytes.size ());
		for (char value : bytes)
		{
			const auto byte = static_cast<unsigned char> (value);
			result += digits[byte >> 4];
			result += digits[byte & 15];
		}
		return result;
	}

	/// Ticket syntax only. Authorization requires the live channel.
	inline bool HostsTicket (std::string_view id)
	{
		return id.size () == 32 && id.find_first_not_of ("0123456789abcdef") == id.npos;
	}

	/// Preserve spaces across the local line codec. Empty means delete.
	inline std::string EncodeAddressNote (std::string_view text)
	{
		if (text.empty ()) return "*";
		if (text.size () > 255) return { };
		constexpr std::string_view digits = "0123456789abcdef";
		std::string token;
		token.reserve (2 * text.size ());
		for (char value : text)
		{
			const auto byte = static_cast<unsigned char> (value);
			token += digits[byte >> 4];
			token += digits[byte & 15];
		}
		return token;
	}

	/// Decode framing only. The address book enforces UTF-8 policy.
	inline std::optional<std::string> DecodeAddressNote (std::string_view token)
	{
		if (token == "*") return std::string { };
		if (token.empty () || token.size () > 510 || token.size () % 2) return std::nullopt;
		constexpr std::string_view digits = "0123456789abcdef";
		std::string text;
		for (size_t i = 0; i < token.size (); i += 2)
		{
			const auto high = digits.find (token[i]), low = digits.find (token[i + 1]);
			if (high == digits.npos || low == digits.npos) return std::nullopt;
			const auto byte = high * 16 + low;
			if (byte < 32 || byte == 127) return std::nullopt;
			text += static_cast<char> (byte);
		}
		return text;
	}

	/*
	 * Parse one request line without its trailing newline.
	 *
	 * Rejects an empty line, the 4096-byte ceiling, surrounding spaces,
	 * an unknown protocol name, a non-v1 version and unknown commands.
	 * Each command branch validates its own arguments and rejects
	 * unexpected trailing tokens. Returned strings are owned copies.
	 */
	inline i2p::expected<Request, ProtocolError> ParseRequest (std::string_view line)
	{
		if (line.empty ()) return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "empty request" });
		if (line.size () > MAX_REQUEST_LINE)
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "request line too long" });
		if (line.front () == ' ' || line.back () == ' ')
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "surrounding whitespace" });

		const auto separator = line.find ('/');
		if (separator == std::string_view::npos || line.substr (0, separator) != PROTOCOL_NAME)
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "bad protocol name" });

		std::string_view rest = line.substr (separator + 1);
		auto version = detail::ParseVersion (rest);
		if (!version) return i2p::unexpected (version.error ());

		if (!detail::IsSafeUtf8Text (rest))
			return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid request text" });
		const auto command = detail::NextToken (rest);
		if (command.empty ()) return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "missing command" });

		Request request { };
		if (command == "STATE")
		{
			request.type = RequestType::State;
		}
		else if (command == "PROGRESS")
		{
			request.type = RequestType::Progress;
		}
		else if (command == "PEERS")
		{
			request.type = RequestType::Peers;
			request.limit = MAX_PEER_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseUnsigned (detail::NextToken (rest));
				if (!limit || *limit == 0 || *limit > MAX_PEER_RECORDS_PER_REQUEST)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "peer limit out of range" });
				request.limit = static_cast<uint32_t> (*limit);
			}
		}
		else if (command == "CONNECTIONS")
		{
			request.type = RequestType::Connections;
			request.limit = MAX_CONNECTION_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_CONNECTION_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "TUNNELS")
		{
			request.type = RequestType::Tunnels;
		}
		else if (command == "NETDB")
		{
			request.type = RequestType::NetDb;
		}
		else if (command == "NETDB-BAN-STATUS")
		{
			const auto hash = detail::NextToken (rest);
			if ((hash.size () != 43 && hash.size () != 44) || (hash.size () == 44 && hash.back () != '=')
				|| hash.substr (0, 43).find_first_not_of (
					   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-~+/")
					!= hash.npos)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid router hash" });
			request.type = RequestType::NetDbBanStatus;
			request.argument = hash;
		}
		else if (command == "NETDB-PAGE")
		{
			const auto directory = detail::NextToken (rest);
			const auto filter = detail::NextToken (rest);
			const auto offset = detail::ParseUnsigned (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const bool routers = directory == "routers";
			const auto filters = DirectoryFilters (routers);
			if ((!routers && directory != "leases") || !offset || !revision || *offset >= 8192 || *offset % 200
				|| (*offset && !*revision)
				|| (routers ? !RouterFilter::Parse (filter)
							: std::find (filters.begin (), filters.end (), filter) == filters.end ()))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid directory page" });
			request.type = routers ? RequestType::NetDbRouters : RequestType::NetDbLeaseSets;
			request.limit = MAX_NETDB_RECORDS_PER_REQUEST;
			request.argument = filter;
			request.pageOffset = static_cast<uint32_t> (*offset);
			request.pageRevision = *revision;
		}
		else if (command == "NETDB-ROUTERS" || command == "NETDB-LEASESETS")
		{
			request.type = command == "NETDB-ROUTERS" ? RequestType::NetDbRouters : RequestType::NetDbLeaseSets;
			request.limit = MAX_NETDB_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_NETDB_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "DESTINATIONS")
		{
			request.type = RequestType::Destinations;
		}
		else if (command == "APP-ROUTE")
		{
			request.route = i2p::app::ApplicationRoute::Parse (rest);
			if (!request.route)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid application route" });
			request.type = RequestType::ApplicationRoute;
			rest = { };
		}
		else if (command == "TUNNEL-CERT" || command == "TUNNEL-OFFLINE")
		{
			request.argument = detail::NextToken (rest);
			if (!TunnelTicket (request.argument))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel ticket" });
			request.type = command == "TUNNEL-CERT" ? RequestType::TunnelCertificate : RequestType::TunnelOffline;
		}
		else if (command == "TUNNEL-LIST" || command == "POOL-LIST")
		{
			auto offset = detail::ParseUnsigned (detail::NextToken (rest));
			if (!offset || *offset > 65535)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel offset" });
			request.type = command == "POOL-LIST" ? RequestType::PoolList : RequestType::TunnelInventory;
			request.after = *offset;
		}
		else if (command == "TUNNEL-PROFILE")
		{
			request.argument = detail::NextToken (rest);
			if (!ManagedLabel (request.argument))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel label" });
			request.type = RequestType::TunnelProfile;
		}
		else if (command == "TUNNEL-REPORT")
		{
			auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			auto offset = detail::ParseUnsigned (detail::NextToken (rest));
			if (!revision || !*revision || *revision > std::numeric_limits<int32_t>::max () || !offset
				|| *offset > 2048)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel report page" });
			request.type = RequestType::TunnelReport;
			request.adminValue = static_cast<uint32_t> (*revision);
			request.after = *offset;
		}
		else if (command == "SERVICES")
		{
			request.type = RequestType::Services;
			request.limit = MAX_SERVICE_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_SERVICE_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "IDENTITY-ART" || command == "IDENTITY-ICON")
		{
			// Read-only visual aids for a public identity. A service is
			// addressed only by its live opaque ticket: arbitrary hash,
			// destination or key text is never accepted or echoed.
			const bool icon = command == "IDENTITY-ICON";
			const auto subject = detail::NextToken (rest);
			if (subject == "router")
			{
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.identityArtSubject = IdentityArtSubject::Router;
			}
			else if (subject == "service")
			{
				const auto ticket = detail::NextToken (rest);
				if (!TunnelTicket (ticket))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid service ticket" });
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.identityArtSubject = IdentityArtSubject::Service;
				request.argument = std::string (ticket);
			}
			else
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument,
					icon ? "identity icon expects router or service" : "identity art expects router or service" });
			request.type = icon ? RequestType::IdentityIcon : RequestType::IdentityArt;
		}
		else if (command == "LOGS")
		{
			request.type = RequestType::Logs;
			if (rest.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing log sequence" });
			auto after = detail::ParseUnsigned (detail::NextToken (rest));
			if (!after) return i2p::unexpected (after.error ());
			request.after = *after;
			request.limit = MAX_LOG_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseUnsigned (detail::NextToken (rest));
				if (!limit || *limit == 0 || *limit > MAX_LOG_RECORDS_PER_REQUEST)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "log limit out of range" });
				request.limit = static_cast<uint32_t> (*limit);
			}
		}
		else if (command == "LOG-WINDOWS")
			request.type = RequestType::LogWindows;
		else if (command == "NETWORK-POLICY")
			request.type = RequestType::NetworkPolicy;
		else if (command == "CONFIG")
		{
			// The snapshot has no selectable sections and no arguments.
			// In particular there is no CONFIG-SET command in version 1:
			// configuration writes require a main-loop command queue.
			auto trailing = detail::RejectTrailing (rest);
			if (trailing) return i2p::unexpected (*trailing);
			request.type = RequestType::Config;
		}
		else if (command == "CONFIG-PREVIEW")
		{
			const auto key = detail::NextToken (rest);
			const auto value = detail::NextToken (rest);
			const auto option = FindConfigOption (key);
			if (!option || key.size () > MAX_CONFIG_KEY_LENGTH)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "unknown config option" });
			if (value.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing config value" });
			if (value.size () > MAX_CONFIG_VALUE_LENGTH)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "config value too long" });
			auto trailing = detail::RejectTrailing (rest);
			if (trailing) return i2p::unexpected (*trailing);
			request.type = RequestType::ConfigPreview;
			request.argument = std::string (key);
			request.argument2 = std::string (value);
		}
		else if (command == "ACCESS-LIST")
			request.type = RequestType::AccessList;
		else if (command == "ACCESS-PREPARE")
			request.type = RequestType::AccessPrepare;
		else if (command == "TRUST")
		{
			request.type = RequestType::Trust;
			if (!rest.empty ())
			{
				auto offset = detail::ParseUnsigned (detail::NextToken (rest));
				if (!offset || *offset >= 1024)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid trust offset" });
				request.pageOffset = static_cast<uint32_t> (*offset);
				request.limit = 6;
			}
		}
		else if (command == "HOSTS-BEGIN")
		{
			const auto size = detail::ParseUnsigned (detail::NextToken (rest));
			if (!size || !*size || *size > 262144)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid import size" });
			request.type = RequestType::HostsBegin;
			request.pageOffset = static_cast<uint32_t> (*size);
		}
		else if (command == "HOSTS-EXPORT")
		{
			const auto source = detail::NextToken (rest);
			const auto mode = detail::NextToken (rest);
			const auto prefix = detail::NextToken (rest);
			if ((source != "a" && source != "u" && source != "f") || (mode != "all" && mode != "primary")
				|| prefix.empty () || prefix.size () > 255
				|| (prefix != "*"
					&& prefix.find_first_not_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")
						!= prefix.npos))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid export filter" });
			request.type = RequestType::HostsExport;
			if (prefix != "*") request.argument = prefix;
			request.adminValue = static_cast<uint32_t> (source.front ());
			request.argument2 = mode;
		}
		else if (command == "HOSTS-READ" || command == "HOSTS-PART" || command == "HOSTS-CANCEL")
		{
			request.argument = detail::NextToken (rest);
			if (!HostsTicket (request.argument))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer" });
			request.type = RequestType::HostsCancel;
			if (command != "HOSTS-CANCEL")
			{
				const bool read = command == "HOSTS-READ";
				const auto offset = detail::ParseUnsigned (detail::NextToken (rest));
				if (!offset || *offset >= (read ? 1048576u : 262144u) || *offset % (read ? 4096u : 448u))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer offset" });
				request.pageOffset = static_cast<uint32_t> (*offset);
				request.type = read ? RequestType::HostsRead : RequestType::HostsPart;
				if (!read)
				{
					const auto data = detail::NextToken (rest);
					if (data.empty () || data.size () > 896 || data.size () % 2)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer size" });
					constexpr std::string_view digits = "0123456789abcdef";
					for (size_t i = 0; i < data.size (); i += 2)
					{
						const auto high = digits.find (data[i]), low = digits.find (data[i + 1]);
						if (high == digits.npos || low == digits.npos || (!high && !low))
							return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer bytes" });
						request.argument2 += static_cast<char> (16 * high + low);
					}
				}
			}
		}
		else if (command == "ADDRESS-PENDING")
			request.type = RequestType::AddressPending;
		else if (command == "ADDRESS-NOTE")
		{
			const auto name = detail::NextToken (rest);
			const auto label = detail::NextToken (rest);
			if (!detail::IsSafeAdminText (name, MAX_ADDRESS_NAME_LENGTH) || !AddressLabel (label))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid note binding" });
			request.type = RequestType::AddressNote;
			request.argument = name;
			request.argument2 = label;
		}
		else if (command == "ADDRESS-FIND" || command == "ADDRESS-ALIASES")
		{
			const auto source = detail::NextToken (rest);
			const auto prefix = detail::NextToken (rest);
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto after = detail::NextToken (rest);
			auto valid = [] (std::string_view label)
			{
				return label == "*"
					|| (!label.empty () && label.size () <= 255
						&& label.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")
							== label.npos);
			};
			if ((source != "a" && source != "f" && source != "u"
					&& !(source == "p" && command == "ADDRESS-FIND" && prefix.size () <= 67 && after.size () <= 67))
				|| !valid (prefix) || !revision || !valid (after) || (!*revision && after != "*"))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address search" });
			const bool aliases = command == "ADDRESS-ALIASES";
			if (aliases && !AddressLabel (prefix))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address hash" });
			request.type = aliases ? RequestType::AddressAliases : RequestType::AddressFind;
			request.adminValue = static_cast<uint32_t> (source.front ());
			request.pageRevision = *revision;
			if (prefix != "*") request.argument = prefix;
			if (after != "*") request.argument2 = after;
		}
		else if (command == "ADDRESS-CHOICES")
		{
			const auto name = detail::NextToken (rest);
			if (!detail::IsSafeAdminText (name, MAX_ADDRESS_NAME_LENGTH))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address name" });
			request.type = RequestType::AddressChoices;
			request.argument = name;
		}
		else if (command == "ADDRESSBOOK" || command == "ADDRESSBOOK-BLOCKED")
		{
			request.type = command == "ADDRESSBOOK" ? RequestType::AddressBook : RequestType::AddressBookBlocked;
			request.limit = MAX_ADDRESS_BOOK_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_ADDRESS_BOOK_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "ADDRESS-CONFLICTS")
		{
			// Read-only bounded view of stored subscription merge conflicts.
			// Resolution is a separate typed ADMIN verb.
			request.type = RequestType::AddressConflicts;
			request.limit = MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "ADDRESSBOOK-SUBSCRIPTIONS")
		{
			request.type = RequestType::AddressBookSubscriptions;
			request.limit = MAX_SUBSCRIPTION_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_SUBSCRIPTION_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "BLOCKLIST")
		{
			// Bounded read-only view: startup blocklist counters plus the
			// in-memory runtime router bans. There is no file writer.
			request.type = RequestType::Blocklist;
			request.limit = MAX_BLOCKLIST_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_BLOCKLIST_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "SYBIL")
		{
			// Bounded read-only view of the last bounded Sybil report.
			// Reasons are plain sanitized text and never contain HTML.
			request.type = RequestType::Sybil;
			request.limit = MAX_SYBIL_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_SYBIL_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "ADMIN")
		{
			const auto action = detail::NextToken (rest);
			if (action.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing admin action" });

			if (action == "TRANSIT")
			{
				const auto value = detail::NextToken (rest);
				if (value == "ON")
					request.enabled = true;
				else if (value == "OFF")
					request.enabled = false;
				else
					return i2p::unexpected (
						ProtocolError { ErrorCode::BadArgument, "admin transit expects ON or OFF" });
				request.type = RequestType::AdminTransit;
			}
			else if (action == "ONLINE")
			{
				const auto value = detail::NextToken (rest);
				if (value == "ON")
					request.enabled = true;
				else if (value == "OFF")
					request.enabled = false;
				else
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "admin online expects ON or OFF" });
				request.type = RequestType::AdminOnline;
			}
			else if (action == "LOG-REOPEN")
			{
				request.type = RequestType::AdminLogReopen;
			}
			else if (action == "LOG-WINDOW")
			{
				const auto component = detail::NextToken (rest);
				const auto level = detail::NextToken (rest);
				const auto seconds = detail::ParseUnsigned (detail::NextToken (rest));
				if (component.size () != 1 || component[0] < '0' || component[0] > '7' || level.size () != 1
					|| level[0] < '3' || level[0] > '5' || !seconds || *seconds > 900)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid diagnostic window" });
				request.adminValue = static_cast<uint32_t> (component[0] - '0') * 10000u
					+ static_cast<uint32_t> (level[0] - '0') * 1000u + static_cast<uint32_t> (*seconds);
				request.type = RequestType::AdminLogWindow;
			}
			else if (action == "LOGLEVEL")
			{
				const auto level = detail::NextToken (rest);
				auto index = detail::AdminLogLevelIndex (level);
				if (level.empty () || level.size () > MAX_ADMIN_ARGUMENT_LENGTH || !index)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid admin log level" });
				request.adminValue = *index;
				request.argument = std::string (level);
				request.type = RequestType::AdminLogLevel;
			}
			else if (action == "FAMILY-SET" || action == "FAMILY-SAVE")
			{
				const auto before = detail::NextToken (rest);
				const auto after = detail::NextToken (rest);
				if ((before != "-" && !i2p::data::IsLocalFamilyName (before))
					|| (after != "-" && !i2p::data::IsLocalFamilyName (after)) || before == after)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid membership" });
				request.type = RequestType::AdminSetFamily;
				request.enabled = action == "FAMILY-SAVE";
				request.argument = before;
				request.argument2 = after;
			}
			else if (action == "NETWORK-POLICY")
			{
				const auto draft = detail::NextToken (rest);
				if (!i2p::util::NetworkPlan::Parse (draft))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid network policy" });
				request.argument = draft;
				request.type = RequestType::AdminNetworkPolicy;
			}
			else if (action == "PEERTEST")
			{
				const auto family = detail::NextToken (rest);
				if (family != "4" && family != "6")
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "expected IP family" });
				request.adminValue = family == "4" ? 4 : 6;
				request.type = RequestType::AdminPeerTest;
			}
			else if (action == "ACCESS-IMPORT" || action == "ACCESS-REVOKE")
			{
				request.type = RequestType::AdminAccess;
				request.enabled = action == "ACCESS-IMPORT";
				if (!request.enabled)
				{
					request.argument = detail::NextToken (rest);
					if (!TunnelTicket (request.argument))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid ticket" });
				}
			}
			else if (action == "HTTP-ACCOUNTS-RELOAD")
				request.type = RequestType::AdminHttpAccountsReload;
			else if (action == "SAM-ACCOUNTS-RELOAD")
				request.type = RequestType::AdminSamAccountsReload;
			else if (action == "SERVICE-SET")
			{
				const auto service = detail::NextToken (rest);
				const auto mode = detail::NextToken (rest);
				const auto id = ParseAdminServiceId (service);
				if (service.empty () || service.size () > MAX_ADMIN_ARGUMENT_LENGTH || !id)
					return i2p::unexpected (
						ProtocolError { ErrorCode::BadArgument, "invalid admin service identifier" });
				if (mode == "ON")
					request.enabled = true;
				else if (mode == "OFF")
					request.enabled = false;
				else
					return i2p::unexpected (
						ProtocolError { ErrorCode::BadArgument, "admin service-set expects ON or OFF" });
				request.adminService = *id;
				request.type = RequestType::AdminServiceSet;
			}
			else if (action == "SYBIL-RUN")
			{
				const auto mode = detail::NextToken (rest);
				if (mode.empty ())
					request.adminValue = 0;
				else if (mode == "ALL")
					request.adminValue = 1;
				else
					return i2p::unexpected (
						ProtocolError { ErrorCode::BadArgument, "admin sybil-run expects ALL or no argument" });
				request.type = RequestType::AdminSybilRun;
			}
			else if (action == "BLOCKLIST-RELOAD")
				request.type = RequestType::AdminBlocklistReload;
			else if (action == "RESEED-EXPORT")
			{
				if (detail::NextToken (rest) != "ACK-CACHE-DISCLOSURE")
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing disclosure consent" });
				request.type = RequestType::AdminExportReseed;
			}
			else if (action == "RESEED-CANCEL")
			{
				request.argument = detail::NextToken (rest);
				if (!TunnelTicket (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid reseed request" });
				request.type = RequestType::AdminCancelReseed;
			}
			else if (action == "RESEED" || action == "RESEED-LOCAL")
			{
				request.enabled = action == "RESEED-LOCAL";
				request.type = RequestType::AdminReseed;
			}
			else if (action == "RESTART")
			{
				const auto mode = detail::NextToken (rest);
				const auto generation = detail::NextToken (rest);
				if ((mode != "GRACEFUL" && mode != "IMMEDIATE")
					|| !i2p::util::SupervisedRestart::ValidGeneration (generation))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid restart request" });
				request.type = RequestType::AdminRestart;
				request.enabled = mode == "IMMEDIATE";
				request.argument = generation;
			}
			else if (action == "SHUTDOWN")
			{
				const auto mode = detail::ParseAdminShutdownMode (detail::NextToken (rest));
				if (!mode)
					return i2p::unexpected (ProtocolError {
						ErrorCode::BadArgument, "admin shutdown expects GRACEFUL, IMMEDIATE or CANCEL" });
				request.shutdownMode = *mode;
				request.type = RequestType::AdminShutdown;
			}
			else if (action == "POOL-PREVIEW" || action == "POOL-APPLY")
			{
				request.argument = detail::NextToken (rest);
				const bool apply = action == "POOL-APPLY";
				if (apply ? !TunnelTicket (request.argument) : !PoolEdit::Parse (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid pool edit" });
				request.type = apply ? RequestType::AdminPoolApply : RequestType::AdminPoolPreview;
			}
			else if (action == "HTTP-AGENT")
			{
				request.argument = detail::NextToken (rest);
				if (!HTTPAgent::Parse (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid proxy profile" });
				request.type = RequestType::AdminHTTPAgent;
			}
			else if (action == "HTTP-GZIP")
			{
				request.argument = detail::NextToken (rest);
				if (!HTTPCompressionOperand (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid compression target" });
				request.type = RequestType::AdminHTTPGzip;
			}
			else if (action == "TUNNEL-TLS-PREVIEW" || action == "TUNNEL-TLS-APPLY")
			{
				request.argument = detail::NextToken (rest);
				if (!TunnelTicket (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid listener ticket" });
				request.type = action == "TUNNEL-TLS-APPLY" ? RequestType::AdminListenerTLSApply
															: RequestType::AdminListenerTLSPreview;
			}
			else if (action == "TUNNEL-BATCH")
			{
				request.argument = detail::NextToken (rest);
				if (!TunnelBatch::Parse (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel batch" });
				request.type = RequestType::AdminTunnelBatch;
			}
			else if (action == "TUNNEL-SET")
			{
				auto mode = detail::NextToken (rest);
				auto ticket = detail::NextToken (rest);
				if ((mode != "start" && mode != "stop") || !TunnelTicket (ticket))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel action" });
				request.type = RequestType::AdminTunnelSet;
				request.enabled = mode == "start";
				request.argument = ticket;
			}
			else if (action == "TUNNEL-SAVE" || action == "TUNNEL-RETIRE")
			{
				const auto draft = detail::NextToken (rest);
				if (!ManagedRecord (draft))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel profile" });
				request.argument = draft;
				request.type = action == "TUNNEL-SAVE" ? RequestType::AdminSaveTunnel : RequestType::AdminRetireTunnel;
			}
			else if (action == "TUNNEL-PREVIEW")
				request.type = RequestType::AdminPreviewTunnels;
			else if (action == "TUNNEL-APPLY")
			{
				auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				if (!revision || !*revision || *revision > std::numeric_limits<int32_t>::max ())
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel preview" });
				request.adminValue = static_cast<uint32_t> (*revision);
				request.type = RequestType::AdminApplyTunnels;
			}
			else if (action == "RELOAD")
			{
				if (detail::NextToken (rest) != "TUNNELS")
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "admin reload expects TUNNELS" });
				request.type = RequestType::AdminReloadTunnels;
			}
			else if (action == "BANDWIDTH")
			{
				const auto token = detail::NextToken (rest);
				if (!detail::IsAdminBandwidthToken (token))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid admin bandwidth class" });
				request.adminValue = static_cast<uint32_t> (token.front ());
				request.type = RequestType::AdminBandwidth;
			}
			else if (action == "SHARE")
			{
				auto percent = detail::ParseUnsigned (detail::NextToken (rest));
				if (!percent || *percent > 100)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "admin share expects 0..100" });
				request.adminValue = static_cast<uint32_t> (*percent);
				request.type = RequestType::AdminShare;
			}
			else if (action == "CONFIG-APPLY")
			{
				const auto ticket = detail::NextToken (rest);
				if (!ConfigTicket (ticket))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid config ticket" });
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.argument = std::string (ticket);
				request.type = RequestType::AdminConfigApply;
			}
			else if (action == "TUNNEL-START" || action == "TUNNEL-STOP")
			{
				// One configured client or server tunnel, addressed by its
				// unique service name. The name is printable, free of spaces
				// and bounded; the daemon resolves it against its own
				// inventory and rejects anything it does not own.
				const auto name = detail::NextToken (rest);
				if (!detail::IsSafeAdminText (name, MAX_TUNNEL_SERVICE_NAME_LENGTH))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tunnel service name" });
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.argument = std::string (name);
				request.type = action == "TUNNEL-START" ? RequestType::AdminTunnelStart : RequestType::AdminTunnelStop;
			}
			else if (action == "HOSTS-APPLY")
			{
				request.argument = detail::NextToken (rest);
				if (!HostsTicket (request.argument))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer" });
				request.type = RequestType::AdminHostsApply;
			}
			else if (action == "ADDRESS-APPROVE" || action == "ADDRESS-REJECT")
			{
				const auto id = detail::NextToken (rest);
				if (id.size () != 32 || id.find_first_not_of ("0123456789abcdef") != id.npos)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid change id" });
				request.type = RequestType::AdminAddressReview;
				request.argument = id;
				request.argument2 = action;
			}
			else if (action == "PRIVATE-BIND" || action == "PRIVATE-REMOVE")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto mode = detail::NextToken (rest);
				const auto name = detail::NextToken (rest);
				if (!revision || !*revision || (mode != "strict" && mode != "shadow")
					|| !detail::IsSafeAdminText (name, MAX_ADDRESS_ADD_NAME_LENGTH))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid private binding" });
				request.type = RequestType::AdminPrivateBinding;
				request.pageRevision = *revision;
				request.adminValue = mode == "shadow";
				request.argument = name;
				if (action == "PRIVATE-BIND")
				{
					const auto value = detail::NextToken (rest);
					if (value.size () < 516 || value.size () > 616
						|| value.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-~=")
							!= value.npos)
						return i2p::unexpected (
							ProtocolError { ErrorCode::BadArgument, "invalid private destination" });
					request.argument2 = value;
				}
			}
			else if (action == "ADDRESS-NOTE")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto name = detail::NextToken (rest);
				const auto label = detail::NextToken (rest);
				const auto text = DecodeAddressNote (detail::NextToken (rest));
				if (!revision || !*revision || !detail::IsSafeAdminText (name, MAX_ADDRESS_NAME_LENGTH)
					|| !AddressLabel (label) || !text)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address note" });
				request.type = RequestType::AdminAddressNote;
				request.pageRevision = *revision;
				request.argument = name;
				request.argument2 = label;
				request.argument2.append (*text);
			}
			else if (action == "ADDRESS-SELECT" || action == "ADDRESS-DROP")
			{
				const auto name = detail::NextToken (rest);
				const auto current = detail::NextToken (rest);
				const auto choice = detail::NextToken (rest);
				const auto valid = [] (std::string_view hash)
				{
					return hash.size () == 52
						&& hash.find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") == hash.npos;
				};
				if (!detail::IsSafeAdminText (name, MAX_ADDRESS_NAME_LENGTH) || !valid (current) || !valid (choice)
					|| current == choice)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address choice" });
				request.type = RequestType::AdminAddressChoice;
				request.argument = name;
				request.argument2 = action == "ADDRESS-SELECT" ? "S" : "D";
				request.argument2.append (current).append (choice);
			}
			else if (action == "ADDRESS-CONFLICT-ADOPT" || action == "ADDRESS-CONFLICT-KEEP")
			{
				// Explicit conflict resolution is fenced by a nonzero
				// book revision and names only canonical host/answer
				// labels; full destinations and URLs are never accepted.
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto name = detail::NextToken (rest);
				const auto offered = detail::NextToken (rest);
				if (!revision || !*revision || !AddressHostName (name) || !AddressLabel (offered))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address conflict" });
				request.type = RequestType::AdminAddressConflict;
				request.enabled = action == "ADDRESS-CONFLICT-ADOPT";
				request.pageRevision = *revision;
				request.argument = name;
				request.argument2 = offered;
			}
			else if (action == "ADDRESS-ADD" || action == "ADDRESS-REPLACE" || action == "ADDRESS-CAS"
				|| action == "ADDRESS-REMOVE" || action == "ADDRESS-BLOCK" || action == "ADDRESS-UNBLOCK")
			{
				if (action == "ADDRESS-CAS")
				{
					const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
					if (!revision || !*revision)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address revision" });
					request.pageRevision = *revision;
				}
				const bool changesDestination
					= action == "ADDRESS-ADD" || action == "ADDRESS-REPLACE" || action == "ADDRESS-CAS";
				const auto name = detail::NextToken (rest);
				if (!detail::IsSafeAdminText (
						name, changesDestination ? MAX_ADDRESS_ADD_NAME_LENGTH : MAX_ADDRESS_NAME_LENGTH))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid address name" });
				request.argument = std::string (name);
				if (changesDestination)
				{
					const auto destination = detail::NextToken (rest);
					if (!detail::IsSafeAdminText (destination, MAX_ADDRESS_DESTINATION_LENGTH))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid base64 destination" });
					request.argument2 = std::string (destination);
					// ADDRESS-ADD never re-points an existing name: the daemon
					// answers `exists` and the operator has to ask for
					// ADDRESS-REPLACE explicitly.
					request.type
						= action == "ADDRESS-ADD" ? RequestType::AdminAddressAdd : RequestType::AdminAddressReplace;
				}
				else if (action == "ADDRESS-REMOVE")
					request.type = RequestType::AdminAddressRemove;
				else if (action == "ADDRESS-BLOCK")
					request.type = RequestType::AdminAddressBlock;
				else
					request.type = RequestType::AdminAddressUnblock;
			}
			else if (action == "NETDB-BAN" || action == "NETDB-UNBAN")
			{
				const auto hash = detail::NextToken (rest);
				if (!detail::IsSafeAdminText (hash, MAX_ROUTER_HASH_TEXT_LENGTH))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid router hash" });
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.argument = std::string (hash);
				request.type = action == "NETDB-BAN" ? RequestType::AdminNetDbBan : RequestType::AdminNetDbUnban;
			}
			else if (action == "ADDRESS-SUB-ADD" || action == "ADDRESS-SUB-REMOVE")
			{
				// A subscription URL is a single line without whitespace; the
				// address book performs the scheme/host validation.
				const auto url = detail::NextToken (rest);
				if (!detail::IsSafeAdminText (url, MAX_SUBSCRIPTION_URL_LENGTH))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid subscription URL" });
				auto trailing = detail::RejectTrailing (rest);
				if (trailing) return i2p::unexpected (*trailing);
				request.argument = std::string (url);
				request.type = action == "ADDRESS-SUB-ADD" ? RequestType::AdminAddressSubAdd
														   : RequestType::AdminAddressSubRemove;
			}
			else
			{
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "unknown admin action" });
			}
		}
		else if (command == "PING")
		{
			request.type = RequestType::Ping;
		}
		else if (command == "QUIT")
		{
			request.type = RequestType::Quit;
		}
		else if (command == "TORRENT-TUNNELS")
		{
			request.type = RequestType::TorrentTunnels;
		}
		else if (command == "TORRENT-BATCH")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto action = detail::NextToken (rest);
			if (!tunnel || !revision || !*revision || (action != "start" && action != "stop"))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid batch" });
			request.type = RequestType::TorrentBatch;
			request.tunnelIndex = *tunnel;
			request.pageRevision = *revision;
			request.argument = action;
			do
			{
				const auto id = detail::ParseUnsigned (detail::NextToken (rest));
				if (!id || !*id || *id > 2147483647 || request.selected.size () >= 16
					|| std::ranges::find (request.selected, static_cast<int> (*id)) != request.selected.end ())
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid selection" });
				request.selected.push_back (static_cast<int> (*id));
			} while (!rest.empty ());
		}
		else if (command == "TORRENT-PAGE" || command == "TORRENT-FILE-SET" || command == "TORRENT-POLICY"
			|| command == "TORRENT-TRACKER-EDIT" || command == "TORRENT-FILES-SET" || command == "TORRENT-MAGNET")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto id = detail::ParseUnsigned (detail::NextToken (rest));
			if (!tunnel || !id || *id > 2147483647)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid page target" });
			request.tunnelIndex = *tunnel;
			request.torrentId = static_cast<int> (*id);
			if (command == "TORRENT-MAGNET")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				if (!*id || !revision || !*revision)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid magnet target" });
				request.type = RequestType::TorrentPage;
				request.pageRevision = *revision;
				request.argument = "magnet";
				do
				{
					const auto slot = detail::ParseUnsigned (detail::NextToken (rest));
					if (!slot || !*slot || *slot > 512 || request.magnetSlots.size () >= 16
						|| std::ranges::find (request.magnetSlots, *slot) != request.magnetSlots.end ())
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid magnet source" });
					request.magnetSlots.push_back (static_cast<uint32_t> (*slot));
				} while (!rest.empty ());
			}
			else if (command == "TORRENT-FILES-SET")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto mode = detail::NextToken (rest);
				if (!*id || !revision || !*revision || (mode != "files" && mode != "folder"))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid file batch" });
				request.type = RequestType::TorrentFileSet;
				request.pageRevision = *revision;
				request.fileFolder = mode == "folder";
				do
				{
					const auto item = detail::NextToken (rest);
					const auto split = item.find (':');
					const auto index = detail::ParseUnsigned (item.substr (0, split));
					if (!index || *index >= 10000 || split == std::string_view::npos || split + 2 != item.size ()
						|| item.back () < '0' || item.back () > '2'
						|| request.filePriorities.size () >= (request.fileFolder ? 1u : 128u)
						|| std::ranges::any_of (
							request.filePriorities, [&] (const auto & entry) { return entry.first == *index; }))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid file selection" });
					request.filePriorities.emplace_back (
						static_cast<uint32_t> (*index), static_cast<uint32_t> (item.back () - '0'));
				} while (!rest.empty ());
			}
			else if (command == "TORRENT-TRACKER-EDIT")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto slot = detail::ParseUnsigned (detail::NextToken (rest));
				const auto tier = detail::ParseUnsigned (detail::NextToken (rest));
				const auto action = detail::NextToken (rest);
				const auto address = detail::NextToken (rest);
				if (!*id || !revision || !*revision || !slot || *slot > 512 || !tier || *tier > 512
					|| (action != "0" && action != "1" && action != "2")
					|| (action == "2" && (!*slot || *tier || !address.empty ()))
					|| (address.empty () && (!*slot || (action == "0" && !*tier))) || address.size () > 2048)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid tracker edit" });
				request.type = RequestType::TorrentEditTracker;
				request.pageRevision = *revision;
				request.trackerSlot = static_cast<uint32_t> (*slot);
				request.trackerTier = static_cast<uint32_t> (*tier);
				request.trackerPrimary = action == "1";
				request.trackerDelete = action == "2";
				request.argument = address;
			}
			else if (command == "TORRENT-POLICY")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto action = detail::NextToken (rest);
				if (!*id || !revision || !*revision
					|| (action != "sequence-on" && action != "sequence-off" && action != "history-on"
						&& action != "history-off" && action != "history-clear" && action != "web-on"
						&& action != "web-off" && action != "web-select" && action != "rating"
						&& action != "comment-view"))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer policy" });
				request.type = RequestType::TorrentPolicy;
				request.argument = action;
				if (action == "web-select")
				{
					const auto slot = detail::ParseUnsigned (detail::NextToken (rest));
					if (!slot || !*slot || *slot > 32)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid web source" });
					request.argument = "web-select " + std::to_string (*slot);
				}
				else if (action == "comment-view")
				{
					const auto mask = detail::NextToken (rest);
					if (mask.size () != 1 || mask.front () < '0' || mask.front () > '3')
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid comment view" });
					request.argument = "comment-view ";
					request.argument += mask;
				}
				else if (action == "rating")
				{
					const auto comment = detail::ParseUnsigned (detail::NextToken (rest));
					const auto rating = detail::ParseUnsigned (detail::NextToken (rest));
					if (!comment || !*comment || *comment >= 9223372036854775807ULL || !rating || *rating > 5)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid local rating" });
					request.argument = "rating " + std::to_string (*comment) + " " + std::to_string (*rating);
				}
				request.pageRevision = *revision;
			}
			else if (command == "TORRENT-PAGE")
			{
				const auto section = detail::NextToken (rest);
				const auto offset = detail::ParseUnsigned (detail::NextToken (rest));
				const auto limit = detail::ParseUnsigned (detail::NextToken (rest));
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				if ((section != "list" && section != "files" && section != "peers" && section != "trackers"
						&& section != "web")
					|| (section == "list") != (*id == 0) || !offset || *offset > 2147483647 || !limit || !*limit
					|| *limit > 16 || !revision || (*offset && !*revision))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid page" });
				request.type = RequestType::TorrentPage;
				request.argument = section;
				request.pageOffset = static_cast<uint32_t> (*offset);
				request.limit = static_cast<uint32_t> (*limit);
				request.pageRevision = *revision;
				if (section == "list" && !rest.empty ())
				{
					const auto cursor = detail::ParseUnsigned (detail::NextToken (rest));
					const auto order = detail::NextToken (rest);
					const auto direction = detail::NextToken (rest);
					if (!cursor || (*cursor ? !*revision : (*revision || *offset))
						|| (order != "id" && order != "name" && order != "size" && order != "status"
							&& order != "progress" && order != "ratio" && order != "down" && order != "up"
							&& order != "peers")
						|| (direction != "asc" && direction != "desc"))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid list cursor" });
					request.listCursor = *cursor;
					request.listOrder = order;
					request.listDescending = direction == "desc";
					if (!rest.empty ())
					{
						const auto filter = detail::ParseRestOfLine (rest);
						if (*cursor || !filter || filter->size () > 256)
							return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid list filter" });
						request.listFilter = *filter;
						rest = { };
					}
				}
			}
			else
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				const auto index = detail::ParseUnsigned (detail::NextToken (rest));
				const auto priority = detail::ParseUnsigned (detail::NextToken (rest));
				if (!*id || !revision || !*revision || !index || *index >= 10000 || !priority || *priority > 2)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid file priority" });
				request.type = RequestType::TorrentFileSet;
				request.pageRevision = *revision;
				request.argument = std::to_string (*index) + " " + std::to_string (*priority);
			}
		}
		else if (command == "TORRENT-FETCH" || command == "TORRENT-FETCH-CANCEL" || command == "TORRENT-FETCH-CONFIRM")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto job = detail::ParseUnsigned (detail::NextToken (rest));
			if (!tunnel || !job || !*job)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid import job" });
			request.tunnelIndex = *tunnel;
			request.pageRevision = *job;
			if (command == "TORRENT-FETCH")
			{
				const auto resource = detail::NextToken (rest);
				if (!resource.starts_with ("http://") || resource.size () > 2048)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid import resource" });
				request.type = RequestType::TorrentFetch;
				request.argument = resource;
			}
			else
				request.type = command == "TORRENT-FETCH-CANCEL" ? RequestType::TorrentFetchCancel
																 : RequestType::TorrentFetchConfirm;
		}
		else if (command == "TORRENT-INBOX")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto action = detail::NextToken (rest);
			if (!tunnel || !revision || !*revision)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid inbox" });
			request.type = RequestType::TorrentInbox;
			request.tunnelIndex = *tunnel;
			request.pageRevision = *revision;
			request.argument = action;
			if (action == "approve" || action == "drop")
			{
				const auto index = detail::ParseUnsigned (detail::NextToken (rest));
				if (!index || *index >= 8)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid inbox index" });
				request.argument.append (" ").append (std::to_string (*index));
			}
			else if (action != "on" && action != "off")
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid inbox action" });
		}
		else if (command == "TORRENT-CATALOG")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto action = detail::NextToken (rest);
			if (!tunnel || !revision || !*revision)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid catalog" });
			request.type = RequestType::TorrentCatalog;
			request.tunnelIndex = *tunnel;
			request.pageRevision = *revision;
			if (action == "reset")
				request.argument = action;
			else if (action == "remove")
			{
				const auto index = detail::ParseUnsigned (detail::NextToken (rest));
				if (!index || *index >= 16)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid catalog index" });
				request.argument = "remove " + std::to_string (*index);
			}
			else if (action == "add" || action == "put")
			{
				request.argument = "add ";
				if (action == "put")
				{
					const auto id = detail::ParseUnsigned (detail::NextToken (rest));
					const auto scope = detail::NextToken (rest);
					const auto label = detail::NextToken (rest);
					if (!id || *id > 16 || label.empty () || label.size () > 48
						|| label.find_first_of ("@?#=:/\\") != std::string_view::npos
						|| (scope != "manual" && scope != "common" && scope != "private"))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid catalog entry" });
					request.argument = "put " + std::to_string (*id) + " ";
					request.argument.append (scope).append (" ").append (label).push_back (' ');
				}
				const auto url = detail::NextToken (rest);
				if (url.empty () || url.size () > 384 || url.find_first_of ("@?#") != std::string_view::npos
					|| (!url.starts_with ("http://") && !url.starts_with ("udp://")))
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid catalog endpoint" });
				request.argument.append (url);
			}
			else
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid catalog action" });
		}
		else if (command == "TORRENT-IDLE")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto action = detail::NextToken (rest);
			if (!tunnel || !revision || !*revision || (action != "on" && action != "off"))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid idle policy" });
			request.type = RequestType::TorrentIdle;
			request.tunnelIndex = *tunnel;
			request.pageRevision = *revision;
			request.argument = action;
		}
		else if (command == "TORRENT-STARTUP")
		{
			const auto tunnel = detail::ParseIndex (detail::NextToken (rest));
			const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
			const auto action = detail::NextToken (rest);
			const auto minutes = detail::ParseUnsigned (action);
			if (!tunnel || !revision || !*revision
				|| (action != "pause" && action != "history-on" && action != "history-off"
					&& (!minutes || *minutes > 1440)))
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid startup policy" });
			request.type = RequestType::TorrentStartup;
			request.tunnelIndex = *tunnel;
			request.pageRevision = *revision;
			request.argument = action;
		}
		else if (command == "TORRENT-LIMITS" || command == "TORRENT-LIMITS-SAVE" || command == "TORRENT-LIMITS-SET")
		{
			const auto index = detail::ParseIndex (detail::NextToken (rest));
			request.persistLimits = command == "TORRENT-LIMITS-SAVE";
			if (command != "TORRENT-LIMITS")
			{
				const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
				if (!revision || !*revision)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid limits revision" });
				request.pageRevision = *revision;
			}
			const auto download = detail::ParseUnsigned (detail::NextToken (rest));
			const auto upload = detail::ParseUnsigned (detail::NextToken (rest));
			const auto slots = detail::ParseUnsigned (detail::NextToken (rest));
			if (!index || !download || !upload || !slots || *download > 1048576 || *upload > 1048576 || !*slots
				|| *slots > 200)
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid transfer limits" });
			request.type = RequestType::TorrentLimits;
			request.tunnelIndex = *index;
			request.downloadKiB = static_cast<uint32_t> (*download);
			request.uploadKiB = static_cast<uint32_t> (*upload);
			request.uploadSlots = static_cast<uint32_t> (*slots);
			// A ceiling update always requires a matching revision.
			if (request.pageRevision && !rest.empty ())
			{
				const auto ceiling = detail::ParseUnsigned (detail::NextToken (rest));
				if (!ceiling || !*ceiling || *ceiling > 40)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid peer limit" });
				request.peerCeiling = static_cast<uint32_t> (*ceiling);
			}
		}
		else if (command == "TORRENTS")
		{
			request.type = RequestType::Torrents;
			if (rest.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing tunnel index" });
			auto index = detail::ParseIndex (detail::NextToken (rest));
			if (!index) return i2p::unexpected (index.error ());
			request.tunnelIndex = *index;
			request.limit = MAX_TORRENT_RECORDS_PER_REQUEST;
			if (!rest.empty ())
			{
				auto limit = detail::ParseLimit (detail::NextToken (rest), MAX_TORRENT_RECORDS_PER_REQUEST);
				if (!limit) return i2p::unexpected (limit.error ());
				request.limit = *limit;
			}
		}
		else if (command == "TORRENT-DETAIL" || command == "TORRENT-START" || command == "TORRENT-STOP"
			|| command == "TORRENT-PAUSE" || command == "TORRENT-RESUME" || command == "TORRENT-REANNOUNCE"
			|| command == "TORRENT-RECHECK" || command == "TORRENT-REMOVE" || command == "TORRENT-REMOVE-ALL"
			|| command == "TORRENT-START-ALL" || command == "TORRENT-STOP-ALL" || command == "TORRENT-REANNOUNCE-ALL"
			|| command == "TORRENT-ADD-MAGNET" || command == "TORRENT-TRACKER-ADD"
			|| command == "TORRENT-TRACKER-REMOVE" || command == "TORRENT-COMMENTS" || command == "TORRENT-COMMENT-ADD"
			|| command == "TORRENT-COMMENT-HIDE" || command == "TORRENT-COMMENT-UNHIDE"
			|| command == "TORRENT-FILE-PRIORITY" || command == "TORRENT-META-COMMENT"
			|| command == "TORRENT-META-CREATED-BY" || command == "TORRENT-CREATE-V1" || command == "TORRENT-CREATE-V2"
			|| command == "TORRENT-CREATE-V3" || command == "TORRENT-CREATE-CANCEL" || command == "TORRENT-CREATE"
			|| command == "TORRENT-ADD-FILE" || command == "TORRENT-SESSION" || command == "TORRENT-DHT")
		{
			if (rest.empty ())
				return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing tunnel index" });
			auto index = detail::ParseIndex (detail::NextToken (rest));
			if (!index) return i2p::unexpected (index.error ());
			request.tunnelIndex = *index;

			if (command == "TORRENT-DETAIL")
				request.type = RequestType::TorrentDetail;
			else if (command == "TORRENT-START")
				request.type = RequestType::TorrentStart;
			else if (command == "TORRENT-STOP")
				request.type = RequestType::TorrentStop;
			else if (command == "TORRENT-PAUSE")
				request.type = RequestType::TorrentPause;
			else if (command == "TORRENT-RESUME")
				request.type = RequestType::TorrentResume;
			else if (command == "TORRENT-REANNOUNCE")
				request.type = RequestType::TorrentReannounce;
			else if (command == "TORRENT-RECHECK")
				request.type = RequestType::TorrentRecheck;
			else if (command == "TORRENT-REMOVE")
				request.type = RequestType::TorrentRemove;
			else if (command == "TORRENT-REMOVE-ALL")
				request.type = RequestType::TorrentRemoveAll;
			else if (command == "TORRENT-START-ALL")
				request.type = RequestType::TorrentStartAll;
			else if (command == "TORRENT-STOP-ALL")
				request.type = RequestType::TorrentStopAll;
			else if (command == "TORRENT-REANNOUNCE-ALL")
				request.type = RequestType::TorrentReannounceAll;
			else if (command == "TORRENT-TRACKER-ADD")
				request.type = RequestType::TorrentAddTracker;
			else if (command == "TORRENT-TRACKER-REMOVE")
				request.type = RequestType::TorrentRemoveTracker;
			else if (command == "TORRENT-COMMENTS")
				request.type = RequestType::TorrentCommentsEnable;
			else if (command == "TORRENT-COMMENT-ADD")
				request.type = RequestType::TorrentCommentAdd;
			else if (command == "TORRENT-COMMENT-HIDE")
				request.type = RequestType::TorrentCommentHide;
			else if (command == "TORRENT-COMMENT-UNHIDE")
				request.type = RequestType::TorrentCommentUnhide;
			else if (command == "TORRENT-FILE-PRIORITY")
				request.type = RequestType::TorrentFilePriority;
			else if (command == "TORRENT-META-COMMENT")
				request.type = RequestType::TorrentSetComment;
			else if (command == "TORRENT-META-CREATED-BY")
				request.type = RequestType::TorrentSetCreatedBy;
			else if (command == "TORRENT-CREATE-V1")
				request.type = RequestType::TorrentCreateV1;
			else if (command == "TORRENT-CREATE-V2")
				request.type = RequestType::TorrentCreateV2;
			else if (command == "TORRENT-CREATE-V3")
				request.type = RequestType::TorrentCreateV3;
			else if (command == "TORRENT-CREATE-CANCEL")
				request.type = RequestType::TorrentCreateCancel;
			else if (command == "TORRENT-CREATE")
				request.type = RequestType::TorrentCreate;
			else if (command == "TORRENT-ADD-MAGNET")
				request.type = RequestType::TorrentAddMagnet;
			else if (command == "TORRENT-ADD-FILE")
				request.type = RequestType::TorrentAddFile;
			else if (command == "TORRENT-SESSION")
				request.type = RequestType::TorrentSession;
			else
				request.type = RequestType::TorrentDht;

			if (request.type == RequestType::TorrentRemove || request.type == RequestType::TorrentRemoveAll)
			{
				if (request.type == RequestType::TorrentRemove)
				{
					auto id = detail::ParseTorrentId (detail::NextToken (rest));
					if (!id) return i2p::unexpected (id.error ());
					request.torrentId = *id;
				}
				// Old clients can still speak v1. The updated clients put the
				// guard first so an old server rejects it before any deletion.
				if (!rest.empty ())
				{
					auto option = detail::NextToken (rest);
					if (option == "if-revision")
					{
						const auto revision = detail::ParseUnsigned (detail::NextToken (rest));
						if (!revision || !*revision
							|| *revision > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()))
							return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid list revision" });
						request.pageRevision = *revision;
						if (rest.empty ()) return request;
						option = detail::NextToken (rest);
					}
					if (option != "files")
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "unknown remove option" });
					request.deleteFiles = true;
				}
			}
			else if (request.type == RequestType::TorrentCreateV1 || request.type == RequestType::TorrentCreateV2
				|| request.type == RequestType::TorrentCreateV3)
			{
				auto size = detail::ParseUnsigned (detail::NextToken (rest));
				auto privacy = detail::NextToken (rest);
				auto count = detail::ParseUnsigned (detail::NextToken (rest));
				if (!size || *size > MAX_TORRENT_CREATE_PIECE_LENGTH
					|| (*size && (*size < 16384 || (*size & (*size - 1))))
					|| (privacy != "public" && privacy != "private") || !count
					|| *count > MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST)
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid creation options" });
				request.createPieceLength = static_cast<uint32_t> (*size);
				request.createPrivate = privacy == "private";
				for (uint64_t i = 0; i < *count; ++i)
				{
					auto token = detail::NextToken (rest);
					auto split = token.find (':');
					auto tier = detail::ParseUnsigned (token.substr (0, split));
					if (split == std::string_view::npos || !tier || *tier > request.createTrackers.size ()
						|| token.size () <= split + 1 || token.size () > MAX_TORRENT_ARGUMENT_LENGTH)
						return i2p::unexpected (
							ProtocolError { ErrorCode::BadArgument, "invalid creation tracker tier" });
					if (*tier == request.createTrackers.size ()) request.createTrackers.emplace_back ();
					request.createTrackers[static_cast<size_t> (*tier)].emplace_back (token.substr (split + 1));
				}
				if (request.type == RequestType::TorrentCreateV2 || request.type == RequestType::TorrentCreateV3)
				{
					auto comment
						= detail::DecodeMetainfoHex (detail::NextToken (rest), MAX_TORRENT_CREATE_COMMENT_BYTES);
					if (!comment) return i2p::unexpected (comment.error ());
					auto createdBy
						= detail::DecodeMetainfoHex (detail::NextToken (rest), MAX_TORRENT_CREATE_CREATED_BY_BYTES);
					if (!createdBy) return i2p::unexpected (createdBy.error ());
					request.createComment = std::move (*comment);
					request.createCreatedBy = std::move (*createdBy);
				}
				if (request.type == RequestType::TorrentCreateV3)
				{
					auto webCount = detail::ParseUnsigned (detail::NextToken (rest));
					if (!webCount || *webCount > MAX_TORRENT_CREATE_WEB_SEEDS || (request.createPrivate && *webCount))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid creation web seeds" });
					for (uint64_t webIndex = 0; webIndex < *webCount; ++webIndex)
					{
						auto webToken = detail::NextToken (rest);
						if (webToken.empty () || webToken.size () > MAX_TORRENT_CREATE_WEB_SEED_LENGTH
							|| std::any_of (webToken.begin (), webToken.end (),
								[] (unsigned char c) { return c <= 0x20 || c == 0x7f; }))
							return i2p::unexpected (
								ProtocolError { ErrorCode::BadArgument, "invalid creation web seeds" });
						request.createWebSeeds.emplace_back (webToken);
					}
				}
				auto source = detail::ParseRestOfLine (rest);
				if (!source) return i2p::unexpected (source.error ());
				request.argument = std::move (*source);
				rest = { };
			}
			else if (request.type == RequestType::TorrentCreate || request.type == RequestType::TorrentAddMagnet
				|| request.type == RequestType::TorrentAddFile)
			{
				auto argument = detail::ParseRestOfLine (rest);
				if (!argument) return i2p::unexpected (argument.error ());
				request.argument = std::move (*argument);
				rest = { };
			}
			else if (request.type == RequestType::TorrentDetail || request.type == RequestType::TorrentStart
				|| request.type == RequestType::TorrentStop || request.type == RequestType::TorrentPause
				|| request.type == RequestType::TorrentResume || request.type == RequestType::TorrentReannounce
				|| request.type == RequestType::TorrentRecheck
				|| request.type == RequestType::TorrentAddTracker || request.type == RequestType::TorrentRemoveTracker
				|| request.type == RequestType::TorrentCommentsEnable || request.type == RequestType::TorrentCommentAdd
				|| request.type == RequestType::TorrentCommentHide || request.type == RequestType::TorrentCommentUnhide
				|| request.type == RequestType::TorrentFilePriority || request.type == RequestType::TorrentSetComment
				|| request.type == RequestType::TorrentSetCreatedBy)
			{
				if (rest.empty ())
					return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "missing torrent id" });
				auto id = detail::ParseTorrentId (detail::NextToken (rest));
				if (!id) return i2p::unexpected (id.error ());
				request.torrentId = *id;

				if (request.type == RequestType::TorrentDetail && !rest.empty ())
				{
					// Optional trailing page: TORRENT-DETAIL &lt;tunnel&gt; &lt;id&gt;
					// [offset] [limit]. Both bounds are explicit so a hostile
					// client cannot ask the daemon to emit an unbounded slice
					// of the retained comment store. Absent arguments keep the
					// historic response (offset 0, limit 16).
					auto offset = detail::ParseUnsigned (detail::NextToken (rest));
					if (!offset || *offset > MAX_TORRENT_COMMENT_OFFSET)
						return i2p::unexpected (
							ProtocolError { ErrorCode::BadArgument, "comment offset out of range" });
					request.commentOffset = static_cast<uint32_t> (*offset);
					if (!rest.empty ())
					{
						auto limit = detail::ParseUnsigned (detail::NextToken (rest));
						if (!limit || *limit == 0 || *limit > MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST)
							return i2p::unexpected (
								ProtocolError { ErrorCode::BadArgument, "comment limit out of range" });
						request.commentLimit = static_cast<uint32_t> (*limit);
					}
				}

				if (request.type == RequestType::TorrentCommentsEnable)
				{
					auto mode = detail::ParseRestOfLine (rest);
					if (!mode || (*mode != "ON" && *mode != "OFF"))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "expected ON or OFF" });
					request.argument = std::move (*mode);
					rest = { };
				}
				else if (request.type == RequestType::TorrentCommentAdd)
				{
					const auto rating = detail::ParseUnsigned (detail::NextToken (rest));
					if (!rating || *rating > 5)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid comment rating" });
					const auto commentSeparator = rest.find ('|');
					if (commentSeparator == std::string_view::npos)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "expected owner|text" });
					const auto owner = rest.substr (0, commentSeparator);
					const auto text = rest.substr (commentSeparator + 1);
					if (!detail::SafeUtf16Units (owner, MAX_TORRENT_COMMENT_OWNER_UNITS)
						|| !detail::SafeUtf16Units (text, MAX_TORRENT_COMMENT_TEXT_UNITS))
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid comment text" });
					if (text.empty () && !*rating)
						return i2p::unexpected (
							ProtocolError { ErrorCode::BadArgument, "comment text or rating required" });
					request.argument = std::to_string (*rating);
					request.argument.push_back (' ');
					request.argument.append (owner);
					request.argument.push_back ('|');
					request.argument.append (text);
					rest = { };
				}
				else if (request.type == RequestType::TorrentCommentHide
					|| request.type == RequestType::TorrentCommentUnhide)
				{
					const auto token = detail::NextToken (rest);
					const auto commentId = detail::ParseUnsigned (token);
					if (!commentId || !*commentId || *commentId > MAX_TORRENT_COMMENT_ID)
						return i2p::unexpected (ProtocolError { ErrorCode::BadArgument, "invalid comment id" });
					auto trailing = detail::RejectTrailing (rest);
					if (trailing) return i2p::unexpected (*trailing);
					request.argument = std::to_string (*commentId);
					rest = { };
				}
				else if (request.type == RequestType::TorrentAddTracker
					|| request.type == RequestType::TorrentRemoveTracker
					|| request.type == RequestType::TorrentFilePriority
					|| request.type == RequestType::TorrentSetComment
					|| request.type == RequestType::TorrentSetCreatedBy)
				{
					auto argument = detail::ParseRestOfLine (rest);
					if (!argument) return i2p::unexpected (argument.error ());
					request.argument = std::move (*argument);
					rest = { };
				}
			}
		}
		else
		{
			return i2p::unexpected (ProtocolError { ErrorCode::UnknownCommand, "unknown command" });
		}

		if (auto trailing = detail::RejectTrailing (rest)) return i2p::unexpected (*trailing);
		return request;
	}

	enum class RequestLineFeed
	{
		NeedMore,
		Stopped,
		TooLong
	};

	/*
	 * Feed one transport read into a bounded request-line accumulator.
	 *
	 * Complete lines are handed to the callback before the remaining
	 * partial tail is bounded, so a burst of valid pipelined requests is
	 * never rejected because their combined size exceeds one line. A
	 * line above MAX_REQUEST_LINE or a partial tail that can no longer
	 * fit a request line with CRLF returns TooLong with the accumulator
	 * cleared; the transport sends one final error and closes. A false
	 * callback stops processing (QUIT, stop request, send failure or the
	 * per-connection request cap) and clears the accumulator.
	 */
	template <typename OnLine>
	inline RequestLineFeed FeedRequestLines (std::string & pending, std::string_view chunk, OnLine && onLine)
	{
		if (!chunk.empty ()) pending.append (chunk.data (), chunk.size ());
		for (;;)
		{
			const auto newline = pending.find ('\n');
			if (newline == std::string::npos) break;
			std::string_view line (pending.data (), newline);
			if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
			if (line.size () > MAX_REQUEST_LINE)
			{
				pending.clear ();
				return RequestLineFeed::TooLong;
			}
			if (!onLine (line))
			{
				pending.clear ();
				return RequestLineFeed::Stopped;
			}
			pending.erase (0, newline + 1);
		}
		if (pending.size () > MAX_REQUEST_LINE + 1)
		{
			pending.clear ();
			return RequestLineFeed::TooLong;
		}
		return RequestLineFeed::NeedMore;
	}

	/*
	 * Parse one response header line without its trailing newline.
	 *
	 * Accepts only "I2PDTUI/1 OK <len>" and
	 * "I2PDTUI/1 ERR <code> <len>", with <len> at or below
	 * MAX_RESPONSE_PAYLOAD and no trailing fields. The payload is read
	 * separately using the returned length and is untrusted until that
	 * read completes.
	 */
	inline i2p::expected<ResponseHeader, ProtocolError> ParseResponseHeader (std::string_view line)
	{
		if (line.size () > 128)
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "response header too long" });
		const auto separator = line.find ('/');
		if (separator == std::string_view::npos || line.substr (0, separator) != PROTOCOL_NAME)
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "bad response protocol" });

		std::string_view rest = line.substr (separator + 1);
		auto version = detail::ParseVersion (rest);
		if (!version) return i2p::unexpected (version.error ());

		const auto status = detail::NextToken (rest);
		ResponseHeader header { };
		if (status == "OK")
		{
			auto length = detail::ParseUnsigned (detail::NextToken (rest));
			if (!length || *length > MAX_RESPONSE_PAYLOAD)
				return i2p::unexpected (ProtocolError { ErrorCode::ResponseTooLarge, "invalid payload length" });
			header.status = ResponseStatus::Ok;
			header.payloadSize = static_cast<uint32_t> (*length);
			header.errorCode = ErrorCode::None;
		}
		else if (status == "ERR")
		{
			auto code = detail::ParseUnsigned (detail::NextToken (rest));
			auto length = detail::ParseUnsigned (detail::NextToken (rest));
			if (!code || !*code || *code > static_cast<uint64_t> (ErrorCode::Internal) || !length
				|| *length > MAX_RESPONSE_PAYLOAD)
				return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "invalid error response" });
			header.status = ResponseStatus::Error;
			header.errorCode = static_cast<ErrorCode> (*code);
			header.payloadSize = static_cast<uint32_t> (*length);
		}
		else
		{
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "unknown response status" });
		}

		while (!rest.empty () && rest.front () == ' ') rest.remove_prefix (1);
		if (!rest.empty ())
			return i2p::unexpected (ProtocolError { ErrorCode::MalformedRequest, "trailing response data" });
		return header;
	}

	// Field values are escaped so a payload always splits on LF and a
	// field on its first '='. Only backslash, LF and CR need escaping, and
	// '=' is left alone because the splitter takes the first one, so a
	// value may contain '=' unchanged. UnescapeValue deliberately keeps an
	// unknown escape as backslash plus the character, which makes it the
	// exact inverse for every string EscapeValue can produce and never
	// drops input.
	inline std::string EscapeValue (std::string_view value)
	{
		std::string escaped;
		escaped.reserve (value.size ());
		for (char ch : value)
		{
			switch (ch)
			{
			case '\\': escaped += "\\\\"; break;
			case '\n': escaped += "\\n"; break;
			case '\r': escaped += "\\r"; break;
			default: escaped.push_back (ch); break;
			}
		}
		return escaped;
	}

	inline std::string UnescapeValue (std::string_view value)
	{
		std::string decoded;
		decoded.reserve (value.size ());
		for (size_t i = 0; i < value.size (); ++i)
		{
			if (value[i] != '\\' || i + 1 >= value.size ())
			{
				decoded.push_back (value[i]);
				continue;
			}
			switch (value[++i])
			{
			case 'n': decoded.push_back ('\n'); break;
			case 'r': decoded.push_back ('\r'); break;
			case '\\': decoded.push_back ('\\'); break;
			default:
				decoded.push_back ('\\');
				decoded.push_back (value[i]);
				break;
			}
		}
		return decoded;
	}

	/// True when a field name is 1..MAX_FIELD_NAME identifier bytes:
	/// ASCII letters, digits, '.', '_' or '-'. Other names are dropped.
	inline bool ValidFieldName (std::string_view name) noexcept
	{
		if (name.empty () || name.size () > MAX_FIELD_NAME) return false;
		for (const char ch : name)
		{
			const auto value = static_cast<unsigned char> (ch);
			if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9')
				|| value == '.' || value == '_' || value == '-')
				continue;
			return false;
		}
		return true;
	}

	enum class CommandDisposition { Unknown, Ok, Accepted, Error };

	/// Bind an administrative result to the original unframed request.
	/// Several verbs share one semantic action name in version 1.
	inline bool MatchesAdminAction (std::string_view action, std::string_view request) noexcept
	{
		if (!request.starts_with ("ADMIN ")) return false;
		request.remove_prefix (6);
		if (request == "RELOAD TUNNELS") return action == "reload-tunnels";
		auto verb = request.substr (0, request.find (' '));
		if (verb == "ADDRESS-CAS") verb = "ADDRESS-REPLACE";
		else if (verb == "PRIVATE-BIND" || verb == "PRIVATE-REMOVE") verb = "PRIVATE-BINDING";
		else if (verb == "ACCESS-IMPORT" || verb == "ACCESS-REVOKE") verb = "LEASE-ACCESS";
		else if (verb == "RESEED-LOCAL") verb = "RESEED";
		if (verb.empty () || verb.size () != action.size ()) return false;
		for (size_t i = 0; i < verb.size (); ++i)
		{
			const char upper = verb[i];
			if (upper == '-' && action[i] == '-') continue;
			if (upper < 'A' || upper > 'Z' || action[i] != upper - 'A' + 'a') return false;
		}
		return true;
	}

	/// An OK frame only acknowledges delivery. A write requires exactly
	/// one result field. Reject ambiguous fields before a display parser
	/// can discard them, truncate them or keep a later occurrence.
	inline CommandDisposition ParseCommandDisposition (std::string_view payload, std::string_view expectedTunnel = { },
		std::string_view adminRequest = { }) noexcept
	{
		using enum CommandDisposition;
		if (payload.empty () || payload.size () > MAX_RESPONSE_PAYLOAD
			|| payload.find_first_of ("\r\0", 0, 2) != std::string_view::npos)
			return Unknown;
		std::array<std::string_view, 32> names;
		std::optional<std::string_view> code, admin, tunnel, outcome, stale;
		size_t count = 0;
		auto disposition = Unknown;
		while (!payload.empty ())
		{
			const auto end = payload.find ('\n');
			if (end == std::string_view::npos || count == names.size ()) return Unknown;
			const auto line = payload.substr (0, end);
			payload.remove_prefix (end + 1);
			const auto equals = line.find ('=');
			const auto name = line.substr (0, equals);
			if (equals == std::string_view::npos || !ValidFieldName (name)) return Unknown;
			for (size_t i = 0; i < count; ++i)
				if (names[i] == name) return Unknown;
			names[count++] = name;
			const auto token = line.substr (equals + 1);
			if (name == "code") code = token;
			if (name == "admin") admin = token;
			if (name == "tunnel") tunnel = token;
			if (name == "outcome") outcome = token;
			if (name == "page.stale") stale = token;
			if (name == "command.unknown" || (name == "message" && token == "command outcome unknown"))
				return Unknown;
			if (name != "result") continue;
			if (token == "ok") disposition = Ok;
			else if (token == "accepted") disposition = Accepted;
			else if (token == "error") disposition = Error;
			else return Unknown;
		}
		if (stale && (expectedTunnel.empty () || *stale != "1" || disposition != Error)) return Unknown;
		if (!expectedTunnel.empty ())
			return adminRequest.empty () && tunnel == expectedTunnel && !admin && !code && !outcome && disposition != Accepted
				? disposition
				: Unknown;
		// The early argument refusal has no administrative metadata.
		if (disposition == Error && count == 1) return Error;
		if (!admin || admin->empty () || admin->size () > MAX_FIELD_NAME || tunnel || !code
			|| admin->front () == '-' || admin->back () == '-'
			|| admin->find_first_not_of ("abcdefghijklmnopqrstuvwxyz-") != std::string_view::npos
			|| (!adminRequest.empty () && !MatchesAdminAction (*admin, adminRequest)))
			return Unknown;
		// The v1 optional outcome refines a terminal result. A contradictory
		// or unfamiliar value cannot authorize a follow-up action.
		if (outcome)
		{
			const bool success = *outcome == "started" || *outcome == "stopped" || *outcome == "already-running"
				|| *outcome == "already-stopped" || *outcome == "noop";
			const bool failure = *outcome == "disabled" || *outcome == "exists" || *outcome == "unknown";
			if (!(success && disposition == Ok) && !(failure && disposition == Error)) return Unknown;
		}
		if (disposition == Ok && code == "ok") return Ok;
		if (disposition == Accepted && code == "accepted") return Accepted;
		if (disposition == Error
			&& (code == "queue-full" || code == "unavailable" || code == "invalid" || code == "failed"))
			return Error;
		return Unknown;
	}

	/// Append one sanitized, escaped "name=value\n" field. Invalid names
	/// are dropped; control characters other than TAB, LF and CR become
	/// spaces, LF/CR/backslash use their wire escapes, and invalid UTF-8
	/// becomes U+FFFD so every value is valid display text.
	inline void AppendField (std::string & payload, std::string_view name, std::string_view value)
	{
		if (!ValidFieldName (name)) return;
		payload.append (name);
		payload.push_back ('=');
		for (size_t offset = 0; offset < value.size ();)
		{
			const auto scalar = detail::DecodeUtf8Scalar (value, offset);
			if (!scalar.valid)
			{
				payload.append ("\xEF\xBF\xBD");
				++offset;
				continue;
			}
			if (scalar.codePoint == '\\')
				payload.append ("\\\\");
			else if (scalar.codePoint == '\n')
				payload.append ("\\n");
			else if (scalar.codePoint == '\r')
				payload.append ("\\r");
			else if (detail::IsUnsafeControl (scalar.codePoint, true))
				payload.push_back (' ');
			else
				payload.append (value.substr (offset, scalar.length));
			offset += scalar.length;
		}
		payload.push_back ('\n');
	}

	template <typename T>
		requires std::integral<T> || std::same_as<T, bool>
	inline void AppendField (std::string & payload, std::string_view name, T value)
	{
		if constexpr (std::same_as<T, bool>)
			AppendField (payload, name, value ? "1" : "0");
		else
			AppendField (payload, name, std::to_string (value));
	}

	/// Decode an AppendField boolean without retaining the input.
	/// An absent or unfamiliar value leaves the state unknown.
	[[nodiscard]] constexpr std::optional<bool> ParseBooleanField (std::string_view value) noexcept
	{
		if (value == "1") return true;
		if (value == "0") return false;
		return std::nullopt;
	}

	/*
	 * IDENTITY-ART response payload (strict, read-only visual aid):
	 *   art.subject=router|service
	 *   art.identity=canonical 44-char I2P base64 router hash or
	 *                canonical 52-char lowercase base32 destination hash
	 *   art.count=11
	 *   art.line.0=... art.line.10=...
	 * Exactly 11 printable-ASCII lines of 19 columns; total payload is
	 * bounded to 8 KiB. Unknown, duplicate, missing or malformed fields
	 * are rejected. The art is a visual aid only, not identity proof;
	 * the full identity remains visible beside it in the TUI view.
	 */
	struct IdentityArtResponse
	{
		IdentityArtSubject subject = IdentityArtSubject::Router;
		std::string identity;
		std::array<std::string, IDENTITY_ART_LINE_COUNT> lines { };

		static bool ValidLine (std::string_view line) noexcept
		{
			if (line.size () != IDENTITY_ART_LINE_COLUMNS) return false;
			for (const char ch : line)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (byte < 0x20 || byte > 0x7e) return false;
			}
			return true;
		}

		static bool ValidIdentity (IdentityArtSubject subject, std::string_view identity) noexcept
		{
			if (subject == IdentityArtSubject::Router)
			{
				if (identity.size () != 44 || identity.back () != '=') return false;
				auto base64Index = [] (char ch) noexcept -> int
				{
					if (ch >= 'A' && ch <= 'Z') return ch - 'A';
					if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
					if (ch >= '0' && ch <= '9') return ch - '0' + 52;
					if (ch == '-') return 62;
					if (ch == '~') return 63;
					return -1;
				};
				for (size_t i = 0; i < 43; ++i)
					if (base64Index (identity[i]) < 0) return false;
				// The final data character carries two padding bits.
				return base64Index (identity[42]) % 4 == 0;
			}
			return AddressLabel (identity);
		}
	};

	/// Fixed-width display row for one validated art line. Invalid lines
	/// return empty rather than a wrapped or clipped approximation.
	inline std::string IdentityArtDisplayLine (std::string_view line)
	{
		if (!IdentityArtResponse::ValidLine (line)) return { };
		return std::string (IDENTITY_ART_PREFIX_COLUMNS, ' ') + std::string (line);
	}

	/// Column/height gate for the art modal. The art lines are never
	/// wrapped or split: a narrow or short terminal shows a fallback.
	inline bool IdentityArtFits (int width, int height, size_t identityRows = 1) noexcept
	{
		if (width < static_cast<int> (IDENTITY_ART_REQUIRED_COLUMNS)) return false;
		if (!identityRows || height < 0) return false;
		if (identityRows > static_cast<size_t> (height)) return false;
		const auto rows = IDENTITY_ART_CHROME_ROWS - 1 + identityRows + IDENTITY_ART_LINE_COUNT;
		return static_cast<size_t> (height) >= rows;
	}

	/// Read-only modal state. Esc, q or Q closes it; other keys are
	/// swallowed and a resize never discards the loaded art.
	struct IdentityArtView
	{
		std::optional<IdentityArtResponse> content;

		bool Open () const noexcept { return content.has_value (); }
		const IdentityArtResponse * Get () const noexcept { return content ? &*content : nullptr; }
		void Show (IdentityArtResponse value) { content = std::move (value); }
		void Close () noexcept { content.reset (); }
		bool CloseOnKey (int key) noexcept
		{
			if (!content) return false;
			if (key != 27 && key != 'q' && key != 'Q') return false;
			content.reset ();
			return true;
		}
	};

	/// Validate renderer output and serialize the deterministic frame
	/// fields. Returns no value for a malformed line, identity or bound.
	inline std::optional<std::string> EncodeIdentityArtPayload (
		IdentityArtSubject subject, std::string_view identity, std::string_view rendered)
	{
		if (!IdentityArtResponse::ValidIdentity (subject, identity)) return std::nullopt;
		if (rendered.empty () || rendered.size () > IDENTITY_ART_MAX_RENDERED_BYTES) return std::nullopt;
		std::array<std::string_view, IDENTITY_ART_LINE_COUNT> lines { };
		size_t offset = 0;
		for (size_t i = 0; i < lines.size (); ++i)
		{
			const auto newline = rendered.find ('\n', offset);
			if (newline == std::string_view::npos) return std::nullopt;
			const auto line = rendered.substr (offset, newline - offset);
			if (!IdentityArtResponse::ValidLine (line)) return std::nullopt;
			lines[i] = line;
			offset = newline + 1;
		}
		if (offset != rendered.size ()) return std::nullopt;
		std::string payload;
		AppendField (payload, "art.subject", IdentityArtSubjectName (subject));
		AppendField (payload, "art.identity", identity);
		AppendField (payload, "art.count", IDENTITY_ART_LINE_COUNT);
		for (size_t i = 0; i < lines.size (); ++i) AppendField (payload, "art.line." + std::to_string (i), lines[i]);
		if (payload.size () > IDENTITY_ART_MAX_RESPONSE_BYTES) return std::nullopt;
		return payload;
	}

	/// Strictly parse and validate one IDENTITY-ART payload.
	inline std::optional<IdentityArtResponse> ParseIdentityArtPayload (std::string_view payload)
	{
		if (payload.empty () || payload.size () > IDENTITY_ART_MAX_RESPONSE_BYTES) return std::nullopt;
		IdentityArtResponse result;
		bool haveSubject = false, haveIdentity = false, haveCount = false;
		std::array<bool, IDENTITY_ART_LINE_COUNT> haveLine { };
		size_t fields = 0;
		while (!payload.empty ())
		{
			const auto newline = payload.find ('\n');
			if (newline == std::string_view::npos) return std::nullopt;
			const auto line = payload.substr (0, newline);
			payload.remove_prefix (newline + 1);
			const auto equals = line.find ('=');
			if (line.empty () || equals == std::string_view::npos || equals == 0 || equals > MAX_FIELD_NAME)
				return std::nullopt;
			const auto name = line.substr (0, equals);
			if (!ValidFieldName (name)) return std::nullopt;
			const auto value = UnescapeValue (line.substr (equals + 1));
			++fields;
			if (fields > IDENTITY_ART_LINE_COUNT + 3) return std::nullopt;
			if (name == "art.subject")
			{
				if (haveSubject) return std::nullopt;
				if (value == "router")
					result.subject = IdentityArtSubject::Router;
				else if (value == "service")
					result.subject = IdentityArtSubject::Service;
				else
					return std::nullopt;
				haveSubject = true;
			}
			else if (name == "art.identity")
			{
				if (haveIdentity) return std::nullopt;
				result.identity = value;
				haveIdentity = true;
			}
			else if (name == "art.count")
			{
				if (haveCount || value != std::to_string (IDENTITY_ART_LINE_COUNT)) return std::nullopt;
				haveCount = true;
			}
			else if (name.starts_with ("art.line."))
			{
				const auto indexText = name.substr (9);
				const auto index = detail::ParseUnsigned (indexText);
				if (!index || *index >= IDENTITY_ART_LINE_COUNT || indexText.empty ()
					|| (indexText.size () > 1 && indexText.front () == '0'))
					return std::nullopt;
				const auto position = static_cast<size_t> (*index);
				if (haveLine[position] || !IdentityArtResponse::ValidLine (value)) return std::nullopt;
				result.lines[position] = value;
				haveLine[position] = true;
			}
			else
				return std::nullopt;
		}
		if (!haveSubject || !haveIdentity || !haveCount || fields != IDENTITY_ART_LINE_COUNT + 3) return std::nullopt;
		for (const bool seen : haveLine)
			if (!seen) return std::nullopt;
		if (!IdentityArtResponse::ValidIdentity (result.subject, result.identity)) return std::nullopt;
		return result;
	}

	/*
	 * IDENTITY-ICON response payload (strict, read-only visual aid):
	 *   icon.subject=router|service
	 *   icon.identity=canonical 44-char I2P base64 router hash or
	 *                 canonical 52-char lowercase base32 destination hash
	 *   icon.size=16..512 (canonical decimal)
	 *   icon.foreground=rrggbb
	 *   icon.background=rrggbb
	 *   icon.stroke=0|1
	 *   icon.strokecolor=rrggbb (required only when icon.stroke=1)
	 *   icon.patch.0=... icon.patch.8=...
	 * Each patch row is "type,rotation,invert,stroked,vertexCount,x:y,..."
	 * with canonical decimal grid coordinates in 0..4. Exactly nine blocks
	 * in row-major order; total payload is bounded to 8 KiB. Unknown,
	 * duplicate, missing or malformed fields are rejected. The icon is a
	 * visual aid only, not identity proof; the public identity remains
	 * visible beside it in the client view.
	 */
	struct IdentityIconPoint
	{
		uint8_t x = 0;
		uint8_t y = 0;

		friend constexpr bool operator== (const IdentityIconPoint &, const IdentityIconPoint &) = default;
	};

	struct IdentityIconPatch
	{
		uint8_t type = 0;
		uint8_t rotation = 0;
		bool invert = false;
		bool stroked = false;
		uint8_t vertexCount = 0;
		std::array<IdentityIconPoint, IDENTITY_ICON_MAX_VERTICES> vertices { };

		friend constexpr bool operator== (const IdentityIconPatch &, const IdentityIconPatch &) = default;
	};

	struct IdentityIconResponse
	{
		IdentityArtSubject subject = IdentityArtSubject::Router;
		std::string identity;
		int32_t size = IDENTITY_ICON_SIZE;
		uint32_t foreground = 0;
		uint32_t background = 0xffffff;
		bool hasStroke = false;
		uint32_t strokeColor = 0;
		std::array<std::array<IdentityIconPatch, 3>, 3> patches { };

		friend bool operator== (const IdentityIconResponse &, const IdentityIconResponse &) = default;
	};

	inline bool ValidIdentityIconColor (uint32_t color) noexcept
	{
		return color <= 0xffffffu;
	}

	inline std::string IdentityIconColorText (uint32_t color)
	{
		constexpr char HEX_DIGITS[] = "0123456789abcdef";
		std::string text (6, '0');
		for (size_t i = 0; i < 6; ++i) text[5 - i] = HEX_DIGITS[(color >> (4 * i)) & 0x0fu];
		return text;
	}

	inline std::optional<uint32_t> ParseIdentityIconColor (std::string_view text) noexcept
	{
		if (text.size () != 6) return std::nullopt;
		uint32_t color = 0;
		for (char ch : text)
		{
			uint32_t digit = 0;
			if (ch >= '0' && ch <= '9')
				digit = static_cast<uint32_t> (ch - '0');
			else if (ch >= 'a' && ch <= 'f')
				digit = static_cast<uint32_t> (ch - 'a' + 10);
			else
				return std::nullopt;
			color = (color << 4) | digit;
		}
		return color;
	}

	// Canonical unsigned decimal without leading zeros or signs.
	inline std::optional<uint32_t> ParseIdentityIconDecimal (std::string_view text, uint32_t maximum) noexcept
	{
		if (text.empty () || text.size () > 10) return std::nullopt;
		if (text.size () > 1 && text.front () == '0') return std::nullopt;
		uint32_t value = 0;
		for (char ch : text)
		{
			if (ch < '0' || ch > '9') return std::nullopt;
			value = value * 10 + static_cast<uint32_t> (ch - '0');
			if (value > maximum) return std::nullopt;
		}
		return value;
	}

	inline std::optional<IdentityIconPatch> ParseIdentityIconPatch (std::string_view value) noexcept
	{
		std::array<std::string_view, 5 + IDENTITY_ICON_MAX_VERTICES> tokens { };
		size_t count = 0;
		size_t offset = 0;
		for (;;)
		{
			if (count >= tokens.size ()) return std::nullopt;
			const auto comma = value.find (',', offset);
			const auto token
				= comma == std::string_view::npos ? value.substr (offset) : value.substr (offset, comma - offset);
			if (token.empty ()) return std::nullopt;
			tokens[count++] = token;
			if (comma == std::string_view::npos) break;
			offset = comma + 1;
			if (offset >= value.size ()) return std::nullopt;
		}
		if (count < 5) return std::nullopt;
		const auto type = ParseIdentityIconDecimal (tokens[0], 15);
		const auto rotation = ParseIdentityIconDecimal (tokens[1], 3);
		const auto invert = ParseIdentityIconDecimal (tokens[2], 1);
		const auto stroked = ParseIdentityIconDecimal (tokens[3], 1);
		const auto vertexCount
			= ParseIdentityIconDecimal (tokens[4], static_cast<uint32_t> (IDENTITY_ICON_MAX_VERTICES));
		if (!type || !rotation || !invert || !stroked || !vertexCount || *vertexCount < 3) return std::nullopt;
		if (count != 5 + static_cast<size_t> (*vertexCount)) return std::nullopt;
		IdentityIconPatch patch;
		patch.type = static_cast<uint8_t> (*type);
		patch.rotation = static_cast<uint8_t> (*rotation);
		patch.invert = *invert != 0;
		patch.stroked = *stroked != 0;
		patch.vertexCount = static_cast<uint8_t> (*vertexCount);
		for (size_t i = 0; i < patch.vertexCount; ++i)
		{
			const auto vertex = tokens[5 + i];
			if (vertex.size () != 3 || vertex[1] != ':') return std::nullopt;
			const auto x = ParseIdentityIconDecimal (vertex.substr (0, 1), IDENTITY_ICON_MAX_COORDINATE);
			const auto y = ParseIdentityIconDecimal (vertex.substr (2, 1), IDENTITY_ICON_MAX_COORDINATE);
			if (!x || !y) return std::nullopt;
			patch.vertices[i] = IdentityIconPoint { static_cast<uint8_t> (*x), static_cast<uint8_t> (*y) };
		}
		return patch;
	}

	inline bool ValidIdentityIconPatch (const IdentityIconPatch & patch, bool hasStroke) noexcept
	{
		if (patch.type > 15 || patch.rotation > 3 || patch.vertexCount < 3
			|| patch.vertexCount > IDENTITY_ICON_MAX_VERTICES || patch.stroked != hasStroke)
			return false;
		for (size_t i = 0; i < patch.vertexCount; ++i)
		{
			const auto & point = patch.vertices[i];
			if (point.x > IDENTITY_ICON_MAX_COORDINATE || point.y > IDENTITY_ICON_MAX_COORDINATE) return false;
		}
		return true;
	}

	/// Validate and serialize one IDENTITY-ICON response. Returns no value
	/// for an invalid identity, color, bound, patch geometry or an
	/// inconsistent stroke state.
	inline std::optional<std::string> EncodeIdentityIconPayload (const IdentityIconResponse & response)
	{
		if (!IdentityArtResponse::ValidIdentity (response.subject, response.identity)) return std::nullopt;
		if (response.size < IDENTITY_ICON_MIN_SIZE || response.size > IDENTITY_ICON_MAX_SIZE) return std::nullopt;
		if (!ValidIdentityIconColor (response.foreground) || !ValidIdentityIconColor (response.background)
			|| !ValidIdentityIconColor (response.strokeColor))
			return std::nullopt;
		if (!response.hasStroke && response.strokeColor != 0) return std::nullopt;
		for (const auto & row : response.patches)
			for (const auto & patch : row)
				if (!ValidIdentityIconPatch (patch, response.hasStroke)) return std::nullopt;
		std::string payload;
		AppendField (payload, "icon.subject", IdentityArtSubjectName (response.subject));
		AppendField (payload, "icon.identity", response.identity);
		AppendField (payload, "icon.size", response.size);
		AppendField (payload, "icon.foreground", IdentityIconColorText (response.foreground));
		AppendField (payload, "icon.background", IdentityIconColorText (response.background));
		AppendField (payload, "icon.stroke", response.hasStroke ? "1" : "0");
		if (response.hasStroke) AppendField (payload, "icon.strokecolor", IdentityIconColorText (response.strokeColor));
		for (size_t row = 0; row < 3; ++row)
		{
			for (size_t column = 0; column < 3; ++column)
			{
				const auto & patch = response.patches[row][column];
				std::string text = std::to_string (patch.type);
				text += ',';
				text += std::to_string (patch.rotation);
				text += ',';
				text += (patch.invert ? "1" : "0");
				text += ',';
				text += (patch.stroked ? "1" : "0");
				text += ',';
				text += std::to_string (patch.vertexCount);
				for (size_t i = 0; i < patch.vertexCount; ++i)
				{
					text += ',';
					text += std::to_string (patch.vertices[i].x);
					text += ':';
					text += std::to_string (patch.vertices[i].y);
				}
				AppendField (payload, "icon.patch." + std::to_string (row * 3 + column), text);
			}
		}
		if (payload.size () > IDENTITY_ICON_MAX_RESPONSE_BYTES) return std::nullopt;
		return payload;
	}

	/// Strictly parse and validate one IDENTITY-ICON payload. All fields
	/// are validated before a result is returned.
	inline std::optional<IdentityIconResponse> ParseIdentityIconPayload (std::string_view payload)
	{
		if (payload.empty () || payload.size () > IDENTITY_ICON_MAX_RESPONSE_BYTES) return std::nullopt;
		IdentityIconResponse result;
		bool haveSubject = false, haveIdentity = false, haveSize = false;
		bool haveForeground = false, haveBackground = false, haveStroke = false;
		bool haveStrokeColor = false;
		std::array<bool, IDENTITY_ICON_PATCH_COUNT> havePatch { };
		size_t fields = 0;
		while (!payload.empty ())
		{
			const auto newline = payload.find ('\n');
			if (newline == std::string_view::npos) return std::nullopt;
			const auto line = payload.substr (0, newline);
			payload.remove_prefix (newline + 1);
			if (line.empty ()) return std::nullopt;
			for (const char ch : line)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (byte < 0x20 || byte > 0x7e) return std::nullopt;
			}
			const auto equals = line.find ('=');
			if (equals == std::string_view::npos || equals == 0 || equals > MAX_FIELD_NAME) return std::nullopt;
			const auto name = line.substr (0, equals);
			if (!ValidFieldName (name)) return std::nullopt;
			const auto value = UnescapeValue (line.substr (equals + 1));
			++fields;
			if (fields > IDENTITY_ICON_MAX_FIELDS) return std::nullopt;
			if (name == "icon.subject")
			{
				if (haveSubject) return std::nullopt;
				if (value == "router")
					result.subject = IdentityArtSubject::Router;
				else if (value == "service")
					result.subject = IdentityArtSubject::Service;
				else
					return std::nullopt;
				haveSubject = true;
			}
			else if (name == "icon.identity")
			{
				if (haveIdentity) return std::nullopt;
				result.identity = value;
				haveIdentity = true;
			}
			else if (name == "icon.size")
			{
				if (haveSize) return std::nullopt;
				const auto size = ParseIdentityIconDecimal (value, static_cast<uint32_t> (IDENTITY_ICON_MAX_SIZE));
				if (!size || *size < IDENTITY_ICON_MIN_SIZE) return std::nullopt;
				result.size = static_cast<int32_t> (*size);
				haveSize = true;
			}
			else if (name == "icon.foreground" || name == "icon.background" || name == "icon.strokecolor")
			{
				const auto color = ParseIdentityIconColor (value);
				if (!color) return std::nullopt;
				if (name == "icon.foreground")
				{
					if (haveForeground) return std::nullopt;
					result.foreground = *color;
					haveForeground = true;
				}
				else if (name == "icon.background")
				{
					if (haveBackground) return std::nullopt;
					result.background = *color;
					haveBackground = true;
				}
				else
				{
					if (haveStrokeColor) return std::nullopt;
					result.strokeColor = *color;
					haveStrokeColor = true;
				}
			}
			else if (name == "icon.stroke")
			{
				if (haveStroke) return std::nullopt;
				if (value == "0")
					result.hasStroke = false;
				else if (value == "1")
					result.hasStroke = true;
				else
					return std::nullopt;
				haveStroke = true;
			}
			else if (name.starts_with ("icon.patch."))
			{
				const auto indexText = name.substr (11);
				const auto index
					= ParseIdentityIconDecimal (indexText, static_cast<uint32_t> (IDENTITY_ICON_PATCH_COUNT - 1));
				if (!index) return std::nullopt;
				const auto position = static_cast<size_t> (*index);
				if (havePatch[position]) return std::nullopt;
				const auto patch = ParseIdentityIconPatch (value);
				if (!patch) return std::nullopt;
				result.patches[position / 3][position % 3] = *patch;
				havePatch[position] = true;
			}
			else
				return std::nullopt;
		}
		if (!haveSubject || !haveIdentity || !haveSize || !haveForeground || !haveBackground || !haveStroke)
			return std::nullopt;
		if (haveStrokeColor != result.hasStroke) return std::nullopt;
		if (fields != IDENTITY_ICON_MIN_FIELDS + (haveStrokeColor ? 1 : 0)) return std::nullopt;
		for (const bool seen : havePatch)
			if (!seen) return std::nullopt;
		if (!IdentityArtResponse::ValidIdentity (result.subject, result.identity)) return std::nullopt;
		for (const auto & row : result.patches)
			for (const auto & patch : row)
				if (!ValidIdentityIconPatch (patch, result.hasStroke)) return std::nullopt;
		return result;
	}

	inline constexpr int64_t CLOCK_MAX_OFFSET_SECONDS = 3 * 24 * 3600;
	inline constexpr int64_t CLOCK_MAX_OFFSET_MS = CLOCK_MAX_OFFSET_SECONDS * 1000;
	inline constexpr uint32_t CLOCK_MAX_CONSENSUS_AGE_SECONDS = 96 * 3600;

	/// Bounded read-only clock diagnostics from the STATE payload.
	/// Unknown or malformed fields leave known=false and are never
	/// treated as synchronized. Values are display input only; they do
	/// not authorize routing, trust or floodfill decisions.
	struct ClockReport
	{
		bool known = false;
		bool synchronized = false;
		int64_t appliedMs = 0, targetMs = 0;
		bool consensus = false;
		uint32_t consensusAgeSeconds = 0;

		/// Parse a decimal signed value with overflow clamping.
		static std::optional<int64_t> ParseSignedClamped (std::string_view text, int64_t maximum)
		{
			if (text.empty () || text.size () > 32) return std::nullopt;
			bool negative = false;
			if (text.front () == '-')
			{
				negative = true;
				text.remove_prefix (1);
			}
			if (text.empty ()) return std::nullopt;
			for (char ch : text)
				if (ch < '0' || ch > '9') return std::nullopt;
			int64_t result = 0;
			for (char ch : text)
			{
				const int digit = ch - '0';
				if (result > (maximum - digit) / 10)
				{
					result = maximum;
					break;
				}
				result = result * 10 + digit;
			}
			return negative ? -result : result;
		}

		/// Parse an unsigned decimal value with overflow clamping.
		static std::optional<uint32_t> ParseUnsignedClamped (std::string_view text, uint32_t maximum)
		{
			if (text.empty () || text.size () > 32) return std::nullopt;
			for (char ch : text)
				if (ch < '0' || ch > '9') return std::nullopt;
			uint64_t result = 0;
			for (char ch : text)
			{
				const uint32_t digit = static_cast<uint32_t> (ch - '0');
				if (result > (static_cast<uint64_t> (maximum) - digit) / 10)
				{
					result = maximum;
					break;
				}
				result = result * 10 + digit;
			}
			return static_cast<uint32_t> (result);
		}

		static ClockReport Parse (std::string_view synchronizedValue, std::string_view appliedMsValue,
			std::string_view targetMsValue, std::string_view consensusValue, std::string_view consensusAgeSecondsValue)
		{
			ClockReport report;
			const auto synchronized = ParseBooleanField (synchronizedValue);
			if (!synchronized) return report;
			report.known = true;
			if (!*synchronized) return report;
			const auto applied = ParseSignedClamped (appliedMsValue, CLOCK_MAX_OFFSET_MS);
			const auto target = ParseSignedClamped (targetMsValue, CLOCK_MAX_OFFSET_MS);
			if (!applied || !target) return ClockReport { };
			report.synchronized = true;
			report.appliedMs = *applied;
			report.targetMs = *target;
			const auto consensus = ParseBooleanField (consensusValue);
			if (consensus && *consensus)
			{
				if (const auto age = ParseUnsignedClamped (consensusAgeSecondsValue, CLOCK_MAX_CONSENSUS_AGE_SECONDS))
				{
					report.consensus = true;
					report.consensusAgeSeconds = *age;
				}
			}
			return report;
		}

		/// Extract the typed clock fields from a STATE payload. Unknown
		/// fields are ignored and the last duplicate wins, matching the
		/// response-map reader.
		static ClockReport ParsePayload (std::string_view payload)
		{
			std::string_view synchronized, applied, target, consensus, age;
			size_t count = 0;
			while (!payload.empty () && count++ < 8192)
			{
				const auto newline = payload.find ('\n');
				const auto line = newline == std::string_view::npos ? payload : payload.substr (0, newline);
				if (newline == std::string_view::npos)
					payload = { };
				else
					payload.remove_prefix (newline + 1);
				if (line.empty ()) continue;
				const auto equals = line.find ('=');
				if (equals == std::string_view::npos || !equals || equals > MAX_FIELD_NAME) continue;
				const auto name = line.substr (0, equals);
				const auto value = line.substr (equals + 1);
				if (name == "clock.synchronized")
					synchronized = value;
				else if (name == "clock.applied_ms")
					applied = value;
				else if (name == "clock.target_ms")
					target = value;
				else if (name == "clock.consensus")
					consensus = value;
				else if (name == "clock.consensus_age_s")
					age = value;
			}
			return Parse (synchronized, applied, target, consensus, age);
		}
	};

	// Serialise one frame. The payload is not re-checked against
	// MAX_RESPONSE_PAYLOAD here: the daemon verifies the bound while
	// building the payload and substitutes a ResponseTooLarge error frame,
	// and a client only ever parses a frame whose declared length it
	// already accepted.
	inline std::string MakeResponse (
		ResponseStatus status, std::string_view payload, ErrorCode errorCode = ErrorCode::None)
	{
		std::string frame;
		frame.reserve (payload.size () + 64);
		frame.append (PROTOCOL_NAME);
		frame.push_back ('/');
		frame.append (std::to_string (PROTOCOL_VERSION));
		if (status == ResponseStatus::Ok)
		{
			frame.append (" OK ");
			frame.append (std::to_string (payload.size ()));
		}
		else
		{
			frame.append (" ERR ");
			frame.append (std::to_string (static_cast<uint32_t> (errorCode)));
			frame.push_back (' ');
			frame.append (std::to_string (payload.size ()));
		}
		frame.append ("\n");
		frame.append (payload);
		return frame;
	}

	inline std::string MakeErrorResponse (ErrorCode code, std::string_view message)
	{
		return MakeResponse (ResponseStatus::Error, message, code);
	}
}
}

#endif // TUI_PROTOCOL_H__
