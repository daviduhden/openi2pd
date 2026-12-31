/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsComments.
 *
 * Encodes and decodes bounded ut_comment request/response messages
 * using peer-wire age timestamps, and maintains the per-torrent store
 * with normalized deduplication, hidden-entry retention, anonymous and
 * pseudonymous visible quotas and rating aggregation. Malformed frames
 * are rejected; an invalid entry is skipped without discarding a valid
 * entry from the same peer reply. Wire ages are applied relative to the
 * receive time with Java's 2005 epoch floor, and the persistence decoder
 * clamps a future timestamp to the local clock rather than discarding
 * the whole state. Content deduplication intentionally ignores the
 * timestamp (stricter than Java's four-hour bucket) so replay cannot
 * reinsert a hidden or differently rated comment.
 *
 */

#ifndef NO_TORRENTS
#include "TorrentsComments.h"
#include "Torrents.h"
#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <type_traits>
#include <utility>

namespace i2p::torrents
{
namespace
{
	// Java Comment.TIME_OFFSET is 2005-01-01T00:00:00Z. Native timestamps
	// remain Unix epoch seconds, but wire ages that would land before this
	// floor clamp to it, matching Java's Comment constructor.
	inline constexpr uint64_t COMMENT_TIME_EPOCH = 1104537600;
	// Validate UTF-8 and return Java-compatible UTF-16 code units, without
	// accepting surrogate encodings, overlong encodings or terminal
	// controls.
	size_t TextUnits (std::string_view text)
	{
		size_t units = 0;
		for (size_t i = 0; i < text.size ();)
		{
			auto ch = static_cast<unsigned char> (text[i++]);
			uint32_t cp = ch;
			size_t extra = 0;
			if (ch >= 0xC2 && ch <= 0xDF)
			{
				cp = ch & 31;
				extra = 1;
			}
			else if (ch >= 0xE0 && ch <= 0xEF)
			{
				cp = ch & 15;
				extra = 2;
			}
			else if (ch >= 0xF0 && ch <= 0xF4)
			{
				cp = ch & 7;
				extra = 3;
			}
			else if (ch >= 0x80)
				return static_cast<size_t> (-1);
			if (extra > text.size () - i) return static_cast<size_t> (-1);
			for (size_t j = 0; j < extra; ++j)
			{
				auto next = static_cast<unsigned char> (text[i++]);
				if ((next & 0xC0) != 0x80) return static_cast<size_t> (-1);
				cp = (cp << 6) | (next & 63);
			}
			if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10FFFF
				|| (cp >= 0xD800 && cp <= 0xDFFF) || cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
				return static_cast<size_t> (-1);
			units += cp >= 0x10000 ? 2 : 1;
			if (units > MAX_COMMENT_TEXT_UNITS * 4) return static_cast<size_t> (-1);
		}
		return units;
	}
	bool ValidText (std::string_view text, size_t maxUnits)
	{
		const auto units = TextUnits (text);
		return units != static_cast<size_t> (-1) && units <= maxUnits;
	}
	bool ValidComment (const TorrentComment & comment)
	{
		return comment.rating <= 5 && ValidText (comment.owner, MAX_COMMENT_OWNER_UNITS)
			&& ValidText (comment.text, MAX_COMMENT_TEXT_UNITS);
	}
	bool IsAsciiWhitespace (char ch)
	{
		return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
	}
	// Deduplication key for a stored owner/text. The stored value is never
	// rewritten; only the comparison ignores presentation-only
	// differences, so trailing/leading whitespace, collapsed whitespace
	// runs and zero-width characters cannot be used to replay the same
	// comment past the dedupe and per-owner/anonymous quotas.
	std::string CommentDedupeKey (std::string_view value)
	{
		std::string key;
		key.reserve (value.size ());
		bool pendingSpace = false;
		for (size_t i = 0; i < value.size ();)
		{
			const auto ch = static_cast<unsigned char> (value[i]);
			// U+200B/U+200C/U+200D and U+FEFF are invisible in every renderer
			// and have no legitimate use as a comment separator.
			if (ch == 0xE2 && i + 2 < value.size () && static_cast<unsigned char> (value[i + 1]) == 0x80
				&& (static_cast<unsigned char> (value[i + 2]) == 0x8B
					|| static_cast<unsigned char> (value[i + 2]) == 0x8C
					|| static_cast<unsigned char> (value[i + 2]) == 0x8D))
			{
				i += 3;
				continue;
			}
			if (ch == 0xEF && i + 2 < value.size () && value.compare (i, 3, "\xEF\xBB\xBF") == 0)
			{
				i += 3;
				continue;
			}
			++i;
			if (IsAsciiWhitespace (static_cast<char> (ch)))
			{
				// Trimming is implicit: a space is emitted only once real content
				// follows it, so neither leading nor trailing whitespace reaches
				// the key.
				if (!key.empty ()) pendingSpace = true;
				continue;
			}
			if (pendingSpace)
			{
				key.push_back (' ');
				pendingSpace = false;
			}
			key.push_back (static_cast<char> (ch));
		}
		return key;
	}
	// Visible quota check shared by Add and UnhideId. `ownerKey` is the
	// normalized pseudonym key; an empty key is the anonymous group.
	bool HasVisibleOwnerRoom (const std::vector<TorrentComment> & comments, const std::string & ownerKey)
	{
		const size_t cap = ownerKey.empty () ? MAX_COMMENT_ANONYMOUS_VISIBLE : MAX_COMMENT_PER_OWNER;
		size_t count = 0;
		for (const auto & existing : comments)
			if (!existing.hidden && CommentDedupeKey (existing.owner) == ownerKey && ++count >= cap) return false;
		return true;
	}
	bool Integer (const std::map<std::string_view, std::string_view> & fields, std::string_view key, int64_t & result)
	{
		auto found = fields.find (key);
		if (found == fields.end ()) return false;
		auto [value, len] = ExtractInteger (found->second);
		if (!len || len != found->second.size ()) return false;
		result = value;
		return true;
	}
}

std::optional<TorrentCommentMessage> DecodeTorrentComments (std::string_view encoded, uint64_t now)
{
	if (encoded.size () > MAX_COMMENT_MESSAGE_BYTES) return std::nullopt;
	auto [fields, len] = ExtractDictionary (encoded);
	int64_t type = -1;
	if (!len || len != encoded.size () || !Integer (fields, "msg_type", type)) return std::nullopt;
	TorrentCommentMessage message;
	if (type == 0)
	{
		message.request = true;
		int64_t count = DEFAULT_COMMENT_REQUEST_COUNT;
		if (fields.count ("num") && !Integer (fields, "num", count)) return std::nullopt;
		if (count < 0) return std::nullopt;
		// A Java peer may request up to CommentSet.MAX_SIZE (256); the reply
		// encoder enforces the 16 KiB wire budget independently.
		message.requested = std::min<uint64_t> (count, MAX_COMMENT_COUNT);
		// `filter` is an ignored optimisation hint: Java never reads it, and
		// its type, content and length must not invalidate an otherwise valid
		// request. The whole bencoded envelope is still structurally parsed
		// and bounded by MAX_COMMENT_MESSAGE_BYTES above, so the hint stays
		// bounded without a separate field rule.
		return message;
	}
	if (type != 1 || !fields.count ("comments")) return std::nullopt;
	auto list = fields.at ("comments");
	auto consumed = ParseList (list,
		[&] (std::string_view entry)
		{
			auto [values, size] = ExtractDictionary (entry);
			if (!size) return size; // structural: stop the list
			// Java may return up to MAX_COMMENT_COUNT entries and can include
			// a legacy entry that native considers invalid. Ignore that entry
			// rather than discarding every valid comment in the reply.
			if (message.comments.size () >= MAX_COMMENT_COUNT) return size;
			TorrentComment comment;
			int64_t rating = -1, age = -1;
			if (!Integer (values, "like", rating) || !Integer (values, "timestamp", age)) return size;
			for (auto key : { "owner", "text" })
			{
				auto it = values.find (key);
				if (it == values.end ()) return size;
				auto [text, n] = ExtractByteString (it->second);
				if (!n || n != it->second.size ()) return size;
				std::string & target = key == std::string_view ("owner") ? comment.owner : comment.text;
				target.assign (text);
				// Java normalizes CR/LF/TAB in comments to a single space. TAB is
				// a text separator in Java's CommentSet and a terminal control
				// here, so it is sanitized before validation. Other C0/DEL/C1
				// controls stay rejected by ValidText.
				for (char & ch : target)
					if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
			}
			// Java clamps ratings to 0..5, maps negative ages (future peer
			// clocks) to "now", and floors any timestamp before 2005 at the
			// Comment.TIME_OFFSET epoch. Integers outside Java's int range are
			// saturated rather than narrowed: wrapping an attacker-controlled
			// age into a small apparent age would only help spoof recency.
			comment.rating = static_cast<uint8_t> (std::clamp<int64_t> (rating, 0, 5));
			age = std::clamp<int64_t> (age, 0, std::numeric_limits<int32_t>::max ());
			const auto ageSeconds = static_cast<uint64_t> (age);
			const auto time = ageSeconds >= now ? uint64_t { 0 } : now - ageSeconds;
			comment.time = std::max (time, COMMENT_TIME_EPOCH);
			if (ValidComment (comment)) message.comments.push_back (std::move (comment));
			return size;
		});
	if (!consumed || consumed != list.size ()) return std::nullopt;
	return message;
}

std::string EncodeTorrentCommentRequest (size_t count)
{
	return CreateDictionary ({ { "filter", CreateByteString (std::string (64, '\0')) },
		{ "msg_type", CreateInteger (0) }, { "num", CreateInteger (std::min (count, MAX_COMMENT_COUNT)) } });
}

std::string EncodeTorrentComments (const std::vector<TorrentComment> & comments, uint64_t now, size_t count)
{
	std::vector<const TorrentComment *> selected;
	selected.reserve (comments.size ());
	for (const auto & comment : comments)
		if (!comment.hidden && ValidComment (comment)) selected.push_back (&comment);
	// Java publishes the newest N, not the first N inserted (reverse
	// chronological order). Equal receive times use a deterministic
	// local-id tie break instead of Java's rating/name/text ordering.
	std::sort (selected.begin (), selected.end (),
		[] (const TorrentComment * left, const TorrentComment * right)
		{
			if (left->time != right->time) return left->time > right->time;
			return left->localId > right->localId;
		});
	count = std::min (count, MAX_COMMENT_COUNT);
	if (selected.size () > count) selected.resize (count);
	std::vector<std::string> entries;
	entries.reserve (selected.size ());
	for (const auto * comment : selected)
	{
		auto age = now > comment->time ? now - comment->time : 0;
		age = std::min<uint64_t> (age, std::numeric_limits<int32_t>::max ());
		entries.push_back (CreateDictionary (
			{ { "like", CreateInteger (comment->rating) }, { "owner", CreateByteString (comment->owner) },
				{ "text", CreateByteString (comment->text) }, { "timestamp", CreateInteger (age) } }));
	}
	auto encode = [&] ()
	{ return CreateDictionary ({ { "comments", CreateList (entries) }, { "msg_type", CreateInteger (1) } }); };
	std::string encoded = encode ();
	// Java disconnects on an extension payload above 16482 bytes. Drop the
	// oldest selected entries until the frame fits rather than sending a
	// message the peer will reject.
	while (encoded.size () > MAX_COMMENT_MESSAGE_BYTES && !entries.empty ())
	{
		entries.pop_back ();
		encoded = encode ();
	}
	return encoded;
}

bool TorrentCommentStore::IsDuplicate (const TorrentComment & comment) const
{
	const auto owner = CommentDedupeKey (comment.owner);
	const auto text = CommentDedupeKey (comment.text);
	for (const auto & existing : m_Comments)
		if (CommentDedupeKey (existing.owner) == owner && CommentDedupeKey (existing.text) == text) return true;
	return false;
}

bool TorrentCommentStore::Add (TorrentComment comment)
{
	if (m_Private || !m_Enabled || !ValidComment (comment)
		|| m_NextId >= static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()))
		return false;
	// Content deduplication is independent of the rating and compares a
	// normalized key, so the same pseudonymous text cannot be replayed
	// with ratings 0..5 or with whitespace/zero-width padding. Hidden
	// entries stay in the comparison; only local moderation can release a
	// text again.
	if (IsDuplicate (comment)) return false;
	const auto textUnits = TextUnits (comment.text);
	if (textUnits == static_cast<size_t> (-1)) return false;
	// Bound one normalized pseudonym's share of the visible store, and
	// give anonymous entries (including whitespace/zero-width-only labels
	// whose normalized key is empty) their own smaller budget. Hidden
	// entries remain for dedupe but do not count toward either budget.
	if (!HasVisibleOwnerRoom (m_Comments, CommentDedupeKey (comment.owner))) return false;
	// Plan all evictions first. Protected rows may leave too little
	// room even after removing every visible peer entry.
	size_t retainedUnits = m_TextUnits;
	size_t victims = 0;
	const auto fits = [&] ()
	{
		return m_Comments.size () - victims < MAX_COMMENT_COUNT
			&& retainedUnits <= MAX_COMMENT_TEXT_TOTAL_UNITS - textUnits;
	};
	for (const auto & existing : m_Comments)
	{
		if (fits ()) break;
		if (existing.local || existing.hidden) continue;
		retainedUnits -= TextUnits (existing.text);
		++victims;
	}
	if (!fits ()) return false;
	// Grow before committing counters. With victims the vector
	// already has space after erasure and comment moves cannot throw.
	static_assert (
		std::is_nothrow_move_constructible_v<TorrentComment> && std::is_nothrow_move_assignable_v<TorrentComment>);
	for (auto it = m_Comments.begin (); victims;)
		if (it->local || it->hidden)
			++it;
		else
		{
			it = m_Comments.erase (it);
			--victims;
		}
	comment.hidden = false;
	comment.localId = m_NextId;
	m_Comments.push_back (std::move (comment));
	++m_NextId;
	m_TextUnits = retainedUnits + textUnits;
	if (m_Comments.back ().local && m_Comments.back ().rating) RetireOtherVotes (m_Comments.back ().localId);
	TrimHidden ();
	++m_Revision;
	return true;
}

void TorrentCommentStore::RetireOtherVotes (uint64_t keep)
{
	for (auto & entry : m_Comments)
		if (entry.local && !entry.hidden && entry.rating && entry.localId != keep)
		{
			// A bare vote has no text to retain in the feed.
			if (entry.text.empty ())
				entry.hidden = true;
			else
				entry.rating = 0;
		}
}

bool TorrentCommentStore::SetLocalRating (uint64_t id, uint8_t rating)
{
	if (m_Private || !m_Enabled || rating > 5) return false;
	for (auto & entry : m_Comments)
		if (entry.localId == id && entry.local && !entry.hidden)
		{
			if (!rating && entry.text.empty ()) return HideId (id);
			if (entry.rating == rating) return true;
			entry.rating = rating;
			if (rating) RetireOtherVotes (id);
			TrimHidden ();
			++m_Revision;
			return true;
		}
	return false;
}

bool TorrentCommentStore::Hide (size_t localIndex)
{
	if (m_Private || localIndex >= m_Comments.size ()) return false;
	bool changed = false;
	if (!m_Comments[localIndex].hidden)
	{
		const auto units = TextUnits (m_Comments[localIndex].text);
		if (units != static_cast<size_t> (-1)) m_TextUnits -= std::min (m_TextUnits, units);
		changed = true;
	}
	m_Comments[localIndex].hidden = true;
	// Trimming can drop another hidden entry, which is a content change
	// even when this entry was already hidden.
	if (TrimHidden ()) changed = true;
	if (changed) ++m_Revision;
	return true;
}

bool TorrentCommentStore::HideId (uint64_t id)
{
	if (m_Private) return false;
	for (auto & comment : m_Comments)
		if (comment.localId == id)
		{
			bool changed = false;
			if (!comment.hidden)
			{
				const auto units = TextUnits (comment.text);
				if (units != static_cast<size_t> (-1)) m_TextUnits -= std::min (m_TextUnits, units);
				changed = true;
			}
			comment.hidden = true;
			if (TrimHidden ()) changed = true;
			if (changed) ++m_Revision;
			return true;
		}
	return false;
}

bool TorrentCommentStore::UnhideId (uint64_t id)
{
	if (m_Private) return false;
	for (auto & comment : m_Comments)
		if (comment.localId == id)
		{
			if (comment.hidden)
			{
				const auto units = TextUnits (comment.text);
				// Re-enabling an entry must preserve the normalized owner
				// quota as well as the aggregate visible text budget.
				if (!HasVisibleOwnerRoom (m_Comments, CommentDedupeKey (comment.owner))) return false;
				// Hidden text is excluded from the visible budget. Refuse an
				// unhide that would make the persisted state invalid instead
				// of wedging every later settings write.
				if (units == static_cast<size_t> (-1) || m_TextUnits > MAX_COMMENT_TEXT_TOTAL_UNITS
					|| units > MAX_COMMENT_TEXT_TOTAL_UNITS - m_TextUnits)
					return false;
				comment.hidden = false;
				m_TextUnits += units;
				if (comment.local && comment.rating)
				{
					RetireOtherVotes (id);
					TrimHidden ();
				}
				++m_Revision;
			}
			return true;
		}
	return false;
}

bool TorrentCommentStore::Restore (bool enabled, const std::vector<TorrentComment> & comments)
{
	if (comments.size () > MAX_COMMENT_COUNT) return false;
	uint64_t next = 1;
	std::set<uint64_t> ids;
	for (const auto & comment : comments)
	{
		if (!ValidComment (comment) || !comment.localId
			|| comment.localId >= static_cast<uint64_t> (std::numeric_limits<int64_t>::max ())
			|| !ids.insert (comment.localId).second)
			return false;
		// Keep the id generator monotonic and bounded even for extreme legacy
		// ids; Add refuses to allocate once the next id would reach int64 max.
		next = std::max (next, comment.localId + 1);
	}
	// Normalized duplicate migration: keep the first stored text and id,
	// combine hidden/local flags and the newest timestamp, and drop later
	// replay copies of the same (owner,text) key.
	std::vector<TorrentComment> merged;
	std::map<std::string, size_t> seen;
	for (const auto & comment : comments)
	{
		std::string key = CommentDedupeKey (comment.owner);
		key.push_back ('\0');
		key += CommentDedupeKey (comment.text);
		auto [it, inserted] = seen.emplace (key, merged.size ());
		if (inserted)
		{
			merged.push_back (comment);
			continue;
		}
		auto & existing = merged[it->second];
		if (comment.hidden) existing.hidden = true;
		if (comment.local && !existing.local)
		{
			existing.local = true;
			if (!existing.rating) existing.rating = comment.rating;
		}
		existing.time = std::max (existing.time, comment.time);
	}
	// Legacy over-quota migration: hide the oldest visible entries beyond
	// 8 per normalized named owner or 16 anonymous entries. Hidden entries
	// remain for dedupe/moderation and are trimmed to the existing cap.
	std::map<std::string, std::vector<size_t>> visibleByOwner;
	for (size_t i = 0; i < merged.size (); ++i)
		if (!merged[i].hidden) visibleByOwner[CommentDedupeKey (merged[i].owner)].push_back (i);
	for (auto & [ownerKey, indices] : visibleByOwner)
	{
		const size_t cap = ownerKey.empty () ? MAX_COMMENT_ANONYMOUS_VISIBLE : MAX_COMMENT_PER_OWNER;
		if (indices.size () <= cap) continue;
		std::sort (indices.begin (), indices.end (),
			[&merged] (size_t a, size_t b)
			{
				if (merged[a].time != merged[b].time) return merged[a].time > merged[b].time;
				return merged[a].localId > merged[b].localId;
			});
		for (size_t i = cap; i < indices.size (); ++i) merged[indices[i]].hidden = true;
	}
	size_t units = 0;
	for (const auto & comment : merged)
		if (!comment.hidden)
		{
			const auto textUnits = TextUnits (comment.text);
			if (units > MAX_COMMENT_TEXT_TOTAL_UNITS || textUnits > MAX_COMMENT_TEXT_TOTAL_UNITS - units) return false;
			units += textUnits;
		}
	m_Comments = std::move (merged);
	m_TextUnits = units;
	m_NextId = next;
	// A private swarm never exchanges comments: decoding retains stored
	// moderation data but cannot re-enable the exchange grant.
	m_Enabled = enabled && !m_Private;
	// Older stores may contain several visible local votes.
	uint64_t newest = 0;
	for (const auto & entry : m_Comments)
		if (entry.local && !entry.hidden && entry.rating) newest = std::max (newest, entry.localId);
	if (newest) RetireOtherVotes (newest);
	TrimHidden ();
	++m_Revision;
	return true;
}

bool TorrentCommentStore::TrimHidden ()
{
	size_t hidden = 0;
	for (const auto & comment : m_Comments)
		if (comment.hidden) ++hidden;
	bool trimmed = false;
	while (hidden > MAX_COMMENT_HIDDEN_COUNT)
	{
		auto victim = m_Comments.end ();
		for (auto it = m_Comments.begin (); it != m_Comments.end (); ++it)
			if (it->hidden)
			{
				victim = it;
				break;
			}
		if (victim == m_Comments.end ()) break;
		m_Comments.erase (victim);
		--hidden;
		trimmed = true;
	}
	return trimmed;
}

size_t TorrentCommentStore::VisibleCount () const
{
	size_t count = 0;
	for (const auto & comment : m_Comments)
		if (!comment.hidden) ++count;
	return count;
}

size_t TorrentCommentStore::HiddenCount () const
{
	size_t count = 0;
	for (const auto & comment : m_Comments)
		if (comment.hidden) ++count;
	return count;
}

size_t TorrentCommentStore::LocalCount () const
{
	size_t count = 0;
	for (const auto & comment : m_Comments)
		if (comment.local) ++count;
	return count;
}

namespace
{
	// A pseudonym cannot inflate the aggregate by posting many rated
	// texts. Anonymous entries have no stable label and each count
	// separately.
	template <typename Callback> void ForEachRating (const std::vector<TorrentComment> & comments, Callback callback)
	{
		std::set<std::string> seenOwners;
		// A peer may have used our display label, or a whitespace/zero-width
		// variant of it, before we voted. Compare normalized owner keys so a
		// padded spelling cannot inflate the vote count.
		for (const auto & comment : comments)
			if (comment.local && !comment.hidden && comment.rating)
			{
				const auto owner = CommentDedupeKey (comment.owner);
				if (!owner.empty ()) seenOwners.insert (owner);
				callback (comment.rating);
			}
		for (const auto & comment : comments)
			if (!comment.local && !comment.hidden && comment.rating)
			{
				const auto owner = CommentDedupeKey (comment.owner);
				if (!owner.empty () && !seenOwners.insert (owner).second) continue;
				callback (comment.rating);
			}
	}
}

TorrentCommentStore::Presentation TorrentCommentStore::Present () const
{
	Presentation view;
	if (m_View & Text)
		for (const auto & comment : m_Comments)
		{
			if (!(m_View & Ratings) && comment.text.empty ()) continue;
			view.rows.push_back (comment);
			if (!(m_View & Ratings)) view.rows.back ().rating = 0;
		}
	if (m_View & Ratings)
	{
		size_t sum = 0;
		ForEachRating (m_Comments,
			[&] (uint8_t rating)
			{
				sum += rating;
				++view.votes;
			});
		if (view.votes) view.average = static_cast<double> (sum) / view.votes;
	}
	return view;
}

size_t TorrentCommentStore::RatingCount () const
{
	size_t count = 0;
	if (m_Enabled) ForEachRating (m_Comments, [&count] (uint8_t) { ++count; });
	return count;
}

double TorrentCommentStore::AverageRating () const
{
	size_t total = 0, count = 0;
	if (m_Enabled)
		ForEachRating (m_Comments,
			[&total, &count] (uint8_t rating)
			{
				total += rating;
				++count;
			});
	return count ? static_cast<double> (total) / count : 0;
}

std::string EncodeTorrentCommentState (const TorrentCommentStore & store)
{
	std::vector<std::string> entries;
	for (const auto & comment : store.Snapshot ())
	{
		if (comment.time > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ())) return { };
		entries.push_back (CreateDictionary ({ { "hidden", CreateInteger (comment.hidden) },
			{ "id", CreateInteger (comment.localId) }, { "like", CreateInteger (comment.rating) },
			{ "local", CreateInteger (comment.local) }, { "owner", CreateByteString (comment.owner) },
			{ "text", CreateByteString (comment.text) }, { "time", CreateInteger (comment.time) } }));
	}
	if (store.View () != TorrentCommentStore::Both)
		return CreateDictionary (
			{ { "comments", CreateList (entries) }, { "enabled", CreateInteger (store.IsEnabled ()) },
				{ "version", CreateInteger (2) }, { "view", CreateInteger (store.View ()) } });
	return CreateDictionary ({ { "comments", CreateList (entries) }, { "enabled", CreateInteger (store.IsEnabled ()) },
		{ "version", CreateInteger (1) } });
}

