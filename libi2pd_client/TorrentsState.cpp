/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded local torrent administration state codec.
 * Encodes and atomically decodes versioned stopped/comment/priority and
 * history snapshots plus magnet stubs; this module performs no
 * filesystem or network operations.
 */

#ifndef NO_TORRENTS
#include "TorrentsState.h"
#include "Torrents.h"
#include "TorrentsControl.h"
#include "HTTP.h"
#include <algorithm>
#include <charconv>
#include <limits>
#include <unordered_set>
#include <utility>

namespace i2p::torrents
{
bool TransferLimits::Constrain (const TransferLimits & configured)
{
	const auto bound = [] (uint32_t & rate, uint32_t cap)
	{
		if (!cap || (rate && rate <= cap)) return false;
		rate = cap;
		return true;
	};
	const bool download = bound (downloadKiB, configured.downloadKiB);
	const bool upload = bound (uploadKiB, configured.uploadKiB);
	const bool slots = configured.explicitSlots && bound (uploadSlots, configured.uploadSlots);
	return download || upload || slots;
}

std::string TransferLimits::Encode () const
{
	static_assert (MAX_TOTAL_PEERS <= 255 && MAX_PEERS_PER_TORRENT <= 255);
	if (downloadKiB > MaxKiB || uploadKiB > MaxKiB || !uploadSlots || uploadSlots > MAX_TOTAL_PEERS
		|| !peerCeiling || peerCeiling > MAX_PEERS_PER_TORRENT)
		return { };
	std::string result (1, char (1));
	for (const auto rate : { downloadKiB, uploadKiB })
		for (int shift = 24; shift >= 0; shift -= 8)
			result.push_back (static_cast<char> (rate >> shift));
	result.push_back (static_cast<char> (uploadSlots));
	result.push_back (static_cast<char> (peerCeiling));
	return result;
}

std::optional<TransferLimits> TransferLimits::Decode (std::string_view bytes)
{
	if (bytes.size () != RecordSize || bytes.front () != 1) return { };
	TransferLimits result;
	size_t pos = 1;
	for (auto rate : { &result.downloadKiB, &result.uploadKiB })
		for (int i = 0; i < 4; ++i)
			*rate = (*rate << 8) | static_cast<uint8_t> (bytes[pos++]);
	result.uploadSlots = static_cast<uint8_t> (bytes[pos++]);
	result.peerCeiling = static_cast<uint8_t> (bytes[pos]);
	if (result.Encode ().empty ()) return { };
	return result;
}

std::string TorrentStartupPolicy::Encode () const
{
	if (minutes > 1440 || (pause && minutes)) return { };
	return { char (1), static_cast<char> (pause), static_cast<char> (minutes >> 8), static_cast<char> (minutes) };
}

std::optional<TorrentStartupPolicy> TorrentStartupPolicy::Decode (std::string_view data)
{
	if (data.size () != 4 || data[0] != 1 || (data[1] != 0 && data[1] != 1)) return { };
	const auto minutes = (static_cast<uint8_t> (data[2]) << 8) | static_cast<uint8_t> (data[3]);
	if (minutes > 1440 || (data[1] && minutes)) return { };
	return TorrentStartupPolicy { data[1] != 0, static_cast<uint16_t> (minutes) };
}

namespace
{
	bool ValidPriorities (const std::vector<uint8_t> & priorities)
	{
		return priorities.size () <= MAX_NUM_TORRENT_FILES
			&& std::all_of (priorities.begin (), priorities.end (), [] (uint8_t value) { return value <= 2; });
	}

