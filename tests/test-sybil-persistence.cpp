/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: sybil persistence regression.
 *
 * Exercises the pure bounded SybilPersistence module: deterministic
 * gzip codec and concatenated-member policy, Java compatible report
 * header/grammar/escaping/limits/sanitization, blocklist parsing,
 * classification, merging and canonical serialization, filename
 * helpers and retention selection. No filesystem, DNS, clock or
 * network access is performed.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "SybilAnalysis.h"
#include "SybilPersistence.h"

using namespace i2p::data;

namespace
{
constexpr uint64_t NOW_MS = 1'700'000'000'000ULL;

bool Near (double left, double right)
{
	return std::fabs (left - right) < 1.0e-9;
}

IdentHash MakeHash (uint8_t first, uint8_t last = 0)
{
	IdentHash hash;
	hash.Fill (0);
	uint8_t * bytes = hash ();
	bytes[0] = first;
	bytes[31] = last;
	return hash;
}

IdentHash MakeIndexedHash (size_t index)
{
	IdentHash hash;
	hash.Fill (0);
	uint8_t * bytes = hash ();
	bytes[0] = static_cast<uint8_t> (index & 0xFF);
	bytes[1] = static_cast<uint8_t> ((index >> 8) & 0xFF);
	bytes[2] = static_cast<uint8_t> ((index >> 16) & 0xFF);
	bytes[3] = static_cast<uint8_t> ((index >> 24) & 0xFF);
	bytes[30] = static_cast<uint8_t> ((index >> 4) & 0x7F);
	bytes[31] = static_cast<uint8_t> (index & 0x7F);
	return hash;
}

std::string AsText (const std::vector<uint8_t> & bytes)
{
	if (bytes.empty ()) return {};
	return std::string (reinterpret_cast<const char *> (bytes.data ()),
		bytes.size ());
}

std::string KeyText (const IdentHash & hash)
{
	return hash.ToBase64 ();
}

void TestFilenameHelpers ()
{
	assert (std::string (SYBIL_ANALYSIS_DIR) == "sybil-analysis");
	assert (std::string (SYBIL_REPORT_DIR) == "sybil-analysis/results");
	assert (std::string (SYBIL_REPORT_PREFIX) == "sybil-");
	assert (std::string (SYBIL_REPORT_SUFFIX) == ".txt.gz");
	assert (std::string (SYBIL_BLOCKLIST_FILE) == "blocklist-sybil.txt");

	assert (FormatSybilReportFileName (0) == "sybil-0.txt.gz");
	assert (FormatSybilReportFileName (1700000000000ULL)
		== "sybil-1700000000000.txt.gz");
	assert (ParseSybilReportFileName ("sybil-0.txt.gz").value () == 0);
	assert (ParseSybilReportFileName ("sybil-1700000000000.txt.gz").value ()
		== 1700000000000ULL);
	const uint64_t maximum = std::numeric_limits<uint64_t>::max ();
	const std::string maximumName = FormatSybilReportFileName (maximum);
	assert (ParseSybilReportFileName (maximumName).value () == maximum);

	assert (!ParseSybilReportFileName ("").has_value ());
	assert (!ParseSybilReportFileName ("sybil-.txt.gz").has_value ());
	assert (!ParseSybilReportFileName ("sybil-abc.txt.gz").has_value ());
	assert (!ParseSybilReportFileName ("sybil-12.txt").has_value ());
	assert (!ParseSybilReportFileName ("other-12.txt.gz").has_value ());
	assert (!ParseSybilReportFileName ("sybil-12.txt.gz ").has_value ());
	assert (!ParseSybilReportFileName (
		"sybil-18446744073709551616.txt.gz").has_value ());
	assert (!ParseSybilReportFileName (
		"sybil-+12.txt.gz").has_value ());
}

void TestGzipCodec ()
{
	// Round trip, deterministic header and empty member.
	const std::string sample = "hello sybil report\n";
	const auto input = std::span<const uint8_t> (
		reinterpret_cast<const uint8_t *> (sample.data ()),
		sample.size ());
	std::vector<uint8_t> compressed;
	assert (SybilGzipCompress (input, compressed, 4096));
	assert (compressed.size () > 18);
	assert (compressed[0] == 0x1f && compressed[1] == 0x8b);
	assert (compressed[2] == 0x08 && compressed[3] == 0x00);
	assert (compressed[4] == 0 && compressed[5] == 0
		&& compressed[6] == 0 && compressed[7] == 0);
	assert (compressed[9] == 0xff);
	std::vector<uint8_t> second;
	assert (SybilGzipCompress (input, second, 4096));
	assert (compressed == second);

	std::vector<uint8_t> output;
	assert (SybilGzipDecompress (compressed, 4096, output));
	assert (AsText (output) == sample);

	std::vector<uint8_t> emptyCompressed;
	assert (SybilGzipCompress ({}, emptyCompressed, 4096));
	assert (emptyCompressed.size () > 18);
	std::vector<uint8_t> emptyOutput;
	assert (SybilGzipDecompress (emptyCompressed, 4096, emptyOutput));
	assert (emptyOutput.empty ());

	// Compression rejects a too-small output budget and clears output.
	std::vector<uint8_t> small = { 1, 2, 3 };
	assert (!SybilGzipCompress (input, small, 17));
	assert (small.empty ());
	assert (!SybilGzipCompress (input, small, compressed.size () - 1));
	assert (small.empty ());
	assert (SybilGzipCompress (input, small, compressed.size ()));
	assert (small == compressed);

	// Concatenated members are accepted within the total output cap.
	const std::string first = "abc";
	const std::string secondText = "def";
	const auto firstSpan = std::span<const uint8_t> (
		reinterpret_cast<const uint8_t *> (first.data ()), first.size ());
	const auto secondSpan = std::span<const uint8_t> (
		reinterpret_cast<const uint8_t *> (secondText.data ()),
		secondText.size ());
	std::vector<uint8_t> firstGzip;
	std::vector<uint8_t> secondGzip;
	assert (SybilGzipCompress (firstSpan, firstGzip, 4096));
	assert (SybilGzipCompress (secondSpan, secondGzip, 4096));
	std::vector<uint8_t> combined = firstGzip;
	combined.insert (combined.end (), secondGzip.begin (),
		secondGzip.end ());
	std::vector<uint8_t> combinedOutput;
	assert (SybilGzipDecompress (combined, 4096, combinedOutput));
	assert (AsText (combinedOutput) == "abcdef");
	// Concatenated output is still bounded by the total cap.
	combinedOutput = { 9 };
	assert (!SybilGzipDecompress (combined, 5, combinedOutput));
	assert (combinedOutput.empty ());
	// A truncated later member or trailing garbage is rejected.
	std::vector<uint8_t> truncatedMember = combined;
	truncatedMember.pop_back ();
	combinedOutput = { 9 };
	assert (!SybilGzipDecompress (truncatedMember, 4096, combinedOutput));
	assert (combinedOutput.empty ());
	std::vector<uint8_t> trailing = compressed;
	trailing.push_back (0x00);
	combinedOutput = { 9 };
	assert (!SybilGzipDecompress (trailing, 4096, combinedOutput));
	assert (combinedOutput.empty ());
	trailing = compressed;
	trailing.push_back ('g');
	assert (!SybilGzipDecompress (trailing, 4096, combinedOutput));
	assert (combinedOutput.empty ());

	// Truncated, malformed and corrupted streams are rejected.
	std::vector<uint8_t> truncated = compressed;
	truncated.pop_back ();
	assert (!SybilGzipDecompress (truncated, 4096, output));
	assert (output.empty ());
	truncated = compressed;
	truncated.resize (10);
	assert (!SybilGzipDecompress (truncated, 4096, output));
	truncated = compressed;
	truncated[0] = 0x00;
	assert (!SybilGzipDecompress (truncated, 4096, output));
	truncated = compressed;
	truncated[truncated.size () - 8] ^= 0x01; // CRC trailer byte
	assert (!SybilGzipDecompress (truncated, 4096, output));
	truncated = compressed;
	truncated[truncated.size () - 1] ^= 0x01; // ISIZE trailer byte
	assert (!SybilGzipDecompress (truncated, 4096, output));
	assert (!SybilGzipDecompress ({}, 4096, output));
	assert (output.empty ());

	// Output cap rejects a highly compressible bomb.
	std::vector<uint8_t> zeros (128 * 1024, 0);
	std::vector<uint8_t> bomb;
	assert (SybilGzipCompress (zeros, bomb, 4096));
	assert (bomb.size () < 1024);
	output = { 1, 2, 3 };
	assert (!SybilGzipDecompress (bomb, 1024, output));
	assert (output.empty ());
	assert (SybilGzipDecompress (bomb, zeros.size (), output));
	assert (output == zeros);
	output = { 1 };
	assert (!SybilGzipDecompress (bomb, zeros.size () - 1, output));
	assert (output.empty ());
}

void TestReportFormatAndRoundtrip ()
{
	static const std::string HEADER
		= "# Format (one per line)\n"
		  "# Base64 router hash:total points%points:reason"
		  "%points:reason ...\n";

	SybilReport report;
	SybilEntry first;
	first.hash = MakeHash (0x20, 0);
	first.points = 42.5;
	first.reasons = { "First reason", "100% done" };
	first.reasonPoints = { 12.25, 30.25 };
	SybilEntry second;
	second.hash = MakeHash (0x10, 0);
	second.points = 10.0;
	second.reasons = { "Runtime banned" };
	second.reasonPoints = { 10.0 };
	report.entries = { first, second };

	const std::string expected = HEADER
		+ KeyText (second.hash) + ":10.0%10.00: Runtime banned\n"
		+ KeyText (first.hash)
		+ ":42.5%12.25: First reason%30.25: 100&#x25; done\n";

	std::string text = "stale";
	assert (SerializeSybilReport (report, text));
	assert (text == expected);

	std::vector<SybilPersistedEntry> parsed;
	SybilReportParseStats stats;
	assert (ParseSybilReport (text, parsed, &stats));
	assert (stats.skippedLines == 0);
	assert (stats.duplicateEntries == 0);
	assert (stats.truncatedReasons == 0);
	assert (parsed.size () == 2);
	assert (parsed[0].hash == second.hash);
	assert (Near (parsed[0].totalPoints, 10.0));
	assert (parsed[0].reasons.size () == 1);
	assert (parsed[0].reasons[0].hasPoints);
	assert (Near (parsed[0].reasons[0].points, 10.0));
	assert (parsed[0].reasons[0].text == "Runtime banned");
	assert (parsed[1].hash == first.hash);
	assert (Near (parsed[1].totalPoints, 42.5));
	assert (parsed[1].reasons.size () == 2);
	assert (parsed[1].reasons[0].hasPoints);
	assert (Near (parsed[1].reasons[0].points, 12.25));
	assert (parsed[1].reasons[0].text == "First reason");
	assert (Near (parsed[1].reasons[1].points, 30.25));
	assert (parsed[1].reasons[1].text == "100% done");

	std::string reserialized;
	assert (SerializeSybilEntries (parsed, reserialized));
	assert (reserialized == expected);

	// Empty report emits exactly the two header lines.
	SybilReport emptyReport;
	std::string emptyText;
	assert (SerializeSybilReport (emptyReport, emptyText));
	assert (emptyText == HEADER);
	std::vector<SybilPersistedEntry> emptyParsed;
	assert (ParseSybilReport (emptyText, emptyParsed));
	assert (emptyParsed.empty ());

	// Opaque reasons and exact entity decoding policy.
	std::vector<SybilPersistedEntry> entries (1);
	entries[0].hash = MakeHash (0x30, 0);
	entries[0].totalPoints = 1.0;
	SybilPersistedReason opaque;
	opaque.hasPoints = false;
	opaque.text = "opaque &amp; &#x26; <b>";
	SybilPersistedReason percent;
	percent.hasPoints = true;
	percent.points = 0.0;
	percent.text = "&#x25;";
	entries[0].reasons = { opaque, percent };
	std::string wire;
	assert (SerializeSybilEntries (entries, wire));
	assert (wire.find ("%opaque &amp; &#x26; <b>%0.00: &#x25;\n")
		!= std::string::npos);
	std::vector<SybilPersistedEntry> decoded;
	assert (ParseSybilReport (wire, decoded));
	assert (decoded.size () == 1);
	assert (decoded[0].reasons.size () == 2);
	assert (!decoded[0].reasons[0].hasPoints);
	assert (decoded[0].reasons[0].text == "opaque &amp; &#x26; <b>");
	assert (decoded[0].reasons[1].hasPoints);
	assert (decoded[0].reasons[1].text == "%");
	std::string wireAgain;
	assert (SerializeSybilEntries (decoded, wireAgain));
	assert (wireAgain == wire);
}

void TestReportGrammarAndSanitization ()
{
	const IdentHash hash = MakeHash (0xAA, 0x55);
	const std::string hashText = KeyText (hash);

	// Canonical hash accepted; noncanonical and malformed lines skipped.
	{
		const std::string valid = hashText + ":5.0%1.00: ok\n";
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (valid, entries, &stats));
		assert (entries.size () == 1);
		assert (stats.skippedLines == 0);

		const std::string zeroHash = MakeHash (0, 0).ToBase64 ();
		assert (zeroHash.back () == '=');
		std::string nonCanonical = zeroHash;
		nonCanonical[42] = 'B';
		assert (nonCanonical != zeroHash);
		std::string text;
		text += nonCanonical + ":5.0%1.00: bad\n";
		text += zeroHash.substr (0, 43) + ":5.0%1.00: short\n";
		text += zeroHash.substr (0, 43) + ":" + zeroHash.substr (43)
			+ ":5.0%1.00: colon43\n";
		text += zeroHash + "x:5.0%1.00: colon45\n";
		text += valid;
		assert (ParseSybilReport (text, entries, &stats));
		assert (entries.size () == 1);
		assert (entries[0].hash == hash);
		assert (stats.skippedLines == 4);
	}
	{
		// Colon index contract and minimum length.
		const std::string hash = hashText;
		std::string text;
		text += hash + "\n"; // no colon
		text += hash.substr (0, 20) + ":" + hash.substr (21)
			+ ":1.0%1.00: earlier colon\n";
		text += hash + ":"; // length 45
		text += "\n";
		text += hash + ":1.0\n"; // no percent/default reason
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (text, entries, &stats));
		assert (entries.empty ());
		assert (stats.skippedLines == 4);
	}

	// Trailing empty fields are discarded; internal empties are kept.
	{
		std::string text;
		text += hashText + ":10.0%1.00: a%\n";
		text += hashText + ":10.0%1.00: a%%\n";
		text += hashText + ":10.0%1.00: a%%2.00: b\n";
		text += hashText + ":10.0%\n";
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (text, entries, &stats));
		assert (entries.size () == 1);
		assert (entries[0].reasons.size () == 3);
		assert (entries[0].reasons[0].text == "a");
		assert (!entries[0].reasons[1].hasPoints);
		assert (entries[0].reasons[1].text.empty ());
		assert (entries[0].reasons[2].text == "b");
		assert (stats.skippedLines == 1);
	}

	// Strict finite total parsing rejects nonfinite and malformed tokens.
	{
		const char * badTotals[] = {
			"", "nan", "NaN", "inf", "+inf", "-Infinity", "Infinity",
			"1e999", "+", "-", ".", " 1.0", "1.0 ", "0x1p2", "1,5",
			"1.0f", "1.0d", "1e", "1e+"
		};
		std::string text;
		for (const char * token : badTotals)
			text += hashText + ":" + token + "%1.00: ok\n";
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (text, entries, &stats));
		assert (entries.empty ());
		assert (stats.skippedLines == std::size (badTotals));

		std::string good = hashText + ":+10.5%+1.25: ok\n";
		assert (ParseSybilReport (good, entries, &stats));
		assert (entries.size () == 1);
		assert (Near (entries[0].totalPoints, 10.5));
		assert (entries[0].reasons[0].hasPoints);
		assert (Near (entries[0].reasons[0].points, 1.25));
		assert (entries[0].reasons[0].text == "ok");
	}
	{
		// Non-finite writer values reject and clear output.
		SybilReport report;
		SybilEntry entry;
		entry.hash = MakeHash (0x40, 0);
		entry.points = std::numeric_limits<double>::quiet_NaN ();
		entry.reasonPoints = { 1.0 };
		entry.reasons = { "x" };
		report.entries = { entry };
		std::string text = "stale";
		assert (!SerializeSybilReport (report, text));
		assert (text.empty ());
		entry.points = std::numeric_limits<double>::infinity ();
		report.entries[0] = entry;
		text = "stale";
		assert (!SerializeSybilReport (report, text));
		assert (text.empty ());
		entry.points = 1.0;
		entry.reasonPoints[0] = std::numeric_limits<double>::infinity ();
		report.entries[0] = entry;
		text = "stale";
		assert (!SerializeSybilReport (report, text));
		assert (text.empty ());
	}

	// Duplicate entries: last wins and deterministic sorted output.
	{
		std::string text;
		text += hashText + ":1.0%1.00: first\n";
		text += hashText + ":2.0%2.00: second\n";
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (text, entries, &stats));
		assert (entries.size () == 1);
		assert (Near (entries[0].totalPoints, 2.0));
		assert (entries[0].reasons[0].text == "second");
		assert (stats.duplicateEntries == 1);
	}

	// Reason cap and sanitization.
	{
		std::string line = hashText + ":3.0";
		for (size_t i = 0; i < 20; ++i)
			line += "%1.00: r" + std::to_string (i);
		line += "\n";
		std::vector<SybilPersistedEntry> entries;
		SybilReportParseStats stats;
		assert (ParseSybilReport (line, entries, &stats));
		assert (entries.size () == 1);
		assert (entries[0].reasons.size ()
			== SYBIL_PERSIST_MAX_REASONS_PER_ENTRY);
		assert (stats.truncatedReasons == 4);
		assert (entries[0].reasons.front ().text == "r0");
		assert (entries[0].reasons.back ().text == "r15");
	}
	{
		std::string dirty = hashText + ":1.0%1.00: a";
		dirty.push_back ('\0');
		dirty += "b\x1b" "c\xE2\x80\xAE" "d\xC2\x85" "e";
		dirty += "%1.00: " + std::string (200, 'x');
		dirty += "\r\n";
		std::vector<SybilPersistedEntry> entries;
		assert (ParseSybilReport (dirty, entries));
		assert (entries.size () == 1);
		assert (entries[0].reasons.size () == 2);
		const std::string & cleaned = entries[0].reasons[0].text;
		assert (cleaned == "a b cd e");
		for (char ch : cleaned)
			assert (ch >= 0x20 && ch != 0x7f);
		assert (entries[0].reasons[1].text.size () == 160);
	}
	{
		// Report writer caps reasons and truncates long sanitized text.
		std::vector<SybilPersistedEntry> entries (1);
		entries[0].hash = MakeHash (0x50, 0);
		entries[0].totalPoints = 1.0;
		for (size_t i = 0; i < 20; ++i)
		{
			SybilPersistedReason reason;
			reason.hasPoints = true;
			reason.points = 1.0;
			reason.text = std::string (200, 'y') + std::to_string (i);
			entries[0].reasons.push_back (reason);
		}
		std::string text;
		assert (SerializeSybilEntries (entries, text));
		std::vector<SybilPersistedEntry> parsed;
		assert (ParseSybilReport (text, parsed));
		assert (parsed.size () == 1);
		assert (parsed[0].reasons.size ()
			== SYBIL_PERSIST_MAX_REASONS_PER_ENTRY);
		for (const auto & reason : parsed[0].reasons)
			assert (reason.text.size () == 160);
	}
}

