/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Admission and allocation-failure transactions in the torrent registries.
 * Fixtures need no live peer. Removal tests join the service and disk
 * workers. Checkpoints precede the corresponding allocating operations.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <initializer_list>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <openssl/sha.h>
#include "Destination.h"
#include "I2PEndian.h"
#include "TorrentGrant.h"
#include "TorrentsDHT.h"
#include "TorrentsTunnel.h"

namespace i2p::torrents
{
struct TorrentPeerIDTestAccess
{
	static void RecordMetadata (Torrent & torrent)
	{
		torrent.m_MetadataUploaded = 16385;
		torrent.m_MetadataRejected = 3;
	}

	static void Fail (Torrent & torrent)
	{
		torrent.InitPeerID ([] (unsigned char *, int) { return 0; });
	}
	static void SetCapacity (Torrent & torrent, bool pending, bool managed)
	{
		torrent.m_CapacityPending = pending;
		torrent.m_CapacityManaged = managed;
	}
	static bool CapacityPending (const Torrent & torrent) { return torrent.m_CapacityPending; }
	static bool CapacityManaged (const Torrent & torrent) { return torrent.m_CapacityManaged; }
	static bool AnnounceAfterCapacity (const Torrent & torrent) { return torrent.m_AnnounceAfterCapacity; }
	static bool HasResumePersistence (const Torrent & torrent)
	{
		return static_cast<bool> (torrent.m_ResumePersistence);
	}
	static bool LayeredDownloadLimited (const Torrent & torrent) { return torrent.m_LayeredDownloadBudget.Limited (); }
	static bool LayeredDownloadReady (const Torrent & torrent) { return torrent.m_LayeredDownloadBudget.Ready (); }
	static bool ChargeLayeredDownload (Torrent & torrent, size_t bytes)
	{
		return torrent.m_LayeredDownloadBudget.Charge (bytes);
	}
};

struct AdmissionCountingStorage final : TorrentPayloadStorage
{
	size_t opens = 0, removes = 0;
	bool ready = true;
	bool UsesFinalNames () const override { return true; }
	bool ReadyForVerification () override { return ready; }
	uint64_t Open (const std::filesystem::path &, uint64_t, bool, std::string &) override
	{
		++opens;
		return 0;
	}
	bool Read (uint64_t, uint64_t, std::span<uint8_t>, std::string &) override { return false; }
	bool Write (uint64_t, uint64_t, std::span<const uint8_t>, std::string &) override { return false; }
	bool Close (uint64_t, std::string &) override { return true; }
	bool Remove (const std::filesystem::path &, uint64_t, std::string &) override
	{
		++removes;
		return false;
	}
};

struct VerifyingDocumentStorage final : TorrentPayloadStorage
{
	std::unordered_map<std::string, std::vector<uint8_t>> files;
	std::unordered_map<uint64_t, std::string> handles;
	uint64_t next = 1;
	bool UsesFinalNames () const override { return true; }
	uint64_t Open (const std::filesystem::path & relative, uint64_t length, bool create, std::string & error) override
	{
		if (create)
		{
			error = "unexpected create";
			return 0;
		}
		const auto name = relative.generic_string ();
		const auto found = files.find (name);
		if (found == files.end () || found->second.size () != length) return 0;
		const auto id = next++;
		handles.emplace (id, name);
		return id;
	}
	bool Read (uint64_t handle, uint64_t offset, std::span<uint8_t> bytes, std::string &) override
	{
		const auto found = handles.find (handle);
		if (found == handles.end ()) return false;
		const auto & data = files.at (found->second);
		if (offset > data.size () || bytes.size () > data.size () - offset) return false;
		std::copy_n (data.data () + offset, bytes.size (), bytes.data ());
		return true;
	}
	bool Write (uint64_t, uint64_t, std::span<const uint8_t>, std::string &) override { return false; }
	bool Close (uint64_t handle, std::string &) override { return handles.erase (handle) == 1; }
};

struct ProbePayloadStorage final : TorrentPayloadStorage
{
	std::unordered_set<std::string> present;
	size_t opens = 0, closes = 0, removes = 0;
	bool UsesFinalNames () const override { return true; }
	uint64_t Open (const std::filesystem::path & relative, uint64_t, bool create, std::string & error) override
	{
		++opens;
		if (create)
		{
			error = "unexpected create";
			return 0;
		}
		return present.contains (relative.generic_string ()) ? 1 : 0;
	}
	bool Read (uint64_t, uint64_t, std::span<uint8_t>, std::string &) override { return false; }
	bool Write (uint64_t, uint64_t, std::span<const uint8_t>, std::string &) override { return false; }
	bool Close (uint64_t handle, std::string &) override
	{
		if (!handle) return false;
		++closes;
		return true;
	}
	bool Remove (const std::filesystem::path &, uint64_t, std::string & error) override
	{
		++removes;
		error = "unsupported";
		return false;
	}
};

struct InitTempDir
{
	std::filesystem::path path;
	InitTempDir ()
	{
		auto base = std::filesystem::temp_directory_path ();
		static std::atomic<unsigned> sequence { 0 };
		for (unsigned attempt = 0; attempt < 10000; ++attempt)
		{
			auto candidate = base
				/ ("openi2pd-torrent-init-" + std::to_string (sequence.fetch_add (1, std::memory_order_relaxed)));
			std::error_code ec;
			if (std::filesystem::create_directory (candidate, ec))
			{
				path = std::move (candidate);
				return;
			}
		}
		assert (false);
	}
	~InitTempDir ()
	{
		if (path.empty ()) return;
		std::error_code ec;
		std::filesystem::remove_all (path, ec);
	}
};

struct TorrentAdmissionTestAccess
{
	using TokenPoint = DHTTokenStore::AdmissionCheckpoint;
	using HashPoint = PrivateInfoHashSet::AdmissionCheckpoint;
	using RegistryPoint = TorrentsTunnel::RegistryCheckpoint;
	inline static unsigned callsBeforeFailure = 0;
	inline static unsigned target = 0, observed = 0;
	static void Fail ()
	{
		++observed;
		throw std::bad_alloc ();
	}
	static void TokenFault (TokenPoint point)
	{
		if (static_cast<unsigned> (point) == target) Fail ();
	}
	static void HashFault (HashPoint point)
	{
		if (static_cast<unsigned> (point) == target) Fail ();
	}

	static void RegistryFault (RegistryPoint point)
	{
		if (static_cast<unsigned> (point) == target && callsBeforeFailure-- == 0) Fail ();
	}
	template <typename Action>
	static void FailRegistry (TorrentsTunnel & tunnel, RegistryPoint point, unsigned after, Action action)
	{
		target = static_cast<unsigned> (point);
		observed = 0;
		callsBeforeFailure = after;
		tunnel.m_RegistryCheckpointForTesting = &RegistryFault;
		try
		{
			action ();
			assert (false);
		}
		catch (const std::bad_alloc &)
		{
			assert (observed == 1);
		}
		tunnel.m_RegistryCheckpointForTesting = nullptr;
	}
	static std::vector<size_t> References (const TorrentsTunnel & tunnel)
	{
		std::vector<size_t> result;
		for (const auto & slot : tunnel.m_TrackerSlots) result.push_back (slot.references);
		return result;
	}

	inline static size_t datagramHookTracker = 0;
	inline static uint64_t datagramHookConnection = 0;
	inline static const Torrent * datagramHookTorrent = nullptr;
	inline static uint16_t datagramHookFromPort = 0;
	inline static TrackerAnnounceEvent datagramHookEvent = eTrackerAnnounceEventNone;
	inline static std::vector<TrackerAnnounceEvent> datagramHookEvents;
	inline static unsigned datagramHookCalls = 0;
	static void DatagramAnnounceHook (
		size_t trackerID, uint64_t connectionID, const Torrent * torrent, uint16_t fromPort, TrackerAnnounceEvent event)
	{
		datagramHookTracker = trackerID;
		datagramHookConnection = connectionID;
		datagramHookTorrent = torrent;
		datagramHookFromPort = fromPort;
		datagramHookEvent = event;
		datagramHookEvents.push_back (event);
		++datagramHookCalls;
	}

	inline static std::vector<std::vector<uint8_t>> datagramSendPayloads;
	inline static std::vector<uint32_t> datagramSendTransactions;
	inline static std::vector<bool> datagramSendConnect;
	inline static std::vector<uint16_t> datagramSendFromPorts;
	inline static std::vector<uint16_t> datagramSendToPorts;
	inline static bool datagramSendSucceeds = true;
	static bool DatagramSendHook (size_t, bool connect, uint32_t transactionID, const uint8_t * payload, size_t len,
		uint16_t fromPort, uint16_t toPort)
	{
		datagramSendPayloads.emplace_back (payload, payload + len);
		datagramSendTransactions.push_back (transactionID);
		datagramSendConnect.push_back (connect);
		datagramSendFromPorts.push_back (fromPort);
		datagramSendToPorts.push_back (toPort);
		return datagramSendSucceeds;
	}
	static void ResetDatagramSend ()
	{
		datagramSendPayloads.clear ();
		datagramSendTransactions.clear ();
		datagramSendConnect.clear ();
		datagramSendFromPorts.clear ();
		datagramSendToPorts.clear ();
		datagramSendSucceeds = true;
	}

	static void DatagramTrackerFlow ()
	{
		TorrentsTunnel tunnel ("udp-flow", nullptr, "/unused-authority", "", false);
		auto torrent = Torrent::CreateV1 ("udp", { { "", 5 } }, MIN_PIECE_LENGTH, { Hash (1) });
		assert (torrent && torrent->HasPeerID ());
		torrent->SetAnnounce ("udp://shared.i2p/announce");
		torrent->SetStopped (false);
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents.emplace (hash, torrent);
		tunnel.RegisterTorrentTrackers (*torrent, true);
		const size_t slot = 0;
		assert (tunnel.IsTorrentTracker (slot, *torrent));
		auto & tracker = tunnel.m_Trackers[slot];
		std::get<2> (tracker) = 0;
		std::get<3> (tracker) = 0;
		std::get<4> (tracker) = 0;

		// One connect transaction preserves the pending announce event;
		// a second request waits rather than opening a parallel connect.
		assert (tunnel.AdmitDatagramRequest (100, slot, 6000, torrent, true, eTrackerAnnounceEventStarted));
		assert (tunnel.m_DatagramTrackerTransactions.at (100).event == eTrackerAnnounceEventStarted);
		assert (tunnel.RequestTracker (slot, torrent, eTrackerAnnounceEventStarted));
		assert (tunnel.m_DatagramTrackerTransactions.at (100).pending.empty ());
		assert (tunnel.RequestTracker (slot, torrent, eTrackerAnnounceEventNone));
		assert (tunnel.m_DatagramTrackerTransactions.at (100).pending.size () == 1);
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		tunnel.m_DatagramAnnounceForTesting = &DatagramAnnounceHook;
		datagramHookCalls = 0;
		datagramHookEvents.clear ();
		uint8_t connect[14] { };
		htobe32buf (connect, 100);
		htobe64buf (connect + 4, 0x1122334455667788ULL);
		htobe16buf (connect + 12, 5); // shorter than the 60 s default
		const auto beforeConnect = i2p::util::GetMonotonicMilliseconds ();
		tunnel.HandleConnectResponse (connect, sizeof (connect), 6969, 6000);
		const auto afterConnect = i2p::util::GetMonotonicMilliseconds ();
		assert (datagramHookCalls == 2 && datagramHookTracker == slot && datagramHookConnection == 0x1122334455667788ULL
			&& datagramHookTorrent == torrent.get () && datagramHookFromPort == 6000
			&& datagramHookEvent == eTrackerAnnounceEventNone);
		assert (datagramHookEvents.size () == 2 && datagramHookEvents[0] == eTrackerAnnounceEventStarted
			&& datagramHookEvents[1] == eTrackerAnnounceEventNone);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0x1122334455667788ULL && std::get<4> (tracker) == 6000);
		assert (std::get<3> (tracker) >= beforeConnect + 5000 && std::get<3> (tracker) <= afterConnect + 5000);
		const auto scheduled = torrent->GetNextTrackerRequestTime (slot);
		assert (scheduled >= beforeConnect + DATAGRAM_TRACKER_TRANSACTION_TIMEOUT
			&& scheduled <= afterConnect + DATAGRAM_TRACKER_TRANSACTION_TIMEOUT);

		// Stop/private authorization is checked again before a late
		// connect response can publish a connection or announce.
		std::get<2> (tracker) = 0;
		std::get<3> (tracker) = 0;
		std::get<4> (tracker) = 0;
		assert (tunnel.AdmitDatagramRequest (101, slot, 6001, torrent, true, eTrackerAnnounceEventNone));
		torrent->SetStopped (true);
		datagramHookCalls = 0;
		uint8_t stoppedReply[12] { };
		htobe32buf (stoppedReply, 101);
		htobe64buf (stoppedReply + 4, 0x99ULL);
		tunnel.HandleConnectResponse (stoppedReply, sizeof (stoppedReply), 6969, 6001);
		assert (datagramHookCalls == 0 && tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);
		torrent->SetStopped (false);

		// A connect error invalidates the connection and uses the short
		// failure ladder instead of waiting for the 15-minute interval.
		assert (tunnel.AdmitDatagramRequest (102, slot, 6002, torrent, true, eTrackerAnnounceEventNone));
		uint8_t errorReply[5] { 0, 0, 0, 102, 'x' };
		tunnel.HandleErrorResponse (errorReply, sizeof (errorReply), 6969, 6002);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);
		assert (torrent->GetTrackerError (slot) == "datagram tracker error");
		auto now = i2p::util::GetMonotonicMilliseconds ();
		auto retry = torrent->GetNextTrackerRequestTime (slot);
		assert (retry > now && retry - now <= 60 * 1000);

