/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Channel.
 *
 * Implements the UNIX seqpacket channel: atomic framed sends and
 * receives with absolute deadlines, peer credential checks and at most
 * one SCM_RIGHTS descriptor per message. Endpoints are close-on-exec
 * and Linux and FreeBSD validate credentials on every delivered record.
 *
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "Channel.h"

#ifndef _WIN32

#include <algorithm>
#include <openssl/crypto.h>
#include "Modern.h"
#include "UnixPeer.h"
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <unistd.h>

#if defined(__linux__) || defined(__FreeBSD__)
#include <sys/un.h>
#endif

#ifndef MSG_DONTWAIT
// Every supported target provides MSG_DONTWAIT. Keep the build alive on
// an exotic UNIX whose headers omit it; the deadline is then enforced
// by poll() plus the socket's own send/receive timeout only.
#define MSG_DONTWAIT 0
#endif

namespace i2p::privsep
{
namespace
{
	using SteadyClock = std::chrono::steady_clock;

#if defined(__FreeBSD__)
	// FreeBSD 14 counts the effective group in the array. FreeBSD 15
	// stores it separately and may report zero supplementary groups.
	// Use the fixed prefix for that case without subtracting from zero.
	constexpr bool ValidCredentialLength (size_t length, int groups) noexcept
	{
		constexpr size_t prefix = offsetof (struct sockcred2, sc_groups);
		return groups >= 0 && groups <= CMGROUP_MAX
			&& length == CMSG_LEN (prefix + static_cast<size_t> (groups) * sizeof (gid_t));
	}
	static_assert (ValidCredentialLength (CMSG_LEN (offsetof (struct sockcred2, sc_groups)), 0));
	static_assert (ValidCredentialLength (CMSG_LEN (SOCKCRED2SIZE (CMGROUP_MAX)), CMGROUP_MAX));
	static_assert (!ValidCredentialLength (CMSG_LEN (sizeof (struct sockcred2)), 0));
	static_assert (!ValidCredentialLength (CMSG_LEN (sizeof (struct sockcred2)), -1));
	static_assert (!ValidCredentialLength (CMSG_LEN (SOCKCRED2SIZE (CMGROUP_MAX + 1)), CMGROUP_MAX + 1));

	// Socket pairs carry no pathname connection handshake. Credentials
	// arrive in a variable-sized, kernel-supplied record for each send.
	// Only read the fixed fields and account for the complete group tail.
	std::optional<PeerCredentials> ReadRecordPeer (const struct cmsghdr * header) noexcept
	{
		constexpr size_t prefix = offsetof (struct sockcred2, sc_groups);
		if (header->cmsg_len < CMSG_LEN (prefix)) return {};
		struct sockcred2 peer { };
		std::memcpy (&peer, CMSG_DATA (header), prefix);
		if (peer.sc_version != 0 || peer.sc_pid <= 0 || peer.sc_uid != peer.sc_euid || peer.sc_gid != peer.sc_egid
			|| !ValidCredentialLength (header->cmsg_len, peer.sc_ngroups))
			return {};
		return PeerCredentials { peer.sc_euid, peer.sc_egid, static_cast<uint32_t> (peer.sc_pid) };
	}
#endif

	/*
 * Enforce the registry's descriptor classification. The caller has
 * already confirmed there is at most one descriptor, so this decides
 * presence and kind only. A missing required descriptor and a forbidden
 * one are both a `BadField` fault; the caller closes the descriptor (if
 * any) before replying.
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
	/* A negative timeout keeps the historical infinite-wait meaning. */
	bool IsInfiniteTimeout (int timeoutMs)
	{
		return timeoutMs < 0;
	}

	SteadyClock::time_point MakeDeadline (int timeoutMs)
	{
		return SteadyClock::now () + std::chrono::milliseconds (timeoutMs);
	}

	bool DeadlineExpired (SteadyClock::time_point deadline)
	{
		return SteadyClock::now () >= deadline;
	}

	int PollTimeout (bool infinite, SteadyClock::time_point deadline)
	{
		if (infinite) return -1;
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - SteadyClock::now ());
		if (remaining.count () <= 0) return 0;
		return static_cast<int> (std::min<int64_t> (remaining.count (), std::numeric_limits<int>::max ()));
	}
}

Channel::~Channel ()
{
	Close ();
}

Channel & Channel::operator= (Channel && other) noexcept
{
	if (this != &other)
	{
		Close ();
		m_Fd = other.m_Fd;
		m_EnforcementPolicy = other.m_EnforcementPolicy;
		m_ProtocolViolations = other.m_ProtocolViolations;
		m_PeerExpectation = other.m_PeerExpectation;
#ifdef __FreeBSD__
		m_RecordPeer = other.m_RecordPeer;
		m_InheritedOnly = other.m_InheritedOnly;
#endif
		other.m_Fd = -1;
	}
	return *this;
}