void TestReportCaps ()
{
	// Oversized line rejects.
	{
		std::string text (SYBIL_PERSIST_MAX_REPORT_LINE_BYTES + 1, '#');
		text += "\n";
		std::vector<SybilPersistedEntry> entries { {} };
		assert (!ParseSybilReport (text, entries));
		assert (entries.empty ());
	}
	// Oversized uncompressed file rejects.
	{
		std::string text (SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES + 1,
			'#');
		std::vector<SybilPersistedEntry> entries { {} };
		assert (!ParseSybilReport (text, entries));
		assert (entries.empty ());
	}
	// Entry cap rejects rather than growing unbounded.
	{
		std::string text;
		text.reserve (SYBIL_PERSIST_MAX_REPORT_ENTRIES * 64 + 64);
		for (size_t i = 0;
			i <= SYBIL_PERSIST_MAX_REPORT_ENTRIES; ++i)
		{
			text += KeyText (MakeIndexedHash (i));
			text += ":0%0.00: x\n";
		}
		std::vector<SybilPersistedEntry> entries { {} };
		assert (!ParseSybilReport (text, entries));
		assert (entries.empty ());
	}
	// Writer refuses duplicate hashes and too many entries.
	{
		std::vector<SybilPersistedEntry> entries (2);
		entries[0].hash = MakeHash (0x60, 0);
		entries[1].hash = MakeHash (0x60, 0);
		std::string text = "stale";
		assert (!SerializeSybilEntries (entries, text));
		assert (text.empty ());
		entries[1].hash = MakeHash (0x61, 0);
		assert (SerializeSybilEntries (entries, text));
		std::vector<SybilPersistedEntry> many (
			SYBIL_PERSIST_MAX_REPORT_ENTRIES + 1);
		text = "stale";
		assert (!SerializeSybilEntries (many, text));
		assert (text.empty ());
	}
}

