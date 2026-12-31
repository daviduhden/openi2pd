/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test torrents security.
 *
 * Adversarial torrent checks: 64-bit size limits, piece-block bounds
 * and stopped-torrent rejection, peer framing, corrupt pieces and
 * resume bitfields, metadata copy avoidance, and DHT routing-table
 * ownership.
 *
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <boost/json.hpp>

#include "Base.h"
#include "I2PEndian.h"
#include "io-context-drain.h"
#include "TorrentGrant.h"
#include "Torrents.h"
#include "TorrentsControl.h"
#include "TorrentsDHT.h"
#include "TorrentsTunnel.h"
#include "TorrentsRPC.h"
#include "TorrentsState.h"
#include "Modern.h"

#ifndef NO_TORRENTS

using namespace i2p::torrents;

namespace i2p::stream
{
struct StreamReceiveTestAccess
{
	static void SetIdentity (Stream & stream, std::shared_ptr<const i2p::data::IdentityEx> identity)
	{
		stream.m_RemoteIdentity = std::move (identity);
	}
	static void Queue (Stream & stream, std::span<const uint8_t> bytes)
	{
		stream.PushBackReceived (bytes.data (), bytes.size ());
	}
};
}

namespace i2p::torrents
{
struct TorrentRecoveryTestAccess
{
	static void Load (TorrentsTunnel & tunnel)
	{
		tunnel.m_StartupRecoveryPending.store (true);
		tunnel.LoadInitialTorrents ();
	}
};

struct TorrentInboundAcceptTestAccess
{
	static void CheckBackoff ()
	{
		TorrentsTunnel::ProtocolBackoff history;
		i2p::data::IdentHash peer { }, other { };
		other.Fill (99);
		history.Record (peer, 0);
		history.Record (peer, 1);
		assert (!history.Reject (peer, 1));
		history.Record (peer, 2);
		assert (history.Reject (peer, 31));
		assert (!history.Reject (peer, 32));
		history.Record (peer, 32);
		assert (history.Reject (peer, 91));
		assert (!history.Reject (peer, 92));
		assert (!history.Reject (other, 33));
		for (size_t i = 1; i < history.faults.size (); ++i)
		{
			i2p::data::IdentHash next { };
			next ()[0] = static_cast<uint8_t> (i);
			history.Record (next, 100);
		}
		for (unsigned i = 0; i < 3; ++i) history.Record (other, 101);
		assert (!history.Reject (other, 101));
		history.Record (peer, 899);
		assert (history.Reject (peer, 899));
		assert (!history.Reject (peer, 900));
		for (unsigned i = 0; i < 3; ++i) history.Record (other, 900);
		assert (history.Reject (other, 900));
		history.Expire (1800);
		for (const auto & fault : history.faults) assert (!fault.strikes && fault.peer.IsZero ());
	}

	static void EstablishPeer (PeerConnection & peer, std::string_view remoteName)
	{
		peer.m_IsEstablished = true;
		peer.m_RemoteName.assign (remoteName);
	}
	static void RegisterTorrent (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_Torrents[torrent->GetInfoHash ()] = torrent;
	}
	static void PrepareHandshake (PeerConnection & peer, const Torrent & torrent)
	{
		std::memset (peer.m_ReceiveBuffer, 0, HANDSHAKE_MSG_LENGTH);
		peer.m_ReceiveBuffer[0] = 19;
		std::memcpy (peer.m_ReceiveBuffer + 1, "BitTorrent protocol", 19);
		std::memcpy (peer.m_ReceiveBuffer + 28, torrent.GetInfoHash ().data (), 20);
		static constexpr char peerId[20] = "-OPENI2PD-TESTPEER1";
		std::memcpy (peer.m_ReceiveBuffer + 48, peerId, sizeof (peerId));
		peer.m_ReceiveBufferOffset = HANDSHAKE_MSG_LENGTH;
		peer.m_NextMsgLength = 0;
	}
	static void Handshake (PeerConnection & peer) { peer.HandleHandshakeMsg (); }
	static void EchoHandshake (PeerConnection & peer, const Torrent & torrent)
	{
		PrepareHandshake (peer, torrent);
		std::memcpy (peer.m_ReceiveBuffer + 48, torrent.GetPeerID ().data (), torrent.GetPeerID ().size ());
		peer.HandleReceived ();
	}
	static void CompleteHandshakeRead (PeerConnection & peer, const Torrent & torrent)
	{
		PrepareHandshake (peer, torrent);
		peer.m_ReceiveBufferOffset = 0;
		peer.HandleStreamReceive ({ }, HANDSHAKE_MSG_LENGTH);
	}
	static void Negotiate (PeerConnection & peer, const Torrent & torrent, bool fast, bool extended = true)
	{
		if (peer.m_Origin != ePeerConnectionOriginIncoming) peer.SendHandshakeMsg ();
		PrepareHandshake (peer, torrent);
		if (extended) peer.m_ReceiveBuffer[25] = 0x10;
		if (fast) peer.m_ReceiveBuffer[27] = 0x04;
		peer.HandleReceived ();
	}
	static bool Fast (const PeerConnection & peer) { return peer.m_IsFast; }
	static void StartRead (PeerConnection & peer) { peer.StreamReceive (); }
	static void QueuePiece (PeerConnection & peer)
	{
		const uint8_t byte = 0;
		peer.SendPieceMsg (0, 0, &byte, 1);
		assert (peer.m_NumPieces == 1);
	}
	static void CheckDrainOnly (PeerConnection & peer)
	{
		TransferBudget budget;
		ReplyMetadata (peer, 0, budget);
		assert (!peer.m_MetadataRequests && !peer.m_MetadataRejects);
		peer.m_BeforeRequestAdmissionForTesting = [] { assert (false && "request after stream close"); };
	}
	static void Receive (PeerConnection & peer, MessageType type, std::string_view payload = { })
	{
		assert (peer.m_ReceiveBufferOffset == 0 && payload.size () <= sizeof (peer.m_ReceiveBuffer) - 5);
		htobe32buf (peer.m_ReceiveBuffer, static_cast<uint32_t> (payload.size () + 1));
		peer.m_ReceiveBuffer[4] = static_cast<uint8_t> (type);
		if (!payload.empty ()) std::memcpy (peer.m_ReceiveBuffer + 5, payload.data (), payload.size ());
		peer.m_ReceiveBufferOffset = 5 + payload.size ();
		peer.HandleReceived ();
	}
	static void Disconnect (PeerConnection & peer) { peer.Terminate (); }
	static void ObserveWrites (PeerConnection & peer, std::function<void (std::span<const uint8_t>)> observer)
	{
		peer.m_WriteObserverForTesting = std::move (observer);
	}
	static void SendExtendedHandshake (PeerConnection & peer) { peer.SendExtendedMsg (); }
	static void ReplyMetadata (PeerConnection & peer, size_t index, TransferBudget & budget)
	{
		peer.m_RemoteMsgIDUtMetadata = 1;
		peer.ReplyMetadata (index, budget);
	}

	static void CheckFaults (const std::shared_ptr<TorrentsTunnel> & tunnel, auto makeStream, auto accept)
	{
		auto & history = tunnel->m_ProtocolBackoff;
		const auto strikes = [&]
		{
			unsigned total = 0;
			for (const auto & fault : history.faults) total += fault.strikes;
			return total;
		};
		auto timeout = std::make_shared<PeerConnection> (tunnel, makeStream ());
		timeout->HandleStreamReceive (boost::asio::error::timed_out, 0);
		auto outgoing = std::make_shared<PeerConnection> (tunnel, makeStream (), std::shared_ptr<Torrent> { });
		std::memset (outgoing->m_ReceiveBuffer, 0, HANDSHAKE_MSG_LENGTH);
		outgoing->m_ReceiveBufferOffset = HANDSHAKE_MSG_LENGTH;
		outgoing->HandleReceived ();
		assert (!outgoing->GetStream ());
		assert (!strikes ());
		// Check framing symmetrically without charging outgoing peers
		// to the incoming admission window.
		auto malformed = std::make_shared<PeerConnection> (tunnel, makeStream (), std::shared_ptr<Torrent> { });
		malformed->m_IsEstablished = true;
		Receive (*malformed, eMessageTypeRequest);
		assert (!malformed->GetStream () && !strikes ());
		for (auto type : { eMessageTypeSuggestPiece, eMessageTypeHaveAll, eMessageTypeHaveNone,
				 eMessageTypeRejectRequest, eMessageTypeAllowedFast })
		{
			auto unnegotiated = std::make_shared<PeerConnection> (tunnel, makeStream ());
			unnegotiated->m_IsEstablished = true;
			const size_t length = type == eMessageTypeRejectRequest ? 12U
				: (type == eMessageTypeSuggestPiece || type == eMessageTypeAllowedFast ? 4U : 0U);
			Receive (*unnegotiated, type, std::string (length, '\0'));
			assert (!unnegotiated->GetStream () && !strikes ());
		}
		for (unsigned i = 0; i < 3; ++i)
		{
			auto peer = std::make_shared<PeerConnection> (tunnel, makeStream ());
			std::memset (peer->m_ReceiveBuffer, 0, HANDSHAKE_MSG_LENGTH);
			if (i == 2)
			{
				peer->m_IsEstablished = true;
				peer->m_ReceiveBuffer[3] = 1;
				peer->m_ReceiveBuffer[4] = eMessageTypeRequest;
				peer->m_ReceiveBufferOffset = 5;
			}
			else
			{
				peer->m_ReceiveBufferOffset = HANDSHAKE_MSG_LENGTH - 1;
				peer->HandleReceived ();
				assert (strikes () == i);
				++peer->m_ReceiveBufferOffset;
			}
			peer->HandleReceived ();
			assert (!peer->GetStream () && strikes () == i + 1);
		}
		accept (makeStream ());
		assert (history.rejected == 1 && !Handlers (*tunnel));
	}

	static void StartService (TorrentsTunnel & tunnel)
	{
		// Establish the base service's running admission gate without
		// launching the tunnel's disk workers or startup recovery.
		using Base = i2p::client::I2PService;
		static_cast<Base &> (tunnel).Base::Start ();
	}
	static auto Begin (TorrentsTunnel & tunnel)
	{
		// Exercise accept generations without starting disk workers.
		{
			std::lock_guard<std::mutex> publication (tunnel.m_InboundAcceptMutex);
			tunnel.m_InboundAcceptStopped = false;
		}
		tunnel.m_Stopping.store (false);
		StartService (tunnel);
		return tunnel.CreateInboundAcceptor ();
	}
	static void BeginDials (TorrentsTunnel & tunnel)
	{
		{
			std::lock_guard<std::mutex> publication (tunnel.m_InboundAcceptMutex);
			tunnel.m_InboundAcceptStopped = false;
		}
		tunnel.m_Stopping = false;
		tunnel.StartPeerDials ();
	}
	static auto Dial (TorrentsTunnel & tunnel, std::shared_ptr<Torrent> torrent)
	{
		return tunnel.CreatePeerDialCompletion (torrent, i2p::data::IdentHash { }, ePeerConnectionOriginTracker);
	}
	static size_t PendingDials (TorrentsTunnel & tunnel) { return tunnel.m_PendingDials.size (); }
	static void RetireDials (TorrentsTunnel & tunnel) { tunnel.m_PendingDials.clear (); }
	static auto DialAdmissionLock (TorrentsTunnel & tunnel)
	{
		return std::unique_lock<std::mutex> (tunnel.m_PeerDialGeneration->mutex);
	}
	static void ReplaceDialOwner (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		assert (tunnel.m_PendingDials.size () == 1);
		tunnel.m_PendingDials.begin ()->second.torrent = torrent;
	}
	static void ExhaustDials (TorrentsTunnel & tunnel) { tunnel.m_NextDialID = std::numeric_limits<uint64_t>::max (); }
	static auto AdmissionLock (TorrentsTunnel & tunnel)
	{
		return std::unique_lock<std::mutex> (tunnel.m_InboundAcceptGeneration->mutex);
	}
	static void Revoke (TorrentsTunnel & tunnel) { tunnel.RevokeInboundAccepts (); }
	static auto Register (TorrentsTunnel & tunnel) { return tunnel.CreateInboundAcceptor (); }
	static size_t Handlers (TorrentsTunnel & tunnel) { return tunnel.CountPeerHandlers (); }
};

struct TorrentDiscoveryTestAccess
{
	static void Prepare (
		TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, bool ready = false, bool loaded = true)
	{
		tunnel.m_Stopping = false;
		tunnel.m_StartupRecoveryPending = false;
		tunnel.m_Torrents.clear ();
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_AdminState.clear ();
		tunnel.m_Torrents.emplace (torrent->GetInfoHash (), torrent);
		auto & state = tunnel.m_AdminState[torrent->GetInfoHash ()];
		state.loaded = loaded;
		state.initialDiscoveryPending = true;
		state.initialDiscoveryReady = ready;
		state.initialDiscoveryOwner = torrent;
	}
	static void Ready (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_AdminState.at (torrent->GetInfoHash ()).initialDiscoveryReady = true;
	}
	static void Loaded (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_AdminState.at (torrent->GetInfoHash ()).loaded = true;
	}
	static void PendingWrite (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, bool pending)
	{
		tunnel.m_AdminState.at (torrent->GetInfoHash ()).pending = pending;
	}
	static bool Dispatch (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent,
		const std::function<void ()> & trackers, const std::function<void ()> & dht)
	{
		return tunnel.DispatchInitialDiscovery (torrent, trackers, dht);
	}
	static void Replace (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_Torrents[torrent->GetInfoHash ()] = torrent;
	}
	static bool PendingInitial (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		return tunnel.m_AdminState.at (torrent->GetInfoHash ()).initialDiscoveryPending;
	}
	static bool Regular (const TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		return tunnel.CanDiscoverTorrent (torrent);
	}
	static void Activity (TorrentsTunnel & tunnel, bool stopped, bool recovering)
	{
		tunnel.m_Stopping = stopped;
		tunnel.m_StartupRecoveryPending = recovering;
	}
	static void Finish (TorrentsTunnel & tunnel)
	{
		tunnel.m_Stopping = true;
		tunnel.m_Torrents.clear ();
		tunnel.m_AdminState.clear ();
	}
};

struct TorrentTimerTestAccess
{
	using Slot = TorrentsTunnel::TimerSlot;
	using Action = TorrentsTunnel::TimerAction;
	using Callback = TorrentsTunnel::TimerCallback;
	static Callback Timer (TorrentsTunnel & tunnel, Slot slot, Action action)
	{
		return tunnel.MakeTimerCallback (slot, std::move (action));
	}
	static void Stop (TorrentsTunnel & tunnel)
	{
		tunnel.m_Stopping.store (true, std::memory_order_release);
		++tunnel.m_TransferGeneration;
	}
	static void Restart (TorrentsTunnel & tunnel)
	{
		tunnel.m_Stopping.store (false, std::memory_order_release);
		++tunnel.m_TransferGeneration;
	}
	static bool IsStopping (const TorrentsTunnel & tunnel)
	{
		return tunnel.m_Stopping.load (std::memory_order_acquire);
	}
	static bool HasStorageWorkers (const TorrentsTunnel & tunnel)
	{
		return static_cast<bool> (tunnel.m_StorageWorker) || static_cast<bool> (tunnel.m_DHTStorageWorker);
	}
};
}

// The size constant must be computed in 64 bits even on ILP32, where
// the product would otherwise wrap to zero. The piece and piece-count
// bounds match Java I2PSnark Storage.java.
static_assert (MAX_PIECE_LENGTH == 64ULL * 1024 * 1024, "limit must match Java I2PSnark");
static_assert (MAX_NUM_TORRENT_PIECES == 64ULL * 1024, "limit must match Java I2PSnark");
static_assert (MAX_TORRENT_LENGTH == (uint64_t { 4 } << 40), "limit must stay at 4 TiB");
static_assert (MAX_TORRENT_LENGTH > std::numeric_limits<uint32_t>::max (), "limit must exceed 32-bit size_t");

namespace
{
template <class Predicate> void WaitForRPC (Predicate predicate)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!predicate ())
	{
		assert (std::chrono::steady_clock::now () < deadline);
		std::this_thread::yield ();
	}
}

std::string ReadClosedRPC (boost::asio::ip::tcp::socket & socket)
{
	socket.non_blocking (true);
	std::string response;
	WaitForRPC (
		[&] ()
		{
			char buffer[1024];
			boost::system::error_code error;
			auto count = socket.read_some (boost::asio::buffer (buffer), error);
			response.append (buffer, count);
			assert (response.size () < 65536);
			if (error == boost::asio::error::would_block || error == boost::asio::error::try_again) return false;
			if (!error) return false;
			assert (error == boost::asio::error::eof || error == boost::asio::error::connection_reset);
			return true;
		});
	return response;
}

