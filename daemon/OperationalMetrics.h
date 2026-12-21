/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Closed, non-identifying metrics shared by the local status adapters.
 */
#ifndef OPENI2PD_OPERATIONAL_METRICS_H
#define OPENI2PD_OPERATIONAL_METRICS_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include "ClientContext.h"
#include "Datagram.h"
#include "I2CP.h"
#include "Log.h"
#include "NetDb.hpp"
#include "NTCP2.h"
#include "SAM.h"
#include "HTTPProxy.h"
#include "Blocklist.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "ProgressMonitor.h"
#include "Profiling.h"
#include "MemoryPressure.h"
#include "HybridStatus.h"
#include "DiversitySample.h"
#include "Timestamp.h"
#include <chrono>
#include <algorithm>
#include "Config.h"
#include "RouterContext.h"
#include "RouterEvents.h"
#include "UPnP.h"
#include "PostQuantum.h"
#include <cstring>
#include <mutex>

namespace i2p::util
{
	/// Wire order is stable. No dynamic labels or peer operands.
	struct OperationalMetrics
	{
		static constexpr std::array names { "netDb", "tunnels", "build", "log" };
		std::array<std::optional<QueueHealth>, 4> queues;
		std::array<std::string, 11> counters;
		std::string hybrid;
		ClockDiagnostics clock {};
		std::array<unsigned, 2> mtu {};

		/// Sample public prefixes and exploratory hops only. Discard
		/// keys on return. A contended or over-budget pass is unknown.
		static DiversityWindows::Snapshot Concentration (uint64_t generation)
		{
			using Clock = std::chrono::steady_clock;
			static std::mutex guard;
			static DiversityWindows windows;
			std::unique_lock lock (guard, std::try_to_lock);
			if (!lock) return {};
			const auto now = Clock::now ();
			if (!windows.Begin (generation, now)) return windows.Read ();
			const auto deadline = now + std::chrono::milliseconds (25);
			DiversitySample<int> families;
			DiversitySample<std::array<unsigned char, 3>> v4;
			DiversitySample<std::array<unsigned char, 6>> v6;
			DiversitySample<i2p::data::IdentHash> hops;
			for (const auto & ri : i2p::data::netdb.GetRouterInfosSnapshot (1024))
			{
				if (Clock::now () >= deadline) return {};
				if (const auto family = ri->VerifiedFamily ()) families.Observe (family);
				auto a = ri->GetPublishedNTCP2V4Address ();
				if (!a) a = ri->GetSSU2V4Address ();
				if (a && a->published && a->host.is_v4 () && !a->host.is_unspecified ())
				{
					const auto b = a->host.to_v4 ().to_bytes ();
					v4.Observe ({ b[0], b[1], b[2] });
				}
				a = ri->GetPublishedNTCP2V6Address ();
				if (!a) a = ri->GetSSU2V6Address ();
				if (a && a->published && a->host.is_v6 () && !a->host.is_unspecified ())
				{
					const auto b = a->host.to_v6 ().to_bytes ();
					v6.Observe ({ b[0], b[1], b[2], b[3], b[4], b[5] });
				}
			}
			if (auto pool = i2p::tunnel::tunnels.GetExploratoryPool ())
			{
				auto sample = [&] (const auto & paths)
				{
					for (const auto & path : paths)
					{
						if (Clock::now () >= deadline) return;
						if (path && path->IsEstablished ())
							for (const auto & peer : path->GetPeers ())
								if (peer) hops.Observe (peer->GetIdentHash ());
					}
				};
				sample (pool->GetInboundTunnelsList ());
				sample (pool->GetOutboundTunnelsList ());
			}
			if (Clock::now () >= deadline) return {};
			windows.Observe ({ families.Decile (), v4.Decile (), v6.Decile (), hops.Decile () });
			return windows.Read ();
		}

