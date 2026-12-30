/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ownership checks for pathname Unix stream sockets.
 */

#pragma once

#ifndef _WIN32

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace i2p::ipc
{
struct SocketIdentity
{
	dev_t device { };
	ino_t inode { };
	bool valid = false;
	bool privateMode = false;

	// Permissions can change on the same socket during setup.
	bool SameSocket (const SocketIdentity & other) const noexcept
	{
		return valid && other.valid && device == other.device && inode == other.inode;
	}
};

inline SocketIdentity IdentifySocketPath (const std::string & path)
{
	struct stat status { };
	if (path.empty () || path.find ('\0') != path.npos || lstat (path.c_str (), &status) != 0
		|| !S_ISSOCK (status.st_mode) || status.st_uid != geteuid () || status.st_nlink != 1)
		return { };
	return { status.st_dev, status.st_ino, true, (status.st_mode & 07777) == (S_IRUSR | S_IWUSR) };
}

inline bool MatchesSocketPath (const std::string & path, const SocketIdentity & expected)
{
	return expected.SameSocket (IdentifySocketPath (path));
}

/// The parent directory must be protected against untrusted renames.
/// POSIX does not provide an atomic compare-and-unlink by inode.
inline bool RemoveSocketPath (const std::string & path, const SocketIdentity & expected)
{
	return MatchesSocketPath (path, expected) && unlink (path.c_str ()) == 0;
}

/// Probe with a datagram first. A live stream returns EPROTOTYPE
/// without queuing a spurious client. A stream connect alone can
/// return ECONNREFUSED before listen() or on a full BSD accept queue.
/// Require refusal from both probes and recheck the owned inode
/// before removing a stale socket in the trusted parent directory.
inline bool PrepareSocketPath (const std::string & path, std::string & error)
{
	sockaddr_un address { };
	if (path.empty () || path.find ('\0') != path.npos || path.size () >= sizeof (address.sun_path))
	{
		error = "invalid local socket path";
		return false;
	}
	struct stat status { };
	if (lstat (path.c_str (), &status) != 0)
	{
		if (errno == ENOENT) return true;
		error = "cannot inspect local socket";
		return false;
	}
	const auto identity = IdentifySocketPath (path);
	if (!identity.valid || identity.device != status.st_dev || identity.inode != status.st_ino)
	{
		error = "not a unique socket owned by this user";
		return false;
	}

	address.sun_family = AF_UNIX;
	std::memcpy (address.sun_path, path.c_str (), path.size () + 1);
	const auto refused = [&address] (int type)
	{
#ifdef SOCK_CLOEXEC
		type |= SOCK_CLOEXEC;
#endif
		const int fd = socket (AF_UNIX, type, 0);
		if (fd < 0) return false;
		const int flags = fcntl (fd, F_GETFL);
		const bool result = flags >= 0 && fcntl (fd, F_SETFD, FD_CLOEXEC) == 0
			&& fcntl (fd, F_SETFL, flags | O_NONBLOCK) == 0
			&& connect (fd, reinterpret_cast<const sockaddr *> (&address), sizeof (address)) < 0
			&& errno == ECONNREFUSED;
		close (fd);
		return result;
	};
	if (!refused (SOCK_DGRAM) || !refused (SOCK_STREAM) || !RemoveSocketPath (path, identity))
	{
		error = "local socket is active or cannot be safely replaced";
		return false;
	}
	return true;
}

inline bool RestrictSocketPath (const std::string & path, const SocketIdentity & identity, std::string & error)
{
	if (MatchesSocketPath (path, identity) && chmod (path.c_str (), S_IRUSR | S_IWUSR) == 0)
	{
		const auto restricted = IdentifySocketPath (path);
		if (identity.SameSocket (restricted) && restricted.privateMode) return true;
	}
	error = "cannot restrict local socket permissions";
	return false;
}
}

#endif
