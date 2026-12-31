/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: hash-named runtime artifact storage.
 *
 * Implements the data-storage worker, which owns the typed runtime
 * artifact directories and has no network capability, plus its
 * generation-fenced client. Writes and removals use the same validated
 * atomic replacement as the fixed-file router storage: an
 * owner/mode/nlink checked target, a bounded fixed staging slot, fsync
 * of the file and its directory, and no pathname resolution through a
 * symlink. Private reads have a separate, closed class table and one
 * bounded snapshot. General paths and router keys remain excluded.
 */

#include "DataStorage.h"
#include "Credentials.h"
#include "Protocol.h"
#include <algorithm>

namespace i2p::privsep
{
void StorageClientRestart::Reset (std::chrono::steady_clock::time_point now) noexcept
{
	m_Attempts = 0;
	m_Backoff = MIN_BACKOFF;
	m_ReadyAt = { };
	m_NextAttempt = now;
	m_Ready = false;
}

void StorageClientRestart::NoteReady (std::chrono::steady_clock::time_point now) noexcept
{
	if (m_Attempts >= MAX_ATTEMPTS) return;
	m_ReadyAt = now;
	m_Ready = true;
}

bool StorageClientRestart::NoteStable (std::chrono::steady_clock::time_point now) noexcept
{
	if (m_Attempts >= MAX_ATTEMPTS || !m_Ready || now - m_ReadyAt < STABLE_PERIOD) return false;
	Reset (now);
	NoteReady (now);
	return true;
}

bool StorageClientRestart::RecordFailure (std::chrono::steady_clock::time_point now) noexcept
{
	// An exhausted owner cannot be revived by elapsed time or a late reply.
	if (m_Attempts >= MAX_ATTEMPTS) return false;
	m_Ready = false;
	++m_Attempts;
	m_NextAttempt = now + m_Backoff;
	const auto cap = std::chrono::duration_cast<std::chrono::milliseconds> (MAX_BACKOFF);
	m_Backoff = std::min (m_Backoff * 2, cap);
	return m_Attempts < MAX_ATTEMPTS;
}

bool StorageClientRestart::CanAttempt (std::chrono::steady_clock::time_point now) const noexcept
{
	return m_Attempts < MAX_ATTEMPTS && now >= m_NextAttempt;
}
}

#ifndef _WIN32

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <fcntl.h>
#include <limits>
#include <mutex>
#include <optional>
#include <openssl/crypto.h>
#include "FS.h"
#include "Modern.h"
#include "PrivateFilePublication.h"
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "LinuxSandbox.h"
#include "OpenBSDSandbox.h"
#if defined(__FreeBSD__)
#include "FreeBSDSandbox.h"
#endif
#include "Worker.h"

namespace i2p::privsep
{
namespace
{
	constexpr unsigned STAGING_SLOTS = 8;
	constexpr int REQUEST_TIMEOUT_MS = 5000;