void TestReportGzipAndAnalyzerPoints ()
{
	SybilAnalysisRequest request;
	request.selfHash = MakeHash (0xEE, 0);
	request.localRoutingKeyToday = MakeHash (0xFF, 0);
	request.localRoutingKeyTomorrow = MakeHash (0xFE, 0);
	request.ourVersion = { 1, 0, 0 };
	request.ourFamilyName = "ours";
	request.localIpv4 = std::array<uint8_t, 4> { 10, 1, 2, 3 };
	request.generatedAt = NOW_MS;
	SybilRouterFacts router;
	router.hash = MakeHash (0x10, 0);
	router.isFloodfill = true;
	router.hasReachableCapability = true;
	router.version = { 0, 9, 71 };
	router.ipv4 = std::array<uint8_t, 4> { 10, 1, 2, 3 };
	router.family.status = SybilFamilyStatus::BadSignature;
	router.family.name = "ours";
	router.runtimeBanned = true;
	const std::vector<SybilRouterFacts> routers { router };
	const SybilReport report = AnalyzeSybil (request, routers);
	assert (report.entries.size () == 1);
	assert (report.entries[0].reasonPoints.size () == 3);
	assert (report.entries[0].reasons.size () == 3);

	std::vector<uint8_t> compressed;
	assert (EncodeSybilReportGzip (report, compressed));
	assert (!compressed.empty ());
	std::vector<SybilPersistedEntry> parsed;
	SybilReportParseStats stats;
	assert (DecodeSybilReportGzip (compressed, parsed, &stats));
	assert (stats.skippedLines == 0);
	assert (parsed.size () == 1);
	assert (parsed[0].hash == router.hash);
	assert (Near (parsed[0].totalPoints, 135.0));
	assert (parsed[0].reasons.size () == 3);
	assert (parsed[0].reasons[0].hasPoints);
	assert (Near (parsed[0].reasons[0].points, 100.0));
	assert (parsed[0].reasons[0].text
		== "Spoofed our family \"ours\"");
	assert (Near (parsed[0].reasons[1].points, 25.0));
	assert (parsed[0].reasons[1].text == "Same IP as us");
	assert (Near (parsed[0].reasons[2].points, 10.0));
	assert (parsed[0].reasons[2].text == "Runtime banned");

	// Entry-level gzip wrapper matches the report wrapper.
	std::vector<uint8_t> entryGzip;
	assert (EncodeSybilEntriesGzip (parsed, entryGzip));
	std::vector<SybilPersistedEntry> second;
	assert (DecodeSybilReportGzip (entryGzip, second));
	assert (second.size () == 1);
	assert (second[0].hash == parsed[0].hash);
	assert (second[0].totalPoints == parsed[0].totalPoints);
	assert (second[0].reasons.size () == parsed[0].reasons.size ());

	// Decode rejects compressed input above the report ceiling.
	std::vector<uint8_t> oversized (
		SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES + 1, 0);
	assert (!DecodeSybilReportGzip (oversized, second));
	assert (second.empty ());

	// A report reason containing '%' round-trips through gzip.
	SybilReport percentReport;
	SybilEntry entry;
	entry.hash = MakeHash (0x70, 0);
	entry.points = 1.5;
	entry.reasons = { "50% mark" };
	entry.reasonPoints = { 1.5 };
	percentReport.entries = { entry };
	std::vector<uint8_t> percentGzip;
	assert (EncodeSybilReportGzip (percentReport, percentGzip));
	std::vector<SybilPersistedEntry> percentParsed;
	assert (DecodeSybilReportGzip (percentGzip, percentParsed));
	assert (percentParsed.size () == 1);
	assert (percentParsed[0].reasons[0].text == "50% mark");
	assert (Near (percentParsed[0].reasons[0].points, 1.5));
}

