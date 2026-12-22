/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HTTP tunnel incremental parsing regressions.
 */
#include <array>
#include <cassert>
#include <string>
#include <string_view>
#include "I2PTunnelHTTP.h"

using Parser = i2p::client::I2PTunnelHTTPHeader;
using Result = Parser::Result;

static void EverySplit (Parser::Mode mode, const std::string & message, const std::string & expected,
	std::string host = { }, std::string identity = { })
{
	// Fragment only the header. Once complete, production forwards
	// subsequent body buffers directly rather than passing them back
	// through the parser.
	const auto end = message.find ("\r\n\r\n") + 4;
	for (size_t split = 0; split < end; ++split)
	{
		Parser parser (mode, host, identity);
		assert (parser.Feed (std::string_view (message).substr (0, split)) == Result::Incomplete);
		assert (parser.Feed (std::string_view (message).substr (split)) == Result::Complete);
		assert (parser.Output () == expected);
		const auto * data = parser.Output ().data ();
		assert (parser.Feed ("ignored after completion") == Result::Complete);
		assert (parser.Output () == expected && parser.Output ().data () == data);
	}
	Parser bytes (mode, host, identity);
	for (size_t i = 0; i < end - 1; ++i)
		assert (bytes.Feed (std::string_view (message).substr (i, 1)) == Result::Incomplete);
	assert (bytes.Feed (std::string_view (message).substr (end - 1)) == Result::Complete);
	assert (bytes.Output () == expected);
}