Channel Channel::Adopt (int fd)
{
	Channel channel (fd);
	// A worker is spawned by the core/supervisor and may be a different
	// uid after the credential drop. It accepts its own uid or the root
	// core.
	channel.m_PeerExpectation
		= PeerExpectation { static_cast<uint32_t> (::geteuid ()), 0, 0, false, false, true, true };
#ifdef __FreeBSD__
	// FreeBSD storage workers always have an owning, non-detached parent.
	channel.m_PeerExpectation.pid = static_cast<uint32_t> (::getppid ());
	channel.m_PeerExpectation.requirePid = true;
	channel.RestrictToInheritedDescriptors ();
#endif
	return channel;
}

bool Channel::MatchesPeerExpectation (uint32_t uid, uint32_t gid, uint32_t pid) const
{
	if (!m_PeerExpectation.configured) return true;
	if (uid != m_PeerExpectation.uid && !(m_PeerExpectation.allowRoot && uid == 0)) return false;
	if (m_PeerExpectation.requireGid && gid != m_PeerExpectation.gid) return false;
	if (m_PeerExpectation.requirePid && pid != m_PeerExpectation.pid) return false;
	return true;
}

void Channel::Close ()
{
	if (m_Fd >= 0)
	{
		::close (m_Fd);
		m_Fd = -1;
	}
}

i2p::expected<Channel, std::string> Channel::AdoptValidated (int fd, uint32_t expectedUid)
{
	if (fd < 0) return i2p::unexpected ("invalid channel descriptor");
	struct stat info { };
	int socketType = 0;
	socklen_t socketTypeLength = sizeof (socketType);
	if (::fstat (fd, &info) != 0 || !S_ISSOCK (info.st_mode)
		|| ::getsockopt (fd, SOL_SOCKET, SO_TYPE, &socketType, &socketTypeLength) != 0 || socketType != SOCK_SEQPACKET)
	{
		::close (fd);
		return i2p::unexpected ("adopted descriptor is not an AF_UNIX SOCK_SEQPACKET socket");
	}
#ifdef SO_DOMAIN
	int domain = 0;
	socklen_t domainLength = sizeof (domain);
	if (::getsockopt (fd, SOL_SOCKET, SO_DOMAIN, &domain, &domainLength) != 0 || domain != AF_UNIX)
	{
		::close (fd);
		return i2p::unexpected ("adopted descriptor is not AF_UNIX");
	}
#endif
#ifdef SO_ACCEPTCONN
	int accepting = 0;
	socklen_t acceptingLength = sizeof (accepting);
	if (::getsockopt (fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &acceptingLength) == 0)
	{
		if (acceptingLength != sizeof (accepting) || accepting)
		{
			::close (fd);
			return i2p::unexpected ("adopted descriptor is a listening socket");
		}
	}
	else if (errno == ENOPROTOOPT || errno == EINVAL || errno == ENOTSUP)
	{
		// Darwin and NetBSD define SO_ACCEPTCONN but can report it as
		// unsupported. Prove the socket has a connected AF_UNIX peer
		// instead of accepting an unconnected descriptor.
		struct sockaddr_storage peer { };
		socklen_t peerLength = sizeof (peer);
		if (::getpeername (fd, reinterpret_cast<sockaddr *> (&peer), &peerLength) != 0
			|| peerLength < sizeof (sa_family_t) || peer.ss_family != AF_UNIX)
		{
			::close (fd);
			return i2p::unexpected ("adopted descriptor is not a connected endpoint");
		}
	}
	else
	{
		const int error = errno;
		::close (fd);
		return i2p::unexpected (std::string ("getsockopt(SO_ACCEPTCONN): ") + strerror (error));
	}
#else
	struct sockaddr_storage peer { };
	socklen_t peerLength = sizeof (peer);
	if (::getpeername (fd, reinterpret_cast<sockaddr *> (&peer), &peerLength) != 0
		|| peerLength < sizeof (sa_family_t) || peer.ss_family != AF_UNIX)
	{
		::close (fd);
		return i2p::unexpected ("adopted descriptor is not a connected endpoint");
	}
#endif
#if defined(__linux__)
	int passcred = 0;
	socklen_t passcredLength = sizeof (passcred);
	if (::getsockopt (fd, SOL_SOCKET, SO_PASSCRED, &passcred, &passcredLength) != 0)
	{
		::close (fd);
		return i2p::unexpected (std::string ("getsockopt(SO_PASSCRED): ") + strerror (errno));
	}
	if (!passcred)
	{
		const int enable = 1;
		if (::setsockopt (fd, SOL_SOCKET, SO_PASSCRED, &enable, sizeof (enable)) != 0)
		{
			::close (fd);
			return i2p::unexpected (std::string ("setsockopt(SO_PASSCRED): ") + strerror (errno));
		}
	}
#endif
	const int flags = ::fcntl (fd, F_GETFD);
	if (flags < 0 || ::fcntl (fd, F_SETFD, flags | FD_CLOEXEC) < 0)
	{
		::close (fd);
		return i2p::unexpected (std::string ("fcntl(FD_CLOEXEC): ") + strerror (errno));
	}
	Channel channel (fd);
	auto uid = channel.PeerUid ();
	if (!uid || *uid != expectedUid)
	{
		channel.Close ();
		return i2p::unexpected ("adopted channel peer has an unexpected uid");
	}
	// A broker must not hand over a socket with a frame already queued:
	// its kernel credentials would carry the broker's uid and could
	// impersonate the worker before the first genuine reply. Peek
	// instead of FIONREAD so a zero-length record is also detected,
	// and reject an unconnected or closed peer as unusable.
	char peekByte = 0;
	ssize_t peeked = -1;
	do peeked = ::recv (fd, &peekByte, 1, MSG_PEEK | MSG_DONTWAIT);
	while (peeked < 0 && errno == EINTR);
	if (peeked != -1 || (errno != EAGAIN && errno != EWOULDBLOCK))
	{
		channel.Close ();
		return i2p::unexpected ("adopted channel has a pending record");
	}
	channel.m_PeerExpectation = PeerExpectation { expectedUid, 0, 0, false, false, false, true };
	// An adopted channel is a request/reply endpoint: enforce the
	// registry's descriptor policy and answer attributable faults with a
	// typed Error.
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	return channel;
}

