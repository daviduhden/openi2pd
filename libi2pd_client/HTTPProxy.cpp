/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HTTPProxy.
 *
 * Implements an HTTP forward proxy that resolves .i2p hosts through the
 * address book, handles addresshelper jumps, sanitizes proxy-revealing
 * headers and rotates between configured outproxies. CONNECT, upstream
 * HTTP/SOCKS proxying and request parsing use a bounded header buffer,
 * and optional local Basic or Digest authentication answers 407 before
 * any address-book or outproxy side effect. Every generated page
 * escapes the client-supplied host and path, only HTTP(S) request
 * targets are admitted, `proxy.i2p` is answered by a fixed local reply
 * without a lookup, single-label clearnet names are refused before any
 * resolver, hop-by-hop headers never cross the proxy in either direction
 * and the upstream/response phases are bounded by cancellable timers.
 *
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <string>
#include <string_view>
#include <atomic>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <utility>
#include <boost/asio.hpp>
#include <boost/algorithm/string.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <mutex>

#include "I2PService.h"
#include "Destination.h"
#include "HTTPProxy.h"
#include "util.h"
#include "Identity.h"
#include "Streaming.h"
#include "Destination.h"
#include "ClientContext.h"
#include "I2PEndian.h"
#include "I2PTunnel.h"
#include "I2PTunnelHTTP.h"
#include "Config.h"
#include "PrivateInput.h"
#include "HTTP.h"
#include "I18N.h"
#include "Socks5.h"

namespace i2p
{
namespace proxy
{
	UserAgentPolicy::Mode UserAgentPolicy::Parse (std::string_view profile, bool internal, bool legacy)
	{
		if (profile == "default") return legacy ? Mode::Original : internal ? Mode::Anonymous : Mode::Browser;
		if (profile == "anonymous") return Mode::Anonymous;
		if (profile == "browser") return Mode::Browser;
		if (profile == "omit") return Mode::Omit;
		throw std::invalid_argument ("Unknown HTTP User-Agent profile");
	}

	UserAgentPolicy::UserAgentPolicy (std::string_view internal, std::string_view external, bool legacy)
		: m_Internal (Parse (internal, true, legacy))
		, m_External (Parse (external, false, legacy))
	{
	}

	std::string_view UserAgentPolicy::Profile (bool internal) const noexcept
	{
		switch (internal ? m_Internal : m_External)
		{
		case Mode::Original: return "original";
		case Mode::Anonymous: return "anonymous";
		case Mode::Browser: return "browser";
		case Mode::Omit: return "omit";
		}
		return { };
	}

	bool UserAgentPolicy::Select (bool internal, std::string_view profile)
	{
		// Never reactivate legacy pass-through from a control edit.
		if (profile != "anonymous" && profile != "browser" && profile != "omit") return false;
		(internal ? m_Internal : m_External) = Parse (profile, internal, false);
		return true;
	}

	bool UserAgentPolicy::Apply (i2p::http::HTTPReq & request, bool internal) const
	{
		const auto count = request.GetNumHeaders ("User-Agent");
		if (!count) return true;
		if (count != 1) return false;
		for (unsigned char c : request.GetHeader ("User-Agent"))
			if (c < 32 || c == 127) return false;
		switch (request.method == "CONNECT" ? Mode::Omit : internal ? m_Internal : m_External)
		{
		case Mode::Original: break;
		case Mode::Anonymous: request.UpdateHeader ("User-Agent", "MYOB/6.66 (AN/ON)"); break;
		case Mode::Browser:
			request.UpdateHeader ("User-Agent", "Mozilla/5.0 (Windows NT 10.0; rv:109.0) Gecko/20100101 Firefox/115.0");
			break;
		case Mode::Omit:
			request.headers.remove_if ([] (const auto & field) { return boost::iequals (field.first, "User-Agent"); });
			break;
		}
		return true;
	}

	static UserAgentPolicy ConfiguredUserAgents (bool legacy)
	{
		// Embedded tunnels can start without the global option
		// registry. GetOption clears its output on a miss. An
		// explicitly empty or unknown profile remains invalid.
		std::string internal, external;
		if (!i2p::config::GetOption ("httpproxy.useragent.i2p", internal)) internal = "default";
		if (!i2p::config::GetOption ("httpproxy.useragent.exit", external)) external = "default";
		return UserAgentPolicy (internal, external, legacy);
	}

	// Status constants live in HTTPProxy.h so regressions can pin the
	// proxy-generated error mapping without duplicating numeric literals.

	static constexpr std::array jumporder = { "reg.i2p", "stats.i2p", "identiguy.i2p", "notbob.i2p" };

	static const std::map<std::string, std::string> jumpservices = {
		{ "reg.i2p", "http://shx5vqsw7usdaunyzr2qmes2fq37oumybpudrd4jjj4e4vk4uusa.b32.i2p/jump/" },
		{ "identiguy.i2p",
			"http://3mzmrus2oron5fxptw7hw2puho3bnqmw2hqy7nw64dsrrjwdilva.b32.i2p/cgi-bin/query?hostname=" },
		{ "stats.i2p", "http://kqypgjpjwrphnzebod5ev3ts2vtii6e5tntrg4rnfijqc7rypldq.b32.i2p/cgi-bin/jump.cgi?a=" },
		{ "notbob.i2p", "http://nytzrhrjjfsutowojvxi7hphesskpqqr65wpistz6wa7cpajhp7a.b32.i2p/cgi-bin/jump.cgi?q=" }
	};

	static constexpr std::string_view pageHead
		= "<head>\r\n"
		  "  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\r\n"
		  "  <title>openi2pd HTTP proxy</title>\r\n"
		  "  <style type=\"text/css\">\r\n"
		  "    body { font: 100%/1.5em sans-serif; margin: 0; padding: 1.5em; background: #F7FAFC; color: #162737; "
		  "}\r\n"
		  "    h1 { font-size: 1.7em; color: #007C7A; }\r\n"
		  "    .warning { color: #B3261E; font-weight: bold; }\r\n"
		  "    @media screen and (max-width: 980px) { h1 { font-size: 1.7em; text-align: center; color: #007C7A; }}\r\n"
		  "    @media (prefers-color-scheme: dark) { body { background: #0B141C; color: #E4EDF4; } h1 { color: "
		  "#59D8D4; } .warning { color: #FFB4AB; } }\r\n"
		  "  </style>\r\n"
		  "</head>\r\n";

	namespace
	{
		/*
		 * Non-globally-reachable IPv4 destinations: this host (0/8),
		 * private (10/8, 172.16/12, 192.168/16), loopback (127/8),
		 * carrier-grade NAT (100.64/10), link-local (169.254/16), IETF
		 * protocol assignments (192.0.0/24), benchmarking (198.18/15),
		 * multicast (224/4) and the reserved 240/4 block.
		 */
		bool IsBlockedIpv4Bytes (const std::uint8_t * b) noexcept
		{
			return b[0] == 0 || b[0] == 10 || b[0] == 127 || (b[0] == 169 && b[1] == 254)
				|| (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168)
				|| (b[0] == 100 && b[1] >= 64 && b[1] <= 127) || (b[0] == 192 && b[1] == 0 && b[2] == 0)
				|| (b[0] == 198 && (b[1] & 0xfe) == 18) || b[0] >= 224;
		}
	} // namespace