void TestRPCAdmissionAndRestart ()
{
	boost::asio::io_context clientService;
	TorrentsRPCServer server ("127.0.0.1", 0);
	server.AddTunnel ("", nullptr, true, "user", "private-marker");
	assert (server.GetAuth ("/rpc").first && server.GetAuth ("/rpc/").first);
	server.AddTunnel ("", nullptr, false);
	assert (!server.GetAuth ("/rpc").first && server.GetAuth ("/rpc/").second.empty ());
	const auto endpoint = server.GetEndpoint ();
	server.Start ();
	server.Start (); // repeated start must not create another accept chain
	std::vector<boost::asio::ip::tcp::socket> clients;
	for (size_t i = 0; i < TorrentsRPCServer::MAX_SESSIONS; ++i)
	{
		clients.emplace_back (clientService);
		clients.back ().connect (endpoint);
		// Count publication, rather than a sleep, synchronizes admission.
		WaitForRPC ([&] { return server.GetSessionCount () == i + 1; });
	}
	boost::asio::ip::tcp::socket excess (clientService);
	excess.connect (endpoint);
	assert (ReadClosedRPC (excess).empty ());
	assert (server.GetSessionCount () == TorrentsRPCServer::MAX_SESSIONS);
	server.Stop ();
	assert (server.GetSessionCount () == 0);
	for (auto & client : clients) assert (ReadClosedRPC (client).empty ());
	server.Stop ();
	server.Start ();
	boost::asio::ip::tcp::socket restarted (clientService);
	restarted.connect (endpoint);
	const std::string request = "GET /rpc HTTP/1.1\r\nHost: localhost\r\n\r\n";
	boost::asio::write (restarted, boost::asio::buffer (request));
	assert (ReadClosedRPC (restarted).find ("405") != std::string::npos);
	WaitForRPC ([&] { return server.GetSessionCount () == 0; });
	server.Stop ();

	boost::asio::ip::tcp::socket orphan (clientService);
	{
		TorrentsRPCServer scoped ("127.0.0.1", 0);
		scoped.Start ();
		orphan.connect (scoped.GetEndpoint ());
		WaitForRPC ([&] { return scoped.GetSessionCount () == 1; });
	} // destruction must close accepted sockets and queued completions
	assert (ReadClosedRPC (orphan).empty ());
}

std::string RpcPost (std::string_view body)
{
	return "POST /rpc HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: "
		+ std::to_string (body.size ()) + "\r\n\r\n" + std::string (body);
}

std::string Bytes (std::string_view value)
{
	return std::to_string (value.size ()) + ":" + std::string (value);
}

std::string Dict (std::initializer_list<std::pair<std::string, std::string>> items)
{
	std::string result ("d");
	for (const auto & [key, value] : items)
	{
		result += Bytes (key);
		result += value;
	}
	result += "e";
	return result;
}

std::string MakeSingleFileTorrent ()
{
	std::string hashes (SHA_DIGEST_LENGTH, 'A');
	return Dict ({ { "announce", Bytes ("http://tracker.i2p/announce") },
		{ "info",
			Dict ({ { "length", "i16384e" }, { "name", Bytes ("file.bin") }, { "piece length", "i16384e" },
				{ "pieces", Bytes (hashes) } }) } });
}

std::string MakeTorrentFromInfo (const std::string & info)
{
	return Dict ({ { "announce", Bytes ("http://tracker.i2p/announce") }, { "info", info } });
}

std::string MakeTorrentInfoWithSize (size_t target)
{
	const std::string hashes (SHA_DIGEST_LENGTH, 'A');
	const auto make = [&] (size_t payload)
	{
		return Dict (
			{ { "length", "i16384e" }, { "name", Bytes ("file.bin") }, { "pad", Bytes (std::string (payload, 'z')) },
				{ "piece length", "i16384e" }, { "pieces", Bytes (hashes) } });
	};
	size_t payload = target;
	for (unsigned i = 0; i < 16; ++i)
	{
		const auto encoded = make (payload);
		if (encoded.size () == target) return encoded;
		const auto overhead = encoded.size () - payload;
		assert (overhead < target);
		const auto next = target - overhead;
		if (next == payload) return encoded;
		payload = next;
	}
	assert (false);
	return { };
}

std::string StringList (std::initializer_list<std::string_view> items)
{
	std::string result ("l");
	for (const auto & item : items) result += Bytes (item);
	result += "e";
	return result;
}

std::string MakeMultiFileTorrent (std::string_view name, std::initializer_list<std::string_view> pathComponents,
	size_t fileLength = 16384, size_t numPieces = 1)
{
	std::string hashes (numPieces * SHA_DIGEST_LENGTH, 'A');
	auto file
		= Dict ({ { "length", "i" + std::to_string (fileLength) + "e" }, { "path", StringList (pathComponents) } });
	return Dict ({ { "info",
		Dict ({ { "files", "l" + file + "e" }, { "name", Bytes (name) }, { "piece length", "i16384e" },
			{ "pieces", Bytes (hashes) } }) } });
}

std::string MakePaddingTorrent (std::string_view name)
{
	std::string hashes (4 * SHA_DIGEST_LENGTH, 'A');
	auto file = [] (std::string_view path, size_t length, bool padding)
	{
		std::string fields ("d");
		if (padding) fields += Bytes ("attr") + Bytes ("p");
		fields += Bytes ("length") + "i" + std::to_string (length) + "e";
		fields += Bytes ("path") + StringList ({ path });
		fields += "e";
		return fields;
	};
	const auto files = "l" + file ("real.bin", 32768, false) + file ("padding.bin", 16384, true)
		+ file ("last.bin", 16384, false) + "e";
	return Dict ({ { "announce", Bytes ("http://tracker.i2p/announce") },
		{ "info",
			Dict ({ { "files", files }, { "name", Bytes (name) }, { "piece length", "i16384e" },
				{ "pieces", Bytes (hashes) } }) } });
}

std::string HashToBytes (std::string_view value)
{
	Torrent::InfoHash hash;
	assert (SHA1 (reinterpret_cast<const uint8_t *> (value.data ()), value.size (), hash.data ()));
	return std::string (reinterpret_cast<const char *> (hash.data ()), hash.size ());
}

std::string MakePaddingPieceTorrent ()
{
	auto file = [] (std::string_view path, size_t length, bool padding)
	{
		std::string fields ("d");
		if (padding) fields += Bytes ("attr") + Bytes ("p");
		fields += Bytes ("length") + "i" + std::to_string (length) + "e";
		fields += Bytes ("path") + StringList ({ path });
		fields += "e";
		return fields;
	};
	const std::string zero8 (8192, '\0'), zero4 (4096, '\0');
	const std::string zeros16 (MIN_PIECE_LENGTH, '\0');
	const std::string piece0 = std::string (8192, 'a') + zero8;
	const std::string piece1 = zeros16;
	const std::string piece2 = std::string (8192, 'c') + zero4;
	const std::string hashes = HashToBytes (piece0) + HashToBytes (piece1) + HashToBytes (piece2);
	const auto files = "l" + file ("real1.bin", 8192, false) + file ("pad-mixed.bin", 8192, true)
		+ file ("pad-whole.bin", 16384, true) + file ("real2.bin", 8192, false) + file ("pad-tail.bin", 4096, true)
		+ "e";
	return Dict ({ { "announce", Bytes ("http://tracker.i2p/announce") },
		{ "info",
			Dict ({ { "files", files }, { "name", Bytes ("padding-contract") }, { "piece length", "i16384e" },
				{ "pieces", Bytes (hashes) } }) } });
}

std::filesystem::path MakeTempDir ()
{
	auto base = std::filesystem::temp_directory_path ();
	std::error_code ec;
	for (unsigned i = 0; i < 1000; i++)
	{
		auto candidate = base / ("i2pd-torrent-security-" + std::to_string (i));
		if (std::filesystem::create_directory (candidate, ec)) return candidate;
		ec.clear ();
	}
	assert (false);
	return { };
}

struct TempDir
{
	std::filesystem::path path;
	~TempDir ()
	{
		std::error_code ec;
		std::filesystem::remove_all (path, ec);
	}
};

void TestI2PTrackerHostValidation ()
{
	assert (IsI2PTrackerHost ("tracker.i2p"));
	assert (IsI2PTrackerHost ("tracker.example.i2p"));
	assert (IsI2PTrackerHost ("TRACKER.I2P")); // host names are case-insensitive
	assert (!IsI2PTrackerHost ("tracker.example"));
	assert (!IsI2PTrackerHost ("tracker.i2p.example"));
	assert (!IsI2PTrackerHost ("tracker.i2p."));
	assert (!IsI2PTrackerHost (".i2p"));
	assert (!IsI2PTrackerHost ("tracker..i2p"));
	assert (!IsI2PTrackerHost ("tracker.i2p/path"));
	assert (!IsI2PTrackerHost ("tracker.i2p:80"));
	assert (!IsI2PTrackerHost ("user@tracker.i2p"));
	assert (!IsI2PTrackerHost (std::string ("tracker.i2p\0evil", 16)));
}

// A peer-selected offset/length must never be able to index outside the
// piece block map or wrap the bounds check.
void TestPieceBlockBounds ()
{
	uint8_t hash[SHA_DIGEST_LENGTH] = { };
	{
		Piece piece (16384, hash);
		auto [offset, len] = piece.GetNextBlockToRequest ();
		assert (offset == 0 && len == 16384);
		std::vector<uint8_t> block (len, 0x42);
		piece.BlockReceived (block.data (), block.size (), offset);
		assert (piece.IsComplete ());
	}
	{
		Piece piece (16384, hash);
		auto [offset, len] = piece.GetNextBlockToRequest ();
		assert (len == 16384);
		uint8_t block[8] = { };
		// Offset beyond the piece would wrap `offset + len` on a 32-bit
		// size_t in the old code.
		piece.BlockReceived (block, sizeof (block), std::numeric_limits<size_t>::max () - 4);
		assert (!piece.IsComplete ());
		// Length beyond the piece and an offset exactly at the end.
		piece.BlockReceived (block, len + 1, offset);
		assert (!piece.IsComplete ());
		piece.BlockReceived (block, 1, piece.GetSize ());
		assert (!piece.IsComplete ());
		// A NULL source must be ignored rather than dereferenced.
		piece.BlockReceived (nullptr, 1, 0);
		assert (!piece.IsComplete ());
		// A one-byte response for a requested 16 KiB block must not mark the
		// whole block available (which would expose uninitialised heap).
		uint8_t partial[1] = { 0x42 };
		piece.BlockReceived (partial, sizeof (partial), offset);
		assert (!piece.HasBlock (offset));
		assert (!piece.IsComplete ());
	}
}

// A block is accepted only while the torrent is running and only when
// the peer-supplied offset/length is a non-empty, in-range slice of the
// actual piece. The helper uses the piece size, not the nominal piece
// length, so the short final piece is handled without accepting bytes
// beyond it.
void TestCanAcceptPieceBlock ()
{
	// 20000 bytes at a 16 KiB piece length produces a 16384-byte first
	// piece
	// and a 3616-byte final piece.
	Torrent torrent (MakeMultiFileTorrent ("block-bounds", { "file.bin" }, 20000, 2));
	assert (torrent.GetError () == eTorrentErrorNoError);
	assert (torrent.GetNumPieces () == 2);
	assert (torrent.GetPiece (0).GetSize () == 16384);
	assert (torrent.GetPiece (1).GetSize () == 3616);
	assert (!torrent.IsStopped ());

	// Running: valid full and final-piece blocks are accepted.
	assert (torrent.CanAcceptPieceBlock (0, 0, 16384));
	assert (torrent.CanAcceptPieceBlock (0, 0, 1));
	assert (torrent.CanAcceptPieceBlock (1, 0, 3616));
	assert (torrent.CanAcceptPieceBlock (1, 3615, 1));

	// Running: empty, out-of-index, cross-boundary and wrapping ranges are
	// rejected by the same helper used by HandlePieceMsg.
	assert (!torrent.CanAcceptPieceBlock (0, 0, 0));
	assert (!torrent.CanAcceptPieceBlock (2, 0, 1));
	assert (!torrent.CanAcceptPieceBlock (0, 0, 16385));
	assert (!torrent.CanAcceptPieceBlock (0, 16384, 1));
	assert (!torrent.CanAcceptPieceBlock (0, 16383, 2));
	assert (!torrent.CanAcceptPieceBlock (1, 0, 3617));
	assert (!torrent.CanAcceptPieceBlock (1, 3616, 1));
	assert (!torrent.CanAcceptPieceBlock (0, std::numeric_limits<size_t>::max () - 4, 8));

	// Stopped: even a perfectly bounded block is rejected, and resuming
	// restores the bounds-only decision.
	torrent.SetStopped (true);
	assert (torrent.IsStopped ());
	assert (!torrent.CanAcceptPieceBlock (0, 0, 16384));
	assert (!torrent.CanAcceptPieceBlock (1, 0, 3616));
	torrent.SetStopped (false);
	assert (!torrent.IsStopped ());
	assert (torrent.CanAcceptPieceBlock (0, 0, 16384));
}

// A 65535-byte payload plus its 4-byte prefix does not fit in the
// receive buffer. It must be rejected before it is stored as
// m_NextMsgLength, which would otherwise wait forever for bytes that
// cannot be buffered.
void TestPeerMessageFraming ()
{
	static_assert (MAX_PEER_MSG_LEN + 4 == PEER_CONNECTION_RECEIVE_BUFFER_SIZE);
	assert (IsPeerMessageLengthAllowed (0)); // keep-alive
	assert (IsPeerMessageLengthAllowed (MAX_PEER_MSG_LEN));
	assert (!IsPeerMessageLengthAllowed (MAX_PEER_MSG_LEN + 1));
	assert (!IsPeerMessageLengthAllowed (65535));
	assert (!IsPeerMessageLengthAllowed (std::numeric_limits<uint32_t>::max ()));
}

// A complete piece whose bytes do not match the metainfo hash must be
// turned back into a Missing block map, not left complete with corrupt
// data. Reset() of a complete piece has the same contract so it can be
// downloaded again.
void TestPieceRequestRelease ()
{
	std::vector<uint8_t> block (2 * 16384, 0x33);
	uint8_t hash[SHA_DIGEST_LENGTH];
	SHA1 (block.data (), block.size (), hash);
	Piece piece (block.size (), hash);
	auto first = piece.GetNextBlockToRequest ();
	auto second = piece.GetNextBlockToRequest ();
	assert (std::get<0> (first) == 0 && std::get<0> (second) == 16384);
	const auto epoch = piece.GetBlockEpoch ();
	piece.ReleaseBlock (std::get<0> (first), epoch);
	auto released = piece.GetNextBlockToRequest ();
	assert (std::get<0> (released) == 0);
	piece.ReleaseBlock (std::get<0> (released), epoch);
	piece.ReleaseBlock (std::get<0> (second), epoch);
	assert (!piece.IsRequested ());
	auto [offset, len] = piece.GetNextBlockToRequest ();
	piece.BlockReceived (block.data (), len, offset);
	assert (piece.HasBlock (offset));
	assert (!piece.GetUploadEpoch (offset, len));
	auto [lastOffset, lastLen] = piece.GetNextBlockToRequest ();
	piece.BlockReceived (block.data () + lastOffset, lastLen, lastOffset);
	assert (piece.GetUploadEpoch (offset, len) == piece.GetBlockEpoch ());
	assert (!piece.GetUploadEpoch (piece.GetSize (), 1));
	piece.MarkPendingVerification ();
	assert (!piece.GetUploadEpoch (offset, len));
}

void TestPieceCorruptionAndReset ()
{
	std::vector<uint8_t> good (16384, 0x42);
	uint8_t hash[SHA_DIGEST_LENGTH];
	SHA1 (good.data (), good.size (), hash);

	{
		Piece piece (16384, hash);
		auto [offset, len] = piece.GetNextBlockToRequest ();
		assert (offset == 0 && len == good.size ());
		std::vector<uint8_t> wrong (len, 0x43);
		piece.BlockReceived (wrong.data (), wrong.size (), offset);
		assert (piece.IsComplete ());
		assert (!piece.VerifyHash ());
		assert (!piece.IsVerified ());

		piece.MarkCorrupt ();
		assert (!piece.IsComplete ());
		assert (!piece.HasBlock (0));
		auto [nextOffset, nextLen] = piece.GetNextBlockToRequest ();
		assert (nextLen == good.size ()); // downloadable again
		piece.BlockReceived (good.data (), good.size (), nextOffset);
		assert (piece.IsComplete ());
		assert (piece.VerifyHash ());
		assert (piece.IsVerified ());

		// Eviction keeps completion and the verification record (the disk
		// bytes were verified); Reset() forgets both.
		piece.ReleaseData ();
		assert (piece.IsComplete ());
		assert (!piece.HasData ());
		assert (piece.IsVerified ());
	}

	{
		Piece piece (16384, hash);
		auto [offset, len] = piece.GetNextBlockToRequest ();
		piece.BlockReceived (good.data (), good.size (), offset);
		assert (piece.IsComplete ());
		assert (piece.VerifyHash ());
		piece.Reset ();
		assert (!piece.IsComplete ());
		assert (!piece.IsVerified ());
		assert (!piece.HasBlock (0));
		auto [nextOffset, nextLen] = piece.GetNextBlockToRequest ();
		assert (nextLen == good.size ());
		(void)nextOffset;
	}
}

