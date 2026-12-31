/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test proxy auth.
 *
 * Exercises local HTTP proxy Basic and Digest authentication (parsing,
 * bounds, constant time comparison, 407 challenges, nonce
 * replay/staleness and no credential forwarding), the shared
 * loopback/private clearnet target classifier and the SOCKS5 RFC 1929
 * authenticator with its method-selection state machine. POSIX builds
 * additionally exercise the loopback SOCKS local-upstream asynchronous
 * reply, coalesced payload, authentication failure and timeout paths.
 *
 */

#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <boost/asio.hpp>
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
#include <boost/asio/local/stream_protocol.hpp>
#ifdef _WIN32
#include <windows.h>
#endif
#endif

#include "Config.h"
#include "Destination.h"
#include "HTTP.h"
#include "I2PService.h"
#include "HTTPProxy.h"
#include "Identity.h"
#include "SOCKS.h"
#include "Socks5.h"
#include "io-context-drain.h"

namespace
{
using i2p::proxy::HTTP_PROXY_AUTH_CHALLENGE;
using i2p::proxy::HTTP_PROXY_AUTH_REALM;
using i2p::proxy::HTTP_PROXY_STATUS_PROXY_AUTH_REQUIRED;
using i2p::proxy::HTTPProxyAuthChallengeResponse;
using i2p::proxy::HTTPProxyDigestChallengeResponse;
using i2p::proxy::HTTPProxyStripCredentials;
using i2p::proxy::ParseProxyDigestCredentials;
using i2p::proxy::PROXY_AUTH_MAX_ENCODED_SIZE;
using i2p::proxy::PROXY_AUTH_MAX_FIELD_SIZE;
using i2p::proxy::PROXY_DIGEST_MAX_NONCES;
using i2p::proxy::PROXY_DIGEST_NONCE_LIFETIME_MS;
using i2p::proxy::ProxyAuthAllowed;
using i2p::proxy::ProxyAuthResult;
using i2p::proxy::ProxyBasicAuth;
using i2p::proxy::ProxyBasicAuthDecode;
using i2p::proxy::ProxyDigestAlgorithm;
using i2p::proxy::ProxyDigestAuth;
using i2p::proxy::ProxyDigestCredentials;
using i2p::proxy::ProxyDigestHashHex;
using i2p::proxy::ProxyDigestResult;
using i2p::proxy::ProxyDigestResultName;
using i2p::proxy::ProxySecretEquals;
using i2p::proxy::SOCKS_AUTH_MAX_FIELD_SIZE;
using i2p::proxy::SOCKSAuthMethodChoice;
using i2p::proxy::SOCKSChooseAuthMethod;
using i2p::proxy::SOCKSUserPassAuth;
using i2p::proxy::SOCKSUserPassFieldValid;

/*
 * RFC 4648 standard-alphabet encoder for the test vectors. The
 * production decoder is deliberately independent of the I2P URL-safe
 * codec, so the test must not use i2p::data::ByteStreamToBase64 either.
 */
std::string EncodeStandardBase64 (std::string_view input)
{
	static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	out.reserve ((input.size () + 2) / 3 * 4);
	std::size_t i = 0;
	while (i + 3 <= input.size ())
	{
		const std::uint32_t v = (static_cast<std::uint32_t> (static_cast<unsigned char> (input[i])) << 16)
			| (static_cast<std::uint32_t> (static_cast<unsigned char> (input[i + 1])) << 8)
			| static_cast<std::uint32_t> (static_cast<unsigned char> (input[i + 2]));
		out.push_back (alphabet[(v >> 18) & 0x3f]);
		out.push_back (alphabet[(v >> 12) & 0x3f]);
		out.push_back (alphabet[(v >> 6) & 0x3f]);
		out.push_back (alphabet[v & 0x3f]);
		i += 3;
	}
	const std::size_t rest = input.size () - i;
	if (rest == 1)
	{
		const std::uint32_t v = static_cast<std::uint32_t> (static_cast<unsigned char> (input[i])) << 16;
		out.push_back (alphabet[(v >> 18) & 0x3f]);
		out.push_back (alphabet[(v >> 12) & 0x3f]);
		out.append ("==");
	}
	else if (rest == 2)
	{
		const std::uint32_t v = (static_cast<std::uint32_t> (static_cast<unsigned char> (input[i])) << 16)
			| (static_cast<std::uint32_t> (static_cast<unsigned char> (input[i + 1])) << 8);
		out.push_back (alphabet[(v >> 18) & 0x3f]);
		out.push_back (alphabet[(v >> 12) & 0x3f]);
		out.push_back (alphabet[(v >> 6) & 0x3f]);
		out.push_back ('=');
	}
	return out;
}

std::string BasicHeader (std::string_view user, std::string_view password)
{
	std::string raw (user);
	raw.push_back (':');
	raw.append (password);
	return "Basic " + EncodeStandardBase64 (raw);
}

ProxyBasicAuth MakeAuth (std::string user, std::string password)
{
	ProxyBasicAuth auth;
	auth.enabled = true;
	auth.username = std::move (user);
	auth.password = std::move (password);
	return auth;
}

void SetStringOption (const char * name, const std::string & value)
{
	i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false));
}

void SetBoolOption (const char * name, bool value)
{
	i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false));
}

struct ProxyAuthFixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> destination;

	ProxyAuthFixture ()
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	}

	~ProxyAuthFixture ()
	{
		service.stop ();
		destination->Stop ();
		destination.reset ();
		i2p::test::DrainReadyHandlers (service);
	}
};

void TestProxyAuthScopeMatrix ()
{
	ProxyAuthFixture fixture;

	SetBoolOption ("httpproxy.auth.enabled", true);
	SetStringOption ("httpproxy.auth.type", "basic");
	SetStringOption ("httpproxy.auth.username", "global-http");
	SetStringOption ("httpproxy.auth.password", "global-http-pass");
	SetStringOption ("httpproxy.auth.realm", "global-realm");
	SetStringOption ("httpproxy.auth.failuredelay", "250");
	SetBoolOption ("httpproxy.auth.accounts", false);

	// Global scope (built-in proxy and paired httpbidirserver) keeps
	// reading httpproxy.auth.*.
	{
		i2p::proxy::HTTPProxy global ("global-http", "127.0.0.1", 0, "", false, false, fixture.destination);
		assert (global.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Basic);
		assert (global.GetBasicAuth ().IsEnabled ());
		assert (global.GetBasicAuth ().username == "global-http");
		assert (global.GetBasicAuth ().password == "global-http-pass");
		assert (global.GetAuthRealm () == "global-realm");
		assert (global.GetAuthFailureDelayMs () == 250);
	}

	// A section with auth.enabled=false starts unauthenticated and does
	// not inherit global credentials, realm or failure delay.
	{
		i2p::proxy::HTTPProxy section ("section-http", "127.0.0.1", 0, "", false, false, fixture.destination, false,
			std::nullopt, std::nullopt, i2p::proxy::ProxyAuthScope::Section);
		assert (section.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::None);
		assert (!section.GetBasicAuth ().IsEnabled ());
		assert (section.GetBasicAuth ().username.empty ());
		assert (section.GetBasicAuth ().password.empty ());
		assert (section.GetAuthRealm () == HTTP_PROXY_AUTH_REALM);
		assert (section.GetAuthFailureDelayMs () == 0);

		// auth.enabled=true with section credentials uses only those.
		section.SetAuthRealm ("section-realm");
		section.SetAuthFailureDelay (120);
		section.SetBasicAuth ("section-http", "section-http-pass");
		assert (section.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Basic);
		assert (section.GetBasicAuth ().IsEnabled ());
		assert (section.GetBasicAuth ().username == "section-http");
		assert (section.GetBasicAuth ().password == "section-http-pass");
		assert (section.GetAuthRealm () == "section-realm");
		assert (section.GetAuthFailureDelayMs () == 120);

		i2p::proxy::HTTPProxy digestSection ("section-digest", "127.0.0.1", 0, "", false, false, fixture.destination,
			false, std::nullopt, std::nullopt, i2p::proxy::ProxyAuthScope::Section);
		digestSection.SetAuthRealm ("digest-realm");
		digestSection.SetDigestAuth ("digest-user", "digest-pass");
		assert (digestSection.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Digest);
		assert (digestSection.GetDigestAuth ());
		assert (digestSection.GetDigestAuth ()->HasUsableCredentials ());
		assert (digestSection.GetAuthRealm () == "digest-realm");
	}

	// Conflicting global account configuration must not affect a section
	// listener or block its explicit Basic credential. Global scope still
	// rejects the conflicting configuration as before.
	SetBoolOption ("httpproxy.auth.accounts", true);
	SetStringOption ("httpproxy.auth.username", "conflict");
	{
		bool rejected = false;
		try
		{
			i2p::proxy::HTTPProxy global ("global-accounts", "127.0.0.1", 0, "", false, false, fixture.destination);
		}
		catch (const std::invalid_argument &)
		{
			rejected = true;
		}
		assert (rejected);
	}
	{
		i2p::proxy::HTTPProxy section ("section-accounts", "127.0.0.1", 0, "", false, false, fixture.destination, false,
			std::nullopt, std::nullopt, i2p::proxy::ProxyAuthScope::Section);
		assert (section.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::None);
		assert (!section.GetBasicAuth ().IsEnabled ());
		section.SetBasicAuth ("section-http", "section-http-pass");
		assert (section.GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Basic);
		assert (section.GetBasicAuth ().username == "section-http");
	}

	SetBoolOption ("socksproxy.auth.enabled", true);
	SetStringOption ("socksproxy.auth.username", "global-socks");
	SetStringOption ("socksproxy.auth.password", "global-socks-pass");
	{
		i2p::proxy::SOCKSServer global ("global-socks", "127.0.0.1", 0, false, "", 0, fixture.destination);
		assert (global.GetAuth ().IsEnabled ());
		assert (global.GetAuth ().username == "global-socks");
		assert (global.GetAuth ().password == "global-socks-pass");
	}
	{
		i2p::proxy::SOCKSServer section ("section-socks", "127.0.0.1", 0, false, "", 0, fixture.destination, "auto",
			i2p::proxy::ProxyAuthScope::Section);
		assert (!section.GetAuth ().IsEnabled ());
		assert (section.GetAuth ().username.empty ());
		assert (section.GetAuth ().password.empty ());
		section.SetAuth ("section-socks", "section-socks-pass");
		assert (section.GetAuth ().IsEnabled ());
		assert (section.GetAuth ().username == "section-socks");
		assert (section.GetAuth ().password == "section-socks-pass");
		i2p::proxy::SocksIpMapping mappings;
		assert (mappings.Add ("192.0.2.1", "mapped.i2p"));
		section.SetIpMappings (mappings);
		assert (section.GetIpMappings ().Lookup ("192.0.2.1") == "mapped.i2p");
	}

	for (const char * name :
		{ "httpproxy.auth.enabled", "httpproxy.auth.type", "httpproxy.auth.username", "httpproxy.auth.password",
			"httpproxy.auth.realm", "httpproxy.auth.failuredelay", "httpproxy.auth.accounts", "socksproxy.auth.enabled",
			"socksproxy.auth.username", "socksproxy.auth.password" })
		i2p::config::m_Options.erase (name);
}