	namespace
	{
		// Noncanonical numeric literals (decimal shorthand, octal, hex,
		// mixed forms) are interpreted differently by resolver/outproxy
		// implementations. Require the canonical four-part decimal IPv4
		// spelling for any otherwise numeric host and reject invalid or
		// alternate spellings before resolution.
		bool ParseCanonicalIpv4 (std::string_view host, std::array<std::uint8_t, 4> & bytes) noexcept
		{
			if (host.empty () || host.size () > 15) return false;
			std::size_t start = 0;
			for (std::size_t i = 0; i < 4; ++i)
			{
				const auto dot = i == 3 ? std::string_view::npos : host.find ('.', start);
				if ((i == 3 && dot != std::string_view::npos) || (i != 3 && dot == std::string_view::npos)) return false;
				const auto token
					= host.substr (start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
				if (token.empty () || token.size () > 3) return false;
				if (token.size () > 1 && token.front () == '0') return false;
				unsigned int value = 0;
				for (const char ch : token)
				{
					if (ch < '0' || ch > '9') return false;
					value = value * 10 + static_cast<unsigned int> (ch - '0');
				}
				if (value > 255) return false;
				bytes[i] = static_cast<std::uint8_t> (value);
				if (i != 3) start = dot + 1;
			}
			return true;
		}

		bool IsNumericLikeHostname (std::string_view host) noexcept
		{
			if (host.empty ()) return false;
			std::size_t start = 0;
			for (;;)
			{
				const auto dot = host.find ('.', start);
				const auto label
					= host.substr (start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
				if (label.empty ()) return false;
				bool digits = true;
				for (const char ch : label)
					if (ch < '0' || ch > '9')
					{
						digits = false;
						break;
					}
				if (!digits)
				{
					if (label.size () < 2 || label[0] != '0' || (label[1] != 'x' && label[1] != 'X'))
						return false;
					for (std::size_t i = 2; i < label.size (); ++i)
					{
						const char ch = label[i];
						if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')))
							return false;
					}
				}
				if (dot == std::string_view::npos) return true;
				start = dot + 1;
				if (start >= host.size ()) return false;
			}
		}

		bool ParseIpv6Group (std::string_view token, std::uint16_t & value) noexcept
		{
			if (token.empty () || token.size () > 4) return false;
			unsigned int result = 0;
			for (const char ch : token)
			{
				unsigned int digit = 0;
				if (ch >= '0' && ch <= '9')
					digit = static_cast<unsigned int> (ch - '0');
				else if (ch >= 'a' && ch <= 'f')
					digit = static_cast<unsigned int> (ch - 'a' + 10);
				else if (ch >= 'A' && ch <= 'F')
					digit = static_cast<unsigned int> (ch - 'A' + 10);
				else
					return false;
				result = (result << 4) | digit;
			}
			value = static_cast<std::uint16_t> (result);
			return true;
		}

		bool ParseIpv6Side (std::string_view side, bool allowEmbeddedIpv4,
			std::array<std::uint16_t, 8> & words, std::size_t & count) noexcept
		{
			count = 0;
			if (side.empty ()) return true;
			std::size_t start = 0;
			for (;;)
			{
				const auto colon = side.find (':', start);
				const auto token
					= side.substr (start, colon == std::string_view::npos ? std::string_view::npos : colon - start);
				if (token.empty ()) return false;
				if (token.find ('.') != std::string_view::npos)
				{
					// An embedded IPv4 suffix must be the final canonical
					// four-part decimal token. Noncanonical octal, hex or
					// shorthand spellings are refused instead of being fed
					// to a platform parser with different rules.
					if (!allowEmbeddedIpv4 || colon != std::string_view::npos) return false;
					std::array<std::uint8_t, 4> v4 { };
					if (!ParseCanonicalIpv4 (token, v4)) return false;
					if (count > 6) return false;
					words[count++] = static_cast<std::uint16_t> ((static_cast<unsigned int> (v4[0]) << 8) | v4[1]);
					words[count++] = static_cast<std::uint16_t> ((static_cast<unsigned int> (v4[2]) << 8) | v4[3]);
				}
				else
				{
					std::uint16_t word = 0;
					if (!ParseIpv6Group (token, word)) return false;
					if (count >= 8) return false;
					words[count++] = word;
				}
				if (colon == std::string_view::npos) break;
				start = colon + 1;
			}
			return true;
		}

		// Strict textual IPv6 parser. Zone identifiers and malformed or
		// ambiguous embedded IPv4 spellings are rejected so the caller can
		// classify the same 16 bytes every platform/outproxy would use.
		bool ParseCanonicalIpv6 (std::string_view host, std::array<std::uint8_t, 16> & bytes) noexcept
		{
			if (host.empty () || host.size () > 45) return false;
			for (const char ch : host)
			{
				const bool allowed = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')
					|| (ch >= 'A' && ch <= 'F') || ch == ':' || ch == '.';
				if (!allowed) return false;
			}
			if (host.find (':') == std::string_view::npos) return false;

			std::array<std::uint16_t, 8> leftWords { }, rightWords { }, words { };
			std::size_t leftCount = 0, rightCount = 0;
			const auto compressedAt = host.find ("::");
			if (compressedAt != std::string_view::npos)
			{
				if (host.find ("::", compressedAt + 1) != std::string_view::npos) return false;
				const auto left = host.substr (0, compressedAt);
				const auto right = host.substr (compressedAt + 2);
				if (!ParseIpv6Side (left, false, leftWords, leftCount)) return false;
				if (!ParseIpv6Side (right, !right.empty (), rightWords, rightCount)) return false;
				if (leftCount + rightCount >= 8) return false;
				for (std::size_t i = 0; i < leftCount; ++i) words[i] = leftWords[i];
				for (std::size_t i = 0; i < rightCount; ++i) words[8 - rightCount + i] = rightWords[i];
			}
			else
			{
				if (!ParseIpv6Side (host, true, words, leftCount)) return false;
				if (leftCount != 8) return false;
			}
			for (std::size_t i = 0; i < words.size (); ++i)
			{
				bytes[i * 2] = static_cast<std::uint8_t> (words[i] >> 8);
				bytes[i * 2 + 1] = static_cast<std::uint8_t> (words[i] & 0xff);
			}
			return true;
		}

		bool IsBlockedIpv6Bytes (const std::array<std::uint8_t, 16> & b) noexcept
		{
			const auto * p = b.data ();
			bool allZero = true;
			for (const auto byte : b)
				if (byte != 0)
				{
					allZero = false;
					break;
				}
			if (allZero) return true;
			bool loopback = p[15] == 1;
			for (std::size_t i = 0; i < 15 && loopback; ++i)
				if (p[i] != 0) loopback = false;
			if (loopback) return true;
			if (p[0] == 0xff) return true; // multicast ff00::/8
			if (p[0] == 0xfe && (p[1] & 0xc0) == 0x80) return true; // link-local fe80::/10
			if ((p[0] & 0xfe) == 0xfc) return true; // unique-local fc00::/7

			// NAT64 well-known prefix 64:ff9b::/96 embeds an IPv4 address in
			// the last four bytes; the local-use 64:ff9b:1::/48 has an
			// operator-defined embedding, so refuse it entirely.
			if (p[0] == 0x00 && p[1] == 0x64 && p[2] == 0xff && p[3] == 0x9b)
			{
				if (p[4] == 0x00 && p[5] == 0x01) return true;
				bool wellKnown = true;
				for (std::size_t i = 4; i < 12; ++i)
					if (p[i] != 0)
					{
						wellKnown = false;
						break;
					}
				if (wellKnown) return IsBlockedIpv4Bytes (p + 12);
			}

			bool zeroTen = true;
			for (std::size_t i = 0; i < 10; ++i)
				if (p[i] != 0)
				{
					zeroTen = false;
					break;
				}
			// ::ffff:a.b.c.d (v4-mapped) and ::a.b.c.d (v4-compatible).
			if (zeroTen && ((p[10] == 0xff && p[11] == 0xff) || (p[10] == 0 && p[11] == 0)))
				return IsBlockedIpv4Bytes (p + 12);

			// ::ffff:0:a.b.c.d (IPv4-translated).
			bool zeroEight = true;
			for (std::size_t i = 0; i < 8; ++i)
				if (p[i] != 0)
				{
					zeroEight = false;
					break;
				}
			if (zeroEight && p[8] == 0xff && p[9] == 0xff && p[10] == 0 && p[11] == 0)
				return IsBlockedIpv4Bytes (p + 12);

			// 6to4 2002::/16 embeds the next IPv4 address in bytes 2..5.
			if (p[0] == 0x20 && p[1] == 0x02) return IsBlockedIpv4Bytes (p + 2);
			return false;
		}
	} // namespace

	bool IsBlockedClearnetTarget (std::string_view host)
	{
		std::string value (host);
		// Strip a syntactically valid numeric port or bracketed authority
		// so a loopback/private or noncanonical numeric host cannot hide
		// behind a port suffix. Malformed bracket or port syntax is refused
		// rather than falling through as an unresolvable host name.
		bool bracketed = false;
		if (!value.empty () && value.front () == '[')
		{
			const auto close = value.find (']');
			if (close == std::string::npos) return true;
			const std::string_view suffix (value.data () + close + 1, value.size () - close - 1);
			if (!suffix.empty ())
			{
				if (suffix.front () != ':' || suffix.size () < 2 || suffix.size () > 6) return true;
				const auto port = suffix.substr (1);
				if (port.find_first_not_of ("0123456789") != std::string_view::npos) return true;
				unsigned int number = 0;
				for (const char ch : port)
					number = number * 10 + static_cast<unsigned int> (ch - '0');
				if (number == 0 || number > 65535) return true;
			}
			value = value.substr (1, close - 1);
			bracketed = true;
			// Brackets in a URL authority only wrap an IPv6 literal. Do not
			// let a bracketed DNS name bypass the canonical IPv6 check.
			std::array<std::uint8_t, 16> bytes { };
			if (!ParseCanonicalIpv6 (value, bytes)) return true;
			return IsBlockedIpv6Bytes (bytes);
		}
		else
		{
			const auto colon = value.find (':');
			if (colon != std::string::npos && value.find (':', colon + 1) == std::string::npos)
			{
				const auto port = std::string_view (value).substr (colon + 1);
				if (port.empty () || port.size () > 5 || port.find_first_not_of ("0123456789") != std::string_view::npos)
					return true;
				unsigned int number = 0;
				for (const char ch : port)
					number = number * 10 + static_cast<unsigned int> (ch - '0');
				if (number == 0 || number > 65535) return true;
				value.resize (colon);
			}
		}
		while (!value.empty () && value.back () == '.') value.pop_back ();
		if (value.empty ()) return false;
		if (boost::iequals (value, "localhost") || i2p::client::HasSuffixIgnoreCase (value, ".localhost")) return true;
		if (value.find ('%') != std::string::npos) return true;
		if (value.find (':') != std::string::npos)
		{
			std::array<std::uint8_t, 16> bytes { };
			if (!ParseCanonicalIpv6 (value, bytes)) return true;
			return IsBlockedIpv6Bytes (bytes);
		}
		// Resolvers treat numeric shorthand (`127.1`, `2130706433`),
		// octal (`0177.0.0.1`) and hexadecimal (`0x7f.0.0.1`) spellings
		// as IPv4; only canonical dotted decimal may proceed as a literal.
		if (IsNumericLikeHostname (value))
		{
			std::array<std::uint8_t, 4> shorthand { };
			if (!ParseCanonicalIpv4 (value, shorthand)) return true;
			return IsBlockedIpv4Bytes (shorthand.data ());
		}
		boost::system::error_code ec;
		auto address = boost::asio::ip::make_address (value, ec);
		if (ec) return false;
		if (address.is_v4 ())
		{
			const auto v4 = address.to_v4 ().to_bytes ();
			return IsBlockedIpv4Bytes (v4.data ());
		}
		return false;
	}

	bool IsRoutableClearnetHost (std::string_view host) noexcept
	{
		// Normalize every trailing dot so `intranet.` cannot become a dotted
		// name and `..` collapses to empty.
		while (!host.empty () && host.back () == '.') host.remove_suffix (1);
		if (host.empty ()) return false;
		// Java I2PTunnelHTTPClient only forwards a clearnet host that contains
		// a dot or is a bracketed IPv6 literal; ClassifyRequestTarget already
		// removed IPv6 brackets, leaving a colon in that case.
		return host.find ('.') != std::string_view::npos || host.find (':') != std::string_view::npos;
	}

	int HTTPProxyHostNotFoundStatus (std::string_view host) noexcept
	{
		auto hasSuffix = [] (std::string_view value, std::string_view suffix) noexcept
		{
			if (value.size () < suffix.size ()) return false;
			value.remove_prefix (value.size () - suffix.size ());
			for (std::size_t i = 0; i < suffix.size (); ++i)
			{
				const char ch = value[i];
				const char expected = suffix[i];
				if (ch >= 'A' && ch <= 'Z' && ch - 'A' == expected - 'a') continue;
				if (ch != expected) return false;
			}
			return true;
		};
		std::string_view view = host;
		while (!view.empty () && view.back () == '.') view.remove_suffix (1);
		const std::size_t totalLength = view.size ();
		std::string_view suffix;
		if (hasSuffix (view, ".b32.i2p.alt"))
			suffix = ".b32.i2p.alt";
		else if (hasSuffix (view, ".b32.i2p"))
			suffix = ".b32.i2p";
		else
			return HTTP_PROXY_STATUS_BAD_GATEWAY;
		const std::size_t labelLength = totalLength - suffix.size ();
		// Match Java NamingService.isB32Host() thresholds: a short .b32 host
		// is not a b32 host at all and takes the ordinary 502 path, while
		// 61..63 total characters for .b32.i2p are corrupt b32 addresses.
		if (suffix == ".b32.i2p.alt" && totalLength < 64) return HTTP_PROXY_STATUS_BAD_GATEWAY;
		if (suffix == ".b32.i2p" && totalLength < 60) return HTTP_PROXY_STATUS_BAD_GATEWAY;
		if (suffix == ".b32.i2p" && totalLength >= 61 && totalLength <= 63)
			return HTTP_PROXY_STATUS_BAD_REQUEST;
		if (labelLength != 52) return HTTP_PROXY_STATUS_BAD_REQUEST;
		// A 52-character label at the exact b32 threshold reaches the Java
		// naming lookup even when its Base32 alphabet is malformed; a lookup
		// miss there answers nols (504), not a corrupt-address page.
		return HTTP_PROXY_STATUS_GATEWAY_TIMEOUT;
	}

	/*
	 * Local proxy authentication.
	 *
	 * See HTTPProxy.h for the contract. The helpers below never log, echo
	 * or retain the supplied credential: the decoded buffer is cleansed
	 * before it is released and only the configured username/password live
	 * in memory.
	 */
	namespace
	{
		/*
		 * RFC 4648 standard alphabet. `i2p::data::Base64ToByteStream` uses
		 * the I2P URL-safe alphabet ('-'/'~'), so a browser's '+'/'/' payload
		 * would be rejected there; Basic credentials need the standard table.
		 */
		constexpr std::array<std::int8_t, 256> BuildStandardBase64Table () noexcept
		{
			std::array<std::int8_t, 256> table { };
			table.fill (-1);
			for (int i = 0; i < 26; ++i)
			{
				table[static_cast<std::size_t> ('A' + i)] = static_cast<std::int8_t> (i);
				table[static_cast<std::size_t> ('a' + i)] = static_cast<std::int8_t> (26 + i);
			}
			for (int i = 0; i < 10; ++i) table[static_cast<std::size_t> ('0' + i)] = static_cast<std::int8_t> (52 + i);
			table[static_cast<std::size_t> ('+')] = 62;
			table[static_cast<std::size_t> ('/')] = 63;
			table[static_cast<std::size_t> ('=')] = -2; // padding marker, never a symbol
			return table;
		}

		constexpr std::array<std::int8_t, 256> STANDARD_BASE64 = BuildStandardBase64Table ();

		void CleanseString (std::string & value) noexcept
		{
			if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
			value.clear ();
		}

		/*
		 * Strict standard-alphabet base64 decoder: four-character framing,
		 * terminal-only padding, no whitespace, no non-canonical trailing
		 * bits and a hard output bound of PROXY_AUTH_MAX_FIELD_SIZE * 2 + 1
		 * bytes.
		 */
		bool DecodeStandardBase64 (std::string_view encoded, std::string & output)
		{
			output.clear ();
			if (encoded.empty () || encoded.size () % 4 != 0) return false;
			if (encoded.size () > PROXY_AUTH_MAX_ENCODED_SIZE) return false;

			std::size_t padding = 0;
			if (encoded.ends_with ("=="))
				padding = 2;
			else if (encoded.ends_with ('='))
				padding = 1;

			const std::size_t symbols = encoded.size () - padding;
			if (symbols == 0) return false;
			for (std::size_t i = 0; i < symbols; ++i)
				if (STANDARD_BASE64[static_cast<std::uint8_t> (encoded[i])] < 0) return false;
			for (std::size_t i = symbols; i < encoded.size (); ++i)
				if (encoded[i] != '=') return false;

			output.reserve ((symbols / 4) * 3 + 3);
			std::uint32_t accumulator = 0;
			unsigned int bits = 0;
			for (std::size_t i = 0; i < symbols; ++i)
			{
				accumulator = (accumulator << 6)
					| static_cast<std::uint32_t> (STANDARD_BASE64[static_cast<std::uint8_t> (encoded[i])]);
				bits += 6;
				if (bits >= 8)
				{
					bits -= 8;
					output.push_back (static_cast<char> ((accumulator >> bits) & 0xff));
				}
			}
			// A canonical encoding leaves only zero bits in the final quantum.
			if (bits != 0 && (accumulator & ((1u << bits) - 1u)) != 0)
			{
				CleanseString (output);
				return false;
			}
			if (output.size () > PROXY_AUTH_MAX_FIELD_SIZE * 2 + 1)
			{
				CleanseString (output);
				return false;
			}
			return true;
		}

		/* Split `user ":" password`; the password may itself contain ':'. */
		bool SplitBasicCredentials (std::string_view decoded, std::string & user, std::string & password)
		{
			const std::size_t colon = decoded.find (':');
			if (colon == std::string_view::npos) return false;
			if (colon == 0 || colon > PROXY_AUTH_MAX_FIELD_SIZE) return false;
			const std::string_view password_view = decoded.substr (colon + 1);
			if (password_view.empty () || password_view.size () > PROXY_AUTH_MAX_FIELD_SIZE) return false;
			user.assign (decoded.substr (0, colon));
			password.assign (password_view);
			return true;
		}

		char LowerASCII (char ch) noexcept
		{
			return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch;
		}

		bool EqualsIgnoreCase (std::string_view left, std::string_view right) noexcept
		{
			if (left.size () != right.size ()) return false;
			for (std::size_t i = 0; i < left.size (); ++i)
				if (LowerASCII (left[i]) != LowerASCII (right[i])) return false;
			return true;
		}

		bool StartsWithIgnoreCase (std::string_view text, std::string_view prefix) noexcept
		{
			if (text.size () < prefix.size ()) return false;
			for (std::size_t i = 0; i < prefix.size (); ++i)
				if (LowerASCII (text[i]) != LowerASCII (prefix[i])) return false;
			return true;
		}

		/* Strict 1..65535 decimal port. */
		bool ParseDecimalPort (std::string_view text, std::uint16_t & port) noexcept
		{
			if (text.empty () || text.size () > 5) return false;
			unsigned int value = 0;
			for (const char ch : text)
			{
				if (ch < '0' || ch > '9') return false;
				value = value * 10 + static_cast<unsigned int> (ch - '0');
			}
			if (value == 0 || value > 65535) return false;
			port = static_cast<std::uint16_t> (value);
			return true;
		}

		bool IsHostNameCharacter (char ch) noexcept
		{
			return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.'
				|| ch == '-' || ch == '_';
		}

		/* A single DNS label sequence; no IPv6 colons and no URL syntax. */
		bool IsValidHostName (std::string_view host) noexcept
		{
			if (host.empty () || host.size () > 255) return false;
			for (const char ch : host)
				if (!IsHostNameCharacter (ch)) return false;
			return true;
		}

		bool IsValidIpv6Literal (std::string_view value) noexcept
		{
			std::array<std::uint8_t, 16> bytes { };
			return ParseCanonicalIpv6 (value, bytes);
		}

		/*
		 * Parse `host[:port]` or `[ipv6][:port]`.
		 * @return false and sets @a error on a syntax failure.
		 */
		bool ParseAuthority (std::string_view authority, bool requirePort, std::string & host, std::uint16_t & port,
			ProxyTargetError & error)
		{
			error = ProxyTargetError::Malformed;
			if (authority.empty ()) return false;

			std::string_view portText;
			if (authority.front () == '[')
			{
				const auto close = authority.find (']');
				if (close == std::string_view::npos) return false;
				host.assign (authority.substr (1, close - 1));
				if (!IsValidIpv6Literal (host)) return false;
				const auto rest = authority.substr (close + 1);
				if (rest.empty ())
				{
					if (requirePort)
					{
						error = ProxyTargetError::BadPort;
						return false;
					}
					port = 0;
					error = ProxyTargetError::None;
					return true;
				}
				if (rest.front () != ':') return false;
				portText = rest.substr (1);
			}
			else
			{
				const auto colon = authority.find (':');
				if (colon == std::string_view::npos)
				{
					// Origin form supplies the host without a port; the caller
					// defaults it (80). Only CONNECT requires an explicit port.
					if (requirePort)
					{
						error = ProxyTargetError::BadPort;
						return false;
					}
					host.assign (authority);
					if (!IsValidHostName (host)) return false;
					port = 0;
					error = ProxyTargetError::None;
					return true;
				}
				if (authority.find (':', colon + 1) != std::string_view::npos) return false;
				host.assign (authority.substr (0, colon));
				portText = authority.substr (colon + 1);
				if (!IsValidHostName (host)) return false;
			}

			if (portText.empty ())
			{
				error = ProxyTargetError::BadPort;
				return false;
			}
			if (!ParseDecimalPort (portText, port))
			{
				error = ProxyTargetError::BadPort;
				return false;
			}
			error = ProxyTargetError::None;
			return true;
		}

		/*
		 * Append the UTF-8 sequence starting at @a index, or a replacement
		 * char.
		 */
		bool AppendUtf8 (std::string & out, std::string_view input, std::size_t & index)
		{
			const auto lead = static_cast<unsigned char> (input[index]);
			std::size_t length = 0;
			unsigned char secondMin = 0x80, secondMax = 0xbf;
			if (lead >= 0xc2 && lead <= 0xdf)
				length = 2;
			else if (lead == 0xe0)
			{
				length = 3;
				secondMin = 0xa0; // reject overlong three-byte forms
			}
			else if (lead >= 0xe1 && lead <= 0xec)
				length = 3;
			else if (lead == 0xed)
			{
				length = 3;
				secondMax = 0x9f; // reject UTF-16 surrogate code points
			}
			else if (lead >= 0xee && lead <= 0xef)
				length = 3;
			else if (lead == 0xf0)
			{
				length = 4;
				secondMin = 0x90; // reject overlong four-byte forms
			}
			else if (lead >= 0xf1 && lead <= 0xf3)
				length = 4;
			else if (lead == 0xf4)
			{
				length = 4;
				secondMax = 0x8f; // keep the result at or below U+10FFFF
			}
			else
				return false;
			if (index + length > input.size ()) return false;
			const auto second = static_cast<unsigned char> (input[index + 1]);
			if (second < secondMin || second > secondMax) return false;
			for (std::size_t i = 2; i < length; ++i)
				if ((static_cast<unsigned char> (input[index + i]) & 0xc0) != 0x80) return false;
			out.append (input.substr (index, length));
			index += length;
			return true;
		}
	} // namespace

	bool IsLocalProxyHost (std::string_view host) noexcept
	{
		while (!host.empty () && host.back () == '.') host.remove_suffix (1);
		return EqualsIgnoreCase (host, "proxy.i2p");
	}

	ProxyLocalResponse ClassifyLocalProxyRequest (std::string_view path)
	{
		bool hasQuery = false;
		if (const auto query = path.find ('?'); query != std::string_view::npos)
		{
			hasQuery = true;
			path = path.substr (0, query);
		}
		if (path == "/")
			return { 200, "OK", "text/plain", "I2P HTTP proxy OK", true };
		if (path == "/add")
			return { 409, "Bad", "text/plain", "Add to addressbook failed - bad parameters", false };
		if (path == "/b32")
		{
			// Java serves `/b32` without a query through ERR_ADD (409) and
			// only uses ERR_B32 (400) when a query is present but invalid.
			if (!hasQuery)
				return { 409, "Bad", "text/plain", "Add to addressbook failed - bad parameters", false };
			return { 400, "Bad", "text/plain", "B32 update failed - bad parameters", false };
		}
		return { 404, "Not Found", "text/plain", "HTTP Proxy local file not found", false };
	}

	std::string EscapeHTML (std::string_view value)
	{
		std::string out;
		const std::size_t limit = std::min (value.size (), HTTP_PROXY_MAX_ESCAPED_INPUT);
		out.reserve (limit);
		for (std::size_t i = 0; i < limit;)
		{
			const auto ch = static_cast<unsigned char> (value[i]);
			switch (ch)
			{
			case '&':
				out += "&amp;";
				++i;
				break;
			case '<':
				out += "&lt;";
				++i;
				break;
			case '>':
				out += "&gt;";
				++i;
				break;
			case '"':
				out += "&quot;";
				++i;
				break;
			case '\'':
				out += "&#39;";
				++i;
				break;
			default:
				if (ch < 0x20 || ch == 0x7f)
					++i; // C0 controls and DEL cannot be represented safely
				else if (ch < 0x80)
				{
					out.push_back (static_cast<char> (ch));
					++i;
				}
				else if (!AppendUtf8 (out, value, i))
				{
					out += "&#xFFFD;";
					++i;
				}
				break;
			}
		}
		return out;
	}

	std::string RedactURLUserInfo (std::string_view url)
	{
		// A configured URL is bounded before it reaches a log line. Keep
		// only scheme://authority (minus userinfo); path, query and
		// fragment are dropped because credentials or tokens can also
		// appear there (`?password=`).
		constexpr std::size_t MAX_LOGGED_URL = 512;
		std::string_view value = url.substr (0, std::min (url.size (), MAX_LOGGED_URL));
		const auto sanitize = [] (std::string text)
		{
			for (auto & ch : text)
				if (static_cast<unsigned char> (ch) < 0x20 || static_cast<unsigned char> (ch) == 0x7f) ch = ' ';
			return text;
		};
		const auto scheme = value.find ("://");
		if (scheme == std::string_view::npos) return sanitize (std::string (value));

		std::string_view authority = value.substr (scheme + 3);
		const auto slash = authority.find_first_of ("/?#");
		if (slash != std::string_view::npos) authority = authority.substr (0, slash);
		// An unescaped '@' is allowed inside a password by some clients;
		// the host begins after the last authority separator.
		const auto at = authority.rfind ('@');
		if (at != std::string_view::npos) authority = authority.substr (at + 1);

		std::string out (value.substr (0, scheme + 3));
		out.append (authority);
		return sanitize (std::move (out));
	}

	namespace
	{
		constexpr std::array<std::string_view, 7> HOP_BY_HOP_HEADERS = { "connection", "keep-alive",
			"proxy-authenticate", "proxy-authorization", "proxy-connection", "te", "trailer" };

		constexpr std::array<std::string_view, 4> PROXY_DISCLOSURE_HEADERS
			= { "x-real-ip", "client-ip", "x-originating-ip", "forwarded" };
	} // namespace

	bool IsHopByHopHeaderName (std::string_view name) noexcept
	{
		for (const auto header : HOP_BY_HOP_HEADERS)
			if (EqualsIgnoreCase (name, header)) return true;
		return false;
	}

	bool IsProxyDisclosureHeaderName (std::string_view name) noexcept
	{
		if (StartsWithIgnoreCase (name, "x-forwarded-")) return true;
		for (const auto header : PROXY_DISCLOSURE_HEADERS)
			if (EqualsIgnoreCase (name, header)) return true;
		return false;
	}

	std::size_t StripHopByHopHeaders (i2p::http::HTTPReq & req)
	{
		const std::size_t before = req.GetNumHeaders ();
		// RFC 7230 also makes every header named by a Connection option
		// hop-by-hop. Collect those names first because the Connection
		// field itself is erased below. Upgrade and framing headers keep
		// their pinned forwarding contract.
		std::vector<std::string> connectionOptions;
		for (const auto & field : req.headers)
		{
			if (!boost::iequals (field.first, "Connection")) continue;
			std::string_view value (field.second);
			while (!value.empty ())
			{
				const auto comma = value.find (',');
				auto token = value.substr (0, comma == std::string_view::npos ? value.size () : comma);
				while (!token.empty () && (token.front () == ' ' || token.front () == '\t')) token.remove_prefix (1);
				while (!token.empty () && (token.back () == ' ' || token.back () == '\t')) token.remove_suffix (1);
				if (!token.empty ())
				{
					bool reserved = false;
					for (const auto name : { "upgrade", "transfer-encoding", "content-length", "host" })
						if (EqualsIgnoreCase (token, name)) reserved = true;
					if (!reserved && token.size () <= 128) connectionOptions.emplace_back (token);
				}
				if (comma == std::string_view::npos) break;
				value.remove_prefix (comma + 1);
			}
		}
		for (auto it = req.headers.begin (); it != req.headers.end ();)
		{
			const bool listed = std::ranges::any_of (
				connectionOptions, [&] (const std::string & option) { return boost::iequals (it->first, option); });
			if (listed || IsHopByHopHeaderName (it->first) || IsProxyDisclosureHeaderName (it->first))
				it = req.headers.erase (it);
			else
				++it;
		}
		return before - req.GetNumHeaders ();
	}

	bool IsNTLMAuthorizationValue (std::string_view value) noexcept
	{
		std::size_t begin = 0;
		while (begin < value.size () && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
		value = value.substr (begin);
		if (!StartsWithIgnoreCase (value, "ntlm")) return false;
		return value.size () == 4 || value[4] == ' ' || value[4] == '\t';
	}

	ProxyRequestTarget ClassifyRequestTarget (
		std::string_view method, std::string_view target, std::string_view host_header, bool connectOnly)
	{
		ProxyRequestTarget result;
		if (target.empty () || (connectOnly && method != "CONNECT"))
		{
			result.error = ProxyTargetError::Malformed;
			return result;
		}

		if (method == "CONNECT")
		{
			result.useConnect = true;
			result.scheme = "https";
			if (!ParseAuthority (target, true, result.host, result.port, result.error)) return result;
			if (connectOnly && !host_header.empty () && !boost::iequals (target, host_header))
				result.error = ProxyTargetError::Malformed;
			result.path.clear ();
			return result;
		}

		// Detect a URI scheme. `http` is the only scheme a forward proxy can
		// relay as a request; `https` would require an opaque CONNECT tunnel.
		std::string_view scheme;
		if (const auto pos = target.find ("://"); pos != std::string_view::npos)
			scheme = target.substr (0, pos);
		else if (target.front () != '/' && target != "*")
		{
			// `mailto:user@example.com` and `data:...` carry no "//", but the
			// prefix is still a scheme rather than an HTTP authority. A
			// `host:port` target is not a scheme: it is left to the legacy
			// scheme-less parse below.
			const auto colon = target.find (':');
			if (colon != std::string_view::npos && colon > 0 && colon <= 32)
			{
				bool scheme_like = true;
				for (std::size_t i = 0; i < colon; ++i)
				{
					const char ch = target[i];
					if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '+'
							|| ch == '-' || ch == '.'))
					{
						scheme_like = false;
						break;
					}
				}
				// A dotted prefix is a host name (`example.i2p:8080/path`).
				if (scheme_like && target.substr (0, colon).find ('.') == std::string_view::npos)
				{
					const auto rest = target.substr (colon + 1);
					const auto slash = rest.find ('/');
					const auto restPort = rest.substr (0, slash);
					bool port_like = !restPort.empty () && restPort.size () <= 5;
					for (const char ch : restPort)
						if (ch < '0' || ch > '9') port_like = false;
					if (!port_like) scheme = target.substr (0, colon);
				}
			}
		}

		if (!scheme.empty ())
		{
			if (!EqualsIgnoreCase (scheme, "http"))
			{
				result.error = ProxyTargetError::UnsupportedScheme;
				return result;
			}
			i2p::http::URL url;
			if (!url.parse (target) || url.host.empty ())
			{
				result.error = ProxyTargetError::Malformed;
				return result;
			}
			if (url.ipv6 ? !IsValidIpv6Literal (url.host) : !IsValidHostName (url.host))
			{
				result.error = ProxyTargetError::Malformed;
				return result;
			}
			result.absolute = true;
			result.scheme = "http";
			result.host = url.host;
			result.port = url.port ? url.port : 80;
			result.path = url.path.empty () ? std::string ("/") : url.path;
			if (url.hasquery) result.path += "?" + url.query;
			return result;
		}

		if (target.front () == '/' || target == "*")
		{
			result.scheme = "http";
			result.path = std::string (target);
			if (host_header.empty ())
			{
				result.error = ProxyTargetError::MissingHost;
				return result;
			}
			if (!ParseAuthority (host_header, false, result.host, result.port, result.error)) return result;
			if (result.host.empty ())
			{
				result.error = ProxyTargetError::MissingHost;
				return result;
			}
			if (!result.port) result.port = 80;
			return result;
		}

		// Scheme-less absolute-ish target (`example.i2p/path`), accepted for
		// compatibility with the previous URL parser; the scheme is http.
		i2p::http::URL url;
		if (!url.parse (target) || url.host.empty ())
		{
			result.error = ProxyTargetError::Malformed;
			return result;
		}
		if (url.ipv6 ? !IsValidIpv6Literal (url.host) : !IsValidHostName (url.host))
		{
			result.error = ProxyTargetError::Malformed;
			return result;
		}
		result.absolute = true;
		result.scheme = "http";
		result.host = url.host;
		result.port = url.port ? url.port : 80;
		result.path = url.path.empty () ? std::string ("/") : url.path;
		if (url.hasquery) result.path += "?" + url.query;
		return result;
	}

