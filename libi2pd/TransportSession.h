/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TransportSession.
 *
 * Defines the shared transport-session base: remote identity, byte
 * counters and bandwidth estimates, termination timeout and slowness
 * detection, plus SignedData for building and verifying handshake
 * payloads. NTCP2 and SSU2 sessions derive from it.
 *
 */

#ifndef TRANSPORT_SESSION_H__
#define TRANSPORT_SESSION_H__

#include <inttypes.h>
#include <atomic>
#include <string.h>
#include <memory>
#include <span>
#include <vector>
#include <list>
#include <mutex>
#include <array>
#include "Identity.h"
#include "Crypto.h"
#include "RouterInfo.h"
#include "I2NPProtocol.h"
#include "Timestamp.h"

namespace i2p
{
namespace transport
{
	/// Local diagnostics only. Remember negotiated versions for
	/// fifteen minutes without retaining a peer or remote endpoint.
	class NegotiatedVersions
	{
	public:
		void Record (bool udp, bool ipv6, unsigned version, uint64_t now) noexcept
		{
			if (version < 2 || version > (udp ? 4u : 5u)) return;
			m_Last[Slot (udp, ipv6)][version - 2].store (now, std::memory_order_relaxed);
		}

		/// Bits 0 through 3 indicate versions 2 through 5.
		unsigned Recent (bool udp, bool ipv6, uint64_t now) const noexcept
		{
			unsigned result = 0, bit = 1;
			for (const auto & sample : m_Last[Slot (udp, ipv6)])
			{
				const auto then = sample.load (std::memory_order_relaxed);
				if (then && now >= then && now - then < 900) result |= bit;
				bit <<= 1;
			}
			return result;
		}

		void Reset () noexcept
		{
			for (auto & row : m_Last)
				for (auto & sample : row) sample.store (0, std::memory_order_relaxed);
		}

	private:
		static constexpr size_t Slot (bool udp, bool ipv6) { return (udp ? 2 : 0) + (ipv6 ? 1 : 0); }
		std::array<std::array<std::atomic<uint64_t>, 4>, 4> m_Last { };
	};

	/// Shared by the two transport implementations in the core.
	NegotiatedVersions & RecentVersions () noexcept;

	const size_t IPV4_HEADER_SIZE = 20;
	const size_t IPV6_HEADER_SIZE = 40;
	const size_t UDP_HEADER_SIZE = 8;

	/// Fixed-capacity handshake transcript used as input to a signature.
	/// Insert truncates to capacity; callers must check its return value
	/// before signing or verifying a transcript assembled from
	/// variable-length fields.
	template <size_t sz> class SignedData
	{
	public:
		SignedData ()
			: m_Size (0)
		{
		}
		SignedData (const SignedData & other)
		{
			m_Size = other.m_Size;
			memcpy (m_Buf, other.m_Buf, m_Size);
		}

		void Reset () { m_Size = 0; }

		/// Append at most the remaining transcript capacity.
		/// The source must hold the bytes actually copied, which may be
		/// fewer than len. Null sources append nothing. Empty/full
		/// transcript operation does not access the source. Return the
		/// copied count; zero does not authorize signing missing data.
		size_t Insert (const uint8_t * buf, size_t len)
		{
			if (!buf) return 0;
			// A hostile size can wrap an additive capacity check.
			if (len > sz - m_Size) len = sz - m_Size;
			if (len) memcpy (m_Buf + m_Size, buf, len);
			m_Size += len;
			return len;
		}

		/// Appends the native object representation; callers encode wire byte
		/// order explicitly before using this overload for multi-byte fields.
		template <typename T> void Insert (T t) { Insert ((const uint8_t *)&t, sizeof (T)); }

		bool Verify (std::shared_ptr<const i2p::data::IdentityEx> ident, const uint8_t * signature) const
		{
			return ident->Verify (m_Buf, m_Size, signature);
		}

		/// Router transcripts require the identity's own signature.
		[[nodiscard]] bool Sign (const i2p::data::PrivateKeys & keys, std::span<uint8_t> signature) const
		{
			return !keys.IsOfflineSignature () && keys.SignVerified ({ m_Buf, m_Size }, signature);
		}

	private:
		uint8_t m_Buf[sz];
		size_t m_Size;
	};

	const int64_t TRANSPORT_SESSION_SLOWNESS_THRESHOLD = 500; // in milliseconds
	const int64_t TRANSPORT_SESSION_MAX_HANDSHAKE_INTERVAL = 10000; // in milliseconds
	const uint64_t TRANSPORT_SESSION_BANDWIDTH_UPDATE_MIN_INTERVAL = 5; // in seconds

