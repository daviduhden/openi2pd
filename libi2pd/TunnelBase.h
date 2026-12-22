/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TunnelBase.
 *
 * Defines the tunnel base interface (IDs, next hop, creation time,
 * message handling and encryption), tunnel message block types, and
 * TunnelTransportSender, which resolves and caches the transport
 * session used to reach the next peer.
 *
 */

#ifndef TUNNEL_BASE_H__
#define TUNNEL_BASE_H__

#include <inttypes.h>
#include <atomic>
#include <memory>
#include <future>
#include <list>
#include <deque>
#include <mutex>
#include <unordered_set>
#include <utility>
#include "Timestamp.h"
#include "I2NPProtocol.h"
#include "Identity.h"
#include "Tag.h"

namespace i2p
{
namespace transport
{
	class TransportSession;
}

namespace tunnel
{
	const size_t TUNNEL_DATA_MSG_SIZE = 1028;
	const size_t TUNNEL_DATA_ENCRYPTED_SIZE = 1008;
	const size_t TUNNEL_DATA_MAX_PAYLOAD_SIZE = 1003;

	// Record table of a short tunnel build message. These live here
	// because both the tunnel object and the pool that configures its
	// length need them: a path longer than the record table is a
	// memory-safety bug, not a tunable.
	const int STANDARD_NUM_RECORDS = 4; // records in a ShortTunnelBuild message
	const int MAX_NUM_RECORDS = 8;
	// An inbound tunnel spends one record slot on the phony record, so a
	// pool can never configure more than this many real hops for it.
	const int MAX_INBOUND_HOPS = MAX_NUM_RECORDS - 1;
	// Bounded inbound tunnel queue. A stalled tunnel worker must not let
	// producers grow the queue without limit; excess messages are dropped
	// and counted instead of retried.
	const size_t TUNNEL_MESSAGE_QUEUE_MAX_SIZE = 8192;
	inline bool IsTunnelQueueAdmissionAllowed (size_t queueSize)
	{
		return queueSize < TUNNEL_MESSAGE_QUEUE_MAX_SIZE;
	}

	enum TunnelDeliveryType
	{
		eDeliveryTypeLocal = 0,
		eDeliveryTypeTunnel = 1,
		eDeliveryTypeRouter = 2
	};
	struct TunnelMessageBlock
	{
		TunnelDeliveryType deliveryType;
		i2p::data::IdentHash hash;
		uint32_t tunnelID;
		std::shared_ptr<I2NPMessage> data;
	};

	/// One tunnel endpoint on this router, in either direction, with its
	/// IDs, next hop and per-tunnel IV replay filter.
	///
	/// `HandleTunnelDataMsg()` consumes the shared message it is given and
	/// runs only on the tunnel worker. `SendTunnelDataMsg()` is the
	/// producing side; each implementation decides its own
	/// synchronization, and the outbound and transit-gateway variants
	/// serialize producers with a mutex. `EncryptTunnelMsg()` applies one
	/// hop's layer of the onion encryption: `in` is the plaintext cell and
	/// `out` receives the encrypted one. A transit participant re-encrypts
	/// in place, so `in` and `out` may alias there; any caller that still
	/// needs the plaintext must pass two distinct buffers.
	class TunnelBase
	{
	public:
		TunnelBase (uint32_t tunnelID, uint32_t nextTunnelID, const i2p::data::IdentHash & nextIdent)
			: m_TunnelID (tunnelID)
			, m_NextTunnelID (nextTunnelID)
			, m_NextIdent (nextIdent)
			, m_CreationTime (static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ())) { };
		virtual ~TunnelBase () { };
		virtual void Cleanup () { };

