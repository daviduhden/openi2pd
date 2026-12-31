/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: OpenBSDImsg.
 *
 * Implements the OpenBSD imsg transport with non-blocking imsg buffers,
 * poll-driven bounded send and receive, descriptor passing and
 * getpeereid credentials, while retaining the shared frame codec and
 * size checks. Non-OpenBSD targets return an explicit unavailability
 * error.
 */

#include "OpenBSDImsg.h"

#ifndef _WIN32

#include "Modern.h"

#include <algorithm>
#include <openssl/crypto.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <new>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace i2p::privsep
{
namespace
{
#if defined(__OpenBSD__)
	using SteadyClock = std::chrono::steady_clock;

	bool IsInfiniteTimeout (int timeoutMs)
	{
		return timeoutMs < 0;
	}

	SteadyClock::time_point MakeDeadline (int timeoutMs)
	{
		return SteadyClock::now () + std::chrono::milliseconds (timeoutMs);
	}

	int PollTimeout (bool infinite, SteadyClock::time_point deadline)
	{
		if (infinite) return -1;
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - SteadyClock::now ());
		if (remaining.count () <= 0) return 0;
		return static_cast<int> (std::min<int64_t> (remaining.count (), std::numeric_limits<int>::max ()));
	}

	bool DeadlineExpired (SteadyClock::time_point deadline)
	{
		return SteadyClock::now () >= deadline;
	}

	/*
	 * Enforce the registry's descriptor presence and kind on this
	 * adapter as well as on the portable Channel. The imsg layer can
	 * carry one SCM_RIGHTS descriptor, so a descriptor on a type whose
	 * policy is None or a missing/wrong-kind descriptor for a Required*
	 * policy is a contract fault, never an implicit capability.
	 */
	bool ValidateRegistryDescriptor (MessageType type, int fd, std::string & why)
	{
		const auto policy = DescriptorPolicyFor (type);
		const bool present = fd >= 0;
		if (!DescriptorPresenceAllowed (type, present))
		{
			why = present ? "descriptor is not allowed on this message type" : "message requires a descriptor";
			return false;
		}
		if (!present) return true;
		struct stat info { };
		if (::fstat (fd, &info) != 0)
		{
			why = "descriptor cannot be inspected";
			return false;
		}
		switch (policy)
		{
		case DescriptorPolicy::OptionalFile:
		case DescriptorPolicy::RequiredFile:
			if (!S_ISREG (info.st_mode))
			{
				why = "message requires a regular file descriptor";
				return false;
			}
			return true;
		case DescriptorPolicy::OptionalDirectory:
		case DescriptorPolicy::RequiredDirectory:
			if (!S_ISDIR (info.st_mode))
			{
				why = "message requires a directory descriptor";
				return false;
			}
			return true;
		case DescriptorPolicy::OptionalSocket:
		case DescriptorPolicy::RequiredSocket:
			if (!S_ISSOCK (info.st_mode))
			{
				why = "message requires a socket descriptor";
				return false;
			}
			return true;
		case DescriptorPolicy::None: break;
		}
		return false;
	}
#endif
}

ImsgChannel::~ImsgChannel ()
{
	Close ();
}

ImsgChannel::ImsgChannel (ImsgChannel && other) noexcept
	: m_Fd (other.m_Fd)
	, m_EnforcementPolicy (other.m_EnforcementPolicy)
	, m_ProtocolViolations (other.m_ProtocolViolations)
#ifdef __OpenBSD__
	, m_Buffer (other.m_Buffer)
#endif
{
	other.m_Fd = -1;
#ifdef __OpenBSD__
	other.m_Buffer = nullptr;
#endif
}

ImsgChannel & ImsgChannel::operator= (ImsgChannel && other) noexcept
{
	if (this != &other)
	{
		Close ();
		m_Fd = other.m_Fd;
		m_EnforcementPolicy = other.m_EnforcementPolicy;
		m_ProtocolViolations = other.m_ProtocolViolations;
#ifdef __OpenBSD__
		m_Buffer = other.m_Buffer;
#endif
		other.m_Fd = -1;
#ifdef __OpenBSD__
		other.m_Buffer = nullptr;
#endif
	}
	return *this;
}

