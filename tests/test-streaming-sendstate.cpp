/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test streaming send state.
 *
 * Checks that no data packet is built once a stream reached CLOSE or
 * RESET and that a write queued in that state fails with
 * operation_aborted instead of being silently accepted. A still-open
 * control stream must keep building packets, so the assertion is not
 * vacuous. It also pins the blocking-read lifetime rule: a read whose
 * deadline expires before the destination service runs must complete
 * into heap-owned state, never into the caller's frame.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <exception>
#include <new>
#include <vector>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>

#include <boost/asio.hpp>

#include "Destination.h"
#include "Streaming.h"
#include "Modern.h"
#include "io-context-drain.h"

namespace i2p::stream
{
struct StreamReceiveTestAccess
{
	struct AllocationFailure final : std::bad_alloc
	{
		std::shared_ptr<const unsigned> token;
		explicit AllocationFailure (std::shared_ptr<const unsigned> value)
			: token (std::move (value))
		{
		}
	};
	using Checkpoint = Stream::PushBackCheckpoint;
	inline static Checkpoint failurePoint = Checkpoint::PacketAcquire;
	inline static unsigned callsBeforeFailure = 0;
	inline static std::shared_ptr<const unsigned> failure;
	static void Restore (Stream & stream, const uint8_t * data, size_t len) { stream.PushBackReceived (data, len); }
	template <typename Handler>
	static void Expire (Stream & stream, boost::asio::mutable_buffer buffer, Handler && handler, int remaining)
	{
		stream.m_SizeToReceive = 1;
		stream.HandleReceiveTimer ({ }, buffer, std::forward<Handler> (handler),
			std::chrono::steady_clock::now () + std::chrono::seconds (remaining));
		assert (!stream.m_SizeToReceive);
	}
	template <typename Handler>
	static void WaitUntil (Stream & stream, boost::asio::mutable_buffer buffer, Handler && handler)
	{
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
		stream.WaitForReceive (buffer, std::forward<Handler> (handler), deadline);
		assert (stream.m_ReceiveTimer.expiry () == deadline);
	}
	static void Queue (Stream & stream, std::shared_ptr<SendBuffer> buffer)
	{
		stream.m_SendBuffer.Add (std::move (buffer));
	}
	static void CheckLateTimers (Stream & stream)
	{
		const auto status = stream.GetStatus ();
		const auto expiry = stream.m_SendTimer.expiry ();
		stream.m_IsSendTime = false;
		stream.m_IsTimeOutResend = false;
		stream.m_LastSendTime = 0;
		stream.m_LastReceivedSequenceNumber = -1;
		stream.m_IsAckSendScheduled = true;
		stream.HandleSendTimer ({ });
		stream.HandleResendTimer ({ }, stream.m_ResendGeneration);
		stream.HandleAckSendTimer ({ }, stream.m_AckGeneration);
		assert (stream.m_SendTimer.expiry () == expiry);
		assert (!stream.m_IsSendTime && !stream.m_IsTimeOutResend);
		assert (stream.GetStatus () == status);
		stream.m_IsAckSendScheduled = false;
	}
	static void CheckReplacedTimers (Stream & stream)
	{
		stream.SetStatusForTesting (eStreamStatusOpen);
		stream.SetStreamIDsForTesting (3, 5);
		stream.m_LastReceivedSequenceNumber = 0;
		stream.m_SequenceNumber = 1;
		stream.m_IsSendTime = false;
		stream.m_NumResendAttempts = 2;
		auto syn = std::make_unique<Packet> ();
		syn->len = 22;
		std::memset (syn->buf, 0, syn->len);
		htobe16buf (syn->buf + 18, PACKET_FLAG_SYNCHRONIZE);
		stream.m_SentPackets.push_back (syn.get ());
		syn.release ();
		assert (stream.IsInitialSynPending ());

		stream.ScheduleResend ();
		const auto oldResend = stream.m_ResendGeneration;
		stream.ScheduleAck (INITIAL_RTO);
		const auto oldAck = stream.m_AckGeneration;
		stream.ApplyDelayRequest (0);
		stream.CancelAck ();
		assert (!stream.m_IsAckSendScheduled && oldAck != stream.m_AckGeneration);
		stream.ScheduleAck (INITIAL_RTO);
		stream.ScheduleResend ();
		assert (oldResend != stream.m_ResendGeneration);
		stream.HandleAckSendTimer ({ }, oldAck);
		stream.HandleResendTimer ({ }, oldResend);
		i2p::test::DrainReadyHandlers (stream.GetService ());
		assert (stream.IsOpen () && stream.m_IsAckSendScheduled && !stream.m_LastACKSendTime);
		assert (!stream.m_IsSendTime && !stream.m_IsTimeOutResend && stream.m_NumResendAttempts == 2);

		const auto current = stream.m_AckGeneration;
		stream.HandleAckSendTimer (boost::asio::error::operation_aborted, current);
		stream.HandleAckSendTimer ({ }, current);
		assert (stream.IsOpen () && !stream.m_IsAckSendScheduled);
		stream.ScheduleAck (INITIAL_RTO);
		stream.ApplyDelayRequest (0);
	}
	static void FailAt (Checkpoint point)
	{
		if (point != failurePoint) return;
		if (!callsBeforeFailure) throw AllocationFailure (failure);
		--callsBeforeFailure;
	}
	template <typename Action>
	static bool FailBefore (Stream & stream, Checkpoint point, unsigned after, Action && action)
	{
		failurePoint = point;
		callsBeforeFailure = after;
		failure = std::make_shared<const unsigned> (0);
		stream.m_PushBackCheckpointForTesting = &FailAt;
		auto clear = i2p::modern::ScopeExit (
			[&stream]
			{
				stream.m_PushBackCheckpointForTesting = nullptr;
				failure = nullptr;
			});
		try
		{
			action ();
		}
		catch (const AllocationFailure & injected)
		{
			// Exception copies retain this payload, including on MSVC.
			return injected.token == failure;
		}
		catch (...)
		{
			return false;
		}
		return false;
	}
};
}

