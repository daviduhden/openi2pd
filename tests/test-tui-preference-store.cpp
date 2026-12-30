/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Native console preference storage in disposable user profiles.
 */

#include "tui/Preferences.h"
#include "TemporaryDirectory.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
namespace fs = std::filesystem;
using i2p::tui::ui::Preferences;
using i2p::tui::ui::PreferenceStore;
using Status = PreferenceStore::Status;

// The standalone test never consults the real user environment for
// a configuration path. Failure to redirect must stop the process
// before any storage operation, independently of assertion flags.
void UseHome (const fs::path & path)
{
#ifdef _WIN32
	if (!SetEnvironmentVariableW (L"LOCALAPPDATA", path.c_str ()))
#else
	if (::setenv ("HOME", path.c_str (), 1))
#endif
		throw std::runtime_error ("Cannot select a disposable console profile");
}

void Write (const fs::path & path, std::string_view text)
{
	std::ofstream out (path, std::ios::binary | std::ios::trunc);
	out << text;
	out.close ();
	assert (out);
}

std::string Contents (const fs::path & path)
{
	std::ifstream in (path, std::ios::binary);
	assert (in);
	return { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char> () };
}

void TestPublication (const fs::path & home)
{
	const auto config = home / ".openi2pd-tui.conf";
	const auto keys = home / ".openi2pd-tui.keys";
	const auto temporary = home / ".openi2pd-tui.tmp";
	Preferences vi;
	assert (!vi.Load ("[tui]\nkeymap = vi\nlanguage = es\n"
		"[tui.keybindings.vi]\nF8 = refresh-current-view\n"
		"[tui.keybindings.emacs]\nF7 = open-dashboard\n"));
	const auto text = vi.Serialize ();
	const auto bindings = vi.Serialize (true);
	assert (bindings.find ("F8") != bindings.npos && bindings.find ("F7") == bindings.npos);
	assert (bindings.find ("language") == bindings.npos);
	Preferences defaults;
	const auto original = defaults.Serialize ();
	PreferenceStore store, other;
	std::string data = "old";
	assert (store.Save (text, false) == Status::Unavailable);
	assert (store.Read (data) == Status::Missing && data.empty ());
	assert (other.Read (data) == Status::Missing);
	assert (fs::is_empty (home));
	assert (store.Save ("[tui]\nsocket = /ignored\n", false) == Status::Unsafe);
	assert (store.Save (std::string (Preferences::FileLimit + 1, '\n'), false) == Status::TooLarge);
	assert (store.Save (text, true) == Status::Unsafe);
	assert (fs::is_empty (home));
	assert (store.Save (original, false) == Status::Ok);
	assert (other.Save (text, false) == Status::Changed);
	assert (other.Read (data) == Status::Ok && data == original);
	assert (store.Save (text, false) == Status::Ok);
	assert (other.Save (original, false) == Status::Changed);
	assert (other.Read (data) == Status::Ok && data == text);

	// Even an equal-byte replacement gets a distinct identity.
	assert (store.Save (text, false) == Status::Ok);
	assert (other.Save (original, false) == Status::Changed);
	assert (Contents (config) == text && !fs::exists (temporary));
	assert (store.Save (bindings, true) == Status::Ok);
	assert (store.Save (defaults.Serialize (true), true) == Status::Changed);
	assert (Contents (keys) == bindings && Contents (config) == text);
#ifndef _WIN32
	struct stat info { };
	for (const auto & leaf : { config, keys })
	{
		assert (!::lstat (leaf.c_str (), &info) && S_ISREG (info.st_mode));
		assert (info.st_uid == ::geteuid () && (info.st_mode & 07777) == 0600 && info.st_nlink == 1);
	}
#endif
	Write (temporary, "occupied");
	assert (store.Save (original, false) == Status::WriteError);
	assert (Contents (temporary) == "occupied" && Contents (config) == text);
	fs::remove (temporary);

	// Editing in place preserves the inode. Check the bytes too.
	vi.language = "ru";
	const auto edited = vi.Serialize ();
	assert (edited.size () == text.size () && edited != text);
	Write (config, edited);
	assert (store.Save (original, false) == Status::Changed);
	assert (Contents (config) == edited && !fs::exists (temporary));
	Write (config, original);
	assert (store.Save (text, false) == Status::Changed);
	assert (Contents (config) == original && !fs::exists (temporary));
	assert (store.Read (data) == Status::Ok && data == original);
	fs::remove (config);
	assert (store.Save (text, false) == Status::Changed && !fs::exists (config));
	assert (store.Read (data) == Status::Missing);
	assert (store.Save (text, false) == Status::Ok);
}

