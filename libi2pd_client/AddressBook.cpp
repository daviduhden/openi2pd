/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: AddressBook.
 *
 * Loads hosts.txt, local addresses and HTTP subscriptions, resolves
 * .i2p names locally or through destination lookups, and caches
 * identities plus subscription ETags on disk. Host names are matched
 * ASCII case-insensitively, while b33 labels and base64 destinations
 * keep their exact spelling. HTTPS subscriptions verify TLS 1.2+ peers
 * with bounded operator anchors under certificates/ssl and follow at
 * most five I2P-only redirects without downgrade; metadata stays keyed
 * to the original source. A per-destination UDP resolver answers remote
 * name queries on the address resolver ports.
 *
 * Merge precedence: bulk/subscription input never replaces a name that
 * already had a destination when the merge started, so a subscription
 * operator cannot hijack a locally curated .i2p name. Duplicate lines
 * inside one source still follow last-wins (properties-style), and an
 * explicit local add/replace is an operator action that may re-point a
 * name. Declined offers are counted in a saturating in-memory counter.
 * The diagnostic contains aggregate counts only. Bounded conflict rows
 * keep the name, full public destination and sanitized source host in
 * the merge-conflicts.txt sidecar; explicit local resolution adopts or
 * dismisses one row without leaking source URLs or destinations in
 * diagnostics.
 *
 * Feed retraction: a subscription may ask for the removal of a name it
 * created with the legacy feed form
 * "&lt;name&gt;=&lt;destination&gt;#!action=delete". An origin must
 * be recorded both in memory and, for persistent books, in the bounded
 * entry-sources.txt sidecar, so the index keeps its legacy
 * "name,destination" columns and old readers stay compatible. A name
 * without a recorded origin (locally added, loaded from hosts.txt or
 * restored from an index whose sidecar is missing) is never deleted by
 * a feed. Deletion is persistent: it records the same tombstone as an
 * administrative remove.
 *
 * Host lines accept Java's trimmed/lower-cased name and trimmed
 * destination for signed Proposal 112 verification. Ordinary entries
 * carrying properties (including date/expires-only metadata, matching
 * Java Daemon's action==null path) require a valid canonical signature
 * over name=destination plus properties ordered by Java String.compareTo
 * UTF-16 code units (excluding sig); missing or altered signatures reject
 * the entry before merge/conflict handling, matching Java Daemon's
 * mustValidate behavior. Java HostTxtEntry/HostTxtParser have no whole-
 * property-text 4096 limit; native parsing uses the Java Blockfile
 * serialization per-key (255 UTF-8 bytes) and per-value (4096 UTF-8
 * bytes) bounds plus a separate native 8 KiB whole-line resource bound.
 * Verified ordinary properties are passive model data, keyed by name and
 * primary identity hash and persisted by the filesystem backend in
 * bounded #prop comment rows of entry-sources.txt; they never drive
 * actions, origins, tombstones or exports. Malformed/stale rows are
 * dropped individually and pruned on load; writes fail closed rather
 * than truncating. Signed-action metadata stays in the explicit local
 * review queue and is never auto-applied.
 *
 * Subscription ETag/Last-Modified records are keyed by the resolved
 * destination identity, so mixed-case subscription hosts share one
 * case-folded metadata entry.
 *
 * Fixed artifacts use the typed storage dispatcher. A configured
 * hosts export is a separate path and requires direct write mode.
 *
 */

#include <string.h>
#include <inttypes.h>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <iterator>
#include <array>
#include <cctype>
#include <limits>
#include <string>
#include <unordered_map>
#include <set>
#include <filesystem>
#include <sstream>
#include <chrono>
#include <charconv>
#include <cerrno>
#include <condition_variable>
#include <stdexcept>
#include <stop_token>
#include <system_error>
#include <thread>
#include <utility>
#include <openssl/sha.h>
#include <future>
#include <openssl/rand.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <boost/algorithm/string.hpp>
#include "Base.h"
#include "Crypto.h"
#include "Modern.h"
#include "Random.h"
#include "util.h"
#include "Timestamp.h"
#include "Identity.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "PrivateInput.h"
#include "Log.h"
#include "Config.h"
#include "HTTP.h"
#include "NetDb.hpp"
#include "ClientContext.h"
#include "BoostStream.h"
#include "AddressBook.h"
#include "I2CP.h"

namespace fs_lib = std::filesystem;

namespace i2p
{
namespace client
{
	bool JavaStringLess::operator() (std::string_view left, std::string_view right) const
	{
		struct Reader
		{
			std::string_view text;
			size_t pos = 0;
			uint16_t low = 0;
			bool hasLow = false;

			bool Next (uint16_t & unit)
			{
				if (hasLow)
				{
					unit = low;
					hasLow = false;
					return true;
				}
				if (pos >= text.size ()) return false;
				const auto byte = static_cast<unsigned char> (text[pos]);
				uint32_t code = 0xFFFD;
				size_t length = 1;
				auto continuation = [this] (size_t offset)
				{
					return pos + offset < text.size ()
						&& (static_cast<unsigned char> (text[pos + offset]) & 0xc0) == 0x80;
				};
				if (byte < 0x80)
					code = byte;
				else if (byte >= 0xc2 && byte <= 0xdf && continuation (1))
				{
					code = ((byte & 0x1fu) << 6)
						| (static_cast<unsigned char> (text[pos + 1]) & 0x3fu);
					length = 2;
				}
				else if (byte >= 0xe0 && byte <= 0xef && continuation (1) && continuation (2))
				{
					const uint32_t candidate = ((byte & 0x0fu) << 12)
						| ((static_cast<unsigned char> (text[pos + 1]) & 0x3fu) << 6)
						| (static_cast<unsigned char> (text[pos + 2]) & 0x3fu);
					if (candidate >= 0x800 && !(candidate >= 0xd800 && candidate <= 0xdfff))
					{
						code = candidate;
						length = 3;
					}
				}
				else if (byte >= 0xf0 && byte <= 0xf4 && continuation (1) && continuation (2)
					&& continuation (3))
				{
					const uint32_t candidate = ((byte & 0x07u) << 18)
						| ((static_cast<unsigned char> (text[pos + 1]) & 0x3fu) << 12)
						| ((static_cast<unsigned char> (text[pos + 2]) & 0x3fu) << 6)
						| (static_cast<unsigned char> (text[pos + 3]) & 0x3fu);
					if (candidate >= 0x10000 && candidate <= 0x10ffff)
					{
						code = candidate;
						length = 4;
					}
				}
				pos += length;
				if (code > 0xffff)
				{
					code -= 0x10000;
					unit = static_cast<uint16_t> (0xd800 + (code >> 10));
					low = static_cast<uint16_t> (0xdc00 + (code & 0x3ff));
					hasLow = true;
				}
				else
					unit = static_cast<uint16_t> (code);
				return true;
			}
		};
		Reader first { left }, second { right };
		for (;;)
		{
			uint16_t a = 0, b = 0;
			const bool hasA = first.Next (a);
			const bool hasB = second.Next (b);
			if (!hasA || !hasB) return !hasA && hasB;
			if (a != b) return a < b;
		}
	}

	namespace
	{
		using i2p::data::StorageArtifact;

		bool DelegatedStorage ()
		{
			return i2p::data::RequiresArtifactStorage ();
		}

		bool WriteBook (StorageArtifact kind, std::string_view name, std::string_view bytes)
		{
			return i2p::data::WriteArtifact (
				kind, name, { reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size () });
		}

		// Snapshot one bounded regular address-book artifact through an
		// already-open leaf descriptor. A swap to a symlink, short read or
		// concurrent replacement fails instead of mixing two file versions.
		bool ReadRegularSnapshot (const std::string & path, size_t limit, std::string & out)
		{
			out.clear ();
			if (path.empty ()) return false;
#ifdef _WIN32
			HANDLE file = CreateFileW (std::filesystem::path (path).c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr,
				OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE) return false;
			auto closeFile = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
			BY_HANDLE_FILE_INFORMATION info { };
			if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
				|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow > limit)
				return false;
			out.resize (info.nFileSizeLow);
			size_t offset = 0;
			while (offset < out.size ())
			{
				DWORD count = 0;
				const auto chunk = static_cast<DWORD> (std::min<size_t> (out.size () - offset, 0x10000));
				if (!ReadFile (file, out.data () + offset, chunk, &count, nullptr) || !count)
				{
					out.clear ();
					return false;
				}
				offset += count;
			}
			BY_HANDLE_FILE_INFORMATION after { };
			if (!GetFileInformationByHandle (file, &after) || after.nNumberOfLinks != 1 || after.nFileSizeHigh
				|| after.nFileSizeLow != info.nFileSizeLow
				|| (after.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
			{
				out.clear ();
				return false;
			}
			return true;
#else
			int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
#ifdef O_NOCTTY
			flags |= O_NOCTTY;
#endif
			const int file = ::open (path.c_str (), flags);
			if (file < 0) return false;
			auto closeFile = i2p::modern::ScopeExit ([file] { ::close (file); });
			struct stat before { };
			if (fstat (file, &before) || !S_ISREG (before.st_mode) || before.st_nlink != 1 || before.st_size < 0
				|| static_cast<uint64_t> (before.st_size) > limit)
				return false;
			out.resize (static_cast<size_t> (before.st_size));
			for (size_t used = 0; used < out.size ();)
			{
				const auto count = ::read (file, out.data () + used, out.size () - used);
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0)
				{
					out.clear ();
					return false;
				}
				used += static_cast<size_t> (count);
			}
			struct stat after { };
			if (fstat (file, &after) || after.st_nlink != 1 || after.st_size != before.st_size
				|| after.st_mtime != before.st_mtime || after.st_ctime != before.st_ctime)
			{
				out.clear ();
				return false;
			}
#ifdef __APPLE__
			if (after.st_mtimespec.tv_nsec != before.st_mtimespec.tv_nsec
				|| after.st_ctimespec.tv_nsec != before.st_ctimespec.tv_nsec)
			{
				out.clear ();
				return false;
			}
#else
			if (after.st_mtim.tv_nsec != before.st_mtim.tv_nsec || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec)
			{
				out.clear ();
				return false;
			}
#endif
			return true;
#endif
		}

		constexpr size_t MAX_SUBSCRIPTION_BODY = 5 * 1024 * 1024;
		constexpr size_t MAX_LOCAL_HOSTS = 32 * 1024 * 1024;
		constexpr size_t MAX_SUBSCRIPTION_ENTRIES = 10000;
		// subscriptions.txt is a small operator file: cap the bytes and lines
		// read so a corrupt or hostile file cannot force a large allocation.
		constexpr size_t MAX_SUBSCRIPTION_FILE = 64 * 1024;
		constexpr size_t MAX_SUBSCRIPTION_FILE_LINES = 4096;
		// An operator-initiated add/remove should be fetched promptly, but
		// the timer belongs to the destination's io_context and must not be
		// armed with a zero delay from another thread.
		constexpr std::chrono::seconds SUBSCRIPTION_RELOAD_DELAY { 1 };
		// Java HostTxtEntry.parseProps/HostTxtParser impose no whole-property
		// text length limit. Java BlockfileNamingService serialization limits
		// each property key to 255 UTF-8 bytes and each value to 4096 UTF-8
		// bytes (inclusive) and the serialized properties block to 65535
		// bytes. Native parsing adopts the per-key/per-value serialization
		// bounds for portability while keeping its own 8 KiB whole-line
		// resource bound (documented as native, not a Java parser limit).
		constexpr size_t MAX_HOST_PROPERTY_KEY_BYTES = 255;
		constexpr size_t MAX_HOST_PROPERTY_VALUE_BYTES = 4096;
		constexpr size_t MAX_HOST_LINE = 8 * 1024;
		constexpr size_t MAX_SIGNED_ACTIONS = 128;
		constexpr uint64_t SIGNED_LIFETIME = 7 * 86400;
		// entry-sources.txt is written by the book itself: one
		// "name&lt;TAB&gt;origin" line per entry that a subscription
		// supplied. The bounds follow the merge entry cap (10000 addresses)
		// with room for the origin column.
		constexpr size_t MAX_ADDRESS_SOURCE_FILE = 1024 * 1024;
		constexpr size_t MAX_ADDRESS_SOURCE_ENTRIES = 20000;
		constexpr std::string_view SOURCE_HEADER
			= "# Origin of address-book entries supplied by a subscription; name<TAB>origin.\n";
		constexpr size_t MAX_SUBSCRIPTION_FETCH_FILE = 64;
		constexpr size_t MAX_SUBSCRIPTION_VALIDATORS = 16 * 1024;

		// These two lines become HTTP request fields on the next download.
		bool ValidSubscriptionValidators (std::string_view etag, std::string_view modified)
		{
			auto control = [] (unsigned char c) { return c < 0x20 || c == 0x7f; };
			return etag.size () <= MAX_SUBSCRIPTION_VALIDATORS - 2
				&& modified.size () <= MAX_SUBSCRIPTION_VALIDATORS - 2 - etag.size ()
				&& std::ranges::none_of (etag, control) && std::ranges::none_of (modified, control);
		}

		// Last-fetched state lives in a private atomic sidecar next to the
		// per-subscription ETag records. Its leaf is a canonical base32
		// digest of a fixed domain and the resolved subscription identity,
		// so it reuses the existing AddressEtag artifact writer and cannot
		// collide with another subscription's ETag file in practice.
		std::string SubscriptionFetchArtifactName (const i2p::data::IdentHash & subscription)
		{
			static constexpr std::string_view domain = "openi2pd-subscription-fetched-v1:";
			std::string input (domain);
			input.append (subscription.ToBase32 ());
			std::array<uint8_t, 32> digest { };
			if (!SHA256 (reinterpret_cast<const uint8_t *> (input.data ()), input.size (), digest.data ())) return { };
			return i2p::data::ByteStreamToBase32 (digest.data (), digest.size ());
		}

		bool ParseSubscriptionFetchTimestamp (std::string_view contents, uint64_t & timestamp)
		{
			if (contents.empty () || contents.size () > MAX_SUBSCRIPTION_FETCH_FILE) return false;
			if (contents.back () == '\n') contents.remove_suffix (1);
			if (contents.empty () || contents.size () > 20) return false;
			if (contents.size () > 1 && contents.front () == '0') return false;
			for (char ch : contents)
				if (ch < '0' || ch > '9') return false;
			uint64_t parsed = 0;
			const auto result = std::from_chars (contents.data (), contents.data () + contents.size (), parsed);
			if (result.ec != std::errc { } || result.ptr != contents.data () + contents.size () || !parsed)
				return false;
			timestamp = parsed;
			return true;
		}

		constexpr uint32_t PUNYCODE_BASE = 36;
		constexpr uint32_t PUNYCODE_TMIN = 1;
		constexpr uint32_t PUNYCODE_TMAX = 26;
		constexpr uint32_t PUNYCODE_SKEW = 38;
		constexpr uint32_t PUNYCODE_DAMP = 700;
		constexpr uint32_t PUNYCODE_INITIAL_BIAS = 72;
		constexpr uint32_t PUNYCODE_INITIAL_N = 128;

		uint32_t AdaptPunycode (uint64_t delta, uint32_t points, bool firstTime)
		{
			delta = firstTime ? delta / PUNYCODE_DAMP : delta / 2;
			delta += delta / points;
			uint32_t bias = 0;
			while (delta > ((PUNYCODE_BASE - PUNYCODE_TMIN) * PUNYCODE_TMAX) / 2)
			{
				delta /= PUNYCODE_BASE - PUNYCODE_TMIN;
				bias += PUNYCODE_BASE;
			}
			return bias + static_cast<uint32_t> ((PUNYCODE_BASE - PUNYCODE_TMIN + 1) * delta / (delta + PUNYCODE_SKEW));
		}

		char EncodePunycodeDigit (uint32_t digit)
		{
			return digit < 26 ? static_cast<char> ('a' + digit) : static_cast<char> ('0' + digit - 26);
		}

		int DecodePunycodeDigit (char ch)
		{
			if (ch >= 'a' && ch <= 'z') return ch - 'a';
			if (ch >= '0' && ch <= '9') return 26 + (ch - '0');
			return -1;
		}

		bool DecodeUtf8Label (std::string_view input, std::vector<uint32_t> & points)
		{
			points.clear ();
			if (input.empty () || input.size () > idn::MAX_LABEL_UNICODE_LENGTH * 4) return false;
			for (size_t i = 0; i < input.size ();)
			{
				const auto lead = static_cast<unsigned char> (input[i++]);
				uint32_t code = 0;
				unsigned count = 0;
				if (lead < 0x80)
					code = lead;
				else if (lead >= 0xc2 && lead <= 0xdf)
				{
					code = lead & 0x1f;
					count = 1;
				}
				else if (lead >= 0xe0 && lead <= 0xef)
				{
					code = lead & 0x0f;
					count = 2;
				}
				else if (lead >= 0xf0 && lead <= 0xf4)
				{
					code = lead & 0x07;
					count = 3;
				}
				else
					return false;
				if (input.size () - i < count) return false;
				for (unsigned j = 0; j < count; ++j)
				{
					const auto part = static_cast<unsigned char> (input[i++]);
					if ((part & 0xc0) != 0x80) return false;
					code = (code << 6) | (part & 0x3f);
				}
				if ((count == 2 && code < 0x800) || (count == 3 && (code < 0x10000 || code > 0x10ffff))
					|| code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
					return false;
				if (code >= 'A' && code <= 'Z') code = code - 'A' + 'a';
				points.push_back (code);
				if (points.size () > idn::MAX_LABEL_UNICODE_LENGTH) return false;
			}
			return !points.empty ();
		}

		bool AppendUtf8 (uint32_t code, std::string & out)
		{
			if (code <= 0x7f)
				out.push_back (static_cast<char> (code));
			else if (code <= 0x7ff)
			{
				out.push_back (static_cast<char> (0xc0 | (code >> 6)));
				out.push_back (static_cast<char> (0x80 | (code & 0x3f)));
			}
			else if (code <= 0xffff)
			{
				out.push_back (static_cast<char> (0xe0 | (code >> 12)));
				out.push_back (static_cast<char> (0x80 | ((code >> 6) & 0x3f)));
				out.push_back (static_cast<char> (0x80 | (code & 0x3f)));
			}
			else if (code <= 0x10ffff)
			{
				out.push_back (static_cast<char> (0xf0 | (code >> 18)));
				out.push_back (static_cast<char> (0x80 | ((code >> 12) & 0x3f)));
				out.push_back (static_cast<char> (0x80 | ((code >> 6) & 0x3f)));
				out.push_back (static_cast<char> (0x80 | (code & 0x3f)));
			}
			else
				return false;
			return true;
		}

		bool IsDangerousUnicodeCodePoint (uint32_t code)
		{
			if (code < 0x20 || (code >= 0x7f && code <= 0x9f)) return true;
			if (code == 0xa0 || code == 0xad || code == 0x061c || code == 0x1680 || code == 0x180e) return true;
			if (code >= 0x2000 && code <= 0x200f) return true;
			if (code >= 0x2028 && code <= 0x202f) return true;
			if (code == 0x205f || (code >= 0x2060 && code <= 0x206f)) return true;
			if (code == 0x3000 || code == 0x3002 || code == 0xfeff || code == 0xff0e || code == 0xff61) return true;
			if (code >= 0xfdd0 && code <= 0xfdef) return true;
			if ((code & 0xffff) == 0xfffe || (code & 0xffff) == 0xffff) return true;
			if (code >= 0xe000 && code <= 0xf8ff) return true;
			if (code >= 0xf0000 && code <= 0xffffd) return true;
			if (code >= 0x100000 && code <= 0x10fffd) return true;
			return false;
		}

		bool IsRightToLeftCodePoint (uint32_t code)
		{
			return (code >= 0x0590 && code <= 0x08ff) || (code >= 0xfb1d && code <= 0xfdff)
				|| (code >= 0xfe70 && code <= 0xfeff) || (code >= 0x10800 && code <= 0x10fff)
				|| (code >= 0x1e800 && code <= 0x1efff);
		}

		bool IsLeftToRightLetter (uint32_t code)
		{
			return (code >= 'a' && code <= 'z') || (code >= 0x00c0 && code <= 0x02af)
				|| (code >= 0x0370 && code <= 0x052f) || (code >= 0x10a0 && code <= 0x10ff)
				|| (code >= 0x1e00 && code <= 0x1fff) || (code >= 0x2c00 && code <= 0x2c5f)
				|| (code >= 0x3040 && code <= 0x30ff) || (code >= 0x3400 && code <= 0x9fff)
				|| (code >= 0xac00 && code <= 0xd7af);
		}

		bool ValidateUnicodeLabel (const std::vector<uint32_t> & points)
		{
			if (points.empty () || points.size () > idn::MAX_LABEL_UNICODE_LENGTH) return false;
			if (points.front () == '-' || points.back () == '-') return false;
			bool hasNonAscii = false;
			bool hasRtl = false;
			bool hasLtr = false;
			bool hasEuropeanDigit = false;
			bool hasArabicDigit = false;
			for (uint32_t code : points)
			{
				if (code < 0x80)
				{
					if (!((code >= 'a' && code <= 'z') || (code >= '0' && code <= '9') || code == '-')) return false;
				}
				else
				{
					hasNonAscii = true;
					if (IsDangerousUnicodeCodePoint (code)) return false;
				}
				if (IsRightToLeftCodePoint (code)) hasRtl = true;
				if (IsLeftToRightLetter (code)) hasLtr = true;
				if (code >= '0' && code <= '9') hasEuropeanDigit = true;
				if ((code >= 0x0660 && code <= 0x0669) || (code >= 0x06f0 && code <= 0x06f9)) hasArabicDigit = true;
			}
			if (!hasNonAscii) return false;
			if (hasRtl)
			{
				if (hasLtr) return false;
				if (!IsRightToLeftCodePoint (points.front ())) return false;
				const uint32_t last = points.back ();
				if (!IsRightToLeftCodePoint (last) && !(last >= '0' && last <= '9')
					&& !((last >= 0x0660 && last <= 0x0669) || (last >= 0x06f0 && last <= 0x06f9)))
					return false;
				if (hasEuropeanDigit && hasArabicDigit) return false;
			}
			return true;
		}

		bool EncodePunycode (const std::vector<uint32_t> & points, std::string & payload)
		{
			payload.clear ();
			size_t basic = 0;
			for (uint32_t code : points)
				if (code < 0x80)
				{
					payload.push_back (static_cast<char> (code));
					++basic;
				}
			if (payload.size () > idn::MAX_LABEL_ASCII_LENGTH) return false;
			if (basic) payload.push_back ('-');
			uint32_t n = PUNYCODE_INITIAL_N;
			uint64_t delta = 0;
			uint32_t bias = PUNYCODE_INITIAL_BIAS;
			size_t handled = basic;
			while (handled < points.size ())
			{
				uint32_t m = std::numeric_limits<uint32_t>::max ();
				for (uint32_t code : points)
					if (code >= n && code < m) m = code;
				if (m == std::numeric_limits<uint32_t>::max ()) return false;
				if (static_cast<uint64_t> (m - n) > (std::numeric_limits<uint64_t>::max () - delta) / (handled + 1))
					return false;
				delta += static_cast<uint64_t> (m - n) * (handled + 1);
				n = m;
				for (uint32_t code : points)
				{
					if (code < n)
					{
						if (delta == std::numeric_limits<uint64_t>::max ()) return false;
						++delta;
					}
					else if (code == n)
					{
						uint64_t q = delta;
						for (uint32_t k = PUNYCODE_BASE;; k += PUNYCODE_BASE)
						{
							if (payload.size () >= idn::MAX_LABEL_ASCII_LENGTH) return false;
							const uint32_t t
								= k <= bias ? PUNYCODE_TMIN : (k >= bias + PUNYCODE_TMAX ? PUNYCODE_TMAX : k - bias);
							if (q < t) break;
							const uint32_t digit = t + static_cast<uint32_t> ((q - t) % (PUNYCODE_BASE - t));
							payload.push_back (EncodePunycodeDigit (digit));
							q = (q - t) / (PUNYCODE_BASE - t);
						}
						payload.push_back (EncodePunycodeDigit (static_cast<uint32_t> (q)));
						bias = AdaptPunycode (delta, static_cast<uint32_t> (handled + 1), handled == basic);
						delta = 0;
						++handled;
					}
				}
				if (delta == std::numeric_limits<uint64_t>::max ()) return false;
				++delta;
				++n;
			}
			return true;
		}

		bool DecodePunycode (std::string_view payload, std::vector<uint32_t> & points)
		{
			points.clear ();
			if (payload.empty ()) return false;
			const auto delimiter = payload.rfind ('-');
			size_t pos = 0;
			if (delimiter != std::string_view::npos)
			{
				for (size_t i = 0; i < delimiter; ++i)
				{
					const auto byte = static_cast<unsigned char> (payload[i]);
					if (byte >= 0x80) return false;
					points.push_back (byte);
					if (points.size () > idn::MAX_LABEL_UNICODE_LENGTH) return false;
				}
				pos = delimiter + 1;
			}
			uint32_t n = PUNYCODE_INITIAL_N;
			uint64_t i = 0;
			uint32_t bias = PUNYCODE_INITIAL_BIAS;
			while (pos < payload.size ())
			{
				const uint64_t oldi = i;
				uint64_t w = 1;
				for (uint32_t k = PUNYCODE_BASE;; k += PUNYCODE_BASE)
				{
					if (pos >= payload.size ()) return false;
					const int digit = DecodePunycodeDigit (payload[pos++]);
					if (digit < 0) return false;
					if (static_cast<uint64_t> (digit) > (std::numeric_limits<uint64_t>::max () - i) / w) return false;
					i += static_cast<uint64_t> (digit) * w;
					const uint32_t t
						= k <= bias ? PUNYCODE_TMIN : (k >= bias + PUNYCODE_TMAX ? PUNYCODE_TMAX : k - bias);
					if (static_cast<uint32_t> (digit) < t) break;
					if (w > std::numeric_limits<uint64_t>::max () / (PUNYCODE_BASE - t)) return false;
					w *= PUNYCODE_BASE - t;
					if (k > 10000000) return false;
				}
				const size_t outLength = points.size () + 1;
				bias = AdaptPunycode (i - oldi, static_cast<uint32_t> (outLength), oldi == 0);
				if (i / outLength > 0x10ffff - n) return false;
				n += static_cast<uint32_t> (i / outLength);
				i %= outLength;
				if (n < 0x80 || n > 0x10ffff || (n >= 0xd800 && n <= 0xdfff)) return false;
				if (points.size () >= idn::MAX_LABEL_UNICODE_LENGTH) return false;
				points.insert (points.begin () + static_cast<std::ptrdiff_t> (i), n);
				++i;
			}
			return !points.empty ();
		}

		bool DecodePunycodeLabel (std::string_view ascii, std::vector<uint32_t> & points)
		{
			if (!ascii.starts_with ("xn--") || ascii.size () <= 4 || ascii.size () > idn::MAX_LABEL_ASCII_LENGTH)
				return false;
			for (char ch : ascii)
				if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
			const auto payload = ascii.substr (4);
			if (!DecodePunycode (payload, points) || !ValidateUnicodeLabel (points)) return false;
			std::string canonical;
			return EncodePunycode (points, canonical) && canonical == payload;
		}

		bool SchemeIs (std::string_view scheme, std::string_view expected)
		{
			if (scheme.size () != expected.size ()) return false;
			for (size_t i = 0; i < scheme.size (); i++)
			{
				char ch = scheme[i];
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
				if (ch != expected[i]) return false;
			}
			return true;
		}

		bool ParseSubscriptionURLHost (std::string_view link, std::string & host)
		{
			std::string relaxed (link);
			if (const auto schemeEnd = relaxed.find ("://"); schemeEnd != std::string::npos)
			{
				const auto authorityEnd = relaxed.find_first_of ("/?#", schemeEnd + 3);
				if (authorityEnd != std::string::npos && relaxed[authorityEnd] == '?')
					relaxed.insert (authorityEnd, "/");
			}
			i2p::http::URL url;
			if (!url.parse (relaxed) || url.host.empty ()) return false;
			host = std::move (url.host);
			return true;
		}

		std::optional<i2p::data::IdentHash> ResolveSubscriptionIdentity (AddressBook & book, std::string_view link)
		{
			std::string host;
			if (!ParseSubscriptionURLHost (link, host)) return std::nullopt;
			auto normalized = NormalizeHostName (host);
			if (HasSuffixIgnoreCase (normalized, ".i2p.alt")) normalized.resize (normalized.size () - 4);
			if (normalized.ends_with (".b32.i2p"))
			{
				auto address = std::make_shared<Address> (normalized.substr (0, normalized.size () - 8));
				if (address->IsIdentHash ()) return address->identHash;
				return std::nullopt;
			}
			if (!normalized.ends_with (".i2p")) return std::nullopt;
			auto address = book.FindAddress (normalized);
			if (address && address->IsIdentHash ()) return address->identHash;
			if (normalized.starts_with ("www."))
			{
				address = book.FindAddress (std::string_view (normalized).substr (4));
				if (address && address->IsIdentHash ()) return address->identHash;
			}
			return std::nullopt;
		}

		bool EqualIgnoreCase (std::string_view left, std::string_view right)
		{
			if (left.size () != right.size ()) return false;
			for (size_t i = 0; i < left.size (); i++)
			{
				char a = left[i];
				char b = right[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a - 'A' + 'a');
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b - 'A' + 'a');
				if (a != b) return false;
			}
			return true;
		}

		// A blinded (b33) name is decoded locally and is never resolved
		// through the address book, so a resolver miss for it must not be
		// remembered.
		bool IsBlindedHostName (std::string_view normalized)
		{
			std::string_view host = normalized;
			if (HasSuffixIgnoreCase (host, ".i2p.alt")) host.remove_suffix (4);
			if (!HasSuffixIgnoreCase (host, ".i2p")) return false;
			host.remove_suffix (4);
			if (HasSuffixIgnoreCase (host, ".b33")) return true;
			auto dot = host.rfind ('.');
			auto label = dot == std::string_view::npos ? host : host.substr (dot + 1);
			return label.size () > B33_ADDRESS_THRESHOLD;
		}

		struct HostLine
		{
			using PropertyMap = std::map<std::string_view, std::string_view, JavaStringLess>;
			std::string name, destination;
			PropertyMap properties;
			bool hasPrefix = false;

			std::string_view Get (std::string_view key) const
			{
				auto it = properties.find (key);
				return it == properties.end () ? std::string_view { } : it->second;
			}

			// Java String.trim() removes chars <= U+0020 from both ends.
			static std::string_view Trim (std::string_view value)
			{
				size_t start = 0;
				while (start < value.size () && static_cast<unsigned char> (value[start]) <= 0x20) ++start;
				size_t end = value.size ();
				while (end > start && static_cast<unsigned char> (value[end - 1]) <= 0x20) --end;
				return value.substr (start, end - start);
			}

			// HostTxtEntry.parseProps: trim the whole property text (Java
			// String.trim), split on '#', require non-empty unique keys and
			// non-empty values, and preserve internal key/value spaces.
			// Trailing empty split fields are ignored like Java String.split().
			// Native per-key/per-value byte bounds match Java Blockfile
			// serialization; the whole line bound is a separate native limit.
			// Unlike Java's fallback to a property-less entry, oversized or
			// malformed text rejects the complete line so it cannot become an
			// accepted entry.
			static bool ParseProperties (std::string_view text, PropertyMap & output)
			{
				text = Trim (text);
				if (text.empty ()) return false;
				size_t effective = text.size ();
				while (effective && text[effective - 1] == '#') --effective;
				if (!effective) return false;
				text = text.substr (0, effective);
				size_t start = 0;
				bool found = false;
				for (;;)
				{
					const auto end = text.find ('#', start);
					const auto pair
						= text.substr (start, end == std::string_view::npos ? std::string_view::npos : end - start);
					if (pair.empty ()) return false;
					const auto eq = pair.find ('=');
					if (eq == std::string_view::npos || !eq || eq + 1 >= pair.size ()) return false;
					const auto key = pair.substr (0, eq);
					const auto value = pair.substr (eq + 1);
					if (key.size () > MAX_HOST_PROPERTY_KEY_BYTES
						|| value.size () > MAX_HOST_PROPERTY_VALUE_BYTES)
						return false;
					if (!output.emplace (key, value).second) return false;
					found = true;
					if (end == std::string_view::npos) break;
					start = end + 1;
				}
				return found;
			}

			static bool IsActionProperty (std::string_view key)
			{
				return key == "action" || key == "date" || key == "expires" || key == "sig" || key == "oldsig"
					|| key == "olddest" || key == "oldname" || key == "name" || key == "dest";
			}

			bool HasActionProperty () const
			{
				for (const auto & property : properties)
				{
					const auto key = property.first;
					// sig/date/expires are ordinary-entry metadata too;
					// Java Daemon selects an action only from "action" or
					// command-specific property forms, never timing alone.
					if (key == "sig" || key == "date" || key == "expires") continue;
					if (IsActionProperty (key)) return true;
				}
				return false;
			}

			// Signed action records keep the strict Java property
			// allowlist. Ordinary property-bearing entries are validated
			// syntactically above and signature-checked before merge; their
			// verified properties are passive model/storage data and never
			// change trust, origin, action or tombstone decisions.
			bool ValidateActionProperties () const
			{
				if (hasPrefix && (!Get ("name").empty () || !Get ("dest").empty ())) return false;
				for (const auto & property : properties)
					if (!IsActionProperty (property.first)) return false;
				return true;
			}

			bool Parse (std::string_view line)
			{
				name.clear ();
				destination.clear ();
				properties.clear ();
				hasPrefix = false;
				if (line.size () > MAX_HOST_LINE) return false;
				if (line.find ('\0') != line.npos || line.find ('\r') != line.npos) return false;
				if (line.starts_with (';')) return false;
				const auto comment = line.find ('#');
				std::string_view kv = line;
				std::string_view props;
				bool hasProps = false;
				if (comment != line.npos)
				{
					if (comment + 1 < line.size () && line[comment + 1] == '!')
					{
						hasProps = true;
						if (comment + 2 < line.size ()) props = line.substr (comment + 2);
					}
					kv = line.substr (0, comment);
				}
				if (comment == 0)
				{
					if (!hasProps) return false;
					if (!ParseProperties (props, properties)) return false;
					name.assign (Get ("name"));
					destination.assign (Get ("dest"));
					return true;
				}
				const auto eq = kv.find ('=');
				if (eq == std::string_view::npos || !eq) return false;
				const auto rawName = Trim (kv.substr (0, eq));
				const auto rawDest = Trim (kv.substr (eq + 1));
				if (rawName.empty () || rawDest.empty ()) return false;
				hasPrefix = true;
				name.assign (rawName);
				destination.assign (rawDest);
				if (hasProps && !ParseProperties (props, properties)) return false;
				return true;
			}

			// Java HostTxtParser lowercases the trimmed name and trims
			// the destination before HostTxtEntry signs or verifies it.
			// OrderedProperties sorts keys; inner and removal signatures
			// omit both signature properties. A command-only removal line
			// signs only its properties.
			std::string Canonical (bool inner) const
			{
				std::string output;
				if (hasPrefix)
				{
					output.reserve (name.size () + destination.size () + 1);
					for (char ch : name)
					{
						if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
						output.push_back (ch);
					}
					output.push_back ('=');
					output.append (destination);
				}
				bool first = true;
				for (auto [key, value] : properties)
				{
					if (key == "sig" || (inner && key == "oldsig")) continue;
					output.append (first ? "#!" : "#").append (key).append ("=").append (value);
					first = false;
				}
				return output;
			}

			static bool Verify (
				const i2p::data::IdentityEx & identity, std::string_view body, std::string_view signature)
			{
				const auto size = identity.GetSignatureLen ();
				if (!size || size > 512 || signature.size () != 4 * ((size + 2) / 3)) return false;
				std::vector<uint8_t> bytes (size);
				return i2p::data::Base64ToByteStream (signature, bytes) == size
					&& i2p::data::ByteStreamToBase64 (bytes.data (), size) == signature
					&& identity.Verify (reinterpret_cast<const uint8_t *> (body.data ()), body.size (), bytes.data ());
			}

			static std::shared_ptr<const i2p::data::IdentityEx> Decode (std::string_view encoded)
			{
				if (!IsValidDestinationLength (encoded)) return nullptr;
				auto identity = std::make_shared<i2p::data::IdentityEx> ();
				if (!identity->FromBase64 (encoded) || identity->ToBase64 () != encoded || identity->IsRSA ()
					|| identity->GetFullLen () < MIN_IDENTITY_LENGTH || identity->GetFullLen () > MAX_IDENTITY_LENGTH)
					return nullptr;
				return identity;
			}
		};

		constexpr size_t MAX_STORED_PROPERTY_BLOB = MAX_HOST_LINE * 2;

		// Validate stored properties directly without reconstructing a text
		// line and trimming it again: a Java-signed entry may legitimately
		// contain leading/trailing spaces inside a key or value, and sorting
		// can move such a property to the reconstructed line edges.
		bool ValidStoredProperties (const Address::Properties & properties)
		{
			if (properties.empty ()) return false;
			auto hasForbidden = [] (std::string_view part)
			{
				return std::ranges::any_of (part,
					[] (unsigned char c) { return c == '#' || c == '\0' || c == '\r' || c == '\n'; });
			};
			size_t canonicalSize = 0;
			for (const auto & [key, value] : properties)
			{
				if (key.empty () || value.empty () || key.find ('=') != std::string_view::npos
					|| hasForbidden (key) || hasForbidden (value))
					return false;
				if (key.size () > MAX_HOST_PROPERTY_KEY_BYTES
					|| value.size () > MAX_HOST_PROPERTY_VALUE_BYTES)
					return false;
				canonicalSize += key.size () + value.size () + 2;
				if (canonicalSize >= MAX_HOST_LINE) return false;
			}
			return true;
		}

		std::string EncodeAddressProperties (const Address::Properties & properties)
		{
			if (!ValidStoredProperties (properties)) return { };
			std::string blob;
			for (const auto & [key, value] : properties)
			{
				blob.append (std::to_string (key.size ())).push_back (':');
				blob.append (key);
				blob.append (std::to_string (value.size ())).push_back (':');
				blob.append (value);
				if (blob.size () > MAX_STORED_PROPERTY_BLOB) return { };
			}
			return i2p::data::ByteStreamToBase64 (reinterpret_cast<const uint8_t *> (blob.data ()), blob.size ());
		}

		bool DecodeAddressProperties (std::string_view encoded, Address::Properties & properties)
		{
			properties.clear ();
			if (encoded.empty () || encoded.size () % 4 || encoded.size () > MAX_STORED_PROPERTY_BLOB * 2) return false;
			size_t padding = 0;
			if (encoded.ends_with ("=="))
				padding = 2;
			else if (encoded.ends_with ('='))
				padding = 1;
			const auto rawSize = encoded.size () / 4 * 3 - padding;
			if (!rawSize || rawSize > MAX_STORED_PROPERTY_BLOB) return false;
			std::string raw (rawSize, '\0');
			if (i2p::data::Base64ToByteStream (
					encoded, reinterpret_cast<uint8_t *> (raw.data ()), raw.size ()) != raw.size ())
				return false;
			if (i2p::data::ByteStreamToBase64 (reinterpret_cast<const uint8_t *> (raw.data ()), raw.size ()) != encoded)
				return false;
			const std::string_view input (raw);
			size_t pos = 0;
			auto readLength = [&input, &pos] (size_t & length)
			{
				size_t value = 0;
				bool any = false;
				while (pos < input.size () && input[pos] >= '0' && input[pos] <= '9')
				{
					any = true;
					if (value > 100000) return false;
					value = value * 10 + static_cast<size_t> (input[pos++] - '0');
				}
				if (!any || pos >= input.size () || input[pos++] != ':' || !value)
					return false;
				length = value;
				return true;
			};
			std::string_view previous;
			bool hasPrevious = false;
			while (pos < input.size ())
			{
				size_t keyLength = 0, valueLength = 0;
				if (!readLength (keyLength) || keyLength > input.size () - pos) return false;
				const auto key = input.substr (pos, keyLength);
				pos += keyLength;
				if (!readLength (valueLength) || valueLength > input.size () - pos) return false;
				const auto value = input.substr (pos, valueLength);
				pos += valueLength;
				// Canonical order is Java String.compareTo UTF-16 order,
				// matching the signed preimage.
				JavaStringLess less;
				if (hasPrevious && !less (previous, key)) return false;
				previous = key;
				hasPrevious = true;
				if (!properties.emplace (std::string (key), std::string (value)).second) return false;
			}
			return ValidStoredProperties (properties);
		}

		// A batch owns all input retained for the later locked merge.
		struct HostBatch
		{
			struct Offer
			{
				std::string name;
				std::shared_ptr<const i2p::data::IdentityEx> identity;
				bool retract;
				Address::Properties properties;
			};
			std::vector<Offer> offers;
			std::vector<std::string> actions;
		};

		// Read outside the book mutex. No borrowed text, partially read batch
		// or signature request can escape a failed read. A malformed complete
		// record is skippable. A damaged final record could mean truncation.
		bool ReadHostBatch (std::istream & input, bool update, HostBatch & batch)
		{
			size_t remaining = update ? MAX_SUBSCRIPTION_BODY : MAX_LOCAL_HOSTS;
			std::array<char, MAX_HOST_LINE + 2> buffer; // optional CR and terminator
			for (;;)
			{
				input.getline (buffer.data (), static_cast<std::streamsize> (buffer.size ()));
				if (input.bad ()) return false;
				const auto count = static_cast<size_t> (input.gcount ());
				if (count > remaining) return false;
				remaining -= count;
				if (input.fail ())
				{
					if (input.eof ()) return !count;
					if (count != buffer.size () - 1) return false;
					input.clear ();
					input.ignore (static_cast<std::streamsize> (remaining + 1), '\n');
					const auto skipped = static_cast<size_t> (input.gcount ());
					if (!input.good () || skipped > remaining) return false;
					remaining -= skipped;
					continue;
				}
				if (!count) return input.eof ();
				// getline includes the delimiter in gcount, unless it saw EOF.
				std::string_view line (buffer.data (), count - (input.eof () ? 0u : 1u));
				if (!input.eof () && line.ends_with ('\r')) line.remove_suffix (1);
				if (line.empty () || line.starts_with (';') || (line.starts_with ('#') && !line.starts_with ("#!")))
					continue;
				HostLine parsed;
				if (!parsed.Parse (line))
				{
					if (input.eof ()) return false;
					continue;
				}
				const auto hash = line.find ('#');
				const bool retract = hash != line.npos && line.substr (hash) == "#!action=delete";
				if (!parsed.hasPrefix || (!retract && parsed.HasActionProperty ()))
				{
					if (batch.actions.size () < MAX_SIGNED_ACTIONS) batch.actions.emplace_back (line);
					continue;
				}
				if (!IsValidHostName (parsed.name))
				{
					if (input.eof ()) return false;
					continue;
				}
				auto identity = HostLine::Decode (parsed.destination);
				if (!identity)
				{
					if (input.eof ()) return false;
					continue;
				}
				// Java Daemon sets mustValidate whenever hprops is non-null:
				// an ordinary property-bearing entry requires the exact
				// canonical sig over name=dest plus sorted props (sig omitted).
				if (!parsed.properties.empty () && !retract
					&& !parsed.Verify (*identity, parsed.Canonical (false), parsed.Get ("sig")))
					continue;
				if (batch.offers.size () == MAX_SUBSCRIPTION_ENTRIES) return false;
				HostBatch::Offer offer;
				offer.name = NormalizeHostName (parsed.name);
				offer.identity = std::move (identity);
				offer.retract = retract;
				if (!retract && !parsed.properties.empty ())
				{
					for (const auto & [key, value] : parsed.properties)
						offer.properties.emplace (std::string (key), std::string (value));
					if (!ValidStoredProperties (offer.properties)) continue;
				}
				batch.offers.push_back (std::move (offer));
			}
		}

		// Stored names and origins cannot contain the tab separator.
		bool ParseAddressSourceLine (std::string_view line, std::string & name, std::string & origin)
		{
			auto tab = line.find ('\t');
			if (tab == std::string_view::npos) return false;
			auto left = line.substr (0, tab);
			auto right = line.substr (tab + 1);
			if (left.empty () || left.size () > 255 || right.empty () || right.size () > 255) return false;
			name = NormalizeHostName (left);
			origin.assign (right);
			return true;
		}

		// Sanitize one conflict source host label. URL scheme, userinfo,
		// port, path and query are stripped through the existing host
		// parser; only a bounded canonical printable host label survives.
		std::string SanitizeMergeSource (std::string_view source)
		{
			if (source.empty ()) return { };
			if (source.size () > 4096) return { };
			std::string host;
			if (!ParseSubscriptionURLHost (source, host)) return { };
			if (host.empty () || host.size () > MAX_MERGE_CONFLICT_SOURCE_LENGTH) return { };
			if (host.front () == '.' || host.back () == '.' || host.find ("..") != std::string::npos) return { };
			for (char & ch : host)
			{
				const auto byte = static_cast<unsigned char> (ch);
				if (byte <= 0x20 || byte >= 0x7f) return { };
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
				if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '_')
					continue;
				return { };
			}
			return host;
		}

		bool ParseMergeConflictFile (
			std::string_view contents, std::vector<AddressBookStorage::ConflictRecord> & conflicts)
		{
			conflicts.clear ();
			constexpr auto header = i2p::data::MERGE_CONFLICTS_HEADER;
			if (contents.size () < header.size () || contents.size () > i2p::data::MERGE_CONFLICTS_LIMIT
				|| !contents.starts_with (header))
				return false;
			contents.remove_prefix (header.size ());
			if (contents.empty ()) return true;
			std::map<std::string, size_t, std::less<>> perName;
			std::map<std::pair<std::string, i2p::data::IdentHash>, bool> seen;
			while (!contents.empty ())
			{
				const auto eol = contents.find ('\n');
				if (eol == std::string_view::npos) return false;
				const auto line = contents.substr (0, eol);
				contents.remove_prefix (eol + 1);
				if (line.empty ()) return false;
				const auto first = line.find ('\t');
				if (first == std::string_view::npos) return false;
				const auto second = line.find ('\t', first + 1);
				if (second == std::string_view::npos) return false;
				if (line.find ('\t', second + 1) != std::string_view::npos) return false;
				const auto name = line.substr (0, first);
				const auto destination = line.substr (first + 1, second - first - 1);
				const auto sourceText = line.substr (second + 1);
				if (name.size () > 67 || !IsValidHostName (name) || NormalizeHostName (name) != name) return false;
				auto identity = HostLine::Decode (destination);
				if (!identity) return false;
				auto source = SanitizeMergeSource (sourceText);
				if (source != sourceText) return false;
				if (conflicts.size () >= MAX_MERGE_CONFLICTS) return false;
				if (++perName[std::string (name)] > MAX_MERGE_CONFLICTS_PER_NAME) return false;
				const std::pair<std::string, i2p::data::IdentHash> key { std::string (name),
					identity->GetIdentHash () };
				if (!seen.emplace (key, true).second) return false;
				AddressBookStorage::ConflictRecord record;
				record.name.assign (name);
				record.destination.assign (destination);
				record.source = std::move (source);
				conflicts.push_back (std::move (record));
			}
			return true;
		}

		// A persisted artifact is replaced by rename, so a regular file is
		// the only shape it can legitimately have. A pre-placed symlink (or
		// any other non-regular entry) is refused instead of being read
		// through, so an unrelated file can never be imported as address-book
		// state.
		bool IsRegularArtifact (const std::string & path)
		{
			std::error_code error;
			const auto status = std::filesystem::symlink_status (path, error);
			if (error) return false;
			if (std::filesystem::is_regular_file (status)) return true;
			if (std::filesystem::exists (status))
				LogPrint (eLogWarning, "Addressbook: Ignoring non-regular storage entry");
			return false;
		}
	}

	bool HasSuffixIgnoreCase (std::string_view value, std::string_view suffix)
	{
		if (value.size () < suffix.size ()) return false;
		auto tail = value.substr (value.size () - suffix.size ());
		for (size_t i = 0; i < suffix.size (); i++)
		{
			char ch = tail[i];
			char expected = suffix[i];
			if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
			if (expected >= 'A' && expected <= 'Z') expected = static_cast<char> (expected - 'A' + 'a');
			if (ch != expected) return false;
		}
		return true;
	}

	bool IsI2PHost (std::string_view host)
	{
		auto normalized = NormalizeHostName (host);
		if (!normalized.empty () && normalized.back () == '.') normalized.pop_back ();
		return HasSuffixIgnoreCase (normalized, ".i2p") || HasSuffixIgnoreCase (normalized, ".i2p.alt");
	}

	std::string NormalizeHostName (std::string_view name)
	{
		// Preserve candidate b33 text for the blinded-key parser, which
		// folds case and checks canonical Base32 itself. A candidate is
		// the label before an explicit b33 suffix or a final label above
		// the length threshold. Fold the rest of the name here.
		constexpr std::string_view b33Suffix = ".b33.i2p";
		constexpr std::string_view b33AltSuffix = ".b33.i2p.alt";
		bool explicitB33 = HasSuffixIgnoreCase (name, b33AltSuffix) && name.size () > b33AltSuffix.size ();
		if (!explicitB33) explicitB33 = HasSuffixIgnoreCase (name, b33Suffix) && name.size () > b33Suffix.size ();
		size_t labelEnd = name.size ();
		if (explicitB33)
			labelEnd
				= name.size () - (HasSuffixIgnoreCase (name, b33AltSuffix) ? b33AltSuffix.size () : b33Suffix.size ());
		else if (HasSuffixIgnoreCase (name, ".i2p.alt"))
			labelEnd = name.size () - 8;
		else if (HasSuffixIgnoreCase (name, ".i2p"))
			labelEnd = name.size () - 4;

		auto dot = labelEnd ? name.rfind ('.', labelEnd - 1) : std::string_view::npos;
		size_t labelStart = dot == std::string_view::npos ? 0 : dot + 1;
		bool b33 = explicitB33 || (labelEnd > labelStart && labelEnd - labelStart > B33_ADDRESS_THRESHOLD);

		std::string normalized (name);
		for (size_t i = 0; i < normalized.size (); i++)
		{
			if (b33 && i >= labelStart && i < labelEnd) continue;
			auto ch = normalized[i];
			if (ch >= 'A' && ch <= 'Z') normalized[i] = static_cast<char> (ch - 'A' + 'a');
		}
		return normalized;
	}

	namespace idn
	{
		bool EncodeLabel (std::string_view utf8, std::string & ascii)
		{
			ascii.clear ();
			if (utf8.empty ()) return false;
			std::vector<uint32_t> points;
			if (!DecodeUtf8Label (utf8, points)) return false;
			bool nonAscii = false;
			for (uint32_t code : points)
			{
				if (code >= 0x80)
				{
					nonAscii = true;
					break;
				}
			}
			if (!nonAscii)
			{
				std::string label;
				label.reserve (points.size ());
				for (uint32_t code : points) label.push_back (static_cast<char> (code));
				if (!IsValidLabel (label)) return false;
				ascii = std::move (label);
				return true;
			}
			if (!ValidateUnicodeLabel (points)) return false;
			std::string payload;
			if (!EncodePunycode (points, payload)) return false;
			std::string label ("xn--");
			label.append (payload);
			if (label.size () > MAX_LABEL_ASCII_LENGTH || !IsValidLabel (label)) return false;
			ascii = std::move (label);
			return true;
		}

		bool DecodeLabel (std::string_view ascii, std::string & utf8)
		{
			utf8.clear ();
			if (ascii.starts_with ("xn--"))
			{
				std::vector<uint32_t> points;
				if (!DecodePunycodeLabel (ascii, points)) return false;
				for (uint32_t code : points)
					if (!AppendUtf8 (code, utf8)) return false;
				return !utf8.empty ();
			}
			if (!IsValidLabel (ascii)) return false;
			utf8.assign (ascii);
			return true;
		}

		bool IsValidLabel (std::string_view ascii)
		{
			if (ascii.empty () || ascii.size () > MAX_LABEL_ASCII_LENGTH) return false;
			if (ascii.front () == '-' || ascii.back () == '-') return false;
			for (char ch : ascii)
				if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
			if (ascii.starts_with ("xn--"))
			{
				std::vector<uint32_t> points;
				return DecodePunycodeLabel (ascii, points);
			}
			return ascii.find ("--") == std::string_view::npos;
		}
	}

	bool IDNToASCIIHostName (std::string_view name, std::string & ascii)
	{
		ascii.clear ();
		if (name.empty () || name.size () > 255) return false;
		std::string result;
		result.reserve (name.size ());
		size_t start = 0;
		while (true)
		{
			const auto dot = name.find ('.', start);
			const auto label
				= name.substr (start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
			std::string encoded;
			if (!idn::EncodeLabel (label, encoded)) return false;
			if (!result.empty ()) result.push_back ('.');
			result.append (encoded);
			if (dot == std::string_view::npos) break;
			start = dot + 1;
			if (start >= name.size ()) return false;
		}
		if (result.size () > 255) return false;
		ascii = std::move (result);
		return true;
	}

	std::string IDNToUnicodeHostName (std::string_view ascii)
	{
		std::string result;
		result.reserve (ascii.size ());
		size_t start = 0;
		while (start <= ascii.size ())
		{
			const auto dot = ascii.find ('.', start);
			const auto label
				= ascii.substr (start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
			std::string decoded;
			if (label.starts_with ("xn--") && idn::DecodeLabel (label, decoded))
				result.append (decoded);
			else
				result.append (label);
			if (dot == std::string_view::npos) break;
			result.push_back ('.');
			start = dot + 1;
		}
		return result;
	}

	bool IsValidDestinationLength (std::string_view base64)
	{
		return base64.size () >= MIN_DESTINATION_BASE64_LENGTH && base64.size () <= MAX_DESTINATION_BASE64_LENGTH;
	}

	uint64_t SubscriptionUpdateIntervalSeconds (int hours)
	{
		const int bounded = std::clamp (hours, i2p::config::ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MIN,
			i2p::config::ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MAX);
		return static_cast<uint64_t> (bounded) * 3600ULL;
	}

	bool IsSubscriptionUpdateDue (uint64_t lastFetched, uint64_t now, uint64_t intervalSeconds)
	{
		if (!lastFetched || !intervalSeconds || lastFetched > now) return true;
		if (intervalSeconds > std::numeric_limits<uint64_t>::max () - lastFetched) return true;
		return now >= lastFetched + intervalSeconds;
	}

	uint64_t SubscriptionUpdateDelaySeconds (uint64_t lastFetched, uint64_t now, uint64_t intervalSeconds)
	{
		if (IsSubscriptionUpdateDue (lastFetched, now, intervalSeconds)) return 0;
		return lastFetched + intervalSeconds - now;
	}

	namespace
	{
		uint64_t SubscriptionRetryDelaySeconds (int retries, uint64_t configuredSeconds)
		{
			if (configuredSeconds < 1) configuredSeconds = 1;
			const int bounded = std::max (1, retries);
			uint64_t retrySeconds = static_cast<uint64_t> (bounded)
				* static_cast<uint64_t> (CONTINIOUS_SUBSCRIPTION_RETRY_TIMEOUT) * 60ULL;
			if (bounded > CONTINIOUS_SUBSCRIPTION_MAX_NUM_RETRIES || retrySeconds > configuredSeconds)
				retrySeconds = configuredSeconds;
			return retrySeconds ? retrySeconds : 1;
		}
	} // namespace

	bool IsValidHostName (std::string_view name)
	{
		auto normalized = NormalizeHostName (name);
		if (normalized.size () < 5 || normalized.size () > 67) return false;
		if (!normalized.ends_with (".i2p")) return false;
		if (normalized == "b32.i2p") return false;
		if (normalized.ends_with (".b32.i2p") || normalized.ends_with (".b33.i2p")) return false;
		auto core = std::string_view (normalized).substr (0, normalized.size () - 4);
		if (core.empty ()) return false;
		size_t labelStart = 0;
		while (true)
		{
			auto labelEnd = core.find ('.', labelStart);
			const bool finalLabel = labelEnd == std::string_view::npos;
			if (finalLabel) labelEnd = core.size ();
			auto label = core.substr (labelStart, labelEnd - labelStart);
			if (label.empty () || label.front () == '-' || label.back () == '-') return false;
			if (!idn::IsValidLabel (label)) return false;
			// A final label of exactly the base32-hash length is the
			// "&lt;hash&gt;.i2p" lookalike of "&lt;hash&gt;.b32.i2p": a name
			// like that would never resolve as a destination and can only
			// mislead.
			if (finalLabel)
			{
				if (label.size () == B32_HASH_LABEL_LENGTH) return false;
				break;
			}
			labelStart = labelEnd + 1;
		}
		// Local service names are reserved so a subscription cannot
		// shadow the router's own local conventions.
		for (std::string_view reserved : { "proxy", "router", "console" })
		{
			if (core == reserved) return false;
			std::string suffix (".");
			suffix.append (reserved);
			if (core.ends_with (std::string_view (suffix))) return false;
		}
		return true;
	}

	bool IsValidSubscriptionURL (std::string_view url, std::string & error)
	{
		error.clear ();
		if (url.empty () || url.size () > MAX_SUBSCRIPTION_URL_LENGTH)
		{
			error = "subscription url length is out of range";
			return false;
		}
		// A source URL is one line of subscriptions.txt: whitespace or
		// control bytes would split it or inject a second source.
		for (char ch : url)
		{
			const auto byte = static_cast<unsigned char> (ch);
			if (byte <= 0x20 || byte >= 0x7f)
			{
				error = "subscription url contains whitespace or control characters";
				return false;
			}
		}
		auto schemeEnd = url.find ("://");
		if (schemeEnd == std::string_view::npos || schemeEnd == 0)
		{
			error = "subscription url must be absolute";
			return false;
		}
		auto scheme = url.substr (0, schemeEnd);
		if (!SchemeIs (scheme, "http") && !SchemeIs (scheme, "https"))
		{
			error = "subscription scheme must be http or https";
			return false;
		}
		const auto authorityStart = schemeEnd + 3;
		auto authorityEnd = url.find_first_of ("/?#", authorityStart);
		if (authorityEnd == std::string_view::npos) authorityEnd = url.size ();
		auto authority = url.substr (authorityStart, authorityEnd - authorityStart);
		if (authority.empty ())
		{
			error = "subscription url has no host";
			return false;
		}
		// User information would be sent to a peer-chosen destination and
		// echoed by diagnostics; refuse it instead of persisting a
		// credential.
		if (authority.find ('@') != std::string_view::npos)
		{
			error = "subscription url must not contain user information";
			return false;
		}
		if (url.find ('#') != std::string_view::npos)
		{
			error = "subscription url must not contain a fragment";
			return false;
		}
		auto host = authority;
		auto colon = authority.rfind (':');
		if (colon != std::string_view::npos)
		{
			host = authority.substr (0, colon);
			auto port = authority.substr (colon + 1);
			unsigned value = 0;
			bool valid = !port.empty () && port.size () <= 5;
			for (char ch : port)
			{
				if (ch < '0' || ch > '9')
				{
					valid = false;
					break;
				}
				value = value * 10 + static_cast<unsigned> (ch - '0');
			}
			if (!valid || value == 0 || value > 65535)
			{
				error = "subscription url has an invalid port";
				return false;
			}
		}
		if (host.empty () || host.find ('[') != std::string_view::npos || host.find (']') != std::string_view::npos
			|| host.back () == '.')
		{
			error = "subscription url has an invalid host";
			return false;
		}
		// The fetch authority is the I2P stream client: a clearnet host would
		// fail later or turn into a cleartext request, so it is refused here.
		if (!IsI2PHost (host))
		{
			error = "subscription host must be an .i2p destination";
			return false;
		}
		return true;
	}

	namespace
	{
		std::string NormalizeSubscriptionPath (std::string_view path)
		{
			// Resolve dot segments while preserving a trailing slash. The
			// parser always supplies a leading slash or an empty path.
			const bool trailing = path.empty () || path.back () == '/';
			std::vector<std::string_view> segments;
			size_t pos = 0;
			bool lastWasDot = false;
			while (pos < path.size ())
			{
				while (pos < path.size () && path[pos] == '/') ++pos;
				if (pos >= path.size ()) break;
				size_t end = pos;
				while (end < path.size () && path[end] != '/') ++end;
				const auto segment = path.substr (pos, end - pos);
				if (segment == ".")
					lastWasDot = true;
				else if (segment == "..")
				{
					if (!segments.empty ()) segments.pop_back ();
					lastWasDot = true;
				}
				else
				{
					segments.push_back (segment);
					lastWasDot = false;
				}
				pos = end;
			}
			if (segments.empty ()) return "/";
			std::string result;
			for (const auto & segment : segments)
			{
				result.push_back ('/');
				result.append (segment);
			}
			if (trailing || lastWasDot) result.push_back ('/');
			return result;
		}

		bool IsAllowedSubscriptionAnchorExtension (const std::filesystem::path & path)
		{
			auto ext = path.extension ().string ();
			for (char & ch : ext)
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
			return ext == ".crt" || ext == ".pem" || ext == ".cer" || ext == ".der";
		}

		bool ParseSubscriptionTrustAnchor (const std::filesystem::path & path, std::string_view bytes,
			X509_STORE * store, std::vector<std::array<unsigned char, 32>> & seen)
		{
			auto lower = path.extension ().string ();
			for (char & ch : lower)
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
			std::unique_ptr<X509, decltype (&X509_free)> cert (nullptr, X509_free);
			if (lower == ".der")
			{
				const auto * data = reinterpret_cast<const unsigned char *> (bytes.data ());
				const unsigned char * cursor = data;
				cert.reset (d2i_X509 (nullptr, &cursor, static_cast<long> (bytes.size ())));
				if (!cert || cursor != data + bytes.size ()) return false;
			}
			else
			{
				using BioPtr = std::unique_ptr<BIO, decltype (&BIO_free)>;
				BioPtr bio (BIO_new_mem_buf (bytes.data (), static_cast<int> (bytes.size ())), BIO_free);
				if (!bio) return false;
				cert.reset (PEM_read_bio_X509 (bio.get (), nullptr, nullptr, nullptr));
				if (!cert) return false;
				char trailing[64];
				while (BIO_ctrl_pending (bio.get ()) > 0)
				{
					const int count = BIO_read (bio.get (), trailing, static_cast<int> (sizeof (trailing)));
					if (count <= 0) return false;
					for (int i = 0; i < count; ++i)
						if (!std::isspace (static_cast<unsigned char> (trailing[i]))) return false;
				}
			}
			if (!i2p::crypto::X509TimeWindow (X509_get0_notBefore (cert.get ()), X509_get0_notAfter (cert.get ())))
				return false;
			const int derLength = i2d_X509 (cert.get (), nullptr);
			if (derLength <= 0) return false;
			std::vector<unsigned char> der (static_cast<size_t> (derLength));
			unsigned char * cursor = der.data ();
			if (i2d_X509 (cert.get (), &cursor) != derLength || cursor != der.data () + der.size ()) return false;
			std::array<unsigned char, 32> digest { };
			if (!SHA256 (der.data (), der.size (), digest.data ())) return false;
			if (std::find (seen.begin (), seen.end (), digest) != seen.end ()) return true;
			if (!store || X509_STORE_add_cert (store, cert.get ()) != 1) return false;
			seen.push_back (digest);
			return true;
		}

		bool LoadSubscriptionTrustAnchors (SSL_CTX * ctx, std::string & error)
		{
			const auto & certsDir = i2p::fs::GetCertsDir ();
			if (certsDir.empty ()) return true;
			const auto sslDir = std::filesystem::path (certsDir) / "ssl";
			std::error_code ec;
			const auto dirStatus = std::filesystem::symlink_status (sslDir, ec);
			if (ec)
			{
				if (ec == std::errc::no_such_file_or_directory) return true;
				error = "subscription TLS trust directory is unavailable";
				return false;
			}
			if (dirStatus.type () == std::filesystem::file_type::not_found) return true;
			if (!std::filesystem::is_directory (dirStatus))
			{
				error = "subscription TLS trust directory is unsafe";
				return false;
			}
			X509_STORE * store = SSL_CTX_get_cert_store (ctx);
			if (!store)
			{
				error = "subscription TLS trust store is unavailable";
				return false;
			}
			std::filesystem::directory_iterator it (sslDir, ec), end;
			if (ec)
			{
				error = "subscription TLS trust directory is unavailable";
				return false;
			}
			size_t entries = 0, files = 0, total = 0;
			std::vector<std::array<unsigned char, 32>> seen;
			for (; it != end; it.increment (ec))
			{
				if (ec)
				{
					error = "subscription TLS trust directory is unavailable";
					return false;
				}
				if (++entries > MAX_SUBSCRIPTION_TLS_TRUST_ENTRIES)
				{
					error = "subscription TLS trust directory is too large";
					return false;
				}
				const auto & path = it->path ();
				const auto filename = path.filename ().string ();
				if (filename.empty () || filename.front () == '.') continue;
				std::error_code statusError;
				const auto status = std::filesystem::symlink_status (path, statusError);
				if (statusError || std::filesystem::is_symlink (status) || !std::filesystem::is_regular_file (status))
				{
					error = "subscription TLS trust directory contains an unsafe entry";
					return false;
				}
				if (!IsAllowedSubscriptionAnchorExtension (path)) continue;
				if (++files > MAX_SUBSCRIPTION_TLS_TRUST_FILES)
				{
					error = "subscription TLS trust directory has too many files";
					return false;
				}
				std::string bytes;
				if (!ReadRegularSnapshot (path.string (), MAX_SUBSCRIPTION_TLS_TRUST_FILE_BYTES, bytes)
					|| bytes.empty ())
				{
					error = "subscription TLS trust anchor is unreadable";
					return false;
				}
				if (total > MAX_SUBSCRIPTION_TLS_TRUST_TOTAL_BYTES - bytes.size ())
				{
					error = "subscription TLS trust anchors are too large";
					return false;
				}
				total += bytes.size ();
				ERR_clear_error ();
				if (!ParseSubscriptionTrustAnchor (path, bytes, store, seen))
				{
					ERR_clear_error ();
					error = "subscription TLS trust anchor is invalid";
					return false;
				}
			}
			if (ec)
			{
				error = "subscription TLS trust directory is unavailable";
				return false;
			}
			error.clear ();
			return true;
		}
	} // namespace

	uint16_t SubscriptionURL::DefaultPort () const noexcept
	{
		return https ? SUBSCRIPTION_HTTPS_PORT : SUBSCRIPTION_HTTP_PORT;
	}

	uint16_t SubscriptionURL::EffectivePort () const noexcept
	{
		return port ? port : DefaultPort ();
	}

	std::string SubscriptionURL::ToString () const
	{
		std::string out (https ? "https" : "http");
		out.append ("://").append (authority);
		out.append (path.empty () ? "/" : path);
		if (hasQuery)
		{
			out.push_back ('?');
			out.append (query);
		}
		return out;
	}

	std::string SubscriptionURL::RequestTarget () const
	{
		std::string out (path.empty () ? "/" : path);
		if (hasQuery)
		{
			out.push_back ('?');
			out.append (query);
		}
		return out;
	}

	std::string SubscriptionURL::HostHeader () const
	{
		if (port && port != DefaultPort ())
		{
			std::string out (host);
			out.push_back (':');
			out.append (std::to_string (port));
			return out;
		}
		return host;
	}

	bool ParseSubscriptionURL (std::string_view url, SubscriptionURL & result, std::string & error)
	{
		error.clear ();
		if (!IsValidSubscriptionURL (url, error)) return false;
		const auto schemeEnd = url.find ("://");
		if (schemeEnd == std::string_view::npos)
		{
			error = "subscription url must be absolute";
			return false;
		}
		SubscriptionURL parsed;
		parsed.https = SchemeIs (url.substr (0, schemeEnd), "https");
		const auto authorityStart = schemeEnd + 3;
		auto authorityEnd = url.find_first_of ("/?#", authorityStart);
		if (authorityEnd == std::string_view::npos) authorityEnd = url.size ();
		parsed.authority.assign (url.substr (authorityStart, authorityEnd - authorityStart));
		const auto colon = parsed.authority.rfind (':');
		if (colon != std::string::npos)
		{
			parsed.host = parsed.authority.substr (0, colon);
			unsigned value = 0;
			for (size_t i = colon + 1; i < parsed.authority.size (); ++i)
				value = value * 10 + static_cast<unsigned> (parsed.authority[i] - '0');
			parsed.port = static_cast<uint16_t> (value);
		}
		else
			parsed.host = parsed.authority;
		if (authorityEnd >= url.size () || url[authorityEnd] == '?' || url[authorityEnd] == '#')
			parsed.path = "/";
		else
		{
			const auto queryStart = url.find ('?', authorityEnd);
			if (queryStart == std::string_view::npos)
				parsed.path.assign (url.substr (authorityEnd));
			else
				parsed.path.assign (url.substr (authorityEnd, queryStart - authorityEnd));
		}
		if (parsed.path.empty ()) parsed.path = "/";
		const auto queryStart = url.find ('?', authorityEnd <= url.size () ? authorityEnd : url.size ());
		if (queryStart != std::string_view::npos)
		{
			parsed.hasQuery = true;
			parsed.query.assign (url.substr (queryStart + 1));
		}
		result = std::move (parsed);
		error.clear ();
		return true;
	}

	bool ResolveSubscriptionRedirect (std::string_view currentUrl, std::string_view location, size_t redirectsFollowed,
		std::string & nextUrl, std::string & error)
	{
		nextUrl.clear ();
		error.clear ();
		if (redirectsFollowed >= MAX_SUBSCRIPTION_REDIRECTS)
		{
			error = "subscription redirect limit reached";
			return false;
		}
		if (location.empty ())
		{
			error = "subscription redirect has no location";
			return false;
		}
		if (location.size () > MAX_SUBSCRIPTION_URL_LENGTH)
		{
			error = "subscription redirect is too long";
			return false;
		}
		for (char ch : location)
		{
			const auto byte = static_cast<unsigned char> (ch);
			if (byte <= 0x20 || byte >= 0x7f)
			{
				error = "subscription redirect contains whitespace or control characters";
				return false;
			}
		}
		if (location.find ('#') != std::string_view::npos)
		{
			error = "subscription redirect must not contain a fragment";
			return false;
		}
		SubscriptionURL current;
		std::string parseError;
		if (!ParseSubscriptionURL (currentUrl, current, parseError))
		{
			error = "invalid current subscription url";
			return false;
		}
		const std::string_view scheme = current.https ? "https" : "http";
		std::string target;
		bool absolute = false;
		size_t cursor = 0;
		if (!location.empty ()
			&& ((location[0] >= 'a' && location[0] <= 'z') || (location[0] >= 'A' && location[0] <= 'Z')))
		{
			cursor = 1;
			while (cursor < location.size ())
			{
				const char ch = location[cursor];
				if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '+'
					|| ch == '-' || ch == '.')
					++cursor;
				else
					break;
			}
			if (cursor < location.size () && location[cursor] == ':')
			{
				if (cursor + 2 < location.size () && location[cursor + 1] == '/' && location[cursor + 2] == '/')
				{
					const auto targetScheme = location.substr (0, cursor);
					if (!SchemeIs (targetScheme, "http") && !SchemeIs (targetScheme, "https"))
					{
						error = "subscription redirect scheme must be http or https";
						return false;
					}
					target.assign (location);
					absolute = true;
				}
				else
				{
					error = "subscription redirect scheme must be http or https";
					return false;
				}
			}
		}
		if (!absolute)
		{
			if (location.starts_with ("//"))
			{
				target.assign (scheme);
				target.push_back (':');
				target.append (location);
			}
			else if (location.starts_with ("/"))
			{
				target.assign (scheme);
				target.append ("://").append (current.authority).append (location);
			}
			else if (location.starts_with ("?"))
			{
				target.assign (scheme);
				target.append ("://").append (current.authority).append (current.path.empty () ? "/" : current.path);
				target.append (location);
			}
			else
			{
				std::string base = current.path.empty () ? "/" : current.path;
				const auto slash = base.rfind ('/');
				if (slash == std::string::npos)
					base = "/";
				else
					base.resize (slash + 1);
				if (base.empty () || base.front () != '/') base.insert (base.begin (), '/');
				target.assign (scheme);
				target.append ("://").append (current.authority).append (base).append (location);
			}
		}
		SubscriptionURL next;
		if (!ParseSubscriptionURL (target, next, parseError))
		{
			error = parseError.empty () ? "invalid subscription redirect target" : parseError;
			return false;
		}
		next.path = NormalizeSubscriptionPath (next.path);
		if (current.https && !next.https)
		{
			error = "subscription redirect must not downgrade https to http";
			return false;
		}
		std::string normalized = next.ToString ();
		if (!IsValidSubscriptionURL (normalized, parseError))
		{
			error = parseError.empty () ? "invalid subscription redirect target" : parseError;
			return false;
		}
		nextUrl = std::move (normalized);
		error.clear ();
		return true;
	}

	SubscriptionResponseAction ClassifySubscriptionResponse (unsigned status) noexcept
	{
		switch (status)
		{
		case 200: return SubscriptionResponseAction::Success;
		case 304: return SubscriptionResponseAction::NotModified;
		case 301:
		case 302:
		case 303:
		case 307:
		case 308: return SubscriptionResponseAction::Redirect;
		default: return SubscriptionResponseAction::Failure;
		}
	}

	bool CreateSubscriptionTLSContext (std::shared_ptr<boost::asio::ssl::context> & outputContext, std::string & error)
	{
		outputContext.reset ();
		error.clear ();
		try
		{
			auto ctx = std::make_shared<boost::asio::ssl::context> (boost::asio::ssl::context::tls_client);
			boost::system::error_code ec;
			ctx->set_options (boost::asio::ssl::context::default_workarounds | boost::asio::ssl::context::no_sslv2
					| boost::asio::ssl::context::no_sslv3 | boost::asio::ssl::context::no_tlsv1
					| boost::asio::ssl::context::no_tlsv1_1,
				ec);
			if (ec)
			{
				error = "subscription TLS options are unavailable";
				return false;
			}
			if (SSL_CTX_set_min_proto_version (ctx->native_handle (), TLS1_2_VERSION) != 1)
			{
				error = "subscription TLS 1.2 floor is unavailable";
				return false;
			}
			ctx->set_default_verify_paths (ec);
			if (ec)
			{
				error = "subscription TLS system trust store is unavailable";
				return false;
			}
			ctx->set_verify_mode (boost::asio::ssl::verify_peer, ec);
			if (ec || (SSL_CTX_get_verify_mode (ctx->native_handle ()) & SSL_VERIFY_PEER) == 0)
			{
				error = "subscription TLS peer verification is unavailable";
				return false;
			}
			if (!LoadSubscriptionTrustAnchors (ctx->native_handle (), error))
			{
				ERR_clear_error ();
				return false;
			}
			outputContext = std::move (ctx);
			error.clear ();
			return true;
		}
		catch (const std::exception &)
		{
			ERR_clear_error ();
			outputContext.reset ();
			error = "subscription TLS context setup failed";
			return false;
		}
	}

	bool ConfigureSubscriptionTLSHost (SSL * ssl, std::string_view host)
	{
		if (!ssl || host.empty () || host.size () > 253 || host.find ('\0') != std::string_view::npos
			|| !IsI2PHost (host))
			return false;
		for (char ch : host)
		{
			const char folded = (ch >= 'A' && ch <= 'Z') ? static_cast<char> (ch - 'A' + 'a') : ch;
			if (!((folded >= 'a' && folded <= 'z') || (folded >= '0' && folded <= '9') || folded == '-'
					|| folded == '.'))
				return false;
		}
		if ((SSL_get_verify_mode (ssl) & SSL_VERIFY_PEER) == 0) return false;
		const std::string name (host);
		if (SSL_set_tlsext_host_name (ssl, name.c_str ()) != 1) return false;
#if I2PD_HAVE_SSL_SET1_DNSNAME
		if (SSL_set1_dnsname (ssl, name.c_str ()) != 1) return false;
#elif I2PD_HAVE_SSL_SET1_HOST
		if (SSL_set1_host (ssl, name.c_str ()) != 1) return false;
#else
#error "No TLS hostname verification API is available"
#endif
		return true;
	}

	bool AddressBook::IsValidDeletedPattern (std::string_view pattern)
	{
		if (pattern.size () < 5 || pattern.size () > 255 || !pattern.ends_with (".i2p")) return false;
		if (pattern.front () == '.' || pattern.front () == '-') return false;
		if (pattern.find ("..") != std::string_view::npos || pattern.find (".-") != std::string_view::npos
			|| pattern.find ("-.") != std::string_view::npos)
			return false;
		for (char ch : pattern)
		{
			if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '*' || ch == '_'
				|| ch == '~' || (ch >= 'A' && ch <= 'Z'))
				continue;
			return false;
		}
		return true;
	}

	bool AddressBook::MatchesDeletedPattern (std::string_view pattern, std::string_view name)
	{
		// Anchored glob with a single backtrack point per '*'. The pattern is
		// already bounded at 255 bytes and name at the address-book limit.
		size_t p = 0, n = 0, star = std::string_view::npos, resume = 0;
		while (n < name.size ())
		{
			if (p < pattern.size () && pattern[p] == name[n])
			{
				++p;
				++n;
			}
			else if (p < pattern.size () && pattern[p] == '*')
			{
				star = p++;
				resume = n;
			}
			else if (star != std::string_view::npos)
			{
				p = star + 1;
				n = ++resume;
			}
			else
				return false;
		}
		while (p < pattern.size () && pattern[p] == '*') ++p;
		return p == pattern.size ();
	}

	bool AddressBook::IsDeletedHostLocked (std::string_view name) const
	{
		for (const auto & pattern : m_DeletedHosts)
			if (MatchesDeletedPattern (pattern, name)) return true;
		return false;
	}

	bool AddressBook::SaveDeletedHostsLocked ()
	{
		return m_Storage && m_Storage->SaveDeletedHosts (m_DeletedHosts);
	}

	namespace
	{
		AddressBookStorage::AddressProperties CollectAddressProperties (const AddressBookStorage::Addresses & addresses)
		{
			AddressBookStorage::AddressProperties properties;
			for (const auto & [name, address] : addresses)
			{
				if (!address || !address->IsIdentHash () || address->properties.empty ()) continue;
				if (name.empty () || name.size () > 67 || !IsValidHostName (name) || NormalizeHostName (name) != name)
					continue;
				if (!ValidStoredProperties (address->properties)) continue;
				properties.emplace (std::make_pair (name, address->identHash), address->properties);
			}
			return properties;
		}
	}

	bool AddressBook::CommitPublicLocked (AddressBookStorage::Addresses & next, Origins origins,
		std::vector<std::string> deleted)
	{
		// Each file has an atomic replacement, but there is no cross-file
		// transaction. Narrow feed authority first. A local replacement must
		// never become retractable by the former supplier after a restart.
		auto retained = m_AddressSources;
		std::erase_if (retained, [&origins] (const auto & item)
		{
			auto it = origins.find (item.first);
			return it == origins.end () || it->second != item.second;
		});
		if (origins.size () > retained.size ())
		{
			// Reserve prior grants first. Additional names still resolve when
			// the sidecar fills, but cannot be retracted by a feed.
			size_t bytes = SOURCE_HEADER.size (), count = retained.size ();
			for (const auto & [name, origin] : retained) bytes += name.size () + origin.size () + 2;
			const auto omitted = std::erase_if (origins, [&] (const auto & item)
			{
				if (retained.contains (item.first)) return false;
				const auto width = item.first.size () + item.second.size () + 2;
				if (count >= MAX_ADDRESS_SOURCE_ENTRIES || bytes + width > MAX_ADDRESS_SOURCE_FILE) return true;
				++count;
				bytes += width;
				return false;
			});
			if (omitted) LogPrint (eLogWarning, "Addressbook: Entry origin limit reached");
		}
		if (m_Storage)
		{
			if (m_Storage->PublicWriteUnconfirmed ()) return false;
			const bool revoked = retained != m_AddressSources;
			const bool changed = deleted != m_DeletedHosts;
			if (revoked && !m_Storage->SaveAddressSources (retained))
			{
				if (m_Storage->PublicWriteUnconfirmed ())
				{
					m_AddressSources.swap (retained);
					m_SearchRevision = 0;
				}
				return false;
			}
			const bool staged = !changed || m_Storage->SaveDeletedHosts (deleted);
			if (!staged || m_Storage->Save (next) < 0)
			{
				// A lost acknowledgment can follow the index replacement.
				// Never restore old grants over a possibly new binding.
				if (revoked && (m_Storage->PublicWriteUnconfirmed ()
					|| !m_Storage->SaveAddressSources (m_AddressSources)))
				{
					m_AddressSources.swap (retained);
					m_SearchRevision = 0;
					LogPrint (eLogWarning, "Addressbook: Entry origins remain restricted after a failed update");
				}
				if (changed && staged && (m_Storage->PublicWriteUnconfirmed ()
					|| !m_Storage->SaveDeletedHosts (m_DeletedHosts)))
				{
					if (deleted.size () > m_DeletedHosts.size ()) m_DeletedHosts.swap (deleted);
					m_SearchRevision = 0;
					LogPrint (eLogWarning, "Addressbook: Could not restore the blocked host list");
				}
				return false;
			}
			// A new origin is optional. Only grant it after publication and
			// only if it can be recorded. A retry cannot claim a local name.
			if (origins != retained && !m_Storage->SaveAddressSources (origins))
			{
				origins.swap (retained);
				LogPrint (eLogWarning, "Addressbook: Could not confirm new subscription origins");
			}
			// Verified ordinary-entry properties are passive metadata:
			// publication already succeeded, so a persistence failure only
			// falls back to the in-memory model rather than rejecting a
			// binding or origin update.
			if (!m_Storage->PublicWriteUnconfirmed ()
				&& !m_Storage->SaveAddressProperties (CollectAddressProperties (next)))
				LogPrint (eLogWarning, "Addressbook: Could not persist entry properties");
		}
		m_Addresses.swap (next);
		m_AddressSources.swap (origins);
		m_DeletedHosts.swap (deleted);
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		m_IsLoaded = true;
		return true;
	}

	void AddressBook::RetireIdentityLocked (const i2p::data::IdentHash & hash)
	{
		if (m_Storage && !m_Storage->PublicWriteUnconfirmed () && std::ranges::none_of (m_Addresses,
			[&hash] (const auto & entry) { return entry.second && entry.second->References (hash); }))
			m_Storage->RemoveAddress (hash);
	}

	bool AddressBook::LoadDeletedHosts ()
	{
		std::vector<std::string> loaded;
		if (!m_Storage->LoadDeletedHosts (loaded)) return false;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		std::vector<std::string> patterns;
		for (const auto & raw : loaded)
		{
			auto pattern = NormalizeHostName (raw);
			if (!IsValidDeletedPattern (pattern)) return false;
			if (std::find (patterns.begin (), patterns.end (), pattern) != patterns.end ()) continue;
			if (patterns.size () >= 256) return false;
			patterns.push_back (std::move (pattern));
		}
		m_DeletedHosts.swap (patterns);
		if (!m_DeletedHosts.empty ())
			LogPrint (eLogInfo, "Addressbook: ", m_DeletedHosts.size (), " deleted-host patterns loaded");
		return true;
	}

	bool AddressBook::LoadAddressSources ()
	{
		Origins loaded;
		if (!m_Storage->LoadAddressSources (loaded)) return false;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		// A missing index has no feed-owned names. Remove unmatched
		// grants before importing hosts.txt or accepting any new names.
		const auto stale = std::erase_if (loaded, [this] (const auto & entry)
		{
			const auto binding = m_Addresses.find (entry.first);
			return binding == m_Addresses.end () || !binding->second || !binding->second->IsIdentHash ()
				|| !binding->second->alternatives.empty ();
		});
		if (stale && !m_Storage->SaveAddressSources (loaded)) return false;
		m_SearchRevision = 0;
		m_AddressSources.swap (loaded);
		if (!m_AddressSources.empty ())
			LogPrint (eLogInfo, "Addressbook: ", m_AddressSources.size (), " subscription origins loaded");
		if (stale) LogPrint (eLogInfo, "Addressbook: ", stale, " stale subscription origins retired");
		return true;
	}

	bool AddressBook::LoadAddressProperties ()
	{
		AddressBookStorage::AddressProperties loaded;
		if (!m_Storage->LoadAddressProperties (loaded))
		{
			LogPrint (eLogWarning, "Addressbook: Stored entry properties unavailable; ignoring them");
			return false;
		}
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		AddressBookStorage::AddressProperties applied;
		bool rewrite = m_Storage->AddressPropertiesRequireRewrite ();
		for (const auto & [key, properties] : loaded)
		{
			if (!ValidStoredProperties (properties) || !IsValidHostName (key.first)
				|| NormalizeHostName (key.first) != key.first)
			{
				rewrite = true;
				continue;
			}
			auto it = m_Addresses.find (key.first);
			if (it == m_Addresses.end () || !it->second || !it->second->IsIdentHash ()
				|| it->second->identHash != key.second)
			{
				rewrite = true;
				continue;
			}
			applied.emplace (key, properties);
			auto updated = std::make_shared<Address> (*it->second);
			updated->properties = properties;
			it->second = std::move (updated);
		}
		m_SearchRevision = 0;
		if (rewrite && !m_Storage->SaveAddressProperties (applied))
			LogPrint (eLogWarning, "Addressbook: Could not prune stale stored entry properties");
		return true;
	}

	void AddressBook::LoadMergeConflicts ()
	{
		if (!m_Storage) return;
		std::vector<AddressBookStorage::ConflictRecord> loaded;
		const bool loadedOk = m_Storage->LoadMergeConflicts (loaded);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		m_MergeConflicts.clear ();
		if (!loadedOk)
		{
			loaded.clear ();
			return;
		}
		std::map<std::pair<std::string, i2p::data::IdentHash>, MergeConflictRecord> candidate;
		std::map<std::string, size_t, std::less<>> perName;
		bool valid = loaded.size () <= MAX_MERGE_CONFLICTS;
		for (const auto & row : loaded)
		{
			if (!valid) break;
			const auto source = SanitizeMergeSource (row.source);
			if (row.name.size () > 67 || !IsValidHostName (row.name) || NormalizeHostName (row.name) != row.name
				|| source != row.source)
			{
				valid = false;
				break;
			}
			auto identity = HostLine::Decode (row.destination);
			if (!identity)
			{
				valid = false;
				break;
			}
			if (++perName[row.name] > MAX_MERGE_CONFLICTS_PER_NAME)
			{
				valid = false;
				break;
			}
			const auto hash = identity->GetIdentHash ();
			const std::pair<std::string, i2p::data::IdentHash> key { row.name, hash };
			if (!candidate.emplace (key, MergeConflictRecord { row.destination, hash, source }).second)
			{
				valid = false;
				break;
			}
		}
		if (!valid)
		{
			LogPrint (eLogWarning, "Addressbook: Rejected invalid merge-conflict records");
			return;
		}
		m_MergeConflicts.swap (candidate);
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		if (PruneMergeConflictsLocked () && !SaveMergeConflictsLocked ())
			LogPrint (eLogWarning, "Addressbook: Could not persist pruned merge conflicts");
		if (!m_MergeConflicts.empty ())
			LogPrint (eLogInfo, "Addressbook: ", m_MergeConflicts.size (), " merge conflicts loaded");
	}

	bool AddressBook::AddMergeConflictLocked (const std::string & name,
		const std::shared_ptr<const i2p::data::IdentityEx> & identity, std::string_view source, bool & capacityWarned)
	{
		if (!identity) return false;
		const auto hash = identity->GetIdentHash ();
		const std::pair<std::string, i2p::data::IdentHash> key { name, hash };
		if (m_MergeConflicts.contains (key)) return false;
		size_t perName = 0;
		for (const auto & item : m_MergeConflicts)
			if (item.first.first == name) ++perName;
		if (m_MergeConflicts.size () >= MAX_MERGE_CONFLICTS || perName >= MAX_MERGE_CONFLICTS_PER_NAME)
		{
			if (!capacityWarned)
			{
				LogPrint (eLogWarning, "Addressbook: Merge conflict record limit reached; keeping earlier offers");
				capacityWarned = true;
			}
			return false;
		}
		const auto destination = identity->ToBase64 ();
		if (!IsValidDestinationLength (destination)) return false;
		auto sanitized = SanitizeMergeSource (source);
		auto record = MergeConflictRecord { destination, hash, std::move (sanitized) };
		if (!m_MergeConflicts.emplace (key, std::move (record)).second) return false;
		m_SearchRevision = 0;
		return true;
	}

	bool AddressBook::PruneMergeConflictsLocked ()
	{
		if (m_MergeConflicts.empty ()) return false;
		const auto before = m_MergeConflicts.size ();
		for (auto it = m_MergeConflicts.begin (); it != m_MergeConflicts.end ();)
		{
			const auto & name = it->first.first;
			const auto & offered = it->first.second;
			auto binding = m_Addresses.find (name);
			const bool stale = IsDeletedHostLocked (name) || binding == m_Addresses.end () || !binding->second
				|| binding->second->References (offered);
			if (stale)
				it = m_MergeConflicts.erase (it);
			else
				++it;
		}
		if (m_MergeConflicts.size () == before) return false;
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		return true;
	}

	bool AddressBook::SaveMergeConflictsLocked ()
	{
		if (!m_Storage) return false;
		std::vector<AddressBookStorage::ConflictRecord> rows;
		rows.reserve (m_MergeConflicts.size ());
		for (const auto & [key, record] : m_MergeConflicts)
			rows.push_back (AddressBookStorage::ConflictRecord { key.first, record.destination, record.source });
		return m_Storage->SaveMergeConflicts (rows);
	}

	void AddressBook::PruneAndPersistMergeConflictsLocked ()
	{
		if (!PruneMergeConflictsLocked ()) return;
		if (m_Storage && !SaveMergeConflictsLocked ())
			LogPrint (eLogWarning, "Addressbook: Could not persist pruned merge conflicts");
	}

	void detail::AddressLookupRequests::Prune (uint64_t now)
	{
		std::erase_if (m_Requests,
			[now] (const auto & entry)
			{
				auto created = entry.second.Created;
				if (now >= created && now - created < TIMEOUT_SECONDS) return false;
				entry.second.Revoke ();
				return true;
			});
	}

	bool detail::AddressLookupRequests::Insert (
		uint32_t nonce, std::string_view name, const i2p::data::IdentHash & resolver, uint64_t now,
		std::weak_ptr<const std::atomic<bool>> * grant)
	{
		if (name.empty () || name.size () > 255) return false;
		auto key = NormalizeHostName (name);
		std::lock_guard<std::mutex> l (m_Mutex);
		Prune (now);
		if (m_Requests.size () >= MAX_PENDING) return false;
		for (const auto & [unused, request] : m_Requests)
			if (request.Name == key && request.Resolver == resolver) return false;
		auto [it, inserted] = m_Requests.try_emplace (
			nonce, Request { std::move (key), resolver, now, std::make_shared<std::atomic<bool>> (false) });
		if (inserted && grant) *grant = it->second.lifetime;
		return inserted;
	}

	void detail::AddressLookupRequests::Cancel (uint32_t nonce, const std::weak_ptr<const std::atomic<bool>> & grant)
	{
		std::lock_guard lock (m_Mutex);
		auto it = m_Requests.find (nonce);
		if (it == m_Requests.end ()) return;
		const auto & current = it->second.lifetime;
		if (grant.owner_before (current) || current.owner_before (grant)) return;
		it->second.Revoke ();
		m_Requests.erase (it);
	}

	std::optional<std::string> detail::AddressLookupRequests::Take (
		uint32_t nonce, const i2p::data::IdentHash & resolver, uint64_t now)
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		Prune (now);
		auto it = m_Requests.find (nonce);
		// An unrelated authenticated sender must not consume the real
		// request.
		if (it == m_Requests.end () || it->second.Resolver != resolver) return std::nullopt;
		it->second.Revoke ();
		auto name = std::move (it->second.Name);
		m_Requests.erase (it);
		return name;
	}

	void detail::AddressLookupRequests::Clear ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		for (const auto & [nonce, request] : m_Requests) request.Revoke ();
		m_Requests.clear ();
	}

	void detail::NegativeAddressCache::Prune (uint64_t now) const
	{
		std::erase_if (m_Entries,
			[now] (const auto & entry)
			{
				const auto expires = entry.second;
				// An entry that lies further in the future than one lifetime can
				// only come from a monotonic-clock reset: drop it as well.
				return now >= expires || expires > now + TIMEOUT_SECONDS;
			});
	}

	bool detail::NegativeAddressCache::IsCacheable (std::string_view normalized)
	{
		if (normalized.empty () || normalized.size () > 255) return false;
		return !IsBlindedHostName (normalized);
	}

	bool detail::NegativeAddressCache::IsCached (std::string_view name, uint64_t now) const
	{
		auto key = NormalizeHostName (name);
		if (!IsCacheable (key)) return false;
		std::lock_guard<std::mutex> l (m_Mutex);
		Prune (now);
		auto it = m_Entries.find (key);
		return it != m_Entries.end () && now < it->second;
	}

	void detail::NegativeAddressCache::Insert (std::string_view name, uint64_t now)
	{
		auto key = NormalizeHostName (name);
		// A b33 label is decoded locally, so caching its "miss" would
		// suppress a later valid decode for a whole lifetime.
		if (!IsCacheable (key)) return;
		std::lock_guard<std::mutex> l (m_Mutex);
		Prune (now);
		if (m_Entries.find (key) == m_Entries.end () && m_Entries.size () >= MAX_ENTRIES)
		{
			// Evict the entry that expires first: the table stays bounded and a
			// burst of misses cannot pin the cache to the oldest names.
			auto oldest = m_Entries.begin ();
			for (auto it = m_Entries.begin (); it != m_Entries.end (); ++it)
				if (it->second < oldest->second) oldest = it;
			if (oldest != m_Entries.end ()) m_Entries.erase (oldest);
		}
		m_Entries[key] = now + TIMEOUT_SECONDS;
	}

	void detail::NegativeAddressCache::Erase (std::string_view name)
	{
		auto key = NormalizeHostName (name);
		std::lock_guard<std::mutex> l (m_Mutex);
		m_Entries.erase (key);
	}

	void detail::NegativeAddressCache::Clear ()
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		m_Entries.clear ();
	}

	size_t detail::NegativeAddressCache::Size (uint64_t now) const
	{
		std::lock_guard<std::mutex> l (m_Mutex);
		Prune (now);
		return m_Entries.size ();
	}

	class AddressBookFilesystemStorage : public AddressBookStorage
	{
	public:
		AddressBookFilesystemStorage ()
			: storage ("addressbook", "b", "", "b32")
		{
			i2p::config::GetOption ("persist.addressbook", m_IsPersist);
			if (m_IsPersist) i2p::config::GetOption ("addressbook.hostsfile", m_HostsFile);
		}
		std::shared_ptr<const i2p::data::IdentityEx> GetAddress (const i2p::data::IdentHash & ident) override;
		void AddAddress (std::shared_ptr<const i2p::data::IdentityEx> address) override;
		bool StoreIdentity (std::shared_ptr<const i2p::data::IdentityEx> identity) override;
		void RemoveAddress (const i2p::data::IdentHash & ident) override;
		void CleanUpCache () override;

		bool Init () override;
		std::optional<Personal> LoadPrivate () override;
		bool SavePrivate (const Personal & entries) override;
		int Load (Addresses & addresses) override;
		int LoadLocal (Addresses & addresses) override;
		int Save (const Addresses & addresses) override { return SaveIndex (addresses); }
		bool PublicWriteUnconfirmed () const override { return m_PublicWriteUnconfirmed; }
		bool SaveImport (const Addresses & addresses) override
		{
			return m_IsPersist && SaveIndex (addresses) >= 0;
		}

		void SaveEtag (const i2p::data::IdentHash & subscription, const std::string & etag,
			const std::string & lastModified) override;
		bool GetEtag (
			const i2p::data::IdentHash & subscription, std::string & etag, std::string & lastModified) override;
		void ResetEtags () override;
		bool LoadSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t & fetchedAt) override;
		bool SaveSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t fetchedAt) override;
		bool LoadDeletedHosts (std::vector<std::string> & patterns) override;
		bool SaveDeletedHosts (const std::vector<std::string> & patterns) override;
		bool LoadAddressSources (std::map<std::string, std::string, std::less<>> & sources) override;
		bool SaveAddressSources (const std::map<std::string, std::string, std::less<>> & sources) override;
		bool LoadAddressProperties (AddressBookStorage::AddressProperties & properties) override;
		bool SaveAddressProperties (const AddressBookStorage::AddressProperties & properties) override;
		bool AddressPropertiesRequireRewrite () const override { return m_AddressPropertiesNeedsRewrite; }
		bool LoadMergeConflicts (std::vector<AddressBookStorage::ConflictRecord> & conflicts) override;
		bool SaveMergeConflicts (const std::vector<AddressBookStorage::ConflictRecord> & conflicts) override;
		std::optional<std::string> ReadNote (const NoteKey & key) const override;
		bool WriteNote (const NoteKey & key, std::string_view text) override;

	private:
		using Notes = std::map<NoteKey, std::string>;
		bool WritePublicState (std::string_view leaf, std::string_view contents);
		bool WriteAddressMetadata (const std::map<std::string, std::string, std::less<>> & sources,
			const AddressBookStorage::AddressProperties & properties);
		bool m_PublicWriteUnconfirmed = false;
		std::map<std::string, std::string, std::less<>> m_AddressOrigins;
		AddressBookStorage::AddressProperties m_AddressProperties;
		bool m_AddressPropertiesLoaded = false;
		bool m_AddressPropertiesNeedsRewrite = false;
		int SaveIndex (const Addresses & addresses);
		bool ExportHosts (const Addresses & addresses);
		static constexpr size_t MaxNotes = 256;
		std::optional<Notes> m_Notes;
		bool m_PendingPrune = false;
		void LoadNotes (const Addresses & addresses, bool hasIndex);
		void PruneNotes (const Addresses & addresses);
		bool SaveNotes (const Notes & notes);
		// -1 means absent, -2 refuses to replace a damaged index.
		int LoadFromFile (const std::string & filename, Addresses & addresses);
		static constexpr std::string_view Header = "#openi2pd-addressbook-v2\n";
		static constexpr size_t MaxIndexSize = 32 * 1024 * 1024;
		std::string m_LastIndex;
		static std::string IndexFooter (std::string_view text)
		{
			std::array<uint8_t, 32> digest { };
			if (!SHA256 (reinterpret_cast<const uint8_t *> (text.data ()), text.size (), digest.data ())) return { };
			return "#end " + i2p::data::ByteStreamToBase64 (digest) + "\n";
		}

	private:
		i2p::fs::HashedStorage storage;
		std::string etagsPath, indexPath, localPath, deletedPath, sourcesPath, mergeConflictsPath;
		bool m_IsPersist = false;
		std::string m_HostsFile; // file to dump hosts.txt, empty if not used
		std::unordered_map<i2p::data::IdentHash, std::pair<std::vector<uint8_t>, uint64_t>>
			m_FullAddressCache; // ident hash -> (full ident buffer, last access timestamp)
		std::mutex m_FullAddressCacheMutex;
	};

	bool AddressBookFilesystemStorage::Init ()
	{
		storage.SetPlace (i2p::fs::GetDataDir ());
		const auto alphabet = i2p::data::GetBase32SubstitutionTable ();
		const bool delegated = DelegatedStorage ();
		using Type = std::filesystem::file_type;
		// The storage worker creates its directories on demand. Missing
		// directories are expected there. A redirected or uninspectable
		// directory must never become the source of a startup snapshot.
		const auto valid = [delegated] (const std::string & path)
		{
			const auto type = i2p::fs::StorageEntryType (path);
			return type == Type::directory || (delegated && type == Type::not_found);
		};
		if (!delegated && !storage.Init (alphabet)) return false;
		if (!valid (storage.GetRoot ())) return false;
		if (delegated)
			for (const auto letter : alphabet)
				if (!valid (i2p::fs::StorageRootPath (storage, "b" + std::string (1, letter)))) return false;
		etagsPath = i2p::fs::StorageRootPath (storage, "etags");
		if (!delegated && i2p::fs::StorageEntryType (etagsPath) == Type::not_found)
		{
			std::error_code error;
			std::filesystem::create_directory (etagsPath, error);
			if (error) return false;
		}
		if (!valid (etagsPath)) return false;
		indexPath = i2p::fs::StorageRootPath (storage, "addresses.csv");
		localPath = i2p::fs::StorageRootPath (storage, "local.csv");
		deletedPath = i2p::fs::StorageRootPath (storage, "deleted.txt");
		sourcesPath = i2p::fs::StorageRootPath (storage, "entry-sources.txt");
		mergeConflictsPath = i2p::fs::StorageRootPath (storage, "merge-conflicts.txt");
		return true;
	}

	std::shared_ptr<const i2p::data::IdentityEx> AddressBookFilesystemStorage::GetAddress (
		const i2p::data::IdentHash & ident)
	{
		auto ts = i2p::util::GetMonotonicSeconds ();
		{
			std::lock_guard<std::mutex> l (m_FullAddressCacheMutex);
			auto it = m_FullAddressCache.find (ident);
			if (it != m_FullAddressCache.end ())
			{
				it->second.second = ts;
				return std::make_shared<i2p::data::IdentityEx> (it->second.first.data (), it->second.first.size ());
			}
		}

		if (!m_IsPersist)
		{
			LogPrint (eLogDebug, "Addressbook: Persistence is disabled");
			return nullptr;
		}
		std::string filename = storage.Path (ident.ToBase32 ());
		if (!IsRegularArtifact (filename))
		{
			LogPrint (eLogDebug, "Addressbook: No stored identity");
			return nullptr;
		}
		std::string bytes;
		if (!ReadRegularSnapshot (filename, 64 * 1024, bytes))
		{
			LogPrint (eLogDebug, "Addressbook: Cannot read identity snapshot");
			return nullptr;
		}
		const auto length = bytes.size ();
		if (length < i2p::data::DEFAULT_IDENTITY_SIZE)
		{
			LogPrint (eLogError, "Addressbook: Truncated identity file");
			return nullptr;
		}
		const auto * data = reinterpret_cast<const uint8_t *> (bytes.data ());
		auto address = std::make_shared<i2p::data::IdentityEx> (data, length);
		// The file name is the base32 of this identity hash, so content that
		// belongs to another identity is refused instead of being handed out
		// as the key material of the requested hash.
		if (address->GetFullLen () != length || address->GetIdentHash () != ident)
		{
			LogPrint (eLogError, "Addressbook: Identity does not match its storage key");
			return nullptr;
		}
		{
			auto cacheBytes = std::vector<uint8_t> (data, data + length);
			std::lock_guard<std::mutex> l (m_FullAddressCacheMutex);
			m_FullAddressCache.try_emplace (ident, std::move (cacheBytes), ts);
		}
		return address;
	}

	void AddressBookFilesystemStorage::AddAddress (std::shared_ptr<const i2p::data::IdentityEx> address)
	{
		if (!StoreIdentity (std::move (address))) LogPrint (eLogError, "Addressbook: Identity storage failed");
	}

	bool AddressBookFilesystemStorage::StoreIdentity (std::shared_ptr<const i2p::data::IdentityEx> address)
	{
		if (!address) return false;
		size_t len = address->GetFullLen ();
		if (!len) return false;
		std::vector<uint8_t> buf (len);
		if (address->ToBuffer (buf.data (), len) != len) return false;
		if (m_IsPersist)
		{
			if (!i2p::data::WriteArtifact (StorageArtifact::AddressIdentity, address->GetIdentHash ().ToBase32 (), buf))
				return false;
		}
		std::lock_guard lock (m_FullAddressCacheMutex);
		m_FullAddressCache.insert_or_assign (
			address->GetIdentHash (), std::make_pair (std::move (buf), i2p::util::GetMonotonicSeconds ()));
		return true;
	}

	void AddressBookFilesystemStorage::RemoveAddress (const i2p::data::IdentHash & ident)
	{
		{
			std::lock_guard<std::mutex> l (m_FullAddressCacheMutex);
			m_FullAddressCache.erase (ident);
		}
		if (!m_IsPersist) return;
		i2p::data::RemoveArtifact (StorageArtifact::AddressIdentity, ident.ToBase32 ());
	}

	// Read one complete index file before swapping it into the book. The
	// v2 format starts with Header, ends with a `#end` line carrying the
	// base64 SHA-256 of the preceding bytes, and keeps `#alt` rows with
	// alternative 52-character base32 labels; legacy CSV lines are
	// accepted when no v2 header is present. Duplicate names,
	// non-canonical labels and truncated or damaged content return -2
	// so a backup is never silently replaced by a partial index.
	int AddressBookFilesystemStorage::LoadFromFile (const std::string & filename, Addresses & addresses)
	{
		using Type = std::filesystem::file_type;
		const auto backup = filename == indexPath ? i2p::fs::StorageEntryType (indexPath + ".previous")
			: Type::not_found;
		const bool hasBackup = backup == Type::regular;
		if (!hasBackup && backup != Type::not_found) return -2;
		const auto type = i2p::fs::StorageEntryType (filename);
		// An unrelated symlink is never read. Keep the existing atomic
		// replacement behavior when no prior snapshot needs recovery.
		if (type == Type::not_found || type == Type::symlink) return hasBackup ? -2 : -1;
		if (type != Type::regular) return -2;
		std::string bytes;
		if (!ReadRegularSnapshot (filename, MaxIndexSize, bytes)) return -2;
		Addresses candidate;
		std::string_view text (bytes);
		const bool versioned = text.starts_with (Header);
		if (hasBackup && text.empty ()) return -2;
		if (versioned)
		{
			const auto end = text.rfind ("#end ");
			if (end == text.npos || end < Header.size () || text[end - 1] != '\n'
				|| IndexFooter (text.substr (0, end)) != text.substr (end))
				return -2;
			text = text.substr (Header.size (), end - Header.size ());
		}
		std::shared_ptr<Address> current;
		while (!text.empty ())
		{
			const auto eol = text.find ('\n');
			auto line = text.substr (0, eol);
			text.remove_prefix (eol == text.npos ? text.size () : eol + 1);
			if (!versioned && line.ends_with ('\r')) line.remove_suffix (1);
			if (!versioned && line.empty ()) continue;
			if (versioned && line.starts_with ("#alt "))
			{
				if (!current || !current->IsIdentHash () || current->alternatives.size () >= Address::MaxAlternatives)
					return -2;
				const auto label = line.substr (5);
				i2p::data::IdentHash hash;
				if (label.size () != 52 || hash.FromBase32 (label) != hash.len || hash.ToBase32 () != label
					|| current->References (hash))
					return -2;
				current->alternatives.push_back (hash);
				continue;
			}
			const auto pos = line.find (',');
			if (pos == line.npos || pos == 0 || pos > 255 || line.find_first_of ("#\r") != line.npos
				|| line.find ('\0') != line.npos || line.size () > 1024)
				return -2;
			const auto name = NormalizeHostName (line.substr (0, pos));
			if (name.find_first_of ("=*") != name.npos
				|| std::ranges::any_of (name, [] (unsigned char c) { return c <= 0x20 || c == 0x7f; }))
				return -2;
			const auto label = line.substr (pos + 1);
			current = std::make_shared<Address> (label);
			if (!current->IsValid () || (versioned && current->ToBase32 () != label)
				|| (!versioned && current->IsIdentHash () && !EqualIgnoreCase (current->ToBase32 (), label))
				|| !candidate.emplace (name, current).second)
				return -2;
		}
		if (filename == indexPath) m_LastIndex.swap (bytes);
		addresses.swap (candidate);
		return static_cast<int> (addresses.size ());
	}

	namespace
	{
		// Reviewed records cannot carry a second identity, private
		// key suffix or subscription command after a valid prefix.
		std::shared_ptr<const i2p::data::IdentityEx> ReviewedIdentity (std::string_view text)
		{
			auto identity = HostLine::Decode (text);
			if (!identity || identity->GetFullLen () < MIN_IDENTITY_LENGTH) return { };
			return identity;
		}

		bool ReviewedName (std::string_view name)
		{
			return name.size () <= 67 && IsValidHostName (name) && !IsBlindedHostName (name);
		}
	}

	// private-v1.txt is a local administrative override layer. It carries
	// the same header/footer checksum and `name=base64-identity` lines;
	// every name and destination must canonicalize and duplicate names
	// reject the whole file, so a damaged layer never partially shadows
	// public names.
	std::optional<AddressBookStorage::Personal> AddressBookFilesystemStorage::LoadPrivate ()
	{
		constexpr auto leaf = "addressbook/private-v1.txt";
		constexpr auto header = i2p::data::PRIVATE_BOOK_HEADER;
		Personal entries;
		if (!DelegatedStorage ())
		{
			std::error_code ec;
			const auto directory = i2p::fs::DataDirPath ("addressbook");
			if (!fs_lib::is_directory (fs_lib::symlink_status (directory, ec)) || ec) return { };
			const auto status = fs_lib::symlink_status (i2p::fs::DataDirPath (leaf), ec);
			if (status.type () == fs_lib::file_type::not_found && (!ec || ec == std::errc::no_such_file_or_directory))
				return entries;
			if (ec || !fs_lib::is_regular_file (status)) return { };
		}
		try
		{
			if (!i2p::fs::ReadPrivateLeaf (leaf, i2p::data::PRIVATE_BOOK_LIMIT,
					[&] (std::string_view bytes)
					{
						if (!bytes.starts_with (header)) return false;
						if (bytes == header) return true;
						const auto end = bytes.rfind ("\n#end ");
						if (end == bytes.npos || end + 1 <= header.size ()
							|| IndexFooter (bytes.substr (0, end + 1)) != bytes.substr (end + 1))
							return false;
						bytes = bytes.substr (header.size (), end + 1 - header.size ());
						while (!bytes.empty ())
						{
							const auto length = bytes.find ('\n');
							if (length == bytes.npos) return false;
							const auto line = bytes.substr (0, length);
							bytes.remove_prefix (length + 1);
							const auto split = line.find ('=');
							const auto name = line.substr (0, split);
							if (split == line.npos || !ReviewedName (name) || NormalizeHostName (name) != name)
								return false;
							auto identity = ReviewedIdentity (line.substr (split + 1));
							if (!identity || !entries.emplace (std::string (name), std::move (identity)).second)
								return false;
						}
						return true;
					}))
				return { };
			return entries;
		}
		catch (const std::exception &)
		{
			return { };
		}
	}

	bool AddressBookFilesystemStorage::SavePrivate (const Personal & entries)
	{
		if (!m_IsPersist) return false;
		std::string bytes;
		bytes.reserve (i2p::data::PRIVATE_BOOK_LIMIT);
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		bytes.append (i2p::data::PRIVATE_BOOK_HEADER);
		for (const auto & [name, identity] : entries)
		{
			if (!identity || !ReviewedName (name)) return false;
			const auto text = identity->ToBase64 ();
			if (!IsValidDestinationLength (text)
				|| bytes.size () + name.size () + text.size () + 2 > i2p::data::PRIVATE_BOOK_LIMIT)
				return false;
			bytes.append (name).append ("=").append (text).push_back ('\n');
		}
		if (!entries.empty ())
		{
			const auto footer = IndexFooter (bytes);
			if (footer.empty () || bytes.size () + footer.size () > i2p::data::PRIVATE_BOOK_LIMIT) return false;
			bytes.append (footer);
		}
		return WriteBook (StorageArtifact::AddressBookState, "private-v1.txt", bytes);
	}

	void AddressBookFilesystemStorage::LoadNotes (const Addresses & addresses, bool hasIndex)
	{
		m_Notes.reset ();
		m_PendingPrune = false;
		if (!m_IsPersist) return;
		constexpr auto leaf = "addressbook/notes-v1.txt";
		constexpr auto header = i2p::data::ADDRESS_NOTES_HEADER;
		if (!DelegatedStorage ())
		{
			std::error_code ec;
			const auto directory = i2p::fs::DataDirPath ("addressbook");
			if (!fs_lib::is_directory (fs_lib::symlink_status (directory, ec)) || ec) return;
			const auto status = fs_lib::symlink_status (i2p::fs::DataDirPath (leaf), ec);
			if (status.type () == fs_lib::file_type::not_found && (!ec || ec == std::errc::no_such_file_or_directory))
			{
				m_Notes.emplace ();
				return;
			}
			if (ec || !fs_lib::is_regular_file (status)) return;
		}
		try
		{
			Notes candidate;
			const bool valid = i2p::fs::ReadPrivateLeaf (leaf, i2p::data::ADDRESS_NOTES_LIMIT,
				[&] (std::string_view input)
				{
					if (!input.starts_with (header)) return false;
					if (input == header) return true;
					// Never import an orphaned sidecar into a
					// freshly bootstrapped book.
					if (!hasIndex) return false;
					const auto footer = input.rfind ("\n#end ");
					if (footer == input.npos || input.substr (footer + 1) != IndexFooter (input.substr (0, footer + 1)))
						return false;
					input = input.substr (header.size (), footer + 1 - header.size ());
					while (!input.empty ())
					{
						const auto end = input.find ('\n');
						if (end == input.npos || candidate.size () >= MaxNotes) return false;
						auto row = input.substr (0, end);
						input.remove_prefix (end + 1);
						const auto split = row.find ('\t');
						if (split == row.npos || row.size () <= split + 54 || row[split + 53] != '\t') return false;
						const auto name = row.substr (0, split);
						const auto label = row.substr (split + 1, 52);
						const auto text = row.substr (split + 54);
						const Address address (label);
						if (!IsValidHostName (name) || NormalizeHostName (name) != name || !address.IsIdentHash ()
							|| address.ToBase32 () != label || !AddressBook::ValidNote (text))
							return false;
						if (!candidate.emplace (NoteKey { std::string (name), address.identHash }, text).second)
							return false;
					}
					return true;
				});
			if (!valid) return;
			m_Notes.emplace (std::move (candidate));
			PruneNotes (addresses);
		}
		catch (...)
		{
			m_Notes.reset ();
		}
	}

	void AddressBookFilesystemStorage::PruneNotes (const Addresses & addresses)
	{
		if (!m_Notes) return;
		auto removed = std::erase_if (*m_Notes,
			[&] (const auto & item)
			{
				const auto & [name, hash] = item.first;
				const auto it = addresses.find (name);
				return it == addresses.end () || !it->second || !it->second->References (hash);
			});
		if (removed) m_PendingPrune = true;
	}

	bool AddressBookFilesystemStorage::SaveNotes (const Notes & notes)
	{
		if (notes.size () > MaxNotes) return false;
		std::string bytes;
		bytes.reserve (i2p::data::ADDRESS_NOTES_LIMIT);
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		bytes.append (i2p::data::ADDRESS_NOTES_HEADER);
		for (const auto & [key, text] : notes)
		{
			if (bytes.size () + key.first.size () + text.size () + 55 > i2p::data::ADDRESS_NOTES_LIMIT) return false;
			bytes.append (key.first)
				.append ("\t")
				.append (key.second.ToBase32 ())
				.append ("\t")
				.append (text)
				.append ("\n");
		}
		if (!notes.empty ())
		{
			auto footer = IndexFooter (bytes);
			if (footer.empty () || bytes.size () + footer.size () > i2p::data::ADDRESS_NOTES_LIMIT) return false;
			bytes.append (footer);
		}
		return WriteBook (StorageArtifact::AddressBookState, "notes-v1.txt", bytes);
	}

	std::optional<std::string> AddressBookFilesystemStorage::ReadNote (const NoteKey & key) const
	{
		if (!m_Notes) return std::nullopt;
		auto it = m_Notes->find (key);
		return it == m_Notes->end () ? std::string () : it->second;
	}

	bool AddressBookFilesystemStorage::WriteNote (const NoteKey & key, std::string_view text)
	{
		if (!m_Notes || !AddressBook::ValidNote (text)) return false;
		auto next = *m_Notes;
		if (text.empty ())
			next.erase (key);
		else
			next.insert_or_assign (key, std::string (text));
		if (!SaveNotes (next)) return false;
		m_Notes->swap (next);
		m_PendingPrune = false;
		return true;
	}

	int AddressBookFilesystemStorage::Load (Addresses & addresses)
	{
		int num = LoadFromFile (indexPath, addresses);
		if (num == -2) return num;
		LoadNotes (addresses, num >= 0);
		if (num < 0)
		{
			LogPrint (eLogInfo, "Addressbook: No address index yet");
			return -1;
		}
		LogPrint (eLogInfo, "Addressbook: ", num, " addresses loaded from storage");

		return num;
	}

	int AddressBookFilesystemStorage::LoadLocal (Addresses & addresses)
	{
		int num = LoadFromFile (localPath, addresses);
		if (num < 0) return 0;
		LogPrint (eLogInfo, "Addressbook: ", num, " local addresses loaded");
		return num;
	}

	bool AddressBookFilesystemStorage::ExportHosts (const Addresses & addresses)
	{
		// An operator-supplied export is a secondary copy. Do not let a
		// mistaken path replace the public index, a private sidecar, a shard
		// or fetch metadata, even through an alias of the storage directory.
		const fs_lib::path output (m_HostsFile);
		std::error_code error;
		const auto parent = fs_lib::canonical (output.has_parent_path () ? output.parent_path () : ".", error);
		if (error || output.filename ().empty ()) return false;
		const auto root = fs_lib::canonical (storage.GetRoot (), error);
		if (error) return false;
		auto leaf = output.filename ().string ();
		boost::algorithm::to_lower (leaf);
#ifdef _WIN32
		// Avoid ambiguous trailing characters, streams and 8.3 aliases
		// of protected files under the managed directories.
		if (leaf.ends_with ('.') || leaf.ends_with (' ') || leaf.find (':') != leaf.npos) return false;
#endif
		if (fs_lib::equivalent (root.parent_path (), parent, error))
		{
			if (leaf == "subscriptions.txt" || leaf == "i2pd.lock") return false;
#ifdef _WIN32
			if (leaf.find ('~') != leaf.npos) return false;
#endif
		}
		if (error) return false;
		if (fs_lib::equivalent (root, parent, error))
		{
			if (leaf == "local.csv" || i2p::data::IsAddressBookState (leaf)) return false;
#ifdef _WIN32
			if (leaf.find ('~') != leaf.npos) return false;
#endif
		}
		if (error) return false;
		if (parent.has_parent_path () && fs_lib::equivalent (root, parent.parent_path (), error))
		{
			auto directory = parent.filename ().string ();
			boost::algorithm::to_lower (directory);
			if (directory == "etags" || (directory.size () == 2 && directory.front () == 'b')) return false;
		}
		if (error) return false;

		std::string hosts;
		for (const auto & [name, address] : addresses)
		{
			if (!address->IsIdentHash ()) continue;
			auto identity = GetAddress (address->identHash);
			if (!identity) continue; // a hash-only jump has no full identity
			const auto encoded = identity->ToBase64 ();
			if (name.size () + encoded.size () + 2 > MAX_LOCAL_HOSTS - hosts.size ()) return false;
			hosts.append (name).append ("=").append (encoded).push_back ('\n');
		}
		return i2p::fs::AtomicWritePrivate (m_HostsFile, hosts);
	}

	bool AddressBookFilesystemStorage::WritePublicState (std::string_view leaf, std::string_view contents)
	{
		// POSIX directory sync and delegated receipts can fail after
		// replacement. Preserve both generations for startup recovery.
		if (m_PublicWriteUnconfirmed) return false;
		m_PublicWriteUnconfirmed = true;
		if (!WriteBook (StorageArtifact::AddressBookState, leaf, contents))
		{
			LogPrint (eLogWarning, "Addressbook: Unconfirmed public write, restart to reload the index");
			return false;
		}
		m_PublicWriteUnconfirmed = false;
		return true;
	}

	int AddressBookFilesystemStorage::SaveIndex (const Addresses & addresses)
	{
		if (m_PublicWriteUnconfirmed) return -1;
		// Finish any previous retirement before permitting a
		// re-add of the same (name, hash) in a later index.
		if (m_PendingPrune)
		{
			if (!m_Notes || !SaveNotes (*m_Notes)) return -1;
			m_PendingPrune = false;
		}
		int num = 0;
		// Build the complete new index in memory first: a partial write must
		// never reach the live file, and the replacement below is atomic.
		const bool versioned = m_LastIndex.starts_with (Header)
			|| std::ranges::any_of (
				addresses, [] (const auto & entry) { return entry.second && !entry.second->alternatives.empty (); });
		std::string index;
		if (versioned) index.append (Header);
		for (const auto & it : addresses)
		{
			if (it.first.empty () || it.first.size () > 255 || it.first.find_first_of ("#,\r\n") != it.first.npos
				|| it.first.find ('\0') != it.first.npos || !it.second || !it.second->IsValid ())
				return -1;
			if (it.second->alternatives.size () > Address::MaxAlternatives) return -1;
			index.append (it.first);
			index.push_back (',');
			index.append (it.second->ToBase32 ());
			index.push_back ('\n');
			for (const auto & hash : it.second->alternatives)
				index.append ("#alt ").append (hash.ToBase32 ()).push_back ('\n');
			if (index.size () > MaxIndexSize) return -1;
			num++;
		}
		if (versioned)
		{
			const auto footer = IndexFooter (index);
			if (footer.empty () || index.size () + footer.size () > MaxIndexSize) return -1;
			index.append (footer);
			// A repeated shutdown save must not rotate the backup.
			if (index != m_LastIndex
				&& !WriteBook (StorageArtifact::AddressBookState, "addresses.csv.previous", m_LastIndex))
				return -1;
		}

		if (!WritePublicState ("addresses.csv", index))
		{
			LogPrint (eLogWarning, "Addressbook: Could not replace the address index");
			return -1;
		}
		m_LastIndex.swap (index);
		// A refused index write never changes the external snapshot. Once
		// committed, keep serving the new index if the export needs a retry.
		if (!m_HostsFile.empty () && DelegatedStorage ())
			LogPrint (eLogWarning, "Addressbook: External hosts export requires direct storage");
		else if (!m_HostsFile.empty ())
		{
			bool written = false;
			try
			{
				written = ExportHosts (addresses);
			}
			catch (const std::exception &)
			{
			}
			if (!written) LogPrint (eLogWarning, "Addressbook: External copy pending");
		}
		// A refused index write leaves all old notes intact.
		// Startup repeats this check after a crash between files.
		PruneNotes (addresses);
		if (m_PendingPrune)
		{
			try
			{
				m_PendingPrune = !SaveNotes (*m_Notes);
			}
			catch (...)
			{
				m_PendingPrune = true;
			}
			if (m_PendingPrune) LogPrint (eLogWarning, "Addressbook: Note cleanup pending");
		}
		LogPrint (eLogInfo, "Addressbook: ", num, " addresses saved");

		return num;
	}

	void AddressBookFilesystemStorage::SaveEtag (
		const i2p::data::IdentHash & subscription, const std::string & etag, const std::string & lastModified)
	{
		if (!ValidSubscriptionValidators (etag, lastModified)) return;
		std::string contents (etag);
		contents.push_back ('\n');
		contents.append (lastModified);
		contents.push_back ('\n');
		if (!WriteBook (StorageArtifact::AddressEtag, subscription.ToBase32 (), contents))
			LogPrint (eLogError, "Addressbook: Could not save subscription metadata");
	}

	bool AddressBookFilesystemStorage::GetEtag (
		const i2p::data::IdentHash & subscription, std::string & etag, std::string & lastModified)
	{
		std::string fname = etagsPath + i2p::fs::dirSep + subscription.ToBase32 () + ".txt";
		if (!IsRegularArtifact (fname)) return false;
		std::string contents;
		if (!ReadRegularSnapshot (fname, MAX_SUBSCRIPTION_VALIDATORS, contents) || contents.empty ()) return false;
		const auto firstEnd = contents.find ('\n');
		if (firstEnd == std::string::npos) return false;
		auto first = std::string_view (contents).substr (0, firstEnd);
		auto second = std::string_view (contents).substr (firstEnd + 1);
		if (first.ends_with ('\r')) first.remove_suffix (1);
		if (second.ends_with ('\n'))
		{
			second.remove_suffix (1);
			if (second.ends_with ('\r')) second.remove_suffix (1);
		}
		if (!ValidSubscriptionValidators (first, second)) return false;
		etag.assign (first);
		lastModified.assign (second);
		return true;
	}

	void AddressBookFilesystemStorage::ResetEtags ()
	{
		// A partial inventory cannot authorize cleanup. A delegated
		// worker may not have created its metadata directory yet.
		const auto directory = i2p::fs::StorageEntryType (etagsPath);
		if (directory != fs_lib::file_type::directory) return;
		constexpr size_t maxFiles = 4096;
		std::vector<std::string> names;
		std::error_code error;
		for (fs_lib::directory_iterator it (etagsPath, error); !error && it != fs_lib::directory_iterator ();
			it.increment (error))
		{
			if (it->path ().extension () != ".txt") continue;
			auto name = it->path ().stem ().string ();
			if (!i2p::data::IsValidArtifactName (StorageArtifact::AddressEtag, name)) continue;
			if (names.size () >= maxFiles || i2p::fs::StorageEntryType (it->path ()) != fs_lib::file_type::regular)
			{
				LogPrint (eLogWarning, "Addressbook: Cannot safely reset subscription metadata");
				return;
			}
			names.push_back (std::move (name));
		}
		if (error)
		{
			LogPrint (eLogWarning, "Addressbook: Incomplete subscription metadata inventory");
			return;
		}
		for (const auto & name : names)
			if (!i2p::data::RemoveArtifact (StorageArtifact::AddressEtag, name)) return;
	}

	bool AddressBookFilesystemStorage::SaveSubscriptionFetched (
		const i2p::data::IdentHash & subscription, uint64_t fetchedAt)
	{
		if (!fetchedAt) return false;
		const auto leaf = SubscriptionFetchArtifactName (subscription);
		if (leaf.empty ()) return false;
		std::string contents = std::to_string (fetchedAt);
		contents.push_back ('\n');
		if (!WriteBook (StorageArtifact::AddressEtag, leaf, contents))
		{
			LogPrint (eLogWarning, "Addressbook: Could not persist subscription fetch time");
			return false;
		}
		return true;
	}

	bool AddressBookFilesystemStorage::LoadSubscriptionFetched (
		const i2p::data::IdentHash & subscription, uint64_t & fetchedAt)
	{
		fetchedAt = 0;
		const auto leaf = SubscriptionFetchArtifactName (subscription);
		if (leaf.empty ()) return false;
		const std::string path = etagsPath + i2p::fs::dirSep + leaf + ".txt";
		if (!IsRegularArtifact (path)) return false;
		std::string contents;
		if (!ReadRegularSnapshot (path, MAX_SUBSCRIPTION_FETCH_FILE, contents))
		{
			LogPrint (eLogWarning, "Addressbook: Subscription fetch metadata is unavailable or malformed; ignoring it");
			return false;
		}
		if (!ParseSubscriptionFetchTimestamp (contents, fetchedAt))
		{
			fetchedAt = 0;
			LogPrint (eLogWarning, "Addressbook: Subscription fetch metadata is malformed; ignoring it");
			return false;
		}
		return true;
	}

	bool AddressBookFilesystemStorage::LoadDeletedHosts (std::vector<std::string> & patterns)
	{
		patterns.clear ();
		const auto type = i2p::fs::StorageEntryType (deletedPath);
		if (type == fs_lib::file_type::not_found) return true;
		if (type != fs_lib::file_type::regular) return false;
		std::string contents;
		if (!ReadRegularSnapshot (deletedPath, 64 * 1024, contents))
		{
			LogPrint (eLogWarning, "Addressbook: Deleted-host list unavailable or larger than 64 KiB");
			return false;
		}
		size_t offset = 0, lines = 0;
		while (offset < contents.size ())
		{
			if (++lines > 4096) return false;
			auto end = contents.find ('\n', offset);
			if (end == std::string::npos) end = contents.size ();
			std::string line = contents.substr (offset, end - offset);
			offset = end == contents.size () ? contents.size () : end + 1;
			if (!line.empty () && line.back () == '\r') line.pop_back ();
			auto first = line.find_first_not_of (" \t");
			if (first == std::string::npos || line[first] == '#') continue;
			auto last = line.find_last_not_of (" \t");
			line = line.substr (first, last - first + 1);
			if (line.empty () || line.size () > 255) return false;
			line = NormalizeHostName (line);
			if (std::find (patterns.begin (), patterns.end (), line) != patterns.end ()) continue;
			if (patterns.size () >= 256) return false;
			patterns.push_back (std::move (line));
		}
		return true;
	}

	bool AddressBookFilesystemStorage::SaveDeletedHosts (const std::vector<std::string> & patterns)
	{
		std::string contents ("# Deleted address-book hosts; one name or wildcard pattern per line.\n");
		if (patterns.size () > 256) return false;
		for (const auto & pattern : patterns)
		{
			if (pattern.empty () || pattern.size () > 255 || contents.size () + pattern.size () + 1 > 64 * 1024)
				return false;
			contents.append (pattern);
			contents.push_back ('\n');
		}
		if (!WritePublicState ("deleted.txt", contents))
		{
			LogPrint (eLogWarning, "Addressbook: Could not replace the deleted-host list");
			return false;
		}
		return true;
	}

	bool AddressBookFilesystemStorage::LoadAddressSources (std::map<std::string, std::string, std::less<>> & sources)
	{
		sources.clear ();
		m_AddressOrigins.clear ();
		m_AddressProperties.clear ();
		m_AddressPropertiesLoaded = true;
		m_AddressPropertiesNeedsRewrite = false;
		const auto type = i2p::fs::StorageEntryType (sourcesPath);
		if (type == fs_lib::file_type::not_found) return true;
		if (type != fs_lib::file_type::regular) return false;
		std::string contents;
		if (!ReadRegularSnapshot (sourcesPath, MAX_ADDRESS_SOURCE_FILE, contents))
		{
			LogPrint (eLogWarning, "Addressbook: Entry origins unavailable or over the size limit");
			return false;
		}
		AddressBookStorage::AddressProperties loadedProperties;
		bool droppedProperties = false;
		std::string_view remaining (contents);
		while (!remaining.empty ())
		{
			const auto end = remaining.find ('\n');
			auto line = remaining.substr (0, end);
			if (end == remaining.npos)
				remaining = { };
			else
				remaining.remove_prefix (end + 1);
			if (line.ends_with ('\r')) line.remove_suffix (1);
			if (line.starts_with ("#prop"))
			{
				// Backward-compatible metadata comments: older readers
				// ignore every '#' line, so origins and the index format
				// remain unchanged. A malformed or duplicate row is dropped
				// individually and triggers a rewrite of the cleaned rows;
				// it never invalidates the other valid rows.
				if (!line.starts_with ("#prop\t"))
				{
					droppedProperties = true;
					continue;
				}
				const auto first = line.find ('\t', 6);
				if (first == std::string_view::npos)
				{
					droppedProperties = true;
					continue;
				}
				const auto second = line.find ('\t', first + 1);
				if (second == std::string_view::npos || line.find ('\t', second + 1) != std::string_view::npos)
				{
					droppedProperties = true;
					continue;
				}
				const auto name = line.substr (6, first - 6);
				const auto label = line.substr (first + 1, second - first - 1);
				const auto encoded = line.substr (second + 1);
				i2p::data::IdentHash hash;
				if (name.size () > 67 || !IsValidHostName (name) || NormalizeHostName (name) != name
					|| label.size () != 52 || hash.FromBase32 (label) != hash.len || hash.ToBase32 () != label
					|| loadedProperties.size () >= MAX_ADDRESS_SOURCE_ENTRIES)
				{
					droppedProperties = true;
					continue;
				}
				Address::Properties properties;
				if (!DecodeAddressProperties (encoded, properties)
					|| !loadedProperties.emplace (std::make_pair (std::string (name), hash), std::move (properties)).second)
				{
					droppedProperties = true;
					continue;
				}
				continue;
			}
			if (line.empty () || line.starts_with ('#')) continue;
			std::string name, origin;
			if (sources.size () >= MAX_ADDRESS_SOURCE_ENTRIES || !ParseAddressSourceLine (line, name, origin)
				|| !IsValidHostName (name))
				return false;
			auto host = SanitizeMergeSource (origin);
			if (host.empty () || !EqualIgnoreCase (host, origin) || !sources.emplace (name, std::move (host)).second)
				return false;
		}
		m_AddressOrigins = sources;
		m_AddressProperties = std::move (loadedProperties);
		m_AddressPropertiesNeedsRewrite = droppedProperties;
		if (droppedProperties)
			LogPrint (eLogWarning, "Addressbook: Dropped malformed or duplicate stored entry property rows");
		return true;
	}

	bool AddressBookFilesystemStorage::LoadAddressProperties (AddressBookStorage::AddressProperties & properties)
	{
		properties.clear ();
		if (!m_AddressPropertiesLoaded)
		{
			std::map<std::string, std::string, std::less<>> sources;
			if (!LoadAddressSources (sources)) return false;
		}
		properties = m_AddressProperties;
		return true;
	}

	bool AddressBookFilesystemStorage::WriteAddressMetadata (
		const std::map<std::string, std::string, std::less<>> & sources,
		const AddressBookStorage::AddressProperties & properties)
	{
		if (sources.size () > MAX_ADDRESS_SOURCE_ENTRIES) return false;
		std::string contents (SOURCE_HEADER);
		for (const auto & [name, origin] : sources)
		{
			if (name.empty () || name.size () > 255 || origin.empty () || origin.size () > 255
				|| name.size () + origin.size () + 2 > MAX_ADDRESS_SOURCE_FILE - contents.size ())
				return false;
			contents.append (name).push_back ('\t');
			contents.append (origin).push_back ('\n');
		}
		size_t rows = 0;
		for (const auto & [key, rowProperties] : properties)
		{
			if (rowProperties.empty ()) continue;
			const auto & name = key.first;
			if (name.empty () || name.size () > 67 || !IsValidHostName (name)
				|| NormalizeHostName (name) != name || !ValidStoredProperties (rowProperties))
				return false;
			const auto encoded = EncodeAddressProperties (rowProperties);
			if (encoded.empty ()) return false;
			const auto hash = key.second.ToBase32 ();
			if (hash.size () != 52) return false;
			std::string row;
			row.reserve (8 + name.size () + hash.size () + encoded.size ());
			row.append ("#prop\t").append (name).push_back ('\t');
			row.append (hash).push_back ('\t');
			row.append (encoded).push_back ('\n');
			if (rows >= MAX_ADDRESS_SOURCE_ENTRIES || row.size () > MAX_ADDRESS_SOURCE_FILE - contents.size ())
			{
				LogPrint (eLogWarning, "Addressbook: Entry property limit exceeded; refusing truncated metadata write");
				return false;
			}
			contents.append (row);
			++rows;
		}
		if (!WritePublicState ("entry-sources.txt", contents))
		{
			LogPrint (eLogWarning, "Addressbook: Could not replace entry origins and metadata");
			return false;
		}
		return true;
	}

	bool AddressBookFilesystemStorage::SaveAddressSources (
		const std::map<std::string, std::string, std::less<>> & sources)
	{
		// A partial acknowledgment would grant the running book more feed
		// authority than a restarted one. Keep the previous file intact.
		if (sources.size () > MAX_ADDRESS_SOURCE_ENTRIES) return false;
		if (!WriteAddressMetadata (sources, m_AddressProperties)) return false;
		m_AddressOrigins = sources;
		m_AddressPropertiesLoaded = true;
		m_AddressPropertiesNeedsRewrite = false;
		return true;
	}

	bool AddressBookFilesystemStorage::SaveAddressProperties (const AddressBookStorage::AddressProperties & properties)
	{
		if (!m_AddressPropertiesNeedsRewrite && properties == m_AddressProperties) return true;
		if (!WriteAddressMetadata (m_AddressOrigins, properties)) return false;
		m_AddressProperties = properties;
		m_AddressPropertiesLoaded = true;
		m_AddressPropertiesNeedsRewrite = false;
		return true;
	}

	bool AddressBookFilesystemStorage::LoadMergeConflicts (std::vector<AddressBookStorage::ConflictRecord> & conflicts)
	{
		conflicts.clear ();
		if (!IsRegularArtifact (mergeConflictsPath)) return false;
		std::string contents;
		if (!ReadRegularSnapshot (mergeConflictsPath, i2p::data::MERGE_CONFLICTS_LIMIT, contents))
		{
			LogPrint (
				eLogWarning, "Addressbook: merge-conflicts.txt is unavailable or exceeds its size bound; ignored");
			return false;
		}
		if (!ParseMergeConflictFile (contents, conflicts))
		{
			conflicts.clear ();
			LogPrint (eLogWarning, "Addressbook: merge-conflicts.txt is malformed; ignored");
			return false;
		}
		return true;
	}

	bool AddressBookFilesystemStorage::SaveMergeConflicts (
		const std::vector<AddressBookStorage::ConflictRecord> & conflicts)
	{
		if (conflicts.size () > MAX_MERGE_CONFLICTS) return false;
		std::string contents (i2p::data::MERGE_CONFLICTS_HEADER);
		std::map<std::string, size_t, std::less<>> perName;
		std::map<std::pair<std::string, i2p::data::IdentHash>, bool> seen;
		for (const auto & row : conflicts)
		{
			if (row.name.size () > 67 || !IsValidHostName (row.name) || NormalizeHostName (row.name) != row.name)
				return false;
			auto identity = HostLine::Decode (row.destination);
			if (!identity) return false;
			const auto source = SanitizeMergeSource (row.source);
			if (source != row.source) return false;
			if (++perName[row.name] > MAX_MERGE_CONFLICTS_PER_NAME) return false;
			const std::pair<std::string, i2p::data::IdentHash> key { row.name, identity->GetIdentHash () };
			if (!seen.emplace (key, true).second) return false;
			if (contents.size () + row.name.size () + row.destination.size () + row.source.size () + 3
				> i2p::data::MERGE_CONFLICTS_LIMIT)
				return false;
			contents.append (row.name);
			contents.push_back ('\t');
			contents.append (row.destination);
			contents.push_back ('\t');
			contents.append (row.source);
			contents.push_back ('\n');
		}
		if (!WriteBook (StorageArtifact::AddressBookState, "merge-conflicts.txt", contents))
		{
			LogPrint (eLogWarning, "Addressbook: Could not replace merge-conflicts.txt");
			return false;
		}
		return true;
	}

	void AddressBookFilesystemStorage::CleanUpCache ()
	{
		auto ts = i2p::util::GetMonotonicSeconds ();
		std::lock_guard<std::mutex> l (m_FullAddressCacheMutex);
		for (auto it = m_FullAddressCache.begin (); it != m_FullAddressCache.end ();)
		{
			if (ts > it->second.second + ADDRESS_CACHE_EXPIRATION_TIMEOUT)
				it = m_FullAddressCache.erase (it);
			else
				it++;
		}
	}

	//---------------------------------------------------------------------

	Address::Address (std::string_view b32)
		: Address (b32, { })
	{
	}

	Address::Address (std::string_view b32, const SecretResolver & resolve)
		: addressType (eAddressInvalid)
	{
		if (b32.length () <= B33_ADDRESS_THRESHOLD)
		{
			// A partial decode leaves the rest of the tag indeterminate and is
			// not a destination; require the exact 32-byte length.
			if (identHash.FromBase32 (b32) == identHash.len) addressType = eAddressIndentHash;
		}
		else
		{
			// Parse with a placeholder first so a secret-flagged b33 can be
			// inspected for its unblinded signing key without logging the
			// expected "secret required" error on a successful lookup. The
			// placeholder is ignored for a non-secret b33 and replaced below
			// before the key is exposed.
			blindedPublicKey
				= std::make_shared<i2p::data::BlindedPublicKey> (b32, std::string_view ("addressbook-b33-probe"));
			if (blindedPublicKey->RequiresSecret ())
			{
				bool bound = false;
				if (blindedPublicKey->IsValid ())
				{
					SecureBytes secret;
					if (resolve)
						resolve (*blindedPublicKey, secret);
					else
					{
						I2CPBlindingInfo info;
						if (FindI2CPBlindingInfoByBlindedKey (*blindedPublicKey, info) && info.hasSecret)
							secret.assign (info.secret);
					}
					if (!secret.empty ())
					{
						auto resolved = blindedPublicKey->WithSecret (secret.as_string_view ());
						if (resolved && resolved->IsValid () && resolved->RequiresSecret () && resolved->HasSecret ())
						{
							blindedPublicKey = std::move (resolved);
							bound = true;
						}
					}
				}
				if (!bound)
				{
					// Fail closed without deriving an unsecreted key. Keep an
					// invalid key object so callers cannot mistake this for a
					// stored identity hash.
					blindedPublicKey = std::make_shared<i2p::data::BlindedPublicKey> (b32);
				}
			}
			if (blindedPublicKey->IsValid ()) addressType = eAddressBlindedPublicKey;
		}
	}

	Address::Address (const i2p::data::IdentHash & hash)
	{
		addressType = eAddressIndentHash;
		identHash = hash;
	}

	bool Address::References (const i2p::data::IdentHash & hash) const
	{
		return IsIdentHash () && (identHash == hash || std::ranges::find (alternatives, hash) != alternatives.end ());
	}

	std::string Address::ToBase32 () const
	{
		switch (addressType)
		{
		case eAddressIndentHash: return identHash.ToBase32 (); break;
		case eAddressBlindedPublicKey:
			if (blindedPublicKey) return blindedPublicKey->ToB33 ();
			break;
		default:;
		}
		return "";
	}

	bool Address::operator== (const Address & other) const
	{
		if (addressType != other.addressType) return false;
		switch (addressType)
		{
		case eAddressIndentHash: return identHash == other.identHash; break;
		case eAddressBlindedPublicKey:
			if (blindedPublicKey && other.blindedPublicKey
				&& blindedPublicKey->GetPublicKeyLen () == other.blindedPublicKey->GetPublicKeyLen ()
				&& blindedPublicKey->GetSigType () == other.blindedPublicKey->GetSigType ()
				&& blindedPublicKey->GetBlindedSigType () == other.blindedPublicKey->GetBlindedSigType ()
				&& blindedPublicKey->RequiresSecret () == other.blindedPublicKey->RequiresSecret ()
				&& blindedPublicKey->HasSecret () == other.blindedPublicKey->HasSecret ()
				&& blindedPublicKey->RequiresClientAuth () == other.blindedPublicKey->RequiresClientAuth ())
				return !memcmp (blindedPublicKey->GetPublicKey (), other.blindedPublicKey->GetPublicKey (),
					blindedPublicKey->GetPublicKeyLen ());
			break;
		default:;
		}
		return false;
	}

	namespace
	{
		thread_local const void * g_ActiveAddressBookLookupAdmission = nullptr;

		// Subscription jobs run one worker thread and drive the streaming
		// socket through callbacks executed by the destination executor.
		// Every blocking wait inside the worker is bounded and wakes on the
		// job's stop token, so Stop can cancel and join without waiting for
		// a silent peer or a stopped executor.
		constexpr auto SUBSCRIPTION_STREAM_WAIT_TIMEOUT
			= std::chrono::milliseconds (MAX_LEASESET_REQUEST_TIMEOUT + 2000);
		constexpr auto SUBSCRIPTION_EXCHANGE_TIMEOUT = std::chrono::seconds (SUBSCRIPTION_REQUEST_TIMEOUT + 10);
		constexpr auto SUBSCRIPTION_WORKER_STOP_TIMEOUT = std::chrono::seconds (5);
	} // namespace

	namespace detail
	{
		struct AddressResolverState
		{
			std::weak_ptr<i2p::datagram::DatagramDestination> datagrams;
			std::atomic<bool> stopped { false };
			i2p::datagram::DatagramVersion version = i2p::datagram::eDatagramV1;
			std::mutex mutex;
			std::map<std::string, i2p::data::IdentHash> addresses;
		};
	} // namespace detail

	class AddressBookSubscriptionJob : public std::enable_shared_from_this<AddressBookSubscriptionJob>
	{
	public:
		using Request = boost::beast::http::request<boost::beast::http::string_body>;
		using Response = boost::beast::http::response<boost::beast::http::string_body>;

		struct Exchange
		{
			bool complete = false;
			bool writeFailed = false;
			boost::system::error_code writeError;
			size_t writeBytes = 0;
			boost::system::error_code readError;
			size_t readBytes = 0;
			std::shared_ptr<Response> response;
		};

		struct HandshakeState
		{
			bool complete = false;
			bool setupFailed = false;
			boost::system::error_code error;
		};

		// Construct under the source lock, after the last worker retired.
		AddressBookSubscriptionJob (AddressBook & owner, std::shared_ptr<AddressBookSubscription> source)
			: completion (owner.m_DownloadAdmission)
			, book (&owner)
			, subscription (std::move (source))
		{
			if (this->subscription)
			{
				link = this->subscription->m_Link;
				etag = this->subscription->m_Etag;
				lastModified = this->subscription->m_LastModified;
				identity = this->subscription->m_Ident;
				hasIdentity = !identity.IsZero ();
			}
		}

		static void CloseStream (std::shared_ptr<i2p::stream::Stream> stream)
		{
			if (!stream) return;
			stream->AsyncClose ();
			auto & streamService = stream->GetService ();
			boost::asio::post (streamService, [release = std::move (stream)] () { });
		}

		template <typename StreamType>
		static void BeginExchange (const std::shared_ptr<AddressBookSubscriptionJob> & job,
			boost::asio::io_context & service, const std::shared_ptr<StreamType> & io,
			const std::shared_ptr<Request> & req, const std::shared_ptr<Exchange> & exchange)
		{
			boost::asio::post (service,
				[job, io, req, exchange] () mutable
				{
					{
						std::lock_guard<std::mutex> guard (job->mutex);
						if (job->stopRequested || job->completed || job->finished || !job->book
							|| job->exchange != exchange)
							return;
					}
					boost::beast::http::async_write (*io, *req,
						[job, io, req, exchange] (const boost::system::error_code & ec, size_t bytes)
						{
							(void)req;
							if (ec || !bytes)
							{
								{
									std::lock_guard<std::mutex> guard (job->mutex);
									if (job->exchange == exchange && !exchange->complete)
									{
										exchange->writeFailed = true;
										exchange->writeError = ec;
										exchange->writeBytes = bytes;
										exchange->complete = true;
									}
								}
								job->changed.notify_all ();
								return;
							}
							auto buffer
								= std::make_shared<boost::beast::flat_buffer> (MAX_SUBSCRIPTION_BODY + 128 * 1024);
							auto parser = std::make_shared<
								boost::beast::http::response_parser<boost::beast::http::string_body>> ();
							parser->body_limit (MAX_SUBSCRIPTION_BODY);
							parser->header_limit (64 * 1024);
							boost::beast::http::async_read (*io, *buffer, *parser,
								[job, io, buffer, parser, exchange] (
									const boost::system::error_code & readEcode, size_t readBytes)
								{
									(void)io;
									(void)buffer;
									{
										std::lock_guard<std::mutex> guard (job->mutex);
										if (job->exchange == exchange && !exchange->complete)
										{
											if (!readEcode && readBytes)
											{
												try
												{
													exchange->response
														= std::make_shared<Response> (parser->release ());
												}
												catch (...)
												{
													exchange->readError
														= boost::asio::error::make_error_code (boost::asio::error::eof);
												}
											}
											else
												exchange->readError = readEcode
													? readEcode
													: boost::asio::error::make_error_code (boost::asio::error::eof);
											exchange->readBytes = readBytes;
											exchange->complete = true;
										}
									}
									job->changed.notify_all ();
								});
						});
				});
		}

		void CloseActiveStream ()
		{
			std::shared_ptr<i2p::stream::Stream> leftover, extra;
			{
				std::lock_guard<std::mutex> guard (mutex);
				leftover = std::move (stream);
				extra = std::move (createdStream);
				if (extra && leftover == extra) extra.reset ();
				exchange.reset ();
				handshake.reset ();
			}
			if (leftover) CloseStream (std::move (leftover));
			if (extra) CloseStream (std::move (extra));
		}

		void Run ()
		{
			i2p::util::SetThreadName ("Addressbook");
			const std::stop_token token = stopSource.get_token ();
			bool injectFailure = false;
			std::string linkCopy;
			{
				std::lock_guard<std::mutex> guard (mutex);
				if (stopRequested || token.stop_requested () || !book) return;
				injectFailure = book->m_ThrowSubscriptionDownloadForTesting.exchange (false, std::memory_order_acq_rel);
				linkCopy = link;
			}
			if (injectFailure) throw std::runtime_error ("subscription worker test exception");

			LogPrint (eLogInfo, "Addressbook: Downloading hosts database");
			SubscriptionURL url;
			std::string urlError;
			if (!ParseSubscriptionURL (linkCopy, url, urlError))
			{
				LogPrint (eLogError, "Addressbook: Invalid subscription URL");
				CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
				return;
			}
			// The original source label and resolved identity own metadata,
			// entry origins and retry state across all redirect hops.
			const std::string sourceLabel = url.host;
			const auto overallDeadline = std::chrono::steady_clock::now () + SUBSCRIPTION_EXCHANGE_TIMEOUT;
			std::shared_ptr<boost::asio::ssl::context> tlsContext;
			std::string etagValue, lastModifiedValue;
			bool metadataLoaded = false;
			size_t redirectsFollowed = 0;

			for (;;)
			{
				const bool originalSource = redirectsFollowed == 0;
				std::shared_ptr<const Address> addr;
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					addr = book->GetAddress (url.host);
				}
				if (!addr || !addr->IsIdentHash ())
				{
					LogPrint (eLogError, "Addressbook: Cannot resolve subscription destination");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					if (originalSource)
					{
						// A local replacement may have rebound the same URL
						// to a different destination since the previous fetch.
						if (!hasIdentity || identity != addr->identHash)
						{
							etag.clear ();
							lastModified.clear ();
						}
						identity = addr->identHash;
						hasIdentity = true;
					}
				}
				if (!metadataLoaded)
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					if (etag.empty () && lastModified.empty ())
					{
						book->GetEtag (identity, etag, lastModified);
						LogPrint (eLogDebug, "Addressbook: Loaded cached subscription metadata");
					}
					etagValue = etag;
					lastModifiedValue = lastModified;
					metadataLoaded = true;
				}
				else
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					etagValue = etag;
					lastModifiedValue = lastModified;
				}

				auto local = i2p::client::context.GetSharedLocalDestination ();
				if (!local)
				{
					LogPrint (eLogWarning, "Addressbook: No local destination for subscription");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					streamReady = false;
					createdStream.reset ();
				}

				auto job = shared_from_this ();
				local->CreateStream (
					[weak = weak_from_this ()] (std::shared_ptr<i2p::stream::Stream> s)
					{
						auto pending = weak.lock ();
						if (!pending)
						{
							if (s) CloseStream (std::move (s));
							return;
						}
						std::shared_ptr<i2p::stream::Stream> rejected;
						{
							std::lock_guard<std::mutex> guard (pending->mutex);
							if (pending->stopRequested || pending->completed || pending->finished || !pending->book)
								rejected = std::move (s);
							else
							{
								pending->createdStream = std::move (s);
								pending->streamReady = true;
							}
						}
						if (rejected) CloseStream (std::move (rejected));
						pending->changed.notify_all ();
					},
					addr->identHash, url.EffectivePort (), token);

				std::shared_ptr<i2p::stream::Stream> requestStream;
				{
					std::unique_lock<std::mutex> guard (mutex);
					const auto streamDeadline = std::min (
						overallDeadline, std::chrono::steady_clock::now () + SUBSCRIPTION_STREAM_WAIT_TIMEOUT);
					changed.wait_until (guard, streamDeadline,
						[&] { return stopRequested || token.stop_requested () || !book || streamReady; });
					if (stopRequested || token.stop_requested () || !book) return;
					streamReady = false;
					requestStream = std::move (createdStream);
					if (requestStream) this->stream = requestStream;
				}
				if (!requestStream)
				{
					// Other services may be waiting on the same LeaseSet.
					// Withdraw only the subscription's stream request.
					stopSource.request_stop ();
					LogPrint (eLogWarning, "Addressbook: Subscription LeaseSet unavailable");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}

				auto req
					= std::make_shared<Request> (boost::beast::http::verb::get, url.RequestTarget (), 11); // HTTP 1.1
				req->set (boost::beast::http::field::host, url.HostHeader ());
				req->set (boost::beast::http::field::user_agent, "Wget/1.11.4");
				req->set (boost::beast::http::field::accept_encoding, "gzip");
				req->set ("X-Accept-Encoding", "x-i2p-gzip;q=1.0, identity;q=0.5, deflate;q=0, gzip;q=0, *;q=0");
				// Conditional validators belong only to the original source;
				// a redirect target never receives another host's metadata.
				if (originalSource)
				{
					if (!etagValue.empty ()) req->set (boost::beast::http::field::if_none_match, etagValue);
					if (!lastModifiedValue.empty ())
						req->set (boost::beast::http::field::if_modified_since, lastModifiedValue);
				}
				req->keep_alive (false); // Connection: close

				auto & service = local->GetService ();
				if (service.stopped ())
				{
					LogPrint (eLogWarning, "Addressbook: Subscription request was not sent");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				auto requestExchange = std::make_shared<Exchange> ();
				if (url.https)
				{
					if (!tlsContext)
					{
						std::string tlsError;
						if (!CreateSubscriptionTLSContext (tlsContext, tlsError))
						{
							LogPrint (eLogWarning, "Addressbook: Subscription TLS setup failed");
							CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
							return;
						}
					}
					auto tls = std::make_shared<boost::asio::ssl::stream<i2p::client::BoostAsyncStream>> (
						i2p::client::BoostAsyncStream (requestStream, SUBSCRIPTION_REQUEST_TIMEOUT), *tlsContext);
					auto handshakeState = std::make_shared<HandshakeState> ();
					{
						std::lock_guard<std::mutex> guard (mutex);
						if (stopRequested || token.stop_requested () || !book) return;
						handshake = handshakeState;
						this->exchange.reset ();
					}
					const std::string host = url.host;
					boost::asio::post (service,
						[job, tls, handshakeState, host] () mutable
						{
							{
								std::lock_guard<std::mutex> guard (job->mutex);
								if (job->stopRequested || job->completed || job->finished || !job->book
									|| job->handshake != handshakeState)
									return;
							}
							if (!ConfigureSubscriptionTLSHost (tls->native_handle (), host))
							{
								{
									std::lock_guard<std::mutex> guard (job->mutex);
									if (job->handshake == handshakeState && !handshakeState->complete)
									{
										handshakeState->setupFailed = true;
										handshakeState->complete = true;
									}
								}
								job->changed.notify_all ();
								return;
							}
							tls->async_handshake (boost::asio::ssl::stream_base::client,
								[job, tls, handshakeState] (const boost::system::error_code & ec)
								{
									{
										std::lock_guard<std::mutex> guard (job->mutex);
										if (job->handshake == handshakeState && !handshakeState->complete)
										{
											handshakeState->error = ec;
											handshakeState->complete = true;
										}
									}
									job->changed.notify_all ();
								});
						});
					{
						std::unique_lock<std::mutex> guard (mutex);
						changed.wait_until (guard, overallDeadline,
							[&]
							{
								return stopRequested || token.stop_requested () || !book
									|| (handshake == handshakeState && handshakeState->complete);
							});
						if (stopRequested || token.stop_requested () || !book) return;
						const bool done = handshake == handshakeState && handshakeState->complete;
						const bool setupFailed = done && handshakeState->setupFailed;
						const auto handshakeError = done ? handshakeState->error : boost::system::error_code ();
						if (handshake == handshakeState) handshake.reset ();
						guard.unlock ();
						if (!done)
						{
							LogPrint (eLogWarning, "Addressbook: Subscription TLS handshake timed out");
							CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
							return;
						}
						if (setupFailed || handshakeError)
						{
							LogPrint (eLogWarning, "Addressbook: Subscription TLS handshake failed");
							CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
							return;
						}
					}
					{
						std::lock_guard<std::mutex> guard (mutex);
						if (stopRequested || token.stop_requested () || !book) return;
						this->exchange = requestExchange;
					}
					BeginExchange (job, service, tls, req, requestExchange);
				}
				else
				{
					auto httpStream
						= std::make_shared<i2p::client::BoostAsyncStream> (requestStream, SUBSCRIPTION_REQUEST_TIMEOUT);
					{
						std::lock_guard<std::mutex> guard (mutex);
						if (stopRequested || token.stop_requested () || !book) return;
						this->exchange = requestExchange;
					}
					BeginExchange (job, service, httpStream, req, requestExchange);
				}

				std::shared_ptr<Response> response;
				boost::system::error_code writeError, readError;
				bool writeFailed = false;
				size_t writeBytes = 0, readBytes = 0;
				{
					std::unique_lock<std::mutex> guard (mutex);
					changed.wait_until (guard, overallDeadline,
						[&]
						{
							return stopRequested || token.stop_requested () || !book
								|| (requestExchange && requestExchange->complete);
						});
					if (stopRequested || token.stop_requested () || !book) return;
					if (!requestExchange || !requestExchange->complete)
					{
						if (this->exchange == requestExchange) this->exchange.reset ();
						guard.unlock ();
						LogPrint (eLogWarning, "Addressbook: No subscription response");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					writeFailed = requestExchange->writeFailed;
					writeError = requestExchange->writeError;
					writeBytes = requestExchange->writeBytes;
					readError = requestExchange->readError;
					readBytes = requestExchange->readBytes;
					response = requestExchange->response;
					if (this->exchange == requestExchange) this->exchange.reset ();
				}
				if (writeFailed)
				{
					if (writeError || writeBytes)
						LogPrint (eLogWarning, "Addressbook: Subscription write failed, code ", writeError.value ());
					else
						LogPrint (eLogWarning, "Addressbook: Subscription request was not sent");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				if (readError || !readBytes || !response)
				{
					if (readError)
						LogPrint (eLogWarning, "Addressbook: Subscription read failed, code ", readError.value ());
					else
						LogPrint (eLogWarning, "Addressbook: No subscription response");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				const auto & res = *response;
				const auto action = ClassifySubscriptionResponse (res.result_int ());
				if (action == SubscriptionResponseAction::Redirect)
				{
					const auto & fields = res.base ();
					if (fields.count (boost::beast::http::field::location) != 1u)
					{
						LogPrint (eLogWarning, "Addressbook: Subscription redirect needs one Location");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					const std::string location (res[boost::beast::http::field::location]);
					std::string nextUrl, redirectError;
					if (!ResolveSubscriptionRedirect (
							url.ToString (), location, redirectsFollowed, nextUrl, redirectError))
					{
						LogPrint (eLogWarning, "Addressbook: Subscription redirect refused");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					SubscriptionURL next;
					if (!ParseSubscriptionURL (nextUrl, next, redirectError))
					{
						LogPrint (eLogWarning, "Addressbook: Invalid subscription redirect target");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					++redirectsFollowed;
					LogPrint (eLogInfo, "Addressbook: Following subscription redirect");
					requestStream.reset ();
					url = std::move (next);
					CloseActiveStream ();
					continue;
				}
				if (action == SubscriptionResponseAction::NotModified)
				{
					if (!originalSource || (etagValue.empty () && lastModifiedValue.empty ()))
					{
						LogPrint (eLogWarning, "Addressbook: Unsolicited subscription status 304");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					LogPrint (eLogInfo, "Addressbook: Subscription unchanged, code 304");
					CompleteDownload (AddressBookDownloadResult::NotModified, { }, { });
					return;
				}
				if (action != SubscriptionResponseAction::Success)
				{
					LogPrint (eLogWarning, "Addressbook: Subscription response code ", res.result_int ());
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				const std::string newEtag (res[boost::beast::http::field::etag]);
				const std::string newLastModified (res[boost::beast::http::field::last_modified]);
				LogPrint (eLogInfo, "Addressbook: Received subscription update");
				bool parsed = false;
				if (boost::iequals (res[boost::beast::http::field::content_encoding], "gzip")
					|| boost::iequals (res[boost::beast::http::field::content_encoding], "x-i2p-gzip"))
				{
					std::vector<uint8_t> unzipped (MAX_SUBSCRIPTION_BODY);
					i2p::data::GzipInflator inflator;
					size_t unzippedLen = 0;
					if (!inflator.InflateChecked ((const uint8_t *)res.body ().data (), res.body ().size (),
							unzipped.data (), unzipped.size (), unzippedLen))
					{
						LogPrint (eLogError, "Addressbook: Can't gunzip http response");
						CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
						return;
					}
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					parsed = book->LoadHostsFromStream (
						std::stringstream (
							std::string (reinterpret_cast<const char *> (unzipped.data ()), unzippedLen)),
						true, sourceLabel) && book->m_IsLoaded;
				}
				else
				{
					std::lock_guard<std::mutex> guard (mutex);
					if (stopRequested || token.stop_requested () || !book) return;
					parsed = book->LoadHostsFromStream (std::stringstream (res.body ()), true, sourceLabel)
						&& book->m_IsLoaded;
				}
				if (!parsed)
				{
					LogPrint (eLogWarning, "Addressbook: Cannot apply subscription update");
					CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
					return;
				}
				CompleteDownload (AddressBookDownloadResult::Updated, newEtag, newLastModified);
				return;
			}
		}

		void CompleteDownload (
			AddressBookDownloadResult result, const std::string & newEtag, const std::string & newLastModified)
		{
			std::shared_ptr<i2p::stream::Stream> leftover, extra;
			i2p::data::IdentHash nameIdentity;
			std::string resultEtag, resultLastModified;
			{
				std::lock_guard<std::mutex> guard (mutex);
				if (completed || stopRequested || !book) return;
				completed = true;
				if (result == AddressBookDownloadResult::Updated)
				{
					// Only a 304 may keep validators absent from this response.
					etag.clear ();
					lastModified.clear ();
					if (ValidSubscriptionValidators (newEtag, newLastModified))
					{
						etag = newEtag;
						lastModified = newLastModified;
					}
					if (subscription)
					{
						subscription->m_Etag = etag;
						subscription->m_LastModified = lastModified;
						if (hasIdentity) subscription->m_Ident = identity;
					}
				}
				book = nullptr;
				nameIdentity = identity;
				resultEtag = etag;
				resultLastModified = lastModified;
				subscription.reset ();
				leftover = std::move (stream);
				extra = std::move (createdStream);
				if (extra && leftover == extra) extra.reset ();
				exchange.reset ();
				handshake.reset ();
			}
			// A detached worker can arrive after Stop or a later Start.
			// Do not carry a raw book pointer out of the job mutex.
			completion->Complete (result, nameIdentity, resultEtag, resultLastModified);
			if (leftover) CloseStream (std::move (leftover));
			if (extra) CloseStream (std::move (extra));
		}

		void ReportWorkerException ()
		{
			bool active = false;
			{
				std::lock_guard<std::mutex> guard (mutex);
				active = !completed && !stopRequested && book != nullptr;
			}
			if (active) LogPrint (eLogWarning, "Addressbook: Subscription download failed");
			CompleteDownload (AddressBookDownloadResult::Failed, { }, { });
		}

		void Cancel ()
		{
			stopSource.request_stop ();
			std::shared_ptr<i2p::stream::Stream> leftover, extra;
			{
				std::lock_guard<std::mutex> guard (mutex);
				stopRequested = true;
				book = nullptr;
				subscription.reset ();
				leftover = std::move (stream);
				extra = std::move (createdStream);
				if (extra && leftover == extra) extra.reset ();
				exchange.reset ();
				handshake.reset ();
			}
			changed.notify_all ();
			if (leftover) CloseStream (std::move (leftover));
			if (extra) CloseStream (std::move (extra));
		}

		void MarkFinished ()
		{
			stopSource.request_stop ();
			// Only signal a joinable completion after releasing streams.
			auto signal = i2p::modern::ScopeExit ([this]
			{
				std::lock_guard lock (mutex);
				finished.store (true, std::memory_order_release);
				finishedChanged.notify_all ();
			});
			std::shared_ptr<i2p::stream::Stream> leftover, extra;
			{
				std::lock_guard<std::mutex> guard (mutex);
				book = nullptr;
				subscription.reset ();
				leftover = std::move (stream);
				extra = std::move (createdStream);
				if (extra && leftover == extra) extra.reset ();
				exchange.reset ();
				handshake.reset ();
				changed.notify_all ();
			}
			if (leftover) CloseStream (std::move (leftover));
			if (extra) CloseStream (std::move (extra));
		}

		// Timer dispatch must not wait on a worker holding its job
		// mutex during a feed merge or a storage request.
		bool IsFinished () const { return finished.load (std::memory_order_acquire); }

		bool WaitForFinished (std::chrono::steady_clock::duration timeout)
		{
			std::unique_lock<std::mutex> guard (mutex);
			return finishedChanged.wait_for (guard, timeout, [&] { return IsFinished (); });
		}

	private:
		mutable std::mutex mutex;
		std::condition_variable changed;
		std::condition_variable finishedChanged;
		std::stop_source stopSource;
		const std::shared_ptr<AddressBook::DownloadAdmission> completion;
		AddressBook * book = nullptr;
		std::shared_ptr<AddressBookSubscription> subscription;
		i2p::data::IdentHash identity { };
		bool hasIdentity = false;
		std::string link;
		std::string etag, lastModified;
		std::shared_ptr<i2p::stream::Stream> stream;
		std::shared_ptr<i2p::stream::Stream> createdStream;
		std::shared_ptr<Exchange> exchange;
		std::shared_ptr<HandshakeState> handshake;
		bool streamReady = false;
		bool stopRequested = false;
		bool completed = false;
		std::atomic<bool> finished { false };
	};

	struct SubscriptionDownloadWorker
	{
		std::shared_ptr<AddressBookSubscriptionJob> job;
		std::thread thread;
		~SubscriptionDownloadWorker ()
		{
			if (thread.joinable ()) thread.detach ();
		}
	};

	AddressBook::AddressBook (std::unique_ptr<AddressBookStorage> storage)
		: m_LookupAdmission (std::make_shared<LookupAdmission> ())
		, m_Storage (std::move (storage))
		, m_IsLoaded (false)
		, m_NumRetries (0)
		, m_DefaultSubscription (nullptr)
		, m_RearmAdmission (std::make_shared<RearmAdmission> ())
		, m_CacheAdmission (std::make_shared<CacheAdmission> ())
		, m_ReloadAlive (std::make_shared<std::atomic<bool>> (false))
		, m_MergeConflictCount (0)
		, m_SubscriptionsUpdateTimer (nullptr)
		, m_IsEnabled (true)
	{
	}

	AddressBook::~AddressBook ()
	{
		Stop ();
	}

	void AddressBook::Start ()
	{
		bool enabled = true;
		i2p::config::GetOption ("addressbook.enabled", enabled);
		m_IsEnabled = enabled;
		m_IsLoaded.store (false);
		m_NumRetries.store (0);
		{
			std::lock_guard<std::mutex> fetch (m_SubscriptionFetchMutex);
			m_SubscriptionFetchTimes.clear ();
		}
		if (m_IsEnabled)
		{
			if (!m_Storage) m_Storage = std::make_unique<AddressBookFilesystemStorage> ();
			if (!m_Storage->Init ())
			{
				// No fallback to hosts.txt, subscriptions, lookups or a
				// shutdown save after storage admission failed.
				m_IsEnabled = false;
				m_Storage.reset ();
				LogPrint (eLogError, "Addressbook: Storage initialization failed, check the data directory");
				return;
			}
			{
				std::lock_guard lock (m_AddressBookMutex);
				m_Private = m_Storage->LoadPrivate ();
				m_PrivateRevision = 0;
				if (!m_Private) LogPrint (eLogWarning, "Addressbook: Private bindings unavailable");
			}
			LoadHosts (); /* try storage, then hosts.txt, then download */
			if (!m_Storage) return;
			{
				std::lock_guard<std::mutex> admission (m_RearmAdmission->mutex);
				std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
				if (m_ReloadAlive) m_ReloadAlive->store (false, std::memory_order_release);
				m_ReloadAlive = std::make_shared<std::atomic<bool>> (true);
				m_DownloadAdmission = std::make_shared<DownloadAdmission> ();
				m_DownloadAdmission->owner = this;
				m_SubscriptionWait.reset ();
				m_RearmAdmission->owner = this;
			}
			StartSubscriptions ();
			// Populate the in-memory fetch-time cache once, off the io_context.
			// Timer and scheduling paths only read this cache.
			RefreshSubscriptionFetchCache ();
			StartLookups ();
			{
				std::lock_guard<std::mutex> cache (m_CacheAdmission->mutex);
				m_CacheAdmission->generation = std::make_shared<const CacheAdmission::Generation> ();
				m_CacheAdmission->owner = this;
				ScheduleCacheUpdateLocked ();
			}
		}
	}

	void AddressBook::StartResolvers ()
	{
		if (m_IsEnabled) LoadLocal ();
	}

	void AddressBook::Stop ()
	{
		m_IsEnabled = false;
		// Cancellation cannot revoke a successful completion already queued.
		// Drain admitted cache access before any storage teardown.
		{
			std::lock_guard<std::mutex> cache (m_CacheAdmission->mutex);
			m_CacheAdmission->owner = nullptr;
			m_CacheAdmission->generation.reset ();
			if (m_AddressCacheUpdateTimer)
			{
				m_AddressCacheUpdateTimer->cancel ();
				m_AddressCacheUpdateTimer.reset ();
			}
		}
		// Drain admitted re-arms before releasing timer/source state. A post
		// may outlive this book; it owns only the revoked admission state.
		// Never acquire admission while holding the subscription mutex.
		std::shared_ptr<DownloadAdmission> completion;
		{
			std::lock_guard<std::mutex> admission (m_RearmAdmission->mutex);
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			m_RearmAdmission->owner = nullptr;
			completion = std::move (m_DownloadAdmission);
			m_SubscriptionWait.reset ();
			if (m_ReloadAlive) m_ReloadAlive->store (false, std::memory_order_release);
			m_ReloadAlive.reset ();
			if (m_SubscriptionsUpdateTimer)
			{
				m_SubscriptionsUpdateTimer->cancel ();
				m_SubscriptionsUpdateTimer = nullptr;
			}
		}
		if (completion)
		{
			std::lock_guard lock (completion->mutex);
			completion->owner = nullptr;
		}
		StopLookups ();
		StopSubscriptions ();
		StopSubscriptionDownload ();
		{
			std::lock_guard<std::mutex> fetch (m_SubscriptionFetchMutex);
			m_SubscriptionFetchTimes.clear ();
		}
		std::shared_ptr<AddressBookStorage> retiredStorage;
		decltype (m_Resolvers) retiredResolvers;
		{
			std::lock_guard lock (m_AddressBookMutex);
			// Do not materialise an empty index when no index existed at
			// startup. Otherwise a clean shutdown would make an empty
			// addresses.csv authoritative and permanently mask hosts.txt.
			if (m_IsLoaded && m_Storage && !m_Storage->PublicWriteUnconfirmed ())
			{
				const auto saved = m_Storage->Save (m_Addresses);
				if (saved >= 0 && !m_Storage->PublicWriteUnconfirmed ())
				{
					// Retry properties independently so a transient sidecar
					// failure is not silently lost at shutdown. Failure keeps
					// the previous complete sidecar and is logged explicitly.
					if (!m_Storage->SaveAddressProperties (CollectAddressProperties (m_Addresses)))
						LogPrint (eLogWarning,
							"Addressbook: Entry properties remain unpersisted at shutdown");
				}
				else
					LogPrint (eLogWarning,
						"Addressbook: Entry properties were not retried after index save failure");
			}
			m_IsLoaded.store (false);
			m_Private.reset ();
			m_HostsPlans.clear ();
			m_PrivateRevision = 0;
			// Keep the storage owner alive outside the book lock so an
			// in-flight GetFullAddress snapshot can finish and destroy it
			// only after its own cache mutex is released.
			retiredStorage = std::move (m_Storage);
			m_Resolvers.swap (retiredResolvers);
			m_Addresses.clear ();
		}
		// Revoking a resolver may drain an admitted callback.
		retiredResolvers.clear ();
		m_DefaultSubscription = nullptr;
		m_NegativeCache.Clear ();
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			m_Subscriptions.clear ();
			// The URL list is reloaded from subscriptions.txt on the next
			// Start(), so a stopped book holds no stale sources.
			m_SubscriptionURLs.clear ();
			m_ForcedRefreshURL.clear ();
		}
		{
			std::lock_guard<std::mutex> l (m_AddressBookMutex);
			m_SearchRevision = 0;
			m_Aliases.reset ();
			m_AddressSources.clear ();
			m_MergeConflicts.clear ();
			m_DeletedHosts.clear ();
			m_PendingActions.clear ();
			m_ReviewedActions.clear ();
		}
	}

	namespace
	{
		// Final label of a host: the last dot-separated component. The b33
		// label of a name is always the final label before ".i2p".
		std::string_view GetFinalLabel (std::string_view host)
		{
			auto dot = host.rfind ('.');
			return dot == std::string_view::npos ? host : host.substr (dot + 1);
		}
	} // namespace

	std::shared_ptr<const Address> AddressBook::GetAddress (std::string_view address)
	{
		return GetAddress (address, { });
	}

	std::shared_ptr<const Address> AddressBook::GetAddress (
		std::string_view address, const Address::SecretResolver & resolve)
	{
		// Java lowercases the host before the .b32.i2p check, and the suffix
		// must terminate the address (not merely occur in the middle). Host
		// names are ASCII case-insensitive; base64 destinations are not and
		// are parsed from the original spelling below.
		std::string normalized = NormalizeHostName (address);
		// RFC 9476: .i2p.alt is a lookup-only alias for .i2p.
		if (HasSuffixIgnoreCase (normalized, ".i2p.alt")) normalized.resize (normalized.size () - 4);
		if (normalized.ends_with (".b32.i2p"))
		{
			auto addr = std::make_shared<const Address> (normalized.substr (0, normalized.size () - 8), resolve);
			return addr->IsValid () ? addr : nullptr;
		}
		else if (normalized.ends_with (".i2p"))
		{
			// Java's LookupDestJob decodes a blinded destination in both
			// spellings: an explicit ".b33.i2p" suffix and an implicit final
			// label longer than B33_ADDRESS_THRESHOLD. Decode the final
			// label directly. The address book and its local "www." alias
			// apply only to unblinded names.
			const std::string_view hostPart (normalized.data (), normalized.size () - 4);
			// The explicit ".b33" marker is part of the suffix, not of the
			// label: reading the final label without stripping it yields
			// the literal "b33" and rejects every explicit b33 name.
			const bool explicitB33 = HasSuffixIgnoreCase (hostPart, ".b33");
			const auto labelHost = explicitB33 ? hostPart.substr (0, hostPart.size () - 4) : hostPart;
			const auto label = GetFinalLabel (labelHost);
			const bool b33 = explicitB33 || label.size () > B33_ADDRESS_THRESHOLD;
			if (b33)
			{
				// A short label behind an explicit ".b33.i2p" suffix is not a
				// base32 destination: Address() would silently decode it as one
				// and truncate the b33. The parser enforces the canonical
				// length, the base32 character set and a blindable signature
				// type, so reserved or unsigned types fail closed here instead
				// of falling through to base64 parsing.
				if (label.size () <= B33_ADDRESS_THRESHOLD || label.size () > B33_LABEL_MAX_LENGTH) return nullptr;
				auto addr = std::make_shared<const Address> (label, resolve);
				return addr->IsValid () ? addr : nullptr;
			}
			if (!m_IsEnabled) return nullptr;
			auto addr = FindAddress (normalized);
			if (!addr && normalized.size () > 8 && normalized.compare (0, 4, "www.") == 0)
				addr = FindAddress (normalized.substr (4)); // Java www. fallback, local only
			if (!addr)
			{
				// A miss is remembered for a short, bounded time so that a
				// caller polling an unknown name does not re-run FindAddress and
				// re-send a resolver query on every attempt. The entry is cleared
				// by an add/remove/merge/reload and by a successful lookup; a b33
				// name never reaches this path and the cache refuses one anyway.
				const auto now = i2p::util::GetMonotonicSeconds ();
				if (!m_NegativeCache.IsCached (normalized, now))
				{
					LookupAddress (normalized);
					m_NegativeCache.Insert (normalized, now);
				}
			}
			return addr;
		}
		// if not .b32 we assume full base64 address
		auto identity = HostLine::Decode (address);
		if (!identity) return nullptr;
		return std::make_shared<const Address> (identity->GetIdentHash ());
	}

	std::shared_ptr<const Address> AddressBook::GetTunnelAddress (std::string_view address)
	{
		auto name = NormalizeHostName (address);
		if (name.ends_with (".i2p.alt")) name.resize (name.size () - 4);
		if (m_IsEnabled && ReviewedName (name))
		{
			std::lock_guard lock (m_AddressBookMutex);
			// A damaged layer could be shadowing the public name.
			if (!m_Private) return { };
			auto found = m_Private->find (name);
			if (found == m_Private->end () && name.starts_with ("www.") && !m_Addresses.contains (name))
				found = m_Private->find (std::string_view (name).substr (4));
			if (found != m_Private->end ()) return std::make_shared<const Address> (found->second->GetIdentHash ());
		}
		return GetAddress (address);
	}

	std::shared_ptr<const Address> AddressBook::FindAddress (std::string_view address)
	{
		// The address book is keyed by the normalised name, so a mixed-case
		// .I2P/.B32.I2P query resolves like its lower-case spelling.
		auto normalized = NormalizeHostName (address);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		auto it = m_Addresses.find (normalized);
		if (it != m_Addresses.end ()) return it->second;
		return nullptr;
	}

	bool AddressBook::RecordExists (const std::string & address, const std::string & jump)
	{
		auto addr = FindAddress (address);
		if (!addr || !addr->IsIdentHash ()) return false;

		if (jump.ends_with (".b32.i2p"))
		{
			i2p::data::IdentHash identHash;
			const auto label = std::string_view (jump).substr (0, jump.size () - 8);
			if (label.size () == B32_HASH_LABEL_LENGTH && identHash.FromBase32 (label) == identHash.len
				&& EqualIgnoreCase (identHash.ToBase32 (), label) && identHash == addr->identHash)
				return true;
		}
		else if (auto ident = HostLine::Decode (jump); ident && ident->GetIdentHash () == addr->identHash)
			return true;

		return false;
	}

	bool AddressBook::InsertAddress (const std::string & address, const std::string & jump, bool confirmed)
	{
		if (!IsValidHostName (address)) return false;
		const auto key = NormalizeHostName (address);
		std::shared_ptr<const i2p::data::IdentityEx> identity;
		std::shared_ptr<Address> candidate;
		if (jump.ends_with (".b32.i2p"))
		{
			const auto label = std::string_view (jump).substr (0, jump.size () - 8);
			if (label.size () != B32_HASH_LABEL_LENGTH) return false;
			candidate = std::make_shared<Address> (label);
			if (!candidate->IsIdentHash () || !EqualIgnoreCase (candidate->ToBase32 (), label)) return false;
		}
		else
		{
			identity = HostLine::Decode (jump);
			if (!identity) return false;
			candidate = std::make_shared<Address> (identity->GetIdentHash ());
		}

		std::lock_guard lock (m_AddressBookMutex);
		if (!m_IsEnabled || IsDeletedHostLocked (key) || (m_Storage && m_Storage->PublicWriteUnconfirmed ()))
			return false;
		const auto it = m_Addresses.find (key);
		const auto previous = it == m_Addresses.end () ? nullptr : it->second;
		if (it != m_Addresses.end () && (!confirmed || !previous || !previous->alternatives.empty ()))
			return false;
		const bool staged = identity && m_Storage && !m_Storage->GetAddress (identity->GetIdentHash ());
		if (identity && m_Storage && !m_Storage->StoreIdentity (identity)) return false;
		auto next = m_Addresses;
		auto origins = m_AddressSources;
		next[key] = std::move (candidate);
		origins.erase (key);
		if (!CommitPublicLocked (next, std::move (origins), m_DeletedHosts))
		{
			if (staged) RetireIdentityLocked (identity->GetIdentHash ());
			LogPrint (eLogWarning, "Addressbook: Could not store a jump link");
			return false;
		}
		if (previous && previous->IsIdentHash ()) RetireIdentityLocked (previous->identHash);
		PruneAndPersistMergeConflictsLocked ();
		LogPrint (eLogInfo, "Addressbook: Stored a jump link");
		return true;
	}

	void AddressBook::InsertFullAddress (std::shared_ptr<const i2p::data::IdentityEx> address)
	{
		if (!address) return;
		const auto length = address->GetFullLen ();
		if (length < MIN_IDENTITY_LENGTH || length > MAX_IDENTITY_LENGTH)
		{
			// Public identities only: the caller's object is unusable as an
			// address-book entry and its content is never logged.
			LogPrint (eLogWarning, "Addressbook: Rejected full identity of length ", length, " (expected ",
				MIN_IDENTITY_LENGTH, "..", MAX_IDENTITY_LENGTH, ")");
			return;
		}
		std::shared_ptr<AddressBookStorage> storage;
		{
			std::lock_guard lock (m_AddressBookMutex);
			storage = m_Storage;
		}
		if (storage) storage->AddAddress (std::move (address));
	}

	bool AddressBook::ValidNote (std::string_view text)
	{
		if (text.size () > 255) return false;
		// Reject overlong and non-scalar UTF-8, controls, line
		// separators and directional overrides in local details.
		for (size_t offset = 0; offset < text.size ();)
		{
			const auto lead = static_cast<unsigned char> (text[offset++]);
			if (lead < 0x20 || lead == 0x7f) return false;
			if (lead < 0x80) continue;
			if (lead < 0xc2 || lead > 0xf4) return false;
			const unsigned count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
			if (text.size () - offset < count) return false;
			uint32_t code = lead & (0x3fu >> count);
			for (unsigned i = 0; i < count; ++i)
			{
				const auto part = static_cast<unsigned char> (text[offset++]);
				if ((part & 0xc0) != 0x80) return false;
				code = (code << 6) | (part & 0x3f);
			}
			if (code < 0xa0 || (count == 2 && code < 0x800) || (count == 3 && code < 0x10000) || code > 0x10ffff
				|| (code >= 0xd800 && code <= 0xdfff) || (code >= 0x2028 && code <= 0x202e)
				|| (code >= 0x2066 && code <= 0x2069) || code == 0x200e || code == 0x200f || code == 0x061c)
				return false;
		}
		return true;
	}

	std::optional<AddressBookStorage::NoteKey> AddressBook::NoteBindingLocked (
		std::string_view name, std::string_view label) const
	{
		if (!IsValidHostName (name) || label.size () != 52) return std::nullopt;
		const Address address (label);
		auto it = m_Addresses.find (NormalizeHostName (name));
		if (!address.IsIdentHash () || address.ToBase32 () != label || it == m_Addresses.end () || !it->second
			|| !it->second->References (address.identHash))
			return std::nullopt;
		return AddressBookStorage::NoteKey { it->first, address.identHash };
	}

	std::optional<AddressBook::Note> AddressBook::GetNote (
		std::string_view name, std::string_view label, uint64_t revision)
	{
		std::lock_guard lock (m_AddressBookMutex);
		if (!m_Storage || !EnsureRevisionLocked (revision)) return std::nullopt;
		const auto key = NoteBindingLocked (name, label);
		if (!key) return std::nullopt;
		auto note = m_Storage->ReadNote (*key);
		if (!note) return std::nullopt;
		return Note { m_SearchRevision, std::move (*note) };
	}

	AddressBookMutationResult AddressBook::SetNote (
		std::string_view name, std::string_view label, uint64_t revision, std::string_view text)
	{
		using Result = AddressBookMutationResult;
		if (!ValidNote (text)) return Result::InvalidDestination;
		std::lock_guard lock (m_AddressBookMutex);
		if (!m_Storage || !revision || revision != m_SearchRevision) return Result::Unavailable;
		const auto key = NoteBindingLocked (name, label);
		if (!key) return Result::NotFound;
		if (!m_Storage->WriteNote (*key, text)) return Result::Unavailable;
		m_SearchRevision = 0;
		return Result::Ok;
	}

	bool AddressBook::EnsureRevisionLocked (uint64_t revision)
	{
		if (revision && revision != m_SearchRevision) return false;
		if (!m_SearchRevision)
		{
			m_Aliases.reset ();
			uint64_t fresh = 0;
			if (RAND_bytes (reinterpret_cast<unsigned char *> (&fresh), sizeof (fresh)) != 1 || !fresh) return false;
			m_SearchRevision = fresh;
		}
		return true;
	}

	AddressBook::Page AddressBook::ReverseLookup (
		std::string_view label, char source, uint64_t revision, std::string_view after)
	{
		if ((source != 'a' && source != 'f' && source != 'u') || label.size () != 52 || after.size () > 255
			|| (!revision && !after.empty ()))
			return { };
		const Address target (label);
		if (!target.IsIdentHash () || target.ToBase32 () != label) return { };
		std::lock_guard lock (m_AddressBookMutex);
		if (m_Storage && revision && revision != m_SearchRevision) return Page::Stale ();
		if (!m_Storage || !EnsureRevisionLocked (revision)) return { };
		if (!m_Aliases)
		{
			// Materialize once per queried revision. Names are
			// owned once, even with seven alternate destinations.
			constexpr size_t maxBindings = (32 * 1024 * 1024) / 52;
			if (m_Addresses.size () > maxBindings) return { };
			auto next = std::make_unique<AliasIndex> ();
			next->names.reserve (m_Addresses.size ());
			next->bindings.reserve (m_Addresses.size ());
			for (const auto & [name, address] : m_Addresses)
			{
				if (!address || !address->IsIdentHash ()) continue;
				if (address->alternatives.size () >= maxBindings - next->bindings.size ()) return { };
				const auto ordinal = next->names.size ();
				next->names.emplace_back (name, m_AddressSources.contains (name));
				next->bindings.emplace_back (address->identHash, ordinal);
				for (const auto & alternative : address->alternatives)
					next->bindings.emplace_back (alternative, ordinal);
			}
			auto & rows = next->bindings;
			std::sort (rows.begin (), rows.end ());
			rows.erase (std::unique (rows.begin (), rows.end ()), rows.end ());
			m_Aliases = std::move (next);
		}
		const auto & names = m_Aliases->names;
		const auto & rows = m_Aliases->bindings;
		auto pos = std::lower_bound (rows.begin (), rows.end (), std::pair { target.identHash, size_t { 0 } });
		auto matches = [source] (bool feed) { return source == 'a' || (source == 'f') == feed; };
		if (!after.empty ())
		{
			auto name = std::lower_bound (names.begin (), names.end (), after,
				[] (const auto & entry, auto value) { return entry.first < value; });
			if (name == names.end () || name->first != after || !matches (name->second)) return { };
			const auto cursor = std::pair { target.identHash, static_cast<size_t> (name - names.begin ()) };
			pos = std::lower_bound (pos, rows.end (), cursor);
			if (pos == rows.end () || *pos != cursor) return { };
			++pos;
		}
		Page page;
		page.revision = m_SearchRevision;
		for (; pos != rows.end () && pos->first == target.identHash; ++pos)
		{
			const auto & [name, feed] = names[pos->second];
			if (!matches (feed)) continue;
			if (page.entries.size () == 10)
			{
				page.next = page.entries.back ().first.name;
				break;
			}
			page.entries.emplace_back (AddressBookEntry { name, std::string (label), false }, feed);
		}
		return page;
	}

	AddressBook::Page AddressBook::Search (
		std::string_view prefix, char source, uint64_t revision, std::string_view after)
	{
		if ((source != 'a' && source != 'f' && source != 'u') || prefix.size () > 255 || after.size () > 255
			|| (!revision && !after.empty ()))
			return { };
		const auto key = NormalizeHostName (prefix);
		if (!after.empty () && !after.starts_with (key)) return { };
		std::lock_guard lock (m_AddressBookMutex);
		if (revision && revision != m_SearchRevision) return Page::Stale ();
		// A scan cursor may be a skipped row of another origin.
		// It must still be a real key of this exact generation.
		if (!after.empty () && !m_Addresses.contains (after)) return { };
		if (!EnsureRevisionLocked (revision)) return { };
		Page page;
		page.revision = m_SearchRevision;
		auto it = after.empty () ? m_Addresses.lower_bound (key) : m_Addresses.upper_bound (after);
		size_t scanned = 0;
		for (; it != m_Addresses.end () && it->first.starts_with (key); ++it)
		{
			if (scanned++ == 256 || page.entries.size () == 10)
			{
				page.next = std::prev (it)->first;
				break;
			}
			const auto & [name, address] = *it;
			const bool feed = m_AddressSources.contains (name);
			if ((source == 'f' && !feed) || (source == 'u' && feed) || !address || !address->IsValid ()) continue;
			page.entries.emplace_back (AddressBookEntry { name, address->ToBase32 (), !address->IsIdentHash () }, feed);
		}
		return page;
	}

	bool AddressBook::PublicFallbackLocked (std::string_view name) const
	{
		return m_Addresses.contains (name)
			|| (name.starts_with ("www.") && !m_Private->contains (name.substr (4))
				&& m_Addresses.contains (name.substr (4)));
	}

	bool AddressBook::PrivateRevisionLocked (uint64_t revision)
	{
		if (!m_Storage || !m_Private || !EnsureRevisionLocked (0)) return false;
		if (revision) return revision == m_PrivateRevision && m_PrivatePublicRevision == m_SearchRevision;
		if (!m_PrivateRevision || m_PrivatePublicRevision != m_SearchRevision)
		{
			uint64_t fresh = 0;
			if (RAND_bytes (reinterpret_cast<unsigned char *> (&fresh), sizeof (fresh)) != 1 || !fresh) return false;
			m_PrivateRevision = fresh;
			m_PrivatePublicRevision = m_SearchRevision;
		}
		return true;
	}

	AddressBook::Page AddressBook::SearchPrivate (std::string_view prefix, uint64_t revision, std::string_view after)
	{
		if (prefix.size () > 67 || after.size () > 67 || (!revision && !after.empty ())) return { };
		const auto key = NormalizeHostName (prefix);
		std::lock_guard lock (m_AddressBookMutex);
		if (m_Storage && m_Private && revision
			&& (revision != m_PrivateRevision || m_PrivatePublicRevision != m_SearchRevision))
			return Page::Stale ();
		if (!PrivateRevisionLocked (revision)
			|| (!after.empty () && (!after.starts_with (key) || !m_Private->contains (after))))
			return { };
		Page page;
		page.revision = m_PrivateRevision;
		auto it = after.empty () ? m_Private->lower_bound (key) : m_Private->upper_bound (after);
		for (; it != m_Private->end () && it->first.starts_with (key); ++it)
		{
			if (page.entries.size () == 10)
			{
				page.next = std::prev (it)->first;
				break;
			}
			page.entries.emplace_back (AddressBookEntry { it->first, it->second->GetIdentHash ().ToBase32 (), false },
				PublicFallbackLocked (it->first));
		}
		return page;
	}

	bool AddressBook::PutPrivate (
		std::string_view name, std::string_view destination, uint64_t revision, bool allowShadow)
	{
		if (!revision || !ReviewedName (name)) return false;
		auto identity = ReviewedIdentity (destination);
		if (!identity) return false;
		const auto key = NormalizeHostName (name);
		std::lock_guard lock (m_AddressBookMutex);
		if (!PrivateRevisionLocked (revision) || m_Private->contains (key) || IsDeletedHostLocked (key)
			|| (PublicFallbackLocked (key) && !allowShadow))
			return false;
		auto next = *m_Private;
		next.emplace (key, std::move (identity));
		if (!m_Storage->SavePrivate (next)) return false;
		m_Private->swap (next);
		m_PrivateRevision = 0;
		return true;
	}

	bool AddressBook::RemovePrivate (std::string_view name, uint64_t revision, bool revealPublic)
	{
		if (!revision || !ReviewedName (name)) return false;
		const auto key = NormalizeHostName (name);
		std::lock_guard lock (m_AddressBookMutex);
		if (!PrivateRevisionLocked (revision) || !m_Private->contains (key)
			|| (PublicFallbackLocked (key) && !revealPublic))
			return false;
		auto next = *m_Private;
		next.erase (key);
		if (!m_Storage->SavePrivate (next)) return false;
		m_Private->swap (next);
		m_PrivateRevision = 0;
		return true;
	}

	void AddressBook::ExpirePlansLocked ()
	{
		const auto now = std::chrono::steady_clock::now ();
		std::erase_if (m_HostsPlans, [now] (const auto & item) { return item.second.deadline <= now; });
	}

	bool AddressBook::AdmitPlanLocked (std::string_view owner)
	{
		ExpirePlansLocked ();
		return m_Storage && !owner.empty () && owner.size () <= 64 && m_HostsPlans.size () < 8
			&& std::count_if (
				   m_HostsPlans.begin (), m_HostsPlans.end (),
				   [owner] (const auto & item) { return item.second.owner == owner; })
			< 2;
	}

	AddressBook::HostsReview AddressBook::PublishPlanLocked (HostsPlan && plan, HostsReview review)
	{
		std::array<unsigned char, 16> random { };
		if (RAND_bytes (random.data (), static_cast<int> (random.size ())) != 1) return { };
		constexpr std::string_view hex = "0123456789abcdef";
		for (auto byte : random)
		{
			review.ticket.push_back (hex[byte >> 4]);
			review.ticket.push_back (hex[byte & 15]);
		}
		plan.deadline = std::chrono::steady_clock::now () + std::chrono::seconds (120);
		if (!m_HostsPlans.emplace (review.ticket, std::move (plan)).second) return { };
		return review;
	}

	AddressBook::HostsReview AddressBook::PreviewHosts (std::string_view owner, std::string_view text)
	{
		std::lock_guard lock (m_AddressBookMutex);
		return PreviewHostsLocked (owner, text);
	}

	AddressBook::HostsUpload::~HostsUpload ()
	{
		if (!input.empty ()) OPENSSL_cleanse (input.data (), input.size ());
	}

	AddressBook::HostsReview AddressBook::BeginHosts (std::string_view owner, size_t size)
	{
		if (!size || size > 256 * 1024) return { };
		std::lock_guard lock (m_AddressBookMutex);
		if (!AdmitPlanLocked (owner)) return { };
		HostsPlan plan;
		plan.owner = owner;
		plan.upload = std::make_unique<HostsUpload> ();
		plan.upload->input.resize (size);
		return PublishPlanLocked (std::move (plan), { });
	}

	AddressBook::HostsReview AddressBook::AppendHosts (
		std::string_view owner, std::string_view ticket, size_t offset, std::string_view part)
	{
		if (owner.empty () || owner.size () > 64 || ticket.size () != 32 || part.empty () || part.size () > 448)
			return { };
		std::lock_guard lock (m_AddressBookMutex);
		ExpirePlansLocked ();
		auto found = m_HostsPlans.find (ticket);
		if (found == m_HostsPlans.end () || found->second.owner != owner || !found->second.upload
			|| found->second.offset != offset)
			return { };
		auto & plan = found->second;
		auto & input = plan.upload->input;
		if (part.size () != std::min<size_t> (448, input.size () - offset)) return { };
		std::memcpy (input.data () + offset, part.data (), part.size ());
		plan.offset += part.size ();
		if (plan.offset < input.size ())
		{
			HostsReview progress;
			progress.ticket = ticket;
			progress.bytes = plan.offset;
			return progress;
		}
		auto node = m_HostsPlans.extract (found);
		const auto & bytes = node.mapped ().upload->input;
		return PreviewHostsLocked (owner, { bytes.data (), bytes.size () });
	}

	AddressBook::HostsReview AddressBook::PreviewHostsLocked (std::string_view owner, std::string_view text)
	{
		if (text.empty () || text.size () > 256 * 1024 || text.find ('\0') != text.npos) return { };
		if (!AdmitPlanLocked (owner) || !EnsureRevisionLocked (0)) return { };
		HostsPlan plan;
		plan.owner = owner;
		plan.revision = m_SearchRevision;
		HostsReview review;
		review.bytes = text.size ();
		size_t lines = 0, records = 0;
		while (!text.empty ())
		{
			const auto end = text.find ('\n');
			auto line = text.substr (0, end);
			text.remove_prefix (end == text.npos ? text.size () : end + 1);
			if (line.ends_with ('\r') && end != text.npos) line.remove_suffix (1);
			if (++lines > 2048 || line.size () > 1024 || line.find ('\r') != line.npos || line.find ("#!") != line.npos)
				return { };
			if (line.empty () || line.starts_with ('#')) continue;
			const auto split = line.find ('=');
			if (++records > 512 || split == line.npos || !ReviewedName (line.substr (0, split))) return { };
			auto identity = ReviewedIdentity (line.substr (split + 1));
			if (!identity) return { };
			const auto key = NormalizeHostName (line.substr (0, split));
			if (IsDeletedHostLocked (key))
			{
				++review.blocked;
				continue;
			}
			const auto prior = m_Addresses.find (key);
			if (prior != m_Addresses.end ())
			{
				if (prior->second && prior->second->References (identity->GetIdentHash ()))
					++review.duplicates;
				else
					++review.conflicts;
				continue;
			}
			// Java's single-file importer keeps the last value.
			// Never apply that rule to an existing public name.
			auto [it, added] = plan.additions.try_emplace (key, identity);
			if (!added)
			{
				if (it->second->GetIdentHash () == identity->GetIdentHash ())
					++review.duplicates;
				else
					++review.conflicts;
				it->second = std::move (identity);
			}
		}
		if (!records) return { };
		review.records = plan.additions.size ();
		return PublishPlanLocked (std::move (plan), std::move (review));
	}

	bool AddressBook::CommitHosts (std::string_view owner, std::string_view ticket)
	{
		if (ticket.size () != 32 || owner.empty () || owner.size () > 64) return false;
		std::lock_guard lock (m_AddressBookMutex);
		ExpirePlansLocked ();
		const auto found = m_HostsPlans.find (ticket);
		if (found == m_HostsPlans.end () || found->second.owner != owner || !found->second.revision) return false;
		auto node = m_HostsPlans.extract (found);
		const auto & plan = node.mapped ();
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed () || m_SearchRevision != plan.revision) return false;
		if (plan.additions.empty ()) return true;
		auto next = m_Addresses;
		for (const auto & [name, identity] : plan.additions)
			if (IsDeletedHostLocked (name) || m_AddressSources.contains (name)
				|| !next.emplace (name, std::make_shared<Address> (identity->GetIdentHash ())).second)
				return false;
		// Content-addressed staging may leave an unreferenced file.
		// Never remove it after an ambiguous storage acknowledgment.
		for (const auto & [name, identity] : plan.additions)
			if (!m_Storage->StoreIdentity (identity)) return false;
		if (!m_Storage->SaveImport (next)) return false;
		m_Addresses.swap (next);
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		m_IsLoaded = true;
		PruneAndPersistMergeConflictsLocked ();
		return true;
	}

	AddressBook::HostsReview AddressBook::PreviewExport (
		std::string_view owner, std::string_view prefix, char source, bool alternatives)
	{
		if (prefix.size () > 255 || (source != 'a' && source != 'u' && source != 'f')) return { };
		std::unique_lock single (m_ExportMutex, std::try_to_lock);
		if (!single.owns_lock ()) return { };
		std::vector<std::pair<std::string, i2p::data::IdentHash>> selected;
		HostsReview review;
		uint64_t revision;
		{
			std::lock_guard lock (m_AddressBookMutex);
			if (!AdmitPlanLocked (owner) || !EnsureRevisionLocked (0)) return { };
			revision = m_SearchRevision;
			const auto key = NormalizeHostName (prefix);
			for (auto it = m_Addresses.lower_bound (key); it != m_Addresses.end () && it->first.starts_with (key); ++it)
			{
				const auto & [name, address] = *it;
				const bool feed = m_AddressSources.contains (name);
				if ((source == 'u' && feed) || (source == 'f' && !feed)) continue;
				if (selected.size () + review.missing >= 2048) return { };
				if (!address || !address->IsIdentHash () || !ReviewedName (name))
				{
					++review.missing;
					continue;
				}
				if (alternatives)
				{
					if (selected.size () + review.missing + address->alternatives.size () >= 2048) return { };
					for (auto alt = address->alternatives.rbegin (); alt != address->alternatives.rend (); ++alt)
						selected.emplace_back (name, *alt);
				}
				selected.emplace_back (name, address->identHash);
			}
		}
		HostsPlan plan;
		plan.owner = owner;
		// Release the registry between identity reads. A changed
		// index rejects the entire preparation. Once published,
		// chunks use only the immutable bytes the operator reviewed.
		for (const auto & [name, hash] : selected)
		{
			std::shared_ptr<const i2p::data::IdentityEx> identity;
			{
				std::lock_guard lock (m_AddressBookMutex);
				if (!m_Storage || m_SearchRevision != revision) return { };
				identity = m_Storage->GetAddress (hash);
			}
			if (!identity || identity->GetIdentHash () != hash || identity->IsRSA ()
				|| identity->GetFullLen () < MIN_IDENTITY_LENGTH || identity->GetFullLen () > MAX_IDENTITY_LENGTH)
			{
				++review.missing;
				continue;
			}
			const auto text = identity->ToBase64 ();
			if (!IsValidDestinationLength (text)
				|| plan.snapshot.size () + name.size () + text.size () + 2 > 1024 * 1024)
				return { };
			plan.snapshot.append (name).append ("=").append (text).push_back ('\n');
			++review.records;
		}
		review.bytes = plan.snapshot.size ();
		std::lock_guard lock (m_AddressBookMutex);
		if (m_SearchRevision != revision || !AdmitPlanLocked (owner)) return { };
		return PublishPlanLocked (std::move (plan), std::move (review));
	}

	std::optional<std::string> AddressBook::ReadExport (std::string_view owner, std::string_view ticket, size_t offset)
	{
		if (ticket.size () != 32 || owner.empty () || owner.size () > 64) return { };
		std::lock_guard lock (m_AddressBookMutex);
		ExpirePlansLocked ();
		auto found = m_HostsPlans.find (ticket);
		if (found == m_HostsPlans.end () || found->second.owner != owner || found->second.upload
			|| found->second.revision || found->second.offset != offset)
			return { };
		auto & plan = found->second;
		auto result = plan.snapshot.substr (offset, 4096);
		plan.offset += result.size ();
		if (plan.offset == plan.snapshot.size ()) m_HostsPlans.erase (found);
		return result;
	}

	bool AddressBook::CancelHosts (std::string_view owner, std::string_view ticket)
	{
		if (ticket.size () != 32 || owner.empty () || owner.size () > 64) return false;
		std::lock_guard lock (m_AddressBookMutex);
		ExpirePlansLocked ();
		auto found = m_HostsPlans.find (ticket);
		if (found == m_HostsPlans.end () || found->second.owner != owner) return false;
		m_HostsPlans.erase (found);
		return true;
	}

	std::vector<AddressBookEntry> AddressBook::GetEntries (size_t limit)
	{
		if (!limit) limit = 200;
		limit = std::min<size_t> (limit, 1000);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		std::vector<AddressBookEntry> entries;
		entries.reserve (std::min (limit, m_Addresses.size ()));
		for (const auto & [name, address] : m_Addresses)
		{
			if (entries.size () >= limit) break;
			if (!address || !address->IsValid ()) continue;
			AddressBookEntry entry;
			entry.name = name;
			entry.destination = address->ToBase32 ();
			entry.blinded = !address->IsIdentHash ();
			if (!entry.destination.empty ()) entries.push_back (std::move (entry));
		}
		return entries;
	}

	std::vector<AddressBookEntry> AddressBook::GetDestinations (std::string_view name, size_t offset, size_t limit)
	{
		std::vector<AddressBookEntry> rows;
		if (!IsValidHostName (name) || !limit) return rows;
		std::lock_guard lock (m_AddressBookMutex);
		auto it = m_Addresses.find (NormalizeHostName (name));
		if (it == m_Addresses.end () || !it->second || !it->second->IsIdentHash ()) return rows;
		const auto & address = *it->second;
		while (offset <= address.alternatives.size () && rows.size () < limit)
		{
			const auto & hash = offset ? address.alternatives[offset - 1] : address.identHash;
			rows.push_back ({ it->first, hash.ToBase32 (), false });
			++offset;
		}
		return rows;
	}

	AddressBookConflictPage AddressBook::GetConflicts (size_t limit)
	{
		if (!limit) limit = MAX_MERGE_CONFLICTS;
		limit = std::min<size_t> (limit, MAX_MERGE_CONFLICTS);
		AddressBookConflictPage page;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		if (!EnsureRevisionLocked (0)) return { };
		page.revision = m_SearchRevision;
		std::vector<AddressBookConflict> rows;
		rows.reserve (std::min (limit, m_MergeConflicts.size ()));
		for (const auto & [key, record] : m_MergeConflicts)
		{
			AddressBookConflict row;
			row.name = key.first;
			row.offered = key.second.ToBase32 ();
			auto current = m_Addresses.find (key.first);
			if (current != m_Addresses.end () && current->second && current->second->IsIdentHash ())
				row.current = current->second->identHash.ToBase32 ();
			row.offeredSource = record.source;
			auto origin = m_AddressSources.find (key.first);
			if (origin != m_AddressSources.end ()) row.currentSource = SanitizeMergeSource (origin->second);
			rows.push_back (std::move (row));
		}
		std::sort (rows.begin (), rows.end (),
			[] (const auto & a, const auto & b)
			{
				if (a.name != b.name) return a.name < b.name;
				return a.offered < b.offered;
			});
		if (rows.size () > limit)
		{
			page.truncated = true;
			rows.resize (limit);
		}
		page.entries = std::move (rows);
		return page;
	}

	AddressBookMutationResult AddressBook::ResolveConflict (
		std::string_view name, std::string_view offered, uint64_t revision, bool adopt)
	{
		using Result = AddressBookMutationResult;
		if (!IsValidHostName (name)) return Result::InvalidName;
		if (offered.size () != B32_HASH_LABEL_LENGTH) return Result::NotFound;
		const Address offeredAddress (offered);
		if (!offeredAddress.IsIdentHash () || offeredAddress.ToBase32 () != offered) return Result::NotFound;
		const auto keyName = NormalizeHostName (name);
		const auto offeredHash = offeredAddress.identHash;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		if (!m_Storage || !revision || revision != m_SearchRevision) return Result::Unavailable;
		const std::pair<std::string, i2p::data::IdentHash> key { keyName, offeredHash };
		auto conflict = m_MergeConflicts.find (key);
		if (conflict == m_MergeConflicts.end ()) return Result::NotFound;
		auto identity = HostLine::Decode (conflict->second.destination);
		if (!identity || identity->GetIdentHash () != offeredHash) return Result::NotFound;
		if (!adopt)
		{
			auto previous = std::move (conflict->second);
			m_MergeConflicts.erase (conflict);
			if (!SaveMergeConflictsLocked ())
			{
				m_MergeConflicts.emplace (key, std::move (previous));
				return Result::Unavailable;
			}
			m_SearchRevision = 0;
			m_NegativeCache.Clear ();
			return Result::Ok;
		}
		auto binding = m_Addresses.find (keyName);
		if (binding == m_Addresses.end () || !binding->second || binding->second->References (offeredHash))
			return Result::NotFound;
		const auto outcome = AddAddressCheckedLocked (keyName, identity, true, revision);
		if (outcome != AddressAddResult::Ok)
		{
			switch (outcome)
			{
			case AddressAddResult::InvalidName: return Result::InvalidName;
			case AddressAddResult::InvalidDestination: return Result::InvalidDestination;
			case AddressAddResult::Exists: return Result::Exists;
			case AddressAddResult::Unavailable: return Result::Unavailable;
			case AddressAddResult::Ok: break;
			}
		}
		m_MergeConflicts.erase (key);
		PruneMergeConflictsLocked ();
		if (!SaveMergeConflictsLocked ())
			LogPrint (eLogWarning, "Addressbook: Could not persist resolved merge conflict");
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		return Result::Ok;
	}

	AddressBookMutationResult AddressBook::SelectPrimary (
		std::string_view name, std::string_view current, std::string_view choice)
	{
		return ChangeAlternative (name, current, choice, true);
	}

	AddressBookMutationResult AddressBook::RemoveAlternative (
		std::string_view name, std::string_view current, std::string_view choice)
	{
		return ChangeAlternative (name, current, choice, false);
	}

	AddressBookMutationResult AddressBook::ChangeAlternative (
		std::string_view name, std::string_view current, std::string_view choice, bool select)
	{
		using Result = AddressBookMutationResult;
		if (!IsValidHostName (name)) return Result::InvalidName;
		std::lock_guard lock (m_AddressBookMutex);
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed ()) return Result::Unavailable;
		auto it = m_Addresses.find (NormalizeHostName (name));
		if (it == m_Addresses.end () || !it->second || !it->second->IsIdentHash ()) return Result::NotFound;
		if (current != it->second->identHash.ToBase32 ()) return Result::Exists;
		auto replacement = std::make_shared<Address> (*it->second);
		auto pos = std::ranges::find_if (
			replacement->alternatives, [choice] (const auto & hash) { return hash.ToBase32 () == choice; });
		if (pos == replacement->alternatives.end ()) return Result::NotFound;
		if (select)
		{
			std::swap (replacement->identHash, *pos);
			// Properties were verified for the former primary destination;
			// never attach them to a different primary identity.
			replacement->properties.clear ();
		}
		else
			replacement->alternatives.erase (pos);
		auto next = m_Addresses;
		next[it->first] = std::move (replacement);
		auto origins = m_AddressSources;
		origins.erase (it->first);
		if (!CommitPublicLocked (next, std::move (origins), m_DeletedHosts)) return Result::Unavailable;
		PruneAndPersistMergeConflictsLocked ();
		return Result::Ok;
	}

	std::vector<std::string> AddressBook::GetDeletedHosts (size_t limit)
	{
		if (!limit) limit = 200;
		limit = std::min<size_t> (limit, 1000);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		std::vector<std::string> result;
		result.reserve (std::min (limit, m_DeletedHosts.size ()));
		for (const auto & pattern : m_DeletedHosts)
		{
			if (result.size () >= limit) break;
			result.push_back (pattern);
		}
		return result;
	}

	AddressBookMutationResult AddressBook::BlockAddress (std::string_view name)
	{
		auto cleaned = boost::algorithm::trim_copy (std::string (name));
		if (cleaned.empty () || cleaned.size () > 255) return AddressBookMutationResult::InvalidName;
		auto key = NormalizeHostName (cleaned);
		if (!IsValidDeletedPattern (key)) return AddressBookMutationResult::InvalidName;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed ()) return AddressBookMutationResult::Unavailable;
		if (std::find (m_DeletedHosts.begin (), m_DeletedHosts.end (), key) != m_DeletedHosts.end ())
			return AddressBookMutationResult::Ok;
		// A wildcard may already cover this name. Record the exact pattern
		// too so the blocked list can unblock this specific name without
		// deleting the wildcard.
		if (m_DeletedHosts.size () >= 256) return AddressBookMutationResult::Unavailable;
		m_DeletedHosts.push_back (key);
		if (!SaveDeletedHostsLocked ())
		{
			m_DeletedHosts.pop_back ();
			return AddressBookMutationResult::Unavailable;
		}
		LogPrint (eLogInfo, "Addressbook: Blocked a host pattern");
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		PruneAndPersistMergeConflictsLocked ();
		return AddressBookMutationResult::Ok;
	}

	AddressBookMutationResult AddressBook::UnblockAddress (std::string_view name)
	{
		auto cleaned = boost::algorithm::trim_copy (std::string (name));
		if (cleaned.empty () || cleaned.size () > 255) return AddressBookMutationResult::InvalidName;
		auto key = NormalizeHostName (cleaned);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed ()) return AddressBookMutationResult::Unavailable;
		auto before = m_DeletedHosts;
		auto it = std::find (m_DeletedHosts.begin (), m_DeletedHosts.end (), key);
		if (it == m_DeletedHosts.end ()) return AddressBookMutationResult::NotFound;
		m_DeletedHosts.erase (it);
		if (!SaveDeletedHostsLocked ())
		{
			m_DeletedHosts = std::move (before);
			return AddressBookMutationResult::Unavailable;
		}
		LogPrint (eLogInfo, "Addressbook: Unblocked a host pattern");
		m_SearchRevision = 0;
		m_NegativeCache.Clear ();
		PruneAndPersistMergeConflictsLocked ();
		return AddressBookMutationResult::Ok;
	}

	AddressAddResult AddressBook::AddAddressChecked (
		std::string_view name, std::string_view destination, bool replace, uint64_t revision)
	{
		if (!IsValidHostName (name)) return AddressAddResult::InvalidName;
		// Java bounds the base64 destination string before decoding it. The
		// value is an identity, so a rejection logs the length, never the
		// value.
		if (!IsValidDestinationLength (destination))
		{
			LogPrint (eLogWarning, "Addressbook: Rejected destination of length ", destination.size (),
				" (expected ", MIN_DESTINATION_BASE64_LENGTH, "..", MAX_DESTINATION_BASE64_LENGTH, ")");
			return AddressAddResult::InvalidDestination;
		}
		auto identity = HostLine::Decode (destination);
		if (!identity)
		{
			LogPrint (eLogWarning, "Addressbook: Rejected a noncanonical destination");
			return AddressAddResult::InvalidDestination;
		}
		const auto key = NormalizeHostName (name);
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		const auto result = AddAddressCheckedLocked (key, identity, replace, revision);
		if (result == AddressAddResult::Ok) PruneAndPersistMergeConflictsLocked ();
		return result;
	}

	AddressAddResult AddressBook::AddAddressCheckedLocked (const std::string & key,
		const std::shared_ptr<const i2p::data::IdentityEx> & identity, bool replace, uint64_t revision)
	{
		if (!identity) return AddressAddResult::InvalidDestination;
		if (!m_IsEnabled || !m_Storage || m_Storage->PublicWriteUnconfirmed ()) return AddressAddResult::Unavailable;
		if (revision && (revision != m_SearchRevision || !replace || !m_Addresses.contains (key)))
			return AddressAddResult::Unavailable;
		const auto hash = identity->GetIdentHash ();
		const auto it = m_Addresses.find (key);
		const auto previous = it != m_Addresses.end () ? it->second : nullptr;
		auto deleted = m_DeletedHosts;
		std::erase_if (deleted, [&key] (const auto & pattern) { return MatchesDeletedPattern (pattern, key); });
		if (previous)
		{
			if (previous->IsIdentHash () && previous->identHash == hash)
			{
				if (deleted != m_DeletedHosts)
				{
					if (!m_Storage->SaveDeletedHosts (deleted)) return AddressAddResult::Unavailable;
					m_DeletedHosts.swap (deleted);
					m_SearchRevision = 0;
				}
				return AddressAddResult::Ok;
			}
			if (!replace || !previous->alternatives.empty ()) return AddressAddResult::Exists;
		}

		auto next = m_Addresses;
		auto origins = m_AddressSources;
		next[key] = std::make_shared<Address> (hash);
		origins.erase (key);
		const bool existed = static_cast<bool> (m_Storage->GetAddress (hash));
		if (!m_Storage->StoreIdentity (identity)) return AddressAddResult::Unavailable;
		if (!CommitPublicLocked (next, std::move (origins), std::move (deleted)))
		{
			if (!existed) RetireIdentityLocked (hash);
			return AddressAddResult::Unavailable;
		}
		if (previous && previous->IsIdentHash ()) RetireIdentityLocked (previous->identHash);
		LogPrint (eLogInfo, "Addressbook: Stored a local binding");
		return AddressAddResult::Ok;
	}

	AddressBookMutationResult AddressBook::AddAddress (
		std::string_view name, std::string_view destination, bool replace)
	{
		switch (AddAddressChecked (name, destination, replace))
		{
		case AddressAddResult::Ok: return AddressBookMutationResult::Ok;
		case AddressAddResult::InvalidName: return AddressBookMutationResult::InvalidName;
		case AddressAddResult::InvalidDestination: return AddressBookMutationResult::InvalidDestination;
		case AddressAddResult::Exists: return AddressBookMutationResult::Exists;
		case AddressAddResult::Unavailable: return AddressBookMutationResult::Unavailable;
		}
		return AddressBookMutationResult::Unavailable;
	}

	size_t AddressBook::GetNegativeCacheSize () const
	{
		return m_NegativeCache.Size (i2p::util::GetMonotonicSeconds ());
	}

	AddressBookMutationResult AddressBook::RemoveAddress (std::string_view name)
	{
		// Removal must also work for blinded (.b33.i2p) entries that were
		// learned from subscriptions and therefore are not valid ADD targets.
		if (name.empty () || name.size () > 255) return AddressBookMutationResult::InvalidName;
		const auto key = NormalizeHostName (name);
		if (!IsValidDeletedPattern (key) || key.find ('*') != key.npos) return AddressBookMutationResult::InvalidName;
		std::lock_guard<std::mutex> l (m_AddressBookMutex);
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed ()) return AddressBookMutationResult::Unavailable;
		auto it = m_Addresses.find (key);
		if (it == m_Addresses.end ()) return AddressBookMutationResult::NotFound;
		auto previous = it->second;
		if (previous && !previous->alternatives.empty ()) return AddressBookMutationResult::Exists;
		auto deleted = m_DeletedHosts;
		if (!IsDeletedHostLocked (key))
		{
			if (deleted.size () >= 256) return AddressBookMutationResult::Unavailable;
			deleted.push_back (key);
		}
		auto next = m_Addresses;
		auto origins = m_AddressSources;
		next.erase (key);
		origins.erase (key);
		if (!CommitPublicLocked (next, std::move (origins), std::move (deleted)))
			return AddressBookMutationResult::Unavailable;
		if (previous && previous->IsIdentHash ()) RetireIdentityLocked (previous->identHash);
		PruneAndPersistMergeConflictsLocked ();
		LogPrint (eLogInfo, "Addressbook: Removed a binding");
		return AddressBookMutationResult::Ok;
	}

	std::shared_ptr<const i2p::data::IdentityEx> AddressBook::GetFullAddress (const std::string & address)
	{
		auto addr = GetAddress (address);
		if (!addr || !addr->IsIdentHash ()) return nullptr;
		std::shared_ptr<AddressBookStorage> storage;
		{
			std::lock_guard lock (m_AddressBookMutex);
			storage = m_Storage;
		}
		return storage ? storage->GetAddress (addr->identHash) : nullptr;
	}

	void AddressBook::LoadHosts ()
	{
		if (!m_Storage) return;
		m_NegativeCache.Clear ();
		m_SearchRevision = 0;
		m_Addresses.clear ();
		const int indexed = m_Storage->Load (m_Addresses);
		if (indexed < -1 || !LoadDeletedHosts () || !LoadAddressSources ())
		{
			// A damaged authority file must not cause a fallback import,
			// subscription fetch or shutdown rewrite of the index.
			LogPrint (eLogError, "Addressbook: Invalid index or policy, manual recovery required");
			m_IsEnabled = false;
			m_IsLoaded = false;
			std::lock_guard lock (m_AddressBookMutex);
			m_Storage.reset ();
			m_SearchRevision = 0;
			m_Private.reset ();
			m_DeletedHosts.clear ();
			m_AddressSources.clear ();
			m_MergeConflicts.clear ();
			m_Addresses.clear ();
			return;
		}
		if (indexed >= 0)
		{
			// An existing empty index is authoritative: the last entry was
			// explicitly removed and must not be resurrected from hosts.txt.
			LoadAddressProperties ();
			m_IsLoaded = true;
			LoadMergeConflicts ();
			return;
		}

		// No authoritative index exists yet. Prune malformed/duplicate #prop
		// rows while keeping all valid property rows and the current origin
		// policy; without a binding index we cannot call valid rows obsolete
		// yet. Do not create an entry-sources file when none exists.
		AddressBookStorage::AddressProperties persistedProperties;
		if (m_Storage->LoadAddressProperties (persistedProperties))
		{
			if (!persistedProperties.empty () || m_Storage->AddressPropertiesRequireRewrite ())
			{
				if (!m_Storage->SaveAddressProperties (persistedProperties))
					LogPrint (eLogWarning, "Addressbook: Could not prune stored entry properties before fallback");
			}
		}
		else
			LogPrint (eLogWarning, "Addressbook: Stored entry properties unavailable; ignoring them");

		// The fallback must have a complete, bounded regular snapshot too.
		const auto fallback = i2p::fs::DataDirPath ("hosts.txt");
		const auto fallbackType = i2p::fs::StorageEntryType (fallback);
		if (fallbackType != fs_lib::file_type::not_found)
		{
			std::string contents;
			if (fallbackType != fs_lib::file_type::regular || !ReadRegularSnapshot (fallback, MAX_LOCAL_HOSTS, contents)
				|| !LoadHostsFromStream (std::istringstream (std::move (contents)), false))
				LogPrint (eLogWarning, "Addressbook: Could not import the local hosts file");
		}
		if (indexed < 0 && m_IsLoaded && !persistedProperties.empty ())
		{
			// A plain fallback hosts.txt line commits without properties and
			// must not erase valid sidecar metadata for the same signed
			// binding; restore it when the imported binding has none.
			bool restored = false;
			{
				std::lock_guard<std::mutex> l (m_AddressBookMutex);
				for (const auto & [key, properties] : persistedProperties)
				{
					auto it = m_Addresses.find (key.first);
					if (it == m_Addresses.end () || !it->second || !it->second->IsIdentHash ()
						|| it->second->identHash != key.second || !it->second->properties.empty ())
						continue;
					auto updated = std::make_shared<Address> (*it->second);
					updated->properties = properties;
					it->second = std::move (updated);
					restored = true;
				}
			}
			if (restored && !m_Storage->SaveAddressProperties (CollectAddressProperties (m_Addresses)))
				LogPrint (eLogWarning, "Addressbook: Could not persist restored entry properties");
		}
		if (m_IsLoaded)
			LoadMergeConflicts ();
		else
		{
			std::lock_guard<std::mutex> l (m_AddressBookMutex);
			m_MergeConflicts.clear ();
		}

		// reset eTags, because we don’t know how old hosts.txt is or can't
		// load addressbook
		m_Storage->ResetEtags ();
	}

	void AddressBook::ExpireHostActionsLocked (uint64_t now)
	{
		std::erase_if (m_PendingActions,
			[now] (const auto & item) { return item.second.review.expires <= now || item.second.issued > now + 300; });
		std::erase_if (m_ReviewedActions, [now] (const auto & item) { return item.second <= now; });
	}

	bool AddressBook::MatchHostActionLocked (
		const VerifiedHostAction & action, std::vector<std::string> & removals) const
	{
		const auto & row = action.review;
		const auto & hash = action.identity->GetIdentHash ();
		auto matches = [&] (const auto & name, const auto & expected)
		{
			auto it = m_Addresses.find (name);
			return it != m_Addresses.end () && it->second && it->second->IsIdentHash ()
				&& it->second->identHash == expected;
		};
		const bool vacant = !m_Addresses.contains (row.name) && !IsDeletedHostLocked (row.name);
		switch (row.action)
		{
		case HostActionType::Add: return vacant;
		case HostActionType::Update: return action.wasPresent ? matches (row.name, hash) : vacant;
		case HostActionType::AddDestination:
		case HostActionType::ChangeDestination:
		{
			if (!action.previous || !matches (row.name, action.previous->GetIdentHash ())) return false;
			const auto & address = *m_Addresses.at (row.name);
			return !address.References (hash)
				&& (row.action == HostActionType::ChangeDestination
					|| address.alternatives.size () < Address::MaxAlternatives);
		}
		case HostActionType::AddSubdomain:
			return vacant && row.name.ends_with ("." + row.previousName) && action.previous
				&& matches (row.previousName, action.previous->GetIdentHash ());
		case HostActionType::ChangeName: removals.push_back (row.previousName); [[fallthrough]];
		case HostActionType::AddName: return vacant && matches (row.previousName, hash);
		case HostActionType::Remove:
			removals.push_back (row.name);
			return matches (row.name, hash) && m_Addresses.at (row.name)->alternatives.empty ();
		case HostActionType::RemoveAll:
			if (!row.name.empty () && !matches (row.name, hash)) return false;
			for (const auto & [name, address] : m_Addresses)
				if (address && address->References (hash))
				{
					if (!address->alternatives.empty () || removals.size () >= 64) return false;
					removals.push_back (name);
				}
			return !removals.empty ();
		}
		return false;
	}

	void AddressBook::StageHostActionLocked (std::string_view line)
	{
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		ExpireHostActionsLocked (now);
		if (m_PendingActions.size () >= MAX_SIGNED_ACTIONS || m_ReviewedActions.size () >= 1024) return;
		HostLine parsed;
		if (!parsed.Parse (line) || !parsed.ValidateActionProperties ()) return;
		VerifiedHostAction action;
		auto & row = action.review;
		const auto verb = parsed.Get ("action");
		if (verb.empty ())
			row.action = HostActionType::Add;
		else if (verb == "update")
			row.action = HostActionType::Update;
		else if (verb == "adddest")
			row.action = HostActionType::AddDestination;
		else if (verb == "addname")
			row.action = HostActionType::AddName;
		else if (verb == "addsubdomain")
			row.action = HostActionType::AddSubdomain;
		else if (verb == "changedest")
			row.action = HostActionType::ChangeDestination;
		else if (verb == "changename")
			row.action = HostActionType::ChangeName;
		else if (verb == "remove")
			row.action = HostActionType::Remove;
		else if (verb == "removeall")
			row.action = HostActionType::RemoveAll;
		else
			return;
		const bool remove = row.action == HostActionType::Remove || row.action == HostActionType::RemoveAll;
		const bool rotate = row.action == HostActionType::ChangeDestination
			|| row.action == HostActionType::AddDestination || row.action == HostActionType::AddSubdomain;
		const bool alias = row.action == HostActionType::AddName || row.action == HostActionType::ChangeName
			|| row.action == HostActionType::AddSubdomain;
		if (remove == parsed.hasPrefix || rotate != !parsed.Get ("olddest").empty ()
			|| rotate != !parsed.Get ("oldsig").empty () || alias != !parsed.Get ("oldname").empty ())
			return;
		auto date = [] (std::string_view value, uint64_t & number)
		{
			if (value.empty () || value.size () > 12) return false;
			auto end = value.data () + value.size ();
			const auto result = std::from_chars (value.data (), end, number);
			return result.ec == std::errc { } && result.ptr == end;
		};
		if (!date (parsed.Get ("date"), action.issued) || action.issued > now + 300) return;
		row.expires = action.issued + SIGNED_LIFETIME;
		if (const auto expiry = parsed.Get ("expires"); !expiry.empty ())
		{
			uint64_t end = 0;
			if (!date (expiry, end) || end <= action.issued) return;
			row.expires = std::min (row.expires, end);
		}
		if (row.expires <= now) return;
		if ((!parsed.name.empty () || row.action != HostActionType::RemoveAll) && !IsValidHostName (parsed.name))
			return;
		if (alias && !IsValidHostName (parsed.Get ("oldname"))) return;
		row.name = NormalizeHostName (parsed.name);
		if (alias) row.previousName = NormalizeHostName (parsed.Get ("oldname"));
		action.identity = HostLine::Decode (parsed.destination);
		if (!action.identity) return;
		if (rotate)
		{
			action.previous = HostLine::Decode (parsed.Get ("olddest"));
			if (!action.previous) return;
		}
		const auto canonical = parsed.Canonical (true);
		std::array<uint8_t, 32> digest { };
		if (!SHA256 (reinterpret_cast<const uint8_t *> (canonical.data ()), canonical.size (), digest.data ())) return;
		auto key = i2p::data::ByteStreamToBase64 (digest.data (), digest.size ());
		if (m_ReviewedActions.contains (key)) return;
		if (!HostLine::Verify (*action.identity, parsed.Canonical (remove), parsed.Get ("sig"))) return;
		if (rotate && !HostLine::Verify (*action.previous, canonical, parsed.Get ("oldsig"))) return;
		action.wasPresent = m_Addresses.contains (row.name);
		if (!MatchHostActionLocked (action, action.removals)) return;
		row.affected = action.removals.size () + (remove ? 0 : 1);
		std::array<uint8_t, 16> random { };
		try
		{
			i2p::crypto::FillRandomBytes (random);
		}
		catch (const std::runtime_error &)
		{
			return;
		}
		constexpr char hex[] = "0123456789abcdef";
		for (auto byte : random)
		{
			row.id.push_back (hex[byte >> 4]);
			row.id.push_back (hex[byte & 15]);
		}
		const auto id = row.id;
		if (m_PendingActions.contains (id)) return;
		m_ReviewedActions.emplace (std::move (key), row.expires);
		m_PendingActions.emplace (id, std::move (action));
	}

	std::vector<PendingHostAction> AddressBook::GetPendingHostActions (size_t limit)
	{
		std::lock_guard lock (m_AddressBookMutex);
		ExpireHostActionsLocked (i2p::util::GetSecondsSinceEpoch ());
		std::vector<PendingHostAction> rows;
		for (const auto & item : m_PendingActions)
		{
			if (rows.size () >= limit) break;
			rows.push_back (item.second.review);
		}
		return rows;
	}

	AddressBookMutationResult AddressBook::ResolveHostAction (std::string_view id, bool approve)
	{
		using Result = AddressBookMutationResult;
		std::lock_guard lock (m_AddressBookMutex);
		ExpireHostActionsLocked (i2p::util::GetSecondsSinceEpoch ());
		auto it = m_PendingActions.find (id);
		if (it == m_PendingActions.end ()) return Result::NotFound;
		if (!approve)
		{
			m_PendingActions.erase (it);
			return Result::Ok;
		}
		if (!m_Storage || m_Storage->PublicWriteUnconfirmed ()) return Result::Unavailable;
		const auto & action = it->second;
		const auto & row = action.review;
		std::vector<std::string> removals;
		if (!MatchHostActionLocked (action, removals) || removals != action.removals)
		{
			m_PendingActions.erase (it);
			return Result::Exists;
		}
		auto next = m_Addresses;
		auto origins = m_AddressSources;
		auto deleted = m_DeletedHosts;
		for (const auto & name : removals)
		{
			next.erase (name);
			origins.erase (name);
			if (!IsDeletedHostLocked (name)) deleted.push_back (name);
		}
		if (deleted.size () > 256) return Result::Unavailable;
		if (row.action != HostActionType::Remove && row.action != HostActionType::RemoveAll)
		{
			auto address = std::make_shared<Address> (action.identity->GetIdentHash ());
			if (row.action == HostActionType::AddDestination)
			{
				address = std::make_shared<Address> (*m_Addresses.at (row.name));
				address->alternatives.push_back (action.identity->GetIdentHash ());
			}
			else if (row.action == HostActionType::ChangeName)
				address->alternatives = m_Addresses.at (row.previousName)->alternatives;
			else if (row.action == HostActionType::Update && action.wasPresent)
			{
				const auto & previous = m_Addresses.at (row.name);
				address->alternatives = previous->alternatives;
				address->properties = previous->properties;
			}
			// A changedest removes every previous destination for the name,
			// matching Java's router.put() replacement semantics.
			next[row.name] = std::move (address);
			origins.erase (row.name);
			if (!m_Storage->StoreIdentity (action.identity)) return Result::Unavailable;
		}
		if (!CommitPublicLocked (next, std::move (origins), std::move (deleted))) return Result::Unavailable;
		PruneAndPersistMergeConflictsLocked ();
		m_PendingActions.erase (it);
		return Result::Ok;
	}

	bool AddressBook::LoadHostsFromStream (std::istream && f, bool is_update)
	{
		return LoadHostsFromStream (std::move (f), is_update, std::string_view ());
	}

	bool AddressBook::LoadHostsFromStream (std::istream && f, bool is_update, std::string_view source)
	{
		std::shared_ptr<AddressBookStorage> storage;
		{
			std::lock_guard lock (m_AddressBookMutex);
			if (!m_IsEnabled) return false;
			storage = m_Storage;
		}
		const auto label = SanitizeMergeSource (source);
		// A diagnostic URL may identify a conflict, but the caller must
		// supply a plain resolved host before it can own or retract a name.
		const bool feed = is_update && !label.empty () && EqualIgnoreCase (source, label);
		HostBatch batch;
		if (!ReadHostBatch (f, is_update, batch))
		{
			LogPrint (eLogWarning, "Addressbook: Incomplete or oversized host list");
			return false;
		}

		std::lock_guard lock (m_AddressBookMutex);
		if (!m_IsEnabled || storage != m_Storage || (storage && storage->PublicWriteUnconfirmed ())) return false;
		auto next = m_Addresses;
		auto origins = m_AddressSources;
		auto deleted = m_DeletedHosts;
		std::map<std::string, const HostBatch::Offer *, std::less<>> added;
		std::vector<const HostBatch::Offer *> conflicts;
		std::set<i2p::data::IdentHash> retired;
		size_t retractions = 0;
		for (const auto & offer : batch.offers)
		{
			const auto & key = offer.name;
			const auto & hash = offer.identity->GetIdentHash ();
			auto it = next.find (key);
			if (offer.retract)
			{
				auto supplier = origins.find (key);
				if (!feed || supplier == origins.end () || !EqualIgnoreCase (supplier->second, label)
					|| it == next.end () || !it->second || !it->second->IsIdentHash ()
					|| it->second->identHash != hash || !it->second->alternatives.empty ())
					continue;
				if (std::ranges::none_of (deleted,
					[&key] (const auto & pattern) { return MatchesDeletedPattern (pattern, key); }))
				{
					if (deleted.size () >= 256) return false;
					deleted.push_back (key);
				}
				if (!added.erase (key)) retired.insert (hash);
				origins.erase (supplier);
				next.erase (it);
				++retractions;
				continue;
			}

			if (std::ranges::any_of (deleted,
				[&key] (const auto & pattern) { return MatchesDeletedPattern (pattern, key); }))
				continue;
			if (it != next.end ())
			{
				if (it->second && it->second->References (hash)) continue;
				// Only duplicate names introduced in this very batch may
				// change. An intervening administrative edit always wins.
				if (!added.contains (key))
				{
					conflicts.push_back (&offer);
					continue;
				}
				if (offer.identity->GetSigningKeyType () == i2p::data::SIGNING_KEY_TYPE_DSA_SHA1) continue;
			}
			auto address = std::make_shared<Address> (hash);
			address->properties = offer.properties;
			next[key] = std::move (address);
			added[key] = &offer;
			if (feed) origins[key] = label;
		}

		if (!added.empty () || retractions)
		{
			if (storage)
			{
				// Only stage the final value for each name. A refused write
				// must leave the previous index and all its identities usable.
				std::set<i2p::data::IdentHash> staged;
				for (const auto & [name, value] : added)
					if (staged.insert (value->identity->GetIdentHash ()).second
						&& !storage->StoreIdentity (value->identity))
						return false;
			}
			if (!CommitPublicLocked (next, std::move (origins), std::move (deleted))) return false;
			if (storage && !retired.empty ())
			{
				for (const auto & [name, address] : m_Addresses)
				{
					if (!address || !address->IsIdentHash ()) continue;
					retired.erase (address->identHash);
					for (const auto & alternate : address->alternatives) retired.erase (alternate);
					if (retired.empty ()) break;
				}
				for (const auto & hash : retired) storage->RemoveAddress (hash);
			}
		}

		bool changed = PruneMergeConflictsLocked ();
		bool capacityWarned = false;
		for (const auto * offer : conflicts)
		{
			RecordMergeConflict ();
			if (m_Addresses.contains (offer->name)
				&& AddMergeConflictLocked (offer->name, offer->identity, label, capacityWarned))
				changed = true;
		}
		if (changed && storage && !SaveMergeConflictsLocked ())
			LogPrint (eLogWarning, "Addressbook: Could not persist merge conflicts");
		for (const auto & action : batch.actions) StageHostActionLocked (action);
		LogPrint (eLogInfo, "Addressbook: Added ", added.size (), " bindings, retracted ", retractions,
			", retained ", conflicts.size (), " conflicting bindings");
		return true;
	}

	std::vector<std::string> AddressBook::ReadSubscriptionSources ()
	{
		std::vector<std::string> urls;
		bool limitLogged = false;
		auto AddSource = [&urls, &limitLogged] (std::string_view candidate)
		{
			std::string error;
			if (!IsValidSubscriptionURL (candidate, error))
			{
				LogPrint (eLogWarning, "Addressbook: Ignoring subscription source: ", error);
				return;
			}
			if (urls.size () >= MAX_SUBSCRIPTION_URLS)
			{
				if (!limitLogged)
				{
					LogPrint (eLogWarning, "Addressbook: Subscription source limit of ", MAX_SUBSCRIPTION_URLS,
						" reached; ignoring further sources");
					limitLogged = true;
				}
				return;
			}
			if (std::find (urls.begin (), urls.end (), candidate) != urls.end ()) return;
			urls.emplace_back (candidate);
		};

		const auto subscriptionsPath = i2p::fs::DataDirPath ("subscriptions.txt");
		std::string contents;
		const bool readFile = ReadRegularSnapshot (subscriptionsPath, MAX_SUBSCRIPTION_FILE, contents);
		if (!readFile)
		{
			std::error_code statusError;
			const auto status = std::filesystem::symlink_status (subscriptionsPath, statusError);
			if (!statusError && status.type () != std::filesystem::file_type::not_found)
				LogPrint (eLogError, "Addressbook: subscriptions.txt is unavailable or exceeds the ",
					MAX_SUBSCRIPTION_FILE, "-byte bound; using addressbook.subscriptions");
		}
		if (readFile)
		{
			size_t offset = 0, lines = 0;
			while (offset < contents.size () && lines++ < MAX_SUBSCRIPTION_FILE_LINES)
			{
				auto end = contents.find ('\n', offset);
				if (end == std::string::npos) end = contents.size ();
				std::string s = contents.substr (offset, end - offset);
				offset = end == contents.size () ? contents.size () : end + 1;
				if (!s.empty () && s.back () == '\r') s.pop_back ();
				// Java ConfigParser strips ';' as a full-line comment and
				// everything from the first '#' on a line, including
				// trailing comments after a URL.
				if (!s.empty () && s.front () == ';') continue;
				if (auto hash = s.find ('#'); hash != std::string::npos) s.resize (hash);
				auto first = s.find_first_not_of (" \t");
				if (first == std::string::npos) continue;
				auto last = s.find_last_not_of (" \t");
				if (last - first + 1 > MAX_SUBSCRIPTION_URL_LENGTH)
				{
					LogPrint (eLogWarning, "Addressbook: Ignoring overlong subscription source line");
					continue;
				}
				AddSource (std::string_view (s).substr (first, last - first + 1));
			}
			LogPrint (eLogWarning, "Addressbook: subscriptions.txt usage is deprecated, use config file instead");
		}
		else
		{
			LogPrint (eLogInfo, "Addressbook: Loading subscriptions from config");
			// using config file items
			std::string subscriptionURLs;
			i2p::config::GetOption ("addressbook.subscriptions", subscriptionURLs);
			std::vector<std::string> subsList;
			boost::split (subsList, subscriptionURLs, boost::is_any_of (","), boost::token_compress_on);
			for (const auto & s : subsList)
			{
				auto first = s.find_first_not_of (" \t");
				if (first == std::string::npos) continue;
				auto last = s.find_last_not_of (" \t");
				AddSource (std::string_view (s).substr (first, last - first + 1));
			}
		}
		return urls;
	}

	void AddressBook::RebuildSubscriptionsLocked ()
	{
		m_Subscriptions.clear ();
		m_Subscriptions.reserve (m_SubscriptionURLs.size ());
		for (const auto & url : m_SubscriptionURLs)
			m_Subscriptions.push_back (std::make_shared<AddressBookSubscription> (url));
	}

	bool AddressBook::SaveSubscriptionsLocked (std::string & error)
	{
		std::string contents ("# Address-book subscription URLs; one absolute I2P URL per line.\n");
		for (const auto & url : m_SubscriptionURLs)
		{
			if (contents.size () + url.size () + 1 > MAX_SUBSCRIPTION_FILE)
			{
				error = "subscription list is too large";
				return false;
			}
			contents.append (url);
			contents.push_back ('\n');
		}
		// Same-directory, no-follow replacement from i2p::fs: the list is
		// never written by chmod()ing a pathname and reopening it.
		if (!WriteBook (StorageArtifact::Subscriptions, "subscriptions.txt", contents))
		{
			error = "could not write subscriptions.txt";
			return false;
		}
		return true;
	}

	void AddressBook::LoadSubscriptions ()
	{
		auto urls = ReadSubscriptionSources ();
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		if (!m_SubscriptionURLs.empty ())
		{
			LogPrint (eLogError, "Addressbook: Subscriptions already loaded");
			return;
		}
		m_SubscriptionURLs = std::move (urls);
		RebuildSubscriptionsLocked ();
		LogPrint (eLogInfo, "Addressbook: ", m_Subscriptions.size (), " subscriptions urls loaded");
	}

	std::vector<std::string> AddressBook::GetSubscriptions (size_t max) const
	{
		if (!max) max = MAX_SUBSCRIPTION_URLS;
		max = std::min<size_t> (max, MAX_SUBSCRIPTION_URLS);
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		std::vector<std::string> result;
		result.reserve (std::min (max, m_SubscriptionURLs.size ()));
		for (const auto & url : m_SubscriptionURLs)
		{
			if (result.size () >= max) break;
			result.push_back (url);
		}
		return result;
	}

	bool AddressBook::AddSubscription (std::string_view url, std::string & error)
	{
		error.clear ();
		auto cleaned = boost::algorithm::trim_copy (std::string (url));
		if (!IsValidSubscriptionURL (cleaned, error)) return false;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			if (!m_IsEnabled)
			{
				error = "address book unavailable";
				return false;
			}
			if (std::find (m_SubscriptionURLs.begin (), m_SubscriptionURLs.end (), cleaned)
				!= m_SubscriptionURLs.end ())
			{
				error = "subscription already exists";
				return false;
			}
			if (m_SubscriptionURLs.size () >= MAX_SUBSCRIPTION_URLS)
			{
				error = "subscription limit reached";
				return false;
			}
			auto previous = m_SubscriptionURLs;
			m_SubscriptionURLs.push_back (cleaned);
			// The atomic rewrite is bounded (<= 64 KiB) and the mutex is not
			// held across network IO; the administration thread may wait for it.
			if (!SaveSubscriptionsLocked (error))
			{
				m_SubscriptionURLs = std::move (previous);
				return false;
			}
			RebuildSubscriptionsLocked ();
			m_ForcedRefreshURL = cleaned;
		}
		LogPrint (eLogInfo, "Addressbook: Added subscription");
		// Never fetch or block here: the destination's io_context re-arms the
		// subscription timer and picks the new source up from the list.
		PostSubscriptionsRearm (SUBSCRIPTION_RELOAD_DELAY);
		return true;
	}

	bool AddressBook::RemoveSubscription (std::string_view url, std::string & error)
	{
		error.clear ();
		auto cleaned = boost::algorithm::trim_copy (std::string (url));
		if (!IsValidSubscriptionURL (cleaned, error)) return false;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			if (!m_IsEnabled)
			{
				error = "address book unavailable";
				return false;
			}
			auto it = std::find (m_SubscriptionURLs.begin (), m_SubscriptionURLs.end (), cleaned);
			if (it == m_SubscriptionURLs.end ())
			{
				error = "subscription not found";
				return false;
			}
			auto previous = m_SubscriptionURLs;
			m_SubscriptionURLs.erase (it);
			if (!SaveSubscriptionsLocked (error))
			{
				m_SubscriptionURLs = std::move (previous);
				return false;
			}
			if (m_ForcedRefreshURL == cleaned) m_ForcedRefreshURL.clear ();
			RebuildSubscriptionsLocked ();
		}
		LogPrint (eLogInfo, "Addressbook: Removed subscription");
		PostSubscriptionsRearm (SUBSCRIPTION_RELOAD_DELAY);
		return true;
	}

	void AddressBook::RecordMergeConflict ()
	{
		// Saturating: the counter is a diagnostic and must not overflow after
		// a hostile source offers millions of conflicting names.
		uint64_t current = m_MergeConflictCount.load (std::memory_order_relaxed);
		while (current != std::numeric_limits<uint64_t>::max ()
			&& !m_MergeConflictCount.compare_exchange_weak (
				current, current + 1, std::memory_order_relaxed, std::memory_order_relaxed))
		{
		}
	}

	std::shared_ptr<std::atomic<bool>> AddressBook::ReloadToken () const
	{
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		return m_ReloadAlive;
	}

	void AddressBook::PostSubscriptionsRearm (std::chrono::seconds delay)
	{
		auto token = ReloadToken ();
		if (!token || !token->load (std::memory_order_acquire)) return;
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		if (!dest) return; // Start()/ResetTimers() read the persisted list instead
		auto admission = m_RearmAdmission;
		auto & service = dest->GetService ();
		boost::asio::post (service,
			[admission, token, delay]
			{
				// Revocation and owner use share one gate. The generation token
				// remains false even if Start() publishes the owner again.
				std::lock_guard<std::mutex> lock (admission->mutex);
				if (!admission->owner) return;
				if (!token->load (std::memory_order_acquire)) return;
				admission->owner->RearmSubscriptionsTimer (delay);
			});
	}

	AddressBook::UpdateWait AddressBook::NewSubscriptionWaitLocked ()
	{
		// cancel() cannot recall a success already queued on a stopped
		// executor. Invalidate every prior wait, even within one Start().
		m_SubscriptionWait = std::make_shared<const RearmAdmission::Wait> ();
		return [admission = m_RearmAdmission, wait = m_SubscriptionWait] (const boost::system::error_code & ec)
		{
			std::lock_guard lock (admission->mutex);
			auto * owner = admission->owner;
			if (!owner) return;
			{
				std::lock_guard sources (owner->m_SubscriptionsMutex);
				if (owner->m_SubscriptionWait != wait) return;
				owner->m_SubscriptionWait.reset ();
			}
			if (ec) return;
			owner->HandleSubscriptionsUpdateTimer (ec);
		};
	}

	bool AddressBook::ArmSubscriptionsUpdateTimerLocked (std::chrono::seconds delay, boost::asio::io_context * service)
	{
		if (!m_ReloadAlive || !m_ReloadAlive->load (std::memory_order_relaxed)) return false;
		if (!m_SubscriptionsUpdateTimer)
		{
			if (!service) return false;
			m_SubscriptionsUpdateTimer = std::make_unique<boost::asio::steady_timer> (*service);
		}
		m_SubscriptionsUpdateTimer->cancel (); // a pending wait resumes as operation_aborted
		m_SubscriptionsUpdateTimer->expires_after (delay);
		m_SubscriptionsUpdateTimer->async_wait (NewSubscriptionWaitLocked ());
		return true;
	}

	void AddressBook::RearmSubscriptionsTimer (std::chrono::seconds delay)
	{
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		if (!dest)
		{
			LogPrint (eLogWarning, "Addressbook: Subscription list changed without a local destination");
			return;
		}
		// Runs on the destination's io_context. The lock is shared with
		// Stop(), which invalidates the token and releases the timer, so a
		// re-arm that loses the shutdown race cannot touch stopped state.
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		if (!m_ReloadAlive || !m_ReloadAlive->load (std::memory_order_relaxed)) return;
		if (m_Subscriptions.empty () && m_IsLoaded) return;
		if (!ArmSubscriptionsUpdateTimerLocked (delay, &dest->GetService ())) return;
		LogPrint (eLogDebug, "Addressbook: Subscription update armed in ", delay.count (), " seconds");
	}

	void AddressBook::LoadLocal ()
	{
		std::shared_ptr<AddressBookStorage> storage;
		{
			std::lock_guard lock (m_AddressBookMutex);
			storage = m_Storage;
		}
		if (!storage) return;
		AddressBookStorage::Addresses localAddresses;
		storage->LoadLocal (localAddresses);
		for (const auto & [name, address] : localAddresses)
		{
			if (!address || !address->IsIdentHash ()) continue;
			const auto dot = name.find ('.');
			if (dot == std::string::npos) continue;
			const auto domain = NormalizeHostName (std::string_view (name).substr (dot + 1));
			auto owner = FindAddress (domain);
			if (!owner || !owner->IsIdentHash ()) continue;
			auto dest = context.FindLocalDestination (owner->identHash);
			if (!dest) continue;
			// Lookups and subscriptions may already change the domain
			// while local records load. Commit only to the same book
			// and binding, without holding its lock across storage I/O.
			std::shared_ptr<AddressResolver> resolver;
			std::lock_guard lock (m_AddressBookMutex);
			if (storage != m_Storage) return;
			const auto current = m_Addresses.find (domain);
			if (current == m_Addresses.end () || current->second != owner) continue;
			const auto existing = m_Resolvers.find (owner->identHash);
			if (existing != m_Resolvers.end ())
				resolver = existing->second;
			else
			{
				resolver = std::make_shared<AddressResolver> (dest);
				if (!resolver->IsRegistered ()) continue;
				m_Resolvers.emplace (owner->identHash, resolver);
			}
			resolver->AddAddress (name, address->identHash);
		}
	}

	bool AddressBook::GetEtag (
		const i2p::data::IdentHash & subscription, std::string & etag, std::string & lastModified)
	{
		// A stale validator must never suppress a required bootstrap.
		std::shared_ptr<AddressBookStorage> storage;
		{
			std::lock_guard lock (m_AddressBookMutex);
			if (!m_IsLoaded) return false;
			storage = m_Storage;
		}
		return storage && storage->GetEtag (subscription, etag, lastModified);
	}

	uint64_t AddressBook::GetSubscriptionUpdateIntervalSeconds () const
	{
		return SubscriptionUpdateIntervalSeconds (i2p::config::GetAddressBookUpdateIntervalHours ());
	}

	void AddressBook::RefreshSubscriptionFetchCache ()
	{
		std::vector<std::shared_ptr<AddressBookSubscription>> subscriptions;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			subscriptions = m_Subscriptions;
		}
		std::map<i2p::data::IdentHash, SubscriptionFetchRecord> loaded;
		if (m_Storage)
		{
			for (const auto & subscription : subscriptions)
			{
				if (!subscription) continue;
				const auto identity = ResolveSubscriptionIdentity (*this, subscription->GetLink ());
				if (!identity || loaded.contains (*identity)) continue;
				uint64_t fetchedAt = 0;
				if (!m_Storage->LoadSubscriptionFetched (*identity, fetchedAt) || !fetchedAt) continue;
				loaded.emplace (*identity, SubscriptionFetchRecord { fetchedAt, true });
			}
		}
		std::lock_guard<std::mutex> fetch (m_SubscriptionFetchMutex);
		for (const auto & [identity, record] : loaded)
			if (!m_SubscriptionFetchTimes.contains (identity)) m_SubscriptionFetchTimes.emplace (identity, record);
	}

	void AddressBook::RememberSubscriptionFetch (
		const i2p::data::IdentHash & subscription, uint64_t fetchedAt, bool persisted)
	{
		if (subscription.IsZero () || !fetchedAt) return;
		std::lock_guard<std::mutex> fetch (m_SubscriptionFetchMutex);
		m_SubscriptionFetchTimes[subscription] = SubscriptionFetchRecord { fetchedAt, persisted };
	}

	bool AddressBook::GetSubscriptionLastFetched (const i2p::data::IdentHash & subscription, uint64_t & fetchedAt)
	{
		fetchedAt = 0;
		if (subscription.IsZero ()) return false;
		std::lock_guard<std::mutex> fetch (m_SubscriptionFetchMutex);
		auto it = m_SubscriptionFetchTimes.find (subscription);
		if (it == m_SubscriptionFetchTimes.end () || !it->second.fetchedAt) return false;
		fetchedAt = it->second.fetchedAt;
		return true;
	}

	bool AddressBook::SaveSubscriptionLastFetched (const i2p::data::IdentHash & subscription, uint64_t fetchedAt)
	{
		if (!m_Storage || subscription.IsZero () || !fetchedAt) return false;
		return m_Storage->SaveSubscriptionFetched (subscription, fetchedAt);
	}

	bool AddressBook::IsSubscriptionFetchDue (const i2p::data::IdentHash & subscription, uint64_t nowSeconds)
	{
		uint64_t fetchedAt = 0;
		if (!GetSubscriptionLastFetched (subscription, fetchedAt)) return true;
		return IsSubscriptionUpdateDue (fetchedAt, nowSeconds, GetSubscriptionUpdateIntervalSeconds ());
	}

	uint64_t AddressBook::ComputeNextSubscriptionUpdateDelaySeconds (uint64_t now, bool * dueNow)
	{
		if (dueNow) *dueNow = false;
		const uint64_t intervalSeconds = GetSubscriptionUpdateIntervalSeconds ();
		const uint64_t unknownDelay = intervalSeconds ? intervalSeconds : 3600ULL;
		std::vector<std::shared_ptr<AddressBookSubscription>> subscriptions;
		std::string forcedURL;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			subscriptions = m_Subscriptions;
			forcedURL = m_ForcedRefreshURL;
		}
		if (subscriptions.empty ()) return unknownDelay;
		if (!forcedURL.empty ())
		{
			for (const auto & subscription : subscriptions)
			{
				if (subscription && subscription->GetLink () == forcedURL)
				{
					if (dueNow) *dueNow = true;
					return 0;
				}
			}
		}
		uint64_t earliest = std::numeric_limits<uint64_t>::max ();
		for (const auto & subscription : subscriptions)
		{
			if (!subscription) continue;
			const auto identity = ResolveSubscriptionIdentity (*this, subscription->GetLink ());
			uint64_t fetchedAt = 0;
			if (!identity || !GetSubscriptionLastFetched (*identity, fetchedAt))
			{
				// Unknown/unpersisted source: back off for the configured
				// interval instead of reporting "due now" and spinning at 1 s.
				if (unknownDelay < earliest) earliest = unknownDelay;
				continue;
			}
			const uint64_t delay = SubscriptionUpdateDelaySeconds (fetchedAt, now, intervalSeconds);
			if (!delay)
			{
				if (dueNow) *dueNow = true;
				return 0;
			}
			if (delay < earliest) earliest = delay;
		}
		return earliest == std::numeric_limits<uint64_t>::max () ? unknownDelay : earliest;
	}

	std::shared_ptr<AddressBookSubscription> AddressBook::SelectSubscriptionForUpdate (
		const std::vector<std::shared_ptr<AddressBookSubscription>> & subscriptions, const std::string & forcedURL,
		bool bootstrap, const std::string & defaultSubURL, std::chrono::seconds & nextDelay, bool & waitingForDue)
	{
		waitingForDue = false;
		if (!forcedURL.empty ())
		{
			for (const auto & subscription : subscriptions)
				if (subscription && subscription->GetLink () == forcedURL) return subscription;
		}
		if (bootstrap)
		{
			if (!m_DefaultSubscription)
				m_DefaultSubscription = std::make_shared<AddressBookSubscription> (defaultSubURL);
			return m_DefaultSubscription;
		}
		if (subscriptions.empty ()) return nullptr;
		const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
		const uint64_t intervalSeconds = GetSubscriptionUpdateIntervalSeconds ();
		std::vector<std::shared_ptr<AddressBookSubscription>> due;
		uint64_t earliestDelay = std::numeric_limits<uint64_t>::max ();
		for (const auto & subscription : subscriptions)
		{
			if (!subscription) continue;
			uint64_t fetchedAt = 0;
			const auto identity = ResolveSubscriptionIdentity (*this, subscription->GetLink ());
			const bool haveFetched = identity && GetSubscriptionLastFetched (*identity, fetchedAt);
			const bool dueNow = !haveFetched || IsSubscriptionUpdateDue (fetchedAt, now, intervalSeconds);
			if (dueNow)
				due.push_back (subscription);
			else
			{
				const uint64_t delay = SubscriptionUpdateDelaySeconds (fetchedAt, now, intervalSeconds);
				if (delay && delay < earliestDelay) earliestDelay = delay;
			}
		}
		if (!due.empty ()) return due[i2p::crypto::RandomBelow (static_cast<uint32_t> (due.size ()))];
		waitingForDue = true;
		const uint64_t delay = earliestDelay == std::numeric_limits<uint64_t>::max () ? intervalSeconds : earliestDelay;
		nextDelay = std::chrono::seconds (static_cast<int64_t> (delay ? delay : 1));
		return nullptr;
	}

	std::chrono::seconds AddressBook::ApplyDownloadResult (AddressBookDownloadResult result,
		const i2p::data::IdentHash & subscription, const std::string & etag, const std::string & lastModified)
	{
		const bool succeeded = result != AddressBookDownloadResult::Failed;
		const uint64_t intervalSeconds = GetSubscriptionUpdateIntervalSeconds ();
		const uint64_t configured = intervalSeconds
			? intervalSeconds
			: static_cast<uint64_t> (CONTINIOUS_SUBSCRIPTION_UPDATE_TIMEOUT) * 60ULL;
		std::chrono::seconds nextDelay (static_cast<int64_t> (configured));
		const int attempts = m_NumRetries.fetch_add (1) + 1;
		if (!succeeded)
			nextDelay
				= std::chrono::seconds (static_cast<int64_t> (SubscriptionRetryDelaySeconds (attempts, configured)));
		else
		{
			// "Not Modified" is not a failure: the source answered and the
			// cached book is current, so the retry ladder is reset and the
			// normal cadence continues. The stored ETag/Last-Modified are kept
			// as they are.
			m_NumRetries.store (0);
			if (m_DefaultSubscription) m_DefaultSubscription = nullptr;
			if (!m_IsLoaded) m_IsLoaded = true;
			if (result == AddressBookDownloadResult::Updated && m_Storage)
				m_Storage->SaveEtag (subscription, etag, lastModified);
			const auto now = i2p::util::GetSecondsSinceEpoch ();
			if (!subscription.IsZero ())
			{
				bool persisted = false;
				if (m_Storage)
				{
					persisted = SaveSubscriptionLastFetched (subscription, now);
					if (!persisted) LogPrint (eLogWarning, "Addressbook: Could not persist subscription fetch time");
				}
				// Keep the in-memory timestamp even when persistence fails so
				// the scheduler does not mistake this source for "due now" and
				// retry it every second.
				RememberSubscriptionFetch (subscription, now, persisted);
				// A direct completion of the forced source consumes its one-shot
				// refresh request even when the timer handler did not start it.
				{
					std::string forced;
					std::vector<std::shared_ptr<AddressBookSubscription>> subs;
					{
						std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
						forced = m_ForcedRefreshURL;
						subs = m_Subscriptions;
					}
					if (!forced.empty ())
					{
						bool matches = false;
						for (const auto & sub : subs)
							if (sub && sub->GetLink () == forced)
							{
								matches = true;
								break;
							}
						if (matches)
						{
							const auto forcedIdentity = ResolveSubscriptionIdentity (*this, forced);
							if (forcedIdentity && *forcedIdentity == subscription)
							{
								std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
								if (m_ForcedRefreshURL == forced) m_ForcedRefreshURL.clear ();
							}
						}
					}
				}
			}
			// Run the due/forced calculation after every successful download,
			// including the first bootstrap one that flips m_IsLoaded.
			bool dueNow = false;
			const uint64_t delay = ComputeNextSubscriptionUpdateDelaySeconds (now, &dueNow);
			if (dueNow)
				nextDelay = std::chrono::seconds (1);
			else
				nextDelay = std::chrono::seconds (static_cast<int64_t> (delay ? delay : 1));
		}
		if (nextDelay.count () < 1) nextDelay = std::chrono::seconds (1);
		return nextDelay;
	}

	void AddressBook::DownloadComplete (bool success, const i2p::data::IdentHash & subscription,
		const std::string & etag, const std::string & lastModified)
	{
		DownloadComplete (success ? AddressBookDownloadResult::Updated : AddressBookDownloadResult::Failed,
			subscription, etag, lastModified);
	}

	void AddressBook::DownloadComplete (AddressBookDownloadResult result, const i2p::data::IdentHash & subscription,
		const std::string & etag, const std::string & lastModified)
	{
		const auto nextDelay = ApplyDownloadResult (result, subscription, etag, lastModified);
		// A download completes on the async worker thread, so the re-arm is
		// handed to the destination's io_context rather than touching its
		// timer (or a reload posted from the administration thread) from
		// here.
		PostSubscriptionsRearm (nextDelay);
	}

	void AddressBook::StartSubscriptions ()
	{
		LoadSubscriptions ();
		bool hasSources = false;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			hasSources = !m_Subscriptions.empty ();
		}
		if (m_IsLoaded && !hasSources) return;

		auto dest = i2p::client::context.GetSharedLocalDestination ();
		if (dest)
		{
			// The timer is also replaced by the io_context re-arm path and by
			// ResetTimers() on the administration thread; all writers share the
			// subscription mutex.
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			ArmSubscriptionsUpdateTimerLocked (
				std::chrono::minutes (INITIAL_SUBSCRIPTION_UPDATE_TIMEOUT), &dest->GetService ());
		}
		else
			LogPrint (eLogCritical, "Addressbook: Can't start subscriptions: missing shared local destination");
	}

	void AddressBook::StopSubscriptions ()
	{
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		m_SubscriptionWait.reset ();
		if (m_SubscriptionsUpdateTimer) m_SubscriptionsUpdateTimer->cancel ();
	}

	bool AddressBook::HasActiveSubscriptionDownload () const
	{
		std::lock_guard<std::mutex> guard (m_DownloadMutex);
		return m_DownloadWorker && m_DownloadWorker->job && !m_DownloadWorker->job->IsFinished ();
	}

	void AddressBook::DownloadAdmission::Complete (AddressBookDownloadResult result,
		const i2p::data::IdentHash & identity, const std::string & etag, const std::string & lastModified)
	{
		std::lock_guard lock (mutex);
		if (owner && owner->m_IsEnabled) owner->DownloadComplete (result, identity, etag, lastModified);
	}

	bool AddressBook::StartSubscriptionDownload (const std::shared_ptr<AddressBookSubscription> & subscription)
	{
		if (!subscription) return false;
		std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
		if (!m_DownloadAdmission || !m_ReloadAlive || !m_ReloadAlive->load (std::memory_order_relaxed)) return false;
		std::lock_guard<std::mutex> download (m_DownloadMutex);
		if (m_DownloadWorker)
		{
			if (!m_DownloadWorker->job || !m_DownloadWorker->job->IsFinished ()) return false;
			// The prior worker released its owner. Leave its final stream
			// cleanup to the worker instead of joining on the event loop.
			m_DownloadWorker.reset ();
		}
		auto job = std::make_shared<AddressBookSubscriptionJob> (*this, subscription);
		auto worker = std::make_unique<SubscriptionDownloadWorker> ();
		worker->job = job;
		try
		{
			worker->thread = std::thread (
				[job] ()
				{
					try
					{
						job->Run ();
					}
					catch (...)
					{
						// Never propagate an exception out of the worker
						// thread; report without echoing any exception text.
						try
						{
							job->ReportWorkerException ();
						}
						catch (...)
						{
						}
					}
					try
					{
						job->MarkFinished ();
					}
					catch (...)
					{
					}
				});
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "Addressbook: Could not start subscription worker");
			return false;
		}
		m_DownloadWorker = std::move (worker);
		return true;
	}

	void AddressBook::StopSubscriptionDownload ()
	{
		std::unique_ptr<SubscriptionDownloadWorker> worker;
		{
			std::lock_guard<std::mutex> guard (m_DownloadMutex);
			worker = std::move (m_DownloadWorker);
		}
		if (!worker) return;
		auto job = worker->job;
		if (job && !job->IsFinished ()) LogPrint (eLogInfo, "Addressbook: Cancelling subscription download");
		if (job) job->Cancel ();
		if (worker->thread.joinable ())
		{
			if (job && job->WaitForFinished (SUBSCRIPTION_WORKER_STOP_TIMEOUT))
				worker->thread.join ();
			else
			{
				// Cancel revoked every book/destination reference before the
				// bounded wait; the remaining worker owns only its canceled
				// job state and must not hold up shutdown.
				LogPrint (eLogWarning, "Addressbook: Subscription download did not finish during stop");
				worker->thread.detach ();
			}
		}
	}

	void AddressBook::ResetTimers ()
	{
		// both timers run on the shared local destination's service, so they
		// must be created anew when that destination is replaced
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		// A replaced destination invalidates pending lookups, so a cached
		// miss is no longer trustworthy either.
		m_NegativeCache.Clear ();
		{
			// Drain any callback using the previous destination before a
			// replacement timer is published to its own executor.
			std::lock_guard admission (m_RearmAdmission->mutex);
			if (m_RearmAdmission->owner != this) return;
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			// A posted re-arm on the old executor may already be queued.
			auto token = std::make_shared<std::atomic<bool>> (true);
			m_ReloadAlive->store (false, std::memory_order_release);
			m_ReloadAlive = std::move (token);
			m_SubscriptionWait.reset ();
			if (m_SubscriptionsUpdateTimer)
			{
				m_SubscriptionsUpdateTimer->cancel ();
				m_SubscriptionsUpdateTimer = nullptr;
			}
			if (dest && (!m_Subscriptions.empty () || !m_IsLoaded))
				ArmSubscriptionsUpdateTimerLocked (
					std::chrono::minutes (INITIAL_SUBSCRIPTION_UPDATE_TIMEOUT), &dest->GetService ());
		}
		{
			std::lock_guard<std::mutex> cache (m_CacheAdmission->mutex);
			if (m_CacheAdmission->owner != this) return;
			// Retire successful completions from the replaced destination too.
			m_CacheAdmission->generation = std::make_shared<const CacheAdmission::Generation> ();
			if (m_AddressCacheUpdateTimer)
			{
				m_AddressCacheUpdateTimer->cancel ();
				m_AddressCacheUpdateTimer.reset ();
			}
			ScheduleCacheUpdateLocked ();
		}
	}

	void AddressBook::HandleSubscriptionsUpdateTimer (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted) return;
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		if (!dest)
		{
			LogPrint (eLogWarning, "Addressbook: Missing local destination, skip subscription update");
			return;
		}
		bool isDownloading = HasActiveSubscriptionDownload ();
		// Copy the source list so a concurrent administration reload cannot
		// invalidate the chosen object; the entry keeps it alive while the
		// download runs.
		std::vector<std::shared_ptr<AddressBookSubscription>> subscriptions;
		std::string forcedURL;
		{
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			subscriptions = m_Subscriptions;
			forcedURL = m_ForcedRefreshURL;
		}
		bool canStart = !isDownloading && dest->IsReady ();
		const bool bootstrap = !m_IsLoaded;
		const bool forcedMatches = !forcedURL.empty ()
			&& std::any_of (subscriptions.begin (), subscriptions.end (),
				[&] (const auto & subscription) { return subscription && subscription->GetLink () == forcedURL; });
		std::string defaultSubURL;
		if (canStart && bootstrap && !forcedMatches)
		{
			// download it from default subscription
			LogPrint (eLogInfo, "Addressbook: Trying to download it from default subscription.");
			i2p::config::GetOption ("addressbook.defaulturl", defaultSubURL);
			std::string error;
			if (!IsValidSubscriptionURL (defaultSubURL, error))
			{
				LogPrint (eLogWarning, "Addressbook: Invalid default subscription: ", error);
				canStart = false;
			}
		}
		std::chrono::seconds nextDelay (INITIAL_SUBSCRIPTION_RETRY_TIMEOUT * 60);
		bool waitingForDue = false;
		if (canStart)
		{
			auto chosen = SelectSubscriptionForUpdate (
				subscriptions, forcedURL, bootstrap, defaultSubURL, nextDelay, waitingForDue);
			if (!forcedURL.empty () && chosen && chosen->GetLink () == forcedURL)
			{
				std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
				if (m_ForcedRefreshURL == forcedURL) m_ForcedRefreshURL.clear ();
			}
			if (chosen)
			{
				if (!StartSubscriptionDownload (chosen))
				{
					// A stopped book or a worker-launch failure must not spin
					// or leave the selected source unfetched without a retry.
					std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
					if (!m_ReloadAlive || !m_ReloadAlive->load (std::memory_order_relaxed)) return;
					ArmSubscriptionsUpdateTimerLocked (nextDelay, &dest->GetService ());
					return;
				}
				// Keep a bounded watchdog pending while the worker runs. A
				// normal DownloadComplete() replaces it; worker exceptions
				// are caught and reported with a redacted retry completion.
				const int retries = m_NumRetries.load () + 1;
				const uint64_t intervalSeconds = GetSubscriptionUpdateIntervalSeconds ();
				const uint64_t configured = intervalSeconds
					? intervalSeconds
					: static_cast<uint64_t> (CONTINIOUS_SUBSCRIPTION_UPDATE_TIMEOUT) * 60ULL;
				const auto watchdog = SubscriptionRetryDelaySeconds (retries, configured);
				std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
				ArmSubscriptionsUpdateTimerLocked (std::chrono::seconds (watchdog), &dest->GetService ());
			}
		}
		if (!canStart || waitingForDue)
		{
			if (waitingForDue && nextDelay.count () < 1) nextDelay = std::chrono::seconds (1);
			// try it again later. The timer can be replaced by ResetTimers()
			// on the administration thread, so the mutation shares the
			// subscription lock and respects the shutdown token.
			std::lock_guard<std::mutex> l (m_SubscriptionsMutex);
			ArmSubscriptionsUpdateTimerLocked (nextDelay, &dest->GetService ());
		}
	}

	void AddressBook::StartLookups ()
	{
		StopLookups ();
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		if (dest)
		{
			auto datagram = dest->GetDatagramDestination ();
			if (!datagram) datagram = dest->CreateDatagramDestination ();
			const auto keys = dest->GetPrivateKeysSnapshot ();
			if (!datagram || !keys) return;
			auto admission = m_LookupAdmission;
			m_LookupReceiver = datagram->ClaimReceiver (
				[admission] (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
					const uint8_t * buf, size_t len, const i2p::util::Mapping *)
				{
					AddressBook * book = nullptr;
					{
						std::unique_lock<std::mutex> lock (admission->mutex);
						if (!admission->owner) return;
						++admission->active;
						book = admission->owner;
					}
					const void * previous = std::exchange (
						g_ActiveAddressBookLookupAdmission, static_cast<const void *> (admission.get ()));
					auto release = i2p::modern::ScopeExit (
						[admission, previous] ()
						{
							g_ActiveAddressBookLookupAdmission = previous;
							{
								std::lock_guard<std::mutex> lock (admission->mutex);
								if (admission->active) --admission->active;
							}
							admission->drained.notify_all ();
						});
					book->HandleLookupResponse (from, fromPort, toPort, buf, len);
				},
				ADDRESS_RESPONSE_DATAGRAM_PORT, 0);
			if (!m_LookupReceiver)
			{
				LogPrint (eLogWarning, "Addressbook: Lookup response port unavailable");
				return;
			}
			// A request needs a full sender identity. Never inherit
			// Datagram3 from a different client of this destination.
			std::lock_guard lock (admission->mutex);
			admission->version = keys->IsOfflineSignature () ? i2p::datagram::eDatagramV2 : i2p::datagram::eDatagramV1;
			admission->datagrams = datagram;
			admission->owner = this;
		}
	}

	void AddressBook::StopLookups ()
	{
		{
			std::lock_guard lock (m_LookupAdmission->mutex);
			m_LookupAdmission->owner = nullptr;
			m_LookupAdmission->datagrams.reset ();
			m_Lookups.Clear ();
		}
		// Reset deactivates the receiver even when it returns false inside a
		// receiver callback; the admission gate below supplies the actual
		// lifetime barrier for callbacks already admitted to the book.
		(void)m_LookupReceiver.Reset ();
		const bool fromOwnLookup = g_ActiveAddressBookLookupAdmission == m_LookupAdmission.get ();
		{
			std::unique_lock<std::mutex> lock (m_LookupAdmission->mutex);
			// The receiver callback admits itself under this gate and keeps
			// the owner alive until it releases. Waiting here is a destruction
			// barrier; it is skipped only for a reentrant call from the same
			// book callback where waiting would deadlock on itself.
			if (!fromOwnLookup) m_LookupAdmission->drained.wait (lock, [&] { return m_LookupAdmission->active == 0; });
		}
	}

	void AddressBook::LookupAddress (std::string_view address)
	{
		// The response may become an index row and a later tombstone.
		// Do not send a resolver query for an unrepresentable name.
		if (!IsValidDeletedPattern (address) || address.find ('*') != address.npos) return;
		std::shared_ptr<const Address> addr;
		auto dot = address.find ('.');
		if (dot != std::string::npos) addr = FindAddress (address.substr (dot + 1));
		if (!addr || !addr->IsIdentHash ())
		{
			LogPrint (eLogError, "Addressbook: Resolver domain not found");
			return;
		}

		// Insertion and retirement share a gate. The weak grant
		// prevents a deferred send after the nonce is consumed.
		std::shared_ptr<i2p::datagram::DatagramDestination> datagram;
		i2p::datagram::DatagramVersion version;
		i2p::datagram::DatagramDelivery delivery;
		uint32_t nonce;
		{
			std::lock_guard lock (m_LookupAdmission->mutex);
			if (m_LookupAdmission->owner != this) return;
			datagram = m_LookupAdmission->datagrams.lock ();
			if (!datagram || RAND_bytes (reinterpret_cast<unsigned char *> (&nonce), sizeof (nonce)) != 1) return;
			version = m_LookupAdmission->version;
			delivery.deadline = i2p::datagram::DatagramDelivery::Clock::now ()
				+ std::chrono::seconds (detail::AddressLookupRequests::TIMEOUT_SECONDS);
			if (!m_Lookups.Insert (nonce, address, addr->identHash, i2p::util::GetMonotonicSeconds (),
					&delivery.cancellation.emplace ())) return;
		}
		auto rollback = i2p::modern::ScopeExit ([&] { m_Lookups.Cancel (nonce, *delivery.cancellation); });
		auto current = context.GetSharedLocalDestination ();
		if (!current || current->GetDatagramDestination () != datagram) return;
		// reserved (4) || nonce (4) || name length (1) || name
		std::vector<uint8_t> buf (address.length () + 9, 0);
		htobe32buf (buf.data () + 4, nonce);
		buf[8] = static_cast<uint8_t> (address.length ());
		memcpy (buf.data () + 9, address.data (), address.length ());
		if (datagram->SendDatagramTo (buf.data (), buf.size (), addr->identHash,
				ADDRESS_RESPONSE_DATAGRAM_PORT, ADDRESS_RESOLVER_DATAGRAM_PORT, version, delivery))
			rollback.dismiss ();
	}

	void AddressBook::HandleLookupResponse (
		const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (fromPort != ADDRESS_RESOLVER_DATAGRAM_PORT || toPort != ADDRESS_RESPONSE_DATAGRAM_PORT) return;
		if (len < 44)
		{
			LogPrint (eLogError, "Addressbook: Lookup response is too short ", len);
			return;
		}
		uint32_t nonce = bufbe32toh (buf + 4);
		LogPrint (eLogDebug, "Addressbook: Resolver reply received");
		auto address = m_Lookups.Take (nonce, from.GetIdentHash (), i2p::util::GetMonotonicSeconds ());
		if (address)
		{
			i2p::data::IdentHash hash (buf + 8);
			if (!hash.IsZero ())
			{
				auto key = NormalizeHostName (*address);
				std::lock_guard<std::mutex> l (m_AddressBookMutex);
				// A successful lookup answers the recent miss.
				m_NegativeCache.Erase (key);
				if (IsDeletedHostLocked (key))
					LogPrint (eLogInfo, "Addressbook: Ignoring blocked lookup response");
				else
				{
					if (m_Addresses.try_emplace (key, std::make_shared<Address> (hash)).second) m_SearchRevision = 0;
				}
			}
			else
				LogPrint (eLogInfo, "Addressbook: Lookup returned no address");
		}
	}

	void AddressBook::ScheduleCacheUpdateLocked ()
	{
		if (m_CacheAdmission->owner != this) return;
		if (!m_CacheAdmission->generation) return;
		if (!m_AddressCacheUpdateTimer)
		{
			auto dest = i2p::client::context.GetSharedLocalDestination ();
			if (dest) m_AddressCacheUpdateTimer = std::make_unique<boost::asio::steady_timer> (dest->GetService ());
		}
		if (m_AddressCacheUpdateTimer)
		{
			m_AddressCacheUpdateTimer->expires_after (std::chrono::seconds (ADDRESS_CACHE_UPDATE_INTERVAL));
			auto admission = m_CacheAdmission;
			// Each wait owns a distinct identity, including within one run.
			admission->generation = std::make_shared<const CacheAdmission::Generation> ();
			auto generation = admission->generation;
			m_AddressCacheUpdateTimer->async_wait (
				[admission, generation] (const boost::system::error_code & ecode)
				{
					if (ecode) return;
					std::lock_guard<std::mutex> cache (admission->mutex);
					if (!admission->owner) return;
					if (admission->generation != generation) return;
					auto & book = *admission->owner;
					if (book.m_Storage) book.m_Storage->CleanUpCache ();
					book.ScheduleCacheUpdateLocked ();
				});
		}
	}

	AddressBookSubscription::AddressBookSubscription (std::string_view link)
		: m_Link (link)
	{
	}

	AddressResolver::AddressResolver (std::shared_ptr<ClientDestination> destination)
	{
		m_State = std::make_shared<detail::AddressResolverState> ();
		if (destination)
		{
			auto datagram = destination->GetDatagramDestination ();
			if (!datagram) datagram = destination->CreateDatagramDestination ();
			const auto keys = destination->GetPrivateKeysSnapshot ();
			if (!datagram || !keys) return;
			auto state = m_State;
			state->datagrams = datagram;
			state->version = keys->IsOfflineSignature () ? i2p::datagram::eDatagramV2 : i2p::datagram::eDatagramV1;
			m_RequestReceiver = datagram->ClaimReceiver (
				[state] (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf,
					size_t len, const i2p::util::Mapping *)
				{ AddressResolver::HandleRequest (state, from, fromPort, toPort, buf, len); },
				ADDRESS_RESOLVER_DATAGRAM_PORT, 0);
			if (!m_RequestReceiver) LogPrint (eLogWarning, "Addressbook: Resolver port unavailable");
		}
	}

	AddressResolver::~AddressResolver ()
	{
		m_State->stopped.store (true, std::memory_order_release);
		// The callback retains only shared state, never this resolver. Reset()
		// returning false means it ran inside a receiver callback; that only
		// deactivates the slot, and the in-flight invocation keeps the state
		// alive after this destructor returns.
		(void)m_RequestReceiver.Reset ();
	}

	void AddressResolver::HandleRequest (const std::shared_ptr<detail::AddressResolverState> & state,
		const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (!state || !buf || state->stopped.load (std::memory_order_acquire)) return;
		auto datagram = state->datagrams.lock ();
		if (!datagram) return;
		if (len < 9 || len < buf[8] + 9U)
		{
			LogPrint (eLogError, "Addressbook: Address request is too short ", len);
			return;
		}
		// read requested address
		uint8_t l = buf[8];
		char address[256];
		memcpy (address, buf + 9, l);
		address[l] = 0;
		// The requested name comes from an unauthenticated peer. Log only the
		// operation and its length: the bytes may carry control characters
		// and are never needed for diagnosis.
		LogPrint (eLogDebug, "Addressbook: Address request for a ", static_cast<int> (l), "-byte name");
		// send response
		uint8_t response[44];
		memset (response, 0, 4); // reserved
		memcpy (response + 4, buf + 4, 4); // nonce
		i2p::data::IdentHash ident;
		bool found = false;
		{
			// AddAddress() runs on the address-book owner while this callback
			// runs on the destination service: the lookup must be guarded and
			// the answer copied out before the datagram is sent.
			std::lock_guard<std::mutex> lock (state->mutex);
			auto it = state->addresses.find (NormalizeHostName (std::string_view (address, l)));
			if (it != state->addresses.end ())
			{
				ident = it->second;
				found = true;
			}
		}
		if (found)
			memcpy (response + 8, ident, 32); // ident
		else
			memset (response + 8, 0, 32); // not found
		memset (response + 40, 0, 4); // set expiration time to zero
		i2p::datagram::DatagramDelivery delivery;
		delivery.cancellation = std::shared_ptr<std::atomic<bool>> (state, &state->stopped);
		delivery.deadline = i2p::datagram::DatagramDelivery::Clock::now ()
			+ std::chrono::seconds (detail::AddressLookupRequests::TIMEOUT_SECONDS);
		datagram->SendDatagramTo (response, sizeof (response), from.GetIdentHash (), toPort, fromPort,
			state->version, delivery);
	}

	void AddressResolver::AddAddress (const std::string & name, const i2p::data::IdentHash & ident)
	{
		if (!m_State) return;
		std::lock_guard<std::mutex> lock (m_State->mutex);
		m_State->addresses[NormalizeHostName (name)] = ident;
	}

}
}
