/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded incremental HTTP tunnel header transformation.
 *
 * Owns partial lines and transformed output independently of socket
 * buffers. Completed output stays stable until the parser is destroyed;
 * callers may borrow it for an asynchronous socket write without
 * retaining input views.
 */
#ifndef I2PTUNNEL_HTTP_H__
#define I2PTUNNEL_HTTP_H__

#include "HTTPGzip.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace i2p::client
{
inline constexpr size_t I2P_TUNNEL_HTTP_MAX_HEADER_SIZE = 8192;
inline constexpr size_t I2P_TUNNEL_MAX_NUM_HTTP_HEADERS = 100;
// Java I2PTunnelHTTPServer: 15 s first request, 130 s keepalive.
inline constexpr std::chrono::seconds I2P_TUNNEL_HTTP_FIRST_HEADER_TIMEOUT { 15 };
inline constexpr std::chrono::seconds I2P_TUNNEL_HTTP_KEEPALIVE_HEADER_TIMEOUT { 130 };
inline constexpr std::chrono::seconds I2P_TUNNEL_HTTP_RESPONSE_HEADER_TIMEOUT { 60 };
inline constexpr std::chrono::seconds I2P_TUNNEL_HTTP_IO_IDLE_TIMEOUT { 300 };
inline constexpr size_t I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES = 16384;
inline constexpr size_t I2P_TUNNEL_HTTP_MAX_REQUESTS = 100;

inline char LowerHTTPHeaderChar (char ch) noexcept
{
	return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch;
}

inline bool EqualsHTTPHeaderToken (std::string_view a, std::string_view b) noexcept
{
	if (a.size () != b.size ()) return false;
	for (size_t i = 0; i < a.size (); ++i)
		if (LowerHTTPHeaderChar (a[i]) != LowerHTTPHeaderChar (b[i])) return false;
	return true;
}

/// True when a `Connection` header value lists the RFC 7230 `upgrade`
/// option token.
///
/// Connection option tokens are case-insensitive, and the token may be
/// one of a comma-separated list, so `Upgrade`, `upgrade`, `uPgRaDe`
/// and `keep-alive, Upgrade` all request an upgrade. A byte-exact
/// search for "pgrade" only recognised two of those spellings and
/// rewrote a legitimate websocket handshake to `Connection: close`,
/// which breaks the upgrade while looking like a keep-alive decision.
///
/// This is a syntax check only: whether the upgrade is then honoured is
/// the caller's policy decision.
inline bool IsHTTPTokenCharacter (char ch) noexcept
{
	if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) return true;
	switch (ch)
	{
	case '!':
	case '#':
	case '$':
	case '%':
	case '&':
	case '\'':
	case '*':
	case '+':
	case '-':
	case '.':
	case '^':
	case '_':
	case '`':
	case '|':
	case '~': return true;
	default: return false;
	}
}

inline bool HasHTTPConnectionOptionToken (std::string_view value, std::string_view option) noexcept
{
	if (option.empty ()) return false;
	for (size_t i = 0; i + option.size () <= value.size (); ++i)
	{
		// Require an RFC 7230 token boundary so `xupgrade`, `upgrader`
		// and `upgrade2` are not mistaken for the option itself.
		if (i && IsHTTPTokenCharacter (value[i - 1])) continue;
		if (i + option.size () < value.size () && IsHTTPTokenCharacter (value[i + option.size ()])) continue;
		bool match = true;
		for (size_t j = 0; j < option.size () && match; ++j)
			match = LowerHTTPHeaderChar (value[i + j]) == LowerHTTPHeaderChar (option[j]);
		if (match) return true;
	}
	return false;
}

inline bool HasConnectionUpgradeToken (std::string_view value) noexcept
{
	return HasHTTPConnectionOptionToken (value, "upgrade");
}

/// True for a `Set-Cookie` response header whose Domain attribute targets
/// the shared I2P public suffix (`i2p`, `b32.i2p`, `i2p.alt` or
/// `b32.i2p.alt`, with or without a leading dot and optional quotes).
///
/// I2P Java strips these "supercookie" headers from responses so a
/// destination cannot set a cookie that is returned to every other I2P
/// site on the same proxy host. Attribute names and values are matched
/// ASCII case-insensitively and only exact public suffixes match, so an
/// ordinary `Domain=example.i2p` cookie is preserved.
inline bool IsI2PSupercookieResponseHeader (std::string_view line) noexcept
{
	while (!line.empty () && (line.back () == '\r' || line.back () == '\n')) line.remove_suffix (1);
	const auto colon = line.find (':');
	if (colon == std::string_view::npos || colon == 0) return false;
	const auto name = line.substr (0, colon);
	constexpr std::string_view COOKIE_NAME = "set-cookie";
	if (name.size () != COOKIE_NAME.size ()) return false;
	for (size_t i = 0; i < COOKIE_NAME.size (); ++i)
		if (LowerHTTPHeaderChar (name[i]) != COOKIE_NAME[i]) return false;
	auto trim = [] (std::string_view value) noexcept
	{
		while (!value.empty () && (value.front () == ' ' || value.front () == '\t')) value.remove_prefix (1);
		while (!value.empty () && (value.back () == ' ' || value.back () == '\t')) value.remove_suffix (1);
		return value;
	};
	auto equals = [] (std::string_view left, std::string_view right) noexcept
	{
		if (left.size () != right.size ()) return false;
		for (size_t i = 0; i < left.size (); ++i)
			if (LowerHTTPHeaderChar (left[i]) != LowerHTTPHeaderChar (right[i])) return false;
		return true;
	};
	std::string_view value = line.substr (colon + 1);
	while (!value.empty ())
	{
		const auto semicolon = value.find (';');
		auto attribute
			= trim (value.substr (0, semicolon == std::string_view::npos ? value.size () : semicolon));
		const auto equal = attribute.find ('=');
		if (equal != std::string_view::npos && equals (trim (attribute.substr (0, equal)), "domain"))
		{
			auto domain = trim (attribute.substr (equal + 1));
			if (domain.size () >= 2 && domain.front () == '"' && domain.back () == '"')
				domain = trim (domain.substr (1, domain.size () - 2));
			if (!domain.empty () && domain.front () == '.') domain.remove_prefix (1);
			while (!domain.empty () && domain.back () == '.') domain.remove_suffix (1);
			if (equals (domain, "i2p") || equals (domain, "b32.i2p") || equals (domain, "i2p.alt")
				|| equals (domain, "b32.i2p.alt"))
				return true;
		}
		if (semicolon == std::string_view::npos) break;
		value.remove_prefix (semicolon + 1);
	}
	return false;
}

