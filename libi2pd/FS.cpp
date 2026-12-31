/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: FS.
 *
 * Implements data-directory detection and filesystem helpers: Windows
 * AppData or service paths, OpenBSD /var/i2pd, Android external storage
 * and Unix home fallbacks, plus directory/file creation, rename and
 * removal. Hashed storage maps identities to sanitised leaf names and
 * walks the tree, while private key files are created owner-readable
 * and owner-writable only.
 *
 */

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <climits>
#include <cstring>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <codecvt>
#else
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "Base.h"
#include "FS.h"
#include "TunnelConfigInput.h"
#include "PrivateFilePublication.h"
#include "Log.h"
#include "Garlic.h"
#include "Modern.h"

#include <filesystem>
namespace fs_lib = std::filesystem;

namespace i2p
{
namespace fs
{
	static std::mutex g_AtomicWriteMutex;

	DataDirectoryLock::~DataDirectoryLock ()
	{
#ifdef _WIN32
		if (m_Handle && m_Handle != INVALID_HANDLE_VALUE) CloseHandle (m_Handle);
#else
		if (m_Fd >= 0) close (m_Fd);
#endif
	}

	bool DataDirectoryLock::Acquire ()
	{
		if (m_Attempted) return false;
		m_Attempted = true;
		if (!HasDataDirectoryName ()) return false;
		const fs_lib::path root (GetDataDir ());
		const auto path = root / "i2pd.lock";
#ifdef _WIN32
		std::error_code error;
		fs_lib::create_directory (root, error);
		if (error) return false;
		m_Handle = CreateFileW (path.c_str (), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		BY_HANDLE_FILE_INFORMATION info { };
		return m_Handle != INVALID_HANDLE_VALUE && GetFileType (m_Handle) == FILE_TYPE_DISK
			&& GetFileInformationByHandle (m_Handle, &info) && info.nNumberOfLinks == 1
			&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
			&& !info.nFileSizeHigh && !info.nFileSizeLow;
#else
		if (mkdir (root.c_str (), 0700) && errno != EEXIST) return false;
		int lockFlags = O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
#ifdef O_NOCTTY
		lockFlags |= O_NOCTTY;
#endif
		m_Fd = open (path.c_str (), lockFlags, 0600);
		if (m_Fd < 0) return false;
		// The daemon reserves low descriptors for startup and worker IPC.
		if (m_Fd < 6)
		{
			const int reserved = m_Fd;
			m_Fd = fcntl (reserved, F_DUPFD_CLOEXEC, 6);
			close (reserved);
			if (m_Fd < 0) return false;
		}
		struct stat st { }, named { };
		return fstat (m_Fd, &st) == 0 && S_ISREG (st.st_mode) && st.st_uid == geteuid () && st.st_nlink == 1
			&& st.st_size == 0 && flock (m_Fd, LOCK_EX | LOCK_NB) == 0 && lstat (path.c_str (), &named) == 0
			&& named.st_nlink == 1 && st.st_dev == named.st_dev && st.st_ino == named.st_ino;
#endif
	}

	static bool ValidNativePath (const fs_lib::path & path)
	{
		return !path.empty () && path.native ().find (fs_lib::path::value_type { }) == fs_lib::path::string_type::npos;
	}

	enum class RegularInput { RouterKey, TunnelKey, Cache, TunnelConfig };

	// Only configuration follows administrator-selected links and permits
	// an empty file. Missing keys and cache entries have a distinct
	// first-use meaning. Keep the two contracts separate at compile time.
	template <RegularInput Kind>
	static size_t ReadRegularFile (const fs_lib::path & path, size_t capacity, auto prepare)
	{
		constexpr bool cache = Kind == RegularInput::Cache;
		constexpr bool config = Kind == RegularInput::TunnelConfig;
		if (!ValidNativePath (path)) throw std::runtime_error ("FS: Invalid file path");
		if (config ? capacity > MAX_TUNNEL_CONFIG_BYTES : !capacity || capacity > 65536)
			throw std::invalid_argument ("FS: Invalid file capacity");
#ifdef _WIN32
		if (cache)
		{
			const auto parent = path.parent_path ();
			if ((parent.has_parent_path () && StorageEntryType (parent.parent_path ()) != fs_lib::file_type::directory)
				|| (!parent.empty () && StorageEntryType (parent) != fs_lib::file_type::directory))
				throw std::runtime_error ("FS: Invalid cache directory");
		}
		const auto handle = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			config ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (handle == INVALID_HANDLE_VALUE)
		{
			if constexpr (!config)
			{
				if (GetLastError () == ERROR_FILE_NOT_FOUND) return 0;
			}
			throw std::runtime_error ("FS: Cannot open file");
		}
		auto closeFile = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
		BY_HANDLE_FILE_INFORMATION info { };
		if (GetFileType (handle) != FILE_TYPE_DISK || !GetFileInformationByHandle (handle, &info)
			|| (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
			|| (!config && (info.nNumberOfLinks != 1 || !info.nFileSizeLow)) || info.nFileSizeHigh
			|| info.nFileSizeLow > capacity)
			throw std::runtime_error ("FS: Invalid file type, link count or size");
		const auto buffer = prepare (info.nFileSizeLow);
		DWORD received = 0;
		if (buffer.size () < info.nFileSizeLow
			|| (info.nFileSizeLow && !ReadFile (handle, buffer.data (), info.nFileSizeLow, &received, nullptr))
			|| received != info.nFileSizeLow)
			throw std::runtime_error ("FS: Incomplete file");
		BY_HANDLE_FILE_INFORMATION after { };
		if (!GetFileInformationByHandle (handle, &after) || after.nNumberOfLinks != info.nNumberOfLinks
			|| after.nFileSizeHigh
			|| after.nFileSizeLow != received || after.dwFileAttributes != info.dwFileAttributes
			|| CompareFileTime (&after.ftLastWriteTime, &info.ftLastWriteTime) != 0)
			throw std::runtime_error ("FS: File changed during read");
		return received;
#else
		// Pin each cache directory below the trusted data root.
		// Only absence at the final open permits a fresh profile.
		int store = -1, shard = -1;
		auto closeDirectories = modern::ScopeExit (
			[&]
			{
				if (shard >= 0) ::close (shard);
				if (store >= 0) ::close (store);
			});
		if (cache && path.has_parent_path ())
		{
			const auto parent = path.parent_path ();
			constexpr int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY;
			if (parent.has_parent_path () && parent.has_filename ())
			{
				store = ::open (parent.parent_path ().c_str (), flags);
				if (store < 0) throw std::runtime_error ("FS: Cannot open cache directory");
				shard = ::openat (store, parent.filename ().c_str (), flags);
			}
			else
				shard = ::open (parent.c_str (), flags);
			if (shard < 0) throw std::runtime_error ("FS: Cannot open cache shard");
		}
		int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK | (config ? 0 : O_NOFOLLOW);
#ifdef O_NOCTTY
		flags |= O_NOCTTY;
#endif
		const int fd = shard >= 0 ? ::openat (shard, path.filename ().c_str (), flags) : ::open (path.c_str (), flags);
		if (fd < 0)
		{
			if (!config && errno == ENOENT) return 0;
			throw std::runtime_error ("FS: Cannot open file");
		}
		auto closeFile = i2p::modern::ScopeExit ([fd] { close (fd); });
		struct stat info { };
		if (fstat (fd, &info) || !S_ISREG (info.st_mode)
			|| (!config && (info.st_nlink != 1 || !info.st_size))
			|| static_cast<uintmax_t> (info.st_size) > capacity)
			throw std::runtime_error ("FS: Invalid file type, link count or size");
		const auto size = static_cast<size_t> (info.st_size);
		const auto buffer = prepare (size);
		if (buffer.size () < size) throw std::runtime_error ("FS: Incomplete file");
		size_t offset = 0;
		while (offset < size)
		{
			const auto count = read (fd, buffer.data () + offset, size - offset);
			if (count < 0 && errno == EINTR) continue;
			if (count <= 0) throw std::runtime_error ("FS: Incomplete file");
			offset += static_cast<size_t> (count);
		}
		if constexpr (config)
		{
			// A virtual file can report a stable zero size and still
			// return data. It cannot authorize removal of live tunnels.
			uint8_t extra;
			ssize_t count;
			do
			{
				count = ::read (fd, &extra, 1);
			}
			while (count < 0 && errno == EINTR);
			if (count != 0) throw std::runtime_error ("FS: Incomplete tunnel configuration");
		}
		struct stat after { };
		const bool stable = !::fstat (fd, &after) && after.st_nlink == info.st_nlink && after.st_size == info.st_size
			&& after.st_mode == info.st_mode && after.st_uid == info.st_uid
#ifdef __APPLE__
			&& after.st_mtimespec.tv_sec == info.st_mtimespec.tv_sec
			&& after.st_mtimespec.tv_nsec == info.st_mtimespec.tv_nsec
			&& after.st_ctimespec.tv_sec == info.st_ctimespec.tv_sec
			&& after.st_ctimespec.tv_nsec == info.st_ctimespec.tv_nsec;
#else
			&& after.st_mtim.tv_sec == info.st_mtim.tv_sec && after.st_mtim.tv_nsec == info.st_mtim.tv_nsec
			&& after.st_ctim.tv_sec == info.st_ctim.tv_sec && after.st_ctim.tv_nsec == info.st_ctim.tv_nsec;
#endif
		if (!stable) throw std::runtime_error ("FS: File changed during read");
		return size;
#endif
	}

	TunnelConfigSnapshot ReadTunnelConfigInputs (const std::string & mainFile, const std::string & directory)
	{
		if (mainFile.find ('\0') != mainFile.npos || directory.find ('\0') != directory.npos)
			throw std::runtime_error ("FS: Invalid tunnel configuration path");
		const fs_lib::path main (mainFile), fragments (directory);
		if (!ValidNativePath (main) || !ValidNativePath (fragments))
			throw std::runtime_error ("FS: Invalid tunnel configuration path");
		auto present = [] (const fs_lib::path & path)
		{
			// symlink_status can report not_found for ENOTDIR. Only
			// absence is optional. Preserve dangling links for rejection.
			std::error_code error;
			const auto status = fs_lib::symlink_status (path, error);
			if (error && error != std::errc::no_such_file_or_directory)
				throw std::runtime_error ("FS: Cannot inspect tunnel configuration path");
			if (status.type () != fs_lib::file_type::not_found) return true;
#ifdef _WIN32
			// ERROR_PATH_NOT_FOUND can also mean a file occupies a
			// directory component. An absent data directory is valid
			// before first startup, provided its ancestor is usable.
			for (auto parent = path.parent_path (); !parent.empty (); parent = parent.parent_path ())
			{
				const auto type = StorageEntryType (parent);
				if (type != fs_lib::file_type::not_found)
				{
					if (type == fs_lib::file_type::none || !fs_lib::is_directory (parent))
						throw std::runtime_error ("FS: Invalid tunnel configuration parent");
					break;
				}
				if (parent == parent.root_path ())
					throw std::runtime_error ("FS: Missing tunnel configuration root");
			}
#endif
			return false;
		};
		TunnelConfigSnapshot snapshot;
		auto collect = [&snapshot] (const fs_lib::path & path)
		{
			// A dangling link or pipe in the selected set must not look
			// like removal of a running tunnel during reload.
			if (snapshot.files.size () >= MAX_TUNNEL_CONFIG_FILES || !fs_lib::is_regular_file (path))
				throw std::runtime_error ("FS: Invalid tunnel configuration source");
			snapshot.files.push_back ({ path, { } });
		};
		if (present (main)) collect (main);
		if (present (fragments))
		{
			const fs_lib::path suffix (".conf");
			for (const auto & entry : fs_lib::directory_iterator (fragments))
				if (entry.path ().filename ().native ().ends_with (suffix.native ())) collect (entry.path ());
		}

		for (auto & file : snapshot.files)
		{
			const auto size = ReadRegularFile<RegularInput::TunnelConfig> (file.path, snapshot.remaining,
				[&file] (size_t length)
				{
					file.bytes.resize (length);
					return file.bytes.mutable_view ();
				});
			if (file.bytes.as_string_view ().find ('\0') != std::string_view::npos)
				throw std::runtime_error ("FS: Invalid tunnel configuration text");
			snapshot.remaining -= size;
		}
		return snapshot;
	}

	size_t ReadRouterKeyFile (const fs_lib::path & path, std::span<uint8_t> buffer)
	{
		// Errors must propagate. Only an absent leaf permits first use.
		return ReadRegularFile<RegularInput::RouterKey> (path, buffer.size (), [buffer] (size_t) { return buffer; });
	}

	SecureBytes ReadTunnelKeyInput (const std::string & path)
	{
		if (path.find ('\0') != path.npos) throw std::runtime_error ("FS: Invalid tunnel key path");
		SecureBytes bytes;
		ReadRegularFile<RegularInput::TunnelKey> (path, MAX_TUNNEL_KEY_BYTES,
			[&bytes] (size_t length)
			{
				bytes.resize (length);
				return bytes.mutable_view ();
			});
		return bytes;
	}

	std::optional<size_t> ReadCacheFile (const std::string & path, std::span<uint8_t> buffer)
	{
		if (path.empty () || path.find ('\0') != path.npos || buffer.empty () || buffer.size () > 65536)
			return std::nullopt;
		try
		{
			return ReadRegularFile<RegularInput::Cache> (path, buffer.size (), [buffer] (size_t) { return buffer; });
		}
		catch (const std::runtime_error &)
		{
			return std::nullopt;
		}
	}

#ifdef _WIN32
	bool IsPrivateLeaseInput (void * file)
	{
		DWORD flags = 0;
		if (!GetVolumeInformationByHandleW (file, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
			|| !(flags & FILE_PERSISTENT_ACLS))
			return false;
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
		auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
		std::vector<BYTE> bytes (size);
		if (!GetTokenInformation (token, TokenUser, bytes.data (), size, &size)) return false;
		const auto user = reinterpret_cast<TOKEN_USER *> (bytes.data ())->User.Sid;
		PSID owner = nullptr;
		PACL acl = nullptr;
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (GetSecurityInfo (file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
				nullptr, &acl, nullptr, &descriptor)
			!= ERROR_SUCCESS)
			return false;
		auto release = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		if (!owner || !EqualSid (owner, user) || !acl || !IsValidAcl (acl)
			|| !GetSecurityDescriptorControl (descriptor, &control, &revision) || !(control & SE_DACL_PROTECTED))
			return false;
		// Accept only explicit, simple allow entries. An inherited
		// or conditional ACE must not silently broaden this grant.
		bool found = false;
		for (DWORD i = 0; i < acl->AceCount; ++i)
		{
			void * raw = nullptr;
			if (!GetAce (acl, i, &raw) || !raw) return false;
			const auto ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
			if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || ace->Header.AceFlags) return false;
			PSID sid = &ace->SidStart;
			if (!IsValidSid (sid)) return false;
			if (EqualSid (sid, user))
				found = found || (ace->Mask & (FILE_READ_DATA | GENERIC_READ | GENERIC_ALL));
			else if (!IsWellKnownSid (sid, WinLocalSystemSid))
				return false;
		}
		return found;
	}

	bool IsPrivateDirectoryInput (void * directory)
	{
		BY_HANDLE_FILE_INFORMATION info { };
		if (!directory || GetFileType (directory) != FILE_TYPE_DISK
			|| !GetFileInformationByHandle (directory, &info)
			|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			return false;
		DWORD flags = 0;
		if (!GetVolumeInformationByHandleW (directory, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
			|| !(flags & FILE_PERSISTENT_ACLS))
			return false;
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
		auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
		std::vector<BYTE> bytes (size);
		if (!GetTokenInformation (token, TokenUser, bytes.data (), size, &size)) return false;
		const auto user = reinterpret_cast<TOKEN_USER *> (bytes.data ())->User.Sid;
		PSID owner = nullptr;
		PACL acl = nullptr;
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (GetSecurityInfo (directory, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
				nullptr, &acl, nullptr, &descriptor)
			!= ERROR_SUCCESS)
			return false;
		auto release = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		if (!owner || !EqualSid (owner, user) || !acl || !IsValidAcl (acl)
			|| !GetSecurityDescriptorControl (descriptor, &control, &revision) || !(control & SE_DACL_PROTECTED))
			return false;
		bool foundUser = false;
		for (DWORD i = 0; i < acl->AceCount; ++i)
		{
			void * raw = nullptr;
			if (!GetAce (acl, i, &raw) || !raw) return false;
			const auto ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
			if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE
				|| (ace->Header.AceFlags & ~(OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE)) != 0
				|| (ace->Mask & FILE_ALL_ACCESS) != FILE_ALL_ACCESS)
				return false;
			PSID sid = &ace->SidStart;
			if (!IsValidSid (sid)) return false;
			if (EqualSid (sid, user))
				foundUser = true;
			else if (!IsWellKnownSid (sid, WinLocalSystemSid))
				return false;
		}
		return foundUser;
	}

	bool BuildPrivateFileSecurity (PSECURITY_DESCRIPTOR & descriptor)
	{
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
		auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
		std::vector<BYTE> buffer (size);
		if (!GetTokenInformation (token, TokenUser, buffer.data (), size, &size)) return false;
		auto * user = reinterpret_cast<TOKEN_USER *> (buffer.data ());
		LPWSTR sid = nullptr;
		if (!ConvertSidToStringSidW (user->User.Sid, &sid)) return false;
		auto freeSid = i2p::modern::ScopeExit ([&] { LocalFree (sid); });
		// An elevated token can default to a group owner. A private file
		// must be readable by the same service identity after replacement.
		const std::wstring sddl = L"O:" + std::wstring (sid) + L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)";
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
			return false;
		BOOL present = FALSE, defaulted = FALSE;
		PACL dacl = nullptr;
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		PSID owner = nullptr;
		return GetSecurityDescriptorOwner (descriptor, &owner, &defaulted) && owner && EqualSid (owner, user->User.Sid)
			&& GetSecurityDescriptorDacl (descriptor, &present, &dacl, &defaulted) && present && dacl
			&& GetSecurityDescriptorControl (descriptor, &control, &revision) && (control & SE_DACL_PROTECTED);
	}
#endif
	std::string appName = "i2pd";
	std::string dataDir = "";
	std::string certsDir = "";
#ifdef _WIN32
	std::string dirSep = "\\";
#else
	std::string dirSep = "/";
#endif

	const std::string & GetAppName ()
	{
		return appName;
	}

	void SetAppName (const std::string & name)
	{
		appName = name;
	}

	const std::string & GetDataDir ()
	{
		return dataDir;
	}

	const std::string & GetCertsDir ()
	{
		return certsDir;
	}

	const std::string GetUTF8DataDir ()
	{
#ifdef _WIN32
		if (dataDir.empty ()) return { };
		if (dataDir.size () > static_cast<size_t> (INT_MAX)) return { };
		const int inputLen = static_cast<int> (dataDir.size ());
		const int size = MultiByteToWideChar (CP_ACP, 0, dataDir.c_str (), inputLen, nullptr, 0);
		if (size <= 0) return { };
		std::wstring utf16Str (static_cast<size_t> (size), L'\0');
		if (MultiByteToWideChar (CP_ACP, 0, dataDir.c_str (), inputLen, utf16Str.data (), size) != size) return { };
		if (utf16Str.size () > static_cast<size_t> (INT_MAX)) return { };
		const int utf16Len = static_cast<int> (utf16Str.size ());
		const int utf8Size
			= WideCharToMultiByte (CP_UTF8, 0, utf16Str.c_str (), utf16Len, nullptr, 0, nullptr, nullptr);
		if (utf8Size <= 0) return { };
		std::string utf8Str (static_cast<size_t> (utf8Size), '\0');
		if (WideCharToMultiByte (CP_UTF8, 0, utf16Str.c_str (), utf16Len, utf8Str.data (), utf8Size, nullptr, nullptr)
			!= utf8Size)
			return { };
		return utf8Str;
#else
		return dataDir; // linux, osx, android uses UTF-8 by default
#endif
	}

	// Android has no service mode: the entire isService branch below is
	// compiled out, so the shared signature marks the parameter as
	// intentionally unused on that platform.
	void DetectDataDir (const std::string & cmdline_param, [[maybe_unused]] bool isService)
	{
		// with 'datadir' option
		if (cmdline_param != "")
		{
			dataDir = cmdline_param;
			return;
		}

#if !defined(ANDROID)
		// with 'service' option
		if (isService)
		{
#ifdef _WIN32
			wchar_t commonAppData[MAX_PATH];
			if (SHGetFolderPathW (NULL, CSIDL_COMMON_APPDATA, NULL, 0, commonAppData) != S_OK)
				throw std::runtime_error ("Unable to get common AppData path");
			dataDir = (fs_lib::path (commonAppData) / appName).string ();
#elif defined(__OpenBSD__)
			dataDir = "/var/" + appName;
#else
			dataDir = "/var/lib/" + appName;
#endif
			return;
		}
#endif

		// detect directory as usual
#ifdef _WIN32
		wchar_t localAppData[MAX_PATH];

		// check executable directory first
		const DWORD length = GetModuleFileNameW (nullptr, localAppData, MAX_PATH);
		if (!length || length >= MAX_PATH) throw std::runtime_error ("Unable to get application path");
		auto execPath = fs_lib::path (localAppData).parent_path ();
		if (fs_lib::exists (execPath / "i2pd.conf"))
			dataDir = execPath.string ();
		else
		{
			if (SHGetFolderPathW (nullptr, CSIDL_APPDATA, nullptr, 0, localAppData) != S_OK)
				throw std::runtime_error ("Unable to get AppData path");
			dataDir = (fs_lib::path (localAppData) / appName).string ();
		}
		return;
#else /* other unix */
#if defined(ANDROID)
		const char * ext = getenv ("EXTERNAL_STORAGE");
		if (!ext) ext = "/sdcard";
		if (fs_lib::exists (ext))
		{
			dataDir = std::string (ext) + "/" + appName;
			return;
		}
#endif // ANDROID
		// use /home/user/.i2pd or /tmp/i2pd
		char * home = getenv ("HOME");
		if (home != NULL && strlen (home) > 0)
		{
			dataDir = std::string (home) + "/." + appName;
		}
		else
		{
			dataDir = "/tmp/" + appName;
		}
		return;
#endif
	}

	void SetCertsDir (const std::string & cmdline_certsdir)
	{
		if (cmdline_certsdir != "")
		{
			if (cmdline_certsdir[cmdline_certsdir.length () - 1] == '/')
				certsDir = cmdline_certsdir.substr (0, cmdline_certsdir.size () - 1); // strip trailing slash
			else
				certsDir = cmdline_certsdir;
		}
		else
		{
			certsDir = i2p::fs::DataDirPath ("certificates");
		}
		return;
	}

	bool Init ()
	{
		if (!HasDataDirectoryName ()) return false;
		// The root is chosen by the operator. Its two private children
		// must be directories before cleanup traverses any existing tags.
		const auto ensurePrivateChild = [] (const fs_lib::path & child)
		{
#ifdef _WIN32
			std::error_code ec;
			fs_lib::create_directory (child, ec);
			if (ec) return false;
			const auto attributes = GetFileAttributesW (child.c_str ());
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)
				&& !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
			if (mkdir (child.c_str (), 0700) && errno != EEXIST) return false;
			struct stat st { };
			return lstat (child.c_str (), &st) == 0 && S_ISDIR (st.st_mode);
#endif
		};
		if (!ensurePrivateChild (DataDirPath ("destinations")) || !ensurePrivateChild (DataDirPath ("tags")))
			return false;
		i2p::garlic::CleanUpTagsFiles ();
		return true;
	}

	bool ReadDir (const std::string & path, std::vector<std::string> & files)
	{
		if (!fs_lib::exists (path)) return false;
		fs_lib::directory_iterator it (path);
		fs_lib::directory_iterator end;

		for (; it != end; it++)
		{
			if (!fs_lib::is_regular_file (it->status ())) continue;
			files.push_back (it->path ().string ());
		}

		return true;
	}

	bool Exists (const std::string & path)
	{
		return fs_lib::exists (path);
	}

	uint32_t GetLastUpdateTime (const std::string & path)
	{
		if (!fs_lib::exists (path)) return 0;
		std::error_code ec;
		auto t = std::filesystem::last_write_time (path, ec);
		if (ec) return 0;
#if __cpp_lib_chrono >= 201907L // std::chrono::clock_cast (OpenBSD libc++ gap)
		const auto sctp = std::chrono::clock_cast<std::chrono::system_clock> (t);
#else
		const auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration> (
			t - decltype (t)::clock::now () + std::chrono::system_clock::now ());
#endif
		return static_cast<uint32_t> (std::chrono::system_clock::to_time_t (sctp));
	}

	// Refuse redirected store entries. Preserve the difference between
	// an absent leaf and a failure to inspect the filesystem.
	fs_lib::file_type StorageEntryType (const fs_lib::path & path)
	{
		if (!ValidNativePath (path)) return fs_lib::file_type::none;
#ifdef _WIN32
		const auto attributes = GetFileAttributesW (path.c_str ());
		if (attributes == INVALID_FILE_ATTRIBUTES)
		{
			const auto error = GetLastError ();
			if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return fs_lib::file_type::not_found;
			return fs_lib::file_type::none;
		}
		if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return fs_lib::file_type::symlink;
#endif
		std::error_code error;
		const auto type = fs_lib::symlink_status (path, error).type ();
		if (error == std::errc::no_such_file_or_directory) return fs_lib::file_type::not_found;
		return error ? fs_lib::file_type::none : type;
	}

	FileRemoval RemoveRegularFile (const std::string & path)
	{
		if (path.empty () || path.find ('\0') != path.npos) return FileRemoval::Error;
		try
		{
			const fs_lib::path leaf (path);
			// A missing shard is harmless. A file or link occupying
			// that directory name must never be treated as absence.
			if (leaf.has_parent_path ())
			{
				const auto parent = StorageEntryType (leaf.parent_path ());
				if (parent == fs_lib::file_type::not_found) return FileRemoval::Missing;
				if (parent != fs_lib::file_type::directory) return FileRemoval::Error;
			}
			const auto type = StorageEntryType (leaf);
			if (type == fs_lib::file_type::not_found) return FileRemoval::Missing;
			if (type != fs_lib::file_type::regular) return FileRemoval::Error;
			std::error_code error;
			if (fs_lib::hard_link_count (leaf, error) != 1 || error) return FileRemoval::Error;
			const bool removed = fs_lib::remove (leaf, error);
			if (error) return FileRemoval::Error;
			return removed ? FileRemoval::Removed : FileRemoval::Missing;
		}
		catch (const std::system_error &)
		{
			// Converting a narrow path can fail before the first status call.
			return FileRemoval::Error;
		}
	}

	bool Remove (const std::string & path)
	{
		const auto result = RemoveRegularFile (path);
		if (result == FileRemoval::Error) LogPrint (eLogError, "FS: File removal failed");
		return result == FileRemoval::Removed;
	}

	std::string LogPathLabel (std::string_view path)
	{
		while (!path.empty () && (path.back () == '/' || path.back () == '\\')) path.remove_suffix (1);
		const auto separator = path.find_last_of ("/\\");
		const auto leaf = separator == std::string_view::npos ? path : path.substr (separator + 1);
		if (leaf.empty () || leaf == "." || leaf == ".." || leaf.size () > 128) return "<path>";
		for (const unsigned char ch : leaf)
			if (ch < 0x21 || ch > 0x7e)
				return "<path>";
		return std::string (leaf);
	}

	bool Rename (std::string_view from, std::string_view to)
	{
		try
		{
			fs_lib::rename (from, to);
		}
		catch (const std::filesystem::filesystem_error & error)
		{
			LogPrint (eLogError, "FS: Can't rename from ", LogPathLabel (from), " to ", LogPathLabel (to),
				" : error ", error.code ().value ());
			return false;
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "FS: Can't rename from ", LogPathLabel (from), " to ", LogPathLabel (to));
			return false;
		}
		return true;
	}

