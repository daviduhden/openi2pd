/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep linux sandbox.
 *
 * Runs forked children under the Linux worker profiles to verify
 * Landlock/capability separation: storage cannot use the network,
 * network cannot write persistent files, and log/supervisor policies
 * stay minimal.
 *
 */

#include <atomic>
#include <cassert>
#include <cstdio>
#include <memory>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#ifdef __linux__
#include <dirent.h>
#endif
#include <fcntl.h>
#include <linux/capability.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include "privsep/LinuxSandbox.h"
#include "util.h"

using namespace i2p::privsep;

#if !defined(__linux__)
int main ()
{
	return 77;
}
#else
namespace
{
struct ChildResult
{
	int status = -1;
};

template <typename Body>
ChildResult RunChild (const LinuxSandboxProfile & profile, Body body, std::atomic<int> * sealedPhase = nullptr)
{
	pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		auto applied = ApplyLinuxSandbox (profile);
		if (!applied) _exit (77);
		const int code = body ();
		if (sealedPhase)
		{
			// Clang instruments _exit as a no-return call. ASan's
			// stack cleanup requires a sigaltstack query, which the
			// UDP filter must deny. Exit the forked child directly
			// after the fully instrumented probe has returned.
			if (!code) sealedPhase->store (14, std::memory_order_relaxed);
			::syscall (SYS_exit_group, code);
			_exit (125); // An unexpected syscall return is fatal.
		}
		_exit (code);
	}
	int status = 0;
	assert (waitpid (pid, &status, 0) == pid);
	return ChildResult { status };
}

