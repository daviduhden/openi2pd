/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep linux ipc.
 *
 * Linux IPC checks for the private worker channel: SO_PEERCRED,
 * mandatory SCM_CREDENTIALS, single-descriptor SCM_RIGHTS transfer,
 * CLOEXEC and recovery after rejected frames.
 *
 */

#include <cassert>
#include <initializer_list>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <iostream>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#include "privsep/Channel.h"

using namespace i2p::privsep;

#if !defined(__linux__)
int main ()
{
	return 0;
}
#else
namespace
{
/*
 * Count the descriptors owned by this process. The directory descriptor
 * used for the scan is included in every measurement, so equal values
 * mean equal ownership. Returns -1 when /proc is unavailable; callers
 * then skip the comparison instead of failing on a non-procfs Linux
 * environment.
 */
int CountOpenFds ()
{
	DIR * dir = opendir ("/proc/self/fd");
	if (!dir) return -1;
	int count = 0;
	while (struct dirent * entry = readdir (dir))
	{
		if (entry->d_name[0] != '.') ++count;
	}
	closedir (dir);
	return count;
}

int OpenDescriptor (const char * path, int flags)
{
	const int fd = open (path, flags | O_CLOEXEC);
	assert (fd >= 0);
	return fd;
}

std::string BuildHeader (uint16_t type, uint32_t requestId, uint32_t length)
{
	PayloadWriter writer;
	writer.WriteU32 (PROTOCOL_MAGIC);
	writer.WriteU16 (PROTOCOL_VERSION);
	writer.WriteU16 (type);
	writer.WriteU32 (requestId);
	writer.WriteU32 (length);
	return writer.Data ();
}

/*
 * Send a raw record, optionally with SCM_RIGHTS descriptors. This
 * bypasses
 * Encode() on purpose: the receiver is the component under test.
 */
bool SendRawWithFds (int socketFd, std::string_view frame, const int * descriptors, size_t count)
{
	assert (count <= 4u);
	struct iovec iov { const_cast<char *> (frame.data ()), frame.size () };
	struct msghdr header { };
	header.msg_iov = &iov;
	header.msg_iovlen = 1;
	alignas (struct cmsghdr) char control[CMSG_SPACE (sizeof (int) * 4)] { };
	if (count > 0)
	{
		header.msg_control = control;
		header.msg_controllen = CMSG_SPACE (sizeof (int) * count);
		auto * cmsg = CMSG_FIRSTHDR (&header);
		cmsg->cmsg_level = SOL_SOCKET;
		cmsg->cmsg_type = SCM_RIGHTS;
		cmsg->cmsg_len = CMSG_LEN (sizeof (int) * count);
		memcpy (CMSG_DATA (cmsg), descriptors, sizeof (int) * count);
	}
	ssize_t sent;
	do sent = ::sendmsg (socketFd, &header, MSG_NOSIGNAL);
	while (sent < 0 && errno == EINTR);
	return sent == static_cast<ssize_t> (frame.size ());
}

bool SendRaw (int socketFd, std::string_view frame)
{
	return SendRawWithFds (socketFd, frame, nullptr, 0);
}

/*
 * A peer close reports POLLIN/POLLHUP/EOF, not a queued refusal record.
 * Peek without consuming so a buffered Error frame still fails.
 */
void ExpectNoPendingRefusal (int socketFd)
{
	char byte = 0;
	ssize_t peeked;
	do peeked = ::recv (socketFd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
	while (peeked < 0 && errno == EINTR);
	if (peeked < 0)
	{
		assert (errno == EAGAIN || errno == EWOULDBLOCK);
		return;
	}
	assert (peeked == 0); // EOF; no refusal bytes are queued
}

/*
 * A rejected record must be fully consumed. The next valid frame has to
 * arrive intact, otherwise a framing error would desynchronise the
 * channel.
 */
void ExpectReusable (Channel & sender, Channel & receiver, uint32_t requestId)
{
	assert (sender.Send (Message { MessageType::Ping, requestId, { } }).has_value ());
	auto received = receiver.Receive (1000);
	assert (received.has_value ());
	assert (received->has_value ());
	assert ((*received)->type == MessageType::Ping);
	assert ((*received)->requestId == requestId);
}

void TestPeerCredentials ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	auto credentials = pair->first.Credentials ();
	assert (credentials.has_value ());
	assert (credentials->uid == geteuid ());
	assert (credentials->gid == getegid ());
	assert (credentials->pid == static_cast<uint32_t> (getpid ()));

	auto uid = pair->first.PeerUid ();
	assert (uid.has_value ());
	assert (*uid == geteuid ());

	// Both ends describe the same process; SO_PEERCRED must not disagree.
	auto peer = pair->second.Credentials ();
	assert (peer.has_value ());
	assert (peer->uid == credentials->uid);
	assert (peer->gid == credentials->gid);

	// Credentials are unavailable once the local descriptor is gone,
	// rather
	// than silently returning a cached (stale) identity.
	pair->first.Close ();
	assert (!pair->first.Credentials ().has_value ());
	assert (!pair->first.PeerUid ().has_value ());
}

void TestEmptyRecordIsNotEof ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	// A zero-length SOCK_SEQPACKET record is not EOF. It must be consumed
	// without tearing down the channel or leaking an attached descriptor.
	const int before = CountOpenFds ();
	assert (SendRaw (pair->first.Fd (), ""));
	auto empty = pair->second.ReceiveWithFd (50);
	assert (empty.has_value ());
	assert (!empty->has_value ());
	ExpectReusable (pair->first, pair->second, 201);

