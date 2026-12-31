/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: HTTP tunnel incremental parsing regressions.
 */
#include <array>
#include <cassert>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "I2PTunnelHTTP.h"

using Parser = i2p::client::I2PTunnelHTTPHeader;
using Result = Parser::Result;
using Action = i2p::client::I2PHTTPServerAction;
using ActionType = i2p::client::I2PHTTPServerActionType;
using Session = i2p::client::I2PHTTPServerSession;
using Decision = i2p::client::I2PHTTPServerPolicyDecision;

static size_t CountActions (const std::vector<Action> & actions, ActionType type)
{
	size_t count = 0;
	for (const auto & action : actions)
		if (action.type == type) ++count;
	return count;
}

static std::string JoinActions (const std::vector<Action> & actions, ActionType type)
{
	std::string out;
	for (const auto & action : actions)
		if (action.type == type) out += action.data;
	return out;
}

static void CheckRequestClassification ()
{
	const std::string get = "GET / HTTP/1.1\r\nHost: peer\r\n\r\n";
	for (const auto & [text, expected] : std::array<std::pair<std::string_view, bool>, 11> {
			 { { get, true }, { "GET / HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\n\r\n", true },
				 { "GET / HTTP/1.1\r\nHost: peer\r\nConnection: close\r\n\r\n", false },
				 { "GET / HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive, close\r\n\r\n", false },
				 { "GET / HTTP/1.1\r\nHost: peer\r\nConnection: Upgrade\r\n\r\n", false },
				 { "GET / HTTP/1.0\r\nHost: peer\r\n\r\n", false }, { "HEAD / HTTP/1.1\r\nHost: peer\r\n\r\n", true },
				 { "POST / HTTP/1.1\r\nHost: peer\r\nContent-Length: 0\r\n\r\n", false },
				 { "GET / HTTP/1.1\r\nHost: peer\r\nContent-Length: 0\r\n\r\n", true },
				 { "GET / HTTP/1.1\r\nHost: peer\r\nContent-Length: 5\r\n\r\n", false },
				 { "POST / HTTP/1.1\r\nHost: peer\r\nTransfer-Encoding: chunked\r\n\r\n", false } } })
	{
		Parser parser (Parser::Mode::ServerRequest, "local", "X-I2P-DestHash: trusted\r\n");
		assert (parser.Feed (text) == Result::Complete);
		assert (parser.RequestKeepAliveEligible () == expected);
		assert (parser.RequestHasConnectionUpgrade () == (text.find ("Upgrade") != std::string_view::npos));
		if (text.find ("Content-Length: 5") != std::string_view::npos)
		{
			assert (parser.RequestHasBody ());
			assert (parser.RequestContentLength () == 5);
		}
		if (text.find ("Transfer-Encoding: chunked") != std::string_view::npos)
		{
			assert (parser.RequestHasBody ());
			assert (parser.RequestIsChunked ());
		}
	}
	for (const char * bad : { "GET / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\n",
			 "GET / HTTP/1.1\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n",
			 "POST / HTTP/1.1\r\nTransfer-Encoding: gzip\r\n\r\n", "GET / HTTP/1.1\r\nContent-Length: x\r\n\r\n",
			 "GET / HTTP/1.1\r\nConnection:\r\n\r\n" })
	{
		Parser parser (Parser::Mode::ServerRequest);
		assert (parser.Feed (bad) == Result::Rejected);
	}
	Parser noHost (Parser::Mode::ServerRequest);
	assert (noHost.Feed ("GET / HTTP/1.1\r\n\r\n") == Result::Complete);
	assert (noHost.RequestKeepAliveEligible ());
	Parser head (Parser::Mode::ServerRequest);
	assert (head.Feed ("HEAD / HTTP/1.1\r\nHost: peer\r\n\r\n") == Result::Complete);
	assert (head.RequestMethod () == "HEAD");
	assert (head.RequestIsHTTP11 () && !head.RequestIsChunked ());
	assert (!head.RequestHasBody ());
}