int ExpectSealedUDP (std::atomic<int> & phase)
{
	phase.store (2, std::memory_order_relaxed);
	const int socketFd = socket (AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (socketFd < 0) return 2;
	sockaddr_in local { };
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
	auto endpoint = reinterpret_cast<sockaddr *> (&local);
	socklen_t length = sizeof (local);
	phase.store (3, std::memory_order_relaxed);
	if (bind (socketFd, endpoint, length) || getsockname (socketFd, endpoint, &length)) return 3;
	phase.store (4, std::memory_order_relaxed);
	stack_t stack { };
	if (::syscall (SYS_sigaltstack, static_cast<const stack_t *> (nullptr), &stack)) return 4;
	if (!SealDatagramWorker ()) return 4;
	phase.store (5, std::memory_order_relaxed);
	if (socket (AF_INET, SOCK_DGRAM, 0) >= 0 || errno != EACCES) return 5;
	phase.store (6, std::memory_order_relaxed);
	if (open ("/dev/null", O_WRONLY) >= 0 || errno != EACCES) return 6;
	phase.store (7, std::memory_order_relaxed);
	if (sendto (socketFd, "test", 4, MSG_DONTWAIT, endpoint, length) != 4) return 7;
	pollfd ready { socketFd, POLLIN, 0 };
	phase.store (8, std::memory_order_relaxed);
	if (poll (&ready, 1, 1000) != 1) return 8;
	char data[4] { };
	phase.store (9, std::memory_order_relaxed);
	if (recvfrom (socketFd, data, sizeof (data), MSG_DONTWAIT, nullptr, nullptr) != 4) return 9;
	phase.store (10, std::memory_order_relaxed);
	if (close (socketFd)) return 10;
	phase.store (11, std::memory_order_relaxed);
	if (std::memcmp (data, "test", 4)) return 11;
	phase.store (12, std::memory_order_relaxed);
	errno = 0;
	if (::syscall (SYS_sigaltstack, static_cast<const stack_t *> (nullptr), &stack) != -1 || errno != EACCES) return 12;
	phase.store (13, std::memory_order_relaxed);
	return 0;
}

int ExpectSealedTCP (std::atomic<int> & phase)
{
	constexpr int flags = SOCK_CLOEXEC | SOCK_NONBLOCK;
	phase.store (2, std::memory_order_relaxed);
	if (!SealStreamWorker ()) return 2;
	phase.store (3, std::memory_order_relaxed);
	if (socket (AF_INET, SOCK_DGRAM | flags, 0) >= 0 || errno != EACCES) return 3;
	if (socket (AF_UNIX, SOCK_STREAM | flags, 0) >= 0 || errno != EACCES) return 4;
	if (socket (AF_INET, SOCK_STREAM, 0) >= 0 || errno != EACCES) return 5;
	if (open ("/dev/null", O_RDONLY) >= 0 || errno != EACCES) return 6;
	phase.store (7, std::memory_order_relaxed);
	const int fd = socket (AF_INET, SOCK_STREAM | flags, 0);
	if (fd < 0) return 7;
	if (bind (fd, nullptr, 0) == 0 || errno != EACCES) return 8;
	if (listen (fd, 1) == 0 || errno != EACCES) return 9;
	if (fcntl (fd, F_GETFD) < 0 || fcntl (fd, F_SETFD, 0) == 0 || errno != EACCES) return 10;
	phase.store (11, std::memory_order_relaxed);
	int pair[2];
	if (socketpair (AF_UNIX, SOCK_DGRAM | flags, 0, pair) == 0 || errno != EACCES) return 11;
	if (socketpair (AF_UNIX, SOCK_STREAM | flags, 0, pair)) return 12;
	if (close (pair[0]) || close (pair[1]) || close (fd)) return 13;
	return 0;
}

int ExpectStorageDeniesNetwork ()
{
	errno = 0;
	const int fd = socket (AF_INET, SOCK_STREAM, 0);
	if (fd >= 0)
	{
		close (fd);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectStorageDeniesExec ()
{
	char * const argv[] = { const_cast<char *> ("/bin/true"), nullptr };
	char * const envp[] = { nullptr };
	errno = 0;
	execve ("/bin/true", argv, envp);
	return (errno == EACCES || errno == EPERM) ? 0 : 2;
}

int ExpectStorageDeniesFork ()
{
	errno = 0;
	const pid_t pid = fork ();
	if (pid == 0) _exit (0);
	if (pid > 0)
	{
		int status = 0;
		waitpid (pid, &status, 0);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectStorageDeniesOutsideRead ()
{
	errno = 0;
	const int fd = open ("/etc/passwd", O_RDONLY | O_CLOEXEC);
	if (fd >= 0)
	{
		close (fd);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectFileLogUsesDescriptors (int primary, int reserve, const std::string & logFile,
	const std::string & nextFile, const std::string & deniedKey, bool checkLocaltime)
{
	const int flags = fcntl (primary, F_GETFL);
	if (flags < 0 || !(flags & O_APPEND)) return 12;
	if (fcntl (primary, F_SETFL, flags & ~O_APPEND) == 0 || errno != EACCES) return 13;
	if (fcntl (primary, F_SETFL, flags) < 0) return 14;
	if (fchmod (primary, 0644) == 0 || errno != EACCES) return 15;
	if (chmod (deniedKey.c_str (), 0644) == 0 || errno != EACCES) return 16;
	if (utimensat (AT_FDCWD, deniedKey.c_str (), nullptr, 0) == 0 || errno != EACCES) return 17;
	// fchmodat2, setxattrat, removexattrat, file_setattr on the two
	// supported native ABIs. Invalid arguments must never reach the VFS.
	for (const int number : { 452, 463, 466, 469 })
		if (::syscall (number, -1L, 0L, 0L, 0L, 0L, 0L) != -1 || errno != EACCES) return 19;
	if (write (primary, "log", 3) != 3 || write (reserve, "next", 4) != 4) return 2;
	for (const auto * path : { &logFile, &nextFile, &deniedKey })
	{
		for (int openFlags : { O_RDONLY, O_WRONLY | O_APPEND })
		{
			const int fd = open (path->c_str (), openFlags | O_CLOEXEC);
			if (fd >= 0)
			{
				close (fd);
				return 3;
			}
			if (errno != EACCES && errno != EPERM) return 4;
		}
	}
	if (socket (AF_UNIX, SOCK_DGRAM, 0) >= 0 || errno != EACCES) return 5;
	if (ExpectStorageDeniesNetwork () != 0) return 6;
	if (ExpectStorageDeniesFork () != 0) return 7;
	if (ftruncate (primary, 0) == 0 || errno != EACCES) return 8;
	if (truncate (deniedKey.c_str (), 0) == 0 || errno != EACCES) return 11;
	if (checkLocaltime)
	{
		const int zone = open ("/etc/localtime", O_RDONLY | O_CLOEXEC);
		if (zone < 0) return 9;
		char zoneByte = 0;
		if (read (zone, &zoneByte, 1) != 1)
		{
			close (zone);
			return 10;
		}
		close (zone);
	}
	return 0;
}

int ExpectLocaltimeOnlyAllowsRead (const std::string & deniedKey, bool checkLocaltime)
{
	if (chmod (deniedKey.c_str (), 0644) == 0 || errno != EACCES) return 7;
	errno = 0;
	const int writeDenied = open (deniedKey.c_str (), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	if (writeDenied >= 0)
	{
		close (writeDenied);
		return 2;
	}
	if (errno != EACCES && errno != EPERM) return 3;
	errno = 0;
	const int readDenied = open (deniedKey.c_str (), O_RDONLY | O_CLOEXEC);
	if (readDenied >= 0)
	{
		close (readDenied);
		return 4;
	}
	if (errno != EACCES && errno != EPERM) return 5;
	if (checkLocaltime)
	{
		const int zone = open ("/etc/localtime", O_RDONLY | O_CLOEXEC);
		if (zone < 0) return 6;
		close (zone);
	}
	return 0;
}

int ExpectReadableFileAllowsOnlyListed (const std::string & readable, const std::string & denied)
{
	const int fd = open (readable.c_str (), O_RDONLY | O_CLOEXEC);
	if (fd < 0) return 2;
	char byte = 0;
	if (read (fd, &byte, 1) != 1)
	{
		close (fd);
		return 3;
	}
	close (fd);
	errno = 0;
	const int rejected = open (denied.c_str (), O_RDONLY | O_CLOEXEC);
	if (rejected >= 0)
	{
		close (rejected);
		return 4;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 5;
}

int ExpectReadableDirectoryAllowsListed (const std::string & directory, const std::string & entryName,
	const std::string & inside, const std::string & denied)
{
	DIR * handle = opendir (directory.c_str ());
	if (!handle) return 2;
	bool listed = false;
	while (struct dirent * entry = readdir (handle))
	{
		if (entryName == entry->d_name) listed = true;
	}
	closedir (handle);
	if (!listed) return 3;
	const int fd = open (inside.c_str (), O_RDONLY | O_CLOEXEC);
	if (fd < 0) return 4;
	char byte = 0;
	if (read (fd, &byte, 1) != 1)
	{
		close (fd);
		return 5;
	}
	close (fd);
	errno = 0;
	const int rejected = open (denied.c_str (), O_RDONLY | O_CLOEXEC);
	if (rejected >= 0)
	{
		close (rejected);
		return 6;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 7;
}

bool ApplySandboxFails (const LinuxSandboxProfile & profile)
{
	pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		auto applied = ApplyLinuxSandbox (profile);
		_exit (applied ? 0 : 1);
	}
	int status = 0;
	assert (waitpid (pid, &status, 0) == pid);
	return WIFEXITED (status) && WEXITSTATUS (status) == 1;
}

int ExpectWorkerPrivileges ()
{
	auto verified = VerifyWorkerPrivileges ();
	return verified ? 0 : 2;
}

int ExpectStorageAllowsWritablePath (const std::string & file)
{
	const int fd = open (file.c_str (), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0) return 2;
	if (write (fd, "x", 1) != 1)
	{
		close (fd);
		return 3;
	}
	// The torrent worker uses the pinned descriptor. Deny path-based
	// truncation even inside a writable Landlock tree.
	if (truncate (file.c_str (), 0) == 0 || errno != EACCES || ftruncate (fd, 0) != 0)
	{
		close (fd);
		return 4;
	}
	if (fchmod (fd, 0644) == 0 || errno != EACCES)
	{
		close (fd);
		return 5;
	}
	close (fd);
	return 0;
}

int ExpectStorageDeniesOutsideWrite (const std::string & file)
{
	errno = 0;
	const int fd = open (file.c_str (), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0)
	{
		close (fd);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectNetworkDeniesWrite (const std::string & file)
{
	errno = 0;
	const int fd = open (file.c_str (), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0)
	{
		close (fd);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectNoEffectiveCapabilities ()
{
	struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[2] { };
	if (syscall (SYS_capget, &header, data) != 0) return 2;
	if (data[0].effective != 0 || data[0].permitted != 0 || data[1].effective != 0 || data[1].permitted != 0) return 3;
	return 0;
}

int ExpectNetworkCanCreateSocket ()
{
	const int fd = socket (AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return 2;
	close (fd);
	return 0;
}

int ExpectStorageDeniesProcessMemory ()
{
#if defined(SYS_process_vm_readv)
	struct iovec local { };
	struct iovec remote { };
	errno = 0;
	const long result = syscall (SYS_process_vm_readv, getppid (), &local, 1, &remote, 1, 0);
	if (result >= 0) return 2;
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
#else
	return 0;
#endif
}

int ExpectStorageDeniesPidfdOpen ()
{
#if defined(SYS_pidfd_open)
	errno = 0;
	const long result = syscall (SYS_pidfd_open, getpid (), 0);
	if (result >= 0)
	{
		close (static_cast<int> (result));
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
#else
	return 0;
#endif
}

int ExpectStorageDeniesSocketpair ()
{
	errno = 0;
	int fds[2] = { -1, -1 };
	if (socketpair (AF_UNIX, SOCK_SEQPACKET, 0, fds) == 0)
	{
		close (fds[0]);
		close (fds[1]);
		return 2;
	}
	return (errno == EACCES || errno == EPERM) ? 0 : 3;
}

int ExpectLogDeniesInetAllowsUnix ()
{
	errno = 0;
	const int inet = socket (AF_INET, SOCK_STREAM, 0);
	if (inet >= 0)
	{
		close (inet);
		return 2;
	}
	if (errno != EACCES && errno != EPERM) return 3;
	if (socket (AF_INET6, SOCK_DGRAM, 0) >= 0 || errno != EACCES) return 5;
	if (socket (AF_NETLINK, SOCK_DGRAM, 0) >= 0 || errno != EACCES) return 6;
	int fds[2] { };
	if (socketpair (AF_INET, SOCK_STREAM, 0, fds) == 0 || errno != EACCES) return 7;
	const int unixSocket = socket (AF_UNIX, SOCK_DGRAM, 0);
	if (unixSocket < 0) return 4;
	close (unixSocket);
	return 0;
}

int ExpectSupervisorAllowsUnixSocketpair ()
{
	int fds[2] = { -1, -1 };
	if (socketpair (AF_UNIX, SOCK_SEQPACKET, 0, fds) != 0) return 2;
	close (fds[0]);
	close (fds[1]);
	return 0;
}

int ExpectLogSupervisorBootstrap ()
{
	// Only log processes descend from this supervisor. Verify a replacement
	// can still start and inherits the same local-only socket boundary.
	if (ExpectNoEffectiveCapabilities () != 0) return 2;
	if (ExpectSupervisorAllowsUnixSocketpair () != 0) return 3;
	if (ExpectLogDeniesInetAllowsUnix () != 0) return 4;
	const pid_t child = fork ();
	if (child < 0) return 6;
	if (child == 0) _exit (ExpectLogDeniesInetAllowsUnix ());
	int status = 0;
	if (waitpid (child, &status, 0) != child || !WIFEXITED (status) || WEXITSTATUS (status) != 0) return 7;
	// The child opens the configured sink before installing Landlock.
	char path[] = "/tmp/openi2pd-supervisor-bootstrap-XXXXXX";
	const int fd = mkstemp (path);
	if (fd < 0) return 5;
	close (fd);
	unlink (path);
	return 0;
}

ChildResult RunSupervisorBootstrapChild ()
{
	pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		auto applied = ApplyLinuxSupervisorSandbox ();
		if (!applied) _exit (77);
		_exit (ExpectLogSupervisorBootstrap ());
	}
	int status = 0;
	assert (waitpid (pid, &status, 0) == pid);
	return ChildResult { status };
}

void RequireExitZero (ChildResult result, const char * name, int phase = 0)
{
	// Once the parent has selected a supported policy, treat a failed
	// child installation as a regression.
	if (!WIFEXITED (result.status) || WEXITSTATUS (result.status) != 0)
		std::fprintf (stderr, "sandbox probe %s phase=%d signal=%d exit=%d status=%d\n", name, phase,
			WIFSIGNALED (result.status) ? WTERMSIG (result.status) : 0,
			WIFEXITED (result.status) ? WEXITSTATUS (result.status) : -1, result.status);
	assert (WIFEXITED (result.status));
	assert (WEXITSTATUS (result.status) == 0);
}
}

int main ()
{
	auto storage = GetLinuxSandboxProfile (WorkerClass::Storage);
	assert (!storage.allowNetwork);
	assert (storage.allowPersistentWrites);
	assert (storage.denySocketCreation);
	assert (storage.restrictFilesystemReads);

	auto network = GetLinuxSandboxProfile (WorkerClass::Network);
	assert (network.allowNetwork);
	assert (!network.allowPersistentWrites);
	assert (!network.denySocketCreation);

	auto log = GetLinuxSandboxProfile (WorkerClass::Log);
	assert (!log.allowNetwork);
	assert (!log.allowPersistentWrites);
	assert (log.restrictFilesystemReads);
	assert (log.denyInetSockets);
	assert (!log.denySocketCreation);
	assert (log.writablePaths.empty ());
	assert (log.readablePaths.empty ());
	const auto fileLog = GetLinuxSandboxProfile (WorkerClass::FileLog);
	assert (!fileLog.allowNetwork && !fileLog.allowPersistentWrites);
	assert (fileLog.denySocketCreation && !fileLog.denyInetSockets);
	assert (fileLog.restrictFilesystemReads && fileLog.writablePaths.empty () && fileLog.readablePaths.empty ());

	auto admin = GetLinuxSandboxProfile (WorkerClass::Admin);
	assert (!admin.allowNetwork && !admin.allowPersistentWrites);
	assert (admin.restrictFilesystemReads);
	assert (admin.denySocketCreation && !admin.denyInetSockets);
	auto supervisor = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	assert (!supervisor.allowNetwork);
	assert (!supervisor.allowPersistentWrites);
	assert (supervisor.denyInetSockets);
	assert (!supervisor.denySocketCreation);

	// The policy constructor must reject a contradictory profile.
	LinuxSandboxProfile contradictory;
	contradictory.allowNetwork = true;
	contradictory.allowPersistentWrites = true;
	auto rejected = ApplyLinuxSandbox (contradictory);
	assert (!rejected.has_value ());
	auto assertRejected = [] (const LinuxSandboxProfile & profile)
	{
		assert (!ApplyLinuxIpcLockdown (profile));
		assert (!ApplyLinuxSandbox (profile));
	};
	assertRejected (GetLinuxSandboxProfile (static_cast<WorkerClass> (255)));
	auto unsafeStorage = storage;
	unsafeStorage.denySocketCreation = false;
	assertRejected (unsafeStorage);
	unsafeStorage.denyInetSockets = true;
	assertRejected (unsafeStorage);
	unsafeStorage = storage;
	unsafeStorage.restrictFilesystemReads = false;
	assertRejected (unsafeStorage);
	auto unsafeLog = log;
	unsafeLog.writablePaths = { "/tmp" };
	assertRejected (unsafeLog);
	unsafeLog = log;
	unsafeLog.requireNetworkNamespace = true;
	assertRejected (unsafeLog);

	const auto support = ProbeLinuxIsolation ();
	if (!support.seccompFilter) return 77;
	// The log supervisor installs seccomp independently of Landlock.
	RequireExitZero (RunSupervisorBootstrapChild (), "supervisor bootstrap");

	if (!support.filesystem)
	{
		// The static policy assertions above ran, but the negative Landlock
		// enforcement body cannot. Report SKIP so CI does not mistake this
		// for a completed sandbox test.
		return 77;
	}

	char directory[] = "/tmp/openi2pd-linux-sandbox-XXXXXX";
	char * created = mkdtemp (directory);
	assert (created);
	const std::string writable = std::string (created) + "/inside";
	// Keep the denied path outside the delegated directory; a sibling
	// under
	// `created` would correctly be writable and would make the negative
	// test
	// meaningless.
	const std::string outside = std::string (created) + "-outside";

	// The verifier reuses this policy with no delegated path.
	const auto verifier = GetLinuxSandboxProfile (WorkerClass::Crypto);
	assert (verifier.writablePaths.empty () && verifier.restrictFilesystemReads);
	RequireExitZero (RunChild (verifier, &ExpectStorageDeniesNetwork), "verifier network");
	RequireExitZero (RunChild (verifier, &ExpectStorageDeniesOutsideRead), "verifier read");
	RequireExitZero (RunChild (verifier, [&] { return ExpectStorageDeniesOutsideWrite (outside); }), "verifier write");

	LinuxSandboxProfile storageProfile = storage;
	storageProfile.writablePaths = { created };
	// The two checks are separate child processes because a successful
	// Landlock restriction cannot be undone in the same process.
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesNetwork), "storage network");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesSocketpair), "storage socketpair");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesProcessMemory), "storage process memory");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesPidfdOpen), "storage pidfd open");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesExec), "storage exec");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesFork), "storage fork");
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesOutsideRead), "storage outside read");
	RequireExitZero (RunChild (storageProfile, &ExpectWorkerPrivileges), "storage privileges");
	RequireExitZero (RunChild (storageProfile, &ExpectNoEffectiveCapabilities), "storage capabilities");
	RequireExitZero (RunChild (storageProfile, [] () { return 0; }), "storage start");
	RequireExitZero (RunChild (storageProfile, [&]
		{
			if (symlink ("inside", writable.c_str ()) == 0 || errno != EACCES) return 2;
			if (mkfifo (writable.c_str (), 0600) == 0 || errno != EACCES) return 3;
			return 0;
		}), "storage denies special entries");

	// A socket created before the sandbox must not be usable to connect
	// either:
	// seccomp denies the connection lifecycle, not only socket creation.
	{
		pid_t connectPid = fork ();
		assert (connectPid >= 0);
		if (connectPid == 0)
		{
			int fds[2] = { -1, -1 };
			if (socketpair (AF_UNIX, SOCK_STREAM, 0, fds) != 0) _exit (2);
			auto applied = ApplyLinuxSandbox (storageProfile);
			if (!applied) _exit (77);
			struct sockaddr_un address { };
			address.sun_family = AF_UNIX;
			i2p::util::CopyString (address.sun_path, sizeof (address.sun_path), "/tmp/openi2pd-denied-connect");
			const int code = connect (fds[0], reinterpret_cast<struct sockaddr *> (&address), sizeof (address));
			_exit (code < 0 && (errno == EACCES || errno == EPERM) ? 0 : 3);
		}
		int connectStatus = 0;
		assert (waitpid (connectPid, &connectStatus, 0) == connectPid);
		RequireExitZero (ChildResult { connectStatus }, "storage inherited connect");
	}

	LinuxSandboxProfile logProfile = log;
	RequireExitZero (RunChild (logProfile, &ExpectLogDeniesInetAllowsUnix), "log inet/unix");
	RequireExitZero (RunChild (logProfile, &ExpectStorageDeniesFork), "syslog fork");
	RequireExitZero (RunChild (logProfile, &ExpectStorageDeniesExec), "syslog exec");

	{
		const std::string logFile = std::string (created) + "/isolated-log.txt";
		const std::string nextFile = logFile + ".next";
		const std::string deniedKey = std::string (created) + "/router.keys";
		constexpr int logFlags = O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC;
		const int logFd = open (logFile.c_str (), logFlags, 0600);
		const int nextFd = open (nextFile.c_str (), logFlags, 0600);
		assert (logFd >= 0 && nextFd >= 0);
		const int keyFd = open (deniedKey.c_str (), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		assert (keyFd >= 0);
		assert (write (keyFd, "secret", 6) == 6);
		close (keyFd);

		struct stat localtimeStatus { };
		const bool hasLocaltime = stat ("/etc/localtime", &localtimeStatus) == 0;
		LinuxSandboxProfile logWorkerProfile = fileLog;
		if (hasLocaltime) logWorkerProfile.readablePaths.push_back ("/etc/localtime");
		// Match RunLogWorker's two phases. Reusing the bootstrap filter
		// without stacking the stricter file profile would leave AF_UNIX.
		const pid_t logger = fork ();
		assert (logger >= 0);
		if (!logger)
		{
			if (!ApplyLinuxIpcLockdown (log) || ExpectLogDeniesInetAllowsUnix ()) _exit (11);
			if (fchmod (logFd, 0600) != 0 || fchmod (nextFd, 0600) != 0) _exit (18);
			if (!ApplyLinuxSandbox (logWorkerProfile)) _exit (12);
			if (!ApplyLinuxIpcLockdown (log)) _exit (13);
			_exit (ExpectFileLogUsesDescriptors (logFd, nextFd, logFile, nextFile, deniedKey, hasLocaltime));
		}
		int loggerStatus = 0;
		assert (waitpid (logger, &loggerStatus, 0) == logger);
		RequireExitZero (ChildResult { loggerStatus }, "file log descriptors");
		struct stat state { };
		assert (fstat (logFd, &state) == 0 && state.st_size == 3 && (state.st_mode & 0777) == 0600);
		assert (fstat (nextFd, &state) == 0 && state.st_size == 4 && (state.st_mode & 0777) == 0600);
		assert (stat (deniedKey.c_str (), &state) == 0 && state.st_size == 6 && (state.st_mode & 0077) == 0);
		close (logFd);
		close (nextFd);
		assert (unlink (nextFile.c_str ()) == 0);

		LinuxSandboxProfile localtimeProfile = log;
		if (hasLocaltime) localtimeProfile.readablePaths = { "/etc/localtime" };
		const pid_t syslogger = fork ();
		assert (syslogger >= 0);
		if (!syslogger)
		{
			if (!ApplyLinuxIpcLockdown (log)) _exit (8);
			if (!ApplyLinuxSandbox (localtimeProfile)) _exit (9);
			if (ExpectLogDeniesInetAllowsUnix ()) _exit (10);
			_exit (ExpectLocaltimeOnlyAllowsRead (deniedKey, hasLocaltime));
		}
		int syslogStatus = 0;
		assert (waitpid (syslogger, &syslogStatus, 0) == syslogger);
		RequireExitZero (ChildResult { syslogStatus }, "syslog localtime only");

		LinuxSandboxProfile readableFileProfile = log;
		readableFileProfile.readablePaths = { logFile };
		RequireExitZero (
			RunChild (readableFileProfile, [&] { return ExpectReadableFileAllowsOnlyListed (logFile, deniedKey); }),
			"readable file allowlist");

		const std::string readableDirectory = std::string (created) + "/readable-dir";
		assert (mkdir (readableDirectory.c_str (), 0700) == 0);
		const std::string inside = readableDirectory + "/inside.txt";
		const int insideFd = open (inside.c_str (), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		assert (insideFd >= 0);
		assert (write (insideFd, "inside", 6) == 6);
		close (insideFd);
		LinuxSandboxProfile readableDirProfile = log;
		readableDirProfile.readablePaths = { readableDirectory };
		RequireExitZero (
			RunChild (readableDirProfile, [&]
				{ return ExpectReadableDirectoryAllowsListed (readableDirectory, "inside.txt", inside, deniedKey); }),
			"readable directory allowlist");

		LinuxSandboxProfile missingReadProfile = log;
		missingReadProfile.readablePaths = { std::string (created) + "/missing-read-path" };
		assert (ApplySandboxFails (missingReadProfile));

		LinuxSandboxProfile contradictoryReads = log;
		contradictoryReads.restrictFilesystemReads = false;
		contradictoryReads.readablePaths = { logFile };
		assert (ApplySandboxFails (contradictoryReads));

		unlink (inside.c_str ());
		assert (rmdir (readableDirectory.c_str ()) == 0);
		unlink (deniedKey.c_str ());
		unlink (logFile.c_str ());
	}

	LinuxSandboxProfile supervisorProfile = supervisor;
	supervisorProfile.requireLandlock = false;
	RequireExitZero (RunChild (supervisorProfile, &ExpectSupervisorAllowsUnixSocketpair), "supervisor socketpair");

	// A writable directory is allowed for storage; write into it in a
	// child.
	LinuxSandboxProfile storageWrite = storage;
	storageWrite.writablePaths = { created };
	pid_t writePid = fork ();
	assert (writePid >= 0);
	if (writePid == 0)
	{
		auto applied = ApplyLinuxSandbox (storageWrite);
		if (!applied) _exit (77);
		_exit (ExpectStorageAllowsWritablePath (writable));
	}
	int writeStatus = 0;
	assert (waitpid (writePid, &writeStatus, 0) == writePid);
	RequireExitZero (ChildResult { writeStatus }, "storage write");
	unlink (writable.c_str ());

	pid_t outsidePid = fork ();
	assert (outsidePid >= 0);
	if (outsidePid == 0)
	{
		auto applied = ApplyLinuxSandbox (storageProfile);
		if (!applied) _exit (77);
		_exit (ExpectStorageDeniesOutsideWrite (outside));
	}
	int outsideStatus = 0;
	assert (waitpid (outsidePid, &outsideStatus, 0) == outsidePid);
	RequireExitZero (ChildResult { outsideStatus }, "storage outside write");
	unlink (outside.c_str ());

	LinuxSandboxProfile networkProfile = network;
	pid_t networkWritePid = fork ();
	assert (networkWritePid >= 0);
	if (networkWritePid == 0)
	{
		auto applied = ApplyLinuxSandbox (networkProfile);
		if (!applied) _exit (77);
		_exit (ExpectNetworkDeniesWrite (outside));
	}
	int networkWriteStatus = 0;
	assert (waitpid (networkWritePid, &networkWriteStatus, 0) == networkWritePid);
	RequireExitZero (ChildResult { networkWriteStatus }, "network write");
	unlink (outside.c_str ());

	RequireExitZero (RunChild (networkProfile, &ExpectNetworkCanCreateSocket), "network socket");
	// The seal denies writes to stderr. Share a numeric phase with
	// the parent before fork and sample it only after waitpid.
	using Phase = std::atomic<int>;
	static_assert (Phase::is_always_lock_free);
	void * memory = mmap (nullptr, sizeof (Phase), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	assert (memory != MAP_FAILED);
	auto * phase = std::construct_at (static_cast<Phase *> (memory), 1);
	const auto result = RunChild (networkProfile, [phase] { return ExpectSealedUDP (*phase); }, phase);
	const int last = phase->load (std::memory_order_relaxed);
	phase->store (1, std::memory_order_relaxed);
	const auto streams = RunChild (networkProfile, [phase] { return ExpectSealedTCP (*phase); }, phase);
	const auto streamPhase = phase->load (std::memory_order_relaxed);
	std::destroy_at (phase);
	assert (munmap (memory, sizeof (Phase)) == 0);
	RequireExitZero (result, "sealed UDP worker", last);
	assert (last == 14);
	RequireExitZero (streams, "sealed TCP worker", streamPhase);
	assert (streamPhase == 14);
	rmdir (created);
	return 0;
}
#endif
