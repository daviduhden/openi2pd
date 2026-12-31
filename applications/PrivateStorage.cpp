/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: private directory and atomic leaf storage for optional clients.
 */

#include "PrivateStorage.h"
#include "../libi2pd/FS.h"
#include "../libi2pd/Modern.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <openssl/crypto.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/auxv.h>
#endif
#endif

namespace i2p::app
{
namespace
{
	bool AsciiEqualIgnoreCase (std::string_view left, std::string_view right) noexcept
	{
		if (left.size () != right.size ()) return false;
		for (std::size_t i = 0; i < left.size (); ++i)
		{
			auto a = static_cast<unsigned char> (left[i]);
			auto b = static_cast<unsigned char> (right[i]);
			if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char> (a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char> (b - 'A' + 'a');
			if (a != b) return false;
		}
		return true;
	}

	bool ReservedWindowsName (std::string_view component) noexcept
	{
		const auto dot = component.find ('.');
		const auto base = component.substr (0, dot);
		if (AsciiEqualIgnoreCase (base, "CON") || AsciiEqualIgnoreCase (base, "PRN")
			|| AsciiEqualIgnoreCase (base, "AUX") || AsciiEqualIgnoreCase (base, "NUL")
			|| AsciiEqualIgnoreCase (base, "CLOCK$") || AsciiEqualIgnoreCase (base, "CONIN$")
			|| AsciiEqualIgnoreCase (base, "CONOUT$"))
			return true;
		if (base.size () == 4
			&& (AsciiEqualIgnoreCase (base.substr (0, 3), "COM") || AsciiEqualIgnoreCase (base.substr (0, 3), "LPT"))
			&& base[3] >= '1' && base[3] <= '9')
			return true;
		if (base.size () == 5
			&& (AsciiEqualIgnoreCase (base.substr (0, 3), "COM") || AsciiEqualIgnoreCase (base.substr (0, 3), "LPT")))
		{
			const auto tail = base.substr (3);
			if (tail == "\xC2\xB9" || tail == "\xC2\xB2" || tail == "\xC2\xB3") return true;
		}
		return false;
	}

	bool ValidPortableComponent (std::string_view component) noexcept
	{
		if (component.empty () || component == "." || component == ".." || component.back () == '.'
			|| component.back () == ' ' || ReservedWindowsName (component))
			return false;
		for (const auto raw : component)
		{
			const auto ch = static_cast<unsigned char> (raw);
			if (ch < 0x20 || ch == 0x7f || raw == '/' || raw == '\\' || raw == ':' || raw == '<' || raw == '>'
				|| raw == '"' || raw == '|' || raw == '?' || raw == '*')
				return false;
		}
		return true;
	}

	void CleanseString (std::string & value) noexcept
	{
		if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
		value.clear ();
	}
}

bool IsSafeLeafName (std::string_view name) noexcept
{
	if (name.empty () || name.size () > 255) return false;
	return ValidPortableComponent (name);
}

#ifdef _WIN32
namespace
{
	struct CloseHandleDeleter
	{
		void operator() (HANDLE handle) const noexcept
		{
			if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle (handle);
		}
	};
	using Handle = std::unique_ptr<void, CloseHandleDeleter>;

	bool Utf8ToWide (std::string_view input, std::wstring & output) noexcept
	{
		output.clear ();
		if (input.empty () || input.size () > 4096 || input.find ('\0') != input.npos) return false;
		if (input.size () > static_cast<std::size_t> (std::numeric_limits<int>::max ())) return false;
		const int size = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, input.data (),
			static_cast<int> (input.size ()), nullptr, 0);
		if (size <= 0 || size > 32767) return false;
		try
		{
			output.resize (static_cast<std::size_t> (size));
		}
		catch (...)
		{
			output.clear ();
			return false;
		}
		return MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, input.data (), static_cast<int> (input.size ()),
				   output.data (), size)
			== size;
	}

