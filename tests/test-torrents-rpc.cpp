/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test torrents RPC fields and argument validation.
 *
 * Exercises torrent-get real-state fields (including lexical file names and
 * trackerStats without fabricated scrape/start values), session-get real
 * settings, strict torrent-set field rejection without partial mutation and
 * the bounded JSON-RPC error order through the production loopback listener.
 */

#include <cassert>
#include <cstdio>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <boost/asio.hpp>
#include <boost/json.hpp>

#include "Base.h"
#include "Destination.h"
#include "Modern.h"
#include "Streaming.h"
#include "TemporaryDirectory.h"
#include "Timestamp.h"
#include "Torrents.h"
#include "TorrentsControl.h"
#include "TorrentsRPC.h"
#include "TorrentsTunnel.h"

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
};
}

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

// Every file is 8192 bytes and shares 16384-byte pieces. Optional
// top-level creation date and private marker exercise real-state
// torrent-get fields. Each path is a list of metainfo components so tests
// can cover nested, sanitized and UTF-8 names without filesystem access.
std::string MakeRpcTorrentFiles (
	std::string_view name, const std::vector<std::vector<std::string_view>> & files, bool privateTorrent,
	std::optional<int64_t> creationDate = std::nullopt)
{
	constexpr size_t fileLength = 8192;
	constexpr size_t pieceLength = 16384;
	const size_t totalLength = fileLength * files.size ();
	const size_t pieceCount = (totalLength + pieceLength - 1) / pieceLength;
	const std::string hashes (SHA_DIGEST_LENGTH * pieceCount, 'A');
	const auto file = [&] (const std::vector<std::string_view> & components)
	{
		std::string path ("l");
		for (const auto component : components) path += Bytes (component);
		path += "e";
		return Dict ({ { "length", "i" + std::to_string (fileLength) + "e" }, { "path", std::move (path) } });
	};
	std::string info ("d");
	info += Bytes ("files") + "l";
	for (const auto & components : files) info += file (components);
	info += "e";
	info += Bytes ("name") + Bytes (name);
	info += Bytes ("piece length") + "i16384e";
	info += Bytes ("pieces") + Bytes (hashes);
	if (privateTorrent) info += Bytes ("private") + "i1e";
	info += "e";
	std::string outer ("d");
	outer += Bytes ("announce") + Bytes ("http://tracker.i2p/announce");
	if (creationDate) outer += Bytes ("creation date") + "i" + std::to_string (*creationDate) + "e";
	outer += Bytes ("info") + info + "e";
	return outer;
}

std::string MakeRpcTorrent (
	std::string_view name, bool privateTorrent, std::optional<int64_t> creationDate = std::nullopt)
{
	return MakeRpcTorrentFiles (name, { { "one.bin" }, { "two.bin" } }, privateTorrent, creationDate);
}

std::string Utf8Path (const std::filesystem::path & path)
{
	const auto utf8 = path.u8string ();
	return std::string (reinterpret_cast<const char *> (utf8.data ()), utf8.size ());
}

std::string_view JsonString (const boost::json::value & value)
{
	const auto & text = value.as_string ();
	return std::string_view (text.data (), text.size ());
}