void TestBlocklistClassification ()
{
	const IdentHash hash = MakeHash (0x12, 0x34);
	auto withKind = [] (std::string_view text, SybilBlocklistKeyKind kind)
	{
		assert (ParseSybilBlocklistKey (text).kind == kind);
	};

	withKind ("192.0.2.1", SybilBlocklistKeyKind::Ipv4);
	withKind ("2001:db8::1", SybilBlocklistKeyKind::Ipv6);
	withKind ("::ffff:192.0.2.9", SybilBlocklistKeyKind::Ipv4);
	withKind (KeyText (hash), SybilBlocklistKeyKind::RouterHash);
	withKind ("example.com", SybilBlocklistKeyKind::HostnameSkipped);
	withKind ("localhost", SybilBlocklistKeyKind::HostnameSkipped);
	withKind ("foo.i2p", SybilBlocklistKeyKind::HostnameSkipped);
	withKind ("", SybilBlocklistKeyKind::Invalid);
	withKind ("bad key", SybilBlocklistKeyKind::Invalid);
	withKind ("999.1.1.1", SybilBlocklistKeyKind::Invalid);
	withKind ("1.2.3", SybilBlocklistKeyKind::Invalid);
	withKind ("127.1", SybilBlocklistKeyKind::Invalid);
	withKind ("192.0.2.1:80", SybilBlocklistKeyKind::Invalid);
	withKind ("fe80::1%eth0", SybilBlocklistKeyKind::Invalid);
	withKind ("-bad.example", SybilBlocklistKeyKind::Invalid);
	withKind ("bad.-example", SybilBlocklistKeyKind::Invalid);
	withKind ("bad..example", SybilBlocklistKeyKind::Invalid);
	withKind ("bad_key.example", SybilBlocklistKeyKind::Invalid);
	withKind (KeyText (hash).substr (0, 43),
		SybilBlocklistKeyKind::HostnameSkipped);
	{
		std::string nonCanonical = MakeHash (0, 0).ToBase64 ();
		nonCanonical[42] = 'B';
		assert (ParseSybilBlocklistKey (nonCanonical).kind
			== SybilBlocklistKeyKind::Invalid);
	}
	{
		std::string nulKey = "192.0.2.1";
		nulKey.push_back ('\0');
		assert (ParseSybilBlocklistKey (nulKey).kind
			== SybilBlocklistKeyKind::Invalid);
	}

	const SybilBlocklistKey mapped
		= ParseSybilBlocklistKey ("::ffff:192.0.2.9");
	const auto expectedV4 = ParseSybilBlocklistKey ("192.0.2.9");
	assert (mapped == expectedV4);
	const SybilBlocklistKey v6
		= ParseSybilBlocklistKey ("2001:0db8:0:0:0:0:0:1");
	const SybilBlocklistKey hashKey
		= ParseSybilBlocklistKey (KeyText (hash));
	std::string formatted;
	assert (FormatSybilBlocklistKey (v6, formatted));
	assert (formatted == "2001:db8::1");
	assert (FormatSybilBlocklistKey (hashKey, formatted));
	assert (formatted == KeyText (hash));
	assert (FormatSybilBlocklistKey (
		SybilBlocklistKey {}, formatted) == false);
	assert (formatted.empty ());
	SybilBlocklistKey skipped;
	skipped.kind = SybilBlocklistKeyKind::HostnameSkipped;
	assert (!FormatSybilBlocklistKey (skipped, formatted));
}