		/// Cache only the local signed public record. Provider availability
		/// comes from the same once-only probes used for publication.
		static std::string HybridSummary (std::array<unsigned, 2> & output)
		{
			using RI = i2p::data::RouterInfo;
			static std::mutex mutex;
			static std::shared_ptr<RI::Buffer> previous;
			static std::string summary;
			static std::array<unsigned, 2> cachedMtu {};
			const auto buffer = i2p::context.CopyRouterInfoBuffer ();
			if (!buffer || !buffer->GetBufferLen ()) return {};
			std::lock_guard lock (mutex);
			if (previous && previous->GetBufferLen () == buffer->GetBufferLen ()
				&& !std::memcmp (buffer->data (), previous->data (), buffer->GetBufferLen ()))
			{
				output = cachedMtu;
				return summary;
			}
			const RI info (buffer->data (), buffer->GetBufferLen ());
			if (info.IsUnreachable () || !info.GetAddresses ()) return {};
			int tcp = 2, udp = 2;
			i2p::config::GetOption ("ntcp2.version", tcp);
			i2p::config::GetOption ("ssu2.version", udp);
			std::string result;
			const std::array addresses { info.GetNTCP2V4Address (), info.GetNTCP2V6Address (),
				info.GetSSU2V4Address (), info.GetSSU2V6Address () };
			for (size_t i = 0; i < addresses.size (); ++i)
			{
				const auto & a = addresses[i];
				const int mtu = a && a->ssu ? a->ssu->mtu : 0;
				if (i >= 2) output[i - 2] = static_cast<unsigned> (mtu);
				unsigned advertised = 0;
				if (a && i >= 2) advertised = a->pqVersions;
				else if (a && a->v >= 3 && a->v <= 5) advertised = 1U << a->v;
				for (int v = 3; v <= 5; ++v)
				{
#if OPENSSL_PQ
					const bool available = i2p::crypto::CanPublishPQ (v);
#else
					const bool available = false;
#endif
					result += HybridStatus (v, OPENSSL_PQ != 0, available, i >= 2 ? udp : tcp,
						i >= 2, i % 2 != 0, mtu, static_cast<bool> (a), advertised);
				}
			}
			summary = result;
			cachedMtu = output;
			previous = buffer;
			return result;
		}

		/// Scalar groups use a fixed number of decimal fields.
		template <typename... Values> static std::string Row (Values... values)
		{
			std::string result;
			((result += (result.empty () ? "" : "/") + std::to_string (values)), ...);
			return result;
		}

