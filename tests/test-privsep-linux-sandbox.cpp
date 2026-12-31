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
#include <chrono>
#include <cstddef>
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
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include "privsep/Channel.h"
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
ChildResult RunRawChild (Body body)
{
	pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0) _exit (body ());
	int status = 0;
	assert (waitpid (pid, &status, 0) == pid);
	return ChildResult { status };
}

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
	// If the sandbox regresses and execve succeeds, /bin/false exits 1 so
	// the denial test cannot accidentally observe a successful exit 0.
	char * const argv[] = { const_cast<char *> ("/bin/false"), nullptr };
	char * const envp[] = { nullptr };
	errno = 0;
	execve ("/bin/false", argv, envp);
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

int ExpectMissingNoNewPrivsRejected ()
{
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1)
	{
		// The test runner already carries no_new_privs; the kernel cannot
		// clear it, so report an explicit skip to main().
		return 77;
	}
	auto verified = VerifyWorkerPrivileges ();
	if (verified) return 2;
	return verified.error ().find ("PR_SET_NO_NEW_PRIVS") != std::string::npos ? 0 : 3;
}

int ExpectCgroupEnvironmentContract ()
{
	for (const auto * name : { "OPENI2PD_PRIVSEP_CGROUP", "OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX",
			 "OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX" })
		(void)::unsetenv (name);
	if (!ApplyLinuxConfiguredCgroupV2Limits ()) return 2;

	// A limit without a delegated path is a configuration error, not a
	// silently ignored request.
	(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX", "1024", 1);
	if (ApplyLinuxConfiguredCgroupV2Limits ()) return 3;
	(void)::unsetenv ("OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX");

	// Path shape, traversal, present-empty values and all-slash aliases
	// fail before any open, and diagnostics never echo the configured
	// value. Only all three variables completely unset disables wiring.
	for (const auto * path : { "", "relative", "/", "//", "/tmp/../tmp", "/tmp/./cgroup" })
	{
		(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP", path, 1);
		auto rejected = ApplyLinuxConfiguredCgroupV2Limits ();
		if (rejected || (*path && rejected.error ().find (path) != std::string::npos)) return 4;
	}
	(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP", "/tmp", 1);
	for (const auto * value : { "", "not-a-number", "-1", "0", "18446744073709551616" })
	{
		(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX", value, 1);
		auto rejected = ApplyLinuxConfiguredCgroupV2Limits ();
		if (rejected || (*value && rejected.error ().find (value) != std::string::npos)) return 5;
	}
	(void)::unsetenv ("OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX");
	for (const auto * value : { "", "not-a-number", "-1", "0", "4294967296" })
	{
		(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX", value, 1);
		auto rejected = ApplyLinuxConfiguredCgroupV2Limits ();
		if (rejected || (*value && rejected.error ().find (value) != std::string::npos)) return 6;
	}
	(void)::setenv ("OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX", "16", 1);
	// Parsing succeeds here, but /tmp is not a cgroup2 mount, so the
	// delegated open/write step must still fail closed before any write.
	if (ApplyLinuxConfiguredCgroupV2Limits ()) return 7;
	return 0;
}

int ExpectInvalidCgroupProfileRejected ()
{
	const int noNewPrivs = prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0);
	auto profile = GetLinuxSandboxProfile (WorkerClass::Log);
	profile.cgroup.path = "relative";
	if (ApplyLinuxIpcLockdown (profile)) return 2;
	if (ApplyLinuxSandbox (profile)) return 3;
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != noNewPrivs) return 4;
	profile = GetLinuxSandboxProfile (WorkerClass::Log);
	profile.cgroup.memoryMax = 1024;
	if (ApplyLinuxIpcLockdown (profile)) return 5;
	if (ApplyLinuxSandbox (profile)) return 6;
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != noNewPrivs) return 7;
	// A well-formed path that is not a delegated cgroup2 mount must fail
	// the full profile rather than continuing without its limit.
	profile = GetLinuxSandboxProfile (WorkerClass::Log);
	profile.cgroup.path = "/tmp";
	if (ApplyLinuxSandbox (profile)) return 8;
	return 0;
}

int ExpectInvalidSupervisorProfileRejected ()
{
	const int noNewPrivs = prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0);
	auto profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.denyInetSockets = false;
	profile.denySocketCreation = true;
	if (ApplyLinuxSupervisorSandbox (profile)) return 2;
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.allowNetwork = true;
	profile.denyInetSockets = false;
	if (ApplyLinuxSupervisorSandbox (profile)) return 3;
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.readablePaths = { "/etc/localtime" };
	if (ApplyLinuxSupervisorSandbox (profile)) return 4;
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.cgroup.path = "relative";
	if (ApplyLinuxSupervisorSandbox (profile)) return 5;
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.cgroup.memoryMax = 1024;
	if (ApplyLinuxSupervisorSandbox (profile)) return 6;
	// The supervisor bootstrap makes no Landlock/read-confinement claim;
	// a custom profile requiring either must be refused, not silently
	// downgraded.
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.restrictFilesystemReads = true;
	if (ApplyLinuxSupervisorSandbox (profile)) return 7;
	profile = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	profile.requireLandlock = true;
	if (ApplyLinuxSupervisorSandbox (profile)) return 8;
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != noNewPrivs) return 9;
	return 0;
}