	bool IntegerField (
		const std::map<std::string_view, std::string_view> & fields, std::string_view name, int64_t & value)
	{
		auto found = fields.find (name);
		if (found == fields.end ()) return false;
		auto [parsed, size] = ExtractInteger (found->second);
		if (!size || size != found->second.size ()) return false;
		value = parsed;
		return true;
	}
}

// Versioned magnet stub: `hash` (40 lowercase hex), `name`, `stopped`,
// `trackers` (ordered I2P http/udp hints, deduplicated) and `version`.
// Decode requires exactly those five keys and re-encodes the candidate
// so malformed hidden fields cannot survive a round trip.
std::string EncodeTorrentMagnetState (const TorrentMagnetState & state, std::string & error)
{
	error.clear ();
	// The shared metainfo text contract rejects all C0/DEL/C1 controls;
	// tab and LF remain valid display text.
	if (state.name.empty () || !IsValidTorrentMetaText (state.name, MAX_CONTROL_ARGUMENT)
		|| state.trackers.size () > MAX_CONTROL_TRACKERS)
	{
		error = "invalid magnet display name or tracker count";
		return { };
	}
	std::vector<std::string> trackers;
	std::unordered_set<std::string> unique;
	for (const auto & hint : state.trackers)
	{
		i2p::http::URL url (hint);
		if (hint.empty () || hint.size () > MAX_CONTROL_ARGUMENT
			|| !IsValidTorrentMetaText (hint, MAX_CONTROL_ARGUMENT)
			|| std::any_of (hint.begin (), hint.end (), [] (unsigned char c) { return c <= 32 || c == 127; })
			|| (url.schema != "http" && url.schema != "udp") || !IsI2PTrackerHost (url.host) || !url.user.empty ()
			|| !url.pass.empty () || url.ipv6 || !unique.insert (url.to_string ()).second)
		{
			error = "invalid magnet tracker hint";
			return { };
		}
		trackers.push_back (CreateByteString (hint));
	}
	auto encoded = CreateDictionary ({ { "hash", CreateByteString (ToHexString (state.infoHash)) },
		{ "name", CreateByteString (state.name) }, { "stopped", CreateInteger (state.stopped) },
		{ "trackers", CreateList (trackers) }, { "version", CreateInteger (1) } });
	if (encoded.size () > MAX_TORRENT_MAGNET_STATE_BYTES)
	{
		error = "magnet state exceeds size limit";
		return { };
	}
	return encoded;
}

bool DecodeTorrentMagnetState (std::string_view encoded, TorrentMagnetState & state, std::string & error)
{
	error.clear ();
	auto fail = [&error] ()
	{
		error = "invalid or unsupported magnet state";
		return false;
	};
	if (encoded.empty () || encoded.size () > MAX_TORRENT_MAGNET_STATE_BYTES) return fail ();
	auto [fields, consumed] = ExtractDictionary (encoded);
	if (consumed != encoded.size () || fields.size () != 5 || !fields.contains ("hash") || !fields.contains ("name")
		|| !fields.contains ("trackers") || !fields.contains ("stopped") || !fields.contains ("version"))
		return fail ();
	int64_t version = 0, stopped = -1;
	if (!IntegerField (fields, "version", version) || version != 1 || !IntegerField (fields, "stopped", stopped)
		|| (stopped != 0 && stopped != 1))
		return fail ();
	auto [hash, hashLength] = ExtractByteString (fields.at ("hash"));
	auto [name, nameLength] = ExtractByteString (fields.at ("name"));
	auto [trackers, trackersLength] = ParseStringList (fields.at ("trackers"));
	if (!hashLength || hashLength != fields.at ("hash").size () || hash.size () != 40 || !nameLength
		|| nameLength != fields.at ("name").size () || !trackersLength
		|| trackersLength != fields.at ("trackers").size ())
		return fail ();
	TorrentMagnetState candidate;
	const auto hex = [] (char c) -> int
	{
		return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
	};
	for (size_t i = 0; i < candidate.infoHash.size (); ++i)
	{
		const int high = hex (hash[2 * i]), low = hex (hash[2 * i + 1]);
		if (high < 0 || low < 0) return fail ();
		candidate.infoHash[i] = static_cast<uint8_t> (high * 16 + low);
	}
	candidate.name = name;
	candidate.stopped = stopped == 1;
	for (auto tracker : trackers) candidate.trackers.emplace_back (tracker);
	if (EncodeTorrentMagnetState (candidate, error).empty ()) return false;
	state = std::move (candidate);
	return true;
}

// Disabled history is a no-op. Uploaded bytes saturate instead of
// wrapping, and activityHour is the current UTC hour bucket.
void TorrentHistory::Record (uint64_t uploadBytes, uint64_t epochSeconds)
{
	if (!enabled) return;
	uploaded += std::min (uploadBytes, std::numeric_limits<uint64_t>::max () - uploaded);
	activityHour = epochSeconds / 3600;
}

std::string EncodeTorrentLocalState (const TorrentLocalState & state, std::string & error)
{
	error.clear ();
	if (!ValidPriorities (state.priorities))
	{
		error = "invalid local torrent file priorities";
		return { };
	}
	auto comments = EncodeTorrentCommentState (state.comments);
	TorrentCommentStore checkedComments;
	if (comments.empty ()
		|| !DecodeTorrentCommentState (comments, std::numeric_limits<uint64_t>::max (), checkedComments))
	{
		error = "invalid local torrent comments";
		return { };
	}
	std::string priorities;
	priorities.reserve (state.priorities.size ());
	for (auto value : state.priorities) priorities.push_back (static_cast<char> (value));
	// The local format requires the priorities key, including an explicit
	// zero-length byte string when no overrides are present.
	auto encodedPriorities = priorities.empty () ? std::string ("0:") : CreateByteString (priorities);
	// Version 2 adds ordering, history enablement and the activity hour;
	// version 3 adds the optional added/completed hour buckets. Uploaded
	// bytes are a decimal byte string so values above the signed bencode
	// integer range still round-trip.
	std::string encoded;
	if (state.inOrder || state.history.enabled)
	{
		const auto & history = state.history;
		const bool dated = history.enabled && (history.addedHour || history.completedHour);
		if (history.enabled && std::max ({ history.activityHour, history.addedHour, history.completedHour })
			> std::numeric_limits<uint64_t>::max () / 3600)
		{
			error = "invalid history clock";
			return { };
		}
		// Uploaded may exceed signed bencode integer capacity.
		const auto activity = CreateInteger (static_cast<int64_t> (history.enabled ? history.activityHour : 0));
		const auto added = CreateInteger (static_cast<int64_t> (dated ? history.addedHour : 0));
		const auto completed = CreateInteger (static_cast<int64_t> (dated ? history.completedHour : 0));
		const auto enabled = CreateInteger (history.enabled);
		const auto order = CreateInteger (state.inOrder);
		const auto stopped = CreateInteger (state.stopped);
		const auto uploaded = CreateByteString (std::to_string (history.enabled ? history.uploaded : 0));
		const auto version = CreateInteger (dated ? 3 : 2);
		std::vector<std::pair<std::string_view, std::string_view>> fields { { "activityHour", activity },
			{ "comments", comments }, { "history", enabled },
			{ "inOrder", order }, { "priorities", encodedPriorities }, { "stopped", stopped },
			{ "uploaded", uploaded }, { "version", version } };
		if (dated)
		{
			fields.emplace_back ("addedHour", added);
			fields.emplace_back ("completedHour", completed);
			std::sort (fields.begin (), fields.end ());
		}
		encoded = CreateDictionary (fields);
	}
	else
		encoded = CreateDictionary ({ { "comments", comments }, { "priorities", encodedPriorities },
			{ "stopped", CreateInteger (state.stopped) }, { "version", CreateInteger (1) } });
	if (encoded.size () > MAX_TORRENT_LOCAL_STATE_BYTES)
	{
		error = "local torrent state exceeds size limit";
		return { };
	}
	return encoded;
}

bool DecodeTorrentLocalState (std::string_view encoded, uint64_t now, TorrentLocalState & state, std::string & error)
{
	error.clear ();
	auto fail = [&error] (const char * reason)
	{
		error = reason;
		return false;
	};
	if (encoded.empty () || encoded.size () > MAX_TORRENT_LOCAL_STATE_BYTES)
		return fail ("invalid local torrent state size");
	auto [fields, consumed] = ExtractDictionary (encoded);
	if (!consumed || consumed != encoded.size () || !fields.count ("comments")
		|| !fields.count ("priorities") || !fields.count ("stopped") || !fields.count ("version"))
		return fail ("invalid local torrent state dictionary");
	int64_t version = 0, stopped = -1;
	if (!IntegerField (fields, "version", version)
		|| !((version == 1 && fields.size () == 4) || (version == 2 && fields.size () == 8)
			|| (version == 3 && fields.size () == 10)))
		return fail ("unsupported local torrent state version");
	if (!IntegerField (fields, "stopped", stopped) || (stopped != 0 && stopped != 1))
		return fail ("invalid local torrent stopped flag");
	auto [priorities, length] = ExtractByteString (fields.at ("priorities"));
	if (!length || length != fields.at ("priorities").size () || priorities.size () > MAX_NUM_TORRENT_FILES)
		return fail ("invalid local torrent priority count");
	TorrentLocalState candidate;
	if (version >= 2)
	{
		int64_t order = 0, history = 0, hour = 0;
		if (!IntegerField (fields, "inOrder", order) || order < 0 || order > 1
			|| !IntegerField (fields, "history", history) || history < 0 || history > 1
			|| !IntegerField (fields, "activityHour", hour) || hour < 0 || !fields.contains ("uploaded"))
			return fail ("invalid local transfer settings");
		auto [text, consumedBytes] = ExtractByteString (fields.at ("uploaded"));
		if (text.empty () || text.size () > 20 || (text.size () > 1 && text.front () == '0')
			|| consumedBytes != fields.at ("uploaded").size ())
			return fail ("invalid upload history");
		const auto end = text.data () + text.size ();
		const auto parsed = std::from_chars (text.data (), end, candidate.history.uploaded);
		if (parsed.ec != std::errc { } || parsed.ptr != end || (!history && (candidate.history.uploaded || hour)))
			return fail ("invalid upload history");
		candidate.inOrder = order == 1;
		candidate.history.enabled = history == 1;
		// Clock rollback or a restored backup can carry future hours.
		// Keep the state usable by clamping the activity hour and
		// dropping dates that are still in the future.
		candidate.history.activityHour = std::min (static_cast<uint64_t> (hour), now / 3600);
		if (version == 3)
		{
			int64_t added = 0, completed = 0;
			if (!history || !IntegerField (fields, "addedHour", added) || added < 0
				|| !IntegerField (fields, "completedHour", completed) || completed < 0)
				return fail ("invalid transfer dates");
			// A clock correction cannot reconstruct the real hour.
			if (static_cast<uint64_t> (added) <= now / 3600)
				candidate.history.addedHour = static_cast<uint64_t> (added);
			if (static_cast<uint64_t> (completed) <= now / 3600)
				candidate.history.completedHour = static_cast<uint64_t> (completed);
		}
	}
	candidate.stopped = stopped == 1;
	candidate.priorities.reserve (priorities.size ());
	for (unsigned char value : priorities)
	{
		if (value > 2) return fail ("invalid local torrent file priority");
		candidate.priorities.push_back (value);
	}
	if (!DecodeTorrentCommentState (fields.at ("comments"), now, candidate.comments))
		return fail ("invalid local torrent comment state");
	state = std::move (candidate);
	return true;
}
}
#endif
