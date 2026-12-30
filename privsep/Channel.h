/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Channel.
 *
 * Declares the SOCK_SEQPACKET channel abstraction for isolated workers,
 * including bounded sends and receives, SCM_RIGHTS descriptor transfer
 * and peer credential lookup. Received descriptors are owned by the
 * caller. FreeBSD workers accept only inherited descriptors. Every
 * Linux and FreeBSD record must identify an authorized sender.
 */

#ifndef I2PD_PRIVSEP_CHANNEL_H__
#define I2PD_PRIVSEP_CHANNEL_H__

#include "Expected.h"
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Protocol.h"

namespace i2p::privsep
{
struct PeerCredentials
{
	uint32_t uid = 0;
	uint32_t gid = 0;
	uint32_t pid = 0;
};

struct ReceivedMessage
{
	Message message;
	int fd = -1; // SCM_RIGHTS descriptor, owned by the receiver
};

/*
 * Expected identity of the process at the other end of a channel.
 *
 * Linux `SO_PEERCRED` reports the credentials captured when the socket
 * was created, not the live sender, so comparing every frame against it
 * breaks as soon as the spawner drops the child to another uid. A
 * channel therefore carries an explicit expectation set by the party
 * that knows the topology: the core expects the worker uid/gid/pid, the
 * worker expects its own uid and accepts the root core that delegated
 * the role. `configured=false` keeps the legacy creator-credential
 * check for raw transport tests only.
 */
struct PeerExpectation
{
	uint32_t uid = 0;
	uint32_t gid = 0;
	uint32_t pid = 0;
	bool requireGid = false;
	bool requirePid = false;
	/*
	 * Accept uid 0 in addition to `uid` (unprivileged worker + root
	 * core). */
	bool allowRoot = false;
	bool configured = false;
};

/*
 * How much of the message registry a channel enforces.
 *
 * `Transport` (the default) checks framing, size, credentials and the
 * one-descriptor rule only; it is what the raw transport tests and a
 * request-issuing client need.
 *
 * `Endpoint` is what a serving worker sets: it additionally enforces
 * the per-type descriptor policy (kind and requiredness) on both sends
 * and receives, answers an attributable frame fault with a typed
 * `Error` correlated by request id instead of dropping the connection,
 * and accounts every tolerated violation against the single
 * channel-owned `MAX_PROTOCOL_VIOLATIONS` budget. Framing refusals and
 * worker-level semantic refusals share that budget through
 * `ChargeProtocolViolation()`. Credential and ancillary-data failures
 * stay fatal in both modes.
 *
 * "Attributable" means magic, version, declared length and message type
 * all agree with the registry: the typed Error names the offending type,
 * so a frame whose type has no registry row (and a frame with a corrupt
 * header) is fatal rather than answered. A refusal the peer cannot
 * decode is worse than a closed channel, because it leaves the peer
 * waiting for a reply that will never come.
 */
enum class EnforcementPolicy : uint8_t
{
	Transport = 0,
	Endpoint = 1
};

/// Owns one SOCK_SEQPACKET endpoint and closes it unless ownership is
/// released. The channel is movable, not copyable; it does not
/// serialize its users.
class Channel
{
public:
	Channel () = default;
	explicit Channel (int fd)
		: m_Fd (fd)
	{
	}
	~Channel ();
	Channel (Channel && other) noexcept
		: m_Fd (other.m_Fd)
		, m_EnforcementPolicy (other.m_EnforcementPolicy)
		, m_ProtocolViolations (other.m_ProtocolViolations)
		, m_PeerExpectation (other.m_PeerExpectation)
#ifdef __FreeBSD__
		, m_RecordPeer (other.m_RecordPeer)
		, m_InheritedOnly (other.m_InheritedOnly)
#endif
	{
		other.m_Fd = -1;
	}
	Channel & operator= (Channel && other) noexcept;
	Channel (const Channel &) = delete;
	Channel & operator= (const Channel &) = delete;

