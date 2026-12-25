/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiServerCommon.
 *
 * Declares the transport-independent TUI request dispatcher and its
 * result type. Both the UNIX socket and Windows named-pipe servers must
 * pass every request line through this entry point, including embedded
 * torrent import.
 */

#ifndef TUI_SERVER_COMMON_H__
#define TUI_SERVER_COMMON_H__

#include <string>
#include <string_view>
#include <span>
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <functional>
#include "TuiProtocol.h"
#include "SybilService.h"

namespace i2p
{
namespace tui
{
	/*
	 * Closed set of router-wide administrative operations.
	 *
	 * Every variant carries only bounded, typed data. There is deliberately
	 * no generic option writer, arbitrary filesystem path, unbounded or
	 * generic URL, or command string. Typed fields carry validated
	 * command-specific operands such as host labels and patterns, full
	 * base64 destinations, service names, router hashes and bounded http(s)
	 * subscription URLs. Adding an operation is a source change reviewed at
	 * the local-IPC trust boundary.
	 */
	enum class AdminCommandKind : uint8_t
	{
		Reseed = 0,
		CancelReseed,
		LeaseAccess,
		ShutdownGraceful,
		ShutdownImmediate,
		ShutdownCancel,
		Restart,
		ReloadTunnels,
		SetTunnel,
		HTTPAgent,
		HTTPGzip,
		PreviewListenerTLS,
		ApplyListenerTLS,
		BatchTunnels,
		PreviewPool,
		ApplyPool,
		SaveTunnel,
		RetireTunnel,
		PreviewTunnels,
		ApplyTunnels,
		Bandwidth,
		Share,
		Transit,
		Online,
		LogReopen,
		LogLevel,
		LogWindow,
		AddressAdd,
		AddressRemove,
		AddressBlock,
		AddressUnblock,
		HostsCommit,
		AddressReview,
		AddressChoice,
		AddressNote,
		// Resolve one stored merge conflict by exact name, offered label
		// and current book revision. `enabled` adopts the offered
		// destination; false keeps the current binding and dismisses the
		// row without writing a tombstone.
		AddressConflict,
		PrivateBinding,
		// One configured client or server tunnel, addressed by its unique
		// service name. Both are idempotent; the executor reports whether the
		// tunnel changed state.
		TunnelStart,
		TunnelStop,
		// In-memory router ban (until restart) and address-book subscription
		// source administration. Both carry bounded text only.
		NetDbBan,
		NetDbUnban,
		AddressSubAdd,
		AddressSubRemove,
		SetFamily,
		PeerTest,
		NetworkPolicy,
		HttpAccountsReload,
		SamAccountsReload,
		BlocklistReload,
		// Consume one config preview ticket on the admin queue, then
		// delegate to an existing typed live handler. It is not generic
		// configuration mutation.
		ConfigApply,
		// Start or stop one built-in client service for the current run.
		// Runtime state is ephemeral and never rewrites configuration.
		ServiceSet,
		// Signal the daemon-owned Sybil service to run once. `value` is
		// 1 for an ALL override and 0 for the configured default.
		SybilRun
	};

	/*
	 * Discrete outcome of a verb that can report more than
	 * success/failure.
	 * Only the operations listed below publish one; every other verb
	 * reports through AdminResultCode alone. The spellings are protocol
	 * tokens and are never translated.
	 */
	enum class AdminOutcome : uint8_t
	{
		None = 0,
		Started,
		Stopped,
		AlreadyRunning,
		AlreadyStopped,
		Unknown, // no configured tunnel with that name
		Disabled, // reseed is disabled by configuration
		Exists, // ADDRESS-ADD found the name without a replace request
		Noop // CONFIG-APPLY found the live value already effective
	};

	inline std::string_view AdminOutcomeName (AdminOutcome outcome)
	{
		switch (outcome)
		{
		case AdminOutcome::None: return "";
		case AdminOutcome::Started: return "started";
		case AdminOutcome::Stopped: return "stopped";
		case AdminOutcome::AlreadyRunning: return "already-running";
		case AdminOutcome::AlreadyStopped: return "already-stopped";
		case AdminOutcome::Unknown: return "unknown";
		case AdminOutcome::Disabled: return "disabled";
		case AdminOutcome::Exists: return "exists";
		case AdminOutcome::Noop: return "noop";
		default: return "";
		}
	}

