/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HTTPProxy.
 *
 * Declares the HTTP proxy acceptor, the hard 1 MiB cap for an
 * incomplete request header (checked before every append to bound
 * client buffering), the request-target classifier that admits only
 * HTTP(S), the HTML/URL escaping helpers used by every generated page,
 * and the local RFC 7617 Basic plus opt-in RFC 7616 Digest
 * authenticators shared with the SOCKS proxy.
 *
 */

#ifndef HTTP_PROXY_H__
#define HTTP_PROXY_H__

#include <array>
#include <cstddef>
#include <chrono>
#include <list>
#include <optional>
#include <cstdint>
#include <map>
#include <memory>
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "HTTPGzip.h"
#include "I2PService.h"
#include "HTTP.h"

namespace i2p
{
namespace proxy
{
	/// Route-local policy for the outer HTTP request only.
	/// CONNECT never exposes a browser identifier to the proxy.
	class UserAgentPolicy
	{
	public:
		/// Reject unknown profiles before accepting a connection.
		UserAgentPolicy (std::string_view internal, std::string_view external, bool legacy);
		/// Static effective ID, including any legacy pass-through.
		std::string_view Profile (bool internal) const noexcept;
		/// Select one fixed replacement or omission. Invalid edits
		/// leave both routes unchanged. Legacy Original cannot be
		/// reactivated. Caller owns synchronization.
		bool Select (bool internal, std::string_view profile);
		/// Refuse duplicate or malformed values before forwarding.
		bool Apply (i2p::http::HTTPReq & request, bool internal) const;

	private:
		enum class Mode
		{
			Original,
			Anonymous,
			Browser,
			Omit
		};
		static Mode Parse (std::string_view profile, bool internal, bool legacy);
		Mode m_Internal, m_External;
	};

	/*
	 * Hard ceiling for an incomplete HTTP request header accumulated from
	 * a client. It bounds m_recv_buf while the handler is still searching
	 * for the end of headers. The limit is checked before each append, so
	 * a peer cannot grow the buffer past it by sending one byte at a time.
	 */
	constexpr std::size_t HTTP_PROXY_MAX_HEADER_SIZE = 1024 * 1024; // 1 MiB

	/*
	 * A client that opens a connection but never finishes the request
	 * header must not keep a handler (and its socket) allocated
	 * indefinitely. The timer starts when the handler takes the socket and
	 * is cancelled as soon as parsing sees an end-of-headers result.
	 */
	constexpr int HTTP_PROXY_HEADER_TIMEOUT = 30; // seconds

	/*
	 * Upstream (outproxy) connect budget. It covers name resolution, the
	 * TCP connect and the SOCKS5 version/method/request exchange. Every
	 * phase is a cancellable steady_timer; the service thread is never
	 * blocked and an expired phase answers 504 and closes the client.
	 */
	constexpr int HTTP_PROXY_UPSTREAM_TIMEOUT = 30; // seconds

	/*
	 * Budget for the first response header coming back from a destination.
	 * Once the header is complete the connection becomes an opaque pipe,
	 * so the timer only guards the header read.
	 */
	constexpr int HTTP_PROXY_RESPONSE_HEADER_TIMEOUT = 60; // seconds

	/*
	 * @return true when appending @a incoming bytes to a header
	 *         that has no end-of-headers marker yet would exceed
	 *         HTTP_PROXY_MAX_HEADER_SIZE. Only call this while the
	 *         buffered header is still incomplete.
	 */
	inline bool HTTPProxyHeaderLimitExceeded (std::size_t buffered, std::size_t incoming) noexcept
	{
		if (buffered > HTTP_PROXY_MAX_HEADER_SIZE) return true;
		return incoming > HTTP_PROXY_MAX_HEADER_SIZE - buffered;
	}

	/*
	 * @return true when @a host names a clearnet target that must never be
	 *         reached through an outproxy or an upstream proxy: a loopback,
	 *         unspecified, RFC 1918/6598 private, link-local, benchmarking,
	 *         multicast or reserved IPv4 address, the IPv6 equivalents, an
	 *         IPv4 address embedded in an IPv6 literal (`::ffff:127.0.0.1`,
	 *         `::127.0.0.1`, NAT64) or a `localhost` name.
	 *
	 * The classifier only decides reachability of a literal address or
	 * `localhost`; a plain host name is returned as reachable because the
	 * outproxy resolves it (the handler additionally applies
	 * IsRoutableClearnetHost()), and an `.i2p` name must not be passed in
	 * at all. @a host may keep the brackets around an IPv6 literal.
	 *
	 * This is the single implementation shared by the HTTP and SOCKS
	 * proxies: a divergent second copy is how the IPv4-embedded spellings
	 * came to bypass the refusal.
	 */
	bool IsBlockedClearnetTarget (std::string_view host);

