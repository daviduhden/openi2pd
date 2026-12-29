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

#include <vector>
#include <string>
#include <iostream>
#include <sstream>
#include <functional>
#include <filesystem>
#include <string_view>
#include <span>
#include <inttypes.h>

namespace i2p
{
namespace fs
{
	extern std::string dirSep;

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

#ifdef _WIN32
	/// Borrow a disk handle with READ_CONTROL. Require persistent
	/// ACLs, service ownership and a protected service/SYSTEM DACL.
	/// This does not validate the leaf type or its parent directories.
	bool IsPrivateLeaseInput (void * file);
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
		 * Windows may enumerate a shared shard under the opposite
		 * ASCII letter case. Require the same directory in that case.
		 * This checks naming only under a stable, trusted storage
		 * root. The caller still owns leaf and content validation.
		 */
		bool MatchesPath (const std::filesystem::path & candidate, const std::string & ident) const;
		/* remove file by ident */
		void Remove (const std::string & ident);
		/*
		 * Recursively collect regular files below the store root and
		 * append their paths to @a files. A symlink to a regular file
		 * is reported by its own path; directory symlinks are not
		 * followed. Filesystem errors throw. No lock is taken; callers
		 * serialize traversal with concurrent updates.
		 */
		void Traverse (std::vector<std::string> & files);
		/* Same walk, visiting each regular file path. */
		void Iterate (FilenameVisitor v);
	};

	/* @brief Returns current application name, default 'i2pd' */
	const std::string & GetAppName ();
	/* @brief Set application name, affects autodetection of datadir */
	void SetAppName (const std::string & name);

	/* @brief Returns datadir path */
	const std::string & GetDataDir ();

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
	 * Examples of autodetected paths:
	 *
	 * Windows: C:\Users\Username\AppData\Roaming\i2pd\ Mac:
	 * /Library/Application Support/i2pd/ or ~/Library/Application
	 * Support/i2pd/ Unix: /var/lib/i2pd/ (system=1) >> ~/.i2pd/ or
	 * /tmp/i2pd/
	 */
	void DetectDataDir (const std::string & cmdline_datadir, bool isService = false);

	/*
	 * @brief Set certsdir either from cmdline option or using
	 *        autodetection
	 * @param cmdline_certsdir Value of cmdline parameter
	 *                         --certsdir=&lt;something&gt;
	 *
	 * Examples of autodetected paths:
	 *
	 * Windows: C:\Users\Username\AppData\Roaming\i2pd\certificates Mac:
	 * /Library/Application Support/i2pd/ or ~/Library/Application
	 * Support/i2pd/certificates Unix: /var/lib/i2pd/certificates
	 * (system=1) >> ~/.i2pd/ or /tmp/i2pd/certificates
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

	/*
	 * @brief Remove file with given path
	 * @param path Absolute path to file
	 * @return true on success, false if file not exists, throws exception
	 *         on error
	 */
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
