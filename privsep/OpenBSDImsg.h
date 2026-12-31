/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: OpenBSDImsg.
 *
 * Declares the OpenBSD imsg adapter, which carries the same versioned
 * worker frames over native imsg message boundaries and SCM_RIGHTS. It
 * stays separate from the portable seqpacket channel and is available
 * only on OpenBSD.
 *
 * The adapter enforces the same frame version/type allowlist, absolute
 * deadlines, registry descriptor policy and endpoint refusal budget as
 * the portable Channel, within the native MAX_IMSGSIZE ceiling and the
 * connection-scoped getpeereid authentication available on OpenBSD.
 */

#ifndef I2PD_PRIVSEP_OPENBSD_IMSG_H__
#define I2PD_PRIVSEP_OPENBSD_IMSG_H__

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "Channel.h"

#if defined(__OpenBSD__)
// OpenBSD's imsg.h has no __BEGIN_DECLS guard; without this wrapper the
// C++ compiler expects mangled symbols that libutil does not export.
extern "C"
{
#include <imsg.h>
}
#endif

namespace i2p::privsep
{
/*
 * OpenBSD imsg adapter for the versioned worker frame.
 *
 * The frame remains encoded by Protocol.h and is carried as the imsg
 * payload. This preserves the protocol version, request-id, type
 * allowlist and size checks while using the native OpenBSD imsg
 * implementation for message boundaries and SCM_RIGHTS
 * (imsgbuf_allow_fdpass).
 * This adapter is intentionally separate from the portable Channel: the
 * supervisor/log-worker path still uses the versioned SOCK_SEQPACKET
 * channel. The manual OpenBSD CI job includes adapter regressions.
 *
 * Sandbox contract: Adopt() enables imsgbuf_allow_fdpass()
 * unconditionally and libutil performs addressless sendmsg(2)/recvmsg(2)
 * frame I/O on the inherited channel. AdoptValidated() also inspects the
 * AF_UNIX socket with getsockopt(2), which OpenBSD pledge classifies
 * under "unix" even though this adapter creates no sockets.
 * A caller that installs pledge(2) before using this adapter therefore
 * needs "stdio unix", plus "recvfd" and/or "sendfd" for the descriptor
 * directions it allows; because both directions are enabled here,
 * sandboxed callers must treat all four as required. No production worker
 * role uses ImsgChannel: their policies omit sendfd and grant recvfd only
 * to Network's explicit socket handoff. Production workers use Channel
 * instead.
 */
class ImsgChannel
{
public:
	ImsgChannel () = default;
	~ImsgChannel ();
	ImsgChannel (ImsgChannel && other) noexcept;
	ImsgChannel & operator= (ImsgChannel && other) noexcept;
	ImsgChannel (const ImsgChannel &) = delete;
	ImsgChannel & operator= (const ImsgChannel &) = delete;

	/*
	 * Adopt an already-connected descriptor as an imsg channel.
	 *
	 * Initializes the imsg buffer, enables fd passing
	 * (imsgbuf_allow_fdpass) and sets FD_CLOEXEC and O_NONBLOCK
	 * so the bounded Send/Receive loops keep their own poll-based
	 * deadlines. Ownership of @a fd passes to the channel on success; on
	 * failure it is closed before the error is returned. This entry point
	 * validates nothing: use AdoptValidated() for a descriptor received
	 * from another process. The caller must hold the pledge promises
	 * listed in the class sandbox contract before adopting under a
	 * sandbox.
	 */
	static i2p::expected<ImsgChannel, std::string> Adopt (int fd);
	/*
	 * Validate an inherited AF_UNIX stream/seqpacket socket. Require an
	 * idle connection with the expected UID before enabling fd passing.
	 * A closed peer or any pending input makes the handoff invalid. This
	 * is the mandatory gate for a supervisor/network control channel;
	 * the connection-scoped UID remains the only peer proof because
	 * OpenBSD has no per-record imsg credentials.
	 */
	static i2p::expected<ImsgChannel, std::string> AdoptValidated (int fd, uint32_t expectedUid);

	bool IsOpen () const { return m_Fd >= 0; }
	int Fd () const { return m_Fd; }
	void Close ();

