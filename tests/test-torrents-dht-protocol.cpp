/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: torrents DHT protocol regressions.
 *
 * Pins the side-effect free KRPC frame decoder, the bounded
 * issued-token store with its per-node quota, the compact node/peer
 * decoders, the per-peer routing cap, the anonymous raw-frame budget,
 * the port-safety helpers, the flat state-record validation and the
 * bounded tracker-to-DHT peer admission filter. The restart regression
 * drives a real queued state save with in-memory persistence; no socket
 * or live peer is involved.
 */

#include <array>
#include <atomic>
#include <future>
#include <thread>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Destination.h"
#include "Gzip.h"
#include "I2PEndian.h"
#include "TorrentsDHT.h"
#include "TorrentsTunnel.h"

#ifndef NO_TORRENTS

namespace i2p::torrents
{
// Stage pending requests without a peer and drive real callbacks.
// Persistence still uses the production queue and revocation gate.
struct DHTLifecycleTestAccess
{
	static void PrivateTransition (TorrentsDHT & dht, const DHTIncomingToken & token, const Torrent::InfoHash & other)
	{
		auto source = std::make_shared<Torrent> (token.infoHash);
		auto request = std::make_shared<RequestInfo> (source, 1);
		auto unrelated = std::make_shared<RequestInfo> (std::make_shared<Torrent> (other), 1);
		auto swarm = std::make_shared<DHTTorrent> ();
		assert (swarm->AddLocalPeer (token.peer, source));
		dht.m_Torrents.emplace (token.infoHash, swarm);
		assert (dht.m_IncomingTokens.Issue (token) == DHTTokenStore::Admission::Issued);
		using Row = TorrentsDHT::PendingQuery;
		dht.m_Queries.emplace (1, Row { token.peer, token.port, eKRPCQueryGetPeers, request, 1 });
		dht.m_Queries.emplace (2, Row { token.peer, token.port, eKRPCQueryAnnouncePeer, request, 1 });
		dht.m_Queries.emplace (3, Row { token.peer, token.port, eKRPCQueryGetPeers, unrelated, 1 });
		assert (dht.m_Queries.size () == 3 && dht.GetNumTorrents () == 1 && dht.GetNumIncomingTokens () == 1);
		dht.MarkPrivate (token.infoHash);
		assert (!dht.GetNumTorrents () && !dht.GetNumIncomingTokens ());
		assert (dht.m_Queries.size () == 1 && dht.m_Queries.at (3).request == unrelated);
		assert (dht.IsLocallyPrivate (token.infoHash) && !dht.IsLocallyPrivate (other));
		dht.Forget (other);
		assert (dht.m_Queries.empty ());
	}
	static void QueueSave (TorrentsDHT & dht)
	{
		std::lock_guard admission (dht.m_ServiceState->ownerMutex);
		dht.HandleDHTStateSaveTimer (boost::system::error_code { });
	}
	static void AddRuntimeState (TorrentsDHT & dht, const DHTIncomingToken & token)
	{
		auto source = std::make_shared<Torrent> (token.infoHash);
		auto request = std::make_shared<RequestInfo> (source, 1);
		auto swarm = std::make_shared<DHTTorrent> ();
		assert (swarm->AddPeer (token.peer, false));
		dht.m_Torrents.emplace (token.infoHash, swarm);
		assert (dht.m_IncomingTokens.Issue (token) == DHTTokenStore::Admission::Issued);
		using Row = TorrentsDHT::PendingQuery;
		assert (dht.m_Queries.emplace (7, Row { token.peer, token.port, eKRPCQueryGetPeers, request, 1 }).second);
		dht.m_FailedPeers.emplace (token.peer, 1);
		dht.m_HeardFrom.emplace (token.nodeID, 1);
	}
	static size_t PendingQueries (const TorrentsDHT & dht) { return dht.m_Queries.size (); }
	using Action = std::function<void (TorrentsDHT &, const boost::system::error_code &)>;
	using Callback = std::function<void (const boost::system::error_code &)>;
	static Callback Timer (TorrentsDHT & dht, DHTTimerSlot slot, Action action)
	{
		std::lock_guard admission (dht.m_ServiceState->ownerMutex);
		return dht.MakeTimerCallbackLocked (slot, std::move (action));
	}
	static std::shared_ptr<DHTServiceState> State (const TorrentsDHT & dht) { return dht.m_ServiceState; }
	static void SetupRouting (TorrentsDHT & dht)
	{
		dht.m_NodeID.fill (0x5a);
		dht.m_Port = 1234;
		dht.m_RoutingTable = std::make_unique<RoutingTable> (dht.m_NodeID);
	}
	static void ValuesResponse (TorrentsDHT & dht, std::shared_ptr<RequestInfo> info,
		const std::vector<std::string_view> & values, std::optional<GetPeersToken> token)
	{
		dht.HandleGetPeersResponsePeersAndAnnounce (info, values, token, i2p::data::IdentHash { }, 0);
	}
	static size_t CountQueries (const TorrentsDHT & dht, KRPCQuery query)
	{
		size_t count = 0;
		for (const auto & entry : dht.m_Queries)
			if (entry.second.query == query) ++count;
		return count;
	}
	static size_t RawFrameCount (const TorrentsDHT & dht) { return dht.m_RawFrameLimiter.GetCount (); }
	static std::shared_ptr<DHTTorrent> Swarm (const TorrentsDHT & dht, const Torrent::InfoHash & infoHash)
	{
		auto it = dht.m_Torrents.find (infoHash);
		return it == dht.m_Torrents.end () ? nullptr : it->second;
	}
	static bool HasSwarm (const TorrentsDHT & dht, const Torrent::InfoHash & infoHash)
	{
		return dht.m_Torrents.contains (infoHash);
	}
	static void ExpireSwarm (TorrentsDHT & dht, const Torrent::InfoHash & infoHash, uint64_t ts)
	{
		auto it = dht.m_Torrents.find (infoHash);
		if (it != dht.m_Torrents.end () && it->second->CleanUp (ts)) dht.m_Torrents.erase (it);
	}
	static void InsertSwarm (TorrentsDHT & dht, const Torrent::InfoHash & infoHash,
		const std::shared_ptr<DHTTorrent> & swarm)
	{
		dht.m_Torrents[infoHash] = swarm;
	}
	static bool CanPublish (const TorrentsDHT & dht, const std::shared_ptr<Torrent> & torrent)
	{
		return dht.CanPublish (torrent);
	}
};

struct DHTTorrentTestAccess
{
	static bool AddAt (DHTTorrent & swarm, const i2p::data::IdentHash & peer, uint64_t ts, bool seed = false,
		bool local = false)
	{
		return swarm.AddPeerAt (peer, seed, local, ts);
	}
	static size_t Size (const DHTTorrent & swarm) { return swarm.m_Peers.size (); }
	static bool Contains (const DHTTorrent & swarm, const i2p::data::IdentHash & peer)
	{
		return swarm.m_Peers.contains (peer);
	}
	static bool IsLocal (const DHTTorrent & swarm, const i2p::data::IdentHash & peer)
	{
		auto it = swarm.m_Peers.find (peer);
		return it != swarm.m_Peers.end () && it->second.local;
	}
	static void ForceLocalSeed (DHTTorrent & swarm, const i2p::data::IdentHash & peer,
		const std::shared_ptr<Torrent> & owner, uint64_t ts)
	{
		swarm.m_Peers.clear ();
		swarm.m_Peers.emplace (peer, DHTTorrent::Peer { ts, true, true });
		swarm.m_Local = DHTTorrent::Local { peer, owner, owner->SwarmEpoch () };
	}
};

struct TorrentAdmissionTestAccess
{
	static void Register (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_Torrents.emplace (torrent->GetInfoHash (), torrent);
	}
	static void RawDatagram (
		TorrentsTunnel & tunnel, uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * data, size_t len)
	{
		tunnel.HandleRecvFromI2PRaw (protocol, fromPort, toPort, data, len, tunnel.m_TransferGeneration.load ());
	}
	static uint16_t RegisterRawReceiver (
		TorrentsTunnel & tunnel, const std::shared_ptr<i2p::datagram::DatagramDestination> & destination)
	{
		tunnel.RegisterRawDatagramReceiver (destination);
		return tunnel.m_TrackerReplyPort;
	}
	static void TrackerFrames (TorrentsTunnel & tunnel, const i2p::data::IdentHash & peer)
	{
		const auto port = tunnel.m_TrackerReplyPort;
		auto endpoint = tunnel.TrackerDatagrams (port);
		assert (endpoint);
		auto session = endpoint->GetSession (peer);
		assert (session);
		size_t frames = 0;
		session->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg)
			{
				assert (msg.GetPayloadLength () >= 14);
				const auto * header = msg.GetPayload () + 4;
				assert (bufbe16toh (header + 4) == port && bufbe16toh (header + 6) == 6969);
				assert (header[9] == (!frames ? i2p::client::PROTOCOL_TYPE_DATAGRAM2
					: i2p::client::PROTOCOL_TYPE_DATAGRAM3));
				++frames;
			});
		TorrentsTunnel::DatagramTrackerRequest request;
		request.destination = peer;
		request.toPort = 6969;
		request.fromPort = port + 1;
		request.connect = true;
		request.payload.assign (16, 1);
		request.deadline = i2p::util::GetMonotonicMilliseconds () + 60000;
		assert (!tunnel.SendDatagramTrackerTransaction (request));
		request.fromPort = port;
		assert (tunnel.SendDatagramTrackerTransaction (request));
		std::weak_ptr<std::atomic<bool>> attempt = request.cancellation;
		assert (!attempt.expired ());
		request.connect = false;
		request.payload.assign (98, 2);
		assert (tunnel.SendDatagramTrackerTransaction (request));
		assert (attempt.expired () && frames == 2);
		request.deadline = i2p::util::GetMonotonicMilliseconds ();
		assert (!tunnel.SendDatagramTrackerTransaction (request) && frames == 2);
		session->SetSendObserverForTesting ({ });
	}
	static bool AdmitRawTracker (TorrentsTunnel & tunnel, uint32_t id, size_t trackerID, uint16_t fromPort)
	{
		return tunnel.AdmitDatagramRequest (id, trackerID, fromPort, nullptr, true);
	}
	static size_t PendingRawTrackerTransactions (const TorrentsTunnel & tunnel)
	{
		return tunnel.m_DatagramTrackerTransactions.size ();
	}
};
}