i2p::expected<std::pair<Channel, Channel>, std::string> Channel::CreatePair ()
{
	int fds[2] = { -1, -1 };
	int type = SOCK_SEQPACKET;
#ifdef SOCK_CLOEXEC
	type |= SOCK_CLOEXEC;
#endif
	if (::socketpair (AF_UNIX, type, 0, fds) != 0)
	{
#ifdef SOCK_CLOEXEC
		if (errno == EINVAL)
		{
			if (::socketpair (AF_UNIX, SOCK_SEQPACKET, 0, fds) != 0)
				return i2p::unexpected (std::string ("socketpair(SOCK_SEQPACKET): ") + strerror (errno));
		}
		else
#endif
			return i2p::unexpected (std::string ("socketpair(SOCK_SEQPACKET): ") + strerror (errno));
	}
	for (int fd : fds)
	{
		int flags = fcntl (fd, F_GETFD);
		if (flags < 0 || fcntl (fd, F_SETFD, flags | FD_CLOEXEC) < 0)
		{
			// Never hand out a descriptor that might leak through exec.
			const int error = errno;
			::close (fds[0]);
			::close (fds[1]);
			return i2p::unexpected (std::string ("fcntl(FD_CLOEXEC): ") + strerror (error));
		}
#if defined(__linux__)
		// Ask the kernel to attach SCM_CREDENTIALS to every received message.
		// This complements SO_PEERCRED: the latter identifies the connected
		// peer, while the former is checked per delivered frame.
		int enable = 1;
		if (setsockopt (fd, SOL_SOCKET, SO_PASSCRED, &enable, sizeof (enable)) != 0)
		{
			const int error = errno;
			::close (fds[0]);
			::close (fds[1]);
			return i2p::unexpected (std::string ("setsockopt(SO_PASSCRED): ") + strerror (error));
		}
#elif defined(__FreeBSD__)
		const int enable = 1;
		// The default local sequenced packet queue on FreeBSD can be
		// smaller than a single storage reply. Reserve room for the
		// largest frame, its credentials and queue accounting on both ends.
		constexpr int capacity = 2 * static_cast<int> (MAX_MESSAGE_SIZE);
		if (::setsockopt (fd, SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &enable, sizeof (enable)) != 0
			|| ::setsockopt (fd, SOL_SOCKET, SO_SNDBUF, &capacity, sizeof (capacity)) != 0
			|| ::setsockopt (fd, SOL_SOCKET, SO_RCVBUF, &capacity, sizeof (capacity)) != 0)
		{
			const int error = errno;
			::close (fds[0]);
			::close (fds[1]);
			return i2p::unexpected (std::string ("FreeBSD channel setup: ") + strerror (error));
		}
#endif
	}
	// Both ends are created by this process. The parent overrides the
	// child end with the post-drop worker identity after fork; a test that
	// keeps both ends in one process matches itself.
	const PeerExpectation expectation { static_cast<uint32_t> (::geteuid ()), static_cast<uint32_t> (::getegid ()), 0,
		true, false, false, true };
	Channel first (fds[0]);
	Channel second (fds[1]);
	first.ExpectPeer (expectation);
	second.ExpectPeer (expectation);
	return std::pair<Channel, Channel> (std::move (first), std::move (second));
}

