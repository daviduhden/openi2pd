/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: negotiated I2P HTTP content coding.
 */

#ifndef I2P_HTTP_GZIP_H__
#define I2P_HTTP_GZIP_H__

#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <zlib.h>

namespace i2p::client
{
	/// Per-service counters describe completed representations,
	/// independent of transport retransmissions or stream gzip.
	struct HTTPGzipStats
	{
		std::atomic<bool> enabled { false };
		std::atomic<uint64_t> plain { 0 }, encoded { 0 };
	};

	/// Parse the explicit I2P coding, never infer it from '*'.
	/// Invalid or contradictory quality values veto negotiation.
	class HTTPGzipOffer
	{
	public:
		static constexpr std::string_view JavaOffer =
			"x-i2p-gzip;q=1.0, identity;q=0.5, deflate;q=0, gzip;q=0, *;q=0";

		static bool Equal (std::string_view a, std::string_view b)
		{
			auto fold = [] (char c) { return c >= 'A' && c <= 'Z' ? c + 32 : static_cast<int> (c); };
			if (a.size () != b.size ()) return false;
			for (size_t i = 0; i < a.size (); ++i) if (fold (a[i]) != fold (b[i])) return false;
			return true;
		}

		static std::string_view Trim (std::string_view text)
		{
			while (text.starts_with (' ') || text.starts_with ('\t')) text.remove_prefix (1);
			while (text.ends_with (' ') || text.ends_with ('\t')) text.remove_suffix (1);
			return text;
		}

		static bool Sensitive (std::string_view name)
		{
			for (auto field : { "Authorization", "Proxy-Authorization", "Cookie", "Cookie2", "Range",
				"Content-Length", "Transfer-Encoding", "Content-Encoding", "Upgrade", "Expect", "Trailer",
				"X-API-Key", "X-Auth-Token", "X-CSRF-Token" })
				if (Equal (name, field)) return true;
			return false;
		}

		/// Inspect one complete field before header rewriting.
		void Field (std::string_view name, std::string_view value)
		{
			if (Sensitive (name) || Equal (name, "Cache-Control") ||
				(Equal (name, "Connection") && !Equal (Trim (value), "close")
					&& !Equal (Trim (value), "keep-alive"))) m_Denied = true;
			if (!Equal (name, "X-Accept-Encoding") && !Equal (name, "Accept-Encoding")) return;
			while (!value.empty ())
			{
				auto comma = value.find (',');
				auto entry = Trim (value.substr (0, comma));
				auto split = entry.find (';');
				if (Equal (Trim (entry.substr (0, split)), "x-i2p-gzip"))
				{
					if (m_Seen || (split != entry.npos && !Positive (Trim (entry.substr (split + 1)))))
						m_Denied = true;
					m_Seen = true;
				}
				if (comma == value.npos) break;
				value.remove_prefix (comma + 1);
			}
		}

		bool Seen () const { return m_Seen; }
		bool Accepted () const { return m_Seen && !m_Denied; }

	private:
		static bool Positive (std::string_view q)
		{
			if (q.size () < 3 || q.size () > 7 || !Equal (q.substr (0, 2), "q=")) return false;
			q.remove_prefix (2);
			if (q.size () == 1) return q == "1";
			if ((q.front () != '0' && q.front () != '1') || q[1] != '.') return false;
			auto digits = q.substr (2);
			return q.front () == '1' ? digits.find_first_not_of ('0') == digits.npos
				: digits.find_first_not_of ("0123456789") == digits.npos && digits.find_first_not_of ('0') != digits.npos;
		}
		bool m_Seen = false, m_Denied = false;
	};

	/// One response per connection. Only publish decoded bytes
	/// after CRC, gzip end marker and framing validation. The owner
	/// serializes all calls, including release after socket writes.
	class HTTPGzipFilter final
	{
	public:
		enum class Result { Pass, Pending, Done, Reject };
		static constexpr size_t MaxPlain = 512 * 1024, MaxServer = 48 * 1024;
		HTTPGzipFilter () = default;
		HTTPGzipFilter (const HTTPGzipFilter &) = delete;
		HTTPGzipFilter & operator= (const HTTPGzipFilter &) = delete;
		~HTTPGzipFilter ()
		{
			if (m_Inflating) inflateEnd (&m_Z);
			if (m_Charged) --s_Active;
		}

		/// The first input is the complete sanitized header plus
		/// any body prefix. Subsequent inputs contain only body.
		/// Pass forwards input unchanged. Done pins Output().
		Result Feed (std::string_view input, bool server, HTTPGzipStats * stats)
		{
			if (m_State == Result::Done || m_State == Result::Reject) return m_State = Result::Reject;
			if (m_State == Result::Pass) return m_State;
			try
			{
				if (!m_Charged)
				{
					auto status = Begin (input, server, stats != nullptr);
					if (status != Result::Pending) return m_State = status;
					if (s_Active.fetch_add (1) >= 16)
					{
						--s_Active;
						return m_State = server ? Result::Pass : Result::Reject;
					}
					m_Charged = true;
				}
				if (!stats) return m_State = Result::Reject;
				return m_State = server ? Compress (input, *stats) : Expand (input, *stats);
			}
			catch (...) { return m_State = Result::Reject; }
		}

