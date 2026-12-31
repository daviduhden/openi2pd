/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LinuxSandbox.
 *
 * Implements least-privilege Linux sandboxing: no-new-privs, capability
 * drop, optional network namespace, Landlock path and network rules, a
 * seccomp socket filter for local-only or no socket creation,
 * and optional cgroup-v2 limits. Non-Linux targets return explicit
 * unavailability errors.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "LinuxSandbox.h"

#ifndef __linux__

namespace i2p::privsep
{
LinuxSandboxProfile GetLinuxSandboxProfile (WorkerClass)
{
	return { };
}

i2p::expected<void, std::string> ApplyLinuxSandbox (const LinuxSandboxProfile &)
{
	return i2p::unexpected ("Linux sandbox is not available on this platform");
}

i2p::expected<void, std::string> ApplyLinuxSupervisorSandbox ()
{
	return i2p::unexpected ("Linux sandbox is not available on this platform");
}

i2p::expected<void, std::string> ApplyLinuxSupervisorSandbox (const LinuxSandboxProfile &)
{
	return i2p::unexpected ("Linux sandbox is not available on this platform");
}

i2p::expected<void, std::string> ApplyLinuxCgroupV2Limits (const LinuxCgroupV2Limits &)
{
	return i2p::unexpected ("cgroup v2 is not available on this platform");
}

i2p::expected<void, std::string> ApplyLinuxConfiguredCgroupV2Limits ()
{
	return i2p::unexpected ("cgroup v2 is not available on this platform");
}

i2p::expected<void, std::string> PrepareCapabilitiesBeforeCredentialDrop ()
{
	return i2p::unexpected ("Linux capabilities are not available on this platform");
}

i2p::expected<void, std::string> ClearCapabilitiesAfterCredentialDrop ()
{
	return i2p::unexpected ("Linux capabilities are not available on this platform");
}

i2p::expected<void, std::string> ApplyLinuxIpcLockdown (const LinuxSandboxProfile &)
{
	return i2p::unexpected ("Linux sandbox is not available on this platform");
}

i2p::expected<void, std::string> VerifyWorkerPrivileges ()
{
	return i2p::unexpected ("Linux privileges are not available on this platform");
}

LinuxIsolationSupport ProbeLinuxIsolation ()
{
	return { };
}
}

#else

#include <array>
#include <charconv>
#include <iterator>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <system_error>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#if __has_include(<linux/landlock.h>)
#include <linux/landlock.h>
#define I2PD_LANDLOCK_HEADERS_AVAILABLE 1
#endif
#include <linux/magic.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <vector>

// Keep ambient-capability handling available with older libc headers; the
// kernel ABI numbers are stable since Linux 4.3.
#ifndef PR_CAP_AMBIENT
#define PR_CAP_AMBIENT 47
#endif
#ifndef PR_CAP_AMBIENT_IS_SET
#define PR_CAP_AMBIENT_IS_SET 1
#endif
#ifndef PR_CAP_AMBIENT_CLEAR_ALL
#define PR_CAP_AMBIENT_CLEAR_ALL 4
#endif

namespace i2p::privsep
{
#ifndef CGROUP2_SUPER_MAGIC
#define CGROUP2_SUPER_MAGIC 0x63677270
#endif
// Landlock ABI 10 adds UDP access rights. Only request the bits exposed
// by the build headers; older distribution headers can otherwise make
// the kernel reject the whole ruleset with EINVAL. Profiles that need
// UDP confinement additionally deny socket creation/Internet sockets
// through seccomp.
#if defined(LANDLOCK_ACCESS_NET_BIND_UDP) && defined(LANDLOCK_ACCESS_NET_CONNECT_SEND_UDP)
#define I2PD_LANDLOCK_HAS_UDP 1
#endif
namespace
{
	// The kernel stacks filters on the calling thread, so restrictions are
	// tracked as independent bits plus a monotonic socket scope. A later
	// profile may only add restrictions; in particular a network
	// bootstrap (which leaves sockets open) must not cause a later
	// local-only request to be skipped.
	enum class SocketScope : uint8_t
	{
		Any = 0,
		UnixOnly = 1,
		None = 2
	};
	enum : uint32_t
	{
		FilterCommon = 1u << 0,
		FilterDenyMetadata = 1u << 1,
		FilterDenyFchmod = 1u << 2,
		FilterDenyProcess = 1u << 3,
		FilterDenyFileResize = 1u << 4
	};
	struct SocketFilterRestrictions
	{
		uint32_t flags = 0;
		SocketScope sockets = SocketScope::Any;
	};
	thread_local SocketFilterRestrictions g_SeccompInstalled;
#ifdef I2PD_LANDLOCK_HEADERS_AVAILABLE
	// Linux UAPI linux/landlock.h: ABI 2 adds REFER (bit 13), ABI 3 adds
	// TRUNCATE (bit 14), ABI 4 appends handled_access_net with TCP
	// bits 0 (bind) and 1 (connect), and ABI 6 appends scoped with
	// ABSTRACT_UNIX_SOCKET (bit 0) and SIGNAL (bit 1). Keep the exact
	// extensible syscall layout here so older distribution headers do not
	// dictate the running kernel's policy. The kernel accepts a zero
	// extension on older ABIs; masks below include each right only when the
	// probed kernel ABI supports it, and the shorter attribute is passed
	// before ABI 6.
	struct LandlockRulesetAttributes
	{
		uint64_t handled_access_fs = 0;
		uint64_t handled_access_net = 0;
		uint64_t scoped = 0;
	};
	static_assert (sizeof (LandlockRulesetAttributes) == 24);
	static_assert (offsetof (LandlockRulesetAttributes, handled_access_net) == 8);
	static_assert (offsetof (LandlockRulesetAttributes, scoped) == 16);
	constexpr uint64_t LandlockFsRefer = uint64_t { 1 } << 13;
	constexpr uint64_t LandlockFsTruncate = uint64_t { 1 } << 14;
	constexpr uint64_t LandlockNetBindTcp = uint64_t { 1 } << 0;
	constexpr uint64_t LandlockNetConnectTcp = uint64_t { 1 } << 1;
	constexpr uint64_t LandlockScopeAbstractUnixSocket = uint64_t { 1 } << 0;
	constexpr uint64_t LandlockScopeSignal = uint64_t { 1 } << 1;
	static_assert (
		offsetof (landlock_ruleset_attr, handled_access_fs) == offsetof (LandlockRulesetAttributes, handled_access_fs));
#ifdef LANDLOCK_ACCESS_FS_REFER
	static_assert (LandlockFsRefer == LANDLOCK_ACCESS_FS_REFER);
#endif
#ifdef LANDLOCK_ACCESS_FS_TRUNCATE
	static_assert (LandlockFsTruncate == LANDLOCK_ACCESS_FS_TRUNCATE);
#endif
#if defined(LANDLOCK_ACCESS_NET_BIND_TCP) && defined(LANDLOCK_ACCESS_NET_CONNECT_TCP)
	static_assert (LandlockNetBindTcp == LANDLOCK_ACCESS_NET_BIND_TCP);
	static_assert (LandlockNetConnectTcp == LANDLOCK_ACCESS_NET_CONNECT_TCP);
	static_assert (offsetof (landlock_ruleset_attr, handled_access_net)
		== offsetof (LandlockRulesetAttributes, handled_access_net));
#endif
#if defined(LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET) && defined(LANDLOCK_SCOPE_SIGNAL)
	static_assert (LandlockScopeAbstractUnixSocket == LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET);
	static_assert (LandlockScopeSignal == LANDLOCK_SCOPE_SIGNAL);
	static_assert (offsetof (landlock_ruleset_attr, scoped) == offsetof (LandlockRulesetAttributes, scoped));
#endif

