/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TransportConnector.
 *
 * Defines the outbound transport-connect strategy used by Transports.
 * Each concrete connector owns one protocol's address selection and
 * session-start semantics. The manager compares bounded quotes on
 * admitted routes before asking one strategy to start an attempt.
 *
 */

#ifndef TRANSPORT_CONNECTOR_H__
#define TRANSPORT_CONNECTOR_H__

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "NTCP2.h"
#include "RouterInfo.h"
#include "SSU2.h"
#include "util.h"

namespace i2p
{
namespace transport
{
	/// Per-attempt observations only. No addresses, messages or
	/// sessions are retained while a connector computes its cost.
	struct TransportOffer
	{
		size_t bytes = 0, occupied = 0, limit = 0;
		bool compatible = false, direct = false, hybrid = false;
		bool proxy = false, pending = false;

		bool Full () const { return !pending && occupied >= limit; }

		/// Inspect the exact address selected for this family.
		static bool Matches (const data::RouterInfo::Address & address, data::RouterInfo::SupportedTransports type)
		{
			using RI = data::RouterInfo;
			const bool udp = type == RI::eSSU2V4 || type == RI::eSSU2V6;
			const bool v4 = type == RI::eNTCP2V4 || type == RI::eSSU2V4;
			if (v4 ? !address.IsV4 () : !address.IsV6 ()) return false;
			if (address.port < 0 || address.port > 65535) return false;
			if (udp)
				return address.IsSSU2 () && address.IsReachableSSU ()
					&& (!address.ssu->mtu || address.ssu->mtu >= data::MIN_SSU2_MTU);
			if (type != RI::eNTCP2V4 && type != RI::eNTCP2V6 && type != RI::eNTCP2V6Mesh) return false;
			return address.IsNTCP2 () && address.port && !address.host.is_unspecified ()
				&& (type == RI::eNTCP2V6Mesh ? util::net::IsYggdrasilAddress (address.host) : address.published);
		}

		/// Lower is better. The hybrid tier dominates congestion,
		/// introductions and fragmentation. A pending attempt
		/// already owns a slot and must not trigger a duplicate.
		std::optional<unsigned> Cost (bool datagram) const
		{
			if (!compatible || Full () || limit > 8192) return { };
			if (pending) return 0;
			const unsigned pressure = static_cast<unsigned> (80 * occupied / limit);
			const unsigned fragmentation = datagram && bytes > 1200 ? (bytes > 4096 ? 48U : 12U) : 0U;
			return 1U + pressure + fragmentation + (hybrid ? 0U : 512U) + (direct ? 0U : 96U) + (proxy ? 0U : 16U);
		}
	};

	/*
	 * Inputs shared by outbound transport strategies.
	 *
	 * The context pins RouterInfo and borrows both server objects. Keep it
	 * within one ConnectToPeer call so those servers remain alive.
	 */
	struct TransportConnectContext
	{
		std::shared_ptr<const i2p::data::RouterInfo> router;
		NTCP2Server * ntcp2;
		SSU2Server * ssu2;
		bool checkReserved;

		bool IsReserved (const boost::asio::ip::address & host) const
		{
			return checkReserved && i2p::util::net::IsInReservedRange (host);
		}

		std::shared_ptr<const i2p::data::RouterInfo::Address> SelectNTCP2Address (
			i2p::data::RouterInfo::SupportedTransports transport) const
		{
			return transport == i2p::data::RouterInfo::eNTCP2V6 ? router->GetPublishedNTCP2V6Address ()
																: router->GetPublishedNTCP2V4Address ();
		}

		std::shared_ptr<const i2p::data::RouterInfo::Address> SelectSSU2Address (
			i2p::data::RouterInfo::SupportedTransports transport) const
		{
			return transport == i2p::data::RouterInfo::eSSU2V6 ? router->GetSSU2V6Address ()
															   : router->GetSSU2V4Address ();
		}
	};

	/*
	 * One outbound protocol strategy.
	 *
	 * `TryConnect` returns true only when this strategy started (or
	 * observed) a connection attempt. False means "not applicable for this
	 * address" and lets Transports try the next priority entry.
	 */
	class ITransportConnector
	{
	public:
		virtual ~ITransportConnector () = default;
		/// A quote never starts work or reserves a slot.
		[[nodiscard]] virtual std::optional<unsigned> Bid (const TransportOffer & offer) const = 0;
		[[nodiscard]] virtual bool TryConnect (const TransportConnectContext & connectContext,
			i2p::data::RouterInfo::SupportedTransports transport) const = 0;
	};

	/// Retain the first bid on equal cost. The caller supplies
	/// randomized protocol order and the original attempt indices.
	class TransportChoice
	{
	public:
		void Consider (size_t index, const ITransportConnector & connector, const TransportOffer & offer)
		{
			const auto cost = connector.Bid (offer);
			if (!cost)
			{
				if (offer.compatible && offer.Full ())
				{
					m_Full = true;
					if (offer.hybrid) m_FullHybrid = true;
				}
				return;
			}
			if (m_Cost && *m_Cost <= *cost) return;
			m_Index = index;
			m_Cost = cost;
			m_Hybrid = offer.hybrid;
			m_Pending = offer.pending;
		}

