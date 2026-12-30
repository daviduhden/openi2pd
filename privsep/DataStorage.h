/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: typed runtime artifact storage.
 *
 * Declares the artifact-name/kind semantics, the validated target
 * predicate and the restart backoff shared by the isolated storage
 * clients, plus the data-storage worker entry point and its
 * generation-fenced client. The worker handles a fixed layout of
 * runtime artifacts and a closed set of private input classes.
 * It has no network capability. Other reads stay in the core.
 */
#ifndef I2PD_PRIVSEP_DATA_STORAGE_H
#define I2PD_PRIVSEP_DATA_STORAGE_H

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <stop_token>
#include <tuple>
#include <vector>

#include "../libi2pd/PersistentStorage.h"
#include "Protocol.h"

namespace i2p::privsep
{
static_assert (static_cast<uint8_t> (i2p::data::StorageArtifact::SybilReport) == DATA_STORAGE_LIST_KIND_SYBIL_REPORT,
	"sybil report list kind mismatch");
/* True for the artifact kinds this worker is allowed to own. */
bool IsKnownArtifactKind (uint8_t kind);
/*
 * Fixed per-kind directory, or "." for the root subscription file.
 * Sybil artifacts live below "sybil-analysis"; reports add the
 * "results" subdirectory returned by ArtifactSubdirectory.
 */
const char * ArtifactDirectory (i2p::data::StorageArtifact kind);
/* Fixed second directory component, or nullptr when absent. */
const char * ArtifactSubdirectory (i2p::data::StorageArtifact kind);

/*
 * Canonical artifact name validation.
 *
 * `RouterInfoCache` and `PeerProfile` accept exactly a canonical
 * 44-character I2P-base64 identity hash; `DestinationKeys` accepts a
 * canonical lower-case 52-character base32 identity, '.', and a
 * canonical decimal key type in 0..65535 (0 is ElGamal, which the core
 * still persists). Tags, identities and ETags use a canonical base32
 * hash. Index and subscription files use a fixed list.
 * Every kind rejects path separators, ':', NUL, "..",
 * an upper-case/invalid alphabet, non-canonical padding or trailing
 * bits. The check is a decode plus re-encode equality, so a name that
 * would map to a different file than the core's read path is refused
 * rather than repaired.
 *
 * A class 15 read may return PROFILE_CACHE_ABSENT only when the
 * validated profile root lacks the shard or the shard lacks the leaf.
 * The marker is reserved on disk. A refused read is never a new profile.
 */
bool IsCanonicalArtifactName (i2p::data::StorageArtifact kind, std::string_view name);

/*
 * Relative path of one artifact inside the delegated root. The layout
 * matches the core's existing readers. The legacy classes use
 * `netDb/r&lt;first&gt;/routerInfo-&lt;name&gt;.dat`,
 * `peerProfiles/p&lt;first&gt;/profile-&lt;name&gt;.txt` and
 * `destinations/&lt;name&gt;.dat`. Returns an empty string for an
 * unknown kind or a non-canonical name.
 */
std::string ArtifactRelativePath (i2p::data::StorageArtifact kind, std::string_view name);

/*
 * Target metadata gate used by both the write and the remove path of
 * the worker. A target may be replaced or deleted only when it is a
 * regular file, owned by the worker's effective uid and carrying
 * exactly one hard link. A directory, symlink, foreign-owned file or
 * hardlink is refused, never repaired.
 */
bool AcceptsArtifactTarget (bool isRegularFile, uint32_t targetUid, uint32_t currentUid, uint32_t linkCount);

/*
 * Exponential restart backoff for a storage client whose worker died.
 *
 * The policy is shared by the router-storage and data-storage clients
 * so both fail closed at the same rate: 250 ms doubling to a 30 s cap,
 * at most 8 consecutive unstable failures, then terminal failure until
 * the owner calls Start() again. One successfully configured generation
 * must answer an operation after 60 s before restoring the budget; time
 * spent waiting, spawning or configuring never counts as healthy service.
 * No member blocks; callers ask
 * CanAttempt() and schedule a new attempt when the clock passes
 * NextAttempt().
 * Every member takes the caller's `now` and touches no clock, thread or
 * descriptor, so it is also usable from a unit test with an injected
 * time.
 */
class StorageClientRestart
{
public:
	static constexpr unsigned MAX_ATTEMPTS = 8;
	static constexpr std::chrono::seconds STABLE_PERIOD { 60 };
	static constexpr std::chrono::milliseconds MIN_BACKOFF { 250 };
	static constexpr std::chrono::seconds MAX_BACKOFF { 30 };

