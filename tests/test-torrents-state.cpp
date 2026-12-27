/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local torrent state codec regressions. Covers
 * complete-input validation, version and resource bounds, comment
 * moderation, future-timestamp clamping, binary priorities and
 * failed-decode atomicity.
 */

#include <cassert>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "TorrentsState.h"
#include "Torrents.h"
#ifndef NO_TORRENTS
namespace
{
std::string Envelope (std::string_view comments, std::string_view priorities, std::string_view stopped = "i0e",
	std::string_view version = "i1e")
{
	using namespace i2p::torrents;
	return CreateDictionary (
		{ { "comments", comments }, { "priorities", priorities }, { "stopped", stopped }, { "version", version } });
}

// Version 1 comment-state dictionary holding exactly the supplied
// entries.
std::string CommentState (const std::vector<std::string> & entries)
{
	using namespace i2p::torrents;
	return CreateDictionary (
		{ { "comments", CreateList (entries) }, { "enabled", CreateInteger (1) }, { "version", CreateInteger (1) } });
}

std::string CommentEntry (int64_t id, std::string_view owner, std::string_view text, int64_t time)
{
	using namespace i2p::torrents;
	return CreateDictionary ({ { "hidden", CreateInteger (0) }, { "id", CreateInteger (id) },
		{ "like", CreateInteger (0) }, { "local", CreateInteger (0) }, { "owner", CreateByteString (owner) },
		{ "text", CreateByteString (text) }, { "time", CreateInteger (time) } });
}

void TestLimits ()
{
	using namespace i2p::torrents;
	TransferLimits policy { TransferLimits::MaxKiB, 0, 200, 1 };
	auto bytes = policy.Encode ();
	assert (bytes.size () == 11 && bytes[2] == 16);
	const auto saved = TransferLimits::Decode (bytes);
	assert (saved && saved->downloadKiB == TransferLimits::MaxKiB && saved->uploadKiB == 0 && saved->uploadSlots == 200
		&& saved->peerCeiling == 1);
	assert (!TransferLimits::Decode (bytes + "x"));
	for (size_t i = 0; i < bytes.size (); ++i) assert (!TransferLimits::Decode (bytes.substr (0, i)));
	for (const auto offset : { 0, 1, 5, 9, 10 })
	{
		auto bad = bytes;
		bad[offset] = static_cast<char> (255);
		assert (!TransferLimits::Decode (bad));
	}
	TransferLimits config { 1024, 512, 20 };
	assert (policy.Constrain (config));
	assert (policy.downloadKiB == 1024 && policy.uploadKiB == 512 && policy.uploadSlots == 200);
	config.explicitSlots = true;
	assert (policy.Constrain (config) && policy.uploadSlots == 20);
	assert (!policy.Constrain (config));
}

void TestStartupPolicy ()
{
	using namespace i2p::torrents;
	for (const auto policy :
		{ TorrentStartupPolicy { }, TorrentStartupPolicy { true, 0 }, TorrentStartupPolicy { false, 1440 } })
	{
		auto encoded = policy.Encode ();
		assert (encoded.size () == 4 && TorrentStartupPolicy::Decode (encoded) == policy);
		assert (!TorrentStartupPolicy::Decode (encoded + "x"));
		encoded[0] = 2;
		assert (!TorrentStartupPolicy::Decode (encoded));
	}
	assert ((TorrentStartupPolicy { true, 1 }.Encode ().empty ()));
	assert ((TorrentStartupPolicy { false, 1441 }.Encode ().empty ()));
	assert (!TorrentStartupPolicy::Decode (""));
	assert (!TorrentStartupPolicy::Decode (std::string ("\1\1\0\1", 4)));
}

void TestMagnetState ()
{
	using namespace i2p::torrents;
	TorrentMagnetState original { { }, "display name", { "http://tracker.i2p/a", "udp://other.i2p:6881/a" }, true };
	original.infoHash[0] = 0xab;
	std::string error;
	const auto encoded = EncodeTorrentMagnetState (original, error);
	assert (!encoded.empty () && error.empty ());
	TorrentMagnetState restored;
	assert (DecodeTorrentMagnetState (encoded, restored, error));
	assert (restored.infoHash == original.infoHash && restored.name == original.name
		&& restored.trackers == original.trackers && restored.stopped);
	const auto reject = [&] (std::string_view bytes)
	{
		assert (!DecodeTorrentMagnetState (bytes, restored, error));
		assert (EncodeTorrentMagnetState (restored, error) == encoded);
	};
	reject ("");
	reject (encoded + "trailing");
	reject (std::string (MAX_TORRENT_MAGNET_STATE_BYTES + 1, 'x'));
	const auto record = [] (std::string_view hash, std::string_view name, std::string_view trackers,
							std::string_view stopped = "i0e", std::string_view version = "i1e")
	{
		return CreateDictionary ({ { "hash", CreateByteString (hash) }, { "name", CreateByteString (name) },
			{ "stopped", stopped }, { "trackers", trackers }, { "version", version } });
	};
	const std::string hash (40, 'a');
	reject (record (hash, "name", "le", "i0e", "i2e"));
	reject (record (std::string (40, 'A'), "name", "le"));
	reject (record (std::string (39, 'a'), "name", "le"));
	reject (record (hash, "name", "le", "i2e"));
	reject (record (hash, "bad\x01name", "le"));
	reject (record (hash, "bad\x7fname", "le"));
	reject (record (hash, "bad" + std::string ("\xc2\x85", 2) + "name", "le"));
	reject (record (hash, "bad" + std::string ("\xc2\x9b", 2) + "name", "le"));
	reject (record (hash, "name", CreateList ({ CreateByteString ("http://clearnet.example/a") })));
	reject (record (hash, "name", CreateList ({ CreateByteString ("http://user:private-marker@tracker.i2p/a") })));
	reject (record (hash, "name", CreateList ({ CreateByteString ("http://tracker.i2p/a\xc2\x9b") })));
	reject (record (hash, "name",
		CreateList ({ CreateByteString ("http://tracker.i2p/a"), CreateByteString ("http://tracker.i2p/a") })));
	// Valid UTF-8, tab and newline share the metainfo text contract.
	TorrentMagnetState textName = original;
	textName.name = "caf\xc3\xa9\tline\nnext";
	const auto textEncoded = EncodeTorrentMagnetState (textName, error);
	assert (!textEncoded.empty () && error.empty ());
	TorrentMagnetState textRestored;
	assert (DecodeTorrentMagnetState (textEncoded, textRestored, error));
	assert (textRestored.name == textName.name && textRestored.trackers == textName.trackers);
	TorrentMagnetState invalid = original;
	invalid.name = std::string (2049, 'x');
	assert (EncodeTorrentMagnetState (invalid, error).empty ());
	invalid = original;
	invalid.trackers.assign (101, "http://tracker.i2p/a");
	assert (EncodeTorrentMagnetState (invalid, error).empty ());
	invalid = original;
	invalid.trackers.clear ();
	for (unsigned i = 0; i < 20; ++i)
		invalid.trackers.push_back ("http://tracker.i2p/" + std::to_string (i) + std::string (1000, 'a'));
	assert (EncodeTorrentMagnetState (invalid, error).empty ());
}
}