		/// Do not let local saturation alone downgrade a new
		/// hybrid connection. Reuse an existing attempt first.
		std::optional<size_t> Best () const
		{
			if (m_FullHybrid && !m_Hybrid && !m_Pending) return { };
			return m_Index;
		}
		bool CapacityRefused () const { return m_Full; }
		bool Pending () const { return m_Pending; }

	private:
		std::optional<size_t> m_Index;
		std::optional<unsigned> m_Cost;
		bool m_Full = false, m_FullHybrid = false, m_Hybrid = false, m_Pending = false;
	};

	class NTCP2Connector final : public ITransportConnector
	{
	public:
		std::optional<unsigned> Bid (const TransportOffer & offer) const override
		{
			return offer.direct ? offer.Cost (false) : std::nullopt;
		}
		[[nodiscard]] bool TryConnect (const TransportConnectContext & connectContext,
			i2p::data::RouterInfo::SupportedTransports transport) const override
		{
			if (!connectContext.ntcp2) return false;
			auto address = connectContext.SelectNTCP2Address (transport);
			if (!address || connectContext.IsReserved (address->host)) return false;
			auto session = std::make_shared<NTCP2Session> (*connectContext.ntcp2, connectContext.router, address);
			if (connectContext.ntcp2->UsingProxy ())
				connectContext.ntcp2->ConnectWithProxy (session);
			else
				connectContext.ntcp2->Connect (session);
			return true;
		}
	};

	class SSU2Connector final : public ITransportConnector
	{
	public:
		std::optional<unsigned> Bid (const TransportOffer & offer) const override { return offer.Cost (true); }

		/// Endpoint reuse does not prove identity. Verify the
		/// existing attempt belongs to this router.
		static bool Pending (const TransportConnectContext & connection, const data::RouterInfo::Address & address)
		{
			if (!connection.ssu2 || !connection.router || address.host.is_unspecified ()
				|| address.port <= 0 || address.port > UINT16_MAX)
				return false;
			const auto session = connection.ssu2->FindPendingOutgoingSession (
				boost::asio::ip::udp::endpoint (address.host, static_cast<uint16_t> (address.port)));
			const auto identity = session ? session->GetRemoteIdentity () : nullptr;
			return identity && identity->GetIdentHash () == connection.router->GetIdentHash ();
		}
		[[nodiscard]] bool TryConnect (const TransportConnectContext & connectContext,
			i2p::data::RouterInfo::SupportedTransports transport) const override
		{
			if (!connectContext.ssu2) return false;
			auto address = connectContext.SelectSSU2Address (transport);
			if (!address || connectContext.IsReserved (address->host) || !address->IsReachableSSU ()) return false;
			if (connectContext.ssu2->CreateSession (connectContext.router, address)) return true;
			// CreateSession() also returns false when a session to the same
			// endpoint is already pending. Do not fall through to another
			// transport in that case: Java keeps one establishment state per
			// peer, and a second concurrent NTCP2 attempt would create a
			// duplicate connection to the same router.
			return Pending (connectContext, *address);
		}
	};

	class YggdrasilNTCP2Connector final : public ITransportConnector
	{
	public:
		std::optional<unsigned> Bid (const TransportOffer & offer) const override
		{
			return offer.direct && !offer.proxy ? offer.Cost (false) : std::nullopt;
		}
		[[nodiscard]] bool TryConnect (const TransportConnectContext & connectContext,
			i2p::data::RouterInfo::SupportedTransports /* transport */) const override
		{
			if (!connectContext.ntcp2 || connectContext.ntcp2->UsingProxy ()) return false;
			auto address = connectContext.router->GetYggdrasilAddress ();
			if (!address) return false;
			auto session = std::make_shared<NTCP2Session> (*connectContext.ntcp2, connectContext.router, address);
			connectContext.ntcp2->Connect (session);
			return true;
		}
	};

	[[nodiscard]] inline const ITransportConnector * FindTransportConnector (uint32_t transport)
	{
		static const NTCP2Connector ntcp2;
		static const SSU2Connector ssu2;
		static const YggdrasilNTCP2Connector yggdrasil;
		switch (transport)
		{
		case static_cast<uint32_t> (i2p::data::RouterInfo::eNTCP2V4):
		case static_cast<uint32_t> (i2p::data::RouterInfo::eNTCP2V6): return &ntcp2;
		case static_cast<uint32_t> (i2p::data::RouterInfo::eSSU2V4):
		case static_cast<uint32_t> (i2p::data::RouterInfo::eSSU2V6): return &ssu2;
		case static_cast<uint32_t> (i2p::data::RouterInfo::eNTCP2V6Mesh): return &yggdrasil;
		default: return nullptr;
		}
	}
} // transport
} // i2p

#endif