void TestConstantTimeComparison ()
{
	assert (ProxySecretEquals ("", ""));
	assert (ProxySecretEquals ("user", "user"));
	assert (!ProxySecretEquals ("user", "useR"));
	assert (!ProxySecretEquals ("user", "users"));
	assert (!ProxySecretEquals ("users", "user"));
	assert (!ProxySecretEquals ("", "x"));
	assert (!ProxySecretEquals ("x", ""));

	// Embedded NUL bytes are compared, not treated as terminators.
	assert (ProxySecretEquals (std::string_view ("a\0b", 3), std::string_view ("a\0b", 3)));
	assert (!ProxySecretEquals (std::string_view ("a\0b", 3), std::string_view ("a\0c", 3)));
}

void TestHttpBasicAccepted ()
{
	const ProxyBasicAuth auth = MakeAuth ("user", "pass");

	// Canonical published vector for user:pass.
	assert (auth.Verify ("Basic dXNlcjpwYXNz", 1) == ProxyAuthResult::Accepted);
	// The scheme token is case-insensitive (RFC 7235).
	assert (auth.Verify ("basic dXNlcjpwYXNz", 1) == ProxyAuthResult::Accepted);
	assert (auth.Verify ("BASIC dXNlcjpwYXNz", 1) == ProxyAuthResult::Accepted);
	// Surrounding optional whitespace is tolerated, interior whitespace is
	// not.
	assert (auth.Verify ("  Basic dXNlcjpwYXNz\t", 1) == ProxyAuthResult::Accepted);
	assert (auth.Verify ("Basic\tdXNlcjpwYXNz", 1) == ProxyAuthResult::Accepted);

	// The decoder itself reports the same outcome.
	std::string user;
	std::string password;
	assert (ProxyBasicAuthDecode ("Basic dXNlcjpwYXNz", user, password) == ProxyAuthResult::Accepted);
	assert (user == "user");
	assert (password == "pass");

	// A password may contain the separator; the first ':' splits the
	// fields.
	const ProxyBasicAuth colon_auth = MakeAuth ("alice", "pa:ss:word");
	assert (colon_auth.Verify (BasicHeader ("alice", "pa:ss:word"), 1) == ProxyAuthResult::Accepted);
	assert (colon_auth.Verify (BasicHeader ("alice", "pa:ss:word!"), 1) == ProxyAuthResult::BadCredentials);

	// '+' and '/' must be accepted: the I2P URL-safe alphabet would reject
	// them.
	std::string plus_user;
	plus_user.push_back (static_cast<char> (0xfb)); // base64 quantum "++++"
	plus_user.push_back (static_cast<char> (0xef));
	plus_user.push_back (static_cast<char> (0xbe));
	const ProxyBasicAuth plus_auth = MakeAuth (plus_user, "x");
	const std::string plus_header = BasicHeader (plus_user, "x");
	assert (plus_header.find ('+') != std::string::npos);
	assert (plus_auth.Verify (plus_header, 1) == ProxyAuthResult::Accepted);

	std::string slash_user;
	slash_user.push_back (static_cast<char> (0xff)); // base64 quantum "////"
	slash_user.push_back (static_cast<char> (0xff));
	slash_user.push_back (static_cast<char> (0xff));
	const ProxyBasicAuth slash_auth = MakeAuth (slash_user, "x");
	const std::string slash_header = BasicHeader (slash_user, "x");
	assert (slash_header.find ('/') != std::string::npos);
	assert (slash_auth.Verify (slash_header, 1) == ProxyAuthResult::Accepted);

	// Maximum accepted field length.
	const ProxyBasicAuth long_auth = MakeAuth (std::string (PROXY_AUTH_MAX_FIELD_SIZE, 'u'), "p");
	assert (long_auth.Verify (BasicHeader (std::string (PROXY_AUTH_MAX_FIELD_SIZE, 'u'), "p"), 1)
		== ProxyAuthResult::Accepted);
}

void TestHttpBasicRejected ()
{
	const ProxyBasicAuth auth = MakeAuth ("user", "pass");

	// Absent and duplicated headers.
	assert (auth.Verify ("", 0) == ProxyAuthResult::Missing);
	assert (auth.Verify ("", 1) == ProxyAuthResult::Missing);
	assert (auth.Verify ("Basic dXNlcjpwYXNz", 2) == ProxyAuthResult::Duplicate);
	assert (auth.Verify ("Basic dXNlcjpwYXNz", 3) == ProxyAuthResult::Duplicate);

	// Wrong material is reported separately from malformed syntax.
	assert (auth.Verify ("Basic dXNlcjpwYXNz", 1) == ProxyAuthResult::Accepted);
	assert (auth.Verify (BasicHeader ("user", "wrong"), 1) == ProxyAuthResult::BadCredentials);
	assert (auth.Verify (BasicHeader ("User", "pass"), 1) == ProxyAuthResult::BadCredentials);
	assert (auth.Verify (BasicHeader ("userX", "pass"), 1) == ProxyAuthResult::BadCredentials);

	// Unsupported schemes are rejected, never treated as absent.
	assert (auth.Verify ("Digest username=\"user\"", 1) == ProxyAuthResult::UnsupportedScheme);
	assert (auth.Verify ("Bearer dXNlcjpwYXNz", 1) == ProxyAuthResult::UnsupportedScheme);
	assert (auth.Verify ("Negotiate", 1) == ProxyAuthResult::Malformed);

	// Malformed framing, base64 and field layout.
	assert (auth.Verify ("Basic", 1) == ProxyAuthResult::Malformed);
	assert (auth.Verify ("Basic ", 1) == ProxyAuthResult::Malformed);
	assert (auth.Verify ("Basic dXNlcjpwYXNz extra", 1) == ProxyAuthResult::Malformed);
	assert (auth.Verify ("Basic dXNlcjpwYXN", 1) == ProxyAuthResult::Malformed); // missing padding
	assert (auth.Verify ("Basic dXNlcjpwYXNz!", 1) == ProxyAuthResult::Malformed); // bad alphabet
	assert (auth.Verify ("Basic ~~~~", 1) == ProxyAuthResult::Malformed); // I2P URL-safe alphabet
	assert (auth.Verify ("Basic " + EncodeStandardBase64 ("user"), 1) == ProxyAuthResult::Malformed); // no ':'
	assert (auth.Verify ("Basic " + EncodeStandardBase64 (":pass"), 1) == ProxyAuthResult::Malformed); // empty user
	assert (auth.Verify ("Basic " + EncodeStandardBase64 ("user:"), 1) == ProxyAuthResult::Malformed); // empty password
	assert (auth.Verify ("Basic " + EncodeStandardBase64 (std::string (256, 'u') + ":p"), 1)
		== ProxyAuthResult::Malformed); // user over the field bound
	assert (auth.Verify ("Basic " + EncodeStandardBase64 ("u:" + std::string (256, 'p')), 1)
		== ProxyAuthResult::Malformed); // password over the field bound

	// Bounded header value.
	const std::string oversized = "Basic " + std::string (PROXY_AUTH_MAX_ENCODED_SIZE, 'A');
	assert (auth.Verify (oversized, 1) == ProxyAuthResult::TooLarge);
}

