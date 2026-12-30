/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Blocklist.
 *
 * Implements explicit operator blocklist reload, the Java-compatible
 * bounded line parser, immutable snapshot queries and the bounded
 * in-memory runtime-ban set.
 *
 * No reload watcher, country feeds or persisted runtime bans.
 * Skip hostnames so startup and reload never depend on DNS.
 *
 */

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <cerrno>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>

#include <boost/system/error_code.hpp>
#include <openssl/evp.h>

#include "AtomicSharedPtr.h"
#include "Blocklist.h"
#include "Config.h"
#include "FS.h"
#include "Log.h"
#include "Modern.h"
#include "util.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace i2p
{
namespace data
{
	namespace
	{
		constexpr std::string_view DEFAULT_BLOCKLIST_FILE = "blocklist.txt";

		std::mutex g_LoadMutex;
		bool g_LoadAttempted = false, g_Disabled = false;
		std::atomic<bool> g_Enabled { false };
		std::filesystem::path g_Source;
		bool g_Detail = false;
		i2p::util::AtomicSharedPtr<const OperatorBlocklistSnapshot> g_Snapshot;
		i2p::util::AtomicSharedPtr<const RegionPolicy> g_Regions;

		// Runtime bans are a small administrative escape hatch, not a second
		// blocklist file. The count lets the profile hot path avoid the mutex
		// when the set is empty.
		std::mutex g_RuntimeBansMutex;
		std::unordered_set<IdentHash> g_RuntimeBans;
		std::atomic<size_t> g_RuntimeBanCount { 0 };
		std::atomic<bool> g_RuntimeBanFullLogged { false };
		std::mutex g_SybilBansMutex;
		std::unordered_map<IdentHash, uint64_t> g_SybilBans;
		std::atomic<size_t> g_SybilBanCount { 0 };
		// Exact-address Sybil bans are independent of the immutable
		// operator snapshot and of administrative runtime bans. The
		// count is an atomic fast-path gate; all entries stay under the
		// single mutex and are bounded by the two family caps.
		std::mutex g_SybilAddressBansMutex;
		std::unordered_map<uint32_t, uint64_t> g_SybilIpv4Bans;
		std::unordered_map<std::array<uint8_t, 16>, uint64_t, OperatorBlocklistIPv6Hash> g_SybilIpv6Bans;
		std::atomic<size_t> g_SybilAddressBanCount { 0 };

		uint64_t NowMilliseconds ()
		{
			return static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::milliseconds> (
				std::chrono::system_clock::now ().time_since_epoch ())
					.count ());
		}

		bool LooksLikeHostname (std::string_view value)
		{
			if (value.empty ()) return false;
			bool hasAlpha = false;
			for (char c : value)
			{
				const auto byte = static_cast<unsigned char> (c);
				if (std::isalpha (byte))
					hasAlpha = true;
				else if (!std::isdigit (byte) && c != '.' && c != '-')
					return false;
			}
			return hasAlpha;
		}

		bool ContainsWhitespace (std::string_view value)
		{
			for (char c : value)
				if (std::isspace (static_cast<unsigned char> (c))) return true;
			return false;
		}

		i2p::expected<uint32_t, std::string_view> ParseIpv4Literal (std::string_view text)
		{
			if (text.empty ()) return i2p::unexpected<std::string_view> ("empty IPv4 address");
			uint32_t result = 0;
			size_t parts = 0;
			size_t offset = 0;
			while (true)
			{
				const auto dot = text.find ('.', offset);
				const auto part
					= text.substr (offset, dot == std::string_view::npos ? std::string_view::npos : dot - offset);
				if (part.empty () || part.size () > 3) return i2p::unexpected<std::string_view> ("invalid IPv4 octet");
				uint32_t octet = 0;
				const auto [end, ec] = std::from_chars (part.data (), part.data () + part.size (), octet);
				if (ec != std::errc () || end != part.data () + part.size () || octet > 255)
					return i2p::unexpected<std::string_view> ("invalid IPv4 octet");
				result = (result << 8) | octet;
				++parts;
				if (dot == std::string_view::npos) break;
				if (parts >= 4) return i2p::unexpected<std::string_view> ("too many IPv4 octets");
				offset = dot + 1;
			}
			if (parts != 4) return i2p::unexpected<std::string_view> ("IPv4 address needs four octets");
			return result;
		}

		i2p::expected<unsigned, std::string_view> ParseCidrMask (std::string_view text)
		{
			if (text.empty () || text.size () > 2) return i2p::unexpected<std::string_view> ("invalid CIDR mask");
			unsigned mask = 0;
			const auto [end, ec] = std::from_chars (text.data (), text.data () + text.size (), mask);
			if (ec != std::errc () || end != text.data () + text.size () || mask < 3 || mask > 32)
				return i2p::unexpected<std::string_view> ("CIDR mask must be between 3 and 32");
			return mask;
		}

		i2p::expected<std::array<uint8_t, 16>, std::string_view> ParseIpv6Literal (std::string_view payload)
		{
			// An on-disk IPv6 entry replaces ':' with ';' because the last ':'
			// separates an optional reason. No ranges, zone identifiers or
			// whitespace are accepted.
			if (payload.find ('/') != std::string_view::npos || payload.find ('-') != std::string_view::npos)
				return i2p::unexpected<std::string_view> ("IPv6 ranges and CIDR prefixes are not supported");
			if (payload.find ('%') != std::string_view::npos)
				return i2p::unexpected<std::string_view> ("IPv6 zone identifiers are not supported");
			std::string text (payload);
			std::replace (text.begin (), text.end (), ';', ':');
			boost::system::error_code ec;
			const auto address = boost::asio::ip::make_address_v6 (text, ec);
			if (ec) return i2p::unexpected<std::string_view> ("invalid IPv6 literal");
			return address.to_bytes ();
		}

		bool IsIpv4Mapped (const std::array<uint8_t, 16> & bytes)
		{
			for (size_t i = 0; i < 10; ++i)
				if (bytes[i]) return false;
			return bytes[10] == 0xFF && bytes[11] == 0xFF;
		}

		// Represent an IPv4-mapped IPv6 input as plain IPv4 so both
		// families share one table entry and one cap.
		boost::asio::ip::address NormalizeSybilAddress (const boost::asio::ip::address & address)
		{
			if (!address.is_v6 ()) return address;
			const auto v6 = address.to_v6 ();
			if (!v6.is_v4_mapped ()) return address;
			const auto bytes = v6.to_bytes ();
			const boost::asio::ip::address_v4::bytes_type v4 { bytes[12], bytes[13], bytes[14], bytes[15] };
			return boost::asio::ip::address_v4 (v4);
		}

		// Read one boolean option with an explicit fallback. GetOption()
		// writes a default-constructed value when the key is absent, so the
		// fallback must be restored from its return value rather than the
		// mapped value.
		bool GetBooleanOption (const char * name, bool fallback)
		{
			bool value = fallback;
			if (!i2p::config::GetOption (name, value)) return fallback;
			return value;
		}
	} // namespace

	size_t OperatorBlocklistIPv6Hash::operator() (const std::array<uint8_t, 16> & value) const noexcept
	{
		// FNV-1a over the exact 16-byte address keeps the hash stable across
		// platforms and avoids relying on a compiler-provided byte hash.
		size_t hash = static_cast<size_t> (1469598103934665603ull);
		for (uint8_t byte : value)
		{
			hash ^= byte;
			hash *= static_cast<size_t> (1099511628211ull);
		}
		return hash;
	}

	bool IsOperatorBlocklistLineLengthAllowed (size_t length) noexcept
	{
		return length <= OPERATOR_BLOCKLIST_MAX_LINE_LENGTH;
	}

	bool IsOperatorBlocklistFileSizeAllowed (uint64_t size) noexcept
	{
		return size <= OPERATOR_BLOCKLIST_MAX_FILE_SIZE;
	}

	i2p::expected<OperatorBlocklistEntry, std::string_view> ParseOperatorBlocklistLine (std::string_view line)
	{
		OperatorBlocklistEntry entry;
		if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
		if (!IsOperatorBlocklistLineLengthAllowed (line.size ()))
			return i2p::unexpected<std::string_view> ("blocklist line exceeds 1024 bytes");
		if (line.find ('\0') != std::string_view::npos)
			return i2p::unexpected<std::string_view> ("blocklist line contains a NUL byte");
		if (line.empty ()) return entry; // Empty
		// A '#' is a comment only in column 1. Anywhere else it is ordinary
		// text and the line will fail to parse, matching Java.
		if (line.front () == '#')
		{
			entry.kind = OperatorBlocklistEntryKind::Comment;
			return entry;
		}

		const auto colon = line.rfind (':');
		const auto payload = colon == std::string_view::npos ? line : line.substr (colon + 1);
		if (payload.empty ()) return i2p::unexpected<std::string_view> ("missing entry after reason prefix");
		if (ContainsWhitespace (payload)) return i2p::unexpected<std::string_view> ("whitespace in blocklist entry");
		if (colon != std::string_view::npos) entry.reason = line.substr (0, colon);

		// Semicolon form is checked before the 44-character hash form: ';'
		// cannot occur in Base64, so there is no ambiguity, and an exactly
		// 44-character IPv6 literal is not silently treated as a bad hash.
		if (payload.find (';') != std::string_view::npos)
		{
			auto address = ParseIpv6Literal (payload);
			if (!address) return i2p::unexpected<std::string_view> (address.error ());
			entry.kind = OperatorBlocklistEntryKind::Ipv6Address;
			entry.ipv6 = *address;
			return entry;
		}

		if (payload.size () == 44 && payload.find ('.') == std::string_view::npos)
		{
			IdentHash hash;
			if (hash.FromBase64 (payload) != IdentHash::len)
				return i2p::unexpected<std::string_view> ("invalid 44-character router hash");
			entry.kind = OperatorBlocklistEntryKind::RouterHash;
			entry.routerHash = hash;
			return entry;
		}

		// IPv4 range, CIDR or single address.
		const auto dash = payload.find ('-');
		if (dash != std::string_view::npos)
		{
			auto from = ParseIpv4Literal (payload.substr (0, dash));
			auto to = ParseIpv4Literal (payload.substr (dash + 1));
			if (from && to)
			{
				if (*to < *from) return i2p::unexpected<std::string_view> ("backwards IPv4 range");
				entry.kind = OperatorBlocklistEntryKind::Ipv4Range;
				entry.from = *from;
				entry.to = *to;
				return entry;
			}
			// A hyphenated hostname is a documented skip; only numeric garbage
			// reaches the generic rejection below.
		}
		else
		{
			const auto slash = payload.find ('/');
			if (slash != std::string_view::npos)
			{
				auto address = ParseIpv4Literal (payload.substr (0, slash));
				if (!address) return i2p::unexpected<std::string_view> (address.error ());
				auto mask = ParseCidrMask (payload.substr (slash + 1));
				if (!mask) return i2p::unexpected<std::string_view> (mask.error ());
				// Java Blocklist.java masks the start and sets the low
				// 32-mask bits of the address.
				const uint32_t hostMask = *mask == 32 ? 0 : (0xFFFFFFFFu >> *mask);
				entry.kind = OperatorBlocklistEntryKind::Ipv4Range;
				entry.from = *address & ~hostMask;
				entry.to = entry.from | hostMask;
				return entry;
			}

			auto address = ParseIpv4Literal (payload);
			if (address)
			{
				entry.kind = OperatorBlocklistEntryKind::Ipv4Range;
				entry.from = entry.to = *address;
				return entry;
			}
		}

		// Java resolves a hostname at list-read time. Never perform DNS here:
		// a deterministic skip cannot be controlled by a hostile resolver.
		if (LooksLikeHostname (payload))
		{
			entry.kind = OperatorBlocklistEntryKind::HostnameSkipped;
			return entry;
		}
		return i2p::unexpected<std::string_view> ("invalid blocklist entry");
	}

	bool OperatorBlocklistSnapshot::IsAddressBlocked (uint32_t ipv4) const
	{
		// The ranges are sorted by `from` and merged, so the candidate range
		// is the last one starting at or before the address.
		const auto it = std::upper_bound (m_Ipv4Ranges.begin (), m_Ipv4Ranges.end (), ipv4,
			[] (uint32_t value, const std::pair<uint32_t, uint32_t> & range) { return value < range.first; });
		if (it == m_Ipv4Ranges.begin ()) return false;
		const auto & range = *std::prev (it);
		return ipv4 <= range.second;
	}

	bool OperatorBlocklistSnapshot::IsAddressBlocked (const std::array<uint8_t, 16> & ipv6) const
	{
		return m_Ipv6Addresses.contains (ipv6);
	}

	bool OperatorBlocklistSnapshot::IsAddressBlocked (const boost::asio::ip::address & address) const
	{
		if (address.is_v4 ()) return IsAddressBlocked (address.to_v4 ().to_uint ());
		if (!address.is_v6 ()) return false;
		const auto bytes = address.to_v6 ().to_bytes ();
		// An IPv4-mapped IPv6 peer must not bypass an IPv4 range entry.
		if (IsIpv4Mapped (bytes))
		{
			const uint32_t ipv4 = (static_cast<uint32_t> (bytes[12]) << 24) | (static_cast<uint32_t> (bytes[13]) << 16)
				| (static_cast<uint32_t> (bytes[14]) << 8) | bytes[15];
			if (IsAddressBlocked (ipv4)) return true;
		}
		return m_Ipv6Addresses.contains (bytes);
	}

	bool OperatorBlocklistSnapshot::ContainsRouter (const IdentHash & routerHash) const
	{
		return m_RouterHashes.contains (routerHash);
	}

	void OperatorBlocklistBuilder::RetainDiagnosticReason (std::string_view reason)
	{
		if (!m_RetainDiagnosticReasons) return;
		if (m_DiagnosticReasons.size () >= OPERATOR_BLOCKLIST_MAX_DIAGNOSTIC_REASONS) return;
		const size_t length = std::min (reason.size (), OPERATOR_BLOCKLIST_MAX_REASON_LENGTH);
		m_DiagnosticReasons.emplace_back (reason.substr (0, length));
	}

	bool OperatorBlocklistBuilder::AddEntry (const OperatorBlocklistEntry & entry)
	{
		switch (entry.kind)
		{
		case OperatorBlocklistEntryKind::Ipv4Range:
			if (m_Ipv4Ranges.size () >= OPERATOR_BLOCKLIST_MAX_IPV4_RANGES)
			{
				++m_RangeCapHits;
				return false;
			}
			m_Ipv4Ranges.emplace_back (entry.from, entry.to);
			return true;
		case OperatorBlocklistEntryKind::Ipv6Address:
			if (m_Ipv6Addresses.size () >= OPERATOR_BLOCKLIST_MAX_IPV6_ADDRESSES
				&& !m_Ipv6Addresses.contains (entry.ipv6))
			{
				++m_AddressCapHits;
				return false;
			}
			m_Ipv6Addresses.insert (entry.ipv6);
			return true;
		case OperatorBlocklistEntryKind::RouterHash:
			if (m_RouterHashes.size () >= OPERATOR_BLOCKLIST_MAX_ROUTER_HASHES
				&& !m_RouterHashes.contains (entry.routerHash))
			{
				++m_HashCapHits;
				return false;
			}
			m_RouterHashes.insert (entry.routerHash);
			return true;
		default: return false;
		}
	}

	bool OperatorBlocklistBuilder::AddLine (std::string_view line)
	{
		auto parsed = ParseOperatorBlocklistLine (line);
		if (!parsed)
		{
			++m_RejectedLines;
			RetainDiagnosticReason (line);
			return false;
		}
		if (parsed->kind == OperatorBlocklistEntryKind::HostnameSkipped)
		{
			++m_SkippedHostnames;
			RetainDiagnosticReason (line);
			return true;
		}
		if (parsed->kind == OperatorBlocklistEntryKind::Empty || parsed->kind == OperatorBlocklistEntryKind::Comment)
			return true;
		if (!AddEntry (*parsed))
		{
			RetainDiagnosticReason (line);
			return false;
		}
		return true;
	}

	std::shared_ptr<const OperatorBlocklistSnapshot> OperatorBlocklistBuilder::Build ()
	{
		std::ranges::sort (m_Ipv4Ranges);
		std::vector<std::pair<uint32_t, uint32_t>> merged;
		merged.reserve (m_Ipv4Ranges.size ());
		for (const auto & range : m_Ipv4Ranges)
		{
			if (!merged.empty ()
				&& static_cast<uint64_t> (range.first) <= static_cast<uint64_t> (merged.back ().second) + 1)
			{
				// Coalesce overlapping and adjacent ranges. The uint64 compare
				// avoids wrapping when the previous range ends at 255.255.255.255.
				if (range.second > merged.back ().second) merged.back ().second = range.second;
			}
			else
				merged.push_back (range);
		}

		auto snapshot = std::make_shared<OperatorBlocklistSnapshot> ();
		snapshot->m_Ipv4Ranges = std::move (merged);
		snapshot->m_Ipv6Addresses = std::move (m_Ipv6Addresses);
		snapshot->m_RouterHashes = std::move (m_RouterHashes);
		return snapshot;
	}

	namespace
	{
		// The configured directory hierarchy is administrator-owned.
		// OpenBSD may unveil just the file. Do not require directory
		// access or follow a replaced leaf.
		bool ReadSource (const std::filesystem::path & source, std::string & contents)
		{
#ifdef _WIN32
			const auto file = CreateFileW (source.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (file == INVALID_HANDLE_VALUE) return false;
			auto closeFile = modern::ScopeExit ([file] { CloseHandle (file); });
			BY_HANDLE_FILE_INFORMATION info { };
			if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
				|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				|| info.nNumberOfLinks != 1 || info.nFileSizeHigh
				|| !IsOperatorBlocklistFileSizeAllowed (info.nFileSizeLow))
				return false;
			contents.resize (info.nFileSizeLow);
			DWORD used = 0;
			return ReadFile (file, contents.data (), info.nFileSizeLow, &used, nullptr) && used == info.nFileSizeLow;
#else
			const int file = ::open (source.c_str (), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
			if (file < 0) return false;
			auto closeFile = modern::ScopeExit ([file] { ::close (file); });
			struct stat before { }, after { };
			if (fstat (file, &before) || !S_ISREG (before.st_mode) || before.st_nlink != 1 || before.st_size < 0
				|| !IsOperatorBlocklistFileSizeAllowed (static_cast<uint64_t> (before.st_size)))
				return false;
			contents.resize (static_cast<size_t> (before.st_size));
			for (size_t used = 0; used < contents.size ();)
			{
				const auto count = ::read (file, contents.data () + used, contents.size () - used);
				if (count < 0 && errno == EINTR) continue;
				if (count <= 0) return false;
				used += static_cast<size_t> (count);
			}
			if (fstat (file, &after) || after.st_nlink != 1 || after.st_size != before.st_size
				|| after.st_mtime != before.st_mtime || after.st_ctime != before.st_ctime)
				return false;
#ifdef __APPLE__
			return after.st_mtimespec.tv_nsec == before.st_mtimespec.tv_nsec
				&& after.st_ctimespec.tv_nsec == before.st_ctimespec.tv_nsec;
#else
			return after.st_mtim.tv_nsec == before.st_mtim.tv_nsec && after.st_ctim.tv_nsec == before.st_ctim.tv_nsec;
#endif
#endif
		}

		bool PublishSource (bool reload)
		{
			std::string contents;
			if (!ReadSource (g_Source, contents) || contents.find ('\0') != std::string::npos) return false;
			// A truncated final address can still parse as a valid
			// shorter address. Require terminated records for reload.
			if (reload && (contents.empty () || contents.back () != '\n')) return false;
			OperatorBlocklistBuilder builder (g_Detail);
			size_t offset = 0;
			while (offset < contents.size ())
			{
				auto end = contents.find ('\n', offset);
				if (end == std::string::npos) end = contents.size ();
				if (!builder.AddLine (std::string_view (contents).substr (offset, end - offset)) && reload)
					return false;
				offset = end + 1;
			}
			auto snapshot = builder.Build ();
			if (reload && !snapshot->GetNumIPv4Ranges () && !snapshot->GetNumIPv6Addresses ()
				&& !snapshot->GetNumRouterHashes ())
				return false;
			if (builder.GetSkippedHostnames () || builder.GetRejectedLines () || builder.GetRangeCapHits ()
				|| builder.GetHashCapHits () || builder.GetAddressCapHits ())
				LogPrint (eLogWarning, "Blocklist: Skipped hostnames ", builder.GetSkippedHostnames (),
					", rejected lines ", builder.GetRejectedLines (), ", over capacity ",
					builder.GetRangeCapHits () + builder.GetHashCapHits () + builder.GetAddressCapHits ());
			g_Snapshot.Store (std::move (snapshot));
			return true;
		}
	}

	std::shared_ptr<const RegionPolicy> RegionPolicy::Parse (std::string_view table, std::string_view codes)
	{
		const auto valid = [] (std::string_view code)
		{ return code.size () == 2 && code.find_first_not_of ("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == code.npos; };
		if (codes.empty () || codes.size () > 767 || codes.back () == ',' || table.empty ()
			|| table.size () > OPERATOR_BLOCKLIST_MAX_FILE_SIZE || table.back () != '\n'
			|| table.find_first_of ("\r%") != table.npos || table.find ('\0') != table.npos)
			return { };
		std::unordered_set<std::string_view> excluded;
		while (!codes.empty ())
		{
			const auto comma = codes.find (',');
			const auto code = codes.substr (0, comma);
			if (!valid (code) || !excluded.insert (code).second) return { };
			if (comma == codes.npos) break;
			codes.remove_prefix (comma + 1);
		}
		auto result = std::make_shared<RegionPolicy> ();
		auto unmatched = excluded;
		while (!table.empty ())
		{
			const auto line = table.substr (0, table.find ('\n'));
			table.remove_prefix (line.size () + 1);
			if (line.size () > 64 || line.size () < 7 || line[2] != ' ' || !valid (line.substr (0, 2))
				|| result->Count () >= 262144)
				return { };
			const auto slash = line.find ('/');
			if (slash == line.npos || slash <= 3) return { };
			const auto prefix = line.substr (slash + 1);
			unsigned bits = 0;
			const auto end = prefix.data () + prefix.size ();
			auto parsed = std::from_chars (prefix.data (), end, bits);
			if (parsed.ec != std::errc { } || parsed.ptr != end || !bits) return { };
			boost::system::error_code ec;
			const auto address = boost::asio::ip::make_address (std::string (line.substr (3, slash - 3)), ec);
			if (ec) return { };
			const unsigned width = address.is_v4 () ? 32 : 128;
			if (bits > width) return { };
			Range range { };
			if (address.is_v4 ())
			{
				const auto bytes = address.to_v4 ().to_bytes ();
				std::copy (bytes.begin (), bytes.end (), range.first.begin ());
			}
			else
				range.first = address.to_v6 ().to_bytes ();
			range.last = range.first;
			for (auto bit = bits; bit < width; ++bit)
			{
				const auto mask = static_cast<uint8_t> (128U >> (bit % 8));
				if (range.first[bit / 8] & mask) return { };
				range.last[bit / 8] |= mask;
			}
			const auto code = line.substr (0, 2);
			range.excluded = excluded.contains (code);
			unmatched.erase (code);
			(address.is_v4 () ? result->m_V4 : result->m_V6).push_back (range);
		}
		if (!unmatched.empty ()) return { };
		for (auto * ranges : { &result->m_V4, &result->m_V6 })
		{
			std::sort (
				ranges->begin (), ranges->end (), [] (const Range & a, const Range & b) { return a.first < b.first; });
			for (size_t i = 1; i < ranges->size (); ++i)
				if ((*ranges)[i].first <= (*ranges)[i - 1].last) return { };
			std::erase_if (*ranges, [] (const Range & range) { return !range.excluded; });
		}
		return result;
	}

	bool RegionPolicy::Excludes (const boost::asio::ip::address & address) const
	{
		Key key { };
		bool v4 = address.is_v4 ();
		if (v4)
		{
			const auto bytes = address.to_v4 ().to_bytes ();
			std::copy (bytes.begin (), bytes.end (), key.begin ());
		}
		else
		{
			key = address.to_v6 ().to_bytes ();
			if (IsIpv4Mapped (key))
			{
				std::copy (key.begin () + 12, key.end (), key.begin ());
				std::fill (key.begin () + 4, key.end (), 0);
				v4 = true;
			}
		}
		const auto & ranges = v4 ? m_V4 : m_V6;
		const auto it = std::lower_bound (ranges.begin (), ranges.end (), key,
			[] (const Range & range, const Key & value) { return range.last < value; });
		return it != ranges.end () && it->first <= key;
	}

	std::shared_ptr<const RegionPolicy> GetRegionPolicy ()
	{
		return g_Regions.Load ();
	}

	bool LoadRegionPolicy ()
	{
		std::string codes, digest;
		i2p::config::GetOption ("blocklist.regions", codes);
		i2p::config::GetOption ("blocklist.regionsha256", digest);
		if (codes.empty () && digest.empty ())
		{
			g_Regions.Store (nullptr);
			return true;
		}
		std::string table;
		if (codes.empty () || digest.size () != 64 || !i2p::fs::HasDataDirectoryName ()
			|| !ReadSource (i2p::fs::DataDirPath ("regions.txt"), table))
			return false;
		std::array<unsigned char, 32> hash { };
		unsigned size = 0;
		if (EVP_Digest (table.data (), table.size (), hash.data (), &size, EVP_sha256 (), nullptr) != 1
			|| size != hash.size ())
			return false;
		constexpr std::string_view hex = "0123456789abcdef";
		for (size_t i = 0; i < hash.size (); ++i)
			if (digest[2 * i] != hex[hash[i] >> 4] || digest[2 * i + 1] != hex[hash[i] & 15]) return false;
		auto policy = RegionPolicy::Parse (table, codes);
		if (!policy) return false;
		g_Regions.Store (std::move (policy));
		return true;
	}

	bool LoadOperatorBlocklist ()
	{
		std::lock_guard lock (g_LoadMutex);
		if (g_LoadAttempted) return g_Disabled || static_cast<bool> (g_Snapshot.Load ());
		g_LoadAttempted = true;
		g_Snapshot.Store (nullptr);
		g_Disabled = !GetBooleanOption ("blocklist.enable", true);
		if (g_Disabled) return true;

		std::string configured;
		i2p::config::GetOption ("blocklist.file", configured);
		const bool custom = !configured.empty ();
		if (!custom) configured = DEFAULT_BLOCKLIST_FILE;
		if (configured.size () > 4096 || configured.find ('\0') != std::string::npos) return false;
		std::filesystem::path path (configured);
		if (path.is_relative ())
		{
			if (path.has_root_path () || !i2p::fs::HasDataDirectoryName ()) return false;
			for (const auto & component : path)
				if (component == "..") return false;
			path = std::filesystem::path (i2p::fs::GetDataDir ()) / path;
		}
		std::error_code ec;
		path = std::filesystem::absolute (path, ec);
		if (ec || !path.has_filename () || path.native ().size () > 4096) return false;
#ifdef _WIN32
		if (path.relative_path ().native ().find (L':') != std::wstring::npos) return false;
#endif
		g_Source = std::move (path);
		g_Detail = GetBooleanOption ("blocklist.detail", false);
		g_Enabled.store (true);
		if (PublishSource (false)) return true;
		LogPrint (custom ? eLogWarning : eLogInfo, "Blocklist: Startup list unavailable");
		return false;
	}

	bool ReloadOperatorBlocklist ()
	{
		std::lock_guard lock (g_LoadMutex);
		if (!g_Enabled.load ()) return false;
		try
		{
			return PublishSource (true);
		}
		catch (...)
		{
			return false;
		}
	}

	void StopOperatorBlocklist ()
	{
		std::lock_guard lock (g_LoadMutex);
		g_Enabled.store (false);
		g_LoadAttempted = false;
		g_Source.clear ();
	}

	std::shared_ptr<const OperatorBlocklistSnapshot> GetOperatorBlocklistSnapshot ()
	{
		return g_Snapshot.Load ();
	}

	bool IsOperatorBlockedAddress (const boost::asio::ip::address & address)
	{
		if (auto policy = GetRegionPolicy (); policy && policy->Excludes (address)) return true;
		auto snapshot = g_Snapshot.Load ();
		return snapshot && snapshot->IsAddressBlocked (address);
	}

	bool IsSybilAddressBanEligible (const boost::asio::ip::address & address) noexcept
	{
		try
		{
			if (address.is_unspecified () || address.is_loopback () || address.is_multicast ()) return false;
			const auto normalized = NormalizeSybilAddress (address);
			if (!normalized.is_v4 () && !normalized.is_v6 ()) return false;
			// Project reserved ranges already include private, link-local,
			// documentation, CGNAT, multicast and broadcast space; an
			// IPv4-mapped address was normalized before this check.
			return !i2p::util::net::IsInReservedRange (normalized);
		}
		catch (...)
		{
			return false;
		}
	}

	bool AddSybilAddressBan (const boost::asio::ip::address & address, uint64_t expiresAtMs,
		std::span<const boost::asio::ip::address> ownAddresses)
	{
		const auto now = NowMilliseconds ();
		if (expiresAtMs <= now) return false;
		const auto normalized = NormalizeSybilAddress (address);
		if (!IsSybilAddressBanEligible (normalized)) return false;
		for (const auto & own : ownAddresses)
		{
			if (own.is_unspecified ()) continue;
			if (NormalizeSybilAddress (own) == normalized) return false;
		}
		std::lock_guard<std::mutex> lock (g_SybilAddressBansMutex);
		for (auto it = g_SybilIpv4Bans.begin (); it != g_SybilIpv4Bans.end ();)
		{
			if (it->second <= now)
				it = g_SybilIpv4Bans.erase (it);
			else
				++it;
		}
		for (auto it = g_SybilIpv6Bans.begin (); it != g_SybilIpv6Bans.end ();)
		{
			if (it->second <= now)
				it = g_SybilIpv6Bans.erase (it);
			else
				++it;
		}
		bool accepted = false;
		if (normalized.is_v4 ())
		{
			const uint32_t key = normalized.to_v4 ().to_uint ();
			auto it = g_SybilIpv4Bans.find (key);
			if (it == g_SybilIpv4Bans.end ())
			{
				if (g_SybilIpv4Bans.size () >= OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS)
				{
					g_SybilAddressBanCount.store (
						g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size (), std::memory_order_release);
					return false;
				}
				g_SybilIpv4Bans.emplace (key, expiresAtMs);
				accepted = true;
			}
			else
			{
				// Max expiry wins: a shorter refresh cannot weaken an
				// existing unexpired ban.
				if (expiresAtMs > it->second) it->second = expiresAtMs;
				accepted = true;
			}
		}
		else if (normalized.is_v6 ())
		{
			const auto key = normalized.to_v6 ().to_bytes ();
			auto it = g_SybilIpv6Bans.find (key);
			if (it == g_SybilIpv6Bans.end ())
			{
				if (g_SybilIpv6Bans.size () >= OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS)
				{
					g_SybilAddressBanCount.store (
						g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size (), std::memory_order_release);
					return false;
				}
				g_SybilIpv6Bans.emplace (key, expiresAtMs);
				accepted = true;
			}
			else
			{
				if (expiresAtMs > it->second) it->second = expiresAtMs;
				accepted = true;
			}
		}
		g_SybilAddressBanCount.store (g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size (), std::memory_order_release);
		return accepted;
	}

	bool RemoveSybilAddressBan (const boost::asio::ip::address & address)
	{
		const auto normalized = NormalizeSybilAddress (address);
		std::lock_guard<std::mutex> lock (g_SybilAddressBansMutex);
		bool removed = false;
		if (normalized.is_v4 ())
			removed = g_SybilIpv4Bans.erase (normalized.to_v4 ().to_uint ()) > 0;
		else if (normalized.is_v6 ())
			removed = g_SybilIpv6Bans.erase (normalized.to_v6 ().to_bytes ()) > 0;
		if (removed)
			g_SybilAddressBanCount.store (g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size (), std::memory_order_release);
		return removed;
	}

	bool IsSybilAddressBanned (const boost::asio::ip::address & address)
	{
		if (g_SybilAddressBanCount.load (std::memory_order_acquire) == 0) return false;
		const auto normalized = NormalizeSybilAddress (address);
		const auto now = NowMilliseconds ();
		std::lock_guard<std::mutex> lock (g_SybilAddressBansMutex);
		if (normalized.is_v4 ())
		{
			auto it = g_SybilIpv4Bans.find (normalized.to_v4 ().to_uint ());
			if (it == g_SybilIpv4Bans.end ()) return false;
			if (it->second > now) return true;
			g_SybilIpv4Bans.erase (it);
		}
		else if (normalized.is_v6 ())
		{
			auto it = g_SybilIpv6Bans.find (normalized.to_v6 ().to_bytes ());
			if (it == g_SybilIpv6Bans.end ()) return false;
			if (it->second > now) return true;
			g_SybilIpv6Bans.erase (it);
		}
		else
			return false;
		g_SybilAddressBanCount.store (g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size (), std::memory_order_release);
		return false;
	}

	bool HasSybilAddressBans () noexcept
	{
		return g_SybilAddressBanCount.load (std::memory_order_acquire) != 0;
	}

	size_t ClearSybilAddressBans ()
	{
		std::lock_guard<std::mutex> lock (g_SybilAddressBansMutex);
		const size_t removed = g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size ();
		g_SybilIpv4Bans.clear ();
		g_SybilIpv6Bans.clear ();
		g_SybilAddressBanCount.store (0, std::memory_order_release);
		return removed;
	}

	size_t GetSybilAddressBanCount ()
	{
		if (g_SybilAddressBanCount.load (std::memory_order_acquire) == 0) return 0;
		const auto now = NowMilliseconds ();
		std::lock_guard<std::mutex> lock (g_SybilAddressBansMutex);
		for (auto it = g_SybilIpv4Bans.begin (); it != g_SybilIpv4Bans.end ();)
		{
			if (it->second <= now)
				it = g_SybilIpv4Bans.erase (it);
			else
				++it;
		}
		for (auto it = g_SybilIpv6Bans.begin (); it != g_SybilIpv6Bans.end ();)
		{
			if (it->second <= now)
				it = g_SybilIpv6Bans.erase (it);
			else
				++it;
		}
		const size_t count = g_SybilIpv4Bans.size () + g_SybilIpv6Bans.size ();
		g_SybilAddressBanCount.store (count, std::memory_order_release);
		return count;
	}

	bool IsBlockedAddress (const boost::asio::ip::address & address)
	{
		return IsOperatorBlockedAddress (address) || IsSybilAddressBanned (address);
	}

	bool IsOperatorBlockedRouter (const IdentHash & hash)
	{
		auto snapshot = g_Snapshot.Load ();
		return snapshot && snapshot->ContainsRouter (hash);
	}

	bool IsSybilRouterBanned (const IdentHash & hash)
	{
		if (g_SybilBanCount.load (std::memory_order_acquire) == 0) return false;
		std::lock_guard<std::mutex> lock (g_SybilBansMutex);
		auto it = g_SybilBans.find (hash);
		if (it == g_SybilBans.end ()) return false;
		if (it->second > NowMilliseconds ()) return true;
		g_SybilBans.erase (it);
		g_SybilBanCount.store (g_SybilBans.size (), std::memory_order_release);
		return false;
	}

	bool IsRuntimeRouterBanned (const IdentHash & hash)
	{
		if (g_RuntimeBanCount.load (std::memory_order_acquire) != 0)
		{
			std::lock_guard<std::mutex> lock (g_RuntimeBansMutex);
			if (g_RuntimeBans.contains (hash)) return true;
		}
		return IsSybilRouterBanned (hash);
	}

	bool AddSybilRouterBan (const IdentHash & hash, uint64_t expiresAtMs)
	{
		const auto now = NowMilliseconds ();
		if (expiresAtMs <= now) return false;
		std::lock_guard<std::mutex> lock (g_SybilBansMutex);
		for (auto it = g_SybilBans.begin (); it != g_SybilBans.end ();)
		{
			if (it->second <= now)
				it = g_SybilBans.erase (it);
			else
				++it;
		}
		auto it = g_SybilBans.find (hash);
		if (it == g_SybilBans.end () && g_SybilBans.size () >= OPERATOR_BLOCKLIST_MAX_SYBIL_BANS)
		{
			g_SybilBanCount.store (g_SybilBans.size (), std::memory_order_release);
			return false;
		}
		g_SybilBans[hash] = expiresAtMs;
		g_SybilBanCount.store (g_SybilBans.size (), std::memory_order_release);
		return true;
	}

	bool RemoveSybilRouterBan (const IdentHash & hash)
	{
		std::lock_guard<std::mutex> lock (g_SybilBansMutex);
		const bool removed = g_SybilBans.erase (hash) > 0;
		if (removed) g_SybilBanCount.store (g_SybilBans.size (), std::memory_order_release);
		return removed;
	}

	size_t ClearSybilRouterBans ()
	{
		std::lock_guard<std::mutex> lock (g_SybilBansMutex);
		const size_t removed = g_SybilBans.size ();
		g_SybilBans.clear ();
		g_SybilBanCount.store (0, std::memory_order_release);
		return removed;
	}

	size_t GetSybilRouterBanCount ()
	{
		return g_SybilBanCount.load (std::memory_order_acquire);
	}

	bool AddRuntimeRouterBan (const IdentHash & hash)
	{
		std::lock_guard<std::mutex> lock (g_RuntimeBansMutex);
		if (g_RuntimeBans.contains (hash)) return true;
		if (g_RuntimeBans.size () >= OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS)
		{
			if (!g_RuntimeBanFullLogged.exchange (true, std::memory_order_relaxed))
				LogPrint (eLogWarning, "Blocklist: Runtime ban set is full (", OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS,
					" entries); refusing ", hash.ToBase64 ());
			return false;
		}
		g_RuntimeBans.insert (hash);
		g_RuntimeBanCount.store (g_RuntimeBans.size (), std::memory_order_release);
		return true;
	}

	bool RemoveRuntimeRouterBan (const IdentHash & hash)
	{
		std::lock_guard<std::mutex> lock (g_RuntimeBansMutex);
		const bool removed = g_RuntimeBans.erase (hash) > 0;
		if (removed) g_RuntimeBanCount.store (g_RuntimeBans.size (), std::memory_order_release);
		return removed;
	}

	size_t GetRuntimeRouterBans (std::vector<IdentHash> & out, size_t max)
	{
		out.clear ();
		std::lock_guard<std::mutex> lock (g_RuntimeBansMutex);
		out.reserve (std::min (max, g_RuntimeBans.size ()));
		for (const auto & hash : g_RuntimeBans)
		{
			if (out.size () >= max) break;
			out.push_back (hash);
		}
		return out.size ();
	}

	size_t GetRuntimeRouterBanCount ()
	{
		return g_RuntimeBanCount.load (std::memory_order_acquire);
	}

	OperatorBlocklistStats GetOperatorBlocklistStats ()
	{
		OperatorBlocklistStats stats;
		stats.enabled = g_Enabled.load ();
		auto snapshot = g_Snapshot.Load ();
		stats.loaded = static_cast<bool> (snapshot);
		if (snapshot)
		{
			stats.ipv4Ranges = snapshot->GetNumIPv4Ranges ();
			stats.ipv6Addresses = snapshot->GetNumIPv6Addresses ();
			stats.routerHashes = snapshot->GetNumRouterHashes ();
		}
		return stats;
	}
} // namespace data
} // namespace i2p