	/// Per-ban ledger. The peer registry serializes admission.
	/// Transport executors acknowledge only their own retirements.
	struct BanRetirement
	{
		explicit BanRetirement (uint64_t id)
			: ticket (id)
		{
		}
		const uint64_t ticket;
		uint64_t admitted = 0;
		std::atomic<uint64_t> closed { 0 };
		std::atomic<bool> dispatched { false }, failed { false };
	};

	/// State shared by the NTCP2 and SSU2 session implementations.
	///
	/// The derived class owns the socket, its timers and the protocol
	/// state; this base keeps retirement, identity, byte counters, the
	/// sampled bandwidth and the idle deadline. Counters are updated from
	/// the session's own I/O handlers, while the remote identity is
	/// mutex-guarded because netDb and administrative readers resolve it
	/// from other threads. The pure virtuals below (`Done`,
	/// `SendI2NPMessages`, transport identity) are what the transport
	/// manager needs; `Done()` in particular may be reached from a
	/// completion handler after the owner already dropped its reference,
	/// so it must tolerate being called once on a dying session.
	class TransportSession
	{
	public:
		TransportSession (std::shared_ptr<const i2p::data::RouterInfo> router, int terminationTimeout)
			: m_IsOutgoing (router)
			, m_TerminationTimeout (terminationTimeout)
			, m_HandshakeInterval (0)
			, m_Version (2)
			, m_SendQueueSize (0)
			, m_NumSentBytes (0)
			, m_NumReceivedBytes (0)
			, m_LastBandWidthUpdateNumSentBytes (0)
			, m_LastBandWidthUpdateNumReceivedBytes (0)
			, m_LastActivityTimestamp (i2p::util::GetSecondsSinceEpoch ())
			, m_LastBandwidthUpdateTimestamp (m_LastActivityTimestamp)
			, m_InBandwidth (0)
			, m_OutBandwidth (0)
		{
			if (router) m_RemoteIdentity = router->GetRouterIdentity ();
			m_CreationTime = static_cast<uint32_t> (m_LastActivityTimestamp);
		}

		virtual ~TransportSession ()
		{
			if (m_Retirement && !m_Retired) m_Retirement->failed = true;
		}
		virtual void Done () = 0;

		/// Called under the peer registry lock before posting Done.
		/// Handles termination that raced ahead of registration.
		void ObserveRetirement (const std::shared_ptr<BanRetirement> & ticket)
		{
			std::lock_guard lock (m_RemoteIdentityMutex);
			if (ticket == m_Retirement) return;
			m_Retirement = ticket;
			++ticket->admitted;
			if (m_Retired) ++ticket->closed;
		}

		bool RetiredByBan () const
		{
			std::lock_guard lock (m_RemoteIdentityMutex);
			return static_cast<bool> (m_Retirement);
		}

		std::string GetIdentHashBase64 () const
		{
			return m_RemoteIdentity ? m_RemoteIdentity->GetIdentHash ().ToBase64 () : "";
		}

		std::shared_ptr<const i2p::data::IdentityEx> GetRemoteIdentity ()
		{
			std::lock_guard<std::mutex> l (m_RemoteIdentityMutex);
			return m_RemoteIdentity;
		}
		void SetRemoteIdentity (std::shared_ptr<const i2p::data::IdentityEx> ident)
		{
			std::lock_guard<std::mutex> l (m_RemoteIdentityMutex);
			m_RemoteIdentity = ident;
		}

		size_t GetNumSentBytes () const { return m_NumSentBytes; };
		void UpdateNumSentBytes (size_t len)
		{
			m_LastActivityTimestamp = i2p::util::GetSecondsSinceEpoch ();
			m_NumSentBytes += len;
			UpdateBandwidth ();
		}
		size_t GetNumReceivedBytes () const { return m_NumReceivedBytes; };
		void UpdateNumReceivedBytes (size_t len)
		{
			m_LastActivityTimestamp = i2p::util::GetSecondsSinceEpoch ();
			m_NumReceivedBytes += len;
			UpdateBandwidth ();
		}
		size_t GetSendQueueSize () const { return m_SendQueueSize; };
		void SetSendQueueSize (size_t s) { m_SendQueueSize = s; };
		bool IsOutgoing () const { return m_IsOutgoing; };
		bool IsSlow () const
		{
			return m_HandshakeInterval > TRANSPORT_SESSION_SLOWNESS_THRESHOLD
				&& m_HandshakeInterval < TRANSPORT_SESSION_MAX_HANDSHAKE_INTERVAL;
		};
		bool IsBandwidthExceeded (bool isHighBandwidth) const
		{
			auto limit = isHighBandwidth ? i2p::data::HIGH_BANDWIDTH_LIMIT * 1024
										 : i2p::data::LOW_BANDWIDTH_LIMIT * 1024; // convert to bytes
			return std::max (m_InBandwidth, m_OutBandwidth) > limit;
		}

