/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded direct I2P HTTP reads for torrent resources.
 */

#ifndef I2P_TORRENTS_HTTP_H
#define I2P_TORRENTS_HTTP_H

#ifndef NO_TORRENTS
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <boost/asio.hpp>
#include <boost/beast/http.hpp>
#include "I2PService.h"
#include "Torrents.h"

namespace i2p::torrents
{
	/// Accepted URLs contain a local I2P name and an origin-form
	/// path. No userinfo, proxy, query, fragment or redirect support.
	struct TorrentHttpResource
	{
		std::string host, path;
		uint16_t port = 80;

		static std::optional<TorrentHttpResource> Parse (std::string_view text)
		{
			if (text.size () > 2048 || !text.starts_with ("http://")) return { };
			text.remove_prefix (7);
			const auto slash = text.find ('/');
			if (slash == std::string_view::npos || text.substr (slash).starts_with ("//")) return { };
			const auto authority = text.substr (0, slash);
			const auto colon = authority.find (':');
			const auto name = authority.substr (0, colon);
			if (name.size () > 253 || name.starts_with ('.') || !IsI2PTrackerHost (name)) return { };
			const auto alphaNum = [] (char ch)
			{ return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'); };
			for (char ch : name)
				if (!alphaNum (ch) && ch != '-' && ch != '.') return { };
			TorrentHttpResource result { std::string (name), std::string (text.substr (slash)) };
			if (colon != std::string_view::npos)
			{
				const auto number = authority.substr (colon + 1);
				if (number.empty () || number.size () > 5) return { };
				const auto end = number.data () + number.size ();
				auto parsed = std::from_chars (number.data (), end, result.port);
				if (parsed.ec != std::errc { } || parsed.ptr != end || !result.port) return { };
			}
			const auto hex = [] (char ch)
			{ return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f'); };
			for (size_t i = 0; i < result.path.size (); ++i)
			{
				const auto ch = result.path[i];
				if (alphaNum (ch) || std::string_view ("/.-_~").find (ch) != std::string_view::npos) continue;
				if (ch != '%' || i + 2 >= result.path.size () || !hex (result.path[i + 1])
					|| !hex (result.path[i + 2])) return { };
				i += 2;
			}
			return result;
		}
	};

	/// BEP 19: file-relative inclusive ranges. Never derive a web
	/// request from the local absolute path or a partial file name.
	struct TorrentHttpRange
	{
		size_t offset, length, total;
		bool Valid () const
		{
			return length && length <= REQUEST_BLOCK_SIZE && offset < total && length <= total - offset;
		}
		std::string Interval () const
		{
			return std::to_string (offset) + "-" + std::to_string (offset + length - 1);
		}
	};

	struct TorrentWebPart
	{
		TorrentHttpResource source;
		TorrentHttpRange range;
		bool padding = false;
	};

	/// Split exactly one block across metainfo files. Bound request
	/// amplification from torrents with many tiny files.
	inline std::vector<TorrentWebPart> PlanTorrentWebBlock (
		const Torrent & torrent, TorrentHttpResource source, const RequestedBlockLease & lease)
	{
		if (torrent.IsPrivate () || lease.index >= torrent.GetNumPieces () || !lease.length
			|| lease.length > REQUEST_BLOCK_SIZE || lease.offset >= torrent.GetPieceLength ()
			|| lease.length > torrent.GetPieceLength () - lease.offset) return { };
		if (!torrent.IsSingleFile () && !source.path.ends_with ('/')) source.path += '/';
		if (source.path.ends_with ('/')) source.path += PercentEncodeQueryValue (torrent.GetName ());
		std::vector<TorrentWebPart> parts;
		const size_t pieceStart = lease.index * torrent.GetPieceLength ();
		if (pieceStart > torrent.GetLength () || lease.offset > torrent.GetLength () - pieceStart) return { };
		size_t offset = pieceStart + lease.offset, left = lease.length;
		for (const auto & file : torrent.GetFiles ())
		{
			const auto length = file->GetFileLength ();
			if (offset >= length)
			{
				offset -= length;
				continue;
			}
			if (parts.size () >= 16) return { };
			auto target = file->IsPadding () ? TorrentHttpResource { } : source;
			if (!file->IsPadding () && !torrent.IsSingleFile ())
				for (const auto & component : file->GetMetainfoPath ())
				{
					const auto bytes = component.u8string ();
					target.path += '/';
					target.path += PercentEncodeQueryValue (
						{ reinterpret_cast<const char *> (bytes.data ()), bytes.size () });
				}
			if (target.path.size () > 2048) return { };
			const auto count = std::min (left, length - offset);
			parts.push_back ({ std::move (target), { offset, count, length }, file->IsPadding () });
			left -= count;
			if (!left) return parts;
			offset = 0;
		}
		return { };
	}

	/// One service-owned, non-reusable transaction. The timer and
	/// stream callbacks borrow a weak operation identity. Cancel
	/// revokes delivery before closing an admitted stream. A late
	/// lookup completion may only close its own stream.
	class TorrentHttpReader final : public std::enable_shared_from_this<TorrentHttpReader>
	{
	public:
		using Completion = std::function<void (std::string)>;
		using Parser = boost::beast::http::response_parser<boost::beast::http::string_body>;
		explicit TorrentHttpReader (boost::asio::io_context & service) : m_Timer (service) { }

		/// Java WebPeer accepts both 206 and 200 for a ranged fetch.
		/// Permanent HTTP failures ban that source for the session.
		static bool PermanentHttpStatus (unsigned status)
		{
			switch (status)
			{
			case 301:
			case 308:
			case 401:
			case 403:
			case 404:
			case 410:
			case 414:
			case 416:
			case 451: return true;
			default: return false;
			}
		}

		/// Require exact HTTP framing. An EOF-delimited response has
		/// no declared length and is never imported. A ranged 200 is
		/// accepted only with the exact requested body length and no
		/// conflicting Content-Range.
		static bool Valid (const Parser & parser, std::optional<TorrentHttpRange> range = { })
		{
			namespace http = boost::beast::http;
			if (!parser.is_done ()) return false;
			const auto & response = parser.get ();
			// Local metadata fetches retain the 8 MiB metainfo ceiling,
			// independent of the BEP 9 peer metadata ceiling.
			if (response.body ().empty () || response.body ().size () > MAX_TORRENT_METADATA_SIZE
				|| response.count (http::field::content_length) != 1 || response.count (http::field::content_encoding)
				|| response.count (http::field::transfer_encoding)) return false;
			if (!range)
				return response.result () == http::status::ok && !response.count (http::field::content_range);
			if (!range->Valid () || response.body ().size () != range->length) return false;
			const auto expected = "bytes " + range->Interval () + "/" + std::to_string (range->total);
			const auto contentRanges = response.count (http::field::content_range);
			const auto hasExpectedRange = [&] ()
			{
				if (contentRanges != 1) return false;
				const auto text = response[http::field::content_range];
				return std::string_view (text.data (), text.size ()) == expected;
			};
			if (response.result () == http::status::partial_content)
				return contentRanges == 1 && hasExpectedRange ();
			if (response.result () != http::status::ok) return false;
			// A 200 response that ignored Range is valid only for the
			// exact byte count requested; if it still advertises a
			// Content-Range it must describe that same interval.
			return contentRanges == 0 || (contentRanges == 1 && hasExpectedRange ());
		}

		/// True when the last failed fetch carried a permanent HTTP
		/// status (Java WebPeer.fail). The caller may retire the source.
		bool IsPermanentFailure () const { return m_PermanentFailure; }

		using Clock = std::chrono::steady_clock;
		static constexpr auto Timeout = std::chrono::seconds (60);

		/// Start once on the tunnel service. Empty bytes mean failure.
		/// The caller owns a strong reference until delivery or cancel.
		/// A multipart block shares one absolute deadline.
		void Start (i2p::client::I2PService & service, const TorrentHttpResource & resource, Completion done,
			std::optional<TorrentHttpRange> range = { }, Clock::time_point deadline = Clock::time_point::max ())
		{
			m_Complete = std::move (done);
			// The range planner appends metainfo path components.
			// Revalidate the final request across that boundary.
			const auto checked = TorrentHttpResource::Parse ("http://" + resource.host + resource.path);
			if (!resource.port || !checked || checked->host != resource.host || checked->path != resource.path)
				return Finish ({ });
			m_Parser.header_limit (16384);
			if (range && !range->Valid ()) return Finish ({ });
			m_Range = range;
			m_Parser.body_limit (range ? range->length : MAX_TORRENT_METADATA_SIZE);
			m_Parser.eager (true);
			auto & request = m_Request;
			request = "GET " + resource.path + " HTTP/1.1\r\nHost: " + resource.host;
			if (resource.port != 80) request += ":" + std::to_string (resource.port);
			if (range) request += "\r\nRange: bytes=" + range->Interval ();
			request += "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
			const auto now = Clock::now ();
			if (deadline <= now) return Finish ({ });
			m_Timer.expires_at (std::min (deadline, now + Timeout));
			auto weak = weak_from_this ();
			m_Timer.async_wait ([weak] (const boost::system::error_code & ec)
				{
					if (auto self = weak.lock (); self && !ec) self->Finish ({ });
				});
			service.CreateStream ([weak] (std::shared_ptr<i2p::stream::Stream> stream)
				{
					auto self = weak.lock ();
					if (!self || !self->m_Complete)
					{
						if (stream) stream->AsyncClose ();
						return;
					}
					if (!stream || self->Expired ())
					{
						if (stream) stream->AsyncClose ();
						return self->Finish ({ });
					}
					self->m_Stream = std::move (stream);
					try
					{
						auto outbound = std::move (self->m_Request);
						self->m_Stream->Send (reinterpret_cast<const uint8_t *> (outbound.data ()), outbound.size ());
						self->Read ();
					}
					catch (...) { self->Finish ({ }); }
				}, resource.host, resource.port);
		}

		void Cancel ()
		{
			m_Complete = { };
			m_Timer.cancel ();
			if (auto stream = std::exchange (m_Stream, nullptr)) stream->AsyncClose ();
		}

	private:
		bool Expired () const { return std::chrono::steady_clock::now () >= m_Timer.expiry (); }

		void Finish (std::string body)
		{
			if (!body.empty ())
				m_PermanentFailure = false;
			else if (PermanentHttpStatus (m_StatusCode))
				m_PermanentFailure = true;
			auto done = std::move (m_Complete);
			Cancel ();
			if (done) done (std::move (body));
		}

		void Read ()
		{
			auto buffer = std::make_shared<std::array<uint8_t, 16384>> ();
			m_Stream->AsyncReceive (boost::asio::buffer (*buffer),
				[weak = weak_from_this (), buffer] (const boost::system::error_code & ec, size_t count)
				{
					auto self = weak.lock ();
					if (!self || !self->m_Complete) return;
					if (ec || !count || count > buffer->size () || self->Expired ()) return self->Finish ({ });
					try
					{
						self->Consume ({ reinterpret_cast<const char *> (buffer->data ()), count });
					}
					catch (...) { self->Finish ({ }); }
				}, 60);
		}

		void Consume (std::string_view bytes)
		{
			if (m_Pending.size () > 16384 || bytes.size () > 16384) return Finish ({ });
			m_Pending.append (bytes);
			boost::system::error_code ec;
			const auto used = m_Parser.put (boost::asio::buffer (m_Pending), ec);
			if (m_Parser.is_header_done () && !m_StatusCode)
				m_StatusCode = m_Parser.get ().result_int ();
			if (ec && ec != boost::beast::http::error::need_more) return Finish ({ });
			m_Pending.erase (0, used);
			if (m_Parser.is_header_done () && (!m_Parser.content_length () || m_Parser.chunked ()))
				return Finish ({ });
			if (!m_Parser.is_done ()) return Read ();
			if (!m_Pending.empty () || !Valid (m_Parser, m_Range) || Expired ()) return Finish ({ });
			Finish (std::move (m_Parser.get ().body ()));
		}

		boost::asio::steady_timer m_Timer;
		Completion m_Complete;
		std::shared_ptr<i2p::stream::Stream> m_Stream;
		Parser m_Parser;
		std::optional<TorrentHttpRange> m_Range;
		unsigned m_StatusCode = 0;
		bool m_PermanentFailure = false;
		std::string m_Pending, m_Request;
	};
}
#endif // NO_TORRENTS

#endif