void TestRpcFieldsAndSetValidation ()
{
	i2p::test::TemporaryDirectory directory;
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto tunnel = std::make_shared<TorrentsTunnel> (
		"rpc-fields", destination, directory.Path ().string (), "", false);

	const std::string publicName = "rpc-测试-ñ";
	const std::string publicContent = MakeRpcTorrent (publicName, false, 1700000000);
	auto [publicTorrent, publicId] = tunnel->AddTorrent (publicContent);
	auto [privateTorrent, privateId] = tunnel->AddTorrent (MakeRpcTorrent ("rpc-private", true));
	assert (publicTorrent && privateTorrent && publicId > 0 && privateId > 0);
	assert (publicTorrent->IsPrivate () == false && privateTorrent->IsPrivate ());
	assert (publicTorrent->GetCreationDate () && *publicTorrent->GetCreationDate () == 1700000000);
	assert (!privateTorrent->GetCreationDate ());
	assert (publicTorrent->GetFilePriorities () == std::vector<uint8_t> ({ 1, 1 }));

	// Attach live connections with known origins so peersFrom is checked
	// against real PeerConnection state rather than a placeholder object.
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (destination);
	std::vector<std::shared_ptr<PeerConnection>> peers;
	auto addPeer = [&] (PeerConnectionOrigin origin)
	{
		auto peerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto stream = std::make_shared<i2p::stream::Stream> (service, streaming);
		i2p::stream::StreamReceiveTestAccess::SetIdentity (*stream, peerKeys.GetPublic ());
		auto peer = std::make_shared<PeerConnection> (tunnel, stream, publicTorrent, origin);
		assert (publicTorrent->AddConnection (peer, 0));
		peers.push_back (std::move (peer));
	};
	addPeer (ePeerConnectionOriginTracker);
	addPeer (ePeerConnectionOriginPEX);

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
		return JsonString (response.as_object ().at ("result"));
	};
	auto getTrackerStatsEntry = [&] (int id, std::string_view announce) -> boost::json::object
	{
		const auto response = call ("{\"method\":\"torrent-get\",\"arguments\":{\"ids\":[" + std::to_string (id)
			+ "],\"fields\":[\"trackerStats\"]}}");
		assert (resultText (response) == "success");
		const auto & torrents = response.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
		assert (torrents.size () == 1);
		for (const auto & item : torrents.front ().as_object ().at ("trackerStats").as_array ())
		{
			const auto & tracker = item.as_object ();
			if (JsonString (tracker.at ("announce")) == announce) return tracker;
		}
		assert (false);
		return boost::json::object { };
	};
	auto getFiles = [&] (int id)
	{
		const auto response = call ("{\"method\":\"torrent-get\",\"arguments\":{\"ids\":[" + std::to_string (id)
			+ "],\"fields\":[\"files\"]}}");
		assert (resultText (response) == "success");
		const auto & torrents = response.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
		assert (torrents.size () == 1);
		return torrents.front ().as_object ().at ("files").as_array ();
	};

	// session-get exposes the configured session state: UTF-8 paths,
	// DHT capability, peer bounds from the tunnel and an explicit unknown
	// free-space sentinel instead of a fabricated capacity.
	const auto session = call (R"({"method":"session-get","arguments":{},"tag":7})");
	assert (resultText (session) == "success");
	assert (session.as_object ().at ("tag").as_int64 () == 7);
	const auto & sessionArguments = session.as_object ().at ("arguments").as_object ();
	assert (!sessionArguments.at ("dht-enabled").as_bool ());
	assert (JsonString (sessionArguments.at ("download-dir")) == Utf8Path (directory.Path ()));
	assert (JsonString (sessionArguments.at ("incomplete-dir")) == Utf8Path (directory.Path ()));
	assert (sessionArguments.at ("download-dir-free-space").as_int64 () == -1);
	assert (sessionArguments.at ("peer-limit-global").as_int64 () == static_cast<int64_t> (MAX_TOTAL_PEERS));
	assert (sessionArguments.at ("peer-limit-per-torrent").as_int64 ()
		== static_cast<int64_t> (tunnel->PeerCeiling ()));
	assert (sessionArguments.at ("peer-port").as_int64 () == TORRENT_PORT);

	const auto getBody = "{\"method\":\"torrent-get\",\"arguments\":{\"ids\":[" + std::to_string (publicId) + ","
		+ std::to_string (privateId)
		+ "],\"fields\":[\"name\",\"isPrivate\",\"dateCreated\",\"totalSize\",\"sizeWhenDone\",\"wanted\","
		  "\"priorities\",\"fileStats\",\"recheckProgress\",\"peersFrom\",\"isStalled\",\"labels\","
		  "\"queuePosition\",\"seedRatioMode\",\"seedRatioLimit\",\"files\"]}}";
	const auto fieldsResult = call (getBody);
	assert (resultText (fieldsResult) == "success");
	const auto & entries = fieldsResult.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (entries.size () == 2);
	const boost::json::object * publicEntry = nullptr;
	const boost::json::object * privateEntry = nullptr;
	for (const auto & entry : entries)
	{
		const auto & object = entry.as_object ();
		const auto id = object.at ("id").as_int64 ();
		if (id == publicId)
			publicEntry = &object;
		else if (id == privateId)
			privateEntry = &object;
	}
	assert (publicEntry && privateEntry);
	assert (JsonString (publicEntry->at ("name")) == publicName);
	assert (!publicEntry->at ("isPrivate").as_bool ());
	assert (publicEntry->at ("dateCreated").as_int64 () == 1700000000);
	assert (publicEntry->at ("totalSize").as_int64 () == 16384);
	assert (publicEntry->at ("sizeWhenDone").as_int64 () == 16384);
	const auto & wanted = publicEntry->at ("wanted").as_array ();
	const auto & priorities = publicEntry->at ("priorities").as_array ();
	const auto & fileStats = publicEntry->at ("fileStats").as_array ();
	assert (wanted.size () == 2 && priorities.size () == 2 && fileStats.size () == 2);
	for (size_t index = 0; index < 2; ++index)
	{
		assert (wanted[index].as_int64 () == 1);
		assert (priorities[index].as_int64 () == 1);
		assert (fileStats[index].as_object ().at ("wanted").as_bool ());
		assert (fileStats[index].as_object ().at ("priority").as_int64 () == 0);
	}
	const auto & recheckProgress = publicEntry->at ("recheckProgress");
	assert ((recheckProgress.is_double () ? recheckProgress.as_double ()
										  : static_cast<double> (recheckProgress.as_int64 ()))
		== 0.0);
	const auto & publicFiles = publicEntry->at ("files").as_array ();
	assert (publicFiles.size () == 2);
	const std::string publicFirstFile = publicName + "/one.bin";
	const std::string publicSecondFile = publicName + "/two.bin";
	assert (JsonString (publicFiles[0].as_object ().at ("name")) == publicFirstFile);
	assert (JsonString (publicFiles[1].as_object ().at ("name")) == publicSecondFile);
	assert (publicFiles[0].as_object ().at ("length").as_int64 () == 8192);
	assert (publicFiles[1].as_object ().at ("length").as_int64 () == 8192);
	const auto & peersFrom = publicEntry->at ("peersFrom").as_object ();
	assert (peersFrom.at ("fromTracker").as_int64 () == 1);
	assert (peersFrom.at ("fromPex").as_int64 () == 1);
	assert (peersFrom.at ("fromIncoming").as_int64 () == 0);
	assert (peersFrom.at ("fromDht").as_int64 () == 0);
	assert (peersFrom.at ("fromLpd").as_int64 () == 0);
	assert (peersFrom.at ("fromManual").as_int64 () == 0);
	for (const auto * absent : { "isStalled", "labels", "queuePosition", "seedRatioMode", "seedRatioLimit" })
		assert (!publicEntry->contains (absent));
	assert (privateEntry->at ("isPrivate").as_bool ());
	assert (!privateEntry->contains ("dateCreated"));
	assert (!privateEntry->contains ("isStalled") && !privateEntry->contains ("labels"));

	// Table format keeps one stable column per requested field; omitted
	// fields stay null and UTF-8 names remain unchanged.
	const auto tableBody = "{\"method\":\"torrent-get\",\"arguments\":{\"ids\":[" + std::to_string (publicId)
		+ "],\"format\":\"table\",\"fields\":[\"name\",\"isPrivate\",\"dateCreated\",\"isStalled\",\"labels\","
		  "\"peersFrom\"]}}";
	const auto tableResult = call (tableBody);
	assert (resultText (tableResult) == "success");
	const auto & table = tableResult.as_object ().at ("arguments").as_object ().at ("torrents").as_array ();
	assert (table.size () == 2 && table[0].as_array ().size () == 7 && table[1].as_array ().size () == 7);
	const auto & header = table[0].as_array ();
	const auto & row = table[1].as_array ();
	assert (JsonString (header[0]) == "id" && JsonString (header[1]) == "name");
	assert (row[0].as_int64 () == publicId && JsonString (row[1]) == publicName);
	assert (!row[2].as_bool () && row[3].as_int64 () == 1700000000);
	assert (row[4].is_null () && row[5].is_null ());
	assert (row[6].as_object ().at ("fromTracker").as_int64 () == 1);

	// trackerStats reports only stored tracker state. Scrape and
	// request-start/timeout fields are omitted instead of fabricated, and
	// an unset or overdue schedule reports nextAnnounceTime 0 instead of
	// claiming the announce is due right now.
	const auto initialTracker = getTrackerStatsEntry (publicId, "http://tracker.i2p/announce");
	assert (JsonString (initialTracker.at ("announce")) == "http://tracker.i2p/announce");
	assert (JsonString (initialTracker.at ("host")) == "tracker.i2p");
	assert (initialTracker.at ("tier").as_int64 () == -1);
	const auto trackerSlot = static_cast<size_t> (initialTracker.at ("id").as_int64 ());
	for (const auto * absent : { "scrapeState", "hasScraped", "lastScrapeTime", "lastScrapeStartTime",
			 "nextScrapeTime", "lastScrapeResult", "lastScrapeSucceeded", "lastScrapeTimedOut", "lastAnnounceStartTime",
			 "lastAnnounceTimedOut" })
		assert (!initialTracker.contains (absent));

	publicTorrent->SetTrackerError (trackerSlot, "");
	publicTorrent->SetNextTrackerRequestTime (trackerSlot, 0);
	const auto idleTracker = getTrackerStatsEntry (publicId, "http://tracker.i2p/announce");
	assert (idleTracker.at ("announceState").as_int64 () == 0);
	assert (idleTracker.at ("nextAnnounceTime").as_int64 () == 0);
	assert (JsonString (idleTracker.at ("lastAnnounceResult")) == "");
	assert (!idleTracker.at ("lastAnnounceSucceeded").as_bool ());

	publicTorrent->ReportTrackerFailure (trackerSlot, "No response");
	const auto failedTracker = getTrackerStatsEntry (publicId, "http://tracker.i2p/announce");
	assert (JsonString (failedTracker.at ("lastAnnounceResult")) == "No response");
	assert (!failedTracker.at ("lastAnnounceSucceeded").as_bool ());
	assert (failedTracker.at ("nextAnnounceTime").as_int64 () > 0);

	publicTorrent->HandleDatagramTrackerResponse (trackerSlot, 900, nullptr, 0, 3, 4);
	const auto successTracker = getTrackerStatsEntry (publicId, "http://tracker.i2p/announce");
	assert (JsonString (successTracker.at ("lastAnnounceResult")) == "Success");
	assert (successTracker.at ("lastAnnounceSucceeded").as_bool ());
	assert (successTracker.at ("hasAnnounced").as_bool ());
	assert (successTracker.at ("seederCount").as_int64 () == 3);
	assert (successTracker.at ("leecherCount").as_int64 () == 4);
	const auto lastAnnounce = successTracker.at ("lastAnnounceTime").as_int64 ();
	assert (lastAnnounce > 0);
	assert (successTracker.at ("nextAnnounceTime").as_int64 () > lastAnnounce);

	const auto nowMonotonic = i2p::util::GetMonotonicMilliseconds ();
	assert (nowMonotonic > 0);
	publicTorrent->SetNextTrackerRequestTime (trackerSlot, nowMonotonic - 1);
	const auto expiredTracker = getTrackerStatsEntry (publicId, "http://tracker.i2p/announce");
	assert (expiredTracker.at ("nextAnnounceTime").as_int64 () == 0);
	assert (expiredTracker.at ("announceState").as_int64 () == 0);

	// Bounded validation and existing error order remain intact.
	assert (resultText (call (R"({"method":"torrent-get","arguments":{"ids":0,"fields":["name"],"format":1}})"))
		== "Invalid torrent ids");
	assert (resultText (call (R"({"method":"torrent-get","arguments":{"fields":[1]}})")) == "Invalid Request");
	std::string tooManyFields = R"({"method":"torrent-get","arguments":{"fields":[)";
	for (size_t index = 0; index < 65; ++index)
	{
		if (index) tooManyFields += ",";
		tooManyFields += "\"name\"";
	}
	tooManyFields += "]}}";
	assert (resultText (call (tooManyFields)) == "Too many fields");

	// torrent-set rejects unsupported and unknown keys with fixed messages
	// and leaves torrent priorities and the tracker registry untouched.
	const auto trackerCount = tunnel->GetNumTrackers ();
	const auto initialPriorities = publicTorrent->GetFilePriorities ();
	const auto initialPeerLimit = publicTorrent->PeerLimit ();
	const std::vector<std::pair<std::string, std::string_view>> unsupported = {
		{ R"("seedRatioLimit":2.0)", "Seed ratio limits are not supported" },
		{ R"("seedRatioMode":1)", "Seed ratio limits are not supported" },
		{ R"("labels":["x"])", "Torrent labels are not supported" },
		{ R"("queuePosition":1)", "Torrent queues are not supported" },
		{ R"("peer-limit":10)", "Per-torrent peer limits are not supported" },
		{ R"("downloadDir":"/tmp")", "Torrent relocation is not supported" },
		{ R"("files-wanted":[0])", "File priority changes are not supported by the torrents RPC" },
		{ R"("files-unwanted":[1])", "File priority changes are not supported by the torrents RPC" },
		{ R"("priority-low":[0])", "File priority changes are not supported by the torrents RPC" },
		{ R"("priority-normal":[0])", "File priority changes are not supported by the torrents RPC" },
		{ R"("priority-high":[0])", "File priority changes are not supported by the torrents RPC" },
		{ R"("downloadLimit":10)", "Per-torrent transfer limits are not supported" },
		{ R"("trackerRemove":[0])", "Per-torrent tracker edits are not supported" },
		{ R"("sequentialDownload":true)", "Sequential download is not supported" },
		{ R"("unknown-field":true)", "Unsupported torrent-set field" }
	};
	for (const auto & [field, expected] : unsupported)
	{
		const auto body = "{\"method\":\"torrent-set\",\"arguments\":{\"ids\":[" + std::to_string (publicId) + "],"
			+ std::string (field) + "}}";
		const auto response = call (body);
		assert (resultText (response) == expected);
		assert (response.as_object ().at ("arguments").as_object ().empty ());
	}
	const auto mixedPriority = call (
		R"({"method":"torrent-set","arguments":{"trackerAdd":["http://priority.i2p/announce"],"files-wanted":[0]}})");
	assert (resultText (mixedPriority) == "File priority changes are not supported by the torrents RPC");
	assert (tunnel->GetNumTrackers () == trackerCount);
	assert (publicTorrent->GetFilePriorities () == initialPriorities);
	const auto unchanged = call ("{\"method\":\"torrent-get\",\"arguments\":{\"ids\":["
		+ std::to_string (publicId) + "],\"fields\":[\"wanted\",\"priorities\",\"peer-limit\"]}}");
	assert (resultText (unchanged) == "success");
	const auto & unchangedEntry
		= unchanged.as_object ().at ("arguments").as_object ().at ("torrents").as_array ().front ().as_object ();
	const auto & unchangedWanted = unchangedEntry.at ("wanted").as_array ();
	const auto & unchangedPriorities = unchangedEntry.at ("priorities").as_array ();
	assert (unchangedWanted.size () == 2 && unchangedPriorities.size () == 2);
	for (size_t index = 0; index < 2; ++index)
	{
		assert (unchangedWanted[index].as_int64 () == 1);
		assert (unchangedPriorities[index].as_int64 () == initialPriorities[index]);
	}
	assert (unchangedEntry.at ("peer-limit").as_int64 () == static_cast<int64_t> (initialPeerLimit));

	// trackerAdd validation stays first (existing error order), then ids,
	// then unsupported keys; no branch mutates the registry before the
	// complete request has been accepted.
	const auto invalidTrackerAndField = call (
		R"({"method":"torrent-set","arguments":{"trackerAdd":["https://clearnet.example/announce"],"labels":["x"]}})");
	assert (resultText (invalidTrackerAndField) == "Tracker is not a valid I2P announce URL");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto invalidIds = call (
		R"({"method":"torrent-set","arguments":{"ids":0,"trackerAdd":["http://valid.i2p/announce"]}})");
	assert (resultText (invalidIds) == "Invalid torrent ids");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto mixedUnsupported = call (
		R"({"method":"torrent-set","arguments":{"trackerAdd":["http://atomic.i2p/announce"],"labels":["x"]}})");
	assert (resultText (mixedUnsupported) == "Torrent labels are not supported");
	assert (tunnel->GetNumTrackers () == trackerCount);

	// trackerAdd is tunnel-wide. A partial or empty selection must not widen
	// to all torrents; selecting every current id or omitting ids retains the
	// existing common-tracker behavior.
	const auto partialSelection
		= call ("{\"method\":\"torrent-set\",\"arguments\":{\"ids\":[" + std::to_string (publicId)
			+ "],\"trackerAdd\":[\"http://partial.i2p/announce\"]}}");
	assert (resultText (partialSelection) == "trackerAdd applies to all torrents");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto partialPriority
		= call ("{\"method\":\"torrent-set\",\"arguments\":{\"ids\":[" + std::to_string (publicId)
			+ "],\"trackerAdd\":[\"http://partial.i2p/announce\"],\"labels\":[\"x\"]}}");
	assert (resultText (partialPriority) == "trackerAdd applies to all torrents");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto emptyTrackerPartialIds
		= call ("{\"method\":\"torrent-set\",\"arguments\":{\"ids\":[" + std::to_string (publicId)
			+ "],\"trackerAdd\":[]}}");
	assert (resultText (emptyTrackerPartialIds) == "success");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto emptySelection = call (
		R"({"method":"torrent-set","arguments":{"ids":[],"trackerAdd":["http://empty.i2p/announce"]}})");
	assert (resultText (emptySelection) == "success");
	assert (tunnel->GetNumTrackers () == trackerCount);
	const auto allSelection
		= call ("{\"method\":\"torrent-set\",\"arguments\":{\"ids\":[" + std::to_string (publicId) + ","
			+ std::to_string (privateId) + "],\"trackerAdd\":[\"http://all.i2p/announce\"]}}");
	assert (resultText (allSelection) == "success");
	assert (tunnel->GetNumTrackers () == trackerCount + 1);
	const auto globalAdd = call (R"({"method":"torrent-set","arguments":{"trackerAdd":["http://global.i2p/announce"]}})");
	assert (resultText (globalAdd) == "success");
	assert (tunnel->GetNumTrackers () == trackerCount + 2);
	assert (resultText (call (R"({"method":"torrent-set","arguments":{"ids":[1,1,2]}})")) == "success");
	assert (tunnel->GetNumTrackers () == trackerCount + 2);

	// File names come purely from the validated metainfo layout. UTF-8
	// components, sanitized separators and a corrupted full path must not
	// trigger filesystem access or expose absolute/.. components.
	const std::string nestedDir = "目录";
	const std::string utf8File = "café-文件.bin";
	const auto [fileTorrent, fileId] = tunnel->AddTorrent (
		MakeRpcTorrentFiles ("rpc-路径-ñ", { { nestedDir, utf8File }, { "a/b" } }, false));
	assert (fileTorrent && fileId > 0);
	fileTorrent->GetFiles ().at (0)->SetFullPath (directory.Path () / ".." / "outside" / utf8File);
	fileTorrent->GetFiles ().at (1)->SetFullPath (std::filesystem::path ("/") / "etc" / "passwd");
	const auto fileNames = getFiles (fileId);
	assert (fileNames.size () == 2);
	assert (JsonString (fileNames[0].as_object ().at ("name")) == "rpc-路径-ñ/目录/café-文件.bin");
	assert (JsonString (fileNames[1].as_object ().at ("name")) == "rpc-路径-ñ/a_b");

	// A payload path blocked by a regular file leaves every payload file
	// missing; the metadata listing still succeeds.
	const std::string missingName = "rpc-missing";
	{
		std::ofstream blocker (directory.Path () / missingName);
		assert (blocker.good ());
		blocker << "block";
	}
	std::error_code existsError;
	assert (!std::filesystem::exists (directory.Path () / missingName / "absent.bin", existsError));
	const auto [missingTorrent, missingId]
		= tunnel->AddTorrent (MakeRpcTorrentFiles (missingName, { { "absent.bin" }, { "absent2.bin" } }, false));
	assert (missingTorrent && missingId > 0);
	const auto missingFiles = getFiles (missingId);
	assert (missingFiles.size () == 2);
	assert (JsonString (missingFiles[0].as_object ().at ("name")) == "rpc-missing/absent.bin");
	assert (JsonString (missingFiles[1].as_object ().at ("name")) == "rpc-missing/absent2.bin");

	// Unsafe metainfo path components are rejected at admission.
	assert (!tunnel->AddTorrent (MakeRpcTorrentFiles ("rpc-unsafe", { { ".." } }, false)).first);
	assert (!tunnel->AddTorrent (MakeRpcTorrentFiles ("rpc-unsafe", { { "/etc/passwd" } }, false)).first);
	server.Stop ();
}
}

int main ()
{
	std::fprintf (stderr, "[test] %s\n", "TestRpcFieldsAndSetValidation");
	std::fflush (stderr);
	TestRpcFieldsAndSetValidation ();
	return 0;
}

#else

int main ()
{
	return 0;
}

#endif