		/// Take only during an admitted daemon status request.
		/// Every local lock is released before encoding a snapshot.
		static OperationalMetrics Read ()
		{
			const auto & tunnels = i2p::tunnel::tunnels;
			const auto & db = i2p::data::netdb;
			OperationalMetrics data {};
			data.hybrid = HybridSummary (data.mtu);
			data.clock = SnapshotClockDiagnostics (GetClockStatus (), GetMonotonicMilliseconds ());
			data.queues = { db.GetQueueHealth (), tunnels.GetQueueHealth (),
				tunnels.GetBuildQueueHealth (), i2p::log::Logger ().GetQueueHealth () };
			if (auto server = i2p::transport::transports.GetNTCP2Server ())
			{
				const auto usage = server->GetSessionUsage ();
				data.counters[0] = Row (usage.occupied, usage.limit, usage.refused, usage.idleSeconds,
					usage.idleSeconds + i2p::transport::NTCP2_IDLE_JITTER, usage.idleExpirations);
			}
			const auto builds = tunnels.GetBuildStatus ();
			const auto pool = tunnels.GetExploratoryPool ();
			data.counters[1] = Row (builds.pending, builds.limit, builds.lagMs, builds.deferred,
				pool ? pool->GetDiversityRejections () : 0);
			const auto * bridge = i2p::client::context.GetSAMBridge ();
			const auto rules = i2p::data::GetOperatorBlocklistStats ();
			data.counters[2] = Row (static_cast<unsigned> (db.GetBootstrapPhase ()), db.IsAutomaticFloodfill (),
				static_cast<unsigned> (db.GetFloodfillHealth ()), i2p::proxy::HTTPProxy::AccountCount (),
				bridge ? bridge->AccountCount () : 0, bridge ? bridge->AccountRevision () : 0,
				rules.ipv4Ranges + rules.ipv6Addresses + rules.routerHashes);
			auto access = [] (const auto * service)
			{
				if (!service) return std::string {};
				return Row (service->RequiresAuthentication (), service->RequiresTLS (),
					service->IsCertificateCurrent (), service->GetAuthenticationFailures ());
			};
			data.counters[3] = access (i2p::client::context.GetSAMBridge ());
			data.counters[4] = access (i2p::client::context.GetI2CPServer ());
			data.counters[5] = Row (i2p::client::SAM_DATAGRAM_SEND_MAX_SIZE,
				i2p::client::SAM_RAW_SEND_MAX_SIZE, i2p::datagram::GetDatagramOptionRejections ());
			const auto & transports = i2p::transport::transports;
			data.counters[6] = Row (transports.PeerTestExhausted (true), transports.PeerTestExhausted (false));
			const auto time = i2p::util::GetMonotonicSeconds ();
			auto & versions = i2p::transport::RecentVersions ();
			data.counters[7] = Row (versions.Recent (false, false, time), versions.Recent (false, true, time),
				versions.Recent (true, false, time), versions.Recent (true, true, time));
			const auto bids = transports.GetSelectionStats ();
			data.counters[8] = Row (bids.ntcp2, bids.ssu2, bids.mesh, bids.reused, bids.capacityFallback, bids.saturated);
			auto window = [] (const auto & stats)
			{
				return Row (stats.meanMs, stats.samples, stats.limit, static_cast<unsigned> (stats.reason));
			};
			data.counters[9] = window (builds.clientWindow);
			data.counters[10] = window (builds.exploratoryWindow);
			return data;
		}

