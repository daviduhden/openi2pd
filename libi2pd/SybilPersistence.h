/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilPersistence.
 *
 * Pure, deterministic, bounded codecs and policy helpers for Java
 * 2.14.1 PersistSybil compatible analysis reports and the sybil
 * blocklist leaf. This module performs no filesystem, clock, network,
 * DNS or logging operations; callers supply all bytes and timestamps.
 *
 * The integration layer must still provide:
 * - the storage root and private atomic writes/reads for the report
 *   files and blocklist leaf;
 * - own-address, reserved-prefix and configurable blocking eligibility
 *   decisions before enabling a parsed blocklist key;
 * - console/default retention selection and report filename listing.
 *
 */

#ifndef SYBIL_PERSISTENCE_H__
#define SYBIL_PERSISTENCE_H__

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Identity.h"
#include "SybilAnalysis.h"

namespace i2p
{
namespace data
{
	// Java 2.14.1 PersistSybil path and naming contract.
	inline constexpr const char * SYBIL_ANALYSIS_DIR = "sybil-analysis";
	inline constexpr const char * SYBIL_REPORT_DIR =
		"sybil-analysis/results";
	inline constexpr const char * SYBIL_REPORT_PREFIX = "sybil-";
	inline constexpr const char * SYBIL_REPORT_SUFFIX = ".txt.gz";
	inline constexpr const char * SYBIL_BLOCKLIST_FILE = "blocklist-sybil.txt";

	// Hard parser and codec ceilings. Inputs above a ceiling are
	// rejected explicitly; no allocation grows past them.
	inline constexpr size_t SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES =
		1024 * 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES =
		4 * 1024 * 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_REPORT_LINE_BYTES =
		64 * 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_REPORT_ENTRIES = 4096;
	inline constexpr size_t SYBIL_PERSIST_MAX_REASONS_PER_ENTRY =
		SYBIL_MAX_REASONS_PER_ROUTER;
	inline constexpr size_t SYBIL_PERSIST_MAX_REASON_BYTES =
		SYBIL_MAX_REASON_LENGTH;
	inline constexpr size_t SYBIL_PERSIST_MAX_GZIP_INPUT_BYTES =
		4 * 1024 * 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_GZIP_MEMBERS = 1024;

	inline constexpr size_t SYBIL_PERSIST_MAX_BLOCKLIST_BYTES =
		1024 * 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES = 1024;
	inline constexpr size_t SYBIL_PERSIST_MAX_BLOCKLIST_KEY_BYTES = 255;
	inline constexpr size_t SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES = 16384;

	// Java PersistSybil.readBlocklist keeps entries whose expiration
	// is not older than now + 5 minutes. Equality is retained.
	inline constexpr uint64_t SYBIL_PERSIST_LOAD_GRACE_MS =
		5ULL * 60 * 1000;

	// Java Analysis retention properties and defaults. The caller
	// chooses DEFAULT with a console and SHORT without one.
	inline constexpr uint64_t SYBIL_RETENTION_DEFAULT_MS =
		10ULL * 24 * 60 * 60 * 1000;
	inline constexpr uint64_t SYBIL_RETENTION_SHORT_MS =
		2ULL * 24 * 60 * 60 * 1000;
	inline constexpr uint64_t SYBIL_RETENTION_MIN_MS = 60ULL * 1000;
	inline constexpr size_t SYBIL_PERSIST_MAX_RETENTION_DELETIONS = 1024;

	// Java sybil-<timestamp>.txt.gz file name helpers. The parser
	// accepts only unsigned decimal digits and the exact prefix and
	// suffix; it rejects values beyond UINT64_MAX.
	std::string FormatSybilReportFileName (uint64_t timestampMs);
	std::optional<uint64_t> ParseSybilReportFileName (std::string_view name);