	const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
	assert (SendRawWithFds (pair->first.Fd (), "", &fd, 1));
	close (fd);
	auto emptyWithFd = pair->second.ReceiveWithFd (50);
	assert (!emptyWithFd.has_value ());
	assert (emptyWithFd.error () == "descriptor on an empty record");
	if (before >= 0) assert (CountOpenFds () == before);
	ExpectReusable (pair->first, pair->second, 202);

	// A peer that floods empty records must be bounded, not allowed to
	// spin the receive loop for the caller's whole timeout.
	for (int i = 0; i < 9; ++i) assert (SendRaw (pair->first.Fd (), ""));
	auto flood = pair->second.ReceiveWithFd (500);
	assert (!flood.has_value ());
	assert (flood.error ().find ("empty-record flood") != std::string::npos);
}

void TestAdoptValidatedRejectsNonChannels ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	const uint32_t uid = geteuid ();

	// A regular file, a pipe and a stream socket are never an IPC channel.
	const int regular = OpenDescriptor ("/dev/null", O_RDONLY);
	assert (!Channel::AdoptValidated (regular, uid).has_value ());

	int pipeFds[2] = { -1, -1 };
	assert (::pipe (pipeFds) == 0);
	const int before = CountOpenFds ();
	assert (!Channel::AdoptValidated (pipeFds[0], uid).has_value ());
	if (before >= 0) assert (CountOpenFds () == before - 1); // rejected fd was closed
	::close (pipeFds[1]);

	int streamFds[2] = { -1, -1 };
	assert (::socketpair (AF_UNIX, SOCK_STREAM, 0, streamFds) == 0);
	assert (!Channel::AdoptValidated (streamFds[0], uid).has_value ());
	::close (streamFds[1]);

	// A valid endpoint is adopted with CLOEXEC and the expected peer UID.
	auto validated = Channel::AdoptValidated (pair->first.Release (), uid);
	assert (validated.has_value ());
	assert (fcntl (validated->Fd (), F_GETFD) >= 0);
	assert ((fcntl (validated->Fd (), F_GETFD) & FD_CLOEXEC) != 0);
}

void TestAdoptValidatedEnablesPasscred ()
{
	int fds[2] = { -1, -1 };
	assert (::socketpair (AF_UNIX, SOCK_SEQPACKET, 0, fds) == 0);
	auto receiver = Channel::AdoptValidated (fds[1], geteuid ());
	assert (receiver.has_value ());
	fds[1] = -1;
	Channel sender = Channel::Adopt (fds[0]);
	fds[0] = -1;
	assert (sender.Send (Message { MessageType::Ping, 301, { } }).has_value ());
	auto received = receiver->ReceiveWithFd (1000);
	assert (received.has_value ());
	assert (received->has_value ());
	assert ((*received)->message.requestId == 301);
	sender.Close ();
	receiver->Close ();
}

void TestMissingCredentialsRejected ()
{
	// SO_PASSCRED is what makes SCM_CREDENTIALS mandatory. A socketpair
	// that never enabled it models a peer that sends without credentials:
	// the channel must reject the record instead of accepting
	// unauthenticated input. This is the only credential-negative case
	// reachable without root, because the kernel refuses to let an
	// unprivileged sender forge a different uid/gid in SCM_CREDENTIALS.
	int fds[2] = { -1, -1 };
	assert (::socketpair (AF_UNIX, SOCK_SEQPACKET, 0, fds) == 0);
	Channel receiver = Channel::Adopt (fds[1]);
	fds[1] = -1; // owned by receiver from here on

	auto frame = Encode (Message { MessageType::Ping, 5, { } });
	assert (frame.has_value ());
	assert (SendRaw (fds[0], *frame));

	const int before = CountOpenFds ();
	auto received = receiver.ReceiveWithFd (1000);
	assert (!received.has_value ());
	assert (received.error ().find ("SCM_CREDENTIALS") != std::string::npos);
	if (before >= 0) assert (CountOpenFds () == before);

	::close (fds[0]);
}

void TestPeerExpectation ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	const uint32_t uid = static_cast<uint32_t> (geteuid ());
	const uint32_t gid = static_cast<uint32_t> (getegid ());

	// A frame from a different uid is rejected and the channel stays
	// usable.
	pair->second.ExpectPeer (PeerExpectation { uid + 1, gid, 0, true, false, false, true });
	assert (pair->first.Send (Message { MessageType::Ping, 401, { } }).has_value ());
	auto rejected = pair->second.Receive (1000);
	assert (!rejected.has_value ());
	assert (rejected.error ().find ("expected peer") != std::string::npos);

	pair->second.ExpectPeer (PeerExpectation { uid, gid, 0, true, false, false, true });
	assert (pair->first.Send (Message { MessageType::Ping, 402, { } }).has_value ());
	auto accepted = pair->second.Receive (1000);
	assert (accepted.has_value () && accepted->has_value ());
	assert ((*accepted)->requestId == 402);

	// A same-uid sender with a different pid is rejected when pid binding
	// is requested (the core binds the direct child pid).
	pair->second.ExpectPeer (
		PeerExpectation { uid, gid, static_cast<uint32_t> (getpid ()) + 1, true, true, false, true });
	assert (pair->first.Send (Message { MessageType::Ping, 403, { } }).has_value ());
	auto wrongPid = pair->second.Receive (1000);
	assert (!wrongPid.has_value ());

	// The predicate, independent of the kernel: an unprivileged worker
	// accepts
	// the root core as its spawner only when allowRoot is set.
	if (uid != 0)
	{
		pair->second.ExpectPeer (PeerExpectation { uid, gid, 0, true, false, true, true });
		assert (pair->second.MatchesPeerExpectation (0, gid, 0));
		pair->second.ExpectPeer (PeerExpectation { uid, gid, 0, true, false, false, true });
		assert (!pair->second.MatchesPeerExpectation (0, gid, 0));
	}
	pair->second.ExpectPeer (PeerExpectation { .uid = uid, .gid = gid, .requireGid = true, .configured = true });
	assert (!pair->second.MatchesPeerExpectation (uid + 1, gid, 0));
	assert (!pair->second.MatchesPeerExpectation (uid, gid + 1, 0));
	assert (pair->second.MatchesPeerExpectation (uid, gid, 0));
	// An unconfigured predicate defers to Receive's kernel credential
	// check; it cannot classify synthetic sender credentials itself.
	pair->second.ExpectPeer (PeerExpectation { });
	assert (pair->second.MatchesPeerExpectation (uid + 1, gid, 0));
	assert (pair->first.Send (Message { MessageType::Ping, 404, { } }).has_value ());
	auto legacy = pair->second.Receive (1000);
	assert (legacy.has_value () && legacy->has_value ());
	assert ((*legacy)->requestId == 404);
}