	/*
	 * Canonical name codecs.
	 *
	 * These deliberately do not call the core library: this archive must
	 * stay linkable without it, and the worker must not inherit core
	 * state. The alphabets are the I2P substitutions (base64 with '-' and
	 * '~') and the lower-case base32 alphabet. `test-datastorage-protocol`
	 * pins these helpers against libi2pd's Base codec so the two cannot
	 * drift.
	 */
	constexpr char BASE64_TABLE[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-~";
	constexpr char BASE32_TABLE[] = "abcdefghijklmnopqrstuvwxyz234567";

	constexpr std::array<int8_t, 256> BuildReverse (const char * table, size_t size)
	{
		std::array<int8_t, 256> reverse { };
		reverse.fill (-1);
		for (size_t i = 0; i < size; ++i) reverse[static_cast<uint8_t> (table[i])] = static_cast<int8_t> (i);
		return reverse;
	}
	constexpr auto BASE64_REVERSE = BuildReverse (BASE64_TABLE, 64);
	constexpr auto BASE32_REVERSE = BuildReverse (BASE32_TABLE, 32);

	std::string EncodeBase64 (const uint8_t * in, size_t size)
	{
		// Encode each three-byte group as four six-bit symbols. The final
		// one- or two-byte group uses the I2P alphabet and '=' padding.
		std::string out;
		out.reserve ((size + 2) / 3 * 4);
		size_t pos = 0;
		for (; pos + 2 < size; pos += 3)
		{
			const uint32_t value
				= (static_cast<uint32_t> (in[pos]) << 16) | (static_cast<uint32_t> (in[pos + 1]) << 8) | in[pos + 2];
			out.push_back (BASE64_TABLE[(value >> 18) & 0x3f]);
			out.push_back (BASE64_TABLE[(value >> 12) & 0x3f]);
			out.push_back (BASE64_TABLE[(value >> 6) & 0x3f]);
			out.push_back (BASE64_TABLE[value & 0x3f]);
		}
		if (pos + 1 == size)
		{
			const uint32_t value = static_cast<uint32_t> (in[pos]) << 16;
			out.push_back (BASE64_TABLE[(value >> 18) & 0x3f]);
			out.push_back (BASE64_TABLE[(value >> 12) & 0x3f]);
			out.append ("==");
		}
		else if (pos + 2 == size)
		{
			const uint32_t value = (static_cast<uint32_t> (in[pos]) << 16) | (static_cast<uint32_t> (in[pos + 1]) << 8);
			out.push_back (BASE64_TABLE[(value >> 18) & 0x3f]);
			out.push_back (BASE64_TABLE[(value >> 12) & 0x3f]);
			out.push_back (BASE64_TABLE[(value >> 6) & 0x3f]);
			out.push_back ('=');
		}
		return out;
	}

	/* Decode a padded I2P-base64 string; returns the byte count or -1. */
	int DecodeBase64 (std::string_view text, uint8_t * out, size_t outSize)
	{
		if (text.empty () || text.size () % 4 != 0) return -1;
		size_t padding = 0;
		if (text.ends_with ("=="))
			padding = 2;
		else if (text.back () == '=')
			padding = 1;
		const size_t encoded = text.size () - padding;
		for (size_t i = 0; i < encoded; ++i)
			if (BASE64_REVERSE[static_cast<uint8_t> (text[i])] < 0) return -1;
		for (size_t i = encoded; i < text.size (); ++i)
			if (text[i] != '=') return -1;
		const size_t decoded = text.size () / 4 * 3 - padding;
		if (decoded > outSize) return -1;
		size_t written = 0;
		for (size_t i = 0; i < text.size (); i += 4)
		{
			uint32_t value = 0;
			for (size_t j = 0; j < 4; ++j)
			{
				const auto ch = static_cast<uint8_t> (text[i + j]);
				const int part = ch == '=' ? 0 : BASE64_REVERSE[ch];
				if (part < 0) return -1;
				value = (value << 6) | static_cast<uint32_t> (part);
			}
			if (written < decoded) out[written++] = static_cast<uint8_t> (value >> 16);
			if (written < decoded) out[written++] = static_cast<uint8_t> (value >> 8);
			if (written < decoded) out[written++] = static_cast<uint8_t> (value);
		}
		return static_cast<int> (written);
	}

	std::string EncodeBase32 (const uint8_t * in, size_t size)
	{
		if (!size) return { };
		// Emit five-bit symbols from the input bit stream. A partial final
		// symbol is zero-filled; this name format has no '=' padding.
		std::string out;
		out.reserve ((size * 8 + 4) / 5);
		size_t pos = 1;
		unsigned bits = 8;
		unsigned tmp = in[0];
		while (bits > 0 || pos < size)
		{
			if (bits < 5)
			{
				if (pos < size)
				{
					tmp <<= 8;
					tmp |= in[pos] & 0xff;
					++pos;
					bits += 8;
				}
				else
				{
					tmp <<= (5 - bits);
					bits = 5;
				}
			}
			bits -= 5;
			out.push_back (BASE32_TABLE[(tmp >> bits) & 0x1f]);
		}
		return out;
	}

	/* Decode a lower-case base32 string; returns the byte count or -1. */
	int DecodeBase32 (std::string_view text, uint8_t * out, size_t outSize)
	{
		unsigned tmp = 0, bits = 0;
		size_t written = 0;
		for (auto ch : text)
		{
			const int value = BASE32_REVERSE[static_cast<uint8_t> (ch)];
			if (value < 0) return -1;
			tmp |= static_cast<unsigned> (value);
			bits += 5;
			if (bits >= 8)
			{
				bits -= 8;
				if (written >= outSize) return -1;
				out[written++] = static_cast<uint8_t> ((tmp >> bits) & 0xff);
			}
			tmp <<= 5;
		}
		return static_cast<int> (written);
	}

	/// Owning descriptor for one directory level of an artifact path.
	/// `Release()` transfers the number to the caller that keeps it (an
	/// opened kind or shard directory, or the worker's root), so ownership
	/// moves explicitly instead of a borrowed `int` being copied.
	struct Fd
	{
		int value = -1;
		Fd () = default;
		explicit Fd (int fd)
			: value (fd)
		{
		}
		Fd (const Fd &) = delete;
		Fd & operator= (const Fd &) = delete;
		~Fd ()
		{
			if (value >= 0) ::close (value);
		}
		int Release ()
		{
			const int fd = value;
			value = -1;
			return fd;
		}
	};

	/*
	 * Resolved location of one artifact: the fixed kind directory, the
	 * optional first-character shard the core already uses, and the file
	 * name.
	 */
	struct TargetLayout
	{
		std::string directory;
		std::string subdirectory;
		std::string shard;
		std::string file;
	};

	/*
	 * Map one canonical artifact name onto the fixed kind directory, the
	 * first-character shard the core's readers already use and the file
	 * name.
	 * The name must already have passed `IsCanonicalArtifactName`: this
	 * helper assumes it contains no separator, NUL or ".." and only copies
	 * it into a component. A non-canonical name, or a kind this worker
	 * does not own, returns false so the request is refused before any
	 * path is opened.
	 */
	bool BuildLayout (i2p::data::StorageArtifact kind, std::string_view name, TargetLayout & out)
	{
		if (!IsCanonicalArtifactName (kind, name)) return false;
		const std::string base (name);
		switch (kind)
		{
		case i2p::data::StorageArtifact::GarlicTags: out = { "tags", { }, { }, base + ".tags" }; return true;
		case i2p::data::StorageArtifact::AddressIdentity:
			out = { "addressbook", { }, std::string ("b") + base.front (), base + ".b32" };
			return true;
		case i2p::data::StorageArtifact::AddressEtag: out = { "addressbook", { }, "etags", base + ".txt" }; return true;
		case i2p::data::StorageArtifact::AddressBookState: out = { "addressbook", { }, { }, base }; return true;
		case i2p::data::StorageArtifact::TunnelProfile:
		case i2p::data::StorageArtifact::TunnelIdentity:
		case i2p::data::StorageArtifact::FamilyReference:
		case i2p::data::StorageArtifact::TrafficArchive:
		case i2p::data::StorageArtifact::NetworkPlan:
		case i2p::data::StorageArtifact::Subscriptions:
		case i2p::data::StorageArtifact::I2PControlCredential:
		case i2p::data::StorageArtifact::BlindCacheFile: out = { ".", { }, { }, base }; return true;
		case i2p::data::StorageArtifact::SybilBlocklist:
			out = { i2p::data::SYBIL_STORAGE_DIR, { }, { }, base };
			return true;
		case i2p::data::StorageArtifact::SybilReport:
			out = { i2p::data::SYBIL_STORAGE_DIR, i2p::data::SYBIL_STORAGE_REPORT_SUBDIR, { }, base };
			return true;
		case i2p::data::StorageArtifact::RouterInfoCache:
			out.directory = "netDb";
			out.shard = std::string ("r") + base.front ();
			out.file = "routerInfo-" + base + ".dat";
			return true;
		case i2p::data::StorageArtifact::PeerProfile:
			out.directory = "peerProfiles";
			out.shard = std::string ("p") + base.front ();
			out.file = "profile-" + base + ".txt";
			return true;
		case i2p::data::StorageArtifact::DestinationKeys:
			out.directory = "destinations";
			out.shard.clear ();
			out.file = base + ".dat";
			return true;
		}
		return false;
	}

	/*
	 * Only write and bootstrap may create a missing directory.
	 * Report absence separately from policy and I/O failures.
	 * Check the entry with AT_SYMLINK_NOFOLLOW and then re-check
	 * through the opened descriptor so a replaced entry between the two
	 * calls is detected.
	 */
	int OpenChildDirectory (
		int root, std::string_view child, bool create = true, bool * missing = nullptr, bool ownerOnly = false)
	{
		if (missing) *missing = false;
		if (child.empty () || child.find ('/') != std::string_view::npos || child.find ('\0') != std::string_view::npos)
			return -1;
		const std::string name (child);
		struct stat named { };
		if (::fstatat (root, name.c_str (), &named, AT_SYMLINK_NOFOLLOW) != 0)
		{
			if (errno != ENOENT) return -1;
			if (!create)
			{
				if (missing) *missing = true;
				return -1;
			}
			if (::mkdirat (root, name.c_str (), 0700) != 0) return -1;
			if (::fstatat (root, name.c_str (), &named, AT_SYMLINK_NOFOLLOW) != 0) return -1;
		}
		if (!S_ISDIR (named.st_mode) || named.st_uid != ::geteuid ()) return -1;
		Fd opened { ::openat (root, name.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) };
		if (opened.value < 0) return -1;
		struct stat actual { };
		if (::fstat (opened.value, &actual) || actual.st_dev != named.st_dev || actual.st_ino != named.st_ino
			|| !S_ISDIR (actual.st_mode) || actual.st_uid != ::geteuid ()
			|| (actual.st_mode & (ownerOnly ? 0077 : 0022)))
			return -1;
		return opened.Release ();
	}

	/*
	 * fstatat with symlinks rejected; returns false on any unexpected
	 * error. */
	bool TargetStatus (int directory, const std::string & file, struct stat & status, bool & exists)
	{
		exists = false;
		if (::fstatat (directory, file.c_str (), &status, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
		exists = true;
		return true;
	}

	bool AtomicArtifactWrite (int root, const TargetLayout & layout, i2p::data::StorageArtifact kind,
		std::string_view name, std::string_view bytes)
	{
		if (!ValidArtifactSize (kind, name, bytes.size ())) return false;
		if (kind == i2p::data::StorageArtifact::PeerProfile && bytes == i2p::data::PROFILE_CACHE_ABSENT)
			return false;
		const bool privateDirs
			= kind == i2p::data::StorageArtifact::SybilBlocklist || kind == i2p::data::StorageArtifact::SybilReport;
		Fd kindDirectory { OpenChildDirectory (root, layout.directory, false, nullptr, privateDirs) };
		if (kindDirectory.value < 0) return false;
		int directory = kindDirectory.value;
		Fd subdirectory;
		if (!layout.subdirectory.empty ())
		{
			subdirectory.value = OpenChildDirectory (directory, layout.subdirectory, false, nullptr, privateDirs);
			if (subdirectory.value < 0) return false;
			directory = subdirectory.value;
		}
		Fd shardDirectory;
		if (!layout.shard.empty ())
		{
			shardDirectory.value = OpenChildDirectory (directory, layout.shard);
			if (shardDirectory.value < 0) return false;
			directory = shardDirectory.value;
		}
		const bool createOnly = i2p::data::RequiresNewArtifact (kind);
#if defined(__FreeBSD__)
		const auto access
			= createOnly ? FreeBSDStorageAccess::PublishInDirectory : FreeBSDStorageAccess::ReplaceInDirectory;
		if (!LimitFreeBSDStorageAccess (directory, access)) return false;
#endif
		struct stat target { };
		bool exists = false;
		if (!TargetStatus (directory, layout.file, target, exists)) return false;
		if (exists && createOnly) return false;
		if (exists && !AcceptsArtifactTarget (S_ISREG (target.st_mode), target.st_uid, ::geteuid (), target.st_nlink))
			return false;
		// One request is in flight at a time and this process is single
		// threaded, so no staging slot here can belong to a concurrent
		// request of this worker. Stale slots from a killed predecessor are
		// removed first, after the same owner/regular/single-link check, so
		// leftovers can never accumulate or exhaust the fixed namespace.
		for (unsigned slot = 0; slot < STAGING_SLOTS; ++slot)
		{
			const std::string stale = ".openi2pd-artifact-" + std::to_string (slot);
			struct stat staleStatus { };
			bool staleExists = false;
			if (!TargetStatus (directory, stale, staleStatus, staleExists)) return false;
			if (!staleExists) continue;
			if (!AcceptsArtifactTarget (
					S_ISREG (staleStatus.st_mode), staleStatus.st_uid, ::geteuid (), staleStatus.st_nlink)
				|| ::unlinkat (directory, stale.c_str (), 0) != 0)
				return false;
		}
		std::string staging;
		Fd output;
#if defined(__FreeBSD__)
		constexpr int flags = FREEBSD_STORAGE_STAGE_FLAGS;
#else
		constexpr int flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
#endif
		for (unsigned slot = 0; slot < STAGING_SLOTS && output.value < 0; ++slot)
		{
			staging = ".openi2pd-artifact-" + std::to_string (slot);
			output.value = ::openat (directory, staging.c_str (), flags, 0600);
			if (output.value < 0 && errno != EEXIST) return false;
		}
		if (output.value < 0) return false;
#if defined(__FreeBSD__)
		if (!LimitFreeBSDStorageAccess (output.value, FreeBSDStorageAccess::StageFile))
		{
			::unlinkat (directory, staging.c_str (), 0);
			return false;
		}
#endif
		size_t done = 0;
		while (done < bytes.size ())
		{
			const auto count = ::write (output.value, bytes.data () + done, bytes.size () - done);
			if (count < 0 && errno == EINTR) continue;
			if (count <= 0)
			{
				::unlinkat (directory, staging.c_str (), 0);
				return false;
			}
			done += static_cast<size_t> (count);
		}
		// An I/O error can surface on close even after a flush. Never
		// acknowledge publication before the staging file is closed.
#if defined(__FreeBSD__)
		constexpr bool verifyStaging = true;
#else
		const bool verifyStaging = createOnly;
#endif
		// Regular-file durability remains strict; only SyncDirectory below
		// applies the directory-only portability policy.
		const bool durable = ::fsync (output.value) == 0
			&& (!verifyStaging || i2p::fs::PrivateStagingMatches (directory, staging.c_str (), output.value, bytes.size ()));
		const bool closed = ::close (output.Release ()) == 0;
		// The second probe rejects unsafe targets. The publication
		// itself must also exclude a concurrent identity creator.
		struct stat current { };
		bool currentExists = false;
		const bool rechecked = durable && closed && TargetStatus (directory, layout.file, current, currentExists)
			&& (!currentExists
				|| (!createOnly
					&& AcceptsArtifactTarget (
						S_ISREG (current.st_mode), current.st_uid, ::geteuid (), current.st_nlink)));
		const bool published = rechecked
			&& (createOnly ? i2p::fs::PublishNewPrivateFile (directory, staging.c_str (), layout.file.c_str ())
						   : ::renameat (directory, staging.c_str (), directory, layout.file.c_str ()) == 0);
		if (!published)
		{
			::unlinkat (directory, staging.c_str (), 0);
			return false;
		}
		return i2p::fs::SyncDirectory (directory);
	}

	bool RemoveArtifact (int root, const TargetLayout & layout, i2p::data::StorageArtifact kind)
	{
		bool missing = false;
		const bool privateDirs
			= kind == i2p::data::StorageArtifact::SybilBlocklist || kind == i2p::data::StorageArtifact::SybilReport;
		Fd kindDirectory { OpenChildDirectory (root, layout.directory, false, &missing, privateDirs) };
		if (kindDirectory.value < 0) return missing;
		int directory = kindDirectory.value;
		Fd subdirectory;
		if (!layout.subdirectory.empty ())
		{
			subdirectory.value = OpenChildDirectory (directory, layout.subdirectory, false, &missing, privateDirs);
			if (subdirectory.value < 0) return missing;
			directory = subdirectory.value;
		}
		Fd shardDirectory;
		if (!layout.shard.empty ())
		{
			shardDirectory.value = OpenChildDirectory (directory, layout.shard, false, &missing);
			if (shardDirectory.value < 0) return missing;
			directory = shardDirectory.value;
		}
#if defined(__FreeBSD__)
		if (!LimitFreeBSDStorageAccess (directory, FreeBSDStorageAccess::RemoveInDirectory)) return false;
#endif
		struct stat target { };
		bool exists = false;
		if (!TargetStatus (directory, layout.file, target, exists)) return false;
		// Removing an absent artifact succeeds: the typed operation is
		// idempotent, and a failed cleanup must not block a later retry.
		if (!exists) return true;
		if (!AcceptsArtifactTarget (S_ISREG (target.st_mode), target.st_uid, ::geteuid (), target.st_nlink))
			return false;
		if (kind == i2p::data::StorageArtifact::DestinationKeys && (target.st_mode & 0077)) return false;
		return ::unlinkat (directory, layout.file.c_str (), 0) == 0 && i2p::fs::SyncDirectory (directory);
	}

	/*
	 * Enumerate canonical Sybil report leaves in the pre-created
	 * results directory. Noncanonical, unsafe, link or wrong-mode
	 * entries are ignored. Output is newest-first, bounded and marks
	 * truncation when more entries exist than can be returned.
	 */
	bool ListSybilReportsInDirectory (int root, std::vector<uint64_t> & epochs, bool & truncated)
	{
		epochs.clear ();
		truncated = false;
		bool missing = false;
		Fd base { OpenChildDirectory (root, i2p::data::SYBIL_STORAGE_DIR, false, &missing, true) };
		if (base.value < 0) return missing;
		Fd results { OpenChildDirectory (base.value, i2p::data::SYBIL_STORAGE_REPORT_SUBDIR, false, &missing, true) };
		if (results.value < 0) return missing;
#if defined(__FreeBSD__)
		if (!LimitFreeBSDStorageAccess (results.value, FreeBSDStorageAccess::ReadDirectory)) return false;
#endif
		DIR * dir = ::fdopendir (results.value);
		if (!dir) return false;
		const int dirFd = results.Release ();
		auto closeDir = i2p::modern::ScopeExit ([dir] () noexcept { ::closedir (dir); });
		size_t scanned = 0;
		bool scanTruncated = false;
		std::vector<uint64_t> found;
		while (true)
		{
			errno = 0;
			const auto * entry = ::readdir (dir);
			if (!entry)
			{
				if (errno != 0) return false;
				break;
			}
			if (std::strcmp (entry->d_name, ".") == 0 || std::strcmp (entry->d_name, "..") == 0) continue;
			if (scanned >= i2p::data::SYBIL_STORAGE_REPORT_SCAN_LIMIT)
			{
				scanTruncated = true;
				break;
			}
			++scanned;
			const auto epoch = i2p::data::ParseSybilStorageReportEpoch (std::string_view (entry->d_name));
			if (!epoch) continue;
			struct stat status { };
			if (::fstatat (dirFd, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) continue;
			if (!S_ISREG (status.st_mode) || status.st_nlink != 1
				|| (status.st_uid != ::geteuid () && status.st_uid != 0) || (status.st_mode & 0077)
				|| status.st_size <= 0 || status.st_size > static_cast<off_t> (i2p::data::SYBIL_STORAGE_REPORT_MAX))
				continue;
			found.push_back (*epoch);
		}
		std::sort (found.begin (), found.end (), std::greater<uint64_t> ());
		found.erase (std::unique (found.begin (), found.end ()), found.end ());
		if (found.size () > i2p::data::SYBIL_STORAGE_REPORT_LIST_LIMIT)
		{
			found.resize (i2p::data::SYBIL_STORAGE_REPORT_LIST_LIMIT);
			truncated = true;
		}
		if (scanTruncated) truncated = true;
		epochs = std::move (found);
		return true;
	}

	constexpr size_t CHUNK_SIZE = DATA_STORAGE_CHUNK_SIZE;

	// Snapshot exactly one opened private file per transaction. Never
	// reopen between chunks or keep the descriptor after reading.
	struct PrivateSnapshot
	{
		using Clock = std::chrono::steady_clock;
		Clock::time_point deadline = Clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		std::string name;
		std::vector<char> bytes;
		size_t offset = 0;
		uint32_t last = 0;

		~PrivateSnapshot ()
		{
			if (!bytes.empty ()) OPENSSL_cleanse (bytes.data (), bytes.size ());
		}

		bool Load (int root, std::string_view selector, size_t limit)
		{
			name = selector;
			Fd directory, subdirectory, shard;
			TargetLayout layout;
			const char * leaf = name.c_str ();
			const bool router = selector.starts_with (i2p::data::ROUTER_CACHE_INPUT);
			const bool profile = selector.starts_with (i2p::data::PROFILE_CACHE_INPUT);
			const bool cache = router || profile;
			const auto missingProfile = [this]
			{
				const auto absent = i2p::data::PROFILE_CACHE_ABSENT;
				bytes.assign (absent.begin (), absent.end ());
				return true;
			};
			const bool destinationKeys = i2p::data::IsDestinationKeyInput (selector);
			if (cache)
			{
				using i2p::data::StorageArtifact;
				const auto kind = router ? StorageArtifact::RouterInfoCache : StorageArtifact::PeerProfile;
				if (!BuildLayout (kind, selector.substr (3), layout)) return false;
				directory.value = OpenChildDirectory (root, layout.directory, false);
				if (directory.value < 0) return false;
				// A profile shard may not exist yet. Only ENOENT on the
				// initial lookup below a validated root authorizes first
				// use. A failed descriptor check or later race does not.
				bool missing = false;
				shard.value = OpenChildDirectory (directory.value, layout.shard, false, &missing);
				if (shard.value < 0) return profile && missing && missingProfile ();
				root = shard.value;
				leaf = layout.file.c_str ();
			}
			else if (destinationKeys)
			{
				const auto key = selector.substr (
					i2p::data::DESTINATION_KEY_INPUT_PREFIX.size (), i2p::data::DESTINATION_KEY_NAME_SIZE);
				if (!BuildLayout (i2p::data::StorageArtifact::DestinationKeys, key, layout)) return false;
				directory.value = OpenChildDirectory (root, layout.directory, false);
				if (directory.value < 0) return false;
				root = directory.value;
				leaf = layout.file.c_str ();
			}
			else if (selector == "addressbook/notes-v1.txt" || selector == "addressbook/private-v1.txt")
			{
				directory.value = OpenChildDirectory (root, "addressbook", false);
				if (directory.value < 0) return false;
				root = directory.value;
				leaf = selector == "addressbook/notes-v1.txt" ? "notes-v1.txt" : "private-v1.txt";
			}
			else if (selector.starts_with ("family/"))
			{
				directory.value = ::openat (root, "family", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
				struct stat parent { };
				if (directory.value < 0 || ::fstat (directory.value, &parent) || !S_ISDIR (parent.st_mode)
					|| (parent.st_uid && parent.st_uid != ::geteuid ()) || (parent.st_mode & 0022))
					return false;
				root = directory.value;
				leaf += 7;
			}
			else if (selector == i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR)
			{
				using i2p::data::StorageArtifact;
				if (!BuildLayout (StorageArtifact::SybilBlocklist, i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF, layout))
					return false;
				directory.value = OpenChildDirectory (root, layout.directory, false, nullptr, true);
				if (directory.value < 0) return false;
				root = directory.value;
				leaf = layout.file.c_str ();
			}
			else if (selector.starts_with (i2p::data::SYBIL_STORAGE_REPORT_SELECTOR_PREFIX))
			{
				using i2p::data::StorageArtifact;
				if (!BuildLayout (StorageArtifact::SybilReport,
						selector.substr (i2p::data::SYBIL_STORAGE_REPORT_SELECTOR_PREFIX.size ()), layout))
					return false;
				directory.value = OpenChildDirectory (root, layout.directory, false, nullptr, true);
				if (directory.value < 0) return false;
				subdirectory.value = OpenChildDirectory (directory.value, layout.subdirectory, false, nullptr, true);
				if (subdirectory.value < 0) return false;
				root = subdirectory.value;
				leaf = layout.file.c_str ();
			}
#if defined(__FreeBSD__)
			// Only narrow a temporary parent. A fixed root leaf shares
			// the inherited descriptor with subsequent requests.
			if (directory.value >= 0 && !LimitFreeBSDStorageAccess (root, FreeBSDStorageAccess::ReadDirectory))
				return false;
#endif
			Fd file { ::openat (root, leaf, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | O_NOCTTY) };
			if (file.value < 0 && errno == ENOENT && profile) return missingProfile ();
			if (file.value < 0 && errno == ENOENT && destinationKeys)
			{
				const auto absent = i2p::data::DESTINATION_KEY_ABSENT;
				bytes.assign (absent.begin (), absent.end ());
				return true;
			}
			if (file.value < 0 && errno == ENOENT
				&& (selector == i2p::data::TRAFFIC_ARCHIVE_LEAF || selector == i2p::data::FAMILY_REFERENCE_LEAF
					|| selector == i2p::data::I2P_CONTROL_CREDENTIAL_LEAF
					|| selector == i2p::data::BLIND_CACHE_STORAGE_SELECTOR
					|| selector == i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR))
			{
				const auto absent = selector == i2p::data::TRAFFIC_ARCHIVE_LEAF
					? i2p::data::TRAFFIC_ARCHIVE_ABSENT
					: (selector == i2p::data::FAMILY_REFERENCE_LEAF
							  ? i2p::data::FAMILY_REFERENCE_ABSENT
							  : (selector == i2p::data::I2P_CONTROL_CREDENTIAL_LEAF
										? i2p::data::I2P_CONTROL_CREDENTIAL_ABSENT
										: (selector == i2p::data::BLIND_CACHE_STORAGE_SELECTOR
												  ? i2p::data::BLIND_CACHE_STORAGE_ABSENT
												  : i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT)));
				bytes.assign (absent.begin (), absent.end ());
				return true;
			}
			// Only absence at this validated leaf means an empty
			// initial book. A failed parent walk is never absence.
			if (file.value < 0 && errno == ENOENT
				&& (selector == "addressbook/notes-v1.txt" || selector == "addressbook/private-v1.txt"))
			{
				const auto header = selector == "addressbook/notes-v1.txt" ? i2p::data::ADDRESS_NOTES_HEADER
																		   : i2p::data::PRIVATE_BOOK_HEADER;
				bytes.assign (header.begin (), header.end ());
				return true;
			}
#if defined(__FreeBSD__)
			if (!LimitFreeBSDStorageAccess (file.value, FreeBSDStorageAccess::ReadFile)) return false;
#endif
			struct stat st { };
			if (file.value < 0 || ::fstat (file.value, &st) || !S_ISREG (st.st_mode) || st.st_nlink != 1
				|| ((cache || st.st_uid) && st.st_uid != ::geteuid ()) || (st.st_mode & (cache ? 0022 : 0077))
				|| (selector == i2p::data::TRAFFIC_ARCHIVE_LEAF && st.st_size != static_cast<off_t> (limit))
				|| (selector == i2p::data::FAMILY_REFERENCE_LEAF && st.st_size < 70) || st.st_size <= 0
				|| st.st_size > static_cast<off_t> (limit)
				|| (destinationKeys && !i2p::data::ValidDestinationKeyRecord (selector, static_cast<size_t> (st.st_size))))
				return false;
			bytes.resize (static_cast<size_t> (st.st_size));
			size_t used = 0;
			while (used < bytes.size ())
			{
				const auto count = ::read (file.value, bytes.data () + used, bytes.size () - used);
				if (count < 0 && errno == EINTR && Clock::now () < deadline) continue;
				if (count <= 0 || Clock::now () >= deadline) return false;
				used += static_cast<size_t> (count);
			}
			char extra = 0;
			const auto tail = ::read (file.value, &extra, 1);
			OPENSSL_cleanse (&extra, 1);
			struct stat after { };
			const bool stable = tail == 0 && !::fstat (file.value, &after) && after.st_size == st.st_size
				&& after.st_mode == st.st_mode && after.st_uid == st.st_uid && after.st_nlink == 1
#ifdef __APPLE__
				&& after.st_mtimespec.tv_sec == st.st_mtimespec.tv_sec
				&& after.st_mtimespec.tv_nsec == st.st_mtimespec.tv_nsec
				&& after.st_ctimespec.tv_sec == st.st_ctimespec.tv_sec
				&& after.st_ctimespec.tv_nsec == st.st_ctimespec.tv_nsec;
#else
				&& after.st_mtim.tv_sec == st.st_mtim.tv_sec && after.st_mtim.tv_nsec == st.st_mtim.tv_nsec
				&& after.st_ctim.tv_sec == st.st_ctim.tv_sec && after.st_ctim.tv_nsec == st.st_ctim.tv_nsec;
#endif
			if (!stable) return false;
			// An existing file cannot impersonate an absence response.
			const auto equalsAbsent = [&] (std::string_view marker)
			{
				return bytes.size () == marker.size ()
					&& std::equal (bytes.data (), bytes.data () + bytes.size (), marker.begin ());
			};
			if (profile && equalsAbsent (i2p::data::PROFILE_CACHE_ABSENT)) return false;
			if (selector == i2p::data::I2P_CONTROL_CREDENTIAL_LEAF
				&& equalsAbsent (i2p::data::I2P_CONTROL_CREDENTIAL_ABSENT))
				return false;
			if (selector == i2p::data::BLIND_CACHE_STORAGE_SELECTOR
				&& equalsAbsent (i2p::data::BLIND_CACHE_STORAGE_ABSENT))
				return false;
			if (selector == i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR
				&& equalsAbsent (i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT))
				return false;
			return true;
		}
	};

	bool SendPrivateChunk (
		Channel & channel, const Message & request, std::optional<PrivateSnapshot> & snapshot, uint32_t offset)
	{
		const auto deadline = snapshot
			? snapshot->deadline
			: PrivateSnapshot::Clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		const auto total = snapshot ? snapshot->bytes.size () : 0;
		const auto count = snapshot ? std::min (CHUNK_SIZE, total - offset) : 0;
		PayloadWriter length;
		length.WriteU32 (static_cast<uint32_t> (total));
		Message reply { MessageType::PrivateInputReply, request.requestId, request.payload };
		reply.payload.append (length.Data ());
		auto wipe = i2p::modern::ScopeExit (
			[&] () noexcept { OPENSSL_cleanse (reply.payload.data (), reply.payload.size ()); });
		if (snapshot)
		{
			reply.payload.append (snapshot->bytes.data () + offset, count);
			snapshot->last = request.requestId;
			snapshot->offset += count;
			if (snapshot->offset == total) snapshot.reset ();
		}
		return PrivateSnapshot::Clock::now () < deadline && channel.SendUntil (reply, deadline).has_value ();
	}

	// One bounded buffer per authenticated worker generation. A first
	// chunk supersedes abandoned work. Only an exact final chunk may
	// publish, and a missing acknowledgement never triggers replay.
	struct PendingArtifact
	{
		using Clock = std::chrono::steady_clock;
		Clock::time_point deadline = Clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		uint8_t kind = 0;
		std::string name;
		uint32_t last = 0;
		size_t total = 0, used = 0;
		std::unique_ptr<char[]> data;

		~PendingArtifact ()
		{
			// Blind-cache entries may contain secret auth material.
			if (kind == static_cast<uint8_t> (i2p::data::StorageArtifact::GarlicTags)
				|| kind == static_cast<uint8_t> (i2p::data::StorageArtifact::TunnelIdentity)
				|| kind == static_cast<uint8_t> (i2p::data::StorageArtifact::I2PControlCredential)
				|| kind == static_cast<uint8_t> (i2p::data::StorageArtifact::BlindCacheFile))
			{
				volatile char * p = data.get ();
				for (size_t i = 0; i < used; ++i) p[i] = 0;
			}
		}
	};

	bool ApplyArtifact (int root, const TargetLayout & layout, const DataStorageRequestFrame & frame, uint32_t id,
		std::optional<PendingArtifact> & pending)
	{
		const auto kind = static_cast<i2p::data::StorageArtifact> (frame.kind);
		if (frame.payload.empty () || !UsesArtifactChunks (kind))
		{
			pending.reset ();
			if (frame.payload.empty ()) return !IsManagedArtifact (kind) && RemoveArtifact (root, layout, kind);
			return AtomicArtifactWrite (root, layout, kind, frame.name, frame.payload);
		}
		PayloadReader reader (frame.payload);
		const auto total = reader.ReadU32 ();
		const auto offset = reader.ReadU32 ();
		if (!total || !offset || !ValidArtifactSize (kind, frame.name, *total) || *offset > *total
			|| (*total && *offset == *total))
			return false;
		const size_t count = std::min<size_t> (CHUNK_SIZE, *total - *offset);
		const auto bytes = reader.ReadRaw (count);
		if (!bytes || !reader.Done ()) return false;
		if (!*offset)
		{
			auto & current = pending.emplace ();
			current.name = frame.name;
			current.kind = frame.kind;
			current.total = *total;
			current.data = std::make_unique<char[]> (current.total + 1);
		}
		if (!pending || (*offset && id - 1 != pending->last) || pending->kind != frame.kind
			|| pending->name != frame.name || pending->total != *total || pending->used != *offset
			|| PendingArtifact::Clock::now () >= pending->deadline)
			return false;
		if (count) std::memcpy (pending->data.get () + pending->used, bytes->data (), count);
		pending->used += count;
		pending->last = id;
		if (pending->used < pending->total) return true;
		const bool ok = AtomicArtifactWrite (
			root, layout, kind, frame.name, std::string_view (pending->data.get (), pending->total));
		pending.reset ();
		return ok;
	}

	/*
	 * Send the single status reply of one request. It is used for the
	 * configuration acknowledgement, for the result of an operation and
	 * for a local refusal (Busy/Rejected), so the client always has
	 * exactly one correlated frame to consume. A false result means the
	 * channel itself is unusable and the worker must exit instead of
	 * continuing to serve.
	 */
	bool SendStatus (Channel & channel, uint32_t requestId, DataStorageStatus status, uint8_t kind, uint32_t generation)
	{
		return channel
			.Send ({ MessageType::DataStorageReply, requestId,
					   EncodeDataStorageReply (static_cast<uint8_t> (status), kind, generation) },
				REQUEST_TIMEOUT_MS)
			.has_value ();
	}
}

bool IsKnownArtifactKind (uint8_t kind)
{
	switch (static_cast<i2p::data::StorageArtifact> (kind))
	{
	case i2p::data::StorageArtifact::RouterInfoCache:
	case i2p::data::StorageArtifact::PeerProfile:
	case i2p::data::StorageArtifact::GarlicTags:
	case i2p::data::StorageArtifact::AddressIdentity:
	case i2p::data::StorageArtifact::AddressBookState:
	case i2p::data::StorageArtifact::AddressEtag:
	case i2p::data::StorageArtifact::TunnelProfile:
	case i2p::data::StorageArtifact::TunnelIdentity:
	case i2p::data::StorageArtifact::FamilyReference:
	case i2p::data::StorageArtifact::TrafficArchive:
	case i2p::data::StorageArtifact::NetworkPlan:
	case i2p::data::StorageArtifact::Subscriptions:
	case i2p::data::StorageArtifact::I2PControlCredential:
	case i2p::data::StorageArtifact::SybilBlocklist:
	case i2p::data::StorageArtifact::SybilReport:
	case i2p::data::StorageArtifact::BlindCacheFile:
	case i2p::data::StorageArtifact::DestinationKeys: return true;
	}
	return false;
}

const char * ArtifactDirectory (i2p::data::StorageArtifact kind)
{
	switch (kind)
	{
	case i2p::data::StorageArtifact::RouterInfoCache: return "netDb";
	case i2p::data::StorageArtifact::PeerProfile: return "peerProfiles";
	case i2p::data::StorageArtifact::DestinationKeys: return "destinations";
	case i2p::data::StorageArtifact::GarlicTags: return "tags";
	case i2p::data::StorageArtifact::AddressIdentity:
	case i2p::data::StorageArtifact::AddressBookState:
	case i2p::data::StorageArtifact::AddressEtag: return "addressbook";
	case i2p::data::StorageArtifact::SybilBlocklist:
	case i2p::data::StorageArtifact::SybilReport: return i2p::data::SYBIL_STORAGE_DIR;
	case i2p::data::StorageArtifact::TunnelProfile:
	case i2p::data::StorageArtifact::TunnelIdentity:
	case i2p::data::StorageArtifact::FamilyReference:
	case i2p::data::StorageArtifact::TrafficArchive:
	case i2p::data::StorageArtifact::NetworkPlan:
	case i2p::data::StorageArtifact::Subscriptions:
	case i2p::data::StorageArtifact::I2PControlCredential:
	case i2p::data::StorageArtifact::BlindCacheFile: return ".";
	}
	return nullptr;
}

const char * ArtifactSubdirectory (i2p::data::StorageArtifact kind)
{
	if (kind == i2p::data::StorageArtifact::SybilReport) return i2p::data::SYBIL_STORAGE_REPORT_SUBDIR;
	return nullptr;
}

bool IsCanonicalArtifactName (i2p::data::StorageArtifact kind, std::string_view name)
{
	if (name.empty () || name.size () > MAX_ARTIFACT_NAME_SIZE) return false;
	// Cheap structural rejection before any decoding: a separator, a drive
	// or URL colon, a NUL or a parent reference can never name an
	// artifact.
	if (name.find ('\0') != std::string_view::npos || name.find ('/') != std::string_view::npos
		|| name.find ('\\') != std::string_view::npos || name.find (':') != std::string_view::npos
		|| name.find ("..") != std::string_view::npos)
		return false;
	switch (kind)
	{
	case i2p::data::StorageArtifact::RouterInfoCache:
	case i2p::data::StorageArtifact::PeerProfile:
	{
		// Canonical I2P base64 of a 32-byte identity hash: 44 characters,
		// including the single '=' padding that re-encoding produces.
		if (name.size () != 44) return false;
		std::array<uint8_t, 32> decoded { };
		if (DecodeBase64 (name, decoded.data (), decoded.size ()) != static_cast<int> (decoded.size ())) return false;
		return EncodeBase64 (decoded.data (), decoded.size ()) == name;
	}
	case i2p::data::StorageArtifact::TunnelProfile:
	case i2p::data::StorageArtifact::TunnelIdentity: return i2p::data::IsManagedLeaf (kind, name);
	case i2p::data::StorageArtifact::FamilyReference: return name == i2p::data::FAMILY_REFERENCE_LEAF;
	case i2p::data::StorageArtifact::TrafficArchive: return name == i2p::data::TRAFFIC_ARCHIVE_LEAF;
	case i2p::data::StorageArtifact::I2PControlCredential: return name == i2p::data::I2P_CONTROL_CREDENTIAL_LEAF;
	case i2p::data::StorageArtifact::BlindCacheFile: return name == i2p::data::BLIND_CACHE_STORAGE_LEAF;
	case i2p::data::StorageArtifact::SybilBlocklist: return name == i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF;
	case i2p::data::StorageArtifact::SybilReport: return i2p::data::IsCanonicalSybilStorageReportName (name);
	case i2p::data::StorageArtifact::NetworkPlan: return name == "network-plan-v1";
	case i2p::data::StorageArtifact::Subscriptions: return name == "subscriptions.txt";
	case i2p::data::StorageArtifact::AddressBookState: return i2p::data::IsAddressBookState (name);
	case i2p::data::StorageArtifact::AddressIdentity:
	case i2p::data::StorageArtifact::AddressEtag:
	case i2p::data::StorageArtifact::GarlicTags:
	{
		std::array<uint8_t, 32> decoded { };
		return name.size () == 52
			&& DecodeBase32 (name, decoded.data (), decoded.size ()) == static_cast<int> (decoded.size ())
			&& EncodeBase32 (decoded.data (), decoded.size ()) == name;
	}
	case i2p::data::StorageArtifact::DestinationKeys:
	{
		// &lt;52-character lower-case base32 identity&gt;.&lt;decimal key
		// type&gt; Key type 0 is ElGamal, which the core still persists, so
		// the range is 0..65535. Any other spelling (leading zero, sign,
		// suffix) is not canonical and is refused.
		// `libi2pd/PersistentStorage.h` documents the same contract for the
		// core-side validator.
		const auto dot = name.find ('.');
		if (dot != 52 || name.size () < 54 || name.size () > 58) return false;
		std::array<uint8_t, 32> decoded { };
		const auto identity = name.substr (0, 52);
		if (DecodeBase32 (identity, decoded.data (), decoded.size ()) != static_cast<int> (decoded.size ()))
			return false;
		if (EncodeBase32 (decoded.data (), decoded.size ()) != identity) return false;
		const auto digits = name.substr (53);
		if (digits.empty () || (digits.size () > 1 && digits.front () == '0')) return false;
		uint32_t keyType = 0;
		for (auto ch : digits)
		{
			if (ch < '0' || ch > '9') return false;
			keyType = keyType * 10 + static_cast<uint32_t> (ch - '0');
			if (keyType > 65535) return false;
		}
		return true;
	}
	}
	return false;
}

std::string ArtifactRelativePath (i2p::data::StorageArtifact kind, std::string_view name)
{
	TargetLayout layout;
	if (!BuildLayout (kind, name, layout)) return { };
	if (layout.directory == ".") return layout.file;
	std::string path = layout.directory;
	if (!layout.subdirectory.empty ()) path += "/" + layout.subdirectory;
	if (!layout.shard.empty ()) path += "/" + layout.shard;
	path += "/" + layout.file;
	return path;
}

bool AcceptsArtifactTarget (bool isRegularFile, uint32_t targetUid, uint32_t currentUid, uint32_t linkCount)
{
	return isRegularFile && targetUid == currentUid && linkCount == 1;
}

bool IsCurrentDataStorageReply (
	uint32_t replyGeneration, uint32_t replyRequestId, uint32_t currentGeneration, uint32_t inFlightRequestId)
{
	return replyGeneration == currentGeneration && replyRequestId == inFlightRequestId;
}

/*
 * Data-storage worker body. Ordering is the contract, not an accident:
 * 1. adopt the channel and apply the socket/capability lockdown before
 * the first untrusted frame;
 * 2. accept exactly one configuration frame, from an allowed parent
 * uid, whose dev/inode identity matches the root this worker actually
 * received, so a swapped or forged root is refused;
 * 3. create the fixed 0700 kind directories under the validated root
 * so a missing directory is a configuration failure;
 * 4. drop stdio and install the storage sandbox on Linux and OpenBSD.
 * FreeBSD already entered capability mode with fd 3 and fd 4 before
 * configuration. Recheck both descriptors and the mode here.
 * 5. acknowledge with the generation, then serve requests, refusing a
 * replayed or out-of-order request id without executing it twice.
 * The worker is single-flight and synchronous; a Cancel only suppresses
 * a request that has not run, and any local or framing fault that is
 * tolerable is answered with a typed Error until the violation budget
 * is spent.
 */
int RunDataStorageWorker (int fd, int inheritedRoot)
{
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
#if defined(__linux__)
	// The socket/capability boundary does not need the delegated root and
	// is installed before the first Configure frame is parsed.
	if (auto lockdown = ApplyLinuxIpcLockdown (GetLinuxSandboxProfile (WorkerClass::Storage)); !lockdown) return 1;
#elif defined(__FreeBSD__)
	if (!EnterFreeBSDStorageSandbox (WorkerRole::DataStorageInherited, fd, inheritedRoot)) return 1;
#endif
	auto first = channel.ReceiveWithFd (REQUEST_TIMEOUT_MS);
	if (!first || !*first) return 1;
	auto & config = **first;
	Fd root { inheritedRoot >= 0 ? inheritedRoot : config.fd };
	if (inheritedRoot >= 0 && config.fd >= 0)
	{
		::close (config.fd);
		return 1;
	}
#if defined(__OpenBSD__) || defined(__FreeBSD__)
	if (inheritedRoot != 4 || config.fd >= 0) return 1;
#endif
	auto peer = channel.PeerUid ();
	struct stat status { };
	if (config.message.type != MessageType::ConfigureDataStorage || !config.message.requestId || !peer
		|| !IsAllowedParentUid (*peer) || ::geteuid () == 0 || root.value < 0 || ::fstat (root.value, &status)
		|| !S_ISDIR (status.st_mode) || status.st_uid != ::geteuid () || (status.st_mode & 0022))
		return 1;
	auto setup = DecodeConfigureDataStorage (config.message.payload);
	if (!setup || std::get<0> (*setup).empty () || std::get<1> (*setup) != static_cast<uint64_t> (status.st_dev)
		|| std::get<2> (*setup) != static_cast<uint64_t> (status.st_ino))
		return 1;
	const uint32_t generation = std::get<3> (*setup);
#if !defined(__FreeBSD__)
	const std::string rootPath = std::get<0> (*setup);
	// Keep the root above the inherited descriptors so a later dup cannot
	// alias it, exactly as the fixed-file router storage worker does.
	if (root.value <= 4)
	{
		const int replacement = ::fcntl (root.value, F_DUPFD_CLOEXEC, 5);
		if (replacement < 0) return 1;
		::close (root.value);
		root.value = replacement;
	}
#endif
	// Create missing kind directories with owner-only permissions.
	// FreeBSD performs these operations relative to the restricted fd 4.
	for (auto kind : { i2p::data::StorageArtifact::RouterInfoCache, i2p::data::StorageArtifact::PeerProfile,
			 i2p::data::StorageArtifact::DestinationKeys, i2p::data::StorageArtifact::GarlicTags,
			 i2p::data::StorageArtifact::AddressBookState })
	{
		const auto * name = ArtifactDirectory (kind);
		if (!name) return 1;
		Fd directory { OpenChildDirectory (root.value, name) };
		if (directory.value < 0) return 1;
	}
	{
		const auto * sybilName = ArtifactDirectory (i2p::data::StorageArtifact::SybilBlocklist);
		const auto * resultsName = ArtifactSubdirectory (i2p::data::StorageArtifact::SybilReport);
		if (!sybilName || !resultsName) return 1;
		Fd sybilDirectory { OpenChildDirectory (root.value, sybilName, true, nullptr, true) };
		if (sybilDirectory.value < 0) return 1;
		Fd resultsDirectory { OpenChildDirectory (sybilDirectory.value, resultsName, true, nullptr, true) };
		if (resultsDirectory.value < 0) return 1;
	}
#if defined(__OpenBSD__)
	// The pathname used for unveil must still name the inherited root
	// capability; a replaced pathname fails closed before the policy is
	// installed. The helper error never includes the path.
	if (!VerifyOpenBSDStorageRootPath (root.value, rootPath)) return 1;
#endif
#if !defined(__FreeBSD__)
	::close (0);
	::close (1);
	::close (2);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
	auto profile = GetLinuxSandboxProfile (WorkerClass::Storage);
	profile.restrictFilesystemReads = true;
	profile.writablePaths = { "/proc/self/fd/" + std::to_string (root.value) };
	if (!ApplyLinuxSandbox (profile)) return 1;
#elif defined(__OpenBSD__)
	OpenBSDPolicyConfig policyConfig;
	// The channel and the inherited root already exist; the worker must
	// not gain new UNIX connections or descriptor reception after
	// bootstrap.
	policyConfig.preopenedStorageIpc = true;
	policyConfig.dataDir = rootPath;
	auto policy = BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, policyConfig);
	if (!policy || !ApplyOpenBSDPolicy (*policy)) return 1;
#elif defined(__FreeBSD__)
	if (!VerifyFreeBSDStorageSandbox (WorkerRole::DataStorageInherited, fd, root.value)) return 1;
#else
	return 1;
#endif
	if (!SendStatus (channel, config.message.requestId, DataStorageStatus::Ok, 0, generation)) return 1;
	StorageRequestSequence sequence (config.message.requestId);
	std::optional<PendingArtifact> pending;
	std::optional<PrivateSnapshot> snapshot;
	while (true)
	{
		if (pending && PendingArtifact::Clock::now () >= pending->deadline) pending.reset ();
		if (snapshot && PrivateSnapshot::Clock::now () >= snapshot->deadline) snapshot.reset ();
		auto incoming = channel.ReceiveWithFd (pending || snapshot ? 500 : 30000);
		if (!incoming) return 1;
		if (!*incoming) continue;
		auto & frame = **incoming;
		// Even a refused frame can contain a private key. Decoding an
		// artifact creates a second owned copy with its own lifetime.
		auto wipeFrame = i2p::modern::ScopeExit (
			[&] () noexcept { OPENSSL_cleanse (frame.message.payload.data (), frame.message.payload.size ()); });
		if (frame.fd >= 0)
		{
			::close (frame.fd);
			return 1;
		}
		const auto & request = frame.message;
		if (!AllowsOperation (EndpointRole::DataStorage, request.type))
		{
			// Charge the channel-wide refusal budget before writing so an
			// over-budget peer cannot force one more error reply.
			if (!channel.ChargeProtocolViolation ()) return 1;
			if (!channel.Send ({ MessageType::Error, request.requestId,
								   EncodeError (request.type, ErrorCode::NotAuthorized,
									   "operation is not allowed on the data storage endpoint") },
					REQUEST_TIMEOUT_MS))
				return 1;
			continue;
		}
		if (request.type == MessageType::Ping)
		{
			if (!request.payload.empty ()) return 1;
			if (!channel.Send ({ MessageType::Pong, request.requestId, { } }, REQUEST_TIMEOUT_MS)) return 1;
			continue;
		}
		if (request.type == MessageType::Shutdown)
		{
			if (!request.payload.empty ()) return 1;
			return 0;
		}
		auto reject = [&] (ErrorCode code, std::string_view detail)
		{
			// A bounded number of malformed requests is tolerated as a typed
			// refusal; charge the channel-wide budget first so the over-budget
			// frame is not answered.
			if (!channel.ChargeProtocolViolation ()) return false;
			return channel
				.Send ({ MessageType::Error, request.requestId, EncodeError (request.type, code, detail) },
					REQUEST_TIMEOUT_MS)
				.has_value ();
		};
		if (request.type == MessageType::Cancel)
		{
			auto cancelled = DecodeCancel (request.payload);
			if (!cancelled)
			{
				if (!reject (ErrorCode::BadField, "invalid cancel request")) return 1;
				continue;
			}
			// Advisory only: this worker is synchronous, so a cancel that
			// arrives after the write started cannot roll it back. It
			// suppresses a matching request that has not run yet.
			sequence.Cancel (*cancelled);
			continue;
		}
		if (request.type == MessageType::ReadPrivateInput)
		{
			pending.reset ();
			auto decodedRead = DecodeReadPrivateInput (request.payload);
			const auto spec = i2p::data::ClassifyPrivateInput (
				decodedRead ? std::string_view (decodedRead->name) : std::string_view { });
			if (!decodedRead || decodedRead->generation != generation || !spec.kind || spec.kind != decodedRead->kind
				|| (decodedRead->offset
					&& (!snapshot || snapshot->last + 1 != request.requestId || snapshot->offset != decodedRead->offset
						|| snapshot->name != decodedRead->name
						|| PrivateSnapshot::Clock::now () >= snapshot->deadline)))
			{
				snapshot.reset ();
				if (!reject (ErrorCode::BadField, "invalid private read")) return 1;
				continue;
			}
			const auto admission = sequence.Admit (request.requestId);
			if (admission == StorageRequestSequence::Result::Stale)
			{
				snapshot.reset ();
				if (!reject (ErrorCode::BadField, "invalid private read")) return 1;
				continue;
			}
			if (admission == StorageRequestSequence::Result::Cancelled)
			{
				snapshot.reset ();
			}
			else if (!decodedRead->offset && !snapshot.emplace ().Load (root.value, decodedRead->name, spec.limit))
				snapshot.reset ();
			if (!SendPrivateChunk (channel, request, snapshot, decodedRead->offset)) return 1;
			continue;
		}
		if (request.type == MessageType::DataStorageListRequest)
		{
			pending.reset ();
			snapshot.reset ();
			auto decodedList = DecodeDataStorageListRequest (request.payload);
			if (!decodedList)
			{
				if (!reject (ErrorCode::BadField, "invalid data storage list request")) return 1;
				continue;
			}
			const auto admission = sequence.Admit (request.requestId);
			if (admission == StorageRequestSequence::Result::Stale)
			{
				if (!reject (ErrorCode::BadField, "invalid data storage list request")) return 1;
				continue;
			}
			std::vector<uint64_t> epochs;
			bool truncated = false;
			DataStorageStatus listStatus = DataStorageStatus::Rejected;
			if (admission == StorageRequestSequence::Result::Cancelled)
				listStatus = DataStorageStatus::Busy;
			else if (decodedList->generation == generation
				&& ListSybilReportsInDirectory (root.value, epochs, truncated))
				listStatus = DataStorageStatus::Ok;
			if (listStatus != DataStorageStatus::Ok)
			{
				epochs.clear ();
				truncated = false;
			}
			auto reply = EncodeDataStorageListReply (
				listStatus, decodedList->kind, generation, std::span<const uint64_t> (epochs), truncated);
			if (!reply)
				reply = EncodeDataStorageListReply (
					DataStorageStatus::Rejected, decodedList->kind, generation, std::span<const uint64_t> { }, false);
			if (!reply
				|| !channel.Send ({ MessageType::DataStorageListReply, request.requestId, *reply }, REQUEST_TIMEOUT_MS))
				return 1;
			continue;
		}
		snapshot.reset ();
		if (request.type != MessageType::DataStorageRequest || !request.requestId)
		{
			if (!reject (ErrorCode::BadField, "invalid data storage operation")) return 1;
			continue;
		}
		auto decoded = DecodeDataStorageRequest (request.payload);
		if (!decoded)
		{
			if (!reject (ErrorCode::BadField, "malformed data storage request")) return 1;
			continue;
		}
		auto wipeArtifact = i2p::modern::ScopeExit (
			[&] () noexcept { OPENSSL_cleanse (decoded->payload.data (), decoded->payload.size ()); });
		if (!IsKnownArtifactKind (decoded->kind))
		{
			if (!reject (ErrorCode::BadField, "unknown artifact kind")) return 1;
			continue;
		}
		const auto kind = static_cast<i2p::data::StorageArtifact> (decoded->kind);
		TargetLayout layout;
		if (!BuildLayout (kind, decoded->name, layout))
		{
			if (!reject (ErrorCode::BadField, "non-canonical artifact name")) return 1;
			continue;
		}
		const auto admission = sequence.Admit (request.requestId);
		if (admission != StorageRequestSequence::Result::Admitted)
		{
			if (admission == StorageRequestSequence::Result::Cancelled) pending.reset ();
			if (admission == StorageRequestSequence::Result::Stale && !channel.ChargeProtocolViolation ()) return 1;
			if (!SendStatus (channel, request.requestId, DataStorageStatus::Busy, decoded->kind, generation)) return 1;
			continue;
		}
		const bool ok = ApplyArtifact (root.value, layout, *decoded, request.requestId, pending);
		if (!ok) pending.reset ();
		if (!SendStatus (channel, request.requestId, ok ? DataStorageStatus::Ok : DataStorageStatus::Rejected,
				decoded->kind, generation))
			return 1;
	}
}

struct DataStorageClient::Impl
{
	/*
	 * Client-side lifecycle. `Stopped` is the state before `Start()` and
	 * after `Stop()`; `Ready` owns a configured worker; `Restarting` may
	 * respawn once the shared backoff deadline has passed; `Failed` is
	 * terminal for this owner because the attempt window is spent (or
	 * restart is not permitted on this platform), and only an explicit
	 * `Start()` leaves it. A `Failed` client refuses every operation
	 * instead of writing locally.
	 */
	enum class State : uint8_t
	{
		Stopped,
		Ready,
		Restarting,
		Failed
	};

	std::mutex mutex;
	ChildProcess child;
	std::string rootPath;
	uint64_t device = 0;
	uint64_t inode = 0;
	/*
	 * Kept open for the lifetime of a started client so a restart can
	 * reuse the same validated directory capability instead of
	 * re-resolving a path. */
	int rootFd = -1;
	uint32_t nextRequest = 0;
	uint32_t generation = 0;
	State state = State::Stopped;
	StorageClientRestart restart;
	bool restartPermitted = true;
	bool idExhausted = false;
	std::function<std::chrono::steady_clock::time_point ()> clock;
	std::atomic<DataStorageStatus> lastStatus { DataStorageStatus::Rejected };
	std::atomic<uint32_t> publishedGeneration { 0 };

	Impl ()
	{
#if defined(__OpenBSD__)
		// The core cannot fork/exec after the runtime pledge, and this
		// increment does not route a replacement data worker through the
		// storage broker. A lost worker is therefore terminal on OpenBSD:
		// writes fail closed until the daemon restarts. Linux owns its child
		// and can respawn it.
		restartPermitted = false;
#endif
	}

	std::chrono::steady_clock::time_point Now () const { return clock ? clock () : std::chrono::steady_clock::now (); }

	/// Close the channel first, so a worker that only watches for EOF
	/// leaves on its own. Linux and FreeBSD stop their owned child. On
	/// OpenBSD the detached worker is disowned instead, because signalling
	/// it would need proc authority the core no longer holds after its
	/// runtime pledge.
	void CloseWorker (bool waitForExit = true)
	{
		child.ChannelFd ().Close ();
		// Expired RPCs revoke access without a fresh reap budget.
		// The child remains owned until later lifecycle cleanup.
		if (!waitForExit) return;
#if !defined(__OpenBSD__)
		child.Stop (500);
#else
		// A detached worker is owned only through channel EOF after the
		// runtime pledge: signalling it would need proc authority the core
		// no longer has, and the worker exits on EOF itself.
		child.Disown ();
#endif
	}

	// Explicit stop and failed initial configuration revoke the root.
	// Automatic backoff keeps it for the next generation.
	void StopSession () noexcept
	{
		state = State::Stopped;
		CloseWorker ();
		if (rootFd >= 0) ::close (std::exchange (rootFd, -1));
		rootPath.clear ();
		device = inode = 0;
		// Stop can run from a destructor or while the injected clock
		// itself is unwinding. Start establishes the next time origin.
		restart.Reset ({ });
	}

	void MarkRestart (std::string_view reason, bool waitForExit = true) noexcept
	{
		CloseWorker (waitForExit);
		state = State::Failed;
		try
		{
			if (restartPermitted && restart.RecordFailure (Now ()))
			{
				state = State::Restarting;
				return;
			}
		}
		catch (...)
		{
			// This path also runs from the exchange retirement guard.
			// Without a retry clock keep the failed session closed.
			reason = "restart clock unavailable";
		}
		// One bounded, non-secret diagnostic: the reason is a fixed string
		// and never contains an artifact name, path or key material.
		std::fprintf (stderr, "privsep data storage: client disabled (%.*s)\n", static_cast<int> (reason.size ()),
			reason.data ());
	}

	bool Configure (std::string & error)
	{
		CloseWorker ();
		if (rootFd < 0)
		{
			error = "data storage root capability is closed";
			return false;
		}
		// Configuration itself consumes a request ID on restart.
		if (nextRequest == std::numeric_limits<uint32_t>::max () || generation == std::numeric_limits<uint32_t>::max ())
		{
			error = "data storage sequence exhausted";
			return false;
		}
		const uint32_t nextGeneration = generation + 1;
#if defined(__OpenBSD__)
		auto worker = SpawnDetachedWorkerWithRoot ("data-storage-inherited", rootFd);
		if (!worker)
		{
			error = worker.error ();
			return false;
		}
		child = ChildProcess::AdoptChannel (std::move (*worker));
		const int passed = -1;
#else
#if defined(__FreeBSD__)
		auto worker = SpawnWorkerWithRoot ("data-storage-inherited", { }, rootFd);
		const int passed = -1;
#else
		auto worker = SpawnWorker ("data-storage", { });
		const int passed = rootFd;
#endif
		if (!worker)
		{
			error = worker.error ();
			return false;
		}
		child = std::move (*worker);
#endif
		auto setup = EncodeConfigureDataStorage (rootPath, device, inode, nextGeneration);
		if (!setup)
		{
			error = "data storage configuration exceeds the IPC bounds";
			return false;
		}
		const auto id = ++nextRequest;
		child.ChannelFd ().SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		if (!child.ChannelFd ().SendWithFdUntil ({ MessageType::ConfigureDataStorage, id, *setup }, passed, deadline))
		{
			error = "data storage worker is unreachable";
			return false;
		}
		auto reply = child.ChannelFd ().ReceiveWithFdUntil (deadline);
		if (!reply || !*reply)
		{
			error = "data storage worker did not answer";
			return false;
		}
		auto & frame = **reply;
		if (std::chrono::steady_clock::now () >= deadline)
		{
			if (frame.fd >= 0)
			{
				::close (frame.fd);
				frame.fd = -1;
			}
			child.ChannelFd ().Close ();
			error = "data storage configuration deadline exceeded";
			return false;
		}
		if (frame.fd >= 0)
		{
			::close (frame.fd);
			frame.fd = -1;
			error = "data storage worker sent an unexpected descriptor";
			return false;
		}
		if (frame.message.type == MessageType::Error)
		{
			error = "data storage worker refused the configuration";
			return false;
		}
		if (!AcceptsDataStorageConfiguration (frame.message, nextGeneration, id))
		{
			error = "data storage worker returned an invalid configuration reply";
			return false;
		}
		// A successful worker handshake is not a stability period: repeated
		// crash/restart cycles must keep consuming the bounded retry budget.
		restart.NoteReady (Now ());
		generation = nextGeneration;
		publishedGeneration.store (generation);
		return true;
	}

	/* Respawn/configure once when the backoff allows it. */
	bool EnsureReady ()
	{
		if (state == State::Ready) return true;
		if (!restartPermitted || state != State::Restarting || !restart.CanAttempt (Now ())) return false;
		// Configure can throw after adopting a child. Retire that
		// generation and charge the retry while retaining the same root.
		auto rollback = i2p::modern::ScopeExit (
			[this] () noexcept { MarkRestart ("worker reconfiguration failed"); });
		std::string error;
		if (!Configure (error)) return false;
		state = State::Ready;
		rollback.dismiss ();
		return true;
	}

	size_t Read (std::string_view name, std::span<char> output)
	{
		std::lock_guard lock (mutex);
		bool complete = false;
		auto wipe = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (!complete && !output.empty ()) OPENSSL_cleanse (output.data (), output.size ());
			});
		lastStatus.store (DataStorageStatus::Rejected);
		const auto spec = i2p::data::ClassifyPrivateInput (name);
		if (!spec.kind || output.empty () || output.size () > spec.limit || state == State::Stopped
			|| state == State::Failed)
			return 0;
		lastStatus.store (DataStorageStatus::Busy);
		if (!EnsureReady ()) return 0;
		using Clock = std::chrono::steady_clock;
		const auto deadline = Clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		auto & channel = child.ChannelFd ();
		size_t total = 0, offset = 0;
		do
		{
			if (nextRequest == std::numeric_limits<uint32_t>::max () || Clock::now () >= deadline) return 0;
			auto encoded = EncodeReadPrivateInput (generation, static_cast<uint32_t> (offset), spec.kind, name);
			if (!encoded) return 0;
			const auto id = ++nextRequest;
			const Message request { MessageType::ReadPrivateInput, id, *encoded };
			// A partial exchange leaves no authority to reuse the
			// channel. Retire on exceptions and all ambiguous results.
			bool correlated = false;
			auto retire = i2p::modern::ScopeExit (
				[&] () noexcept
				{
					if (!correlated) MarkRestart ("private read unavailable", false);
				});
			if (!channel.SendUntil (request, deadline)) return 0;
			auto reply = channel.ReceiveUntil (deadline);
			if (!reply || !*reply) return 0;
			auto & message = **reply;
			auto scrub = i2p::modern::ScopeExit (
				[&] () noexcept { OPENSSL_cleanse (message.payload.data (), message.payload.size ()); });
			if (message.requestId != id || Clock::now () >= deadline) return 0;
			if (message.type == MessageType::Error)
			{
				if (!IsCorrelatedError (message, MessageType::ReadPrivateInput, id)) return 0;
				correlated = true;
				lastStatus.store (DataStorageStatus::Rejected);
				return 0;
			}
			const std::string_view bytes = message.payload;
			if (message.type != MessageType::PrivateInputReply || !bytes.starts_with (request.payload)) return 0;
			PayloadReader fields (bytes.substr (request.payload.size ()));
			auto size = fields.ReadU32 ();
			if (!size || *size > spec.limit) return 0;
			if (!*size && fields.Done ())
			{
				correlated = true;
				lastStatus.store (DataStorageStatus::Rejected);
				return 0;
			}
			if (offset >= *size || (offset && total != *size)) return 0;
			total = *size;
			auto chunk = fields.ReadRaw (std::min (CHUNK_SIZE, total - offset));
			if (!chunk || !fields.Done ()) return 0;
			// Class 25 is a single frame. A short response is only
			// meaningful when it is the exact missing-leaf marker.
			if (i2p::data::IsDestinationKeyInput (name) && !i2p::data::ValidDestinationKeyRecord (name, total)
				&& *chunk != i2p::data::DESTINATION_KEY_ABSENT)
				return 0;
			correlated = true;
			if (total > output.size ())
			{
				lastStatus.store (DataStorageStatus::Rejected);
				return 0;
			}
			std::memcpy (output.data () + offset, chunk->data (), chunk->size ());
			offset += chunk->size ();
		} while (offset < total);
		if (Clock::now () >= deadline) return 0;
		restart.NoteStable (Now ());
		lastStatus.store (DataStorageStatus::Ok);
		complete = true;
		return total;
	}

	/*
	 * Single-flight write or removal under the client's `mutex`.
	 *
	 * Validation (kind, canonical name, payload bound) happens before any
	 * worker contact, so a refused request cannot change the worker's
	 * state. A send/receive or reply-correlation failure closes the
	 * channel and moves the client into restarting. The client becomes
	 * terminal `Failed` once the shared attempt window is spent; the
	 * ambiguous request is never replayed, so the caller sees false.
	 * `LastStatus()` reports Busy for
	 * that case, Rejected for a typed per-request `Error` reply (which
	 * leaves the channel usable) and for a local refusal, and request-id
	 * exhaustion is a local Busy refusal.
	 */
	bool Operate (i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes, bool remove,
		std::stop_token token)
	{
		std::lock_guard lock (mutex);
		if (token.stop_requested ())
		{
			// Cancelled before anything was sent: nothing to undo.
			lastStatus.store (DataStorageStatus::Busy);
			return false;
		}
		if (!IsKnownArtifactKind (static_cast<uint8_t> (kind)) || !IsCanonicalArtifactName (kind, name)
			|| (remove && IsManagedArtifact (kind)) || (!remove && !ValidArtifactSize (kind, name, bytes.size ())))
		{
			lastStatus.store (DataStorageStatus::Rejected);
			return false;
		}
		if (state == State::Stopped || state == State::Failed)
		{
			lastStatus.store (DataStorageStatus::Rejected);
			return false;
		}
		if (!EnsureReady ())
		{
			// Not ready yet: the backoff delay or a failed respawn is a Busy
			// refusal, never a substituted or replayed write.
			lastStatus.store (DataStorageStatus::Busy);
			return false;
		}
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		if (remove || !UsesArtifactChunks (kind)) return Exchange (kind, name, bytes, token, deadline);
		size_t offset = 0;
		do
		{
			const auto chunk = bytes.subspan (offset, std::min (CHUNK_SIZE, bytes.size () - offset));
			PayloadWriter writer;
			writer.WriteU32 (static_cast<uint32_t> (bytes.size ()));
			writer.WriteU32 (static_cast<uint32_t> (offset));
			writer.WriteBytes (chunk);
			auto data = std::move (writer).TakeData ();
			auto wipeChunk = i2p::modern::ScopeExit (
				[&] () noexcept { OPENSSL_cleanse (data.data (), data.size ()); });
			if (!Exchange (
					kind, name, { reinterpret_cast<const uint8_t *> (data.data ()), data.size () }, token, deadline))
				return false;
			offset += chunk.size ();
		} while (offset < bytes.size ());
		return true;
	}

	bool ListReports (std::vector<uint64_t> & epochs, bool & truncated, std::stop_token token)
	{
		epochs.clear ();
		truncated = false;
		std::lock_guard lock (mutex);
		auto fail = [&] (DataStorageStatus status)
		{
			epochs.clear ();
			truncated = false;
			lastStatus.store (status);
			return false;
		};
		if (token.stop_requested ()) return fail (DataStorageStatus::Busy);
		if (state == State::Stopped || state == State::Failed) return fail (DataStorageStatus::Rejected);
		if (!EnsureReady ()) return fail (DataStorageStatus::Busy);
		if (nextRequest == std::numeric_limits<uint32_t>::max ())
		{
			if (!idExhausted)
			{
				idExhausted = true;
				std::fprintf (stderr, "privsep data storage: request id space exhausted\n");
			}
			return fail (DataStorageStatus::Busy);
		}
		const auto kind = static_cast<uint8_t> (i2p::data::StorageArtifact::SybilReport);
		auto encoded = EncodeDataStorageListRequest (generation, kind);
		if (!encoded) return fail (DataStorageStatus::Rejected);
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (REQUEST_TIMEOUT_MS);
		const auto id = ++nextRequest;
		auto & channel = child.ChannelFd ();
		if (!channel.IsOpen () || !channel.SendUntil ({ MessageType::DataStorageListRequest, id, *encoded }, deadline))
		{
			lastStatus.store (DataStorageStatus::Busy);
			MarkRestart ("list send failed", false);
			return false;
		}
		const bool cancelledAfterSend = token.stop_requested ();
		if (cancelledAfterSend)
		{
			const auto cancelDeadline
				= std::min (deadline, std::chrono::steady_clock::now () + std::chrono::milliseconds (250));
			if (std::chrono::steady_clock::now () < cancelDeadline)
				(void)channel.SendUntil ({ MessageType::Cancel, 0, EncodeCancel (id) }, cancelDeadline);
		}
		auto reply = channel.ReceiveUntil (deadline);
		if (!reply || !*reply || std::chrono::steady_clock::now () >= deadline)
		{
			lastStatus.store (DataStorageStatus::Busy);
			MarkRestart ("worker did not answer", false);
			return false;
		}
		const auto & message = **reply;
		if (message.type == MessageType::Error)
		{
			if (!IsCorrelatedError (message, MessageType::DataStorageListRequest, id))
			{
				lastStatus.store (DataStorageStatus::Busy);
				MarkRestart ("uncorrelated worker error", false);
				return false;
			}
			lastStatus.store (DataStorageStatus::Rejected);
			return false;
		}
		auto decoded = DecodeDataStorageListReply (message.payload);
		if (message.type != MessageType::DataStorageListReply || !decoded || decoded->kind != kind
			|| !IsCurrentDataStorageReply (decoded->generation, message.requestId, generation, id))
		{
			lastStatus.store (DataStorageStatus::Busy);
			MarkRestart ("invalid or uncorrelated worker reply", false);
			return false;
		}
		restart.NoteStable (Now ());
		const auto status = decoded->status;
		if (cancelledAfterSend)
		{
			lastStatus.store (DataStorageStatus::Busy);
			return false;
		}
		lastStatus.store (status);
		if (status != DataStorageStatus::Ok) return false;
		epochs = std::move (decoded->epochs);
		truncated = decoded->truncated;
		return true;
	}

	bool Exchange (i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes,
		std::stop_token token, std::chrono::steady_clock::time_point deadline)
	{
		if (token.stop_requested () || std::chrono::steady_clock::now () >= deadline)
		{
			lastStatus.store (DataStorageStatus::Busy);
			return false;
		}
		if (nextRequest == std::numeric_limits<uint32_t>::max ())
		{
			if (!idExhausted)
			{
				idExhausted = true;
				std::fprintf (stderr, "privsep data storage: request id space exhausted\n");
			}
			lastStatus.store (DataStorageStatus::Busy);
			return false;
		}
		auto encoded = EncodeDataStorageRequest (static_cast<uint8_t> (kind), name, bytes);
		if (!encoded)
		{
			lastStatus.store (DataStorageStatus::Rejected);
			return false;
		}
		const auto id = ++nextRequest;
		auto & channel = child.ChannelFd ();
		// Once a send starts, even an exception can leave the result
		// unknown. Only a correlated reply can release this guard.
		auto retire = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (state != State::Ready) return;
				lastStatus.store (DataStorageStatus::Busy);
				MarkRestart ("incomplete artifact exchange", false);
			});
		{
			// Drop the serialized copy before waiting for a reply.
			Message request { MessageType::DataStorageRequest, id, std::move (*encoded) };
			auto wipeRequest = i2p::modern::ScopeExit (
				[&] () noexcept { OPENSSL_cleanse (request.payload.data (), request.payload.size ()); });
			if (!channel.IsOpen () || !channel.SendUntil (request, deadline)) return false;
		}
		// A cancellation observed after the request was sent is advisory: the
		// worker may already have applied it, so the request is never
		// replayed and the reply is still drained to keep the channel in
		// sync.
		const bool cancelledAfterSend = token.stop_requested ();
		if (cancelledAfterSend)
		{
			const auto cancelDeadline
				= std::min (deadline, std::chrono::steady_clock::now () + std::chrono::milliseconds (250));
			if (std::chrono::steady_clock::now () < cancelDeadline)
				(void)channel.SendUntil ({ MessageType::Cancel, 0, EncodeCancel (id) }, cancelDeadline);
		}
		auto reply = channel.ReceiveUntil (deadline);
		if (!reply || !*reply) return false;
		auto & message = **reply;
		auto wipeReply = i2p::modern::ScopeExit (
			[&] () noexcept { OPENSSL_cleanse (message.payload.data (), message.payload.size ()); });
		if (std::chrono::steady_clock::now () >= deadline) return false;
		if (message.type == MessageType::Error)
		{
			// A typed per-request refusal keeps the channel alive only when it
			// answers this request with a valid operation-specific payload.
			// An uncorrelated Error cannot answer the pending operation:
			// accepting it leaves the real reply queued and desynchronizes
			// every later operation.
			if (!IsCorrelatedError (message, MessageType::DataStorageRequest, id))
			{
				lastStatus.store (DataStorageStatus::Busy);
				MarkRestart ("uncorrelated worker error", false);
				return false;
			}
			retire.dismiss ();
			lastStatus.store (DataStorageStatus::Rejected);
			return false;
		}
		auto decoded = DecodeDataStorageReply (message.payload);
		if (message.type != MessageType::DataStorageReply || !decoded
			|| std::get<1> (*decoded) != static_cast<uint8_t> (kind)
			|| !IsCurrentDataStorageReply (std::get<2> (*decoded), message.requestId, generation, id))
		{
			// Single-flight ownership means any unexpected reply corrupts
			// this transaction. Its real reply may still be queued: leaving
			// the channel open would keep later operations one reply behind.
			// Retire the channel and never replay the ambiguous write/remove.
			lastStatus.store (DataStorageStatus::Busy);
			MarkRestart ("invalid or uncorrelated worker reply", false);
			return false;
		}
		const auto status = static_cast<DataStorageStatus> (std::get<0> (*decoded));
		retire.dismiss ();
		restart.NoteStable (Now ());
		lastStatus.store (cancelledAfterSend ? DataStorageStatus::Busy : status);
		return !cancelledAfterSend && status == DataStorageStatus::Ok;
	}
};

DataStorageClient::DataStorageClient ()
	: m_Impl (std::make_unique<Impl> ())
{
}

DataStorageClient::~DataStorageClient ()
{
	Stop ();
}

void DataStorageClient::Stop ()
{
	std::lock_guard lock (m_Impl->mutex);
	m_Impl->StopSession ();
}

bool DataStorageClient::Start (const std::filesystem::path & root, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
	if (m_Impl->state == Impl::State::Ready)
	{
		error = "data storage is already started";
		return false;
	}
	const uint32_t workerUid = WorkerUid ();
	if (workerUid == 0)
	{
		error = "data storage requires an unprivileged worker identity";
		return false;
	}
	if (root.empty () || root.native ().find ('\0') != std::string::npos)
	{
		error = "invalid data storage root";
		return false;
	}
	std::error_code ec;
	const auto absolute = std::filesystem::canonical (root, ec);
	auto rootPath = absolute.string ();
	if (ec || rootPath.size () > MAX_PATH_SIZE)
	{
		error = "invalid data storage root";
		return false;
	}
	// Keep O_RDONLY rather than O_PATH: the worker fsyncs the directory.
	Fd directory { ::open (absolute.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) };
	struct stat status { };
	if (directory.value < 0 || ::fstat (directory.value, &status) || !S_ISDIR (status.st_mode)
		|| status.st_uid != workerUid || (status.st_mode & 0022))
	{
		error = "unsafe data storage root";
		return false;
	}
	if (m_Impl->rootFd >= 0) ::close (m_Impl->rootFd);
	m_Impl->rootFd = directory.Release ();
	auto rollback = i2p::modern::ScopeExit ([this] () noexcept { m_Impl->StopSession (); });
	// Keep the owned descriptor and its root metadata coherent even if
	// path conversion fails before the previous capability is retired.
	m_Impl->rootPath.swap (rootPath);
	m_Impl->device = static_cast<uint64_t> (status.st_dev);
	m_Impl->inode = static_cast<uint64_t> (status.st_ino);
	m_Impl->restart.Reset (m_Impl->Now ());
	if (!m_Impl->Configure (error)) return false;
	m_Impl->state = Impl::State::Ready;
	rollback.dismiss ();
	return true;
}

size_t DataStorageClient::ReadPrivate (std::string_view name, std::span<char> output)
{
	return m_Impl->Read (name, output);
}

bool DataStorageClient::Write (
	i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes, std::stop_token token)
{
	return m_Impl->Operate (kind, name, bytes, false, token);
}

bool DataStorageClient::Remove (i2p::data::StorageArtifact kind, std::string_view name, std::stop_token token)
{
	return m_Impl->Operate (kind, name, { }, true, token);
}

bool DataStorageClient::ListReports (std::vector<uint64_t> & epochs, bool & truncated, std::stop_token token)
{
	return m_Impl->ListReports (epochs, truncated, token);
}

DataStorageStatus DataStorageClient::LastStatus () const
{
	return m_Impl->lastStatus.load ();
}

uint32_t DataStorageClient::Generation () const
{
	return m_Impl->publishedGeneration.load ();
}

long DataStorageClient::WorkerPid () const
{
	std::lock_guard lock (m_Impl->mutex);
	return static_cast<long> (m_Impl->child.Pid ());
}

void DataStorageClient::SetClockForTesting (std::function<std::chrono::steady_clock::time_point ()> clock)
{
	std::lock_guard lock (m_Impl->mutex);
	m_Impl->clock = std::move (clock);
}

void DataStorageClient::SetRequestIdForTesting (uint32_t nextRequestId)
{
	std::lock_guard lock (m_Impl->mutex);
	m_Impl->nextRequest = nextRequestId;
}
}

