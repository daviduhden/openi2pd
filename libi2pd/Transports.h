/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Transports.
 *
 * Declares the transport manager, which selects peers, opens NTCP2/SSU2
 * sessions, queues and retries messages, samples bandwidth and
 * maintains the IP ban list, peer tests and traffic statistics. Also
 * provides a bounded pre-generated X25519 key pool and immutable peer
 * snapshots for admin views.
 *
 */

#ifndef TRANSPORTS_H__
#define TRANSPORTS_H__

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <deque>
#include <thread>
#include <stop_token>
#include <mutex>
#include <future>
#include <condition_variable>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <list>
#include <string>
#include <string_view>
#include <map>
#include <memory>
#include <atomic>
#include <random>
#include <utility>
#include <boost/asio.hpp>
#include "TransportSession.h"
#include "Queue.h"
#include "TrafficHistory.h"
#include "SSU2.h"
#include "NTCP2.h"
#include "RouterInfo.h"
#include "I2NPProtocol.h"
#include "Identity.h"
#include "Family.h"
#include "IdentMetrics.h"
#include "util.h"

namespace i2p
{
namespace transport
{
	/// A queued transport operation owns its ticket until admission or
	/// cancellation. An expired weak ticket cannot block later work.
	struct BandwidthRequest
	{
		std::chrono::steady_clock::time_point deadline;
		uint64_t generation;
		size_t datagramBytes = 0;
	};

	/// Thread-safe budget shared by the TCP and UDP services for one
	/// direction. All charges are transport bytes before proxy wrapping.
	class TransportBudget
	{
	public:
		using Clock = std::chrono::steady_clock;
		using Ticket = std::shared_ptr<const BandwidthRequest>;
		enum class Result
		{
			Granted,
			Wait,
			Refused
		};
		struct Stats
		{
			uint32_t rateKiB = 0, burstKiB = 0;
			uint64_t waits = 0, refused = 0;
		};

		/// Reset before starting either server. Old tickets are revoked.
		void Reset (uint32_t rateKiB, uint32_t burstKiB, Clock::time_point now = Clock::now ())
		{
			std::lock_guard lock (m_Mutex);
			m_Stats = { std::min (rateKiB, 1048576u), std::clamp (burstKiB, 128u, 65536u) };
			m_Last = now;
			m_Queue.clear ();
			m_Datagrams.clear ();
			++m_Generation;
			Refill (100000000);
		}

		/// Datagram admission never waits. Small datagrams may use
		/// spare control credit without trusting an encrypted type.
		bool Datagram (size_t bytes, Clock::time_point now = Clock::now ())
		{
			std::lock_guard lock (m_Mutex);
			Trim (now);
			if (Charge (bytes, false, bytes <= 128, now, m_Queue.empty ())) return true;
			++m_Stats.refused;
			return false;
		}

		/// Reliable SSU2 data waits before sealing. A retry must
		/// present the original size and ticket. Keep the UDP head
		/// independent of TCP while honoring its reserved credit.
		Result ReliableDatagram (size_t bytes, Ticket & ticket, Clock::time_point now = Clock::now ())
		{
			std::lock_guard lock (m_Mutex);
			Trim (now);
			while (!m_Datagrams.empty ())
			{
				const auto head = m_Datagrams.front ().lock ();
				if (head && head->deadline > now) break;
				m_Datagrams.pop_front ();
			}
			if (bytes < 40 || bytes > 1500
				|| (ticket
					&& (ticket->datagramBytes != bytes || ticket->generation != m_Generation || ticket->deadline <= now
						|| m_Datagrams.empty ())))
				return Refuse (ticket);
			const bool first = ticket && m_Datagrams.front ().lock () == ticket;
			if ((first || m_Datagrams.empty ()) && Charge (bytes, false, false, now, m_Queue.empty ()))
			{
				if (first) m_Datagrams.pop_front ();
				ticket.reset ();
				return Result::Granted;
			}
			if (!ticket)
			{
				if (m_Datagrams.size () >= 1024) return Refuse (ticket);
				ticket = std::make_shared<BandwidthRequest> (
					BandwidthRequest { now + std::chrono::seconds (2), m_Generation, bytes });
				m_Datagrams.emplace_back (ticket);
				++m_Stats.waits;
			}
			return Result::Wait;
		}

		/// Retry with the same ticket and operation on Wait. A caller
		/// may abandon a ticket at any time by releasing it.
		Result Stream (size_t bytes, bool control, Ticket & ticket, Clock::time_point now = Clock::now ())
		{
			std::lock_guard lock (m_Mutex);
			Trim (now);
			const bool first = ticket && !m_Queue.empty () && m_Queue.front ().lock () == ticket;
			if (ticket
				&& (ticket->datagramBytes || ticket->deadline <= now || ticket->generation != m_Generation
					|| m_Queue.empty ()))
				return Refuse (ticket);
			if ((first || m_Queue.empty () || (control && !ticket))
				&& Charge (bytes, true, control, now, first || m_Queue.empty ()))
			{
				if (first) m_Queue.pop_front ();
				ticket.reset ();
				return Result::Granted;
			}
			if (!ticket)
			{
				if (m_Queue.size () >= 1024) return Refuse (ticket);
				ticket = std::make_shared<BandwidthRequest> (
					BandwidthRequest { now + std::chrono::seconds (10), m_Generation });
				m_Queue.emplace_back (ticket);
				++m_Stats.waits;
			}
			return Result::Wait;
		}

