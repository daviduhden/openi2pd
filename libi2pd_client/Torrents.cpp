/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Torrents.
 *
 * Implements BEP 3 metainfo parsing and creation, piece verification
 * and block scheduling, peer-wire messages with BEP 6/9/10/11
 * extensions, resume state and tracker response handling. Filesystem
 * access stays beneath the torrent root through no-follow bounded
 * helpers, while shared piece state is mutex-protected across the
 * network and disk workers.
 *
 */

#ifndef NO_TORRENTS

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <charconv>
#include <cctype>
#include <deque>
#include <sstream>
#include <algorithm>
#include <cerrno>
#include <climits>
#include <system_error>
#include <functional>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <tuple>
#include <utility>
#include <vector>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <boost/algorithm/string.hpp>
#include <boost/algorithm/hex.hpp>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
// Boost.Asio requires Winsock 2 to be included before windows.h.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "Log.h"
#include "FS.h"
#include "Modern.h"
#include "Base.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "Timestamp.h"
#include "TorrentsTunnel.h"
#include "Torrents.h"
#include "TorrentsHttp.h"
#if defined(__linux__) || defined(__OpenBSD__)
#include "../privsep/TorrentStorage.h"
#endif

namespace i2p
{
namespace torrents
{
	namespace
	{
		thread_local size_t g_TorrentFileLimit = DEFAULT_MAX_NUM_TORRENT_FILES;
	}

	size_t CurrentTorrentFileLimit ()
	{
		return g_TorrentFileLimit;
	}

	TorrentFileLimitScope::TorrentFileLimitScope (size_t limit)
		: m_Previous (g_TorrentFileLimit)
	{
		g_TorrentFileLimit = TorrentFileLimitOrDefault (limit);
	}

	TorrentFileLimitScope::~TorrentFileLimitScope ()
	{
		g_TorrentFileLimit = m_Previous;
	}

	struct UploadLoadLedger::BudgetState
	{
		// A removed peer may still have canceled reads in the disk queue.
		// Count their leases until every queued callback releases them, so
		// connection churn cannot bypass the existing per-peer bounds.
		std::mutex mutex;
		size_t outstandingUploadLoads = 0, outstandingUploadBytes = 0;
	};

	std::shared_ptr<UploadLoadLedger::BudgetState> UploadLoadLedger::GetBudget ()
	{
		static const auto budget = std::make_shared<BudgetState> ();
		return budget;
	}

	UploadLoadLedger::Lease::~Lease ()
	{
		if (!m_Budget) return;
		std::lock_guard lock (m_Budget->mutex);
		--m_Budget->outstandingUploadLoads;
		m_Budget->outstandingUploadBytes -= bytes;
	}

	UploadLoadLedger::Ticket UploadLoadLedger::Acquire (const RequestedBlock & block, uint64_t epoch, size_t pieceBytes)
	{
		std::lock_guard ledgerLock (m_Mutex);
		if (m_Closed || !pieceBytes || pieceBytes > MaxGlobalBytes
			|| m_Leases.size () >= MAX_INCOMING_REQUESTS_QUEUE_SIZE
			|| std::any_of (m_Leases.begin (), m_Leases.end (),
				[&block] (const Ticket & existing) { return existing->block == block; }))
			return { };
		auto ticket = std::make_shared<Lease> (block, epoch, pieceBytes);
		auto budget = GetBudget ();
		{
			std::lock_guard lock (budget->mutex);
			if (budget->outstandingUploadLoads >= MaxGlobalLoads
				|| pieceBytes > MaxGlobalBytes - budget->outstandingUploadBytes)
				return { };
			++budget->outstandingUploadLoads;
			budget->outstandingUploadBytes += pieceBytes;
			ticket->m_Budget = std::move (budget);
		}
		m_Leases.push_back (ticket);
		return ticket;
	}

	bool UploadLoadLedger::Release (const Ticket & ticket)
	{
		std::lock_guard lock (m_Mutex);
		auto it = std::find (m_Leases.begin (), m_Leases.end (), ticket);
		if (it == m_Leases.end ()) return false;
		m_Leases.erase (it);
		return true;
	}

	bool UploadLoadLedger::Cancel (const RequestedBlock & block)
	{
		std::lock_guard lock (m_Mutex);
		for (const auto & ticket : m_Leases)
			if (ticket->block == block) return !ticket->cancelled.exchange (true, std::memory_order_acq_rel);
		return false;
	}

	void UploadLoadLedger::CancelAll ()
	{
		std::lock_guard lock (m_Mutex);
		for (const auto & ticket : m_Leases) ticket->cancelled.store (true, std::memory_order_release);
	}

	std::vector<RequestedBlock> UploadLoadLedger::CancelForChoke ()
	{
		std::lock_guard lock (m_Mutex);
		std::vector<RequestedBlock> revoked;
		// Allocate before changing cancellation state. Every newly revoked
		// request will then have a bounded, allocation-free record for its
		// Fast rejection; duplicate CANCEL/choke never acknowledges twice.
		revoked.reserve (m_Leases.size ());
		for (const auto & ticket : m_Leases)
			if (!ticket->cancelled.exchange (true, std::memory_order_acq_rel)) revoked.push_back (ticket->block);
		return revoked;
	}

	void UploadLoadLedger::Close ()
	{
		std::lock_guard lock (m_Mutex);
		m_Closed = true;
		for (const auto & ticket : m_Leases) ticket->cancelled.store (true, std::memory_order_release);
	}

	bool UploadLoadLedger::Contains (const RequestedBlock & block) const
	{
		std::lock_guard lock (m_Mutex);
		return std::any_of (
			m_Leases.begin (), m_Leases.end (), [&block] (const Ticket & ticket) { return ticket->block == block; });
	}

	bool UploadLoadLedger::IsCancelled (const RequestedBlock & block) const
	{
		std::lock_guard lock (m_Mutex);
		for (const auto & ticket : m_Leases)
			if (ticket->block == block) return ticket->cancelled.load (std::memory_order_acquire);
		return false;
	}

	std::optional<TransferLimits> TransferLimits::Parse (
		std::string_view download, std::string_view upload, std::string_view slots, std::string_view maxFiles)
	{
		const auto read = [] (std::string_view text, uint32_t & result)
		{
			if (text.empty () || text.size () > 10) return false;
			const auto end = text.data () + text.size ();
			auto [ptr, error] = std::from_chars (text.data (), end, result);
			return error == std::errc { } && ptr == end;
		};
		TransferLimits limits;
		if (!read (download, limits.downloadKiB) || limits.downloadKiB > MaxKiB || !read (upload, limits.uploadKiB)
			|| limits.uploadKiB > MaxKiB || !read (slots, limits.uploadSlots) || !limits.uploadSlots
			|| limits.uploadSlots > MAX_TOTAL_PEERS || !read (maxFiles, limits.maxFilesPerTorrent)
			|| !IsValidNumTorrentFiles (limits.maxFilesPerTorrent))
			return std::nullopt;
		return limits;
	}

	TransferBudget::TransferBudget (uint32_t kib)
		: m_Rate (static_cast<uint64_t> (kib) * 1024)
		, m_Capacity (std::max<uint64_t> (REQUEST_BLOCK_SIZE, m_Rate) * 1000)
		, m_Credit (m_Capacity)
	{
	}

	void TransferBudget::SetLimit (uint32_t kib, uint64_t now)
	{
		Refill (now);
		TransferBudget updated (kib);
		m_Rate = updated.m_Rate;
		m_Capacity = updated.m_Capacity;
		m_Credit = std::min (m_Credit, m_Capacity);
	}

	void TransferBudget::Refill (uint64_t now)
	{
		if (m_Last && now <= *m_Last) return;
		// Even 1 KiB/s fills a one-block bucket in 16 seconds.
		if (m_Last && Limited ())
			m_Credit = std::min (m_Capacity, m_Credit + std::min<uint64_t> (now - *m_Last, 16000) * m_Rate);
		m_Last = now;
	}

	bool TransferBudget::CanCharge (size_t length) const
	{
		if (!length || length > REQUEST_BLOCK_SIZE) return false;
		if (!Limited ()) return true;
		return length * 1000 <= m_Credit;
	}

	bool TransferBudget::Charge (size_t length)
	{
		if (!CanCharge (length)) return false;
		if (Limited ()) m_Credit -= length * 1000;
		return true;
	}

	std::optional<size_t> TransferOrder::Next (std::span<const Candidate> peers, bool reciprocal, const Candidate * web)
	{
		if (peers.size () > MAX_TOTAL_PEERS) return std::nullopt;
		std::optional<size_t> best;
		const auto rank = [&] (const Candidate & peer)
		{
			return std::tuple { m_Last && peer.hash <= *m_Last, peer.hash,
				reciprocal ? std::numeric_limits<uint64_t>::max () - peer.rate : 0, peer.lastTurn };
		};
		for (size_t i = 0; i < peers.size (); ++i)
			if (peers[i].eligible && (!best || rank (peers[i]) < rank (peers[*best]))) best = i;
		if (!reciprocal && web && web->eligible && (!best || rank (*web) < rank (peers[*best])))
		{
			m_Last = web->hash;
			return peers.size ();
		}
		if (best) m_Last = peers[*best].hash;
		return best;
	}

	uint32_t TransferOrder::SelectSlots (std::span<Candidate> peers, uint32_t limit, uint64_t now, uint64_t & turn)
	{
		constexpr auto duration = UploadSlotPolicy::RotationSeconds * 1000;
		if (peers.size () > MAX_TOTAL_PEERS || limit > MAX_TOTAL_PEERS) limit = 0;
		uint32_t count = 0;
		for (auto & peer : peers)
		{
			peer.granted
				= peer.granted && peer.eligible && count < limit && now >= peer.since && now - peer.since < duration;
			if (peer.granted)
			{
				peer.eligible = false;
				++count;
			}
		}
		while (count < limit)
		{
			// Toggle on a full torrent cycle. Clock parity can
			// starve one swarm's optimistic peers indefinitely
			// with two torrents competing for one slot.
			const bool wrap = m_Last
				&& std::none_of (peers.begin (), peers.end (),
					[&] (const auto & peer) { return peer.eligible && peer.hash > *m_Last; });
			const bool reciprocal = m_ReciprocalRound != wrap;
			const auto next = Next (peers, reciprocal);
			if (!next) break;
			m_ReciprocalRound = reciprocal;
			auto & peer = peers[*next];
			peer.granted = true;
			peer.eligible = false;
			peer.lastTurn = ++turn;
			peer.since = now;
			++count;
		}
		return count;
	}

	std::span<const UploadSlotPolicy::Peer> UploadSlotPolicy::Update (std::span<const Peer> eligible, uint64_t now)
	{
		if (eligible.empty () || eligible.size () > MAX_PEERS_PER_TORRENT)
		{
			Reset ();
			return { };
		}
		std::vector<Peer> candidates (eligible.begin (), eligible.end ());
		std::sort (candidates.begin (), candidates.end ());
		candidates.erase (std::unique (candidates.begin (), candidates.end ()), candidates.end ());
		// Rebase a backward sample without rotating a fresh cohort.
		if (m_LastRotation && now < *m_LastRotation) m_LastRotation = now;
		if (!m_LastRotation || now - *m_LastRotation >= RotationSeconds)
		{
			m_Selected.clear ();
			m_LastRotation = now;
		}
		else
			std::erase_if (m_Selected, [&candidates] (const Peer & peer)
				{ return !std::binary_search (candidates.begin (), candidates.end (), peer); });
		auto next
			= m_Cursor ? std::upper_bound (candidates.begin (), candidates.end (), *m_Cursor) : candidates.begin ();
		const auto start = static_cast<size_t> (std::distance (candidates.begin (), next));
		for (size_t step = 0; step < candidates.size () && m_Selected.size () < MaxSlots; ++step)
		{
			const auto & peer = candidates[(start + step) % candidates.size ()];
			if (Selected (peer)) continue;
			m_Selected.push_back (peer);
			m_Cursor = peer;
		}
		return m_Selected;
	}

	bool UploadSlotPolicy::Selected (const Peer & peer) const
	{
		return std::find (m_Selected.begin (), m_Selected.end (), peer) != m_Selected.end ();
	}

	void UploadSlotPolicy::Reset ()
	{
		m_Selected.clear ();
		m_Cursor.reset ();
		m_LastRotation.reset ();
	}

	// BEncoded

	constexpr size_t BENCODED_MAX_DEPTH = 10;
	constexpr size_t BENCODED_MAX_DICTIONARY_KEYS = 4096;
	constexpr size_t BENCODED_MAX_LIST_ITEMS = 1024 * 1024;
	constexpr size_t MAX_TORRENT_PATH_COMPONENT_LENGTH = 255;
	constexpr size_t MAX_TORRENT_PATH_COMPONENTS = 256;

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0
#endif

	namespace
	{
#ifdef _WIN32
		bool HasReparsePoint (const std::filesystem::path & path)
		{
			auto attributes = GetFileAttributesW (path.c_str ());
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
		}
#endif

		bool ArePathComponentsEqual (const std::filesystem::path & a, const std::filesystem::path & b)
		{
#ifdef _WIN32
			return boost::iequals (a.native (), b.native ()); // NTFS is case-insensitive
#else
			return a == b;
#endif
		}

		enum class FileAccess
		{
			eRead,
			eReadWrite,
			eReadWriteCreate,
			eCreateExclusive,
			eOpenForReplacement
		};

		int OpenNoFollowAt (
			const std::filesystem::path & root, const std::filesystem::path & relative, FileAccess access)
		{
			if (!IsSafeRelativePath (relative)) return -1;

#ifdef _WIN32
			auto fullPath = root;
			for (auto it = relative.begin (); it != relative.end (); ++it)
			{
				fullPath /= *it;
				auto attributes = GetFileAttributesW (fullPath.c_str ());
				if (attributes == INVALID_FILE_ATTRIBUTES)
				{
					// Missing intermediate directories must not be created by a
					// file open; a missing leaf is expected before creation.
					if (std::next (it) != relative.end ()) return -1;
				}
				else if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
					return -1; // never follow junctions or symlinks below the root
			}
			int flags = _O_BINARY | _O_NOINHERIT;
			switch (access)
			{
			case FileAccess::eRead: flags |= _O_RDONLY; break;
			case FileAccess::eReadWrite: flags |= _O_RDWR; break;
			case FileAccess::eReadWriteCreate: flags |= _O_RDWR | _O_CREAT; break;
			case FileAccess::eCreateExclusive: flags |= _O_WRONLY | _O_CREAT | _O_EXCL; break;
			case FileAccess::eOpenForReplacement: flags |= _O_WRONLY | _O_CREAT; break;
			default: return -1;
			}
			const DWORD mode = access == FileAccess::eRead ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
			const DWORD creation = (flags & _O_EXCL) ? CREATE_NEW : (flags & _O_CREAT) ? OPEN_ALWAYS : OPEN_EXISTING;
			HANDLE file = CreateFileW (fullPath.c_str (), mode, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, creation,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE) return -1;
			const int fd = _open_osfhandle (reinterpret_cast<intptr_t> (file), flags & ~(_O_CREAT | _O_EXCL));
			if (fd < 0) CloseHandle (file);
			return fd;
#else
			int directory
				= ::open (root.empty () ? "." : root.c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
			if (directory < 0) return -1;

			for (auto it = relative.begin (); it != relative.end (); ++it)
			{
				bool isLeaf = std::next (it) == relative.end ();
				int flags;
				if (isLeaf)
				{
					// O_NONBLOCK keeps a planted FIFO from blocking the disk
					// service; regular files ignore it. The descriptor is
					// checked with fstat by the caller.
					flags = O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
#ifdef O_NOCTTY
					flags |= O_NOCTTY;
#endif
					switch (access)
					{
					case FileAccess::eRead: flags |= O_RDONLY; break;
					case FileAccess::eReadWrite: flags |= O_RDWR; break;
					case FileAccess::eReadWriteCreate: flags |= O_RDWR | O_CREAT; break;
					case FileAccess::eCreateExclusive: flags |= O_WRONLY | O_CREAT | O_EXCL; break;
					case FileAccess::eOpenForReplacement: flags |= O_WRONLY | O_CREAT; break;
					default:
						::close (directory);
						errno = EINVAL;
						return -1;
					}
				}
				else
					flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;

				int fd = ::openat (directory, it->c_str (), flags, 0666);
				int savedErrno = errno;
				::close (directory);
				if (fd < 0)
				{
					errno = savedErrno;
					return -1;
				}
				if (isLeaf) return fd;
				directory = fd;
			}
			// IsSafeRelativePath() rejects empty paths, so the loop always
			// returns the leaf descriptor above. Keep a defensive failure for
			// an unexpected implementation change.
			::close (directory);
			errno = EINVAL;
			return -1;
#endif
		}

		int OpenNoFollow (const std::filesystem::path & path, FileAccess access)
		{
			if (path.empty ()) return -1;
			auto parent = path.parent_path ();
			auto leaf = path.filename ();
			if (leaf.empty ()) return -1;
			return OpenNoFollowAt (parent.empty () ? std::filesystem::path (".") : parent, leaf, access);
		}

		void CloseFile (int fd)
		{
			if (fd < 0) return;
#ifdef _WIN32
			_close (fd);
#else
			::close (fd);
#endif
		}

		long ReadSome (int fd, void * buf, size_t len)
		{
			if (!len) return 0;
#ifdef _WIN32
			return _read (fd, buf, static_cast<unsigned int> (std::min<size_t> (len, INT_MAX)));
#else
			ssize_t result;
			do result = ::read (fd, buf, len);
			while (result < 0 && errno == EINTR);
			return static_cast<long> (result);
#endif
		}

		bool WriteAll (int fd, const void * buf, size_t len)
		{
			auto data = static_cast<const uint8_t *> (buf);
			if (len && !data) return false;
			size_t written = 0;
			while (written < len)
			{
#ifdef _WIN32
				auto n = _write (
					fd, data + written, static_cast<unsigned int> (std::min<size_t> (len - written, INT_MAX)));
#else
				ssize_t n;
				do n = ::write (fd, data + written, len - written);
				while (n < 0 && errno == EINTR);
#endif
				if (n <= 0) return false;
				written += static_cast<size_t> (n);
			}
			return true;
		}

		bool ReadAt (int fd, size_t offset, uint8_t * buf, size_t len)
		{
			if (offset > std::numeric_limits<size_t>::max () - len) return false;
			size_t read = 0;
			while (read < len)
			{
#ifdef _WIN32
				if (_lseeki64 (fd, static_cast<__int64> (offset + read), SEEK_SET) < 0) return false;
				auto n = _read (fd, buf + read, static_cast<unsigned int> (std::min<size_t> (len - read, INT_MAX)));
#else
				ssize_t n;
				do n = ::pread (fd, buf + read, len - read, static_cast<off_t> (offset + read));
				while (n < 0 && errno == EINTR);
#endif
				if (n < 0) return false;
				if (n == 0) return false; // truncated file: never accept a short read
				read += static_cast<size_t> (n);
			}
			return true;
		}

		bool WriteAt (int fd, size_t offset, const uint8_t * buf, size_t len)
		{
			if (offset > std::numeric_limits<size_t>::max () - len) return false;
			size_t written = 0;
			while (written < len)
			{
#ifdef _WIN32
				if (_lseeki64 (fd, static_cast<__int64> (offset + written), SEEK_SET) < 0) return false;
				auto n
					= _write (fd, buf + written, static_cast<unsigned int> (std::min<size_t> (len - written, INT_MAX)));
#else
				ssize_t n;
				do n = ::pwrite (fd, buf + written, len - written, static_cast<off_t> (offset + written));
				while (n < 0 && errno == EINTR);
#endif
				if (n <= 0) return false;
				written += static_cast<size_t> (n);
			}
			return true;
		}

		bool TruncateFile (int fd, size_t size)
		{
#ifdef _WIN32
			return _chsize_s (fd, static_cast<__int64> (size)) == 0;
#else
			return ::ftruncate (fd, static_cast<off_t> (size)) == 0;
#endif
		}

		bool IsRegularFileDescriptor (int fd)
		{
#ifdef _WIN32
			struct _stat64 status;
			BY_HANDLE_FILE_INFORMATION info { };
			return _fstat64 (fd, &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG
				&& GetFileInformationByHandle (reinterpret_cast<HANDLE> (_get_osfhandle (fd)), &info)
				&& info.nNumberOfLinks == 1 && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
			struct stat status;
			return ::fstat (fd, &status) == 0 && S_ISREG (status.st_mode) && status.st_nlink == 1;
#endif
		}
	}

	std::filesystem::path TorrentPathFromUtf8 (std::string_view utf8)
	{
		if (utf8.empty () || utf8.size () > MAX_TORRENT_PATH_COMPONENT_LENGTH
			|| utf8.find ('\0') != utf8.npos || utf8 == "." || utf8 == ".."
			|| utf8.find ('/') != utf8.npos || utf8.find ('\\') != utf8.npos)
			return { };
		return TorrentPathFromUtf8Path (utf8);
	}

	std::filesystem::path TorrentPathFromUtf8Path (std::string_view utf8)
	{
		if (utf8.empty () || utf8.size () > 32767 || utf8.find ('\0') != utf8.npos) return { };
#ifdef _WIN32
		if (utf8.size () > static_cast<size_t> (std::numeric_limits<int>::max ())) return { };
		const int length = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data (),
			static_cast<int> (utf8.size ()), nullptr, 0);
		if (length <= 0 || length > 32767) return { };
		std::wstring wide (static_cast<size_t> (length), L'\0');
		if (MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data (), static_cast<int> (utf8.size ()),
				wide.data (), length)
			!= length)
			return { };
		return std::filesystem::path (std::move (wide));
#else
		return std::filesystem::path (std::string (utf8));
#endif
	}

	std::string TorrentPathComponentToUtf8 (const std::filesystem::path & component)
	{
		// Windows path::u8string encodes the wide component as UTF-8;
		// POSIX stores the original bytes directly.
		const auto utf8 = component.u8string ();
		return std::string (reinterpret_cast<const char *> (utf8.data ()), utf8.size ());
	}

	bool IsSafeRelativePath (const std::filesystem::path & path)
	{
		if (path.empty () || path.is_absolute () || path.has_root_name () || path.has_root_directory ()) return false;
		for (const auto & component : path)
		{
			if (component.empty () || component == "." || component == "..") return false;
			const auto & native = component.native ();
			if (native.find (static_cast<std::filesystem::path::value_type> ('\0')) != native.npos) return false;
		}
		return true;
	}

	bool IsWindowsReservedDeviceName (std::string_view component)
	{
		static constexpr std::array<std::string_view, 22> reserved { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3",
			"COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7",
			"LPT8", "LPT9" };
		// Win32 resolves only the part before the first '.', after removing
		// the trailing spaces and dots it ignores, so "CON .txt" and
		// "AUX..txt" address the same devices as "CON.txt" and "AUX.txt".
		auto stem = component.substr (0, component.find ('.'));
		while (!stem.empty () && (stem.back () == ' ' || stem.back () == '.')) stem.remove_suffix (1);
		if (stem.empty () || stem.size () > 4) return false; // longest reserved name
		char upper[4] { };
		for (size_t i = 0; i < stem.size (); ++i)
		{
			const auto ch = static_cast<unsigned char> (stem[i]);
			// Only ASCII letters can name a device; anything else is not
			// one of the fixed entries above.
			if (ch < 0x20 || ch >= 0x7F) return false;
			upper[i] = static_cast<char> (std::toupper (ch));
		}
		const std::string_view name (upper, stem.size ());
		return std::find (reserved.begin (), reserved.end (), name) != reserved.end ();
	}

	bool IsPathLexicallyWithinRoot (const std::filesystem::path & root, const std::filesystem::path & target)
	{
		if (root.empty () || target.empty ()) return false;
		auto relative = target.lexically_normal ().lexically_relative (root.lexically_normal ());
		return !relative.empty () && IsSafeRelativePath (relative);
	}

	bool IsPathWithinRoot (
		const std::filesystem::path & root, const std::filesystem::path & target, bool allowDirectoryLeaf)
	{
		if (root.empty () || target.empty ()) return false;

		std::error_code ec;
		auto absoluteRoot = std::filesystem::absolute (root, ec).lexically_normal ();
		if (ec || absoluteRoot.empty ()) return false;
		auto absoluteTarget = std::filesystem::absolute (target, ec).lexically_normal ();
		if (ec || absoluteTarget.empty ()) return false;

		auto rootStatus = std::filesystem::symlink_status (absoluteRoot, ec);
		if (ec)
		{
			if (ec != std::errc::no_such_file_or_directory) return false;
			ec.clear ();
		}
		else if (std::filesystem::is_symlink (rootStatus))
			return false;
#ifdef _WIN32
		if (HasReparsePoint (absoluteRoot)) return false;
#endif

		auto rootIt = absoluteRoot.begin ();
		auto targetIt = absoluteTarget.begin ();
		for (; rootIt != absoluteRoot.end (); ++rootIt, ++targetIt)
		{
			if (targetIt == absoluteTarget.end () || !ArePathComponentsEqual (*rootIt, *targetIt)) return false;
		}
		if (targetIt == absoluteTarget.end ()) return false; // root itself is not a file target

		auto current = absoluteRoot;
		while (targetIt != absoluteTarget.end ())
		{
			current /= *targetIt;
			auto nextIt = targetIt;
			++nextIt;
			bool isLeaf = nextIt == absoluteTarget.end ();

			auto status = std::filesystem::symlink_status (current, ec);
			if (ec)
			{
				if (ec != std::errc::no_such_file_or_directory) return false;
				ec.clear ();
				// Missing components may be created by us. Their parent has
				// already been checked and every later open/creation rechecks
				// without following symlinks.
			}
			else
			{
				if (std::filesystem::is_symlink (status)) return false;
#ifdef _WIN32
				if (HasReparsePoint (current)) return false;
#endif
				if (isLeaf)
				{
					if (!std::filesystem::is_regular_file (status)
						&& !(allowDirectoryLeaf && std::filesystem::is_directory (status)))
						return false;
				}
				else if (!std::filesystem::is_directory (status))
					return false;
			}
			targetIt = nextIt;
		}
		return true;
	}

	namespace
	{
		bool ReadBoundedFromFd (int fd, size_t maxBytes, std::vector<uint8_t> & content, std::string & error)
		{
			content.clear ();
			std::array<uint8_t, 64 * 1024> chunk;
			size_t total = 0;
			for (;;)
			{
				auto n = ReadSome (fd, chunk.data (), chunk.size ());
				if (n < 0)
				{
					error = "can't read file";
					content.clear ();
					return false;
				}
				if (!n) break;
				if (static_cast<size_t> (n) > maxBytes - total)
				{
					error = "file is too large";
					content.clear ();
					return false;
				}
				content.insert (content.end (), chunk.begin (), chunk.begin () + n);
				total += static_cast<size_t> (n);
			}
			if (!total)
			{
				error = "empty file";
				return false;
			}
			return true;
		}
	}

	bool ReadFileBoundedNoFollow (
		const std::filesystem::path & path, size_t maxBytes, std::vector<uint8_t> & content, std::string & error)
	{
		content.clear ();
		error.clear ();
		int fd = OpenNoFollow (path, FileAccess::eRead);
		if (fd < 0)
		{
			error = "can't open file";
			return false;
		}
		if (!IsRegularFileDescriptor (fd))
		{
			error = "not a regular file";
			CloseFile (fd);
			return false;
		}
		bool ok = ReadBoundedFromFd (fd, maxBytes, content, error);
		CloseFile (fd);
		return ok;
	}

	bool ReadFileBoundedNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		size_t maxBytes, std::vector<uint8_t> & content, std::string & error)
	{
		content.clear ();
		error.clear ();
		int fd = OpenNoFollowAt (root, relativePath, FileAccess::eRead);
		if (fd < 0)
		{
			error = "can't open file";
			return false;
		}
		if (!IsRegularFileDescriptor (fd))
		{
			error = "not a regular file";
			CloseFile (fd);
			return false;
		}
		bool ok = ReadBoundedFromFd (fd, maxBytes, content, error);
		CloseFile (fd);
		return ok;
	}

	bool WriteFileNoFollow (const std::filesystem::path & path, const void * data, size_t len)
	{
		int fd = OpenNoFollow (path, FileAccess::eOpenForReplacement);
		if (fd < 0) return false;
		if (!IsRegularFileDescriptor (fd) || !TruncateFile (fd, 0))
		{
			CloseFile (fd);
			return false;
		}
		bool ok = !len || WriteAll (fd, data, len);
		CloseFile (fd);
		return ok;
	}

