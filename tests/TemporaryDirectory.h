/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Private scratch space for one test process and its workers.
 */
#ifndef OPENI2PD_TEST_TEMPORARY_DIRECTORY_H
#define OPENI2PD_TEST_TEMPORARY_DIRECTORY_H

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <random>
#include <vector>
#else
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "Modern.h"

namespace i2p::test
{
// Declare before any object that can still use the tree during shutdown.
// Never adopt a preexisting name, including a symlink or reparse point.
class TemporaryDirectory final
{
public:
	TemporaryDirectory ()
	{
		const auto base = std::filesystem::temp_directory_path ();
#ifdef _WIN32
		PSECURITY_DESCRIPTOR descriptor = PrivateSecurity ();
		auto release = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
		SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
		std::random_device entropy;
		for (unsigned attempt = 0; attempt < 16; ++attempt)
		{
			const auto suffix = std::to_wstring (entropy ()) + L"-" + std::to_wstring (entropy ());
			m_Path = base / (L"openi2pd-test-" + suffix);
			if (CreateDirectoryW (m_Path.c_str (), &attributes))
			{
				if (!Inspect (m_Identity)) throw std::runtime_error ("Unsafe Windows test directory");
				return;
			}
			if (GetLastError () != ERROR_ALREADY_EXISTS) break;
		}
		throw std::runtime_error ("Cannot create a private Windows test directory");
#else
		const auto parent = std::filesystem::canonical (base);
		struct stat info { };
		if (::lstat (parent.c_str (), &info) || !S_ISDIR (info.st_mode)
			|| (info.st_uid != 0 && info.st_uid != ::geteuid ())
			|| ((info.st_mode & 0022) && !(info.st_mode & S_ISVTX)))
			throw std::runtime_error ("Unsafe temporary directory parent");
		auto name = (parent / "openi2pd-test-XXXXXX").string ();
		if (!::mkdtemp (name.data ())) throw std::runtime_error ("Cannot create a private test directory");
		m_Path = name;
		if (!Inspect (m_Identity)) throw std::runtime_error ("Unsafe POSIX test directory");
#endif
	}

	TemporaryDirectory (const TemporaryDirectory &) = delete;
	TemporaryDirectory & operator= (const TemporaryDirectory &) = delete;

	~TemporaryDirectory ()
	{
#ifdef _WIN32
		BY_HANDLE_FILE_INFORMATION current { };
		if (!Inspect (current) || current.dwVolumeSerialNumber != m_Identity.dwVolumeSerialNumber
			|| current.nFileIndexHigh != m_Identity.nFileIndexHigh || current.nFileIndexLow != m_Identity.nFileIndexLow)
			return;
#else
		// fork() copies this guard. Only the creator owns cleanup.
		if (::getpid () != m_Creator) return;
		struct stat current { };
		if (!Inspect (current) || current.st_dev != m_Identity.st_dev || current.st_ino != m_Identity.st_ino) return;
#endif
		std::error_code error;
		std::filesystem::remove_all (m_Path, error);
		if (error) std::fprintf (stderr, "temporary directory cleanup error %d\n", error.value ());
		assert (!error);
	}

	[[nodiscard]] const std::filesystem::path & Path () const noexcept { return m_Path; }

	// Keep traversal probes and sibling files inside the private tree even if a
	// worker accidentally accepts a request for its parent.
	/// Create a directory that satisfies the platform private-directory
	/// contract (protected user/SYSTEM DACL on Windows; inherited POSIX
	/// mkdir semantics elsewhere).
	void CreatePrivateSubdirectory (const std::filesystem::path & path) const
	{
#ifdef _WIN32
		PSECURITY_DESCRIPTOR descriptor = PrivateSecurity ();
		auto release = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
		SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
		if (!CreateDirectoryW (path.c_str (), &attributes))
			throw std::runtime_error ("Cannot create private test subdirectory");
#else
		if (::mkdir (path.c_str (), 0700) != 0)
			throw std::runtime_error ("Cannot create test subdirectory");
		if (::chmod (path.c_str (), 0700) != 0)
		{
			(void) ::rmdir (path.c_str ());
			throw std::runtime_error ("Cannot secure test subdirectory");
		}
#endif
	}

	[[nodiscard]] std::filesystem::path CreateWorkerRoot () const
	{
		const auto root = m_Path / "worker";
		CreatePrivateSubdirectory (root);
		return root;
	}

private:
	std::filesystem::path m_Path;
#ifdef _WIN32
	BY_HANDLE_FILE_INFORMATION m_Identity { };

	static PSECURITY_DESCRIPTOR PrivateSecurity ()
	{
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token))
			throw std::runtime_error ("Cannot open the test process token");
		auto close = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size)
			throw std::runtime_error ("Cannot size the test process identity");
		std::vector<BYTE> bytes (size);
		if (!GetTokenInformation (token, TokenUser, bytes.data (), size, &size))
			throw std::runtime_error ("Cannot read the test process identity");
		LPWSTR sid = nullptr;
		if (!ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER *> (bytes.data ())->User.Sid, &sid))
			throw std::runtime_error ("Cannot encode the test process identity");
		auto release = i2p::modern::ScopeExit ([&] { LocalFree (sid); });
		// Protect the root from inherited grants. Children inherit user and SYSTEM access.
		const std::wstring sddl = L"O:" + std::wstring (sid) + L"D:P(A;OICI;FA;;;" + sid + L")(A;OICI;FA;;;SY)";
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
			throw std::runtime_error ("Cannot build the test directory DACL");
		return descriptor;
	}

	bool Inspect (BY_HANDLE_FILE_INFORMATION & info) const noexcept
	{
		const auto handle = CreateFileW (m_Path.c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
			nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (handle == INVALID_HANDLE_VALUE) return false;
		auto close = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
		DWORD flags = 0;
		return GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
			&& (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			&& !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
			&& GetVolumeInformationByHandleW (handle, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
			&& (flags & FILE_PERSISTENT_ACLS);
	}
#else
	const pid_t m_Creator = ::getpid ();
	struct stat m_Identity { };

	bool Inspect (struct stat & info) const noexcept
	{
		return !::lstat (m_Path.c_str (), &info) && S_ISDIR (info.st_mode) && info.st_uid == ::geteuid ()
			&& (info.st_mode & 0777) == 0700;
	}
#endif
};
} // namespace i2p::test

#endif