		/// Return aggregate counters for this run, without peer data.
		Stats Snapshot () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Stats;
		}

	private:
		void Trim (Clock::time_point now)
		{
			while (!m_Queue.empty ())
			{
				auto head = m_Queue.front ().lock ();
				if (head && head->deadline > now) break;
				m_Queue.pop_front ();
			}
		}

		Result Refuse (Ticket & ticket)
		{
			ticket.reset ();
			++m_Stats.refused;
			return Result::Refused;
		}

		// In milli-bytes, assign 1/16 to control, 2/16 to each
		// transport and the remainder to shared traffic. No pool can
		// spend another transport's guarantee.
		void Refill (uint64_t elapsed)
		{
			const uint64_t burst = uint64_t (m_Stats.burstKiB) * 64000;
			const uint64_t credit = elapsed * m_Stats.rateKiB * 64;
			m_Control = std::min (burst, m_Control + credit);
			m_TCP = std::min (burst * 2, m_TCP + credit * 2);
			m_UDP = std::min (burst * 2, m_UDP + credit * 2);
			m_Shared = std::min (burst * 11, m_Shared + credit * 11);
		}

		bool Charge (size_t bytes, bool tcp, bool control, Clock::time_point now, bool share)
		{
			if (!m_Stats.rateKiB) return true;
			if (bytes > 65537) return false;
			const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds> (now - m_Last);
			if (elapsed.count () > 0)
			{
				m_Last += elapsed;
				Refill (static_cast<uint64_t> (std::min<int64_t> (elapsed.count (), 100000000)));
			}
			auto & reserved = tcp ? m_TCP : m_UDP;
			uint64_t need = bytes * 1000;
			// While the FIFO head accumulates a complete frame,
			// bypasses may use only their own reserved credit.
			if (need > (share || !tcp ? reserved : 0) + (share ? m_Shared : 0) + (control ? m_Control : 0))
				return false;
			const auto take = [&need] (uint64_t & pool)
			{
				const auto used = std::min (pool, need);
				need -= used;
				pool -= used;
			};
			if (control) take (m_Control);
			take (reserved);
			take (m_Shared);
			return true;
		}

		mutable std::mutex m_Mutex;
		Stats m_Stats;
		std::deque<std::weak_ptr<const BandwidthRequest>> m_Queue;
		std::deque<std::weak_ptr<const BandwidthRequest>> m_Datagrams;
		Clock::time_point m_Last { };
		uint64_t m_Generation = 0;
		uint64_t m_TCP = 0, m_UDP = 0, m_Control = 0, m_Shared = 0;
	};
	/// Bounded pool of pre-generated X25519 handshake key pairs.
	///
	/// Key generation is the slowest step of an outbound handshake, so a
	/// background jthread keeps a small queue ready and `Acquire()` only
	/// generates on the calling thread when the queue runs dry.
	/// The lifecycle owner serializes Start and Stop. Acquisition
	/// and recycling may overlap either operation.
	class X25519KeysPairSupplier
	{
	public:
		X25519KeysPairSupplier (int size);
		~X25519KeysPairSupplier ();
		void Start ();
		void Stop ();
		/// Return an independently owned pair or null after four
		/// unsuccessful attempts. The pair may outlive this supplier.
		std::shared_ptr<i2p::crypto::X25519Keys> Acquire ();
		/// Transfer the last owner of a never-published pair. Drop
		/// keyless or shared objects and returns after shutdown.
		void Return (std::shared_ptr<i2p::crypto::X25519Keys> pair);

	private:
		friend struct EphemeralSupplierTestAccess;
		static std::shared_ptr<i2p::crypto::X25519Keys> Generate (bool (*generate) (i2p::crypto::X25519Keys &));
		void Run (std::stop_token token);

	private:
		const size_t m_QueueSize;
		bool m_AcceptReturns = true;
		std::list<std::shared_ptr<i2p::crypto::X25519Keys>> m_Queue;

		std::jthread m_Thread;
		std::condition_variable_any m_Acquired;
		std::mutex m_AcquiredMutex;
	};

	const int PEER_ROUTER_INFO_UPDATE_INTERVAL = 31 * 60; // in seconds
	const int PEER_ROUTER_INFO_UPDATE_INTERVAL_VARIANCE = 7 * 60; // in seconds
	const size_t PEER_ROUTER_INFO_OVERLOAD_QUEUE_SIZE = 25;
	const int PEER_SELECTION_MIN_INTERVAL = 20; // in seconds
	/// One router in the transport peer table.
	///
	/// `router` is the last known RouterInfo, `sessions` the live
	/// transport sessions for it, and `delayedMessages` messages waiting
	/// for a session. `priority` is recomputed by
	/// `Transports::SetPriority()` from the mutually supported transports
	/// (a random SSU2/NTCP2 preference decides the order) and is the list
	/// `ConnectToPeer()` walks. `isEligible` means the peer is reachable,
	/// accepts tunnels, is not congested, is ECIES-capable and new enough;
	/// `isDone` marks a discarded entry and makes `Done()` safe to call
	/// once, dropping sessions and undeliverable delayed messages.
	struct Peer
	{
		std::atomic<int> numAttempts;
		bool localRefusal = false; // transports executor only
		uint64_t lookupAttempt = 0; // transports executor only
		std::shared_ptr<const i2p::data::RouterInfo> router;
		std::list<std::shared_ptr<TransportSession>> sessions;
		uint64_t creationTime, nextRouterInfoUpdateTime, lastSelectionTime;
		std::list<std::shared_ptr<i2p::I2NPMessage>> delayedMessages;
		std::vector<i2p::data::RouterInfo::SupportedTransports> priority;
		std::atomic<bool> isHighBandwidth, isEligible, isDone;

