/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: connection credentials for local Unix IPC.
 */

#pragma once

#ifndef _WIN32

#include <optional>
#include <sys/types.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__NetBSD__)
#include <sys/un.h>
#endif

namespace i2p::ipc
{
struct UnixPeer
{
	uid_t uid;
	gid_t gid;
	pid_t pid;
};

#if (defined(__linux__) && defined(SO_PEERCRED)) || defined(__OpenBSD__) || defined(__FreeBSD__) \
	|| defined(__APPLE__) || (defined(__NetBSD__) && defined(LOCAL_PEEREID) && defined(SOL_LOCAL))
inline constexpr bool HasUnixPeerCredentials = true;
#else
inline constexpr bool HasUnixPeerCredentials = false;
#endif

/// Read a peer snapshot from a borrowed Unix socket. A listener or
/// missing association has no peer. A descriptor passed to a new
/// process retains the original association. Workers that drop
/// privileges must still check sender credentials per message.
inline std::optional<UnixPeer> UnixPeerCredentials (int fd) noexcept
{
	if (fd < 0) return { };
#if defined(__linux__) && defined(SO_PEERCRED)
	struct ucred peer { };
	socklen_t length = sizeof (peer);
	// Linux returns a full ucred with absent IDs on a fresh socket.
	// A listener caches its own credentials for future clients.
	if (getsockopt (fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 || length != sizeof (peer)
		|| peer.uid == static_cast<uid_t> (-1) || peer.gid == static_cast<gid_t> (-1))
		return { };
	int accepting = 0;
	length = sizeof (accepting);
	if (getsockopt (fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &length) != 0 || length != sizeof (accepting)
		|| accepting)
		return { };
	return UnixPeer { peer.uid, peer.gid, peer.pid };
#elif defined(__NetBSD__) && defined(LOCAL_PEEREID) && defined(SOL_LOCAL)
	struct unpcbid peer { };
	socklen_t length = sizeof (peer);
	if (getsockopt (fd, SOL_LOCAL, LOCAL_PEEREID, &peer, &length) != 0 || length != sizeof (peer))
		return { };
	return UnixPeer { peer.unp_euid, peer.unp_egid, peer.unp_pid };
#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__APPLE__)
	UnixPeer peer { };
	if (getpeereid (fd, &peer.uid, &peer.gid) != 0) return { };
	return peer;
#else
	return { };
#endif
}

/// Authenticate both directions. The pathname and its mode alone
/// cannot identify a listening process across directory replacement.
inline bool SameUnixUser (int fd) noexcept
{
	const auto peer = UnixPeerCredentials (fd);
	return peer && peer->uid == geteuid ();
}
}

#endif
