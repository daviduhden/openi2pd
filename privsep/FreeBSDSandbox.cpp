/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Capsicum confinement for inherited storage workers.
 */
#include "FreeBSDSandbox.h"

#if defined(__FreeBSD__)
#include "Worker.h"
#include <cerrno>
#include <fcntl.h>
#include <sys/capsicum.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace i2p::privsep
{
namespace
{
	bool InCapabilityMode () noexcept
	{
		unsigned int mode = 0;
		return ::cap_getmode (&mode) == 0 && mode != 0;
	}

	bool Matches (int fd, const cap_rights_t & allowed) noexcept
	{
		cap_rights_t actual { };
		uint32_t commands = 0;
		return cap_rights_get (fd, &actual) == 0 && cap_rights_contains (&allowed, &actual)
			&& cap_rights_contains (&actual, &allowed) && ::cap_fcntls_get (fd, &commands) == 0 && commands == 0
			&& ::cap_ioctls_get (fd, nullptr, 0) == 0;
	}

	bool Restrict (int fd, const cap_rights_t & allowed) noexcept
	{
		// No command in either optional list is needed. FreeBSD permits
		// F_SETFD for fdopendir independently of CAP_FCNTL.
		return ::cap_fcntls_limit (fd, 0) == 0 && ::cap_ioctls_limit (fd, nullptr, 0) == 0
			&& ::cap_rights_limit (fd, &allowed) == 0 && Matches (fd, allowed);
	}

	bool StorageRights (WorkerRole role, cap_rights_t & ipc, cap_rights_t & directory) noexcept
	{
		if (role != WorkerRole::RouterStorageInherited && role != WorkerRole::DataStorageInherited) return false;
		// The channel is already connected. poll, recvmsg and sendmsg
		// operate on that connection. Sender credentials travel per record.
		cap_rights_init (&ipc, CAP_EVENT, CAP_RECV, CAP_SEND);
		// FREEBSD_STORAGE_STAGE_FLAGS keeps staging sequential. No
		// directory or leaf receives seek or truncation authority.
		// CAP_FSTATAT includes CAP_LOOKUP and CAP_FSTAT.
		cap_rights_init (&directory, CAP_READ, CAP_FSTATAT, CAP_CREATE, CAP_WRITE, CAP_FSYNC,
			CAP_RENAMEAT_SOURCE, CAP_RENAMEAT_TARGET, CAP_UNLINKAT);
		// Artifact shards are created on demand. New identities use
		// linkat to exclude replacement of an existing destination.
		if (role == WorkerRole::DataStorageInherited)
			cap_rights_set (&directory, CAP_MKDIRAT, CAP_LINKAT_SOURCE, CAP_LINKAT_TARGET);
		return true;
	}
}

bool EnterFreeBSDStorageSandbox (WorkerRole role, int channel, int root) noexcept
{
	cap_rights_t ipc { }, directory { };
	if (channel != 3 || root != 4 || !StorageRights (role, ipc, directory)) return false;
	// A path-only directory can pass fstat but cannot flush a publication.
	const int flags = ::fcntl (root, F_GETFL);
	if (flags < 0 || (flags & (O_ACCMODE | O_PATH | O_EXEC)) != O_RDONLY) return false;
	struct stat status { };
	int type = 0;
	socklen_t length = sizeof (type);
	int persistent = 0;
	socklen_t optionSize = sizeof (persistent);
	sockaddr_storage address { };
	socklen_t size = sizeof (address);
	if (::geteuid () == 0 || ::getegid () == 0 || ::fstat (root, &status) != 0 || !S_ISDIR (status.st_mode)
		|| status.st_uid != ::geteuid () || (status.st_mode & 0022)
		|| ::getsockopt (channel, SOL_SOCKET, SO_TYPE, &type, &length) != 0 || length != sizeof (type)
		|| type != SOCK_SEQPACKET || ::getpeername (channel, reinterpret_cast<sockaddr *> (&address), &size) != 0
		|| address.ss_family != AF_UNIX
		|| ::getsockopt (channel, SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &persistent, &optionSize)
		|| optionSize != sizeof (persistent) || persistent != 1)
		return false;

	// Eliminate aliases, including any inherited directory outside the
	// delegated tree. The one-shot identity record has already been read.
	::closefrom (5);
	for (int fd = 0; fd < 3; ++fd)
		if (::close (fd) != 0 && errno != EBADF) return false;
	return Restrict (channel, ipc) && Restrict (root, directory) && ::cap_enter () == 0 && InCapabilityMode ();
}

bool VerifyFreeBSDStorageSandbox (WorkerRole role, int channel, int root) noexcept
{
	cap_rights_t ipc { }, directory { };
	return channel == 3 && root == 4 && StorageRights (role, ipc, directory) && InCapabilityMode ()
		&& Matches (channel, ipc) && Matches (root, directory);
}

bool LimitFreeBSDStorageAccess (int fd, FreeBSDStorageAccess access) noexcept
{
	if (fd < 0 || fd == 3 || fd == 4 || !InCapabilityMode ()) return false;
	cap_rights_t rights { };
	switch (access)
	{
	case FreeBSDStorageAccess::ReadFile: cap_rights_init (&rights, CAP_READ, CAP_FSTAT); break;
	case FreeBSDStorageAccess::StageFile: cap_rights_init (&rights, CAP_WRITE, CAP_FSYNC, CAP_FSTAT); break;
	case FreeBSDStorageAccess::ReadDirectory: cap_rights_init (&rights, CAP_READ, CAP_FSTATAT); break;
	case FreeBSDStorageAccess::ReplaceInDirectory:
		cap_rights_init (&rights, CAP_FSTATAT, CAP_CREATE, CAP_WRITE, CAP_FSYNC, CAP_UNLINKAT,
			CAP_RENAMEAT_SOURCE, CAP_RENAMEAT_TARGET);
		break;
	case FreeBSDStorageAccess::PublishInDirectory:
		cap_rights_init (&rights, CAP_FSTATAT, CAP_CREATE, CAP_WRITE, CAP_FSYNC, CAP_UNLINKAT,
			CAP_LINKAT_SOURCE, CAP_LINKAT_TARGET);
		break;
	case FreeBSDStorageAccess::RemoveInDirectory:
		cap_rights_init (&rights, CAP_FSTATAT, CAP_UNLINKAT, CAP_FSYNC);
		break;
	default: return false;
	}
	return Restrict (fd, rights);
}
}
#endif