	/*
	 * @return true when a clearnet host is allowed to reach an outproxy:
	 *         a dotted name or an IPv6 literal after removing all trailing
	 *         dots. Java I2PTunnelHTTPClient refuses single-label clearnet
	 *         names ("NODOTS, NOI2P") without asking a resolver; this proxy
	 *         keeps that refusal so `intranet`, `intranet.`, `.` and `..`
	 *         are never forwarded for resolution while `example.com.` is.
	 * @a host has no IPv6 brackets when it comes from ClassifyRequestTarget.
	 */
	bool IsRoutableClearnetHost (std::string_view host) noexcept;

	/*
	 * @return true for the reserved local proxy host `proxy.i2p` (ASCII
	 *         case-insensitive, all trailing dots removed). It is served
	 *         from local fixed responses and must never trigger an
	 *         address-book, resolver or outproxy side effect.
	 */
	bool IsLocalProxyHost (std::string_view host) noexcept;

	/*
	 * Stable local reply for `proxy.i2p`. The body, content type and
	 * status are fixed ASCII and never interpolate request data; `/add`
	 * and `/b32` are not implemented as local state-changing actions, so
	 * `/b32` without a query answers Java ERR_ADD (409), `/b32` with an
	 * invalid query answers ERR_B32 (400), and no address-book or
	 * blinding state is mutated.
	 */
	struct ProxyLocalResponse
	{
		int code = 404;
		std::string_view reason = "Not Found";
		std::string_view contentType = "text/plain";
		std::string_view body = "HTTP Proxy local file not found";
		bool cacheable = false;
	};

	/*
	 * Classify the path portion of a `proxy.i2p` request. A query string
	 * is ignored (Java passes it separately and only `/` has no required
	 * parameters). Paths other than `/`, `/add` and `/b32` are 404.
	 */
	ProxyLocalResponse ClassifyLocalProxyRequest (std::string_view path);

	/*
	 * Status for a failed I2P address-book lookup, after normalizing all
	 * trailing dots. Ordinary names, short `.b32.i2p` hosts (<60 total)
	 * and short `.b32.i2p.alt` hosts (<64 total) answer 502 (`dnfh`);
	 * a 52-character b32 label (at the Java lookup threshold, including
	 * a bad alphabet) answers 504 (`nols`); malformed 61..63-character
	 * `.b32.i2p` hosts and other malformed b32 labels answer 400 (`b32`).
	 */
	int HTTPProxyHostNotFoundStatus (std::string_view host) noexcept;

	// Stable status mapping for pages generated by the proxy itself. These
	// values are part of the local HTTP surface and are regression-tested.
	inline constexpr int HTTP_PROXY_STATUS_BAD_REQUEST = 400;
	inline constexpr int HTTP_PROXY_STATUS_FORBIDDEN = 403;
	inline constexpr int HTTP_PROXY_STATUS_PROXY_AUTH_REQUIRED = 407;
	inline constexpr int HTTP_PROXY_STATUS_HEADER_TOO_LARGE = 431;
	inline constexpr int HTTP_PROXY_STATUS_INTERNAL_ERROR = 500;
	inline constexpr int HTTP_PROXY_STATUS_BAD_GATEWAY = 502;
	inline constexpr int HTTP_PROXY_STATUS_SERVICE_UNAVAILABLE = 503;
	inline constexpr int HTTP_PROXY_STATUS_GATEWAY_TIMEOUT = 504;

	enum class HTTPProxyFailure
	{
		BadRequest,
		HeaderTooLarge,
		Internal,
		BadGateway,
		ServiceUnavailable,
		GatewayTimeout
	};

	constexpr int HTTPProxyFailureStatus (HTTPProxyFailure failure)
	{
		switch (failure)
		{
		case HTTPProxyFailure::BadRequest: return HTTP_PROXY_STATUS_BAD_REQUEST;
		case HTTPProxyFailure::HeaderTooLarge: return HTTP_PROXY_STATUS_HEADER_TOO_LARGE;
		case HTTPProxyFailure::Internal: return HTTP_PROXY_STATUS_INTERNAL_ERROR;
		case HTTPProxyFailure::BadGateway: return HTTP_PROXY_STATUS_BAD_GATEWAY;
		case HTTPProxyFailure::ServiceUnavailable: return HTTP_PROXY_STATUS_SERVICE_UNAVAILABLE;
		case HTTPProxyFailure::GatewayTimeout: return HTTP_PROXY_STATUS_GATEWAY_TIMEOUT;
		}
		return HTTP_PROXY_STATUS_INTERNAL_ERROR;
	}

	/*
	 * Generated pages and URL redaction.
	 *
	 * Every value interpolated into a proxy-generated page comes from an
	 * untrusted peer: the `Host` header, the request target, a
	 * jump-service link and the destination host. EscapeHTML() is the
	 * single escaper for text and attribute contexts, so a hostile `Host:
	 * &lt;script&gt;` can never produce markup. Escaping is bounded: input
	 * past HTTP_PROXY_MAX_ESCAPED_INPUT bytes is ignored, and an invalid
	 * UTF-8 byte becomes `&#xFFFD;`, so a generated page cannot grow
	 * arbitrarily from a 1 MiB header.
	 */
	inline constexpr std::size_t HTTP_PROXY_MAX_ESCAPED_INPUT = 2048;