		// Connect timeout also rearms the bounded ladder and clears any
		// pending connection deadline.
		assert (tunnel.AdmitDatagramRequest (103, slot, 6003, torrent, true, eTrackerAnnounceEventNone));
		const auto started = tunnel.m_DatagramTrackerTransactions.at (103).started;
		const auto connectDeadline = tunnel.m_DatagramTrackerTransactions.at (103).deadline;
		assert (connectDeadline == started + static_cast<uint64_t> (DatagramTrackerConnectWait (false)));
		tunnel.ExpireDatagramRequests (connectDeadline);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);
		assert (torrent->GetTrackerError (slot) == "No response");
		now = i2p::util::GetMonotonicMilliseconds ();
		retry = torrent->GetNextTrackerRequestTime (slot);
		assert (retry > now && retry - now <= 120 * 1000);

		// Stop/removal cancellation retires a pending connect and its
		// connect deadline for that torrent.
		std::get<2> (tracker) = 0x1234ULL;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 5000;
		std::get<4> (tracker) = 6004;
		assert (tunnel.AdmitDatagramRequest (104, slot, 6004, torrent, true, eTrackerAnnounceEventStarted));
		tunnel.CancelTrackerRequests (hash);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);

		// A stopped event is still preserved across the connect handshake.
		auto stoppedTorrent = std::make_shared<Torrent> (Hash (9));
		assert (stoppedTorrent->HasPeerID ());
		stoppedTorrent->SetStopped (true);
		assert (tunnel.AdmitDatagramRequest (105, slot, 6005, stoppedTorrent, true, eTrackerAnnounceEventStopped));
		datagramHookCalls = 0;
		uint8_t stoppedEventReply[12] { };
		htobe32buf (stoppedEventReply, 105);
		htobe64buf (stoppedEventReply + 4, 0x55ULL);
		tunnel.HandleConnectResponse (stoppedEventReply, sizeof (stoppedEventReply), 6969, 6005);
		assert (datagramHookCalls == 1 && datagramHookTorrent == stoppedTorrent.get ()
			&& datagramHookEvent == eTrackerAnnounceEventStopped);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());

		// Direct announce over a valid connection reports an immediate send
		// failure instead of claiming a successful dispatch.
		std::get<2> (tracker) = 0x2222ULL;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 60000;
		std::get<4> (tracker) = 6006;
		torrent->ParseTrackerResponse (slot, "de");
		assert (torrent->GetTrackerError (slot).empty ());
		datagramHookCalls = 0;
		assert (tunnel.RequestTracker (slot, torrent, eTrackerAnnounceEventNone));
		assert (datagramHookCalls == 1);
		tunnel.CancelAllTrackerRequests ();
		// Without the send hook the unresolved fixture host makes
		// SendAnnounceToDatagramTracker return false synchronously.
		tunnel.m_DatagramAnnounceForTesting = nullptr;
		std::get<2> (tracker) = 0x2222ULL;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 60000;
		std::get<4> (tracker) = 6006;
		torrent->ParseTrackerResponse (slot, "de");
		assert (torrent->GetTrackerError (slot).empty ());
		assert (!tunnel.RequestTracker (slot, torrent, eTrackerAnnounceEventNone));
		assert (torrent->GetTrackerError (slot) == "request failed");
		const auto failedAt = i2p::util::GetMonotonicMilliseconds ();
		const auto failedNext = torrent->GetNextTrackerRequestTime (slot);
		assert (failedNext > failedAt && failedNext - failedAt <= 60 * 1000);

		tunnel.m_DatagramAnnounceForTesting = nullptr;
		tunnel.ReleaseTorrentTrackers (hash);
		tunnel.m_Torrents.clear ();
	}

	static void TrackerDeadlineHelpers ()
	{
		assert (TRACKER_HTTP_CONNECT_TIMEOUT == 45);
		assert (TRACKER_HTTP_INACTIVITY_TIMEOUT == 60);
		assert (TRACKER_HTTP_FAST_STOPPED_TIMEOUT == 5);
		assert (TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase::Connect, false) == 45);
		assert (TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase::Body, false) == 60);
		assert (TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase::Connect, true) == 5);
		assert (TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase::Body, true) == 60);
		assert (!IsFastTrackerAnnounce (eTrackerAnnounceEventStarted));
		assert (IsFastTrackerAnnounce (eTrackerAnnounceEventStopped));

		const uint64_t now = 1'000'000;
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Connect, false, now, now, now) == 45000);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Connect, false, now, now, now + 10000) == 35000);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Connect, false, now, now, now + 45000) == 0);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Connect, false, now, now, now - 1) == 45000);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Body, false, now, now, now) == 60000);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Body, false, now, now, now + 59999) == 1);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Body, false, now, now, now + 60000) == 0);
		assert (TrackerHttpRemainingWaitMs (TrackerHttpPhase::Connect, true, now, now, now) == 5000);

		assert (DATAGRAM_TRACKER_TRANSACTION_TIMEOUT == 15000);
		assert (DATAGRAM_TRACKER_MAX_WAIT == 60000);
		assert (DATAGRAM_TRACKER_FAST_MAX_WAIT == 5000);
		assert (DATAGRAM_TRACKER_CONNECTION_EXPIRATION == 60000);
		assert (DATAGRAM_TRACKER_MAX_RESENDS == 3u);
		assert (DatagramTrackerResendTimeout (0) == 15000);
		assert (DatagramTrackerResendTimeout (1) == 30000);
		assert (DatagramTrackerResendTimeout (2) == 60000);
		assert (DatagramTrackerResendTimeout (3) == 120000);
		assert (DatagramTrackerResendTimeout (99) == 120000);
		assert (DatagramTrackerConnectWait (false) == 45000);
		assert (DatagramTrackerConnectWait (true) == 5000);
		assert (DatagramTrackerAnnounceWait (false) == 60000);
		assert (DatagramTrackerAnnounceWait (true) == 5000);
		assert (DatagramTrackerRemainingWait (now + 100, now) == 100);
		assert (DatagramTrackerRemainingWait (now, now) == 0);
		assert (DatagramTrackerRemainingWait (now - 1, now) == 0);
	}

	static void HttpTrackerDeadlineFlow ()
	{
		TorrentsTunnel tunnel ("http-deadlines", nullptr, "/unused-authority", "", false);
		assert (tunnel.AddTracker ("http://deadline.i2p/announce", false) == 0);
		auto torrent = Torrent::CreateV1 ("http-deadline", { { "", 5 } }, MIN_PIECE_LENGTH, { Hash (3) });
		assert (torrent && torrent->HasPeerID ());
		torrent->SetAnnounce ("http://deadline.i2p/announce");
		torrent->SetStopped (false);
		const TrackerRequestKey key { torrent->GetInfoHash (), 0 };

		assert (tunnel.AcquireTrackerRequest (key, torrent));
		const auto authority = tunnel.m_TrackerRequests.Authority (key);
		auto * state = tunnel.m_TrackerRequests.Find (key, authority);
		assert (state && state->phase == TrackerHttpPhase::Connect && !state->fastStopped && state->deadline
			&& state->lastActivity == state->started);
		state->started = i2p::util::GetMonotonicMilliseconds ()
			- (static_cast<uint64_t> (TRACKER_HTTP_CONNECT_TIMEOUT) * 1000 + 1);
		tunnel.HandleTrackerRequestTimeout (key, authority);
		assert (!tunnel.m_TrackerRequests.Find (key, authority));
		assert (torrent->GetTrackerError (0) == "No response");
		torrent->ParseTrackerResponse (0, "de");
		assert (torrent->GetTrackerError (0).empty ());

		// Fast-stopped connect/header timeout shortens the active connect
		// phase without turning body inactivity into a fixed deadline.
		assert (tunnel.AcquireTrackerRequest (key, torrent));
		const auto fastAuthority = tunnel.m_TrackerRequests.Authority (key);
		tunnel.MarkTrackerRequestFastStopped (key, fastAuthority);
		auto * fastState = tunnel.m_TrackerRequests.Find (key, fastAuthority);
		assert (fastState && fastState->fastStopped && fastState->phase == TrackerHttpPhase::Connect);
		const auto fastRemaining = TrackerHttpRemainingWaitMs (fastState->phase, fastState->fastStopped,
			fastState->started, fastState->lastActivity, i2p::util::GetMonotonicMilliseconds ());
		assert (fastRemaining <= static_cast<uint64_t> (TRACKER_HTTP_FAST_STOPPED_TIMEOUT) * 1000 && fastRemaining > 0);

		fastState->phase = TrackerHttpPhase::Body;
		fastState->lastActivity = i2p::util::GetMonotonicMilliseconds ();
		tunnel.HandleTrackerRequestTimeout (key, fastAuthority);
		assert (tunnel.m_TrackerRequests.Find (key, fastAuthority));
		assert (torrent->GetTrackerError (0).empty ());
		fastState = tunnel.m_TrackerRequests.Find (key, fastAuthority);
		assert (fastState);
		fastState->lastActivity = i2p::util::GetMonotonicMilliseconds ()
			- (static_cast<uint64_t> (TRACKER_HTTP_INACTIVITY_TIMEOUT) * 1000 + 1);
		tunnel.HandleTrackerRequestTimeout (key, fastAuthority);
		assert (!tunnel.m_TrackerRequests.Find (key, fastAuthority));
		assert (torrent->GetTrackerError (0) == "No response");

		// A retired authority is inert after the same key is admitted again.
		assert (tunnel.AcquireTrackerRequest (key, torrent));
		const auto successor = tunnel.m_TrackerRequests.Authority (key);
		assert (successor != fastAuthority);
		tunnel.HandleTrackerRequestTimeout (key, fastAuthority);
		assert (tunnel.m_TrackerRequests.Find (key, successor));
		tunnel.ReleaseTrackerRequest (key, successor);
		assert (!tunnel.m_TrackerRequests.Find (key, successor));
		tunnel.ReleaseTrackerSlot (0);
	}

	static void DatagramTrackerDeadlineFlow ()
	{
		TorrentsTunnel tunnel ("udp-deadlines", nullptr, "/unused-authority", "", false);
		assert (tunnel.AddTracker ("udp://deadline.i2p/announce", false) == 0);
		auto torrent = Torrent::CreateV1 ("udp-deadline", { { "", 5 } }, MIN_PIECE_LENGTH, { Hash (4) });
		assert (torrent && torrent->HasPeerID ());
		torrent->SetAnnounce ("udp://deadline.i2p/announce");
		torrent->SetStopped (false);
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents.emplace (hash, torrent);
		tunnel.RegisterTorrentTrackers (*torrent, true);
		tunnel.m_TrackerReplyPort = 6000;
		tunnel.m_DatagramSendForTesting = &DatagramSendHook;

		auto & tracker = tunnel.m_Trackers[0];
		ResetDatagramSend ();
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventStarted));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		{
			const auto & request = tunnel.m_DatagramTrackerTransactions.begin ()->second;
			assert (request.connect && request.payload.size () == 16);
			assert (request.toPort == DATAGRAM_TRACKER_DEFAULT_PORT);
			assert (request.deadline == request.started + 45000);
			assert (request.requestDeadline == request.started + 60000);
			assert (request.nextResend == request.started + 15000);
			uint8_t protocolID[8] { };
			htobe64buf (protocolID, 0x41727101980ULL);
			assert (std::memcmp (request.payload.data (), protocolID, sizeof (protocolID)) == 0);
			assert (request.payload[8] == 0 && request.payload[9] == 0 && request.payload[10] == 0
				&& request.payload[11] == 0);
			assert (bufbe32toh (request.payload.data () + 12) == request.transactionID);
		}
		assert (datagramSendPayloads.size () == 1);
		assert (datagramSendTransactions.size () == 1
			&& datagramSendTransactions.back () == tunnel.m_DatagramTrackerTransactions.begin ()->first);
		const auto connectTid = tunnel.m_DatagramTrackerTransactions.begin ()->first;
		const auto connectStarted = tunnel.m_DatagramTrackerTransactions.begin ()->second.started;
		const auto connectPayload = tunnel.m_DatagramTrackerTransactions.begin ()->second.payload;
		assert (torrent->GetTrackerError (0).empty ());

		// Intermediate retransmissions repeat the same transaction ID and
		// bytes and never report a failure before the phase deadline.
		tunnel.ExpireDatagramRequests (connectStarted + 14999);
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1 && datagramSendPayloads.size () == 1);
		assert (torrent->GetTrackerError (0).empty ());
		tunnel.ExpireDatagramRequests (connectStarted + 15000);
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1 && datagramSendPayloads.size () == 2);
		assert (datagramSendTransactions.back () == connectTid && datagramSendPayloads.back () == connectPayload);
		assert (tunnel.m_DatagramTrackerTransactions.begin ()->second.resends == 1u);
		assert (torrent->GetTrackerError (0).empty ());
		tunnel.ExpireDatagramRequests (connectStarted + 30000);
		assert (datagramSendPayloads.size () == 3);
		assert (tunnel.m_DatagramTrackerTransactions.begin ()->second.resends == 2u);
		assert (torrent->GetTrackerError (0).empty ());
		tunnel.ExpireDatagramRequests (connectStarted + 45000);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (datagramSendPayloads.size () == 3);
		assert (torrent->GetTrackerError (0) == "No response");
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);
		assert (std::get<5> (tracker) == 1u);

		// A connect timeout increments the failure ladder (30 s resend) and
		// the connect phase reserves three quarters of the overall budget.
		torrent->ParseTrackerResponse (0, "de");
		ResetDatagramSend ();
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventStarted));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		uint32_t secondTid = 0;
		uint16_t secondFromPort = 0;
		uint64_t overallDeadline = 0;
		{
			const auto & request = tunnel.m_DatagramTrackerTransactions.begin ()->second;
			assert (request.connect && request.nextResend == request.started + 30000);
			secondTid = request.transactionID;
			secondFromPort = request.fromPort;
			overallDeadline = request.started + 60000;
			const auto now = i2p::util::GetMonotonicMilliseconds ();
			auto & mutableRequest = tunnel.m_DatagramTrackerTransactions.at (secondTid);
			mutableRequest.started = now - 44000;
			mutableRequest.deadline = now + 1000;
			mutableRequest.requestDeadline = now + 30000;
			overallDeadline = mutableRequest.requestDeadline;
		}
		ResetDatagramSend ();
		uint8_t connectResponse[14] { };
		htobe32buf (connectResponse, secondTid);
		htobe64buf (connectResponse + 4, 0x1122334455667788ULL);
		htobe16buf (connectResponse + 12, 120); // BEP 15 lifetime seconds
		const auto beforeConnect = i2p::util::GetMonotonicMilliseconds ();
		tunnel.HandleConnectResponse (connectResponse, sizeof (connectResponse), 6969, secondFromPort);
		const auto afterConnect = i2p::util::GetMonotonicMilliseconds ();
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		assert (datagramSendPayloads.size () == 1 && datagramSendConnect.back () == false);
		const auto & announce = tunnel.m_DatagramTrackerTransactions.begin ()->second;
		assert (!announce.connect && announce.payload.size () == 98);
		assert (secondFromPort == tunnel.m_TrackerReplyPort && bufbe16toh (announce.payload.data () + 96) == secondFromPort);
		assert (announce.deadline == overallDeadline && announce.requestDeadline == overallDeadline);
		assert (announce.deadline - afterConnect <= 30000 && announce.deadline > afterConnect);
		assert (std::get<2> (tracker) == 0x1122334455667788ULL);
		assert (std::get<3> (tracker) >= beforeConnect + 120000 && std::get<3> (tracker) <= afterConnect + 120000);
		assert (std::get<4> (tracker) == secondFromPort);
		assert (std::get<5> (tracker) == 0u); // connect resets consecutive failures
		const auto announceTid = announce.transactionID;
		const auto announcePayload = announce.payload;
		const auto announceResend = announce.nextResend;
		const auto connectionID = std::get<2> (tracker);
		const auto connectionExpiration = std::get<3> (tracker);
		const auto connectionFromPort = std::get<4> (tracker);

		// Announce retransmission keeps the same bytes/TID, then timeout
		// preserves a still-valid BEP 15 connection ID.
		ResetDatagramSend ();
		tunnel.ExpireDatagramRequests (announceResend);
		assert (datagramSendPayloads.size () == 1 && datagramSendTransactions.back () == announceTid
			&& datagramSendPayloads.back () == announcePayload);
		assert (torrent->GetTrackerError (0).empty ());
		tunnel.ExpireDatagramRequests (overallDeadline);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == connectionID && std::get<3> (tracker) == connectionExpiration
			&& std::get<4> (tracker) == connectionFromPort);
		assert (std::get<5> (tracker) == 1u);
		assert (torrent->GetTrackerError (0) == "No response");

		// An opaque error response clears the connection and increments the
		// consecutive failure count.
		torrent->ParseTrackerResponse (0, "de");
		ResetDatagramSend ();
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventNone));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		const auto errorTid = tunnel.m_DatagramTrackerTransactions.begin ()->first;
		const auto errorFromPort = tunnel.m_DatagramTrackerTransactions.begin ()->second.fromPort;
		assert (!tunnel.m_DatagramTrackerTransactions.begin ()->second.connect);
		uint8_t errorReply[5] { 0, 0, 0, 0, 'x' };
		htobe32buf (errorReply, errorTid);
		tunnel.HandleErrorResponse (errorReply, sizeof (errorReply), 6969, errorFromPort);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<2> (tracker) == 0 && std::get<3> (tracker) == 0 && std::get<4> (tracker) == 0);
		assert (std::get<5> (tracker) == 2u);
		assert (torrent->GetTrackerError (0) == "datagram tracker error");

		// With two prior failures the next connect resends after 60 s;
		// a successful connect and announce interval response reset it.
		torrent->ParseTrackerResponse (0, "de");
		ResetDatagramSend ();
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventNone));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		{
			const auto & reconnect = tunnel.m_DatagramTrackerTransactions.begin ()->second;
			assert (reconnect.connect && reconnect.nextResend == reconnect.started + 60000);
		}
		const auto reconnectTid = tunnel.m_DatagramTrackerTransactions.begin ()->first;
		const auto reconnectFromPort = tunnel.m_DatagramTrackerTransactions.begin ()->second.fromPort;
		const auto beforeDefaultLifetime = i2p::util::GetMonotonicMilliseconds ();
		uint8_t shortConnect[12] { };
		htobe32buf (shortConnect, reconnectTid);
		htobe64buf (shortConnect + 4, 0xABCDEFULL);
		tunnel.HandleConnectResponse (shortConnect, sizeof (shortConnect), 6969, reconnectFromPort);
		const auto afterDefaultLifetime = i2p::util::GetMonotonicMilliseconds ();
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		assert (std::get<2> (tracker) == 0xABCDEFULL);
		assert (std::get<3> (tracker) >= beforeDefaultLifetime + DATAGRAM_TRACKER_CONNECTION_EXPIRATION
			&& std::get<3> (tracker) <= afterDefaultLifetime + DATAGRAM_TRACKER_CONNECTION_EXPIRATION);
		assert (std::get<5> (tracker) == 0u);
		const auto successAnnounceTid = tunnel.m_DatagramTrackerTransactions.begin ()->first;
		const auto successAnnounceFrom = tunnel.m_DatagramTrackerTransactions.begin ()->second.fromPort;
		assert (!tunnel.m_DatagramTrackerTransactions.begin ()->second.connect);
		tunnel.IncrementDatagramTrackerFailure (0);
		assert (std::get<5> (tracker) == 1u);
		uint8_t announceResponse[16] { };
		htobe32buf (announceResponse, successAnnounceTid);
		htobe32buf (announceResponse + 4, 900);
		htobe32buf (announceResponse + 8, 3);
		htobe32buf (announceResponse + 12, 4);
		tunnel.HandleAnnounceResponse (announceResponse, sizeof (announceResponse), 6969, successAnnounceFrom);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (std::get<5> (tracker) == 0u);
		assert (torrent->GetTrackerError (0).empty ());
		assert (torrent->GetInterval (0) == 900 * 1000);

		// Resend admission is bounded even with a long artificial window.
		ResetDatagramSend ();
		assert (tunnel.AdmitDatagramRequest (0x5555, 0, 6100, torrent, false, eTrackerAnnounceEventNone));
		{
			auto & request = tunnel.m_DatagramTrackerTransactions.at (0x5555);
			request.payload = announcePayload;
			request.toPort = DATAGRAM_TRACKER_DEFAULT_PORT;
			request.deadline = request.started + 1'000'000;
			request.nextResend = request.started + 15000;
		}
		for (uint64_t step = 1; step <= 8; ++step)
			tunnel.ExpireDatagramRequests (tunnel.m_DatagramTrackerTransactions.at (0x5555).started + step * 15000);
		assert (datagramSendPayloads.size () == static_cast<size_t> (DATAGRAM_TRACKER_MAX_RESENDS));
		assert (tunnel.m_DatagramTrackerTransactions.contains (0x5555));
		tunnel.CancelAllTrackerRequests ();

		// Refusal by the local queue during a retry must not penalize the tracker.
		ResetDatagramSend ();
		const auto beforeLocalFailure = tunnel.DatagramTrackerFailureCount (0);
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventNone));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		datagramSendSucceeds = false;
		tunnel.ExpireDatagramRequests (tunnel.m_DatagramTrackerTransactions.begin ()->second.nextResend);
		assert (tunnel.m_DatagramTrackerTransactions.empty ());
		assert (tunnel.DatagramTrackerFailureCount (0) == beforeLocalFailure);

		// A fast stopped connect uses the 5 s budget for both its connect
		// phase and its overall request window.
		ResetDatagramSend ();
		assert (tunnel.RequestTracker (0, torrent, eTrackerAnnounceEventStopped));
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		{
			const auto & request = tunnel.m_DatagramTrackerTransactions.begin ()->second;
			assert (request.connect && request.event == eTrackerAnnounceEventStopped);
			assert (request.deadline == request.started + 5000);
			assert (request.requestDeadline == request.started + 5000);
		}
		tunnel.CancelAllTrackerRequests ();

		tunnel.m_DatagramSendForTesting = nullptr;
		tunnel.ReleaseTorrentTrackers (hash);
		tunnel.m_Torrents.clear ();
		tunnel.ReleaseTrackerSlot (0);
	}

	static void CommentDiscoveryFlow ()
	{
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		TorrentsTunnel tunnel ("comment-discovery", owner, "/unused-authority", "", false);
		auto torrent = Torrent::CreateV1 ("seed", { { "", 5 } }, MIN_PIECE_LENGTH, { Hash (2) });
		assert (torrent && torrent->HasPeerID ());
		torrent->SetStopped (false);
		torrent->SetComplete ();
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents.emplace (hash, torrent);
		constexpr uint64_t now = 100000;

		// Disabled comments block discovery even for a complete public seed.
		assert (!torrent->GetCommentStore ().IsEnabled ());
		assert (!tunnel.NeedsCommentDiscovery (torrent, now));
		torrent->SetCommentsEnabled (true);
		assert (torrent->GetCommentStore ().IsEnabled ());
		assert (tunnel.NeedsCommentDiscovery (torrent, now));

		// Private swarms stay blocked.
		auto privateTorrent = Torrent::CreateV1 (
			"private", { { "", 5 } }, MIN_PIECE_LENGTH, { Hash (3) }, { { "http://tracker.i2p/a" } }, true);
		assert (privateTorrent);
		privateTorrent->SetComplete ();
		privateTorrent->SetCommentsEnabled (true);
		assert (privateTorrent->IsPrivate () && !privateTorrent->GetCommentStore ().IsEnabled ());
		tunnel.m_Torrents.emplace (privateTorrent->GetInfoHash (), privateTorrent);
		assert (!tunnel.NeedsCommentDiscovery (privateTorrent, now));
		tunnel.m_Torrents.erase (privateTorrent->GetInfoHash ());

		// The request interval and peer headroom gate the next attempt.
		tunnel.MarkCommentDiscoveryRequested (torrent, now);
		assert (!tunnel.NeedsCommentDiscovery (torrent, now + COMMENT_DISCOVERY_INTERVAL - 1));
		assert (tunnel.NeedsCommentDiscovery (torrent, now + COMMENT_DISCOVERY_INTERVAL));
		tunnel.ClearCommentDiscovery (hash);
		tunnel.m_PendingDials.emplace (1, TorrentsTunnel::PendingDial { torrent, now });
		tunnel.m_PendingDials.emplace (2, TorrentsTunnel::PendingDial { torrent, now });
		assert (!tunnel.NeedsCommentDiscovery (torrent, now));
		tunnel.m_PendingDials.clear ();
		assert (tunnel.NeedsCommentDiscovery (torrent, now));

		// Unsupported comment peers reach the bounded failsafe.
		for (uint32_t i = 0; i + 1 < MAX_COMMENT_UNSUPPORTED_PROBES; ++i)
			tunnel.NoteCommentDiscoveryUnsupported (torrent, now);
		assert (tunnel.NeedsCommentDiscovery (torrent, now));
		tunnel.NoteCommentDiscoveryUnsupported (torrent, now);
		assert (!tunnel.NeedsCommentDiscovery (torrent, now));
		tunnel.ClearCommentDiscovery (hash);

		// Tracker/PEX/DHT candidates are admitted for a complete public seed
		// only while comment discovery is permitted.
		i2p::data::IdentHash peer { };
		std::memset (peer (), 0x77, peer.len);
		std::unordered_set<i2p::data::IdentHash> peers { peer };
		torrent->SetCommentsEnabled (false);
		tunnel.ConnectToNewPeers (torrent, peers, ePeerConnectionOriginPEX);
		assert (torrent->GetNumPeerCandidates () == 0);
		torrent->SetCommentsEnabled (true);
		tunnel.ConnectToNewPeers (torrent, peers, ePeerConnectionOriginPEX);
		assert (torrent->GetNumPeerCandidates () == 1);

		// Stop clears the discovery state.
		tunnel.MarkCommentDiscoveryRequested (torrent, now);
		assert (tunnel.m_CommentDiscovery.contains (hash));
		tunnel.StopTorrent (torrent);
		assert (!tunnel.m_CommentDiscovery.contains (hash));
		assert (torrent->GetNumPeerCandidates () == 0);
		tunnel.m_CommentDiscovery.clear ();
		tunnel.m_Torrents.clear ();
	}

	static void WebFailover ()
	{
		const auto make = [] (std::initializer_list<std::string_view> urls)
		{
			auto created = Torrent::CreateV1 (
				"web-failover", { { "a", 5 } }, MIN_PIECE_LENGTH, { Hash (4) }, { { "http://tracker.i2p/a" } });
			assert (created);
			auto bytes = created->CreateTorrentFileContent ();
			assert (!bytes.empty () && bytes.back () == 'e');
			bytes.pop_back ();
			std::vector<std::string> entries;
			for (const auto url : urls) entries.push_back (CreateByteString (url));
			bytes += "8:url-list" + CreateList (entries) + "e";
			return std::make_shared<Torrent> (std::string_view (bytes));
		};
		TorrentsTunnel tunnel ("web-failover", nullptr, "/unused-authority", "", false);
		auto torrent = make ({ "http://test.i2p/files", "http://next.i2p:81/private" });
		assert (torrent->IsValid () && torrent->GetWebSeed () == "http://test.i2p/files");
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents.emplace (hash, torrent);
		tunnel.m_TorrentsByID.emplace (1, torrent);
		tunnel.m_AdminState[hash].loaded = true;
		torrent->SetStopped (false);
		TorrentCommand toggle { TorrentCommandKind::SetPolicy, 1, false, "web-on" };
		auto snapshot = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (snapshot);
		toggle.policyRevision = snapshot->torrents.front ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (toggle).success);
		assert (tunnel.NextWebTorrent () == torrent);

		// A permanent source failure marks it unusable and rotates to the
		// next eligible I2P url-list entry.
		tunnel.MarkWebSourceUnusable (torrent, 0);
		assert (torrent->GetWebSeed () == "http://next.i2p:81/private");
		tunnel.MarkWebSourceUnusable (torrent, 1);
		assert (torrent->GetWebSeed () == "http://next.i2p:81/private");
		assert (!tunnel.NextWebTorrent ());

		// A single-source torrent has no failover target.
		auto single = make ({ "http://only.i2p/files" });
		assert (single && single->GetWebSeed () == "http://only.i2p/files");
		tunnel.m_Torrents.emplace (single->GetInfoHash (), single);
		tunnel.m_TorrentsByID.emplace (2, single);
		tunnel.m_AdminState[single->GetInfoHash ()].loaded = true;
		single->SetStopped (false);
		TorrentCommand enable { TorrentCommandKind::SetPolicy, 2, false, "web-on" };
		auto detail = tunnel.BuildControlSnapshot ({ PageSection::Detail, 2 });
		assert (detail);
		enable.policyRevision = detail->torrents.front ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (enable).success);
		tunnel.MarkWebSourceUnusable (single, 0);
		assert (single->GetWebSeed () == "http://only.i2p/files");
		assert (!tunnel.NextWebTorrent ());

		// Private torrents never gain url-list sources or failover.
		TorrentCommand disable { TorrentCommandKind::SetPolicy, 1, false, "web-off" };
		detail = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (detail && detail->torrents.size () == 1);
		disable.policyRevision = detail->torrents.front ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (disable).success);
		auto privateTorrent = Torrent::CreateV1 (
			"private-web", { { "a", 5 } }, MIN_PIECE_LENGTH, { Hash (5) }, { { "http://tracker.i2p/a" } }, true);
		assert (privateTorrent && privateTorrent->IsPrivate () && privateTorrent->GetWebSeed ().empty ());
		tunnel.MarkWebSourceUnusable (privateTorrent, 0);
		assert (privateTorrent->GetWebSeed ().empty ());
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
		tunnel.m_AdminState.clear ();
	}

	static void CheckReferences (const TorrentsTunnel & tunnel, const std::vector<size_t> & before)
	{
		for (size_t i = 0; i < tunnel.m_TrackerSlots.size (); ++i)
			assert (tunnel.m_TrackerSlots[i].references == (i < before.size () ? before[i] : 0));
	}
	static void Memberships (TorrentsTunnel & tunnel)
	{
		Torrent torrent (Hash (42));
		torrent.SetAnnounce ("http://first.i2p/announce");
		tunnel.RegisterTorrentTrackers (torrent);
		const auto incumbent = tunnel.m_TrackerMemberships.at (torrent.GetInfoHash ());
		const auto before = References (tunnel);
		assert (torrent.SetTrackerTiers ({ { "http://second.i2p/announce", "http://third.i2p/announce" } }));
		for (auto point : { RegistryPoint::WantedNode, RegistryPoint::MembershipVector })
		{
			FailRegistry (tunnel, point, 0, [&] { tunnel.RegisterTorrentTrackers (torrent); });
			assert (tunnel.m_TrackerMemberships.at (torrent.GetInfoHash ()) == incumbent);
			CheckReferences (tunnel, before);
		}
		FailRegistry (tunnel, RegistryPoint::WantedNode, 1, [&] { tunnel.RegisterTorrentTrackers (torrent); });
		assert (tunnel.m_TrackerMemberships.at (torrent.GetInfoHash ()) == incumbent);
		CheckReferences (tunnel, before);
		tunnel.RegisterTorrentTrackers (torrent);
		assert (tunnel.m_TrackerMemberships.at (torrent.GetInfoHash ()).size () == 3);
		tunnel.ReleaseTorrentTrackers (torrent.GetInfoHash ());
		assert (!tunnel.m_TrackerMemberships.contains (torrent.GetInfoHash ()));
		assert (tunnel.m_TrackerSlots[0].references == 1 && tunnel.m_TrackerSlots[1].references == 1);

		Torrent fresh (Hash (43));
		fresh.SetAnnounce ("http://third.i2p/announce");
		const auto freshBefore = References (tunnel);
		FailRegistry (tunnel, RegistryPoint::MembershipNode, 0, [&] { tunnel.RegisterTorrentTrackers (fresh); });
		assert (!tunnel.m_TrackerMemberships.contains (fresh.GetInfoHash ()));
		CheckReferences (tunnel, freshBefore);
		tunnel.RegisterTorrentTrackers (fresh);
		tunnel.ReleaseTorrentTrackers (fresh.GetInfoHash ());
		CheckReferences (tunnel, freshBefore);
	}
	static void TorrentIndexes (TorrentsTunnel & tunnel)
	{
		auto incumbent = std::make_shared<Torrent> (Hash (44));
		incumbent->SetAnnounce ("http://first.i2p/announce");
		assert (!incumbent->IsValid ()); // Avoid metadata/persistence startup.
		const auto original = tunnel.InsertTorrent (incumbent);
		assert (original.first == 1 && original.second);
		const auto before = References (tunnel);
		for (auto point : { RegistryPoint::TorrentID, RegistryPoint::TrackersReady })
		{
			auto candidate = std::make_shared<Torrent> (Hash (45));
			candidate->SetAnnounce ("http://second.i2p/announce");
			assert (!candidate->IsValid ());
			FailRegistry (tunnel, point, 0, [&] { tunnel.InsertTorrent (candidate); });
			assert (tunnel.m_Torrents.size () == 1 && tunnel.m_TorrentsByID.size () == 1);
			assert (tunnel.m_Torrents.at (incumbent->GetInfoHash ()) == incumbent);
			assert (tunnel.m_TorrentsByID.at (1).lock () == incumbent);
			assert (!tunnel.m_TrackerMemberships.contains (candidate->GetInfoHash ()));
			assert (!tunnel.m_PathLeases.contains (candidate->GetInfoHash ()));
			CheckReferences (tunnel, before);
			const auto retry = tunnel.InsertTorrent (candidate);
			assert (retry.first == 2 && retry.second);
			tunnel.ReleaseTorrentTrackers (candidate->GetInfoHash ());
			tunnel.m_TorrentsByID.erase (2);
			tunnel.m_Torrents.erase (candidate->GetInfoHash ());
			tunnel.m_PathLeases.erase (candidate->GetInfoHash ());
			CheckReferences (tunnel, before);
		}
		tunnel.ReleaseTorrentTrackers (incumbent->GetInfoHash ());
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
		tunnel.m_PathLeases.clear ();
	}

	static void Fetch (TorrentsTunnel & tunnel)
	{
		auto site = TorrentHttpResource::Parse ("http://test.i2p:8080/a%20file");
		assert (site && site->host == "test.i2p" && site->port == 8080 && site->path == "/a%20file");
		for (auto bad : { "http://a.i2p.evil/x", "http://127.0.0.1/x", "http://a.i2p:0/x", "http://a.i2p:65536/x",
				 "http://user@a.i2p/x", "http://a.i2p//b", "http://a.i2p/a\r\nX", "http://a.i2p/x?query",
				 "http://a.i2p/x#fragment", "http://a.i2p/x%zz" })
			assert (!TorrentHttpResource::Parse (bad));
		const auto valid = [] (const std::string & response)
		{
			TorrentHttpReader::Parser parser;
			parser.eager (true);
			parser.body_limit (MAX_TORRENT_METADATA_SIZE);
			boost::system::error_code ec;
			const auto used = parser.put (boost::asio::buffer (response), ec);
			return !ec && used == response.size () && TorrentHttpReader::Valid (parser);
		};
		assert (valid ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nxy"));
		assert (!valid ("HTTP/1.1 302 Found\r\nContent-Length: 2\r\n\r\nxy"));
		assert (!valid ("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nxy"));
		assert (!valid ("HTTP/1.1 200 OK\r\nContent-Length: 8388609\r\n\r\nxy"));
		assert (!valid ("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nxy"));
		assert (!valid ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Encoding: gzip\r\n\r\nxy"));

		const auto torrent = Torrent::CreateV1 ("preview", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (5) });
		assert (torrent);
		const auto bytes = torrent->CreateTorrentFileContent ();
		tunnel.m_Fetch.phase = "reading";
		const auto job = tunnel.m_Fetch.job;
		tunnel.PreviewMetadata (job, bytes);
		assert (tunnel.m_Fetch.phase == "ready" && tunnel.m_Fetch.hash == ToHexString (torrent->GetInfoHash ()));
		assert (tunnel.m_Fetch.bytes == bytes.size () && !tunnel.FindTorrent (torrent->GetInfoHash ()));
		TorrentCommand cancel { TorrentCommandKind::FetchCancel };
		cancel.policyRevision = job;
		assert (tunnel.FetchMetadata (cancel).success && tunnel.m_FetchBytes.empty ());
		assert (!tunnel.FetchMetadata (cancel).success);
		tunnel.m_Fetch.phase = "reading";
		tunnel.PreviewMetadata (job, bytes);
		assert (tunnel.m_Fetch.phase == "reading" && tunnel.m_FetchBytes.empty ());
		tunnel.PreviewMetadata (tunnel.m_Fetch.job, "invalid");
		assert (tunnel.m_Fetch.phase == "failed" && tunnel.m_FetchBytes.empty ());
		tunnel.ClearFetch ();
	}

	static void WebSeeds (TorrentsTunnel & tunnel)
	{
		auto source = TorrentHttpResource::Parse ("http://test.i2p/files");
		assert (source);
		const auto seed = [] (bool privateTorrent, bool malformed = false)
		{
			Torrent::InfoHash digest { };
			assert (SHA1 (reinterpret_cast<const unsigned char *> ("xyabc"), 5, digest.data ()));
			const auto created = Torrent::CreateV1 ("root", { { "a b", 2 }, { "sub/c", 3 } }, MIN_PIECE_LENGTH,
				{ digest }, { { "http://tracker.i2p/a" } }, privateTorrent);
			assert (created);
			auto bytes = created->CreateTorrentFileContent ();
			assert (!bytes.empty () && bytes.back () == 'e');
			bytes.pop_back ();
			std::vector<std::string> urls { CreateByteString ("http://example.org/a"),
				CreateByteString ("http://test.i2p/files"), CreateByteString ("http://test.i2p/files"),
				CreateByteString ("http://test.i2p/files?token=x"), CreateByteString ("http://next.i2p:81/private") };
			for (int n = 0; n < 34; ++n)
				urls.push_back (CreateByteString ("http://backup" + std::to_string (n) + ".i2p/x"));
			if (malformed) urls.push_back ("i1e");
			bytes += "8:url-list" + CreateList (urls) + "e";
			return std::make_shared<Torrent> (std::string_view (bytes));
		};
		const auto privateTorrent = seed (true);
		assert (privateTorrent->IsPrivate () && privateTorrent->GetWebSeed ().empty ());
		const auto malformedSeed = seed (false, true);
		assert (malformedSeed->IsValid () && malformedSeed->GetWebSeed ().empty ());
		const auto torrent = seed (false);
		assert (torrent->GetWebSeed () == "http://test.i2p/files");
		const RequestedBlockLease lease { 0, 0, 5, 0 };
		assert (PlanTorrentWebBlock (*privateTorrent, *source, lease).empty ());
		auto parts = PlanTorrentWebBlock (*torrent, *source, lease);
		assert (parts.size () == 2 && parts[0].range.Interval () == "0-1" && parts[1].range.Interval () == "0-2");
		assert (parts[0].source.path == "/files/root/a%20b" && parts[1].source.path == "/files/root/sub/c");
		assert (!parts[0].padding && !parts[1].padding);
		auto metadata = torrent->CreateTorrentFileContent ();
		auto second = metadata.find ("d6:lengthi3e");
		assert (second != std::string::npos);
		metadata.insert (second + 1, "4:attr1:p");
		Torrent padded { std::string_view (metadata) };
		auto mixed = PlanTorrentWebBlock (padded, *source, lease);
		assert (mixed.size () == 2 && !mixed.front ().padding && mixed.back ().padding);
		assert (mixed.back ().source.path.empty () && mixed.back ().range.length == 3);
		const auto valid = [] (const std::string & range)
		{
			TorrentHttpReader::Parser parser;
			parser.eager (true);
			boost::system::error_code ec;
			auto reply = "HTTP/1.1 206 Partial Content\r\nContent-Length: 2\r\nContent-Range: " + range + "\r\n\r\nxy";
			const auto consumed = parser.put (boost::asio::buffer (reply), ec);
			return !ec && consumed == reply.size () && TorrentHttpReader::Valid (parser, TorrentHttpRange { 1, 2, 4 });
		};
		assert (valid ("bytes 1-2/4") && !valid ("bytes 0-1/4") && !valid ("bytes 1-2/5"));
		assert (!valid ("bytes 1-2/*") && !valid ("bytes 1-3/4"));
		const auto validRange = [] (const std::string & response)
		{
			TorrentHttpReader::Parser parser;
			parser.eager (true);
			boost::system::error_code ec;
			const auto consumed = parser.put (boost::asio::buffer (response), ec);
			return !ec && consumed == response.size ()
				&& TorrentHttpReader::Valid (parser, TorrentHttpRange { 1, 2, 4 });
		};
		assert (validRange ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nxy"));
		assert (validRange ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Range: bytes 1-2/4\r\n\r\nxy"));
		assert (!validRange ("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nx"));
		assert (!validRange ("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nxyz"));
		assert (!validRange ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Range: bytes 0-1/4\r\n\r\nxy"));
		assert (!validRange ("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Range: bytes 1-2/5\r\n\r\nxy"));
		assert (TorrentHttpReader::PermanentHttpStatus (404) && TorrentHttpReader::PermanentHttpStatus (416)
			&& TorrentHttpReader::PermanentHttpStatus (451));
		assert (!TorrentHttpReader::PermanentHttpStatus (200) && !TorrentHttpReader::PermanentHttpStatus (429)
			&& !TorrentHttpReader::PermanentHttpStatus (503));
		// Expired shared authority refuses before stream lookup.
		auto reader = std::make_shared<TorrentHttpReader> (tunnel.GetService ());
		auto expired = std::make_shared<unsigned> (0);
		reader->Start (
			tunnel, *source,
			[expired] (std::string bytes)
			{
				assert (bytes.empty ());
				++*expired;
			},
			parts.front ().range, TorrentHttpReader::Clock::now ());
		assert (*expired == 1);
		tunnel.m_Torrents.emplace (torrent->GetInfoHash (), torrent);
		tunnel.m_TorrentsByID.emplace (1, torrent);
		tunnel.m_AdminState[torrent->GetInfoHash ()].loaded = true;
		TorrentCommand toggle { TorrentCommandKind::SetPolicy, 1, false, "web-on" };
		auto snapshot = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (snapshot && !snapshot->torrents.front ().webEnabled);
		toggle.policyRevision = snapshot->torrents.front ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (toggle).success);
		torrent->SetStopped (false);
		assert (tunnel.NextWebTorrent () == torrent);
		assert (tunnel.NextWebTorrent () == torrent);
		auto & piece = torrent->GetPiece (0);
		const auto block = piece.AcquireBlockRequest ();
		assert (block);
		auto job = std::make_shared<TorrentsTunnel::WebBlock> ();
		job->torrent = torrent;
		job->parts = parts;
		job->lease = lease;
		job->lease.epoch = block->epoch;
		tunnel.m_WebBlock = job;
		tunnel.FinishWebPart (job, "x"); // short first part, no network
		assert (!tunnel.m_WebBlock && piece.HasMissingBlock () && !piece.IsComplete ());
		assert (!tunnel.NextWebTorrent ()); // failure backoff
		// A correct second range past the original deadline
		// cannot finish the lease or account a download.
		const auto renewed = piece.AcquireBlockRequest ();
		assert (renewed);
		job->lease.epoch = renewed->epoch;
		job->next = 1;
		job->bytes = "xy";
		job->deadline = TorrentHttpReader::Clock::now ();
		tunnel.m_WebBlock = job;
		const auto before = torrent->GetDownloaded ();
		tunnel.FinishWebPart (job, "abc");
		assert (!tunnel.m_WebBlock && piece.HasMissingBlock () && job->next == 1);
		assert (job->bytes == "xy" && torrent->GetDownloaded () == before);
		// Inject the mixed plan into the live lease. The fixture
		// hash deliberately disagrees with the synthesized bytes.
		const auto retry = piece.AcquireBlockRequest ();
		assert (retry);
		job->lease.epoch = retry->epoch;
		job->next = 0;
		job->parts = mixed;
		job->networkBytes = 2;
		job->bytes.clear ();
		job->deadline = TorrentHttpReader::Clock::now () + TorrentHttpReader::Timeout;
		tunnel.m_WebBlock = job;
		tunnel.FinishWebPart (job, "xy");
		assert (job->bytes == std::string ("xy\0\0\0", 5) && !job->reader);
		assert (!tunnel.m_WebBlock && piece.HasMissingBlock () && !piece.IsVerified ());
		assert (torrent->GetDownloaded () == before + 2);
		auto web = tunnel.BuildControlSnapshot ({ PageSection::WebSeeds, 1, 0, 16 });
		assert (web && web->page.total == 32 && web->page.count == 16 && web->page.revision);
		const auto & catalog = web->torrents.front ().webSources;
		assert (catalog.size () == 16 && catalog[0].host == "test.i2p" && catalog[0].retrySeconds > 0);
		assert (catalog[1].host == "next.i2p:81" && catalog[1].slot == 2 && !catalog[1].retrySeconds);
		const auto more = tunnel.BuildControlSnapshot ({ PageSection::WebSeeds, 1, 16, 16, web->page.revision });
		assert (more && !more->page.stale && more->torrents.front ().webSources.back ().slot == 32);
		TorrentCommand select { TorrentCommandKind::SetPolicy, 1, false, "web-select 2" };
		select.policyRevision = web->page.revision;
		for (auto bad : { "web-select 0", "web-select 33", "web-select http://next.i2p/", "web-select 2 3" })
		{
			select.argument = bad;
			assert (!tunnel.ExecuteControlCommandOnService (select).success);
		}
		assert (!tunnel.NextWebTorrent () && torrent->GetWebSeed () == "http://test.i2p/files");
		select.argument = "web-select 2";
		assert (tunnel.ExecuteControlCommandOnService (select).success);
		assert (tunnel.ExecuteControlCommandOnService (select).stalePage);
		assert (tunnel.NextWebTorrent () == torrent && torrent->GetWebSeed () == "http://next.i2p:81/private");
		auto install = [&]
		{
			auto active = std::make_shared<TorrentsTunnel::WebBlock> ();
			active->torrent = torrent;
			active->sourceIndex = 1;
			auto request = piece.AcquireBlockRequest ();
			assert (request);
			active->lease = lease;
			active->lease.epoch = request->epoch;
			const auto resource = TorrentHttpResource::Parse (torrent->GetWebSeed ());
			assert (resource);
			active->parts = PlanTorrentWebBlock (*torrent, *resource, active->lease);
			assert (active->parts.size () == 2 && active->parts[1].source.host == "next.i2p");
			active->networkBytes = 5;
			active->next = 1;
			active->bytes = "xy";
			tunnel.m_WebBlock = active;
			return active;
		};
		const auto retired = install ();
		auto switchTo = [&] (int slot)
		{
			auto current = tunnel.BuildControlSnapshot ({ PageSection::WebSeeds, 1 });
			assert (current && current->torrents.size () == 1);
			select.policyRevision = current->page.revision;
			select.argument = "web-select " + std::to_string (slot);
			assert (tunnel.ExecuteControlCommandOnService (select).success);
		};
		switchTo (1);
		assert (!tunnel.m_WebBlock && piece.HasMissingBlock () && !tunnel.NextWebTorrent ());
		switchTo (2);
		const auto fresh = install ();
		tunnel.FinishWebPart (retired, "abc");
		assert (tunnel.m_WebBlock == fresh && fresh->bytes == "xy" && torrent->GetDownloaded () == before + 2);
		tunnel.FinishWebPart (fresh, "abc");
		assert (!tunnel.m_WebBlock && piece.IsSaving () && piece.VerifyHash ());
		assert (torrent->GetDownloaded () == before + 7);
		switchTo (3);
		assert (piece.IsSaving () && piece.IsComplete ());
		toggle.argument = "web-off";
		assert (tunnel.ExecuteControlCommandOnService (toggle).stalePage);
		snapshot = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (snapshot && snapshot->torrents.front ().webEnabled);
		toggle.policyRevision = snapshot->torrents.front ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (toggle).success && tunnel.m_WebQueue.empty ());
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
		tunnel.m_AdminState.clear ();
	}

	static void Inbox (TorrentsTunnel & tunnel)
	{
		auto source = Torrent::CreateV1 ("inbox", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (8) });
		assert (source && source->IsValid ());
		const auto data = source->CreateTorrentFileContent ();
		assert (!data.empty ());
		const std::vector<uint8_t> bytes (data.begin (), data.end ());
		tunnel.StageInbox (bytes);
		assert (tunnel.m_Inbox.empty ());
		tunnel.m_InboxEnabled = true;
		auto partial = bytes;
		partial.pop_back ();
		tunnel.StageInbox (std::move (partial));
		assert (tunnel.m_Inbox.empty ());
		const auto stale = tunnel.m_InboxRevision;
		tunnel.StageInbox (bytes);
		tunnel.StageInbox (bytes);
		assert (tunnel.m_Inbox.size () == 1 && !tunnel.FindTorrent (source->GetInfoHash ()));
		assert (tunnel.m_Inbox.front ().hash == source->GetInfoHash ());
		TorrentCommand command { TorrentCommandKind::SetInbox, 0, false, "approve 0" };
		command.policyRevision = stale;
		assert (tunnel.EditInbox (command).stalePage);
		command.argument = "drop 0";
		command.policyRevision = tunnel.m_InboxRevision;
		assert (tunnel.EditInbox (command).success);
		tunnel.StageInbox (bytes);
		assert (tunnel.m_Inbox.empty () && tunnel.m_InboxSeen.size () == 1);
		tunnel.m_InboxEnabled = false;
		tunnel.m_InboxSeen.clear ();
	}

	static void Catalog (TorrentsTunnel & tunnel)
	{
		auto make
			= [] (unsigned tag) { return Torrent::CreateV1 ("test", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (tag) }); };
		auto previous = make (1), next = make (2);
		assert (previous && next);
		tunnel.RegisterTorrentTrackers (*previous, true);
		assert (!tunnel.ReserveCatalog ("v1\nhttp://test.i2p/announce?token=redacted\n"));
		assert (!tunnel.ReserveCatalog ("v1\nhttp://test.i2p/announce\nhttp://test.i2p/announce\n"));
		assert (!tunnel.ReserveCatalog ("v1\nhttp://test.example/announce\n"));
		const auto baseline = References (tunnel);
		const std::string first = "v2\n4 private Archive http://archive.i2p/announce\n";
		assert (!tunnel.ReserveCatalog (first + "5 manual Archive http://manual.i2p/\n"));
		assert (!tunnel.ReserveCatalog (first + "4 manual Manual http://manual.i2p/\n"));
		assert (!tunnel.ReserveCatalog (first + "5 common Test http://ARCHIVE.i2p:80/announce\n"));
		assert (!tunnel.ReserveCatalog (first + "5 private Test http://manual.i2p/passkey/announce\n"));
		assert (!tunnel.ReserveCatalog (first + "5 auto Test http://manual.i2p/\n"));
		CheckReferences (tunnel, baseline);
		auto named = tunnel.ReserveCatalog (first
			+ "5 manual Test http://manual.i2p/\n"
			  "6 common Public http://public.i2p/\n");
		assert (named && named->size () == 3);
		const auto restricted = named->front ().slot;
		const auto manual = named->at (1).slot;
		const auto implicit = named->at (2).slot;
		tunnel.PublishCatalog (std::move (*named), true);
		const auto selector = "@4:" + std::to_string (tunnel.m_CatalogRevision);
		auto url = selector;
		assert (!tunnel.ResolveCatalogTracker (url, false));
		assert (url == "http://archive.i2p/announce" && tunnel.ResolveCatalogTracker (url, true));
		url = "http://public.i2p/";
		assert (!tunnel.ResolveCatalogTracker (url, true));
		url = "http://manual.i2p/";
		assert (tunnel.ResolveCatalogTracker (url, false) && tunnel.ResolveCatalogTracker (url, true));
		auto admitted = make (9);
		assert (admitted);
		tunnel.RegisterTorrentTrackers (*admitted, true);
		assert (!tunnel.IsTorrentTracker (restricted, *admitted) && !tunnel.IsTorrentTracker (manual, *admitted));
		assert (tunnel.IsTorrentTracker (implicit, *admitted));
		auto changed = tunnel.ReserveCatalog ("v2\n6 private Public http://public.i2p/\n");
		assert (changed);
		tunnel.PublishCatalog (std::move (*changed), true);
		url = selector;
		assert (!tunnel.ResolveCatalogTracker (url, true));
		assert (tunnel.IsTorrentTracker (implicit, *admitted));
		tunnel.ReleaseTorrentTrackers (admitted->GetInfoHash ());
		tunnel.PublishCatalog ({ }, true);
		CheckReferences (tunnel, baseline);
		std::string full = "v1\n";
		for (int i = 0; i < 17; ++i) full += "http://tracker" + std::to_string (i) + ".i2p/announce\n";
		assert (!tunnel.ReserveCatalog (full));
		CheckReferences (tunnel, baseline);
		const auto sixteen = full.substr (0, full.find ("http://tracker16."));
		auto capacity = tunnel.ReserveCatalog (sixteen);
		assert (capacity && capacity->size () == 16);
		tunnel.PublishCatalog (std::move (*capacity), false);
		CheckReferences (tunnel, baseline);
		auto candidate = tunnel.ReserveCatalog ("v1\nhttp://test.i2p/announce\n");
		assert (candidate && candidate->size () == 1);
		assert (candidate->front ().scope == "common" && candidate->front ().id == 1);
		const auto slot = candidate->front ().slot;
		tunnel.PublishCatalog (std::move (*candidate), true);
		assert (!tunnel.IsTorrentTracker (slot, *previous));
		tunnel.RegisterTorrentTrackers (*next, true);
		assert (tunnel.IsTorrentTracker (slot, *next));
		assert (tunnel.m_TrackerSlots[slot].references == 2);
		const Torrent::TrackerTiers tiers { { "http://first.i2p/announce" } };
		for (bool privateTorrent : { false, true })
		{
			auto separate
				= Torrent::CreateV1 ("other", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (3) }, tiers, privateTorrent);
			assert (separate && separate->IsPrivate () == privateTorrent && separate->HasExplicitTrackers ());
			tunnel.RegisterTorrentTrackers (*separate, true);
			assert (tunnel.IsTorrentTracker (0, *separate) && !tunnel.IsTorrentTracker (slot, *separate));
			tunnel.ReleaseTorrentTrackers (separate->GetInfoHash ());
		}
		auto magnet = std::make_shared<Torrent> (Hash (4));
		tunnel.RegisterTorrentTrackers (*magnet, true);
		assert (!tunnel.IsTorrentTracker (slot, *magnet));
		tunnel.ReleaseTorrentTrackers (magnet->GetInfoHash ());

		// Model a rejected worker completion after reservations.
		const auto live = References (tunnel);
		const auto revision = tunnel.m_CatalogRevision;
		auto rejected = tunnel.ReserveCatalog ("v1\nhttp://test.i2p/announce\nudp://pending.i2p/announce\n");
		assert (rejected && rejected->size () == 2);
		tunnel.m_ReservedCatalog = std::move (*rejected);
		tunnel.m_CatalogWrite = std::make_shared<std::atomic<int>> (0);
		TorrentCommand reset { TorrentCommandKind::SetCatalog, 0, false, "reset" };
		reset.policyRevision = revision;
		assert (tunnel.EditCatalog (reset).stalePage);
		tunnel.RunTransfers ();
		assert (tunnel.m_CatalogWrite && tunnel.m_Catalog.size () == 1);
		tunnel.m_CatalogWrite->store (-1);
		tunnel.RunTransfers ();
		assert (!tunnel.m_CatalogWrite && tunnel.m_CatalogError && tunnel.m_Catalog.size () == 1);
		assert (tunnel.m_Catalog.front ().slot == slot && tunnel.m_CatalogRevision != revision);
		assert (tunnel.EditCatalog (reset).stalePage);
		CheckReferences (tunnel, live);
		tunnel.PublishCatalog ({ }, true);
		assert (tunnel.m_Catalog.empty () && tunnel.IsTorrentTracker (slot, *next));
		assert (tunnel.m_TrackerSlots[slot].references == 1);
		const TrackerRequestKey key { next->GetInfoHash (), slot };
		assert (tunnel.AcquireTrackerRequest (key, next));
		const auto authority = tunnel.m_TrackerRequests.Authority (key);
		assert (!tunnel.AcquireTrackerRequest (key, next));
		assert (tunnel.m_TrackerSlots[slot].references == 2);
		next->SetTrackerID (slot, "opaque");
		next->ReportTrackerFailure (slot, "retired");
		assert (!next->GetTrackerID (slot).empty () && next->GetNextTrackerRequestTime (slot));
		assert (next->SetTrackerTiers (tiers));
		next->SetAnnounce (tiers.front ().front ());
		tunnel.RegisterTorrentTrackers (*next);
		assert (next->GetTrackerID (slot).empty () && !next->GetNextTrackerRequestTime (slot));
		assert (next->GetTrackerError (slot).empty ());
		assert (tunnel.m_TrackerSlots[slot].references == 1);
		auto other = tunnel.ReserveCatalog ("v1\nhttp://different.i2p/announce\n");
		assert (other && other->front ().slot != slot);
		tunnel.PublishCatalog (std::move (*other), false);
		tunnel.HandleTrackerRequestTimeout (key, authority);
		assert (tunnel.GetTrackerAnnounce (slot).empty () && next->GetTrackerError (slot).empty ());
		tunnel.ReleaseTorrentTrackers (next->GetInfoHash ());
		tunnel.ReleaseTorrentTrackers (previous->GetInfoHash ());
		CheckReferences (tunnel, baseline);

		auto udp = tunnel.ReserveCatalog ("v1\nudp://shared.i2p/announce\n");
		assert (udp && udp->front ().slot == slot);
		tunnel.PublishCatalog (std::move (*udp), true);
		assert (tunnel.AdmitDatagramRequest (1, slot, 6000, nullptr));
		assert (!tunnel.AdmitDatagramRequest (1, slot, 6000, nullptr));
		tunnel.PublishCatalog ({ }, true);
		assert (tunnel.m_TrackerSlots[slot].references == 1);
		const uint8_t response[16] { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1 };
		tunnel.HandleAnnounceResponse (response, sizeof (response), 6969, 6000);
		tunnel.HandleConnectResponse (response, sizeof (response), 6969, 6001);
		assert (tunnel.m_DatagramTrackerTransactions.contains (1));
		tunnel.HandleConnectResponse (response, sizeof (response), 6969, 6000);
		assert (tunnel.m_DatagramTrackerTransactions.empty () && tunnel.GetTrackerAnnounce (slot).empty ());
		assert (!std::get<2> (tunnel.m_Trackers[slot]));

		auto again = tunnel.ReserveCatalog ("v1\nudp://other.i2p/announce\n");
		assert (again && again->front ().slot == slot);
		tunnel.PublishCatalog (std::move (*again), true);
		tunnel.ReleaseTrackerRequest (key, authority);
		assert (tunnel.m_TrackerSlots[slot].references == 1);
		assert (tunnel.AdmitDatagramRequest (2, slot, 6000, next));
		assert (tunnel.AdmitDatagramRequest (3, slot, 6000, nullptr));
		tunnel.CancelTrackerRequests (next->GetInfoHash ());
		assert (tunnel.m_DatagramTrackerTransactions.size () == 1);
		const auto deadline = tunnel.m_DatagramTrackerTransactions.at (3).deadline;
		tunnel.ExpireDatagramRequests (deadline);
		assert (tunnel.m_DatagramTrackerTransactions.empty () && tunnel.m_TrackerSlots[slot].references == 1);
		auto active = make (5);
		assert (active);
		tunnel.RegisterTorrentTrackers (*active, true);
		active->SetStopped (false);
		assert (tunnel.IsTorrentTracker (slot, *active) && !active->IsStopped ());
		assert (tunnel.AdmitDatagramRequest (4, slot, 6000, active));
		const uint8_t rejectedReply[] { 0, 0, 0, 4, 'o', 'p', 'a', 'q', 'u', 'e' };
		tunnel.HandleErrorResponse (rejectedReply, sizeof (rejectedReply), 6969, 6000);
		assert (active->GetTrackerError (slot) == "datagram tracker error");
		tunnel.ReleaseTorrentTrackers (active->GetInfoHash ());
		for (uint32_t id = 1; id <= MAX_NUM_TRACKERS; ++id)
			assert (tunnel.AdmitDatagramRequest (id, slot, 6000, nullptr));
		assert (!tunnel.AdmitDatagramRequest (9999, slot, 6000, nullptr));
		assert (tunnel.m_TrackerSlots[slot].references == MAX_NUM_TRACKERS + 1);
		tunnel.CancelAllTrackerRequests ();
		tunnel.PublishCatalog ({ }, true);
		CheckReferences (tunnel, baseline);
	}

	static void Revisions ()
	{
		for (unsigned failed : { 1u, 2u })
		{
			unsigned calls = 0;
			try
			{
				detail::PageRevisionSequence<> unavailable { [&] () -> uint32_t
					{
						if (++calls == failed) throw std::runtime_error ("provider unavailable");
						return 0;
					} };
				(void)unavailable.Next ();
				assert (false);
			}
			catch (const std::runtime_error &)
			{
				assert (calls == failed);
			}
		}

		detail::PageRevisionSequence<> zero { [] () -> uint32_t { return 0; } };
		assert (zero.Next () == 1 && zero.Next () == 2);

		// Different origins for otherwise identical sessions.
		unsigned calls = 0;
		detail::PageRevisionSequence<> boundary { [&calls] () -> uint32_t
			{ return ++calls == 1 ? 0x7fffffffu : 0xfffffffeu; } };
		const auto maximum = boundary.Next ();
		assert (calls == 2 && maximum == detail::MaxPageRevision);
		assert (std::to_string (maximum) == "9223372036854775807");
		assert (boundary.Next () == 1 && calls == 2);
		const ControlPage stale { PageSection::List, 0, 0, 16, maximum };
		assert (ControlSlice::Read (stale, 1, zero.Next ()).stale);

		detail::PageRevisionSequence<3> tiny { [] () -> uint32_t { return 1; } };
		assert (tiny.Next () == 3 && tiny.Next () == 1 && tiny.Next () == 2);
		for (unsigned i = 0; i < 2; ++i)
		{
			try
			{
				(void)tiny.Next ();
				assert (false);
			}
			catch (const std::overflow_error &)
			{
			}
		}
	}

	static void Pages (TorrentsTunnel & tunnel)
	{
		// Start the retained suffix inside a multibyte scalar.
		auto displayPath = tunnel.GetTorrentsDir ();
		const std::u8string segment (u8"\u4e2d\u6587\u4e2d\u6587");
		for (unsigned i = 0; i < 180; ++i) displayPath /= segment;
		const auto label = tunnel.GetDisplayFilePath (displayPath / "leaf1");
		assert (label.size () == 2046 && label.starts_with ("...") && label.ends_with ("/leaf1"));
		assert ((static_cast<unsigned char> (label[3]) & 0xc0) != 0x80);
		for (unsigned i = 1; i <= 201; ++i) assert (tunnel.InsertTorrent (std::make_shared<Torrent> (Hash (i))).second);
		auto first = tunnel.BuildControlSnapshot ({ PageSection::List, 0, 0, 16 });
		assert (first && first->page.total == 201 && first->torrents.size () == 16);
		const ControlPage last { PageSection::List, 0, 200, 16, first->page.revision };
		auto page = tunnel.BuildControlSnapshot (last);
		assert (page && page->torrents.size () == 1 && page->torrents.front ().id == 201);
		ControlPage ranked { PageSection::List, 0, 0, 16 };
		ranked.order = "ratio";
		ranked.descending = true;
		ranked.filter = "tEsT ";
		for (int id = 1; id <= 201; ++id)
		{
			auto entry = tunnel.FindTorrentByID (id);
			entry->SetName (id % 2 ? "Test data" : "not selected");
			entry->AddDownloaded (1);
			entry->AddUploaded (static_cast<size_t> (id));
		}
		auto ordered = tunnel.BuildControlSnapshot (ranked);
		assert (ordered && ordered->page.total == 101 && ordered->page.cursor);
		ranked.revision = ordered->page.revision;
		ranked.cursor = ordered->page.cursor;
		ranked.filter.clear ();
		// Changing the live ratio cannot reorder this cursor.
		tunnel.FindTorrentByID (1)->AddUploaded (999);
		int expectedID = 201;
		do
		{
			assert (ordered && !ordered->page.stale && ordered->page.cursor == ranked.cursor);
			assert (!ordered->torrents.empty () && ordered->page.offset == ranked.offset);
			for (const auto & row : ordered->torrents)
			{
				assert (row.id == expectedID);
				expectedID -= 2;
			}
			ranked.offset += ordered->page.count;
			if (ranked.offset >= ordered->page.total) break;
			ordered = tunnel.BuildControlSnapshot (ranked);
		} while (true);
		assert (expectedID == -1);
		ranked.offset = 16;
		auto wrong = ranked;
		wrong.descending = false;
		ordered = tunnel.BuildControlSnapshot (wrong);
		assert (ordered && ordered->page.stale);
		wrong = ranked;
		wrong.filter = "different";
		assert (!tunnel.BuildControlSnapshot (wrong));
		ControlPage fresh { PageSection::List, 0, 0, 16 };
		fresh.order = "up";
		fresh.descending = true;
		ordered = tunnel.BuildControlSnapshot (fresh);
		assert (ordered && ordered->page.total == 201);
		for (int i = 0; i < 16; ++i) assert (ordered->torrents[i].id == i + 1);
		fresh.filter = "missing target";
		ordered = tunnel.BuildControlSnapshot (fresh);
		assert (ordered && !ordered->page.total && ordered->torrents.empty () && ordered->page.cursor);
		auto expired = fresh;
		expired.filter.clear ();
		expired.cursor = ordered->page.cursor;
		expired.revision = ordered->page.revision;
		for (auto & list : tunnel.m_OrderedLists)
			if (list.cursor == expired.cursor) list.created -= 120;
		ordered = tunnel.BuildControlSnapshot (expired);
		assert (ordered && ordered->page.stale && !ordered->page.cursor);
		TorrentCommand batch { TorrentCommandKind::Batch, 0, false, "stop" };
		batch.listRevision = first->page.revision;
		batch.selected = { 1, 201, 202 };
		const auto recovery = tunnel.m_StartupRecoveryPending.exchange (true);
		for (const int id : { 1, 2, 201 })
		{
			const auto selectedTorrent = tunnel.FindTorrentByID (id);
			assert (selectedTorrent && !selectedTorrent->IsValid ());
			selectedTorrent->SetStopped (false);
			tunnel.m_AdminState[selectedTorrent->GetInfoHash ()].pending = true;
		}
		auto result = tunnel.ExecuteControlCommandOnService (batch);
		assert (result.success && result.failed.size () == 1 && result.failed.front () == 202);
		assert (result.outcomes.size () == 3 && result.outcomes[0].first == 1 && result.outcomes[0].second == "accepted"
			&& result.outcomes[1].first == 201 && result.outcomes[1].second == "accepted"
			&& result.outcomes[2].first == 202 && result.outcomes[2].second == "missing");
		result = tunnel.ExecuteControlCommandOnService (batch);
		assert (result.outcomes.size () == 3 && result.outcomes[0].second == "unchanged"
			&& result.outcomes[1].second == "unchanged" && result.outcomes[2].second == "missing");
		assert (tunnel.FindTorrentByID (1)->IsStopped () && tunnel.FindTorrentByID (201)->IsStopped ());
		assert (!tunnel.FindTorrentByID (2)->IsStopped ());
		batch.argument = "start";
		batch.selected = { 1, 1 };
		assert (!tunnel.ExecuteControlCommandOnService (batch).success);
		batch.selected = { 1, 201 };
		TorrentPeerIDTestAccess::Fail (*tunnel.FindTorrentByID (201));
		result = tunnel.ExecuteControlCommandOnService (batch);
		assert (result.success && result.failed.size () == 1 && result.failed.front () == 201);
		assert (result.outcomes.size () == 2 && result.outcomes[0].second == "accepted"
			&& result.outcomes[1].second == "blocked");
		assert (!tunnel.FindTorrentByID (1)->IsStopped () && tunnel.FindTorrentByID (201)->IsStopped ());
		tunnel.FindTorrentByID (1)->SetStopped (true);
		tunnel.m_StartupRecoveryPending.store (recovery);
		tunnel.m_AdminState.clear ();
		assert (tunnel.InsertTorrent (std::make_shared<Torrent> (Hash (202))).second);
		ordered = tunnel.BuildControlSnapshot (ranked);
		assert (ordered && ordered->page.stale && !ordered->page.cursor && ordered->torrents.empty ());
		assert (tunnel.ExecuteControlCommandOnService (batch).stalePage);
		assert (tunnel.FindTorrentByID (1)->IsStopped ());
		page = tunnel.BuildControlSnapshot (last);
		assert (page && page->page.stale && !page->page.offset && page->page.total == 202);
		// Reuse the highest ID with a different owner. Only the
		// insertion advances the revision in this disk-free fixture.
		const auto previous = tunnel.FindTorrentByID (202);
		assert (previous);
		batch.listRevision = page->page.revision;
		batch.selected = { 1, 202 };
		tunnel.m_TorrentsByID.erase (202);
		tunnel.m_Torrents.erase (previous->GetInfoHash ());
		tunnel.m_PathLeases.erase (previous->GetInfoHash ());
		tunnel.ReleaseTorrentTrackers (previous->GetInfoHash ());
		const auto replacement = std::make_shared<Torrent> (Hash (203));
		assert (tunnel.InsertTorrent (replacement).second && tunnel.FindTorrentByID (202) == replacement);
		replacement->SetStopped (true);
		result = tunnel.ExecuteControlCommandOnService (batch);
		assert (!result.success && result.stalePage && result.outcomes.empty ());
		assert (replacement->IsStopped () && tunnel.FindTorrentByID (1)->IsStopped ());
		// Consent for the previous owner cannot remove a replacement or
		// the rest of the session, even with an explicit data request.
		for (const bool filesToo : { false, true })
		{
			for (auto kind : { TorrentCommandKind::Remove, TorrentCommandKind::RemoveAll })
			{
				TorrentCommand removal { kind, kind == TorrentCommandKind::Remove ? 202 : 0, filesToo };
				removal.listRevision = batch.listRevision;
				const auto rejected = tunnel.ExecuteControlCommandOnService (removal);
				assert (!rejected.success && rejected.stalePage);
				assert (tunnel.FindTorrentByID (202) == replacement && !replacement->IsRemoved ());
				assert (tunnel.FindTorrentByID (1) && !tunnel.FindTorrentByID (1)->IsRemoved ());
			}
		}
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
		tunnel.m_PathLeases.clear ();

		std::vector<std::pair<std::filesystem::path, size_t>> files;
		for (unsigned i = 0; i <= 1000; ++i) files.emplace_back ("data-" + std::to_string (i), 1);
		files[0].first = "dir/a";
		files[1].first = "directory/a";
		files[1000].first = "dir/sub/b";
		const std::vector<uint8_t> payload (files.size (), 7);
		Torrent::InfoHash digest { };
		assert (SHA1 (payload.data (), payload.size (), digest.data ()));
		const auto torrent = Torrent::CreateV1 ("page", files, MIN_PIECE_LENGTH, { digest });
		assert (torrent && torrent->IsValid ());
		// Isolate snapshot and edit handling from disk admission.
		tunnel.m_Torrents.emplace (torrent->GetInfoHash (), torrent);
		tunnel.m_TorrentsByID.emplace (1, torrent);
		auto & state = tunnel.m_AdminState[torrent->GetInfoHash ()];
		state.loaded = state.pending = true;
		auto detail = [&]
		{
			const auto snapshot = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
			assert (snapshot && snapshot->torrents.size () == 1);
			return snapshot->torrents.front ();
		};
		TorrentCommand defaults { TorrentCommandKind::SetStartup, 0, false, "history-on" };
		defaults.policyRevision = tunnel.m_StartupRevision;
		assert (tunnel.ExecuteControlCommandOnService (defaults).success);
		assert (tunnel.ExecuteControlCommandOnService (defaults).stalePage);
		assert (tunnel.m_HistoryDefault && !detail ().historyEnabled);
		defaults.policyRevision = tunnel.m_StartupRevision;
		defaults.argument = "history-off";
		assert (tunnel.ExecuteControlCommandOnService (defaults).success && !tunnel.m_HistoryDefault);
		TorrentCommand setting { TorrentCommandKind::SetPolicy, 1, false, "history-on" };
		torrent->AddUploaded (7);
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success);
		torrent->AddUploaded (3);
		assert (detail ().uploadedHistory == 3 && detail ().uploaded == 10);
		assert (!detail ().addedHour && !detail ().completedHour);
		auto & piece = torrent->GetPiece (0);
		const auto finish = [&]
		{
			const auto [offset, length] = piece.GetNextBlockToRequest ();
			assert (!offset && length == payload.size ());
			assert (piece.BlockReceived (payload.data (), length, offset) && piece.VerifyHash ());
			piece.SetIsSaving (true);
			torrent->AddDownloaded (length);
			assert (!detail ().completedHour);
			piece.SetIsSaving (false);
			assert (detail ().completedHour);
		};
		finish ();
		assert (torrent->InvalidatePiece (0) && !detail ().completedHour);
		finish ();
		setting.argument = "history-clear";
		assert (tunnel.ExecuteControlCommandOnService (setting).stalePage && detail ().uploadedHistory == 3);
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success);
		assert (detail ().historyEnabled && !detail ().uploadedHistory && !detail ().completedHour);
		assert (torrent->InvalidatePiece (0));
		torrent->AddUploaded (4);
		setting.argument = "history-off";
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success);
		assert (!detail ().historyEnabled && !detail ().uploadedHistory && detail ().uploaded == 14);
		setting.argument = "sequence-on";
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success && detail ().inOrder);
		assert (tunnel.ExecuteControlCommandOnService ({ TorrentCommandKind::CommentsEnable, 1, false, "ON" }).success);
		assert (
			tunnel.ExecuteControlCommandOnService ({ TorrentCommandKind::CommentAdd, 1, false, "4 |mine" }).success);
		setting.argument = "rating 1 3";
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success);
		assert (torrent->GetCommentStore ().AverageRating () == 3);
		assert (tunnel.ExecuteControlCommandOnService (setting).stalePage);
		setting.policyRevision = detail ().policyRevision;
		setting.argument = "rating 1 6";
		assert (!tunnel.ExecuteControlCommandOnService (setting).success);
		for (const auto invalid : { "comment-view ", "comment-view 4", "comment-view 00", "comment-view -1" })
		{
			setting.argument = invalid;
			assert (!tunnel.ExecuteControlCommandOnService (setting).success);
		}
		auto & store = torrent->GetCommentStore ();
		assert (store.Add ({ "peer", "other", 5, 1 }));
		assert (store.HideId (2));
		const auto exchange = store.Revision ();
		for (unsigned mask = 0; mask <= 3; ++mask)
		{
			setting.argument = "comment-view " + std::to_string (mask);
			setting.policyRevision = detail ().policyRevision;
			assert (tunnel.ExecuteControlCommandOnService (setting).success);
			assert (tunnel.ExecuteControlCommandOnService (setting).stalePage);
			const auto snapshot = detail ();
			assert (snapshot.commentView == mask && snapshot.commentsEnabled);
			assert (snapshot.ratingCount == ((mask & 2) ? 1u : 0u));
			assert (snapshot.averageRating == ((mask & 2) ? 3 : 0));
			if (mask & 1)
			{
				assert (snapshot.comments.size () == 2 && snapshot.commentHiddenCount == 1);
				for (const auto & row : snapshot.comments)
					assert (row.rating == ((mask & 2) ? (row.local ? 3 : 5) : 0));
			}
			else
				assert (snapshot.comments.empty () && !snapshot.commentCount && !snapshot.commentLocalCount
					&& !snapshot.commentHiddenCount && !snapshot.commentVisibleCount);
			assert (store.Revision () == exchange && store.IsEnabled ());
			assert (store.Visible ().size () == 1 && store.Visible ().front ().rating == 3);
		}
		assert (
			tunnel.ExecuteControlCommandOnService ({ TorrentCommandKind::CommentsEnable, 1, false, "OFF" }).success);
		setting.argument = "comment-view 2";
		setting.policyRevision = detail ().policyRevision;
		assert (tunnel.ExecuteControlCommandOnService (setting).success);
		assert (!detail ().commentsEnabled && detail ().averageRating == 3 && detail ().comments.empty ());
		assert (store.Visible ().empty () && store.Snapshot ().size () == 2);
		first = tunnel.BuildControlSnapshot ({ PageSection::Files, 1, 0, 16 });
		assert (first && first->page.total == 1001);
		const ControlPage tail { PageSection::Files, 1, 992, 16, first->page.revision };
		page = tunnel.BuildControlSnapshot (tail);
		assert (page && page->page.count == 9 && page->torrents.size () == 1);
		assert (page->torrents.front ().files.size () == 9 && page->page.Includes (1000));
		TorrentCommand change { TorrentCommandKind::FilePriority, 1, false, "1000 2" };
		change.fileRevision = page->page.revision;
		assert (tunnel.ExecuteControlCommandOnService (change).success);
		assert (torrent->GetFilePriority (1000) == 2 && state.dirty);
		for (size_t i = 0; i < 1000; ++i) assert (torrent->GetFilePriority (i) == 1);
		change.argument = "1000 0";
		assert (tunnel.ExecuteControlCommandOnService (change).stalePage);
		assert (torrent->GetFilePriority (1000) == 2);
		page = tunnel.BuildControlSnapshot (tail);
		assert (page && page->page.stale && !page->page.offset);
		TorrentCommand filesCommand { TorrentCommandKind::FilePriority, 1 };
		filesCommand.filePriorities = { { 1, 0 }, { 1000, 0 } };
		assert (!tunnel.ExecuteControlCommandOnService (filesCommand).success);
		filesCommand.fileRevision = page->page.revision;
		const auto priorities = torrent->GetFilePriorities ();
		for (auto bad : { 1u, 1001u })
		{
			filesCommand.filePriorities.back ().first = bad;
			assert (!tunnel.ExecuteControlCommandOnService (filesCommand).success);
			assert (torrent->GetFilePriorities () == priorities);
		}
		filesCommand.filePriorities.back ().first = 1000;
		assert (tunnel.ExecuteControlCommandOnService (filesCommand).success);
		assert (tunnel.ExecuteControlCommandOnService (filesCommand).stalePage);
		assert (torrent->GetFilePriority (0) == 1 && torrent->GetFilePriority (1) == 0
			&& torrent->GetFilePriority (1000) == 0 && torrent->GetPiecePriority (0) == 1);
		page = tunnel.BuildControlSnapshot (tail);
		assert (page && page->page.stale);
		filesCommand.fileRevision = page->page.revision;
		filesCommand.fileFolder = true;
		assert (!tunnel.ExecuteControlCommandOnService (filesCommand).success);
		filesCommand.filePriorities = { { 0, 2 } };
		assert (tunnel.ExecuteControlCommandOnService (filesCommand).success);
		assert (torrent->GetFilePriority (0) == 2 && torrent->GetFilePriority (1) == 0
			&& torrent->GetFilePriority (1000) == 2 && torrent->GetPiecePriority (0) == 2);
		for (size_t i = 2; i < 1000; ++i) assert (torrent->GetFilePriority (i) == 1);
		tunnel.m_AdminState.clear ();
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
	}

	static void Idle ()
	{
		// A null destination invokes the global factory and starts workers.
		// Keep this registry fixture on an explicitly unstarted local owner.
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		TorrentsTunnel tunnel ("idle-test", owner, "/unused-authority", "", false, "", false, { }, true);
		using Demand = TorrentIdlePolicy::Demand;
		static_assert (i2p::tunnel::PoolBuildTarget (Demand::Reduced, 3) == 1);
		static_assert (i2p::tunnel::PoolBuildTarget (Demand::Active, 3) == 3);
		static_assert (i2p::tunnel::PoolBuildTarget (Demand::Suspended, 3) == 0);
		TorrentIdlePolicy policy;
		assert (policy.Observe (0, true, false, true) == Demand::Active);
		assert (policy.Observe (251, true, false, true) == Demand::Active);
		assert (policy.Observe (252, true, false, true) == Demand::Reduced);
		// A running seed without peers still needs an inbound path.
		assert (policy.Observe (5000, true, false, true) == Demand::Reduced);
		assert (policy.Observe (5001, true, false, false) == Demand::Reduced);
		assert (policy.Observe (6260, true, false, false) == Demand::Reduced);
		assert (policy.Observe (6261, true, false, false) == Demand::Suspended);
		assert (policy.Observe (6262, true, true, false) == Demand::Active);
		assert (policy.Observe (7000, false, false, false) == Demand::Active);
		assert (policy.Observe (9000, false, false, false) == Demand::Active);

		TorrentCommand toggle { TorrentCommandKind::SetIdle, 0, false, "on" };
		toggle.policyRevision = tunnel.m_IdleRevision;
		owner->Acquire ();
		assert (!tunnel.ExecuteControlCommandOnService (toggle).success);
		owner->Release ();
		assert (tunnel.ExecuteControlCommandOnService (toggle).success);
		assert (!tunnel.ExecuteControlCommandOnService (toggle).success);
		auto pool = owner->GetTunnelPool ();
		assert (pool && owner->SetExclusiveDemand (Demand::Suspended));
		owner->Acquire ();
		assert (pool->GetDemand () == Demand::Active && !owner->SetExclusiveDemand (Demand::Reduced));
		owner->Release ();
		assert (owner->SetExclusiveDemand (Demand::Suspended));
		assert (!tunnel.WakePool () && pool->GetDemand () == Demand::Active);
		toggle.policyRevision = tunnel.m_IdleRevision;
		toggle.argument = "off";
		assert (tunnel.ExecuteControlCommandOnService (toggle).success);
		// Disabling the policy cannot manufacture a usable path.
		// Even stopped announces must wait for the pending wake.
		assert (tunnel.m_Waking && !tunnel.WakePool ());
		assert (tunnel.AddTracker ("http://first.i2p/announce", false) == 0);
		auto pending = std::make_shared<Torrent> (Hash (79));
		pending->SetAnnounce ("http://first.i2p/announce");
		assert (pending->HasPeerID () && tunnel.IsTorrentTracker (0, *pending));
		assert (!tunnel.RequestTracker (0, pending, eTrackerAnnounceEventStopped));
		assert (!tunnel.m_TrackerRequests.Size ());
	}

	static void TrackerEdits (TorrentsTunnel & tunnel)
	{
		const std::string first = "http://one.i2p/announce";
		const std::string second = "http://two.i2p/private-path/announce?key=fixture";
		const std::string third = "http://new.i2p/announce";
		assert (TorrentsTunnel::TrackerLabel (second) == "http://two.i2p/...");
		assert (TorrentsTunnel::TrackerLabel ("http://user:fixture@two.i2p/announce").empty ());
		auto item
			= Torrent::CreateV1 ("trackers", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (1) }, { { first }, { second } });
		assert (item);
		const auto hash = item->GetInfoHash ();
		item->SetStopped (true);
		tunnel.m_Torrents.emplace (hash, item);
		tunnel.m_TorrentsByID.emplace (1, item);
		tunnel.m_AdminState[hash].loaded = true;
		tunnel.RegisterTorrentTrackers (*item, true);
		auto detail = [&]
		{
			auto snapshot = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
			assert (snapshot && snapshot->torrents.size () == 1);
			return snapshot->torrents.front ();
		};
		const auto initial = detail ();
		assert (initial.trackers.size () == 2 && initial.trackers.front ().primary);
		assert (initial.trackers.back ().announce == "http://two.i2p/...");
		assert (initial.trackers.front ().shareable && !initial.trackers.back ().shareable);
		ControlPage share { PageSection::Trackers, 1, 0, 16, initial.trackerRevision };
		share.magnetSlots = { initial.trackers.front ().slot };
		const auto preview = tunnel.BuildControlSnapshot (share);
		assert (preview && preview->torrents.size () == 1);
		const auto decoded = ParseTorrentMagnet (preview->torrents.front ().magnet);
		assert (decoded && decoded->infoHash == hash && decoded->trackers == std::vector<std::string> { first });
		share.magnetSlots.push_back (initial.trackers.back ().slot);
		const auto refused = tunnel.BuildControlSnapshot (share);
		assert (refused && refused->torrents.empty () && !refused->magnetTooLong);
		share.magnetSlots.pop_back ();

		const std::vector<std::string> sources { first, third };
		const std::string label = "A&B + \xc3\xb1";
		const auto publicItem = Torrent::CreateV1 (label, { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (1) }, { sources });
		assert (publicItem && !CanShareTracker (*publicItem, second));
		const auto extended = BuildTorrentMagnet (*publicItem, sources);
		assert (
			extended.find ("&dn=A%26B%20%2B%20%C3%B1&xl=1&tr=http%3A%2F%2Fone.i2p%2Fannounce") != std::string::npos);
		const auto reimported = ParseTorrentMagnet (extended);
		assert (reimported && reimported->infoHash == publicItem->GetInfoHash () && reimported->trackers == sources
			&& reimported->name == label);
		const auto bareMagnet = BuildTorrentMagnet (*publicItem);
		assert (bareMagnet.find ("&tr=") == std::string::npos);
		assert (bareMagnet.find ("&xl=1") != std::string::npos);
		assert (
			ParseTorrentMagnet (bareMagnet) && ParseTorrentMagnet (bareMagnet)->infoHash == publicItem->GetInfoHash ());
		assert (BuildTorrentMagnet (*publicItem, std::vector<std::string> { first, first }).empty ());
		const auto privateItem
			= Torrent::CreateV1 ("closed", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (1) }, { sources }, true);
		assert (privateItem && BuildTorrentMagnet (*privateItem, sources).empty ());
		for (const std::string unsafe :
			{ "http://user:fixture@two.i2p/announce", "http://two.i2p/announce?key=x", "http://two.i2p/abc/announce",
				"http://two.i2p/announce#x", "http://abc%40two.i2p/announce", "http://tracker.example/announce" })
		{
			const std::vector<std::string> endpoints { unsafe };
			assert (publicItem->SetTrackerTiers ({ endpoints }));
			assert (!CanShareTracker (*publicItem, unsafe) && BuildTorrentMagnet (*publicItem, endpoints).empty ());
		}
		std::vector<std::string> many;
		for (int i = 0; i < 16; ++i)
			many.push_back (
				"http://" + std::to_string (i) + std::string (55, 'a') + "." + std::string (55, 'b') + ".i2p/announce");
		assert (publicItem->SetTrackerTiers ({ many }));
		bool tooLong = false;
		assert (BuildTorrentMagnet (*publicItem, many, &tooLong).empty () && tooLong);
		many.push_back (first);
		assert (BuildTorrentMagnet (*publicItem, many, &tooLong).empty () && !tooLong);
		const auto refs = References (tunnel);
		TorrentCommand edit { TorrentCommandKind::EditTracker, 1 };
		edit.trackerSlot = initial.trackers.back ().slot;
		edit.trackerPrimary = true;
		assert (tunnel.EditTracker (edit).stalePage);
		edit.policyRevision = initial.trackerRevision;
		edit.argument = first;
		assert (!tunnel.EditTracker (edit).success);
		CheckReferences (tunnel, refs);
		edit.argument = third;
		{
			// A replacement may not reclaim the active slot
			// before commit, even if it is the only owner.
			const auto oldSlots = tunnel.m_TrackerSlots.size ();
			const auto oldTrackers = tunnel.m_Trackers.size ();
			tunnel.m_TrackerSlots.resize (MAX_NUM_TRACKERS, TrackerSlotState { 1, true });
			tunnel.m_Trackers.resize (MAX_NUM_TRACKERS);
			assert (!tunnel.EditTracker (edit).success && !tunnel.m_TrackerEdit);
			tunnel.m_TrackerSlots.resize (oldSlots);
			tunnel.m_Trackers.resize (oldTrackers);
			CheckReferences (tunnel, refs);
		}
		assert (tunnel.EditTracker (edit).success);
		assert (detail ().trackerPending && !tunnel.EditTracker (edit).success);
		assert (!tunnel.ExecuteControlCommandOnService ({ TorrentCommandKind::Resume, 1 }).success);
		assert (item->GetAnnounce () == first && item->GetTrackerTiers ().back ().front () == second);
		tunnel.m_TrackerEdit->outcome.store (-1);
		tunnel.PublishTrackerEdit ();
		assert (detail ().trackerError && item->GetAnnounce () == first);
		CheckReferences (tunnel, refs);
		assert (tunnel.EditTracker (edit).stalePage);
		edit.policyRevision = detail ().trackerRevision;
		edit.argument.clear ();
		assert (tunnel.EditTracker (edit).success);
		tunnel.m_TrackerEdit->outcome.store (1);
		tunnel.PublishTrackerEdit ();
		assert (item->GetAnnounce () == second && detail ().lastTrackerEdit == edit.policyRevision);
		const auto expired = tunnel.BuildControlSnapshot (share);
		assert (expired && expired->torrents.empty ());
		assert (!detail ().trackerError && detail ().trackers.back ().primary);
		CheckReferences (tunnel, refs);
		edit.policyRevision = detail ().trackerRevision;
		edit.trackerTier = 1;
		edit.argument = third;
		assert (tunnel.EditTracker (edit).success);
		tunnel.m_TrackerEdit->outcome.store (1);
		tunnel.PublishTrackerEdit ();
		assert (item->GetAnnounce () == third && item->GetTrackerTiers ().size () == 1);
		const auto encoded = item->CreateTorrentFileContent ();
		Torrent restored (encoded);
		assert (restored.GetInfoHash () == hash && restored.GetAnnounce () == third);
		assert (restored.GetTrackerTiers () == item->GetTrackerTiers ());
		edit.trackerSlot = detail ().trackers.back ().slot;
		edit.trackerDelete = true;
		edit.trackerPrimary = false;
		edit.argument.clear ();
		edit.trackerTier = 0;
		edit.policyRevision = detail ().trackerRevision;
		assert (tunnel.EditTracker (edit).success);
		tunnel.m_TrackerEdit->outcome.store (1);
		tunnel.PublishTrackerEdit ();
		assert (item->GetAnnounce () == first && item->GetTrackerTiers ().front ().size () == 1);
		auto hidden
			= Torrent::CreateV1 ("private-edit", { { "", 1 } }, MIN_PIECE_LENGTH, { Hash (1) }, { { first } }, true);
		assert (hidden && hidden->IsPrivate ());
		hidden->SetStopped (true);
		tunnel.m_Torrents.emplace (hidden->GetInfoHash (), hidden);
		tunnel.m_TorrentsByID.emplace (2, hidden);
		tunnel.m_AdminState[hidden->GetInfoHash ()].loaded = true;
		// Even a retained local record cannot expose a private row, and a
		// private store rejects enabling or adding comments directly.
		TorrentCommentStore privateSeed;
		privateSeed.SetEnabled (true);
		assert (privateSeed.Add ({ "hidden", "text", 4, 1 }));
		assert (hidden->GetCommentStore ().Restore (false, privateSeed.Snapshot ()));
		const auto privateRevision = hidden->GetCommentStore ().Revision ();
		hidden->GetCommentStore ().SetEnabled (true);
		assert (!hidden->GetCommentStore ().IsEnabled ());
		assert (hidden->GetCommentStore ().Revision () == privateRevision);
		assert (!hidden->GetCommentStore ().Add ({ "hidden2", "text2", 4, 2 }));
		const auto restricted = tunnel.BuildControlSnapshot ({ PageSection::Detail, 2 });
		assert (restricted && restricted->torrents.size () == 1);
		const auto & row = restricted->torrents.front ();
		assert (!row.commentsEnabled && !row.commentView && !row.ratingCount && row.comments.empty ());
		TorrentCommand view { TorrentCommandKind::SetPolicy, 2, false, "comment-view 3" };
		view.policyRevision = row.policyRevision;
		assert (view.policyRevision && !tunnel.ExecuteControlCommandOnService (view).success);
		edit.torrentId = 2;
		assert (!tunnel.EditTracker (edit).success && !tunnel.m_TrackerEdit);
		tunnel.ReleaseTorrentTrackers (hash);
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_Torrents.clear ();
		tunnel.m_AdminState.clear ();
	}

	static void Recovery (TorrentsTunnel & tunnel)
	{
		tunnel.m_StartupAt = 100;
		tunnel.m_StartupPolicy = { false, 2 };
		std::vector<std::shared_ptr<Torrent>> restored;
		for (unsigned i = 1; i <= 7; ++i)
		{
			auto item = std::make_shared<Torrent> (Hash (i));
			tunnel.RestoreIntent (*item, i == 7, true);
			assert (item->IsStopped ());
			restored.push_back (item);
			tunnel.m_Torrents.emplace (item->GetInfoHash (), item);
			tunnel.m_TorrentsByID.emplace (static_cast<int> (i), item);
			auto & state = tunnel.m_AdminState[item->GetInfoHash ()];
			state.loaded = true;
			state.initialDiscoveryOwner = item;
			state.initialDiscoveryPending = true;
		}
		auto held = tunnel.BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (held && held->torrents.front ().recoveryHeld);
		tunnel.PumpRecovery (219);
		for (const auto & item : restored) assert (item->IsStopped () && !tunnel.CanDiscoverTorrent (item));
		tunnel.StopTorrent (restored.front ());
		tunnel.m_Stopping = true;
		tunnel.PumpRecovery (220);
		tunnel.m_Stopping = false;
		for (const auto & item : restored) assert (item->IsStopped ());
		tunnel.PumpRecovery (220);
		size_t running = 0;
		for (const auto & item : restored) running += !item->IsStopped ();
		assert (running == 4);
		tunnel.m_ProposedStartup = { true, 0 };
		tunnel.m_StartupWrite = std::make_shared<std::atomic<int>> (1);
		tunnel.PumpRecovery (221);
		assert (tunnel.m_StartupPolicy.pause);
		tunnel.m_ProposedStartup = { };
		tunnel.m_StartupWrite = std::make_shared<std::atomic<int>> (-1);
		tunnel.PumpRecovery (222);
		assert (tunnel.m_StartupPolicy.pause && tunnel.m_StartupError);
		tunnel.m_StartupWrite = std::make_shared<std::atomic<int>> (1);
		tunnel.PumpRecovery (223);
		for (size_t i = 0; i < restored.size (); ++i) assert (restored[i]->IsStopped () == (!i || i == 6));
		assert (!tunnel.ExecuteControlCommandOnService ({ TorrentCommandKind::SetStartup }).success);
		tunnel.m_Torrents.clear ();
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_AdminState.clear ();
	}

	static void Trackers ()
	{
		Idle ();
		// Separate the no-path wake fixture from allocation faults.
		// This owner never suspended and no live executor is required.
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		TorrentsTunnel tunnel ("admission-test", owner, "/unused-authority", "", false, "", false, { }, true);
		assert (tunnel.AddTracker ("http://first.i2p/announce", false) == 0);
		observed = 0;
		tunnel.m_TrackerAppendCheckpointForTesting = &Fail;
		try
		{
			tunnel.AddTracker ("http://second.i2p/announce", false);
			assert (false);
		}
		catch (const std::bad_alloc &)
		{
			assert (observed == 1);
		}
		tunnel.m_TrackerAppendCheckpointForTesting = nullptr;
		assert (tunnel.m_Trackers.size () == 1 && tunnel.m_TrackerSlots.size () == 1);
		assert (tunnel.GetTrackerAnnounce (0) == "http://first.i2p/announce");
		assert (tunnel.AddTracker ("http://second.i2p/announce", false) == 1);
		assert (tunnel.m_Trackers.size () == 2 && tunnel.m_TrackerSlots.size () == 2);
		// Timer allocation/registration and announce construction are
		// separate transactions. Neither may strand an admitted request.
		auto tracked = std::make_shared<Torrent> (Hash (79));
		tracked->SetAnnounce ("http://first.i2p/announce");
		assert (tracked->HasPeerID () && tunnel.IsTorrentTracker (0, *tracked));
		assert (!tunnel.m_Waking && tunnel.WakePool ());
		const TrackerRequestKey incumbentKey { tracked->GetInfoHash (), 1 };
		const TrackerRequestKey candidateKey { tracked->GetInfoHash (), 0 };
		assert (tunnel.AcquireTrackerRequest (incumbentKey, tracked));
		const auto incumbentAuthority = tunnel.m_TrackerRequests.Authority (incumbentKey);
		for (auto point : { RegistryPoint::TrackerTimer, RegistryPoint::TrackerWait })
		{
			FailRegistry (tunnel, point, 0, [&] { tunnel.AcquireTrackerRequest (candidateKey, tracked); });
			assert (!tunnel.m_TrackerRequests.Contains (candidateKey));
			assert (tunnel.m_TrackerRequests.Find (incumbentKey, incumbentAuthority));
		}
		for (auto point : { RegistryPoint::TrackerParameters, RegistryPoint::TrackerDispatch })
		{
			FailRegistry (tunnel, point, 0, [&] { tunnel.RequestTracker (0, tracked, eTrackerAnnounceEventStopped); });
			assert (!tunnel.m_TrackerRequests.Contains (candidateKey));
			assert (tunnel.m_TrackerRequests.Find (incumbentKey, incumbentAuthority));
		}
		assert (tunnel.AcquireTrackerRequest (candidateKey, tracked));
		const auto retiredAuthority = tunnel.m_TrackerRequests.Authority (candidateKey);
		std::weak_ptr<boost::asio::steady_timer> retiredTimer
			= tunnel.m_TrackerRequests.Find (candidateKey, retiredAuthority)->deadline;
		tunnel.ReleaseTrackerRequest (candidateKey, retiredAuthority);
		assert (retiredTimer.expired ());
		assert (tunnel.AcquireTrackerRequest (candidateKey, tracked));
		const auto successorAuthority = tunnel.m_TrackerRequests.Authority (candidateKey);
		assert (successorAuthority != retiredAuthority);
		tunnel.ReleaseTrackerRequest (candidateKey, retiredAuthority);
		tunnel.HandleTrackerRequestTimeout (candidateKey, retiredAuthority);
		assert (tunnel.m_TrackerRequests.Find (candidateKey, successorAuthority));
		tunnel.ReleaseTrackerRequest (candidateKey, successorAuthority);
		tunnel.ReleaseTrackerRequest (incumbentKey, incumbentAuthority);
		Memberships (tunnel);
		TorrentIndexes (tunnel);
		Fetch (tunnel);
		Revisions ();
		Pages (tunnel);
		Catalog (tunnel);
		Inbox (tunnel);
		auto dialing = std::make_shared<TorrentsTunnel> ("dial-admission", owner, "/unused-authority", "", false);
		dialing->m_InboundAcceptStopped = false;
		dialing->StartPeerDials ();
		WebSeeds (*dialing);
		WebFailover ();
		DatagramTrackerFlow ();
		CommentDiscoveryFlow ();
		Recovery (*dialing);
		TrackerEdits (*dialing);
		auto torrent = std::make_shared<Torrent> (Hash (77));
		i2p::data::IdentHash peer { };
		assert (torrent->PeerLimit () == 6);
		{
			auto tiny = Torrent::CreateV1 ("tiny", { { "", 8 } }, MIN_PIECE_LENGTH, { Hash (1) });
			assert (tiny && tiny->PeerLimit () == 4);
			dialing->m_Torrents.emplace (tiny->GetInfoHash (), tiny);
			dialing->m_TorrentsByID.emplace (1, tiny);
			std::vector<i2p::client::StreamRequestComplete> reservations;
			for (size_t i = 0; i < 4; ++i)
			{
				auto callback = dialing->CreatePeerDialCompletion (tiny, peer, ePeerConnectionOriginTracker);
				assert (callback);
				reservations.push_back (std::move (callback));
			}
			assert (!dialing->CanDial (*tiny) && !tiny->HasConnectionRoom (dialing->PendingFor (*tiny)));
			assert (!dialing->CreatePeerDialCompletion (tiny, peer, ePeerConnectionOriginTracker));
			TorrentCommand limits { TorrentCommandKind::SetLimits };
			limits.uploadSlots = 20;
			limits.maxPeersPerTorrent = 2;
			assert (dialing->ExecuteControlCommandOnService (limits).stalePage);
			limits.policyRevision = dialing->m_LimitsRevision;
			assert (dialing->ExecuteControlCommandOnService (limits).success);
			assert (tiny->PeerLimit () == 2 && dialing->PendingFor (*tiny) == 4);
			assert (dialing->ExecuteControlCommandOnService (limits).stalePage);
			reservations.front () (nullptr);
			assert (!dialing->CanDial (*tiny) && dialing->PendingFor (*tiny) == 3);
			TorrentPeerIDTestAccess::RecordMetadata (*tiny);
			const auto totals = dialing->BuildControlSnapshot ({ PageSection::Session });
			assert (totals && totals->torrents.empty () && totals->session.minEffective == 2
				&& totals->session.maxEffective == 2 && totals->session.metadataUploaded == 16385
				&& totals->session.metadataRejected == 3);
			auto snapshot = dialing->BuildControlSnapshot ({ PageSection::Detail, 1 });
			assert (snapshot && snapshot->maxPeersPerTorrent == 2 && snapshot->torrents.front ().maxPeers == 2);
			assert (snapshot->torrents.front ().metadataUploaded == totals->session.metadataUploaded
				&& snapshot->torrents.front ().metadataRejected == totals->session.metadataRejected);
			limits.policyRevision = snapshot->session.limitsRevision;
			limits.maxPeersPerTorrent = MAX_PEERS_PER_TORRENT;
			assert (dialing->ExecuteControlCommandOnService (limits).success);
			assert (dialing->CanDial (*tiny) && dialing->PeerRoom (*tiny) == 1);
			TransferLimits saved { 0, 0, 37, 5 };
			dialing->RestoreLimits (saved.Encode ());
			assert (dialing->m_LimitsPersisted && dialing->m_TransferLimits.uploadSlots == 37);
			assert (!dialing->m_LimitsError && dialing->PeerCeiling () == 5);
			limits.persistLimits = true;
			assert (dialing->ExecuteControlCommandOnService (limits).stalePage);
			limits.policyRevision = dialing->m_LimitsRevision;
			limits.uploadSlots = 11;
			assert (dialing->ExecuteControlCommandOnService (limits).success);
			assert (dialing->m_LimitsWrite && dialing->m_TransferLimits.uploadSlots == 37);
			assert (dialing->ExecuteControlCommandOnService (limits).stalePage);
			dialing->m_LimitsWrite->store (-1);
			dialing->RunTransfers ();
			assert (dialing->m_LimitsError && dialing->m_TransferLimits.uploadSlots == 37);
			assert (dialing->ExecuteControlCommandOnService (limits).stalePage);
			limits.policyRevision = dialing->m_LimitsRevision;
			assert (dialing->ExecuteControlCommandOnService (limits).success);
			dialing->m_LimitsWrite->store (1);
			dialing->RunTransfers ();
			assert (dialing->m_LimitsPersisted && !dialing->m_LimitsError && !dialing->m_LimitsWrite);
			assert (dialing->m_TransferLimits.uploadSlots == 11);
			limits.persistLimits = false;
			limits.uploadSlots = 21;
			limits.policyRevision = dialing->m_LimitsRevision;
			assert (dialing->ExecuteControlCommandOnService (limits).success);
			assert (!dialing->m_LimitsPersisted && !dialing->m_LimitsConfigured && !dialing->m_LimitsWrite);
			dialing->RestoreLimits (std::string ("invalid"));
			assert (dialing->m_LimitsConfigured && dialing->m_LimitsError);
			dialing->RestoreLimits (std::string { });
			assert (dialing->m_LimitsConfigured && !dialing->m_LimitsError);
			for (auto & callback : reservations) callback (nullptr);
			assert (dialing->m_PendingDials.empty ());
			dialing->m_TorrentsByID.clear ();
			dialing->m_Torrents.clear ();
		}
		const auto firstID = dialing->m_NextDialID;
		FailRegistry (*dialing, RegistryPoint::PeerDialCompletion, 0,
			[&] { dialing->CreatePeerDialCompletion (torrent, peer, ePeerConnectionOriginTracker); });
		assert (dialing->m_PendingDials.empty ());
		assert (dialing->m_NextDialID == firstID + 1);
		auto complete = dialing->CreatePeerDialCompletion (torrent, peer, ePeerConnectionOriginTracker);
		assert (complete && dialing->m_PendingDials.size () == 1);
		complete (nullptr);
		assert (dialing->m_PendingDials.empty ());
		// An incumbent must survive failure of another outer dispatch.
		TorrentsTunnel::PeerDialReservation incumbent;
		auto incumbentComplete
			= dialing->CreatePeerDialCompletion (torrent, peer, ePeerConnectionOriginTracker, &incumbent);
		assert (incumbentComplete && dialing->m_PendingDials.size () == 1);
		for (auto point : { RegistryPoint::PeerDialAddress, RegistryPoint::PeerDialDispatch })
		{
			FailRegistry (
				*dialing, point, 0, [&] { dialing->DispatchPeerDial (torrent, peer, ePeerConnectionOriginTracker); });
			assert (dialing->m_PendingDials.size () == 1);
			assert (dialing->m_PendingDials.contains (incumbent.dial));
		}
		// A different ID never retires the incumbent either.
		auto wrongID = incumbent;
		++wrongID.dial;
		dialing->RetireUnsubmittedDial (wrongID);
		assert (dialing->m_PendingDials.contains (incumbent.dial));
		// A stale rollback cannot erase an ID reused by another run.
		dialing->StartPeerDials ();
		dialing->RetireUnsubmittedDial (incumbent);
		assert (dialing->m_PendingDials.contains (incumbent.dial));
		// Nor may it erase the same run's differently owned entry.
		incumbent.generation = dialing->m_PeerDialGeneration;
		auto replacement = std::make_shared<Torrent> (Hash (78));
		dialing->m_PendingDials.at (incumbent.dial).torrent = replacement;
		dialing->RetireUnsubmittedDial (incumbent);
		assert (dialing->m_PendingDials.at (incumbent.dial).torrent.lock () == replacement);
		incumbent.torrent = replacement;
		dialing->RetireUnsubmittedDial (incumbent);
		assert (dialing->m_PendingDials.empty ());
	}

	static Torrent::InfoHash Hash (unsigned value)
	{
		Torrent::InfoHash hash { };
		std::memcpy (hash.data (), &value, sizeof (value));
		return hash;
	}
	static void PrivateHashes ()
	{
		for (unsigned point = 0; point < 2; ++point)
		{
			PrivateInfoHashSet hashes;
			for (unsigned i = 0; i < PrivateInfoHashSet::MaxHashes; ++i) hashes.Insert (Hash (i));
			target = point;
			observed = 0;
			hashes.m_AdmissionCheckpointForTesting = &HashFault;
			try
			{
				hashes.Insert (Hash (PrivateInfoHashSet::MaxHashes));
				assert (false);
			}
			catch (const std::bad_alloc &)
			{
				assert (observed == 1);
			}
			hashes.m_AdmissionCheckpointForTesting = nullptr;
			assert (hashes.Size () == PrivateInfoHashSet::MaxHashes);
			assert (hashes.m_Order.size () == hashes.Size ());
			assert (hashes.Contains (Hash (0)) && !hashes.Contains (Hash (PrivateInfoHashSet::MaxHashes)));
			assert (
				hashes.Insert (Hash (PrivateInfoHashSet::MaxHashes)) == PrivateInfoHashSet::Admission::EvictedOldest);
			assert (!hashes.Contains (Hash (0)));
		}
	}

	static DHTIncomingToken Token (unsigned value, bool otherNode = false)
	{
		DHTIncomingToken token { };
		token.token.assign (8, '\0');
		std::memcpy (token.token.data (), &value, sizeof (value));
		token.nodeID[0] = otherNode ? 2 : 1;
		token.port = 1234;
		token.issued = 1;
		return token;
	}
	static void Tokens ()
	{
		for (bool otherNode : { false, true })
			for (unsigned point = 0; point < 4; ++point)
			{
				DHTTokenStore store;
				for (unsigned i = 0; i < DHTTokenStore::MaxTokensPerNode; ++i) store.Issue (Token (i));
				const auto candidate = Token (100, otherNode);
				target = point;
				observed = 0;
				store.m_AdmissionCheckpointForTesting = &TokenFault;
				try
				{
					store.Issue (candidate);
					assert (false);
				}
				catch (const std::bad_alloc &)
				{
					assert (observed == 1);
				}
				store.m_AdmissionCheckpointForTesting = nullptr;
				assert (store.Size () == DHTTokenStore::MaxTokensPerNode);
				assert (store.m_Order.size () == store.Size ());
				assert (store.m_ByNode.size () == 1);
				assert (store.Contains (Token (0).token) && !store.Contains (candidate.token));
				assert (store.SizeForNode (Token (0).nodeID) == DHTTokenStore::MaxTokensPerNode);
				const auto result = store.Issue (candidate);
				assert (result
					== (otherNode ? DHTTokenStore::Admission::Issued : DHTTokenStore::Admission::ReplacedOwnOldest));
				assert (store.Contains (candidate.token));
				store.Clear ();
				assert (store.m_Order.empty () && store.m_Tokens.empty () && store.m_ByNode.empty ());
			}
	}

	static void MagnetRemovalReview ()
	{
		Torrent::InfoHash pieceHash { };
		assert (SHA1 (reinterpret_cast<const uint8_t *> ("keep"), 4, pieceHash.data ()));
		const auto source = Torrent::CreateV1 ("payload.bin", { { "", 4 } }, MIN_PIECE_LENGTH, { pieceHash });
		assert (source && source->IsValid ());
		const auto hash = source->GetInfoHash ();
		const auto & encoded = source->GetInfo ();
		const std::string info (reinterpret_cast<const char *> (encoded.data ()), encoded.size ());
		auto different = hash;
		different.front () ^= 1;
		const auto rejected = [] (const Torrent::InfoHash & key, const std::string & bytes)
		{
			Torrent magnet (key);
			magnet.SetName ("display");
			assert (!magnet.ParseInfo (bytes));
			assert (magnet.GetInfoHash () == key && magnet.GetName () == "display");
			assert (magnet.GetError () == eTorrentErrorMalformedMetaInfo && magnet.IsStopped ());
			assert (magnet.GetInfo ().empty () && magnet.GetFiles ().empty () && !magnet.IsValid ());
		};
		rejected (different, info);
		// A hash of the entire message does not authorize a valid prefix.
		const auto trailing = info + "e";
		Torrent::InfoHash trailingHash { };
		assert (SHA1 (reinterpret_cast<const uint8_t *> (trailing.data ()), trailing.size (), trailingHash.data ()));
		rejected (trailingHash, trailing);

		for (const bool concurrent : { false, true })
		{
			InitTempDir dir;
			const auto payload = dir.path / "payload.bin";
			{
				std::ofstream out (payload, std::ios::binary);
				out << "keep";
				assert (out);
			}
			boost::asio::io_context service;
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
			auto tunnel = std::make_shared<TorrentsTunnel> ("resolve", destination, dir.path.string (), "", false);
			auto [magnet, id] = tunnel->AddMagnet ("magnet:?xt=urn:btih:" + ToHexString (hash) + "&dn=display");
			assert (magnet && id > 0 && !magnet->IsValid ());
			ControlPage ranked { PageSection::List, 0, 0, 1 };
			ranked.order = "name";
			const auto review = tunnel->BuildControlSnapshot (ranked);
			assert (review && review->page.cursor && review->torrents.size () == 1);
			assert (review->torrents.front ().name == "display");
			ranked.revision = review->page.revision;
			ranked.cursor = review->page.cursor;

			// A native caller may revoke the magnet while the service is
			// parsing. Either the old review wins with no payload authority
			// or the new reservation makes that review stale.
			using Result = TorrentsTunnel::RemovalResult;
			auto result = Result::Stale;
			std::jthread remover;
			if (concurrent)
				remover = std::jthread ([&]
				{
					result = tunnel->RemoveAtRevision ({ &id, 1 }, false, true, ranked.revision);
				});
			tunnel->UpdateTorrentInfo (magnet, info);
			if (remover.joinable ()) remover.join ();
			assert (magnet->GetInfoHash () == hash);
			auto drain = [&]
			{
				for (unsigned pass = 0; pass < 16; ++pass)
				{
					service.restart ();
					service.poll ();
					tunnel->GetDiskIOService ().restart ();
					tunnel->GetDiskIOService ().poll ();
				}
			};
			drain ();
			assert (std::filesystem::file_size (payload) == 4);
			if (result == Result::Queued)
			{
				assert (concurrent && magnet->IsRemoved () && magnet->GetFullPath ().empty ());
				assert (!tunnel->FindTorrent (hash) && !tunnel->m_RemovingTorrents.contains (hash));
				continue;
			}
			assert (result == Result::Stale && tunnel->FindTorrentByID (id) == magnet);
			assert (magnet->GetFullPath () == payload && magnet->GetInfo () == encoded);
			assert (!magnet->ParseInfo (info) && magnet->GetFiles ().size () == 1);
			const auto expired = tunnel->BuildControlSnapshot (ranked);
			assert (expired && expired->page.stale && expired->torrents.empty ());
			for (auto kind : { TorrentCommandKind::Remove, TorrentCommandKind::RemoveAll })
			{
				TorrentCommand command { kind, kind == TorrentCommandKind::Remove ? id : 0, true };
				command.listRevision = ranked.revision;
				const auto stale = tunnel->ExecuteControlCommandOnService (command);
				assert (!stale.success && stale.stalePage);
			}
			assert (!magnet->IsRemoved () && tunnel->m_PendingRemovals.empty ());
			const auto updated = tunnel->BuildControlSnapshot ({ });
			assert (updated && updated->page.revision != ranked.revision && updated->torrents.size () == 1);
			assert (updated->torrents.front ().id == id && updated->torrents.front ().name == "payload.bin");
			TorrentCommand keep { TorrentCommandKind::Remove, id, false };
			keep.listRevision = updated->page.revision;
			assert (tunnel->ExecuteControlCommandOnService (keep).success);
			drain ();
			assert (!tunnel->FindTorrent (hash) && !tunnel->m_RemovingTorrents.contains (hash));
			assert (std::filesystem::file_size (payload) == 4);
		}
	}

	static void LoadingSettingsTransferGate ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "settings-gate", dir.path);
		auto torrent = Torrent::CreateV1 (
			"payload.bin", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (21) });
		assert (torrent && torrent->IsValid ());
		torrent->SetStopped (false);
		RegisterTorrent (*tunnel, torrent, 1);
		auto & status = tunnel->m_AdminState.at (torrent->GetInfoHash ());
		status.loaded = false;
		assert (!tunnel->CanDiscoverTorrent (torrent));
		// RPC-style facade calls must not stop/start or persist defaults
		// before the disk settings load completes.
		assert (tunnel->StopTorrent (1));
		service.poll ();
		assert (!torrent->IsStopped () && status.generation == 0);
		torrent->SetStopped (true);
		assert (tunnel->StartTorrent (1));
		service.poll ();
		assert (torrent->IsStopped () && status.generation == 0);
		status.loaded = true;
		torrent->SetStopped (false);
		assert (tunnel->CanDiscoverTorrent (torrent));
	}

	static void QueuedTransferOwnership ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "deferred", dir.path);
		auto original = std::make_shared<Torrent> (Hash (40));
		original->SetStopped (false);
		RegisterTorrent (*tunnel, original, 1);
		assert (tunnel->StopTorrent (1));
		tunnel->StopAllTorrents ();
		UnregisterTorrent (*tunnel, original, 1);
		auto replacement = std::make_shared<Torrent> (Hash (40));
		replacement->SetStopped (false);
		RegisterTorrent (*tunnel, replacement, 1);
		service.poll ();
		assert (!original->IsStopped () && !replacement->IsStopped ());
		assert (!tunnel->m_AdminState.at (Hash (40)).generation);

		// Even a retained instance cannot inherit a previous run's start.
		replacement->SetStopped (true);
		assert (tunnel->StartTorrent (1));
		tunnel->StartAllTorrents ();
		++tunnel->m_TransferGeneration;
		service.restart ();
		service.poll ();
		assert (replacement->IsStopped () && !tunnel->m_AdminState.at (Hash (40)).generation);
		const std::weak_ptr<TorrentsTunnel> owner = tunnel;
		assert (tunnel->ReannounceTorrent (1));
		tunnel->ReannounceAllTorrents ();
		tunnel.reset ();
		assert (owner.expired ());
		service.restart ();
		service.poll ();
	}

	static void PayloadMappingReview ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "picker", dir.path);
		auto drain = [&]
		{
			for (unsigned pass = 0; pass < 16; ++pass)
			{
				service.restart ();
				service.poll ();
				tunnel->GetDiskIOService ().restart ();
				tunnel->GetDiskIOService ().poll ();
			}
		};
		Torrent::InfoHash hash { };
		assert (SHA1 (reinterpret_cast<const uint8_t *> ("keep"), 4, hash.data ()));
		const auto source = Torrent::CreateV1 ("payload.bin", { { "", 4 } }, MIN_PIECE_LENGTH, { hash });
		assert (source && source->IsValid ());
		const auto path = dir.path / "payload.bin";
		{
			std::ofstream out (path, std::ios::binary);
			out << "keep";
			assert (out);
		}
		auto [torrent, initialId] = tunnel->AddTorrent (source->CreateTorrentFileContent ());
		assert (torrent && initialId == 1);
		assert (!tunnel->RemoveTorrent (initialId, true));
		auto file = torrent->GetFiles ().front ();
		drain ();
		assert (file->GetFullFilePath () == path && torrent->GetPiece (0).IsVerified ());
		const auto documents = std::make_shared<bool> (false);
		TorrentGrant::Install (
			[documents] (const std::string & name, const std::string &, bool selected)
			{
				assert (name == "picker" && !TorrentGrant::BeginChange ());
				return selected == *documents;
			},
			[] (const std::string &, const std::string &) { assert (false); return false; });
		auto storage = std::make_shared<AdmissionCountingStorage> ();
		bool providerFault = false;
		SetTorrentPayloadStorageFactory (
			[&] (const std::string & name, const std::string & key) -> std::shared_ptr<TorrentPayloadStorage>
			{
				assert (name == "picker" && key == ToHexString (torrent->GetInfoHash ()));
				if (providerFault) throw std::runtime_error ("provider unavailable");
				return *documents ? storage : nullptr;
			});
		const auto revision = [&] { return tunnel->BuildControlSnapshot ({ PageSection::Detail, 1 })->listRevision; };
		auto ticket = TorrentGrant::BeginChange ();
		const auto original = revision ();
		assert (ticket && TorrentGrant::Changing (ticket));
		auto prepare = [&] { return tunnel->PreparePayloadMappingOnService (ticket, 1, original); };
		torrent->SetStopped (false);
		assert (!prepare ());
		tunnel->m_StartupPolicy = { true, 0 };
		tunnel->RestoreIntent (*torrent, false, true);
		assert (torrent->IsStopped () && !prepare ());
		assert (tunnel->ExecuteControlCommandOnService ({ TorrentCommandKind::Pause, 1 }).success);
		assert (!prepare ()); // pause persistence still queued
		drain ();
		assert (!tunnel->PreparePayloadMappingOnService (ticket + 1, 1, original));
		assert (!tunnel->PreparePayloadMappingOnService (ticket, 1, original + 1));
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, true);
		assert (!prepare ());
		TorrentPeerIDTestAccess::SetCapacity (*torrent, false, true);
		torrent->GetPiece (0).SetIsSaving (true);
		assert (!prepare ());
		torrent->GetPiece (0).SetIsSaving (false);
		assert (prepare ());
		const TorrentCommand resume { TorrentCommandKind::Resume, 1 };
		const TorrentCommand recheck { TorrentCommandKind::Recheck, 1 };
		assert (!tunnel->ExecuteControlCommandOnService (resume).success);
		assert (!tunnel->ExecuteControlCommandOnService (recheck).success);
		assert (TorrentGrant::EndChange (ticket) && !TorrentGrant::Changing (ticket));
		// A canceled first selection leaves a confirmed private path.
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		drain ();
		assert (!file->HasPayloadStorage () && torrent->GetPiece (0).IsVerified ());
		assert (TorrentPeerIDTestAccess::CapacityManaged (*torrent) && torrent->IsStopped ());

		ticket = TorrentGrant::BeginChange ();
		assert (ticket && !prepare ()); // a previous picker expired the original review
		TorrentCommand removal { TorrentCommandKind::Remove, 1, true };
		removal.listRevision = revision ();
		assert (tunnel->PreparePayloadMappingOnService (ticket, 1, removal.listRevision));
		*documents = true;
		assert (TorrentGrant::EndChange (ticket));
		assert (tunnel->ExecuteControlCommandOnService (removal).stalePage);
		assert (!tunnel->RemoveTorrent (1, true));
		assert (!tunnel->ExecuteControlCommandOnService (resume).success);
		providerFault = true;
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		drain ();
		assert (!file->HasPayloadStorage () && !storage->opens);
		assert (!tunnel->ExecuteControlCommandOnService (resume).success);
		providerFault = false;
		storage->ready = false;
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		drain ();
		assert (!file->HasPayloadStorage () && !storage->opens);
		assert (!tunnel->ExecuteControlCommandOnService (resume).success);
		storage->ready = true;
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		assert (!tunnel->ExecuteControlCommandOnService (recheck).success);
		tunnel->ResumeWithCapacity (torrent);
		assert (torrent->IsStopped ());
		drain ();
		assert (file->HasFinalNameStorage () && !file->IsPart () && storage->opens == 1 && !storage->removes);
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*torrent) && !torrent->GetPiece (0).IsVerified ());
		assert (torrent->Verification ().checked == 1 && torrent->Verification ().errors == 1);
		assert (tunnel->ExecuteControlCommandOnService (resume).success && !torrent->IsStopped ());
		assert (tunnel->ExecuteControlCommandOnService ({ TorrentCommandKind::Pause, 1 }).success);
		drain ();
		// A second document selection probes the new tree. Losing
		// the mapping cannot silently return to the private file.
		torrent->SetError (eTorrentErrorFilesystem);
		ticket = TorrentGrant::BeginChange ();
		assert (ticket && tunnel->PreparePayloadMappingOnService (ticket, 1, revision ()));
		*documents = false;
		assert (TorrentGrant::EndChange (ticket));
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		drain ();
		assert (!tunnel->ExecuteControlCommandOnService (resume).success && file->HasFinalNameStorage ());
		assert (torrent->GetError () == eTorrentErrorFilesystem);
		storage = std::make_shared<AdmissionCountingStorage> ();
		ticket = TorrentGrant::BeginChange ();
		assert (ticket && tunnel->PreparePayloadMappingOnService (ticket, 1, revision ()));
		*documents = true;
		assert (TorrentGrant::EndChange (ticket));
		assert (tunnel->ExecuteControlCommandOnService (recheck).success);
		drain ();
		assert (storage->opens == 1 && !storage->removes && !torrent->GetPiece (0).IsVerified ());
		assert (torrent->GetError () == eTorrentErrorNoError);
		std::ifstream input (path, std::ios::binary);
		std::string preserved;
		assert ((input >> preserved) && preserved == "keep");
		SetTorrentPayloadStorageFactory ({ });

		// A paused magnet can select storage before it owns any files.
		// Only the matching completion permits metadata discovery.
		auto [magnet, id] = tunnel->AddMagnetState ({ Hash (41), "future", { }, true }, true);
		assert (magnet && id > 1 && !magnet->IsValid () && magnet->IsStopped ());
		ticket = TorrentGrant::BeginChange ();
		assert (ticket && tunnel->PreparePayloadMappingOnService (ticket, id, revision ()));
		const TorrentCommand start { TorrentCommandKind::Start, id };
		assert (!tunnel->ExecuteControlCommandOnService (start).success && magnet->IsStopped ());
		assert (TorrentGrant::EndChange (ticket));
		assert (tunnel->ExecuteControlCommandOnService (start).success && !magnet->IsStopped ());
		drain ();
	}

	static void RemovalAdmission ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto tunnel = std::make_shared<TorrentsTunnel> ("removal", destination, dir.path.string (), "", false);
		auto first = std::make_shared<Torrent> (Hash (1));
		auto second = std::make_shared<Torrent> (Hash (2));
		assert (tunnel->InsertTorrent (first).second && tunnel->InsertTorrent (second).second);
		auto retired = std::make_shared<unsigned> (0);
		TorrentGrant::Install ({ },
			[retired] (const std::string & name, const std::string & hash)
			{
				assert (name == "removal" && !TorrentGrant::BeginChange ());
				assert (hash == ToHexString (Hash (*retired + 1)));
				++*retired;
				return true;
			});
		const auto unchanged = [&]
		{
			assert (!first->IsRemoved () && !second->IsRemoved ());
			assert (tunnel->FindTorrentByID (1) == first && tunnel->FindTorrentByID (2) == second);
			assert (tunnel->m_PendingRemovals.empty () && tunnel->m_RemovingTorrents.empty ());
			assert (tunnel->m_PathLeases.size () == 2 && !*retired);
		};
		const auto initial = tunnel->BuildControlSnapshot ({ });
		assert (initial && initial->page.total == 2);
		const auto beforePicker = tunnel->BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (beforePicker && beforePicker->listRevision == initial->page.revision);
		TorrentCommand command { TorrentCommandKind::RemoveAll, 0, true };
		command.listRevision = initial->page.revision;

		// Expired queued work must stay inert after the executor resumes.
		const auto timeout = tunnel->ExecuteControlCommand (command, std::chrono::milliseconds (0));
		assert (!timeout.success && !timeout.uncertain && timeout.message == "command timed out");
		ControlPage abandonedPage { PageSection::List, 0, 0, 1 };
		abandonedPage.order = "id";
		assert (!tunnel->GetControlSnapshot (std::chrono::milliseconds (0), abandonedPage));
		assert (service.poll () >= 2 && !tunnel->m_ListQueries);
		unchanged ();

		// A second reservation fails after the first was prepared. Neither
		// an allocation fault nor a competing owner may publish a prefix.
		FailRegistry (*tunnel, RegistryPoint::Removal, 1, [&] { tunnel->RemoveAllTorrents (true); });
		unchanged ();
		auto conflict = TorrentGrant::Removing ("removal", ToHexString (Hash (2)));
		assert (conflict);
		const auto rejected = tunnel->ExecuteControlCommandOnService (command);
		assert (!rejected.success && !rejected.stalePage);
		service.restart ();
		boost::asio::post (service,
			[&]
			{
				const int ids[] = { 1, 2 };
				assert (!tunnel->RemoveTorrentsFromRpc (ids, false, true));
			});
		service.poll ();
		unchanged ();
		assert (command.listRevision == tunnel->m_ListRevision);
		assert (TorrentGrant::Removing ("removal", ToHexString (Hash (1))));
		conflict.reset ();

		// Editing the storage mapping leaves the numeric IDs untouched.
		// Invalidate both direct commands and each kind of list read.
		auto change = TorrentGrant::BeginChange ();
		assert (change && !TorrentGrant::EndChange (change + 1));
		assert (!tunnel->RemoveTorrent (1, true));
		// Looking up the original row under the change ticket must
		// still see the captured revision. Only completion expires it.
		const auto duringPicker = tunnel->BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (duringPicker && duringPicker->listRevision == beforePicker->listRevision);
		assert (TorrentGrant::EndChange (change));
		const auto afterPicker = tunnel->BuildControlSnapshot ({ PageSection::Detail, 1 });
		assert (afterPicker && afterPicker->listRevision != beforePicker->listRevision);
		assert (tunnel->ExecuteControlCommandOnService (command).stalePage);
		unchanged ();
		ControlPage ranked { PageSection::List, 0, 0, 1 };
		ranked.order = "id";
		const auto ordered = tunnel->BuildControlSnapshot (ranked);
		assert (ordered && ordered->page.cursor && ordered->page.revision != command.listRevision);
		assert (ordered->listRevision == ordered->page.revision && ordered->listRevision == afterPicker->listRevision);
		ranked.cursor = ordered->page.cursor;
		ranked.revision = ordered->page.revision;
		ranked.offset = 1;
		change = TorrentGrant::BeginChange ();
		assert (change && TorrentGrant::EndChange (change));
		const auto expired = tunnel->BuildControlSnapshot (ranked);
		assert (expired && expired->page.stale && expired->torrents.empty ());
		change = TorrentGrant::BeginChange ();
		assert (change && TorrentGrant::EndChange (change));
		const auto updated = tunnel->BuildControlSnapshot ({ PageSection::List, 0, 1, 1, expired->page.revision });
		assert (updated && updated->page.stale && !updated->page.offset && updated->page.total == 2);

		// Hold an admitted command until its caller times out. It must
		// report uncertainty and dispatch cleanup during this one turn.
		command.kind = TorrentCommandKind::Remove;
		command.torrentId = 1;
		command.listRevision = updated->page.revision;
		service.restart ();
		{
			std::promise<void> ready, release;
			auto started = ready.get_future ();
			static std::future<void> resume;
			resume = release.get_future ();
			tunnel->m_RegistryCheckpointForTesting = [] (RegistryPoint point)
			{
				if (point == RegistryPoint::Removal)
					assert (resume.wait_for (std::chrono::seconds (10)) == std::future_status::ready);
			};
			auto work = boost::asio::make_work_guard (service);
			std::jthread worker (
				[&]
				{
					ready.set_value ();
					service.run_one ();
				});
			assert (started.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
			const auto unknown = tunnel->ExecuteControlCommand (command, CONTROL_DEFAULT_TIMEOUT);
			release.set_value ();
			work.reset ();
			worker.join ();
			tunnel->m_RegistryCheckpointForTesting = nullptr;
			assert (!unknown.success && unknown.uncertain && unknown.message == "command outcome unknown");
		}
		assert (tunnel->m_PendingRemovals.empty () && first->IsRemoved ());
		assert (!*retired && !TorrentGrant::BeginChange ());
		assert (tunnel->m_RemovingTorrents.contains (Hash (1)) && tunnel->m_PathLeases.contains (Hash (1)));
		// An unresolved magnet retires its grant without a payload callback.
		tunnel->GetDiskIOService ().poll ();
		assert (*retired == 1 && !tunnel->m_RemovingTorrents.contains (Hash (1)));
		assert (!tunnel->m_PathLeases.contains (Hash (1)));

		// A native caller revokes immediately, then shutdown overtakes
		// the service wake. Join real disk work before observing retirement.
		assert (tunnel->RemoveTorrent (2, false) && second->IsRemoved ());
		assert (tunnel->m_PendingRemovals.size () == 1 && !TorrentGrant::BeginChange ());
		service.stop ();
		tunnel->m_DiskIOService.Start ();
		tunnel->Stop ();
		assert (tunnel->IsStopComplete () && *retired == 2);
		assert (tunnel->m_PendingRemovals.empty () && tunnel->m_RemovingTorrents.empty ());
		assert (tunnel->m_PathLeases.empty ());
		service.restart ();
		service.poll ();
		assert (*retired == 2 && !tunnel->RemoveTorrent (2, false));
		change = TorrentGrant::BeginChange ();
		assert (change && TorrentGrant::EndChange (change));
		assert (!tunnel->ControlGeneration ());

		// An abandoned disk queue cannot retain its own executor through
		// the tunnel. Losing that queue abandons the transient grant only.
		auto abandoned = std::make_shared<TorrentsTunnel> ("removal", destination, dir.path.string (), "", false);
		assert (abandoned->InsertTorrent (std::make_shared<Torrent> (Hash (3))).second);
		assert (abandoned->RemoveTorrent (1, true));
		service.restart ();
		service.poll ();
		assert (abandoned->m_PendingRemovals.empty () && !TorrentGrant::BeginChange ());
		std::weak_ptr<TorrentsTunnel> released = abandoned;
		abandoned.reset ();
		assert (released.expired () && *retired == 2);
		change = TorrentGrant::BeginChange ();
		assert (change && TorrentGrant::EndChange (change));

		// With no disk worker, stop cannot drain a posted deletion. The
		// old handler must stay inert even if the same context runs later.
		auto stopped = std::make_shared<TorrentsTunnel> ("removal", destination, dir.path.string (), "", false);
		const auto hash = Hash (3);
		assert (stopped->InsertTorrent (std::make_shared<Torrent> (hash)).second);
		assert (stopped->RemoveTorrent (1, true));
		service.restart ();
		service.poll ();
		assert (stopped->m_PendingRemovals.empty () && !TorrentGrant::BeginChange ());
		service.stop ();
		stopped->Stop ();
		assert (stopped->IsStopComplete () && !stopped->m_RemovingTorrents.at (hash));
		assert (stopped->m_PathLeases.contains (hash));
		change = TorrentGrant::BeginChange ();
		assert (change && TorrentGrant::EndChange (change));
		const auto state = dir.path / ".openi2pd-state" / (ToHexString (hash) + ".magnet");
		std::filesystem::create_directories (state.parent_path ());
		{
			std::ofstream out (state, std::ios::binary);
			out << "keep";
			assert (out);
		}
		stopped->GetDiskIOService ().restart ();
		assert (stopped->GetDiskIOService ().poll () > 0);
		assert (std::filesystem::file_size (state) == 4 && *retired == 2);
		assert (!stopped->m_RemovingTorrents.at (hash) && stopped->m_PathLeases.contains (hash));
	}

	static void StartupRecoveryFailure ()
	{
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto tunnel = std::make_shared<TorrentsTunnel> (
			"startup-recovery-failure", destination, "/unused-authority", "", false);
		tunnel->m_StartupRecoveryPending.store (true, std::memory_order_release);
		target = static_cast<unsigned> (RegistryPoint::StartupRestoreLimits);
		observed = 0;
		callsBeforeFailure = 0;
		tunnel->m_RegistryCheckpointForTesting = &RegistryFault;
		tunnel->LoadInitialTorrents ();
		for (unsigned pass = 0; pass < 8; ++pass)
		{
			tunnel->GetDiskIOService ().restart ();
			tunnel->GetDiskIOService ().poll ();
			service.restart ();
			service.poll ();
		}
		tunnel->m_RegistryCheckpointForTesting = nullptr;
		assert (observed == 1);
		assert (tunnel->m_StartupError);
		assert (!tunnel->m_StartupRecoveryPending.load (std::memory_order_acquire));
		assert (!tunnel->m_ApplyingRecovery);
		assert (tunnel->m_MagnetRecoveryPause.empty ());
	}

	inline static std::vector<unsigned> initCheckpoints;
	inline static bool initResumeAtInstall = false;
	inline static bool initPayloadBeforeFiles = false;
	inline static bool initPartBeforeFiles = false;
	inline static std::filesystem::path initPathAtInstall;
	inline static std::filesystem::path initPathAfterFiles;
	inline static bool initPayloadAfterFiles = false;
	inline static bool initPartAfterFiles = false;
	static void InitCheckpointHook (TorrentsTunnel::TorrentInitCheckpoint point, const Torrent & torrent)
	{
		initCheckpoints.push_back (static_cast<unsigned> (point));
		const auto & files = torrent.GetFiles ();
		if (point == TorrentsTunnel::TorrentInitCheckpoint::ResumeInstalled)
		{
			initResumeAtInstall = TorrentPeerIDTestAccess::HasResumePersistence (torrent);
			if (!files.empty ())
			{
				initPathAtInstall = files.front ()->GetFullFilePath ();
				initPayloadBeforeFiles = files.front ()->HasPayloadStorage ();
				initPartBeforeFiles = files.front ()->IsPart ();
			}
		}
		else if (point == TorrentsTunnel::TorrentInitCheckpoint::FilesApplied && !files.empty ())
		{
			initPathAfterFiles = files.front ()->GetFullFilePath ();
			initPayloadAfterFiles = files.front ()->HasPayloadStorage ();
			initPartAfterFiles = files.front ()->IsPart ();
		}
	}

	static std::shared_ptr<TorrentsTunnel> MakeInitTunnel (
		boost::asio::io_context & service, std::string_view name, const std::filesystem::path & root)
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		return std::make_shared<TorrentsTunnel> (name, destination, root.string (), "", false);
	}

	static void RegisterTorrent (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, int id)
	{
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents[hash] = torrent;
		tunnel.m_TorrentsByID[id] = torrent;
		tunnel.m_AdminState[hash].loaded = true;
	}

	static void UnregisterTorrent (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, int id)
	{
		const auto hash = torrent->GetInfoHash ();
		tunnel.m_Torrents.erase (hash);
		tunnel.m_TorrentsByID.erase (id);
		tunnel.m_AdminState.erase (hash);
	}

	static void RunInitPlan (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		auto plan = tunnel.BuildTorrentInitPlan (torrent);
		tunnel.CommitTorrentInitPlan (torrent, std::move (plan));
	}

	static void InitPlanBarrierAndResumeOrder ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-barrier", dir.path);
		auto storage = std::make_shared<ProbePayloadStorage> ();
		storage->present.insert ("barrier-root/file.bin");
		SetTorrentPayloadStorageFactory (
			[storage] (const std::string &, const std::string &) -> std::shared_ptr<TorrentPayloadStorage>
			{ return storage; });
		tunnel->m_StorageWorker = std::make_shared<TorrentStorageWorker> ();
		auto torrent
			= Torrent::CreateV1 ("barrier-root", { { "file.bin", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (20) });
		assert (torrent);
		torrent->SetFullPath (dir.path / "barrier-root");
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, true);
		RegisterTorrent (*tunnel, torrent, 1);
		const auto initialPath = torrent->GetFiles ().front ()->GetFullFilePath ();
		assert (initialPath == std::filesystem::path ("file.bin"));
		assert (!torrent->GetFiles ().front ()->HasPayloadStorage ());
		assert (!TorrentPeerIDTestAccess::HasResumePersistence (*torrent));

		initCheckpoints.clear ();
		initResumeAtInstall = false;
		initPayloadBeforeFiles = false;
		initPartBeforeFiles = false;
		initPathAtInstall.clear ();
		initPathAfterFiles.clear ();
		initPayloadAfterFiles = false;
		initPartAfterFiles = true;
		tunnel->m_TorrentInitCheckpointForTesting = &InitCheckpointHook;
		tunnel->InitTorrentFiles (torrent);
		// The disk phase only observes; the service commit is queued.
		assert (initCheckpoints.empty ());
		assert (torrent->GetFiles ().front ()->GetFullFilePath () == initialPath);
		assert (!torrent->GetFiles ().front ()->HasPayloadStorage ());
		assert (TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (TorrentPeerIDTestAccess::CapacityManaged (*torrent));
		assert (storage->opens == 1 && storage->closes == 1);

		service.restart ();
		service.poll ();
		const auto expectedPath = dir.path / "barrier-root" / "file.bin";
		assert (initCheckpoints.size () == 3);
		assert (initCheckpoints[0] == static_cast<unsigned> (TorrentsTunnel::TorrentInitCheckpoint::ResumeInstalled));
		assert (initCheckpoints[1] == static_cast<unsigned> (TorrentsTunnel::TorrentInitCheckpoint::FilesApplied));
		assert (initCheckpoints[2] == static_cast<unsigned> (TorrentsTunnel::TorrentInitCheckpoint::ScratchInstalled));
		assert (
			initResumeAtInstall && !initPayloadBeforeFiles && initPartBeforeFiles && initPathAtInstall == initialPath);
		assert (initPathAfterFiles == expectedPath && initPayloadAfterFiles && !initPartAfterFiles);
		assert (torrent->GetFiles ().front ()->GetFullFilePath () == expectedPath);
		assert (torrent->GetFiles ().front ()->HasPayloadStorage ());
		assert (torrent->GetFiles ().front ()->HasFinalNameStorage ());
		assert (TorrentPeerIDTestAccess::HasResumePersistence (*torrent));
		assert (!TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*torrent));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*torrent));
		assert (tunnel->m_PieceScratch == nullptr);
		assert (tunnel->m_TrackerRequests.Size () == 0);
		tunnel->m_TorrentInitCheckpointForTesting = nullptr;
		UnregisterTorrent (*tunnel, torrent, 1);
		tunnel->m_StorageWorker.reset ();
		SetTorrentPayloadStorageFactory ({ });
	}

	static void InitPlanOwnerLifetime ()
	{
		SetTorrentPayloadStorageFactory ({ });
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-owner", dir.path);
		auto torrent = Torrent::CreateV1 ("owner-root", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (19) });
		assert (torrent);
		torrent->SetFullPath (dir.path / "owner-root");
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, true);
		RegisterTorrent (*tunnel, torrent, 1);
		const auto initialPath = torrent->GetFiles ().front ()->GetFullFilePath ();
		tunnel->InitTorrentFiles (torrent);
		tunnel.reset ();
		service.restart ();
		service.poll ();
		assert (torrent->GetFiles ().front ()->GetFullFilePath () == initialPath);
		assert (!torrent->GetFiles ().front ()->HasPayloadStorage ());
		assert (TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (TorrentPeerIDTestAccess::CapacityManaged (*torrent));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*torrent));
	}

	static void InitPlanEarlyFailures ()
	{
		SetTorrentPayloadStorageFactory ({ });
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-fail", dir.path);
		int id = 1;

		auto contained
			= Torrent::CreateV1 ("fail-contained", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (21) });
		assert (contained);
		contained->SetFullPath (dir.path / ".." / "outside-init");
		TorrentPeerIDTestAccess::SetCapacity (*contained, true, true);
		RegisterTorrent (*tunnel, contained, id++);
		const auto containedInitialPath = contained->GetFiles ().front ()->GetFullFilePath ();
		RunInitPlan (*tunnel, contained);
		assert (contained->GetError () == eTorrentErrorFilesystem);
		assert (!TorrentPeerIDTestAccess::CapacityPending (*contained));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*contained));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*contained));
		assert (!TorrentPeerIDTestAccess::HasResumePersistence (*contained));
		assert (contained->GetFiles ().front ()->GetFullFilePath () == containedInitialPath);
		assert (!contained->GetFiles ().front ()->HasPayloadStorage ());

		auto malformed = std::make_shared<Torrent> (std::string_view ("not-a-torrent"));
		assert (malformed->GetError () == eTorrentErrorMalformedMetaInfo);
		malformed->SetFullPath (dir.path / "malformed-init");
		TorrentPeerIDTestAccess::SetCapacity (*malformed, true, true);
		RegisterTorrent (*tunnel, malformed, id++);
		RunInitPlan (*tunnel, malformed);
		assert (malformed->GetError () == eTorrentErrorMalformedMetaInfo);
		assert (!TorrentPeerIDTestAccess::CapacityPending (*malformed));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*malformed));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*malformed));
		assert (!TorrentPeerIDTestAccess::HasResumePersistence (*malformed));
		assert (malformed->GetFiles ().empty ());

		const auto unsafeResumeDirectory = dir.path / "unsafe-resume.resume";
		std::filesystem::create_directories (unsafeResumeDirectory);
		auto unsafeResume
			= Torrent::CreateV1 ("unsafe-resume", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (22) });
		assert (unsafeResume);
		unsafeResume->SetFullPath (dir.path / "unsafe-resume");
		TorrentPeerIDTestAccess::SetCapacity (*unsafeResume, true, true);
		RegisterTorrent (*tunnel, unsafeResume, id++);
		RunInitPlan (*tunnel, unsafeResume);
		assert (unsafeResume->GetError () == eTorrentErrorFilesystem);
		assert (!TorrentPeerIDTestAccess::CapacityPending (*unsafeResume));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*unsafeResume));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*unsafeResume));
		assert (std::filesystem::is_directory (unsafeResumeDirectory));

