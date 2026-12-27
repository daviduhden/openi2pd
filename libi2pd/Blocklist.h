/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Blocklist.
 *
 * Declares the operator blocklist: a bounded parser for the
 * Java-compatible blocklist file grammar, an immutable snapshot
 * published through an atomic shared pointer for concurrent reader
 * queries, a small in-memory runtime-ban set and bounded timed Sybil
 * hash/exact-address tables. Deliberately no reload watcher, DNS or
 * persisted runtime/Sybil bans. A separate pinned prefix table supports
 * optional offline regional exclusions.
 *
 */

#ifndef BLOCKLIST_H__
#define BLOCKLIST_H__

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <boost/asio/ip/address.hpp>

#include "Expected.h"
#include "Identity.h"

namespace i2p
{
namespace data
{
	// Bounds mirror Java Blocklist.java plus the hardening limits of this
	// tree. The line and file caps are checked before any per-entry work
	// so a hostile or corrupt file cannot grow the parser state without
	// limit.
	constexpr size_t OPERATOR_BLOCKLIST_MAX_LINE_LENGTH = 1024;
	constexpr uint64_t OPERATOR_BLOCKLIST_MAX_FILE_SIZE = 16 * 1024 * 1024;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_IPV4_RANGES = 262144;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_IPV6_ADDRESSES = 65536;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_ROUTER_HASHES = 65536;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS = 1024;
	// Optional Sybil scoring bans are separate from administrative runtime
	// bans, expire automatically and are never persisted.
	constexpr size_t OPERATOR_BLOCKLIST_MAX_SYBIL_BANS = 512;
	// Timed exact-address Sybil bans are a separate bounded table. The
	// per-family caps avoid evicting unexpired entries and bound memory.
	constexpr size_t OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS = 1024;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS = 256;
	// Bounded, optional reason sample retained when blocklist.detail is
	// true.
	constexpr size_t OPERATOR_BLOCKLIST_MAX_DIAGNOSTIC_REASONS = 8;
	constexpr size_t OPERATOR_BLOCKLIST_MAX_REASON_LENGTH = 256;

	struct OperatorBlocklistIPv6Hash
	{
		size_t operator() (const std::array<uint8_t, 16> & value) const noexcept;
	};

	enum class OperatorBlocklistEntryKind : uint8_t
	{
		Empty = 0,
		Comment,
		Ipv4Range, // a single IPv4 address is a range with from == to
		Ipv6Address,
		RouterHash,
		HostnameSkipped // Java would resolve it; this implementation never does DNS
	};

	/*
	 * One parsed blocklist line.
	 *
	 * `reason` is the optional `comment:` prefix before the last ':'. It
	 * is a view into the input line, so it is only valid while the caller
	 * keeps the line alive; the builder copies it only when diagnostic
	 * detail is enabled.
	 */
	struct OperatorBlocklistEntry
	{
		OperatorBlocklistEntryKind kind = OperatorBlocklistEntryKind::Empty;
		uint32_t from = 0;
		uint32_t to = 0;
		std::array<uint8_t, 16> ipv6 { };
		IdentHash routerHash { };
		std::string_view reason;
	};

	/*
	 * Parse one blocklist line.
	 *
	 * Grammar (Java Blocklist.java compatible): `#` in column 1 is a
	 * whole-line comment; `comment:...:entry` keeps everything before the
	 * last ':' as reason; `a.b.c.d`, `a.b.c.d-a.b.c.d2`, `a.b.c.d/3..32`;
	 * an IPv6 literal with ';' instead of ':' (no ranges); a 44-character
	 * Base64 router hash (32 decoded bytes). Hostnames are never resolved:
	 * they return HostnameSkipped and the caller logs one aggregate
	 * warning. An IPv6 literal written with ':' is rejected because the
	 * last ':' is the comment separator, matching Java behaviour.
	 * Malformed input is reported as a value, never as an exception; the
	 * error payload is a string_view literal with static lifetime. Only an
	 * allocation failure can throw.
	 */
	i2p::expected<OperatorBlocklistEntry, std::string_view> ParseOperatorBlocklistLine (std::string_view line);

	bool IsOperatorBlocklistLineLengthAllowed (size_t length) noexcept;
	bool IsOperatorBlocklistFileSizeAllowed (uint64_t size) noexcept;