namespace
{
using namespace i2p::torrents;

std::string_view AsView (const void * data, size_t len)
{
	return std::string_view (reinterpret_cast<const char *> (data), len);
}

std::string_view AsView (const NodeID & id)
{
	return AsView (id.data (), id.size ());
}
std::string_view AsView (const Torrent::InfoHash & hash)
{
	return AsView (hash.data (), hash.size ());
}
std::string_view AsView (const i2p::data::IdentHash & ident)
{
	return AsView (ident.data (), ident.len);
}

i2p::data::IdentHash MakePeer (uint8_t salt)
{
	i2p::data::IdentHash peer;
	std::memset (peer (), salt, peer.len);
	return peer;
}

// Only the first six node-ID bytes are bound to the peer and port, so a
// distinct tail is what makes a second entry look like another node.
NodeID MakeNodeID (const i2p::data::IdentHash & peer, uint16_t port, uint8_t salt)
{
	NodeID id { };
	std::memcpy (id.data (), peer (), 6);
	id[4] ^= static_cast<uint8_t> (port >> 8);
	id[5] ^= static_cast<uint8_t> (port & 0xFF);
	std::memset (id.data () + 6, salt, id.size () - 6);
	return id;
}

Torrent::InfoHash MakeInfoHash (uint8_t salt)
{
	Torrent::InfoHash hash { };
	std::memset (hash.data (), salt, hash.size ());
	return hash;
}

// Deterministic and unique per (fill, node, port). The wire token
// itself
// stays opaque eight-byte material.
DHTIncomingToken MakeToken (uint8_t fill, const NodeID & nodeID, const i2p::data::IdentHash & peer,
	const Torrent::InfoHash & infoHash, uint16_t port, uint64_t issued)
{
	const std::array<uint8_t, 8> raw { fill, nodeID[0], nodeID[6], nodeID[7], static_cast<uint8_t> (port >> 8),
		static_cast<uint8_t> (port), infoHash[0], peer.data ()[0] };
	DHTIncomingToken entry;
	entry.token.assign (reinterpret_cast<const char *> (raw.data ()), raw.size ());
	entry.nodeID = nodeID;
	entry.peer = peer;
	entry.infoHash = infoHash;
	entry.port = port;
	entry.issued = issued;
	return entry;
}

std::string PingQuery (const NodeID & nodeID, std::string_view transaction)
{
	return CreateDictionary ({ { "a", CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) } }) },
		{ "q", CreateByteString ("ping") }, { "t", CreateByteString (transaction) }, { "y", CreateByteString ("q") } });
}

void TestFrameQueries ()
{
	NodeID nodeID { };
	std::memset (nodeID.data (), 0x11, nodeID.size ());
	const auto infoHash = MakeInfoHash (0x22);

	// ping: y=q, q=ping, t, a.id.
	const auto ping = PingQuery (nodeID, "tt01");
	const auto pingFrame = DecodeDHTFrame (ping);
	assert (pingFrame.kind == DHTFrameKind::Query);
	assert (pingFrame.transaction == "tt01");
	assert (pingFrame.query == "ping");
	assert (pingFrame.arguments == CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) } }));
	assert (pingFrame.response.empty () && pingFrame.errorText.empty () && pingFrame.errorCode == 0);
	assert (GetKRPCQueryKind (pingFrame.query) == KRPCQuery::eKRPCQueryPing);

	// find_node: a.id + a.target.
	const auto findNode = CreateDictionary ({ { "a",
												  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) },
													  { "target", CreateByteString (AsView (infoHash)) } }) },
		{ "q", CreateByteString ("find_node") }, { "t", CreateByteString ("tt02") }, { "y", CreateByteString ("q") } });
	const auto findNodeFrame = DecodeDHTFrame (findNode);
	assert (findNodeFrame.kind == DHTFrameKind::Query);
	assert (findNodeFrame.transaction == "tt02");
	assert (findNodeFrame.query == "find_node");
	assert (GetKRPCQueryKind (findNodeFrame.query) == KRPCQuery::eKRPCQueryFindNode);

	// get_peers: a.id + a.info_hash + a.noseed.
	const auto getPeers = CreateDictionary (
		{ { "a",
			  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) },
				  { "info_hash", CreateByteString (AsView (infoHash)) }, { "noseed", CreateInteger (1) } }) },
			{ "q", CreateByteString ("get_peers") }, { "t", CreateByteString ("tt03") },
			{ "y", CreateByteString ("q") } });
	const auto getPeersFrame = DecodeDHTFrame (getPeers);
	assert (getPeersFrame.kind == DHTFrameKind::Query);
	assert (getPeersFrame.query == "get_peers");
	assert (GetKRPCQueryKind (getPeersFrame.query) == KRPCQuery::eKRPCQueryGetPeers);

	// announce_peer: a.id + a.info_hash + a.seed + a.token, sent raw.
	const std::string token (8, 'k');
	const auto announce
		= CreateDictionary ({ { "a",
								  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) },
									  { "info_hash", CreateByteString (AsView (infoHash)) },
									  { "seed", CreateInteger (1) }, { "token", CreateByteString (token) } }) },
			{ "q", CreateByteString ("announce_peer") }, { "t", CreateByteString ("tt04") },
			{ "y", CreateByteString ("q") } });
	const auto announceFrame = DecodeDHTFrame (announce);
	assert (announceFrame.kind == DHTFrameKind::Query);
	assert (announceFrame.query == "announce_peer");
	assert (GetKRPCQueryKind (announceFrame.query) == KRPCQuery::eKRPCQueryAnnouncePeer);

	// An unknown but well-formed query name is not a framing error.
	const auto unknown = CreateDictionary ({ { "a",
												 CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) } }) },
		{ "q", CreateByteString ("dht_bogus") }, { "t", CreateByteString ("tt05") }, { "y", CreateByteString ("q") } });
	const auto unknownFrame = DecodeDHTFrame (unknown);
	assert (unknownFrame.kind == DHTFrameKind::Query);
	assert (unknownFrame.query == "dht_bogus");
	assert (!GetKRPCQueryKind (unknownFrame.query).has_value ());
	assert (!GetKRPCQueryKind ("").has_value ());

	// BEP 5's optional `v` client version is the one tolerated extension
	// key and is never read; any other top-level key is rejected.
	const auto versioned
		= CreateDictionary ({ { "a", CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) } }) },
			{ "q", CreateByteString ("ping") }, { "t", CreateByteString ("tt06") }, { "v", CreateByteString ("UT35") },
			{ "y", CreateByteString ("q") } });
	const auto versionedFrame = DecodeDHTFrame (versioned);
	assert (versionedFrame.kind == DHTFrameKind::Query && versionedFrame.transaction == "tt06");
}

void TestFrameResponses ()
{
	NodeID nodeID { };
	std::memset (nodeID.data (), 0x33, nodeID.size ());
	const auto peer = MakePeer (0x44);
	const std::string token (8, 't');

	const auto values = CreateDictionary (
		{ { "r",
			  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) }, { "token", CreateByteString (token) },
				  { "values", CreateList ({ CreateByteString (AsView (peer)) }) } }) },
			{ "t", CreateByteString ("tt06") }, { "y", CreateByteString ("r") } });
	const auto valuesFrame = DecodeDHTFrame (values);
	assert (valuesFrame.kind == DHTFrameKind::Response);
	assert (valuesFrame.transaction == "tt06");
	assert (valuesFrame.query.empty () && valuesFrame.arguments.empty ());
	assert (valuesFrame.response.front () == 'd' && valuesFrame.response.back () == 'e');

	// Compact referral nodes keep the 54-byte record layout.
	std::vector<uint8_t> records;
	for (uint8_t i = 0; i < 2; i++)
	{
		const auto record = Node (MakeNodeID (peer, 0x1234, i), peer, 0x1234).GetNodeInfo ();
		assert (record.size () == DHT_COMPACT_NODE_SIZE);
		records.insert (records.end (), record.begin (), record.end ());
	}
	const auto nodes
		= CreateDictionary ({ { "r",
								  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) },
									  { "nodes", CreateByteString (AsView (records.data (), records.size ())) } }) },
			{ "t", CreateByteString ("tt07") }, { "y", CreateByteString ("r") } });
	const auto nodesFrame = DecodeDHTFrame (nodes);
	assert (nodesFrame.kind == DHTFrameKind::Response);
	assert (nodesFrame.response.size () > records.size ());

	// A reply may carry peers and referral nodes at once; the decoder
	// returns the whole dictionary and the handler uses each key it needs.
	const auto both
		= CreateDictionary ({ { "r",
								  CreateDictionary ({ { "id", CreateByteString (AsView (nodeID)) },
									  { "nodes", CreateByteString (AsView (records.data (), records.size ())) },
									  { "token", CreateByteString (token) },
									  { "values", CreateList ({ CreateByteString (AsView (peer)) }) } }) },
			{ "t", CreateByteString ("tt08") }, { "y", CreateByteString ("r") } });
	const auto bothFrame = DecodeDHTFrame (both);
	assert (bothFrame.kind == DHTFrameKind::Response);
	assert (bothFrame.response.find ("5:nodes") != std::string_view::npos);
	assert (bothFrame.response.find ("6:values") != std::string_view::npos);
}