// A resume bitfield is unverified input. Applying it may keep complete
// pieces,
// but it must not make AreAllPiecesVerified() true, and an individual
// corrupt
// piece must remain recoverable.
void TestCorruptResumeBitfield ()
{
	Torrent torrent (MakeMultiFileTorrent ("resume-corrupt", { "file.bin" }, 32768, 2));
	assert (torrent.GetError () == eTorrentErrorNoError);
	std::vector<uint8_t> allOnes (1, 0xC0);
	assert (torrent.ApplyBitfield (allOnes));
	assert (!torrent.IsComplete ()); // Torrent-level completion is separate
	assert (!torrent.AreAllPiecesVerified ());

	auto [bitfield, have] = torrent.CreateBitfield ();
	// The tri-state is compared the way the engine itself reads it
	// (Torrent::SaveTorrentResumeFile): `indeterminate()` plus an explicit
	// boolean conversion. A tribool `!= false` yields another tribool, so
	// an indeterminate value would silently satisfy a `!= false` test. The
	// two conditions are split so a failure names the state that was seen.
	assert (!boost::logic::indeterminate (have));
	assert (static_cast<bool> (have));
	// Two pieces occupy the two high bits; unused tail bits stay zero.
	assert (bitfield.size () == 1 && bitfield[0] == 0xC0);

	torrent.GetPiece (0).MarkCorrupt ();
	assert (!torrent.GetPiece (0).IsComplete ());
	assert (!torrent.AreAllPiecesVerified ());
	auto [repaired, repairedHave] = torrent.CreateBitfield ();
	assert (repaired.size () == 1);
	assert (repaired[0] == 0x40); // first piece is Missing again
	assert (boost::logic::indeterminate (repairedHave));
}

// GetInfo() used to return a fresh copy of up to 20 MiB per ut_metadata
// request. It must expose the stored metadata by reference.
void TestInfoIsNotCopied ()
{
	Torrent torrent (MakeSingleFileTorrent ());
	assert (torrent.GetError () == eTorrentErrorNoError);
	const auto & first = torrent.GetInfo ();
	const auto & second = torrent.GetInfo ();
	assert (&first == &second);
	assert (!first.empty ());

	// Bitfields from a peer are indexed only up to the local piece count.
	torrent.SetComplete ();
	boost::dynamic_bitset<> oversized (torrent.GetNumPieces () + 8);
	oversized.set ();
	assert (!torrent.HasIncompletePieces (oversized));
	torrent.ApplyPeerRemoteBitfield (oversized);
}

void CheckMetadataAdvertisement (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent,
	bool expectedUtMetadata, std::optional<size_t> expectedMetadataSize)
{
	std::vector<std::vector<uint8_t>> frames;
	auto peer = std::make_shared<PeerConnection> (tunnel.shared_from_this (), nullptr, torrent);
	TorrentInboundAcceptTestAccess::ObserveWrites (
		*peer, [&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); });
	TorrentInboundAcceptTestAccess::SendExtendedHandshake (*peer);
	assert (frames.size () == 1);
	const auto & frame = frames.front ();
	assert (frame.size () > 6 && frame[4] == eMessageTypeExtended && frame[5] == 0);
	const std::string payload (frame.begin () + 6, frame.end ());
	const auto [fields, consumed] = ExtractDictionary (payload);
	assert (consumed == payload.size ());
	const auto extensionsIt = fields.find ("m");
	assert (extensionsIt != fields.end ());
	const auto [extensions, extensionBytes] = ExtractDictionary (extensionsIt->second);
	assert (extensionBytes == extensionsIt->second.size ());
	assert ((extensions.find ("ut_metadata") != extensions.end ()) == expectedUtMetadata);
	const auto sizeIt = fields.find ("metadata_size");
	if (!expectedMetadataSize)
	{
		assert (sizeIt == fields.end ());
		return;
	}
	assert (sizeIt != fields.end ());
	const auto [metadataSize, sizeBytes] = ExtractInteger (sizeIt->second);
	assert (sizeBytes == sizeIt->second.size ());
	assert (metadataSize == static_cast<int64_t> (*expectedMetadataSize));
}

void TestPeerMetadataCeilingSplit ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("peer-metadata-limits", destination, dir.path.string (), "", false);

	const auto oversizedContent = MakeTorrentFromInfo (MakeTorrentInfoWithSize (MAX_PEER_METADATA_SIZE + 1));
	auto oversized = std::make_shared<Torrent> (oversizedContent);
	assert (oversized->GetError () == eTorrentErrorNoError && oversized->IsValid ());
	assert (oversized->GetInfo ().size () == MAX_PEER_METADATA_SIZE + 1);
	assert (oversized->GetInfo ().size () <= MAX_TORRENT_METADATA_SIZE);
	const auto preview = Torrent::PreviewMetainfo (oversizedContent);
	assert (preview && preview->length == 16384);

	std::vector<std::vector<uint8_t>> frames;
	const auto observe
		= [&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); };
	auto peer = std::make_shared<PeerConnection> (tunnel, nullptr, oversized);
	TorrentInboundAcceptTestAccess::ObserveWrites (*peer, observe);
	TorrentInboundAcceptTestAccess::EstablishPeer (*peer, "fixture-peer");
	TransferBudget budget;
	TorrentInboundAcceptTestAccess::ReplyMetadata (*peer, 0, budget);
	assert (frames.empty ());

	auto small = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	assert (small->IsValid () && !small->GetInfo ().empty ());
	assert (small->GetInfo ().size () <= MAX_PEER_METADATA_SIZE);
	auto smallPeer = std::make_shared<PeerConnection> (tunnel, nullptr, small);
	TorrentInboundAcceptTestAccess::ObserveWrites (*smallPeer, observe);
	TorrentInboundAcceptTestAccess::EstablishPeer (*smallPeer, "fixture-peer");
	TorrentInboundAcceptTestAccess::ReplyMetadata (*smallPeer, 0, budget);
	assert (frames.size () == 1);
	assert (frames.front ().size () > 6 && frames.front ()[4] == eMessageTypeExtended && frames.front ()[5] == 1);
	assert (frames.front ().size () >= 6 + small->GetInfo ().size ());

	CheckMetadataAdvertisement (*tunnel, oversized, false, std::nullopt);
	CheckMetadataAdvertisement (*tunnel, small, true, small->GetInfo ().size ());
	auto privateTorrent = Torrent::CreateV1 ("private", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH,
		{ Torrent::InfoHash { } }, { { "http://tracker.i2p/a" } }, true);
	assert (privateTorrent && privateTorrent->IsValid () && privateTorrent->IsPrivate ());
	CheckMetadataAdvertisement (*tunnel, privateTorrent, false, std::nullopt);
	auto magnet = std::make_shared<Torrent> (Torrent::InfoHash { });
	assert (!magnet->IsValid () && magnet->GetInfo ().empty ());
	CheckMetadataAdvertisement (*tunnel, magnet, true, std::nullopt);
}

void TestPeerTerminalDrain ()
{
	using Access = TorrentInboundAcceptTestAccess;
	using StreamAccess = i2p::stream::StreamReceiveTestAccess;
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("peer-drain", destination, dir.path.string (), "", false);
	auto torrent = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	Access::RegisterTorrent (*tunnel, torrent);
	for (const auto status : { i2p::stream::eStreamStatusClosed, i2p::stream::eStreamStatusReset,
			 i2p::stream::eStreamStatusTerminated })
		for (const size_t split : { 2U, 6U })
		{
			auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
			StreamAccess::SetIdentity (*stream, keys.GetPublic ());
			auto peer = std::make_shared<PeerConnection> (tunnel, stream, torrent);
			assert (torrent->AddConnection (peer, 0));
			// Both control and piece writes have their own completion.
			// Their cancellation must not preempt the pending receive.
			Access::Negotiate (*peer, *torrent, false, false);
			assert (peer->IsEstablished ());
			Access::QueuePiece (*peer);

			// Place a final UNCHOKE and HAVE after an ignored extension.
			// The HAVE spans buffers in either its prefix or its index.
			const size_t have = PEER_CONNECTION_RECEIVE_BUFFER_SIZE - split;
			std::vector<uint8_t> bytes (have + 9);
			htobe32buf (bytes.data (), static_cast<uint32_t> (have - 5 - 4));
			bytes[4] = eMessageTypeExtended;
			htobe32buf (bytes.data () + have - 5, 1);
			bytes[have - 1] = eMessageTypeUnchoke;
			htobe32buf (bytes.data () + have, 5);
			bytes[have + 4] = eMessageTypeHave;
			StreamAccess::Queue (*stream, bytes);
			stream->SetStatusForTesting (status);
			Access::CheckDrainOnly (*peer);
			const auto queued = stream->GetReceiveQueueSize ();
			Access::StartRead (*peer);
			assert (queued && stream->GetReceiveQueueSize () == queued && !peer->IsPieceAvailable (0));
			i2p::test::DrainReadyHandlers (service);
			assert (!stream->GetReceiveQueueSize () && !peer->IsChoked () && peer->IsPieceAvailable (0));
			assert (!peer->GetStream () && torrent->GetConnections ().empty ());
		}
	TorrentDiscoveryTestAccess::Finish (*tunnel);
}

void TestMagnetFastNegotiation ()
{
	using Access = TorrentInboundAcceptTestAccess;
	// A display hint cannot repair a missing name in a hash-matching
	// BEP 9 response. Preview, ordinary import and the live magnet
	// path must all reject that same dictionary.
	const auto nameless = Dict ({ { "length", "i16384e" }, { "piece length", "i16384e" },
		{ "pieces", Bytes (std::string (SHA_DIGEST_LENGTH, 'A')) } });
	const auto invalid = MakeTorrentFromInfo (nameless);
	assert (!Torrent::PreviewMetainfo (invalid));
	const Torrent rejected (invalid);
	assert (rejected.GetError () == eTorrentErrorMalformedMetaInfo && !rejected.IsValid ());
	Torrent pending (rejected.GetInfoHash ());
	pending.SetName ("display.bin");
	assert (pending.ParseInfo (nameless) == nameless.size () && pending.GetInfoHash () == rejected.GetInfoHash ());
	assert (pending.GetError () == eTorrentErrorMalformedMetaInfo && pending.IsStopped () && !pending.IsValid ());
	assert (pending.GetName ().empty () && pending.GetFiles ().empty () && !pending.GetNumPieces ());

	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("magnet-fast", destination, dir.path.string (), "", false);
	const auto makeStream = [&]
	{
		auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
		i2p::stream::StreamReceiveTestAccess::SetIdentity (*stream, keys.GetPublic ());
		return stream;
	};
	const auto drain = [&]
	{
		for (unsigned pass = 0; pass < 16; ++pass)
		{
			i2p::test::DrainReadyHandlers (tunnel->GetDiskIOService ());
			i2p::test::DrainReadyHandlers (service);
		}
	};
	std::vector<std::vector<uint8_t>> frames;
	const auto observe
		= [&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); };
	const auto checkOffer = [&frames] (bool fast)
	{
		assert (frames.size () >= 2 && frames[0].size () == HANDSHAKE_MSG_LENGTH);
		assert ((frames[0][25] & 0x10) != 0 && ((frames[0][27] & 0x04) != 0) == fast);
		assert (frames[1].size () > 6 && frames[1][4] == eMessageTypeExtended && frames[1][5] == 0);
	};
	const Torrent source (MakeSingleFileTorrent ());
	assert (source.IsValid () && source.GetNumPieces () == 1);
	const auto & info = source.GetInfo ();
	auto [magnet, id] = tunnel->AddMagnet (ToHexString (source.GetInfoHash ()));
	assert (magnet && id > 0 && !magnet->IsValid ());
	drain ();

	// Missing metadata_size queues Close(). Ignore the INTERESTED in
	// that same read and leave the next read's bytes in the stream.
	const auto extensions = Dict ({ { "ut_metadata", "i1e" } });
	const auto noSize = std::string (1, '\0') + Dict ({ { "m", extensions } });
	auto stream = makeStream ();
	auto incapable = std::make_shared<PeerConnection> (tunnel, stream, magnet);
	assert (magnet->AddConnection (incapable, 0));
	Access::ObserveWrites (*incapable, observe);
	Access::Negotiate (*incapable, *magnet, false);
	assert (incapable->IsEstablished () && frames.size () == 2);
	std::vector<uint8_t> batch (PEER_CONNECTION_RECEIVE_BUFFER_SIZE + 4);
	htobe32buf (batch.data (), static_cast<uint32_t> (noSize.size () + 1));
	batch[4] = eMessageTypeExtended;
	std::memcpy (batch.data () + 5, noSize.data (), noSize.size ());
	const auto interested = 5 + noSize.size ();
	htobe32buf (batch.data () + interested, 1);
	batch[interested + 4] = eMessageTypeInterested;
	i2p::stream::StreamReceiveTestAccess::Queue (*stream, batch);
	Access::StartRead (*incapable);
	drain ();
	assert (!incapable->GetStream () && !incapable->IsRemoteInterested ());
	assert (stream->GetReceiveQueueSize () && frames.size () == 2 && magnet->GetConnections ().empty ());
	frames.clear ();

	// I2PSnark PeerConnectionOut sends HAVE_ALL to a Fast peer when
	// complete. Our magnet must solicit a regular bitfield instead.
	auto receiver = std::make_shared<PeerConnection> (tunnel, makeStream (), magnet);
	assert (magnet->AddConnection (receiver, 0));
	Access::ObserveWrites (*receiver, observe);
	Access::Negotiate (*receiver, *magnet, true);
	assert (receiver->IsEstablished () && !Access::Fast (*receiver));
	checkOffer (false);
	assert (frames.size () == 2);
	const auto size = CreateInteger (static_cast<int64_t> (info.size ()));
	const auto offer = std::string (1, '\0') + Dict ({ { "m", extensions }, { "metadata_size", size } });
	const auto request = std::string (1, '\1') + Dict ({ { "msg_type", "i0e" }, { "piece", "i0e" } });
	const auto data = std::string (1, '\1')
		+ Dict ({ { "msg_type", "i1e" }, { "piece", "i0e" }, { "total_size", size } })
		+ std::string (info.begin (), info.end ());
	Access::Receive (*receiver, eMessageTypeExtended, offer);
	Access::Receive (*receiver, eMessageTypeBitfield, "\x80");
	assert (receiver->IsEstablished () && !receiver->IsRemoteBitfieldReceived ());
	assert (frames.size () == 3 && frames[2].size () == 5 + request.size () && frames[2][4] == eMessageTypeExtended);
	assert (std::string (frames[2].begin () + 5, frames[2].end ()) == request);
	Access::Receive (*receiver, eMessageTypeExtended, data);
	assert (!receiver->GetStream () && magnet->IsValid () && magnet->GetInfo () == info);
	assert (magnet->GetInfoHash () == source.GetInfoHash () && magnet->GetConnections ().empty ());
	drain ();

	// A fresh connection with a known piece count may negotiate Fast.
	frames.clear ();
	auto reconnected = std::make_shared<PeerConnection> (tunnel, makeStream ());
	Access::ObserveWrites (*reconnected, observe);
	Access::Negotiate (*reconnected, *magnet, true);
	assert (reconnected->IsEstablished () && Access::Fast (*reconnected));
	checkOffer (true);
	assert (frames.size () == 3 && frames[2].size () == 5 && frames[2][4] == eMessageTypeHaveNone);
	Access::Receive (*reconnected, eMessageTypeHaveAll);
	assert (reconnected->IsRemoteSeed () && reconnected->IsInterested ());
	Access::Disconnect (*reconnected);

	// Reverse direction. A Java magnet offers BEP 10 without Fast or
	// metadata_size. It can obtain our exact verified info dictionary.
	frames.clear ();
	auto sender = std::make_shared<PeerConnection> (tunnel, makeStream ());
	Access::ObserveWrites (*sender, observe);
	Access::Negotiate (*sender, *magnet, false);
	assert (sender->IsEstablished () && !Access::Fast (*sender));
	checkOffer (true);
	assert (frames.size () == 2);
	Access::Receive (*sender, eMessageTypeExtended, noSize);
	Access::Receive (*sender, eMessageTypeExtended, request);
	assert (frames.size () == 3 && frames[2].size () == 5 + data.size () && frames[2][4] == eMessageTypeExtended);
	assert (std::string (frames[2].begin () + 5, frames[2].end ()) == data);
	Access::Disconnect (*sender);

	// A plain BEP 3 peer never opted into extension handshakes or
	// comment updates, even if it sends an unsolicited extension frame.
	frames.clear ();
	auto plain = std::make_shared<PeerConnection> (tunnel, makeStream ());
	Access::ObserveWrites (*plain, observe);
	Access::Negotiate (*plain, *magnet, false, false);
	assert (plain->IsEstablished () && frames.size () == 1);
	Access::Receive (*plain, eMessageTypeExtended, offer);
	Access::Receive (*plain, eMessageTypeExtended, request);
	plain->RefreshComments ();
	assert (frames.size () == 1);
	Access::Disconnect (*plain);

	// Match Peer.handshake's self-connection check before admission.
	frames.clear ();
	auto loop = std::make_shared<PeerConnection> (tunnel, makeStream ());
	Access::ObserveWrites (*loop, observe);
	Access::EchoHandshake (*loop, *magnet);
	assert (!loop->GetStream () && frames.empty () && magnet->GetConnections ().empty ());

	// A posted close revokes an outstanding read immediately, even
	// before the service has delivered the termination callback.
	auto closing = std::make_shared<PeerConnection> (tunnel, makeStream ());
	Access::ObserveWrites (*closing, observe);
	closing->Close ();
	Access::CompleteHandshakeRead (*closing, *magnet);
	assert (!closing->GetStream () && frames.empty () && magnet->GetConnections ().empty ());

	// A delayed reply cannot bind a dial to a different registration
	// merely because the same info hash was imported again.
	frames.clear ();
	auto stale = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	assert (stale->GetInfoHash () == magnet->GetInfoHash ());
	auto dial = std::make_shared<PeerConnection> (tunnel, makeStream (), stale);
	assert (stale->AddConnection (dial, 0));
	Access::ObserveWrites (*dial, observe);
	Access::Negotiate (*dial, *stale, true);
	assert (!dial->GetStream () && frames.size () == 1);
	assert (stale->GetConnections ().empty () && magnet->GetConnections ().empty ());
	drain ();
	TorrentDiscoveryTestAccess::Finish (*tunnel);
}