	/*
	 * @brief Publish a complete file under a trusted parent.
	 * @param path target path; the parent directory supplies the temporary
	 *             file.
	 * @param contents full new contents (binary safe).
	 * @param privateWrite create/replace with owner-only permissions and
	 *                     refuse a directory or reparse target on Windows.
	 * @param createOnly Refuse an existing target at publication time.
	 * @return False on error, including uncertain durability after
	 *         publication. Never assume a failed write rolled back.
	 *
	 * Serialize staging and publication in this process. Create an
	 * exclusive sibling, apply private permissions on the open file
	 * and flush it before publication. POSIX uses directory-relative
	 * operations and SyncDirectory() for the parent; unsupported
	 * directory sync results do not revoke an already published file,
	 * while file fsync remains strict. Windows uses a write-through
	 * move. A second creator cannot replace a published identity.
	 */
	bool AtomicWriteImpl (std::string_view path, std::string_view contents, bool privateWrite, bool createOnly = false)
	{
		if (path.find ('\0') != path.npos) return false;
		std::lock_guard writerLock (g_AtomicWriteMutex);
		static std::atomic<uint64_t> sequence { 0 };
		const fs_lib::path target { std::string (path) };
		const auto parent = target.parent_path ();
		if (target.empty () || target.filename ().empty ()) return false;
#ifdef _WIN32
		detail::WindowsPrivateDirectory directory;
		if (createOnly && !directory.Open (parent.empty () ? fs_lib::path (".") : parent)) return false;
		PSECURITY_DESCRIPTOR privateDescriptor = nullptr;
		auto freeDescriptor = i2p::modern::ScopeExit (
			[&]
			{
				if (privateDescriptor) LocalFree (privateDescriptor);
			});
		SECURITY_ATTRIBUTES privateAttributes { sizeof (SECURITY_ATTRIBUTES), nullptr, FALSE };
		if (privateWrite)
		{
			if (!BuildPrivateFileSecurity (privateDescriptor))
			{
				LogPrint (eLogError, "FS: Can't build private file DACL");
				return false;
			}
			privateAttributes.lpSecurityDescriptor = privateDescriptor;
			const DWORD attributes = GetFileAttributesW (target.c_str ());
			if (attributes != INVALID_FILE_ATTRIBUTES
				&& (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
			{
				LogPrint (eLogError, "FS: Refusing private replacement of directory or reparse target");
				return false;
			}
		}
#endif
		bool written = false;
		for (unsigned attempt = 0; attempt < 16 && !written; ++attempt)
		{
			auto temporary = target;
#ifdef _WIN32
			const auto process = GetCurrentProcessId ();
#else
			const auto process = static_cast<uint64_t> (getpid ());
#endif
			temporary += ".tmp-" + std::to_string (process) + "-" + std::to_string (++sequence);
#ifdef _WIN32
			const DWORD access = GENERIC_WRITE | (privateWrite ? READ_CONTROL | FILE_READ_ATTRIBUTES : 0);
			HANDLE file
				= CreateFileW (temporary.c_str (), access, 0, privateWrite ? &privateAttributes : nullptr,
					CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | (privateWrite ? FILE_FLAG_OPEN_REPARSE_POINT : 0), nullptr);
			if (file == INVALID_HANDLE_VALUE)
			{
				if (GetLastError () == ERROR_FILE_EXISTS) continue;
				LogPrint (eLogError, "FS: Can't create temporary file");
				return false;
			}
			bool tempCommitted = false;
			auto cleanupTemp = i2p::modern::ScopeExit (
				[&]
				{
					if (!tempCommitted) DeleteFileW (temporary.c_str ());
				});
			auto closeFile = i2p::modern::ScopeExit (
				[&]
				{
					if (file != INVALID_HANDLE_VALUE) CloseHandle (file);
				});
			// Check the effective ACL on the open handle before writing any
			// private bytes. Unsupported filesystems must leave no payload.
			if (privateWrite && !IsPrivateLeaseInput (file)) return false;
			written = true;
			size_t offset = 0;
			while (offset < contents.size ())
			{
				const auto count = static_cast<DWORD> (std::min<size_t> (contents.size () - offset, MAXDWORD));
				DWORD actual = 0;
				if (!WriteFile (file, contents.data () + offset, count, &actual, nullptr) || !actual)
				{
					written = false;
					break;
				}
				offset += actual;
			}
			if (written && !FlushFileBuffers (file)) written = false;
			if (!CloseHandle (file))
				written = false;
			else
				file = INVALID_HANDLE_VALUE;
			const DWORD moveFlags = MOVEFILE_WRITE_THROUGH | (createOnly ? 0u : MOVEFILE_REPLACE_EXISTING);
			if (written && !MoveFileExW (temporary.c_str (), target.c_str (), moveFlags))
				written = false;
			else if (written)
				tempCommitted = true;
#else
			int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
			flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
			flags |= O_CLOEXEC;
#endif
			int directoryFlags = O_RDONLY;
#ifdef O_DIRECTORY
			directoryFlags |= O_DIRECTORY;
#endif
#ifdef O_NOFOLLOW
			directoryFlags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
			directoryFlags |= O_CLOEXEC;
#endif
			const auto directory = parent.empty () ? fs_lib::path (".") : parent;
			const int dirfd = ::open (directory.c_str (), directoryFlags);
			if (dirfd < 0)
			{
				LogPrint (eLogError, "FS: Can't securely open destination directory: ", strerror (errno));
				return false;
			}
			auto closeDirectory = i2p::modern::ScopeExit ([&] { ::close (dirfd); });
			struct stat directoryStatus;
			if (::fstat (dirfd, &directoryStatus) != 0 || !S_ISDIR (directoryStatus.st_mode)
				|| (createOnly && ((directoryStatus.st_uid && directoryStatus.st_uid != ::geteuid ())
					|| (directoryStatus.st_mode & 0022))))
			{
				LogPrint (eLogError, "FS: Invalid destination directory");
				return false;
			}
			const auto temporaryName = temporary.filename ().string ();
			const auto targetName = target.filename ().string ();
			bool tempCreated = false;
			bool tempCommitted = false;
			auto cleanupTemp = i2p::modern::ScopeExit (
				[&]
				{
					if (tempCreated && !tempCommitted) ::unlinkat (dirfd, temporaryName.c_str (), 0);
				});
			const int fd = ::openat (dirfd, temporaryName.c_str (), flags, S_IRUSR | S_IWUSR);
			if (fd < 0)
			{
				const int error = errno;
				if (error == EEXIST) continue;
				LogPrint (eLogError, "FS: Can't create temporary file: ", strerror (error));
				return false;
			}
			tempCreated = true;
			bool fileOpen = true;
			auto closeFile = i2p::modern::ScopeExit (
				[&]
				{
					if (fileOpen) ::close (fd);
				});
			written = true;
			size_t offset = 0;
			while (offset < contents.size ())
			{
				const auto count = ::write (fd, contents.data () + offset, contents.size () - offset);
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0)
				{
					written = false;
					break;
				}
				offset += static_cast<size_t> (count);
			}
			if (written && privateWrite && ::fchmod (fd, S_IRUSR | S_IWUSR) != 0) written = false;
			if (written && ::fsync (fd) != 0) written = false;
			if (written && createOnly && !PrivateStagingMatches (dirfd, temporaryName.c_str (), fd, contents.size ()))
				written = false;
			if (::close (fd) != 0) written = false;
			fileOpen = false;
			if (written)
			{
				written = createOnly ? PublishNewPrivateFile (dirfd, temporaryName.c_str (), targetName.c_str ())
					: ::renameat (dirfd, temporaryName.c_str (), dirfd, targetName.c_str ()) == 0;
				tempCommitted = written;
			}
			if (written)
			{
				if (!SyncDirectory (dirfd))
				{
					written = false;
					LogPrint (eLogError, "FS: File published but directory durability is uncertain");
				}
			}
#endif
			if (!written)
			{
				LogPrint (eLogError, "FS: Durable atomic publication failed");
				return false;
			}
		}
		if (!written) LogPrint (eLogError, "FS: Unable to allocate temporary file");
		return written;
	}

	bool AtomicWrite (std::string_view path, std::string_view contents)
	{
		return AtomicWriteImpl (path, contents, false);
	}

	bool AtomicWritePrivate (std::string_view path, std::string_view contents)
	{
		return AtomicWriteImpl (path, contents, true);
	}

	bool AtomicCreatePrivate (std::string_view path, std::string_view contents)
	{
		return AtomicWriteImpl (path, contents, true, true);
	}

	bool CreateDirectory (const std::string & path)
	{
		if (fs_lib::exists (path) && fs_lib::is_directory (fs_lib::status (path))) return true;
		return fs_lib::create_directory (path);
	}

	void HashedStorage::SetPlace (const std::string & path)
	{
		root = path + i2p::fs::dirSep + name;
	}

	bool HashedStorage::Init (std::span<const char> chars)
	{
		try
		{
			if (StorageEntryType (root) == fs_lib::file_type::not_found) fs_lib::create_directories (root);
			if (StorageEntryType (root) != fs_lib::file_type::directory) return false;

			for (const auto character : chars)
			{
				auto p = root + i2p::fs::dirSep + prefix1 + character;
				if (StorageEntryType (p) == fs_lib::file_type::not_found) fs_lib::create_directory (p);
				if (StorageEntryType (p) != fs_lib::file_type::directory) return false;
			}
		}
		catch (const std::exception &)
		{
			LogPrint (eLogCritical, "FS: Storage initialization failed");
			ThrowFatal ("FS: Storage initialization failed");
			return false;
		}
		return true;
	}

	/*
	 * Only the two path separators are replaced, so this function is a
	 * name normaliser, not a sanitiser: the caller must pass a canonical
	 * encoded identity and must never pass a peer-controlled file name,
	 * because "..", NUL or drive colons would otherwise reach the
	 * filesystem. The result keeps the store's prefix/suffix conventions
	 * so an unrelated regular file is never matched by expiry cleanup.
	 */
	std::string HashedStorage::Path (const std::string & ident) const
	{
		if (ident.empty ()) return { };
		std::string safe_ident = ident;
		std::replace (safe_ident.begin (), safe_ident.end (), '/', '-');
		std::replace (safe_ident.begin (), safe_ident.end (), '\\', '-');

		std::stringstream t ("");
		t << this->root << i2p::fs::dirSep;
		t << prefix1 << safe_ident[0] << i2p::fs::dirSep;
		t << prefix2 << safe_ident << "." << suffix;

		return t.str ();
	}

	bool HashedStorage::MatchesPath (const fs_lib::path & candidate, const std::string & ident) const
	{
		if (ident.empty () || !ValidNativePath (candidate)) return false;
		const fs_lib::path expected (Path (ident));
		if (!ValidNativePath (expected)) return false;
		if (candidate == expected) return true;
#if defined(_WIN32) || defined(__APPLE__)
		// Init creates the upper-case shard first on a new store.
		// Only the shard letter can alias. Base64 stays case-sensitive.
		const auto shard = candidate.parent_path ();
		const auto canonical = expected.parent_path ();
		if (candidate.filename () != expected.filename () || shard.parent_path () != canonical.parent_path ())
			return false;
		auto alternate = canonical.filename ().native ();
		if (alternate.empty ()) return false;
		auto & letter = alternate.back ();
		if (letter >= 'a' && letter <= 'z')
			letter = static_cast<fs_lib::path::value_type> (letter - 'a' + 'A');
		else if (letter >= 'A' && letter <= 'Z')
			letter = static_cast<fs_lib::path::value_type> (letter - 'A' + 'a');
		else
			return false;
		if (shard.filename ().native () != alternate) return false;

		// Both case-sensitive and case-insensitive volumes exist.
		// Reject distinct directories, junctions and symbolic links.
#ifdef _WIN32
		for (const auto * directory : { &shard, &canonical })
		{
			const auto attributes = GetFileAttributesW (directory->c_str ());
			if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
				|| (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
				return false;
		}
		std::error_code ec;
		return fs_lib::equivalent (shard, canonical, ec) && !ec;
#else
		struct stat found { }, wanted { };
		return ::lstat (shard.c_str (), &found) == 0 && S_ISDIR (found.st_mode)
			&& ::lstat (canonical.c_str (), &wanted) == 0 && S_ISDIR (wanted.st_mode)
			&& found.st_dev == wanted.st_dev && found.st_ino == wanted.st_ino;
#endif
#else
		return false;
#endif
	}

	bool HashedStorage::Remove (const std::string & ident)
	{
		try
		{
			return StorageEntryType (root) == fs_lib::file_type::directory && i2p::fs::Remove (Path (ident));
		}
		catch (const std::system_error &)
		{
			return false;
		}
	}

	bool HashedStorage::Traverse (std::vector<std::string> & files)
	{
		const auto initialSize = files.size ();
		auto rollback = i2p::modern::ScopeExit ([&files, initialSize] { files.resize (initialSize); });
		if (!Iterate ([&files] (const std::string & name) { files.push_back (name); })) return false;
		rollback.dismiss ();
		return true;
	}

	bool HashedStorage::Iterate (FilenameVisitor v)
	{
		std::error_code error;
		fs_lib::recursive_directory_iterator it;
		fs_lib::path::string_type prefix;
		try
		{
			const fs_lib::path directory (root);
			prefix = fs_lib::path (prefix1).native ();
			if (StorageEntryType (directory) != fs_lib::file_type::directory) return false;
			it = fs_lib::recursive_directory_iterator (directory, error);
			if (error) return false;
		}
		catch (const std::system_error &)
		{
			return false;
		}
		const fs_lib::recursive_directory_iterator end;
		while (it != end)
		{
			const auto type = StorageEntryType (it->path ());
			if (type == fs_lib::file_type::none || type == fs_lib::file_type::unknown
				|| type == fs_lib::file_type::not_found)
				return false;
			// A worker creates shards lazily. An absent shard is valid,
			// but a file or link blocking a shard hides its inventory.
			if (!it.depth () && type != fs_lib::file_type::directory)
			{
				const auto namePart = it->path ().filename ().native ();
				if (namePart.size () == prefix.size () + 1 && namePart.starts_with (prefix)
					&& static_cast<unsigned> (namePart.back ()) < 128
					&& i2p::data::IsBase64 (static_cast<char> (namePart.back ())))
					return false;
			}
			// Path() uses one shard level. Never descend into links or
			// unrelated subtrees within a shard.
			if (it.depth () || type != fs_lib::file_type::directory) it.disable_recursion_pending ();
			if (type == fs_lib::file_type::regular)
			{
				std::string filename;
				try
				{
					filename = it->path ().string ();
#ifdef _WIN32
					// A lossy code-page conversion can name a different leaf.
					if (fs_lib::path (filename) != it->path ()) return false;
#endif
				}
				catch (const std::system_error &)
				{
					return false;
				}
				v (filename);
			}
			// A failed increment can also set the iterator to end.
			it.increment (error);
			if (error) return false;
		}
		return true;
	}
} // fs
} // i2p
