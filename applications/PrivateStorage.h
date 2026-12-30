/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private directory and atomic leaf storage for optional clients.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace i2p::app
{
/// Closed outcome vocabulary shared by the POSIX and Windows private-storage
/// backends. Callers translate these values into their user-facing failure
/// reasons; no OS path or provider text is exposed.
enum class StorageStatus
{
	Ok,
	Missing,
	Invalid,
	Unsafe,
	TooLarge,
	Changed,
	WriteError
};

/// Valid at user-file and temporary-leaf boundaries. This is a syntax check,
/// not an authority check: the directory backend still verifies ownership,
/// links, ACLs and atomic publication. Windows reserved device names are
/// rejected on every platform so a portable saved name cannot become a device
/// file when copied to Windows.
bool IsSafeLeafName (std::string_view name) noexcept;

/// Absolute local directory syntax without `.`/`..`, trailing separators or
/// empty components. Windows requires a drive-qualified local path, rejects
/// UNC/device/ADS syntax and checks invalid/reserved component names; POSIX
/// keeps the leading-slash contract.
bool IsAbsoluteLocalPath (std::string_view path) noexcept;

/// Component-wise path overlap check for distinct private roots. Windows
/// compares case-insensitively with both separators; POSIX is case-sensitive.
bool PathsOverlap (std::string_view left, std::string_view right) noexcept;

/// Convert a validated UTF-8 path to the native filesystem path without an
/// ANSI code-page round trip. Returns an empty path if conversion fails.
std::filesystem::path Utf8FilesystemPath (std::string_view utf8) noexcept;

/// One pinned, owner-only private directory. Non-copyable; move preserves the
/// pinned handles and current identity. All leaf operations recheck the
/// directory identity before use and never follow a reparse point/symlink.
class PrivateDirectory final
{
public:
	using Identity = std::array<std::uintmax_t, 2>;

	PrivateDirectory () = default;
	~PrivateDirectory ();
	PrivateDirectory (const PrivateDirectory &) = delete;
	PrivateDirectory & operator= (const PrivateDirectory &) = delete;
	PrivateDirectory (PrivateDirectory && other) noexcept;
	PrivateDirectory & operator= (PrivateDirectory && other) noexcept;

	/// Open an existing private directory, or create only its final component
	/// under an already validated existing parent when @a create is true.
	/// When @a created is non-null, it reports whether this call created the
	/// final directory (true) or opened an existing one (false).
	StorageStatus Open (std::string_view path, bool create = false, std::stop_token stop = { },
		bool * created = nullptr);
	/// Acquire an exclusive process-crash-safe lock for the profile lifetime.
	StorageStatus LockExclusive ();
	StorageStatus Recheck (std::stop_token stop = { }) const;

	bool IsOpen () const noexcept;
	Identity Id () const noexcept;
	const std::vector<Identity> & Trail () const noexcept { return m_Trail; }
	const std::string & Path () const noexcept { return m_Path; }

#ifndef _WIN32
	/// Borrow the pinned root descriptor for platform adapters that must keep
	/// the same directory generation (Unix tests and GPGME validation).
	int Get () const noexcept;
#endif

	/// Read one regular private file with a strict byte ceiling and revision
	/// comparison. On failure @a data is cleansed and empty.
	StorageStatus Read (std::string_view name, std::size_t limit, std::string & data,
		std::stop_token stop = { }) const;
	/// Write a private staging leaf and publish it atomically. A non-replace
	/// publish never clobbers an existing name; a replace publish is used for
	/// the OTR verified-trust list only after its caller compared the old
	/// contents. A failure after publication never removes the destination.
	StorageStatus Publish (std::string_view name, std::string_view temporary, bool replace,
		std::string_view data, std::stop_token stop = { }) const;
	/// Open a validated private leaf as a C stream for a provider that only
	/// accepts FILE*. The caller owns the stream and must fclose it.
	StorageStatus OpenReadStream (std::string_view name, std::size_t limit, std::FILE *& stream,
		std::stop_token stop = { }) const;
	/// Publish a private staged file written by @a writer. The writer owns the
	/// stream only during the call; the backend flushes, validates and
	/// atomically publishes before returning. A false writer result leaves no
	/// destination. On failure after publication the destination is retained.
	StorageStatus PublishStream (std::string_view name, std::string_view temporary, bool replace,
		const std::function<bool (std::FILE *)> & writer, std::stop_token stop = { }) const;
	/// Check existence without following a link/reparse point.
	StorageStatus Exists (std::string_view name, bool & exists) const;
	/// Enumerate entries without following links/reparse points.
	StorageStatus List (std::vector<std::string> & names) const;

private:
	std::string m_Path;
	std::vector<Identity> m_Trail;
#ifdef _WIN32
	// The Win32 backend keeps raw handles in an opaque implementation type
	// behind an allocated state so the public header has no windows.h.
	struct WindowsState;
	WindowsState * m_Windows = nullptr;
#else
	int m_Directory = -1;
	bool m_Locked = false;
#endif
};

/// True when two opened roots share any ancestor/self identity. Used by file
/// roles that must never overlap (drafts, attachments, OpenPGP home).
bool RootsOverlap (const PrivateDirectory & left, const PrivateDirectory & right) noexcept;
}