void TestBlocklistParsing ()
{
	const IdentHash hashA = MakeHash (0x11, 0);
	const IdentHash hashB = MakeHash (0x22, 0);
	const int64_t deadline = static_cast<int64_t> (
		NOW_MS + SYBIL_PERSIST_LOAD_GRACE_MS);
	const std::string text =
		"# Format (one per line)\n"
		"# IP or Base64 router hash,expiration (ms)\n"
		"192.0.2.10," + std::to_string (deadline) + "\n"
		"192.0.2.11," + std::to_string (deadline - 1) + "\n"
		"192.0.2.12," + std::to_string (deadline + 1000) + "\n"
		"192.0.2.12," + std::to_string (deadline + 5000) + "\n"
		"::ffff:192.0.2.20," + std::to_string (deadline + 1) + "\n"
		"2001:0db8:0:0:0:0:0:1," + std::to_string (deadline + 2) + "\n"
		+ KeyText (hashA) + "," + std::to_string (deadline + 3) + "\n"
		+ KeyText (hashB) + "," + std::to_string (deadline + 4) + "\n"
		" 192.0.2.30," + std::to_string (deadline + 5) + "\n"
		" # not column one," + std::to_string (deadline + 5) + "\n"
		"example.com," + std::to_string (deadline + 5) + "\n"
		"localhost," + std::to_string (deadline + 5) + "\n"
		"no-comma\n"
		"192.0.2.31,abc\n"
		"192.0.2.32, " + std::to_string (deadline) + "\n"
		"192.0.2.33,99999999999999999999\n"
		"192.0.2.34,-9223372036854775809\n"
		"999.1.1.1," + std::to_string (deadline) + "\n"
		"bad key," + std::to_string (deadline) + "\n"
		"192.0.2.35," + std::to_string (deadline) + "\r\n";

	std::vector<SybilBlocklistRecord> entries;
	SybilBlocklistParseStats stats;
	assert (ParseSybilBlocklist (text, NOW_MS, entries, &stats));
	assert (stats.skippedLines == 5);
	assert (stats.expiredEntries == 1);
	assert (stats.hostnameSkipped == 2);
	assert (stats.invalidKeys == 4);
	assert (stats.duplicateKeys == 1);
	assert (entries.size () == 7);

	// Sorted by typed key: IPv4, IPv6, RouterHash ascending.
	auto expectIpv4 = [] (const SybilBlocklistRecord & record,
		const char * text)
	{
		assert (record.key.kind == SybilBlocklistKeyKind::Ipv4);
		std::string formatted;
		assert (FormatSybilBlocklistKey (record.key, formatted));
		assert (formatted == text);
	};
	expectIpv4 (entries[0], "192.0.2.10");
	assert (entries[0].expiresAtMs == deadline);
	expectIpv4 (entries[1], "192.0.2.12");
	assert (entries[1].expiresAtMs == deadline + 5000);
	expectIpv4 (entries[2], "192.0.2.20");
	assert (entries[2].expiresAtMs == deadline + 1);
	expectIpv4 (entries[3], "192.0.2.35");
	assert (entries[3].expiresAtMs == deadline);
	assert (entries[4].key.kind == SybilBlocklistKeyKind::Ipv6);
	std::string formatted;
	assert (FormatSybilBlocklistKey (entries[4].key, formatted));
	assert (formatted == "2001:db8::1");
	assert (entries[5].key.kind == SybilBlocklistKeyKind::RouterHash);
	assert (entries[5].key.routerHash == hashA);
	assert (entries[6].key.routerHash == hashB);

	// Grace equality retained; one millisecond earlier is dropped.
	{
		const int64_t minExpiry = deadline;
		std::string graceText =
			"192.0.2.1," + std::to_string (minExpiry) + "\n"
			"192.0.2.2," + std::to_string (minExpiry - 1) + "\n";
		std::vector<SybilBlocklistRecord> grace;
		SybilBlocklistParseStats graceStats;
		assert (ParseSybilBlocklist (graceText, NOW_MS, grace,
			&graceStats));
		assert (grace.size () == 1);
		assert (graceStats.expiredEntries == 1);
	}
	// Duplicate file lines keep the last value, even when lower.
	{
		std::string duplicateText =
			"192.0.2.1," + std::to_string (deadline + 100) + "\n"
			"192.0.2.1," + std::to_string (deadline) + "\n";
		std::vector<SybilBlocklistRecord> duplicate;
		SybilBlocklistParseStats duplicateStats;
		assert (ParseSybilBlocklist (duplicateText, NOW_MS, duplicate,
			&duplicateStats));
		assert (duplicate.size () == 1);
		assert (duplicate[0].expiresAtMs == deadline);
		assert (duplicateStats.duplicateKeys == 1);
	}
	// Grace deadline saturates at INT64_MAX.
	{
		const int64_t maxExpiry = std::numeric_limits<int64_t>::max ();
		std::string maxText =
			"192.0.2.1," + std::to_string (maxExpiry) + "\n"
			"192.0.2.2," + std::to_string (maxExpiry - 1) + "\n";
		std::vector<SybilBlocklistRecord> maxEntries;
		SybilBlocklistParseStats maxStats;
		assert (ParseSybilBlocklist (maxText,
			std::numeric_limits<uint64_t>::max (), maxEntries,
			&maxStats));
		assert (maxEntries.size () == 1);
		assert (maxEntries[0].expiresAtMs == maxExpiry);
		assert (maxStats.expiredEntries == 1);
	}
}