	/*
	 * Escape `&`, `&lt;`, `&gt;`, `"` and `'` (and drop C0 controls, DEL
	 * and any byte that is not part of a valid UTF-8 sequence) for
	 * interpolation into HTML text or a quoted attribute. The result never
	 * contains a character that can terminate an element, an attribute or
	 * a line.
	 */
	std::string EscapeHTML (std::string_view value);

	/*
	 * Reduce a configured URL to a form safe for a log line. The input is
	 * first bounded to 512 bytes. A value with "://" is reduced to
	 * `scheme://host[:port]` with any userinfo removed; path, query and
	 * fragment are dropped because credentials or tokens can also appear
	 * there. A value without "://" is returned unchanged (still bounded
	 * to 512 bytes). This never returns userinfo or query material from
	 * the input.
	 */
	std::string RedactURLUserInfo (std::string_view url);

	/*
	 * Validate an addresshelper value before it reaches the address
	 * book. Only a canonical 52-character lower-case base32 label
	 * followed by the exact `.b32.i2p` suffix, or a complete base64
	 * I2P destination identity in the documented encoded length
	 * range, is accepted. Empty, oversized, padded-with-whitespace
	 * or trailing-suffix values are refused.
	 */
	bool IsValidAddressHelperValue (std::string_view jump);

	/*
	 * Remove every exact `i2paddresshelper` query parameter and any
	 * `update=true` companion from @a query. @a jump receives the
	 * decoded helper value and @a confirm is set when the update
	 * marker was present. The query is modified only when a single
	 * syntactically valid helper value was found; duplicate or
	 * malformed helpers leave it untouched and return false.
	 */
	bool ExtractAddressHelperParameter (std::string & query, std::string & jump, bool & confirm);

	/*
	 * Request hygiene.
	 *
	 * RFC 7230 hop-by-hop headers only apply to a single transport hop and
	 * must be consumed by the proxy. The X-Forwarded-* family is never
	 * forwarded in either direction: a destination or a client must not be
	 * able to attribute a request to an address it did not observe.
	 */
	bool IsHopByHopHeaderName (std::string_view name) noexcept;
	bool IsProxyDisclosureHeaderName (std::string_view name) noexcept;

	/*
	 * Remove hop-by-hop, proxy-only and X-Forwarded-* headers from a
	 * request.
	 * @return the number of removed headers.
	 */
	std::size_t StripHopByHopHeaders (i2p::http::HTTPReq & req);

	/*
	 * @return true for an `Authorization: NTLM ...` value. NTLM
	 *         authenticates the *connection*, not the request, so passing
	 *         it through a proxy would bind the upstream connection to the
	 *         proxy's identity.
	 */
	bool IsNTLMAuthorizationValue (std::string_view value) noexcept;

	/*
	 * Request-target classification.
	 *
	 * The proxy is a forward proxy for HTTP only: `http://` absolute form
	 * and origin form (`GET /path` plus `Host:`) are forwarded, `CONNECT`
	 * is accepted as an opaque HTTPS tunnel, and every other scheme is
	 * refused with 403 before any address-book lookup or outproxy
	 * selection. This mirrors I2P Java
	 * `I2PTunnelHTTPClient.isSupportedAddress()`, which accepts only
	 * `http` and `https`.
	 */
	enum class ProxyTargetError
	{
		None,
		Malformed,
		MissingHost,
		UnsupportedScheme,
		BadPort
	};

	struct ProxyRequestTarget
	{
		/* `http` for absolute/origin form, `https` for CONNECT. */
		std::string scheme;
		/* Host without IPv6 brackets. */
		std::string host;
		uint16_t port = 0;
		/*
		 * Origin-form request target (path plus optional query), never empty.
		 */
		std::string path;
		bool useConnect = false;
		/*
		 * true when the host came from the request target, not from `Host`.
		 */
		bool absolute = false;
		ProxyTargetError error = ProxyTargetError::None;

		bool IsValid () const noexcept { return error == ProxyTargetError::None; }
	};

	/*
	 * @param method       request method, verbatim
	 * @param target       request target, verbatim
	 * @param host_header  the request `Host` value (empty when absent)
	 * @param connectOnly require the exact CONNECT method
	 *
	 * Absolute form requires an `http` scheme; `CONNECT` accepts an
	 * `authority-form` target (`[::1]:443` included) and requires a port.
	 * Origin form takes the host and port from @a host_header and defaults
	 * a missing port to 80. A scheme-less absolute-ish target
	 * (`example.i2p/path`) is still accepted for compatibility with the
	 * previous parser, with port 80.
	 */
	ProxyRequestTarget ClassifyRequestTarget (
		std::string_view method, std::string_view target, std::string_view host_header, bool connectOnly = false);