		Peer (std::shared_ptr<const i2p::data::RouterInfo> r, uint64_t ts)
			: numAttempts (0)
			, router (r)
			, creationTime (ts)
			, nextRouterInfoUpdateTime (ts + PEER_ROUTER_INFO_UPDATE_INTERVAL)
			, lastSelectionTime (0)
			, isHighBandwidth (false)
			, isEligible (false)
			, isDone (false)
		{
			UpdateParams (router);
		}

		void Done ()
		{
			isDone = true;
			if (!sessions.empty ())
			{
				for (auto & it : sessions) it->Done ();
				decltype (sessions) tmp;
				sessions.swap (tmp);
			}
			// drop not sent delayed messages
			if (!delayedMessages.empty ())
			{
				for (auto & it : delayedMessages) it->Drop ();
				decltype (delayedMessages) tmp;
				delayedMessages.swap (tmp);
			}
		}

		void SetRouter (std::shared_ptr<const i2p::data::RouterInfo> r)
		{
			if (r != router)
			{
				priority.clear ();
				numAttempts = 0;
			}
			router = r;
			UpdateParams (router);
		}

		bool IsConnected () const { return !sessions.empty (); }
		void UpdateParams (std::shared_ptr<const i2p::data::RouterInfo> router);
	};

	const uint64_t SESSION_CREATION_TIMEOUT = 15; // in seconds
	/*
	 * Immutable copy of the transport peer table for administrative views.
	 * It intentionally contains no RouterInfo pointers or session objects:
	 * the caller cannot retain router state or race with peer cleanup.
	 */
	struct PeerSnapshot
	{
		i2p::data::IdentHash ident;
		int numAttempts;
		size_t numSessions;
		uint8_t transports; // bitmask of active TransportSession transports
		bool isHighBandwidth;
	};

	const int PEER_TEST_INTERVAL = 68 * 60; // in seconds
	const int PEER_TEST_INTERVAL_VARIANCE = 3 * 60; // in seconds

	/// Per-family SSU2 observations for local diagnostics only.
	/// Never derive an address, port or NAT type from these hints.
	class ConnectivityEvidence
	{
	public:
		using Clock = std::chrono::steady_clock;
		// Allow one full scheduling interval and one test timeout.
		static constexpr auto Lifetime = std::chrono::seconds (
			PEER_TEST_INTERVAL + PEER_TEST_INTERVAL_VARIANCE + SSU2_PEER_TEST_EXPIRATION_TIMEOUT);
		enum class Reason : uint8_t
		{
			Unknown = 0,
			Disabled = 1,
			Offline = 2,
			Restricted = 3,
			Unbound = 4,
			Testing = 5,
			Reachable = 6,
			Filtered = 7,
			FilteredMappingFailed = 8,
			FilteredMappingSeen = 9,
			ClockSkew = 10
		};
		enum class Mapping : uint8_t
		{
			Unknown,
			Failed,
			Seen
		};
		/// Discard observations older than one refresh plus
		/// five minutes of scheduling and discovery tolerance.
		static constexpr Mapping RecentMapping (bool observed, uint64_t state, uint64_t age)
		{
			if (!observed || age >= 25 * 60) return Mapping::Unknown;
			return state == 4 ? Mapping::Seen : state == 3 ? Mapping::Failed : Mapping::Unknown;
		}
		struct Link
		{
			bool enabled, online, restricted, bound, testing;
			uint64_t attemptAge; // seconds plus one, zero if absent
			RouterStatus status;
			RouterError error;
			Mapping mapping;
		};