void TestLocalHttpMetainfoCeiling ()
{
	const auto accepted = [] (size_t bodySize, size_t limit)
	{
		TorrentHttpReader::Parser parser;
		parser.eager (true);
		parser.body_limit (limit);
		const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string (bodySize) + "\r\n\r\n"
			+ std::string (bodySize, 'x');
		boost::system::error_code ec;
		const auto used = parser.put (boost::asio::buffer (response), ec);
		return !ec && used == response.size () && TorrentHttpReader::Valid (parser);
	};
	assert (accepted (MAX_PEER_METADATA_SIZE + 1, MAX_TORRENT_METADATA_SIZE));
	assert (accepted (MAX_TORRENT_METADATA_SIZE, MAX_TORRENT_METADATA_SIZE));
	assert (!accepted (MAX_TORRENT_METADATA_SIZE + 1, MAX_TORRENT_METADATA_SIZE + 1));
	assert (!accepted (MAX_TORRENT_METADATA_SIZE + 1, MAX_TORRENT_METADATA_SIZE));
}

void TestRoutingTableOwnership ()
{
	NodeID ourNode { };
	RoutingTable table (ourNode);
	assert (table.GetNumBuckets () == 1);

	auto addNode = [&table] (uint8_t first, uint8_t last)
	{
		NodeID id { };
		id[0] = first;
		id[19] = last;
		i2p::data::IdentHash peer { };
		peer[0] = first;
		// One node ID per destination reference: the table caps a peer at two
		// nodes, so the bucket-split fixture needs a distinct peer per node.
		peer[1] = last;
		return table.AddNode (std::make_shared<Node> (id, peer, 0));
	};

	// Force a split of the first bucket. All nodes sort above the middle
	// ID and move into the new bucket while our own node stays below it.
	for (uint8_t i = 0; i < MAX_BUCKET_CAPACITY; i++) assert (addNode (0x80, i));
	assert (table.GetNumBuckets () == 1);
	assert (addNode (0x80, static_cast<uint8_t> (MAX_BUCKET_CAPACITY + 1)) == nullptr);
	assert (table.GetNumBuckets () == 2);
	assert (table.GetNumNodes () == MAX_BUCKET_CAPACITY);

	// Expiring every node must leave a valid, empty head bucket behind.
	table.DeleteExpiredNodes (std::numeric_limits<uint64_t>::max ());
	assert (table.GetNumNodes () == 0);
	assert (table.GetNumBuckets () >= 1);
}

void TestDHTRequestBounds ()
{
	RequestInfo info (nullptr, 1);
	info.target.fill (0);
	for (size_t i = 0; i < MAX_DHT_REQUEST_NODES + 32; i++)
	{
		NodeID id { };
		id[0] = (uint8_t)(i >> 8);
		id[1] = (uint8_t)i;
		i2p::data::IdentHash peer { };
		info.AddNode (std::make_shared<Node> (id, peer, 0));
	}
	assert (info.nodesToRequest.size () <= MAX_DHT_REQUEST_NODES);
}

void TestDHTPeerBounds ()
{
	DHTTorrent torrent;
	size_t added = 0;
	i2p::data::IdentHash recent;
	for (size_t i = 0; i < MAX_DHT_PEERS_PER_TORRENT + 32; i++)
	{
		i2p::data::IdentHash peer { };
		peer[0] = (uint8_t)(i >> 8);
		peer[1] = (uint8_t)i;
		if (torrent.AddPeer (peer))
		{
			added++;
			recent = peer;
		}
	}
	assert (added == MAX_DHT_PEERS_PER_TORRENT + 32);
	// Re-adding an existing peer refreshes it but does not grow the map.
	assert (!torrent.AddPeer (recent));
	// One reserved slot lets the rendezvous identity publish itself even
	// when remote announcers have filled the normal cap.
	i2p::data::IdentHash local { };
	local[31] = 0x7f;
	assert (torrent.AddPeer (local, false, true));
	// A remote admission into a full cache evicts the oldest remote entry
	// rather than rejecting the new peer or touching the reserved slot.
	i2p::data::IdentHash extra { };
	extra[31] = 0x7e;
	assert (torrent.AddPeer (extra));
	assert (torrent.RemovePeer (local));
	assert (!torrent.RemovePeer (local));
}

void TestExclusivePayloadNames ()
{
	TempDir dir { MakeTempDir () };
	const auto leaf = dir.path / "payload";
	const auto staged = dir.path / "payload.part";
	std::string error;
	assert (WriteFileNoFollow (staged, "test", 4));
	assert (WriteFileNoFollow (leaf, "keep", 4));
	assert (!PromoteFileNoFollow (dir.path, "payload", 4, true));
	assert (!PromoteFileNoFollow (dir.path, "payload", 4));
	assert (std::filesystem::exists (staged));
	std::vector<uint8_t> bytes;
	assert (ReadFileBoundedNoFollow (leaf, 4, bytes, error));
	assert (std::string (bytes.begin (), bytes.end ()) == "keep");
	assert (!RemoveFileNoFollow (dir.path, "payload", error, 3));
	assert (RemoveFileNoFollow (dir.path, "payload", error, 4));
	assert (!PromoteFileNoFollow (dir.path, "payload", 4, true));
	assert (!std::filesystem::exists (leaf));
	assert (!PromoteFileNoFollow (dir.path, "payload", 3));
	assert (PromoteFileNoFollow (dir.path, "payload", 4));
	assert (PromoteFileNoFollow (dir.path, "payload", 4));
	assert (!std::filesystem::exists (staged));
	const auto alias = dir.path / "alias";
	std::filesystem::create_hard_link (leaf, alias);
	assert (!WriteFileNoFollow (alias, "x", 1));
	assert (!WriteFileNoFollow (dir.path, "alias", "x", 1));
	assert (!RemoveFileNoFollow (dir.path, "alias", error, 4));
	assert (std::filesystem::file_size (leaf) == 4);
	std::filesystem::remove (alias);
	assert (ReadFileBoundedNoFollow (leaf, 4, bytes, error));
	assert (std::string (bytes.begin (), bytes.end ()) == "test");
#ifndef _WIN32
	std::filesystem::create_hard_link (leaf, staged);
	assert (!PromoteFileNoFollow (dir.path, "payload", 3, true));
	std::filesystem::create_hard_link (leaf, alias);
	assert (!PromoteFileNoFollow (dir.path, "payload", 4, true));
	assert (std::filesystem::equivalent (staged, alias));
	std::filesystem::remove (alias);
	assert (PromoteFileNoFollow (dir.path, "payload", 4, true));
	assert (!std::filesystem::exists (staged));
	assert (!PromoteFileNoFollow (dir.path, "payload", 4, true));
	TorrentFile file (leaf, 4);
	file.SetIsPart (false);
	const uint8_t sample = 42;
	assert (file.Save (0, &sample, 1));
	std::filesystem::create_hard_link (leaf, alias);
	assert (!file.Save (1, &sample, 1));
#endif
}

void TestTorrentFileIO ()
{
	TempDir dir;
	dir.path = MakeTempDir ();
	// TorrentFile opens an existing ".part" with in|out; the session
	// creates it before any piece is written.
	{
		std::ofstream part (dir.path / "piece.bin.part", std::ofstream::binary);
		assert (part);
	}
	auto file = std::make_shared<TorrentFile> (dir.path / "piece.bin", 16);
	uint8_t written[16];
	for (size_t i = 0; i < sizeof (written); i++) written[i] = (uint8_t)i;
	assert (file->Save (0, written, sizeof (written)));

	uint8_t loaded[16] = { };
	assert (file->Load (0, loaded, sizeof (loaded)));
	assert (!memcmp (written, loaded, sizeof (written)));

	// Reading past the reserved length must be reported as failure instead
	// of silently succeeding with partially initialised data.
	uint8_t extra = 0;
	assert (!file->Load (16, &extra, 1));
	// Offset/length combinations must be bounded without wrapping.
	assert (!file->Load (15, loaded, 2));
	assert (!file->Save (15, written, 2));
	assert (!file->Load (std::numeric_limits<size_t>::max () - 4, &extra, 8));
	assert (!file->Save (std::numeric_limits<size_t>::max () - 4, written, 8));
	// A NULL buffer with a non-zero length is rejected rather than passed
	// to the kernel.
	assert (!file->Load (0, nullptr, 1));
	assert (!file->Save (0, nullptr, 1));

	// A truncated ".part" must make Load fail, not return uninitialised
	// bytes.
	auto truncated = std::make_shared<TorrentFile> (dir.path / "truncated.bin", 16);
	{
		std::ofstream part (dir.path / "truncated.bin.part", std::ofstream::binary);
		part.write ("abc", 3);
	}
	memset (loaded, 0, sizeof (loaded));
	assert (!truncated->Load (0, loaded, sizeof (loaded)));

	// A valid file of the reserved length is still readable.
	{
		std::ofstream part (dir.path / "complete.bin.part", std::ofstream::binary);
		part.write ((const char *)written, sizeof (written));
	}
	auto complete = std::make_shared<TorrentFile> (dir.path / "complete.bin", 16);
	assert (complete->Load (0, loaded, sizeof (loaded)));
	assert (!memcmp (written, loaded, sizeof (written)));

	// A complete piece whose backing file cannot be loaded must be rebuilt
	// as Missing rather than silently remaining complete.
	{
		uint8_t hash[SHA_DIGEST_LENGTH] { };
		assert (SHA1 (written, sizeof (written), hash));
		Piece missingPiece (sizeof (written), hash);
		missingPiece.MarkPendingVerification ();
		const std::atomic<bool> stopping { false };
		const auto epoch = missingPiece.GetBlockEpoch ();
		const std::vector<PieceFileFragment> valid { { complete, 0, 0, sizeof (written) } };
		assert (missingPiece.VerifyPendingPayload (valid, epoch, stopping));
		missingPiece.FinishLocalVerification ();
		assert (missingPiece.IsComplete () && missingPiece.IsVerified ());
		missingPiece.MarkPendingVerification ();
		auto missing = std::make_shared<TorrentFile> (dir.path / "missing.bin", sizeof (written));
		const std::vector<PieceFileFragment> absent { { missing, 0, 0, sizeof (written) } };
		assert (!missingPiece.VerifyPendingPayload (absent, missingPiece.GetBlockEpoch (), stopping));
		missingPiece.MarkCorrupt ();
		assert (!missingPiece.IsComplete ());
		assert (!missingPiece.HasBlock (0));
	}
}

void TestPaddingPayloadContract ()
{
	TempDir dir;
	dir.path = MakeTempDir ();
	const auto metadata = MakePaddingPieceTorrent ();
	const std::string zero8 (8192, '\0'), zero4 (4096, '\0');
	const std::string dataA (8192, 'a'), dataC (8192, 'c');
	const std::string piece0 = dataA + zero8;
	const std::string piece2 = dataC + zero4;
	Torrent torrent (metadata);
	assert (torrent.GetError () == eTorrentErrorNoError && torrent.IsValid ());
	const auto & files = torrent.GetFiles ();
	assert (files.size () == 5);
	assert (!files[0]->IsPadding () && files[1]->IsPadding () && files[2]->IsPadding () && !files[3]->IsPadding ()
		&& files[4]->IsPadding ());
	assert (torrent.GetPiece (1).IsComplete () && torrent.GetPiece (1).IsVerified ());
	assert (!torrent.IsFileComplete (1) && !torrent.IsFileComplete (2) && !torrent.IsFileComplete (4));
	assert (torrent.GetFilesCompleted () == std::vector<size_t> (5, 0));
	const std::vector<std::string> paddingNames { "pad-mixed.bin", "pad-whole.bin", "pad-tail.bin" };
	const auto paddingAbsent = [&]
	{
		for (const auto & name : paddingNames)
		{
			assert (!std::filesystem::exists (dir.path / name));
			assert (!std::filesystem::exists (dir.path / (name + ".part")));
		}
	};
	for (const auto & file : files) assert (file->UpdateFullPath (dir.path));
	assert (files[0]->IsPart () && !files[1]->IsPart () && !files[2]->IsPart () && files[3]->IsPart ()
		&& !files[4]->IsPart ());
	// Direct padding operations never create a path or a .part sibling.
	for (const size_t index : { 1u, 2u, 4u })
	{
		auto & pad = *files[index];
		pad.Open (true);
		assert (!pad.IsOpen ());
		assert (pad.ProbePayload ());
		std::vector<uint8_t> padWrite (static_cast<size_t> (pad.GetFileLength ()), 0x33);
		assert (pad.Save (0, padWrite.data (), padWrite.size ()));
		std::vector<uint8_t> padRead (padWrite.size (), 0x44);
		assert (pad.Load (0, padRead.data (), padRead.size ()));
		assert (std::all_of (padRead.begin (), padRead.end (), [] (uint8_t value) { return value == 0; }));
		assert (!pad.Save (pad.GetFileLength (), padWrite.data (), 1));
		assert (!pad.Load (pad.GetFileLength (), padRead.data (), 1));
		std::string error;
		assert (pad.RemovePayload (error));
		pad.Complete ();
		assert (!pad.IsPart ());
	}
	paddingAbsent ();
	// Real files use their .part staging paths; padding stays synthetic.
	assert (files[0]->Save (0, reinterpret_cast<const uint8_t *> (dataA.data ()), dataA.size ()));
	assert (files[3]->Save (0, reinterpret_cast<const uint8_t *> (dataC.data ()), dataC.size ()));
	assert (
		std::filesystem::exists (dir.path / "real1.bin.part") && std::filesystem::exists (dir.path / "real2.bin.part"));
	paddingAbsent ();
	// Padding is backed even when its present flag is false; whole and
	// mixed pieces verify from real bytes plus synthetic zeros.
	assert (torrent.RequestLocalVerificationForExistingFiles ({ true, false, false, true, false }) == 3);
	const std::atomic<bool> stopping { false };
	for (int index = 0; index < 3; ++index)
	{
		auto & piece = torrent.GetPiece (index);
		assert (piece.IsVerificationPending ());
		bool mismatch = false;
		assert (piece.VerifyPendingPayload (
			torrent.GetPieceFileFragments (index), piece.GetBlockEpoch (), stopping, &mismatch));
		assert (!mismatch && piece.FinishLocalVerification (piece.GetBlockEpoch (), true));
		assert (piece.IsVerified ());
	}
	paddingAbsent ();
	assert (torrent.GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 0, 8192, 0 }));
	assert (torrent.GetSelectedWantedBytes () == 16384 && torrent.GetSelectedVerifiedBytes () == 16384);
	assert (torrent.IsFileComplete (0) && !torrent.IsFileComplete (1) && !torrent.IsFileComplete (2)
		&& torrent.IsFileComplete (3) && !torrent.IsFileComplete (4));
	// A padding entry never selects a piece even when its own priority stays 1.
	assert (torrent.SetFilePriorities ({ 0, 1, 0, 0, 1 }));
	assert (torrent.GetSelectedWantedBytes () == 0 && torrent.GetSelectedVerifiedBytes () == 0);
	assert (
		torrent.GetPiecePriority (0) == 0 && torrent.GetPiecePriority (1) == 0 && torrent.GetPiecePriority (2) == 0);
	assert (torrent.IsSelectedComplete () && torrent.SetFilePriorities ({ 1, 1, 1, 1, 1 }));
	// Write path: mixed piece saves only the real fragment.
	auto & mixedWrite = torrent.GetPiece (0);
	mixedWrite.MarkCorrupt ();
	auto lease = mixedWrite.AcquireBlockRequest ();
	assert (lease && lease->offset == 0 && lease->length == piece0.size ());
	assert (mixedWrite.BlockReceived (reinterpret_cast<const uint8_t *> (piece0.data ()), piece0.size (), 0));
	assert (mixedWrite.VerifyHash ());
	mixedWrite.SetIsSaving (true);
	assert (mixedWrite.WriteVerifiedPayload (torrent.GetPieceFileFragments (0), mixedWrite.GetBlockEpoch ()));
	assert (mixedWrite.IsVerified ());
	paddingAbsent ();
	// Read path: tail padding reads as zero bytes without opening it.
	auto & tailRead = torrent.GetPiece (2);
	tailRead.Complete ();
	std::vector<uint8_t> tail;
	assert (tailRead.ReadVerifiedBlock (
		torrent.GetPieceFileFragments (2), 8192, 4096, tailRead.GetBlockEpoch (), stopping, tail));
	assert (tail == std::vector<uint8_t> (4096, 0));
	paddingAbsent ();
	// Restart derivation and explicit recheck of the whole-padding piece.
	Torrent restarted (metadata);
	assert (restarted.GetPiece (1).IsComplete () && restarted.GetPiece (1).IsVerified ());
	auto & wholeRecheck = restarted.GetPiece (1);
	wholeRecheck.MarkPendingVerification ();
	assert (wholeRecheck.VerifyPendingPayload (
		restarted.GetPieceFileFragments (1), wholeRecheck.GetBlockEpoch (), stopping));
	assert (wholeRecheck.FinishLocalVerification (wholeRecheck.GetBlockEpoch (), true));
	assert (wholeRecheck.IsVerified ());
	// Completion APIs never turn padding into completed payload files.
	torrent.SetSelectedComplete ();
	assert (!torrent.IsFileComplete (1) && !torrent.IsFileComplete (2) && !torrent.IsFileComplete (4));
	paddingAbsent ();
}

