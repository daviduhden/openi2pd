/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Capsicum confinement for inherited storage workers.
 */
#ifndef I2PD_PRIVSEP_FREEBSD_SANDBOX_H
#define I2PD_PRIVSEP_FREEBSD_SANDBOX_H

#if defined(__FreeBSD__)
#include <cstdint>
#include <fcntl.h>

namespace i2p::privsep
{
enum class WorkerRole : uint8_t;

/// Run only in the single-threaded worker after the identity handshake.
/// Borrow the local channel (3) and directory (4), discard every other
/// descriptor and enter capability mode before receiving configuration.
/// Failure can follow an irreversible restriction. The worker must exit.
[[nodiscard]] bool EnterFreeBSDStorageSandbox (WorkerRole role, int channel, int root) noexcept;

/// Require capability mode and the exact role rights before acknowledging
/// configuration. The caller still checks the root device and inode.
[[nodiscard]] bool VerifyFreeBSDStorageSandbox (WorkerRole role, int channel, int root) noexcept;

/// Staging files start empty and receive only sequential writes. O_APPEND
/// lets the worker create them without CAP_SEEK or CAP_FTRUNCATE.
inline constexpr int FREEBSD_STORAGE_STAGE_FLAGS = O_WRONLY | O_APPEND | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;

/// An openat descriptor inherits the directory's rights. Reduce the
/// borrowed descriptor to its use for this request before doing any I/O.
enum class FreeBSDStorageAccess
{
	ReadFile,
	StageFile,
	ReadDirectory,
	ReplaceInDirectory,
	PublishInDirectory,
	RemoveInDirectory
};
[[nodiscard]] bool LimitFreeBSDStorageAccess (int fd, FreeBSDStorageAccess access) noexcept;
}
#endif

#endif
