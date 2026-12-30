/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: descriptor-bound local service input.
 */
#ifndef I2PD_PRIVATE_INPUT_H
#define I2PD_PRIVATE_INPUT_H
#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <stdexcept>
#include <vector>
#include <string_view>
#include <openssl/crypto.h>
#ifdef _WIN32
#include <windows.h>
#include "PrivateFilePublication.h"
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "FS.h"
#include "Modern.h"
#include "PersistentStorage.h"

namespace i2p::fs
{
namespace detail
{
	struct PrivateInputNameParts
	{
		std::vector<std::string_view> directories;
		std::string_view leaf;
	};

	/*
		 * Split a selector into fixed relative components. Empty
		 * components, leading/trailing separators, '.', '..', NUL,
		 * backslashes and drive colons are refused before any open.
		 */
	inline bool SplitPrivateInputName (std::string_view name, PrivateInputNameParts & out)
	{
		out = { };
		if (name.empty () || name.front () == '/' || name.back () == '/') return false;
		if (name.find ('\0') != std::string_view::npos || name.find ('\\') != std::string_view::npos
			|| name.find (':') != std::string_view::npos)
			return false;
		size_t start = 0;
		while (start < name.size ())
		{
			const auto slash = name.find ('/', start);
			const auto end = slash == std::string_view::npos ? name.size () : slash;
			const auto part = name.substr (start, end - start);
			if (part.empty () || part == "." || part == "..") return false;
			if (slash == std::string_view::npos)
			{
				out.leaf = part;
				break;
			}
			out.directories.push_back (part);
			start = slash + 1;
		}
		return !out.leaf.empty ();
	}

#ifndef _WIN32
	struct PrivateInputDirectory
	{
		int value = -1;
		PrivateInputDirectory () = default;
		PrivateInputDirectory (const PrivateInputDirectory &) = delete;
		PrivateInputDirectory & operator= (const PrivateInputDirectory &) = delete;
		~PrivateInputDirectory ()
		{
			if (value >= 0) ::close (value);
		}
		void Reset (int next)
		{
			if (value >= 0) ::close (value);
			value = next;
		}
	};

	/*
		 * Open one intermediate directory without following links.
		 * Require a real directory owned by root or this process with
		 * no group/world write permission.
		 */
	inline int OpenPrivateInputDirectory (int parent, std::string_view component)
	{
		const std::string name (component);
		const int fd = ::openat (parent, name.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (fd < 0) return -1;
		struct stat info { };
		if (::fstat (fd, &info) != 0 || !S_ISDIR (info.st_mode) || (info.st_uid != ::geteuid () && info.st_uid != 0)
			|| (info.st_mode & 0022))
		{
			::close (fd);
			return -1;
		}
		return fd;
	}
#endif
}

/// Call only for a trusted fixed leaf or a validated managed
/// name under trusted ancestors. The view expires on return.
/// Throws on unsafe mode or ownership (POSIX), links, short or
/// missing files, and limits above MAX_PRIVATE_INPUT_LIMIT. The
/// blocklist and destination keys have distinct absence markers.
/// Intermediate directories must be real. POSIX requires root or
/// process ownership and no group/world write permission. Windows
/// checks the protected DACL for lease access and destination keys.
/// The local buffer is cleansed on return.
template <typename Consumer> auto ReadPrivateLeaf (const char * name, size_t limit, Consumer consume)
{
	if (!name || !limit || limit > i2p::data::MAX_PRIVATE_INPUT_LIMIT)
		throw std::runtime_error ("Invalid local service input");
	const std::string_view selector (name);
	const bool destinationKeys = i2p::data::IsDestinationKeyInput (selector);
	if (selector.starts_with (i2p::data::DESTINATION_KEY_INPUT_PREFIX)
		&& (!destinationKeys || limit > i2p::data::DESTINATION_KEY_LIMIT
			|| limit < i2p::data::DESTINATION_KEY_ABSENT.size ()))
		throw std::runtime_error ("Invalid destination key input");
	detail::PrivateInputNameParts parts;
	if (!detail::SplitPrivateInputName (selector, parts)) throw std::runtime_error ("Invalid local service input");
	std::vector<char> records (limit + 1);
	auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (records.data (), records.size ()); });
	auto invalid = [] { throw std::runtime_error ("Invalid local service file"); };
	// Release all client locks before parsing. TLS consumers
	// perform a second private read while using the chain.
	// ReadDelegatedInput returns nullopt in direct mode and a count
	// (zero for refusal) when an input worker is installed.
	if (auto count = i2p::data::ReadDelegatedInput (name, std::span<char> (records.data (), limit)))
	{
		if (!*count) invalid ();
		return consume (std::string_view (records.data (), *count));
	}
	if (!i2p::fs::HasDataDirectoryName ()) invalid ();
	const bool sybilBlocklist = selector == i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR;
	size_t used = 0;
#ifdef _WIN32
	std::filesystem::path directoryPath (i2p::fs::GetDataDir ());
	// Pin the configured data directory and every intermediate directory
	// until the leaf read completes. Holding each handle without delete
	// sharing prevents ancestor rename or junction replacement while the
	// full leaf path is resolved.
	std::vector<detail::WindowsPrivateDirectory> directories;
	directories.reserve (parts.directories.size () + 1);
	directories.emplace_back ();
	if (!directories.back ().Open (directoryPath)) invalid ();
	for (const auto component : parts.directories)
	{
		directoryPath /= std::filesystem::path (std::string (component));
		directories.emplace_back ();
		if (!directories.back ().Open (directoryPath)) invalid ();
	}
	const std::filesystem::path path (i2p::fs::DataDirPath (name));
	// Reject reparse points, multiply-linked files, non-disk types
	// and sizes outside 1..limit before reading. Recheck restricted
	// leaves for a size, link, timestamp or DACL change after reading.
	const auto file = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (file == INVALID_HANDLE_VALUE)
	{
		if (destinationKeys && GetLastError () == ERROR_FILE_NOT_FOUND)
			return consume (i2p::data::DESTINATION_KEY_ABSENT);
		if (sybilBlocklist && GetLastError () == ERROR_FILE_NOT_FOUND)
			return consume (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT);
		invalid ();
	}
	auto closeFile = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
		|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > limit
		|| (destinationKeys && !i2p::data::ValidDestinationKeyRecord (selector, info.nFileSizeLow)))
		invalid ();
	const bool restricted = selector == "lease-access" || destinationKeys;
	if (restricted && !IsPrivateLeaseInput (file)) invalid ();
	DWORD count = 0;
	if (!ReadFile (file, records.data (), static_cast<DWORD> (records.size ()), &count, nullptr)
		|| count != info.nFileSizeLow)
		invalid ();
	used = count;
	BY_HANDLE_FILE_INFORMATION after { };
	if (restricted
		&& (!GetFileInformationByHandle (file, &after) || after.nNumberOfLinks != 1 || after.nFileSizeHigh
			|| after.nFileSizeLow != count || after.dwFileAttributes != info.dwFileAttributes
			|| CompareFileTime (&info.ftLastWriteTime, &after.ftLastWriteTime) != 0 || !IsPrivateLeaseInput (file)))
		invalid ();
