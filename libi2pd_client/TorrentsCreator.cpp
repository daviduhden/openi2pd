/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsCreator.
 *
 * Hashes file trees into BEP 3 piece hashes with OpenSSL EVP on the
 * storage worker, traversing only beneath the authorized root and
 * rejecting symlinked descendants on POSIX and observed reparse points
 * on Windows. It produces metadata only and never marks the resulting
 * torrent complete or verified for seeding.
 *
 */

#ifndef NO_TORRENTS
#include "TorrentsCreator.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <limits>
#include <iterator>
#include <memory>
#include <utility>
#include <openssl/evp.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <share.h>
#include <fcntl.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace i2p::torrents
{
namespace
{
	// POSIX records device/inode and timestamps at collection time so
	// hashing can refuse a file replaced or modified between traversal
	// and open/read. Windows keeps only the path and size and rechecks
	// reparse points, which leaves the check/open race documented in
	// TorrentsCreator.h.
	struct File
	{
		std::filesystem::path path;
		uint64_t size;
#ifndef _WIN32
		dev_t device;
		ino_t inode;
		time_t modified, changed;
#endif
	};
	struct Descriptor
	{
		int value = -1;
		explicit Descriptor (int fd)
			: value (fd)
		{
		}
		~Descriptor ()
		{
			if (value >= 0)
#ifdef _WIN32
				_close (value);
#else
				::close (value);
#endif
		}
		Descriptor (const Descriptor &) = delete;
		Descriptor & operator= (const Descriptor &) = delete;
	};
	enum class CollectResult
	{
		Ok,
		Cancelled,
		TooManyFiles,
		Refused
	};
#ifndef _WIN32
	// Walk path components from the trusted root descriptor. Every
	// step uses O_NOFOLLOW and intermediate steps O_DIRECTORY;
	// O_NONBLOCK prevents a planted FIFO from blocking the disk worker
	// before the caller's fstat sees a non-regular file.
	int OpenRelative (int root, const std::filesystem::path & path, bool directory = false)
	{
		if (!IsSafeRelativePath (path)) return -1;
		Descriptor current (::fcntl (root, F_DUPFD_CLOEXEC, 3));
		if (current.value < 0) return -1;
		for (auto it = path.begin (); it != path.end (); ++it)
		{
			const bool last = std::next (it) == path.end ();
			int flags
				= O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | ((!last || directory) ? O_DIRECTORY : 0);
#ifdef O_NOCTTY
			flags |= O_NOCTTY;
#endif
			auto fd = ::openat (current.value, it->c_str (), flags);
			if (fd < 0) return -1;
			::close (current.value);
			current.value = fd;
		}
		auto result = current.value;
		current.value = -1;
		return result;
	}
	// Depth, entry, file-count and total-size limits fail the whole
	// walk. The configured per-torrent file limit is enforced during
	// traversal so an oversized tree stops before hashing. Symlinks and
	// non-regular entries also fail closed because they cannot be hashed
	// reproducibly from a single open file.
	CollectResult Collect (int root, const std::filesystem::path & path, size_t depth, size_t maxFiles,
		std::vector<File> & files, size_t & entries, uint64_t & total, const std::function<bool ()> & cancelled)
	{
		if (cancelled && cancelled ()) return CollectResult::Cancelled;
		if (depth > 128 || ++entries > MAX_NUM_TORRENT_FILES * 2) return CollectResult::Refused;
		Descriptor fd (OpenRelative (root, path));
		struct stat status;
		if (fd.value < 0 || ::fstat (fd.value, &status)) return CollectResult::Refused;
		if (S_ISREG (status.st_mode))
		{
			if (files.size () >= maxFiles) return CollectResult::TooManyFiles;
			if (status.st_size < 0 || static_cast<uint64_t> (status.st_size) > MAX_TORRENT_LENGTH - total)
				return CollectResult::Refused;
			total += status.st_size;
			files.push_back ({ path, static_cast<uint64_t> (status.st_size), status.st_dev, status.st_ino,
				status.st_mtime, status.st_ctime });
			return CollectResult::Ok;
		}
		if (!S_ISDIR (status.st_mode)) return CollectResult::Refused;
		// fdopendir takes ownership. Child opens remain rooted at the trusted
		// anchor, so a renamed/symlinked intermediate path cannot redirect
		// IO.
		struct DirectoryCloser
		{
			void operator() (DIR * directory) const
			{
				if (directory) ::closedir (directory);
			}
		};
		std::unique_ptr<DIR, DirectoryCloser> directory (::fdopendir (fd.value));
		if (!directory) return CollectResult::Refused;
		fd.value = -1;
		errno = 0;
		while (auto entry = ::readdir (directory.get ()))
		{
			std::string name (entry->d_name);
			if (name == "." || name == "..") continue;
			const auto result
				= Collect (root, path / name, depth + 1, maxFiles, files, entries, total, cancelled);
			if (result != CollectResult::Ok) return result;
			errno = 0;
		}
		return errno == 0 ? CollectResult::Ok : CollectResult::Refused;
	}
#else
	// Windows path checks are name-based and can race a concurrent
	// replacement; callers must recheck before opening as well.
	bool NoReparse (const std::filesystem::path & root, const std::filesystem::path & path)
	{
		auto current = root;
		auto attributes = GetFileAttributesW (current.c_str ());
		if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
		for (const auto & component : path)
		{
			current /= component;
			attributes = GetFileAttributesW (current.c_str ());
			if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
		}
		return true;
	}
	CollectResult Collect (const std::filesystem::path & root, const std::filesystem::path & path, size_t depth,
		size_t maxFiles, std::vector<File> & files, size_t & entries, uint64_t & total,
		const std::function<bool ()> & cancelled)
	{
		if (cancelled && cancelled ()) return CollectResult::Cancelled;
		if (depth > 128 || ++entries > MAX_NUM_TORRENT_FILES * 2 || !NoReparse (root, path))
			return CollectResult::Refused;
		std::error_code ec;
		auto full = root / path;
		auto status = std::filesystem::symlink_status (full, ec);
		if (ec) return CollectResult::Refused;
		if (std::filesystem::is_regular_file (status))
		{
			if (files.size () >= maxFiles) return CollectResult::TooManyFiles;
			auto size = std::filesystem::file_size (full, ec);
			if (ec || size > MAX_TORRENT_LENGTH - total) return CollectResult::Refused;
			total += size;
			files.push_back ({ path, size });
			return CollectResult::Ok;
		}
		if (!std::filesystem::is_directory (status)) return CollectResult::Refused;
		std::filesystem::directory_iterator iterator (full, ec), end;
		if (ec) return CollectResult::Refused;
		while (iterator != end)
		{
			const auto result = Collect (root, path / iterator->path ().filename (), depth + 1, maxFiles, files,
				entries, total, cancelled);
			if (result != CollectResult::Ok) return result;
			iterator.increment (ec);
			if (ec) return CollectResult::Refused;
		}
		return CollectResult::Ok;
	}
#endif
}

// Automatic selection follows I2P Java 2.14.1 Storage: 64 KiB up to
// 5 MiB, 128 KiB up to 10 MiB, and 256 KiB above, doubling while the
// payload exceeds MAX_NUM_TORRENT_PIECES / 3 pieces. The final check
// also bounds the number of 16 KiB request blocks so the eager block
// table stays bounded; payloads above that ceiling still fail closed.
size_t SelectTorrentPieceLength (uint64_t totalBytes, size_t requested)
{
	if (!totalBytes || totalBytes > MAX_TORRENT_LENGTH) return 0;
	if (requested && (requested < MIN_PIECE_LENGTH || requested > MAX_PIECE_LENGTH || (requested & (requested - 1))))
		return 0;
	size_t selected;
	if (requested)
		selected = requested;
	else if (totalBytes <= 5ULL * 1024 * 1024)
		selected = 64 * 1024;
	else if (totalBytes <= 10ULL * 1024 * 1024)
		selected = 128 * 1024;
	else
		selected = 256 * 1024;
	const auto piecesFor = [totalBytes] (size_t length) { return totalBytes / length + (totalBytes % length != 0); };
	uint64_t count = piecesFor (selected);
	if (!requested)
		while (count > MAX_NUM_TORRENT_PIECES / 3 && selected < MAX_PIECE_LENGTH)
		{
			selected *= 2;
			count = piecesFor (selected);
		}
	const size_t blocks = (selected + REQUEST_BLOCK_SIZE - 1) / REQUEST_BLOCK_SIZE;
	if (count > MAX_NUM_TORRENT_PIECES || count > MAX_TORRENT_BLOCKS / blocks) return 0;
	return selected;
}

std::shared_ptr<Torrent> CreateTorrentFromPath (const std::filesystem::path & root,
	const std::filesystem::path & relativePath, const TorrentCreateOptions & options, std::string & error)
try
{
	error.clear ();
	auto fail = [&error] (std::string_view why) -> std::shared_ptr<Torrent>
	{
		error = why;
		return nullptr;
	};
	// Validate creation metadata and web seeds before opening or hashing any
	// source file.
	if (!IsValidTorrentMetaText (options.comment, 1024)) return fail ("invalid creation comment");
	if (!IsValidTorrentMetaText (options.createdBy, 255)) return fail ("invalid creation created-by");
	if (options.creationDate && *options.creationDate < 0) return fail ("invalid creation date");
	if (!IsValidTorrentCreationWebSeeds (options.webSeeds, options.privateTorrent))
		return fail ("invalid creation web seeds");
	if (root.empty () || !IsSafeRelativePath (relativePath))
		return fail ("source must be relative to the authorized root");
	if (options.pieceLength
		&& (options.pieceLength < MIN_PIECE_LENGTH || options.pieceLength > MAX_PIECE_LENGTH
			|| (options.pieceLength & (options.pieceLength - 1))))
		return fail ("invalid piece length");
	const auto maxFiles = TorrentFileLimitOrDefault (CurrentTorrentFileLimit ());
	std::vector<File> files;
	size_t entries = 0;
	uint64_t total = 0;
#ifndef _WIN32
	Descriptor anchor (::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
	if (anchor.value < 0) return fail ("cannot open authorized root");
	const auto collected = Collect (
		anchor.value, relativePath, 0, maxFiles, files, entries, total, options.cancelled);
#else
	const auto collected
		= Collect (root, relativePath, 0, maxFiles, files, entries, total, options.cancelled);
#endif
	if (collected != CollectResult::Ok)
	{
		if (collected == CollectResult::Cancelled || (options.cancelled && options.cancelled ()))
			return fail ("creation cancelled");
		if (collected == CollectResult::TooManyFiles)
			return fail ("source contains too many files (limit " + std::to_string (maxFiles) + ")");
		return fail ("source contains inaccessible, unsafe or excessive entries");
	}
	if (files.empty () || !total || total > std::numeric_limits<size_t>::max ())
		return fail ("empty or excessive source size");
	const auto pieceLength = SelectTorrentPieceLength (total, options.pieceLength);
	if (!pieceLength) return fail ("piece budget exceeded or invalid piece length");
	const auto count = total / pieceLength + (total % pieceLength != 0);
	uint64_t bytesDone = 0;
	size_t filesDone = 0;
	if (options.progress) options.progress (0, total, 0, files.size ());
	// The byte stream hashed by BEP 3 is the concatenation of files in
	// metainfo order. Sort before both layout construction and hashing so
	// piece hashes remain reproducible even when directory iteration order
	// changes. The pre/post fstat checks reject a source that changes
	// while pieces are being read.
	std::sort (files.begin (), files.end (),
		[] (const File & a, const File & b) { return a.path.generic_u8string () < b.path.generic_u8string (); });
	const bool single = files.size () == 1 && files.front ().path == relativePath;
	std::vector<std::pair<std::filesystem::path, size_t>> layout;
	std::vector<Torrent::InfoHash> hashes;
	hashes.reserve (static_cast<size_t> (count));
	std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> digest (EVP_MD_CTX_new (), EVP_MD_CTX_free);
	if (!digest || EVP_DigestInit_ex (digest.get (), EVP_sha1 (), nullptr) != 1)
		return fail ("cannot initialize piece digest");
	size_t pieceBytes = 0;
	std::array<uint8_t, 64 * 1024> buffer;
	auto finish = [&] ()
	{
		Torrent::InfoHash hash;
		unsigned int length = 0;
		if (EVP_DigestFinal_ex (digest.get (), hash.data (), &length) != 1 || length != hash.size ()) return false;
		hashes.push_back (hash);
		pieceBytes = 0;
		return EVP_DigestInit_ex (digest.get (), EVP_sha1 (), nullptr) == 1;
	};
	// Keep the digest open across file boundaries: a piece is not reset at
	// the end of a file, and its final block can start in the preceding
	// file.
	for (const auto & file : files)
	{
		layout.emplace_back (single ? std::filesystem::path { } : file.path.lexically_relative (relativePath),
			static_cast<size_t> (file.size));
#ifndef _WIN32
		Descriptor fd (OpenRelative (anchor.value, file.path));
		struct stat before, after;
		if (fd.value < 0 || ::fstat (fd.value, &before) || !S_ISREG (before.st_mode) || before.st_dev != file.device
			|| before.st_ino != file.inode || before.st_size < 0 || static_cast<uint64_t> (before.st_size) != file.size
			|| before.st_mtime != file.modified || before.st_ctime != file.changed)
			return fail ("source changed before hashing");
#else
		if (!NoReparse (root, file.path)) return fail ("unsafe source path");
		int rawFd = -1;
		if (_wsopen_s (&rawFd, (root / file.path).c_str (), _O_RDONLY | _O_BINARY | _O_NOINHERIT, _SH_DENYNO, 0) != 0)
			return fail ("cannot open source file");
		Descriptor fd (rawFd);
		struct _stat64 before, after;
		if (fd.value < 0 || _fstat64 (fd.value, &before) || (before.st_mode & _S_IFMT) != _S_IFREG || before.st_size < 0
			|| static_cast<uint64_t> (before.st_size) != file.size)
			return fail ("source changed before hashing");
#endif
		uint64_t remaining = file.size;
		while (remaining)
		{
			if (options.cancelled && options.cancelled ()) return fail ("creation cancelled");
			auto wanted = static_cast<size_t> (
				std::min<uint64_t> (remaining, std::min (buffer.size (), pieceLength - pieceBytes)));
#ifdef _WIN32
			auto read = _read (fd.value, buffer.data (), static_cast<unsigned int> (wanted));
#else
			ssize_t read;
			do
			{
				read = ::read (fd.value, buffer.data (), wanted);
			} while (read < 0 && errno == EINTR);
#endif
			if (read <= 0) return fail ("source truncated or unreadable while hashing");
			if (EVP_DigestUpdate (digest.get (), buffer.data (), static_cast<size_t> (read)) != 1)
				return fail ("piece digest update failed");
			remaining -= read;
			pieceBytes += read;
			bytesDone += static_cast<uint64_t> (read);
			if (options.progress) options.progress (bytesDone, total, filesDone, files.size ());
			if (pieceBytes == pieceLength && !finish ()) return fail ("piece digest finalization failed");
		}
#ifndef _WIN32
		if (::fstat (fd.value, &after) || after.st_size != before.st_size
#else
		if (_fstat64 (fd.value, &after) || after.st_size != before.st_size
#endif
			|| after.st_mtime != before.st_mtime || after.st_ctime != before.st_ctime)
			return fail ("source changed while hashing");
		++filesDone;
		if (options.progress) options.progress (bytesDone, total, filesDone, files.size ());
	}
	if (pieceBytes && !finish ()) return fail ("last piece digest failed");
	Torrent::CreationMetadata metadata;
	metadata.creationDate = options.creationDate;
	metadata.comment = options.comment;
	metadata.createdBy = options.createdBy;
	metadata.webSeeds = options.webSeeds;
	auto torrent = Torrent::CreateV1 (TorrentPathComponentToUtf8 (relativePath.filename ()), layout, pieceLength, hashes,
		options.trackers, options.privateTorrent, metadata, maxFiles);
	if (!torrent) return fail ("source names, tracker list or metadata are invalid");
	return torrent;
}
catch (const std::exception &)
{
	error = "cannot inspect or hash torrent source";
	return nullptr;
}
}
#endif