int ExpectCapabilityStageContract ()
{
	const bool noNewPrivs = prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1;
	auto prepared = PrepareCapabilitiesBeforeCredentialDrop ();
	if (!prepared)
	{
		// An unprivileged process cannot clear an inherited bounding set;
		// the stage must reject that state until no-new-privs is present.
		if (noNewPrivs) return 2;
		if (prepared.error ().find ("no-new-privileges") == std::string::npos) return 3;
		// The rejection path was exercised. Set the compensating invariant
		// and verify both success stages in the same child.
		if (prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) return 4;
		auto retried = PrepareCapabilitiesBeforeCredentialDrop ();
		if (!retried) return 5;
		auto cleared = ClearCapabilitiesAfterCredentialDrop ();
		return cleared ? 0 : 6;
	}
	if (!noNewPrivs)
	{
		// Success without no-new-privs is only valid when this runner
		// already had an empty bounding set (for example
		// setpriv --bounding-set=-all).
		bool retained = false;
#ifdef PR_CAPBSET_READ
		for (int capability = 0; capability <= 63; ++capability)
		{
			errno = 0;
			const int state = prctl (PR_CAPBSET_READ, capability, 0, 0, 0);
			if (state == 1) retained = true;
			else if (state < 0 && errno != EINVAL)
				return 7;
		}
#endif
		if (retained) return 8;
	}
	auto cleared = ClearCapabilitiesAfterCredentialDrop ();
	return cleared ? 0 : 9;
}

