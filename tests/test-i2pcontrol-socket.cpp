/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2pcontrol socket.
 *
 * Runtime regression for the I2PControl AF_UNIX path policy: a
 * pre-existing regular file or directory is never unlinked, an owned
 * stale socket is replaced, the path is restricted to 0600 after bind,
 * the path is removed only while it is still the recorded socket, and a
 * same-user peer is recognised. The different-UID case is skipped
 * unless the process can switch credentials. The TLS service itself is
 * not started.
 *
 */

// I2PControl publishes the AF_UNIX helpers only when Asio reports local
// socket support; include the configuration header before guarding the
// test.
#include <boost/asio.hpp>

#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS) && !defined(_WIN32)

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include <grp.h>
#include <pwd.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "../daemon/I2PControl.h"
#include "Modern.h"

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}

bool ConnectedPair (int (&pair)[2])
{
#ifdef __NetBSD__
	// NetBSD 10 records LOCAL_PEEREID during listen/connect, but
	// socketpair skips those steps. Create a private path under the
	// caller's current identity, including after the child drops root.
	char directory[] = "/tmp/i2pd-credential-XXXXXX";
	if (!::mkdtemp (directory)) return false;
	auto cleanup = i2p::modern::ScopeExit ([&] { ::rmdir (directory); });
	sockaddr_un address { };
	address.sun_family = AF_UNIX;
	const int length = std::snprintf (address.sun_path, sizeof (address.sun_path), "%s/peer", directory);
	if (length <= 0 || static_cast<size_t> (length) >= sizeof (address.sun_path)) return false;
	const auto * endpoint = reinterpret_cast<const sockaddr *> (&address);
	const int listener = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (listener < 0) return false;
	auto close = i2p::modern::ScopeExit ([&] { ::close (listener); });
	if (::bind (listener, endpoint, sizeof (address)) != 0) return false;
	auto remove = i2p::modern::ScopeExit ([&] { ::unlink (address.sun_path); });
	if (::listen (listener, 1) != 0) return false;
	pair[0] = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (pair[0] < 0) return false;
	if (::connect (pair[0], endpoint, sizeof (address)) == 0
		&& (pair[1] = ::accept4 (listener, nullptr, nullptr, SOCK_CLOEXEC)) >= 0)
		return true;
	::close (pair[0]);
	return false;
#else
	return ::socketpair (AF_UNIX, SOCK_STREAM, 0, pair) == 0;
#endif
}

// Keep a connected root peer across the credential drop. A new
// pair must still be admitted, ruling out unconditional refusal.
bool CheckCredentialDrop (int peer)
{
	using i2p::client::localcontrol::IsSameUserPeer;
	const auto * account = getpwnam ("nobody");
	if (!account || !account->pw_uid || !account->pw_gid) return false;
	const auto uid = account->pw_uid;
	const auto gid = account->pw_gid;
	const auto child = fork ();
	if (child < 0) return false;
	if (child == 0)
	{
		if (setgroups (0, nullptr) || setgid (gid) || setuid (uid) || geteuid () != uid || getegid () != gid) _exit (2);
		if (IsSameUserPeer (peer)) _exit (3);
		int local[2] { };
		if (!ConnectedPair (local)) _exit (4);
		const bool admitted = IsSameUserPeer (local[0]);
		::close (local[0]);
		::close (local[1]);
		_exit (admitted ? 0 : 5);
	}
	int status = 0;
	pid_t result;
	do
	{
		result = waitpid (child, &status, 0);
	} while (result < 0 && errno == EINTR);
	return result == child && WIFEXITED (status) && WEXITSTATUS (status) == 0;
}

bool Exists (const std::string & path)
{
	struct stat status { };
	return lstat (path.c_str (), &status) == 0;
}

int BindUnixSocket (const std::string & path)
{
	const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	sockaddr_un address { };
	address.sun_family = AF_UNIX;
	if (path.size () >= sizeof (address.sun_path))
	{
		::close (fd);
		return -1;
	}
	std::memcpy (address.sun_path, path.c_str (), path.size () + 1);
	if (::bind (fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) != 0)
	{
		::close (fd);
		return -1;
	}
	if (::listen (fd, 1) != 0)
	{
		::close (fd);
		::unlink (path.c_str ());
		return -1;
	}
	return fd;
}
}

