/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test http proxy limits.
 *
 * Exercises the HTTP proxy receive-header ceiling at and above its
 * boundary and handler accounting when CreateStream() completes with a
 * null stream, using no listener or peer.
 *
 */

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "HTTP.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "HTTPProxy.h"
#include "Identity.h"

namespace
{
using i2p::proxy::HTTP_PROXY_MAX_HEADER_SIZE;
using i2p::proxy::HTTPProxyHeaderLimitExceeded;

/*
 * Build a syntactically valid request whose header is exactly `total`
 * bytes.
 */
std::string MakeRequestWithHeaderSize (std::size_t total)
{
	const std::string prefix = "GET / HTTP/1.1\r\nHost: example.i2p\r\nX-Fill: ";
	const std::string suffix = "\r\n\r\n";
	assert (total > prefix.size () + suffix.size ());

	std::string request = prefix;
	request.append (total - prefix.size () - suffix.size (), 'a');
	request.append (suffix);
	assert (request.size () == total);
	return request;
}

void TestHeaderLimitBoundary ()
{
	static_assert (HTTP_PROXY_MAX_HEADER_SIZE == 1024 * 1024, "the documented header ceiling is 1 MiB");

	assert (!HTTPProxyHeaderLimitExceeded (0, 0));
	assert (!HTTPProxyHeaderLimitExceeded (0, HTTP_PROXY_MAX_HEADER_SIZE));
	assert (HTTPProxyHeaderLimitExceeded (0, HTTP_PROXY_MAX_HEADER_SIZE + 1));
	assert (!HTTPProxyHeaderLimitExceeded (HTTP_PROXY_MAX_HEADER_SIZE - 1, 1));
	assert (HTTPProxyHeaderLimitExceeded (HTTP_PROXY_MAX_HEADER_SIZE - 1, 2));
	assert (HTTPProxyHeaderLimitExceeded (HTTP_PROXY_MAX_HEADER_SIZE, 1));
	assert (HTTPProxyHeaderLimitExceeded (HTTP_PROXY_MAX_HEADER_SIZE + 1, 0));
}

/*
 * The parser must stay incomplete while the header is being accumulated
 * and must succeed once the end-of-headers marker arrives at exactly 1
 * MiB.
 */
void TestIncrementalParserAtHeaderLimit ()
{
	const std::string request = MakeRequestWithHeaderSize (HTTP_PROXY_MAX_HEADER_SIZE);
	constexpr std::size_t CHUNK = 8192;

	i2p::http::HTTPReq parsed;
	std::string buffered;
	bool sawIncomplete = false;
	int result = -1;

	for (std::size_t offset = 0; offset < request.size (); offset += CHUNK)
	{
		const std::size_t count = std::min (CHUNK, request.size () - offset);
		const bool complete = buffered.find ("\r\n\r\n") != std::string::npos;
		if (!complete)
		{
			// The handler checks the ceiling before appending.
			assert (!HTTPProxyHeaderLimitExceeded (buffered.size (), count));
		}

		buffered.append (request.data () + offset, count);
		result = parsed.parse (buffered);
		if (result == 0)
			sawIncomplete = true;
		else
			assert (result == static_cast<int> (buffered.size ()));
	}

	assert (sawIncomplete);
	assert (result == static_cast<int> (HTTP_PROXY_MAX_HEADER_SIZE));
	assert (parsed.method == "GET");
	assert (parsed.uri == "/");
	assert (parsed.GetHeader ("Host") == "example.i2p");
}

/*
 * A peer that never terminates its header must be rejected before the
 * buffer grows past the ceiling. This mirrors
 * HTTPReqHandler::HandleSockRecv(), which calls
 * HTTPProxyHeaderLimitExceeded() before every append.
 */
void TestOversizedHeaderRejected ()
{
	const std::string sender = std::string (HTTP_PROXY_MAX_HEADER_SIZE + 8192, 'b');
	constexpr std::size_t CHUNK = 8192;

	std::size_t buffered = 0;
	bool rejected = false;
	for (std::size_t offset = 0; offset < sender.size () && !rejected; offset += CHUNK)
	{
		const std::size_t count = std::min (CHUNK, sender.size () - offset);
		if (HTTPProxyHeaderLimitExceeded (buffered, count))
		{
			rejected = true;
			break;
		}
		buffered += count;
	}

	assert (rejected);
	assert (buffered <= HTTP_PROXY_MAX_HEADER_SIZE);
}

/*
 * Mirrors HTTPReqHandler's finalisation contract: a null stream closes
 * the handler state, leaves the owner's handler set and is safe to
 * repeat.
 */
class NullStreamHandler final : public i2p::client::I2PServiceHandler,
								public std::enable_shared_from_this<NullStreamHandler>
{
public:
	explicit NullStreamHandler (std::shared_ptr<i2p::client::I2PService> owner)
		: I2PServiceHandler (std::move (owner))
	{
	}

	void Handle () override
	{
		auto owner = GetOwner ();
		if (!owner) return;

		owner->CreateStream ([self = shared_from_this ()] (std::shared_ptr<i2p::stream::Stream> stream)
			{ self->HandleStreamComplete (stream); },
			// Not .i2p, not .b32.i2p and not base64: AddressBook::GetAddress()
			// returns nullptr without starting a lookup.
			"nonexistent.invalid");
	}

	unsigned int CloseCount () const { return m_CloseCount; }

private:
	void HandleStreamComplete (std::shared_ptr<i2p::stream::Stream> stream)
	{
		if (stream) stream->AsyncClose ();

		const bool alreadyDead = Kill ();
		Close ();
		if (!alreadyDead) Done (shared_from_this ());
	}

	void Close ()
	{
		if (m_SocketClosed) return;
		m_SocketClosed = true;
		++m_CloseCount;
	}

	bool m_SocketClosed = false;
	unsigned int m_CloseCount = 0;
};

void TestProxyStatusMapping ()
{
	using i2p::proxy::HTTPProxyFailure;
	using i2p::proxy::HTTPProxyFailureStatus;
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::BadRequest) == 400);
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::HeaderTooLarge) == 431);
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::Internal) == 500);
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::BadGateway) == 502);
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::ServiceUnavailable) == 503);
	assert (HTTPProxyFailureStatus (HTTPProxyFailure::GatewayTimeout) == 504);
	assert (i2p::proxy::HTTP_PROXY_STATUS_SERVICE_UNAVAILABLE == 503);
}