		std::string_view Output () const { return m_State == Result::Done ? m_Output : std::string_view {}; }

	private:
		using Offer = HTTPGzipOffer;
		// Sanitize the header and decide whether to negotiate x-i2p-gzip.
		// Server compression is offered only for a 200 shared text
		// response with a known length in [1300, MaxServer], a matching
		// negotiated offer and no sensitive or conflicting headers.
		// Client decoding accepts only an explicitly negotiated 200
		// response with no sensitive headers and bounds decoded bytes by
		// MaxPlain. Requests carrying sensitive fields are filtered by
		// HTTPGzipOffer before an offer is made. At most 16 filters are
		// active globally; a server over the cap passes through, while a
		// client decode fails closed.
		Result Begin (std::string_view & input, bool server, bool negotiated)
		{
			const auto end = input.find ("\r\n\r\n");
			if (end == input.npos || end + 4 > 8192) return Result::Reject;
			auto header = input.substr (0, end + 2);
			input.remove_prefix (end + 4);
			bool safe = header.starts_with ("HTTP/1.1 200 ") || header.starts_with ("HTTP/1.0 200 ");
			bool encoded = false, coding = false, shared = false, text = false, connection = false;
			while (!header.empty ())
			{
				auto eol = header.find ("\r\n");
				if (eol == header.npos) return Result::Reject;
				const auto line = header.substr (0, eol);
				header.remove_prefix (eol + 2);
				bool omit = false;
				if (line.find_first_of ("\r\n") != line.npos || line.find ('\0') != line.npos) return Result::Reject;
				if (!m_Output.empty ())
				{
					auto at = line.find (':');
					if (!at || at == line.npos) return Result::Reject;
					auto name = line.substr (0, at), value = Offer::Trim (line.substr (at + 1));
					if (name.find_first_of (" \t") != name.npos) return Result::Reject;
					if (Offer::Equal (name, "Content-Encoding"))
					{
						if (coding) return Result::Reject;
						coding = true;
						encoded = Offer::Equal (value, "x-i2p-gzip");
						if (!server && !encoded && value.find (',') != value.npos) return Result::Reject;
						omit = encoded;
					}
					else if (Offer::Equal (name, "Content-Length"))
					{
						size_t bytes = 0;
						const auto last = value.data () + value.size ();
						const auto parsed = std::from_chars (value.data (), last, bytes);
						if (m_Length || parsed.ec != std::errc {} || parsed.ptr != last) return Result::Reject;
						m_Length = bytes;
						omit = true;
					}
					else if (Offer::Equal (name, "Transfer-Encoding"))
					{
						if (m_Chunked || !Offer::Equal (value, "chunked")) return Result::Reject;
						m_Chunked = omit = true;
					}
					else if (Offer::Equal (name, "Content-Type"))
					{
						const auto type = Offer::Trim (value.substr (0, value.find (';')));
						if (text) safe = false;
						text = Offer::Equal (type.substr (0, 5), "text/") || Offer::Equal (type, "application/json")
							|| Offer::Equal (type, "application/javascript") || Offer::Equal (type, "application/xml");
						if (!text && server) safe = false;
					}
					else if (Offer::Equal (name, "Cache-Control"))
					{
						while (!value.empty ())
						{
							auto comma = value.find (',');
							auto token = Offer::Trim (value.substr (0, comma));
							if (Offer::Equal (token, "public")) shared = true;
							auto directive = Offer::Trim (token.substr (0, token.find ('=')));
							if (Offer::Equal (directive, "private") || Offer::Equal (directive, "no-store")
								|| Offer::Equal (directive, "no-transform")) safe = false;
							if (comma == value.npos) break;
							value.remove_prefix (comma + 1);
						}
					}
					else if (Offer::Equal (name, "Connection"))
					{
						if (connection || !Offer::Equal (value, "close")) safe = false;
						connection = omit = true;
					}
					else if (Offer::Equal (name, "Set-Cookie") || Offer::Equal (name, "Set-Cookie2")
						|| Offer::Equal (name, "Content-Range") || Offer::Equal (name, "WWW-Authenticate")
						|| Offer::Equal (name, "Upgrade") || Offer::Equal (name, "Trailer")) safe = false;
				}
				if (!omit) m_Output.append (line).append ("\r\n");
			}
			if (m_Chunked && m_Length) return Result::Reject;
			if (server)
			{
				if (encoded) return Result::Reject;
				if (!negotiated || coding || !safe || !text || !shared || !m_Length ||
					*m_Length < 1300 || *m_Length > MaxServer) return Result::Pass;
			}
			else
			{
				if (!encoded) return Result::Pass;
				if (!negotiated || !safe || (m_Length && *m_Length > MaxPlain)) return Result::Reject;
			}
			if (m_Output.size () + 96 > 8192) return server ? Result::Pass : Result::Reject;
			return Result::Pending;
		}

