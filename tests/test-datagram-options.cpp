/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test datagram options.
 *
 * Checks Datagram2/3 options parsing, including a zero-length mapping,
 * bounded length prefixes, trailing application data, empty gzip output
 * and gzip inflator reuse/reset after malformed input, matching Java's
 * permissive but bounded load path.
 *
 */

#include <array>
#include <cassert>
#include <sstream>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

#include "Datagram.h"
#include "Gzip.h"

namespace
{
static_assert (!std::is_copy_constructible_v<i2p::data::GzipInflator>);
static_assert (!std::is_copy_assignable_v<i2p::data::GzipInflator>);
static_assert (!std::is_copy_constructible_v<i2p::data::GzipDeflator>);
static_assert (!std::is_copy_assignable_v<i2p::data::GzipDeflator>);

void TestStoredGzip ()
{
	using namespace i2p::data;
	const std::array<uint8_t, 3> input { 1, 2, 3 };
	std::array<uint8_t, 26> wire { };
	std::vector<std::pair<const uint8_t *, size_t>> parts { { input.data (), 1 }, { nullptr, 0 },
		{ input.data () + 1, 2 } };
	assert (GzipNoCompression (parts, wire.data (), wire.size ()) == wire.size ());
	// I2CP embeds the ports and protocol in these header bytes.
	wire[4] = 1;
	wire[6] = 2;
	wire[9] = 17;
	GzipInflator decoder;
	std::array<uint8_t, 3> output { };
	size_t written = 0;
	// Magic, method, NLEN, body, CRC32 and ISIZE must all be checked.
	for (const auto offset : std::array<size_t, 6> { 0, 2, 13, 15, 18, 22 })
	{
		auto bad = wire;
		bad[offset] ^= 1;
		written = 42;
		assert (!decoder.InflateChecked (bad.data (), bad.size (), output.data (), output.size (), written));
		assert (written == 0);
		assert (decoder.Inflate (bad.data (), bad.size (), output.data (), 1) == 0);
	}
	assert (!decoder.InflateChecked (wire.data (), wire.size () - 1, output.data (), output.size (), written));
	assert (!decoder.InflateChecked (wire.data (), wire.size (), output.data (), 1, written));
	assert (decoder.Inflate (wire.data (), wire.size (), output.data (), 1) == 1 && output[0] == input[0]);
	assert (decoder.InflateChecked (wire.data (), wire.size (), output.data (), output.size (), written));
	assert (written == input.size () && output == input);
	// A one-byte name starting with 0x01 is not a stored block header.
	std::vector<uint8_t> named (wire.begin (), wire.end ());
	named[3] = 8;
	named.insert (named.begin () + 10, { 1, 0 });
	assert (decoder.InflateChecked (named.data (), named.size (), output.data (), output.size (), written));
	assert (written == input.size () && output == input);

	assert (!GzipNoCompression (parts, wire.data (), wire.size () - 1));
	parts.back ().second = std::numeric_limits<size_t>::max ();
	assert (!GzipNoCompression (parts, wire.data (), wire.size ()));
	parts.back () = { nullptr, 1 };
	assert (!GzipNoCompression (parts, wire.data (), wire.size ()));
	assert (!GzipNoCompression (nullptr, 1, wire.data (), wire.size ()));
	assert (GzipNoCompression (nullptr, 0, wire.data (), wire.size ()) == 23);
	assert (decoder.InflateChecked (wire.data (), 23, output.data (), 0, written) && written == 0);
}

std::vector<uint8_t> CompressGzip (const std::vector<uint8_t> & input)
{
	i2p::data::GzipDeflator deflator;
	std::vector<uint8_t> output (input.size () + 4096);
	const size_t written = deflator.Deflate (input.data (), input.size (), output.data (), output.size ());
	assert (written > 0);
	output.resize (written);
	return output;
}

std::vector<uint8_t> MalformedGzip ()
{
	std::vector<uint8_t> corrupt (20, 0xff);
	corrupt[0] = 0x1f;
	corrupt[1] = 0x8b;
	corrupt[2] = 0x08;
	for (size_t i = 3; i < 10; ++i) corrupt[i] = 0;
	corrupt[9] = 0xff;
	corrupt[10] = 0x06; // reserved deflate block type
	return corrupt;
}

void TestGzipInflatorReuseAndMalformed ()
{
	const std::vector<uint8_t> payload { 'g', 'z', 'i', 'p', ' ', 'r', 'e', 'u', 's', 'e', ' ', 't', 'e', 's', 't' };
	const std::string expectedPayload (reinterpret_cast<const char *> (payload.data ()), payload.size ());
	const auto compressed = CompressGzip (payload);
	const auto corrupt = MalformedGzip ();

	i2p::data::GzipInflator inflator;
	std::array<uint8_t, 256> output { };
	// Null buffers must be rejected before dereferencing.
	assert (inflator.Inflate (nullptr, 20, output.data (), output.size ()) == 0);
	assert (inflator.Inflate (compressed.data (), compressed.size (), nullptr, output.size ()) == 0);

	size_t written = inflator.Inflate (compressed.data (), compressed.size (), output.data (), output.size ());
	assert (written == payload.size ());
	assert (std::memcmp (output.data (), payload.data (), payload.size ()) == 0);
	// Fixed-buffer reuse resets the previous stream.
	written = inflator.Inflate (compressed.data (), compressed.size (), output.data (), output.size ());
	assert (written == payload.size ());
	assert (std::memcmp (output.data (), payload.data (), payload.size ()) == 0);

	// A malformed stream fails without ending the zlib state; the next valid
	// stream must still inflate after reset.
	assert (inflator.Inflate (corrupt.data (), corrupt.size (), output.data (), output.size ()) == 0);
	written = inflator.Inflate (compressed.data (), compressed.size (), output.data (), output.size ());
	assert (written == payload.size ());

	size_t checkedLen = 0;
	assert (!inflator.InflateChecked (corrupt.data (), corrupt.size (), output.data (), output.size (), checkedLen));
	assert (checkedLen == 0);
	assert (
		inflator.InflateChecked (compressed.data (), compressed.size (), output.data (), output.size (), checkedLen));
	assert (checkedLen == payload.size ());
	assert (std::memcmp (output.data (), payload.data (), payload.size ()) == 0);

	// Streaming overload resets between complete streams and remains usable
	// after a zlib error (it must not call inflateEnd).
	{
		std::ostringstream first;
		inflator.Inflate (compressed.data (), compressed.size (), first);
		assert (first && first.str () == expectedPayload);
		std::ostringstream second;
		inflator.Inflate (compressed.data (), compressed.size (), second);
		assert (second && second.str () == expectedPayload);
		std::ostringstream malformed;
		inflator.Inflate (corrupt.data (), corrupt.size (), malformed);
		assert (malformed.fail ());
		std::ostringstream truncated;
		inflator.Inflate (compressed.data (), 20, truncated);
		assert (truncated.fail ());
		std::ostringstream nullInput;
		inflator.Inflate (static_cast<const uint8_t *> (nullptr), 20, nullInput);
		assert (nullInput.fail ());
		std::ostringstream recovered;
		inflator.Inflate (compressed.data (), compressed.size (), recovered);
		assert (recovered && recovered.str () == expectedPayload);
	}

	// The istream overload must feed one gzip member across multiple 16 KiB
	// reads and reset on reuse.
	std::vector<uint8_t> largeInput (40000);
	uint32_t state = 0x12345678u;
	for (auto & byte : largeInput)
	{
		state = state * 1664525u + 1013904223u;
		byte = static_cast<uint8_t> (state >> 24);
	}
	const auto largeCompressed = CompressGzip (largeInput);
	assert (largeCompressed.size () > 16384);
	const std::string largeExpected (reinterpret_cast<const char *> (largeInput.data ()), largeInput.size ());
	const std::string largeWire (reinterpret_cast<const char *> (largeCompressed.data ()), largeCompressed.size ());
	for (int pass = 0; pass < 2; ++pass)
	{
		std::istringstream in (largeWire);
		std::ostringstream out;
		inflator.Inflate (in, out);
		assert (out);
		const std::string decoded = out.str ();
		assert (decoded.size () == largeInput.size ());
		assert (std::memcmp (decoded.data (), largeInput.data (), largeInput.size ()) == 0);
	}
	{
		const auto corruptWire = std::string (reinterpret_cast<const char *> (corrupt.data ()), corrupt.size ());
		std::istringstream in (corruptWire);
		std::ostringstream out;
		inflator.Inflate (in, out);
		assert (out.fail ());
		const auto truncatedWire = largeWire.substr (0, 20);
		std::istringstream truncatedIn (truncatedWire);
		std::ostringstream truncatedOut;
		inflator.Inflate (truncatedIn, truncatedOut);
		assert (truncatedOut.fail ());
		std::istringstream recoveredIn (largeWire);
		std::ostringstream recoveredOut;
		inflator.Inflate (recoveredIn, recoveredOut);
		assert (recoveredOut && recoveredOut.str () == largeExpected);
	}
}
} // namespace

