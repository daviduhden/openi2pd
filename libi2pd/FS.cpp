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
#include <sys/file.h>
#include <unistd.h>
#endif

#include "Base.h"
#include "FS.h"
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
		const fs_lib::path root (GetDataDir ());
		if (root.empty ()) return false;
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
		m_Fd = open (path.c_str (), O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOCTTY, 0600);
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

	size_t ReadRouterKeyFile (const fs_lib::path & path, std::span<uint8_t> buffer)
	{
		// Treat only a missing leaf as first startup. A permissions
		// or device error must not trigger replacement of an identity.
		if (buffer.empty () || buffer.size () > 65536) throw std::invalid_argument ("Router: invalid key capacity");
#ifdef _WIN32
		const auto handle = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (handle == INVALID_HANDLE_VALUE)
		{
			if (GetLastError () == ERROR_FILE_NOT_FOUND) return 0;
			throw std::runtime_error ("Router: cannot open key file");
		}
		auto closeFile = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
		BY_HANDLE_FILE_INFORMATION info { };
		if (GetFileType (handle) != FILE_TYPE_DISK || !GetFileInformationByHandle (handle, &info)
			|| (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
			|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow
			|| info.nFileSizeLow > buffer.size ())
			throw std::runtime_error ("Router: unsafe key file");
		DWORD received = 0;
		if (!ReadFile (handle, buffer.data (), info.nFileSizeLow, &received, nullptr) || received != info.nFileSizeLow)
			throw std::runtime_error ("Router: incomplete key file");
		return received;
#else
		const int fd = open (path.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
		if (fd < 0)
		{
			if (errno == ENOENT) return 0;
			throw std::runtime_error ("Router: cannot open key file");
		}
		auto closeFile = i2p::modern::ScopeExit ([fd] { close (fd); });
		struct stat info { };
		if (fstat (fd, &info) || !S_ISREG (info.st_mode) || info.st_nlink != 1 || info.st_size <= 0
			|| static_cast<uintmax_t> (info.st_size) > buffer.size ())
			throw std::runtime_error ("Router: unsafe key file");
		const auto size = static_cast<size_t> (info.st_size);
		size_t offset = 0;
		while (offset < size)
		{
			const auto count = read (fd, buffer.data () + offset, size - offset);
			if (count < 0 && errno == EINTR) continue;
			if (count <= 0) throw std::runtime_error ("Router: incomplete key file");
			offset += static_cast<size_t> (count);
		}
		if (fstat (fd, &info) || info.st_nlink != 1 || info.st_size != static_cast<off_t> (size))
			throw std::runtime_error ("Router: key file changed during startup");
		return size;
#endif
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
				found = true;
			else if (!IsWellKnownSid (sid, WinLocalSystemSid))
				return false;
		}
		return found;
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
		const std::wstring sddl = L"D:P(A;;FA;;;" + std::wstring (sid) + L")(A;;FA;;;SY)";
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
			return false;
		BOOL present = FALSE, defaulted = FALSE;
		PACL dacl = nullptr;
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		return GetSecurityDescriptorDacl (descriptor, &present, &dacl, &defaulted) && present && dacl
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

	bool Remove (const std::string & path)
	{
		if (!fs_lib::exists (path)) return false;
		return fs_lib::remove (path);
	}

	bool Rename (std::string_view from, std::string_view to)
	{
		try
		{
			fs_lib::rename (from, to);
		}
		catch (std::exception & ex)
		{
			LogPrint (eLogError, "FS: Can't rename from ", from, " to ", to, " : ", ex.what ());
			return false;
		}
		return true;
	}

	/*
	 * @brief Durable, atomic replacement of one file.
	 * @param path target path; the parent directory supplies the temporary
	 *             file.
	 * @param contents full new contents (binary safe).
	 * @param privateWrite create/replace with owner-only permissions and
	 *                     refuse a directory or reparse target on Windows.
	 * @return false when the replacement did not commit.
	 *
	 * The sequence is the same on every platform: write a unique temporary
	 * file in the target directory, flush it to stable storage, close it,
	 * then rename it over the target, and finally flush the directory.
	 * Nothing is ever written into the target name, so a crash leaves
	 * either the old file or the new one, never a truncated mixture, and a
	 * concurrent reader never sees a partial document. The temporary name
	 * includes the PID and a process-wide counter, and POSIX creation uses
	 * O_EXCL|O_NOFOLLOW so a pre-planted file or symlink cannot be
	 * followed or overwritten; on POSIX the directory is opened with
	 * O_DIRECTORY and O_NOFOLLOW and all operations use *at() calls
	 * relative to it. A name collision is retried with the next counter
	 * value instead of reusing a temporary that may already belong to
	 * another writer.
	 *
	 * Notes for callers: - The whole write is serialised by one
	 * process-wide mutex, so a slow disk delays every other atomic writer
	 * in this process. That is intentional: it keeps the temporary-name
	 * sequence and the store renames ordered. - On POSIX a successful
	 * rename followed by a failed directory fsync reports false even
	 * though the new contents are visible. The durability of that
	 * replacement is therefore ambiguous, and a caller that tracks dirty
	 * state must keep it rather than assume the update was lost. - Private
	 * mode is applied with fchmod() to the already-open temporary before
	 * the rename, so the secret is never chmod-ed after it became visible
	 * under its final name.
	 */
	bool AtomicWriteImpl (std::string_view path, std::string_view contents, bool privateWrite)
	{
		std::lock_guard writerLock (g_AtomicWriteMutex);
		static std::atomic<uint64_t> sequence { 0 };
		const fs_lib::path target { std::string (path) };
		const auto parent = target.parent_path ();
		if (target.empty () || target.filename ().empty ()) return false;
#ifdef _WIN32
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
				LogPrint (eLogError, "FS: Refusing private replacement of directory/reparse target ", target.string ());
				return false;
			}
		}
#else
		(void)privateWrite;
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
			HANDLE file
				= CreateFileW (temporary.c_str (), GENERIC_WRITE, 0, privateWrite ? &privateAttributes : nullptr,
					CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | (privateWrite ? FILE_FLAG_OPEN_REPARSE_POINT : 0), nullptr);
			if (file == INVALID_HANDLE_VALUE)
			{
				if (GetLastError () == ERROR_FILE_EXISTS) continue;
				LogPrint (eLogError, "FS: Can't create temporary file ", temporary.string ());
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
			if (written
				&& !MoveFileExW (
					temporary.c_str (), target.c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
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
				LogPrint (eLogError, "FS: Can't securely open destination directory ", directory.string (), ": ",
					strerror (errno));
				return false;
			}
			auto closeDirectory = i2p::modern::ScopeExit ([&] { ::close (dirfd); });
			struct stat directoryStatus;
			if (::fstat (dirfd, &directoryStatus) != 0 || !S_ISDIR (directoryStatus.st_mode))
			{
				LogPrint (eLogError, "FS: Destination parent is not a directory: ", directory.string ());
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
				LogPrint (eLogError, "FS: Can't create temporary file ", temporary.string (), ": ", strerror (error));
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
			if (written && ::fsync (fd) != 0) written = false;
			if (written && privateWrite && ::fchmod (fd, S_IRUSR | S_IWUSR) != 0) written = false;
			if (::close (fd) != 0) written = false;
			fileOpen = false;
			if (written && ::renameat (dirfd, temporaryName.c_str (), dirfd, targetName.c_str ()) != 0)
				written = false;
			else if (written)
				tempCommitted = true;
			if (written)
			{
				if (::fsync (dirfd) != 0)
				{
					written = false;
					LogPrint (eLogError, "FS: Replacement committed but directory durability is uncertain for ",
						target.string ());
				}
			}
#endif
			if (!written)
			{
				LogPrint (eLogError, "FS: Durable atomic replacement failed for ", target.string ());
				return false;
			}
		}
		if (!written) LogPrint (eLogError, "FS: Unable to allocate temporary file for ", target.string ());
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
			if (!fs_lib::exists (root)) fs_lib::create_directories (root);

			for (const auto character : chars)
			{
				auto p = root + i2p::fs::dirSep + prefix1 + character;
				if (fs_lib::exists (p)) continue;
				if (fs_lib::create_directory (p)) continue; /* ^ throws exception on failure */
				return false;
			}
		}
		catch (std::exception & ex)
		{
			LogPrint (eLogCritical, "FS: Can't init storage ", root, ": ", ex.what ());
			ThrowFatal ("Can't init FS storage ", root, ": ", ex.what ());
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
		if (ident.empty ()) return false;
		const fs_lib::path expected (Path (ident));
		if (candidate == expected) return true;
#ifdef _WIN32
		// Init creates the upper-case shard first on a new store.
		// Only the shard letter can alias. Base64 stays case-sensitive.
		const auto shard = candidate.parent_path ();
		const auto canonical = expected.parent_path ();
		if (candidate.filename () != expected.filename () || shard.parent_path () != canonical.parent_path ())
			return false;
		auto alternate = canonical.filename ().native ();
		if (alternate.empty ()) return false;
		auto & letter = alternate.back ();
		if (letter >= L'a' && letter <= L'z')
			letter = static_cast<wchar_t> (letter - L'a' + L'A');
		else if (letter >= L'A' && letter <= L'Z')
			letter = static_cast<wchar_t> (letter - L'A' + L'a');
		else
			return false;
		if (shard.filename ().native () != alternate) return false;

		// Directories can opt into case sensitivity. Reject distinct
		// directories and junctions even if the spelling matches.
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
		return false;
#endif
	}

	void HashedStorage::Remove (const std::string & ident)
	{
		std::string path = Path (ident);
		if (!fs_lib::exists (path)) return;
		fs_lib::remove (path);
	}

	void HashedStorage::Traverse (std::vector<std::string> & files)
	{
		Iterate ([&files] (const std::string & fname) { files.push_back (fname); });
	}

	void HashedStorage::Iterate (FilenameVisitor v)
	{
		fs_lib::path p (root);
		fs_lib::recursive_directory_iterator it (p);
		fs_lib::recursive_directory_iterator end;

		for (; it != end; it++)
		{
			if (!fs_lib::is_regular_file (it->status ())) continue;
			const std::string & t = it->path ().string ();
			v (t);
		}
	}
} // fs
} // i2p