void TestHttpNotConfiguredAndFailClosed ()
{
	ProxyBasicAuth disabled;
	assert (!disabled.IsEnabled ());
	assert (!disabled.HasUsableCredentials ());
	assert (disabled.Verify ("Basic dXNlcjpwYXNz", 1) == ProxyAuthResult::NotRequired);
	assert (disabled.Verify ("", 0) == ProxyAuthResult::NotRequired);
	assert (ProxyAuthAllowed (ProxyAuthResult::NotRequired));
	assert (!ProxyAuthAllowed (ProxyAuthResult::BadCredentials));

	// Enabled without a usable credential must deny instead of opening up.
	const ProxyBasicAuth no_password = MakeAuth ("user", "");
	assert (no_password.IsEnabled ());
	assert (!no_password.HasUsableCredentials ());
	assert (no_password.Verify ("Basic " + EncodeStandardBase64 ("user:"), 1) == ProxyAuthResult::Malformed);
	assert (no_password.Verify ("Basic " + EncodeStandardBase64 ("user:x"), 1) == ProxyAuthResult::BadCredentials);

	const ProxyBasicAuth no_user = MakeAuth ("", "pass");
	assert (!no_user.HasUsableCredentials ());
	assert (no_user.Verify (BasicHeader ("", "pass"), 1) == ProxyAuthResult::Malformed);
	assert (no_user.Verify (BasicHeader ("any", "pass"), 1) == ProxyAuthResult::BadCredentials);

	const ProxyBasicAuth oversized_user = MakeAuth (std::string (PROXY_AUTH_MAX_FIELD_SIZE + 1, 'u'), "pass");
	assert (!oversized_user.HasUsableCredentials ());
}

void TestChallengeResponse ()
{
	assert (HTTP_PROXY_STATUS_PROXY_AUTH_REQUIRED == 407);
	assert (HTTP_PROXY_AUTH_CHALLENGE == "Basic realm=\"openi2pd\"");

	const std::string response = HTTPProxyAuthChallengeResponse ();
	assert (response.rfind ("HTTP/1.1 407 ", 0) == 0);
	assert (response.find ("Proxy Authentication Required\r\n") != std::string::npos);
	assert (response.find ("\r\nProxy-Authenticate: Basic realm=\"openi2pd\"\r\n") != std::string::npos);
	assert (response.find ("\r\nConnection: close\r\n") != std::string::npos);
	// Digest must not be advertised while it is unimplemented.
	assert (response.find ("Digest") == std::string::npos);
	// Bounded, fixed-size response with no client input echoed.
	assert (response.size () < 2048);

	// Repeating the call must be deterministic apart from the generated
	// Date.
	assert (HTTPProxyAuthChallengeResponse ().find ("Proxy-Authenticate: Basic") != std::string::npos);
}

void TestNoCredentialForwarding ()
{
	i2p::http::HTTPReq req;
	const std::string raw = "GET http://example.i2p/ HTTP/1.1\r\n"
							"Host: example.i2p\r\n"
							"Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"
							"proxy-connection: keep-alive\r\n"
							"Proxy-Foo: bar\r\n"
							"Authorization: Bearer end-to-end\r\n"
							"X-Keep-Test: keep\r\n"
							"\r\n";
	assert (req.parse (raw) > 0);
	assert (req.GetNumHeaders ("Proxy-Authorization") == 1);

	assert (HTTPProxyStripCredentials (req) == 3);
	assert (req.GetNumHeaders ("Proxy-Authorization") == 0);
	// End-to-end credentials and unrelated headers stay untouched.
	assert (req.GetHeader ("Authorization") == "Bearer end-to-end");
	assert (req.GetHeader ("X-Keep-Test") == "keep");

	const std::string forwarded = req.to_string ();
	assert (forwarded.find ("Proxy-") == std::string::npos);
	assert (forwarded.find ("proxy-connection") == std::string::npos);
	assert (forwarded.find ("dXNlcjpwYXNz") == std::string::npos);
	assert (forwarded.find ("Authorization: Bearer end-to-end") != std::string::npos);
	assert (forwarded.find ("X-Keep-Test: keep") != std::string::npos);

	// Idempotent on a request without proxy headers.
	assert (HTTPProxyStripCredentials (req) == 0);
}

void TestBlockedClearnetTargets ()
{
	// The HTTP and SOCKS proxies share one classifier, so a target the
	// outproxy would reach on the local network is refused in both.
	// Non-globally-reachable IPv4 destinations.
	for (const char * host : { "0.0.0.0", "10.1.2.3", "100.64.0.1", "127.0.0.1", "127.1.2.3", "169.254.169.254",
			 "172.16.0.1", "172.31.255.255", "192.0.0.1", "192.168.1.1", "198.18.0.1", "198.19.255.255", "224.0.0.1",
			 "255.255.255.255", "localhost", "localhost.", "app.localhost", "LOCALHOST", "127.1", "127.0.0.1.",
			 "2130706433", "0", "0x7f.0.0.1", "0x7f000001", "0177.0.0.1", "0177.0.0.1:80",
			 "127.0.0.1:80", "localhost:80", "[::1]:80", "0x0a000001", "0x08080808" })
		assert (i2p::proxy::IsBlockedClearnetTarget (host));

	// IPv6 loopback, unspecified, link-local, unique-local and multicast,
	// with and without the URL brackets.
	for (const char * host : { "::1", "::", "fe80::1", "fc00::1", "fd12:3456::1", "ff02::1", "[::1]", "[fe80::1]" })
		assert (i2p::proxy::IsBlockedClearnetTarget (host));

	// IPv4-embedded IPv6 spellings reach the same host as the plain IPv4
	// address. A second, divergent classifier used to accept these while
	// the outproxy connected to loopback.
	for (const char * host : { "::ffff:127.0.0.1", "::ffff:10.0.0.1", "::ffff:192.168.0.1", "::ffff:169.254.169.254",
			 "::127.0.0.1", "[::ffff:127.0.0.1]", "::ffff:7f00:1", "::ffff:127.0.0.1.",
			 "::ffff:0:127.0.0.1", "2002:7f00:1::" })
		assert (i2p::proxy::IsBlockedClearnetTarget (host));

	// Noncanonical embedded IPv4 spellings, zone identifiers and malformed
	// bracket/port authority forms fail closed before any resolver sees the
	// original text.
	for (const char * host : { "::ffff:0177.0.0.1", "::ffff:127.1", "[::ffff:0177.0.0.1]:80",
			 "::ffff:0x7f.0.0.1", "::0177.0.0.1", "::127.1", "::ffff:127.0.0.01", "::ffff:0:0177.0.0.1",
			 "::ffff:127.0.0.1:80", "[::ffff:127.1]:443", "[::ffff:0x7f.0.0.1]:443", "fe80::1%eth0",
			 "[fe80::1%25eth0]:80", "2001:db8::1%eth0", "64:ff9b::127.1", "64:ff9b::0177.0.0.1",
			 "64:ff9b::0x7f.0.0.1", "[::1]:0", "[::1]:65536", "[::1]:abc", "[::1",
			 "[example.com]", "[example.com]:80" })
		assert (i2p::proxy::IsBlockedClearnetTarget (host));

	// The NAT64 well-known prefix embeds IPv4 in the last four bytes; the
	// local-use prefix has an operator-defined embedding and is refused
	// entirely.
	for (const char * host : { "64:ff9b::127.0.0.1", "64:ff9b::c0a8:101", "64:ff9b:1::1" })
		assert (i2p::proxy::IsBlockedClearnetTarget (host));

	// Globally reachable literals and plain names stay allowed; a name is
	// resolved by the outproxy, so it cannot be classified here.
	for (const char * host : { "1.1.1.1", "8.8.8.8", "198.20.0.0", "93.184.216.34", "2606:4700:4700::1111",
			 "[2606:4700:4700::1111]:443", "::ffff:8.8.8.8", "[::ffff:8.8.8.8]:80", "::ffff:808:808",
			 "::ffff:0:8.8.8.8", "64:ff9b::808:808", "64:ff9b::8.8.8.8", "[64:ff9b::808:808]:443",
			 "2002:0808:0808::", "example.com", "example.i2p", "", "not-an-address", "8.8.8.8:80" })
		assert (!i2p::proxy::IsBlockedClearnetTarget (host));
}