	long LandlockCreateRuleset (void * attr, size_t size, uint32_t flags)
	{
#ifdef SYS_landlock_create_ruleset
		return syscall (SYS_landlock_create_ruleset, attr, size, flags);
#else
		(void)attr;
		(void)size;
		(void)flags;
		errno = ENOSYS;
		return -1;
#endif
	}

	long LandlockAddRule (int ruleset, int ruleType, const void * attr, uint32_t flags)
	{
#ifdef SYS_landlock_add_rule
		return syscall (SYS_landlock_add_rule, ruleset, ruleType, attr, flags);
#else
		(void)ruleset;
		(void)ruleType;
		(void)attr;
		(void)flags;
		errno = ENOSYS;
		return -1;
#endif
	}

	long LandlockRestrictSelf (int ruleset, uint32_t flags)
	{
#ifdef SYS_landlock_restrict_self
		return syscall (SYS_landlock_restrict_self, ruleset, flags);
#else
		(void)ruleset;
		(void)flags;
		errno = ENOSYS;
		return -1;
#endif
	}

	uint64_t FilesystemWriteMask (long abi)
	{
		// Only rights understood by the running ABI are requested. Including
		// an unknown bit makes landlock_create_ruleset fail with EINVAL.
		// EXECUTE is handled but no worker rule grants it: a
		// Landlock-restricted worker must not exec a helper binary. It is
		// excluded from the rule mask below so writable roots do not become
		// executable.
		uint64_t mask = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR
			| LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR
			| LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO
			| LANDLOCK_ACCESS_FS_MAKE_BLOCK | LANDLOCK_ACCESS_FS_MAKE_SYM;
		if (abi >= 2) mask |= LandlockFsRefer;
		if (abi >= 3) mask |= LandlockFsTruncate;
		return mask;
	}

	uint64_t NetworkMask (long abi)
	{
		// TCP was added in ABI 4 and UDP in ABI 10. On an older kernel the
		// caller must either deny socket creation (storage) or explicitly
		// accept that Landlock cannot constrain UDP.
		uint64_t mask = 0;
		if (abi >= 4) mask |= LandlockNetBindTcp | LandlockNetConnectTcp;
#ifdef I2PD_LANDLOCK_HAS_UDP
		if (abi >= 10) mask |= LANDLOCK_ACCESS_NET_BIND_UDP | LANDLOCK_ACCESS_NET_CONNECT_SEND_UDP;
#endif
		return mask;
	}
#endif

	i2p::expected<void, std::string> VerifyAmbientCapabilitiesEmpty ()
	{
#if defined(PR_CAP_AMBIENT) && defined(PR_CAP_AMBIENT_IS_SET)
		for (int capability = 0; capability <= 63; ++capability)
		{
			errno = 0;
			const int state = prctl (PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, capability, 0, 0);
			if (state == 0) continue;
			if (state == 1) return i2p::unexpected ("worker ambient capabilities are not empty");
			const int error = errno;
			if (error == EINVAL) continue; // unsupported option or unknown capability
			return i2p::unexpected (std::string ("PR_CAP_AMBIENT_IS_SET: ") + strerror (error));
		}
#endif
		return { };
	}

	i2p::expected<void, std::string> ClearAmbientCapabilities ()
	{
#if defined(PR_CAP_AMBIENT) && defined(PR_CAP_AMBIENT_CLEAR_ALL)
		if (prctl (PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0) != 0 && errno != EINVAL && errno != EPERM)
			return i2p::unexpected (std::string ("PR_CAP_AMBIENT_CLEAR_ALL: ") + strerror (errno));
#endif
		// The clear call is allowed to fail on an old kernel, but an
		// unsupported option must not hide a retained ambient capability.
		return VerifyAmbientCapabilitiesEmpty ();
	}

	i2p::expected<void, std::string> VerifyBoundingCapabilities (bool requireEmpty)
	{
		bool retained = false;
#ifdef PR_CAPBSET_READ
		for (int capability = 0; capability <= 63; ++capability)
		{
			errno = 0;
			const int state = prctl (PR_CAPBSET_READ, capability, 0, 0, 0);
			if (state == 0) continue;
			if (state == 1)
			{
				if (requireEmpty) return i2p::unexpected ("worker bounding capability set is not empty");
				retained = true;
				continue;
			}
			const int error = errno;
			if (error == EINVAL) continue;
			return i2p::unexpected (std::string ("PR_CAPBSET_READ: ") + strerror (error));
		}
#else
		(void)requireEmpty;
#endif
		if (retained)
		{
			// An unprivileged service cannot change its inherited bounding
			// set. Accept that only with the compensating no-new-privs
			// invariant, which prevents file capabilities or setuid helpers
			// from turning the retained bits into privileges.
			if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1)
				return i2p::unexpected (
					"cannot clear the inherited capability bounding set without no-new-privileges");
		}
		return { };
	}

	i2p::expected<void, std::string> DropAndVerifyBoundingCapabilities (bool privileged)
	{
#ifdef PR_CAPBSET_DROP
		for (int capability = 0; capability <= 63; ++capability)
		{
			if (prctl (PR_CAPBSET_DROP, capability, 0, 0, 0) == 0) continue;
			const int error = errno;
			if (error == EINVAL) continue;
			// EPERM can also mean the bounding set is already empty (or the
			// caller never held CAP_SETPCAP). Verify the read-back state
			// below instead of rejecting a safe already-empty set.
			if (error == EPERM) break;
			return i2p::unexpected (std::string ("PR_CAPBSET_DROP: ") + strerror (error));
		}
#endif
		return VerifyBoundingCapabilities (privileged);
	}

	i2p::expected<void, std::string> VerifyActiveCapabilitiesEmpty ()
	{
		struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
		struct __user_cap_data_struct data[2] { };
		if (syscall (SYS_capget, &header, data) != 0)
			return i2p::unexpected (std::string ("capget: ") + strerror (errno));
		if (data[0].effective || data[0].permitted || data[0].inheritable || data[1].effective || data[1].permitted
			|| data[1].inheritable)
			return i2p::unexpected ("worker capabilities are not empty");
		return { };
	}

	i2p::expected<void, std::string> DropCapabilities ()
	{
		const bool privileged = ::geteuid () == 0;
		if (auto ambient = ClearAmbientCapabilities (); !ambient) return ambient;
		// Drop the bounding set before capset: PR_CAPBSET_DROP needs the
		// still-effective CAP_SETPCAP when the caller is privileged.
		if (auto bounding = DropAndVerifyBoundingCapabilities (privileged); !bounding) return bounding;
		struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
		struct __user_cap_data_struct data[2] { };
		if (syscall (SYS_capset, &header, data) != 0)
		{
			// A service manager can deny capset. Verify the actual sets
			// before accepting EPERM from an unprivileged worker.
			const int error = errno;
			if (error != EPERM || privileged)
				return i2p::unexpected (std::string ("capset: ") + strerror (error));
		}
		return VerifyWorkerPrivileges ();
	}

