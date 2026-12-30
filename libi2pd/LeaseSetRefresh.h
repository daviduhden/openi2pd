/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */

#ifndef OPENI2PD_LEASESET_REFRESH_H
#define OPENI2PD_LEASESET_REFRESH_H

#include <functional>
#include <memory>
#include <utility>
#include "Destination.h"
#include "NetDb.hpp"
#include "SecureBytes.h"

namespace i2p::client
{
	inline bool NeedsBlindedRefresh (const i2p::data::LeaseSet * record, const i2p::data::IdentHash & peer)
	{
		const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (record);
		return ls2 && (ls2->HasEncryptedOuter () || ls2->IsPublishedEncrypted () || !ls2->IsStoreKey (peer));
	}

	/// An expired publication can still constrain refresh. Expiry and
	/// freshness are checked separately by the routing/cache owner.
	inline bool PreservesBlindedPolicy (const i2p::data::LeaseSet * previous, const i2p::data::LeaseSet * candidate,
		const i2p::data::BlindedRenewal * renewal = nullptr)
	{
		if (!candidate || !candidate->IsValid ()) return false;
		if (!previous) return true;
		const auto identity = previous->GetIdentity ();
		if (identity && (!candidate->GetIdentity () || candidate->GetIdentHash () != identity->GetIdentHash ()))
			return false;
		const auto * old = dynamic_cast<const i2p::data::LeaseSet2 *> (previous);
		if (old && old->HasEncryptedOuter ())
		{
			const auto * next = dynamic_cast<const i2p::data::LeaseSet2 *> (candidate);
			return next && next->PreservesOuterBinding (*old, renewal);
		}
		if (!identity) return false;
		const auto & peer = identity->GetIdentHash ();
		return !NeedsBlindedRefresh (previous, peer) || NeedsBlindedRefresh (candidate, peer);
	}

	/// Expiry removes delivery authority without resetting the signed
	/// freshness comparison. Reusing the same snapshot is idempotent.
	inline bool CanReplacePeerLeaseSet (const i2p::data::LeaseSet * previous, const i2p::data::LeaseSet * candidate,
		const i2p::data::BlindedRenewal * renewal = nullptr)
	{
		return candidate && !candidate->IsExpired () && candidate->GetIdentity ()
			&& (!previous || previous == candidate || candidate->IsFresherThan (*previous))
			&& PreservesBlindedPolicy (previous, candidate, renewal);
	}

	/// Reopening a publication can restore authority without advancing
	/// freshness. Require the exact signed inner bytes and outer lifetime.
	/// This comparison takes no locks and does not establish authority.
	inline bool SameEncryptedPublication (const i2p::data::LeaseSet & previous, const i2p::data::LeaseSet & candidate)
	{
		const auto * old = dynamic_cast<const i2p::data::LeaseSet2 *> (&previous);
		const auto * next = dynamic_cast<const i2p::data::LeaseSet2 *> (&candidate);
		return old && next && old->HasEncryptedOuter () && next->HasEncryptedOuter () && next->GetIdentity ()
			&& old->GetStoreType () == next->GetStoreType ()
			&& next->GetStoreType () == i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2
			&& old->GetPublishedTimestamp () == next->GetPublishedTimestamp ()
			&& old->GetExpirationTime () == next->GetExpirationTime () && next->PreservesOuterBinding (*old)
			&& *old == *next;
	}

	/// An unauthorized previous record is only a constraint on the
	/// next publication. It cannot authorize itself as a retained route.
	inline bool CanUsePeerLeaseSet (const LeaseSetDestination & owner, const i2p::data::LeaseSet * previous,
		const i2p::data::LeaseSet * candidate, const i2p::data::BlindedRenewal * renewal = nullptr)
	{
		return candidate && !candidate->IsExpired () && owner.IsLeaseSetAuthorized (*candidate)
			&& (CanReplacePeerLeaseSet (previous, candidate, renewal)
				|| (previous && SameEncryptedPublication (*previous, *candidate) && !owner.IsLeaseSetAuthorized (*previous)));
	}