i2p::expected<void, std::string> Channel::Send (const Message & message, int timeoutMs)
{
	return SendWithFd (message, -1, timeoutMs);
}

i2p::expected<void, std::string> Channel::SendUntil (
	const Message & message, std::chrono::steady_clock::time_point deadline)
{
	return SendWithFdUntil (message, -1, false, deadline);
}

i2p::expected<void, std::string> Channel::SendWithFd (const Message & message, int fd, int timeoutMs)
{
	return SendWithFdUntil (message, fd, IsInfiniteTimeout (timeoutMs), MakeDeadline (timeoutMs));
}

i2p::expected<void, std::string> Channel::SendWithFdUntil (
	const Message & message, int fd, std::chrono::steady_clock::time_point deadline)
{
	return SendWithFdUntil (message, fd, false, deadline);
}

i2p::expected<void, std::string> Channel::SendWithFdUntil (
	const Message & message, int fd, bool infinite, std::chrono::steady_clock::time_point deadline)
{
	if (!IsOpen ()) return i2p::unexpected ("channel is closed");
#if defined(__FreeBSD__)
	// All FreeBSD worker capabilities are fixed before first dispatch.
	if (fd >= 0 && m_InheritedOnly)
		return i2p::unexpected ("descriptor transfer unavailable");
#endif
	if (fd >= 0 && fcntl (fd, F_GETFD) < 0)
		return i2p::unexpected (std::string ("invalid descriptor: ") + strerror (errno));
	if (m_EnforcementPolicy == EnforcementPolicy::Endpoint)
	{
		std::string descriptorFault;
		if (!ValidateRegistryDescriptor (message.type, fd, descriptorFault)) return i2p::unexpected (descriptorFault);
	}
	auto header = EncodeHeader (message);
	if (!header) return i2p::unexpected (std::string (header.error ().text));
	// Send the header and borrowed payload together as one record.
	struct iovec iov[2] { };
	iov[0].iov_base = header->data ();
	iov[0].iov_len = header->size ();
	iov[1].iov_base = const_cast<char *> (message.payload.data ());
	iov[1].iov_len = message.payload.size ();
	const size_t frameSize = header->size () + message.payload.size ();

	// A poll(POLLOUT) followed by a blocking sendmsg
	// is NOT bounded, because another writer (or a consumer of the
	// advertised space) can take the free slot between the two calls. Send
	// with MSG_DONTWAIT before polling: readiness thresholds can report
	// no space while a smaller record would still fit. Poll only after
	// EAGAIN, and retain the same absolute deadline for every retry.
	bool waitForSpace = false;
	while (true)
	{
		if (waitForSpace)
		{
			if (!infinite && DeadlineExpired (deadline)) return i2p::unexpected ("send timeout");
			pollfd pfd { m_Fd, POLLOUT, 0 };
			int result;
			do result = ::poll (&pfd, 1, PollTimeout (infinite, deadline));
			while (result < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
			if (result < 0)
			{
				const int error = errno;
				if (error == EINTR) return i2p::unexpected ("send timeout");
				return i2p::unexpected (std::string ("poll: ") + strerror (error));
			}
			if (result == 0) return i2p::unexpected ("send timeout");
			if (pfd.revents & POLLNVAL) return i2p::unexpected ("poll: invalid descriptor");
			if (pfd.revents & (POLLERR | POLLHUP)) return i2p::unexpected ("sendmsg: peer closed the channel");
			if (!infinite && DeadlineExpired (deadline)) return i2p::unexpected ("send timeout");
		}

		struct msghdr messageHeader { };
		messageHeader.msg_iov = iov;
		// A zero-length payload is sent as a single header record; some
		// kernels are stricter about an empty second iovec than about a short
		// iovec list.
		messageHeader.msg_iovlen = message.payload.empty () ? 1 : 2;
		alignas (struct cmsghdr) char control[CMSG_SPACE (sizeof (int))] { };
		if (fd >= 0)
		{
			messageHeader.msg_control = control;
			messageHeader.msg_controllen = sizeof (control);
			auto * cmsg = CMSG_FIRSTHDR (&messageHeader);
			cmsg->cmsg_level = SOL_SOCKET;
			cmsg->cmsg_type = SCM_RIGHTS;
			cmsg->cmsg_len = CMSG_LEN (sizeof (int));
			memcpy (CMSG_DATA (cmsg), &fd, sizeof (fd));
		}
		int sendFlags = MSG_NOSIGNAL | MSG_DONTWAIT;
#if defined(__FreeBSD__)
		// FreeBSD 15 shares the local stream and sequenced packet
		// implementation. Mark the final byte of this send explicitly.
		sendFlags |= MSG_EOR;
#endif
		ssize_t sent;
		do sent = ::sendmsg (m_Fd, &messageHeader, sendFlags);
		while (sent < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
		if (sent < 0)
		{
			const int error = errno;
			if (error == EINTR) return i2p::unexpected ("send timeout");
			if (error == EAGAIN || error == EWOULDBLOCK)
			{
				if (!infinite && DeadlineExpired (deadline)) return i2p::unexpected ("send timeout");
				waitForSpace = true;
				continue; // readiness can become stale before sendmsg()
			}
			return i2p::unexpected (std::string ("sendmsg: ") + strerror (error));
		}
		if (sent != static_cast<ssize_t> (frameSize))
		{
#if defined(__FreeBSD__)
			// A short send can leave a prefix in the peer's queue.
			// Never append a continuation or another request to it.
			Close ();
#endif
			return i2p::unexpected ("sendmsg: short write");
		}
		return { };
	}
}

bool Channel::ChargeProtocolViolation ()
{
	// Saturate at the terminal value instead of wrapping around: a
	// caller that mistakes a closed channel for a usable one must still
	// observe failure, not a fresh budget.
	if (m_ProtocolViolations <= MAX_PROTOCOL_VIOLATIONS) ++m_ProtocolViolations;
	if (m_ProtocolViolations > MAX_PROTOCOL_VIOLATIONS)
	{
		Close ();
		return false;
	}
	return true;
}

bool Channel::RejectFrame (
	const Message & frame, ErrorCode code, std::string_view detail, std::chrono::steady_clock::time_point deadline)
{
	// The budget is charged before the send so a peer cannot force an
	// unbounded error loop by filling the socket in both directions.
	// Exhausting the budget is terminal: close the channel so no later
	// valid frame can be accepted from the violating peer.
	if (!ChargeProtocolViolation ()) return false;
	std::string_view bounded = detail.substr (0, MAX_ERROR_DETAIL);
	return SendWithFdUntil (
		{ MessageType::Error, frame.requestId, EncodeError (frame.type, code, bounded) }, -1, false, deadline)
		.has_value ();
}

static i2p::expected<std::optional<Message>, std::string> ReceiveWithoutDescriptor (
	i2p::expected<std::optional<ReceivedMessage>, std::string> received)
{
	if (!received) return i2p::unexpected (received.error ());
	if (!received->has_value ()) return std::optional<Message> { };
	if ((*received)->fd >= 0)
	{
		::close ((*received)->fd);
		return i2p::unexpected ("unexpected SCM_RIGHTS descriptor");
	}
	return std::optional<Message> (std::move ((*received)->message));
}

i2p::expected<std::optional<Message>, std::string> Channel::Receive (int timeoutMs)
{
	return ReceiveWithoutDescriptor (ReceiveWithFd (timeoutMs));
}

i2p::expected<std::optional<Message>, std::string> Channel::ReceiveUntil (
	std::chrono::steady_clock::time_point deadline)
{
	return ReceiveWithoutDescriptor (ReceiveWithFdUntil (deadline));
}

i2p::expected<std::optional<ReceivedMessage>, std::string> Channel::ReceiveWithFd (int timeoutMs)
{
	return ReceiveWithFdUntil (IsInfiniteTimeout (timeoutMs), MakeDeadline (timeoutMs));
}

i2p::expected<std::optional<ReceivedMessage>, std::string> Channel::ReceiveWithFdUntil (
	std::chrono::steady_clock::time_point deadline)
{
	return ReceiveWithFdUntil (false, deadline);
}

i2p::expected<std::optional<ReceivedMessage>, std::string> Channel::ReceiveWithFdUntil (
	bool infinite, std::chrono::steady_clock::time_point deadline)
{
	if (!IsOpen ()) return i2p::unexpected ("channel is closed");
	// A SOCK_SEQPACKET record is delivered to exactly one reader.
	// Concurrent Receive/ReceiveWithFd callers therefore steal records
	// from each other; every endpoint must have a single reader (see the
	// header contract).

	// A protocol refusal is part of this receive, not a fresh operation.
	// Refusal writes get at most 250 ms and never more than a finite
	// call's remaining deadline (including nonblocking timeout zero).
	// Keep that deadline absolute through payload preparation and nested
	// sends so preemption cannot turn remaining time into a fresh budget.
	const auto refusalDeadline = [&]
	{
		const auto capped = MakeDeadline (250);
		return infinite ? capped : std::min (deadline, capped);
	};

	// Deliberately one buffer slot larger than a maximum frame so a
	// truncated SOCK_SEQPACKET record can never look like a valid frame.
	// The capacity is fixed for the whole call: every record of this loop
	// is received into the same storage, so a tolerated refusal that
	// continues the loop must not shrink it to the refused record's
	// length.
	std::string frame (HEADER_SIZE + MAX_MESSAGE_SIZE, '\0');
	alignas (struct cmsghdr) char control[256] { };
#if defined(__FreeBSD__)
	static_assert (sizeof (control) >= CMSG_SPACE (SOCKCRED2SIZE (CMGROUP_MAX)) + CMSG_SPACE (sizeof (int)));
#endif
	int flags = MSG_DONTWAIT;
#ifdef MSG_CMSG_CLOEXEC
	flags |= MSG_CMSG_CLOEXEC;
#endif
	struct msghdr header { };
	ssize_t received = -1;
	short readyEvents = 0;
	unsigned emptyRecords = 0;
	while (true)
	{
		short events = POLLIN;
#ifdef POLLRDHUP
		events |= POLLRDHUP;
#endif
		pollfd pfd { m_Fd, events, 0 };
		int result;
		do result = ::poll (&pfd, 1, PollTimeout (infinite, deadline));
		while (result < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
		if (result < 0)
		{
			const int error = errno;
			if (error == EINTR) return std::optional<ReceivedMessage> { };
			return i2p::unexpected (std::string ("poll: ") + strerror (error));
		}
		if (result == 0) return std::optional<ReceivedMessage> { };
		if (pfd.revents & POLLNVAL) return i2p::unexpected ("poll: invalid descriptor");
		readyEvents = pfd.revents;
		// Drain buffered records before reporting a hangup: POLLIN and
		// POLLHUP may arrive together when the peer has written and closed.
		if ((readyEvents
				& (POLLERR | POLLHUP
#ifdef POLLRDHUP
					| POLLRDHUP
#endif
					))
			&& !(readyEvents & POLLIN))
			return i2p::unexpected ("peer closed the channel");

		struct iovec iov { frame.data (), frame.size () };
		header = { };
		header.msg_iov = &iov;
		header.msg_iovlen = 1;
		header.msg_control = control;
		header.msg_controllen = sizeof (control);
		do received = ::recvmsg (m_Fd, &header, flags);
		while (received < 0 && errno == EINTR && (infinite || !DeadlineExpired (deadline)));
		if (received < 0)
		{
			const int error = errno;
			if (error == EINTR) return std::optional<ReceivedMessage> { };
			if (error == EAGAIN || error == EWOULDBLOCK)
			{
				if (!infinite && DeadlineExpired (deadline)) return std::optional<ReceivedMessage> { };
				continue; // another reader consumed the ready record
			}
			return i2p::unexpected (std::string ("recvmsg: ") + strerror (error));
		}

		// A record may carry private file bytes. Wipe the exact raw
		// extent even if framing or credential validation fails.
		auto wipeRecord = i2p::modern::ScopeExit ([&] () noexcept
			{ OPENSSL_cleanse (frame.data (), std::min (frame.size (), static_cast<size_t> (received))); });

		// Parse ancillary data before treating the record as accepted. A
		// truncated or duplicated descriptor set is a protocol violation;
		// close every descriptor the kernel delivered so it cannot leak.
		int receivedFd = -1;
#if defined(__linux__)
		bool receivedCredentials = false;
		struct ucred messageCredentials { };
#elif defined(__FreeBSD__)
		std::optional<PeerCredentials> recordPeer;
#endif
		bool ancillaryError = false;
		if (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ancillaryError = true;
		for (auto * cmsg = CMSG_FIRSTHDR (&header); cmsg; cmsg = CMSG_NXTHDR (&header, cmsg))
		{
			if (cmsg->cmsg_level != SOL_SOCKET) continue;
			if (cmsg->cmsg_type == SCM_RIGHTS)
			{
				// The public Channel API permits at most one descriptor per
				// operation. Close every descriptor in an oversized/duplicated
				// control message before rejecting the whole record.
				if (cmsg->cmsg_len < CMSG_LEN (0))
				{
					ancillaryError = true;
					continue;
				}
				const size_t dataLen = cmsg->cmsg_len - CMSG_LEN (0);
				const size_t count = dataLen / sizeof (int);
				if (count != 1 || (dataLen % sizeof (int)) != 0 || receivedFd >= 0)
				{
					for (size_t i = 0; i < count; ++i)
					{
						int descriptor = -1;
						memcpy (&descriptor, CMSG_DATA (cmsg) + i * sizeof (int), sizeof (descriptor));
						if (descriptor >= 0) ::close (descriptor);
					}
					ancillaryError = true;
					continue;
				}
				int descriptor = -1;
				memcpy (&descriptor, CMSG_DATA (cmsg), sizeof (descriptor));
				receivedFd = descriptor;
			}
#if defined(__linux__)
			else if (cmsg->cmsg_type == SCM_CREDENTIALS && cmsg->cmsg_len >= CMSG_LEN (sizeof (struct ucred)))
			{
				memcpy (&messageCredentials, CMSG_DATA (cmsg), sizeof (messageCredentials));
				receivedCredentials = true;
			}
#elif defined(__FreeBSD__)
			else if (cmsg->cmsg_type == SCM_CREDS2)
			{
				if (recordPeer) ancillaryError = true;
				recordPeer = ReadRecordPeer (cmsg);
				if (!recordPeer) ancillaryError = true;
			}
			else
				ancillaryError = true;
#endif
		}
#if defined(__FreeBSD__)
		// Close every delivered descriptor before returning a refusal.
		// This applies to empty and malformed records as well.
		if (receivedFd >= 0 && m_InheritedOnly) ancillaryError = true;
#endif
		if (ancillaryError)
		{
			if (receivedFd >= 0) ::close (receivedFd);
#if defined(__FreeBSD__)
			Close ();
#endif
			return i2p::unexpected ("invalid ancillary data");
		}
#if defined(__FreeBSD__)
		if (received > 0 && !(header.msg_flags & MSG_EOR))
		{
			if (receivedFd >= 0) ::close (receivedFd);
			Close ();
			return i2p::unexpected ("incomplete FreeBSD worker record");
		}
		if (received != 0 || recordPeer || !(readyEvents & (POLLERR | POLLHUP)))
		{
			if (!recordPeer || !m_PeerExpectation.configured
				|| !MatchesPeerExpectation (recordPeer->uid, recordPeer->gid, recordPeer->pid)
				|| (m_RecordPeer && (m_RecordPeer->uid != recordPeer->uid || m_RecordPeer->gid != recordPeer->gid
					|| m_RecordPeer->pid != recordPeer->pid)))
			{
				if (receivedFd >= 0) ::close (receivedFd);
				Close ();
				return i2p::unexpected ("missing or inconsistent SCM_CREDS2");
			}
			m_RecordPeer = recordPeer;
		}
#endif
		if (received == 0)
		{
			if (receivedFd >= 0)
			{
				::close (receivedFd);
				return i2p::unexpected ("descriptor on an empty record");
			}
			// EOF has no record credentials. Classify a terminal empty read
			// before authenticating live empty records; no frame is accepted.
			if (readyEvents
				& (POLLERR | POLLHUP
#ifdef POLLRDHUP
					| POLLRDHUP
#endif
					))
				return i2p::unexpected ("peer closed the channel");
			// A zero-length record is still a peer send and must satisfy the
			// same per-record credential rule as a data frame.
#if defined(__linux__)
			if (!receivedCredentials) return i2p::unexpected ("missing SCM_CREDENTIALS on an empty record");
			if (m_PeerExpectation.configured)
			{
				if (!MatchesPeerExpectation (messageCredentials.uid, messageCredentials.gid, messageCredentials.pid))
					return i2p::unexpected ("empty record failed the peer expectation");
			}
			else
			{
				auto emptyPeer = Credentials ();
				if (!emptyPeer) return i2p::unexpected (emptyPeer.error ());
				if (messageCredentials.uid != emptyPeer->uid || messageCredentials.gid != emptyPeer->gid)
					return i2p::unexpected ("empty record failed SCM_CREDENTIALS");
			}
#endif
			if (++emptyRecords > 8) return i2p::unexpected ("empty-record flood");
			continue; // consume the empty record and keep the channel usable
		}
#if defined(__linux__)
		// Authenticate before parsing or answering a record. Even a typed
		// refusal and its violation budget belong to an identified peer.
		// SO_PEERCRED is the creator snapshot, so spawned workers use the
		// explicit expectation; raw channels retain their kernel fallback.
		if (!receivedCredentials)
		{
			if (receivedFd >= 0) ::close (receivedFd);
			return i2p::unexpected ("missing SCM_CREDENTIALS");
		}
		if (m_PeerExpectation.configured)
		{
			if (!MatchesPeerExpectation (messageCredentials.uid, messageCredentials.gid, messageCredentials.pid))
			{
				if (receivedFd >= 0) ::close (receivedFd);
				return i2p::unexpected ("SCM_CREDENTIALS do not match the expected peer");
			}
		}
		else
		{
			auto peer = Credentials ();
			if (!peer)
			{
				if (receivedFd >= 0) ::close (receivedFd);
				return i2p::unexpected (peer.error ());
			}
			if (messageCredentials.uid != peer->uid || messageCredentials.gid != peer->gid)
			{
				if (receivedFd >= 0) ::close (receivedFd);
				return i2p::unexpected ("SCM_CREDENTIALS do not match peer");
			}
		}
#endif
		if (receivedFd >= 0)
		{
			// MSG_CMSG_CLOEXEC is not available on every supported UNIX. Do not
			// rely on the sender; apply FD_CLOEXEC to every received descriptor.
			const int descriptorFlags = fcntl (receivedFd, F_GETFD);
			if (descriptorFlags < 0 || fcntl (receivedFd, F_SETFD, descriptorFlags | FD_CLOEXEC) < 0)
			{
				::close (receivedFd);
				return i2p::unexpected (std::string ("fcntl(received FD_CLOEXEC): ") + strerror (errno));
			}
		}
		// Never shrink the receive buffer: the next recvmsg() of this
		// channel (a tolerated refusal below continues the loop) must still
		// have the full frame capacity, or a later legitimate record is
		// truncated and reported as a fatal ancillary-data fault. Decode a
		// view of this record instead of resizing the storage.
		const std::string_view record (frame.data (), static_cast<size_t> (received));
		auto message = Decode (record);
		if (!message)
		{
			if (receivedFd >= 0) ::close (receivedFd);
			if (m_EnforcementPolicy == EnforcementPolicy::Endpoint && IsRecoverableFrameFault (message.error ()))
			{
				// Only a record whose magic, version and declared length are
				// consistent can be attributed to a request id; answering a
				// corrupt header would let a peer claim an arbitrary one.
				// The type must also have a registry row: the typed Error
				// names the offending type, and its decoder rejects an
				// unknown one, so an answer to a frame nobody can name would
				// be unreadable by the very peer it is addressed to. Such a
				// frame is therefore fatal instead of answered.
				const auto inspection = InspectFrame (record);
				const bool attributable = inspection.headerPresent && inspection.magicValid
					&& inspection.version >= MIN_PROTOCOL_VERSION && inspection.version <= PROTOCOL_VERSION
					&& inspection.lengthConsistent && IsKnownMessageType (inspection.rawType);
				if (attributable)
				{
					const Message offending { static_cast<MessageType> (inspection.rawType), inspection.requestId,
						{ } };
					if (RejectFrame (offending, message.error ().code, message.error ().text, refusalDeadline ()))
						continue;
				}
			}
			return i2p::unexpected (std::string ("protocol: ") + std::string (message.error ().text));
		}
		if (m_EnforcementPolicy == EnforcementPolicy::Endpoint)
		{
			std::string descriptorFault;
			if (!ValidateRegistryDescriptor (message->type, receivedFd, descriptorFault))
			{
				if (receivedFd >= 0)
				{
					::close (receivedFd);
					receivedFd = -1;
				}
				if (!message->payload.empty ()) OPENSSL_cleanse (message->payload.data (), message->payload.size ());
				if (!RejectFrame (*message, ErrorCode::BadField, descriptorFault, refusalDeadline ()))
					return i2p::unexpected ("protocol: " + descriptorFault);
				continue;
			}
		}
		return std::optional<ReceivedMessage> (ReceivedMessage { std::move (*message), receivedFd });
	}
}

i2p::expected<PeerCredentials, std::string> Channel::Credentials () const
{
	if (!IsOpen ()) return i2p::unexpected ("channel is closed");
#if defined(__FreeBSD__)
	if (m_RecordPeer) return *m_RecordPeer;
	return i2p::unexpected ("no authenticated worker record");
#else
	const auto peer = i2p::ipc::UnixPeerCredentials (m_Fd);
	if (!peer || !std::in_range<uint32_t> (peer->uid) || !std::in_range<uint32_t> (peer->gid)
		|| !std::in_range<uint32_t> (peer->pid))
		return i2p::unexpected ("local IPC peer credentials unavailable or out of range");
	return PeerCredentials { static_cast<uint32_t> (peer->uid), static_cast<uint32_t> (peer->gid),
		static_cast<uint32_t> (peer->pid) };
#endif
}

i2p::expected<uint32_t, std::string> Channel::PeerUid () const
{
	auto credentials = Credentials ();
	if (!credentials) return i2p::unexpected (credentials.error ());
	return credentials->uid;
}
}

#endif