void TestBlocklistFormatMergeAndCaps ()
{
	const int64_t future = static_cast<int64_t> (
		NOW_MS + 10 * SYBIL_PERSIST_LOAD_GRACE_MS);
	const IdentHash hash = MakeHash (0x44, 0);
	std::vector<SybilBlocklistRecord> entries;
	SybilBlocklistRecord ipv4;
	ipv4.key = ParseSybilBlocklistKey ("192.0.2.1");
	ipv4.expiresAtMs = future;
	SybilBlocklistRecord ipv6;
	ipv6.key = ParseSybilBlocklistKey ("2001:0db8::1");
	ipv6.expiresAtMs = future + 1;
	SybilBlocklistRecord hashRecord;
	hashRecord.key = ParseSybilBlocklistKey (KeyText (hash));
	hashRecord.expiresAtMs = future + 2;
	entries = { hashRecord, ipv6, ipv4 };

	std::string serialized;
	assert (FormatSybilBlocklist (entries, serialized));
	const std::string expected
		= "# Format (one per line)\n"
		  "# IP or Base64 router hash,expiration (ms)\n"
		  "192.0.2.1," + std::to_string (future) + "\n"
		  "2001:db8::1," + std::to_string (future + 1) + "\n"
		+ KeyText (hash) + "," + std::to_string (future + 2) + "\n";
	assert (serialized == expected);

	std::vector<SybilBlocklistRecord> parsed;
	SybilBlocklistParseStats stats;
	assert (ParseSybilBlocklist (serialized, NOW_MS, parsed, &stats));
	assert (parsed.size () == entries.size ());
	assert (stats.skippedLines == 0);

	// Invalid, skipped and duplicate keys refuse the rewrite.
	{
		std::vector<SybilBlocklistRecord> bad = entries;
		bad.push_back (SybilBlocklistRecord {});
		std::string text = "stale";
		assert (!FormatSybilBlocklist (bad, text));
		assert (text.empty ());
		SybilBlocklistRecord hostname;
		hostname.key.kind = SybilBlocklistKeyKind::HostnameSkipped;
		bad = entries;
		bad.push_back (hostname);
		text = "stale";
		assert (!FormatSybilBlocklist (bad, text));
		assert (text.empty ());
		bad = entries;
		bad.push_back (ipv4);
		text = "stale";
		assert (!FormatSybilBlocklist (bad, text));
		assert (text.empty ());
		std::vector<SybilBlocklistRecord> tooMany (
			SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES + 1);
		text = "stale";
		assert (!FormatSybilBlocklist (tooMany, text));
		assert (text.empty ());
	}

	// Merge keeps the maximum expiration and sorts deterministically.
	{
		SybilBlocklistRecord existingIp = ipv4;
		existingIp.expiresAtMs = 5000;
		SybilBlocklistRecord newIp = ipv4;
		newIp.expiresAtMs = 4000;
		SybilBlocklistRecord lowerHash = hashRecord;
		lowerHash.expiresAtMs = 1000;
		SybilBlocklistRecord higherHash = hashRecord;
		higherHash.expiresAtMs = 9000;
		SybilBlocklistRecord added;
		added.key = ParseSybilBlocklistKey ("198.51.100.7");
		added.expiresAtMs = 7000;
		const std::vector<SybilBlocklistRecord> existingList {
			existingIp, lowerHash
		};
		const std::vector<SybilBlocklistRecord> additionList {
			newIp, higherHash, added
		};
		std::vector<SybilBlocklistRecord> merged;
		assert (MergeSybilBlocklist (existingList, additionList, merged));
		assert (merged.size () == 3);
		assert (merged[0].key == existingIp.key);
		assert (merged[0].expiresAtMs == 5000);
		assert (merged[1].key == added.key);
		assert (merged[1].expiresAtMs == 7000);
		assert (merged[2].key == hashRecord.key);
		assert (merged[2].expiresAtMs == 9000);

		const std::vector<SybilBlocklistRecord> emptyList;
		const std::vector<SybilBlocklistRecord> bad {
			SybilBlocklistRecord {}
		};
		merged = { existingIp };
		assert (!MergeSybilBlocklist (emptyList, bad, merged));
		assert (merged.empty ());
		SybilBlocklistKey invalidKey;
		invalidKey.kind = SybilBlocklistKeyKind::HostnameSkipped;
		const std::vector<SybilBlocklistRecord> invalidRecord {
			SybilBlocklistRecord { invalidKey, 1000 }
		};
		merged = { existingIp };
		assert (!MergeSybilBlocklist (emptyList, invalidRecord, merged));
		assert (merged.empty ());
	}
	{
		// Oversized blocklist file and line reject and clear entries.
		std::vector<SybilBlocklistRecord> rejected { {} };
		const std::string huge (SYBIL_PERSIST_MAX_BLOCKLIST_BYTES + 1, '#');
		assert (!ParseSybilBlocklist (huge, NOW_MS, rejected));
		assert (rejected.empty ());
		const std::string longLine (
			SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES + 1, '#');
		assert (!ParseSybilBlocklist (longLine, NOW_MS, rejected));
		assert (rejected.empty ());
	}
	{
		// Entry cap rejects at the exact bound.
		std::string text;
		const std::string expiry = std::to_string (
			static_cast<int64_t> (NOW_MS + SYBIL_PERSIST_LOAD_GRACE_MS + 10));
		const size_t count
			= SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES + 1;
		text.reserve (count * (44 + 1 + expiry.size () + 1));
		for (size_t i = 0; i < count; ++i)
		{
			text += KeyText (MakeIndexedHash (i));
			text.push_back (',');
			text += expiry;
			text.push_back ('\n');
		}
		std::vector<SybilBlocklistRecord> capped { {} };
		assert (!ParseSybilBlocklist (text, NOW_MS, capped));
		assert (capped.empty ());
	}
}

