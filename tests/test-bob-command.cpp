/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test bob command.
 *
 * Compile-free regression for the BOB command channel policy: the
 * bounded line reader rejects a newline-free flood without unbounded
 * growth and keeps a pipelined line queued, an invalid port operand
 * becomes a protocol error instead of a throwing conversion, the
 * concurrent-session cap is enforced, the private-key reply stays
 * disabled unless the option is explicit, and local host classification
 * plus asynchronous resolution/timeout/cancellation paths stay bounded
 * using loopback sockets and localhost resolver arming without creating a
 * destination, tunnel or proxy.
 *
 */

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

#include "BOB.h"
#include "Config.h"

namespace i2p::client
{
struct BOBCommandTestAccess
{
	static void Begin (BOBCommandSession & session, const std::string & inhost, const std::string & outhost)
	{
		session.m_InHost = inhost;
		session.m_OutHost = outhost;
		BOBCommandSession::HostResolution resolution;
		assert (session.PrepareStartHosts (resolution));
		assert (resolution.needIn || resolution.needOut);
		// Keep resolver ownership/cancellation behavior while avoiding a
		// system lookup whose completion can race the injected fixtures.
		session.m_DisableResolverLookupForTest = true;
		session.StartHostResolution (std::move (resolution));
		assert (session.m_ResolveResolver);
	}

	static uint64_t Generation (const BOBCommandSession & session) { return session.m_ResolveGeneration; }
	static bool HasPending (const BOBCommandSession & session) { return session.m_PendingStart.has_value (); }
	static bool HasResolver (const BOBCommandSession & session)
	{
		return static_cast<bool> (session.m_ResolveResolver);
	}
	static bool InResolved (const BOBCommandSession & session)
	{
		return session.m_PendingStart && session.m_PendingStart->doneIn;
	}
	static bool OutResolved (const BOBCommandSession & session)
	{
		return session.m_PendingStart && session.m_PendingStart->doneOut;
	}
	static std::chrono::steady_clock::time_point Expiry (const BOBCommandSession & session)
	{
		return session.m_ResolveTimer.expiry ();
	}
	static size_t SendBufferSize (const BOBCommandSession & session)
	{
		return session.m_ReplyDraft.size () + session.m_PendingReplyBytes;
	}
	static void QueueReplies (BOBCommandSession & session)
	{
		session.SendReplyOK ("first");
		session.SendReplyOK ("second");
	}
	static void Resolve (BOBCommandSession & session, uint64_t generation, bool inbound,
		std::optional<boost::asio::ip::address> address)
	{
		session.HandleStartHostResult (generation, inbound, address);
	}
	static void Timeout (BOBCommandSession & session, uint64_t generation)
	{
		session.HandleStartHostResolutionTimeout ({ }, generation);
	}
	static size_t PendingSessions (const BOBCommandChannel & channel)
	{
		std::lock_guard lock (channel.m_PendingSessionsMutex);
		return channel.m_PendingSessions.size ();
	}
	static bool IsOpen (const BOBCommandSession & session) { return session.m_IsOpen; }
};
}

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}
}

