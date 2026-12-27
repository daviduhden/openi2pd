/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilPersistence.
 *
 * Implements pure bounded codecs and policy helpers for Sybil
 * analysis reports and the sybil blocklist. No filesystem, clock,
 * network, DNS, RNG or logging calls occur here. Report and blocklist
 * text is untrusted until validated; all parsing applies hard input,
 * line, entry and reason limits before allocation or state change.
 *
 */

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <zlib.h>
#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>

#include "AddressFormat.h"
#include "SybilPersistence.h"

namespace i2p
{
namespace data
{
	namespace
	{
		bool AppendStringBounded (std::string & output,
			std::string_view part, size_t maxBytes)
		{
			if (part.size () > maxBytes
				|| output.size () > maxBytes - part.size ())
				return false;
			output.append (part.data (), part.size ());
			return true;
		}

		bool AppendBytesBounded (std::vector<uint8_t> & output,
			const uint8_t * data, size_t length, size_t maxBytes)
		{
			if (length > maxBytes || output.size () > maxBytes - length)
				return false;
			output.insert (output.end (), data, data + length);
			return true;
		}

		bool NextLine (std::string_view text, size_t & position,
			std::string_view & line)
		{
			if (position >= text.size ()) return false;
			size_t end = position;
			while (end < text.size () && text[end] != '\n'
				&& text[end] != '\r')
				++end;
			line = text.substr (position, end - position);
			if (end < text.size ())
			{
				if (text[end] == '\r' && end + 1 < text.size ()
					&& text[end + 1] == '\n')
					end += 2;
				else
					++end;
			}
			position = end;
			return true;
		}

		bool ParseCanonicalHash (std::string_view text, IdentHash & hash)
		{
			if (text.size () != 44) return false;
			if (hash.FromBase64 (text) != 32) return false;
			return hash.ToBase64 () == text;
		}

		bool IsFiniteDoubleSyntax (std::string_view text)
		{
			if (text.empty ()) return false;
			size_t index = 0;
			if (text[index] == '+' || text[index] == '-') ++index;
			bool digits = false;
			while (index < text.size () && text[index] >= '0'
				&& text[index] <= '9')
			{
				digits = true;
				++index;
			}
			if (index < text.size () && text[index] == '.')
			{
				++index;
				while (index < text.size () && text[index] >= '0'
					&& text[index] <= '9')
				{
					digits = true;
					++index;
				}
			}
			if (!digits) return false;
			if (index < text.size () && (text[index] == 'e'
				|| text[index] == 'E'))
			{
				++index;
				if (index < text.size () && (text[index] == '+'
					|| text[index] == '-'))
					++index;
				const size_t exponentStart = index;
				while (index < text.size () && text[index] >= '0'
					&& text[index] <= '9')
					++index;
				if (index == exponentStart) return false;
			}
			return index == text.size ();
		}

		bool ParseStrictFiniteDouble (std::string_view text, double & value)
		{
			if (!IsFiniteDoubleSyntax (text)) return false;
			std::string_view body = text;
			if (!body.empty () && body.front () == '+')
				body.remove_prefix (1);
			double parsed = 0.0;
			const auto result = std::from_chars (body.data (),
				body.data () + body.size (), parsed,
				std::chars_format::general);
			if (result.ec != std::errc ()
				|| result.ptr != body.data () + body.size ())
				return false;
			if (!std::isfinite (parsed)) return false;
			value = parsed;
			return true;
		}

		bool FormatFiniteDouble (double value, std::string & text)
		{
			text.clear ();
			if (!std::isfinite (value)) return false;
			char buffer[64];
			const auto result = std::to_chars (buffer,
				buffer + sizeof (buffer), value, std::chars_format::general);
			if (result.ec != std::errc ()) return false;
			text.assign (buffer, result.ptr);
			if (text.find_first_of (".eE") == std::string::npos)
				text += ".0";
			return true;
		}

		std::string EscapePercent (std::string_view text)
		{
			std::string result;
			result.reserve (text.size ());
			for (char ch : text)
			{
				if (ch == '%')
					result += "&#x25;";
				else
					result.push_back (ch);
			}
			return result;
		}

		std::string DecodeExactPercentEntity (std::string_view text)
		{
			constexpr std::string_view entity = "&#x25;";
			std::string result;
			result.reserve (text.size ());
			size_t index = 0;
			while (index < text.size ())
			{
				if (text.size () - index >= entity.size ()
					&& text.substr (index, entity.size ()) == entity)
				{
					result.push_back ('%');
					index += entity.size ();
				}
				else
				{
					result.push_back (text[index]);
					++index;
				}
			}
			return result;
		}