	/*
	 * Immutable parsed blocklist.
	 *
	 * IPv4 ranges are sorted and merged (overlapping and adjacent ranges
	 * are coalesced). IPv6 entries are exact addresses. Queries never
	 * mutate the snapshot and take no lock; publication swaps the whole
	 * object.
	 */
	class OperatorBlocklistSnapshot
	{
	public:
		bool IsAddressBlocked (const boost::asio::ip::address & address) const;
		bool IsAddressBlocked (uint32_t ipv4) const;
		bool IsAddressBlocked (const std::array<uint8_t, 16> & ipv6) const;
		bool ContainsRouter (const IdentHash & routerHash) const;
		size_t GetNumIPv4Ranges () const noexcept { return m_Ipv4Ranges.size (); }
		size_t GetNumIPv6Addresses () const noexcept { return m_Ipv6Addresses.size (); }
		size_t GetNumRouterHashes () const noexcept { return m_RouterHashes.size (); }

	private:
		friend class OperatorBlocklistBuilder;

		std::vector<std::pair<uint32_t, uint32_t>> m_Ipv4Ranges; // inclusive, sorted, merged
		std::unordered_set<std::array<uint8_t, 16>, OperatorBlocklistIPv6Hash> m_Ipv6Addresses;
		std::unordered_set<IdentHash> m_RouterHashes;
	};

	/*
	 * Bounded accumulator used by the startup loader and the parser tests.
	 * AddLine() records skipped hostnames and rejected lines; the loader
	 * logs one message per class after Build() instead of one per line.
	 */
	class OperatorBlocklistBuilder
	{
	public:
		explicit OperatorBlocklistBuilder (bool retainDiagnosticReasons = false)
			: m_RetainDiagnosticReasons (retainDiagnosticReasons)
		{
		}

		// Returns false when the line was rejected or the corresponding entry
		// cap is already full. Hostname lines are accepted as a documented
		// skip.
		bool AddLine (std::string_view line);
		bool AddEntry (const OperatorBlocklistEntry & entry);

		/// Merge IPv4 ranges and freeze accumulated entries into a new
		/// immutable snapshot. Call once; do not reuse the builder
		/// afterward.
		std::shared_ptr<const OperatorBlocklistSnapshot> Build ();

		size_t GetSkippedHostnames () const noexcept { return m_SkippedHostnames; }
		size_t GetRejectedLines () const noexcept { return m_RejectedLines; }
		size_t GetRangeCapHits () const noexcept { return m_RangeCapHits; }
		size_t GetAddressCapHits () const noexcept { return m_AddressCapHits; }
		size_t GetHashCapHits () const noexcept { return m_HashCapHits; }
		size_t GetDiagnosticReasonCount () const noexcept { return m_DiagnosticReasons.size (); }
		const std::string & GetDiagnosticReason (size_t index) const { return m_DiagnosticReasons.at (index); }

	private:
		void RetainDiagnosticReason (std::string_view reason);

	private:
		bool m_RetainDiagnosticReasons;
		size_t m_SkippedHostnames = 0;
		size_t m_RejectedLines = 0;
		size_t m_RangeCapHits = 0;
		size_t m_AddressCapHits = 0;
		size_t m_HashCapHits = 0;
		std::vector<std::pair<uint32_t, uint32_t>> m_Ipv4Ranges;
		std::unordered_set<std::array<uint8_t, 16>, OperatorBlocklistIPv6Hash> m_Ipv6Addresses;
		std::unordered_set<IdentHash> m_RouterHashes;
		std::vector<std::string> m_DiagnosticReasons;
	};

	struct OperatorBlocklistStats
	{
		size_t ipv4Ranges = 0;
		size_t ipv6Addresses = 0;
		size_t routerHashes = 0;
		bool loaded = false;
		bool enabled = false;
	};

	/*
	 * Once per run, read blocklist.enable/blocklist.file/
	 * blocklist.detail from the configuration, resolves a relative path
	 * against the data directory and publishes one immutable snapshot.
	 * Idempotent: later calls return the first result without touching
	 * disk, so a failed first load stays failed until the stop helper
	 * resets process state. Call before netDb loads the router cache.
	 */
	bool LoadOperatorBlocklist ();
	/// Reread only the startup path on an administrative thread.
	/// Requires a newline-terminated file with no rejected or over-cap
	/// line and at least one usable entry. On failure retain the last
	/// complete snapshot.
	bool ReloadOperatorBlocklist ();
	/// Wait for an in-flight reload, disable reloads and clear the
	/// configured source until the next startup load.
	void StopOperatorBlocklist ();
	/// Hold one immutable version across all addresses of a peer.
	std::shared_ptr<const OperatorBlocklistSnapshot> GetOperatorBlocklistSnapshot ();

