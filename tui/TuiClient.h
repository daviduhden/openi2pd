/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiClient.
 *
 * Declares the local IPC client used by i2pd-tui, including
 * command-line parsing, endpoint resolution and a framed request API.
 * Requests return either a payload or a typed transport, protocol or
 * remote error so callers can distinguish recoverable daemon errors
 * from a broken connection.
 */

#ifndef I2PD_TUI_CLIENT_H__
#define I2PD_TUI_CLIENT_H__

#include "Expected.h"
#include "Dashboard.h"
#include "ConsoleRequest.h"
#include "LogText.h"
#include "TuiProtocol.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p
{
namespace tui
{
	/// Count UTF-16 code units for the shared ut_comment limits.
	/// Invalid UTF-8, C0/DEL/C1 controls and scalars above U+10FFFF
	/// fail closed with `static_cast<size_t>(-1)`.
	inline size_t Utf16Units (std::string_view text)
	{
		size_t units = 0;
		for (size_t i = 0; i < text.size ();)
		{
			auto ch = static_cast<unsigned char> (text[i++]);
			uint32_t cp = ch;
			size_t extra = 0;
			if (ch < 0x80)
			{
				if (ch < 0x20 || ch == 0x7f) return static_cast<size_t> (-1);
			}
			else if (ch >= 0xC2 && ch <= 0xDF)
			{
				cp = ch & 0x1F;
				extra = 1;
			}
			else if (ch >= 0xE0 && ch <= 0xEF)
			{
				cp = ch & 0x0F;
				extra = 2;
			}
			else if (ch >= 0xF0 && ch <= 0xF4)
			{
				cp = ch & 0x07;
				extra = 3;
			}
			else
				return static_cast<size_t> (-1);
			if (extra > text.size () - i) return static_cast<size_t> (-1);
			for (size_t n = 0; n < extra; ++n)
			{
				auto next = static_cast<unsigned char> (text[i++]);
				if ((next & 0xC0) != 0x80) return static_cast<size_t> (-1);
				cp = (cp << 6) | (next & 0x3F);
			}
			if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF
				|| (cp >= 0xD800 && cp <= 0xDFFF) || cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
				return static_cast<size_t> (-1);
			units += cp >= 0x10000 ? 2 : 1;
		}
		return units;
	}

	/// Validate one trimmed `rating author|text` local comment operand.
	/// An empty author is anonymous. A nonempty rating may have empty
	/// text (a rating-only comment); rating 0 still requires nonempty
	/// text, matching the daemon's local-comment store.
	inline bool ValidLocalCommentInput (std::string_view value)
	{
		if (value.size () < 3 || value.size () > 2048 || value[0] < '0' || value[0] > '5' || value[1] != ' ')
			return false;
		const auto separator = value.find ('|');
		if (separator == std::string_view::npos || separator < 2) return false;
		const auto owner = Utf16Units (value.substr (2, separator - 2));
		const auto text = Utf16Units (value.substr (separator + 1));
		if (owner == static_cast<size_t> (-1) || text == static_cast<size_t> (-1) || owner > 32 || text > 512)
			return false;
		if (value[0] == '0' && separator + 1 == value.size ()) return false;
		return true;
	}

	/// Number of decimal digits in a nonnegative integer.
	constexpr size_t DecimalDigits (uint32_t value)
	{
		size_t digits = 1;
		while (value >= 10)
		{
			value /= 10;
			++digits;
		}
		return digits;
	}

	/// Bytes prepended before the command text in one request line.
	inline constexpr size_t REQUEST_LINE_PREFIX_SIZE = PROTOCOL_NAME.size () + 1 + DecimalDigits (PROTOCOL_VERSION) + 1;

	/// Whether a command fits the protocol's line ceiling.
	inline constexpr bool RequestLineFits (size_t commandSize)
	{
		return commandSize <= MAX_REQUEST_LINE - REQUEST_LINE_PREFIX_SIZE;
	}

	/// Keep peer diagnostics on one bounded line. A valid frame
	/// alone cannot guarantee redaction by a different daemon.
	inline std::string RemoteDiagnostic (std::string_view message)
	{
		return i2p::log::text::Flatten (i2p::log::text::Redact (message), 512, false, i2p::log::text::Truncated);
	}

	/// Refine a v1 receipt before either client reports completion.
	/// Compare the daemon's typed state with the original operation.
	/// The borrowed request and reply are used only during this call.
	inline CommandDisposition ClientDisposition (std::string_view payload, std::string_view expectedTunnel,
		std::string_view adminRequest)
	{
		using enum CommandDisposition;
		const auto result = ParseCommandDisposition (payload, expectedTunnel, adminRequest);
		if (result == Unknown || adminRequest.empty ()) return result;

		// The protocol parser has established complete, unique fields.
		// Consume every token before any display truncation. Each
		// administrative verb accepts only the fields emitted for it by
		// BuildAdminCommandResult; unknown keys and fields from another
		// operation make the receipt unknown, for success and failure alike.
		constexpr uint32_t fieldValue = 1U << 0;
		constexpr uint32_t fieldOutcome = 1U << 1;
		constexpr uint32_t fieldRunning = 1U << 2;
		constexpr uint32_t fieldTransit = 1U << 3;
		constexpr uint32_t fieldOnline = 1U << 4;
		constexpr uint32_t fieldReopened = 1U << 5;
		constexpr uint32_t fieldService = 1U << 6;
		uint32_t seen = 0;
		bool unknownField = false;
		std::string_view adminAction, value, outcome, running, transit, online, reopened, service;
		while (!payload.empty ())
		{
			const auto end = payload.find ('\n');
			const auto line = payload.substr (0, end);
			payload.remove_prefix (end + 1);
			const auto split = line.find ('=');
			const auto key = line.substr (0, split);
			const auto token = line.substr (split + 1);
			if (key == "value")
			{
				value = token;
				seen |= fieldValue;
			}
			else if (key == "outcome")
			{
				outcome = token;
				seen |= fieldOutcome;
			}
			else if (key == "running")
			{
				running = token;
				seen |= fieldRunning;
			}
			else if (key == "transit")
			{
				transit = token;
				seen |= fieldTransit;
			}
			else if (key == "online")
			{
				online = token;
				seen |= fieldOnline;
			}
			else if (key == "reopened")
			{
				reopened = token;
				seen |= fieldReopened;
			}
			else if (key == "service")
			{
				service = token;
				seen |= fieldService;
			}
			else if (key == "admin") adminAction = token;
			else if (key != "result" && key != "code" && key != "message") unknownField = true;
		}
		// An early argument refusal carries only result=error. Every other
		// administrative response must name its action and stay within the
		// closed field set for that action.
		if (adminAction.empty ()) return result == Error ? Error : Unknown;
		if (unknownField) return Unknown;
		const bool outcomeAction
			= adminAction == "reseed" || adminAction == "tunnel-start" || adminAction == "tunnel-stop"
			  || adminAction == "tunnel-set" || adminAction == "address-add"
			  || adminAction == "address-replace" || adminAction == "config-apply"
			  || adminAction == "service-set" || adminAction == "sybil-run";
		const bool runningAction
			= adminAction == "service-set" || adminAction == "tunnel-start" || adminAction == "tunnel-stop";
		if ((seen & fieldOutcome) && !outcomeAction) return Unknown;
		if ((seen & fieldService) && adminAction != "service-set") return Unknown;
		if ((seen & fieldRunning) && !runningAction) return Unknown;
		if ((seen & fieldTransit) && adminAction != "transit") return Unknown;
		if ((seen & fieldOnline) && adminAction != "online") return Unknown;
		if ((seen & fieldReopened) && adminAction != "log-reopen") return Unknown;
		if (result == Error) return Error;

		const auto only = [seen] (uint32_t allowed) { return (seen & ~allowed) == 0; };
		const auto operand = adminRequest.substr (adminRequest.rfind (' ') + 1);
		const bool enabled = operand == "ON";
		const auto bit = enabled ? "1" : "0";
		if (result == Accepted)
		{
			// A queued operation has no terminal transition to compare.
			// Field names are already restricted above; reject a present
			// state token that contradicts the request.
			if ((seen & fieldOnline) && online != bit) return Unknown;
			if ((seen & fieldTransit) && transit != bit) return Unknown;
			if ((seen & fieldRunning) && running != bit) return Unknown;
			if ((seen & fieldReopened) && reopened != "1") return Unknown;
			if (seen & fieldService)
			{
				if (!ParseAdminServiceId (service)
					|| !adminRequest.starts_with ("ADMIN SERVICE-SET "))
					return Unknown;
				const auto target = adminRequest.substr (std::string_view ("ADMIN SERVICE-SET ").size ());
				if (!target.starts_with (service) || target.substr (service.size ()) != (enabled ? " ON" : " OFF"))
					return Unknown;
			}
			return Accepted;
		}
		if (adminRequest.starts_with ("ADMIN SERVICE-SET "))
		{
			const auto target = adminRequest.substr (std::string_view ("ADMIN SERVICE-SET ").size ());
			if (result != Ok || !only (fieldValue | fieldOutcome | fieldRunning | fieldService)
				|| !ParseAdminServiceId (service) || !target.starts_with (service)
				|| target.substr (service.size ()) != (enabled ? " ON" : " OFF") || value != bit || running != bit)
				return Unknown;
			const bool matched = enabled ? outcome == "started" || outcome == "already-running"
										 : outcome == "stopped" || outcome == "already-stopped";
			return matched ? Ok : Unknown;
		}
		if (adminRequest.starts_with ("ADMIN ONLINE "))
			return result == Ok && only (fieldValue | fieldOnline) && online == bit && outcome.empty () ? Ok : Unknown;
		if (adminRequest.starts_with ("ADMIN TRANSIT "))
			return result == Ok && only (fieldValue | fieldTransit) && transit == bit && outcome.empty () ? Ok
																										: Unknown;
		if (adminRequest == "ADMIN LOG-REOPEN")
			return result == Ok && only (fieldValue | fieldReopened) && reopened == "1" && outcome.empty () ? Ok
																										: Unknown;
		if (adminRequest.starts_with ("ADMIN SHARE ") || adminRequest.starts_with ("ADMIN TUNNEL-APPLY "))
		{
			const auto requested = detail::ParseUnsigned (operand);
			return result == Ok && only (fieldValue) && requested && value == std::to_string (*requested)
					&& outcome.empty ()
				? Ok : Unknown;
		}
		if (adminRequest.starts_with ("ADMIN LOGLEVEL "))
		{
			const auto index = detail::AdminLogLevelIndex (operand);
			return result == Ok && only (fieldValue) && index && value == std::to_string (*index) && outcome.empty ()
				? Ok : Unknown;
		}
		if (adminRequest.starts_with ("ADMIN BANDWIDTH "))
		{
			// Daemon reports the selected kB/s limit after calling
			// RouterContext::SetBandwidth(char).
			constexpr std::string_view classes = "KLMNOPX";
			constexpr std::array<std::string_view, 7> limits { "12", "48", "64", "128", "256", "2048", "1000000" };
			const auto index = classes.find (operand);
			return result == Ok && only (fieldValue) && operand.size () == 1 && index < limits.size ()
					&& value == limits[index] && outcome.empty ()
				? Ok : Unknown;
		}
		if (adminRequest == "ADMIN HTTP-ACCOUNTS-RELOAD" || adminRequest == "ADMIN BLOCKLIST-RELOAD")
			return result == Ok && only (fieldValue) && outcome.empty () ? Ok : Unknown;
		// A scheduled peer test and an enqueued account reload
		// still need a later observation on their own workers.
		if (adminRequest.starts_with ("ADMIN PEERTEST ") || adminRequest == "ADMIN SAM-ACCOUNTS-RELOAD")
			return result == Ok && only (fieldValue) && outcome.empty () ? Accepted : Unknown;
		return result;
	}

	/// Require the failure list to describe exactly the failed items.
	/// An omitted, contradictory or stale result retains all marks.
	inline std::vector<std::pair<int, std::string>> BatchReceipt (std::string_view outcomes, uint64_t revision,
		uint64_t expectedRevision, const std::set<int> & selected, std::optional<std::string_view> failed)
	{
		auto items = ParseTorrentOutcomes (outcomes, revision, expectedRevision, selected);
		std::string expected;
		for (const auto & [id, status] : items)
			if (status != "accepted" && status != "unchanged")
			{
				if (!expected.empty ()) expected += ' ';
				expected += std::to_string (id);
			}
		if (failed ? expected.empty () || *failed != expected : !expected.empty ()) return { };
		return items;
	}

	/// Reconcile the selected comment page after one torrent detail
	/// response. A non-comment `TORRENT-PAGE` response carries a default
	/// comments slice (offset 0) and must not rewind the selected page.
	inline int NextTorrentCommentOffset (
		int current, bool commentResponse, bool hasComments, uint64_t total, uint64_t count, uint64_t offset)
	{
		if (!hasComments || !commentResponse) return current;
		total = std::min<uint64_t> (total, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET) + 1);
		count = std::min<uint64_t> (count, static_cast<uint64_t> (MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST));
		offset = std::min<uint64_t> (offset, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET));
		if (count == 0 && total > 0 && offset > 0)
		{
			const auto page = static_cast<uint64_t> (MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
			const auto clamped
				= std::min<uint64_t> (((total - 1) / page) * page, static_cast<uint64_t> (MAX_TORRENT_COMMENT_OFFSET));
			return static_cast<int> (clamped);
		}
		return static_cast<int> (offset);
	}

	struct ClientOptions
	{
		std::string socketPath;
		std::string dataDir;
		std::string configPath;
		std::string language;
		bool showHelp = false;
		bool showVersion = false;
		Dashboard dashboard { };
		bool watchProgress = false;
		std::optional<console::Operation> operation;
		bool json = false;
		// Overrides are applied once at startup, after loading private
		// preferences. The daemon configuration remains read-only.
		std::string keymap, theme;
		std::optional<bool> mouse;
		bool noPreferences = false, explicitDashboard = false, explicitLanguage = false, explicitDataDir = false;
		bool compact = false, privacy = false, ascii = false;
	};

	/*
	 * Parse command line options without depending on the router's
	 * config code. */
	i2p::expected<ClientOptions, std::string> ParseOptions (int argc, char * argv[]);

	/*
	 * Resolve the local IPC endpoint from --socket, the config file, or
	 * the data dir. */
	i2p::expected<ClientOptions, std::string> ResolveSocket (ClientOptions options);

	/// @brief Failure classification for one request.
	///
	/// The distinction matters to callers: Remote means the daemon
	/// understood the verb and rejected it, so the connection is still
	/// usable and the UI can show a status message.
	/// Transport/Protocol/NotConnected mean the channel itself is unusable
	/// and the caller must reconnect before the next request.
	enum class RequestErrorKind
	{
		NotConnected,
		Transport,
		Protocol,
		Remote,
		/// The command was rejected locally (line break or oversized
		/// request line) before anything was sent; the channel stays
		/// usable.
		Local
	};

	struct RequestError
	{
		RequestErrorKind kind;
		std::string message;
		ErrorCode code = ErrorCode::None;

		/// Internal or oversized replies can fail after dispatch. Only
		/// syntax and admission errors prove refusal before execution.
		bool MayHaveApplied () const noexcept
		{
			if (kind == RequestErrorKind::Remote)
				return code == ErrorCode::Internal || code == ErrorCode::ResponseTooLarge || code == ErrorCode::None;
			return kind == RequestErrorKind::Protocol || kind == RequestErrorKind::Transport;
		}
	};

	/// @brief Single-threaded synchronous client for the local TUI
	/// endpoint.
	/// One request may be in flight at a time: the wire protocol has no
	/// request ids, so a caller must not issue a second command before the
	/// previous reply was consumed. The TUI transfers exclusive ownership
	/// to SnapshotChannel for one background read. The console thread
	/// must collect that reply before an administrative exchange.
	///
	/// Connect resolves a Unix socket (POSIX) or the derived local named
	/// pipe (Windows). Both platforms apply a bounded connect and
	/// per-request deadline; on Windows the server process identity is
	/// additionally verified before the first command.
	///
	/// @warning Not copyable and not safe to share across threads.
	class Client
	{
	public:
		explicit Client (std::string socketPath);
		~Client ();

		Client (const Client &) = delete;
		Client & operator= (const Client &) = delete;

		bool IsConnected () const;
		i2p::expected<void, std::string> Connect ();
		void Disconnect ();

		/*
			 * Send one command and return its response payload. Transport and
			 * protocol failures close the connection and report the matching
			 * kind. A well-formed remote error response keeps the connection
			 * usable and is reported as RequestErrorKind::Remote. A locally
			 * rejected command reports Local without changing the channel.
			 * One absolute deadline bounds the whole write/read exchange, not
			 * each syscall.
			 */
		i2p::expected<std::string, RequestError> Request (std::string_view command);

	private:
		class Impl;
		std::unique_ptr<Impl> m_Impl;
	};
}
}

#endif // I2PD_TUI_CLIENT_H__