namespace
{
struct Fixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> owner;
	std::shared_ptr<i2p::stream::StreamingDestination> destination;

	Fixture ()
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		destination = std::make_shared<i2p::stream::StreamingDestination> (owner);
	}
};

const uint8_t TEST_PAYLOAD[] = { 1, 2, 3, 4, 5 };

struct SendResult
{
	boost::system::error_code ecode;
	size_t transferred = 0;
	bool called = false;
};

// Queues one write and runs the posted send work. AsyncSend() posts the
// buffer onto the stream's io_context, so the completion is delivered
// from a handler, never from the call itself.
void Write (boost::asio::io_context & service, i2p::stream::Stream & stream, std::shared_ptr<SendResult> result)
{
	stream.AsyncSend (TEST_PAYLOAD, sizeof (TEST_PAYLOAD),
		[result] (const boost::system::error_code & ecode, size_t len)
		{
			result->ecode = ecode;
			result->transferred = len;
			result->called = true;
		});
	i2p::test::DrainReadyHandlers (service);
}

void TestPushBackReceivedAllocationFailures (Fixture & fixture)
{
	using namespace i2p::stream;
	using Access = StreamReceiveTestAccess;
	{
		auto stream = std::make_shared<Stream> (fixture.service, fixture.destination);
		// Neither unrelated failures nor an unarmed path prove injection.
		assert (!Access::FailBefore (*stream, Access::Checkpoint::PacketAcquire, 0, [] { throw std::bad_alloc (); }));
		assert (!Access::FailBefore (*stream, Access::Checkpoint::PacketAcquire, 0, [] { }));
		assert (!Access::FailBefore (*stream, Access::Checkpoint::PacketAcquire, 0,
			[] { throw Access::AllocationFailure (std::make_shared<const unsigned> (0)); }));
	}
	std::vector<uint8_t> restored (MAX_PACKET_SIZE * 2 + 7);
	for (size_t i = 0; i < restored.size (); ++i) restored[i] = static_cast<uint8_t> (i % 251);
	const std::array<uint8_t, 2> tail { 0xD1, 0xD2 };
	for (auto point : { Access::Checkpoint::PacketAcquire, Access::Checkpoint::BatchNode })
		for (unsigned after : { 0u, 1u, 2u })
		{
			auto stream = std::make_shared<Stream> (fixture.service, fixture.destination);
			Access::Restore (*stream, tail.data (), tail.size ());
			assert (stream->GetReceiveQueueSize () == 1);
			assert (Access::FailBefore (
				*stream, point, after, [&] { Access::Restore (*stream, restored.data (), restored.size ()); }));
			// A failed first or later allocation publishes no partial prefix.
			// ASan/LSan must also observe all temporary packet storage retire.
			assert (stream->GetReceiveQueueSize () == 1);
			std::array<uint8_t, 2> received { };
			assert (stream->ReadSome (received.data (), received.size ()) == received.size ());
			assert (received == tail && !stream->GetReceiveQueueSize ());
		}
	{
		auto stream = std::make_shared<Stream> (fixture.service, fixture.destination);
		Access::Restore (*stream, tail.data (), tail.size ());
		Access::Restore (*stream, restored.data (), restored.size ());
		std::vector<uint8_t> received (restored.size () + tail.size ());
		assert (stream->ReadSome (received.data (), received.size ()) == received.size ());
		assert (std::equal (restored.begin (), restored.end (), received.begin ()));
		assert (std::equal (tail.begin (), tail.end (), received.data () + restored.size ()));
		assert (!stream->GetReceiveQueueSize ());
	}
}
void TestTerminalCompletions (Fixture & fixture)
{
	using namespace i2p::stream;
	using Access = StreamReceiveTestAccess;
	for (const auto status : { eStreamStatusClosed, eStreamStatusReset })
		for (const int remaining : { 0, 1 })
		{
			auto stream = std::make_shared<Stream> (fixture.service, fixture.destination);
			Access::Restore (*stream, TEST_PAYLOAD, sizeof (TEST_PAYLOAD));
			stream->SetStatusForTesting (status);
			Access::CheckLateTimers (*stream);
			unsigned canceled = 0;
			Access::Queue (*stream, std::make_shared<SendBuffer> (TEST_PAYLOAD, sizeof (TEST_PAYLOAD),
				[stream, &canceled] (const auto & ec, size_t bytes)
				{
					assert (ec == boost::asio::error::operation_aborted && !bytes);
					assert (!stream->GetSendBufferSize () && stream->GetStatus () == eStreamStatusTerminated);
					++canceled;
				}));
			stream->Terminate (false);
			stream->Terminate (false);
			Access::CheckLateTimers (*stream);
			assert (canceled == 1);

			// A timer completion can be ready before cancellation. Deliver
			// the bytes first even if the remaining wait is nonzero.
			std::array<uint8_t, sizeof (TEST_PAYLOAD)> out { };
			unsigned calls = 0;
			Access::Expire (*stream, boost::asio::buffer (out),
				[&] (const auto & ec, size_t bytes)
				{
					assert (!ec && bytes == out.size () && !std::memcmp (out.data (), TEST_PAYLOAD, bytes));
					++calls;
				}, remaining);
			Access::Expire (*stream, boost::asio::buffer (out),
				[&] (const auto & ec, size_t bytes)
				{
					assert (!bytes);
					if (status == eStreamStatusReset)
						assert (ec == boost::asio::error::connection_reset);
					else
						assert (ec == boost::asio::error::eof);
					++calls;
				}, remaining);
			assert (calls == 2);
			std::weak_ptr<Stream> released = stream;
			stream.reset ();
			assert (released.expired ());
		}
}