	struct AdminCommand
	{
		AdminCommandKind kind = AdminCommandKind::Reseed;
		// Bandwidth: ASCII class letter. Share: 0..100.
		// LogLevel: zero-based index into the fixed level table.
		int32_t value = 0;
		// Transit: requested acceptance state.
		// SetFamily: true edits the next-start reference only.
		// Reseed: true selects the fixed signed SU3 inbox only.
		// AddressAdd: true re-points an existing name (ADDRESS-REPLACE);
		// false reports `exists` instead of overwriting.
		bool enabled = false;
		// Validated, NUL-terminated fixed storage. NetDb ban/unban store the
		// base64 router hash in `name`; tunnel start/stop store the service
		// name there; address add/replace store the full base64 destination
		// in `destination`; subscription add/remove store the validated URL
		// there (bounded by the address book to MAX_SUBSCRIPTION_URL_LENGTH);
		// managed tunnel save/retire store the validated profile record
		// there. The queue copies this struct and never allocates for a
		// submission.
		char name[256] = { };
		// AddressNote carries a 52-byte label followed by UTF-8.
		// AddressConflict carries the canonical 52-byte offered label.
		// Full base64 destinations, bounded subscription URLs, family names
		// and managed tunnel profile records also use this field; its size
		// matches MAX_ADDRESS_DESTINATION_LENGTH + 1.
		char destination[1025] = { };
		uint64_t addressRevision = 0;
		// ServiceSet: closed built-in service identifier. Added at the end
		// so existing positional AdminCommand aggregate initializers keep
		// their field order.
		AdminServiceId service = AdminServiceId::Sam;
	};

	enum class AdminResultCode : uint8_t
	{
		Ok = 0,
		Accepted, // queued/executing; the IPC wait expired first
		QueueFull,
		Unavailable, // daemon not started or queue stopped
		Invalid,
		Failed
	};

	inline std::string_view AdminResultCodeName (AdminResultCode code)
	{
		switch (code)
		{
		case AdminResultCode::Ok: return "ok";
		case AdminResultCode::Accepted: return "accepted";
		case AdminResultCode::QueueFull: return "queue-full";
		case AdminResultCode::Unavailable: return "unavailable";
		case AdminResultCode::Invalid: return "invalid";
		case AdminResultCode::Failed: return "failed";
		default: return "failed";
		}
	}

	struct AdminCommandResult
	{
		AdminResultCode code = AdminResultCode::Failed;
		// Set only by the verbs with a discrete outcome; None means the verb
		// reports through `code` alone.
		AdminOutcome outcome = AdminOutcome::None;
		int32_t value = 0;
		// Transit: applied acceptance state. Tunnel start/stop and
		// ServiceSet: running state after the command.
		bool enabled = false;
		// Fixed storage: the IPC thread only copies, never allocates, this.
		// messageLength makes the valid prefix explicit so serialization
		// never performs an unbounded strlen on the fixed array.
		// 32 review characters + 64 leaf digest characters + NUL.
		char message[97] = { };
		size_t messageLength = 0;
	};

	/*
	 * Executes one command on the daemon-owned administrative thread. The
	 * callback must not block the IPC transport and must fill a typed
	 * result.
	 */
	using AdminCommandExecutor = void (*) (const AdminCommand &, AdminCommandResult &);

	/// Running/configured snapshot for one built-in service. The provider
	/// only reports booleans; it never exposes listener sockets or secrets.
	struct RuntimeServiceAvailability
	{
		bool running = false;
		bool configured = false;
	};

	/*
	 * Optional daemon-owned read callback for the I2PControl service,
	 * which lives outside ClientContext. Return false/false when no
	 * daemon provider is installed (for example in a transport-only test).
	 * The callback must be non-blocking and thread-safe.
	 */
	using I2PControlStatusProvider = RuntimeServiceAvailability (*)();
	void SetI2PControlStatusProvider (I2PControlStatusProvider provider);

	/// Optional daemon-owned read callbacks for the bounded Sybil report.
	/// The status callback must be non-blocking; the report callback copies
	/// the last immutable analyzer report into the output argument.
	using SybilStatusProvider = i2p::daemon::SybilServiceStatus (*)();
	using SybilReportProvider = bool (*) (i2p::data::SybilReport & report);
	void SetSybilProviders (SybilStatusProvider status, SybilReportProvider report);

	/// A named managed profile or "new" for an unclaimed draft.
	/// No identity data is included. External names fail at save.
	std::string TunnelProfile (std::string_view name);

	/// Return at most 16 rows with generation tickets. Only server
	/// endpoints expose their own public address.
	std::string TunnelInventoryPage (size_t offset);
	/// Return up to 16 live rows without labels or destination data.
	std::string PoolPage (size_t offset);
	/// Parse a router filter, page offset and revision. Return only
	/// numeric types and caps, or an empty string on invalid input.
	std::string RouterTypesPage (std::string_view input);
	/// After explicit consent, return an unsigned ZIP of 50 public
	/// records, or empty on refusal. Never receive a filesystem path.
	std::string ExportReseed ();
	/// Empty means refused. Accepted is unresolved. A successful
	/// preview returns one apply ticket, an applied edit returns ok.
	std::string SubmitPoolEdit (bool apply, std::string_view input);

