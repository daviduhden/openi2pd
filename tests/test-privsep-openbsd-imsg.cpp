/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep openbsd imsg.
 *
 * Checks the OpenBSD imsg transport against the versioned frame
 * allowlist and payload decoding, including rejection of unknown types.
 *
 */

#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include "libi2pd/util.h"
#include "privsep/OpenBSDImsg.h"

using namespace i2p::privsep;

#if !defined(__OpenBSD__)
int main ()
{
	return 0;
}
#else
int main ()
{
	int fds[2] = { -1, -1 };
	assert (socketpair (AF_UNIX, SOCK_STREAM, 0, fds) == 0);
	auto left = ImsgChannel::AdoptValidated (fds[0], geteuid ());
	auto right = ImsgChannel::Adopt (fds[1]);
	assert (left.has_value ());
	assert (right.has_value ());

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

	// A failed oversized compose keeps caller descriptor ownership;
	// storage
	// callers must be able to close their own descriptor exactly once.
	{
		int local[2] = { -1, -1 };
		assert (socketpair (AF_UNIX, SOCK_STREAM, 0, local) == 0);
		auto channel = ImsgChannel::AdoptValidated (local[0], geteuid ());
		assert (channel.has_value ());
		const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
		assert (fd >= 0);
		std::string payload (MAX_IMSGSIZE + 1, 'x');
		auto sent = channel->Send (Message { MessageType::LogRecord, 7, payload }, fd);
		assert (!sent.has_value ());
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
	auto withFd = right->Receive (1000);
	assert (withFd.has_value ());
	assert (withFd->has_value ());
	assert ((*withFd)->message.type == MessageType::ConfigureLogFd);
	assert ((*withFd)->fd >= 0);
	struct stat info { };
	assert (fstat ((*withFd)->fd, &info) == 0);
	assert (S_ISREG (info.st_mode));
	close ((*withFd)->fd);
	return 0;
}
#endif