void TestAdoptRejectsPendingRecord ()
{
	int fds[2] = { -1, -1 };
	assert (::socketpair (AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) == 0);
	auto frame = Encode (Message { MessageType::Ping, 404, { } });
	assert (frame.has_value ());
	assert (::write (fds[1], frame->data (), frame->size ()) == static_cast<ssize_t> (frame->size ()));
	auto adopted = Channel::AdoptValidated (fds[0], static_cast<uint32_t> (geteuid ()));
	assert (!adopted.has_value ());
	assert (adopted.error ().find ("pending") != std::string::npos);
	::close (fds[1]);

	// A zero-length queued record has no payload bytes, so FIONREAD alone
	// would report zero; a peek must still reject the adoption.
	{
		int emptyFds[2] = { -1, -1 };
		assert (::socketpair (AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, emptyFds) == 0);
		assert (SendRaw (emptyFds[1], ""));
		auto withEmpty = Channel::AdoptValidated (emptyFds[0], static_cast<uint32_t> (geteuid ()));
		assert (!withEmpty.has_value ());
		assert (withEmpty.error ().find ("pending") != std::string::npos);
		::close (emptyFds[1]);
	}

	// An unconnected socket has no peer record or payload; it must not be
	// adopted as a live worker channel.
	{
		const int unconnected = ::socket (AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
		if (unconnected >= 0)
		{
			auto rejected = Channel::AdoptValidated (unconnected, static_cast<uint32_t> (geteuid ()));
			assert (!rejected.has_value ());
		}
	}
}

void TestDescriptorTransfer ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	const int before = CountOpenFds ();
	const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (1);
	assert (pair->first.SendWithFdUntil (Message { MessageType::Ping, 11, { } }, fd, deadline).has_value ());
	// SCM_RIGHTS duplicates the sender's descriptor; sending does not
	// transfer ownership of the local copy.
	assert (fcntl (fd, F_GETFD) >= 0);
	close (fd);

	auto received = pair->second.ReceiveWithFdUntil (deadline);
	assert (received.has_value ());
	assert (received->has_value ());
	assert ((*received)->message.type == MessageType::Ping);
	assert ((*received)->message.requestId == 11);
	assert ((*received)->fd >= 0);
	// The receiver must set FD_CLOEXEC regardless of MSG_CMSG_CLOEXEC
	// support.
	const int descriptorFlags = fcntl ((*received)->fd, F_GETFD);
	assert (descriptorFlags >= 0);
	assert ((descriptorFlags & FD_CLOEXEC) != 0);
	struct stat info { };
	assert (fstat ((*received)->fd, &info) == 0);
	assert (S_ISCHR (info.st_mode));
	close ((*received)->fd);
	if (before >= 0) assert (CountOpenFds () == before);

	// A descriptor is never silently consumed by the plain Receive API.
	const int beforePlain = CountOpenFds ();
	const int secondFd = OpenDescriptor ("/dev/null", O_RDONLY);
	assert (pair->first.SendWithFd (Message { MessageType::Ping, 12, { } }, secondFd).has_value ());
	close (secondFd);
	auto rejected = pair->second.Receive (1000);
	assert (!rejected.has_value ());
	assert (rejected.error ().find ("unexpected SCM_RIGHTS") != std::string::npos);
	// The rejected duplicate must be closed, not leaked.
	if (beforePlain >= 0) assert (CountOpenFds () == beforePlain);

	// The channel remains usable after the rejected descriptor frame.
	ExpectReusable (pair->first, pair->second, 13);
}

void TestMultipleDescriptorRejection ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	// The public API authorises at most one descriptor per operation. A
	// peer
	// that smuggles two must have both duplicates closed by the receiver.
	int descriptors[2] = { OpenDescriptor ("/dev/null", O_RDONLY), OpenDescriptor ("/dev/null", O_RDONLY) };
	auto frame = Encode (Message { MessageType::Ping, 21, { } });
	assert (frame.has_value ());

	const int before = CountOpenFds ();
	assert (SendRawWithFds (pair->first.Fd (), *frame, descriptors, 2));
	auto rejected = pair->second.ReceiveWithFd (1000);
	assert (!rejected.has_value ());
	// Both received copies must be closed: the sender's two originals are
	// still counted on both sides of the measurement.
	if (before >= 0) assert (CountOpenFds () == before);
	assert (fcntl (descriptors[0], F_GETFD) >= 0);
	assert (fcntl (descriptors[1], F_GETFD) >= 0);
	close (descriptors[0]);
	close (descriptors[1]);

	// Rejecting an ancillary-data record does not poison the channel.
	ExpectReusable (pair->first, pair->second, 22);
}