	/* Forget every attempt and pending delay. */
	void Reset (std::chrono::steady_clock::time_point now) noexcept;
	/* Start measuring the current successfully configured generation. */
	void NoteReady (std::chrono::steady_clock::time_point now) noexcept;
	/*
	 * Credit a stable generation only after its validated operation reply.
	 * Returns true if the continuous ready interval restores the budget.
	 * Failure observation and setup replies must not call this method.
	 */
	bool NoteStable (std::chrono::steady_clock::time_point now) noexcept;
	/*
	 * Record one failed attempt and schedule the next one. Returns false
	 * when the consecutive failure budget is exhausted; the caller
	 * must then stop retrying.
	 */
	bool RecordFailure (std::chrono::steady_clock::time_point now) noexcept;
	/* True when the remaining budget and delay allow another attempt. */
	bool CanAttempt (std::chrono::steady_clock::time_point now) const noexcept;
	std::chrono::steady_clock::time_point NextAttempt () const noexcept { return m_NextAttempt; }
	unsigned Attempts () const noexcept { return m_Attempts; }
	std::chrono::milliseconds Backoff () const noexcept { return m_Backoff; }

private:
	unsigned m_Attempts = 0;
	std::chrono::milliseconds m_Backoff { MIN_BACKOFF };
	std::chrono::steady_clock::time_point m_ReadyAt { };
	std::chrono::steady_clock::time_point m_NextAttempt { };
	bool m_Ready = false;
};

/*
 * True when a reply belongs to the current worker generation and to the
 * request the client is still waiting for. A reply from a replaced
 * worker, or one for an already abandoned request, must be dropped
 * instead of being applied to a different operation.
 */
bool IsCurrentDataStorageReply (
	uint32_t replyGeneration, uint32_t replyRequestId, uint32_t currentGeneration, uint32_t inFlightRequestId);

/// A successful artifact write cannot acknowledge worker configuration.
/// The channel owner checks the descriptor and deadline separately.
[[nodiscard]] inline bool AcceptsDataStorageConfiguration (
	const Message & reply, uint32_t generation, uint32_t requestId)
{
	if (reply.type != MessageType::DataStorageReply || !requestId || reply.requestId != requestId) return false;
	const auto decoded = DecodeDataStorageReply (reply.payload);
	return decoded && std::get<0> (*decoded) == static_cast<uint8_t> (DataStorageStatus::Ok)
		&& std::get<1> (*decoded) == 0 && std::get<2> (*decoded) == generation;
}

/*
 * Generation-fenced client for the data-storage worker.
 *
 * Single-flight: one request at a time under a mutex, with monotonic
 * request ids and a 5 s per-request deadline. A send/receive failure
 * closes the channel. On platforms that permit respawn, the next
 * request after backoff starts a new worker, reconfigures it and bumps
 * the generation. An ambiguous in-flight write is never replayed: the
 * call that hit the failure returns false. Request-id exhaustion is a
 * local Busy refusal that leaves the channel usable.
 *
 * Start, Stop, ReadPrivate, Write and Remove serialize on the
 * same mutex. A second caller waits for the in-flight request without
 * interleaving two frames on the channel. LastStatus and Generation
 * read independent atomics. WorkerPid takes the same mutex as Stop
 * and may wait for a request. No diagnostic snapshot reserves a PID.
 * The client owns its root descriptor and child process. Stop also
 * runs in the destructor and releases both.
 */
class DataStorageClient
{
public:
	DataStorageClient ();
	~DataStorageClient ();
	DataStorageClient (const DataStorageClient &) = delete;
	DataStorageClient & operator= (const DataStorageClient &) = delete;

	/// Bind the directory for this session. A failed initial worker
	/// configuration releases the new descriptor, including on unwind.
	/// A running session retains its descriptor during automatic backoff.
	bool Start (const std::filesystem::path & root, std::string & error);
	void Stop ();
	/*
	 * Borrow the bytes for one publication. Destination keys and managed
	 * identities require an absent leaf. Only destination keys among
	 * these two classes admit an explicit removal request.
	 * One transaction deadline covers every chunk after worker startup.
	 * A stopped token cancels the operation
	 * cooperatively: before the send nothing happens, after the send the
	 * worker is told to abandon the request if it has not run yet, the
	 * reply is drained and the call returns false. An ambiguous write is
	 * never replayed, so a cancelled request may still have been applied.
	 */
	bool Write (i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes,
		std::stop_token token = { });
	bool Remove (i2p::data::StorageArtifact kind, std::string_view name, std::stop_token token = { });

	/*
	 * List Sybil report epochs newest-first under one transaction
	 * deadline. On success epochs is descending, truncated reports
	 * that newer valid entries exist beyond the 1024-entry reply cap.
	 * Failure clears both outputs. A stop token cancels cooperatively
	 * without replay; a malformed or uncorrelated reply retires the
	 * channel.
	 */
	bool ListReports (std::vector<uint64_t> & epochs, bool & truncated, std::stop_token token = { });

	/// Read a registered private input under one transaction deadline.
	/// Returns the exact byte count, or zero with output scrubbed.
	/// The caller owns output and must scrub it after use.
	size_t ReadPrivate (std::string_view name, std::span<char> output);

	/*
	 * Typed outcome of the most recent operation (diagnostics and
	 * tests). */
	DataStorageStatus LastStatus () const;
	/*
	 * Generation of the configured worker; 0 before the first
	 * successful Start. */
	uint32_t Generation () const;
	/*
	 * Owned child pid; retired children can await lifecycle reaping.
	 * Returns -1 when no child is owned; a positive pid does not imply
	 * that its channel is open or that the worker is ready.
	 */
	long WorkerPid () const;
	/*
	 * Injected clock for deterministic restart scheduling. Stop and
	 * destruction never consult it. A failure to schedule a retry
	 * closes the session until an explicit Start. */
	void SetClockForTesting (std::function<std::chrono::steady_clock::time_point ()> clock);
	/*
	 * Move the request-id counter. Exists so the exhaustion contract can
	 * be exercised deterministically; the counter is otherwise monotonic
	 * and is never reset by a restart or a Stop/Start cycle.
	 */
	void SetRequestIdForTesting (uint32_t nextRequestId);

private:
	struct Impl;
	std::unique_ptr<Impl> m_Impl;
};

/*
 * Validate the root identity, owner and mode and create the fixed 0700
 * directories before serving artifact operations. FreeBSD enters
 * Capsicum with the inherited root at fd 4 before receiving any frame.
 * A configuration acknowledgment requires the active sandbox.
 */
int RunDataStorageWorker (int fd, int inheritedRoot = -1);
}

#endif