void TestBoundsAndIdentity (const fs::path & home)
{
	const auto config = home / ".openi2pd-tui.conf";
	const auto text = Preferences ().Serialize ();
	PreferenceStore store;
	std::string data;
	Write (config, "[tui]\nkeymap = unknown\n");
	assert (store.Read (data) == Status::Ok && Preferences ().Load (data) == 2);
	assert (store.Save (text, false) == Status::Unsafe && Contents (config) == data);
	Write (config, std::string (Preferences::FileLimit, '\n'));
	assert (store.Read (data) == Status::Ok && data.size () == Preferences::FileLimit);
	Write (config, std::string (Preferences::FileLimit + 1, '\n'));
	assert (store.Read (data) == Status::TooLarge && data.empty ());
	assert (store.Save (text, false) == Status::Unavailable);
	assert (fs::file_size (config) == Preferences::FileLimit + 1);
	Write (config, text);

	const auto alias = home / "second-link";
	assert (store.Read (data) == Status::Ok);
	fs::create_hard_link (config, alias);
	assert (store.Save (text, false) == Status::Unsafe);
	assert (fs::equivalent (config, alias) && Contents (alias) == text);
	assert (store.Read (data) == Status::Unsafe && data.empty ());
	fs::remove (alias);
	fs::remove (config);
	assert (store.Read (data) == Status::Missing);
	i2p::test::TemporaryDirectory replacement;
	UseHome (replacement.Path ());
	assert (store.Save (text, false) == Status::Changed);
	assert (store.Save (Preferences ().Serialize (true), true) == Status::Changed);
	assert (fs::is_empty (replacement.Path ()));
	UseHome (home);
	assert (store.Save (text, false) == Status::Ok);
}