void TestDescriptorWithMalformedFrame ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	// The descriptor arrives before Decode() runs. If the frame is
	// invalid, the received duplicate must still be closed; a leak here
	// would survive every malformed-frame flood.
	auto frame = Encode (Message { MessageType::Ping, 41, { } });
	assert (frame.has_value ());
	std::string malformed = *frame;
	malformed[6] = static_cast<char> (0xff); // type becomes 0xffff
	malformed[7] = static_cast<char> (0xff);

	const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
	const int before = CountOpenFds ();
	assert (SendRawWithFds (pair->first.Fd (), malformed, &fd, 1));
	auto rejected = pair->second.ReceiveWithFd (1000);
	assert (!rejected.has_value ());
	if (before >= 0) assert (CountOpenFds () == before);
	// The sender's original is untouched.
	assert (fcntl (fd, F_GETFD) >= 0);
	close (fd);

	ExpectReusable (pair->first, pair->second, 42);
}

void TestMalformedFrames ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	Channel & sender = pair->first;
	Channel & receiver = pair->second;

	// A maximum frame must be sendable even when the host lowered
	// net.core.wmem_default. The kernel clamps the request to wmem_max,
	// which is still far above one 64 KiB record.
	int sendBuffer = 1 << 20;
	assert (setsockopt (sender.Fd (), SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof (sendBuffer)) == 0);

	// A truncated header is its own record on SOCK_SEQPACKET. It must be
	// rejected and must not be merged into the following frame.
	{
		auto valid = Encode (Message { MessageType::LogRecord, 1, "abc" });
		assert (valid.has_value ());
		assert (SendRaw (sender.Fd (), std::string_view (*valid).substr (0, HEADER_SIZE - 1)));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		ExpectReusable (sender, receiver, 101);
	}

	// A declared payload longer than the record really is a framing error
	// (not a size error) and is consumed before the next message.
	{
		auto truncated = Encode (Message { MessageType::LogRecord, 2, "abc" });
		assert (truncated.has_value ());
		assert (SendRaw (sender.Fd (), std::string_view (*truncated).substr (0, truncated->size () - 1)));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		ExpectReusable (sender, receiver, 102);
	}

	// Derive the first unknown type from the registry: formerly unused
	// numeric values can become valid when new operations are introduced.
	{
		uint32_t request = 103;
		for (const uint16_t type :
			{ uint16_t { 0 }, static_cast<uint16_t> (MAX_MESSAGE_TYPE + 1), uint16_t { 0xffff } })
		{
			assert (!IsKnownMessageType (type));
			assert (SendRaw (sender.Fd (), BuildHeader (type, request, 0)));
			auto unknown = receiver.Receive (1000);
			assert (!unknown.has_value ());
			assert (unknown.error ().find ("unknown type") != std::string::npos);
			ExpectReusable (sender, receiver, request++);
		}
		// This raw channel validates framing, not endpoint payloads or
		// authorization. ConfigureTorrentStorage is a registered type.
		const auto known = static_cast<uint16_t> (MessageType::ConfigureTorrentStorage);
		assert (IsKnownMessageType (known));
		assert (SendRaw (sender.Fd (), BuildHeader (known, 106, 0)));
		auto accepted = receiver.Receive (1000);
		assert (accepted.has_value () && accepted->has_value ());
		assert ((*accepted)->type == MessageType::ConfigureTorrentStorage);
		ExpectReusable (sender, receiver, 107);
	}

	// A declared length above the frame limit is a size error even when
	// the record itself is short.
	{
		assert (SendRaw (sender.Fd (), BuildHeader (2, 5, static_cast<uint32_t> (MAX_MESSAGE_SIZE))));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		assert (received.error ().find ("too large") != std::string::npos);
		ExpectReusable (sender, receiver, 105);
	}

	// A record larger than the receive buffer is truncated by the kernel
	// (MSG_TRUNC) and rejected as a whole; the excess bytes must not be
	// delivered as a second record.
	{
		std::string oversized = BuildHeader (2, 6, static_cast<uint32_t> (MAX_MESSAGE_SIZE - HEADER_SIZE));
		oversized.append (MAX_MESSAGE_SIZE - HEADER_SIZE + 128, 'x');
		assert (SendRaw (sender.Fd (), oversized));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		ExpectReusable (sender, receiver, 106);
	}

	// A record that is one byte above the frame limit still fits the
	// receive-buffer headroom, so truncation cannot mask it. The per-type
	// ceiling rejects it before the length comparison.
	{
		std::string slightlyOversized = BuildHeader (2, 8, static_cast<uint32_t> (MAX_MESSAGE_SIZE - HEADER_SIZE));
		slightlyOversized.append (MAX_MESSAGE_SIZE - HEADER_SIZE, 'y');
		slightlyOversized.push_back ('z');
		assert (slightlyOversized.size () == MAX_MESSAGE_SIZE + 1);
		assert (SendRaw (sender.Fd (), slightlyOversized));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		assert (received.error ().find ("too large") != std::string::npos);
		ExpectReusable (sender, receiver, 108);
	}

	// A declared length inside the type ceiling but one byte shorter than
	// the record is a framing error, so a peer cannot smuggle a second
	// frame.
	{
		std::string mismatched = BuildHeader (2, 8, 10);
		mismatched.append (11, 'z');
		assert (SendRaw (sender.Fd (), mismatched));
		auto received = receiver.Receive (1000);
		assert (!received.has_value ());
		assert (received.error ().find ("length mismatch") != std::string::npos);
		ExpectReusable (sender, receiver, 109);
	}

	// The largest legal per-type frame still fits the receive buffer, and
	// the next frame is read cleanly (no off-by-one in the headroom).
	{
		const size_t ceiling = MaxPayloadFor (MessageType::RouterStorageRequest);
		auto maximum = Encode (Message { MessageType::RouterStorageRequest, 7, std::string (ceiling, 'm') });
		assert (maximum.has_value ());
		assert (maximum->size () == HEADER_SIZE + ceiling);
		assert (SendRaw (sender.Fd (), *maximum));
		auto received = receiver.Receive (1000);
		assert (received.has_value ());
		assert (received->has_value ());
		assert ((*received)->requestId == 7);
		assert ((*received)->payload.size () == ceiling);
		// The whole payload must round-trip; a stale or short receive buffer
		// would leave zeroes or the previous record here.
		assert ((*received)->payload == std::string (ceiling, 'm'));
		ExpectReusable (sender, receiver, 107);
	}
}

