/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Atomic stream registry admission and identity-bound retirement.
 */
#include <cassert>
#include <chrono>
#include <cstring>
#include <memory>
#include <new>
#include "Destination.h"
#include "Streaming.h"
#include "io-context-drain.h"

namespace i2p::stream
{
struct StreamingRegistrationTestAccess
{
	struct InjectedFailure final : std::bad_alloc
	{
	};
	inline static unsigned observed = 0;
	static void FailSecondIndex ()
	{
		++observed;
		throw InjectedFailure { };
	}
	static std::shared_ptr<Stream> Make (
		const std::shared_ptr<StreamingDestination> & destination, uint32_t local, uint32_t peer)
	{
		auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
		stream->SetStreamIDsForTesting (peer, local);
		return stream;
	}
	static void CheckPreRegisteredStart ()
	{
		boost::asio::io_context service;
		service.stop ();
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto defaultDestination = owner->CreateStreamingDestination (0);
		auto portDestination = owner->CreateStreamingDestination (4545);
		assert (defaultDestination && portDestination);
		assert (!defaultDestination->IsStarted () && !portDestination->IsStarted ());
		// Listeners installed before Start must still start with the
		// LeaseSet service and receive only one lifecycle transition.
		owner->Start ();
		assert (defaultDestination->IsStarted () && portDestination->IsStarted ());
		owner->Start ();
		assert (owner->GetDefaultStreamingDestination () == defaultDestination);
		assert (owner->GetStreamingDestination (4545) == portDestination);
		assert (defaultDestination->IsStarted () && portDestination->IsStarted ());
		owner->Stop ();
		assert (!defaultDestination->IsStarted () && !portDestination->IsStarted ());
	}