/* Clearnet routing, reserved proxy.i2p and error status classification. */
void TestProxyRoutingPolicy ()
{
	using namespace i2p::proxy;

	for (const char * host : { "example.com", "www.example.org", "127.0.0.1", "2001:db8::1", "example.com.",
			 "example.com..." })
		assert (IsRoutableClearnetHost (host));
	for (const char * host : { "", "intranet", "intranet.", "router", "router.", ".", "..", "...", "i2p" })
		assert (!IsRoutableClearnetHost (host));

	assert (IsLocalProxyHost ("proxy.i2p"));
	assert (IsLocalProxyHost ("PROXY.I2P"));
	assert (IsLocalProxyHost ("proxy.i2p."));
	assert (IsLocalProxyHost ("proxy.i2p.."));
	for (const char * host : { "", ".", "..", "proxy.i2p.evil", "x.proxy.i2p", "proxy.i2p.alt", "proxy" })
		assert (!IsLocalProxyHost (host));

	const auto root = ClassifyLocalProxyRequest ("/");
	assert (root.code == 200 && root.cacheable && root.body == "I2P HTTP proxy OK");
	assert (ClassifyLocalProxyRequest ("/?from=ad").code == 200);
	const auto add = ClassifyLocalProxyRequest ("/add?host=x.i2p");
	assert (add.code == 409 && add.reason == "Bad" && !add.cacheable
		&& add.body == "Add to addressbook failed - bad parameters");
	const auto b32NoQuery = ClassifyLocalProxyRequest ("/b32");
	assert (b32NoQuery.code == 409 && b32NoQuery.reason == "Bad" && !b32NoQuery.cacheable
		&& b32NoQuery.body == "Add to addressbook failed - bad parameters");
	for (const char * path : { "/b32?", "/b32?x=1", "/b32?host=x.i2p" })
	{
		const auto b32 = ClassifyLocalProxyRequest (path);
		assert (b32.code == 400 && b32.reason == "Bad" && !b32.cacheable
			&& b32.body == "B32 update failed - bad parameters");
	}
	for (const char * path : { "/themes/console/default/proxy.css", "/missing", "/proxy.i2p" })
	{
		const auto missing = ClassifyLocalProxyRequest (path);
		assert (missing.code == 404 && !missing.cacheable && missing.body == "HTTP Proxy local file not found");
	}

	const std::string canonical = std::string (52, 'a') + ".b32.i2p";
	assert (HTTPProxyHostNotFoundStatus ("example.i2p") == 502);
	assert (HTTPProxyHostNotFoundStatus ("example.com") == 502);
	assert (HTTPProxyHostNotFoundStatus (canonical) == 504);
	assert (HTTPProxyHostNotFoundStatus (canonical + "..") == 504);
	assert (HTTPProxyHostNotFoundStatus (std::string (52, 'A') + ".B32.I2P") == 504);
	assert (HTTPProxyHostNotFoundStatus (std::string (52, 'a') + ".b32.i2p.alt") == 504);
	// Java NamingService.isB32Host(): short .b32 names are ordinary (502).
	assert (HTTPProxyHostNotFoundStatus ("short.b32.i2p") == 502);
	assert (HTTPProxyHostNotFoundStatus (std::string (51, 'a') + ".b32.i2p") == 502);
	assert (HTTPProxyHostNotFoundStatus (std::string (51, 'a') + ".b32.i2p.alt") == 502);
	// A 52-character label reaches the lookup even with a bad alphabet (504).
	assert (HTTPProxyHostNotFoundStatus (std::string (52, '0') + ".b32.i2p") == 504);
	// 61..63 total characters for .b32.i2p are corrupt (400).
	assert (HTTPProxyHostNotFoundStatus (std::string (53, 'a') + ".b32.i2p") == 400);
	assert (HTTPProxyHostNotFoundStatus (std::string (55, 'a') + ".b32.i2p") == 400);
}