	ProxyAuthResult ProxyBasicAuthDecode (std::string_view value, std::string & user, std::string & password)
	{
		user.clear ();
		password.clear ();
		if (value.size () > PROXY_AUTH_MAX_ENCODED_SIZE) return ProxyAuthResult::TooLarge;

		// The header parser keeps the value verbatim; tolerate optional
		// whitespace around the scheme/credentials pair only.
		std::size_t begin = 0;
		std::size_t end = value.size ();
		while (begin < end && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
		while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) --end;
		value = value.substr (begin, end - begin);
		if (value.empty ()) return ProxyAuthResult::Missing;

		const std::size_t scheme_end = value.find_first_of (" \t");
		if (scheme_end == std::string_view::npos) return ProxyAuthResult::Malformed;
		const std::string_view scheme = value.substr (0, scheme_end);
		const std::size_t payload_begin = value.find_first_not_of (" \t", scheme_end);
		if (payload_begin == std::string_view::npos) return ProxyAuthResult::Malformed;
		const std::string_view payload = value.substr (payload_begin);
		// Exactly one credential token: embedded whitespace is never valid.
		if (payload.find_first_of (" \t") != std::string_view::npos) return ProxyAuthResult::Malformed;
		if (payload.size () > PROXY_AUTH_MAX_ENCODED_SIZE) return ProxyAuthResult::TooLarge;

		// Only Basic is implemented; Digest and every other scheme are
		// rejected rather than treated as an absent header.
		if (!boost::iequals (scheme, "Basic")) return ProxyAuthResult::UnsupportedScheme;

		std::string decoded;
		if (!DecodeStandardBase64 (payload, decoded)) return ProxyAuthResult::Malformed;
		const bool split = SplitBasicCredentials (decoded, user, password);
		CleanseString (decoded);
		if (!split)
		{
			CleanseString (user);
			CleanseString (password);
			return ProxyAuthResult::Malformed;
		}
		return ProxyAuthResult::Accepted;
	}

	ProxyAuthResult ProxyBasicAuth::Verify (std::string_view value, std::size_t occurrences) const
	{
		if (!enabled) return ProxyAuthResult::NotRequired;
		if (occurrences == 0) return ProxyAuthResult::Missing;
		if (occurrences > 1) return ProxyAuthResult::Duplicate;

		std::string provided_user;
		std::string provided_password;
		const ProxyAuthResult parsed = ProxyBasicAuthDecode (value, provided_user, provided_password);
		if (parsed != ProxyAuthResult::Accepted)
		{
			CleanseString (provided_user);
			CleanseString (provided_password);
			return parsed;
		}

		// An enabled but unusable configuration denies every request instead
		// of falling back to an unauthenticated proxy. Both fields are always
		// compared so the timing does not depend on which one mismatches.
		const bool user_ok = ProxySecretEquals (username, provided_user);
		const bool password_ok = ProxySecretEquals (password, provided_password);
		const bool usable = HasUsableCredentials ();
		CleanseString (provided_user);
		CleanseString (provided_password);
		unsigned int mismatches = usable ? 0u : 1u;
		if (!user_ok) ++mismatches;
		if (!password_ok) ++mismatches;
		return mismatches == 0 ? ProxyAuthResult::Accepted : ProxyAuthResult::BadCredentials;
	}

	std::size_t HTTPProxyStripCredentials (i2p::http::HTTPReq & req)
	{
		const std::size_t before = req.GetNumHeaders ();
		// Case-insensitive prefix match: Proxy-Authorization,
		// Proxy-Connection and every other proxy-scoped header stay local.
		req.RemoveHeader ("Proxy-");
		return before - req.GetNumHeaders ();
	}

	std::string HTTPProxyAuthChallengeResponse ()
	{
		return HTTPProxyAuthChallengeResponse (HTTP_PROXY_AUTH_REALM);
	}

	std::string HTTPProxyAuthChallengeResponse (std::string_view realm)
	{
		i2p::http::HTTPRes res;
		res.code = HTTP_PROXY_STATUS_PROXY_AUTH_REQUIRED;
		res.status = "Proxy Authentication Required";
		res.add_header ("Proxy-Authenticate", "Basic realm=\"" + EscapeHTML (realm) + "\"");
		res.add_header ("Connection", "close");
		res.add_header ("Content-Type", "text/html; charset=UTF-8");
		std::stringstream ss;
		ss << "<html>\r\n"
		   << pageHead << "<body><h1>" << tr ("Proxy authentication required") << "</h1>\r\n"
		   << "<p>" << tr ("This proxy requires local authentication") << "</p>\r\n"
		   << "</body>\r\n"
		   << "</html>\r\n";
		res.body = ss.str ();
		return res.to_string ();
	}

	std::string_view ProxyAuthSchemeName (ProxyAuthScheme scheme) noexcept
	{
		switch (scheme)
		{
		case ProxyAuthScheme::None: return "none";
		case ProxyAuthScheme::Basic: return "basic";
		case ProxyAuthScheme::Digest: return "digest";
		}
		return "none";
	}

	namespace
	{
		/* RFC 7230 token, used for a Digest parameter name. */
		bool IsTokenCharacter (char ch) noexcept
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

		bool IsHexCharacter (char ch) noexcept
		{
			return (ch >= '0' && ch <= '9') || (LowerASCII (ch) >= 'a' && LowerASCII (ch) <= 'f');
		}

		bool IsHexString (std::string_view value) noexcept
		{
			if (value.empty ()) return false;
			for (const char ch : value)
				if (!IsHexCharacter (ch)) return false;
			return true;
		}

		std::string ToLowerASCII (std::string_view value)
		{
			std::string out (value);
			for (auto & ch : out) ch = LowerASCII (ch);
			return out;
		}
	} // namespace

	std::string ProxyDigestHashHex (std::string_view data, ProxyDigestAlgorithm algorithm)
	{
		const EVP_MD * md = nullptr;
		switch (algorithm)
		{
		case ProxyDigestAlgorithm::Md5: md = EVP_md5 (); break;
		case ProxyDigestAlgorithm::Sha256: md = EVP_sha256 (); break;
		case ProxyDigestAlgorithm::Unsupported: return { };
		}
		if (!md) return { };
		unsigned char digest[EVP_MAX_MD_SIZE] { };
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (digest, sizeof (digest)); });
		unsigned int length = 0;
		if (EVP_Digest (data.data (), data.size (), digest, &length, md, nullptr) != 1) return { };
		static constexpr char HEX[] = "0123456789abcdef";
		std::string out;
		out.reserve (length * 2);
		for (unsigned int i = 0; i < length; ++i)
		{
			out.push_back (HEX[digest[i] >> 4]);
			out.push_back (HEX[digest[i] & 0x0f]);
		}
		return out;
	}

	bool ParseProxyDigestCredentials (std::string_view value, ProxyDigestCredentials & credentials)
	{
		credentials = { };
		if (value.size () > PROXY_DIGEST_MAX_PARAM_SIZE) return false;

		std::size_t begin = 0;
		while (begin < value.size () && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
		value = value.substr (begin);
		if (!StartsWithIgnoreCase (value, "digest")) return false;
		value = value.substr (6);
		if (value.empty () || (value.front () != ' ' && value.front () != '\t')) return false;
		const auto firstToken = value.find_first_not_of (" \t");
		if (firstToken == std::string_view::npos) return false;
		value = value.substr (firstToken);
		if (value.empty ()) return false;

		std::uint32_t seen = 0;
		std::size_t position = 0;
		while (position < value.size ())
		{
			while (position < value.size ()
				&& (value[position] == ' ' || value[position] == '\t' || value[position] == ','))
				++position;
			if (position >= value.size ()) break;

			const std::size_t name_begin = position;
			while (position < value.size () && IsTokenCharacter (value[position])) ++position;
			if (position == name_begin) return false;
			const std::string name = ToLowerASCII (value.substr (name_begin, position - name_begin));

			while (position < value.size () && (value[position] == ' ' || value[position] == '\t')) ++position;
			if (position >= value.size () || value[position] != '=') return false;
			++position;
			while (position < value.size () && (value[position] == ' ' || value[position] == '\t')) ++position;
			if (position >= value.size ()) return false;

			std::string parameter;
			if (value[position] == '"')
			{
				++position;
				bool terminated = false;
				while (position < value.size ())
				{
					const char ch = value[position++];
					if (ch == '\\')
					{
						if (position >= value.size ()) return false;
						parameter.push_back (value[position++]);
					}
					else if (ch == '"')
					{
						terminated = true;
						break;
					}
					else
						parameter.push_back (ch);
				}
				if (!terminated) return false;
			}
			else
			{
				const std::size_t token_begin = position;
				while (position < value.size () && IsTokenCharacter (value[position])) ++position;
				if (position == token_begin) return false;
				parameter.assign (value.substr (token_begin, position - token_begin));
			}

			std::string * slot = nullptr;
			int index = -1;
			if (name == "username")
			{
				slot = &credentials.username;
				index = 0;
			}
			else if (name == "realm")
			{
				slot = &credentials.realm;
				index = 1;
			}
			else if (name == "nonce")
			{
				slot = &credentials.nonce;
				index = 2;
			}
			else if (name == "uri")
			{
				slot = &credentials.uri;
				index = 3;
			}
			else if (name == "qop")
			{
				slot = &credentials.qop;
				index = 4;
			}
			else if (name == "nc")
			{
				slot = &credentials.nc;
				index = 5;
			}
			else if (name == "cnonce")
			{
				slot = &credentials.cnonce;
				index = 6;
			}
			else if (name == "response")
			{
				slot = &credentials.response;
				index = 7;
			}
			else if (name == "opaque")
			{
				slot = &credentials.opaque;
				index = 8;
			}
			else if (name == "algorithm")
			{
				credentials.hasAlgorithm = true;
				slot = &credentials.algorithm;
				index = 9;
			}
			// Unknown parameters are ignored, as RFC 7616 requires.
			if (slot)
			{
				// A duplicated parameter is ambiguous and always rejected.
				const auto bit = 1u << static_cast<unsigned int> (index);
				if (seen & bit) return false;
				seen |= bit;
				*slot = std::move (parameter);
			}

			while (position < value.size () && (value[position] == ' ' || value[position] == '\t')) ++position;
			if (position < value.size () && value[position] != ',') return false;
		}

		return !credentials.username.empty () && !credentials.realm.empty () && !credentials.nonce.empty ()
			&& !credentials.uri.empty () && !credentials.qop.empty () && !credentials.nc.empty ()
			&& !credentials.cnonce.empty () && !credentials.response.empty ();
	}

	std::string_view ProxyDigestResultName (ProxyDigestResult result) noexcept
	{
		switch (result)
		{
		case ProxyDigestResult::Accepted: return "accepted";
		case ProxyDigestResult::Missing: return "missing header";
		case ProxyDigestResult::Duplicate: return "duplicate header";
		case ProxyDigestResult::Malformed: return "malformed value";
		case ProxyDigestResult::UnsupportedScheme: return "unsupported scheme";
		case ProxyDigestResult::UnsupportedAlgorithm: return "unsupported algorithm";
		case ProxyDigestResult::BadRealm: return "wrong realm";
		case ProxyDigestResult::BadQop: return "unsupported qop";
		case ProxyDigestResult::StaleNonce: return "stale nonce";
		case ProxyDigestResult::BadNonce: return "wrong opaque";
		case ProxyDigestResult::Replayed: return "replayed nonce count";
		case ProxyDigestResult::BadCredentials: return "bad credentials";
		}
		return "unknown";
	}

	namespace
	{
		// One fixed policy for all HTTP listeners. Retire this
		// registration with the last listener or pending handler.
		std::mutex accountMutex;
		std::weak_ptr<ProxyDigestAuth> activeAccounts;

		bool ReadAccounts (ProxyDigestAuth & auth)
		{
			// HA1 is a password equivalent, never a worker record.
			static_assert (!i2p::data::ClassifyPrivateInput ("http.auth").kind);
			try
			{
				if (i2p::data::AreArtifactWritesDelegated ()) return false;
				return i2p::fs::ReadPrivateLeaf (
					"http.auth", 8192, [&auth] (std::string_view records) { return auth.ReplaceAccounts (records); });
			}
			catch (...)
			{
				return false;
			}
		}
	}

	size_t HTTPProxy::AccountCount ()
	{
		std::lock_guard lock (accountMutex);
		auto auth = activeAccounts.lock ();
		return auth ? auth->AccountCount () : 0;
	}

	bool HTTPProxy::ReloadAccounts ()
	{
		std::lock_guard lock (accountMutex);
		auto auth = activeAccounts.lock ();
		return auth && ReadAccounts (*auth);
	}

	ProxyDigestAuth::~ProxyDigestAuth ()
	{
		CleanseString (password);
		CleanseString (m_Ha1Md5);
		CleanseString (m_Ha1Sha256);
	}

	ProxyDigestAuth::Account::~Account ()
	{
		CleanseString (name);
		CleanseString (ha1);
	}

	bool ProxyDigestAuth::ReplaceAccounts (std::string_view records)
	{
		if (!enabled || m_Prepared || !username.empty () || !password.empty () || realm != HTTP_PROXY_AUTH_REALM
			|| records.empty () || records.size () > 8192)
			return false;
		decltype (m_Accounts) next;
		while (!records.empty ())
		{
			auto lf = records.find ('\n');
			if (next.size () >= MaxAccounts || lf == records.npos) return false;
			auto line = records.substr (0, lf);
			records.remove_prefix (lf + 1);
			if (!line.starts_with ("http:")) return false;
			line.remove_prefix (5);
			const auto colon = line.find (':');
			if (!colon || colon > 32) return false;
			const auto name = line.substr (0, colon);
			const auto ha1 = line.substr (colon + 1);
			if (name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != name.npos
				|| ha1.size () != 64 || ha1.find_first_not_of ("0123456789abcdef") != ha1.npos)
				return false;
			for (const auto & account : next)
				if (account->name == name) return false;
			auto account = std::make_unique<Account> ();
			account->name = name;
			account->ha1 = ha1;
			next.push_back (std::move (account));
		}
		std::lock_guard lock (m_Mutex);
		m_Accounts.swap (next);
		m_Nonces.clear ();
		m_Count.store (m_Accounts.size ());
		return true;
	}

	bool ProxyDigestAuth::AdmitAttemptLocked ()
	{
		const auto now = std::chrono::steady_clock::now ();
		if (now >= m_Reset)
		{
			m_Reset = now + std::chrono::minutes (1);
			m_Failures = 0;
		}
		if (m_Failures >= 64) return false;
		++m_Failures;
		return true;
	}

	ProxyAuthResult ProxyDigestAuth::VerifyBasicAccount (std::string_view value, size_t occurrences)
	{
		if (!occurrences) return ProxyAuthResult::Missing;
		if (occurrences != 1) return ProxyAuthResult::Duplicate;
		std::string user, token, input, hash;
		auto wipe = i2p::modern::ScopeExit (
			[&]
			{
				CleanseString (user);
				CleanseString (token);
				CleanseString (input);
				CleanseString (hash);
			});
		const auto parsed = ProxyBasicAuthDecode (value, user, token);
		if (parsed != ProxyAuthResult::Accepted) return parsed;
		std::lock_guard lock (m_Mutex);
		if (m_Accounts.empty () || !AdmitAttemptLocked () || token.size () != 64 || user.size () > 32
			|| token.find_first_not_of ("0123456789abcdef") != token.npos)
			return ProxyAuthResult::BadCredentials;
		input.reserve (user.size () + token.size () + realm.size () + 2);
		input.append (user).append (":").append (realm).append (":").append (token);
		hash = ProxyDigestHashHex (input, ProxyDigestAlgorithm::Sha256);
		unsigned matched = 0;
		for (const auto & account : m_Accounts)
		{
			const bool sameName = ProxySecretEquals (user, account->name);
			const bool sameHash = ProxySecretEquals (hash, account->ha1);
			if (sameName && sameHash) ++matched;
		}
		if (matched != 1) return ProxyAuthResult::BadCredentials;
		--m_Failures;
		return ProxyAuthResult::Accepted;
	}

	bool ProxyDigestAuth::Prepare ()
	{
		if (UsesAccounts ()) return false;
		CleanseString (m_Ha1Md5);
		CleanseString (m_Ha1Sha256);
		m_Prepared = false;
		if (!enabled) return false;
		if (username.empty () || password.empty ()) return false;
		if (username.size () > PROXY_AUTH_MAX_FIELD_SIZE || password.size () > PROXY_AUTH_MAX_FIELD_SIZE) return false;
		// A realm is interpolated verbatim into a quoted-string, so it must
		// not contain a quote, a backslash, a comma or a line break.
		if (realm.empty () || realm.size () > 64) return false;
		for (const char ch : realm)
			if (ch == '"' || ch == '\\' || ch == ',' || static_cast<unsigned char> (ch) < 0x20
				|| static_cast<unsigned char> (ch) == 0x7f)
				return false;

		std::string a1 = username + ":" + realm + ":" + password;
		auto wipe = i2p::modern::ScopeExit ([&] { CleanseString (a1); });
		m_Ha1Md5 = ProxyDigestHashHex (a1, ProxyDigestAlgorithm::Md5);
		m_Ha1Sha256 = ProxyDigestHashHex (a1, ProxyDigestAlgorithm::Sha256);
		m_Prepared = !m_Ha1Md5.empty () && !m_Ha1Sha256.empty ();
		return m_Prepared;
	}

	bool ProxyDigestAuth::NewChallenge (std::int64_t nowMs, std::string & nonce, std::string & opaque)
	{
		nonce.clear ();
		opaque.clear ();
		if (!HasUsableCredentials ()) return false;

		unsigned char raw[16] { };
		if (RAND_bytes (raw, static_cast<int> (sizeof (raw))) != 1)
		{
			LogPrint (eLogCritical, "HTTPProxy: CSPRNG unavailable for a Digest nonce");
			return false;
		}
		unsigned char tag[16] { };
		if (RAND_bytes (tag, static_cast<int> (sizeof (tag))) != 1)
		{
			OPENSSL_cleanse (raw, sizeof (raw));
			LogPrint (eLogCritical, "HTTPProxy: CSPRNG unavailable for a Digest opaque value");
			return false;
		}
		static constexpr char HEX[] = "0123456789abcdef";
		auto hex = [&] (const unsigned char * data, std::size_t size)
		{
			std::string out;
			out.reserve (size * 2);
			for (std::size_t i = 0; i < size; ++i)
			{
				out.push_back (HEX[data[i] >> 4]);
				out.push_back (HEX[data[i] & 0x0f]);
			}
			return out;
		};
		nonce = hex (raw, sizeof (raw));
		opaque = hex (tag, 8);
		OPENSSL_cleanse (raw, sizeof (raw));
		OPENSSL_cleanse (tag, sizeof (tag));

		SeedNonce (nonce, opaque, nowMs);
		return true;
	}

	void ProxyDigestAuth::SeedNonce (std::string nonce, std::string opaque, std::int64_t nowMs)
	{
		if (nonce.empty () || nonce.size () > 64 || opaque.size () > 64) return;
		std::lock_guard<std::mutex> lock (m_Mutex);
		PurgeExpiredLocked (nowMs);
		if (m_Nonces.size () >= PROXY_DIGEST_MAX_NONCES)
		{
			// Every entry is live, so evict the one that expires first. The
			// cache stays bounded instead of growing with client requests.
			auto oldest = m_Nonces.begin ();
			for (auto it = m_Nonces.begin (); it != m_Nonces.end (); ++it)
				if (it->second.expiresMs < oldest->second.expiresMs) oldest = it;
			m_Nonces.erase (oldest);
		}
		NonceState state;
		state.expiresMs = nowMs + PROXY_DIGEST_NONCE_LIFETIME_MS;
		state.opaque = std::move (opaque);
		m_Nonces[std::move (nonce)] = std::move (state);
	}

	void ProxyDigestAuth::PurgeExpiredLocked (std::int64_t nowMs)
	{
		for (auto it = m_Nonces.begin (); it != m_Nonces.end ();)
		{
			if (it->second.expiresMs <= nowMs)
				it = m_Nonces.erase (it);
			else
				++it;
		}
	}

	std::size_t ProxyDigestAuth::NonceCount () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Nonces.size ();
	}