void TestReplacedRead (Fixture & fixture)
{
	using namespace i2p::stream;
	auto stream = std::make_shared<Stream> (fixture.service, fixture.destination);
	stream->SetStatusForTesting (eStreamStatusOpen);
	std::array<uint8_t, sizeof (TEST_PAYLOAD)> old { }, next { };
	unsigned canceled = 0, received = 0;
	stream->AsyncReceive (boost::asio::buffer (old),
		[&] (const auto & ec, size_t bytes)
		{
			assert (ec == boost::asio::error::operation_aborted && !bytes);
			++canceled;
		}, MAX_RECEIVE_TIMEOUT + 1);
	boost::asio::post (fixture.service,
		[stream] { StreamReceiveTestAccess::Restore (*stream, TEST_PAYLOAD, sizeof (TEST_PAYLOAD)); });
	stream->AsyncReceive (boost::asio::buffer (next),
		[&, token = std::make_unique<int> (42)] (const auto & ec, size_t bytes)
		{
			assert (*token == 42 && !ec && bytes == next.size ());
			++received;
		}, MAX_RECEIVE_TIMEOUT + 1);
	i2p::test::DrainReadyHandlers (fixture.service);
	assert (received == 1 && canceled == 1 && !std::memcmp (next.data (), TEST_PAYLOAD, next.size ()));
	assert (std::all_of (old.begin (), old.end (), [] (uint8_t value) { return !value; }));

	// Explicit cancellation differs from a data-ready wake. Bytes
	// already queued must stay available for the next operation.
	StreamReceiveTestAccess::WaitUntil (*stream, boost::asio::buffer (old),
		[&] (const auto & ec, size_t bytes)
		{
			assert (ec == boost::asio::error::operation_aborted && !bytes);
			++canceled;
		});
	StreamReceiveTestAccess::Restore (*stream, TEST_PAYLOAD, sizeof (TEST_PAYLOAD));
	stream->Cancel ();
	i2p::test::DrainReadyHandlers (fixture.service);
	assert (canceled == 2 && stream->GetReceiveQueueSize () == 1);
	assert (std::all_of (old.begin (), old.end (), [] (uint8_t value) { return !value; }));
	StreamReceiveTestAccess::Expire (*stream, boost::asio::buffer (old),
		[&] (const auto & ec, size_t bytes)
		{
			assert (!ec && bytes == old.size ());
			++received;
		}, 0);
	assert (received == 2 && old == next);
	unsigned expired = 0;
	StreamReceiveTestAccess::Expire (*stream, boost::asio::buffer (old),
		[&] (const auto & ec, size_t bytes)
		{
			assert (ec == boost::asio::error::timed_out && !bytes);
			++expired;
		}, 0);
	assert (expired == 1);
}
} // namespace