/* Only http:// (and https for CONNECT) may reach a destination. */
void TestRequestTargetSchemes ()
{
	using i2p::proxy::ClassifyRequestTarget;
	using i2p::proxy::ProxyTargetError;
	using i2p::proxy::ProxyTargetErrorStatus;

	// I2P Java isSupportedAddress(): only these two schemes are accepted.
	for (const char * target : { "ftp://example.i2p/file", "mailto:user@example.i2p", "data:text/html,<b>x</b>",
			 "file:///etc/passwd", "gopher://example.i2p/", "ws://example.i2p/" })
	{
		const auto result = ClassifyRequestTarget ("GET", target, "example.i2p");
		assert (result.error == ProxyTargetError::UnsupportedScheme);
		assert (ProxyTargetErrorStatus (result.error) == 403);
	}

	// Absolute http form is forwarded, with the default port.
	const auto absolute = ClassifyRequestTarget ("GET", "http://example.i2p:8080/x?y=1", { });
	assert (absolute.IsValid ());
	assert (absolute.host == "example.i2p");
	assert (absolute.port == 8080);
	assert (absolute.path == "/x?y=1");
	assert (absolute.absolute && !absolute.useConnect);

	const auto defaults = ClassifyRequestTarget ("GET", "http://example.i2p/", { });
	assert (defaults.IsValid () && defaults.port == 80);

	// Userinfo is parsed away, never part of the host.
	const auto userinfo = ClassifyRequestTarget ("GET", "http://user:secret@example.i2p/p", { });
	assert (userinfo.IsValid () && userinfo.host == "example.i2p");
	assert (userinfo.host.find ("secret") == std::string::npos);

	// Origin form takes the authority from Host and defaults to port 80.
	const auto origin = ClassifyRequestTarget ("GET", "/index.html", "example.i2p");
	assert (origin.IsValid ());
	assert (origin.host == "example.i2p" && origin.port == 80 && !origin.absolute);
	assert (origin.path == "/index.html");

	const auto originPort = ClassifyRequestTarget ("GET", "/x", "example.i2p:8080");
	assert (originPort.IsValid () && originPort.port == 8080);

	// Scheme-less absolute-ish form is still accepted (previous parser).
	const auto schemeLess = ClassifyRequestTarget ("GET", "example.i2p/a", { });
	assert (schemeLess.IsValid () && schemeLess.host == "example.i2p" && schemeLess.port == 80);

	// A relative target without Host cannot be routed.
	assert (ClassifyRequestTarget ("GET", "/x", { }).error == ProxyTargetError::MissingHost);
	// A hostile Host is never accepted as an authority.
	assert (!ClassifyRequestTarget ("GET", "/x", "exa<mple.i2p").IsValid ());
	assert (!ClassifyRequestTarget ("GET", "/x", "example.i2p:0").IsValid ());
	assert (ProxyTargetErrorStatus (ProxyTargetError::Malformed) == 400);
	i2p::proxy::BrowserSequence sequence;
	assert (sequence.Admit (absolute, "first", 48));
	assert (!sequence.Admit (defaults, "first", 48));
	assert (!sequence.Admit (absolute, "other", 48));
	const auto other = ClassifyRequestTarget ("GET", "http://other.i2p:8080/", { });
	assert (!sequence.Admit (other, "first", 48));
	assert (sequence.Admit (absolute, "first", 48));
	assert (sequence.requests == 2);
	assert (!sequence.Admit (absolute, "first", sequence.remaining + 1));
	while (sequence.requests < 8) assert (sequence.Admit (absolute, "first", 48));
	assert (!sequence.Admit (absolute, "first", 48));
}

/*
 * `CONNECT [::1]:443` must parse an IPv6 literal instead of splitting
 * on ':'.
 */
void TestConnectAuthority ()
{
	using i2p::proxy::ClassifyRequestTarget;
	using i2p::proxy::ProxyTargetError;

	assert (ClassifyRequestTarget ("CONNECT", "example.i2p:443", "EXAMPLE.i2p:443", true).IsValid ());
	assert (!ClassifyRequestTarget ("GET", "http://example.i2p/", { }, true).IsValid ());
	assert (!ClassifyRequestTarget ("connect", "example.i2p:443", { }, true).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "example.i2p:0", { }, true).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "example.i2p:65536", { }, true).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "example.i2p:80", "example.i2p:81", true).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "example.i2p:443/path", { }, true).IsValid ());

	const auto v6 = ClassifyRequestTarget ("CONNECT", "[::1]:443", { });
	assert (v6.IsValid ());
	assert (v6.useConnect);
	assert (v6.scheme == "https");
	assert (v6.host == "::1");
	assert (v6.port == 443);

	const auto v6long = ClassifyRequestTarget ("CONNECT", "[2001:db8::1]:8443", { });
	assert (v6long.IsValid () && v6long.host == "2001:db8::1" && v6long.port == 8443);

	const auto v4 = ClassifyRequestTarget ("CONNECT", "example.i2p:443", { });
	assert (v4.IsValid () && v4.host == "example.i2p" && v4.port == 443);

	// A CONNECT target always needs a port and must not carry a scheme.
	assert (ClassifyRequestTarget ("CONNECT", "example.i2p", { }).error == ProxyTargetError::BadPort);
	assert (!ClassifyRequestTarget ("CONNECT", "[::1]", { }).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "[::1", { }).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "http://example.i2p/", { }).IsValid ());
	assert (!ClassifyRequestTarget ("CONNECT", "::1:443", { }).IsValid ());
}