void TestFrameErrors ()
{
	const auto error = std::string ("d1:eli201e3:msge1:t1:a1:y1:ee");
	const auto frame = DecodeDHTFrame (error);
	assert (frame.kind == DHTFrameKind::Error);
	assert (frame.transaction == "a");
	assert (frame.errorCode == 201);
	assert (frame.errorText == "msg");
	assert (frame.arguments.empty () && frame.response.empty () && frame.query.empty ());

	const auto reply = DecodeDHTErrorReply (error);
	assert (reply.has_value ());
	assert (reply->transactionID == "a" && reply->code == 201);

	// Negative and out-of-range codes.
	assert (DecodeDHTFrame ("d1:eli-1e0:e1:t1:a1:y1:ee").errorCode == -1);
	assert (DecodeDHTFrame ("d1:eli2147483648e0:e1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	// A three-entry list, a missing text and an oversized text.
	assert (DecodeDHTFrame ("d1:eli201e3:msgi1ee1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:eli201ee1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	const std::string oversized = "d1:eli201e" + std::to_string (MAX_DHT_ERROR_TEXT + 1) + ":"
		+ std::string (MAX_DHT_ERROR_TEXT + 1, 'x') + "e1:t1:a1:y1:ee";
	assert (DecodeDHTFrame (oversized).kind == DHTFrameKind::Malformed);
	// An error reply must not also carry a query, arguments or a response.
	assert (DecodeDHTFrame ("d1:eli201e0:e1:q4:ping1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:ade1:eli201e0:e1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:eli201e0:e1:rde1:t1:a1:y1:ee").kind == DHTFrameKind::Malformed);
	// A well-formed response is not an error reply.
	assert (!DecodeDHTErrorReply ("d1:y1:r1:t1:a1:rde").has_value ());
}

void TestFrameMalformed ()
{
	const NodeID nodeID { };
	const auto ping = PingQuery (nodeID, "tt01");

	// Every strict prefix must fail: a truncated frame never decodes and
	// cannot be mistaken for a complete query.
	for (size_t len = 1; len < ping.size (); len++)
		assert (DecodeDHTFrame (std::string_view (ping).substr (0, len)).kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame (ping).kind == DHTFrameKind::Query);

	assert (DecodeDHTFrame ("").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("e").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("de").kind == DHTFrameKind::Malformed); // no y/t
	assert (DecodeDHTFrame (std::string (MAX_DHT_KRPC_FRAME + 1, 'd')).kind == DHTFrameKind::Malformed);

	// Duplicate keys are rejected even when both values are well formed.
	assert (DecodeDHTFrame ("d1:y1:q1:y1:qe").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:t1:a1:t1:b1:y1:qe").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:ade1:ade1:q4:ping1:t1:a1:y1:qe").kind == DHTFrameKind::Malformed);

	// Wrong, missing, mixed or oversized framing fields.
	assert (DecodeDHTFrame ("d1:t1:a1:y1:xe").kind == DHTFrameKind::Malformed); // unknown y
	assert (DecodeDHTFrame ("d1:t1:a1:y12:qqe").kind == DHTFrameKind::Malformed); // y is two bytes
	assert (DecodeDHTFrame ("d1:t1:a1:y1:q1:z1:ze").kind == DHTFrameKind::Malformed); // unknown key
	assert (DecodeDHTFrame ("d1:ade1:q4:ping1:t1:a1:v1:x1:z1:ze").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("d1:q4:ping1:t1:a1:y1:qe").kind == DHTFrameKind::Malformed); // missing a
	assert (DecodeDHTFrame ("d1:ae1:q4:ping1:t1:a1:y1:qe").kind == DHTFrameKind::Malformed); // a not a dict
	assert (DecodeDHTFrame ("d1:ade1:t1:a1:y1:qe").kind == DHTFrameKind::Malformed); // missing q
	assert (DecodeDHTFrame ("d1:q4:ping1:t1:a1:y1:re").kind == DHTFrameKind::Malformed); // missing r
	assert (DecodeDHTFrame ("d1:ade1:q4:ping1:rde1:t1:a1:y1:qe").kind == DHTFrameKind::Malformed); // a and r
	assert (DecodeDHTFrame ("d1:ade1:q4:ping1:t1:a1:y1:re").kind == DHTFrameKind::Malformed); // q with r

	// An empty transaction ID is invalid; more than 16 bytes is too.
	assert (DecodeDHTFrame ("d1:ade1:q4:ping1:t0:1:y1:qe").kind == DHTFrameKind::Malformed);
	const std::string longTransaction (MAX_DHT_TRANSACTION_ID + 1, 'x');
	assert (DecodeDHTFrame (
				"d1:ade1:q4:ping1:t" + std::to_string (longTransaction.size ()) + ":" + longTransaction + "1:y1:qe")
				.kind
		== DHTFrameKind::Malformed);
	// The maximum accepted transaction length still decodes.
	const std::string maxTransaction (MAX_DHT_TRANSACTION_ID, 'x');
	const auto maxFramePayload
		= "d1:ade1:q4:ping1:t" + std::to_string (maxTransaction.size ()) + ":" + maxTransaction + "1:y1:qe";
	const auto maxFrame = DecodeDHTFrame (maxFramePayload);
	assert (maxFrame.kind == DHTFrameKind::Query && maxFrame.transaction == maxTransaction);

	// Trailing or leading bytes are not part of the frame.
	assert (DecodeDHTFrame (ping + "x").kind == DHTFrameKind::Malformed);
	assert (DecodeDHTFrame ("x" + ping).kind == DHTFrameKind::Malformed);
}

void TestCompactDecoders ()
{
	const auto peer = MakePeer (0x51);
	std::vector<uint8_t> records;
	for (uint8_t i = 0; i < 4; i++)
	{
		const auto record = Node (MakeNodeID (peer, 0x2000 + i, i), peer, 0x2000 + i).GetNodeInfo ();
		records.insert (records.end (), record.begin (), record.end ());
	}
	// A record whose node ID does not bind its destination and port is
	// dropped, never repaired.
	NodeInfo broken { };
	std::memset (broken.data (), 0x7e, broken.size ());
	records.insert (records.end (), broken.begin (), broken.end ());

	std::vector<Node> nodes;
	assert (DecodeCompactNodes (AsView (records.data (), records.size ()), nodes) == 4);
	assert (nodes.front ().port == 0x2000 && nodes.back ().port == 0x2003);
	// Work is bounded by the requested count as well as by the input.
	assert (DecodeCompactNodes (AsView (records.data (), records.size ()), nodes, 2) == 2);
	assert (nodes.size () == 2);
	// A trailing partial record is ignored.
	assert (DecodeCompactNodes (AsView (records.data (), records.size () - 3), nodes) == 4);
	assert (DecodeCompactNodes ("", nodes) == 0 && nodes.empty ());

	i2p::data::IdentHash zero;
	std::memset (zero (), 0, zero.len);
	std::vector<std::string_view> values;
	values.push_back (AsView (peer));
	values.push_back ("short");
	values.push_back (AsView (zero));
	values.push_back (AsView (peer));
	std::vector<i2p::data::IdentHash> peers;
	assert (DecodeCompactPeers (values, peers) == 2);
	assert (peers.size () == 2 && peers[0] == peer && peers[1] == peer);
	// The cap counts entries, including the ones it drops, so padding the
	// list with junk cannot stretch the scan.
	assert (DecodeCompactPeers (values, peers, 2) == 1);
	const auto encoded = CreateList ({ CreateByteString (AsView (peer)), CreateByteString ("short") });
	assert (DecodeCompactPeers (encoded, peers) == 1);
	assert (peers.size () == 1 && peers[0] == peer);
	assert (DecodeCompactPeers ("not-a-list", peers) == 0 && peers.empty ());
	assert (DecodeCompactPeers (std::string (encoded) + "x", peers) == 0 && peers.empty ());
}

void TestTokenStoreBinding ()
{
	DHTTokenStore store;
	const auto peer = MakePeer (0x61);
	const auto nodeID = MakeNodeID (peer, 0x3000, 0x01);
	const auto infoHash = MakeInfoHash (0x62);
	const uint16_t port = 0x3000;
	const uint64_t issued = 1000;

	const auto entry = MakeToken (0x01, nodeID, peer, infoHash, port, issued);
	assert (entry.token.size () == 8);
	assert (store.Issue (entry) == DHTTokenStore::Admission::Issued);
	assert (store.Size () == 1 && store.SizeForNode (nodeID) == 1);
	assert (store.Contains (entry.token));

	DHTIncomingToken out;
	assert (store.Validate (entry.token, nodeID, infoHash, port, issued, out) == DHTTokenStore::Validation::Valid);
	assert (out.peer == peer && out.port == port && out.infoHash == infoHash);
	assert (out.token == entry.token);

	// The store does not consume a token on validation: bounded replay
	// accounting stays in DHTQueryLimiter, exactly as before.
	assert (store.Validate (entry.token, nodeID, infoHash, port, issued + 1, out) == DHTTokenStore::Validation::Valid);

	// Wrong node, wrong port and wrong hash are rejected without dropping
	// the entry, so the legitimate announce still succeeds afterwards.
	assert (store.Validate (entry.token, MakeNodeID (peer, port, 0x09), infoHash, port, issued, out)
		== DHTTokenStore::Validation::WrongNode);
	assert (
		store.Validate (entry.token, nodeID, infoHash, port + 1, issued, out) == DHTTokenStore::Validation::WrongPort);
	assert (store.Validate (entry.token, nodeID, MakeInfoHash (0x63), port, issued, out)
		== DHTTokenStore::Validation::WrongInfoHash);
	assert (store.Validate (entry.token, nodeID, infoHash, port, issued, out) == DHTTokenStore::Validation::Valid);

	// Malformed token/port and an unknown token are rejected.
	assert (store.Validate ("short", nodeID, infoHash, port, issued, out) == DHTTokenStore::Validation::Invalid);
	assert (store.Validate (entry.token, nodeID, infoHash, 0, issued, out) == DHTTokenStore::Validation::Invalid);
	assert (store.Validate (entry.token, nodeID, infoHash, 65535, issued, out) == DHTTokenStore::Validation::Invalid);
	assert (store.Validate (std::string (8, 'z'), nodeID, infoHash, port, issued, out)
		== DHTTokenStore::Validation::Unknown);
	assert (store.Issue (MakeToken (0x02, nodeID, peer, infoHash, 0, issued)) == DHTTokenStore::Admission::Rejected);

	// Re-issuing the same eight-byte token asks the caller for a new one.
	assert (store.Issue (entry) == DHTTokenStore::Admission::AlreadyPresent);

	// Refresh extends the lifetime, and expiry removes the entry.
	assert (store.Refresh (entry.token, issued + 500));
	assert (
		store.Validate (entry.token, nodeID, infoHash, port, issued + 1099, out) == DHTTokenStore::Validation::Valid);
	assert (
		store.Validate (entry.token, nodeID, infoHash, port, issued + 1101, out) == DHTTokenStore::Validation::Expired);
	assert (store.Size () == 0 && !store.Contains (entry.token));
	assert (store.Validate (entry.token, nodeID, infoHash, port, issued, out) == DHTTokenStore::Validation::Unknown);
	assert (!store.Refresh (entry.token, issued + 10));
}

void TestTokenStoreQuotaAndCapacity ()
{
	DHTTokenStore store;
	const auto peer = MakePeer (0x71);
	const auto infoHash = MakeInfoHash (0x72);
	std::vector<NodeID> nodes;
	for (uint8_t i = 0; i < 3; i++) nodes.push_back (MakeNodeID (peer, 0x4000 + i, i));

	// Per-node quota: 16 live tokens per node, independent of each other.
	for (uint8_t i = 0; i < DHTTokenStore::MaxTokensPerNode; i++)
		assert (
			store.Issue (MakeToken (i, nodes[0], peer, infoHash, 0x4000, 100 + i)) == DHTTokenStore::Admission::Issued);
	for (uint8_t i = 0; i < DHTTokenStore::MaxTokensPerNode; i++)
		assert (
			store.Issue (MakeToken (i, nodes[1], peer, infoHash, 0x4001, 200 + i)) == DHTTokenStore::Admission::Issued);
	assert (store.Size () == 2 * DHTTokenStore::MaxTokensPerNode);
	assert (store.SizeForNode (nodes[0]) == DHTTokenStore::MaxTokensPerNode);

	// Node 0 issues one more: only its own oldest token is reclaimed, so
	// node 1 keeps every token it holds.
	assert (store.Issue (MakeToken (0x20, nodes[0], peer, infoHash, 0x4000, 300))
		== DHTTokenStore::Admission::ReplacedOwnOldest);
	assert (store.SizeForNode (nodes[0]) == DHTTokenStore::MaxTokensPerNode);
	assert (store.SizeForNode (nodes[1]) == DHTTokenStore::MaxTokensPerNode);
	const auto node0Oldest = MakeToken (0x00, nodes[0], peer, infoHash, 0x4000, 0);
	const auto node1Oldest = MakeToken (0x00, nodes[1], peer, infoHash, 0x4001, 0);
	assert (!store.Contains (node0Oldest.token));
	assert (store.Contains (node1Oldest.token));

	// Global capacity: the oldest remaining token is evicted and the store
	// never grows past MaxTokens.
	DHTTokenStore full;
	const size_t nodesToFill = DHTTokenStore::MaxTokens / DHTTokenStore::MaxTokensPerNode;
	size_t issued = 0;
	for (size_t n = 0; n < nodesToFill; n++)
	{
		const auto node = MakeNodeID (peer, static_cast<uint16_t> (n + 1), static_cast<uint8_t> (n));
		for (size_t i = 0; i < DHTTokenStore::MaxTokensPerNode; i++)
		{
			assert (full.Issue (MakeToken (
						static_cast<uint8_t> (i), node, peer, infoHash, static_cast<uint16_t> (n + 1), 500 + issued))
				== DHTTokenStore::Admission::Issued);
			++issued;
		}
	}
	assert (full.Size () == DHTTokenStore::MaxTokens);
	const auto oldestNode = MakeNodeID (peer, 1, 0);
	const auto oldest = MakeToken (0x00, oldestNode, peer, infoHash, 1, 500);
	assert (full.Contains (oldest.token));
	assert (full.Issue (MakeToken (0x30, nodes[2], peer, infoHash, 0x4002, 9000))
		== DHTTokenStore::Admission::EvictedOldest);
	assert (full.Size () == DHTTokenStore::MaxTokens);
	assert (!full.Contains (oldest.token));
	assert (full.SizeForNode (oldestNode) == DHTTokenStore::MaxTokensPerNode - 1);

	// The sweep ages out everything older than the lifetime, keeps the
	// newest entry and leaves both indexes consistent.
	assert (full.Expire (9000) == DHTTokenStore::MaxTokens - 1);
	assert (full.Size () == 1);
	assert (full.SizeForNode (nodes[2]) == 1);
	full.Clear ();
	assert (full.Size () == 0 && full.SizeForNode (nodes[2]) == 0);
}

void TestTokenStoreRemoveInfoHash ()
{
	DHTTokenStore store;
	const auto peer = MakePeer (0x81);
	const auto node = MakeNodeID (peer, 0x5000, 0x01);
	const auto kept = MakeInfoHash (0x82);
	const auto dropped = MakeInfoHash (0x83);
	for (uint8_t i = 0; i < 4; i++)
		assert (store.Issue (MakeToken (i, node, peer, i < 2 ? dropped : kept, 0x5000, 100 + i))
			== DHTTokenStore::Admission::Issued);
	assert (store.Size () == 4);
	store.RemoveInfoHash (dropped);
	assert (store.Size () == 2 && store.SizeForNode (node) == 2);
	DHTIncomingToken out;
	const auto droppedToken = MakeToken (0, node, peer, dropped, 0x5000, 0);
	const auto keptToken = MakeToken (2, node, peer, kept, 0x5000, 0);
	assert (store.Validate (droppedToken.token, node, dropped, 0x5000, 100, out) == DHTTokenStore::Validation::Unknown);
	assert (store.Validate (keptToken.token, node, kept, 0x5000, 100, out) == DHTTokenStore::Validation::Valid);
	store.RemoveInfoHash (MakeInfoHash (0x84)); // absent hash is a no-op
	assert (store.Size () == 2);
}

void TestRawFrameLimiter ()
{
	DHTRawFrameLimiter limiter;
	assert (!limiter.HasWindow ());
	const uint64_t start = 1000;
	for (size_t i = 0; i < DHTRawFrameLimiter::MaxFrames; i++) assert (limiter.Allow (start));
	assert (limiter.GetCount () == DHTRawFrameLimiter::MaxFrames);
	assert (!limiter.Allow (start)); // the boundary itself is refused
	assert (!limiter.Allow (start + DHTRawFrameLimiter::Window - 1));
	assert (limiter.GetCount () == DHTRawFrameLimiter::MaxFrames);

	// A monotonic-clock regression must not refill an exhausted window.
	assert (!limiter.Allow (start - 500));
	assert (!limiter.Allow (0));
	assert (limiter.GetWindowStart () == start);
	assert (limiter.GetCount () == DHTRawFrameLimiter::MaxFrames);

	// A full window later starts a fresh budget.
	assert (limiter.Allow (start + DHTRawFrameLimiter::Window));
	assert (limiter.GetWindowStart () == start + DHTRawFrameLimiter::Window);
	assert (limiter.GetCount () == 1);
}

void TestRoutingPerPeerCap ()
{
	const auto ourNode = MakeNodeID (MakePeer (0x91), 0x6000, 0x00);
	RoutingTable table (ourNode);
	const auto peer = MakePeer (0x91);
	const auto other = MakePeer (0x92);

	std::vector<std::shared_ptr<Node>> accepted;
	for (uint8_t i = 0; i < MAX_DHT_NODES_PER_PEER; i++)
	{
		auto node = std::make_shared<Node> (MakeNodeID (peer, 0x6001, i), peer, 0x6001);
		assert (node->VerifyID ());
		accepted.push_back (table.AddNode (node));
		assert (accepted.back () == node);
	}
	assert (table.GetNumNodes () == MAX_DHT_NODES_PER_PEER);
	assert (table.CountPeerNodes (peer) == MAX_DHT_NODES_PER_PEER);

	// The newcomer is rejected; an existing entry is never evicted for it.
	auto extra = std::make_shared<Node> (MakeNodeID (peer, 0x6001, 0x0f), peer, 0x6001);
	assert (extra->VerifyID ());
	assert (table.AddNode (extra) == nullptr);
	assert (table.GetNumNodes () == MAX_DHT_NODES_PER_PEER);
	assert (table.CountPeerNodes (peer) == MAX_DHT_NODES_PER_PEER);
	assert (table.GetNodes ().size () == MAX_DHT_NODES_PER_PEER);
	assert (table.FindNodeByPeer (peer) != nullptr);

	// Another destination still gets its own entries.
	auto second = std::make_shared<Node> (MakeNodeID (other, 0x6002, 0x00), other, 0x6002);
	assert (second->VerifyID ());
	assert (table.AddNode (second) == second);
	assert (table.CountPeerNodes (other) == 1);
	assert (table.GetNumNodes () == MAX_DHT_NODES_PER_PEER + 1);

	// Our own node ID is never stored.
	assert (table.AddNode (std::make_shared<Node> (ourNode, MakePeer (0x93), 0x6000)) == nullptr);

	auto found = table.FindNodeByPeer (other);
	assert (found && found->id == second->id);
	table.RemoveNodeByPeer (other);
	assert (table.CountPeerNodes (other) == 0);
	// The rejected peer is still capped until one of its own entries goes.
	assert (table.AddNode (extra) == nullptr);
	table.RemoveNodeByPeer (peer);
	assert (table.CountPeerNodes (peer) == 0);
	assert (table.AddNode (extra) == extra);
	assert (table.CountPeerNodes (peer) == 1);
}

void TestClosestNodesOrdering ()
{
	// Global XOR selection is unchanged: ascending distance order, capped
	// by the requested count, never returning our own ID.
	const auto ourNode = MakeNodeID (MakePeer (0xa1), 0x7000, 0x00);
	RoutingTable table (ourNode);
	std::vector<std::shared_ptr<Node>> nodes;
	for (uint8_t i = 0; i < 5; i++)
	{
		const auto peer = MakePeer (static_cast<uint8_t> (0xa2 + i));
		auto node = std::make_shared<Node> (MakeNodeID (peer, 0x7001 + i, i), peer, 0x7001 + i);
		assert (node->VerifyID ());
		assert (table.AddNode (node) == node);
		nodes.push_back (node);
	}
	const auto target = MakeInfoHash (0xb0);
	auto closest = table.GetClosestNodes (target, nodes.size ());
	assert (closest.size () == nodes.size ());
	for (size_t i = 1; i < closest.size (); i++) assert ((closest[i - 1]->id ^ target) <= (closest[i]->id ^ target));
	auto limited = table.GetClosestNodes (target, 2);
	assert (limited.size () == 2 && limited[0] == closest[0] && limited[1] == closest[1]);
	// The excluded node is skipped.
	auto excluded = table.GetClosestNodes (target, 1, &closest[0]->id);
	assert (excluded.size () == 1 && excluded[0] == closest[1]);
}

void TestPortSafety ()
{
	assert (IsValidDHTPort (DHT_MIN_PORT));
	assert (IsValidDHTPort (DHT_MAX_PORT));
	assert (!IsValidDHTPort (0));
	assert (!IsValidDHTPort (65535));
	assert (!IsValidDHTPort (70000));
	assert (ClampDHTPort (0) == DHT_MIN_PORT);
	assert (ClampDHTPort (65535) == DHT_MAX_PORT);
	assert (ClampDHTPort (1234) == 1234);
	// Every accepted port keeps the raw port in 1..65535.
	for (uint32_t port = 0; port <= 65535; port++)
	{
		const uint32_t clamped = ClampDHTPort (static_cast<uint16_t> (port));
		assert (clamped >= 1 && clamped <= 65534);
		assert (clamped + 1 >= 1 && clamped + 1 <= 65535);
	}

	TorrentsTunnel tunnel ("dht-protocol-test", nullptr, "/unused-authority", std::string_view { }, false);
	TorrentsDHT refused (tunnel, 65535, std::string_view { });
	assert (refused.GetPort () == DHT_MAX_PORT);
	assert (refused.GetRPort () == 65535);
	TorrentsDHT zero (tunnel, 0, std::string_view { });
	assert (zero.GetPort () == DHT_MIN_PORT && zero.GetRPort () == 2);
	TorrentsDHT normal (tunnel, 1234, std::string_view { });
	assert (normal.GetPort () == 1234 && normal.GetRPort () == 1235);
	assert (normal.GetNumQueuedDatagrams () == 0);
	assert (normal.GetNumIncomingTokens () == 0);
}

void TestGetPeersAnnounceOnce ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("dht-announce-once", owner, "/unused-authority", "", true);
	auto torrent = Torrent::CreateV1 ("dht-announce", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x91) });
	assert (torrent && torrent->HasPeerID ());
	torrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (*tunnel, torrent);
	assert (tunnel->GetDHT ());
	auto & dht = *tunnel->GetDHT ();
	DHTLifecycleTestAccess::SetupRouting (dht);
	dht.SetPersistence ([] (const auto &, auto &, auto &) { return false; },
		[] (const auto &, auto, auto &) { return true; });

	const auto responder = MakePeer (0x41);
	const auto nextPeer = MakePeer (0x42);
	auto info = std::make_shared<RequestInfo> (torrent, 1);
	auto nextNode = std::make_shared<Node> (MakeNodeID (nextPeer, 2347, 0x02), nextPeer, 2347);
	assert (info->AddNode (nextNode));
	info->lastNode = std::make_shared<Node> (MakeNodeID (responder, 2345, 0x01), responder, 2345);
	const GetPeersToken token (8, 't');
	std::vector<std::string_view> noPeers;

	// No local datagram destination yet. A token survives a local
	// refusal, with no pending transaction that can penalize a peer.
	auto refused = std::make_shared<RequestInfo> (torrent, 0);
	assert (refused->AddNodeToken (info->lastNode, token));
	DHTLifecycleTestAccess::ValuesResponse (dht, refused, noPeers, std::nullopt);
	assert (!refused->announced && !DHTLifecycleTestAccess::PendingQueries (dht));
	owner->SetNumRatchetInboundTags (24);
	auto datagrams = owner->CreateDatagramDestination (false, i2p::datagram::eDatagramV3);
	assert (owner->GetNumRatchetInboundTags () == 24 && owner->GetEffectiveNumRatchetInboundTags () == 24);
	assert (datagrams);
	// Either occupied half must prevent publication and leave the
	// other half free. No local failure can penalize a remote peer.
	auto raw = [] (auto...) { };
	auto occupied = datagrams->ClaimRawReceiver (raw, dht.GetRPort (), i2p::datagram::DATAGRAM_RAW_PROTOCOL);
	assert (occupied);
	dht.Start ();
	assert (!tunnel->SupportsDHT ());
	DHTLifecycleTestAccess::ValuesResponse (dht, refused, noPeers, std::nullopt);
	assert (!refused->announced && !DHTLifecycleTestAccess::PendingQueries (dht));
	auto query = datagrams->ClaimReceiver (raw, dht.GetPort (), i2p::client::PROTOCOL_TYPE_DATAGRAM);
	assert (query && occupied.Reset ());
	dht.Start ();
	assert (!tunnel->SupportsDHT ());
	occupied = datagrams->ClaimRawReceiver (raw, dht.GetRPort (), i2p::datagram::DATAGRAM_RAW_PROTOCOL);
	assert (occupied && occupied.Reset () && query.Reset ());
	dht.Start ();
	assert (tunnel->SupportsDHT ());
	assert (!datagrams->ClaimReceiver (raw, dht.GetPort (), i2p::client::PROTOCOL_TYPE_DATAGRAM));
	assert (!datagrams->ClaimRawReceiver (raw, dht.GetRPort (), i2p::datagram::DATAGRAM_RAW_PROTOCOL));
	auto other = datagrams->ClaimReceiver (raw, dht.GetPort (), i2p::client::PROTOCOL_TYPE_DATAGRAM2);
	assert (other && other.Reset ());
	size_t frames = 0;
	const auto observe = [&] (const i2p::data::IdentHash & peer)
	{
		auto session = datagrams->GetSession (peer);
		assert (session);
		session->SetSendObserverForTesting ([&frames, &dht] (const i2p::I2NPMessage & msg)
			{
				assert (msg.GetPayloadLength () >= 14);
				const auto * member = msg.GetPayload () + 4;
				assert (bufbe16toh (member + 4) == dht.GetPort ());
				assert (member[9] == (!frames ? i2p::client::PROTOCOL_TYPE_DATAGRAM
					: i2p::datagram::DATAGRAM_RAW_PROTOCOL));
				if (!frames) assert (bufbe16toh (member + 6) == 2347);
				else if (frames == 1) assert (bufbe16toh (member + 6) == 2346);
				++frames;
			});
	};
	observe (responder);
	observe (nextPeer);

	// A values response only collects the token (and peers) and keeps
	// discovering; it must not send an inline announce_peer per response.
	DHTLifecycleTestAccess::ValuesResponse (dht, info, noPeers, token);
	assert (info->tokens.size () == 1);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryGetPeers) == 1);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer) == 0);

	// Once the lookup is exhausted, the collected tokens produce one
	// bounded announce batch. Repeated/late completions do not replay it.
	info->numAttempts = info->maxNumAttempts;
	DHTLifecycleTestAccess::ValuesResponse (dht, info, noPeers, std::nullopt);
	assert (info->announced);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer) == 1);
	DHTLifecycleTestAccess::ValuesResponse (dht, info, noPeers, std::nullopt);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer) == 1);

	// More than the shared announce budget of collected tokens still
	// produces no more than DHT_MAX_NUM_CLOSEST_NODES_TO_ANNOUNCE sends.
	auto bounded = std::make_shared<RequestInfo> (torrent, 0);
	for (uint8_t i = 0; i < DHT_MAX_NUM_CLOSEST_NODES_TO_ANNOUNCE + 2; ++i)
	{
		const auto peer = MakePeer (static_cast<uint8_t> (0xa0 + i));
		observe (peer);
		auto node = std::make_shared<Node> (
			MakeNodeID (peer, static_cast<uint16_t> (0x3000 + i), i), peer, static_cast<uint16_t> (0x3000 + i));
		assert (bounded->AddNodeToken (node, GetPeersToken (8, static_cast<char> ('a' + i))));
	}
	DHTLifecycleTestAccess::ValuesResponse (dht, bounded, noPeers, std::nullopt);
	assert (bounded->announced);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer)
		== 1 + DHT_MAX_NUM_CLOSEST_NODES_TO_ANNOUNCE);
	DHTLifecycleTestAccess::ValuesResponse (dht, bounded, noPeers, std::nullopt);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer)
		== 1 + DHT_MAX_NUM_CLOSEST_NODES_TO_ANNOUNCE);
	assert (frames == 2 + DHT_MAX_NUM_CLOSEST_NODES_TO_ANNOUNCE);
	dht.Stop ();
	assert (!tunnel->SupportsDHT () && !DHTLifecycleTestAccess::PendingQueries (dht));
	service.stop ();
	owner->Stop ();
}

