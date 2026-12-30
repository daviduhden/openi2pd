/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsControl.
 *
 * Defines the bounded snapshot and command structures exchanged with
 * the TUI and IPC layer, together with magnet, I2P tracker-host, safe
 * torrent-file helpers and the pure comment-page slice used by
 * TORRENT-DETAIL. Fixed limits keep responses and control arguments
 * bounded even for hostile torrents.
 *
 */

#ifndef TORRENTS_CONTROL_H__
#define TORRENTS_CONTROL_H__

#include <cstddef>

namespace i2p::torrents
{
/// Local metainfo ceiling for control/startup file import, RPC
/// torrent-add, preview and delegated metadata persistence. BEP 9
/// peer exchange has a distinct Java-aligned ceiling.
inline constexpr size_t MAX_TORRENT_METADATA_SIZE = 8 * 1024 * 1024;
}

#ifndef NO_TORRENTS

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "Random.h"
#include "TorrentsComments.h"
#include "TorrentsState.h"

namespace i2p
{
namespace torrents
{
	// Upper bounds for one control snapshot. They keep both the snapshot
	// and the resulting TUI response bounded regardless of how many
	// records a torrent announces.
	inline constexpr size_t MAX_CONTROL_TORRENTS = 200;
	inline constexpr size_t MAX_CONTROL_FILES = 1000;
	inline constexpr size_t MAX_CONTROL_PEERS = 200;
	inline constexpr size_t MAX_CONTROL_TRACKERS = 100;
	inline constexpr size_t MAX_CONTROL_PAGE = 16;

	namespace detail
	{
		// Reserve zero for fresh reads and stay within Java long.
		// A random origin reduces collisions across daemon restarts.
		// The ordinal covers the full range once, even if the
		// visible revision passes the numeric boundary early.
		inline constexpr uint64_t MaxPageRevision = std::numeric_limits<int64_t>::max ();
		template <uint64_t Count = MaxPageRevision> class PageRevisionSequence
		{
			static_assert (Count > 0 && Count <= MaxPageRevision);

		public:
			/// Read both provider words synchronously. A throw
			/// prevents publication. All-zero output is valid.
			template <i2p::crypto::detail::RandomWordSource Word>
			explicit PageRevisionSequence (Word word)
				: m_Origin (ReadOrigin (word))
			{
			}

			/// Concurrent calls reserve distinct ordinals. No
			/// owner state is synchronized by this counter.
			/// Exhaustion permanently refuses further revisions.
			uint64_t Next ()
			{
				auto ordinal = m_Issued.load (std::memory_order_relaxed);
				while (ordinal < Count)
				{
					if (m_Issued.compare_exchange_weak (ordinal, ordinal + 1, std::memory_order_relaxed))
						return (m_Origin + ordinal) % Count + 1;
				}
				throw std::overflow_error ("torrent page revisions exhausted");
			}

		private:
			template <typename Word> static uint64_t ReadOrigin (Word & word)
			{
				const uint64_t high = word ();
				return ((high << 32) | word ()) % Count;
			}

			const uint64_t m_Origin;
			std::atomic<uint64_t> m_Issued { 0 };
		};
	}

	/// Allocate a process-local structural identity, never a security
	/// token. Compare for equality only. Initialization can throw on
	/// provider failure and is retried on the next independent call.
	inline uint64_t NextPageRevision ()
	{
		static detail::PageRevisionSequence<> sequence { i2p::crypto::RandomUInt32 };
		return sequence.Next ();
	}

	enum class PageSection
	{
		List,
		Files,
		Peers,
		Trackers,
		Detail,
		Session,
		WebSeeds
	};

	struct ControlPage
	{
		PageSection section = PageSection::List;
		int torrentId = 0;
		size_t offset = 0, limit = MAX_CONTROL_TORRENTS;
		uint64_t revision = 0;
		// Ordered lists carry a separate short-lived cursor.
		// Only the first request can supply a filter.
		uint64_t cursor = 0;
		std::string order { }, filter { };
		bool descending = false;
		// Nonempty only for an explicitly requested magnet preview.
		std::vector<uint32_t> magnetSlots { };
	};

	/// A stale ordered list has no rows and requires a new query.
	/// Other stale reads return the new collection's first page.
	/// The caller must discard previous rows before displaying it.
	struct ControlSlice
	{
		size_t total = 0, offset = 0, count = 0;
		uint64_t revision = 0;
		bool stale = false;
		uint64_t cursor = 0;