	unsigned long SeccompArchitecture ()
	{
#if defined(__x86_64__) && !defined(__ILP32__)
		return AUDIT_ARCH_X86_64;
#elif defined(__aarch64__) && !defined(__AARCH64EB__) && !defined(__ILP32__)
		return AUDIT_ARCH_AARCH64;
#else
		return 0;
#endif
	}

	i2p::expected<void, std::string> InstallSocketFilter (const SocketFilterRestrictions & requested)
	{
		if ((g_SeccompInstalled.flags & requested.flags) == requested.flags
			&& g_SeccompInstalled.sockets >= requested.sockets)
			return { };
		const auto arch = SeccompArchitecture ();
		if (!arch) return i2p::unexpected ("seccomp architecture is not supported");
		const uint32_t deny = SECCOMP_RET_ERRNO | (EACCES & SECCOMP_RET_DATA);
		std::vector<sock_filter> filter {
			BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, arch))),
			BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, static_cast<uint32_t> (arch), 1, 0),
			BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
			BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, nr))),
		};
		// x32 shares AUDIT_ARCH_X86_64 but adds a syscall-number bit. Do not
		// let that alternate socket ABI bypass the native-number checks.
#if defined(__x86_64__)
		filter.push_back (BPF_JUMP (BPF_JMP | BPF_JSET | BPF_K, 0x40000000U, 0, 1));
		filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
#endif
		auto denySyscall = [&filter] (int syscallNumber)
		{
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, static_cast<uint32_t> (syscallNumber), 0, 1));
			filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
		};
		// io_uring can create sockets without SYS_socket; descriptor stealing
		// likewise must not restore network authority to a storage process.
#ifdef SYS_io_uring_setup
		denySyscall (SYS_io_uring_setup);
#endif
#ifdef SYS_io_uring_enter
		denySyscall (SYS_io_uring_enter);
#endif
#ifdef SYS_io_uring_register
		denySyscall (SYS_io_uring_register);
#endif
#ifdef SYS_pidfd_getfd
		denySyscall (SYS_pidfd_getfd);
#endif
#ifdef SYS_ptrace
		denySyscall (SYS_ptrace);
#endif
		// Block the descriptor/process-memory side channels that could undo
		// a storage worker's filesystem/network split against a same-UID
		// core.
#ifdef SYS_process_vm_readv
		denySyscall (SYS_process_vm_readv);
#endif
#ifdef SYS_process_vm_writev
		denySyscall (SYS_process_vm_writev);
#endif
#ifdef SYS_process_madvise
		denySyscall (SYS_process_madvise);
#endif
#ifdef SYS_process_mrelease
		denySyscall (SYS_process_mrelease);
#endif
#ifdef SYS_kcmp
		denySyscall (SYS_kcmp);
#endif
#ifdef SYS_open_by_handle_at
		denySyscall (SYS_open_by_handle_at);
#endif
#ifdef SYS_name_to_handle_at
		denySyscall (SYS_name_to_handle_at);
#endif
#ifdef SYS_userfaultfd
		denySyscall (SYS_userfaultfd);
#endif
#ifdef SYS_bpf
		denySyscall (SYS_bpf);
#endif
#ifdef SYS_perf_event_open
		denySyscall (SYS_perf_event_open);
#endif
		// Mount and namespace transitions are outside every worker role and
		// would otherwise probe for a user-namespace escape from Landlock.
#ifdef SYS_unshare
		denySyscall (SYS_unshare);
#endif
#ifdef SYS_setns
		denySyscall (SYS_setns);
#endif
#ifdef SYS_mount
		denySyscall (SYS_mount);
#endif
#ifdef SYS_umount2
		denySyscall (SYS_umount2);
#endif
#ifdef SYS_pivot_root
		denySyscall (SYS_pivot_root);
#endif
#ifdef SYS_chroot
		denySyscall (SYS_chroot);
#endif
#ifdef SYS_mount_setattr
		denySyscall (SYS_mount_setattr);
#endif
#ifdef SYS_open_tree
		denySyscall (SYS_open_tree);
#endif
#ifdef SYS_move_mount
		denySyscall (SYS_move_mount);
#endif
#ifdef SYS_fsopen
		denySyscall (SYS_fsopen);
#endif
#ifdef SYS_fsconfig
		denySyscall (SYS_fsconfig);
#endif
#ifdef SYS_fsmount
		denySyscall (SYS_fsmount);
#endif
#ifdef SYS_fspick
		denySyscall (SYS_fspick);
#endif
		if (requested.sockets == SocketScope::None)
		{
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socket, 0, 1));
			filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socketpair, 0, 1));
			filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
			// A storage worker or file sink has no new peer. The existing
			// channel uses sendmsg/recvmsg with its fixed peer.
#ifdef SYS_connect
			denySyscall (SYS_connect);
#endif
#ifdef SYS_bind
			denySyscall (SYS_bind);
#endif
#ifdef SYS_listen
			denySyscall (SYS_listen);
#endif
#ifdef SYS_accept
			denySyscall (SYS_accept);
#endif
#ifdef SYS_accept4
			denySyscall (SYS_accept4);
#endif
#ifdef SYS_sendto
			denySyscall (SYS_sendto);
#endif
		}
		// Storage resizes a pinned torrent file by descriptor. A log
		// sink only appends and a verifier has no writable file at all.
		if (requested.flags & FilterDenyFileResize)
		{
#ifdef SYS_ftruncate
			denySyscall (SYS_ftruncate);
#endif
#ifdef SYS_fallocate
			denySyscall (SYS_fallocate);
#endif
			// A file sink has an append descriptor before confinement.
			// Some fdopen implementations reassert O_APPEND. Permit
			// that call but reject F_SETFL when it would clear append.
			constexpr uint32_t args = offsetof (struct seccomp_data, args);
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_fcntl, 0, 5));
			filter.push_back (BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args + 8));
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, F_SETFL, 0, 3));
			filter.push_back (BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args + 16));
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JSET | BPF_K, O_APPEND, 1, 0));
			filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
			filter.push_back (
				BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, nr))));
		}
		// Landlock governs file opens but does not mediate all metadata
		// changes. Storage creates entries with the target mode, and
		// log workers finish fchmod before installing their final filter.
		if (requested.flags & FilterDenyMetadata)
		{
#ifdef SYS_chmod
			denySyscall (SYS_chmod);
#endif
#ifdef SYS_fchmodat
			denySyscall (SYS_fchmodat);
#endif
#ifdef SYS_chown
			denySyscall (SYS_chown);
#endif
#ifdef SYS_lchown
			denySyscall (SYS_lchown);
#endif
#ifdef SYS_fchown
			denySyscall (SYS_fchown);
#endif
#ifdef SYS_fchownat
			denySyscall (SYS_fchownat);
#endif
#ifdef SYS_utime
			denySyscall (SYS_utime);
#endif
#ifdef SYS_utimes
			denySyscall (SYS_utimes);
#endif
#ifdef SYS_futimesat
			denySyscall (SYS_futimesat);
#endif
#ifdef SYS_utimensat
			denySyscall (SYS_utimensat);
#endif
#ifdef SYS_setxattr
			denySyscall (SYS_setxattr);
#endif
#ifdef SYS_lsetxattr
			denySyscall (SYS_lsetxattr);
#endif
#ifdef SYS_fsetxattr
			denySyscall (SYS_fsetxattr);
#endif
#ifdef SYS_removexattr
			denySyscall (SYS_removexattr);
#endif
#ifdef SYS_lremovexattr
			denySyscall (SYS_lremovexattr);
#endif
#ifdef SYS_fremovexattr
			denySyscall (SYS_fremovexattr);
#endif
			// Linux arch/x86/entry/syscalls/syscall_64.tbl and
			// scripts/syscall.tbl assign these numbers to both native
			// ABIs accepted by SeccompArchitecture. Older libc headers
			// may predate the kernel running the worker.
			constexpr int fchmodat2Number = 452, setxattratNumber = 463;
			constexpr int removexattratNumber = 466, fileSetattrNumber = 469;
#if (defined(__x86_64__) || defined(__aarch64__)) && !defined(__ILP32__)
#ifdef SYS_fchmodat2
			static_assert (SYS_fchmodat2 == fchmodat2Number);
#endif
#ifdef SYS_setxattrat
			static_assert (SYS_setxattrat == setxattratNumber);
#endif
#ifdef SYS_removexattrat
			static_assert (SYS_removexattrat == removexattratNumber);
#endif
#ifdef SYS_file_setattr
			static_assert (SYS_file_setattr == fileSetattrNumber);
#endif
#endif
			denySyscall (fchmodat2Number);
			denySyscall (setxattratNumber);
			denySyscall (removexattratNumber);
			denySyscall (fileSetattrNumber);
		}