static void CheckHTTPGzip ()
{
	using Offer = i2p::client::HTTPGzipOffer;
	using Filter = i2p::client::HTTPGzipFilter;
	using Step = Filter::Result;
	i2p::client::HTTPGzipStats stats;
	assert (!stats.enabled.load ());
	const std::string offer = "X-Accept-Encoding: " + std::string (Offer::JavaOffer) + "\r\n";
	const std::string request = "GET / HTTP/1.1\r\n" + offer + "\r\n";
	for (size_t split = 0; split < request.size (); ++split)
	{
		Parser parser (Parser::Mode::ServerRequest);
		assert (parser.Feed (std::string_view (request).substr (0, split)) == Result::Incomplete);
		assert (parser.Feed (std::string_view (request).substr (split)) == Result::Complete);
		assert (parser.GzipRequested ());
		assert (parser.Output () == "GET / HTTP/1.1\r\nConnection: close\r\n\r\n");
	}
	for (auto field : { "X-Accept-Encoding: x-i2p-gzip;q=0", "Accept-Encoding: x-i2p-gzip;q=0.000",
			 "X-Accept-Encoding: x-i2p-gzip;q=1.1", "X-Accept-Encoding: *", "Accept-Encoding: not-x-i2p-gzip" })
	{
		Parser parser (Parser::Mode::ServerRequest);
		assert (parser.Feed (std::string ("GET / HTTP/1.1\r\n") + field + "\r\n\r\n") == Result::Complete);
		assert (!parser.GzipRequested ());
	}
	for (auto prefix : { "HEAD / HTTP/1.1", "CONNECT example.i2p:443 HTTP/1.1", "GET /?query HTTP/1.1",
			 "GET / HTTP/1.1\r\nAuthorization: test", "GET / HTTP/1.1\r\nCookie: test",
			 "GET / HTTP/1.1\r\nX-Accept-Encoding: x-i2p-gzip;q=0", "GET / HTTP/1.1\r\nUpgrade: websocket" })
	{
		Parser parser (Parser::Mode::ServerRequest);
		assert (parser.Feed (std::string (prefix) + "\r\n" + offer + "\r\n") == Result::Complete);
		assert (!parser.GzipRequested ());
	}

	const std::string header = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nCache-Control: public\r\n";
	const std::string fixed = header + "Content-Length: 4096\r\n\r\n";
	const std::string body (4096, 'z');
	Filter server;
	assert (server.Feed (fixed + body.substr (0, 1), true, &stats) == Step::Pending);
	assert (server.Output ().empty ());
	assert (server.Feed (std::string_view (body).substr (1), true, &stats) == Step::Done);
	const std::string wire (server.Output ());
	assert (wire.find ("Content-Encoding: x-i2p-gzip\r\n") != wire.npos);
	assert (stats.plain.load () == body.size () && stats.encoded.load () < stats.plain.load ());
	assert (server.Feed ("another", true, &stats) == Step::Reject);
	const size_t end = wire.find ("\r\n\r\n") + 4;
	for (size_t split = end; split < wire.size (); ++split)
	{
		Filter client;
		assert (client.Feed (std::string_view (wire).substr (0, split), false, &stats) == Step::Pending);
		assert (client.Output ().empty ());
		assert (client.Feed (std::string_view (wire).substr (split), false, &stats) == Step::Done);
		assert (client.Output () == header + "Connection: close\r\nContent-Length: 4096\r\n\r\n" + body);
		assert (client.Feed (wire, false, &stats) == Step::Reject);
	}
	for (auto field : { "Cache-Control: private", "Cache-Control: no-transform", "Set-Cookie: test",
			 "Content-Encoding: gzip", "Content-Type: image/png", "Content-Range: bytes 0-4095/8192" })
	{
		Filter privateReply;
		assert (privateReply.Feed (header + field + "\r\nContent-Length: 4096\r\n\r\n", true, &stats) == Step::Pass);
	}
	Filter unsolicited;
	assert (unsolicited.Feed (wire, false, nullptr) == Step::Reject);
	auto corrupt = wire;
	corrupt.back () ^= 1;
	auto wrongLength = wire;
	wrongLength.replace (wire.find ("4096"), 4, "4095");
	for (const auto & bad : { corrupt, wrongLength, wire + "HTTP/1.1 200 OK\r\n\r\n",
			header + "Content-Encoding: x-i2p-gzip\r\nContent-Length: 524289\r\n\r\n",
			header + "Content-Encoding: x-i2p-gzip\r\nTransfer-Encoding: chunked\r\nContent-Length: 1\r\n\r\n" })
	{
		Filter invalid;
		assert (invalid.Feed (bad, false, &stats) == Step::Reject && invalid.Output ().empty ());
	}
	Parser sequential (Parser::Mode::SequentialResponse);
	assert (sequential.Feed (wire) == Result::Rejected);
	Parser ordinary (Parser::Mode::ClientResponse);
	assert (ordinary.Feed (wire) == Result::Complete && ordinary.HasI2PCoding ());

	// Java may gzip chunk framing. Publish one normalized body.
	const std::string chunks = "800\r\n" + std::string (2048, 'a') + "\r\n0\r\n\r\n";
	Filter fixture;
	assert (fixture.Feed (header + "Content-Length: " + std::to_string (chunks.size ()) + "\r\n\r\n" + chunks,
		true, &stats) == Step::Done);
	auto compressed = fixture.Output ();
	const auto payload = compressed.substr (compressed.find ("\r\n\r\n") + 4);
	Filter chunked;
	assert (chunked.Feed (header + "Transfer-Encoding: chunked\r\nContent-Encoding: x-i2p-gzip\r\n\r\n"
		+ std::string (payload), false, &stats) == Step::Done);
	assert (chunked.Output () == header + "Connection: close\r\nContent-Length: 2048\r\n\r\n" + std::string (2048, 'a'));

	std::array<Filter, 17> bounded;
	size_t admitted = 0;
	for (auto & slot : bounded)
		if (slot.Feed (wire.substr (0, end), false, &stats) == Step::Pending) ++admitted;
	assert (admitted > 0 && admitted <= 16);
}