void TestProxyAuthorityNumericTargets ()
{
	using i2p::proxy::ClassifyRequestTarget;
	using i2p::proxy::IsBlockedClearnetTarget;
	using i2p::proxy::ProxyTargetError;

	// Canonical public IPv6 CONNECT and absolute forms keep their existing
	// parse and remain reachable.
	const auto publicConnect = ClassifyRequestTarget ("CONNECT", "[2606:4700:4700::1111]:443", { }, true);
	assert (publicConnect.IsValid ());
	assert (publicConnect.useConnect && publicConnect.scheme == "https");
	assert (publicConnect.host == "2606:4700:4700::1111" && publicConnect.port == 443);
	assert (!IsBlockedClearnetTarget (publicConnect.host));
	const auto publicAbsolute = ClassifyRequestTarget ("GET", "http://[2606:4700:4700::1111]/", { });
	assert (publicAbsolute.IsValid ());
	assert (publicAbsolute.host == "2606:4700:4700::1111" && publicAbsolute.port == 80);
	assert (!IsBlockedClearnetTarget (publicAbsolute.host));

	// Canonical embedded IPv4 authorities parse, then the host classifier
	// refuses the decoded loopback bytes before any outproxy handshake.
	const auto loopbackConnect = ClassifyRequestTarget ("CONNECT", "[::ffff:127.0.0.1]:443", { }, true);
	assert (loopbackConnect.IsValid ());
	assert (loopbackConnect.host == "::ffff:127.0.0.1" && loopbackConnect.port == 443);
	assert (IsBlockedClearnetTarget (loopbackConnect.host));
	const auto loopbackAbsolute = ClassifyRequestTarget ("GET", "http://[::ffff:127.0.0.1]/", { });
	assert (loopbackAbsolute.IsValid ());
	assert (loopbackAbsolute.host == "::ffff:127.0.0.1" && loopbackAbsolute.port == 80);
	assert (IsBlockedClearnetTarget (loopbackAbsolute.host));
	const auto loopbackOrigin = ClassifyRequestTarget ("GET", "/", "[::ffff:127.0.0.1]:80");
	assert (loopbackOrigin.IsValid ());
	assert (loopbackOrigin.host == "::ffff:127.0.0.1" && loopbackOrigin.port == 80);
	assert (IsBlockedClearnetTarget (loopbackOrigin.host));

	// Noncanonical or ambiguous embedded numeric authorities are rejected
	// as malformed at parse time.
	for (const char * target : { "[::ffff:0177.0.0.1]:443", "[::ffff:127.1]:443", "[::ffff:0x7f.0.0.1]:443",
			 "[::ffff:127.0.0.01]:443", "[fe80::1%eth0]:443", "[fe80::1%25eth0]:443", "[::1" })
	{
		const auto result = ClassifyRequestTarget ("CONNECT", target, { }, true);
		assert (!result.IsValid ());
		assert (result.error == ProxyTargetError::Malformed);
	}
	for (const char * target : { "http://[::ffff:0177.0.0.1]/", "http://[::ffff:127.1]/",
			 "http://[::ffff:0x7f.0.0.1]/", "http://[::ffff:127.0.0.01]/", "http://[fe80::1%25eth0]/" })
	{
		const auto result = ClassifyRequestTarget ("GET", target, { });
		assert (!result.IsValid ());
		assert (result.error == ProxyTargetError::Malformed);
	}
	for (const char * host :
		{ "[::ffff:0177.0.0.1]:80", "[::ffff:127.1]:80", "[::ffff:0x7f.0.0.1]:80", "[fe80::1%eth0]:80" })
	{
		const auto result = ClassifyRequestTarget ("GET", "/", host);
		assert (!result.IsValid ());
		assert (result.error == ProxyTargetError::Malformed);
	}

	// Syntactically valid noncanonical IPv4 authorities still parse as a
	// host name, but the shared classifier blocks them before egress.
	const auto noncanonicalV4Connect = ClassifyRequestTarget ("CONNECT", "0177.0.0.1:443", { }, true);
	assert (noncanonicalV4Connect.IsValid ());
	assert (noncanonicalV4Connect.host == "0177.0.0.1" && noncanonicalV4Connect.port == 443);
	assert (IsBlockedClearnetTarget (noncanonicalV4Connect.host));
	const auto noncanonicalV4Origin = ClassifyRequestTarget ("GET", "/", "127.1:80");
	assert (noncanonicalV4Origin.IsValid ());
	assert (noncanonicalV4Origin.host == "127.1" && noncanonicalV4Origin.port == 80);
	assert (IsBlockedClearnetTarget (noncanonicalV4Origin.host));
}

void TestSocksFieldBounds ()
{
	assert (!SOCKSUserPassFieldValid (0));
	assert (SOCKSUserPassFieldValid (1));
	assert (SOCKSUserPassFieldValid (SOCKS_AUTH_MAX_FIELD_SIZE));
	assert (!SOCKSUserPassFieldValid (SOCKS_AUTH_MAX_FIELD_SIZE + 1));
	assert (SOCKS_AUTH_MAX_FIELD_SIZE == PROXY_AUTH_MAX_FIELD_SIZE);
}

void TestSocksUserPass ()
{
	SOCKSUserPassAuth auth;
	auth.enabled = true;
	auth.username = "user";
	auth.password = "pass";
	assert (auth.IsEnabled ());
	assert (auth.HasUsableCredentials ());

	// RFC 1929 vectors.
	assert (auth.Verify ("user", "pass"));
	assert (!auth.Verify ("user", "Pass"));
	assert (!auth.Verify ("User", "pass"));
	assert (!auth.Verify ("user", "pass "));
	assert (!auth.Verify ("", "pass"));
	assert (!auth.Verify ("user", ""));
	assert (!auth.Verify ("", ""));

	// The full 1..255 range is accepted, one byte beyond is not stored.
	const std::string longest (SOCKS_AUTH_MAX_FIELD_SIZE, 'u');
	SOCKSUserPassAuth long_auth;
	long_auth.enabled = true;
	long_auth.username = longest;
	long_auth.password = std::string (SOCKS_AUTH_MAX_FIELD_SIZE, 'p');
	assert (long_auth.HasUsableCredentials ());
	assert (long_auth.Verify (longest, std::string (SOCKS_AUTH_MAX_FIELD_SIZE, 'p')));
	assert (!long_auth.Verify (longest, std::string (SOCKS_AUTH_MAX_FIELD_SIZE - 1, 'p')));

	SOCKSUserPassAuth oversized;
	oversized.enabled = true;
	oversized.username = std::string (SOCKS_AUTH_MAX_FIELD_SIZE + 1, 'u');
	oversized.password = "pass";
	assert (!oversized.HasUsableCredentials ());
	assert (!oversized.Verify (oversized.username, oversized.password));

	// Authentication disabled never accepts credentials, and never rejects
	// a credential-free method either (see the selection test below).
	SOCKSUserPassAuth disabled;
	assert (!disabled.IsEnabled ());
	assert (!disabled.HasUsableCredentials ());
	assert (!disabled.Verify ("user", "pass"));
	assert (!disabled.Verify ("", ""));
}

void TestStreamingExit ()
{
	using namespace std::string_view_literals;
	using i2p::proxy::SelectSocksExit;
	using Mode = i2p::proxy::SocksExitMode;
	using Handshake = i2p::proxy::SocksExitHandshake;
	using Step = Handshake::Step;
	assert (SelectSocksExit ("exit.I2P", "auto") == Mode::Socks5);
	assert (SelectSocksExit ("exit.i2p", "connect") == Mode::Connect);
	assert (SelectSocksExit ("localhost", "auto") == Mode::Local);
	for (const auto host : { "127.0.0.1", "localhost", "exit.i2p:80", "x@exit.i2p" })
	{
		bool denied = false;
		try
		{
			(void)SelectSocksExit (host, "connect");
		}
		catch (const std::invalid_argument &)
		{
			denied = true;
		}
		assert (denied);
	}
	for (const auto mode : { Mode::Socks5, Mode::Connect })
	{
		for (const auto host : { "127.0.0.1", "127.1", "localhost", "localhost.", "::1", "site.i2p",
				 "::ffff:127.0.0.1", "::ffff:0177.0.0.1", "::ffff:127.1", "::ffff:0x7f.0.0.1",
				 "fe80::1%eth0", "x\r\nY: z" })
		{
			Handshake bad;
			assert (bad.Start (mode, host, 443) == Step::Failed);
			assert (bad.PendingWrite ().empty ());
		}
		Handshake eof;
		assert (eof.Start (mode, "example.org", 443) == Step::Write);
		assert (eof.Feed ({ }) == Step::Failed);
		assert (eof.Feed ("late") == Step::Failed);
	}
	Handshake socks;
	assert (socks.Start (Mode::Socks5, "example.org", 443) == Step::Write);
	assert (socks.PendingWrite () == "\x05\x01\x00"sv);
	assert (socks.Feed ("\x05") == Step::Read);
	assert (socks.Feed ("\x00"sv) == Step::Write);
	assert (socks.PendingWrite ()
		== "\x05\x01\x00\x03\x0b"
		   "example.org\x01\xbb"sv);
	assert (socks.Feed ("\x05\x00\x00\x03\x03"sv) == Step::Read);
	assert (socks.Feed ("abc\x00\x50"
						"early"sv)
		== Step::Ready);
	assert (socks.Payload () == "early");
	Handshake challenge;
	assert (challenge.Start (Mode::Socks5, "example.org", 80) == Step::Write);
	assert (challenge.Feed ("\x05\x02") == Step::Failed);
	Handshake connect;
	assert (connect.Start (Mode::Connect, "example.org", 443) == Step::Write);
	assert (connect.PendingWrite () == "CONNECT example.org:443 HTTP/1.1\r\nHost: example.org:443\r\n\r\n");
	assert (connect.Feed ("HTTP/1.1 200 OK\r\n\r") == Step::Read);
	assert (connect.Feed ("\n\x00!"sv) == Step::Ready);
	assert (connect.Payload () == "\x00!"sv);
	Handshake rejection;
	assert (rejection.Start (Mode::Connect, "example.org", 80) == Step::Write);
	assert (rejection.Feed ("HTTP/1.1 407 Refused\r\n\r\n") == Step::Failed);
	Handshake tooLong;
	assert (tooLong.Start (Mode::Connect, "example.org", 80) == Step::Write);
	assert (tooLong.Feed (std::string (4096, 'a')) == Step::Read);
	assert (tooLong.Feed (std::string (4096, 'b')) == Step::Failed);
}