void TestSendValidation ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	// A payload above the frame limit is rejected before any record is
	// queued; the next send must not inherit a partial header.
	auto tooLarge = pair->first.Send (Message { MessageType::LogRecord, 31, std::string (MAX_MESSAGE_SIZE, 'x') });
	assert (!tooLarge.has_value ());
	assert (tooLarge.error ().find ("too large") != std::string::npos);
	ExpectReusable (pair->first, pair->second, 32);

	// A closed descriptor number is rejected before sendmsg: nothing is
	// transmitted and the channel remains usable.
	const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
	close (fd);
	auto invalidFd = pair->first.SendWithFd (Message { MessageType::Ping, 33, { } }, fd);
	assert (!invalidFd.has_value ());
	assert (invalidFd.error ().find ("invalid descriptor") != std::string::npos);
	ExpectReusable (pair->first, pair->second, 34);

	// Endpoint enforcement also validates the outgoing descriptor policy:
	// a forbidden descriptor and a missing required descriptor are refused
	// before a record is queued.
	auto endpoint = Channel::CreatePair ();
	assert (endpoint.has_value ());
	endpoint->first.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	const int regular = OpenDescriptor ("/dev/null", O_RDONLY);
	auto forbidden = endpoint->first.SendWithFd (Message { MessageType::Ping, 35, { } }, regular);
	assert (!forbidden.has_value ());
	close (regular);
	ExpectReusable (endpoint->first, endpoint->second, 36);
	auto logConfig = EncodeLogConfig (false, "/tmp/openi2pd-missing.log", "test");
	assert (logConfig.has_value ());
	auto missing = endpoint->first.Send (Message { MessageType::ConfigureLogFd, 37, *logConfig });
	assert (!missing.has_value ());
	const int wrongKind = OpenDescriptor ("/dev/null", O_RDONLY);
	auto badKind = endpoint->first.SendWithFd (Message { MessageType::ConfigureLogFd, 38, *logConfig }, wrongKind);
	assert (!badKind.has_value ());
	close (wrongKind);
	ExpectReusable (endpoint->first, endpoint->second, 39);
}

void TestChannelOwnership ()
{
	const int before = CountOpenFds ();
	{
		auto first = Channel::CreatePair ();
		assert (first.has_value ());
		Channel target (std::move (first->first));
		const int replacedFd = target.Fd ();
		assert (replacedFd >= 0);

		// Move assignment must close the previous descriptor exactly once.
		auto second = Channel::CreatePair ();
		assert (second.has_value ());
		target = std::move (second->first);
		assert (fcntl (replacedFd, F_GETFD) == -1);
		assert (errno == EBADF);
		assert (target.IsOpen ());
		assert (second->first.Fd () == -1);
		second->first.Close (); // closing a moved-from channel is a no-op

		// Close is idempotent and must not double-close a reused number.
		const int closedFd = target.Fd ();
		assert (closedFd >= 0);
		target.Close ();
		target.Close ();
		assert (!target.IsOpen ());
		assert (fcntl (closedFd, F_GETFD) == -1);
		assert (errno == EBADF);
	}
	if (before >= 0) assert (CountOpenFds () == before);
}