int main ()
{
	using namespace i2p::client;
	i2p::config::Init ();

	std::cerr << "bob-checkpoint line-reader" << std::endl;
	// --- bounded line reader
	// ----------------------------------------------
	{
		Check (BOB_MAX_COMMAND_LINE == 4096, "command line bound is 4 KiB");

		BOBCommandLineReader reader;
		Check (reader.Feed ("hel") == BOBCommandLineReader::Result::Incomplete, "partial line is incomplete");
		Check (!reader.HasCompleteLine (), "partial line is not complete");
		Check (reader.Feed ("lo\n") == BOBCommandLineReader::Result::Complete, "newline completes the line");
		Check (reader.HasCompleteLine (), "line is complete");
		Check (reader.TakeLine () == "hello", "line is returned without the newline");
		Check (!reader.HasCompleteLine (), "line is consumed");
		Check (reader.GetPendingSize () == 0, "nothing is left after the line");

		// A CRLF peer loses only the CR.
		Check (reader.Feed ("quit\r\n") == BOBCommandLineReader::Result::Complete, "CRLF line completes");
		Check (reader.TakeLine () == "quit", "CR is stripped");

		// A pipelined line stays queued for the next command.
		Check (reader.Feed ("one\ntwo\n") == BOBCommandLineReader::Result::Complete, "pipelined batch completes");
		Check (reader.TakeLine () == "one", "first pipelined line");
		Check (reader.HasCompleteLine (), "second pipelined line is queued");
		Check (reader.TakeLine () == "two", "second pipelined line");
		Check (!reader.HasCompleteLine (), "pipelined batch drained");

		// A line at the exact limit is accepted; one byte more is not.
		{
			BOBCommandLineReader exact;
			std::string line (BOB_MAX_COMMAND_LINE, 'a');
			Check (exact.Feed (line) == BOBCommandLineReader::Result::Incomplete, "limit-sized line is incomplete");
			Check (exact.GetPendingSize () <= BOB_MAX_COMMAND_LINE + 1, "pending size stays bounded");
			Check (exact.Feed ("\n") == BOBCommandLineReader::Result::Complete, "limit-sized line completes");
			Check (exact.TakeLine ().size () == BOB_MAX_COMMAND_LINE, "limit-sized line is intact");
		}
		{
			BOBCommandLineReader overflow;
			std::string line (BOB_MAX_COMMAND_LINE + 1, 'a');
			const auto result = overflow.Feed (line);
			Check (result == BOBCommandLineReader::Result::Overflow, "over-long line overflows");
			Check (overflow.GetPendingSize () <= BOB_MAX_COMMAND_LINE + 1, "overflow stores no excess");
		}

		// A newline-free flood must be rejected without growth.
		{
			BOBCommandLineReader flood;
			std::string chunk (256, 'x');
			bool overflowed = false;
			for (int i = 0; i < 64 && !overflowed; ++i)
				overflowed = flood.Feed (chunk) == BOBCommandLineReader::Result::Overflow;
			Check (overflowed, "newline-free flood overflows");
			Check (flood.GetPendingSize () <= BOB_MAX_COMMAND_LINE + 1, "flood buffer is bounded");
		}

		// A read that completes a near-limit line and carries the next
		// line past the old storage capacity must not discard the tail.
		{
			BOBCommandLineReader nearLimit;
			const std::string prefix (3500, 'p');
			Check (
				nearLimit.Feed (prefix) == BOBCommandLineReader::Result::Incomplete, "near-limit prefix is incomplete");
			const std::string nextLine = "next:" + std::string (1000, 'n');
			const std::string read = "end\n" + nextLine + "\n";
			Check (read.size () <= BOB_COMMAND_BUFFER_SIZE, "boundary fixture fits one read");
			Check (nearLimit.Feed (read) == BOBCommandLineReader::Result::Complete, "near-limit line completes");
			Check (nearLimit.TakeLine () == prefix + "end", "near-limit line content is intact");
			Check (nearLimit.HasCompleteLine (), "trailing next line is preserved");
			Check (nearLimit.TakeLine () == nextLine, "trailing next line content is intact");
			Check (
				!nearLimit.HasCompleteLine () && nearLimit.GetPendingSize () == 0, "boundary fixture drains cleanly");
		}
		{
			BOBCommandLineReader splitTail;
			const std::string prefix (3500, 's');
			Check (splitTail.Feed (prefix) == BOBCommandLineReader::Result::Incomplete, "split prefix is incomplete");
			const std::string tail = std::string (1000, 't');
			Check (splitTail.Feed ("end\n" + tail) == BOBCommandLineReader::Result::Complete,
				"split line completes with partial tail");
			Check (splitTail.TakeLine () == prefix + "end", "split line content is intact");
			Check (splitTail.HasCompleteLine () == false, "partial tail is not complete yet");
			Check (splitTail.Feed ("finish\n") == BOBCommandLineReader::Result::Complete, "split tail completes");
			Check (splitTail.TakeLine () == tail + "finish", "partial tail bytes survive the next read");
			Check (!splitTail.HasCompleteLine () && splitTail.GetPendingSize () == 0, "split fixture drains cleanly");
		}
		{
			// Two maximum-size lines are bounded and both survive one batch.
			BOBCommandLineReader doubled;
			const std::string first (BOB_MAX_COMMAND_LINE, 'a');
			const std::string second (BOB_MAX_COMMAND_LINE, 'b');
			const std::string both = first + "\n" + second + "\n";
			Check (doubled.Feed (both) == BOBCommandLineReader::Result::Complete, "double maximum batch completes");
			Check (doubled.GetPendingSize () <= 2 * (BOB_MAX_COMMAND_LINE + 1), "double batch storage is bounded");
			Check (doubled.TakeLine () == first, "first maximum line survives");
			Check (doubled.HasCompleteLine (), "second maximum line is queued");
			Check (doubled.TakeLine () == second, "second maximum line survives");
			Check (!doubled.HasCompleteLine () && doubled.GetPendingSize () == 0, "double maximum batch drains");
		}
		{
			BOBCommandLineReader emptyLine;
			Check (emptyLine.Feed ("\n") == BOBCommandLineReader::Result::Complete, "empty line completes");
			Check (emptyLine.HasCompleteLine (), "empty line is queued");
			Check (emptyLine.TakeLine ().empty (), "empty line returns empty text");
			Check (!emptyLine.HasCompleteLine () && emptyLine.GetPendingSize () == 0, "empty line is consumed");
		}
		{
			BOBCommandLineReader oversizedTail;
			const std::string huge = "ok\n" + std::string (BOB_MAX_COMMAND_LINE + 2, 'x');
			Check (oversizedTail.Feed (huge) == BOBCommandLineReader::Result::Overflow,
				"unbounded trailing data overflows instead of truncating silently");
			Check (oversizedTail.GetPendingSize () <= 2 * (BOB_MAX_COMMAND_LINE + 1),
				"overflowing tail retains bounded storage");
		}
	}

	std::cerr << "bob-checkpoint port" << std::endl;
	// --- port operand
	// ------------------------------------------------------
	{
		uint16_t port = 0;
		Check (ParseBOBPort ("", port) == BOBPortResult::Empty, "empty port is rejected");
		Check (ParseBOBPort ("abc", port) == BOBPortResult::Invalid, "non-numeric port is rejected");
		Check (ParseBOBPort ("-1", port) == BOBPortResult::Invalid, "negative port is rejected");
		Check (ParseBOBPort ("12x", port) == BOBPortResult::Invalid, "trailing bytes are rejected");
		Check (ParseBOBPort ("65536", port) == BOBPortResult::OutOfRange, "port above 65535 is rejected");
		Check (ParseBOBPort ("999999", port) == BOBPortResult::OutOfRange, "long port is rejected");
		Check (ParseBOBPort ("0", port) == BOBPortResult::Ok && port == 0, "port zero is accepted");
		Check (ParseBOBPort ("65535", port) == BOBPortResult::Ok && port == 65535, "maximum port is accepted");
		Check (ParseBOBPort ("8080", port) == BOBPortResult::Ok && port == 8080, "ordinary port is accepted");
	}

	std::cerr << "bob-checkpoint admission" << std::endl;
	// --- session admission
	// -------------------------------------------------
	{
		Check (BOB_MAX_CONCURRENT_SESSIONS >= 1, "session cap is positive");
		BOBAdmissionState state;
		size_t admitted = 0;
		while (TryAcquireBOBSession (state))
		{
			++admitted;
			if (admitted > BOB_MAX_CONCURRENT_SESSIONS + 2) break; // never spin forever
		}
		Check (admitted == BOB_MAX_CONCURRENT_SESSIONS, "session cap is enforced");
		Check (!TryAcquireBOBSession (state), "no slot beyond the cap");
		ReleaseBOBSession (state);
		Check (TryAcquireBOBSession (state), "released slot is reusable");
		ReleaseBOBSession (state);
		// Releasing more than acquired must not underflow.
		for (size_t i = 0; i < admitted + 4; ++i) ReleaseBOBSession (state);
		Check (state.active.load () == 0, "release never underflows");
		Check (TryAcquireBOBSession (state), "state is reusable after over-release");
		ReleaseBOBSession (state);

		// A concurrent acquire/release cycle stays consistent.
		BOBAdmissionState shared;
		std::vector<std::thread> workers;
		std::atomic<size_t> succeeded { 0 };
		for (int i = 0; i < 4; ++i)
			workers.emplace_back (
				[&shared, &succeeded]
				{
					for (int round = 0; round < 1000; ++round)
					{
						if (!TryAcquireBOBSession (shared)) continue;
						succeeded.fetch_add (1, std::memory_order_relaxed);
						ReleaseBOBSession (shared);
					}
				});
		for (auto & worker : workers) worker.join ();
		Check (succeeded.load () > 0, "contended admission still succeeds");
		Check (shared.active.load () == 0, "contended admission returns to zero");
	}

	std::cerr << "bob-checkpoint classify" << std::endl;
	// --- local host classification
	// -----------------------------------------------
	{
		boost::asio::ip::address address;
		Check (ClassifyBOBHost ("", address) == BOBHostKind::Empty, "empty host is unset");
		Check (ClassifyBOBHost ("127.0.0.1", address) == BOBHostKind::Literal, "IPv4 literal");
		Check (address == boost::asio::ip::address_v4::loopback (), "IPv4 literal address is preserved");
		Check (ClassifyBOBHost ("::1", address) == BOBHostKind::Literal, "IPv6 literal");
		Check (address == boost::asio::ip::address_v6::loopback (), "IPv6 literal address is preserved");
		Check (ClassifyBOBHost ("localhost", address) == BOBHostKind::Hostname, "localhost is a hostname");
		Check (ClassifyBOBHost ("target.example", address) == BOBHostKind::Hostname, "ordinary hostname");
		Check (ClassifyBOBHost ("a-b.c1", address) == BOBHostKind::Hostname, "hyphenated hostname");
		Check (IsValidBOBHostname ("localhost"), "valid hostname grammar");
		Check (!IsValidBOBHostname (""), "empty hostname rejected");
		Check (!IsValidBOBHostname ("-bad"), "leading hyphen rejected");
		Check (!IsValidBOBHostname ("bad-"), "trailing hyphen rejected");
		Check (!IsValidBOBHostname ("a..b"), "empty label rejected");
		Check (!IsValidBOBHostname ("a."), "trailing dot rejected");
		Check (!IsValidBOBHostname ("bad host"), "space rejected");
		Check (!IsValidBOBHostname ("bad_host"), "underscore rejected");
		Check (!IsValidBOBHostname ("node.i2p"), "I2P name rejected before DNS");
		Check (!IsValidBOBHostname ("NODE.I2P.ALT"), "I2P alt name rejected before DNS");
		Check (!IsValidBOBHostname ("127.1"), "numeric shorthand rejected as hostname");
		Check (!IsValidBOBHostname ("0x7f.0.0.1"), "hex numeric shorthand rejected as hostname");
		Check (!IsValidBOBHostname (std::string (64, 'a')), "overlong label rejected");
		Check (!IsValidBOBHostname (std::string (254, 'a')), "overlong name rejected");
		Check (ClassifyBOBHost ("node.i2p", address) == BOBHostKind::Invalid, "I2P target is invalid");
		Check (ClassifyBOBHost ("127.1", address) == BOBHostKind::Invalid, "numeric shorthand is rejected");
		Check (ClassifyBOBHost ("0x7f.0.0.1", address) == BOBHostKind::Invalid, "hex numeric shorthand is rejected");
		Check (ClassifyBOBHost ("999.999.999.999", address) == BOBHostKind::Invalid, "invalid IPv4 is rejected");
	}

	std::cerr << "bob-checkpoint resolution" << std::endl;
	// --- synthetic asynchronous host resolution
	// ------------------------------------------
	{
		BOBCommandChannel channel ("127.0.0.1", 0);
		auto & service = channel.GetService ();
		boost::asio::ip::tcp::acceptor listener (
			service, boost::asio::ip::tcp::endpoint (boost::asio::ip::address_v4::loopback (), 0));
		auto makeSession = [&] (boost::asio::ip::tcp::socket & client)
		{
			auto session = std::make_shared<BOBCommandSession> (channel);
			client.connect (listener.local_endpoint ());
			listener.accept (session->GetSocket ());
			return session;
		};
		auto drain = [&] ()
		{
			service.restart ();
			while (service.poll_one () != 0)
			{
			}
		};

		// Replies arriving while a write is in flight are queued instead of
		// overlapping the active buffer or closing the session.
		std::cerr << "bob-checkpoint queued-replies" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			BOBCommandTestAccess::QueueReplies (*session);
			drain ();
			Check (BOBCommandTestAccess::IsOpen (*session), "queued replies keep the session open");
			std::array<char, 64> buffer { };
			boost::system::error_code ec;
			const auto count = client.read_some (boost::asio::buffer (buffer), ec);
			const std::string replies (buffer.data (), ec ? size_t { 0 } : count);
			Check (replies == "OK first\nOK second\n", "asynchronous replies are serialized without overlap");
			session->Terminate ();
			drain ();
		}

		// Timeout retires the generation, clears resolver/pending state and
		// ignores a stale resolver completion without a second reply.
		std::cerr << "bob-checkpoint timeout" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			const auto before = std::chrono::steady_clock::now ();
			BOBCommandTestAccess::Begin (*session, "localhost", "127.0.0.1");
			const auto generation = BOBCommandTestAccess::Generation (*session);
			Check (generation != 0, "resolution generation armed");
			Check (BOBCommandTestAccess::HasPending (*session), "resolution is pending");
			Check (BOBCommandTestAccess::HasResolver (*session), "resolver is owned while pending");
			const auto expiry = BOBCommandTestAccess::Expiry (*session);
			Check (expiry > before, "resolution deadline is in the future");
			Check (expiry <= before + std::chrono::milliseconds (BOB_HOST_RESOLUTION_TIMEOUT + 1000),
				"resolution deadline is bounded");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 1, "pending session is tracked");
			BOBCommandTestAccess::Timeout (*session, generation);
			Check (!BOBCommandTestAccess::HasPending (*session), "timeout clears pending resolution");
			Check (!BOBCommandTestAccess::HasResolver (*session), "timeout releases resolver");
			Check (BOBCommandTestAccess::Generation (*session) != generation, "timeout retires generation");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 0, "timeout untracks session");
			const auto replySize = BOBCommandTestAccess::SendBufferSize (*session);
			Check (replySize > 0, "timeout queues an error reply");
			BOBCommandTestAccess::Resolve (*session, generation, true, boost::asio::ip::address_v4::loopback ());
			Check (BOBCommandTestAccess::SendBufferSize (*session) == replySize, "stale completion is ignored");
			session->Terminate ();
			drain ();
		}

		// Two hostnames resolve sequentially; a failure on the second host
		// clears the whole operation and rejects later completions.
		std::cerr << "bob-checkpoint two-hosts" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			BOBCommandTestAccess::Begin (*session, "localhost", "localhost");
			const auto generation = BOBCommandTestAccess::Generation (*session);
			Check (generation != 0, "two-host resolution armed");
			BOBCommandTestAccess::Resolve (*session, generation, true, boost::asio::ip::address_v4::loopback ());
			Check (BOBCommandTestAccess::HasPending (*session), "second host keeps operation pending");
			Check (BOBCommandTestAccess::HasResolver (*session), "second host arms resolver");
			Check (BOBCommandTestAccess::InResolved (*session), "first host recorded");
			Check (!BOBCommandTestAccess::OutResolved (*session), "second host not resolved yet");
			Check (BOBCommandTestAccess::Generation (*session) == generation, "same operation generation");
			BOBCommandTestAccess::Resolve (*session, generation, false, std::nullopt);
			Check (!BOBCommandTestAccess::HasPending (*session), "resolution failure clears pending");
			Check (!BOBCommandTestAccess::HasResolver (*session), "resolution failure releases resolver");
			Check (BOBCommandTestAccess::Generation (*session) != generation, "failure retires generation");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 0, "failure untracks session");
			const auto replySize = BOBCommandTestAccess::SendBufferSize (*session);
			Check (replySize > 0, "resolution failure queues an error reply");
			BOBCommandTestAccess::Resolve (*session, generation, false, boost::asio::ip::address_v6::loopback ());
			Check (BOBCommandTestAccess::SendBufferSize (*session) == replySize, "stale failure completion ignored");
			session->Terminate ();
			drain ();
		}

		// Terminate and channel Stop cancel a pending resolver immediately.
		std::cerr << "bob-checkpoint terminate" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			BOBCommandTestAccess::Begin (*session, "localhost", "127.0.0.1");
			const auto generation = BOBCommandTestAccess::Generation (*session);
			Check (BOBCommandTestAccess::PendingSessions (channel) == 1, "terminate fixture tracked");
			session->Terminate ();
			Check (!BOBCommandTestAccess::HasPending (*session), "terminate clears pending resolution");
			Check (!BOBCommandTestAccess::HasResolver (*session), "terminate releases resolver");
			Check (BOBCommandTestAccess::Generation (*session) != generation, "terminate retires generation");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 0, "terminate untracks session");
			BOBCommandTestAccess::Resolve (*session, generation, true, boost::asio::ip::address_v4::loopback ());
			Check (!BOBCommandTestAccess::HasPending (*session), "terminated completion ignored");
			drain ();
		}
		std::cerr << "bob-checkpoint client-close" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			BOBCommandTestAccess::Begin (*session, "localhost", "127.0.0.1");
			Check (BOBCommandTestAccess::HasPending (*session), "client-close fixture pending");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 1, "client-close fixture tracked");
			boost::system::error_code ignored;
			client.close (ignored);
			// The peer FIN may arrive asynchronously on BSD sockets; pump
			// the service until the read handler observes close or a bound.
			const auto closeDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
			while (BOBCommandTestAccess::HasPending (*session)
				&& std::chrono::steady_clock::now () < closeDeadline)
			{
				service.restart ();
				service.poll_one ();
				if (BOBCommandTestAccess::HasPending (*session))
					std::this_thread::sleep_for (std::chrono::milliseconds (10));
			}
			drain ();
			Check (!BOBCommandTestAccess::HasPending (*session), "client close clears pending resolution");
			Check (!BOBCommandTestAccess::HasResolver (*session), "client close releases resolver");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 0, "client close untracks session");
			session->Terminate ();
			drain ();
		}
		std::cerr << "bob-checkpoint stop" << std::endl;
		{
			boost::asio::ip::tcp::socket client (service);
			auto session = makeSession (client);
			BOBCommandTestAccess::Begin (*session, "localhost", "127.0.0.1");
			const auto generation = BOBCommandTestAccess::Generation (*session);
			Check (BOBCommandTestAccess::PendingSessions (channel) == 1, "stop fixture tracked");
			channel.Stop ();
			Check (!BOBCommandTestAccess::HasPending (*session), "channel stop clears pending resolution");
			Check (!BOBCommandTestAccess::HasResolver (*session), "channel stop releases resolver");
			Check (BOBCommandTestAccess::Generation (*session) != generation, "channel stop retires generation");
			Check (BOBCommandTestAccess::PendingSessions (channel) == 0, "channel stop clears registry");
			BOBCommandTestAccess::Resolve (*session, generation, true, boost::asio::ip::address_v4::loopback ());
			Check (!BOBCommandTestAccess::HasPending (*session), "stopped completion ignored");
			drain ();
		}
	}

	std::cerr << "bob-checkpoint getkeys" << std::endl;
	// --- getkeys opt-in
	// ----------------------------------------------------
	{
		Check (!BOB_DEFAULT_ALLOW_GETKEYS, "getkeys is denied by default");
		Check (!ResolveBOBAllowGetKeys (false, false), "absent option denies getkeys");
		Check (!ResolveBOBAllowGetKeys (false, true), "absent option denies even a true value");
		Check (!ResolveBOBAllowGetKeys (true, false), "false option denies getkeys");
		Check (ResolveBOBAllowGetKeys (true, true), "explicit true allows getkeys");
		Check (BOB_OPTION_ALLOW_GETKEYS == "bob.allowgetkeys", "option name is stable");
	}

	if (failures)
	{
		std::cerr << failures << " BOB command checks failed" << std::endl;
		return 1;
	}
	std::cout << "BOB command checks passed" << std::endl;
	return 0;
}