void ImsgChannel::Close ()
{
#ifdef __OpenBSD__
	if (m_Buffer)
	{
		imsgbuf_clear (m_Buffer);
		delete m_Buffer;
		m_Buffer = nullptr;
	}
#endif
	if (m_Fd >= 0)
	{
		::close (m_Fd);
		m_Fd = -1;
	}
}

/// Adopt an inherited imsg-capable descriptor and enable descriptor
/// passing.
/// imsgbuf_allow_fdpass() is enabled unconditionally and AdoptValidated()
/// inspects the AF_UNIX socket (getsockopt is classified under "unix" by
/// pledge), so a sandboxed caller needs "stdio unix" plus
/// "recvfd sendfd" (see OpenBSDImsg.h); production worker roles do not
/// use this adapter.
/// The caller transfers ownership: on success the channel owns @a fd,
/// and on every failure path the descriptor is already closed. The
/// socket is switched to non-blocking because
/// `imsgbuf_write`/`imsgbuf_read` are driven by the caller's bounded
/// `poll` loop; a blocking socket would let a peer that stops reading
/// wedge a worker past its deadline.
i2p::expected<ImsgChannel, std::string> ImsgChannel::Adopt (int fd)
{
#if defined(__OpenBSD__)
	if (fd < 0) return i2p::unexpected ("invalid imsg descriptor");
	ImsgChannel channel;
	channel.m_Fd = fd;
	const int descriptorFlags = ::fcntl (fd, F_GETFD);
	if (descriptorFlags < 0 || ::fcntl (fd, F_SETFD, descriptorFlags | FD_CLOEXEC) < 0)
		return i2p::unexpected (std::string ("fcntl(FD_CLOEXEC): ") + strerror (errno));
	channel.m_Buffer = new (std::nothrow)::imsgbuf ();
	if (!channel.m_Buffer)
	{
		channel.Close ();
		return i2p::unexpected ("cannot allocate imsgbuf");
	}
	if (imsgbuf_init (channel.m_Buffer, fd) != 0)
	{
		const int error = errno;
		// Only initialized buffers can be passed to imsgbuf_clear.
		delete channel.m_Buffer;
		channel.m_Buffer = nullptr;
		return i2p::unexpected (std::string ("imsgbuf_init: ") + strerror (error));
	}
	imsgbuf_allow_fdpass (channel.m_Buffer);
	// Bounded Send/Receive callers poll the descriptor themselves. The
	// imsg helper must not block a worker indefinitely when its peer stops
	// reading.
	const int flags = fcntl (fd, F_GETFL);
	if (flags < 0 || fcntl (fd, F_SETFL, flags | O_NONBLOCK) < 0)
	{
		const int error = errno;
		channel.Close ();
		return i2p::unexpected (std::string ("fcntl(O_NONBLOCK): ") + strerror (error));
	}
	return channel;
#else
	if (fd >= 0) ::close (fd);
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

/*
 * Adopt a descriptor that another process forwarded, after proving it
 * is the object this role is allowed to use.
 *
 * The checks run before `imsgbuf_init` so a rejected descriptor is
 * never registered with the imsg buffer: socket type must be
 * AF_UNIX SOCK_STREAM or SOCK_SEQPACKET, a listener is refused, the
 * peer must be connected and idle, and `getpeereid` must report @a
 * expectedUid. `sendfd`/`recvfd` can carry a socket but never a
 * directory; the disabled broker design would use this path to hand a
 * channel to a worker. Ownership transfers on success and every
 * failure closes @a fd exactly once.
 */
i2p::expected<ImsgChannel, std::string> ImsgChannel::AdoptValidated (int fd, uint32_t expectedUid)
{
#if defined(__OpenBSD__)
	if (fd < 0) return i2p::unexpected ("invalid imsg descriptor");
	struct stat info { };
	struct sockaddr_storage address { };
	socklen_t addressLength = sizeof (address);
	int socketType = 0;
	socklen_t socketTypeLength = sizeof (socketType);
	if (::fstat (fd, &info) != 0 || !S_ISSOCK (info.st_mode)
		|| ::getsockopt (fd, SOL_SOCKET, SO_TYPE, &socketType, &socketTypeLength) != 0
		|| socketTypeLength != sizeof (socketType)
		|| (socketType != SOCK_STREAM && socketType != SOCK_SEQPACKET)
		|| ::getsockname (fd, reinterpret_cast<sockaddr *> (&address), &addressLength) != 0
		|| address.ss_family != AF_UNIX)
	{
		::close (fd);
		return i2p::unexpected ("imsg descriptor is not a validated stream socket");
	}
#ifdef SO_ACCEPTCONN
	int accepting = 0;
	socklen_t acceptingLength = sizeof (accepting);
	if (::getsockopt (fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &acceptingLength) != 0
		|| acceptingLength != sizeof (accepting) || accepting)
	{
		::close (fd);
		return i2p::unexpected ("imsg descriptor failed the listener check");
	}
#endif
	uid_t uid = 0;
	gid_t gid = 0;
	if (::getpeereid (fd, &uid, &gid) != 0 || static_cast<uint32_t> (uid) != expectedUid)
	{
		::close (fd);
		return i2p::unexpected ("imsg peer uid is not authorized");
	}
	// A forwarded channel must start at a clean protocol boundary. A
	// single queued byte can be the prefix of a frame supplied before
	// adoption. A zero result also rejects EOF and empty records.
	char byte = 0;
	ssize_t pending;
	do pending = ::recv (fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
	while (pending < 0 && errno == EINTR);
	if (pending >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK))
	{
		::close (fd);
		return i2p::unexpected ("imsg channel is not connected and idle");
	}
	auto channel = Adopt (fd); // imsgbuf_init enables fd passing; fd ownership passes here.
	if (!channel) return channel;
	// An adopted channel is a request/reply endpoint: enforce the
	// registry's descriptor policy and answer attributable faults with a
	// typed Error, matching Channel::AdoptValidated().
	channel->SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	return channel;
#else
	if (fd >= 0) ::close (fd);
	(void)expectedUid;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

/*
 * Send one frame, optionally with one descriptor, within @a timeoutMs.
 *
 * The imsg adapter has its own ceiling: an `imsg_compose` frame must
 * fit MAX_IMSGSIZE *including* the imsg header, and that bound is
 * smaller than the 64 KiB project frame maximum on OpenBSD. A frame
 * whose per-type ceiling is legal but whose imsg framing is not is
 * therefore refused here, and this transport has no chunking, so the
 * send fails instead of splitting the frame. Try a nonblocking write
 * before polling for more space, retaining one absolute deadline.
 * Zero timeout permits one write attempt; a negative timeout keeps the
 * infinite-wait meaning. Partial progress does not renew the deadline.
 *
 * A timeout closes the channel, because a frame already composed may
 * have been partially written and must never be retried on the same
 * buffer as a second mutation. Write and poll errors also close the
 * channel because the queued frame may already have reached its peer.
 *
 * The message registry's descriptor policy is checked before
 * compose. A policy refusal or a failed compose preserves the
 * caller's descriptor; only a successfully composed frame transfers
 * ownership to the imsg queue.
 */
i2p::expected<void, std::string> ImsgChannel::Send (const Message & message, int fd, int timeoutMs)
{
#if defined(__OpenBSD__)
	const bool infinite = IsInfiniteTimeout (timeoutMs);
	const auto deadline = MakeDeadline (timeoutMs);
	return SendUntilInternal (message, fd, infinite, deadline);
#else
	(void)message;
	(void)fd;
	(void)timeoutMs;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

i2p::expected<void, std::string> ImsgChannel::SendUntil (
	const Message & message, std::chrono::steady_clock::time_point deadline)
{
#if defined(__OpenBSD__)
	return SendUntilInternal (message, -1, false, deadline);
#else
	(void)message;
	(void)deadline;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

i2p::expected<void, std::string> ImsgChannel::SendUntil (
	const Message & message, int fd, std::chrono::steady_clock::time_point deadline)
{
#if defined(__OpenBSD__)
	return SendUntilInternal (message, fd, false, deadline);
#else
	(void)message;
	(void)fd;
	(void)deadline;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

i2p::expected<void, std::string> ImsgChannel::SendUntilInternal (
	const Message & message, int fd, bool infinite, std::chrono::steady_clock::time_point deadline)
{
#if defined(__OpenBSD__)
	if (!IsOpen () || !m_Buffer) return i2p::unexpected ("imsg channel is closed");
	auto encoded = Encode (message);
	if (!encoded) return i2p::unexpected (std::string (encoded.error ().text));
	if (encoded->size () + IMSG_HEADER_SIZE > MAX_IMSGSIZE) return i2p::unexpected ("frame exceeds MAX_IMSGSIZE");
	std::string descriptorError;
	if (!ValidateRegistryDescriptor (message.type, fd, descriptorError)) return i2p::unexpected (descriptorError);
	if (imsg_compose (m_Buffer, 0, message.requestId, getpid (), fd, encoded->data (), encoded->size ()) == -1)
		return i2p::unexpected (std::string ("imsg_compose: ") + strerror (errno));

	bool attempted = false;
	while (imsgbuf_queuelen (m_Buffer) > 0)
	{
		if (attempted && !infinite && DeadlineExpired (deadline))
		{
			Close ();
			return i2p::unexpected ("imsg send timeout");
		}
		attempted = true;
		// A small queued write can fit before the socket advertises its
		// general writable threshold. Try the nonblocking write first.
		// libutil can return 0 for EAGAIN or ENOBUFS. Only the queue
		// establishes completion. Wait for space after a partial write
		// or backpressure instead of immediately retrying in a loop.
		const int result = imsgbuf_write (m_Buffer);
		if (result == -1)
		{
			const int error = errno;
			if (error != EAGAIN && error != EWOULDBLOCK && error != ENOBUFS && error != EINTR)
			{
				Close ();
				return i2p::unexpected (std::string ("imsgbuf_write: ") + strerror (error));
			}
		}
		else if (imsgbuf_queuelen (m_Buffer) == 0) return { };
		if (!infinite && DeadlineExpired (deadline))
		{
			Close ();
			return i2p::unexpected ("imsg send timeout");
		}
		pollfd pfd { m_Fd, POLLOUT, 0 };
		int polled;
		do polled = ::poll (&pfd, 1, PollTimeout (infinite, deadline));
		while (polled < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
		if (polled < 0)
		{
			const int pollError = errno;
			Close (); // a queued frame must not be retried as a second mutation
			if (pollError == EINTR) return i2p::unexpected ("imsg send timeout");
			return i2p::unexpected (std::string ("imsg poll: ") + strerror (pollError));
		}
		if (polled == 0)
		{
			Close (); // a queued frame must not be retried as a second mutation
			return i2p::unexpected ("imsg send timeout");
		}
		if (pfd.revents & POLLNVAL)
		{
			Close ();
			return i2p::unexpected ("imsg poll: invalid descriptor");
		}
		if (pfd.revents & (POLLERR | POLLHUP))
		{
			Close ();
			return i2p::unexpected ("imsg poll: peer closed the channel");
		}
	}
	return { };
#else
	(void)message;
	(void)fd;
	(void)infinite;
	(void)deadline;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

bool ImsgChannel::ChargeProtocolViolation ()
{
	// Saturate at the terminal value instead of wrapping: a caller that
	// mistakes a closed channel for a usable one must still observe
	// failure, not a fresh budget.
	if (m_ProtocolViolations <= MAX_PROTOCOL_VIOLATIONS) ++m_ProtocolViolations;
	if (m_ProtocolViolations > MAX_PROTOCOL_VIOLATIONS)
	{
		Close ();
		return false;
	}
	return true;
}

bool ImsgChannel::RejectFrame (
	const Message & frame, ErrorCode code, std::string_view detail, std::chrono::steady_clock::time_point deadline)
{
	if (!ChargeProtocolViolation ()) return false;
	std::string_view bounded = detail.substr (0, MAX_ERROR_DETAIL);
	return SendUntilInternal (
		{ MessageType::Error, frame.requestId, EncodeError (frame.type, code, bounded) }, -1, false, deadline)
		.has_value ();
}

/*
 * Receive exactly one frame, optionally with one forwarded descriptor.
 *
 * `imsgbuf_read` may append several complete messages to the user
 * buffer, so the buffer is always drained first and the socket is
 * polled only when it is empty: otherwise a second compact frame would
 * stay stranded until more bytes arrive. The descriptor is set
 * close-on-exec and returned to the caller, which must close it; a
 * descriptor that arrives on a frame that fails to decode or violates
 * the registry descriptor policy is closed here, so no capability leaks
 * on a protocol error. A timeout preserves a partial frame. Every
 * receive error retires the channel and discards buffered capabilities.
 */
i2p::expected<std::optional<ReceivedMessage>, std::string> ImsgChannel::Receive (int timeoutMs)
{
#if defined(__OpenBSD__)
	return ReceiveUntilInternal (IsInfiniteTimeout (timeoutMs), MakeDeadline (timeoutMs));
#else
	(void)timeoutMs;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

i2p::expected<std::optional<ReceivedMessage>, std::string> ImsgChannel::ReceiveUntil (
	std::chrono::steady_clock::time_point deadline)
{
#if defined(__OpenBSD__)
	return ReceiveUntilInternal (false, deadline);
#else
	(void)deadline;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

i2p::expected<std::optional<ReceivedMessage>, std::string> ImsgChannel::ReceiveUntilInternal (
	bool infinite, std::chrono::steady_clock::time_point deadline)
{
#if defined(__OpenBSD__)
	if (!IsOpen () || !m_Buffer) return i2p::unexpected ("imsg channel is closed");
	auto refusalDeadline = [&]
	{
		const auto capped = MakeDeadline (250);
		return infinite ? capped : std::min (deadline, capped);
	};
	bool readAttempted = false;
	auto retire = i2p::modern::ScopeExit ([this] { Close (); });
	auto timeout = [&retire]
	{
		retire.dismiss ();
		return std::optional<ReceivedMessage> { };
	};
	while (true)
	{
		// imsgbuf_read() drains the socket and may append several complete
		// messages to the user buffer. Always consume that buffer first;
		// otherwise a second frame is stranded until new bytes arrive.
		struct imsg message { };
#if defined(I2PD_HAVE_IMSGBUF_GET)
		int got = imsgbuf_get (m_Buffer, &message);
#else
		int got = imsg_get (m_Buffer, &message);
#endif
		if (got == 0)
		{
			// A fragmented stream can stay readable without completing a
			// frame. Do not let repeated poll(..., 0) extend the deadline.
			if (readAttempted && !infinite && DeadlineExpired (deadline)) return timeout ();
			pollfd pfd { m_Fd, POLLIN, 0 };
			int polled;
			do polled = ::poll (&pfd, 1, PollTimeout (infinite, deadline));
			while (polled < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
			if (polled < 0)
			{
				const int pollError = errno;
				if (pollError == EINTR && !infinite) return timeout ();
				return i2p::unexpected (std::string ("imsg poll: ") + strerror (pollError));
			}
			if (polled == 0) return timeout ();
			if (pfd.revents & POLLNVAL) return i2p::unexpected ("imsg poll: invalid descriptor");
			if ((pfd.revents & (POLLERR | POLLHUP)) && !(pfd.revents & POLLIN))
				return i2p::unexpected ("peer closed the imsg channel");

			readAttempted = true;
			const int readResult = imsgbuf_read (m_Buffer);
			if (readResult == 0) return i2p::unexpected ("peer closed the imsg channel");
			if (readResult < 0)
			{
				if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
				{
					if (!infinite && DeadlineExpired (deadline)) return timeout ();
					continue;
				}
				return i2p::unexpected (std::string ("imsgbuf_read: ") + strerror (errno));
			}
			continue; // re-check the user buffer before polling again
		}
		if (got < 0) return i2p::unexpected (std::string ("imsg receive: ") + strerror (errno));

		const size_t length = imsg_get_len (&message);
		// Detach the received descriptor before freeing the imsg so
		// every failure path below owns and closes it explicitly. The
		// imsg parser already enforces MAX_IMSGSIZE, but check the
		// length before allocating the owning payload.
		auto freeMessage = i2p::modern::ScopeExit ([&] { imsg_free (&message); });
		const int receivedFd = imsg_get_fd (&message);
		auto closeReceived = i2p::modern::ScopeExit ([&]
		{
			if (receivedFd >= 0) ::close (receivedFd);
		});
		if (length > MAX_MESSAGE_SIZE || length > MAX_IMSGSIZE - IMSG_HEADER_SIZE)
			return i2p::unexpected ("frame exceeds MAX_IMSGSIZE");
		std::string payload (length, '\0');
		auto wipePayload = i2p::modern::ScopeExit (
			[&payload]
			{
				if (!payload.empty ()) OPENSSL_cleanse (payload.data (), payload.size ());
			});
		if (length > 0 && imsg_get_data (&message, payload.data (), length) != 0)
			return i2p::unexpected ("invalid imsg payload");
		if (receivedFd >= 0)
		{
			const int flags = fcntl (receivedFd, F_GETFD);
			if (flags < 0 || fcntl (receivedFd, F_SETFD, flags | FD_CLOEXEC) < 0)
				return i2p::unexpected (std::string ("fcntl(received FD_CLOEXEC): ") + strerror (errno));
		}
		auto decoded = Decode (payload);
		auto wipeDecoded = i2p::modern::ScopeExit (
			[&decoded]
			{
				if (decoded && !decoded->payload.empty ())
					OPENSSL_cleanse (decoded->payload.data (), decoded->payload.size ());
			});
		if (!decoded)
		{
			if (m_EnforcementPolicy == EnforcementPolicy::Endpoint && IsRecoverableFrameFault (decoded.error ()))
			{
				const auto inspection = InspectFrame (payload);
				const bool attributable = inspection.headerPresent && inspection.magicValid
					&& inspection.version >= MIN_PROTOCOL_VERSION && inspection.version <= PROTOCOL_VERSION
					&& inspection.lengthConsistent && IsKnownMessageType (inspection.rawType);
				if (attributable)
				{
					// A malformed payload must not bypass the outer imsg
					// envelope contract: the outer type and request ID
					// still have to match the inspected frame.
					if (imsg_get_type (&message) != 0
						|| imsg_get_id (&message) != inspection.requestId)
						return i2p::unexpected ("protocol: imsg envelope does not match the frame");
					const Message offending { static_cast<MessageType> (inspection.rawType), inspection.requestId,
						{ } };
					imsg_free (&message);
					freeMessage.dismiss ();
					if (RejectFrame (offending, decoded.error ().code, decoded.error ().text, refusalDeadline ()))
						continue;
					return i2p::unexpected (std::string ("protocol: ") + std::string (decoded.error ().text));
				}
			}
			return i2p::unexpected (std::string ("protocol: ") + std::string (decoded.error ().text));
		}
		// Send reserves the outer type and mirrors the request ID.
		// The sender-supplied imsg PID carries no authentication.
		if (imsg_get_type (&message) != 0 || imsg_get_id (&message) != decoded->requestId)
			return i2p::unexpected ("protocol: imsg envelope does not match the frame");
		std::string descriptorError;
		if (!ValidateRegistryDescriptor (decoded->type, receivedFd, descriptorError))
		{
			if (m_EnforcementPolicy == EnforcementPolicy::Endpoint)
			{
				imsg_free (&message);
				freeMessage.dismiss ();
				if (!RejectFrame (*decoded, ErrorCode::BadField, descriptorError, refusalDeadline ()))
					return i2p::unexpected (std::string ("protocol: ") + descriptorError);
				continue;
			}
			return i2p::unexpected (std::string ("protocol: ") + descriptorError);
		}
		closeReceived.dismiss ();
		retire.dismiss ();
		return std::optional<ReceivedMessage> (ReceivedMessage { std::move (*decoded), receivedFd });
	}
#else
	(void)infinite;
	(void)deadline;
	return i2p::unexpected ("imsg is available only on OpenBSD");
#endif
}

/// Peer identity as `getpeereid` reports it: the credentials of the
/// peer at connect time, uid and gid only. There is no per-message
/// credential on this transport and no pid, so a `PeerExpectation` that
/// requires a pid cannot be satisfied here; callers compare the uid
/// against `IsAllowedParentUid`.
i2p::expected<PeerCredentials, std::string> ImsgChannel::Credentials () const
{
	if (!IsOpen ()) return i2p::unexpected ("imsg channel is closed");
#if defined(__OpenBSD__)
	uid_t uid = 0;
	gid_t gid = 0;
	if (getpeereid (m_Fd, &uid, &gid) != 0) return i2p::unexpected (std::string ("getpeereid: ") + strerror (errno));
	return PeerCredentials { static_cast<uint32_t> (uid), static_cast<uint32_t> (gid), 0 };
#else
	return i2p::unexpected ("getpeereid is available only on BSD");
#endif
}

i2p::expected<uint32_t, std::string> ImsgChannel::PeerUid () const
{
	auto credentials = Credentials ();
	if (!credentials) return i2p::unexpected (credentials.error ());
	return credentials->uid;
}
}

#endif