// Exercise the shared transport reader with half-closed loopback
// input. A short frame must complete with an error. A valid reply
// must leave the first application byte for the next consumer.
void TestSocksTransportReply ()
{
	using namespace std::string_view_literals;
	using boost::asio::ip::tcp;
	auto check = [] (std::string wire, bool success, bool negotiate = false)
	{
		boost::asio::io_context io;
		tcp::acceptor listener (io, tcp::endpoint (boost::asio::ip::address_v4::loopback (), 0));
		tcp::socket client (io);
		client.connect (listener.local_endpoint ());
		auto server = listener.accept ();
		if (success) wire.push_back ('!');
		boost::asio::write (server, boost::asio::buffer (wire));
		server.shutdown (tcp::socket::shutdown_send);

		std::optional<boost::system::error_code> result;
		auto complete = [&result] (const boost::system::error_code & ec)
		{
			assert (!result);
			result = ec;
		};
		if (negotiate)
			i2p::transport::Socks5Handshake (
				client, tcp::endpoint (boost::asio::ip::address_v4::loopback (), 80), complete);
		else
			i2p::transport::Socks5ReadReply (client, complete);
		io.run ();
		assert (result.has_value ());
		assert ((!*result) == success);
		if (success)
		{
			char next = 0;
			assert (boost::asio::read (client, boost::asio::buffer (&next, 1)) == 1);
			assert (next == '!');
		}
	};
	const std::string ipv4 ("\x05\x00\x00\x01\x7f\x00\x00\x01\x01\xbb"sv);
	check (std::string ("\x05\x00"sv) + ipv4, true, true);
	check (std::string ("\x04\x00"sv) + ipv4, false, true);
	check (std::string ("\x05\x00\x00\x04"sv) + std::string (18, '\0'), true);
	for (const auto length : { 1, 127, 128, 254, 255 })
	{
		std::string reply ("\x05\x00\x00\x03"sv);
		reply.push_back (static_cast<char> (length));
		reply.append (static_cast<std::size_t> (length), 'a');
		reply += "\x01\xbb"sv;
		check (reply, true);
		reply.pop_back ();
		check (reply, false);
	}
	check (std::string ("\x05\x00\x00\x03\x00\x01\xbb"sv), false);
	check (std::string ("\x05\x00\x00\x01"sv), false);
	auto invalid = ipv4;
	invalid[0] = '\x04';
	check (invalid, false);
	invalid = ipv4;
	invalid[2] = '\x01';
	check (invalid, false);
	invalid = ipv4;
	invalid[3] = '\x7f';
	check (invalid, false);
}

#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
template <typename Socket> bool ReadExact (Socket & socket, std::string & out, std::size_t size)
{
	out.assign (size, '\0');
	boost::system::error_code ec;
	boost::asio::read (socket, boost::asio::buffer (out), ec);
	return !ec && out.size () == size;
}

template <typename Socket> bool WriteAll (Socket & socket, std::string_view data)
{
	boost::system::error_code ec;
	boost::asio::write (socket, boost::asio::buffer (data.data (), data.size ()), ec);
	return !ec;
}

struct SocksUpstreamObservation
{
	bool ok = false;
	std::string host;
	std::string payload;
	std::uint16_t port = 0;
};