#ifdef SYS_fchmod
		if (requested.flags & FilterDenyFchmod) denySyscall (SYS_fchmod);
#endif
		// The log supervisor must fork, exec and signal its own children
		// through pidfds. Workers have no corresponding authority.
		if (requested.flags & FilterDenyProcess)
		{
			// No worker using this filter resizes a file by pathname.
			// Landlock only mediates truncate(2) starting with ABI 3.
#ifdef SYS_truncate
			denySyscall (SYS_truncate);
#endif
#ifdef SYS_pidfd_open
			denySyscall (SYS_pidfd_open);
#endif
#ifdef SYS_pidfd_send_signal
			denySyscall (SYS_pidfd_send_signal);
#endif
#ifdef SYS_execve
			denySyscall (SYS_execve);
#endif
#ifdef SYS_execveat
			denySyscall (SYS_execveat);
#endif
#ifdef SYS_fork
			denySyscall (SYS_fork);
#endif
#ifdef SYS_vfork
			denySyscall (SYS_vfork);
#endif
#ifdef SYS_clone
			denySyscall (SYS_clone);
#endif
#ifdef SYS_clone3
			denySyscall (SYS_clone3);
#endif
		}
		if (requested.sockets == SocketScope::UnixOnly)
		{
			// Share one family check between socket and socketpair. Only
			// AF_UNIX is needed for log forwarding and local syslog.
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socket, 1, 0));
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socketpair, 0, 3));
			filter.push_back (
				BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, args))));
			filter.push_back (BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0));
			filter.push_back (BPF_STMT (BPF_RET | BPF_K, deny));
		}
		filter.push_back (BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
		struct sock_fprog program { static_cast<unsigned short> (filter.size ()), filter.data () };
		if (prctl (PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) != 0)
			return i2p::unexpected (std::string ("PR_SET_SECCOMP: ") + strerror (errno));
		g_SeccompInstalled.flags |= requested.flags;
		if (requested.sockets > g_SeccompInstalled.sockets) g_SeccompInstalled.sockets = requested.sockets;
		return { };
	}

	i2p::expected<void, std::string> ApplySocketFilter (const LinuxSandboxProfile & profile, bool bootstrap)
	{
		SocketFilterRestrictions requested;
		requested.flags = FilterCommon;
		if (profile.denySocketCreation)
		{
			requested.sockets = SocketScope::None;
			requested.flags |= FilterDenyMetadata | FilterDenyFchmod | FilterDenyProcess;
			if (!profile.allowPersistentWrites) requested.flags |= FilterDenyFileResize;
		}
		else if (profile.denyInetSockets)
		{
			requested.sockets = SocketScope::UnixOnly;
			requested.flags |= FilterDenyMetadata | FilterDenyProcess;
			if (!bootstrap) requested.flags |= FilterDenyFchmod;
		}
		else if (profile.allowNetwork)
		{
			requested.flags |= FilterDenyMetadata | FilterDenyFchmod | FilterDenyProcess;
		}
		else
			return { };
		return InstallSocketFilter (requested);
	}

	bool IsValidCgroupPath (std::string_view path)
	{
		if (path.empty () || path.front () != '/' || path.find ('\0') != std::string_view::npos) return false;
		bool sawComponent = false;
		size_t position = 0;
		while (position < path.size ())
		{
			while (position < path.size () && path[position] == '/') ++position;
			if (position >= path.size ()) break;
			const size_t slash = path.find ('/', position);
			const size_t end = slash == std::string_view::npos ? path.size () : slash;
			const auto component = path.substr (position, end - position);
			if (component == "." || component == "..") return false;
			sawComponent = true;
			position = end;
		}
		return sawComponent;
	}

	i2p::expected<void, std::string> ValidateWorkerProfile (const LinuxSandboxProfile & profile)
	{
		if (profile.allowNetwork && profile.allowPersistentWrites)
			return i2p::unexpected ("a worker cannot have both network and persistent-write capabilities");
		if (profile.allowNetwork && (profile.denySocketCreation || profile.denyInetSockets))
			return i2p::unexpected ("a network worker cannot deny its own sockets");
		if (profile.denySocketCreation && profile.denyInetSockets)
			return i2p::unexpected ("a worker cannot both deny all and deny only Internet sockets");
		if (!profile.allowNetwork && !profile.denySocketCreation && !profile.denyInetSockets)
			return i2p::unexpected ("a worker without network authority requires a socket filter");
		if (profile.allowPersistentWrites && (!profile.denySocketCreation || !profile.restrictFilesystemReads))
			return i2p::unexpected ("storage requires socket denial and read confinement");
		if (!profile.allowPersistentWrites && !profile.writablePaths.empty ())
			return i2p::unexpected ("writable paths require storage authority");
		if (!profile.readablePaths.empty () && !profile.restrictFilesystemReads)
			return i2p::unexpected ("readable paths require filesystem read restriction");
		if (profile.requireNetworkNamespace && !profile.isolateNetworkNamespace)
			return i2p::unexpected ("a required network namespace must be requested");
		if (profile.cgroup.path.empty ())
		{
			if (profile.cgroup.memoryMax != 0 || profile.cgroup.pidsMax != 0)
				return i2p::unexpected ("cgroup limits require a delegated path");
		}
		else if (!IsValidCgroupPath (profile.cgroup.path))
			return i2p::unexpected ("cgroup path must name an absolute delegated directory");
		return { };
	}

	i2p::expected<void, std::string> ApplyLandlock (const LinuxSandboxProfile & profile)
	{
#ifndef I2PD_LANDLOCK_HEADERS_AVAILABLE
		(void)profile;
		// Missing build headers must never turn a requested boundary into an
		// unenforced success, even when optional kernel probing was
		// requested.
		return i2p::unexpected ("Landlock build headers are unavailable");
#else
		const long abi = LandlockCreateRuleset (nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
		if (abi < 0)
		{
			// Read confinement has no fallback:
			// unavailable Landlock ABI fails closed even
			// for an optional profile.
			if (profile.requireLandlock || profile.restrictFilesystemReads)
				return i2p::unexpected (std::string ("landlock_create_ruleset(version): ") + strerror (errno));
			return { };
		}
		LandlockRulesetAttributes ruleset;
		ruleset.handled_access_fs = FilesystemWriteMask (abi);
		if (profile.restrictFilesystemReads)
			ruleset.handled_access_fs |= LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR;
		if (!profile.allowNetwork) ruleset.handled_access_net = NetworkMask (abi);
		// ABI 6 scopes IPC to the worker domain: signals may not be sent to
		// processes outside the domain and, for socket-denied or network
		// roles, abstract UNIX sockets created outside the domain cannot be
		// connected to. A local-socket log role keeps the abstract
		// namespace available for an abstract local syslog endpoint.
		// Pass the shorter historical attribute on older kernels so their
		// size validation remains exact.
		if (abi >= 6)
		{
			ruleset.scoped = LandlockScopeSignal;
			if (profile.denySocketCreation || profile.allowNetwork)
				ruleset.scoped |= LandlockScopeAbstractUnixSocket;
		}
		const size_t rulesetSize = abi >= 6 ? sizeof (ruleset) : offsetof (LandlockRulesetAttributes, scoped);
		if (!ruleset.handled_access_fs && !ruleset.handled_access_net && !ruleset.scoped) return { };

		const int rulesetFd = static_cast<int> (LandlockCreateRuleset (&ruleset, rulesetSize, 0));
		if (rulesetFd < 0) return i2p::unexpected (std::string ("landlock_create_ruleset: ") + strerror (errno));

		int failureErrno = 0;
		auto addPathRule = [&] (const std::string & path, uint64_t allowedFile, uint64_t allowedDirectory) -> bool
		{
			if (path.empty () || path.front () != '/' || path.find ('\0') != std::string::npos)
			{
				failureErrno = EINVAL;
				return false;
			}
			// O_PATH resolves symlinks, and fstat
			// classifies the target without opening it.
			const int pathFd = open (path.c_str (), O_PATH | O_CLOEXEC);
			if (pathFd < 0)
			{
				failureErrno = errno;
				return false;
			}
			struct stat pathStat { };
			if (fstat (pathFd, &pathStat) != 0)
			{
				failureErrno = errno;
				close (pathFd);
				return false;
			}
			struct landlock_path_beneath_attr beneath { };
			if (S_ISREG (pathStat.st_mode))
				beneath.allowed_access = allowedFile;
			else if (S_ISDIR (pathStat.st_mode))
				beneath.allowed_access = allowedDirectory;
			else
			{
				failureErrno = EINVAL;
				close (pathFd);
				return false;
			}
			beneath.parent_fd = pathFd;
			const int added = static_cast<int> (LandlockAddRule (rulesetFd, LANDLOCK_RULE_PATH_BENEATH, &beneath, 0));
			if (added != 0) failureErrno = errno;
			close (pathFd);
			return added == 0;
		};

		bool ok = true;
		if (profile.allowPersistentWrites)
		{
			for (const auto & path : profile.writablePaths)
			{
				// Never grant EXECUTE via a writable
				// root. A regular file cannot carry
				// directory-only rights such as
				// make/remove/refer; grant file
				// rights and truncation only.
				uint64_t allowedFile = LANDLOCK_ACCESS_FS_WRITE_FILE;
				if (profile.restrictFilesystemReads) allowedFile |= LANDLOCK_ACCESS_FS_READ_FILE;
				if (abi >= 3) allowedFile |= LandlockFsTruncate;
				// Storage creates directories and regular files only. Keep
				// special nodes, FIFOs, sockets and symlinks denied even
				// inside a delegated tree.
				const uint64_t allowedDirectory = ruleset.handled_access_fs
					& (LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR
						| LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_MAKE_DIR
						| LANDLOCK_ACCESS_FS_MAKE_REG | LandlockFsRefer | LandlockFsTruncate);
				if (!addPathRule (path, allowedFile, allowedDirectory))
				{
					ok = false;
					break;
				}
			}
		}
		if (ok && profile.restrictFilesystemReads)
		{
			for (const auto & path : profile.readablePaths)
			{
				// Read-only rules never carry
				// EXECUTE, write, truncate or refer;
				// directories add READ_DIR.
				const uint64_t allowedFile = LANDLOCK_ACCESS_FS_READ_FILE;
				const uint64_t allowedDirectory = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR;
				if (!addPathRule (path, allowedFile, allowedDirectory))
				{
					ok = false;
					break;
				}
			}
		}
		if (ok && LandlockRestrictSelf (rulesetFd, 0) != 0)
		{
			failureErrno = errno;
			ok = false;
		}
		close (rulesetFd);
		if (!ok)
			return i2p::unexpected (
				std::string ("landlock restriction: ") + strerror (failureErrno != 0 ? failureErrno : EINVAL));
		return { };
#endif
	}
}