void TestClosedChannel ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	pair->first.Close ();
	auto sent = pair->first.SendWithFd (Message { MessageType::Ping, 1, { } }, -1);
	assert (!sent.has_value ());

	// Peer close is an error, never an empty timeout: a worker that treats
	// EOF as a timeout would spin forever.
	auto received = pair->second.ReceiveWithFd (100);
	assert (!received.has_value ());
	assert (received.error ().find ("closed") != std::string::npos);

	// Repeated reads keep reporting the same terminal condition instead of
	// blocking or resurrecting the channel.
	for (int attempt = 0; attempt < 3; ++attempt)
	{
		auto again = pair->second.Receive (100);
		assert (!again.has_value ());
		assert (again.error ().find ("closed") != std::string::npos);
	}

	// A locally closed channel reports a local error rather than a
	// timeout.
	auto local = Channel::CreatePair ();
	assert (local.has_value ());
	local->second.Close ();
	auto localReceive = local->second.ReceiveWithFd (100);
	assert (!localReceive.has_value ());
	assert (localReceive.error ().find ("closed") != std::string::npos);
	assert (!local->second.Send (Message { MessageType::Ping, 2, { } }).has_value ());

	// POLLIN can accompany hangup. Drain and authenticate buffered frames
	// before the terminal read, which has no record credentials on Linux.
	// Ping has no payload; its encoded header is still a nonempty record.
	auto buffered = Channel::CreatePair ();
	assert (buffered.has_value ());
	assert (!buffered->first.Send (Message { MessageType::Ping, 3, "last" }).has_value ());
	assert (buffered->first.Send (Message { MessageType::Ping, 3, { } }).has_value ());
	buffered->first.Close ();
	auto last = buffered->second.Receive (100);
	assert (last.has_value () && last->has_value ());
	assert ((*last)->type == MessageType::Ping);
	assert ((*last)->requestId == 3 && (*last)->payload.empty ());
	auto afterLast = buffered->second.Receive (100);
	assert (!afterLast.has_value ());
	assert (afterLast.error ().find ("closed") != std::string::npos);

	// A closing sender cannot bypass the configured record identity check.
	auto rejected = Channel::CreatePair ();
	assert (rejected.has_value ());
	rejected->second.ExpectPeer (PeerExpectation { .uid = static_cast<uint32_t> (geteuid ()) + 1, .configured = true });
	assert (rejected->first.Send (Message { MessageType::Ping, 4, { } }).has_value ());
	rejected->first.Close ();
	auto unauthenticated = rejected->second.Receive (100);
	assert (!unauthenticated.has_value ());
	assert (unauthenticated.error ().find ("expected peer") != std::string::npos);

	// An empty queued record followed by close is terminal, never accepted
	// as data or returned as a retryable timeout.
	auto empty = Channel::CreatePair ();
	assert (empty.has_value ());
	assert (SendRaw (empty->first.Fd (), ""));
	empty->first.Close ();
	auto emptyClose = empty->second.Receive (100);
	assert (!emptyClose.has_value ());
	assert (emptyClose.error ().find ("closed") != std::string::npos);
}

void TestAuthenticateBeforeRefusal ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	auto & sender = pair->first;
	auto & receiver = pair->second;
	receiver.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	const uint32_t uid = static_cast<uint32_t> (geteuid ());
	const uint32_t gid = static_cast<uint32_t> (getegid ());
	receiver.ExpectPeer (PeerExpectation { .uid = uid + 1, .configured = true });

	// Both a recoverable frame fault and a descriptor-policy refusal are
	// silent for the wrong identity. Repetition must not spend the serving
	// endpoint's authenticated-peer violation budget or leak received FDs.
	for (bool descriptorFault : { false, true })
	{
		for (uint32_t attempt = 0; attempt < 10; ++attempt)
		{
			const int before = CountOpenFds ();
			if (descriptorFault)
			{
				const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
				auto frame = Encode (Message { MessageType::Ping, 500 + attempt, { } });
				assert (frame.has_value ());
				assert (SendRawWithFds (sender.Fd (), *frame, &fd, 1));
				::close (fd);
			}
			else
			{
				// Ping accepts no payload, but the known header is complete.
				auto frame = BuildHeader (static_cast<uint16_t> (MessageType::Ping), 500 + attempt, 1);
				frame += 'x';
				assert (SendRaw (sender.Fd (), frame));
			}
			auto refused = receiver.ReceiveWithFd (100);
			assert (!refused.has_value ());
			assert (refused.error ().find ("expected peer") != std::string::npos);
			ExpectNoPendingRefusal (sender.Fd ());
			if (before >= 0) assert (CountOpenFds () == before);
		}
	}

	// The same fault is answerable only after the expected identity is
	// restored. A succeeding Ping proves no earlier refusal consumed the
	// authenticated violation budget or desynchronized the record stream.
	receiver.ExpectPeer (PeerExpectation { .uid = uid, .gid = gid, .configured = true });
	auto malformed = BuildHeader (static_cast<uint16_t> (MessageType::Ping), 600, 1);
	malformed += 'x';
	assert (SendRaw (sender.Fd (), malformed));
	auto idle = receiver.ReceiveWithFd (50);
	assert (idle.has_value () && !idle->has_value ());
	auto response = sender.Receive (100);
	assert (response.has_value () && response->has_value ());
	assert ((*response)->type == MessageType::Error && (*response)->requestId == 600);
	ExpectReusable (sender, receiver, 601);
}

void TestProtocolViolationBudget ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	auto & sender = pair->first;
	auto & receiver = pair->second;
	receiver.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	for (unsigned attempt = 0; attempt < Channel::MAX_PROTOCOL_VIOLATIONS; ++attempt)
	{
		auto malformed = BuildHeader (static_cast<uint16_t> (MessageType::Ping), 2000 + attempt, 1);
		malformed += 'x';
		assert (SendRaw (sender.Fd (), malformed));
		auto idle = receiver.ReceiveWithFd (0);
		assert (idle.has_value () && !idle->has_value ());
		auto refusal = sender.Receive (1000);
		assert (refusal.has_value () && refusal->has_value ());
		assert ((*refusal)->type == MessageType::Error);
		assert ((*refusal)->requestId == 2000 + attempt);
		assert (receiver.ProtocolViolations () == attempt + 1);
	}
	// The ninth fault exceeds the budget, closes the serving endpoint and
	// produces no further refusal.
	auto terminalMalformed = BuildHeader (static_cast<uint16_t> (MessageType::Ping), 3000, 1);
	terminalMalformed += 'x';
	assert (SendRaw (sender.Fd (), terminalMalformed));
	auto terminal = receiver.ReceiveWithFd (0);
	assert (!terminal.has_value ());
	assert (terminal.error ().find ("protocol:") != std::string::npos);
	assert (!receiver.IsOpen ());
	assert (receiver.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS + 1);
	ExpectNoPendingRefusal (sender.Fd ());
	sender.Close ();
}

