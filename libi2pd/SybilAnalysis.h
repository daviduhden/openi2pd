/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAnalysis.
 *
 * Pure, deterministic, bounded Sybil threat scoring compatible with
 * the Java 2.14.1 Analysis formulas. Callers supply immutable router
 * and local facts; this module performs no I/O, network access, DNS,
 * clock reads, RNG use or blocking. Residual differences from Java
 * are documented below.
 *
 */

#ifndef SYBIL_ANALYSIS_H__
#define SYBIL_ANALYSIS_H__

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Identity.h"

namespace i2p
{
namespace data
{
	// Hard input/output limits. The router cap matches the native NetDb
	// floodfill snapshot ceiling. Pair checks are capped separately so
	// a large snapshot cannot create unbounded quadratic work.
	inline constexpr size_t SYBIL_MAX_ROUTERS = 4000;
	inline constexpr size_t SYBIL_MAX_REPORT_ENTRIES = 256;
	inline constexpr size_t SYBIL_MAX_REASONS_PER_ROUTER = 16;
	inline constexpr size_t SYBIL_MAX_REASON_LENGTH = 160;
	inline constexpr size_t SYBIL_MAX_FAMILY_NAME_LENGTH = 64;
	inline constexpr size_t SYBIL_MAX_LABEL_LENGTH = 64;
	inline constexpr size_t SYBIL_MAX_LOCAL_DESTINATIONS = 64;
	inline constexpr size_t SYBIL_MAX_PAIR_CHECKS = 1'000'000;

	// Java 2.14.1 Analysis constants.
	inline constexpr size_t SYBIL_PAIR_MAX = 20;
	inline constexpr size_t SYBIL_CLOSE_MAX = 10;
	inline constexpr double SYBIL_MIN_CLOSE = 242.0;
	inline constexpr double SYBIL_PAIR_DISTANCE_FACTOR = 2.0;
	inline constexpr double SYBIL_OUR_KEY_FACTOR = 4.0;
	inline constexpr double SYBIL_VERSION_FACTOR = 1.0;
	inline constexpr double SYBIL_POINTS_IPV4_32 = 5.0;
	inline constexpr double SYBIL_POINTS_IPV4_24 = 4.0;
	inline constexpr double SYBIL_POINTS_IPV4_16 = 0.25;
	inline constexpr double SYBIL_POINTS_IPV6_64 = 2.0;
	inline constexpr double SYBIL_POINTS_IPV6_48 = 0.5;
	inline constexpr double SYBIL_POINTS_US_IPV4_32 = 25.0;
	inline constexpr double SYBIL_POINTS_US_IPV4_24 = 20.0;
	inline constexpr double SYBIL_POINTS_US_IPV4_16 = 10.0;
	inline constexpr double SYBIL_POINTS_US_IPV6_64 = 12.5;
	inline constexpr double SYBIL_POINTS_US_IPV6_48 = 5.0;
	inline constexpr double SYBIL_POINTS_FAMILY = -10.0;
	inline constexpr double SYBIL_POINTS_FAMILY_VERIFIED = -40.0;
	inline constexpr double SYBIL_POINTS_NONFF = -5.0;
	inline constexpr double SYBIL_POINTS_BAD_FAMILY = 20.0;
	inline constexpr double SYBIL_POINTS_OUR_FAMILY = -100.0;
	inline constexpr double SYBIL_POINTS_BAD_OUR_FAMILY = 100.0;
	inline constexpr double SYBIL_POINTS_BAD_VERSION = 20.0;
	inline constexpr double SYBIL_POINTS_UNREACHABLE = 4.0;
	inline constexpr double SYBIL_POINTS_BANLIST = 10.0;
	/// Java 2.14.1 Analysis.POINTS_NEW: maximum first-heard score.
	inline constexpr double SYBIL_POINTS_NEW = 4.0;
	/// Two-day freshness window for the first-heard score, in ms.
	inline constexpr uint64_t SYBIL_DAY_MS = 24ULL * 60 * 60 * 1000;
	inline constexpr uint64_t SYBIL_PROFILE_NEW_AGE_MS = 2 * SYBIL_DAY_MS;
	inline constexpr double SYBIL_MIN_BLOCK_POINTS = 12.01;
	inline constexpr double SYBIL_DEFAULT_BLOCK_THRESHOLD = 50.0;

	/// Strict family verification result supplied by the caller. Only
	/// a signature verified with a trusted installed family anchor is
	/// VerifiedKnownKey. RI-supplied family keys are never trusted.
	/// Callers map an unsupported or unknown key to UnknownFamily or
	/// UnsupportedKey.
	///
	/// Scoring mapping: NoFamily adds no points. For our configured
	/// family, VerifiedKnownKey is -100 and every other status is +100
	/// (spoofed). For another family, VerifiedKnownKey is -40,
	/// NoSignature and BadSignature are +20, and UnknownFamily and
	/// UnsupportedKey are -10.
	enum class SybilFamilyStatus : uint8_t
	{
		NoFamily = 0,
		NoSignature,
		UnknownFamily,
		VerifiedKnownKey,
		BadSignature,
		UnsupportedKey
	};

	/// Structured router.version components. For a Java-style 0.9.x
	/// router the fields are major=0, minor=9 and micro=x; x is the
	/// Java "minor" used by Analysis.addVersionPoints.
	struct SybilVersion
	{
		uint32_t major = 0;
		uint32_t minor = 0;
		uint32_t micro = 0;
	};

	/// Bounded family option metadata for one router.
	struct SybilFamilyFacts
	{
		SybilFamilyStatus status = SybilFamilyStatus::NoFamily;
		std::string name;
	};

