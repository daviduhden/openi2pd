/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: FS.
 *
 * Declares filesystem helpers for the router data and certificate
 * directories, including platform-specific path autodetection,
 * directory creation and file operations. HashedStorage shards NetDb
 * and peer-profile files by a configurable prefix alphabet.
 *
 */

#ifndef FS_H__
#define FS_H__

#include <cerrno>
#include <vector>
#include <string>
#include <iostream>
#include <sstream>
#include <functional>
#include <filesystem>
#include <optional>
#include <string_view>
#include <span>
#include <inttypes.h>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace i2p
{
namespace fs
{
	extern std::string dirSep;

#ifndef _WIN32
	/// Directory fsync() is unsupported on some platforms/filesystems
	/// (EINVAL, ENOTSUP or EROFS). Those results must not turn an already
	/// completed namespace change (unlink, link or rename) into a failure.
	/// Every other error, including EBADF, remains a real durability error.
	/// This policy is directory-only: file fsync() always requires zero.
	[[nodiscard]] constexpr bool IsUnsupportedDirectorySyncError (int error) noexcept
	{
		return error == EINVAL || error == ENOTSUP || error == EROFS;
	}

	/// Apply the directory durability policy to an injected sync operation
	/// so tests can exercise both branches deterministically.
	template <typename Sync>
	[[nodiscard]] inline bool SyncDirectoryWith (int directory, Sync && sync) noexcept
	{
		if (sync (directory) == 0) return true;
		const int error = errno;
		return IsUnsupportedDirectorySyncError (error);
	}

	/// Sync a directory descriptor after a namespace change. Return true for
	/// a completed sync or an unsupported directory sync; fail for every
	/// other error. Never use this helper for regular-file durability.
	[[nodiscard]] inline bool SyncDirectory (int directory) noexcept
	{
		return SyncDirectoryWith (directory, [] (int fd) noexcept { return ::fsync (fd); });
	}
#endif

	/// Hold the same data-directory lease for daemon and embedded routers.
	/// Acquire once, after path selection and before Init or any identity
	/// access. Keep it through the final persistence drain. Never unlink
	/// the shared lock inode, even on a failed launch.
	class DataDirectoryLock final
	{
	public:
		DataDirectoryLock () = default;
		DataDirectoryLock (const DataDirectoryLock &) = delete;
		DataDirectoryLock & operator= (const DataDirectoryLock &) = delete;
		~DataDirectoryLock ();
		[[nodiscard]] bool Acquire ();

	private:
		bool m_Attempted = false;
#ifdef _WIN32
		void * m_Handle = nullptr;
#else
		int m_Fd = -1;
#endif
	};

	/// Read a single-link regular file in a trusted, exclusive data
	/// directory. Zero means absent. Unsafe paths, empty files, I/O
	/// errors and sizes outside the caller's 1..65536 byte capacity
	/// throw. The caller must cleanse the buffer even after failure.
	size_t ReadRouterKeyFile (const std::filesystem::path & path, std::span<uint8_t> buffer);

	/// Read a bounded, single-link cache file under trusted, stable
	/// storage and shard directories. Only a missing leaf returns zero.
	/// Reject redirected entries, incomplete reads and detected changes
	/// during the read. Discard the buffer on failure.
	[[nodiscard]] std::optional<size_t> ReadCacheFile (const std::string & path, std::span<uint8_t> buffer);

#ifdef _WIN32
	/// Borrow a disk handle with READ_CONTROL. Require persistent
	/// ACLs, service ownership and a protected service/SYSTEM DACL.
	/// This does not validate the leaf type or its parent directories.
	bool IsPrivateLeaseInput (void * file);
	/// Borrow a directory handle with READ_CONTROL. Require persistent
	/// ACLs, service ownership and a protected service/SYSTEM DACL with
	/// only container/object inheritance flags.
	bool IsPrivateDirectoryInput (void * directory);
#endif

	/*
	 * @brief Class to work with NetDb & Router profiles
	 *
	 * Usage:
	 *
	 * const char alphabet[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};
	 * HashedStorage h ("name", "y", "z-", ".txt");
	 * h.SetPlace("/tmp/hs-test");
	 * h.GetName() returns "name"; GetRoot() returns "/tmp/hs-test/name".
	 * h.Init (alphabet) creates the shard directories.
	 * h.Path ("abcd") returns the sharded file path.
	 * h.Remove ("abcd") removes that file if it exists.
	 * std::vector&lt;std::string&gt; files;
	 * h.Traverse (files) appends stored file paths to the vector.
	 */
	class HashedStorage
	{
	protected:
		std::string root; /**< path to storage with it's name included */
		std::string name; /**< name of the storage */
		std::string prefix1; /**< hashed directory prefix */
		std::string prefix2; /**< prefix of file in storage */
		std::string suffix; /**< suffix of file in storage (extension) */

	public:
		typedef std::function<void (const std::string &)> FilenameVisitor;
		HashedStorage (const char * n, const char * p1, const char * p2, const char * s)
			: name (n)
			, prefix1 (p1)
			, prefix2 (p2)
			, suffix (s) { };

		/*
		 * Create shard directories for a trusted canonical alphabet.
		 * Borrowed bytes are used only during the call; no NUL terminator
		 * or separate size is required. Path policy remains with the caller.
		 */
		bool Init (std::span<const char> chars);
		const std::string & GetRoot () const { return root; }
		const std::string & GetName () const { return name; }
		/* set directory where to place storage directory */
		void SetPlace (const std::string & path);
		/*
		 * @brief Return the sharded path for a canonical encoded identity.
		 * @param ident validated encoded identity; empty input returns an
		 *        empty path.
		 * @return path below the configured store root, or empty for empty
		 *         input. Non-empty identities must already be validated.
		 */
		std::string Path (const std::string & ident) const;
		/**
		 * Compare a discovered path with a validated identity.
		 * Windows and macOS may enumerate a shared shard under the opposite
		 * ASCII letter case. Require the same directory in that case.
		 * This checks naming only under a stable, trusted storage
		 * root. The caller still owns leaf and content validation.
		 */
		bool MatchesPath (const std::filesystem::path & candidate, const std::string & ident) const;
		/// Return true only if a regular file was removed.
		[[nodiscard]] bool Remove (const std::string & ident);
		/*
		 * Append a complete snapshot of regular files in the root and
		 * its shards. Skip leaf links and deeper directories. A non-directory
		 * occupying a shard name or a filesystem error returns false and
		 * leaves the caller's entries intact.
		 * Callers serialize traversal with concurrent updates.
		 */
		[[nodiscard]] bool Traverse (std::vector<std::string> & files);
		/// Visit synchronously. An error may follow earlier visits.
		/// Exceptions from the visitor propagate to its caller.
		[[nodiscard]] bool Iterate (FilenameVisitor v);
	};

	/* @brief Returns current application name, default 'i2pd' */
	const std::string & GetAppName ();
	/* @brief Set application name, affects autodetection of datadir */
	void SetAppName (const std::string & name);

	/* @brief Returns datadir path */
	const std::string & GetDataDir ();

	/// Render a local path for ordinary diagnostic logs without exposing
	/// the directory hierarchy or account name. Return a bounded printable
	/// leaf name, or a fixed placeholder for unsafe or missing leaves.
	[[nodiscard]] std::string LogPathLabel (std::string_view path);

	/// Reject an unset or NUL-truncated name before direct filesystem
	/// access. Ownership and directory checks remain with the caller.
	[[nodiscard]] inline bool HasDataDirectoryName ()
	{
		const auto & root = GetDataDir ();
		return !root.empty () && root.find ('\0') == root.npos;
	}

	/* @brief Returns certsdir path */
	const std::string & GetCertsDir ();

	/* @brief Returns datadir path in UTF-8 encoding */
	const std::string GetUTF8DataDir ();

	/*
	 * @brief Set datadir either from cmdline option or using autodetection
	 * @param cmdline_datadir Value of cmdline parameter
	 *                        --datadir=&lt;something&gt;
	 * @param isService Value of cmdline parameter --service
	 * @throws std::runtime_error if Windows cannot supply a complete path.
	 *
	 * Unix desktop builds, including macOS, use ~/.i2pd or /tmp/i2pd
	 * without HOME. Services use /var/i2pd on OpenBSD and /var/lib/i2pd
	 * on other Unix systems. Windows uses the application directory
	 * with a local configuration or the appropriate AppData folder.
	 */
	void DetectDataDir (const std::string & cmdline_datadir, bool isService = false);

	/*
	 * @brief Set certsdir either from cmdline option or using
	 *        autodetection
	 * @param cmdline_certsdir Value of cmdline parameter
	 *                         --certsdir=&lt;something&gt;
	 *
	 * The default is the certificates directory under the data root.
	 */
	void SetCertsDir (const std::string & cmdline_certsdir);

	/*
	 * @brief Create private subdirectories under an exclusively held root.
	 * @return False for a missing root, failed creation or a redirected child.
	 */
	bool Init ();

	/*
	 * @brief Get list of files in directory
	 * @param path Path to directory
	 * @param files Vector to store found files
	 * @return true on success and false if directory not exists;
	 *         other filesystem errors throw
	 */
	bool ReadDir (const std::string & path, std::vector<std::string> & files);

	/// Inspect an entry without following a symlink or Windows reparse
	/// point. A failed inspection returns file_type::none.
	[[nodiscard]] std::filesystem::file_type StorageEntryType (const std::filesystem::path & path);

	enum class FileRemoval
	{
		Removed,
		Missing,
		Error
	};
	/// Remove a single-link regular leaf under a trusted, stable parent.
	/// Only a missing entry counts as an idempotent removal.
	[[nodiscard]] FileRemoval RemoveRegularFile (const std::string & path);
	/// Return true only when this call removed the file.
	bool Remove (const std::string & path);

	/// Rename a file or directory within one storage hierarchy. A POSIX
	/// rename is atomic but durable only after the parent directory is
	/// synced; callers that need durability use the atomic writers above
	/// rather than a bare rename. Returns false when the operating system
	/// rejects the rename.
	bool Rename (std::string_view from, std::string_view to);

	/*
	 * Write bytes to a same-directory temporary file and durably replace
	 * path. A false result after POSIX rename can mean the new file is
	 * visible but parent-directory durability could not be confirmed. The
	 * parent hierarchy must be trusted by the caller. POSIX opens the
	 * final parent directory without following it and uses leaf-relative
	 * operations; Windows uses same-volume write-through replacement and
	 * relies on the configured data directory's ownership against
	 * concurrent reparse changes.
	 */
	bool AtomicWrite (std::string_view path, std::string_view contents);
	/*
	 * AtomicWrite with a protected owner/SYSTEM DACL on Windows and mode
	 * 0600 on POSIX.
	 */
	bool AtomicWritePrivate (std::string_view path, std::string_view contents);
	/// Same durability and permissions as AtomicWritePrivate. Refuse an
	/// existing target even after staging. A failed publication can
	/// leave a visible file. Reload through the original authority before
	/// considering another creation attempt.
	bool AtomicCreatePrivate (std::string_view path, std::string_view contents);

	/*
	 * @brief Check existence of file
	 * @param path Absolute path to file
	 * @return true if file exists, false otherwise
	 */
	bool Exists (const std::string & path);

	uint32_t GetLastUpdateTime (const std::string & path); // seconds since epoch

	bool CreateDirectory (const std::string & path);
	template <typename T> void _ExpandPath (std::stringstream & path, T c)
	{
		path << i2p::fs::dirSep << c;
	}

	template <typename T, typename... Other> void _ExpandPath (std::stringstream & path, T c, Other... other)
	{
		_ExpandPath (path, c);
		_ExpandPath (path, other...);
	}

	/*
	 * @brief Get path relative to datadir
	 *
	 * Examples (with datadir = "/tmp/i2pd"):
	 *
	 * i2p::fs::Path("test")             -> '/tmp/i2pd/test'
	 * i2p::fs::Path("test", "file.txt") -> '/tmp/i2pd/test/file.txt'
	 */
	template <typename... Other> std::string DataDirPath (Other... components)
	{
		std::stringstream s ("");
		s << i2p::fs::GetDataDir ();
		_ExpandPath (s, components...);

		return s.str ();
	}

	template <typename Storage, typename... Filename>
	std::string StorageRootPath (const Storage & storage, Filename... filenames)
	{
		std::stringstream s ("");
		s << storage.GetRoot ();
		_ExpandPath (s, filenames...);

		return s.str ();
	}

} // fs
} // i2p

#endif // /* FS_H__ */
