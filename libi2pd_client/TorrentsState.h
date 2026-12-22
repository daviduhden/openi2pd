/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded local torrent administration state codec.
 * Defines the versioned local snapshot (stopped flag, comments,
 * file priorities, ordering, transfer history and dates), the native
 * magnet stub and transfer limits independently of interoperable
 * torrent metainfo and piece-resume formats.
 */

#ifndef TORRENTS_STATE_H__
#define TORRENTS_STATE_H__
#ifndef NO_TORRENTS
#include <cstddef>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "TorrentsComments.h"

namespace i2p::torrents
{
inline constexpr size_t MAX_TORRENT_LOCAL_STATE_BYTES = 256 * 1024;
inline constexpr size_t MAX_TORRENT_MAGNET_STATE_BYTES = 16 * 1024;
/// Fixed startup-v1 leaf: version, pause flag, big-endian
/// minutes. Missing files preserve historical immediate recovery.
/// An unreadable or malformed file holds restored transfers.
struct TorrentStartupPolicy
{
	bool pause = false;
	uint16_t minutes = 0;
	bool operator== (const TorrentStartupPolicy &) const = default;
	/// Refuse delays over a day and ambiguous pause plus delay.
	std::string Encode () const;
	static std::optional<TorrentStartupPolicy> Decode (std::string_view data);
};

/// Native-only unresolved magnet v1. Hash names the record; display name
/// and ordered I2P tracker hints are not payload paths or credentials.
/// Encoding validates the name and deduplicated I2P tracker hints and
/// emits exactly five keys; decoding requires exact field consumption.
struct TorrentMagnetState
{
	std::array<uint8_t, 20> infoHash { };
	std::string name;
	std::vector<std::string> trackers;
	bool stopped = false;
};
/// Encode one bounded v1 record; invalid hints return empty with error.
std::string EncodeTorrentMagnetState (const TorrentMagnetState & state, std::string & error);
/// Decode one complete v1 record; failure leaves state unchanged.
bool DecodeTorrentMagnetState (std::string_view encoded, TorrentMagnetState & state, std::string & error);
/// Optional local telemetry. Restored totals only accumulate new
/// payload events. Neither reading nor saving adds session counters.
/// Record() ignores calls while disabled and saturates uploaded bytes;
/// activity, added and completed hours are epoch/3600 values.
struct TorrentHistory
{
	bool enabled = false;
	uint64_t uploaded = 0;
	uint64_t activityHour = 0;
	// Unknown dates remain zero across opt-in and migration.
	uint64_t addedHour = 0, completedHour = 0;

	void Record (uint64_t uploadBytes, uint64_t epochSeconds);
	bool operator== (const TorrentHistory &) const = default;
};

/// Administrative state kept separately from metainfo and resume
/// bitfields.
struct TorrentLocalState
{
	bool stopped = false;
	TorrentCommentStore comments;
	// Empty means default priorities; otherwise indexed by metainfo file
	// order. The caller checks the count against its specific torrent.
	std::vector<uint8_t> priorities;
	bool inOrder = false;
	TorrentHistory history;
};

/// Encode v1 when both options are off, v2 otherwise, or v3 once dated
/// history is present (added/completed hours). The local specification
/// and migration are in docs/torrent/local-state.md.
/// @param state Validated state snapshot to encode.
/// @param error Cleared on entry and set if validation or size checks
///              fail.
/// @return Encoded state, or an empty string on failure.
std::string EncodeTorrentLocalState (const TorrentLocalState & state, std::string & error);
/// Decode exactly one bounded v1, v2 or v3 dictionary, rejecting
/// unknown keys or version. Future hour fields are clamped or dropped
/// rather than rejecting the rest of the state.
/// @param encoded Bencoded dictionary, consumed only when it validates
///                completely.
/// @param now Local epoch seconds used when restoring comment
///            timestamps and clamping future history hours.
/// @param state Replaced only after the entire input passes validation.
/// @param error Cleared on entry and set on failure.
/// @return false for malformed, trailing or unsupported data; @a state
///         is then unchanged.
bool DecodeTorrentLocalState (std::string_view encoded, uint64_t now, TorrentLocalState & state, std::string & error);
}
#endif
#endif