		/// Capture at test creation. Link changes revoke pending
		/// observations even when the new link uses the same port.
		uint64_t Generation () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Generation;
		}
		void Reset ()
		{
			std::lock_guard lock (m_Mutex);
			++m_Generation;
			m_Results = { };
		}
		/// Record a completed exchange with the expected Charlie.
		/// An outgoing request alone never refreshes this clock.
		void Complete (uint64_t generation, bool v4, bool inbound, Clock::time_point now = Clock::now ())
		{
			std::lock_guard lock (m_Mutex);
			if (generation != m_Generation) return;
			m_Results[v4 ? 0 : 1] = { now, inbound ? eRouterStatusOK : eRouterStatusFirewalled };
		}
		/// Mapping is an IPv4-only observation across protocols.
		/// It cannot establish reachability by itself.
		Reason Explain (bool v4, const Link & link, Clock::time_point now = Clock::now ()) const
		{
			if (!link.enabled) return Reason::Disabled;
			if (!link.online) return Reason::Offline;
			if (link.restricted) return Reason::Restricted;
			if (!link.bound) return Reason::Unbound;
			if (link.error == eRouterErrorClockSkew) return Reason::ClockSkew;
			if (link.testing)
				return link.attemptAge && link.attemptAge <= SSU2_PEER_TEST_EXPIRATION_TIMEOUT ? Reason::Testing
																							   : Reason::Unknown;
			std::lock_guard lock (m_Mutex);
			const auto & result = m_Results[v4 ? 0 : 1];
			if (result.status == eRouterStatusUnknown || result.status != link.status || now < result.stamp
				|| now - result.stamp >= Lifetime)
				return Reason::Unknown;
			if (result.status == eRouterStatusOK) return Reason::Reachable;
			if (v4 && link.mapping == Mapping::Failed) return Reason::FilteredMappingFailed;
			if (v4 && link.mapping == Mapping::Seen) return Reason::FilteredMappingSeen;
			return Reason::Filtered;
		}