void TestStateRecords ()
{
	const auto peer = MakePeer (0xc1);
	const auto record = Node (MakeNodeID (peer, 0x8001, 0x00), peer, 0x8001).GetNodeInfo ();
	std::vector<uint8_t> bytes (record.begin (), record.end ());
	const auto single = DecodeDHTStateRecords (bytes);
	assert (single.has_value () && *single == 1);
	bytes.insert (bytes.end (), record.begin (), record.end ());
	const auto pair = DecodeDHTStateRecords (bytes);
	assert (pair.has_value () && *pair == 2);
	assert (!DecodeDHTStateRecords (bytes, 1).has_value ());
	// An empty, misaligned, oversized or zero-bounded buffer is rejected
	// before anything walks it.
	assert (!DecodeDHTStateRecords (std::span<const uint8_t> { }).has_value ());
	bytes.push_back (0);
	assert (!DecodeDHTStateRecords (bytes).has_value ());
	bytes.resize (record.size ());
	const auto restored = DecodeDHTStateRecords (bytes);
	assert (restored.has_value () && *restored == 1);
	assert (!DecodeDHTStateRecords (bytes, 0).has_value ());
	const std::vector<uint8_t> oversized (TorrentsDHT::MaxStateBytes + NodeInfo { }.size (), 0);
	assert (!DecodeDHTStateRecords (oversized).has_value ());
}