int ExpectStorageDeniesNewProcessSyscalls ()
{
#ifdef SYS_process_madvise
	errno = 0;
	if (::syscall (SYS_process_madvise, -1L, 0L, 0L, 0L, 0L, 0L) != -1 || errno != EACCES) return 2;
#endif
#ifdef SYS_process_mrelease
	errno = 0;
	if (::syscall (SYS_process_mrelease, -1L, 0L) != -1 || errno != EACCES) return 3;
#endif
#ifdef SYS_io_uring_enter
	errno = 0;
	if (::syscall (SYS_io_uring_enter, -1L, 0L, 0L, 0L, 0L, 0L) != -1 || errno != EACCES) return 4;
#endif
#ifdef SYS_unshare
	errno = 0;
	if (::syscall (SYS_unshare, 0L) != -1 || errno != EACCES) return 5;
#endif
#ifdef SYS_io_uring_setup
	errno = 0;
	if (::syscall (SYS_io_uring_setup, 1L, static_cast<void *> (nullptr)) != -1 || errno != EACCES) return 6;
#endif
#ifdef SYS_mount
	errno = 0;
	if (::syscall (SYS_mount, nullptr, nullptr, nullptr, 0L, nullptr) != -1 || errno != EACCES) return 7;
#endif
#ifdef SYS_setns
	errno = 0;
	if (::syscall (SYS_setns, -1L, 0L) != -1 || errno != EACCES) return 8;
#endif
#ifdef SYS_open_tree
	errno = 0;
	const long tree = ::syscall (SYS_open_tree, AT_FDCWD, "/", 0L);
	if (tree >= 0)
	{
		close (static_cast<int> (tree));
		return 9;
	}
	if (errno != EACCES) return 10;
#endif
#if defined(__x86_64__) && defined(SYS_getpid)
	// x32 syscall numbers share AUDIT_ARCH_X86_64 and must never alias the
	// native allowlist.
	errno = 0;
	if (::syscall (0x40000000L | SYS_getpid) != -1 || errno != EACCES) return 11;
#endif
	return 0;
}