inline bool IsHTTPResponseBodylessStatus (int status) noexcept
{
	return (status >= 100 && status < 200) || status == 204 || status == 304;
}

enum class I2PHTTPServerBodyMode
{
	NoBody,
	ContentLength,
	Chunked,
	CloseDelimited
};

inline bool InsertHTTPConnectionClose (std::string & header)
{
	if (header.size () < 4 || header.compare (header.size () - 4, 4, "\r\n\r\n") != 0) return false;
	header.insert (header.size () - 2, "Connection: close\r\n");
	return true;
}

/// Incremental strict chunked-transfer tracker. It consumes and validates
/// the framing bytes; callers forward the same bytes unchanged. Feed()
/// stops at the terminal chunk and reports the consumed extent, leaving
/// any trailing bytes for the caller to reject as ambiguous.
class I2PHTTPChunkedTracker
{
public:
	enum class Result
	{
		Incomplete,
		Complete,
		Rejected
	};
	static constexpr size_t MAX_CHUNK_LINE_SIZE = 1024;
	static constexpr size_t MAX_TRAILER_BYTES = I2P_TUNNEL_HTTP_MAX_HEADER_SIZE;
	static constexpr size_t MAX_TRAILER_LINES = I2P_TUNNEL_MAX_NUM_HTTP_HEADERS;
	static constexpr size_t MAX_CHUNKS = 65536;

	void Reset ()
	{
		m_State = State::Size;
		m_Line.clear ();
		m_Remaining = 0;
		m_Consumed = 0;
		m_TrailerBytes = 0;
		m_TrailerLines = 0;
		m_Chunks = 0;
		m_CrlfPos = 0;
	}

	Result Feed (std::string_view input)
	{
		if (m_State == State::Failed) return Result::Rejected;
		if (m_State == State::Complete) return input.empty () ? Result::Complete : Result::Rejected;
		size_t i = 0;
		while (i < input.size ())
		{
			if (m_State == State::Data && m_Remaining > 0)
			{
				const size_t take = std::min (input.size () - i, m_Remaining);
				m_Remaining -= take;
				i += take;
				m_Consumed += take;
				if (!m_Remaining) m_State = State::DataCrlf;
				continue;
			}
			const char ch = input[i++];
			++m_Consumed;
			switch (m_State)
			{
			case State::Size:
				if (ch == '\n')
				{
					if (!m_Line.ends_with ('\r')) return Fail ();
					if (!FinishChunkSize ()) return Fail ();
				}
				else if (!AppendChunkLine (ch, MAX_CHUNK_LINE_SIZE))
					return Fail ();
				break;
			case State::DataCrlf:
				if (m_CrlfPos == 0)
				{
					if (ch != '\r') return Fail ();
					m_CrlfPos = 1;
				}
				else
				{
					if (ch != '\n') return Fail ();
					m_CrlfPos = 0;
					m_State = State::Size;
					m_Line.clear ();
				}
				break;
			case State::Trailers:
				if (++m_TrailerBytes > MAX_TRAILER_BYTES) return Fail ();
				if (ch == '\n')
				{
					if (!m_Line.ends_with ('\r')) return Fail ();
					std::string_view line (m_Line.data (), m_Line.size () - 1);
					if (line.empty ())
					{
						m_State = State::Complete;
						return Result::Complete;
					}
					if (!ValidateTrailerLine (line)) return Fail ();
					if (++m_TrailerLines > MAX_TRAILER_LINES) return Fail ();
					m_Line.clear ();
				}
				else if (!AppendChunkLine (ch, I2P_TUNNEL_HTTP_MAX_HEADER_SIZE))
					return Fail ();
				break;
			case State::Complete:
			case State::Failed:
			case State::Data: return Fail ();
			}
		}
		return m_State == State::Complete ? Result::Complete : Result::Incomplete;
	}

	size_t Consumed () const noexcept { return m_Consumed; }
	bool Complete () const noexcept { return m_State == State::Complete; }

private:
	enum class State
	{
		Size,
		Data,
		DataCrlf,
		Trailers,
		Complete,
		Failed
	};

	Result Fail ()
	{
		m_State = State::Failed;
		return Result::Rejected;
	}

	bool AppendChunkLine (char ch, size_t maxLength)
	{
		if (ch == '\0' || ch == 0x7f || (static_cast<unsigned char> (ch) < 0x20 && ch != '\r')) return false;
		if (m_Line.size () >= maxLength) return false;
		m_Line.push_back (ch);
		return true;
	}