	static i2p::expected<std::pair<Channel, Channel>, std::string> CreatePair ();
	/* Adopt an inherited worker channel; expects this uid (or root). */
	static Channel Adopt (int fd);
	/*
	 * Adopt a descriptor received from another process after validating
	 * that it is a connected, non-listening AF_UNIX SOCK_SEQPACKET socket
	 * with the expected peer UID and no queued record or peer hangup. On
	 * failure the descriptor is closed and the caller receives an error;
	 * it is never returned half-validated.
	 */
	static i2p::expected<Channel, std::string> AdoptValidated (int fd, uint32_t expectedUid);

	bool IsOpen () const { return m_Fd >= 0; }
	int Fd () const { return m_Fd; }
	/*
	 * Detach the descriptor without closing it; ownership passes to the
	 * caller. */
	int Release ()
	{
		const int fd = m_Fd;
		m_Fd = -1;
		return fd;
	}
	void Close ();

	i2p::expected<void, std::string> Send (const Message & message, int timeoutMs = 5000);
	/// Send within a caller-owned deadline, including nested transactions.
	/// One immediate nonblocking attempt is allowed even at expiry.
	i2p::expected<void, std::string> SendUntil (
		const Message & message, std::chrono::steady_clock::time_point deadline);
	/*
	 * Send one message with at most one SCM_RIGHTS descriptor. The
	 * descriptor is an explicitly authorized side channel; the protocol
	 * payload remains unchanged. Callers must only pass descriptors
	 * already covered by the operation policy (for example a pre-opened
	 * log or storage file).
	 * One send must transfer the whole record within @a timeoutMs even
	 * if the peer drains the queue concurrently. A short FreeBSD send
	 * retires the endpoint immediately. Attempt a nonblocking
	 * write before polling; retries retain the original deadline.
	 * Zero timeout permits that immediate attempt without waiting. A
	 * negative timeout keeps the historical infinite-wait meaning.
	 */
	i2p::expected<void, std::string> SendWithFd (const Message & message, int fd, int timeoutMs = 5000);
	/// Descriptor send within an absolute transaction deadline.
	/// SendWithFd ownership/policy apply; the sender fd is borrowed.
	/// Expiry permits one immediate attempt, as with SendUntil.
	i2p::expected<void, std::string> SendWithFdUntil (
		const Message & message, int fd, std::chrono::steady_clock::time_point deadline);
	/// Receive a message without a descriptor. An unexpected descriptor is
	/// closed and reported as an error; an empty optional means the
	/// deadline expired.
	i2p::expected<std::optional<Message>, std::string> Receive (int timeoutMs = 1000);
	/// Receive without rebasing a transaction's absolute deadline.
	/// Expired deadlines permit only an immediately available record.
	i2p::expected<std::optional<Message>, std::string> ReceiveUntil (std::chrono::steady_clock::time_point deadline);
	/*
	 * Receive one frame and optionally one descriptor. Any SCM_RIGHTS
	 * descriptor is returned to the caller and must be closed by it. More
	 * than one descriptor is a protocol error. On Linux the per-message
	 * SCM_CREDENTIALS must match the configured peer expectation; when
	 * none is configured, uid and gid are compared with SO_PEERCRED
	 * instead. FreeBSD requires a configured expectation, SCM_CREDS2
	 * and an explicit end of record on each frame. The first valid
	 * sender UID, GID and PID remain pinned for the channel lifetime.
	 * Concurrency contract: each endpoint must have exactly one reader.
	 * SOCK_SEQPACKET delivers every record to exactly one recvmsg, so a
	 * second concurrent Receive/ReceiveWithFd caller would steal frames
	 * from the first instead of duplicating them. Serialize writers
	 * when order matters. FreeBSD workers serialize all operations
	 * since a failed send or receive can retire the endpoint.
	 * The receive is bounded by @a timeoutMs. Readiness is advisory:
	 * if recvmsg() returns EAGAIN after poll(), the receive retries
	 * within the original deadline.
	 * Recoverable refusal writes are capped at 250 ms and use at most
	 * the remaining receive deadline, so a refusal cannot extend a
	 * finite receive budget with a new send timeout.
	 * A negative timeout keeps the historical infinite-wait meaning. A
	 * timeout returns an empty optional; transport, credential and
	 * protocol failures return an error.
	 */
	i2p::expected<std::optional<ReceivedMessage>, std::string> ReceiveWithFd (int timeoutMs = 1000);
	/// Absolute-deadline form with the same descriptor ownership contract.
	i2p::expected<std::optional<ReceivedMessage>, std::string> ReceiveWithFdUntil (
		std::chrono::steady_clock::time_point deadline);
	/// FreeBSD socket pairs expose a peer only after the first
	/// authenticated record. Query on the receiving executor.
	i2p::expected<uint32_t, std::string> PeerUid () const;
	i2p::expected<PeerCredentials, std::string> Credentials () const;

