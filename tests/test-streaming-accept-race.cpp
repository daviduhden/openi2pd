/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test streaming accept race.
 *
 * Checks the acceptor registration list: arming, single-registration
 * removal,
 * reset of every armed registration and the pending-incoming hand-off
 * never
 * strand a stream or leave the destination with a phantom acceptor.
 *
 */

#include <cassert>
#include <cstdint>
#include <memory>
#include <stdexcept>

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

	Fixture ()
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		destination = std::make_shared<i2p::stream::StreamingDestination> (owner);
	}

	std::shared_ptr<i2p::stream::Stream> MakeStream ()
	{
		return std::make_shared<i2p::stream::Stream> (service, destination);
	}
};
} // namespace

int main ()
{
	using i2p::stream::Stream;
	using i2p::stream::SyncAcceptState;

	Fixture f;
	auto & destination = *f.destination;

	// A stream offered to an armed one-shot registration is handed over
	// immediately and the registration is consumed.
	auto firstState = std::make_shared<SyncAcceptState> ();
	auto firstToken = destination.StartSyncAcceptForTesting (firstState);
	assert (firstToken != 0);
	auto firstStream = f.MakeStream ();
	assert (destination.OfferIncomingStreamForTesting (firstStream));
	assert (firstState->GetStream () == firstStream);
	assert (destination.GetNumArmedAcceptorsForTesting () == 0);
	assert (destination.GetNumPendingIncomingForTesting () == 0);
	assert (destination.GetNumStreams () == 0); // fabricated stream stays unregistered

	// ResetAcceptor completes every armed registration with nullptr and
	// leaves no acceptor behind, so no waiter is left stranded by another
	// waiter.
	int firstCalls = 0, secondCalls = 0, nullCalls = 0;
	destination.AcceptOnce (
		[&] (std::shared_ptr<Stream> s)
		{
			++firstCalls;
			if (!s) ++nullCalls;
		});
	destination.AcceptOnce (
		[&] (std::shared_ptr<Stream> s)
		{
			++secondCalls;
			if (!s) ++nullCalls;
		});
	assert (destination.IsAcceptorSet ());
	assert (destination.GetNumArmedAcceptorsForTesting () == 2);
	destination.ResetAcceptor ();
	assert (firstCalls == 1 && secondCalls == 1);
	assert (nullCalls == 2);
	assert (!destination.IsAcceptorSet ());
	assert (destination.GetNumArmedAcceptorsForTesting () == 0);

	// With no acceptor, an incoming stream is queued instead of being
	// lost.
	auto queuedStream = f.MakeStream ();
	assert (destination.OfferIncomingStreamForTesting (queuedStream));
	assert (destination.GetNumPendingIncomingForTesting () == 1);
	assert (destination.GetNumStreams () == 0);

	// Arming an acceptor later drains the backlog.
	auto secondState = std::make_shared<SyncAcceptState> ();
	destination.StartSyncAcceptForTesting (secondState);
	f.service.poll (); // AcceptOnce dispatches the backlog on the service thread
	assert (secondState->GetStream () == queuedStream);
	assert (destination.GetNumPendingIncomingForTesting () == 0);
	assert (destination.GetNumArmedAcceptorsForTesting () == 0);

	// Registrations are served newest first; the older one stays armed and
	// receives the next stream.
	auto olderState = std::make_shared<SyncAcceptState> ();
	auto newerState = std::make_shared<SyncAcceptState> ();
	destination.StartSyncAcceptForTesting (olderState);
	destination.StartSyncAcceptForTesting (newerState);
	auto newerStream = f.MakeStream ();
	auto olderStream = f.MakeStream ();
	assert (destination.OfferIncomingStreamForTesting (newerStream));
	assert (newerState->GetStream () == newerStream);
	assert (olderState->GetStream () == nullptr);
	assert (destination.GetNumArmedAcceptorsForTesting () == 1);
	assert (destination.OfferIncomingStreamForTesting (olderStream));
	assert (olderState->GetStream () == olderStream);
	assert (destination.GetNumArmedAcceptorsForTesting () == 0);
	assert (destination.GetNumPendingIncomingForTesting () == 0);

	// A persistent acceptor serves every stream and is completed on reset.
	int persistentStreams = 0, persistentResets = 0;
	destination.SetAcceptor (
		[&] (std::shared_ptr<Stream> s)
		{
			if (s)
				++persistentStreams;
			else
				++persistentResets;
		});
	f.service.poll ();
	auto persistentStream = f.MakeStream ();
	assert (destination.OfferIncomingStreamForTesting (persistentStream));
	assert (persistentStreams == 1);
	destination.ResetAcceptor ();
	assert (persistentResets == 1);
	assert (!destination.IsAcceptorSet ());
	assert (destination.GetNumStreams () == 0);

	// Removing an unknown or already consumed token is reported, never
	// thrown.
	assert (!destination.RemoveAcceptor (firstToken));
	assert (!destination.RemoveAcceptor (0));
	assert (!destination.RemoveAcceptor (firstToken + 1000));

	f.service.poll ();

	// Persistent acceptor ownership: a token identifies exactly one
	// registration, stale tokens cannot revoke or rewrite a
	// successor, and owner-scoped policy publication/revocation is
	// atomic.
	{
		using i2p::stream::StreamAdmission;
		using i2p::stream::StreamingDestination;
		Fixture owned;
		auto & ownedDestination = *owned.destination;
		i2p::data::IdentHash peer;
		peer.Fill (0x5a);

		int firstResets = 0;
		auto first = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (!stream) ++firstResets;
			});
		assert (first != 0);
		assert (ownedDestination.GetAcceptorToken () == first);
		assert (ownedDestination.GetAcceptor ());

		// Legacy SetAcceptor keeps its previous return contract
		// while advancing the persistent ownership token.
		int secondResets = 0;
		auto displaced = ownedDestination.SetAcceptor (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (!stream) ++secondResets;
			});
		assert (displaced);
		assert (firstResets == 0 && secondResets == 0);
		auto second = ownedDestination.GetAcceptorToken ();
		assert (second != 0 && second != first);

		using Policy = StreamingDestination::AcceptorPolicy;
		Policy allowPolicy;
		allowPolicy.rejectionAction = StreamAdmission::eReset;
		allowPolicy.admission = [] (const i2p::data::IdentHash &, uint16_t)
		{
			return StreamAdmission::eAllow;
		};
		assert (ownedDestination.SetAcceptorPolicy (second, allowPolicy));
		assert (ownedDestination.IsAdmissionPredicateSet ());
		assert (ownedDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());

		Policy dropPolicy;
		dropPolicy.rejectionAction = StreamAdmission::eDrop;
		dropPolicy.admission = [] (const i2p::data::IdentHash &, uint16_t)
		{
			return StreamAdmission::eDrop;
		};
		dropPolicy.httpAllow = [] (const i2p::data::IdentHash &, uint16_t) { return true; };
		dropPolicy.httpConfig.kind = i2p::stream::HTTPRejectionConfig::Kind::e503;
		// The stale first token cannot rewrite or remove the
		// successor.
		assert (!ownedDestination.SetAcceptorPolicy (first, dropPolicy));
		assert (!ownedDestination.RemoveAcceptor (first, true));
		assert (ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetAcceptorToken () == second);
		assert (ownedDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());

		// The current owner publishes admission, HTTP and rejection
		// policy together, and its removal clears all of them outside
		// the lock.
		bool callbackSawCleared = false;
		int clearResets = 0;
		Policy dropAndHttp;
		dropAndHttp.rejectionAction = StreamAdmission::eDrop;
		dropAndHttp.admission = [] (const i2p::data::IdentHash &, uint16_t)
		{
			return StreamAdmission::eDrop;
		};
		dropAndHttp.httpAllow = [] (const i2p::data::IdentHash &, uint16_t) { return true; };
		auto owner = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (!stream)
				{
					++clearResets;
					callbackSawCleared = !ownedDestination.IsAcceptorSet ();
				}
			});
		assert (owner != 0 && owner != second);
		assert (ownedDestination.SetAcceptorPolicy (owner, dropAndHttp));
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eDrop);
		assert (ownedDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eDrop);
		assert (ownedDestination.IsHTTPRejectionPredicateSet ());

		// A token-returning replacement reports the displaced
		// callback.
		StreamingDestination::Acceptor replacedPersistent;
		int successorResets = 0;
		auto successor = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (!stream)
				{
					++successorResets;
					callbackSawCleared = !ownedDestination.IsAcceptorSet ();
				}
			},
			&replacedPersistent);
		assert (successor != 0 && successor != owner);
		assert (replacedPersistent);
		assert (!ownedDestination.RemoveAcceptor (owner, true));
		assert (ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetAcceptorToken () == successor);
		// A disparate legacy successor without a policy does not inherit
		// the displaced owner's admission or rejection rules.
		assert (!ownedDestination.IsAdmissionPredicateSet ());
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);
		assert (clearResets == 0);

		Policy successorPolicy;
		successorPolicy.rejectionAction = StreamAdmission::eReset;
		successorPolicy.admission = [] (const i2p::data::IdentHash &, uint16_t)
		{
			return StreamAdmission::eAllow;
		};
		assert (ownedDestination.SetAcceptorPolicy (successor, successorPolicy));
		assert (!ownedDestination.SetAcceptorPolicy (owner, dropAndHttp));
		assert (ownedDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eAllow);
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());

		// Atomic acceptor+policy publication closes the window where a SYN
		// could observe a new callback with the displaced policy.
		StreamingDestination::Acceptor atomicReplaced;
		Policy atomicPolicy = dropAndHttp;
		atomicPolicy.rejectionAction = StreamAdmission::eDrop;
		auto atomicOwner = ownedDestination.SetAcceptorWithPolicy (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (!stream)
				{
					++clearResets;
					callbackSawCleared = !ownedDestination.IsAcceptorSet ();
				}
			},
			atomicPolicy, &atomicReplaced);
		assert (atomicOwner != 0 && atomicOwner != successor);
		assert (atomicReplaced);
		assert (ownedDestination.GetAcceptorToken () == atomicOwner);
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eDrop);
		assert (ownedDestination.EvaluateAdmissionForTesting (peer) == StreamAdmission::eDrop);
		assert (ownedDestination.IsHTTPRejectionPredicateSet ());
		assert (!ownedDestination.SetAcceptorPolicy (successor, allowPolicy));
		assert (ownedDestination.RemoveAcceptor (atomicOwner, true));
		assert (clearResets == 1 && callbackSawCleared);
		assert (!ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetAcceptorToken () == 0);
		assert (!ownedDestination.GetAcceptor ());
		assert (!ownedDestination.IsAdmissionPredicateSet ());
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);

		// Revocation without policy clearing preserves the policy for an
		// explicit reset, but a later owner installed without its own policy
		// cannot inherit it.
		auto preservedOwner = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream>) {});
		assert (preservedOwner != 0);
		assert (ownedDestination.SetAcceptorPolicy (preservedOwner, dropAndHttp));
		assert (ownedDestination.RemoveAcceptor (preservedOwner, false));
		assert (!ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.IsAdmissionPredicateSet ());
		assert (ownedDestination.IsHTTPRejectionPredicateSet ());
		auto replacementOwner = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream>) {});
		assert (replacementOwner != 0 && replacementOwner != preservedOwner);
		assert (!ownedDestination.IsAdmissionPredicateSet ());
		assert (!ownedDestination.IsHTTPRejectionPredicateSet ());
		assert (ownedDestination.GetRejectionAction () == StreamAdmission::eReset);
		assert (ownedDestination.RemoveAcceptor (replacementOwner, true));

		// Armed one-shot registrations and the persistent token live
		// in the same token space and revoking one never disturbs the
		// other.
		int armedCalls = 0;
		auto armed = ownedDestination.AcceptOnce (
			[&] (std::shared_ptr<Stream> stream)
			{
				if (stream) ++armedCalls;
			});
		auto persistent = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream>) {});
		assert (armed != 0 && persistent != 0 && armed != persistent);
		assert (ownedDestination.RemoveAcceptor (persistent, true));
		assert (ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetNumArmedAcceptorsForTesting () == 1);
		assert (ownedDestination.GetAcceptorToken () == 0);
		assert (armedCalls == 0);
		assert (ownedDestination.RemoveAcceptor (armed));
		assert (!ownedDestination.IsAcceptorSet ());

		// Clearing with an empty acceptor returns the displaced
		// callback and leaves no token; copy failure rolls back to the
		// live owner/token.
		auto volatileOwner = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream>) {});
		assert (volatileOwner != 0);
		StreamingDestination::Acceptor cleared;
		assert (ownedDestination.SetAcceptorWithToken (nullptr, &cleared) == 0);
		assert (cleared);
		assert (!ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetAcceptorToken () == 0);

		auto stable = ownedDestination.SetAcceptorWithToken (
			[&] (std::shared_ptr<Stream>) {});
		assert (stable != 0);
		struct CopyFailure
		{
			CopyFailure () = default;
			CopyFailure (CopyFailure &&) noexcept = default;
			CopyFailure (const CopyFailure &) { throw std::runtime_error ("acceptor copy"); }
			void operator() (std::shared_ptr<Stream>) const {}
		};
		const StreamingDestination::Acceptor failing { CopyFailure { } };
		bool failed = false;
		try
		{
			ownedDestination.SetAcceptorWithToken (failing);
		}
		catch (const std::runtime_error &)
		{
			failed = true;
		}
		assert (failed);
		assert (ownedDestination.IsAcceptorSet ());
		assert (ownedDestination.GetAcceptorToken () == stable);
		assert (ownedDestination.RemoveAcceptor (stable, true));
		assert (!ownedDestination.IsAcceptorSet ());
	}

	return 0;
}
