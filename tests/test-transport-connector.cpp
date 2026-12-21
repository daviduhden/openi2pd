/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test transport connector strategy.
 *
 * Exercises strategy selection, local capacity refusal and endpoint
 * eligibility without opening a socket or starting a connection.
 */

#include <cassert>
#include <memory>
#include <type_traits>

#include <boost/asio/ip/address.hpp>

#include "TransportConnector.h"

namespace
{
using i2p::data::RouterInfo;

void TestEligibility ()
{
	using i2p::transport::TransportOffer;
	RouterInfo::Address endpoint;
	endpoint.transportStyle = RouterInfo::eTransportNTCP2;
	endpoint.host = boost::asio::ip::make_address ("2001:db8::8");
	endpoint.port = 12345;
	endpoint.published = true;
	assert (TransportOffer::Matches (endpoint, RouterInfo::eNTCP2V6));
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eNTCP2V4));
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eNTCP2V6Mesh));
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eSSU2V6));
	endpoint.transportStyle = RouterInfo::eTransportSSU2;
	endpoint.ssu = std::make_unique<RouterInfo::SSUExt> ();
	endpoint.ssu->mtu = i2p::data::MIN_SSU2_MTU;
	assert (TransportOffer::Matches (endpoint, RouterInfo::eSSU2V6));
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eSSU2V4));
	--endpoint.ssu->mtu;
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eSSU2V6));
	endpoint.ssu->mtu = 0;
	endpoint.port = 65536;
	assert (!TransportOffer::Matches (endpoint, RouterInfo::eSSU2V6));
}

void TestBids ()
{
	using namespace i2p::transport;
	NTCP2Connector tcp;
	SSU2Connector udp;
	YggdrasilNTCP2Connector mesh;
	TransportOffer stream, datagram;
	assert (!tcp.Bid (stream) && !udp.Bid (datagram));
	stream.compatible = true;
	stream.limit = 100;
	stream.direct = true;
	stream.bytes = 256;
	datagram = stream;
	assert (tcp.Bid (stream) && tcp.Bid (stream) == udp.Bid (datagram));
	// Equal bids retain the pre-randomized protocol priority.
	TransportChoice tie;
	tie.Consider (3, udp, datagram);
	tie.Consider (4, tcp, stream);
	assert (tie.Best () == 3);
	datagram.bytes = stream.bytes = 8192;
	TransportChoice large;
	large.Consider (3, udp, datagram);
	large.Consider (4, tcp, stream);
	assert (large.Best () == 4);
	stream.occupied = 95;
	TransportChoice congested;
	congested.Consider (4, tcp, stream);
	congested.Consider (3, udp, datagram);
	assert (congested.Best () == 3);
	stream.proxy = true;
	assert (tcp.Bid (stream) && !mesh.Bid (stream));
	stream.occupied = stream.limit;
	TransportChoice fallback;
	fallback.Consider (4, tcp, stream);
	fallback.Consider (3, udp, datagram);
	assert (fallback.CapacityRefused () && fallback.Best () == 3);
	stream.hybrid = true;
	TransportChoice hybrid;
	hybrid.Consider (3, udp, datagram);
	hybrid.Consider (4, tcp, stream);
	assert (!hybrid.Best ());
	datagram.hybrid = true;
	hybrid.Consider (5, udp, datagram);
	assert (hybrid.Best () == 5);
	SSU2Capacity slots;
	slots.Configure (1);
	{
		SSU2Capacity::Slot slot;
		assert (slots.Admit (slot, true));
		auto usage = slots.GetUsage ();
		datagram.occupied = usage.occupied;
		datagram.limit = usage.limit;
		assert (!udp.Bid (datagram));
		datagram.pending = true;
		TransportChoice reuse;
		stream.occupied = 0;
		reuse.Consider (4, tcp, stream);
		reuse.Consider (3, udp, datagram);
		assert (reuse.Best () == 3 && reuse.Pending ());
		datagram.compatible = false;
		assert (!udp.Bid (datagram));
	}
	assert (!slots.GetUsage ().occupied);
}
}

int main ()
{
	static_assert (std::is_abstract_v<i2p::transport::ITransportConnector>);
	TestEligibility ();
	TestBids ();

	const auto * ntcp2v4 = i2p::transport::FindTransportConnector (RouterInfo::eNTCP2V4);
	const auto * ntcp2v6 = i2p::transport::FindTransportConnector (RouterInfo::eNTCP2V6);
	const auto * ssu2v4 = i2p::transport::FindTransportConnector (RouterInfo::eSSU2V4);
	const auto * ssu2v6 = i2p::transport::FindTransportConnector (RouterInfo::eSSU2V6);
	const auto * mesh = i2p::transport::FindTransportConnector (RouterInfo::eNTCP2V6Mesh);

	assert (ntcp2v4 != nullptr);
	assert (ntcp2v4 == ntcp2v6);
	assert (ssu2v4 != nullptr);
	assert (ssu2v4 == ssu2v6);
	assert (mesh != nullptr);
	assert (mesh != ntcp2v4);
	assert (i2p::transport::FindTransportConnector (0x7fffU) == nullptr);

	i2p::transport::TransportConnectContext context { nullptr, nullptr, nullptr, false };
	assert (!context.IsReserved (boost::asio::ip::make_address ("127.0.0.1")));
	assert (!ntcp2v4->TryConnect (context, RouterInfo::eNTCP2V4));
	assert (!ssu2v6->TryConnect (context, RouterInfo::eSSU2V6));
	assert (!mesh->TryConnect (context, RouterInfo::eNTCP2V6Mesh));

	i2p::transport::TransportConnectContext checked { nullptr, nullptr, nullptr, true };
	assert (checked.IsReserved (boost::asio::ip::make_address ("127.0.0.1")));

	return 0;
}