	bool WideToUtf8 (std::wstring_view input, std::string & output) noexcept
	{
		output.clear ();
		if (input.empty () || input.size () > 32767) return false;
		const int size = WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, input.data (),
			static_cast<int> (input.size ()), nullptr, 0, nullptr, nullptr);
		if (size <= 0) return false;
		try
		{
			output.resize (static_cast<std::size_t> (size));
		}
		catch (...)
		{
			output.clear ();
			return false;
		}
		return WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, input.data (), static_cast<int> (input.size ()),
				   output.data (), size, nullptr, nullptr)
			== size;
	}

	std::wstring Extended (const std::wstring & absolute) noexcept
	{
		// All callers validate a drive-qualified local absolute path and
		// normalize separators first, so the extended prefix is unambiguous.
		if (absolute.starts_with (L"\\\\?\\")) return absolute;
		return L"\\\\?\\" + absolute;
	}

	bool ParseWindowsAbsolutePath (std::string_view input, std::wstring & wide, std::string & utf8) noexcept
	{
		if (input.size () < 3 || input.size () > 4096 || input.find ('\0') != input.npos) return false;
		if (!((input[0] >= 'A' && input[0] <= 'Z') || (input[0] >= 'a' && input[0] <= 'z')) || input[1] != ':'
			|| (input[2] != '\\' && input[2] != '/'))
			return false;
		if (input.ends_with ('/') || input.ends_with ('\\')) return false;
		std::string normalized;
		normalized.reserve (input.size ());
		normalized.push_back (input[0]);
		normalized.append (":\\");
		std::size_t start = 3;
		while (start <= input.size ())
		{
			const auto end = input.find_first_of ("\\/", start);
			const auto component = input.substr (start, end == input.npos ? input.size () - start : end - start);
			if (!ValidPortableComponent (component)) return false;
			if (!normalized.ends_with ('\\')) normalized.push_back ('\\');
			normalized.append (component);
			if (end == input.npos) break;
			start = end + 1;
			if (start > input.size ()) return false;
		}
		if (!Utf8ToWide (normalized, wide)) return false;
		if (!WideToUtf8 (wide, utf8)) return false;
		return true;
	}

	bool ValidAcl (HANDLE object, PSID user, bool directory, bool requireProtected) noexcept
	{
		PSID owner = nullptr;
		PACL acl = nullptr;
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (GetSecurityInfo (object, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
				nullptr, &acl, nullptr, &descriptor)
			!= ERROR_SUCCESS)
			return false;
		auto release = i2p::modern::ScopeExit ([descriptor] { if (descriptor) LocalFree (descriptor); });
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		if (!owner || !IsValidSid (owner) || !EqualSid (owner, user) || !acl || !IsValidAcl (acl)
			|| !GetSecurityDescriptorControl (descriptor, &control, &revision)
			|| (requireProtected && !(control & SE_DACL_PROTECTED)))
			return false;
		std::array<BYTE, SECURITY_MAX_SID_SIZE> system { };
		DWORD systemSize = static_cast<DWORD> (system.size ());
		std::array<BYTE, SECURITY_MAX_SID_SIZE> administrators { };
		DWORD administratorsSize = static_cast<DWORD> (administrators.size ());
		if (!CreateWellKnownSid (WinLocalSystemSid, nullptr, system.data (), &systemSize)
			|| !CreateWellKnownSid (WinBuiltinAdministratorsSid, nullptr, administrators.data (), &administratorsSize))
			return false;
		bool userFound = false;
		for (DWORD i = 0; i < acl->AceCount; ++i)
		{
			void * raw = nullptr;
			if (!GetAce (acl, i, &raw) || !raw) return false;
			const auto * ace = static_cast<const ACCESS_ALLOWED_ACE *> (raw);
			if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) return false;
			if (!directory && ace->Header.AceFlags) return false;
			const PSID sid = reinterpret_cast<PSID> (const_cast<DWORD *> (&ace->SidStart));
			if (!IsValidSid (sid)) return false;
			if (EqualSid (sid, user))
				userFound = true;
			else if (!EqualSid (sid, system.data ())
				&& !(directory && EqualSid (sid, administrators.data ())))
				return false;
		}
		return userFound;
	}

	bool CurrentUserSid (std::vector<BYTE> & storage) noexcept
	{
		storage.clear ();
		HANDLE rawToken = nullptr;
		if (OpenThreadToken (GetCurrentThread (), TOKEN_QUERY, TRUE, &rawToken))
		{
			CloseHandle (rawToken);
			return false;
		}
		if (GetLastError () != ERROR_NO_TOKEN || !OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &rawToken))
			return false;
		Handle token (rawToken);
		DWORD size = 0;
		GetTokenInformation (rawToken, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
		try
		{
			storage.resize (size);
		}
		catch (...)
		{
			return false;
		}
		return GetTokenInformation (rawToken, TokenUser, storage.data (), size, &size) != FALSE
			&& IsValidSid (reinterpret_cast<TOKEN_USER *> (storage.data ())->User.Sid);
	}

	PSID UserSid (const std::vector<BYTE> & storage) noexcept
	{
		return reinterpret_cast<TOKEN_USER *> (const_cast<BYTE *> (storage.data ()))->User.Sid;
	}

	bool BuildPrivateSecurity (PSID user, bool directory, PSECURITY_DESCRIPTOR & descriptor) noexcept
	{
		descriptor = nullptr;
		LPWSTR sid = nullptr;
		if (!ConvertSidToStringSidW (user, &sid)) return false;
		auto releaseSid = i2p::modern::ScopeExit ([sid] { if (sid) LocalFree (sid); });
		const std::wstring inherit = directory ? L"OICI;" : L"";
		const std::wstring sddl = L"O:" + std::wstring (sid) + L"D:P(A;" + inherit + L"FA;;;" + sid
			+ L")(A;" + inherit + L"FA;;;SY)";
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (sddl.c_str (), SDDL_REVISION_1, &descriptor,
				nullptr))
			return false;
		return true;
	}

	bool PrivateFileInformation (HANDLE handle, PSID user, BY_HANDLE_FILE_INFORMATION & info,
		bool requireProtected = true) noexcept
	{
		return GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
			&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
			&& info.nNumberOfLinks == 1 && ValidAcl (handle, user, false, requireProtected);
	}

	bool SameRevision (const BY_HANDLE_FILE_INFORMATION & left, const BY_HANDLE_FILE_INFORMATION & right) noexcept
	{
		return left.dwVolumeSerialNumber == right.dwVolumeSerialNumber && left.nFileIndexHigh == right.nFileIndexHigh
			&& left.nFileIndexLow == right.nFileIndexLow && left.dwFileAttributes == right.dwFileAttributes
			&& left.nNumberOfLinks == right.nNumberOfLinks && left.nFileSizeHigh == right.nFileSizeHigh
			&& left.nFileSizeLow == right.nFileSizeLow
			&& CompareFileTime (&left.ftLastWriteTime, &right.ftLastWriteTime) == 0;
	}

	PrivateDirectory::Identity IdentityOf (const BY_HANDLE_FILE_INFORMATION & info) noexcept
	{
		return { info.dwVolumeSerialNumber,
			(static_cast<std::uintmax_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow };
	}

	HANDLE OpenPinnedPath (const std::wstring & path, bool directory, bool deleteShare) noexcept
	{
		const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | (deleteShare ? FILE_SHARE_DELETE : 0);
		const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0);
		return CreateFileW (Extended (path).c_str (), FILE_READ_ATTRIBUTES | READ_CONTROL, sharing, nullptr,
			OPEN_EXISTING, flags, nullptr);
	}
}

struct PrivateDirectory::WindowsState
{
	std::vector<BYTE> user;
	std::vector<Handle> pins;
	Handle lock;
	std::wstring path;
};

bool IsAbsoluteLocalPath (std::string_view path) noexcept
{
	std::wstring wide;
	std::string normalized;
	return ParseWindowsAbsolutePath (path, wide, normalized);
}

std::filesystem::path Utf8FilesystemPath (std::string_view utf8) noexcept
{
	try
	{
		std::wstring wide;
		if (!Utf8ToWide (utf8, wide)) return { };
		return std::filesystem::path (wide);
	}
	catch (...)
	{
		return { };
	}
}

bool PathsOverlap (std::string_view left, std::string_view right) noexcept
{
	std::wstring a, b;
	std::string unused;
	if (!ParseWindowsAbsolutePath (left, a, unused) || !ParseWindowsAbsolutePath (right, b, unused)) return false;
	const auto prefix = [] (const std::wstring & path, const std::wstring & root)
	{
		if (path.size () < root.size ()) return false;
		return CompareStringOrdinal (path.c_str (), static_cast<int> (root.size ()), root.c_str (),
				   static_cast<int> (root.size ()), TRUE)
				== CSTR_EQUAL
			&& (path.size () == root.size () || path[root.size ()] == L'\\');
	};
	return prefix (a, b) || prefix (b, a);
}

PrivateDirectory::~PrivateDirectory ()
{
	delete m_Windows;
	m_Windows = nullptr;
}

PrivateDirectory::PrivateDirectory (PrivateDirectory && other) noexcept
	: m_Path (std::move (other.m_Path)), m_Trail (std::move (other.m_Trail)), m_Windows (other.m_Windows)
{
	other.m_Windows = nullptr;
}

PrivateDirectory & PrivateDirectory::operator= (PrivateDirectory && other) noexcept
{
	if (this != &other)
	{
		delete m_Windows;
		m_Path = std::move (other.m_Path);
		m_Trail = std::move (other.m_Trail);
		m_Windows = other.m_Windows;
		other.m_Windows = nullptr;
	}
	return *this;
}

bool PrivateDirectory::IsOpen () const noexcept
{
	return m_Windows && !m_Windows->pins.empty ();
}

PrivateDirectory::Identity PrivateDirectory::Id () const noexcept
{
	return m_Trail.empty () ? Identity { 0, 0 } : m_Trail.back ();
}