	ProxyDigestResult ProxyDigestAuth::Verify (
		std::string_view value, std::string_view method, std::int64_t nowMs, std::string_view requestUri)
	{
		if (!HasUsableCredentials ()) return ProxyDigestResult::BadCredentials;

		ProxyDigestCredentials credentials;
		auto wipe = i2p::modern::ScopeExit (
			[&]
			{
				CleanseString (credentials.username);
				CleanseString (credentials.response);
			});
		if (!ParseProxyDigestCredentials (value, credentials))
			return StartsWithIgnoreCase (value, "digest") ? ProxyDigestResult::Malformed
														  : ProxyDigestResult::UnsupportedScheme;

		ProxyDigestAlgorithm algorithm = ProxyDigestAlgorithm::Md5;
		if (credentials.hasAlgorithm)
		{
			if (EqualsIgnoreCase (credentials.algorithm, "MD5"))
				algorithm = ProxyDigestAlgorithm::Md5;
			else if (EqualsIgnoreCase (credentials.algorithm, "SHA-256"))
				algorithm = ProxyDigestAlgorithm::Sha256;
			else
				return ProxyDigestResult::UnsupportedAlgorithm;
		}
		if (UsesAccounts () && algorithm != ProxyDigestAlgorithm::Sha256)
			return ProxyDigestResult::UnsupportedAlgorithm;
		if ((UsesAccounts () || !requestUri.empty ()) && requestUri != credentials.uri)
			return ProxyDigestResult::BadCredentials;
		if (!ProxySecretEquals (realm, credentials.realm)) return ProxyDigestResult::BadRealm;
		if (!EqualsIgnoreCase (credentials.qop, "auth")) return ProxyDigestResult::BadQop;
		if (credentials.nc.size () != PROXY_DIGEST_NC_LENGTH || !IsHexString (credentials.nc))
			return ProxyDigestResult::Malformed;
		const std::size_t expected_length = algorithm == ProxyDigestAlgorithm::Sha256 ? 64 : 32;
		if (credentials.response.size () != expected_length || !IsHexString (credentials.response))
			return ProxyDigestResult::Malformed;

		std::uint32_t nc = 0;
		for (const char ch : credentials.nc)
		{
			nc = (nc << 4)
				| static_cast<std::uint32_t> (ch >= '0' && ch <= '9' ? ch - '0' : LowerASCII (ch) - 'a' + 10);
		}
		if (nc == 0) return ProxyDigestResult::Malformed;

		std::lock_guard<std::mutex> lock (m_Mutex);
		auto nonce = m_Nonces.find (credentials.nonce);
		if (nonce == m_Nonces.end ()) return ProxyDigestResult::StaleNonce;
		if (nonce->second.expiresMs <= nowMs)
		{
			m_Nonces.erase (nonce);
			return ProxyDigestResult::StaleNonce;
		}
		if (!ProxySecretEquals (nonce->second.opaque, credentials.opaque)) return ProxyDigestResult::BadNonce;
		size_t index = 0;
		const bool accounts = !m_Accounts.empty ();
		if (accounts)
		{
			if (!AdmitAttemptLocked ()) return ProxyDigestResult::BadCredentials;
			for (size_t pos = 0; pos < m_Accounts.size (); ++pos)
				if (ProxySecretEquals (credentials.username, m_Accounts[pos]->name)) index = pos;
		}
		else if (nc <= nonce->second.lastNc[0])
			return ProxyDigestResult::Replayed;

		const auto & ha1
			= accounts ? m_Accounts[index]->ha1 : (algorithm == ProxyDigestAlgorithm::Sha256 ? m_Ha1Sha256 : m_Ha1Md5);
		const std::string ha2 = ProxyDigestHashHex (std::string (method) + ":" + credentials.uri, algorithm);
		if (ha2.empty ()) return ProxyDigestResult::BadCredentials;
		std::string kd, expected;
		auto wipeProof = i2p::modern::ScopeExit (
			[&]
			{
				CleanseString (kd);
				CleanseString (expected);
			});
		kd.reserve (ha1.size () + credentials.nonce.size () + credentials.nc.size () + credentials.cnonce.size ()
			+ credentials.qop.size () + ha2.size () + 5);
		kd.append (ha1)
			.append (":")
			.append (credentials.nonce)
			.append (":")
			.append (credentials.nc)
			.append (":")
			.append (credentials.cnonce)
			.append (":")
			.append (credentials.qop)
			.append (":")
			.append (ha2);
		expected = ProxyDigestHashHex (kd, algorithm);
		if (expected.empty ()) return ProxyDigestResult::BadCredentials;

		for (auto & ch : credentials.response) ch = LowerASCII (ch);
		const bool response_ok = ProxySecretEquals (expected, credentials.response);
		const bool user_ok = ProxySecretEquals (accounts ? m_Accounts[index]->name : username, credentials.username);
		if (!response_ok || !user_ok) return ProxyDigestResult::BadCredentials;

		if (nc <= nonce->second.lastNc[index]) return ProxyDigestResult::Replayed;
		if (accounts) --m_Failures;
		nonce->second.lastNc[index] = nc;
		return ProxyDigestResult::Accepted;
	}

	std::string HTTPProxyDigestChallenge (std::string_view realm, std::string_view nonce, std::string_view opaque,
		ProxyDigestAlgorithm algorithm, bool stale)
	{
		std::string value = "Digest realm=\"";
		value += EscapeHTML (realm);
		value += "\", nonce=\"";
		value += EscapeHTML (nonce);
		value += "\", opaque=\"";
		value += EscapeHTML (opaque);
		value += "\", algorithm=";
		value += algorithm == ProxyDigestAlgorithm::Sha256 ? "SHA-256" : "MD5";
		value += ", charset=UTF-8, qop=\"auth\"";
		if (stale) value += ", stale=true";
		return value;
	}

	std::string HTTPProxyDigestChallengeResponse (
		std::string_view realm, std::string_view nonce, std::string_view opaque, bool stale, bool sha256Only)
	{
		std::stringstream body;
		body << "<html>\r\n"
			 << pageHead << "<body><h1>" << EscapeHTML (tr ("Proxy authentication required")) << "</h1>\r\n"
			 << "<p>" << EscapeHTML (tr ("This proxy requires local authentication")) << "</p>\r\n"
			 << "</body>\r\n"
			 << "</html>\r\n";
		const std::string content = body.str ();

		// Two `Proxy-Authenticate` headers cannot be represented by the
		// HTTPRes header map (it is keyed by name), so the response is built
		// explicitly. RFC 7616 clients accept the first algorithm they
		// support, so the stronger one is offered first; an MD5-only client
		// reads the second challenge.
		std::string response = "HTTP/1.1 407 Proxy Authentication Required\r\n";
		response += "Proxy-Authenticate: "
			+ HTTPProxyDigestChallenge (realm, nonce, opaque, ProxyDigestAlgorithm::Sha256, stale) + "\r\n";
		if (!sha256Only)
			response += "Proxy-Authenticate: "
				+ HTTPProxyDigestChallenge (realm, nonce, opaque, ProxyDigestAlgorithm::Md5, stale) + "\r\n";
		response += "Content-Type: text/html; charset=UTF-8\r\n";
		response += "Content-Length: " + std::to_string (content.size ()) + "\r\n";
		response += "Connection: close\r\n\r\n";
		response += content;
		return response;
	}

	// One accepted browser connection and its request state machine.
	//
	// Trust boundary: the local client and the destination are both
	// untrusted. Request headers are bounded by
	// HTTP_PROXY_MAX_HEADER_SIZE, local authentication runs before any
	// address-book or outproxy side effect, generated pages escape every
	// interpolated value, and responses use the ClientResponse or
	// SequentialResponse filter. Hop-by-hop and proxy-disclosure headers
	// never cross the proxy in either direction. Credentials are
	// cleansed on destruction and are never logged or forwarded.
	//
	// Lifetime: asynchronous operations retain the handler through
	// shared_from_this(). A successful request hands the client socket to
	// an HTTPProxyClientConnection or, for bounded same-host GET reuse,
	// a BrowserTransaction, then clears m_sock so teardown never closes a
	// socket it no longer owns. Configuration and authentication state
	// are snapshotted at accept time; later edits affect new connections.
	//
	// Java distinguishes browser and I2P persistence. The BrowserSequence
	// mode retains only the browser socket, with a fresh upstream per GET.
	class HTTPReqHandler : public i2p::client::I2PServiceHandler, public std::enable_shared_from_this<HTTPReqHandler>
	{
	private:
		bool HandleRequest ();
		void HandleSockRecv (const boost::system::error_code & ecode, std::size_t bytes_transfered);
		void Terminate ();
		/*
		 * Close both sockets without calling Done (safe in the destructor).
		 */
		void CloseSockets () noexcept;
		void CancelTimers () noexcept;
		void AsyncSockRead ();
		static bool ExtractAddressHelper (i2p::http::URL & url, std::string & jump, bool & confirm);
		static bool VerifyAddressHelper (std::string_view jump);
		void SanitizeHTTPRequest (i2p::http::HTTPReq & req);
		void SentHTTPFailed (const boost::system::error_code & ecode);
		void ArmHeaderDeadline ();
		void HandleHeaderDeadline (const boost::system::error_code & ecode);
		void HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream);
		/* error helpers */
		void GenericProxyError (
			std::string_view title, std::string_view description, int code = HTTP_PROXY_STATUS_INTERNAL_ERROR);
		/* Trusted HTML fragment with an escaped title. */
		void SendProxyInfoHTML (
			std::string_view title, std::string_view html, int code = HTTP_PROXY_STATUS_INTERNAL_ERROR);
		void HostNotFound (std::string_view host);
		void SendProxyError (std::string_view content, int code = HTTP_PROXY_STATUS_INTERNAL_ERROR);
		/* Bounded fixed reply for the reserved `proxy.i2p` local server. */
		void SendLocalProxyReply (std::string_view path, bool isHead);
		void SendRedirect (const std::string & address);
		/* Local proxy authentication; also strips every Proxy-* header. */
		bool AuthorizeClient ();
		/* @param stale True if an expired Digest nonce allows a retry. */
		void SendProxyAuthRequired (bool stale = false);

