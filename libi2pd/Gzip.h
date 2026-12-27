/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Gzip.
 *
 * Streaming zlib wrappers for gzip inflate and deflate, including
 * multi-buffer compression, checked inflation that distinguishes a
 * valid empty stream from a malformed one, and a stored-block encoder
 * for payloads smaller than 64 KiB.
 *
 */

#ifndef GZIP_H__
#define GZIP_H__

#include <inttypes.h>
#include <iostream>
#include <utility>
#include <zlib.h>
#include <vector>

namespace i2p
{
namespace data
{
	/// Stateful gzip member inflator; not thread-safe. The buffer
	/// calls reset zlib before a new stream, but a valid empty member
	/// and a failure both return zero from the plain overload.
	class GzipInflator
	{
	public:
		GzipInflator ();
		~GzipInflator ();
		GzipInflator (const GzipInflator &) = delete;
		GzipInflator & operator= (const GzipInflator &) = delete;

		/// Inflate one gzip stream into a fixed output buffer. Null input
		/// or output returns 0; reusable after prior calls.
		/// @return Bytes written, or 0 when input is too short, the
		///         stored length exceeds input, inflation fails or a
		///         compressed stream needs more than outLen. A stored
		///         block larger than outLen is copied only up to outLen;
		///         a valid empty stream also yields 0. Use
		///         InflateChecked() to tell success from failure.
		size_t Inflate (const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen);
		/// Validate and inflate one gzip stream and report the exact
		/// uncompressed length. Rejects null buffers, stored blocks
		/// whose declared length exceeds input or output, and
		/// truncated/malformed streams; reusable after failures.
		bool InflateChecked (const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen, size_t & resultLen);
		/// Stream output in 16 KiB chunks to @a os; resets prior state,
		/// sets failbit on null/truncated/malformed input or output
		/// failure, and remains reusable afterward.
		void Inflate (const uint8_t * in, size_t inLen, std::ostream & os);
		/// Read @a in in 16 KiB chunks until EOF and inflate one
		/// continuous gzip member into @a out; sets failbit on malformed,
		/// truncated or output-failing streams.
		void Inflate (std::istream & in, std::ostream & out);

	private:
		bool InflateFixed (
			const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen, size_t & resultLen, bool allowStoredPrefix);
		z_stream m_Inflator;
		bool m_IsDirty;
	};

	/// Stateful gzip deflator; not thread-safe. Each Deflate call
	/// writes one complete gzip member and resets before the next
	/// call. Returns zero on a size, provider or capacity failure.
	class GzipDeflator
	{
	public:
		GzipDeflator ();
		~GzipDeflator ();
		GzipDeflator (const GzipDeflator &) = delete;
		GzipDeflator & operator= (const GzipDeflator &) = delete;

		void SetCompressionLevel (int level);
		size_t Deflate (const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen);
		size_t Deflate (const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * out, size_t outLen);

	private:
		z_stream m_Deflator;
		bool m_IsDirty;
	};

	/// Emit a stored-deflate gzip member for input below 64 KiB.
	/// Returns the written length, or zero when `out` cannot hold
	/// `inLen + 23` bytes or total input exceeds 65535 bytes.
	size_t GzipNoCompression (const uint8_t * in, uint16_t inLen, uint8_t * out, size_t outLen);
	/// Multi-buffer variant; the total is at most 65535 bytes and each
	/// non-empty piece must fit a 32-bit zlib CRC length.
	size_t GzipNoCompression (
		const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * out, size_t outLen);
} // data
} // i2p

#endif /* GZIP_H__ */
