/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Gzip.
 *
 * Implements gzip inflate and deflate over zlib for I2NP payloads,
 * including i2pd's stored (uncompressed) block form and 16 KiB
 * streaming through iostreams. Every declared length is checked against
 * both the input and output bounds before copying or inflating, and
 * stream-level errors are reported through the stream state.
 *
 */

#include <string.h> /* memset */
#include <array>
#include <limits>
#include "Log.h"
#include "I2PEndian.h"
#include "Gzip.h"

namespace i2p
{
namespace data
{
	constexpr size_t GZIP_CHUNK_SIZE = 16384;

	namespace
	{
		// zlib describes its input and output through 32-bit uInt fields.
		// Reject buffers that cannot be represented instead of silently
		// truncating them.
		bool IsZlibLength (size_t len)
		{
			return len <= std::numeric_limits<uInt>::max ();
		}

		bool ResetInflator (z_stream & inflator)
		{
			const int err = inflateReset (&inflator);
			if (err != Z_OK)
			{
				LogPrint (eLogError, "Gzip: Inflate reset error ", err);
				return false;
			}
			return true;
		}
	}

	GzipInflator::GzipInflator ()
		: m_IsDirty (false)
	{
		memset (&m_Inflator, 0, sizeof (m_Inflator));
		inflateInit2 (&m_Inflator, MAX_WBITS + 16); // gzip
	}

	GzipInflator::~GzipInflator ()
	{
		inflateEnd (&m_Inflator);
	}

	size_t GzipInflator::Inflate (const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen)
	{
		size_t written = 0;
		return InflateFixed (in, inLen, out, outLen, written, true) ? written : 0;
	}

	bool GzipInflator::InflateChecked (
		const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen, size_t & resultLen)
	{
		return InflateFixed (in, inLen, out, outLen, resultLen, false);
	}

	bool GzipInflator::InflateFixed (
		const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen, size_t & resultLen, bool allowStoredPrefix)
	{
		resultLen = 0;
		if (!in || !out || inLen < 20) return false; // min 20 compressed, 23 uncompressed
		// I2CP puts ports and protocol in MTIME and OS. Leave those fields
		// unrestricted and let zlib handle headers with optional fields.
		if (in[3] == 0 && in[10] == 0x01)
		{
			const uint16_t len = bufle16toh (in + 11);
			if (in[0] != 0x1f || in[1] != 0x8b || in[2] != Z_DEFLATED ||
				inLen < 23U + len || (!allowStoredPrefix && len > outLen) ||
				bufle16toh (in + 13) != 0xffff - len || bufle32toh (in + 19 + len) != len ||
				bufle32toh (in + 15 + len) != crc32 (0, in + 15, len))
			{
				LogPrint (eLogError, "Gzip: Invalid stored member or insufficient output space");
				return false;
			}
			resultLen = len > outLen ? outLen : len;
			if (resultLen) memcpy (out, in + 15, resultLen);
			return true;
		}
		if (!IsZlibLength (inLen) || !IsZlibLength (outLen))
		{
			LogPrint (eLogError, "Gzip: Buffer is too large");
			return false;
		}
		if (m_IsDirty && !ResetInflator (m_Inflator)) return false;
		m_IsDirty = true;
		m_Inflator.next_in = const_cast<uint8_t *> (in);
		m_Inflator.avail_in = static_cast<uInt> (inLen);
		m_Inflator.next_out = out;
		m_Inflator.avail_out = static_cast<uInt> (outLen);
		int err = inflate (&m_Inflator, Z_NO_FLUSH);
		if (err == Z_STREAM_END)
		{
			resultLen = outLen - m_Inflator.avail_out;
			return true;
		}
		if (err) LogPrint (eLogError, "Gzip: Inflate error ", err);
		return false;
	}