		static ControlSlice Read (const ControlPage & page, size_t total, uint64_t revision)
		{
			const bool stale = (page.revision && page.revision != revision) || (page.offset && !page.revision)
				|| (page.offset && page.offset >= total);
			const size_t offset = stale ? 0 : page.offset;
			const size_t cap = page.section == PageSection::List ? MAX_CONTROL_TORRENTS : MAX_CONTROL_PAGE;
			const size_t limit = page.limit && page.limit <= cap ? page.limit : cap;
			return { total, offset, total - offset < limit ? total - offset : limit, revision, stale };
		}

		bool Includes (size_t index) const { return index >= offset && index - offset < count; }
	};
	inline constexpr size_t MAX_CONTROL_FILE_BYTES = MAX_TORRENT_METADATA_SIZE;
	inline constexpr size_t MAX_CONTROL_ARGUMENT = 2048;
	// One TORRENT-DETAIL response emits at most this many comment records.
	// It must stay equal to
	// i2p::tui::MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST; the daemon
	// translation unit pins the equality with a static_assert.
	inline constexpr size_t MAX_COMMENT_PAGE = 16;
	inline constexpr std::chrono::milliseconds CONTROL_DEFAULT_TIMEOUT { 2000 };

	/// Typed administrative operations. The daemon-owned queue executes
	/// them on the torrent tunnel service thread; no raw engine pointer or
	/// arbitrary filesystem path crosses the boundary.
	///
	/// Start/Stop/Pause/Resume describe intent, not a queued state: Pause
	/// and Resume delegate to Stop and Start. `torrentId` selects a
	/// torrent, while session-wide variants
	/// (RemoveAll/StartAll/StopAll/ReannounceAll) ignore it. Recheck
	/// requires a paused torrent so the verification pass sees a stable
	/// data set.
	enum class TorrentCommandKind
	{
		Start,
		Stop,
		Pause,
		Resume,
		Reannounce,
		Remove,
		RemoveAll,
		Batch,
		StartAll,
		SetLimits,
		SetInbox,
		SetCatalog,
		SetIdle,
		Fetch,
		FetchCancel,
		FetchConfirm,
		SetPolicy,
		StopAll,
		ReannounceAll,
		AddTracker,
		RemoveTracker,
		EditTracker,
		Create,
		CancelCreate,
		CommentsEnable,
		CommentAdd,
		CommentHide,
		CommentUnhide,
		FilePriority,
		SetMetaComment,
		SetCreatedBy,
		AddMagnet,
		AddFile,
		// Re-hashes local data with the storage service before publishing
		// availability again. Exposed as TORRENT-RECHECK; the torrent must be
		// paused so the verification pass has a stable data set.
		Recheck,
		SetStartup
	};

	struct TorrentFileInfo
	{
		std::string name;
		uint64_t length;
		uint64_t completed;
		int priority = 1;
	};

	struct TorrentPeerInfo
	{
		std::string ident;
		std::string client;
		std::string flags;
		double progress;
		uint64_t downRate;
		uint64_t upRate;
	};

	/// Redacted BEP 19 authority. Slots start at one and belong
	/// to the current torrent policy revision.
	struct TorrentWebSeedInfo
	{
		uint32_t slot = 0;
		std::string host;
		uint64_t retrySeconds = 0;
	};

	struct TorrentTrackerInfo
	{
		std::string announce;
		int tier = -1; // -1 = common/default endpoint, otherwise announce-list tier
		uint32_t slot = 0; // One-based, valid only with trackerRevision.
		bool primary = false;
		bool shareable = false;
		int peers;
		int seeders;
		int leechers;
		std::string lastResult;
		uint64_t lastAnnounce;
		uint64_t nextAnnounce;
	};

	/// Per-instance local check. Generation zero means no pass yet.
	/// A terminal short count indicates an interrupted pass.
	struct TorrentVerification
	{
		uint64_t generation = 0;
		uint32_t total = 0, checked = 0, invalid = 0, errors = 0;
		bool active = false;
		/// Bounded progress only. Never grants serving authority.
		double Fraction () const { return total ? static_cast<double> (checked) / total : 0.0; }
	};

