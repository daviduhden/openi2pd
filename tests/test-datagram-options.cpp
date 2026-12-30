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