static bool SealNetworkWorker (bool stream)
{
	const auto arch = SeccompArchitecture ();
	if (!arch) return false;
	constexpr uint32_t deny = SECCOMP_RET_ERRNO | (EACCES & SECCOMP_RET_DATA);
	const sock_filter header[] {
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, arch))),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, static_cast<uint32_t> (arch), 1, 0),
		BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t> (offsetof (struct seccomp_data, nr))),
	};
	// The datagram profile ends here. Neither profile can open
	// files, launch a process or bind another listener.
	constexpr uint32_t allowed[] {
		SYS_sendmsg,
		SYS_recvmsg,
		SYS_sendto,
		SYS_recvfrom,
		SYS_getsockopt,
		SYS_close,
		SYS_clock_gettime,
		SYS_exit,
		SYS_exit_group,
		SYS_futex,
		SYS_rt_sigreturn,
		SYS_rt_sigprocmask,
		SYS_restart_syscall,
		SYS_mmap,
		SYS_munmap,
		SYS_mprotect,
		SYS_brk,
		SYS_madvise,
		SYS_getuid,
		SYS_geteuid,
		SYS_getpid,
		SYS_getgid,
		SYS_getegid,
		SYS_ppoll,
#ifdef SYS_poll
		SYS_poll,
#endif
	};
	// Channel::ValidateRegistryDescriptor() fstat()s the anonymous
	// local handoff socket before a StreamSession can carry it.
	// glibc wraps fstat() as fstat or newfstatat(AT_EMPTY_PATH)
	// depending on the architecture; both return descriptor
	// metadata only and cannot open, read or write a path. The
	// datagram profile sends no descriptor and keeps them denied.
	// Reserve six filter instructions for the two optional stat entries
	// and the x32 rejection below.
	// Installing the final filter must not invoke a heap deleter
	// afterwards. In particular, allocator instrumentation can depend
	// on system calls that this role may no longer make.
	constexpr uint32_t args = offsetof (struct seccomp_data, args);
	// Channel checks F_GETFD before passing a borrowed descriptor.
	// Restrict both creation calls to their exact argument tuples.
	const sock_filter extra[] {
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_accept4, 0, 1),
		BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_connect, 0, 1),
		BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_fcntl, 0, 4),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args + 8),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, F_GETFD, 0, 1),
		BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
		BPF_STMT (BPF_RET | BPF_K, deny),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socket, 0, 4),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 6, 0),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 5, 0),
		BPF_STMT (BPF_RET | BPF_K, deny),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_socketpair, 0, 2),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0),
		BPF_STMT (BPF_RET | BPF_K, deny),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args + 8),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, 3),
		BPF_STMT (BPF_LD | BPF_W | BPF_ABS, args + 16),
		BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 1),
		BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	std::array<sock_filter, std::size (header) + 2 * std::size (allowed) + 6 + std::size (extra) + 1> filter { };
	size_t next = 0;
	for (const auto & instruction : header) filter[next++] = instruction;