void TestPersistenceGeneration ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	TorrentsTunnel tunnel ("dht-generation-test", owner, "/unused-authority", std::string_view { }, false);
	{
		TorrentsDHT privacy (tunnel, 1234, "privacy.dht");
		const auto peer = MakePeer (0x31);
		DHTLifecycleTestAccess::PrivateTransition (
			privacy, MakeToken (0x55, MakeNodeID (peer, 1234, 1), peer, MakeInfoHash (1), 1234, 42), MakeInfoHash (2));
	}
	TorrentsDHT dht (tunnel, 1234, "generation.dht");
	assert (dht.IsInitialized ());
	std::vector<std::vector<uint8_t>> writes;
	dht.SetPersistence ([] (const std::filesystem::path &, std::vector<uint8_t> &, std::string &) { return false; },
		[&writes] (const std::filesystem::path &, std::span<const uint8_t> bytes, std::string &)
		{
			writes.emplace_back (bytes.begin (), bytes.end ());
			return true;
		});

	dht.Start ();
	auto retired = DHTLifecycleTestAccess::State (dht);
	DHTLifecycleTestAccess::QueueSave (dht);
	assert (retired->saveInFlight.load ());
	assert (writes.empty ());
	dht.Stop ();
	assert (writes.size () == 1); // final synchronous snapshot
	assert (retired->stopping.load ());
	dht.Start ();
	auto current = DHTLifecycleTestAccess::State (dht);
	assert (current != retired);
	assert (!current->stopping.load ());
	assert (!current->saveInFlight.load ());
	// A pre-Stop task cannot overwrite the final snapshot after restart,
	// and clearing its flight flag cannot change the new generation.
	DHTLifecycleTestAccess::QueueSave (dht);
	assert (current->saveInFlight.load ());
	tunnel.GetDiskIOService ().poll_one ();
	assert (writes.size () == 1);
	assert (!retired->saveInFlight.load ());
	assert (current->saveInFlight.load ());
	tunnel.GetDiskIOService ().poll_one ();
	assert (writes.size () == 2);
	assert (!current->saveInFlight.load ());
	dht.Stop ();
	assert (writes.size () == 3);
}
// Drive the production callback factory without running its executor.
void TestTimerOwnerAdmission ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	TorrentsTunnel tunnel ("dht-admission-test", destination, "/unused-authority", std::string_view { }, false);
	auto dht = std::make_unique<TorrentsDHT> (tunnel, 1234, "admission.dht");
	assert (dht->IsInitialized ());
	dht->SetPersistence ([] (const std::filesystem::path &, std::vector<uint8_t> &, std::string &) { return false; },
		[] (const std::filesystem::path &, std::span<const uint8_t>, std::string &) { return true; });
	dht->Start ();
	size_t calls = 0;
	auto action = [&calls] (TorrentsDHT &, const boost::system::error_code &) { ++calls; };
	for (size_t index = 0; index < static_cast<size_t> (DHTTimerSlot::Count); ++index)
	{
		const auto slot = static_cast<DHTTimerSlot> (index);
		auto old = DHTLifecycleTestAccess::Timer (*dht, slot, action);
		auto current = DHTLifecycleTestAccess::Timer (*dht, slot, action);
		const size_t previousCalls = calls;
		old (boost::system::error_code { });
		old (boost::asio::error::operation_aborted);
		assert (calls == previousCalls);
		current (boost::system::error_code { });
		assert (calls == previousCalls + 1);
		current (boost::system::error_code { });
		assert (calls == previousCalls + 1);
		auto cancelled = DHTLifecycleTestAccess::Timer (*dht, slot, action);
		cancelled (boost::asio::error::operation_aborted);
		cancelled (boost::system::error_code { });
		assert (calls == previousCalls + 1);
	}

	auto stale = DHTLifecycleTestAccess::Timer (*dht, DHTTimerSlot::StateSave, action);
	auto retired = DHTLifecycleTestAccess::State (*dht);
	dht->Stop ();
	assert (retired->stopping.load () && !retired->owner);
	dht->Start ();
	assert (DHTLifecycleTestAccess::State (*dht) != retired);
	const size_t beforeRestart = calls;
	stale (boost::system::error_code { });
	assert (calls == beforeRestart);
	auto fresh = DHTLifecycleTestAccess::Timer (*dht, DHTTimerSlot::StateSave, action);
	fresh (boost::system::error_code { });
	assert (calls == beforeRestart + 1);

	// Stop publishes revocation while a real callback holds admission.
	// Join borrowing threads before assertions or destruction.
	std::promise<void> entered, release;
	auto released = release.get_future ().share ();
	auto blocked = DHTLifecycleTestAccess::Timer (*dht, DHTTimerSlot::IncomingDrain,
		[&entered, released] (TorrentsDHT &, const boost::system::error_code &)
		{
			entered.set_value ();
			released.wait ();
		});
	auto blockedState = DHTLifecycleTestAccess::State (*dht);
	std::thread admitted ([blocked] { blocked (boost::system::error_code { }); });
	entered.get_future ().wait ();
	std::atomic<bool> stopped { false };
	std::thread stopping (
		[&]
		{
			dht->Stop ();
			stopped.store (true);
		});
	blockedState->stopping.wait (false);
	const bool stoppedBeforeRelease = stopped.load ();
	release.set_value ();
	admitted.join ();
	stopping.join ();
	assert (!stoppedBeforeRelease && stopped.load ());
	assert (!blockedState->owner);
	assert (!dht->GetTimerCancellationError ());

	// Queued handlers retain no owner or generation when the service is
	// never drained. A separately retained retired state is also safe.
	dht->Start ();
	auto retained = DHTLifecycleTestAccess::State (*dht);
	auto orphan = DHTLifecycleTestAccess::Timer (*dht, DHTTimerSlot::Update, action);
	const size_t beforeDestruction = calls;
	dht.reset ();
	assert (retained->stopping.load () && !retained->owner);
	orphan (boost::system::error_code { });
	assert (calls == beforeDestruction);
	std::weak_ptr<DHTServiceState> weak = retained;
	retained.reset ();
	assert (weak.expired ());
}

void TestStopClearsRuntimeState ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	TorrentsTunnel tunnel ("dht-stop-state-test", destination, "/unused-authority", std::string_view { }, false);
	TorrentsDHT dht (tunnel, 1234, "runtime.dht");
	assert (dht.IsInitialized ());
	dht.SetPersistence ([] (const std::filesystem::path &, std::vector<uint8_t> &, std::string &) { return false; },
		[] (const std::filesystem::path &, std::span<const uint8_t>, std::string &) { return true; });
	dht.Start ();
	const auto peer = MakePeer (0x12);
	const auto token = MakeToken (0x21, MakeNodeID (peer, 0x4100, 1), peer, MakeInfoHash (0x34), 0x4100, 200);
	DHTLifecycleTestAccess::AddRuntimeState (dht, token);
	const auto privateHash = MakeInfoHash (0x56);
	dht.MarkPrivate (privateHash);
	assert (dht.GetNumTorrents () == 1 && dht.GetNumIncomingTokens () == 1);
	assert (dht.GetNumHeardFrom () == 1 && dht.GetNumFailedPeers () == 1);
	assert (DHTLifecycleTestAccess::PendingQueries (dht) == 1);
	dht.Stop ();
	assert (dht.GetNumTorrents () == 0 && dht.GetNumIncomingTokens () == 0);
	assert (dht.GetNumHeardFrom () == 0 && dht.GetNumFailedPeers () == 0);
	assert (DHTLifecycleTestAccess::PendingQueries (dht) == 0);
	assert (dht.IsLocallyPrivate (privateHash));
	dht.Start ();
	assert (dht.GetNumTorrents () == 0 && dht.GetNumIncomingTokens () == 0);
	assert (dht.IsLocallyPrivate (privateHash));
	dht.Stop ();
}

