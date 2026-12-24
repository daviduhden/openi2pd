/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test streaming overlimit reset.
 *
 * Checks that a SYN refused by the concurrent-stream cap or by a full
 * pending backlog is answered with a signed RESET (never silence). The
 * concurrent cap follows Java ConnectionManager: active New/Open
 * streams count, closing/closed/reset/terminated streams release their
 * slot, the threshold is >= max (no max+1 off-by-one), and outbound
 * streams share the same limit. The RESET builder used for that answer
 * produces a packet.
 *
 */

#include <cassert>
#include <cstdint>
#include <memory>

#include <boost/asio.hpp>

#include "Destination.h"
#include "Streaming.h"

namespace
{
struct Fixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> owner;
	std::shared_ptr<i2p::stream::StreamingDestination> destination;

	explicit Fixture (const i2p::util::Mapping & params)
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false, &params);
		destination = std::make_shared<i2p::stream::StreamingDestination> (owner);
	}

	Fixture ()
		: Fixture (i2p::util::Mapping ())
	{
	}
};
} // namespace

int main ()
{
	using i2p::stream::MAX_PENDING_INCOMING_BACKLOG;
	using i2p::stream::StreamingDestination;

	// Concurrent stream cap: cap=1 with one active New/Open stream must
	// reject the second SYN (the old condition used > and admitted max+1).
	{
		i2p::util::Mapping params;
		params.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS, "1");
		Fixture f (params);
		auto & destination = *f.destination;

		const uint32_t receiveStreamID = 0x0BADF00D;
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);

		auto first = destination.CreateStreamForTesting ();
		assert (first && destination.GetNumStreams () == 1);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit);

		// Explicit max+1 regression: an extra active stream still rejects.
		auto second = destination.CreateStreamForTesting ();
		assert (second && destination.GetNumStreams () == 2);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit);

		// Closing/closed/reset/terminated streams release their slot.
		first->SetStatusForTesting (i2p::stream::eStreamStatusClosing);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit); // second remains active
		second->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);

		first->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit);
		first->SetStatusForTesting (i2p::stream::eStreamStatusReset);
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);
		first->SetStatusForTesting (i2p::stream::eStreamStatusTerminated);
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);

		// Outbound streams share the Java ConnectionManager cap.
		auto outgoing = destination.CreateOutgoingStreamForTesting ();
		assert (outgoing);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit);
		assert (!destination.CreateOutgoingStreamForTesting ());
		outgoing->SetStatusForTesting (i2p::stream::eStreamStatusClosing);
		auto successor = destination.CreateOutgoingStreamForTesting ();
		assert (successor);
		assert (destination.AdmitSynForTesting (receiveStreamID)
			== StreamingDestination::SynAdmission::eOverLimit);
		successor->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eAccept);
		destination.DeleteStream (outgoing);
		destination.DeleteStream (successor);

		// The rejection is answered, not swallowed.
		assert (destination.GetNumRejectionResetsForTesting () == 0);
		assert (destination.BuildRejectionResetForTesting (receiveStreamID));
		assert (destination.GetNumRejectionResetsForTesting () == 1);

		// The refused connection is remembered, so the peer's next SYN is
		// refused as an already-closed connection instead of consuming
		// another signature verification and RESET round trip.
		destination.RememberRecentlyClosedForTesting (receiveStreamID);
		assert (
			destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eRecentlyClosed);

		// Teardown releases the registered streams.
		destination.StopForTesting ();
		assert (destination.GetNumStreams () == 0);
	}

	// Cap=2 still enforces exactly two active streams and rejects a third.
	{
		i2p::util::Mapping params;
		params.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS, "2");
		Fixture f (params);
		auto & destination = *f.destination;
		auto one = destination.CreateStreamForTesting ();
		auto two = destination.CreateOutgoingStreamForTesting ();
		assert (one && two);
		assert (destination.GetNumStreams () == 2);
		assert (destination.AdmitSynForTesting (0x01020304)
			== StreamingDestination::SynAdmission::eOverLimit);
		one->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
		assert (destination.AdmitSynForTesting (0x01020304) == StreamingDestination::SynAdmission::eAccept);
		destination.StopForTesting ();
	}

	// Pending backlog: with no acceptor armed, the backlog fills and
	// further SYNs are refused with a RESET.
	{
		Fixture f;
		auto & destination = *f.destination;
		assert (!destination.IsAcceptorSet ());

		size_t queued = 0;
		while (destination.OfferIncomingStreamForTesting (
			std::make_shared<i2p::stream::Stream> (f.service, f.destination)))
			++queued;
		assert (queued == MAX_PENDING_INCOMING_BACKLOG);
		assert (destination.GetNumPendingIncomingForTesting () == MAX_PENDING_INCOMING_BACKLOG);

		const uint32_t receiveStreamID = 0x0BADBEEF;
		assert (destination.AdmitSynForTesting (receiveStreamID) == StreamingDestination::SynAdmission::eBacklogFull);
		assert (destination.BuildRejectionResetForTesting (receiveStreamID));
		assert (destination.GetNumRejectionResetsForTesting () == 1);

		// The backlog did not grow and no stream was registered for the
		// refused SYN.
		assert (destination.GetNumPendingIncomingForTesting () == MAX_PENDING_INCOMING_BACKLOG);
		assert (destination.GetNumStreams () == 0);

		// Teardown releases the backlog without an io thread.
		destination.StopForTesting ();
		assert (destination.GetNumPendingIncomingForTesting () == 0);
	}

	return 0;
}