	// Strict gzip codec implemented directly over zlib (not the I2NP
	// helpers in Gzip.h). The writer emits a deterministic header with
	// mtime=0 and OS=255 plus a raw deflate member and CRC/ISIZE
	// trailer. The reader validates every member header and trailer,
	// rejects an empty input, truncated or malformed data, trailing
	// garbage and any uncompressed output above maxOutputBytes. It
	// accepts concatenated gzip members, bounded by
	// SYBIL_PERSIST_MAX_GZIP_MEMBERS and the total output cap. Output
	// is cleared on failure. Compressing empty input emits a valid
	// empty member; decompressing requires non-empty input and may
	// succeed with empty output.
	bool SybilGzipCompress (std::span<const uint8_t> input,
		std::vector<uint8_t> & output, size_t maxOutputBytes);
	bool SybilGzipDecompress (std::span<const uint8_t> input,
		size_t maxOutputBytes, std::vector<uint8_t> & output);

	// One reason parsed from a report field. When hasPoints is true
	// the field had the Java style "<finite double>: <text>" prefix
	// and text is the display text after exact "&#x25;" decoding and
	// sanitization. Otherwise the complete sanitized field is stored
	// as opaque text and serialized without adding a point prefix.
	struct SybilPersistedReason
	{
		bool hasPoints = false;
		double points = 0.0;
		std::string text;
	};

	struct SybilPersistedEntry
	{
		IdentHash hash {};
		double totalPoints = 0.0;
		std::vector<SybilPersistedReason> reasons;
	};

	struct SybilReportParseStats
	{
		size_t skippedLines = 0;
		size_t duplicateEntries = 0;
		size_t truncatedReasons = 0;
	};

	// Convert an analyzer report to persisted entries. Entries and
	// reasons are capped at the persistence constants and reasons are
	// sanitized. Missing reasonPoints values default to 0.0.
	std::vector<SybilPersistedEntry> SybilPersistedEntriesFromReport (
		const SybilReport & report);

	// Serialize entries in ascending identity-hash order with the
	// exact two Java header comment lines. Every percent sign in a
	// reason text is escaped as "&#x25;"; only that exact entity is
	// decoded on read (display-only deviation; Java keeps it literal).
	// Non-finite totals/reason points, duplicate hashes, oversized
	// lines or output above SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES
	// reject the whole document and clear text. Reason counts and
	// sanitized text lengths are capped to the constants above.
	bool SerializeSybilEntries (std::span<const SybilPersistedEntry> entries,
		std::string & text);
	bool SerializeSybilReport (const SybilReport & report, std::string & text);

	// Parse report text using Java PersistSybil.load rules: '#' lines
	// are skipped, ':' must be the first colon and at index 44, the
	// line must be at least 46 bytes, the hash must be a canonical
	// 44-character base64 32-byte identity (re-encode verified), the
	// total and per-reason prefixes must be strict finite decimal
	// doubles (NaN/Inf rejected as a documented deviation), the
	// remainder splits on '%' with trailing empty fields discarded,
	// at least two fields are required and invalid lines are skipped.
	// Duplicate hashes keep the last entry. Output entries are sorted
	// by hash. Reason point prefixes are stored separately and
	// normalized through SybilFormatFixed2 when serialized again.
	// Oversized file/line/entry-count input returns false and clears
	// entries; reasons beyond the reason cap are dropped and counted,
	// long reason text is sanitized/truncated.
	bool ParseSybilReport (std::string_view text,
		std::vector<SybilPersistedEntry> & entries,
		SybilReportParseStats * stats = nullptr);

	// Report-level gzip wrappers using the report ceilings above.
	bool EncodeSybilEntriesGzip (
		std::span<const SybilPersistedEntry> entries,
		std::vector<uint8_t> & compressed);
	bool EncodeSybilReportGzip (const SybilReport & report,
		std::vector<uint8_t> & compressed);
	bool DecodeSybilReportGzip (std::span<const uint8_t> compressed,
		std::vector<SybilPersistedEntry> & entries,
		SybilReportParseStats * stats = nullptr);

	// Blocklist key classification. No DNS or name resolution is ever
	// performed. IPv4-mapped IPv6 literals are normalized to IPv4.
	// Hostnames are reported as HostnameSkipped so callers can count
	// them without storing or resolving them. Whitespace, NUL,
	// controls, invalid UTF-8 and malformed literals are Invalid.
	enum class SybilBlocklistKeyKind : uint8_t
	{
		Invalid = 0,
		Ipv4,
		Ipv6,
		RouterHash,
		HostnameSkipped
	};