	/*
	 * Send one encoded frame. When @a fd is non-negative it is passed with
	 * exactly one SCM_RIGHTS descriptor and ownership is transferred to
	 * the imsg layer after a successful compose (matching
	 * imsg_compose(3)).
	 *
	 * Zero timeout permits one nonblocking write attempt; positive values
	 * bound all remaining writes and waits by one absolute deadline, and
	 * negative values wait indefinitely. Timeout or write/poll failure
	 * closes the channel because the queued frame may be partially sent.
	 * A successful write can leave data queued. Wait for POLLOUT before
	 * the next write while preserving the original timeout.
	 * The registry descriptor policy is checked before compose; a policy
	 * or compose rejection leaves @a fd owned by the caller.
	 * The owning process must handle or ignore SIGPIPE before sending.
	 * libutil uses sendmsg without MSG_NOSIGNAL. This adapter does not
	 * change process-wide signal dispositions.
	 */
	i2p::expected<void, std::string> Send (const Message & message, int fd = -1, int timeoutMs = 5000);
	/// Send within a caller-owned absolute deadline.
	i2p::expected<void, std::string> SendUntil (
		const Message & message, std::chrono::steady_clock::time_point deadline);
	/// Descriptor send within a caller-owned absolute deadline.
	i2p::expected<void, std::string> SendUntil (
		const Message & message, int fd, std::chrono::steady_clock::time_point deadline);
	/*
	 * Receive one frame, draining the imsg user buffer before polling so a
	 * second message delivered by the same read is not stranded. Require
	 * outer type zero and the same request ID in both headers. A timeout
	 * preserves a partial frame. An error closes the channel and clears
	 * queued descriptors.
	 *
	 * @warning Unlike the portable Channel, this adapter has no per-record
	 * credential check: `getpeereid` is connection-scoped and is compared
	 * once in AdoptValidated(). It also inherits the imsg ceiling - a
	 * frame larger than MAX_IMSGSIZE (16 KiB) minus the imsg header cannot
	 * be carried at all, so a per-type ceiling above that is
	 * POSIX/Windows-only until chunking exists. A received descriptor
	 * gets FD_CLOEXEC and is checked against the registry's descriptor
	 * policy before it is returned; a rejected descriptor is closed.
	 * In Endpoint mode an attributable frame or descriptor-policy fault
	 * is answered once with a typed Error and charged against the shared
	 * MAX_PROTOCOL_VIOLATIONS budget, matching Channel.
	 */
	i2p::expected<std::optional<ReceivedMessage>, std::string> Receive (int timeoutMs = 1000);
	/// Receive without rebasing a transaction's absolute deadline.
	i2p::expected<std::optional<ReceivedMessage>, std::string> ReceiveUntil (
		std::chrono::steady_clock::time_point deadline);

	void SetEnforcementPolicy (EnforcementPolicy policy) { m_EnforcementPolicy = policy; }
	EnforcementPolicy GetEnforcementPolicy () const { return m_EnforcementPolicy; }
	unsigned ProtocolViolations () const { return m_ProtocolViolations; }
	bool ChargeProtocolViolation ();
	static constexpr unsigned MAX_PROTOCOL_VIOLATIONS = 8;

	i2p::expected<PeerCredentials, std::string> Credentials () const;
	i2p::expected<uint32_t, std::string> PeerUid () const;

private:
	i2p::expected<void, std::string> SendUntilInternal (
		const Message & message, int fd, bool infinite, std::chrono::steady_clock::time_point deadline);
	i2p::expected<std::optional<ReceivedMessage>, std::string> ReceiveUntilInternal (
		bool infinite, std::chrono::steady_clock::time_point deadline);
	bool RejectFrame (
		const Message & frame, ErrorCode code, std::string_view detail,
		std::chrono::steady_clock::time_point deadline);

	int m_Fd = -1;
	EnforcementPolicy m_EnforcementPolicy = EnforcementPolicy::Transport;
	unsigned m_ProtocolViolations = 0;
#ifdef __OpenBSD__
	struct imsgbuf * m_Buffer = nullptr;
#endif
};
}

#endif