// Path components from metainfo must never escape the torrent
// directory. The parser rejects "." / "..", absolute components and NUL
// before a path is constructed.
void TestUnsafeTorrentPaths ()
{
	// A non-string component must invalidate the entire list rather than
	// be skipped by the generic bencode parser and change the intended
	// path.
	const auto invalidFile = Dict ({ { "length", "i16384e" }, { "path", "l3:subi1e8:file.bine" } });
	const auto invalidMeta = Dict ({ { "info",
		Dict ({ { "files", "l" + invalidFile + "e" }, { "name", Bytes ("root") }, { "piece length", "i16384e" },
			{ "pieces", Bytes (std::string (SHA_DIGEST_LENGTH, 'A')) } }) } });
	Torrent invalidComponent (invalidMeta);
	assert (invalidComponent.GetError () == eTorrentErrorMalformedMetaInfo);

	Torrent traversal (MakeMultiFileTorrent ("root", { "..", "escape.bin" }));
	assert (traversal.GetError () == eTorrentErrorMalformedMetaInfo);

	Torrent relativeTraversal (MakeMultiFileTorrent ("root", { "sub", "..", "escape.bin" }));
	assert (relativeTraversal.GetError () == eTorrentErrorMalformedMetaInfo);

	Torrent absoluteComponent (MakeMultiFileTorrent ("root", { "/abs", "escape.bin" }));
	assert (absoluteComponent.GetError () == eTorrentErrorMalformedMetaInfo);

	Torrent backslashComponent (MakeMultiFileTorrent ("root", { "..\\escape.bin" }));
	// Separators inside a component are neutralised, so this is not
	// traversal; it must not produce an error but also must not create a
	// directory.
	assert (backslashComponent.GetError () == eTorrentErrorNoError);
	assert (!backslashComponent.GetFiles ().empty ());

	const std::string embeddedNul ("bad\0name", 8);
	Torrent nulComponent (MakeMultiFileTorrent ("root", { embeddedNul }));
	assert (nulComponent.GetError () == eTorrentErrorMalformedMetaInfo);

	Torrent absoluteName (MakeMultiFileTorrent ("/root", { "file.bin" }));
	assert (absoluteName.GetError () == eTorrentErrorMalformedMetaInfo);

	// Temporary names must not overlap another file or a directory.
	auto fileEntry = [] (std::initializer_list<std::string_view> components)
	{ return Dict ({ { "length", "i8192e" }, { "path", StringList (components) } }); };
	const auto first = fileEntry ({ "data" });
	for (const auto & other : { fileEntry ({ "data.part" }), fileEntry ({ "data.part", "child" }) })
		for (const auto & files : { first + other, other + first })
		{
			const auto info = Dict ({ { "files", "l" + files + "e" }, { "name", Bytes ("collision") },
				{ "piece length", "i16384e" }, { "pieces", Bytes (std::string (SHA_DIGEST_LENGTH, 'A')) } });
			Torrent colliding (Dict ({ { "info", info } }));
			assert (colliding.GetError () == eTorrentErrorMalformedMetaInfo);
		}
	Torrent valid (MakeMultiFileTorrent ("root", { "sub", "file.bin" }));
	assert (valid.GetError () == eTorrentErrorNoError);
	assert (!valid.GetFiles ().empty ());
}

// Win32 resolves a DOS device name whatever extension follows and after
// stripping the trailing spaces and dots of the part before the first
// dot. A peer-supplied metainfo component may not name one, because the
// write would leave the download root. The predicate is checked here on
// every platform so the Windows name rule has a regression that runs in
// the POSIX lanes too.
void TestReservedDeviceNames ()
{
	assert (IsWindowsReservedDeviceName ("CON"));
	assert (IsWindowsReservedDeviceName ("con"));
	assert (IsWindowsReservedDeviceName ("NUL"));
	assert (IsWindowsReservedDeviceName ("com1"));
	assert (IsWindowsReservedDeviceName ("LPT9"));
	assert (IsWindowsReservedDeviceName ("CON.txt"));
	assert (IsWindowsReservedDeviceName ("aux.tar.gz"));
	// Win32 strips the trailing spaces and dots before resolving the
	// name, so these address the same devices as the plain spellings.
	assert (IsWindowsReservedDeviceName ("CON .txt"));
	assert (IsWindowsReservedDeviceName ("AUX..txt"));
	assert (IsWindowsReservedDeviceName ("NUL  .bin"));
	assert (IsWindowsReservedDeviceName ("PRN..."));
	// Ordinary names, and names that merely start with a device prefix.
	assert (!IsWindowsReservedDeviceName ("conifer.bin"));
	assert (!IsWindowsReservedDeviceName ("console"));
	assert (!IsWindowsReservedDeviceName ("COM10"));
	assert (!IsWindowsReservedDeviceName ("LPT"));
	assert (!IsWindowsReservedDeviceName ("file.bin"));
	assert (!IsWindowsReservedDeviceName (""));
	// A metainfo component that only becomes a device after AdjustName
	// neutralises a separator is not one; the raw component decides.
	assert (!IsWindowsReservedDeviceName ("CON|x"));
	assert (!IsWindowsReservedDeviceName ("CON:"));
}

void TestStrictBencodedStringList ()
{
	const auto valid = ParseStringList ("l0:1:xe");
	assert (valid.second == 7 && valid.first.size () == 2);
	assert (valid.first[0].empty () && valid.first[1] == "x");
	for (std::string_view bad : { "li1ee", "l1:ai1ee", "ll1:aee", "ld1:a1:bee", "l1:a" })
	{
		auto parsed = ParseStringList (bad);
		assert (!parsed.second && parsed.first.empty ());
	}
}

// Lexical containment and symlink rejection used by the session before
// it creates, opens or removes files.
void TestPathContainment ()
{
	assert (!IsSafeRelativePath (std::filesystem::path ("../escape")));
	assert (!IsSafeRelativePath (std::filesystem::path ("a/../b")));
	assert (!IsSafeRelativePath (std::filesystem::path ("/absolute")));
	assert (!IsSafeRelativePath (std::filesystem::path (".")));
	assert (!IsSafeRelativePath (std::filesystem::path ()));
	assert (IsSafeRelativePath (std::filesystem::path ("a/b")));
	assert (IsSafeRelativePath (std::filesystem::path ("file.bin")));

	// This is the network-thread check: it must be purely lexical and
	// reject any path that leaves the configured root before storage is
	// asked to touch the filesystem.
	assert (IsPathLexicallyWithinRoot (std::filesystem::path ("root"), std::filesystem::path ("root/file.bin")));
	assert (IsPathLexicallyWithinRoot (std::filesystem::path ("root"), std::filesystem::path ("root/sub/file")));
	assert (!IsPathLexicallyWithinRoot (std::filesystem::path ("root"), std::filesystem::path ("root/../escape")));
	assert (!IsPathLexicallyWithinRoot (std::filesystem::path ("root"), std::filesystem::path ("other/file")));

	TempDir dir;
	dir.path = MakeTempDir ();
	auto root = dir.path / "root";
	auto outside = dir.path / "outside";
	std::error_code ec;
	std::filesystem::create_directories (root / "sub", ec);
	assert (!ec);
	std::filesystem::create_directories (outside, ec);
	assert (!ec);

	// Download paths are built from sanitized components; an absolute or
	// traversal path must be rejected before it is anchored.
	{
		TorrentFile traversal ("../escape.bin", 16);
		assert (!traversal.UpdateFullPath (root));
		assert (traversal.GetFullFilePath ().empty ());
		TorrentFile absolute ("/escape.bin", 16);
		assert (!absolute.UpdateFullPath (root));
		TorrentFile validRelative ("sub/file.bin", 16);
		assert (validRelative.UpdateFullPath (root));
		assert (validRelative.GetFullFilePath () == root / "sub" / "file.bin");
	}

	assert (IsPathWithinRoot (root, root / "sub" / "file.bin", false));
	assert (!IsPathWithinRoot (root, root / ".." / "outside" / "file.bin", false));
	assert (!IsPathWithinRoot (root, outside / "file.bin", false));
	assert (IsPathWithinRoot (root, root / "missing" / "file.bin", false)); // creation path

	// Anchored creation traverses existing components without following
	// links and rejects a path that is not safe and relative.
	assert (CreateDirectoriesWithinRootNoFollow (root, std::filesystem::path ("sub")));
	assert (CreateFileWithSizeNoFollow (root, std::filesystem::path ("sub/created.bin"), 4));
	assert (std::filesystem::file_size (root / "sub" / "created.bin") == 4);
	assert (!CreateDirectoriesWithinRootNoFollow (root, std::filesystem::path ("../escape")));
	assert (!CreateFileWithSizeNoFollow (root, std::filesystem::path ("../escape.bin"), 4));

#ifndef _WIN32
	auto outsideFile = outside / "file.bin";
	{
		std::ofstream f (outsideFile, std::ofstream::binary);
		f << "outside";
	}
	ec.clear ();
	std::filesystem::create_directory_symlink (outside, root / "link", ec);
	if (!ec)
	{
		assert (std::filesystem::is_symlink (std::filesystem::symlink_status (root / "link")));
		assert (!IsPathWithinRoot (root, root / "link" / "file.bin", false));
		assert (!CreateDirectoriesWithinRootNoFollow (root, std::filesystem::path ("link/newdir")));
		assert (!CreateFileWithSizeNoFollow (root, std::filesystem::path ("link/new.bin"), 4));
	}
	ec.clear ();
	std::filesystem::create_symlink (outsideFile, root / "file-link", ec);
	if (!ec) assert (!IsPathWithinRoot (root, root / "file-link", false));
#endif
}

#ifndef _WIN32
// A swapped part file or intermediate directory must never redirect
// reads or writes outside the torrent root. The victim file must stay
// byte-identical.
void TestTorrentFileSymlinkRejection ()
{
	TempDir dir;
	dir.path = MakeTempDir ();
	auto victim = dir.path / "victim.bin";
	const std::string secret ("SECRET-DATA");
	{
		std::ofstream f (victim, std::ofstream::binary);
		f.write (secret.data (), secret.size ());
	}

	uint8_t block[16] = { };
	std::error_code ec;
	std::filesystem::create_symlink (victim, dir.path / "leaf.bin.part", ec);
	if (!ec)
	{
		auto leaf = std::make_shared<TorrentFile> (dir.path / "leaf.bin", sizeof (block));
		leaf->SetRootDir (dir.path);
		assert (!leaf->Save (0, block, sizeof (block)));
		assert (!leaf->Load (0, block, sizeof (block)));
	}

	auto outside = dir.path / "outside";
	std::filesystem::create_directories (outside / "sub", ec);
	assert (!ec);
	{
		std::ofstream f (outside / "sub" / "nested.bin.part", std::ofstream::binary);
		f.write ((const char *)block, sizeof (block));
	}
	ec.clear ();
	// Use a nested target so the leaf's parent itself is not the symlink.
	std::filesystem::create_directory_symlink (outside, dir.path / "linkdir", ec);
	if (!ec)
	{
		auto nested = std::make_shared<TorrentFile> (dir.path / "linkdir" / "sub" / "nested.bin", sizeof (block));
		nested->SetRootDir (dir.path);
		assert (!nested->Save (0, block, sizeof (block)));
		assert (!nested->Load (0, block, sizeof (block)));
	}

	// Nothing above may have modified the victim or the outside file.
	{
		std::ifstream f (victim, std::ifstream::binary);
		std::string content ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char> ());
		assert (content == secret);
	}
	assert (std::filesystem::file_size (victim) == secret.size ());
	assert (std::filesystem::file_size (outside / "sub" / "nested.bin.part") == sizeof (block));
}
#endif

// Resume files are derived data but their write path is still attacker
// reachable through the torrent directory. A symlinked ".resume" must
// not truncate its target, and reads must be bounded.
void TestRemovedTorrentPersistence ()
{
	TempDir dir { MakeTempDir () };
	Torrent torrent (MakeMultiFileTorrent ("removed", { "file.bin" }, 32768, 2));
	torrent.SetFullPath (dir.path / "removed");
	torrent.GetPiece (0).Complete ();
	unsigned writes = 0;
	torrent.SetResumePersistence (
		[&writes] (std::span<const uint8_t>, bool)
		{
			++writes;
			return true;
		});
	torrent.SaveTorrentResumeFile ();
	assert (writes == 1);
	torrent.MarkRemoved ();
	torrent.MarkRemoved (); // revocation is irreversible and idempotent
	torrent.SetStopped (false);
	assert (torrent.IsRemoved () && !torrent.CanAcceptPieceBlock (1, 0, 1));
	torrent.SaveTorrentResumeFile ();
	assert (writes == 1); // delegated writes are revoked too
	torrent.SetResumePersistence ({ });
	torrent.SaveTorrentResumeFile ();
	assert (!std::filesystem::exists (dir.path / "removed.resume"));
}

void TestInboundAcceptAuthority ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("accept-authority", destination, "", "", false);
	auto copied = TorrentInboundAcceptTestAccess::Begin (*tunnel);
	{
		// Revocation shares the admission lock. No sleeps or timer race
		// decide when the currently admitted operation releases that lock.
		auto admitted = TorrentInboundAcceptTestAccess::AdmissionLock (*tunnel);
		std::promise<void> entering;
		auto entered = entering.get_future ();
		std::jthread revoker (
			[&]
			{
				entering.set_value ();
				TorrentInboundAcceptTestAccess::Revoke (*tunnel);
			});
		entered.wait ();
		admitted.unlock ();
		revoker.join ();
		// Stop may still be queued and m_Stopping false, but registration
		// must already be closed by its synchronous revocation phase.
		assert (!TorrentInboundAcceptTestAccess::Register (*tunnel));
	}
	auto stop = [&]
	{
		boost::asio::post (service, [tunnel] { tunnel->Stop (); });
		i2p::test::DrainReadyHandlers (service);
	};
	auto assertRejected = [&] (const auto & acceptor)
	{
		auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
		acceptor (stream);
		i2p::test::DrainReadyHandlers (service);
		assert (stream->GetStatus () == i2p::stream::eStreamStatusTerminated);
	};

	// A callback extracted before deregistration must reject after stop.
	stop ();
	assertRejected (copied);
	assert (TorrentInboundAcceptTestAccess::Handlers (*tunnel) == 0);

	// Restart uses a distinct authority even though m_Stopping is false.
	auto current = TorrentInboundAcceptTestAccess::Begin (*tunnel);
	assertRejected (copied);
	TorrentInboundAcceptTestAccess::CheckBackoff ();
	TorrentInboundAcceptTestAccess::CheckFaults (
		tunnel,
		[&]
		{
			auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
			i2p::stream::StreamReceiveTestAccess::SetIdentity (*stream, keys.GetPublic ());
			return stream;
		},
		current);
	auto live = std::make_shared<i2p::stream::Stream> (service, streaming);
	current (live);
	assert (TorrentInboundAcceptTestAccess::Handlers (*tunnel) == 1);
	// This second stop replaces the previously completed stop handshake; the
	// retired owner must be destroyed only after its mutex is unlocked.
	stop ();
	assert (TorrentInboundAcceptTestAccess::Handlers (*tunnel) == 0);
	assertRejected (current);

	// Retaining either extracted callback must not retain the tunnel.
	std::weak_ptr<TorrentsTunnel> released = tunnel;
	tunnel.reset ();
	assert (released.expired ());
	assertRejected (current);
}