int main ()
{
	using i2p::stream::eStreamStatusClosed;
	using i2p::stream::eStreamStatusClosing;
	using i2p::stream::eStreamStatusReset;
	using i2p::stream::Stream;

	Fixture f;
	TestPushBackReceivedAllocationFailures (f);
	TestTerminalCompletions (f);
	TestReplacedRead (f);
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		i2p::stream::StreamReceiveTestAccess::CheckReplacedTimers (*stream);
		// Queued immediate, ACK and retransmit work must release
		// the owner even when the executor has stopped draining.
		std::weak_ptr<Stream> retired = stream;
		stream.reset ();
		assert (retired.expired ());
		i2p::test::DrainReadyHandlers (f.service);
	}
	// A nonempty null buffer cannot start a SYN or consume queued data.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		i2p::stream::StreamReceiveTestAccess::Restore (*stream, TEST_PAYLOAD, sizeof (TEST_PAYLOAD));
		unsigned invalid = 0;
		auto failed = [&] (const boost::system::error_code & ec, size_t count)
		{
			assert (ec == boost::asio::error::invalid_argument && !count);
			++invalid;
		};
		assert (!stream->Send (nullptr, 1));
		stream->AsyncSend (nullptr, 1, failed);
		assert (!stream->ReadSome (nullptr, 1));
		stream->AsyncReadSome (nullptr, 1, failed);
		stream->AsyncReceive (boost::asio::mutable_buffer (nullptr, 1), failed, 1);
		assert (!invalid);
		i2p::test::DrainReadyHandlers (f.service);
		assert (invalid == 3 && !stream->GetSendQueueSize () && stream->GetReceiveQueueSize () == 1);
	}
	// Tunnel setup may initiate the handshake before any local payload
	// arrives. An empty send must still build the SYN asynchronously.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		stream->Send (nullptr, 0);
		i2p::test::DrainReadyHandlers (f.service);
		assert (stream->GetSendQueueSize () == 1);
	}

	// Control: a stream that is still open keeps building packets, so the
	// assertions below are not vacuous.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		auto result = std::make_shared<SendResult> ();
		Write (f.service, *stream, result);
		assert (result->called);
		assert (!result->ecode);
		assert (stream->GetSendQueueSize () == 1);
	}

	// After CLOSE the queued write fails with operation_aborted and no
	// packet
	// is queued.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		stream->SetStreamIDsForTesting (3, 4);
		stream->SetStatusForTesting (eStreamStatusClosed);
		auto result = std::make_shared<SendResult> ();
		Write (f.service, *stream, result);
		assert (result->called);
		assert (result->ecode == boost::asio::error::operation_aborted);
		assert (result->transferred == 0);
		assert (stream->GetSendQueueSize () == 0);
		assert (stream->GetSendBufferSize () == 0);
	}

	// After RESET the same rule applies.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		stream->SetStreamIDsForTesting (5, 6);
		stream->SetStatusForTesting (eStreamStatusReset);
		auto result = std::make_shared<SendResult> ();
		Write (f.service, *stream, result);
		assert (result->called);
		assert (result->ecode == boost::asio::error::operation_aborted);
		assert (result->transferred == 0);
		assert (stream->GetSendQueueSize () == 0);
		assert (stream->GetSendBufferSize () == 0);
	}

	// Half-close must keep working: a Closing stream keeps the bytes
	// queued for the FIN flush (or has already sent them); it never aborts
	// them.
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		stream->SetStreamIDsForTesting (7, 8);
		stream->SetStatusForTesting (eStreamStatusClosing);
		auto result = std::make_shared<SendResult> ();
		Write (f.service, *stream, result);
		assert (result->ecode != boost::asio::error::operation_aborted);
		assert (!result->called || !result->ecode);
		assert (stream->GetSendBufferSize () == 0 || stream->GetSendBufferSize () == sizeof (TEST_PAYLOAD));
		// A FIN-pending write can complete only when destruction cancels
		// it. The callback owns its state past this lexical scope.
		std::weak_ptr<SendResult> pending = result;
		result.reset ();
		stream.reset ();
		assert (pending.expired ());
	}

	// A blocking read whose deadline expires while the destination service
	// is not running must not leave a handler pointing at the caller's
	// stack. The posted read owns its buffer and completion state on the
	// heap, so the later invocation is harmless; before that it wrote
	// through a dead frame (condition variable, flags and buffer).
	{
		auto stream = std::make_shared<Stream> (f.service, f.destination);
		struct Probe
		{
			uint8_t guard[64];
			uint8_t buffer[8];
		} probe;
		std::memset (probe.guard, 0xAA, sizeof (probe.guard));
		std::memset (probe.buffer, 0xBB, sizeof (probe.buffer));

		// The service is intentionally idle: the read cannot complete and
		// the caller's deadline is the only way out.
		assert (stream->Receive (probe.buffer, sizeof (probe.buffer), 1) == 0);

		// Run the abandoned read, then drop its timer so the stream does not
		// outlive this block through a pending handler.
		i2p::test::DrainReadyHandlers (f.service);
		stream->Cancel ();
		i2p::test::DrainReadyHandlers (f.service);

		for (auto value : probe.guard) assert (value == 0xAA);
		for (auto value : probe.buffer) assert (value == 0xBB);

		// The stream still accepts a new blocking read after an abandoned
		// one; a repeated call is not a permanently armed read.
		assert (stream->Receive (probe.buffer, sizeof (probe.buffer), 1) == 0);
		i2p::test::DrainReadyHandlers (f.service);
		stream->Cancel ();
		i2p::test::DrainReadyHandlers (f.service);
	}

	return 0;
}