	/*
	 * Status code for a classification failure: 403 for a scheme, else
	 * 400.
	 */
	constexpr int ProxyTargetErrorStatus (ProxyTargetError error) noexcept
	{
		return error == ProxyTargetError::UnsupportedScheme ? HTTP_PROXY_STATUS_FORBIDDEN
															: HTTP_PROXY_STATUS_BAD_REQUEST;
	}

	/*
	 * Local proxy authentication.
	 *
	 * `httpproxy.auth.type` selects the scheme:
	 *   basic  (default) - RFC 7617 `Basic realm="openi2pd"`; this is the
	 *                      historical behaviour and the default.
	 *   digest - RFC 7616 `qop=auth` with MD5 or SHA-256. `-sess` variants
	 *            and `auth-int` are not advertised.
	 *
	 * The realm is a stable local value ("openi2pd", configurable with
	 * `httpproxy.auth.realm`). I2P Java uses "I2P HTTP Proxy"; the realm
	 * is a local display string and the project identity is kept instead,
	 * so an existing local Basic client keeps working unchanged.
	 *
	 * The same 255-byte field bound and the same constant-time comparison
	 * are used by the SOCKS5 RFC 1929 authenticator, so the HTTP proxy
	 * header owns both. Credentials never leave the process, are never
	 * logged and are never forwarded to a destination or to an outproxy.
	 */

	/*
	 * RFC 1929 ULEN/PLEN ceiling; also the conservative Basic field limit.
	 */
	inline constexpr std::size_t PROXY_AUTH_MAX_FIELD_SIZE = 255;

	/*
	 * Bound for the whole `Proxy-Authorization` value before any decoding.
	 * 4 * ceil((255 + 1 + 255) / 3) = 684 bytes of base64 plus scheme and
	 * padding, so 1 KiB keeps a comfortable margin without allowing
	 * growth.
	 */
	inline constexpr std::size_t PROXY_AUTH_MAX_ENCODED_SIZE = 1024;

	/* Fixed challenge value; part of the local proxy contract. */
	inline constexpr std::string_view HTTP_PROXY_AUTH_CHALLENGE = "Basic realm=\"openi2pd\"";

	/*
	 * Default local realm for both schemes. I2P Java uses "I2P HTTP
	 * Proxy"; the project keeps its own identity so an existing local
	 * Basic client continues to match. `httpproxy.auth.realm` overrides
	 * it.
	 */
	inline constexpr std::string_view HTTP_PROXY_AUTH_REALM = "openi2pd";

	/*
	 * Upper bound for `httpproxy.auth.failuredelay`. The delay is applied
	 * with a timer, never with a blocking sleep on the service thread.
	 */
	inline constexpr std::uint32_t HTTP_PROXY_AUTH_MAX_FAILURE_DELAY_MS = 30000;

	/*
	 * Outcome of a local proxy authentication check. The same enum
	 * describes a parsed `Proxy-Authorization` value and the final
	 * per-request decision, so callers and regressions can distinguish "no
	 * local auth" from every rejection reason without parsing strings.
	 */
	enum class ProxyAuthResult
	{
		/*
		 * No local credential is configured; the request is not
		 * authenticated.
		 */
		NotRequired,
		/*
		 * The value parsed as Basic and matched the configured credential.
		 */
		Accepted,
		/*
		 * No `Proxy-Authorization` header (or an empty value) was supplied.
		 */
		Missing,
		/*
		 * More than one `Proxy-Authorization` header: ambiguous, so rejected.
		 */
		Duplicate,
		/* The value, or the decoded field, exceeds the documented bound. */
		TooLarge,
		/*
		 * A syntactically valid scheme other than Basic (for example Digest).
		 */
		UnsupportedScheme,
		/*
		 * Broken syntax, broken base64, or a missing/empty user or password.
		 */
		Malformed,
		/* Well-formed credentials that do not match the configured ones. */
		BadCredentials
	};

	constexpr bool ProxyAuthAllowed (ProxyAuthResult result) noexcept
	{
		return result == ProxyAuthResult::Accepted || result == ProxyAuthResult::NotRequired;
	}

	/* Short stable log label. It never contains credential material. */
	constexpr std::string_view ProxyAuthResultName (ProxyAuthResult result) noexcept
	{
		switch (result)
		{
		case ProxyAuthResult::NotRequired: return "not required";
		case ProxyAuthResult::Accepted: return "accepted";
		case ProxyAuthResult::Missing: return "missing header";
		case ProxyAuthResult::Duplicate: return "duplicate header";
		case ProxyAuthResult::TooLarge: return "field too large";
		case ProxyAuthResult::UnsupportedScheme: return "unsupported scheme";
		case ProxyAuthResult::Malformed: return "malformed value";
		case ProxyAuthResult::BadCredentials: return "bad credentials";
		}
		return "unknown";
	}