void TestPeerDialAuthority ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("dial-authority", destination, "", "", false);
	auto torrent = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	using Access = TorrentInboundAcceptTestAccess;
	Access::BeginDials (*tunnel); // No inbound acceptor is registered.
	auto old = Access::Dial (*tunnel, torrent);
	assert (old && Access::PendingDials (*tunnel) == 1);
	auto reject = [&] (const auto & complete)
	{
		auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
		complete (stream);
		i2p::test::DrainReadyHandlers (service);
		assert (stream->GetStatus () == i2p::stream::eStreamStatusTerminated);
	};
	{
		auto admitted = Access::DialAdmissionLock (*tunnel);
		std::promise<void> entering;
		auto entered = entering.get_future ();
		std::jthread revoker (
			[&]
			{
				entering.set_value ();
				Access::Revoke (*tunnel);
			});
		entered.wait ();
		admitted.unlock ();
		revoker.join ();
	}
	assert (!Access::Dial (*tunnel, torrent));
	Access::RetireDials (*tunnel);
	Access::BeginDials (*tunnel);
	auto current = Access::Dial (*tunnel, torrent);
	assert (current && Access::PendingDials (*tunnel) == 1);
	reject (old); // An old generation cannot retire the new pending dial.
	assert (Access::PendingDials (*tunnel) == 1 && Access::Handlers (*tunnel) == 0);
	auto replacement = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	Access::ReplaceDialOwner (*tunnel, replacement);
	reject (current); // A different torrent instance owns this reservation.
	assert (Access::PendingDials (*tunnel) == 1);
	Access::RetireDials (*tunnel);
	reject (current); // An expired slot cannot publish a late success.
	assert (Access::Handlers (*tunnel) == 0);

	// Exhaustion never reuses zero or retired IDs, even after restart.
	Access::ExhaustDials (*tunnel);
	auto last = Access::Dial (*tunnel, torrent);
	assert (last);
	last (nullptr);
	assert (Access::PendingDials (*tunnel) == 0);
	assert (!Access::Dial (*tunnel, torrent));
	Access::Revoke (*tunnel);
	Access::BeginDials (*tunnel);
	assert (!Access::Dial (*tunnel, torrent));
	Access::Revoke (*tunnel);
	boost::asio::post (service, [tunnel] { tunnel->Stop (); });
	i2p::test::DrainReadyHandlers (service);
	std::weak_ptr<TorrentsTunnel> released = tunnel;
	tunnel.reset ();
	assert (released.expired ());
	reject (old); // Retained dial callbacks borrow the tunnel.
}

void TestInitialDiscoveryAuthority ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("discovery-authority", destination, "", "", false);
	auto torrent = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	assert (torrent->IsValid ());
	int trackers = 0, dht = 0;
	auto discover
		= [&] { return TorrentDiscoveryTestAccess::Dispatch (*tunnel, torrent, [&] { ++trackers; }, [&] { ++dht; }); };

	// Neither a pending persistence write nor unloaded pause policy
	// grants network authority. Verification is a separate barrier.
	TorrentDiscoveryTestAccess::Prepare (*tunnel, torrent, false, false);
	assert (!discover ());
	TorrentDiscoveryTestAccess::Ready (*tunnel, torrent);
	assert (!discover ());
	TorrentDiscoveryTestAccess::Loaded (*tunnel, torrent);
	TorrentDiscoveryTestAccess::PendingWrite (*tunnel, torrent, true);
	assert (!discover ());
	TorrentDiscoveryTestAccess::PendingWrite (*tunnel, torrent, false);
	// A periodic or retry announce cannot replace the pending initial
	// started event.
	assert (!TorrentDiscoveryTestAccess::Regular (*tunnel, torrent));
	torrent->RequestLocalVerification (false);
	assert (!discover ());
	assert (torrent->GetNextPieceToVerify () == -1);
	assert (discover ());
	assert (trackers == 1 && dht == 1);
	assert (!discover ()); // insertion authority is consumed once

	TorrentDiscoveryTestAccess::Prepare (*tunnel, torrent, true);
	TorrentDiscoveryTestAccess::Activity (*tunnel, true, false);
	assert (!discover ());
	TorrentDiscoveryTestAccess::Activity (*tunnel, false, true);
	assert (!discover ());
	TorrentDiscoveryTestAccess::Activity (*tunnel, false, false);
	torrent->SetStopped (true);
	assert (!discover ());
	torrent->SetStopped (false);
	torrent->SetError (eTorrentErrorFilesystem);
	assert (!discover ());
	torrent->SetError (eTorrentErrorNoError);
	auto replacement = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	TorrentDiscoveryTestAccess::Replace (*tunnel, replacement);
	assert (!discover ());
	assert (!TorrentDiscoveryTestAccess::Dispatch (*tunnel, replacement, { }, { }));
	assert (trackers == 1 && dht == 1);

	// Both wire-facing controls use the same public-only builder.
	Torrent publicTorrent (MakeSingleFileTorrent ());
	const auto preview = Torrent::PreviewMetainfo (MakeSingleFileTorrent ());
	assert (preview && preview->length == publicTorrent.GetLength () && !preview->isPrivate);
	assert (!Torrent::PreviewMetainfo (MakeSingleFileTorrent () + "e"));
	assert (!Torrent::PreviewMetainfo (MakeMultiFileTorrent ("demo", { ".." }, 32768, 2)));
	assert (!Torrent::PreviewMetainfo (MakeMultiFileTorrent ("demo", { "file.bin" }, 32768, 1)));
	const auto magnet = BuildTorrentMagnet (publicTorrent);
	assert (magnet.starts_with ("magnet:?xt=urn:btih:") && magnet.find ("&tr=") == std::string::npos);
	const auto parsed = ParseTorrentMagnet (magnet);
	assert (parsed && parsed->infoHash == publicTorrent.GetInfoHash ());
	publicTorrent.MarkRemoved ();
	assert (BuildTorrentMagnet (publicTorrent).empty ());
	// Private metadata may contact its configured tracker, never DHT.
	// BEP 27 integer and legacy string markers share that policy.
	int expectedTrackers = trackers;
	for (const std::string & marker : { std::string ("i1e"), std::string ("1:1") })
	{
		const auto privateInfo
			= Dict ({ { "length", "i16384e" }, { "name", Bytes ("private.bin") }, { "piece length", "i16384e" },
				{ "pieces", Bytes (std::string (SHA_DIGEST_LENGTH, 'A')) }, { "private", marker } });
		torrent = std::make_shared<Torrent> (Dict ({ { "info", privateInfo } }));
		assert (torrent->IsValid () && torrent->IsPrivate ());
		const auto privatePreview = Torrent::PreviewMetainfo (Dict ({ { "info", privateInfo } }));
		assert (privatePreview && privatePreview->isPrivate && privatePreview->length == 16384);
		assert (BuildTorrentMagnet (*torrent).empty ());
		Torrent unresolved (torrent->GetInfoHash ());
		unresolved.SetName ("display only");
		assert (BuildTorrentMagnet (unresolved).empty ());
		assert (unresolved.ParseInfo (privateInfo) == privateInfo.size ());
		assert (unresolved.IsValid () && unresolved.IsPrivate ());
		assert (BuildTorrentMagnet (unresolved).empty ());
		TorrentDiscoveryTestAccess::Prepare (*tunnel, torrent, true);
		assert (discover ());
		assert (trackers == ++expectedTrackers && dht == 1);
	}

	// Retirement during tracker dispatch must suppress the DHT action.
	torrent = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	TorrentDiscoveryTestAccess::Prepare (*tunnel, torrent, true);
	assert (TorrentDiscoveryTestAccess::Dispatch (
		*tunnel, torrent,
		[&]
		{
			++trackers;
			torrent->MarkRemoved ();
		},
		[&] { ++dht; }));
	assert (trackers == expectedTrackers + 1 && dht == 1);
	assert (!discover ());
	TorrentDiscoveryTestAccess::Finish (*tunnel);
}

void TestMagnetDiscoveryWaitsForDurability ()
{
	for (bool writable : { false, true })
	{
		TempDir dir { MakeTempDir () };
		auto root = dir.path / "root";
		std::filesystem::create_directory (root);
		if (!writable)
		{
			// Admission requires a valid directory reservation root, but a
			// regular file at the state directory makes the later durability
			// write fail.
			std::ofstream blocked (root / ".openi2pd-state");
			blocked << "not a directory";
		}
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto tunnel = std::make_shared<TorrentsTunnel> ("magnet-discovery", destination, root.string (), "", false);
		const std::string magnet = "magnet:?xt=urn:btih:00112233445566778899aabbccddeeff00112233";
		auto [torrent, id] = tunnel->AddMagnet (magnet);
		assert (torrent && id);
		assert (TorrentDiscoveryTestAccess::PendingInitial (*tunnel, torrent));
		int premature = 0;
		assert (!TorrentDiscoveryTestAccess::Dispatch (*tunnel, torrent, [&] { ++premature; }, [&] { ++premature; }));
		// Coalesce a changed immutable record behind the first write. The
		// first acknowledgement cannot authorize the newer generation.
		assert (tunnel->AddMagnet (magnet + "&dn=updated").first == torrent);
		tunnel->GetDiskIOService ().restart ();
		tunnel->GetDiskIOService ().poll ();
		service.restart ();
		service.poll ();
		assert (TorrentDiscoveryTestAccess::PendingInitial (*tunnel, torrent));
		assert (premature == 0);
		if (writable)
		{
			tunnel->GetDiskIOService ().restart ();
			tunnel->GetDiskIOService ().poll ();
			service.restart ();
			service.poll ();
			assert (!TorrentDiscoveryTestAccess::PendingInitial (*tunnel, torrent));
			auto relative
				= std::filesystem::path (".openi2pd-state") / (ToHexString (torrent->GetInfoHash ()) + ".magnet");
			std::vector<uint8_t> bytes;
			std::string error;
			assert (ReadFileBoundedNoFollow (root, relative, MAX_TORRENT_MAGNET_STATE_BYTES, bytes, error));
			TorrentMagnetState durable;
			assert (DecodeTorrentMagnetState (
				std::string_view (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()), durable, error));
			assert (durable.name == "updated");
		}
		else
			assert (!TorrentDiscoveryTestAccess::Dispatch (*tunnel, torrent, { }, { }));
		TorrentDiscoveryTestAccess::Finish (*tunnel);
	}
}

void TestMagnetRecovery ()
{
	for (bool malformed : { false, true })
	{
		TempDir dir { MakeTempDir () };
		const auto content = MakeMultiFileTorrent ("crash-window", { "file.bin" });
		Torrent metainfo (content);
		assert (metainfo.IsValid ());
		const auto hash = ToHexString (metainfo.GetInfoHash ());
		std::filesystem::create_directories (dir.path / ".openi2pd-state");
		{
			std::ofstream file (dir.path / "crash-window.torrent", std::ios::binary);
			file << content;
		}
		std::string error;
		TorrentMagnetState record { metainfo.GetInfoHash (), "display only", { }, true };
		const auto recovery = EncodeTorrentMagnetState (record, error);
		assert (!recovery.empty ());
		{
			std::ofstream file (dir.path / ".openi2pd-state" / (hash + ".magnet"), std::ios::binary);
			file << (malformed ? "unsupported record" : recovery);
		}
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto tunnel = std::make_shared<TorrentsTunnel> ("recovery", destination, dir.path.string (), "", false);
		TorrentRecoveryTestAccess::Load (*tunnel);
		// No listeners, router, peers or background executor are started.
		for (unsigned pass = 0; pass < 16; ++pass)
		{
			tunnel->GetDiskIOService ().restart ();
			tunnel->GetDiskIOService ().poll ();
			service.restart ();
			service.poll ();
		}
		auto restored = tunnel->FindTorrent (metainfo.GetInfoHash ());
		assert (restored && restored->IsValid () && restored->IsStopped ());
		const auto statePath = dir.path / ".openi2pd-state" / (hash + ".state");
		std::ifstream saved (statePath, std::ios::binary);
		const std::string bytes ((std::istreambuf_iterator<char> (saved)), { });
		TorrentLocalState state;
		assert (DecodeTorrentLocalState (bytes, i2p::util::GetSecondsSinceEpoch (), state, error));
		assert (state.stopped);
		// Both durable replacements complete before fallback retirement.
		assert (!std::filesystem::exists (dir.path / ".openi2pd-state" / (hash + ".magnet")));
	}
	TempDir dir { MakeTempDir () };
	TorrentMagnetState pending { { }, "display-only", { "http://first.i2p/a" }, true };
	pending.infoHash[0] = 0xab;
	const auto hash = ToHexString (pending.infoHash);
	const auto path = dir.path / ".openi2pd-state" / (hash + ".magnet");
	std::filesystem::create_directories (path.parent_path ());
	std::string error;
	{
		std::ofstream saved (path, std::ios::binary);
		saved << EncodeTorrentMagnetState (pending, error);
	}
	// A display-name collision must not grant deletion authority.
	{
		std::ofstream sentinel (dir.path / pending.name);
		sentinel << "retain";
	}
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("pending", destination, dir.path.string (), "", false);
	auto pump = [&]
	{
		for (unsigned pass = 0; pass < 16; ++pass)
		{
			tunnel->GetDiskIOService ().restart ();
			tunnel->GetDiskIOService ().poll ();
			service.restart ();
			service.poll ();
		}
	};
	TorrentRecoveryTestAccess::Load (*tunnel);
	pump ();
	auto restored = tunnel->FindTorrent (pending.infoHash);
	assert (restored && !restored->IsValid () && restored->IsStopped ());
	auto [duplicate, id] = tunnel->AddMagnet ("magnet:?xt=urn:btih:" + hash + "&tr=http%3A%2F%2Fsecond.i2p%2Fa");
	assert (duplicate == restored && id > 0 && restored->IsStopped ());
	auto [bare, bareId] = tunnel->AddMagnet (hash);
	assert (bare == restored && bareId == id && restored->IsStopped ());
	pump ();
	std::ifstream saved (path, std::ios::binary);
	const std::string bytes ((std::istreambuf_iterator<char> (saved)), { });
	TorrentMagnetState merged;
	assert (DecodeTorrentMagnetState (bytes, merged, error));
	assert (merged.stopped && merged.trackers.size () == 2);
	saved.close ();
	assert (tunnel->RemoveTorrent (id, true));
	pump ();
	assert (!std::filesystem::exists (path));
	assert (std::filesystem::exists (dir.path / pending.name));
}