	bool FinishChunkSize ()
	{
		if (!m_Line.ends_with ('\r')) return false;
		std::string_view line (m_Line.data (), m_Line.size () - 1);
		const auto semi = line.find (';');
		const auto sizeText = line.substr (0, semi);
		if (sizeText.empty () || sizeText.size () > 16) return false;
		uint64_t size = 0;
		const auto parsed = std::from_chars (sizeText.data (), sizeText.data () + sizeText.size (), size, 16);
		if (parsed.ec != std::errc { } || parsed.ptr != sizeText.data () + sizeText.size ()) return false;
		if constexpr (sizeof (size_t) < sizeof (uint64_t))
			if (size > static_cast<uint64_t> (std::numeric_limits<size_t>::max ())) return false;
		if (semi != std::string_view::npos)
		{
			auto extension = line.substr (semi + 1);
			for (unsigned char ch : extension)
				if (ch < 0x20 || ch == 0x7f) return false;
		}
		if (++m_Chunks > MAX_CHUNKS) return false;
		m_Line.clear ();
		if (!size)
		{
			m_State = State::Trailers;
			return true;
		}
		m_Remaining = static_cast<size_t> (size);
		m_State = State::Data;
		return true;
	}

	static bool ValidateTrailerLine (std::string_view line)
	{
		for (unsigned char ch : line)
			if (ch == '\r' || ch == '\0' || ch == 0x7f || (ch < 0x20 && ch != '\t')) return false;
		const auto colon = line.find (':');
		if (!colon || colon == std::string_view::npos) return false;
		for (unsigned char ch : line.substr (0, colon))
			if (!IsHTTPTokenCharacter (static_cast<char> (ch))) return false;
		return true;
	}

	State m_State = State::Size;
	std::string m_Line;
	size_t m_Remaining = 0;
	size_t m_Consumed = 0;
	size_t m_TrailerBytes = 0;
	size_t m_TrailerLines = 0;
	size_t m_Chunks = 0;
	size_t m_CrlfPos = 0;
};

/// Bounded, incremental HTTP header transformer for one tunnel
/// direction.
///
/// The parser is fed arbitrary socket fragments and never holds more
/// than one partial line plus the transformed output, both capped at
/// I2P_TUNNEL_HTTP_MAX_HEADER_SIZE; bodies are appended verbatim after
/// the terminating empty line because their bytes are not header
/// syntax. HeaderOutput()/Trailing() separate the transformed header
/// from bytes coalesced after it.
///
/// Invariants that must survive a change here: - an obsolete obs-fold
/// continuation line (leading SP/HTAB) is rejected, because it can
/// smuggle a header-name lookalike past a prefix filter; - the
/// `Connection` option is normalised to `close`, except a websocket
/// `upgrade` option (compared case-insensitively through
/// HasConnectionUpgradeToken()) which is forwarded and remembered so no
/// second `Connection` line is synthesised; - a ClientResponse
/// transformation removes hop-by-hop and proxy-only headers but never
/// rewrites `Transfer-Encoding` or any other framing header, so the
/// body is still interpreted exactly as the peer sent it; - a response
/// `Set-Cookie` scoped to the shared `i2p`/`b32.i2p` public suffix is
/// removed so a destination cannot set a supercookie for other sites.
///
/// @post On Result::Complete the Output() view stays valid until this
///       object is destroyed, so an asynchronous write may borrow it.
/// @warning A rejected header is never partially forwarded: the caller
///          must close the connection instead of writing Output().
class I2PTunnelHTTPHeader
{
public:
	enum class Mode
	{
		ClientRequest,
		ServerRequest,
		ServerResponse,
		/*
		 * A response travelling from an I2P destination towards a local HTTP
		 * proxy client. Hop-by-hop and proxy-only headers are removed so a
		 * destination cannot inject them into the browser, while
		 * Transfer-Encoding and every other framing header are preserved
		 * verbatim: the body must still be parsed exactly as the destination
		 * produced it.
		 */
		ClientResponse,
		// Direct HTTP/1.1 GET responses with a private upstream.
		SequentialResponse
	};
	enum class Result
	{
		Incomplete,
		Complete,
		Rejected
	};

	explicit I2PTunnelHTTPHeader (Mode mode, std::string host = { }, std::string identity = { })
		: m_Mode (mode)
		, m_Host (std::move (host))
		, m_Identity (std::move (identity))
	{
	}

