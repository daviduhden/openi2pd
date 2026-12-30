/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: first publication of an identity under a trusted directory.
 */
#ifndef I2PD_PRIVATE_FILE_PUBLICATION_H
#define I2PD_PRIVATE_FILE_PUBLICATION_H

#ifdef _WIN32
#include <filesystem>
#include <utility>
#include <windows.h>

namespace i2p::fs::detail
{
/// Keep the final directory open without delete sharing across a
/// private leaf operation. The configured ancestors must be trusted.
class WindowsPrivateDirectory
{
public:
	WindowsPrivateDirectory () = default;
	WindowsPrivateDirectory (const WindowsPrivateDirectory &) = delete;
	WindowsPrivateDirectory & operator= (const WindowsPrivateDirectory &) = delete;
	WindowsPrivateDirectory (WindowsPrivateDirectory && other) noexcept
		: m_Handle (std::exchange (other.m_Handle, INVALID_HANDLE_VALUE))
	{
	}
	WindowsPrivateDirectory & operator= (WindowsPrivateDirectory && other) noexcept
	{
		if (this != &other)
		{
			if (m_Handle != INVALID_HANDLE_VALUE) CloseHandle (m_Handle);
			m_Handle = std::exchange (other.m_Handle, INVALID_HANDLE_VALUE);
		}
		return *this;
	}
	~WindowsPrivateDirectory ()
	{
		if (m_Handle != INVALID_HANDLE_VALUE) CloseHandle (m_Handle);
	}

	/// Refuse reparse points. Retain the previous handle on failure.
	[[nodiscard]] bool Open (const std::filesystem::path & path) noexcept
	{
		const HANDLE next = CreateFileW (path.c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
			nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (next == INVALID_HANDLE_VALUE) return false;
		BY_HANDLE_FILE_INFORMATION info { };
		if (GetFileType (next) != FILE_TYPE_DISK || !GetFileInformationByHandle (next, &info)
			|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
		{
			CloseHandle (next);
			return false;
		}
		if (m_Handle != INVALID_HANDLE_VALUE) CloseHandle (m_Handle);
		m_Handle = next;
		return true;
	}

private:
	HANDLE m_Handle = INVALID_HANDLE_VALUE;
};
}
#else
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

namespace i2p::fs
{
/// Check the staged name against the descriptor that received the
/// private bytes under the caller's exclusively owned directory.
inline bool PrivateStagingMatches (int directory, const char * staging, int file, std::size_t size) noexcept
{
	struct stat opened { }, named { };
	return ::fstat (file, &opened) == 0 && S_ISREG (opened.st_mode) && opened.st_nlink == 1
		&& opened.st_uid == ::geteuid () && (opened.st_mode & 0777) == 0600 && opened.st_size >= 0
		&& static_cast<std::uintmax_t> (opened.st_size) == size
		&& ::fstatat (directory, staging, &named, AT_SYMLINK_NOFOLLOW) == 0
		&& named.st_dev == opened.st_dev && named.st_ino == opened.st_ino && named.st_nlink == 1;
}

/// Both names must be distinct leaves of the same validated directory.
/// The caller owns staging, syncs its contents first, cleans up failures
/// and syncs the directory after publication. Never replace a winner.
inline bool PublishNewPrivateFile (int directory, const char * staging, const char * target) noexcept
{
#if defined(__linux__) && defined(SYS_renameat2)
	// Linux UAPI RENAME_NOREPLACE. Some C libraries lack the wrapper.
	constexpr unsigned int noReplace = 1U;
	if (!::syscall (SYS_renameat2, directory, staging, directory, target, noReplace)) return true;
	if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) return false;
#endif
	// linkat fails atomically on an existing target. If cleanup fails, the
	// caller can retry removing staging. Never unlink the published name.
	if (::linkat (directory, staging, directory, target, 0) != 0) return false;
	return ::unlinkat (directory, staging, 0) == 0;
}
}
#endif
#endif