int ExpectNetworkDeniesProcessAuthority ()
{
#if defined(SYS_process_vm_readv)
	struct iovec local { };
	struct iovec remote { };
	errno = 0;
	if (::syscall (SYS_process_vm_readv, getppid (), &local, 1, &remote, 1, 0) >= 0) return 2;
	if (errno != EACCES && errno != EPERM) return 3;
#endif
#ifdef SYS_kcmp
	errno = 0;
	if (::syscall (SYS_kcmp, getpid (), getpid (), 0, 0, 0) != -1 || errno != EACCES) return 4;
#endif
	// /bin/false exits 1 if execve unexpectedly succeeds.
	char * const argv[] = { const_cast<char *> ("/bin/false"), nullptr };
	char * const envp[] = { nullptr };
	errno = 0;
	execve ("/bin/false", argv, envp);
	if (errno != EACCES && errno != EPERM) return 5;
	errno = 0;
	const pid_t child = fork ();
	if (child == 0) _exit (0);
	if (child > 0)
	{
		int status = 0;
		waitpid (child, &status, 0);
		return 6;
	}
	if (errno != EACCES && errno != EPERM) return 7;
	const int fd = socket (AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return 8;
	close (fd);
	return 0;
}

int ExpectLandlockScopedAbstractUnix (const std::string & name)
{
	const int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) return 2;
	struct sockaddr_un address { };
	address.sun_family = AF_UNIX;
	if (name.size () + 1 > sizeof (address.sun_path))
	{
		close (fd);
		return 3;
	}
	address.sun_path[0] = '\0';
	std::memcpy (address.sun_path + 1, name.data (), name.size ());
	const socklen_t length = static_cast<socklen_t> (offsetof (struct sockaddr_un, sun_path) + 1 + name.size ());
	errno = 0;
	const int result = connect (fd, reinterpret_cast<struct sockaddr *> (&address), length);
	const int error = errno;
	close (fd);
	if (result == 0) return 4;
	return (error == EACCES || error == EPERM) ? 0 : 5;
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
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return 2;
	struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[2] { };
	if (syscall (SYS_capget, &header, data) != 0) return 3;
	if (data[0].effective != 0 || data[0].permitted != 0 || data[0].inheritable != 0 || data[1].effective != 0
		|| data[1].permitted != 0 || data[1].inheritable != 0)
		return 4;
#if defined(PR_CAP_AMBIENT) && defined(PR_CAP_AMBIENT_IS_SET)
	for (int capability = 0; capability <= 63; ++capability)
	{
		errno = 0;
		const int state = prctl (PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, capability, 0, 0);
		if (state == 1) return 5;
		if (state < 0 && errno != EINVAL) return 6;
	}
#endif
#ifdef PR_CAPBSET_READ
	bool retained = false;
	for (int capability = 0; capability <= 63; ++capability)
	{
		errno = 0;
		const int state = prctl (PR_CAPBSET_READ, capability, 0, 0, 0);
		if (state == 1)
			retained = true;
		else if (state < 0 && errno != EINVAL)
			return 7;
	}
	if (::geteuid () == 0 && retained) return 8;
#endif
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

int ExpectMonotonicSocketFilters ()
{
	auto network = GetLinuxSandboxProfile (WorkerClass::Network);
	if (!ApplyLinuxIpcLockdown (network)) return 2;
	// The network bootstrap filter leaves sockets unrestricted; it must not
	// suppress a later local-only filter request on the same thread.
	if (ExpectNetworkCanCreateSocket () != 0) return 3;
	auto log = GetLinuxSandboxProfile (WorkerClass::Log);
	if (!ApplyLinuxIpcLockdown (log)) return 4;
	if (ExpectLogDeniesInetAllowsUnix () != 0) return 5;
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
	// The supervisor filter must preserve SCM_RIGHTS on existing local
	// sockets so the framed worker channel keeps working after the
	// capability drop and socket boundary are installed.
	{
		auto pair = Channel::CreatePair ();
		if (!pair) return 8;
		const int descriptor = ::open ("/dev/null", O_RDONLY | O_CLOEXEC);
		if (descriptor < 0) return 9;
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (1);
		auto sent = pair->first.SendWithFdUntil (Message { MessageType::Ping, 41, { } }, descriptor, deadline);
		::close (descriptor);
		if (!sent) return 10;
		auto received = pair->second.ReceiveWithFdUntil (deadline);
		if (!received || !*received || (**received).message.type != MessageType::Ping
			|| (**received).message.requestId != 41 || (*received)->fd < 0)
			return 11;
		::close ((*received)->fd);
	}
	const int beforeFork = fork ();
	if (beforeFork < 0) return 6;
	if (beforeFork == 0) _exit (ExpectLogDeniesInetAllowsUnix ());
	int status = 0;
	if (waitpid (beforeFork, &status, 0) != beforeFork || !WIFEXITED (status) || WEXITSTATUS (status) != 0)
		return 7;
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
	assert (admin.isolateNetworkNamespace && !admin.requireNetworkNamespace);
	assert (admin.requireLandlock);
	auto crypto = GetLinuxSandboxProfile (WorkerClass::Crypto);
	assert (!crypto.allowNetwork && !crypto.allowPersistentWrites);
	assert (crypto.restrictFilesystemReads);
	assert (crypto.denySocketCreation && !crypto.denyInetSockets);
	assert (crypto.isolateNetworkNamespace && !crypto.requireNetworkNamespace);
	assert (crypto.requireLandlock);
	auto supervisor = GetLinuxSandboxProfile (WorkerClass::Supervisor);
	assert (!supervisor.allowNetwork);
	assert (!supervisor.allowPersistentWrites);
	assert (supervisor.denyInetSockets);
	assert (!supervisor.denySocketCreation);
	// The supervisor bootstrap makes no filesystem/Landlock claim; each
	// exec'ed log child installs its own Landlock domain. The optional
	// empty network namespace is requested here but performed primarily
	// by the privileged pre-exec child in Worker.cpp before the capability
	// drop; ApplyLinuxSupervisorSandbox retries it best-effort.
	assert (!supervisor.restrictFilesystemReads);
	assert (!supervisor.requireLandlock);
	assert (supervisor.isolateNetworkNamespace);
	assert (!supervisor.requireNetworkNamespace);
	assert (supervisor.writablePaths.empty () && supervisor.readablePaths.empty ());
	assert (supervisor.cgroup.path.empty ());
	assert (storage.cgroup.path.empty () && network.cgroup.path.empty () && log.cgroup.path.empty ()
		&& fileLog.cgroup.path.empty () && admin.cgroup.path.empty () && crypto.cgroup.path.empty ());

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
	auto contradictoryNetwork = network;
	contradictoryNetwork.denyInetSockets = true;
	assertRejected (contradictoryNetwork);

	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "relative", 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "/", 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "//", 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "///", 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { std::string ("/tmp/\0x", 7), 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "/tmp/../tmp", 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "/tmp/./cgroup", 0, 0, false }));
	const auto missingNoNewPrivs = RunRawChild (&ExpectMissingNoNewPrivsRejected);
	if (WIFEXITED (missingNoNewPrivs.status) && WEXITSTATUS (missingNoNewPrivs.status) == 77)
		std::fputs ("SKIP: no-new-privileges already set; rejection branch unavailable\n", stderr);
	else
		RequireExitZero (missingNoNewPrivs, "missing no-new-privs rejected");
	RequireExitZero (RunRawChild (&ExpectCapabilityStageContract), "capability stage contract");
	RequireExitZero (RunRawChild (&ExpectCgroupEnvironmentContract), "cgroup environment contract");
	RequireExitZero (RunRawChild (&ExpectInvalidCgroupProfileRejected), "cgroup profile rejection");
	RequireExitZero (RunRawChild (&ExpectInvalidSupervisorProfileRejected), "supervisor profile rejection");

	const auto support = ProbeLinuxIsolation ();
	assert (support.scopedIpc == (support.landlockAbi >= 6));
	if (support.cgroupV2)
	{
		assert (ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { "/sys/fs/cgroup", 0, 0, false }).has_value ());
	}
	else
	{
		assert (!support.cgroupV2Memory && !support.cgroupV2Pids);
	}
	if (!support.seccompFilter) return 77;
	RequireExitZero (RunRawChild (&ExpectMonotonicSocketFilters), "monotonic socket filters");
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
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { created, 0, 0, false }));
	const std::string cgroupLink = std::string (created) + "/cgroup-link";
	const std::string sysLink = std::string (created) + "/sys-link";
	assert (symlink ("/sys/fs/cgroup", cgroupLink.c_str ()) == 0);
	assert (symlink ("/sys", sysLink.c_str ()) == 0);
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { cgroupLink, 0, 0, false }));
	assert (!ApplyLinuxCgroupV2Limits (LinuxCgroupV2Limits { sysLink + "/fs/cgroup", 0, 0, false }));
	assert (unlink (sysLink.c_str ()) == 0);
	assert (unlink (cgroupLink.c_str ()) == 0);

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
	RequireExitZero (RunChild (storageProfile, &ExpectStorageDeniesNewProcessSyscalls), "storage process syscalls");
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
	RequireExitZero (RunChild (networkProfile, &ExpectNetworkDeniesProcessAuthority), "network bootstrap denials");
	if (support.scopedIpc)
	{
		const std::string scopeName = "openi2pd-linux-sandbox-scope-" + std::to_string (getpid ());
		const int listener = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		assert (listener >= 0);
		struct sockaddr_un scopeAddress { };
		scopeAddress.sun_family = AF_UNIX;
		assert (scopeName.size () + 1 <= sizeof (scopeAddress.sun_path));
		scopeAddress.sun_path[0] = '\0';
		std::memcpy (scopeAddress.sun_path + 1, scopeName.data (), scopeName.size ());
		const socklen_t scopeLength
			= static_cast<socklen_t> (offsetof (struct sockaddr_un, sun_path) + 1 + scopeName.size ());
		assert (bind (listener, reinterpret_cast<struct sockaddr *> (&scopeAddress), scopeLength) == 0);
		assert (listen (listener, 1) == 0);
		RequireExitZero (
			RunChild (networkProfile, [&] { return ExpectLandlockScopedAbstractUnix (scopeName); }),
			"landlock scoped abstract unix");
		close (listener);
	}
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