bool DecodeTorrentCommentState (std::string_view encoded, uint64_t now, TorrentCommentStore & store)
{
	if (encoded.size () > 128 * 1024) return false;
	auto [fields, size] = ExtractDictionary (encoded);
	int64_t version = 0, enabled = -1, view = TorrentCommentStore::Both;
	if (!size || size != encoded.size () || !Integer (fields, "version", version)
		|| !((version == 1 && fields.size () == 3)
			|| (version == 2 && fields.size () == 4 && Integer (fields, "view", view) && view >= 0
				&& view <= TorrentCommentStore::Both))
		|| !Integer (fields, "enabled", enabled) || (enabled != 0 && enabled != 1) || !fields.count ("comments"))
		return false;
	std::vector<TorrentComment> comments;
	bool valid = true;
	auto list = fields.at ("comments");
	auto consumed = ParseList (list,
		[&] (std::string_view entry)
		{
			auto [values, len] = ExtractDictionary (entry);
			if (!len || comments.size () >= MAX_COMMENT_COUNT)
			{
				valid = false;
				return len;
			}
			int64_t id, rating, local, hidden, time;
			if (!Integer (values, "id", id) || id <= 0 || !Integer (values, "like", rating) || rating < 0 || rating > 5
				|| !Integer (values, "local", local) || (local != 0 && local != 1)
				|| !Integer (values, "hidden", hidden) || (hidden != 0 && hidden != 1)
				|| !Integer (values, "time", time) || time < 0)
			{
				valid = false;
				return len;
			}
			TorrentComment comment;
			comment.localId = id;
			comment.rating = static_cast<uint8_t> (rating);
			comment.local = local;
			comment.hidden = hidden;
			// A timestamp ahead of the local clock (restored backup, backwards
			// clock) is clamped to `now` instead of rejecting the whole state:
			// losing every comment, priority and the stopped flag because of one
			// future stamp would silently resume a paused torrent.
			comment.time = static_cast<uint64_t> (time) > now ? now : static_cast<uint64_t> (time);
			for (auto key : { "owner", "text" })
			{
				auto it = values.find (key);
				if (it == values.end ())
				{
					valid = false;
					return len;
				}
				auto [text, n] = ExtractByteString (it->second);
				if (!n || n != it->second.size ())
				{
					valid = false;
					return len;
				}
				(key == std::string_view ("owner") ? comment.owner : comment.text).assign (text);
			}
			comments.push_back (std::move (comment));
			return len;
		});
	return valid && consumed == list.size () && consumed && store.Restore (enabled, comments)
		&& store.SetView (static_cast<uint8_t> (view));
}

std::vector<TorrentComment> TorrentCommentStore::Visible () const
{
	std::vector<TorrentComment> result;
	if (m_Enabled)
		for (const auto & comment : m_Comments)
			if (!comment.hidden) result.push_back (comment);
	return result;
}
}
#endif