	void GzipInflator::Inflate (const uint8_t * in, size_t inLen, std::ostream & os)
	{
		if (!in)
		{
			LogPrint (eLogError, "Gzip: Null input");
			os.setstate (std::ios_base::failbit);
			return;
		}
		if (!IsZlibLength (inLen))
		{
			LogPrint (eLogError, "Gzip: Input is too large");
			os.setstate (std::ios_base::failbit);
			return;
		}
		if (m_IsDirty && !ResetInflator (m_Inflator))
		{
			os.setstate (std::ios_base::failbit);
			return;
		}
		m_IsDirty = true;
		std::array<uint8_t, GZIP_CHUNK_SIZE> out;
		m_Inflator.next_in = const_cast<uint8_t *> (in);
		m_Inflator.avail_in = static_cast<uInt> (inLen);
		for (;;)
		{
			m_Inflator.next_out = out.data ();
			m_Inflator.avail_out = static_cast<uInt> (GZIP_CHUNK_SIZE);
			const int ret = inflate (&m_Inflator, Z_NO_FLUSH);
			if (ret != Z_OK && ret != Z_STREAM_END)
			{
				LogPrint (eLogError, "Gzip: Inflate error ", ret);
				os.setstate (std::ios_base::failbit);
				return;
			}
			const size_t produced = GZIP_CHUNK_SIZE - m_Inflator.avail_out;
			if (produced)
				os.write (reinterpret_cast<const char *> (out.data ()),
					static_cast<std::streamsize> (produced));
			if (!os) return;
			if (ret == Z_STREAM_END) return;
			if (m_Inflator.avail_out != 0)
			{
				// All input was consumed without reaching the end of the
				// gzip member, so the stream is truncated.
				LogPrint (eLogError, "Gzip: Truncated stream");
				os.setstate (std::ios_base::failbit);
				return;
			}
		}
	}

	void GzipInflator::Inflate (std::istream & in, std::ostream & out)
	{
		if (m_IsDirty && !ResetInflator (m_Inflator))
		{
			out.setstate (std::ios_base::failbit);
			return;
		}
		m_IsDirty = true;
		std::array<uint8_t, GZIP_CHUNK_SIZE> buf, outBuf;
		bool streamEnded = false;
		while (!in.eof () && !streamEnded)
		{
			in.read (reinterpret_cast<char *> (buf.data ()), GZIP_CHUNK_SIZE);
			const std::streamsize got = in.gcount ();
			if (got <= 0)
			{
				if (in.bad ())
				{
					LogPrint (eLogError, "Gzip: Input stream error");
					out.setstate (std::ios_base::failbit);
				}
				break;
			}
			m_Inflator.next_in = buf.data ();
			m_Inflator.avail_in = static_cast<uInt> (got);
			for (;;)
			{
				const uInt beforeIn = m_Inflator.avail_in;
				m_Inflator.next_out = outBuf.data ();
				m_Inflator.avail_out = static_cast<uInt> (GZIP_CHUNK_SIZE);
				const int ret = inflate (&m_Inflator, Z_NO_FLUSH);
				if (ret == Z_BUF_ERROR && m_Inflator.avail_in == 0) break; // need more input
				if (ret != Z_OK && ret != Z_STREAM_END)
				{
					LogPrint (eLogError, "Gzip: Inflate error ", ret);
					out.setstate (std::ios_base::failbit);
					return;
				}
				const size_t produced = GZIP_CHUNK_SIZE - m_Inflator.avail_out;
				if (produced)
					out.write (reinterpret_cast<const char *> (outBuf.data ()),
						static_cast<std::streamsize> (produced));
				if (!out) return;
				if (ret == Z_STREAM_END)
				{
					streamEnded = true;
					break;
				}
				if (m_Inflator.avail_in == 0 && m_Inflator.avail_out != 0) break; // consumed this chunk
				if (m_Inflator.avail_in == beforeIn && produced == 0)
				{
					LogPrint (eLogError, "Gzip: Inflate made no progress");
					out.setstate (std::ios_base::failbit);
					return;
				}
			}
		}
		if (!streamEnded && out)
		{
			LogPrint (eLogError, "Gzip: Truncated stream");
			out.setstate (std::ios_base::failbit);
		}
	}

	GzipDeflator::GzipDeflator ()
		: m_IsDirty (false)
	{
		memset (&m_Deflator, 0, sizeof (m_Deflator));
		deflateInit2 (
			&m_Deflator, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY); // 15 + 16 sets gzip
	}

	GzipDeflator::~GzipDeflator ()
	{
		deflateEnd (&m_Deflator);
	}

	void GzipDeflator::SetCompressionLevel (int level)
	{
		deflateParams (&m_Deflator, level, Z_DEFAULT_STRATEGY);
	}