		/// Emit one bounded row per queue. Missing rows indicate
		/// contention and must never be shown as idle or stalled.
		template <typename Sink> void Publish (Sink sink) const
		{
			unsigned stalled = 0;
			for (size_t i = 0; i < queues.size (); ++i)
			{
				if (!queues[i]) continue;
				const auto & q = *queues[i];
				if (q.stalled ()) stalled |= 1U << i;
				sink ("queue." + std::to_string (i), Row (q.depth, q.limit, q.peak, q.rejected,
					q.oldest.count (), q.lastWait.count (), q.sinceProgress.count (), q.completed));
			}
			sink ("queue.stalled", std::to_string (stalled));
			const auto decisions = i2p::data::SelectionDecisions::Read ();
			for (size_t i = 0; i < decisions.size (); ++i)
			{
				const auto & d = decisions[i];
				sink ("selection." + std::to_string (i), Row (d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]));
			}
			auto latency = [] (const OperationLatency::Snapshot & value)
			{
				return Row (value.wait.count, value.wait.p50, value.wait.p95,
					value.run.count, value.run.p50, value.run.p95);
			};
			sink ("latency.0", latency (i2p::transport::transports.GetDispatchLatency ()));
			sink ("latency.1", latency (i2p::context.GetPersistenceLatency ()));
			bool delegated = false;
			i2p::config::GetOption ("privsep.network", delegated);
			const auto * server = i2p::transport::transports.GetSSU2Server ();
			if (server)
			{
				const auto closed = server->GetCloseStats ();
				sink ("ssu2.closed", Row (closed.retained, closed.replied, closed.confirmed,
					closed.refused, closed.expired));
			}
			const bool bound4 = server && server->GetPort (true);
			const bool bound6 = server && server->GetPort (false);
			const bool bound = delegated && (bound4 || bound6);
			sink ("network.udp", std::to_string (delegated ? (bound ? 1 : 2) : 0));
			bool delegatedTCP = false;
			i2p::config::GetOption ("privsep.ntcp2", delegatedTCP);
			const auto * tcpServer = i2p::transport::transports.GetNTCP2Server ();
			sink ("network.tcp", std::to_string (delegatedTCP ? (tcpServer && tcpServer->HasStreamWorker () ? 1 : 2) : 0));
			const auto observation = i2p::transport::mappingObservation.load ();
			const auto stamp = observation >> 3;
			const auto now = i2p::transport::MappingSeconds ();
			const auto age = stamp && stamp <= now ? now - stamp : 0;
			const auto & transports = i2p::transport::transports;
			bool configured = false;
			i2p::config::GetOption ("upnp.enabled", configured);
			using Evidence = i2p::transport::ConnectivityEvidence;
			const auto mapping = Evidence::RecentMapping (configured && stamp && stamp <= now, observation & 7U, age);
			const bool online = transports.IsOnline ();
			const bool restricted = transports.RoutesRestricted () || i2p::context.IsLimitedConnectivity ()
				|| (server && server->UsesProxy ());
			const Evidence::Link v4 { i2p::context.SupportsV4 (), online, restricted, bound4,
				i2p::context.GetTesting (), transports.PeerTestAge (true), i2p::context.GetStatus (),
				i2p::context.GetError (), mapping };
			const Evidence::Link v6 { i2p::context.SupportsV6 (), online, restricted, bound6,
				i2p::context.GetTestingV6 (), transports.PeerTestAge (false), i2p::context.GetStatusV6 (),
				i2p::context.GetErrorV6 (), Evidence::Mapping::Unknown };
			sink ("reachability", Row (configured, observation & 7U, age,
				v4.status, v4.error, v4.testing, v4.attemptAge, mtu[0],
				v6.status, v6.error, v6.testing, v6.attemptAge, mtu[1]));
			const auto & evidence = transports.Connectivity ();
			sink ("connectivity", Row (static_cast<unsigned> (evidence.Explain (true, v4)),
				static_cast<unsigned> (evidence.Explain (false, v6))));
			sink ("memory.pressure", std::to_string (static_cast<unsigned> (RouterMemoryPressure ().Current ())));
			sink ("hybrid", hybrid);
			sink ("clock.synchronized", clock.synchronized ? "1" : "0");
			sink ("clock.applied_ms", std::to_string (clock.appliedMs));
			sink ("clock.target_ms", std::to_string (clock.targetMs));
			sink ("clock.consensus", clock.consensus ? "1" : "0");
			sink ("clock.consensus_age_s", std::to_string (clock.consensusAgeSeconds));
			const auto events = Events ().Read ();
			sink ("events", events.Encode ());
			sink ("events.cursor", std::to_string (events.cursor));
			sink ("events.generation", std::to_string (events.generation));
			sink ("events.lost", std::to_string (events.cursor > events.rows.size ()
				? events.cursor - events.rows.size () : 0));
			const auto [shares, trend] = Concentration (events.generation);
			sink ("diversity.trend", Row (trend[0], trend[1], trend[2], trend[3], trend[4], trend[5]));
			sink ("diversity", Row (shares[0], shares[1], shares[2], shares[3]));
			sink ("diversity.warning", std::ranges::max (shares) > 5 ? std::string ("1") : std::string ("0"));
			const unsigned flags = progressFlags.load (std::memory_order_acquire);
			sink ("progress.sequence", std::to_string (progressSequence.load (std::memory_order_acquire)));
			sink ("progress.late", std::to_string (flags & 127U));
			sink ("progress.stalled", std::to_string ((flags >> 8) & 127U));
			sink ("progress.unavailable", std::to_string ((flags >> 16) & 127U));
			for (size_t i = 0; i < counters.size (); ++i)
				if (!counters[i].empty ()) sink ("metric." + std::to_string (i), counters[i]);
		}
	};
}
#endif
