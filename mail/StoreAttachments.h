/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: explicit private file exchange.
 */

#pragma once

#include "Smtp.h"
#include "../applications/PrivateStorage.h"
#include "../libi2pd/Modern.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <openssl/crypto.h>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifndef _WIN32
#include "../libi2pd/FS.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/auxv.h>
#endif
#endif

namespace i2p::mail::workspace
{
inline constexpr size_t MaxStoredFiles = 256;
/// Restrict the local choice to one visible portable filename.
/// A MIME filename is never an operand of this adapter.
inline bool LocalName (std::string_view name)
{
	constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	return !name.empty () && name.size () <= MaxFilename && letters.find (name.front ()) != letters.npos
		&& !name.ends_with ('.')
		&& name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == name.npos
		&& i2p::app::IsSafeLeafName (name);
}

#ifdef _WIN32
/// Throw the mail failure vocabulary for a shared private-storage result.
inline void CheckPrivateStatus (i2p::app::StorageStatus status)
{
	if (status == i2p::app::StorageStatus::Ok) return;
	if (status == i2p::app::StorageStatus::Invalid) throw Failure { Reason::InvalidInput };
	if (status == i2p::app::StorageStatus::TooLarge) throw Failure { Reason::TooLarge };
	throw Failure { Reason::Protocol };
}

/// Pin a pre-existing owner-only directory with the shared Win32 backend
/// (protected DACL, persistent ACLs, pinned ancestors and reparse rejection).
class PrivateDirectory final
{
public:
	using Identity = i2p::app::PrivateDirectory::Identity;
	PrivateDirectory () = default;
	explicit PrivateDirectory (std::string_view path, std::stop_token stop = { })
	{
		if (!path.empty ()) Open (path, stop);
	}
	PrivateDirectory (const PrivateDirectory &) = delete;
	PrivateDirectory & operator= (const PrivateDirectory &) = delete;

	bool IsOpen () const noexcept { return m_Directory.IsOpen (); }
	const i2p::app::PrivateDirectory & Native () const noexcept { return m_Directory; }
	i2p::app::PrivateDirectory & Native () noexcept { return m_Directory; }
	const std::vector<Identity> & Trail () const noexcept { return m_Directory.Trail (); }

	void Open (std::string_view path, std::stop_token stop)
	{
		const auto status = m_Directory.Open (path, false, stop);
		if (status == i2p::app::StorageStatus::Invalid) Require (false, Reason::InvalidInput);
		CheckPrivateStatus (status);
	}

	static std::optional<Identity> CheckRoots (const PrivateDirectory & drafts, const PrivateDirectory & files,
		std::string_view keys, std::stop_token stop = { })
	{
		const PrivateDirectory home (keys, stop);
		const std::array roots { &drafts, &files, &home };
		for (std::size_t i = 0; i < roots.size (); ++i)
			for (std::size_t j = 0; j < roots.size (); ++j)
				if (j != i) Require (!i2p::app::RootsOverlap (roots[i]->m_Directory, roots[j]->m_Directory),
					Reason::InvalidInput);
		if (!home.m_Directory.IsOpen ()) return { };
		return home.m_Directory.Id ();
	}

private:
	i2p::app::PrivateDirectory m_Directory;
};

/// Common transfer primitive for attachments and saved drafts.
class PrivateFile final
{
	static constexpr std::string_view Temporary = ".openi2pd-mail.part";
public:
	static constexpr bool CanRemoveStage = false;
	static constexpr std::string_view StageName () noexcept { return Temporary; }

	/// The shared Windows backend has no leaf-delete primitive yet.
	/// Detect an interrupted stage so the UI can give manual guidance.
	static bool HasStage (const PrivateDirectory & store, std::stop_token stop = { })
	{
		Require (!stop.stop_requested ());
		CheckPrivateStatus (store.Native ().Recheck (stop));
		std::vector<std::string> names;
		CheckPrivateStatus (store.Native ().List (names));
		Require (!stop.stop_requested ());
		for (const auto & name : names)
			if (std::string_view (name) == Temporary) return true;
		return false;
	}

	/// Windows has no private leaf-delete primitive yet. Refuse an
	/// interrupted stage instead of reporting cleanup, so the UI keeps
	/// manual recovery guidance and no file is removed.
	static bool RemoveStage (const PrivateDirectory & store, std::stop_token stop = { })
	{
		CheckPrivateStatus (store.Native ().Recheck (stop));
		Require (!HasStage (store, stop), Reason::Unsupported);
		return false;
	}