#else
	// O_NOFOLLOW and O_NONBLOCK avoid symlinks and FIFO blocking
	// before the regular-file check; the pre-read fstat enforces
	// one link, owner root/self and no group/world mode bits. The
	// post-read fstat detects truncation or link changes during
	// the read.
	detail::PrivateInputDirectory directory;
	directory.Reset (::open (i2p::fs::GetDataDir ().c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
	if (directory.value < 0) invalid ();
	for (const auto component : parts.directories)
	{
		const int next = detail::OpenPrivateInputDirectory (directory.value, component);
		if (next < 0) invalid ();
		directory.Reset (next);
	}
	const std::string leafName (parts.leaf);
	int fileFlags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
#ifdef O_NOCTTY
	fileFlags |= O_NOCTTY;
#endif
	const int file = ::openat (directory.value, leafName.c_str (), fileFlags);
	if (file < 0 && errno == ENOENT && destinationKeys) return consume (i2p::data::DESTINATION_KEY_ABSENT);
	if (file < 0 && errno == ENOENT && sybilBlocklist) return consume (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT);
	if (file < 0) invalid ();
	auto closeFile = i2p::modern::ScopeExit ([file] { close (file); });
	struct stat info { };
	if (fstat (file, &info) || !S_ISREG (info.st_mode) || info.st_nlink != 1
		|| (info.st_uid != geteuid () && info.st_uid != 0) || (info.st_mode & 0077) || info.st_size <= 0
		|| info.st_size > static_cast<off_t> (limit)
		|| (destinationKeys && !i2p::data::ValidDestinationKeyRecord (selector, static_cast<size_t> (info.st_size))))
		invalid ();
	while (used < records.size ())
	{
		const auto count = read (file, records.data () + used, records.size () - used);
		if (count < 0 && errno == EINTR) continue;
		if (count < 0) invalid ();
		if (!count) break;
		used += static_cast<size_t> (count);
	}
	struct stat after { };
	if (used != static_cast<size_t> (info.st_size) || fstat (file, &after) || after.st_size != info.st_size
		|| after.st_nlink != 1 || after.st_uid != info.st_uid || after.st_mode != info.st_mode
#ifdef __APPLE__
		|| after.st_mtimespec.tv_sec != info.st_mtimespec.tv_sec || after.st_mtimespec.tv_nsec != info.st_mtimespec.tv_nsec
		|| after.st_ctimespec.tv_sec != info.st_ctimespec.tv_sec || after.st_ctimespec.tv_nsec != info.st_ctimespec.tv_nsec
#else
		|| after.st_mtim.tv_sec != info.st_mtim.tv_sec || after.st_mtim.tv_nsec != info.st_mtim.tv_nsec
		|| after.st_ctim.tv_sec != info.st_ctim.tv_sec || after.st_ctim.tv_nsec != info.st_ctim.tv_nsec
#endif
	)
		invalid ();
#endif
	if (sybilBlocklist && used == i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT.size ()
		&& std::equal (records.data (), records.data () + used, i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT.begin ()))
		invalid ();
	return consume (std::string_view (records.data (), used));
}
}
#endif