	/// One torrent row of a control snapshot. `status` is the engine's
	/// stable English token (see the status mapping in TorrentsTunnel);
	/// clients may localize it for display but must not parse translated
	/// text. `wantedSize` is the selected-file total while `totalSize`
	/// stays the whole metainfo, so a skipped selection is visible;
	/// percent/ETA follow the selected set.
	struct TorrentInfo
	{
		int id;
		std::string name;
		std::string status;
		std::string error;
		std::string hash;
		std::string magnet;
		std::string metaComment;
		std::string createdBy;
		uint64_t totalSize;
		// Selected-file total (priority > 0). totalSize remains the complete
		// metainfo length so the UI can distinguish skipped bytes.
		uint64_t wantedSize = 0;
		uint64_t have;
		uint64_t downloaded;
		uint64_t uploaded;
		uint64_t downRate;
		uint64_t upRate;
		int peers;
		// Per-torrent connection limit enforced by the engine.
		int maxPeers = 0;
		int seeders;
		int leechers;
		double percent;
		std::optional<uint64_t> etaSeconds;
		bool privateTorrent = false;
		bool commentsEnabled = false;
		uint8_t commentView = 0;
		size_t commentCount = 0;
		// Presented comment classification over the whole filtered
		// vector (not only the page a client renders). An entry is hidden or
		// visible, and independently local or peer-supplied.
		size_t commentVisibleCount = 0;
		size_t commentHiddenCount = 0;
		size_t commentLocalCount = 0;
		size_t ratingCount = 0;
		double averageRating = 0;
		std::string commentPersistenceError;
		std::vector<TorrentComment> comments;
		std::vector<TorrentFileInfo> files;
		std::vector<TorrentPeerInfo> peerDetails;
		std::vector<TorrentTrackerInfo> trackers;
		// Whole payload verified, independent of file selection.
		bool swarmSeed = false;
		uint64_t policyRevision = 0;
		bool inOrder = false, historyEnabled = false, settingsPending = false;
		bool webEnabled = false, webActive = false;
		std::string webHost;
		uint32_t webSlot = 0, webTotal = 0;
		std::vector<TorrentWebSeedInfo> webSources { };
		uint64_t uploadedHistory = 0, activityHour = 0, addedHour = 0, completedHour = 0;
		uint64_t metadataUploaded = 0, metadataRejected = 0;
		bool recoveryHeld = false;
		TorrentVerification verification;
		uint64_t trackerRevision = 0, lastTrackerEdit = 0;
		bool trackerPending = false, trackerError = false;
	};

	struct InboxPreview
	{
		std::string hash;
		uint64_t length = 0;
		bool privateTorrent = false;
	};

	/// ID survives catalog edits. Slot is an internal registry lease.
	struct TrackerCatalogEntry
	{
		size_t id = 0, slot = 0;
		std::string scope, label, endpoint;
	};

	struct TorrentSessionInfo
	{
		uint64_t downloaded;
		uint64_t uploaded;
		int active;
		int paused;
		uint32_t downloadKiB = 0, uploadKiB = 0;
		uint32_t uploadSlots = 0, activeUploadSlots = 0;
		uint64_t protocolRejected = 0, protocolWindowSeconds = 0;
		// Totals cover all retained torrents, independent of paging.
		// Both effective bounds are zero for an empty session.
		uint64_t metadataUploaded = 0, metadataRejected = 0;
		int minEffective = 0, maxEffective = 0;
		uint64_t limitsRevision = 0;
		/// Pending writes leave the active policy and origin intact.
		bool limitsPending = false, limitsError = false, limitsPersisted = false, limitsClamped = false;
		bool limitsConfigured = true;
		TorrentStartupPolicy startup;
		uint64_t startupRevision = 0, startupRemainingSeconds = 0;
		bool historyDefault = false;
		bool startupPending = false, startupError = false;
		uint64_t inboxRevision = 0;
		bool inboxEnabled = false, inboxError = false, inboxFull = false;
		std::vector<InboxPreview> inbox { };
		uint64_t catalogRevision = 0;
		std::vector<TrackerCatalogEntry> catalog { };
		bool catalogPending = false, catalogError = false;
		uint64_t idleRevision = 0;
		bool idleEnabled = false, idleAvailable = false;
		std::string demand = "active";
	};