/* The proxy consumes hop-by-hop and proxy-disclosure headers. */
void TestHopByHopStripMatrix ()
{
	using i2p::proxy::IsHopByHopHeaderName;
	using i2p::proxy::IsNTLMAuthorizationValue;
	using i2p::proxy::IsProxyDisclosureHeaderName;
	using i2p::proxy::StripHopByHopHeaders;

	for (const char * name : { "Connection", "connection", "Keep-Alive", "Proxy-Authenticate", "Proxy-Authorization",
			 "Proxy-Connection", "TE", "te", "Trailer" })
		assert (IsHopByHopHeaderName (name));
	for (const char * name :
		{ "Content-Length", "Transfer-Encoding", "Host", "Upgrade", "Authorization", "Proxy-Foo", "TE2", "Trailers" })
		assert (!IsHopByHopHeaderName (name));

	for (const char * name :
		{ "X-Forwarded-For", "x-forwarded-proto", "X-Real-IP", "Client-IP", "X-Originating-IP", "Forwarded" })
		assert (IsProxyDisclosureHeaderName (name));
	for (const char * name : { "Content-Length", "Referer", "X-Requested-With" })
		assert (!IsProxyDisclosureHeaderName (name));

	assert (IsNTLMAuthorizationValue ("NTLM TlRMTVNTUAAB"));
	assert (IsNTLMAuthorizationValue ("ntlm"));
	assert (IsNTLMAuthorizationValue ("  NTLM x"));
	assert (!IsNTLMAuthorizationValue ("Bearer ntlm"));
	assert (!IsNTLMAuthorizationValue ("NTLMx"));
	assert (!IsNTLMAuthorizationValue ("Digest username=\"ntlm\""));

	i2p::http::HTTPReq req;
	const std::string raw = "GET http://example.i2p/ HTTP/1.1\r\n"
							"Host: example.i2p\r\n"
							"Connection: keep-alive\r\n"
							"Keep-Alive: timeout=5\r\n"
							"TE: trailers\r\n"
							"Trailer: X-Checksum\r\n"
							"Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"
							"Proxy-Connection: keep-alive\r\n"
							"Proxy-Authenticate: Basic realm=\"x\"\r\n"
							"X-Forwarded-For: 10.0.0.1\r\n"
							"X-Real-IP: 10.0.0.1\r\n"
							"Client-IP: 10.0.0.1\r\n"
							"X-Originating-IP: 10.0.0.1\r\n"
							"Content-Length: 0\r\n"
							"Transfer-Encoding: chunked\r\n"
							"Upgrade: websocket\r\n"
							"\r\n";
	assert (req.parse (raw) > 0);
	assert (StripHopByHopHeaders (req) == 11);
	assert (req.GetHeader ("Connection").empty ());
	assert (req.GetHeader ("X-Forwarded-For").empty ());
	assert (req.GetHeader ("X-Real-IP").empty ());
	assert (req.GetHeader ("Proxy-Authorization").empty ());
	// Framing headers are preserved: the body parser depends on them.
	assert (req.GetHeader ("Content-Length") == "0");
	assert (req.GetHeader ("Transfer-Encoding") == "chunked");
	assert (req.GetHeader ("Upgrade") == "websocket");
	// Idempotent.
	assert (StripHopByHopHeaders (req) == 0);
}

/*
 * A hostile Host can never produce markup, and the escaper is
 * bounded.
 */
void TestHtmlEscaping ()
{
	using i2p::proxy::EscapeHTML;
	using i2p::proxy::HTTP_PROXY_MAX_ESCAPED_INPUT;

	assert (EscapeHTML ("example.i2p") == "example.i2p");
	assert (EscapeHTML ("<script>alert(1)</script>") == "&lt;script&gt;alert(1)&lt;/script&gt;");
	assert (EscapeHTML ("a&b") == "a&amp;b");
	assert (EscapeHTML ("\"quoted\"") == "&quot;quoted&quot;");
	assert (EscapeHTML ("it's") == "it&#39;s");
	// Attribute and element terminators are all escaped, so a hostile Host
	// cannot break out of `href="..."`.
	const std::string hostile = "\"><img src=x onerror=alert(1)>";
	const std::string escaped = EscapeHTML (hostile);
	assert (escaped.find ('<') == std::string::npos);
	assert (escaped.find ('>') == std::string::npos);
	assert (escaped.find ('"') == std::string::npos);
	assert (escaped.find ("&lt;") != std::string::npos);

	// C0 controls and DEL are dropped, so a page cannot inject a raw
	// CR/LF.
	assert (EscapeHTML ("a\r\nb") == "ab");
	assert (EscapeHTML (std::string ("a\0b", 3)) == "ab");

	// Valid UTF-8 is preserved, invalid bytes become a replacement
	// reference.
	assert (EscapeHTML ("\xc3\xa9") == "\xc3\xa9");
	assert (EscapeHTML ("\xf0\x9f\x98\x80") == "\xf0\x9f\x98\x80");
	assert (EscapeHTML ("\xff") == "&#xFFFD;");
	// Overlong forms, UTF-16 surrogates and values above U+10FFFF are
	// rejected rather than emitted raw.
	for (const char * invalid : { "\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf0\x80\x80\x80" })
	{
		const std::string sanitized = EscapeHTML (invalid);
		assert (sanitized.find (static_cast<char> (0xc0)) == std::string::npos);
		assert (sanitized.find (static_cast<char> (0xed)) == std::string::npos);
		assert (sanitized.find (static_cast<char> (0xf4)) == std::string::npos);
		assert (sanitized.find (static_cast<char> (0xf0)) == std::string::npos);
		assert (sanitized.find ("&#xFFFD;") != std::string::npos);
	}

	// The escaper is bounded: a 1 MiB Host cannot inflate a page freely.
	assert (EscapeHTML (std::string (HTTP_PROXY_MAX_ESCAPED_INPUT + 100, 'a')).size () == HTTP_PROXY_MAX_ESCAPED_INPUT);
}