	/*
	 * Set the identity every received frame must carry on Linux and
	 * FreeBSD. Replacing an expectation cannot change a pinned sender. */
	void ExpectPeer (const PeerExpectation & expectation) { m_PeerExpectation = expectation; }
#ifdef __FreeBSD__
	/// Seal both directions before the worker sees a configuration frame.
	/// The generic transport still handles typed descriptor refusals.
	void RestrictToInheritedDescriptors () noexcept { m_InheritedOnly = true; }
#endif
	const PeerExpectation & GetPeerExpectation () const { return m_PeerExpectation; }
	/* Testable predicate used by the Linux `SCM_CREDENTIALS` path. */
	bool MatchesPeerExpectation (uint32_t uid, uint32_t gid, uint32_t pid) const;

	void SetEnforcementPolicy (EnforcementPolicy policy) { m_EnforcementPolicy = policy; }
	EnforcementPolicy GetEnforcementPolicy () const { return m_EnforcementPolicy; }
	/*
	 * Tolerated protocol faults charged since construction, including
	 * attributable framing refusals and worker semantic refusals. */
	unsigned ProtocolViolations () const { return m_ProtocolViolations; }
	/*
	 * A peer that keeps sending frames its own role may not receive, a
	 * descriptor on a type that forbids one, or a semantically refused
	 * request is disconnected once this bound is exceeded. It is
	 * deliberately small: every tolerated frame is work a hostile
	 * same-UID peer can force.
	 */
	static constexpr unsigned MAX_PROTOCOL_VIOLATIONS = 8;
	/*
	 * Charge one tolerated fault against the channel-wide budget and
	 * return true while the fault may still be refused. When the budget
	 * is exceeded the channel is closed and false is returned; callers
	 * must then stop serving and must not send a typed Error. Semantic
	 * refusal loops must call this before writing their refusal so they
	 * share the budget with ReceiveWithFd()'s attributable refusals.
	 */
	bool ChargeProtocolViolation ();

private:
	i2p::expected<std::optional<ReceivedMessage>, std::string> ReceiveWithFdUntil (
		bool infinite, std::chrono::steady_clock::time_point deadline);
	/*
	 * Internal send that retains its caller's absolute deadline. Public
	 * relative timeouts are converted once; nested refusals never rebase
	 * the receive budget after scheduling or payload preparation.
	 */
	i2p::expected<void, std::string> SendWithFdUntil (
		const Message & message, int fd, bool infinite, std::chrono::steady_clock::time_point deadline);
	/*
	 * Reply with a typed Error and account the violation; false means
	 * "close". Exceeding the budget closes this channel itself. `frame.type`
	 * must be a type that has a registry row: the payload's offending-type
	 * field is decoded with the same registry, so an unknown value would
	 * make the refusal unreadable.
	 * The caller supplies a deadline capped to the receive deadline and
	 * 250 ms; preparing the Error payload cannot grant a new relative
	 * timeout.
	 */
	bool RejectFrame (
		const Message & frame, ErrorCode code, std::string_view detail, std::chrono::steady_clock::time_point deadline);

	int m_Fd = -1;
	EnforcementPolicy m_EnforcementPolicy = EnforcementPolicy::Transport;
	unsigned m_ProtocolViolations = 0;
	PeerExpectation m_PeerExpectation;
#ifdef __FreeBSD__
	std::optional<PeerCredentials> m_RecordPeer;
	bool m_InheritedOnly = false;
#endif
};
}

#endif