int main ()
{
	CheckHTTPGzip ();
	const std::string first = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 3\r\n\r\none";
	const std::string expectedFirst = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: keep-alive\r\n\r\none";
	EverySplit (Parser::Mode::SequentialResponse, first, expectedFirst);
	Parser second (Parser::Mode::SequentialResponse);
	assert (second.Feed ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") == Result::Complete);
	assert (second.ContentLength () == 0);
	for (auto bad : {
		"HTTP/1.1 200 OK\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\nextra",
		"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length : 0\r\n\r\n",
		"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: Upgrade\r\n\r\n" })
	{
		Parser invalid (Parser::Mode::SequentialResponse);
		assert (invalid.Feed (bad) == Result::Rejected);
		assert (!invalid.ContentLength ());
	}
	const std::string body ("a\0b\r\n", 6);
	EverySplit (Parser::Mode::ClientRequest, "GET / HTTP/1.1\r\nHost: peer\r\nConnection: Upgrade\r\n\r\n" + body,
		"GET / HTTP/1.1\r\nHost: peer\r\nConnection: Upgrade\r\nProxy-Connection: close\r\n\r\n" + body);
	// A request without `Connection` keeps the synthesised
	// `Connection: close` even when it already carried the proxy-scoped
	// `Proxy-Connection` header: the two headers are independent, and the
	// tunnel handles exactly one request per connection.
	EverySplit (Parser::Mode::ClientRequest,
		"GET / HTTP/1.1\r\nConnection: keep-alive\r\nProxy-Connection: keep-alive\r\n\r\n",
		"GET / HTTP/1.1\r\nConnection: close\r\nProxy-Connection: close\r\n\r\n");
	EverySplit (Parser::Mode::ClientRequest, "GET / HTTP/1.1\r\npRoXy-CoNnEcTiOn: keep-alive\r\n\r\n",
		"GET / HTTP/1.1\r\nProxy-Connection: close\r\nConnection: close\r\n\r\n");
	EverySplit (Parser::Mode::ServerRequest,
		"GET / HTTP/1.1\r\nHost: peer\r\nConnection: Upgrade\r\nKeep-Alive: 10\r\nX-I2P-DestHash: forged\r\n\r\n"
			+ body,
		"GET / HTTP/1.1\r\nHost: local\r\nConnection: Upgrade\r\nX-I2P-DestHash: trusted\r\n\r\n" + body, "local",
		"X-I2P-DestHash: trusted\r\n");
	EverySplit (Parser::Mode::ServerResponse,
		"HTTP/1.1 200 OK\r\nServer: private\r\nDate: now\r\nX-Runtime: 10\r\nX-Powered-By: private\r\nProxy-Foo: "
		"private\r\nContent-Length: 6\r\n\r\n"
			+ body,
		"HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\n" + body);
	// Header-name matching is ASCII case-insensitive. The trusted identity
	// header is re-injected after the request headers, never accepted from
	// the untrusted client spelling.
	EverySplit (Parser::Mode::ServerRequest,
		"GET / HTTP/1.1\r\nhOsT: peer\r\nkEeP-aLiVe: 1\r\nx-i2p-desthash: forged\r\ncOnNeCtIoN: uPgRaDe\r\n\r\n" + body,
		"GET / HTTP/1.1\r\nHost: local\r\ncOnNeCtIoN: uPgRaDe\r\nX-I2P-DestHash: trusted\r\n\r\n" + body, "local",
		"X-I2P-DestHash: trusted\r\n");
	EverySplit (Parser::Mode::ServerRequest, "GET / HTTP/1.1\r\nconnection: upgrade\r\n\r\n",
		"GET / HTTP/1.1\r\nconnection: upgrade\r\n\r\n");
	// Connection option tokens are case-insensitive, so a mixed-case
	// spelling of a websocket upgrade is forwarded rather than being
	// rewritten to `close`.
	using i2p::client::HasConnectionUpgradeToken;
	assert (HasConnectionUpgradeToken ("Upgrade"));
	assert (HasConnectionUpgradeToken ("upgrade"));
	assert (HasConnectionUpgradeToken ("uPgRaDe"));
	assert (HasConnectionUpgradeToken ("keep-alive, Upgrade"));
	assert (!HasConnectionUpgradeToken (""));
	assert (!HasConnectionUpgradeToken ("keep-alive"));
	assert (!HasConnectionUpgradeToken ("xupgrade"));
	assert (!HasConnectionUpgradeToken ("upgrader"));

	// Request output is borrowed by async_write while independent TCP
	// response
	// fragments arrive. Response state must never overwrite request
	// storage.
	Parser request (Parser::Mode::ServerRequest), response (Parser::Mode::ServerResponse);
	assert (request.Feed ("GET / HTTP/1.1\r\nConnection: Upgrade\r\n\r\n") == Result::Complete);
	const auto saved = request.Output ();
	const auto * borrowed = request.Output ().data ();
	assert (response.Feed ("HTTP/1.1 200 OK\r\n") == Result::Incomplete);
	assert (response.Feed ("Content-Length: 0\r\n\r\n") == Result::Complete);
	assert (response.Output () == "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	assert (request.Output () == saved && request.Output ().data () == borrowed);

	for (size_t bytes : { 8192u, 8193u })
	{
		Parser parser (Parser::Mode::ServerResponse);
		std::string header = "HTTP/1.1 200 OK\r\nX: ";
		header += std::string (bytes - header.size () - 4, 'a');
		header += "\r\n\r\n";
		const auto expected = bytes == 8192 ? Result::Complete : Result::Rejected;
		assert (parser.Feed (header) == expected);
		if (expected == Result::Rejected) assert (parser.Feed ("\r\n") == Result::Rejected);
	}
	for (size_t lines : { 100u, 101u })
	{
		Parser parser (Parser::Mode::ServerResponse);
		std::string header = "HTTP/1.1 200 OK\r\n";
		for (size_t i = 1; i < lines; ++i) header += "X: a\r\n";
		header += "\r\n";
		assert (parser.Feed (header) == (lines == 100 ? Result::Complete : Result::Rejected));
	}
	for (size_t lines : { 99u, 100u })
	{
		Parser parser (Parser::Mode::ClientRequest);
		std::string header = "GET / HTTP/1.1\r\n";
		for (size_t i = 1; i < lines; ++i) header += "X: a\r\n";
		header += "\r\n";
		assert (parser.Feed (header) == (lines == 99 ? Result::Complete : Result::Rejected));
	}
	Parser unterminated (Parser::Mode::ServerResponse);
	for (size_t i = 0; i < 8192; ++i) assert (unterminated.Feed ("a") == Result::Incomplete);
	assert (unterminated.Feed ("a") == Result::Rejected);
	Parser expansion (Parser::Mode::ServerRequest, { }, std::string (8193, 'a'));
	assert (expansion.Feed ("GET / HTTP/1.1\r\n\r\n") == Result::Rejected);
	Parser folded (Parser::Mode::ServerRequest);
	assert (folded.Feed ("GET / HTTP/1.1\r\n X-I2P-DestHash: forged\r\n\r\n") == Result::Rejected);
	Parser tabbed (Parser::Mode::ClientRequest);
	assert (tabbed.Feed ("GET / HTTP/1.1\r\n\tProxy-Connection: keep-alive\r\n\r\n") == Result::Rejected);
	for (const char * malformed : { "GET / HTTP/1.1\r\nUser-Agent : value\r\n\r\n",
			 "GET / HTTP/1.1\r\nX-Test: a\rb\r\n\r\n", "GET / HTTP/1.1\r\nMissingColon\r\n\r\n" })
	{
		Parser invalid (Parser::Mode::ServerRequest);
		assert (invalid.Feed (malformed) == Result::Rejected);
	}
	{
		const std::string withNul = std::string ("GET / HTTP/1.1\r\nX-Test: a") + '\0' + "b\r\n\r\n";
		Parser invalid (Parser::Mode::ServerRequest);
		assert (invalid.Feed (withNul) == Result::Rejected);
	}
	assert (!HasConnectionUpgradeToken ("upgrade2"));
	assert (!HasConnectionUpgradeToken ("upgrade!"));
	Parser missingHost (Parser::Mode::ServerRequest, "local", "X-I2P-DestHash: trusted\r\n");
	assert (missingHost.Feed ("GET / HTTP/1.1\r\n\r\n") == Result::Complete);
	assert (missingHost.Output ()
		== "GET / HTTP/1.1\r\nConnection: close\r\nHost: local\r\nX-I2P-DestHash: trusted\r\n\r\n");
	Parser responseCase (Parser::Mode::ServerResponse);
	assert (responseCase.Feed ("HTTP/1.1 200 OK\r\nsErVeR: private\r\ndAtE: now\r\nx-runtime: 10\r\n"
							   "X-POWERED-BY: private\r\npRoXy-Foo: private\r\nContent-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (responseCase.Output () == "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	Parser clientResponse (Parser::Mode::ClientResponse);
	assert (clientResponse.Feed (
				"HTTP/1.1 200 OK\r\nConnection: close\r\nForwarded: for=1.2.3.4\r\nVia: 1.1 proxy\r\n"
				"Proxy: private\r\nX-Forwarded-For: 10.0.0.1\r\nContent-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (clientResponse.Output () == "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
	return 0;
}