	Result Feed (std::string_view input)
	{
		if (m_Result != Result::Incomplete) return m_Result;
		if (m_Host.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE || m_Identity.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE
			|| m_Host.find_first_of ("\r\n") != std::string::npos)
			return Reject ();
		for (size_t i = 0; i < input.size (); ++i)
		{
			if (++m_Bytes > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE) return Reject ();
			const char ch = input[i];
			if (ch != '\n')
			{
				m_Line += ch;
				continue;
			}
			if (m_Line == "\r")
			{
				// The client historically counts the terminating empty line.
				if (m_Mode == Mode::ClientRequest && m_Lines >= I2P_TUNNEL_MAX_NUM_HTTP_HEADERS) return Reject ();
				if (m_Mode == Mode::SequentialResponse)
				{
					if (!m_Lines || !m_Length || input.size () - i - 1 > *m_Length) return Reject ();
					m_Connection = true;
					m_Output += "Connection: keep-alive\r\n";
				}
				if (m_Mode == Mode::ServerResponse)
				{
					if (!m_StatusCode) return Reject ();
					if (IsHTTPResponseBodylessStatus (m_StatusCode) && m_ResponseChunked) return Reject ();
					m_ResponseReusable = m_ResponseHttp11 && !m_ResponseConnectionClose && !m_ResponseConnectionUpgrade
						&& m_StatusCode >= 200;
					if (m_ResponseReusable && m_StatusCode != 204 && m_StatusCode != 304)
						m_ResponseReusable = m_Length.has_value () != m_ResponseChunked;
					if (m_ResponseConnectionUpgrade)
						m_Output
							+= m_UpgradeConnectionLine.empty () ? "Connection: upgrade\r\n" : m_UpgradeConnectionLine;
					else if (!m_ResponseReusable)
					{
						m_Output += "Connection: close\r\n";
						m_ResponseOutputClose = true;
					}
				}
				if (m_Mode != Mode::ServerResponse && !m_Connection) m_Output += "Connection: close\r\n";
				if (m_Mode == Mode::ClientRequest && !m_ProxyConnection) m_Output += "Proxy-Connection: close\r\n";
				if (m_Mode == Mode::ServerRequest)
				{
					if (!m_Host.empty () && !m_HostSeen)
					{
						if (m_Output.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE - 8
							|| m_Host.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE - 8 - m_Output.size ())
							return Reject ();
						m_Output += "Host: " + m_Host + "\r\n";
						m_HostSeen = true;
					}
					if (m_Output.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE
						|| m_Identity.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE - m_Output.size ())
						return Reject ();
					m_Output += m_Identity;
				}
				m_Output += "\r\n";
				const size_t limit = m_Mode == Mode::ServerResponse ? I2P_TUNNEL_HTTP_MAX_HEADER_SIZE + 32
																	: I2P_TUNNEL_HTTP_MAX_HEADER_SIZE;
				if (m_Output.size () > limit) return Reject ();
				if (i + 1 != input.size ()) m_CanGzip = false;
				m_HeaderSize = m_Output.size ();
				m_Output.append (input.substr (i + 1)); // body is binary, not header syntax
				m_Line.clear ();
				return m_Result = Result::Complete;
			}
			// Obsolete obs-fold continuation lines can smuggle a header-name
			// lookalike past the prefix filters. Reject leading SP/HTAB.
			if (!m_Line.empty () && (m_Line.front () == ' ' || m_Line.front () == '\t')) return Reject ();
			if (++m_Lines > I2P_TUNNEL_MAX_NUM_HTTP_HEADERS) return Reject ();
			if (!ValidateCurrentLine ()) return Reject ();
			if (m_Mode == Mode::ServerRequest && !CheckServerRequestLine ()) return Reject ();
			if (m_Mode == Mode::ServerResponse && !CheckServerResponseLine ()) return Reject ();
			if (m_Mode == Mode::SequentialResponse && !CheckResponseLine ()) return Reject ();
			if (m_Mode == Mode::ServerRequest)
			{
				auto line = std::string_view (m_Line);
				if (!line.ends_with ('\r'))
					m_CanGzip = false;
				else
					line.remove_suffix (1);
				if (m_Lines == 1)
					m_CanGzip = m_Line.ends_with ('\r') && line.starts_with ("GET /")
						&& line.find_first_of ("?#@") == line.npos
						&& (line.ends_with (" HTTP/1.1") || line.ends_with (" HTTP/1.0"));
				else
				{
					const auto colon = line.find (':');
					if (!colon || colon == line.npos || line.substr (0, colon).find_first_of (" \t") != line.npos)
						m_CanGzip = false;
					else
					{
						const auto name = line.substr (0, colon), value = line.substr (colon + 1);
						m_Offer.Field (name, value);
						HTTPGzipOffer field;
						field.Field (name, value);
						if (StartsWith (line, "X-Accept-Encoding:") || field.Seen ())
						{
							m_Line.clear ();
							continue;
						}
					}
				}
			}
			else if (m_Mode != Mode::ClientRequest && StartsWith (m_Line, "Content-Encoding:"))
			{
				auto value = std::string_view (m_Line).substr (17);
				while (!value.empty ())
				{
					auto comma = value.find (',');
					auto token = HTTPGzipOffer::Trim (value.substr (0, comma));
					if (token.ends_with ('\r')) token.remove_suffix (1);
					if (HTTPGzipOffer::Equal (HTTPGzipOffer::Trim (token), "x-i2p-gzip"))
					{
						if (m_Mode == Mode::SequentialResponse || m_Mode == Mode::ServerResponse) return Reject ();
						m_I2PCoding = true;
					}
					if (comma == value.npos) break;
					value.remove_prefix (comma + 1);
				}
			}
			TransformLine ();
			m_Line.clear ();
			if (m_Output.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE) return Reject ();
		}
		return m_Result;
	}

	const std::string & Output () const noexcept { return m_Output; }
	/// Only the transformed header block; stable after Complete.
	std::string_view HeaderOutput () const noexcept
	{
		return m_Result == Result::Complete ? std::string_view (m_Output.data (), m_HeaderSize) : std::string_view { };
	}
	/// Bytes coalesced after the transformed header, unmodified.
	std::string_view Trailing () const noexcept
	{
		if (m_Result != Result::Complete || m_Output.size () <= m_HeaderSize) return { };
		return std::string_view (m_Output.data () + m_HeaderSize, m_Output.size () - m_HeaderSize);
	}
	/// Present only for a complete fixed-length sequential response.
	std::optional<size_t> ContentLength () const noexcept
	{
		return m_Result == Result::Complete ? m_Length : std::nullopt;
	}
	Result State () const noexcept { return m_Result; }

	/// A request with any coalesced bytes cannot negotiate.
	bool GzipRequested () const { return m_CanGzip && m_Offer.Accepted (); }
	bool HasI2PCoding () const { return m_I2PCoding; }