	struct TorrentCreationInfo
	{
		uint64_t job = 0;
		bool pending = false;
		bool success = false;
		int torrentId = 0;
		std::string message;
		uint64_t bytesDone = 0, totalBytes = 0, filesDone = 0, totalFiles = 0;
	};

	/// Public preview. The resource path and staged bytes stay private.
	struct TorrentImportInfo
	{
		uint64_t job = 0, bytes = 0, payload = 0;
		std::string phase = "idle", host, hash;
	};

	struct TorrentDhtInfo
	{
		bool supported;
		int numNodes;
		int numBuckets;
		int numTorrents;
		int numHeardFrom;
		int numFailedPeers;
	};

	/// Immutable, value-owning view of one tunnel for the TUI/RPC/Android
	/// clients. Every nested vector is capped by the MAX_CONTROL_* bounds,
	/// so a snapshot can be serialized without consulting the engine
	/// again; it holds no engine pointers and remains valid after the
	/// torrent is mutated or removed.
	struct TorrentsSnapshot
	{
		ControlSlice page;
		// Detail pages have a separate file, peer or tracker revision.
		// A storage picker needs the list revision that selected the row.
		uint64_t listRevision = 0;
		bool magnetTooLong = false;
		std::string tunnelName;
		std::vector<TorrentInfo> torrents;
		TorrentSessionInfo session;
		TorrentDhtInfo dht;
		TorrentCreationInfo creation;
		TorrentImportInfo fetch;
		// Session-wide connection limits, reported so a client never has to
		// guess the engine bound.
		int maxPeersPerTorrent = 0;
		int maxTotalPeers = 0;
	};

	/*
	 * One bounded page of the retained comment snapshot.
	 *
	 * `TORRENT-DETAIL` returns the newest records first (the snapshot is
	 * sorted by time and local id) and emits at most MAX_COMMENT_PAGE
	 * records per response. The slice below is pure: it never mutates the
	 * snapshot and never fails, so a client asking beyond the retained
	 * records receives an empty page with a truthful `total` rather than
	 * an error.
	 */
	struct CommentPageBounds
	{
		size_t offset = 0; // index of the first emitted record
		size_t limit = MAX_COMMENT_PAGE; // effective page size
		size_t count = 0; // records emitted by this page
		size_t total = 0; // records retained in the snapshot
		bool truncated = false; // further older records exist beyond this page
	};

	inline CommentPageBounds SliceCommentPage (size_t total, size_t offset, size_t limit)
	{
		CommentPageBounds bounds;
		bounds.total = total;
		bounds.limit = limit < 1 ? 1 : (limit > MAX_COMMENT_PAGE ? MAX_COMMENT_PAGE : limit);
		bounds.offset = offset > total ? total : offset;
		const size_t remaining = total - bounds.offset;
		bounds.count = bounds.limit < remaining ? bounds.limit : remaining;
		bounds.truncated = bounds.offset + bounds.count < total;
		return bounds;
	}

	/// One typed command with its bounded operands. `argument` carries the
	/// kind-specific string (comment text, tracker URL, file priority,
	/// comment page fields, magnet URI or local .torrent path); magnet and
	/// file arguments are length-checked at the tunnel entry
	/// (MAX_CONTROL_ARGUMENT), and every other producer must keep its
	/// value bounded too. The create-only fields are used by
	/// TorrentCommandKind::Create and ignored elsewhere. Nothing here is a
	/// pointer into engine state, so a command can outlive its producer.
	struct TorrentCommand
	{
		// The explicit constructor keeps the common four-field control
		// command free of -Wmissing-field-initializers diagnostics while
		// leaving the creation-only fields at their safe defaults.
		TorrentCommand (
			TorrentCommandKind kind_, int torrentId_ = 0, bool deleteFiles_ = false, std::string argument_ = { })
			: kind (kind_)
			, torrentId (torrentId_)
			, deleteFiles (deleteFiles_)
			, argument (std::move (argument_))
		{
		}