static void CheckResponseClassification ()
{
	using Body = i2p::client::I2PHTTPServerBodyMode;
	struct Case
	{
		const char * header;
		bool complete;
		bool eligible;
		Body body;
		bool connectionClose;
	};
	const std::array<Case, 13> cases { { { "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n", true, true,
											 Body::ContentLength, false },
		{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", true, true, Body::Chunked, false },
		{ "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n", false, false, Body::NoBody,
			false },
		{ "HTTP/1.1 200 OK\r\n\r\n", true, false, Body::CloseDelimited, true },
		{ "HTTP/1.0 200 OK\r\nContent-Length: 5\r\n\r\n", true, false, Body::ContentLength, true },
		{ "HTTP/1.1 204 No Content\r\n\r\n", true, true, Body::NoBody, false },
		{ "HTTP/1.1 304 Not Modified\r\n\r\n", true, true, Body::NoBody, false },
		{ "HTTP/1.1 100 Continue\r\n\r\n", true, false, Body::NoBody, true },
		{ "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 0\r\n\r\n", true, false, Body::ContentLength, true },
		{ "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n", true, false,
			Body::NoBody, false },
		{ "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n", false, false, Body::NoBody, false },
		{ "HTTP/1.1 200 OK\r\nContent-Length: nope\r\n\r\n", false, false, Body::NoBody, false },
		{ "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n", false, false, Body::NoBody, false } } };
	for (const auto & test : cases)
	{
		Parser parser (Parser::Mode::ServerResponse);
		const auto result = parser.Feed (test.header);
		assert ((result == Result::Complete) == test.complete);
		if (!test.complete)
		{
			assert (result == Result::Rejected);
			assert (!parser.ResponseKeepAliveEligible ());
			continue;
		}
		assert (parser.ResponseKeepAliveEligible () == test.eligible);
		assert (parser.ResponseBodyMode (false) == test.body);
		assert (parser.ResponseHasConnectionClose ()
			== (std::string_view (test.header).find ("Connection: close") != std::string_view::npos));
		const std::string header (parser.HeaderOutput ());
		if (parser.ResponseStatus () == 101)
			assert (header.find ("Connection: Upgrade\r\n") != std::string::npos);
		else if (test.connectionClose)
			assert (header.find ("Connection: close\r\n") != std::string::npos);
		else
			assert (header.find ("Connection: close\r\n") == std::string::npos);
	}
	Parser head (Parser::Mode::ServerResponse);
	assert (head.Feed ("HTTP/1.1 200 OK\r\nContent-Length: 12345\r\n\r\n") == Result::Complete);
	assert (head.ResponseBodyMode (true) == Body::NoBody);
	assert (head.ResponseKeepAliveEligible ());
	Parser headClose (Parser::Mode::ServerResponse);
	assert (headClose.Feed ("HTTP/1.1 200 OK\r\n\r\n") == Result::Complete);
	assert (headClose.ResponseBodyMode (true) == Body::NoBody);
	assert (!headClose.ResponseKeepAliveEligible ());
}

static void CheckResponseSupercookieFilter ()
{
	using i2p::client::IsI2PSupercookieResponseHeader;
	for (const char * header : { "Set-Cookie: sid=1; Domain=.i2p",
			 "set-cookie: sid=1; domain=i2p; Path=/", "Set-Cookie: a=1;DOMAIN=\"b32.i2p\"",
			 "Set-Cookie: a=1; domain=.b32.i2p.alt; Secure", "Set-Cookie: a=1; path=/; domain = .I2P",
			 "Set-Cookie: a=1; Domain=.i2p.", "Set-Cookie: a=1; domain=b32.i2p.; Path=/",
			 "Set-Cookie: a=1; Domain=.i2p..", "Set-Cookie: a=1; Domain=.i2p.alt." })
		assert (IsI2PSupercookieResponseHeader (header));
	for (const char * header : { "Set-Cookie: a=1", "Set-Cookie: a=1; Domain=example.i2p",
			 "Set-Cookie: a=1; Domain=noti2p", "Set-Cookie: a=1; Domain=i2p.example.com",
			 "X-Set-Cookie: a=1; Domain=.i2p", "Set-Cookie2: a=1; Domain=.i2p", "Set-Cookie" })
		assert (!IsI2PSupercookieResponseHeader (header));

	Parser clientResponse (Parser::Mode::ClientResponse);
	assert (clientResponse.Feed ("HTTP/1.1 200 OK\r\n"
								 "Set-Cookie: sid=1; Domain=.i2p; Path=/\r\n"
								 "Set-Cookie: keep=1; Path=/\r\n"
								 "Content-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (clientResponse.Output ().find ("sid=1") == std::string::npos);
	assert (clientResponse.Output ().find ("Set-Cookie: keep=1; Path=/\r\n") != std::string::npos);

	Parser sequential (Parser::Mode::SequentialResponse);
	assert (sequential.Feed ("HTTP/1.1 200 OK\r\n"
							 "Set-Cookie: sid=1; Domain=b32.i2p\r\n"
							 "Set-Cookie: keep=1\r\n"
							 "Content-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (sequential.Output ().find ("sid=1") == std::string::npos);
	assert (sequential.Output ().find ("Set-Cookie: keep=1\r\n") != std::string::npos);

	Parser serverResponse (Parser::Mode::ServerResponse);
	assert (serverResponse.Feed ("HTTP/1.1 200 OK\r\n"
								 "Set-Cookie: sid=1; Domain=.i2p\r\n"
								 "Content-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (serverResponse.Output ().find ("sid=1") == std::string::npos);
}

static void CheckChunkedTracker ()
{
	using Tracker = i2p::client::I2PHTTPChunkedTracker;
	using ChunkResult = Tracker::Result;
	Tracker tracker;
	const std::string body = "4\r\nWiki\r\n5;ext=1\r\npedia\r\n0\r\nX-Trailer: yes\r\n\r\n";
	for (size_t split = 0; split < body.size (); ++split)
	{
		tracker.Reset ();
		assert (tracker.Feed (std::string_view (body).substr (0, split)) == ChunkResult::Incomplete);
		assert (tracker.Feed (std::string_view (body).substr (split)) == ChunkResult::Complete);
		assert (tracker.Consumed () == body.size ());
	}
	tracker.Reset ();
	assert (tracker.Feed ("4\r\nWiki\r\n0\r\n\r\nEXTRA") == ChunkResult::Complete);
	assert (tracker.Consumed () == 14);
	assert (tracker.Feed ("x") == ChunkResult::Rejected);
	for (const char * bad :
		{ "z\r\n\r\n", "4\r\nWikiX\r\n0\r\n\r\n", "4\r\nWiki\r\n0\r\nBadTrailer\r\n\r\n", "1\r\nA\r\n0\r\n\r\nx" })
	{
		Tracker invalid;
		const auto result = invalid.Feed (bad);
		assert (result == ChunkResult::Rejected
			|| (result == ChunkResult::Complete && invalid.Consumed () < std::string_view (bad).size ()));
	}
	Tracker longLine;
	assert (longLine.Feed ("1;" + std::string (Tracker::MAX_CHUNK_LINE_SIZE + 2, 'a')) == ChunkResult::Rejected);
}

static void CheckSequentialSession ()
{
	std::vector<std::string> seen;
	auto policy = [&seen] (std::string_view header)
	{
		seen.emplace_back (header);
		if (header.find ("GET /blocked ") != std::string_view::npos) return Decision::eForbidden;
		if (header.find ("POST /many ") != std::string_view::npos) return Decision::eTooManyRequests;
		return Decision::eAllow;
	};
	Session session ("local", "X-I2P-DestHash: trusted\r\n", true, policy);
	auto actions = session.Start ();
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	assert (session.AwaitingRequestHeader ());
	assert (session.HeaderTimeout () == std::chrono::seconds (15));
	const std::string first
		= "GET /one HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\nX-I2P-DestHash: forged\r\n\r\n";
	actions = session.FeedClient (first);
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (seen.size () == 1);
	assert (seen[0].find ("Host: local\r\n") != std::string::npos);
	assert (seen[0].find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	assert (seen[0].find ("forged") == std::string::npos);
	actions = session.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	const auto firstHeader = JoinActions (actions, ActionType::WriteBackend);
	assert (firstHeader.find ("GET /one HTTP/1.1\r\nHost: local\r\nConnection: close\r\n") != std::string::npos);
	assert (firstHeader.find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	assert (firstHeader.find ("forged") == std::string::npos);
	assert (session.AwaitingResponseHeader ());
	actions = session.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello");
	assert (CountActions (actions, ActionType::WriteClient) == 2);
	assert (JoinActions (actions, ActionType::WriteClient) == "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close") == std::string::npos);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (session.WaitingClientFlush ());
	actions = session.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	assert (CountActions (actions, ActionType::CloseClient) == 0);
	assert (session.AwaitingRequestHeader ());
	assert (session.HeaderTimeout () == std::chrono::seconds (130));
	const std::string second = "GET /two HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\n\r\n";
	actions = session.FeedClient (second);
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (seen.size () == 2);
	actions = session.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	const auto secondHeader = JoinActions (actions, ActionType::WriteBackend);
	assert (secondHeader.find ("GET /two HTTP/1.1\r\nHost: local\r\nConnection: close\r\n") != std::string::npos);
	assert (secondHeader.find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	actions = session.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (session.WaitingClientFlush ());
	actions = session.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	actions = session.FeedClient ("GET /three HTTP/1.1\r\nHost: peer\r\nConnection: close\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	actions = session.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	actions = session.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	actions = session.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (session.IsClosed ());
}

static void CheckCoalescedSession ()
{
	std::vector<std::string> seen;
	auto policy = [&seen] (std::string_view header)
	{
		seen.emplace_back (header);
		return header.find ("GET /blocked ") != std::string_view::npos ? Decision::eForbidden : Decision::eAllow;
	};
	const std::string first = "GET /one HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\n\r\n";
	const std::string second = "GET /two HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\n\r\n";
	Session session ("local", "X-I2P-DestHash: trusted\r\n", true, policy);
	session.Start ();
	auto actions = session.FeedClient (first + second);
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (seen.size () == 1 && seen[0].find ("/two") == std::string::npos);
	actions = session.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	assert (JoinActions (actions, ActionType::WriteBackend).find ("/two") == std::string::npos);
	actions = session.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n1");
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (JoinActions (actions, ActionType::WriteClient).find ("/two") == std::string::npos);
	actions = session.OnClientWritesDrained ();
	assert (seen.size () == 2 && seen[1].find ("GET /two ") != std::string::npos);
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	actions = session.OnBackendConnected ();
	const auto secondHeader = JoinActions (actions, ActionType::WriteBackend);
	assert (secondHeader.find ("GET /two HTTP/1.1\r\nHost: local\r\nConnection: close\r\n") != std::string::npos);
	assert (secondHeader.find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);

	// A denied second request is never opened on a backend or forwarded raw.
	Session denied ("local", "X-I2P-DestHash: trusted\r\n", true, policy);
	seen.clear ();
	denied.Start ();
	actions = denied.FeedClient (first + "GET /blocked HTTP/1.1\r\nHost: peer\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	actions = denied.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	actions = denied.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n1");
	actions = denied.OnClientWritesDrained ();
	assert (seen.size () == 2 && seen[1].find ("/blocked") != std::string::npos);
	assert (CountActions (actions, ActionType::OpenBackend) == 0);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (CountActions (actions, ActionType::WriteClient) == 1);
	assert (JoinActions (actions, ActionType::WriteClient).find ("403 Forbidden") != std::string::npos);
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (denied.IsClosed ());

	Session oversized ("local", { }, true);
	oversized.Start ();
	actions = oversized.FeedClient (first + std::string (i2p::client::I2P_TUNNEL_HTTP_MAX_PIPELINE_BYTES + 1, 'x'));
	assert (CountActions (actions, ActionType::OpenBackend) == 0);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (oversized.IsClosed ());
}

static void CheckSessionBodiesAndModes ()
{
	// POST body prefix in the header read, bounded streaming and no keepalive.
	Session post ("local", "X-I2P-DestHash: trusted\r\n", true);
	post.Start ();
	auto actions = post.FeedClient (
		"POST /upload HTTP/1.1\r\nHost: peer\r\nContent-Length: 4\r\nConnection: keep-alive\r\n\r\nDATA");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	actions = post.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 2);
	assert (JoinActions (actions, ActionType::WriteBackend).ends_with ("\r\n\r\nDATA"));
	assert (CountActions (actions, ActionType::RequestClientData) == 0);
	actions = post.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	actions = post.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (CountActions (actions, ActionType::RequestClientData) == 0);

	Session split ("local", { }, true);
	split.Start ();
	actions = split.FeedClient ("POST /upload HTTP/1.1\r\nHost: peer\r\nContent-Length: 4\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	actions = split.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	actions = split.FeedClient ("DA");
	assert (JoinActions (actions, ActionType::WriteBackend) == "DA");
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	actions = split.FeedClient ("TA");
	assert (JoinActions (actions, ActionType::WriteBackend) == "TA");
	assert (CountActions (actions, ActionType::RequestClientData) == 0);
	actions = split.FeedClient ("X");
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session chunked ("local", { }, true);
	chunked.Start ();
	actions = chunked.FeedClient ("POST /upload HTTP/1.1\r\nHost: peer\r\nTransfer-Encoding: chunked\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	actions = chunked.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	actions = chunked.FeedClient ("4\r\nDATA\r\n0\r\n\r\n");
	assert (JoinActions (actions, ActionType::WriteBackend) == "4\r\nDATA\r\n0\r\n\r\n");
	assert (CountActions (actions, ActionType::RequestClientData) == 0);
	actions = chunked.FeedClient ("x");
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session badChunk ("local", { }, true);
	badChunk.Start ();
	actions = badChunk.FeedClient ("POST /upload HTTP/1.1\r\nHost: peer\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 0);
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	// No backend keepalive, close-delimited responses and short responses.
	Session closeDelimited ("local", { }, true);
	closeDelimited.Start ();
	closeDelimited.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	actions = closeDelimited.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	actions = closeDelimited.FeedBackend ("HTTP/1.1 200 OK\r\n\r\npart");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	assert (JoinActions (actions, ActionType::WriteClient).ends_with ("part"));
	assert (CountActions (actions, ActionType::CloseBackend) == 0);
	actions = closeDelimited.OnBackendEof ();
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (closeDelimited.WaitingClientFlush ());
	actions = closeDelimited.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session shortBody ("local", { }, true);
	shortBody.Start ();
	shortBody.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	shortBody.OnBackendConnected ();
	actions = shortBody.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nab");
	assert (JoinActions (actions, ActionType::WriteClient).ends_with ("ab"));
	actions = shortBody.OnBackendEof ();
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	for (const char * bad : { "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n",
			 "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\n",
			 "HTTP/1.1 200 OK\r\nContent-Length: x\r\n\r\n" })
	{
		Session invalid ("local", { }, true);
		invalid.Start ();
		invalid.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
		invalid.OnBackendConnected ();
		actions = invalid.FeedBackend (bad);
		assert (CountActions (actions, ActionType::WriteClient) == 0);
		assert (CountActions (actions, ActionType::CloseBackend) == 1);
		assert (CountActions (actions, ActionType::CloseClient) == 1);
	}

	// 204/304 responses have no body and stay reusable; 1xx is not.
	Session noContent ("local", { }, true);
	noContent.Start ();
	noContent.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	noContent.OnBackendConnected ();
	actions = noContent.FeedBackend ("HTTP/1.1 204 No Content\r\n\r\n");
	assert (CountActions (actions, ActionType::WriteClient) == 1);
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close") == std::string::npos);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	actions = noContent.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::RequestClientData) == 1);

	Session continue100 ("local", { }, true);
	continue100.Start ();
	continue100.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	continue100.OnBackendConnected ();
	actions = continue100.FeedBackend ("HTTP/1.1 100 Continue\r\n\r\n");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	actions = continue100.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session head ("local", { }, true);
	head.Start ();
	head.FeedClient ("HEAD / HTTP/1.1\r\nHost: peer\r\n\r\n");
	actions = head.OnBackendConnected ();
	assert (CountActions (actions, ActionType::WriteBackend) == 1);
	actions = head.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 12345\r\n\r\n");
	assert (CountActions (actions, ActionType::WriteClient) == 1);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	actions = head.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	// A body on a HEAD response is ambiguous and closes.
	Session headBody ("local", { }, true);
	headBody.Start ();
	headBody.FeedClient ("HEAD / HTTP/1.1\r\nHost: peer\r\n\r\n");
	headBody.OnBackendConnected ();
	actions = headBody.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nx");
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session disabled ("local", { }, false);
	disabled.Start ();
	actions = disabled.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	disabled.OnBackendConnected ();
	actions = disabled.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	actions = disabled.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session http10 ("local", { }, true);
	http10.Start ();
	http10.FeedClient ("GET / HTTP/1.0\r\nHost: peer\r\n\r\n");
	http10.OnBackendConnected ();
	actions = http10.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	assert (JoinActions (actions, ActionType::WriteClient).find ("Connection: close\r\n") != std::string::npos);
	actions = http10.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);
}

static void CheckSessionUpgradeAndGzip ()
{
	Session upgrade ("local", "X-I2P-DestHash: trusted\r\n", true);
	upgrade.Start ();
	auto actions = upgrade.FeedClient (
		"GET /ws HTTP/1.1\r\nHost: peer\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\nEARLY");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	assert (CountActions (actions, ActionType::WriteBackend) == 0);
	actions = upgrade.OnBackendConnected ();
	const auto requestHeader = JoinActions (actions, ActionType::WriteBackend);
	assert (requestHeader.find ("Connection: Upgrade\r\n") != std::string::npos);
	assert (requestHeader.find ("EARLY") == std::string::npos);
	actions = upgrade.FeedBackend (
		"HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\nSRV");
	assert (CountActions (actions, ActionType::WriteClient) == 2);
	const auto upgradeResponse = JoinActions (actions, ActionType::WriteClient);
	assert (upgradeResponse.find ("Connection: Upgrade\r\n") != std::string::npos);
	assert (upgradeResponse.ends_with ("SRV"));
	assert (JoinActions (actions, ActionType::WriteBackend) == "EARLY");
	assert (CountActions (actions, ActionType::RequestClientData) == 1);
	assert (upgrade.IsUpgraded ());
	actions = upgrade.FeedClient ("CFRAME");
	assert (JoinActions (actions, ActionType::WriteBackend) == "CFRAME");
	actions = upgrade.FeedBackend ("SFRAME");
	assert (JoinActions (actions, ActionType::WriteClient) == "SFRAME");
	actions = upgrade.OnBackendEof ();
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	actions = upgrade.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	auto stats = std::make_shared<i2p::client::HTTPGzipStats> ();
	stats->enabled = true;
	Session gzip ("local", { }, true, nullptr, stats);
	gzip.Start ();
	actions = gzip.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\nX-Accept-Encoding: x-i2p-gzip\r\n\r\n");
	assert (CountActions (actions, ActionType::OpenBackend) == 1);
	gzip.OnBackendConnected ();
	const std::string header = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
							   "Cache-Control: public\r\nContent-Length: 1300\r\n\r\n";
	actions = gzip.FeedBackend (header);
	assert (CountActions (actions, ActionType::WriteClient) == 0);
	const std::string body (1300, 'a');
	actions = gzip.FeedBackend (std::string_view (body).substr (0, 600));
	assert (CountActions (actions, ActionType::WriteClient) == 0);
	actions = gzip.FeedBackend (std::string_view (body).substr (600));
	assert (CountActions (actions, ActionType::WriteClient) == 1);
	const auto compressed = JoinActions (actions, ActionType::WriteClient);
	assert (compressed.find ("Connection: close\r\n") != std::string::npos);
	assert (compressed.find ("Content-Encoding: x-i2p-gzip\r\n") != std::string::npos);
	assert (stats->plain.load () == 1300 && stats->encoded.load () > 0);
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	actions = gzip.OnClientWritesDrained ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);
}

static void CheckSessionTimeoutsAndCaps ()
{
	Session first ("local", { }, true);
	first.Start ();
	assert (first.AwaitingRequestHeader ());
	assert (first.HeaderTimeout () == std::chrono::seconds (15));
	auto actions = first.OnHeaderTimeout ();
	assert (CountActions (actions, ActionType::WriteClient) == 1);
	assert (JoinActions (actions, ActionType::WriteClient).find ("408 Request Timeout") != std::string::npos);
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (first.IsClosed ());

	Session keep ("local", { }, true);
	keep.Start ();
	keep.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	keep.OnBackendConnected ();
	keep.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
	auto next = keep.OnClientWritesDrained ();
	assert (CountActions (next, ActionType::RequestClientData) == 1);
	assert (keep.HeaderTimeout () == std::chrono::seconds (130));
	actions = keep.OnHeaderTimeout ();
	assert (CountActions (actions, ActionType::WriteClient) == 0);
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (keep.IsClosed ());

	Session oversized ("local", { }, true);
	oversized.Start ();
	actions = oversized.FeedClient (std::string (i2p::client::I2P_TUNNEL_HTTP_MAX_HEADER_SIZE + 1, 'a'));
	assert (CountActions (actions, ActionType::OpenBackend) == 0);
	assert (CountActions (actions, ActionType::CloseClient) == 1);
	assert (oversized.IsClosed ());

	Session eof ("local", { }, true);
	eof.Start ();
	actions = eof.OnClientEof ();
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session io ("local", { }, true);
	io.Start ();
	io.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
	io.OnBackendConnected ();
	actions = io.OnIoTimeout ();
	assert (CountActions (actions, ActionType::CloseBackend) == 1);
	assert (CountActions (actions, ActionType::CloseClient) == 1);

	Session many ("local", { }, true);
	many.Start ();
	for (size_t i = 0; i < i2p::client::I2P_TUNNEL_HTTP_MAX_REQUESTS; ++i)
	{
		actions = many.FeedClient ("GET / HTTP/1.1\r\nHost: peer\r\n\r\n");
		assert (CountActions (actions, ActionType::OpenBackend) == 1);
		actions = many.OnBackendConnected ();
		assert (CountActions (actions, ActionType::WriteBackend) == 1);
		actions = many.FeedBackend ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
		assert (CountActions (actions, ActionType::CloseBackend) == 1);
		actions = many.OnClientWritesDrained ();
		if (i + 1 == i2p::client::I2P_TUNNEL_HTTP_MAX_REQUESTS)
			assert (CountActions (actions, ActionType::CloseClient) == 1);
		else
			assert (CountActions (actions, ActionType::RequestClientData) == 1);
	}
	assert (many.IsClosed ());
}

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
	assert (
		fixture.Feed (header + "Content-Length: " + std::to_string (chunks.size ()) + "\r\n\r\n" + chunks, true, &stats)
		== Step::Done);
	auto compressed = fixture.Output ();
	const auto payload = compressed.substr (compressed.find ("\r\n\r\n") + 4);
	Filter chunked;
	assert (chunked.Feed (
				header + "Transfer-Encoding: chunked\r\nContent-Encoding: x-i2p-gzip\r\n\r\n" + std::string (payload),
				false, &stats)
		== Step::Done);
	assert (
		chunked.Output () == header + "Connection: close\r\nContent-Length: 2048\r\n\r\n" + std::string (2048, 'a'));

	std::array<Filter, 17> bounded;
	size_t admitted = 0;
	for (auto & slot : bounded)
		if (slot.Feed (wire.substr (0, end), false, &stats) == Step::Pending) ++admitted;
	assert (admitted > 0 && admitted <= 16);
}

int main ()
{
	CheckHTTPGzip ();
	CheckRequestClassification ();
	CheckResponseClassification ();
	CheckResponseSupercookieFilter ();
	CheckChunkedTracker ();
	CheckSequentialSession ();
	CheckCoalescedSession ();
	CheckSessionBodiesAndModes ();
	CheckSessionUpgradeAndGzip ();
	CheckSessionTimeoutsAndCaps ();
	const std::string first = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 3\r\n\r\none";
	const std::string expectedFirst = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: keep-alive\r\n\r\none";
	EverySplit (Parser::Mode::SequentialResponse, first, expectedFirst);
	Parser second (Parser::Mode::SequentialResponse);
	assert (second.Feed ("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") == Result::Complete);
	assert (second.ContentLength () == 0);
	for (auto bad : { "HTTP/1.1 200 OK\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\nextra",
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
	assert (clientResponse.Feed ("HTTP/1.1 200 OK\r\nConnection: close\r\nForwarded: for=1.2.3.4\r\nVia: 1.1 proxy\r\n"
								 "Proxy: private\r\nX-Forwarded-For: 10.0.0.1\r\nContent-Length: 0\r\n\r\n")
		== Result::Complete);
	assert (clientResponse.Output () == "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
	return 0;
}