	/// Enumerate visible private leaf names for the saved-draft picker.
	static std::vector<std::string> List (const PrivateDirectory & store, std::stop_token stop = { })
	{
		Require (!stop.stop_requested ());
		CheckPrivateStatus (store.Native ().Recheck (stop));
		std::vector<std::string> names;
		CheckPrivateStatus (store.Native ().List (names));
		Require (!stop.stop_requested ());
		std::vector<std::string> result;
		for (auto & name : names)
			if (LocalName (name)) result.push_back (std::move (name));
		Require (result.size () <= MaxStoredFiles, Reason::TooLarge);
		std::sort (result.begin (), result.end ());
		return result;
	}

	static Enclosure Read (const PrivateDirectory & store, const std::string & name, size_t room, std::stop_token stop)
	{
		Require (LocalName (name) && room <= MaxMessage, Reason::InvalidInput);
		std::string data;
		CheckPrivateStatus (store.Native ().Read (name, room, data, stop));
		return Enclosure { name, std::move (data) };
	}

	static bool Publish (const PrivateDirectory & store, const std::string & name, std::string_view data,
		std::stop_token stop)
	{
		Require (LocalName (name), Reason::InvalidInput);
		Require (data.size () <= MaxMessage, Reason::TooLarge);
		CheckPrivateStatus (store.Native ().Publish (name, Temporary, false, data, stop));
		return true;
	}
};
#else
/// Compare descriptor metadata without reopening an untrusted path.
/// The UI and synthetic tests can use the same permission rules.
struct AttachmentPolicy
{
	static bool Private (const struct stat & info, uid_t owner, bool output)
	{
		const auto mode = info.st_mode & 07777;
		return S_ISREG (info.st_mode) && info.st_nlink == 1 && info.st_uid == owner
			&& (mode == 0600 || (!output && mode == 0400));
	}

	static bool Stage (const struct stat & info, uid_t owner)
	{
		const auto mode = info.st_mode & 07777;
		return S_ISREG (info.st_mode) && (info.st_nlink == 1 || info.st_nlink == 2)
			&& info.st_uid == owner && mode == 0600;
	}

	static bool Same (const struct stat & first, const struct stat & second)
	{
		return first.st_dev == second.st_dev && first.st_ino == second.st_ino;
	}

	static bool Unchanged (const struct stat & first, const struct stat & second)
	{
		return Same (first, second) && first.st_size == second.st_size && first.st_mode == second.st_mode
			&& first.st_uid == second.st_uid && first.st_nlink == second.st_nlink
#ifdef __APPLE__
			&& first.st_mtimespec.tv_sec == second.st_mtimespec.tv_sec
			&& first.st_mtimespec.tv_nsec == second.st_mtimespec.tv_nsec
			&& first.st_ctimespec.tv_sec == second.st_ctimespec.tv_sec
			&& first.st_ctimespec.tv_nsec == second.st_ctimespec.tv_nsec;
#else
			&& first.st_mtim.tv_sec == second.st_mtim.tv_sec && first.st_mtim.tv_nsec == second.st_mtim.tv_nsec
			&& first.st_ctim.tv_sec == second.st_ctim.tv_sec && first.st_ctim.tv_nsec == second.st_ctim.tv_nsec;
#endif
	}

	static bool Owned (const struct stat & info, uid_t owner)
	{
		return S_ISDIR (info.st_mode) && info.st_uid == owner && (info.st_mode & 07777) == 0700;
	}
};

/// Pin a pre-existing 0700 directory and record its ancestor chain.
/// The UI owns each file root until all modal workers have joined.
class PrivateDirectory final
{
public:
	using Identity = std::pair<dev_t, ino_t>;
	PrivateDirectory () = default;
	/// An omitted option leaves this capability disabled.
	explicit PrivateDirectory (std::string_view path, std::stop_token stop = { }) : PrivateDirectory ()
	{
		if (!path.empty ()) Open (path, stop);
	}
	~PrivateDirectory () { if (m_Directory >= 0) ::close (m_Directory); }
	PrivateDirectory (const PrivateDirectory &) = delete;
	PrivateDirectory & operator= (const PrivateDirectory &) = delete;
	int Get () const noexcept { return m_Directory; }

	/// Recheck ownership and the complete path without switching the
	/// descriptor used for I/O. Replacement by a second private tree
	/// must not turn a draft copy into an attachment or vice versa.
	int Current (std::stop_token stop) const
	{
		struct stat held { };
		Require (m_Directory >= 0 && !m_Trail.empty () && !stop.stop_requested ()
			&& !::fstat (m_Directory, &held) && AttachmentPolicy::Owned (held, ::geteuid ())
			&& m_Trail.back () == Identity { held.st_dev, held.st_ino });
		const PrivateDirectory current (m_Path, stop);
		Require (current.m_Trail == m_Trail && !stop.stop_requested ());
		return m_Directory;
	}

