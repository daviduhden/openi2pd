/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * A read-only cursor for the native torrent import directory.
 */
#pragma once

#ifndef _WIN32
#include <cerrno>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace i2p::privsep
{
/// Single-threaded. Recheck both owned ancestors on every visit.
/// A scan never accepts a path operand or descends into a child.
class TorrentInboxCursor
{
	struct Close
	{
		void operator() (DIR * dir) const noexcept { ::closedir (dir); }
	};
	std::unique_ptr<DIR, Close> m_Dir;

	static int OpenDirectory (int parent, const char * name)
	{
		int fd = ::openat (parent, name, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
		if (fd < 0) return -1;
		struct stat status { };
		if (!::fstat (fd, &status) && status.st_uid == ::geteuid () && !(status.st_mode & 0022)) return fd;
		::close (fd);
		return -1;
	}

public:
	void Reset () noexcept { m_Dir.reset (); }

	/// Borrow root and transfer a read-only fd on success.
	/// Return -1 for no candidate and -2 for unavailable authority.
	int Next (int root, uint64_t & length)
	{
		length = 0;
		const auto state = OpenDirectory (root, ".openi2pd-state");
		int inbox = state < 0 ? -1 : OpenDirectory (state, "inbox");
		if (state >= 0) ::close (state);
		if (inbox < 0)
		{
			Reset ();
			return -2;
		}
		if (m_Dir)
		{
			struct stat current { }, previous { };
			if (::fstat (inbox, &current) || ::fstat (dirfd (m_Dir.get ()), &previous)
				|| current.st_dev != previous.st_dev || current.st_ino != previous.st_ino)
				Reset ();
		}
		if (!m_Dir)
		{
			m_Dir.reset (::fdopendir (inbox));
			if (!m_Dir)
			{
				::close (inbox);
				return -2;
			}
		}
		else
			::close (inbox);
		inbox = dirfd (m_Dir.get ());
		for (unsigned i = 0; i < 32; ++i)
		{
			errno = 0;
			const auto * item = ::readdir (m_Dir.get ());
			if (!item)
			{
				const bool failed = errno != 0;
				Reset ();
				return failed ? -2 : -1;
			}
			const std::string_view name (item->d_name);
			if (name.starts_with ('.') || !name.ends_with (".torrent")) continue;
			struct stat found { }, opened { };
			if (::fstatat (inbox, item->d_name, &found, AT_SYMLINK_NOFOLLOW) || !S_ISREG (found.st_mode)) continue;
			const int fd = ::openat (inbox, item->d_name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW | O_NOCTTY);
			if (fd < 0) continue;
			if (!::fstat (fd, &opened) && S_ISREG (opened.st_mode) && opened.st_nlink == 1
				&& opened.st_uid == ::geteuid () && !(opened.st_mode & 0022) && opened.st_dev == found.st_dev
				&& opened.st_ino == found.st_ino && opened.st_size > 0 && opened.st_size <= 8 * 1024 * 1024)
			{
				length = static_cast<uint64_t> (opened.st_size);
				return fd;
			}
			::close (fd);
		}
		return -1;
	}
};
}
#endif
