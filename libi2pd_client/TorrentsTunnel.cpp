/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsTunnel.
 *
 * Starts and supervises the torrent engine: it loads torrents and
 * resume or administrative state from a confined directory, runs
 * tracker and DHT announce, reconnect and keep-alive timers, connects
 * peers and marshals control commands onto the service thread. Disk I/O
 * and hashing run on a separate worker and every path is checked to
 * stay within the torrents directory.
 *
 */

#ifndef NO_TORRENTS

#include <array>
#include <chrono>
#include <openssl/rand.h>
#include <fstream>
#include <utility>
#include <future>
#include <functional>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <exception>
#include <limits>
#include <system_error>
#include <type_traits>
#include <boost/algorithm/string.hpp>
#include <boost/algorithm/hex.hpp>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include "Log.h"
#include "FS.h"
#include "Timestamp.h"
#include "I2PEndian.h"
#include "AddressBook.h"
#include "Base.h"
#include "ClientContext.h"
#include "Modern.h"
#include "TorrentsTunnel.h"
#include "TorrentGrant.h"
#include "TorrentsCreator.h"
#include "../privsep/TorrentStorageInbox.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace i2p
{
namespace torrents
{
	namespace
	{
		std::mutex payloadFactoryMutex;
		TorrentPayloadStorageFactory payloadFactory;
		constexpr uint64_t WEB_SEED_PERMANENT_RETRY = std::numeric_limits<uint64_t>::max ();

		// Different grants or mount paths may name the same root.
		// Share a comparison key for its lifetime. This key is
		// never used to open, create, or delete files.
		std::shared_ptr<const std::filesystem::path> ReservationRoot (const std::filesystem::path & root)
		{
			using Path = std::filesystem::path;
			using Identity = std::pair<uint64_t, uint64_t>;
			std::error_code ec;
			auto absolute = std::filesystem::absolute (root.empty () ? Path (".") : root, ec);
			if (ec) return { };
			auto canonical = std::filesystem::weakly_canonical (absolute, ec);
			if (ec || canonical.empty ()) return { };
			auto key = std::make_shared<const Path> (std::move (canonical));
			Identity id;
#ifdef _WIN32
			HANDLE directory = CreateFileW (absolute.c_str (), FILE_READ_ATTRIBUTES,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (directory == INVALID_HANDLE_VALUE)
			{
				const auto code = GetLastError ();
				if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return key;
				return { };
			}
			BY_HANDLE_FILE_INFORMATION info { };
			const bool ok = GetFileInformationByHandle (directory, &info) != 0;
			CloseHandle (directory);
			if (!ok || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
				return { };
			id = { info.dwVolumeSerialNumber, (uint64_t (info.nFileIndexHigh) << 32) | info.nFileIndexLow };
#else
			struct stat info { };
			if (::lstat (absolute.c_str (), &info))
			{
				if (errno == ENOENT) return key;
				return { };
			}
			if (!S_ISDIR (info.st_mode)) return { };
			id = { static_cast<uint64_t> (info.st_dev), static_cast<uint64_t> (info.st_ino) };
#endif
			static std::mutex mutex;
			static std::map<Identity, std::weak_ptr<const Path>> keys;
			std::lock_guard lock (mutex);
			std::erase_if (keys, [] (const auto & item) { return item.second.expired (); });
			auto & entry = keys[id];
			if (auto active = entry.lock ()) return active;
			entry = key;
			return key;
		}

		std::string PeerFlags (const PeerConnection & peer)
		{
			std::string flags;
			if (peer.IsDownloading ())
				flags.push_back ('D');
			else if (peer.IsInterested ())
				flags.push_back ('d');
			else if (!peer.IsChoked ())
				flags.push_back ('K');
			if (peer.IsUploading ())
				flags.push_back ('U');
			else if (peer.IsRemoteInterested ())
				flags.push_back ('u');
			else if (!peer.IsRemoteChoked ())
				flags.push_back ('?');
			switch (peer.GetOrigin ())
			{
			case ePeerConnectionOriginIncoming: flags.push_back ('I'); break;
			case ePeerConnectionOriginPEX: flags.push_back ('X'); break;
			case ePeerConnectionOriginDHT: flags.push_back ('H'); break;
			default: break;
			}
			return flags;
		}

		std::string PeerClientName (const PeerConnection::PeerID & peerID)
		{
			if (peerID.size () >= 6 && !memcmp (peerID.data (), "-I2PD-", 6)) return "i2pd";
			std::string name = "Unknown (";
			for (auto ch : peerID) name.push_back (std::isprint (static_cast<unsigned char> (ch)) ? ch : '?');
			name.push_back (')');
			return name;
		}

		int ClampToInt (size_t value)
		{
			return static_cast<int> (std::min (value, static_cast<size_t> (std::numeric_limits<int>::max ())));
		}

		bool IsI2PTrackerURL (const i2p::http::URL & url)
		{
			return (url.schema == "http" || url.schema == "udp") && IsI2PTrackerHost (url.host) && url.user.empty ()
				&& url.pass.empty () && !url.ipv6;
		}

		// Percent-encodes a query value. The tracker query is assembled by
		// URL::create_query(), which does not encode parameters, so a peer id
		// with reserved bytes would otherwise corrupt the request.
		std::string PercentEncode (std::string_view value)
		{
			static constexpr char hex[] = "0123456789ABCDEF";
			std::string out;
			out.reserve (value.size () * 3);
			for (const unsigned char ch : value)
			{
				if (std::isalnum (ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~')
					out.push_back (static_cast<char> (ch));
				else
				{
					out.push_back ('%');
					out.push_back (hex[ch >> 4]);
					out.push_back (hex[ch & 0x0F]);
				}
			}
			return out;
		}
	}

	class RawDatagramAdmission final : public std::enable_shared_from_this<RawDatagramAdmission>
	{
	public:
		static constexpr size_t MaxFrames = MAX_PENDING_RAW_DATAGRAMS;
		static constexpr size_t MaxBytes = MAX_PENDING_RAW_DATAGRAM_BYTES;
		static_assert (MaxFrames <= 0xFFFF);
		static_assert (MaxBytes <= (std::numeric_limits<uint64_t>::max () >> 16));

		class Reservation
		{
		public:
			Reservation () = default;
			Reservation (const Reservation &) = delete;
			Reservation & operator= (const Reservation &) = delete;
			Reservation (Reservation && other) noexcept
				: m_Owner (std::move (other.m_Owner))
				, m_Bytes (std::exchange (other.m_Bytes, 0))
			{
			}
			Reservation & operator= (Reservation && other) noexcept
			{
				if (this == &other) return *this;
				Release ();
				m_Owner = std::move (other.m_Owner);
				m_Bytes = std::exchange (other.m_Bytes, 0);
				return *this;
			}
			~Reservation () { Release (); }
			explicit operator bool () const noexcept { return m_Owner && m_Bytes; }
			void Release () noexcept
			{
				if (m_Owner && m_Bytes) m_Owner->Release (m_Bytes);
				m_Bytes = 0;
				m_Owner.reset ();
			}

		private:
			friend class RawDatagramAdmission;
			Reservation (std::shared_ptr<RawDatagramAdmission> owner, size_t bytes)
				: m_Owner (std::move (owner))
				, m_Bytes (bytes)
			{
			}
			std::shared_ptr<RawDatagramAdmission> m_Owner;
			size_t m_Bytes = 0;
		};

		Reservation TryReserve (size_t bytes)
		{
			if (!bytes || bytes > MaxBytes)
			{
				m_Dropped.fetch_add (1, std::memory_order_relaxed);
				return { };
			}
			const auto self = shared_from_this ();
			uint64_t state = m_State.load (std::memory_order_relaxed);
			for (;;)
			{
				const size_t frames = static_cast<size_t> (state & 0xFFFF);
				const size_t pendingBytes = static_cast<size_t> (state >> 16);
				if (frames >= MaxFrames || pendingBytes > MaxBytes - bytes)
				{
					m_Dropped.fetch_add (1, std::memory_order_relaxed);
					return { };
				}
				const uint64_t next
					= (static_cast<uint64_t> (pendingBytes + bytes) << 16) | static_cast<uint64_t> (frames + 1);
				if (m_State.compare_exchange_weak (state, next, std::memory_order_acq_rel, std::memory_order_relaxed))
				{
					m_Accepted.fetch_add (1, std::memory_order_relaxed);
					return Reservation (self, bytes);
				}
			}
		}

		void RecordFailure () noexcept { m_Failed.fetch_add (1, std::memory_order_relaxed); }
		void RecordDispatched () noexcept { m_Dispatched.fetch_add (1, std::memory_order_relaxed); }

		TorrentRawDatagramStats Snapshot () const
		{
			const auto state = m_State.load (std::memory_order_relaxed);
			TorrentRawDatagramStats stats;
			stats.pendingFrames = static_cast<size_t> (state & 0xFFFF);
			stats.pendingBytes = static_cast<size_t> (state >> 16);
			stats.accepted = m_Accepted.load (std::memory_order_relaxed);
			stats.dropped = m_Dropped.load (std::memory_order_relaxed);
			stats.failed = m_Failed.load (std::memory_order_relaxed);
			stats.dispatched = m_Dispatched.load (std::memory_order_relaxed);
			return stats;
		}

	private:
		void Release (size_t bytes) noexcept
		{
			uint64_t state = m_State.load (std::memory_order_relaxed);
			for (;;)
			{
				const size_t frames = static_cast<size_t> (state & 0xFFFF);
				const size_t pendingBytes = static_cast<size_t> (state >> 16);
				if (!frames || pendingBytes < bytes) return;
				const uint64_t next
					= (static_cast<uint64_t> (pendingBytes - bytes) << 16) | static_cast<uint64_t> (frames - 1);
				if (m_State.compare_exchange_weak (state, next, std::memory_order_acq_rel, std::memory_order_relaxed))
					return;
			}
		}

		std::atomic<uint64_t> m_State { 0 };
		std::atomic<uint64_t> m_Accepted { 0 };
		std::atomic<uint64_t> m_Dropped { 0 };
		std::atomic<uint64_t> m_Failed { 0 };
		std::atomic<uint64_t> m_Dispatched { 0 };
	};

	std::string PercentEncodeQueryValue (std::string_view value)
	{
		return PercentEncode (value);
	}

	TorrentsTunnel::TorrentsTunnel (std::string_view name,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, std::string_view torrentsDir,
		std::string_view trackers, bool dht, std::string_view dhtFileName, bool isolatedStorage, TransferLimits limits,
		bool dedicatedTransient, LayeredTransferLimits layeredLimits, TrackerPolicyMode trackerPolicy,
		bool openTrackers)
		: i2p::client::I2PService (localDestination)
		, m_Name (name)
		, m_TorrentsDir (torrentsDir)
		, m_ReservationRoot (ReservationRoot (m_TorrentsDir))
		, m_TrackerPolicyMode (trackerPolicy)
		, m_OpenTrackers (openTrackers)
		, m_TrackerRequestsCheckTimer (GetService ())
		, m_KeepAliveCheckTimer (GetService ())
		, m_ReconnectCheckTimer (GetService ())
		, m_TorrentsStatusUpdateTimer (GetService ())
		, m_TransferTimer (GetService ())
		, m_ConfiguredLimits (limits)
		, m_ConfiguredLayeredLimits (layeredLimits)
		, m_TransferLimits (limits)
		, m_DownloadBudget (limits.downloadKiB)
		, m_UploadBudget (limits.uploadKiB)
	{
		m_RawDatagramAdmission = std::make_shared<RawDatagramAdmission> ();
		m_IdleCapable = dedicatedTransient && !dht;
		m_UseIsolatedStorage = isolatedStorage;
		m_PeerCeiling.store (std::clamp<size_t> (limits.peerCeiling, 1, MAX_PEERS_PER_TORRENT));
		if (!trackers.empty ())
		{
			// parse param
			std::vector<std::string> trackersList;
			boost::split (trackersList, trackers, boost::is_any_of (","), boost::token_compress_on);
			// exclude duplicates
			std::unordered_map<i2p::data::IdentHash, i2p::http::URL> hosts;
			for (const auto & it : trackersList)
			{
				if (hosts.size () >= MAX_NUM_TRACKERS)
				{
					LogPrint (eLogWarning, "TorrentsTunnel: Ignoring trackers above the limit ", MAX_NUM_TRACKERS);
					break;
				}
				if (it.size () > MAX_TRACKER_ANNOUNCE_LENGTH) continue;
				i2p::http::URL url (it);
				if (!IsI2PTrackerURL (url))
				{
					LogPrint (eLogInfo, "TorrentsTunnel: Rejecting non-I2P tracker host ", url.host);
					continue;
				}
				auto address = i2p::client::context.GetAddressBook ().GetAddress (url.host);
				if (address && address->IsIdentHash ())
				{
					auto [it1, inserted] = hosts.emplace (address->identHash, url);
					if (!inserted && url.schema == "udp" && it1->second.schema == "http")
						it1->second = url; // replace http address by udp address
				}
				else
					LogPrint (eLogInfo, "TorrentsTunnel: Unexepcted tracker host ", url.host);
			}
			// create common trackers
			for (const auto & it : hosts)
			{
				m_Trackers.emplace_back (TrackerInfo { it.second, true, 0, 0, 0, 0 });
				m_TrackerSlots.emplace_back (TrackerSlotState { 0, true, m_NextTrackerGeneration++ });
			}
		}
		if (dht)
		{
			auto candidate = std::make_unique<TorrentsDHT> (*this,
				TORRENT_PORT + (localDestination ? localDestination->GetRng () () % (65535 - TORRENT_PORT - 1) : 1),
				dhtFileName);
			if (candidate->IsInitialized ()) m_DHT = std::move (candidate);
		}
	}

	TorrentsTunnel::~TorrentsTunnel ()
	{
		RevokeInboundAccepts ();
		ResetTrackerReceiver ();
		// Normally Stop() has already run on the service thread. The
		// destructor cannot call shared_from_this() to marshal another
		// teardown, but it must still join the disk worker: a joinable
		// std::thread would otherwise call std::terminate. Everything else is
		// owned by the service object and is released by the base destructor.
		if (!m_Stopping.load (std::memory_order_acquire))
		{
			LogPrint (eLogWarning, "TorrentsTunnel: destroyed without a completed Stop(); joining disk I/O only");
			m_DiskIOService.Stop ();
		}
	}

	void TorrentsTunnel::Start ()
	{
		++m_TransferGeneration;
		RevokeInboundAccepts ();
		{
			std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
			m_InboundAcceptStopped = false;
		}
		{
			std::lock_guard<std::mutex> stopLock (m_StopCompletionMutex);
			m_StopCompletion = std::make_shared<StopCompletion> ();
		}
		m_Stopping.store (false, std::memory_order_release);
		ResetAllTrackerPolicies ();
		StartPeerDials ();
		m_StartupAt = i2p::util::GetMonotonicSeconds ();
		m_HistoryDefault = false;
		m_StartupWrite.reset ();
		m_LimitsWrite.reset ();
		m_RecoveryOutstanding = false;
		m_StartupRevision = NextPageRevision ();
		m_StartupRecoveryPending.store (true);
		auto failStart = [this] (std::string_view message, const std::string & error)
		{
			LogPrint (eLogError, message, error);
			// Startup is a storage transaction too: revoke partial child
			// authority and release both workers before returning. A failed
			// Start must not leave a running worker that a later Stop() cannot
			// reach because m_Stopping is already set.
			RevokeInboundAccepts ();
			if (m_DHTStorageWorker)
			{
				m_DHTStorageWorker->Stop ();
				m_DHTStorageWorker.reset ();
			}
			if (m_StorageWorker)
			{
				m_StorageWorker->Stop ();
				m_StorageWorker.reset ();
			}
			m_StartupRecoveryPending.store (false, std::memory_order_release);
			m_StartupError = true;
			m_Stopping.store (true, std::memory_order_release);
			// No disk worker can complete an admitted removal. Release
			// transient grants while retaining the path and hash quarantine.
			AbandonRemovals ();
		};
		if (m_UseIsolatedStorage)
		{
			std::string error;
			m_StorageWorker = std::make_shared<TorrentStorageWorker> ();
			if (!CreateDirectoriesWithinRootNoFollow (m_TorrentsDir, { })
				|| !m_StorageWorker->Start (m_TorrentsDir, error))
			{
				failStart ("TorrentsTunnel: Required isolated storage failed: ", error);
				return;
			}
		}

		if (m_DHT && m_UseIsolatedStorage)
		{
			const auto root = std::filesystem::path (i2p::fs::GetDataDir ()) / "torrents";
			std::string error;
			m_DHTStorageWorker = std::make_shared<TorrentStorageWorker> ();
			if (!CreateDirectoriesWithinRootNoFollow (root, { }) || !m_DHTStorageWorker->Start (root, error))
			{
				failStart ("TorrentsTunnel: Required DHT storage failed: ", error);
				return;
			}
			m_DHT->SetPersistence (
				[worker = m_DHTStorageWorker, root] (const auto & path, auto & bytes, auto & error)
				{
					auto name = path.lexically_relative (root);
					return worker->AuthorizeDHTMetadata (name, error) && worker->ReadMetadata (name, bytes, error);
				},
				[worker = m_DHTStorageWorker, root] (const auto & path, auto bytes, auto & error)
				{
					auto name = path.lexically_relative (root);
					return worker->AuthorizeDHTMetadata (name, error) && worker->ReplaceMetadata (name, bytes, error);
				});
		}

		i2p::client::I2PService::Start ();
		m_DiskIOService.Start ();
		auto localDestination = GetLocalDestination ();
		if (!localDestination) return;
		auto dgramDest = localDestination->CreateDatagramDestination (true, i2p::datagram::eDatagramV1); // V1 for DHT
		if (m_DHT) m_DHT->Start ();
		// Loading persisted DHT state can change both KRPC ports.
		// Reserve the independent tracker port only afterwards.
		RegisterRawDatagramReceiver (dgramDest);

		Accept ();
		LoadInitialTorrents ();

		ScheduleTrackerRequestsCheck ();
		ScheduleReconnectCheck ();
		ScheduleKeepAliveCheck ();
		ScheduleStatusUpdate ();
		const std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		boost::asio::post (GetService (),
			[owner, generation = m_TransferGeneration.load ()]
			{
				const auto self = owner.lock ();
				if (!self || generation != self->m_TransferGeneration.load ()) return;
				// A native removal may have preceded the first service run.
				self->DispatchRemovals ();
				self->ScheduleTransfers (self->m_DownloadBudget.Limited () || self->m_UploadBudget.Limited ()
					|| self->m_ConfiguredLayeredLimits.Limited ());
			});
	}

	bool TorrentsTunnel::ClaimStopCompletion (std::shared_ptr<StopCompletion> & completion)
	{
		std::lock_guard<std::mutex> stopLock (m_StopCompletionMutex);
		if (!m_StopCompletion) m_StopCompletion = std::make_shared<StopCompletion> ();
		std::shared_ptr<StopCompletion> retired;
		{
			std::lock_guard<std::mutex> completionLock (m_StopCompletion->mutex);
			if (m_StopCompletion->completed || m_StopCompletion->failed)
			{
				// Keep the retired handshake alive until after its mutex is
				// unlocked. Assigning over it here would destroy a locked
				// std::mutex and leave completionLock unlocking freed memory.
				retired = std::move (m_StopCompletion);
				m_StopCompletion = std::make_shared<StopCompletion> ();
			}
		}
		completion = m_StopCompletion;
		std::lock_guard<std::mutex> completionLock (completion->mutex);
		if (completion->requested) return false;
		completion->requested = true;
		return true;
	}

	TorrentsTunnel::StopWaitResult TorrentsTunnel::WaitForStopCompletion (
		const std::shared_ptr<StopCompletion> & completion, std::chrono::milliseconds timeout)
	{
		if (!completion) return StopWaitResult::Failed;
		std::unique_lock<std::mutex> lock (completion->mutex);
		if (!completion->requested) return StopWaitResult::Completed;
		if (!completion->changed.wait_for (lock, timeout, [&] { return completion->completed; }))
			return StopWaitResult::Pending;
		return completion->failed ? StopWaitResult::Failed : StopWaitResult::Completed;
	}

	void TorrentsTunnel::CompleteStop (const std::shared_ptr<StopCompletion> & completion, bool success)
	{
		if (!completion) return;
		{
			std::lock_guard<std::mutex> lock (completion->mutex);
			if (completion->completed) return;
			completion->completed = true;
			completion->failed = !success;
		}
		completion->changed.notify_all ();
	}

	bool TorrentsTunnel::IsStopComplete () const
	{
		std::shared_ptr<StopCompletion> completion;
		{
			std::lock_guard<std::mutex> stopLock (m_StopCompletionMutex);
			completion = m_StopCompletion;
		}
		if (!completion) return false;
		std::lock_guard<std::mutex> completionLock (completion->mutex);
		if (!completion->requested) return m_Stopping.load (std::memory_order_acquire);
		return completion->completed && !completion->failed;
	}

	void TorrentsTunnel::Stop ()
	{
		// Revoke admission now, even when service teardown remains queued.
		RevokeInboundAccepts ();
		if (m_Stopping.load (std::memory_order_acquire))
		{
			// Teardown was already requested or this run never started.
			// Wait for the shared completion handshake so a concurrent Stop()
			// cannot return while StopOnService is still unwinding.
			std::shared_ptr<StopCompletion> completion;
			{
				std::lock_guard<std::mutex> stopLock (m_StopCompletionMutex);
				completion = m_StopCompletion;
			}
			const auto result = WaitForStopCompletion (completion, TORRENTS_STOP_TIMEOUT);
			if (result == StopWaitResult::Pending)
				LogPrint (eLogWarning, "TorrentsTunnel: Teardown is still queued on the service thread after ",
					TORRENTS_STOP_TIMEOUT.count (), " ms");
			else if (result == StopWaitResult::Failed)
				LogPrint (eLogError, "TorrentsTunnel: Teardown did not complete successfully");
			return;
		}
		std::shared_ptr<StopCompletion> completion;
		if (!ClaimStopCompletion (completion))
		{
			const auto result = WaitForStopCompletion (completion, TORRENTS_STOP_TIMEOUT);
			if (result == StopWaitResult::Pending)
				LogPrint (eLogWarning, "TorrentsTunnel: Teardown is still queued on the service thread after ",
					TORRENTS_STOP_TIMEOUT.count (), " ms");
			else if (result == StopWaitResult::Failed)
				LogPrint (eLogError, "TorrentsTunnel: Teardown did not complete successfully");
			return;
		}
		auto localDestination = GetLocalDestination ();
		if (!localDestination)
		{
			// No service is available to marshal to; the timers belong to the
			// (already released) destination, so only the owned worker and
			// handlers can be torn down.
			m_Stopping.store (true, std::memory_order_release);
			m_ProtocolBackoff = { };
			m_OrderedLists = { };
			m_ListQueries = 0;
			ResetTrackerReceiver ();
			// The destination (and its service) is already gone, so the DHT
			// timers cannot be cancelled safely. Stop the worker processes that
			// do own live threads; their metadata state is discarded with the
			// released tunnel.
			m_DiskIOService.Stop ();
			AbandonRemovals ();
			{
				std::lock_guard lock (m_PieceScratchMutex);
				m_PieceScratch.reset ();
			}
			if (m_DHTStorageWorker) m_DHTStorageWorker->Stop ();
			if (m_StorageWorker) m_StorageWorker->Stop ();
			i2p::client::I2PService::ClearHandlers ();
			i2p::client::I2PService::Stop ();
			CompleteStop (completion, true);
			return;
		}

		auto & service = localDestination->GetService ();
		if (service.get_executor ().running_in_this_thread ())
		{
			bool ok = true;
			try
			{
				StopOnService ();
			}
			catch (const std::exception & ex)
			{
				ok = false;
				LogPrint (eLogError, "TorrentsTunnel: Teardown failed: ", ex.what ());
			}
			catch (...)
			{
				ok = false;
				LogPrint (eLogError, "TorrentsTunnel: Teardown failed");
			}
			CompleteStop (completion, ok);
			return;
		}
		if (service.stopped ())
		{
			// A stopped io_context cannot run a posted closure. There is no
			// service-domain owner left to race with, so finish teardown on
			// this thread and satisfy the same completion handshake.
			bool ok = true;
			try
			{
				StopOnService ();
			}
			catch (const std::exception & ex)
			{
				ok = false;
				LogPrint (eLogError, "TorrentsTunnel: Teardown failed: ", ex.what ());
			}
			catch (...)
			{
				ok = false;
				LogPrint (eLogError, "TorrentsTunnel: Teardown failed");
			}
			CompleteStop (completion, ok);
			return;
		}

		std::shared_ptr<TorrentsTunnel> self;
		try
		{
			self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		}
		catch (const std::exception &)
		{
			// Without an owner there is no way to keep the object alive while
			// the service thread runs the closure. Do not mutate DHT, timers
			// or torrent state from the caller; the destructor still joins the
			// owned disk worker and the base destructor clears handlers.
			LogPrint (eLogWarning, "TorrentsTunnel: Stop() without a shared owner; cannot marshal teardown");
			CompleteStop (completion, false);
			return;
		}

		const auto generation = m_TransferGeneration.load ();
		try
		{
			boost::asio::post (service,
				[self, completion, generation] ()
				{
					bool ok = true;
					try
					{
						if (generation != self->m_TransferGeneration.load ())
						{
							// A later Start() installed a fresh run; the old
							// closure must not tear down the successor.
							LogPrint (eLogWarning, "TorrentsTunnel: Skipping stale teardown for a replaced run");
							ok = false;
						}
						else
							self->StopOnService ();
					}
					catch (const std::exception & ex)
					{
						ok = false;
						LogPrint (eLogError, "TorrentsTunnel: Teardown failed: ", ex.what ());
					}
					catch (...)
					{
						ok = false;
						LogPrint (eLogError, "TorrentsTunnel: Teardown failed");
					}
					self->CompleteStop (completion, ok);
				});
		}
		catch (const std::exception &)
		{
			// The service rejected the task (already destroyed or stopping).
			// Do not fall back to mutating service state from this thread.
			LogPrint (eLogWarning, "TorrentsTunnel: Couldn't queue teardown; leaving it to the service owner");
			CompleteStop (completion, false);
			return;
		}

		const auto result = WaitForStopCompletion (completion, TORRENTS_STOP_TIMEOUT);
		if (result == StopWaitResult::Pending)
			LogPrint (eLogWarning, "TorrentsTunnel: Teardown is still queued on the service thread after ",
				TORRENTS_STOP_TIMEOUT.count (), " ms");
		else if (result == StopWaitResult::Failed)
			LogPrint (eLogError, "TorrentsTunnel: Teardown did not complete successfully");
	}

	void TorrentsTunnel::StopOnService ()
	{
		RevokeInboundAccepts ();
		bool expected = false;
		if (!m_Stopping.compare_exchange_strong (expected, true, std::memory_order_acq_rel)) return;
		// Native callers may have published a removal behind this stop.
		// Take every admitted job while trackers and storage are still live.
		DispatchRemovals ();
		if (m_Creation.pending)
		{
			m_Creation.pending = false;
			m_Creation.message = "creation cancelled by shutdown";
		}
		WakePool ();
		m_IdleEnabled = false;
		ClearFetch ();
		CancelWebBlock (false);
		for (auto & weak : m_WebQueue)
			if (auto torrent = weak.lock ()) torrent->m_WebEnabled = false;
		m_WebQueue.clear ();
		if (m_DHT) m_DHT->Stop ();
		auto localDestination = GetLocalDestination ();
		if (localDestination)
		{
			localDestination->StopAcceptingStreams ();
		}
		ResetTrackerReceiver ();
		m_TrackerRequestsCheckTimer.cancel ();
		m_KeepAliveCheckTimer.cancel ();
		m_ReconnectCheckTimer.cancel ();
		m_TorrentsStatusUpdateTimer.cancel ();
		++m_TransferGeneration;
		m_TransferTimer.cancel ();
		m_ActiveUploadSlots = 0;
		m_ProtocolBackoff = { };
		m_OrderedLists = { };
		m_ListQueries = 0;
		PublishTrackerEdit (true);
		CancelAllTrackerRequests ();
		for (auto it : GetTorrents ())
		{
			SaveTorrentAdminState (it, true);
			it->EndLocalVerification ();
			StopTorrent (it);
		}
		m_PendingDials.clear ();
		ResetAllTrackerPolicies ();
		{
			std::lock_guard<std::mutex> l (m_TorrentsMutex);
			m_Torrents.clear ();
			m_TorrentsByID.clear ();
			m_ListRevision = NextPageRevision ();
			m_AdminState.clear ();
		}
		// The stop announces above were admitted as fresh requests; retire
		// them and the per-torrent memberships so a later Start() begins with
		// the configured common trackers only and no stale reference count
		// survives.
		CancelAllTrackerRequests ();
		{
			// The RPC-facing getters read the slot table from another thread;
			// clearing it under the same registry mutex prevents a torn URL
			// read.
			std::lock_guard<std::mutex> trackerLock (m_TrackerRegistryMutex);
			for (const auto & membership : m_TrackerMemberships)
				for (const auto slot : membership.second) ReleaseTrackerSlotReference (m_TrackerSlots, slot);
			m_TrackerMemberships.clear ();
			m_Catalog.clear ();
			m_CatalogRevision = NextPageRevision ();
			m_CatalogError = false;
			m_ReservedCatalog.clear ();
			m_CatalogWrite.reset ();
			for (size_t i = 0; i < m_TrackerSlots.size (); i++)
			{
				if (m_TrackerSlots[i].isCommon) continue;
				m_TrackerSlots[i] = TrackerSlotState { };
				m_Trackers[i] = TrackerInfo { i2p::http::URL { }, false, 0, 0, 0, 0 };
			}
		}
		m_DiskIOService.Stop ();
		AbandonRemovals ();
		{
			std::lock_guard lock (m_PieceScratchMutex);
			m_PieceScratch.reset ();
		}
		{
			std::lock_guard lock (m_TorrentsMutex);
			// Failed or pending removals keep their names quarantined.
			std::erase_if (
				m_PathLeases, [this] (const auto & entry) { return !m_RemovingTorrents.contains (entry.first); });
		}
		m_InboxEnabled = m_InboxError = m_InboxClose = false;
		m_InboxCursor.reset ();
		m_InboxJob.reset ();
		m_Inbox.clear ();
		m_InboxSeen.clear ();
		m_InboxRevision = NextPageRevision ();
		if (m_DHTStorageWorker) m_DHTStorageWorker->Stop ();
		if (m_StorageWorker) m_StorageWorker->Stop ();
		i2p::client::I2PService::ClearHandlers (); // close connections
		i2p::client::I2PService::Stop ();
	}

	std::filesystem::path TorrentsTunnel::SessionPath (SessionFile file)
	{
		switch (file)
		{
		case SessionFile::Startup: return ".openi2pd-state/startup-v1";
		case SessionFile::Limits: return ".openi2pd-state/limits-v1";
		}
		return { };
	}

	std::optional<std::string> TorrentsTunnel::ReadSessionFile (SessionFile file)
	{
		const auto path = SessionPath (file);
		if (path.empty () || !IsContainedPath (m_TorrentsDir / path, false)) return { };
		std::error_code ec;
		auto status = std::filesystem::symlink_status (m_TorrentsDir / path, ec);
		if (ec == std::errc::no_such_file_or_directory || (!ec && !std::filesystem::exists (status)))
			return std::string { };
		if (ec || !std::filesystem::is_regular_file (status)) return { };
		std::vector<uint8_t> bytes;
		std::string error;
		const bool ok = m_StorageWorker
			? m_StorageWorker->ReadMetadata (path, bytes, error)
			: ReadFileBoundedNoFollow (
				  m_TorrentsDir, path, file == SessionFile::Limits ? TransferLimits::RecordSize : 4, bytes, error);
		if (!ok || bytes.empty ()) return { };
		return std::string (bytes.begin (), bytes.end ());
	}

	std::shared_ptr<std::atomic<int>> TorrentsTunnel::SaveSessionFile (SessionFile file, std::string content)
	{
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self || content.empty ()) return { };
		auto outcome = std::make_shared<std::atomic<int>> (0);
		boost::asio::post (GetDiskIOService (),
			[owner = std::weak_ptr<TorrentsTunnel> (self), generation = m_TransferGeneration.load (), outcome, file,
				content = std::move (content)]
			{
				auto tunnel = owner.lock ();
				if (!tunnel || tunnel->m_Stopping || generation != tunnel->m_TransferGeneration.load ()) return;
				bool saved = false;
				try
				{
					std::string error;
					const auto path = SessionPath (file);
					if (!path.empty ())
						saved = tunnel->m_StorageWorker
							? tunnel->m_StorageWorker->ReplaceMetadata (
								  path, { reinterpret_cast<const uint8_t *> (content.data ()), content.size () }, error)
							: CreateDirectoriesWithinRootNoFollow (tunnel->m_TorrentsDir, path.parent_path ())
								&& WriteFileAtomicNoFollow (
									tunnel->m_TorrentsDir, path, content.data (), content.size (), error);
				}
				catch (...)
				{
					saved = false;
				}
				outcome->store (saved ? 1 : -1);
			});
		return outcome;
	}

	void TorrentsTunnel::RestoreIntent (Torrent & torrent, bool stopped, bool restoring)
	{
		torrent.m_RecoveryHeld = restoring && !stopped && (m_StartupPolicy.pause || m_StartupPolicy.minutes);
		if (torrent.m_RecoveryHeld) m_RecoveryOutstanding = true;
		torrent.SetStopped (stopped || torrent.m_RecoveryHeld);
	}

	void TorrentsTunnel::PumpRecovery (uint64_t now)
	{
		if (m_Stopping || m_StartupRecoveryPending) return;
		if (m_StartupWrite)
		{
			const auto result = m_StartupWrite->load ();
			if (!result) return;
			m_StartupError = result < 0;
			if (result > 0) m_StartupPolicy = m_ProposedStartup;
			m_StartupRevision = NextPageRevision ();
			m_StartupWrite.reset ();
		}
		if (!m_RecoveryOutstanding || m_StartupPolicy.pause || now < m_StartupAt
			|| now - m_StartupAt < 60ULL * m_StartupPolicy.minutes)
			return;
		// The transfer timer already fences generation and
		// shutdown. Start at most four restored owners per tick.
		unsigned int started = 0;
		m_RecoveryOutstanding = false;
		for (const auto & [hash, status] : m_AdminState)
		{
			auto torrent = status.initialDiscoveryOwner.lock ();
			if (!torrent || !torrent->m_RecoveryHeld || torrent->IsRemoved () || FindTorrent (hash) != torrent)
				continue;
			if (torrent->m_CapacityPending || EditingTrackers (torrent))
			{
				m_RecoveryOutstanding = true;
				continue;
			}
			if (torrent->GetError () != eTorrentErrorNoError) continue;
			torrent->m_RecoveryHeld = false;
			torrent->SetStopped (false);
			DiscoverAddedTorrent (torrent);
			if (++started == 4)
			{
				m_RecoveryOutstanding = true;
				break;
			}
		}
	}

	void TorrentsTunnel::LoadInitialTorrents ()
	{
		std::shared_ptr<TorrentsTunnel> self;
		try
		{
			self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Can't load torrents without a shared owner");
			return;
		}

		try
		{
			boost::asio::post (GetDiskIOService (),
				[self, generation = m_TransferGeneration.load ()] ()
				{
					if (self->m_Stopping || generation != self->m_TransferGeneration.load ()) return;
					// This callback is the storage execution domain. It may
					// inspect and read the configured directory, but it never
					// parses into the live session or opens a network stream.
					try
					{
						std::vector<std::vector<uint8_t>> loaded;
						self->m_ResolvedPersistence.clear ();
						std::vector<std::pair<std::string, std::vector<uint8_t>>> magnets;
						// Recovery is independently bounded; snapshot page limits do
						// not constrain the number of engine records on disk.
						constexpr size_t MAX_STARTUP_ENTRIES = 256, MAX_STARTUP_VISITS = 4096;
						constexpr size_t MAX_STARTUP_BYTES = 64 * 1024 * 1024;
						size_t bytesRead = 0, visits = 0;
						std::error_code ec;
						// Pause policy must be scanned before resolved metainfo.
						bool recoveryPolicyComplete = false;
						const auto stateRoot = self->m_TorrentsDir / ".openi2pd-state";
						const auto startup = self->ReadSessionFile (SessionFile::Startup);
						const auto limits = self->ReadSessionFile (SessionFile::Limits);
						std::vector<uint8_t> catalog;
						{
							std::string error;
							const auto relative = std::filesystem::path (".openi2pd-state/catalog-v1");
							const bool ok = self->m_StorageWorker
								? self->m_StorageWorker->ReadMetadata (relative, catalog, error)
								: ReadFileBoundedNoFollow (self->m_TorrentsDir, relative, 16384, catalog, error);
							if (!ok) catalog.clear ();
						}
						if (self->IsContainedPath (stateRoot, true))
						{
							ec.clear ();
							std::filesystem::directory_iterator it (stateRoot, ec), end;
							const bool missingPolicy = ec == std::errc::no_such_file_or_directory;
							while (!ec && it != end && visits < MAX_STARTUP_VISITS
								&& loaded.size () + magnets.size () < MAX_STARTUP_ENTRIES
								&& bytesRead < MAX_STARTUP_BYTES)
							{
								++visits;
								const auto path = it->path ();
								std::error_code statusError;
								const auto status = it->symlink_status (statusError);
								if (path.extension () == ".magnet")
								{
									std::vector<uint8_t> bytes;
									std::string error;
									if (statusError || !std::filesystem::is_regular_file (status)
										|| std::filesystem::is_symlink (status)
										|| !ReadFileBoundedNoFollow (self->m_TorrentsDir,
											path.lexically_relative (self->m_TorrentsDir),
											std::min (MAX_TORRENT_MAGNET_STATE_BYTES, MAX_STARTUP_BYTES - bytesRead),
											bytes, error))
										bytes.clear ();
									bytesRead += bytes.size ();
									magnets.emplace_back (path.filename ().string (), std::move (bytes));
								}
								it.increment (ec);
							}
							recoveryPolicyComplete = (!ec && it == end) || missingPolicy;
						}
						ec.clear ();
						if (recoveryPolicyComplete && !self->m_TorrentsDir.empty ()
							&& std::filesystem::is_directory (self->m_TorrentsDir, ec))
						{
							std::filesystem::directory_iterator it (self->m_TorrentsDir, ec);
							std::filesystem::directory_iterator end;
							if (ec)
								LogPrint (eLogError, "TorrentsTunnel: Can't enumerate torrents directory ",
									i2p::fs::LogPathLabel (self->m_TorrentsDir.string ()), " : ", ec.message ());
							while (!ec && it != end)
							{
								if (++visits > MAX_STARTUP_VISITS
									|| loaded.size () + magnets.size () >= MAX_STARTUP_ENTRIES
									|| bytesRead >= MAX_STARTUP_BYTES)
									break;
								auto path = it->path ();
								std::error_code statusError;
								auto status = it->symlink_status (statusError);
								// Inspect entries without following them. A symlinked
								// .torrent is never loaded from outside the root.
								if (!statusError && !std::filesystem::is_symlink (status)
									&& std::filesystem::is_regular_file (status) && path.extension () == ".torrent"
									&& self->IsContainedPath (path, false))
								{
									auto relative = path.lexically_relative (self->m_TorrentsDir);
									std::vector<uint8_t> content;
									std::string error;
									if (!relative.empty () && IsSafeRelativePath (relative)
										&& ReadFileBoundedNoFollow (self->m_TorrentsDir, relative,
											std::min (MAX_CONTROL_FILE_BYTES, MAX_STARTUP_BYTES - bytesRead), content,
											error))
									{
										bytesRead += content.size ();
										loaded.push_back (std::move (content));
									}
									else
										LogPrint (eLogError, "TorrentsTunnel: Can't read ",
											i2p::fs::LogPathLabel (path.string ()), ": ",
											error.empty () ? "unsafe torrent file path" : error);
								}
								it.increment (ec);
							}
							if (ec)
								LogPrint (eLogError, "TorrentsTunnel: Error while enumerating torrents directory ",
									i2p::fs::LogPathLabel (self->m_TorrentsDir.string ()), " : ", ec.message ());
						}
						else if (ec && ec != std::errc::no_such_file_or_directory)
							LogPrint (eLogError, "TorrentsTunnel: Can't inspect torrents directory ",
								i2p::fs::LogPathLabel (self->m_TorrentsDir.string ()), " : ", ec.message ());
						if (!recoveryPolicyComplete || visits >= MAX_STARTUP_VISITS
							|| loaded.size () + magnets.size () >= MAX_STARTUP_ENTRIES
							|| bytesRead >= MAX_STARTUP_BYTES)
							LogPrint (eLogWarning,
								"TorrentsTunnel: Startup recovery budget reached; additional records remain on disk");

						if (self->m_Stopping.load (std::memory_order_acquire)) return;
						// Hand only bounded byte buffers to the network/control
						// service. Insertion and tracker scheduling stay there.
						boost::asio::post (self->GetService (),
							[self, generation, loaded = std::move (loaded), magnets = std::move (magnets),
								catalog = std::move (catalog), startup, limits] () mutable
							{
								if (self->m_Stopping || generation != self->m_TransferGeneration.load ()) return;
								try
								{
									self->m_ApplyingRecovery = true;
									// From this point every failure must release
									// the service-thread gate, including policy
									// decoding and limit restoration. Otherwise
									// every control command and discovery path
									// stays busy forever.
									auto recoveryGuard = i2p::modern::ScopeExit (
										[&]
										{
											self->m_ApplyingRecovery = false;
											self->m_MagnetRecoveryPause.clear ();
											self->m_StartupRecoveryPending.store (false, std::memory_order_release);
										});
									const auto policy = startup && startup->empty ()
										? std::optional { TorrentStartupPolicy { } }
										: TorrentStartupPolicy::Decode (startup.value_or (""));
									self->m_StartupPolicy = policy.value_or (TorrentStartupPolicy { true, 0 });
									self->m_StartupError = !policy;
									self->RestoreLimits (limits);
									std::vector<TorrentMagnetState> records;
									for (const auto & [name, bytes] : magnets)
									{
										if (name.size () != 47 || !name.ends_with (".magnet")) continue;
										auto expected
											= ParseTorrentMagnet ("magnet:?xt=urn:btih:" + name.substr (0, 40));
										if (!expected || name != ToHexString (expected->infoHash) + ".magnet") continue;
										TorrentMagnetState state;
										std::string error;
										const bool valid
											= DecodeTorrentMagnetState (
												  std::string_view (
													  reinterpret_cast<const char *> (bytes.data ()), bytes.size ()),
												  state, error)
											&& state.infoHash == expected->infoHash;
										self->m_MagnetRecoveryPause[expected->infoHash] = !valid || state.stopped;
										if (!valid)
										{
											state = { expected->infoHash, ToHexString (expected->infoHash), { }, true };
											LogPrint (eLogWarning,
												"TorrentsTunnel: Invalid magnet recovery record retained paused");
										}
										records.push_back (std::move (state));
									}
									for (const auto & content : loaded)
										(void)self->AddTorrent (std::string_view (
											reinterpret_cast<const char *> (content.data ()), content.size ()));
									for (const auto & state : records) (void)self->AddMagnetState (state, true);
									self->m_MagnetRecoveryPause.clear ();
									// Recovered swarms have no proof of consent
									// to endpoints added on a later run.
									if (!catalog.empty ())
									{
										auto slots = self->ReserveCatalog (std::string_view (
											reinterpret_cast<const char *> (catalog.data ()), catalog.size ()));
										if (slots)
											self->PublishCatalog (std::move (*slots), true);
										else
											self->m_CatalogError = true;
									}
									self->m_StartupRecoveryPending.store (false, std::memory_order_release);
									for (const auto & torrent : self->GetTorrents ())
										self->DiscoverAddedTorrent (torrent);
								}
								catch (const std::exception & ex)
								{
									self->m_StartupError = true;
									LogPrint (eLogError, "TorrentsTunnel: Can't insert initial torrent: ", ex.what ());
								}
								catch (...)
								{
									self->m_StartupError = true;
									LogPrint (eLogError, "TorrentsTunnel: Can't insert initial torrent: unknown error");
								}
							});
					}
					catch (const std::exception & ex)
					{
						LogPrint (eLogError, "TorrentsTunnel: Initial torrent scan failed: ", ex.what ());
						// A failed scan must not leave the recovery gate set
						// forever. Complete startup on the service thread with
						// no loaded records.
						try
						{
							boost::asio::post (self->GetService (),
								[self, generation] ()
								{
									if (self->m_Stopping || generation != self->m_TransferGeneration.load ()) return;
									self->m_ApplyingRecovery = false;
									self->m_MagnetRecoveryPause.clear ();
									self->m_StartupError = true;
									self->m_StartupRecoveryPending.store (false, std::memory_order_release);
								});
						}
						catch (const std::exception &)
						{
						}
					}
				});
		}
		catch (const std::exception & ex)
		{
			LogPrint (eLogError, "TorrentsTunnel: Can't queue initial torrent scan: ", ex.what ());
			m_ApplyingRecovery = false;
			m_MagnetRecoveryPause.clear ();
			m_StartupError = true;
			m_StartupRecoveryPending.store (false, std::memory_order_release);
		}
	}

	bool TorrentsTunnel::ReadTorrentFileForControl (
		const std::filesystem::path & path, std::vector<uint8_t> & content, std::string & error)
	{
		// A control command runs on the network service thread. File
		// enumeration, size checks and the actual read belong to the disk
		// service; the network thread only waits for the bounded result.
		struct Result
		{
			bool ok = false;
			std::vector<uint8_t> content;
			std::string error;
		};
		auto result = std::make_shared<Result> ();
		auto promise = std::make_shared<std::promise<void>> ();
		auto future = promise->get_future ();
		try
		{
			boost::asio::post (GetDiskIOService (),
				[path, result, promise] ()
				{
					try
					{
						if (path.extension () != ".torrent")
							result->error = "not a .torrent file";
						else
						{
							// The control command names an arbitrary user path. Its
							// parent directory may legitimately be a symlink, so
							// resolve the parent but never the leaf: the final
							// component is still opened with O_NOFOLLOW.
							std::error_code ec;
							auto resolved = path;
							auto parent = std::filesystem::weakly_canonical (path.parent_path (), ec);
							if (!ec && !parent.empty ()) resolved = parent / path.filename ();
							result->ok = ReadFileBoundedNoFollow (
								resolved, MAX_CONTROL_FILE_BYTES, result->content, result->error);
						}
					}
					catch (const std::exception & ex)
					{
						result->ok = false;
						result->content.clear ();
						result->error = std::string ("can't read torrent file: ") + ex.what ();
					}
					promise->set_value ();
				});
		}
		catch (const std::exception &)
		{
			error = "can't queue torrent file read";
			return false;
		}
		if (future.wait_for (CONTROL_DEFAULT_TIMEOUT) != std::future_status::ready)
		{
			error = "torrent file read timed out";
			return false;
		}
		content = std::move (result->content);
		error = std::move (result->error);
		return result->ok;
	}

	bool TorrentsTunnel::IsContainedPath (const std::filesystem::path & path, bool allowDirectoryLeaf) const
	{
		return IsPathWithinRoot (m_TorrentsDir, path, allowDirectoryLeaf);
	}

	// One reservation covers the payload subtree and its siblings.
	// Use a shared registry so two sessions configured for the same
	// root cannot acquire incompatible names. This is a lexical gate,
	// independent of the worker's no-follow and ownership checks.
	struct TorrentsTunnel::PathLease
	{
		using Path = std::filesystem::path;
		struct Registry
		{
			std::mutex mutex;
			std::set<Path> names;
		};

		static std::shared_ptr<Registry> SharedRegistry ()
		{
			static const auto registry = std::make_shared<Registry> ();
			return registry;
		}

		std::shared_ptr<Registry> registry = SharedRegistry ();
		std::array<Path, 4> names;
		size_t held = 0;

		PathLease () = default;
		PathLease (const PathLease &) = delete;
		PathLease & operator= (const PathLease &) = delete;

		~PathLease ()
		{
			std::lock_guard lock (registry->mutex);
			while (held) registry->names.erase (names[--held]);
		}

		enum class Kind
		{
			State,
			Payload
		};
		bool Acquire (const Path & base, Kind kind)
		{
			auto key = std::filesystem::absolute (base).lexically_normal ();
#ifdef _WIN32
			// Win32 strips trailing dots/spaces and folds case. Reject
			// ambiguous leaf spellings before reserving any sibling.
			auto name = key.filename ().native ();
			if (name.empty () || name.back () == L'.' || name.back () == L' ') return false;
			auto text = key.native ();
			if (text.size () > static_cast<size_t> (std::numeric_limits<int>::max ())) return false;
			const auto length = static_cast<int> (text.size ());
			std::wstring folded (text.size (), L'\0');
			if (LCMapStringEx (LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data (), length, folded.data (), length,
					nullptr, nullptr, 0)
				!= length)
				return false;
			key = std::move (folded);
			if (key.filename () == L".OPENI2PD-STATE" || key.filename ().native ().starts_with (L".OPENI2PD-PENDING-"))
				return false;
			constexpr std::array dataSuffixes = { L"", L".PART", L".TORRENT", L".RESUME" };
			constexpr std::array stateSuffixes = { L".STATE", L".MAGNET" };
#else
			if (key.filename () == ".openi2pd-state" || key.filename ().native ().starts_with (".openi2pd-pending-"))
				return false;
			constexpr std::array dataSuffixes = { "", ".part", ".torrent", ".resume" };
			constexpr std::array stateSuffixes = { ".state", ".magnet" };
#endif
			const bool state = kind == Kind::State;
			const auto count = state ? stateSuffixes.size () : dataSuffixes.size ();
			for (size_t i = 0; i < count; ++i)
			{
				names[i] = key;
				names[i] += state ? stateSuffixes[i] : dataSuffixes[i];
			}
			std::lock_guard lock (registry->mutex);
			for (size_t i = 0; i < count; ++i)
			{
				const auto & path = names[i];
				// Components sort before their descendants. Check both
				// directions for tunnels with nested storage roots.
				auto next = registry->names.lower_bound (path);
				if (next != registry->names.end ()
					&& std::mismatch (path.begin (), path.end (), next->begin (), next->end ()).first == path.end ())
					return false;
				for (auto parent = path.parent_path (); parent.has_relative_path (); parent = parent.parent_path ())
					if (registry->names.contains (parent)) return false;
				if (!registry->names.insert (path).second) return false;
				++held;
			}
			return true;
		}
	};

	bool TorrentsTunnel::ReservePayloadLocked (const std::shared_ptr<Torrent> & torrent)
	{
		auto & claims = m_PathLeases.at (torrent->GetInfoHash ());
		if (claims.payload || torrent->GetFullPath ().empty ()) return false;
		auto lease = std::make_shared<PathLease> ();
		const auto relative = torrent->GetFullPath ().lexically_relative (m_TorrentsDir);
		if (!m_ReservationRoot || !IsSafeRelativePath (relative)
			|| !lease->Acquire (*m_ReservationRoot / relative, PathLease::Kind::Payload))
			return false;
		claims.payload = std::move (lease);
		return true;
	}

	bool TorrentsTunnel::SetTorrentPathWithinRoot (const std::shared_ptr<Torrent> & torrent) const
	{
		if (!torrent || torrent->GetName () == ".openi2pd-state") return false;
		const auto namePath = TorrentPathFromUtf8 (torrent->GetName ());
		if (namePath.empty ()) return false;
		auto fullPath = m_TorrentsDir / namePath;
		// This method runs on the network/control service thread. Only use
		// lexical path operations here; the storage service revalidates with
		// IsPathWithinRoot and the no-follow helpers before any file access.
		if (!IsPathLexicallyWithinRoot (m_TorrentsDir, fullPath))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing torrent name outside ",
				i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
			return false;
		}
		torrent->SetFullPath (fullPath);
		return true;
	}

	std::string TorrentsTunnel::GetDisplayFilePath (const std::filesystem::path & path) const
	{
		if (path.empty ()) return "";
		auto relative = path.lexically_relative (m_TorrentsDir);
		const bool safe
			= !relative.empty () && !relative.is_absolute () && relative != "." && *relative.begin () != "..";
		// The Windows narrow encoding need not be UTF-8.
		const auto utf8 = (safe ? relative : path.filename ()).generic_u8string ();
		std::string label (reinterpret_cast<const char *> (utf8.data ()), utf8.size ());
		// Keep the leaf visible and preserve UTF-8 scalar boundaries.
		// Only the absolute index and revision authorize an edit.
		if (label.size () <= 2048) return label;
		auto start = label.size () - 2045;
		while (start < label.size () && (static_cast<unsigned char> (label[start]) & 0xc0) == 0x80) ++start;
		return "..." + label.substr (start);
	}

	bool TorrentsTunnel::SaveTorrentFile (std::shared_ptr<Torrent> torrent, const std::string & content)
	{
		if (!torrent || torrent->IsRemoved () || torrent->GetFullPath ().empty ()
			|| FindTorrent (torrent->GetInfoHash ()) != torrent)
			return false;
		auto torrentFilePath = torrent->GetFullPath ();
		torrentFilePath += ".torrent";
		if (!IsContainedPath (torrentFilePath, false))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing to save torrent file outside ",
				i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
			return false;
		}
		auto relative = torrentFilePath.lexically_relative (m_TorrentsDir);
		std::string error;
		bool saved = false;
		if (m_StorageWorker)
		{
			saved = !content.empty ()
				&& m_StorageWorker->ReplaceMetadata (
					relative, { reinterpret_cast<const uint8_t *> (content.data ()), content.size () }, error);
			if (!saved) LogPrint (eLogError, "TorrentsTunnel: Isolated metainfo persistence failed: ", error);
		}
		else
		{
			saved = !content.empty () && !relative.empty () && IsSafeRelativePath (relative)
				&& CreateDirectoriesWithinRootNoFollow (m_TorrentsDir, relative.parent_path ())
				&& WriteFileAtomicNoFollow (m_TorrentsDir, relative, content.data (), content.size (), error);
			if (!saved) LogPrint (eLogError, "TorrentsTunnel: Metainfo persistence failed");
		}
		if (saved)
		{
			// A later magnet cleanup failure cannot roll back an
			// acknowledged metainfo replacement.
			try
			{
				RecordResolvedPersistence (torrent, true);
			}
			catch (...)
			{
				LogPrint (eLogWarning, "TorrentsTunnel: Magnet cleanup deferred");
			}
		}
		return saved;
	}

	void TorrentsTunnel::RecordResolvedPersistence (const std::shared_ptr<Torrent> & torrent, bool metainfo)
	{
		// One disk executor serializes these flags with immutable snapshots.
		// A resolved file alone must never retire a paused magnet's fallback.
		std::erase_if (m_ResolvedPersistence, [] (const auto & entry) { return entry.second.owner.expired (); });
		auto & record = m_ResolvedPersistence[torrent->GetInfoHash ()];
		if (record.owner.lock () != torrent) record = { torrent, false, false };
		if (metainfo)
			record.metainfo = true;
		else
			record.settings = true;
		if (!record.metainfo || !record.settings || torrent->IsRemoved ()) return;
		const auto magnet
			= std::filesystem::path (".openi2pd-state") / (ToHexString (torrent->GetInfoHash ()) + ".magnet");
		std::string error;
		const bool removed = m_StorageWorker ? m_StorageWorker->RemoveMetadata (magnet, error)
											 : RemoveFileNoFollow (m_TorrentsDir, magnet, error);
		if (!removed) LogPrint (eLogWarning, "TorrentsTunnel: Resolved magnet cleanup remains pending");
	}

	void SetTorrentPayloadStorageFactory (TorrentPayloadStorageFactory factory)
	{
		std::lock_guard lock (payloadFactoryMutex);
		payloadFactory = std::move (factory);
	}

	TorrentsTunnel::TorrentInitPlan TorrentsTunnel::BuildTorrentInitPlan (const std::shared_ptr<Torrent> & torrent)
	{
		TorrentInitPlan plan;
		if (!torrent) return plan;
		plan.hash = torrent->GetInfoHash ();
		plan.instance = torrent;
		plan.generation = m_TransferGeneration.load (std::memory_order_acquire);
		if (torrent->IsRemoved ()) return plan;
		if (torrent->GetError () == eTorrentErrorMalformedMetaInfo)
		{
			plan.malformed = true;
			return plan;
		}
		if (!IsContainedPath (torrent->GetFullPath (), true))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing to initialise torrent outside ",
				i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
			plan.error = true;
			return plan;
		}

		TorrentPayloadStorageFactory factory;
		{
			std::lock_guard lock (payloadFactoryMutex);
			factory = payloadFactory;
		}
		plan.payload = factory ? factory (m_Name, ToHexString (plan.hash)) : nullptr;
		plan.documentStorage = plan.payload && plan.payload->UsesFinalNames ();
		plan.storageWorker = m_StorageWorker;
		plan.relativeResumePath = torrent->GetFullPath ().lexically_relative (m_TorrentsDir);
		plan.relativeResumePath += ".resume";
		plan.installResumePersistence = static_cast<bool> (plan.storageWorker);

		if (!plan.payload && torrent->GetPieceLength () > PieceScratch::Threshold)
		{
			plan.scratchRequested = true;
			std::shared_ptr<PieceScratch> existing;
			{
				std::lock_guard lock (m_PieceScratchMutex);
				existing = m_PieceScratch;
			}
			if (existing)
				plan.scratch = existing;
			else
			{
				const auto owner = std::weak_ptr<TorrentsTunnel> (
					std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ()));
				plan.scratch = PieceScratch::Open (m_TorrentsDir, plan.storageWorker,
					[owner, generation = plan.generation] (std::function<void ()> job)
					{
						auto session = owner.lock ();
						if (!session || session->m_Stopping.load (std::memory_order_acquire)
							|| session->m_TransferGeneration.load (std::memory_order_acquire) != generation)
							return false;
						boost::asio::post (session->GetDiskIOService (),
							[owner, generation, job = std::move (job)] ()
							{
								auto live = owner.lock ();
								if (live && live->m_TransferGeneration.load (std::memory_order_acquire) == generation
									&& !live->m_Stopping.load (std::memory_order_acquire))
									job ();
							});
						return true;
					});
				plan.scratchCreated = static_cast<bool> (plan.scratch);
			}
		}

		const auto & sourceFiles = torrent->GetFiles ();
		const auto maxFiles = TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent);
		if (sourceFiles.size () > maxFiles)
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing oversized torrent file list (limit ", maxFiles, ")");
			plan.error = true;
			return plan;
		}
		plan.files.reserve (sourceFiles.size ());
		for (const auto & it : sourceFiles)
		{
			if (!it) continue;
			TorrentInitFilePlan entry;
			entry.file = it;
			entry.padding = it->IsPadding ();
			if (entry.padding)
			{
				// BEP 47 padding belongs to the piece layout only. It gets
				// no payload storage/provider capability, no filesystem probe
				// and no .part sibling or promotion. Keep only a lexical full
				// path for read-only display lists.
				if (torrent->IsSingleFile ())
					entry.fullPath = torrent->GetFullPath ();
				else
				{
					const auto relative = it->GetMetainfoPath ();
					if (IsSafeRelativePath (relative))
					{
						entry.setRootDir = true;
						entry.rootDir = m_TorrentsDir;
						entry.fullPath = (torrent->GetFullPath () / relative).lexically_normal ();
					}
					else
						entry.clearPath = true;
				}
				entry.setPart = true;
				entry.isPart = false;
				entry.present = true;
				plan.files.push_back (std::move (entry));
				continue;
			}
			if (torrent->IsSingleFile ())
			{
				entry.setRootDir = true;
				entry.rootDir = m_TorrentsDir;
				entry.fullPath = torrent->GetFullPath ();
			}
			else
			{
				const auto relative = it->GetMetainfoPath ();
				if (!IsSafeRelativePath (relative))
				{
					LogPrint (eLogError, "TorrentsTunnel: Refusing unsafe file path in ", torrent->GetName ());
					plan.error = true;
					entry.clearPath = true;
					plan.files.push_back (std::move (entry));
					continue;
				}
				entry.setRootDir = true;
				entry.rootDir = m_TorrentsDir;
				entry.fullPath = (torrent->GetFullPath () / relative).lexically_normal ();
			}
			if (!IsContainedPath (entry.fullPath, false))
			{
				LogPrint (eLogError, "TorrentsTunnel: Refusing to create file outside ",
					i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
				plan.error = true;
				plan.files.push_back (std::move (entry));
				continue;
			}
			// Documents have no POSIX payload path and require no .part rename.
			// Probe each document through the backend instead of assuming it
			// exists: a deleted document or a revoked grant must leave that
			// file missing so the piece can be re-downloaded, while a present
			// exact-size document is still hashed before it is published.
			if (plan.documentStorage)
			{
				entry.setPart = true;
				entry.isPart = false;
				if (!it->GetFileLength ())
					entry.present = true;
				else
				{
					entry.present = it->ProbePayload (entry.fullPath, plan.payload, m_TorrentsDir);
					if (!entry.present)
						ComponentEvent (DiagnosticComponent::Torrent, eLogInfo,
							"Torrents: SAF document unavailable; treating file as missing");
				}
				plan.files.push_back (std::move (entry));
				continue;
			}
			std::error_code ec;
			bool finalExists = std::filesystem::exists (entry.fullPath, ec);
			if (ec)
			{
				LogPrint (eLogError, "TorrentsTunnel: Can't inspect ",
					i2p::fs::LogPathLabel (entry.fullPath.string ()), " : ", ec.message ());
				plan.error = true;
				plan.files.push_back (std::move (entry));
				continue;
			}
			if (!finalExists)
			{
				entry.setPart = true;
				entry.isPart = true;
				auto partFilePath = entry.fullPath;
				partFilePath += ".part";
				ec.clear ();
				bool partExists = std::filesystem::exists (partFilePath, ec);
				if (ec)
				{
					LogPrint (eLogError, "TorrentsTunnel: Can't inspect ",
						i2p::fs::LogPathLabel (partFilePath.string ()), " : ", ec.message ());
					plan.error = true;
				}
				else if (partExists)
					entry.present = true;
				// Allocate missing parts after the service has applied the
				// persisted selection and quota gate.
				plan.files.push_back (std::move (entry));
				continue;
			}
#ifndef _WIN32
			// A crash can leave two links after publication. The link count is
			// a hint. Only the storage owner may validate the pair and retire
			// staging.
			if (!plan.payload)
			{
				const auto links = std::filesystem::hard_link_count (entry.fullPath, ec);
				if (ec || links != 1)
				{
					bool recovered = false;
					if (!ec && links == 2)
					{
						const auto relative = entry.fullPath.lexically_relative (m_TorrentsDir);
						auto part = relative;
						part += ".part";
						std::string error;
						recovered = plan.storageWorker
							? plan.storageWorker->Promote (part, relative, it->GetFileLength (), error, true)
							: PromoteFileNoFollow (m_TorrentsDir, relative, it->GetFileLength (), true);
					}
					if (!recovered)
					{
						plan.error = true;
						plan.files.push_back (std::move (entry));
						return plan;
					}
				}
			}
#endif
			// Data that already exists under its final name is read from the
			// final path (no .part rename) but is still unverified.
			entry.setPart = true;
			entry.isPart = false;
			entry.present = true;
			plan.files.push_back (std::move (entry));
		}

		auto resumeFilePath = torrent->GetFullPath ();
		resumeFilePath += ".resume";
		if (!IsContainedPath (resumeFilePath, false))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing to access resume file outside ",
				i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
			plan.error = true;
			return plan;
		}
		std::error_code resumeStatusError;
		bool resumeExists = std::filesystem::exists (resumeFilePath, resumeStatusError);
		if (resumeStatusError)
			LogPrint (eLogWarning, "TorrentsTunnel: Can't inspect resume file ",
				i2p::fs::LogPathLabel (resumeFilePath.string ()), " : ", resumeStatusError.message ());
		if (resumeExists)
		{
			if (!torrent->IsComplete ())
			{
				// A resume file is derived data. Only the exact bitfield for
				// this torrent is acceptable and reads are bounded by that
				// size; the read itself never follows a symlink leaf.
				size_t maxResumeSize = (torrent->GetNumPieces () + 7) / 8;
				std::vector<uint8_t> bitfield;
				std::string error;
				bool invalid = false;
				const auto relativeResume = resumeFilePath.lexically_relative (m_TorrentsDir);
				bool readOk = false;
				if (relativeResume.empty () || !IsSafeRelativePath (relativeResume))
				{
					error = "unsafe resume file path";
					invalid = true;
				}
				else if (plan.storageWorker)
				{
					readOk = plan.storageWorker->ReadMetadata (relativeResume, bitfield, error);
					if (readOk && bitfield.size () > maxResumeSize)
					{
						error = "file is too large";
						readOk = false;
					}
					else if (readOk && bitfield.empty ())
					{
						error = "empty file";
						readOk = false;
					}
				}
				else
					readOk = ReadFileBoundedNoFollow (m_TorrentsDir, relativeResume, maxResumeSize, bitfield, error);
				if (!readOk)
				{
					if (error.empty ()) error = "unsafe resume file path";
					LogPrint (eLogWarning, "TorrentsTunnel: Ignoring resume file ",
						i2p::fs::LogPathLabel (resumeFilePath.string ()), " : ", error);
					invalid = true;
				}
				if (invalid)
				{
					plan.removeResume = true;
					plan.resumeComplete = false;
					plan.resumeInvalid = true;
				}
				else if (!torrent->IsBitfieldValid (bitfield))
				{
					LogPrint (eLogWarning, "TorrentsTunnel: Ignoring invalid resume bitfield");
					plan.removeResume = true;
					plan.resumeComplete = false;
					plan.resumeInvalid = true;
				}
				else
					plan.resumeBitfield.emplace (std::move (bitfield));
			}
			else
			{
				plan.removeResume = true;
				plan.resumeComplete = true;
			}
		}
		plan.announceAllowed = !plan.error;
		plan.manageCapacity = !plan.documentStorage && !plan.error;
		return plan;
	}

	void TorrentsTunnel::SetTorrentInitCapacity (Torrent & torrent, bool managed)
	{
		// The single initialization gate publication point. A failed,
		// malformed, containment or stale outcome clears both flags and
		// retires any stale announce request so the instance cannot remain
		// pending or announce from an earlier attempt.
		torrent.m_CapacityPending = false;
		torrent.m_CapacityManaged = managed;
		torrent.m_AnnounceAfterCapacity = false;
	}

	void TorrentsTunnel::InitTorrentFiles (std::shared_ptr<Torrent> torrent)
	{
		if (!torrent) return;
		TorrentInitPlan plan;
		try
		{
			plan = BuildTorrentInitPlan (torrent);
		}
		catch (const std::exception & ex)
		{
			LogPrint (eLogError, "TorrentsTunnel: Torrent initialization planning failed: ", ex.what ());
			plan = { };
			plan.hash = torrent->GetInfoHash ();
			plan.instance = torrent;
			plan.generation = m_TransferGeneration.load (std::memory_order_acquire);
			plan.error = true;
		}
		catch (...)
		{
			LogPrint (eLogError, "TorrentsTunnel: Torrent initialization planning failed");
			plan = { };
			plan.hash = torrent->GetInfoHash ();
			plan.instance = torrent;
			plan.generation = m_TransferGeneration.load (std::memory_order_acquire);
			plan.error = true;
		}
		const auto owner
			= std::weak_ptr<TorrentsTunnel> (std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ()));
		try
		{
			boost::asio::post (GetService (),
				[owner, torrent, plan = std::move (plan)] () mutable
				{
					if (auto tunnel = owner.lock ()) tunnel->CommitTorrentInitPlan (torrent, std::move (plan));
				});
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Can't queue torrent initialization commit");
		}
	}

	void TorrentsTunnel::CommitTorrentInitPlan (std::shared_ptr<Torrent> torrent, TorrentInitPlan plan)
	{
		if (!torrent) return;
		const auto hash = plan.hash;
		TorrentsTunnel * tunnel = this;
		bool live = plan.generation == m_TransferGeneration.load (std::memory_order_acquire)
			&& !m_Stopping.load (std::memory_order_acquire) && !torrent->IsRemoved ()
			&& plan.hash == torrent->GetInfoHash () && plan.instance.lock () == torrent;
		// Stale generations and replacement instances must not mutate a
		// successor. Only this instance's admission gate is released.
		if (tunnel->FindTorrent (hash) != torrent) live = false;
		auto releaseUnusedScratch = [this] (std::shared_ptr<PieceScratch> scratch)
		{
			if (!scratch) return;
			try
			{
				boost::asio::post (GetDiskIOService (),
					[scratch = std::move (scratch)] () mutable { (void)scratch->ReleaseWorkerHandle (); });
			}
			catch (const std::exception &)
			{
			}
		};
		if (!live)
		{
			if (plan.scratchCreated) releaseUnusedScratch (std::move (plan.scratch));
			SetTorrentInitCapacity (*torrent, false);
			return;
		}
		if (plan.malformed)
		{
			if (plan.scratchCreated) releaseUnusedScratch (std::move (plan.scratch));
			SetTorrentInitCapacity (*torrent, false);
			return;
		}

		const auto owner
			= std::weak_ptr<TorrentsTunnel> (std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ()));
		const auto queueResumeCleanup = [this, owner, torrent, hash, generation = plan.generation,
											relativeResume = plan.relativeResumePath] (bool complete)
		{
			if (relativeResume.empty ()) return;
			try
			{
				boost::asio::post (GetDiskIOService (),
					[owner, relativeResume, hash, generation, complete, instance = std::weak_ptr<Torrent> (torrent)] ()
					{
						auto active = owner.lock ();
						auto current = instance.lock ();
						if (!active || !current || active->m_Stopping.load (std::memory_order_acquire)
							|| current->IsRemoved ()
							|| active->m_TransferGeneration.load (std::memory_order_acquire) != generation
							|| active->FindTorrent (hash) != current)
							return;
						std::string removeError;
						const bool removed = active->m_StorageWorker
							? active->m_StorageWorker->RemoveMetadata (relativeResume, removeError)
							: RemoveFileNoFollow (active->m_TorrentsDir, relativeResume, removeError);
						if (!removed && !removeError.empty ())
							LogPrint (eLogWarning,
								complete ? "TorrentsTunnel: Resume removal failed: "
										 : "TorrentsTunnel: Can't remove invalid resume file: ",
								removeError);
					});
			}
			catch (const std::exception &)
			{
				LogPrint (eLogWarning, "TorrentsTunnel: Can't queue resume cleanup");
			}
		};

		// Install delegated resume persistence once on the owning service
		// thread before any file, scratch or resume state is published.
		if (plan.installResumePersistence && plan.storageWorker)
		{
			const auto worker = plan.storageWorker;
			const auto relativeResume = plan.relativeResumePath;
			torrent->SetResumePersistence (
				[worker, relativeResume] (std::span<const uint8_t> bytes, bool remove)
				{
					std::string error;
					return remove ? worker->RemoveMetadata (relativeResume, error)
								  : worker->ReplaceMetadata (relativeResume, bytes, error);
				});
		}
		if (m_TorrentInitCheckpointForTesting)
			m_TorrentInitCheckpointForTesting (TorrentInitCheckpoint::ResumeInstalled, *torrent);

		// Publish every path, part and payload capability in one service
		// callback so snapshots never observe a mixed file layout.
		for (auto & entry : plan.files)
		{
			auto & file = entry.file;
			if (!file) continue;
			if (entry.clearPath)
			{
				file->SetRootDir ({ });
				file->SetFullPath ({ });
			}
			else
			{
				if (entry.setRootDir) file->SetRootDir (entry.rootDir);
				file->SetFullPath (entry.fullPath);
			}
			if (!entry.padding)
			{
				if (plan.payload)
					file->SetPayloadStorage (plan.payload, m_TorrentsDir);
				else if (plan.storageWorker)
					file->SetStorageWorker (plan.storageWorker, m_TorrentsDir);
			}
			if (entry.setPart) file->SetIsPart (entry.isPart);
		}
		if (m_TorrentInitCheckpointForTesting)
			m_TorrentInitCheckpointForTesting (TorrentInitCheckpoint::FilesApplied, *torrent);

		// Scratch ownership stays tunnel-scoped. Installing on the service
		// thread and using Piece::SetScratch's per-piece lock serializes the
		// pointer with service piece operations and disk snapshots.
		if (plan.scratchRequested)
		{
			std::shared_ptr<PieceScratch> scratch;
			{
				std::lock_guard lock (m_PieceScratchMutex);
				if (!m_PieceScratch && plan.scratch) m_PieceScratch = plan.scratch;
				scratch = m_PieceScratch;
			}
			const bool adopted = scratch && scratch == plan.scratch;
			if (plan.scratchCreated && plan.scratch && !adopted) releaseUnusedScratch (std::move (plan.scratch));
			if (scratch)
				for (size_t i = 0; i < torrent->GetNumPieces (); ++i)
					torrent->GetPiece (static_cast<int> (i)).SetScratch (scratch);
		}
		if (m_TorrentInitCheckpointForTesting)
			m_TorrentInitCheckpointForTesting (TorrentInitCheckpoint::ScratchInstalled, *torrent);

		if (plan.error) torrent->SetError (eTorrentErrorFilesystem);
		torrent->m_PayloadAdmitted = plan.announceAllowed && !plan.error;
		SetTorrentInitCapacity (*torrent, plan.manageCapacity);
		if (plan.removeResume)
		{
			queueResumeCleanup (plan.resumeComplete);
		}
		if (!plan.announceAllowed || plan.error) return;

		if (!plan.documentStorage)
		{
			torrent->m_AnnounceAfterCapacity = true;
			QueueCapacityCheck (torrent);
		}
		auto resumeBitfield = std::move (plan.resumeBitfield);
		const bool applyResume = resumeBitfield.has_value () && !torrent->IsComplete ();
		std::vector<bool> presentFiles;
		presentFiles.reserve (plan.files.size ());
		for (const auto & entry : plan.files) presentFiles.push_back (entry.present);
		const bool hasPresentFiles
			= std::any_of (presentFiles.begin (), presentFiles.end (), [] (bool value) { return value; });
		// Apply both disk observations before starting the verifier. An
		// existing file or resume bit is a claim about bytes, and only
		// successful hashing may publish them as available.
		bool verify = hasPresentFiles && torrent->RequestLocalVerificationForExistingFiles (presentFiles) != 0;
		if (applyResume)
		{
			if (torrent->IsBitfieldValid (*resumeBitfield))
			{
				torrent->ApplyBitfield (*resumeBitfield);
				torrent->RequestLocalVerification (false);
				verify = true;
			}
			else
			{
				LogPrint (eLogWarning, "TorrentsTunnel: Ignoring invalid resume bitfield");
				queueResumeCleanup (false);
			}
		}
		if (verify) tunnel->ScheduleLocalVerification (torrent);
		if (plan.documentStorage && !torrent->IsStopped ())
		{
			if (tunnel->m_AdminState[hash].initialDiscoveryPending)
				tunnel->DiscoverAddedTorrent (torrent);
			else
				tunnel->RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
		}
	}

	void TorrentsTunnel::LoadTorrentAdminState (const std::shared_ptr<Torrent> & torrent)
	{
		if (!torrent || torrent->IsRemoved ()) return;
		auto self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		const auto hash = torrent->GetInfoHash ();
		const bool fallbackStopped
			= m_MagnetRecoveryPause.contains (hash) ? m_MagnetRecoveryPause.at (hash) : torrent->IsStopped ();
		auto & status = m_AdminState[hash];
		status = { };
		// Keep admission closed until disk inspection and the
		// persisted pause/privacy policy are both complete.
		torrent->m_PayloadAdmitted = false;
		torrent->m_CapacityPending = true;
		// This is admission of full metainfo. Recovered state takes
		// precedence and no date is inferred from a magnet hint.
		if (!m_ApplyingRecovery && m_HistoryDefault)
		{
			torrent->m_History.enabled = true;
			torrent->m_History.addedHour = i2p::util::GetSecondsSinceEpoch () / 3600;
		}
		torrent->SetStopped (true);
		const auto relative = std::filesystem::path (".openi2pd-state") / (ToHexString (hash) + ".state");
		boost::asio::post (GetDiskIOService (),
			[self, torrent, relative, hash, fallbackStopped, restoring = m_ApplyingRecovery]
			{
				std::vector<uint8_t> bytes;
				std::string error;
				std::error_code ec;
				auto fileStatus = std::filesystem::symlink_status (self->m_TorrentsDir / relative, ec);
				if (ec && ec != std::errc::no_such_file_or_directory) error = "cannot inspect torrent settings";
				if (!ec && std::filesystem::exists (fileStatus))
				{
					(void)ReadFileBoundedNoFollow (
						self->m_TorrentsDir, relative, MAX_TORRENT_LOCAL_STATE_BYTES, bytes, error);
					if (bytes.empty () && error.empty ()) error = "empty torrent settings";
				}
				boost::asio::post (self->GetService (),
					[self, torrent, hash, fallbackStopped, restoring, bytes = std::move (bytes),
						error = std::move (error)] () mutable
					{
						if (self->m_Stopping || self->FindTorrent (hash) != torrent) return;
						auto & status = self->m_AdminState[hash];
						status.loaded = true;
						// Local commands issued during the read take precedence.
						if (status.generation)
						{
							self->SaveTorrentAdminState (torrent);
							return;
						}
						TorrentLocalState state;
						state.stopped = fallbackStopped;
						bool valid = error.empty ();
						if (valid && !bytes.empty ())
							valid
								= DecodeTorrentLocalState (
									  std::string_view (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()),
									  i2p::util::GetSecondsSinceEpoch (), state, error)
								&& state.priorities.size () == torrent->GetFiles ().size ();
						if (valid && !bytes.empty ())
						{
							valid = torrent->SetFilePriorities (state.priorities);
							if (valid)
							{
								torrent->m_InOrder = state.inOrder;
								torrent->m_History = state.history;
								torrent->m_PolicyRevision = NextPageRevision ();
								torrent->GetCommentStore () = std::move (state.comments);
								torrent->SetCommentsEnabled (
									torrent->GetCommentStore ().IsEnabled () && !torrent->IsPrivate ());
							}
						}
						if (!valid) torrent->m_History = { };
						status.error = valid
							? std::string { }
							: (error.empty () ? "invalid torrent settings; explicit resume required" : error);
						status.commentRevision = torrent->GetCommentStore ().Revision ();
						self->RestoreIntent (*torrent, !valid || state.stopped, restoring);
						if (valid) self->SaveTorrentAdminState (torrent);
						if (status.initialDiscoveryPending)
							self->DiscoverAddedTorrent (torrent);
						else if (!torrent->IsStopped ())
							self->RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
					});
			});
	}

	void TorrentsTunnel::SaveTorrentAdminState (const std::shared_ptr<Torrent> & torrent, bool final)
	{
		if (!torrent || torrent->IsRemoved ()) return;
		const bool magnet = !torrent->IsValid ();
		auto & status = m_AdminState[torrent->GetInfoHash ()];
		if (magnet) status.loaded = true;
		++status.generation;
		status.dirty = true;
		if (!status.loaded || (status.pending && !final)) return;
		TorrentLocalState state;
		state.stopped = torrent->IsStopped () && !torrent->m_RecoveryHeld;
		state.inOrder = torrent->m_InOrder;
		torrent->RefreshHistory ();
		state.history = torrent->m_History;
		state.comments = torrent->GetCommentStore ();
		state.priorities = torrent->GetFilePriorities ();
		std::string error;
		std::string content;
		if (magnet)
		{
			TorrentMagnetState record { torrent->GetInfoHash (), std::string (torrent->GetName ()), { },
				state.stopped };
			for (const auto & tier : torrent->GetTrackerTiers ())
				for (const auto & tracker : tier) record.trackers.push_back (tracker);
			content = EncodeTorrentMagnetState (record, error);
		}
		else
			content = EncodeTorrentLocalState (state, error);
		if (content.empty ())
		{
			status.error = error;
			return;
		}
		status.pending = true;
		status.dirty = false;
		status.savedStopped = state.stopped;
		status.history = state.history;
		status.historySavedAt = i2p::util::GetMonotonicSeconds ();
		status.commentRevision = torrent->GetCommentStore ().Revision ();
		const auto hash = torrent->GetInfoHash ();
		const auto generation = status.generation;
		auto self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		const auto relative
			= std::filesystem::path (".openi2pd-state") / (ToHexString (hash) + (magnet ? ".magnet" : ".state"));
		try
		{
			boost::asio::post (GetDiskIOService (),
				[self, torrent, hash, relative, generation, final, magnet, content = std::move (content)]
				{
					// Only shutdown's final immutable snapshot may outlive map
					// membership. Removal revokes even that authority permanently.
					if (torrent->IsRemoved ()
						|| (self->FindTorrent (hash) != torrent
							&& !(final && self->m_Stopping.load (std::memory_order_acquire))))
						return;
					std::string error;
					bool ok = self->m_StorageWorker
						? self->m_StorageWorker->ReplaceMetadata (
							  relative, { reinterpret_cast<const uint8_t *> (content.data ()), content.size () }, error)
						: (CreateDirectoriesWithinRootNoFollow (self->m_TorrentsDir, relative.parent_path ())
							  && WriteFileAtomicNoFollow (
								  self->m_TorrentsDir, relative, content.data (), content.size (), error));
					if (ok && !magnet) self->RecordResolvedPersistence (torrent, false);
					boost::asio::post (self->GetService (),
						[self, torrent, hash, generation, magnet, ok, error = std::move (error)]
						{
							if (self->m_Stopping || self->FindTorrent (hash) != torrent) return;
							if (magnet && torrent->IsValid ()) return;
							auto & status = self->m_AdminState[hash];
							status.pending = false;
							status.error
								= ok ? std::string { } : (error.empty () ? "cannot persist torrent settings" : error);
							if (!ok) status.dirty = true;
							// Coalesced local updates get another immutable write; failures
							// retry only on the bounded status timer, never a hot loop.
							if (ok && status.generation != generation)
								self->SaveTorrentAdminState (torrent);
							else if (ok)
							{
								if (magnet) status.initialDiscoveryReady = true;
								self->DiscoverAddedTorrent (torrent);
							}
						});
				});
		}
		catch (...)
		{
			status.pending = false;
			status.dirty = true;
			status.error = "cannot queue torrent settings";
		}
	}

	void TorrentsTunnel::ResumeWithCapacity (const std::shared_ptr<Torrent> & torrent)
	{
		if (!torrent || torrent->IsRemoved () || m_Stopping || EditingTrackers (torrent)) return;
		if (const auto change = torrent->m_PayloadChange.load ())
		{
			// A paused magnet has no files to recheck. Its first metadata
			// admission will consult the installed factory after the edit.
			if (torrent->IsValid () || TorrentGrant::Changing (change)) return;
			torrent->m_PayloadChange = 0;
		}
		torrent->m_RecoveryHeld = false;
		torrent->SetStopped (false);
		if (torrent->IsStopped ()) return;
		if (torrent->m_CapacityManaged)
		{
			torrent->m_AnnounceAfterCapacity = true;
			QueueCapacityCheck (torrent);
		}
		else if (torrent->GetError () == eTorrentErrorNoError)
		{
			const auto state = m_AdminState.find (torrent->GetInfoHash ());
			if (state != m_AdminState.end () && state->second.initialDiscoveryPending)
				DiscoverAddedTorrent (torrent);
			else
				RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
		}
	}

	void TorrentsTunnel::QueueCapacityCheck (const std::shared_ptr<Torrent> & torrent)
	{
		if (!torrent->m_CapacityManaged || torrent->IsRemoved () || m_Stopping || torrent->m_PayloadChange) return;
		if (torrent->m_CapacityPending)
		{
			torrent->m_CapacityAgain = true;
			return;
		}
		auto session = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		std::weak_ptr<TorrentsTunnel> owner = session;
		const auto generation = m_TransferGeneration.load ();
		auto active = [owner, generation, instance = std::weak_ptr<Torrent> (torrent)]
		{
			auto self = owner.lock ();
			auto item = instance.lock ();
			return self && item && !item->IsRemoved () && !self->m_Stopping
				&& self->m_TransferGeneration.load () == generation && self->FindTorrent (item->GetInfoHash ()) == item;
		};
		auto wanted = torrent->SelectedStorageBytes ();
		torrent->m_CapacityPending = true;
		auto rollback = i2p::modern::ScopeExit ([&] { torrent->m_CapacityPending = false; });
		boost::asio::post (GetDiskIOService (),
			[owner, active, torrent, wanted = std::move (wanted)]
			{
				auto self = owner.lock ();
				if (!self || !active ()) return;
				bool deficit = false, failed = false;
				try
				{
					uint64_t needed = 0;
					std::vector<std::pair<std::filesystem::path, size_t>> missing;
					const auto & files = torrent->GetFiles ();
					for (size_t i = 0; i < files.size (); ++i)
					{
						if (files[i]->IsPadding ()) continue;
						const auto length = files[i]->GetFileLength ();
						if (!wanted[i] && length) continue;
						auto path = files[i]->GetFullFilePath ();
						if (!self->IsContainedPath (path, false))
						{
							failed = true;
							break;
						}
						if (!std::filesystem::exists (path))
						{
							path += ".part";
							if (!self->IsContainedPath (path, false))
							{
								failed = true;
								break;
							}
							if (!std::filesystem::exists (path))
							{
								needed += wanted[i];
								missing.emplace_back (std::move (path), length);
								continue;
							}
						}
						// Sparse extension is not allocated storage.
						uint64_t allocated = std::filesystem::file_size (path);
#ifndef _WIN32
						struct stat status { };
						if (!::lstat (path.c_str (), &status) && status.st_blocks >= 0)
							allocated = std::min<uint64_t> (allocated, static_cast<uint64_t> (status.st_blocks) * 512);
#endif
						if (allocated < wanted[i]) needed += wanted[i] - allocated;
					}
					std::optional<uint64_t> available;
					if (self->m_StorageWorker)
					{
						available = self->m_StorageWorker->AvailableBytes ();
						// Compare only complete MiB. A partial MiB
						// is not proof of a shortfall.
						needed = (needed >> 20) << 20;
					}
					else
					{
						std::error_code ec;
						const auto space = std::filesystem::space (self->m_TorrentsDir, ec);
						if (!ec && space.available != std::numeric_limits<uintmax_t>::max ())
							available = space.available;
					}
					deficit = Torrent::InsufficientSpace (needed, available);
					if (!failed && !deficit)
						for (const auto & [path, size] : missing)
						{
							if (!active ()) return;
							if (!self->CreateAndReserveFile (path, size))
							{
								failed = true;
								break;
							}
						}
				}
				catch (...)
				{
					failed = true;
				}
				boost::asio::post (self->GetService (),
					[owner, active, torrent, deficit, failed]
					{
						auto live = owner.lock ();
						if (!live || !active ()) return;
						torrent->m_CapacityPending = false;
						if (std::exchange (torrent->m_CapacityAgain, false)) return live->QueueCapacityCheck (torrent);
						torrent->m_SpaceDeficit = deficit || failed;
						const bool announce = std::exchange (torrent->m_AnnounceAfterCapacity, false);
						auto state = live->m_AdminState.find (torrent->GetInfoHash ());
						const bool initial
							= state != live->m_AdminState.end () && state->second.initialDiscoveryPending;
						if (deficit || failed)
						{
							if (initial)
								torrent->SetStopped (true);
							else if (!torrent->IsStopped ())
								live->StopTorrent (torrent);
							LogPrint (eLogWarning,
								deficit ? "Torrents: Insufficient payload space"
										: "Torrents: Payload preparation failed");
							return;
						}
						if (torrent->IsStopped ()) return;
						if (initial)
							live->DiscoverAddedTorrent (torrent);
						else if (announce)
							live->RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
						for (const auto & peer : torrent->GetConnections ()) peer->RefreshFileSelection ();
					});
			});
		rollback.dismiss ();
	}

	bool TorrentsTunnel::CreateAndReserveFile (const std::filesystem::path & filePath, size_t reserve)
	{
		if (!IsContainedPath (filePath, false))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing to create file outside ",
				i2p::fs::LogPathLabel (m_TorrentsDir.string ()));
			return false;
		}
		std::error_code statusError;
		bool exists = std::filesystem::exists (filePath, statusError);
		if (statusError || exists)
		{
			if (statusError)
				LogPrint (eLogError, "TorrentsTunnel: Can't inspect ",
					i2p::fs::LogPathLabel (filePath.string ()), " : ", statusError.message ());
			return false;
		}

		auto relative = filePath.lexically_relative (m_TorrentsDir);
		if (relative.empty () || !IsSafeRelativePath (relative))
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing unsafe file path ",
				i2p::fs::LogPathLabel (filePath.string ()));
			return false;
		}
		if (m_StorageWorker)
		{
			// Allocation belongs to the storage capability, not to the network-
			// capable parent. Failure never retries through direct filesystem
			// IO.
			std::string error;
			const auto handle = m_StorageWorker->Register (relative, reserve, error, true);
			if (!handle)
			{
				LogPrint (eLogError, "TorrentsTunnel: Storage allocation failed: ", error);
				return false;
			}
			return m_StorageWorker->Release (handle, error);
		}
		// Create every missing directory with mkdirat/openat(O_NOFOLLOW) on
		// POSIX instead of create_directories(), which would follow a symlink
		// planted in an intermediate component. On Windows the components are
		// checked for reparse points before creation.
		if (!CreateDirectoriesWithinRootNoFollow (m_TorrentsDir, relative.parent_path ()))
		{
			LogPrint (eLogError, "TorrentsTunnel: Can't create subdirs for ",
				i2p::fs::LogPathLabel (filePath.string ()));
			return false;
		}
		if (!CreateFileWithSizeNoFollow (m_TorrentsDir, relative, reserve))
		{
			LogPrint (eLogError, "TorrentsTunnel: Can't create file ",
				i2p::fs::LogPathLabel (filePath.string ()));
			return false;
		}
		if (!IsContainedPath (filePath, false))
		{
			// A replacement is not ours to unlink.
			LogPrint (eLogError, "TorrentsTunnel: Refusing to use changed file path ",
				i2p::fs::LogPathLabel (filePath.string ()));
			return false;
		}
		return true;
	}

	void TorrentsTunnel::CompleteTorrent (std::shared_ptr<Torrent> torrent)
	{
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self || self->m_Stopping || !torrent || torrent->IsRemoved () || torrent->m_PayloadChange
			|| self->FindTorrent (torrent->GetInfoHash ()) != torrent)
			return;
		// Selection belongs to the service thread. Capture its immutable
		// admission snapshot instead of reading priority vectors on disk.
		// Recheck both selection and verification before publishing success.
		if (!torrent->AreAllSelectedPiecesVerified ()) return;
		const auto priorities = torrent->GetFilePriorities ();
		std::vector<std::pair<size_t, std::shared_ptr<TorrentFile>>> selectedFiles;
		size_t fileIndex = 0;
		for (const auto & file : torrent->GetFiles ())
		{
			const auto index = fileIndex++;
			if (torrent->GetFilePriority (index)) selectedFiles.emplace_back (index, file);
		}
		// Queued work must not keep the tunnel and its executor alive in
		// a cycle when the destination stops without draining its queue.
		const std::weak_ptr<TorrentsTunnel> weakSelf = self;
		boost::asio::post (self->GetDiskIOService (),
			[weakSelf, torrent, priorities, selectedFiles = std::move (selectedFiles)] ()
			{
				auto self = weakSelf.lock ();
				if (!self) return;
				// FindTorrent serializes its registry lookup with removal.
				// Exact object identity also rejects a later run's same hash.
				// This check does not cancel an already executing disk call.
				if (self->m_Stopping || torrent->IsRemoved () || torrent->m_PayloadChange
					|| self->FindTorrent (torrent->GetInfoHash ()) != torrent)
					return;
				bool completed = true;
				for (const auto & [currentFile, it] : selectedFiles)
				{
					if (self->m_Stopping || torrent->IsRemoved () || torrent->m_PayloadChange
						|| self->FindTorrent (torrent->GetInfoHash ()) != torrent)
						return;
					if (it->IsPadding ()) continue;
					if (!it->GetFileLength ())
					{
						it->Complete ();
						continue;
					}
					if (!torrent->IsFileComplete (currentFile))
					{
						completed = false;
						continue;
					}
					if (it->HasFinalNameStorage ())
					{
						it->Complete ();
						continue;
					}
					auto partFilePath = it->GetFullFilePath ();
					partFilePath += ".part";
					if (self->m_StorageWorker)
					{
						it->Close ();
						std::string error;
						if (self->m_StorageWorker->Promote (partFilePath.lexically_relative (self->m_TorrentsDir),
								it->GetFullFilePath ().lexically_relative (self->m_TorrentsDir), it->GetFileLength (),
								error))
							it->Complete ();
						else
						{
							completed = false;
							LogPrint (eLogError, "TorrentsTunnel: Isolated promotion failed: ", error);
						}
						continue;
					}
					// Recheck both ends immediately before the rename. A part
					// file that became a symlink is not a completed download,
					// and a symlinked final path is never replaced.
					if (!self->IsContainedPath (partFilePath, false)
						|| !self->IsContainedPath (it->GetFullFilePath (), false))
					{
						completed = false;
						LogPrint (eLogError, "TorrentsTunnel: Refusing to rename through unsafe path ",
							i2p::fs::LogPathLabel (partFilePath.string ()));
						continue;
					}
					it->Close ();
					if (PromoteFileNoFollow (self->m_TorrentsDir,
							it->GetFullFilePath ().lexically_relative (self->m_TorrentsDir), it->GetFileLength ()))
						it->Complete ();
					else
					{
						// Missing, shared or competing names cannot prove
						// that verified pieces are backed by the intended
						// data on disk. Fail closed: report the storage error
						// and make the covering pieces downloadable again
						// instead of publishing the file (and the torrent) as
						// complete with missing payload.
						completed = false;
						LogPrint (eLogError, "TorrentsTunnel: ", i2p::fs::LogPathLabel (partFilePath.string ()),
							" unavailable; withholding completion of ",
							i2p::fs::LogPathLabel (it->GetFullFilePath ().string ()));
						torrent->SetError (eTorrentErrorFilesystem);
						// Piece state belongs to the service thread; the disk
						// worker only reports the failure.
						const auto hash = torrent->GetInfoHash ();
						boost::asio::post (self->GetService (),
							[weakSelf, torrent, hash, currentFile] ()
							{
								auto self = weakSelf.lock ();
								if (!self) return;
								if (self->m_Stopping || torrent->m_PayloadChange || self->FindTorrent (hash) != torrent)
									return;
								if (torrent->InvalidateFilePieces (currentFile))
								{
									LogPrint (eLogError,
										"TorrentsTunnel: Marked pieces for re-download after a missing payload in ",
										i2p::fs::LogPathLabel (torrent->GetFullPath ().string ()));
									// Persist the withdrawn pieces, so the stale
									// bitmap cannot survive a restart even
									// before the next successful write.
									boost::asio::post (self->GetDiskIOService (),
										[weakSelf, torrent, hash] ()
										{
											auto self = weakSelf.lock ();
											if (!self) return;
											if (self->m_Stopping || self->FindTorrent (hash) != torrent) return;
											torrent->SaveTorrentResumeFile ();
										});
								}
							});
					}
				}

				if (completed)
				{
					// Publish only to the same live session and selection.
					// Piece invalidation or a priority edit during promotion
					// requires another pass instead of stale completion.
					boost::asio::post (self->GetService (),
						[weakSelf, torrent, priorities] ()
						{
							auto self = weakSelf.lock ();
							if (!self) return;
							if (self->m_Stopping || torrent->IsRemoved () || torrent->m_PayloadChange
								|| self->FindTorrent (torrent->GetInfoHash ()) != torrent
								|| priorities != torrent->GetFilePriorities ()
								|| !torrent->AreAllSelectedPiecesVerified ())
								return;
							LogPrint (eLogInfo, "TorrentsTunnel: Download complete ",
								ToHexString (torrent->GetInfoHash ()));
							torrent->SetSelectedComplete ();
							// The resume bitfield remains for skipped/unwanted
							// ranges; SaveTorrentResumeFile removes it only when
							// every piece is complete.
							const auto hash = torrent->GetInfoHash ();
							boost::asio::post (self->GetDiskIOService (),
								[weakSelf, torrent, hash] ()
								{
									auto self = weakSelf.lock ();
									if (!self) return;
									if (self->m_Stopping || self->FindTorrent (hash) != torrent) return;
									torrent->SaveTorrentResumeFile ();
								});
							// Tracker parity: event=completed is a whole-torrent
							// statement. A skip-selected torrent is complete for
							// the UI, but its unselected pieces are still missing,
							// so it sends a regular announce now and the completed
							// event only after the last piece has been fetched and
							// verified too. RequestTracker() enforces the same gate
							// defensively through GetAnnounceProgress().
							const auto trackerEvent = torrent->GetAnnounceProgress ().completed
								? eTrackerAnnounceEventCompleted
								: eTrackerAnnounceEventNone;
							self->RequestTorrentTrackers (torrent, trackerEvent);
							// close seed connections, reset stats and tell remaining
							// peers that we are no longer interested.
							auto conns = torrent->GetConnections ();
							for (auto it : conns) it->TorrentComplete ();
						});
				}
			});
	}

	void TorrentsTunnel::ScheduleLocalVerification (const std::shared_ptr<Torrent> & torrent)
	{
		if (m_Stopping || !torrent || !torrent->IsLocalVerificationRequested ()) return;
		if (!torrent->BeginLocalVerification ()) return; // a pass is already chained
		VerifyNextLocalPiece (torrent);
	}

	void TorrentsTunnel::VerifyNextLocalPiece (const std::shared_ptr<Torrent> & torrent)
	{
		if (!torrent) return;
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		const auto infoHash = torrent->GetInfoHash ();
		if (!self || m_Stopping || torrent->IsRemoved () || FindTorrent (infoHash) != torrent)
		{
			torrent->EndLocalVerification ();
			return;
		}
		// Only the running handler retains the owner. An abandoned queue
		// must not keep the tunnel and destination executor alive together.
		const std::weak_ptr<TorrentsTunnel> weakSelf = self;
		const auto generation = torrent->Verification ().generation;
		const int index = torrent->GetNextPieceToVerify ();
		if (index < 0)
		{
			torrent->EndLocalVerification ();
			if (std::exchange (torrent->m_PayloadChecking, false))
			{
				const auto pass = torrent->Verification ();
				if (pass.checked == pass.total) torrent->m_PayloadChange = 0;
			}
			LogPrint (eLogInfo, "TorrentsTunnel: Local data verification finished");
			// Persist the corrected bitfield (a mismatch invalidated its
			// piece). Promotion/completion is decided by CompleteTorrent(),
			// which requires every piece to be verified.
			const auto hash = infoHash;
			boost::asio::post (GetDiskIOService (),
				[weakSelf, torrent, hash, generation] ()
				{
					auto self = weakSelf.lock ();
					if (!self || self->m_Stopping || torrent->IsRemoved () || self->FindTorrent (hash) != torrent)
						return;
					if (torrent->Verification ().generation != generation) return;
					torrent->SaveTorrentResumeFile ();
					boost::asio::post (self->GetService (),
						[weakSelf, torrent, hash, generation] ()
						{
							auto self = weakSelf.lock ();
							if (!self || self->m_Stopping || torrent->IsRemoved ()
								|| self->FindTorrent (hash) != torrent
								|| torrent->Verification ().generation != generation)
								return;
							// Selection can change while persistence is running.
							// Its priority vectors belong to this service thread.
							if (!torrent->IsComplete () && torrent->AreAllSelectedPiecesVerified ())
								self->CompleteTorrent (torrent);
							auto state = self->m_AdminState.find (hash);
							if (state != self->m_AdminState.end () && state->second.initialDiscoveryPending)
								self->DiscoverAddedTorrent (torrent);
							else if (state != self->m_AdminState.end () && state->second.announceOnWake
								&& self->CanDiscoverTorrent (torrent))
							{
								self->RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
								if (self->m_DHT && !torrent->IsPrivate ())
									self->m_DHT->GetPeersAndAnnounce (torrent);
							}
						});
				});
			return;
		}
		// One disk job per piece. Only the running job retains the
		// tunnel. A failed post releases the pass for a later tick.
		auto release = i2p::modern::ScopeExit ([&] { torrent->EndLocalVerification (generation); });
		const auto epoch = torrent->GetPiece (index).GetBlockEpoch ();
		boost::asio::post (GetDiskIOService (),
			[weakSelf, torrent, hash = infoHash, index, generation, epoch] ()
			{
				auto retire = i2p::modern::ScopeExit ([&] { torrent->EndLocalVerification (generation); });
				auto self = weakSelf.lock ();
				if (!self || self->m_Stopping || torrent->IsRemoved () || self->FindTorrent (hash) != torrent) return;
				const auto job = torrent->Verification ();
				if (!job.active || job.generation != generation) return;
				Piece & piece = torrent->GetPiece (index);
				bool mismatch = false;
				const bool verified = piece.VerifyPendingPayload (
					torrent->GetPieceFileFragments (index), epoch, self->m_Stopping, &mismatch);
				boost::asio::post (self->GetService (),
					[weakSelf, torrent, hash, index, generation, epoch, verified, mismatch] ()
					{
						auto finish = i2p::modern::ScopeExit ([&] { torrent->EndLocalVerification (generation); });
						auto self = weakSelf.lock ();
						if (!self || self->m_Stopping || torrent->IsRemoved () || self->FindTorrent (hash) != torrent)
							return;
						if (!torrent->ApplyVerification (generation, index, epoch, verified, mismatch)) return;
						finish.dismiss ();
						self->VerifyNextLocalPiece (torrent);
					});
				retire.dismiss ();
			});
		release.dismiss ();
	}

	std::shared_ptr<Torrent> TorrentsTunnel::FindTorrent (const Torrent::InfoHash & infoHash) const
	{
		std::lock_guard<std::mutex> l (m_TorrentsMutex);
		auto it = m_Torrents.find (infoHash);
		if (it != m_Torrents.end ()) return it->second;
		return nullptr;
	}

	std::shared_ptr<Torrent> TorrentsTunnel::FindTorrentByID (int id) const
	{
		std::lock_guard<std::mutex> l (m_TorrentsMutex);
		auto it = m_TorrentsByID.find (id);
		if (it != m_TorrentsByID.end ()) return it->second.lock ();
		return nullptr;
	}

	std::vector<int> TorrentsTunnel::GetTorrentIDs () const
	{
		std::vector<int> ids;
		std::lock_guard<std::mutex> l (m_TorrentsMutex);
		for (const auto & it : m_TorrentsByID)
			if (!it.second.expired ()) ids.push_back (it.first);
		return ids;
	}

	std::list<std::shared_ptr<Torrent>> TorrentsTunnel::GetTorrents () const
	{
		std::list<std::shared_ptr<Torrent>> torrents;
		std::lock_guard<std::mutex> l (m_TorrentsMutex);
		for (const auto & it : m_Torrents) torrents.push_back (it.second);
		return torrents;
	}

	void TorrentsTunnel::RefreshGrantEpochLocked ()
	{
		const auto current = TorrentGrant::Epoch ();
		if (current == m_GrantEpoch) return;
		m_ListRevision = NextPageRevision ();
		m_GrantEpoch = current;
	}

	bool TorrentsTunnel::SelectOrdered (const ControlPage & page, ControlSlice & slice,
		std::vector<std::pair<int, std::shared_ptr<Torrent>>> & selected)
	{
		const auto & order = page.order;
		if (page.section != PageSection::List || page.torrentId || page.limit == 0 || page.limit > 16
			|| (order != "id" && order != "name" && order != "size" && order != "status" && order != "progress"
				&& order != "ratio" && order != "down" && order != "up" && order != "peers")
			|| page.filter.size () > 256
			|| std::ranges::any_of (page.filter, [] (unsigned char c) { return c < 32 || c == 127; }))
			return false;
		const auto now = i2p::util::GetMonotonicSeconds ();
		OrderedList * list = nullptr;
		if (page.cursor)
		{
			if (!page.filter.empty () || !page.revision) return false;
			for (auto & current : m_OrderedLists)
				if (current.cursor == page.cursor && current.revision == page.revision && now - current.created < 120
					&& order == current.order && page.descending == current.descending)
					list = &current;
		}
		else
		{
			if (page.offset || page.revision) return false;
			if (!m_ListQueries || now - m_ListBudgetStart >= 60)
			{
				m_ListBudgetStart = now;
				m_ListQueries = 0;
			}
			if (m_ListQueries >= 24) return false;
			++m_ListQueries;
			// Snapshot owners under the registry lock. Do not call
			// into a transfer or sort while holding that lock.
			OrderedList next;
			std::vector<std::pair<int, std::shared_ptr<Torrent>>> owners;
			{
				std::lock_guard lock (m_TorrentsMutex);
				if (m_TorrentsByID.size () > 8192) return false;
				RefreshGrantEpochLocked ();
				next.revision = m_ListRevision;
				owners.reserve (m_TorrentsByID.size ());
				for (const auto & [id, weak] : m_TorrentsByID) owners.emplace_back (id, weak.lock ());
			}
			struct Key
			{
				int id = 0;
				uint64_t value = 0;
				double fraction = 0;
				std::string text;
			};
			const auto lower = [] (std::string value)
			{
				for (auto & c : value)
					if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + ('a' - 'A'));
				return value;
			};
			const auto filter = lower (page.filter);
			std::vector<Key> keys;
			keys.reserve (owners.size ());
			size_t nameBudget = 8 * 1024 * 1024, progressBudget = 4 * 1024 * 1024;
			for (const auto & [id, torrent] : owners)
			{
				if (!torrent || torrent->IsRemoved ()) return false;
				Key key;
				key.id = id;
				if (order == "name" || !filter.empty ())
				{
					const auto name = torrent->GetName ();
					if (name.size () > nameBudget) return false;
					nameBudget -= name.size ();
					auto folded = lower (std::string (name));
					if (!filter.empty () && folded.find (filter) == std::string::npos
						&& ToHexString (torrent->GetInfoHash ()).find (filter) == std::string::npos)
						continue;
					if (order == "name") key.text = std::move (folded);
				}
				if (order == "id")
					key.value = static_cast<uint64_t> (id);
				else if (order == "size")
					key.value = torrent->GetLength ();
				else if (order == "status")
					key.text = TorrentStatusToken (torrent->GetStatus ());
				else if (order == "down")
					key.value = torrent->GetDownloadRate ();
				else if (order == "up")
					key.value = torrent->GetUploadRate ();
				else if (order == "peers")
					key.value = torrent->GetConnections ().size ();
				else if (order == "ratio")
				{
					const auto down = torrent->GetDownloaded ();
					if (down) key.fraction = static_cast<double> (torrent->GetUploaded ()) / static_cast<double> (down);
				}
				else if (order == "progress")
				{
					const auto units = torrent->GetFiles ().size () + torrent->GetNumPieces ();
					if (units > progressBudget) return false;
					progressBudget -= units;
					const auto wanted = torrent->GetSelectedWantedBytes ();
					key.fraction = wanted
						? std::min (1.0,
							  static_cast<double> (torrent->GetSelectedVerifiedBytes ()) / static_cast<double> (wanted))
						: (torrent->IsComplete () ? 1.0 : 0.0);
				}
				keys.push_back (std::move (key));
			}
			std::ranges::sort (keys,
				[&page] (const Key & a, const Key & b)
				{
					const auto left = std::tie (a.text, a.value, a.fraction);
					const auto right = std::tie (b.text, b.value, b.fraction);
					if (left == right) return a.id < b.id;
					return page.descending ? right < left : left < right;
				});
			next.ids.reserve (keys.size ());
			for (const auto & key : keys) next.ids.push_back (key.id);
			next.cursor = NextPageRevision ();
			next.order = order;
			next.descending = page.descending;
			next.created = now;
			list = &m_OrderedLists[m_NextList++ % m_OrderedLists.size ()];
			*list = std::move (next);
		}
		// Expiry or ID reuse requires a fresh query. Never return
		// an unfiltered first page as a stale filtered result.
		std::lock_guard lock (m_TorrentsMutex);
		RefreshGrantEpochLocked ();
		if (!list || list->revision != m_ListRevision || (page.offset && page.offset >= list->ids.size ()))
		{
			slice.revision = m_ListRevision;
			slice.stale = true;
			return true;
		}
		slice = ControlSlice::Read (page, list->ids.size (), m_ListRevision);
		slice.cursor = list->cursor;
		for (size_t i = 0; i < slice.count; ++i)
		{
			const int id = list->ids[slice.offset + i];
			selected.emplace_back (id, m_TorrentsByID.at (id).lock ());
		}
		return true;
	}

	std::optional<TorrentsSnapshot> TorrentsTunnel::BuildControlSnapshot (ControlPage page)
	{
		TorrentsSnapshot snapshot { };
		snapshot.tunnelName = m_Name;
		if (!page.magnetSlots.empty ())
		{
			// Slot numbers are reusable. Authorize the complete
			// selection against one live tracker generation.
			if (page.section != PageSection::Trackers || !page.revision || page.offset || page.magnetSlots.size () > 16)
				return snapshot;
			auto torrent = FindTorrentByID (page.torrentId);
			if (!torrent || torrent->m_TrackerRevision != page.revision || EditingTrackers (torrent)) return snapshot;
			std::vector<std::string> urls;
			for (auto slot : page.magnetSlots)
			{
				if (!slot || slot > m_Trackers.size () || !IsTorrentTracker (slot - 1, *torrent)) return snapshot;
				auto endpoint = GetTrackerAnnounce (slot - 1);
				if (!ResolveCatalogTracker (endpoint, false)) return snapshot;
				urls.push_back (std::move (endpoint));
			}
			TorrentInfo info { };
			info.magnet = BuildTorrentMagnet (*torrent, urls, &snapshot.magnetTooLong);
			if (info.magnet.empty ()) return snapshot;
			info.id = page.torrentId;
			info.hash = ToHexString (torrent->GetInfoHash ());
			info.trackerRevision = page.revision;
			snapshot.torrents.push_back (std::move (info));
			return snapshot;
		}
		snapshot.session.downloadKiB = m_TransferLimits.downloadKiB;
		snapshot.session.uploadKiB = m_TransferLimits.uploadKiB;
		snapshot.session.uploadSlots = m_TransferLimits.uploadSlots;
		snapshot.session.protocolRejected = m_ProtocolBackoff.rejected;
		snapshot.session.protocolWindowSeconds = ProtocolBackoff::Window;
		snapshot.session.activeUploadSlots = m_ActiveUploadSlots;
		snapshot.session.inboxRevision = m_InboxRevision;
		snapshot.session.inboxEnabled = m_InboxEnabled;
		snapshot.session.inboxError = m_InboxError;
		snapshot.session.inboxFull = InboxFull ();
		for (const auto & item : m_Inbox) snapshot.session.inbox.push_back (item.preview);
		snapshot.session.catalogRevision = m_StartupRecoveryPending ? 0 : m_CatalogRevision;
		snapshot.session.catalogPending = static_cast<bool> (m_CatalogWrite);
		snapshot.session.catalogError = m_CatalogError;
		snapshot.session.catalog = m_Catalog;
		snapshot.session.idleRevision = m_IdleRevision;
		snapshot.session.idleEnabled = m_IdleEnabled;
		if (const auto destination = GetLocalDestination (); destination && m_IdleCapable)
		{
			snapshot.session.idleAvailable = destination->GetRefCounter () == 1;
			if (auto pool = destination->GetTunnelPool ())
			{
				using Demand = TorrentIdlePolicy::Demand;
				switch (pool->GetDemand ())
				{
				case Demand::Active: break;
				case Demand::Reduced: snapshot.session.demand = "reduced"; break;
				case Demand::Suspended: snapshot.session.demand = "suspended"; break;
				}
			}
		}
		snapshot.fetch = m_Fetch;
		snapshot.creation = m_Creation;
		if (m_CreationProgress)
		{
			snapshot.creation.totalBytes = m_CreationProgress->totalBytes.load ();
			snapshot.creation.bytesDone
				= std::min (m_CreationProgress->bytesDone.load (), snapshot.creation.totalBytes);
			snapshot.creation.totalFiles = m_CreationProgress->totalFiles.load ();
			snapshot.creation.filesDone
				= std::min (m_CreationProgress->filesDone.load (), snapshot.creation.totalFiles);
		}
		snapshot.dht.supported = SupportsDHT ();
		snapshot.maxPeersPerTorrent = ClampToInt (PeerCeiling ());
		snapshot.session.limitsRevision = m_StartupRecoveryPending ? 0 : m_LimitsRevision;
		snapshot.session.limitsPending = static_cast<bool> (m_LimitsWrite);
		snapshot.session.limitsError = m_LimitsError;
		snapshot.session.limitsConfigured = m_LimitsConfigured;
		snapshot.session.limitsPersisted = m_LimitsPersisted;
		snapshot.session.limitsClamped = m_LimitsClamped;
		snapshot.session.startup = m_StartupPolicy;
		snapshot.session.historyDefault = m_HistoryDefault;
		snapshot.session.startupRevision = m_StartupRecoveryPending ? 0 : m_StartupRevision;
		snapshot.session.startupPending = static_cast<bool> (m_StartupWrite);
		snapshot.session.startupError = m_StartupError;
		const auto deadline = m_StartupAt + 60ULL * m_StartupPolicy.minutes;
		const auto sample = i2p::util::GetMonotonicSeconds ();
		if (deadline > sample) snapshot.session.startupRemainingSeconds = deadline - sample;
		snapshot.maxTotalPeers = ClampToInt (MAX_TOTAL_PEERS);
		if (m_DHT)
		{
			snapshot.dht.numNodes = ClampToInt (m_DHT->GetNumNodes ());
			snapshot.dht.numBuckets = ClampToInt (m_DHT->GetNumBuckets ());
			snapshot.dht.numTorrents = ClampToInt (m_DHT->GetNumTorrents ());
			snapshot.dht.numHeardFrom = ClampToInt (m_DHT->GetNumHeardFrom ());
			snapshot.dht.numFailedPeers = ClampToInt (m_DHT->GetNumFailedPeers ());
		}

		// Select under the same lock as insertion and ID reuse.
		// Retain only the requested owners for expensive rendering.
		std::vector<std::pair<int, std::shared_ptr<Torrent>>> selected;
		if (!page.order.empty () || page.cursor || !page.filter.empty ())
		{
			if (!SelectOrdered (page, snapshot.page, selected)) return std::nullopt;
			snapshot.listRevision = snapshot.page.revision;
		}
		else
		{
			std::lock_guard lock (m_TorrentsMutex);
			// Bind the list revision to the same membership read as the
			// row. A picker can return after removal and reuse of its ID.
			RefreshGrantEpochLocked ();
			snapshot.listRevision = m_ListRevision;
			if (page.section == PageSection::List || page.section == PageSection::Session)
			{
				snapshot.page = ControlSlice::Read (page, m_TorrentsByID.size (), m_ListRevision);
				size_t index = 0;
				for (const auto & [id, weak] : m_TorrentsByID)
				{
					const auto torrent = weak.lock ();
					if (!torrent) return std::nullopt;
					snapshot.session.downloaded += torrent->GetDownloaded ();
					snapshot.session.uploaded += torrent->GetUploaded ();
					snapshot.session.metadataUploaded += torrent->m_MetadataUploaded;
					snapshot.session.metadataRejected += torrent->m_MetadataRejected;
					const auto bound = ClampToInt (torrent->PeerLimit ());
					if (!snapshot.session.minEffective || bound < snapshot.session.minEffective)
						snapshot.session.minEffective = bound;
					snapshot.session.maxEffective = std::max (snapshot.session.maxEffective, bound);
					if (torrent->IsStopped ())
						++snapshot.session.paused;
					else
						++snapshot.session.active;
					if (page.section == PageSection::List && snapshot.page.Includes (index))
						selected.emplace_back (id, torrent);
					++index;
				}
			}
			else if (auto it = m_TorrentsByID.find (page.torrentId); it != m_TorrentsByID.end ())
				selected.emplace_back (page.torrentId, it->second.lock ());
		}
		auto nowMonotonic = i2p::util::GetMonotonicMilliseconds ();
		auto nowEpoch = i2p::util::GetMillisecondsSinceEpoch ();

		for (const auto & [id, torrent] : selected)
		{
			if (!torrent || torrent->IsRemoved ()) return std::nullopt;

			TorrentInfo info { };
			info.id = id;
			info.name = std::string (torrent->GetName ());
			info.status = std::string (TorrentStatusToken (torrent->GetStatus ()));
			info.error = std::string (torrent->GetErrorStr ());
			info.hash = ToHexString (torrent->GetInfoHash ());
			info.magnet = BuildTorrentMagnet (*torrent);
			info.metaComment = std::string (torrent->GetMetaComment ());
			info.createdBy = std::string (torrent->GetCreatedBy ());

			const auto total = torrent->GetLength ();
			const auto wanted = torrent->GetSelectedWantedBytes ();
			const auto have = torrent->GetSelectedVerifiedBytes ();
			const auto left = wanted > have ? wanted - have : 0;
			info.totalSize = total;
			info.wantedSize = wanted;
			info.have = have;
			info.privateTorrent = torrent->IsPrivate ();
			info.swarmSeed = torrent->IsSwarmSeed ();
			info.inOrder = torrent->m_InOrder;
			info.historyEnabled = torrent->m_History.enabled;
			if (const auto source = TorrentHttpResource::Parse (torrent->GetWebSeed ()))
			{
				info.webHost = source->host;
				if (source->port != 80) info.webHost += ":" + std::to_string (source->port);
				info.webEnabled = torrent->m_WebEnabled;
				info.webActive = torrent->IsWebSeedActive ();
				info.webSlot = static_cast<uint32_t> (torrent->m_WebSelection + 1);
				info.webTotal = static_cast<uint32_t> (torrent->m_WebSources.size ());
			}
			info.uploadedHistory = torrent->m_History.uploaded;
			torrent->RefreshHistory ();
			info.activityHour = torrent->m_History.activityHour;
			info.addedHour = torrent->m_History.addedHour;
			info.completedHour = torrent->m_History.completedHour;
			info.downloaded = torrent->GetDownloaded ();
			info.uploaded = torrent->GetUploaded ();
			info.metadataUploaded = torrent->m_MetadataUploaded;
			info.metadataRejected = torrent->m_MetadataRejected;
			info.recoveryHeld = torrent->m_RecoveryHeld;
			info.verification = torrent->Verification ();
			info.trackerRevision = torrent->m_TrackerRevision;
			info.lastTrackerEdit = torrent->m_LastTrackerEdit;
			info.trackerPending = EditingTrackers (torrent);
			info.trackerError = torrent->m_TrackerEditFailed;
			info.downRate = torrent->GetDownloadRate ();
			info.upRate = torrent->GetUploadRate ();
			const auto connections = torrent->GetConnections ();
			info.peers = ClampToInt (connections.size ());
			info.maxPeers = ClampToInt (torrent->PeerLimit ());
			info.percent = wanted ? std::min (100.0, 100.0 * static_cast<double> (have) / static_cast<double> (wanted))
								  : (torrent->IsComplete () ? 100.0 : 0.0);
			if (!torrent->IsComplete () && left && info.downRate)
				info.etaSeconds = (left + info.downRate - 1) / info.downRate;

			int seeders = 0, leechers = 0;
			size_t trackerTotal = 0;
			for (size_t trackerID = 0; trackerID < m_Trackers.size (); trackerID++)
			{
				if (!IsTorrentTracker (trackerID, *torrent)) continue;
				++trackerTotal;
				seeders = std::max (seeders, torrent->GetNumSeeders (trackerID));
				leechers = std::max (leechers, torrent->GetNumLeechers (trackerID));
			}
			info.seeders = seeders;
			info.leechers = leechers;
			if (page.section == PageSection::List)
			{
				snapshot.torrents.push_back (std::move (info));
				continue;
			}
			if (!torrent->IsPrivate ())
			{
				const auto & store = torrent->GetCommentStore ();
				info.commentsEnabled = store.IsEnabled ();
				info.commentView = store.View ();
				auto view = store.Present ();
				info.comments = std::move (view.rows);
				info.ratingCount = view.votes;
				info.averageRating = view.average;
			}
			std::sort (info.comments.begin (), info.comments.end (),
				[] (const i2p::torrents::TorrentComment & left, const i2p::torrents::TorrentComment & right)
				{
					if (left.time != right.time) return left.time > right.time;
					return left.localId > right.localId;
				});
			info.commentCount = info.comments.size ();
			// Classification for clients that cannot see every record at
			// once: TORRENT-DETAIL emits a bounded page, so the operator needs
			// totals to page and to decide whether hidden entries exist.
			for (const auto & comment : info.comments)
			{
				if (comment.hidden)
					++info.commentHiddenCount;
				else
					++info.commentVisibleCount;
				if (comment.local) ++info.commentLocalCount;
			}

			if (auto state = m_AdminState.find (torrent->GetInfoHash ()); state != m_AdminState.end ())
			{
				info.commentPersistenceError = state->second.error;
				info.settingsPending = state->second.pending || state->second.dirty;
				if (state->second.loaded && torrent->IsValid ()) info.policyRevision = torrent->m_PolicyRevision;
			}

			const bool detail = page.section == PageSection::Detail;
			if (page.section == PageSection::WebSeeds)
			{
				snapshot.page = ControlSlice::Read (page, info.webTotal, info.policyRevision);
				const auto seconds = i2p::util::GetMonotonicSeconds ();
				for (size_t n = 0; n < snapshot.page.count; ++n)
				{
					const auto index = snapshot.page.offset + n;
					const auto & item = torrent->m_WebSources[index];
					const auto source = TorrentHttpResource::Parse (item.url);
					if (!source) return std::nullopt;
					auto host = source->host;
					if (source->port != 80) host += ":" + std::to_string (source->port);
					const auto retry = item.retry->load ();
					info.webSources.push_back (
						{ static_cast<uint32_t> (index + 1), std::move (host), retry > seconds ? retry - seconds : 0 });
				}
			}
			const auto fileTotal = torrent->GetFiles ().size ();
			if (torrent->m_PageFileCount != fileTotal)
			{
				torrent->m_FileRevision = NextPageRevision ();
				torrent->m_PageFileCount = fileTotal;
			}
			const auto files = ControlSlice::Read (page, fileTotal, torrent->m_FileRevision);
			if (page.section == PageSection::Files) snapshot.page = files;
			if (detail || page.section == PageSection::Files)
			{
				const auto filesCompleted = torrent->GetFilesCompleted ();
				size_t fileIndex = 0;
				for (const auto & file : torrent->GetFiles ())
				{
					if (info.files.size () >= files.count) break;
					if (!files.Includes (fileIndex))
					{
						++fileIndex;
						continue;
					}
					TorrentFileInfo fileInfo { };
					fileInfo.name = GetDisplayFilePath (file->GetFullFilePath ());
					fileInfo.length = file->GetFileLength ();
					fileInfo.completed = fileIndex < filesCompleted.size () ? filesCompleted[fileIndex] : 0;
					fileInfo.priority = torrent->GetFilePriority (fileIndex);
					info.files.push_back (std::move (fileInfo));
					fileIndex++;
				}
			}

			if (detail || page.section == PageSection::Peers)
			{
				std::vector<uint64_t> order;
				for (const auto & connection : connections)
					if (connection && connection->IsEstablished ()) order.push_back (connection->m_ControlInstance);
				if (order != torrent->m_PeerOrder)
				{
					torrent->m_PeerOrder = std::move (order);
					torrent->m_PeerRevision = NextPageRevision ();
				}
				const auto peers = ControlSlice::Read (page, torrent->m_PeerOrder.size (), torrent->m_PeerRevision);
				if (!detail) snapshot.page = peers;
				size_t peerIndex = 0;
				for (const auto & connection : connections)
				{
					if (!connection || !connection->IsEstablished ()) continue;
					if (!peers.Includes (peerIndex++)) continue;

					TorrentPeerInfo peer { };
					auto ident = connection->GetRemoteIdentHash ();
					if (ident) peer.ident = ident->ToBase64 ();
					peer.client = connection->GetRemoteName ().empty ()
						? PeerClientName (connection->GetRemotePeerID ())
						: std::string (connection->GetRemoteName ());
					peer.flags = PeerFlags (*connection);
					const auto & bitfield = connection->GetRemoteBitfield ();
					peer.progress = bitfield.size ()
						? static_cast<double> (bitfield.count ()) / static_cast<double> (bitfield.size ())
						: 0.0;
					peer.downRate = connection->GetDownloadRate ();
					peer.upRate = connection->GetUploadRate ();
					info.peerDetails.push_back (std::move (peer));
				}
			}

			if (detail || page.section == PageSection::Trackers)
			{
				const auto trackers = ControlSlice::Read (page, trackerTotal, torrent->m_TrackerRevision);
				if (!detail) snapshot.page = trackers;
				size_t trackerIndex = 0;
				for (size_t trackerID = 0; trackerID < m_Trackers.size (); trackerID++)
				{
					const auto tier = GetTorrentTrackerTier (trackerID, *torrent);
					if (!tier) continue;
					if (!trackers.Includes (trackerIndex++)) continue;

					TorrentTrackerInfo tracker { };
					const auto address = GetTrackerAnnounce (trackerID);
					tracker.announce = TrackerLabel (address);
					tracker.shareable
						= !info.trackerPending && !info.magnet.empty () && CanShareTracker (*torrent, address);
					tracker.slot = static_cast<uint32_t> (trackerID + 1);
					tracker.primary = !torrent->GetAnnounce ().empty ()
						&& i2p::http::URL (torrent->GetAnnounce ()).to_string () == address;
					tracker.tier = *tier;
					tracker.peers = torrent->GetNumPeers (trackerID);
					tracker.seeders = torrent->GetNumSeeders (trackerID);
					tracker.leechers = torrent->GetNumLeechers (trackerID);
					auto error = torrent->GetTrackerError (trackerID);
					tracker.lastResult = error.empty () ? "Success" : error;
					tracker.lastAnnounce = torrent->GetLastTrackerUpdateTime (trackerID);
					auto nextRequestTime = torrent->GetNextTrackerRequestTime (trackerID);
					tracker.nextAnnounce
						= (nextRequestTime > nowMonotonic ? nowEpoch + (nextRequestTime - nowMonotonic) : nowEpoch)
						/ 1000;
					info.trackers.push_back (std::move (tracker));
				}
			}

			snapshot.torrents.push_back (std::move (info));
		}
		return snapshot;
	}

	// The caller and the service compete for one admission. A weak queue
	// entry releases the command bytes and tunnel as soon as a queued
	// request expires, even if the executor never runs again.
	template <typename F>
	static std::invoke_result_t<F &> RunServiceCommand (
		boost::asio::io_context & service, std::chrono::milliseconds timeout, int id, F operation)
	{
		using Result = std::invoke_result_t<F &>;
		using Clock = std::chrono::steady_clock;
		struct Request
		{
			explicit Request (F && task)
				: execute (std::move (task)) { }
			F execute;
			std::promise<Result> reply;
			std::atomic<bool> claimed { false };
		};
		auto failure = [&] (const char * message, bool uncertain = false) -> Result
		{
			if constexpr (std::is_same_v<Result, TorrentCommandResult>)
			{
				Result result { false, message, id };
				result.uncertain = uncertain;
				return result;
			}
			else
			{
				(void) message;
				(void) uncertain;
				return { };
			}
		};
		const auto queued = Clock::now ();
		auto request = std::make_shared<Request> (std::move (operation));
		auto future = request->reply.get_future ();
		try
		{
			boost::asio::post (service,
				[weak = std::weak_ptr<Request> (request), queued, timeout]
				{
					auto active = weak.lock ();
					if (!active) return;
					const auto age = std::chrono::duration_cast<std::chrono::milliseconds> (Clock::now () - queued);
					if (age >= timeout || active->claimed.exchange (true)) return;
					try
					{
						active->reply.set_value (active->execute ());
					}
					catch (...)
					{
						active->reply.set_exception (std::current_exception ());
					}
				});
		}
		catch (const std::exception &)
		{
			return failure ("can't queue command");
		}
		if (future.wait_for (timeout) != std::future_status::ready)
			return request->claimed.exchange (true) ? failure ("command outcome unknown", true)
													: failure ("command timed out");
		try
		{
			return future.get ();
		}
		catch (...)
		{
			// A throwing handler may have already changed state.
			return failure ("command outcome unknown", true);
		}
	}

	std::optional<TorrentsSnapshot> TorrentsTunnel::GetControlSnapshot (
		std::chrono::milliseconds timeout, ControlPage page)
	{
		const auto run = ControlGeneration ();
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!run || !self) return std::nullopt;
		return RunServiceCommand (GetService (), timeout, 0,
			[self, run, page = std::move (page)] () mutable -> std::optional<TorrentsSnapshot>
			{
				if (self->ControlGeneration () != run) return std::nullopt;
				return self->BuildControlSnapshot (std::move (page));
			});
	}

	TorrentCommandResult TorrentsTunnel::ExecuteControlCommand (
		const TorrentCommand & command, std::chrono::milliseconds timeout)
	{
		if ((command.kind == TorrentCommandKind::AddMagnet || command.kind == TorrentCommandKind::AddFile
				|| command.kind == TorrentCommandKind::Fetch)
			&& (command.argument.empty () || command.argument.size () > MAX_CONTROL_ARGUMENT))
			return { false, "invalid command argument", command.torrentId };

		const auto run = ControlGeneration ();
		if (!run) return { false, "torrent service is stopped", command.torrentId };
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self) return { false, "torrent tunnel is not available", command.torrentId };

		return RunServiceCommand (GetService (), timeout, command.torrentId,
			[self, run, command] () -> TorrentCommandResult
			{
				if (self->ControlGeneration () != run) return { false, "torrent session changed", command.torrentId };
				return self->ExecuteControlCommandOnService (command);
			});
	}

	bool TorrentsTunnel::PreparePayloadMapping (uint64_t ticket, int id, uint64_t revision)
	{
		const auto run = ControlGeneration ();
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!run || !self) return false;
		return RunServiceCommand (GetService (), CONTROL_DEFAULT_TIMEOUT, id,
			[self, run, ticket, id, revision]
			{
				return self->ControlGeneration () == run
					&& self->PreparePayloadMappingOnService (ticket, id, revision);
			});
	}

	bool TorrentsTunnel::PreparePayloadMappingOnService (uint64_t ticket, int id, uint64_t revision)
	{
		if (m_Stopping || !revision || !TorrentGrant::Changing (ticket)) return false;
		auto torrent = FindTorrentByID (id);
		if (!torrent || !torrent->IsStopped () || torrent->m_RecoveryHeld || torrent->IsRemoved ()
			|| torrent->m_CapacityPending || torrent->m_PayloadRefreshPending || torrent->IsLocalVerificationRequested ()
			|| torrent->IsWebSeedActive ())
			return false;
		// A failed write can be repaired by selecting a new grant. An
		// invalid path or an incomplete initialization cannot grant access.
		const auto error = torrent->GetError ();
		if ((torrent->IsValid () && !torrent->m_PayloadAdmitted)
			|| (error != eTorrentErrorNoError && !(error == eTorrentErrorFilesystem && torrent->m_PayloadAdmitted)))
			return false;
		// A paused row may still be awaiting its persisted stop intent.
		// A restart during a picker must not restore a running transfer.
		const auto state = m_AdminState.find (torrent->GetInfoHash ());
		if (state == m_AdminState.end () || !state->second.loaded || !state->second.savedStopped
			|| state->second.pending || state->second.dirty || !state->second.error.empty ())
			return false;
		for (size_t i = 0; i < torrent->GetNumPieces (); ++i)
			if (torrent->GetPiece (static_cast<int> (i)).IsSaving ()) return false;
		std::lock_guard lock (m_TorrentsMutex);
		RefreshGrantEpochLocked ();
		const auto row = m_TorrentsByID.find (id);
		if (m_Stopping || m_ListRevision != revision || row == m_TorrentsByID.end () || row->second.lock () != torrent
			|| !TorrentGrant::Changing (ticket))
			return false;
		// SharedPreferences can publish in memory before a failed commit.
		// Even an unsuccessful picker requires a fresh backend lookup.
		torrent->m_PayloadChange = ticket;
		return true;
	}

	bool TorrentsTunnel::QueuePayloadRecheck (const std::shared_ptr<Torrent> & torrent)
	{
		const auto ticket = torrent->m_PayloadChange.load ();
		if (!ticket || TorrentGrant::Changing (ticket) || torrent->m_PayloadRefreshPending) return false;
		TorrentPayloadStorageFactory factory;
		{
			std::lock_guard lock (payloadFactoryMutex);
			factory = payloadFactory;
		}
		if (!factory) return false;
		const std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		const auto run = ControlGeneration ();
		if (!run) return false;
		const auto current = [owner, run, torrent, ticket] ()
		{
			auto self = owner.lock ();
			if (!self || self->ControlGeneration () != run || torrent->IsRemoved ()
				|| torrent->m_PayloadChange != ticket || self->FindTorrent (torrent->GetInfoHash ()) != torrent)
				return std::shared_ptr<TorrentsTunnel> { };
			return self;
		};
		torrent->m_PayloadRefreshPending = true;
		auto rollback = i2p::modern::ScopeExit ([&] { torrent->m_PayloadRefreshPending = false; });
		boost::asio::post (GetDiskIOService (),
			[current, torrent, factory = std::move (factory)]
			{
				auto cancel = i2p::modern::ScopeExit ([&] { torrent->m_PayloadRefreshPending = false; });
				auto self = current ();
				if (!self) return;
				// Acquire only while running. An abandoned handler must not
				// retain the process-wide writer or retire a persisted grant.
				std::shared_ptr<TorrentPayloadStorage> storage;
				std::shared_ptr<TorrentGrant> probe;
				try
				{
					const auto hash = ToHexString (torrent->GetInfoHash ());
					probe = TorrentGrant::Removing (self->m_Name, hash);
					if (!probe) return;
					storage = factory (self->m_Name, hash);
					if (!probe->MatchesBackend (static_cast<bool> (storage))
						|| (storage && (!storage->UsesFinalNames () || !storage->ReadyForVerification ())))
						return;
				}
				catch (...)
				{
					LogPrint (eLogWarning, "TorrentsTunnel: Can't resolve the selected payload storage");
					return;
				}
				for (const auto & file : torrent->GetFiles ())
				{
					if (file->IsPadding ()) continue;
					// A failed first selection can leave native storage
					// untouched. Never turn a lost document grant into a
					// private path or reuse a previous provider handle.
					if (!storage && file->HasFinalNameStorage ()) return;
					file->Close ();
				}
				boost::asio::post (self->GetService (),
					[current, torrent, storage = std::move (storage)]
					{
						torrent->m_PayloadRefreshPending = false;
						auto live = current ();
						if (!live || !torrent->IsStopped () || torrent->IsLocalVerificationRequested ()) return;
						if (storage)
						{
							for (const auto & file : torrent->GetFiles ())
							{
								if (file->IsPadding ()) continue;
								file->SetPayloadStorage (storage, live->m_TorrentsDir);
								file->SetIsPart (false);
							}
							live->SetTorrentInitCapacity (*torrent, false);
							torrent->m_SpaceDeficit = false;
							if (torrent->GetError () == eTorrentErrorFilesystem)
								torrent->SetError (eTorrentErrorNoError);
						}
						torrent->RequestLocalVerification (true, true);
						// Marking every piece pending releases partial block
						// claims before we revoke the private scratch store.
						if (storage)
							for (size_t i = 0; i < torrent->GetNumPieces (); ++i)
								torrent->GetPiece (static_cast<int> (i)).SetScratch ({ });
						torrent->m_PayloadChecking = true;
						live->ScheduleLocalVerification (torrent);
					});
				cancel.dismiss ();
			});
		rollback.dismiss ();
		return true;
	}

	TorrentCommandResult TorrentsTunnel::ExecuteControlCommandOnService (const TorrentCommand & command)
	{
		if (m_Stopping) return { false, "torrent service is stopped", command.torrentId };
		switch (command.kind)
		{
		case TorrentCommandKind::Start:
		case TorrentCommandKind::Resume:
		case TorrentCommandKind::Stop:
		case TorrentCommandKind::Pause:
		{
			auto torrent = FindTorrentByID (command.torrentId);
			if (!torrent) return { false, "torrent not found", command.torrentId };
			if (torrent->IsValid ()
				&& (!m_AdminState.contains (torrent->GetInfoHash ())
					|| !m_AdminState.at (torrent->GetInfoHash ()).loaded))
				return { false, "torrent settings are loading; retry shortly", command.torrentId };
			if (command.kind == TorrentCommandKind::Stop || command.kind == TorrentCommandKind::Pause)
				StopTorrent (torrent);
			else
			{
				if (EditingTrackers (torrent)) return { false, "tracker write pending", command.torrentId };
				ResumeWithCapacity (torrent);
				if (torrent->m_PayloadChange)
					return { false, "recheck payload storage before resuming", command.torrentId };
			}
			SaveTorrentAdminState (torrent);
			return { true, "state updated; persistence queued", command.torrentId };
		}
		case TorrentCommandKind::Reannounce:
			return ReannounceTorrent (command.torrentId)
				? TorrentCommandResult { true, "reannounce queued", command.torrentId }
				: TorrentCommandResult { false, "torrent not found", command.torrentId };
		case TorrentCommandKind::Recheck:
		{
			// Engine-internal re-hash: every piece is treated as unverified
			// until the storage service has read and hashed it again. A
			// mismatch makes the piece downloadable instead of trusting the
			// existing bytes.
			auto torrent = FindTorrentByID (command.torrentId);
			if (!torrent || !torrent->IsValid ())
				return { false, "complete torrent metadata required", command.torrentId };
			if (!torrent->IsStopped ()) return { false, "pause torrent before recheck", command.torrentId };
			if (torrent->IsLocalVerificationRequested () || torrent->m_CapacityPending || torrent->m_PayloadRefreshPending)
				return { false, "local check already pending", command.torrentId };
			for (size_t i = 0; i < torrent->GetNumPieces (); ++i)
				if (torrent->GetPiece (static_cast<int> (i)).IsSaving ())
					return { false, "local write still pending", command.torrentId };
			if (torrent->m_PayloadChange)
			{
				if (!QueuePayloadRecheck (torrent))
					return { false, "payload storage unavailable", command.torrentId };
			}
			else
			{
				torrent->RequestLocalVerification (true, true);
				ScheduleLocalVerification (torrent);
			}
			return { true, "local data recheck queued", command.torrentId };
		}
		case TorrentCommandKind::Remove:
		case TorrentCommandKind::RemoveAll:
		{
			const bool all = command.kind == TorrentCommandKind::RemoveAll;
			const int id = all ? 0 : command.torrentId;
			const auto result = RemoveAtRevision ({ &id, 1 }, all, command.deleteFiles, command.listRevision);
			if (result == RemovalResult::Stale || (result == RemovalResult::Missing && command.listRevision))
				return { false, "selection changed", id, true };
			if (result == RemovalResult::Missing) return { false, "torrent not found", id };
			if (result == RemovalResult::Busy) return { false, "removal unavailable", id };
			if (all) return { true, command.deleteFiles ? "remove all with files queued" : "remove all queued", 0 };
			return { true, command.deleteFiles ? "remove with files queued" : "remove queued", id };
		}
		case TorrentCommandKind::SetIdle:
		{
			auto destination = GetLocalDestination ();
			if (!destination || command.policyRevision != m_IdleRevision
				|| (command.argument != "on" && command.argument != "off"))
				return { false, "invalid idle policy", 0 };
			if (command.argument == "on" && (!m_IdleCapable || destination->GetRefCounter () != 1))
				return { false, "idle policy unavailable", 0 };
			WakePool ();
			m_IdleEnabled = command.argument == "on";
			m_IdleRevision = NextPageRevision ();
			return { true, { }, 0 };
		}
		case TorrentCommandKind::SetLimits:
		{
			if (command.downloadKiB > TransferLimits::MaxKiB || command.uploadKiB > TransferLimits::MaxKiB
				|| !command.uploadSlots || command.uploadSlots > MAX_TOTAL_PEERS)
				return { false, "invalid transfer limits", 0 };
			if (command.maxPeersPerTorrent > MAX_PEERS_PER_TORRENT) return { false, "invalid peer limit", 0 };
			if (m_StartupRecoveryPending || m_LimitsWrite
				|| ((command.persistLimits || command.maxPeersPerTorrent || command.policyRevision)
					&& (!m_LimitsRevision || command.policyRevision != m_LimitsRevision)))
				return { false, "stale transfer limits", 0, true };
			TransferLimits requested { command.downloadKiB, command.uploadKiB, command.uploadSlots,
				command.maxPeersPerTorrent ? command.maxPeersPerTorrent : static_cast<uint32_t> (PeerCeiling ()) };
			const bool clamped = requested.Constrain (m_ConfiguredLimits);
			if (command.persistLimits)
			{
				m_LimitsWrite = SaveSessionFile (SessionFile::Limits, requested.Encode ());
				if (!m_LimitsWrite) return { false, "limits persistence unavailable", 0 };
				m_ProposedLimits = requested;
				m_ProposedClamped = clamped;
				return { true, "limits persistence queued", 0 };
			}
			ApplyLimits (requested, false, clamped);
			// Drain old waiters even when both rates are now unlimited.
			RunTransfers ();
			return { true, { }, 0 };
		}
		case TorrentCommandKind::SetInbox: return EditInbox (command);
		case TorrentCommandKind::SetCatalog: return EditCatalog (command);
		case TorrentCommandKind::SetStartup:
		{
			if (m_StartupRecoveryPending || m_StartupWrite || !m_StartupRevision
				|| command.policyRevision != m_StartupRevision)
				return { false, "stale startup policy", 0, true };
			if (!command.argument.empty ())
			{
				if (command.argument != "history-on" && command.argument != "history-off")
					return { false, "invalid history default", 0 };
				const auto next = NextPageRevision ();
				if (!next) return { false, "history default unavailable", 0 };
				m_HistoryDefault = command.argument == "history-on";
				m_StartupRevision = next;
				return { true, { }, 0 };
			}
			m_StartupWrite = SaveSessionFile (SessionFile::Startup, command.startup.Encode ());
			if (!m_StartupWrite) return { false, "invalid startup policy or unavailable session", 0 };
			m_ProposedStartup = command.startup;
			return { true, "startup policy persistence queued", 0 };
		}
		case TorrentCommandKind::Batch:
		{
			if (command.selected.empty () || command.selected.size () > 16
				|| (command.argument != "start" && command.argument != "stop"))
				return { false, "invalid batch", 0 };
			std::map<int, std::shared_ptr<Torrent>> selected;
			{
				// Pin the exact instances in one revision. A later
				// lookup must never select the target of an edit.
				std::lock_guard lock (m_TorrentsMutex);
				RefreshGrantEpochLocked ();
				if (!command.listRevision || command.listRevision != m_ListRevision)
					return { false, "stale selection", 0, true };
				for (const int id : command.selected)
				{
					if (id <= 0 || selected.contains (id)) return { false, "invalid selection", 0 };
					const auto it = m_TorrentsByID.find (id);
					selected.emplace (id, it == m_TorrentsByID.end () ? nullptr : it->second.lock ());
				}
			}
			TorrentCommandResult result { true, { }, 0 };
			result.failed.reserve (selected.size ());
			result.outcomes.reserve (selected.size ());
			for (const auto & [id, torrent] : selected)
			{
				const auto fail = [&result, id] (std::string_view reason)
				{
					result.failed.push_back (id);
					result.outcomes.emplace_back (id, reason);
				};
				if (!torrent || torrent->IsRemoved () || FindTorrentByID (id) != torrent)
				{
					fail ("missing");
					continue;
				}
				if (m_Stopping
					|| (torrent->IsValid ()
						&& (!m_AdminState.contains (torrent->GetInfoHash ())
							|| !m_AdminState.at (torrent->GetInfoHash ()).loaded)))
				{
					fail ("busy");
					continue;
				}
				try
				{
					const bool stop = command.argument == "stop";
					if (torrent->IsStopped () == stop && !torrent->m_RecoveryHeld)
					{
						result.outcomes.emplace_back (id, "unchanged");
						continue;
					}
					if (stop)
						StopTorrent (torrent);
					else
					{
						ResumeWithCapacity (torrent);
						if (torrent->IsStopped ())
						{
							fail ("blocked");
							continue;
						}
					}
					SaveTorrentAdminState (torrent);
					result.outcomes.emplace_back (id, "accepted");
				}
				catch (const std::exception &)
				{
					// Side effects may already have occurred. Never
					// replay after reporting an uncertain outcome.
					fail ("unknown");
				}
			}
			return result;
		}
		case TorrentCommandKind::StartAll:
			for (const auto & torrent : GetTorrents ())
			{
				if (torrent->IsValid ()
					&& (!m_AdminState.contains (torrent->GetInfoHash ())
						|| !m_AdminState.at (torrent->GetInfoHash ()).loaded))
					continue;
				ResumeWithCapacity (torrent);
				SaveTorrentAdminState (torrent);
			}
			return { true, "start all queued", 0 };
		case TorrentCommandKind::StopAll:
			for (const auto & torrent : GetTorrents ())
			{
				if (torrent->IsValid ()
					&& (!m_AdminState.contains (torrent->GetInfoHash ())
						|| !m_AdminState.at (torrent->GetInfoHash ()).loaded))
					continue;
				StopTorrent (torrent);
				SaveTorrentAdminState (torrent);
			}
			return { true, "stop all queued", 0 };
		case TorrentCommandKind::ReannounceAll: ReannounceAllTorrents (); return { true, "reannounce all queued", 0 };
		case TorrentCommandKind::SetPolicy:
		case TorrentCommandKind::CommentsEnable:
		case TorrentCommandKind::CommentAdd:
		case TorrentCommandKind::CommentHide:
		case TorrentCommandKind::CommentUnhide:
		case TorrentCommandKind::FilePriority:
		{
			auto torrent = FindTorrentByID (command.torrentId);
			if (!torrent || !torrent->IsValid ())
				return { false, "complete torrent metadata required", command.torrentId };
			if (!m_AdminState.contains (torrent->GetInfoHash ()) || !m_AdminState.at (torrent->GetInfoHash ()).loaded)
				return { false, "torrent settings are loading; retry shortly", command.torrentId };
			const auto number = [] (std::string_view input, uint64_t & value)
			{
				auto parsed = std::from_chars (input.data (), input.data () + input.size (), value);
				return !input.empty () && parsed.ec == std::errc { } && parsed.ptr == input.data () + input.size ();
			};
			if (command.kind == TorrentCommandKind::SetPolicy)
			{
				if (!command.policyRevision || command.policyRevision != torrent->m_PolicyRevision)
					return { false, "stale transfer policy", command.torrentId, true };
				const auto & action = command.argument;
				if (action == "sequence-on" || action == "sequence-off")
					torrent->m_InOrder = action == "sequence-on";
				else if (action == "web-on" || action == "web-off" || action.starts_with ("web-select "))
				{
					const bool enable = action != "web-off";
					uint64_t slot = torrent->m_WebSelection + 1;
					if (action.starts_with ("web-select ") && !number (std::string_view (action).substr (11), slot))
						return { false, "invalid web source", command.torrentId };
					if (enable
						&& (torrent->IsPrivate () || torrent->IsRemoved () || !slot
							|| slot > torrent->m_WebSources.size ()))
						return { false, "no I2P web seed", command.torrentId };
					const auto next = NextPageRevision ();
					std::erase_if (m_WebQueue,
						[&torrent, enable] (const auto & weak)
						{
							auto entry = weak.lock ();
							return !entry || entry->IsRemoved () || (!enable && entry == torrent);
						});
					if (enable && !torrent->m_WebEnabled)
					{
						if (m_WebQueue.size () >= 16) return { false, "web seed queue full", command.torrentId };
						m_WebQueue.emplace_back (torrent);
					}
					// Retire the exact old reader and lease before
					// granting authority to another source.
					if ((!enable || slot != torrent->m_WebSelection + 1) && m_WebBlock
						&& m_WebBlock->torrent == torrent)
						CancelWebBlock (false);
					if (enable) torrent->m_WebSelection = static_cast<size_t> (slot - 1);
					torrent->m_WebEnabled = enable;
					torrent->m_PolicyRevision = next;
					return { true, { }, command.torrentId };
				}
				else if (action.starts_with ("comment-view "))
				{
					const auto mask = std::string_view (action).substr (13);
					if (torrent->IsPrivate () || mask.size () != 1 || mask.front () < '0' || mask.front () > '3'
						|| !torrent->GetCommentStore ().SetView (static_cast<uint8_t> (mask.front () - '0')))
						return { false, "invalid comment view", command.torrentId };
				}
				else if (action.starts_with ("rating "))
				{
					const auto fields = std::string_view (action).substr (7);
					const auto split = fields.find (' ');
					uint64_t id = 0, rating = 0;
					if (torrent->IsPrivate () || split == std::string_view::npos
						|| !number (fields.substr (0, split), id) || !id || !number (fields.substr (split + 1), rating)
						|| rating > 5
						|| !torrent->GetCommentStore ().SetLocalRating (id, static_cast<uint8_t> (rating)))
						return { false, "visible local comment and rating 0-5 required", command.torrentId };
					torrent->PublishComments ();
				}
				else if (action == "history-on")
					torrent->m_History.enabled = true;
				else if (action == "history-off" || action == "history-clear")
				{
					torrent->m_History = TorrentHistory { action == "history-clear" && torrent->m_History.enabled };
					torrent->m_HistoryDownloaded = false;
				}
				else
					return { false, "invalid transfer policy", command.torrentId };
				torrent->m_PolicyRevision = NextPageRevision ();
			}
			else if (command.kind == TorrentCommandKind::CommentsEnable)
			{
				if (command.argument != "ON" && command.argument != "OFF")
					return { false, "expected ON or OFF", command.torrentId };
				if (torrent->IsPrivate () && command.argument == "ON")
					return { false, "comments disabled for private torrents", command.torrentId };
				torrent->SetCommentsEnabled (command.argument == "ON");
			}
			else if (command.kind == TorrentCommandKind::CommentHide
				|| command.kind == TorrentCommandKind::CommentUnhide)
			{
				uint64_t id = 0;
				const bool ok = number (command.argument, id)
					&& (command.kind == TorrentCommandKind::CommentHide ? torrent->GetCommentStore ().HideId (id)
																		: torrent->GetCommentStore ().UnhideId (id));
				if (!ok)
					return { false,
						command.kind == TorrentCommandKind::CommentUnhide
							? "comment ID not found or visible comment budget full"
							: "comment ID not found",
						command.torrentId };
			}
			else if (command.kind == TorrentCommandKind::FilePriority)
			{
				if (command.fileRevision
					&& (command.fileRevision != torrent->m_FileRevision
						|| torrent->m_PageFileCount != torrent->GetFiles ().size ()))
					return { false, "stale file page", command.torrentId, true };
				if (!command.filePriorities.empty () || command.fileFolder)
				{
					if (!command.fileRevision || !command.argument.empty ()
						|| !torrent->SetSelectedPriorities (command.filePriorities, command.fileFolder))
						return { false, "invalid file batch", command.torrentId };
				}
				else
				{
					auto argument = std::string_view (command.argument);
					auto split = argument.find (' ');
					uint64_t index = 0, priority = 0;
					if (split == std::string_view::npos || !number (argument.substr (0, split), index)
						|| !number (argument.substr (split + 1), priority) || priority > 2
						|| index > std::numeric_limits<size_t>::max ()
						|| !torrent->SetFilePriority (static_cast<size_t> (index), static_cast<uint8_t> (priority)))
						return { false, "expected file index and priority 0, 1 or 2", command.torrentId };
				}
				QueueCapacityCheck (torrent);
			}
			else
			{
				auto argument = std::string_view (command.argument);
				auto split = argument.find (' ');
				uint64_t rating = 0;
				if (split == std::string_view::npos || !number (argument.substr (0, split), rating) || rating > 5)
					return { false, "expected rating and owner|text", command.torrentId };
				argument.remove_prefix (split + 1);
				auto separator = argument.find ('|');
				if (separator == std::string_view::npos) return { false, "expected owner|text", command.torrentId };
				TorrentComment comment;
				comment.rating = static_cast<uint8_t> (rating);
				comment.owner = argument.substr (0, separator);
				comment.text = argument.substr (separator + 1);
				comment.time = i2p::util::GetSecondsSinceEpoch ();
				comment.local = true;
				if ((comment.text.empty () && !rating) || !torrent->GetCommentStore ().Add (std::move (comment)))
					return { false, "comments disabled, duplicate, invalid or full", command.torrentId };
				// Re-announce support and request within the normal bounded
				// throttle; comments are never unsolicited-pushed.
				torrent->PublishComments ();
			}
			if (command.kind != TorrentCommandKind::SetPolicy && command.kind != TorrentCommandKind::FilePriority)
				torrent->m_PolicyRevision = NextPageRevision ();
			SaveTorrentAdminState (torrent);
			return { true, "settings updated; persistence queued", command.torrentId };
		}
		case TorrentCommandKind::SetMetaComment:
		case TorrentCommandKind::SetCreatedBy:
		{
			auto torrent = FindTorrentByID (command.torrentId);
			if (!torrent || !torrent->IsValid ())
				return { false, "complete torrent metadata required", command.torrentId };
			if (!m_AdminState.contains (torrent->GetInfoHash ()) || !m_AdminState.at (torrent->GetInfoHash ()).loaded)
				return { false, "torrent settings are loading; retry shortly", command.torrentId };
			if (!torrent->IsStopped ())
				return { false, "pause the torrent before editing metadata", command.torrentId };
			if (EditingTrackers (torrent)) return { false, "tracker write pending", command.torrentId };
			const bool comment = command.kind == TorrentCommandKind::SetMetaComment;
			const std::string previous
				= comment ? std::string (torrent->GetMetaComment ()) : std::string (torrent->GetCreatedBy ());
			if (!(comment ? torrent->SetMetaComment (command.argument) : torrent->SetCreatedBy (command.argument)))
				return { false, comment ? "invalid or oversized comment" : "invalid or oversized created-by",
					command.torrentId };
			auto content = torrent->CreateTorrentFileContent ();
			if (content.empty ())
			{
				// Do not leave an in-memory edit that was never persisted.
				if (comment)
					(void)torrent->SetMetaComment (previous);
				else
					(void)torrent->SetCreatedBy (previous);
				return { false, "torrent metadata cannot be rewritten safely", command.torrentId };
			}
			std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
			const auto generation = m_TransferGeneration.load ();
			boost::asio::post (GetDiskIOService (),
				[owner, generation, torrent, content = std::move (content)] ()
				{
					auto self = owner.lock ();
					if (!self || self->m_Stopping || generation != self->m_TransferGeneration.load ()
						|| torrent->IsRemoved () || self->FindTorrent (torrent->GetInfoHash ()) != torrent)
						return;
					self->SaveTorrentFile (torrent, content);
				});
			return { true, "metadata updated; persistence queued", command.torrentId };
		}
		case TorrentCommandKind::AddTracker:
		case TorrentCommandKind::RemoveTracker:
		case TorrentCommandKind::EditTracker: return EditTracker (command);
		case TorrentCommandKind::Fetch:
		case TorrentCommandKind::FetchConfirm:
		case TorrentCommandKind::FetchCancel: return FetchMetadata (command);
		case TorrentCommandKind::Create: return QueueTorrentCreation (command);
		case TorrentCommandKind::CancelCreate:
			if (!m_Creation.pending || !m_CreationProgress) return { false, "no creation job pending", 0 };
			m_CreationProgress->cancelled = true;
			return { true, "creation cancellation requested", 0 };
		case TorrentCommandKind::AddMagnet:
		{
			auto [torrent, id] = AddMagnet (command.argument);
			if (!torrent || !id) return { false, "invalid or duplicate magnet", 0 };
			return { true, "torrent added", id };
		}
		case TorrentCommandKind::AddFile:
		{
			std::vector<uint8_t> content;
			std::string error;
			const auto path = TorrentPathFromUtf8Path (command.argument);
			if (path.empty ()) return { false, "invalid torrent file path", 0 };
			if (!ReadTorrentFileForControl (path, content, error)) return { false, error, 0 };
			return ImportOnService ({ reinterpret_cast<const char *> (content.data ()), content.size () });
		}
		default: return { false, "unsupported command", command.torrentId };
		}
	}

	void TorrentsTunnel::ClearFetch ()
	{
		m_Fetch = { };
		m_Fetch.job = NextPageRevision ();
		m_FetchExpiry = 0;
		std::string ().swap (m_FetchBytes);
		if (auto reader = std::exchange (m_FetchReader, nullptr)) reader->Cancel ();
	}

	void TorrentsTunnel::PreviewMetadata (uint64_t job, std::string bytes)
	{
		if (m_Stopping || job != m_Fetch.job || m_Fetch.phase != "reading") return;
		m_FetchReader.reset ();
		m_Fetch.phase = "failed";
		if (bytes.empty () || bytes.size () > MAX_TORRENT_METADATA_SIZE) return;
		// No registry, payload or metadata write until confirmation.
		Torrent preview { std::string_view (bytes),
			TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent) };
		if (!preview.IsValid () || preview.GetError () != eTorrentErrorNoError) return;
		m_Fetch.hash = ToHexString (preview.GetInfoHash ());
		m_Fetch.payload = preview.GetLength ();
		m_Fetch.bytes = bytes.size ();
		m_FetchBytes = std::move (bytes);
		m_FetchExpiry = i2p::util::GetMonotonicSeconds () + 300;
		m_Fetch.phase = "ready";
	}

	TorrentCommandResult TorrentsTunnel::FetchMetadata (const TorrentCommand & command)
	{
		const auto now = i2p::util::GetMonotonicSeconds ();
		if (m_FetchExpiry && now >= m_FetchExpiry) ClearFetch ();
		if (!command.policyRevision || command.policyRevision != m_Fetch.job) return { false, "stale import", 0 };
		if (command.kind != TorrentCommandKind::Fetch)
		{
			if (command.kind == TorrentCommandKind::FetchCancel)
			{
				ClearFetch ();
				return { true, { }, 0 };
			}
			if (command.kind != TorrentCommandKind::FetchConfirm || m_Fetch.phase != "ready")
				return { false, "import not ready", 0 };
			auto content = std::move (m_FetchBytes);
			ClearFetch ();
			return ImportOnService (content);
		}
		auto resource = TorrentHttpResource::Parse (command.argument);
		if (!resource || m_FetchReader || !m_FetchBytes.empty () || now < m_FetchNext)
			return { false, "invalid or busy import", 0 };
		if (!WakePool ()) return { false, "destination waking", 0 };
		ClearFetch ();
		m_FetchNext = now + 10;
		const auto job = m_Fetch.job;
		m_Fetch.host = resource->host;
		m_Fetch.phase = "reading";
		m_FetchExpiry = now + 300;
		try
		{
			auto reader = std::make_shared<TorrentHttpReader> (GetService ());
			m_FetchReader = reader;
			std::weak_ptr<TorrentsTunnel> weak = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
			reader->Start (*this, *resource,
				[weak, job] (std::string bytes)
				{
					if (auto self = weak.lock ()) self->PreviewMetadata (job, std::move (bytes));
				});
		}
		catch (...)
		{
			ClearFetch ();
			return { false, "import unavailable", 0 };
		}
		return { true, { }, 0 };
	}

	TorrentCommandResult TorrentsTunnel::QueueTorrentCreation (const TorrentCommand & command)
	{
		const auto source = std::string_view (command.argument);
		if (m_Stopping || m_Creation.pending) return { false, "creation unavailable or already pending", 0 };
		// Creation metadata and web seeds are validated at admission,
		// before queueing any disk hashing or publishing a job. Errors stay
		// generic and never echo the supplied comment, created-by or URLs.
		if (!IsValidTorrentMetaText (command.createComment, 1024)) return { false, "invalid creation comment", 0 };
		if (!IsValidTorrentMetaText (command.createCreatedBy, 255)) return { false, "invalid creation created-by", 0 };
		if (!IsValidTorrentCreationWebSeeds (command.createWebSeeds, command.createPrivate))
			return { false, "invalid creation web seeds", 0 };
		const auto relative = TorrentPathFromUtf8 (source);
		if (source.empty () || source == ".openi2pd-state" || source.size () > MAX_CONTROL_ARGUMENT
			|| relative.empty () || !IsSafeRelativePath (relative) || !relative.parent_path ().empty ())
			return { false, "source must be one file or directory directly in the torrent root", 0 };
		if (m_Creation.job == std::numeric_limits<uint64_t>::max ()) return { false, "creation job IDs exhausted", 0 };
		for (const auto & existing : GetTorrents ())
			if (existing->GetName () == source) return { false, "source already belongs to a torrent session", 0 };
		if (command.createPieceLength
			&& (command.createPieceLength < MIN_PIECE_LENGTH || command.createPieceLength > MAX_PIECE_LENGTH
				|| (command.createPieceLength & (command.createPieceLength - 1))))
			return { false, "piece length must be zero or a supported power of two", 0 };
		size_t trackers = 0;
		if (command.createTrackers.size () > MAX_NUM_TRACKERS) return { false, "too many tracker tiers", 0 };
		auto creationTrackers = command.createTrackers;
		for (auto & tier : creationTrackers)
			for (auto & tracker : tier)
				if (++trackers > MAX_NUM_TRACKERS || !ResolveCatalogTracker (tracker, command.createPrivate)
					|| tracker.empty () || tracker.size () > MAX_TRACKER_ANNOUNCE_LENGTH
					|| std::any_of (
						tracker.begin (), tracker.end (), [] (unsigned char c) { return c <= 32 || c == 127; })
					|| !IsI2PTrackerURL (i2p::http::URL (tracker)))
					return { false, "invalid I2P creation tracker", 0 };
		if (command.createPrivate && !trackers)
			return { false, "private torrents require at least one I2P tracker", 0 };
		// Capture the automatic creation date once on the service thread at
		// admission so hashing time cannot change the recorded timestamp.
		const auto creationDate = static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ());
		auto self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		m_Creation = { m_Creation.job + 1, true, false, 0, "hashing source files" };
		const auto job = m_Creation.job;
		TorrentCreateOptions options;
		options.pieceLength = command.createPieceLength;
		options.privateTorrent = command.createPrivate;
		options.trackers = std::move (creationTrackers);
		options.comment = command.createComment;
		options.createdBy = command.createCreatedBy;
		options.webSeeds = command.createWebSeeds;
		options.creationDate = creationDate;
		auto progress = std::make_shared<CreationProgress> ();
		m_CreationProgress = progress;
		options.cancelled = [self, progress] { return self->m_Stopping.load () || progress->cancelled.load (); };
		options.progress = [progress] (uint64_t done, uint64_t total, size_t filesDone, size_t filesTotal)
		{
			progress->totalBytes = total;
			progress->totalFiles = filesTotal;
			progress->bytesDone = done;
			progress->filesDone = filesDone;
		};
		try
		{
			boost::asio::post (GetDiskIOService (),
				[self, relative, options = std::move (options), job] ()
				{
					std::string error, content;
					try
					{
						TorrentFileLimitScope fileLimit (
							TorrentFileLimitOrDefault (self->m_ConfiguredLimits.maxFilesPerTorrent));
						auto torrent = CreateTorrentFromPath (self->m_TorrentsDir, relative, options, error);
						if (torrent
							&& torrent->GetFiles ().size ()
								> TorrentFileLimitOrDefault (self->m_ConfiguredLimits.maxFilesPerTorrent))
						{
							error = "too many files in source tree";
							torrent.reset ();
						}
						if (torrent) content = torrent->CreateTorrentFileContent ();
					}
					catch (...)
					{
						error = "torrent creation failed";
					}
					boost::asio::post (self->GetService (),
						[self, content = std::move (content), error = std::move (error), job] ()
						{
							if (self->m_Creation.job != job || !self->m_Creation.pending) return;
							self->m_Creation.pending = false;
							if (self->m_Stopping || content.empty ()
								|| (self->m_CreationProgress && self->m_CreationProgress->cancelled))
							{
								self->m_Creation.message = error.empty () ? "creation cancelled" : error;
								return;
							}
							try
							{
								bool locationFailure = false;
								auto [torrent, id] = self->AddTorrent (content, &locationFailure);
								self->m_Creation.success = torrent && id;
								self->m_Creation.torrentId = id;
								self->m_Creation.message = torrent && id
									? "torrent created; metainfo persistence queued"
									: locationFailure ? "Torrent storage location unavailable"
													  : "unable to add created torrent";
							}
							catch (...)
							{
								self->m_Creation.message = "unable to add created torrent";
							}
						});
				});
		}
		catch (...)
		{
			m_Creation.pending = false;
			m_Creation.message = "unable to queue creation";
			return { false, m_Creation.message, 0 };
		}
		return { true, "creation queued; inspect session for completion", 0 };
	}

	TorrentCommandResult TorrentsTunnel::AddTorrentFromRpc (std::string_view torrentFileContent)
	{
		const auto run = ControlGeneration ();
		if (!run) return { false, "torrent service is stopped", 0 };
		auto self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		return RunServiceCommand (GetService (), CONTROL_DEFAULT_TIMEOUT, 0,
			[self, run, content = std::string (torrentFileContent)] () -> TorrentCommandResult
			{
				if (self->ControlGeneration () != run) return { false, "torrent session changed", 0 };
				return self->ImportOnService (content);
			});
	}

	std::pair<std::shared_ptr<Torrent>, int> TorrentsTunnel::AddMagnetFromRpc (std::string_view magnet)
	{
		const auto run = ControlGeneration ();
		if (!run) return { };
		auto self = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		return RunServiceCommand (GetService (), CONTROL_DEFAULT_TIMEOUT, 0,
			[self, run, value = std::string (magnet)] () -> std::pair<std::shared_ptr<Torrent>, int>
			{
				if (self->ControlGeneration () != run) return { };
				return self->AddMagnet (value);
			});
	}

	TorrentCommandResult TorrentsTunnel::ImportOnService (std::string_view content)
	{
		bool locationFailure = false;
		auto [torrent, id] = AddTorrent (content, &locationFailure);
		if (torrent && id) return { true, "torrent added", id };
		return { false, locationFailure ? "Torrent storage location unavailable" : "invalid torrent file", 0 };
	}

	std::pair<std::shared_ptr<Torrent>, int> TorrentsTunnel::AddTorrent (
		std::string_view torrentFileContent, bool * locationFailure, bool * duplicate)
	{
		if (locationFailure) *locationFailure = false;
		if (duplicate) *duplicate = false;
		if (m_Stopping) return { nullptr, 0 };
		const auto maxFiles = TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent);
		auto torrent = std::make_shared<Torrent> (torrentFileContent, maxFiles);
		// An unparseable or incomplete metainfo must not enter the session:
		// it would otherwise be reported as added and persisted with no
		// usable files. Startup loading already rejects these with IsValid
		// ().
		if (!torrent || torrent->GetError () != eTorrentErrorNoError || !torrent->IsValid ())
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Rejecting invalid torrent file");
			return { nullptr, 0 };
		}
		if (torrent->GetFiles ().size () > maxFiles)
		{
			LogPrint (eLogError, "TorrentsTunnel: Refusing torrent with too many files (limit ", maxFiles, ")");
			return { nullptr, 0 };
		}
		// Only retain validated I2P tracker hints in persisted metainfo. The
		// info dictionary is unchanged, so sanitizing tiers preserves
		// infohash.
		const auto validTracker = [] (std::string_view text)
		{
			i2p::http::URL url (text);
			return !std::any_of (text.begin (), text.end (), [] (unsigned char c) { return c <= 32 || c == 127; })
				&& IsI2PTrackerURL (url);
		};
		if (!torrent->GetAnnounce ().empty () && !validTracker (torrent->GetAnnounce ())) torrent->SetAnnounce ({ });
		Torrent::TrackerTiers tiers;
		for (const auto & tier : torrent->GetTrackerTiers ())
		{
			std::vector<std::string> filtered;
			for (const auto & tracker : tier)
				if (validTracker (tracker)) filtered.push_back (tracker);
			if (!filtered.empty ()) tiers.push_back (std::move (filtered));
		}
		if (torrent->HasExplicitTrackers ())
		{
			// Some clients keep a primary announce outside a non-empty
			// announce-list. It is still an authorized I2P endpoint and must
			// remain in the tier policy; otherwise a swarm reachable only via
			// that primary becomes unreachable and cannot be edited.
			const auto normalized = [] (std::string_view text) { return i2p::http::URL (text).to_string (); };
			bool announcePresent = torrent->GetAnnounce ().empty ();
			if (!announcePresent)
				for (const auto & tier : tiers)
					for (const auto & tracker : tier)
						if (normalized (tracker) == normalized (torrent->GetAnnounce ())) announcePresent = true;
			if (!announcePresent)
			{
				if (tiers.empty ())
					tiers.push_back ({ std::string (torrent->GetAnnounce ()) });
				else
					tiers.front ().insert (tiers.front ().begin (), std::string (torrent->GetAnnounce ()));
			}
		}
		if ((torrent->HasExplicitTrackers () || !tiers.empty ()) && !torrent->SetTrackerTiers (tiers))
			return { nullptr, 0 };
		if (torrent->IsPrivate () && torrent->GetAnnounce ().empty () && tiers.empty ())
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Rejecting private torrent without an I2P tracker");
			return { nullptr, 0 };
		}
		auto existing = FindTorrent (torrent->GetInfoHash ());
		if (existing && duplicate) *duplicate = true;
		if (!existing)
		{
			if (!SetTorrentPathWithinRoot (torrent)) return { nullptr, 0 };
			auto [id, inserted] = InsertTorrent (torrent, locationFailure);
			if (inserted)
			{
				auto & initial = m_AdminState[torrent->GetInfoHash ()];
				initial.initialDiscoveryPending = true;
				initial.initialDiscoveryOwner = torrent;
				// The disk job and its service-thread continuation outlive the
				// call, so they carry an owner reference instead of raw `this`.
				auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
				if (self)
					boost::asio::post (GetDiskIOService (),
						[self, torrent, content = torrent->CreateTorrentFileContent ()] ()
						{
							if (self->m_Stopping || torrent->IsRemoved ()
								|| self->FindTorrent (torrent->GetInfoHash ()) != torrent)
								return;
							const bool persisted = self->SaveTorrentFile (torrent, content);
							self->InitTorrentFiles (torrent);
							// Initialization commits file and error state on
							// the service thread; discovery rechecks
							// CanDiscoverTorrent before any announce.
							boost::asio::post (self->GetService (),
								[self, torrent, persisted]
								{
									if (self->m_Stopping || torrent->IsRemoved ()
										|| self->FindTorrent (torrent->GetInfoHash ()) != torrent)
										return;
									auto & state = self->m_AdminState[torrent->GetInfoHash ()];
									state.initialDiscoveryReady = persisted;
									if (!persisted) state.error = "cannot persist torrent metainfo";
									self->DiscoverAddedTorrent (torrent);
								});
						});
				return { torrent, id };
			}
			// Lost an insertion race with a removal or another add.
			existing = FindTorrentByID (id);
			if (existing)
			{
				if (duplicate) *duplicate = true;
				return { existing, id };
			}
			return { nullptr, 0 };
		}
		return { existing, FindTorrentID (existing) };
	}

	bool TorrentsTunnel::CanDiscoverTorrent (const std::shared_ptr<Torrent> & torrent, bool initialDiscovery) const
	{
		if (m_Stopping || m_StartupRecoveryPending || !torrent || !torrent->HasPeerID () || torrent->IsStopped ()
			|| torrent->IsRemoved () || torrent->m_CapacityPending || torrent->GetError () != eTorrentErrorNoError
			|| !torrent->CanAnnounceAvailability (false) || FindTorrent (torrent->GetInfoHash ()) != torrent)
			return false;
		auto state = m_AdminState.find (torrent->GetInfoHash ());
		if (state == m_AdminState.end ()) return true;
		const auto & status = state->second;
		if (!status.loaded) return false;
		// A regular retry or periodic announce must not preempt the
		// initial started event while insertion authority is pending.
		if (!initialDiscovery) return !status.initialDiscoveryPending;
		return status.initialDiscoveryOwner.lock () == torrent && status.initialDiscoveryReady && !status.pending
			&& !status.dirty && status.error.empty () && !torrent->IsLocalVerificationPending ();
	}

	bool TorrentsTunnel::NeedsCommentDiscovery (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds)
	{
		if (!torrent || !torrent->IsValid () || !torrent->IsComplete () || torrent->IsPrivate ()
			|| torrent->IsStopped () || torrent->IsRemoved () || !torrent->GetCommentStore ().IsEnabled ()
			|| torrent->GetCommentStore ().VisibleCount () >= MAX_COMMENT_COUNT)
			return false;
		if (!CanDiscoverTorrent (torrent)) return false;
		// Java PeerCoordinator keeps two connection slots free for
		// ordinary peers and skips checking storage.
		if (PeerRoom (*torrent) <= 2 || CountPeerHandlers () + m_PendingDials.size () >= MAX_TOTAL_PEERS) return false;
		auto state = m_CommentDiscovery.find (torrent->GetInfoHash ());
		if (state == m_CommentDiscovery.end () || !state->second.lastRequested) return true;
		if (nowSeconds < state->second.lastRequested) return false;
		return nowSeconds - state->second.lastRequested >= COMMENT_DISCOVERY_INTERVAL;
	}

	void TorrentsTunnel::MarkCommentDiscoveryRequested (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds)
	{
		if (!torrent) return;
		auto & state = m_CommentDiscovery[torrent->GetInfoHash ()];
		state.lastRequested = nowSeconds;
		state.unsupported = 0;
	}

	void TorrentsTunnel::NoteCommentDiscoveryUnsupported (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds)
	{
		if (!torrent || !torrent->IsComplete () || torrent->IsPrivate () || torrent->IsStopped ()
			|| torrent->IsRemoved () || !torrent->GetCommentStore ().IsEnabled ())
			return;
		auto & state = m_CommentDiscovery[torrent->GetInfoHash ()];
		if (state.unsupported < MAX_COMMENT_UNSUPPORTED_PROBES) ++state.unsupported;
		if (state.unsupported >= MAX_COMMENT_UNSUPPORTED_PROBES)
		{
			// Failsafe for a swarm where nobody advertises ut_comment.
			state.lastRequested = nowSeconds;
			state.unsupported = 0;
		}
	}

	void TorrentsTunnel::ClearCommentDiscovery (const Torrent::InfoHash & infoHash)
	{
		m_CommentDiscovery.erase (infoHash);
	}

	bool TorrentsTunnel::DispatchInitialDiscovery (const std::shared_ptr<Torrent> & torrent,
		const std::function<void ()> & trackers, const std::function<void ()> & dht)
	{
		auto state = m_AdminState.find (torrent->GetInfoHash ());
		if (state == m_AdminState.end () || !state->second.initialDiscoveryPending) return false;
		if (!CanDiscoverTorrent (torrent, true)) return false;
		// Consume before invoking either backend so reentrant completion
		// cannot announce this insertion twice. Private swarms use trackers.
		if ((m_IdleEnabled || m_Waking) && !WakePool ()) return false;
		state->second.initialDiscoveryPending = false;
		if (trackers) trackers ();
		if (CanDiscoverTorrent (torrent) && !torrent->IsPrivate () && dht) dht ();
		return true;
	}

	void TorrentsTunnel::DiscoverAddedTorrent (const std::shared_ptr<Torrent> & torrent)
	{
		DispatchInitialDiscovery (
			torrent, [this, &torrent] { RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted); },
			[this, &torrent]
			{
				if (m_DHT) m_DHT->GetPeersAndAnnounce (torrent);
			});
	}

	std::pair<std::shared_ptr<Torrent>, int> TorrentsTunnel::AddMagnet (std::string_view magnet, bool * duplicate)
	{
		if (duplicate) *duplicate = false;
		if (m_Stopping) return { nullptr, 0 };
		auto parsed = ParseTorrentMagnet (magnet);
		if (!parsed) return { nullptr, 0 };
		return AddMagnetState (
			{ parsed->infoHash, parsed->name.empty () ? ToHexString (parsed->infoHash) : parsed->name, parsed->trackers,
				false },
			false, duplicate);
	}

	std::pair<std::shared_ptr<Torrent>, int> TorrentsTunnel::AddMagnetState (
		const TorrentMagnetState & state, bool restoring, bool * duplicate)
	{
		if (duplicate) *duplicate = false;
		if (m_Stopping) return { nullptr, 0 };
		std::string error;
		if (EncodeTorrentMagnetState (state, error).empty ()) return { nullptr, 0 };
		auto existing = FindTorrent (state.infoHash);
		if (existing && duplicate) *duplicate = true;
		if (existing && existing->IsValid ()) return { existing, FindTorrentID (existing) };
		TorrentMagnetState merged = state;
		if (existing)
		{
			merged.name = std::string (existing->GetName ());
			if (merged.name == ToHexString (state.infoHash)) merged.name = state.name;
			merged.stopped = existing->IsStopped (); // duplicate hints never resume an owner-paused magnet
			merged.trackers.clear ();
			for (const auto & tier : existing->GetTrackerTiers ())
				for (const auto & tracker : tier) merged.trackers.push_back (tracker);
			for (const auto & tracker : state.trackers)
				if (std::none_of (merged.trackers.begin (), merged.trackers.end (), [&] (const auto & current)
						{ return i2p::http::URL (current).to_string () == i2p::http::URL (tracker).to_string (); }))
					merged.trackers.push_back (tracker);
			if (EncodeTorrentMagnetState (merged, error).empty ()) return { nullptr, 0 };
		}
		auto torrent = existing
			? existing
			: std::make_shared<Torrent> (state.infoHash,
				  TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent));
		if (!torrent->HasPeerID ()) return { nullptr, 0 };
		Torrent::TrackerTiers tiers;
		for (const auto & tracker : merged.trackers) tiers.push_back ({ tracker });
		if (!tiers.empty () && !torrent->SetTrackerTiers (tiers)) return { nullptr, 0 };
		if (!merged.trackers.empty ()) torrent->SetAnnounce (merged.trackers.front ());
		torrent->SetName (merged.name);
		if (torrent->GetName ().empty ()) torrent->SetName (ToHexString (state.infoHash));
		if (!existing) RestoreIntent (*torrent, merged.stopped, restoring);
		if (existing)
		{
			RegisterTorrentTrackers (*torrent);
			SaveTorrentAdminState (torrent);
			return { torrent, FindTorrentID (torrent) };
		}
		auto [id, inserted] = InsertTorrent (torrent);
		if (inserted)
		{
			auto & status = m_AdminState[state.infoHash];
			status.loaded = true;
			status.savedStopped = restoring && merged.stopped;
			status.initialDiscoveryPending = true;
			status.initialDiscoveryReady = restoring;
			status.initialDiscoveryOwner = torrent;
			if (!restoring) SaveTorrentAdminState (torrent);
			auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
			if (self && !torrent->IsStopped ())
				boost::asio::post (GetService (), [self, torrent] { self->DiscoverAddedTorrent (torrent); });
			return { torrent, id };
		}
		auto raced = FindTorrentByID (id);
		if (raced && duplicate) *duplicate = true;
		return { raced, id };
	}

	std::pair<int, bool> TorrentsTunnel::InsertTorrent (std::shared_ptr<Torrent> torrent, bool * locationFailure)
	{
		if (!torrent || torrent->IsRemoved ()) return { 0, false };
		std::lock_guard<std::mutex> l (m_TorrentsMutex);
		if (m_RemovingTorrents.contains (torrent->GetInfoHash ())) return { 0, false };
		auto [admittedTorrent, inserted] = m_Torrents.emplace (torrent->GetInfoHash (), torrent);
		if (inserted)
		{
			int admittedID = 0;
			bool trackersRegistered = false, reserved = false;
			// Roll back only local registry authority. Initialization may
			// already have scheduled storage work or changed private DHT state.
			auto rollback = i2p::modern::ScopeExit (
				[&]
				{
					if (reserved) m_PathLeases.erase (torrent->GetInfoHash ());
					if (trackersRegistered) ReleaseTorrentTrackers (torrent->GetInfoHash ());
					if (admittedID) m_TorrentsByID.erase (admittedID);
					m_Torrents.erase (admittedTorrent);
				});
			// A pending magnet owns only hash-bound recovery leaves.
			// Its display name must never reserve or authorize a path.
			if (locationFailure) *locationFailure = true;
			if (!m_ReservationRoot) return { 0, false };
			auto state = std::make_shared<PathLease> ();
			const auto base = *m_ReservationRoot / ".openi2pd-state" / ToHexString (torrent->GetInfoHash ());
			if (!state->Acquire (base, PathLease::Kind::State)) return { 0, false };
			reserved = m_PathLeases.emplace (torrent->GetInfoHash (), PathClaims { std::move (state), { } }).second;
			if (!reserved || (torrent->IsValid () && !ReservePayloadLocked (torrent))) return { 0, false };
			if (locationFailure) *locationFailure = false;
			// Reuse freed ids instead of overflowing int after INT_MAX
			// additions. The map is ordered, so a hole scan is bounded by the
			// number of live torrents and only happens at the wrap point.
			int id = 1;
			if (!m_TorrentsByID.empty ())
			{
				int last = m_TorrentsByID.rbegin ()->first;
				if (last < std::numeric_limits<int>::max ())
					id = last + 1;
				else
				{
					id = 0;
					for (int candidate = 1; candidate < std::numeric_limits<int>::max (); candidate++)
					{
						if (!m_TorrentsByID.contains (candidate))
						{
							id = candidate;
							break;
						}
					}
					if (!id)
					{
						LogPrint (eLogError, "TorrentsTunnel: No free torrent id");
						return { 0, false };
					}
				}
			}
			if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TorrentID);
			m_TorrentsByID.emplace (id, torrent);
			m_ListRevision = NextPageRevision ();
			torrent->m_FileRevision = NextPageRevision ();
			torrent->m_PolicyRevision = NextPageRevision ();
			admittedID = id;
			ConfigureTorrentLayeredLimits (*torrent);
			ApplyPeerLimit (*torrent);
			if (torrent->IsValid ()) LoadTorrentAdminState (torrent);
			// Reference the announce URL and every tier once, keyed by this
			// torrent's membership so removal releases each slot exactly once.
			RegisterTorrentTrackers (*torrent, true);
			trackersRegistered = true;
			if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TrackersReady);
			if (!torrent->GetAnnounce ().empty ())
			{
				const auto announceSlot = ResolveTrackerSlot (torrent->GetAnnounce (), false, false);
				torrent->SetAnnounceTrackerID (announceSlot ? static_cast<int> (*announceSlot) : -1);
			}
			// A torrent whose metadata is already private never uses the public
			// DHT, and any state collected before insertion is purged.
			if (m_DHT && torrent->IsPrivate ()) m_DHT->MarkPrivate (torrent->GetInfoHash ());
			rollback.dismiss ();
			return { id, true };
		}
		else // already exists, find id without re-locking m_TorrentsMutex
		{
			for (const auto & [id, torrentByID] : m_TorrentsByID)
				if (torrentByID.lock () == torrent) return { id, false };
			return { 0, false };
		}
	}

	bool TorrentsTunnel::RemoveTorrent (int id, bool deleteFiles)
	{
		return RemoveAtRevision ({ &id, 1 }, false, deleteFiles, 0) == RemovalResult::Queued;
	}

	void TorrentsTunnel::RemoveAllTorrents (bool deleteFiles)
	{
		RemoveAtRevision ({ }, true, deleteFiles, 0);
	}

	bool TorrentsTunnel::RemoveTorrentsFromRpc (std::span<const int> ids, bool all, bool deleteFiles)
	{
		if (!GetLocalDestination () || !GetService ().get_executor ().running_in_this_thread ()) return false;
		const auto result = RemoveAtRevision (ids, all, deleteFiles, 0);
		return result == RemovalResult::Queued || result == RemovalResult::Missing;
	}

	TorrentsTunnel::RemovalResult TorrentsTunnel::RemoveAtRevision (
		std::span<const int> ids, bool all, bool deleteFiles, uint64_t revision)
	{
		if (!GetLocalDestination ()) return RemovalResult::Busy;
		const bool onService = GetService ().get_executor ().running_in_this_thread ();
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		{
			std::lock_guard lock (m_TorrentsMutex);
			if (m_Stopping) return RemovalResult::Busy;
			// A completed edit may still have the row waiting for recheck.
			// Report an expired review before testing that temporary block.
			RefreshGrantEpochLocked ();
			if (revision && revision != m_ListRevision) return RemovalResult::Stale;

			// Prepare every potentially throwing allocation before revoking
			// any owner. A conflict or failed post unwinds the entire batch.
			std::list<std::shared_ptr<Removal>> staged;
			auto rollback = i2p::modern::ScopeExit (
				[&]
				{
					for (const auto & item : staged) m_RemovingTorrents.erase (item->torrent->GetInfoHash ());
				});
			auto prepare = [&] (int id, const std::weak_ptr<Torrent> & owner)
			{
				auto torrent = owner.lock ();
				if (!torrent || torrent->IsRemoved ()) return false;
				const auto & hash = torrent->GetInfoHash ();
				const auto current = m_Torrents.find (hash);
				if (current == m_Torrents.end () || current->second != torrent || m_RemovingTorrents.contains (hash))
					return false;
				if (deleteFiles)
				{
					// Reserving a path does not choose the storage backend.
					// A magnet with no payload owns only hash-bound state.
					const auto claims = m_PathLeases.find (hash);
					if (claims == m_PathLeases.end ()
						|| (claims->second.payload && (!torrent->m_PayloadAdmitted || torrent->m_PayloadChange)))
						return false;
				}
				auto grant = TorrentGrant::Removing (m_Name, ToHexString (hash));
				if (!grant) return false;
				staged.push_back (
					std::make_shared<Removal> (Removal { id, std::move (torrent), std::move (grant), deleteFiles }));
				if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::Removal);
				m_RemovingTorrents.emplace (hash, staged.back ());
				return true;
			};
			if (all)
			{
				if (m_Torrents.size () != m_TorrentsByID.size ()) return RemovalResult::Busy;
				for (const auto & [id, owner] : m_TorrentsByID)
					if (!prepare (id, owner)) return RemovalResult::Busy;
			}
			else
			{
				for (const auto id : ids)
				{
					const auto it = m_TorrentsByID.find (id);
					if (it != m_TorrentsByID.end () && !prepare (id, it->second)) return RemovalResult::Busy;
				}
			}
			// A completed picker may have changed the storage authority
			// without changing an ID. The grants now exclude further edits.
			RefreshGrantEpochLocked ();
			if (revision && revision != m_ListRevision) return RemovalResult::Stale;
			if (staged.empty ()) return all ? RemovalResult::Queued : RemovalResult::Missing;
			if (!self) return RemovalResult::Busy;
			const auto next = NextPageRevision ();
			if (!onService && m_PendingRemovals.empty ())
			{
				boost::asio::post (GetService (),
					[weak = std::weak_ptr<TorrentsTunnel> (self), generation = m_TransferGeneration.load ()]
					{
						auto active = weak.lock ();
						if (active && !active->m_Stopping && generation == active->m_TransferGeneration.load ())
							active->DispatchRemovals ();
					});
			}
			for (const auto & item : staged)
			{
				// Revoke new I/O immediately, including for a native caller
				// on the disk thread. Only the service touches peer state.
				item->torrent->m_Removed.store (true, std::memory_order_release);
				m_TorrentsByID.erase (item->id);
				m_Torrents.erase (item->torrent->GetInfoHash ());
			}
			m_ListRevision = next;
			m_PendingRemovals.splice (m_PendingRemovals.end (), staged);
			rollback.dismiss ();
		}
		if (onService) DispatchRemovals ();
		return RemovalResult::Queued;
	}

	void TorrentsTunnel::DispatchRemovals ()
	{
		// Taking an already committed item must not allocate another
		// container or hold the membership lock during service teardown.
		for (;;)
		{
			std::shared_ptr<Removal> item;
			{
				std::lock_guard lock (m_TorrentsMutex);
				if (m_PendingRemovals.empty ()) return;
				item = std::move (m_PendingRemovals.front ());
				m_PendingRemovals.pop_front ();
			}
			try
			{
				RemoveOnService (item);
			}
			catch (...)
			{
				{
					std::lock_guard lock (m_TorrentsMutex);
					const auto it = m_RemovingTorrents.find (item->torrent->GetInfoHash ());
					if (it != m_RemovingTorrents.end () && it->second == item) it->second.reset ();
				}
				LogPrint (eLogError, "TorrentsTunnel: Removal dispatch failed. Re-add blocked");
			}
		}
	}

	void TorrentsTunnel::AbandonRemovals ()
	{
		// Called with the disk worker drained or absent. A stopped
		// io_context may still contain handlers when it restarts. Drop
		// their authority without retiring a persisted mapping.
		std::unique_lock lock (m_TorrentsMutex);
		m_PendingRemovals.clear ();
		for (auto it = m_RemovingTorrents.begin (); it != m_RemovingTorrents.end ();)
		{
			if (!it->second)
			{
				++it;
				continue;
			}
			const auto hash = it->first;
			auto abandoned = std::move (it->second);
			// A last torrent reference can close provider handles.
			lock.unlock ();
			abandoned.reset ();
			lock.lock ();
			it = m_RemovingTorrents.upper_bound (hash);
		}
	}

	void TorrentsTunnel::RemoveOnService (const std::shared_ptr<Removal> & removal)
	{
		const auto & torrent = removal->torrent;
		torrent->MarkRemoved ();
		const auto infoHash = torrent->GetInfoHash ();
		m_AdminState.erase (infoHash); // service-thread state only
		ClearCommentDiscovery (infoHash);
		// Retire announces that are still airborne for this torrent before
		// the stop announce below creates its own, bounded requests.
		CancelTrackerRequests (infoHash);
		StopTorrent (torrent);
		// Release registry membership only after the event=stopped announces
		// were created with the original URLs, and exactly once per
		// membership even when the payload cleanup below fails.
		ReleaseTorrentTrackers (infoHash);
		// A removed hash must not keep a served peer set, our rendezvous
		// identity or any token we issued for it.
		if (m_DHT) m_DHT->Forget (infoHash);
		// Metadata alone cannot authorize deletion. A magnet may have
		// parsed a valid dictionary but lost the path reservation.
		const bool hasMetadata = !torrent->GetFullPath ().empty ();
		const std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		boost::asio::post (GetDiskIOService (),
			[owner, job = std::weak_ptr<Removal> (removal), hasMetadata]
			{
				auto self = owner.lock ();
				auto item = job.lock ();
				if (!self || !item) return;
				bool complete = false;
				try
				{
					complete = self->RemoveOnDisk (*item, hasMetadata) && item->grant->Retire ();
				}
				catch (...)
				{
					// Treat an uncertain provider result as incomplete cleanup.
				}
				// No engine lock spans provider calls. Publish reuse only
				// after retiring the old mapping and dropping its grant.
				item->grant.reset ();
				{
					const auto & hash = item->torrent->GetInfoHash ();
					std::lock_guard lock (self->m_TorrentsMutex);
					const auto it = self->m_RemovingTorrents.find (hash);
					if (it == self->m_RemovingTorrents.end () || it->second != item) return;
					if (complete)
					{
						self->m_RemovingTorrents.erase (it);
						self->m_PathLeases.erase (hash);
						return;
					}
					it->second.reset ();
				}
				LogPrint (eLogError, "TorrentsTunnel: Removal incomplete. Re-add blocked");
			});
	}

	bool TorrentsTunnel::RemoveOnDisk (const Removal & removal, bool hasMetadata)
	{
		const auto & torrent = removal.torrent;
		if (m_UseIsolatedStorage && !m_StorageWorker) return false;
		if (hasMetadata && !IsContainedPath (torrent->GetFullPath (), true)) return false;
		if (hasMetadata && removal.deleteFiles)
		{
			// A newly selected document tree may not have reached this
			// transfer. Check the shared backend before deleting even state.
			std::optional<bool> documents;
			for (const auto & file : torrent->GetFiles ())
			{
				if (file->IsPadding ()) continue;
				const bool finalNames = file->HasFinalNameStorage ();
				if (documents && *documents != finalNames) return false;
				documents = finalNames;
			}
			if (documents && !removal.grant->MatchesBackend (*documents)) return false;
		}

		bool complete = true;
		std::string error;
		auto removeMetadata = [&] (const std::filesystem::path & relative)
		{
			const bool removed = m_StorageWorker ? m_StorageWorker->RemoveMetadata (relative, error)
												: RemoveFileNoFollow (m_TorrentsDir, relative, error);
			if (!removed) complete = false;
		};
		m_ResolvedPersistence.erase (torrent->GetInfoHash ());
		for (const auto suffix : { ".state", ".magnet" })
			removeMetadata (std::filesystem::path (".openi2pd-state") / (ToHexString (torrent->GetInfoHash ()) + suffix));
		// An unresolved magnet owns only hash-bound recovery files. Its
		// display name never becomes a payload or deletion authority.
		if (!hasMetadata) return complete;
		const auto relative = torrent->GetFullPath ().lexically_relative (m_TorrentsDir);
		for (const auto & suffix : { ".torrent", ".resume" })
		{
			auto metadata = relative;
			metadata += suffix;
			removeMetadata (metadata);
		}
		if (!removal.deleteFiles) return complete;

		// A subtree lease excludes competing registrations. It grants no
		// authority over unlisted files or synthetic BEP 47 padding.
		std::vector<std::filesystem::path> directories;
		for (const auto & file : torrent->GetFiles ())
		{
			if (file->IsPadding ()) continue;
			if (file->HasFinalNameStorage ())
			{
				if (!file->RemovePayload (error)) complete = false;
				continue;
			}
			file->Close ();
			const auto name = file->GetFullFilePath ().lexically_relative (m_TorrentsDir);
			if (!IsSafeRelativePath (name)
				|| (torrent->IsSingleFile () ? name != relative : !IsPathLexicallyWithinRoot (relative, name)))
			{
				complete = false;
				continue;
			}
			for (const auto & suffix : { "", ".part" })
			{
				auto payload = name;
				payload += suffix;
				const auto length = file->GetFileLength ();
				const bool removed = m_StorageWorker ? m_StorageWorker->Remove (payload, length, error)
													: RemoveFileNoFollow (m_TorrentsDir, payload, error, length);
				if (!removed) complete = false;
			}
			for (auto parent = name.parent_path (); !parent.empty (); parent = parent.parent_path ())
				directories.push_back (parent);
		}
		std::sort (directories.begin (), directories.end (),
			[] (const auto & a, const auto & b) { return a.native ().size () > b.native ().size (); });
		directories.erase (std::unique (directories.begin (), directories.end ()), directories.end ());
		for (const auto & directory : directories)
		{
			if (m_StorageWorker)
				(void)m_StorageWorker->RemoveEmptyDirectory (directory, error);
			else
			{
				const auto path = m_TorrentsDir / directory;
				if (!IsContainedPath (path, true)) continue;
#ifdef _WIN32
				(void)RemoveDirectoryW (path.c_str ());
#else
				(void)::rmdir (path.c_str ());
#endif
			}
		}
		return complete;
	}

	int TorrentsTunnel::FindTorrentID (std::shared_ptr<Torrent> torrent) const
	{
		if (torrent)
		{
			std::lock_guard<std::mutex> l (m_TorrentsMutex);
			auto it = std::find_if (m_TorrentsByID.begin (), m_TorrentsByID.end (),
				[torrent] (const auto & torrentByID) { return torrentByID.second.lock () == torrent; });
			if (it != m_TorrentsByID.end ()) return it->first;
		}
		return 0;
	}

	bool TorrentsTunnel::QueueTransferAction (std::optional<int> id, TorrentCommandKind action)
	{
		// Deferred start, stop and reannounce must never address the
		// replacement of a removed transfer or keep a retired tunnel alive.
		const auto run = ControlGeneration ();
		const std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!run || owner.expired ()) return false;
		std::vector<std::weak_ptr<Torrent>> selected;
		{
			std::lock_guard lock (m_TorrentsMutex);
			if (id)
			{
				const auto it = m_TorrentsByID.find (*id);
				if (it == m_TorrentsByID.end () || it->second.expired ()) return false;
				selected.push_back (it->second);
			}
			else
			{
				selected.reserve (m_Torrents.size ());
				for (const auto & it : m_Torrents) selected.emplace_back (it.second);
			}
		}
		boost::asio::post (GetService (),
			[owner, run, action, selected = std::move (selected)]
			{
				auto self = owner.lock ();
				if (!self || self->ControlGeneration () != run) return;
				for (const auto & item : selected)
				{
					auto torrent = item.lock ();
					if (!torrent || torrent->IsRemoved () || self->FindTorrent (torrent->GetInfoHash ()) != torrent)
						continue;
					// RPC and facade start/stop/reannounce bypass the typed
					// control gate. Do not replace unread persisted settings
					// or announce before the initial admin load finishes.
					if (torrent->IsValid ())
					{
						const auto admin = self->m_AdminState.find (torrent->GetInfoHash ());
						if (admin == self->m_AdminState.end () || !admin->second.loaded) continue;
					}
					if (action == TorrentCommandKind::Reannounce)
					{
						if (!self->CanDiscoverTorrent (torrent))
						{
							if (torrent->IsLocalVerificationPending ())
							{
								auto admin = self->m_AdminState.find (torrent->GetInfoHash ());
								if (admin != self->m_AdminState.end ()) admin->second.announceOnWake = true;
							}
							continue;
						}
						// An explicit announce supersedes any request still in flight.
						self->CancelTrackerRequests (torrent->GetInfoHash ());
						self->RequestTorrentTrackers (torrent, eTrackerAnnounceEventNone);
						if (self->m_DHT && !torrent->IsPrivate ()) self->m_DHT->GetPeersAndAnnounce (torrent);
						continue;
					}
					if (action == TorrentCommandKind::Stop)
						self->StopTorrent (torrent);
					else if (action == TorrentCommandKind::Start)
						self->ResumeWithCapacity (torrent);
					else
						continue;
					self->SaveTorrentAdminState (torrent);
				}
			});
		return true;
	}

	bool TorrentsTunnel::StopTorrent (int id)
	{
		return QueueTransferAction (id, TorrentCommandKind::Stop);
	}

	void TorrentsTunnel::StopTorrent (std::shared_ptr<Torrent> torrent)
	{
		if (!torrent) return;
		const auto infoHash = torrent->GetInfoHash ();
		ClearCommentDiscovery (infoHash);
		const bool wasRunning = !torrent->IsStopped ();
		torrent->m_RecoveryHeld = false;
		torrent->SetStopped (true);
		if (m_WebBlock && m_WebBlock->torrent == torrent) CancelWebBlock (false);
		// A paused torrent keeps no announce in flight; the stopped announce
		// below is admitted as a fresh, bounded request.
		CancelTrackerRequests (infoHash);
		if (m_DHT && wasRunning)
		{
			// A private swarm was never announced: drop every trace instead of
			// performing a public self-unannounce for a hash we never published.
			if (torrent->IsPrivate ())
				m_DHT->Forget (infoHash);
			else
				m_DHT->Unannounce (infoHash);
		}
		torrent->UpdateStatus (i2p::util::GetMonotonicSeconds ());
		// Persist the current verified/complete set while the session still
		// owns its payload and before shutdown tears the disk queue down.
		if (torrent->IsValid ())
			boost::asio::post (GetDiskIOService (),
				[torrent]
				{
					// Release payload/part/SAF handles before the resume write;
					// paused torrents must not keep files open until the
					// inactivity sweep (or forever on Windows).
					for (const auto & file : torrent->GetFiles ())
						if (!file->IsPadding ()) file->Close ();
					torrent->SaveTorrentResumeFile ();
				});
		// Never disclose a held swarm during shutdown or removal. Ordered
		// policy state resets after the stop announce so a later start
		// begins again at tier zero.
		if (wasRunning) RequestTorrentTrackers (torrent, eTrackerAnnounceEventStopped);
		ResetTrackerPolicy (infoHash);
		// close connections
		auto connections = torrent->GetConnections ();
		for (auto it : connections) it->Close ();
	}

	void TorrentsTunnel::StopAllTorrents ()
	{
		QueueTransferAction (std::nullopt, TorrentCommandKind::Stop);
	}

	bool TorrentsTunnel::StartTorrent (int id)
	{
		return QueueTransferAction (id, TorrentCommandKind::Start);
	}

	void TorrentsTunnel::StartAllTorrents ()
	{
		QueueTransferAction (std::nullopt, TorrentCommandKind::Start);
	}

	bool TorrentsTunnel::ReannounceTorrent (int id)
	{
		return QueueTransferAction (id, TorrentCommandKind::Reannounce);
	}

	void TorrentsTunnel::ReannounceAllTorrents ()
	{
		QueueTransferAction (std::nullopt, TorrentCommandKind::Reannounce);
	}

	void TorrentsTunnel::UpdateTorrentInfo (std::shared_ptr<Torrent> torrent, std::string_view info)
	{
		if (!torrent || torrent->IsRemoved () || torrent->IsStopped () || torrent->IsValid ()) return;
		if (!torrent->ParseInfo (info)) return;
		ApplyPeerLimit (*torrent);
		// The info hash was already verified, but a hash-valid document can
		// still be unusable: an unsupported version or a broken file layout
		// records an error instead of building a file list. Persisting it or
		// creating payload files for a torrent that can never run would leave
		// half-initialised state behind, so stop before either step.
		if (torrent->GetError () != eTorrentErrorNoError)
		{
			LogPrint (eLogError, "TorrentsTunnel: Rejecting unusable magnet metadata: ", torrent->GetErrorStr ());
			return;
		}
		// First metadata arrival changes validity (open-tracker eligibility)
		// and may reveal privacy; discard any pre-metadata ordered state.
		ResetTrackerPolicy (torrent->GetInfoHash ());
		if (torrent->IsPrivate ())
		{
			// Metadata may reveal a private swarm after trackerless discovery.
			// Purge every DHT trace collected before the metadata arrived and
			// refuse later get_peers/announce_peer for this hash, then drop all
			// pre-metadata peers; resume only from authorized trackers. Any
			// in-flight announce or pending UDP connect is re-authorized.
			if (m_DHT) m_DHT->MarkPrivate (torrent->GetInfoHash ());
			CancelTrackerRequests (torrent->GetInfoHash ());
			ClearCommentDiscovery (torrent->GetInfoHash ());
			auto connections = torrent->GetConnections ();
			for (const auto & connection : connections) connection->Close ();
		}
		bool reserved = false;
		try
		{
			std::lock_guard lock (m_TorrentsMutex);
			const auto current = m_Torrents.find (torrent->GetInfoHash ());
			if (current == m_Torrents.end () || current->second != torrent) return;
			// A review of the unresolved magnet covered only hash-bound
			// state. Expire it before the same ID can own payload files.
			m_ListRevision = NextPageRevision ();
			reserved = torrent->IsValid () && SetTorrentPathWithinRoot (torrent) && ReservePayloadLocked (torrent);
		}
		catch (const std::exception &)
		{
			// Path encoding and index allocation failures have the
			// same closed outcome as an existing name reservation.
		}
		if (!reserved)
		{
			torrent->m_FullPath.clear ();
			torrent->SetError (eTorrentErrorLocation);
			torrent->SetStopped (true);
			LogPrint (eLogError, "TorrentsTunnel: Magnet payload name unavailable");
			return;
		}
		LoadTorrentAdminState (torrent);
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self) return;
		boost::asio::post (GetDiskIOService (),
			[self, torrent, content = torrent->CreateTorrentFileContent ()] ()
			{
				if (self->m_Stopping || torrent->IsRemoved () || self->FindTorrent (torrent->GetInfoHash ()) != torrent)
					return;
				self->SaveTorrentFile (torrent, content);
				self->InitTorrentFiles (torrent);
			});
	}

	void TorrentsTunnel::RevokeInboundAccepts ()
	{
		std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
		m_InboundAcceptStopped = true;
		if (m_PeerDialGeneration)
		{
			std::lock_guard<std::mutex> admission (m_PeerDialGeneration->mutex);
			m_PeerDialGeneration->active = false;
		}
		if (m_InboundAcceptGeneration)
		{
			std::lock_guard<std::mutex> admission (m_InboundAcceptGeneration->mutex);
			m_InboundAcceptGeneration->active = false;
		}
	}

	void TorrentsTunnel::ProtocolBackoff::Expire (uint64_t now)
	{
		for (auto & fault : faults)
			if (fault.strikes && now - fault.first >= Window) fault = { };
	}

	void TorrentsTunnel::ProtocolBackoff::Record (const i2p::data::IdentHash & peer, uint64_t now)
	{
		Expire (now);
		Fault * freeSlot = nullptr;
		for (auto & fault : faults)
		{
			if (!fault.strikes)
				freeSlot = &fault;
			else if (fault.peer == peer)
			{
				fault.strikes = std::min (6u, fault.strikes + 1);
				fault.last = now;
				return;
			}
		}
		if (freeSlot) *freeSlot = Fault { peer, now, now, 1 };
	}

	bool TorrentsTunnel::ProtocolBackoff::Reject (const i2p::data::IdentHash & peer, uint64_t now)
	{
		// Refusals never extend a block. Three distinct
		// malformed connections trigger 30 s, then up to 240 s.
		for (const auto & fault : faults)
			if (fault.strikes >= 3 && fault.peer == peer && now - fault.first < Window
				&& now - fault.last < (30u << (fault.strikes - 3)))
			{
				++rejected;
				return true;
			}
		return false;
	}

	i2p::stream::StreamingDestination::Acceptor TorrentsTunnel::CreateInboundAcceptor ()
	{
		std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (owner.expired ()) return { };
		auto generation = std::make_shared<InboundAcceptGeneration> ();
		{
			std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
			if (m_InboundAcceptStopped) return { };
			if (m_InboundAcceptGeneration)
			{
				std::lock_guard<std::mutex> admission (m_InboundAcceptGeneration->mutex);
				m_InboundAcceptGeneration->active = false;
			}
			m_InboundAcceptGeneration = generation;
		}
		return [owner, generation] (std::shared_ptr<i2p::stream::Stream> stream)
		{
			if (!stream) return;
			auto self = owner.lock ();
			if (!self)
			{
				stream->Close ();
				return;
			}
			// Streaming dispatches on the destination service. Keep shutdown
			// admission serialized until the handler and its receive exist.
			std::unique_lock<std::mutex> admission (generation->mutex);
			if (!generation->active || self->m_Stopping)
			{
				admission.unlock ();
				stream->Close ();
				return;
			}
			if (auto remote = stream->GetRemoteIdentity ();
				remote && self->m_ProtocolBackoff.Reject (remote->GetIdentHash (), i2p::util::GetMonotonicSeconds ()))
			{
				admission.unlock ();
				stream->Close ();
				return;
			}
			if (self->CountPeerHandlers () + self->m_PendingDials.size () >= MAX_TOTAL_PEERS)
			{
				admission.unlock ();
				LogPrint (
					eLogWarning, "TorrentsTunnel: Refusing inbound peer at the connection limit ", MAX_TOTAL_PEERS);
				stream->Close ();
				return;
			}
			self->WakePool ();
			auto connection = std::make_shared<PeerConnection> (self, stream);
			self->ConfigurePeerLayeredLimits (*connection);
			if (!self->AddHandler (connection))
			{
				admission.unlock ();
				connection->Terminate ();
				return;
			}
			connection->ReceiveHandshake ();
		};
	}

	void TorrentsTunnel::Accept ()
	{
		auto localDestination = GetLocalDestination ();
		if (localDestination)
		{
			if (!localDestination->IsAcceptingStreams ()) // set it as default if not set yet
			{
				auto acceptor = CreateInboundAcceptor ();
				if (acceptor)
				{
					// SetAcceptor publishes immediately but posts dispatch, so
					// registration can share the synchronous stop barrier.
					std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
					if (!m_InboundAcceptStopped && !m_Stopping) localDestination->AcceptStreams (acceptor);
				}
			}
		}
		else
			LogPrint (eLogError, "TorrentsTunnel: Local destination not set");
	}

	size_t TorrentsTunnel::CountPeerHandlers ()
	{
		size_t count = 0;
		IterateHandlers (
			[&count] (std::shared_ptr<i2p::client::I2PServiceHandler> handler)
			{
				if (handler) count++;
			});
		return count;
	}

	void TorrentsTunnel::ApplyPeerLimit (Torrent & torrent) const
	{
		torrent.m_PeerLimit.store (
			Torrent::PeerLimitFor (torrent.GetNumPieces (), m_TransferLimits.downloadKiB, PeerCeiling ()));
	}

	void TorrentsTunnel::ConfigureTorrentLayeredLimits (Torrent & torrent) const
	{
		torrent.ConfigureLayeredBudgets (m_ConfiguredLayeredLimits);
	}

	void TorrentsTunnel::ConfigurePeerLayeredLimits (PeerConnection & peer) const
	{
		peer.ConfigureLayeredBudgets (m_ConfiguredLayeredLimits);
	}

	size_t TorrentsTunnel::PendingFor (const Torrent & torrent) const
	{
		size_t pending = 0;
		for (const auto & [id, dial] : m_PendingDials)
			if (dial.torrent.lock ().get () == &torrent) ++pending;
		return pending;
	}

	size_t TorrentsTunnel::PeerRoom (Torrent & torrent) const
	{
		std::erase_if (torrent.m_Connections, [] (const auto & entry) { return entry.second.expired (); });
		const auto used = torrent.m_Connections.size () + PendingFor (torrent);
		const auto limit = torrent.PeerLimit ();
		return used < limit ? limit - used : 0;
	}

	bool TorrentsTunnel::CanDial (Torrent & torrent)
	{
		if (m_PendingDials.size () >= MAX_TOTAL_DIALS || PendingFor (torrent) >= MAX_DIALS_PER_TORRENT
			|| !PeerRoom (torrent))
			return false;
		return CountPeerHandlers () + m_PendingDials.size () < MAX_TOTAL_PEERS;
	}

	void TorrentsTunnel::FinishDial (uint64_t dial)
	{
		m_PendingDials.erase (dial);
	}

	void TorrentsTunnel::ExpireDials (uint64_t now)
	{
		for (auto it = m_PendingDials.begin (); it != m_PendingDials.end ();)
		{
			// A completed dial erases itself; these entries only survive when
			// the completion callback never ran (for example a destination
			// that was not ready). Never let them pin a slot forever.
			if (it->second.torrent.expired () || now > it->second.started + PEER_DIAL_TIMEOUT)
				it = m_PendingDials.erase (it);
			else
				++it;
		}
	}

	uint64_t TorrentsTunnel::NextTrackerPolicySeed (const Torrent & torrent)
	{
		if (m_TrackerPolicySeedForTesting) return m_TrackerPolicySeedForTesting ();
		if (auto destination = GetLocalDestination ()) return destination->GetRng () ();
		uint64_t seed = 1469598103934665603ULL;
		for (const auto byte : torrent.GetInfoHash ())
		{
			seed ^= byte;
			seed *= 1099511628211ULL;
		}
		return seed;
	}

	std::vector<std::vector<size_t>> TorrentsTunnel::BuildOrderedTrackerTiers (const Torrent & torrent) const
	{
		struct LiveSlot
		{
			size_t id = 0;
			std::string url;
			bool open = false;
		};
		std::vector<LiveSlot> live;
		{
			std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
			live.reserve (m_Trackers.size ());
			for (size_t i = 0; i < m_Trackers.size (); ++i)
			{
				if (!IsTrackerSlotLive (m_TrackerSlots, i)) continue;
				auto url = std::get<0> (m_Trackers[i]).to_string ();
				if (url.empty ()) continue;
				const bool open = m_TrackerSlots[i].isCommon
					|| std::ranges::any_of (m_Catalog,
						[i] (const TrackerCatalogEntry & entry) { return entry.scope == "common" && entry.slot == i; });
				live.push_back (LiveSlot { i, std::move (url), open });
			}
		}
		std::unordered_map<std::string, size_t> byUrl;
		for (const auto & slot : live) byUrl.try_emplace (slot.url, slot.id);
		std::set<size_t> seen;
		std::vector<std::vector<size_t>> tiers;
		const auto pushTier = [&tiers] (std::vector<size_t> & slots)
		{
			if (slots.empty ()) return;
			tiers.push_back (std::move (slots));
			slots.clear ();
		};
		const bool explicitOrConfigured = torrent.HasExplicitTrackers () || !torrent.GetAnnounce ().empty ()
			|| !torrent.GetTrackerTiers ().empty ();
		if (explicitOrConfigured)
		{
			const auto addUrls = [&] (const std::vector<std::string> & urls)
			{
				std::vector<size_t> slots;
				for (const auto & url : urls)
				{
					auto found = byUrl.find (i2p::http::URL (url).to_string ());
					if (found == byUrl.end () || seen.contains (found->second)) continue;
					if (!IsTorrentTracker (found->second, torrent)) continue;
					seen.insert (found->second);
					slots.push_back (found->second);
				}
				pushTier (slots);
			};
			for (const auto & tier : torrent.GetTrackerTiers ()) addUrls (tier);
			if (torrent.GetTrackerTiers ().empty () && !torrent.GetAnnounce ().empty ())
			{
				std::vector<std::string> primary { std::string (torrent.GetAnnounce ()) };
				addUrls (primary);
			}
			if (m_OpenTrackers && torrent.IsValid () && !torrent.IsPrivate ())
			{
				// Configured open/common trackers form the final fallback
				// tier so explicit audiences are never silently broadened
				// while a higher explicit tier is active.
				std::vector<size_t> open;
				for (const auto & slot : live)
				{
					if (!slot.open || seen.contains (slot.id)) continue;
					if (!IsTorrentTracker (slot.id, torrent)) continue;
					seen.insert (slot.id);
					open.push_back (slot.id);
				}
				pushTier (open);
			}
		}
		else
		{
			std::vector<size_t> slots;
			for (const auto & slot : live)
				if (IsTorrentTracker (slot.id, torrent) && seen.insert (slot.id).second) slots.push_back (slot.id);
			pushTier (slots);
		}
		return tiers;
	}

	void TorrentsTunnel::EnsureOrderedTrackerPolicy (const std::shared_ptr<Torrent> & torrent)
	{
		if (m_TrackerPolicyMode != TrackerPolicyMode::Ordered || !torrent || torrent->IsPrivate ()) return;
		const auto infoHash = torrent->GetInfoHash ();
		const auto revision = m_TrackerPolicyRevision.load (std::memory_order_acquire);
		auto existing = m_TrackerPolicies.find (infoHash);
		if (existing != m_TrackerPolicies.end () && existing->second.revision != revision)
		{
			m_TrackerPolicies.erase (existing);
			existing = m_TrackerPolicies.end ();
		}
		if (existing != m_TrackerPolicies.end ()) return;
		TrackerPolicyEntry entry;
		entry.revision = revision;
		entry.policy.Reset (BuildOrderedTrackerTiers (*torrent), NextTrackerPolicySeed (*torrent));
		m_TrackerPolicies.emplace (infoHash, std::move (entry));
	}

	bool TorrentsTunnel::TrackerAllowedByPolicy (
		const std::shared_ptr<Torrent> & torrent, size_t trackerID, TrackerAnnounceEvent event)
	{
		if (m_TrackerPolicyMode != TrackerPolicyMode::Ordered || !torrent || torrent->IsPrivate ()
			|| event == eTrackerAnnounceEventStopped)
			return true;
		EnsureOrderedTrackerPolicy (torrent);
		auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
		if (it == m_TrackerPolicies.end ()) return false;
		it->second.policy.AdvanceIfExhausted ();
		if (!it->second.policy.IsActive (trackerID)) return false;
		it->second.policy.MarkUsed (trackerID);
		return true;
	}

	void TorrentsTunnel::NoteTrackerSuccess (const std::shared_ptr<Torrent> & torrent, size_t trackerID)
	{
		if (!torrent) return;
		auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
		if (it == m_TrackerPolicies.end ()) return;
		if (it->second.revision != m_TrackerPolicyRevision.load (std::memory_order_acquire))
		{
			m_TrackerPolicies.erase (it);
			return;
		}
		it->second.policy.MarkSuccess (trackerID);
	}

	void TorrentsTunnel::NoteTrackerPolicyFailure (const std::shared_ptr<Torrent> & torrent, size_t trackerID)
	{
		if (!torrent) return;
		auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
		if (it == m_TrackerPolicies.end ()) return;
		if (it->second.revision != m_TrackerPolicyRevision.load (std::memory_order_acquire))
		{
			m_TrackerPolicies.erase (it);
			return;
		}
		it->second.policy.MarkFailure (trackerID);
		it->second.policy.AdvanceIfExhausted ();
	}

	void TorrentsTunnel::NoteTrackerFailure (
		const std::shared_ptr<Torrent> & torrent, size_t trackerID, std::string_view reason)
	{
		if (!torrent) return;
		torrent->ReportTrackerFailure (trackerID, reason);
		NoteTrackerPolicyFailure (torrent, trackerID);
	}

	void TorrentsTunnel::ResetTrackerPolicy (const Torrent::InfoHash & infoHash)
	{
		m_TrackerPolicies.erase (infoHash);
	}

	void TorrentsTunnel::ResetAllTrackerPolicies ()
	{
		m_TrackerPolicies.clear ();
	}

	void TorrentsTunnel::AdmitTrackerPeersToDHT (const std::shared_ptr<Torrent> & torrent, size_t trackerID)
	{
		if (!m_DHT || !torrent || !torrent->IsValid () || torrent->GetError () != eTorrentErrorNoError
			|| torrent->IsPrivate () || torrent->IsStopped () || torrent->IsRemoved ()
			|| torrent->IsLocalVerificationPending () || !IsTorrentTracker (trackerID, *torrent))
			return;
		auto peers = torrent->GetNonConnectedPeers (trackerID);
		if (peers.empty ()) return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		std::unordered_set<i2p::data::IdentHash> candidates;
		for (const auto & candidate : torrent->GetPeerCandidatesToConnect (now, MAX_PEER_CANDIDATES))
			candidates.insert (candidate);
		auto destination = GetLocalDestination ();
		std::vector<i2p::data::IdentHash> ordered;
		ordered.reserve (peers.size ());
		for (const auto & peer : peers)
		{
			if (peer.IsZero ()) continue;
			if (destination && peer == destination->GetIdentHash ()) continue;
			if (candidates.contains (peer)) continue;
			const bool pending = std::any_of (m_PendingDials.begin (), m_PendingDials.end (),
				[&] (const auto & entry)
				{
					auto owner = entry.second.torrent.lock ();
					return owner == torrent && entry.second.peer == peer;
				});
			if (pending) continue;
			ordered.push_back (peer);
		}
		if (ordered.empty ()) return;
		std::sort (ordered.begin (), ordered.end (), [] (const auto & left, const auto & right)
			{ return std::memcmp (left.data (), right.data (), left.len) < 0; });
		if (ordered.size () > MAX_PEERS_PER_TRACKER_RESPONSE) ordered.resize (MAX_PEERS_PER_TRACKER_RESPONSE);
		m_DHT->AdmitTrackerPeers (torrent, ordered, MAX_DHT_TRACKER_ADMIT_PEERS);
	}

	void TorrentsTunnel::RequestTorrentTrackers (std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event)
	{
		if (m_StartupRecoveryPending.load ()) return;
		if (!torrent || !torrent->HasPeerID () || (torrent->IsStopped () && event != eTrackerAnnounceEventStopped))
			return;
		if (event != eTrackerAnnounceEventStopped && torrent->IsLocalVerificationPending ())
		{
			// Defer availability/seed-state discovery until the bounded
			// verification pass publishes a truthful bitmap. Explicit
			// stopped cleanup remains allowed below.
			if (event == eTrackerAnnounceEventStarted)
			{
				if (auto state = m_AdminState.find (torrent->GetInfoHash ()); state != m_AdminState.end ())
					state->second.announceOnWake = true;
			}
			return;
		}
		const bool ready = WakePool ();
		if (auto state = m_AdminState.find (torrent->GetInfoHash ()); state != m_AdminState.end ())
		{
			if (event == eTrackerAnnounceEventStarted)
				state->second.announceOnWake = !ready;
			else if (event == eTrackerAnnounceEventStopped)
				state->second.announceOnWake = false;
		}
		if (!ready) return;
		if (m_TrackerPolicyMode == TrackerPolicyMode::Ordered && !torrent->IsPrivate ())
		{
			if (event == eTrackerAnnounceEventStopped)
			{
				// Only trackers contacted in this policy generation receive the
				// stopped event; uncontacted fallback tiers stay suppressed.
				auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
				if (it != m_TrackerPolicies.end ())
				{
					const auto used = it->second.policy.UsedSlots ();
					for (const auto trackerID : used) RequestTracker (trackerID, torrent, event);
				}
				return;
			}
			EnsureOrderedTrackerPolicy (torrent);
			auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
			if (it == m_TrackerPolicies.end ()) return;
			it->second.policy.AdvanceIfExhausted ();
			const auto active = it->second.policy.ActiveSlots ();
			for (const auto trackerID : active) RequestTracker (trackerID, torrent, event);
			return;
		}
		for (size_t i = 0; i < m_Trackers.size (); i++) RequestTracker (i, torrent, event);
	}

	bool TorrentsTunnel::IsTorrentTracker (size_t trackerID, const Torrent & torrent) const
	{
		// A released, non-common slot keeps its index but carries no announce
		// URL: it must never match, be announced to or appear in a snapshot.
		if (!IsTrackerSlotLive (m_TrackerSlots, trackerID)) return false;
		const auto & url = std::get<0> (m_Trackers[trackerID]);
		const auto matches = [&url] (std::string_view announce)
		{ return !announce.empty () && url.to_string () == i2p::http::URL (announce).to_string (); };
		if (torrent.IsPrivate ())
		{
			// Java TrackerClient registers only the primary "announce" URL
			// for a private torrent and ignores announce-list. Never contact
			// another tier endpoint for a closed swarm.
			return matches (torrent.GetAnnounce ());
		}
		for (const auto & tier : torrent.GetTrackerTiers ())
			for (const auto & announce : tier)
				if (matches (announce)) return true;
		if (torrent.GetTrackerTiers ().empty () && matches (torrent.GetAnnounce ())) return true;
		if (torrent.HasExplicitTrackers () || !torrent.GetAnnounce ().empty () || !torrent.GetTrackerTiers ().empty ())
		{
			// Open/common trackers participate only after explicit opt-in
			// and only for metadata-validated public torrents. Unknown
			// privacy (unresolved magnets) and private torrents are excluded.
			if (m_OpenTrackers && torrent.IsValid () && IsOpenTrackerSlot (trackerID)) return true;
			return false;
		}
		// Metadata-less magnets may use configured bootstrap trackers.
		// Additional endpoints require verified public metadata.
		if (!torrent.IsValid () && !m_TrackerSlots[trackerID].isCommon) return false;
		auto membership = m_TrackerMemberships.find (torrent.GetInfoHash ());
		return membership != m_TrackerMemberships.end ()
			&& std::ranges::find (membership->second, trackerID) != membership->second.end ();
	}

	bool TorrentsTunnel::IsOpenTrackerSlot (size_t trackerID) const
	{
		if (trackerID >= m_TrackerSlots.size () || trackerID >= m_Trackers.size ()) return false;
		if (m_TrackerSlots[trackerID].isCommon) return true;
		return std::ranges::any_of (m_Catalog, [trackerID] (const TrackerCatalogEntry & entry)
			{ return entry.scope == "common" && entry.slot == trackerID; });
	}

	std::optional<int> TorrentsTunnel::GetTorrentTrackerTier (size_t trackerID, const Torrent & torrent) const
	{
		// Snapshot the slot table and announce URL under one registry lock;
		// membership itself is service-thread-only state.
		std::lock_guard lock (m_TrackerRegistryMutex);
		if (!IsTorrentTracker (trackerID, torrent)) return std::nullopt;
		const auto address = std::get<0> (m_Trackers[trackerID]).to_string ();
		if (address.empty ()) return std::nullopt;
		const auto normalized = [] (std::string_view value) { return i2p::http::URL (value).to_string (); };
		const auto target = normalized (address);
		int tierIndex = 0;
		for (const auto & tier : torrent.GetTrackerTiers ())
		{
			for (const auto & announce : tier)
				if (normalized (announce) == target) return tierIndex;
			++tierIndex;
		}
		return -1;
	}

	bool TorrentsTunnel::RequestTracker (size_t trackerID, std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event)
	{
		if (!torrent || !torrent->HasPeerID () || !IsTorrentTracker (trackerID, *torrent)) return false;
		if (event != eTrackerAnnounceEventStopped && !CanDiscoverTorrent (torrent)) return false;
		if (!WakePool ()) return false;
		if (!TrackerAllowedByPolicy (torrent, trackerID, event)) return false;
		i2p::http::URL reqURL = std::get<0> (m_Trackers[trackerID]);
		if (!IsI2PTrackerURL (reqURL))
		{
			LogPrint (
				eLogWarning, "TorrentsTunnel: Non-I2P address ", reqURL.host, " for torrent ", torrent->GetName ());
			return false;
		}
		if (reqURL.schema == "udp")
		{
			// BEP 15 defaults an omitted datagram-tracker port to 6969. Apply
			// it at the use site: rewriting the stored URL would break the
			// exact announce-URL identity used by IsTorrentTracker().
			const uint16_t datagramPort = reqURL.port ? reqURL.port : DATAGRAM_TRACKER_DEFAULT_PORT;
			auto ts = i2p::util::GetMonotonicMilliseconds ();
			auto & tracker = m_Trackers[trackerID];
			const auto connectionID = std::get<2> (tracker);
			const auto expiration = std::get<3> (tracker);
			const auto fromPort = std::get<4> (tracker);
			if (connectionID && ts <= expiration)
			{
				if (!SendAnnounceToDatagramTracker (
						trackerID, connectionID, torrent, reqURL.host, datagramPort, fromPort, event))
				{
					if (!torrent->IsStopped () && !torrent->IsRemoved () && IsTorrentTracker (trackerID, *torrent))
						NoteTrackerFailure (torrent, trackerID, "request failed");
					return false;
				}
				return true;
			}
			// Preserve one in-flight connect per tracker. Additional events
			// queue behind that handshake (bounded) instead of opening a
			// parallel connect or overwriting the pending event.
			for (auto & entry : m_DatagramTrackerTransactions)
				if (entry.second.connect && entry.second.trackerID == trackerID)
				{
					const auto & queued = entry.second;
					if (queued.torrent.lock () == torrent && queued.event == event) return true;
					if (queued.pending.size () >= MAX_INFLIGHT_TRACKER_REQUESTS) return false;
					entry.second.pending.emplace_back (torrent, event);
					return true;
				}
			// The connect transaction owns its own bounded phase deadline.
			ClearDatagramTrackerConnection (trackerID);
			ConnectToDatagramTracker (trackerID, reqURL.host, datagramPort, torrent, event);
			for (const auto & entry : m_DatagramTrackerTransactions)
				if (entry.second.connect && entry.second.trackerID == trackerID) return true;
			// Synchronous connect construction failure already reported the
			// tracker failure ladder; never report a successful dispatch.
			return false;
		}
		// Single-flight admission, before any announce parameter is built: a
		// tracker that never answers must not accumulate parallel requests
		// from the retry ladder, and the deadline armed below is the only
		// path that retires a request whose completion never arrives.
		const TrackerRequestKey key { torrent->GetInfoHash (), trackerID };
		if (!AcquireTrackerRequest (key, torrent))
		{
			LogPrint (eLogDebug, "TorrentsTunnel: Tracker ", trackerID,
				" announce already in flight or at the request limit");
			return false;
		}
		const auto authority = m_TrackerRequests.Authority (key);
		// Authority is a non-reused admission generation across run restarts.
		// Roll back synchronous construction only; never invoke completion.
		auto rollback = i2p::modern::ScopeExit ([&] { ReleaseTrackerRequest (key, authority); });
		if (IsFastTrackerAnnounce (event)) MarkTrackerRequestFastStopped (key, authority);
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TrackerParameters);
		std::map<std::string, std::string> params;
		params.emplace ("info_hash", torrent->GetHexStringInfoHash ());
		// Percent-encoded per-torrent random peer id. The tunnel identity is
		// never announced and never used as a peer id.
		const auto & peerID = torrent->GetPeerID ();
		params.emplace ("peer_id",
			PercentEncodeQueryValue (
				std::string_view (reinterpret_cast<const char *> (peerID.data ()), peerID.size ())));
		params.emplace ("ip", GetLocalDestination ()->GetIdentity ()->ToBase64 () + ".i2p");
		params.emplace ("port", std::to_string (TORRENT_PORT)); // 6881
		params.emplace ("compact", "1");
		params.emplace ("uploaded", std::to_string (torrent->GetUploaded ()));
		const auto progress = torrent->GetAnnounceProgress ();
		params.emplace ("downloaded", std::to_string (torrent->GetLength () - torrent->GetFullLeft ()));
		// Whole-torrent "left" (BEP 3 / Java TrackerClient), with the phony 1
		// for a magnet that has no metadata yet. A skip-selected torrent
		// still reports its missing pieces here even though the UI shows it
		// complete.
		params.emplace ("left", std::to_string (progress.left));
		// Echo the opaque tracker id a previous response supplied (BEP 3).
		auto trackerIDValue = torrent->GetTrackerID (trackerID);
		if (!trackerIDValue.empty ()) params.emplace ("trackerid", PercentEncodeQueryValue (trackerIDValue));
		// event=completed is a whole-torrent statement: never send it while
		// any piece is still missing, even when the file selection is
		// complete.
		if (event == eTrackerAnnounceEventCompleted && !progress.completed) event = eTrackerAnnounceEventNone;
		int numWant = 0;
		if (!torrent->IsComplete () && (event == eTrackerAnnounceEventNone || event == eTrackerAnnounceEventStarted))
			numWant = std::min (TRACKER_MAX_NUM_WANT, ClampToInt (PeerRoom (*torrent)));
		params.emplace ("numwant", std::to_string (numWant));
		if (event != eTrackerAnnounceEventNone) params.emplace ("event", TrackerAnnounceEventStr[event]);
		// Java appends announce parameters to the tracker URL rather than
		// replacing its query. Preserve passkeys and other pre-existing
		// tracker parameters.
		const bool hadQuery = reqURL.hasquery;
		std::string existingQuery = reqURL.query;
		reqURL.create_query (params);
		if (hadQuery)
		{
			if (!existingQuery.empty ()) reqURL.query = existingQuery + "&" + reqURL.query;
			reqURL.hasquery = true;
		}

		const uint16_t trackerPort = TrackerConnectionPort (reqURL);
		auto req = std::make_shared<boost::beast::http::request<boost::beast::http::string_body>> (
			boost::beast::http::verb::get, reqURL.to_string (true), 11); // HTTP 1.1
		req->set (boost::beast::http::field::host, TrackerHostHeader (reqURL));
		req->set (boost::beast::http::field::user_agent, "I2PSocketEepGet");
		req->keep_alive (false); // Connection: close
		std::weak_ptr<i2p::client::I2PService> weakSelf = weak_from_this ();
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TrackerDispatch);
		CreateStream (
			[weakSelf, req, torrent, key, authority, event] (std::shared_ptr<i2p::stream::Stream> stream)
			{
				auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
				if (!self)
				{
					if (stream) stream->AsyncClose ();
					return;
				}
				// A dial that never produced a stream is retired by the deadline
				// timer, which reports the failure and releases the key.
				if (!stream) return;
				// A request retired by the deadline (or by a stop/cancel) must not
				// keep a dialed stream open. A live request still requires a live
				// slot and matching membership, except for an event=stopped
				// announce: it was authorized when the request was created and must
				// reach it even after removal retires membership.
				const bool stoppedEvent = event == eTrackerAnnounceEventStopped;
				const bool authorized = stoppedEvent
					|| (IsTrackerSlotLive (self->m_TrackerSlots, key.trackerID)
						&& self->IsTorrentTracker (key.trackerID, *torrent)
						&& self->CanDiscoverTorrent (torrent));
				if (!self->m_TrackerRequests.Find (key, authority) || !authorized
					|| (!stoppedEvent && torrent->IsStopped ()))
				{
					stream->AsyncClose ();
					self->ReleaseTrackerRequest (key, authority);
					return;
				}
				if (auto * state = self->m_TrackerRequests.Find (key, authority)) state->stream = stream;
				auto httpStream = std::make_shared<i2p::client::BoostAsyncStream> (stream);
				boost::beast::http::async_write (*httpStream, *req,
					[weakSelf, httpStream, torrent, req, key, authority] (
						const boost::beast::error_code & ecode, size_t bytes_transferred)
					{
						auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
						if (!self) return;
						self->TrackerRequestSent (ecode, bytes_transferred, httpStream, torrent, req, key, authority);
					});
			},
			reqURL.host, trackerPort);
		rollback.dismiss ();
		return true;
	}

	void TorrentsTunnel::AcquireTrackerSlot (size_t trackerID)
	{
		std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
		AcquireTrackerSlotReference (m_TrackerSlots, trackerID);
	}

	bool TorrentsTunnel::PinTrackerSlot (size_t trackerID)
	{
		std::lock_guard lock (m_TrackerRegistryMutex);
		if (!IsTrackerSlotLive (m_TrackerSlots, trackerID)
			|| m_TrackerSlots[trackerID].references == std::numeric_limits<uint32_t>::max ())
			return false;
		AcquireTrackerSlotReference (m_TrackerSlots, trackerID);
		return true;
	}

	bool TorrentsTunnel::ReleaseTrackerSlot (size_t trackerID)
	{
		std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
		const auto outcome = ReleaseTrackerSlotReference (m_TrackerSlots, trackerID);
		if (outcome == TrackerSlotRelease::Invalid) return false;
		if (outcome == TrackerSlotRelease::Freed && trackerID < m_Trackers.size ())
		{
			// Free slot: keep the index (it is never renumbered) but drop the
			// announce URL so no membership, snapshot or retry can match it. The
			// datagram connection state is reset with it.
			// clear() keeps release allocation-free during admission unwind;
			// URL has copy assignment but no move-assignment contract.
			auto & tracker = m_Trackers[trackerID];
			auto & url = std::get<0> (tracker);
			url.schema.clear ();
			url.user.clear ();
			url.pass.clear ();
			url.host.clear ();
			url.path.clear ();
			url.query.clear ();
			url.frag.clear ();
			url.port = 0;
			url.hasquery = false;
			url.ipv6 = false;
			std::get<1> (tracker) = false;
			std::get<2> (tracker) = 0;
			std::get<3> (tracker) = 0;
			std::get<4> (tracker) = 0;
			std::get<5> (tracker) = 0;
		}
		return true;
	}

	std::optional<size_t> TorrentsTunnel::ResolveTrackerSlot (std::string_view announce, bool isCommon, bool create)
	{
		std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
		return ResolveTrackerSlotLocked (announce, isCommon, create, m_Trackers, m_TrackerSlots);
	}

	std::optional<size_t> TorrentsTunnel::ResolveTrackerSlotLocked (std::string_view announce, bool isCommon,
		bool create, std::vector<TrackerInfo> & trackers, TrackerSlots & slots)
	{
		if (announce.empty ()
			|| std::any_of (announce.begin (), announce.end (), [] (unsigned char c) { return c <= 32 || c == 127; }))
			return std::nullopt;
		if (announce.size () > MAX_TRACKER_ANNOUNCE_LENGTH)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Ignoring over-long tracker announce");
			return std::nullopt;
		}
		i2p::http::URL reqURL (announce);
		if (!IsI2PTrackerURL (reqURL))
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Non-I2P address ", reqURL.host, " in tracker announce");
			return std::nullopt;
		}
		const auto normalized = reqURL.to_string ();
		std::optional<size_t> existing;
		for (size_t i = 0; i < trackers.size (); i++)
		{
			if (!IsTrackerSlotLive (slots, i)) continue;
			// Paths and schemes identify distinct tracker endpoints even on the
			// same I2P destination; do not merge private announce URLs.
			if (std::get<0> (trackers[i]).to_string () == normalized)
			{
				existing = i;
				break;
			}
		}
		if (!create) return existing;
		const auto admission = AdmitTrackerSlot (slots, existing);
		if (!admission.trackerID)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Ignoring tracker above the limit ", MAX_NUM_TRACKERS);
			return std::nullopt;
		}
		const size_t index = *admission.trackerID;
		if (!admission.existing)
		{
			const uint64_t generation = m_NextTrackerGeneration++;
			if (!generation) return std::nullopt;
			// A released slot is re-initialised here: no connection id, no
			// expiration and no from_port survive from the previous announce
			// URL.
			if (index < trackers.size ())
			{
				trackers[index] = TrackerInfo { reqURL, isCommon, 0, 0, 0, 0 };
				slots[index] = TrackerSlotState { 0, isCommon, generation };
			}
			else
			{
				trackers.emplace_back (TrackerInfo { reqURL, isCommon, 0, 0, 0, 0 });
				// Keep the parallel registries equal if slot allocation fails.
				auto rollback = i2p::modern::ScopeExit ([&trackers] { trackers.pop_back (); });
				if (m_TrackerAppendCheckpointForTesting) m_TrackerAppendCheckpointForTesting ();
				slots.emplace_back (TrackerSlotState { 0, isCommon, generation });
				rollback.dismiss ();
			}
		}
		return index;
	}

	void TorrentsTunnel::TrackerRequestSent (const boost::beast::error_code & ecode, size_t,
		std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
		std::shared_ptr<boost::beast::http::request<boost::beast::http::string_body>>, const TrackerRequestKey & key,
		uint64_t authority)
	{
		const size_t trackerID = key.trackerID;
		// A completion that arrives after the deadline (or after a
		// stop/cancel) retired the request must not add a second step to the
		// failure ladder.
		const bool wasInFlight = m_TrackerRequests.Find (key, authority);
		if (!wasInFlight)
		{
			httpStream->GetStream ()->AsyncClose ();
			return;
		}
		if (ecode)
		{
			ReleaseTrackerRequest (key, authority);
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " request failed: ", ecode.message ());
			if (!torrent->IsStopped () && IsTorrentTracker (trackerID, *torrent))
				NoteTrackerFailure (torrent, trackerID, "request failed");
			httpStream->GetStream ()->AsyncClose ();
		}
		else
		{
			// The request stays admitted until the response read completes. The
			// phase deadline is bounded by a parser body limit, so a hostile
			// tracker cannot make the client buffer an unbounded document.
			auto buf = std::make_shared<TrackerHttpReadBuffer> ();
			auto parser = std::make_shared<TrackerResponseParser> ();
			parser->body_limit (MAX_TRACKER_RESPONSE_BODY);
			ReadTrackerResponse (key, authority, httpStream, torrent, parser, buf);
		}
	}

	void TorrentsTunnel::ReadTrackerResponse (const TrackerRequestKey & key, uint64_t authority,
		std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
		std::shared_ptr<TrackerResponseParser> parser, std::shared_ptr<TrackerHttpReadBuffer> buf)
	{
		std::weak_ptr<i2p::client::I2PService> weakSelf = weak_from_this ();
		httpStream->async_read_some (boost::asio::buffer (buf->bytes),
			[weakSelf, httpStream, torrent, buf, parser, key, authority] (
				const boost::system::error_code & ecode, size_t bytesRead)
			{
				auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
				if (!self) return;
				self->HandleTrackerResponseRead (ecode, bytesRead, httpStream, torrent, parser, buf, key, authority);
			});
	}

	void TorrentsTunnel::HandleTrackerResponseRead (const boost::system::error_code & ecode, size_t bytesRead,
		std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
		std::shared_ptr<TrackerResponseParser> parser, std::shared_ptr<TrackerHttpReadBuffer> buf,
		const TrackerRequestKey & key, uint64_t authority)
	{
		const size_t trackerID = key.trackerID;
		auto * state = m_TrackerRequests.Find (key, authority);
		if (!state)
		{
			httpStream->GetStream ()->AsyncClose ();
			return;
		}
		if (ecode)
		{
			if (ecode == boost::asio::error::eof)
			{
				boost::system::error_code parserError;
				parser->put_eof (parserError);
				if (!parserError && parser->is_done ())
				{
					FinishTrackerResponse (key, authority, httpStream, torrent, *parser, true);
					return;
				}
			}
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " response rejected: ", ecode.message ());
			FinishTrackerResponse (key, authority, httpStream, torrent, *parser, false);
			return;
		}
		if (!bytesRead || bytesRead > buf->bytes.size ())
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " response rejected: empty read");
			FinishTrackerResponse (key, authority, httpStream, torrent, *parser, false);
			return;
		}
		buf->pending.append (reinterpret_cast<const char *> (buf->bytes.data ()), bytesRead);
		if (buf->pending.size () > TRACKER_HTTP_READ_BUFFER_SIZE * 2)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " response rejected: oversized header");
			FinishTrackerResponse (key, authority, httpStream, torrent, *parser, false);
			return;
		}
		boost::system::error_code parserError;
		size_t consumed = 0;
		do
		{
			consumed = parser->put (boost::asio::buffer (buf->pending), parserError);
			buf->pending.erase (0, consumed);
			if (parserError == boost::beast::http::error::need_more) break;
			if (parserError)
			{
				LogPrint (
					eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " response rejected: ", parserError.message ());
				FinishTrackerResponse (key, authority, httpStream, torrent, *parser, false);
				return;
			}
			if (parser->is_done () || !consumed) break;
		} while (!buf->pending.empty ());
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (state->phase == TrackerHttpPhase::Connect && parser->is_header_done ())
			state->phase = TrackerHttpPhase::Body;
		state->lastActivity = now;
		if (parser->is_done ())
		{
			FinishTrackerResponse (key, authority, httpStream, torrent, *parser, true);
			return;
		}
		ReadTrackerResponse (
			key, authority, std::move (httpStream), std::move (torrent), std::move (parser), std::move (buf));
	}

	void TorrentsTunnel::FinishTrackerResponse (const TrackerRequestKey & key, uint64_t authority,
		const std::shared_ptr<i2p::client::BoostAsyncStream> & httpStream, const std::shared_ptr<Torrent> & torrent,
		const TrackerResponseParser & parser, bool accepted)
	{
		const size_t trackerID = key.trackerID;
		// Retire only this admission, including its deadline. A stale
		// successful body must not update a replacement admission.
		const bool wasInFlight = m_TrackerRequests.Find (key, authority);
		ReleaseTrackerRequest (key, authority);
		httpStream->GetStream ()->AsyncClose ();
		if (!wasInFlight) return;
		if (!accepted)
		{
			if (torrent && !torrent->IsStopped () && IsTorrentTracker (trackerID, *torrent))
				NoteTrackerFailure (torrent, trackerID, "response rejected");
			return;
		}
		if (!torrent || torrent->IsStopped () || !IsTorrentTracker (trackerID, *torrent)) return;
		const auto & res = parser.get ();
		if (res.result () == boost::beast::http::status::ok)
		{
			torrent->ParseTrackerResponse (trackerID, res.body ());
			if (torrent->GetTrackerError (trackerID).empty ())
			{
				// Only a fully validated, non-failure public response yields
				// committed tracker peers for local DHT propagation.
				NoteTrackerSuccess (torrent, trackerID);
				AdmitTrackerPeersToDHT (torrent, trackerID);
			}
			else
				NoteTrackerPolicyFailure (torrent, trackerID);
			ConnectToPeers (torrent, trackerID);
		}
		else
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", trackerID, " response code ", res.result_int ());
			NoteTrackerFailure (torrent, trackerID, "HTTP error");
		}
	}

	bool TorrentsTunnel::AcquireTrackerRequest (const TrackerRequestKey & key, const std::shared_ptr<Torrent> & torrent)
	{
		if (!PinTrackerSlot (key.trackerID)) return false;
		auto unpin = i2p::modern::ScopeExit ([&] { ReleaseTrackerSlot (key.trackerID); });
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		const auto admission = m_TrackerRequests.TryAcquire (
			key, TrackerRequestState { nullptr, { }, torrent, now, now, TrackerHttpPhase::Connect, false });
		if (admission != TrackerInflightRegistry<TrackerRequestState>::Admission::Accepted) return false;
		unpin.dismiss ();
		const auto authority = m_TrackerRequests.Authority (key);
		auto rollback = i2p::modern::ScopeExit ([&] { ReleaseTrackerRequest (key, authority); });
		ScheduleTrackerRequestDeadline (key, authority);
		rollback.dismiss ();
		return true;
	}

	void TorrentsTunnel::ReleaseTrackerRequest (const TrackerRequestKey & key, uint64_t authority)
	{
		// Cancellation may race an already successful timer completion.
		// Authority also rejects that completion after key reuse.
		if (m_TrackerRequests.Release (key, authority)) ReleaseTrackerSlot (key.trackerID);
	}

	void TorrentsTunnel::CancelTrackerRequests (const Torrent::InfoHash & infoHash)
	{
		// Close every matching stream before dropping the entries: an erased
		// entry also erases its deadline, and a stream left open would never
		// be bounded again. Late callbacks carry the retired authority and
		// cannot release or update a replacement request with the same key.
		std::vector<std::shared_ptr<i2p::stream::Stream>> streams;
		m_TrackerRequests.ForEachTorrent (infoHash,
			[&streams] (const TrackerRequestKey &, TrackerRequestState & state)
			{
				if (auto stream = state.stream.lock ()) streams.push_back (std::move (stream));
			});
		const auto released = m_TrackerRequests.ReleaseTorrent (infoHash);
		for (const auto & key : released) ReleaseTrackerSlot (key.trackerID);
		for (auto it = m_DatagramTrackerTransactions.begin (); it != m_DatagramTrackerTransactions.end ();)
		{
			if (it->second.connect)
			{
				const auto matchesHash = [&infoHash] (const std::weak_ptr<Torrent> & weak)
				{
					auto owner = weak.lock ();
					return owner && owner->GetInfoHash () == infoHash;
				};
				std::erase_if (it->second.pending,
					[&infoHash] (const auto & queued)
					{
						auto owner = queued.first.lock ();
						return !owner || owner->GetInfoHash () == infoHash;
					});
				if (!matchesHash (it->second.torrent))
				{
					++it;
					continue;
				}
				if (!it->second.pending.empty ())
				{
					// Keep the shared handshake for another torrent's event.
					const auto promoted = it->second.pending.front ();
					it->second.pending.erase (it->second.pending.begin ());
					it->second.torrent = promoted.first;
					it->second.event = promoted.second;
					++it;
					continue;
				}
				const auto trackerID = it->second.trackerID;
				const auto generation = it->second.trackerGeneration;
				it = RetireDatagramRequest (it);
				if (IsDatagramTrackerGeneration (trackerID, generation)) ClearDatagramTrackerConnection (trackerID);
				continue;
			}
			auto owner = it->second.torrent.lock ();
			if (!owner || owner->GetInfoHash () == infoHash)
				it = RetireDatagramRequest (it);
			else
				++it;
		}
		for (const auto & stream : streams) stream->AsyncClose ();
		if (!released.empty ())
			LogPrint (eLogDebug, "TorrentsTunnel: Cancelled ", released.size (), " in-flight tracker request(s)");
	}

	void TorrentsTunnel::CancelAllTrackerRequests ()
	{
		std::vector<std::shared_ptr<i2p::stream::Stream>> streams;
		m_TrackerRequests.ForEach (
			[&streams] (const TrackerRequestKey &, TrackerRequestState & state)
			{
				if (auto stream = state.stream.lock ()) streams.push_back (std::move (stream));
			});
		for (const auto & key : m_TrackerRequests.ReleaseAll ()) ReleaseTrackerSlot (key.trackerID);
		while (!m_DatagramTrackerTransactions.empty ())
		{
			const auto trackerID = m_DatagramTrackerTransactions.begin ()->second.trackerID;
			const auto generation = m_DatagramTrackerTransactions.begin ()->second.trackerGeneration;
			RetireDatagramRequest (m_DatagramTrackerTransactions.begin ());
			if (IsDatagramTrackerGeneration (trackerID, generation)) ClearDatagramTrackerConnection (trackerID);
		}
		// Shutdown also retires a previously established common-tracker
		// connection id; a later run starts from a fresh handshake.
		for (size_t i = 0; i < m_Trackers.size (); ++i) ClearDatagramTrackerConnection (i);
		for (const auto & stream : streams) stream->AsyncClose ();
	}

	void TorrentsTunnel::ScheduleTrackerRequestDeadline (const TrackerRequestKey & key, uint64_t authority)
	{
		auto * state = m_TrackerRequests.Find (key, authority);
		if (!state) return;
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TrackerTimer);
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		const auto remaining
			= TrackerHttpRemainingWaitMs (state->phase, state->fastStopped, state->started, state->lastActivity, now);
		if (state->deadline) state->deadline->cancel ();
		auto deadline = std::make_shared<boost::asio::steady_timer> (GetService ());
		deadline->expires_after (std::chrono::milliseconds (std::max<uint64_t> (remaining, 1)));
		state->deadline = deadline;
		std::weak_ptr<i2p::client::I2PService> weakSelf = weak_from_this ();
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::TrackerWait);
		deadline->async_wait (
			[weakSelf, key, authority] (const boost::system::error_code & ecode)
			{
				// A canceled wait does nothing. An already successful completion
				// still carries its admission authority checked after retirement.
				if (ecode) return;
				auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
				if (self) self->HandleTrackerRequestTimeout (key, authority);
			});
	}

	void TorrentsTunnel::MarkTrackerRequestFastStopped (const TrackerRequestKey & key, uint64_t authority)
	{
		auto * state = m_TrackerRequests.Find (key, authority);
		if (!state || state->fastStopped) return;
		state->fastStopped = true;
		if (state->phase == TrackerHttpPhase::Connect) ScheduleTrackerRequestDeadline (key, authority);
	}

	void TorrentsTunnel::HandleTrackerRequestTimeout (const TrackerRequestKey & key, uint64_t authority)
	{
		auto * state = m_TrackerRequests.Find (key, authority);
		if (!state) return;
		// A request whose torrent stopped or no longer owns the slot is
		// stale: retire it without reporting a tracker failure instead of
		// rearming its timer forever.
		auto torrent = state->torrent.lock ();
		auto stream = state->stream.lock ();
		if (!torrent || torrent->IsStopped () || torrent->IsRemoved () || !IsTorrentTracker (key.trackerID, *torrent))
		{
			[[maybe_unused]] auto keepAlive = state->deadline;
			ReleaseTrackerRequest (key, authority);
			if (stream) stream->AsyncClose ();
			return;
		}
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		const auto remaining
			= TrackerHttpRemainingWaitMs (state->phase, state->fastStopped, state->started, state->lastActivity, now);
		if (remaining)
		{
			// The header/body phase is still within its inactivity budget;
			// rearm the same admission rather than treating an intermediate
			// wakeup as a failure.
			auto deadline = state->deadline;
			if (!deadline) return;
			deadline->expires_after (std::chrono::milliseconds (remaining));
			std::weak_ptr<i2p::client::I2PService> weakSelf = weak_from_this ();
			deadline->async_wait (
				[weakSelf, key, authority] (const boost::system::error_code & ecode)
				{
					if (ecode) return;
					auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
					if (self) self->HandleTrackerRequestTimeout (key, authority);
				});
			return;
		}
		// The timer that is dispatching this handler is owned by the entry;
		// keep it alive across the erase below.
		[[maybe_unused]] auto keepAlive = state->deadline;
		const auto phase = state->phase;
		const bool fastStopped = state->fastStopped;
		ReleaseTrackerRequest (key, authority);
		if (phase == TrackerHttpPhase::Body)
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", key.trackerID, " response body timed out after ",
				TRACKER_HTTP_INACTIVITY_TIMEOUT, " seconds of inactivity");
		else
			LogPrint (eLogWarning, "TorrentsTunnel: Tracker ", key.trackerID, " connect/header timed out after ",
				TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase::Connect, fastStopped), " seconds");
		if (torrent && !torrent->IsStopped () && IsTorrentTracker (key.trackerID, *torrent))
			NoteTrackerFailure (torrent, key.trackerID, "No response");
		if (stream) stream->AsyncClose ();
	}

	void TorrentsTunnel::ConnectToPeer (
		std::shared_ptr<Torrent> torrent, const i2p::data::IdentHash & peer, PeerConnectionOrigin origin)
	{
		if (!torrent || torrent->IsStopped () || torrent->IsConnectedToPeer (peer)
			|| (torrent->IsPrivate () && origin != ePeerConnectionOriginTracker))
			return;
		if (torrent->IsComplete () && !NeedsCommentDiscovery (torrent, i2p::util::GetMonotonicSeconds ())) return;
		if (!CanDial (*torrent))
		{
			ComponentEvent (DiagnosticComponent::Torrent, eLogDebug,
				"TorrentsTunnel: Peer dial limit reached; deferring connection");
			return;
		}
		LogPrint (eLogDebug, "TorrentsTunnel: Connecting to peer ", peer.ToBase32 () + ".b32.i2p");
		if (peer == GetLocalDestination ()->GetIdentHash ())
		{
			ComponentEvent (DiagnosticComponent::Torrent, eLogInfo, "TorrentsTunnel: Can't connect to self");
			return;
		}
		if (WakePool ()) DispatchPeerDial (std::move (torrent), peer, origin);
	}

	void TorrentsTunnel::RetireUnsubmittedDial (const PeerDialReservation & reservation)
	{
		std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
		if (!reservation.generation || m_PeerDialGeneration != reservation.generation) return;
		std::lock_guard<std::mutex> admission (reservation.generation->mutex);
		auto torrent = reservation.torrent.lock ();
		if (!torrent) return;
		auto pending = m_PendingDials.find (reservation.dial);
		if (pending != m_PendingDials.end () && pending->second.torrent.lock () == torrent)
			m_PendingDials.erase (pending);
	}

	void TorrentsTunnel::DispatchPeerDial (
		std::shared_ptr<Torrent> torrent, const i2p::data::IdentHash & peer, PeerConnectionOrigin origin)
	{
		PeerDialReservation reservation;
		auto complete = CreatePeerDialCompletion (torrent, peer, origin, &reservation);
		if (!complete) return;
		// Callable construction is only the first admission transaction.
		// Address allocation and synchronous dispatch can still throw. Do
		// not execute a user completion while unwinding those operations.
		auto rollback = i2p::modern::ScopeExit ([&] { RetireUnsubmittedDial (reservation); });
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::PeerDialAddress);
		auto address = std::make_shared<i2p::client::Address> (peer);
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::PeerDialDispatch);
		CreateStream (std::move (complete), std::move (address), TORRENT_PORT);
		// Accepted asynchronous work remains bounded by the existing dial
		// expiry; returning from dispatch is not completion evidence.
		rollback.dismiss ();
	}

	void TorrentsTunnel::StartPeerDials ()
	{
		std::lock_guard<std::mutex> publication (m_InboundAcceptMutex);
		if (m_PeerDialGeneration)
		{
			std::lock_guard<std::mutex> admission (m_PeerDialGeneration->mutex);
			m_PeerDialGeneration->active = false;
		}
		m_PeerDialGeneration = std::make_shared<InboundAcceptGeneration> ();
	}

	i2p::client::StreamRequestComplete TorrentsTunnel::CreatePeerDialCompletion (std::shared_ptr<Torrent> torrent,
		const i2p::data::IdentHash & peer, PeerConnectionOrigin origin, PeerDialReservation * reservation)
	{
		std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		std::shared_ptr<InboundAcceptGeneration> generation;
		std::lock_guard<std::mutex> dialPublication (m_InboundAcceptMutex);
		generation = m_PeerDialGeneration;
		if (!generation || owner.expired ()) return { };
		std::lock_guard<std::mutex> dialAdmission (generation->mutex);
		if (!generation->active || m_InboundAcceptStopped || m_Stopping || !torrent || !m_NextDialID
			|| !CanDial (*torrent))
			return { };
		const uint64_t now = i2p::util::GetMonotonicSeconds ();
		const uint64_t dial = m_NextDialID++;
		auto [position, inserted] = m_PendingDials.emplace (dial, PendingDial { torrent, now, peer });
		if (!inserted) return { };
		// Keep admission locked through callable allocation. Rollback erases
		// only this exact reservation without allocating or re-locking. The
		// attempt timestamp remains charged when construction fails.
		auto rollback = i2p::modern::ScopeExit ([&] { m_PendingDials.erase (position); });
		torrent->MarkPeerCandidateAttempt (peer, now);
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::PeerDialCompletion);
		i2p::client::StreamRequestComplete complete
			= [owner, generation, torrent, peer, origin, dial] (std::shared_ptr<i2p::stream::Stream> stream)
		{
			auto self = owner.lock ();
			if (!self)
			{
				if (stream) stream->AsyncClose ();
				return;
			}
			// Stop revokes through this gate before clearing handlers. Connect
			// posts IO and does not synchronously enter tunnel lifecycle calls.
			std::unique_lock<std::mutex> admission (generation->mutex);
			if (!generation->active || self->m_Stopping)
			{
				admission.unlock ();
				if (stream) stream->AsyncClose ();
				return;
			}
			auto pending = self->m_PendingDials.find (dial);
			if (pending == self->m_PendingDials.end () || pending->second.torrent.lock () != torrent)
			{
				admission.unlock ();
				if (stream) stream->AsyncClose ();
				return;
			}
			self->FinishDial (dial);
			if (stream && !torrent->IsStopped () && !torrent->IsRemoved ()
				&& self->FindTorrent (torrent->GetInfoHash ()) == torrent
				&& (!torrent->IsPrivate () || origin == ePeerConnectionOriginTracker))
			{
				torrent->MarkPeerCandidateConnected (peer);
				auto connection = std::make_shared<PeerConnection> (self, stream, torrent, origin);
				self->ConfigurePeerLayeredLimits (*connection);
				if (!self->AddHandler (connection))
				{
					admission.unlock ();
					connection->Terminate ();
					if (!torrent->IsStopped () && !torrent->IsRemoved ())
						torrent->MarkPeerCandidateFailed (peer, i2p::util::GetMonotonicSeconds ());
					return;
				}
				connection->Connect ();
			}
			else
			{
				if (stream) stream->AsyncClose ();
				if (!torrent->IsStopped () && !torrent->IsRemoved ())
					torrent->MarkPeerCandidateFailed (peer, i2p::util::GetMonotonicSeconds ());
			}
		};
		if (reservation) *reservation = PeerDialReservation { generation, torrent, dial };
		rollback.dismiss ();
		return complete;
	}

	size_t TorrentsTunnel::ConnectToPeers (std::shared_ptr<Torrent> torrent)
	{
		if (!torrent || torrent->IsStopped ()) return 0;
		if (torrent->IsComplete () && !NeedsCommentDiscovery (torrent, i2p::util::GetMonotonicSeconds ())) return 0;
		if (torrent->IsPrivate ())
		{
			size_t count = 0;
			for (size_t i = 0; i < m_Trackers.size (); ++i)
				if (IsTorrentTracker (i, *torrent)) count += ConnectToPeers (torrent, i);
			return count;
		}
		auto peersToConnect = torrent->GetNonConnectedPeers (); // from trackers
		if (!peersToConnect.empty ())
		{
			for (const auto & it : peersToConnect) ConnectToPeer (torrent, it, ePeerConnectionOriginTracker);
		}
		return peersToConnect.size ();
	}

	size_t TorrentsTunnel::ConnectToPeers (std::shared_ptr<Torrent> torrent, size_t trackerID)
	{
		if (!torrent || torrent->IsStopped () || !IsTorrentTracker (trackerID, *torrent)) return 0;
		if (torrent->IsComplete () && !NeedsCommentDiscovery (torrent, i2p::util::GetMonotonicSeconds ())) return 0;
		auto peersToConnect = torrent->GetNonConnectedPeers (trackerID);
		if (!peersToConnect.empty ())
		{
			for (const auto & it : peersToConnect) ConnectToPeer (torrent, it, ePeerConnectionOriginTracker);
		}
		return peersToConnect.size ();
	}

	void TorrentsTunnel::ConnectToNewPeers (std::shared_ptr<Torrent> torrent,
		std::unordered_set<i2p::data::IdentHash> & newPeers, PeerConnectionOrigin origin)
	{
		if (!torrent || torrent->IsStopped () || torrent->IsPrivate ()) return;
		const uint64_t now = i2p::util::GetMonotonicSeconds ();
		if (torrent->IsComplete () && !NeedsCommentDiscovery (torrent, now)) return;
		if (newPeers.empty ()) return;
		if (!torrent->AdmitPeerCandidates (origin, newPeers.size (), now)) return;
		for (const auto & peer : newPeers) torrent->AddPeerCandidate (peer, origin, now);
		DrainPeerCandidates (torrent, now);
	}

	void TorrentsTunnel::DrainPeerCandidates (std::shared_ptr<Torrent> torrent, uint64_t now)
	{
		if (!torrent || torrent->IsStopped () || torrent->IsPrivate ()) return;
		if (torrent->IsComplete () && !NeedsCommentDiscovery (torrent, now)) return;
		// The table returns candidates whose per-origin TTL and retry backoff
		// allow another attempt. ConnectToPeer re-checks the torrent/private
		// state and the per-torrent dial budget.
		for (const auto & peer :
			torrent->GetPeerCandidatesToConnect (now, std::min (PeerRoom (*torrent), MAX_TOTAL_DIALS)))
			ConnectToPeer (torrent, peer, torrent->GetPeerCandidateOrigin (peer));
	}

	TorrentsTunnel::TimerCallback TorrentsTunnel::MakeTimerCallback (TimerSlot slot, TimerAction action)
	{
		const auto index = static_cast<size_t> (slot);
		const auto wait = ++m_TimerWaits[index];
		const auto generation = m_TransferGeneration.load ();
		const std::weak_ptr<TorrentsTunnel> owner
			= std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		return [owner, index, wait, generation, action = std::move (action)] (const boost::system::error_code & ec)
		{
			auto self = owner.lock ();
			if (!self) return;
			if (self->m_Stopping.load (std::memory_order_acquire)
				|| generation != self->m_TransferGeneration.load (std::memory_order_acquire)
				|| self->m_TimerWaits[index] != wait)
				return;
			self->m_TimerWaits[index] = 0;
			if (ec) return;
			action (*self, ec);
		};
	}

	void TorrentsTunnel::ScheduleTimer (
		boost::asio::steady_timer & timer, std::chrono::milliseconds delay, TimerSlot slot, TimerAction action)
	{
		if (m_Stopping.load (std::memory_order_acquire)) return;
		timer.expires_after (delay);
		timer.async_wait (MakeTimerCallback (slot, std::move (action)));
	}

	void TorrentsTunnel::ScheduleTrackerRequestsCheck ()
	{
		ScheduleTimer (m_TrackerRequestsCheckTimer, std::chrono::milliseconds (TRACKER_REQUESTS_CHECK_TIMEOUT),
			TimerSlot::TrackerCheck, [] (TorrentsTunnel & owner, const boost::system::error_code & ec)
			{ owner.HandleTrackerRequestsCheckTimer (ec); });
	}

	void TorrentsTunnel::ProcessTrackerRequestsForTorrent (
		const std::shared_ptr<Torrent> & torrent, uint64_t ts, uint64_t nowEpoch)
	{
		if (!torrent) return;
		const auto rng = [&] () -> uint32_t
		{
			auto destination = GetLocalDestination ();
			return destination ? destination->GetRng () () : 0;
		};
		size_t torrentCount = 0;
		{
			std::lock_guard<std::mutex> lock (m_TorrentsMutex);
			torrentCount = m_Torrents.size ();
		}
		const auto processSlot = [&] (size_t i)
		{
			// Pending catalog writes and requests may keep a slot live
			// without granting swarm membership.
			if (!IsTorrentTracker (i, *torrent)) return;
			if (!torrent->GetNextTrackerRequestTime (i))
			{
				auto initialInterval = TrackerInitialRequestVariance (rng (), torrentCount);
				if (initialInterval <= TRACKER_REQUESTS_CHECK_TIMEOUT) initialInterval = 0; // request immeditely
				torrent->SetNextTrackerRequestTime (i, ts + initialInterval);
			}
			if (ts >= torrent->GetNextTrackerRequestTime (i))
			{
				const auto last = torrent->GetLastTrackerUpdateTime (i);
				if (last && nowEpoch > last + 2 * torrent->GetInterval (i) / 1000
					&& torrent->GetTrackerError (i).empty ())
					NoteTrackerFailure (torrent, i, "No response");
				// Until the tracker has accepted one response, every retry
				// still carries event=started (like Java TrackerClient's
				// TCTracker.started flag). A failed first dial must not turn
				// the first delivered announce into a plain retry.
				const auto event = last ? eTrackerAnnounceEventNone : eTrackerAnnounceEventStarted;
				if (RequestTracker (i, torrent, event))
				{
					// Dispatching a request is not a success. While the
					// tracker is still failing, the bounded retry ladder
					// (already applied by ReportTrackerFailure) owns the next
					// attempt; copying the advertised 15-minute interval over
					// it would silence the retry for the whole floor.
					torrent->SetNextTrackerRequestTime (i,
						NextTrackerDispatchTime (ts, !torrent->GetTrackerError (i).empty (),
							torrent->GetNextTrackerRequestTime (i), torrent->GetInterval (i),
							torrent->GetMinInterval (i), rng () % TRACKER_REQUESTS_INTERVAL_VARIANCE));
				}
			}
		};
		if (m_TrackerPolicyMode == TrackerPolicyMode::Ordered && !torrent->IsPrivate ())
		{
			EnsureOrderedTrackerPolicy (torrent);
			auto it = m_TrackerPolicies.find (torrent->GetInfoHash ());
			if (it == m_TrackerPolicies.end ()) return;
			it->second.policy.AdvanceIfExhausted ();
			if (it->second.policy.Exhausted ()) return;
			// Ordered mode suppresses every lower tier while the active
			// tier is healthy or has untried trackers. The snapshot is
			// copied because failure callbacks may advance the policy.
			const auto active = it->second.policy.ActiveSlots ();
			for (const auto i : active) processSlot (i);
			return;
		}
		for (size_t i = 0; i < m_Trackers.size (); i++) processSlot (i);
	}

	void TorrentsTunnel::HandleTrackerRequestsCheckTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetMonotonicMilliseconds ();
			ExpireDatagramRequests (ts);
			// Take a snapshot: RPC removal commands mutate the session map from
			// their own thread. Iterating m_Torrents directly can invalidate the
			// iterator and dereference a freed torrent.
			const auto nowEpoch = i2p::util::GetSecondsSinceEpoch ();
			for (auto torrent : GetTorrents ())
			{
				torrent->ExpireTrackerPeers (nowEpoch);
				// A torrent with a metadata or filesystem error has no valid
				// storage contract; do not advertise it as a live peer.
				if (CanDiscoverTorrent (torrent))
				{
					ProcessTrackerRequestsForTorrent (torrent, ts, nowEpoch);
					if (SupportsDHT () && !torrent->IsPrivate ())
					{
						uint64_t nextUpdateTime = torrent->GetNextDHTUpdateTime () * 1000;
						if (nextUpdateTime)
						{
							if (ts >= nextUpdateTime && (!m_DHT || torrent->IsPrivate () || WakePool ()))
							{
								if (m_DHT && !torrent->IsPrivate ()) m_DHT->GetPeersAndAnnounce (torrent);
								if (torrent->GetLastDHTAnnounceTime ())
									torrent->SetNextDHTUpdateTime (ts / 1000 + DHT_TORRENT_UPDATE_INTERVAL
										+ GetLocalDestination ()->GetRng () () % DHT_TORRENT_UPDATE_INTERVAL_VARIANCE);
								else
									torrent->SetNextDHTUpdateTime (ts / 1000 + DHT_TORRENT_INITIAL_UPDATE_INTERVAL
										+ GetLocalDestination ()->GetRng () ()
											% DHT_TORRENT_INITIAL_UPDATE_INTERVAL_VARIANCE);
							}
						}
						else
							torrent->SetNextDHTUpdateTime (ts / 1000 + DHT_TORRENT_INITIAL_UPDATE_INTERVAL
								+ GetLocalDestination ()->GetRng () () % DHT_TORRENT_INITIAL_UPDATE_INTERVAL_VARIANCE);
					}
				}
			}
			ScheduleTrackerRequestsCheck ();
		}
	}

	void TorrentsTunnel::ScheduleKeepAliveCheck ()
	{
		ScheduleTimer (m_KeepAliveCheckTimer, std::chrono::seconds (PEER_KEEP_ALIVE_CHECK_INTERVAL),
			TimerSlot::KeepAlive, [] (TorrentsTunnel & owner, const boost::system::error_code & ec)
			{ owner.HandleKeepAliveCheckTimer (ec); });
	}

	void TorrentsTunnel::HandleKeepAliveCheckTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetMonotonicSeconds ();
			IterateHandlers (
				[ts] (std::shared_ptr<i2p::client::I2PServiceHandler> handler)
				{
					if (handler) std::static_pointer_cast<PeerConnection> (handler)->CheckKeepAlive (ts);
				});
			ScheduleKeepAliveCheck ();
		}
	}

	void TorrentsTunnel::ScheduleReconnectCheck ()
	{
		m_ReconnectCheckTimer.cancel ();
		ScheduleTimer (m_ReconnectCheckTimer, std::chrono::seconds (RECONNECT_CHECK_INTERVAL), TimerSlot::Reconnect,
			[] (TorrentsTunnel & owner, const boost::system::error_code & ec)
			{ owner.HandleReconnectCheckTimer (ec); });
	}

	void TorrentsTunnel::HandleReconnectCheckTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetMonotonicSeconds ();
			for (auto torrent : GetTorrents ())
				if (ts > torrent->GetNextReconnectTime ())
				{
					if (!torrent->IsStopped () && (!torrent->IsComplete () || NeedsCommentDiscovery (torrent, ts)))
					{
						auto numPeers = ConnectToPeers (torrent);
						DrainPeerCandidates (torrent, ts);
						if (numPeers) LogPrint (eLogDebug, "TorrentsTunnel: Reconnecting to ", numPeers, " peers");
					}
					torrent->SetNextReconnectTime (
						ts + RECONNECT_INTERVAL + GetLocalDestination ()->GetRng () () % RECONNECT_INTERVAL_VARIANCE);
				}

			ScheduleReconnectCheck ();
		}
	}

	void TorrentsTunnel::RestoreLimits (const std::optional<std::string> & record)
	{
		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::StartupRestoreLimits);
		auto saved = TransferLimits::Decode (record.value_or (""));
		auto effective = saved.value_or (m_ConfiguredLimits);
		effective.maxFilesPerTorrent = m_ConfiguredLimits.maxFilesPerTorrent;
		const bool clamped = effective.Constrain (m_ConfiguredLimits);
		ApplyLimits (effective, saved.has_value (), clamped);
		m_LimitsConfigured = !saved;
		m_LimitsError = !saved && (!record || !record->empty ());
	}

	void TorrentsTunnel::ApplyLimits (TransferLimits limits, bool persisted, bool clamped)
	{
		limits.maxFilesPerTorrent = static_cast<uint32_t> (
			TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent));
		const auto torrents = GetTorrents ();
		const bool wasLimited
			= m_DownloadBudget.Limited () || m_UploadBudget.Limited () || m_ConfiguredLayeredLimits.Limited ();
		const bool limited = limits.downloadKiB || limits.uploadKiB || m_ConfiguredLayeredLimits.Limited ();
		if (limited != wasLimited) ScheduleTransfers (limited);
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		m_DownloadBudget.SetLimit (limits.downloadKiB, now);
		m_UploadBudget.SetLimit (limits.uploadKiB, now);
		m_TransferLimits = limits;
		m_PeerCeiling.store (std::clamp<size_t> (limits.peerCeiling, 1, MAX_PEERS_PER_TORRENT));
		m_LimitsPersisted = persisted;
		m_LimitsConfigured = false;
		m_LimitsError = false;
		m_LimitsClamped = clamped;
		m_LimitsRevision = NextPageRevision ();
		for (const auto & torrent : torrents) ApplyPeerLimit (*torrent);
	}

	void TorrentsTunnel::ScheduleTransfers (bool limited)
	{
		if (m_Stopping) return;
		// Service thread only. Register before retiring the old wait.
		// An already queued success must not start a second chain.
		const auto generation = m_TransferGeneration.load ();
		const auto wait = m_TransferWait + 1;
		const std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
		boost::asio::steady_timer replacement (GetService ());
		replacement.expires_after (std::chrono::milliseconds (limited ? 100 : 1000));
		replacement.async_wait (
			[owner, generation, wait, limited] (const boost::system::error_code & ec)
			{
				const auto self = owner.lock ();
				if (ec || !self || self->m_Stopping || generation != self->m_TransferGeneration.load ()
					|| wait != self->m_TransferWait)
					return;
				// Rearm before any fallible transfer submission.
				self->ScheduleTransfers (limited);
				self->RunTransfers ();
			});
		m_TransferTimer = std::move (replacement);
		m_TransferWait = wait;
	}

	void TorrentsTunnel::RunTransfers ()
	{
		if (m_LimitsWrite)
		{
			if (const auto outcome = m_LimitsWrite->load ())
			{
				if (outcome > 0)
					ApplyLimits (m_ProposedLimits, true, m_ProposedClamped);
				else
				{
					m_LimitsError = true;
					m_LimitsRevision = NextPageRevision ();
				}
				m_LimitsWrite.reset ();
			}
		}
		PublishTrackerEdit ();
		const auto sweep = i2p::util::GetMonotonicSeconds ();
		for (auto & list : m_OrderedLists)
			if (list.cursor && sweep - list.created >= 120) list = { };
		m_ProtocolBackoff.Expire (sweep);
		PumpRecovery (i2p::util::GetMonotonicSeconds ());
		PollInbox ();
		if (m_CatalogWrite)
		{
			if (const auto outcome = m_CatalogWrite->load ())
			{
				PublishCatalog (std::move (m_ReservedCatalog), outcome > 0);
				m_CatalogWrite.reset ();
			}
		}
		// Copy owners under the registry mutex. All stream operations
		// and final releases belong outside that critical section.
		std::array<std::shared_ptr<PeerConnection>, MAX_TOTAL_PEERS> peers;
		size_t count = 0;
		IterateHandlers (
			[&] (const auto & handler)
			{
				if (handler && count < peers.size ())
					peers[count++] = std::static_pointer_cast<PeerConnection> (handler);
			});
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		m_DownloadBudget.Refill (now);
		m_UploadBudget.Refill (now);
		m_ActiveUploadSlots = 0;

		std::array<TransferOrder::Candidate, MAX_TOTAL_PEERS> candidates { };
		const auto rows = std::span (candidates).first (count);
		std::array<bool, MAX_TOTAL_PEERS> live { };
		for (size_t i = 0; i < count; ++i)
		{
			auto & peer = *peers[i];
			const auto & torrent = peer.m_Torrent;
			if (!torrent) continue;
			peer.RefillLayeredBudgets (now);
			torrent->RefillLayeredBudgets (now);
			if (torrent->IsStopped () || torrent->IsRemoved () || !peer.IsEstablished () || peer.m_UploadClosing.load ()
				|| FindTorrent (torrent->GetInfoHash ()) != torrent)
				continue;
			live[i] = true;
			auto & row = rows[i];
			row.hash = torrent->GetInfoHash ();
			row.rate = torrent->IsComplete () ? 0 : peer.GetDownloadRate ();
			row.lastTurn = peer.m_LastSlotTurn;
			row.granted = !peer.IsRemoteChoked ();
			row.since = peer.m_SlotSince;
			row.eligible = peer.m_UploadNominated && peer.IsUploadSlotCandidate ()
				&& torrent->GetError () == eTorrentErrorNoError;
		}
		m_SlotOrder.SelectSlots (rows, m_TransferLimits.uploadSlots, now, m_TransferTurn);
		// Revoke across the whole tunnel before any new grant.
		for (size_t i = 0; i < count; ++i)
		{
			auto & peer = *peers[i];
			if (rows[i].granted || peer.IsRemoteChoked ()) continue;
			const bool nominated = peer.m_UploadNominated;
			peer.SetUploadAllowed (false);
			peer.m_UploadNominated = nominated;
		}
		for (size_t i = 0; i < count; ++i)
		{
			auto & peer = *peers[i];
			if (!rows[i].granted || !peer.m_UploadNominated) continue;
			peer.m_LastSlotTurn = rows[i].lastTurn;
			peer.m_SlotSince = rows[i].since;
			if (peer.IsRemoteChoked ())
			{
				peer.m_SessionGrant = true;
				auto reset = i2p::modern::ScopeExit ([&peer] { peer.m_SessionGrant = false; });
				peer.SetUploadAllowed (true);
			}
			if (peer.IsUploading ()) ++m_ActiveUploadSlots;
		}

		auto downloadReady = [&] (const PeerConnection & peer)
		{
			return peer.m_Torrent
				&& TorrentBudgetsReady (peer.m_Torrent->m_LayeredDownloadBudget, peer.m_LayeredDownloadBudget);
		};
		auto uploadReady = [&] (const PeerConnection & peer)
		{
			return peer.m_Torrent
				&& TorrentBudgetsReady (peer.m_Torrent->m_LayeredUploadBudget, peer.m_LayeredUploadBudget);
		};
		auto pump = [&] (TransferBudget & budget, TransferOrder & order, bool upload)
		{
			if (!budget.Ready ()) return;
			auto demand = [upload] (PeerConnection & peer) -> auto &
			{ return upload ? peer.m_UploadDemand : peer.m_DownloadDemand; };
			auto refresh = [&] ()
			{
				for (size_t i = 0; i < count; ++i)
				{
					auto & peer = *peers[i];
					auto & request = demand (peer);
					rows[i].lastTurn = request.lastTurn;
					// Downloads can recover a failed payload write. A
					// spent lower-layer budget yields to another peer or
					// torrent instead of waiting behind it.
					rows[i].eligible = live[i] && request.waiting
						&& (upload ? peer.IsUploading () : peer.IsDownloading ())
						&& (upload ? uploadReady (peer) : downloadReady (peer));
				}
			};
			refresh ();
			// A fully utilized peer budget must not starve
			// another torrent whose only source is HTTP.
			auto web = upload ? std::shared_ptr<Torrent> { } : NextWebTorrent ();
			TransferOrder::Candidate alternative { };
			if (web)
			{
				alternative.hash = web->GetInfoHash ();
				alternative.lastTurn = web->m_WebLastTurn;
				alternative.eligible = web->m_LayeredDownloadBudget.Ready ();
			}
			// Bound work even for tiny requests.
			for (size_t turn = 0; turn < MAX_TOTAL_PEERS && budget.Ready (); ++turn)
			{
				refresh ();
				if (web && alternative.eligible) alternative.eligible = web->m_LayeredDownloadBudget.Ready ();
				const auto next = order.Next (rows, false, web ? &alternative : nullptr);
				if (!next) break;
				if (*next == rows.size ())
				{
					alternative.eligible = false;
					web->m_WebLastTurn = ++m_TransferTurn;
					ScheduleWebBlock (web);
					continue;
				}
				auto & peer = *peers[*next];
				auto & request = demand (peer);
				request.waiting = false;
				request.admitted = true;
				auto reset = i2p::modern::ScopeExit ([&request] { request.admitted = false; });
				if (upload)
					peer.ProcessUploadRequests ();
				else
					peer.RequestNextBlocks ();
				rows[*next].eligible = request.waiting;
				rows[*next].lastTurn = request.lastTurn = ++m_TransferTurn;
			}
		};
		pump (m_DownloadBudget, m_DownloadOrder, false);
		pump (m_UploadBudget, m_UploadOrder, true);
	}

	void TorrentsTunnel::CancelWebBlock (bool failed)
	{
		auto job = std::exchange (m_WebBlock, nullptr);
		if (!job) return;
		auto & torrent = *job->torrent;
		torrent.m_WebActive = false;
		if (failed && job->sourceIndex < torrent.m_WebSources.size ())
			torrent.m_WebSources[job->sourceIndex].retry->store (i2p::util::GetMonotonicSeconds () + 300);
		const auto & lease = job->lease;
		torrent.GetPiece (static_cast<int> (lease.index)).ReleaseBlock (lease.offset, lease.epoch);
		if (job->reader) job->reader->Cancel ();
	}

	void TorrentsTunnel::MarkWebSourceUnusable (const std::shared_ptr<Torrent> & torrent, size_t index)
	{
		if (!torrent || index >= torrent->m_WebSources.size ()) return;
		torrent->m_WebSources[index].retry->store (WEB_SEED_PERMANENT_RETRY);
		if (torrent->IsPrivate () || torrent->IsRemoved () || !torrent->m_WebEnabled || torrent->m_WebSelection != index
			|| torrent->m_WebSources.size () < 2)
			return;
		for (size_t step = 1; step < torrent->m_WebSources.size (); ++step)
		{
			const size_t candidate = (index + step) % torrent->m_WebSources.size ();
			if (candidate == index) continue;
			if (torrent->m_WebSources[candidate].retry->load () == WEB_SEED_PERMANENT_RETRY) continue;
			if (!TorrentHttpResource::Parse (torrent->m_WebSources[candidate].url)) continue;
			torrent->m_WebSelection = candidate;
			torrent->m_WebActive = false;
			return;
		}
	}

	std::shared_ptr<Torrent> TorrentsTunnel::NextWebTorrent ()
	{
		if (m_WebBlock || m_WebQueue.empty () || m_Stopping || !m_DownloadBudget.Ready ()) return { };
		const auto now = i2p::util::GetMonotonicSeconds ();
		const auto nowMs = i2p::util::GetMonotonicMilliseconds ();
		if (now < m_WebNext) return { };
		// Leave an eligible candidate at the front until it gets
		// a turn, including across ticks with only one block.
		for (size_t n = 0; n < m_WebQueue.size (); ++n)
		{
			auto torrent = m_WebQueue.front ().lock ();
			if (torrent)
			{
				torrent->RefillLayeredBudgets (nowMs);
				if (torrent->m_LayeredDownloadBudget.Ready () && torrent->m_WebEnabled && !torrent->IsPrivate ()
					&& !torrent->IsComplete () && torrent->m_WebSelection < torrent->m_WebSources.size ()
					&& torrent->m_WebSources[torrent->m_WebSelection].retry->load () <= now
					&& !torrent->IsLocalVerificationRequested () && CanDiscoverTorrent (torrent))
					return torrent;
			}
			std::rotate (m_WebQueue.begin (), m_WebQueue.begin () + 1, m_WebQueue.end ());
		}
		return { };
	}

	void TorrentsTunnel::ScheduleWebBlock (const std::shared_ptr<Torrent> & torrent)
	{
		if (!torrent || NextWebTorrent () != torrent) return;
		const auto now = i2p::util::GetMonotonicSeconds ();
		m_WebNext = now + 1;
		std::rotate (m_WebQueue.begin (), m_WebQueue.begin () + 1, m_WebQueue.end ());
		auto source = TorrentHttpResource::Parse (torrent->GetWebSeed ());
		if (!source || !WakePool ()) return;
		for (uint8_t priority = 2; priority; --priority)
		{
			size_t visible = 0;
			for (size_t index = 0; index < torrent->GetNumPieces (); ++index)
			{
				if (torrent->GetPiecePriority (index) != priority) continue;
				auto & piece = torrent->GetPiece (static_cast<int> (index));
				if (piece.IsComplete ()) continue;
				if (torrent->m_InOrder && ++visible > 32) return;
				auto block = piece.AcquireBlockRequest ();
				if (!block) continue;
				auto release = i2p::modern::ScopeExit ([&] { piece.ReleaseBlock (block->offset, block->epoch); });
				auto job = std::make_shared<WebBlock> ();
				job->torrent = torrent;
				job->sourceIndex = torrent->m_WebSelection;
				job->lease = { static_cast<uint32_t> (index), static_cast<uint32_t> (block->offset),
					static_cast<uint32_t> (block->length), block->epoch };
				job->parts = PlanTorrentWebBlock (*torrent, *source, job->lease);
				if (job->parts.empty ())
				{
					torrent->m_WebSources[job->sourceIndex].retry->store (now + 300);
					return;
				}
				for (const auto & part : job->parts)
					if (!part.padding) job->networkBytes += part.range.length;
				// Web sources debit the session and torrent download
				// layers; there is no peer layer for an HTTP source.
				if (job->networkBytes
					&& !TryChargeTorrentBudgets (i2p::util::GetMonotonicMilliseconds (), job->networkBytes,
						m_DownloadBudget, torrent->m_LayeredDownloadBudget))
					return;
				m_WebBlock = job;
				release.dismiss ();
				torrent->m_WebActive = true;
				ReadWebPart ();
				return;
			}
		}
	}

	void TorrentsTunnel::ReadWebPart ()
	{
		auto job = m_WebBlock;
		try
		{
			auto & part = job->parts[job->next];
			// A plan has at most 16 parts and one block of bytes.
			// Keep local padding on the normal epoch and hash path.
			if (part.padding) return FinishWebPart (job, std::string (part.range.length, '\0'));
			auto reader = std::make_shared<TorrentHttpReader> (GetService ());
			job->reader = reader;
			std::weak_ptr<TorrentsTunnel> weak = std::static_pointer_cast<TorrentsTunnel> (shared_from_this ());
			reader->Start (
				*this, part.source,
				[weak, pending = std::weak_ptr<WebBlock> (job), operation = std::weak_ptr<TorrentHttpReader> (reader)] (
					std::string bytes)
				{
					auto self = weak.lock ();
					auto current = pending.lock ();
					auto completed = operation.lock ();
					if (!self || self->m_Stopping || !current || !completed || self->m_WebBlock != current
						|| current->reader != completed)
						return;
					try
					{
						if (bytes.empty () && completed->IsPermanentFailure ())
						{
							const auto sourceIndex = current->sourceIndex;
							auto torrent = current->torrent;
							self->CancelWebBlock (false);
							self->MarkWebSourceUnusable (torrent, sourceIndex);
							return;
						}
						self->FinishWebPart (current, std::move (bytes));
					}
					catch (...)
					{
						if (self->m_WebBlock == current) self->CancelWebBlock (true);
					}
				},
				part.range, job->deadline);
		}
		catch (...)
		{
			if (m_WebBlock == job) CancelWebBlock (true);
		}
	}

	void TorrentsTunnel::FinishWebPart (std::shared_ptr<WebBlock> job, std::string bytes)
	{
		if (!job || job != m_WebBlock) return;
		auto torrent = job->torrent;
		const auto & lease = job->lease;
		if (TorrentHttpReader::Clock::now () >= job->deadline || job->sourceIndex != torrent->m_WebSelection
			|| job->sourceIndex >= torrent->m_WebSources.size () || job->next >= job->parts.size ()
			|| bytes.size () != job->parts[job->next].range.length || !torrent->m_WebEnabled || torrent->IsPrivate ()
			|| !CanDiscoverTorrent (torrent) || !torrent->GetPiecePriority (lease.index)
			|| !torrent->CanAcceptPieceBlock (lease.index, lease.offset, lease.length))
			return CancelWebBlock (true);
		job->bytes += bytes;
		if (++job->next < job->parts.size ()) return ReadWebPart ();
		auto & piece = torrent->GetPiece (static_cast<int> (lease.index));
		bool shared = false;
		if (job->bytes.size () != lease.length
			|| !piece.BlockReceived (reinterpret_cast<const uint8_t *> (job->bytes.data ()), lease.length, lease.offset,
				lease.epoch, shared))
			return CancelWebBlock (true);
		m_WebBlock.reset ();
		torrent->m_WebActive = false;
		if (shared) torrent->CancelSiblingRequests (nullptr, lease);
		torrent->AddDownloaded (job->networkBytes);
		if (!piece.IsComplete () || piece.IsSaving ()) return;
		piece.SetIsSaving (true);
		auto rollback = i2p::modern::ScopeExit ([&] { torrent->InvalidatePiece (lease.index); });
		if (!piece.NeedsDiskHash () && !piece.VerifyHash ())
		{
			torrent->m_WebSources[job->sourceIndex].retry->store (i2p::util::GetMonotonicSeconds () + 300);
			return;
		}
		PeerConnection::SaveVerifiedPiece (std::static_pointer_cast<TorrentsTunnel> (shared_from_this ()), torrent,
			lease.index, torrent->m_WebSources[job->sourceIndex].retry);
		rollback.dismiss ();
	}

	bool TorrentsTunnel::WakePool ()
	{
		if (!m_IdleEnabled && !m_Waking) return true;
		using Demand = TorrentIdlePolicy::Demand;
		auto destination = GetLocalDestination ();
		auto pool = destination ? destination->GetTunnelPool () : nullptr;
		if (!pool) return false;
		m_IdlePolicy = { };
		m_Waking = m_Waking || pool->GetDemand () == Demand::Suspended;
		destination->SetExclusiveDemand (Demand::Active);
		// Expired paths are rebuilt by the normal tunnel manager.
		// Keep initial discovery pending until both directions exist.
		if (m_Waking && (!pool->HasInboundTunnels () || !pool->HasOutboundTunnels ())) return false;
		m_Waking = false;
		return true;
	}

	void TorrentsTunnel::UpdatePoolDemand (uint64_t now)
	{
		if (!m_IdleEnabled || m_Stopping) return;
		auto destination = GetLocalDestination ();
		if (!destination) return;
		auto streams = destination->GetStreamingDestination ();
		const bool busy = m_StartupRecoveryPending || m_Creation.pending || m_FetchReader || m_WebBlock
			|| !m_PendingDials.empty () || m_TrackerRequests.Size () || !m_DatagramTrackerTransactions.empty ()
			|| GetNumHandlers () || !streams || streams->GetNumStreams ();
		const bool running
			= std::ranges::any_of (GetTorrents (), [] (const auto & torrent) { return !torrent->IsStopped (); });
		const auto pool = destination->GetTunnelPool ();
		if (!pool) return;
		if (busy || (running && (m_Waking || pool->GetDemand () == TorrentIdlePolicy::Demand::Suspended)))
		{
			WakePool ();
			return;
		}
		const auto demand = m_IdlePolicy.Observe (now, m_IdleCapable && !m_DHT, false, running);
		if (!destination->SetExclusiveDemand (demand)) m_IdlePolicy = { };
	}

	void TorrentsTunnel::ScheduleStatusUpdate ()
	{
		m_TorrentsStatusUpdateTimer.cancel ();
		ScheduleTimer (m_TorrentsStatusUpdateTimer, std::chrono::seconds (TORRENTS_STATUS_UPDATE_CHECK_INTERVAL),
			TimerSlot::StatusUpdate, [] (TorrentsTunnel & owner, const boost::system::error_code & ec)
			{ owner.HandleTorrentsStatusUpdateTimer (ec); });
	}

	void TorrentsTunnel::HandleTorrentsStatusUpdateTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetMonotonicSeconds ();
			ExpireDials (ts);
			if (m_FetchExpiry && ts >= m_FetchExpiry) ClearFetch ();
			UpdatePoolDemand (ts);
			for (auto torrent : GetTorrents ())
			{
				torrent->ExpirePeerCandidates (ts);
				DrainPeerCandidates (torrent, ts);
				// Safety net: a verification pass that was never started (or
				// was interrupted by an add/remove cycle) must not stall
				// promotion forever. ScheduleLocalVerification() is a no-op
				// while a pass is already chained.
				if (!m_Stopping && torrent->IsLocalVerificationRequested ()) ScheduleLocalVerification (torrent);
				DiscoverAddedTorrent (torrent);
				if (auto state = m_AdminState.find (torrent->GetInfoHash ());
					state != m_AdminState.end () && state->second.announceOnWake && CanDiscoverTorrent (torrent))
				{
					RequestTorrentTrackers (torrent, eTrackerAnnounceEventStarted);
					if (m_DHT && !torrent->IsPrivate ()) m_DHT->GetPeersAndAnnounce (torrent);
				}
				if (ts > torrent->GetNextUpdateStatusTime ())
				{
					if (!torrent->IsStopped () && (torrent->IsActive () || !torrent->IsComplete ()))
					{
						if (torrent->UpdateStatus (ts))
						{
							if (!torrent->IsComplete ()) CompleteTorrent (torrent);
						}
						else
							UpdatePeersPerPiece (torrent);
					}
					boost::asio::post (GetDiskIOService (),
						[torrent, ts] ()
						{
							for (auto it : torrent->GetFiles ())
								if (ts > it->GetLastAccessTime () + TORRENT_FILE_INACTIVITY_TIMEOUT) it->Close ();
						});
					torrent->RefreshHistory ();
					auto state = m_AdminState.find (torrent->GetInfoHash ());
					if (state != m_AdminState.end () && state->second.loaded
						&& (state->second.dirty
							|| (!state->second.pending
								&& state->second.history.completedHour != torrent->m_History.completedHour)
							|| state->second.commentRevision != torrent->GetCommentStore ().Revision ()
							|| (!state->second.pending && state->second.history != torrent->m_History
								&& ts >= state->second.historySavedAt && ts - state->second.historySavedAt >= 60)))
						SaveTorrentAdminState (torrent);
					torrent->SetNextUpdateStatusTime (ts + TORRENTS_STATUS_UPDATE_INTERVAL
						+ GetLocalDestination ()->GetRng () () % TORRENTS_STATUS_UPDATE_INTERVAL_VARIANCE);
				}
			}
			ScheduleStatusUpdate ();
		}
	}

	void TorrentsTunnel::UpdatePeersPerPiece (std::shared_ptr<Torrent> torrent)
	{
		if (!torrent) return;
		torrent->StartCountingPeers ();
		IterateHandlers (
			[torrent] (std::shared_ptr<i2p::client::I2PServiceHandler> handler)
			{
				if (handler)
				{
					auto conn = std::static_pointer_cast<PeerConnection> (handler);
					if (conn->GetTorrent () == torrent) torrent->ApplyPeerRemoteBitfield (conn->GetRemoteBitfield ());
				}
			});
	}

	i2p::datagram::DatagramDestination::ReceiverRegistration TorrentsTunnel::ClaimRawDatagramReceiver (
		const std::shared_ptr<i2p::datagram::DatagramDestination> & destination, uint16_t port,
		const std::shared_ptr<DHTServiceState> & dht)
	{
		if (!destination || !port) return { };
		const std::weak_ptr<TorrentsTunnel> owner
			= std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (owner.expired ()) return { };
		const auto generation = m_TransferGeneration.load (std::memory_order_acquire);
		return destination->ClaimRawReceiver (
			[owner, generation, dht] (uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
			{
				auto self = owner.lock ();
				if (!self || self->m_Stopping.load (std::memory_order_acquire)
					|| (dht && dht->stopping.load (std::memory_order_acquire))
					|| generation != self->m_TransferGeneration.load (std::memory_order_acquire))
					return;
				self->HandleRecvFromI2PRaw (protocol, fromPort, toPort, buf, len, generation, dht);
			}, port, i2p::datagram::DATAGRAM_RAW_PROTOCOL);
	}

	void TorrentsTunnel::ResetTrackerReceiver ()
	{
		m_RawDatagramReceiver.Reset ();
		m_TrackerDatagrams.reset ();
		m_TrackerReplyPort = 0;
	}

	std::shared_ptr<i2p::datagram::DatagramDestination> TorrentsTunnel::TrackerDatagrams (uint16_t fromPort) const
	{
		if (!fromPort || fromPort != m_TrackerReplyPort || !m_RawDatagramReceiver) return nullptr;
		auto local = GetLocalDestination ();
		auto endpoint = m_TrackerDatagrams.lock ();
		return local && endpoint == local->GetDatagramDestination () ? endpoint : nullptr;
	}

	void TorrentsTunnel::RegisterRawDatagramReceiver (
		const std::shared_ptr<i2p::datagram::DatagramDestination> & destination)
	{
		ResetTrackerReceiver ();
		if (!destination) return;
		// UDPTrackerClient shares one local RAW port across tracker
		// requests. Keep the native randomized range. A busy port
		// must never displace another application or a KRPC listener.
		uint16_t random;
		if (RAND_bytes (reinterpret_cast<unsigned char *> (&random), sizeof (random)) != 1) return;
		for (unsigned attempt = 0; attempt < 16; ++attempt)
		{
			const auto port = static_cast<uint16_t> (6000 + (random + attempt) % 1000);
			if (m_DHT && port == m_DHT->GetRPort ()) continue;
			m_RawDatagramReceiver = ClaimRawDatagramReceiver (destination, port);
			if (!m_RawDatagramReceiver) continue;
			m_TrackerDatagrams = destination;
			m_TrackerReplyPort = port;
			return;
		}
		LogPrint (eLogWarning, "TorrentsTunnel: Tracker reply port unavailable");
	}

	TorrentRawDatagramStats TorrentsTunnel::GetRawDatagramStats () const
	{
		return m_RawDatagramAdmission ? m_RawDatagramAdmission->Snapshot () : TorrentRawDatagramStats { };
	}

	void TorrentsTunnel::HandleRecvFromI2PRaw (uint8_t protocol, uint16_t fromPort, uint16_t toPort,
		const uint8_t * buf, size_t len, uint64_t generation, const std::shared_ptr<DHTServiceState> & dht)
	{
		// This callback runs on the inbound datagram/garlic thread. DHT
		// routing, query and tracker state are service-thread owned, so copy
		// the bounded frame and marshal it instead of parsing or replying
		// here. Admission runs before the copy and limits both pending frames
		// and pending bytes; saturation drops without posting.
		if (protocol != i2p::datagram::DATAGRAM_RAW_PROTOCOL || !buf || !len
			|| len > MAX_TORRENT_RAW_DATAGRAM_SIZE) return;
		auto admission = m_RawDatagramAdmission;
		if (!admission) return;
		try
		{
			auto reservation = admission->TryReserve (len);
			if (!reservation) return;
			std::vector<uint8_t> copy (buf, buf + len);
			std::weak_ptr<i2p::client::I2PService> weakSelf = weak_from_this ();
			boost::asio::post (GetService (),
				[weakSelf, generation, protocol, fromPort, toPort, dht,
					payload = std::move (copy), reservation = std::move (reservation), admission] () mutable
				{
					auto release = i2p::modern::ScopeExit ([&] { reservation.Release (); });
					auto self = std::static_pointer_cast<TorrentsTunnel> (weakSelf.lock ());
					if (!self || self->m_Stopping.load (std::memory_order_acquire)
						|| (dht && dht->stopping.load (std::memory_order_acquire))
						|| generation != self->m_TransferGeneration.load (std::memory_order_acquire))
						return;
					try
					{
						if (dht)
						{
							// Join an admitted reply before Stop clears the
							// query map, just as for signed frames and timers.
							std::lock_guard lock (dht->ownerMutex);
							if (dht->stopping.load (std::memory_order_acquire) || !dht->owner
								|| !dht->owner->IsListening ())
								return;
							dht->owner->HandleRawDatagram (payload.data (), payload.size (), fromPort, toPort);
						}
						else
							self->HandleRecvFromI2PRawOnService (
								protocol, fromPort, toPort, payload.data (), payload.size ());
						admission->RecordDispatched ();
					}
					catch (...)
					{
						admission->RecordFailure ();
						throw;
					}
				});
		}
		catch (...)
		{
			admission->RecordFailure ();
		}
	}

	void TorrentsTunnel::HandleRecvFromI2PRawOnService (
		uint8_t /*protocol*/, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (m_DHT && toPort != m_TrackerReplyPort && toPort == m_DHT->GetRPort ())
		{
			m_DHT->HandleRawDatagram (buf, len, fromPort, toPort);
			return;
		}
		// response from tracker
		if (len < 8) return;
		uint32_t action = bufbe32toh (buf);
		switch (action)
		{
		case eDatagramTrackerActionConnect: HandleConnectResponse (buf + 4, len - 4, fromPort, toPort); break;
		case eDatagramTrackerActionAnnounce: HandleAnnounceResponse (buf + 4, len - 4, fromPort, toPort); break;
		case eDatagramTrackerActionError: HandleErrorResponse (buf + 4, len - 4, fromPort, toPort); break;
		default: LogPrint (eLogInfo, "TorrentsTunnel: Unexpected action ", action, " from tracker");
		}
	}

	bool TorrentsTunnel::AdmitDatagramRequest (uint32_t id, size_t trackerID, uint16_t fromPort,
		const std::shared_ptr<Torrent> & torrent, bool connect, TrackerAnnounceEvent event)
	{
		if (!id || m_DatagramTrackerTransactions.size () >= MAX_NUM_TRACKERS || !PinTrackerSlot (trackerID))
			return false;
		auto rollback = i2p::modern::ScopeExit ([&] { ReleaseTrackerSlot (trackerID); });
		const uint64_t generation = trackerID < m_TrackerSlots.size () ? m_TrackerSlots[trackerID].generation : 0;
		const bool isConnect = connect || !torrent;
		const bool fast = IsFastTrackerAnnounce (event);
		const uint64_t now = i2p::util::GetMonotonicMilliseconds ();
		DatagramTrackerRequest request;
		request.trackerID = trackerID;
		request.fromPort = fromPort;
		request.torrent = torrent;
		request.started = now;
		request.connect = isConnect;
		request.event = event;
		request.trackerGeneration = generation;
		request.transactionID = id;
		const uint64_t connectDeadline = now + static_cast<uint64_t> (DatagramTrackerConnectWait (fast));
		const uint64_t announceDeadline = now + static_cast<uint64_t> (DatagramTrackerAnnounceWait (fast));
		request.deadline = isConnect ? connectDeadline : announceDeadline;
		request.requestDeadline = isConnect ? announceDeadline : request.deadline;
		request.nextResend
			= now + static_cast<uint64_t> (DatagramTrackerResendTimeout (DatagramTrackerFailureCount (trackerID)));
		if (!m_DatagramTrackerTransactions.emplace (id, std::move (request)).second) return false;
		rollback.dismiss ();
		return true;
	}

	uint32_t TorrentsTunnel::NewTrackerTransactionID () const
	{
		// Raw replies carry no signed sender identity. Use independent,
		// unpredictable correlation values and bound collision retries.
		for (int attempt = 0; attempt < 8; ++attempt)
		{
			uint32_t id;
			if (RAND_bytes (reinterpret_cast<unsigned char *> (&id), static_cast<int> (sizeof (id))) != 1)
				return 0;
			if (id && !m_DatagramTrackerTransactions.contains (id)) return id;
		}
		return 0;
	}

	bool TorrentsTunnel::SendDatagramTrackerTransaction (DatagramTrackerRequest & request)
	{
		if (request.payload.empty ()) return false;
		if (m_DatagramSendForTesting)
			return m_DatagramSendForTesting (request.trackerID, request.connect, request.transactionID,
				request.payload.data (), request.payload.size (), request.fromPort, request.toPort);
		auto localDestination = GetLocalDestination ();
		if (!localDestination) return false;
		auto dgramDest = TrackerDatagrams (request.fromPort);
		if (!dgramDest) return false;
		if (!request.toPort || request.destination == localDestination->GetIdentHash ()) return false;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (now >= request.deadline) return false;
		// Match UDPTrackerClient's per-send minute and withhold the
		// LeaseSet for Datagram3. A short phase can only reduce the budget.
		const auto remaining = std::min<uint64_t> (request.deadline - now, 60000);
		i2p::datagram::DatagramDelivery delivery;
		delivery.deadline = i2p::datagram::DatagramDelivery::Clock::now () + std::chrono::milliseconds (remaining);
		delivery.garlic.bundleLeaseSet = request.connect;
		request.cancellation = std::make_shared<std::atomic<bool>> (false);
		delivery.cancellation = request.cancellation;
		return dgramDest->SendDatagramTo (request.payload.data (), request.payload.size (), request.destination,
			request.fromPort, request.toPort,
			request.connect ? i2p::datagram::eDatagramV2 : i2p::datagram::eDatagramV3, delivery);
	}

	TorrentsTunnel::DatagramRequests::iterator TorrentsTunnel::RetireDatagramRequest (DatagramRequests::iterator it)
	{
		if (it == m_DatagramTrackerTransactions.end ()) return it;
		const auto trackerID = it->second.trackerID;
		auto next = m_DatagramTrackerTransactions.erase (it);
		ReleaseTrackerSlot (trackerID);
		return next;
	}

	TorrentsTunnel::DatagramRequests::iterator TorrentsTunnel::FailDatagramTrackerRequest (
		DatagramRequests::iterator it, bool incrementFailure, bool clearConnection, std::string_view reason)
	{
		if (it == m_DatagramTrackerTransactions.end ()) return it;
		const auto trackerID = it->second.trackerID;
		const auto generation = it->second.trackerGeneration;
		const bool connect = it->second.connect;
		const bool currentGeneration = IsDatagramTrackerGeneration (trackerID, generation);
		auto torrent = it->second.torrent;
		auto pending = std::move (it->second.pending);
		it = RetireDatagramRequest (it);
		if (!currentGeneration) return it;
		if (incrementFailure) IncrementDatagramTrackerFailure (trackerID);
		if (clearConnection) ClearDatagramTrackerConnection (trackerID);
		std::vector<const Torrent *> notified;
		const auto notify = [&] (const std::weak_ptr<Torrent> & owner)
		{
			auto current = owner.lock ();
			if (!current || current->IsStopped () || current->IsRemoved () || !IsTorrentTracker (trackerID, *current))
				return;
			if (std::ranges::find (notified, current.get ()) != notified.end ()) return;
			notified.push_back (current.get ());
			NoteTrackerFailure (current, trackerID, reason);
		};
		if (connect)
		{
			notify (torrent);
			for (const auto & queued : pending) notify (queued.first);
		}
		else
			notify (torrent);
		return it;
	}

	void TorrentsTunnel::ClearDatagramTrackerConnection (size_t trackerID)
	{
		if (trackerID >= m_Trackers.size ()) return;
		auto & tracker = m_Trackers[trackerID];
		std::get<2> (tracker) = 0;
		std::get<3> (tracker) = 0;
		std::get<4> (tracker) = 0;
	}

	bool TorrentsTunnel::IsDatagramTrackerGeneration (size_t trackerID, uint64_t generation) const
	{
		if (trackerID >= m_TrackerSlots.size () || !IsTrackerSlotLive (m_TrackerSlots, trackerID)) return false;
		return m_TrackerSlots[trackerID].generation == generation;
	}

	uint32_t TorrentsTunnel::DatagramTrackerFailureCount (size_t trackerID) const
	{
		return trackerID < m_Trackers.size () ? std::get<5> (m_Trackers[trackerID]) : 0;
	}

	void TorrentsTunnel::IncrementDatagramTrackerFailure (size_t trackerID)
	{
		if (trackerID >= m_Trackers.size ()) return;
		auto & failures = std::get<5> (m_Trackers[trackerID]);
		if (failures != std::numeric_limits<uint32_t>::max ()) ++failures;
	}

	void TorrentsTunnel::ResetDatagramTrackerFailure (size_t trackerID)
	{
		if (trackerID >= m_Trackers.size ()) return;
		std::get<5> (m_Trackers[trackerID]) = 0;
	}

	void TorrentsTunnel::ExpireDatagramRequests (uint64_t now)
	{
		for (auto it = m_DatagramTrackerTransactions.begin (); it != m_DatagramTrackerTransactions.end ();)
		{
			auto & request = it->second;
			if (now >= request.deadline)
			{
				// Connect timeout invalidates the connection; an announce
				// timeout keeps a still-valid BEP 15 connection ID.
				const bool connect = request.connect;
				it = FailDatagramTrackerRequest (it, true, connect, "No response");
				continue;
			}
			if (!request.payload.empty () && now >= request.nextResend)
			{
				if (request.resends >= DATAGRAM_TRACKER_MAX_RESENDS)
				{
					request.nextResend = std::numeric_limits<uint64_t>::max ();
					++it;
					continue;
				}
				bool sent = false;
				try
				{
					sent = SendDatagramTrackerTransaction (request);
				}
				catch (...)
				{
					sent = false;
				}
				if (!sent)
				{
					it = FailDatagramTrackerRequest (it, false, false, "local datagram unavailable");
					continue;
				}
				++request.resends;
				request.nextResend = now
					+ static_cast<uint64_t> (
						DatagramTrackerResendTimeout (DatagramTrackerFailureCount (request.trackerID)));
				++it;
				continue;
			}
			++it;
		}
	}

	void TorrentsTunnel::HandleErrorResponse (const uint8_t * buf, size_t len, uint16_t /*fromPort*/, uint16_t toPort)
	{
		if (len < 4) return;
		uint32_t transactionID = bufbe32toh (buf);
		LogPrint (eLogDebug, "TorrentsTunnel: Datagram tracker action error response ", transactionID);
		auto it = m_DatagramTrackerTransactions.find (transactionID);
		if (it == m_DatagramTrackerTransactions.end ())
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Datagram tracker transaction ", transactionID, " not found");
			return;
		}
		if (toPort != it->second.fromPort) return;
		const auto trackerID = it->second.trackerID;
		const auto generation = it->second.trackerGeneration;
		const bool connect = it->second.connect;
		const bool currentGeneration = IsDatagramTrackerGeneration (trackerID, generation);
		auto torrent = it->second.torrent;
		auto pending = std::move (it->second.pending);
		RetireDatagramRequest (it);
		if (!currentGeneration) return;
		// Java gotError() invalidates the connection ID as well as the
		// announce and records one consecutive tracker failure.
		IncrementDatagramTrackerFailure (trackerID);
		ClearDatagramTrackerConnection (trackerID);
		// A remote error can contain credentials or other opaque payload.
		ComponentEvent (DiagnosticComponent::Torrent, eLogInfo, "TorrentsTunnel: Datagram tracker error response");
		// Retain the announce owner once; expiry cannot grant lifetime.
		std::vector<const Torrent *> notified;
		if (auto current = torrent.lock ())
		{
			if (!current->IsStopped () && !current->IsRemoved () && IsTorrentTracker (trackerID, *current))
			{
				notified.push_back (current.get ());
				NoteTrackerFailure (current, trackerID, "datagram tracker error");
			}
		}
		if (connect)
			for (const auto & queued : pending)
				if (auto current = queued.first.lock (); current && !current->IsStopped () && !current->IsRemoved ()
					&& IsTorrentTracker (trackerID, *current)
					&& std::ranges::find (notified, current.get ()) == notified.end ())
				{
					notified.push_back (current.get ());
					NoteTrackerFailure (current, trackerID, "datagram tracker error");
				}
	}

	void TorrentsTunnel::ConnectToDatagramTracker (size_t trackerID, std::string_view dest, uint16_t port,
		std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event)
	{
		LogPrint (eLogDebug, "TorrentsTunnel: Connecting to datagram tracker ", dest, ":", port);
		const auto fail = [&] ()
		{
			if (trackerID < m_Trackers.size ()) ClearDatagramTrackerConnection (trackerID);
			if (torrent && !torrent->IsStopped () && !torrent->IsRemoved () && IsTorrentTracker (trackerID, *torrent))
				NoteTrackerFailure (torrent, trackerID, "No response");
		};
		auto localDestination = GetLocalDestination ();
		if (!localDestination)
		{
			fail ();
			return;
		}
		i2p::data::IdentHash destHash { };
		if (!m_DatagramSendForTesting)
		{
			auto dgramDest = TrackerDatagrams (m_TrackerReplyPort);
			if (!dgramDest)
			{
				LogPrint (eLogWarning, "TorrentsTunnel: Tracker datagram receiver unavailable");
				fail ();
				return;
			}
			auto address = i2p::client::context.GetAddressBook ().GetAddress (dest);
			if (!address || !address->IsIdentHash ())
			{
				LogPrint (eLogInfo, "TorrentsTunnel: Tracker not found: ", dest);
				fail ();
				return;
			}
			auto session = dgramDest->GetSession (address->identHash);
			if (!session)
			{
				LogPrint (eLogInfo, "TorrentsTunnel: Can't obtain datagram session to ", dest);
				fail ();
				return;
			}
			destHash = address->identHash;
		}
		uint8_t connectRequest[16];
		htobe64buf (connectRequest, 0x41727101980); // protocol_id
		htobe32buf (connectRequest + 8, eDatagramTrackerActionConnect); // action
		const uint32_t transactionID = NewTrackerTransactionID ();
		if (!transactionID)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Cannot allocate a tracker transaction ID");
			fail ();
			return;
		}
		htobe32buf (connectRequest + 12, transactionID); // transactionID
		if (!AdmitDatagramRequest (transactionID, trackerID, m_TrackerReplyPort, torrent, true, event))
		{
			fail ();
			return;
		}
		auto rollback = i2p::modern::ScopeExit (
			[&] { RetireDatagramRequest (m_DatagramTrackerTransactions.find (transactionID)); });
		auto current = m_DatagramTrackerTransactions.find (transactionID);
		if (current == m_DatagramTrackerTransactions.end ())
		{
			fail ();
			return;
		}
		auto & request = current->second;
		request.destination = destHash;
		request.toPort = port;
		request.payload.assign (connectRequest, connectRequest + sizeof (connectRequest));
		if (!SendDatagramTrackerTransaction (request))
		{
			fail ();
			return;
		}
		rollback.dismiss ();
	}

	void TorrentsTunnel::HandleConnectResponse (const uint8_t * buf, size_t len, uint16_t /*fromPort*/, uint16_t toPort)
	{
		if (len < 12)
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Unexpected connect response length ", len + 4);
			return;
		}
		uint32_t transactionID = bufbe32toh (buf);
		LogPrint (eLogDebug, "TorrentsTunnel: Datagram tracker action connect response ", transactionID);
		auto it = m_DatagramTrackerTransactions.find (transactionID);
		if (it == m_DatagramTrackerTransactions.end ())
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Datagram tracker transaction ", transactionID, " not found");
			return;
		}
		if (toPort != it->second.fromPort || !it->second.connect) return;
		const auto trackerID = it->second.trackerID;
		const auto generation = it->second.trackerGeneration;
		if (!IsDatagramTrackerGeneration (trackerID, generation))
		{
			RetireDatagramRequest (it);
			return;
		}
		if (i2p::util::GetMonotonicMilliseconds () >= it->second.deadline)
		{
			FailDatagramTrackerRequest (it, true, true, "No response");
			return;
		}
		uint64_t connectionID = bufbe64toh (buf + 4);
		uint64_t lifetime = DATAGRAM_TRACKER_CONNECTION_EXPIRATION;
		if (len >= 14)
		{
			// BEP 15's optional lifetime is authoritative, including a
			// value shorter than the local 60-second default (Java
			// UDPTrackerClient.receiveConnection).
			lifetime = static_cast<uint64_t> (bufbe16toh (buf + 12)) * 1000ULL;
			LogPrint (
				eLogDebug, "TorrentsTunnel: Datagram tracker connection lifetime set to ", lifetime / 1000, " seconds");
		}
		const auto requestDeadline = it->second.requestDeadline;
		ResetDatagramTrackerFailure (trackerID);
		auto queued = std::move (it->second.pending);
		const bool hadPendingOwner = !it->second.torrent.expired ()
			|| std::any_of (
				queued.begin (), queued.end (), [] (const auto & entry) { return !entry.first.expired (); });
		std::vector<std::pair<std::shared_ptr<Torrent>, TrackerAnnounceEvent>> announces;
		const auto consider = [&] (const std::weak_ptr<Torrent> & owner, TrackerAnnounceEvent event)
		{
			auto current = owner.lock ();
			if (!current) return;
			const bool stoppedEvent = event == eTrackerAnnounceEventStopped;
			const bool authorized = stoppedEvent
				? (!current->IsPrivate () || IsTorrentTracker (trackerID, *current))
				: (!current->IsStopped () && !current->IsRemoved () && FindTorrent (current->GetInfoHash ()) == current
					  && IsTorrentTracker (trackerID, *current) && CanDiscoverTorrent (current));
			if (authorized) announces.emplace_back (std::move (current), event);
		};
		consider (it->second.torrent, it->second.event);
		for (const auto & entry : queued)
			if (!entry.first.expired ()) consider (entry.first, entry.second);
		if (hadPendingOwner && announces.empty ())
		{
			if (IsDatagramTrackerGeneration (trackerID, generation)) ClearDatagramTrackerConnection (trackerID);
			RetireDatagramRequest (it);
			return;
		}
		// The connect transaction still pins its original endpoint.
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		auto & tracker = m_Trackers[trackerID];
		std::get<2> (tracker) = connectionID;
		std::get<3> (tracker) = now + lifetime;
		std::get<4> (tracker) = toPort;
		if (!announces.empty ())
		{
			const auto url = std::get<0> (tracker);
			const uint16_t datagramPort = url.port ? url.port : DATAGRAM_TRACKER_DEFAULT_PORT;
			// Send before retiring the connect transaction: each pending
			// announce owns its own pin, including a stopped announce after
			// membership release. The connect phase reserved three quarters
			// of the request budget; the announce uses what remains.
			for (const auto & [pendingTorrent, pendingEvent] : announces)
			{
				if (SendAnnounceToDatagramTracker (trackerID, connectionID, pendingTorrent, url.host, datagramPort,
						toPort, pendingEvent, requestDeadline))
					pendingTorrent->SetNextTrackerRequestTime (trackerID, now + DATAGRAM_TRACKER_TRANSACTION_TIMEOUT);
				else if (!pendingTorrent->IsStopped () && !pendingTorrent->IsRemoved ()
					&& IsTorrentTracker (trackerID, *pendingTorrent))
					NoteTrackerFailure (pendingTorrent, trackerID, "No response");
			}
		}
		if (auto current = m_DatagramTrackerTransactions.find (transactionID);
			current != m_DatagramTrackerTransactions.end ())
			RetireDatagramRequest (current);
	}

	bool TorrentsTunnel::SendAnnounceToDatagramTracker (size_t trackerID, uint64_t connectionID,
		std::shared_ptr<Torrent> torrent, std::string_view dest, uint16_t port, uint16_t fromPort,
		TrackerAnnounceEvent event, uint64_t requestDeadline)
	{
		if (!torrent || !torrent->HasPeerID ()) return false;
		LogPrint (eLogDebug, "TorrentsTunnel: Sending announce to datagram tracker ", dest, ":", port);
		if (m_DatagramAnnounceForTesting && !m_DatagramSendForTesting)
		{
			m_DatagramAnnounceForTesting (trackerID, connectionID, torrent.get (), fromPort, event);
			return true;
		}
		auto localDestination = GetLocalDestination ();
		if (!localDestination) return false;
		i2p::data::IdentHash destHash { };
		if (!m_DatagramSendForTesting)
		{
			auto dgramDest = TrackerDatagrams (fromPort);
			if (!dgramDest) return false;
			auto address = i2p::client::context.GetAddressBook ().GetAddress (dest);
			if (!address || !address->IsIdentHash ())
			{
				LogPrint (eLogInfo, "TorrentsTunnel: Tracker not found: ", dest);
				return false;
			}
			auto session = dgramDest->GetSession (address->identHash);
			if (!session)
			{
				ComponentEvent (
					DiagnosticComponent::Torrent, eLogInfo, "TorrentsTunnel: Can't obtain datagram session");
				return false;
			}
			destHash = address->identHash;
		}
		uint8_t announce[98];
		htobe64buf (announce, connectionID); // connection_id
		htobe32buf (announce + 8, eDatagramTrackerActionAnnounce); // action
		const uint32_t transactionID = NewTrackerTransactionID ();
		if (!transactionID)
		{
			LogPrint (eLogWarning, "TorrentsTunnel: Cannot allocate a tracker transaction ID");
			return false;
		}
		htobe32buf (announce + 12, transactionID); // transaction_id
		memcpy (announce + 16, torrent->GetInfoHash ().data (), 20); // info_hash
		memcpy (announce + 36, torrent->GetPeerID ().data (), 20); // per-torrent peer_id
		const auto progress = torrent->GetAnnounceProgress ();
		htobe64buf (announce + 56, torrent->GetLength () - torrent->GetFullLeft ()); // downloaded
		// Whole-torrent left, phony 1 without metadata, exactly like the
		// HTTP announce and Java's TrackerClient.
		htobe64buf (announce + 64, static_cast<uint64_t> (progress.left));
		htobe64buf (announce + 72, torrent->GetUploaded ()); // uploaded
		// A completed event is withheld until every piece is verified.
		if (event == eTrackerAnnounceEventCompleted && !progress.completed) event = eTrackerAnnounceEventNone;
		htobe32buf (announce + 80, event); // event
		htobe32buf (announce + 84, 0); // IP address 0:not used
		htobe32buf (announce + 88, 0); // key, ignored
		int numWant = 0;
		if (!torrent->IsComplete () && (event == eTrackerAnnounceEventNone || event == eTrackerAnnounceEventStarted))
			numWant = std::min (TRACKER_MAX_NUM_WANT, ClampToInt (PeerRoom (*torrent)));
		htobe32buf (announce + 92, numWant); // num_want
		htobe16buf (announce + 96, fromPort); // from port
		if (!AdmitDatagramRequest (transactionID, trackerID, fromPort, torrent, false, event)) return false;
		auto rollback = i2p::modern::ScopeExit (
			[&] { RetireDatagramRequest (m_DatagramTrackerTransactions.find (transactionID)); });
		auto current = m_DatagramTrackerTransactions.find (transactionID);
		if (current == m_DatagramTrackerTransactions.end ()) return false;
		auto & request = current->second;
		request.connectionID = connectionID;
		request.destination = destHash;
		request.toPort = port;
		request.payload.assign (announce, announce + sizeof (announce));
		if (requestDeadline)
		{
			const auto now = i2p::util::GetMonotonicMilliseconds ();
			if (DatagramTrackerRemainingWait (requestDeadline, now) < DATAGRAM_TRACKER_MIN_WAIT) return false;
			request.deadline = requestDeadline;
			request.requestDeadline = requestDeadline;
		}
		if (!SendDatagramTrackerTransaction (request)) return false;
		rollback.dismiss ();
		return true;
	}

	void TorrentsTunnel::HandleAnnounceResponse (
		const uint8_t * buf, size_t len, uint16_t /*fromPort*/, uint16_t toPort)
	{
		if (len < 16)
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Unexpected announce response length ", len + 4);
			return;
		}
		uint32_t transactionID = bufbe32toh (buf);
		LogPrint (eLogDebug, "TorrentsTunnel: Datagram tracker action announce response ", transactionID);
		auto it = m_DatagramTrackerTransactions.find (transactionID);
		if (it == m_DatagramTrackerTransactions.end ())
		{
			LogPrint (eLogInfo, "TorrentsTunnel: Datagram tracker transaction ", transactionID, " not found");
			return;
		}
		if (toPort != it->second.fromPort || it->second.connect) return;
		if (i2p::util::GetMonotonicMilliseconds () >= it->second.deadline)
		{
			FailDatagramTrackerRequest (it, true, false, "No response");
			return;
		}
		const auto trackerID = it->second.trackerID;
		const auto generation = it->second.trackerGeneration;
		const bool currentGeneration = IsDatagramTrackerGeneration (trackerID, generation);
		auto active = it->second.torrent.lock ();
		RetireDatagramRequest (it);
		if (!currentGeneration) return;
		if ((len - 16) % i2p::data::IdentHash::len == 0) ResetDatagramTrackerFailure (trackerID);
		if (active && !active->IsStopped () && !active->IsRemoved () && IsTorrentTracker (trackerID, *active))
		{
			uint32_t interval = bufbe32toh (buf + 4);
			uint32_t leechers = bufbe32toh (buf + 8);
			uint32_t seeders = bufbe32toh (buf + 12);
			active->HandleDatagramTrackerResponse (trackerID, interval, buf + 16, len - 16, seeders, leechers);
			if (active->GetTrackerError (trackerID).empty ())
			{
				NoteTrackerSuccess (active, trackerID);
				AdmitTrackerPeersToDHT (active, trackerID);
			}
			else
				NoteTrackerPolicyFailure (active, trackerID);
		}
	}

	int TorrentsTunnel::AddTracker (std::string_view announce, bool isCommon)
	{
		const auto slot = ResolveTrackerSlot (announce, isCommon, true);
		if (!slot) return -1;
		AcquireTrackerSlot (*slot);
		return static_cast<int> (*slot);
	}

	bool TorrentsTunnel::AddCommonTrackers (std::span<const std::string_view> announces)
	{
		if (announces.empty ()) return true;
		std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
		// Both bounded tables keep their indexes. Readers observe either
		// the prior pair or the committed pair under this same lock.
		auto trackers = m_Trackers;
		auto slots = m_TrackerSlots;
		for (auto announce : announces)
		{
			const auto slot = ResolveTrackerSlotLocked (announce, true, true, trackers, slots);
			if (!slot) return false;
			AcquireTrackerSlotReference (slots, *slot);
		}
		m_Trackers.swap (trackers);
		m_TrackerSlots.swap (slots);
		m_TrackerPolicyRevision.fetch_add (1, std::memory_order_acq_rel);
		return true;
	}

	// Disk thread only. The queue retains one independent cursor.
	struct TorrentsTunnel::InboxCursor
	{
#ifdef _WIN32
		std::filesystem::directory_iterator entries;
#else
		i2p::privsep::TorrentInboxCursor entries;
#endif
		bool Read (const std::filesystem::path & root, std::vector<uint8_t> & bytes)
		{
#ifdef _WIN32
			// Pin both ancestors without delete sharing while reading.
			const auto directory = root / ".openi2pd-state" / "inbox";
			HANDLE state = INVALID_HANDLE_VALUE, inbox = INVALID_HANDLE_VALUE;
			auto close = i2p::modern::ScopeExit (
				[&]
				{
					if (inbox != INVALID_HANDLE_VALUE) CloseHandle (inbox);
					if (state != INVALID_HANDLE_VALUE) CloseHandle (state);
				});
			auto pin = [] (const std::filesystem::path & path, HANDLE & handle)
			{
				handle = CreateFileW (path.c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
					OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
				BY_HANDLE_FILE_INFORMATION info { };
				return handle != INVALID_HANDLE_VALUE && GetFileInformationByHandle (handle, &info)
					&& (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
					&& !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
			};
			if (!pin (directory.parent_path (), state) || !pin (directory, inbox)) return false;
			const std::filesystem::directory_iterator end;
			if (entries == end) entries = std::filesystem::directory_iterator (directory);
			for (unsigned i = 0; i < 32 && entries != end; ++i)
			{
				const auto path = entries->path ();
				++entries;
				if (path.extension () != ".torrent" || path.filename ().native ().starts_with (L'.')) continue;
				const auto file = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
					FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
				if (file == INVALID_HANDLE_VALUE) continue;
				auto release = i2p::modern::ScopeExit ([file] { CloseHandle (file); });
				BY_HANDLE_FILE_INFORMATION info { };
				if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info)
					|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow
					|| info.nFileSizeLow > MAX_TORRENT_METADATA_SIZE
					|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
					continue;
				bytes.resize (info.nFileSizeLow);
				DWORD count = 0;
				return ReadFile (file, bytes.data (), info.nFileSizeLow, &count, nullptr) && count == info.nFileSizeLow;
			}
			return true;
#else
			const int directory = ::open (root.c_str (), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
			if (directory < 0) return false;
			auto close = i2p::modern::ScopeExit ([directory] { ::close (directory); });
			uint64_t length = 0;
			const auto fd = entries.Next (directory, length);
			if (fd < 0) return fd == -1;
			auto release = i2p::modern::ScopeExit ([fd] { ::close (fd); });
			if (!length || length > MAX_TORRENT_METADATA_SIZE) return false;
			bytes.resize (static_cast<size_t> (length));
			for (size_t offset = 0; offset < bytes.size ();)
			{
				const auto count = ::read (fd, bytes.data () + offset, bytes.size () - offset);
				if (count <= 0) return false;
				offset += static_cast<size_t> (count);
			}
			struct stat status { };
			return !::fstat (fd, &status) && status.st_nlink == 1 && static_cast<uint64_t> (status.st_size) == length;
#endif
		}
	};

	struct TorrentsTunnel::InboxJob
	{
		std::atomic<bool> done { false };
		bool visit = false, ok = false;
		std::vector<uint8_t> bytes;
	};

	bool TorrentsTunnel::InboxFull () const
	{
		if (m_Inbox.size () >= 8 || m_InboxSeen.size () >= 256) return true;
		size_t used = 0;
		for (const auto & item : m_Inbox) used += item.bytes.size ();
		return used >= 16 * 1024 * 1024;
	}

	void TorrentsTunnel::StageInbox (std::vector<uint8_t> bytes)
	{
		if (!m_InboxEnabled || m_Stopping || InboxFull () || bytes.empty ()
			|| bytes.size () > MAX_TORRENT_METADATA_SIZE)
			return;
		size_t used = bytes.size ();
		for (const auto & item : m_Inbox) used += item.bytes.size ();
		if (used > 16 * 1024 * 1024) return;
		const Torrent candidate (std::string_view (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()),
			TorrentFileLimitOrDefault (m_ConfiguredLimits.maxFilesPerTorrent));
		if (!candidate.IsValid () || candidate.GetError () != eTorrentErrorNoError
			|| candidate.GetName () == ".openi2pd-state")
			return;
		const auto hash = candidate.GetInfoHash ();
		if (m_InboxSeen.contains (hash) || FindTorrent (hash)) return;
		InboxItem item { hash, { ToHexString (hash), candidate.GetLength (), candidate.IsPrivate () },
			std::move (bytes) };
		m_Inbox.reserve (8);
		m_InboxSeen.insert (hash);
		m_Inbox.push_back (std::move (item));
		m_InboxRevision = NextPageRevision ();
	}

	void TorrentsTunnel::PollInbox ()
	{
		if (m_Stopping || m_StartupRecoveryPending) return;
		try
		{
			if (m_InboxJob)
			{
				if (!m_InboxJob->done.load ()) return;
				auto job = std::exchange (m_InboxJob, nullptr);
				m_InboxError = !job->ok;
				if (job->ok && job->visit && m_InboxEnabled && !m_InboxClose) StageInbox (std::move (job->bytes));
			}
			const auto now = i2p::util::GetMonotonicSeconds ();
			if (!m_InboxClose && (!m_InboxEnabled || InboxFull () || now < m_InboxNext)) return;
			m_InboxNext = now + 10;
			if (!m_InboxCursor) m_InboxCursor = std::make_shared<InboxCursor> ();
			auto job = std::make_shared<InboxJob> ();
			job->visit = !m_InboxClose;
			// Keep the physical reservation until this job finishes.
			// Neither the disk thread nor its result owns the tunnel.
			boost::asio::post (GetDiskIOService (),
				[job, root = m_TorrentsDir, worker = m_StorageWorker, cursor = m_InboxCursor]
				{
					try
					{
						std::string error;
						job->ok = worker ? worker->ReadInbox (job->visit, job->bytes, error)
										 : !job->visit || cursor->Read (root, job->bytes);
					}
					catch (...)
					{
						job->ok = false;
					}
					job->done.store (true);
				});
			if (m_InboxClose) m_InboxCursor.reset ();
			m_InboxClose = false;
			m_InboxJob = std::move (job);
		}
		catch (...)
		{
			m_InboxError = true;
		}
	}

	TorrentCommandResult TorrentsTunnel::EditInbox (const TorrentCommand & command)
	{
		if (command.policyRevision != m_InboxRevision) return { false, "refresh inbox", 0, true };
		const auto action = std::string_view (command.argument);
		if (action == "on" || action == "off")
		{
#ifdef __ANDROID__
			return { false, "use the document picker", 0 };
#else
			m_InboxEnabled = action == "on";
			if (!m_InboxEnabled) m_InboxClose = true;
			m_InboxNext = 0;
			m_InboxRevision = NextPageRevision ();
			return { true, { }, 0 };
#endif
		}
		const bool approve = action.starts_with ("approve ");
		if (!approve && !action.starts_with ("drop ")) return { false, "invalid inbox command", 0 };
		const auto value = action.substr (approve ? 8 : 5);
		size_t index = 0;
		const auto parsed = std::from_chars (value.data (), value.data () + value.size (), index);
		if (parsed.ec != std::errc { } || parsed.ptr != value.data () + value.size () || index >= m_Inbox.size ())
			return { false, "invalid inbox index", 0 };
		const auto & item = m_Inbox[index];
		int id = 0;
		if (approve)
		{
			if (FindTorrent (item.hash)) return { false, "torrent already present", 0 };
			auto result = ImportOnService ({ reinterpret_cast<const char *> (item.bytes.data ()), item.bytes.size () });
			if (!result.success) return result;
			id = result.id;
		}
		m_Inbox.erase (m_Inbox.begin () + static_cast<std::ptrdiff_t> (index));
		m_InboxRevision = NextPageRevision ();
		return { true, { }, id };
	}

	std::string TorrentsTunnel::TrackerLabel (std::string_view address)
	{
		i2p::http::URL url;
		if (!url.parse (address) || !IsI2PTrackerURL (url)) return { };
		url.query.clear ();
		url.hasquery = false;
		url.frag.clear ();
		if (url.path != "/announce" && url.path != "/") url.path = "/...";
		return url.to_string ();
	}

	TorrentCommandResult TorrentsTunnel::EditTracker (const TorrentCommand & command)
	{
		const auto id = command.torrentId;
		auto torrent = FindTorrentByID (id);
		if (!torrent || !torrent->IsValid () || torrent->IsPrivate () || !torrent->IsStopped () || torrent->IsRemoved ()
			|| torrent->m_RecoveryHeld || m_TrackerEdit)
			return { false, "paused public torrent required", id };
		const auto hash = torrent->GetInfoHash ();
		const auto admin = m_AdminState.find (hash);
		if (admin == m_AdminState.end () || !admin->second.loaded) return { false, "torrent settings are loading", id };
		const bool indexed = command.kind == TorrentCommandKind::EditTracker;
		if (indexed && (!command.policyRevision || command.policyRevision != torrent->m_TrackerRevision))
			return { false, "stale tracker page", id, true };
		const bool remove = indexed ? command.trackerDelete : command.kind == TorrentCommandKind::RemoveTracker;
		const bool add = indexed ? !command.trackerSlot : !remove;
		if (command.trackerSlot > MAX_NUM_TRACKERS || command.trackerTier > MAX_NUM_TRACKERS
			|| (remove
				&& (add || command.trackerPrimary || command.trackerTier || (indexed && !command.argument.empty ()))))
			return { false, "invalid tracker operation", id };

		std::string endpoint;
		if (!command.argument.empty ())
		{
			i2p::http::URL url;
			if (command.argument.size () > MAX_TRACKER_ANNOUNCE_LENGTH
				|| std::ranges::any_of (command.argument, [] (unsigned char c) { return c <= 32 || c == 127; })
				|| !url.parse (command.argument) || !IsI2PTrackerURL (url) || !url.frag.empty ())
				return { false, "invalid I2P tracker URL", id };
			endpoint = url.to_string ();
		}
		if ((add || !indexed) && endpoint.empty ()) return { false, "tracker URL required", id };
		if (!remove && !endpoint.empty () && !ResolveCatalogTracker (endpoint, false))
			return { false, "restricted tracker", id };
		auto edit = std::make_shared<TrackerEdit> ();
		edit->owner = torrent;
		edit->tiers = torrent->GetTrackerTiers ();
		if (!torrent->HasExplicitTrackers ())
			for (size_t i = 0; i < m_Trackers.size (); ++i)
				if (IsTorrentTracker (i, *torrent)) edit->tiers.push_back ({ GetTrackerAnnounce (i) });
		if (command.trackerTier > edit->tiers.size () + 1) return { false, "invalid tracker tier", id };
		const std::string source = add ? std::string { }
			: indexed				   ? GetTrackerAnnounce (command.trackerSlot - 1)
									   : endpoint;
		if (!add && source.empty ()) return { false, "tracker not found", id };
		if (endpoint.empty ()) endpoint = source;
		if (!torrent->GetAnnounce ().empty ()) edit->primary = i2p::http::URL (torrent->GetAnnounce ()).to_string ();
		const auto target = command.trackerTier ? command.trackerTier - 1 : edit->tiers.size ();
		bool found = false;
		for (auto & tier : edit->tiers)
			for (auto it = tier.begin (); it != tier.end ();)
			{
				if (!add && i2p::http::URL (*it).to_string () == source)
				{
					if (found) return { false, "ambiguous tracker", id };
					found = true;
					if (remove || command.trackerTier)
					{
						it = tier.erase (it);
						continue;
					}
					*it = endpoint;
				}
				++it;
			}
		if (!add && !found) return { false, "tracker not found", id };
		if (add || command.trackerTier)
		{
			if (target == edit->tiers.size ()) edit->tiers.emplace_back ();
			edit->tiers[target].push_back (endpoint);
		}
		std::erase_if (edit->tiers, [] (const auto & tier) { return tier.empty (); });
		if (remove && edit->primary == source) edit->primary.clear ();
		if (!remove && (command.trackerPrimary || (!add && edit->primary == source))) edit->primary = endpoint;
		if (edit->primary.empty () && !edit->tiers.empty ())
			edit->primary = i2p::http::URL (edit->tiers.front ().front ()).to_string ();
		auto content = torrent->CreateTorrentFileContent (edit->tiers, edit->primary, true);
		if (content.empty () || content.size () > MAX_TORRENT_METADATA_SIZE)
			return { false, "unsafe metainfo replacement", id };

		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self) return { false, "torrent service unavailable", id };
		CancelTrackerRequests (hash);
		ResetTrackerPolicy (hash);
		// Preallocate the future membership and reserve every
		// candidate slot before dispatch. The live membership
		// remains untouched until the disk reply.
		const auto [membership, inserted] = m_TrackerMemberships.try_emplace (hash);
		auto rollback = i2p::modern::ScopeExit (
			[&]
			{
				if (inserted) m_TrackerMemberships.erase (membership);
			});
		std::lock_guard lock (m_TrackerRegistryMutex);
		auto trackers = m_Trackers;
		auto slots = m_TrackerSlots;
		for (const auto & tier : edit->tiers)
			for (const auto & url : tier)
			{
				const auto slot = ResolveTrackerSlotLocked (url, false, true, trackers, slots);
				if (!slot || slots[*slot].references == std::numeric_limits<uint32_t>::max ()
					|| std::ranges::find (edit->slots, *slot) != edit->slots.end ())
					return { false, "duplicate tracker or registry full", id };
				if (std::get<0> (trackers[*slot]).to_string () == edit->primary)
					edit->primaryID = static_cast<int> (*slot);
				AcquireTrackerSlotReference (slots, *slot);
				edit->slots.push_back (*slot);
			}
		if (!edit->primary.empty () && edit->primaryID < 0) return { false, "missing primary tracker", id };
		boost::asio::post (GetDiskIOService (),
			[owner = std::weak_ptr<TorrentsTunnel> (self), generation = m_TransferGeneration.load (), edit,
				content = std::move (content)]
			{
				bool saved = false;
				try
				{
					auto live = owner.lock ();
					if (live && !live->m_Stopping && generation == live->m_TransferGeneration.load ())
						saved = live->SaveTorrentFile (edit->owner, content);
				}
				catch (...)
				{
					saved = false;
				}
				edit->outcome.store (saved ? 1 : -1);
			});
		m_Trackers.swap (trackers);
		m_TrackerSlots.swap (slots);
		m_TrackerEdit = std::move (edit);
		rollback.dismiss ();
		return { true, "tracker persistence queued", id };
	}

	void TorrentsTunnel::PublishTrackerEdit (bool abort)
	{
		if (!m_TrackerEdit) return;
		const auto result = m_TrackerEdit->outcome.load ();
		if (!abort && !result) return;
		auto edit = std::move (m_TrackerEdit);
		auto & torrent = *edit->owner;
		const auto hash = torrent.GetInfoHash ();
		ResetTrackerPolicy (hash);
		auto current = m_TrackerMemberships.find (hash);
		if (!abort && !torrent.IsRemoved () && FindTorrent (hash) == edit->owner
			&& current != m_TrackerMemberships.end ())
		{
			if (result > 0)
			{
				torrent.m_TrackerTiers.swap (edit->tiers);
				torrent.m_Announce.swap (edit->primary);
				torrent.SetHasExplicitTrackers (true);
				torrent.SetAnnounceTrackerID (edit->primaryID);
				current->second.swap (edit->slots);
				for (auto slot : edit->slots)
					if (std::ranges::find (current->second, slot) == current->second.end ())
						torrent.ForgetTracker (slot);
			}
			torrent.m_LastTrackerEdit = torrent.m_TrackerRevision;
			torrent.m_TrackerEditFailed = result < 0;
			torrent.m_TrackerRevision = NextPageRevision ();
			if (current->second.empty ()) m_TrackerMemberships.erase (current);
		}
		for (auto slot : edit->slots) ReleaseTrackerSlot (slot);
	}

	namespace
	{
		bool SameCatalogEndpoint (const i2p::http::URL & a, const i2p::http::URL & b)
		{
			const auto port = [] (const auto & url)
			{ return url.port ? url.port : (url.schema == "http" ? 80 : DATAGRAM_TRACKER_DEFAULT_PORT); };
			const auto fold = [] (char c) { return c >= 'A' && c <= 'Z' ? c + 32 : static_cast<int> (c); };
			return a.schema == b.schema && a.path == b.path && port (a) == port (b)
				&& std::ranges::equal (a.host, b.host, std::ranges::equal_to { }, fold, fold);
		}

		bool CatalogNumber (std::string_view input, uint64_t & number)
		{
			if (input.empty () || (input.size () > 1 && input.front () == '0')) return false;
			const auto end = input.data () + input.size ();
			const auto parsed = std::from_chars (input.data (), end, number);
			return parsed.ec == std::errc { } && parsed.ptr == end;
		}

		std::string_view CatalogToken (std::string_view & line)
		{
			const auto end = line.find (' ');
			if (end == std::string_view::npos) return { };
			const auto token = line.substr (0, end);
			line.remove_prefix (end + 1);
			return token;
		}
	}

	bool TorrentsTunnel::ResolveCatalogTracker (std::string & endpoint, bool privateTorrent) const
	{
		if (endpoint.empty () || m_StartupRecoveryPending || m_CatalogWrite) return false;
		if (endpoint.front () == '@')
		{
			const std::string_view token (endpoint);
			const auto colon = token.find (':');
			uint64_t id = 0, revision = 0;
			if (colon == std::string_view::npos || !CatalogNumber (token.substr (1, colon - 1), id)
				|| !CatalogNumber (token.substr (colon + 1), revision) || !revision || revision != m_CatalogRevision)
				return false;
			const auto found = std::ranges::find (m_Catalog, id, &TrackerCatalogEntry::id);
			if (found == m_Catalog.end ()) return false;
			endpoint = found->endpoint;
		}
		const i2p::http::URL url (endpoint);
		if (!IsI2PTrackerURL (url)) return false;
		// Exact endpoint policy also applies to manually typed URLs.
		// An unrelated path on the same host is a different tracker.
		for (const auto & entry : m_Catalog)
			if (SameCatalogEndpoint (url, i2p::http::URL (entry.endpoint)))
				return entry.scope == "manual" || (entry.scope == "private") == privateTorrent;
		if (privateTorrent)
		{
			std::lock_guard lock (m_TrackerRegistryMutex);
			for (size_t i = 0; i < m_TrackerSlots.size (); ++i)
				if (m_TrackerSlots[i].isCommon && SameCatalogEndpoint (url, std::get<0> (m_Trackers[i]))) return false;
		}
		return true;
	}

	std::optional<TorrentsTunnel::Catalog> TorrentsTunnel::ReserveCatalog (std::string_view input)
	{
		const bool legacy = input.starts_with ("v1\n");
		if (input.size () > 16384 || (!legacy && !input.starts_with ("v2\n"))) return std::nullopt;
		input.remove_prefix (3);
		Catalog slots;
		slots.reserve (16);
		auto rollback = i2p::modern::ScopeExit (
			[&]
			{
				for (const auto & entry : slots) ReleaseTrackerSlot (entry.slot);
			});
		while (!input.empty ())
		{
			const auto end = input.find ('\n');
			if (slots.size () == 16 || end == 0 || end > 448) return std::nullopt;
			auto endpoint = input.substr (0, end);
			input.remove_prefix (end + 1);
			uint64_t id = slots.size () + 1;
			if (!legacy && (!CatalogNumber (CatalogToken (endpoint), id) || !id || id > 16)) return std::nullopt;
			const auto scope = legacy ? std::string_view ("common") : CatalogToken (endpoint);
			const auto label = legacy ? "tracker-" + std::to_string (id) : std::string (CatalogToken (endpoint));
			if ((scope != "manual" && scope != "common" && scope != "private") || label.empty ()
				|| !IsValidTorrentMetaText (label, 48) || label.find_first_of ("@?#=:\t\r\n/\\") != std::string::npos
				|| endpoint.empty () || endpoint.size () > 384)
				return std::nullopt;
			// Reject C1 and Unicode direction/line controls before
			// a label can become part of a confirmation.
			for (size_t i = 0; i < label.size (); ++i)
			{
				const auto tail = std::string_view (label).substr (i);
				if ((tail.size () >= 2 && tail.starts_with ("\xC2") && static_cast<unsigned char> (tail[1]) <= 0xA0)
					|| tail.starts_with ("\xE2\x80") || tail.starts_with ("\xE2\x81")
					|| tail.starts_with ("\xEF\xBB\xBF") || tail.starts_with ("\xD8\x9C"))
					return std::nullopt;
			}
			i2p::http::URL url;
			if (!url.parse (endpoint) || !IsI2PTrackerURL (url) || url.hasquery || !url.frag.empty ()
				|| (url.path != "/announce" && url.path != "/") || url.to_string () != endpoint)
				return std::nullopt;
			for (const auto & entry : slots)
				if (entry.id == id || entry.label == label || entry.endpoint == endpoint
					|| (entry.scope != scope && SameCatalogEndpoint (url, i2p::http::URL (entry.endpoint))))
					return std::nullopt;
			if (scope != "common")
			{
				std::lock_guard lock (m_TrackerRegistryMutex);
				for (size_t i = 0; i < m_TrackerSlots.size (); ++i)
					if (m_TrackerSlots[i].isCommon && SameCatalogEndpoint (url, std::get<0> (m_Trackers[i])))
						return std::nullopt;
			}
			TrackerCatalogEntry entry { static_cast<size_t> (id), 0, std::string (scope), label,
				std::string (endpoint) };
			auto slot = ResolveTrackerSlot (endpoint, false, true);
			if (!slot || m_TrackerSlots[*slot].isCommon) return std::nullopt;
			entry.slot = *slot;
			AcquireTrackerSlot (*slot);
			slots.push_back (std::move (entry));
		}
		rollback.dismiss ();
		return slots;
	}

	void TorrentsTunnel::PublishCatalog (Catalog slots, bool saved)
	{
		if (saved)
		{
			m_Catalog.swap (slots);
			m_TrackerPolicyRevision.fetch_add (1, std::memory_order_acq_rel);
		}
		for (const auto & entry : slots) ReleaseTrackerSlot (entry.slot);
		m_CatalogError = !saved;
		m_CatalogRevision = NextPageRevision ();
	}

	TorrentCommandResult TorrentsTunnel::EditCatalog (const TorrentCommand & command)
	{
		if (m_StartupRecoveryPending || m_CatalogWrite || !m_CatalogRevision
			|| command.policyRevision != m_CatalogRevision)
			return { false, "refresh tracker catalog", 0, true };
		auto action = std::string_view (command.argument);
		if (action.size () > 460 || action.find_first_of ("\r\n") != std::string_view::npos)
			return { false, "invalid catalog action", 0 };
		uint64_t remove = m_Catalog.size (), replace = 0;
		std::string row;
		if (action.starts_with ("remove "))
		{
			if (!CatalogNumber (action.substr (7), remove) || remove >= m_Catalog.size ())
				return { false, "invalid catalog index", 0 };
		}
		else if (action.starts_with ("put ") || action.starts_with ("add "))
		{
			const bool named = action.starts_with ("put ");
			action.remove_prefix (4);
			if (named && (!CatalogNumber (CatalogToken (action), replace) || replace > 16))
				return { false, "invalid catalog ID", 0 };
			auto id = replace;
			if (!id)
			{
				for (id = 1;
					id <= 16 && std::ranges::find (m_Catalog, id, &TrackerCatalogEntry::id) != m_Catalog.end (); ++id)
				{
				}
			}
			else if (std::ranges::find (m_Catalog, id, &TrackerCatalogEntry::id) == m_Catalog.end ())
				return { false, "unknown catalog ID", 0 };
			row = std::to_string (id) + " ";
			if (!named) row += "common tracker-" + std::to_string (id) + " ";
			row.append (action).push_back ('\n');
		}
		else if (action != "reset")
			return { false, "invalid catalog action", 0 };
		std::string content = "v2\n";
		if (!row.empty () || action != "reset")
			for (size_t i = 0; i < m_Catalog.size (); ++i)
			{
				const auto & entry = m_Catalog[i];
				if (i == remove) continue;
				if (entry.id == replace)
					content += row;
				else
					content += std::to_string (entry.id) + " " + entry.scope + " " + entry.label + " " + entry.endpoint
						+ "\n";
			}
		if (!replace) content += row;
		auto self = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		if (!self) return { false, "session unavailable", 0 };
		auto outcome = std::make_shared<std::atomic<int>> (0);
		auto slots = ReserveCatalog (content);
		if (!slots) return { false, "invalid or full tracker catalog", 0 };
		auto rollback = i2p::modern::ScopeExit (
			[&]
			{
				for (const auto & entry : *slots) ReleaseTrackerSlot (entry.slot);
			});
		boost::asio::post (GetDiskIOService (),
			[owner = std::weak_ptr<TorrentsTunnel> (self), generation = m_TransferGeneration.load (), outcome,
				content = std::move (content)]
			{
				auto tunnel = owner.lock ();
				if (!tunnel || tunnel->m_Stopping || generation != tunnel->m_TransferGeneration.load ()) return;
				bool saved = false;
				try
				{
					std::string error;
					const auto path = std::filesystem::path (".openi2pd-state/catalog-v1");
					saved = tunnel->m_StorageWorker
						? tunnel->m_StorageWorker->ReplaceMetadata (
							  path, { reinterpret_cast<const uint8_t *> (content.data ()), content.size () }, error)
						: CreateDirectoriesWithinRootNoFollow (tunnel->m_TorrentsDir, path.parent_path ())
							&& WriteFileAtomicNoFollow (
								tunnel->m_TorrentsDir, path, content.data (), content.size (), error);
				}
				catch (...)
				{
					saved = false;
				}
				outcome->store (saved ? 1 : -1);
			});
		m_ReservedCatalog.swap (*slots);
		m_CatalogWrite = std::move (outcome);
		rollback.dismiss ();
		return { true, { }, 0 };
	}

	void TorrentsTunnel::RegisterTorrentTrackers (Torrent & torrent, bool initial)
	{
		const auto infoHash = torrent.GetInfoHash ();
		ResetTrackerPolicy (infoHash);
		// Reserve rollback bookkeeping before acquiring any slot. A failed
		// replacement must retain the incumbent membership and its counts.
		std::vector<size_t> acquired;
		acquired.reserve (MAX_NUM_TRACKERS);
		auto rollback = i2p::modern::ScopeExit (
			[&]
			{
				for (auto trackerID : acquired) ReleaseTrackerSlot (trackerID);
			});
		std::set<size_t> wanted;
		const auto acquire = [this, &wanted, &acquired] (std::string_view announce)
		{
			if (announce.empty ()) return;
			const auto slot = ResolveTrackerSlot (announce, false, true);
			if (slot && !wanted.contains (*slot))
			{
				AcquireTrackerSlot (*slot);
				acquired.push_back (*slot); // Capacity was reserved above.
				if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::WantedNode);
				wanted.insert (*slot);
			}
		};
		if (initial && !torrent.IsPrivate () && !torrent.HasExplicitTrackers () && torrent.GetAnnounce ().empty ()
			&& torrent.GetTrackerTiers ().empty ())
		{
			// Snapshot defaults exactly once, including an empty
			// catalog. RPC updates cannot expand an existing swarm.
			std::lock_guard lock (m_TrackerRegistryMutex);
			for (size_t slot = 0; slot < m_TrackerSlots.size (); ++slot)
				if (m_TrackerSlots[slot].isCommon
					|| std::ranges::any_of (m_Catalog,
						[slot] (const auto & entry) { return entry.scope == "common" && entry.slot == slot; }))
				{
					wanted.insert (slot);
					AcquireTrackerSlotReference (m_TrackerSlots, slot);
					acquired.push_back (slot);
				}
		}
		acquire (torrent.GetAnnounce ());
		for (const auto & tier : torrent.GetTrackerTiers ())
			for (const auto & announce : tier) acquire (announce);

		if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::MembershipVector);
		std::vector<size_t> replacement (wanted.begin (), wanted.end ());
		auto previous = m_TrackerMemberships.find (infoHash);
		if (previous != m_TrackerMemberships.end ())
		{
			// Swap cannot allocate; replacement now owns the retired counts.
			previous->second.swap (replacement);
			rollback.dismiss ();
			for (auto trackerID : replacement)
			{
				if (!wanted.contains (trackerID)) torrent.ForgetTracker (trackerID);
				ReleaseTrackerSlot (trackerID);
			}
			if (previous->second.empty ()) m_TrackerMemberships.erase (previous);
		}
		else if (!replacement.empty ())
		{
			if (m_RegistryCheckpointForTesting) m_RegistryCheckpointForTesting (RegistryCheckpoint::MembershipNode);
			m_TrackerMemberships.emplace (infoHash, std::move (replacement));
			rollback.dismiss ();
		}
		torrent.m_TrackerRevision = NextPageRevision ();
	}

	void TorrentsTunnel::ReleaseTorrentTrackers (const Torrent::InfoHash & infoHash)
	{
		ResetTrackerPolicy (infoHash);
		auto it = m_TrackerMemberships.find (infoHash);
		if (it == m_TrackerMemberships.end ()) return;
		for (auto trackerID : it->second) ReleaseTrackerSlot (trackerID);
		m_TrackerMemberships.erase (it);
	}

	void TorrentsTunnel::SendDHTPingQuery (const i2p::data::IdentHash & toIdent, uint16_t toPort)
	{
		std::weak_ptr<TorrentsTunnel> owner = std::static_pointer_cast<TorrentsTunnel> (weak_from_this ().lock ());
		boost::asio::post (GetService (),
			[owner, generation = m_TransferGeneration.load (), toIdent, toPort] ()
			{
				auto self = owner.lock ();
				if (!self || self->m_Stopping || generation != self->m_TransferGeneration.load ()) return;
				if (self->m_DHT) self->m_DHT->SendPingQuery (toIdent, toPort);
			});
	}
}
}

#endif // NO_TORRENTS
