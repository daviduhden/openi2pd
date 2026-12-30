/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Private presentation settings for the interactive client.
 */

#include "Preferences.h"
#include "Modern.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <memory>
#include <vector>
#else
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#endif
#endif

namespace i2p::tui::ui
{
namespace
{
	using Status = PreferenceStore::Status;
	enum class Publication { Create, Replace, Export };
	// Directory device and inode followed by the same pair for
	// the leaf. Windows supplies volume serial and file index.
	using Identity = std::array<std::uintmax_t, 4>;

#ifndef _WIN32
	constexpr auto Config = ".openi2pd-tui.conf";
	constexpr auto Export = ".openi2pd-tui.keys";
	constexpr auto Temporary = ".openi2pd-tui.tmp";

	bool SameFile (const struct stat & a, const struct stat & b)
	{
		return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
	}

	bool SameRevision (const struct stat & a, const struct stat & b)
	{
		if (!SameFile (a, b) || a.st_size != b.st_size || a.st_mode != b.st_mode || a.st_uid != b.st_uid
			|| a.st_nlink != b.st_nlink || a.st_mtime != b.st_mtime || a.st_ctime != b.st_ctime)
			return false;
#ifdef __APPLE__
		return a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
#else
		return a.st_mtim.tv_nsec == b.st_mtim.tv_nsec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
#endif
	}

	bool Synchronize (int fd)
	{
		while (::fsync (fd))
			if (errno != EINTR) return false;
		return true;
	}

	bool PrivateFile (const struct stat & info, bool writing)
	{
		const auto mode = info.st_mode & 07777;
		return S_ISREG (info.st_mode) && info.st_nlink == 1 && info.st_uid == ::geteuid ()
			&& (mode == 0600 || (!writing && mode == 0400));
	}

	void Record (Identity & identity, size_t index, const struct stat & info)
	{
		identity[index] = static_cast<std::uintmax_t> (info.st_dev);
		identity[index + 1] = static_cast<std::uintmax_t> (info.st_ino);
	}

	class Directory final
	{
	public:
		Directory () = default;
		Directory (const Directory &) = delete;
		Directory & operator= (const Directory &) = delete;

		~Directory ()
		{
			if (m_Pending && StillOurs ()) ::unlinkat (m_Root, Temporary, 0);
			if (m_Root >= 0) ::close (m_Root);
		}

		Status Open (Identity & id)
		{
			if (::getuid () != ::geteuid () || ::getgid () != ::getegid ()) return Status::Unsafe;
#ifdef __linux__
			if (::getauxval (AT_SECURE)) return Status::Unsafe;
#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__APPLE__)
			if (::issetugid ()) return Status::Unsafe;
#endif
			const char * home = std::getenv ("HOME");
			if (!home || !*home) return Status::Unavailable;
			std::string_view path (home);
			if (path.size () > 4096 || path.front () != '/') return Status::Unsafe;
			while (path.ends_with ('/')) path.remove_suffix (1);
			if (path.empty ()) return Status::Unsafe;

			// Walk from root without following any component. Only the
			// final directory needs read access for the commit fsync.
			constexpr int flags = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
#ifdef O_PATH
			constexpr int traverse = O_PATH;
#else
			constexpr int traverse = O_RDONLY;
#endif
			m_Root = ::open ("/", flags | traverse);
			if (m_Root < 0) return Status::Unavailable;
			while (!path.empty ())
			{
				path.remove_prefix (1);
				const auto component = path.substr (0, path.find ('/'));
				if (component.empty () || component == "." || component == "..") return Status::Unsafe;
				path.remove_prefix (component.size ());
				const int child = ::openat (m_Root, std::string (component).c_str (),
					flags | (path.empty () ? O_RDONLY : traverse));
				if (child < 0) return errno == ENOENT ? Status::Unavailable : Status::Unsafe;
				::close (m_Root);
				m_Root = child;
				struct stat info { };
				if (::fstat (m_Root, &info) || !S_ISDIR (info.st_mode)) return Status::Unsafe;
				if (path.empty ())
				{
					if (info.st_uid != ::geteuid () || (info.st_mode & 0022)) return Status::Unsafe;
					Record (id, 0, info);
				}
				else if ((info.st_uid != 0 && info.st_uid != ::geteuid ())
					|| ((info.st_mode & 0022) && !(info.st_mode & S_ISVTX)))
					return Status::Unsafe;
			}
			return Status::Ok;
		}