		void ForwardToUpstreamProxy ();
		void HandleUpstreamSocksProxyConnect (const boost::system::error_code & ec);
		void HTTPConnect (std::string_view host, uint16_t port);
		void HandleHTTPConnectStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream);

		typedef std::function<void (boost::asio::ip::tcp::endpoint)> ProxyResolvedHandler;

		void HandleUpstreamProxyResolved (const boost::system::error_code & ecode,
			boost::asio::ip::tcp::resolver::results_type endpoints, ProxyResolvedHandler handler);

		void SocksProxySuccess ();
		void HandoverToUpstreamProxy ();

		/*
		 * Cancellable deadline for one upstream phase (resolve, connect or
		 * SOCKS5 handshake). The phase name is a fixed internal label, never
		 * client input, and never contains a URL or a credential.
		 */
		void ArmUpstreamDeadline (std::string_view phase);
		void CancelUpstreamDeadline ();
		void HandleUpstreamDeadline ();
		/* 504 + close, shared by every upstream failure path. */
		void UpstreamTimedOut ();

		uint8_t m_recv_chunk[8192];
		std::string m_recv_buf; // from client
		std::string m_send_buf; // to upstream
		std::shared_ptr<boost::asio::ip::tcp::socket> m_sock;
		std::shared_ptr<boost::asio::ip::tcp::socket> m_proxysock;
		boost::asio::ip::tcp::resolver m_proxy_resolver;
		boost::asio::steady_timer m_HeaderTimer;
		boost::asio::steady_timer m_UpstreamTimer;
		boost::asio::steady_timer m_AuthTimer;
		std::string m_UpstreamPhase;
		/*
		 * Set once an upstream phase expired: late callbacks must not reply.
		 */
		bool m_UpstreamAbandoned = false;
		uint64_t m_UpstreamGeneration = 0;
		std::string m_Response;
		std::shared_ptr<OutproxyPool> m_Routes;
		std::optional<OutproxyPool::Ticket> m_Ticket;
		std::atomic<bool> m_RouteReported { false };
		void ReportRoute (bool success)
		{
			if (m_Ticket && !m_RouteReported.exchange (true)) m_Routes->Report (*m_Ticket, success);
		}
		bool m_Addresshelper;
		UserAgentPolicy m_UserAgents;
		const bool m_ConnectOnly, m_BrowserReuse;
		std::optional<BrowserSequence> m_Sequence;
		std::shared_ptr<i2p::client::HTTPGzipStats> m_Compression;
		std::string m_ConnectData;
		// Snapshot of the owner's local credential at accept time. Later
		// configuration changes apply to new connections only.
		ProxyBasicAuth m_Auth;
		ProxyAuthScheme m_AuthScheme = ProxyAuthScheme::None;
		std::shared_ptr<ProxyDigestAuth> m_DigestAuth;
		std::string m_AuthRealm = std::string (HTTP_PROXY_AUTH_REALM);
		std::uint32_t m_AuthFailureDelayMs = 0;
		i2p::http::URL m_ProxyURL;
		i2p::http::URL m_RequestURL;
		/* Validated destination of the current request. */
		ProxyRequestTarget m_Target;
		int m_req_len = 0;
		i2p::http::URL m_ClientRequestURL;
		i2p::http::HTTPReq m_ClientRequest;
		i2p::http::HTTPRes m_ClientResponse;
		std::stringstream m_ClientRequestBuffer;

	public:
		HTTPReqHandler (std::shared_ptr<i2p::client::I2PService> parent,
			std::shared_ptr<boost::asio::ip::tcp::socket> sock, std::optional<BrowserSequence> sequence = std::nullopt)
			: I2PServiceHandler (parent)
			, m_sock (sock)
			, m_proxysock (std::make_shared<boost::asio::ip::tcp::socket> (parent->GetService ()))
			, m_proxy_resolver (parent->GetService ())
			, m_HeaderTimer (parent->GetService ())
			, m_UpstreamTimer (parent->GetService ())
			, m_AuthTimer (parent->GetService ())
			, m_Addresshelper (std::static_pointer_cast<HTTPProxy> (parent)->GetHelperSupport ())
			, m_UserAgents (std::static_pointer_cast<HTTPProxy> (parent)->UserAgents ())
			, m_ConnectOnly (std::static_pointer_cast<HTTPProxy> (parent)->IsConnectOnly ())
			, m_BrowserReuse (std::static_pointer_cast<HTTPProxy> (parent)->BrowserReuse ())
			, m_Sequence (std::move (sequence))
			, m_Auth (std::static_pointer_cast<HTTPProxy> (parent)->GetBasicAuth ())
			, m_AuthScheme (std::static_pointer_cast<HTTPProxy> (parent)->GetAuthScheme ())
			, m_DigestAuth (std::static_pointer_cast<HTTPProxy> (parent)->GetDigestAuth ())
			, m_AuthRealm (std::static_pointer_cast<HTTPProxy> (parent)->GetAuthRealm ())
			, m_AuthFailureDelayMs (std::static_pointer_cast<HTTPProxy> (parent)->GetAuthFailureDelayMs ())
		{
		}
		// A handler can time out and be destroyed by the owner. Done() must
		// not be called here because shared_from_this() is invalid once the
		// last reference is gone; closing the sockets is still required.
		~HTTPReqHandler ()
		{
			CleanseString (m_ProxyURL.user);
			CleanseString (m_ProxyURL.pass);
			CleanseString (m_RequestURL.user);
			CleanseString (m_RequestURL.pass);
			CleanseString (m_ClientRequestURL.user);
			CleanseString (m_ClientRequestURL.pass);
			CleanseString (m_ConnectData);
			CleanseString (m_Auth.password);
			CleanseString (m_recv_buf);
			CleanseString (m_send_buf);
			for (auto & field : m_ClientRequest.headers)
				if (boost::iequals (field.first, "Authorization") || boost::iequals (field.first, "Proxy-Authorization")
					|| boost::iequals (field.first, "Cookie"))
					CleanseString (field.second);
			CancelTimers ();
			CloseSockets ();
		}
		void Handle ()
		{
			ArmHeaderDeadline ();
			AsyncSockRead ();
		} /* overload */
	};

	void HTTPReqHandler::ArmHeaderDeadline ()
	{
		auto weak = weak_from_this ();
		m_HeaderTimer.expires_after (std::chrono::seconds (HTTP_PROXY_HEADER_TIMEOUT));
		m_HeaderTimer.async_wait (
			[weak] (const boost::system::error_code & ecode)
			{
				if (ecode) return;
				auto self = weak.lock ();
				if (!self) return;
				self->HandleHeaderDeadline (boost::system::error_code ());
			});
	}

	void HTTPReqHandler::HandleHeaderDeadline (const boost::system::error_code &)
	{
		if (Kill ()) return;
		LogPrint (eLogWarning, "HTTPProxy: request header was not completed in ", HTTP_PROXY_HEADER_TIMEOUT,
			" seconds, closing connection");
		CloseSockets ();
		Done (shared_from_this ());
	}

	void HTTPReqHandler::AsyncSockRead ()
	{
		LogPrint (eLogDebug, "HTTPProxy: Async sock read");
		if (!m_sock)
		{
			LogPrint (eLogError, "HTTPProxy: No socket for read");
			return;
		}
		m_sock->async_read_some (boost::asio::buffer (m_recv_chunk, sizeof (m_recv_chunk)),
			std::bind (
				&HTTPReqHandler::HandleSockRecv, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
	}

	void HTTPReqHandler::CloseSockets () noexcept
	{
		// Move the references out first so an exception from logging or from
		// a socket operation cannot leave a half-closed member behind. The
		// remaining shared_ptr destructors close the descriptors.
		auto sock = std::move (m_sock);
		auto proxysock = std::move (m_proxysock);
		try
		{
			if (sock)
			{
				LogPrint (eLogDebug, "HTTPProxy: Close sock");
				boost::system::error_code ec;
				sock->close (ec);
			}
			if (proxysock)
			{
				LogPrint (eLogDebug, "HTTPProxy: Close proxysock");
				boost::system::error_code ec;
				proxysock->close (ec);
			}
		}
		catch (...)
		{
			// Closing is best-effort; the destructor must not throw.
		}
	}

	void HTTPReqHandler::CancelTimers () noexcept
	{
		// Fence an already queued upstream deadline before cancellation.
		++m_UpstreamGeneration;
		try
		{
			m_HeaderTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
		try
		{
			m_UpstreamTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
		try
		{
			m_AuthTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
	}

	void HTTPReqHandler::Terminate ()
	{
		CancelTimers ();
		// Idempotent: Kill() may already have been called by another
		// callback, in which case the owner's reference was already released
		// (or the owner is clearing its handler set). Sockets are always
		// closed.
		const bool alreadyDead = Kill ();
		CloseSockets ();
		if (!alreadyDead) Done (shared_from_this ());
	}

	void HTTPReqHandler::GenericProxyError (std::string_view title, std::string_view description, int code)
	{
		if (code == HTTP_PROXY_STATUS_BAD_GATEWAY || code == HTTP_PROXY_STATUS_GATEWAY_TIMEOUT) ReportRoute (false);
		// Both arguments are plain text: every untrusted value must already
		// be escaped by the caller, and the escaping happens here as well so
		// a future call site cannot interpolate markup.
		std::stringstream ss;
		ss << "<h1>" << EscapeHTML (tr ("Proxy error")) << ": " << EscapeHTML (title) << "</h1>\r\n";
		ss << "<p>" << EscapeHTML (description) << "</p>\r\n";
		SendProxyError (ss.str (), code);
	}

	void HTTPReqHandler::SendProxyInfoHTML (std::string_view title, std::string_view html, int code)
	{
		// The fragment is built only from escaped values and fixed markup.
		std::stringstream ss;
		ss << "<h1>" << EscapeHTML (tr ("Proxy info")) << ": " << EscapeHTML (title) << "</h1>\r\n";
		ss << html;
		SendProxyError (ss.str (), code);
	}

	void HTTPReqHandler::HostNotFound (std::string_view host)
	{
		const int status = HTTPProxyHostNotFoundStatus (host);
		const std::string escapedHost = EscapeHTML (host);
		std::stringstream ss;
		ss << "<h1>" << EscapeHTML (tr ("Proxy error: Host not found")) << "</h1>\r\n"
		   << "<p>" << EscapeHTML (tr ("Remote host not found in router's addressbook")) << "</p>\r\n";
		if (status == HTTP_PROXY_STATUS_BAD_GATEWAY)
		{
			ss << "<p>" << EscapeHTML (tr ("You may try to find this host on jump services below")) << ":</p>\r\n";
			ss << "<ul>\r\n";
			for (const auto & jump : jumporder)
			{
				auto js = jumpservices.find (jump);
				if (js != jumpservices.end ())
					ss << "  <li><a href=\"" << js->second << escapedHost << "\">" << js->first << "</a></li>\r\n";
			}
			ss << "</ul>\r\n";
		}
		// Ordinary names answer 502 (dnfh); a canonical base32 destination
		// answers 504 (nols) and a malformed b32 label 400 (b32).
		SendProxyError (ss.str (), status);
	}

	void HTTPReqHandler::SendProxyError (std::string_view content, int code)
	{
		if (!m_sock)
		{
			Terminate ();
			return;
		}
		i2p::http::HTTPRes res;
		res.code = static_cast<uint16_t> (code);
		// HTTPCodeToStatus maps 503 to "Not Implemented" in HTTP.cpp; use
		// the correct reason phrase for the proxy's no-outproxy page.
		if (code == HTTP_PROXY_STATUS_SERVICE_UNAVAILABLE) res.status = "Service Unavailable";
		res.add_header ("Content-Type", "text/html; charset=UTF-8");
		res.add_header ("Connection", "close");
		std::stringstream ss;
		ss << "<html>\r\n"
		   << pageHead << "<body>" << content << "</body>\r\n"
		   << "</html>\r\n";
		res.body = ss.str ();
		m_Response = res.to_string ();
		boost::asio::async_write (*m_sock, boost::asio::buffer (m_Response), boost::asio::transfer_all (),
			std::bind (&HTTPReqHandler::SentHTTPFailed, shared_from_this (), std::placeholders::_1));
	}

	void HTTPReqHandler::SendLocalProxyReply (std::string_view path, bool isHead)
	{
		if (!m_sock)
		{
			Terminate ();
			return;
		}
		const ProxyLocalResponse reply = ClassifyLocalProxyRequest (path);
		i2p::http::HTTPRes res;
		res.code = static_cast<uint16_t> (reply.code);
		res.status.assign (reply.reason);
		res.add_header ("Content-Type", std::string (reply.contentType));
		res.add_header ("Connection", "close");
		if (reply.cacheable) res.add_header ("Cache-Control", "max-age=86400");
		if (isHead)
		{
			res.add_header ("Content-Length", std::to_string (reply.body.size ()));
			res.body.clear ();
		}
		else
			res.body.assign (reply.body);
		m_Response = res.to_string ();
		boost::asio::async_write (*m_sock, boost::asio::buffer (m_Response), boost::asio::transfer_all (),
			std::bind (&HTTPReqHandler::SentHTTPFailed, shared_from_this (), std::placeholders::_1));
	}

	void HTTPReqHandler::SendRedirect (const std::string & address)
	{
		if (!m_sock)
		{
			Terminate ();
			return;
		}
		// A header value must never carry a line break or another control
		// byte. The address comes from the parsed request, so this is
		// defence in depth only.
		const bool unsafe = address.size () > HTTP_PROXY_MAX_HEADER_SIZE
			|| std::ranges::any_of (address, [] (unsigned char ch) { return ch < 0x20 || ch == 0x7f; });
		if (unsafe)
		{
			GenericProxyError (tr ("Invalid request"), tr ("Invalid request URI"), HTTP_PROXY_STATUS_BAD_REQUEST);
			return;
		}
		i2p::http::HTTPRes res;
		res.code = 302;
		res.add_header ("Location", address);
		res.add_header ("Connection", "close");
		m_Response = res.to_string ();
		boost::asio::async_write (*m_sock, boost::asio::buffer (m_Response), boost::asio::transfer_all (),
			std::bind (&HTTPReqHandler::SentHTTPFailed, shared_from_this (), std::placeholders::_1));
	}

	void HTTPReqHandler::SendProxyAuthRequired (bool stale)
	{
		if (!m_sock)
		{
			Terminate ();
			return;
		}
		// Fixed-size page with a bounded header block: no client input is
		// echoed, so the response size cannot depend on the request. A Digest
		// challenge carries a fresh nonce; when the CSPRNG is unavailable the
		// proxy refuses rather than advertising an unverifiable nonce.
		if (m_AuthScheme == ProxyAuthScheme::Digest)
		{
			std::string nonce, opaque;
			if (!m_DigestAuth
				|| !m_DigestAuth->NewChallenge (
					static_cast<std::int64_t> (i2p::util::GetMillisecondsSinceEpoch ()), nonce, opaque))
			{
				GenericProxyError (tr ("Internal error"), tr ("The proxy cannot issue an authentication challenge"),
					HTTP_PROXY_STATUS_INTERNAL_ERROR);
				return;
			}
			m_Response
				= HTTPProxyDigestChallengeResponse (m_AuthRealm, nonce, opaque, stale, m_DigestAuth->UsesAccounts ());
		}
		else
			m_Response = HTTPProxyAuthChallengeResponse (m_AuthRealm);
		boost::asio::async_write (*m_sock, boost::asio::buffer (m_Response), boost::asio::transfer_all (),
			std::bind (&HTTPReqHandler::SentHTTPFailed, shared_from_this (), std::placeholders::_1));
	}

	bool HTTPReqHandler::AuthorizeClient ()
	{
		if (m_AuthScheme == ProxyAuthScheme::None)
		{
			// Always strip: no later branch, including CONNECT, the outproxy
			// path or an addresshelper form, can forward a credential.
			HTTPProxyStripCredentials (m_ClientRequest);
			return true;
		}

		const std::size_t occurrences = m_ClientRequest.GetNumHeaders ("Proxy-Authorization");
		std::string provided = occurrences == 1 ? m_ClientRequest.GetHeader ("Proxy-Authorization") : std::string ();
		HTTPProxyStripCredentials (m_ClientRequest);

		bool rejected = false;
		bool stale = false;
		std::string_view reason = "unknown";
		if (m_AuthScheme == ProxyAuthScheme::Digest)
		{
			if (!m_DigestAuth || !m_DigestAuth->HasUsableCredentials ())
			{
				CleanseString (provided);
				// An enabled but unusable configuration denies every request
				// instead of falling back to an unauthenticated proxy.
				LogPrint (eLogCritical, "HTTPProxy: Digest authentication is enabled without usable credentials");
				SendProxyAuthRequired ();
				return false;
			}
			ProxyDigestResult result = ProxyDigestResult::Missing;
			if (occurrences == 0)
				result = ProxyDigestResult::Missing;
			else if (occurrences > 1)
				result = ProxyDigestResult::Duplicate;
			else
				result = m_DigestAuth->Verify (provided, m_ClientRequest.method,
					static_cast<std::int64_t> (i2p::util::GetMillisecondsSinceEpoch ()), m_ClientRequest.uri);
			CleanseString (provided);
			if (ProxyDigestAllowed (result)) return true;
			rejected = true;
			stale = ProxyDigestStale (result);
			reason = ProxyDigestResultName (result);
		}
		else
		{
			const ProxyAuthResult result = m_DigestAuth && m_DigestAuth->UsesAccounts ()
				? m_DigestAuth->VerifyBasicAccount (provided, occurrences)
				: m_Auth.Verify (provided, occurrences);
			CleanseString (provided);
			if (ProxyAuthAllowed (result)) return true;
			rejected = true;
			reason = ProxyAuthResultName (result);
		}

		if (rejected)
		{
			// Log only the stable reason: never the scheme payload, the
			// username, the password, the nonce, the nonce count or the digest
			// response, and never the raw header value.
			LogPrint (eLogWarning, "HTTPProxy: Local authentication rejected request (", reason, ")");
			if (m_AuthFailureDelayMs == 0 || stale)
			{
				SendProxyAuthRequired (stale);
				return false;
			}
			// A configured failure delay is applied as a timer so the service
			// thread keeps serving other connections; it is not a sleep.
			auto weak = weak_from_this ();
			m_AuthTimer.expires_after (std::chrono::milliseconds (m_AuthFailureDelayMs));
			m_AuthTimer.async_wait (
				[weak] (const boost::system::error_code & ecode)
				{
					if (ecode) return;
					auto self = weak.lock ();
					if (!self) return;
					self->SendProxyAuthRequired (false);
				});
		}
		return false;
	}

	bool IsValidAddressHelperValue (std::string_view jump)
	{
		if (jump.empty () || jump.size () > i2p::client::MAX_DESTINATION_BASE64_LENGTH) return false;
		for (const char ch : jump)
			if (static_cast<unsigned char> (ch) <= 0x20 || static_cast<unsigned char> (ch) == 0x7f) return false;
		constexpr std::string_view suffix = ".b32.i2p";
		if (jump.ends_with (suffix))
		{
			const auto label = jump.substr (0, jump.size () - suffix.size ());
			if (label.size () != 52) return false;
			i2p::data::IdentHash hash;
			return hash.FromBase32 (label) == hash.len && hash.ToBase32 () == label && !hash.IsZero ();
		}
		if (jump.find (".b32.i2p") != std::string_view::npos) return false;
		if (jump.size () < i2p::client::MIN_DESTINATION_BASE64_LENGTH
			|| jump.size () > i2p::client::MAX_DESTINATION_BASE64_LENGTH)
			return false;
		i2p::data::IdentityEx identity;
		return identity.FromBase64 (jump) != 0;
	}

	bool ExtractAddressHelperParameter (std::string & query, std::string & jump, bool & confirm)
	{
		confirm = false;
		jump.clear ();
		if (query.empty ()) return false;

		auto keyMatches = [] (std::string_view raw, std::string_view expected)
		{
			if (raw == expected) return true;
			if (raw.size () > expected.size () * 3 || raw.find ('%') == std::string_view::npos) return false;
			const auto decoded = i2p::http::UrlDecode (raw);
			return std::string_view (decoded) == expected;
		};
		auto forEachSegment = [&query] (auto && visitor)
		{
			const std::string_view view (query);
			std::size_t start = 0;
			while (true)
			{
				const auto end = view.find ('&', start);
				const auto segment
					= view.substr (start, end == std::string_view::npos ? std::string_view::npos : end - start);
				visitor (segment);
				if (end == std::string_view::npos) break;
				start = end + 1;
			}
		};

		bool found = false, duplicate = false, update = false, malformed = false;
		forEachSegment (
			[&] (std::string_view segment)
			{
				const auto equal = segment.find ('=');
				const auto key = segment.substr (0, equal == std::string_view::npos ? segment.size () : equal);
				if (keyMatches (key, "i2paddresshelper"))
				{
					if (found)
					{
						duplicate = true;
						return;
					}
					found = true;
					const auto value
						= equal == std::string_view::npos ? std::string_view { } : segment.substr (equal + 1);
					if (value.size () > 4096)
					{
						malformed = true;
						return;
					}
					jump = i2p::http::UrlDecode (value);
				}
				else if (keyMatches (key, "update") && equal != std::string_view::npos)
				{
					if (segment.size () - equal - 1 <= 16
						&& i2p::http::UrlDecode (segment.substr (equal + 1)) == "true")
						update = true;
				}
			});

		if (!found) return false;
		if (duplicate || malformed || !IsValidAddressHelperValue (jump))
		{
			// Never log the helper operand itself: it is untrusted and
			// may carry control bytes or a very large payload.
			LogPrint (eLogWarning, "HTTPProxy: Malformed addresshelper query parameter rejected");
			jump.clear ();
			confirm = false;
			return false;
		}

		std::string rebuilt;
		rebuilt.reserve (query.size ());
		bool first = true;
		forEachSegment (
			[&] (std::string_view segment)
			{
				const auto equal = segment.find ('=');
				const auto key = segment.substr (0, equal == std::string_view::npos ? segment.size () : equal);
				bool drop = keyMatches (key, "i2paddresshelper");
				if (!drop && keyMatches (key, "update") && equal != std::string_view::npos)
				{
					drop = segment.size () - equal - 1 <= 16
						&& i2p::http::UrlDecode (segment.substr (equal + 1)) == "true";
				}
				if (drop) return;
				if (!first) rebuilt.push_back ('&');
				first = false;
				rebuilt.append (segment);
			});
		query.swap (rebuilt);
		confirm = update;
		return true;
	}

	bool HTTPReqHandler::ExtractAddressHelper (i2p::http::URL & url, std::string & jump, bool & confirm)
	{
		if (!ExtractAddressHelperParameter (url.query, jump, confirm)) return false;
		if (url.query.empty ()) url.hasquery = false;
		return true;
	}

	bool HTTPReqHandler::VerifyAddressHelper (std::string_view jump)
	{
		return IsValidAddressHelperValue (jump);
	}

	// Request hygiene for anything forwarded to a destination. The order
	// is load-bearing: 1. the websocket-upgrade decision is taken from the
	// *original* Connection value, because hop-by-hop stripping would
	// remove it; 2. hop-by-hop headers, proxy-only headers and the
	// X-Forwarded-* family are removed in both directions (a destination
	// must not learn a client's address, and a client must not attribute a
	// request to one); 3. an NTLM Authorization value is dropped, because
	// NTLM authenticates the upstream *connection* and would bind the
	// destination connection to the proxy identity; 4. either the upgrade
	// is restored as `Connection: Upgrade` or the connection is forced to
	// `close`. Nothing here logs a header value, and no header that
	// carries a credential is copied into an error page.
	void HTTPReqHandler::SanitizeHTTPRequest (i2p::http::HTTPReq & req)
	{
		/* drop common headers */
		req.RemoveHeader ("Via");
		req.RemoveHeader ("From");
		req.RemoveHeader ("Forwarded");
		req.RemoveHeader ("DNT"); // Useless DoNotTrack flag
		req.RemoveHeader ("Accept", "Accept-Encoding"); // Accept*, but Accept-Encoding
		req.RemoveHeader ("X-Accept-Encoding");
		req.headers.remove_if (
			[] (const auto & field)
			{
				return boost::iequals (field.first, "Accept-Encoding") && boost::icontains (field.second, "x-i2p-gzip");
			});
		/* drop proxy-disclosing headers */
		req.RemoveHeader ("X-Forwarded");
		req.RemoveHeader ("Proxy-"); // Proxy-*
		req.RemoveHeader ("Proxy"); // bare httpoxy request header

		/*
		 * Hop-by-hop headers and the X-Forwarded-* and *-IP families are
		 * never forwarded. The websocket upgrade decision is taken first
		 * because a legitimate `Connection: Upgrade` must survive in a
		 * normalised form.
		 */
		const std::string connection = req.GetHeader ("Connection");
		// RFC 7230 connection options are case-insensitive tokens; a
		// mixed-case `uPgRaDe` is the same option as `Upgrade`.
		const bool preserveUpgrade = i2p::client::HasConnectionUpgradeToken (connection);
		StripHopByHopHeaders (req);

		// NTLM authenticates the upstream connection, not the request, so a
		// forwarded value would bind the destination connection to us.
		if (IsNTLMAuthorizationValue (req.GetHeader ("Authorization"))) req.RemoveHeader ("Authorization");

		/*
		 * i2pd PR #1816: Android Webview send this with the value set to the
		 * application ID, so we drop it, but only if it does not belong to an
		 * AJAX request (*HttpRequest, like XMLHttpRequest).
		 */
		if (req.GetHeader ("X-Requested-With") != "")
		{
			auto h = req.GetHeader ("X-Requested-With");
			auto x = h.find ("HttpRequest");
			if (x == std::string::npos) // not found
				req.RemoveHeader ("X-Requested-With");
		}

		/*
		 * according to i2p ticket #1862:
		 * leave Referer if requested URL with same schema, host and port,
		 * otherwise, drop it.
		 */
		if (req.GetHeader ("Referer") != "")
		{
			i2p::http::URL reqURL;
			reqURL.parse (req.uri);
			i2p::http::URL refURL;
			refURL.parse (req.GetHeader ("Referer"));
			if (!boost::iequals (reqURL.schema, refURL.schema) || !boost::iequals (reqURL.host, refURL.host)
				|| reqURL.port != refURL.port)
				req.RemoveHeader ("Referer");
			else
				req.UpdateHeader ("Referer", refURL.to_string (true));
		}

		/* add headers */
		/* close connection, if not Connection: (U|u)pgrade (for websocket) */
		// StripHopByHopHeaders removed every Connection line, so UpdateHeader
		// would leave the request without a Connection directive.
		if (preserveUpgrade)
			req.AddHeader ("Connection", "Upgrade");
		else
			req.AddHeader ("Connection", "close");
	}

	/*
	 * @brief Try to parse request from @a m_recv_buf
	 *   If parsing success, rebuild request and store to @a m_send_buf
	 * with remaining data tail
	 * @return true on processed request or false if more data needed
	 */
	bool HTTPReqHandler::HandleRequest ()
	{
		/*
		 * Refuse an unsupported request scheme before the full parser can
		 * turn it into a different error and before any address-book,
		 * resolver or outproxy side effect. `ftp://`, `mailto:` and every
		 * other non-HTTP scheme must be a 403, matching I2P Java
		 * `I2PTunnelHTTPClient.isSupportedAddress()`.
		 */
		if (const auto firstLine = m_recv_buf.find ("\r\n"); firstLine != std::string::npos)
		{
			const std::string_view line (m_recv_buf.data (), firstLine);
			const auto firstSpace = line.find (' ');
			const auto secondSpace
				= firstSpace == std::string_view::npos ? std::string_view::npos : line.find (' ', firstSpace + 1);
			if (firstSpace != std::string_view::npos && secondSpace != std::string_view::npos)
			{
				const auto method = line.substr (0, firstSpace);
				const auto target = line.substr (firstSpace + 1, secondSpace - firstSpace - 1);
				const auto early = ClassifyRequestTarget (method, target, { });
				if (early.error == ProxyTargetError::UnsupportedScheme)
				{
					try
					{
						m_HeaderTimer.cancel ();
					}
					catch (const boost::system::system_error &)
					{
					}
					LogPrint (eLogWarning, "HTTPProxy: Rejected a request with an unsupported scheme");
					CleanseString (m_recv_buf);
					GenericProxyError (tr ("Unsupported request"),
						tr ("Only http:// requests and HTTPS CONNECT tunnels are supported"),
						HTTP_PROXY_STATUS_FORBIDDEN);
					return true;
				}
			}
		}

		m_req_len = m_ClientRequest.parse (m_recv_buf);

		if (!m_req_len) return false; /* need more data */
		// Header complete (or rejected): the handshake deadline no longer
		// applies.
		try
		{
			m_HeaderTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}

		if (m_req_len < 0)
		{
			LogPrint (eLogError, "HTTPProxy: Unable to parse request");
			GenericProxyError (
				tr ("Invalid request"), tr ("Proxy unable to parse your request"), HTTP_PROXY_STATUS_BAD_REQUEST);
			return true; /* parse error */
		}

		// The incremental buffer cap is enforced before appending, but keep a
		// second bound on the parsed header length so a future change to the
		// read path cannot feed an oversized header to the request parser.
		if (static_cast<size_t> (m_req_len) > HTTP_PROXY_MAX_HEADER_SIZE)
		{
			LogPrint (eLogWarning, "HTTPProxy: Request header exceeds ", HTTP_PROXY_MAX_HEADER_SIZE, " bytes");
			CleanseString (m_recv_buf);
			GenericProxyError (
				tr ("Request too large"), tr ("HTTP request header is too large"), HTTP_PROXY_STATUS_HEADER_TOO_LARGE);
			return true;
		}

		// Local authentication runs before any address-book mutation,
		// redirect or stream creation. It also rewrites the parsed request so
		// the local credential is gone whatever happens below.
		bool publicGet = m_ClientRequest.method == "GET" && !m_Sequence && m_AuthScheme == ProxyAuthScheme::None
			&& m_ClientRequest.uri.find_first_of ("?#@") == std::string::npos
			&& m_recv_buf.size () == static_cast<size_t> (m_req_len);
		for (const auto & [name, value] : m_ClientRequest.headers)
		{
			if (i2p::client::HTTPGzipOffer::Sensitive (name) || boost::iequals (name, "Cache-Control")
				|| boost::iequals (name, "X-Accept-Encoding"))
				publicGet = false;
			if (boost::iequals (name, "Accept-Encoding")
				&& (boost::icontains (value, "identity") || value.find ('*') != std::string::npos
					|| boost::icontains (value, "x-i2p-gzip")))
				publicGet = false;
		}
		if (!AuthorizeClient ()) return true;

		// Even a valid destination reveals browsing history. Keep identifiers,
		// request text and address-helper values out of the diagnostic ring.
		ProxyRequestTarget requestTarget = ClassifyRequestTarget (
			m_ClientRequest.method, m_ClientRequest.uri, m_ClientRequest.GetHeader ("Host"), m_ConnectOnly);
		if (m_ClientRequest.GetNumHeaders ("Host") > 1
			|| (m_ConnectOnly
				&& (m_ClientRequest.GetNumHeaders ("Transfer-Encoding")
					|| m_ClientRequest.GetNumHeaders ("Content-Length") || m_ClientRequest.GetNumHeaders ("Expect")
					|| m_ClientRequest.GetNumHeaders ("Upgrade"))))
			requestTarget.error = ProxyTargetError::Malformed;
		if (!requestTarget.IsValid ())
		{
			LogPrint (eLogWarning, "HTTPProxy: Rejected request, code ", static_cast<int> (requestTarget.error));
			CleanseString (m_recv_buf);
			if (requestTarget.error == ProxyTargetError::UnsupportedScheme)
				GenericProxyError (tr ("Unsupported request"),
					tr ("Only http:// requests and HTTPS CONNECT tunnels are supported"), HTTP_PROXY_STATUS_FORBIDDEN);
			else
				GenericProxyError (tr ("Invalid request"), tr ("Invalid request URI"), HTTP_PROXY_STATUS_BAD_REQUEST);
			return true;
		}
		// `proxy.i2p` is a reserved local server, never a destination: answer
		// it before any address-book lookup, helper extraction, outproxy
		// selection or browser-reuse state. CONNECT is not a local HTTP
		// request and is refused instead of opening a tunnel to the name.
		if (IsLocalProxyHost (requestTarget.host))
		{
			if (requestTarget.useConnect || m_ConnectOnly)
			{
				GenericProxyError (tr ("Unsupported request"),
					tr ("Only http:// requests and HTTPS CONNECT tunnels are supported"), HTTP_PROXY_STATUS_FORBIDDEN);
				return true;
			}
			SendLocalProxyReply (requestTarget.path, m_ClientRequest.method == "HEAD");
			return true;
		}
		if (m_Sequence
			&& (!m_BrowserReuse || requestTarget.host != m_Sequence->host || requestTarget.port != m_Sequence->port
				|| m_ClientRequest.method != "GET"))
		{
			Terminate ();
			return true;
		}
		m_Target = requestTarget;

		m_RequestURL = i2p::http::URL { };
		if (!m_RequestURL.parse (m_ClientRequest.uri))
		{
			GenericProxyError (tr ("Invalid request"), tr ("Invalid request URI"), HTTP_PROXY_STATUS_BAD_REQUEST);
			return true;
		}
		// Userinfo and fragments are local browser data and are never
		// echoed in a generated page, a redirect or a forwarded target.
		CleanseString (m_RequestURL.user);
		CleanseString (m_RequestURL.pass);
		m_RequestURL.user.clear ();
		m_RequestURL.pass.clear ();
		m_RequestURL.frag.clear ();
		if (requestTarget.absolute && m_RequestURL.schema.empty ()) m_RequestURL.schema = "http";
		if (requestTarget.useConnect)
			m_ClientRequest.uri = requestTarget.host.find (':') != std::string::npos
				? "[" + requestTarget.host + "]:" + std::to_string (requestTarget.port)
				: requestTarget.host + ":" + std::to_string (requestTarget.port);
		else
			m_ClientRequest.uri = m_RequestURL.to_string ();
		bool m_Confirm;

		std::string jump;
		if (i2p::client::IsI2PHost (m_RequestURL.host) && ExtractAddressHelper (m_RequestURL, jump, m_Confirm))
		{
			if (m_Sequence || !m_Addresshelper || !i2p::client::context.GetAddressBook ().IsEnabled ())
			{
				LogPrint (eLogWarning, "HTTPProxy: Addresshelper request rejected");
				GenericProxyError (
					tr ("Invalid request"), tr ("Addresshelper is not supported"), HTTP_PROXY_STATUS_BAD_REQUEST);
				return true;
			}

			if (m_RequestURL.host.empty ())
			{
				// The helper rewrites the host of an absolute URL. A relative
				// target has no host to bind the destination to, so never let
				// it reach the address book with an empty name.
				LogPrint (eLogWarning, "HTTPProxy: Addresshelper request without a destination host rejected");
				GenericProxyError (
					tr ("Invalid request"), tr ("Addresshelper is not supported"), HTTP_PROXY_STATUS_BAD_REQUEST);
				return true;
			}

			if (i2p::client::context.GetAddressBook ().RecordExists (m_RequestURL.host, jump))
			{
				std::string full_url = m_RequestURL.to_string ();
				SendRedirect (full_url);
				return true;
			}
			else if (!i2p::client::context.GetAddressBook ().FindAddress (m_RequestURL.host) || m_Confirm)
			{
				const std::string referer_raw = m_ClientRequest.GetHeader ("Referer");
				i2p::http::URL referer_url;
				if (!referer_raw.empty ())
				{
					referer_url.parse (referer_raw);
				}
				if (m_RequestURL.host != referer_url.host)
				{
					const std::string escapedHost = EscapeHTML (m_RequestURL.host);
					const std::string escapedJump = EscapeHTML (jump);
					if (m_Confirm) // Attempt to forced overwriting by link with "&update=true" from harmful URL
					{
						LogPrint (eLogWarning, "HTTPProxy: Address helper update requires local confirmation");
						std::string full_url = EscapeHTML (m_RequestURL.to_string ());
						std::stringstream ss;
						ss << tr (
							"Host %s is <span class=\"warning\">already in router's addressbook</span>. <b>Be careful: "
							"source of this URL may be harmful!</b> Click here to update record: <a "
							"href=\"%s%s%s&update=true\">Continue</a>.",
							escapedHost.c_str (), full_url.c_str (),
							(full_url.find ('?') != std::string::npos ? "&amp;i2paddresshelper="
																	  : "?i2paddresshelper="),
							escapedJump.c_str ());
						SendProxyInfoHTML (tr ("Addresshelper forced update rejected"), ss.str ());
					}
					else // Preventing unauthorized additions to the address book
					{
						LogPrint (eLogDebug, "HTTPProxy: Requesting address helper confirmation");
						std::string full_url = EscapeHTML (m_RequestURL.to_string ());
						std::stringstream ss;
						ss << tr ("To add host <b>%s</b> in router's addressbook, click here: <a "
								  "href=\"%s%s%s\">Continue</a>.",
							escapedHost.c_str (), full_url.c_str (),
							(full_url.find ('?') != std::string::npos ? "&amp;i2paddresshelper="
																	  : "?i2paddresshelper="),
							escapedJump.c_str ());
						SendProxyInfoHTML (tr ("Addresshelper request"), ss.str ());
					}
					return true; /* request processed */
				}

				auto & book = i2p::client::context.GetAddressBook ();
				if (!book.InsertAddress (m_RequestURL.host, jump, m_Confirm))
				{
					GenericProxyError (
						tr ("Invalid request"), tr ("Addresshelper is not supported"), HTTP_PROXY_STATUS_BAD_REQUEST);
					return true;
				}
				LogPrint (eLogInfo, "HTTPProxy: Address helper binding confirmed");
				std::string full_url = EscapeHTML (m_RequestURL.to_string ());
				std::stringstream ss;
				ss << tr ("Host %s added to router's addressbook from helper. Click here to proceed: <a "
						  "href=\"%s\">Continue</a>.",
					EscapeHTML (m_RequestURL.host).c_str (), full_url.c_str ());
				SendProxyInfoHTML (tr ("Addresshelper adding"), ss.str ());
				return true; /* request processed */
			}
			else
			{
				std::string full_url = EscapeHTML (m_RequestURL.to_string ());
				std::stringstream ss;
				ss << tr (
					"Host %s is <span class=\"warning\">already in router's addressbook</span>. Click here to update "
					"record: <a href=\"%s%s%s&update=true\">Continue</a>.",
					EscapeHTML (m_RequestURL.host).c_str (), full_url.c_str (),
					(full_url.find ('?') != std::string::npos ? "&amp;i2paddresshelper=" : "?i2paddresshelper="),
					EscapeHTML (jump).c_str ());
				SendProxyInfoHTML (tr ("Addresshelper update"), ss.str ());
				return true; /* request processed */
			}
		}

		// The classifier already resolved the authority (including an IPv6
		// CONNECT target and the origin-form default port), so no branch
		// below can act on an unvalidated host.
		const std::string dest_host = requestTarget.host;
		const uint16_t dest_port = requestTarget.port;
		const bool useConnect = requestTarget.useConnect;
		const auto connection = m_ClientRequest.GetHeader ("Connection");
		const bool eligible = m_BrowserReuse && m_ClientRequest.method == "GET" && m_ClientRequest.version == "HTTP/1.1"
			&& i2p::client::IsI2PHost (dest_host) && !m_ClientRequest.GetNumHeaders ("Upgrade")
			&& !i2p::client::HasConnectionUpgradeToken (connection)
			&& (connection.empty () || boost::iequals (connection, "keep-alive"));
		if (m_Sequence && !eligible)
		{
			Terminate ();
			return true;
		}
		if (eligible)
		{
			const auto host = m_ClientRequest.GetHeader ("Host");
			const auto expected = dest_host + ":" + std::to_string (dest_port);
			if (m_ClientRequest.GetNumHeaders ("Host") != 1
				|| (!boost::iequals (host, expected) && !(dest_port == 80 && boost::iequals (host, dest_host)))
				|| m_ClientRequest.GetNumHeaders ("Connection") > 1 || m_ClientRequest.GetNumHeaders ("Expect")
				|| m_ClientRequest.GetNumHeaders ("Transfer-Encoding")
				|| m_ClientRequest.GetNumHeaders ("Content-Length")
				|| m_recv_buf.size () != static_cast<size_t> (m_req_len))
			{
				Terminate ();
				return true;
			}
			if (!m_Sequence) m_Sequence.emplace ();
		}
		std::shared_ptr<const i2p::client::Address> bound;
		if (!m_UserAgents.Apply (m_ClientRequest, i2p::client::IsI2PHost (dest_host)))
		{
			Terminate ();
			return true;
		}
		SanitizeHTTPRequest (m_ClientRequest);
		if (!useConnect)
		{
			/* Set Host for an absolute URL sent to the upstream. */
			if (requestTarget.absolute)
			{
				std::string h (dest_host);
				if (dest_port != 80) h += ":" + std::to_string (dest_port);
				m_ClientRequest.UpdateHeader ("Host", h);
			}
		}
		/* Never send loopback or private clearnet targets to an outproxy. */
		if (!i2p::client::IsI2PHost (dest_host))
		{
			if (IsBlockedClearnetTarget (dest_host))
			{
				GenericProxyError (tr ("Blocked target"), tr ("Loopback and private clearnet targets are not allowed"),
					HTTP_PROXY_STATUS_FORBIDDEN);
				return true;
			}
			// Java rejects a bare clearnet label (NODOTS, NOI2P) without
			// asking any resolver. Require a dotted name or IPv6 literal.
			if (!IsRoutableClearnetHost (dest_host))
			{
				LogPrint (eLogWarning, "HTTPProxy: Rejected a single-label clearnet target");
				GenericProxyError (tr ("Invalid request"), tr ("Invalid request URI"), HTTP_PROXY_STATUS_FORBIDDEN);
				return true;
			}
		}
		/* Resolve the host only through the I2P network. */
		if (i2p::client::IsI2PHost (dest_host))
		{
			auto addr = i2p::client::context.GetAddressBook ().GetAddress (dest_host);
			if (addr)
			{
				if (m_Sequence)
				{
					const auto label = addr->ToBase32 ();
					if (!m_Sequence->Admit (requestTarget, label, m_recv_buf.size ()))
					{
						Terminate ();
						return true;
					}
					bound = addr;
				}
				if (!i2p::client::HasSuffixIgnoreCase (dest_host, ".b32.i2p"))
				{
					auto b32Host = addr->ToBase32 ();
					if (!b32Host.empty ())
					{
						b32Host += ".b32.i2p";
						const uint16_t hostPort
							= m_RequestURL.port ? m_RequestURL.port : (dest_port == 80 ? uint16_t { 0 } : dest_port);
						if (hostPort) b32Host += ":" + std::to_string (hostPort);
						m_ClientRequest.UpdateHeader ("Host", b32Host); // replace our name to .b32.i2p address
					}
					else
					{
						// invalid address
						HostNotFound (dest_host);
						return true;
					}
				}
			}
			else
			{
				HostNotFound (dest_host);
				return true; /* request processed */
			}
		}
		else
		{
			if (auto owner = GetOwner ())
			{
				m_Routes = std::static_pointer_cast<HTTPProxy> (owner)->Routes (useConnect);
				m_Ticket = m_Routes->Select (dest_host, dest_port, m_ProxyURL);
			}
			if (m_Ticket)
			{
				LogPrint (eLogDebug, "HTTPProxy: Using configured outproxy");
				ForwardToUpstreamProxy ();
			}
			else
			{
				LogPrint (eLogWarning, "HTTPProxy: No available outproxy");
				GenericProxyError (
					tr ("Outproxy failure"), tr ("Bad outproxy settings"), HTTP_PROXY_STATUS_SERVICE_UNAVAILABLE);
			}
			return true;
		}
		if (useConnect)
		{
			// A coalesced TLS ClientHello belongs to the tunnel.
			m_ConnectData = m_recv_buf.substr (static_cast<size_t> (m_req_len));
			HTTPConnect (dest_host, dest_port);
			return true;
		}

		/* make relative url */
		m_RequestURL.schema = "";
		m_RequestURL.host = "";
		m_ClientRequest.uri = m_RequestURL.to_string ();

		if (publicGet && !m_Sequence && !useConnect && i2p::client::IsI2PHost (dest_host)
			&& m_ClientRequest.uri.starts_with ("/") && !i2p::client::HasConnectionUpgradeToken (connection))
		{
			if (auto owner = GetOwner ())
			{
				auto stats = owner->HTTPCompression ();
				if (stats && stats->enabled.load ())
				{
					m_Compression = std::move (stats);
					m_ClientRequest.RemoveHeader ("Accept-Encoding");
					m_ClientRequest.AddHeader ("Accept-Encoding", "identity");
					m_ClientRequest.AddHeader (
						"X-Accept-Encoding", std::string (i2p::client::HTTPGzipOffer::JavaOffer));
				}
			}
		}
		/* drop original request from recv buffer */
		m_recv_buf.erase (0, m_req_len);
		/* Combine the rewritten request with the unread body bytes. */
		m_send_buf = m_ClientRequest.to_string ();
		m_send_buf.append (m_recv_buf);
		/* connect to destination */
		LogPrint (eLogDebug, "HTTPProxy: Opening upstream connection");
		auto owner = GetOwner ();
		if (!owner) return true;
		owner->UpdateLastActivityTime ();
		auto complete
			= std::bind (&HTTPReqHandler::HandleStreamRequestComplete, shared_from_this (), std::placeholders::_1);
		if (bound)
			owner->CreateStream (complete, bound, dest_port);
		else
			owner->CreateStream (complete, dest_host, dest_port);
		return true;
	}

	// Forward one sanitized request to the configured outproxy. Two shapes
	// are supported: an I2P outproxy (a destination reached through a
	// stream, with an optional locally added Proxy-Authorization) and a
	// configured upstream SOCKS proxy. The outproxy credential is
	// used only to build that header; it is never logged and never
	// forwarded as part of a URI. A non-I2P upstream is used only because
	// the operator configured it as an outproxy; an ordinary request
	// target is never resolved to a cleartext address on this path.
	void HTTPReqHandler::ForwardToUpstreamProxy ()
	{
		LogPrint (eLogDebug, "HTTPProxy: Forwarded to upstream");

		/* build http request */
		m_ClientRequestURL = m_RequestURL;
		m_ClientRequestURL.schema = "";
		m_ClientRequestURL.host = "";
		// HTTP proxies expect absolute-form; an I2P outproxy below restores
		// the original origin-form request target.
		std::string origURI = m_ClientRequest.uri;
		m_ClientRequest.uri = m_ClientRequestURL.to_string ();

		m_ClientRequest.write (m_ClientRequestBuffer);
		m_ClientRequestBuffer << m_recv_buf.substr (m_req_len);

		/* assume http if empty schema */
		if (m_ProxyURL.schema == "" || m_ProxyURL.schema == "http")
		{
			/* handle upstream http proxy */
			if (!m_ProxyURL.port) m_ProxyURL.port = 80;
			if (i2p::client::IsI2PHost (m_ProxyURL.host))
			{
				m_ClientRequest.uri = origURI;
				auto auth = i2p::http::CreateBasicAuthorizationString (m_ProxyURL.user, m_ProxyURL.pass);
				if (!auth.empty ())
				{
					/* remove existing authorization if any */
					m_ClientRequest.RemoveHeader ("Proxy-");
					/* add own http proxy authorization */
					m_ClientRequest.AddHeader ("Proxy-Authorization", auth);
				}
				CleanseString (auth);
				CleanseString (m_ProxyURL.user);
				CleanseString (m_ProxyURL.pass);
				m_send_buf = m_ClientRequest.to_string ();
				m_recv_buf.erase (0, m_req_len);
				m_send_buf.append (m_recv_buf);
				auto owner = GetOwner ();
				if (!owner)
				{
					Terminate ();
					return;
				}
				ArmUpstreamDeadline ("connect");
				owner->CreateStream (std::bind (&HTTPReqHandler::HandleStreamRequestComplete, shared_from_this (),
										 std::placeholders::_1),
					m_ProxyURL.host, m_ProxyURL.port);
			}
			else
				GenericProxyError (
					tr ("Outproxy failure"), tr ("Bad outproxy settings"), HTTP_PROXY_STATUS_BAD_GATEWAY);
		}
		else if (m_ProxyURL.schema == "socks" && !i2p::client::IsI2PHost (m_ProxyURL.host))
		{
			/* handle upstream socks proxy */
			if (!m_ProxyURL.port) m_ProxyURL.port = 9050; // default to tor default if not specified
			auto self = shared_from_this ();
			ArmUpstreamDeadline ("resolve");
			m_proxy_resolver.async_resolve (m_ProxyURL.host, std::to_string (m_ProxyURL.port),
				std::bind (&HTTPReqHandler::HandleUpstreamProxyResolved, self, std::placeholders::_1,
					std::placeholders::_2,
					[self] (boost::asio::ip::tcp::endpoint ep)
					{
						if (!self->m_proxysock) return;
						self->m_proxysock->async_connect (ep,
							std::bind (&HTTPReqHandler::HandleUpstreamSocksProxyConnect, self, std::placeholders::_1));
					}));
		}
		else
		{
			/* unknown type: report a fixed reason, never the configured URL */
			GenericProxyError (tr ("Unknown outproxy URL"), tr ("The configured outproxy scheme is not supported"),
				HTTP_PROXY_STATUS_BAD_GATEWAY);
		}
	}

	void HTTPReqHandler::ArmUpstreamDeadline (std::string_view phase)
	{
		// The phase label is a fixed internal string: it never contains a
		// URL, a credential, a query string or any client input.
		m_UpstreamPhase.assign (phase);
		auto weak = weak_from_this ();
		const auto generation = ++m_UpstreamGeneration;
		m_UpstreamTimer.expires_after (std::chrono::seconds (HTTP_PROXY_UPSTREAM_TIMEOUT));
		m_UpstreamTimer.async_wait (
			[weak, generation] (const boost::system::error_code & ecode)
			{
				if (ecode) return;
				auto self = weak.lock ();
				if (!self || generation != self->m_UpstreamGeneration) return;
				self->HandleUpstreamDeadline ();
			});
	}

	void HTTPReqHandler::CancelUpstreamDeadline ()
	{
		++m_UpstreamGeneration;
		try
		{
			m_UpstreamTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
	}

	void HTTPReqHandler::HandleUpstreamDeadline ()
	{
		if (m_UpstreamAbandoned) return;
		m_UpstreamAbandoned = true;
		// Closing the upstream socket cancels every pending resolve, connect
		// and SOCKS5 handshake operation started from this handler.
		CancelUpstreamDeadline ();
		if (m_proxysock)
		{
			boost::system::error_code ec;
			m_proxysock->close (ec);
		}
		LogPrint (eLogWarning, "HTTPProxy: upstream ", m_UpstreamPhase, " exceeded ", HTTP_PROXY_UPSTREAM_TIMEOUT,
			" seconds");
		UpstreamTimedOut ();
	}

	void HTTPReqHandler::UpstreamTimedOut ()
	{
		if (!m_sock)
		{
			Terminate ();
			return;
		}
		GenericProxyError (tr ("Upstream timeout"), tr ("The upstream proxy did not respond in time"),
			HTTP_PROXY_STATUS_GATEWAY_TIMEOUT);
	}

	void HTTPReqHandler::HandleUpstreamProxyResolved (const boost::system::error_code & ec,
		boost::asio::ip::tcp::resolver::results_type endpoints, ProxyResolvedHandler handler)
	{
		if (m_UpstreamAbandoned) return;
		if (ec)
		{
			CancelUpstreamDeadline ();
			GenericProxyError (tr ("Cannot resolve upstream proxy"), ec.message (), HTTP_PROXY_STATUS_BAD_GATEWAY);
			return;
		}
		if (endpoints.begin () == endpoints.end () || !handler)
		{
			CancelUpstreamDeadline ();
			GenericProxyError (
				tr ("Cannot resolve upstream proxy"), tr ("No address was returned"), HTTP_PROXY_STATUS_BAD_GATEWAY);
			return;
		}
		// The resolve phase finished: the same deadline now covers connect.
		ArmUpstreamDeadline ("connect");
		handler (*endpoints.begin ());
	}

	void HTTPReqHandler::HandleUpstreamSocksProxyConnect (const boost::system::error_code & ec)
	{
		if (m_UpstreamAbandoned) return;
		if (!ec)
		{
			if (!m_proxysock)
			{
				Terminate ();
				return;
			}
			if (m_Target.host.size () > 255)
			{
				CancelUpstreamDeadline ();
				// Fixed reason: echoing the host would let a request reflect
				// content into a page.
				GenericProxyError (tr ("Hostname is too long"), tr ("The destination hostname is too long"),
					HTTP_PROXY_STATUS_BAD_REQUEST);
				return;
			}
			uint16_t port = m_Target.port;
			if (!port) port = 80;
			LogPrint (eLogDebug, "HTTPProxy: Connected to SOCKS upstream");
			std::string host = m_Target.host;
			auto s = shared_from_this ();
			// The handshake has no internal deadline of its own, so the
			// handler keeps the upstream deadline armed around it.
			ArmUpstreamDeadline ("handshake");
			i2p::transport::Socks5Handshake (*m_proxysock, std::make_pair (host, port),
				[s] (const boost::system::error_code & ec)
				{
					if (s->m_UpstreamAbandoned) return;
					if (!ec)
						s->SocksProxySuccess ();
					else
					{
						s->CancelUpstreamDeadline ();
						s->GenericProxyError (tr ("SOCKS proxy error"), ec.message (), HTTP_PROXY_STATUS_BAD_GATEWAY);
					}
				});
		}
		else
		{
			CancelUpstreamDeadline ();
			GenericProxyError (
				tr ("Cannot connect to upstream SOCKS proxy"), ec.message (), HTTP_PROXY_STATUS_BAD_GATEWAY);
		}
	}

	void HTTPReqHandler::HandoverToUpstreamProxy ()
	{
		LogPrint (eLogDebug, "HTTPProxy: Handover to SOCKS proxy");
		CancelUpstreamDeadline ();
		auto owner = GetOwner ();
		if (!owner)
		{
			Terminate ();
			return;
		}
		if (!m_proxysock || !m_sock)
		{
			LogPrint (eLogError, "HTTPProxy: Cannot hand over, a socket is already closed");
			GenericProxyError (
				tr ("SOCKS proxy error"), tr ("Connection closed during handover"), HTTP_PROXY_STATUS_BAD_GATEWAY);
			return;
		}
		auto connection = CreateSocketsPipe (owner, m_proxysock, m_sock);
		m_sock = nullptr;
		m_proxysock = nullptr;
		if (!owner->AddHandler (connection, GetAdmissionGeneration ()))
		{
			// The owner closed admission before this handover; close the
			// detached sockets and retire this handler.
			connection->Terminate ();
			Terminate ();
			return;
		}
		try
		{
			connection->Start ();
		}
		catch (...)
		{
			connection->Terminate ();
			Terminate ();
			return;
		}
		Terminate ();
	}

	void HTTPReqHandler::HTTPConnect (std::string_view host, uint16_t port)
	{
		LogPrint (eLogDebug, "HTTPProxy: Handling CONNECT");
		if (!i2p::client::IsI2PHost (host) && IsBlockedClearnetTarget (host))
		{
			GenericProxyError (tr ("Blocked target"), tr ("Loopback and private clearnet targets are not allowed"),
				HTTP_PROXY_STATUS_FORBIDDEN);
			return;
		}
		auto owner = GetOwner ();
		if (i2p::client::IsI2PHost (host))
		{
			if (!owner)
			{
				Terminate ();
				return;
			}
			owner->CreateStream (std::bind (&HTTPReqHandler::HandleHTTPConnectStreamRequestComplete,
									 shared_from_this (), std::placeholders::_1),
				host, port);
		}
		else
			ForwardToUpstreamProxy ();
	}

	void HTTPReqHandler::HandleHTTPConnectStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (stream)
		{
			if (m_sock && m_sock->is_open ())
			{
				m_ClientResponse.code = 200;
				m_ClientResponse.status = "OK";
				m_send_buf = m_ClientResponse.to_string ();
				const auto generation = ++m_UpstreamGeneration;
				m_UpstreamTimer.expires_after (std::chrono::seconds (HTTP_PROXY_UPSTREAM_TIMEOUT));
				m_UpstreamTimer.async_wait (
					[weak = weak_from_this (), generation] (const boost::system::error_code & ec)
					{
						if (!ec)
							if (auto self = weak.lock (); self && self->m_UpstreamGeneration == generation)
								self->Terminate ();
					});
				boost::asio::async_write (*m_sock, boost::asio::buffer (m_send_buf),
					[self = shared_from_this (), stream] (const boost::system::error_code & ec, size_t)
					{
						self->CancelUpstreamDeadline ();
						auto owner = self->GetOwner ();
						if (ec || !owner || !self->m_sock || self->Kill ())
						{
							stream->AsyncClose ();
							self->Terminate ();
							return;
						}
						auto bridge = std::make_shared<i2p::client::I2PTunnelConnection> (owner, self->m_sock, stream);
						self->m_sock.reset ();
						if (!owner->ReplaceHandler (self, bridge))
						{
							bridge->Terminate ();
							self->Done (self);
							return;
						}
						const auto & data = self->m_ConnectData;
						try
						{
							bridge->I2PConnect (
								data.empty () ? nullptr : reinterpret_cast<const uint8_t *> (data.data ()),
								data.size ());
						}
						catch (...)
						{
							bridge->Terminate ();
						}
						CleanseString (self->m_ConnectData);
					});
				return;
			}
			else
				stream->AsyncClose ();
			m_sock = nullptr;
			Terminate ();
		}
		else
		{
			GenericProxyError (tr ("CONNECT error"), tr ("Failed to connect"), HTTP_PROXY_STATUS_BAD_GATEWAY);
			// The error response keeps its own handler reference; release the
			// owner's accounting entry now instead of waiting for the write.
			Done (shared_from_this ());
		}
	}

	void HTTPReqHandler::SocksProxySuccess ()
	{
		ReportRoute (true);
		// Capture a strong reference instead of binding [&]: the asynchronous
		// write may complete after this stack frame is gone.
		auto self = shared_from_this ();
		// The SOCKS negotiation is complete in both branches; only the local
		// write/handover remains and it is bounded by the socket itself.
		CancelUpstreamDeadline ();
		if (m_ClientRequest.method == "CONNECT")
		{
			if (!m_sock)
			{
				self->Terminate ();
				return;
			}
			m_ClientResponse.code = 200;
			m_send_buf = m_ClientResponse.to_string ();
			boost::asio::async_write (*m_sock, boost::asio::buffer (m_send_buf), boost::asio::transfer_all (),
				[self] (const boost::system::error_code & ec, std::size_t)
				{
					if (ec)
						self->GenericProxyError (
							tr ("SOCKS proxy error"), ec.message (), HTTP_PROXY_STATUS_BAD_GATEWAY);
					else
						self->HandoverToUpstreamProxy ();
				});
		}
		else
		{
			if (!m_proxysock)
			{
				self->Terminate ();
				return;
			}
			m_send_buf = m_ClientRequestBuffer.str ();
			LogPrint (eLogDebug, "HTTPProxy: Send ", m_send_buf.size (), " bytes");
			boost::asio::async_write (*m_proxysock, boost::asio::buffer (m_send_buf), boost::asio::transfer_all (),
				[self] (const boost::system::error_code & ec, std::size_t)
				{
					if (ec)
						self->GenericProxyError (
							tr ("Failed to send request to upstream"), ec.message (), HTTP_PROXY_STATUS_BAD_GATEWAY);
					else
						self->HandoverToUpstreamProxy ();
				});
		}
	}

	/* will be called after some data received from client */
	void HTTPReqHandler::HandleSockRecv (const boost::system::error_code & ecode, std::size_t len)
	{
		LogPrint (eLogDebug, "HTTPProxy: Sock recv: ", len, " bytes, recv buf: ", m_recv_buf.length (),
			", send buf: ", m_send_buf.length ());
		if (ecode)
		{
			LogPrint (eLogWarning, "HTTPProxy: Sock recv got error: ", ecode);
			Terminate ();
			return;
		}

		// Invariant: a previous HandleRequest() that saw the end of headers
		// either consumed the request (m_recv_buf cleared) or stopped
		// reading. Whenever this callback runs, m_recv_buf therefore holds at
		// most an incomplete header, and the ceiling is checked before every
		// append.
		if (HTTPProxyHeaderLimitExceeded (m_recv_buf.size (), len))
		{
			LogPrint (eLogWarning, "HTTPProxy: Request header exceeds ", HTTP_PROXY_MAX_HEADER_SIZE,
				" bytes, dropping connection");
			CleanseString (m_recv_buf);
			GenericProxyError (
				tr ("Request too large"), tr ("HTTP request header is too large"), HTTP_PROXY_STATUS_HEADER_TOO_LARGE);
			return;
		}

		m_recv_buf.append (reinterpret_cast<const char *> (m_recv_chunk), len);
		if (HandleRequest ())
		{
			CleanseString (m_recv_buf);
			return;
		}
		AsyncSockRead ();
	}

	void HTTPReqHandler::SentHTTPFailed (const boost::system::error_code & ecode)
	{
		if (ecode) LogPrint (eLogError, "HTTPProxy: Closing socket after sending failure because: ", ecode.message ());
		Terminate ();
	}

	/*
	 * A proxied connection towards an I2P destination.
	 *
	 * The request direction keeps the existing ClientRequest
	 * normalisation. The response direction is parsed with
	 * Mode::ClientResponse, so hop-by-hop and proxy-only headers from the
	 * destination never reach the browser, and the first response header
	 * must arrive within HTTP_PROXY_RESPONSE_HEADER_TIMEOUT; an expiry
	 * answers 504 and closes. `I2PClientTunnelConnectionHTTP` cannot be
	 * reused because it applies the *request* transform to the response
	 * direction.
	 */
	class HTTPProxyClientConnection final : public i2p::client::I2PTunnelConnection
	{
	public:
		HTTPProxyClientConnection (std::shared_ptr<i2p::client::I2PService> owner,
			std::shared_ptr<boost::asio::ip::tcp::socket> socket, std::shared_ptr<i2p::stream::Stream> stream)
			: I2PTunnelConnection (owner, std::move (socket), std::move (stream))
			, m_ResponseTimer (owner->GetService ())
		{
		}

		~HTTPProxyClientConnection () { CancelResponseTimer (); }

		/* Arm the response-header deadline, then start the connection. */
		void StartResponse (const uint8_t * msg, size_t len, std::shared_ptr<i2p::client::HTTPGzipStats> compression)
		{
			m_Compression = std::move (compression);
			ArmResponseDeadline ();
			I2PConnect (msg, len);
		}

	protected:
		void Write (const uint8_t * buf, size_t len) override
		{
			if (m_TimedOut) return;
			if (m_ResponseHeader.State () == i2p::client::I2PTunnelHTTPHeader::Result::Complete)
			{
				if (m_ResponseHeader.HasI2PCoding ())
					return DecodeResponse ({ reinterpret_cast<const char *> (buf), len });
				I2PTunnelConnection::Write (buf, len);
				return;
			}
			switch (m_ResponseHeader.Feed ({ reinterpret_cast<const char *> (buf), len }))
			{
			case i2p::client::I2PTunnelHTTPHeader::Result::Complete:
			{
				const auto & output = m_ResponseHeader.Output ();
				if (m_ResponseHeader.HasI2PCoding ()) return DecodeResponse (output);
				m_Published = true;
				CancelResponseTimer ();
				I2PTunnelConnection::Write (reinterpret_cast<const uint8_t *> (output.data ()), output.size ());
				break;
			}
			case i2p::client::I2PTunnelHTTPHeader::Result::Incomplete: StreamReceive (); break;
			case i2p::client::I2PTunnelHTTPHeader::Result::Rejected:
				// Fail closed: a header the sanitizer cannot parse must not be
				// forwarded verbatim to the client.
				LogPrint (eLogError, "HTTPProxy: response header exceeds bounds");
				Terminate ();
				break;
			}
		}

	private:
		void CancelResponseTimer () noexcept
		{
			try
			{
				m_ResponseTimer.cancel ();
			}
			catch (const boost::system::system_error &)
			{
			}
		}

		void WriteToStream (const uint8_t * buf, size_t len) override
		{
			if (m_Compression) return Terminate ();
			I2PTunnelConnection::WriteToStream (buf, len);
		}

		void DecodeResponse (std::string_view input)
		{
			using Result = i2p::client::HTTPGzipFilter::Result;
			switch (m_Gzip.Feed (input, false, m_Compression.get ()))
			{
			case Result::Pending: return StreamReceive ();
			case Result::Done:
			{
				// Keep the original deadline through the final
				// write. Never resume reads for a second reply.
				auto socket = GetSocket ();
				if (!socket || !socket->is_open ()) return Terminate ();
				const auto data = m_Gzip.Output ();
				auto self = std::static_pointer_cast<HTTPProxyClientConnection> (shared_from_this ());
				try
				{
					boost::asio::async_write (*socket, boost::asio::buffer (data.data (), data.size ()),
						[self] (const boost::system::error_code &, size_t)
						{
							self->m_Published = true;
							self->CancelResponseTimer ();
							self->Terminate ();
						});
				}
				catch (...)
				{
					Terminate ();
				}
				return;
			}
			case Result::Pass:
			case Result::Reject: return Terminate ();
			}
		}

		void ArmResponseDeadline ()
		{
			auto weak = weak_from_this ();
			m_ResponseTimer.expires_after (std::chrono::seconds (HTTP_PROXY_RESPONSE_HEADER_TIMEOUT));
			m_ResponseTimer.async_wait (
				[weak] (const boost::system::error_code & ecode)
				{
					if (ecode) return;
					auto self = std::static_pointer_cast<HTTPProxyClientConnection> (weak.lock ());
					if (!self) return;
					self->HandleResponseDeadline ();
				});
		}

		void HandleResponseDeadline ()
		{
			if (m_Published || m_TimedOut) return;
			m_TimedOut = true;
			if (m_ResponseHeader.HasI2PCoding ()) return Terminate ();
			LogPrint (eLogWarning, "HTTPProxy: destination response header exceeded ",
				HTTP_PROXY_RESPONSE_HEADER_TIMEOUT, " seconds");
			auto socket = GetSocket ();
			auto stream = GetStream ();
			if (stream) stream->AsyncClose ();
			if (!socket) return;
			// Fixed page: no client or destination input is echoed.
			i2p::http::HTTPRes res;
			res.code = HTTP_PROXY_STATUS_GATEWAY_TIMEOUT;
			res.status = "Gateway Timeout";
			res.add_header ("Content-Type", "text/html; charset=UTF-8");
			res.add_header ("Connection", "close");
			std::stringstream ss;
			ss << "<html><body><h1>" << EscapeHTML (tr ("Upstream timeout")) << "</h1><p>"
			   << EscapeHTML (tr ("The destination did not answer in time")) << "</p></body></html>\r\n";
			res.body = ss.str ();
			auto response = std::make_shared<std::string> (res.to_string ());
			auto self = std::static_pointer_cast<HTTPProxyClientConnection> (shared_from_this ());
			boost::asio::async_write (*socket, boost::asio::buffer (*response), boost::asio::transfer_all (),
				[self, response] (const boost::system::error_code &, std::size_t) { self->Terminate (); });
		}

		i2p::client::I2PTunnelHTTPHeader m_ResponseHeader { i2p::client::I2PTunnelHTTPHeader::Mode::ClientResponse };
		boost::asio::steady_timer m_ResponseTimer;
		std::shared_ptr<i2p::client::HTTPGzipStats> m_Compression;
		i2p::client::HTTPGzipFilter m_Gzip;
		bool m_Published = false, m_TimedOut = false;
	};

	// Relay exactly one fixed-length response. Nothing from this
	// upstream can become the response to a subsequent request.
	class BrowserTransaction final : public i2p::client::I2PServiceHandler,
									 public std::enable_shared_from_this<BrowserTransaction>
	{
	public:
		using Socket = boost::asio::ip::tcp::socket;
		using Stream = i2p::stream::Stream;
		using Header = i2p::client::I2PTunnelHTTPHeader;
		BrowserTransaction (const std::shared_ptr<i2p::client::I2PService> & owner, std::shared_ptr<Socket> socket,
			std::shared_ptr<Stream> stream, BrowserSequence sequence)
			: I2PServiceHandler (owner)
			, m_Socket (std::move (socket))
			, m_Stream (std::move (stream))
			, m_Sequence (std::move (sequence))
			, m_Deadline (owner->GetService ())
		{
		}

		void Begin (std::string_view request)
		{
			std::lock_guard lock (m_Gate);
			if (m_Retired) return;
			m_Deadline.expires_after (std::chrono::seconds (HTTP_PROXY_RESPONSE_HEADER_TIMEOUT));
			auto abort = [weak = weak_from_this ()] (const boost::system::error_code & ec)
			{
				if (!ec)
					if (auto self = weak.lock ()) self->Terminate ();
			};
			m_Deadline.async_wait (abort);
			// One outstanding request. No read-ahead or pending queue.
			m_Socket->async_wait (Socket::wait_read, abort);
			m_Stream->Send (reinterpret_cast<const uint8_t *> (request.data ()), request.size ());
			ReadLocked ();
		}

		void Terminate () override
		{
			{
				std::lock_guard lock (m_Gate);
				if (m_Retired) return;
				m_Retired = true;
				try
				{
					m_Deadline.cancel ();
				}
				catch (const boost::system::system_error &)
				{
				}
				boost::system::error_code ignored;
				m_Socket->close (ignored);
				m_Stream->AsyncClose ();
			}
			Done (shared_from_this ());
		}

	private:
		void ReadLocked ()
		{
			// A stopped executor may retain the receive callback.
			// Keep its buffer alive independently of the transaction.
			m_Stream->AsyncReceive (
				boost::asio::buffer (*m_Buffer),
				[weak = weak_from_this (), buffer = m_Buffer] (const boost::system::error_code & ec, size_t count)
				{
					if (auto self = weak.lock ())
					{
						if (ec || !count || count > buffer->size ()) return self->Terminate ();
						self->Relay ({ buffer->data (), count });
					}
				},
				HTTP_PROXY_RESPONSE_HEADER_TIMEOUT);
		}

		void Relay (std::string_view data)
		{
			std::unique_lock lock (m_Gate);
			if (m_Retired) return;
			bool valid = true;
			if (!m_Length)
			{
				const auto state = m_Header.Feed (data);
				if (state == Header::Result::Incomplete) return ReadLocked ();
				m_Length = m_Header.ContentLength ();
				if (m_Length && *m_Length <= m_Sequence.remaining)
				{
					data = m_Header.Output ();
					const auto terminator = data.find ("\r\n\r\n");
					if (terminator == std::string_view::npos)
						valid = false;
					else
					{
						const auto body = terminator + 4;
						valid = body <= m_Sequence.remaining - *m_Length && data.size () - body <= *m_Length;
						if (valid)
						{
							m_Sequence.remaining -= body + *m_Length;
							*m_Length -= data.size () - body;
						}
					}
				}
				else
					valid = false;
			}
			else if (data.size () <= *m_Length)
				*m_Length -= data.size ();
			else
				valid = false;
			if (!valid)
			{
				lock.unlock ();
				return Terminate ();
			}
			auto output = std::make_shared<std::string> (data);
			if (m_HeaderSent == false && (!m_Sequence.remaining || m_Sequence.requests >= 8))
			{
				const auto end = output->find ("\r\n\r\n");
				constexpr std::string_view directive = "Connection: keep-alive";
				if (end == output->npos || end < directive.size ())
				{
					lock.unlock ();
					return Terminate ();
				}
				output->replace (end - directive.size (), directive.size (), "Connection: close");
			}
			m_HeaderSent = true;
			m_Socket->async_write_some (boost::asio::buffer (*output),
				[weak = weak_from_this (), output] (const boost::system::error_code & ec, size_t written)
				{
					if (auto self = weak.lock ()) self->Written (output, ec, written);
				});
		}

		void Written (const std::shared_ptr<std::string> & output, const boost::system::error_code & ec, size_t written)
		{
			std::unique_lock lock (m_Gate);
			if (m_Retired) return;
			if (ec || !written || written > output->size ())
			{
				lock.unlock ();
				return Terminate ();
			}
			if (written < output->size ())
			{
				output->erase (0, written);
				m_Socket->async_write_some (boost::asio::buffer (*output),
					[weak = weak_from_this (), output] (const boost::system::error_code & error, size_t count)
					{
						if (auto self = weak.lock ()) self->Written (output, error, count);
					});
				return;
			}
			if (*m_Length) return ReadLocked ();
			auto owner = GetOwner ();
			if (!owner || !m_Sequence.remaining || m_Sequence.requests >= 8)
			{
				lock.unlock ();
				return Terminate ();
			}
			boost::system::error_code error;
			m_Socket->cancel (error);
			if (error)
			{
				lock.unlock ();
				return Terminate ();
			}
			auto next = std::make_shared<HTTPReqHandler> (owner, m_Socket, m_Sequence);
			m_Retired = true;
			try
			{
				m_Deadline.cancel ();
			}
			catch (const boost::system::system_error &)
			{
			}
			m_Stream->AsyncClose ();
			const bool accepted = owner->ReplaceHandler (shared_from_this (), next);
			lock.unlock ();
			if (accepted)
				next->Handle ();
			else
			{
				i2p::client::I2PServiceHandler * rejected = next.get ();
				rejected->Terminate ();
				Done (shared_from_this ());
			}
		}

		// Stop and handoff share this admission gate. ClearHandlers
		// releases the owner registry lock before calling Terminate.
		std::mutex m_Gate;
		bool m_Retired = false, m_HeaderSent = false;
		std::shared_ptr<Socket> m_Socket;
		std::shared_ptr<Stream> m_Stream;
		BrowserSequence m_Sequence;
		boost::asio::steady_timer m_Deadline;
		Header m_Header { Header::Mode::SequentialResponse };
		std::optional<size_t> m_Length;
		std::shared_ptr<std::array<char, 16384>> m_Buffer = std::make_shared<std::array<char, 16384>> ();
	};

	// Completion of the destination stream request. This is the ownership
	// handoff point: a successful completion moves the client socket into
	// a new I2PTunnelConnection (registered with the owner) and clears
	// m_sock, so the request handler never closes a socket it no longer
	// owns. A failed completion answers 504 and releases the owner's
	// handler reference immediately, so request accounting does not depend
	// on the error write completing; a handler that was killed meanwhile
	// closes its sockets instead of writing.
	void HTTPReqHandler::HandleStreamRequestComplete (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (m_UpstreamAbandoned)
		{
			if (stream) stream->AsyncClose ();
			return;
		}
		ReportRoute (stream != nullptr);
		// Any upstream phase (an I2P outproxy stream included) ends here.
		CancelUpstreamDeadline ();
		if (!stream)
		{
			LogPrint (
				eLogError, "HTTPProxy: Error when creating the stream, check the previous warnings for more info");
			if (Kill ())
			{
				// Another completion already killed the handler (the owner
				// either removed it or is clearing its set). Still close the
				// sockets instead of depending on an error write that may
				// never run for an already-gone client.
				CloseSockets ();
				return;
			}
			GenericProxyError (tr ("Host is down"),
				tr ("Can't create connection to requested host, it may be down. Please try again later."),
				HTTP_PROXY_STATUS_GATEWAY_TIMEOUT);
			// The error response keeps its own reference to this handler.
			// Release the owner's reference now so request accounting does
			// not depend on the async write ever completing.
			Done (shared_from_this ());
			return;
		}
		if (Kill ())
		{
			stream->AsyncClose ();
			CloseSockets ();
			return;
		}
		LogPrint (eLogDebug, "HTTPProxy: Created tunnel stream");
		auto owner = GetOwner ();
		if (!owner)
		{
			stream->AsyncClose ();
			CloseSockets ();
			Done (shared_from_this ());
			return;
		}
		if (!m_sock)
		{
			stream->AsyncClose ();
			CloseSockets ();
			Done (shared_from_this ());
			return;
		}
		if (m_Sequence)
		{
			auto transaction = std::make_shared<BrowserTransaction> (owner, m_sock, stream, *m_Sequence);
			m_sock.reset ();
			if (!owner->ReplaceHandler (shared_from_this (), transaction))
			{
				transaction->Terminate ();
				Done (shared_from_this ());
				return;
			}
			if (m_Sequence->requests > 1) std::static_pointer_cast<HTTPProxy> (owner)->RecordReuse ();
			try
			{
				transaction->Begin (m_send_buf);
			}
			catch (...)
			{
				transaction->Terminate ();
			}
			return;
		}
		auto connection = std::make_shared<HTTPProxyClientConnection> (owner, m_sock, stream);
		if (!owner->ReplaceHandler (shared_from_this (), connection))
		{
			connection->Terminate ();
			m_sock.reset ();
			Done (shared_from_this ());
			return;
		}
		try
		{
			connection->StartResponse (reinterpret_cast<const uint8_t *> (m_send_buf.data ()), m_send_buf.length (),
				std::move (m_Compression));
		}
		catch (...)
		{
			connection->Terminate ();
		}
		// Ownership of the client socket is handed to the tunnel connection.
		// Do not close it from this handler's destructor.
		m_sock = nullptr;
		Done (shared_from_this ());
	}

	HTTPProxy::HTTPProxy (const std::string & name, const std::string & address, uint16_t port,
		const std::string & outproxy, bool addresshelper, bool senduseragent,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, bool affinity,
		const std::optional<std::string> & http, const std::optional<std::string> & connect, ProxyAuthScope authScope)
		: TCPIPAcceptor (
			  address, port, localDestination ? localDestination : i2p::client::context.GetSharedLocalDestination ())
		, m_Name (name)
		, m_Routes (outproxy, affinity, http, connect)
		, m_Addresshelper (addresshelper)
		, m_UserAgents (ConfiguredUserAgents (senduseragent))
	{
		if (authScope == ProxyAuthScope::Global) ConfigureGlobalAuth ();
	}

	void HTTPProxy::ConfigureGlobalAuth ()
	{
		// Local HTTP proxy authentication. Keys (see libi2pd/Config.cpp):
		//   httpproxy.auth.enabled      - require credentials on this listener
		//   httpproxy.auth.type         - `basic` (default) or `digest`
		//   httpproxy.auth.username     - accepted username, 1..255 bytes
		//   httpproxy.auth.password     - accepted password, 1..255 bytes
		//   httpproxy.auth.realm        - Digest realm, default "openi2pd"
		//   httpproxy.auth.failuredelay - non-blocking delay before 407, ms
		// An enabled listener with an empty or oversized field, an unknown
		// scheme, or invalid realm denies every request (fail closed) instead
		// of exposing an open proxy. Only Global scope reads these keys; an
		// explicit tunnel section must not inherit them or the accounts.
		bool authEnabled = false;
		i2p::config::GetOption ("httpproxy.auth.enabled", authEnabled);
		std::string authType = "basic";
		std::string authUsername;
		std::string authPassword;
		std::string authRealm = std::string (HTTP_PROXY_AUTH_REALM);
		std::string authFailureDelay;
		i2p::config::GetOption ("httpproxy.auth.type", authType);
		i2p::config::GetOption ("httpproxy.auth.username", authUsername);
		i2p::config::GetOption ("httpproxy.auth.password", authPassword);
		i2p::config::GetOption ("httpproxy.auth.realm", authRealm);
		if (!i2p::config::GetOption ("httpproxy.auth.failuredelay", authFailureDelay)) authFailureDelay = "0";
		m_Auth.enabled = authEnabled;
		m_Auth.username = std::move (authUsername);
		m_Auth.password = std::move (authPassword);
		m_AuthRealm = std::move (authRealm);

		// A failure delay is bounded and parsed strictly; a malformed value
		// never disables authentication, it only disables the delay.
		{
			const auto trimmed = boost::trim_copy (authFailureDelay);
			std::uint32_t milliseconds = 0;
			const auto parsed = std::from_chars (trimmed.data (), trimmed.data () + trimmed.size (), milliseconds);
			if (!trimmed.empty () && parsed.ec == std::errc () && parsed.ptr == trimmed.data () + trimmed.size ()
				&& milliseconds <= HTTP_PROXY_AUTH_MAX_FAILURE_DELAY_MS)
				m_AuthFailureDelayMs = milliseconds;
			else if (trimmed != "0")
				LogPrint (eLogCritical, "HTTPProxy: httpproxy.auth.failuredelay is invalid (expected 0..",
					HTTP_PROXY_AUTH_MAX_FAILURE_DELAY_MS, " milliseconds); using 0");
		}

		bool accounts = false;
		i2p::config::GetOption ("httpproxy.auth.accounts", accounts);
		if (accounts)
		{
			const bool digest = boost::iequals (authType, "digest");
			if (!authEnabled || (!digest && !boost::iequals (authType, "basic")) || !m_Auth.username.empty ()
				|| !m_Auth.password.empty () || m_AuthRealm != HTTP_PROXY_AUTH_REALM)
				throw std::invalid_argument ("Conflicting HTTP account configuration");
			std::lock_guard lock (accountMutex);
			m_DigestAuth = activeAccounts.lock ();
			if (!m_DigestAuth)
			{
				m_DigestAuth = std::make_shared<ProxyDigestAuth> ();
				m_DigestAuth->enabled = true;
			}
			// A previous run's handler may still own the cache.
			if (!ReadAccounts (*m_DigestAuth)) throw std::invalid_argument ("HTTP account policy unavailable");
			activeAccounts = m_DigestAuth;
			m_AuthScheme = digest ? ProxyAuthScheme::Digest : ProxyAuthScheme::Basic;
			return;
		}

		if (!authEnabled)
		{
			m_AuthScheme = ProxyAuthScheme::None;
			return;
		}

		if (boost::iequals (authType, "digest"))
		{
			auto digest = std::make_shared<ProxyDigestAuth> ();
			digest->enabled = true;
			digest->username = m_Auth.username;
			digest->password = m_Auth.password;
			digest->realm = m_AuthRealm;
			if (!digest->Prepare ())
			{
				// Fail closed: every request is rejected instead of falling
				// back to an unauthenticated proxy. The realm or a credential
				// is unusable, which is a configuration error.
				LogPrint (eLogCritical,
					"HTTPProxy: httpproxy.auth.type=digest is set but "
					"httpproxy.auth.username/password/realm are unusable; every request will be "
					"rejected");
			}
			m_DigestAuth = std::move (digest);
			m_AuthScheme = ProxyAuthScheme::Digest;
			LogPrint (eLogInfo, "HTTPProxy: Local Digest authentication enabled");
			return;
		}

		if (!boost::iequals (authType, "basic"))
		{
			// Unknown scheme: deny everything, never fall back to an open
			// proxy. This matches I2P Java's AUTH_BAD_REQ for an unknown
			// `proxyAuth` value.
			m_AuthScheme = ProxyAuthScheme::Digest;
			m_DigestAuth = nullptr;
			LogPrint (eLogCritical,
				"HTTPProxy: httpproxy.auth.type is not basic or digest; every request will be "
				"rejected");
			return;
		}

		m_AuthScheme = ProxyAuthScheme::Basic;
		if (m_Auth.HasUsableCredentials ())
			LogPrint (eLogInfo, "HTTPProxy: Local Basic authentication enabled");
		else
			LogPrint (eLogCritical,
				"HTTPProxy: httpproxy.auth.enabled is set but httpproxy.auth.username/password are empty "
				"or longer than ",
				PROXY_AUTH_MAX_FIELD_SIZE, " bytes; every request will be rejected");
	}

	HTTPProxy::~HTTPProxy ()
	{
		CleanseString (m_Auth.password);
	}

	void HTTPProxy::SetBasicAuth (std::string username, std::string password)
	{
		if (m_DigestAuth && m_DigestAuth->UsesAccounts ())
			throw std::invalid_argument ("HTTP account policy cannot be overridden");
		CleanseString (m_Auth.password);
		m_Auth.enabled = true;
		m_Auth.username = std::move (username);
		m_Auth.password = std::move (password);
		// An explicit programmatic credential selects Basic; a Digest
		// configuration is installed only through the constructor or
		// SetDigestAuth().
		m_DigestAuth.reset ();
		m_AuthScheme = ProxyAuthScheme::Basic;
		if (!m_Auth.HasUsableCredentials ())
			LogPrint (eLogCritical,
				"HTTPProxy: Local authentication configured without usable credentials; every request will be "
				"rejected");
	}

	void HTTPProxy::SetDigestAuth (std::string username, std::string password)
	{
		if (m_DigestAuth && m_DigestAuth->UsesAccounts ())
			throw std::invalid_argument ("HTTP account policy cannot be overridden");
		CleanseString (m_Auth.password);
		m_Auth.enabled = false;
		m_Auth.username.clear ();
		m_Auth.password.clear ();
		auto digest = std::make_shared<ProxyDigestAuth> ();
		digest->enabled = true;
		digest->username = std::move (username);
		digest->password = std::move (password);
		digest->realm = m_AuthRealm;
		if (!digest->Prepare ())
			LogPrint (eLogCritical,
				"HTTPProxy: Digest authentication configured without usable credentials or realm; every request "
				"will be rejected");
		m_DigestAuth = std::move (digest);
		m_AuthScheme = ProxyAuthScheme::Digest;
	}

	void HTTPProxy::SetAuthRealm (std::string realm)
	{
		if (m_DigestAuth && m_DigestAuth->UsesAccounts ())
			throw std::invalid_argument ("HTTP account policy cannot be overridden");
		if (realm.empty () || realm.size () > 64)
			throw std::invalid_argument ("Invalid HTTP proxy authentication realm");
		for (const char ch : realm)
			if (ch == '"' || ch == '\\' || ch == ',' || static_cast<unsigned char> (ch) < 0x20
				|| static_cast<unsigned char> (ch) == 0x7f)
				throw std::invalid_argument ("Invalid HTTP proxy authentication realm");
		m_AuthRealm = std::move (realm);
	}

	void HTTPProxy::SetAuthFailureDelay (std::uint32_t milliseconds)
	{
		if (milliseconds > HTTP_PROXY_AUTH_MAX_FAILURE_DELAY_MS)
			throw std::invalid_argument ("Invalid HTTP proxy authentication failure delay");
		m_AuthFailureDelayMs = milliseconds;
	}

	OutproxyGroups::OutproxyGroups (const std::string & common, bool affinity, const std::optional<std::string> & http,
		const std::optional<std::string> & connect)
	{
		// Inherit only on omission, never after failed selection.
		const auto fallback = http && connect ? nullptr : std::make_shared<OutproxyPool> (common, affinity);
		m_HTTP = http ? std::make_shared<OutproxyPool> (*http, affinity, true) : fallback;
		m_Connect = connect ? std::make_shared<OutproxyPool> (*connect, affinity, true) : fallback;
	}

	namespace
	{
		bool SupportedOutproxy (std::string_view url)
		{
			if (url.empty () || url.size () > 2048) return false;
			for (unsigned char ch : url)
				if (ch <= 0x20 || ch == 0x7f) return false;
			const bool socks = url.starts_with ("socks://");
			if (socks)
				url.remove_prefix (8);
			else if (url.starts_with ("http://"))
				url.remove_prefix (7);
			if (url.ends_with ('/')) url.remove_suffix (1);
			if (url.find_first_of ("/?#") != url.npos) return false;
			if (const auto at = url.find ('@'); at != url.npos)
			{
				if (socks || !at || url.front () == ':') return false;
				url.remove_prefix (at + 1);
			}
			std::string host;
			uint16_t port = 0;
			ProxyTargetError error;
			if (!ParseAuthority (url, false, host, port, error) || host.front () == '.'
				|| host.find ("..") != host.npos)
				return false;
			if (host.find (':') != host.npos)
			{
				boost::system::error_code ec;
				(void)boost::asio::ip::make_address_v6 (host, ec);
				if (ec) return false;
			}
			return socks != i2p::client::IsI2PHost (host);
		}
	}

	OutproxyPool::OutproxyPool (const std::string & urls, bool affinity, bool strict)
		: m_Affinity (affinity)
	{
		if (urls.empty ()) return;
		if (strict && (urls.size () > 65536 || std::count (urls.begin (), urls.end (), ',') >= 64))
			throw std::invalid_argument ("Outproxy group exceeds limits");
		boost::split (m_Urls, urls, boost::is_any_of (","), boost::token_compress_off);
		for (auto & url : m_Urls) boost::trim (url);
		if (strict && !std::all_of (m_Urls.begin (), m_Urls.end (), SupportedOutproxy))
		{
			for (auto & url : m_Urls) CleanseString (url);
			throw std::invalid_argument ("Unsupported outproxy group");
		}
		std::erase (m_Urls, std::string { });
		m_Health.resize (m_Urls.size ());
	}

	OutproxyPool::~OutproxyPool ()
	{
		for (auto & url : m_Urls) CleanseString (url);
	}

	std::optional<OutproxyPool::Ticket> OutproxyPool::Select (
		std::string_view host, uint16_t port, i2p::http::URL & route, Clock::time_point now)
	{
		if (m_Urls.empty ()) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		if (m_Serial == UINT64_MAX) return std::nullopt;
		auto issue = [&] (size_t index) -> std::optional<Ticket>
		{
			route = { };
			if (!route.parse (m_Urls[index])) return std::nullopt;
			return Ticket { index, ++m_Serial };
		};
		const bool remember = m_Affinity && m_Urls.size () > 1 && !host.empty () && host.size () <= 255;
		std::string key;
		if (remember)
		{
			key = host;
			if (key.back () == '.') key.pop_back ();
			for (auto & ch : key)
				if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch + 'a' - 'A');
			m_Cache.remove_if ([now] (const Binding & item) { return item.expiry <= now; });
			for (auto it = m_Cache.begin (); it != m_Cache.end (); ++it)
				if (it->host == key && it->port == port)
				{
					m_Cache.splice (m_Cache.begin (), m_Cache, it);
					return issue (it->index);
				}
		}
		for (size_t i = 0; i < m_Urls.size (); ++i)
		{
			const auto index = m_Next;
			m_Next = (m_Next + 1) % m_Urls.size ();
			if (m_Health[index].retry > now) continue;
			auto ticket = issue (index);
			if (ticket && remember)
			{
				if (m_Cache.size () == Capacity) m_Cache.pop_back ();
				m_Cache.push_front ({ std::move (key), port, index, now + Lifetime });
			}
			return ticket;
		}
		return std::nullopt;
	}

	void OutproxyPool::Report (Ticket ticket, bool success, Clock::time_point now)
	{
		if (ticket.index >= m_Urls.size ()) return;
		std::lock_guard lock (m_Mutex);
		auto & health = m_Health[ticket.index];
		if (ticket.serial <= health.last || ticket.serial > m_Serial) return;
		health.last = ticket.serial;
		health.retry = success ? Clock::time_point::min () : now + Cooldown;
		if (!success && m_Affinity)
			m_Cache.remove_if ([ticket] (const Binding & item) { return item.index == ticket.index; });
	}

	std::shared_ptr<i2p::client::I2PServiceHandler> HTTPProxy::CreateHandler (
		std::shared_ptr<boost::asio::ip::tcp::socket> socket)
	{
		return std::make_shared<HTTPReqHandler> (shared_from_this (), socket);
	}
} // http
} // i2p