void TestSocksAsyncPaths ()
{
	using boost::asio::ip::tcp;
	using LocalSocket = boost::asio::local::stream_protocol::socket;
	using LocalAcceptor = boost::asio::local::stream_protocol::acceptor;
	ProxyAuthFixture fixture;
#ifdef _WIN32
	// Winsock creates an NTFS reparse point at bind time. Use the
	// local profile volume and native separators, since MSYS2 can
	// redirect temporary files to a separate build volume.
	wchar_t profile[MAX_PATH] { };
	const DWORD length = GetEnvironmentVariableW (L"LOCALAPPDATA", profile, MAX_PATH);
	assert (length && length < MAX_PATH);
	const auto parent = std::filesystem::path (profile).make_preferred ();
	assert (parent.is_absolute ());
#else
	const auto parent = std::filesystem::temp_directory_path ();
#endif
	const auto root
		= parent / ("oi2p-" + std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	assert (std::filesystem::create_directory (root));
	const auto successPath = root / "ok.sock";
	const auto stallPath = root / "wait.sock";
	const std::string token = "socktok";
	const std::string mapped = "mapped.example";
	const std::uint16_t destinationPort = 8080;

	// Bind both unique paths before launching either blocking server.
	// Neither local socket needs TCP address reuse.
	boost::asio::io_context successIo, stallIo;
	LocalAcceptor successListener (
		successIo, boost::asio::local::stream_protocol::endpoint (successPath.string ()), false);
	LocalAcceptor stallListener (stallIo, boost::asio::local::stream_protocol::endpoint (stallPath.string ()), false);
	std::promise<SocksUpstreamObservation> successDone;
	std::thread successServer (
		[&] ()
		{
			SocksUpstreamObservation observation;
			try
			{
				LocalSocket socket (successIo);
				successListener.accept (socket);
				std::string greeting;
				if (!ReadExact (socket, greeting, 3) || greeting != std::string ("\x05\x01\x00", 3))
					throw std::runtime_error ("upstream greeting");
				if (!WriteAll (socket, std::string_view ("\x05\x00", 2)))
					throw std::runtime_error ("upstream method reply");
				std::string head;
				if (!ReadExact (socket, head, 4) || head[0] != '\x05' || head[1] != '\x01' || head[2] != '\x00'
					|| head[3] != '\x03')
					throw std::runtime_error ("upstream request header");
				std::string lengthByte;
				if (!ReadExact (socket, lengthByte, 1)) throw std::runtime_error ("upstream host length");
				if (!ReadExact (socket, observation.host, static_cast<unsigned char> (lengthByte[0])))
					throw std::runtime_error ("upstream host");
				std::string portBytes;
				if (!ReadExact (socket, portBytes, 2)) throw std::runtime_error ("upstream port");
				observation.port = static_cast<std::uint16_t> (
					(static_cast<std::uint16_t> (static_cast<unsigned char> (portBytes[0])) << 8)
					| static_cast<unsigned char> (portBytes[1]));
				if (!WriteAll (socket, std::string_view ("\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x01", 10)))
					throw std::runtime_error ("upstream success reply");
				const std::string expectedPing = "PING " + token + "\n";
				if (!ReadExact (socket, observation.payload, expectedPing.size ())
					|| observation.payload != expectedPing)
					throw std::runtime_error ("upstream coalesced payload");
				const std::string pong = "PONG " + token + "\n";
				if (!WriteAll (socket, pong)) throw std::runtime_error ("upstream pong");
				observation.ok = true;
			}
			catch (...)
			{
				observation.ok = false;
			}
			successDone.set_value (std::move (observation));
		});

	std::thread stallServer (
		[&] ()
		{
			LocalSocket socket (stallIo);
			stallListener.accept (socket);
			std::array<char, 256> ignored { };
			boost::system::error_code ec;
			// Hold the upstream handshake open without a method reply until
			// the SOCKS handler's handshake deadline closes the connection.
			boost::asio::read (socket, boost::asio::buffer (ignored), ec);
		});

	i2p::proxy::SocksIpMapping mappings;
	assert (mappings.Add ("203.0.113.10", mapped));
	auto successProxy = std::make_shared<i2p::proxy::SOCKSProxy> ("socks-success", "127.0.0.1", 0, true,
		successPath.string (), 0, fixture.destination, "auto", i2p::proxy::ProxyAuthScope::Section);
	successProxy->SetIpMappings (mappings);
	successProxy->Start ();
	auto stallProxy = std::make_shared<i2p::proxy::SOCKSProxy> ("socks-stall", "127.0.0.1", 0, true,
		stallPath.string (), 0, fixture.destination, "auto", i2p::proxy::ProxyAuthScope::Section);
	stallProxy->Start ();
	auto authProxy = std::make_shared<i2p::proxy::SOCKSProxy> (
		"socks-auth", "127.0.0.1", 0, false, "", 0, fixture.destination, "auto", i2p::proxy::ProxyAuthScope::Section);
	authProxy->SetAuth ("good", "pass");
	authProxy->Start ();

	auto work = boost::asio::make_work_guard (fixture.service);
	std::thread serviceThread ([&] () { fixture.service.run (); });

	{
		boost::asio::io_context clientIo;
		tcp::socket client (clientIo);
		client.connect (successProxy->GetLocalEndpoint ());
		assert (WriteAll (client, std::string_view ("\x05\x01\x00", 3)));
		std::string method;
		assert (ReadExact (client, method, 2));
		assert (method == std::string ("\x05\x00", 2));
		std::string request;
		request.push_back ('\x05');
		request.push_back ('\x01');
		request.push_back ('\x00');
		request.push_back ('\x01');
		request.push_back (static_cast<char> (203));
		request.push_back (static_cast<char> (0));
		request.push_back (static_cast<char> (113));
		request.push_back (static_cast<char> (10));
		request.push_back (static_cast<char> (destinationPort >> 8));
		request.push_back (static_cast<char> (destinationPort & 0xff));
		request += "PING " + token + "\n";
		assert (WriteAll (client, request));
		std::string expectedReply;
		expectedReply.push_back ('\x05');
		expectedReply.push_back ('\x00');
		expectedReply.push_back ('\x00');
		expectedReply.push_back ('\x03');
		expectedReply.push_back (static_cast<char> (mapped.size ()));
		expectedReply += mapped;
		expectedReply.push_back (static_cast<char> (destinationPort >> 8));
		expectedReply.push_back (static_cast<char> (destinationPort & 0xff));
		std::string reply;
		assert (ReadExact (client, reply, expectedReply.size ()));
		assert (reply == expectedReply);
		const std::string expectedPong = "PONG " + token + "\n";
		std::string pong;
		assert (ReadExact (client, pong, expectedPong.size ()));
		assert (pong == expectedPong);
		auto observation = successDone.get_future ().get ();
		assert (observation.ok);
		assert (observation.host == mapped);
		assert (observation.port == destinationPort);
		assert (observation.payload == "PING " + token + "\n");
		client.close ();
	}
	successServer.join ();

	{
		boost::asio::io_context clientIo;
		tcp::socket client (clientIo);
		client.connect (authProxy->GetLocalEndpoint ());
		assert (WriteAll (client, std::string_view ("\x05\x02\x00\x02", 4)));
		std::string method;
		assert (ReadExact (client, method, 2));
		assert (method == std::string ("\x05\x02", 2));
		const std::string credentials = std::string ("\x01\x03"
													 "bad\x03"
													 "bad",
			9);
		assert (WriteAll (client, credentials));
		std::string reply;
		assert (ReadExact (client, reply, 2));
		assert (reply == std::string ("\x01\x01", 2));
		char ignored = 0;
		boost::system::error_code ec;
		boost::asio::read (client, boost::asio::buffer (&ignored, 1), ec);
		assert (ec);
		client.close ();
	}

	{
		boost::asio::io_context clientIo;
		tcp::socket client (clientIo);
		client.connect (stallProxy->GetLocalEndpoint ());
		assert (WriteAll (client, std::string_view ("\x05\x01\x00", 3)));
		std::string method;
		assert (ReadExact (client, method, 2));
		assert (method == std::string ("\x05\x00", 2));
		const std::string request
			= std::string ("\x05\x01\x00\x01", 4) + std::string ("\xcb\x00\x71\x0a", 4) + std::string ("\x1f\x90", 2);
		assert (WriteAll (client, request));
		const auto started = std::chrono::steady_clock::now ();
		char ignored = 0;
		boost::system::error_code ec;
		boost::asio::read (client, boost::asio::buffer (&ignored, 1), ec);
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (ec);
		assert (elapsed >= std::chrono::seconds (20));
		client.close ();
	}
	stallServer.join ();

	auto stopOnService = [&] (const std::shared_ptr<i2p::proxy::SOCKSProxy> & proxy)
	{
		auto done = std::make_shared<std::promise<void>> ();
		auto future = done->get_future ();
		boost::asio::post (fixture.service,
			[proxy, done] ()
			{
				proxy->Stop ();
				done->set_value ();
			});
		future.wait ();
	};
	stopOnService (successProxy);
	stopOnService (stallProxy);
	stopOnService (authProxy);
	work.reset ();
	fixture.service.stop ();
	serviceThread.join ();
	successListener.close ();
	stallListener.close ();
	std::filesystem::remove (successPath);
	std::filesystem::remove (stallPath);
	assert (std::filesystem::remove (root));
}
#endif

void TestSocksMethodSelection ()
{
	// Authentication required: only a verifiable exchange is acceptable.
	assert (SOCKSChooseAuthMethod (true, false, true) == SOCKSAuthMethodChoice::UserPass);
	assert (SOCKSChooseAuthMethod (true, true, true) == SOCKSAuthMethodChoice::UserPass);
	assert (SOCKSChooseAuthMethod (true, true, false) == SOCKSAuthMethodChoice::Unacceptable);
	assert (SOCKSChooseAuthMethod (true, false, false) == SOCKSAuthMethodChoice::Unacceptable);

	// No authentication: method 0x00 only.
	assert (SOCKSChooseAuthMethod (false, true, false) == SOCKSAuthMethodChoice::None);
	assert (SOCKSChooseAuthMethod (false, true, true) == SOCKSAuthMethodChoice::None);

	// A client that offers nothing but 0x02 must not be accepted just
	// because
	// the proxy has no credential: arbitrary credentials are never
	// trusted.
	assert (SOCKSChooseAuthMethod (false, false, true) == SOCKSAuthMethodChoice::Unacceptable);
	assert (SOCKSChooseAuthMethod (false, false, false) == SOCKSAuthMethodChoice::Unacceptable);
}

/*
 * RFC 7616 Digest.
 *
 * The two vectors below are the published examples from RFC 7616
 * sections 3.9.1 (SHA-256) and 3.9.2 (MD5); the response values were
 * re-derived from the referenced
 * username/realm/password/nonce/cnonce/uri/method tuple.
 */
constexpr char RFC7616_REALM[] = "http-auth@example.org";
constexpr char RFC7616_USER[] = "Mufasa";
constexpr char RFC7616_PASSWORD[] = "Circle of Life";
constexpr char RFC7616_URI[] = "/dir/index.html";
constexpr char RFC7616_NONCE[] = "7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v";
constexpr char RFC7616_CNONCE[] = "f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ";
constexpr char RFC7616_OPAQUE[] = "FQhe/qaU925kfnzjCev0ciny7QMkPqMAFRtzCUYo5tdS";
constexpr char RFC7616_SHA256_RESPONSE[] = "753927fa0e85d155564e2e272a28d1802ca10daf4496794697cf8db5856cb6c1";
constexpr char RFC7616_MD5_RESPONSE[] = "8ca523f5e9506fed4657c9700eebdbec";
// The RFC 7616 response binds the nonce count into the digest
// (KD = H(HA1:nonce:nc:cnonce:qop:HA2)), so these are the same published
// vector recomputed for another `nc`. The nc=00000001 constant above is
// the published value and pins the derivation: the nonce, cnonce and
// H(A1)/H(A2) are unchanged.
constexpr char RFC7616_MD5_RESPONSE_NC2[] = "4b5d595ecf2db9df612ea5b45cd97101";
constexpr char RFC7616_MD5_RESPONSE_NC3[] = "ae9021af17d1b5989d5577585d60a598";
constexpr char RFC7616_MD5_RESPONSE_NC5[] = "8883ee8aed13b620c8eab4068f899459";
constexpr std::int64_t DIGEST_NOW = 1'700'000'000'000; // fixed millisecond base

std::unique_ptr<ProxyDigestAuth> MakeDigestAuth (std::string user, std::string password, std::string realm)
{
	auto auth = std::make_unique<ProxyDigestAuth> ();
	auth->enabled = true;
	auth->username = std::move (user);
	auth->password = std::move (password);
	auth->realm = std::move (realm);
	assert (auth->Prepare ());
	assert (auth->HasUsableCredentials ());
	return auth;
}

std::string DigestHeader (std::string_view user, std::string_view realm, std::string_view uri,
	std::string_view algorithm, std::string_view nonce, std::string_view nc, std::string_view cnonce,
	std::string_view response, std::string_view opaque)
{
	std::string value = "Digest username=\"";
	value += user;
	value += "\", realm=\"";
	value += realm;
	value += "\", uri=\"";
	value += uri;
	value += "\", algorithm=";
	value += algorithm;
	value += ", nonce=\"";
	value += nonce;
	value += "\", nc=";
	value += nc;
	value += ", cnonce=\"";
	value += cnonce;
	value += "\", qop=auth, response=\"";
	value += response;
	value += "\", opaque=\"";
	value += opaque;
	value += "\"";
	return value;
}

void TestHttpAccounts ()
{
	ProxyDigestAuth auth;
	auth.enabled = true;
	const auto hash
		= [] (const std::string & input) { return ProxyDigestHashHex (input, ProxyDigestAlgorithm::Sha256); };
	const std::string first (64, 'a'), second (64, 'b');
	const auto a = hash ("one:openi2pd:" + first), b = hash ("two:openi2pd:" + second);
	const auto one = "http:one:" + a + "\n", two = "http:two:" + b + "\n";
	assert (!auth.ReplaceAccounts (""));
	assert (!auth.ReplaceAccounts ("sam:one:" + a + "\n"));
	assert (!auth.ReplaceAccounts ("http:one:" + a));
	assert (!auth.ReplaceAccounts ("http:one:" + a + "0\n"));
	assert (auth.ReplaceAccounts (one + two));
	assert (auth.AccountCount () == 2);
	assert (auth.VerifyBasicAccount (BasicHeader ("one", first), 1) == ProxyAuthResult::Accepted);
	assert (auth.VerifyBasicAccount (BasicHeader ("two", first), 1) == ProxyAuthResult::BadCredentials);
	const auto header = [&] (const std::string & user, const std::string & ha1)
	{
		return DigestHeader (user, "openi2pd", "/p", "SHA-256", "n", "00000001", "c",
			hash (ha1 + ":n:00000001:c:auth:" + hash ("GET:/p")), "o");
	};
	auth.SeedNonce ("n", "o", DIGEST_NOW);
	const auto h1 = header ("one", a), h2 = header ("two", b);
	assert (auth.Verify (h1, "GET", DIGEST_NOW, "/q") == ProxyDigestResult::BadCredentials);
	assert (auth.Verify (h1, "GET", DIGEST_NOW, "/p") == ProxyDigestResult::Accepted);
	assert (!auth.ReplaceAccounts (two + two));
	assert (auth.Verify (h1, "GET", DIGEST_NOW, "/p") == ProxyDigestResult::Replayed);
	assert (auth.Verify (h2, "GET", DIGEST_NOW, "/p") == ProxyDigestResult::Accepted);
	assert (auth.Verify (h2, "GET", DIGEST_NOW, "/p") == ProxyDigestResult::Replayed);
	assert (HTTPProxyDigestChallengeResponse ("openi2pd", "n", "o", false, true).find ("MD5") == std::string::npos);
	assert (auth.ReplaceAccounts (two));
	assert (auth.Verify (h2, "GET", DIGEST_NOW, "/p") == ProxyDigestResult::StaleNonce);
	assert (auth.VerifyBasicAccount (BasicHeader ("one", first), 1) == ProxyAuthResult::BadCredentials);
	assert (auth.VerifyBasicAccount (BasicHeader ("two", second), 1) == ProxyAuthResult::Accepted);
	assert (auth.VerifyBasicAccount ("", 0) == ProxyAuthResult::Missing);
}

void TestDigestRFC7616Vectors ()
{
	// Both published vectors must be accepted byte-for-byte.
	{
		auto auth = MakeDigestAuth (RFC7616_USER, RFC7616_PASSWORD, RFC7616_REALM);
		auth->SeedNonce (RFC7616_NONCE, RFC7616_OPAQUE, DIGEST_NOW);
		const std::string header = DigestHeader (RFC7616_USER, RFC7616_REALM, RFC7616_URI, "SHA-256", RFC7616_NONCE,
			"00000001", RFC7616_CNONCE, RFC7616_SHA256_RESPONSE, RFC7616_OPAQUE);
		assert (auth->Verify (header, "GET", DIGEST_NOW) == ProxyDigestResult::Accepted);
	}
	{
		auto auth = MakeDigestAuth (RFC7616_USER, RFC7616_PASSWORD, RFC7616_REALM);
		auth->SeedNonce (RFC7616_NONCE, RFC7616_OPAQUE, DIGEST_NOW);
		const std::string header = DigestHeader (RFC7616_USER, RFC7616_REALM, RFC7616_URI, "MD5", RFC7616_NONCE,
			"00000001", RFC7616_CNONCE, RFC7616_MD5_RESPONSE, RFC7616_OPAQUE);
		assert (auth->Verify (header, "GET", DIGEST_NOW) == ProxyDigestResult::Accepted);
	}
	// The hashes themselves must match the published H(A1)/H(A2) inputs.
	assert (ProxyDigestHashHex (
				std::string (RFC7616_USER) + ":" + RFC7616_REALM + ":" + RFC7616_PASSWORD, ProxyDigestAlgorithm::Md5)
		== "3d78807defe7de2157e2b0b6573a855f");
	assert (ProxyDigestHashHex ("GET:" + std::string (RFC7616_URI), ProxyDigestAlgorithm::Sha256)
		== "9a3fdae9a622fe8de177c24fa9c070f2b181ec85e15dcbdc32e10c82ad450b04");
	assert (ProxyDigestHashHex ("x", ProxyDigestAlgorithm::Unsupported).empty ());
}

void TestDigestRejections ()
{
	auto auth = MakeDigestAuth (RFC7616_USER, RFC7616_PASSWORD, RFC7616_REALM);
	auth->SeedNonce (RFC7616_NONCE, RFC7616_OPAQUE, DIGEST_NOW);

	const auto header = [&] (std::string_view user, std::string_view realm, std::string_view nonce, std::string_view nc,
							std::string_view algorithm, std::string_view response, std::string_view opaque,
							std::string_view qop = "auth")
	{
		std::string value = "Digest username=\"";
		value += user;
		value += "\", realm=\"";
		value += realm;
		value += "\", uri=\"";
		value += RFC7616_URI;
		value += "\", algorithm=";
		value += algorithm;
		value += ", nonce=\"";
		value += nonce;
		value += "\", nc=";
		value += nc;
		value += ", cnonce=\"";
		value += RFC7616_CNONCE;
		value += "\", qop=";
		value += qop;
		value += ", response=\"";
		value += response;
		value += "\", opaque=\"";
		value += opaque;
		value += "\"";
		return value;
	};

	// Wrong password (a valid MD5 digest for a different secret).
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5",
							  "0123456789abcdef0123456789abcdef", RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadCredentials);
	// Wrong username with the correct response for the configured user. The
	// response matches this nc, so only the username comparison can reject
	// the request.
	assert (auth->Verify (header ("mufasa", RFC7616_REALM, RFC7616_NONCE, "00000002", "MD5", RFC7616_MD5_RESPONSE_NC2,
							  RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadCredentials);
	// A different method changes H(A2); the response is the one for GET, so
	// the method alone makes it invalid.
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000003", "MD5",
							  RFC7616_MD5_RESPONSE_NC3, RFC7616_OPAQUE),
				"POST", DIGEST_NOW)
		== ProxyDigestResult::BadCredentials);
	// Wrong realm is rejected before the digest is evaluated.
	assert (auth->Verify (header (RFC7616_USER, "other-realm", RFC7616_NONCE, "00000004", "MD5", RFC7616_MD5_RESPONSE,
							  RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadRealm);
	// Unknown nonce: the client must retry with the new challenge.
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, "unknown-nonce", "00000001", "MD5", RFC7616_MD5_RESPONSE,
							  RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::StaleNonce);
	// Wrong opaque value for a known nonce. This must be checked while the
	// nonce is still live: an expired nonce is erased and reports
	// StaleNonce first, because the client has to retry with a fresh
	// challenge rather than a corrected opaque value.
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5", RFC7616_MD5_RESPONSE,
							  "wrong-opaque"),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadNonce);
	// Expired nonce (one hour plus one millisecond). The entry is dropped,
	// so a later request with the same nonce is stale as well.
	const std::string expired
		= header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5", RFC7616_MD5_RESPONSE, RFC7616_OPAQUE);
	assert (auth->Verify (expired, "GET", DIGEST_NOW + PROXY_DIGEST_NONCE_LIFETIME_MS + 1)
		== ProxyDigestResult::StaleNonce);
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5", RFC7616_MD5_RESPONSE,
							  "wrong-opaque"),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::StaleNonce);
	// Algorithms the proxy does not advertise.
	for (const char * algorithm : { "SHA-512-256", "MD5-sess", "SHA-256-sess" })
		assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", algorithm,
								  RFC7616_SHA256_RESPONSE, RFC7616_OPAQUE),
					"GET", DIGEST_NOW)
			== ProxyDigestResult::UnsupportedAlgorithm);
	// qop=auth-int is not advertised.
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5", RFC7616_MD5_RESPONSE,
							  RFC7616_OPAQUE, "auth-int"),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadQop);
	// Nonce count and response framing.
	assert (auth->Verify (
				header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "1", "MD5", RFC7616_MD5_RESPONSE, RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::Malformed);
	assert (auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000000", "MD5", RFC7616_MD5_RESPONSE,
							  RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::Malformed);
	assert (
		auth->Verify (header (RFC7616_USER, RFC7616_REALM, RFC7616_NONCE, "00000001", "MD5", "not-hex", RFC7616_OPAQUE),
			"GET", DIGEST_NOW)
		== ProxyDigestResult::Malformed);
	// Missing parameters and non-Digest schemes.
	assert (auth->Verify ("Digest username=\"Mufasa\"", "GET", DIGEST_NOW) == ProxyDigestResult::Malformed);
	assert (auth->Verify ("Basic dXNlcjpwYXNz", "GET", DIGEST_NOW) == ProxyDigestResult::UnsupportedScheme);
	assert (auth->Verify ("", "GET", DIGEST_NOW) == ProxyDigestResult::UnsupportedScheme);
	// The credentials are never accepted through a rejection path.
	assert (!i2p::proxy::ProxyDigestAllowed (ProxyDigestResult::BadCredentials));
	assert (!i2p::proxy::ProxyDigestAllowed (ProxyDigestResult::Replayed));
	assert (i2p::proxy::ProxyDigestStale (ProxyDigestResult::StaleNonce));
	assert (!i2p::proxy::ProxyDigestStale (ProxyDigestResult::BadCredentials));
}