	const std::string & RequestMethod () const noexcept { return m_RequestMethod; }
	bool RequestIsHTTP11 () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestHttp11;
	}
	bool RequestIsHTTP10 () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestHttp10;
	}
	bool RequestIsChunked () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestChunked;
	}
	std::optional<size_t> RequestContentLength () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest ? m_RequestLength : std::nullopt;
	}
	bool RequestHasConnectionClose () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestConnectionClose;
	}
	bool RequestHasConnectionKeepAlive () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestConnectionKeepAlive;
	}
	bool RequestHasConnectionUpgrade () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest && m_RequestUpgrade;
	}
	bool RequestHasBody () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerRequest
			&& (m_RequestChunked || (m_RequestLength && *m_RequestLength > 0));
	}
	bool RequestKeepAliveEligible () const noexcept
	{
		if (m_Result != Result::Complete || m_Mode != Mode::ServerRequest || !m_RequestHttp11 || m_RequestUpgrade
			|| m_RequestChunked || (m_RequestLength && *m_RequestLength > 0))
			return false;
		if (m_RequestMethod != "GET" && m_RequestMethod != "HEAD") return false;
		if (m_RequestConnectionPresent && (!m_RequestConnectionKeepAlive || m_RequestConnectionClose)) return false;
		return true;
	}

	int ResponseStatus () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse ? m_StatusCode : 0;
	}
	bool ResponseIsHTTP11 () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseHttp11;
	}
	bool ResponseIsHTTP10 () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseHttp10;
	}
	bool ResponseIsChunked () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseChunked;
	}
	std::optional<size_t> ResponseContentLength () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse ? m_Length : std::nullopt;
	}
	bool ResponseHasConnectionClose () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseConnectionClose;
	}
	bool ResponseOutputHasConnectionClose () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseOutputClose;
	}
	bool ResponseHasConnectionKeepAlive () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseConnectionKeepAlive;
	}
	bool ResponseHasConnectionUpgrade () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseConnectionUpgrade;
	}
	bool ResponseKeepAliveEligible () const noexcept
	{
		return m_Result == Result::Complete && m_Mode == Mode::ServerResponse && m_ResponseReusable;
	}
	I2PHTTPServerBodyMode ResponseBodyMode (bool isHead) const noexcept
	{
		if (m_Result != Result::Complete || m_Mode != Mode::ServerResponse) return I2PHTTPServerBodyMode::NoBody;
		if (isHead || IsHTTPResponseBodylessStatus (m_StatusCode)) return I2PHTTPServerBodyMode::NoBody;
		if (m_ResponseChunked) return I2PHTTPServerBodyMode::Chunked;
		if (m_Length) return I2PHTTPServerBodyMode::ContentLength;
		return I2PHTTPServerBodyMode::CloseDelimited;
	}

