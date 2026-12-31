/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: transport-independent router persistence dispatch.
 */
#include "PersistentStorage.h"
#include <algorithm>
#include <filesystem>
#include "Config.h"
#include "FS.h"
#include "Log.h"
#include "Modern.h"
#include "Tag.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <openssl/crypto.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include "PrivateFilePublication.h"
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace i2p::data
{
namespace
{
	std::mutex writerMutex;
	RouterPersistenceWriter installedWriter;
	RouterPersistenceReader installedReader;

	// An explicitly installed (worker) backend. While it is empty the
	// direct data-directory backend is the effective writer, but only as
	// long as privsep.artifacts is disabled.
	std::mutex artifactMutex;
	ArtifactWriter installedArtifactWriter;
	ArtifactRemover installedArtifactRemover;
	PrivateInputReader installedPrivateReader;
	ArtifactLister installedArtifactLister;

	// Per-kind error throttling: at most one line per minute for a kind so
	// a failing worker cannot turn a persistence pass into unbounded log
	// output.
	constexpr uint64_t ARTIFACT_LOG_INTERVAL_MS = 60 * 1000;
	std::array<std::atomic<uint64_t>, 17> artifactLogNotBefore { };

	uint64_t SteadyMilliseconds ()
	{
		return static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::milliseconds> (
			std::chrono::steady_clock::now ().time_since_epoch ())
				.count ());
	}

	size_t ArtifactSlot (StorageArtifact kind)
	{
		switch (kind)
		{
		case StorageArtifact::RouterInfoCache: return 0;
		case StorageArtifact::PeerProfile: return 1;
		case StorageArtifact::DestinationKeys: return 2;
		case StorageArtifact::GarlicTags: return 3;
		case StorageArtifact::AddressIdentity: return 4;
		case StorageArtifact::AddressBookState: return 5;
		case StorageArtifact::AddressEtag: return 6;
		case StorageArtifact::Subscriptions: return 7;
		case StorageArtifact::NetworkPlan: return 8;
		case StorageArtifact::TunnelProfile: return 9;
		case StorageArtifact::TunnelIdentity: return 10;
		case StorageArtifact::TrafficArchive: return 11;
		case StorageArtifact::FamilyReference: return 12;
		case StorageArtifact::I2PControlCredential: return 13;
		case StorageArtifact::SybilBlocklist: return 14;
		case StorageArtifact::SybilReport: return 15;
		case StorageArtifact::BlindCacheFile: return 16;
		}
		return 0;
	}

	bool IsKnownArtifact (StorageArtifact kind)
	{
		switch (kind)
		{
		case StorageArtifact::RouterInfoCache:
		case StorageArtifact::PeerProfile:
		case StorageArtifact::GarlicTags:
		case StorageArtifact::AddressIdentity:
		case StorageArtifact::AddressBookState:
		case StorageArtifact::AddressEtag:
		case StorageArtifact::TunnelProfile:
		case StorageArtifact::TunnelIdentity:
		case StorageArtifact::FamilyReference:
		case StorageArtifact::TrafficArchive:
		case StorageArtifact::NetworkPlan:
		case StorageArtifact::Subscriptions:
		case StorageArtifact::I2PControlCredential:
		case StorageArtifact::SybilBlocklist:
		case StorageArtifact::SybilReport:
		case StorageArtifact::BlindCacheFile:
		case StorageArtifact::DestinationKeys: return true;
		}
		return false;
	}

	void LogArtifactError (StorageArtifact kind, std::string_view message)
	{
		const auto slot = ArtifactSlot (kind);
		const auto now = SteadyMilliseconds ();
		auto notBefore = artifactLogNotBefore[slot].load (std::memory_order_relaxed);
		while (now >= notBefore)
		{
			if (artifactLogNotBefore[slot].compare_exchange_weak (
					notBefore, now + ARTIFACT_LOG_INTERVAL_MS, std::memory_order_relaxed))
			{
				const char * token = StorageArtifactName (kind);
				if (!token) token = "unknown";
				// Leaf names can contain stable identities or account handles.
				LogPrint (eLogError, "Storage: ", token, " ", message);
				return;
			}
		}
	}

	bool IsCanonicalIdentityHashBase64 (std::string_view identBase64)
	{
		Tag<32> hash;
		if (hash.FromBase64 (identBase64) != Tag<32>::len) return false;
		return std::string_view (hash.ToBase64 ()) == identBase64;
	}

	bool IsCanonicalIdentityHashBase32 (std::string_view identBase32)
	{
		Tag<32> hash;
		if (hash.FromBase32 (identBase32) != Tag<32>::len) return false;
		return std::string_view (hash.ToBase32 ()) == identBase32;
	}

	// "&lt;52-character lowercase base32 identity&gt;.&lt;decimal
	// CryptoKeyType&gt;". ElGamal is type 0, so zero is a valid key type;
	// leading zeros are not canonical and are rejected.
	bool IsCanonicalDestinationKeyName (std::string_view name)
	{
		const auto separator = name.find ('.');
		if (separator == std::string_view::npos) return false;
		if (name.find ('.', separator + 1) != std::string_view::npos) return false;
		if (!IsCanonicalIdentityHashBase32 (name.substr (0, separator))) return false;
		const auto keyType = name.substr (separator + 1);
		if (keyType.empty () || keyType.size () > 5) return false;
		uint32_t value = 0;
		for (const char digit : keyType)
		{
			if (digit < '0' || digit > '9') return false;
			value = value * 10 + static_cast<uint32_t> (digit - '0');
		}
		if (value > 0xFFFF) return false;
		const auto canonical = std::to_string (value);
		return keyType == std::string_view (canonical);
	}

#ifndef _WIN32
	struct DirectDirectoryFd
	{
		int value = -1;
		DirectDirectoryFd () = default;
		explicit DirectDirectoryFd (int fd)
			: value (fd)
		{
		}
		DirectDirectoryFd (const DirectDirectoryFd &) = delete;
		DirectDirectoryFd & operator= (const DirectDirectoryFd &) = delete;
		~DirectDirectoryFd ()
		{
			if (value >= 0) ::close (value);
		}
		int Release ()
		{
			const int fd = value;
			value = -1;
			return fd;
		}
	};

	enum class DirectDirectoryState : uint8_t
	{
		Ok = 0,
		Missing,
		Invalid
	};

	DirectDirectoryState OpenDirectChildDirectory (
		int parent, std::string_view child, bool create, bool ownerOnly, bool allowRootOwner, int & opened)
	{
		opened = -1;
		if (child.empty () || child == "." || child == ".." || child.find ('/') != std::string_view::npos
			|| child.find ('\0') != std::string_view::npos)
			return DirectDirectoryState::Invalid;
		const std::string name (child);
		struct stat named { };
		if (::fstatat (parent, name.c_str (), &named, AT_SYMLINK_NOFOLLOW) != 0)
		{
			if (errno != ENOENT) return DirectDirectoryState::Invalid;
			if (!create) return DirectDirectoryState::Missing;
			if (::mkdirat (parent, name.c_str (), 0700) != 0) return DirectDirectoryState::Invalid;
			if (::fstatat (parent, name.c_str (), &named, AT_SYMLINK_NOFOLLOW) != 0)
				return DirectDirectoryState::Invalid;
		}
		if (!S_ISDIR (named.st_mode)) return DirectDirectoryState::Invalid;
		DirectDirectoryFd fd { ::openat (parent, name.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) };
		if (fd.value < 0) return DirectDirectoryState::Invalid;
		struct stat actual { };
		if (::fstat (fd.value, &actual) != 0 || !S_ISDIR (actual.st_mode) || actual.st_dev != named.st_dev
			|| actual.st_ino != named.st_ino)
			return DirectDirectoryState::Invalid;
		if (allowRootOwner)
		{
			if (actual.st_uid != ::geteuid () && actual.st_uid != 0) return DirectDirectoryState::Invalid;
		}
		else if (actual.st_uid != ::geteuid ())
			return DirectDirectoryState::Invalid;
		if (ownerOnly)
		{
			if ((actual.st_mode & 0077) != 0) return DirectDirectoryState::Invalid;
		}
		else if ((actual.st_mode & 0022) != 0)
			return DirectDirectoryState::Invalid;
		opened = fd.Release ();
		return DirectDirectoryState::Ok;
	}

	DirectDirectoryState OpenDirectSybilDirectory (
		StorageArtifact kind, bool create, bool ownerOnly, bool allowRootOwner, int & opened)
	{
		opened = -1;
		DirectDirectoryFd root { ::open (i2p::fs::GetDataDir ().c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC) };
		if (root.value < 0) return DirectDirectoryState::Invalid;
		int base = -1;
		const auto baseState
			= OpenDirectChildDirectory (root.value, SYBIL_STORAGE_DIR, create, ownerOnly, allowRootOwner, base);
		if (baseState != DirectDirectoryState::Ok) return baseState;
		DirectDirectoryFd baseFd { base };
		if (kind == StorageArtifact::SybilReport || create)
		{
			int results = -1;
			const auto subState = OpenDirectChildDirectory (
				base, SYBIL_STORAGE_REPORT_SUBDIR, create, ownerOnly, allowRootOwner, results);
			if (subState != DirectDirectoryState::Ok) return subState;
			if (kind == StorageArtifact::SybilReport)
			{
				opened = results;
				return DirectDirectoryState::Ok;
			}
			::close (results);
		}
		opened = baseFd.Release ();
		return DirectDirectoryState::Ok;
	}
#else
	// Protected owner/SYSTEM DACL with object and container inheritance,
	// matching IsPrivateDirectoryInput() when existing directories are validated.
	bool BuildPrivateDirectorySecurity (PSECURITY_DESCRIPTOR & descriptor)
	{
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
		auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
		std::vector<BYTE> bytes (size);
		if (!GetTokenInformation (token, TokenUser, bytes.data (), size, &size)) return false;
		const auto user = reinterpret_cast<TOKEN_USER *> (bytes.data ())->User.Sid;
		LPWSTR sid = nullptr;
		if (!ConvertSidToStringSidW (user, &sid)) return false;
		auto releaseSid = i2p::modern::ScopeExit ([&] { LocalFree (sid); });
		const std::wstring sddl
			= L"O:" + std::wstring (sid) + L"D:P(A;OICI;FA;;;" + sid + L")(A;OICI;FA;;;SY)";
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
			return false;
		BOOL present = FALSE, defaulted = FALSE;
		PACL acl = nullptr;
		PSID owner = nullptr;
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		const bool valid = GetSecurityDescriptorOwner (descriptor, &owner, &defaulted) && owner && EqualSid (owner, user)
			&& GetSecurityDescriptorDacl (descriptor, &present, &acl, &defaulted) && present && acl
			&& GetSecurityDescriptorControl (descriptor, &control, &revision) && (control & SE_DACL_PROTECTED);
		if (!valid)
		{
			LocalFree (descriptor);
			descriptor = nullptr;
		}
		return valid;
	}

	bool ValidateWindowsPrivateDirectory (
		const std::filesystem::path & path, bool create, bool & missing, bool requirePrivate = false)
	{
		missing = false;
		DWORD attributes = GetFileAttributesW (path.c_str ());
		if (attributes == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD error = GetLastError ();
			if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
			if (!create)
			{
				missing = true;
				return false;
			}
			if (requirePrivate)
			{
				PSECURITY_DESCRIPTOR descriptor = nullptr;
				if (!BuildPrivateDirectorySecurity (descriptor)) return false;
				auto release = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
				SECURITY_ATTRIBUTES security { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
				if (!CreateDirectoryW (path.c_str (), &security) && GetLastError () != ERROR_ALREADY_EXISTS)
					return false;
			}
			else if (!CreateDirectoryW (path.c_str (), nullptr) && GetLastError () != ERROR_ALREADY_EXISTS)
				return false;
			attributes = GetFileAttributesW (path.c_str ());
			if (attributes == INVALID_FILE_ATTRIBUTES) return false;
		}
		if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
		const DWORD access = FILE_READ_ATTRIBUTES | (requirePrivate ? READ_CONTROL : 0);
		const HANDLE handle
			= CreateFileW (path.c_str (), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (handle == INVALID_HANDLE_VALUE) return false;
		auto closeHandle = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
		BY_HANDLE_FILE_INFORMATION info { };
		const bool valid = GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
			&& (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
			&& (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0
			&& (!requirePrivate || i2p::fs::IsPrivateDirectoryInput (handle));
		return valid;
	}

	bool OpenDirectSybilDirectory (StorageArtifact kind, bool create, std::filesystem::path & base, bool & missing)
	{
		missing = false;
		base = std::filesystem::path (i2p::fs::GetDataDir ()) / std::filesystem::path (std::string (SYBIL_STORAGE_DIR));
		if (!ValidateWindowsPrivateDirectory (base, create, missing, true)) return false;
		if (kind == StorageArtifact::SybilReport || create)
		{
			const auto results = base / std::filesystem::path (std::string (SYBIL_STORAGE_REPORT_SUBDIR));
			if (!ValidateWindowsPrivateDirectory (results, create, missing, true)) return false;
			if (kind == StorageArtifact::SybilReport) base = results;
		}
		return true;
	}
#endif

	bool DirectListSybilReports (std::vector<uint64_t> & epochs, bool & truncated)
	{
		epochs.clear ();
		truncated = false;
		if (!i2p::fs::HasDataDirectoryName ()) return false;
#ifndef _WIN32
		int results = -1;
		const auto state = OpenDirectSybilDirectory (StorageArtifact::SybilReport, false, false, true, results);
		if (state == DirectDirectoryState::Missing) return true;
		if (state != DirectDirectoryState::Ok) return false;
		DirectDirectoryFd directory { results };
		DIR * dir = ::fdopendir (directory.value);
		if (!dir) return false;
		const int dirFd = directory.Release ();
		auto closeDir = i2p::modern::ScopeExit ([dir] () noexcept { ::closedir (dir); });
		size_t scanned = 0;
		bool scanTruncated = false;
		std::vector<uint64_t> found;
		while (true)
		{
			errno = 0;
			const auto * entry = ::readdir (dir);
			if (!entry)
			{
				if (errno != 0) return false;
				break;
			}
			if (std::strcmp (entry->d_name, ".") == 0 || std::strcmp (entry->d_name, "..") == 0) continue;
			if (scanned >= SYBIL_STORAGE_REPORT_SCAN_LIMIT)
			{
				scanTruncated = true;
				break;
			}
			++scanned;
			const auto epoch = ParseSybilStorageReportEpoch (std::string_view (entry->d_name));
			if (!epoch) continue;
			struct stat status { };
			if (::fstatat (dirFd, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) continue;
			if (!S_ISREG (status.st_mode) || status.st_nlink != 1
				|| (status.st_uid != ::geteuid () && status.st_uid != 0) || (status.st_mode & 0077)
				|| status.st_size <= 0 || status.st_size > static_cast<off_t> (SYBIL_STORAGE_REPORT_MAX))
				continue;
			found.push_back (*epoch);
		}
#else
		std::filesystem::path base;
		bool missing = false;
		if (!OpenDirectSybilDirectory (StorageArtifact::SybilReport, false, base, missing)) return missing;
		const auto pattern = base / std::filesystem::path (L"*");
		WIN32_FIND_DATAW data { };
		const HANDLE find = FindFirstFileW (pattern.c_str (), &data);
		if (find == INVALID_HANDLE_VALUE) return GetLastError () == ERROR_FILE_NOT_FOUND;
		auto closeFind = i2p::modern::ScopeExit ([find] () noexcept { FindClose (find); });
		size_t scanned = 0;
		bool scanTruncated = false;
		std::vector<uint64_t> found;
		bool more = true;
		while (more)
		{
			const std::wstring_view wide (data.cFileName);
			if (wide != L"." && wide != L"..")
			{
				if (scanned >= SYBIL_STORAGE_REPORT_SCAN_LIMIT)
				{
					scanTruncated = true;
					break;
				}
				++scanned;
				std::string leaf;
				leaf.reserve (wide.size ());
				bool ascii = true;
				for (const wchar_t ch : wide)
				{
					if (ch > 0x7f)
					{
						ascii = false;
						break;
					}
					leaf.push_back (static_cast<char> (ch));
				}
				std::optional<uint64_t> epoch;
				if (ascii) epoch = ParseSybilStorageReportEpoch (leaf);
				if (epoch)
				{
					const auto full = base / std::filesystem::path (leaf);
					const HANDLE file = CreateFileW (full.c_str (), FILE_READ_ATTRIBUTES,
						FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
						FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
					if (file != INVALID_HANDLE_VALUE)
					{
						BY_HANDLE_FILE_INFORMATION info { };
						const bool valid = GetFileType (file) == FILE_TYPE_DISK
							&& GetFileInformationByHandle (file, &info)
							&& (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0
							&& info.nNumberOfLinks == 1 && !info.nFileSizeHigh && info.nFileSizeLow > 0
							&& info.nFileSizeLow <= static_cast<DWORD> (SYBIL_STORAGE_REPORT_MAX);
						CloseHandle (file);
						if (valid) found.push_back (*epoch);
					}
				}
			}
			more = FindNextFileW (find, &data) != 0;
			if (!more && GetLastError () != ERROR_NO_MORE_FILES) return false;
		}
#endif
		std::sort (found.begin (), found.end (), std::greater<uint64_t> ());
		found.erase (std::unique (found.begin (), found.end ()), found.end ());
		if (found.size () > SYBIL_STORAGE_REPORT_LIST_LIMIT)
		{
			found.resize (SYBIL_STORAGE_REPORT_LIST_LIMIT);
			truncated = true;
		}
		if (scanTruncated) truncated = true;
		epochs = std::move (found);
		return true;
	}

	// The direct backend resolves the same paths the storage classes used
	// before the worker existed: the shard is the leading alphabet
	// character of the canonical name.
	std::string DirectArtifactPath (StorageArtifact kind, std::string_view name)
	{
		const std::string encoded (name);
		switch (kind)
		{
		case StorageArtifact::RouterInfoCache:
			return i2p::fs::DataDirPath ("netDb", std::string ("r") + encoded[0], "routerInfo-" + encoded + ".dat");
		case StorageArtifact::PeerProfile:
			return i2p::fs::DataDirPath ("peerProfiles", std::string ("p") + encoded[0], "profile-" + encoded + ".txt");
		case StorageArtifact::GarlicTags: return i2p::fs::DataDirPath ("tags", encoded + ".tags");
		case StorageArtifact::AddressIdentity:
			return i2p::fs::DataDirPath ("addressbook", std::string ("b") + encoded[0], encoded + ".b32");
		case StorageArtifact::AddressBookState: return i2p::fs::DataDirPath ("addressbook", encoded);
		case StorageArtifact::AddressEtag: return i2p::fs::DataDirPath ("addressbook", "etags", encoded + ".txt");
		case StorageArtifact::TunnelProfile:
		case StorageArtifact::TunnelIdentity:
		case StorageArtifact::FamilyReference:
		case StorageArtifact::TrafficArchive:
		case StorageArtifact::NetworkPlan:
		case StorageArtifact::Subscriptions:
		case StorageArtifact::I2PControlCredential:
		case StorageArtifact::BlindCacheFile: return i2p::fs::DataDirPath (encoded);
		case StorageArtifact::SybilBlocklist: return i2p::fs::DataDirPath (SYBIL_STORAGE_DIR, encoded);
		case StorageArtifact::SybilReport:
			return i2p::fs::DataDirPath (SYBIL_STORAGE_DIR, SYBIL_STORAGE_REPORT_SUBDIR, encoded);
		case StorageArtifact::DestinationKeys: return i2p::fs::DataDirPath ("destinations", encoded + ".dat");
		}
		return { };
	}

	// Check every cache directory below the trusted data root. A
	// shard's parent can be redirected even when the shard and leaf
	// look ordinary. Missing entries remain idempotent for removal.
	bool SafeCacheTarget (StorageArtifact kind, const std::string & path)
	{
		// Expanding an unset data root would address a top-level
		// system directory. Check before any artifact-specific access.
		if (!i2p::fs::HasDataDirectoryName ()) return false;
		const bool nested = kind == StorageArtifact::RouterInfoCache || kind == StorageArtifact::PeerProfile
			|| kind == StorageArtifact::AddressIdentity || kind == StorageArtifact::AddressEtag;
		if (!nested && kind != StorageArtifact::AddressBookState && kind != StorageArtifact::GarlicTags)
			return true;
		using Type = std::filesystem::file_type;
		const std::filesystem::path target (path);
		const auto parent = target.parent_path ();
		if (nested)
		{
			const auto root = i2p::fs::StorageEntryType (parent.parent_path ());
			if (root == Type::not_found) return true;
			if (root != Type::directory) return false;
		}
		const auto directory = i2p::fs::StorageEntryType (parent);
		if (directory == Type::not_found) return true;
		if (directory != Type::directory) return false;
		const auto type = i2p::fs::StorageEntryType (target);
		if (type == Type::not_found) return true;
#ifndef _WIN32
		// POSIX address book publication replaces the final link itself
		// with renameat. No parent link is allowed. RemoveRegularFile
		// independently refuses to unlink a symlink.
		if (type == Type::symlink && (kind == StorageArtifact::AddressBookState
				|| kind == StorageArtifact::AddressIdentity || kind == StorageArtifact::AddressEtag))
			return true;
#endif
		std::error_code error;
		return type == Type::regular && std::filesystem::hard_link_count (target, error) == 1 && !error;
	}

	bool DirectWriteArtifact (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
	{
		const auto path = DirectArtifactPath (kind, name);
		if (!SafeCacheTarget (kind, path)) return false;
		if (kind == StorageArtifact::SybilBlocklist || kind == StorageArtifact::SybilReport)
		{
#ifndef _WIN32
			int parent = -1;
			const auto state = OpenDirectSybilDirectory (kind, true, true, false, parent);
			if (state != DirectDirectoryState::Ok) return false;
			::close (parent);
#else
			std::filesystem::path base;
			bool missing = false;
			if (!OpenDirectSybilDirectory (kind, true, base, missing)) return false;
#endif
		}
		const std::string_view contents (
			bytes.empty () ? "" : reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
		if (RequiresNewArtifact (kind)) return i2p::fs::AtomicCreatePrivate (path, contents);
		if (kind == StorageArtifact::I2PControlCredential
			|| kind == StorageArtifact::BlindCacheFile || UsesArtifactChunks (kind))
			return i2p::fs::AtomicWritePrivate (path, contents);
		return i2p::fs::AtomicWrite (path, contents);
	}

	bool DirectRemoveArtifact (StorageArtifact kind, std::string_view name)
	{
		const auto path = DirectArtifactPath (kind, name);
		if (!SafeCacheTarget (kind, path)) return false;
		if (kind == StorageArtifact::DestinationKeys)
		{
			// A separately authorized removal must use the same validated
			// directory as creation, even when a leaf is already absent.
#ifndef _WIN32
			DirectDirectoryFd root { ::open (i2p::fs::GetDataDir ().c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC) };
			if (root.value < 0) return false;
			DirectDirectoryFd child;
			const auto state = OpenDirectChildDirectory (root.value, "destinations", false, false, true, child.value);
			if (state != DirectDirectoryState::Ok) return state == DirectDirectoryState::Missing;
			const auto leaf = std::string (name) + ".dat";
			struct stat status { };
			if (::fstatat (child.value, leaf.c_str (), &status, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
			if (!S_ISREG (status.st_mode) || status.st_nlink != 1 || status.st_uid != ::geteuid ()
				|| (status.st_mode & 0077))
				return false;
			return ::unlinkat (child.value, leaf.c_str (), 0) == 0
				&& i2p::fs::SyncDirectory (child.value);
#else
			const std::filesystem::path target (path);
			const auto parent = target.parent_path ();
			bool missing = false;
			if (!ValidateWindowsPrivateDirectory (parent, false, missing)) return missing;
			i2p::fs::detail::WindowsPrivateDirectory directory;
			if (!directory.Open (parent)) return false;
			const auto file = CreateFileW (target.c_str (), DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES,
				FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE) return GetLastError () == ERROR_FILE_NOT_FOUND;
			auto closeFile = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
			BY_HANDLE_FILE_INFORMATION info { };
			if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
				|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| info.nNumberOfLinks != 1 || !i2p::fs::IsPrivateLeaseInput (file))
				return false;
			FILE_DISPOSITION_INFO removal { TRUE };
			return SetFileInformationByHandle (file, FileDispositionInfo, &removal, sizeof (removal)) != FALSE;
#endif
		}
		if (kind == StorageArtifact::SybilBlocklist || kind == StorageArtifact::SybilReport)
		{
			const std::string leaf = kind == StorageArtifact::SybilBlocklist
				? std::string (SYBIL_STORAGE_BLOCKLIST_LEAF)
				: std::string (name);
#ifndef _WIN32
			int directory = -1;
			const auto state = OpenDirectSybilDirectory (kind, false, true, false, directory);
			if (state == DirectDirectoryState::Missing) return true;
			if (state != DirectDirectoryState::Ok) return false;
			DirectDirectoryFd guard { directory };
			struct stat status { };
			if (::fstatat (directory, leaf.c_str (), &status, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
			if (!S_ISREG (status.st_mode) || status.st_nlink != 1 || status.st_uid != ::geteuid ()
				|| (status.st_mode & 0077) != 0)
				return false;
			if (::unlinkat (directory, leaf.c_str (), 0) != 0) return false;
			return i2p::fs::SyncDirectory (directory);
#else
			std::filesystem::path base;
			bool missing = false;
			if (!OpenDirectSybilDirectory (kind, false, base, missing)) return missing;
			const auto target = base / std::filesystem::path (leaf);
			std::error_code ec;
			const auto status = std::filesystem::symlink_status (target, ec);
			if (status.type () == std::filesystem::file_type::not_found) return true;
			if (ec || !std::filesystem::is_regular_file (status)
				|| std::filesystem::hard_link_count (target, ec) != std::uintmax_t { 1 } || ec)
				return false;
			const HANDLE file = CreateFileW (target.c_str (), DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES,
				FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE) return false;
			auto closeFile = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
			BY_HANDLE_FILE_INFORMATION info { };
			if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
				|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| info.nNumberOfLinks != 1 || !i2p::fs::IsPrivateLeaseInput (file))
				return false;
			FILE_DISPOSITION_INFO removal { TRUE };
			return SetFileInformationByHandle (file, FileDispositionInfo, &removal, sizeof (removal)) != FALSE;
#endif
		}
		// Missing is idempotent. A failed inspection or a redirected
		// leaf must reach the caller's throttled artifact diagnostic.
		return i2p::fs::RemoveRegularFile (path) != i2p::fs::FileRemoval::Error;
	}
}
const char * RouterPersistentFileName (RouterPersistentFile file)
{
	switch (file)
	{
	case RouterPersistentFile::RouterKeys: return "router.keys";
	case RouterPersistentFile::RouterInfo: return "router.info";
	case RouterPersistentFile::NTCP2Keys: return "ntcp2.keys";
	case RouterPersistentFile::SSU2Keys: return "ssu2.keys";
	}
	return nullptr;
}
void InstallRouterPersistenceReader (RouterPersistenceReader reader)
{
	std::lock_guard lock (writerMutex);
	installedReader = std::move (reader);
}
RouterPersistenceReader GetRouterPersistenceReader ()
{
	std::lock_guard lock (writerMutex);
	return installedReader;
}
void InstallRouterPersistenceWriter (RouterPersistenceWriter writer)
{
	std::lock_guard lock (writerMutex);
	installedWriter = std::move (writer);
}
bool HasRouterPersistenceWriter ()
{
	std::lock_guard lock (writerMutex);
	return static_cast<bool> (installedWriter);
}
bool WriteRouterPersistentFile (RouterPersistentFile file, std::span<const uint8_t> bytes)
{
	const auto name = RouterPersistentFileName (file);
	if (!name || bytes.empty () || bytes.size () > 32768) return false;
	RouterPersistenceWriter writer;
	{
		std::lock_guard lock (writerMutex);
		writer = installedWriter;
		if (!writer && installedReader) return false;
	}
	if (writer) return writer (file, bytes);
	bool required = false;
	i2p::config::GetOption ("privsep.routerstorage", required);
	if (required || !i2p::fs::HasDataDirectoryName ()) return false;
	return i2p::fs::AtomicWritePrivate (
		i2p::fs::DataDirPath (name), std::string_view (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()));
}
const char * StorageArtifactName (StorageArtifact kind)
{
	switch (kind)
	{
	case StorageArtifact::RouterInfoCache: return "routerInfo";
	case StorageArtifact::PeerProfile: return "peerProfile";
	case StorageArtifact::DestinationKeys: return "destinationKeys";
	case StorageArtifact::GarlicTags: return "garlicTags";
	case StorageArtifact::AddressIdentity: return "addressIdentity";
	case StorageArtifact::AddressBookState: return "addressBookState";
	case StorageArtifact::AddressEtag: return "addressEtag";
	case StorageArtifact::TunnelProfile: return "tunnel-profile";
	case StorageArtifact::TunnelIdentity: return "tunnel-identity";
	case StorageArtifact::TrafficArchive: return "traffic-archive";
	case StorageArtifact::FamilyReference: return "family-reference";
	case StorageArtifact::I2PControlCredential: return "i2pcontrol-credential";
	case StorageArtifact::SybilBlocklist: return "sybil-blocklist";
	case StorageArtifact::SybilReport: return "sybil-report";
	case StorageArtifact::BlindCacheFile: return "blind-cache";
	case StorageArtifact::NetworkPlan: return "network-plan";
	case StorageArtifact::Subscriptions: return "subscriptions";
	}
	return nullptr;
}
bool IsValidArtifactName (StorageArtifact kind, std::string_view name)
{
	switch (kind)
	{
	case StorageArtifact::RouterInfoCache:
	case StorageArtifact::PeerProfile: return IsCanonicalIdentityHashBase64 (name);
	case StorageArtifact::DestinationKeys: return IsCanonicalDestinationKeyName (name);
	case StorageArtifact::GarlicTags:
	case StorageArtifact::AddressIdentity:
	case StorageArtifact::AddressEtag: return name.size () == 52 && IsCanonicalIdentityHashBase32 (name);
	case StorageArtifact::TunnelProfile:
	case StorageArtifact::TunnelIdentity: return IsManagedLeaf (kind, name);
	case StorageArtifact::FamilyReference: return name == FAMILY_REFERENCE_LEAF;
	case StorageArtifact::TrafficArchive: return name == TRAFFIC_ARCHIVE_LEAF;
	case StorageArtifact::I2PControlCredential: return name == I2P_CONTROL_CREDENTIAL_LEAF;
	case StorageArtifact::BlindCacheFile: return name == BLIND_CACHE_STORAGE_LEAF;
	case StorageArtifact::SybilBlocklist: return name == SYBIL_STORAGE_BLOCKLIST_LEAF;
	case StorageArtifact::SybilReport: return IsCanonicalSybilStorageReportName (name);
	case StorageArtifact::NetworkPlan: return name == "network-plan-v1";
	case StorageArtifact::Subscriptions: return name == "subscriptions.txt";
	case StorageArtifact::AddressBookState: return IsAddressBookState (name);
	}
	return false;
}
bool AreArtifactWritesDelegated ()
{
	bool delegated = false;
	i2p::config::GetOption ("privsep.artifacts", delegated);
	return delegated;
}
std::optional<size_t> ReadDelegatedInput (std::string_view name, std::span<char> output)
{
	PrivateInputReader reader;
	{
		std::lock_guard lock (artifactMutex);
		reader = installedPrivateReader;
		if (!reader && (installedArtifactWriter || installedArtifactRemover || installedArtifactLister)) return 0;
	}
	if (!reader)
	{
		if (AreArtifactWritesDelegated ()) return 0;
		return std::nullopt;
	}
	const auto policy = ClassifyPrivateInput (name);
	if (!policy.kind || output.empty () || output.size () > policy.limit) return 0;
	size_t count;
	try
	{
		count = reader (name, output);
	}
	catch (const std::runtime_error &)
	{
		// A failed delegated read must never authorize a direct retry.
		return 0;
	}
	if (!count || count > output.size ()) return 0;
	if (IsDestinationKeyInput (name) && !ValidDestinationKeyRecord (name, count)
		&& std::string_view (output.data (), count) != DESTINATION_KEY_ABSENT)
		return 0;
	return count;
}
BlindCacheStorageReadStatus ReadBlindCacheStorage (std::vector<uint8_t> & bytes)
{
	if (!bytes.empty ()) OPENSSL_cleanse (bytes.data (), bytes.size ());
	bytes.clear ();
	std::vector<char> scratch (BLIND_CACHE_STORAGE_MAX + 1);
	auto wipe = i2p::modern::ScopeExit ([&scratch] () noexcept { OPENSSL_cleanse (scratch.data (), scratch.size ()); });
	if (auto count
		= ReadDelegatedInput (BLIND_CACHE_STORAGE_SELECTOR, std::span<char> (scratch.data (), BLIND_CACHE_STORAGE_MAX)))
	{
		if (!*count || *count > BLIND_CACHE_STORAGE_MAX) return BlindCacheStorageReadStatus::Error;
		const std::string_view data (scratch.data (), *count);
		if (data == BLIND_CACHE_STORAGE_ABSENT) return BlindCacheStorageReadStatus::Absent;
		bytes.assign (scratch.begin (), scratch.begin () + *count);
		return BlindCacheStorageReadStatus::Loaded;
	}
	// Direct read only runs in direct mode: ReadDelegatedInput returned
	// nullopt. Any present delegated capability without a reader was
	// refused above.
	if (!i2p::fs::HasDataDirectoryName ()) return BlindCacheStorageReadStatus::Error;
	const std::string path = i2p::fs::DataDirPath (BLIND_CACHE_STORAGE_LEAF);
#ifndef _WIN32
	const int file = ::open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
	if (file < 0) return errno == ENOENT ? BlindCacheStorageReadStatus::Absent : BlindCacheStorageReadStatus::Error;
	auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { ::close (file); });
	struct stat before { };
	if (::fstat (file, &before) != 0 || !S_ISREG (before.st_mode) || before.st_nlink != 1
		|| (before.st_uid != ::geteuid () && before.st_uid != 0) || (before.st_mode & 0077) || before.st_size <= 0
		|| before.st_size > static_cast<off_t> (BLIND_CACHE_STORAGE_MAX))
		return BlindCacheStorageReadStatus::Error;
	size_t used = 0;
	while (used < scratch.size ())
	{
		const auto count = ::read (file, scratch.data () + used, scratch.size () - used);
		if (count < 0 && errno == EINTR) continue;
		if (count < 0) return BlindCacheStorageReadStatus::Error;
		if (count == 0) break;
		used += static_cast<size_t> (count);
	}
	if (used == 0 || used > BLIND_CACHE_STORAGE_MAX || used != static_cast<size_t> (before.st_size))
		return BlindCacheStorageReadStatus::Error;
	struct stat after { };
	if (::fstat (file, &after) != 0 || after.st_dev != before.st_dev || after.st_ino != before.st_ino
		|| after.st_size != before.st_size || after.st_nlink != 1 || (after.st_uid != ::geteuid () && after.st_uid != 0)
		|| (after.st_mode & 0077)
#ifdef __APPLE__
		|| after.st_mtimespec.tv_sec != before.st_mtimespec.tv_sec
		|| after.st_mtimespec.tv_nsec != before.st_mtimespec.tv_nsec
		|| after.st_ctimespec.tv_sec != before.st_ctimespec.tv_sec
		|| after.st_ctimespec.tv_nsec != before.st_ctimespec.tv_nsec
#else
		|| after.st_mtim.tv_sec != before.st_mtim.tv_sec || after.st_mtim.tv_nsec != before.st_mtim.tv_nsec
		|| after.st_ctim.tv_sec != before.st_ctim.tv_sec || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec
#endif
	)
		return BlindCacheStorageReadStatus::Error;
#else
	const auto widePath = std::filesystem::path (path).wstring ();
	const HANDLE file = CreateFileW (widePath.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (file == INVALID_HANDLE_VALUE)
	{
		const auto error = GetLastError ();
		return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ? BlindCacheStorageReadStatus::Absent
																				: BlindCacheStorageReadStatus::Error;
	}
	auto closeFile = i2p::modern::ScopeExit ([file] () noexcept { CloseHandle (file); });
	BY_HANDLE_FILE_INFORMATION before { };
	if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &before)
		|| (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		|| before.nNumberOfLinks != 1 || before.nFileSizeHigh || !before.nFileSizeLow
		|| before.nFileSizeLow > BLIND_CACHE_STORAGE_MAX || !i2p::fs::IsPrivateLeaseInput (file))
		return BlindCacheStorageReadStatus::Error;
	DWORD count = 0;
	if (!ReadFile (file, scratch.data (), static_cast<DWORD> (scratch.size ()), &count, nullptr) || !count
		|| count > BLIND_CACHE_STORAGE_MAX || count != before.nFileSizeLow)
		return BlindCacheStorageReadStatus::Error;
	BY_HANDLE_FILE_INFORMATION after { };
	if (!GetFileInformationByHandle (file, &after) || after.nNumberOfLinks != 1 || after.nFileSizeHigh
		|| after.nFileSizeLow != count
		|| (after.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		|| !i2p::fs::IsPrivateLeaseInput (file))
		return BlindCacheStorageReadStatus::Error;
	const size_t used = static_cast<size_t> (count);
#endif
	// A stored absence marker cannot spoof a missing leaf.
	const std::string_view data (scratch.data (), used);
	if (data == BLIND_CACHE_STORAGE_ABSENT) return BlindCacheStorageReadStatus::Error;
	bytes.assign (scratch.begin (), scratch.begin () + used);
	return BlindCacheStorageReadStatus::Loaded;
}
void InstallArtifactStorage (
	ArtifactWriter writer, ArtifactRemover remover, PrivateInputReader reader, ArtifactLister lister)
{
	std::lock_guard lock (artifactMutex);
	installedArtifactWriter = std::move (writer);
	installedArtifactRemover = std::move (remover);
	installedPrivateReader = std::move (reader);
	installedArtifactLister = std::move (lister);
}
void ClearArtifactStorage ()
{
	std::lock_guard lock (artifactMutex);
	installedArtifactWriter = nullptr;
	installedArtifactRemover = nullptr;
	installedPrivateReader = nullptr;
	installedArtifactLister = nullptr;
}
bool RequiresArtifactStorage ()
{
	{
		std::lock_guard lock (artifactMutex);
		if (installedArtifactWriter || installedArtifactRemover || installedPrivateReader || installedArtifactLister)
			return true;
	}
	return AreArtifactWritesDelegated ();
}
bool IsArtifactStorageInstalled ()
{
	std::lock_guard lock (artifactMutex);
	return static_cast<bool> (installedArtifactWriter);
}
bool WriteArtifact (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
{
	if (!IsKnownArtifact (kind) || !IsValidArtifactName (kind, name) || !ValidArtifactSize (kind, name, bytes.size ())
		|| (kind == StorageArtifact::PeerProfile && bytes.size () == PROFILE_CACHE_ABSENT.size ()
			&& !std::memcmp (bytes.data (), PROFILE_CACHE_ABSENT.data (), bytes.size ())))
	{
		LogArtifactError (kind, "rejected an invalid artifact request");
		return false;
	}
	ArtifactWriter writer;
	{
		std::lock_guard lock (artifactMutex);
		writer = installedArtifactWriter;
		if (!writer && (installedArtifactRemover || installedPrivateReader || installedArtifactLister)) return false;
	}
	if (writer)
	{
		// The installed writer is the only authority for a delegated
		// artifact. A failure is reported to the caller and never retried on
		// disk.
		try
		{
			if (writer (kind, name, bytes)) return true;
		}
		catch (const std::runtime_error &)
		{
			// A worker can lose its channel after accepting the request.
		}
		LogArtifactError (kind, "writer failed");
		return false;
	}
	if (!IsDirectArtifactFallbackAllowed (AreArtifactWritesDelegated ()))
	{
		// privsep.artifacts is enabled but the worker is unavailable: fail
		// closed instead of writing through a path the worker owns.
		LogArtifactError (kind, "has no installed writer, refusing a direct write");
		return false;
	}
	try
	{
		if (DirectWriteArtifact (kind, name, bytes)) return true;
	}
	catch (const std::system_error &)
	{
		// Native path conversion can fail before the first file operation.
	}
	LogArtifactError (kind, "direct write failed");
	return false;
}
bool RemoveArtifact (StorageArtifact kind, std::string_view name)
{
	if (IsManagedArtifact (kind) || !IsKnownArtifact (kind) || !IsValidArtifactName (kind, name))
	{
		LogArtifactError (kind, "rejected an invalid artifact request");
		return false;
	}
	ArtifactWriter writer;
	ArtifactRemover remover;
	{
		std::lock_guard lock (artifactMutex);
		writer = installedArtifactWriter;
		remover = installedArtifactRemover;
		if (!remover && (installedPrivateReader || installedArtifactLister)) return false;
	}
	if (remover)
	{
		try
		{
			if (remover (kind, name)) return true;
		}
		catch (const std::runtime_error &)
		{
			// An uncertain outcome stays with the original authority.
		}
		LogArtifactError (kind, "remover failed");
		return false;
	}
	if (writer)
	{
		// The writer owns the artifact but publishes no removal operation: an
		// installed writer must not be bypassed with a filesystem deletion.
		LogArtifactError (kind, "has no installed remover, refusing a direct removal");
		return false;
	}
	if (!IsDirectArtifactFallbackAllowed (AreArtifactWritesDelegated ()))
	{
		LogArtifactError (kind, "has no installed remover, refusing a direct removal");
		return false;
	}
	try
	{
		if (DirectRemoveArtifact (kind, name)) return true;
	}
	catch (const std::system_error &)
	{
		// Keep the same throttled diagnostic for conversion and I/O errors.
	}
	LogArtifactError (kind, "direct removal failed");
	return false;
}
bool ListSybilReports (std::vector<uint64_t> & epochs, bool & truncated)
{
	epochs.clear ();
	truncated = false;
	ArtifactLister lister;
	bool installed = false;
	{
		std::lock_guard lock (artifactMutex);
		lister = installedArtifactLister;
		installed
			= installedArtifactWriter || installedArtifactRemover || installedPrivateReader || installedArtifactLister;
	}
	bool ok = false;
	if (lister)
		ok = lister (epochs, truncated);
	else if (installed || AreArtifactWritesDelegated ())
		ok = false;
	else
		ok = DirectListSybilReports (epochs, truncated);
	if (!ok || epochs.size () > SYBIL_STORAGE_REPORT_LIST_LIMIT)
	{
		epochs.clear ();
		truncated = false;
		return false;
	}
	for (size_t i = 1; i < epochs.size (); ++i)
	{
		if (epochs[i] >= epochs[i - 1])
		{
			epochs.clear ();
			truncated = false;
			return false;
		}
	}
	return true;
}
}
