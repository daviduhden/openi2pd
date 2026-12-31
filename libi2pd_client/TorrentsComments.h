/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsComments.
 *
 * Declares the ut_comment codec and the per-torrent local comment
 * store, including count/size limits, hidden-entry retention and
 * versioned local-state persistence helpers.
 *
 */

#ifndef TORRENTS_COMMENTS_H__
#define TORRENTS_COMMENTS_H__

#ifndef NO_TORRENTS
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace i2p::torrents
{
inline constexpr std::string_view COMMENT_EXTENSION_NAME = "ut_comment";
inline constexpr size_t MAX_COMMENT_COUNT = 256;
// A reply may describe all 256 stored entries (Java CommentSet.MAX_SIZE).
// The reply encoder still trims entries to MAX_COMMENT_MESSAGE_BYTES.
inline constexpr size_t MAX_COMMENT_MESSAGE_COUNT = MAX_COMMENT_COUNT;
// Java ExtensionHandler defaults a request without "num" to 20; native
// mirrors that only for a missing field, while outgoing requests ask for
// the bounded remaining store capacity up to MAX_COMMENT_COUNT.
inline constexpr size_t DEFAULT_COMMENT_REQUEST_COUNT = 20;
// Java's peer connection rejects an extension payload above 16482 bytes
// (MAX_MSG_SIZE 16484 minus the type and extension-ID bytes).
inline constexpr size_t MAX_COMMENT_MESSAGE_BYTES = 16484 - 2; // Java MAX_MSG_SIZE minus type+extension ID
inline constexpr size_t MAX_COMMENT_OWNER_UNITS = 32;
inline constexpr size_t MAX_COMMENT_TEXT_UNITS = 512;
inline constexpr size_t MAX_COMMENT_TEXT_TOTAL_UNITS = 4096;
inline constexpr size_t MAX_COMMENT_PER_OWNER = 8;
inline constexpr size_t MAX_COMMENT_HIDDEN_COUNT = 64;
// An empty owner carries no stable label to attribute, so anonymous
// entries get a separate, smaller visible budget instead of escaping
// the per-pseudonym cap. Hidden entries stay for deduplication but
// count toward neither budget.
inline constexpr size_t MAX_COMMENT_ANONYMOUS_VISIBLE = 16;
// ut_comment admission. The ingress window still allows 8 messages per
// minute and a message may carry up to 256 entries, so the store needs
// an explicit entry budget per connection and per torrent; without it
// one peer could flush the 256-entry store in two minutes and reset the
// budget by reconnecting. Both budgets are fixed, non-sliding windows
// and neither replaces the 256-entry/4096-unit/64-hidden store limits.
inline constexpr size_t MAX_COMMENT_ENTRIES_PER_CONNECTION_WINDOW = 40;
inline constexpr size_t MAX_COMMENT_ENTRIES_PER_TORRENT_WINDOW = 80;
inline constexpr uint64_t COMMENT_ENTRY_WINDOW = 60; // in seconds
// A local mutation (add, hide, moderation restore) is worth an
// immediate request once the store revision changed, but never faster
// than the minimum interval: RefreshComments() runs once per connection
// for every local mutation, so a burst of edits must coalesce. An
// unchanged revision keeps the periodic cadence.
inline constexpr uint64_t COMMENT_REQUEST_MIN_INTERVAL = 10; // in seconds
inline constexpr uint64_t COMMENT_REQUEST_PERIODIC_INTERVAL = 600; // in seconds
// Complete public seeds may dial tracker/PEX/DHT candidates only to
// discover comments. Java PeerCoordinator uses a 12-hour window and
// stops probing after ten connected peers without ut_comment support.
inline constexpr uint64_t COMMENT_DISCOVERY_INTERVAL = 12 * 60 * 60; // in seconds
inline constexpr uint32_t MAX_COMMENT_UNSUPPORTED_PROBES = 10;

// Fixed-window admission counter for comment entries. Pure and
// clock-parameterised so the regression test can pin the boundaries
// without a connection or a timer. The owner supplies the storage and
// the clock; no locking is performed. A zero count always succeeds
// without consuming the window, and a backwards clock never restarts it
// (that would hand out a second full budget).
struct CommentAdmissionWindow
{
	uint64_t start = 0; // monotonic seconds
	size_t admitted = 0;
	constexpr bool Admit (size_t count, size_t cap, uint64_t nowSeconds)
	{
		if (!count) return true;
		if (!nowSeconds || count > cap) return false;
		// Fixed window: it restarts exactly at start + COMMENT_ENTRY_WINDOW
		// and the comparison cannot wrap for a real monotonic clock.
		if (!start || nowSeconds >= start + COMMENT_ENTRY_WINDOW)
		{
			start = nowSeconds;
			admitted = 0;
		}
		if (count > cap - admitted) return false;
		admitted += count;
		return true;
	}
	constexpr size_t Remaining (size_t cap) const { return admitted >= cap ? 0 : cap - admitted; }
};
/// A comment's owner is an unauthenticated pseudonym, never an
/// identity. The stored time is epoch seconds; the wire timestamp is an
/// age in seconds.
struct TorrentComment
{
	std::string owner, text;
	uint8_t rating = 0;
	uint64_t time = 0;
	bool hidden = false;
	uint64_t localId = 0;
	bool local = false;
};
struct TorrentCommentMessage
{
	bool request = false;
	size_t requested = DEFAULT_COMMENT_REQUEST_COUNT;
	std::vector<TorrentComment> comments;
};
/// Decode a bounded ut_comment payload and convert ages using @a now.
/// Wire edge decisions: a missing request "num" defaults to 20, a
/// negative count rejects the message, a count above 256 is clamped and
/// `num=0` is a valid request for an empty reply. The optional request
/// `filter` hint is ignored regardless of its type, content or length,
/// like Java; only the overall MAX_COMMENT_MESSAGE_BYTES payload bound
/// and bencode structure apply. A reply list is decoded up to 256 valid
/// entries; additional entries are structurally consumed and ignored.
/// A negative age clamps to @a now and an age that would place the
/// comment before 2005 clamps to 1104537600 (Java Comment.TIME_OFFSET),
/// instead of underflowing to 0. Stored times remain Unix seconds and
/// content deduplication deliberately ignores timestamps, unlike Java's
/// four-hour/rating bucket equality, to prevent content replay.
/// @return nullopt for an invalid envelope; invalid individual
///         comment entries can be skipped so other usable entries in
///         the same message survive.
std::optional<TorrentCommentMessage> DecodeTorrentComments (std::string_view encoded, uint64_t now);
/// Encode a request with a bounded count (clamped to 256) and a 64-byte
/// empty filter hint. A count of zero is encoded verbatim.
std::string EncodeTorrentCommentRequest (size_t count = MAX_COMMENT_MESSAGE_COUNT);
/// Encode the newest valid, non-hidden comments (up to count, clamped to
/// 256), dropping older entries if the negotiated extension payload
/// would exceed MAX_COMMENT_MESSAGE_BYTES. An empty selection encodes a
/// valid empty reply dictionary; the peer handler still suppresses
/// sending an empty reply, matching Java.
std::string EncodeTorrentComments (
	const std::vector<TorrentComment> & comments, uint64_t now, size_t count = MAX_COMMENT_MESSAGE_COUNT);
/// One in-memory store per torrent; the caller serializes access.
/// Hidden entries remain for deduplication, so peers cannot immediately
/// undo local moderation. This class performs no IO or author
/// verification.
///
/// Deduplication compares normalized owner/text without rewriting
/// stored text: ASCII whitespace is trimmed/collapsed and
/// U+200B/U+200C/U+200D/U+FEFF are ignored. Rating is not part of the
/// key, so replay cannot re-rate the same normalized text. The same
/// normalized owner key defines anonymous entries (a whitespace or
/// zero-width-only label is anonymous) and per-pseudonym quotas, and
/// rating aggregation counts one vote per normalized owner.
///
/// Rating aggregation is intentionally native-compatible with the
/// existing tests: a visible local rating is included and takes
/// precedence over peer ratings with the same normalized owner;
/// anonymous peer entries have no stable label and each count. Java
/// CommentSet keeps the local rating separately from the peer average.
///
/// Private torrents reject enabling or mutating comments through this
/// store; SetPrivate() also disables an already-granted exchange.
class TorrentCommentStore
{
public:
	void SetPrivate (bool isPrivate)
	{
		if (m_Private == isPrivate) return;
		m_Private = isPrivate;
		if (m_Private && m_Enabled)
		{
			m_Enabled = false;
			++m_Revision;
		}
	}
	bool IsPrivate () const { return m_Private; }
	void SetEnabled (bool enabled)
	{
		if (enabled && m_Private) return;
		if (m_Enabled != enabled)
		{
			m_Enabled = enabled;
			++m_Revision;
		}
	}
	uint64_t Revision () const { return m_Revision; }
	bool IsEnabled () const { return m_Enabled; }
	static constexpr uint8_t Text = 1, Ratings = 2, Both = Text | Ratings;
	struct Presentation
	{
		std::vector<TorrentComment> rows;
		size_t votes = 0;
		double average = 0;
	};
	/// Service thread only. Local presentation does not change
	/// the exchange grant or the revision observed by peers.
	bool SetView (uint8_t mask)
	{
		if (mask > Both) return false;
		m_View = mask;
		return true;
	}
	uint8_t View () const { return m_View; }
	/// Copy only the rows allowed for local administration.
	/// Ratings alone return aggregates without names or IDs.
	Presentation Present () const;
	/// Refusal preserves retained comments, IDs and the revision.
	/// Ingress budgets are charged independently by the peer.
	bool Add (TorrentComment comment);
	/// Service thread only. Revise a visible local entry. Zero
	/// withdraws its vote. Disabled and foreign entries fail closed.
	bool SetLocalRating (uint64_t id, uint8_t rating);
	// Same normalized-key predicate Add uses, including hidden entries.
	// Callers that charge an admission budget call this first so a
	// duplicate replay cannot consume another peer's share of it.
	bool IsDuplicate (const TorrentComment & comment) const;
	bool Hide (size_t localIndex);
	bool HideId (uint64_t localId);
	/// Re-enable a hidden entry only when its normalized owner still has
	/// visible budget (8 named or 16 anonymous entries) and aggregate
	/// text fits. Private stores reject moderation mutations.
	bool UnhideId (uint64_t localId);
	std::vector<TorrentComment> Snapshot () const { return m_Comments; }
	// Stored-entry counts; visible = !hidden. They are plain field counts,
	// so a snapshot builder can expose them without iterating a copy.
	size_t VisibleCount () const;
	size_t HiddenCount () const;
	size_t LocalCount () const;
	/// Replace the store with decoded bounded state. Duplicate normalized
	/// (owner,text) keys are merged (first text/id retained, hidden/local
	/// flags and newest timestamp combined). Legacy visible state that
	/// exceeds a normalized owner quota is migrated by hiding the oldest
	/// excess entries beyond 8 per named owner or 16 anonymous entries;
	/// hidden retention remains capped at 64. Enabling is suppressed for
	/// private stores.
	bool Restore (bool enabled, const std::vector<TorrentComment> & comments);
	size_t RatingCount () const;
	double AverageRating () const;
	std::vector<TorrentComment> Visible () const;

private:
	// Returns true when at least one hidden entry was dropped.
	bool TrimHidden ();
	void RetireOtherVotes (uint64_t keep);
	uint64_t m_Revision = 0;
	uint64_t m_NextId = 1;
	bool m_Enabled = false;
	bool m_Private = false;
	uint8_t m_View = Both;
	size_t m_TextUnits = 0; // visible text only
	std::vector<TorrentComment> m_Comments;
};
// Local state v1 means both views, v2 records a narrower view.
// See docs/torrent/local-state.md for downgrade behavior.
// Decode replaces the store only after full bounded validation: a
// structural error, an unknown version or a duplicate local id rejects
// the whole state, while a comment timestamp in the future (backwards
// clock or restored backup) is clamped to `now` and the entry is kept.
std::string EncodeTorrentCommentState (const TorrentCommentStore & store);
bool DecodeTorrentCommentState (std::string_view encoded, uint64_t now, TorrentCommentStore & store);
}
#endif // NO_TORRENTS
#endif