/* A configured outproxy URL never appears in a page or a log line. */
void TestOutproxyAffinity ()
{
	using i2p::proxy::OutproxyPool;
	const auto now = OutproxyPool::Clock::time_point { };
	const std::string routes = "http://first.i2p, second.i2p:4444";
	i2p::http::URL route;
	OutproxyPool rotation (routes, false);
	const auto post = i2p::proxy::ClassifyRequestTarget ("POST", "http://one.example/path", "");
	assert (post.IsValid ());
	auto ticket = rotation.Select (post.host, post.port, route, now);
	assert (ticket && route.host == "first.i2p");
	rotation.Report (*ticket, false, now);
	assert (rotation.Select (post.host, post.port, route, now) && route.host == "second.i2p");
	// A failed exit cools down even when host/port affinity is disabled.
	assert (rotation.Select (post.host, post.port, route, now) && route.host == "second.i2p");
	assert (rotation.Select (post.host, post.port, route, now + OutproxyPool::Cooldown) && route.host == "first.i2p");

	OutproxyPool pool (routes, true);
	const auto older = pool.Select (post.host, post.port, route, now);
	const auto newer = pool.Select ("ONE.EXAMPLE.", 80, route, now);
	assert (older && newer && newer->index == older->index && newer->serial > older->serial);
	assert (pool.Select ("two.example", 80, route, now) && route.host == "second.i2p");
	pool.Report (*newer, false, now);
	pool.Report (*older, true, now);
	assert (route.host == "second.i2p"); // no replay on failure
	const auto next = pool.Select ("one.example", 80, route, now);
	assert (next && route.host == "second.i2p");
	pool.Report (*next, false, now);
	assert (!pool.Select ("one.example", 80, route, now));
	assert (pool.Select ("one.example", 80, route, now + OutproxyPool::Cooldown));

	OutproxyPool expiry (routes, true);
	assert (expiry.Select ("one.example", 80, route, now) && route.host == "first.i2p");
	assert (expiry.Select ("one.example", 80, route, now + OutproxyPool::Lifetime) && route.host == "second.i2p");
	OutproxyPool bounded (routes, true);
	for (size_t i = 0; i < OutproxyPool::Capacity; ++i) assert (bounded.Select (std::to_string (i), 80, route, now));
	assert (bounded.Select ("0", 80, route, now) && route.host == "first.i2p");
	assert (bounded.Select ("new", 80, route, now));
	assert (bounded.Select ("new", 443, route, now));
	assert (bounded.Select ("1", 80, route, now) && route.host == "first.i2p");
}

void TestOutproxyGroups ()
{
	using namespace i2p::proxy;
	const auto get = ClassifyRequestTarget ("GET", "http://one.example/", "");
	const auto tls = ClassifyRequestTarget ("CONNECT", "one.example:443", "");
	assert (get.IsValid () && tls.IsValid ());
	OutproxyGroups legacy ("a.i2p,b.i2p", false, { }, { });
	assert (legacy.For (false) == legacy.For (true) && legacy.For (true)->Count () == 2);
	OutproxyGroups split ("common.i2p", true, "http://web.i2p:8080", "socks://[::1]:9050");
	i2p::http::URL route;
	assert (split.For (get.useConnect)->Select (get.host, get.port, route));
	assert (route.host == "web.i2p" && route.port == 8080);
	const auto ticket = split.For (tls.useConnect)->Select (tls.host, tls.port, route);
	assert (ticket && route.host == "::1" && route.port == 9050);
	split.For (true)->Report (*ticket, false);
	assert (!split.For (true)->Select (tls.host, tls.port, route));
	assert (split.For (false)->Select (get.host, get.port, route) && route.host == "web.i2p");
	OutproxyGroups disabled ("common.i2p", false, { }, "");
	assert (disabled.For (false)->Count () == 1 && disabled.For (true)->Count () == 0);
	OutproxyGroups credentials ("a.i2p", false, "http://user:secret@outproxy.i2p:8080", { });
	i2p::http::URL credentialRoute;
	assert (credentials.For (false)->Select (get.host, get.port, credentialRoute));
	assert (credentialRoute.host == "outproxy.i2p" && credentialRoute.port == 8080);
	assert (credentialRoute.user == "user" && credentialRoute.pass == "secret");
	for (const auto * bad : { "ftp://example.i2p", "http://example.org", "socks://example.I2P",
			 "socks://example.i2p.alt", "socks://user:secret@127.0.0.1:9050", "a.i2p,,b.i2p", "a.i2p:0",
			 "b.i2p?query", "socks://[::1]x:9050" })
	{
		bool rejected = false;
		try
		{
			(void)OutproxyGroups ("a.i2p", false, bad, { });
		}
		catch (const std::invalid_argument &)
		{
			rejected = true;
		}
		assert (rejected);
	}
}

