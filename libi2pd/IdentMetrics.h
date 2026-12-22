/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: IdentMetrics.
 *
 * Kademlia XOR distance metric and routing-key derivation used by the
 * network database. PeerOrdering derives peer ordering groups from a
 * periodically rotated SipHash key so that first and last tunnel hops
 * can be chosen without clustering.
 *
 */

#ifndef IDENT_METRICS_H__
#define IDENT_METRICS_H__

#include <inttypes.h>
#include <string.h>
#include <unordered_map>
#include "Tag.h"
#include "Identity.h"
#include "Crypto.h"

namespace i2p
{
namespace data
{
	// kademlia
	/// XOR distance as a big-endian 256-bit unsigned value, so
	/// `operator<` compares closer distances first.
	struct XORMetric
	{
		union
		{
			uint8_t metric[32];
			uint64_t metric_ll[4];
		};

		void SetMin () { memset (metric, 0, 32); };
		void SetMax () { memset (metric, 0xFF, 32); };
		bool operator< (const XORMetric & other) const { return memcmp (metric, other.metric, 32) < 0; };
	};

	/// Daily routing key: SHA-256(ident || ASCII "YYYYMMDD" UTC).
	/// @param ident router identity hash included in the key input.
	/// @param nextDay use the next UTC day instead of the current day.
	IdentHash CreateRoutingKey (const IdentHash & ident, bool nextDay = false);
	/// XOR distance metric used for closest-floodfill ordering.
	XORMetric operator^ (const IdentHash & key1, const IdentHash & key2);

	// peer ordering
	constexpr uint64_t PEER_ORDERING_INACTIVITY_TIMEOUT = 400; // in seconds
	/// Returned by GetPeerOrderingGroup() when no usable key or provider
	/// is available; neither first-hop nor last-hop eligibility applies.
	constexpr int PEER_ORDERING_GROUP_UNAVAILABLE = -1;
	/// Keyed peer-ordering groups for tunnel hop placement. The ordering
	/// key is a short-lived SipHash key rotated by the router, so a remote
	/// peer cannot predict or bias which group it lands in; it is secret
	/// material and must never be logged or published. Cached groups
	/// expire after PEER_ORDERING_INACTIVITY_TIMEOUT and are recomputed
	/// from the new key. There is no internal lock; concurrent calls
	/// need external serialization.
	class PeerOrdering
	{
	public:
		PeerOrdering ();
		~PeerOrdering ();
		/// Drop cached groups older than
		/// PEER_ORDERING_INACTIVITY_TIMEOUT relative to @a ts (seconds);
		/// the strict comparison keeps an entry exactly at the timeout.
		void CleanUp (uint64_t ts);

		/// Install a 16-byte ordering key. A null key draws a fresh
		/// CSPRNG key; if the provider fails the key stays invalid
		/// (wiped) and group calculation returns
		/// PEER_ORDERING_GROUP_UNAVAILABLE. The caller owns the source
		/// buffer; only the bytes are copied. Cached groups derived from
		/// the previous key are cleared before either outcome.
		void SetKey (const uint8_t * key);
		const Tag<16> & GetKey () const { return m_PeerOrderingKey; }

		/// Return the cached or derived 2-bit group in [0, 3] and
		/// refresh its idle timestamp. An unavailable key or provider
		/// failure returns PEER_ORDERING_GROUP_UNAVAILABLE (-1) and is
		/// never cached, so it cannot mark a peer as first hop. Group 0
		/// marks a potential IBGW; bit 1 selects an OBEP.
		int GetPeerOrderingGroup (const IdentHash & routerIdent);
		bool IsFirstHop (const IdentHash & routerIdent) { return GetPeerOrderingGroup (routerIdent) == 0; };
		bool IsLastHop (const IdentHash & routerIdent)
		{
			const int group = GetPeerOrderingGroup (routerIdent);
			return group >= 0 && (group & 0x02);
		}; // IBGW or OBEP

	private:
		int CalculatePeerOrderingGroup (const IdentHash & routerIdent);

	private:
		Tag<16> m_PeerOrderingKey;
		bool m_IsKeyValid = false;
		std::unordered_map<IdentHash, std::pair<int, uint64_t>>
			m_OrderingGroups; // router ident hash -> (group, last request time)
#if OPENSSL_SIPHASH
		EVP_MD_CTX * m_MDCtx = nullptr;
#endif
	};
}
}

#endif