StorageStatus PrivateDirectory::Open (std::string_view path, bool create, std::stop_token stop, bool * created)
{
	if (created) *created = false;
	if (IsOpen ()) return StorageStatus::Unsafe;
	std::wstring wide;
	std::string normalized;
	if (!ParseWindowsAbsolutePath (path, wide, normalized)) return StorageStatus::Invalid;
	if (GetDriveTypeW (wide.substr (0, 3).c_str ()) != DRIVE_FIXED) return StorageStatus::Unsafe;
	auto state = std::make_unique<WindowsState> ();
	if (!CurrentUserSid (state->user)) return StorageStatus::Unsafe;
	state->path = std::move (wide);
	const auto user = UserSid (state->user);
	std::vector<Identity> trail;
	bool createdNow = false;
	std::size_t start = 3;
	std::wstring prefix = state->path.substr (0, 3);
	while (start <= state->path.size ())
	{
		if (stop.stop_requested ())
		{
			CleanseString (normalized);
			return StorageStatus::Unsafe;
		}
		const auto end = state->path.find (L'\\', start);
		const auto component
			= state->path.substr (start, end == std::wstring::npos ? state->path.size () - start : end - start);
		const bool last = end == std::wstring::npos;
		if (component.empty ()) return StorageStatus::Invalid;
		if (!prefix.empty () && prefix.back () != L'\\') prefix.push_back (L'\\');
		prefix.append (component);
		if (last && create)
		{
			PSECURITY_DESCRIPTOR descriptor = nullptr;
			if (!BuildPrivateSecurity (user, true, descriptor)) return StorageStatus::Unsafe;
			auto release = i2p::modern::ScopeExit ([descriptor] { if (descriptor) LocalFree (descriptor); });
			SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
			if (CreateDirectoryW (Extended (prefix).c_str (), &attributes))
				createdNow = true;
			else if (GetLastError () != ERROR_ALREADY_EXISTS)
				return StorageStatus::WriteError;
		}
		HANDLE raw = OpenPinnedPath (prefix, true, false);
		if (raw == INVALID_HANDLE_VALUE) return StorageStatus::Unsafe;
		Handle pin (raw);
		BY_HANDLE_FILE_INFORMATION info { };
		if (GetFileType (raw) != FILE_TYPE_DISK || !GetFileInformationByHandle (raw, &info)
			|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			return StorageStatus::Unsafe;
		state->pins.push_back (std::move (pin));
		trail.push_back (IdentityOf (info));
		if (last)
		{
			DWORD flags = 0;
			if (!GetVolumeInformationByHandleW (raw, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
				|| !(flags & FILE_PERSISTENT_ACLS))
				return StorageStatus::Unsafe;
			if (!ValidAcl (raw, user, true, true)) return StorageStatus::Unsafe;
			m_Path = std::move (normalized);
			m_Trail.swap (trail);
			m_Windows = state.release ();
			if (created) *created = createdNow;
			return StorageStatus::Ok;
		}
		if (end == std::wstring::npos) break;
		start = end + 1;
	}
	return StorageStatus::Unsafe;
}

StorageStatus PrivateDirectory::LockExclusive ()
{
	if (!IsOpen () || m_Windows->lock) return StorageStatus::Unsafe;
	const auto user = UserSid (m_Windows->user);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (!BuildPrivateSecurity (user, false, descriptor)) return StorageStatus::Unsafe;
	auto release = i2p::modern::ScopeExit ([descriptor] { if (descriptor) LocalFree (descriptor); });
	SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	const auto lockPath = m_Windows->path + L"\\.openi2pd.lock";
	for (int attempt = 0; attempt < 2; ++attempt)
	{
		HANDLE raw = CreateFileW (Extended (lockPath).c_str (),
			GENERIC_READ | GENERIC_WRITE | DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES, 0, &attributes, CREATE_NEW,
			FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
		if (raw != INVALID_HANDLE_VALUE)
		{
			BY_HANDLE_FILE_INFORMATION info { };
			if (!PrivateFileInformation (raw, user, info))
			{
				CloseHandle (raw);
				return StorageStatus::Unsafe;
			}
			m_Windows->lock.reset (raw);
			return StorageStatus::Ok;
		}
		const auto error = GetLastError ();
		if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return StorageStatus::Unsafe;
		// The file may be a stale delete-on-close lock left by a crash.
		// Only an exclusively opened, fully validated private file can be
		// unlinked; a live provider holds its handle without sharing, so
		// this open fails instead of stealing the lock.
		HANDLE stale = CreateFileW (Extended (lockPath).c_str (),
			DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES, 0, nullptr, OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (stale == INVALID_HANDLE_VALUE) return StorageStatus::Unsafe;
		BY_HANDLE_FILE_INFORMATION info { };
		if (!PrivateFileInformation (stale, user, info))
		{
			CloseHandle (stale);
			return StorageStatus::Unsafe;
		}
		FILE_DISPOSITION_INFO removal { TRUE };
		const bool removed = SetFileInformationByHandle (stale, FileDispositionInfo, &removal, sizeof (removal)) != FALSE;
		CloseHandle (stale);
		if (!removed) return StorageStatus::Unsafe;
	}
	return StorageStatus::Unsafe;
}

StorageStatus PrivateDirectory::Recheck (std::stop_token stop) const
{
	if (!IsOpen () || m_Trail.empty () || stop.stop_requested ()) return StorageStatus::Unsafe;
	HANDLE root = m_Windows->pins.back ().get ();
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (root) != FILE_TYPE_DISK || !GetFileInformationByHandle (root, &info)
		|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || IdentityOf (info) != m_Trail.back ()
		|| !ValidAcl (root, UserSid (m_Windows->user), true, true))
		return StorageStatus::Unsafe;
	PrivateDirectory current;
	if (current.Open (m_Path, false, stop) != StorageStatus::Ok) return StorageStatus::Unsafe;
	return current.m_Trail == m_Trail ? StorageStatus::Ok : StorageStatus::Unsafe;
}

StorageStatus PrivateDirectory::OpenReadStream (std::string_view name, std::size_t limit, std::FILE *& stream,
	std::stop_token stop) const
{
	stream = nullptr;
	if (!IsOpen () || !IsSafeLeafName (name)) return StorageStatus::Invalid;
	std::wstring wideName;
	if (!Utf8ToWide (name, wideName)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok) return StorageStatus::Unsafe;
	const auto path = m_Windows->path + L"\\" + wideName;
	HANDLE raw = CreateFileW (Extended (path).c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (raw == INVALID_HANDLE_VALUE)
	{
		const auto error = GetLastError ();
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? StorageStatus::Missing
																			  : StorageStatus::Unsafe;
	}
	BY_HANDLE_FILE_INFORMATION info { };
	if (!PrivateFileInformation (raw, UserSid (m_Windows->user), info)
		|| info.nFileSizeHigh || static_cast<std::size_t> (info.nFileSizeLow) > limit)
	{
		const auto status = GetFileType (raw) == FILE_TYPE_DISK
				&& GetFileInformationByHandle (raw, &info)
				&& !info.nFileSizeHigh && static_cast<std::size_t> (info.nFileSizeLow) > limit
			? StorageStatus::TooLarge
			: StorageStatus::Unsafe;
		CloseHandle (raw);
		return status;
	}
	const int descriptor = _open_osfhandle (reinterpret_cast<std::intptr_t> (raw), _O_RDONLY | _O_BINARY | _O_NOINHERIT);
	if (descriptor < 0)
	{
		CloseHandle (raw);
		return StorageStatus::Unsafe;
	}
	std::FILE * file = _fdopen (descriptor, "rb");
	if (!file)
	{
		_close (descriptor);
		return StorageStatus::Unsafe;
	}
	stream = file;
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::PublishStream (std::string_view name, std::string_view temporary, bool replace,
	const std::function<bool (std::FILE *)> & writer, std::stop_token stop) const
{
	if (!IsOpen () || !IsSafeLeafName (name) || !IsSafeLeafName (temporary) || !writer)
		return StorageStatus::Invalid;
	std::wstring wideName, wideTemp;
	if (!Utf8ToWide (name, wideName) || !Utf8ToWide (temporary, wideTemp)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok || stop.stop_requested ()) return StorageStatus::Unsafe;
	const auto user = UserSid (m_Windows->user);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (!BuildPrivateSecurity (user, false, descriptor)) return StorageStatus::Unsafe;
	auto release = i2p::modern::ScopeExit ([descriptor] { if (descriptor) LocalFree (descriptor); });
	SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	const auto tempPath = m_Windows->path + L"\\" + wideTemp;
	HANDLE raw = CreateFileW (Extended (tempPath).c_str (),
		GENERIC_READ | GENERIC_WRITE | READ_CONTROL | FILE_READ_ATTRIBUTES | DELETE, 0, &attributes, CREATE_NEW,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr);
	if (raw == INVALID_HANDLE_VALUE)
		return GetLastError () == ERROR_FILE_EXISTS || GetLastError () == ERROR_ALREADY_EXISTS
			? StorageStatus::Changed
			: StorageStatus::WriteError;
	auto removeStage = [](HANDLE handle)
	{
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (handle, FileDispositionInfo, &removal, sizeof (removal));
	};
	BY_HANDLE_FILE_INFORMATION original { };
	if (!PrivateFileInformation (raw, user, original))
	{
		removeStage (raw);
		CloseHandle (raw);
		return StorageStatus::Unsafe;
	}
	const int descriptorFd
		= _open_osfhandle (reinterpret_cast<std::intptr_t> (raw), _O_RDWR | _O_BINARY | _O_NOINHERIT);
	if (descriptorFd < 0)
	{
		removeStage (raw);
		CloseHandle (raw);
		return StorageStatus::Unsafe;
	}
	std::FILE * file = _fdopen (descriptorFd, "w+b");
	if (!file)
	{
		removeStage (raw);
		_close (descriptorFd);
		return StorageStatus::Unsafe;
	}
	HANDLE stage = reinterpret_cast<HANDLE> (_get_osfhandle (_fileno (file)));
	if (stage == INVALID_HANDLE_VALUE)
	{
		removeStage (raw);
		std::fclose (file);
		return StorageStatus::Unsafe;
	}
	bool written = false;
	try
	{
		written = writer (file) && !std::ferror (file) && std::fflush (file) == 0;
	}
	catch (...)
	{
		written = false;
	}
	if (!written || stop.stop_requested ())
	{
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
		std::fclose (file);
		return stop.stop_requested () ? StorageStatus::Unsafe : StorageStatus::WriteError;
	}
	if (!FlushFileBuffers (stage))
	{
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
		std::fclose (file);
		return StorageStatus::WriteError;
	}
	BY_HANDLE_FILE_INFORMATION writtenInfo { };
	if (!GetFileInformationByHandle (stage, &writtenInfo) || !PrivateFileInformation (stage, user, writtenInfo))
	{
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
		std::fclose (file);
		return StorageStatus::WriteError;
	}
	const auto targetPath = m_Windows->path + L"\\" + wideName;
	if (replace)
	{
		HANDLE target = CreateFileW (Extended (targetPath).c_str (), GENERIC_READ | READ_CONTROL, 0, nullptr,
			OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (target != INVALID_HANDLE_VALUE)
		{
			BY_HANDLE_FILE_INFORMATION existing { };
			const bool safe = PrivateFileInformation (target, user, existing)
				&& !(existing.dwFileAttributes & FILE_ATTRIBUTE_READONLY);
			CloseHandle (target);
			if (!safe)
			{
				FILE_DISPOSITION_INFO removal { TRUE };
				SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
				std::fclose (file);
				return StorageStatus::Unsafe;
			}
		}
		else if (GetLastError () != ERROR_FILE_NOT_FOUND && GetLastError () != ERROR_PATH_NOT_FOUND)
		{
			FILE_DISPOSITION_INFO removal { TRUE };
			SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
			std::fclose (file);
			return StorageStatus::Unsafe;
		}
	}
	const auto renamePath = Extended (targetPath);
	const auto length = static_cast<DWORD> (renamePath.size () * sizeof (wchar_t));
	const auto capacity = static_cast<DWORD> (sizeof (FILE_RENAME_INFO) + length);
	auto * request = static_cast<FILE_RENAME_INFO *> (LocalAlloc (LPTR, capacity));
	if (!request)
	{
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
		std::fclose (file);
		return StorageStatus::WriteError;
	}
	auto releaseRequest = i2p::modern::ScopeExit ([request] { LocalFree (request); });
	request->ReplaceIfExists = static_cast<BOOLEAN> (replace);
	request->FileNameLength = length;
	std::memcpy (request->FileName, renamePath.data (), length);
	if (!SetFileInformationByHandle (stage, FileRenameInfo, request, capacity))
	{
		const auto error = GetLastError ();
		FILE_DISPOSITION_INFO removal { TRUE };
		SetFileInformationByHandle (stage, FileDispositionInfo, &removal, sizeof (removal));
		std::fclose (file);
		return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS || error == ERROR_ACCESS_DENIED
			? StorageStatus::Changed
			: StorageStatus::WriteError;
	}
	if (std::fclose (file) != 0) return StorageStatus::WriteError;
	if (Recheck (stop) != StorageStatus::Ok) return StorageStatus::WriteError;
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Exists (std::string_view name, bool & exists) const
{
	exists = false;
	if (!IsOpen () || !IsSafeLeafName (name)) return StorageStatus::Invalid;
	std::wstring wideName;
	if (!Utf8ToWide (name, wideName)) return StorageStatus::Invalid;
	if (Recheck () != StorageStatus::Ok) return StorageStatus::Unsafe;
	HANDLE raw = CreateFileW (Extended (m_Windows->path + L"\\" + wideName).c_str (), FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (raw == INVALID_HANDLE_VALUE)
	{
		const auto error = GetLastError ();
		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return StorageStatus::Ok;
		return StorageStatus::Unsafe;
	}
	CloseHandle (raw);
	exists = true;
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::List (std::vector<std::string> & names) const
{
	names.clear ();
	if (!IsOpen () || Recheck () != StorageStatus::Ok) return StorageStatus::Unsafe;
	WIN32_FIND_DATAW data { };
	const auto pattern = m_Windows->path + L"\\*";
	HANDLE search = FindFirstFileExW (Extended (pattern).c_str (), FindExInfoStandard, &data, FindExSearchNameMatch,
		nullptr, 0);
	if (search == INVALID_HANDLE_VALUE)
		return GetLastError () == ERROR_FILE_NOT_FOUND ? StorageStatus::Ok : StorageStatus::Unsafe;
	auto closeFind = i2p::modern::ScopeExit ([search] { FindClose (search); });
	std::vector<std::string> found;
	do
	{
		const std::wstring_view leaf (data.cFileName);
		if (leaf == L"." || leaf == L"..") continue;
		std::string encoded;
		if (!WideToUtf8 (leaf, encoded) || !IsSafeLeafName (encoded))
		{
			names.clear ();
			return StorageStatus::Unsafe;
		}
		if (found.size () >= 4096)
		{
			names.clear ();
			return StorageStatus::TooLarge;
		}
		found.push_back (std::move (encoded));
	} while (FindNextFileW (search, &data));
	if (GetLastError () != ERROR_NO_MORE_FILES)
	{
		names.clear ();
		return StorageStatus::Unsafe;
	}
	names.swap (found);
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Read (std::string_view name, std::size_t limit, std::string & data,
	std::stop_token stop) const
{
	CleanseString (data);
	if (!IsOpen () || !IsSafeLeafName (name)) return StorageStatus::Invalid;
	std::wstring wideName;
	if (!Utf8ToWide (name, wideName)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok) return StorageStatus::Unsafe;
	const auto path = m_Windows->path + L"\\" + wideName;
	HANDLE raw = CreateFileW (Extended (path).c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (raw == INVALID_HANDLE_VALUE)
		return GetLastError () == ERROR_FILE_NOT_FOUND || GetLastError () == ERROR_PATH_NOT_FOUND
			? StorageStatus::Missing
			: StorageStatus::Unsafe;
	Handle file (raw);
	BY_HANDLE_FILE_INFORMATION before { };
	if (!PrivateFileInformation (raw, UserSid (m_Windows->user), before)) return StorageStatus::Unsafe;
	if (before.nFileSizeHigh || static_cast<std::size_t> (before.nFileSizeLow) > limit)
		return StorageStatus::TooLarge;
	std::string result;
	try
	{
		result.assign (static_cast<std::size_t> (before.nFileSizeLow), '\0');
	}
	catch (...)
	{
		return StorageStatus::WriteError;
	}
	DWORD offset = 0;
	while (offset < before.nFileSizeLow)
	{
		if (stop.stop_requested ())
		{
			CleanseString (result);
			return StorageStatus::Unsafe;
		}
		DWORD count = 0;
		const DWORD remaining = before.nFileSizeLow - offset;
		if (!ReadFile (raw, result.data () + offset, remaining, &count, nullptr) || !count)
		{
			CleanseString (result);
			return StorageStatus::Unsafe;
		}
		offset += count;
	}
	char extra = 0;
	DWORD extraCount = 0;
	BY_HANDLE_FILE_INFORMATION after { };
	if (stop.stop_requested () || !ReadFile (raw, &extra, 1, &extraCount, nullptr) || extraCount != 0
		|| !GetFileInformationByHandle (raw, &after) || !SameRevision (before, after)
		|| !PrivateFileInformation (raw, UserSid (m_Windows->user), after))
	{
		CleanseString (result);
		return StorageStatus::Changed;
	}
	HANDLE entryRaw = CreateFileW (Extended (path).c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (entryRaw == INVALID_HANDLE_VALUE)
	{
		CleanseString (result);
		return StorageStatus::Changed;
	}
	BY_HANDLE_FILE_INFORMATION entry { };
	const bool sameEntry = GetFileInformationByHandle (entryRaw, &entry);
	CloseHandle (entryRaw);
	if (!sameEntry || !SameRevision (before, entry) || Recheck (stop) != StorageStatus::Ok)
	{
		CleanseString (result);
		return StorageStatus::Changed;
	}
	data.swap (result);
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Publish (std::string_view name, std::string_view temporary, bool replace,
	std::string_view data, std::stop_token stop) const
{
	if (!IsOpen () || !IsSafeLeafName (name) || !IsSafeLeafName (temporary)) return StorageStatus::Invalid;
	if (data.size () > static_cast<std::size_t> (std::numeric_limits<DWORD>::max ())) return StorageStatus::TooLarge;
	std::wstring wideName, wideTemp;
	if (!Utf8ToWide (name, wideName) || !Utf8ToWide (temporary, wideTemp)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok || stop.stop_requested ()) return StorageStatus::Unsafe;
	const auto user = UserSid (m_Windows->user);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (!BuildPrivateSecurity (user, false, descriptor)) return StorageStatus::Unsafe;
	auto release = i2p::modern::ScopeExit ([descriptor] { if (descriptor) LocalFree (descriptor); });
	SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	const auto tempPath = m_Windows->path + L"\\" + wideTemp;
	HANDLE raw = CreateFileW (Extended (tempPath).c_str (),
		GENERIC_WRITE | READ_CONTROL | FILE_READ_ATTRIBUTES | DELETE, 0, &attributes, CREATE_NEW,
		FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr);
	if (raw == INVALID_HANDLE_VALUE)
		return GetLastError () == ERROR_FILE_EXISTS || GetLastError () == ERROR_ALREADY_EXISTS
			? StorageStatus::Changed
			: StorageStatus::WriteError;
	Handle stage (raw);
	bool published = false;
	auto cleanup = i2p::modern::ScopeExit ([&]
	{
		if (!published && raw != INVALID_HANDLE_VALUE)
		{
			FILE_DISPOSITION_INFO removal { TRUE };
			SetFileInformationByHandle (raw, FileDispositionInfo, &removal, sizeof (removal));
		}
	});
	BY_HANDLE_FILE_INFORMATION original { };
	if (!PrivateFileInformation (raw, user, original)) return StorageStatus::Unsafe;
	std::size_t offset = 0;
	while (offset < data.size ())
	{
		if (stop.stop_requested ()) return StorageStatus::Unsafe;
		const DWORD chunk = static_cast<DWORD> (std::min<std::size_t> (data.size () - offset,
			static_cast<std::size_t> (std::numeric_limits<DWORD>::max ())));
		DWORD written = 0;
		if (!WriteFile (raw, data.data () + offset, chunk, &written, nullptr) || !written)
			return StorageStatus::WriteError;
		offset += written;
	}
	if (!FlushFileBuffers (raw)) return StorageStatus::WriteError;
	BY_HANDLE_FILE_INFORMATION written { };
	if (!GetFileInformationByHandle (raw, &written) || !PrivateFileInformation (raw, user, written)
		|| written.nFileSizeHigh || static_cast<std::size_t> (written.nFileSizeLow) != data.size ())
		return StorageStatus::WriteError;
	const auto targetPath = m_Windows->path + L"\\" + wideName;
	if (replace)
	{
		HANDLE target = CreateFileW (Extended (targetPath).c_str (), GENERIC_READ | READ_CONTROL, 0, nullptr,
			OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (target != INVALID_HANDLE_VALUE)
		{
			BY_HANDLE_FILE_INFORMATION existing { };
			const bool safe = PrivateFileInformation (target, user, existing)
				&& !(existing.dwFileAttributes & FILE_ATTRIBUTE_READONLY);
			CloseHandle (target);
			if (!safe) return StorageStatus::Unsafe;
		}
		else if (GetLastError () != ERROR_FILE_NOT_FOUND && GetLastError () != ERROR_PATH_NOT_FOUND)
			return StorageStatus::Unsafe;
	}
	const auto renamePath = Extended (targetPath);
	const auto length = static_cast<DWORD> (renamePath.size () * sizeof (wchar_t));
	const auto capacity = static_cast<DWORD> (sizeof (FILE_RENAME_INFO) + length);
	auto * request = static_cast<FILE_RENAME_INFO *> (LocalAlloc (LPTR, capacity));
	if (!request) return StorageStatus::WriteError;
	auto releaseRequest = i2p::modern::ScopeExit ([request] { LocalFree (request); });
	request->ReplaceIfExists = static_cast<BOOLEAN> (replace);
	request->FileNameLength = length;
	std::memcpy (request->FileName, renamePath.data (), length);
	if (!SetFileInformationByHandle (raw, FileRenameInfo, request, capacity))
	{
		const auto error = GetLastError ();
		return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS || error == ERROR_ACCESS_DENIED
			? StorageStatus::Changed
			: StorageStatus::WriteError;
	}
	published = true;
	BY_HANDLE_FILE_INFORMATION finalInfo { };
	if (!GetFileInformationByHandle (raw, &finalInfo) || !PrivateFileInformation (raw, user, finalInfo)
		|| finalInfo.dwVolumeSerialNumber != written.dwVolumeSerialNumber
		|| finalInfo.nFileIndexHigh != written.nFileIndexHigh || finalInfo.nFileIndexLow != written.nFileIndexLow
		|| finalInfo.nFileSizeHigh != written.nFileSizeHigh || finalInfo.nFileSizeLow != written.nFileSizeLow
		|| Recheck (stop) != StorageStatus::Ok)
		return StorageStatus::WriteError;
	return StorageStatus::Ok;
}

bool RootsOverlap (const PrivateDirectory & left, const PrivateDirectory & right) noexcept
{
	if (left.Trail ().empty () || right.Trail ().empty ()) return false;
	const auto rightId = right.Id ();
	const auto leftId = left.Id ();
	if (std::ranges::find (left.Trail (), rightId) != left.Trail ().end ()) return true;
	return std::ranges::find (right.Trail (), leftId) != right.Trail ().end ();
}
#else
namespace
{
	using Identity = PrivateDirectory::Identity;

	bool SecureExec () noexcept
	{
		if (::getuid () != ::geteuid () || ::getgid () != ::getegid ()) return false;
#ifdef __linux__
		errno = 0;
		return ::getauxval (AT_SECURE) == 0 && !errno;
#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__APPLE__)
		return !::issetugid ();
#else
		return true;
#endif
	}

	bool OwnedDirectory (const struct stat & info) noexcept
	{
		return S_ISDIR (info.st_mode) && info.st_uid == ::geteuid () && (info.st_mode & 07777) == 0700;
	}

	bool PrivateFile (const struct stat & info, bool writing) noexcept
	{
		const auto mode = info.st_mode & 07777;
		return S_ISREG (info.st_mode) && info.st_nlink == 1 && info.st_uid == ::geteuid ()
			&& (mode == 0600 || (!writing && mode == 0400));
	}

	bool SameFile (const struct stat & left, const struct stat & right) noexcept
	{
		return left.st_dev == right.st_dev && left.st_ino == right.st_ino;
	}

	bool SameRevision (const struct stat & left, const struct stat & right) noexcept
	{
		return SameFile (left, right) && left.st_size == right.st_size && left.st_mode == right.st_mode
			&& left.st_uid == right.st_uid && left.st_nlink == right.st_nlink
#ifdef __APPLE__
			&& left.st_mtimespec.tv_sec == right.st_mtimespec.tv_sec
			&& left.st_mtimespec.tv_nsec == right.st_mtimespec.tv_nsec
			&& left.st_ctimespec.tv_sec == right.st_ctimespec.tv_sec
			&& left.st_ctimespec.tv_nsec == right.st_ctimespec.tv_nsec;
#else
			&& left.st_mtim.tv_sec == right.st_mtim.tv_sec && left.st_mtim.tv_nsec == right.st_mtim.tv_nsec
			&& left.st_ctim.tv_sec == right.st_ctim.tv_sec && left.st_ctim.tv_nsec == right.st_ctim.tv_nsec;
#endif
	}

	Identity IdentityOf (const struct stat & info) noexcept
	{
		return { static_cast<std::uintmax_t> (info.st_dev), static_cast<std::uintmax_t> (info.st_ino) };
	}
}

std::filesystem::path Utf8FilesystemPath (std::string_view utf8) noexcept
{
	try
	{
		if (utf8.find ('\0') != utf8.npos) return { };
		return std::filesystem::path (std::string (utf8));
	}
	catch (...)
	{
		return { };
	}
}

bool IsAbsoluteLocalPath (std::string_view path) noexcept
{
	if (path.size () < 2 || path.size () > 4096 || !path.starts_with ('/') || path.ends_with ('/')
		|| path.find ('\0') != path.npos)
		return false;
	std::size_t start = 1;
	while (start <= path.size ())
	{
		const auto end = path.find ('/', start);
		const auto component = path.substr (start, end == path.npos ? path.size () - start : end - start);
		if (!ValidPortableComponent (component)) return false;
		if (end == path.npos) break;
		start = end + 1;
		if (start == path.size ()) return false;
	}
	return true;
}

bool PathsOverlap (std::string_view left, std::string_view right) noexcept
{
	if (!IsAbsoluteLocalPath (left) || !IsAbsoluteLocalPath (right)) return false;
	const auto isPrefix = [] (std::string_view path, std::string_view root)
	{
		return path.starts_with (root) && (path.size () == root.size () || path[root.size ()] == '/');
	};
	return isPrefix (left, right) || isPrefix (right, left);
}

PrivateDirectory::~PrivateDirectory ()
{
	if (m_Directory >= 0) ::close (m_Directory);
}

PrivateDirectory::PrivateDirectory (PrivateDirectory && other) noexcept
	: m_Path (std::move (other.m_Path)), m_Trail (std::move (other.m_Trail)), m_Directory (other.m_Directory),
	  m_Locked (other.m_Locked)
{
	other.m_Directory = -1;
	other.m_Locked = false;
}

PrivateDirectory & PrivateDirectory::operator= (PrivateDirectory && other) noexcept
{
	if (this != &other)
	{
		if (m_Directory >= 0) ::close (m_Directory);
		m_Path = std::move (other.m_Path);
		m_Trail = std::move (other.m_Trail);
		m_Directory = other.m_Directory;
		m_Locked = other.m_Locked;
		other.m_Directory = -1;
		other.m_Locked = false;
	}
	return *this;
}

bool PrivateDirectory::IsOpen () const noexcept
{
	return m_Directory >= 0;
}

PrivateDirectory::Identity PrivateDirectory::Id () const noexcept
{
	return m_Trail.empty () ? Identity { 0, 0 } : m_Trail.back ();
}

int PrivateDirectory::Get () const noexcept
{
	return m_Directory;
}

StorageStatus PrivateDirectory::Open (std::string_view path, bool create, std::stop_token stop, bool * created)
{
	if (created) *created = false;
	if (m_Directory >= 0 || !SecureExec () || !IsAbsoluteLocalPath (path)) return StorageStatus::Invalid;
	constexpr int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
#ifdef O_PATH
	constexpr int traverse = O_PATH;
#else
	constexpr int traverse = O_RDONLY;
#endif
	int directory = ::open ("/", flags | traverse);
	if (directory < 0) return StorageStatus::Unsafe;
	auto rollback = i2p::modern::ScopeExit ([&]
	{
		if (directory >= 0) ::close (directory);
		m_Trail.clear ();
	});
	std::vector<Identity> trail;
	bool createdNow = false;
	std::string_view rest = path;
	rest.remove_prefix (1);
	while (!rest.empty ())
	{
		if (stop.stop_requested ()) return StorageStatus::Unsafe;
		const auto slash = rest.find ('/');
		const auto component = rest.substr (0, slash);
		const bool last = slash == std::string_view::npos;
		if (!ValidPortableComponent (component)) return StorageStatus::Invalid;
		if (last && create)
		{
			if (::mkdirat (directory, std::string (component).c_str (), 0700) == 0)
			{
				const int syncDirectory = ::openat (directory, ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
				if (syncDirectory < 0) return StorageStatus::WriteError;
				const bool synced = i2p::fs::SyncDirectory (syncDirectory);
				::close (syncDirectory);
				if (!synced) return StorageStatus::WriteError;
				createdNow = true;
			}
			else if (errno != EEXIST)
				return StorageStatus::WriteError;
		}
		const int child = ::openat (directory, std::string (component).c_str (),
			flags | (last ? O_RDONLY : traverse));
		if (child < 0) return StorageStatus::Unsafe;
		::close (directory);
		directory = child;
		struct stat info { };
		if (::fstat (directory, &info) || !S_ISDIR (info.st_mode)) return StorageStatus::Unsafe;
		trail.push_back (IdentityOf (info));
		if (last)
		{
			if (!OwnedDirectory (info)) return StorageStatus::Unsafe;
		}
		else if ((info.st_uid != 0 && info.st_uid != ::geteuid ())
			|| ((info.st_mode & 0022) && !(info.st_mode & S_ISVTX)))
			return StorageStatus::Unsafe;
		if (last) break;
		rest.remove_prefix (slash + 1);
	}
	if (trail.empty ()) return StorageStatus::Invalid;
	m_Path.assign (path);
	m_Trail.swap (trail);
	m_Directory = directory;
	directory = -1;
	if (created) *created = createdNow;
	rollback.dismiss ();
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::LockExclusive ()
{
	if (m_Directory < 0 || m_Locked) return StorageStatus::Unsafe;
	if (::flock (m_Directory, LOCK_EX | LOCK_NB) != 0) return StorageStatus::Unsafe;
	m_Locked = true;
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Recheck (std::stop_token stop) const
{
	if (m_Directory < 0 || m_Trail.empty () || stop.stop_requested ()) return StorageStatus::Unsafe;
	struct stat held { };
	if (::fstat (m_Directory, &held) || !OwnedDirectory (held) || IdentityOf (held) != m_Trail.back ())
		return StorageStatus::Unsafe;
	PrivateDirectory current;
	const auto status = current.Open (m_Path, false, stop);
	if (status != StorageStatus::Ok) return StorageStatus::Unsafe;
	return current.m_Trail == m_Trail ? StorageStatus::Ok : StorageStatus::Unsafe;
}

StorageStatus PrivateDirectory::OpenReadStream (std::string_view name, std::size_t limit, std::FILE *& stream,
	std::stop_token stop) const
{
	stream = nullptr;
	if (!IsSafeLeafName (name)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok) return StorageStatus::Unsafe;
	const std::string leaf (name);
	struct stat before { };
	if (::fstatat (m_Directory, leaf.c_str (), &before, AT_SYMLINK_NOFOLLOW))
		return errno == ENOENT ? StorageStatus::Missing : StorageStatus::Unsafe;
	if (!PrivateFile (before, false)) return StorageStatus::Unsafe;
	if (before.st_size < 0 || static_cast<std::uintmax_t> (before.st_size) > limit)
		return StorageStatus::TooLarge;
	const int fd = ::openat (m_Directory, leaf.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
	if (fd < 0) return errno == ENOENT ? StorageStatus::Missing : StorageStatus::Unsafe;
	struct stat info { };
	if (::fstat (fd, &info) || !SameRevision (before, info))
	{
		::close (fd);
		return StorageStatus::Unsafe;
	}
	std::FILE * file = ::fdopen (fd, "rb");
	if (!file)
	{
		::close (fd);
		return StorageStatus::Unsafe;
	}
	stream = file;
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::PublishStream (std::string_view name, std::string_view temporary, bool replace,
	const std::function<bool (std::FILE *)> & writer, std::stop_token stop) const
{
	if (!IsSafeLeafName (name) || !IsSafeLeafName (temporary) || !writer) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok || stop.stop_requested ()) return StorageStatus::Unsafe;
	const std::string leaf (name), temp (temporary);
	const int fd = ::openat (m_Directory, temp.c_str (), O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return errno == EEXIST ? StorageStatus::Changed : StorageStatus::WriteError;
	struct stat original { }, written { };
	if (::fstat (fd, &original) || !PrivateFile (original, true))
	{
		(void)::unlinkat (m_Directory, temp.c_str (), 0);
		::close (fd);
		return StorageStatus::Unsafe;
	}
	auto cleanup = i2p::modern::ScopeExit ([&]
	{
		struct stat entry { };
		if (!::fstatat (m_Directory, temp.c_str (), &entry, AT_SYMLINK_NOFOLLOW) && SameFile (entry, original))
			(void)::unlinkat (m_Directory, temp.c_str (), 0);
	});
	std::FILE * file = ::fdopen (fd, "w+b");
	if (!file)
	{
		::close (fd);
		return StorageStatus::Unsafe;
	}
	bool successful = false;
	try
	{
		successful = writer (file) && !std::ferror (file) && std::fflush (file) == 0;
	}
	catch (...)
	{
		successful = false;
	}
	if (!successful || stop.stop_requested ())
	{
		std::fclose (file);
		return stop.stop_requested () ? StorageStatus::Unsafe : StorageStatus::WriteError;
	}
	// Regular-file durability remains strict; the directory policy below
	// applies only to directory descriptors.
	if (::fsync (fd))
	{
		std::fclose (file);
		return StorageStatus::WriteError;
	}
	if (std::fclose (file) != 0) return StorageStatus::WriteError;
	// Capture the published staging revision after the stream is closed,
	// then compare that exact file with the final directory entry.
	if (::fstatat (m_Directory, temp.c_str (), &written, AT_SYMLINK_NOFOLLOW)
		|| !SameFile (original, written) || !PrivateFile (written, true) || written.st_size < 0)
		return StorageStatus::WriteError;
	if (replace)
	{
		struct stat existing { };
		if (!::fstatat (m_Directory, leaf.c_str (), &existing, AT_SYMLINK_NOFOLLOW))
		{
			if (!PrivateFile (existing, true)) return StorageStatus::Unsafe;
		}
		else if (errno != ENOENT)
			return StorageStatus::Unsafe;
		if (::renameat (m_Directory, temp.c_str (), m_Directory, leaf.c_str ())) return StorageStatus::Changed;
	}
	else
	{
		if (::linkat (m_Directory, temp.c_str (), m_Directory, leaf.c_str (), 0)) return StorageStatus::Changed;
		if (::unlinkat (m_Directory, temp.c_str (), 0)) return StorageStatus::WriteError;
	}
	cleanup.dismiss ();
	struct stat root { }, current { };
	if (::fstat (m_Directory, &root) || !OwnedDirectory (root)
		|| ::fstatat (m_Directory, leaf.c_str (), &current, AT_SYMLINK_NOFOLLOW)
		|| !SameFile (written, current) || !PrivateFile (current, true)
		|| current.st_mode != written.st_mode || current.st_uid != written.st_uid
		|| current.st_size != written.st_size)
		return StorageStatus::WriteError;
	if (!i2p::fs::SyncDirectory (m_Directory)) return StorageStatus::WriteError;
	return Recheck (stop) == StorageStatus::Ok ? StorageStatus::Ok : StorageStatus::WriteError;
}

StorageStatus PrivateDirectory::Exists (std::string_view name, bool & exists) const
{
	exists = false;
	if (!IsSafeLeafName (name)) return StorageStatus::Invalid;
	if (m_Directory < 0) return StorageStatus::Unsafe;
	struct stat info { };
	if (!::fstatat (m_Directory, std::string (name).c_str (), &info, AT_SYMLINK_NOFOLLOW))
	{
		exists = true;
		return StorageStatus::Ok;
	}
	return errno == ENOENT ? StorageStatus::Ok : StorageStatus::Unsafe;
}

StorageStatus PrivateDirectory::List (std::vector<std::string> & names) const
{
	names.clear ();
	if (m_Directory < 0) return StorageStatus::Unsafe;
	const int descriptor = ::fcntl (m_Directory, F_DUPFD_CLOEXEC, 0);
	if (descriptor < 0) return StorageStatus::Unsafe;
	auto entries = ::fdopendir (descriptor);
	if (!entries)
	{
		::close (descriptor);
		return StorageStatus::Unsafe;
	}
	auto close = i2p::modern::ScopeExit ([entries] { ::closedir (entries); });
	std::vector<std::string> found;
	errno = 0;
	while (const auto * entry = ::readdir (entries))
	{
		const std::string_view leaf (entry->d_name);
		if (leaf == "." || leaf == "..") continue;
		if (!IsSafeLeafName (leaf) || found.size () >= 4096)
		{
			names.clear ();
			return found.size () >= 4096 ? StorageStatus::TooLarge : StorageStatus::Unsafe;
		}
		found.emplace_back (leaf);
		errno = 0;
	}
	if (errno)
	{
		names.clear ();
		return StorageStatus::Unsafe;
	}
	names.swap (found);
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Read (std::string_view name, std::size_t limit, std::string & data,
	std::stop_token stop) const
{
	CleanseString (data);
	if (!IsSafeLeafName (name)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok) return StorageStatus::Unsafe;
	const std::string leaf (name);
	struct stat before { }, info { };
	if (::fstatat (m_Directory, leaf.c_str (), &before, AT_SYMLINK_NOFOLLOW))
		return errno == ENOENT ? StorageStatus::Missing : StorageStatus::Unsafe;
	if (!PrivateFile (before, false)) return StorageStatus::Unsafe;
	if (before.st_size < 0 || static_cast<std::uintmax_t> (before.st_size) > limit)
		return StorageStatus::TooLarge;
	const int fd = ::openat (m_Directory, leaf.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
	if (fd < 0) return errno == ENOENT ? StorageStatus::Missing : StorageStatus::Unsafe;
	auto close = i2p::modern::ScopeExit ([fd] { ::close (fd); });
	if (::fstat (fd, &info) || !SameRevision (before, info)) return StorageStatus::Unsafe;
	std::string result (static_cast<std::size_t> (info.st_size), '\0');
	for (std::size_t offset = 0; offset < result.size ();)
	{
		if (stop.stop_requested ())
		{
			CleanseString (result);
			return StorageStatus::Unsafe;
		}
		const auto count = ::read (fd, result.data () + offset, result.size () - offset);
		if (count < 0 && errno == EINTR) continue;
		if (count <= 0)
		{
			CleanseString (result);
			return StorageStatus::Unsafe;
		}
		offset += static_cast<std::size_t> (count);
	}
	char extra = 0;
	if (stop.stop_requested () || ::read (fd, &extra, 1) != 0 || ::fstat (fd, &info)
		|| !SameRevision (before, info) || ::fstatat (m_Directory, leaf.c_str (), &info, AT_SYMLINK_NOFOLLOW)
		|| !SameRevision (before, info))
	{
		CleanseString (result);
		return StorageStatus::Changed;
	}
	struct stat root { };
	if (::fstat (m_Directory, &root) || !OwnedDirectory (root) || Recheck (stop) != StorageStatus::Ok)
	{
		CleanseString (result);
		return StorageStatus::Unsafe;
	}
	data.swap (result);
	return StorageStatus::Ok;
}

StorageStatus PrivateDirectory::Publish (std::string_view name, std::string_view temporary, bool replace,
	std::string_view data, std::stop_token stop) const
{
	if (!IsSafeLeafName (name) || !IsSafeLeafName (temporary)) return StorageStatus::Invalid;
	if (Recheck (stop) != StorageStatus::Ok || stop.stop_requested ()) return StorageStatus::Unsafe;
	const std::string leaf (name), temp (temporary);
	const int fd = ::openat (m_Directory, temp.c_str (), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return errno == EEXIST ? StorageStatus::Changed : StorageStatus::WriteError;
	auto close = i2p::modern::ScopeExit ([fd] { ::close (fd); });
	struct stat original { }, written { };
	if (::fstat (fd, &original) || !PrivateFile (original, true))
	{
		(void)::unlinkat (m_Directory, temp.c_str (), 0);
		return StorageStatus::Unsafe;
	}
	auto cleanup = i2p::modern::ScopeExit ([&]
	{
		struct stat entry { };
		if (!::fstatat (m_Directory, temp.c_str (), &entry, AT_SYMLINK_NOFOLLOW) && SameFile (entry, original))
			(void)::unlinkat (m_Directory, temp.c_str (), 0);
	});
	std::string_view remaining = data;
	while (!remaining.empty ())
	{
		if (stop.stop_requested ()) return StorageStatus::Unsafe;
		const auto count = ::write (fd, remaining.data (), remaining.size ());
		if (count < 0 && errno == EINTR) continue;
		if (count <= 0) return StorageStatus::WriteError;
		remaining.remove_prefix (static_cast<std::size_t> (count));
	}
	// Regular-file durability remains strict; the directory policy below
	// applies only to directory descriptors.
	if (::fsync (fd))
		return StorageStatus::WriteError;
	close.dismiss ();
	if (::close (fd) != 0) return StorageStatus::WriteError;
	if (::fstatat (m_Directory, temp.c_str (), &written, AT_SYMLINK_NOFOLLOW)
		|| !SameFile (original, written) || !PrivateFile (written, true)
		|| written.st_size != static_cast<off_t> (data.size ()))
		return StorageStatus::WriteError;
	if (replace)
	{
		struct stat existing { };
		if (!::fstatat (m_Directory, leaf.c_str (), &existing, AT_SYMLINK_NOFOLLOW))
		{
			if (!PrivateFile (existing, true)) return StorageStatus::Unsafe;
		}
		else if (errno != ENOENT)
			return StorageStatus::Unsafe;
		if (::renameat (m_Directory, temp.c_str (), m_Directory, leaf.c_str ())) return StorageStatus::Changed;
	}
	else
	{
		if (::linkat (m_Directory, temp.c_str (), m_Directory, leaf.c_str (), 0)) return StorageStatus::Changed;
		if (::unlinkat (m_Directory, temp.c_str (), 0)) return StorageStatus::WriteError;
	}
	cleanup.dismiss ();
	struct stat root { }, current { };
	if (::fstat (m_Directory, &root) || !OwnedDirectory (root)
		|| ::fstatat (m_Directory, leaf.c_str (), &current, AT_SYMLINK_NOFOLLOW)
		|| !SameFile (written, current) || !PrivateFile (current, true)
		|| current.st_mode != written.st_mode || current.st_uid != written.st_uid
		|| current.st_size != static_cast<off_t> (data.size ()))
		return StorageStatus::WriteError;
	if (!i2p::fs::SyncDirectory (m_Directory))
		return StorageStatus::WriteError;
	return Recheck (stop) == StorageStatus::Ok ? StorageStatus::Ok : StorageStatus::WriteError;
}

bool RootsOverlap (const PrivateDirectory & left, const PrivateDirectory & right) noexcept
{
	if (left.Trail ().empty () || right.Trail ().empty ()) return false;
	const auto rightId = right.Id ();
	const auto leftId = left.Id ();
	if (std::ranges::find (left.Trail (), rightId) != left.Trail ().end ()) return true;
	return std::ranges::find (right.Trail (), leftId) != right.Trail ().end ();
}
#endif
}