void TestOutproxyURLRedaction ()
{
	using i2p::proxy::RedactURLUserInfo;

	assert (RedactURLUserInfo ("http://user:secret@outproxy.i2p:8080") == "http://outproxy.i2p:8080");
	assert (RedactURLUserInfo ("socks://user:secret@127.0.0.1:9050") == "socks://127.0.0.1:9050");
	assert (RedactURLUserInfo ("http://outproxy.i2p:8080") == "http://outproxy.i2p:8080");
	// A credential carried in the query string is dropped as well.
	assert (RedactURLUserInfo ("http://outproxy.i2p/?password=secret") == "http://outproxy.i2p");
	assert (RedactURLUserInfo ("http://outproxy.i2p/path").find ("secret") == std::string::npos);
	// A value without an authority is returned unchanged (bounded).
	assert (RedactURLUserInfo ("outproxy.i2p") == "outproxy.i2p");
	// An unescaped '@' inside a password still leaves only the host, and
	// control bytes are flattened before the value can reach a log line.
	assert (RedactURLUserInfo ("http://user:p@ss@outproxy.i2p:80/?x=1") == "http://outproxy.i2p:80");
	const std::string control = RedactURLUserInfo ("http://host\r\nX: y");
	assert (control.find ('\r') == std::string::npos && control.find ('\n') == std::string::npos);

	for (const char * url : { "http://user:secret@outproxy.i2p/", "socks://user:secret@127.0.0.1:9050",
			 "http://outproxy.i2p/?password=secret" })
	{
		const std::string redacted = RedactURLUserInfo (url);
		assert (redacted.find ("secret") == std::string::npos);
		assert (redacted.find ("user") == std::string::npos);
	}

	// The 502 "unknown outproxy" page is fixed text: no configured URL is
	// interpolated, so an unreachable outproxy cannot leak its credential.
	assert (RedactURLUserInfo ("") == "");
}

void TestAddressHelperParse ()
{
	using i2p::proxy::ExtractAddressHelperParameter;
	using i2p::proxy::IsValidAddressHelperValue;
	i2p::data::IdentHash identity;
	identity.Fill (0);
	uint8_t * bytes = identity;
	bytes[0] = 1;
	bytes[1] = 2;
	bytes[2] = 3;
	const std::string host = identity.ToBase32 () + ".b32.i2p";
	assert (host.size () == 60);
	assert (IsValidAddressHelperValue (host));
	assert (!IsValidAddressHelperValue (""));
	assert (!IsValidAddressHelperValue ("short.b32.i2p"));
	assert (!IsValidAddressHelperValue (host + "/path"));
	assert (!IsValidAddressHelperValue ("prefix" + host));
	assert (!IsValidAddressHelperValue (std::string (i2p::client::MIN_DESTINATION_BASE64_LENGTH - 1, 'A')));
	assert (!IsValidAddressHelperValue (std::string (i2p::client::MAX_DESTINATION_BASE64_LENGTH + 1, 'A')));
	assert (!IsValidAddressHelperValue (" " + host));

	std::string jump;
	bool confirm = false;
	std::string query = "x=1&i2paddresshelper=" + host + "&update=true&y=2";
	assert (ExtractAddressHelperParameter (query, jump, confirm));
	assert (jump == host && confirm && query == "x=1&y=2");
	query = "i2paddresshelper=" + host;
	jump.clear ();
	confirm = true;
	assert (ExtractAddressHelperParameter (query, jump, confirm));
	assert (jump == host && !confirm && query.empty ());

	query = "xi2paddresshelper=" + host;
	assert (!ExtractAddressHelperParameter (query, jump, confirm));

	query = "i2paddresshelper=" + host + "&i2paddresshelper=" + host;
	const auto duplicate = query;
	assert (!ExtractAddressHelperParameter (query, jump, confirm));
	assert (query == duplicate && jump.empty ());

	query = "i2paddresshelper=not-a-destination";
	const auto malformed = query;
	assert (!ExtractAddressHelperParameter (query, jump, confirm));
	assert (query == malformed && jump.empty ());

	query = "i2paddresshelper=" + host + "&i2paddresshelper=";
	assert (!ExtractAddressHelperParameter (query, jump, confirm));
}

void TestDynamicConnectionHeaders ()
{
	using i2p::proxy::StripHopByHopHeaders;
	i2p::http::HTTPReq req;
	const std::string raw = "GET / HTTP/1.1\r\n"
							"Connection: X-Private\r\n"
							"X-Private: secret\r\n"
							"X-Keep: visible\r\n"
							"\r\n";
	assert (req.parse (raw) > 0);
	assert (StripHopByHopHeaders (req) == 2);
	assert (req.GetHeader ("Connection").empty ());
	assert (req.GetHeader ("X-Private").empty ());
	assert (req.GetHeader ("X-Keep") == "visible");
}

