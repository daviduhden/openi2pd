/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep openbsd imsg.
 *
 * Checks the OpenBSD imsg transport against the versioned frame
 * allowlist and payload decoding, including rejection of unknown types.
 * A pledged child pins the adapter's own promise contract: its
 * addressless sendmsg(2)/recvmsg(2) I/O, unconditional fd passing and
 * AdoptValidated() AF_UNIX socket-option inspection require
 * "stdio unix recvfd sendfd", which no production worker role grants.
 *
 */

#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libi2pd/util.h"
#include "Modern.h"
#include "privsep/OpenBSDImsg.h"

using namespace i2p::privsep;

#if !defined(__OpenBSD__)
int main ()
{
	return 77;
}
#else
namespace
{
std::string OversizedPing (uint32_t requestId)
{
	PayloadWriter writer;
	writer.WriteU32 (PROTOCOL_MAGIC);
	writer.WriteU16 (PROTOCOL_VERSION);
	writer.WriteU16 (static_cast<uint16_t> (MessageType::Ping));
	writer.WriteU32 (requestId);
	writer.WriteU32 (1);
	writer.WriteU8 ('x');
	return writer.Data ();
}

int ReadRawImsg (struct imsgbuf * buffer, int fd, uint32_t & requestId, std::string & payload)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (1);
	while (std::chrono::steady_clock::now () < deadline)
	{
		struct imsg message { };
#if defined(I2PD_HAVE_IMSGBUF_GET)
		const int got = imsgbuf_get (buffer, &message);
#else
		const int got = imsg_get (buffer, &message);
#endif
		if (got < 0) return -1;
		if (got > 0)
		{
			auto freeMessage = i2p::modern::ScopeExit ([&] { imsg_free (&message); });
			requestId = imsg_get_id (&message);
			const size_t length = imsg_get_len (&message);
			payload.assign (length, '\0');
			if (length && imsg_get_data (&message, payload.data (), length) != 0) return -1;
			return 1;
		}
		pollfd pfd { fd, POLLIN, 0 };
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (
			deadline - std::chrono::steady_clock::now ());
		if (remaining.count () <= 0) return 0;
		const int polled = ::poll (&pfd, 1, static_cast<int> (remaining.count ()));
		if (polled < 0 && errno == EINTR) continue;
		if (polled <= 0) return polled;
		const int read = imsgbuf_read (buffer);
		if (read == 0) return -2;
		if (read < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return -1;
	}
	return 0;
}

void TestEndpointRefusalBudget ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	assert (::fcntl (pair[1], F_SETFL, ::fcntl (pair[1], F_GETFL) | O_NONBLOCK) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	assert (receiver->GetEnforcementPolicy () == EnforcementPolicy::Endpoint);
	assert (receiver->ProtocolViolations () == 0);
	struct imsgbuf sender { };
	assert (imsgbuf_init (&sender, pair[1]) == 0);
	for (unsigned attempt = 0; attempt < ImsgChannel::MAX_PROTOCOL_VIOLATIONS; ++attempt)
	{
		const uint32_t id = 500 + attempt;
		const auto raw = OversizedPing (id);
		assert (imsg_compose (&sender, 0, id, getpid (), -1, raw.data (), raw.size ()) != -1);
		assert (imsgbuf_write (&sender) == 0 && imsgbuf_queuelen (&sender) == 0);
		auto idle = receiver->ReceiveUntil (std::chrono::steady_clock::now () + std::chrono::milliseconds (100));
		assert (idle.has_value () && !idle->has_value ());
		assert (receiver->IsOpen ());
		assert (receiver->ProtocolViolations () == attempt + 1);
		uint32_t replyId = 0;
		std::string payload;
		assert (ReadRawImsg (&sender, pair[1], replyId, payload) == 1);
		assert (replyId == id);
		auto reply = Decode (payload);
		assert (reply && reply->type == MessageType::Error && reply->requestId == id);
		auto decodedError = DecodeError (reply->payload);
		assert (decodedError);
		assert (std::get<0> (*decodedError) == MessageType::Ping);
		// Ping has an empty payload ceiling, so the one-byte body in the
		// fixture is an attributable TooLarge fault, not Malformed.
		assert (std::get<1> (*decodedError) == ErrorCode::TooLarge);
	}
	const uint32_t id = 600;
	const auto raw = OversizedPing (id);
	assert (imsg_compose (&sender, 0, id, getpid (), -1, raw.data (), raw.size ()) != -1);
	assert (imsgbuf_write (&sender) == 0 && imsgbuf_queuelen (&sender) == 0);
	auto terminal = receiver->ReceiveUntil (std::chrono::steady_clock::now () + std::chrono::milliseconds (200));
	assert (!terminal.has_value ());
	assert (!receiver->IsOpen ());
	assert (receiver->ProtocolViolations () == ImsgChannel::MAX_PROTOCOL_VIOLATIONS + 1);
	uint32_t finalReplyId = 0;
	std::string finalPayload;
	// Exceeding the budget closes the channel without emitting a ninth
	// typed Error reply.
	assert (ReadRawImsg (&sender, pair[1], finalReplyId, finalPayload) != 1);
	imsgbuf_clear (&sender);
	close (pair[1]);
}

void TestEndpointDescriptorRefusal ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	assert (::fcntl (pair[1], F_SETFL, ::fcntl (pair[1], F_GETFL) | O_NONBLOCK) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	assert (receiver->GetEnforcementPolicy () == EnforcementPolicy::Endpoint);
	struct imsgbuf sender { };
	assert (imsgbuf_init (&sender, pair[1]) == 0);
	imsgbuf_allow_fdpass (&sender);
	const auto frame = Encode ({ MessageType::Ping, 29, { } });
	assert (frame);
	const int before = getdtablecount ();
	const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
	assert (fd >= 0);
	assert (imsg_compose (&sender, 0, 29, getpid (), fd, frame->data (), frame->size ()) != -1);
	assert (imsgbuf_write (&sender) == 0 && imsgbuf_queuelen (&sender) == 0);
	auto idle = receiver->ReceiveUntil (std::chrono::steady_clock::now () + std::chrono::milliseconds (100));
	assert (idle.has_value () && !idle->has_value ());
	assert (receiver->IsOpen ());
	assert (receiver->ProtocolViolations () == 1);
	uint32_t replyId = 0;
	std::string payload;
	assert (ReadRawImsg (&sender, pair[1], replyId, payload) == 1);
	assert (replyId == 29);
	auto reply = Decode (payload);
	assert (reply && reply->type == MessageType::Error && reply->requestId == 29);
	auto decodedError = DecodeError (reply->payload);
	assert (decodedError && std::get<0> (*decodedError) == MessageType::Ping
		&& std::get<1> (*decodedError) == ErrorCode::BadField);
	assert (getdtablecount () == before);
	receiver->Close ();
	imsgbuf_clear (&sender);
	close (pair[1]);
}

void TestAbsoluteDeadlineSend ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	const int capacity = 4096;
	assert (setsockopt (pair[0], SOL_SOCKET, SO_SNDBUF, &capacity, sizeof (capacity)) == 0);
	auto writer = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (writer);
	const Message request { MessageType::TorrentStorageRequest, 17, std::string (4096, 'x') };
	for (int attempt = 0; attempt < 64; ++attempt)
	{
		auto sent = writer->SendUntil (request, std::chrono::steady_clock::now () + std::chrono::milliseconds (30));
		if (sent) continue;
		assert (sent.error () == "imsg send timeout");
		assert (!writer->IsOpen ());
		assert (fcntl (pair[0], F_GETFD) == -1 && errno == EBADF);
		close (pair[1]);
		return;
	}
	assert (false);
}
void TestIdleHandoff ()
{
	for (const int type : { SOCK_STREAM, SOCK_SEQPACKET })
	{
		int pair[2] { };
		assert (socketpair (AF_UNIX, type, 0, pair) == 0);
		assert (write (pair[1], "x", 1) == 1);
		assert (!ImsgChannel::AdoptValidated (pair[0], geteuid ()));
		assert (fcntl (pair[0], F_GETFD) == -1 && errno == EBADF);
		close (pair[1]);

		assert (socketpair (AF_UNIX, type, 0, pair) == 0);
		close (pair[1]);
		assert (!ImsgChannel::AdoptValidated (pair[0], geteuid ()));
		assert (fcntl (pair[0], F_GETFD) == -1 && errno == EBADF);

		assert (socketpair (AF_UNIX, type, 0, pair) == 0);
		auto idle = ImsgChannel::AdoptValidated (pair[0], geteuid ());
		assert (idle);
		const int flags = fcntl (idle->Fd (), F_GETFD);
		assert (flags >= 0 && (flags & FD_CLOEXEC));
		close (pair[1]);
	}
}