private:
	static char Lower (char ch) noexcept { return LowerHTTPHeaderChar (ch); }
	static bool StartsWith (std::string_view text, std::string_view prefix) noexcept
	{
		if (text.size () < prefix.size ()) return false;
		for (size_t i = 0; i < prefix.size (); ++i)
			if (Lower (text[i]) != Lower (prefix[i])) return false;
		return true;
	}
	static std::string_view TrimOWS (std::string_view value) noexcept
	{
		while (!value.empty () && (value.front () == ' ' || value.front () == '\t')) value.remove_prefix (1);
		while (!value.empty () && (value.back () == ' ' || value.back () == '\t')) value.remove_suffix (1);
		return value;
	}
	static bool ParseSize (std::string_view value, size_t & result) noexcept
	{
		value = TrimOWS (value);
		if (value.empty ()) return false;
		for (char ch : value)
			if (ch < '0' || ch > '9') return false;
		size_t parsed = 0;
		const auto end = value.data () + value.size ();
		const auto status = std::from_chars (value.data (), end, parsed);
		if (status.ec != std::errc { } || status.ptr != end) return false;
		result = parsed;
		return true;
	}
	static bool ParseConnectionTokens (std::string_view value, bool & close, bool & keepAlive, bool & upgrade)
	{
		value = TrimOWS (value);
		if (value.empty ()) return false;
		size_t pos = 0;
		while (pos <= value.size ())
		{
			const auto comma = value.find (',', pos);
			const auto token
				= TrimOWS (value.substr (pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos));
			if (token.empty ()) return false;
			for (char ch : token)
				if (!IsHTTPTokenCharacter (ch)) return false;
			if (EqualsHTTPHeaderToken (token, "close"))
				close = true;
			else if (EqualsHTTPHeaderToken (token, "keep-alive"))
				keepAlive = true;
			else if (EqualsHTTPHeaderToken (token, "upgrade"))
				upgrade = true;
			if (comma == std::string_view::npos) break;
			pos = comma + 1;
		}
		return true;
	}

	// Reject bare CR, NUL and other controls before a header line can be
	// forwarded, and require a real RFC 7230 header name so a policy
	// cannot be bypassed by `User-Agent : value`.
	bool ValidateCurrentLine () const
	{
		auto line = std::string_view (m_Line);
		if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
		for (const unsigned char ch : line)
			if (ch == '\r' || ch == '\0' || ch == 0x7f || (ch < 0x20 && ch != '\t')) return false;
		if (m_Lines == 1) return !line.empty ();
		const auto colon = line.find (':');
		if (!colon || colon == line.npos) return false;
		for (const unsigned char ch : line.substr (0, colon))
			if (!IsHTTPTokenCharacter (static_cast<char> (ch))) return false;
		return true;
	}

	bool CheckServerRequestLine ()
	{
		auto line = std::string_view (m_Line);
		if (line.ends_with ('\r')) line.remove_suffix (1);
		if (m_Lines == 1)
		{
			const auto first = line.find (' ');
			if (first == std::string_view::npos || !first) return false;
			const auto second = line.find (' ', first + 1);
			if (second == std::string_view::npos || second == first + 1 || second + 1 >= line.size ()) return false;
			if (line.find (' ', second + 1) != std::string_view::npos) return false;
			const auto method = line.substr (0, first);
			const auto version = line.substr (second + 1);
			for (char ch : method)
				if (!IsHTTPTokenCharacter (ch)) return false;
			if (version == "HTTP/1.1")
				m_RequestHttp11 = true;
			else if (version == "HTTP/1.0")
				m_RequestHttp10 = true;
			else
				return false;
			m_RequestMethod.assign (method);
			return true;
		}
		const auto colon = line.find (':');
		if (!colon || colon == std::string_view::npos) return false;
		const auto value = line.substr (colon + 1);
		if (StartsWith (line, "Content-Length:"))
		{
			if (m_RequestLength || m_RequestChunked) return false;
			size_t length = 0;
			if (!ParseSize (value, length)) return false;
			m_RequestLength = length;
		}
		else if (StartsWith (line, "Transfer-Encoding:"))
		{
			if (m_RequestChunked || m_RequestLength) return false;
			if (!EqualsHTTPHeaderToken (TrimOWS (value), "chunked")) return false;
			m_RequestChunked = true;
		}
		else if (StartsWith (line, "Connection:"))
		{
			bool close = false, keepAlive = false, upgrade = false;
			if (!ParseConnectionTokens (value, close, keepAlive, upgrade)) return false;
			m_RequestConnectionPresent = true;
			m_RequestConnectionClose = m_RequestConnectionClose || close;
			m_RequestConnectionKeepAlive = m_RequestConnectionKeepAlive || keepAlive;
			m_RequestUpgrade = m_RequestUpgrade || upgrade;
		}
		return true;
	}

	bool CheckServerResponseLine ()
	{
		auto line = std::string_view (m_Line);
		if (!line.ends_with ('\r')) return false;
		line.remove_suffix (1);
		if (m_Lines == 1)
		{
			if (line.starts_with ("HTTP/1.1 "))
				m_ResponseHttp11 = true;
			else if (line.starts_with ("HTTP/1.0 "))
				m_ResponseHttp10 = true;
			else
				return false;
			const auto rest = line.substr (9);
			if (rest.size () < 3) return false;
			for (size_t i = 0; i < 3; ++i)
				if (rest[i] < '0' || rest[i] > '9') return false;
			if (rest.size () > 3 && rest[3] != ' ') return false;
			const int code = (rest[0] - '0') * 100 + (rest[1] - '0') * 10 + (rest[2] - '0');
			if (code < 100 || code > 599) return false;
			m_StatusCode = code;
			return true;
		}
		const auto colon = line.find (':');
		if (!colon || colon == std::string_view::npos) return false;
		const auto value = line.substr (colon + 1);
		if (StartsWith (line, "Content-Length:"))
		{
			if (m_Length || m_ResponseChunked) return false;
			size_t length = 0;
			if (!ParseSize (value, length)) return false;
			m_Length = length;
		}
		else if (StartsWith (line, "Transfer-Encoding:"))
		{
			if (m_ResponseChunked || m_Length) return false;
			if (!EqualsHTTPHeaderToken (TrimOWS (value), "chunked")) return false;
			m_ResponseChunked = true;
		}
		else if (StartsWith (line, "Connection:"))
		{
			bool close = false, keepAlive = false, upgrade = false;
			if (!ParseConnectionTokens (value, close, keepAlive, upgrade)) return false;
			m_ResponseConnectionClose = m_ResponseConnectionClose || close;
			m_ResponseConnectionKeepAlive = m_ResponseConnectionKeepAlive || keepAlive;
			if (upgrade)
			{
				m_ResponseConnectionUpgrade = true;
				if (m_UpgradeConnectionLine.empty ()) m_UpgradeConnectionLine = m_Line + '\n';
			}
		}
		return true;
	}

	// Check framing before sanitization strips hop-by-hop fields.
	bool CheckResponseLine ()
	{
		auto line = std::string_view (m_Line);
		if (!line.ends_with ('\r')) return false;
		line.remove_suffix (1);
		for (unsigned char ch : line)
			if (ch < 32 || ch == 127) return false;
		if (m_Lines == 1) return line.starts_with ("HTTP/1.1 200 ");
		const auto colon = line.find (':');
		if (!colon || colon == line.npos
			|| line.substr (0, colon).find_first_not_of (
				   "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")
				!= line.npos)
			return false;
		if (StartsWith (line, "Transfer-Encoding:") || StartsWith (line, "Upgrade:") || StartsWith (line, "Trailer:"))
			return false;
		auto value = line.substr (colon + 1);
		while (value.starts_with (' ')) value.remove_prefix (1);
		while (value.ends_with (' ')) value.remove_suffix (1);
		if (StartsWith (line, "Connection:"))
		{
			if (m_Connection
				|| !((value.size () == 5 && StartsWith (value, "close"))
					|| (value.size () == 10 && StartsWith (value, "keep-alive"))))
				return false;
			m_Connection = true;
		}
		if (StartsWith (line, "Content-Length:"))
		{
			if (m_Length || value.empty ()) return false;
			size_t length = 0;
			const auto end = value.data () + value.size ();
			const auto result = std::from_chars (value.data (), end, length);
			if (result.ec != std::errc { } || result.ptr != end) return false;
			m_Length = length;
		}
		return true;
	}

	void TransformLine ()
	{
		// A destination must not set a supercookie scoped to every I2P site.
		if ((m_Mode == Mode::ServerResponse || m_Mode == Mode::ClientResponse
				|| m_Mode == Mode::SequentialResponse)
			&& IsI2PSupercookieResponseHeader (m_Line))
			return;
		if (m_Mode == Mode::ServerResponse)
		{
			if (StartsWith (m_Line, "Connection:")) return;
			// Preserve the existing response exclusion policy; header
			// names are case-insensitive.
			for (auto prefix :
				std::array<std::string_view, 5> { "Server:", "Date:", "X-Runtime:", "X-Powered-By:", "Proxy" })
				if (StartsWith (m_Line, prefix)) return;
		}
		else if (m_Mode == Mode::ClientResponse || m_Mode == Mode::SequentialResponse)
		{
			if (m_Mode == Mode::SequentialResponse && StartsWith (m_Line, "Connection:")) return;
			// Hop-by-hop and proxy-only headers must not reach the local
			// client. Transfer-Encoding stays untouched so the chunked or
			// identity framing of the body is unchanged.
			if (StartsWith (m_Line, "Proxy-") || StartsWith (m_Line, "Proxy:") || StartsWith (m_Line, "Keep-Alive:")
				|| StartsWith (m_Line, "TE:") || StartsWith (m_Line, "Trailer:") || StartsWith (m_Line, "Forwarded:")
				|| StartsWith (m_Line, "Via:") || StartsWith (m_Line, "X-Forwarded-")
				|| StartsWith (m_Line, "X-Real-IP:") || StartsWith (m_Line, "Client-IP:")
				|| StartsWith (m_Line, "X-Originating-IP:"))
				return;
			if (StartsWith (m_Line, "Connection:"))
			{
				m_Connection = true;
				// A websocket upgrade answer must reach the client unchanged;
				// every other connection directive collapses to "close".
				if (HasConnectionUpgradeToken (m_Line.substr (11)))
					m_Output += m_Line + '\n';
				else
					m_Output += "Connection: close\r\n";
				return;
			}
		}
		else
		{
			if (m_Mode == Mode::ServerRequest)
			{
				if (StartsWith (m_Line, "Keep-Alive:") || StartsWith (m_Line, "Proxy-Connection:")
					|| StartsWith (m_Line, "X-I2P"))
					return;
				if (StartsWith (m_Line, "Host:"))
				{
					m_HostSeen = true;
					if (!m_Host.empty ())
					{
						m_Output += "Host: " + m_Host + "\r\n";
						return;
					}
				}
			}
			if (StartsWith (m_Line, "Connection:"))
			{
				m_Connection = true;
				// Retain websocket Upgrade handling across fragmented input.
				if (HasConnectionUpgradeToken (m_Line.substr (11)))
					m_Output += m_Line + '\n';
				else
					m_Output += "Connection: close\r\n";
				return;
			}
			if (m_Mode == Mode::ClientRequest && StartsWith (m_Line, "Proxy-Connection:"))
			{
				m_ProxyConnection = true;
				m_Output += "Proxy-Connection: close\r\n";
				return;
			}
		}
		m_Output += m_Line + '\n';
	}

	Result Reject () noexcept { return m_Result = Result::Rejected; }
	Mode m_Mode;
	Result m_Result = Result::Incomplete;
	std::string m_Host, m_Identity, m_Line, m_Output;
	std::optional<size_t> m_Length;
	size_t m_Bytes = 0, m_Lines = 0, m_HeaderSize = 0;
	bool m_Connection = false, m_ProxyConnection = false, m_HostSeen = false;
	HTTPGzipOffer m_Offer;
	bool m_CanGzip = false, m_I2PCoding = false;

	std::string m_RequestMethod;
	std::optional<size_t> m_RequestLength;
	bool m_RequestHttp11 = false, m_RequestHttp10 = false;
	bool m_RequestChunked = false;
	bool m_RequestConnectionPresent = false, m_RequestConnectionClose = false;
	bool m_RequestConnectionKeepAlive = false, m_RequestUpgrade = false;

	int m_StatusCode = 0;
	bool m_ResponseHttp11 = false, m_ResponseHttp10 = false;
	bool m_ResponseChunked = false;
	bool m_ResponseConnectionClose = false, m_ResponseConnectionKeepAlive = false;
	bool m_ResponseConnectionUpgrade = false, m_ResponseReusable = false;
	bool m_ResponseOutputClose = false;
	std::string m_UpgradeConnectionLine;
};

