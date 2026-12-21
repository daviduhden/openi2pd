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
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "ProgressMonitor.h"
#include "MemoryPressure.h"
#include "HybridStatus.h"
#include "Config.h"
#include "RouterContext.h"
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
		std::array<std::string, 6> counters;
		std::string hybrid;

		/// Cache only the local signed public record. Provider availability
		/// comes from the same once-only probes used for publication.
		static std::string HybridSummary ()
		{
			using RI = i2p::data::RouterInfo;
			static std::mutex mutex;
			static std::shared_ptr<RI::Buffer> previous;
			static std::string summary;
			const auto buffer = i2p::context.CopyRouterInfoBuffer ();
			if (!buffer || !buffer->GetBufferLen ()) return {};
			std::lock_guard lock (mutex);
			if (previous && previous->GetBufferLen () == buffer->GetBufferLen ()
				&& !std::memcmp (buffer->data (), previous->data (), buffer->GetBufferLen ())) return summary;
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
			data.hybrid = HybridSummary ();
			data.queues = { db.GetQueueHealth (), tunnels.GetQueueHealth (),
				tunnels.GetBuildQueueHealth (), i2p::log::Logger ().GetQueueHealth () };
			if (auto server = i2p::transport::transports.GetNTCP2Server ())
			{
				const auto usage = server->GetSessionUsage ();
				data.counters[0] = Row (usage.occupied, usage.limit, usage.refused);
			}
			const auto builds = tunnels.GetBuildStatus ();
			const auto pool = tunnels.GetExploratoryPool ();
			data.counters[1] = Row (builds.pending, builds.limit, builds.lagMs, builds.deferred,
				pool ? pool->GetDiversityRejections () : 0);
			data.counters[2] = Row (static_cast<unsigned> (db.GetBootstrapPhase ()), db.IsAutomaticFloodfill ());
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
			bool delegated = false;
			i2p::config::GetOption ("privsep.network", delegated);
			const auto * server = i2p::transport::transports.GetSSU2Server ();
			const bool bound = delegated && server && (server->GetPort (true) || server->GetPort (false));
			sink ("network.udp", std::to_string (delegated ? (bound ? 1 : 2) : 0));
			sink ("memory.pressure", std::to_string (static_cast<unsigned> (RouterMemoryPressure ().Current ())));
			sink ("hybrid", hybrid);
			const unsigned flags = progressFlags.load (std::memory_order_acquire);
			sink ("progress.late", std::to_string (flags & 127U));
			sink ("progress.stalled", std::to_string ((flags >> 8) & 127U));
			sink ("progress.unavailable", std::to_string ((flags >> 16) & 127U));
			for (size_t i = 0; i < counters.size (); ++i)
				if (!counters[i].empty ()) sink ("metric." + std::to_string (i), counters[i]);
		}
	};
}
#endif