void DrainService (boost::asio::io_context & service)
{
	for (;;)
	{
		service.restart ();
		if (service.poll () == 0) break;
	}
}

void TestRawDatagramAdmission ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("raw-admission", destination, "/unused-authority", "", true);
	assert (tunnel->GetDHT () && tunnel->GetDHT ()->IsInitialized ());
	const uint16_t dhtPort = tunnel->GetDHTPorts ().second;
	uint16_t otherPort = 12345;
	if (otherPort == dhtPort) ++otherPort;

	// Concurrent pre-copy admission: exactly the frame cap is copied and
	// posted; every further frame is dropped before allocation.
	std::array<uint8_t, 4> small { };
	constexpr size_t threadsCount = 4, perThread = 32;
	const size_t offered = threadsCount * perThread;
	std::atomic<bool> start { false };
	std::vector<std::thread> threads;
	threads.reserve (threadsCount);
	for (size_t i = 0; i < threadsCount; ++i)
		threads.emplace_back (
			[&]
			{
				while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
				for (size_t n = 0; n < perThread; ++n)
					TorrentAdmissionTestAccess::RawDatagram (
						*tunnel, i2p::datagram::DATAGRAM_RAW_PROTOCOL, 1, otherPort, small.data (), small.size ());
			});
	start.store (true, std::memory_order_release);
	for (auto & thread : threads) thread.join ();
	auto stats = tunnel->GetRawDatagramStats ();
	assert (offered > MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.accepted == MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.pendingFrames == MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.pendingBytes == MAX_PENDING_RAW_DATAGRAMS * small.size ());
	assert (stats.dropped == offered - MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.failed == 0 && stats.dispatched == 0);
	DrainService (service);
	stats = tunnel->GetRawDatagramStats ();
	assert (stats.pendingFrames == 0 && stats.pendingBytes == 0);
	assert (stats.accepted == MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.dispatched == MAX_PENDING_RAW_DATAGRAMS);
	assert (stats.failed == 0);

	// Byte cap: full-size frames stop at exact capacity and one extra frame
	// is refused without changing the reservation counters.
	std::vector<uint8_t> large (MAX_TORRENT_RAW_DATAGRAM_SIZE, 0);
	const size_t fullFrames = MAX_PENDING_RAW_DATAGRAM_BYTES / large.size ();
	assert (fullFrames < MAX_PENDING_RAW_DATAGRAMS);
	for (size_t i = 0; i < fullFrames; ++i)
		TorrentAdmissionTestAccess::RawDatagram (
			*tunnel, i2p::datagram::DATAGRAM_RAW_PROTOCOL, 1, dhtPort, large.data (), large.size ());
	stats = tunnel->GetRawDatagramStats ();
	assert (stats.pendingFrames == fullFrames);
	assert (stats.pendingBytes == MAX_PENDING_RAW_DATAGRAM_BYTES);
	const auto droppedBefore = stats.dropped;
	TorrentAdmissionTestAccess::RawDatagram (
		*tunnel, i2p::datagram::DATAGRAM_RAW_PROTOCOL, 1, dhtPort, large.data (), large.size ());
	stats = tunnel->GetRawDatagramStats ();
	assert (stats.pendingFrames == fullFrames);
	assert (stats.pendingBytes == MAX_PENDING_RAW_DATAGRAM_BYTES);
	assert (stats.dropped == droppedBefore + 1);
	DrainService (service);

	// A legitimate tracker reply still reaches its transaction after drain.
	const int trackerSlot = tunnel->AddTracker ("udp://shared.i2p/announce", true);
	assert (trackerSlot >= 0);
	const uint32_t trackerTransaction = 0x12345678;
	const uint16_t trackerPort = 6001;
	assert (TorrentAdmissionTestAccess::AdmitRawTracker (
		*tunnel, trackerTransaction, static_cast<size_t> (trackerSlot), trackerPort));
	const auto beforeTracker = tunnel->GetRawDatagramStats ();
	std::array<uint8_t, 8> trackerFrame { };
	htobe32buf (trackerFrame.data (), eDatagramTrackerActionError);
	htobe32buf (trackerFrame.data () + 4, trackerTransaction);
	TorrentAdmissionTestAccess::RawDatagram (*tunnel, 0, 6969, trackerPort, trackerFrame.data (), trackerFrame.size ());
	assert (tunnel->GetRawDatagramStats ().accepted == beforeTracker.accepted);
	assert (TorrentAdmissionTestAccess::PendingRawTrackerTransactions (*tunnel) == 1);
	TorrentAdmissionTestAccess::RawDatagram (
		*tunnel, i2p::datagram::DATAGRAM_RAW_PROTOCOL, 6969, trackerPort, trackerFrame.data (), trackerFrame.size ());
	DrainService (service);
	assert (TorrentAdmissionTestAccess::PendingRawTrackerTransactions (*tunnel) == 0);
	stats = tunnel->GetRawDatagramStats ();
	assert (stats.pendingFrames == 0 && stats.pendingBytes == 0);
	assert (stats.accepted == beforeTracker.accepted + 1);
	assert (stats.dispatched == beforeTracker.dispatched + 1);

	// A legitimate DHT raw frame still reaches the DHT budget after drain.
	const auto beforeDhtRaw = DHTLifecycleTestAccess::RawFrameCount (*tunnel->GetDHT ());
	const uint8_t dhtFrame[] = { 'e' };
	TorrentAdmissionTestAccess::RawDatagram (
		*tunnel, i2p::datagram::DATAGRAM_RAW_PROTOCOL, 2345, dhtPort, dhtFrame, sizeof (dhtFrame));
	DrainService (service);
	assert (DHTLifecycleTestAccess::RawFrameCount (*tunnel->GetDHT ()) == beforeDhtRaw + 1);
	stats = tunnel->GetRawDatagramStats ();
	assert (stats.pendingFrames == 0 && stats.pendingBytes == 0);
	assert (stats.failed == 0);
}

std::vector<uint8_t> StoredRawPayload (const uint8_t * payload, size_t len)
{
	std::vector<uint8_t> compressed (len + 23);
	const auto stored
		= i2p::data::GzipNoCompression (payload, static_cast<uint16_t> (len), compressed.data (), compressed.size ());
	assert (stored == compressed.size ());
	return compressed;
}

std::span<const i2p::data::IdentHash> FirstPeers (const std::vector<i2p::data::IdentHash> & peers, size_t count)
{
	return std::span<const i2p::data::IdentHash> (peers.data (), std::min (count, peers.size ()));
}

void TestTrackerPeerAdmission ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	TorrentsTunnel tunnel ("tracker-peer-admission", destination, "/unused-authority", "", false);
	auto torrent
		= Torrent::CreateV1 ("tracker-peer-admission", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x90) });
	assert (torrent && torrent->HasPeerID ());
	torrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (tunnel, torrent);
	TorrentsDHT dht (tunnel, 1234, "");
	DHTLifecycleTestAccess::SetupRouting (dht);

	const auto infoHash = torrent->GetInfoHash ();
	const auto self = destination->GetIdentHash ();
	const auto makePeer = [] (uint32_t value)
	{
		i2p::data::IdentHash peer { };
		peer[0] = static_cast<uint8_t> (value >> 24);
		peer[1] = static_cast<uint8_t> (value >> 16);
		peer[2] = static_cast<uint8_t> (value >> 8);
		peer[3] = static_cast<uint8_t> (value);
		peer[31] = 0xAB;
		return peer;
	};
	std::vector<i2p::data::IdentHash> valid;
	for (uint32_t i = 0; i < MAX_DHT_TRACKER_ADMIT_PEERS + 12; ++i) valid.push_back (makePeer (0x2000 + i));
	for (auto & peer : valid)
		if (peer == self) peer[30] ^= 1;
	i2p::data::IdentHash zero { };
	const auto candidatePeer = makePeer (0x1001);
	assert (torrent->AddPeerCandidate (candidatePeer, ePeerConnectionOriginPEX, i2p::util::GetMonotonicSeconds ()));

	// Invalid compact widths and oversized tracker batches never mutate
	// DHT state.
	std::array<uint8_t, i2p::data::IdentHash::len - 1> truncated { };
	assert (DHTLifecycleTestAccess::Swarm (dht, infoHash) == nullptr);
	assert (dht.AdmitTrackerPeerHashes (torrent, truncated, MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	std::vector<uint8_t> oversized ((MAX_PEERS_PER_TRACKER_RESPONSE + 1) * i2p::data::IdentHash::len, 0x11);
	assert (dht.AdmitTrackerPeerHashes (torrent, oversized, MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, infoHash) && dht.GetNumTorrents () == 0);

	// Self, zero, candidate duplicates and peers past the 36-peer cap are
	// filtered; only bounded 32-byte I2P destination hashes are stored.
	std::vector<i2p::data::IdentHash> input { self, zero, candidatePeer };
	input.insert (input.end (), valid.begin (), valid.end ());
	assert (dht.AdmitTrackerPeers (torrent, input, MAX_DHT_TRACKER_ADMIT_PEERS) == MAX_DHT_TRACKER_ADMIT_PEERS);
	auto swarm = DHTLifecycleTestAccess::Swarm (dht, infoHash);
	assert (swarm);
	const auto stored = swarm->GetPeers ();
	assert (stored.size () == MAX_DHT_TRACKER_ADMIT_PEERS);
	assert (!stored.contains (self) && !stored.contains (zero) && !stored.contains (candidatePeer));
	for (size_t i = 0; i < MAX_DHT_TRACKER_ADMIT_PEERS; ++i) assert (stored.contains (valid[i]));
	for (size_t i = MAX_DHT_TRACKER_ADMIT_PEERS; i < valid.size (); ++i) assert (!stored.contains (valid[i]));
	auto encoded = swarm->GetBEncodedPeers ();
	auto [encodedPeers, encodedLength] = ParseStringList (encoded);
	assert (encodedLength == encoded.size ());
	assert (!encodedPeers.empty ());
	for (const auto & entry : encodedPeers) assert (entry.size () == i2p::data::IdentHash::len);
	// Duplicate admission refreshes without growing the record or
	// counting as new admission.
	assert (dht.AdmitTrackerPeers (torrent, FirstPeers (valid, 10), MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	assert (swarm->GetPeers ().size () == MAX_DHT_TRACKER_ADMIT_PEERS);
	// A larger caller limit is clamped to the tracker-admission cap.
	std::vector<i2p::data::IdentHash> secondBatch;
	for (uint32_t i = 0; i < MAX_DHT_TRACKER_ADMIT_PEERS + 8; ++i) secondBatch.push_back (makePeer (0x5000 + i));
	for (auto & peer : secondBatch)
		if (peer == self) peer[30] ^= 1;
	assert (dht.AdmitTrackerPeers (torrent, secondBatch, 1000) == MAX_DHT_TRACKER_ADMIT_PEERS);
	assert (swarm->GetPeers ().size () == 2 * MAX_DHT_TRACKER_ADMIT_PEERS);
	assert (swarm->GetPeers ().size () <= MAX_DHT_PEERS_PER_TORRENT);

	// Private, stopped and removed torrents never admit tracker peers.
	auto privateTorrent = Torrent::CreateV1 ("tracker-private", { { "", 5 } }, MIN_PIECE_LENGTH,
		{ MakeInfoHash (0x91) }, { { "http://tracker.i2p/announce" } }, true);
	assert (privateTorrent && privateTorrent->HasPeerID ());
	privateTorrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (tunnel, privateTorrent);
	assert (!DHTLifecycleTestAccess::CanPublish (dht, privateTorrent));
	assert (dht.AdmitTrackerPeers (privateTorrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, privateTorrent->GetInfoHash ()));

	auto stoppedTorrent
		= Torrent::CreateV1 ("tracker-stopped", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x92) });
	assert (stoppedTorrent && stoppedTorrent->HasPeerID ());
	stoppedTorrent->SetStopped (true);
	TorrentAdmissionTestAccess::Register (tunnel, stoppedTorrent);
	assert (!DHTLifecycleTestAccess::CanPublish (dht, stoppedTorrent));
	assert (dht.AdmitTrackerPeers (stoppedTorrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, stoppedTorrent->GetInfoHash ()));

	auto removedTorrent
		= Torrent::CreateV1 ("tracker-removed", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x93) });
	assert (removedTorrent && removedTorrent->HasPeerID ());
	removedTorrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (tunnel, removedTorrent);
	assert (DHTLifecycleTestAccess::CanPublish (dht, removedTorrent));
	removedTorrent->MarkRemoved ();
	assert (!DHTLifecycleTestAccess::CanPublish (dht, removedTorrent));
	assert (dht.AdmitTrackerPeers (removedTorrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, removedTorrent->GetInfoHash ()));

	// Private transition purges the public tracker-seeded record and
	// blocks any later admission for that hash.
	dht.MarkPrivate (infoHash);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, infoHash));
	assert (dht.IsLocallyPrivate (infoHash));
	assert (dht.AdmitTrackerPeers (torrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 0);

	// Normal TTL cleanup and explicit removal purge tracker-seeded peers.
	auto expiryTorrent = Torrent::CreateV1 ("tracker-expiry", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x94) });
	assert (expiryTorrent && expiryTorrent->HasPeerID ());
	expiryTorrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (tunnel, expiryTorrent);
	assert (dht.AdmitTrackerPeers (expiryTorrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 4);
	assert (DHTLifecycleTestAccess::HasSwarm (dht, expiryTorrent->GetInfoHash ()));
	DHTLifecycleTestAccess::ExpireSwarm (
		dht, expiryTorrent->GetInfoHash (), i2p::util::GetMonotonicSeconds () + DHT_TORRENT_PEER_EXPIRATION_TIME + 1);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, expiryTorrent->GetInfoHash ()));

	auto removeTorrent = Torrent::CreateV1 ("tracker-remove", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x95) });
	assert (removeTorrent && removeTorrent->HasPeerID ());
	removeTorrent->SetStopped (false);
	TorrentAdmissionTestAccess::Register (tunnel, removeTorrent);
	assert (dht.AdmitTrackerPeers (removeTorrent, FirstPeers (valid, 4), MAX_DHT_TRACKER_ADMIT_PEERS) == 4);
	dht.Forget (removeTorrent->GetInfoHash ());
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, removeTorrent->GetInfoHash ()));

	// Raw network parsing never creates or mutates tracker-seeded DHT
	// peer records; only token-authenticated service-thread paths may.
	const auto beforeTorrents = dht.GetNumTorrents ();
	const std::string rawToken (8, 'z');
	const auto rawInfoHash = MakeInfoHash (0x96);
	const auto rawNodeID = MakeNodeID (MakePeer (0x77), 0x4444, 0x05);
	const auto rawAnnounce
		= CreateDictionary ({ { "a",
								  CreateDictionary ({ { "id", CreateByteString (AsView (rawNodeID)) },
									  { "info_hash", CreateByteString (AsView (rawInfoHash)) },
									  { "token", CreateByteString (rawToken) } }) },
			{ "q", CreateByteString ("announce_peer") }, { "t", CreateByteString ("raw1") },
			{ "y", CreateByteString ("q") } });
	dht.HandleRawDatagram (
		reinterpret_cast<const uint8_t *> (rawAnnounce.data ()), rawAnnounce.size (), 4000, dht.GetRPort ());
	assert (dht.GetNumTorrents () == beforeTorrents);
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, rawInfoHash));
}