		SybilPersistedReason ParseReasonField (std::string_view field)
		{
			SybilPersistedReason reason;
			std::string_view rawText = field;
			const auto colon = field.find (':');
			if (colon != std::string_view::npos
				&& colon + 1 < field.size ()
				&& field[colon + 1] == ' ')
			{
				double parsed = 0.0;
				if (ParseStrictFiniteDouble (
					field.substr (0, colon), parsed))
				{
					reason.hasPoints = true;
					reason.points = parsed;
					rawText = field.substr (colon + 2);
				}
			}
			const std::string decoded = DecodeExactPercentEntity (rawText);
			reason.text = SanitizeSybilReason (decoded);
			return reason;
		}

		bool ParseStrictInt64 (std::string_view text, int64_t & value)
		{
			if (text.empty ()) return false;
			bool negative = false;
			size_t index = 0;
			if (text[0] == '+' || text[0] == '-')
			{
				negative = text[0] == '-';
				index = 1;
			}
			if (index >= text.size ()) return false;
			const uint64_t limit = negative
				? (uint64_t (1) << 63)
				: static_cast<uint64_t> (
					std::numeric_limits<int64_t>::max ());
			uint64_t magnitude = 0;
			for (; index < text.size (); ++index)
			{
				const char ch = text[index];
				if (ch < '0' || ch > '9') return false;
				const uint64_t digit = static_cast<uint64_t> (ch - '0');
				if (magnitude > (limit - digit) / 10) return false;
				magnitude = magnitude * 10 + digit;
			}
			if (negative)
			{
				if (magnitude == (uint64_t (1) << 63))
					value = std::numeric_limits<int64_t>::min ();
				else
					value = -static_cast<int64_t> (magnitude);
			}
			else
				value = static_cast<int64_t> (magnitude);
			return true;
		}

		bool IsIpv4Mapped (const std::array<uint8_t, 16> & bytes)
		{
			for (size_t i = 0; i < 10; ++i)
				if (bytes[i] != 0) return false;
			return bytes[10] == 0xFF && bytes[11] == 0xFF;
		}

		bool LooksLikeHostname (std::string_view text)
		{
			if (text.empty () || text.size () > 253) return false;
			bool hasAlpha = false;
			size_t labelLength = 0;
			bool lastHyphen = false;
			for (size_t i = 0; i < text.size (); ++i)
			{
				const char ch = text[i];
				if (ch == '.')
				{
					if (labelLength == 0 || lastHyphen) return false;
					labelLength = 0;
					lastHyphen = false;
					continue;
				}
				const bool alpha = (ch >= 'A' && ch <= 'Z')
					|| (ch >= 'a' && ch <= 'z');
				const bool digit = ch >= '0' && ch <= '9';
				if (alpha) hasAlpha = true;
				if (alpha || digit)
				{
					lastHyphen = false;
					++labelLength;
				}
				else if (ch == '-')
				{
					if (labelLength == 0) return false;
					lastHyphen = true;
					++labelLength;
				}
				else
					return false;
				if (labelLength > 63) return false;
			}
			if (labelLength == 0 || lastHyphen) return false;
			return hasAlpha;
		}

		struct DeflateGuard
		{
			z_stream stream {};
			bool initialized = false;
			~DeflateGuard ()
			{
				if (initialized) deflateEnd (&stream);
			}
		};

		struct InflateGuard
		{
			z_stream stream {};
			bool initialized = false;
			~InflateGuard ()
			{
				if (initialized) inflateEnd (&stream);
			}
		};

		constexpr std::array<uint8_t, 10> GZIP_HEADER = {
			0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff
		};
	}

	std::string FormatSybilReportFileName (uint64_t timestampMs)
	{
		return std::string (SYBIL_REPORT_PREFIX)
			+ std::to_string (timestampMs) + SYBIL_REPORT_SUFFIX;
	}

