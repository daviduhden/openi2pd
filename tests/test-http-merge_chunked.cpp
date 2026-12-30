/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test http merge chunked.
 *
 * Checks chunked-response de-framing: hex sizes, chunk extensions,
 * content concatenation and rejection of truncated, non-hex or
 * trailing-garbage input without partial output.
 *
 */

#include <cassert>
#include "HTTP.h"

using namespace i2p::http;

int main ()
{
	const char * buf = "4\r\n"
					   "HTTP\r\n"
					   "A\r\n"
					   " response \r\n"
					   "E\r\n"
					   "with \r\n"
					   "chunks.\r\n"
					   "0\r\n"
					   "\r\n";
	std::stringstream in (buf);
	std::stringstream out;

	assert (MergeChunkedResponse (in, out) == true);
	assert (out.str () == "HTTP response with \r\nchunks.");

	/* a chunk that promises more bytes than the response carries */
	std::stringstream truncated ("20\r\nshort\r\n");
	std::stringstream out2;

	assert (MergeChunkedResponse (truncated, out2) == false);

	/* chunk extensions are legal and must be ignored */
	std::stringstream extended ("3;foo=bar\r\nabc\r\n0\r\n\r\n");
	std::stringstream out3;
	assert (MergeChunkedResponse (extended, out3) == true);
	assert (out3.str () == "abc");

	/* Reject non-hex digits and trailing garbage instead of parsing a
	 * prefix. */
	std::stringstream invalid ("zz\r\nabc\r\n0\r\n\r\n");
	std::stringstream out4;
	assert (MergeChunkedResponse (invalid, out4) == false);

	std::stringstream trailing ("3x\r\nabc\r\n0\r\n\r\n");
	std::stringstream out5;
	assert (MergeChunkedResponse (trailing, out5) == false);

	/* Missing final chunk, invalid body terminator and truncated trailer. */
	std::stringstream missingFinal ("4\r\nHTTP\r\n");
	std::stringstream out6;
	assert (MergeChunkedResponse (missingFinal, out6) == false);

	std::stringstream badTerminator ("4\r\nHTTPXX\r\n0\r\n\r\n");
	std::stringstream out7;
	assert (MergeChunkedResponse (badTerminator, out7) == false);

	std::stringstream truncatedTrailer ("4\r\nHTTP\r\n0\r\n");
	std::stringstream out8;
	assert (MergeChunkedResponse (truncatedTrailer, out8) == false);

	std::stringstream withTrailer ("3\r\nabc\r\n0\r\nX-Test: yes\r\n\r\n");
	std::stringstream out9;
	assert (MergeChunkedResponse (withTrailer, out9) == true);
	assert (out9.str () == "abc");

	return 0;
}