#if defined(__x86_64__)
	// Reject the alternate x32 ABI number space explicitly; its numbers
	// share AUDIT_ARCH_X86_64 but must never alias the native allowlist.
	filter[next++] = BPF_JUMP (BPF_JMP | BPF_JSET | BPF_K, 0x40000000U, 0, 1);
	filter[next++] = BPF_STMT (BPF_RET | BPF_K, deny);
#endif
	for (uint32_t nr : allowed)
	{
		filter[next++] = BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, nr, 0, 1);
		filter[next++] = BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
	}
	if (stream)
	{
#ifdef SYS_fstat
		filter[next++] = BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_fstat, 0, 1);
		filter[next++] = BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
#endif
#ifdef SYS_newfstatat
		filter[next++] = BPF_JUMP (BPF_JMP | BPF_JEQ | BPF_K, SYS_newfstatat, 0, 1);
		filter[next++] = BPF_STMT (BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
#endif
		for (const auto & instruction : extra) filter[next++] = instruction;
	}
	filter[next++] = BPF_STMT (BPF_RET | BPF_K, deny);
	struct sock_fprog program { static_cast<unsigned short> (next), filter.data () };
	return prctl (PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

bool SealDatagramWorker ()
{
	return SealNetworkWorker (false);
}

bool SealStreamWorker ()
{
	return SealNetworkWorker (true);
}

LinuxSandboxProfile GetLinuxSandboxProfile (WorkerClass workerClass)
{
	LinuxSandboxProfile profile;
	switch (workerClass)
	{
	case WorkerClass::Log:
	case WorkerClass::FileLog:
		// Bootstrap and syslog need local sockets. After opening and
		// checking both rotation descriptors, file logging needs only
		// the existing channel and optional timezone data.
		profile.allowNetwork = false;
		profile.allowPersistentWrites = false;
		profile.restrictFilesystemReads = true;
		profile.denyInetSockets = workerClass == WorkerClass::Log;
		profile.denySocketCreation = workerClass == WorkerClass::FileLog;
		break;
	case WorkerClass::Storage:
		// No new socket of any kind, no external network namespace, and
		// writes only to the explicitly delegated paths.
		profile.allowNetwork = false;
		profile.allowPersistentWrites = true;
		profile.denySocketCreation = true;
		// A storage worker reads only the delegated root and the files inside
		// it; do not leave this to each call site.
		profile.restrictFilesystemReads = true;
		// The namespace, when available, is installed by the spawn child
		// while it is still privileged. It is best-effort; seccomp is the
		// boundary.
		profile.isolateNetworkNamespace = false;
		break;
	case WorkerClass::Network:
		// Landlock/seccomp deny persistent writes; sockets are the only
		// external capability this worker is allowed to have.
		profile.allowNetwork = true;
		profile.allowPersistentWrites = false;
		profile.restrictFilesystemReads = true;
		break;
	case WorkerClass::Crypto:
		// The signer receives one read-only descriptor. Its process
		// never needs to open a key or a provider by name.
		profile.restrictFilesystemReads = true;
		[[fallthrough]];
	case WorkerClass::Admin:
		// The administrative backend is IPC-only and has no filesystem
		// authority; keep read confinement independent of the supervisor.
		profile.restrictFilesystemReads = true;
		profile.allowNetwork = false;
		profile.allowPersistentWrites = false;
		profile.isolateNetworkNamespace = true;
		profile.denySocketCreation = true;
		break;
	case WorkerClass::Supervisor:
		// Supervisor bootstrap policy: no filesystem/Landlock claim
		// because the exec'ed log child opens its sink before installing
		// its own Landlock domain. The optional empty network namespace is
		// requested here and performed primarily by the privileged
		// pre-exec child in Worker.cpp; the supervisor retry is
		// best-effort. It needs a fresh AF_UNIX socketpair per log child.
		profile.allowNetwork = false;
		profile.allowPersistentWrites = false;
		profile.restrictFilesystemReads = false;
		profile.requireLandlock = false;
		profile.isolateNetworkNamespace = true;
		profile.denyInetSockets = true;
		break;
	}
	return profile;
}

i2p::expected<void, std::string> PrepareCapabilitiesBeforeCredentialDrop ()
{
	const bool privileged = ::geteuid () == 0;
	if (auto ambient = ClearAmbientCapabilities (); !ambient) return ambient;
	if (auto bounding = DropAndVerifyBoundingCapabilities (privileged); !bounding) return bounding;
	// Effective/permitted are intentionally kept: setgroups/setgid/setuid
	// below still need CAP_SETGID/CAP_SETUID when the core is root.
	return { };
}

i2p::expected<void, std::string> ClearCapabilitiesAfterCredentialDrop ()
{
	struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[2] { };
	const bool privileged = ::geteuid () == 0;
	if (syscall (SYS_capset, &header, data) != 0 && (privileged || errno != EPERM))
		return i2p::unexpected (std::string ("capset: ") + strerror (errno));
	if (auto active = VerifyActiveCapabilitiesEmpty (); !active) return active;
	if (auto ambient = VerifyAmbientCapabilitiesEmpty (); !ambient) return ambient;
	return VerifyBoundingCapabilities (privileged);
}

i2p::expected<void, std::string> VerifyWorkerPrivileges ()
{
	if (prctl (PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1) return i2p::unexpected ("worker did not set PR_SET_NO_NEW_PRIVS");
	if (auto active = VerifyActiveCapabilitiesEmpty (); !active) return active;
	if (auto ambient = VerifyAmbientCapabilitiesEmpty (); !ambient) return ambient;
	return VerifyBoundingCapabilities (::geteuid () == 0);
}

/*
 * Install the pre-configuration half of a worker profile: no-new-privs,
 * an empty capability set and the role's socket/Internet seccomp
 * filter. It is called before the first frame is parsed because it
 * needs no delegated root; Landlock, which does, is installed later by
 * ApplyLinuxSandbox().
 * Both phases reject inconsistent profiles before any irreversible
 * change to process state.
 */
i2p::expected<void, std::string> ApplyLinuxIpcLockdown (const LinuxSandboxProfile & profile)
{
	if (auto checked = ValidateWorkerProfile (profile); !checked) return checked;
	if (prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
		return i2p::unexpected (std::string ("PR_SET_NO_NEW_PRIVS: ") + strerror (errno));
	if (auto caps = DropCapabilities (); !caps) return caps;
	return ApplySocketFilter (profile, true);
}

/*
 * Install a complete worker profile. The order is deliberate:
 * no-new-privs first (so nothing later can regain privilege), then the
 * optional empty network namespace, then the capability drop, then any
 * configured delegated cgroup v2 limits, then Landlock (which needs the
 * delegated paths to exist), then seccomp. A seccomp filter cannot be
 * removed and Landlock can only tighten, so a partially applied profile
 * fails closed by returning an error rather than serving with the
 * remaining steps skipped. If cgroup limits or cgroup.procs were written
 * and a later Landlock or seccomp step fails, that cgroup state remains
 * applied and the process must exit; do not retry with the same
 * partially applied delegated cgroup, use a fresh one instead.
 * A best-effort namespace is not a boundary claim: when
 * unshare(CLONE_NEWNET) fails without requireNetworkNamespace, seccomp
 * remains the enforced network policy for that worker.
 */
i2p::expected<void, std::string> ApplyLinuxSandbox (const LinuxSandboxProfile & profile)
{
	if (auto checked = ValidateWorkerProfile (profile); !checked) return checked;
	if (prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
		return i2p::unexpected (std::string ("PR_SET_NO_NEW_PRIVS: ") + strerror (errno));
	if (profile.isolateNetworkNamespace)
	{
#ifdef CLONE_NEWNET
		if (unshare (CLONE_NEWNET) != 0 && profile.requireNetworkNamespace)
			return i2p::unexpected (std::string ("unshare(CLONE_NEWNET): ") + strerror (errno));
#else
		if (profile.requireNetworkNamespace) return i2p::unexpected ("CLONE_NEWNET is not available on this kernel");
#endif
	}
	if (auto caps = DropCapabilities (); !caps) return caps;
	if (!profile.cgroup.path.empty ())
	{
		if (auto cgroup = ApplyLinuxCgroupV2Limits (profile.cgroup); !cgroup) return cgroup;
	}
	if (auto landlock = ApplyLandlock (profile); !landlock) return landlock;
	return ApplySocketFilter (profile, false);
}

/*
 * The log supervisor and its replacements need only AF_UNIX. The
 * daemon starts transport workers independently. A filesystem domain
 * here would also constrain the executable and the log files opened
 * by each child, so the child installs Landlock after sink setup.
 */
i2p::expected<void, std::string> ApplyLinuxSupervisorSandbox (const LinuxSandboxProfile & profile)
{
	if (auto checked = ValidateWorkerProfile (profile); !checked) return checked;
	// The supervisor bootstrap only owns the AF_UNIX socket and child
	// launch boundary and makes no filesystem/Landlock confinement claim.
	// Refuse a profile whose requested network, write, socket, Landlock,
	// read-confinement or path authority cannot be represented instead of
	// silently applying a mismatched or weaker policy.
	if (profile.allowNetwork || profile.allowPersistentWrites || !profile.denyInetSockets || profile.denySocketCreation
		|| profile.restrictFilesystemReads || profile.requireLandlock || !profile.writablePaths.empty ()
		|| !profile.readablePaths.empty ())
		return i2p::unexpected ("invalid Linux supervisor sandbox profile");
	if (prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
		return i2p::unexpected (std::string ("PR_SET_NO_NEW_PRIVS: ") + strerror (errno));
	if (profile.isolateNetworkNamespace)
	{
#ifdef CLONE_NEWNET
		if (unshare (CLONE_NEWNET) != 0 && profile.requireNetworkNamespace)
			return i2p::unexpected (std::string ("unshare(CLONE_NEWNET): ") + strerror (errno));
#else
		if (profile.requireNetworkNamespace) return i2p::unexpected ("CLONE_NEWNET is not available on this kernel");
#endif
	}
	if (auto caps = DropCapabilities (); !caps) return caps;
	if (!profile.cgroup.path.empty ())
	{
		if (auto cgroup = ApplyLinuxCgroupV2Limits (profile.cgroup); !cgroup) return cgroup;
	}
	// Do not install Landlock or process-creation denial here: a
	// Landlock domain would be inherited by the exec'ed log child and
	// block opening its configured sink before the child installs its
	// own role profile, and the supervisor needs fork/exec/pidfd for
	// bounded log-worker replacement. If the following socket-filter
	// installation fails after a successful cgroup write, the cgroup
	// limits/membership remain applied; the supervisor exits and must
	// not be retried against the same partially applied delegated cgroup.
	return InstallSocketFilter (SocketFilterRestrictions { FilterCommon, SocketScope::UnixOnly });
}

i2p::expected<void, std::string> ApplyLinuxSupervisorSandbox ()
{
	return ApplyLinuxSupervisorSandbox (GetLinuxSandboxProfile (WorkerClass::Supervisor));
}

namespace
{
	bool IsCgroupWhitespace (char character) noexcept
	{
		return character == ' ' || character == '\t' || character == '\n' || character == '\r';
	}

	bool ControllerListed (std::string_view controllers, std::string_view name) noexcept
	{
		size_t position = 0;
		while (position < controllers.size ())
		{
			while (position < controllers.size () && IsCgroupWhitespace (controllers[position])) ++position;
			const size_t start = position;
			while (position < controllers.size () && !IsCgroupWhitespace (controllers[position])) ++position;
			if (position > start && controllers.substr (start, position - start) == name) return true;
		}
		return false;
	}

	bool ReadCgroupControllers (int directory, std::string & controllers)
	{
		controllers.clear ();
		const int fd = openat (directory, "cgroup.controllers", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
		if (fd < 0) return false;
		std::array<char, 4096> buffer { };
		size_t used = 0;
		bool readFailed = false;
		while (used < buffer.size ())
		{
			const ssize_t count = read (fd, buffer.data () + used, buffer.size () - used);
			if (count < 0 && errno == EINTR) continue;
			if (count < 0)
			{
				readFailed = true;
				break;
			}
			if (count == 0) break;
			used += static_cast<size_t> (count);
		}
		if (!readFailed && used == buffer.size ())
		{
			// A full fixed buffer must be at EOF; remaining bytes indicate a
			// truncated controller list and fail closed.
			char extra = 0;
			ssize_t count;
			do count = read (fd, &extra, 1);
			while (count < 0 && errno == EINTR);
			if (count != 0) readFailed = true;
		}
		close (fd);
		if (readFailed) return false;
		controllers.assign (buffer.data (), used);
		return true;
	}

	int OpenCgroupDirectoryWithoutSymlinks (const std::string & path, int & failureErrno)
	{
		failureErrno = 0;
		int current = open ("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (current < 0)
		{
			failureErrno = errno;
			return -1;
		}
		bool sawComponent = false;
		size_t position = 0;
		while (position < path.size ())
		{
			while (position < path.size () && path[position] == '/') ++position;
			if (position >= path.size ()) break;
			const size_t slash = path.find ('/', position);
			const size_t end = slash == std::string::npos ? path.size () : slash;
			const std::string component = path.substr (position, end - position);
			if (component == "." || component == "..")
			{
				close (current);
				failureErrno = EINVAL;
				return -1;
			}
			sawComponent = true;
			const int next
				= openat (current, component.c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
			if (next < 0)
			{
				failureErrno = errno;
				close (current);
				return -1;
			}
			close (current);
			current = next;
			position = end;
		}
		if (!sawComponent)
		{
			close (current);
			failureErrno = EINVAL;
			return -1;
		}
		return current;
	}
}

i2p::expected<void, std::string> ApplyLinuxCgroupV2Limits (const LinuxCgroupV2Limits & limits)
{
	if (!IsValidCgroupPath (limits.path))
		return i2p::unexpected ("cgroup path must name an absolute delegated directory");
	struct OwnedFd
	{
		int value = -1;
		~OwnedFd ()
		{
			if (value >= 0) close (value);
		}
	};
	int openError = 0;
	OwnedFd directory;
	directory.value = OpenCgroupDirectoryWithoutSymlinks (limits.path, openError);
	if (directory.value < 0)
		return i2p::unexpected (std::string ("open cgroup directory: ") + strerror (openError));
	struct statfs filesystem { };
	if (fstatfs (directory.value, &filesystem) != 0)
		return i2p::unexpected (std::string ("fstatfs cgroup: ") + strerror (errno));
	if (static_cast<unsigned long> (filesystem.f_type) != static_cast<unsigned long> (CGROUP2_SUPER_MAGIC))
		return i2p::unexpected ("cgroup path is not a cgroup v2 filesystem");

	auto openControl = [&directory] (const char * name, OwnedFd & target) -> i2p::expected<void, std::string>
	{
		target.value = openat (directory.value, name, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
		if (target.value < 0)
			return i2p::unexpected (std::string ("open cgroup ") + name + ": " + strerror (errno));
		return { };
	};
	// Open every requested control before writing any limit: a missing
	// controller or non-delegated directory fails closed without a partial
	// open/controller-delegation update. Control values are then written in
	// memory.max, pids.max, cgroup.procs order; a later write failure leaves
	// earlier limits in place, so callers must terminate the worker and use
	// a fresh delegated cgroup rather than retrying.
	OwnedFd memoryLimit, pidsLimit, processMove;
	if (limits.memoryMax > 0)
	{
		auto opened = openControl ("memory.max", memoryLimit);
		if (!opened) return opened;
	}
	if (limits.pidsMax > 0)
	{
		auto opened = openControl ("pids.max", pidsLimit);
		if (!opened) return opened;
	}
	if (limits.moveSelf)
	{
		auto opened = openControl ("cgroup.procs", processMove);
		if (!opened) return opened;
	}

	auto writeControl = [] (int fd, const char * name, std::string_view value) -> i2p::expected<void, std::string>
	{
		// cgroupfs parses each write as one complete control value. A short
		// write must fail rather than submitting the remainder as a second
		// value; only an EINTR before any byte is accepted is retried.
		ssize_t n = -1;
		do n = write (fd, value.data (), value.size ());
		while (n < 0 && errno == EINTR);
		if (n < 0) return i2p::unexpected (std::string ("write cgroup ") + name + ": " + strerror (errno));
		if (static_cast<size_t> (n) != value.size ())
			return i2p::unexpected (std::string ("short write cgroup ") + name);
		return { };
	};
	if (limits.memoryMax > 0)
	{
		auto written = writeControl (memoryLimit.value, "memory.max", std::to_string (limits.memoryMax));
		if (!written) return written;
	}
	if (limits.pidsMax > 0)
	{
		auto written = writeControl (pidsLimit.value, "pids.max", std::to_string (limits.pidsMax));
		if (!written) return written;
	}
	if (limits.moveSelf)
	{
		auto moved = writeControl (processMove.value, "cgroup.procs", std::to_string (getpid ()));
		if (!moved) return moved;
	}
	return { };
}

i2p::expected<void, std::string> ApplyLinuxConfiguredCgroupV2Limits ()
{
	const char * configuredPath = std::getenv ("OPENI2PD_PRIVSEP_CGROUP");
	const char * configuredMemory = std::getenv ("OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX");
	const char * configuredPids = std::getenv ("OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX");
	const bool hasPath = configuredPath != nullptr;
	const bool hasMemory = configuredMemory != nullptr;
	const bool hasPids = configuredPids != nullptr;
	// Disable only when all three variables are completely unset. Any
	// present variable (including a present-empty path or limit) opts in
	// and must be complete and valid, failing closed otherwise.
	if (!hasPath && !hasMemory && !hasPids) return { };
	if (!hasPath) return i2p::unexpected ("cgroup v2 limits require OPENI2PD_PRIVSEP_CGROUP");
	LinuxCgroupV2Limits limits;
	limits.path = configuredPath;
	if (!IsValidCgroupPath (limits.path))
		return i2p::unexpected ("delegated cgroup v2 path must be absolute and non-root");
	auto parseDecimalU64 = [] (const char * text, uint64_t & value) -> bool
	{
		if (!text || !*text) return false;
		const std::string_view view (text);
		uint64_t parsed = 0;
		const auto result = std::from_chars (view.data (), view.data () + view.size (), parsed);
		if (result.ec != std::errc () || result.ptr != view.data () + view.size () || parsed == 0) return false;
		value = parsed;
		return true;
	};
	auto parseDecimalU32 = [] (const char * text, uint32_t & value) -> bool
	{
		if (!text || !*text) return false;
		const std::string_view view (text);
		uint32_t parsed = 0;
		const auto result = std::from_chars (view.data (), view.data () + view.size (), parsed);
		if (result.ec != std::errc () || result.ptr != view.data () + view.size () || parsed == 0) return false;
		value = parsed;
		return true;
	};
	if (configuredMemory && !parseDecimalU64 (configuredMemory, limits.memoryMax))
		return i2p::unexpected ("invalid OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX value");
	if (configuredPids && !parseDecimalU32 (configuredPids, limits.pidsMax))
		return i2p::unexpected ("invalid OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX value");
	limits.moveSelf = true;
	return ApplyLinuxCgroupV2Limits (limits);
}

LinuxIsolationSupport ProbeLinuxIsolation ()
{
	LinuxIsolationSupport support;
#ifdef I2PD_LANDLOCK_HEADERS_AVAILABLE
	const long abi = LandlockCreateRuleset (nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
	if (abi >= 0)
	{
		support.landlockAbi = abi;
		support.filesystem = true;
		support.tcpNetwork = abi >= 4;
#ifdef I2PD_LANDLOCK_HAS_UDP
		support.udpNetwork = abi >= 10;
#else
		support.udpNetwork = false;
#endif
		support.scopedIpc = abi >= 6;
	}
#endif
#ifdef SECCOMP_MODE_FILTER
	support.seccompFilter = SeccompArchitecture () != 0;
#else
	support.seccompFilter = false;
#endif
	struct __user_cap_header_struct header { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[2] { };
	support.capabilities = syscall (SYS_capget, &header, data) == 0;
	support.userNamespaces = access ("/proc/sys/user/max_user_namespaces", R_OK) == 0;
#ifdef CLONE_NEWNET
	support.networkNamespaces = support.userNamespaces || geteuid () == 0;
#else
	support.networkNamespaces = false;
#endif
	struct statfs cgroupFilesystem { };
	int cgroupError = 0;
	const int cgroupDirectory = OpenCgroupDirectoryWithoutSymlinks ("/sys/fs/cgroup", cgroupError);
	const bool cgroupMounted = cgroupDirectory >= 0 && fstatfs (cgroupDirectory, &cgroupFilesystem) == 0
		&& static_cast<unsigned long> (cgroupFilesystem.f_type) == static_cast<unsigned long> (CGROUP2_SUPER_MAGIC);
	if (cgroupMounted)
	{
		std::string controllers;
		if (ReadCgroupControllers (cgroupDirectory, controllers))
		{
			support.cgroupV2 = true;
			support.cgroupV2Memory = ControllerListed (controllers, "memory");
			support.cgroupV2Pids = ControllerListed (controllers, "pids");
		}
	}
	if (cgroupDirectory >= 0) close (cgroupDirectory);
	return support;
}
}

#endif