	bool WriteFileNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativePath, const void * data, size_t len)
	{
		int fd = OpenNoFollowAt (root, relativePath, FileAccess::eOpenForReplacement);
		if (fd < 0) return false;
		if (!IsRegularFileDescriptor (fd) || !TruncateFile (fd, 0))
		{
			CloseFile (fd);
			return false;
		}
		bool ok = !len || WriteAll (fd, data, len);
		CloseFile (fd);
		return ok;
	}

	bool RemoveFileNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		std::string & error, std::optional<uint64_t> expectedLength)
	{
		error.clear ();
		if (root.empty () || !IsSafeRelativePath (relativePath))
		{
			error = "invalid removal target";
			return false;
		}
#ifdef _WIN32
		auto target = root / relativePath;
		if (!IsPathWithinRoot (root, target, false))
		{
			error = "unsafe removal path";
			return false;
		}
		HANDLE leaf = CreateFileW (target.c_str (), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
			OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (leaf != INVALID_HANDLE_VALUE)
		{
			BY_HANDLE_FILE_INFORMATION info { };
			FILE_DISPOSITION_INFO removal { TRUE };
			const bool safe = GetFileInformationByHandle (leaf, &info) && info.nNumberOfLinks == 1
				&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
				&& (!expectedLength || *expectedLength == ((uint64_t (info.nFileSizeHigh) << 32) | info.nFileSizeLow))
				&& SetFileInformationByHandle (leaf, FileDispositionInfo, &removal, sizeof (removal));
			CloseHandle (leaf);
			if (!safe) error = "unsafe or unavailable removal target";
			return safe;
		}
		auto code = GetLastError ();
		if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return true;
		error = "cannot remove file";
		return false;
#else
		int directory = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (directory < 0)
		{
			if (errno == ENOENT) return true;
			error = "cannot open removal root";
			return false;
		}
		for (const auto & component : relativePath.parent_path ())
		{
			int next = ::openat (directory, component.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
			int code = errno;
			::close (directory);
			if (next < 0)
			{
				if (code == ENOENT) return true;
				error = "unsafe removal parent";
				return false;
			}
			directory = next;
		}
		struct stat status { };
		if (::fstatat (directory, relativePath.filename ().c_str (), &status, AT_SYMLINK_NOFOLLOW))
		{
			const bool missing = errno == ENOENT;
			::close (directory);
			if (!missing) error = "cannot inspect removal target";
			return missing;
		}
		// Metadata cleanup may unlink a symlink itself. A shared
		// regular inode has no exclusive deletion authority.
		if ((expectedLength || !S_ISLNK (status.st_mode))
			&& (!S_ISREG (status.st_mode) || status.st_nlink != 1
				|| (expectedLength
					&& (status.st_size < 0 || static_cast<uint64_t> (status.st_size) != *expectedLength))))
		{
			::close (directory);
			error = "unsafe removal target";
			return false;
		}
		int result = ::unlinkat (directory, relativePath.filename ().c_str (), 0);
		int code = errno;
		// Missing derived state needs no durability write. A successful
		// unlink is durable only after its containing directory has been
		// synced.
		bool ok = result == 0 ? i2p::fs::SyncDirectory (directory) : code == ENOENT;
		::close (directory);
		if (!ok) error = "cannot remove file or synchronize removal";
		return ok;
#endif
	}

	bool WriteFileAtomicNoFollow (const std::filesystem::path & root, const std::filesystem::path & relativePath,
		const void * data, size_t len, std::string & error)
	{
		error.clear ();
		auto fail = [&error] (std::string_view why)
		{
			error = why;
			return false;
		};
		if (root.empty () || !IsSafeRelativePath (relativePath) || (len && !data))
			return fail ("invalid atomic write target");
		std::array<uint8_t, 16> random;
		if (RAND_bytes (random.data (), static_cast<int> (random.size ())) != 1)
			return fail ("cannot randomize temporary name");
		static constexpr char hex[] = "0123456789abcdef";
		std::string temporary = ".openi2pd-";
		for (auto byte : random)
		{
			temporary += hex[byte >> 4];
			temporary += hex[byte & 15];
		}
#ifdef _WIN32
		auto parent = root / relativePath.parent_path ();
		auto target = root / relativePath;
		auto staging = parent / temporary;
		if (!IsPathWithinRoot (root, target, false) || !IsPathWithinRoot (root, staging, false))
			return fail ("unsafe atomic write path");
		auto attributes = GetFileAttributesW (target.c_str ());
		if (attributes != INVALID_FILE_ATTRIBUTES
			&& (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
			return fail ("unsafe existing target");
		if (attributes != INVALID_FILE_ATTRIBUTES)
		{
			HANDLE existing = CreateFileW (target.c_str (), FILE_READ_ATTRIBUTES,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (existing == INVALID_HANDLE_VALUE) return fail ("cannot inspect existing target");
			BY_HANDLE_FILE_INFORMATION info;
			bool safe = GetFileInformationByHandle (existing, &info) && info.nNumberOfLinks == 1
				&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
			CloseHandle (existing);
			if (!safe) return fail ("unsafe linked atomic write target");
		}
		HANDLE file = CreateFileW (staging.c_str (), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (file == INVALID_HANDLE_VALUE) return fail ("cannot create atomic staging file");
		bool ok = true;
		size_t offset = 0;
		while (offset < len)
		{
			DWORD written = 0;
			auto chunk = static_cast<DWORD> (std::min<size_t> (len - offset, 1024 * 1024));
			if (!WriteFile (file, static_cast<const uint8_t *> (data) + offset, chunk, &written, nullptr) || !written)
			{
				ok = false;
				break;
			}
			offset += written;
		}
		if (ok) ok = FlushFileBuffers (file) != 0;
		if (!CloseHandle (file)) ok = false;
		if (ok)
			ok = IsPathWithinRoot (root, target, false)
				&& MoveFileExW (staging.c_str (), target.c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		if (!ok)
		{
			DeleteFileW (staging.c_str ());
			return fail ("atomic file replacement failed");
		}
		return true;
#else
		int directory = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (directory < 0) return fail ("cannot open atomic write root");
		for (const auto & component : relativePath.parent_path ())
		{
			auto next = ::openat (directory, component.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
			CloseFile (directory);
			if (next < 0) return fail ("cannot traverse atomic write parent");
			directory = next;
		}
		auto leaf = relativePath.filename ().native ();
		auto safeTarget = [&] ()
		{
			struct stat status;
			if (::fstatat (directory, leaf.c_str (), &status, AT_SYMLINK_NOFOLLOW)) return errno == ENOENT;
			return S_ISREG (status.st_mode) && status.st_nlink == 1;
		};
		if (!safeTarget ())
		{
			CloseFile (directory);
			return fail ("unsafe existing atomic write target");
		}
		auto fd = ::openat (directory, temporary.c_str (), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
		if (fd < 0)
		{
			CloseFile (directory);
			return fail ("cannot create atomic staging file");
		}
		// Regular-file durability remains strict; only the parent directory
		// sync below uses the directory-only portability policy.
		bool ok = WriteAll (fd, data, len) && ::fsync (fd) == 0;
		if (::close (fd)) ok = false;
		if (ok) ok = safeTarget () && ::renameat (directory, temporary.c_str (), directory, leaf.c_str ()) == 0;
		if (!ok)
		{
			::unlinkat (directory, temporary.c_str (), 0);
			CloseFile (directory);
			return fail ("atomic file replacement failed");
		}
		ok = i2p::fs::SyncDirectory (directory);
		CloseFile (directory);
		if (!ok) return fail ("replacement completed but parent sync failed");
		return true;
#endif
	}

	bool PromoteFileNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relative, uint64_t length, bool recoverOnly)
	{
		if (!IsSafeRelativePath (relative)) return false;
		auto part = relative;
		part += ".part";
		if (!IsPathWithinRoot (root, root / part, false) || !IsPathWithinRoot (root, root / relative, false))
			return false;
#ifdef _WIN32
		if (recoverOnly) return false;
		const auto from = root / part, to = root / relative;
		std::error_code ec;
		const bool staged = std::filesystem::exists (from, ec);
		if (ec) return false;
		const int fd = OpenNoFollowAt (root, staged ? part : relative, FileAccess::eRead);
		if (fd < 0) return false;
		const auto bytes = _filelengthi64 (fd);
		const bool valid = IsRegularFileDescriptor (fd) && bytes >= 0 && static_cast<uint64_t> (bytes) == length;
		CloseFile (fd);
		return valid && (!staged || MoveFileExW (from.c_str (), to.c_str (), MOVEFILE_WRITE_THROUGH));
#else
		int directory = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (directory < 0) return false;
		auto close = i2p::modern::ScopeExit ([&] { ::close (directory); });
		for (const auto & component : relative.parent_path ())
		{
			const int child = ::openat (directory, component.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
			if (child < 0) return false;
			::close (directory);
			directory = child;
		}
		const auto from = part.filename (), to = relative.filename ();
		auto valid = [length] (const struct stat & info)
		{ return S_ISREG (info.st_mode) && info.st_size >= 0 && static_cast<uint64_t> (info.st_size) == length; };
		struct stat source { }, target { }, current { };
		int sourceFlags = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
#ifdef O_NOCTTY
		sourceFlags |= O_NOCTTY;
#endif
		const int fd = ::openat (directory, from.c_str (), sourceFlags);
		if (fd < 0)
			return !recoverOnly && errno == ENOENT && !::fstatat (directory, to.c_str (), &target, AT_SYMLINK_NOFOLLOW)
				&& valid (target) && target.st_nlink == 1;
		auto retire = i2p::modern::ScopeExit ([fd] { ::close (fd); });
		// The staged file sync stays strict; the directory syncs below use
		// the directory-only portability policy.
		if (::fstat (fd, &source) || !valid (source) || source.st_nlink < 1 || source.st_nlink > 2
			|| (recoverOnly && (source.st_nlink != 2 || source.st_uid != ::geteuid ())) || ::fsync (fd))
			return false;
		// A second link is legal only for an interrupted promotion
		// to this exact sibling. Do not create a third name.
		if (source.st_nlink == 1 && ::linkat (directory, from.c_str (), directory, to.c_str (), 0)) return false;
		auto matches = [&source, valid] (const struct stat & info)
		{ return valid (info) && info.st_nlink == 2 && info.st_dev == source.st_dev && info.st_ino == source.st_ino; };
		return !::fstatat (directory, to.c_str (), &target, AT_SYMLINK_NOFOLLOW) && matches (target)
			&& !::fstatat (directory, from.c_str (), &current, AT_SYMLINK_NOFOLLOW) && matches (current)
			&& i2p::fs::SyncDirectory (directory) && !::unlinkat (directory, from.c_str (), 0)
			&& i2p::fs::SyncDirectory (directory);
#endif
	}

	bool CreateFileWithSizeNoFollow (const std::filesystem::path & path, size_t size)
	{
		int fd = OpenNoFollow (path, FileAccess::eCreateExclusive);
		if (fd < 0) return false;
		bool ok = IsRegularFileDescriptor (fd) && TruncateFile (fd, size);
		CloseFile (fd);
		return ok;
	}

	bool CreateFileWithSizeNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativePath, size_t size)
	{
		int fd = OpenNoFollowAt (root, relativePath, FileAccess::eCreateExclusive);
		if (fd < 0) return false;
		bool ok = IsRegularFileDescriptor (fd) && TruncateFile (fd, size);
		CloseFile (fd);
		return ok;
	}

	bool CreateDirectoriesWithinRootNoFollow (
		const std::filesystem::path & root, const std::filesystem::path & relativeDirectory)
	{
		if (!relativeDirectory.empty () && relativeDirectory != "." && !IsSafeRelativePath (relativeDirectory))
			return false;

		// The root itself is the trusted configuration value. Create it when
		// missing, but never accept a symlink as the root directory.
		std::error_code ec;
		auto rootStatus = std::filesystem::symlink_status (root, ec);
		if (ec && ec != std::errc::no_such_file_or_directory) return false;
		ec.clear ();
		if (!std::filesystem::is_directory (rootStatus))
		{
			if (std::filesystem::is_symlink (rootStatus)) return false;
			std::filesystem::create_directories (root, ec);
			if (ec) return false;
			rootStatus = std::filesystem::symlink_status (root, ec);
			if (ec || std::filesystem::is_symlink (rootStatus) || !std::filesystem::is_directory (rootStatus))
				return false;
		}
#ifdef _WIN32
		if (HasReparsePoint (root)) return false;
#endif
		if (relativeDirectory.empty () || relativeDirectory == ".") return true;
#ifdef _WIN32
		auto current = root;
		for (const auto & component : relativeDirectory)
		{
			current /= component;
			if (!CreateDirectoryW (current.c_str (), nullptr) && GetLastError () != ERROR_ALREADY_EXISTS) return false;
			auto attributes = GetFileAttributesW (current.c_str ());
			if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
				|| (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
				return false;
		}
		return true;
#else
		int directory = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
		if (directory < 0) return false;
		for (const auto & component : relativeDirectory)
		{
			if (::mkdirat (directory, component.c_str (), 0755) != 0 && errno != EEXIST)
			{
				::close (directory);
				return false;
			}
			int fd = ::openat (directory, component.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
			if (fd < 0)
			{
				::close (directory);
				return false;
			}
			::close (directory);
			directory = fd;
		}
		::close (directory);
		return true;
#endif
	}

	// Tracker-provided counters travel as signed 64-bit bencode integers.
	// Clamp them instead of truncating an out-of-range value into int.
	static int ClampTrackerCount (int64_t value)
	{
		return (int)std::clamp<int64_t> (value, 0, std::numeric_limits<int>::max ());
	}

	bool IsValidTorrentMetaText (std::string_view text, size_t maxBytes)
	{
		if (text.size () > maxBytes) return false;
		for (size_t i = 0; i < text.size ();)
		{
			auto ch = static_cast<unsigned char> (text[i++]);
			uint32_t cp = ch;
			size_t extra = 0;
			if (ch >= 0xC2 && ch <= 0xDF)
			{
				cp = ch & 0x1F;
				extra = 1;
			}
			else if (ch >= 0xE0 && ch <= 0xEF)
			{
				cp = ch & 0x0F;
				extra = 2;
			}
			else if (ch >= 0xF0 && ch <= 0xF4)
			{
				cp = ch & 0x07;
				extra = 3;
			}
			else if (ch >= 0x80)
				return false;
			if (extra > text.size () - i) return false;
			for (size_t j = 0; j < extra; ++j)
			{
				auto next = static_cast<unsigned char> (text[i++]);
				if ((next & 0xC0) != 0x80) return false;
				cp = (cp << 6) | (next & 0x3F);
			}
			if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF
				|| (cp >= 0xD800 && cp <= 0xDFFF))
				return false;
			if (cp < 0x20 && cp != '\t' && cp != '\n') return false;
			// Unicode category Cc: DEL and C1 (U+0080..U+009F).
			if (cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) return false;
		}
		return true;
	}

	bool IsValidTorrentCreationWebSeeds (const std::vector<std::string> & webSeeds, bool privateTorrent)
	{
		if (webSeeds.empty ()) return true;
		if (privateTorrent || webSeeds.size () > MAX_TORRENT_WEB_SEEDS) return false;
		// Account for the list delimiters and every byte-string header up
		// front so an oversized url-list never reaches bencode output.
		size_t encodedLength = 2;
		for (size_t i = 0; i < webSeeds.size (); ++i)
		{
			const auto & url = webSeeds[i];
			if (url.empty () || url.size () > MAX_TORRENT_WEB_SEED_LENGTH || !TorrentHttpResource::Parse (url))
				return false;
			for (size_t earlier = 0; earlier < i; ++earlier)
				if (webSeeds[earlier] == url) return false;
			size_t digits = 1;
			for (size_t value = url.size (); value >= 10; value /= 10) ++digits;
			const size_t entryLength = digits + 1 + url.size ();
			if (entryLength > MAX_TORRENT_TOP_LEVEL_EXTRA_BYTES - encodedLength) return false;
			encodedLength += entryLength;
		}
		return encodedLength <= MAX_TORRENT_TOP_LEVEL_EXTRA_BYTES;
	}

	std::pair<std::string_view, size_t> ExtractByteString (std::string_view buf)
	{
		// A byte string starts with a decimal length without sign, leading
		// zeroes or embedded whitespace, followed by ':' and exactly that
		// many bytes.
		size_t pos = 0;
		while (pos < buf.size () && buf[pos] >= '0' && buf[pos] <= '9') pos++;
		if (!pos || pos >= buf.size () || buf[pos] != ':') return { std::string_view { }, 0 };
		if (buf[0] == '0' && pos != 1) return { std::string_view { }, 0 }; // no leading zeroes
		size_t len = 0;
		auto res = std::from_chars (buf.data (), buf.data () + pos, len);
		if (res.ec != std::errc () || res.ptr != buf.data () + pos) return { std::string_view { }, 0 };
		if (len > buf.size () - pos - 1) return { std::string_view { }, 0 };
		return { buf.substr (pos + 1, len), pos + 1 + len };
	}

	std::pair<int64_t, size_t> ExtractInteger (std::string_view buf)
	{
		if (buf.size () < 3 || buf[0] != 'i') return { 0, 0 };
		size_t pos = 1;
		bool negative = false;
		if (buf[pos] == '-')
		{
			negative = true;
			pos++;
		}
		size_t digitsStart = pos;
		while (pos < buf.size () && buf[pos] >= '0' && buf[pos] <= '9') pos++;
		if (pos == digitsStart || pos >= buf.size () || buf[pos] != 'e') return { 0, 0 };
		if (buf[digitsStart] == '0' && pos - digitsStart != 1) return { 0, 0 }; // no leading zeroes
		if (negative && pos - digitsStart == 1 && buf[digitsStart] == '0') return { 0, 0 }; // no -0
		int64_t value = 0;
		auto res = std::from_chars (buf.data () + (negative ? digitsStart - 1 : digitsStart), buf.data () + pos, value);
		if (res.ec != std::errc () || res.ptr != buf.data () + pos) return { 0, 0 };
		return { value, pos + 1 };
	}

	static size_t ParseBEncoded (std::string_view buf, size_t depth); // recursive
	size_t ParseDictionary (
		std::string_view buf, std::function<size_t (std::string_view key, std::string_view buf)> handler, size_t depth)
	{
		if (depth > BENCODED_MAX_DEPTH || buf.empty () || buf[0] != 'd') return 0;
		buf = buf.substr (1);
		size_t len = 1;
		std::set<std::string_view> keys;
		while (!buf.empty () && buf[0] != 'e')
		{
			if (keys.size () >= BENCODED_MAX_DICTIONARY_KEYS) return 0;
			auto [key, offset] = ExtractByteString (buf);
			if (!offset) return 0;
			if (!keys.insert (key).second) return 0; // duplicate dictionary key
			len += offset;
			buf = buf.substr (offset);
			offset = 0;
			if (handler) offset = handler (key, buf);
			if (!offset) offset = ParseBEncoded (buf, depth);
			// After a key, 'e' is a missing value, not the dictionary end.
			if (!offset || offset > buf.size ()) return 0;
			len += offset;
			buf = buf.substr (offset);
		}
		if (buf.empty () || buf[0] != 'e') return 0; // malformed dictionary without terminating 'e'
		len++; // 'e'
		return len;
	}

	std::pair<std::map<std::string_view, std::string_view>, size_t> ExtractDictionary (std::string_view buf)
	{
		std::map<std::string_view, std::string_view> ret;
		size_t len = 0;
		if (!buf.empty () && buf[0] == 'd')
		{
			len++;
			buf = buf.substr (1); // 'd'
			bool tooManyKeys = false;
			while (!buf.empty () && buf[0] != 'e')
			{
				if (ret.size () >= BENCODED_MAX_DICTIONARY_KEYS)
				{
					tooManyKeys = true;
					break;
				}
				auto [key, offset] = ExtractByteString (buf);
				if (!offset) return { { }, 0 };
				len += offset;
				buf = buf.substr (offset);
				offset = ParseBEncoded (buf, 1);
				// Do not reinterpret a missing value as the closing delimiter
				// or expose earlier fields from a malformed dictionary.
				if (!offset || offset > buf.size ()) return { { }, 0 };
				// Reject duplicate keys without returning partial fields.
				if (!ret.emplace (key, buf.substr (0, offset)).second) return { { }, 0 };
				len += offset;
				buf = buf.substr (offset);
			}
			if (buf.empty () || buf[0] != 'e' || tooManyKeys)
			{
				ret.clear ();
				len = 0;
			}
			else
				len++; // 'e'
		}
		return { ret, len };
	}

	size_t ParseList (std::string_view buf, std::function<size_t (std::string_view buf)> handler, size_t depth)
	{
		if (depth > BENCODED_MAX_DEPTH || buf.empty () || buf[0] != 'l') return 0;
		buf = buf.substr (1);
		size_t len = 1, numItems = 0;
		while (!buf.empty () && buf[0] != 'e')
		{
			if (++numItems > BENCODED_MAX_LIST_ITEMS) return 0;
			size_t l = 0;
			if (handler) l = handler (buf);
			if (!l) l = ParseBEncoded (buf, depth);
			if (!l || l > buf.size ()) return 0;
			len += l;
			buf = buf.substr (l);
		}
		if (buf.empty () || buf[0] != 'e') return 0; // malformed list without terminating 'e'
		len++; // 'e'
		return len;
	}

	static size_t ParseBEncoded (std::string_view buf, size_t depth)
	{
		if (buf.empty () || depth > BENCODED_MAX_DEPTH) return 0;
		size_t ret = 0;
		switch (buf[0])
		{
		case 'i': // integer
			return ExtractInteger (buf).second;
			break;
		case 'l': // list
			return ParseList (buf, nullptr, depth + 1);
			break;
		case 'd': // dictionary
			return ParseDictionary (buf, nullptr, depth + 1);
			break;
		default: // byte string
			return ExtractByteString (buf).second;
		}
		return ret;
	}

	std::pair<std::vector<std::string_view>, size_t> ParseStringList (std::string_view buf)
	{
		std::vector<std::string_view> strings;
		bool wrongType = false;
		size_t len = ParseList (buf,
			[&strings, &wrongType] (std::string_view str) -> size_t
			{
				auto [s, l] = ExtractByteString (str);
				if (l)
					strings.push_back (s);
				else
					wrongType = true;
				return l;
			});
		// ParseList treats a zero handler result as a request for generic
		// parsing. Reject that fallback here: metainfo path components and
		// DHT values are byte-string lists, and silently omitting another
		// type would change the meaning of untrusted input.
		if (!len || wrongType) return { { }, 0 };
		return { strings, len };
	}

	std::string CreateByteString (std::string_view str)
	{
		std::string ret (std::to_string (str.length ()));
		ret += ":";
		ret += str;
		return ret;
	}

	std::string CreateInteger (int64_t v)
	{
		std::string ret ("i");
		ret += std::to_string (v);
		ret += "e";
		return ret;
	}

	std::string CreateDictionary (const std::vector<std::pair<std::string_view, std::string_view>> & items)
	{
		std::map<std::string_view, std::string_view> ordered;
		for (const auto & [name, value] : items)
			if (!value.empty () && !ordered.emplace (name, value).second) return { };
		std::stringstream s;
		s << 'd';
		for (const auto & [name, value] : ordered)
		{
			s << CreateByteString (name);
			s << value;
		}
		s << 'e';
		return s.str ();
	}

	std::string CreateList (const std::vector<std::string> & items)
	{
		std::stringstream s;
		s << 'l';
		for (const auto & it : items) s << it;
		s << 'e';
		return s.str ();
	}

	// ------------------------------ Pure peer-extension decoders. No
	// logging, no network, no connection or torrent state: the handlers
	// below and the fuzz/regression tests call the same function, so a
	// decoder fix cannot drift from the wire path.
	// ------------------------------

	PEXDecodeResult DecodePEXAdded (std::string_view dictionary)
	{
		PEXDecodeResult result;
		std::unordered_set<i2p::data::IdentHash> unique;
		auto parsed = ParseDictionary (dictionary,
			[&result, &unique] (std::string_view key, std::string_view value) -> size_t
			{
				// The I2P profile of BEP11 carries exactly one "added" byte
				// string; "added.f" (flags) and "dropped" are not defined here
				// and their values are only structurally validated.
				if (key != "added") return 0;
				auto [idents, len] = ExtractByteString (value);
				if (!len)
				{
					result.malformed = true;
					return 0;
				}
				if (idents.size () % i2p::data::IdentHash::len)
				{
					// A truncated hash list would otherwise drop only the last
					// partial entry and silently accept a corrupt message.
					result.malformed = true;
					return len;
				}
				while (idents.size () >= i2p::data::IdentHash::len && result.peers.size () < MAX_PEX_RECEIVE_PEERS)
				{
					i2p::data::IdentHash peer (reinterpret_cast<const uint8_t *> (idents.data ()));
					idents.remove_prefix (i2p::data::IdentHash::len);
					if (peer.IsZero ()) continue;
					if (unique.insert (peer).second) result.peers.push_back (peer);
				}
				return len;
			});
		// Trailing bytes after the dictionary would be ignored by the parser
		// while the prefix was already applied, so require exact consumption.
		if (!parsed || parsed != dictionary.size ()) result.malformed = true;
		if (result.malformed) result.peers.clear ();
		return result;
	}

	DHTHintResult DecodeDHTHint (std::string_view dictionary)
	{
		DHTHintResult result;
		int64_t port = 0;
		int64_t rport = 0;
		bool hasRPort = false;
		auto parsed = ParseDictionary (dictionary,
			[&port, &rport, &hasRPort] (std::string_view key, std::string_view value) -> size_t
			{
				if (key != "port" && key != "rport") return 0;
				auto [number, len] = ExtractInteger (value);
				if (!len) return 0; // structurally validated, value unusable
				if (key == "port")
					port = number;
				else
				{
					// Record presence even for an out-of-range value: an
					// unrelated rport is tolerated, not a reason to drop a
					// otherwise valid hint.
					rport = number;
					hasRPort = true;
				}
				return len;
			});
		if (!parsed || parsed != dictionary.size ())
		{
			result.malformed = true;
			return result;
		}
		// 1..65534: 65535 and above leave no usable port+1 relationship.
		if (port < 1 || port > 65534) return result;
		result.port = static_cast<uint16_t> (port);
		if (hasRPort)
		{
			// Java uses "port" and ignores "rport"; compare in 64 bits so
			// port + 1 can never wrap at the boundary.
			result.rportMismatch = rport != port + 1;
		}
		return result;
	}

	std::optional<uint16_t> DecodeLegacyDHTPort (const uint8_t * buf, size_t len)
	{
		if (!buf || len != 2) return std::nullopt;
		const uint16_t port = static_cast<uint16_t> ((static_cast<uint16_t> (buf[0]) << 8) | buf[1]);
		// Java gotPort checks 0 < port < 65535 and port + 1 without wrapping.
		if (!port || port == 65535) return std::nullopt;
		return port;
	}

	//------------------------------------

	bool TorrentFile::Save (size_t offset, const uint8_t * buf, size_t len)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		// A peer-controlled offset/length may never index outside this file
		// or wrap the bounds check, even if the session layout is corrupted.
		if (offset > m_FileLength || len > m_FileLength - offset || (len && !buf))
		{
			LogPrint (eLogError, "Torrents: Refusing out-of-range write at ", offset, " length ", len, " to ",
				i2p::fs::LogPathLabel (m_FullFilePath.string ()));
			return false;
		}
		// BEP 47 padding has no payload artifact: never open or create a
		// path, document or isolated worker handle. The in-memory piece
		// digest still authenticates the complete piece.
		if (m_Padding) return true;
		OpenLocked (true);
		if (m_PayloadStorage ? !m_StorageHandle : m_File < 0) return false;
		if (!len) return true;
		if (m_PayloadStorage)
		{
			auto retire = i2p::modern::ScopeExit ([&] { CloseLocked (); });
			std::string error;
			for (size_t done = 0; done < len;)
			{
				auto chunk = std::min (len - done, TorrentPayloadStorage::MaxTransfer);
				if (!m_PayloadStorage->Write (m_StorageHandle, offset + done, { buf + done, chunk }, error))
				{
					LogPrint (eLogError, "Torrents: Payload storage write failed: ", error);
					return false;
				}
				done += chunk;
			}
			retire.dismiss ();
			return true;
		}
		if (!IsRegularFileDescriptor (m_File) || !WriteAt (m_File, offset, buf, len))
		{
			LogPrint (eLogError, "Torrents: Failed to write ", len, " bytes at ", offset, " to ",
				i2p::fs::LogPathLabel (m_FullFilePath.string ()));
			return false;
		}
		return true;
	}

	bool TorrentFile::Load (size_t offset, uint8_t * buf, size_t len)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (offset > m_FileLength || len > m_FileLength - offset || (len && !buf))
		{
			LogPrint (eLogError, "Torrents: Refusing out-of-range read at ", offset, " length ", len, " from ",
				i2p::fs::LogPathLabel (m_FullFilePath.string ()));
			return false;
		}
		// Padding reads synthesize zero bytes without touching storage.
		if (m_Padding)
		{
			if (len) std::fill_n (buf, len, uint8_t { 0 });
			return true;
		}
		OpenLocked (false);
		if (m_PayloadStorage ? !m_StorageHandle : m_File < 0) return false;
		if (!len) return true;
		// A short file or short read is a failure: never hand partially
		// initialised data to the piece hash check.
		if (m_PayloadStorage)
		{
			auto retire = i2p::modern::ScopeExit ([&] { CloseLocked (); });
			std::string error;
			for (size_t done = 0; done < len;)
			{
				auto chunk = std::min (len - done, TorrentPayloadStorage::MaxTransfer);
				if (!m_PayloadStorage->Read (m_StorageHandle, offset + done, { buf + done, chunk }, error))
				{
					LogPrint (eLogError, "Torrents: Payload storage read failed: ", error);
					return false;
				}
				done += chunk;
			}
			retire.dismiss ();
			return true;
		}
		if (!IsRegularFileDescriptor (m_File) || !ReadAt (m_File, offset, buf, len))
		{
			LogPrint (eLogError, "Torrents: Failed to read ", len, " bytes at ", offset, " from ",
				i2p::fs::LogPathLabel (m_FullFilePath.string ()));
			return false;
		}
		return true;
	}

	void TorrentFile::Complete ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		// A padding entry is layout-only and never becomes a payload file.
		if (m_Padding) return;
		m_IsPart = false;
		CloseLocked ();
	}

	void TorrentFile::Open (bool create)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		OpenLocked (create);
	}

	void TorrentFile::OpenLocked (bool create)
	{
		// BEP 47 padding has no filesystem, document or worker path.
		if (m_Padding) return;
		// A final-name file is opened read-only for seeding. A later
		// invalidation can force a re-download, which needs a writable
		// descriptor; close and reopen instead of writing through the
		// read-only handle (which would fail forever).
		if (m_File >= 0)
		{
			if (!create || m_FileWritable) return;
			CloseFile (m_File);
			m_File = -1;
			m_FileWritable = false;
		}
		auto filePath = m_FullFilePath;
		if (m_IsPart && (!m_PayloadStorage || !m_PayloadStorage->UsesFinalNames ())) filePath += ".part";
		if (m_PayloadStorage)
		{
			m_LastAccessTime = i2p::util::GetMonotonicSeconds ();
			if (m_StorageHandle && (!create || m_StorageWritable)) return;
			std::string error;
			if (m_StorageHandle)
			{
				m_StorageWritable = false;
				if (!ReleasePayloadLocked (std::exchange (m_StorageHandle, 0))) return;
			}
			auto relative = filePath.lexically_relative (m_StorageRootDir);
			if (m_StorageRootDir.empty () || !IsSafeRelativePath (relative)) return;
			try
			{
				m_StorageHandle = m_PayloadStorage->Open (relative, m_FileLength, create, error);
			}
			catch (...)
			{
				// The provider still owns this path on failure.
				return;
			}
			m_StorageWritable = create && m_StorageHandle;
			if (!m_StorageHandle) LogPrint (eLogError, "Torrents: Isolated file registration failed: ", error);
			return; // Never fall back to direct filesystem IO after worker failure.
		}

		// Prefer opening relative to the trusted root so every component
		// below it is traversed with O_NOFOLLOW. If a root was supplied,
		// never fall back to a plain path open on failure: that would
		// reintroduce the symlink traversal the anchored open just rejected.
		if (!m_RootDir.empty ())
		{
			auto relative = filePath.lexically_relative (m_RootDir);
			if (relative.empty () || !IsSafeRelativePath (relative))
			{
				LogPrint (eLogError, "Torrents: Refusing file path outside root ",
					i2p::fs::LogPathLabel (filePath.string ()));
				m_LastAccessTime = i2p::util::GetMonotonicSeconds ();
				return;
			}
			const auto access = m_IsPart ? (create ? FileAccess::eReadWriteCreate : FileAccess::eReadWrite)
										 : (create ? FileAccess::eReadWrite : FileAccess::eRead);
			m_File = OpenNoFollowAt (m_RootDir, relative, access);
			m_FileWritable = m_File >= 0 && access != FileAccess::eRead;
		}
		else
		{
			const auto access = m_IsPart ? (create ? FileAccess::eReadWriteCreate : FileAccess::eReadWrite)
										 : (create ? FileAccess::eReadWrite : FileAccess::eRead);
			m_File = OpenNoFollow (filePath, access);
			m_FileWritable = m_File >= 0 && access != FileAccess::eRead;
		}
		if (m_File >= 0 && !IsRegularFileDescriptor (m_File))
		{
			CloseFile (m_File);
			m_File = -1;
			m_FileWritable = false;
			errno = EINVAL;
		}
		if (m_File < 0)
			LogPrint (eLogError, "Torrents: Can't open file ", i2p::fs::LogPathLabel (filePath.string ()), " : ",
				std::generic_category ().message (errno));
		m_LastAccessTime = i2p::util::GetMonotonicSeconds ();
	}

	void TorrentFile::Close ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		CloseLocked ();
	}

	bool TorrentFile::ReleasePayloadLocked (uint64_t handle) noexcept
	try
	{
		std::string error;
		return m_PayloadStorage && m_PayloadStorage->Close (handle, error);
	}
	catch (...)
	{
		// An uncertain close must never be replayed by a destructor.
		return false;
	}

	void TorrentFile::CloseLocked () noexcept
	{
		m_StorageWritable = false;
		if (m_StorageHandle) (void)ReleasePayloadLocked (std::exchange (m_StorageHandle, 0));
		CloseFile (m_File);
		m_File = -1;
		m_FileWritable = false;
	}

	bool TorrentFile::IsOpen () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_File >= 0 || m_StorageHandle != 0;
	}

	namespace
	{
		bool ProbePayloadPath (const std::filesystem::path & fullPath, size_t fileLength,
			const std::shared_ptr<TorrentPayloadStorage> & storage, const std::filesystem::path & storageRoot)
		{
			auto relative = fullPath.lexically_relative (storageRoot);
			if (relative.empty () || !IsSafeRelativePath (relative)) return false;
			std::string error;
			try
			{
				const auto handle = storage->Open (relative, fileLength, false, error);
				if (!handle) return false;
				return storage->Close (handle, error);
			}
			catch (...)
			{
				return false;
			}
		}
	}

	bool TorrentFile::ProbePayload ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		// Synthetic padding always supplies its declared zero bytes.
		if (m_Padding) return true;
		if (!m_PayloadStorage || m_StorageRootDir.empty ()) return m_File >= 0;
		return ProbePayloadPath (m_FullFilePath, m_FileLength, m_PayloadStorage, m_StorageRootDir);
	}

	bool TorrentFile::ProbePayload (const std::filesystem::path & fullPath,
		const std::shared_ptr<TorrentPayloadStorage> & storage, const std::filesystem::path & storageRoot) const
	{
		if (m_Padding) return true;
		if (!storage || storageRoot.empty ()) return false;
		return ProbePayloadPath (fullPath, m_FileLength, storage, storageRoot);
	}

	bool TorrentFile::UpdateFullPath (const std::filesystem::path & rootDir)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!IsSafeRelativePath (m_FullFilePath))
		{
			m_FullFilePath.clear ();
			m_RootDir.clear ();
			return false;
		}
		m_RootDir = rootDir;
		m_FullFilePath = (rootDir / m_FullFilePath).lexically_normal ();
		return true;
	}

	std::shared_ptr<PieceScratch> PieceScratch::Open (
		const std::filesystem::path & root, std::shared_ptr<TorrentStorageWorker> worker, Dispatch dispatch)
	{
		auto slot = std::shared_ptr<PieceScratch> (new PieceScratch);
		slot->m_Dispatch = std::move (dispatch);
		slot->m_Worker = std::move (worker);
		if (slot->m_Worker)
		{
			std::string error;
			slot->m_Handle = slot->m_Worker->OpenScratch (error);
			if (!slot->m_Handle) return { };
			return slot;
		}
#if defined(__linux__) || defined(__OpenBSD__)
		static_assert (MAX_PIECE_LENGTH == i2p::privsep::TorrentScratchLimit);
		const auto fd = ::open (root.c_str (), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
		if (fd < 0) return { };
		slot->m_Fd = i2p::privsep::OpenTorrentScratch (fd);
		::close (fd);
		if (slot->m_Fd >= 0) return slot;
#else
		(void)root;
#endif
		return { };
	}

	PieceScratch::~PieceScratch ()
	{
		// Worker handles are tunnel-scoped. Worker shutdown
		// retires the slot without IPC from a destructor.
#if defined(__linux__) || defined(__OpenBSD__)
		if (m_Fd >= 0) ::close (m_Fd);
#endif
	}

	bool PieceScratch::ReleaseWorkerHandle ()
	{
		std::lock_guard lock (m_Mutex);
		if (!m_Worker || !m_Handle) return false;
		try
		{
			std::string error;
			const bool released = m_Worker->Release (m_Handle, error);
			m_Handle = 0;
			return released;
		}
		catch (...)
		{
			m_Handle = 0;
			return false;
		}
	}

	std::shared_ptr<PieceScratch::Claim> PieceScratch::Acquire ()
	{
		std::lock_guard lock (m_Mutex);
		if (!m_Active.expired ()) return { };
		auto claim = std::make_shared<Claim> ();
		m_Active = claim;
		return claim;
	}

	bool PieceScratch::Transfer (size_t offset, std::span<uint8_t> bytes, bool write)
	{
		if (offset > MAX_PIECE_LENGTH || bytes.size () > MAX_PIECE_LENGTH - offset || bytes.empty ()
			|| bytes.size () > REQUEST_BLOCK_SIZE)
			return false;
		if (m_Worker)
		{
			std::string error;
			return write ? m_Worker->Write (m_Handle, offset, bytes, error)
						 : m_Worker->Read (m_Handle, offset, bytes, error);
		}
#if defined(__linux__) || defined(__OpenBSD__)
		const auto position = static_cast<off_t> (offset);
		const auto result = write ? ::pwrite (m_Fd, bytes.data (), bytes.size (), position)
								  : ::pread (m_Fd, bytes.data (), bytes.size (), position);
		return result >= 0 && static_cast<size_t> (result) == bytes.size ();
#else
		return false;
#endif
	}

	bool PieceScratch::Queue (const std::shared_ptr<Claim> & claim, size_t offset, std::span<const uint8_t> block)
	try
	{
		struct Pending
		{
			PieceCredit<4 * 1024 * 1024> credit;
			std::vector<uint8_t> bytes;
		};
		auto pending = std::make_shared<Pending> ();
		if (!pending->credit.Reserve (block.size ())) return false;
		pending->bytes.assign (block.begin (), block.end ());
		return m_Dispatch (
			[weak = weak_from_this (), ticket = std::weak_ptr<Claim> (claim), pending, offset]
			{
				auto active = ticket.lock ();
				auto slot = weak.lock ();
				if (!active || !slot || active->failed) return;
				try
				{
					if (slot->Transfer (offset, pending->bytes, true))
						active->written += pending->bytes.size ();
					else
						active->failed = true;
				}
				catch (...)
				{
					active->failed = true;
				}
			});
	}
	catch (...)
	{
		return false;
	}

	void Piece::SetScratch (const std::shared_ptr<PieceScratch> & scratch)
	{
		std::lock_guard lock (m_Mutex);
		if (!scratch)
		{
			// A complete piece has no block map. If verification in a
			// new tree invalidates it, its next download must not reuse
			// the former private scratch capability.
			if (!m_Claim) m_Scratch.reset ();
			return;
		}
		if (m_Size > PieceScratch::Threshold && !m_RequestedBlocks && !m_Data && !m_Claim && m_Blocks)
			m_Scratch = scratch;
	}

	bool Piece::HasScratch () const
	{
		std::lock_guard lock (m_Mutex);
		return static_cast<bool> (m_Scratch);
	}

	bool Piece::NeedsDiskHash () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Claim && !m_Blocks;
	}

	Piece::Piece (size_t size, const uint8_t * hash)
		: m_Size (size)
		, m_Data (nullptr)
		, m_IsSending (false)
		, m_IsVerified (false)
		, m_IsVerificationPending (false)
		, m_LastActivityTimestamp (0)
		, m_NumPeers (0)
	{
		memcpy (m_Hash, hash, SHA_DIGEST_LENGTH);
		m_Blocks = std::make_unique<std::vector<BlockStatus>> (GetNumBlocks (size), BlockStatus::Missing);
	}

	Piece::Piece (Piece && other) noexcept
		: m_Size (other.m_Size)
		, m_Data (nullptr)
		, m_IsSending (false)
		, m_IsVerified (false)
		, m_IsVerificationPending (false)
		, m_LastActivityTimestamp (0)
		, m_NumPeers (0)
	{
		memcpy (m_Hash, other.m_Hash, SHA_DIGEST_LENGTH);
		std::lock_guard<std::mutex> l (other.m_Mutex);
		m_BlockEpoch = other.m_BlockEpoch;
		m_Scratch = std::move (other.m_Scratch);
		m_Claim = std::move (other.m_Claim);
		m_DownloadCredit = std::move (other.m_DownloadCredit);
		m_CacheCredit = std::move (other.m_CacheCredit);
		m_Data = std::move (other.m_Data);
		m_Blocks = std::move (other.m_Blocks);
		m_IsSending = other.m_IsSending;
		m_RequestedBlocks = std::exchange (other.m_RequestedBlocks, uint16_t { 0 });
		m_IsVerified = other.m_IsVerified;
		m_IsSaving = other.m_IsSaving;
		m_IsVerificationPending = other.m_IsVerificationPending;
		m_LastActivityTimestamp = other.m_LastActivityTimestamp;
		m_NumPeers = other.m_NumPeers;
		other.m_IsSending = false;
		other.m_IsVerified = false;
		other.m_IsSaving = false;
		other.m_IsVerificationPending = false;
		other.m_BlockEpoch = 0;
		other.m_LastActivityTimestamp = 0;
		other.m_NumPeers = 0;
	}

	Piece::~Piece ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		DeleteDataBufferLocked ();
	}

	bool Piece::IsComplete () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return !m_Blocks;
	}

	void Piece::Complete (bool pendingVerification)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		++m_BlockEpoch;
		DeleteDataBufferLocked ();
		m_Blocks.reset ();
		m_RequestedBlocks = 0;
		m_IsSaving = pendingVerification;
		// A new resume claim needs its own digest check. Earlier
		// uploads cannot verify or invalidate the replacement.
		m_IsVerified = false;
		// The bounded verification pass owns the pending flag; a caller that
		// marks the piece complete explicitly also ends that bookkeeping.
		// RequestLocalVerification()/MarkPendingVerification() re-arm it.
		m_IsVerificationPending = false;
	}

	bool Piece::VerifyHash ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (m_Blocks || !m_Data)
		{
			m_IsVerified = false;
			return false;
		}
		uint8_t digest[SHA_DIGEST_LENGTH] { };
		m_IsVerified = SHA1 (m_Data.get (), m_Size, digest) && !memcmp (m_Hash, digest, SHA_DIGEST_LENGTH);
		return m_IsVerified;
	}

	bool Piece::CompletePadding ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (!m_Blocks || m_IsSaving || m_IsVerificationPending) return false;
		std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> digest (EVP_MD_CTX_new (), EVP_MD_CTX_free);
		if (!digest || EVP_DigestInit_ex (digest.get (), EVP_sha1 (), nullptr) != 1) return false;
		std::array<uint8_t, REQUEST_BLOCK_SIZE> zeros { };
		for (size_t hashed = 0; hashed < m_Size;)
		{
			const auto chunk = std::min (zeros.size (), m_Size - hashed);
			if (EVP_DigestUpdate (digest.get (), zeros.data (), chunk) != 1) return false;
			hashed += chunk;
		}
		uint8_t hash[SHA_DIGEST_LENGTH] { };
		unsigned int length = 0;
		if (EVP_DigestFinal_ex (digest.get (), hash, &length) != 1 || length != sizeof (hash)) return false;
		if (memcmp (hash, m_Hash, sizeof (hash))) return false;
		++m_BlockEpoch;
		DeleteDataBufferLocked ();
		m_Blocks.reset ();
		m_RequestedBlocks = 0;
		m_IsSaving = false;
		m_IsVerificationPending = false;
		m_IsVerified = true;
		return true;
	}

	bool Piece::IsVerified () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_IsVerified && !m_IsSaving && !m_IsVerificationPending;
	}

	bool Piece::IncludeInBitfield (BitfieldUse use) const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		const bool pending = m_IsSaving || m_IsVerificationPending || m_Claim;
		if (use == BitfieldUse::Resume) return !m_Blocks && !pending;
		return IsPieceProgressComplete (!m_Blocks, m_IsVerified, pending);
	}

	void Piece::MarkPendingVerification ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		++m_BlockEpoch;
		m_Blocks.reset ();
		m_RequestedBlocks = 0;
		m_IsSaving = false;
		m_IsVerified = false;
		m_IsVerificationPending = true;
		// The disk pass never refreshes this cache. Drop any
		// previous bytes before they could be served as verified.
		DeleteDataBufferLocked ();
	}

	bool Piece::IsVerificationPending () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_IsVerificationPending;
	}

	bool Piece::CoversPayload (std::span<const PieceFileFragment> fragments) const
	{
		size_t covered = 0;
		for (const auto & fragment : fragments)
		{
			if (!fragment.file || !fragment.fragmentSize || fragment.fragmentOffset != covered
				|| fragment.fragmentSize > m_Size - covered || fragment.fileOffset > fragment.file->GetFileLength ()
				|| fragment.fragmentSize > fragment.file->GetFileLength () - fragment.fileOffset)
				return false;
			covered += fragment.fragmentSize;
		}
		return covered && covered == m_Size;
	}

	bool Piece::VerifyPendingPayload (std::span<const PieceFileFragment> fragments, uint64_t epoch,
		const std::atomic<bool> & stopping, bool * mismatch)
	try
	{
		if (mismatch) *mismatch = false;
		auto current = [&]
		{
			// Caller holds m_Mutex. Storage and hashing run unlocked.
			return m_IsVerificationPending && !m_Blocks && !m_IsSaving && epoch == m_BlockEpoch
				&& !stopping.load (std::memory_order_acquire);
		};
		{
			std::lock_guard lock (m_Mutex);
			if (!current () || !m_Size) return false;
		}
		if (!CoversPayload (fragments)) return false;

		std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> digest (EVP_MD_CTX_new (), EVP_MD_CTX_free);
		if (!digest || EVP_DigestInit_ex (digest.get (), EVP_sha1 (), nullptr) != 1) return false;
		std::array<uint8_t, REQUEST_BLOCK_SIZE> buffer;
		for (const auto & fragment : fragments)
		{
			const bool padding = fragment.file->IsPadding ();
			for (size_t read = 0; read < fragment.fragmentSize;)
			{
				const size_t chunk = std::min (buffer.size (), fragment.fragmentSize - read);
				if (stopping.load (std::memory_order_acquire) || GetBlockEpoch () != epoch) return false;
				if (padding)
					std::fill_n (buffer.data (), chunk, uint8_t { 0 });
				else if (!fragment.file->Load (fragment.fileOffset + read, buffer.data (), chunk))
					return false;
				if (EVP_DigestUpdate (digest.get (), buffer.data (), chunk) != 1) return false;
				read += chunk;
			}
		}
		std::array<uint8_t, SHA_DIGEST_LENGTH> hash { };
		unsigned int length = 0;
		if (EVP_DigestFinal_ex (digest.get (), hash.data (), &length) != 1 || length != hash.size ()) return false;
		std::lock_guard lock (m_Mutex);
		if (!current ()) return false;
		m_IsVerified = !memcmp (hash.data (), m_Hash, hash.size ());
		if (mismatch) *mismatch = !m_IsVerified;
		return m_IsVerified;
	}
	catch (...)
	{
		// Treat a provider exception like any other failed read.
		return false;
	}

	bool Piece::FinishLocalVerification (std::optional<uint64_t> epoch, bool requireDigest)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (epoch && *epoch != m_BlockEpoch) return false;
		if (requireDigest && (!m_IsVerificationPending || !m_IsVerified)) return false;
		m_IsVerificationPending = false;
		return true;
	}

	void Piece::SetIsSaving (bool saving)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		m_IsSaving = saving;
	}

	bool Piece::IsSaving () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		// A piece that awaits local hashing must not be published, served or
		// counted as verified, exactly like a write that is still in flight.
		return m_IsSaving || m_IsVerificationPending;
	}

	bool Piece::IsAvailableLocked (int block) const
	{
		if (!m_Blocks) return true;
		if (block < 0 || block >= (int)m_Blocks->size ()) return false;
		return (*m_Blocks)[block] == BlockStatus::Available;
	}

	void Piece::SetIsSending (bool isSending)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		m_IsSending = isSending;
		if (isSending) m_LastActivityTimestamp = i2p::util::GetMonotonicSeconds ();
	}

	bool Piece::IsSending () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_IsSending;
	}

	uint64_t Piece::GetLastActivityTimestamp () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_LastActivityTimestamp;
	}

	bool Piece::IsRequested () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_RequestedBlocks != 0;
	}

	size_t Piece::GetNumPeers () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_NumPeers;
	}

	void Piece::SetNumPeers (size_t numPeers)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		m_NumPeers = numPeers;
	}

	size_t Piece::GetNumBlocks (size_t len) const
	{
		auto d = lldiv (len, REQUEST_BLOCK_SIZE);
		// A torrent block count is bounded well below INT_MAX by the metadata
		// and piece-size checks; make the narrowing explicit.
		int numBlocks = static_cast<int> (d.quot);
		if (d.rem > 0) numBlocks++;
		return numBlocks;
	}

	bool Piece::BlockReceived (const uint8_t * block, size_t len, size_t offset)
	{
		bool shared = false;
		return BlockReceived (block, len, offset, std::nullopt, shared);
	}

	bool Piece::BlockReceived (
		const uint8_t * block, size_t len, size_t offset, std::optional<uint64_t> expectedEpoch, bool & shared)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		shared = false;
		if (expectedEpoch && *expectedEpoch != m_BlockEpoch) return false;
		// Check the subtraction form so a hostile offset cannot wrap the
		// addition and pass a bounds check on 32-bit size_t.
		if (!len || !block || !m_Blocks || offset > m_Size || len > m_Size - offset) return false;
		// A requested block is exactly one aligned 16 KiB range (or the final
		// partial range). Rejecting shorter/misaligned peer payloads prevents
		// marking a whole block Available after one byte and later serving
		// uninitialised bytes from the rest of the block.
		if (offset % REQUEST_BLOCK_SIZE != 0) return false;
		const size_t expectedLen = std::min (REQUEST_BLOCK_SIZE, m_Size - offset);
		if (len != expectedLen)
		{
			LogPrint (eLogWarning, "Torrents: Partial/misaligned block (", offset, ",", len, ")");
			return false;
		}
		size_t blockIndex = offset / REQUEST_BLOCK_SIZE;
		if (blockIndex >= m_Blocks->size ()) return false;
		if ((*m_Blocks)[blockIndex] >= BlockStatus::Requested)
		{
			shared = (*m_Blocks)[blockIndex] > BlockStatus::Requested;
			if (!m_DownloadCredit.Reserve (m_Size)) return false;
			if (m_Claim)
			{
				if (!m_Scratch->Queue (m_Claim, offset, { block, len })) return false;
			}
			else
			{
				if (!m_Data) NewDataBufferLocked ();
				memcpy (m_Data.get () + offset, block, len);
			}
			m_IsVerified = false; // the bytes changed since any earlier hash check
			m_LastActivityTimestamp = i2p::util::GetMonotonicSeconds ();
			(*m_Blocks)[blockIndex] = BlockStatus::Available;
			// A receipt consumes all holders of this block. A partial
			// piece with no other requests can now rejoin the first pass.
			--m_RequestedBlocks;
			if (std::find_if (m_Blocks->begin (), m_Blocks->end (),
					[] (BlockStatus status) { return status != BlockStatus::Available; })
				== m_Blocks->end ())
			{
				// all blocks are available
				LogPrint (eLogDebug, "Torrents: piece complete");
				m_Blocks.reset ();
			}
			return true;
		}
		if ((*m_Blocks)[blockIndex] == BlockStatus::Available)
			LogPrint (eLogWarning, "Torrents: Duplicated piece block ", blockIndex);
		else
			LogPrint (eLogWarning, "Torrents: Late or unsolicited piece block ", blockIndex);
		return false;
	}

	bool Piece::WriteVerifiedPayload (std::span<const PieceFileFragment> fragments, uint64_t epoch, bool * hashMismatch)
	try
	{
		if (hashMismatch) *hashMismatch = false;
		DownloadPieceCredit credit;
		std::unique_ptr<uint8_t[]> bytes;
		std::shared_ptr<PieceScratch::Claim> claim;
		std::shared_ptr<PieceScratch> scratch;
		{
			std::lock_guard lock (m_Mutex);
			if (m_Blocks || !m_IsSaving || m_IsVerificationPending || epoch != m_BlockEpoch) return false;
			if (!m_Claim && (!m_IsVerified || !m_Data)) return false;
			credit = std::move (m_DownloadCredit);
			bytes = std::move (m_Data);
			claim = std::move (m_Claim);
			scratch = m_Scratch;
		}
		if (claim)
		{
			if (claim->failed || claim->written != m_Size || !CoversPayload (fragments)) return false;
			// Authenticate before touching any payload, then
			// hash the bytes actually copied before publication.
			std::array<uint8_t, REQUEST_BLOCK_SIZE> buffer;
			for (bool copy : { false, true })
			{
				std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> digest (EVP_MD_CTX_new (), EVP_MD_CTX_free);
				if (!digest || EVP_DigestInit_ex (digest.get (), EVP_sha1 (), nullptr) != 1) return false;
				for (const auto & fragment : fragments)
				{
					const bool padding = fragment.file->IsPadding ();
					for (size_t read = 0; read < fragment.fragmentSize;)
					{
						const auto count = std::min (buffer.size (), fragment.fragmentSize - read);
						if (GetBlockEpoch () != epoch) return false;
						if (padding)
							std::fill_n (buffer.data (), count, uint8_t { 0 });
						else if (!scratch->Transfer (
									 fragment.fragmentOffset + read, std::span<uint8_t> (buffer).first (count), false))
							return false;
						if (EVP_DigestUpdate (digest.get (), buffer.data (), count) != 1) return false;
						if (copy && !padding
							&& !fragment.file->Save (fragment.fileOffset + read, buffer.data (), count))
							return false;
						read += count;
					}
				}
				std::array<uint8_t, SHA_DIGEST_LENGTH> hash;
				unsigned int length = 0;
				if (EVP_DigestFinal_ex (digest.get (), hash.data (), &length) != 1 || length != hash.size ())
					return false;
				if (memcmp (hash.data (), m_Hash, hash.size ()))
				{
					if (hashMismatch) *hashMismatch = !copy;
					return false;
				}
			}
			std::lock_guard lock (m_Mutex);
			if (epoch != m_BlockEpoch || !m_IsSaving || m_Blocks || m_IsVerificationPending) return false;
			m_IsVerified = true;
			m_IsSaving = false;
			return true;
		}
		// Hold only the buffer across provider calls. No copy of
		// a potentially large piece and no lock blocking status.
		if (!CoversPayload (fragments)) return false;
		for (const auto & fragment : fragments)
		{
			if (GetBlockEpoch () != epoch) return false;
			if (fragment.file->IsPadding ())
			{
				// Padding bytes are synthetic zeros; never touch a path and
				// never accept nonzero bytes as pads.
				const auto * begin = bytes.get () + fragment.fragmentOffset;
				if (!std::all_of (begin, begin + fragment.fragmentSize, [] (uint8_t value) { return value == 0; }))
				{
					if (hashMismatch) *hashMismatch = true;
					return false;
				}
				continue;
			}
			if (!fragment.file->Save (
					fragment.fileOffset, bytes.get () + fragment.fragmentOffset, fragment.fragmentSize))
				return false;
		}
		std::lock_guard lock (m_Mutex);
		if (epoch != m_BlockEpoch || !m_IsSaving || !m_IsVerified || m_Blocks || m_IsVerificationPending) return false;
		if (m_CacheCredit.Reserve (m_Size)) m_Data = std::move (bytes);
		m_IsSaving = false;
		return true;
	}
	catch (...)
	{
		// The owner treats an exception like a partial write.
		return false;
	}

	bool Piece::HasData () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return static_cast<bool> (m_Data);
	}

	bool Piece::CopyBlock (size_t offset, size_t len, std::vector<uint8_t> & out, std::optional<uint64_t> epoch) const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (epoch && *epoch != m_BlockEpoch) return false;
		// Unverified data may come from a resume bitfield or a previous
		// partial load; never serve it to a peer. The caller falls back to
		// the disk load path, which hashes the whole piece first.
		if (!m_IsVerified || m_IsSaving || m_IsVerificationPending) return false;
		if (!len || !m_Data || offset > m_Size || len > m_Size - offset) return false;
		if (!IsAvailableLocked ((int)(offset / REQUEST_BLOCK_SIZE))
			|| !IsAvailableLocked ((int)((offset + len - 1) / REQUEST_BLOCK_SIZE)))
			return false;
		out.assign (m_Data.get () + offset, m_Data.get () + offset + len);
		return true;
	}

	bool Piece::ReadVerifiedBlock (std::span<const PieceFileFragment> fragments, size_t offset, size_t len,
		uint64_t epoch, const std::atomic<bool> & cancelled, std::vector<uint8_t> & out)
	try
	{
		out.clear ();
		std::array<uint8_t, SHA_DIGEST_LENGTH> expected;
		{
			std::lock_guard lock (m_Mutex);
			if (cancelled.load (std::memory_order_acquire) || epoch != m_BlockEpoch || !len || len > REQUEST_BLOCK_SIZE
				|| offset > m_Size || len > m_Size - offset || m_IsSaving || m_IsVerificationPending || m_Blocks)
				return false;
			std::copy_n (m_Hash, expected.size (), expected.begin ());
		}
		if (!CoversPayload (fragments)) return false;
		if (CopyBlock (offset, len, out, epoch)) return true;
		auto scratch = std::make_unique<uint8_t[]> (m_Size);
		for (const auto & fragment : fragments)
		{
			if (fragment.file->IsPadding ())
			{
				if (cancelled.load (std::memory_order_acquire) || GetBlockEpoch () != epoch) return false;
				std::fill_n (scratch.get () + fragment.fragmentOffset, fragment.fragmentSize, uint8_t { 0 });
				continue;
			}
			if (cancelled.load (std::memory_order_acquire) || GetBlockEpoch () != epoch
				|| !fragment.file->Load (
					fragment.fileOffset, scratch.get () + fragment.fragmentOffset, fragment.fragmentSize))
				return false;
		}
		std::array<uint8_t, SHA_DIGEST_LENGTH> digest { };
		if (!SHA1 (scratch.get (), m_Size, digest.data ()) || digest != expected) return false;
		{
			std::lock_guard lock (m_Mutex);
			if (cancelled.load (std::memory_order_acquire) || epoch != m_BlockEpoch || m_IsSaving
				|| m_IsVerificationPending || m_Blocks)
				return false;
			out.assign (scratch.get () + offset, scratch.get () + offset + len);
			// Warm the existing verified cache only after the complete read
			// and hash succeed, avoiding one full-piece read per wire block.
			if (m_CacheCredit.Reserve (m_Size)) m_Data = std::move (scratch);
			m_IsVerified = true;
			m_LastActivityTimestamp = i2p::util::GetMonotonicSeconds ();
		}
		return true;
	}
	catch (...)
	{
		// Storage/allocation failure never publishes partial cache bytes.
		out.clear ();
		return false;
	}

	void Piece::NewDataBufferLocked ()
	{
		// Each byte is written before the piece can be hashed.
		m_Data = std::make_unique_for_overwrite<uint8_t[]> (m_Size);
	}

	void Piece::DeleteDataBufferLocked ()
	{
		m_Data.reset ();
		m_Claim.reset ();
		m_DownloadCredit.Release ();
		m_CacheCredit.Release ();
	}

	std::optional<uint64_t> Piece::GetUploadEpoch (size_t offset, size_t length) const
	{
		std::lock_guard lock (m_Mutex);
		if (m_Blocks || m_IsSaving || m_IsVerificationPending || !length || length > REQUEST_BLOCK_SIZE
			|| offset > m_Size || length > m_Size - offset)
			return std::nullopt;
		return m_BlockEpoch;
	}

	bool Piece::HasBlock (size_t offset) const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (offset >= m_Size || m_IsSaving || m_IsVerificationPending) return false;
		return IsAvailableLocked (static_cast<int> (offset / REQUEST_BLOCK_SIZE));
	}

	std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequest ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return AcquireBlockRequestLocked ();
	}

	std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequest (uint64_t epoch)
	{
		std::lock_guard lock (m_Mutex);
		if (epoch != m_BlockEpoch) return { };
		return AcquireBlockRequestLocked ();
	}

	std::optional<Piece::BlockRequestLease> Piece::AcquireBlockRequestLocked ()
	{
		if (m_Blocks)
		{
			size_t ind = 0;
			for (auto & it : *m_Blocks)
			{
				if (it == BlockStatus::Missing)
				{
					if (m_Scratch && !m_Claim)
					{
						auto claim = m_Scratch->Acquire ();
						if (!claim || !m_DownloadCredit.Reserve (m_Size)) return { };
						m_Claim = std::move (claim);
					}
					if (!m_DownloadCredit.Reserve (m_Size)) return { };
					it = BlockStatus::Requested;
					auto offset = ind * REQUEST_BLOCK_SIZE;
					m_LastActivityTimestamp = i2p::util::GetMonotonicSeconds ();
					++m_RequestedBlocks;
					return BlockRequestLease { offset,
						(offset + REQUEST_BLOCK_SIZE <= m_Size) ? REQUEST_BLOCK_SIZE : m_Size - offset, m_BlockEpoch };
				}
				ind++;
			}
		}
		return { };
	}

	bool Piece::HasMissingBlock () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Blocks && std::find (m_Blocks->begin (), m_Blocks->end (), BlockStatus::Missing) != m_Blocks->end ();
	}

	std::optional<Piece::RequestRank> Piece::GetRequestRank (bool skipRequested) const
	{
		std::lock_guard lock (m_Mutex);
		if (!m_Blocks || (skipRequested && m_RequestedBlocks)
			|| std::ranges::find (*m_Blocks, BlockStatus::Missing) == m_Blocks->end ())
			return { };
		// Avoid scanning untouched pieces. A scratch claim can precede
		// the first receipt, so the block map decides the tie.
		const bool partial = (m_Data || m_Claim)
			&& std::ranges::find (*m_Blocks, BlockStatus::Available) != m_Blocks->end ();
		return RequestRank { m_NumPeers, m_BlockEpoch, partial };
	}

	bool Piece::ShareBlockRequest (size_t offset, size_t length, uint64_t epoch)
	{
		std::lock_guard lock (m_Mutex);
		if (epoch != m_BlockEpoch || !m_Blocks || offset >= m_Size || offset % REQUEST_BLOCK_SIZE
			|| length != std::min (REQUEST_BLOCK_SIZE, m_Size - offset))
			return false;
		const size_t index = offset / REQUEST_BLOCK_SIZE;
		if (index >= m_Blocks->size ()) return false;
		auto & status = (*m_Blocks)[index];
		if (status < BlockStatus::Requested || status == BlockStatus::RequestedFourTimes) return false;
		status = static_cast<BlockStatus> (static_cast<uint8_t> (status) + 1);
		return true;
	}

	std::pair<size_t, size_t> Piece::GetNextBlockToRequest ()
	{
		const auto lease = AcquireBlockRequest ();
		return lease ? std::pair { lease->offset, lease->length } : std::pair<size_t, size_t> { 0, 0 };
	}

	void Piece::ClearAllRequests ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (!m_Blocks) return;
		++m_BlockEpoch;
		m_RequestedBlocks = 0;
		std::fill (m_Blocks->begin (), m_Blocks->end (), BlockStatus::Missing);
		DeleteDataBufferLocked ();
	}

	void Piece::ReleaseBlock (size_t offset, uint64_t epoch)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (epoch != m_BlockEpoch || !m_Blocks || offset >= m_Size) return;
		const size_t block = offset / REQUEST_BLOCK_SIZE;
		if (block >= m_Blocks->size () || offset % REQUEST_BLOCK_SIZE) return;
		auto & status = (*m_Blocks)[block];
		if (status < BlockStatus::Requested) return;
		if (status > BlockStatus::Requested)
		{
			status = static_cast<BlockStatus> (static_cast<uint8_t> (status) - 1);
			return;
		}
		(*m_Blocks)[block] = BlockStatus::Missing;
		--m_RequestedBlocks;
		if (!m_RequestedBlocks && !m_Data
			&& (!m_Claim
				|| std::find (m_Blocks->begin (), m_Blocks->end (), BlockStatus::Available) == m_Blocks->end ()))
			DeleteDataBufferLocked ();
	}

	uint64_t Piece::GetBlockEpoch () const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		return m_BlockEpoch;
	}

	void Piece::MarkCorruptLocked ()
	{
		++m_BlockEpoch;
		m_Blocks = std::make_unique<std::vector<BlockStatus>> (GetNumBlocks (m_Size), BlockStatus::Missing);
		DeleteDataBufferLocked ();
		m_RequestedBlocks = 0;
		m_IsVerified = false;
		m_IsSaving = false;
		m_IsVerificationPending = false;
	}

	bool Piece::MarkCorrupt (std::optional<uint64_t> epoch)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (epoch && *epoch != m_BlockEpoch) return false;
		MarkCorruptLocked ();
		return true;
	}

	void Piece::ReleaseDataLocked ()
	{
		if (m_Blocks || !m_Data || m_IsSaving || m_IsVerificationPending) return;
		DeleteDataBufferLocked ();
		// Verification is a property of the bytes that were written to disk,
		// not of the in-memory cache. Keep the flag so a piece evicted while
		// seeding still counts as verified for completion; a later reload
		// re-hashes the file before it is served again.
		LogPrint (eLogDebug, "Torrents: piece's data deleted");
	}

	void Piece::ReleaseData ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		ReleaseDataLocked ();
	}

	void Piece::Reset ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		if (m_Blocks)
		{
			++m_BlockEpoch;
			m_RequestedBlocks = 0;
			std::fill (m_Blocks->begin (), m_Blocks->end (), BlockStatus::Missing);
			DeleteDataBufferLocked ();
		}
		else
		{
			// A complete piece whose data is being reset must become
			// downloadable again. Deleting only the buffer would leave the
			// piece marked complete and later promote unverified data.
			MarkCorruptLocked ();
		}
	}

	void MetadataDownload::ClearAssembly ()
	{
		std::vector<uint8_t> { }.swap (m_Data);
		std::vector<Block> { }.swap (m_Blocks);
		m_Received = 0;
		m_LastProgress = 0;
		m_Verified = false;
		m_AlternateSize = 0;
	}

	void MetadataDownload::Reset ()
	{
		ClearAssembly ();
		m_RetryAt = 0;
		m_FailureDelay = 30;
		m_PreferredSize = 0;
		m_PreferredUntil = 0;
	}

	void MetadataDownload::Expire (uint64_t now)
	{
		for (auto & block : m_Blocks)
			if (block.owner && now >= block.deadline) block.owner = 0;
	}

	std::optional<size_t> MetadataDownload::Request (Owner owner, size_t totalSize, uint64_t now)
	{
		if (!owner || !totalSize || totalSize > MAX_PEER_METADATA_SIZE || now < m_RetryAt || m_Verified)
			return std::nullopt;
		Expire (now);
		if (!m_Data.empty () && totalSize != m_Data.size () && !m_AlternateSize) m_AlternateSize = totalSize;
		if (!m_Data.empty () && m_AlternateSize && now >= m_LastProgress && now - m_LastProgress >= REQUEST_TIMEOUT)
		{
			// Remember one competing size before discarding stalled work.
			// Otherwise the first peer visited on each timer tick could renew
			// its lease forever and starve every differently sized offer.
			m_PreferredSize = m_AlternateSize;
			m_PreferredUntil = now > std::numeric_limits<uint64_t>::max () - REQUEST_TIMEOUT
				? std::numeric_limits<uint64_t>::max ()
				: now + REQUEST_TIMEOUT;
			ClearAssembly ();
		}
		if (m_PreferredSize && now < m_PreferredUntil && totalSize != m_PreferredSize) return std::nullopt;
		if (!m_Data.empty () && totalSize != m_Data.size ())
		{
			// A size disagreement cannot replace an active transfer. Once every
			// lease expired and progress stalled, another size may be tried.
			if (now < m_LastProgress || now - m_LastProgress < REQUEST_TIMEOUT
				|| std::any_of (m_Blocks.begin (), m_Blocks.end (), [] (const Block & block) { return block.owner; }))
				return std::nullopt;
			ClearAssembly ();
		}
		if (m_Data.empty ())
		{
			std::vector<uint8_t> data (totalSize);
			std::vector<Block> blocks ((totalSize + REQUEST_BLOCK_SIZE - 1) / REQUEST_BLOCK_SIZE);
			m_Data.swap (data);
			m_Blocks.swap (blocks);
			m_LastProgress = now;
			m_PreferredSize = 0;
			m_PreferredUntil = 0;
		}
		if (std::any_of (
				m_Blocks.begin (), m_Blocks.end (), [owner] (const Block & block) { return block.owner == owner; }))
			return std::nullopt;
		for (size_t piece = 0; piece < m_Blocks.size (); ++piece)
		{
			auto & block = m_Blocks[piece];
			if (block.received || block.owner) continue;
			block.owner = owner;
			block.deadline = now > std::numeric_limits<uint64_t>::max () - REQUEST_TIMEOUT
				? std::numeric_limits<uint64_t>::max ()
				: now + REQUEST_TIMEOUT;
			return piece;
		}
		return std::nullopt;
	}

	MetadataDownload::Result MetadataDownload::Receive (Owner owner, size_t piece, size_t totalSize,
		std::span<const uint8_t> data, const std::array<uint8_t, SHA_DIGEST_LENGTH> & infoHash, uint64_t now)
	{
		Expire (now);
		if (!owner || m_Verified || totalSize > MAX_PEER_METADATA_SIZE || totalSize != m_Data.size ()
			|| piece >= m_Blocks.size ())
			return Result::Rejected;
		auto & block = m_Blocks[piece];
		if (block.received || block.owner != owner) return Result::Rejected;
		const auto offset = piece * REQUEST_BLOCK_SIZE;
		if (data.size () != std::min (REQUEST_BLOCK_SIZE, totalSize - offset)) return Result::Rejected;
		std::copy (data.begin (), data.end (), m_Data.begin () + offset);
		block.received = true;
		block.owner = 0;
		m_Received += data.size ();
		m_LastProgress = now;
		if (m_Received != totalSize) return Result::Accepted;
		std::array<uint8_t, SHA_DIGEST_LENGTH> digest { };
		if (!SHA1 (m_Data.data (), m_Data.size (), digest.data ()) || digest != infoHash)
		{
			ClearAssembly ();
			m_RetryAt = now > std::numeric_limits<uint64_t>::max () - m_FailureDelay
				? std::numeric_limits<uint64_t>::max ()
				: now + m_FailureDelay;
			m_FailureDelay = std::min<uint64_t> (m_FailureDelay * 2, 300);
			return Result::HashMismatch;
		}
		m_Verified = true;
		return Result::Complete;
	}

	bool MetadataDownload::Reject (Owner owner, size_t piece, uint64_t now)
	{
		Expire (now);
		if (!owner || piece >= m_Blocks.size () || m_Blocks[piece].owner != owner) return false;
		m_Blocks[piece].owner = 0;
		return true;
	}

	void MetadataDownload::Release (Owner owner)
	{
		for (auto & block : m_Blocks)
			if (block.owner == owner) block.owner = 0;
	}

	std::vector<uint8_t> MetadataDownload::TakeVerified ()
	{
		if (!m_Verified) return { };
		auto result = std::move (m_Data);
		Reset ();
		return result;
	}

	MetadataDownload::Owner Torrent::AllocateMetadataOwner ()
	{
		if (m_NextMetadataOwner == std::numeric_limits<MetadataDownload::Owner>::max ()) return 0;
		return ++m_NextMetadataOwner;
	}

	Torrent::Torrent (Purpose purpose)
		: m_AnnounceTrackerID (-1)
		, m_Length (0)
		, m_PieceLength (0)
		, m_IsComplete (false)
		, m_IsStopped (false)
		, m_IsSingleFile (true)
		, m_Uploaded (0)
		, m_Downloaded (0)
		, m_NextUpdateStatusTime (0)
		, m_NextReconnectTime (0)
		, m_NextDHTUpdateTime (0)
		, m_LastDHTAnnounceTime (0)
		, m_Error (eTorrentErrorNoError)
	{
		m_PreviewOnly = purpose == Purpose::PreviewOnly;
		if (!m_PreviewOnly) InitPeerID ();
	}

	void Torrent::InitPeerID (int (*source) (unsigned char *, int))
	{
		// A per-torrent random peer id: the tunnel-wide destination identity
		// must not be used as a peer id, and two torrents must not share one.
		static constexpr char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
		constexpr size_t prefixLength = 6; // "-I2PD-"
		constexpr size_t randomLength = 14;
		static_assert (prefixLength + randomLength == std::tuple_size_v<PeerID>, "peer id must stay 20 bytes");
		uint8_t random[randomLength] { };
		m_HasPeerID = false;
		m_PeerID.fill (0);
		if (!source) source = RAND_bytes;
		if (source (random, static_cast<int> (sizeof (random))) != 1)
		{
			// A repeated seed or a clock fallback links independent torrents.
			// Leave this object permanently unavailable instead of publishing
			// an empty or predictable replacement identity.
			m_Error = eTorrentErrorRandomSource;
			m_IsStopped = true;
			return;
		}
		memcpy (m_PeerID.data (), "-I2PD-", prefixLength);
		for (size_t i = 0; i < sizeof (random); ++i)
			m_PeerID[prefixLength + i] = alphabet[random[i] % (sizeof (alphabet) - 1)];
		m_HasPeerID = true;
	}

	std::optional<Torrent::Preview> Torrent::PreviewMetainfo (std::string_view buf, size_t maxFilesPerTorrent)
	{
		if (!IsValidNumTorrentFiles (maxFilesPerTorrent) || buf.empty () || buf.size () > MAX_TORRENT_METADATA_SIZE)
			return { };
		Torrent parsed (buf, Purpose::PreviewOnly, maxFilesPerTorrent);
		if (parsed.m_Error || parsed.m_Name.empty () || !parsed.m_PieceLength || !parsed.m_Length) return { };
		return Preview { parsed.m_Length, parsed.m_IsPrivate };
	}

	Torrent::Torrent (std::string_view buf, size_t maxFilesPerTorrent)
		: Torrent (buf, Purpose::Transfer, maxFilesPerTorrent)
	{
	}

	Torrent::Torrent (std::string_view buf, Purpose purpose, size_t maxFilesPerTorrent)
		: Torrent (purpose)
	{
		// One ceiling covers peer metadata, control/startup import, RPC and
		// delegated persistence. Reject before parsing or session admission.
		if (!IsValidNumTorrentFiles (maxFilesPerTorrent) || buf.empty () || buf.size () > MAX_TORRENT_METADATA_SIZE)
		{
			m_InfoHash.fill (0);
			m_Error = eTorrentErrorMalformedMetaInfo;
			m_IsStopped = true;
			return;
		}
		m_MaxFilesPerTorrent = maxFilesPerTorrent;
		const bool previousPrivate = m_IsPrivate;
		auto len = ParseDictionary (buf,
			[this] (std::string_view key, std::string_view buf) -> size_t
			{
				if (key == "announce")
				{
					auto [announce, l] = ExtractByteString (buf);
					if (!l || announce.size () > MAX_TRACKER_ANNOUNCE_LENGTH)
						m_Error = eTorrentErrorMalformedMetaInfo;
					else
						m_Announce = announce;
					return l;
				}
				else if (key == "announce-list")
				{
					m_HasExplicitTrackers = true;
					size_t count = 0, tierCount = 0;
					auto outerLen = ParseList (buf,
						[this, &count, &tierCount] (std::string_view tier)
						{
							if (++tierCount > MAX_NUM_TRACKERS) m_Error = eTorrentErrorMalformedMetaInfo;
							std::vector<std::string> urls;
							auto len = ParseList (tier,
								[this, &urls, &count] (std::string_view entry)
								{
									auto [url, len] = ExtractByteString (entry);
									if (!len || ++count > MAX_NUM_TRACKERS || url.size () > MAX_TRACKER_ANNOUNCE_LENGTH)
									{
										m_Error = eTorrentErrorMalformedMetaInfo;
										return size_t { 0 };
									}
									if (!url.empty ()) urls.emplace_back (url);
									return len;
								});
							if (!len) m_Error = eTorrentErrorMalformedMetaInfo;
							if (len && !urls.empty () && tierCount <= MAX_NUM_TRACKERS)
								m_TrackerTiers.push_back (std::move (urls));
							return len;
						});
					if (!outerLen) m_Error = eTorrentErrorMalformedMetaInfo;
					return outerLen;
				}
				else if (key == "info")
				{
					const auto len = ParseInfoDictionary (buf);
					if (!len || m_PreviewOnly) return len;
					// Only construction may assign the registry key. The
					// outer dictionary can contain fields after this prefix.
					if (!SHA1 (m_Info.data (), len, m_InfoHash.data ()))
					{
						m_InfoHash.fill (0);
						m_Error = eTorrentErrorMalformedMetaInfo;
						m_IsStopped = true;
						return 0;
					}
					return len;
				}
				else if (key == "comment")
				{
					auto [comment, l] = ExtractByteString (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					if (comment.size () <= 1024)
						m_MetaComment.assign (comment);
					else
						m_MetaInfoComplete = false;
					return l;
				}
				else if (key == "created by")
				{
					auto [createdBy, l] = ExtractByteString (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					if (createdBy.size () <= 255)
						m_CreatedBy.assign (createdBy);
					else
						m_MetaInfoComplete = false;
					return l;
				}
				else if (key == "creation date")
				{
					auto [creationDate, l] = ExtractInteger (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					if (creationDate < 0)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return l;
					}
					m_CreationDate = creationDate;
					return l;
				}
				else
				{
					// Preserve url-list, encoding and unknown top-level keys
					// as raw bencode. Tracker/metadata rewrites must not
					// silently discard data the engine does not use.
					auto rawLen = ParseBEncoded (buf, 1);
					if (!rawLen) return 0;
					size_t total = 0;
					for (const auto & [unused, value] : m_TopLevelExtras) total += value.size ();
					if (m_TopLevelExtras.size () >= 16 || total + rawLen > MAX_TORRENT_TOP_LEVEL_EXTRA_BYTES)
						m_MetaInfoComplete = false;
					else
						m_TopLevelExtras.emplace_back (std::string (key), std::string (buf.substr (0, rawLen)));
					return rawLen;
				}
			});
		// Reject trailing data after the top-level dictionary. Accepting it
		// makes the parsed torrent and its info hash ambiguous to other
		// implementations.
		if (!len || len != buf.size ()) m_Error = eTorrentErrorMalformedMetaInfo;
		if (m_PreviewOnly)
		{
			if (m_Error) m_IsPrivate = previousPrivate;
			return;
		}
		// A primary announce outside a non-empty announce-list is still part
		// of the tracker policy. Preserve it in tier 0 so announce, display
		// and removal all see the same endpoint; the info hash is unchanged.
		if (!m_Error && m_HasExplicitTrackers && !m_Announce.empty ())
		{
			bool present = false;
			size_t count = 0;
			for (const auto & tier : m_TrackerTiers)
				for (const auto & tracker : tier)
				{
					++count;
					if (tracker == m_Announce) present = true;
				}
			if (!present && count < MAX_NUM_TRACKERS)
			{
				if (m_TrackerTiers.empty ())
					m_TrackerTiers.push_back ({ m_Announce });
				else
					m_TrackerTiers.front ().insert (m_TrackerTiers.front ().begin (), m_Announce);
			}
		}
		// Preserve metainfo order without materializing a list
		// proportional to an untrusted url-list. A non-string
		// element invalidates the entire optional extension.
		if (!m_Error && !m_IsPrivate)
			for (const auto & [key, raw] : m_TopLevelExtras)
			{
				if (key != "url-list") continue;
				const auto add = [&] (std::string_view url)
				{
					if (m_WebSources.size () < MAX_TORRENT_WEB_SEEDS && TorrentHttpResource::Parse (url)
						&& std::ranges::find (m_WebSources, url, &WebSeed::url) == m_WebSources.end ())
						m_WebSources.push_back ({ std::string (url) });
				};
				if (raw.starts_with ('l'))
				{
					bool valid = true;
					const auto used = ParseList (raw,
						[&] (std::string_view entry)
						{
							const auto [url, length] = ExtractByteString (entry);
							if (!length)
								valid = false;
							else if (valid)
								add (url);
							return length;
						});
					if (!valid || used != raw.size ()) m_WebSources.clear ();
				}
				else
				{
					const auto [single, length] = ExtractByteString (raw);
					if (length == raw.size ()) add (single);
				}
				break;
			}
		if (m_Error) m_IsPrivate = previousPrivate;
		m_Comments.SetPrivate (m_IsPrivate);
	}

	Torrent::Torrent (const InfoHash & infoHash, size_t maxFilesPerTorrent)
		: Torrent ()
	{
		if (!IsValidNumTorrentFiles (maxFilesPerTorrent))
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			m_IsStopped = true;
			return;
		}
		m_MaxFilesPerTorrent = maxFilesPerTorrent;
		m_InfoHash = infoHash;
	}

	size_t Torrent::ParsePieces (std::string_view buf)
	{
		auto [hashes, len] = ExtractByteString (buf);
		if (!len)
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			return 0;
		}
		m_Pieces.clear ();
		if (!m_Length || m_PieceLength < MIN_PIECE_LENGTH || m_PieceLength > MAX_PIECE_LENGTH)
		{
			LogPrint (eLogError, "Torrents: Invalid length or piece length for pieces");
			m_Error = eTorrentErrorMalformedMetaInfo;
			return len;
		}
		// The number of hashes must exactly match the number of pieces
		// implied by the total length and the piece length. Reject
		// missing/extra hashes.
		size_t numPieces = m_Length / m_PieceLength;
		if (m_Length % m_PieceLength) numPieces++;
		const size_t blocksPerPiece = (m_PieceLength + REQUEST_BLOCK_SIZE - 1) / REQUEST_BLOCK_SIZE;
		if (blocksPerPiece && numPieces > MAX_TORRENT_BLOCKS / blocksPerPiece)
		{
			LogPrint (eLogError, "Torrents: Piece/block count exceeds the memory budget");
			m_Error = eTorrentErrorMalformedMetaInfo;
			return len;
		}
		if (!numPieces || numPieces > MAX_NUM_TORRENT_PIECES || hashes.size () % SHA_DIGEST_LENGTH
			|| hashes.size () / SHA_DIGEST_LENGTH != numPieces)
		{
			LogPrint (
				eLogError, "Torrents: Inconsistent pieces length ", hashes.size (), " expected ", numPieces, " pieces");
			m_Error = eTorrentErrorMalformedMetaInfo;
			return len;
		}
		if (m_PreviewOnly) return len;
		m_Pieces.reserve (numPieces);
		size_t totalLen = 0;
		for (size_t i = 0; i < numPieces; i++)
		{
			// Subtraction form: totalLen + m_PieceLength could wrap on ILP32
			// for a torrent close to the size_t maximum.
			auto l = std::min (m_PieceLength, m_Length - totalLen);
			m_Pieces.emplace_back (
				l, (const uint8_t *)hashes.substr (i * SHA_DIGEST_LENGTH, SHA_DIGEST_LENGTH).data ());
			totalLen += l;
		}
		m_PeerLimit.store (PeerLimitFor (m_Pieces.size (), 0, DEFAULT_MAX_PEERS_PER_TORRENT));
		return len;
	}

	size_t Torrent::ParseInfo (std::string_view buf)
	{
		if (!m_Info.empty ()) return 0;
		// A removal can read this owner's hash from another thread.
		// Even writing the same digest back into m_InfoHash would race.
		// Reject trailing data before adopting any part of the layout.
		InfoHash digest { };
		if (buf.empty () || buf.size () > MAX_TORRENT_METADATA_SIZE || ParseDictionary (buf) != buf.size ()
			|| !SHA1 (reinterpret_cast<const uint8_t *> (buf.data ()), buf.size (), digest.data ())
			|| digest != m_InfoHash)
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			m_IsStopped = true;
			return 0;
		}
		return ParseInfoDictionary (buf);
	}

	size_t Torrent::ParseInfoDictionary (std::string_view buf)
	{
		if (buf.empty () || buf.size () > MAX_TORRENT_METADATA_SIZE)
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			return 0;
		}
		// A pending magnet carries an untrusted display hint (dn) or a
		// fallback hash. Only info.name can supply the payload root.
		m_Name.clear ();
		int version = 0; // unknown
		std::string_view piecesValue;
		bool hasPieces = false, hasFiles = false, hasLength = false;
		bool sawPrivateMarker = false, privateMarker = false;
		size_t len = ParseDictionary (buf,
			[this, &version, &piecesValue, &hasPieces, &hasFiles, &hasLength, &sawPrivateMarker, &privateMarker] (
				std::string_view key, std::string_view buf) -> size_t
			{
				if (key == "length")
				{
					// Presence and validity are separate: a wrong type must not
					// bypass the length/files exclusion through parser fallback.
					hasLength = true;
					auto [value, l] = ExtractInteger (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					// MAX_TORRENT_LENGTH is a 64-bit bound. It must not be
					// truncated into size_t on ILP32, so reject values that
					// cannot be represented by the platform size type.
					if (value < 0 || (uint64_t)value > MAX_TORRENT_LENGTH
						|| (uint64_t)value > (uint64_t)std::numeric_limits<size_t>::max ())
					{
						LogPrint (eLogError, "Torrents: Invalid length ", value);
						m_Error = eTorrentErrorMalformedMetaInfo;
					}
					else
						m_Length = (size_t)value;
					return l;
				}
				else if (key == "name")
				{
					auto [name, l] = ExtractByteString (buf);
					if (!l) m_Error = eTorrentErrorMalformedMetaInfo;
					if (l)
					{
						m_Name = AdjustName (name);
						if (m_Name.empty () && !name.empty ())
						{
							LogPrint (eLogError, "Torrents: Unsafe name in torrent");
							m_Error = eTorrentErrorMalformedMetaInfo;
						}
					}
					return l;
				}
				else if (key == "private")
				{
					// BEP 27 does not fix the marker type. Java 2.14.1
					// accepts a bencode integer or byte string and treats
					// "1" (numeric or string) as private, anything else as
					// public. Accept only integer 0/1 and byte string
					// "0"/"1"; malformed, oversized or wrong-type values
					// fail closed instead of becoming public.
					bool isPrivate = false;
					size_t l = 0;
					if (!buf.empty () && buf[0] == 'i')
					{
						auto [value, consumed] = ExtractInteger (buf);
						l = consumed;
						if (!l || (value != 0 && value != 1))
							m_Error = eTorrentErrorMalformedMetaInfo;
						else
							isPrivate = value == 1;
					}
					else
					{
						auto [value, consumed] = ExtractByteString (buf);
						l = consumed;
						if (!l || (value != "0" && value != "1"))
							m_Error = eTorrentErrorMalformedMetaInfo;
						else
							isPrivate = value == "1";
					}
					sawPrivateMarker = true;
					privateMarker = isPrivate;
					return l;
				}
				else if (key == "piece length")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					if (value < 0 || (uint64_t)value < MIN_PIECE_LENGTH || (uint64_t)value > MAX_PIECE_LENGTH)
					{
						LogPrint (eLogError, "Torrents: Invalid piece length ", value);
						m_Error = eTorrentErrorMalformedMetaInfo;
					}
					else
						m_PieceLength = (size_t)value;
					return l;
				}
				else if (key == "pieces")
				{
					auto [hashes, l] = ExtractByteString (buf);
					if (!l)
					{
						m_Error = eTorrentErrorMalformedMetaInfo;
						return 0;
					}
					version = 1; // v1 or hybrid
					piecesValue = buf;
					hasPieces = true;
					return l;
				}
				else if (key == "files")
				{
					hasFiles = true;
					return ParseFiles (buf);
				}
				else if (key == "meta version")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l) m_Error = eTorrentErrorMalformedMetaInfo;
					if (l && !version && value >= 0 && value <= 2) // no pieces yet, v1/v2
						version = static_cast<int> (value);
					return l;
				}
				return 0;
			});
		if (!len)
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			return 0;
		}
		// "length" and "files" are mutually exclusive in v1 metadata.
		if (hasFiles && hasLength)
		{
			LogPrint (eLogError, "Torrents: Both length and files are present");
			m_Error = eTorrentErrorMalformedMetaInfo;
		}
		if (!m_Error && version == 1 && m_Name.empty ())
		{
			LogPrint (eLogError, "Torrents: Missing or empty torrent name");
			m_Error = eTorrentErrorMalformedMetaInfo;
		}
		if (!m_Error && hasPieces)
			ParsePieces (piecesValue);
		else if (!m_Error && version == 1)
		{
			LogPrint (eLogError, "Torrents: v1 torrent without pieces");
			m_Error = eTorrentErrorMalformedMetaInfo;
		}
		if (m_Error == eTorrentErrorNoError && version != 1)
		{
			LogPrint (eLogError, "Torrents: Torrent version ", version, " is not supported");
			m_Error = eTorrentErrorNonSupportedVersion;
		}
		std::filesystem::path singlePath;
		if (m_Error == eTorrentErrorNoError && m_IsSingleFile && !m_Name.empty ()) // single file
		{
			singlePath = TorrentPathFromUtf8 (m_Name);
			if (singlePath.empty ()) m_Error = eTorrentErrorMalformedMetaInfo;
		}
		if (m_PreviewOnly)
		{
			if (!m_Error && sawPrivateMarker) m_IsPrivate = privateMarker;
			return len;
		}
		if (m_Error == eTorrentErrorNoError && !singlePath.empty ())
			m_Files.emplace_back (std::make_shared<TorrentFile> (singlePath, m_Length));
		if (m_Error == eTorrentErrorNoError)
		{
			// ParseFiles has checked every addition against size_t.
			// Build once before any disk job can borrow the layout.
			m_FileEnds.clear ();
			m_FileEnds.reserve (m_Files.size ());
			size_t end = 0;
			for (const auto & file : m_Files)
			{
				end += file->GetFileLength ();
				m_FileEnds.push_back (end);
			}
			m_FilePriorities.assign (m_Files.size (), 1);
			RebuildPiecePriorities ();
			// A piece covered only by BEP 47 padding files hashes zeros.
			// Complete it locally without peer blocks only when the
			// metainfo digest matches those bytes; never open padding
			// paths or mark a synthetic file as a payload file.
			size_t file = 0, position = 0;
			for (auto & piece : m_Pieces)
			{
				const size_t pieceEnd = position + piece.GetSize ();
				size_t cursor = position;
				bool allPadding = true;
				while (cursor < pieceEnd)
				{
					while (file < m_FileEnds.size () && m_FileEnds[file] <= cursor) ++file;
					if (file >= m_FileEnds.size ())
					{
						allPadding = false;
						break;
					}
					if (!m_Files[file]->IsPadding ()) allPadding = false;
					cursor = std::min (pieceEnd, m_FileEnds[file]);
				}
				if (allPadding) (void)piece.CompletePadding ();
				position = pieceEnd;
			}
		}
		// save info
		m_Info.resize (len);
		memcpy (m_Info.data (), (const uint8_t *)buf.data (), len);
		// Commit the private marker only after the complete info dictionary
		// validated; a truncated value such as "i1" can consume the enclosing
		// dictionary terminator and fail otherwise.
		if (!m_Error && sawPrivateMarker) m_IsPrivate = privateMarker;
		// Metadata arriving after the fact (magnet/BEP9) can turn the torrent
		// into a private swarm. Candidates learned from public gossip before
		// that point must not survive the transition, and comment exchange
		// must close immediately even if it was locally enabled earlier.
		if (m_IsPrivate)
		{
			ClearPeerCandidates ();
			m_Comments.SetPrivate (true);
		}
		if (m_Error) m_IsStopped = true;
		return len;
	}

	std::string Torrent::CreateTorrentFileContent () const
	{
		return CreateTorrentFileContent (m_TrackerTiers, m_Announce, m_HasExplicitTrackers);
	}

	std::string Torrent::CreateTorrentFileContent (
		const TrackerTiers & candidate, std::string_view primary, bool explicitTrackers) const
	{
		if (m_Info.empty () || !m_MetaInfoComplete) return "";
		// std::deque keeps earlier values stable while add() appends more, so
		// the string_views stored in fields cannot dangle after a
		// reallocation.
		std::deque<std::string> owned;
		std::vector<std::pair<std::string_view, std::string_view>> fields;
		auto add = [&owned, &fields] (std::string_view key, std::string value)
		{
			owned.push_back (std::move (value));
			fields.emplace_back (key, owned.back ());
		};
		if (!primary.empty ()) add ("announce", CreateByteString (primary));
		std::vector<std::string> tiers;
		for (const auto & tier : candidate)
		{
			std::vector<std::string> urls;
			for (const auto & url : tier) urls.push_back (CreateByteString (url));
			tiers.push_back (CreateList (urls));
		}
		if (!tiers.empty () || explicitTrackers) add ("announce-list", CreateList (tiers));
		if (!m_MetaComment.empty ()) add ("comment", CreateByteString (m_MetaComment));
		if (!m_CreatedBy.empty ()) add ("created by", CreateByteString (m_CreatedBy));
		if (m_CreationDate) add ("creation date", CreateInteger (*m_CreationDate));
		for (const auto & [key, value] : m_TopLevelExtras)
		{
			// The dedicated field above owns this key; never emit a
			// duplicate dictionary entry.
			if (key == "creation date") continue;
			fields.emplace_back (key, value);
		}
		fields.emplace_back ("info", std::string_view ((const char *)m_Info.data (), m_Info.size ()));
		return CreateDictionary (fields);
	}

	bool Torrent::SetMetaComment (std::string_view comment)
	{
		if (!m_MetaInfoComplete) return false;
		if (!IsValidTorrentMetaText (comment, 1024)) return false;
		m_MetaComment.assign (comment);
		return true;
	}

	bool Torrent::SetCreatedBy (std::string_view createdBy)
	{
		if (!m_MetaInfoComplete) return false;
		if (!IsValidTorrentMetaText (createdBy, 255)) return false;
		m_CreatedBy.assign (createdBy);
		return true;
	}

	void Torrent::SetCommentsEnabled (bool enabled)
	{
		m_Comments.SetPrivate (IsPrivate ());
		// Private swarms never exchange comments. Refuse to enable the
		// store for them; disabling a previously granted store remains
		// allowed so metadata that reveals privacy can close it.
		if (enabled && IsPrivate ()) return;
		m_Comments.SetEnabled (enabled);
		for (auto & connection : GetConnections ()) connection->RefreshComments ();
	}

	void Torrent::PublishComments ()
	{
		if (!m_Comments.IsEnabled () || IsPrivate () || !IsValid ()) return;
		for (auto & connection : GetConnections ())
			if (connection) connection->RefreshComments ();
	}

	bool Torrent::AdmitCommentEntries (size_t count, uint64_t nowSeconds)
	{
		return m_CommentAdmission.Admit (count, MAX_COMMENT_ENTRIES_PER_TORRENT_WINDOW, nowSeconds);
	}

	bool Torrent::SetTrackerTiers (const TrackerTiers & tiers)
	{
		if (tiers.size () > MAX_NUM_TRACKERS) return false;
		size_t count = 0;
		for (const auto & tier : tiers)
			for (const auto & url : tier)
				if (++count > MAX_NUM_TRACKERS || url.empty () || url.size () > MAX_TRACKER_ANNOUNCE_LENGTH)
					return false;
		m_TrackerTiers = tiers;
		m_HasExplicitTrackers = true;
		return true;
	}

	std::shared_ptr<Torrent> Torrent::CreateV1 (std::string_view name,
		const std::vector<std::pair<std::filesystem::path, size_t>> & files, size_t pieceLength,
		const std::vector<InfoHash> & pieceHashes, const TrackerTiers & trackers, bool privateTorrent,
		const CreationMetadata & metadata, size_t maxFilesPerTorrent)
	{
		const size_t maxFiles = maxFilesPerTorrent ? maxFilesPerTorrent : CurrentTorrentFileLimit ();
		if (!IsValidNumTorrentFiles (maxFiles) || !IsValidTorrentMetaText (metadata.comment, 1024)
			|| !IsValidTorrentMetaText (metadata.createdBy, 255)
			|| !IsValidTorrentCreationWebSeeds (metadata.webSeeds, privateTorrent)
			|| (metadata.creationDate && *metadata.creationDate < 0))
			return nullptr;
		const bool hasTracker = std::any_of (
			trackers.begin (), trackers.end (), [] (const std::vector<std::string> & tier) { return !tier.empty (); });
		if (files.size () > maxFiles)
		{
			LogPrint (eLogError, "Torrents: Refusing torrent creation with too many files (limit ", maxFiles, ")");
			return nullptr;
		}
		if (name.empty () || AdjustName (name) != name || TorrentPathFromUtf8 (name).empty () || files.empty ()
			|| pieceLength < MIN_PIECE_LENGTH || pieceLength > MAX_PIECE_LENGTH || pieceHashes.empty ()
			|| pieceHashes.size () > MAX_NUM_TORRENT_PIECES || (privateTorrent && !hasTracker))
			return nullptr;
		const bool single = files.size () == 1 && files.front ().first.empty ();
		uint64_t total = 0;
		std::vector<std::string> entries;
		for (const auto & [path, length] : files)
		{
			if (length > MAX_TORRENT_LENGTH - total) return nullptr;
			total += length;
			if (single) continue;
			if (!IsSafeRelativePath (path)) return nullptr;
			std::vector<std::string> components;
			for (const auto & component : path)
			{
				auto text = TorrentPathComponentToUtf8 (component);
				if (AdjustName (text) != text) return nullptr;
				components.push_back (CreateByteString (text));
			}
			entries.push_back (
				CreateDictionary ({ { "length", CreateInteger (length) }, { "path", CreateList (components) } }));
		}
		if (!total || total > std::numeric_limits<size_t>::max ()
			|| total / pieceLength + (total % pieceLength != 0) != pieceHashes.size ())
			return nullptr;
		std::string hashes;
		hashes.reserve (pieceHashes.size () * SHA_DIGEST_LENGTH);
		for (const auto & hash : pieceHashes)
			hashes.append (reinterpret_cast<const char *> (hash.data ()), hash.size ());
		// Keep owned encoded strings alive while CreateDictionary consumes
		// views.
		auto encodedFiles = single ? CreateInteger (files.front ().second) : CreateList (entries);
		auto encodedName = CreateByteString (name);
		auto encodedLength = CreateInteger (pieceLength);
		auto encodedHashes = CreateByteString (hashes);
		auto encodedPrivate = CreateInteger (1);
		std::vector<std::pair<std::string_view, std::string_view>> fields { { single ? "length" : "files",
																				encodedFiles },
			{ "name", encodedName }, { "piece length", encodedLength }, { "pieces", encodedHashes } };
		if (privateTorrent) fields.emplace_back ("private", encodedPrivate);
		auto info = CreateDictionary (fields);
		const auto creationDate
			= metadata.creationDate.value_or (static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ()));
		if (creationDate < 0) return nullptr;
		auto encodedComment = metadata.comment.empty () ? std::string { } : CreateByteString (metadata.comment);
		auto encodedCreatedBy = metadata.createdBy.empty () ? std::string { } : CreateByteString (metadata.createdBy);
		auto encodedCreationDate = CreateInteger (creationDate);
		std::string encodedWebSeeds;
		if (!metadata.webSeeds.empty ())
		{
			std::vector<std::string> seedEntries;
			seedEntries.reserve (metadata.webSeeds.size ());
			for (const auto & seed : metadata.webSeeds) seedEntries.push_back (CreateByteString (seed));
			encodedWebSeeds = CreateList (seedEntries);
		}
		std::vector<std::pair<std::string_view, std::string_view>> outer { { "info", info } };
		if (!encodedComment.empty ()) outer.emplace_back ("comment", encodedComment);
		if (!encodedCreatedBy.empty ()) outer.emplace_back ("created by", encodedCreatedBy);
		if (!encodedWebSeeds.empty ()) outer.emplace_back ("url-list", encodedWebSeeds);
		outer.emplace_back ("creation date", encodedCreationDate);
		auto result = std::make_shared<Torrent> (CreateDictionary (outer), maxFiles);
		if (result->GetError () || !result->IsValid ()) return nullptr;
		if (!trackers.empty () && !result->SetTrackerTiers (trackers)) return nullptr;
		for (const auto & tier : result->m_TrackerTiers)
			if (!tier.empty ())
			{
				result->m_Announce = tier.front ();
				break;
			}
		return result;
	}

	std::string Torrent::AdjustName (std::string_view name)
	{
		if (name.empty () || name == "." || name == "..") return "";
		if (name.size () > MAX_TORRENT_PATH_COMPONENT_LENGTH) return "";
		// Absolute paths and Windows drive/UNC prefixes must never be
		// accepted as a component. Separators inside a component are
		// replaced, not interpreted.
		if (name.front () == '/' || name.front () == '\\') return "";
#ifdef _WIN32
		if (name.back () == '.' || name.back () == ' ') return ""; // Windows drops those
#endif
		std::string adjustedName;
		for (char ch : name)
		{
			auto c = (unsigned char)ch;
			if (c < 0x20 || c == 0x7f) return ""; // NUL and control characters
			if (ch == '/' || ch == '\\' || ch == ':' || ch == '<' || ch == '>' || ch == '"' || ch == '|' || ch == '?'
				|| ch == '*')
				adjustedName.push_back ('_');
			else
				adjustedName.push_back (ch);
		}

#ifdef _WIN32
		// A reserved device name addresses the device in every directory
		// and with any extension, so it can never be a payload component.
		// AdjustName uses the shared predicate, which also covers the
		// trailing-space/dot spellings Win32 resolves the same way.
		if (IsWindowsReservedDeviceName (name)) return "";
#endif
		return adjustedName;
	}

	size_t Torrent::ParseFiles (std::string_view buf)
	{
		m_IsSingleFile = false;
		m_Length = 0;
		m_Files.clear ();
		std::set<std::string> filePaths, directoryPaths;
		size_t totalLength = 0;
		auto len = ParseList (buf,
			[this, &filePaths, &directoryPaths, &totalLength] (std::string_view file) -> size_t
			{
				std::filesystem::path filePath;
				size_t fileLength = 0;
				bool hasPath = false, hasLength = false, hasAttr = false, padding = false;
				auto len = ParseDictionary (file,
					[this, &filePath, &fileLength, &hasPath, &hasLength, &hasAttr, &padding] (
						std::string_view key, std::string_view value) -> size_t
					{
						if (key == "attr")
						{
							const auto [attributes, consumed] = ExtractByteString (value);
							if (hasAttr || !consumed) m_Error = eTorrentErrorMalformedMetaInfo;
							hasAttr = true;
							padding = attributes.find ('p') != std::string_view::npos;
							return consumed;
						}
						if (key == "path")
						{
							hasPath = true;
							auto [subdirs, l] = ParseStringList (value);
							if (!l)
							{
								m_Error = eTorrentErrorMalformedMetaInfo;
								return 0;
							}
							if (subdirs.empty () || subdirs.size () > MAX_TORRENT_PATH_COMPONENTS)
							{
								LogPrint (eLogError, "Torrents: Invalid number of path components ", subdirs.size ());
								m_Error = eTorrentErrorMalformedMetaInfo;
								return l;
							}
							for (const auto & it : subdirs)
							{
								auto name = AdjustName (it);
								auto component = TorrentPathFromUtf8 (name);
								if (name.empty () || component.empty ())
								{
									LogPrint (eLogError, "Torrents: Unsafe path component in torrent");
									filePath.clear ();
									m_Error = eTorrentErrorMalformedMetaInfo;
									return l;
								}
								filePath /= component;
							}
							return l;
						}
						else if (key == "length")
						{
							hasLength = true;
							auto [length, l] = ExtractInteger (value);
							if (!l)
							{
								m_Error = eTorrentErrorMalformedMetaInfo;
								return 0;
							}
							if (length < 0 || (uint64_t)length > MAX_TORRENT_LENGTH
								|| (uint64_t)length > (uint64_t)std::numeric_limits<size_t>::max ())
							{
								LogPrint (eLogError, "Torrents: Invalid file length ", length);
								m_Error = eTorrentErrorMalformedMetaInfo;
							}
							else
								fileLength = (size_t)length;
							return l;
						}
						return 0;
					});
				if (!len || !hasPath || !hasLength || filePath.empty ())
				{
					m_Error = eTorrentErrorMalformedMetaInfo;
					return len;
				}
				if (m_Error != eTorrentErrorNoError) return len;
				// Perform the sum and the limit check in 64 bits: on ILP32
				// MAX_TORRENT_LENGTH - totalLength would otherwise be a huge
				// size_t and totalLength += fileLength could wrap.
				if (totalLength > MAX_TORRENT_LENGTH
					|| (uint64_t)fileLength > MAX_TORRENT_LENGTH - (uint64_t)totalLength
					|| fileLength > std::numeric_limits<size_t>::max () - totalLength)
				{
					LogPrint (eLogError, "Torrents: Total torrent length exceeds limit");
					m_Error = eTorrentErrorMalformedMetaInfo;
					return len;
				}
				// Normalise components for collision checks. Windows paths are case
				// insensitive, so fold them there as well.
				std::vector<std::string> components;
				for (const auto & part : filePath)
				{
					std::string component = TorrentPathComponentToUtf8 (part);
#ifdef _WIN32
					boost::to_lower (component);
#endif
					components.push_back (std::move (component));
				}
				std::string normalized;
				for (size_t i = 0; i < components.size (); i++)
				{
					if (i) normalized.push_back ('/');
					normalized += components[i];
				}
				// The unfinished sibling is also a write and deletion
				// target. Reserve it against files and directories even
				// if the corresponding final file is already complete.
				const auto temporary = normalized + ".part";
				bool collision = normalized.empty () || filePaths.contains (normalized)
					|| directoryPaths.contains (normalized) || filePaths.contains (temporary)
					|| directoryPaths.contains (temporary);
				std::string prefix;
				for (size_t i = 0; !collision && i + 1 < components.size (); i++)
				{
					if (i) prefix.push_back ('/');
					prefix += components[i];
					if (filePaths.contains (prefix)) collision = true; // file used as a directory
				}
				if (collision)
				{
					LogPrint (eLogError, "Torrents: Duplicate or colliding torrent path");
					m_Error = eTorrentErrorMalformedMetaInfo;
					return len;
				}
				if (m_Files.size () >= m_MaxFilesPerTorrent)
				{
					LogPrint (eLogError, "Torrents: Too many files in torrent (limit ", m_MaxFilesPerTorrent, ")");
					m_Error = eTorrentErrorMalformedMetaInfo;
					return len;
				}
				filePaths.insert (normalized);
				filePaths.insert (temporary);
				prefix.clear ();
				for (size_t i = 0; i + 1 < components.size (); i++)
				{
					if (i) prefix.push_back ('/');
					prefix += components[i];
					directoryPaths.insert (prefix);
				}
				totalLength += fileLength;
				m_Files.emplace_back (std::make_shared<TorrentFile> (filePath, fileLength, padding));
				return len;
			});
		if (!len)
		{
			m_Error = eTorrentErrorMalformedMetaInfo;
			return 0;
		}
		m_Length = totalLength;
		return len;
	}

	std::string Torrent::GetHexStringInfoHash () const
	{
		static constexpr char hex[] = "0123456789abcdef";
		std::string infoHash;
		infoHash.reserve (m_InfoHash.size () * 3);
		for (auto it : m_InfoHash)
		{
			infoHash.push_back ('%');
			infoHash.push_back (hex[it >> 4]);
			infoHash.push_back (hex[it & 0x0f]);
		}
		return infoHash;
	}

	size_t Torrent::GetLeft () const
	{
		const auto wanted = GetSelectedWantedBytes ();
		const auto verified = GetSelectedVerifiedBytes ();
		return wanted > verified ? wanted - verified : 0;
	}

	size_t Torrent::GetFullLeft () const
	{
		// While local hashing is pending the seed state is unproven. Report
		// the whole payload as remaining so tracker "left" cannot reach 0
		// while event=completed is false.
		if (IsLocalVerificationPending ()) return m_Length;
		if (IsComplete () && AreAllPiecesVerified ()) return 0;
		size_t completed = 0;
		// A piece whose write or local verification is still in flight is
		// not yet persisted progress. Exclude it so tracker "left" cannot
		// reach 0 while completed is still false; an unverified resume bit
		// that no pass has claimed yet remains a present-data claim, as in
		// the previous behaviour.
		for (const auto & it : m_Pieces)
			if (it.IncludeInBitfield (BitfieldUse::Resume)) completed += it.GetSize ();
		return m_Length > completed ? m_Length - completed : 0;
	}

	AnnounceProgress Torrent::GetAnnounceProgress () const
	{
		AnnounceProgress progress;
		// BEP 3 "left" is the whole torrent, exactly like Java's
		// TrackerClient. File selection decides what is requested locally,
		// never what the swarm is told: announcing the selected-file
		// remainder would send left=0 and make a partially selected torrent
		// look like a seeder. Without metadata yet (magnet/BEP 9 pending)
		// there is no piece to account for, so the phony left=1 keeps us in
		// the leecher set.
		progress.left = m_Pieces.empty () ? 1 : static_cast<int64_t> (GetFullLeft ());
		// "completed" is a whole-torrent event. It is only truthful once
		// every piece has been hashed against the metainfo, not merely every
		// selected piece. IsComplete()/GetStatus()/TUI progress stay
		// selection-based, so a skip-selected torrent is still shown as
		// seeding locally. A torrent without metadata has no pieces and is
		// never "completed" here; once the metadata is parsed a zero-length
		// payload is still rejected earlier.
		progress.completed = IsSwarmSeed ();
		return progress;
	}

	bool Torrent::IsSwarmSeed () const
	{
		return IsValid () && AreAllPiecesVerified () && GetError () == eTorrentErrorNoError
			&& !IsLocalVerificationPending ();
	}

	int TrackerSchedule::AdvertisedInterval (int64_t intervalSeconds)
	{
		constexpr int64_t maxSeconds = MAX_TRACKER_REQUESTS_INTERVAL / 1000;
		// Negative, zero and absurd values are clamped, never trusted.
		const int64_t seconds = std::clamp<int64_t> (intervalSeconds, MIN_TRACKER_ANNOUNCE_INTERVAL, maxSeconds);
		return static_cast<int> (seconds * 1000);
	}

	int TrackerSchedule::AdvertisedMinInterval (int64_t minIntervalSeconds)
	{
		// Only the local sanity range applies: a tracker minimum below the
		// announce floor is stored as announced and cannot shorten it.
		constexpr int64_t minSeconds = MIN_TRACKER_REQUESTS_INTERVAL / 1000;
		constexpr int64_t maxSeconds = MAX_TRACKER_REQUESTS_INTERVAL / 1000;
		const int64_t seconds = std::clamp<int64_t> (minIntervalSeconds, minSeconds, maxSeconds);
		return static_cast<int> (seconds * 1000);
	}

	int TrackerSchedule::EffectiveInterval (int interval, int minInterval)
	{
		const int advertised = std::max (interval, minInterval);
		return std::max (advertised, MIN_TRACKER_ANNOUNCE_INTERVAL * 1000);
	}

	int TrackerSchedule::DefaultInterval (int minInterval)
	{
		return EffectiveInterval (MIN_TRACKER_ANNOUNCE_INTERVAL * 1000, minInterval);
	}

	int TrackerSchedule::FailureInterval (int previousFailureInterval, int minInterval)
	{
		const int64_t floor = std::max<int64_t> (MIN_TRACKER_REQUESTS_INTERVAL, minInterval);
		// A tracker that demands a longer minimum interval still governs; the
		// failure cap must never undercut its advertised contract.
		const int64_t cap = std::max<int64_t> (MAX_TRACKER_FAILURE_BACKOFF * 1000LL, minInterval);
		const int64_t next = previousFailureInterval > 0 ? static_cast<int64_t> (previousFailureInterval) * 2 : floor;
		return static_cast<int> (std::min (std::max (next, floor), cap));
	}

	void Torrent::ParseTrackerResponse (size_t trackerID, std::string_view buf)
	{
		CheckTrackerStatsSize (trackerID);
		std::get<6> (m_TrackerStats[trackerID]) = ""; // clear error
		if (buf.size () > MAX_TRACKER_RESPONSE_BODY)
		{
			// A tracker cannot need an unbounded body to describe a bounded
			// peer set. Refuse instead of truncating a bencoded document.
			LogPrint (eLogWarning, "Torrents: Ignoring oversized tracker response of ", buf.size (), " bytes");
			ReportTrackerFailure (trackerID, "oversized response");
			return;
		}
		bool sawInterval = false, failed = false, malformed = false;
		// Every field is parsed into a scratch value and committed only after
		// the whole document validated. A response that turns out to be
		// truncated or otherwise malformed therefore cannot keep the entries,
		// interval, tracker id or swarm counts read before the failure, which
		// is the same rule the peer list below follows.
		std::unordered_set<i2p::data::IdentHash> parsedPeers;
		bool parsedPeerList = false, sawMinInterval = false, sawTrackerID = false;
		bool sawSeeders = false, sawLeechers = false;
		int advertisedInterval = 0, advertisedMinInterval = 0, seeders = 0, leechers = 0;
		std::string parsedTrackerID, failureReason;
		const auto parsed = ParseDictionary (buf,
			[this, &sawInterval, &failed, &malformed, &parsedPeers, &parsedPeerList, &sawMinInterval, &sawTrackerID,
				&sawSeeders, &sawLeechers, &advertisedInterval, &advertisedMinInterval, &seeders, &leechers,
				&parsedTrackerID, &failureReason] (std::string_view key, std::string_view buf) -> size_t
			{
				if (key == "interval")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l) malformed = true;
					if (l)
					{
						sawInterval = true;
						// Seconds on the wire; floored at 15 minutes like Java's
						// TrackerClient and raised to a larger "min interval".
						// The next request is scheduled once the whole response
						// is known, because a `failure reason` field must keep
						// the retry ladder instead of a hostile or stale
						// interval, wherever the two keys appear in the
						// dictionary.
						advertisedInterval = TrackerSchedule::AdvertisedInterval (value);
					}
					return l;
				}
				else if (key == "min interval" || key == "min_interval")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l) malformed = true;
					if (l)
					{
						sawMinInterval = true;
						// A tracker that publishes a larger minimum interval must
						// not be polled faster than that, whichever of the two
						// keys the response listed first. The raise is applied
						// with the commit below, after the whole document
						// validated.
						advertisedMinInterval = TrackerSchedule::AdvertisedMinInterval (value);
					}
					return l;
				}
				else if (key == "tracker id")
				{
					auto [id, l] = ExtractByteString (buf);
					// Opaque, echoed back verbatim; drop anything unusable.
					if (l && id.size () <= MAX_TRACKER_ID_LENGTH && !id.empty ())
					{
						sawTrackerID = true;
						parsedTrackerID.assign (id);
					}
					return l;
				}
				else if (key == "peers")
				{
					const auto len = ParsePeers (buf, parsedPeers);
					if (!len) malformed = true;
					if (len) parsedPeerList = true;
					return len;
				}
				else if (key == "complete")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l) malformed = true;
					if (l)
					{
						sawSeeders = true;
						seeders = ClampTrackerCount (value);
					}
					return l;
				}
				else if (key == "incomplete")
				{
					auto [value, l] = ExtractInteger (buf);
					if (!l) malformed = true;
					if (l)
					{
						sawLeechers = true;
						leechers = ClampTrackerCount (value);
					}
					return l;
				}
				else if (key == "failure reason")
				{
					auto [reason, l] = ExtractByteString (buf);
					if (!l) malformed = true;
					failed = true;
					// A tracker-level failure is a consecutive failure: retry on
					// the same bounded ladder as a transport failure instead of
					// polling the tracker more often than it asked. The error is
					// recorded after the whole document validated, so a
					// truncated answer cannot install a prefix of its reason or
					// escalate the ladder twice.
					failureReason.assign (reason.substr (0, 512));
					return l;
				}
				return 0;
			});
		if (malformed || !parsed || parsed != buf.size ())
		{
			ReportTrackerFailure (trackerID, "malformed response");
			return;
		}
		// A validated document may update the tracker fields it carried, even
		// when it also carried a failure reason; only the retry schedule
		// differs then. Apply a published minimum interval before the
		// interval itself, so the stored interval is raised exactly once and
		// the key order inside the response cannot change the result.
		if (sawTrackerID) SetTrackerID (trackerID, parsedTrackerID);
		if (sawSeeders) std::get<3> (m_TrackerStats[trackerID]) = seeders;
		if (sawLeechers) std::get<4> (m_TrackerStats[trackerID]) = leechers;
		if (sawMinInterval) SetMinInterval (trackerID, advertisedMinInterval);
		if (sawInterval)
			SetInterval (trackerID, advertisedInterval);
		else if (sawMinInterval)
		{
			// The minimum alone still raises the stored interval, also on
			// the failure path below.
			auto & interval = std::get<1> (m_TrackerStats[trackerID]);
			const int effective = TrackerSchedule::EffectiveInterval (interval, GetMinInterval (trackerID));
			if (effective != interval) interval = effective;
		}
		if (failed)
		{
			// A tracker-level failure is a consecutive failure: retry on the
			// same bounded ladder as a transport failure instead of polling
			// the tracker more often than it asked.
			ReportTrackerFailure (trackerID, failureReason);
			LogPrint (eLogError, "Torrents: Tracker error: ", std::get<6> (m_TrackerStats[trackerID]));
			return;
		}
		// Only a fully validated, non-failure response may replace the list.
		if (parsedPeerList) std::get<0> (m_TrackerStats[trackerID]) = std::move (parsedPeers);
		// A successful response ends the consecutive-failure ladder and is the
		// only case that may schedule the next request from the advertised
		// interval. A failure response keeps the ladder that
		// ReportTrackerFailure() installed, whatever other fields it carried.
		std::get<8> (m_TrackerStats[trackerID]) = 0;
		if (!sawInterval)
			std::get<1> (m_TrackerStats[trackerID]) = TrackerSchedule::DefaultInterval (GetMinInterval (trackerID));
		std::get<2> (m_TrackerStats[trackerID])
			= i2p::util::GetMonotonicMilliseconds () + std::get<1> (m_TrackerStats[trackerID]);
		std::get<5> (m_TrackerStats[trackerID]) = i2p::util::GetSecondsSinceEpoch ();
	}

	size_t Torrent::ParsePeers (std::string_view buf, std::unordered_set<i2p::data::IdentHash> & peers)
	{
		peers.clear ();
		if (buf.empty ()) return 0;
		const auto addHash = [&peers] (const i2p::data::IdentHash & ident)
		{
			if (peers.size () >= MAX_PEERS_PER_TRACKER_RESPONSE || ident.IsZero ()) return;
			peers.emplace (ident);
		};
		const auto decodeDestination = [&addHash] (std::string_view encoded) -> bool
		{
			if (encoded.ends_with (".i2p"))
			{
				if (encoded.size () < 520) return false;
				encoded.remove_suffix (4);
			}
			constexpr size_t maxDestination = i2p::data::DEFAULT_IDENTITY_SIZE + i2p::data::MAX_EXTENDED_BUFFER_SIZE;
			constexpr size_t maxEncoded = ((maxDestination / 3) + (maxDestination % 3 ? 1 : 0)) * 4;
			if (encoded.empty () || encoded.size () > maxEncoded) return false;
			std::array<uint8_t, maxDestination> destination { };
			const auto decoded = i2p::data::Base64ToByteStream (encoded, destination.data (), destination.size ());
			if (decoded < i2p::data::DEFAULT_IDENTITY_SIZE || decoded > maxDestination) return false;
			const auto extended = bufbe16toh (destination.data () + i2p::data::DEFAULT_IDENTITY_SIZE - 2);
			if (extended > decoded - i2p::data::DEFAULT_IDENTITY_SIZE
				|| i2p::data::DEFAULT_IDENTITY_SIZE + extended != decoded)
				return false;
			if (destination[i2p::data::DEFAULT_IDENTITY_SIZE - 3] == i2p::data::CERTIFICATE_TYPE_KEY && extended < 4)
				return false;
			std::array<uint8_t, i2p::data::IdentHash::len> hash { };
			SHA256 (destination.data (), decoded, hash.data ());
			addHash (i2p::data::IdentHash (hash.data ()));
			return true;
		};
		if (buf.front () == 'l')
		{
			// BEP 3 list form. Java accepts non-compact dictionaries
			// ("peer id" plus a full base64 I2P Destination in "ip") and
			// legacy 32-byte byte-string hashes. Native trackers may still
			// put a base64 32-byte hash in "ip" without "peer id". Each
			// malformed entry is skipped without discarding the list.
			size_t inspected = 0;
			auto len = ParseList (buf,
				[&peers, &inspected, &addHash, &decodeDestination] (std::string_view entry) -> size_t
				{
					if (peers.size () >= MAX_PEERS_PER_TRACKER_RESPONSE) return 0;
					if (++inspected > MAX_PEERS_PER_TRACKER_RESPONSE * 4) return 0;
					auto [dict, dictLen] = ExtractDictionary (entry);
					if (dictLen)
					{
						auto ip = dict.find ("ip");
						if (ip == dict.end ()) return dictLen;
						auto [encoded, encodedLen] = ExtractByteString (ip->second);
						if (!encodedLen) return dictLen;
						if (auto peerId = dict.find ("peer id"); peerId != dict.end ())
						{
							const auto parsedId = ExtractByteString (peerId->second);
							if (!parsedId.second) return dictLen;
							(void)decodeDestination (encoded);
							return dictLen;
						}
						// Legacy native hash-in-ip compatibility.
						if (encoded.size () > 44) return dictLen;
						std::array<uint8_t, i2p::data::IdentHash::len> hash { };
						if (i2p::data::Base64ToByteStream (encoded, hash.data (), hash.size ()) == hash.size ())
							addHash (i2p::data::IdentHash (hash.data ()));
						return dictLen;
					}
					auto [raw, rawLen] = ExtractByteString (entry);
					if (rawLen && raw.size () == i2p::data::IdentHash::len)
					{
						addHash (i2p::data::IdentHash (reinterpret_cast<const uint8_t *> (raw.data ())));
						return rawLen;
					}
					return 0;
				});
			if (!len)
			{
				LogPrint (eLogWarning, "Torrents: Malformed tracker peers list");
				peers.clear (); // never expose entries read before the failure
			}
			return len;
		}
		auto [hashes, len] = ExtractByteString (buf);
		// Compact I2P peers are complete 32-byte destination hashes. Reject
		// a truncated tail before any peer reaches the scratch set.
		if (!len || hashes.size () % i2p::data::IdentHash::len != 0) return 0;
		size_t count = 0;
		while (hashes.length () >= i2p::data::IdentHash::len && count < MAX_PEERS_PER_TRACKER_RESPONSE)
		{
			i2p::data::IdentHash ident (
				reinterpret_cast<const uint8_t *> (hashes.substr (0, i2p::data::IdentHash::len).data ()));
			if (!ident.IsZero ()) peers.emplace (std::move (ident));
			hashes.remove_prefix (i2p::data::IdentHash::len);
			count++;
		}
		return len;
	}

	std::string Torrent::GetTrackerID (size_t trackerID) const
	{
		auto it = m_TrackerIDs.find (trackerID);
		return it != m_TrackerIDs.end () ? it->second : std::string { };
	}

	void Torrent::SetTrackerID (size_t trackerID, std::string_view id)
	{
		if (id.empty () || id.size () > MAX_TRACKER_ID_LENGTH) return;
		// Bound the map independently of how many tracker ids a hostile
		// response claims to have seen.
		if (!m_TrackerIDs.contains (trackerID) && m_TrackerIDs.size () >= MAX_NUM_TRACKERS) return;
		m_TrackerIDs[trackerID] = id;
	}

	void Torrent::ForgetTracker (size_t trackerID) noexcept
	{
		// A BEP 3 tracker ID belongs to one announce endpoint.
		// Never echo it or reuse its peer set after a slot change.
		m_TrackerIDs.erase (trackerID);
		if (trackerID >= m_TrackerStats.size ()) return;
		auto & [peers, interval, next, seeders, leechers, updated, error, minimum, backoff] = m_TrackerStats[trackerID];
		peers.clear ();
		interval = minimum = MIN_TRACKER_REQUESTS_INTERVAL;
		next = updated = 0;
		seeders = leechers = backoff = 0;
		error.clear ();
	}

	void Torrent::SetMinInterval (size_t trackerID, int interval)
	{
		CheckTrackerStatsSize (trackerID);
		std::get<7> (m_TrackerStats[trackerID])
			= std::clamp (interval, MIN_TRACKER_REQUESTS_INTERVAL, MAX_TRACKER_REQUESTS_INTERVAL);
	}

	void Torrent::HandleDatagramTrackerResponse (size_t trackerID, uint32_t interval, const uint8_t * hashes,
		size_t hashesLen, int64_t numSeeders, int64_t numLeechers)
	{
		// Share HTTP's fixed-width rule before changing tracker state. Empty
		// replies are valid; a nonempty range requires an actual buffer.
		if ((!hashes && hashesLen) || hashesLen % i2p::data::IdentHash::len != 0)
		{
			ReportTrackerFailure (trackerID, "malformed response");
			return;
		}
		CheckTrackerStatsSize (trackerID);
		auto & [peers, trackerRequestInterval, nextRequestTime, seeders, leechers, lastUpdateTime, error, minimum,
			failureInterval] = m_TrackerStats[trackerID];
		error = "";
		// BEP 15 carries the advertised interval in seconds, just like the
		// HTTP response, so the same 15-minute floor and "min interval" rule
		// apply.
		trackerRequestInterval = TrackerSchedule::EffectiveInterval (
			TrackerSchedule::AdvertisedInterval (static_cast<int64_t> (interval)), minimum);
		nextRequestTime = i2p::util::GetMonotonicMilliseconds () + trackerRequestInterval;
		failureInterval = 0; // a successful response ends the retry ladder
		seeders = ClampTrackerCount (numSeeders);
		leechers = ClampTrackerCount (numLeechers);
		lastUpdateTime = i2p::util::GetSecondsSinceEpoch ();
		peers.clear ();
		size_t offset = 0;
		while (offset + i2p::data::IdentHash::len <= hashesLen && peers.size () < MAX_PEERS_PER_TRACKER_RESPONSE)
		{
			i2p::data::IdentHash ident (hashes + offset);
			offset += i2p::data::IdentHash::len;
			if (ident.IsZero ()) continue;
			peers.emplace (std::move (ident));
		}
	}

	void Torrent::SetTrackerError (size_t trackerID, std::string_view error)
	{
		CheckTrackerStatsSize (trackerID);
		// Bound hostile failure strings before they enter the IPC snapshot.
		std::get<6> (m_TrackerStats[trackerID]).assign (error.substr (0, 512));
	}

	void Torrent::ReportTrackerFailure (size_t trackerID, std::string_view reason)
	{
		CheckTrackerStatsSize (trackerID);
		SetTrackerError (trackerID, reason);
		// Retries follow the internal ladder and never the tracker-advertised
		// interval: the first attempt after a failure waits
		// MIN_TRACKER_REQUESTS_INTERVAL (15 s), each further failure doubles
		// it, and it stops at MAX_TRACKER_FAILURE_BACKOFF (30 min, Java
		// LONG_SLEEP).
		const int interval
			= TrackerSchedule::FailureInterval (std::get<8> (m_TrackerStats[trackerID]), GetMinInterval (trackerID));
		std::get<8> (m_TrackerStats[trackerID]) = interval;
		std::get<2> (m_TrackerStats[trackerID]) = i2p::util::GetMonotonicMilliseconds () + interval;
	}

	void Torrent::ExpireTrackerPeers (uint64_t nowEpoch)
	{
		for (auto & [peers, interval, next, seeders, leechers, lastUpdate, error, minimum, failureInterval] :
			m_TrackerStats)
		{
			if (!lastUpdate || nowEpoch < lastUpdate) continue;
			const uint64_t ttl = std::min<uint64_t> (
				std::max<uint64_t> (static_cast<uint64_t> (interval) / 1000 * 2, 30 * 60), 2 * 3600);
			if (nowEpoch - lastUpdate > ttl)
			{
				// Keep lastUpdate/error so a genuinely silent tracker can still
				// escalate to "No response"; only the stale candidates go.
				peers.clear ();
				seeders = 0;
				leechers = 0;
			}
		}
	}

	void Torrent::CheckTrackerStatsSize (size_t trackerID)
	{
		if (trackerID >= m_TrackerStats.size ())
			m_TrackerStats.resize (trackerID + 1,
				TrackerStats { { }, MIN_TRACKER_REQUESTS_INTERVAL, 0, 0, 0, 0, "", MIN_TRACKER_REQUESTS_INTERVAL, 0 });
	}

	void Torrent::SetInterval (size_t trackerID, int interval)
	{
		CheckTrackerStatsSize (trackerID);
		// Interval is in milliseconds. The effective value is floored at
		// MIN_TRACKER_ANNOUNCE_INTERVAL and raised to a larger advertised
		// minimum, so no caller can poll a tracker faster than the floor.
		std::get<1> (m_TrackerStats[trackerID])
			= TrackerSchedule::EffectiveInterval (interval, GetMinInterval (trackerID));
	}

	std::pair<std::vector<uint8_t>, boost::logic::tribool> Torrent::CreateBitfield (BitfieldUse use) const
	{
		size_t numPieces = m_Pieces.size ();
		size_t bitfieldSize = numPieces / 8;
		if (numPieces % 8) bitfieldSize++;
		if (!bitfieldSize) return { { }, false }; // magnet, have none
		std::vector<uint8_t> ret (bitfieldSize); // filled with 0
		bool none = true, all = true;
		size_t idx = 0;
		for (size_t i = 0; i < ret.size (); i++) // bytes
		{
			uint8_t bit = 0x80;
			for (int j = 0; j < 8; j++)
			{
				if (idx >= numPieces) break;
				if (m_Pieces[idx].IncludeInBitfield (use))
				{
					ret[i] |= bit;
					none = false;
				}
				else
					all = false;
				bit >>= 1;
				idx++;
			}
		}
		return { ret,
			all ? boost::logic::tribool (true) : (none ? boost::logic::tribool (false) : boost::logic::indeterminate) };
	}

	std::vector<uint8_t> Torrent::CreateAvailableBitfield () const
	{
		// Wire form, zero-filled and exactly the local piece count. A
		// metadata-less torrent has no pieces and therefore no bitmap.
		const size_t numPieces = m_Pieces.size ();
		std::vector<uint8_t> available ((numPieces + 7) / 8);
		if (available.empty ()) return available;
		for (const auto & item : m_Connections)
		{
			auto connection = item.second.lock ();
			if (!connection || !connection->IsEstablished ()) continue;
			// An empty or not-yet-received bitfield advertises nothing; only
			// MergeAvailableBitfield clamps a larger remote set.
			if (!connection->IsRemoteBitfieldReceived ()) continue;
			MergeAvailableBitfield (available, numPieces, connection->GetRemoteBitfield ());
		}
		return available;
	}

	bool Torrent::IsBitfieldValid (const std::vector<uint8_t> & bitfield) const
	{
		const size_t numPieces = m_Pieces.size ();
		const size_t expectedSize = (numPieces + 7) / 8;
		if (bitfield.size () != expectedSize) return false;
		if (numPieces % 8)
		{
			const uint8_t validMask = static_cast<uint8_t> (0xFFu << (8 - (numPieces % 8)));
			if (bitfield.back () & static_cast<uint8_t> (~validMask)) return false;
		}
		return true;
	}

	bool Torrent::ApplyBitfield (const std::vector<uint8_t> & bitfield)
	{
		const size_t numPieces = m_Pieces.size ();
		if (!IsBitfieldValid (bitfield)) return false;
		++m_SwarmEpoch;
		bool complete = true;
		size_t idx = 0;
		for (size_t i = 0; i < bitfield.size (); i++)
		{
			uint8_t bit = 0x80;
			for (int j = 0; j < 8; j++)
			{
				if (idx >= numPieces) break;
				if (bitfield[i] & bit)
					m_Pieces[idx].Complete ();
				else
					complete = false;
				bit >>= 1;
				idx++;
			}
			if (idx >= numPieces) break;
		}
		return complete;
	}

	bool Torrent::AreAllPiecesVerified () const
	{
		for (const auto & it : m_Pieces)
			if (!it.IncludeInBitfield (BitfieldUse::Advertise)) return false;
		return !m_Pieces.empty ();
	}

	bool Torrent::AreAllSelectedPiecesVerified () const
	{
		// A metadata-less magnet has no pieces, but an empty selection is
		// not proof of completed data. Require actual metadata and pieces.
		if (!IsValid () || m_Pieces.empty () || m_PiecePriorities.size () != m_Pieces.size ()) return false;
		for (size_t index = 0; index < m_Pieces.size (); ++index)
		{
			if (!GetPiecePriority (index)) continue;
			const auto & piece = m_Pieces[index];
			if (!piece.IsComplete () || !piece.IsVerified () || piece.IsSaving ()) return false;
		}
		return true;
	}

	bool Torrent::IsFileComplete (size_t index) const
	{
		if (index >= m_FileEnds.size () || !m_PieceLength) return false;
		// Synthetic BEP 47 padding files are never reported complete.
		if (index < m_Files.size () && m_Files[index]->IsPadding ()) return false;
		const size_t start = index ? m_FileEnds[index - 1] : 0;
		const size_t end = m_FileEnds[index];
		if (start == end) return true;
		const size_t last = (end - 1) / m_PieceLength;
		if (last >= m_Pieces.size ()) return false;
		for (size_t piece = start / m_PieceLength; piece <= last; ++piece)
			if (!m_Pieces[piece].IncludeInBitfield (BitfieldUse::Advertise)) return false;
		return true;
	}

	bool Torrent::InvalidateFilePieces (size_t index)
	{
		if (index >= m_FileEnds.size () || !m_PieceLength) return false;
		// Padding owns no payload bytes to invalidate.
		if (index < m_Files.size () && m_Files[index]->IsPadding ()) return false;
		const size_t start = index ? m_FileEnds[index - 1] : 0;
		const size_t end = m_FileEnds[index];
		if (start == end) return false;
		const size_t last = (end - 1) / m_PieceLength;
		bool invalidated = false;
		for (size_t piece = start / m_PieceLength; piece <= last && piece < m_Pieces.size (); ++piece)
		{
			// The pending writer owns publication or invalidation.
			if (m_Pieces[piece].IsSaving ()) continue;
			InvalidatePiece (piece);
			invalidated = true;
		}
		return invalidated;
	}

	uint32_t Torrent::ChargePieceFailure (const i2p::data::IdentHash & peer)
	{
		if (auto it = m_PeerPieceFailures.find (peer); it != m_PeerPieceFailures.end ()) return ++it->second;
		// Bounded and non-evicting: a full table silently stops tracking new
		// peers. The alternative (evicting a counter) would let a hostile
		// swarm launder an already charged peer back to zero.
		if (m_PeerPieceFailures.size () >= MAX_PENALIZED_PEERS) return 0;
		m_PeerPieceFailures.emplace (peer, 1);
		return 1;
	}

	uint32_t Torrent::GetPeerPieceFailures (const i2p::data::IdentHash & peer) const
	{
		auto it = m_PeerPieceFailures.find (peer);
		return it != m_PeerPieceFailures.end () ? it->second : 0;
	}

	void Torrent::SetSelectedComplete ()
	{
		size_t index = 0;
		for (const auto & file : m_Files)
		{
			if (index < m_FilePriorities.size () && m_FilePriorities[index] && !file->IsPadding ()) file->Complete ();
			++index;
		}
		m_IsComplete.store (true, std::memory_order_release);
	}

	bool Torrent::IsLocalVerificationPending () const
	{
		return m_LocalVerificationRequested.load (std::memory_order_acquire)
			|| m_LocalVerificationActive.load (std::memory_order_acquire);
	}

	bool Torrent::CanAnnounceAvailability (bool stoppedAnnounce) const
	{
		if (stoppedAnnounce) return true;
		return !IsLocalVerificationPending () && GetError () == eTorrentErrorNoError && !IsRemoved () && !IsStopped ();
	}

	void Torrent::RequestLocalVerification (bool markAllPieces, bool includeIncomplete)
	{
		++m_SwarmEpoch;
		// A resume bitfield or a pre-existing final file only claims which
		// bytes should be on disk. Both are marked pending: they are excluded
		// from CreateBitfield()/HAVE until the storage service has hashed
		// them, and a mismatch turns the piece into Missing again.
		for (auto & piece : m_Pieces)
		{
			// Never clobber a piece whose write (or SAF bootstrap) is still in
			// flight; that writer verifies it before publishing it. Already
			// pending pieces stay pending. An explicit recheck hashes every
			// piece, including an incomplete .part whose bitmap was lost; a
			// resume/final-name pass only claims pieces already complete.
			if (piece.IsSaving ()) continue;
			if (markAllPieces && (includeIncomplete || piece.IsComplete ()))
				piece.MarkPendingVerification ();
			else if (!markAllPieces && piece.IsComplete () && !piece.IsVerified ())
				piece.MarkPendingVerification ();
		}
		m_VerifyCursor = 0;
		m_LocalVerificationRequested.store (true, std::memory_order_release);
		// Completion (and the ability to serve) is no longer proven once the
		// local data is being rechecked; CompleteTorrent() restores it after
		// every selected piece has been hashed again.
		m_IsComplete.store (false, std::memory_order_release);
	}

	size_t Torrent::RequestLocalVerificationForExistingFiles (const std::vector<bool> & presentFiles)
	{
		if (m_FileEnds.empty () || m_FileEnds.back () != m_Length) return 0;
		// Traverse the two sorted partitions once. Avoid a fragment
		// allocation and a full file search for each piece on the
		// service thread. An empty document never covers a byte.
		size_t marked = 0, file = 0, position = 0;
		for (size_t index = 0; index < m_Pieces.size (); ++index)
		{
			auto & piece = m_Pieces[index];
			const size_t end = position + piece.GetSize ();
			bool backedByExistingFiles = true;
			while (position < end)
			{
				while (file < m_FileEnds.size () && m_FileEnds[file] <= position) ++file;
				if (file == m_FileEnds.size ()) return marked;
				// Padding zeros exist without a document or payload path.
				if (!(file < m_Files.size () && m_Files[file]->IsPadding ())
					&& (file >= presentFiles.size () || !presentFiles[file]))
					backedByExistingFiles = false;
				position = std::min (end, m_FileEnds[file]);
			}
			if (!backedByExistingFiles || piece.IsSaving ()) continue;
			if (!marked) ++m_SwarmEpoch;
			piece.MarkPendingVerification ();
			++marked;
		}
		if (marked)
		{
			m_VerifyCursor = 0;
			m_LocalVerificationRequested.store (true, std::memory_order_release);
			m_IsComplete.store (false, std::memory_order_release);
		}
		return marked;
	}

	bool Torrent::BeginLocalVerification ()
	{
		std::lock_guard lock (m_VerificationMutex);
		if (m_Verification.active || IsRemoved () || !IsLocalVerificationRequested ()) return false;
		const auto generation = m_Verification.generation + 1;
		if (!generation) return false;
		m_Verification = { };
		m_Verification.generation = generation;
		for (const auto & piece : m_Pieces)
			if (piece.IsVerificationPending ()) ++m_Verification.total;
		m_Verification.active = true;
		m_LocalVerificationActive.store (true, std::memory_order_release);
		return true;
	}

	TorrentVerification Torrent::Verification () const
	{
		std::lock_guard lock (m_VerificationMutex);
		return m_Verification;
	}

	void Torrent::EndLocalVerification (uint64_t generation)
	{
		std::lock_guard lock (m_VerificationMutex);
		if (generation && generation != m_Verification.generation) return;
		m_Verification.active = false;
		m_LocalVerificationActive.store (false, std::memory_order_release);
	}

	bool Torrent::ApplyVerification (uint64_t generation, int index, uint64_t epoch, bool valid, bool mismatch)
	{
		std::lock_guard lock (m_VerificationMutex);
		auto & job = m_Verification;
		if (!job.active || generation != job.generation || job.checked >= job.total || IsRemoved () || index < 0
			|| static_cast<size_t> (index) >= m_Pieces.size ())
			return false;
		auto & piece = GetPiece (index);
		if (!piece.IsVerificationPending () || piece.GetBlockEpoch () != epoch) return false;
		if (valid)
		{
			if (!piece.FinishLocalVerification (epoch, true)) return false;
		}
		else
		{
			if (!InvalidatePiece (static_cast<size_t> (index), epoch)) return false;
			if (mismatch)
				++job.invalid;
			else
				++job.errors;
		}
		++job.checked;
		return true;
	}

	int Torrent::GetNextPieceToVerify ()
	{
		const size_t count = m_Pieces.size ();
		for (size_t scanned = 0; scanned < count; ++scanned)
		{
			const size_t index = (m_VerifyCursor + scanned) % count;
			if (m_Pieces[index].IsVerificationPending ())
			{
				m_VerifyCursor = (index + 1) % count;
				return static_cast<int> (index);
			}
		}
		// Nothing left: stop the request so the status-timer safety net does
		// not restart an empty pass on every tick.
		m_VerifyCursor = 0;
		m_LocalVerificationRequested.store (false, std::memory_order_release);
		return -1;
	}

	void Torrent::FinishPieceVerification (size_t index, std::optional<uint64_t> epoch)
	{
		if (index >= m_Pieces.size ()) return;
		m_Pieces[index].FinishLocalVerification (epoch);
	}

	int Torrent::GetFilePriority (size_t index) const
	{
		return index < m_FilePriorities.size () ? m_FilePriorities[index] : -1;
	}

	bool Torrent::SetFilePriority (size_t index, uint8_t priority)
	{
		if (index >= m_FilePriorities.size () || priority > 2) return false;
		m_FilePriorities[index] = priority;
		m_FileRevision = NextPageRevision ();
		RebuildPiecePriorities ();
		if (m_IsComplete.load (std::memory_order_acquire) && !IsSelectedComplete ())
			m_IsComplete.store (false, std::memory_order_release);
		// Managed selections refresh only after quota admission.
		if (!m_CapacityManaged)
			for (auto & connection : GetConnections ()) connection->RefreshFileSelection ();
		return true;
	}

	bool Torrent::SetSelectedPriorities (std::span<const std::pair<uint32_t, uint32_t>> selection, bool folder)
	{
		if (selection.empty () || selection.size () > (folder ? 1u : 128u)
			|| m_FilePriorities.size () != m_Files.size ())
			return false;
		auto pending = m_FilePriorities;
		std::set<uint32_t> seen;
		for (const auto & [index, priority] : selection)
		{
			if (index >= pending.size () || priority > 2 || !seen.insert (index).second) return false;
			pending[index] = static_cast<uint8_t> (priority);
			if (!folder) continue;
			// Compare immutable path components. No filesystem
			// access or display-label prefix matching is allowed.
			const auto parent = m_Files[index]->GetMetainfoPath ().parent_path ();
			for (size_t i = 0; i < m_Files.size (); ++i)
			{
				const auto & path = m_Files[i]->GetMetainfoPath ();
				const auto match = std::mismatch (parent.begin (), parent.end (), path.begin (), path.end ());
				if (match.first == parent.end () && match.second != path.end ())
					pending[i] = static_cast<uint8_t> (priority);
			}
		}
		return SetFilePriorities (pending);
	}

	bool Torrent::SetFilePriorities (const std::vector<uint8_t> & priorities)
	{
		// A capacity deficit alone must permit deselection.
		if (m_Error != eTorrentErrorNoError || !IsValid () || priorities.size () != m_Files.size ()
			|| std::any_of (priorities.begin (), priorities.end (), [] (uint8_t priority) { return priority > 2; }))
			return false;
		m_FilePriorities = priorities;
		m_FileRevision = NextPageRevision ();
		RebuildPiecePriorities ();
		if (m_IsComplete.load (std::memory_order_acquire) && !IsSelectedComplete ())
			m_IsComplete.store (false, std::memory_order_release);
		if (!m_CapacityManaged)
			for (auto & connection : GetConnections ()) connection->RefreshFileSelection ();
		return true;
	}

	// Maps the current file priorities onto piece priorities. A piece that
	// spans several files takes the highest priority of its files, so
	// selecting any boundary file keeps the shared piece requestable; a
	// piece with priority 0 and no data drops outstanding requests instead
	// of downloading silently.
	void Torrent::RebuildPiecePriorities ()
	{
		m_PiecePriorities.assign (m_Pieces.size (), 0);
		if (!m_PieceLength || m_FilePriorities.size () != m_Files.size ()) return;
		size_t offset = 0, index = 0;
		for (const auto & file : m_Files)
		{
			const auto length = file->GetFileLength ();
			const auto priority = m_FilePriorities[index++];
			// BEP 47 padding is synthesized locally and never selects a piece.
			if (length && priority && !file->IsPadding ())
			{
				const auto first = offset / m_PieceLength;
				const auto last = (offset + length - 1) / m_PieceLength;
				for (size_t piece = first; piece <= last && piece < m_PiecePriorities.size (); ++piece)
					m_PiecePriorities[piece] = std::max (m_PiecePriorities[piece], priority);
			}
			offset += length;
		}
		for (size_t piece = 0; piece < m_Pieces.size (); ++piece)
			if (!m_PiecePriorities[piece] && !m_Pieces[piece].IsComplete ()) m_Pieces[piece].ClearAllRequests ();
	}

	uint8_t Torrent::GetPiecePriority (size_t index) const
	{
		return index < m_PiecePriorities.size () ? m_PiecePriorities[index] : 0;
	}

	std::vector<size_t> Torrent::SelectedStorageBytes () const
	{
		std::vector<size_t> needed;
		needed.reserve (m_Files.size ());
		size_t offset = 0;
		for (const auto & file : m_Files)
		{
			const auto end = offset + file->GetFileLength ();
			const bool padding = file->IsPadding ();
			size_t bytes = 0;
			while (offset < end && m_PieceLength)
			{
				const auto count = std::min (end - offset, m_PieceLength - offset % m_PieceLength);
				if (!padding && GetPiecePriority (offset / m_PieceLength)) bytes += count;
				offset += count;
			}
			needed.push_back (bytes);
		}
		return needed;
	}

	size_t Torrent::GetSelectedWantedBytes () const
	{
		size_t bytes = 0, index = 0;
		for (const auto & file : m_Files)
		{
			if (index < m_FilePriorities.size () && m_FilePriorities[index] && !file->IsPadding ())
				bytes += file->GetFileLength ();
			++index;
		}
		return bytes;
	}

	size_t Torrent::GetSelectedVerifiedBytes () const
	{
		if (!m_PieceLength) return 0;
		size_t bytes = 0, offset = 0, index = 0;
		for (const auto & file : m_Files)
		{
			const auto end = offset + file->GetFileLength ();
			if (index < m_FilePriorities.size () && m_FilePriorities[index] && !file->IsPadding ())
			{
				auto position = offset;
				while (position < end)
				{
					auto piece = position / m_PieceLength;
					if (piece >= m_Pieces.size ()) break;
					const auto size = std::min (end - position, m_PieceLength - position % m_PieceLength);
					if (m_Pieces[piece].IsComplete () && m_Pieces[piece].IsVerified ()) bytes += size;
					position += size;
				}
			}
			offset = end;
			++index;
		}
		return bytes;
	}

	bool Torrent::IsSelectedComplete () const
	{
		if (m_Error != eTorrentErrorNoError || !IsValid () || m_PiecePriorities.size () != m_Pieces.size ())
			return false;
		for (size_t index = 0; index < m_Pieces.size (); ++index)
			if (m_PiecePriorities[index] && (!m_Pieces[index].IsComplete () || !m_Pieces[index].IsVerified ()))
				return false;
		return true;
	}

	void Torrent::AddUploaded (size_t add)
	{
		m_Uploaded += add;
		if (add && m_History.enabled) m_History.Record (add, i2p::util::GetSecondsSinceEpoch ());
	}

	void Torrent::RefreshHistory ()
	{
		if (!m_History.enabled) return;
		if (m_HistoryInvalidated.exchange (false)) m_History.completedHour = 0;
		if ((!m_History.completedHour && !m_HistoryDownloaded) || m_CapacityPending || IsLocalVerificationRequested ()
			|| m_LocalVerificationActive.load ())
			return;
		if (!AreAllPiecesVerified ())
			m_History.completedHour = 0;
		else if (m_HistoryDownloaded && GetError () == eTorrentErrorNoError)
		{
			if (!m_History.completedHour) m_History.completedHour = i2p::util::GetSecondsSinceEpoch () / 3600;
			m_HistoryDownloaded = false;
		}
	}

	void Torrent::AddDownloaded (size_t add)
	{
		m_Downloaded += add;
		if (add && m_History.enabled)
		{
			m_HistoryDownloaded = true;
			m_History.Record (0, i2p::util::GetSecondsSinceEpoch ());
		}
	}

	std::optional<RequestedBlockLease> Torrent::SelectNextBlockToRequest (
		std::shared_ptr<PeerConnection> conn, bool skipRequested)
	{
		if (m_CapacityPending || m_SpaceDeficit) return { };
		if (conn)
		{
			if (m_InOrder)
			{
				// Keep the first 32 incomplete pieces this peer
				// offers in the highest available priority. Do
				// not bypass an active piece with missing blocks.
				for (uint8_t priority = 2; priority; --priority)
				{
					size_t visible = 0;
					for (size_t i = 0; i < m_Pieces.size (); ++i)
					{
						if (GetPiecePriority (i) != priority || !conn->IsPieceAvailable (i)
							|| m_Pieces[i].IsComplete ())
							continue;
						if (++visible > 32) return { };
						if (auto lease = m_Pieces[i].AcquireBlockRequest ())
							return RequestedBlockLease { static_cast<uint32_t> (i),
								static_cast<uint32_t> (lease->offset), static_cast<uint32_t> (lease->length),
								lease->epoch };
					}
				}
				return { };
			}
			uint8_t highest = 0;
			size_t eligible = 0;
			for (size_t index = 0; index < m_Pieces.size (); ++index)
			{
				const auto priority = GetPiecePriority (index);
				if (!priority || priority < highest || !conn->IsPieceAvailable (index)
					|| !m_Pieces[index].GetRequestRank (skipRequested))
					continue;
				if (priority > highest)
				{
					highest = priority;
					eligible = 0;
				}
				++eligible;
			}
			// A rejected request or reset can leave the last index
			// pointing at a fresh piece. Continue only the same epoch
			// with applied data or this peer's own live requests.
			const auto & last = conn->m_LastRequestedPiece;
			const auto lastPriority = last.index >= 0 ? GetPiecePriority (static_cast<size_t> (last.index)) : 0;
			if (lastPriority && lastPriority >= highest && static_cast<size_t> (last.index) < m_Pieces.size ()
				&& conn->IsPieceAvailable (static_cast<size_t> (last.index)))
			{
				const auto index = static_cast<uint32_t> (last.index);
				const bool pending = std::ranges::any_of (conn->m_OutgoingRequests, [index, &last] (const auto & request)
					{ return !request.cancelled && request.index == index && request.epoch == last.epoch; });
				const auto rank = m_Pieces[index].GetRequestRank (skipRequested && !pending);
				if (rank && rank->epoch == last.epoch && (pending || (last.contributed && rank->partial)))
					if (const auto lease = m_Pieces[index].AcquireBlockRequest (last.epoch))
						return RequestedBlockLease { index, static_cast<uint32_t> (lease->offset),
							static_cast<uint32_t> (lease->length), lease->epoch };
			}
			if (!highest) return { };
			// BEP6 suggestions must not override priority or rarity policy.
			conn->ResetSuggestedPieceIndex ();
			// Heapify each priority instead of allocating tree nodes.
			// Retain the full bounded candidate set because a rare piece
			// may lack scratch space while another already has a claim.
			// Partial progress breaks rarity ties only. Randomize within
			// each class, including between partially downloaded pieces.
			struct Candidate
			{
				uint64_t epoch;
				size_t peers;
				std::mt19937::result_type tie;
				uint32_t index;
				bool fresh;
			};
			std::vector<Candidate> candidates;
			candidates.reserve (eligible);
			std::mt19937 rng (i2p::util::GetRngSeed ());
			const auto rarerFirst = [] (const Candidate & a, const Candidate & b)
			{
				return std::tie (a.peers, a.fresh, a.tie, a.index) > std::tie (b.peers, b.fresh, b.tie, b.index);
			};
			for (uint8_t priority = highest; priority; --priority)
			{
				// A priority change can leave all credit or the sole
				// scratch slot with a lower-priority piece. Let it
				// finish only after all higher reservations fail.
				for (uint32_t index = 0; index < m_Pieces.size (); ++index)
				{
					if (GetPiecePriority (index) != priority || !conn->IsPieceAvailable (index)) continue;
					const auto rank = m_Pieces[index].GetRequestRank (skipRequested);
					if (rank && (priority == highest || rank->partial))
						candidates.push_back ({ rank->epoch, rank->peers, rng (), index, !rank->partial });
				}
				std::make_heap (candidates.begin (), candidates.end (), rarerFirst);
				while (!candidates.empty ())
				{
					const auto & best = candidates.front ();
					if (const auto lease = m_Pieces[best.index].AcquireBlockRequest (best.epoch))
						return RequestedBlockLease { best.index, static_cast<uint32_t> (lease->offset),
							static_cast<uint32_t> (lease->length), lease->epoch };
					std::pop_heap (candidates.begin (), candidates.end (), rarerFirst);
					candidates.pop_back ();
				}
			}
		}
		return { };
	}

	std::optional<RequestedBlockLease> Torrent::SelectEndGameBlock (const PeerConnection & peer)
	{
		if (m_CapacityPending || m_SpaceDeficit) return { };
		// Java PeerCoordinator.wantPiece bounds endgame to eight
		// wanted pieces and four holders. Check all remaining work
		// after ordinary selection, including lower priorities.
		if (m_Connections.size () < 2
			|| std::none_of (m_Connections.begin (), m_Connections.end (),
				[&peer] (const auto & entry) { return entry.second.lock ().get () == &peer; }))
			return { };
		size_t remaining = 0;
		for (size_t i = 0; i < m_Pieces.size (); ++i)
		{
			if (!GetPiecePriority (i) || m_Pieces[i].IsComplete ()) continue;
			if (++remaining > 8 || (peer.IsPieceAvailable (i) && m_Pieces[i].HasMissingBlock ())) return { };
		}
		if (!remaining) return { };
		for (const auto & entry : m_Connections)
		{
			auto holder = entry.second.lock ();
			if (!holder || holder.get () == &peer || !holder->IsEstablished () || holder->m_UploadClosing.load ())
				continue;
			for (const auto & request : holder->m_OutgoingRequests)
			{
				const auto index = request.index;
				if (request.cancelled || index >= m_Pieces.size () || !GetPiecePriority (index)
					|| !peer.IsPieceAvailable (index))
					continue;
				// Even a canceled Fast tuple blocks reuse on that peer.
				if (std::any_of (peer.m_OutgoingRequests.begin (), peer.m_OutgoingRequests.end (),
						[&request] (const auto & own)
						{ return own.index == request.index && own.offset == request.offset; }))
					continue;
				if (m_Pieces[index].ShareBlockRequest (request.offset, request.length, request.epoch))
					return RequestedBlockLease { index, request.offset, request.length, request.epoch };
			}
		}
		return { };
	}

	void Torrent::CancelSiblingRequests (const PeerConnection * winner, const RequestedBlockLease & lease)
	{
		// BlockReceived consumed all holders atomically. Retire
		// local entries before any fallible wire call. Keep Fast
		// tombstones until the matching terminal response arrives.
		std::array<std::shared_ptr<PeerConnection>, MAX_PEERS_PER_TORRENT> cancelled;
		size_t count = 0;
		const auto now = i2p::util::GetMonotonicSeconds ();
		for (const auto & entry : m_Connections)
		{
			auto peer = entry.second.lock ();
			if (!peer || peer.get () == winner) continue;
			auto & ledger = peer->m_OutgoingRequests;
			auto found = std::find_if (ledger.begin (), ledger.end (),
				[&lease] (const auto & request)
				{
					return !request.cancelled && request.epoch == lease.epoch && request.index == lease.index
						&& request.offset == lease.offset && request.length == lease.length;
				});
			if (found == ledger.end ()) continue;
			if (peer->m_IsFast)
			{
				found->cancelled = true;
				found->cancelledAt = now;
			}
			else
			{
				ledger.erase (found);
				if (peer->m_NumRequests) --peer->m_NumRequests;
			}
			// Endgame sibling cancellation backs off the retired pipeline.
			peer->m_RequestPipeline.Backoff ();
			if (count < cancelled.size ())
				cancelled[count++] = std::move (peer);
			else
				peer->m_RequestRetirementTimedOut = true;
		}
		for (size_t i = 0; i < count; ++i)
		{
			try
			{
				cancelled[i]->SendCancelMsg (lease.index, lease.offset, lease.length);
			}
			catch (...)
			{
				// Isolate an ambiguous send from winner verification.
				// The keep-alive sweep closes this connection.
				cancelled[i]->m_RequestRetirementTimedOut = true;
			}
		}
	}

	RequestedBlock Torrent::GetNextBlockToRequest (std::shared_ptr<PeerConnection> conn, bool skipRequested)
	{
		const auto lease = SelectNextBlockToRequest (std::move (conn), skipRequested);
		return lease ? RequestedBlock { lease->index, lease->offset, lease->length } : RequestedBlock { 0, 0, 0 };
	}

	bool Torrent::UpdateStatus (uint64_t ts)
	{
		RefreshUploadSlots (ts); // also prune expired connections
		// Keep the bounded candidate table fresh on the periodic tick:
		// expired and permanently failed candidates must not linger in it.
		ExpirePeerCandidates (ts);
		if (!m_Length) return false; // non ready magnet
		const bool complete = IsSelectedComplete ();
		for (auto & it : m_Pieces)
		{
			bool pieceComplete = it.IsComplete ();
			if (m_IsStopped
				|| (ts > it.GetLastActivityTimestamp () + PIECE_INACTIVITY_TIMEOUT)) // piece was inactive recently
			{
				// Evict inactive partial bytes and their block map
				// together. Keep completed verification records.
				if (pieceComplete)
					it.ReleaseData ();
				else
					it.Reset ();
			}
		}
		return complete;
	}

	void Torrent::SetComplete ()
	{
		for (auto & it : m_Pieces)
			if (!it.IsComplete ()) it.Complete ();
		for (auto it : m_Files)
			if (!it->IsPadding ()) it->Complete ();
		// Publish completion after the per-piece state is visible.
		m_IsComplete.store (true, std::memory_order_release);
	}

	void Torrent::SaveTorrentResumeFile ()
	{
		if (IsRemoved () || m_FullPath.empty ()) return;
		auto [bitfield, have] = CreateBitfield ();
		const bool indeterminate = boost::logic::indeterminate (have);
		const bool haveValue = !indeterminate && static_cast<bool> (have);
		const bool none = !indeterminate && !haveValue;
		const bool all = !indeterminate && haveValue;
		// A pending verification pass has not decided yet. Do not replace the
		// previous bitmap with a partial view of pending pieces; the
		// end-of-pass save runs after GetNextPieceToVerify() clears the flag.
		if (IsLocalVerificationRequested ()) return;
		if (m_ResumePersistence)
		{
			if (!m_ResumePersistence (std::span<const uint8_t> (bitfield), none || all))
				LogPrint (eLogError, "Torrents: Isolated resume persistence failed");
			return; // No direct fallback after delegated persistence failure.
		}
		std::filesystem::path resumeFilePath = m_FullPath;
		resumeFilePath += ".resume";
		if (none || all)
		{
			// No complete piece, or every piece is complete and verified:
			// a stale resume file must not revive a failed recheck or claim
			// availability after a fully promoted torrent.
			std::string error;
			if (!RemoveFileNoFollow (resumeFilePath.parent_path (), resumeFilePath.filename (), error))
				LogPrint (eLogError, "Torrents: Can't remove resume file ",
					i2p::fs::LogPathLabel (resumeFilePath.string ()), " : ", error);
		}
		else
		{
			// Replace atomically so a crash cannot leave a short bitfield that
			// a later start would misinterpret.
			std::string error;
			if (!WriteFileAtomicNoFollow (resumeFilePath.parent_path (), resumeFilePath.filename (), bitfield.data (),
					bitfield.size (), error))
				LogPrint (eLogError, "Torrents: Can't write resume file ",
					i2p::fs::LogPathLabel (resumeFilePath.string ()), " : ", error);
		}
	}

	void Torrent::UpdateTorrentResumeFile (uint64_t nowMilliseconds)
	{
		if (!nowMilliseconds) nowMilliseconds = i2p::util::GetMonotonicMilliseconds ();
		if (nowMilliseconds < m_NextResumeUpdateTime)
		{
			// Still inside the window, unless the clock moved back by more
			// than one interval: that is a platform anomaly rather than a
			// throttle hit, so re-base instead of suppressing persistence
			// until the stale deadline.
			if (m_NextResumeUpdateTime - nowMilliseconds <= TORRENT_RESUME_UPDATE_INTERVAL) return;
		}
		SaveTorrentResumeFile ();
		m_NextResumeUpdateTime = nowMilliseconds + TORRENT_RESUME_UPDATE_INTERVAL;
	}

	void Torrent::StartCountingPeers ()
	{
		for (auto & it : m_Pieces) it.SetNumPeers (0);
	}

	void Torrent::ApplyPeerRemoteBitfield (const boost::dynamic_bitset<> & peerRemoteBitfield)
	{
		size_t ind = peerRemoteBitfield.find_first ();
		while (ind != boost::dynamic_bitset<>::npos && ind < m_Pieces.size ())
		{
			auto & piece = m_Pieces[ind];
			if (!piece.IsComplete ()) piece.SetNumPeers (piece.GetNumPeers () + 1);
			ind = peerRemoteBitfield.find_next (ind);
		}
	}

	bool Torrent::HasIncompletePieces (const boost::dynamic_bitset<> & peerRemoteBitfield) const
	{
		size_t ind = peerRemoteBitfield.find_first ();
		while (ind != boost::dynamic_bitset<>::npos && ind < m_Pieces.size ())
		{
			if (GetPiecePriority (ind) && !m_Pieces[ind].IsComplete ()) return true;
			ind = peerRemoteBitfield.find_next (ind);
		}
		return false;
	}

	bool Torrent::CanAcceptPieceBlock (uint32_t index, size_t offset, size_t len) const
	{
		// Stopping a torrent must stop all inbound payload mutation and the
		// disk writes it would schedule. Empty blocks are not progress and
		// must not touch the block map.
		if (IsRemoved () || m_IsStopped || m_CapacityPending || m_SpaceDeficit || !len || index >= m_Pieces.size ())
			return false;
		const auto pieceSize = m_Pieces[index].GetSize ();
		return offset <= pieceSize && len <= pieceSize - offset;
	}

	std::vector<PieceFileFragment> Torrent::GetPieceFileFragments (int index) const
	{
		// Padding fragments remain part of the contiguous piece layout;
		// TorrentFile and Piece treat them as synthetic zero bytes.
		if (index < 0 || static_cast<size_t> (index) >= m_Pieces.size ()) return { };
		const size_t begin = static_cast<size_t> (index) * m_PieceLength;
		const size_t size = m_Pieces[index].GetSize ();
		if (begin > m_Length || size > m_Length - begin) return { };
		const size_t end = begin + size;
		// Equal ends include zero-length files and the previous
		// file when the requested piece starts on a boundary.
		auto it = std::upper_bound (m_FileEnds.begin (), m_FileEnds.end (), begin);
		std::vector<PieceFileFragment> fragments;
		size_t position = begin;
		for (; position < end && it != m_FileEnds.end (); ++it)
		{
			if (*it == position) continue;
			const size_t file = static_cast<size_t> (it - m_FileEnds.begin ());
			const size_t start = file ? m_FileEnds[file - 1] : 0;
			const size_t next = std::min (end, *it);
			fragments.emplace_back (m_Files[file], position - start, position - begin, next - position);
			position = next;
		}
		if (position != end) return { };
		return fragments;
	}

	std::vector<size_t> Torrent::GetFilesCompleted () const
	{
		std::vector<size_t> completed (m_Files.size (), 0);
		size_t file = 0, position = 0;
		for (const auto & piece : m_Pieces)
		{
			// Count the actual final piece length. Adding the nominal
			// length can wrap near the size_t ceiling on ILP32.
			const size_t end = position + piece.GetSize ();
			const bool counted = piece.IncludeInBitfield (BitfieldUse::Advertise);
			while (position < end)
			{
				while (file < m_FileEnds.size () && m_FileEnds[file] <= position) ++file;
				if (file == m_FileEnds.size ()) return completed;
				const size_t next = std::min (end, m_FileEnds[file]);
				if (counted && file < m_Files.size () && !m_Files[file]->IsPadding ())
					completed[file] += next - position;
				position = next;
			}
		}
		return completed;
	}

	std::unordered_set<i2p::data::IdentHash> Torrent::GetNonConnectedPeers ()
	{
		std::unordered_set<i2p::data::IdentHash> ret;
		for (size_t i = 0; i < m_TrackerStats.size (); i++) ret.merge (GetNonConnectedPeers (i));
		return ret;
	}

	std::unordered_set<i2p::data::IdentHash> Torrent::GetNonConnectedPeers (size_t trackerID)
	{
		std::unordered_set<i2p::data::IdentHash> ret;
		if (trackerID < m_TrackerStats.size ())
		{
			const auto & peers = std::get<0> (m_TrackerStats[trackerID]);
			for (const auto & it : peers)
			{
				if (!IsConnectedToPeer (it)) ret.emplace (it);
			}
		}
		return ret;
	}

	uint64_t Torrent::GetNextTrackerRequestTime (size_t trackerID) const
	{
		if (trackerID < m_TrackerStats.size ()) return std::get<2> (m_TrackerStats[trackerID]);
		return 0;
	}

	void Torrent::SetNextTrackerRequestTime (size_t trackerID, uint64_t ts)
	{
		if (trackerID >= m_TrackerStats.size ())
			m_TrackerStats.resize (trackerID + 1,
				TrackerStats { { }, MIN_TRACKER_REQUESTS_INTERVAL, 0, 0, 0, 0, "", MIN_TRACKER_REQUESTS_INTERVAL, 0 });
		std::get<2> (m_TrackerStats[trackerID]) = ts;
	}

	TorrentStatus Torrent::GetStatus () const
	{
		if (m_IsStopped) return eTorrentStatusStopped;
		if (m_IsComplete.load (std::memory_order_acquire)) return eTorrentStatusSeeding;
		// Local hashing is not downloading: report it so a client can show
		// that availability is being re-established rather than fetched.
		if (m_LocalVerificationActive.load (std::memory_order_acquire)) return eTorrentStatusVerifyingLocalData;
		return eTorrentStatusDownloading;
	}

	bool Torrent::AddConnection (std::shared_ptr<PeerConnection> conn, size_t pending)
	{
		if (!conn) return false;
		auto remoteIdentHash = conn->GetRemoteIdentHash ();
		if (!remoteIdentHash) return false;
		std::erase_if (m_Connections, [] (const auto & entry) { return entry.second.expired (); });
		if (m_Connections.contains (*remoteIdentHash)) return false;
		const auto limit = PeerLimit ();
		// A reduction leaves existing peers alone. New admissions
		// wait until natural departures have restored headroom.
		if (pending >= limit || m_Connections.size () > limit - pending) return false;
		if (!HasConnectionRoom (pending))
		{
			// The per-torrent limit is a hard bound. An authenticated peer may
			// rotate one idle connection, but a transferring or interested
			// peer is never evicted and an attempt to exceed the limit while
			// no idle peer exists is simply refused.
			if (!EvictIdleConnection ())
			{
				LogPrint (eLogDebug, "Torrents: Connection limit ", limit, " reached");
				return false;
			}
		}
		return m_Connections.emplace (*remoteIdentHash, conn).second;
	}

	bool Torrent::EvictIdleConnection ()
	{
		for (const auto & conn : GetConnections ())
		{
			// Idle means established, choked in both directions and not
			// interested either way. Retire the slot before Close() posts
			// teardown, so a burst cannot rotate the same victim repeatedly
			// and exceed the cap while those callbacks are still pending.
			if (!conn || !conn->IsEstablishedAndIdle ()) continue;
			const auto remoteIdentHash = conn->GetRemoteIdentHash ();
			if (!remoteIdentHash || !RetirePeerConnection (m_Connections, *remoteIdentHash, conn)) continue;
			LogPrint (eLogDebug, "Torrents: Rotating an idle peer of ", m_Name, " to respect the connection limit");
			conn->Close ();
			return true;
		}
		return false;
	}

	void Torrent::RemoveConnection (std::shared_ptr<PeerConnection> conn)
	{
		if (!conn) return;
		auto remoteIdentHash = conn->GetRemoteIdentHash ();
		if (!remoteIdentHash) return;
		RetirePeerConnection (m_Connections, *remoteIdentHash, conn);
		RefreshUploadSlots ();
	}

	std::list<std::shared_ptr<PeerConnection>> Torrent::GetConnections ()
	{
		std::list<std::shared_ptr<PeerConnection>> ret;
		auto it = m_Connections.begin ();
		while (it != m_Connections.end ())
		{
			auto conn = it->second.lock ();
			if (conn)
			{
				ret.emplace_back (conn);
				it++;
			}
			else
				it = m_Connections.erase (it);
		}
		return ret;
	}

	void Torrent::RefreshUploadSlots (uint64_t now)
	try
	{
		// Stream submission can fail synchronously. Avoid nested policy
		// application if its teardown removes a connection during a pass.
		if (m_RefreshingUploadSlots) return;
		m_RefreshingUploadSlots = true;
		const auto resetRefresh = i2p::modern::ScopeExit ([this] { m_RefreshingUploadSlots = false; });
		auto connections = GetConnections ();
		if (m_IsStopped || IsRemoved () || !IsValid ())
			m_UploadSlots.Reset ();
		else
		{
			std::vector<UploadSlotPolicy::Peer> eligible;
			eligible.reserve (connections.size ());
			for (const auto & connection : connections)
			{
				if (!connection->IsUploadSlotCandidate ()) continue;
				if (const auto ident = connection->GetRemoteIdentHash ()) eligible.push_back (*ident);
			}
			m_UploadSlots.Update (eligible, now ? now : i2p::util::GetMonotonicSeconds ());
		}
		auto selected = [this] (const std::shared_ptr<PeerConnection> & connection)
		{
			const auto ident = connection->GetRemoteIdentHash ();
			return ident && connection->IsUploadSlotCandidate () && m_UploadSlots.Selected (*ident);
		};
		// Revoke before granting: rotating cohorts must never temporarily
		// exceed the eight-slot bound. Submitted wire frames may finish.
		for (const auto & connection : connections)
			if (!selected (connection)) connection->SetUploadAllowed (false);
		for (const auto & connection : connections)
			if (selected (connection)) connection->SetUploadAllowed (true);
	}
	catch (...)
	{
		// Snapshot/policy allocation can fail before any old grant is
		// revoked. Fail closed without allocating another snapshot. Close
		// publishes upload revocation before posting teardown; post() never
		// removes a registry entry inline, so this iteration stays valid.
		m_UploadSlots.Reset ();
		for (const auto & entry : m_Connections)
		{
			if (auto connection = entry.second.lock ())
			{
				connection->m_IsRemoteChoked = true;
				connection->m_UploadDispatchFailed.store (true, std::memory_order_release);
				try
				{
					connection->Close ();
				}
				catch (...)
				{
					// Admission is already revoked if posting fails. The next
					// service turn retries close; retain the original failure.
				}
			}
		}
		throw;
	}

	bool Torrent::IsConnectedToPeer (const i2p::data::IdentHash & peer)
	{
		auto it = m_Connections.find (peer);
		if (it != m_Connections.end ())
		{
			if (!it->second.expired ()) return true;
			m_Connections.erase (it);
		}
		return false;
	}

	//------------------------------
	// Peer-candidate table (service thread only)
	//------------------------------

	void Torrent::ConfigureLayeredBudgets (const LayeredTransferLimits & limits)
	{
		m_LayeredDownloadBudget.Configure (limits.torrentDownloadKiB);
		m_LayeredUploadBudget.Configure (limits.torrentUploadKiB);
		m_ConfiguredDownloadRate = static_cast<uint64_t> (limits.torrentDownloadKiB) * 1024;
	}

	void Torrent::ResetLayeredBudgets ()
	{
		m_LayeredDownloadBudget.Reset ();
		m_LayeredUploadBudget.Reset ();
	}

	void Torrent::RefillLayeredBudgets (uint64_t now)
	{
		m_LayeredDownloadBudget.Refill (now);
		m_LayeredUploadBudget.Refill (now);
	}

	void Torrent::SetStopped (bool stopped)
	{
		// Administrative resume cannot repair failed identity
		// generation or a rejected metadata or payload location.
		if (!HasPeerID () || GetError () == eTorrentErrorMalformedMetaInfo || GetError () == eTorrentErrorLocation)
			stopped = true;
		m_IsStopped = stopped;
		// A stopped torrent refuses dials, so remembered candidates would
		// only accumulate and survive into the next start.
		if (stopped)
		{
			ResetLayeredBudgets ();
			ClearPeerCandidates ();
			m_MetadataDownload.Reset ();
			for (auto & piece : m_Pieces)
			{
				piece.ClearAllRequests ();
				piece.ReleaseData ();
			}
		}
		RefreshUploadSlots ();
	}

	void Torrent::MarkRemoved ()
	{
		m_Removed.store (true, std::memory_order_release);
		EndLocalVerification ();
		ClearPeerCandidates ();
	}

	PeerCandidate * Torrent::FindPeerCandidate (const i2p::data::IdentHash & peer)
	{
		for (auto & candidate : m_PeerCandidates)
			if (candidate.ident == peer) return &candidate;
		return nullptr;
	}

	void Torrent::RemovePeerCandidate (const i2p::data::IdentHash & peer)
	{
		for (auto it = m_PeerCandidates.begin (); it != m_PeerCandidates.end (); ++it)
		{
			if (it->ident != peer) continue;
			m_PeerCandidates.erase (it);
			return;
		}
	}

	bool Torrent::EvictPeerCandidate ()
	{
		if (m_PeerCandidates.empty ()) return false;
		size_t victim = 0;
		for (size_t i = 1; i < m_PeerCandidates.size (); ++i)
		{
			const auto & candidate = m_PeerCandidates[i];
			const auto & current = m_PeerCandidates[victim];
			const bool candidateDead = candidate.failures >= PEER_CANDIDATE_MAX_FAILURES;
			const bool currentDead = current.failures >= PEER_CANDIDATE_MAX_FAILURES;
			if (candidateDead != currentDead)
			{
				// A permanently failed entry is worthless; drop it first.
				if (candidateDead) victim = i;
				continue;
			}
			if (candidate.added != current.added)
			{
				if (candidate.added < current.added) victim = i; // oldest first
				continue;
			}
			// Deterministic tie-break so eviction never depends on insertion
			// order of equal-age entries from two different messages.
			if (candidate.ident < current.ident) victim = i;
		}
		m_PeerCandidates.erase (m_PeerCandidates.begin () + victim);
		return true;
	}

	bool Torrent::IsPeerConnected (const i2p::data::IdentHash & peer) const
	{
		// const view: never erases an expired entry (the caller may be a
		// const query) and never takes a lock, because the table and the
		// connection map are both service-thread state.
		auto it = m_Connections.find (peer);
		return it != m_Connections.end () && !it->second.expired ();
	}

	bool Torrent::AddPeerCandidate (const i2p::data::IdentHash & peer, PeerConnectionOrigin origin, uint64_t nowSeconds)
	{
		// A zero hash is not a destination; a private swarm must never keep
		// peer-supplied candidates; a stopped/removed torrent has no dials.
		if (peer.IsZero () || !nowSeconds || m_IsStopped || IsRemoved () || m_IsPrivate) return false;
		if (IsPeerConnected (peer)) return false;
		// An existing entry keeps its origin, age and failure history: a
		// re-advertisement must not refresh a candidate's TTL or reset its
		// backoff.
		if (FindPeerCandidate (peer)) return false;
		if (m_PeerCandidates.size () >= MAX_PEER_CANDIDATES)
		{
			ExpirePeerCandidates (nowSeconds);
			if (m_PeerCandidates.size () >= MAX_PEER_CANDIDATES && !EvictPeerCandidate ()) return false;
		}
		m_PeerCandidates.push_back (PeerCandidate { peer, origin, nowSeconds, 0, 0 });
		return true;
	}

	bool Torrent::AdmitPeerCandidates (PeerConnectionOrigin origin, size_t count, uint64_t nowSeconds)
	{
		if (!count) return true;
		PeerCandidateWindow * window = nullptr;
		if (origin == ePeerConnectionOriginPEX)
			window = &m_PexCandidateWindow;
		else if (origin == ePeerConnectionOriginDHT)
			window = &m_DhtCandidateWindow;
		// Tracker and incoming peers are not peer-supplied gossip candidates
		// and do not consume a window.
		if (!window) return true;
		if (!nowSeconds || count > MAX_PEER_CANDIDATES_PER_WINDOW) return false;
		// Fixed window: it restarts exactly at start + PEER_CANDIDATE_WINDOW.
		// A backwards clock does not restart it (that would hand out a second
		// full budget) and the comparison cannot wrap.
		if (!window->start || nowSeconds >= window->start + PEER_CANDIDATE_WINDOW)
		{
			window->start = nowSeconds;
			window->admitted = 0;
		}
		if (count > MAX_PEER_CANDIDATES_PER_WINDOW - window->admitted) return false;
		window->admitted += count;
		return true;
	}

	std::vector<i2p::data::IdentHash> Torrent::GetPeerCandidatesToConnect (uint64_t nowSeconds, size_t max) const
	{
		std::vector<i2p::data::IdentHash> candidates;
		// A private, stopped or removed torrent never dials an
		// unauthenticated peer-offered destination, even if a caller asks for
		// candidates.
		if (!max || m_IsStopped || IsRemoved () || m_IsPrivate) return candidates;
		candidates.reserve (std::min (max, m_PeerCandidates.size ()));
		for (const auto & candidate : m_PeerCandidates)
		{
			if (candidates.size () >= max) break;
			if (IsPeerConnected (candidate.ident)) continue;
			if (!PeerCandidatePolicy::IsUsable (
					candidate.added, candidate.lastAttempt, candidate.failures, nowSeconds, candidate.origin))
				continue;
			candidates.push_back (candidate.ident);
		}
		return candidates;
	}

	void Torrent::MarkPeerCandidateAttempt (const i2p::data::IdentHash & peer, uint64_t nowSeconds)
	{
		if (auto candidate = FindPeerCandidate (peer)) candidate->lastAttempt = nowSeconds;
	}

	void Torrent::MarkPeerCandidateConnected (const i2p::data::IdentHash & peer)
	{
		// The connection table owns the peer from now on. Keeping a pending
		// candidate would hold a table slot while connected and would make
		// the peer dialable again only after its backoff once the connection
		// closes.
		RemovePeerCandidate (peer);
	}

	void Torrent::MarkPeerCandidateFailed (const i2p::data::IdentHash & peer, uint64_t nowSeconds)
	{
		auto candidate = FindPeerCandidate (peer);
		if (!candidate) return;
		if (candidate->failures < PEER_CANDIDATE_MAX_FAILURES) ++candidate->failures;
		candidate->lastAttempt = nowSeconds;
		// The entry is kept after the budget is spent: a re-advertisement
		// must not reset the failure history. It is never dialable again and
		// is dropped by expiration or eviction.
	}

	void Torrent::ExpirePeerCandidates (uint64_t nowSeconds)
	{
		for (auto it = m_PeerCandidates.begin (); it != m_PeerCandidates.end ();)
		{
			// A backwards clock never expires anything: `now - added` cannot
			// wrap into a fresh lifetime and a regression must not destroy the
			// table.
			const bool expired = !it->added
				|| (nowSeconds >= it->added && nowSeconds - it->added >= PeerCandidatePolicy::Ttl (it->origin));
			const bool dead = it->failures >= PEER_CANDIDATE_MAX_FAILURES;
			if (expired || dead)
				it = m_PeerCandidates.erase (it);
			else
				++it;
		}
	}

	PeerConnectionOrigin Torrent::GetPeerCandidateOrigin (const i2p::data::IdentHash & peer) const
	{
		for (const auto & candidate : m_PeerCandidates)
			if (candidate.ident == peer) return candidate.origin;
		return ePeerConnectionOriginPEX;
	}

	void Torrent::ClearPeerCandidates ()
	{
		m_PeerCandidates.clear ();
		// The admission windows belong to the same state: a stopped/removed
		// torrent starts with a full budget again.
		m_PexCandidateWindow = { };
		m_DhtCandidateWindow = { };
	}

	uint64_t Torrent::GetDownloadRate ()
	{
		uint64_t downloadRate = 0;
		auto conns = GetConnections ();
		for (auto it : conns) downloadRate += it->GetDownloadRate ();
		return downloadRate;
	}

	uint64_t Torrent::GetUploadRate ()
	{
		uint64_t uploadRate = 0;
		auto conns = GetConnections ();
		for (auto it : conns) uploadRate += it->GetUploadRate ();
		return uploadRate;
	}

	int Torrent::GetNumDownloadingFromPeers ()
	{
		int numDownloadingFromPeers = 0;
		auto conns = GetConnections ();
		for (auto it : conns)
			if (it->IsDownloading ()) numDownloadingFromPeers++;
		return numDownloadingFromPeers;
	}

	int Torrent::GetNumUploadingToPeers ()
	{
		int numUploadingToPeers = 0;
		auto conns = GetConnections ();
		for (auto it : conns)
			if (it->IsUploading ()) numUploadingToPeers++;
		return numUploadingToPeers;
	}

	PeerConnection::PeerConnection (
		std::shared_ptr<i2p::client::I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream)
		: i2p::client::I2PServiceHandler (owner)
		, m_Stream (stream)
		, m_Origin (ePeerConnectionOriginIncoming)
		, m_ReceiveBufferOffset (0)
		, m_NextMsgLength (0)
		, m_MaxNumRequests (MIN_NUM_REQUESTS)
		, m_RequestPipeline (MIN_NUM_REQUESTS)
		, m_IsHandshakeSent (false)
		, m_IsEstablished (false)
		, m_IsChoked (true)
		, m_IsRemoteChoked (true)
		, m_IsInterested (false)
		, m_IsRemoteInterested (false)
		, m_LastReceiveTime (0)
		, m_LastSendTime (0)
		, m_NumRequests (0)
		, m_NumPieces (0)
		, m_RemoteMsgIDUtMetadata (0)
		, m_RemoteMsgIDI2PPEX (0)
		, m_RemoteMsgIDI2PDHT (0)
		, m_RemoteMetadataSize (0)
		, m_IsFast (false)
		, m_SuggestedPieceIndex (-1)
		, m_Downloaded (0)
		, m_Uploaded (0)
	{
		ResetStats ();
	}

	PeerConnection::PeerConnection (std::shared_ptr<i2p::client::I2PService> owner,
		std::shared_ptr<i2p::stream::Stream> stream, std::shared_ptr<Torrent> torrent, PeerConnectionOrigin origin)
		: PeerConnection (owner, stream)
	{
		m_Torrent = torrent;
		m_Origin = origin;
	}

	PeerConnection::~PeerConnection () { }

	void PeerConnection::Terminate ()
	{
		if (Kill ()) return;
		ResetLayeredBudgets ();
		m_RequestPipeline.Reset ();
		m_IsEstablished = false;
		m_UploadClosing.store (true, std::memory_order_release);
		m_UploadLoads.Close ();
		m_IncomingRequestsQueue.clear ();
		if (m_Torrent)
		{
			m_Torrent->GetMetadataDownload ().Release (m_MetadataOwner);
			ReleaseOutgoingRequests ();
			m_Torrent->RemoveConnection (shared_from_this ());
		}
		if (m_Stream)
		{
			if (m_Stream->GetStatus () != i2p::stream::eStreamStatusTerminated) m_Stream->Close ();
			m_Stream = nullptr;
		}
		if (m_HandshakeReceiveTimer)
		{
			m_HandshakeReceiveTimer->cancel ();
			m_HandshakeReceiveTimer = nullptr;
		}
		Done (shared_from_this ());
	}

	void PeerConnection::ConfigureLayeredBudgets (const LayeredTransferLimits & limits)
	{
		m_LayeredDownloadBudget.Configure (limits.peerDownloadKiB);
		m_LayeredUploadBudget.Configure (limits.peerUploadKiB);
		m_ConfiguredDownloadRate = static_cast<uint64_t> (limits.peerDownloadKiB) * 1024;
	}

	void PeerConnection::ResetLayeredBudgets ()
	{
		m_LayeredDownloadBudget.Reset ();
		m_LayeredUploadBudget.Reset ();
	}

	void PeerConnection::RefillLayeredBudgets (uint64_t now)
	{
		m_LayeredDownloadBudget.Refill (now);
		m_LayeredUploadBudget.Refill (now);
	}

	void PeerConnection::ResetStats ()
	{
		m_DownloadRate = 0;
		m_UploadRate = 0;
		m_LastBlockDownloadTimestamp = 0;
		m_LastBlockUploadTimestamp = 0;
	}

	void PeerConnection::TorrentComplete ()
	{
		if (!m_Torrent) return;
		// A peer that never sent a bitfield is not a seed: an empty bitfield
		// is `.all()` as well, so the flag decides instead of the bitset.
		if (IsRemoteSeed ())
		{
			Close ();
			return;
		}
		ResetStats ();
		ReleaseOutgoingRequests (true);
		m_RequestPipeline.Reset ();
		m_LastRequestedPiece = { };
		if (m_IsInterested)
		{
			m_IsInterested = false;
			SendNotinterestedMsg ();
		}
	}

	void PeerConnection::ScheduleHandshakeReceiveTimer ()
	{
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel)
		{
			Terminate ();
			return;
		}
		if (m_HandshakeReceiveTimer)
			m_HandshakeReceiveTimer->cancel ();
		else
			m_HandshakeReceiveTimer = std::make_unique<boost::asio::steady_timer> (tunnel->GetService ());
		m_HandshakeReceiveTimer->expires_after (std::chrono::seconds (HANDSHAKE_RECEIVE_TIMEOUT));
		m_HandshakeReceiveTimer->async_wait (
			[s = shared_from_this ()] (const boost::system::error_code & ecode)
			{
				if (ecode != boost::asio::error::operation_aborted)
				{
					LogPrint (
						eLogInfo, "Torrents: Handshake was not received after ", HANDSHAKE_RECEIVE_TIMEOUT, " seconds");
					s->Terminate ();
				}
				else
					s->m_HandshakeReceiveTimer = nullptr;
			});
	}

	std::shared_ptr<TorrentsTunnel> PeerConnection::GetTorrentsTunnel () const
	{
		return std::static_pointer_cast<TorrentsTunnel> (GetOwner ());
	}

	bool PeerConnection::IsPieceAvailable (size_t ind) const
	{
		if (ind >= m_RemoteBitfield.size ()) return false;
		return m_RemoteBitfield.test (ind);
	}

	bool PeerConnection::CanWriteToStream () const
	{
		if (!m_Stream || m_UploadClosing.load (std::memory_order_acquire)) return false;
		const auto status = m_Stream->GetStatus ();
		return status == i2p::stream::eStreamStatusNew || status == i2p::stream::eStreamStatusOpen;
	}

	bool PeerConnection::CanSendMessage () const
	{
		// A streamless fixture can capture encoded messages. A real
		// stream's shutdown always takes precedence over interception.
		if (m_Stream) return CanWriteToStream ();
		return m_WriteObserverForTesting && !m_UploadClosing.load (std::memory_order_acquire);
	}

	void PeerConnection::WriteToStream (const uint8_t * buf, size_t len)
	{
		if (!CanSendMessage ()) return;
		if (m_WriteObserverForTesting)
		{
			m_WriteObserverForTesting ({ buf, len });
			m_LastSendTime = i2p::util::GetMonotonicSeconds ();
			return;
		}
		LogPrint (eLogDebug, "Torrents: Sending ", len, " bytes");
		m_Stream->AsyncSend (buf, len,
			[s = shared_from_this ()] (const boost::system::error_code & ecode, size_t)
			{
				// A FIN or RESET also cancels outstanding writes. Let the
				// receive loop drain the peer's last frames before teardown.
				if (ecode && s->CanWriteToStream ()) s->Terminate ();
			});
		m_LastSendTime = i2p::util::GetMonotonicSeconds ();
	}

	void PeerConnection::Connect ()
	{
		m_RequestPipeline.Reset ();
		auto tunnel = GetTorrentsTunnel ();
		if (m_Torrent && tunnel && m_Torrent->AddConnection (shared_from_this (), tunnel->PendingFor (*m_Torrent)))
		{
			SendHandshakeMsg ();
			ScheduleHandshakeReceiveTimer ();
			StreamReceive ();
		}
		else
		{
			if (const auto ident = GetRemoteIdentHash ())
				LogPrint (eLogWarning, "Torrents: Connection with peer ", i2p::data::GetIdentHashAbbreviation (*ident),
					" already exists");
			else
				LogPrint (eLogWarning, "Torrents: Refusing a connection without a remote identity");
			Terminate ();
			return;
		}
	}

	void PeerConnection::ReceiveHandshake ()
	{
		const auto identity = m_Stream ? m_Stream->GetRemoteIdentity () : nullptr;
		LogPrint (eLogDebug, "Torrents: Incoming connection from ",
			identity ? (identity->GetIdentHash ().ToBase32 () + ".b32.i2p") : std::string { });
		ScheduleHandshakeReceiveTimer ();
		StreamReceive ();
	}

	void PeerConnection::Close ()
	{
		// StopTorrent queues teardown, but reads and disk work stop now.
		// The leaf ledger is synchronized even for an external caller.
		m_UploadClosing.store (true, std::memory_order_release);
		m_UploadLoads.Close ();
		// Once the owner has expired, its handler retirement owns teardown.
		// Never call Terminate inline from a foreign thread.
		if (auto tunnel = GetTorrentsTunnel ())
			boost::asio::post (tunnel->GetService (), [s = shared_from_this ()] () { s->Terminate (); });
	}

	void PeerConnection::CheckKeepAlive (uint64_t ts)
	{
		if (m_UploadClosing.load (std::memory_order_acquire)) return;
		if (m_UploadDispatchFailed.load (std::memory_order_acquire))
		{
			Close ();
			return;
		}
		if (m_IsEstablished)
		{
			if (CanWriteToStream ())
			{
				if (m_Torrent && !m_Torrent->IsValid ()) RequestUtMetadata ();
				RequestComments ();
				// NotifyPEXPeers enforces private swarm and announcement limits.
				if (m_RemoteMsgIDI2PPEX && ts > m_LastPEXTime + PEER_PEX_SEND_INTERVAL) NotifyPEXPeers ();
			}
			// Java PeerCheckerTask disconnects when max(lastSent,
			// lastRcvd) silence exceeds MAX_SEED_INACTIVE for a seed we do
			// not want, otherwise MAX_INACTIVE.
			if (IsPeerInactive (
					ts, m_LastSendTime, m_LastReceiveTime, PeerInactiveTimeout (IsRemoteSeed (), m_IsInterested)))
			{
				LogPrint (eLogInfo, "Torrent: Peer timeout expired");
				Close (); // Terminate shouldn't be called from IterateHandler directly
			}
			else if (CanWriteToStream ())
			{
				// Per-request deadline. It fires well before the blanket
				// release below, so a peer that keeps sending keep-alives (or
				// other blocks) can no longer pin a stalled block forever.
				ReleaseExpiredOutgoingRequests (ts);
				if (m_RequestRetirementTimedOut)
				{
					Close ();
					return;
				}
				// Other peers can finish our last wanted piece while this
				// connection is choked or still exchanges keep-alives.
				RefreshInterest ();
				if (ts > m_LastSendTime + PEER_KEEP_SEND_INTERVAL)
				{
					ReleaseOutgoingRequests (true); // cancel the old wire requests
					RefreshInterest ();
					bool requested = false;
					if (m_IsInterested && !m_Torrent->IsComplete ())
					{
						// try to request if we still have blocks to request
						if (!m_IsChoked) requested = RequestNextBlocks ();
					}
					if (!requested)
					{
						// send keep-alive
						uint32_t len = 0;
						WriteToStream ((const uint8_t *)&len, 4);
						m_LastSendTime = ts;
					}
				}
			}
		}
	}

	void PeerConnection::StreamReceive ()
	{
		if (!m_Stream || m_UploadClosing.load (std::memory_order_acquire)) return;
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || tunnel->m_Stopping || m_ReceiveBufferOffset >= sizeof (m_ReceiveBuffer))
		{
			Terminate ();
			return;
		}
		// AsyncReceive drains queued bytes on the destination executor
		// before reporting EOF or RESET. Keep the peer's buffer alive for
		// each read, including the last partial frame after a remote FIN.
		const auto available = sizeof (m_ReceiveBuffer) - m_ReceiveBufferOffset;
		m_Stream->AsyncReceive (boost::asio::buffer (m_ReceiveBuffer + m_ReceiveBufferOffset, available),
			std::bind (&PeerConnection::HandleStreamReceive, shared_from_this (), std::placeholders::_1,
				std::placeholders::_2),
			PEER_CONNECTION_MAX_IDLE,
			m_NextMsgLength > m_ReceiveBufferOffset ? m_NextMsgLength - m_ReceiveBufferOffset : 0);
	}

	void PeerConnection::HandleStreamReceive (const boost::system::error_code & ecode, size_t bytes_transferred)
	{
		if (!m_Stream) return;
		// Close() can revoke this metadata-era peer before its queued
		// termination runs. Discard any final read from the old session.
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || tunnel->m_Stopping || m_UploadClosing.load (std::memory_order_acquire)
			|| ecode == boost::asio::error::operation_aborted || m_ReceiveBufferOffset > sizeof (m_ReceiveBuffer)
			|| bytes_transferred > sizeof (m_ReceiveBuffer) - m_ReceiveBufferOffset)
		{
			Terminate ();
			return;
		}
		if (!bytes_transferred)
		{
			// A timeout racing a remote close may still leave queued data.
			if (ecode == boost::asio::error::timed_out && m_Stream->GetStatus () != i2p::stream::eStreamStatusNew)
				StreamReceive ();
			else
				Terminate ();
			return;
		}
		LogPrint (eLogDebug, "Torrents: Received ", bytes_transferred, " bytes");
		m_ReceiveBufferOffset += bytes_transferred;
		HandleReceived ();
		StreamReceive ();
	}

	void PeerConnection::HandleReceived ()
	{
		m_LastReceiveTime = i2p::util::GetMonotonicSeconds ();
		if (m_NextMsgLength > 0 && m_ReceiveBufferOffset < m_NextMsgLength) return; // not enough received
		size_t offset = 0;
		// A handler may call Close() and defer Terminate(). No later
		// message in this read belongs to a live peer in that case.
		while (m_Stream && !m_UploadClosing.load (std::memory_order_acquire))
		{
			const auto len = HandleNextMsg (offset);
			if (!len) break;
			offset += len;
		}

		if (offset)
		{
			if (offset < m_ReceiveBufferOffset)
			{
				// move remaining data
				m_ReceiveBufferOffset -= offset;
				memmove (m_ReceiveBuffer, m_ReceiveBuffer + offset, m_ReceiveBufferOffset);
			}
			else
			{
				m_ReceiveBufferOffset = 0;
				m_NextMsgLength = 0;
			}
		}
	}

	void PeerConnection::RejectMalformedPeer ()
	{
		// Attribute only a complete invalid protocol header or
		// fixed-width BEP 3/6 message. Transport errors, local
		// buffer limits and mixed-piece failures never count.
		if (m_Origin == ePeerConnectionOriginIncoming)
			if (auto tunnel = GetTorrentsTunnel (); tunnel && !tunnel->m_Stopping)
				if (auto peer = GetRemoteIdentHash ())
					tunnel->m_ProtocolBackoff.Record (*peer, i2p::util::GetMonotonicSeconds ());
		Terminate ();
	}

	size_t PeerConnection::HandleNextMsg (size_t offset)
	{
		if (offset >= m_ReceiveBufferOffset)
		{
			if (offset > m_ReceiveBufferOffset)
				LogPrint (eLogError, "Torrents: Start of message ", offset, " is beyond received buffer ",
					m_ReceiveBufferOffset);
			return 0;
		}
		if (!m_IsEstablished) return HandleHandshakeMsg ();
		// regular messages
		size_t len = m_ReceiveBufferOffset - offset;
		if (len < 4)
		{
			m_NextMsgLength = 0;
			return 0;
		}
		uint32_t msgLen = bufbe32toh (m_ReceiveBuffer + offset);
		// Reject the frame before storing m_NextMsgLength. Checking the
		// payload alone accepted 65535, whose 4-byte prefix does not fit in
		// the receive buffer and left the connection waiting for bytes that
		// could never arrive.
		if (!IsPeerMessageLengthAllowed (msgLen))
		{
			LogPrint (eLogError, "Torrents: Unexpected received message length ", msgLen);
			m_ReceiveBufferOffset = 0;
			m_NextMsgLength = 0;
			Terminate ();
			return 0;
		}
		if (len < (size_t)msgLen + 4)
		{
			m_NextMsgLength = (size_t)msgLen + 4;
			return 0;
		}
		offset += 4;
		if (msgLen >= 1)
		{
			// A dialed peer and an inbound peer have the same framing
			// obligations. Only inbound faults affect admission backoff.
			const auto type = m_ReceiveBuffer[offset];
			uint32_t expected = 0;
			switch (type)
			{
			case eMessageTypeChoke:
			case eMessageTypeUnchoke:
			case eMessageTypeInterested:
			case eMessageTypeNotInterested:
			case eMessageTypeHaveAll:
			case eMessageTypeHaveNone: expected = 1; break;
			case eMessageTypeHave:
			case eMessageTypeSuggestPiece:
			case eMessageTypeAllowedFast: expected = 5; break;
			case eMessageTypePort: expected = 3; break;
			case eMessageTypeRequest:
			case eMessageTypeCancel:
			case eMessageTypeRejectRequest: expected = 13; break;
			default: break;
			}
			if (expected && expected != msgLen)
			{
				RejectMalformedPeer ();
				return 0;
			}
			// BEP 6 assigns consecutive opcodes 13..17. Reject all five
			// before they can change availability or request ownership.
			if (!m_IsFast && type >= eMessageTypeSuggestPiece && type <= eMessageTypeAllowedFast)
			{
				Terminate ();
				return 0;
			}
			LogPrint (eLogDebug, "Torrents: Received msg type ", (int)type, " len ", msgLen);
			switch (type)
			{
			case eMessageTypeRequest: HandleRequestMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeCancel: HandleCancelMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypePiece: HandlePieceMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeChoke: HandleChokeMsg (); break;
			case eMessageTypeUnchoke:
				m_IsChoked = false;
				AdvanceRequestPipeline (0);
				RequestNextBlocksInternal (false, 0);
				break;
			case eMessageTypeInterested:
				m_IsRemoteInterested = true;
				if (m_Torrent) m_Torrent->RefreshUploadSlots ();
				break;
			case eMessageTypeNotInterested:
				m_IsRemoteInterested = false;
				m_UploadRate = 0;
				m_LastBlockUploadTimestamp = 0;
				if (m_Torrent) m_Torrent->RefreshUploadSlots ();
				break;
			case eMessageTypeHave: HandleHaveMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeBitfield: HandleBitfieldMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeHaveAll: HandleHaveAllMsg (); break;
			case eMessageTypeHaveNone: HandleHaveNoneMsg (); break;
			case eMessageTypeExtended:
				if (m_ExtensionsNegotiated) HandleExtendedMsg (m_ReceiveBuffer + offset + 1, msgLen - 1);
				break;
			case eMessageTypeSuggestPiece: HandleSuggestPieceMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypePort: HandlePortMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeRejectRequest: HandleRejectRequestMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			case eMessageTypeAllowedFast: HandleAllowedFastMsg (m_ReceiveBuffer + offset + 1, msgLen - 1); break;
			default:
				LogPrint (eLogWarning, "Torrents: Unexpected message type ", (int)m_ReceiveBuffer[offset], ". Ignored");
			};
		}
		else
			LogPrint (eLogInfo, "Torrents: Keep-alive received");
		return msgLen + 4;
	}

	size_t PeerConnection::HandleHandshakeMsg ()
	{
		LogPrint (eLogDebug, "Torrents: Handshake received");
		if (!m_Stream || m_ReceiveBufferOffset < HANDSHAKE_MSG_LENGTH) return 0;
		if (m_HandshakeReceiveTimer)
		{
			m_HandshakeReceiveTimer->cancel ();
			m_HandshakeReceiveTimer = nullptr;
		}
		if (m_ReceiveBuffer[0] != 19
			|| std::string_view ((const char *)(m_ReceiveBuffer + 1), 19) != "BitTorrent protocol")
		{
			LogPrint (eLogError, "Torrents: Unexpected handshake protocol string");
			RejectMalformedPeer ();
			return 0;
		}
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || tunnel->m_Stopping || m_UploadClosing.load (std::memory_order_acquire))
		{
			Terminate ();
			return 0;
		}
		{
			Torrent::InfoHash infoHash;
			memcpy (infoHash.data (), m_ReceiveBuffer + 28, 20);
			auto torrent = tunnel->FindTorrent (infoHash);
			if (!torrent)
			{
				std::string hexHash;
				boost::algorithm::hex (infoHash.begin (), infoHash.end (), std::back_inserter (hexHash));
				LogPrint (eLogWarning, "Torrents: Torrent with InfoHash ", hexHash, " not found");
				Terminate ();
				return 0;
			}
			if (torrent->IsStopped () || torrent->IsRemoved ())
			{
				LogPrint (eLogInfo, "Torrents: Torrent ", torrent->GetName (), " is stopped");
				Terminate ();
				return 0;
			}
			// I2PSnark rejects its own peer ID. Check before admission so
			// a loopback connection cannot rotate an idle peer out.
			memcpy (m_RemotePeerID.data (), m_ReceiveBuffer + 48, m_RemotePeerID.size ());
			if (m_RemotePeerID == torrent->GetPeerID ())
			{
				Terminate ();
				return 0;
			}
			if (m_Torrent)
			{
				// Removing and re-adding the same info hash cannot transfer
				// an outstanding dial to the replacement torrent.
				if (m_Torrent != torrent || m_Torrent->GetInfoHash () != infoHash)
				{
					LogPrint (eLogWarning, "Torrents: Peer handshake no longer matches the dialed torrent");
					Terminate ();
					return 0;
				}
			}
			else
			{
				// incoming
				if (torrent->AddConnection (shared_from_this (), tunnel->PendingFor (*torrent)))
					m_Torrent = torrent;
				else
				{
					if (const auto ident = GetRemoteIdentHash ())
						LogPrint (eLogWarning, "Torrents: Incoming connection with peer ",
							i2p::data::GetIdentHashAbbreviation (*ident), " already exists");
					else
						LogPrint (eLogWarning, "Torrents: Rejecting an incoming peer without a remote identity");
					Terminate ();
					return 0;
				}
			}
		}
		// respond with handshake if incoming
		if (!m_IsHandshakeSent) SendHandshakeMsg ();
		if (!m_IsHandshakeSent || !m_Stream)
		{
			Terminate ();
			return 0;
		}
		// BEP10
		m_ExtensionsNegotiated = (m_ReceiveBuffer[20 + 5] & 0x10) != 0;
		if (m_ExtensionsNegotiated)
			SendExtendedMsg (); // extended handshake if peer supports BEP10
		else if (!m_Torrent->IsValid ()) // we are magnet without info
		{
			LogPrint (eLogInfo, "Torrents: Magnet doesn't have info yet, but BEP10 is not supported by this peer");
			Terminate ();
			return 0;
		}
		if (!m_Stream) return 0;
		m_IsFast = m_FastAdvertised && (m_ReceiveBuffer[20 + 7] & 0x04) != 0;
		m_IsEstablished = true;
		// send bitfield, have all or have none
		auto [bitfield, have] = m_Torrent->CreateBitfield (BitfieldUse::Advertise);
		if (!have) // have none
		{
			if (m_IsFast) SendHaveNoneMsg ();
			// otherwise send nothing
		}
		else if (have && m_IsFast) // have all
			SendHaveAllMsg ();
		else
			SendBitfieldMsg (bitfield.data (), bitfield.size ());

		return HANDSHAKE_MSG_LENGTH;
	}

	void PeerConnection::SendHandshakeMsg ()
	{
		if (!m_Torrent || !m_Stream || !m_Torrent->HasPeerID ()) return;
		if (!CanWriteToStream ()) return;
		uint8_t buf[HANDSHAKE_MSG_LENGTH];
		buf[0] = 19;
		memcpy (buf + 1, "BitTorrent protocol", 19);
		memset (buf + 20, 0, 8); // reserved
		buf[20 + 5] |= 0x10; // bit 20 of reserved, BEP10
		// Like I2PSnark, withhold Fast until the piece count is known.
		// Otherwise a complete seed replies with HAVE_ALL during BEP 9
		// and a zero-piece availability decision can close our only source.
		m_FastAdvertised = m_Torrent->IsValid () && m_Torrent->GetNumPieces () != 0;
		if (m_FastAdvertised) buf[20 + 7] |= 0x04;
		memcpy (buf + 28, m_Torrent->GetInfoHash ().data (), 20);
		// Per-torrent random peer id; the tunnel-wide identity is never used.
		memcpy (buf + 48, m_Torrent->GetPeerID ().data (), 20);
		WriteToStream (buf, HANDSHAKE_MSG_LENGTH);
		m_IsHandshakeSent = true;
	}

	namespace
	{
		bool AllowsCommentOnlySeedConnection (
			const Torrent & torrent, uint8_t remoteCommentID, bool extendedHandshakeReceived)
		{
			if (!torrent.IsValid () || !torrent.IsComplete () || torrent.IsPrivate () || torrent.IsStopped ()
				|| torrent.IsRemoved () || !torrent.GetCommentStore ().IsEnabled ()
				|| torrent.GetCommentStore ().VisibleCount () >= MAX_COMMENT_COUNT)
				return false;
			// Wait for the BEP10 handshake before judging an unknown remote.
			return remoteCommentID != 0 || !extendedHandshakeReceived;
		}

	}

	void PeerConnection::HandleHaveMsg (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || len < 4) return;
		const uint32_t index = bufbe32toh (buf);
		const size_t numPieces = m_Torrent->GetNumPieces ();
		if (index >= numPieces) return;
		if (m_RemoteBitfield.size () != numPieces)
		{
			m_RemoteBitfield.resize (numPieces);
			m_RemoteBitfield.reset ();
		}
		m_RemoteBitfield.set (index);
		// HAVE establishes the peer's availability; a later BITFIELD or
		// HAVE_ALL/HAVE_NONE must not rewrite it (Java treats the peer
		// bitfield as initialized by the first HAVE).
		m_RemoteBitfieldReceived = true;
		RefreshInterest ();
		if (m_IsInterested && m_LastRequestedPiece.index < 0 && !m_IsChoked) RequestNextBlocks ();
	}

	void PeerConnection::SendHaveMsg (uint32_t index)
	{
		// The service may retire a piece after the disk queues its HAVE.
		if (m_IsEstablished && m_Torrent && index < m_Torrent->GetNumPieces ()
			&& m_Torrent->GetPiece (index).IncludeInBitfield (BitfieldUse::Advertise))
		{
			uint8_t buf[HAVE_MSG_PAYLOAD_LENGTH + 5];
			htobe32buf (buf, HAVE_MSG_PAYLOAD_LENGTH + 1); // length
			buf[4] = eMessageTypeHave; // msg ID
			htobe32buf (buf + 5, index);
			WriteToStream (buf, HAVE_MSG_PAYLOAD_LENGTH + 5);
		}
	}

	void PeerConnection::HandleBitfieldMsg (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || !buf) return;
		// Metadata-era peers reconnect after BEP 9 verification. Until
		// then there is no piece count against which to check a bitfield.
		// A wrong width must never consume the initial availability slot.
		const size_t numPieces = m_Torrent->GetNumPieces ();
		if (!numPieces || len != (numPieces + 7) / 8) return;
		if (m_RemoteBitfieldReceived)
		{
			// BEP 3 allows one bitfield right after the handshake; Java
			// ignores a second one instead of replacing availability.
			LogPrint (eLogDebug, "Torrents: Ignoring a repeated peer bitfield");
			return;
		}
		// A received bitfield (even an all-zero one) is authoritative: it is
		// the only signal that lets later `.all()` checks mean "remote is a
		// seed".
		m_RemoteBitfieldReceived = true;
		m_RemoteBitfield.resize (numPieces);
		m_RemoteBitfield.reset ();
		size_t idx = 0;
		for (size_t i = 0; i < len; i++) // bytes
		{
			uint8_t bit = 0x80;
			for (int j = 0; j < 8; j++)
			{
				if (idx >= numPieces) break;
				if (buf[i] & bit)
				{
					m_RemoteBitfield.set (idx);
				}
				bit >>= 1;
				idx++;
			}
		}
		RefreshInterest ();
		if (!m_IsInterested && IsRemoteSeed ()
			&& !AllowsCommentOnlySeedConnection (*m_Torrent, m_RemoteMsgIDComment, m_ExtendedHandshakeReceived))
			Terminate (); // we don't need this connection
	}

	void PeerConnection::SendBitfieldMsg (const uint8_t * bitfield, size_t bitfieldLen)
	{
		std::vector<uint8_t> sendBuffer (bitfieldLen + 5);
		htobe32buf (sendBuffer.data (), static_cast<uint32_t> (bitfieldLen + 1)); // length
		sendBuffer[4] = eMessageTypeBitfield; // msg ID
		memcpy (sendBuffer.data () + 5, bitfield, bitfieldLen);
		WriteToStream (sendBuffer.data (), sendBuffer.size ());
	}

	void PeerConnection::HandleHaveAllMsg ()
	{
		if (!m_Torrent || !m_Torrent->GetNumPieces ()) return;
		if (m_RemoteBitfieldReceived)
		{
			LogPrint (eLogDebug, "Torrents: Ignoring HAVE_ALL after the peer bitfield");
			return;
		}
		size_t numPieces = m_Torrent->GetNumPieces ();
		m_RemoteBitfield.resize (numPieces);
		m_RemoteBitfield.set ();
		m_RemoteBitfieldReceived = true;
		RefreshInterest ();
		if (!m_IsInterested
			&& !AllowsCommentOnlySeedConnection (*m_Torrent, m_RemoteMsgIDComment, m_ExtendedHandshakeReceived))
			Terminate (); // we don't need this connection
	}

	void PeerConnection::SendHaveAllMsg ()
	{
		uint8_t buf[HAVE_ALL_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeHaveAll;
		WriteToStream (buf, HAVE_ALL_MSG_LENGTH);
	}

	void PeerConnection::HandleHaveNoneMsg ()
	{
		if (!m_Torrent || !m_Torrent->GetNumPieces ()) return;
		if (m_RemoteBitfieldReceived)
		{
			LogPrint (eLogDebug, "Torrents: Ignoring HAVE_NONE after the peer bitfield");
			return;
		}
		size_t numPieces = m_Torrent->GetNumPieces ();
		m_RemoteBitfield.resize (numPieces);
		m_RemoteBitfield.reset ();
		m_RemoteBitfieldReceived = true;
		RefreshInterest ();
	}

	void PeerConnection::SendHaveNoneMsg ()
	{
		uint8_t buf[HAVE_NONE_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeHaveNone;
		WriteToStream (buf, HAVE_NONE_MSG_LENGTH);
	}

	void PeerConnection::SaveVerifiedPiece (std::shared_ptr<TorrentsTunnel> tunnel,
		const std::shared_ptr<Torrent> & owner, uint32_t index, std::shared_ptr<std::atomic<uint64_t>> sourceRetry)
	{
		const auto epoch = owner->GetPiece (index).GetBlockEpoch ();
		const std::weak_ptr<TorrentsTunnel> weakTunnel = tunnel;
		try
		{
			boost::asio::post (tunnel->GetDiskIOService (),
				[index, epoch, torrent = std::weak_ptr<Torrent> (owner), weakTunnel, infoHash = owner->GetInfoHash (),
					sourceRetry = std::move (sourceRetry)]
				{
					auto session = weakTunnel.lock ();
					auto current = torrent.lock ();
					if (!session || !current || current->IsRemoved () || session->FindTorrent (infoHash) != current)
						return;
					Piece & piece = current->GetPiece (index);
					bool saved = false, mismatch = false;
					try
					{
						saved = piece.WriteVerifiedPayload (current->GetPieceFileFragments (index), epoch, &mismatch);
					}
					catch (...)
					{
						// Fragment allocation failed before dispatch.
					}
					if (piece.GetBlockEpoch () != epoch || current->IsRemoved ()) return;
					if (!saved)
					{
						if (!current->InvalidatePiece (index, epoch)) return;
						if (mismatch)
						{
							if (sourceRetry) sourceRetry->store (i2p::util::GetMonotonicSeconds () + 300);
							LogPrint (eLogWarning, "Torrents: Staged piece hash mismatch");
							return;
						}
						current->SetError (eTorrentErrorFilesystem);
						LogPrint (eLogError, "Torrents: Piece storage failed; piece remains unavailable");
						return;
					}
					if (current->GetError () == eTorrentErrorFilesystem) current->SetError (eTorrentErrorNoError);
					current->UpdateTorrentResumeFile ();
					boost::asio::post (session->GetService (),
						[torrent, weakTunnel, infoHash, index, epoch] ()
						{
							auto live = weakTunnel.lock ();
							auto item = torrent.lock ();
							if (!live || !item || item->IsStopped () || item->IsRemoved ()
								|| live->FindTorrent (infoHash) != item
								|| item->GetPiece (index).GetBlockEpoch () != epoch)
								return;
							for (auto & connection : item->GetConnections ()) connection->SendHaveMsg (index);
						});
				});
		}
		catch (...)
		{
			// A rejected post left no disk job to clear saving.
			owner->InvalidatePiece (index, epoch);
		}
	}

	void PeerConnection::HandlePieceMsg (const uint8_t * buf, size_t len)
	{
		if (!buf || len < 8 || !m_Torrent) return;
		uint32_t index = bufbe32toh (buf);
		uint32_t offset = bufbe32toh (buf + 4);
		len -= 8;
		bool applied = false;
		// Fast cancellation still has one terminal response. Another peer
		// may now own the block, so do not release or apply its bytes again.
		auto cancelled = std::find_if (m_OutgoingRequests.begin (), m_OutgoingRequests.end (),
			[index, offset] (const OutgoingRequest & request)
			{ return request.cancelled && request.index == index && request.offset == offset; });
		if (cancelled != m_OutgoingRequests.end ())
		{
			// A malformed response must not retire this tuple's authority or
			// allow an old Reject to match a subsequently reused request.
			if (len != cancelled->length) return;
			m_OutgoingRequests.erase (cancelled);
			if (m_NumRequests) --m_NumRequests;
			// Stale terminal response: back off, never refill as a fresh
			// completion. A limited scheduler re-arms the demand instead.
			m_RequestPipeline.Backoff ();
			if (IsDownloadBudgetLimited ()) m_DownloadDemand.waiting = true;
			return;
		}
		const auto active = std::find_if (m_OutgoingRequests.begin (), m_OutgoingRequests.end (),
			[index, offset, len] (const OutgoingRequest & request)
			{
				return !request.cancelled && request.index == index && request.offset == offset
					&& request.length == len;
			});
		if (active == m_OutgoingRequests.end ()) return;
		const RequestedBlockLease lease { index, offset, active->length, active->epoch };
		if (len && index < m_Torrent->GetNumPieces ())
		{
			Piece & piece = m_Torrent->GetPiece (index);
			if (!m_Torrent->CanAcceptPieceBlock (index, offset, len))
			{
				// A stopped torrent silently ignores late blocks from an
				// already-established peer. Report malformed ranges only for
				// a running torrent so pausing does not flood the log.
				if (!m_Torrent->IsStopped ())
					LogPrint (
						eLogWarning, "Torrents: Piece block (", index, ",", offset, ",", len, ") is outside the piece");
			}
			else
			{
				bool shared = false;
				applied = piece.BlockReceived (buf + 8, len, offset, lease.epoch, shared);
				if (applied && m_LastRequestedPiece.index == static_cast<int> (index)
					&& m_LastRequestedPiece.epoch == lease.epoch)
					m_LastRequestedPiece.contributed = true;
				if (applied && shared) m_Torrent->CancelSiblingRequests (*this, lease);
				if (applied && piece.IsComplete () && !piece.IsSaving ())
				{
					piece.SetIsSaving (true);
					if (piece.NeedsDiskHash () || piece.VerifyHash ())
					{
						if (auto tunnel = GetTorrentsTunnel ())
							SaveVerifiedPiece (tunnel, m_Torrent, index);
						else
							m_Torrent->InvalidatePiece (index);
					}
					else
					{
						LogPrint (eLogWarning, "Torrents: Received piece hash mismatch");
						// Java removes the offending peer's availability for
						// the failed piece immediately. Clear the advertised
						// bit so this connection is not selected for the same
						// invalidated piece until it sends a fresh HAVE.
						if (index < m_RemoteBitfield.size ()) m_RemoteBitfield.reset (index);
						// Best-effort corrupt-peer accounting. Only an applied
						// block that completed the piece reaches this branch, so
						// a late/duplicate block never charges a peer. A shared
						// piece may have been assembled from several peers, so
						// this charges the connection that delivered the block
						// completing it, not every contributor.
						if (const auto remote = GetRemoteIdentHash ())
						{
							const auto failures = m_Torrent->ChargePieceFailure (*remote);
							if (failures == Torrent::PEER_PENALTY_THRESHOLD)
								LogPrint (eLogWarning, "Torrents: Peer ", i2p::data::GetIdentHashAbbreviation (*remote),
									" repeatedly contributed corrupt piece data; disconnecting");
							if (failures >= Torrent::PEER_PENALTY_THRESHOLD) Close ();
						}
						m_Torrent->InvalidatePiece (index);
					}
				}
			}
		}
		ReleaseOutgoingRequest (index, offset, len);
		// A duplicate, stale-epoch or unmatched block must release its slot
		// without refilling or advancing the pipeline target.
		if (!applied) return;
		// update stats only for a block that changed the piece state. Charge
		// the bytes actually received: the final block of a piece is shorter
		// than REQUEST_BLOCK_SIZE, so the constant would overstate the
		// totals.
		const auto accounted = BlockTransferBytes (len);
		m_Downloaded += accounted;
		m_Torrent->AddDownloaded (accounted);
		const auto ts = i2p::util::GetMonotonicMilliseconds ();
		m_DownloadRate = AddPeerRateSample (m_DownloadRate, m_LastBlockDownloadTimestamp, ts, accounted);
		m_LastBlockDownloadTimestamp = ts;
		// The receipt and its rate sample feed one Java addRequest step
		// before refilling to the updated target.
		AdvanceRequestPipeline (ts);
		RequestNextBlocksInternal (false, ts);
	}

	void PeerConnection::SendPieceMsg (uint32_t index, uint32_t offset, const uint8_t * data, size_t len)
	{
		if (!CanWriteToStream ()) return;
		std::array<uint8_t, PIECE_MSG_LENGTH> header { };
		htobe32buf (header.data (), static_cast<uint32_t> (len + 8 + 1)); // length
		header[4] = eMessageTypePiece; // msg ID
		htobe32buf (header.data () + 5, index);
		htobe32buf (header.data () + 9, offset);
		LogPrint (eLogDebug, "Torrents: Sending piece index ", index, " offset ", offset, " length ", len);
		m_NumPieces++;
		const std::vector<std::pair<const uint8_t *, size_t>> buffers { { header.data (), header.size () },
			{ data, len } };
		auto sendBuffer = std::make_shared<i2p::stream::SendBuffer> (buffers, header.size () + len,
			[s = shared_from_this (), blockLength = len] (const boost::system::error_code & ecode, size_t)
			{
				if (s->m_NumPieces > 0) s->m_NumPieces--;
				if (!ecode && s->m_Stream)
				{
					s->ProcessUploadRequests ();
					// Charge the actual sent block length to the decaying
					// upload rate rather than the nominal request size.
					const auto ts = i2p::util::GetMonotonicMilliseconds ();
					s->m_UploadRate
						= AddPeerRateSample (s->m_UploadRate, s->m_LastBlockUploadTimestamp, ts, blockLength);
					s->m_LastBlockUploadTimestamp = ts;
				}
				else if (ecode && s->CanWriteToStream ())
					s->Terminate ();
			});
		m_Stream->Send (std::move (sendBuffer));
		m_LastSendTime = i2p::util::GetMonotonicSeconds ();
		// Charge what this block actually carried; the final block of a piece
		// is shorter than REQUEST_BLOCK_SIZE.
		m_Uploaded += BlockTransferBytes (len);
		m_Torrent->AddUploaded (len);
	}

	void PeerConnection::HandleRejectRequestMsg (const uint8_t * buf, size_t len)
	{
		// BEP 6 Reject Request identifies all three exact request fields.
		// Divergence: Java discards or retransmits requests through its
		// own timeout path; native keeps strict Fast handling: only a
		// negotiated BEP 6 peer with an exact 12-byte tuple may retire
		// ledger authority, and a stale epoch never authorizes release.
		if (!m_IsFast || !m_Torrent || !buf || len != REJECT_REQUEST_MSG_PAYLOAD_LENGTH) return;
		const uint32_t index = bufbe32toh (buf);
		const uint32_t offset = bufbe32toh (buf + 4);
		const uint32_t length = bufbe32toh (buf + 8);
		auto found = std::find_if (m_OutgoingRequests.begin (), m_OutgoingRequests.end (),
			[index, offset, length] (const OutgoingRequest & request)
			{ return request.index == index && request.offset == offset && request.length == length; });
		if (found == m_OutgoingRequests.end ()) return;
		// Fast reject is a peer backoff signal; retain the remaining leases
		// and fill only to the reduced target.
		ReleaseOutgoingRequest (index, offset, length);
		m_RequestPipeline.Backoff ();
		RequestNextBlocksInternal (false, 0);
	}

	void PeerConnection::SendRejectRequestMsg (uint32_t index, uint32_t offset, uint32_t len)
	{
		uint8_t buf[REJECT_REQUEST_MSG_LENGTH];
		htobe32buf (buf, REJECT_REQUEST_MSG_PAYLOAD_LENGTH + 1); // msg length
		buf[4] = eMessageTypeRejectRequest; // msg ID
		htobe32buf (buf + 5, index); // index
		htobe32buf (buf + 9, offset); // offset
		htobe32buf (buf + 13, len); // length
		WriteToStream (buf, REJECT_REQUEST_MSG_LENGTH);
	}

	void PeerConnection::HandleCancelMsg (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent) return;
		if (len != CANCEL_MSG_PAYLOAD_LENGTH)
		{
			LogPrint (eLogWarning, "Torrents: Unexpected length of cancel message ", len);
			return;
		}
		const uint32_t index = bufbe32toh (buf);
		const uint32_t offset = bufbe32toh (buf + 4);
		const uint32_t length = bufbe32toh (buf + 8);
		const RequestedBlock cancelled { index, offset, length };
		// BEP 3 cancellation identifies the exact index/offset/length.
		// Revoke both queued requests and disk work, but never interrupt an
		// in-flight wire frame. A disk reservation retires on completion.
		auto it = std::find (m_IncomingRequestsQueue.begin (), m_IncomingRequestsQueue.end (), cancelled);
		if (it != m_IncomingRequestsQueue.end ())
			m_IncomingRequestsQueue.erase (it);
		else if (!m_UploadLoads.Cancel (cancelled))
			return;
		// Reject Request is a BEP 6 Fast Extension message, so it is only
		// sent to a peer that negotiated the extension. Upstream answers
		// unconditionally, which would be a protocol violation here.
		if (m_IsFast) SendRejectRequestMsg (index, offset, length);
	}

	void PeerConnection::HandleRequestMsg (const uint8_t * buf, size_t len)
	{
		if (!CanWriteToStream () || !m_Torrent || !m_IsEstablished || m_Torrent->IsRemoved ()
			|| m_Torrent->IsStopped ())
			return;
		if (len != REQUEST_MSG_PAYLOAD_LENGTH)
		{
			LogPrint (eLogWarning, "Torrents: Unexpected length of request message ", len);
			return;
		}
		const uint32_t index = bufbe32toh (buf);
		const uint32_t offset = bufbe32toh (buf + 4);
		const uint32_t length = bufbe32toh (buf + 8);
		// No Allowed Fast upload set is advertised by this implementation.
		// Remote Allowed Fast messages grant downloads, not upload rights.
		// BEP 3 drops choked requests; BEP 6 answers them with a rejection.
		if (m_IsRemoteChoked)
		{
			if (m_IsFast) SendRejectRequestMsg (index, offset, length);
			return;
		}
		// Java rejects a request for a piece the remote already advertises;
		// serving it wastes upload bandwidth and masks a stale bitfield.
		if (IsPieceAvailable (index))
		{
			if (m_IsFast) SendRejectRequestMsg (index, offset, length);
			return;
		}
		if (index >= m_Torrent->GetNumPieces () || !m_Torrent->GetPiece (index).GetUploadEpoch (offset, length))
		{
			if (m_IsFast) SendRejectRequestMsg (index, offset, length);
			return;
		}
		const RequestedBlock request { index, offset, length };
		// A cold read owns quota before it is posted. Canceled reads keep
		// their reservation until completion, so cancellation is not an
		// admission bypass. Ignore exact duplicates already being prepared.
		if (m_UploadLoads.Contains (request))
		{
			// A request reissued after CANCEL needs its own Fast response,
			// but cannot reuse the canceled job's still-occupied disk slot.
			if (m_IsFast && m_UploadLoads.IsCancelled (request)) SendRejectRequestMsg (index, offset, length);
			return;
		}
		if (std::find (m_IncomingRequestsQueue.begin (), m_IncomingRequestsQueue.end (), request)
			!= m_IncomingRequestsQueue.end ())
			return;
		if (m_IncomingRequestsQueue.size () + m_UploadLoads.Size () + m_NumPieces >= MAX_INCOMING_REQUESTS_QUEUE_SIZE)
		{
			if (m_IsFast) SendRejectRequestMsg (index, offset, length);
			// A full upload queue also revokes the slot: queued requests
			// and in-flight reservations are cancelled once and a later
			// nomination starts from an empty state.
			if (!m_IsRemoteChoked) SetUploadAllowed (false);
			return;
		}
		m_IncomingRequestsQueue.push_back (request);
		ProcessUploadRequests ();
	}

	void PeerConnection::ProcessUploadRequests ()
	{
		if (!CanWriteToStream ()) return;
		if (m_UploadDispatchFailed.load (std::memory_order_acquire))
		{
			Close ();
			return;
		}
		auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || !m_IsEstablished || m_IsRemoteChoked || !m_Torrent || m_Torrent->IsRemoved ()
			|| m_Torrent->IsStopped ())
			return;
		while (!m_IncomingRequestsQueue.empty () && m_NumPieces + m_UploadLoads.Size () < MAX_NUM_PIECES)
		{
			const auto request = m_IncomingRequestsQueue.front ();
			const auto [requestIndex, requestOffset, requestLength] = request;
			const auto & requestedPiece = m_Torrent->GetPiece (requestIndex);
			const auto epoch = requestedPiece.GetUploadEpoch (requestOffset, requestLength);
			if (!epoch)
			{
				m_IncomingRequestsQueue.pop_front ();
				if (m_IsFast) SendRejectRequestMsg (requestIndex, requestOffset, requestLength);
				continue;
			}
			// A deferred request remains cancellable in the bounded
			// queue. Charge before either a cache hit or disk work.
			if (AnyTorrentBudgetLimited (
					tunnel->m_UploadBudget, m_Torrent->m_LayeredUploadBudget, m_LayeredUploadBudget)
				&& (!std::exchange (m_UploadDemand.admitted, false)
					|| !TryChargeTorrentBudgets (i2p::util::GetMonotonicMilliseconds (), requestLength,
						tunnel->m_UploadBudget, m_Torrent->m_LayeredUploadBudget, m_LayeredUploadBudget)))
			{
				m_UploadDemand.waiting = true;
				return;
			}
			m_IncomingRequestsQueue.pop_front ();
			if (SendRequestedBlock (request, *epoch)) continue;
			auto ticket = m_UploadLoads.Acquire (request, *epoch, requestedPiece.GetSize ());
			if (!ticket)
			{
				// Capacity refusal is retryable through normal peer request
				// timeouts (BEP 3) or Reject Request (BEP 6), never a hot retry.
				if (m_IsFast) SendRejectRequestMsg (requestIndex, requestOffset, requestLength);
				continue;
			}
			const std::weak_ptr<PeerConnection> weakPeer = weak_from_this ();
			const std::weak_ptr<TorrentsTunnel> weakTunnel = tunnel;
			try
			{
				boost::asio::post (tunnel->GetDiskIOService (),
					[weakPeer, weakTunnel, ticket, weakTorrent = std::weak_ptr<Torrent> (m_Torrent)] ()
					{
						auto tunnel = weakTunnel.lock ();
						auto torrent = weakTorrent.lock ();
						if (!tunnel || !torrent)
						{
							if (auto peer = weakPeer.lock ()) peer->m_UploadLoads.Release (ticket);
							return;
						}
						const auto index = std::get<0> (ticket->block);
						Piece & piece = torrent->GetPiece (index);
						bool loaded = false;
						std::vector<uint8_t> block;
						try
						{
							if (!ticket->cancelled.load (std::memory_order_acquire) && !torrent->IsRemoved ()
								&& tunnel->FindTorrent (torrent->GetInfoHash ()) == torrent
								&& piece.GetBlockEpoch () == ticket->epoch)
							{
								auto fragments = torrent->GetPieceFileFragments (index);
								loaded = piece.ReadVerifiedBlock (fragments, std::get<1> (ticket->block),
									std::get<2> (ticket->block), ticket->epoch, ticket->cancelled, block);
							}
						}
						catch (...)
						{
							// Even fragment-list allocation failure reaches retirement.
							loaded = false;
						}
						try
						{
							boost::asio::post (tunnel->GetService (),
								[weakPeer, weakTunnel, weakTorrent, ticket, loaded, block = std::move (block)] ()
								{
									auto peer = weakPeer.lock ();
									auto tunnel = weakTunnel.lock ();
									auto torrent = weakTorrent.lock ();
									if (!peer || !peer->m_UploadLoads.Release (ticket)) return;
									if (peer->m_UploadDispatchFailed.load (std::memory_order_acquire))
									{
										peer->Close ();
										return;
									}
									if (!tunnel || !torrent || !peer->m_Stream || !peer->m_IsEstablished
										|| peer->m_UploadClosing.load (std::memory_order_acquire)
										|| peer->m_Torrent != torrent || torrent->IsRemoved () || torrent->IsStopped ()
										|| tunnel->FindTorrent (torrent->GetInfoHash ()) != torrent)
										return;
									const auto [index, offset, length] = ticket->block;
									if (!ticket->cancelled.load (std::memory_order_acquire))
									{
										const bool current
											= torrent->GetPiece (index).GetBlockEpoch () == ticket->epoch;
										if (!loaded && current) torrent->InvalidatePiece (index, ticket->epoch);
										if (current && loaded && !peer->m_IsRemoteChoked)
											peer->SendPieceMsg (index, offset, block.data (), block.size ());
										else if (peer->m_IsFast)
											peer->SendRejectRequestMsg (index, offset, length);
									}
									peer->ProcessUploadRequests ();
								});
						}
						catch (...)
						{
							// This leaf ledger is thread-safe; no peer wire state is
							// touched off service. Its next turn closes the session.
							if (auto peer = weakPeer.lock ())
							{
								peer->m_UploadDispatchFailed.store (true, std::memory_order_release);
								peer->m_UploadLoads.Release (ticket);
							}
						}
					});
			}
			catch (...)
			{
				m_UploadLoads.Release (ticket);
				throw;
			}
		}
	}

	bool PeerConnection::SendRequestedBlock (const RequestedBlock & requestedBlock, uint64_t epoch)
	{
		if (!CanWriteToStream () || !m_IsEstablished || !m_Torrent || m_IsRemoteChoked || m_Torrent->IsRemoved ()
			|| m_Torrent->IsStopped ())
			return false;
		bool ret = true;
		auto [index, offset, len] = requestedBlock;
		Piece & piece = m_Torrent->GetPiece (index);

		piece.SetIsSending (true);
		// Buffer allocation and stream submission may throw. The cache
		// must remain evictable after either failure.
		const auto resetSending = i2p::modern::ScopeExit ([&piece] { piece.SetIsSending (false); });
		// CopyBlock validates the whole request under the piece lock and
		// returns a private copy, so the buffer cannot be freed by Reset,
		// MarkCorrupt or the disk thread while SendPieceMsg is using it.
		std::vector<uint8_t> block;
		if (piece.CopyBlock (offset, len, block, epoch))
			SendPieceMsg (index, offset, block.data (), block.size ());
		else
			ret = false;
		return ret;
	}

	void PeerConnection::SendRequestMsg (uint32_t index, uint32_t offset, uint32_t len)
	{
		uint8_t buf[REQUEST_MSG_LENGTH];
		FillRequestMsg (buf, index, offset, len);
		WriteToStream (buf, REQUEST_MSG_LENGTH);
	}

	void PeerConnection::SendCancelMsg (uint32_t index, uint32_t offset, uint32_t len)
	{
		// BEP 3 CANCEL does not require Fast negotiation. Teardown retires
		// local authority without attempting another wire submission.
		if (!CanSendMessage () || !m_IsEstablished || !m_Torrent || m_Torrent->IsStopped ()
			|| m_Torrent->IsRemoved ())
			return;
		std::array<uint8_t, CANCEL_MSG_LENGTH> frame;
		FillRequestMsg (frame.data (), index, offset, len);
		frame[4] = eMessageTypeCancel;
		WriteToStream (frame.data (), frame.size ());
	}

	size_t PeerConnection::FillRequestMsg (uint8_t * buf, uint32_t index, uint32_t offset, uint32_t len)
	{
		htobe32buf (buf, REQUEST_MSG_PAYLOAD_LENGTH + 1); // msg length
		buf[4] = eMessageTypeRequest; // msg ID
		htobe32buf (buf + 5, index); // index
		htobe32buf (buf + 9, offset); // offset
		htobe32buf (buf + 13, len); // length
		return REQUEST_MSG_LENGTH;
	}

	void PeerConnection::SendInterestedMsg ()
	{
		uint8_t buf[INTERESTED_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeInterested;
		WriteToStream (buf, INTERESTED_MSG_LENGTH);
	}

	void PeerConnection::SendNotinterestedMsg ()
	{
		uint8_t buf[NOTINTERESTED_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeNotInterested;
		WriteToStream (buf, NOTINTERESTED_MSG_LENGTH);
	}

	bool PeerConnection::IsUploadSlotCandidate () const
	{
		return CanWriteToStream () && m_IsEstablished && m_IsRemoteInterested
			&& !m_UploadDispatchFailed.load (std::memory_order_acquire);
	}

	void PeerConnection::SetUploadAllowed (bool allowed)
	{
		m_UploadNominated = allowed;
		if (allowed)
		{
			// A torrent may nominate eight peers. Only the tunnel
			// scheduler can spend a session slot on an unchoke.
			if (!m_SessionGrant || !m_IsRemoteChoked || !IsUploadSlotCandidate ()) return;
			m_IsRemoteChoked = false;
			try
			{
				SendUnchokeMsg ();
				ProcessUploadRequests ();
			}
			catch (...)
			{
				m_IsRemoteChoked = true;
				Close ();
				throw;
			}
			return;
		}
		if (m_IsRemoteChoked) return;
		try
		{
			// Preparation shares the failure boundary with wire submission:
			// reserve() failure must revoke the former grant as well.
			auto revoked = m_UploadLoads.CancelForChoke ();
			std::list<RequestedBlock> queued;
			queued.splice (queued.end (), m_IncomingRequestsQueue);
			m_IsRemoteChoked = true;
			m_UploadRate = 0;
			m_LastBlockUploadTimestamp = 0;
			SendChokeMsg ();
			// BEP 6 requires explicit rejections after choke. This router
			// advertises no upload Allowed Fast set, so no piece is exempt.
			// Canceled jobs retain quota and will not answer a second time.
			if (m_IsFast)
			{
				for (const auto & [index, offset, length] : queued) SendRejectRequestMsg (index, offset, length);
				for (const auto & [index, offset, length] : revoked) SendRejectRequestMsg (index, offset, length);
			}
		}
		catch (...)
		{
			m_IsRemoteChoked = true;
			Close ();
			throw;
		}
	}

	void PeerConnection::SendChokeMsg ()
	{
		uint8_t buf[CHOKE_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeChoke;
		WriteToStream (buf, CHOKE_MSG_LENGTH);
	}

	void PeerConnection::SendUnchokeMsg ()
	{
		uint8_t buf[UNCHOKE_MSG_LENGTH];
		htobe32buf (buf, 1);
		buf[4] = eMessageTypeUnchoke;
		WriteToStream (buf, UNCHOKE_MSG_LENGTH);
	}

	void PeerConnection::HandleChokeMsg ()
	{
		m_IsChoked = true;
		m_RequestPipeline.ResetTarget ();
		// BEP 6 Choke does not implicitly reject pending Fast requests.
		if (!m_IsFast) ReleaseOutgoingRequests ();
		m_LastRequestedPiece = { };
		m_DownloadRate = 0;
		m_LastBlockDownloadTimestamp = 0;
	}

	void PeerConnection::HandleSuggestPieceMsg (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || len < 4) return;
		const uint32_t index = bufbe32toh (buf);
		LogPrint (eLogDebug, "Torrents: suggest piece msg received ", index);
		const size_t numPieces = m_Torrent->GetNumPieces ();
		if (index >= numPieces) return;
		if (m_RemoteBitfield.size () != numPieces)
		{
			m_RemoteBitfield.resize (numPieces);
			m_RemoteBitfield.reset ();
		}
		// BEP 6 SUGGEST also indicates availability, like HAVE. Preserve
		// the suggestion hint without letting it override request policy.
		m_RemoteBitfield.set (index);
		m_RemoteBitfieldReceived = true;
		m_SuggestedPieceIndex = static_cast<int> (index);
		RefreshInterest ();
		if (m_IsInterested && m_LastRequestedPiece.index < 0 && !m_IsChoked) RequestNextBlocks ();
	}

	void PeerConnection::HandleAllowedFastMsg (const uint8_t *, size_t)
	{
		LogPrint (eLogDebug, "Torrents: allowed fast msg received");
		// ignore for now
	}

	void PeerConnection::HandlePortMsg (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || !m_IsEstablished || m_Torrent->IsPrivate () || m_Torrent->IsStopped ()
			|| m_Torrent->IsRemoved ())
			return;
		const auto port = DecodeLegacyDHTPort (buf, len);
		if (!port) return;
		// Only an established connection with an authenticated remote
		// identity may seed a DHT ping, matching i2p_dht handling.
		auto ident = GetRemoteIdentHash ();
		if (!ident || ident->IsZero ()) return;
		auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || !tunnel->SupportsDHT ()) return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		if (m_LastDHTHintTime && now < m_LastDHTHintTime + PEER_DHT_HINT_INTERVAL) return;
		m_LastDHTHintTime = now;
		tunnel->SendDHTPingQuery (*ident, *port);
	}

	void PeerConnection::HandleExtendedMsg (const uint8_t * buf, size_t len)
	{
		if (len < 1) return;
		if (!buf[0]) // Handshake
		{
			// BEP 10 permits ignoring later ID-0 frames. Pin the first
			// valid map so updates cannot reroute replies or retrigger
			// metadata, PEX, DHT and comment requests.
			if (m_ExtendedHandshakeReceived)
			{
				LogPrint (eLogDebug, "Torrents: Ignoring a repeated BEP10 handshake");
				return;
			}
			if (!m_Torrent) return;
			const std::string_view payload ((const char *)buf + 1, len - 1);
			// Parse into locals and apply only after the whole dictionary has
			// been consumed, so a handshake with trailing bytes cannot leave a
			// half-applied negotiation behind.
			struct
			{
				std::vector<std::pair<std::string, int64_t>> extensions;
				int64_t metadataSize = 0;
				int64_t requests = 0;
				std::string_view clientVersion { };
				bool hasMetadataSize = false, hasRequests = false, hasClientVersion = false;
				bool malformed = false;
			} handshake;
			auto parsed = ParseDictionary (payload,
				[&handshake] (std::string_view key, std::string_view value) -> size_t
				{
					if (key == "m")
					{
						const auto length = ParseDictionary (value,
							[&handshake] (std::string_view extension, std::string_view msgID) -> size_t
							{
								auto [id, l] = ExtractInteger (msgID);
								if (!l) handshake.malformed = true;
								if (l && handshake.extensions.size () < MAX_EXTENDED_HANDSHAKE_EXTENSIONS)
									handshake.extensions.emplace_back (std::string (extension), id);
								return l;
							});
						if (!length) handshake.malformed = true;
						return length;
					}
					if (key == "metadata_size")
					{
						auto [size, l] = ExtractInteger (value);
						if (!l) handshake.malformed = true;
						if (l)
						{
							handshake.metadataSize = size;
							handshake.hasMetadataSize = true;
						}
						return l;
					}
					if (key == "reqq")
					{
						auto [requests, l] = ExtractInteger (value);
						if (!l) handshake.malformed = true;
						if (l)
						{
							handshake.requests = requests;
							handshake.hasRequests = true;
						}
						return l;
					}
					if (key == "v")
					{
						auto [version, l] = ExtractByteString (value);
						if (!l) handshake.malformed = true;
						if (l)
						{
							// A client string is diagnostics only; cap it so a
							// handshake cannot grow per-connection state.
							handshake.clientVersion = version.substr (0, MAX_EXTENDED_CLIENT_VERSION_LENGTH);
							handshake.hasClientVersion = true;
						}
						return l;
					}
					return 0;
				});
			// `len` includes the extended message id; the dictionary starts
			// after it. Anything else is a malformed or padded handshake.
			if (handshake.malformed || !parsed || parsed != payload.size ())
			{
				LogPrint (eLogWarning, "Torrents: Malformed BEP10 handshake");
				return;
			}
			m_ExtendedHandshakeReceived = true;
			for (const auto & [extension, id] : handshake.extensions) AddExtendedMsgHandler (extension, id);
			if (handshake.hasMetadataSize)
			{
				if (handshake.metadataSize <= 0
					|| static_cast<uint64_t> (handshake.metadataSize) > MAX_PEER_METADATA_SIZE)
				{
					LogPrint (eLogError, "Torrents: Invalid metadata_size ", handshake.metadataSize);
					m_RemoteMetadataSize = 0;
				}
				else
					m_RemoteMetadataSize = static_cast<size_t> (handshake.metadataSize);
			}
			if (handshake.hasRequests)
			{
				// Clamp as a signed value before the cast: a negative reqq must
				// not become a huge size_t that is then clamped by accident.
				m_MaxNumRequests = static_cast<size_t> (
					std::clamp<int64_t> (handshake.requests, MIN_NUM_REQUESTS, MAX_NUM_REQUESTS));
				// A changed handshake ceiling restarts pipeline slow start.
				m_RequestPipeline.SetMaximum (m_MaxNumRequests);
			}
			if (handshake.hasClientVersion) m_RemoteName = handshake.clientVersion;
			// trigger extensions
			// BEP9
			if (!m_Torrent->IsValid ()) // magnet without usable info
			{
				if (m_RemoteMsgIDUtMetadata && m_RemoteMetadataSize) // peer supports BEP9
					// request first piece of info
					RequestUtMetadata ();
				else
				{
					LogPrint (
						eLogInfo, "Torrents: Magnet doesn't have info yet, but BEP9 is not supported by this peer");
					Close ();
					return;
				}
			}
			// BEP11: answer both outgoing and incoming peers. The private-swarm
			// suppression and the 120 s per-connection interval live in
			// NotifyPEXPeers(), so the handshake path cannot bypass either.
			if (m_RemoteMsgIDI2PPEX) NotifyPEXPeers ();
			// BEP5: the advertisement checks DHT support and its own interval.
			SendDHTPortAdvertisement ();
			RequestComments ();
			if (m_RemoteBitfieldReceived && !m_IsInterested && IsRemoteSeed ()
				&& !AllowsCommentOnlySeedConnection (*m_Torrent, m_RemoteMsgIDComment, true))
				Terminate ();
		}
		else
		{
			auto it = m_ExtendedMessageHandlers.find (buf[0]);
			if (it != m_ExtendedMessageHandlers.end ())
				(this->*(it->second)) (buf + 1, len - 1);
			else
				LogPrint (eLogInfo, "Torrents: Unexpected extended message type ", (int)buf[0], " received");
		}
	}

	void PeerConnection::AddExtendedMsgHandler (std::string_view extensionName, int64_t msgID)
	{
		// BEP10 reserves 0 for "not supported". Negotiation is write-once per
		// connection so a later handshake cannot redirect our outgoing IDs.
		if (msgID <= 0 || msgID > 255) return;
		if (extensionName == COMMENT_EXTENSION_NAME)
		{
			if (m_RemoteMsgIDComment) return;
			// Our advertised ID is fixed at 4; incoming frames are dispatched by
			// that local ID. The peer's advertised ID is only for frames we
			// send. Registering the peer's value here would let a peer claim the
			// ut_metadata slot and break metadata exchange.
			m_ExtendedMessageHandlers.emplace (4, &PeerConnection::HandleCommentExtension);
			m_RemoteMsgIDComment = static_cast<uint8_t> (msgID);
			return;
		}
		if (extensionName == EXTENSION_NAME_UT_METADATA)
		{
			if (m_RemoteMsgIDUtMetadata) return;
			m_ExtendedMessageHandlers.emplace (EXTENSION_MSGID_UT_METADATA, &PeerConnection::HandleUtMetadataExtension);
			m_RemoteMsgIDUtMetadata = static_cast<uint8_t> (msgID);
		}
		else if (extensionName == EXTENSION_NAME_I2P_PEX)
		{
			if (m_RemoteMsgIDI2PPEX) return;
			m_ExtendedMessageHandlers.emplace (EXTENSION_MSGID_I2P_PEX, &PeerConnection::HandleI2PPEXExtension);
			m_RemoteMsgIDI2PPEX = static_cast<uint8_t> (msgID);
		}
		else if (extensionName == EXTENSION_NAME_I2P_DHT)
		{
			if (m_RemoteMsgIDI2PDHT) return;
			m_ExtendedMessageHandlers.emplace (EXTENSION_MSGID_I2P_DHT, &PeerConnection::HandleI2PDHTExtension);
			m_RemoteMsgIDI2PDHT = static_cast<uint8_t> (msgID);
		}
	}

	void PeerConnection::SendExtendedMsg (uint8_t extendedMsgID, std::string_view payload, std::string_view data)
	{
		std::string str;
		if (!extendedMsgID) // handshake
		{
			auto metadata = CreateInteger (EXTENSION_MSGID_UT_METADATA);
			auto pex = CreateInteger (EXTENSION_MSGID_I2P_PEX);
			auto dht = CreateInteger (EXTENSION_MSGID_I2P_DHT);
			const bool comments
				= m_Torrent->GetCommentStore ().IsEnabled () && m_Torrent->IsValid () && !m_Torrent->IsPrivate ();
			auto comment = CreateInteger (4);
			std::vector<std::pair<std::string_view, std::string_view>> extensions;
			if (!m_Torrent->IsPrivate ())
			{
				if (auto tunnel = GetTorrentsTunnel (); tunnel && tunnel->SupportsDHT ())
					extensions.emplace_back (EXTENSION_NAME_I2P_DHT, dht);
				extensions.emplace_back (EXTENSION_NAME_I2P_PEX, pex);
			}
			// BEP 10 allows ID zero to disable an extension, but Java
			// PeerState tests for key presence. Omit disabled comments.
			if (comments) extensions.emplace_back (COMMENT_EXTENSION_NAME, comment);
			// BEP 9 serves only metadata within the peer ceiling. A valid
			// info dict above MAX_PEER_METADATA_SIZE is not advertised.
			// Magnet mode still advertises ut_metadata to acquire it, and a
			// private torrent with metadata never offers its info dict.
			const bool isValid = m_Torrent->IsValid ();
			const auto & info = m_Torrent->GetInfo ();
			const bool hasInfo = isValid && !info.empty ();
			const bool peerSizable = hasInfo && info.size () <= MAX_PEER_METADATA_SIZE;
			const bool metadataAcquisition = !isValid;
			const bool advertiseMetadata = metadataAcquisition || (!m_Torrent->IsPrivate () && peerSizable);
			if (advertiseMetadata) extensions.emplace_back (EXTENSION_NAME_UT_METADATA, metadata);
			auto encodedExtensions = CreateDictionary (extensions);
			auto requests = CreateInteger (MAX_INCOMING_REQUESTS_QUEUE_SIZE);
			auto version = CreateByteString ("i2pd");
			std::vector<std::pair<std::string_view, std::string_view>> fields { { "m", encodedExtensions },
				{ "reqq", requests }, { "v", version } };
			// metadata_size is the exact info-dict length. Emitting it without
			// advertising ut_metadata would leak the size of an info dict this
			// peer is never allowed to request, so both are gated together.
			// A magnet has no metadata yet; Java uses metasize=-1 and omits
			// the field, because zero would poison Java MagnetState. Only a
			// servable ut_metadata offer carries metadata_size.
			std::string metadataSize;
			if (advertiseMetadata && peerSizable)
			{
				metadataSize = CreateInteger (info.size ());
				fields.emplace_back ("metadata_size", metadataSize);
			}
			// BEP 21 partial seed: selected files are complete but the whole
			// swarm bitfield is not. Java emits this alongside the listening
			// port field. Keep the encoded values alive for the string_view
			// fields until CreateDictionary has serialized them.
			auto port = CreateInteger (TORRENT_PORT);
			fields.emplace_back ("p", port);
			std::string uploadOnly;
			if (m_Torrent->IsComplete () && !m_Torrent->IsSwarmSeed ())
			{
				uploadOnly = CreateInteger (1);
				fields.emplace_back ("upload_only", uploadOnly);
			}
			str = CreateDictionary (fields);
			payload = str;
		}
		std::vector<uint8_t> sendBuffer (payload.length () + data.length () + 1 + 5);
		htobe32buf (sendBuffer.data (),
			static_cast<uint32_t> (payload.length () + data.length () + 1 + 1)); // length
		sendBuffer[4] = eMessageTypeExtended; // msg ID
		sendBuffer[5] = extendedMsgID;
		memcpy (sendBuffer.data () + 6, payload.data (), payload.size ());
		if (!data.empty ()) memcpy (sendBuffer.data () + 6 + payload.size (), data.data (), data.size ());
		WriteToStream (sendBuffer.data (), sendBuffer.size ());
	}

	void PeerConnection::RefreshFileSelection ()
	{
		if (!m_IsEstablished || !m_Torrent) return;
		RefreshInterest ();
		if (m_IsInterested && !m_IsChoked) RequestNextBlocks ();
	}

	void PeerConnection::RefreshInterest ()
	{
		if (!m_IsEstablished || !m_Torrent) return;
		// A selection change must not withdraw interest in a response we
		// already requested. Stop/removal still revokes download authority.
		const bool interested = !m_Torrent->IsStopped () && !m_Torrent->IsRemoved ()
			&& (m_NumRequests || m_Torrent->HasIncompletePieces (m_RemoteBitfield));
		if (interested != m_IsInterested)
		{
			m_IsInterested = interested;
			if (interested)
				SendInterestedMsg ();
			else
				SendNotinterestedMsg ();
		}
	}

	void PeerConnection::RefreshComments ()
	{
		if (!m_IsEstablished || !m_Torrent || !m_ExtensionsNegotiated) return;
		SendExtendedMsg ();
		RequestComments ();
	}

	void PeerConnection::RequestComments ()
	{
		if (!m_Torrent || !m_Torrent->IsValid () || m_Torrent->IsPrivate ()
			|| !m_Torrent->GetCommentStore ().IsEnabled ())
			return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		const auto revision = m_Torrent->GetCommentStore ().Revision ();
		// A local add/hide/restore changes the store revision and is worth an
		// immediate refresh, because the periodic cadence alone would usually
		// only re-handshake. RefreshComments() runs once per connection for
		// every local mutation, so the minimum interval coalesces a burst of
		// edits; without a revision change the slower periodic cadence
		// applies.
		const bool revisionChanged = revision != m_LastCommentRequestRevision;
		const auto minInterval = revisionChanged ? COMMENT_REQUEST_MIN_INTERVAL : COMMENT_REQUEST_PERIODIC_INTERVAL;
		if (m_LastCommentRequest && (now < m_LastCommentRequest || now - m_LastCommentRequest < minInterval)) return;
		if (!m_RemoteMsgIDComment)
		{
			// Java PeerCoordinator failsafe: a complete seed stops dialing
			// after ten peers that do not advertise ut_comment. Throttle the
			// same connection so keep-alive ticks do not inflate the count.
			if (m_Torrent->IsComplete () && !m_Torrent->IsStopped () && !m_Torrent->IsRemoved ())
			{
				if (auto tunnel = GetTorrentsTunnel ()) tunnel->NoteCommentDiscoveryUnsupported (m_Torrent, now);
				m_LastCommentRequest = now;
				m_LastCommentRequestRevision = revision;
			}
			return;
		}
		// Ask for as many entries as the bounded local store can still take
		// (Java's CommentSet.MAX_SIZE - size), which is at most 256; the
		// peer's reply encoder still drops entries to fit the 16 KiB wire
		// frame and local admission windows cap the accepted new entries.
		const auto visible = m_Torrent->GetCommentStore ().VisibleCount ();
		if (visible >= MAX_COMMENT_COUNT) return;
		m_LastCommentRequest = now;
		m_LastCommentRequestRevision = revision;
		if (auto tunnel = GetTorrentsTunnel ()) tunnel->MarkCommentDiscoveryRequested (m_Torrent, now);
		SendExtendedMsg (m_RemoteMsgIDComment, EncodeTorrentCommentRequest (MAX_COMMENT_COUNT - visible));
	}

	void PeerConnection::HandleCommentExtension (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || !m_Torrent->IsValid () || m_Torrent->IsPrivate ()
			|| !m_Torrent->GetCommentStore ().IsEnabled () || !m_RemoteMsgIDComment)
			return;
		auto now = i2p::util::GetMonotonicSeconds ();
		if (!m_CommentWindow || now - m_CommentWindow >= 60)
		{
			m_CommentWindow = now;
			m_CommentBytes = 0;
			m_CommentMessages = 0;
			// The admitted-entry budget rolls with the same ingress window.
			m_CommentEntryWindow = { };
		}
		if (len > MAX_COMMENT_MESSAGE_BYTES || m_CommentMessages >= 8 || len > 128 * 1024 - m_CommentBytes) return;
		++m_CommentMessages;
		m_CommentBytes += len;
		auto message = DecodeTorrentComments (
			std::string_view (reinterpret_cast<const char *> (buf), len), i2p::util::GetSecondsSinceEpoch ());
		if (!message) return;
		if (message->request)
		{
			// Java's locked_sendComments sends nothing when zero entries were
			// requested or none are visible; do not consume the reply throttle
			// for an echo that cannot carry comments.
			if (!message->requested) return;
			auto visible = m_Torrent->GetCommentStore ().Visible ();
			if (visible.empty ()) return;
			if (m_LastCommentReply && now - m_LastCommentReply < 60) return;
			m_LastCommentReply = now;
			auto response = EncodeTorrentComments (visible, i2p::util::GetSecondsSinceEpoch (), message->requested);
			if (response.size () <= MAX_COMMENT_MESSAGE_BYTES) SendExtendedMsg (m_RemoteMsgIDComment, response);
		}
		else
		{
			// A single reply may describe up to 256 comments, but accepting all
			// of them at once would let one peer flush the bounded store. Two
			// budgets apply: this connection's entry window (40/min) and the
			// torrent-wide one (80/min), so reconnecting does not reset the
			// effective rate. Only an entry whose normalized (owner,text) is
			// not already stored is charged, so a duplicate replay cannot
			// starve other peers; a later store-side quota rejection keeps the
			// conservative charge.
			auto & store = m_Torrent->GetCommentStore ();
			for (auto & comment : message->comments)
			{
				if (store.IsDuplicate (comment)) continue;
				if (!m_CommentEntryWindow.Admit (1, MAX_COMMENT_ENTRIES_PER_CONNECTION_WINDOW, now)) break;
				if (!m_Torrent->AdmitCommentEntries (1, now)) break;
				(void)store.Add (std::move (comment));
			}
		}
	}

	template <typename Charge> void PeerConnection::ReplyMetadataWithCharge (size_t index, Charge && charge)
	{
		if (!CanSendMessage () || !m_Torrent || !m_RemoteMsgIDUtMetadata || !m_IsEstablished
			|| m_UploadDispatchFailed.load () || m_Torrent->IsStopped () || m_Torrent->IsRemoved ()
			|| m_Torrent->IsPrivate () || index > std::numeric_limits<size_t>::max () / REQUEST_BLOCK_SIZE)
			return;
		// Hold the session object across possible stream teardown.
		const auto torrent = m_Torrent;
		const auto & info = torrent->GetInfo ();
		if (info.size () > MAX_PEER_METADATA_SIZE) return;
		const auto offset = index * REQUEST_BLOCK_SIZE;
		const auto length = offset < info.size () ? std::min (info.size () - offset, REQUEST_BLOCK_SIZE) : 0;
		// Count attempts before the shared bandwidth check. Allow
		// three passes over the dictionary with a small minimum.
		const auto limit = std::max<size_t> (4, (info.size () * 3) / REQUEST_BLOCK_SIZE);
		if (m_MetadataRequests < limit)
		{
			++m_MetadataRequests;
			if (length && torrent->IsValid () && charge (length))
			{
				SendExtendedMsg (m_RemoteMsgIDUtMetadata,
					CreateDictionary ({ { "msg_type", CreateInteger (1) }, { "piece", CreateInteger (index) },
						{ "total_size", CreateInteger (info.size ()) } }),
					std::string_view (reinterpret_cast<const char *> (info.data ()) + offset, length));
				torrent->m_MetadataUploaded += length;
				return;
			}
		}
		// Avoid amplifying a flood with unbounded rejection frames.
		if (m_MetadataRejects >= 4) return;
		++m_MetadataRejects;
		SendExtendedMsg (m_RemoteMsgIDUtMetadata,
			CreateDictionary ({ { "msg_type", CreateInteger (2) }, { "piece", CreateInteger (index) } }));
		++torrent->m_MetadataRejected;
	}

	void PeerConnection::ReplyMetadata (size_t index, TransferBudget & upload)
	{
		ReplyMetadataWithCharge (index, [&upload] (size_t length) { return upload.Charge (length); });
	}

	void PeerConnection::ReplyMetadataLayered (size_t index, TorrentsTunnel & tunnel)
	{
		ReplyMetadataWithCharge (index,
			[this, &tunnel] (size_t length)
			{
				return TryChargeTorrentBudgets (i2p::util::GetMonotonicMilliseconds (), length, tunnel.m_UploadBudget,
					m_Torrent->m_LayeredUploadBudget, m_LayeredUploadBudget);
			});
	}

	void PeerConnection::HandleUtMetadataExtension (const uint8_t * buf, size_t len)
	{
		if (!m_Torrent || m_Torrent->IsStopped () || m_Torrent->IsRemoved ()) return;
		int64_t msgType = -1, piece = -1, totalSize = -1;
		bool seenType = false, seenPiece = false, seenTotal = false, duplicate = false;
		auto payloadLen = ParseDictionary (std::string_view ((const char *)buf, len),
			[&] (std::string_view key, std::string_view value) -> size_t
			{
				int64_t * target = nullptr;
				bool * seen = nullptr;
				if (key == "msg_type")
				{
					target = &msgType;
					seen = &seenType;
				}
				else if (key == "piece")
				{
					target = &piece;
					seen = &seenPiece;
				}
				else if (key == "total_size")
				{
					target = &totalSize;
					seen = &seenTotal;
				}
				else
					return 0;
				auto [number, consumed] = ExtractInteger (value);
				if (consumed)
				{
					if (*seen) duplicate = true;
					*seen = true;
					*target = number;
				}
				return consumed;
			});
		if (!payloadLen || payloadLen > len || duplicate || !seenType || !seenPiece || msgType < 0 || piece < 0) return;
		// BEP 9 requires unknown message kinds to be ignored.
		if (msgType > 2) return;
		if (static_cast<uint64_t> (piece) > std::numeric_limits<size_t>::max () / REQUEST_BLOCK_SIZE) return;
		const auto index = static_cast<size_t> (piece);
		const auto now = i2p::util::GetMonotonicSeconds ();
		auto & download = m_Torrent->GetMetadataDownload ();
		if (msgType == 0)
		{
			if (payloadLen != len) return;
			if (auto tunnel = GetTorrentsTunnel ()) ReplyMetadataLayered (index, *tunnel);
			return;
		}
		if (m_Torrent->IsValid ()) return;
		if (msgType == 2)
		{
			if (payloadLen == len && download.Reject (m_MetadataOwner, index, now))
				Terminate (); // another source must supply the released block
			return;
		}
		if (!seenTotal || totalSize <= 0 || static_cast<uint64_t> (totalSize) != m_RemoteMetadataSize) return;
		const auto result = download.Receive (m_MetadataOwner, index, m_RemoteMetadataSize,
			std::span<const uint8_t> (buf + payloadLen, len - payloadLen), m_Torrent->GetInfoHash (), now);
		if (result == MetadataDownload::Result::Accepted)
			RequestUtMetadata ();
		else if (result == MetadataDownload::Result::HashMismatch)
		{
			LogPrint (eLogWarning, "Torrents: Downloaded metadata failed info-hash verification");
			// Shared input cannot identify the corrupt contributor. Retain the
			// peers and retry only after the torrent's bounded cooldown.
		}
		else if (result == MetadataDownload::Result::Complete)
		{
			auto info = download.TakeVerified ();
			const auto bytes = std::string_view (reinterpret_cast<const char *> (info.data ()), info.size ());
			if (auto tunnel = GetTorrentsTunnel ()) tunnel->UpdateTorrentInfo (m_Torrent, bytes);
			// Reconnect metadata-era peers to receive correctly sized bitfields.
			for (const auto & connection : m_Torrent->GetConnections ()) connection->Close ();
			Terminate ();
		}
	}

	void PeerConnection::RequestUtMetadata ()
	{
		if (!CanWriteToStream () || !m_Torrent || m_Torrent->IsValid () || m_Torrent->IsStopped ()
			|| m_Torrent->IsRemoved () || !m_RemoteMsgIDUtMetadata || !m_RemoteMetadataSize)
			return;
		if (!m_MetadataOwner) m_MetadataOwner = m_Torrent->AllocateMetadataOwner ();
		auto piece = m_Torrent->GetMetadataDownload ().Request (
			m_MetadataOwner, m_RemoteMetadataSize, i2p::util::GetMonotonicSeconds ());
		if (piece)
			SendExtendedMsg (m_RemoteMsgIDUtMetadata,
				CreateDictionary ({ { "msg_type", CreateInteger (0) }, { "piece", CreateInteger (*piece) } }));
	}

	void PeerConnection::HandleI2PPEXExtension (const uint8_t * buf, size_t len)
	{
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || !m_Torrent || m_Torrent->IsPrivate () || m_Torrent->IsStopped () || m_Torrent->IsRemoved ())
			return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		if (m_Torrent->IsComplete () && !tunnel->NeedsCommentDiscovery (m_Torrent, now)) return;
		if (!m_PexReceiveWindow || now >= m_PexReceiveWindow + PEER_PEX_RECEIVE_WINDOW)
		{
			m_PexReceiveWindow = now;
			m_PexReceiveMessages = 0;
			m_PexReceivePeers = 0;
		}
		if (m_PexReceiveMessages++ >= MAX_PEX_RECEIVE_MESSAGES) return;
		auto decoded = DecodePEXAdded (std::string_view ((const char *)buf, len));
		if (decoded.malformed)
		{
			LogPrint (eLogDebug, "Torrents: Malformed I2P_PEX message ignored");
			return;
		}
		if (decoded.peers.empty ()) return;
		// The decoder already bounds one message; the window bounds the total
		// number of new destinations a peer may contribute per minute.
		std::unordered_set<i2p::data::IdentHash> newPeers;
		for (const auto & peer : decoded.peers)
		{
			if (m_PexReceivePeers >= MAX_PEX_RECEIVE_PEERS) break;
			if (newPeers.insert (peer).second) ++m_PexReceivePeers;
		}
		if (newPeers.empty ()) return;
		LogPrint (eLogDebug, "Torrents: I2P_PEX ", newPeers.size (), " new peers received");
		tunnel->ConnectToNewPeers (m_Torrent, newPeers, ePeerConnectionOriginPEX);
	}

	void PeerConnection::HandleI2PDHTExtension (const uint8_t * buf, size_t len)
	{
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || !tunnel->SupportsDHT () || !m_Torrent || m_Torrent->IsPrivate () || m_Torrent->IsStopped ()
			|| m_Torrent->IsRemoved ())
			return;
		auto decoded = DecodeDHTHint (std::string_view ((const char *)buf, len));
		if (decoded.malformed || !decoded.port) return;
		// Only an established connection with a transport-authenticated
		// remote destination may seed a DHT query: the hint itself is
		// unauthenticated, so it is never allowed to point a ping at some
		// other identity.
		if (!m_IsEstablished) return;
		auto ident = GetRemoteIdentHash ();
		if (!ident || ident->IsZero ()) return;
		if (decoded.rportMismatch)
		{
			// "rport" is informational (Java uses "port"); a stale or unrelated
			// value must not discard an otherwise valid hint.
			LogPrint (eLogDebug, "Torrents: i2p_dht rport does not follow port; using port ", *decoded.port);
		}
		// A connected peer may advertise its DHT endpoint once per throttle
		// window. The port may change after a legitimate restart, but
		// repeated messages must not fill the pending-query table.
		const auto now = i2p::util::GetMonotonicSeconds ();
		if (m_LastDHTHintTime && now < m_LastDHTHintTime + PEER_DHT_HINT_INTERVAL) return;
		m_LastDHTHintTime = now;
		tunnel->SendDHTPingQuery (*ident, *decoded.port);
	}

	void PeerConnection::NotifyPEXPeers ()
	{
		if (!m_Torrent || m_Torrent->IsPrivate () || m_Torrent->IsStopped () || m_Torrent->IsRemoved ()
			|| !m_RemoteMsgIDI2PPEX || !m_Stream)
			return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		// One announcement per interval per connection. The handshake path
		// used to call this unconditionally: a repeated handshake cleared the
		// bounded "already announced" set and re-sent the message, turning a
		// single frame into unbounded wire amplification.
		if (m_LastPEXTime && now < m_LastPEXTime + PEER_PEX_SEND_INTERVAL) return;
		// The set of destinations already announced on this connection is
		// bounded. When it fills up it is cleared, which restarts the
		// rotation instead of growing for the lifetime of the connection.
		if (m_SentPEXPeers.size () >= MAX_PEX_TRACKED_PEERS) m_SentPEXPeers.clear ();
		std::string hashes;
		size_t count = 0;
		for (const auto & conn : m_Torrent->GetConnections ())
		{
			if (!conn || conn.get () == this) continue;
			if (!conn->IsEstablished ()) continue;
			// A peer that never sent a bitfield is not a known seed: an empty
			// bitfield is `.all()` as well, so `.all()` alone skipped every new
			// peer.
			if (conn->IsRemoteSeed ()) continue;

			auto ident = conn->GetRemoteIdentHash ();
			if (!ident) continue;
			if (!m_SentPEXPeers.insert (*ident).second) continue;
			hashes.append (reinterpret_cast<const char *> (ident->data ()), i2p::data::IdentHash::len);
			if (++count >= MAX_PEX_PEERS_PER_MESSAGE || m_SentPEXPeers.size () >= MAX_PEX_TRACKED_PEERS) break;
		}
		m_LastPEXTime = now;
		if (hashes.empty ()) return;
		SendExtendedMsg (
			m_RemoteMsgIDI2PPEX, CreateDictionary ({ { "added", CreateByteString (std::string_view (hashes)) } }));
	}

	void PeerConnection::SendDHTPortAdvertisement ()
	{
		if (!m_Torrent || m_Torrent->IsPrivate () || m_Torrent->IsStopped () || m_Torrent->IsRemoved ()) return;
		// Peer advertisement is only meaningful to a peer that negotiated the
		// extension and only from a node that runs a DHT at all.
		if (!m_RemoteMsgIDI2PDHT) return;
		auto tunnel = GetTorrentsTunnel ();
		if (!tunnel || !tunnel->SupportsDHT ()) return;
		// Own per-connection interval: the handshake is not a reliable
		// "once".
		const auto now = i2p::util::GetMonotonicSeconds ();
		if (m_LastDHTAdvertisementTime && now < m_LastDHTAdvertisementTime + PEER_DHT_ADVERTISE_INTERVAL) return;
		m_LastDHTAdvertisementTime = now;
		auto [port, rport] = tunnel->GetDHTPorts ();
		SendExtendedMsg (m_RemoteMsgIDI2PDHT,
			CreateDictionary ({ { "port", CreateInteger (port) }, { "rport", CreateInteger (rport) } }));
	}

	std::optional<RequestedBlockLease> PeerConnection::GetNextBlockToRequest ()
	{
		auto block = m_Torrent->SelectNextBlockToRequest (shared_from_this (), true); // skip already requested pieces
		if (block) return block;
		// try to get block from requested by another connection piece
		auto block1 = m_Torrent->m_InOrder ? std::optional<RequestedBlockLease> { }
										   : m_Torrent->SelectNextBlockToRequest (shared_from_this (), false);
		if (block1) return block1;
		if (auto shared = m_Torrent->SelectEndGameBlock (*this)) return shared;
		m_LastRequestedPiece = { };
		RefreshInterest ();
		return { };
	}

	bool PeerConnection::IsDownloadBudgetLimited () const
	{
		const auto tunnel = GetTorrentsTunnel ();
		return tunnel && m_Torrent
			&& AnyTorrentBudgetLimited (
				tunnel->m_DownloadBudget, m_Torrent->m_LayeredDownloadBudget, m_LayeredDownloadBudget);
	}

	uint64_t PeerConnection::GetRequestPipelineLimitRate () const
	{
		uint64_t limit = 0;
		const auto merge = [&limit] (uint64_t rate)
		{
			if (rate && (!limit || rate < limit)) limit = rate;
		};
		if (const auto tunnel = GetTorrentsTunnel ()) merge (tunnel->m_DownloadBudget.Rate ());
		if (m_Torrent) merge (m_Torrent->m_ConfiguredDownloadRate);
		merge (m_ConfiguredDownloadRate);
		return limit;
	}

	void PeerConnection::AdvanceRequestPipeline (uint64_t nowMilliseconds)
	{
		if (!m_IsEstablished || !m_Torrent || m_Torrent->IsStopped () || m_Torrent->IsRemoved ()
			|| m_Torrent->IsComplete () || m_RequestRetirementTimedOut
			|| m_UploadClosing.load (std::memory_order_acquire))
			return;
		m_RequestPipeline.SetMaximum (std::min<size_t> (m_MaxNumRequests, MAX_NUM_REQUESTS));
		if (!nowMilliseconds) nowMilliseconds = i2p::util::GetMonotonicMilliseconds ();
		m_RequestPipeline.OnRequestOpportunity (
			nowMilliseconds, GetDownloadRate (), GetRequestPipelineLimitRate (), false);
	}

	bool PeerConnection::RequestNextBlocks ()
	{
		return RequestNextBlocksInternal (true, 0);
	}

	bool PeerConnection::RequestNextBlocksInternal (bool allowBootstrap, uint64_t nowMilliseconds)
	{
		// Draining a final HAVE or UNCHOKE must not reserve a block
		// for a request that can no longer go out on the wire.
		if (!CanSendMessage () || !m_IsEstablished || m_IsChoked || !m_Torrent || m_Torrent->IsStopped ()
			|| m_Torrent->IsRemoved () || m_Torrent->IsComplete () || m_RequestRetirementTimedOut)
			return false;
		if (m_MaxNumRequests > MAX_NUM_REQUESTS)
		{
			LogPrint (eLogError, "Torrents: Max number or requests ", m_MaxNumRequests, " exceeds ", MAX_NUM_REQUESTS);
			m_MaxNumRequests = MAX_NUM_REQUESTS;
		}
		m_RequestPipeline.SetMaximum (m_MaxNumRequests);
		if (!m_MaxNumRequests) return false;
		// Bootstrap only a zero target; explicit block/unchoke events
		// advance the controller before calling the refill-only path.
		if (allowBootstrap && m_RequestPipeline.Target () == 0) AdvanceRequestPipeline (nowMilliseconds);
		const auto tunnel = GetTorrentsTunnel ();
		if (!tunnel && !m_WriteObserverForTesting) return false;
		const bool limited = tunnel
			&& AnyTorrentBudgetLimited (
				tunnel->m_DownloadBudget, m_Torrent->m_LayeredDownloadBudget, m_LayeredDownloadBudget);
		const size_t target = m_RequestPipeline.Target ();
		if (!target)
		{
			if (limited) m_DownloadDemand.waiting = true;
			return false;
		}
		if (m_NumRequests >= target) return false;
		uint8_t buf[REQUEST_MSG_LENGTH * MAX_NUM_REQUESTS];
		size_t bufOffset = 0;
		const auto now = i2p::util::GetMonotonicSeconds ();
		const auto previousPiece = m_LastRequestedPiece;
		auto firstStaged = m_OutgoingRequests.end ();
		bool staged = false;
		auto rollbackBatch = i2p::modern::ScopeExit (
			[&]
			{
				if (!staged) return;
				for (auto it = firstStaged; it != m_OutgoingRequests.end ();)
				{
					m_Torrent->GetPiece (static_cast<int> (it->index)).ReleaseBlock (it->offset, it->epoch);
					it = m_OutgoingRequests.erase (it);
					if (m_NumRequests) --m_NumRequests;
				}
				m_LastRequestedPiece = previousPiece;
			});
		while (m_NumRequests < target)
		{
			// Wait without holding a piece lease. A grant covers
			// one block, including a short final block.
			if (limited && !std::exchange (m_DownloadDemand.admitted, false))
			{
				m_DownloadDemand.waiting = true;
				break;
			}
			auto nextBlock = GetNextBlockToRequest ();
			if (!nextBlock) break;
			auto [index, offset, len, epoch] = *nextBlock;
			auto & piece = m_Torrent->GetPiece (static_cast<int> (index));
			// Selection owns a block before the list node can allocate. Keep
			// its original epoch until the outgoing ledger accepts it.
			auto releaseSelection
				= i2p::modern::ScopeExit ([&piece, offset, epoch] { piece.ReleaseBlock (offset, epoch); });
			// A terminal Fast response cannot distinguish tuple reuse. Give
			// this block to another peer until the old authority retires.
			if (std::any_of (m_OutgoingRequests.begin (), m_OutgoingRequests.end (),
					[index, offset] (const OutgoingRequest & request)
					{ return request.index == index && request.offset == offset; }))
				break;
			if (m_BeforeRequestAdmissionForTesting) m_BeforeRequestAdmissionForTesting ();
			if (tunnel
				&& !TryChargeTorrentBudgets (i2p::util::GetMonotonicMilliseconds (), len, tunnel->m_DownloadBudget,
					m_Torrent->m_LayeredDownloadBudget, m_LayeredDownloadBudget))
			{
				m_DownloadDemand.waiting = true;
				// Budget refusal is throttled progress; floor at zero.
				m_RequestPipeline.Backoff ();
				break;
			}
			m_OutgoingRequests.push_back (OutgoingRequest { index, offset, len, epoch, now });
			if (!staged)
			{
				firstStaged = std::prev (m_OutgoingRequests.end ());
				staged = true;
			}
			++m_NumRequests;
			releaseSelection.dismiss ();
			FillRequestMsg (buf + bufOffset, index, offset, len);
			bufOffset += REQUEST_MSG_LENGTH;
			if (m_LastRequestedPiece.index != static_cast<int> (index) || m_LastRequestedPiece.epoch != epoch)
				m_LastRequestedPiece = { epoch, static_cast<int> (index), false };
		}
		// Once submission begins a thrown stream operation does not prove
		// that no frame reached the wire. Retain the admitted response slots.
		rollbackBatch.dismiss ();
		if (bufOffset > 0) WriteToStream (buf, bufOffset);
		return bufOffset > 0;
	}

	void PeerConnection::ReleaseOutgoingRequest (uint32_t index, uint32_t offset, size_t length)
	{
		if (!m_Torrent) return;
		auto found = std::find_if (m_OutgoingRequests.begin (), m_OutgoingRequests.end (),
			[index, offset, length] (const OutgoingRequest & block)
			{ return block.index == index && block.offset == offset && block.length == length; });
		if (found == m_OutgoingRequests.end ()) return;
		const auto epoch = found->epoch;
		const bool released = found->cancelled;
		m_OutgoingRequests.erase (found);
		if (!released && index < m_Torrent->GetNumPieces ())
			m_Torrent->GetPiece (static_cast<int> (index)).ReleaseBlock (offset, epoch);
		if (m_NumRequests) --m_NumRequests;
	}

	void PeerConnection::ReleaseOutgoingRequests (bool notify)
	{
		if (notify && m_IsFast)
		{
			const auto now = i2p::util::GetMonotonicSeconds ();
			std::array<RequestedBlock, MAX_NUM_REQUESTS> cancelled;
			size_t count = 0;
			bool cancelledAny = false;
			for (auto & block : m_OutgoingRequests)
			{
				if (block.cancelled) continue;
				cancelledAny = true;
				if (m_Torrent && block.index < m_Torrent->GetNumPieces ())
					m_Torrent->GetPiece (static_cast<int> (block.index)).ReleaseBlock (block.offset, block.epoch);
				block.cancelled = true;
				block.cancelledAt = now;
				if (count < cancelled.size ())
					cancelled[count++] = { block.index, block.offset, block.length };
				else
				{
					// Fail closed if the admission invariant broke.
					m_RequestRetirementTimedOut = true;
				}
			}
			if (cancelledAny) m_RequestPipeline.Backoff ();
			// All leases are retired before fallible frame submission.
			for (size_t i = 0; i < count; ++i)
			{
				const auto [index, offset, length] = cancelled[i];
				SendCancelMsg (index, offset, length);
			}
			return;
		}
		// Retire every lease before fallible wire notification. Splicing
		// cannot allocate, and partial submission cannot resurrect entries.
		std::list<OutgoingRequest> retired;
		retired.splice (retired.end (), m_OutgoingRequests);
		m_NumRequests = 0;
		if (m_Torrent)
			for (const auto & block : retired)
				if (!block.cancelled && block.index < m_Torrent->GetNumPieces ())
					m_Torrent->GetPiece (static_cast<int> (block.index)).ReleaseBlock (block.offset, block.epoch);
		if (notify && !retired.empty ()) m_RequestPipeline.Backoff ();
		if (notify)
			for (const auto & block : retired) SendCancelMsg (block.index, block.offset, block.length);
	}

	bool PeerConnection::ReleaseExpiredOutgoingRequests (uint64_t now)
	{
		if (!m_Torrent || m_OutgoingRequests.empty ()) return false;
		bool released = false;
		for (auto it = m_OutgoingRequests.begin (); it != m_OutgoingRequests.end ();)
		{
			if (it->cancelled)
			{
				// A Fast peer cannot hold response slots indefinitely by sending
				// keep-alives while ignoring CANCEL's required terminal reply.
				if (now >= it->cancelledAt && now - it->cancelledAt >= PEER_REQUEST_TIMEOUT)
					m_RequestRetirementTimedOut = true;
				++it;
				continue;
			}
			if (!ShouldExpireOutgoingRequest (it->requestedAt, now, PEER_REQUEST_TIMEOUT))
			{
				++it;
				continue;
			}
			const auto block = *it;
			if (block.index < m_Torrent->GetNumPieces ())
				m_Torrent->GetPiece (static_cast<int> (block.index)).ReleaseBlock (block.offset, block.epoch);
			if (m_IsFast)
			{
				it->cancelled = true;
				it->cancelledAt = now;
				++it;
			}
			else
			{
				it = m_OutgoingRequests.erase (it);
				if (m_NumRequests) --m_NumRequests;
			}
			released = true;
			SendCancelMsg (block.index, block.offset, block.length);
		}
		if (released)
		{
			m_RequestPipeline.Backoff ();
			if (!m_Torrent->IsStopped ()) RequestNextBlocksInternal (false, 0);
		}
		return released;
	}

	std::optional<i2p::data::IdentHash> PeerConnection::GetRemoteIdentHash () const
	{
		if (m_Stream)
		{
			auto ident = m_Stream->GetRemoteIdentity ();
			if (ident) return ident->GetIdentHash ();
		}
		return { };
	}
}
}

#endif // NO_TORRENTS