void TestBridgeStartupFailure ()
{
	// A proxy can lose startup after publishing its bridge. Teardown
	// through the concrete type must retire only that registration.
	auto owner = std::make_shared<i2p::client::I2PService> ();
	owner->Start ();
	auto socket = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
	auto bridge
		= std::make_shared<i2p::client::I2PTunnelConnection> (owner, socket, std::shared_ptr<i2p::stream::Stream> { });
	auto other = std::make_shared<NullStreamHandler> (owner);
	assert (owner->AddHandler (other));
	assert (owner->AddHandler (bridge));
	assert (owner->GetNumHandlers () == 2);
	bridge->Terminate ();
	assert (owner->GetNumHandlers () == 1);
	bridge->Terminate ();
	assert (owner->GetNumHandlers () == 1);
	owner->RemoveHandler (other);
	assert (owner->GetNumHandlers () == 0);
	owner->Stop ();
}

void TestNullStreamHandlerAccounting ()
{
	// I2PService allocates a transient local destination (no network I/O
	// and no listener) so CreateStream() can return through its normal
	// callback.
	auto owner = std::make_shared<i2p::client::I2PService> ();
	owner->Start ();
	auto handler = std::make_shared<NullStreamHandler> (owner);
	std::weak_ptr<NullStreamHandler> weak = handler;

	assert (owner->AddHandler (handler));
	handler->Handle ();
	assert (handler->CloseCount () == 1);

	// A second completion must not close twice or resurrect the handler.
	handler->Handle ();
	assert (handler->CloseCount () == 1);

	handler.reset ();
	assert (weak.expired ()); // the owner's set no longer accounts for it

	owner->Stop ();
	owner->ClearHandlers (); // safe and idempotent with an empty set
}

class AdmissionHandler final : public i2p::client::I2PServiceHandler
{
public:
	explicit AdmissionHandler (std::shared_ptr<i2p::client::I2PService> owner)
		: I2PServiceHandler (std::move (owner))
	{
	}

	uint64_t AdmissionGeneration () const { return GetAdmissionGeneration (); }

	void Terminate () override
	{
		++terminations;
		auto owner = GetOwner ();
		terminatedOnOwnerExecutor = owner && owner->GetService ().get_executor ().running_in_this_thread ();
		I2PServiceHandler::Terminate ();
	}

	unsigned int terminations = 0;
	bool terminatedOnOwnerExecutor = false;
};

void TestHandlerAdmissionBarrier ()
{
	auto owner = std::make_shared<i2p::client::I2PService> ();
	// A never-started service refuses new handlers.
	auto beforeStart = std::make_shared<AdmissionHandler> (owner);
	assert (!owner->AddHandler (beforeStart));
	assert (!owner->AddHandler (beforeStart, owner->GetHandlerGeneration ()));
	assert (owner->GetNumHandlers () == 0);

	owner->Start ();
	auto prior = std::make_shared<AdmissionHandler> (owner);
	assert (owner->AddHandler (prior));
	const uint64_t generation = prior->AdmissionGeneration ();
	assert (generation != 0 && generation == owner->GetHandlerGeneration ());
	auto duplicate = std::make_shared<AdmissionHandler> (owner);
	assert (owner->AddHandler (duplicate));

	// Stop closes admission before ClearHandlers snapshots the detached
	// handlers; teardown runs on the destination executor.
	owner->Stop ();
	assert (!owner->IsRunning ());
	auto afterStop = std::make_shared<AdmissionHandler> (owner);
	assert (!owner->AddHandler (afterStop));
	assert (owner->GetNumHandlers () == 2);
	owner->ClearHandlers ();
	assert (prior->terminations == 1 && duplicate->terminations == 1);
	assert (prior->terminatedOnOwnerExecutor && duplicate->terminatedOnOwnerExecutor);
	assert (afterStop->terminations == 0 && owner->GetNumHandlers () == 0);

	// A callback from the previous run stays refused while stopped and
	// after restart because the lifecycle generation advanced.
	auto refused = std::make_shared<AdmissionHandler> (owner);
	assert (!owner->AddHandler (refused, generation));
	assert (refused->terminations == 0 && owner->GetNumHandlers () == 0);
	owner->Start ();
	auto stale = std::make_shared<AdmissionHandler> (owner);
	assert (!owner->AddHandler (stale, generation));
	assert (!owner->ReplaceHandler (prior, stale));
	assert (owner->GetNumHandlers () == 0);

	auto fresh = std::make_shared<AdmissionHandler> (owner);
	assert (owner->AddHandler (fresh));
	assert (fresh->AdmissionGeneration () != generation);
	assert (owner->GetNumHandlers () == 1);
	auto successor = std::make_shared<AdmissionHandler> (owner);
	assert (owner->ReplaceHandler (fresh, successor));
	assert (successor->AdmissionGeneration () == owner->GetHandlerGeneration ());
	assert (owner->GetNumHandlers () == 1);
	owner->Stop ();
	owner->ClearHandlers ();
	assert (successor->terminations == 1 && owner->GetNumHandlers () == 0);
}