#ifndef _WIN32
		const auto linkedPath = dir.path / "hl-root";
		{
			std::ofstream output (linkedPath, std::ios::binary);
			const std::string bytes (MIN_PIECE_LENGTH, '\0');
			output.write (bytes.data (), static_cast<std::streamsize> (bytes.size ()));
		}
		std::error_code linkError;
		std::filesystem::create_hard_link (linkedPath, dir.path / "hl-link", linkError);
		if (!linkError)
		{
			auto hardlink
				= Torrent::CreateV1 ("hl-root", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (23) });
			assert (hardlink);
			hardlink->SetFullPath (linkedPath);
			TorrentPeerIDTestAccess::SetCapacity (*hardlink, true, true);
			RegisterTorrent (*tunnel, hardlink, id++);
			RunInitPlan (*tunnel, hardlink);
			assert (hardlink->GetError () == eTorrentErrorFilesystem);
			assert (!TorrentPeerIDTestAccess::CapacityPending (*hardlink));
			assert (!TorrentPeerIDTestAccess::CapacityManaged (*hardlink));
			assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*hardlink));
		}
#endif
		assert (tunnel->m_TrackerRequests.Size () == 0);
	}

	static void InitPlanStaleInstance ()
	{
		SetTorrentPayloadStorageFactory ({ });
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-stale", dir.path);
		auto first = Torrent::CreateV1 ("stale-root", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (24) });
		auto second = Torrent::CreateV1 ("stale-root", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (24) });
		assert (first && second && first->GetInfoHash () == second->GetInfoHash ());
		first->SetFullPath (dir.path / "slot-a");
		second->SetFullPath (dir.path / "slot-b");
		TorrentPeerIDTestAccess::SetCapacity (*first, true, true);
		TorrentPeerIDTestAccess::SetCapacity (*second, true, false);
		RegisterTorrent (*tunnel, first, 1);
		const auto firstInitialPath = first->GetFiles ().front ()->GetFullFilePath ();
		auto planFirst = tunnel->BuildTorrentInitPlan (first);
		assert (planFirst.files.size () == 1);

		// Replace the registry owner with a same-hash successor before the
		// old plan commits.
		const auto hash = first->GetInfoHash ();
		tunnel->m_Torrents[hash] = second;
		tunnel->m_TorrentsByID[1] = second;
		const auto secondInitialPath = second->GetFiles ().front ()->GetFullFilePath ();
		tunnel->CommitTorrentInitPlan (first, std::move (planFirst));
		assert (first->GetFiles ().front ()->GetFullFilePath () == firstInitialPath);
		assert (!first->GetFiles ().front ()->HasPayloadStorage ());
		assert (!TorrentPeerIDTestAccess::CapacityPending (*first));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*first));
		assert (second->GetFiles ().front ()->GetFullFilePath () == secondInitialPath);
		assert (!second->GetFiles ().front ()->HasPayloadStorage ());
		assert (TorrentPeerIDTestAccess::CapacityPending (*second));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*second));
		assert (!TorrentPeerIDTestAccess::HasResumePersistence (*second));
		assert (second->GetError () == eTorrentErrorNoError);
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*second));

		auto planSecond = tunnel->BuildTorrentInitPlan (second);
		tunnel->CommitTorrentInitPlan (second, std::move (planSecond));
		assert (second->GetFiles ().front ()->GetFullFilePath () == dir.path / "slot-b");
		assert (TorrentPeerIDTestAccess::CapacityManaged (*second));
		assert (TorrentPeerIDTestAccess::CapacityPending (*second));
		assert (TorrentPeerIDTestAccess::AnnounceAfterCapacity (*second));

		auto third = Torrent::CreateV1 ("gen-root", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { Hash (25) });
		assert (third);
		third->SetFullPath (dir.path / "slot-c");
		TorrentPeerIDTestAccess::SetCapacity (*third, true, true);
		RegisterTorrent (*tunnel, third, 2);
		const auto thirdInitialPath = third->GetFiles ().front ()->GetFullFilePath ();
		auto planThird = tunnel->BuildTorrentInitPlan (third);
		++tunnel->m_TransferGeneration;
		tunnel->CommitTorrentInitPlan (third, std::move (planThird));
		assert (third->GetFiles ().front ()->GetFullFilePath () == thirdInitialPath);
		assert (!third->GetFiles ().front ()->HasPayloadStorage ());
		assert (third->GetError () == eTorrentErrorNoError);
		assert (!TorrentPeerIDTestAccess::CapacityPending (*third));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*third));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*third));
	}

	static void InitPlanScratchAndResume ()
	{
		SetTorrentPayloadStorageFactory ({ });
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-scratch", dir.path);
		const size_t large = PieceScratch::Threshold + MIN_PIECE_LENGTH;
		auto torrent = Torrent::CreateV1 ("scratch-root", { { "", large } }, large, { Hash (26) });
		assert (torrent && torrent->GetNumPieces () == 1);
		{
			std::ofstream resume (dir.path / "scratch-root.resume", std::ios::binary);
			const char bit = static_cast<char> (0x80);
			resume.write (&bit, 1);
		}
		torrent->SetFullPath (dir.path / "scratch-root");
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, false);
		RegisterTorrent (*tunnel, torrent, 1);
		const auto initialPath = torrent->GetFiles ().front ()->GetFullFilePath ();
		assert (!torrent->GetPiece (0).HasScratch ());
		assert (!torrent->GetPiece (0).IsComplete ());

		auto plan = tunnel->BuildTorrentInitPlan (torrent);
		assert (plan.scratchRequested);
		assert (plan.resumeBitfield && plan.resumeBitfield->size () == 1 && (*plan.resumeBitfield)[0] == 0x80);
		assert (tunnel->m_PieceScratch == nullptr);
		assert (!torrent->GetPiece (0).HasScratch ());
		assert (!torrent->GetPiece (0).IsComplete ());
		assert (torrent->GetFiles ().front ()->GetFullFilePath () == initialPath);
		assert (!torrent->GetFiles ().front ()->HasPayloadStorage ());
		assert (!TorrentPeerIDTestAccess::HasResumePersistence (*torrent));
		const auto plannedScratch = plan.scratch;
		tunnel->CommitTorrentInitPlan (torrent, std::move (plan));
		assert (torrent->GetFiles ().front ()->GetFullFilePath () == dir.path / "scratch-root");
		assert (torrent->GetFiles ().front ()->IsPart ());
		assert (TorrentPeerIDTestAccess::CapacityManaged (*torrent));
		assert (TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (TorrentPeerIDTestAccess::AnnounceAfterCapacity (*torrent));
		assert (torrent->GetPiece (0).IsComplete ());
		assert (torrent->IsLocalVerificationRequested ());
		if (plannedScratch)
		{
			assert (tunnel->m_PieceScratch == plannedScratch);
			assert (torrent->GetPiece (0).HasScratch ());
			torrent->GetPiece (0).SetScratch ({ });
			assert (!torrent->GetPiece (0).HasScratch () && tunnel->m_PieceScratch == plannedScratch);
			// A paused partial download can still own a private slot.
			// Recheck discards the claim before switching to documents.
			auto partial = Torrent::CreateV1 ("partial", { { "", large } }, large, { Hash (27) });
			assert (partial && partial->GetNumPieces () == 1);
			auto & piece = partial->GetPiece (0);
			piece.SetScratch (plannedScratch);
			assert (piece.HasScratch () && piece.AcquireBlockRequest ());
			partial->SetStopped (true);
			partial->RequestLocalVerification (true, true);
			piece.SetScratch ({ });
			assert (piece.IsVerificationPending () && !piece.HasScratch ());
		}
		else
		{
			assert (tunnel->m_PieceScratch == nullptr);
			assert (!torrent->GetPiece (0).HasScratch ());
		}
	}

	static void InitPlanDocumentCleanup ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "init-doc", dir.path);
		auto storage = std::make_shared<ProbePayloadStorage> ();
		storage->present.insert ("doc-root/present.bin");
		storage->present.insert ("doc-large/file.bin");
		SetTorrentPayloadStorageFactory (
			[storage] (const std::string &, const std::string &) -> std::shared_ptr<TorrentPayloadStorage>
			{ return storage; });
		auto torrent = Torrent::CreateV1 ("doc-root",
			{ { "present.bin", MIN_PIECE_LENGTH }, { "missing.bin", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH,
			{ Hash (27), Hash (28) });
		assert (torrent);
		torrent->SetFullPath (dir.path / "doc-root");
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, true);
		RegisterTorrent (*tunnel, torrent, 1);
		const auto resumePath = dir.path / "doc-root.resume";
		{
			std::ofstream resume (resumePath, std::ios::binary);
			resume.write ("xx", 2);
		}
		const auto initialFirst = torrent->GetFiles ()[0]->GetFullFilePath ();
		auto plan = tunnel->BuildTorrentInitPlan (torrent);
		assert (plan.documentStorage && plan.files.size () == 2);
		assert (plan.files[0].present && !plan.files[1].present);
		assert (plan.removeResume && plan.resumeInvalid && !plan.resumeComplete && !plan.resumeBitfield);
		assert (storage->opens == 2 && storage->closes == 1);
		assert (torrent->GetFiles ()[0]->GetFullFilePath () == initialFirst);
		assert (!torrent->GetFiles ()[0]->HasPayloadStorage ());
		assert (torrent->GetFiles ()[0]->IsPart ());
		assert (TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (std::filesystem::exists (resumePath));
		tunnel->CommitTorrentInitPlan (torrent, std::move (plan));
		assert (torrent->GetFiles ()[0]->GetFullFilePath () == dir.path / "doc-root" / "present.bin");
		assert (torrent->GetFiles ()[1]->GetFullFilePath () == dir.path / "doc-root" / "missing.bin");
		for (const auto & entry : torrent->GetFiles ())
		{
			assert (entry->HasPayloadStorage ());
			assert (entry->HasFinalNameStorage ());
			assert (!entry->IsPart ());
		}
		assert (!TorrentPeerIDTestAccess::CapacityPending (*torrent));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*torrent));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*torrent));
		assert (std::filesystem::exists (resumePath));
		tunnel->GetDiskIOService ().restart ();
		tunnel->GetDiskIOService ().poll ();
		assert (!std::filesystem::exists (resumePath));

		// Final-name SAF storage never opens a POSIX scratch slot even for
		// a piece above the direct-storage threshold.
		const size_t large = PieceScratch::Threshold + MIN_PIECE_LENGTH;
		auto docLarge = Torrent::CreateV1 ("doc-large", { { "file.bin", large } }, large, { Hash (29) });
		assert (docLarge);
		docLarge->SetFullPath (dir.path / "doc-large");
		TorrentPeerIDTestAccess::SetCapacity (*docLarge, true, true);
		RegisterTorrent (*tunnel, docLarge, 2);
		auto largePlan = tunnel->BuildTorrentInitPlan (docLarge);
		assert (largePlan.documentStorage && !largePlan.scratchRequested && !largePlan.scratch);
		tunnel->CommitTorrentInitPlan (docLarge, std::move (largePlan));
		assert (tunnel->m_PieceScratch == nullptr);
		assert (!docLarge->GetPiece (0).HasScratch ());
		assert (!TorrentPeerIDTestAccess::CapacityPending (*docLarge));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*docLarge));
		SetTorrentPayloadStorageFactory ({ });
	}

	static void LimitDefaultsAndAdmission ()
	{
		const TransferLimits defaults;
		assert (defaults.peerCeiling == DEFAULT_MAX_PEERS_PER_TORRENT);
		assert (defaults.maxFilesPerTorrent == DEFAULT_MAX_NUM_TORRENT_FILES);
		assert (DEFAULT_MAX_PEERS_PER_TORRENT == 24);
		assert (DEFAULT_MAX_NUM_TORRENT_FILES == 2000);
		const auto parsed = TransferLimits::Parse ("0", "0", "20");
		assert (parsed && parsed->peerCeiling == DEFAULT_MAX_PEERS_PER_TORRENT
			&& parsed->maxFilesPerTorrent == DEFAULT_MAX_NUM_TORRENT_FILES);
		const auto minimum = TransferLimits::Parse ("0", "0", "20", "1");
		assert (minimum && minimum->maxFilesPerTorrent == 1);
		const auto raisedText = std::to_string (MAX_NUM_TORRENT_FILES);
		const auto raised = TransferLimits::Parse ("0", "0", "20", raisedText);
		assert (raised && raised->maxFilesPerTorrent == MAX_NUM_TORRENT_FILES);
		for (const auto bad : { "", "0", "-1", "10001", "x", "00000000000" })
			assert (!TransferLimits::Parse ("0", "0", "20", bad));
		assert (TorrentFileLimitOrDefault (0) == DEFAULT_MAX_NUM_TORRENT_FILES);
		assert (TorrentFileLimitOrDefault (MAX_NUM_TORRENT_FILES + 1) == DEFAULT_MAX_NUM_TORRENT_FILES);

		TorrentsTunnel defaultTunnel ("limit-default", nullptr, "/unused-authority", "", false);
		assert (defaultTunnel.PeerCeiling () == DEFAULT_MAX_PEERS_PER_TORRENT);
		InitTempDir dir;
		const auto root = dir.path.string ();
		TransferLimits configured;
		configured.peerCeiling = MAX_PEERS_PER_TORRENT;
		configured.maxFilesPerTorrent = 1;
		TorrentsTunnel configuredTunnel (
			"limit-configured", nullptr, root, "", false, "", false, configured);
		assert (configuredTunnel.PeerCeiling () == MAX_PEERS_PER_TORRENT);
		assert (configuredTunnel.m_ConfiguredLimits.maxFilesPerTorrent == 1);
		configuredTunnel.ApplyLimits (configured, false, false);
		assert (configuredTunnel.m_TransferLimits.maxFilesPerTorrent == 1);

		// The configured file cap is enforced before initialization touches
		// files even when a caller constructs a larger Torrent directly.
		auto two = Torrent::CreateV1 (
			"limit-two", { { "a", 1 }, { "b", 1 } }, MIN_PIECE_LENGTH, { Hash (50) }, { }, false, { }, 2);
		assert (two && two->GetFiles ().size () == 2);
		two->SetFullPath (dir.path / "limit-two");
		TorrentPeerIDTestAccess::SetCapacity (*two, true, true);
		RegisterTorrent (configuredTunnel, two, 1);
		auto plan = configuredTunnel.BuildTorrentInitPlan (two);
		assert (plan.error && plan.files.empty ());
		// Build only plans; production always commits the live error plan,
		// which records the filesystem error and releases admission capacity
		// without publishing files.
		configuredTunnel.CommitTorrentInitPlan (two, std::move (plan));
		assert (two->GetError () == eTorrentErrorFilesystem);
		assert (!TorrentPeerIDTestAccess::CapacityPending (*two));
		assert (!TorrentPeerIDTestAccess::CapacityManaged (*two));
		assert (!TorrentPeerIDTestAccess::AnnounceAfterCapacity (*two));
	}

	static void VerificationDiscoveryGate ()
	{
		InitTempDir dir;
		boost::asio::io_context service;
		auto tunnel = MakeInitTunnel (service, "verify-gate", dir.path);
		std::vector<uint8_t> payload (MIN_PIECE_LENGTH);
		for (size_t i = 0; i < payload.size (); ++i) payload[i] = static_cast<uint8_t> ((i * 17 + 3) & 0xFF);
		Torrent::InfoHash digest { };
		SHA1 (payload.data (), payload.size (), digest.data ());
		auto storage = std::make_shared<VerifyingDocumentStorage> ();
		storage->files.emplace ("verify-gate/file.bin", payload);
		SetTorrentPayloadStorageFactory (
			[storage] (const std::string &, const std::string &) -> std::shared_ptr<TorrentPayloadStorage>
			{ return storage; });
		auto torrent = Torrent::CreateV1 (
			"verify-gate", { { "file.bin", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, { digest });
		assert (torrent && torrent->GetNumPieces () == 1);
		torrent->SetAnnounce ("udp://verify-tracker.i2p/announce");
		Torrent::TrackerTiers tiers { { "udp://verify-tracker.i2p/announce" } };
		assert (torrent->SetTrackerTiers (tiers));
		assert (tunnel->AddTracker ("udp://verify-tracker.i2p/announce", true) == 0);
		tunnel->RegisterTorrentTrackers (*torrent, true);
		torrent->SetFullPath (dir.path / "verify-gate");
		TorrentPeerIDTestAccess::SetCapacity (*torrent, true, true);
		RegisterTorrent (*tunnel, torrent, 1);
		auto & status = tunnel->m_AdminState.at (torrent->GetInfoHash ());
		status.initialDiscoveryPending = false;
		status.loaded = true;
		auto plan = tunnel->BuildTorrentInitPlan (torrent);
		assert (plan.documentStorage && plan.files.size () == 1 && plan.files.front ().present);
		tunnel->CommitTorrentInitPlan (torrent, std::move (plan));
		assert (torrent->IsLocalVerificationPending ());
		assert (!torrent->CanAnnounceAvailability (false));
		assert (torrent->CanAnnounceAvailability (true));
		assert (!torrent->IsSwarmSeed ());
		assert (torrent->GetAnnounceProgress ().left > 0 && !torrent->GetAnnounceProgress ().completed);
		assert (!tunnel->CanDiscoverTorrent (torrent));
		assert (status.announceOnWake);
		// DHT discovery and tracker-peer admission also stay gated while
		// local verification withholds availability.
		TorrentsDHT dht (*tunnel, 1234, "");
		assert (dht.IsInitialized ());
		std::vector<i2p::data::IdentHash> dhtPeers (1);
		dhtPeers.front ().Fill (0x5A);
		assert (dht.AdmitTrackerPeers (torrent, dhtPeers, MAX_DHT_TRACKER_ADMIT_PEERS) == 0);
		dht.GetPeersAndAnnounce (torrent);
		assert (dht.GetNumTorrents () == 0);
		// A periodic/discovery retry during hashing must neither announce
		// nor consume the deferred start state.
		tunnel->DiscoverAddedTorrent (torrent);
		assert (status.announceOnWake && tunnel->m_TrackerRequests.Size () == 0);

		// A direct tracker request is refused for every availability/seed
		// state while pending, but explicit stopped cleanup still reaches
		// the tracker.
		auto & tracker = tunnel->m_Trackers[0];
		std::get<2> (tracker) = 0x1234ULL;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 60000;
		std::get<4> (tracker) = 6006;
		tunnel->m_DatagramAnnounceForTesting = &DatagramAnnounceHook;
		datagramHookCalls = 0;
		datagramHookEvents.clear ();
		assert (!tunnel->RequestTracker (0, torrent, eTrackerAnnounceEventStarted));
		assert (!tunnel->RequestTracker (0, torrent, eTrackerAnnounceEventNone));
		assert (!tunnel->RequestTracker (0, torrent, eTrackerAnnounceEventCompleted));
		assert (datagramHookCalls == 0);
		assert (tunnel->RequestTracker (0, torrent, eTrackerAnnounceEventStopped));
		assert (datagramHookCalls == 1 && datagramHookEvent == eTrackerAnnounceEventStopped);
		std::get<2> (tracker) = 0x1234ULL;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 60000;
		std::get<4> (tracker) = 6006;
		datagramHookCalls = 0;
		datagramHookEvents.clear ();

		for (int round = 0; round < 12; ++round)
		{
			tunnel->GetDiskIOService ().restart ();
			while (tunnel->GetDiskIOService ().poll_one ()) { }
			service.restart ();
			while (service.poll_one ()) { }
			if (round > 0 && !torrent->IsLocalVerificationPending () && !status.announceOnWake) break;
		}
		assert (!torrent->IsLocalVerificationPending ());
		assert (!status.announceOnWake);
		assert (tunnel->CanDiscoverTorrent (torrent));
		assert (!datagramHookEvents.empty () && datagramHookEvents.front () == eTrackerAnnounceEventStarted);
		// Drain the completion promotion continuation as well.
		for (int drain = 0; drain < 2; ++drain)
		{
			tunnel->GetDiskIOService ().restart ();
			while (tunnel->GetDiskIOService ().poll_one ()) { }
			service.restart ();
			while (service.poll_one ()) { }
		}
		assert (tunnel->m_TrackerRequests.Size () == 0);
		tunnel->m_DatagramAnnounceForTesting = nullptr;
		tunnel->ReleaseTorrentTrackers (torrent->GetInfoHash ());
		UnregisterTorrent (*tunnel, torrent, 1);
		SetTorrentPayloadStorageFactory ({ });
	}

	static void CreationWebSeedAdmission ()
	{
		TorrentsTunnel tunnel ("creation-web", nullptr, "/unused-authority", "", false);
		TorrentCommand badUrl { TorrentCommandKind::Create, 0, false, "payload" };
		badUrl.createWebSeeds = { "http://user:secret@seed.i2p/files" };
		auto result = tunnel.QueueTorrentCreation (badUrl);
		assert (!result.success && result.message == "invalid creation web seeds");
		assert (result.message.find ("secret") == std::string::npos);
		TorrentCommand duplicate { TorrentCommandKind::Create, 0, false, "payload" };
		duplicate.createWebSeeds = { "http://seed.i2p/files", "http://seed.i2p/files" };
		result = tunnel.QueueTorrentCreation (duplicate);
		assert (!result.success && result.message == "invalid creation web seeds");
		TorrentCommand privateSeed { TorrentCommandKind::Create, 0, false, "payload" };
		privateSeed.createPrivate = true;
		privateSeed.createWebSeeds = { "http://seed.i2p/files" };
		result = tunnel.QueueTorrentCreation (privateSeed);
		assert (!result.success && result.message == "invalid creation web seeds");
		TorrentCommand validSeedsNoSource { TorrentCommandKind::Create, 0, false, "" };
		validSeedsNoSource.createWebSeeds = { "http://seed.i2p/files" };
		result = tunnel.QueueTorrentCreation (validSeedsNoSource);
		assert (!result.success && result.message.find ("source must be") != std::string::npos);
	}

	static void LayeredLimits ()
	{
		const LayeredTransferLimits defaults;
		assert (!defaults.Limited () && !defaults.torrentDownloadKiB && !defaults.torrentUploadKiB
			&& !defaults.peerDownloadKiB && !defaults.peerUploadKiB);
		const auto absent = LayeredTransferLimits::Parse ("0", "0", "0", "0");
		assert (absent && !absent->Limited ());
		const auto configured = LayeredTransferLimits::Parse ("16", "8", "4", "2");
		assert (configured && configured->torrentDownloadKiB == 16 && configured->torrentUploadKiB == 8
			&& configured->peerDownloadKiB == 4 && configured->peerUploadKiB == 2);
		const auto maxed = LayeredTransferLimits::Parse ("1048576", "1048576", "1048576", "1048576");
		assert (maxed && maxed->torrentDownloadKiB == LayeredTransferLimits::MaxKiB
			&& maxed->torrentUploadKiB == LayeredTransferLimits::MaxKiB
			&& maxed->peerDownloadKiB == LayeredTransferLimits::MaxKiB
			&& maxed->peerUploadKiB == LayeredTransferLimits::MaxKiB);
		for (const auto & bad : { std::array<std::string_view, 4> { "", "0", "0", "0" },
				 std::array<std::string_view, 4> { "0", "-1", "0", "0" },
				 std::array<std::string_view, 4> { "0", "0", "10x", "0" },
				 std::array<std::string_view, 4> { "0", "0", "0", "1048577" },
				 std::array<std::string_view, 4> { "00000000000", "0", "0", "0" } })
			assert (!LayeredTransferLimits::Parse (bad[0], bad[1], bad[2], bad[3]));

		// Existing session limits and limits-v1 stay unchanged.
		const TransferLimits sessionDefaults;
		assert (!sessionDefaults.downloadKiB && !sessionDefaults.uploadKiB && sessionDefaults.uploadSlots == 20);
		assert (TransferLimits::RecordSize == 11);
		const auto encoded = sessionDefaults.Encode ();
		assert (encoded.size () == TransferLimits::RecordSize);
		const auto decoded = TransferLimits::Decode (encoded);
		assert (decoded && decoded->downloadKiB == 0 && decoded->uploadKiB == 0
			&& decoded->uploadSlots == sessionDefaults.uploadSlots);

		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		TransferLimits sessionLimits;
		sessionLimits.uploadSlots = 20;
		LayeredTransferLimits layered;
		layered.torrentDownloadKiB = 16;
		layered.torrentUploadKiB = 16;
		layered.peerDownloadKiB = 8;
		layered.peerUploadKiB = 4;
		auto tunnel = std::make_shared<TorrentsTunnel> (
			"layered-limits", owner, "/unused-authority", "", false, "", false, sessionLimits, false, layered);
		assert (tunnel->m_ConfiguredLayeredLimits.Limited ());
		assert (tunnel->m_ConfiguredLayeredLimits.torrentDownloadKiB == 16
			&& tunnel->m_ConfiguredLayeredLimits.torrentUploadKiB == 16
			&& tunnel->m_ConfiguredLayeredLimits.peerDownloadKiB == 8
			&& tunnel->m_ConfiguredLayeredLimits.peerUploadKiB == 4);
		assert (tunnel->m_ConfiguredLimits.downloadKiB == 0 && tunnel->m_ConfiguredLimits.uploadKiB == 0);
		auto torrent = Torrent::CreateV1 ("layered-test", { { "", 8 } }, MIN_PIECE_LENGTH, { Hash (9) });
		assert (torrent && torrent->IsValid ());
		tunnel->m_Torrents.emplace (torrent->GetInfoHash (), torrent);
		tunnel->m_TorrentsByID.emplace (1, torrent);
		tunnel->ConfigureTorrentLayeredLimits (*torrent);
		assert (TorrentPeerIDTestAccess::LayeredDownloadLimited (*torrent));
		assert (TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		assert (TorrentPeerIDTestAccess::ChargeLayeredDownload (*torrent, REQUEST_BLOCK_SIZE));
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));

		// Runtime session edits and failed persistence never rewrite the
		// config-only layered state or reset its credit.
		TorrentCommand limits { TorrentCommandKind::SetLimits };
		limits.downloadKiB = 8;
		limits.uploadKiB = 8;
		limits.uploadSlots = 20;
		limits.maxPeersPerTorrent = MAX_PEERS_PER_TORRENT;
		limits.policyRevision = tunnel->m_LimitsRevision;
		assert (tunnel->ExecuteControlCommandOnService (limits).success);
		assert (tunnel->m_TransferLimits.downloadKiB == 8 && tunnel->m_TransferLimits.uploadKiB == 8);
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		assert (tunnel->m_ConfiguredLayeredLimits.torrentDownloadKiB == 16
			&& tunnel->m_ConfiguredLayeredLimits.peerDownloadKiB == 8);
		auto snapshot = tunnel->BuildControlSnapshot ({ PageSection::Session });
		assert (snapshot && snapshot->session.downloadKiB == 8 && snapshot->session.uploadKiB == 8);
		limits.persistLimits = true;
		limits.downloadKiB = 16;
		limits.uploadKiB = 16;
		limits.policyRevision = snapshot->session.limitsRevision;
		assert (tunnel->ExecuteControlCommandOnService (limits).success);
		assert (tunnel->m_LimitsWrite && tunnel->m_TransferLimits.downloadKiB == 8);
		tunnel->m_LimitsWrite->store (-1);
		tunnel->RunTransfers ();
		assert (tunnel->m_LimitsError && tunnel->m_TransferLimits.downloadKiB == 8);
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		assert (tunnel->m_ConfiguredLayeredLimits.torrentDownloadKiB == 16);
		limits.policyRevision = tunnel->m_LimitsRevision;
		assert (tunnel->ExecuteControlCommandOnService (limits).success);
		tunnel->m_LimitsWrite->store (1);
		tunnel->RunTransfers ();
		assert (tunnel->m_LimitsPersisted && tunnel->m_TransferLimits.downloadKiB == 16);
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		tunnel->RestoreLimits (std::string ("invalid"));
		assert (tunnel->m_LimitsConfigured && tunnel->m_LimitsError);
		assert (tunnel->m_ConfiguredLayeredLimits.peerDownloadKiB == 8);
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		tunnel->RestoreLimits (std::string { });
		assert (tunnel->m_LimitsConfigured && !tunnel->m_LimitsError);
		assert (tunnel->m_TransferLimits.downloadKiB == 0);
		assert (!TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		// Stop resets per-torrent credit at the configured layered rate.
		torrent->SetStopped (true);
		assert (TorrentPeerIDTestAccess::LayeredDownloadLimited (*torrent));
		assert (TorrentPeerIDTestAccess::LayeredDownloadReady (*torrent));
		tunnel->m_Torrents.clear ();
		tunnel->m_TorrentsByID.clear ();
		tunnel->m_AdminState.clear ();
	}

	static void PaddingFiles ()
	{
		const auto file = [] (std::string_view path, size_t length, bool padding)
		{
			std::string fields ("d");
			if (padding) fields += "4:attr1:p";
			fields += "6:lengthi" + std::to_string (length) + "e";
			fields += "4:pathl" + CreateByteString (path) + "e";
			fields += "e";
			return fields;
		};
		const auto makeTorrent = [&] (std::string_view name, const std::vector<std::string> & files, size_t pieces)
		{
			std::string list ("l");
			for (const auto & entry : files) list += entry;
			list += "e";
			const std::string hashes (pieces * SHA_DIGEST_LENGTH, 'A');
			const auto info = "d5:files" + list + "4:name" + CreateByteString (name) + "12:piece lengthi16384e6:pieces"
				+ std::to_string (hashes.size ()) + ":" + hashes + "e";
			return "d4:info" + info + "e";
		};
		boost::asio::io_context service;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
		auto storage = std::make_shared<AdmissionCountingStorage> ();
		SetTorrentPayloadStorageFactory (
			[storage] (const std::string &, const std::string &) -> std::shared_ptr<TorrentPayloadStorage>
			{ return storage; });
		auto tunnel = std::make_shared<TorrentsTunnel> ("padding-init", destination, "/unused-authority", "", false);

		const auto onlyPaddingContent = makeTorrent ("padding-only", { file ("padding.bin", 16384, true) }, 1);
		auto onlyPadding = std::make_shared<Torrent> (onlyPaddingContent);
		assert (onlyPadding->IsValid () && onlyPadding->GetNumPieces () == 1);
		assert (onlyPadding->GetFiles ().size () == 1 && onlyPadding->GetFiles ().front ()->IsPadding ());
		onlyPadding->SetFullPath ("/unused-authority/padding-only");
		RegisterTorrent (*tunnel, onlyPadding, 1);
		RunInitPlan (*tunnel, onlyPadding);
		auto padding = onlyPadding->GetFiles ().front ();
		assert (padding->IsPadding ());
		assert (!padding->HasPayloadStorage ());
		assert (padding->GetFullFilePath () == std::filesystem::path ("/unused-authority/padding-only/padding.bin"));
		assert (storage->opens == 0 && storage->removes == 0);
		assert (onlyPadding->GetError () == eTorrentErrorNoError);
		const auto fragments = onlyPadding->GetPieceFileFragments (0);
		assert (fragments.size () == 1 && fragments.front ().file == padding && fragments.front ().fileOffset == 0
			&& fragments.front ().fragmentOffset == 0 && fragments.front ().fragmentSize == 16384);
		UnregisterTorrent (*tunnel, onlyPadding, 1);

		const auto mixedContent
			= makeTorrent ("padding-mixed", { file ("real.bin", 16384, false), file ("padding.bin", 16384, true) }, 2);
		auto mixed = std::make_shared<Torrent> (mixedContent);
		assert (mixed->IsValid () && mixed->GetFiles ().size () == 2);
		mixed->SetFullPath ("/unused-authority/padding-mixed");
		RegisterTorrent (*tunnel, mixed, 1);
		RunInitPlan (*tunnel, mixed);
		assert (storage->opens == 1); // Only real.bin is probed, never padding.bin.
		for (const auto & entry : mixed->GetFiles ())
		{
			if (entry->IsPadding ())
				assert (!entry->HasPayloadStorage ());
			else
				assert (entry->HasPayloadStorage ());
		}
		const auto snapshot = tunnel->BuildControlSnapshot ({ PageSection::Files, 1, 0, 16 });
		assert (snapshot && snapshot->torrents.size () == 1);
		const auto & files = snapshot->torrents.front ().files;
		assert (files.size () == 2);
		assert (files[0].name == "padding-mixed/real.bin" && files[0].length == 16384);
		assert (files[1].name == "padding-mixed/padding.bin" && files[1].length == 16384);
		tunnel->m_TorrentsByID.clear ();
		tunnel->m_Torrents.clear ();
		tunnel->m_AdminState.clear ();
		SetTorrentPayloadStorageFactory ({ });
	}
};
}