void TestBlockedSend (int timeoutMs)
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	const int capacity = 4096;
	assert (setsockopt (pair[0], SOL_SOCKET, SO_SNDBUF, &capacity, sizeof (capacity)) == 0);
	auto writer = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (writer);
	// Leave the peer open without draining it. A timeout after compose
	// must discard the queue and preclude a later retry on this channel.
	const Message request { MessageType::TorrentStorageRequest, 17, std::string (4096, 'x') };
	for (int attempt = 0; attempt < 64; ++attempt)
	{
		auto sent = writer->Send (request, -1, timeoutMs);
		if (sent) continue;
		assert (sent.error () == "imsg send timeout");
		assert (!writer->IsOpen ());
		assert (fcntl (pair[0], F_GETFD) == -1 && errno == EBADF);
		assert (!writer->Send (request, -1, 0));
		close (pair[1]);
		return;
	}
	assert (false);
}

void TestDisconnectedSend ()
{
	// libutil uses sendmsg without MSG_NOSIGNAL. Keep signal disposition
	// local to a child, as an eventual imsg worker must do before use.
	const auto child = fork ();
	assert (child >= 0);
	if (!child)
	{
		if (std::signal (SIGPIPE, SIG_IGN) == SIG_ERR) _exit (1);
		int pair[2] { };
		if (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) != 0) _exit (2);
		auto writer = ImsgChannel::AdoptValidated (pair[0], geteuid ());
		if (!writer) _exit (3);
		char name[] = "/tmp/openi2pd-imsg-disconnect-XXXXXX";
		const int fd = mkstemp (name);
		if (fd < 0 || unlink (name) != 0) _exit (4);
		close (pair[1]);
		if (writer->Send ({ MessageType::ConfigureLogFd, 27, { } }, fd, 1000)) _exit (5);
		if (writer->IsOpen () || fcntl (pair[0], F_GETFD) != -1 || errno != EBADF) _exit (6);
		// Once composed, queue cleanup owns the caller's descriptor.
		if (fcntl (fd, F_GETFD) != -1 || errno != EBADF) _exit (7);
		_exit (0);
	}
	int status = 0;
	pid_t result;
	do result = waitpid (child, &status, 0);
	while (result < 0 && errno == EINTR);
	assert (result == child && WIFEXITED (status) && WEXITSTATUS (status) == 0);
}