		TorrentCommandKind kind;
		uint64_t fileRevision = 0;
		std::vector<std::pair<uint32_t, uint32_t>> filePriorities { };
		bool fileFolder = false;
		// Slot zero adds. Tier zero preserves position.
		uint32_t trackerSlot = 0, trackerTier = 0;
		bool trackerPrimary = false, trackerDelete = false;
		uint64_t listRevision = 0;
		std::vector<int> selected { };
		uint64_t policyRevision = 0;
		uint32_t downloadKiB = 0, uploadKiB = 0, uploadSlots = 0;
		// Zero preserves the existing cap for legacy rate edits.
		uint32_t maxPeersPerTorrent = 0;
		bool persistLimits = false;
		TorrentStartupPolicy startup;
		int torrentId = 0;
		bool deleteFiles = false;
		std::string argument;
		size_t createPieceLength = 0;
		bool createPrivate = false;
		std::vector<std::vector<std::string>> createTrackers;
		/// Optional validated creation metadata (TORRENT-CREATE-V2/V3).
		std::string createComment;
		std::string createCreatedBy;
		/// Optional BEP 19 creation web seeds (TORRENT-CREATE-V3). The
		/// tunnel validates them at admission; private creation forbids
		/// non-empty lists.
		std::vector<std::string> createWebSeeds;
	};

	/// Result of a command: `success` covers acceptance, not completion of
	/// the background work it queued, and `message` is a short non-secret
	/// status.
	struct TorrentCommandResult
	{
		bool success;
		std::string message;
		int id;
		bool stalePage = false;
		// A batch may apply only a subset. IDs never include
		// a replacement instance from another list revision.
		std::vector<int> failed { };
		// Closed static tokens, one per ID in ascending order.
		// Acceptance never promises a durable write.
		std::vector<std::pair<int, std::string_view>> outcomes { };
		// Once claimed by the service, a missing reply cannot prove
		// cancellation. Preserve this across IPC without parsing prose.
		bool uncertain = false;
	};

	// True only for a lexical I2P host name ending in ".i2p". The suffix
	// check is case-insensitive and the host must not contain controls,
	// whitespace, path/query separators, credentials, a port or a
	// doubled dot. It does not resolve or validate label syntax beyond
	// that, so callers must still resolve the host through the I2P
	// AddressBook before opening a stream.
	bool IsI2PTrackerHost (std::string_view host);

	// Lower-case hexadecimal representation, using exactly two characters
	// per input byte. Used for torrent hashes and display magnets.
	std::string ToHexString (std::span<const uint8_t> data);

	// Percent-encodes one query value, keeping only RFC 3986 unreserved
	// characters. URL::create_query() does not encode values, so a peer id
	// or opaque tracker id containing reserved bytes must be encoded
	// first.
	std::string PercentEncodeQueryValue (std::string_view value);

	struct TorrentMagnet
	{
		std::array<uint8_t, 20> infoHash { };
		std::string name;
		std::vector<std::string> trackers;
	};

	/// Parse a bounded BEP 9 magnet or exactly 40 hexadecimal or
	/// 32 Base32 ASCII digits. Returns owned values or nullopt for
	/// malformed, conflicting or v2-only topics. Tracker hints are
	/// I2P-only. Bare inputs never carry hints or display names.
	std::optional<TorrentMagnet> ParseTorrentMagnet (std::string_view uri);

	class Torrent;
	/// Check an exact metainfo endpoint for public export. A
	/// display label or an implicit session tracker cannot grant
	/// permission to share a URL. Call on the service thread.
	bool CanShareTracker (const Torrent & torrent, std::string_view endpoint);

	/// Return an owned link only for verified public metainfo.
	/// The known payload length is included and the default omits
	/// trackers. Supply up to 16 explicitly selected endpoints for
	/// source hints. On the service thread, return empty on any
	/// refusal, setting tooLong only when the complete URI exceeds
	/// the import limit.
	std::string BuildTorrentMagnet (
		const Torrent & torrent, std::span<const std::string> trackers = { }, bool * tooLong = nullptr);

	// Reads a local .torrent file for TORRENT-ADD-FILE. The caller is the
	// daemon; the TUI never reads the file. A leaf observed by
	// symlink_status as a symlink or non-regular file, a non-.torrent
	// name, an empty file and a file larger than maxBytes are rejected.
	// The final open is by path, so a concurrent replacement between
	// status and open is not excluded by this helper. On failure a
	// human-readable reason is written to error.
	bool ReadTorrentFileBounded (
		const std::filesystem::path & path, size_t maxBytes, std::vector<uint8_t> & content, std::string & error);
}
}

#endif // NO_TORRENTS

#endif // TORRENTS_CONTROL_H__