/// Server-tunnel HTTP request policy result passed to the transaction
/// state machine.
enum class I2PHTTPServerPolicyDecision
{
	eAllow,
	eForbidden,
	eTooManyRequests
};

using I2PHTTPServerPolicyGate = std::function<I2PHTTPServerPolicyDecision (std::string_view)>;

enum class I2PHTTPServerActionType
{
	OpenBackend,
	WriteBackend,
	WriteClient,
	CloseBackend,
	CloseClient,
	RequestClientData
};

struct I2PHTTPServerAction
{
	I2PHTTPServerActionType type = I2PHTTPServerActionType::RequestClientData;
	std::string data;
};

/// Pure transaction state for one server-tunnel HTTP connection.
///
/// It parses one bounded request header at a time, applies the supplied
/// policy gate to the rewritten header, enforces framing and keepalive
/// eligibility, and emits ordered IO actions for the socket owner.
/// Pipelined bytes are retained in a bounded pending buffer and parsed
/// only after the preceding response has drained; they are never
/// forwarded raw to a backend. The owner executes the actions, arms the
/// timers, and calls the completion methods in order.
class I2PHTTPServerSession
{
public:
	I2PHTTPServerSession (std::string host, std::string identity, bool keepAlive, I2PHTTPServerPolicyGate policy = { },
		std::shared_ptr<HTTPGzipStats> gzipStats = nullptr);
	~I2PHTTPServerSession ();

