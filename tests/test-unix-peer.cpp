/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercise the kernel credentials and stale-path policy shared by
 * the TUI and I2PControl on private pathname sockets.
 */

#include "UnixPeer.h"
#include "UnixSocketPath.h"
#include "TemporaryDirectory.h"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/resource.h>

namespace
{
using i2p::modern::ScopeExit;

struct Failure { const char * reason; };

void Require (bool condition, const char * reason)
{
	if (!condition) throw Failure { reason };
}

void CheckPeer (int fd)
{
	const auto peer = i2p::ipc::UnixPeerCredentials (fd);
	Require (peer && peer->uid == ::geteuid () && peer->gid == ::getegid (), "effective peer credentials");
#if defined(__linux__) || defined(__NetBSD__)
	Require (peer->pid == ::getpid (), "peer PID");
#else
	Require (peer->pid == 0, "getpeereid has no PID");
#endif
	Require (i2p::ipc::SameUnixUser (fd), "same-user admission");
}

void CheckBacklog (const sockaddr_un & address, const i2p::ipc::SocketIdentity & identity)
{
	// Hold every connection open until a nonblocking connect fails.
	// One successful connect does not establish a full accept queue.
	// OpenBSD raises small listen backlogs to sominconn (80) and
	// sonewconn() allows up to three times that limit, so raise the soft
	// descriptor limit and keep enough room to saturate every platform.
	struct rlimit files { };
	Require (::getrlimit (RLIMIT_NOFILE, &files) == 0, "read descriptor limit");
	if (files.rlim_cur < 512)
	{
		files.rlim_cur = files.rlim_max < 512 ? files.rlim_max : 512;
		(void) ::setrlimit (RLIMIT_NOFILE, &files);
	}
	std::array<int, 512> clients;
	clients.fill (-1);
	auto close = ScopeExit ([&]
	{
		for (int fd : clients)
			if (fd >= 0) ::close (fd);
	});
	size_t queued = 0;
	for (int & fd : clients)
	{
		fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
		Require (fd >= 0, "backlog client");
		const int flags = ::fcntl (fd, F_GETFL);
		Require (flags >= 0 && ::fcntl (fd, F_SETFL, flags | O_NONBLOCK) == 0, "nonblocking connect");
		if (::connect (fd, reinterpret_cast<const sockaddr *> (&address), sizeof (address)) != 0)
		{
			Require (errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNREFUSED, "full queue error");
			break;
		}
		++queued;
	}
	Require (queued && queued < clients.size (), "saturate accept queue");
	std::string error;
	Require (!i2p::ipc::PrepareSocketPath (address.sun_path, error)
		&& i2p::ipc::MatchesSocketPath (address.sun_path, identity), "preserve a busy listener");
}
}

int main ()
try
{
	using namespace i2p::ipc;
	static_assert (HasUnixPeerCredentials);
	// Keep the socket name short even with a long Darwin TMPDIR.
	const i2p::test::TemporaryDirectory temporary;
	const int cwd = ::open (".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	Require (cwd >= 0, "open working directory");
	auto returnToCwd = [cwd]
	{
		const bool restored = ::fchdir (cwd) == 0;
		::close (cwd);
		return restored;
	};
	auto restore = ScopeExit (returnToCwd);
	Require (::chdir (temporary.Path ().c_str ()) == 0, "enter private directory");
	Require (!SameUnixUser (-1) && !SameUnixUser (cwd), "reject invalid and nonsocket descriptors");

	sockaddr_un address { };
	address.sun_family = AF_UNIX;
	const std::string path = "peer.sock";
	std::memcpy (address.sun_path, path.c_str (), path.size () + 1);
	const auto * endpoint = reinterpret_cast<const sockaddr *> (&address);
	const int listener = ::socket (AF_UNIX, SOCK_STREAM, 0);
	Require (listener >= 0, "create listener");
	auto close = ScopeExit ([&] { ::close (listener); });
	Require (::bind (listener, endpoint, sizeof (address)) == 0, "bind listener");
	// Keep a failed assertion from leaving the socket path in the scratch
	// directory and masking the real failure in the destructor cleanup.
	auto removeSocket = ScopeExit ([&] { (void) ::unlink (path.c_str ()); });
	Require (::chmod (path.c_str (), 0660) == 0, "set initial permissions");
	const auto identity = IdentifySocketPath (path);
	Require (identity.valid && !identity.privateMode, "observe initial permissions");
	std::string error;
	Require (RestrictSocketPath (path, identity, error), "secure socket");
	Require (IdentifySocketPath (path).privateMode, "verify owner-only permissions");
	Require (!PrepareSocketPath (path, error) && MatchesSocketPath (path, identity), "preserve a bound socket");
	Require (::listen (listener, 1) == 0, "listen");
	Require (!UnixPeerCredentials (listener) && !SameUnixUser (listener), "reject listener credentials");
	Require (!PrepareSocketPath (path, error) && MatchesSocketPath (path, identity), "preserve an idle listener");
	pollfd queue { listener, POLLIN, 0 };
	Require (::poll (&queue, 1, 0) == 0, "leave the accept queue empty");
	{
		const int client = ::socket (AF_UNIX, SOCK_STREAM, 0);
		Require (client >= 0, "create client");
		auto closeClient = ScopeExit ([&] { ::close (client); });
		Require (!UnixPeerCredentials (client) && !SameUnixUser (client), "reject an unconnected client");
		Require (::connect (client, endpoint, sizeof (address)) == 0, "connect");
		// The TUI authenticates before sending its first request.
		CheckPeer (client);
		const int peer = ::accept (listener, nullptr, nullptr);
		Require (peer >= 0, "accept");
		auto closePeer = ScopeExit ([&] { ::close (peer); });
		CheckPeer (peer);
	}
	CheckBacklog (address, identity);
	Require (RemoveSocketPath (path, identity), "remove owned listener");
	removeSocket.dismiss ();
	restore.dismiss ();
	Require (returnToCwd (), "restore working directory");
	return 0;
}
catch (const Failure & failure)
{
	std::fprintf (stderr, "test-unix-peer: %s failed\n", failure.reason);
	return 1;
}
catch (...)
{
	std::fputs ("test-unix-peer: fixture failed\n", stderr);
	return 1;
}