void TestPeerCacheEviction ()
{
	const auto makePeer = [] (uint32_t value)
	{
		i2p::data::IdentHash peer { };
		peer[0] = static_cast<uint8_t> (value >> 16);
		peer[1] = static_cast<uint8_t> (value >> 8);
		peer[2] = static_cast<uint8_t> (value);
		peer[3] = 0xE1;
		peer[31] = 0x5C;
		return peer;
	};
	std::vector<i2p::data::IdentHash> peers;
	peers.reserve (MAX_DHT_PEERS_PER_TORRENT + 2);
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT + 2; ++i)
		peers.push_back (makePeer (static_cast<uint32_t> (0x100 + i)));

	// The public admission path still accepts a new peer into a full cache
	// and stays bounded.
	DHTTorrent cache;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT; ++i) assert (cache.AddPeer (peers[i], false));
	assert (cache.AddPeer (peers[MAX_DHT_PEERS_PER_TORRENT], false));
	assert (DHTTorrentTestAccess::Size (cache) == MAX_DHT_PEERS_PER_TORRENT);
	assert (DHTTorrentTestAccess::Contains (cache, peers[MAX_DHT_PEERS_PER_TORRENT]));
	assert (!DHTTorrentTestAccess::Contains (cache, peers[0]));

	// A full cache evicts expired entries first, then the oldest fresh
	// entry. Explicit timestamps avoid depending on the monotonic clock.
	constexpr uint64_t base = 1000000;
	DHTTorrent eviction;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT; ++i)
		assert (DHTTorrentTestAccess::AddAt (eviction, peers[i], base - 100));
	assert (!DHTTorrentTestAccess::AddAt (
		eviction, peers[0], base - DHT_TORRENT_PEER_EXPIRATION_TIME - 50));
	assert (!DHTTorrentTestAccess::AddAt (eviction, peers[1], base - 2000));
	assert (DHTTorrentTestAccess::AddAt (eviction, peers[MAX_DHT_PEERS_PER_TORRENT], base));
	assert (DHTTorrentTestAccess::Size (eviction) == MAX_DHT_PEERS_PER_TORRENT);
	assert (DHTTorrentTestAccess::Contains (eviction, peers[MAX_DHT_PEERS_PER_TORRENT]));
	assert (!DHTTorrentTestAccess::Contains (eviction, peers[0]));
	assert (DHTTorrentTestAccess::Contains (eviction, peers[1]));
	assert (DHTTorrentTestAccess::AddAt (eviction, peers[MAX_DHT_PEERS_PER_TORRENT + 1], base));
	assert (DHTTorrentTestAccess::Size (eviction) == MAX_DHT_PEERS_PER_TORRENT);
	assert (DHTTorrentTestAccess::Contains (eviction, peers[MAX_DHT_PEERS_PER_TORRENT]));
	assert (DHTTorrentTestAccess::Contains (eviction, peers[MAX_DHT_PEERS_PER_TORRENT + 1]));
	assert (!DHTTorrentTestAccess::Contains (eviction, peers[1]));

	// Equal update times select the lexicographically smallest hash so the
	// replacement decision is deterministic.
	DHTTorrent tied;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT; ++i)
		assert (DHTTorrentTestAccess::AddAt (tied, peers[i], base));
	auto smallest = peers[0];
	for (size_t i = 1; i < MAX_DHT_PEERS_PER_TORRENT; ++i)
		if (peers[i] < smallest) smallest = peers[i];
	assert (DHTTorrentTestAccess::AddAt (tied, peers[MAX_DHT_PEERS_PER_TORRENT], base));
	assert (DHTTorrentTestAccess::Size (tied) == MAX_DHT_PEERS_PER_TORRENT);
	assert (!DHTTorrentTestAccess::Contains (tied, smallest));

	// The reserved local slot survives a full remote cache, even when its
	// timestamp looks stale, and a remote admission may not refresh it.
	DHTTorrent localCache;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT; ++i)
		assert (DHTTorrentTestAccess::AddAt (localCache, peers[i], base - 100));
	const auto localPeer = makePeer (0x900);
	assert (DHTTorrentTestAccess::AddAt (localCache, localPeer, base, false, true));
	assert (DHTTorrentTestAccess::Size (localCache) == MAX_DHT_PEERS_PER_TORRENT + 1);
	assert (DHTTorrentTestAccess::IsLocal (localCache, localPeer));
	assert (!DHTTorrentTestAccess::AddAt (
		localCache, localPeer, base - DHT_TORRENT_PEER_EXPIRATION_TIME - 50, false, true));
	assert (!DHTTorrentTestAccess::AddAt (localCache, peers[0], base - 500));
	assert (!DHTTorrentTestAccess::AddAt (localCache, localPeer, base, false));
	assert (DHTTorrentTestAccess::AddAt (localCache, peers[MAX_DHT_PEERS_PER_TORRENT], base));
	assert (DHTTorrentTestAccess::Size (localCache) == MAX_DHT_PEERS_PER_TORRENT + 1);
	assert (DHTTorrentTestAccess::Contains (localCache, localPeer));
	assert (DHTTorrentTestAccess::IsLocal (localCache, localPeer));
	assert (!DHTTorrentTestAccess::Contains (localCache, peers[0]));
	assert (DHTTorrentTestAccess::Contains (localCache, peers[MAX_DHT_PEERS_PER_TORRENT]));

	// The owned rendezvous slot follows the same rules and switching our
	// identity replaces only the old local slot.
	DHTTorrent owned;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT; ++i) assert (owned.AddPeer (peers[i], false));
	auto source = Torrent::CreateV1 ("peer-cache-local", { { "", 5 } }, MIN_PIECE_LENGTH, { MakeInfoHash (0x97) });
	assert (source && source->HasPeerID ());
	source->SetStopped (false);
	const auto ownedPeer = makePeer (0x901);
	assert (owned.AddLocalPeer (ownedPeer, source));
	assert (DHTTorrentTestAccess::Size (owned) == MAX_DHT_PEERS_PER_TORRENT + 1);
	assert (DHTTorrentTestAccess::IsLocal (owned, ownedPeer));
	assert (owned.AddPeer (peers[MAX_DHT_PEERS_PER_TORRENT], false));
	assert (DHTTorrentTestAccess::Size (owned) == MAX_DHT_PEERS_PER_TORRENT + 1);
	assert (owned.GetPeers ().contains (ownedPeer));
	assert (!owned.AddPeer (ownedPeer, false));
	assert (!owned.AddLocalPeer (ownedPeer, source));
	assert (DHTTorrentTestAccess::Size (owned) == MAX_DHT_PEERS_PER_TORRENT + 1);
	const auto nextLocal = makePeer (0x902);
	assert (owned.AddLocalPeer (nextLocal, source));
	assert (DHTTorrentTestAccess::Size (owned) == MAX_DHT_PEERS_PER_TORRENT + 1);
	assert (!DHTTorrentTestAccess::Contains (owned, ownedPeer));
	assert (DHTTorrentTestAccess::Contains (owned, nextLocal));

	// Expiry cleanup still removes stale entries while keeping entries at
	// the strict TTL boundary, then drops them one second later.
	DHTTorrent expiry;
	assert (DHTTorrentTestAccess::AddAt (expiry, peers[0], base - DHT_TORRENT_PEER_EXPIRATION_TIME - 1));
	assert (DHTTorrentTestAccess::AddAt (expiry, peers[1], base));
	assert (!expiry.CleanUp (base + DHT_TORRENT_PEER_EXPIRATION_TIME));
	assert (!DHTTorrentTestAccess::Contains (expiry, peers[0]));
	assert (DHTTorrentTestAccess::Contains (expiry, peers[1]));
	assert (expiry.CleanUp (base + DHT_TORRENT_PEER_EXPIRATION_TIME + 1));
	assert (DHTTorrentTestAccess::Size (expiry) == 0);
}