	/*
	 * Compare two credential fields without an early exit on the first
	 * mismatching byte. The loop always runs over the longer of the two
	 * strings; the length itself is not treated as a secret, but a length
	 * difference is still folded into the result.
	 */
	inline bool ProxySecretEquals (std::string_view expected, std::string_view provided) noexcept
	{
		const std::size_t length = expected.size () > provided.size () ? expected.size () : provided.size ();
		unsigned char difference = static_cast<unsigned char> (expected.size () != provided.size ());
		for (std::size_t i = 0; i < length; ++i)
		{
			const unsigned char a = i < expected.size () ? static_cast<unsigned char> (expected[i]) : 0;
			const unsigned char b = i < provided.size () ? static_cast<unsigned char> (provided[i]) : 0;
			difference = static_cast<unsigned char> (difference | (a ^ b));
		}
		return difference == 0;
	}

	/*
	 * Strictly decode an RFC 7617 Basic credential value.
	 *
	 * @param value    the `Proxy-Authorization` header value, verbatim
	 * @param user     receives the decoded username on success
	 * @param password receives the decoded password on success
	 * @return ProxyAuthResult::Accepted when the value is `Basic`
	 *         followed by standard-alphabet base64 of `user ":" password`
	 *         with both fields in 1..PROXY_AUTH_MAX_FIELD_SIZE bytes;
	 *         otherwise the rejection reason.
	 *
	 * The I2P codec (`i2p::data::Base64ToByteStream`) uses the URL-safe
	 * `-`/`~` alphabet and therefore cannot be used here. Nothing is
	 * logged.
	 */
	ProxyAuthResult ProxyBasicAuthDecode (std::string_view value, std::string & user, std::string & password);

	/*
	 * Local HTTP proxy credential. `enabled` is the operator's intent;
	 * when it is set but a field is empty or oversized,
	 * HasUsableCredentials() is false and every request is rejected (fail
	 * closed) instead of falling back to an unauthenticated proxy.
	 */
	struct ProxyBasicAuth
	{
		bool enabled = false;
		std::string username;
		std::string password;

		bool IsEnabled () const noexcept { return enabled; }

		bool HasUsableCredentials () const noexcept
		{
			return enabled && !username.empty () && !password.empty () && username.size () <= PROXY_AUTH_MAX_FIELD_SIZE
				&& password.size () <= PROXY_AUTH_MAX_FIELD_SIZE;
		}

		/*
		 * @param value the `Proxy-Authorization` value, already extracted by
		 *   the caller (empty when absent)
		 * @param occurrences how many
		 *                    `Proxy-Authorization` headers the request
		 *                    carried; more than one is always rejected
		 */
		ProxyAuthResult Verify (std::string_view value, std::size_t occurrences) const;
	};

	/*
	 * Remove every credential-bearing `Proxy-*` request header, including
	 * `Proxy-Authorization`, case-insensitively.
	 * @return the number of removed headers.
	 */
	std::size_t HTTPProxyStripCredentials (i2p::http::HTTPReq & req);

	/*
	 * Bounded `407 Proxy Authentication Required` response with the Basic
	 * challenge and `Connection: close`. The realm is escaped into a
	 * quoted string; the default overload uses HTTP_PROXY_AUTH_REALM.
	 */
	std::string HTTPProxyAuthChallengeResponse ();
	std::string HTTPProxyAuthChallengeResponse (std::string_view realm);

	/*
	 * RFC 7616 Digest authentication (server side, opt-in).
	 *
	 * Only `qop=auth` is advertised and accepted; `auth-int`, `MD5-sess`,
	 * `SHA-256-sess` and `SHA-512-256` are refused, and a request without
	 * a `qop` is refused because the proxy always advertises one. The
	 * verifier keeps a bounded nonce cache: 1024 entries, one hour, and a
	 * increasing `nc` per nonce and user. It is the local equivalent of
	 * I2P Java `I2PTunnelHTTPClientBase` `NonceInfo`/`verifyNonce` (which
	 * uses a per-nonce bit set); a monotonic counter also rejects
	 * reordering.
	 *
	 * Digest never weakens Basic: either scheme is verified independently
	 * and a rejection is fail-closed. Neither the password nor any
	 * `response`, `cnonce` or `nc` value is ever logged or echoed.
	 */
	enum class ProxyAuthScheme
	{
		/* No local credential is configured. */
		None,
		Basic,
		Digest
	};

	std::string_view ProxyAuthSchemeName (ProxyAuthScheme scheme) noexcept;

	/*
	 * RFC 7616 digest algorithm selector: only MD5 and SHA-256 are
	 * supported.
	 */
	enum class ProxyDigestAlgorithm
	{
		Md5,
		Sha256,
		Unsupported
	};

	/*
	 * Lower-case hex H() over @a data. Empty when the provider is
	 * unavailable.
	 */
	std::string ProxyDigestHashHex (std::string_view data, ProxyDigestAlgorithm algorithm);

	/*
	 * Bounded parse of a `Digest ...` credential value (RFC 7616 section
	 * 3.4).
	 */
	struct ProxyDigestCredentials
	{
		std::string username, realm, nonce, uri, qop, nc, cnonce, response, opaque;
		std::string algorithm; // empty when the parameter is absent (MD5)
		bool hasAlgorithm = false;
	};