		// The transport manager may shorten an established
		// session's timeout outside its socket service.
		int GetTerminationTimeout () const { return m_TerminationTimeout.load (std::memory_order_relaxed); };
		void SetTerminationTimeout (int seconds) { m_TerminationTimeout.store (seconds, std::memory_order_relaxed); };
		/// True when @a ts lies outside the idle window in either direction.
		/// The symmetric comparison deliberately reaps a session after a
		/// large backwards clock step instead of keeping it alive until wall
		/// time catches up.
		bool IsTerminationTimeoutExpired (uint64_t ts) const
		{
			return OutsideIdleWindow (ts, GetTerminationTimeout ());
		};

		/// Compare one timeout snapshot on the socket service.
		/// Activity in either direction refreshes the same window.
		bool OutsideIdleWindow (uint64_t ts, int seconds) const
		{
			const auto timeout = static_cast<uint64_t> (seconds);
			return ts >= m_LastActivityTimestamp + timeout || ts + timeout < m_LastActivityTimestamp;
		}

		uint32_t GetCreationTime () const { return m_CreationTime; };
		void SetCreationTime (uint32_t ts) { m_CreationTime = ts; }; // for introducers

		uint64_t GetLastActivityTimestamp () const { return m_LastActivityTimestamp; };
		void SetLastActivityTimestamp (uint64_t ts) { m_LastActivityTimestamp = ts; };

		uint8_t GetVersion () const { return m_Version; };

		virtual uint32_t GetRelayTag () const { return 0; };
		virtual void SendLocalRouterInfo (bool /* update */ = false)
		{
			auto message = CreateDatabaseStoreMsg ();
			if (!message) return;
			std::list<std::shared_ptr<I2NPMessage>> msgs { message };
			SendI2NPMessages (msgs);
		};
		virtual void SendI2NPMessages (std::list<std::shared_ptr<I2NPMessage>> & msgs) = 0;
		virtual bool IsEstablished () const = 0;
		virtual i2p::data::RouterInfo::SupportedTransports GetTransportType () const = 0;
		virtual boost::asio::ip::address GetRemoteAddress () const = 0;

	private:
		void UpdateBandwidth ()
		{
			int64_t interval = m_LastActivityTimestamp - m_LastBandwidthUpdateTimestamp;
			if (interval < 0 || interval > 60 * 10) // 10 minutes
			{
				// clock was adjusted, copy new values
				m_LastBandWidthUpdateNumSentBytes = m_NumSentBytes;
				m_LastBandWidthUpdateNumReceivedBytes = m_NumReceivedBytes;
				m_LastBandwidthUpdateTimestamp = m_LastActivityTimestamp;
				return;
			}
			if ((uint64_t)interval > TRANSPORT_SESSION_BANDWIDTH_UPDATE_MIN_INTERVAL)
			{
				m_OutBandwidth
					= static_cast<uint32_t> ((m_NumSentBytes - m_LastBandWidthUpdateNumSentBytes) / interval);
				m_LastBandWidthUpdateNumSentBytes = m_NumSentBytes;
				m_InBandwidth
					= static_cast<uint32_t> ((m_NumReceivedBytes - m_LastBandWidthUpdateNumReceivedBytes) / interval);
				m_LastBandWidthUpdateNumReceivedBytes = m_NumReceivedBytes;
				m_LastBandwidthUpdateTimestamp = m_LastActivityTimestamp;
			}
		}

		std::shared_ptr<BanRetirement> m_Retirement;
		bool m_Retired = false;

	protected:
		/// Call once the socket or datagram session is no longer
		/// usable and the transport registry has released its slot.
		void ConfirmRetirement ()
		{
			std::lock_guard lock (m_RemoteIdentityMutex);
			if (m_Retired) return;
			m_Retired = true;
			if (m_Retirement) ++m_Retirement->closed;
		}

		std::shared_ptr<const i2p::data::IdentityEx> m_RemoteIdentity;
		mutable std::mutex m_RemoteIdentityMutex;
		bool m_IsOutgoing;
		std::atomic<int> m_TerminationTimeout;
		uint32_t m_CreationTime; // seconds since epoch
		int64_t
			m_HandshakeInterval; // in milliseconds between SessionRequest->SessionCreated or SessionCreated->SessionConfirmed
		uint8_t m_Version; // protocol version

	private:
		size_t m_SendQueueSize, m_NumSentBytes, m_NumReceivedBytes, m_LastBandWidthUpdateNumSentBytes,
			m_LastBandWidthUpdateNumReceivedBytes;
		uint64_t m_LastActivityTimestamp, m_LastBandwidthUpdateTimestamp;
		uint32_t m_InBandwidth, m_OutBandwidth;
	};
}
}

#endif