	/// Immutable router facts for one analysis input item.
	struct SybilRouterFacts
	{
		IdentHash hash { };
		bool isFloodfill = false;
		/// True when the Java RouterInfo capabilities include "R".
		bool hasReachableCapability = false;
		SybilVersion version { };
		SybilFamilyFacts family { };
		/// Candidate IPv4 or IPv6 address, if the caller knows one. The
		/// analyzer applies the Java localhost/NAT64 filtering to IPv6.
		std::optional<std::array<uint8_t, 4>> ipv4;
		std::optional<std::array<uint8_t, 16>> ipv6;
		/// Native runtime-ban analogue of the Java banlist signal.
		bool runtimeBanned = false;
		/// Epoch-millisecond timestamp of first observation. Zero means
		/// unknown. Scored only for floodfill routers and only while
		/// the age relative to request.generatedAt is under two days.
		uint64_t firstHeardAtMs = 0;
		/// Bounded, saturating 24-hour lookup failure and total event
		/// counters from the router profile. The analyzer computes the
		/// failure percentage itself and never queries a profile.
		uint32_t lookupFailures = 0;
		uint32_t lookupEvents = 0;
	};

	/// Local published destination fact. Routing keys are supplied by
	/// the caller because this module never reads the clock or derives
	/// a day key itself.
	struct SybilLocalDestination
	{
		IdentHash hash { };
		IdentHash routingKeyToday { };
		IdentHash routingKeyTomorrow { };
		std::string label;
	};

	/// Caller-supplied analysis request and bounded local context.
	struct SybilAnalysisRequest
	{
		/// false matches Java backgroundAnalysis(false): floodfills.
		bool includeAll = false;
		/// Clamped to at least SYBIL_MIN_BLOCK_POINTS; non-finite
		/// values also clamp to the minimum.
		double threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
		IdentHash selfHash { };
		std::optional<std::array<uint8_t, 4>> localIpv4;
		std::optional<std::array<uint8_t, 16>> localIpv6;
		IdentHash localRoutingKeyToday { };
		IdentHash localRoutingKeyTomorrow { };
		std::string ourFamilyName;
		SybilVersion ourVersion { 0, 9, 71 };
		/// Opaque caller-supplied timestamp copied to the report. No
		/// clock is read by this module.
		uint64_t generatedAt = 0;
		/// At most SYBIL_MAX_LOCAL_DESTINATIONS are considered; excess
		/// entries set destinationsTruncated.
		std::vector<SybilLocalDestination> localDestinations;
	};

	/// Bounded per-router result. points includes all scored reasons
	/// even when the reasons list reached the per-router cap.
	/// reasonPoints is parallel to reasons: entry i is the point value
	/// added for reasons[i]. It may be shorter than reasons when a
	/// caller constructs an entry directly; persistence treats missing
	/// values as 0.0.
	struct SybilEntry
	{
		IdentHash hash { };
		double points = 0.0;
		std::vector<std::string> reasons;
		std::vector<double> reasonPoints;
	};

	/// Bounded report. entries is ordered by points descending, then by
	/// router hash ascending, and contains at most
	/// SYBIL_MAX_REPORT_ENTRIES rows.
	struct SybilReport
	{
		uint64_t generatedAt = 0;
		bool includeAll = false;
		bool inputTruncated = false;
		bool destinationsTruncated = false;
		bool pairLimitReached = false;
		bool entriesTruncated = false;
		size_t analyzedRouters = 0;
		size_t floodfillCount = 0;
		size_t scoredRouters = 0;
		size_t overThresholdCount = 0;
		/// Number of closest floodfill pairs retained (at most
		/// SYBIL_PAIR_MAX).
		size_t pairCount = 0;
		double threshold = SYBIL_MIN_BLOCK_POINTS;
		std::vector<SybilEntry> entries;
	};

	/// Score the supplied routers deterministically. Excludes selfHash,
	/// deduplicates duplicate router hashes keeping the first supplied
	/// item, applies the hard caps and performs no blocking.
	///
	/// Java 2.14.1 residuals intentionally not implemented:
	/// - RI-supplied family public keys and Java's verification caches;
	/// - hostname/DNS blocking, persistence and web/HTML presentation.
	/// Profile first-heard and failed-lookup-rate points use only the
	/// caller-supplied facts and request.generatedAt clock; this module
	/// never reads RouterProfile state or the system clock.
	///
	/// The IP /32, /24, /16, /64 and /48 grouping formulas are included
	/// here even though Java backgroundAnalysis comments them out while
	/// SybilRenderer exposes them interactively.
	SybilReport AnalyzeSybil (const SybilAnalysisRequest & request, std::span<const SybilRouterFacts> routers);

	/// Java 2.14.1 Util.biLog2 over a big-endian 256-bit XOR distance.
	/// Returns -1.0 for the all-zero Java BigInteger input.
	double SybilBiLog2 (const IdentHash & distance);

	/// Sanitize untrusted reason text into bounded plain text. The
	/// result is at most SYBIL_MAX_REASON_LENGTH bytes, strips bidi
	/// and BOM format controls, replaces C0/DEL/C1 and line/paragraph
	/// separators with spaces, replaces invalid UTF-8 with '_' and
	/// truncates only on a complete UTF-8 code point boundary. HTML
	/// is never interpreted; printable text is retained as data.
	std::string SanitizeSybilReason (std::string_view text);

	/// Locale-independent fixed two-decimal formatting for report
	/// reasons and presentation. Non-finite input returns "0.00".
	std::string SybilFormatFixed2 (double value);
}
}

#endif