int main ()
{
	using namespace i2p::client::localcontrol;

	char directory[] = "/tmp/i2pd-control-socket-XXXXXX";
	if (!mkdtemp (directory))
	{
		std::cerr << "FAIL: can't create a temporary directory" << std::endl;
		return 1;
	}
	const std::string base (directory);
	const std::string filePath = base + "/regular";
	const std::string directoryPath = base + "/subdir";
	const std::string socketPath = base + "/control.sock";
	std::string error;

	// A fresh path needs no cleanup.
	Check (PrepareSocketPath (base + "/absent", error), "absent path is accepted");

	// A regular file must never be unlinked, even when it is owned by us.
	{
		FILE * file = std::fopen (filePath.c_str (), "w");
		Check (file != nullptr, "regular file created");
		if (file) std::fclose (file);
		Check (!PrepareSocketPath (filePath, error), "regular file is refused");
		Check (Exists (filePath), "regular file is not unlinked");
	}

	// A directory must never be unlinked either.
	Check (mkdir (directoryPath.c_str (), 0700) == 0, "directory created");
	Check (!PrepareSocketPath (directoryPath, error), "directory is refused");
	Check (Exists (directoryPath), "directory is not unlinked");

	// An owned stale socket is replaced.
	{
		const int fd = BindUnixSocket (socketPath);
		Check (fd >= 0, "stale socket bound");
		if (fd >= 0) ::close (fd);
		if (fd >= 0)
		{
			Check (Exists (socketPath), "stale socket exists");
			Check (PrepareSocketPath (socketPath, error), "owned stale socket is accepted");
			Check (!Exists (socketPath), "owned stale socket is removed");
		}
	}

	// The mode is restricted to owner read/write after bind, and removal
	// is tied to the identity of the socket this process created.
	{
		const int fd = BindUnixSocket (socketPath);
		Check (fd >= 0, "socket bound for mode check");
		if (fd >= 0)
		{
			const auto identity = IdentifySocketPath (socketPath);
			Check (RestrictSocketPath (socketPath, identity, error), "mode restriction succeeds");
			Check (!PrepareSocketPath (socketPath, error), "active owned socket is preserved");
			struct stat status { };
			Check (lstat (socketPath.c_str (), &status) == 0, "socket stat");
			if (S_ISSOCK (status.st_mode))
				Check ((status.st_mode & 07777) == (S_IRUSR | S_IWUSR), "socket mode is 0600");

			Check (identity.valid, "socket identity recorded");

			// Keep the original listener open like I2PControlService does
			// until after unlinking its path. The live inode prevents immediate
			// inode reuse from making this replacement look identical.
			::unlink (socketPath.c_str ());
			const int replacement = BindUnixSocket (socketPath);
			Check (replacement >= 0, "replacement socket bound");
			if (replacement >= 0)
			{
				Check (!RestrictSocketPath (socketPath, identity, error), "stale identity cannot chmod a replacement");
				Check (!RemoveSocketPath (socketPath, identity), "stale identity does not remove a replacement");
				Check (Exists (socketPath), "replacement socket survives a stale identity");
				const auto replacementIdentity = IdentifySocketPath (socketPath);
				Check (RemoveSocketPath (socketPath, replacementIdentity), "own identity removes the socket");
				Check (!Exists (socketPath), "own socket is removed");
				::close (replacement);
			}
			::close (fd);

			// An absent path is never reported as removed.
			SocketIdentity absent;
			Check (!RemoveSocketPath (socketPath, absent), "absent path with no identity is not removed");
		}
	}

	// Exercise the actual listener owner twice. Polling the canceled
	// accept from the old generation must not retire the new endpoint.
	{
		using Protocol = boost::asio::local::stream_protocol;
		boost::asio::io_context service;
		Protocol::socket waiting (service);
		bool canceled = false;
		{
			Listener listener (service, socketPath);
			listener.Acceptor ().async_accept (waiting, [&] (const boost::system::error_code & ec)
			{ canceled = ec == boost::asio::error::operation_aborted; });
			Check (Exists (socketPath), "listener created its path");
		}
		Check (!Exists (socketPath), "stop removed the listener path");
		{
			Listener listener (service, socketPath);
			service.poll ();
			Check (canceled && Exists (socketPath), "restart after a canceled accept");
			Protocol::socket incoming (service), client (service);
			client.connect (Protocol::endpoint (socketPath));
			listener.Acceptor ().accept (incoming);
			if (HAS_PEER_CREDENTIALS)
				Check (IsSameUserPeer (incoming.native_handle ()), "restarted listener accepts the same user");
		}
		Check (!Exists (socketPath), "second stop removed the listener path");
	}

	// Same-user peer detection on a connected AF_UNIX pair.
	if (HAS_PEER_CREDENTIALS)
	{
		int pair[2] = { -1, -1 };
		if (ConnectedPair (pair))
		{
			Check (IsSameUserPeer (pair[0]), "own pair is a same-user peer");
			Check (IsSameUserPeer (pair[1]), "both ends are same-user");
			Check (!IsSameUserPeer (-1), "peer credential lookup fails closed");
			if (geteuid () == 0) Check (CheckCredentialDrop (pair[0]), "reject a root peer after dropping credentials");
			::close (pair[0]);
			::close (pair[1]);
		}
		else
			Check (false, "connected Unix socket pair");
	}

	// The local socket shares the HTTP Host guard with the TCP listener.
	{
		using i2p::client::ControlHostValidation;
		using i2p::client::ValidateControlRequestHost;
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nHost: localhost:7650\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Allowed,
			"local control accepts loopback Host");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nHost: [::1]:7650\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Allowed,
			"local control accepts bracketed IPv6 Host");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Missing,
			"local control accepts missing Host");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nHost: rebind.example\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Rejected,
			"local control rejects DNS rebinding Host");
	}

	// A different UID cannot be simulated without changing credentials.
	if (geteuid () != 0) std::cout << "skip: different-UID peer rejection needs root" << std::endl;

	// `directory` is the mkdtemp buffer, so it already is the C string
	// rmdir() takes; the derived std::string paths need c_str().
	unlink (filePath.c_str ());
	rmdir (directoryPath.c_str ());
	rmdir (directory);

	if (failures)
	{
		std::cerr << failures << " I2PControl socket checks failed" << std::endl;
		return 1;
	}
	std::cout << "I2PControl socket checks passed" << std::endl;
	return 0;
}

#else /* no AF_UNIX local-socket support */

#include <iostream>

int main ()
{
	std::cout << "skip: AF_UNIX control socket checks are POSIX-only" << std::endl;
	return 77;
}

#endif /* BOOST_ASIO_HAS_LOCAL_SOCKETS && !_WIN32 */