	std::vector<I2PHTTPServerAction> Start ();
	std::vector<I2PHTTPServerAction> FeedClient (std::string_view input);
	std::vector<I2PHTTPServerAction> FeedBackend (std::string_view input);
	std::vector<I2PHTTPServerAction> OnBackendConnected ();
	std::vector<I2PHTTPServerAction> OnBackendEof ();
	std::vector<I2PHTTPServerAction> OnBackendFailure ();
	std::vector<I2PHTTPServerAction> OnClientEof ();
	std::vector<I2PHTTPServerAction> OnHeaderTimeout ();
	std::vector<I2PHTTPServerAction> OnIoTimeout ();
	std::vector<I2PHTTPServerAction> OnClientWritesDrained ();

	bool AwaitingRequestHeader () const noexcept { return m_Phase == Phase::RequestHeader; }
	bool AwaitingResponseHeader () const noexcept
	{
		return m_Phase == Phase::Active && !m_ResponseStarted && m_RequestHeaderSent;
	}
	bool WaitingClientFlush () const noexcept { return m_Phase == Phase::WaitingClientFlush; }
	bool IsUpgraded () const noexcept { return m_Phase == Phase::Upgraded; }
	bool IsClosed () const noexcept { return m_Phase == Phase::Closed; }
	bool CanReadBackend () const noexcept { return m_Phase == Phase::Active || m_Phase == Phase::Upgraded; }
	bool KeepAliveEnabled () const noexcept { return m_KeepAliveEnabled; }
	uint64_t RequestSerial () const noexcept { return m_RequestSerial; }
	uint64_t RequestsStarted () const noexcept { return m_RequestsStarted; }
	std::chrono::seconds HeaderTimeout () const noexcept
	{
		return m_RequestsStarted <= 1 ? I2P_TUNNEL_HTTP_FIRST_HEADER_TIMEOUT : I2P_TUNNEL_HTTP_KEEPALIVE_HEADER_TIMEOUT;
	}

private:
	enum class Phase
	{
		Idle,
		RequestHeader,
		BackendConnecting,
		Active,
		Upgraded,
		WaitingClientFlush,
		Closed
	};
	enum class RequestBodyKind
	{
		None,
		ContentLength,
		Chunked
	};

	std::vector<I2PHTTPServerAction> StartNextRequest ();
	bool HandleClientHeaderComplete (std::vector<I2PHTTPServerAction> & actions);
	bool AppendRequestBody (std::string_view input, std::vector<I2PHTTPServerAction> & actions);
	bool ProcessResponseHeader (std::vector<I2PHTTPServerAction> & actions, std::string_view trailing);
	bool AppendResponseOutput (std::string_view input, std::vector<I2PHTTPServerAction> & actions);
	bool ProcessResponseBody (std::string_view input, std::vector<I2PHTTPServerAction> & actions);
	void CompleteResponse (std::vector<I2PHTTPServerAction> & actions);
	void EmitErrorAndClose (int status, std::string_view reason, std::vector<I2PHTTPServerAction> & actions);
	void FailClose (std::vector<I2PHTTPServerAction> & actions);
	void ResetRequestState ();
	void ClearResponseState ();
	static void AddAction (
		std::vector<I2PHTTPServerAction> & actions, I2PHTTPServerActionType type, std::string data = { });
	static void AddErrorResponse (std::vector<I2PHTTPServerAction> & actions, int status, std::string_view reason);

	std::string m_Host, m_Identity;
	bool m_KeepAliveEnabled;
	I2PHTTPServerPolicyGate m_Policy;
	std::shared_ptr<HTTPGzipStats> m_GzipStats;

	Phase m_Phase = Phase::Idle;
	uint64_t m_RequestSerial = 0;
	uint64_t m_RequestsStarted = 0;
	bool m_KeepAliveNext = false;
	bool m_ResponseComplete = false;

	std::string m_Pending;
	std::string m_DeferredClient;
	std::string m_RequestHeaderOutput;
	std::optional<I2PTunnelHTTPHeader> m_RequestHeader;
	std::optional<I2PTunnelHTTPHeader> m_ResponseHeader;

	RequestBodyKind m_RequestBodyKind = RequestBodyKind::None;
	size_t m_RequestBodyRemaining = 0;
	bool m_RequestBodyComplete = true;
	std::optional<I2PHTTPChunkedTracker> m_RequestChunked;
	bool m_RequestHeaderSent = false;
	bool m_RequestKeepAlive = false;
	bool m_RequestHead = false;
	bool m_RequestUpgrade = false;
	bool m_UseGzip = false;

	bool m_ResponseStarted = false;
	I2PHTTPServerBodyMode m_ResponseBodyMode = I2PHTTPServerBodyMode::NoBody;
	size_t m_ResponseRemaining = 0;
	std::optional<I2PHTTPChunkedTracker> m_ResponseChunked;
	bool m_ResponseReusable = false;
	std::unique_ptr<HTTPGzipFilter> m_Gzip;
	bool m_CompressionActive = false;
	bool m_GzipDone = false;
};
}
#endif