	/*
	 * @return false when the value is not `Digest`, when a parameter is
	 *   duplicated or oversized, or when the quoting is not a well-formed
	 *   RFC 7230 quoted-string.
	 */
	bool ParseProxyDigestCredentials (std::string_view value, ProxyDigestCredentials & credentials);

	enum class ProxyDigestResult
	{
		Accepted,
		Missing,
		Duplicate,
		Malformed,
		UnsupportedScheme,
		UnsupportedAlgorithm,
		BadRealm,
		BadQop,
		/* The nonce is unknown or expired: answer 407 with `stale=true`. */
		StaleNonce,
		/* The `opaque` value is not the one issued with this nonce. */
		BadNonce,
		/* A valid `nc` was already used (replay) or went backwards. */
		Replayed,
		BadCredentials
	};

	constexpr bool ProxyDigestAllowed (ProxyDigestResult result) noexcept
	{
		return result == ProxyDigestResult::Accepted;
	}

	constexpr bool ProxyDigestStale (ProxyDigestResult result) noexcept
	{
		return result == ProxyDigestResult::StaleNonce;
	}

	/* Short stable log label. It never contains credential material. */
	std::string_view ProxyDigestResultName (ProxyDigestResult result) noexcept;

	/*
	 * Nonce lifetime and cache bound, matching I2P Java
	 * MAX_NONCE_AGE/MAX_NONCE_COUNT.
	 */
	inline constexpr std::int64_t PROXY_DIGEST_NONCE_LIFETIME_MS = 60 * 60 * 1000;
	inline constexpr std::size_t PROXY_DIGEST_MAX_NONCES = 1024;
	/* RFC 7616 nonce-count is exactly eight lower-case hex digits. */
	inline constexpr std::size_t PROXY_DIGEST_NC_LENGTH = 8;
	inline constexpr std::size_t PROXY_DIGEST_MAX_PARAM_SIZE = PROXY_AUTH_MAX_ENCODED_SIZE;

	/*
	 * Local Digest credential plus its nonce cache. The configured fields
	 * are immutable after Prepare(); the cache is mutex-guarded because
	 * every accepted connection shares this object through the acceptor.
	 */
	class ProxyDigestAuth
	{
	public:
		static constexpr size_t MaxAccounts = 64;
		~ProxyDigestAuth ();
		struct NonceState
		{
			std::int64_t expiresMs = 0;
			std::array<std::uint32_t, MaxAccounts> lastNc { };
			std::string opaque;
		};

		bool enabled = false;
		std::string username;
		std::string password;
		std::string realm = "openi2pd";

		/*
		 * Validate the configuration and precompute H(A1) for both
		 * algorithms.
		 * @return false when the credential or the realm is unusable; the
		 *   caller must then deny every request (fail closed).
		 */
		bool Prepare ();

		bool IsEnabled () const noexcept { return enabled; }
		bool HasUsableCredentials () const noexcept { return m_Prepared || UsesAccounts (); }
		bool UsesAccounts () const noexcept { return m_Count.load () != 0; }
		size_t AccountCount () const noexcept { return m_Count.load (); }

		/// Replace every account and retire all challenges under
		/// one lock. Malformed input preserves the live policy.
		bool ReplaceAccounts (std::string_view records);
		/// Check one local Basic header against the current policy.
		ProxyAuthResult VerifyBasicAccount (std::string_view value, size_t occurrences);

		/*
		 * Issue a fresh nonce for a challenge.
		 * @return false when the CSPRNG is unavailable; the caller must then
		 *   deny the request instead of advertising an unverifiable nonce.
		 */
		bool NewChallenge (std::int64_t nowMs, std::string & nonce, std::string & opaque);

		/*
		 * Insert a specific nonce, for a regression vector or for a nonce the
		 * caller generated elsewhere. Same bounds as NewChallenge().
		 */
		void SeedNonce (std::string nonce, std::string opaque, std::int64_t nowMs);

		/*
		 * Verify one `Proxy-Authorization` value against @a method (needed
		 * for H(A2)) at @a nowMs.
		 */
		ProxyDigestResult Verify (
			std::string_view value, std::string_view method, std::int64_t nowMs, std::string_view requestUri = { });

		std::size_t NonceCount () const;

	private:
		void PurgeExpiredLocked (std::int64_t nowMs);
		struct Account
		{
			std::string name, ha1;
			~Account ();
		};
		bool AdmitAttemptLocked ();
		std::chrono::steady_clock::time_point m_Reset { };
		unsigned m_Failures = 0;
		std::vector<std::unique_ptr<Account>> m_Accounts;
		std::atomic<size_t> m_Count { 0 };

		std::string m_Ha1Md5, m_Ha1Sha256;
		bool m_Prepared = false;
		mutable std::mutex m_Mutex;
		std::map<std::string, NonceState> m_Nonces;
	};