int main ()
{
	i2p::torrents::TorrentAdmissionTestAccess::Trackers ();
	i2p::torrents::TorrentAdmissionTestAccess::TrackerDeadlineHelpers ();
	i2p::torrents::TorrentAdmissionTestAccess::HttpTrackerDeadlineFlow ();
	i2p::torrents::TorrentAdmissionTestAccess::DatagramTrackerDeadlineFlow ();
	i2p::torrents::TorrentAdmissionTestAccess::PrivateHashes ();
	i2p::torrents::TorrentAdmissionTestAccess::Tokens ();
	i2p::torrents::TorrentAdmissionTestAccess::StartupRecoveryFailure ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanBarrierAndResumeOrder ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanOwnerLifetime ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanEarlyFailures ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanStaleInstance ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanScratchAndResume ();
	i2p::torrents::TorrentAdmissionTestAccess::InitPlanDocumentCleanup ();
	i2p::torrents::TorrentAdmissionTestAccess::LimitDefaultsAndAdmission ();
	i2p::torrents::TorrentAdmissionTestAccess::VerificationDiscoveryGate ();
	i2p::torrents::TorrentAdmissionTestAccess::CreationWebSeedAdmission ();
	i2p::torrents::TorrentAdmissionTestAccess::LayeredLimits ();
	i2p::torrents::TorrentAdmissionTestAccess::PaddingFiles ();
	i2p::torrents::TorrentAdmissionTestAccess::MagnetRemovalReview ();
	i2p::torrents::TorrentAdmissionTestAccess::LoadingSettingsTransferGate ();
	i2p::torrents::TorrentAdmissionTestAccess::QueuedTransferOwnership ();
	i2p::torrents::TorrentAdmissionTestAccess::PayloadMappingReview ();
	i2p::torrents::TorrentAdmissionTestAccess::RemovalAdmission ();
}
