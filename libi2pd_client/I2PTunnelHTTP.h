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
#include <array>
#include <charconv>
#include <optional>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace i2p::client
{
inline constexpr size_t I2P_TUNNEL_HTTP_MAX_HEADER_SIZE = 8192;
inline constexpr size_t I2P_TUNNEL_MAX_NUM_HTTP_HEADERS = 100;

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

inline bool HasConnectionUpgradeToken (std::string_view value) noexcept
{
	// ASCII-only, locale-independent folding: the option is a short
	// literal token, never a user-visible string.
	constexpr std::string_view token = "upgrade";
	const auto fold
		= [] (char ch) noexcept -> char { return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch; };
	for (size_t i = 0; i + token.size () <= value.size (); ++i)
	{
		// Require an RFC 7230 token boundary so `xupgrade`, `upgrader`
		// and `upgrade2` are not mistaken for the option itself.
		if (i && IsHTTPTokenCharacter (value[i - 1])) continue;
		if (i + token.size () < value.size () && IsHTTPTokenCharacter (value[i + token.size ()])) continue;
		bool match = true;
		for (size_t j = 0; j < token.size () && match; ++j) match = fold (value[i + j]) == token[j];
		if (match) return true;
	}
	return false;
}

/// Bounded, incremental HTTP header transformer for one tunnel
/// direction.
///
/// The parser is fed arbitrary socket fragments and never holds more
/// than one partial line plus the transformed output, both capped at
/// I2P_TUNNEL_HTTP_MAX_HEADER_SIZE; bodies are appended verbatim after
/// the terminating empty line because their bytes are not header
/// syntax.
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
/// body is still interpreted exactly as the peer sent it.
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
				if (m_Output.size () > I2P_TUNNEL_HTTP_MAX_HEADER_SIZE) return Reject ();
				if (i + 1 != input.size ()) m_CanGzip = false;
				m_Output.append (input.substr (i + 1)); // body is binary, not header syntax
				m_Line.clear ();
				return m_Result = Result::Complete;
			}
			// Obsolete obs-fold continuation lines can smuggle a header-name
			// lookalike past the prefix filters. Reject leading SP/HTAB.
			if (!m_Line.empty () && (m_Line.front () == ' ' || m_Line.front () == '\t')) return Reject ();
			if (++m_Lines > I2P_TUNNEL_MAX_NUM_HTTP_HEADERS) return Reject ();
			if (!ValidateCurrentLine ()) return Reject ();
			if (m_Mode == Mode::SequentialResponse && !CheckResponseLine ()) return Reject ();
			if (m_Mode == Mode::ServerRequest)
			{
				auto line = std::string_view (m_Line);
				if (!line.ends_with ('\r')) m_CanGzip = false;
				else line.remove_suffix (1);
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
	/// Present only for a complete fixed-length sequential response.
	std::optional<size_t> ContentLength () const noexcept
	{
		return m_Result == Result::Complete ? m_Length : std::nullopt;
	}
	Result State () const noexcept { return m_Result; }

	/// A request with any coalesced bytes cannot negotiate.
	bool GzipRequested () const { return m_CanGzip && m_Offer.Accepted (); }
	bool HasI2PCoding () const { return m_I2PCoding; }

private:
	static char Lower (char ch) noexcept { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; }
	static bool StartsWith (std::string_view text, std::string_view prefix) noexcept
	{
		if (text.size () < prefix.size ()) return false;
		for (size_t i = 0; i < prefix.size (); ++i)
			if (Lower (text[i]) != Lower (prefix[i])) return false;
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
		if (!colon || colon == line.npos || line.substr (0, colon).find_first_not_of (
			"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != line.npos) return false;
		if (StartsWith (line, "Transfer-Encoding:") || StartsWith (line, "Upgrade:")
			|| StartsWith (line, "Trailer:")) return false;
		auto value = line.substr (colon + 1);
		while (value.starts_with (' ')) value.remove_prefix (1);
		while (value.ends_with (' ')) value.remove_suffix (1);
		if (StartsWith (line, "Connection:"))
		{
			if (m_Connection || !((value.size () == 5 && StartsWith (value, "close"))
				|| (value.size () == 10 && StartsWith (value, "keep-alive")))) return false;
			m_Connection = true;
		}
		if (StartsWith (line, "Content-Length:"))
		{
			if (m_Length || value.empty ()) return false;
			size_t length = 0;
			const auto end = value.data () + value.size ();
			const auto result = std::from_chars (value.data (), end, length);
			if (result.ec != std::errc {} || result.ptr != end) return false;
			m_Length = length;
		}
		return true;
	}

	void TransformLine ()
	{
		if (m_Mode == Mode::ServerResponse)
		{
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
			if (StartsWith (m_Line, "Proxy-") || StartsWith (m_Line, "Proxy:")
				|| StartsWith (m_Line, "Keep-Alive:") || StartsWith (m_Line, "TE:") || StartsWith (m_Line, "Trailer:")
				|| StartsWith (m_Line, "Forwarded:") || StartsWith (m_Line, "Via:")
				|| StartsWith (m_Line, "X-Forwarded-") || StartsWith (m_Line, "X-Real-IP:")
				|| StartsWith (m_Line, "Client-IP:") || StartsWith (m_Line, "X-Originating-IP:"))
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
	size_t m_Bytes = 0, m_Lines = 0;
	bool m_Connection = false, m_ProxyConnection = false, m_HostSeen = false;
	HTTPGzipOffer m_Offer;
	bool m_CanGzip = false, m_I2PCoding = false;
};
}
#endif