void TestHandoverRefusalClosesPipe ()
{
	auto owner = std::make_shared<i2p::client::I2PService> ();
	owner->Start ();
	const uint64_t generation = owner->GetHandlerGeneration ();
	owner->Stop ();

	auto upstream = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
	auto downstream = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
	upstream->open (boost::asio::ip::tcp::v4 ());
	downstream->open (boost::asio::ip::tcp::v4 ());
	auto pipe = i2p::client::CreateSocketsPipe (owner, upstream, downstream);
	assert (!owner->AddHandler (pipe, generation));
	pipe->Terminate ();
	assert (!upstream->is_open () && !downstream->is_open ());
	assert (owner->GetNumHandlers () == 0);

	// A stale handover after restart is refused and the caller closes its
	// candidate instead of leaking live endpoints.
	owner->Start ();
	auto restartedUpstream = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
	auto restartedDownstream = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
	restartedUpstream->open (boost::asio::ip::tcp::v4 ());
	restartedDownstream->open (boost::asio::ip::tcp::v4 ());
	auto stalePipe = i2p::client::CreateSocketsPipe (owner, restartedUpstream, restartedDownstream);
	assert (!owner->AddHandler (stalePipe, generation));
	stalePipe->Terminate ();
	assert (!restartedUpstream->is_open () && !restartedDownstream->is_open ());
	assert (owner->GetNumHandlers () == 0);
	owner->Stop ();
}

void TestClearHandlersOnOwnerExecutor ()
{
	auto owner = std::make_shared<i2p::client::I2PService> ();
	owner->Start ();
	auto handler = std::make_shared<AdmissionHandler> (owner);
	assert (owner->AddHandler (handler));
	std::promise<void> done;
	auto future = done.get_future ();
	boost::asio::post (owner->GetService (),
		[owner, handler, &done] ()
		{
			// ClearHandlers from the owning executor must run inline
			// instead of posting and waiting on the same thread.
			owner->Stop ();
			owner->ClearHandlers ();
			try
			{
				done.set_value ();
			}
			catch (const std::future_error &)
			{
			}
		});
	future.wait ();
	assert (handler->terminations == 1);
	assert (handler->terminatedOnOwnerExecutor);
	assert (owner->GetNumHandlers () == 0);
}
}

static void CheckUserAgentRoutes ()
{
	using i2p::proxy::UserAgentPolicy;
	const UserAgentPolicy defaults ("default", "default", false);
	auto changed = defaults;
	for (auto bad : { "original", "default", "custom", "omit\n", "browser\r\n" }) assert (!changed.Select (true, bad));
	assert (changed.Profile (true) == "anonymous" && changed.Profile (false) == "browser");
	assert (changed.Select (false, "anonymous"));
	assert (changed.Select (true, "omit"));
	i2p::http::HTTPReq routed;
	routed.headers.emplace_back ("USER-AGENT", "original");
	assert (changed.Apply (routed, false) && routed.GetHeader ("User-Agent") == "MYOB/6.66 (AN/ON)");
	assert (changed.Apply (routed, true) && routed.headers.empty ());
	assert (changed.Select (true, "browser") && changed.Profile (false) == "anonymous");
	i2p::http::HTTPReq request;
	assert (defaults.Apply (request, true) && request.headers.empty ());
	request.headers.emplace_back ("user-agent", "original");
	assert (defaults.Apply (request, true) && request.GetHeader ("User-Agent") == "MYOB/6.66 (AN/ON)");
	assert (defaults.Apply (request, false) && request.GetHeader ("User-Agent").starts_with ("Mozilla/"));
	const UserAgentPolicy custom ("omit", "default", true);
	request.UpdateHeader ("User-Agent", "original");
	assert (custom.Apply (request, false) && request.GetHeader ("User-Agent") == "original");
	request.headers.emplace_back ("USER-AGENT", "duplicate");
	assert (!custom.Apply (request, true) && !defaults.Apply (request, false));
	request.headers.pop_back ();
	request.UpdateHeader ("User-Agent", "bad\r\nvalue");
	assert (!custom.Apply (request, false));
	request.UpdateHeader ("User-Agent", "original");
	assert (custom.Apply (request, true) && request.headers.empty ());
	request.method = "CONNECT";
	request.headers.emplace_back ("User-Agent", "original");
	assert (custom.Apply (request, false) && request.headers.empty ());
	bool rejected = false;
	try
	{
		(void)UserAgentPolicy ("default", "arbitrary", false);
	}
	catch (const std::invalid_argument &)
	{
		rejected = true;
	}
	assert (rejected);
}

int main ()
{
	CheckUserAgentRoutes ();
	TestHeaderLimitBoundary ();
	TestIncrementalParserAtHeaderLimit ();
	TestOversizedHeaderRejected ();
	TestProxyStatusMapping ();
	TestProxyRoutingPolicy ();
	TestRequestTargetSchemes ();
	TestConnectAuthority ();
	TestHopByHopStripMatrix ();
	TestHtmlEscaping ();
	TestOutproxyURLRedaction ();
	TestAddressHelperParse ();
	TestDynamicConnectionHeaders ();
	TestOutproxyAffinity ();
	TestOutproxyGroups ();
	TestNullStreamHandlerAccounting ();
	TestBridgeStartupFailure ();
	TestHandlerAdmissionBarrier ();
	TestHandoverRefusalClosesPipe ();
	TestClearHandlersOnOwnerExecutor ();
	return 0;
}