int main ()
{
	using namespace i2p::torrents;
	TestLimits ();
	TestStartupPolicy ();
	TestMagnetState ();
	{
		using namespace i2p::torrents;
		TorrentLocalState settings;
		std::string error;
		const auto v1 = EncodeTorrentLocalState (settings, error);
		settings.history.Record (27, 3600);
		assert (settings.history == TorrentHistory { });
		settings.inOrder = settings.history.enabled = true;
		settings.history.Record (std::numeric_limits<uint64_t>::max () - 1, 7201);
		settings.history.Record (16, 7202);
		const auto v2 = EncodeTorrentLocalState (settings, error);
		TorrentLocalState restored;
		assert (DecodeTorrentLocalState (v2, 7203, restored, error));
		assert (restored.inOrder && restored.history.enabled && restored.history.activityHour == 2);
		assert (restored.history.uploaded == std::numeric_limits<uint64_t>::max ());
		assert (EncodeTorrentLocalState (restored, error) == v2);
		const auto pos = v2.find ("18446744073709551615");
		assert (pos != std::string::npos);
		for (char value : { '6', 'x' })
		{
			auto invalid = v2;
			invalid[pos + 19] = value;
			assert (!DecodeTorrentLocalState (invalid, 7203, restored, error));
			assert (EncodeTorrentLocalState (restored, error) == v2);
		}
		assert (!restored.history.addedHour && !restored.history.completedHour);
		settings.history.addedHour = 1;
		settings.history.completedHour = 2;
		const auto dated = EncodeTorrentLocalState (settings, error);
		assert (DecodeTorrentLocalState (dated, 7203, restored, error));
		assert (restored.history == settings.history && EncodeTorrentLocalState (restored, error) == dated);
		auto onlyDates = settings;
		onlyDates.history.uploaded = onlyDates.history.activityHour = 0;
		auto invalidDates = EncodeTorrentLocalState (onlyDates, error);
		const auto consent = invalidDates.find ("7:historyi1e");
		assert (consent != std::string::npos);
		invalidDates[consent + 10] = '0';
		assert (!DecodeTorrentLocalState (invalidDates, 7203, restored, error));
		assert (restored.history == settings.history);
		assert (DecodeTorrentLocalState (dated, 3600, restored, error));
		assert (restored.history.addedHour == 1 && !restored.history.completedHour);
		assert (DecodeTorrentLocalState (v2, 3600, restored, error));
		assert (restored.history.activityHour == 1);
		restored.history.enabled = false;
		const auto orderOnly = EncodeTorrentLocalState (restored, error);
		assert (DecodeTorrentLocalState (orderOnly, 7203, restored, error));
		assert (restored.inOrder && restored.history == TorrentHistory { });
		restored.inOrder = false;
		assert (EncodeTorrentLocalState (restored, error) == v1);
	}
	constexpr uint64_t now = 1800000000;
	TorrentLocalState original;
	original.stopped = true;
	original.priorities = { 0, 1, 2, 0 };
	original.comments.SetEnabled (true);
	TorrentComment comment { "pseudonym", "Useful content", 5, now - 120, false };
	comment.local = true;
	assert (original.comments.Add (comment));
	assert (original.comments.Hide (0));
	std::string error = "stale error";
	auto encoded = EncodeTorrentLocalState (original, error);
	assert (!encoded.empty () && error.empty ());
	TorrentLocalState decoded;
	assert (DecodeTorrentLocalState (encoded, now, decoded, error) && error.empty ());
	assert (decoded.stopped && decoded.priorities == original.priorities);
	assert (decoded.comments.IsEnabled () && decoded.comments.Visible ().empty ());
	auto comments = decoded.comments.Snapshot ();
	assert (comments.size () == 1 && comments[0].hidden && comments[0].local && comments[0].localId != 0);
	assert (comments[0].time == comment.time && comments[0].owner == comment.owner && comments[0].rating == 5);
	assert (EncodeTorrentLocalState (decoded, error) == encoded);

	assert (decoded.comments.View () == TorrentCommentStore::Both);
	for (uint8_t mask = 0; mask < 3; ++mask)
	{
		auto narrow = decoded;
		assert (narrow.comments.SetView (mask));
		narrow.inOrder = true;
		TorrentLocalState ordered;
		const auto v2view = EncodeTorrentLocalState (narrow, error);
		assert (DecodeTorrentLocalState (v2view, now, ordered, error));
		assert (ordered.inOrder && ordered.comments.View () == mask && ordered.stopped);
		narrow.inOrder = false;
		const auto saved = EncodeTorrentLocalState (narrow, error);
		assert (!saved.empty () && saved != encoded);
		assert (DecodeTorrentLocalState (saved, now, decoded, error));
		assert (decoded.comments.View () == mask && decoded.comments.IsEnabled ());
		assert (!decoded.comments.SetView (4) && decoded.comments.View () == mask);
		assert (decoded.comments.SetView (TorrentCommentStore::Both));
		assert (EncodeTorrentLocalState (decoded, error) == encoded);
	}
	const auto revision = decoded.comments.Revision ();
	auto rejectWithoutChanges = [&] (std::string_view invalid)
	{
		error.clear ();
		assert (!DecodeTorrentLocalState (invalid, now, decoded, error));
		assert (!error.empty ());
		assert (decoded.comments.Revision () == revision);
		assert (EncodeTorrentLocalState (decoded, error) == encoded);
	};
	const auto commentState = EncodeTorrentCommentState (original.comments);
	const auto defaults = CreateByteString ("");
	rejectWithoutChanges ("");
	rejectWithoutChanges (encoded + "trailing");
	rejectWithoutChanges (encoded + std::string (1, '\0'));
	rejectWithoutChanges (encoded.substr (0, encoded.size () - 1));
	rejectWithoutChanges (std::string (MAX_TORRENT_LOCAL_STATE_BYTES + 1, 'x'));
	rejectWithoutChanges (std::string (MAX_TORRENT_LOCAL_STATE_BYTES, 'x'));
	rejectWithoutChanges (Envelope (commentState, defaults, "i0e", "i2e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i0e", "i0e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i0e", "1:1"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i0e", "i01e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i2e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i-1e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "i-0e"));
	rejectWithoutChanges (Envelope (commentState, defaults, "1:0"));
	rejectWithoutChanges (Envelope (commentState, "le"));
	rejectWithoutChanges (Envelope (commentState, CreateByteString (std::string (1, '\3'))));
	rejectWithoutChanges (Envelope (commentState, CreateByteString (std::string (1, static_cast<char> (255)))));
	rejectWithoutChanges (Envelope (commentState, CreateByteString (std::string (MAX_NUM_TORRENT_FILES + 1, '\1'))));
	rejectWithoutChanges (Envelope ("i0e", defaults));
	for (const auto invalid : { "i-1e", "i4e", "i01e", "1:1" })
		rejectWithoutChanges (Envelope (CreateDictionary ({ { "comments", "le" }, { "enabled", "i0e" },
											{ "version", "i2e" }, { "view", invalid } }),
			defaults));
	rejectWithoutChanges (
		Envelope (CreateDictionary ({ { "comments", "le" }, { "enabled", "i0e" }, { "version", "i2e" } }), defaults));
	rejectWithoutChanges (Envelope (
		CreateDictionary ({ { "comments", "le" }, { "enabled", "i0e" }, { "version", "i1e" }, { "view", "i2e" } }),
		defaults));
	rejectWithoutChanges (
		Envelope (CreateDictionary ({ { "comments", "le" }, { "enabled", "i2e" }, { "version", "i1e" } }), defaults));
	rejectWithoutChanges (
		CreateDictionary ({ { "priorities", defaults }, { "stopped", "i0e" }, { "version", "i1e" } }));
	rejectWithoutChanges (CreateDictionary ({ { "comments", commentState }, { "priorities", defaults },
		{ "stopped", "i0e" }, { "unknown", "i0e" }, { "version", "i1e" } }));
	rejectWithoutChanges (encoded.substr (0, encoded.size () - 1) + "7:versioni1ee");
	// Structural comment-state corruption is still rejected as a whole:
	// two entries sharing a local id, a non-positive id, a negative
	// timestamp and terminal control characters are invalid entries, not
	// clampable ones.
	rejectWithoutChanges (
		Envelope (CommentState ({ CommentEntry (1, "dup", "dup", 1), CommentEntry (1, "dup", "dup", 1) }), defaults));
	rejectWithoutChanges (Envelope (CommentState ({ CommentEntry (0, "zero", "zero", 1) }), defaults));
	rejectWithoutChanges (Envelope (CommentState ({ CommentEntry (1, "neg", "neg", -1) }), defaults));
	rejectWithoutChanges (Envelope (CommentState ({ CommentEntry (1, "ctl", "bad \x01", 1) }), defaults));
	rejectWithoutChanges (Envelope (CommentState ({ CommentEntry (1, "c1", "bad \xC2\x9B", 1) }), defaults));
	std::vector<std::string> tooManyComments;
	for (size_t i = 0; i < MAX_COMMENT_COUNT + 1; ++i)
		tooManyComments.push_back (
			CommentEntry (static_cast<int64_t> (i) + 1, "owner" + std::to_string (i), "text " + std::to_string (i), 1));
	rejectWithoutChanges (Envelope (CommentState (tooManyComments), defaults));

	// A timestamp ahead of the local clock (backwards clock or restored
	// backup) no longer rejects the whole state: it is clamped to `now`,
	// so the comments, priorities and the stopped flag survive and a
	// paused torrent stays paused.
	TorrentLocalState future;
	future.stopped = true;
	future.priorities = { 2, 1 };
	future.comments.SetEnabled (true);
	comment.time = now + 5000;
	assert (future.comments.Add (comment));
	const auto futureEncoded = EncodeTorrentLocalState (future, error);
	assert (!futureEncoded.empty () && error.empty ());
	TorrentLocalState restored;
	assert (DecodeTorrentLocalState (futureEncoded, now, restored, error) && error.empty ());
	assert (restored.stopped && restored.priorities == future.priorities);
	auto clamped = restored.comments.Snapshot ();
	assert (clamped.size () == 1 && clamped[0].time == now && clamped[0].owner == comment.owner);
	// Moderation state is preserved and the clamped entry is a normal
	// entry.
	assert (restored.comments.HideId (clamped[0].localId) && restored.comments.HiddenCount () == 1);
	// With a clock beyond the stored timestamp nothing is clamped.
	TorrentLocalState futureClock;
	assert (DecodeTorrentLocalState (futureEncoded, now + 6000, futureClock, error) && error.empty ());
	assert (futureClock.comments.Snapshot ().front ().time == now + 5000);
	future.comments.SetEnabled (false);
	// Disabling comments must retain local moderation and privacy
	// settings.
	auto disabled = EncodeTorrentLocalState (future, error);
	assert (DecodeTorrentLocalState (disabled, now + 1, future, error));
	assert (!future.comments.IsEnabled () && future.comments.Snapshot ().size () == 1);

	TorrentLocalState maximum;
	maximum.priorities.assign (MAX_NUM_TORRENT_FILES, 2);
	auto maximalPriorities = EncodeTorrentLocalState (maximum, error);
	assert (!maximalPriorities.empty ());
	assert (DecodeTorrentLocalState (maximalPriorities, now, maximum, error));
	assert (maximum.priorities.size () == MAX_NUM_TORRENT_FILES);
	maximum.priorities.push_back (1);
	assert (EncodeTorrentLocalState (maximum, error).empty () && !error.empty ());
	maximum.priorities = { 3 };
	assert (EncodeTorrentLocalState (maximum, error).empty () && !error.empty ());
	maximum.priorities.clear ();
	maximum.comments.SetEnabled (true);
	comment.time = std::numeric_limits<uint64_t>::max ();
	assert (maximum.comments.Add (comment));
	assert (EncodeTorrentLocalState (maximum, error).empty () && !error.empty ());

	TorrentLocalState empty;
	auto emptyEncoded = EncodeTorrentLocalState (empty, error);
	assert (!emptyEncoded.empty () && error.empty ());
	assert (DecodeTorrentLocalState (emptyEncoded, now, decoded, error));
	assert (!decoded.stopped && decoded.priorities.empty () && !decoded.comments.IsEnabled ());
	assert (decoded.comments.Snapshot ().empty ());

	// Legacy over-quota and duplicate comment state is migrated instead of
	// rejecting the whole settings snapshot (stopped flag and priorities
	// survive): normalized owners keep at most eight visible entries and
	// normalized duplicates coalesce.
	std::vector<std::string> legacyEntries;
	for (size_t i = 0; i < MAX_COMMENT_PER_OWNER + 2; ++i)
		legacyEntries.push_back (CommentEntry (static_cast<int64_t> (i) + 1, (i % 2) ? " Legacy " : "Legacy",
			"legacy " + std::to_string (i), static_cast<int64_t> (100 + i)));
	legacyEntries.push_back (CommentEntry (20, "dup", "same text", 300));
	legacyEntries.push_back (CommentEntry (21, " dup ", "same  text", 400));
	const auto legacyState
		= Envelope (CommentState (legacyEntries), CreateByteString (std::string (1, '\1')), "i1e", "i1e");
	TorrentLocalState migrated;
	assert (DecodeTorrentLocalState (legacyState, now, migrated, error) && error.empty ());
	assert (migrated.stopped && migrated.priorities == std::vector<uint8_t> ({ 1 })
		&& migrated.comments.VisibleCount () == MAX_COMMENT_PER_OWNER + 1 && migrated.comments.HiddenCount () == 2);
	size_t duplicateEntries = 0;
	for (const auto & entry : migrated.comments.Snapshot ())
		if (entry.text == "same text" || entry.text == "same  text") ++duplicateEntries;
	assert (duplicateEntries == 1);
	const auto migratedEncoded = EncodeTorrentLocalState (migrated, error);
	assert (!migratedEncoded.empty ());
	TorrentLocalState migratedAgain;
	assert (DecodeTorrentLocalState (migratedEncoded, now, migratedAgain, error));
	assert (migratedAgain.comments.VisibleCount () == MAX_COMMENT_PER_OWNER + 1
		&& migratedAgain.comments.HiddenCount () == 2);
	return 0;
}
#else
int main ()
{
	return 0;
}
#endif