int main ()
{
	using namespace i2p::datagram;

	i2p::util::Mapping options;
	std::array<uint8_t, 8> output { };
	assert (options.ToBufferExact (output) == 2);
	assert (!output[0] && !output[1]);
	i2p::util::Mapping pair { { "a", "b" } };
	const std::array<uint8_t, 8> expected { 0, 6, 1, 'a', '=', 1, 'b', ';' };
	assert (pair.ToBufferExact (output) == expected.size ());
	assert (output == expected);
	output.fill (0xcc);
	const auto original = output;
	assert (!pair.ToBufferExact (std::span (output).first (7)));
	assert (!options.ToBufferExact (std::span (output).first (1)));
	assert (output == original);
	std::vector<uint8_t> large (65538, 0xcc);
	for (bool key : { true, false })
	{
		const std::string longString (256, 'x');
		i2p::util::Mapping over;
		assert (over.Insert (key ? longString : "a", key ? "b" : longString));
		assert (!over.ToBufferExact (large));
		assert (large.front () == 0xcc);
		assert (over.ToBuffer (large.data (), large.size ()) == 2);
		assert (large[0] == 0 && large[1] == 0 && large[2] == 0xcc);
		large[0] = large[1] = 0xcc;
	}
	i2p::util::Mapping full;
	for (int i = 100; i < 355; ++i) assert (full.Insert (std::to_string (i), std::string (250, 'v')));
	assert (full.ToBufferExact (large) == 65537);
	assert (large[0] == 255 && large[1] == 255 && large.back () == 0xcc);
	assert (full.Insert ("z", ""));
	assert (!full.EncodedSize ());
	large.resize (65542, 0xcc);
	assert (full.ToBuffer (large.data (), large.size ()) == 65537);
	assert (large[0] == 255 && large[1] == 255 && large[65537] == 0xcc);

	// Zero-length Mapping: two length bytes, no properties.
	const uint8_t empty[] = { 0x00, 0x00, 0xff };
	size_t offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, empty, sizeof (empty), offset));
	assert (offset == 2);
	assert (options.IsEmpty ());

	// A normal mapping written by Mapping::ToBuffer (length prefix
	// included).
	i2p::util::Mapping source;
	assert (source.Insert ("a", "b"));
	uint8_t encoded[64];
	auto encodedLen = source.ToBuffer (encoded, sizeof (encoded));
	assert (encodedLen > 2);

	offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, encoded, encodedLen, offset));
	assert (offset == encodedLen);
	assert (options["a"] == "b");

	// Trailing application data is not consumed by the options parser.
	uint8_t withPayload[80];
	std::memcpy (withPayload, encoded, encodedLen);
	withPayload[encodedLen] = 0x42;
	offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, withPayload, encodedLen + 1, offset));
	assert (offset == encodedLen);

	// Truncated length prefix.
	offset = 0;
	assert (!ParseDatagramOptions (options, empty, 1, offset));
	// Declared mapping length exceeds the buffer.
	const uint8_t tooLong[] = { 0x00, 0x08, 0x01, 0x61 };
	offset = 0;
	assert (!ParseDatagramOptions (options, tooLong, sizeof (tooLong), offset));
	// Offset already at/after the end.
	offset = sizeof (empty);
	assert (!ParseDatagramOptions (options, empty, sizeof (empty), offset));

	// Java DataHelper.readProperties(..., enforceOrder=true) requires
	// complete entries, non-empty strictly increasing keys and no
	// duplicates. Ordering is Java String.compareTo on decoded UTF-16
	// code units, not UTF-8 byte order.
	i2p::util::Mapping sorted;
	assert (sorted.Insert ("a", "1"));
	assert (sorted.Insert ("b", "2"));
	std::array<uint8_t, 32> sortedEncoded { };
	const auto sortedLen = sorted.ToBufferExact (sortedEncoded);
	assert (sortedLen && *sortedLen == 14);
	offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, sortedEncoded.data (), *sortedLen, offset));
	assert (offset == *sortedLen && options["a"] == "1" && options["b"] == "2");

	// U+10000 (F0 90 80 80) is a surrogate pair D800 DC00 and sorts before
	// U+E000 (EE 80 80) by UTF-16 code units, although its UTF-8 bytes sort
	// after U+E000. Both parsing and outbound Mapping serialization must use
	// Java's String.compareTo order.
	const std::string u10000 ("\xF0\x90\x80\x80", 4);
	const std::string uE000 ("\xEE\x80\x80", 3);
	const uint8_t javaUtf16Order[] = { 0x00, 0x11, 0x04, 0xF0, 0x90, 0x80, 0x80, '=', 0x01, '1', ';',
		0x03, 0xEE, 0x80, 0x80, '=', 0x01, '2', ';' };
	const uint8_t reversedUtf16Order[] = { 0x00, 0x11, 0x03, 0xEE, 0x80, 0x80, '=', 0x01, '2', ';',
		0x04, 0xF0, 0x90, 0x80, 0x80, '=', 0x01, '1', ';' };
	offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, javaUtf16Order, sizeof (javaUtf16Order), offset));
	assert (offset == sizeof (javaUtf16Order) && options[u10000] == "1" && options[uE000] == "2");
	offset = 0;
	options.CleanUp ();
	assert (!ParseDatagramOptions (options, reversedUtf16Order, sizeof (reversedUtf16Order), offset));
	assert (offset == 0 && options.IsEmpty ());
	i2p::util::Mapping utf16Ordered;
	assert (utf16Ordered.Insert (uE000, "2"));
	assert (utf16Ordered.Insert (u10000, "1"));
	std::array<uint8_t, 32> utf16Encoded { };
	const auto utf16Len = utf16Ordered.ToBufferExact (utf16Encoded);
	assert (utf16Len && *utf16Len == sizeof (javaUtf16Order));
	assert (std::memcmp (utf16Encoded.data (), javaUtf16Order, sizeof (javaUtf16Order)) == 0);

	// Malformed UTF-8 decodes with Java's U+FFFD replacement semantics, so
	// byte-distinct encodings of the same replacement key compare equal.
	const uint8_t replacementKey[] = { 0x00, 0x06, 0x01, 0xFF, '=', 0x01, '1', ';' };
	offset = 0;
	options.CleanUp ();
	assert (ParseDatagramOptions (options, replacementKey, sizeof (replacementKey), offset));
	assert (options.Contains (std::string_view ("\xEF\xBF\xBD", 3)));
	const uint8_t duplicateReplacement[] = { 0x00, 0x0e, 0x01, 0xFF, '=', 0x01, '1', ';',
		0x03, 0xEF, 0xBF, 0xBD, '=', 0x01, '2', ';' };
	offset = 0;
	options.CleanUp ();
	assert (!ParseDatagramOptions (options, duplicateReplacement, sizeof (duplicateReplacement), offset));
	i2p::util::Mapping replacementMapping;
	assert (replacementMapping.Insert (std::string_view ("\xFF", 1), "1"));
	assert (!replacementMapping.Insert (std::string_view ("\xEF\xBF\xBD", 3), "2"));

	const uint8_t outOfOrder[] = { 0x00, 0x0c, 0x01, 'b', '=', 0x01, '2', ';', 0x01, 'a', '=', 0x01, '1', ';' };
	const uint8_t duplicateKey[] = { 0x00, 0x0c, 0x01, 'a', '=', 0x01, '1', ';', 0x01, 'a', '=', 0x01, '2', ';' };
	const uint8_t missingTerminator[] = { 0x00, 0x05, 0x01, 'a', '=', 0x01, '1' };
	const uint8_t truncatedKey[] = { 0x00, 0x03, 0x05, 'a', '=' };
	const uint8_t emptyKey[] = { 0x00, 0x04, 0x00, '=', 0x00, ';' };
	const uint8_t trailingGarbage[] = { 0x00, 0x07, 0x01, 'a', '=', 0x01, '1', ';', 0xff };
	struct InvalidOptions
	{
		const uint8_t * bytes;
		size_t len;
	};
	const InvalidOptions invalid[] = { { outOfOrder, sizeof (outOfOrder) }, { duplicateKey, sizeof (duplicateKey) },
		{ missingTerminator, sizeof (missingTerminator) }, { truncatedKey, sizeof (truncatedKey) },
		{ emptyKey, sizeof (emptyKey) }, { trailingGarbage, sizeof (trailingGarbage) } };
	for (const auto & bad : invalid)
	{
		options.CleanUp ();
		assert (options.Insert ("keep", "1"));
		offset = 0;
		assert (!ParseDatagramOptions (options, bad.bytes, bad.len, offset));
		assert (offset == 0 && options["keep"] == "1" && !options.Contains ("a") && !options.Contains ("b"));
	}

	// A zero-length mapping is accepted and replaces any prior options.
	options.CleanUp ();
	assert (options.Insert ("keep", "1"));
	offset = 0;
	assert (ParseDatagramOptions (options, empty, sizeof (empty), offset));
	assert (offset == 2 && options.IsEmpty ());

	// A valid gzip stream may produce zero uncompressed bytes. Datagram2/3
	// must deliver that payload rather than treating it as decompression
	// failure. Minimal empty gzip member: header, one final empty DEFLATE
	// block and the CRC/ISIZE trailer.
	const uint8_t gzip[] = { 0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0x03, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00 };
	i2p::data::GzipInflator inflator;
	uint8_t uncompressed[1] = { 0xaa };
	size_t uncompressedLen = 123;
	assert (inflator.InflateChecked (gzip, sizeof (gzip), uncompressed, sizeof (uncompressed), uncompressedLen));
	assert (uncompressedLen == 0);
	assert (uncompressed[0] == 0xaa);

	TestStoredGzip ();
	TestGzipInflatorReuseAndMalformed ();

	return 0;
}