	/// Compare the selected roots and each traversed ancestor by
	/// identity. The keyring descriptor is never retained by the UI.
	static std::optional<Identity> CheckRoots (const PrivateDirectory & drafts, const PrivateDirectory & files,
		std::string_view keys, std::stop_token stop = { })
	{
		const PrivateDirectory home (keys, stop);
		const std::array roots { &drafts, &files, &home };
		for (size_t i = 0; i < roots.size (); ++i)
		{
			const auto & trail = roots[i]->m_Trail;
			if (trail.empty ()) continue;
			for (size_t j = 0; j < roots.size (); ++j)
			{
				const auto & other = roots[j]->m_Trail;
				if (j == i || other.empty ()) continue;
				Require (std::ranges::find (trail, other.back ()) == trail.end (), Reason::InvalidInput);
			}
		}
		if (home.m_Trail.empty ()) return { };
		return home.m_Trail.back ();
	}

	/// Open once. Traverse each component relative to its checked
	/// parent, without creating directories or following symlinks.
	void Open (std::string_view path, std::stop_token stop)
	{
		Require (m_Directory == -1);
		Require (::getuid () == ::geteuid () && ::getgid () == ::getegid ());
#ifdef __linux__
		errno = 0;
		Require (::getauxval (AT_SECURE) == 0 && !errno);
#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__APPLE__)
		Require (!::issetugid ());
#endif
		Require (path.size () <= 4096 && path.starts_with ('/') && !path.ends_with ('/')
				&& path.find ('\0') == path.npos,
			Reason::InvalidInput);
		constexpr int directory = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
#ifdef O_PATH
		constexpr int traverse = O_PATH;
#else
		constexpr int traverse = O_RDONLY;
#endif
		m_Path = path;
		m_Directory = ::open ("/", directory | traverse);
		Require (m_Directory >= 0);
		auto rollback = modern::ScopeExit ([&]
		{
			::close (std::exchange (m_Directory, -1));
			m_Trail.clear ();
		});
		while (!path.empty ())
		{
			Require (!stop.stop_requested ());
			path.remove_prefix (1);
			const auto component = path.substr (0, path.find ('/'));
			Require (!component.empty () && component != "." && component != "..", Reason::InvalidInput);
			path.remove_prefix (component.size ());
			const auto child = ::openat (m_Directory, std::string (component).c_str (),
				directory | (path.empty () ? O_RDONLY : traverse));
			Require (child >= 0);
			::close (m_Directory);
			m_Directory = child;
			struct stat entry { };
			Require (!::fstat (m_Directory, &entry) && S_ISDIR (entry.st_mode));
			m_Trail.emplace_back (entry.st_dev, entry.st_ino);
			if (path.empty ()) Require (AttachmentPolicy::Owned (entry, ::geteuid ()));
			else
				Require ((entry.st_uid == 0 || entry.st_uid == ::geteuid ())
					&& (!(entry.st_mode & 0022) || (entry.st_mode & S_ISVTX)));
		}
		rollback.dismiss ();
	}

private:
	int m_Directory = -1;
	std::string m_Path;
	std::vector<Identity> m_Trail;
};

/// Common transfer primitive for attachments and saved drafts.
/// The caller supplies its own size budget and one local name.
class PrivateFile final
{
	static constexpr auto Temporary = ".openi2pd-mail.part";
public:
	static constexpr bool CanRemoveStage = true;
	static constexpr std::string_view StageName () noexcept { return Temporary; }

	static bool HasStage (const PrivateDirectory & store, std::stop_token stop = { })
	{
		const int root = store.Current (stop);
		struct stat info { };
		if (!::fstatat (root, Temporary, &info, AT_SYMLINK_NOFOLLOW)) return true;
		Require (errno == ENOENT, Reason::Protocol);
		return false;
	}