	private:
		struct Result
		{
			Clock::time_point stamp { };
			RouterStatus status = eRouterStatusUnknown;
		};
		mutable std::mutex m_Mutex;
		uint64_t m_Generation = 0;
		std::array<Result, 2> m_Results { };
	};
	const int PEER_TEST_DELAY_INTERVAL = 20; // in milliseconds
	const int PEER_TEST_DELAY_INTERVAL_VARIANCE = 30; // in milliseconds
	const int MAX_NUM_DELAYED_MESSAGES = 150;
	const int CHECK_PROFILE_NUM_DELAYED_MESSAGES = 15; // check profile after
	const int NUM_X25519_PRE_GENERATED_KEYS = 25; // pre-generated x25519 keys pairs
	const int MAX_NUM_CONNECTIONS_FROM_SUBNET_FOR_PEER = 3; // for first hop selection

	/// Whether a deferred peer-test action still belongs to the running
	/// transport instance.
	///
	/// `PeerTest()` spreads its attempts over short-lived steady timers
	/// bound to the transports io_context. `Transports::Stop()` stops that
	/// context but keeps the object, so `Start()` only restarts it: a wait
	/// handler that had not fired yet survives the restart and would run
	/// against the *next* instance. At that point `m_SSU2Server` may be
	/// replaced (never assign it from another thread while such a handler
	/// can run) or absent because SSU2 is disabled in the new
	/// configuration. A handler therefore verifies the generation it was
	/// scheduled in plus the current running/SSU2 state before touching
	/// server state.
	constexpr bool IsPeerTestRunCurrent (
		uint64_t scheduledGeneration, uint64_t currentGeneration, bool isRunning, bool hasSSU2Server)
	{
		return isRunning && hasSSU2Server && scheduledGeneration == currentGeneration;
	}

	/// Per-run counts of completed SSU2 selection rounds that found
	/// no eligible router. No peer identities or prefixes are kept.
	class PeerTestSelections
	{
	public:
		/// Call the borrowed selector synchronously for all five
		/// attempts. A single eligible peer saves the whole round.
		/// A thrown exception leaves the round incomplete.
		template <typename Attempt> bool Run (bool v4, Attempt && attempt)
		{
			bool eligible = false;
			for (int i = 0; i < 5; ++i)
				if (attempt ()) eligible = true;
			if (!eligible) m_Exhausted[v4 ? 0 : 1].fetch_add (1, std::memory_order_relaxed);
			return eligible;
		}

		/// May be sampled concurrently with either family's selection.
		uint64_t Exhausted (bool v4) const noexcept { return m_Exhausted[v4 ? 0 : 1].load (std::memory_order_relaxed); }

		/// Reset before admitting selections for the next run.
		void Reset () noexcept
		{
			for (auto & slot : m_Exhausted) slot.store (0, std::memory_order_relaxed);
		}

	private:
		std::atomic<uint64_t> m_Exhausted[2] { };
	};

	const int IP_BAN_TIME = 1800; // in seconds
	const int IP_BAN_TIME_VARIANCE = 540; // in seconds
	const int BAN_LIST_CLEANUP_INTERVAL = 66; // in seconds
	const int BAN_LIST_CLEANUP_INTERVAL_VARIANCE = 20; // in seconds

	const int TRAFFIC_SAMPLE_COUNT = 301; // seconds
	/// Keep full byte rates for admission. An unrepresentable
	/// intermediate conservatively indicates overload.
	constexpr uint64_t SampleBandwidth (uint64_t bytes, uint64_t elapsedMs) noexcept
	{
		if (!elapsedMs) return 0;
		if (bytes > UINT64_MAX / 1000) return UINT64_MAX;
		return bytes * 1000 / elapsedMs;
	}

	/// Preserve the existing width of public telemetry.
	constexpr uint32_t ReportBandwidth (uint64_t rate) noexcept
	{
		return static_cast<uint32_t> (std::min<uint64_t> (UINT32_MAX, rate));
	}

	/// Keep overloads above 100 percent visible to admission policy.
	/// Nonzero limits are whole KB/s converted to bytes per second.
	constexpr int BandwidthCongestion (uint64_t rate, uint64_t limit) noexcept
	{
		if (!limit) return CONGESTION_LEVEL_FULL;
		constexpr auto maximum = (std::numeric_limits<int>::max) ();
		if (rate > UINT64_MAX / CONGESTION_LEVEL_FULL) return maximum;
		return static_cast<int> (std::min<uint64_t> (maximum, rate * CONGESTION_LEVEL_FULL / limit));
	}

	struct TrafficSample
	{
		uint64_t Timestamp;
		uint64_t TotalReceivedBytes;
		uint64_t TotalSentBytes;
		uint64_t TotalTransitTransmittedBytes;
	};

	/// Track one subnet charge per admitted session owner. The caller
	/// serializes all access. Weak keys never extend socket lifetimes.
	class ConnectedNetworks
	{
		using Address = boost::asio::ip::address;
		using Owner = std::weak_ptr<TransportSession>;
		std::map<Owner, Address, std::owner_less<Owner>> m_Owners;
		std::map<Address, size_t> m_Counts;

	public:
		/// Register a canonical subnet once. Allocation failure leaves
		/// both indexes unchanged.
		void Add (const Owner & owner, const Address & network);
		/// Release only this session's current charge, even after
		/// an endpoint change or a failed handshake on the same subnet.
		void Remove (const Owner & owner);
		/// Transfer a live charge after an authenticated path change.
		/// A stale notification cannot create a new charge.
		void Migrate (const Owner & owner, const Address & network);
		/// Remove orphaned charges during the regular peer sweep.
		void Prune ();
		/// Return the number of registered sessions on this subnet.
		size_t Count (const Address & network) const;
		/// Query the charged subnet without reading a moving endpoint.
		size_t Count (const Owner & owner) const;
		/// Drop all charges before the next transport run.
		void Clear ();
	};

	/// Serialized by the peer mutex. One bounded RouterInfo per
	/// authenticated peer every ten minutes, up to 64 per window.
	class FloodfillCorrectionBudget
	{
	public:
		/// Charge before posting. Refuse a full table, never evict a
		/// live entry. Time is monotonic in seconds.
		bool Admit (const i2p::data::IdentHash & peer, uint64_t now)
		{
			std::erase_if (
				m_Sent, [now] (const auto & item) { return now >= item.second && now - item.second >= 600; });
			return m_Sent.size () < 64 && m_Sent.emplace (peer, now).second;
		}

	private:
		std::unordered_map<i2p::data::IdentHash, uint64_t> m_Sent;
	};

	/// Transport manager: owns the NTCP2 and SSU2 servers, the peer table,
	/// the ban list and the traffic samples, and runs one service thread.
	///
	/// `SendMessage()`/`SendMessages()` post onto that service and
	/// complete once the messages were handed to a session (or the attempt
	/// gave up); the returned future is the only completion signal, and it
	/// is invalid when the transport is offline. The peer map is guarded
	/// by `m_PeersMutex`, the connected-subnet accounting by
	/// `m_ConnectedNetworksMutex`, and the administrative views publish
	/// copies so a caller never holds transport locks while rendering.
	class Transports
	{
	public:
		Transports ();
		~Transports ();

		/// Optional UDP backend lives for the entire SSU2 generation.
		void Start (bool enableNTCP2 = true, bool enableSSU2 = true, std::shared_ptr<DatagramTransport> network = { },
			std::shared_ptr<StreamTransport> stream = { });
		void Stop ();
		bool IsRunning () const { return m_IsRunning.load (std::memory_order_acquire); }

		bool IsBoundSSU2 () const { return m_HasSSU2.load (std::memory_order_acquire); }
		bool IsBoundNTCP2 () const { return m_HasNTCP2.load (std::memory_order_acquire); }

		bool IsOnline () const { return m_IsOnline.load (std::memory_order_acquire); };
		void SetOnline (bool online);

		int GetLocalDelay () const; // in milliseconds

		auto & GetService () { return *m_Service; };
		std::shared_ptr<i2p::crypto::X25519Keys> GetNextX25519KeysPair ();
		void ReuseX25519KeysPair (std::shared_ptr<i2p::crypto::X25519Keys> pair);

		std::future<std::shared_ptr<TransportSession>> SendMessage (
			const i2p::data::IdentHash & ident, std::shared_ptr<i2p::I2NPMessage> msg);
		std::future<std::shared_ptr<TransportSession>> SendMessages (
			const i2p::data::IdentHash & ident, std::list<std::shared_ptr<i2p::I2NPMessage>> && msgs);

		/// Require the original established session in the active peer
		/// registry. The netDb worker never takes ownership of a session.
		bool HasNetDbSession (
			const i2p::data::IdentHash & peer, const std::weak_ptr<TransportSession> & source) const;
		/// Queue an ordinary router's direct lookup response for this
		/// session only. A retired or replaced source cannot trigger a
		/// connection attempt. A true return means queued for dispatch.
		[[nodiscard]] bool SendNetDbReply (const i2p::data::IdentHash & peer, std::weak_ptr<TransportSession> source,
			std::shared_ptr<i2p::I2NPMessage> reply, bool correctFloodfill);
		/// Queue one local non-floodfill descriptor only for the
		/// authenticated incoming session. Never dial, redirect or
		/// retain the session across shutdown. May silently drop.
		void CorrectFloodfill (const i2p::data::IdentHash & peer, std::weak_ptr<TransportSession> source);

		enum class BanResult
		{
			Full,
			Scheduled,
			Failed
		};
		/// Publish the ban and dispatch retirement under the same
		/// admission lock. Failed leaves the ban in force.
		BanResult BanRouter (const i2p::data::IdentHash & ident);
		/// Invalidate queued removal before admitting a new ban.
		/// Already detached sessions still finish on their owners.
		bool UnbanRouter (const i2p::data::IdentHash & ident);
		struct BanStatus
		{
			uint64_t ticket = 0, admitted = 0, closed = 0;
			bool dispatched = false, failed = false;
			bool Complete () const { return ticket && dispatched && !failed && closed == admitted; }
		};
		/// Thread-safe point-in-time status. Zero ticket means
		/// no current request. New rejected sessions may add work.
		BanStatus InspectBan (const i2p::data::IdentHash & ident) const;
		void PeerConnected (std::weak_ptr<TransportSession> session);
		void PeerDisconnected (std::weak_ptr<TransportSession> session);
		/// Post from the session's owning service after path validation.
		/// Transfers an existing admission only within this run.
		void PeerMigrated (std::weak_ptr<TransportSession> session, const boost::asio::ip::address & address);
		bool IsConnected (const i2p::data::IdentHash & ident) const;
		void UpdatePeerParams (std::shared_ptr<const i2p::data::RouterInfo> r);

		void UpdateSentBytes (uint64_t numBytes) { m_TotalSentBytes += numBytes; };
		void UpdateReceivedBytes (uint64_t numBytes) { m_TotalReceivedBytes += numBytes; };
		uint64_t GetTotalSentBytes () const { return m_TotalSentBytes; };
		/// Aggregate history remains owned by this transport manager.
		const TrafficHistory & GetHistory () const { return m_History; }
		/// Startup only. Parse and age a borrowed private record.
		bool EnableTrafficArchive (std::string_view input) { return m_History.EnableArchive (input); }
		/// Batch dispatch delay and handler time, excluding wire I/O.
		util::OperationLatency::Snapshot GetDispatchLatency () const noexcept { return m_DispatchLatency.Read (); }
		void ObserveTunnelTest (uint64_t micros) { m_History.ObserveTunnel (micros); }
		/// Borrow a directional budget owned by the transport manager.
		TransportBudget & Budget (bool inbound) { return inbound ? m_InBudget : m_OutBudget; }
		uint64_t GetTotalReceivedBytes () const { return m_TotalReceivedBytes; };
		uint64_t GetTotalTransitTransmittedBytes () const { return m_TotalTransitTransmittedBytes; }
		void UpdateTotalTransitTransmittedBytes (uint32_t add) { m_TotalTransitTransmittedBytes += add; };
		uint32_t GetInBandwidth () const { return ReportBandwidth (m_InBandwidth.load ()); };
		uint32_t GetOutBandwidth () const { return ReportBandwidth (m_OutBandwidth.load ()); };
		/// Unsaturated transit usage for tunnel admission, in bytes/s.
		uint64_t GetTransitByteRate () const { return m_TransitBandwidth.load (); }
		uint32_t GetTransitBandwidth () const { return ReportBandwidth (GetTransitByteRate ()); };
		uint32_t GetInBandwidth15s () const { return ReportBandwidth (m_InBandwidth15s.load ()); };
		uint32_t GetOutBandwidth15s () const { return ReportBandwidth (m_OutBandwidth15s.load ()); };
		uint32_t GetTransitBandwidth15s () const { return ReportBandwidth (m_TransitBandwidth15s.load ()); };
		int GetCongestionLevel (bool longTerm) const;
		size_t GetNumPeers () const;
		size_t GetNumConnectedPeers () const;
		struct SelectionStats
		{
			uint64_t ntcp2, ssu2, mesh, reused, capacityFallback, saturated;
		};
		/// Independent per-run counts. These track attempts,
		/// reuse and local capacity, never successful delivery.
		SelectionStats GetSelectionStats () const
		{
			return { m_SelectedNTCP2.load (), m_SelectedSSU2.load (), m_SelectedMesh.load (), m_Reused.load (),
				m_CapacityFallback.load (), m_Saturated.load () };
		}
		std::vector<PeerSnapshot> GetPeersSnapshot (size_t max) const;
		/*
		 * bounded snapshot containing only peers with at least one live
		 * session
		 */
		std::vector<PeerSnapshot> GetConnectedPeersSnapshot (size_t max) const;
		/// Pick one connected peer that passes every session check, or null.
		/// Candidates must have a live session that is not overloaded, slow
		/// or over its bandwidth allowance; @a peerOrdering is an optional
		/// first-hop policy consulted per candidate, and null accepts any
		/// eligible peer.
		/// @param isHighBandwidth require a high-bandwidth peer
		/// @param peerOrdering optional first-hop policy, may be null
		/// @param client compare two eligible draws for client paths
		/// @return RouterInfo resolved from netDb, or null when nothing
		///         qualified
		std::shared_ptr<const i2p::data::RouterInfo> GetRandomPeer (
			bool isHighBandwidth, i2p::data::PeerOrdering * peerOrdering = nullptr, bool client = false) const;

		/* get a trusted first hop for restricted routes */
		std::shared_ptr<const i2p::data::RouterInfo> GetRestrictedPeer ();
		/* do we want to use restricted routes? */
		bool RoutesRestricted () const;
		/// Apply both first-hop lists before startup, after loading the family registry.
		/// Invalid entries preserve the previous policy and require the caller to abort startup.
		[[nodiscard]] bool ConfigureTrustedRoutes (bool enabled, std::string_view families, std::string_view routers,
			const i2p::data::Families & registry);
		/* restrict routes to use only these routers for first hops */
		void RestrictRoutesToRouters (const std::vector<i2p::data::IdentHash> & routers);

		bool IsTrustedRouter (const i2p::data::IdentHash & ih) const;
		bool IsRestrictedPeer (const i2p::data::IdentHash & ih) const;

		/// Submit only from the daemon admin queue while the transport
		/// generation is admitted. True means scheduled, not reachable.
		bool RequestPeerTest (bool v4);
		uint64_t PeerTestAge (bool v4) const;
		/// Borrow for the lifetime of this transport manager.
		const ConnectivityEvidence & Connectivity () const { return m_Connectivity; }
		/// Atomic count of empty selection rounds since Start().
		/// Select IPv4 with true and IPv6 with false.
		uint64_t PeerTestExhausted (bool v4) const noexcept { return m_PeerTestSelections.Exhausted (v4); }
		void PeerTest (bool ipv4 = true, bool ipv6 = true);

		void SetCheckReserved (bool check) { m_CheckReserved = check; };
		bool IsCheckReserved () const { return m_CheckReserved; };
		/// Startup policy. Only lab networks may opt out of diversity.
		void SetTunnelDiversity (bool enabled) { m_TunnelDiversity = enabled; }
		bool RequiresTunnelDiversity () const { return m_CheckReserved || m_TunnelDiversity; }
		bool IsInReservedRange (const boost::asio::ip::address & host) const;

		bool IsBanned (const boost::asio::ip::address & addr);
		bool AddBan (const boost::asio::ip::address & addr);

		bool IsTooManyConnectionsFromSubnet (std::shared_ptr<const i2p::data::RouterInfo> r) const;

	private:
		void Run ();
		friend struct PeerLookupTestAccess;
		/// Check session ownership while holding m_PeersMutex.
		bool HasNetDbSessionLocked (
			const i2p::data::IdentHash & peer, const std::weak_ptr<TransportSession> & source) const;
		/// Caller has published the ban and holds m_PeersMutex.
		bool DisconnectBanned (const i2p::data::IdentHash & ident);
		friend class SSU2PeerTestSession;
		using LookupCompletion = std::function<void (std::shared_ptr<i2p::data::RouterInfo>)>;
		LookupCompletion MakeLookupCompletion (const i2p::data::IdentHash & ident, const std::shared_ptr<Peer> & peer);
		void HandleRequestComplete (std::shared_ptr<const i2p::data::RouterInfo> r, const i2p::data::IdentHash & ident,
			const std::shared_ptr<Peer> & peer, uint64_t attempt);
		std::shared_ptr<TransportSession> PostMessages (
			const i2p::data::IdentHash & ident, std::list<std::shared_ptr<i2p::I2NPMessage>> & msgs);
		bool ConnectToPeer (const i2p::data::IdentHash & ident, std::shared_ptr<Peer> peer, size_t bytes = 0);
		void SetPriority (std::shared_ptr<Peer> peer);
		// Stop joins the executor, but a completed wait may still be
		// queued when Start restarts it. Only this run may rearm.
		template <typename Handler> auto BindRunTimer (Handler handler)
		{
			const std::weak_ptr<PeerEventTarget> target = m_LifetimeToken;
			const auto generation = m_RunGeneration.load ();
			return [target, generation, handler] (const boost::system::error_code & ec)
			{
				const auto owner = target.lock ();
				if (!owner || ec == boost::asio::error::operation_aborted) return;
				auto & manager = owner->get ();
				if (!manager.IsRunning () || generation != manager.m_RunGeneration.load ()) return;
				std::invoke (handler, manager, ec);
			};
		}

		void HandlePeerCleanupTimer (const boost::system::error_code & ecode);
		void HandlePeerTestTimer (const boost::system::error_code & ecode);
		void HandleUpdateBandwidthTimer (const boost::system::error_code & ecode);
		void HandleBanListCleanupTimer (const boost::system::error_code & ecode);
		void UpdateBandwidthValues (
			int interval, std::atomic<uint64_t> & in, std::atomic<uint64_t> & out, std::atomic<uint64_t> & transit);

		void DetectExternalIP ();

		template <typename Filter>
		std::shared_ptr<const i2p::data::RouterInfo> GetRandomPeer (
			Filter filter, i2p::data::PeerOrdering * peerOrdering, bool client) const;
		void HandlePeerConnected (
			const std::shared_ptr<TransportSession> & session, const boost::asio::ip::address & network);
		void HandlePeerDisconnected (const std::shared_ptr<TransportSession> & session);
		boost::asio::ip::address GetNetworkAddress (const boost::asio::ip::address & addr) const;

	private:
		std::atomic<bool> m_IsOnline { true };
		std::atomic<bool> m_IsRunning { false };
		// Incremented by every Start(). Deferred peer-test timers capture it
		// so a wait handler that survived Stop()/Start() (the io_context is
		// restarted, not rebuilt) cannot act on the new instance's servers.
		std::atomic<uint64_t> m_RunGeneration { 0 };
		std::atomic<uint64_t> m_TestRequest[2] { }, m_LastTest[2] { };
		PeerTestSelections m_PeerTestSelections;
		ConnectivityEvidence m_Connectivity;
		// Lifetime authority for deferred handlers. A stopped io_context
		// can still hold a completion that runs after Stop(), and the
		// generation check alone does not prove the owner still exists.
		// Handlers hold a weak reference and return once it expires, so a
		// destroyed Transports can never be reached through a raw `this`.
		using PeerEventTarget = std::reference_wrapper<Transports>;
		std::shared_ptr<PeerEventTarget> m_LifetimeToken { std::make_shared<PeerEventTarget> (*this) };
		std::atomic<bool> m_HasSSU2 { false };
		std::atomic<bool> m_HasNTCP2 { false };
		bool m_IsNAT, m_CheckReserved;
		bool m_TunnelDiversity = true;
		std::unique_ptr<std::thread> m_Thread;
		std::shared_ptr<boost::asio::io_context> m_Service;
		std::unique_ptr<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_Work;
		std::unique_ptr<boost::asio::steady_timer> m_PeerCleanupTimer, m_PeerTestTimer, m_UpdateBandwidthTimer;

		std::unique_ptr<SSU2Server> m_SSU2Server;
		std::unique_ptr<NTCP2Server> m_NTCP2Server;
		mutable std::mutex m_PeersMutex;
		std::unordered_map<i2p::data::IdentHash, std::shared_ptr<Peer>> m_Peers;
		// One ticket per active runtime ban under m_PeersMutex.
		// No ticket retains a session or an executor.
		uint64_t m_LastBanTicket = 0;
		std::unordered_map<i2p::data::IdentHash, std::shared_ptr<BanRetirement>> m_BanRetirements;
		mutable std::mutex m_ConnectedNetworksMutex;
		ConnectedNetworks m_ConnectedNetworks;
		// Created before either server starts. Stop joins the consumer
		// and both producers before releasing this run's target.
		std::shared_ptr<PeerEventTarget> m_PeerEvents;
		FloodfillCorrectionBudget m_CorrectionBudget;
		// Guarded by m_PeersMutex. Posted replies remain charged across
		// Stop until the retained io_context drains the old generation.
		size_t m_PendingNetDbReplies = 0;

		X25519KeysPairSupplier m_X25519KeysPairSupplier;

		std::atomic<uint64_t> m_TotalSentBytes, m_TotalReceivedBytes, m_TotalTransitTransmittedBytes;

		TrafficSample m_TrafficSamples[TRAFFIC_SAMPLE_COUNT];
		TrafficHistory m_History;
		util::OperationLatency m_DispatchLatency;
		TransportBudget m_InBudget, m_OutBudget;
		int m_TrafficSamplePtr;

		// Each rate is sampled independently by other threads.
		std::atomic<uint64_t> m_InBandwidth, m_OutBandwidth, m_TransitBandwidth;
		// Bandwidth during last 15 seconds
		std::atomic<uint64_t> m_InBandwidth15s, m_OutBandwidth15s, m_TransitBandwidth15s;
		// Bandwidth during last 5 minutes
		std::atomic<uint64_t> m_InBandwidth5m, m_OutBandwidth5m, m_TransitBandwidth5m;

		/* which router families to trust for first hops */
		std::vector<i2p::data::FamilyID> m_TrustedFamilies;
		mutable std::mutex m_FamilyMutex;

		/* which routers for first hop to trust */
		std::unordered_set<i2p::data::IdentHash> m_TrustedRouters;
		mutable std::mutex m_TrustedRoutersMutex;

		i2p::I2NPMessagesHandler m_LoopbackHandler;
		std::mt19937 m_Rng;
		// Tunnel selection and transport timers run on different threads.
		std::mutex m_RngMutex;
		std::mt19937::result_type NextRandom ()
		{
			std::lock_guard lock (m_RngMutex);
			return m_Rng ();
		}
		std::atomic<uint64_t> m_SelectedNTCP2 { 0 }, m_SelectedSSU2 { 0 }, m_SelectedMesh { 0 }, m_Reused { 0 },
			m_CapacityFallback { 0 }, m_Saturated { 0 };

		std::map<boost::asio::ip::address, uint64_t> m_BanList; // ip->expiration time in seconds
		mutable std::mutex m_BanListMutex;
		std::unique_ptr<boost::asio::steady_timer> m_BanListCleanupTimer;

	public:
		// for administrative views
		const NTCP2Server * GetNTCP2Server () const { return m_NTCP2Server.get (); };
		SSU2Server * GetSSU2Server () const { return m_SSU2Server.get (); };
		const decltype (m_Peers) & GetPeers () const { return m_Peers; };
	};

	extern Transports transports;

	void InitAddressFromIface ();
	void InitTransports ();
}
}

#endif