	/* One `Proxy-Authenticate: Digest ...` value (one algorithm). */
	std::string HTTPProxyDigestChallenge (std::string_view realm, std::string_view nonce, std::string_view opaque,
		ProxyDigestAlgorithm algorithm, bool stale);

	/*
	 * Bounded 407 page. Only legacy credentials support MD5.
	 */
	std::string HTTPProxyDigestChallengeResponse (
		std::string_view realm, std::string_view nonce, std::string_view opaque, bool stale, bool sha256Only = false);

	/// One browser socket can reuse only this exact direct I2P
	/// authority. No queued request or stream belongs to the record.
	struct BrowserSequence
	{
		std::string host;
		uint16_t port = 0;
		std::string destination;
		size_t remaining = 8 * 1024 * 1024;
		unsigned requests = 0;

		/// Charge a GET header and pin its resolved identity once.
		/// The handler serializes all access and rejects a mismatch.
		bool Admit (const ProxyRequestTarget & target, std::string_view label, size_t bytes)
		{
			if (!target.IsValid () || target.useConnect || target.host.empty () || !target.port || label.empty ()
				|| remaining < bytes || requests >= 8)
				return false;
			if (requests && (target.host != host || target.port != port || label != destination)) return false;
			host = target.host;
			port = target.port;
			destination.assign (label);
			remaining -= bytes;
			++requests;
			return true;
		}
	};

	/// Per-listener routing state. No host or URL leaves this pool
	/// in a result ticket. All mutable state shares one mutex.
	class OutproxyPool
	{
	public:
		using Clock = std::chrono::steady_clock;
		struct Ticket
		{
			size_t index;
			uint64_t serial;
		};
		static constexpr size_t Capacity = 128;
		static constexpr auto Lifetime = std::chrono::minutes (10);
		static constexpr auto Cooldown = std::chrono::seconds (30);
		OutproxyPool (const std::string & urls, bool affinity, bool strict = false);
		~OutproxyPool ();
		/// Select once after authorization and target validation.
		/// Return no ticket if no route is currently available.
		std::optional<Ticket> Select (
			std::string_view host, uint16_t port, i2p::http::URL & route, Clock::time_point now = Clock::now ());
		/// Report connection establishment once to the issuing
		/// pool. Older completions cannot reverse newer results.
		/// Failed exits cool down in every pool; only an affinity
		/// pool retains host/port bindings.
		void Report (Ticket ticket, bool success, Clock::time_point now = Clock::now ());
		size_t Count () const noexcept { return m_Urls.size (); }

	private:
		struct Health
		{
			uint64_t last = 0;
			Clock::time_point retry = Clock::time_point::min ();
		};
		struct Binding
		{
			std::string host;
			uint16_t port;
			size_t index;
			Clock::time_point expiry;
		};
		const bool m_Affinity;
		std::vector<std::string> m_Urls;
		std::mutex m_Mutex;
		size_t m_Next = 0;
		uint64_t m_Serial = 0;
		std::vector<Health> m_Health;
		std::list<Binding> m_Cache;
	};

	/// An omitted group inherits the legacy pool. An explicit
	/// empty group disables external forwarding for that method.
	struct OutproxyGroups
	{
		OutproxyGroups (const std::string & common, bool affinity, const std::optional<std::string> & http,
			const std::optional<std::string> & connect);
		std::shared_ptr<OutproxyPool> For (bool connect) const { return connect ? m_Connect : m_HTTP; }

	private:
		std::shared_ptr<OutproxyPool> m_HTTP, m_Connect;
	};

	/*
	 * Authentication configuration scope for a proxy listener.
	 *
	 * Global loads the process-wide `httpproxy.auth.*` /
	 * `socksproxy.auth.*` options and, for HTTP, the shared `http.auth`
	 * account policy. This preserves the built-in proxies and the paired
	 * `httpbidirserver` listener. Section starts with authentication
	 * disabled and no global accounts; explicit tunnel sections supply
	 * their own `auth.*` values through SetBasicAuth()/SetAuth().
	 */
	enum class ProxyAuthScope
	{
		Global,
		Section
	};

	/// HTTP forward proxy listener. Each accepted handler receives the
	/// local authentication configuration and selects an I2P destination
	/// or configured outproxy; the base acceptor owns the handler
	/// registry.
	class HTTPProxy : public i2p::client::TCPIPAcceptor
	{
	public:
		HTTPProxy (const std::string & name, const std::string & address, uint16_t port, const std::string & outproxy,
			bool addresshelper, bool senduseragent, std::shared_ptr<i2p::client::ClientDestination> localDestination,
			bool affinity = false, const std::optional<std::string> & http = { },
			const std::optional<std::string> & connect = { }, ProxyAuthScope authScope = ProxyAuthScope::Global);
		HTTPProxy (const std::string & name, const std::string & address, uint16_t port,
			std::shared_ptr<i2p::client::ClientDestination> localDestination = nullptr)
			: HTTPProxy (name, address, port, "", true, false, localDestination) { };
		/// Cleanses the configured credential copy before release.
		~HTTPProxy ();