void TestPledgedDescriptorExchange ()
{
	const pid_t child = fork ();
	assert (child >= 0);
	if (!child)
	{
		char name[] = "/tmp/openi2pd-imsg-pledge-XXXXXX";
		const int file = mkstemp (name);
		if (file < 0 || unlink (name) != 0) _exit (2);
		int pair[2] { };
		if (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) != 0) _exit (3);
		// The adapter enables fd passing in both directions and
		// AdoptValidated() inspects AF_UNIX socket options; these are the
		// exact promises required for a sandboxed caller.
		if (::pledge ("stdio unix recvfd sendfd", nullptr) != 0) _exit (4);
		auto sender = ImsgChannel::AdoptValidated (pair[0], geteuid ());
		auto receiver = ImsgChannel::Adopt (pair[1]);
		if (!sender || !receiver) _exit (5);
		if (!sender->Send (Message { MessageType::ConfigureLogFd, 7, { } }, file)) _exit (6);
		// A successfully composed descriptor is owned by the imsg queue.
		if (fcntl (file, F_GETFD) != -1 || errno != EBADF) _exit (7);
		auto received = receiver->Receive (1000);
		if (!received || !received->has_value ()) _exit (8);
		if ((*received)->message.type != MessageType::ConfigureLogFd || (*received)->message.requestId != 7)
			_exit (9);
		if ((*received)->fd < 0) _exit (10);
		close ((*received)->fd);
		_exit (0);
	}
	int status = 0;
	pid_t result;
	do result = waitpid (child, &status, 0);
	while (result < 0 && errno == EINTR);
	assert (result == child && WIFEXITED (status) && WEXITSTATUS (status) == 0);
}

