/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test datagram options.
 *
 * Checks Datagram2/3 options parsing, including a zero-length mapping,
 * bounded length prefixes, trailing application data and empty gzip
 * output, matching Java's permissive but bounded load path.
 *
 */

#include <array>
#include <cassert>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

#include "Datagram.h"
#include "Gzip.h"

int main ()
{
	using namespace i2p::datagram;

	i2p::util::Mapping options;
	std::array<uint8_t, 8> output {};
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
	}
	i2p::util::Mapping full;
	for (int i = 100; i < 355; ++i)
		assert (full.Insert (std::to_string (i), std::string (250, 'v')));
	assert (full.ToBufferExact (large) == 65537);
	assert (large[0] == 255 && large[1] == 255 && large.back () == 0xcc);
	assert (full.Insert ("z", ""));
	assert (!full.EncodedSize ());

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

	return 0;
}