		/// Retain this listener's routing policy for one request.
		std::shared_ptr<OutproxyPool> Routes (bool connect) const { return m_Routes.For (connect); }
		/// Restrict this listener before publication.
		void SetConnectOnly ()
		{
			m_ConnectOnly = true;
			m_Addresshelper = false;
		}
		/// Enable bounded reuse of the browser socket before Start.
		void EnableBrowserReuse () { m_BrowserReuse = true; }
		bool BrowserReuse () const { return m_BrowserReuse && !m_ConnectOnly; }
		/// Count subsequent requests admitted to a fresh I2P stream.
		void RecordReuse () { m_ReuseCount.fetch_add (1, std::memory_order_relaxed); }
		uint64_t ReuseCount () const { return m_ReuseCount.load (std::memory_order_relaxed); }
		bool IsConnectOnly () const { return m_ConnectOnly; }
		std::shared_ptr<i2p::client::HTTPGzipStats> HTTPCompression () const override
		{
			return m_ConnectOnly || m_AuthScheme != ProxyAuthScheme::None ? nullptr : m_Compression;
		}
		bool GetHelperSupport () const { return m_Addresshelper; }
		/// Snapshot both routes for the lifetime of a new handler.
		UserAgentPolicy UserAgents () const
		{
			std::lock_guard lock (m_UserAgentMutex);
			return m_UserAgents;
		}
		/// Apply one route edit to future connection snapshots.
		bool SelectUserAgent (bool internal, std::string_view profile)
		{
			if (m_ConnectOnly) return false;
			std::lock_guard lock (m_UserAgentMutex);
			return m_UserAgents.Select (internal, profile);
		}

		/*
		 * Local authentication state. In the default Global scope the
		 * constructor reads `httpproxy.auth.type` (basic|digest),
		 * `httpproxy.auth.enabled`, `httpproxy.auth.username`,
		 * `httpproxy.auth.password`, `httpproxy.auth.realm` and
		 * `httpproxy.auth.failuredelay`; a programmatic caller may
		 * override the Basic credential with SetBasicAuth() before
		 * Start() unless accounts are enabled. New connections pick up
		 * the new value; handlers already accepted keep the credential
		 * they started with.
		 */
		const ProxyBasicAuth & GetBasicAuth () const { return m_Auth; }
		void SetBasicAuth (std::string username, std::string password);
		/// Configure a single local Digest credential for a section.
		/// Call SetAuthRealm() first when the default realm is not desired.
		void SetDigestAuth (std::string username, std::string password);
		/// Validate and set the Basic/Digest realm for future handlers.
		void SetAuthRealm (std::string realm);
		/// Set the bounded non-blocking authentication failure delay.
		void SetAuthFailureDelay (std::uint32_t milliseconds);

		/// Count shared HTTP accounts. Zero means no active policy.
		static size_t AccountCount ();
		/// Reload the fixed local file across all HTTP listeners.
		/// Returns false when inactive or rejected. Established
		/// streams retain their previous authorization.
		static bool ReloadAccounts ();

		ProxyAuthScheme GetAuthScheme () const { return m_AuthScheme; }
		/* Shared so every handler uses one bounded nonce cache. */
		const std::shared_ptr<ProxyDigestAuth> & GetDigestAuth () const { return m_DigestAuth; }
		/* Realm used by the Basic and Digest challenges. */
		const std::string & GetAuthRealm () const { return m_AuthRealm; }
		/* Non-blocking authentication failure delay in milliseconds. */
		std::uint32_t GetAuthFailureDelayMs () const { return m_AuthFailureDelayMs; }

	protected:
		// Implements TCPIPAcceptor
		std::shared_ptr<i2p::client::I2PServiceHandler> CreateHandler (
			std::shared_ptr<boost::asio::ip::tcp::socket> socket) override;
		const char * GetName () const override { return m_Name.c_str (); }

	private:
		/// Load process-wide authentication and `http.auth` accounts.
		void ConfigureGlobalAuth ();
		std::string m_Name;
		const OutproxyGroups m_Routes;
		bool m_Addresshelper;
		const std::shared_ptr<i2p::client::HTTPGzipStats> m_Compression
			= std::make_shared<i2p::client::HTTPGzipStats> ();
		mutable std::mutex m_UserAgentMutex;
		UserAgentPolicy m_UserAgents;
		bool m_ConnectOnly = false, m_BrowserReuse = false;
		std::atomic<uint64_t> m_ReuseCount { 0 };
		ProxyBasicAuth m_Auth;
		ProxyAuthScheme m_AuthScheme = ProxyAuthScheme::None;
		std::shared_ptr<ProxyDigestAuth> m_DigestAuth;
		std::string m_AuthRealm = std::string (HTTP_PROXY_AUTH_REALM);
		std::uint32_t m_AuthFailureDelayMs = 0;
	};
} // http
} // i2p

#endif