	/// Resolve the current local credentials outside session locks.
	/// The caller owns the short-lived key and wiping auth buffer.
	inline std::shared_ptr<const i2p::data::BlindedPublicKey> ResolvePeerBlinding (
		const i2p::data::LeaseSet2 & ls2, const i2p::data::IdentHash & peer, SecureBytes & secret)
	{
		secret.clear ();
		const auto identity = ls2.GetIdentity ();
		if (!identity || identity->GetIdentHash () != peer || !identity->GetSigningPublicKeyBuffer ()) return nullptr;
		const auto entry = i2p::data::netdb.FindBlindingInfoBySigningKey (identity->GetSigningKeyType (),
			{ identity->GetSigningPublicKeyBuffer (), identity->GetSigningPublicKeyLen () });
		std::shared_ptr<const i2p::data::BlindedPublicKey> blinded;
		if (entry)
		{
			// A malformed provisioned secret must not select a different
			// blinded address or initiate a public lookup.
			if ((entry->destination && entry->destination->GetIdentHash () != peer)
				|| !i2p::data::BuildBlindingKeyFromCache (*entry, blinded, secret))
				return nullptr;
			// A destination-scoped grant is indexed by the auth-required
			// b33. A public cache entry alone cannot supply its credential.
			if (ls2.RequiresClientAuth () && !blinded->RequiresClientAuth ())
				blinded = std::make_shared<i2p::data::BlindedPublicKey> (identity, true, entry->secret.as_string_view ());
		}
		else
			blinded = std::make_shared<i2p::data::BlindedPublicKey> (identity, ls2.RequiresClientAuth ());
		if (!blinded || !blinded->IsValid () || (ls2.RequiresBlindingSecret () && !blinded->HasSecret ()))
			return nullptr;
		return blinded;
	}

	/// Keep the last authenticated record even after its routes expire.
	/// Its publication mode determines how to refresh it. The caller
	/// fences both immediate refusal and a possible later completion.
	inline bool RefreshPeerLeaseSet (LeaseSetDestination & owner, const i2p::data::IdentHash & peer,
		const std::shared_ptr<const i2p::data::LeaseSet> & previous,
		std::function<void (std::shared_ptr<i2p::data::LeaseSet>, const i2p::data::BlindedRenewal *)> complete)
	{
		if (!NeedsBlindedRefresh (previous.get (), peer))
			return owner.RequestDestination (peer,
				[complete = std::move (complete)] (std::shared_ptr<i2p::data::LeaseSet> reply)
				{
					if (complete) complete (std::move (reply), nullptr);
				});
		const auto run = owner.ReplyKeyGeneration ();
		const auto & ls2 = static_cast<const i2p::data::LeaseSet2 &> (*previous);
		SecureBytes secret;
		const auto blinded = ResolvePeerBlinding (ls2, peer, secret);
		if (!blinded) return false;
		const auto lookup = owner.PrepareBlindedRenewal (blinded, run, ls2.GetPublishedTimestamp ());
		const auto & renewal = lookup.Address ();
		if (renewal.Current ().IsZero () || (ls2.HasEncryptedOuter () && !ls2.IsStoreKey (renewal.Previous ())))
			return false;
		return owner.RequestBlindedLeaseSet (lookup,
			[weak = owner.weak_from_this (), peer, renewal, previous,
				requireAuth = blinded->RequiresClientAuth () || !secret.empty (),
				complete = std::move (complete)]
			(std::shared_ptr<i2p::data::LeaseSet> reply)
			{
				if (!complete) return;
				const auto current = weak.lock ();
				const auto * record = dynamic_cast<const i2p::data::LeaseSet2 *> (reply.get ());
				if (!current || !record || !record->HasEncryptedOuter () || !renewal.Covers (record->GetPublishedTimestamp ())
					|| !record->IsStoreKey (renewal.Current ())
					|| (requireAuth && !record->RequiresClientAuth ())
					|| !CanUsePeerLeaseSet (*current, previous.get (), record, &renewal) || record->GetIdentHash () != peer)
					reply.reset ();
				// The receipt is borrowed for this synchronous install only.
				complete (std::move (reply), &renewal);
			}, secret.data (), secret.size (), previous.get ());
	}

	inline bool RefreshPeerLeaseSet (LeaseSetDestination & owner, const i2p::data::IdentHash & peer,
		const std::shared_ptr<const i2p::data::LeaseSet> & previous,
		std::function<void (std::shared_ptr<i2p::data::LeaseSet>)> complete)
	{
		return RefreshPeerLeaseSet (owner, peer, previous,
			[complete = std::move (complete)] (std::shared_ptr<i2p::data::LeaseSet> reply, const i2p::data::BlindedRenewal *)
			{
				if (complete) complete (std::move (reply));
			});
	}
}

#endif