		Status Read (std::string & data, Identity & id, bool replacing)
		{
			struct stat entry { }, info { };
			if (::fstatat (m_Root, Config, &entry, AT_SYMLINK_NOFOLLOW))
				return errno == ENOENT ? Status::Missing : Status::Unavailable;
			if (!PrivateFile (entry, replacing)) return Status::Unsafe;
			const int file = ::openat (m_Root, Config, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
			if (file < 0) return Status::Unavailable;
			auto close = modern::ScopeExit ([file] { ::close (file); });
			if (::fstat (file, &info) || !SameRevision (entry, info) || !PrivateFile (info, replacing))
				return Status::Unsafe;
			if (info.st_size < 0 || static_cast<std::uintmax_t> (info.st_size) > Preferences::FileLimit)
				return Status::TooLarge;
			data.resize (static_cast<size_t> (info.st_size));
			for (size_t offset = 0; offset < data.size ();)
			{
				const auto count = ::read (file, data.data () + offset, data.size () - offset);
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0) return Status::Changed;
				offset += static_cast<size_t> (count);
			}
			char extra = 0;
			ssize_t remaining;
			do
				remaining = ::read (file, &extra, 1);
			while (remaining < 0 && errno == EINTR);
			// Check both the open descriptor and the directory
			// entry. Neither alone establishes a stable snapshot.
			if (remaining != 0 || ::fstat (file, &entry) || !SameRevision (entry, info)
				|| ::fstatat (m_Root, Config, &entry, AT_SYMLINK_NOFOLLOW) || !SameRevision (entry, info))
				return Status::Changed;
			if (replacing) m_Previous = info;
			Record (id, 2, info);
			return Status::Ok;
		}

		Status Stage (std::string_view data, Identity & id)
		{
			const int file = ::openat (m_Root, Temporary, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
			if (file < 0) return Status::WriteError;
			auto close = modern::ScopeExit ([file] { ::close (file); });
			if (::fstat (file, &m_Stage)) return Status::WriteError;
			m_Pending = true;
			if (!PrivateFile (m_Stage, true)) return Status::Unsafe;
			const auto size = static_cast<off_t> (data.size ());
			while (!data.empty ())
			{
				const auto count = ::write (file, data.data (), data.size ());
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0) return Status::WriteError;
				data.remove_prefix (static_cast<size_t> (count));
			}
			struct stat written { };
			if (!Synchronize (file) || ::fstat (file, &written) || !SameFile (written, m_Stage)
				|| !PrivateFile (written, true) || written.st_size != size)
				return Status::WriteError;
			m_Stage = written;
			close.dismiss ();
			if (::close (file)) return Status::WriteError;
			Record (id, 2, m_Stage);
			return Status::Ok;
		}

		Status Publish (Publication target)
		{
			struct stat entry { };
			if (::fstat (m_Root, &entry) || entry.st_uid != ::geteuid () || (entry.st_mode & 0022)
				|| ::fstatat (m_Root, Temporary, &entry, AT_SYMLINK_NOFOLLOW) || !SameRevision (entry, m_Stage))
				return Status::Unsafe;
			const auto leaf = target == Publication::Export ? Export : Config;
			if (target == Publication::Replace)
			{
				if (::fstatat (m_Root, Config, &entry, AT_SYMLINK_NOFOLLOW) || !SameRevision (entry, m_Previous))
					return Status::Changed;
				if (::renameat (m_Root, Temporary, m_Root, Config)) return Status::WriteError;
			}
			else
			{
#if defined(__linux__) && defined(SYS_renameat2)
				if (::syscall (SYS_renameat2, m_Root, Temporary, m_Root, leaf, RENAME_NOREPLACE))
					return errno == EEXIST ? Status::Changed : Status::WriteError;
#else
				// linkat fails atomically if the destination exists.
				if (::linkat (m_Root, Temporary, m_Root, leaf, 0))
					return errno == EEXIST ? Status::Changed : Status::WriteError;
				if (!StillOurs () || ::unlinkat (m_Root, Temporary, 0)) return Status::WriteError;
#endif
			}
			m_Pending = false;
			// A directory sync failure is an uncertain commit. Never
			// remove or retry a name that another client may now own.
			if (!Synchronize (m_Root)) return Status::WriteError;
			if (::fstatat (m_Root, leaf, &entry, AT_SYMLINK_NOFOLLOW) || !SameFile (entry, m_Stage)
				|| !PrivateFile (entry, true) || entry.st_size != m_Stage.st_size)
				return Status::Changed;
			return Status::Ok;
		}