void TestRejectedDescriptor ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	assert (receiver->GetEnforcementPolicy () == EnforcementPolicy::Endpoint);
	// Use a native sender so the local encoder's descriptor check
	// cannot mask a missing check or a leak on the receiving side. An
	// adopted endpoint answers an attributable descriptor fault once and
	// keeps serving within the shared violation budget.
	struct imsgbuf sender { };
	assert (imsgbuf_init (&sender, pair[1]) == 0);
	imsgbuf_allow_fdpass (&sender);
	const auto frame = Encode ({ MessageType::Ping, 29, { } });
	assert (frame);
	const int before = getdtablecount ();
	const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
	assert (fd >= 0);
	assert (imsg_compose (&sender, 0, 29, getpid (), fd, frame->data (), frame->size ()) != -1);
	assert (imsgbuf_write (&sender) == 0 && imsgbuf_queuelen (&sender) == 0);
	const auto refused =
		receiver->ReceiveUntil (std::chrono::steady_clock::now () + std::chrono::milliseconds (100));
	assert (refused.has_value () && !refused->has_value ());
	assert (receiver->IsOpen ());
	assert (receiver->ProtocolViolations () == 1);
	uint32_t replyId = 0;
	std::string payload;
	assert (ReadRawImsg (&sender, pair[1], replyId, payload) == 1);
	assert (replyId == 29);
	auto reply = Decode (payload);
	assert (reply && reply->type == MessageType::Error && reply->requestId == 29);
	auto decodedError = DecodeError (reply->payload);
	assert (decodedError && std::get<0> (*decodedError) == MessageType::Ping
		&& std::get<1> (*decodedError) == ErrorCode::BadField);
	assert (getdtablecount () == before);
	receiver->Close ();
	imsgbuf_clear (&sender);
	close (pair[1]);
}

void TestRejectedEnvelope (uint32_t type, uint32_t id)
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	struct imsgbuf sender { };
	assert (imsgbuf_init (&sender, pair[1]) == 0);
	const auto frame = Encode ({ MessageType::Ping, 29, { } });
	assert (frame);
	// A later valid frame must never cross the failed protocol boundary.
	assert (imsg_compose (&sender, type, id, getpid (), -1, frame->data (), frame->size ()) != -1);
	assert (imsg_compose (&sender, 0, 29, getpid (), -1, frame->data (), frame->size ()) != -1);
	assert (imsgbuf_flush (&sender) == 0);
	const auto rejected = receiver->Receive (1000);
	assert (!rejected && rejected.error () == "protocol: imsg envelope does not match the frame");
	assert (!receiver->IsOpen () && !receiver->Receive (0));
	assert (fcntl (pair[0], F_GETFD) < 0 && errno == EBADF);
	imsgbuf_clear (&sender);
	close (pair[1]);
}

void TestMalformedEnvelope ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	struct imsgbuf sender { };
	assert (imsgbuf_init (&sender, pair[1]) == 0);
	const auto raw = OversizedPing (77);
	// Recoverable frame fault with a mismatched outer imsg type must
	// still close fatally without a typed Error reply.
	assert (imsg_compose (&sender, 1, 77, getpid (), -1, raw.data (), raw.size ()) != -1);
	assert (imsgbuf_write (&sender) == 0 && imsgbuf_queuelen (&sender) == 0);
	const auto rejected = receiver->Receive (1000);
	assert (!rejected && rejected.error () == "protocol: imsg envelope does not match the frame");
	assert (!receiver->IsOpen ());
	assert (fcntl (pair[0], F_GETFD) < 0 && errno == EBADF);
	uint32_t replyId = 0;
	std::string payload;
	assert (ReadRawImsg (&sender, pair[1], replyId, payload) != 1);
	imsgbuf_clear (&sender);
	close (pair[1]);
}