void TestTransactionDeadline ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	const auto deadline = std::chrono::steady_clock::now () - std::chrono::seconds (1);
	// Expiry permits immediate progress but must never restart a wait.
	assert (pair->first.SendUntil ({ MessageType::Ping, 10, { } }, deadline));
	auto ready = pair->second.ReceiveWithFdUntil (deadline);
	assert (ready && ready->has_value ());
	assert ((*ready)->message.requestId == 10 && (*ready)->fd == -1);
	const auto started = std::chrono::steady_clock::now ();
	auto empty = pair->second.ReceiveUntil (deadline);
	assert (empty && !empty->has_value ());
	assert (std::chrono::steady_clock::now () - started < std::chrono::seconds (2));
	assert (pair->first.SendWithFdUntil ({ MessageType::Ping, 11, { } }, -1, deadline));
	auto next = pair->second.ReceiveUntil (deadline);
	assert (next && next->has_value () && (*next)->requestId == 11);
}

void TestSendDeadlineAfterDrain ()
{
	// Linux's writable threshold can remain unsatisfied after one queued
	// record drains even though a small nonblocking send fits. Zero budget
	// must still permit one immediate send attempt without waiting for
	// POLLOUT. Saturation coverage below separately pins bounded retries.
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	int sendBuffer = 4096;
	assert (setsockopt (pair->first.Fd (), SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof (sendBuffer)) == 0);

	const std::string payload (512 - HEADER_SIZE, 'r');
	int queued = 0;
	for (; queued < 1000; ++queued)
	{
		auto frame = Encode (Message { MessageType::LogRecord, static_cast<uint32_t> (queued), payload });
		assert (frame.has_value ());
		const ssize_t sent = ::send (pair->first.Fd (), frame->data (), frame->size (), MSG_DONTWAIT | MSG_NOSIGNAL);
		if (sent < 0)
		{
			assert (errno == EAGAIN || errno == EWOULDBLOCK);
			break;
		}
		assert (sent == static_cast<ssize_t> (frame->size ()));
	}
	assert (queued > 0);
	assert (queued < 1000);

	// Release one slot while most records remain queued. A pre-send poll
	// can still report no readiness; it must not suppress the attempt.
	auto first = pair->second.Receive (1000);
	assert (first.has_value ());
	assert (first->has_value ());
	assert ((*first)->requestId == 0);
	first->reset ();

	const auto started = std::chrono::steady_clock::now ();
	const std::string resumedPayload (64, 's');
	auto sent = pair->first.Send (Message { MessageType::LogRecord, 1000, resumedPayload }, 0);
	const auto elapsed = std::chrono::steady_clock::now () - started;
	if (!sent)
		std::cerr << "post-drain send failed after " << queued << " queued frames: " << sent.error () << std::endl;
	assert (sent.has_value ());
	assert (elapsed < std::chrono::seconds (2));

	for (int index = 1; index < queued; ++index)
	{
		auto received = pair->second.Receive (1000);
		assert (received.has_value ());
		assert (received->has_value ());
		assert ((*received)->requestId == static_cast<uint32_t> (index));
		assert ((*received)->payload == payload);
	}
	auto final = pair->second.Receive (1000);
	assert (final.has_value ());
	assert (final->has_value ());
	assert ((*final)->requestId == 1000);
	assert ((*final)->payload == resumedPayload);

	// An empty queue is still governed by the same absolute deadline.
	const auto emptyStarted = std::chrono::steady_clock::now ();
	auto empty = pair->second.Receive (50);
	const auto emptyElapsed = std::chrono::steady_clock::now () - emptyStarted;
	assert (empty.has_value ());
	assert (!empty->has_value ());
	assert (emptyElapsed < std::chrono::seconds (2));
}

void TestReceiveDeadline ()
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());

	const auto started = std::chrono::steady_clock::now ();
	auto empty = pair->second.ReceiveWithFd (50);
	const auto elapsed = std::chrono::steady_clock::now () - started;
	assert (empty.has_value ());
	assert (!empty->has_value ());
	assert (elapsed < std::chrono::seconds (2));

	// A zero timeout performs one non-blocking readiness check.
	const auto zeroStarted = std::chrono::steady_clock::now ();
	auto zero = pair->second.ReceiveWithFd (0);
	const auto zeroElapsed = std::chrono::steady_clock::now () - zeroStarted;
	assert (zero.has_value ());
	assert (!zero->has_value ());
	assert (zeroElapsed < std::chrono::seconds (1));
}