void TestDigestNonceCount ()
{
	auto auth = MakeDigestAuth (RFC7616_USER, RFC7616_PASSWORD, RFC7616_REALM);
	auth->SeedNonce (RFC7616_NONCE, RFC7616_OPAQUE, DIGEST_NOW);
	assert (auth->NonceCount () == 1);

	// The response digest includes the nonce count, so every accepted case
	// needs the vector for its own nc; a mismatched response would be
	// rejected as bad credentials before the counter is updated.
	const auto header = [&] (std::string_view nc, std::string_view response)
	{
		return DigestHeader (RFC7616_USER, RFC7616_REALM, RFC7616_URI, "MD5", RFC7616_NONCE, nc, RFC7616_CNONCE,
			response, RFC7616_OPAQUE);
	};

	assert (auth->Verify (header ("00000001", RFC7616_MD5_RESPONSE), "GET", DIGEST_NOW) == ProxyDigestResult::Accepted);
	// Replaying the same nc is rejected even with a valid digest.
	assert (auth->Verify (header ("00000001", RFC7616_MD5_RESPONSE), "GET", DIGEST_NOW) == ProxyDigestResult::Replayed);
	// Going backwards is rejected: nc is monotonic per nonce.
	assert (
		auth->Verify (header ("00000000", RFC7616_MD5_RESPONSE), "GET", DIGEST_NOW) == ProxyDigestResult::Malformed);
	// A higher count is accepted.
	assert (
		auth->Verify (header ("00000002", RFC7616_MD5_RESPONSE_NC2), "GET", DIGEST_NOW) == ProxyDigestResult::Accepted);
	assert (
		auth->Verify (header ("00000002", RFC7616_MD5_RESPONSE_NC2), "GET", DIGEST_NOW) == ProxyDigestResult::Replayed);
	// A valid response for an older nc is still a replay once a newer count
	// has been accepted.
	assert (auth->Verify (header ("00000001", RFC7616_MD5_RESPONSE), "GET", DIGEST_NOW) == ProxyDigestResult::Replayed);

	// A rejected digest must not consume an nc value.
	auto fresh = MakeDigestAuth (RFC7616_USER, RFC7616_PASSWORD, RFC7616_REALM);
	fresh->SeedNonce (RFC7616_NONCE, RFC7616_OPAQUE, DIGEST_NOW);
	assert (fresh->Verify (DigestHeader (RFC7616_USER, RFC7616_REALM, RFC7616_URI, "MD5", RFC7616_NONCE, "00000005",
							   RFC7616_CNONCE, "0123456789abcdef0123456789abcdef", RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::BadCredentials);
	assert (fresh->Verify (DigestHeader (RFC7616_USER, RFC7616_REALM, RFC7616_URI, "MD5", RFC7616_NONCE, "00000005",
							   RFC7616_CNONCE, RFC7616_MD5_RESPONSE_NC5, RFC7616_OPAQUE),
				"GET", DIGEST_NOW)
		== ProxyDigestResult::Accepted);
}

void TestDigestNonceCacheBounds ()
{
	auto auth = MakeDigestAuth ("user", "pass", std::string (HTTP_PROXY_AUTH_REALM));
	assert (auth->NonceCount () == 0);

	// Issuing far more nonces than the bound must not grow the cache.
	for (std::size_t i = 0; i < PROXY_DIGEST_MAX_NONCES * 2; ++i)
	{
		std::string nonce, opaque;
		assert (auth->NewChallenge (DIGEST_NOW, nonce, opaque));
		assert (!nonce.empty () && !opaque.empty ());
		assert (nonce.find (RFC7616_PASSWORD) == std::string::npos);
	}
	assert (auth->NonceCount () <= PROXY_DIGEST_MAX_NONCES);
	assert (PROXY_DIGEST_NONCE_LIFETIME_MS == 60LL * 60 * 1000);
	assert (PROXY_DIGEST_MAX_NONCES == 1024);

	// Every issued nonce expires: after the lifetime plus one the cache is
	// empty again and an old nonce is stale.
	auth->SeedNonce ("abc", "def", DIGEST_NOW);
	assert (auth->NonceCount () >= 1);

	auto shortlived = MakeDigestAuth ("user", "pass", std::string (HTTP_PROXY_AUTH_REALM));
	shortlived->SeedNonce ("only-nonce", "opaque", DIGEST_NOW);
	assert (shortlived->NonceCount () == 1);
	// An insert at a much later time purges everything that already
	// expired.
	shortlived->SeedNonce ("newer", "opaque2", DIGEST_NOW + PROXY_DIGEST_NONCE_LIFETIME_MS + 1);
	assert (shortlived->NonceCount () == 1);
}

void TestDigestConfiguration ()
{
	// Digest must fail closed on unusable configuration.
	{
		ProxyDigestAuth auth;
		auth.enabled = false;
		assert (!auth.Prepare ());
		assert (!auth.HasUsableCredentials ());
	}
	{
		ProxyDigestAuth auth;
		auth.enabled = true;
		auth.username = "user";
		auth.password = "";
		assert (!auth.Prepare ());
	}
	{
		ProxyDigestAuth auth;
		auth.enabled = true;
		auth.username = std::string (PROXY_AUTH_MAX_FIELD_SIZE + 1, 'u');
		auth.password = "pass";
		assert (!auth.Prepare ());
	}
	{
		// A realm is interpolated into a quoted string: quotes, backslashes,
		// commas and control characters are refused.
		ProxyDigestAuth auth;
		auth.enabled = true;
		auth.username = "user";
		auth.password = "pass";
		auth.realm = "bad\"realm";
		assert (!auth.Prepare ());
		auth.realm = "bad\\realm";
		assert (!auth.Prepare ());
		auth.realm = "bad,realm";
		assert (!auth.Prepare ());
		auth.realm = "bad\r\nrealm";
		assert (!auth.Prepare ());
		auth.realm = std::string (65, 'r');
		assert (!auth.Prepare ());
	}
	// A prepared but disabled object still never issues a challenge.
	{
		ProxyDigestAuth auth;
		assert (!auth.Prepare ());
		std::string nonce, opaque;
		assert (!auth.NewChallenge (DIGEST_NOW, nonce, opaque));
	}
}

void TestDigestChallenges ()
{
	const std::string response
		= HTTPProxyDigestChallengeResponse (HTTP_PROXY_AUTH_REALM, "nonce-value", "opaque-value", false);
	assert (response.rfind ("HTTP/1.1 407 ", 0) == 0);
	assert (response.find ("\r\nProxy-Authenticate: Digest realm=\"openi2pd\"") != std::string::npos);
	assert (response.find ("algorithm=SHA-256") != std::string::npos);
	assert (response.find ("algorithm=MD5") != std::string::npos);
	assert (response.find ("qop=\"auth\"") != std::string::npos);
	assert (response.find ("nonce=\"nonce-value\"") != std::string::npos);
	assert (response.find ("opaque=\"opaque-value\"") != std::string::npos);
	assert (response.find ("charset=UTF-8") != std::string::npos);
	assert (response.find ("stale=true") == std::string::npos);
	assert (response.find ("\r\nConnection: close\r\n") != std::string::npos);
	assert (response.size () < 2048);

	const std::string stale = HTTPProxyDigestChallengeResponse (HTTP_PROXY_AUTH_REALM, "n", "o", true);
	assert (stale.find ("stale=true") != std::string::npos);

	// Neither challenge page nor any log label may contain a password.
	const std::string secret = "s3cretpassword";
	for (const std::string & page : { response, stale, HTTPProxyAuthChallengeResponse () })
	{
		assert (page.find (secret) == std::string::npos);
		assert (page.find (RFC7616_PASSWORD) == std::string::npos);
	}
	for (const auto result : { ProxyDigestResult::Accepted, ProxyDigestResult::Missing, ProxyDigestResult::Malformed,
			 ProxyDigestResult::StaleNonce, ProxyDigestResult::BadCredentials, ProxyDigestResult::Replayed })
	{
		const auto label = ProxyDigestResultName (result);
		assert (!label.empty ());
		assert (label.find (secret) == std::string::npos);
	}
	// The Basic challenge keeps its historical, pinned form.
	assert (HTTP_PROXY_AUTH_CHALLENGE == "Basic realm=\"openi2pd\"");
	assert (HTTPProxyAuthChallengeResponse ().find ("\r\nProxy-Authenticate: Basic realm=\"openi2pd\"\r\n")
		!= std::string::npos);
	// A configured realm is escaped into the Basic challenge.
	const std::string custom = HTTPProxyAuthChallengeResponse ("a\"b");
	assert (custom.find ("Basic realm=\"a&quot;b\"") != std::string::npos);
}

void TestDigestCredentialParser ()
{
	ProxyDigestCredentials credentials;
	assert (ParseProxyDigestCredentials (
		"Digest username=\"u\", realm=\"r\", nonce=\"n\", uri=\"/x\", qop=auth, nc=00000001, "
		"cnonce=\"c\", response=\"abc\", algorithm=SHA-256, opaque=\"o\"",
		credentials));
	assert (credentials.username == "u");
	assert (credentials.realm == "r");
	assert (credentials.nonce == "n");
	assert (credentials.uri == "/x");
	assert (credentials.qop == "auth");
	assert (credentials.nc == "00000001");
	assert (credentials.cnonce == "c");
	assert (credentials.response == "abc");
	assert (credentials.hasAlgorithm && credentials.algorithm == "SHA-256");
	assert (credentials.opaque == "o");

	// A quoted-string may escape a quote; the parameter name is
	// case-insensitive.
	ProxyDigestCredentials escaped;
	assert (ParseProxyDigestCredentials (
		"digest USERNAME=\"a\\\"b\", realm=\"r\", nonce=\"n\", uri=\"/x\", qop=auth, nc=00000001, "
		"cnonce=\"c\", response=\"abc\"",
		escaped));
	assert (escaped.username == "a\"b");

	// Missing mandatory parameters, a duplicate parameter and broken
	// quoting.
	ProxyDigestCredentials invalid;
	assert (!ParseProxyDigestCredentials ("Digest realm=\"r\"", invalid));
	assert (!ParseProxyDigestCredentials (
		"Digest username=\"u\", username=\"u2\", realm=\"r\", nonce=\"n\", uri=\"/x\", qop=auth, nc=00000001, "
		"cnonce=\"c\", response=\"abc\"",
		invalid));
	assert (!ParseProxyDigestCredentials (
		"Digest username=\"u, realm=\"r\", nonce=\"n\", uri=\"/x\", qop=auth, nc=00000001, cnonce=\"c\", "
		"response=\"abc\"",
		invalid));
	assert (!ParseProxyDigestCredentials ("", invalid));
	assert (!ParseProxyDigestCredentials ("Basic abc", invalid));
	assert (!ParseProxyDigestCredentials ("Digest " + std::string (PROXY_AUTH_MAX_ENCODED_SIZE + 1, 'a'), invalid));
}
} // namespace

int main ()
{
	TestConstantTimeComparison ();
	TestProxyAuthScopeMatrix ();
	TestHttpBasicAccepted ();
	TestHttpBasicRejected ();
	TestHttpNotConfiguredAndFailClosed ();
	TestChallengeResponse ();
	TestNoCredentialForwarding ();
	TestBlockedClearnetTargets ();
	TestProxyAuthorityNumericTargets ();
	TestSocksFieldBounds ();
	TestSocksUserPass ();
	TestSocksTransportReply ();
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
	TestSocksAsyncPaths ();
#endif
	TestSocksMethodSelection ();
	TestStreamingExit ();
	TestHttpAccounts ();
	TestDigestRFC7616Vectors ();
	TestDigestRejections ();
	TestDigestNonceCount ();
	TestDigestNonceCacheBounds ();
	TestDigestConfiguration ();
	TestDigestChallenges ();
	TestDigestCredentialParser ();
	return 0;
}