	/// Remove only a regular owner-only staging leaf. A symlink, directory,
	/// foreign file or changed inode is refused. A crash between linkat()
	/// and unlinkat() leaves the staging name with two links: accept that
	/// pair only when the unique published leaf is a private local file
	/// with the same inode in this store, then remove only the staging link.
	static bool RemoveStage (const PrivateDirectory & store, std::stop_token stop = { })
	{
		const int root = store.Current (stop);
		Require (!stop.stop_requested ());
		const auto owner = ::geteuid ();
		struct stat before { };
		if (::fstatat (root, Temporary, &before, AT_SYMLINK_NOFOLLOW))
		{
			Require (errno == ENOENT, Reason::Protocol);
			return false;
		}
		Require (AttachmentPolicy::Stage (before, owner), Reason::Protocol);
		std::string published;
		if (before.st_nlink == 2)
		{
			const int descriptor = ::openat (root, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
			Require (descriptor >= 0);
			const auto directory = ::fdopendir (descriptor);
			if (!directory) ::close (descriptor);
			Require (directory != nullptr, Reason::Protocol);
			auto closeDirectory = modern::ScopeExit ([directory] { ::closedir (directory); });
			size_t scanned = 0;
			for (;;)
			{
				Require (!stop.stop_requested ());
				errno = 0;
				const auto * entry = ::readdir (directory);
				if (!entry)
				{
					Require (errno == 0, Reason::Protocol);
					break;
				}
				const std::string_view leaf (entry->d_name);
				if (leaf == "." || leaf == ".." || leaf == Temporary) continue;
				Require (++scanned <= MaxStoredFiles, Reason::TooLarge);
				struct stat entryInfo { };
				if (::fstatat (root, entry->d_name, &entryInfo, AT_SYMLINK_NOFOLLOW) != 0) continue;
				if (!AttachmentPolicy::Same (before, entryInfo)) continue;
				Require (LocalName (leaf) && AttachmentPolicy::Stage (entryInfo, owner) && published.empty (),
					Reason::Protocol);
				published.assign (leaf);
			}
			Require (!published.empty (), Reason::Protocol);
		}
		const int fd = ::openat (root, Temporary, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
		Require (fd >= 0);
		auto close = modern::ScopeExit ([fd] { ::close (fd); });
		struct stat info { }, named { };
		Require (!::fstat (fd, &info) && AttachmentPolicy::Unchanged (before, info));
		Require (!stop.stop_requested () && !::fstatat (root, Temporary, &named, AT_SYMLINK_NOFOLLOW)
			&& AttachmentPolicy::Stage (named, owner) && AttachmentPolicy::Unchanged (before, named)
			&& !::unlinkat (root, Temporary, 0));
		Require (i2p::fs::SyncDirectory (root));
		if (!published.empty ())
		{
			struct stat finalName { };
			Require (!::fstatat (root, published.c_str (), &finalName, AT_SYMLINK_NOFOLLOW)
				&& AttachmentPolicy::Same (before, finalName)
				&& AttachmentPolicy::Private (finalName, owner, true));
		}
		(void)store.Current ({ });
		return true;
	}

	/// Enumerate visible private leaf names for the saved-draft picker.
	static std::vector<std::string> List (const PrivateDirectory & store, std::stop_token stop = { })
	{
		const int root = store.Current (stop);
		const int descriptor = ::openat (root, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		Require (descriptor >= 0);
		const auto directory = ::fdopendir (descriptor);
		if (!directory) ::close (descriptor);
		Require (directory != nullptr, Reason::Protocol);
		auto close = modern::ScopeExit ([directory] { ::closedir (directory); });
		std::vector<std::string> result;
		for (;;)
		{
			Require (!stop.stop_requested ());
			errno = 0;
			const auto * entry = ::readdir (directory);
			if (!entry)
			{
				Require (errno == 0, Reason::Protocol);
				break;
			}
			const std::string_view leaf (entry->d_name);
			if (leaf == "." || leaf == ".." || !LocalName (leaf)) continue;
			Require (result.size () < MaxStoredFiles, Reason::TooLarge);
			result.emplace_back (leaf);
		}
		std::sort (result.begin (), result.end ());
		return result;
	}

	/// Read one private regular file into an owning snapshot. Abort
	/// on short reads, growth, replacement or revision changes.
	static Enclosure Read (const PrivateDirectory & store, const std::string & name, size_t room, std::stop_token stop)
	{
		Require (LocalName (name) && room <= MaxMessage, Reason::InvalidInput);
		const int root = store.Current (stop);
		struct stat before { }, info { };
		Require (!::fstatat (root, name.c_str (), &before, AT_SYMLINK_NOFOLLOW)
			&& AttachmentPolicy::Private (before, ::geteuid (), false));
		Require (before.st_size >= 0 && static_cast<std::uintmax_t> (before.st_size) <= room, Reason::TooLarge);
		const int fd = ::openat (root, name.c_str (), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
		Require (fd >= 0);
		auto close = modern::ScopeExit ([fd] { ::close (fd); });
		Require (!::fstat (fd, &info) && AttachmentPolicy::Unchanged (before, info));
		Enclosure file { name, std::string (static_cast<size_t> (info.st_size), '\0') };
		auto clear = modern::ScopeExit ([&] { OPENSSL_cleanse (file.data.data (), file.data.size ()); });
		for (size_t offset = 0; offset < file.data.size ();)
		{
			Require (!stop.stop_requested ());
			const auto count = ::read (fd, file.data.data () + offset, file.data.size () - offset);
			if (count < 0 && errno == EINTR) continue;
			Require (count > 0);
			offset += static_cast<size_t> (count);
		}
		char extra = 0;
		Require (!stop.stop_requested () && ::read (fd, &extra, 1) == 0
			&& !::fstat (fd, &info) && AttachmentPolicy::Unchanged (before, info)
			&& !::fstatat (root, name.c_str (), &info, AT_SYMLINK_NOFOLLOW)
			&& AttachmentPolicy::Unchanged (before, info)
			&& !::fstat (root, &info) && AttachmentPolicy::Owned (info, ::geteuid ()));
		(void)store.Current (stop);
		clear.dismiss ();
		return file;
	}

	/// Publish the complete file with linkat, which cannot replace
	/// an existing target. Once published, no error or cancellation
	/// authorizes removing the destination or repeating the write.
	static bool Publish (const PrivateDirectory & store, const std::string & name, std::string_view data,
		std::stop_token stop)
	{
		Require (LocalName (name), Reason::InvalidInput);
		Require (data.size () <= MaxMessage, Reason::TooLarge);
		const int root = store.Current (stop);
		Require (!stop.stop_requested ());
		const int fd = ::openat (root, Temporary, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
		Require (fd >= 0);
		auto close = modern::ScopeExit ([fd] { ::close (fd); });
		struct stat original { }, current { }, written { };
		Require (!::fstat (fd, &original));
		const auto removeStage = [&]
		{
			struct stat entry { };
			return !::fstatat (root, Temporary, &entry, AT_SYMLINK_NOFOLLOW)
				&& AttachmentPolicy::Same (entry, original) && !::unlinkat (root, Temporary, 0);
		};
		auto cleanup = modern::ScopeExit ([&] { (void)removeStage (); });
		Require (AttachmentPolicy::Private (original, ::geteuid (), true));
		const auto size = static_cast<off_t> (data.size ());
		while (!data.empty ())
		{
			Require (!stop.stop_requested ());
			const auto count = ::write (fd, data.data (), data.size ());
			if (count < 0 && errno == EINTR) continue;
			Require (count > 0);
			data.remove_prefix (static_cast<size_t> (count));
		}
		Require (!stop.stop_requested () && !::fsync (fd) && !::fstat (fd, &written)
			&& AttachmentPolicy::Same (original, written) && AttachmentPolicy::Private (written, ::geteuid (), true)
			&& written.st_size == size);
		(void)store.Current (stop);
		// Hold the staged inode through link and cleanup. An unlinked
		// stage cannot be recycled under a matching device and inode.
		Require (!::fstat (root, &current) && AttachmentPolicy::Owned (current, ::geteuid ())
			&& !::fstatat (root, Temporary, &current, AT_SYMLINK_NOFOLLOW)
			&& AttachmentPolicy::Unchanged (written, current)
			&& !stop.stop_requested () && !::linkat (root, Temporary, root, name.c_str (), 0));
		cleanup.dismiss ();
		Require (removeStage () && i2p::fs::SyncDirectory (root) && !::fstat (fd, &written)
			&& AttachmentPolicy::Private (written, ::geteuid (), true) && written.st_size == size
			&& !::fstatat (root, name.c_str (), &current, AT_SYMLINK_NOFOLLOW)
			&& AttachmentPolicy::Unchanged (written, current));
		close.dismiss ();
		Require (!::close (fd));
		(void)store.Current ({ });
		return true;
	}
};
#endif

/// One confirmed operation on a dedicated worker with no channel,
/// account or password. All file operands are local names.
class AttachmentStore final
{
public:
	static Enclosure Import (const PrivateDirectory & store, const std::string & name, size_t room, std::stop_token stop)
	{
		Require (room <= MaxOutgoingBytes, Reason::InvalidInput);
		return PrivateFile::Read (store, name, room, stop);
	}

	static bool Export (const PrivateDirectory & store, const std::string & name, std::string_view data,
		std::stop_token stop)
	{
		return PrivateFile::Publish (store, name, data, stop);
	}
};
}