	private:
		bool StillOurs () const
		{
			struct stat entry { };
			return !::fstatat (m_Root, Temporary, &entry, AT_SYMLINK_NOFOLLOW) && SameFile (entry, m_Stage);
		}

		int m_Root = -1;
		struct stat m_Stage { };
		struct stat m_Previous { };
		bool m_Pending = false;
	};
#else
	constexpr auto Config = L".openi2pd-tui.conf";
	constexpr auto Export = L".openi2pd-tui.keys";
	constexpr auto Temporary = L".openi2pd-tui.tmp";

	struct Close
	{
		void operator() (HANDLE handle) const noexcept { CloseHandle (handle); }
	};
	using Handle = std::unique_ptr<void, Close>;

	void Record (Identity & identity, size_t index, const BY_HANDLE_FILE_INFORMATION & info)
	{
		identity[index] = info.dwVolumeSerialNumber;
		identity[index + 1] = (static_cast<std::uintmax_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow;
	}

	bool SameRevision (const BY_HANDLE_FILE_INFORMATION & a, const BY_HANDLE_FILE_INFORMATION & b)
	{
		return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh
			&& a.nFileIndexLow == b.nFileIndexLow && a.dwFileAttributes == b.dwFileAttributes
			&& a.nNumberOfLinks == b.nNumberOfLinks && a.nFileSizeHigh == b.nFileSizeHigh
			&& a.nFileSizeLow == b.nFileSizeLow && CompareFileTime (&a.ftLastWriteTime, &b.ftLastWriteTime) == 0;
	}

	class Directory final
	{
	public:
		~Directory ()
		{
			// Remove an unpublished file through its exclusive handle.
			if (m_Stage)
			{
				FILE_DISPOSITION_INFO removal { TRUE };
				SetFileInformationByHandle (m_Stage.get (), FileDispositionInfo, &removal, sizeof (removal));
			}
		}

		Status Open (Identity & id)
		{
			if (!CurrentUser ()) return Status::Unsafe;
			std::array<wchar_t, MAX_PATH> path { };
			const auto size = GetEnvironmentVariableW (L"LOCALAPPDATA", path.data (), static_cast<DWORD> (path.size ()));
			if (!size) return Status::Unavailable;
			if (size < 4 || size >= path.size ()) return Status::Unsafe;
			m_Path.assign (path.data (), size);
			while (m_Path.ends_with (L'\\')) m_Path.pop_back ();
			if (m_Path.size () < 4 || !((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z'))
				|| path[1] != L':' || path[2] != L'\\' || m_Path.find_first_of (L":/*?\"<>|", 2) != m_Path.npos
				|| GetDriveTypeW (m_Path.substr (0, 3).c_str ()) != DRIVE_FIXED)
				return Status::Unsafe;
			m_Path += L'\\';
			if (m_Path.size () + std::wstring_view (Config).size () >= MAX_PATH) return Status::Unsafe;

			// Pin each ancestor without delete sharing so a junction
			// cannot be substituted between successive path opens.
			for (size_t start = 3; start < m_Path.size ();)
			{
				const auto end = m_Path.find (L'\\', start);
				if (end == start || m_Path[end - 1] == L'.' || m_Path[end - 1] == L' ') return Status::Unsafe;
				const bool last = end + 1 == m_Path.size ();
				HANDLE raw = CreateFileW (m_Path.substr (0, end).c_str (),
					FILE_READ_ATTRIBUTES | (last ? READ_CONTROL : 0), FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
					OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
				if (raw == INVALID_HANDLE_VALUE) return Status::Unavailable;
				Handle pin (raw);
				BY_HANDLE_FILE_INFORMATION info { };
				if (GetFileType (raw) != FILE_TYPE_DISK || !GetFileInformationByHandle (raw, &info)
					|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
					|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
					return Status::Unsafe;
				if (last)
				{
					DWORD flags = 0;
					if (!GetVolumeInformationByHandleW (raw, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
						|| !(flags & FILE_PERSISTENT_ACLS) || !PrivateAccess (raw, true))
						return Status::Unsafe;
					Record (id, 0, info);
				}
				m_Pins.push_back (std::move (pin));
				start = end + 1;
			}
			return Status::Ok;
		}

		Status Read (std::string & data, Identity & id, bool replacing)
		{
			// A writable directory alone is insufficient authority to
			// replace a profile whose file DACL grants read-only access.
			const DWORD access = GENERIC_READ | READ_CONTROL | (replacing ? FILE_WRITE_DATA : 0);
			HANDLE raw = CreateFileW ((m_Path + Config).c_str (), access, FILE_SHARE_READ,
				nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (raw == INVALID_HANDLE_VALUE)
				return GetLastError () == ERROR_FILE_NOT_FOUND ? Status::Missing : Status::Unsafe;
			Handle file (raw);
			BY_HANDLE_FILE_INFORMATION info { };
			if (!PrivateFile (raw, info) || (replacing && (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY)))
				return Status::Unsafe;
			if (info.nFileSizeHigh || info.nFileSizeLow > Preferences::FileLimit) return Status::TooLarge;
			data.resize (info.nFileSizeLow);
			DWORD count = 0;
			BY_HANDLE_FILE_INFORMATION after { };
			if (!ReadFile (raw, data.data (), info.nFileSizeLow, &count, nullptr) || count != info.nFileSizeLow
				|| !PrivateFile (raw, after) || !SameRevision (info, after))
				return Status::Changed;
			if (replacing)
			{
				m_Previous = std::move (file);
				m_Revision = info;
			}
			Record (id, 2, info);
			return Status::Ok;
		}

		Status Stage (std::string_view data, Identity & id)
		{
			LPWSTR sid = nullptr;
			if (!ConvertSidToStringSidW (User (), &sid)) return Status::Unsafe;
			auto releaseSid = modern::ScopeExit ([sid] { LocalFree (sid); });
			const std::wstring sddl = L"O:" + std::wstring (sid) + L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)";
			PSECURITY_DESCRIPTOR descriptor = nullptr;
			if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
					sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
				return Status::Unsafe;
			auto release = modern::ScopeExit ([descriptor] { LocalFree (descriptor); });
			SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
			HANDLE raw = CreateFileW ((m_Path + Temporary).c_str (),
				GENERIC_WRITE | DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES, 0, &attributes, CREATE_NEW,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (raw == INVALID_HANDLE_VALUE) return Status::WriteError;
			m_Stage.reset (raw);
			BY_HANDLE_FILE_INFORMATION info { };
			if (!PrivateFile (raw, info)) return Status::Unsafe;
			DWORD count = 0;
			if (!WriteFile (raw, data.data (), static_cast<DWORD> (data.size ()), &count, nullptr)
				|| count != data.size () || !FlushFileBuffers (raw) || !GetFileInformationByHandle (raw, &info)
				|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow != count)
				return Status::WriteError;
			Record (id, 2, info);
			return Status::Ok;
		}

		Status Publish (Publication target)
		{
			BY_HANDLE_FILE_INFORMATION info { };
			if (m_Pins.empty () || !PrivateAccess (m_Pins.back ().get (), true) || !PrivateFile (m_Stage.get (), info))
				return Status::Unsafe;
			const auto path = m_Path + (target == Publication::Export ? Export : Config);
			const bool replace = target == Publication::Replace;
			if (!replace && GetFileAttributesW (path.c_str ()) != INVALID_FILE_ATTRIBUTES) return Status::Changed;
			const auto length = static_cast<DWORD> (path.size () * sizeof (wchar_t));
			const auto capacity = static_cast<DWORD> (sizeof (FILE_RENAME_INFO) + length);
			auto * request = static_cast<FILE_RENAME_INFO *> (LocalAlloc (LPTR, capacity));
			if (!request) return Status::WriteError;
			auto release = modern::ScopeExit ([request] { LocalFree (request); });
			request->ReplaceIfExists = static_cast<BOOLEAN> (replace);
			request->FileNameLength = length;
			std::memcpy (request->FileName, path.data (), length);
			if (replace)
			{
				// Deny write and delete sharing until the last check.
				// Close the old target immediately before rename.
				if (!m_Previous || !PrivateFile (m_Previous.get (), info) || !SameRevision (info, m_Revision))
					return Status::Changed;
				m_Previous.reset ();
			}
			if (!SetFileInformationByHandle (m_Stage.get (), FileRenameInfo, request, capacity))
			{
				const auto error = GetLastError ();
				return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? Status::Changed : Status::WriteError;
			}
			m_Stage.reset ();
			return Status::Ok;
		}

	private:
		bool CurrentUser ()
		{
			HANDLE token = nullptr;
			if (OpenThreadToken (GetCurrentThread (), TOKEN_QUERY, TRUE, &token))
			{
				CloseHandle (token);
				return false;
			}
			if (GetLastError () != ERROR_NO_TOKEN || !OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token))
				return false;
			Handle processToken (token);
			DWORD size = 0;
			return GetTokenInformation (token, TokenUser, m_User.data (), static_cast<DWORD> (m_User.size ()), &size)
				&& IsValidSid (User ());
		}

		PSID User () { return reinterpret_cast<TOKEN_USER *> (m_User.data ())->User.Sid; }

		bool PrivateAccess (HANDLE handle, bool parent)
		{
			PSID owner = nullptr;
			PACL acl = nullptr;
			PSECURITY_DESCRIPTOR descriptor = nullptr;
			if (GetSecurityInfo (handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
					&owner, nullptr, &acl, nullptr, &descriptor) != ERROR_SUCCESS)
				return false;
			auto release = modern::ScopeExit ([descriptor] { LocalFree (descriptor); });
			SECURITY_DESCRIPTOR_CONTROL control = 0;
			DWORD revision = 0;
			if (!owner || !IsValidSid (owner) || !EqualSid (owner, User ()) || !acl || !IsValidAcl (acl)
				|| !GetSecurityDescriptorControl (descriptor, &control, &revision)
				|| (!parent && !(control & SE_DACL_PROTECTED)))
				return false;
			// Profile directories can inherit administrator access.
			// Files require explicit user and optional SYSTEM access.
			bool found = false;
			for (DWORD i = 0; i < acl->AceCount; ++i)
			{
				void * raw = nullptr;
				if (!GetAce (acl, i, &raw) || !raw) return false;
				const auto ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
				if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || (!parent && ace->Header.AceFlags)) return false;
				PSID sid = &ace->SidStart;
				if (!IsValidSid (sid)) return false;
				if (EqualSid (sid, User ()))
					found = true;
				else if (!IsWellKnownSid (sid, WinLocalSystemSid)
					&& !(parent && IsWellKnownSid (sid, WinBuiltinAdministratorsSid)))
					return false;
			}
			return found;
		}

		bool PrivateFile (HANDLE handle, BY_HANDLE_FILE_INFORMATION & info)
		{
			return GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
				&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				&& info.nNumberOfLinks == 1 && PrivateAccess (handle, false);
		}

		alignas (TOKEN_USER) std::array<BYTE, sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE> m_User { };
		std::wstring m_Path;
		std::vector<Handle> m_Pins;
		Handle m_Previous;
		BY_HANDLE_FILE_INFORMATION m_Revision { };
		Handle m_Stage;
	};
#endif
}

PreferenceStore::Status PreferenceStore::Read (std::string & data)
{
	m_Read = false;
	m_Observed.reset ();
	m_Identity = { };
	data.clear ();
	Directory directory;
	if (const auto status = directory.Open (m_Identity); status != Status::Ok) return status;
	std::string text;
	const auto status = directory.Read (text, m_Identity, false);
	if (status == Status::Ok)
	{
		m_Observed = text;
		data = std::move (text);
	}
	m_Read = status == Status::Ok || status == Status::Missing;
	return status;
}

PreferenceStore::Status PreferenceStore::Save (std::string_view data, bool exportOnly)
{
	if (!m_Read) return Status::Unavailable;
	if (data.size () > Preferences::FileLimit) return Status::TooLarge;
	Preferences check;
	if (check.Load (data) || check.Serialize (exportOnly) != data) return Status::Unsafe;
	if (!exportOnly && m_Observed && check.Load (*m_Observed)) return Status::Unsafe;

	Directory directory;
	Identity current { };
	if (const auto status = directory.Open (current); status != Status::Ok) return status;
	if (current[0] != m_Identity[0] || current[1] != m_Identity[1]) return Status::Changed;

	// An exclusive staging name serializes cooperating clients.
	// Never remove an occupied slot, even after an apparent crash.
	auto staged = current;
	if (const auto status = directory.Stage (data, staged); status != Status::Ok) return status;
	if (exportOnly) return directory.Publish (Publication::Export);

	// Allocate before publication. Updating the observation after
	// a successful rename must not fail due to a new allocation.
	std::string next (data), text;
	const auto observed = directory.Read (text, current, true);
	if (observed != Status::Ok && observed != Status::Missing) return observed;
	if (current != m_Identity || (observed == Status::Ok) != m_Observed.has_value ()
		|| (m_Observed && text != *m_Observed))
		return Status::Changed;
	const auto status = directory.Publish (m_Observed ? Publication::Replace : Publication::Create);
	if (status == Status::Ok)
	{
		m_Observed.emplace (std::move (next));
		m_Identity = staged;
	}
	return status;
}
}