#ifdef _WIN32
// The parent permits replacement even if the leaf has only a read
// grant. The storage adapter must check the file's own access first.
void TestReadOnlyAcl (const fs::path & config)
{
	auto path = config.native ();
	PSID owner = nullptr;
	PACL original = nullptr;
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	assert (GetNamedSecurityInfoW (path.data (), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
				&owner, nullptr, &original, nullptr, &descriptor) == ERROR_SUCCESS);
	assert (owner && original && descriptor);
	alignas (DWORD) std::array<BYTE, sizeof (ACL) + 2 * (sizeof (ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE)> bytes { };
	auto * acl = reinterpret_cast<ACL *> (bytes.data ());
	assert (InitializeAcl (acl, static_cast<DWORD> (bytes.size ()), ACL_REVISION));
	assert (AddAccessAllowedAce (acl, ACL_REVISION, FILE_GENERIC_READ, owner));
	const auto apply = [&] (PACL replacement)
	{
		return SetNamedSecurityInfoW (path.data (), SE_FILE_OBJECT,
			DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, replacement, nullptr);
	};
	assert (apply (acl) == ERROR_SUCCESS);
	PreferenceStore store;
	std::string data;
	assert (store.Read (data) == Status::Ok);
	assert (store.Save (data, false) == Status::Unsafe);
	assert (Contents (config) == data);
	// A protected ACL can still expose the file to other accounts.
	alignas (DWORD) std::array<BYTE, SECURITY_MAX_SID_SIZE> everyone { };
	DWORD size = static_cast<DWORD> (everyone.size ());
	assert (CreateWellKnownSid (WinWorldSid, nullptr, everyone.data (), &size));
	assert (AddAccessAllowedAce (acl, ACL_REVISION, FILE_GENERIC_READ, everyone.data ()));
	assert (apply (acl) == ERROR_SUCCESS);
	assert (store.Read (data) == Status::Unsafe && data.empty ());
	assert (apply (original) == ERROR_SUCCESS);
	LocalFree (descriptor);
}
#endif

void TestPlatformSafety (const fs::path & home)
{
	PreferenceStore store;
	std::string data;
	const auto config = home / ".openi2pd-tui.conf";
	const auto text = Preferences ().Serialize ();
	assert (store.Read (data) == Status::Ok);
#ifdef _WIN32
	TestReadOnlyAcl (config);
	// A reader that denies writes must prevent replacement even
	// when the directory itself would permit creating a new file.
	const auto reader = CreateFileW (config.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	assert (reader != INVALID_HANDLE_VALUE);
	assert (store.Read (data) == Status::Ok);
	assert (store.Save (text, false) == Status::Unsafe);
	assert (CloseHandle (reader));
	assert (Contents (config) == data && !fs::exists (home / ".openi2pd-tui.tmp"));
	assert (SetFileAttributesW (config.c_str (), FILE_ATTRIBUTE_READONLY));
	assert (store.Save (text, false) == Status::Unsafe);
	assert (SetFileAttributesW (config.c_str (), FILE_ATTRIBUTE_NORMAL));
	assert (ImpersonateSelf (SecurityIdentification));
	const auto status = store.Read (data);
	if (!RevertToSelf ()) std::abort ();
	assert (status == Status::Unsafe && data.empty ());
	fs::remove (config);
	// A regular file inheriting its parent's ACL is insufficient.
	Write (config, text);
	assert (store.Read (data) == Status::Unsafe);
	fs::remove (config);
	const auto keys = home / ".openi2pd-tui.keys";
	const auto contents = Contents (keys);
	assert (store.Read (data) == Status::Missing);
	if (CreateSymbolicLinkW (config.c_str (), keys.c_str (), 0))
	{
		assert (store.Save (text, false) == Status::Unsafe);
		assert (store.Read (data) == Status::Unsafe && Contents (keys) == contents);
	}
	else
	{
		const auto error = GetLastError ();
		assert (error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_ACCESS_DENIED);
		std::fputs ("Windows symbolic link privilege unavailable, reparse case skipped\n", stderr);
	}
	UseHome (L"\\\\?\\C:\\invalid");
	assert (store.Read (data) == Status::Unsafe);
#else
	// An exclusive stage may be created under a stricter umask.
	// Never publish a profile that would then be unreadable.
	const mode_t mask = ::umask (0777);
	const auto refused = store.Save (text, false);
	::umask (mask);
	assert (refused == Status::Unsafe && Contents (config) == data && !fs::exists (home / ".openi2pd-tui.tmp"));
	assert (!::chmod (config.c_str (), 0400));
	assert (store.Read (data) == Status::Ok && store.Save (text, false) == Status::Unsafe);
	assert (!::chmod (config.c_str (), 0640));
	assert (store.Read (data) == Status::Unsafe);
	fs::remove (config);
	assert (!::mkfifo (config.c_str (), 0600));
	assert (store.Read (data) == Status::Unsafe);
	fs::remove (config);

	const auto target = home / "synthetic";
	Write (target, "kept");
	assert (!::chmod (target.c_str (), 0600));
	assert (store.Read (data) == Status::Missing);
	fs::create_symlink (target, config);
	assert (store.Save (text, false) == Status::Unsafe);
	assert (store.Read (data) == Status::Unsafe && Contents (target) == "kept");
	fs::remove (config);
	assert (store.Read (data) == Status::Missing);
	const auto temporary = home / ".openi2pd-tui.tmp";
	fs::create_symlink (target, temporary);
	assert (store.Save (text, false) == Status::WriteError);
	assert (fs::is_symlink (temporary) && Contents (target) == "kept");
	fs::remove (temporary);
	const auto keys = home / ".openi2pd-tui.keys";
	fs::remove (keys);
	fs::create_symlink (target, keys);
	assert (store.Save (Preferences ().Serialize (true), true) == Status::Changed);
	assert (fs::is_symlink (keys) && Contents (target) == "kept");
	assert (!::chmod (home.c_str (), 0770));
	assert (store.Save (text, false) == Status::Unsafe && !fs::exists (config));
	assert (store.Read (data) == Status::Unsafe);
	assert (!::chmod (home.c_str (), 0700));
	const auto alias = home / "alias";
	fs::create_directory_symlink (home, alias);
	UseHome (alias);
	assert (store.Read (data) == Status::Unsafe);
	fs::remove (alias);
#endif
	UseHome (home / ".." / home.filename ());
	assert (store.Read (data) == Status::Unsafe);
	UseHome ("relative");
	assert (store.Read (data) == Status::Unsafe);
	UseHome (home);
}
}

int main ()
{
	i2p::test::TemporaryDirectory scratch;
	UseHome (scratch.Path ());
	TestPublication (scratch.Path ());
	TestBoundsAndIdentity (scratch.Path ());
	TestPlatformSafety (scratch.Path ());
}