	size_t GzipDeflator::Deflate (const uint8_t * in, size_t inLen, uint8_t * out, size_t outLen)
	{
		if (!out || (!in && inLen)) return 0;
		if (m_IsDirty && deflateReset (&m_Deflator) != Z_OK) return 0;
		m_IsDirty = true;
		if (!IsZlibLength (inLen) || !IsZlibLength (outLen))
		{
			LogPrint (eLogError, "Gzip: Buffer is too large");
			return 0;
		}
		m_Deflator.next_in = const_cast<uint8_t *> (in);
		m_Deflator.avail_in = static_cast<uInt> (inLen);
		m_Deflator.next_out = out;
		m_Deflator.avail_out = static_cast<uInt> (outLen);
		int err;
		if ((err = deflate (&m_Deflator, Z_FINISH)) == Z_STREAM_END)
		{
			out[9] = 0xff; // OS is always unknown
			return outLen - m_Deflator.avail_out;
		}
		// else
		if (err) LogPrint (eLogError, "Gzip: Deflate error ", err);
		return 0;
	}

	size_t GzipDeflator::Deflate (
		const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * out, size_t outLen)
	{
		if (!out) return 0;
		if (m_IsDirty && deflateReset (&m_Deflator) != Z_OK) return 0;
		m_IsDirty = true;
		if (!IsZlibLength (outLen))
		{
			LogPrint (eLogError, "Gzip: Buffer is too large");
			return 0;
		}
		size_t offset = 0;
		int err = 0;
		for (const auto & it : bufs)
		{
			if (it.second > 0)
			{
				if (!it.first) return 0;
				if (!IsZlibLength (it.second))
				{
					LogPrint (eLogError, "Gzip: Input is too large");
					return 0;
				}
				m_Deflator.next_in = const_cast<uint8_t *> (it.first);
				m_Deflator.avail_in = static_cast<uInt> (it.second);
				m_Deflator.next_out = out + offset;
				m_Deflator.avail_out = static_cast<uInt> (outLen - offset);
				err = deflate (&m_Deflator, Z_NO_FLUSH);
				if (err) break;
				offset = outLen - m_Deflator.avail_out;
			}
		}
		if (!err)
		{
			// finish the stream
			m_Deflator.next_in = nullptr;
			m_Deflator.avail_in = 0;
			m_Deflator.next_out = out + offset;
			m_Deflator.avail_out = static_cast<uInt> (outLen - offset);
			err = deflate (&m_Deflator, Z_FINISH);
			if (err == Z_STREAM_END)
			{
				out[9] = 0xff; // OS is always unknown
				return outLen - m_Deflator.avail_out;
			}
		}
		if (err)
			LogPrint (eLogError, "Gzip: Deflate error ", err);
		else
			LogPrint (eLogError, "Gzip: Deflate error, output buffer is too small");
		return 0;
	}

	size_t GzipNoCompression (const uint8_t * in, uint16_t inLen, uint8_t * out, size_t outLen)
	{
		static constexpr uint8_t gzipHeader[11] = { 0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x01 };
		if (!out || (!in && inLen) || outLen < 23U + inLen) return 0;
		memcpy (out, gzipHeader, 11);
		htole16buf (out + 11, inLen);
		htole16buf (out + 13, 0xffff - inLen);
		if (inLen > 0)
		{
			memcpy (out + 15, in, inLen);
			htole32buf (out + inLen + 15, static_cast<uint32_t> (crc32 (0, in, inLen)));
			htole32buf (out + inLen + 19, inLen);
		}
		else
			memset (out + 15, 0, 8);
		return inLen + 23;
	}

	size_t GzipNoCompression (
		const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * out, size_t outLen)
	{
		static constexpr uint8_t gzipHeader[11] = { 0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xff, 0x01 };
		if (!out || outLen < 23) return 0;
		memcpy (out, gzipHeader, 11);
		uLong crc = 0;
		size_t len = 0;
		for (const auto & it : bufs)
		{
			if (it.second > 0)
			{
				// Check the remaining block and output space before adding
				// the next length, including on 32-bit targets.
				if (!it.first || it.second > 0xffffU - len || it.second > outLen - 23 - len) return 0;
				memcpy (out + 15 + len, it.first, it.second);
				crc = crc32 (crc, it.first, static_cast<uInt> (it.second));
				len += it.second;
			}
		}
		htole32buf (out + len + 15, static_cast<uint32_t> (crc));
		htole32buf (out + len + 19, static_cast<uint32_t> (len));
		htole16buf (out + 11, static_cast<uint16_t> (len));
		htole16buf (out + 13, static_cast<uint16_t> (0xffff - len));
		return len + 23;
	}

} // data
} // i2p