	/// Return the requested live leaf validity and SHA-256 digest.
	/// A stale ticket or unavailable certificate returns empty.
	std::string TunnelCertificate (std::string_view ticket);

	/// Queue a compression review or change. Return a report,
	/// "ok", "accepted", "failed" or empty on invalid input/output.
	std::string SubmitHTTPGzip (std::string_view input);
	/// Return a bounded proxy review or a closed edit outcome.
	std::string SubmitHTTPAgent (std::string_view input);

	/// Queue a listener preview or apply. Return the preview
	/// token and leaf digest, "ok", "accepted", "failed" or empty.
	std::string SubmitListenerTLS (bool apply, std::string_view ticket);

	/// Return ordered outcome bytes, "accepted" for an unresolved
	/// submission or empty on refusal. Never retry automatically.
	std::string SubmitTunnelBatch (std::string_view input);

	/// Copy up to 16 public service names and closed change tokens.
	/// A stale revision yields an empty page without retrying.
	std::string TunnelReportPage (int32_t revision, size_t offset);

	inline constexpr size_t ADMIN_COMMAND_QUEUE_CAPACITY = 8;
	inline constexpr auto ADMIN_COMMAND_TIMEOUT = std::chrono::milliseconds (2000);

	/// Read-only queue availability for status panels.
	struct AdminQueueStatus
	{
		bool running = false;
		bool busy = false;
		size_t pending = 0;
		size_t capacity = ADMIN_COMMAND_QUEUE_CAPACITY;
	};

	// Start/stop the single daemon-owned executor. Start fails if it is
	// already running or the executor is null. The queue is fixed-capacity
	// and Submit never allocates.
	bool StartAdminCommandQueue (AdminCommandExecutor executor);
	void StopAdminCommandQueue ();
	/// Snapshot queue state under the queue mutex; no allocation occurs.
	AdminQueueStatus GetAdminQueueStatus ();

	/// Redact secret-key values and sanitize one recent log line for the
	/// local administrative wire. The result is bounded to 512 bytes.
	std::string SanitizeTuiLogText (std::string_view text);

	/// Test seam: replace the steady clock used for config preview
	/// ticket expiry. An empty callable restores the production clock.
	/// The hook never changes ticket authority, revision or generation
	/// checks.
	void SetConfigPreviewTicketClockForTesting (
		std::function<std::chrono::steady_clock::time_point ()> clock);

	/*
	 * Enqueue one typed command and wait up to timeout for its result.
	 *
	 * A timeout does not cancel an accepted command: it returns Accepted
	 * while the daemon-owned thread continues. QueueFull and Unavailable
	 * are reported without waiting. A waiter whose slot was retired
	 * by Stop returns Unavailable even after a restart. It cannot
	 * consume or discard a new command's result.
	 */
	AdminCommandResult SubmitAdminCommand (const AdminCommand & command, std::chrono::milliseconds timeout);

	/*
	 * Enqueue one typed command without waiting for its result.
	 *
	 * Ok means the command was queued and will run once; the result is
	 * discarded. QueueFull and Unavailable mean no execution was
	 * scheduled. The command must be self-contained and cannot rely on
	 * a result or retry after the caller returns.
	 */
	AdminResultCode TryEnqueueAdminCommand (const AdminCommand & command);

	/*
	 * Result of handling one request line.
	 *
	 * The response is already framed and length-checked by the protocol
	 * helpers; transports only have to write it verbatim. A true
	 * closeConnection means the peer asked to end the session (QUIT).
	 */
	struct DispatchResult
	{
		std::string response;
		bool closeConnection = false;
	};

	/// Per-connection authority minted by the trusted transport
	/// after admission. Never take this value from a wire field.
	std::string NewHostsOwner ();

	/*
	 * Validate and execute one newline-free request line.
	 *
	 * This is the only protocol entry point. Both the UNIX-domain socket
	 * and the Windows named-pipe transports must call it; neither may
	 * build snapshots or execute commands itself.
	 *
	 * All exceptions are translated into an Internal error frame here. The
	 * transports must nevertheless wrap their own per-client buffering and
	 * send loop in catch(...): a bad_alloc in transport state must close
	 * one client, not unwind through std::thread and terminate the router.
	 */
	/// Omitting the owner disables reviewed file transfers.
	DispatchResult Dispatch (std::string_view line, std::string_view owner = {});
	// Embedded administration only: caller must establish the same local
	// application authority as Dispatch. Bytes are metainfo, never a path.
	DispatchResult ImportTorrent (uint32_t tunnelIndex, std::span<const uint8_t> content);
}
}

#endif // TUI_SERVER_COMMON_H__