void TestRetentionPolicy ()
{
	// Nonpositive configured age never deletes.
	{
		const std::vector<uint64_t> timestamps { 1, 2, 3 };
		auto plan = PlanSybilReportRetention (NOW_MS, 0,
			24ULL * 60 * 60 * 1000, timestamps);
		assert (!plan.deletionEnabled);
		assert (plan.deleteTimestamps.empty ());
		plan = PlanSybilReportRetention (NOW_MS, -5, 1000, timestamps);
		assert (!plan.deletionEnabled);
		assert (plan.deleteTimestamps.empty ());
	}
	// Effective age below 60 seconds skips deletion.
	{
		const std::vector<uint64_t> timestamps { NOW_MS - 100000 };
		auto plan = PlanSybilReportRetention (NOW_MS, 1000, 0, timestamps);
		assert (!plan.deletionEnabled);
		assert (plan.effectiveAgeMs == 1000);
		assert (plan.deleteTimestamps.empty ());
		auto boundary = PlanSybilReportRetention (NOW_MS,
			static_cast<int64_t> (SYBIL_RETENTION_MIN_MS), 0, timestamps);
		assert (boundary.deletionEnabled);
		assert (boundary.effectiveAgeMs == SYBIL_RETENTION_MIN_MS);
		assert (boundary.deleteTimestamps.size () == 1);
	}
	// Effective age is raised to 2 * frequency.
	{
		const uint64_t age = 200000;
		const uint64_t cutoff = NOW_MS - age;
		const std::vector<uint64_t> timestamps {
			cutoff - 1, cutoff, cutoff + 1, NOW_MS
		};
		const auto plan = PlanSybilReportRetention (NOW_MS,
			1000, age / 2, timestamps);
		assert (plan.deletionEnabled);
		assert (plan.effectiveAgeMs == age);
		assert (plan.deleteTimestamps.size () == 1);
		assert (plan.deleteTimestamps[0] == cutoff - 1);
	}
	// Frequency doubling saturates and disables deletion.
	{
		const std::vector<uint64_t> timestamps { 0, 1, NOW_MS - 1 };
		const auto plan = PlanSybilReportRetention (NOW_MS,
			static_cast<int64_t> (SYBIL_RETENTION_DEFAULT_MS),
			std::numeric_limits<uint64_t>::max (), timestamps);
		assert (plan.effectiveAgeMs
			== std::numeric_limits<uint64_t>::max ());
		assert (plan.deletionEnabled);
		assert (plan.deleteTimestamps.empty ());
		assert (!plan.truncated);
	}
	// Cutoff underflow deletes nothing; equality is retained.
	{
		const std::vector<uint64_t> timestamps { 0, 1 };
		const auto plan = PlanSybilReportRetention (100,
			static_cast<int64_t> (SYBIL_RETENTION_MIN_MS), 0,
			timestamps);
		assert (plan.deletionEnabled);
		assert (plan.deleteTimestamps.empty ());
	}
	{
		const uint64_t age = SYBIL_RETENTION_DEFAULT_MS;
		const uint64_t cutoff = NOW_MS - age;
		const std::vector<uint64_t> timestamps {
			cutoff, cutoff - 1, cutoff - 2, cutoff + 10
		};
		const auto plan = PlanSybilReportRetention (NOW_MS,
			static_cast<int64_t> (age), 24ULL * 60 * 60 * 1000,
			timestamps);
		assert (plan.deleteTimestamps.size () == 2);
		assert (plan.deleteTimestamps[0] == cutoff - 2);
		assert (plan.deleteTimestamps[1] == cutoff - 1);
		assert (!plan.truncated);
	}
	// Bounded selection returns the oldest entries up to the cap.
	{
		const uint64_t age = SYBIL_RETENTION_DEFAULT_MS;
		const uint64_t cutoff = NOW_MS - age;
		std::vector<uint64_t> timestamps;
		const size_t count
			= SYBIL_PERSIST_MAX_RETENTION_DELETIONS + 50;
		timestamps.reserve (count);
		for (size_t i = 0; i < count; ++i)
			timestamps.push_back (cutoff - 1 - 2 * i);
		const auto plan = PlanSybilReportRetention (NOW_MS,
			static_cast<int64_t> (age), 0, timestamps);
		assert (plan.truncated);
		assert (plan.deleteTimestamps.size ()
			== SYBIL_PERSIST_MAX_RETENTION_DELETIONS);
		assert (std::is_sorted (plan.deleteTimestamps.begin (),
			plan.deleteTimestamps.end ()));
		assert (plan.deleteTimestamps.front ()
			== cutoff - 1 - 2 * (count - 1));
	}
}
}

int main ()
{
	TestFilenameHelpers ();
	TestGzipCodec ();
	TestReportFormatAndRoundtrip ();
	TestReportGrammarAndSanitization ();
	TestReportCaps ();
	TestReportGzipAndAnalyzerPoints ();
	TestBlocklistClassification ();
	TestBlocklistParsing ();
	TestBlocklistFormatMergeAndCaps ();
	TestRetentionPolicy ();
	return 0;
}