	static void Run (const std::shared_ptr<StreamingDestination> & destination)
	{
		// Refuse a missing callback or a failed wake without retaining a
		// one-shot registration, even for an unbounded synchronous wait.
		assert (!destination->AcceptOnce ({ }));
		destination->m_AcceptorPostCheckpointForTesting = &FailSecondIndex;
		auto owner = std::make_shared<int> (1);
		std::weak_ptr<int> borrowed = owner;
		assert (!destination->AcceptOnce ([owner] (std::shared_ptr<Stream>) { assert (!*owner); }));
		owner.reset ();
		assert (borrowed.expired () && observed == 1 && !destination->GetNumArmedAcceptorsForTesting ());
		assert (!destination->AcceptStream (0));
		assert (observed == 2 && !destination->GetNumArmedAcceptorsForTesting ());
		destination->m_AcceptorPostCheckpointForTesting = nullptr;
		PathEstimate hint;
		const PathEstimate::Clock::time_point epoch { };
		assert (!hint.Fresh (epoch));
		hint.Observe (9000, 9000, 500, epoch);
		assert (hint.rtt == 3000 && hint.deviation == 1500 && hint.window == 20);
		hint.Observe (1000, 100, 4, epoch);
		assert (hint.rtt == 2500 && hint.deviation == 1150 && hint.window == 16);
		assert (!hint.Fresh (epoch + std::chrono::seconds (30)));
		hint.Observe (100, 0, 1, epoch + std::chrono::seconds (31));
		assert (hint.rtt == 100 && hint.deviation == 5 && hint.window == MIN_WINDOW_SIZE);
		auto incumbent = Make (destination, 11, 17);
		destination->RegisterStream (incumbent, 17);
		assert (destination->m_Streams.at (11) == incumbent);
		assert (destination->m_IncomingStreams.at (17) == incumbent);

		// Failure is witnessed at the second insertion boundary, after the
		// first map has acquired ownership, and propagates unchanged.
		auto candidate = Make (destination, 12, 18);
		observed = 0;
		destination->m_RegistrationCheckpointForTesting = &FailSecondIndex;
		bool failed = false;
		try
		{
			destination->RegisterStream (candidate, 18);
		}
		catch (const InjectedFailure &)
		{
			failed = true;
		}
		destination->m_RegistrationCheckpointForTesting = nullptr;
		assert (failed && observed == 1);
		assert (destination->m_Streams.size () == 1);
		assert (destination->m_IncomingStreams.size () == 1);
		std::weak_ptr<Stream> abandoned = candidate;
		candidate.reset ();
		assert (abandoned.expired ());

		// Either occupied index refuses the complete transaction. Deleting
		// its rejected candidate cannot retire the incumbent's authority.
		for (bool localCollision : { false, true })
		{
			candidate = Make (destination, localCollision ? 11 : 12, 17);
			failed = false;
			try
			{
				destination->RegisterStream (candidate, 17);
			}
			catch (const StreamingDestination::RegistrationError &)
			{
				failed = true;
			}
			assert (failed);
			destination->DeleteStream (candidate);
			assert (destination->m_Streams.size () == 1);
			assert (destination->m_IncomingStreams.size () == 1);
			assert (destination->m_Streams.at (11) == incumbent);
			assert (destination->m_IncomingStreams.at (17) == incumbent);
		}
		candidate.reset ();
		// A pre-SYN stream has not acquired its peer ID yet. Rollback must
		// still retire the exact secondary entry, not erase key zero.
		auto preSyn = Make (destination, 13, 0);
		destination->RegisterStream (preSyn, 19);
		assert (destination->UnregisterStream (preSyn));
		assert (!destination->m_IncomingStreams.contains (19));
		preSyn.reset ();

		candidate = Make (destination, 0, 20);
		failed = false;
		try
		{
			destination->RegisterStream (candidate, 20);
		}
		catch (const StreamingDestination::RegistrationError &)
		{
			failed = true;
		}
		assert (failed && destination->m_Streams.size () == 1);
		candidate.reset ();

		// Successful retirement and key reuse preserve the replacement when
		// a stale strong reference requests deletion again.
		destination->DeleteStream (incumbent);
		auto replacement = Make (destination, 11, 17);
		destination->RegisterStream (replacement, 17);
		destination->DeleteStream (incumbent);
		assert (destination->m_Streams.at (11) == replacement);
		assert (destination->m_IncomingStreams.at (17) == replacement);
		destination->DeleteStream (replacement);
		assert (destination->m_Streams.empty ());
		assert (destination->m_IncomingStreams.empty ());

		// Outgoing admission touches only the primary index.
		auto outgoing = Make (destination, 21, 0);
		destination->RegisterStream (outgoing, std::nullopt);
		assert (destination->m_Streams.at (21) == outgoing);
		assert (destination->m_IncomingStreams.empty ());
		destination->DeleteStream (outgoing);

		// An external acceptor may publish effects before it throws. The
		// admission marker must already be set; rollback cannot undeliver.
		auto delivered = Make (destination, 22, 23);
		destination->RegisterStream (delivered, 23);
		unsigned callbacks = 0;
		destination->m_Acceptor = [&] (std::shared_ptr<Stream> stream)
		{
			assert (stream == delivered);
			++callbacks;
			throw InjectedFailure { };
		};
		bool admitted = false;
		failed = false;
		try
		{
			destination->AddPendingIncomingStream (delivered, &admitted);
		}
		catch (const InjectedFailure &)
		{
			failed = true;
		}
		destination->m_Acceptor = nullptr;
		assert (failed && admitted && callbacks == 1);
		assert (destination->m_PendingIncomingStreams.empty ());
		assert (destination->m_Streams.at (22) == delivered);
		destination->DeleteStream (delivered);

		// A later arrival cannot postpone the first deadline. A delayed
		// accept wake skips an expired stream without consuming the token.
		auto overdue = Make (destination, 24, 25);
		auto current = Make (destination, 26, 27);
		assert (destination->AddPendingIncomingStream (overdue));
		const auto firstDeadline = destination->m_PendingIncomingTimer.expiry ();
		assert (destination->AddPendingIncomingStream (current));
		assert (destination->m_PendingIncomingTimer.expiry () == firstDeadline);
		assert (destination->m_PendingIncomingStreams.front ().deadline == firstDeadline);
		destination->m_PendingIncomingStreams.front ().deadline = { };
		unsigned received = 0;
		assert (destination->AcceptOnce ([&] (std::shared_ptr<Stream> stream)
			{
				assert (stream == current);
				++received;
			}));
		i2p::test::DrainReadyHandlers (destination->GetOwner ()->GetService ());
		assert (received == 1 && overdue->GetStatus () == eStreamStatusTerminated);
		assert (destination->m_PendingIncomingStreams.empty ());

		using namespace std::chrono_literals;
		const auto retain = [&]
		{
			auto live = Make (destination, 29, 31);
			live->SetPorts (81, 80);
			live->m_MaxNumResendAttempts = 6;
			live->m_RemoteIdentity = destination->GetOwner ()->GetIdentity ();
			destination->RegisterStream (live, 31);
			live->m_SequenceNumber = 7;
			live->m_LastReceivedSequenceNumber = 8;
			auto fin = live->CreateClosePacket ();
			assert (fin && fin->GetSeqn () == 7 && fin->GetAckThrough () == 8);
			assert (fin->GetFlags () == (PACKET_FLAG_CLOSE | PACKET_FLAG_SIGNATURE_INCLUDED));
			assert (fin->GetPayload () == fin->buf + fin->len);
			destination->RetainFinal (*live, std::move (fin), false);
			std::weak_ptr<Stream> released = live;
			destination->DeleteStream (live);
			live.reset ();
			assert (released.expired ());
			return destination->m_FinalExchanges.at (29);
		};
		destination->StartInternal ();
		assert (destination->IsStarted ());
		unsigned matched = 0, canceled = 0;
		auto probe = [&] (uint32_t id, size_t length)
		{
			auto state = std::make_shared<StreamingDestination::PendingProbe> (destination->GetOwner ()->GetService ());
			state->reply.size = length;
			state->start = std::chrono::steady_clock::now ();
			state->timer.expires_after (60s);
			state->handler = [&, length] (std::optional<StreamingDestination::ProbeReply> result)
			{
				if (!result)
					++canceled;
				else
				{
					assert (result->size == length);
					++matched;
				}
			};
			assert (destination->m_Probes.emplace (id, state).second);
			return state;
		};
		auto emptyProbe = probe (71, 0);
		auto fullProbe = probe (72, 32);
		destination->MatchProbe (73, nullptr, { });
		destination->MatchProbe (72, nullptr, { });
		assert (!matched && !canceled);
		destination->MatchProbe (72, nullptr, fullProbe->reply.echo);
		destination->MatchProbe (72, nullptr, fullProbe->reply.echo);
		destination->MatchProbe (71, nullptr, { });
		assert (matched == 2 && !canceled);
		auto successorProbe = probe (71, 0);
		destination->FinishProbe (71, emptyProbe->token, false);
		assert (!canceled);
		destination->CancelProbe (successorProbe->token);
		destination->CancelProbe (successorProbe->token);
		assert (canceled == 1);
		probe (74, 0)->timer.expires_after (0s);
		destination->MatchProbe (74, nullptr, { });
		assert (canceled == 2);
		probe (75, 0);
		auto first = retain ();
		assert (first->retries == 3 && first->peerFinal == 9);
		destination->TickFinal (first, first->deadline - 10s);
		assert (first->retries == 2);
		bool reserved = false;
		try
		{
			destination->RegisterStream (Make (destination, 29, 33), 33);
		}
		catch (const StreamingDestination::RegistrationError &)
		{
			reserved = true;
		}
		assert (reserved);
		Packet reply;
		reply.len = 22;
		std::memset (reply.buf, 0, reply.len);
		htobe32buf (reply.buf, 29);
		htobe32buf (reply.buf + 4, 31);
		htobe32buf (reply.buf + 12, 7);
		destination->HandleFinal (reply, 82, 80);
		assert (!first->confirmed);
		destination->HandleFinal (reply, 81, 80);
		assert (first->confirmed);
		destination->TickFinal (first, first->deadline);
		assert (destination->m_FinalExchanges.empty () && destination->ExpiredCloses () == 0);

		auto second = retain ();
		destination->TickFinal (first, first->deadline);
		assert (destination->m_FinalExchanges.at (29) == second);
		const auto & keys = destination->GetOwner ()->GetPrivateKeys ();
		const auto signReply = [&] (uint16_t flag)
		{
			const auto size = keys.GetSignatureLen ();
			reply.len = 22 + size;
			assert (reply.len <= sizeof (reply.buf));
			std::memset (reply.buf + 22, 0, size);
			htobe32buf (reply.buf + 8, 9);
			htobe16buf (reply.buf + 18, flag | PACKET_FLAG_SIGNATURE_INCLUDED);
			htobe16buf (reply.buf + 20, static_cast<uint16_t> (size));
			assert (keys.SignVerified ({ reply.buf, reply.len }, { reply.buf + 22, size }));
		};
		signReply (PACKET_FLAG_CLOSE);
		reply.buf[22] ^= 1;
		destination->HandleFinal (reply, 81, 80);
		assert (!second->confirmed);
		signReply (PACKET_FLAG_CLOSE);
		destination->HandleFinal (reply, 81, 80);
		assert (second->confirmed);
		signReply (PACKET_FLAG_RESET);
		destination->HandleFinal (reply, 81, 80);
		assert (destination->m_FinalExchanges.empty ());

		auto lost = retain ();
		destination->TickFinal (lost, lost->deadline);
		assert (destination->ExpiredCloses () == 1);
		auto stopped = retain ();
		destination->StopForTesting ();
		assert (canceled == 3 && destination->m_Probes.empty ());
		destination->TickFinal (stopped, stopped->deadline);
		assert (destination->m_FinalExchanges.empty () && destination->ExpiredCloses () == 1);
		// An undrained accept wake must not retain this destination.
		destination->StartInternal ();
		assert (destination->AcceptOnce ([] (std::shared_ptr<Stream> stream) { assert (!stream); }));
		destination->StopForTesting ();
	}
};
}

int main ()
{
	i2p::stream::StreamingRegistrationTestAccess::CheckPreRegisteredStart ();
	auto service = std::make_unique<boost::asio::io_context> ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (*service, keys, false);
	auto destination = std::make_shared<i2p::stream::StreamingDestination> (owner);
	i2p::stream::StreamingRegistrationTestAccess::Run (destination);
	std::weak_ptr<i2p::stream::StreamingDestination> weak = destination;
	destination.reset ();
	assert (weak.expired ());
}