		Result Compress (std::string_view input, HTTPGzipStats & stats)
		{
			if (!m_Length || input.size () > *m_Length - m_Body.size ()) return Result::Reject;
			m_Body.append (input);
			if (m_Body.size () < *m_Length) return Result::Pending;
			std::string compressed (*m_Length + 256, '\0');
			z_stream z {};
			if (deflateInit2 (&z, Z_BEST_SPEED, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK)
				return Result::Reject;
			z.next_in = reinterpret_cast<Bytef *> (m_Body.data ());
			z.avail_in = static_cast<uInt> (m_Body.size ());
			z.next_out = reinterpret_cast<Bytef *> (compressed.data ());
			z.avail_out = static_cast<uInt> (compressed.size ());
			const int rc = deflate (&z, Z_FINISH);
			const size_t size = z.total_out;
			if (deflateEnd (&z) != Z_OK || rc != Z_STREAM_END) return Result::Reject;
			// I2P Java keeps the original uncompressed length.
			m_Output += "Connection: close\r\nContent-Length: " + std::to_string (*m_Length) + "\r\n";
			if (size < *m_Length)
			{
				m_Output.append ("Content-Encoding: x-i2p-gzip\r\n\r\n").append (compressed, 0, size);
				stats.encoded += size;
				stats.plain += *m_Length;
			}
			else m_Output.append ("\r\n").append (m_Body);
			return Result::Done;
		}

		// Java compresses the original chunk framing, too. Decode
		// only complete chunks with no extensions or trailers.
		bool Dechunk ()
		{
			auto data = std::string_view (m_Body);
			size_t written = 0;
			for (size_t count = 0; count <= 4096; ++count)
			{
				auto eol = data.find ("\r\n");
				if (!eol || eol == data.npos || eol > 8) return false;
				size_t length = 0;
				auto last = data.data () + eol;
				auto parsed = std::from_chars (data.data (), last, length, 16);
				data.remove_prefix (eol + 2);
				if (parsed.ec != std::errc {} || parsed.ptr != last || data.size () < 2 ||
					length > data.size () - 2 || data.substr (length, 2) != "\r\n") return false;
				if (!length)
				{
					if (data.size () != 2) return false;
					m_Body.resize (written);
					return true;
				}
				std::char_traits<char>::move (m_Body.data () + written, data.data (), length);
				written += length;
				data.remove_prefix (length + 2);
			}
			return false;
		}

		Result Expand (std::string_view input, HTTPGzipStats & stats)
		{
			if (input.size () > MaxPlain + 4096 - m_Received) return Result::Reject;
			m_Received += input.size ();
			if (!m_Inflating)
			{
				if (inflateInit2 (&m_Z, 15 + 16) != Z_OK) return Result::Reject;
				m_Inflating = true;
			}
			m_Z.next_in = reinterpret_cast<Bytef *> (const_cast<char *> (input.data ()));
			m_Z.avail_in = static_cast<uInt> (input.size ());
			std::array<char, 8192> output;
			while (m_Z.avail_in)
			{
				m_Z.next_out = reinterpret_cast<Bytef *> (output.data ());
				m_Z.avail_out = static_cast<uInt> (output.size ());
				const auto before = m_Z.avail_in;
				int rc = inflate (&m_Z, Z_NO_FLUSH);
				const auto size = output.size () - m_Z.avail_out;
				if (size > MaxPlain - m_Body.size () || m_Body.size () + size > 16384 + 256 * m_Received ||
					(m_Length && m_Body.size () + size > *m_Length)) return Result::Reject;
				m_Body.append (output.data (), size);
				if (rc == Z_STREAM_END)
				{
					if (m_Z.avail_in || (m_Length && *m_Length != m_Body.size ()) || (m_Chunked && !Dechunk ()))
						return Result::Reject;
					m_Output += "Connection: close\r\nContent-Length: " + std::to_string (m_Body.size ()) + "\r\n\r\n";
					m_Output.append (m_Body);
					stats.encoded += m_Received;
					stats.plain += m_Body.size ();
					return Result::Done;
				}
				if (rc != Z_OK || (before == m_Z.avail_in && !size)) return Result::Reject;
			}
			m_Z.next_in = nullptr;
			m_Z.next_out = nullptr;
			return Result::Pending;
		}

		inline static std::atomic<unsigned> s_Active { 0 };
		std::optional<size_t> m_Length;
		std::string m_Output, m_Body;
		Result m_State = Result::Pending;
		bool m_Charged = false, m_Inflating = false, m_Chunked = false;
		size_t m_Received = 0;
		z_stream m_Z {};
	};
}
#endif