		virtual void HandleTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> && tunnelMsg) = 0;
		virtual void SendTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> msg) = 0;
		virtual void FlushTunnelDataMsgs () { };
		virtual void EncryptTunnelMsg (std::shared_ptr<const I2NPMessage> in, std::shared_ptr<I2NPMessage> out) = 0;
		uint32_t GetNextTunnelID () const { return m_NextTunnelID; };
		const i2p::data::IdentHash & GetNextIdentHash () const { return m_NextIdent; };
		virtual uint32_t GetTunnelID () const { return m_TunnelID; }; // as known at our side

		uint32_t GetCreationTime () const { return m_CreationTime.load (std::memory_order_relaxed); };
		void SetCreationTime (uint32_t t) { m_CreationTime.store (t, std::memory_order_relaxed); };

		// Bounded per-tunnel IV replay filter (Java BloomFilterIVValidator).
		// The tunnel worker is the only producer for a given receive tunnel,
		// but the mutex also protects administrative/diagnostic callers.
		bool CheckAndStoreIV (const uint8_t * iv)
		{
			if (!iv) return false;
			constexpr uint64_t window = 10 * 60 * 1000LL; // Java 10-minute half-life
			constexpr size_t maximum = 512;
			const auto now = i2p::util::GetMillisecondsSinceEpoch ();
			std::lock_guard<std::mutex> l (m_IVMutex);
			while (!m_RecentIVs.empty () && m_RecentIVs.front ().second + window <= now)
			{
				m_RecentIVSet.erase (m_RecentIVs.front ().first);
				m_RecentIVs.pop_front ();
			}
			i2p::data::Tag<16> tag (iv);
			if (m_RecentIVSet.count (tag)) return false;
			if (m_RecentIVs.size () >= maximum)
			{
				m_RecentIVSet.erase (m_RecentIVs.front ().first);
				m_RecentIVs.pop_front ();
			}
			m_RecentIVs.emplace_back (tag, now);
			m_RecentIVSet.insert (tag);
			return true;
		}

	private:
		uint32_t m_TunnelID, m_NextTunnelID;
		i2p::data::IdentHash m_NextIdent;
		std::atomic<uint32_t> m_CreationTime; // seconds since epoch, read by TUI/IPC
		std::mutex m_IVMutex;
		std::deque<std::pair<i2p::data::Tag<16>, uint64_t>> m_RecentIVs;
		std::unordered_set<i2p::data::Tag<16>> m_RecentIVSet;
	};

	struct TunnelCreationTimeCmp
	{
		template <typename T> bool operator() (const std::shared_ptr<T> & t1, const std::shared_ptr<T> & t2) const
		{
			if (t1->GetCreationTime () != t2->GetCreationTime ())
				return t1->GetCreationTime () > t2->GetCreationTime ();
			else
				return t1 < t2;
		}
	};

	/// Caches the transport session used to reach the next hop of a
	/// tunnel.
	///
	/// `m_CurrentTransport` is a weak reference on purpose: a session can
	/// close at any time, and a strong reference would keep a dead session
	/// and its buffers alive. A miss harvests a completed
	/// `transports.SendMessages` future and adopts the session when it is
	/// established; while that future is still pending the cells are
	/// handed to `Transports` again rather than waiting here, so the
	/// tunnel worker never blocks on a connect attempt.
	class TunnelTransportSender final
	{
	public:
		TunnelTransportSender () = default;
		~TunnelTransportSender () = default;

		void SendMessagesTo (const i2p::data::IdentHash & to, std::list<std::shared_ptr<I2NPMessage>> && msgs);
		void SendMessagesTo (
			const i2p::data::IdentHash & to, std::list<std::shared_ptr<I2NPMessage>> & msgs); // send and clear

		std::shared_ptr<const i2p::transport::TransportSession> GetCurrentTransport () const
		{
			return m_CurrentTransport.lock ();
		}
		/// Drop the cached session and any pending transports result.
		/// The in-flight transports task is not cancelled.
		void Reset ();

	private:
		std::weak_ptr<i2p::transport::TransportSession> m_CurrentTransport;
		std::future<std::shared_ptr<i2p::transport::TransportSession>> m_PendingTransport;
	};
}
}

#endif