	/*
	 * Query the published snapshot. Cheap and non-blocking on the hot
	 * path. Address queries check region exclusions first, then the
	 * operator snapshot; IPv4-mapped IPv6 addresses cannot bypass
	 * IPv4 ranges.
	 */
	bool IsOperatorBlockedAddress (const boost::asio::ip::address & address);

	/// Combined address policy: existing operator/regional exclusions
	/// plus the bounded timed Sybil exact-address bans. Operator-only
	/// statistics keep using IsOperatorBlockedAddress.
	bool IsBlockedAddress (const boost::asio::ip::address & address);

	/// True only for a concrete, globally routable literal address.
	/// Rejects unspecified, loopback, multicast, private, link-local and
	/// other reserved ranges. Hostnames are never resolved or accepted.
	bool IsSybilAddressBanEligible (const boost::asio::ip::address & address) noexcept;

	/// Offline regional exclusion policy. The table is newline-terminated
	/// lines of `CC network/prefix` where `CC` is an uppercase
	/// two-letter code; @a codes lists requested codes separated by
	/// commas. Every requested code must occur, only excluded rows are
	/// retained, and overlapping networks (including between selected
	/// and ignored regions) or trailing/embedded NULs are rejected.
	/// Excludes() maps IPv4-mapped IPv6 addresses to IPv4 before lookup.
	class RegionPolicy
	{
	public:
		/// Parse and validate a policy. @return The owned policy, or
		///         null on malformed input, overlap or a missing code.
		static std::shared_ptr<const RegionPolicy> Parse (std::string_view table, std::string_view codes);
		bool Excludes (const boost::asio::ip::address & address) const;
		size_t Count () const { return m_V4.size () + m_V6.size (); }

	private:
		using Key = std::array<uint8_t, 16>;
		struct Range
		{
			Key first, last;
			bool excluded;
		};
		std::vector<Range> m_V4, m_V6;
	};

	/// Startup only. Absent blocklist.regions and blocklist.regionsha256
	/// disable and clear the policy; otherwise regions.txt in the data
	/// directory must match the lowercase SHA-256 hex digest before it
	/// is parsed. Failure leaves the previous snapshot untouched.
	bool LoadRegionPolicy ();
	std::shared_ptr<const RegionPolicy> GetRegionPolicy ();
	bool IsOperatorBlockedRouter (const IdentHash & hash);

	/* In-memory only, bounded, never persisted. */
	bool AddRuntimeRouterBan (const IdentHash & hash);
	bool RemoveRuntimeRouterBan (const IdentHash & hash);
	bool IsRuntimeRouterBanned (const IdentHash & hash);
	// Replaces `out` with at most `max` entries and returns the count
	// written.
	size_t GetRuntimeRouterBans (std::vector<IdentHash> & out, size_t max);
	size_t GetRuntimeRouterBanCount ();

	/* Timed, memory-only Sybil hash bans. An expired ban is removed on
	 * demand; exact addresses use the separate table below. */
	bool AddSybilRouterBan (const IdentHash & hash, uint64_t expiresAtMs);
	bool RemoveSybilRouterBan (const IdentHash & hash);
	bool IsSybilRouterBanned (const IdentHash & hash);
	size_t ClearSybilRouterBans ();
	size_t GetSybilRouterBanCount ();

	/* Timed exact-address Sybil bans, separate from operator snapshots
	 * and runtime router bans. IPv4-mapped IPv6 inputs normalize to
	 * IPv4; expired entries prune lazily; an existing entry keeps the
	 * larger expiry. At a family cap new entries are refused without
	 * evicting unexpired bans. `ownAddresses` are rejected (normalized
	 * equality) so automatic blocking never denies the local router.
	 * No hostname, subnet or DNS lookup is accepted. */
	bool AddSybilAddressBan (const boost::asio::ip::address & address, uint64_t expiresAtMs,
		std::span<const boost::asio::ip::address> ownAddresses = std::span<const boost::asio::ip::address> { });
	bool RemoveSybilAddressBan (const boost::asio::ip::address & address);
	bool IsSybilAddressBanned (const boost::asio::ip::address & address);
	/// Lock-free hint used by selection fast paths; true while the
	/// table has entries (possibly expired until the next prune).
	bool HasSybilAddressBans () noexcept;
	size_t ClearSybilAddressBans ();
	size_t GetSybilAddressBanCount ();

	OperatorBlocklistStats GetOperatorBlocklistStats ();
}
}

#endif