void TestRPCMetadataFields ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("rpc-meta", destination, dir.path.string (), "", false);
	const std::vector<std::string_view> commonTrackers { "http://common.i2p/announce" };
	assert (tunnel->AddCommonTrackers (commonTrackers));
	auto [torrent, id] = tunnel->AddTorrent (MakeMultiFileTorrent ("meta", { "file.bin" }, 32768, 2));
	auto [emptyTorrent, emptyId] = tunnel->AddTorrent (MakeMultiFileTorrent ("empty", { "file.bin" }, 32768, 2));
	assert (torrent && emptyTorrent && id > 0 && emptyId > 0);
	auto invalidContent = MakeMultiFileTorrent ("invalid-text", { "file.bin" }, 32768, 2);
	invalidContent.insert (1, Bytes ("comment") + Bytes (std::string (1, '\xff')));
	auto [invalidTorrent, invalidId] = tunnel->AddTorrent (invalidContent);
	assert (invalidTorrent && invalidId > 0);
	assert (invalidTorrent->GetMetaComment () == std::string (1, '\xff'));
	const std::string comment = "A quoted \"metainfo\" comment\nsecond line";
	const std::string creator = "fixture\\creator";
	assert (torrent->SetMetaComment (comment));
	assert (torrent->SetCreatedBy (creator));
	// Internal error identities remain generic local errors on the RPC
	// boundary; no new numeric wire value is introduced.
	torrent->SetError (eTorrentErrorRandomSource);
	auto work = boost::asio::make_work_guard (service);
	// Adding metadata queues owner-retaining disk work. Run that domain
	// too: an unstarted member queue otherwise keeps the tunnel alive.
	auto & diskService = tunnel->GetDiskIOService ();
	auto diskWork = boost::asio::make_work_guard (diskService);
	std::jthread disk ([&] { diskService.run (); });
	std::jthread engine ([&] { service.run (); });
	std::weak_ptr<TorrentsTunnel> released = tunnel;
	auto stopEngine = i2p::modern::ScopeExit (
		[&]
		{
			// Keep both domains available until final persistence finishes.
			tunnel->Stop ();
			diskWork.reset ();
			disk.join ();
			destination->Stop ();
			service.stop ();
			engine.join ();
			tunnel.reset ();
			assert (released.expired ());
		});
	TorrentsRPCServer server ("127.0.0.1", 0);
	server.AddTunnel ("", tunnel);
	server.Start ();
	boost::asio::io_context clientService;
	boost::asio::ip::tcp::socket client (clientService);
	client.connect (server.GetEndpoint ());
	const auto snapshot = tunnel->GetControlSnapshot (std::chrono::seconds (2));
	assert (snapshot.has_value ());
	const auto reported = std::find_if (
		snapshot->torrents.begin (), snapshot->torrents.end (), [id] (const auto & info) { return info.id == id; });
	assert (reported != snapshot->torrents.end ());
	assert (reported->error == torrent->GetErrorStr ());
	const std::string body = "{\"method\":\"torrent-get\",\"arguments\":{\"fields\":[\"comment\",\"creator\",\"error\","
							 "\"errorString\"],\"ids\":["
		+ std::to_string (id) + "," + std::to_string (emptyId) + "," + std::to_string (invalidId) + "]}}";
	const std::string request
		= "POST /rpc HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: "
		+ std::to_string (body.size ()) + "\r\n\r\n" + body;
	boost::asio::write (client, boost::asio::buffer (request));
	const auto response = ReadClosedRPC (client);
	const auto split = response.find ("\r\n\r\n");
	assert (split != std::string::npos);
	const auto json = boost::json::parse (response.substr (split + 4));
	const auto & entries = json.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (entries.size () == 3);
	for (const auto & entry : entries)
	{
		const auto returnedId = entry.as_object ().at ("id").as_int64 ();
		const bool populated = returnedId == id;
		assert (populated || returnedId == emptyId || returnedId == invalidId);
		assert (entry.as_object ().at ("error").as_int64 () == (populated ? 3 : 0));
		const auto & errorText = entry.as_object ().at ("errorString").as_string ();
		assert (std::string_view (errorText.data (), errorText.size ())
			== (populated ? torrent->GetErrorStr () : std::string_view { }));
		const auto & returnedComment = entry.as_object ().at ("comment").as_string ();
		const auto & returnedCreator = entry.as_object ().at ("creator").as_string ();
		assert (std::string_view (returnedComment.data (), returnedComment.size ())
			== (populated ? comment : std::string { }));
		assert (std::string_view (returnedCreator.data (), returnedCreator.size ())
			== (populated ? creator : std::string { }));
	}
	// JSON-RPC preserves the common-endpoint -1 tier marker used by IPC
	// snapshots instead of collapsing it into tier zero.
	boost::asio::ip::tcp::socket trackerClient (clientService);
	trackerClient.connect (server.GetEndpoint ());
	const auto trackerBody = "{\"method\":\"torrent-get\",\"arguments\":{\"fields\":[\"trackers\","
							 "\"trackerStats\"],\"ids\":["
		+ std::to_string (id) + "]}}";
	boost::asio::write (trackerClient, boost::asio::buffer (RpcPost (trackerBody)));
	const auto trackerResponse = ReadClosedRPC (trackerClient);
	const auto trackerSplit = trackerResponse.find ("\r\n\r\n");
	assert (trackerSplit != std::string::npos);
	const auto trackerJson = boost::json::parse (trackerResponse.substr (trackerSplit + 4));
	const auto & trackerEntries = trackerJson.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (trackerEntries.size () == 1);
	for (const auto * field : { "trackers", "trackerStats" })
	{
		bool foundCommon = false;
		for (const auto & item : trackerEntries.front ().as_object ().at (field).as_array ())
		{
			const auto & announceValue = item.as_object ().at ("announce").as_string ();
			if (std::string_view (announceValue.data (), announceValue.size ()) != "http://common.i2p/announce")
				continue;
			foundCommon = true;
			assert (item.as_object ().at ("tier").as_int64 () == -1);
		}
		assert (foundCommon);
	}
	const auto trackerCount = tunnel->GetNumTrackers ();
	boost::asio::ip::tcp::socket invalidBatch (clientService);
	invalidBatch.connect (server.GetEndpoint ());
	const auto invalidRequest = RpcPost (
		R"({"method":"torrent-set","arguments":{"trackerAdd":["http://batch.i2p/announce","https://other.example/announce"]}})");
	boost::asio::write (invalidBatch, boost::asio::buffer (invalidRequest));
	assert (ReadClosedRPC (invalidBatch).find ("Tracker is not a valid I2P announce URL") != std::string::npos);
	assert (tunnel->GetNumTrackers () == trackerCount);
	boost::asio::ip::tcp::socket validBatch (clientService);
	validBatch.connect (server.GetEndpoint ());
	const auto validRequest
		= RpcPost (R"({"method":"torrent-set","arguments":{"trackerAdd":["http://batch.i2p/announce"]}})");
	boost::asio::write (validBatch, boost::asio::buffer (validRequest));
	assert (ReadClosedRPC (validBatch).find (R"("result":"success")") != std::string::npos);
	assert (tunnel->GetNumTrackers () == trackerCount + 1);
	assert (tunnel->GetTrackerAnnounce (trackerCount) == "http://batch.i2p/announce");
	server.Stop ();
}

void TestRPCNullPeerIdentity ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("rpc-peer", destination, dir.path.string (), "", false);
	auto [torrent, id] = tunnel->AddTorrent (MakeSingleFileTorrent ());
	assert (torrent && id > 0);
	auto peerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
	i2p::stream::StreamReceiveTestAccess::SetIdentity (*stream, peerKeys.GetPublic ());
	auto peer = std::make_shared<PeerConnection> (tunnel, stream, torrent, ePeerConnectionOriginIncoming);
	assert (torrent->AddConnection (peer, 0));
	TorrentInboundAcceptTestAccess::EstablishPeer (*peer, "fixture-peer");
	// An established connection whose stream lost its remote identity must
	// render an empty address instead of dereferencing a null identity.
	i2p::stream::StreamReceiveTestAccess::SetIdentity (*stream, nullptr);

	auto work = boost::asio::make_work_guard (service);
	auto & diskService = tunnel->GetDiskIOService ();
	auto diskWork = boost::asio::make_work_guard (diskService);
	std::jthread disk ([&] { diskService.run (); });
	std::jthread engine ([&] { service.run (); });
	auto stopEngine = i2p::modern::ScopeExit (
		[&]
		{
			tunnel->Stop ();
			diskWork.reset ();
			disk.join ();
			destination->Stop ();
			service.stop ();
			engine.join ();
			tunnel.reset ();
		});

	TorrentsRPCServer server ("127.0.0.1", 0);
	server.AddTunnel ("", tunnel);
	server.Start ();
	boost::asio::io_context clients;
	boost::asio::ip::tcp::socket client (clients);
	client.connect (server.GetEndpoint ());
	const auto body
		= "{\"method\":\"torrent-get\",\"arguments\":{\"fields\":[\"peers\"],\"ids\":[" + std::to_string (id) + "]}}";
	boost::asio::write (client, boost::asio::buffer (RpcPost (body)));
	const auto response = ReadClosedRPC (client);
	const auto split = response.find ("\r\n\r\n");
	assert (split != std::string::npos);
	const auto json = boost::json::parse (response.substr (split + 4));
	const auto & entries = json.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (entries.size () == 1);
	const auto & peers = entries.front ().as_object ().at ("peers").as_array ();
	assert (peers.size () == 1);
	const auto & listed = peers.front ().as_object ();
	const auto & identHash = listed.at ("identHash").as_string ();
	const auto & address = listed.at ("address").as_string ();
	assert (identHash.size () == 0 && address.size () == 0);
	assert (listed.at ("port").as_int64 () == TORRENT_PORT);
	const auto & clientName = listed.at ("clientName").as_string ();
	assert (std::string_view (clientName.data (), clientName.size ()) == "fixture-peer");
	server.Stop ();
}

void TestNullPeerIdentityConnectionPaths ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	auto tunnel = std::make_shared<TorrentsTunnel> ("null-identity", destination, dir.path.string (), "", false);
	auto torrent = std::make_shared<Torrent> (MakeSingleFileTorrent ());
	assert (torrent && torrent->IsValid ());

	// Outgoing connect with a stream that has no authenticated remote
	// identity: AddConnection rejects it and logging must not dereference
	// the null identity.
	auto outgoingStream = std::make_shared<i2p::stream::Stream> (service, streaming);
	i2p::stream::StreamReceiveTestAccess::SetIdentity (*outgoingStream, nullptr);
	auto outgoing = std::make_shared<PeerConnection> (tunnel, outgoingStream, torrent, ePeerConnectionOriginTracker);
	outgoing->Connect ();
	assert (torrent->GetConnections ().empty ());

	// Incoming handshake where the peer cannot be added because its stream
	// lost the remote identity; the duplicate/refused log path is safe.
	TorrentInboundAcceptTestAccess::RegisterTorrent (*tunnel, torrent);
	auto incomingStream = std::make_shared<i2p::stream::Stream> (service, streaming);
	i2p::stream::StreamReceiveTestAccess::SetIdentity (*incomingStream, nullptr);
	auto incoming = std::make_shared<PeerConnection> (tunnel, incomingStream);
	TorrentInboundAcceptTestAccess::PrepareHandshake (*incoming, *torrent);
	TorrentInboundAcceptTestAccess::Handshake (*incoming);
	assert (torrent->GetConnections ().empty ());
}

void TestRPCExpiredRequestDoesNotMutate ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context engine, clients;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (engine, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("rpc-expiry", destination, dir.path.string (), "", false);
	TorrentsRPCServer server ("127.0.0.1", 0);
	server.AddTunnel ("", tunnel);
	server.Start ();
	const auto trackerCount = tunnel->GetNumTrackers ();
	boost::asio::ip::tcp::socket client (clients);
	client.connect (server.GetEndpoint ());
	const auto request
		= RpcPost (R"({"method":"torrent-set","arguments":{"trackerAdd":["http://expiry.i2p/announce"]}})");
	boost::asio::write (client, boost::asio::buffer (request));
	// The engine has no running thread, so expiry must precede admission.
	const auto response = ReadClosedRPC (client);
	assert (response.find ("503") != std::string::npos);
	assert (response.find ("Torrent operation did not start") != std::string::npos);
	engine.restart ();
	assert (engine.poll () > 0); // Observe the queued work after revocation.
	assert (tunnel->GetNumTrackers () == trackerCount);
	server.Stop ();
}

void TestTunnelTimerAuthority ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> (
		"timer-authority", destination, "/unused-authority", std::string_view { }, false);
	size_t calls = 0;
	auto action = [&calls] (TorrentsTunnel &, const boost::system::error_code &) { ++calls; };
	for (size_t index = 0; index < static_cast<size_t> (TorrentTimerTestAccess::Slot::Count); ++index)
	{
		const auto slot = static_cast<TorrentTimerTestAccess::Slot> (index);
		auto stale = TorrentTimerTestAccess::Timer (*tunnel, slot, action);
		auto current = TorrentTimerTestAccess::Timer (*tunnel, slot, action);
		const size_t before = calls;
		stale (boost::system::error_code { });
		stale (boost::asio::error::operation_aborted);
		assert (calls == before);
		current (boost::system::error_code { });
		assert (calls == before + 1);
		current (boost::system::error_code { });
		assert (calls == before + 1);
		auto cancelled = TorrentTimerTestAccess::Timer (*tunnel, slot, action);
		cancelled (boost::asio::error::operation_aborted);
		cancelled (boost::system::error_code { });
		assert (calls == before + 1);
	}
	auto staleRun = TorrentTimerTestAccess::Timer (*tunnel, TorrentTimerTestAccess::Slot::KeepAlive, action);
	const size_t beforeStop = calls;
	TorrentTimerTestAccess::Stop (*tunnel);
	staleRun (boost::system::error_code { });
	assert (calls == beforeStop);
	TorrentTimerTestAccess::Restart (*tunnel);
	auto fresh = TorrentTimerTestAccess::Timer (*tunnel, TorrentTimerTestAccess::Slot::KeepAlive, action);
	fresh (boost::system::error_code { });
	assert (calls == beforeStop + 1);

	std::weak_ptr<TorrentsTunnel> released = tunnel;
	auto orphan = TorrentTimerTestAccess::Timer (*tunnel, TorrentTimerTestAccess::Slot::StatusUpdate, action);
	tunnel.reset ();
	assert (released.expired ());
	const size_t beforeDestroy = calls;
	orphan (boost::system::error_code { });
	assert (calls == beforeDestroy);
}

void TestFailedIsolatedStorageStartCleanup ()
{
	TempDir dir { MakeTempDir () };
	const auto blocked = dir.path / "blocked";
	{
		std::ofstream file (blocked);
		file << "not a directory";
	}
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> (
		"iso-start-failure", destination, blocked.string (), std::string_view { }, false, std::string_view { }, true);
	tunnel->Start ();
	assert (TorrentTimerTestAccess::IsStopping (*tunnel));
	assert (!TorrentTimerTestAccess::HasStorageWorkers (*tunnel));
}

void TestRPCDuplicatePaddingAndErrors ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("rpc-dup-pad", destination, dir.path.string (), "", false);
	const std::string oversized (MAX_TORRENT_METADATA_SIZE + 1, 'x');
	assert (!tunnel->AddTorrent (oversized).first);
	auto [paddedTorrent, paddedId] = tunnel->AddTorrent (MakePaddingTorrent ("padded-rpc"));
	assert (paddedTorrent && paddedId > 0);
	assert (paddedTorrent->GetFiles ().size () == 3 && paddedTorrent->GetFiles ()[1]->IsPadding ());
	assert (paddedTorrent->GetFilePriorities () == std::vector<uint8_t> ({ 1, 1, 1 }));
	auto work = boost::asio::make_work_guard (service);
	auto & diskService = tunnel->GetDiskIOService ();
	auto diskWork = boost::asio::make_work_guard (diskService);
	std::jthread disk ([&] { diskService.run (); });
	std::jthread engine ([&] { service.run (); });
	auto stopEngine = i2p::modern::ScopeExit (
		[&]
		{
			tunnel->Stop ();
			diskWork.reset ();
			disk.join ();
			destination->Stop ();
			service.stop ();
			engine.join ();
			tunnel.reset ();
		});
	{
		auto promise = std::make_shared<std::promise<void>> ();
		auto future = promise->get_future ();
		boost::asio::post (tunnel->GetDiskIOService (), [promise] { promise->set_value (); });
		assert (future.wait_for (std::chrono::seconds (2)) == std::future_status::ready);
	}
	assert (!std::filesystem::exists (dir.path / "padded-rpc" / "padding.bin"));
	assert (!std::filesystem::exists (dir.path / "padded-rpc" / "padding.bin.part"));
	TorrentsRPCServer server ("127.0.0.1", 0);
	server.AddTunnel ("", tunnel);
	server.Start ();
	boost::asio::io_context clients;
	auto call = [&] (const std::string & body)
	{
		boost::asio::ip::tcp::socket client (clients);
		client.connect (server.GetEndpoint ());
		boost::asio::write (client, boost::asio::buffer (RpcPost (body)));
		const auto response = ReadClosedRPC (client);
		const auto split = response.find ("\r\n\r\n");
		assert (split != std::string::npos);
		return boost::json::parse (response.substr (split + 4));
	};
	auto resultText = [] (const boost::json::value & response)
	{
		const auto & result = response.as_object ().at ("result").as_string ();
		return std::string_view (result.data (), result.size ());
	};

	const std::string metainfo = MakeMultiFileTorrent ("rpc-duplicate", { "file.bin" }, 16384, 1);
	const std::string encoded = i2p::data::ByteStreamToBase64 (
		std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (metainfo.data ()), metainfo.size ()));
	const std::string addBody = "{\"method\":\"torrent-add\",\"arguments\":{\"metainfo\":\"" + encoded + "\"}}";
	const auto added = call (addBody);
	assert (resultText (added) == "success");
	{
		const auto & arguments = added.as_object ().at ("arguments").as_object ();
		assert (arguments.contains ("torrent-added") && !arguments.contains ("torrent-duplicate"));
	}
	const auto duplicate = call (addBody);
	assert (resultText (duplicate) == "success");
	{
		const auto & arguments = duplicate.as_object ().at ("arguments").as_object ();
		assert (arguments.contains ("torrent-duplicate") && !arguments.contains ("torrent-added"));
	}

	const auto paddedFiles = call ("{\"method\":\"torrent-get\",\"arguments\":{\"ids\":[" + std::to_string (paddedId)
		+ "],\"fields\":[\"files\",\"fileStats\",\"wanted\",\"priorities\"]}}");
	assert (resultText (paddedFiles) == "success");
	const auto & torrents = paddedFiles.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (torrents.size () == 1);
	const auto & entry = torrents.front ().as_object ();
	const auto & files = entry.at ("files").as_array ();
	assert (files.size () == 2);
	for (const auto & file : files)
	{
		const auto & name = file.as_object ().at ("name").as_string ();
		assert (std::string_view (name.data (), name.size ()).find ("padding") == std::string_view::npos);
	}
	const auto & stats = entry.at ("fileStats").as_array ();
	const auto & wanted = entry.at ("wanted").as_array ();
	const auto & priorities = entry.at ("priorities").as_array ();
	assert (stats.size () == 2 && wanted.size () == 2 && priorities.size () == 2);
	for (size_t i = 0; i < 2; ++i)
	{
		assert (wanted[i].as_int64 () == 1);
		assert (priorities[i].as_int64 () == 1);
		assert (stats[i].as_object ().at ("wanted").as_bool ());
		assert (stats[i].as_object ().at ("priority").as_int64 () == 0);
	}

	// A missing arguments object is equivalent to an empty one; method
	// validation still reports its own error instead of a parse failure.
	assert (resultText (call (R"({"method":"session-get"})")) == "success");
	assert (resultText (call (R"({"method":"torrent-get"})")) == "Invalid Request");
	assert (resultText (call (R"({"method":"torrent-get","arguments":null})")) == "Invalid Request");
	assert (resultText (call (R"({"method":"torrent-add"})")) == "Invalid Request");
	// A missing selection means all. Empty and unknown selections are
	// no-ops, and a repeated ID is admitted exactly once.
	assert (resultText (call (R"({"method":"torrent-remove","arguments":{"ids":[]}})")) == "success");
	assert (resultText (call (R"({"method":"torrent-remove","arguments":{"ids":[2147483647]}})")) == "success");
	assert (resultText (call (R"({"method":"torrent-remove","arguments":{"delete-local-data":1}})"))
		== "Invalid Request");
	assert (tunnel->GetTorrents ().size () == 2 && !paddedTorrent->IsRemoved ());
	const auto selected = std::to_string (paddedId);
	assert (resultText (call ("{\"method\":\"torrent-remove\",\"arguments\":{\"ids\":[" + selected + ","
		+ selected + "]}}")) == "success");
	assert (paddedTorrent->IsRemoved () && tunnel->GetTorrents ().size () == 1);
	assert (resultText (call (R"({"method":"torrent-remove"})")) == "success");
	assert (tunnel->GetTorrents ().empty ());
	server.Stop ();
}