void TestFragmentedEof ()
{
	int pair[2] { };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	auto receiver = ImsgChannel::AdoptValidated (pair[0], geteuid ());
	assert (receiver);
	assert (write (pair[1], "x", 1) == 1);
	const auto fragment = receiver->Receive (0);
	assert (fragment && !*fragment && receiver->IsOpen ());
	close (pair[1]);
	assert (!receiver->Receive (1000));
	assert (!receiver->IsOpen ());
	assert (fcntl (pair[0], F_GETFD) < 0 && errno == EBADF);
}
}

int main ()
{
	TestIdleHandoff ();
	TestBlockedSend (0);
	TestBlockedSend (50);
	TestDisconnectedSend ();
	TestRejectedDescriptor ();
	TestRejectedEnvelope (1, 29);
	TestRejectedEnvelope (0, 30);
	TestMalformedEnvelope ();
	TestFragmentedEof ();
	TestEndpointRefusalBudget ();
	TestEndpointDescriptorRefusal ();
	TestAbsoluteDeadlineSend ();
	TestPledgedDescriptorExchange ();
	int fds[2] = { -1, -1 };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, fds) == 0);
	auto left = ImsgChannel::AdoptValidated (fds[0], geteuid ());
	auto right = ImsgChannel::Adopt (fds[1]);
	assert (left.has_value ());
	assert (right.has_value ());
	const int adoptedFlags = fcntl (right->Fd (), F_GETFD);
	assert (adoptedFlags >= 0 && (adoptedFlags & FD_CLOEXEC));
	auto idle = right->Receive (0);
	assert (idle && !*idle && right->IsOpen ());

	auto uid = left->PeerUid ();
	assert (uid.has_value ());
	assert (*uid == geteuid ());

	// A validated adoption rejects a wrong peer uid and a non-socket, and
	// closes every rejected descriptor exactly once.
	{
		int wrong[2] = { -1, -1 };
		assert (socketpair (AF_UNIX, SOCK_STREAM, 0, wrong) == 0);
		assert (!ImsgChannel::AdoptValidated (wrong[0], geteuid () + 1).has_value ());
		assert (fcntl (wrong[0], F_GETFD) < 0 && errno == EBADF);
		close (wrong[1]);
		const int regular = open ("/dev/null", O_RDONLY | O_CLOEXEC);
		assert (regular >= 0);
		assert (!ImsgChannel::AdoptValidated (regular, geteuid ()).has_value ());
		assert (fcntl (regular, F_GETFD) < 0 && errno == EBADF);
	}
	// Only AF_UNIX stream/seqpacket sockets are accepted; a connected
	// foreign-family socket and a listening AF_UNIX socket are refused
	// before fdpass or credential checks.
	{
		const int inet = socket (AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
		assert (inet >= 0);
		assert (!ImsgChannel::AdoptValidated (inet, geteuid ()).has_value ());
		assert (fcntl (inet, F_GETFD) < 0 && errno == EBADF);

		char socketPath[] = "/tmp/openi2pd-imsg-listen-XXXXXX";
		const int placeholder = mkstemp (socketPath);
		assert (placeholder >= 0);
		close (placeholder);
		unlink (socketPath);
		const int listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		assert (listener >= 0);
		sockaddr_un address { };
		address.sun_family = AF_UNIX;
		assert (std::strlen (socketPath) < sizeof (address.sun_path));
		i2p::util::CopyString (address.sun_path, sizeof (address.sun_path), socketPath);
		assert (bind (listener, reinterpret_cast<sockaddr *> (&address), sizeof (address)) == 0);
		assert (listen (listener, 1) == 0);
		assert (!ImsgChannel::AdoptValidated (listener, geteuid ()).has_value ());
		assert (fcntl (listener, F_GETFD) < 0 && errno == EBADF);
		unlink (socketPath);
	}

	// The message fits the registry ceiling. The imsg header takes it
	// past the smaller transport limit, before descriptor transfer.
	{
		int local[2] = { -1, -1 };
		assert (socketpair (AF_UNIX, SOCK_STREAM, 0, local) == 0);
		auto channel = ImsgChannel::AdoptValidated (local[0], geteuid ());
		assert (channel.has_value ());
		const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
		assert (fd >= 0);
		const Message large { MessageType::TorrentStorageRequest, 7, std::string (MAX_IMSGSIZE - HEADER_SIZE, 'x') };
		assert (Encode (large));
		auto sent = channel->Send (large);
		assert (!sent && sent.error () == "frame exceeds MAX_IMSGSIZE");
		assert (!channel->Send (large, fd));
		assert (fcntl (fd, F_GETFD) >= 0);
		close (fd);
		close (local[1]);
		channel->Close ();
	}

	// A bounded payload survives the imsg envelope unchanged. Ping is
	// empty by registry policy, so a storage request type is used for the
	// payload case.
	assert (left->Send (Message { MessageType::TorrentStorageRequest, 7, "hello" }).has_value ());
	auto received = right->Receive (1000);
	assert (received.has_value ());
	assert (received->has_value ());
	assert ((*received)->message.type == MessageType::TorrentStorageRequest);
	assert ((*received)->message.requestId == 7);
	assert ((*received)->message.payload == "hello");
	assert ((*received)->fd < 0);

	// The encoder, not the transport, is the type authority: an unknown
	// type
	// is refused before a frame is queued and the channel stays usable.
	auto unknownType = left->Send (Message { static_cast<MessageType> (0xffff), 9, { } });
	assert (!unknownType.has_value ());
	// The descriptor policy is enforced on send before compose: a type
	// that forbids descriptors keeps caller ownership, and a RequiredFile
	// type cannot be sent without one.
	{
		const int forbidden = open ("/dev/null", O_RDONLY | O_CLOEXEC);
		assert (forbidden >= 0);
		auto descriptorOnPing = left->Send (Message { MessageType::Ping, 10, { } }, forbidden);
		assert (!descriptorOnPing.has_value ());
		assert (fcntl (forbidden, F_GETFD) >= 0);
		close (forbidden);
		auto missingDescriptor = left->Send (Message { MessageType::ConfigureLogFd, 11, { } });
		assert (!missingDescriptor.has_value ());
		// Zero budget still permits one nonblocking write on an idle socket.
		assert (left->Send (Message { MessageType::Ping, 9, { } }, -1, 0).has_value ());
		auto stillUsable = right->Receive (1000);
		assert (stillUsable.has_value () && stillUsable->has_value ());
		assert ((*stillUsable)->message.requestId == 9);
	}

	// imsgbuf_read may buffer several complete messages in one read. They
	// must all be consumed from the user buffer before polling again.
	assert (left->Send (Message { MessageType::Ping, 20, { } }).has_value ());
	assert (left->Send (Message { MessageType::Ping, 21, { } }).has_value ());
	assert (left->Send (Message { MessageType::Ping, 22, { } }).has_value ());
	for (uint32_t id : { 20u, 21u, 22u })
	{
		auto buffered = right->Receive (200);
		assert (buffered.has_value ());
		assert (buffered->has_value ());
		assert ((*buffered)->message.type == MessageType::Ping);
		assert ((*buffered)->message.requestId == id);
	}

	char filePath[] = "/tmp/openi2pd-imsg-fd-XXXXXX";
	const int fd = mkstemp (filePath);
	assert (fd >= 0);
	unlink (filePath);
	// imsg_compose(3) closes a successfully composed descriptor in the
	// sender. ConfigureLogFd is the registry type that may carry a regular
	// file descriptor, and both ends enforce its RequiredFile policy.
	assert (left->Send (Message { MessageType::ConfigureLogFd, 8, { } }, fd).has_value ());
	assert (fcntl (fd, F_GETFD) == -1 && errno == EBADF);
	auto withFd = right->Receive (1000);
	assert (withFd.has_value ());
	assert (withFd->has_value ());
	assert ((*withFd)->message.type == MessageType::ConfigureLogFd);
	assert ((*withFd)->fd >= 0);
	const int receivedFlags = fcntl ((*withFd)->fd, F_GETFD);
	assert (receivedFlags >= 0 && (receivedFlags & FD_CLOEXEC));
	struct stat info { };
	assert (fstat ((*withFd)->fd, &info) == 0);
	assert (S_ISREG (info.st_mode));
	close ((*withFd)->fd);
	return 0;
}
#endif