	std::optional<uint64_t> ParseSybilReportFileName (std::string_view name)
	{
		const std::string_view prefix (SYBIL_REPORT_PREFIX);
		const std::string_view suffix (SYBIL_REPORT_SUFFIX);
		if (name.size () <= prefix.size () + suffix.size ()) return std::nullopt;
		if (!name.starts_with (prefix) || !name.ends_with (suffix))
			return std::nullopt;
		const std::string_view middle = name.substr (prefix.size (),
			name.size () - prefix.size () - suffix.size ());
		if (middle.empty ()) return std::nullopt;
		uint64_t value = 0;
		for (char ch : middle)
		{
			if (ch < '0' || ch > '9') return std::nullopt;
			const uint64_t digit = static_cast<uint64_t> (ch - '0');
			if (value > (std::numeric_limits<uint64_t>::max () - digit) / 10)
				return std::nullopt;
			value = value * 10 + digit;
		}
		return value;
	}

	bool SybilGzipCompress (std::span<const uint8_t> input,
		std::vector<uint8_t> & output, size_t maxOutputBytes)
	{
		output.clear ();
		if (maxOutputBytes < GZIP_HEADER.size () + 8) return false;
		DeflateGuard guard;
		const int init = deflateInit2 (&guard.stream, Z_DEFAULT_COMPRESSION,
			Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
		if (init != Z_OK) return false;
		guard.initialized = true;
		if (!AppendBytesBounded (output, GZIP_HEADER.data (),
			GZIP_HEADER.size (), maxOutputBytes))
		{
			output.clear ();
			return false;
		}
		std::array<uint8_t, 16384> buffer;
		uint32_t crc = 0;
		uint32_t isize = 0;
		constexpr size_t CHUNK = 64 * 1024;
		size_t offset = 0;
		while (offset < input.size ())
		{
			const size_t chunk = std::min (input.size () - offset, CHUNK);
			crc = crc32 (crc, input.data () + offset,
				static_cast<uInt> (chunk));
			isize += static_cast<uint32_t> (chunk);
			guard.stream.next_in = const_cast<Bytef *> (
				input.data () + offset);
			guard.stream.avail_in = static_cast<uInt> (chunk);
			while (guard.stream.avail_in > 0)
			{
				guard.stream.next_out = buffer.data ();
				guard.stream.avail_out =
					static_cast<uInt> (buffer.size ());
				const int ret = deflate (&guard.stream, Z_NO_FLUSH);
				const size_t produced = buffer.size ()
					- guard.stream.avail_out;
				if (ret != Z_OK
					|| !AppendBytesBounded (output, buffer.data (),
						produced, maxOutputBytes)
					|| (produced == 0 && guard.stream.avail_in > 0))
				{
					output.clear ();
					return false;
				}
			}
			offset += chunk;
		}
		while (true)
		{
			guard.stream.next_out = buffer.data ();
			guard.stream.avail_out = static_cast<uInt> (buffer.size ());
			const int ret = deflate (&guard.stream, Z_FINISH);
			const size_t produced = buffer.size () - guard.stream.avail_out;
			if (!AppendBytesBounded (output, buffer.data (), produced,
				maxOutputBytes))
			{
				output.clear ();
				return false;
			}
			if (ret == Z_STREAM_END) break;
			if (ret != Z_OK || produced == 0)
			{
				output.clear ();
				return false;
			}
		}
		const std::array<uint8_t, 8> trailer = {
			static_cast<uint8_t> (crc & 0xFF),
			static_cast<uint8_t> ((crc >> 8) & 0xFF),
			static_cast<uint8_t> ((crc >> 16) & 0xFF),
			static_cast<uint8_t> ((crc >> 24) & 0xFF),
			static_cast<uint8_t> (isize & 0xFF),
			static_cast<uint8_t> ((isize >> 8) & 0xFF),
			static_cast<uint8_t> ((isize >> 16) & 0xFF),
			static_cast<uint8_t> ((isize >> 24) & 0xFF)
		};
		if (!AppendBytesBounded (output, trailer.data (), trailer.size (),
			maxOutputBytes))
		{
			output.clear ();
			return false;
		}
		return true;
	}

	bool SybilGzipDecompress (std::span<const uint8_t> input,
		size_t maxOutputBytes, std::vector<uint8_t> & output)
	{
		output.clear ();
		if (input.empty ()) return false;
		if (input.size () > SYBIL_PERSIST_MAX_GZIP_INPUT_BYTES) return false;
		if (input.size () > std::numeric_limits<uInt>::max ()) return false;
		InflateGuard guard;
		if (inflateInit2 (&guard.stream, 15 + 16) != Z_OK) return false;
		guard.initialized = true;
		std::array<uint8_t, 16384> buffer;
		size_t consumed = 0;
		size_t members = 0;
		while (consumed < input.size ())
		{
			if (members >= SYBIL_PERSIST_MAX_GZIP_MEMBERS)
			{
				output.clear ();
				return false;
			}
			if (members > 0
				&& inflateReset (&guard.stream) != Z_OK)
			{
				output.clear ();
				return false;
			}
			const size_t remaining = input.size () - consumed;
			guard.stream.next_in = const_cast<Bytef *> (
				input.data () + consumed);
			guard.stream.avail_in = static_cast<uInt> (remaining);
			bool ended = false;
			while (true)
			{
				const uInt beforeIn = guard.stream.avail_in;
				guard.stream.next_out = buffer.data ();
				guard.stream.avail_out =
					static_cast<uInt> (buffer.size ());
				const int ret = inflate (&guard.stream, Z_NO_FLUSH);
				const size_t produced = buffer.size ()
					- guard.stream.avail_out;
				if (produced > 0
					&& !AppendBytesBounded (output, buffer.data (),
						produced, maxOutputBytes))
				{
					output.clear ();
					return false;
				}
				if (ret == Z_STREAM_END)
				{
					ended = true;
					break;
				}
				if (ret == Z_OK)
				{
					if (produced == 0
						&& guard.stream.avail_in == beforeIn)
					{
						output.clear ();
						return false;
					}
					continue;
				}
				output.clear ();
				return false;
			}
			if (!ended)
			{
				output.clear ();
				return false;
			}
			const size_t memberConsumed = remaining
				- static_cast<size_t> (guard.stream.avail_in);
			if (memberConsumed == 0)
			{
				output.clear ();
				return false;
			}
			consumed += memberConsumed;
			++members;
		}
		return true;
	}

	std::vector<SybilPersistedEntry> SybilPersistedEntriesFromReport (
		const SybilReport & report)
	{
		std::vector<SybilPersistedEntry> result;
		const size_t entryCount = std::min (report.entries.size (),
			SYBIL_PERSIST_MAX_REPORT_ENTRIES);
		result.reserve (entryCount);
		for (size_t i = 0; i < entryCount; ++i)
		{
			const auto & source = report.entries[i];
			SybilPersistedEntry entry;
			entry.hash = source.hash;
			entry.totalPoints = source.points;
			const size_t reasonCount = std::min (source.reasons.size (),
				SYBIL_PERSIST_MAX_REASONS_PER_ENTRY);
			entry.reasons.reserve (reasonCount);
			for (size_t j = 0; j < reasonCount; ++j)
			{
				SybilPersistedReason reason;
				reason.hasPoints = true;
				reason.points = j < source.reasonPoints.size ()
					? source.reasonPoints[j]
					: 0.0;
				reason.text = SanitizeSybilReason (source.reasons[j]);
				entry.reasons.push_back (std::move (reason));
			}
			result.push_back (std::move (entry));
		}
		return result;
	}

	bool SerializeSybilEntries (
		std::span<const SybilPersistedEntry> entries, std::string & text)
	{
		text.clear ();
		if (entries.size () > SYBIL_PERSIST_MAX_REPORT_ENTRIES)
			return false;
		std::vector<const SybilPersistedEntry *> ordered;
		ordered.reserve (entries.size ());
		for (const auto & entry : entries) ordered.push_back (&entry);
		std::sort (ordered.begin (), ordered.end (),
			[] (const SybilPersistedEntry * left,
				const SybilPersistedEntry * right) {
				return left->hash < right->hash;
			});
		for (size_t i = 1; i < ordered.size (); ++i)
			if (ordered[i - 1]->hash == ordered[i]->hash)
				return false;
		std::string output;
		if (!AppendStringBounded (output, "# Format (one per line)\n",
			SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES))
			return false;
		if (!AppendStringBounded (output,
			"# Base64 router hash:total points%points:reason"
			"%points:reason ...\n",
			SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES))
			return false;
		for (const auto * entry : ordered)
		{
			std::string totalText;
			if (!FormatFiniteDouble (entry->totalPoints, totalText))
				return false;
			const std::string hashText = entry->hash.ToBase64 ();
			if (hashText.size () != 44) return false;
			std::string line;
			line.reserve (160);
			if (!AppendStringBounded (line, hashText,
				SYBIL_PERSIST_MAX_REPORT_LINE_BYTES)
				|| !AppendStringBounded (line, ":",
					SYBIL_PERSIST_MAX_REPORT_LINE_BYTES)
				|| !AppendStringBounded (line, totalText,
					SYBIL_PERSIST_MAX_REPORT_LINE_BYTES))
				return false;
			const size_t reasonCount = std::min (entry->reasons.size (),
				SYBIL_PERSIST_MAX_REASONS_PER_ENTRY);
			for (size_t i = 0; i < reasonCount; ++i)
			{
				const auto & reason = entry->reasons[i];
				if (reason.hasPoints && !std::isfinite (reason.points))
					return false;
				const std::string escaped = EscapePercent (
					SanitizeSybilReason (reason.text));
				if (!AppendStringBounded (line, "%",
					SYBIL_PERSIST_MAX_REPORT_LINE_BYTES))
					return false;
				if (reason.hasPoints)
				{
					const std::string fixed
						= SybilFormatFixed2 (reason.points);
					if (!AppendStringBounded (line, fixed,
						SYBIL_PERSIST_MAX_REPORT_LINE_BYTES)
						|| !AppendStringBounded (line, ": ",
							SYBIL_PERSIST_MAX_REPORT_LINE_BYTES))
						return false;
				}
				if (!AppendStringBounded (line, escaped,
					SYBIL_PERSIST_MAX_REPORT_LINE_BYTES))
					return false;
			}
			if (!AppendStringBounded (line, "\n",
				SYBIL_PERSIST_MAX_REPORT_LINE_BYTES))
				return false;
			if (!AppendStringBounded (output, line,
				SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES))
				return false;
		}
		text = std::move (output);
		return true;
	}

	bool SerializeSybilReport (const SybilReport & report, std::string & text)
	{
		text.clear ();
		if (report.entries.size () > SYBIL_PERSIST_MAX_REPORT_ENTRIES)
			return false;
		const auto entries = SybilPersistedEntriesFromReport (report);
		return SerializeSybilEntries (entries, text);
	}

	bool ParseSybilReport (std::string_view text,
		std::vector<SybilPersistedEntry> & entries,
		SybilReportParseStats * stats)
	{
		entries.clear ();
		SybilReportParseStats local;
		auto fail = [&] () {
			entries.clear ();
			if (stats) *stats = local;
			return false;
		};
		if (text.size () > SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES)
			return fail ();
		std::map<IdentHash, SybilPersistedEntry> parsed;
		size_t position = 0;
		std::string_view line;
		while (NextLine (text, position, line))
		{
			if (line.size () > SYBIL_PERSIST_MAX_REPORT_LINE_BYTES)
				return fail ();
			if (line.empty () || line.front () == '#') continue;
			if (line.size () < 46
				|| line.find (':') != static_cast<size_t> (44))
			{
				++local.skippedLines;
				continue;
			}
			IdentHash hash;
			if (!ParseCanonicalHash (line.substr (0, 44), hash))
			{
				++local.skippedLines;
				continue;
			}
			const std::string_view remainder = line.substr (45);
			size_t effectiveEnd = remainder.size ();
			while (effectiveEnd > 0 && remainder[effectiveEnd - 1] == '%')
				--effectiveEnd;
			if (effectiveEnd == 0)
			{
				++local.skippedLines;
				continue;
			}
			double total = 0.0;
			bool valid = true;
			bool haveTotal = false;
			size_t fieldStart = 0;
			size_t fieldIndex = 0;
			size_t extraReasons = 0;
			std::vector<SybilPersistedReason> reasons;
			reasons.reserve (SYBIL_PERSIST_MAX_REASONS_PER_ENTRY);
			for (size_t i = 0; i <= effectiveEnd; ++i)
			{
				if (i != effectiveEnd && remainder[i] != '%') continue;
				const std::string_view field = remainder.substr (
					fieldStart, i - fieldStart);
				if (fieldIndex == 0)
				{
					if (!ParseStrictFiniteDouble (field, total))
					{
						valid = false;
						break;
					}
					haveTotal = true;
				}
				else if (reasons.size ()
					< SYBIL_PERSIST_MAX_REASONS_PER_ENTRY)
					reasons.push_back (ParseReasonField (field));
				else
					++extraReasons;
				++fieldIndex;
				fieldStart = i + 1;
			}
			if (!valid || !haveTotal || fieldIndex < 2)
			{
				++local.skippedLines;
				continue;
			}
			local.truncatedReasons += extraReasons;
			SybilPersistedEntry entry;
			entry.hash = hash;
			entry.totalPoints = total;
			entry.reasons = std::move (reasons);
			const auto found = parsed.find (hash);
			if (found != parsed.end ())
			{
				found->second = std::move (entry);
				++local.duplicateEntries;
			}
			else
			{
				if (parsed.size ()
					>= SYBIL_PERSIST_MAX_REPORT_ENTRIES)
					return fail ();
				parsed.emplace (hash, std::move (entry));
			}
		}
		entries.reserve (parsed.size ());
		for (auto & item : parsed)
			entries.push_back (std::move (item.second));
		if (stats) *stats = local;
		return true;
	}

	bool EncodeSybilEntriesGzip (
		std::span<const SybilPersistedEntry> entries,
		std::vector<uint8_t> & compressed)
	{
		compressed.clear ();
		std::string text;
		if (!SerializeSybilEntries (entries, text)) return false;
		const std::span<const uint8_t> bytes (
			reinterpret_cast<const uint8_t *> (text.data ()), text.size ());
		if (!SybilGzipCompress (bytes, compressed,
			SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES))
		{
			compressed.clear ();
			return false;
		}
		return true;
	}

	bool EncodeSybilReportGzip (const SybilReport & report,
		std::vector<uint8_t> & compressed)
	{
		compressed.clear ();
		std::string text;
		if (!SerializeSybilReport (report, text)) return false;
		const std::span<const uint8_t> bytes (
			reinterpret_cast<const uint8_t *> (text.data ()), text.size ());
		if (!SybilGzipCompress (bytes, compressed,
			SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES))
		{
			compressed.clear ();
			return false;
		}
		return true;
	}

	bool DecodeSybilReportGzip (std::span<const uint8_t> compressed,
		std::vector<SybilPersistedEntry> & entries,
		SybilReportParseStats * stats)
	{
		entries.clear ();
		if (stats) *stats = SybilReportParseStats {};
		if (compressed.size ()
			> SYBIL_PERSIST_MAX_REPORT_COMPRESSED_BYTES)
			return false;
		std::vector<uint8_t> bytes;
		if (!SybilGzipDecompress (compressed,
			SYBIL_PERSIST_MAX_REPORT_UNCOMPRESSED_BYTES, bytes))
			return false;
		const std::string_view text = bytes.empty ()
			? std::string_view {}
			: std::string_view (
				reinterpret_cast<const char *> (bytes.data ()),
				bytes.size ());
		return ParseSybilReport (text, entries, stats);
	}

	bool SybilBlocklistKey::operator== (const SybilBlocklistKey & other) const
	{
		return kind == other.kind && ipv4 == other.ipv4
			&& ipv6 == other.ipv6 && routerHash == other.routerHash;
	}

	bool SybilBlocklistKey::operator< (const SybilBlocklistKey & other) const
	{
		if (kind != other.kind) return kind < other.kind;
		if (ipv4 != other.ipv4) return ipv4 < other.ipv4;
		if (ipv6 != other.ipv6) return ipv6 < other.ipv6;
		return routerHash < other.routerHash;
	}

	SybilBlocklistKey ParseSybilBlocklistKey (std::string_view key)
	{
		SybilBlocklistKey result;
		if (key.empty ()
			|| key.size () > SYBIL_PERSIST_MAX_BLOCKLIST_KEY_BYTES)
			return result;
		for (char raw : key)
		{
			const unsigned char ch = static_cast<unsigned char> (raw);
			if (ch <= 0x20 || ch == 0x7F || ch >= 0x80)
				return result;
			if (ch == ',') return result;
		}
		if (key.find ('%') != std::string_view::npos) return result;
		boost::system::error_code ec;
		const auto address = boost::asio::ip::make_address (
			std::string (key), ec);
		if (!ec)
		{
			if (address.is_v4 ())
			{
				// Winsock can expand abbreviated numbers or consume a
				// port. Accept only the literal dotted-decimal address.
				if (i2p::util::net::FormatAddress (address) != key) return result;
				result.kind = SybilBlocklistKeyKind::Ipv4;
				result.ipv4 = address.to_v4 ().to_bytes ();
				return result;
			}
			if (address.is_v6 ())
			{
				const auto bytes = address.to_v6 ().to_bytes ();
				if (IsIpv4Mapped (bytes))
				{
					result.kind = SybilBlocklistKeyKind::Ipv4;
					result.ipv4 = std::array<uint8_t, 4> {
						bytes[12], bytes[13], bytes[14], bytes[15]
					};
				}
				else
				{
					result.kind = SybilBlocklistKeyKind::Ipv6;
					result.ipv6 = bytes;
				}
				return result;
			}
			return result;
		}
		if (key.size () == 44)
		{
			IdentHash hash;
			if (ParseCanonicalHash (key, hash))
			{
				result.kind = SybilBlocklistKeyKind::RouterHash;
				result.routerHash = hash;
				return result;
			}
		}
		if (LooksLikeHostname (key))
			result.kind = SybilBlocklistKeyKind::HostnameSkipped;
		return result;
	}

	bool FormatSybilBlocklistKey (const SybilBlocklistKey & key,
		std::string & text)
	{
		text.clear ();
		switch (key.kind)
		{
		case SybilBlocklistKeyKind::Ipv4:
			text = i2p::util::net::FormatAddress (boost::asio::ip::address_v4 (key.ipv4));
			return !text.empty ();
		case SybilBlocklistKeyKind::Ipv6:
			text = i2p::util::net::FormatAddress (boost::asio::ip::address_v6 (key.ipv6));
			return !text.empty ();
		case SybilBlocklistKeyKind::RouterHash:
			text = key.routerHash.ToBase64 ();
			return text.size () == 44;
		default:
			return false;
		}
	}

	bool ParseSybilBlocklist (std::string_view text, uint64_t nowMs,
		std::vector<SybilBlocklistRecord> & entries,
		SybilBlocklistParseStats * stats)
	{
		entries.clear ();
		SybilBlocklistParseStats local;
		auto fail = [&] () {
			entries.clear ();
			if (stats) *stats = local;
			return false;
		};
		if (text.size () > SYBIL_PERSIST_MAX_BLOCKLIST_BYTES)
			return fail ();
		int64_t minimumExpiry = 0;
		const uint64_t maxSigned = static_cast<uint64_t> (
			std::numeric_limits<int64_t>::max ());
		if (nowMs > maxSigned - SYBIL_PERSIST_LOAD_GRACE_MS)
			minimumExpiry = std::numeric_limits<int64_t>::max ();
		else
			minimumExpiry = static_cast<int64_t> (
				nowMs + SYBIL_PERSIST_LOAD_GRACE_MS);
		std::map<SybilBlocklistKey, int64_t> parsed;
		size_t position = 0;
		std::string_view line;
		while (NextLine (text, position, line))
		{
			if (line.size ()
				> SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES)
				return fail ();
			if (line.empty ())
			{
				++local.skippedLines;
				continue;
			}
			if (line.front () == '#') continue;
			const auto comma = line.find (',');
			if (comma == std::string_view::npos)
			{
				++local.skippedLines;
				continue;
			}
			int64_t expiry = 0;
			if (!ParseStrictInt64 (line.substr (comma + 1), expiry))
			{
				++local.skippedLines;
				continue;
			}
			if (expiry < minimumExpiry)
			{
				++local.expiredEntries;
				continue;
			}
			const SybilBlocklistKey key =
				ParseSybilBlocklistKey (line.substr (0, comma));
			if (key.kind == SybilBlocklistKeyKind::HostnameSkipped)
			{
				++local.hostnameSkipped;
				continue;
			}
			if (key.kind == SybilBlocklistKeyKind::Invalid)
			{
				++local.invalidKeys;
				continue;
			}
			const auto found = parsed.find (key);
			if (found != parsed.end ())
			{
				found->second = expiry;
				++local.duplicateKeys;
			}
			else
			{
				if (parsed.size ()
					>= SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES)
					return fail ();
				parsed.emplace (key, expiry);
			}
		}
		entries.reserve (parsed.size ());
		for (const auto & [key, expiry] : parsed)
		{
			SybilBlocklistRecord record;
			record.key = key;
			record.expiresAtMs = expiry;
			entries.push_back (record);
		}
		if (stats) *stats = local;
		return true;
	}

	bool FormatSybilBlocklist (
		std::span<const SybilBlocklistRecord> entries, std::string & text)
	{
		text.clear ();
		if (entries.size () > SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES)
			return false;
		std::vector<const SybilBlocklistRecord *> ordered;
		ordered.reserve (entries.size ());
		for (const auto & entry : entries) ordered.push_back (&entry);
		std::sort (ordered.begin (), ordered.end (),
			[] (const SybilBlocklistRecord * left,
				const SybilBlocklistRecord * right) {
				return left->key < right->key;
			});
		for (size_t i = 1; i < ordered.size (); ++i)
			if (ordered[i - 1]->key == ordered[i]->key)
				return false;
		std::string output;
		if (!AppendStringBounded (output, "# Format (one per line)\n",
			SYBIL_PERSIST_MAX_BLOCKLIST_BYTES))
			return false;
		if (!AppendStringBounded (output,
			"# IP or Base64 router hash,expiration (ms)\n",
			SYBIL_PERSIST_MAX_BLOCKLIST_BYTES))
			return false;
		for (const auto * entry : ordered)
		{
			std::string keyText;
			if (!FormatSybilBlocklistKey (entry->key, keyText))
				return false;
			std::string line;
			line.reserve (96);
			if (!AppendStringBounded (line, keyText,
				SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES)
				|| !AppendStringBounded (line, ",",
					SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES)
				|| !AppendStringBounded (line,
					std::to_string (entry->expiresAtMs),
					SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES)
				|| !AppendStringBounded (line, "\n",
					SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES))
				return false;
			if (!AppendStringBounded (output, line,
				SYBIL_PERSIST_MAX_BLOCKLIST_BYTES))
				return false;
		}
		text = std::move (output);
		return true;
	}

	bool MergeSybilBlocklist (
		std::span<const SybilBlocklistRecord> existing,
		std::span<const SybilBlocklistRecord> additions,
		std::vector<SybilBlocklistRecord> & merged)
	{
		merged.clear ();
		if (existing.size () > SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES
			|| additions.size () > SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES)
			return false;
		std::map<SybilBlocklistKey, int64_t> map;
		auto add = [&] (std::span<const SybilBlocklistRecord> list) {
			for (const auto & record : list)
			{
				const bool valid = record.key.kind
						== SybilBlocklistKeyKind::Ipv4
					|| record.key.kind == SybilBlocklistKeyKind::Ipv6
					|| record.key.kind
						== SybilBlocklistKeyKind::RouterHash;
				if (!valid) return false;
				const auto found = map.find (record.key);
				if (found == map.end ())
				{
					if (map.size ()
						>= SYBIL_PERSIST_MAX_BLOCKLIST_ENTRIES)
						return false;
					map.emplace (record.key, record.expiresAtMs);
				}
				else if (record.expiresAtMs > found->second)
					found->second = record.expiresAtMs;
			}
			return true;
		};
		if (!add (existing) || !add (additions))
		{
			merged.clear ();
			return false;
		}
		merged.reserve (map.size ());
		for (const auto & [key, expiry] : map)
		{
			SybilBlocklistRecord record;
			record.key = key;
			record.expiresAtMs = expiry;
			merged.push_back (record);
		}
		return true;
	}

	SybilRetentionPlan PlanSybilReportRetention (uint64_t nowMs,
		int64_t configuredAgeMs, uint64_t frequencyMs,
		std::span<const uint64_t> reportTimestamps)
	{
		SybilRetentionPlan plan;
		if (configuredAgeMs <= 0) return plan;
		const uint64_t doubled = frequencyMs
				> std::numeric_limits<uint64_t>::max () / 2
			? std::numeric_limits<uint64_t>::max ()
			: frequencyMs * 2;
		uint64_t age = static_cast<uint64_t> (configuredAgeMs);
		if (age < doubled) age = doubled;
		plan.effectiveAgeMs = age;
		if (age < SYBIL_RETENTION_MIN_MS) return plan;
		plan.deletionEnabled = true;
		const uint64_t cutoff = age >= nowMs ? 0 : nowMs - age;
		std::vector<uint64_t> heap;
		const size_t cap = SYBIL_PERSIST_MAX_RETENTION_DELETIONS;
		heap.reserve (std::min (reportTimestamps.size (), cap));
		for (const uint64_t timestamp : reportTimestamps)
		{
			if (!(timestamp < cutoff)) continue;
			if (heap.size () < cap)
			{
				heap.push_back (timestamp);
				std::push_heap (heap.begin (), heap.end ());
			}
			else if (timestamp < heap.front ())
			{
				std::pop_heap (heap.begin (), heap.end ());
				heap.back () = timestamp;
				std::push_heap (heap.begin (), heap.end ());
				plan.truncated = true;
			}
			else
				plan.truncated = true;
		}
		std::sort (heap.begin (), heap.end ());
		plan.deleteTimestamps = std::move (heap);
		return plan;
	}
}
}