void TestRemovalQueueAndReadd ()
{
	TempDir dir { MakeTempDir () };
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> ("remove-test", destination, dir.path.string (), "", false);
	const auto content = MakeMultiFileTorrent ("queued", { "file.bin" }, 32768, 2);
	auto [torrent, id] = tunnel->AddTorrent (content);
	assert (torrent && id > 0);
	const auto conflict = MakeMultiFileTorrent ("queued", { "different.bin" });
	Torrent contender (conflict);
	assert (contender.IsValid () && contender.GetInfoHash () != torrent->GetInfoHash ());
	bool unavailable = false;
	assert (!tunnel->AddTorrent (conflict, &unavailable).first && unavailable);
	for (const auto * name : { "queued.part", "queued.resume", "queued.torrent" })
		assert (!tunnel->AddTorrent (MakeMultiFileTorrent (name, { "different.bin" })).first);
#ifdef _WIN32
	assert (!tunnel->AddTorrent (MakeMultiFileTorrent ("Queued", { "different.bin" })).first);
#endif
	auto other = std::make_shared<TorrentsTunnel> ("other", destination, dir.path.string (), "", false);
	assert (!other->AddTorrent (conflict).first);
	assert (!other->AddMagnet ("magnet:?xt=urn:btih:" + ToHexString (torrent->GetInfoHash ())).first);
#ifndef _WIN32
	TempDir aliases { MakeTempDir () };
	std::filesystem::create_directory_symlink (dir.path.parent_path (), aliases.path / "link");
	const auto alternate = aliases.path / "link" / dir.path.filename ();
	auto alias = std::make_shared<TorrentsTunnel> ("alias", destination, alternate.string (), "", false);
	assert (!alias->AddTorrent (conflict).first);
	assert (!alias->AddMagnet ("magnet:?xt=urn:btih:" + ToHexString (torrent->GetInfoHash ())).first);
#endif
	auto [magnet, pendingId] = tunnel->AddMagnet ("magnet:?xt=urn:btih:" + ToHexString (contender.GetInfoHash ()));
	assert (magnet && pendingId > 0 && !magnet->IsValid ());
	const auto & info = contender.GetInfo ();
	tunnel->UpdateTorrentInfo (magnet, { reinterpret_cast<const char *> (info.data ()), info.size () });
	assert (magnet->IsStopped () && magnet->GetError () == eTorrentErrorLocation);
	magnet->SetStopped (false);
	assert (magnet->IsStopped () && magnet->GetFullPath ().empty ());
	assert (tunnel->RemoveTorrent (pendingId, true));
	const auto state = std::filesystem::path (".openi2pd-state") / (ToHexString (torrent->GetInfoHash ()) + ".state");
	std::filesystem::create_directories (dir.path / state.parent_path ());
	{
		std::ofstream file (dir.path / state);
		file << "old settings";
	}
	std::filesystem::create_directories (dir.path / "queued");
	{
		std::ofstream file (dir.path / "queued" / "file.bin");
		file << "retained";
	}
	assert (tunnel->RemoveTorrent (id, false));
	assert (torrent->IsRemoved ());
	assert (!tunnel->AddTorrent (content).first); // cleanup not dispatched yet
	assert (!tunnel->AddTorrent (conflict).first);
	assert (!other->AddTorrent (conflict).first);
	// Drive both domains explicitly, without threads, sleeps, a router or
	// peers.
	auto pump = [&]
	{
		for (unsigned pass = 0; pass < 8; ++pass)
		{
			service.restart ();
			service.poll ();
			tunnel->GetDiskIOService ().restart ();
			tunnel->GetDiskIOService ().poll ();
		}
	};
	pump ();
	assert (!std::filesystem::exists (dir.path / state));
	assert (!std::filesystem::exists (dir.path / "queued.torrent"));
	assert (std::filesystem::exists (dir.path / "queued" / "file.bin"));
	struct GrantChecks
	{
		bool matches = true, release = true;
		unsigned checked = 0, retired = 0;
	};
	auto grants = std::make_shared<GrantChecks> ();
	TorrentGrant::Install (
		[grants] (const std::string & name, const std::string &, bool documents)
		{
			assert (name == "remove-test" && !documents && !TorrentGrant::BeginChange ());
			++grants->checked;
			return grants->matches;
		},
		[grants] (const std::string & name, const std::string &)
		{
			assert (name == "remove-test" && !TorrentGrant::BeginChange ());
			++grants->retired;
			return grants->release;
		});
	auto [replacement, replacementID] = tunnel->AddTorrent (content);
	assert (replacement && replacement != torrent && replacementID > 0 && !replacement->IsRemoved ());
	// Simulate a disk transaction that passed authorization before
	// removal.
	// Revocation must not wait for this running transaction, and its late
	// write must still precede the serialized cleanup, never resurrect
	// state.
	boost::asio::post (tunnel->GetDiskIOService (),
		[&]
		{
			assert (tunnel->RemoveTorrent (replacementID, false));
			assert (!tunnel->AddTorrent (content).first);
			std::ofstream file (dir.path / state);
			file << "late old transaction";
		});
	pump ();
	assert (!std::filesystem::exists (dir.path / state));
	assert (!grants->checked && grants->retired == 1);
	// Named cleanup leaves unrelated files in the reserved
	// subtree untouched, even when removing the payload.
	auto [owned, ownedId] = tunnel->AddTorrent (MakeMultiFileTorrent ("mixed", { "owned" }, 32768, 2));
	assert (owned && ownedId > 0);
	std::filesystem::create_directories (dir.path / "mixed");
	assert (CreateFileWithSizeNoFollow (dir.path / "mixed" / "owned", 32768));
#ifndef _WIN32
	// Restart after linking the final name and before unlinking
	// staging. File preparation must recover before verification.
	const auto interrupted = dir.path / "mixed" / "owned.part";
	std::filesystem::create_hard_link (dir.path / "mixed" / "owned", interrupted);
#endif
	assert (WriteFileNoFollow (dir.path / "mixed" / "foreign", "keep", 4));
	pump ();
#ifndef _WIN32
	assert (!std::filesystem::exists (interrupted));
	assert (std::filesystem::hard_link_count (dir.path / "mixed" / "owned") == 1);
#endif
	assert (tunnel->RemoveTorrent (ownedId, true));
	assert (!TorrentGrant::BeginChange ());
	pump ();
	assert (!std::filesystem::exists (dir.path / "mixed" / "owned"));
	assert (std::filesystem::file_size (dir.path / "mixed" / "foreign") == 4);
	assert (grants->checked == 1 && grants->retired == 2);

	// The picker changed storage before the transfer switched backend.
	// Preserve recovery data and the old payload together.
	const auto changed = MakeMultiFileTorrent ("changed", { "owned" }, 32768, 2);
	auto [stale, staleID] = tunnel->AddTorrent (changed);
	assert (stale && staleID > 0);
	std::filesystem::create_directories (dir.path / "changed");
	assert (CreateFileWithSizeNoFollow (dir.path / "changed" / "owned", 32768));
	pump ();
	grants->matches = false;
	assert (tunnel->RemoveTorrent (staleID, true));
	pump ();
	assert (grants->checked == 2 && grants->retired == 2);
	assert (std::filesystem::exists (dir.path / "changed.torrent"));
	assert (std::filesystem::file_size (dir.path / "changed" / "owned") == 32768);
	assert (!tunnel->AddTorrent (changed).first);

	// A failed provider release keeps both leases even after a successful
	// metadata-only cleanup. Other removals may still acquire the gate.
	const auto retained = MakeMultiFileTorrent ("retained", { "owned" }, 32768, 2);
	auto [blocked, blockedID] = tunnel->AddTorrent (retained);
	assert (blocked && blockedID > 0);
	pump ();
	grants->release = false;
	assert (tunnel->RemoveTorrent (blockedID, false));
	pump ();
	assert (grants->checked == 2 && grants->retired == 3);
	assert (!std::filesystem::exists (dir.path / "retained.torrent"));
	assert (!tunnel->AddTorrent (retained).first);
	assert (!other->AddTorrent (MakeMultiFileTorrent ("retained", { "other" })).first);
	grants->release = true;
	auto [last, lastID] = tunnel->AddTorrent (content);
	assert (last && lastID > 0);
	assert (tunnel->RemoveTorrent (lastID, false));
	// A nonempty directory at the exact metadata filename must fail
	// closed;
	// cleanup must never recurse into it or permit a replacement
	// afterward.
	std::filesystem::create_directory (dir.path / state);
	{
		std::ofstream file (dir.path / state / "keep");
		file << "keep";
	}
	pump ();
	assert (std::filesystem::exists (dir.path / state / "keep"));
	assert (grants->retired == 3);
	const auto change = TorrentGrant::BeginChange ();
	assert (change && TorrentGrant::EndChange (change));
	assert (!tunnel->AddTorrent (content).first);
	assert (!other->AddTorrent (conflict).first);
	tunnel.reset ();
}

void TestMetadataRemovalNoFollow ()
{
	TempDir dir { MakeTempDir () }, outside { MakeTempDir () };
	std::string error;
	assert (RemoveFileNoFollow (dir.path, "missing/file.state", error));
	assert (!RemoveFileNoFollow (dir.path, "../escape.state", error));
	std::filesystem::create_directory (dir.path / "directory.state");
	assert (!RemoveFileNoFollow (dir.path, "directory.state", error));
	{
		std::ofstream file (dir.path / "regular.state");
		file << "state";
	}
	assert (RemoveFileNoFollow (dir.path, "regular.state", error));
	assert (!std::filesystem::exists (dir.path / "regular.state"));
#ifndef _WIN32
	{
		std::ofstream file (outside.path / "keep.state");
		file << "keep";
	}
	std::filesystem::create_directory_symlink (outside.path, dir.path / "linked");
	assert (!RemoveFileNoFollow (dir.path, "linked/keep.state", error));
	assert (std::filesystem::exists (outside.path / "keep.state"));
	std::filesystem::create_symlink (outside.path / "keep.state", dir.path / "leaf.state");
	assert (RemoveFileNoFollow (dir.path, "leaf.state", error));
	assert (std::filesystem::exists (outside.path / "keep.state"));
#endif
}

void TestResumeWriteAndRead ()
{
	TempDir dir;
	dir.path = MakeTempDir ();

	const std::string secret ("KEEP");
	auto victim = dir.path / "victim.txt";
	{
		std::ofstream f (victim, std::ofstream::binary);
		f.write (secret.data (), secret.size ());
	}

	Torrent torrent (MakeMultiFileTorrent ("resume-root", { "file.bin" }, 32768, 2));
	assert (torrent.GetError () == eTorrentErrorNoError);
	torrent.SetFullPath (dir.path / "resume-root");
	// One complete and one incomplete piece makes the bitfield
	// indeterminate,
	// which is the state that is persisted to the resume file.
	torrent.GetPiece (0).Complete ();

	auto resumePath = dir.path / "resume-root.resume";
	std::error_code ec;
	std::filesystem::remove (resumePath, ec);
	std::filesystem::create_symlink (victim, resumePath, ec);
	if (!ec)
	{
		torrent.SaveTorrentResumeFile ();
		assert (std::filesystem::is_symlink (std::filesystem::symlink_status (resumePath)));
	}
	std::filesystem::remove (resumePath, ec);
	torrent.SaveTorrentResumeFile ();
	assert (std::filesystem::is_regular_file (std::filesystem::symlink_status (resumePath)));
	assert (std::filesystem::file_size (resumePath) == 1); // 2 pieces -> one byte

	// Nothing above may have modified the victim.
	{
		std::ifstream f (victim, std::ifstream::binary);
		std::string content ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char> ());
		assert (content == secret);
	}

	std::vector<uint8_t> content;
	std::string error;
	// Reading through a symlinked resume path must not expose the target.
	ec.clear ();
	std::filesystem::remove (resumePath, ec);
	std::filesystem::create_symlink (victim, resumePath, ec);
	if (!ec)
	{
		assert (!ReadFileBoundedNoFollow (resumePath, 64, content, error));
		std::filesystem::remove (resumePath, ec);
	}
	// Empty and oversized/truncated resume payloads are rejected before
	// any
	// bitfield is applied.
	{
		std::ofstream f (resumePath, std::ofstream::binary | std::ofstream::trunc);
	}
	assert (!ReadFileBoundedNoFollow (resumePath, 1, content, error));
	{
		std::ofstream f (resumePath, std::ofstream::binary | std::ofstream::trunc);
		f.put ('\x80');
		f.put ('\x00');
	}
	assert (!ReadFileBoundedNoFollow (resumePath, 1, content, error));
	assert (ReadFileBoundedNoFollow (resumePath, 2, content, error));
	assert (content.size () == 2);
}
}

// Keep a direct stderr progress marker before every case. CTest captures
// it and prints it on failure, so a crash without a stack still identifies
// the executing case on platforms such as OpenBSD.
#define RUN_TEST(name)                                                                                                 \
	do                                                                                                                 \
	{                                                                                                                  \
		std::fprintf (stderr, "[test] %s\n", #name);                                                                   \
		std::fflush (stderr);                                                                                          \
		name ();                                                                                                       \
	} while (false)

int main ()
{
	RUN_TEST (TestInboundAcceptAuthority);
	RUN_TEST (TestPeerDialAuthority);
	RUN_TEST (TestInitialDiscoveryAuthority);
	RUN_TEST (TestMagnetDiscoveryWaitsForDurability);
	RUN_TEST (TestMagnetRecovery);
	RUN_TEST (TestRPCAdmissionAndRestart);
	RUN_TEST (TestRPCMetadataFields);
	RUN_TEST (TestRPCNullPeerIdentity);
	RUN_TEST (TestNullPeerIdentityConnectionPaths);
	RUN_TEST (TestRPCExpiredRequestDoesNotMutate);
	RUN_TEST (TestTunnelTimerAuthority);
	RUN_TEST (TestFailedIsolatedStorageStartCleanup);
	RUN_TEST (TestRPCDuplicatePaddingAndErrors);
	RUN_TEST (TestI2PTrackerHostValidation);
	RUN_TEST (TestPieceBlockBounds);
	RUN_TEST (TestCanAcceptPieceBlock);
	RUN_TEST (TestPeerMessageFraming);
	RUN_TEST (TestPieceRequestRelease);
	RUN_TEST (TestPieceCorruptionAndReset);
	RUN_TEST (TestCorruptResumeBitfield);
	RUN_TEST (TestInfoIsNotCopied);
	RUN_TEST (TestPeerMetadataCeilingSplit);
	RUN_TEST (TestPeerTerminalDrain);
	RUN_TEST (TestMagnetFastNegotiation);
	RUN_TEST (TestLocalHttpMetainfoCeiling);
	RUN_TEST (TestRoutingTableOwnership);
	RUN_TEST (TestDHTRequestBounds);
	RUN_TEST (TestDHTPeerBounds);
	RUN_TEST (TestExclusivePayloadNames);
	RUN_TEST (TestTorrentFileIO);
	RUN_TEST (TestPaddingPayloadContract);
	RUN_TEST (TestUnsafeTorrentPaths);
	RUN_TEST (TestStrictBencodedStringList);
	RUN_TEST (TestReservedDeviceNames);
	RUN_TEST (TestPathContainment);
#ifndef _WIN32
	RUN_TEST (TestTorrentFileSymlinkRejection);
#endif
	RUN_TEST (TestResumeWriteAndRead);
	RUN_TEST (TestRemovedTorrentPersistence);
	RUN_TEST (TestRemovalQueueAndReadd);
	RUN_TEST (TestMetadataRemovalNoFollow);
	return 0;
}

#else

int main ()
{
	return 0;
}

#endif