#else // _WIN32

namespace i2p::privsep
{
// Fail-closed stubs, not a backend: the data-storage worker needs UNIX
// process and descriptor primitives. Every entry point reports
// "unavailable" so a caller that enables isolated persistence cannot
// silently fall back to writing artifacts from the router process.
bool IsKnownArtifactKind (uint8_t)
{
	return false;
}
const char * ArtifactDirectory (i2p::data::StorageArtifact)
{
	return nullptr;
}
const char * ArtifactSubdirectory (i2p::data::StorageArtifact)
{
	return nullptr;
}
bool IsCanonicalArtifactName (i2p::data::StorageArtifact, std::string_view)
{
	return false;
}
std::string ArtifactRelativePath (i2p::data::StorageArtifact, std::string_view)
{
	return { };
}
bool AcceptsArtifactTarget (bool, uint32_t, uint32_t, uint32_t)
{
	return false;
}
bool IsCurrentDataStorageReply (uint32_t, uint32_t, uint32_t, uint32_t)
{
	return false;
}
int RunDataStorageWorker (int, int)
{
	return 1;
}
struct DataStorageClient::Impl
{
};
DataStorageClient::DataStorageClient ()
	: m_Impl (std::make_unique<Impl> ())
{
}
DataStorageClient::~DataStorageClient () = default;
void DataStorageClient::Stop () { }
bool DataStorageClient::Start (const std::filesystem::path &, std::string & error)
{
	error = "data storage is unavailable on this platform";
	return false;
}
size_t DataStorageClient::ReadPrivate (std::string_view, std::span<char> output)
{
	std::fill (output.begin (), output.end (), '\0');
	return 0;
}
bool DataStorageClient::Write (i2p::data::StorageArtifact, std::string_view, std::span<const uint8_t>, std::stop_token)
{
	return false;
}
bool DataStorageClient::Remove (i2p::data::StorageArtifact, std::string_view, std::stop_token)
{
	return false;
}
bool DataStorageClient::ListReports (std::vector<uint64_t> & epochs, bool & truncated, std::stop_token)
{
	epochs.clear ();
	truncated = false;
	return false;
}
DataStorageStatus DataStorageClient::LastStatus () const
{
	return DataStorageStatus::Rejected;
}
uint32_t DataStorageClient::Generation () const
{
	return 0;
}
long DataStorageClient::WorkerPid () const
{
	return -1;
}
void DataStorageClient::SetClockForTesting (std::function<std::chrono::steady_clock::time_point ()>) { }
void DataStorageClient::SetRequestIdForTesting (uint32_t) { }
}

#endif