	struct SybilBlocklistKey
	{
		SybilBlocklistKeyKind kind = SybilBlocklistKeyKind::Invalid;
		std::array<uint8_t, 4> ipv4 {};
		std::array<uint8_t, 16> ipv6 {};
		IdentHash routerHash {};

		bool operator== (const SybilBlocklistKey & other) const;
		bool operator< (const SybilBlocklistKey & other) const;
	};

	// Classify one raw blocklist key. A canonical 44-character
	// base64 identity must decode to 32 bytes and re-encode exactly.
	SybilBlocklistKey ParseSybilBlocklistKey (std::string_view key);
	// Format a parsed key canonically (dotted IPv4, compressed
	// lowercase IPv6 or 44-character base64 hash). Invalid and
	// HostnameSkipped keys are refused.
	bool FormatSybilBlocklistKey (const SybilBlocklistKey & key,
		std::string & text);

	struct SybilBlocklistRecord
	{
		SybilBlocklistKey key {};
		int64_t expiresAtMs = 0;
	};

	struct SybilBlocklistParseStats
	{
		size_t skippedLines = 0;
		size_t expiredEntries = 0;
		size_t hostnameSkipped = 0;
		size_t invalidKeys = 0;
		size_t duplicateKeys = 0;
	};

	// Parse the Java blocklist-sybil.txt grammar: column-1 '#' lines
	// are comments, other lines split at the first ',' into key and a
	// strict signed int64 expiration (no whitespace, optional sign,
	// overflow rejected). Entries with expiration < nowMs + 5 minutes
	// are dropped; equality is retained and the grace deadline
	// saturates at INT64_MAX. Duplicate keys keep the last
	// line. The result is sorted by typed key. Hostnames and invalid
	// keys are skipped and counted; no DNS is performed. Oversized
	// file/line/entry-count input returns false and clears entries.
	bool ParseSybilBlocklist (std::string_view text, uint64_t nowMs,
		std::vector<SybilBlocklistRecord> & entries,
		SybilBlocklistParseStats * stats = nullptr);

	// Serialize the exact two Java comment header lines followed by
	// sorted "key,expiration" lines. All keys must be valid, unique
	// and canonicalizable; duplicate or invalid keys, exceeding the
	// entry cap or output cap reject the whole write and clear text.
	bool FormatSybilBlocklist (std::span<const SybilBlocklistRecord> entries,
		std::string & text);

	// Merge existing and newly blocked records by typed key, keeping
	// the maximum expiration for duplicate keys and producing sorted
	// unique output. Invalid keys or a merged count above the entry
	// cap return false and clear merged. Grace filtering of existing
	// entries belongs to ParseSybilBlocklist.
	bool MergeSybilBlocklist (std::span<const SybilBlocklistRecord> existing,
		std::span<const SybilBlocklistRecord> additions,
		std::vector<SybilBlocklistRecord> & merged);

	// Pure retention selection matching Java Analysis removeOld:
	// configuredAgeMs <= 0 disables deletion; effectiveAge is
	// max(configuredAge, 2*frequency) with saturating overflow; an
	// effectiveAge below 60 seconds disables deletion. Timestamps
	// strictly less than nowMs - effectiveAge are eligible; if
	// effectiveAge is at least nowMs the cutoff is zero and no
	// nonnegative timestamp is deleted. At most
	// SYBIL_PERSIST_MAX_RETENTION_DELETIONS oldest timestamps are
	// returned sorted ascending; truncated reports additional
	// eligible entries beyond the cap.
	struct SybilRetentionPlan
	{
		std::vector<uint64_t> deleteTimestamps;
		uint64_t effectiveAgeMs = 0;
		bool deletionEnabled = false;
		bool truncated = false;
	};

	SybilRetentionPlan PlanSybilReportRetention (uint64_t nowMs,
		int64_t configuredAgeMs, uint64_t frequencyMs,
		std::span<const uint64_t> reportTimestamps);
}
}

#endif