void TestVerificationPendingGate ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	TorrentsTunnel tunnel ("dht-verification-gate", destination, "/unused-authority", "", false);
	const std::string bytes (MIN_PIECE_LENGTH, 'a');
	Torrent::InfoHash digest { };
	SHA1 (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size (), digest.data ());
	const auto verifySinglePiece = [] (const std::shared_ptr<Torrent> & torrent, const std::string & data)
	{
		assert (torrent && torrent->HasPeerID () && torrent->GetNumPieces () == 1);
		torrent->SetStopped (false);
		auto & piece = torrent->GetPiece (0);
		piece.MarkCorrupt ();
		auto request = piece.AcquireBlockRequest ();
		assert (request && request->length == data.size ());
		assert (piece.BlockReceived (reinterpret_cast<const uint8_t *> (data.data ()), request->length, 0));
		assert (piece.VerifyHash ());
		assert (torrent->IsSwarmSeed ());
	};

	// A cached rendezvous seed loses its seed claim as soon as local
	// verification is requested, without publishing a seed bit.
	auto seedTorrent = Torrent::CreateV1 (
		"dht-verification-seed", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { digest });
	verifySinglePiece (seedTorrent, bytes);
	const auto local = MakePeer (0x33);
	DHTTorrent rendezvous;
	assert (rendezvous.AddLocalPeer (local, seedTorrent));
	const auto seeded = DHTTorrent::AnnounceArguments (NodeID { }, *seedTorrent, "fixture");
	auto [seedFields, seedConsumed] = ExtractDictionary (seeded);
	assert (seedConsumed == seeded.size () && seedFields.size () == 5);
	assert (seedFields.at ("seed") == "i1e");
	assert (!rendezvous.HasPeers (true) && rendezvous.GetBEncodedPeers (true) == "le");
	seedTorrent->RequestLocalVerification (true, true);
	assert (seedTorrent->IsLocalVerificationPending () && !seedTorrent->IsSwarmSeed ());
	assert (!DHTTorrent::CanAnnounce (*seedTorrent));
	const auto pending = DHTTorrent::AnnounceArguments (NodeID { }, *seedTorrent, "fixture");
	auto [pendingFields, pendingConsumed] = ExtractDictionary (pending);
	assert (pendingConsumed == pending.size () && pendingFields.size () == 5);
	assert (pendingFields.at ("seed") == "i0e");
	assert (rendezvous.HasPeers (true) && rendezvous.GetBEncodedPeers (true) != "le");

	// The active-only verification flag also hides a cached seed claim
	// even when the requested flag has been consumed.
	auto activeTorrent = Torrent::CreateV1 (
		"dht-verification-active", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { digest });
	verifySinglePiece (activeTorrent, bytes);
	activeTorrent->RequestLocalVerification (false, false);
	assert (activeTorrent->BeginLocalVerification ());
	assert (activeTorrent->GetNextPieceToVerify () == -1);
	assert (!activeTorrent->IsLocalVerificationRequested () && activeTorrent->IsLocalVerificationPending ());
	assert (!activeTorrent->IsSwarmSeed () && !DHTTorrent::CanAnnounce (*activeTorrent));
	DHTTorrent activeRendezvous;
	const auto activeLocal = MakePeer (0x34);
	DHTTorrentTestAccess::ForceLocalSeed (
		activeRendezvous, activeLocal, activeTorrent, i2p::util::GetMonotonicSeconds ());
	assert (activeRendezvous.HasPeers (true) && activeRendezvous.GetBEncodedPeers (true) != "le");
	const auto activeArgs = DHTTorrent::AnnounceArguments (NodeID { }, *activeTorrent, "fixture");
	auto [activeFields, activeConsumed] = ExtractDictionary (activeArgs);
	assert (activeConsumed == activeArgs.size () && activeFields.at ("seed") == "i0e");

	// High-level publication and deferred discovery refuse a pending
	// torrent, including tracker admission and late lookup responses.
	TorrentAdmissionTestAccess::Register (tunnel, seedTorrent);
	TorrentsDHT dht (tunnel, 1234, "");
	DHTLifecycleTestAccess::SetupRouting (dht);
	assert (!DHTLifecycleTestAccess::CanPublish (dht, seedTorrent));
	std::vector<i2p::data::IdentHash> trackerPeers { MakePeer (0x51) };
	assert (dht.AdmitTrackerPeers (seedTorrent, trackerPeers, MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
	dht.GetPeersAndAnnounce (seedTorrent);
	assert (dht.GetNumTorrents () == 0);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryGetPeers) == 0);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer) == 0);
	const auto responder = MakePeer (0x41);
	auto info = std::make_shared<RequestInfo> (seedTorrent, 1);
	const GetPeersToken token (8, 't');
	assert (info->AddNodeToken (
		std::make_shared<Node> (MakeNodeID (responder, 2345, 0x01), responder, 2345), token));
	std::vector<std::string_view> noPeers;
	DHTLifecycleTestAccess::ValuesResponse (dht, info, noPeers, token);
	assert (!info->announced);
	assert (dht.GetNumTorrents () == 0);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryGetPeers) == 0);
	assert (DHTLifecycleTestAccess::CountQueries (dht, eKRPCQueryAnnouncePeer) == 0);

	// Stopping a pending torrent still removes our rendezvous slot.
	auto pendingSwarm = std::make_shared<DHTTorrent> ();
	assert (pendingSwarm->AddLocalPeer (destination->GetIdentHash (), seedTorrent));
	DHTLifecycleTestAccess::InsertSwarm (dht, seedTorrent->GetInfoHash (), pendingSwarm);
	assert (DHTLifecycleTestAccess::HasSwarm (dht, seedTorrent->GetInfoHash ()));
	seedTorrent->SetStopped (true);
	assert (!DHTTorrent::CanAnnounce (*seedTorrent));
	assert (!DHTLifecycleTestAccess::CanPublish (dht, seedTorrent));
	dht.Unannounce (seedTorrent->GetInfoHash ());
	assert (!DHTLifecycleTestAccess::HasSwarm (dht, seedTorrent->GetInfoHash ()));

	// Once verification is no longer pending the strict publication gate
	// reopens for the registered torrent.
	activeTorrent->EndLocalVerification ();
	assert (!activeTorrent->IsLocalVerificationPending ());
	TorrentAdmissionTestAccess::Register (tunnel, activeTorrent);
	assert (DHTTorrent::CanAnnounce (*activeTorrent));
	assert (DHTLifecycleTestAccess::CanPublish (dht, activeTorrent));
}

void TestRawReceiverWeakLifetime ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	assert (!destination->GetNumRatchetInboundTags ());
	auto datagram = destination->CreateDatagramDestination (false, i2p::datagram::eDatagramV1);
	assert (datagram);
	assert (!destination->GetNumRatchetInboundTags ());
	assert (destination->GetEffectiveNumRatchetInboundTags () == i2p::garlic::ECIESX25519_DEFAULT_INBOUND_TAGS);
	assert (destination->CreateDatagramDestination () == datagram && !destination->GetNumRatchetInboundTags ());
	std::weak_ptr<TorrentsTunnel> weak;
	uint16_t trackerPort = 0;
	{
		auto tunnel = std::make_shared<TorrentsTunnel> ("raw-weak", destination, "/unused-authority", "", true);
		weak = tunnel;
		assert (tunnel->GetDHT ());
		auto & dht = *tunnel->GetDHT ();
		dht.SetPersistence ([] (const auto &, auto &, auto &) { return false; },
			[] (const auto &, auto, auto &) { return true; });
		dht.Start ();
		assert (tunnel->SupportsDHT ());
		trackerPort = TorrentAdmissionTestAccess::RegisterRawReceiver (*tunnel, datagram);
		assert (trackerPort >= 6000 && trackerPort < 7000);
		assert (trackerPort != dht.GetRPort ());
		TorrentAdmissionTestAccess::TrackerFrames (*tunnel, MakePeer (0x62));
		const uint8_t payload[] = { 1, 2, 3, 4 };
		const auto compressed = StoredRawPayload (payload, sizeof (payload));
		datagram->HandleDataMessagePayload (
			0, 77, compressed.data (), compressed.size (), i2p::client::PROTOCOL_TYPE_RAW, nullptr);
		datagram->HandleDataMessagePayload (0, trackerPort, compressed.data (), compressed.size (), 42, nullptr);
		assert (!tunnel->GetRawDatagramStats ().accepted);
		datagram->HandleDataMessagePayload (
			0, trackerPort, compressed.data (), compressed.size (), i2p::client::PROTOCOL_TYPE_RAW, nullptr);
		DrainService (service);
		const auto stats = tunnel->GetRawDatagramStats ();
		assert (stats.accepted == 1 && stats.pendingFrames == 0 && stats.dispatched == 1);
		assert (stats.failed == 0 && stats.dropped == 0);

		// A posted KRPC response belongs to its DHT run. The same
		// tunnel and tracker remain live across this restart.
		const uint8_t frame[] = { 'e' };
		const auto krpc = StoredRawPayload (frame, sizeof (frame));
		const auto receive = [&] {
			datagram->HandleDataMessagePayload (
				2345, dht.GetRPort (), krpc.data (), krpc.size (), i2p::client::PROTOCOL_TYPE_RAW, nullptr);
		};
		receive ();
		assert (tunnel->GetRawDatagramStats ().pendingFrames == 1);
		dht.Stop ();
		dht.Start ();
		assert (tunnel->SupportsDHT ());
		DrainService (service);
		assert (tunnel->GetRawDatagramStats ().dispatched == stats.dispatched);
		assert (!DHTLifecycleTestAccess::RawFrameCount (dht));
		receive ();
		DrainService (service);
		assert (DHTLifecycleTestAccess::RawFrameCount (dht) == 1);
		dht.Stop ();
	}
	// Dropping the owner without Stop must break the receiver cycle.
	assert (weak.expired ());
	const uint8_t stale[] = { 5, 6, 7, 8 };
	const auto compressed = StoredRawPayload (stale, sizeof (stale));
	datagram->HandleDataMessagePayload (
		0, trackerPort, compressed.data (), compressed.size (), i2p::client::PROTOCOL_TYPE_RAW, nullptr);
	DrainService (service);
	assert (weak.expired ());
	auto released = datagram->ClaimRawReceiver ([] (auto...) { }, trackerPort, i2p::client::PROTOCOL_TYPE_RAW);
	assert (released && released.Reset ());
	service.stop ();
	destination->Stop ();
}

} // namespace

int main ()
{
	TestFrameQueries ();
	TestFrameResponses ();
	TestFrameErrors ();
	TestFrameMalformed ();
	TestCompactDecoders ();
	TestTokenStoreBinding ();
	TestTokenStoreQuotaAndCapacity ();
	TestTokenStoreRemoveInfoHash ();
	TestRawFrameLimiter ();
	TestRoutingPerPeerCap ();
	TestClosestNodesOrdering ();
	TestGetPeersAnnounceOnce ();
	TestPortSafety ();
	TestStateRecords ();
	TestPersistenceGeneration ();
	TestTimerOwnerAdmission ();
	TestStopClearsRuntimeState ();
	TestTrackerPeerAdmission ();
	TestPeerCacheEviction ();
	TestVerificationPendingGate ();
	TestRawDatagramAdmission ();
	TestRawReceiverWeakLifetime ();
	return 0;
}

#else

int main ()
{
	return 0;
}

#endif