void TestRefusalSharesReceiveDeadline ()
{
	for (const int budget : { 0, 25 })
	{
		for (bool descriptorFault : { false, true })
		{
			auto pair = Channel::CreatePair ();
			assert (pair.has_value ());
			auto & sender = pair->first;
			auto & receiver = pair->second;
			receiver.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
			int sendBuffer = 4096;
			assert (setsockopt (receiver.Fd (), SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof (sendBuffer)) == 0);

			// Saturate the reply direction with the smallest valid records.
			// A refused large write alone would not prove a small Error cannot
			// still fit in the remaining socket-buffer space.
			int queued = 0;
			for (; queued < 1000; ++queued)
			{
				auto frame = Encode (Message { MessageType::Ping, static_cast<uint32_t> (queued), { } });
				assert (frame.has_value ());
				const auto sent = ::send (receiver.Fd (), frame->data (), frame->size (), MSG_DONTWAIT | MSG_NOSIGNAL);
				if (sent < 0)
				{
					assert (errno == EAGAIN || errno == EWOULDBLOCK);
					break;
				}
				assert (sent == static_cast<ssize_t> (frame->size ()));
			}
			assert (queued > 0 && queued < 1000);

			const int before = CountOpenFds ();
			if (descriptorFault)
			{
				const int fd = OpenDescriptor ("/dev/null", O_RDONLY);
				auto frame = Encode (Message { MessageType::Ping, 1001, { } });
				assert (frame.has_value ());
				assert (SendRawWithFds (sender.Fd (), *frame, &fd, 1));
				::close (fd);
			}
			else
			{
				auto frame = BuildHeader (static_cast<uint16_t> (MessageType::Ping), 1001, 1);
				frame += 'x';
				assert (SendRaw (sender.Fd (), frame));
			}
			const auto started = std::chrono::steady_clock::now ();
			auto rejected = receiver.ReceiveWithFd (budget);
			const auto elapsed = std::chrono::steady_clock::now () - started;
			assert (!rejected.has_value ());
			assert (elapsed < std::chrono::seconds (2));
			if (before >= 0) assert (CountOpenFds () == before);
			// Source contracts pin the inherited absolute send deadline;
			// this runtime bound permits runner scheduling and instrumentation.
			for (int index = 0; index < queued; ++index)
			{
				auto received = sender.Receive (100);
				assert (received.has_value () && received->has_value ());
				assert ((*received)->type == MessageType::Ping);
				assert ((*received)->requestId == static_cast<uint32_t> (index));
			}
			ExpectNoPendingRefusal (sender.Fd ());
			ExpectReusable (sender, receiver, 1002);
		}
	}
}

void TestSendQueueSaturation ()
{
	// Simulate a wedged peer without any network: shrink the sender's
	// socket buffer, queue records until the kernel refuses more, then
	// check that a bounded Channel::Send fails promptly instead of
	// blocking forever. This models backpressure; it does not model a
	// worker that is slow to parse.
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	int sendBuffer = 4096;
	assert (setsockopt (pair->first.Fd (), SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof (sendBuffer)) == 0);

	const std::string payload (512 - HEADER_SIZE, 'q');
	int queued = 0;
	for (; queued < 1000; ++queued)
	{
		auto frame = Encode (Message { MessageType::LogRecord, static_cast<uint32_t> (queued), payload });
		assert (frame.has_value ());
		const ssize_t sent = ::send (pair->first.Fd (), frame->data (), frame->size (), MSG_DONTWAIT | MSG_NOSIGNAL);
		if (sent < 0)
		{
			assert (errno == EAGAIN || errno == EWOULDBLOCK);
			break;
		}
		assert (sent == static_cast<ssize_t> (frame->size ()));
	}
	assert (queued > 0);
	assert (queued < 1000);

	// The single immediate attempt cannot turn zero budget into a wait
	// when the queue really is full, and must leave all records intact.
	auto immediate = pair->first.Send (Message { MessageType::LogRecord, 998, payload }, 0);
	assert (!immediate.has_value ());
	assert (immediate.error () == "send timeout");

	const auto started = std::chrono::steady_clock::now ();
	auto blocked = pair->first.Send (Message { MessageType::LogRecord, 999, payload }, 50);
	const auto elapsed = std::chrono::steady_clock::now () - started;
	assert (!blocked.has_value ());
	// Either poll times out or sendmsg returns EAGAIN; both are bounded.
	assert (elapsed < std::chrono::seconds (2));

	// Drain exactly the records that were accepted. Every record must
	// decode and arrive in order, proving the failed send did not corrupt
	// framing.
	for (int index = 0; index < queued; ++index)
	{
		auto received = pair->second.Receive (1000);
		assert (received.has_value ());
		assert (received->has_value ());
		assert ((*received)->requestId == static_cast<uint32_t> (index));
		// The failed send must not have left a partial/duplicated record.
		assert ((*received)->payload == payload);
	}

	// Space is available again; the channel is not permanently wedged.
	assert (pair->first.Send (Message { MessageType::Ping, 1000, { } }, 1000).has_value ());
	auto final = pair->second.Receive (1000);
	assert (final.has_value ());
	assert (final->has_value ());
	assert ((*final)->requestId == 1000);
}
}

int main ()
{
	TestPeerCredentials ();
	TestEmptyRecordIsNotEof ();
	TestAdoptValidatedRejectsNonChannels ();
	TestAdoptValidatedEnablesPasscred ();
	TestAdoptRejectsPendingRecord ();
	TestPeerExpectation ();
	TestMissingCredentialsRejected ();
	TestDescriptorTransfer ();
	TestMultipleDescriptorRejection ();
	TestDescriptorWithMalformedFrame ();
	TestMalformedFrames ();
	TestSendValidation ();
	TestChannelOwnership ();
	TestClosedChannel ();
	TestAuthenticateBeforeRefusal ();
	TestProtocolViolationBudget ();
	TestTransactionDeadline ();
	TestSendDeadlineAfterDrain ();
	TestReceiveDeadline ();
	TestRefusalSharesReceiveDeadline ();
	TestSendQueueSaturation ();
	return 0;
}
#endif
