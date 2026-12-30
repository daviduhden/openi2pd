/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tui protocol.
 *
 * Checks TUI request/response parsing, field escaping, framing and
 * payload limits, config snapshot/write restrictions and torrent
 * command bounds.
 *
 * The parser is the only place in the console path where an integer
 * read from a request line reaches a container index (the
 * TORRENT-CREATE-V1/V2/V3 tracker tier) and where a validated argument
 * reaches fixed daemon storage, so both seams are pinned here.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "Decimal.h"
#include "Identicon.h"
#include "TuiProtocol.h"
// The daemon-side header is self-contained and declares only enums plus
// inline name tables, so the token vocabulary can be pinned by this
// test
// without linking the daemon dispatcher.
#include "daemon/TuiServerCommon.h"
#ifndef NO_TORRENTS
// Pure comment-page slicing lives in the snapshot header; the torrents
// build
// pins its page size against the wire bound.
#include "TorrentsControl.h"
#endif

using namespace i2p::tui;

static void TestDecimalFields ()
{
	using namespace std::string_view_literals;
	using i2p::util::ReadCanonicalDecimal;
	using i2p::util::ReadDecimal;
	static_assert (!i2p::util::DecimalInteger<bool> && !i2p::util::DecimalInteger<float>);
	uint16_t port = 17;
	for (const auto text : { ""sv, "+1"sv, "-1"sv, " 1"sv, "1 "sv, "1\0"sv, "1\n"sv, "1.0"sv, "65536"sv })
		assert (!ReadDecimal (text, port) && port == 17);
	assert (!ReadCanonicalDecimal ("00001", port) && port == 17);
	assert (ReadDecimal ("00001", port) && port == 1);
	assert (ReadCanonicalDecimal ("65535", port) && port == 65535);
	int32_t delta = 9;
	for (const auto text : { "-0"sv, "00"sv, "-01"sv, "-2147483649"sv, "2147483648"sv })
		assert (!ReadCanonicalDecimal (text, delta) && delta == 9);
	assert (ReadCanonicalDecimal ("-2147483648", delta) && delta == (std::numeric_limits<int32_t>::min) ());
	assert (ReadDecimal ("-0", delta) && !delta);
	uint64_t bytes = 7;
	assert (!ReadCanonicalDecimal ("18446744073709551616", bytes) && bytes == 7);
	assert (ReadCanonicalDecimal ("18446744073709551615", bytes)
		&& bytes == (std::numeric_limits<uint64_t>::max) ());
	assert (ReadCanonicalDecimal ("0", bytes) && !bytes);
}

static void TestRequests ()
{
	assert (ServiceField ("").empty ());
	assert (IsReviewableTunnelName ("Туннель 线路"));
	for (const auto name : { "", "  ", "x|y", "x\n", "a\xC2\x80", "a\xFF", "a\xE2\x80\xAE", "a\xE2\x80\xA8" })
		assert (!IsReviewableTunnelName (name));
	assert (!IsReviewableTunnelName (std::string (MAX_TUNNEL_SERVICE_NAME_LENGTH + 1, 'a')));
	assert (ServiceField ("a|\n\r\x7f") == "a    ");
	// Invalid UTF-8 is replaced and C1 controls become spaces, never
	// passed through as malformed display bytes.
	assert (ServiceField (std::string ("a\xC2\x80\xFF", 4)) == "a \xEF\xBF\xBD");
	const std::string full (256, 'x');
	assert (ServiceField (full) == full);
	assert (ServiceField (full + "a") == full);
	assert (ServiceField (full + "中文") == full);
	assert (ServiceField (std::string (255, 'x') + "中") == std::string (255, 'x'));
	assert (ServiceField (std::string (253, 'x') + "中文") == std::string (253, 'x') + "中");
	auto advanced = ParseRequest (
		"I2PDTUI/1 TORRENT-CREATE-V1 0 0 private 3 0:http://a.i2p/a 0:http://b.i2p/a 1:udp://c.i2p/a payload");
	assert (advanced && advanced->type == RequestType::TorrentCreateV1 && advanced->createPrivate);
	assert (!advanced->createPieceLength && advanced->argument == "payload");
	assert (advanced->createTrackers.size () == 2 && advanced->createTrackers.front ().size () == 2);
	auto cancelCreate = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-CANCEL 0");
	assert (cancelCreate && cancelCreate->type == RequestType::TorrentCreateCancel);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 16385 public 0 payload"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 private 1 1:http://a.i2p/a payload"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 private 101 payload"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-CANCEL 0 trailing"));
	// V1 keeps its grammar and shares the engine 64 MiB piece ceiling.
	assert (ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 67108864 public 0 payload").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 67108865 public 0 payload"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 268435456 public 0 payload"));

	// V2 adds strict lowercase hex metadata tokens between trackers and
	// source. Exact "-" means absent; decoded UTF-8 is validated with the
	// engine metainfo text policy and never echoed in errors.
	auto advancedV2 = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 1048576 private 1 0:http://a.i2p/a "
									"68656c6c6f 6f70656e69327064 payload");
	assert (advancedV2 && advancedV2->type == RequestType::TorrentCreateV2 && advancedV2->createPrivate);
	assert (advancedV2->createPieceLength == 1048576);
	assert (advancedV2->createTrackers.size () == 1 && advancedV2->createTrackers.front ().size () == 1);
	assert (advancedV2->createComment == "hello" && advancedV2->createCreatedBy == "openi2pd");
	assert (advancedV2->argument == "payload");
	auto v2Absent = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 - - payload");
	assert (v2Absent && v2Absent->type == RequestType::TorrentCreateV2 && v2Absent->createPieceLength == 0);
	assert (v2Absent->createTrackers.empty () && v2Absent->createComment.empty () && v2Absent->createCreatedBy.empty ()
		&& v2Absent->argument == "payload");
	auto v2TabNewline = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 0961 0a payload");
	assert (v2TabNewline && v2TabNewline->createComment == "\ta" && v2TabNewline->createCreatedBy == "\n");
	assert (ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 67108864 public 0 - - payload").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 67108865 public 0 - - payload"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 - -"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 - payload"));
	const auto rejectedV2 = [] (std::string_view commentHex, std::string_view createdByHex)
	{
		return !ParseRequest (std::string ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 ") + std::string (commentHex) + " "
			+ std::string (createdByHex) + " payload")
					.has_value ();
	};
	assert (rejectedV2 ("4", "-"));
	assert (rejectedV2 ("4A", "-"));
	assert (rejectedV2 ("ZZ", "-"));
	assert (rejectedV2 ("7f", "-"));
	assert (rejectedV2 ("01", "-"));
	assert (rejectedV2 ("00", "-"));
	assert (rejectedV2 ("c285", "-"));
	assert (rejectedV2 ("c080", "-"));
	assert (rejectedV2 ("eda080", "-"));
	assert (rejectedV2 ("f4908080", "-"));
	assert (rejectedV2 ("ff", "-"));
	assert (rejectedV2 ("-", "4A"));
	assert (rejectedV2 ("-", "01"));
	assert (rejectedV2 ("-", "c285"));
	assert (rejectedV2 ("-", "ff"));
	const std::string rejectedToken = "c285";
	auto badMeta = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 " + rejectedToken + " - payload");
	assert (!badMeta && badMeta.error ().code == ErrorCode::BadArgument);
	assert (badMeta.error ().message.find (rejectedToken) == std::string_view::npos);
	std::string maxCommentHex, maxCreatedByHex;
	for (size_t i = 0; i < MAX_TORRENT_CREATE_COMMENT_BYTES; ++i) maxCommentHex += "66";
	for (size_t i = 0; i < MAX_TORRENT_CREATE_CREATED_BY_BYTES; ++i) maxCreatedByHex += "62";
	assert (maxCommentHex.size () == MAX_TORRENT_CREATE_COMMENT_HEX_LENGTH);
	assert (maxCreatedByHex.size () == MAX_TORRENT_CREATE_CREATED_BY_HEX_LENGTH);
	auto maxMeta = ParseRequest (
		"I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 " + maxCommentHex + " " + maxCreatedByHex + " payload");
	assert (maxMeta && maxMeta->createComment == std::string (MAX_TORRENT_CREATE_COMMENT_BYTES, 'f'));
	assert (maxMeta->createCreatedBy == std::string (MAX_TORRENT_CREATE_CREATED_BY_BYTES, 'b'));
	assert (maxMeta->argument == "payload");
	assert (!ParseRequest (
		"I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 " + maxCommentHex + "66 " + maxCreatedByHex + " payload")
			.has_value ());
	assert (!ParseRequest (
		"I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 " + maxCommentHex + " " + maxCreatedByHex + "62 payload")
			.has_value ());
	const std::string overlongV2
		= "I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 - - " + std::string (MAX_REQUEST_LINE, 'a');
	auto tooLongV2 = ParseRequest (overlongV2);
	assert (!tooLongV2 && tooLongV2.error ().code == ErrorCode::MalformedRequest);
	auto rates = ParseRequest ("I2PDTUI/1 TORRENT-LIMITS 2 0 1048576 200");
	const auto sorted = ParseRequest ("I2PDTUI/1 TORRENT-PAGE 2 0 list 0 16 0 0 size desc long name");
	assert (sorted && sorted->listOrder == "size" && sorted->listDescending && !sorted->listCursor
		&& sorted->listFilter == "long name");
	const auto resumed = ParseRequest ("I2PDTUI/1 TORRENT-PAGE 2 0 list 16 16 841 72 ratio asc");
	assert (resumed && resumed->listCursor == 72 && resumed->pageRevision == 841 && resumed->listFilter.empty ());
	for (auto bad : { "0 16 0 1 size asc", "0 16 3 0 size asc", "16 16 3 1 size asc term", "0 16 0 0 size side",
			 "0 16 0 0 unknown desc", "0 16 0 0 peers desc bad\tinput" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-PAGE 2 0 list ") + bad));
	assert (
		!ParseRequest (std::string ("I2PDTUI/1 TORRENT-PAGE 2 0 list 0 16 0 0 name asc ") + std::string (257, 'x')));
	const auto magnetPreview = ParseRequest ("I2PDTUI/1 TORRENT-MAGNET 2 7 841 1 512");
	assert (magnetPreview && magnetPreview->type == RequestType::TorrentPage && magnetPreview->argument == "magnet"
		&& magnetPreview->pageRevision == 841 && magnetPreview->magnetSlots == std::vector<uint32_t> ({ 1, 512 }));
	for (auto bad : { "0 841 1", "7 0 1", "7 841", "7 841 0", "7 841 513", "7 841 1 1", "7 841 http://test.i2p/",
			 "7 841 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-MAGNET 2 ") + bad));
	auto page = ParseRequest ("I2PDTUI/1 TORRENT-PAGE 2 7 files 992 16 841");
	assert (page && page->type == RequestType::TorrentPage && page->pageRevision == 841 && page->pageOffset == 992
		&& page->argument == "files");
	auto fetch = ParseRequest ("I2PDTUI/1 TORRENT-FETCH 2 9 http://site.i2p/file");
	assert (fetch && fetch->type == RequestType::TorrentFetch && fetch->pageRevision == 9
		&& fetch->argument == "http://site.i2p/file");
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-FETCH-CANCEL 0 0"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-FETCH-CONFIRM 0 9 extra"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-FETCH 0 9 file:///test"));
	auto idle = ParseRequest ("I2PDTUI/1 TORRENT-IDLE 2 841 on");
	auto startup = ParseRequest ("I2PDTUI/1 TORRENT-STARTUP 2 841 pause");
	auto savedRates = ParseRequest ("I2PDTUI/1 TORRENT-LIMITS-SAVE 2 841 0 8 20");
	assert (savedRates && savedRates->pageRevision == 841 && savedRates->uploadKiB == 8);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-LIMITS-SAVE 2 0 0 8 20"));
	assert (savedRates && savedRates->persistLimits && !savedRates->peerCeiling);
	auto capped = ParseRequest ("I2PDTUI/1 TORRENT-LIMITS-SAVE 2 841 0 8 20 40");
	assert (capped && capped->persistLimits && capped->peerCeiling == 40 && capped->pageRevision == 841);
	auto runtime = ParseRequest ("I2PDTUI/1 TORRENT-LIMITS-SET 2 841 0 8 20 1");
	assert (runtime && !runtime->persistLimits && runtime->peerCeiling == 1 && runtime->pageRevision == 841);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-LIMITS 2 0 8 20 40"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-LIMITS-SET 2 0 0 8 20 1"));
	for (const auto * bad : { "0", "41", "-1", "3 4", "1x" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-LIMITS-SAVE 2 841 0 8 20 ") + bad));
	assert (startup && startup->type == RequestType::TorrentStartup && startup->argument == "pause");
	assert (ParseRequest ("I2PDTUI/1 TORRENT-STARTUP 2 841 1440"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-STARTUP 2 841 history-on"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-STARTUP 2 841 history-off"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-STARTUP 2 841 history-clear"));
	for (const auto invalid : { "2 0 pause", "2 841 1441", "2 841 pause 5", "2 841 -1" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-STARTUP ") + invalid));
	assert (idle && idle->type == RequestType::TorrentIdle && idle->pageRevision == 841 && idle->argument == "on");
	for (const auto invalid : { "0 0 on", "-1 2 off", "0 2 off extra", "0 1 disabled" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-IDLE ") + invalid));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-INBOX 2 98 on"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-INBOX 2 98 approve 7"));
	for (auto bad : { "0 on", "98 off other", "98 drop 8", "98 approve file.torrent", "98 delete 1" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-INBOX 2 ") + bad));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-CATALOG 2 98 add http://test.i2p/announce"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-CATALOG 2 98 remove 0"));
	auto named = ParseRequest ("I2PDTUI/1 TORRENT-CATALOG 2 98 put 0 private Test http://test.i2p/announce");
	assert (named && named->argument == "put 0 private Test http://test.i2p/announce");
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CATALOG 2 98 put 17 manual N http://test.i2p/announce"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CATALOG 2 98 put 1 none N http://test.i2p/announce"));
	for (auto bad : { "0 reset", "98 reset 1", "98 remove 16", "98 add http://test.i2p/announce?a=b" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-CATALOG 2 ") + bad));
	assert (TorrentMatchesFilter ("", "", ""));
	assert (TorrentMatchesFilter ("eX", "Example", ""));
	assert (TorrentMatchesFilter ("1F", "", "a1fc"));
	assert (TorrentMatchesFilter ("中文", "a中文b", ""));
	assert (!TorrentMatchesFilter ("other", "Example", "a1fc"));
	assert (NextTorrentPage (true, 123, 0, 16, 33, 16) == 16);
	assert (NextTorrentPage (true, 123, 16, 16, 33, 32) == 32);
	assert (!NextTorrentPage (true, 123, 32, 1, 33, 0));
	assert (NextTorrentPage (false, 123, 16, 16, 33, 32) == 0);
	assert (!NextTorrentPage (true, 123, 16, 16, 33, 16));
	assert (!NextTorrentPage (true, 123, 0, 16, 33, 17));
	assert (!NextTorrentPage (true, 0, 0, 16, 33, 16));
	auto batch = ParseRequest ("I2PDTUI/1 TORRENT-BATCH 0 123 start 1 17");
	assert (batch && batch->type == RequestType::TorrentBatch && batch->pageRevision == 123
		&& batch->selected.size () == 2 && batch->selected.back () == 17);
	for (auto bad : { "0 start 1", "3 stop", "4 remove 1", "4 stop 0", "4 stop 3 03",
			 "4 stop 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-BATCH 0 ") + bad));
	assert (ParseCommandDisposition ("result=ok\nid=42\ntunnel=3\n", "3") == CommandDisposition::Ok);
	assert (ParseCommandDisposition ("result=ok\ntunnel=0\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=\ncode=\nresult=ok\ntunnel=3\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=transit\ntunnel=\nresult=ok\ncode=ok\n") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=.\nresult=ok\ncode=ok\n") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=online\nresult=ok\ncode=ok\n", {}, "ADMIN TRANSIT OFF")
		== CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=online\nresult=ok\ncode=ok\n", {}, "ADMIN ONLINE OFF")
		== CommandDisposition::Ok);
	assert (MatchesAdminAction ("address-replace", "ADMIN ADDRESS-CAS 1 name label"));
	assert (MatchesAdminAction ("private-binding", "ADMIN PRIVATE-BIND 1 name label"));
	assert (MatchesAdminAction ("private-binding", "ADMIN PRIVATE-REMOVE 1 name label"));
	assert (MatchesAdminAction ("lease-access", "ADMIN ACCESS-IMPORT"));
	assert (MatchesAdminAction ("lease-access", "ADMIN ACCESS-REVOKE unused"));
	assert (MatchesAdminAction ("reseed", "ADMIN RESEED-LOCAL"));
	assert (MatchesAdminAction ("reload-tunnels", "ADMIN RELOAD TUNNELS"));
	assert (!MatchesAdminAction ("reseed", "ADMIN RESEED-CANCEL"));
	assert (!MatchesAdminAction ("reseed", "OTHER RESEED"));
	assert (ParseCommandDisposition ("result=ok\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("result=accepted\ntunnel=3\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("result=ok\ntunnel=3\npage.stale=1\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("result=error\ntunnel=3\npage.stale=1\n", "3") == CommandDisposition::Error);
	assert (ParseCommandDisposition ("result=error\ntunnel=3\ncommand.unknown=1\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("result=error\ntunnel=3\nmessage=command outcome unknown\n", "3")
		== CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=transit\nresult=accepted\ncode=accepted\n")
		== CommandDisposition::Accepted);
	assert (ParseCommandDisposition ("admin=transit\nresult=ok\ncode=failed\n") == CommandDisposition::Unknown);
	for (const auto * outcome : { "started", "stopped", "already-running", "already-stopped", "noop" })
	{
		const auto tail = std::string ("outcome=") + outcome + "\n";
		assert (ParseCommandDisposition ("admin=service-set\nresult=ok\ncode=ok\n" + tail) == CommandDisposition::Ok);
		assert (ParseCommandDisposition ("admin=service-set\nresult=error\ncode=failed\n" + tail)
			== CommandDisposition::Unknown);
	}
	for (const auto * outcome : { "unknown", "exists", "disabled" })
	{
		const auto tail = std::string ("outcome=") + outcome + "\n";
		assert (ParseCommandDisposition ("admin=reseed\nresult=error\ncode=failed\n" + tail)
			== CommandDisposition::Error);
		assert (ParseCommandDisposition ("admin=reseed\nresult=ok\ncode=ok\n" + tail) == CommandDisposition::Unknown);
	}
	assert (ParseCommandDisposition ("admin=reseed\nresult=accepted\ncode=accepted\noutcome=started\n")
		== CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("result=ok\ntunnel=3\noutcome=started\n", "3") == CommandDisposition::Unknown);
	assert (ParseCommandDisposition ("admin=online\nresult=ok\ncode=ok\n") == CommandDisposition::Ok);
	assert (ParseCommandDisposition ("admin=online\nresult=error\ncode=failed\nmessage=x\\nresult=ok\n")
		== CommandDisposition::Error);
	assert (ParseCommandDisposition ("result=error\n") == CommandDisposition::Error);
	for (const auto * bad : { "", "message=result=ok\n", "other.result=ok\n", "result=OK\n", "result=ok",
			 "result=ok\nresult=ok\n", "result=error\nresult=ok\n", "result=ok\nid=1\nid=2\n",
			 "result=ok\r\n", "result=ok\nbad name=ok\n", "result=ok\nbroken" })
		assert (ParseCommandDisposition (std::string ("admin=online\ncode=ok\n") + bad) == CommandDisposition::Unknown);
	assert (ParseCommandDisposition (std::string ("admin=online\ncode=ok\n") + std::string ("result=ok\nx=\0\n", 14))
		== CommandDisposition::Unknown);
	std::string crowded = "admin=online\nresult=ok\ncode=ok\n";
	for (unsigned i = 0; i < 32; ++i) crowded += std::to_string (i) + "=x\n";
	assert (ParseCommandDisposition (crowded) == CommandDisposition::Unknown);
	const auto outcomes = ParseTorrentOutcomes ("1:accepted 17:busy", 123, 123, { 1, 17 });
	assert (outcomes.size () == 2 && outcomes[0].first == 1 && outcomes[0].second == "accepted"
		&& outcomes[1].first == 17 && outcomes[1].second == "busy");
	assert (ParseTorrentOutcomes ("1:unknown 17:missing", 123, 123, { 1, 17 }).size () == 2);
	assert (ParseTorrentOutcomes ("1:unchanged 17:blocked", 123, 123, { 1, 17 }).size () == 2);
	assert (ParseTorrentOutcomes ("1:accepted 17:busy", 124, 123, { 1, 17 }).empty ());
	for (auto bad : { "", "1:accepted", "1:accepted 1:accepted", "1:busy 17:busy 18:unknown", "1:unknown 17:other",
			 "1:busy 18:blocked", "17:accepted 1:busy", "01:accepted 17:busy" })
		assert (ParseTorrentOutcomes (bad, 123, 123, { 1, 17 }).empty ());
	for (int mask = 0; mask <= 3; ++mask)
	{
		const auto view = "comment-view " + std::to_string (mask);
		const auto update = ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 " + view);
		assert (update && update->pageRevision == 841 && update->argument == view);
	}
	for (auto bad : { "", "-1", "4", "03", "1 extra" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-POLICY 2 7 841 comment-view ") + bad));
	auto vote = ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 rating 12 0");
	assert (vote && vote->pageRevision == 841 && vote->argument == "rating 12 0");
	for (auto bad : { "0 1", "3 6", "5 -1", "2 4 5", "1", "9223372036854775807 1" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-POLICY 2 7 841 rating ") + bad));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 web-on"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 web-off"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-PAGE 2 7 web 16 16 841"));
	const auto selectWeb = ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 web-select 32");
	assert (selectWeb && selectWeb->argument == "web-select 32" && selectWeb->pageRevision == 841);
	for (auto bad : { "0", "33", "1 2", "http://host.i2p/" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-POLICY 2 7 841 web-select ") + bad));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 web-on other.i2p"));
	auto policy = ParseRequest ("I2PDTUI/1 TORRENT-POLICY 2 7 841 sequence-on");
	assert (policy && policy->type == RequestType::TorrentPolicy && policy->pageRevision == 841
		&& policy->argument == "sequence-on");
	for (const auto invalid : { "0 0 1 history-on", "1 7 0 history-off", "1 2 3 history-clear extra", "0 1 1 on" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-POLICY ") + invalid));
	auto primary = ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-EDIT 2 7 841 3 2 1");
	assert (primary && primary->type == RequestType::TorrentEditTracker && primary->trackerSlot == 3
		&& primary->trackerTier == 2 && primary->trackerPrimary && primary->pageRevision == 841);
	assert (ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-EDIT 2 7 841 1 0 2"));
	assert (ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-EDIT 2 7 841 0 1 0 http://a.i2p/announce"));
	for (auto bad : { "0 1 0 1", "1 0 0 1", "1 0 0 2", "1 1 1 2", "1 513 0 1", "1 1 0 3", "1 1 0 2 http://a.i2p/",
			 "1 1 0 1 http://a.i2p/ extra" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-TRACKER-EDIT 2 7 ") + bad));
	auto fileGroup = ParseRequest ("I2PDTUI/1 TORRENT-FILES-SET 2 7 841 files 0:1 9999:2");
	assert (fileGroup && fileGroup->type == RequestType::TorrentFileSet && fileGroup->pageRevision == 841
		&& !fileGroup->fileFolder && fileGroup->filePriorities.size () == 2
		&& fileGroup->filePriorities.back ().first == 9999);
	assert (ParseRequest ("I2PDTUI/1 TORRENT-FILES-SET 2 7 841 folder 10:0"));
	for (auto bad : { "0 files 0:2", "1 files", "1 files 0:1 0:2", "1 files 10000:1", "1 files 2:3",
			 "1 files 0:", "1 files 0", "1 folder 0:1 1:1", "1 folder ../a:0", "1 files 3:1 4:2x" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-FILES-SET 2 7 ") + bad));
	std::string bulkFiles = "I2PDTUI/1 TORRENT-FILES-SET 2 7 841 files";
	for (unsigned i = 0; i < 128; ++i) bulkFiles += " " + std::to_string (i) + ":2";
	assert (ParseRequest (bulkFiles) && !ParseRequest (bulkFiles + " 128:0"));
	auto edit = ParseRequest ("I2PDTUI/1 TORRENT-FILE-SET 2 7 841 1000 2");
	assert (edit && edit->type == RequestType::TorrentFileSet && edit->argument == "1000 2");
	for (const auto * invalid : { "PAGE 0 0 files 0 16 0", "PAGE 0 2 list 0 16 0", "PAGE 0 1 bogus 0 1 1",
			 "PAGE 0 1 peers 5 1 0", "PAGE 0 1 trackers 0 17 1", "FILE-SET 0 2 0 1 2", "FILE-SET 0 2 7 10000 0",
			 "FILE-SET 0 2 7 1 3", "FILE-SET 0 2 7 1 1 extra" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-") + invalid));
	assert (rates && rates->type == RequestType::TorrentLimits && rates->tunnelIndex == 2);
	assert (!rates->downloadKiB && rates->uploadKiB == 1048576 && rates->uploadSlots == 200);
	for (const auto * bad :
		{ "0 1 1", "0 1 -1 1", "0 +1 0 2", "0 0 0 0", "0 0 0 201", "0 1 1 1 files", "0 1048577 0 1", "0 0 1048577 1" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-LIMITS ") + bad));

	auto create = ParseRequest ("I2PDTUI/1 TORRENT-CREATE 0 payload");
	assert (create && create->type == RequestType::TorrentCreate && create->argument == "payload");
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE 0"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE 0 bad\x01path"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE 0 bad\x7fpath"));

	auto tracker = ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-ADD 0 12 http://tracker.i2p/a");
	assert (tracker && tracker->type == RequestType::TorrentAddTracker && tracker->torrentId == 12);
	assert (tracker->argument == "http://tracker.i2p/a");
	auto removeTracker = ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-REMOVE 1 3 http://tracker.i2p/a");
	assert (removeTracker && removeTracker->type == RequestType::TorrentRemoveTracker);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-ADD 0 1"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-REMOVE 0 -1 http://tracker.i2p/a"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-TRACKER-ADD 0 1 " + std::string (MAX_TORRENT_ARGUMENT_LENGTH + 1, 'a')));

	auto state = ParseRequest ("I2PDTUI/1 STATE");
	assert (state.has_value ());
	assert (state->type == RequestType::State);
	auto progress = ParseRequest ("I2PDTUI/1 PROGRESS");
	assert (progress && progress->type == RequestType::Progress);
	assert (!ParseRequest ("I2PDTUI/1 PROGRESS extra"));

	auto ping = ParseRequest ("I2PDTUI/1 PING");
	assert (ping.has_value ());
	assert (ping->type == RequestType::Ping);

	auto logs = ParseRequest ("I2PDTUI/1 LOGS 42 10");
	assert (logs.has_value ());
	assert (logs->type == RequestType::Logs);
	assert (logs->after == 42);
	assert (logs->limit == 10);

	auto peers = ParseRequest ("I2PDTUI/1 PEERS");
	assert (peers.has_value ());
	assert (peers->limit == MAX_PEER_RECORDS_PER_REQUEST);

	auto connections = ParseRequest ("I2PDTUI/1 CONNECTIONS 25");
	assert (connections.has_value ());
	assert (connections->type == RequestType::Connections);
	assert (connections->limit == 25);
	assert (!ParseRequest ("I2PDTUI/1 CONNECTIONS 0").has_value ());
	auto clampedConnections = ParseRequest ("I2PDTUI/1 CONNECTIONS 201");
	assert (clampedConnections.has_value ());
	assert (clampedConnections->limit == MAX_CONNECTION_RECORDS_PER_REQUEST);

	auto summary = ParseRequest ("I2PDTUI/1 TRUST");
	assert (summary && summary->type == RequestType::Trust && !summary->limit);
	auto trustPage = ParseRequest ("I2PDTUI/1 TRUST 1020");
	assert (trustPage && trustPage->pageOffset == 1020 && trustPage->limit == 6);
	assert (!ParseRequest ("I2PDTUI/1 TRUST 1024"));
	assert (!ParseRequest ("I2PDTUI/1 TRUST 0 file"));
	auto netdb = ParseRequest ("I2PDTUI/1 NETDB");
	assert (netdb.has_value ());
	assert (netdb->type == RequestType::NetDb);

	auto pageQuery = ParseRequest ("I2PDTUI/1 NETDB-PAGE routers ff 200 4294967297");
	assert (pageQuery && pageQuery->pageRevision == 4294967297ULL && pageQuery->pageOffset == 200);
	assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE routers ff 200 0"));
	assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE leases ff 0 0"));
	for (const bool routers : { true, false })
	{
		const auto options = DirectoryFilters (routers);
		auto current = options.front ();
		const std::string prefix = routers ? "I2PDTUI/1 NETDB-PAGE routers " : "I2PDTUI/1 NETDB-PAGE leases ";
		for (auto option : options)
		{
			assert (option == current);
			const auto parsed = ParseRequest (prefix + std::string (option) + " 8000 42");
			assert (parsed && parsed->argument == option && parsed->limit == 200);
			current = NextDirectoryFilter (routers, current);
		}
		assert (current == "all" && NextDirectoryFilter (routers, "unknown") == "all");
	}
	assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE routers encrypted 0 0"));
	assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE leases family 0 0"));
	assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE routers all 8200 1"));
	{
		for (auto sig : RouterFilter::signatures)
			for (auto enc : RouterFilter::encryption)
			{
				const auto filter = "ff:" + std::string (sig) + ":" + std::string (enc);
				const auto query = ParseRequest ("I2PDTUI/1 NETDB-PAGE routers " + filter + " 200 1");
				assert (query && query->argument == filter);
				const auto decoded = RouterFilter::Parse (query->argument);
				assert (decoded && decoded->capability == "ff");
				assert (decoded->Matches (7, 4) == ((sig == "*" || sig == "7") && (enc == "*" || enc == "4")));
			}
		for (auto bad : { "ff:7", "ff:7:4:", "all:07:4", "ff:4:4", "ff:7:99", "v4::4", "*:7:*" })
			assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE routers " + std::string (bad) + " 0 0"));
		assert (!ParseRequest ("I2PDTUI/1 NETDB-PAGE leases all:*:* 0 0"));
	}
	assert (ParseRequest ("I2PDTUI/1 NETWORK-POLICY"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN NETWORK-POLICY 0/256/128/256/3/3/3/3"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NETWORK-POLICY 0/256/128/256/3/3/3/3/1"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NETWORK-POLICY 0/256/128/256/3/3/0/3"));
	const auto join = ParseRequest ("I2PDTUI/1 ADMIN FAMILY-SET - example");
	assert (ParseRequest ("I2PDTUI/1 ACCESS-LIST"));
	assert (ParseRequest ("I2PDTUI/1 ACCESS-PREPARE"));
	assert (!ParseRequest ("I2PDTUI/1 ACCESS-PREPARE extra"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN ACCESS-IMPORT"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ACCESS-IMPORT extra"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ACCESS-REVOKE name"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN ACCESS-REVOKE 0123456789abcdef0123456789abcdef"));
	assert (join && join->type == RequestType::AdminSetFamily && join->argument == "-" && join->argument2 == "example");
	assert (!join->enabled);
	const auto savedFamily = ParseRequest ("I2PDTUI/1 ADMIN FAMILY-SAVE - example");
	assert (savedFamily && savedFamily->type == RequestType::AdminSetFamily && savedFamily->enabled);
	assert (ParseRequest ("I2PDTUI/1 ADMIN FAMILY-SAVE example -"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN FAMILY-SET example -"));
	for (const char * invalid : { "- -", "same same", "a", "a b c", "a ../key", "- Upper", "- a..b", "- com1",
			 "- nul.test", "- 123456789012345678901234567890123" })
	{
		assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN FAMILY-SET ") + invalid));
		assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN FAMILY-SAVE ") + invalid));
	}
	assert (ParseRequest ("I2PDTUI/1 ADMIN PEERTEST 4"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN PEERTEST 6"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN PEERTEST 5"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN PEERTEST 4 6"));
	auto netdbRouters = ParseRequest ("I2PDTUI/1 NETDB-ROUTERS");
	assert (netdbRouters.has_value ());
	assert (netdbRouters->type == RequestType::NetDbRouters);
	assert (netdbRouters->limit == MAX_NETDB_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 NETDB-ROUTERS 0").has_value ());
	auto netdbLeaseSets = ParseRequest ("I2PDTUI/1 NETDB-LEASESETS 10");
	assert (netdbLeaseSets.has_value ());
	assert (netdbLeaseSets->type == RequestType::NetDbLeaseSets);
	assert (netdbLeaseSets->limit == 10);

	auto transitOn = ParseRequest ("I2PDTUI/1 ADMIN TRANSIT ON");
	assert (transitOn.has_value ());
	assert (transitOn->type == RequestType::AdminTransit);
	assert (transitOn->enabled);
	auto transitOff = ParseRequest ("I2PDTUI/1 ADMIN TRANSIT OFF");
	assert (transitOff.has_value ());
	assert (transitOff->type == RequestType::AdminTransit);
	assert (!transitOff->enabled);
	auto onlineOn = ParseRequest ("I2PDTUI/1 ADMIN ONLINE ON");
	assert (onlineOn.has_value ());
	assert (onlineOn->type == RequestType::AdminOnline && onlineOn->enabled);
	auto onlineOff = ParseRequest ("I2PDTUI/1 ADMIN ONLINE OFF");
	assert (onlineOff.has_value ());
	assert (onlineOff->type == RequestType::AdminOnline && !onlineOff->enabled);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ONLINE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ONLINE MAYBE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ONLINE ON extra").has_value ());
	auto logReopen = ParseRequest ("I2PDTUI/1 ADMIN LOG-REOPEN");
	assert (logReopen.has_value ());
	assert (logReopen->type == RequestType::AdminLogReopen);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOG-REOPEN now").has_value ());
	auto logLevel = ParseRequest ("I2PDTUI/1 ADMIN LOGLEVEL warn");
	assert (logLevel.has_value ());
	assert (logLevel->type == RequestType::AdminLogLevel);
	assert (logLevel->argument == "warn");
	assert (!ParseRequest ("I2PDTUI/1 ADMIN").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TRANSIT").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TRANSIT MAYBE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOGLEVEL verbose").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOGLEVEL INFO").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TRANSIT ON extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NOPE ON").has_value ());

	auto destinations = ParseRequest ("I2PDTUI/1 DESTINATIONS");
	assert (destinations.has_value ());
	assert (destinations->type == RequestType::Destinations);

	auto services = ParseRequest ("I2PDTUI/1 SERVICES");
	assert (services.has_value ());
	assert (services->type == RequestType::Services);
	assert (services->limit == MAX_SERVICE_RECORDS_PER_REQUEST);
	auto limitedServices = ParseRequest ("I2PDTUI/1 SERVICES 25");
	assert (limitedServices.has_value () && limitedServices->limit == 25);
	assert (!ParseRequest ("I2PDTUI/1 SERVICES 0").has_value ());
	auto clampedServices = ParseRequest ("I2PDTUI/1 SERVICES 201");
	assert (clampedServices.has_value () && clampedServices->limit == MAX_SERVICE_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 SERVICES 1 extra").has_value ());

	const std::string runtimePrefix =
		"service=sam|SAM bridge|local control||1\nservice.count=1\nservice.truncated=1\n"
		"runtime.service=sam|1|0\nruntime.service=bob|0|1\nruntime.service=i2cp|0|0\n";
	const std::string runtimeCount = "runtime.service.count=4\n";
	const auto runtimePayload = runtimePrefix + "runtime.service=i2pcontrol|1|1\n";
	const auto rows = ParseRuntimeServices (runtimePayload + runtimeCount);
	assert (rows.size () == 4);
	assert (rows[0].id == "sam" && rows[0].running && !rows[0].configured);
	assert (rows[1].id == "bob" && !rows[1].running && rows[1].configured);
	assert (rows[2].id == "i2cp" && !rows[2].running && !rows[2].configured);
	assert (rows[3].id == "i2pcontrol" && rows[3].running && rows[3].configured);
	assert (ParseRuntimeServices (runtimePrefix + runtimeCount).empty ());
	assert (ParseRuntimeServices (runtimePayload).empty ());
	assert (ParseRuntimeServices (runtimePayload + runtimeCount + runtimeCount).empty ());
	assert (ParseRuntimeServices (runtimePayload + "runtime.service.count=3\n").empty ());
	for (const auto *invalid : { "sam|1|1", "unknown|1|0", "i2pcontrol|2|0",
			 "i2pcontrol|1|2", "i2pcontrol|1", "i2pcontrol|1|1|", "i2pcontrol" })
		assert (ParseRuntimeServices (runtimePrefix + "runtime.service=" + invalid + "\n" + runtimeCount).empty ());

	// Bounds, versions and surface syntax are validated before dispatch.
	assert (!ParseRequest ("I2PDTUI/2 STATE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 UNKNOWN").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 LOGS x").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 LOGS 0 999999").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 PEERS 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 STATE extra").has_value ());
	// Invalid UTF-8 and C0/DEL/C1 controls are rejected before any command
	// branch can copy them into a fixed operand.
	for (const auto & bad : { std::string ("I2PDTUI/1 STATE\xFF"), std::string ("I2PDTUI/1 STATE\xC2\x80"),
			 std::string ("I2PDTUI/1 STATE\t") })
	{
		const auto rejected = ParseRequest (bad);
		assert (!rejected && rejected.error ().code == ErrorCode::BadArgument);
	}
	// Repeated separators are tolerated, leading/trailing whitespace is
	// not.
	assert (ParseRequest ("I2PDTUI/1  STATE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 STATE ").has_value ());
	assert (!ParseRequest (std::string (MAX_REQUEST_LINE + 1, 'A')).has_value ());
}

static void TestRequestLineFeed ()
{
	std::string pending;
	std::vector<std::string> lines;
	const auto collect = [&lines] (std::string_view line)
	{
		lines.emplace_back (line);
		return true;
	};
	const std::string prefix = "I2PDTUI/1";
	const std::string suffix = "PING";
	const std::string longLine = prefix + std::string (3000, ' ') + suffix;
	std::string burst = longLine + "\n" + longLine + "\n";
	assert (burst.size () > MAX_REQUEST_LINE + 1);
	assert (FeedRequestLines (pending, std::string_view (burst).substr (0, 50), collect) == RequestLineFeed::NeedMore);
	assert (FeedRequestLines (pending, std::string_view (burst).substr (50), collect) == RequestLineFeed::NeedMore);
	assert (pending.empty () && lines.size () == 2 && lines[0] == longLine && lines[1] == longLine);

	// A CRLF line is delivered without the terminator, including an exact
	// MAX_REQUEST_LINE line.
	lines.clear ();
	const std::string exact = prefix + std::string (MAX_REQUEST_LINE - prefix.size () - suffix.size (), ' ') + suffix;
	assert (exact.size () == MAX_REQUEST_LINE);
	assert (FeedRequestLines (pending, exact + "\r\n", collect) == RequestLineFeed::NeedMore);
	assert (lines.size () == 1 && lines[0] == exact);

	// A completed overlong line and an impossible partial tail both fail
	// closed with the accumulator cleared.
	lines.clear ();
	std::string overlong (MAX_REQUEST_LINE + 1, 'A');
	pending = overlong;
	assert (FeedRequestLines (pending, "\n", collect) == RequestLineFeed::TooLong);
	assert (pending.empty () && lines.empty ());
	assert (FeedRequestLines (pending, std::string (MAX_REQUEST_LINE + 2, 'A'), collect) == RequestLineFeed::TooLong);
	assert (pending.empty () && lines.empty ());

	// A false callback stops immediately and discards queued bytes.
	int calls = 0;
	const auto stop = [&calls] (std::string_view)
	{
		++calls;
		return false;
	};
	assert (FeedRequestLines (pending, "a\nb\n", stop) == RequestLineFeed::Stopped);
	assert (calls == 1 && pending.empty ());
}

static void TestCommentRequests ()
{
#ifndef NO_TORRENTS
	static_assert (MAX_TORRENT_COMMENT_OWNER_UNITS == i2p::torrents::MAX_COMMENT_OWNER_UNITS,
		"TUI and engine comment owner bounds must match");
	static_assert (MAX_TORRENT_COMMENT_TEXT_UNITS == i2p::torrents::MAX_COMMENT_TEXT_UNITS,
		"TUI and engine comment text bounds must match");
#endif
	const auto on = ParseRequest ("I2PDTUI/1 TORRENT-COMMENTS 0 3 ON");
	assert (on && on->type == RequestType::TorrentCommentsEnable && on->argument == "ON");
	const auto off = ParseRequest ("I2PDTUI/1 TORRENT-COMMENTS 0 3 OFF");
	assert (off && off->type == RequestType::TorrentCommentsEnable && off->argument == "OFF");
	{
		const auto missing = ParseRequest ("I2PDTUI/1 TORRENT-COMMENTS 0 3");
		assert (!missing && missing.error ().code == ErrorCode::BadArgument);
	}
	for (const auto * bad : { "on", "ON extra", "OFF extra", "ON\t" })
	{
		const auto rejected = ParseRequest (std::string ("I2PDTUI/1 TORRENT-COMMENTS 0 3 ") + bad);
		assert (!rejected && rejected.error ().code == ErrorCode::BadArgument);
	}
	const auto add = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 author|text");
	assert (add && add->type == RequestType::TorrentCommentAdd && add->argument == "4 author|text");
	// Anonymous rating-only comments and text containing a pipe are valid.
	const auto ratingOnly = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 5 |");
	assert (ratingOnly && ratingOnly->argument == "5 |");
	const auto pipedText = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 0 a|b|c");
	assert (pipedText && pipedText->argument == "0 a|b|c");
	const std::string ownerLimit (MAX_TORRENT_COMMENT_OWNER_UNITS, 'o');
	assert (ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 " + ownerLimit + "|x"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 " + ownerLimit + "o|x"));
	const std::string textLimit (MAX_TORRENT_COMMENT_TEXT_UNITS, 't');
	assert (ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 0 a|" + textLimit));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 0 a|" + textLimit + "t"));
	const std::string emoji = "\xF0\x9F\x98\x80";
	std::string emojiOwner;
	for (int i = 0; i < 16; ++i) emojiOwner += emoji;
	assert (ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 " + emojiOwner + "|x"));
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 " + emojiOwner + emoji + "|x"));
	for (const auto * bad : { "6 a|b", "-1 a|b", "99999999999999999999 a|b", "4", "4 missing-pipe", "0 |", "0 a|",
			 "4 a|b\xC2\x80", "4 a\xFF|b" })
	{
		const auto rejected = ParseRequest (std::string ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 ") + bad);
		assert (!rejected && rejected.error ().code == ErrorCode::BadArgument);
	}
	const auto hide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 42");
	assert (hide && hide->type == RequestType::TorrentCommentHide && hide->argument == "42");
	const auto unhide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3 42");
	assert (unhide && unhide->type == RequestType::TorrentCommentUnhide && unhide->argument == "42");
	const auto canonical = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 0042");
	assert (canonical && canonical->argument == "42");
	const auto maxId = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 " + std::to_string (MAX_TORRENT_COMMENT_ID));
	assert (maxId && maxId->argument == std::to_string (MAX_TORRENT_COMMENT_ID));
	for (const char * command : { "I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3", "I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3" })
	{
		const auto missing = ParseRequest (command);
		assert (!missing && missing.error ().code == ErrorCode::BadArgument);
	}
	for (const auto * bad :
		{ "0", "-1", "42 extra", "18446744073709551616", "9223372036854775807", "999999999999999999999999999999" })
	{
		for (const char * command : { "I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 ", "I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3 " })
		{
			const auto rejected = ParseRequest (std::string (command) + bad);
			assert (!rejected && rejected.error ().code == ErrorCode::BadArgument);
		}
	}
}

static void TestTorrentCreateV3 ()
{
	// V3 adds a webSeedCount and that many URL tokens between the V2
	// metadata tokens and the source. The parser enforces only structural
	// count/length bounds and privacy; the engine validates the I2P HTTP
	// resource authority and the encoded url-list capacity.
	const auto v3Absent = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 0 payload");
	assert (v3Absent && v3Absent->type == RequestType::TorrentCreateV3 && !v3Absent->createPrivate);
	assert (!v3Absent->createPieceLength && v3Absent->createTrackers.empty ());
	assert (v3Absent->createComment.empty () && v3Absent->createCreatedBy.empty ());
	assert (v3Absent->createWebSeeds.empty () && v3Absent->argument == "payload");
	const auto v3Full = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 1 1048576 public 2 "
									  "0:http://a.i2p/a 1:udp://b.i2p/a 68656c6c6f 6f70656e69327064 "
									  "2 http://seed.i2p/files http://next.i2p:81/private My files");
	assert (v3Full && v3Full->type == RequestType::TorrentCreateV3 && v3Full->tunnelIndex == 1u);
	assert (v3Full->createPieceLength == 1048576 && !v3Full->createPrivate);
	assert (v3Full->createTrackers.size () == 2 && v3Full->createTrackers.front ().size () == 1);
	assert (v3Full->createComment == "hello" && v3Full->createCreatedBy == "openi2pd");
	assert (
		v3Full->createWebSeeds == std::vector<std::string> ({ "http://seed.i2p/files", "http://next.i2p:81/private" }));
	assert (v3Full->argument == "My files");
	const auto v3Private = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 0 0 private 1 0:http://a.i2p/a - - 0 payload");
	assert (v3Private && v3Private->type == RequestType::TorrentCreateV3 && v3Private->createPrivate);
	assert (v3Private->createWebSeeds.empty () && v3Private->argument == "payload");

	const auto privateWebSeed = ParseRequest (
		"I2PDTUI/1 TORRENT-CREATE-V3 0 0 private 1 0:http://a.i2p/a - - 1 http://secret.i2p/files payload");
	assert (!privateWebSeed && privateWebSeed.error ().code == ErrorCode::BadArgument);
	assert (privateWebSeed.error ().message.find ("http://secret.i2p/files") == std::string_view::npos);

	for (const auto * bad : { "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - payload",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - x payload",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - -1 payload",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 4294967296 payload",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 33 payload",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1 payload", "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 0",
			 "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1 http://seed.i2p/files" })
	{
		const auto rejected = ParseRequest (bad);
		assert (!rejected && rejected.error ().code == ErrorCode::BadArgument);
	}

	const std::string maxUrl (MAX_TORRENT_CREATE_WEB_SEED_LENGTH, 'a');
	auto maxWeb = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1 " + maxUrl + " payload");
	assert (maxWeb && maxWeb->createWebSeeds.size () == 1 && maxWeb->createWebSeeds.front () == maxUrl);
	assert (maxWeb->argument == "payload");
	const std::string overlongWebUrl = "http://" + std::string (MAX_TORRENT_CREATE_WEB_SEED_LENGTH, 'z');
	auto overlongWeb = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1 " + overlongWebUrl + " payload");
	assert (!overlongWeb && overlongWeb.error ().code == ErrorCode::BadArgument);
	assert (overlongWeb.error ().message.find (overlongWebUrl) == std::string_view::npos);
	const auto controlWeb
		= ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 1 http://seed.i2p/a\x01 payload");
	assert (!controlWeb && controlWeb.error ().code == ErrorCode::BadArgument);
	assert (controlWeb.error ().message.find ("http://seed.i2p/a") == std::string_view::npos);

	std::string manyPrefix
		= "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - " + std::to_string (MAX_TORRENT_CREATE_WEB_SEEDS);
	std::vector<std::string> manyUrls;
	for (size_t i = 0; i < MAX_TORRENT_CREATE_WEB_SEEDS; ++i)
	{
		manyUrls.push_back ("http://seed" + std::to_string (i) + ".i2p/files");
		manyPrefix += " " + manyUrls.back ();
	}
	manyPrefix += " payload";
	auto manyWeb = ParseRequest (manyPrefix);
	assert (manyWeb && manyWeb->createWebSeeds == manyUrls && manyWeb->argument == "payload");

	const std::string overlongV3
		= "I2PDTUI/1 TORRENT-CREATE-V3 0 0 public 0 - - 0 " + std::string (MAX_REQUEST_LINE, 'a');
	auto tooLongV3 = ParseRequest (overlongV3);
	assert (!tooLongV3 && tooLongV3.error ().code == ErrorCode::MalformedRequest);

	// Existing V1 and V2 grammars keep their fields and default web seeds
	// to absent.
	auto v1Only = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 public 0 payload");
	assert (v1Only && v1Only->type == RequestType::TorrentCreateV1 && v1Only->createWebSeeds.empty ());
	auto v2Only = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V2 0 0 public 0 - - payload");
	assert (v2Only && v2Only->type == RequestType::TorrentCreateV2 && v2Only->createWebSeeds.empty ());
}

static void TestBoundedContainerWrites ()
{
	// Two seams connect an untrusted request line to a write that is not
	// simply a std::string append, and both are pinned here.
	//
	// 1. TORRENT-CREATE-V1 is the only request whose wire integer selects
	//    a container element: the tracker tier addresses an existing
	//    createTrackers entry or appends the next one. A tier above the
	//    current size must be refused before the index is formed, so the
	//    parser can never read or write an element that does not exist.
	// 2. A validated ADMIN argument is copied into fixed daemon storage.
	//    The protocol limit plus its terminator must fit that array,
	//    because the daemon copies with snprintf and a larger wire limit
	//    would silently truncate the value instead of rejecting it.
	const std::string_view prefix = "I2PDTUI/1 TORRENT-CREATE-V1 0 0 public 1 ";
	const auto refused = [prefix] (std::string_view tracker)
	{ return !ParseRequest (std::string (prefix) + std::string (tracker) + " payload").has_value (); };

	// Absent, empty, non-numeric, signed, out-of-range and over-long
	// tiers are all rejected rather than clamped.
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 public 1").has_value ());
	assert (refused (":"));
	assert (refused ("0:"));
	assert (refused ("x:http://a.i2p/a"));
	assert (refused ("-1:http://a.i2p/a"));
	assert (refused ("2:http://a.i2p/a")); // tier above the empty table
	assert (refused ("4294967296:http://a.i2p/a"));
	assert (refused ("18446744073709551616:http://a.i2p/a"));
	// The record bound covers the tier, its separator and the address, so a
	// record of exactly the limit is accepted. Without the positive control
	// the rejection below could come from any earlier rule: an over-long
	// token without a ':' is refused for the missing separator, not for its
	// length.
	const std::string longestRecord = "0:" + std::string (MAX_TORRENT_ARGUMENT_LENGTH - 2, 'a');
	auto longest = ParseRequest (std::string (prefix) + longestRecord + " payload");
	assert (longest.has_value ());
	assert (longest->createTrackers.size () == 1);
	assert (longest->createTrackers[0].size () == 1);
	assert (longest->createTrackers[0][0].size () == MAX_TORRENT_ARGUMENT_LENGTH - 2);
	assert (refused (longestRecord + "a"));
	// A gap is not filled in: one accepted tier is never "skipped over".
	assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 public 2 0:a 2:b payload")).has_value ());

	// An accepted tier is always < createTrackers.size() after the append,
	// and a repeated tier addresses the entry it already created.
	auto tiers = ParseRequest ("I2PDTUI/1 TORRENT-CREATE-V1 0 0 public 3 0:a 0:b 1:c payload");
	assert (tiers.has_value ());
	assert (tiers->createTrackers.size () == 2);
	assert (tiers->createTrackers[0].size () == 2);
	assert (tiers->createTrackers[0][0] == "a" && tiers->createTrackers[0][1] == "b");
	assert (tiers->createTrackers[1].size () == 1 && tiers->createTrackers[1][0] == "c");
	assert (tiers->argument == "payload");

	// The table can only grow to the declared tracker-record bound, one
	// entry per tier, and the last accepted tier is its size minus one.
	std::string many
		= "I2PDTUI/1 TORRENT-CREATE-V1 0 0 public " + std::to_string (MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST) + " ";
	for (size_t tier = 0; tier < MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST; ++tier)
	{
		many.append (std::to_string (tier));
		many.append (":a ");
	}
	many.append ("payload");
	auto expanded = ParseRequest (many);
	assert (expanded.has_value ());
	assert (expanded->createTrackers.size () == MAX_TORRENT_TRACKER_RECORDS_PER_REQUEST);
	for (const auto & entries : expanded->createTrackers) assert (entries.size () == 1 && entries.front () == "a");
	assert (expanded->argument == "payload");

	// The daemon's fixed admin storage: name[256] and destination[1025].
	// Every accepted admin argument, plus its terminator, has to fit.
	static_assert (MAX_ADDRESS_NAME_LENGTH + 1 <= sizeof (AdminCommand::name),
		"ADDRESS-REMOVE/BLOCK/UNBLOCK name must fit AdminCommand::name");
	static_assert (MAX_ADDRESS_ADD_NAME_LENGTH + 1 <= sizeof (AdminCommand::name),
		"ADDRESS-ADD/REPLACE name must fit AdminCommand::name");
	static_assert (MAX_TUNNEL_SERVICE_NAME_LENGTH + 1 <= sizeof (AdminCommand::name),
		"TUNNEL-START/STOP service name must fit AdminCommand::name");
	static_assert (MAX_ROUTER_HASH_TEXT_LENGTH + 1 <= sizeof (AdminCommand::name),
		"NETDB-BAN/UNBAN router hash must fit AdminCommand::name");
	static_assert (MAX_ADDRESS_DESTINATION_LENGTH + 1 <= sizeof (AdminCommand::destination),
		"ADDRESS destination must fit AdminCommand::destination");
	static_assert (MAX_SUBSCRIPTION_URL_LENGTH + 1 <= sizeof (AdminCommand::destination),
		"subscription URL must fit AdminCommand::destination");

	// Every documented argument bound has to be expressible inside one
	// request line. A bound at or above MAX_REQUEST_LINE would be
	// unreachable, so the rejection it documents would silently become
	// dead code.
	static_assert (MAX_TORRENT_ARGUMENT_LENGTH < MAX_REQUEST_LINE);
	static_assert (MAX_ADDRESS_DESTINATION_LENGTH < MAX_REQUEST_LINE);
	static_assert (MAX_SUBSCRIPTION_URL_LENGTH < MAX_REQUEST_LINE);
	static_assert (MAX_TUNNEL_SERVICE_NAME_LENGTH < MAX_REQUEST_LINE);
	static_assert (MAX_ROUTER_HASH_TEXT_LENGTH < MAX_REQUEST_LINE);
	static_assert (MAX_FIELD_NAME < MAX_REQUEST_LINE);
}

static void TestResponseHeader ()
{
	auto ok = ParseResponseHeader ("I2PDTUI/1 OK 3");
	assert (ok.has_value ());
	assert (ok->status == ResponseStatus::Ok);
	assert (ok->payloadSize == 3);

	auto error = ParseResponseHeader ("I2PDTUI/1 ERR 3 7");
	assert (error.has_value ());
	assert (error->status == ResponseStatus::Error);
	assert (error->errorCode == ErrorCode::UnknownCommand);
	assert (error->payloadSize == 7);
	assert (ErrorCodeName (error->errorCode) == "unknown-command");
	assert (ErrorCodeName (ErrorCode::BadArgument) == "bad-argument");

	// Every declared error code is accepted; None is not a wire error and
	// anything above Internal is not accepted.
	for (uint32_t code = static_cast<uint32_t> (ErrorCode::MalformedRequest);
		code <= static_cast<uint32_t> (ErrorCode::Internal); ++code)
	{
		auto header = ParseResponseHeader ("I2PDTUI/1 ERR " + std::to_string (code) + " 1");
		assert (header.has_value ());
		assert (header->errorCode == static_cast<ErrorCode> (code));
	}
	assert (!ParseResponseHeader ("I2PDTUI/1 ERR 7 1").has_value ());

	assert (!ParseResponseHeader ("I2PDTUI/1 OK 999999999").has_value ());
	assert (!ParseResponseHeader ("I2PDTUI/1 ERR 999 1").has_value ());
	assert (!ParseResponseHeader ("I2PDTUI/1 ERR 0 1").has_value ());
	assert (!ParseResponseHeader ("I2PDTUI/1 OK -1").has_value ());
	assert (!ParseResponseHeader ("I2PDTUI/1 OK 1 extra").has_value ());

	// The payload limit is inclusive; one byte above it is rejected before
	// any allocation takes place.
	auto maximum = "I2PDTUI/1 OK " + std::to_string (MAX_RESPONSE_PAYLOAD);
	auto maximumHeader = ParseResponseHeader (maximum);
	assert (maximumHeader.has_value ());
	assert (maximumHeader->payloadSize == MAX_RESPONSE_PAYLOAD);
	auto tooLarge = "I2PDTUI/1 OK " + std::to_string (MAX_RESPONSE_PAYLOAD + 1);
	assert (!ParseResponseHeader (tooLarge).has_value ());

	assert (!ParseResponseHeader (std::string (129, 'A')).has_value ());
}

static void TestFraming ()
{
	std::string payload;
	AppendField (payload, "count", 42);
	AppendField (payload, "enabled", true);
	AppendField (payload, "disabled", false);
	assert (payload == "count=42\nenabled=1\ndisabled=0\n");
	// Selection progress cannot substitute for a missing seed flag.
	assert (ParseBooleanField ("1") == true);
	assert (ParseBooleanField ("0") == false);
	assert (!ParseBooleanField ("").has_value ());
	assert (!ParseBooleanField ("100").has_value ());
	assert (!ParseBooleanField ("seeding").has_value ());

	// Field names are silently ignored when empty or over the limit; a
	// noisy snapshot producer must not be able to grow the frame through
	// them.
	std::string names;
	std::string validName (MAX_FIELD_NAME, 'n');
	AppendField (names, validName, "ok");
	assert (!names.empty ());
	names.clear ();
	AppendField (names, "", "ignored");
	AppendField (names, std::string (MAX_FIELD_NAME + 1, 'n'), "ignored");
	assert (names.empty ());

	// Field names are restricted to wire identifier bytes; injection
	// attempts are dropped just like empty or overlong names.
	std::string invalidNames;
	AppendField (invalidNames, "bad name", "ignored");
	AppendField (invalidNames, "bad=name", "ignored");
	AppendField (invalidNames, "bad\nname", "ignored");
	AppendField (invalidNames, "bad\xC2\x80name", "ignored");
	assert (invalidNames.empty ());

	// Values sanitize invalid UTF-8 and C1/C0 controls while preserving
	// the existing LF/CR/backslash wire escapes.
	std::string sanitized;
	AppendField (sanitized, "value", std::string_view ("\xFF\xC2\x80x", 4));
	assert (sanitized == "value=\xEF\xBF\xBD x\n");
	sanitized.clear ();
	AppendField (sanitized, "value", std::string_view ("a\0b", 3));
	assert (sanitized == "value=a b\n");

	auto frame = MakeErrorResponse (ErrorCode::ResponseTooLarge, "too big");
	auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header.has_value ());
	assert (header->status == ResponseStatus::Error);
	assert (header->errorCode == ErrorCode::ResponseTooLarge);
	assert (frame.substr (newline + 1) == "too big");

	// Exactly the request-line limit is accepted; one byte more is not.
	std::string atLimit = "I2PDTUI/1 PEERS";
	atLimit.append (MAX_REQUEST_LINE - atLimit.size () - 1, ' ');
	atLimit.push_back ('1');
	assert (atLimit.size () == MAX_REQUEST_LINE);
	assert (ParseRequest (atLimit).has_value ());
	atLimit.push_back ('1');
	assert (atLimit.size () == MAX_REQUEST_LINE + 1);
	assert (!ParseRequest (atLimit).has_value ());

	// Escaping is symmetric and preserves unknown/truncated escapes
	// verbatim.
	assert (EscapeValue ("a\\b\nc\rd") == "a\\\\b\\nc\\rd");
	assert (UnescapeValue ("a\\\\b\\nc\\rd") == "a\\b\nc\rd");
	assert (UnescapeValue ("tail\\") == "tail\\");
	assert (UnescapeValue ("\\q") == "\\q");
}

static void TestClockDiagnostics ()
{
	// Missing or malformed fields leave the clock unknown, never
	// synchronized.
	auto report = ClockReport::Parse ("", "", "", "", "");
	assert (!report.known && !report.synchronized && !report.consensus);
	assert (report.appliedMs == 0 && report.targetMs == 0 && report.consensusAgeSeconds == 0);
	report = ClockReport::Parse ("2", "0", "0", "0", "0");
	assert (!report.known && !report.synchronized);
	report = ClockReport::Parse ("1", "bad", "0", "0", "0");
	assert (!report.known && !report.synchronized);
	report = ClockReport::Parse ("1", "", "0", "0", "0");
	assert (!report.known);

	// A valid unsynchronized report ignores offset values.
	report = ClockReport::Parse ("0", "1000", "-2000", "1", "5");
	assert (report.known && !report.synchronized && !report.consensus);
	assert (report.appliedMs == 0 && report.targetMs == 0 && report.consensusAgeSeconds == 0);

	// Synchronized negative/positive offsets and consensus age.
	report = ClockReport::Parse ("1", "-1500", "2500", "1", "60");
	assert (report.known && report.synchronized && report.consensus);
	assert (report.appliedMs == -1500 && report.targetMs == 2500);
	assert (report.consensusAgeSeconds == 60);
	report = ClockReport::Parse ("1", "0", "0", "0", "999");
	assert (report.known && report.synchronized && !report.consensus);
	assert (report.consensusAgeSeconds == 0);
	report = ClockReport::Parse ("1", "0", "0", "1", "bad");
	assert (report.known && report.synchronized && !report.consensus);
	report = ClockReport::Parse ("1", "0", "0", "1", "-5");
	assert (report.known && report.synchronized && !report.consensus);

	// Overflowing decimals clamp to the documented bounds; malformed
	// digits and excessive lengths are rejected.
	report = ClockReport::Parse ("1", "-259200001", "259200001", "0", "0");
	assert (report.known && report.synchronized);
	assert (report.appliedMs == -CLOCK_MAX_OFFSET_MS);
	assert (report.targetMs == CLOCK_MAX_OFFSET_MS);
	report = ClockReport::Parse ("1", "999999999999999999999999999999", "-999999999999999999999999999999", "1",
		"999999999999999999999999999999");
	assert (report.known && report.synchronized && report.consensus);
	assert (report.appliedMs == CLOCK_MAX_OFFSET_MS);
	assert (report.targetMs == -CLOCK_MAX_OFFSET_MS);
	assert (report.consensusAgeSeconds == CLOCK_MAX_CONSENSUS_AGE_SECONDS);
	const std::string tooLongValue (33, '9');
	report = ClockReport::Parse ("1", std::string_view (tooLongValue), "0", "0", "0");
	assert (!report.known);
	report = ClockReport::Parse ("1", "1-2", "0", "0", "0");
	assert (!report.known);

	// Payload scanning bounds field names, ignores unrelated lines and
	// keeps the last duplicate value.
	std::string payload;
	AppendField (payload, "protocol", 1);
	AppendField (payload, "clock.synchronized", "1");
	AppendField (payload, "clock.applied_ms", "-250");
	AppendField (payload, "clock.target_ms", "750");
	AppendField (payload, "clock.consensus", "1");
	AppendField (payload, "clock.consensus_age_s", "45");
	report = ClockReport::ParsePayload (payload);
	assert (report.known && report.synchronized && report.consensus);
	assert (report.appliedMs == -250 && report.targetMs == 750 && report.consensusAgeSeconds == 45);

	payload += "malformed line\n=empty\n";
	payload += "clock.synchronized=0\n";
	report = ClockReport::ParsePayload (payload);
	assert (report.known && !report.synchronized && !report.consensus);
	std::string overlong (MAX_FIELD_NAME + 1, 'n');
	overlong += "=clock.synchronized=1\n";
	assert (!ClockReport::ParsePayload (overlong).known);
	// More than 8192 lines: the scanner stops before later fields.
	std::string flood (8193 * 2, '\n');
	flood += "clock.synchronized=1\nclock.applied_ms=0\nclock.target_ms=0";
	assert (!ClockReport::ParsePayload (flood).known);
}

static void TestFields ()
{
	std::string payload;
	AppendField (payload, "key", "line\nwith\\slash");
	assert (payload == "key=line\\nwith\\\\slash\n");

	auto position = payload.find ('=');
	auto decoded = UnescapeValue (std::string_view (payload).substr (position + 1, payload.size () - position - 2));
	assert (decoded == "line\nwith\\slash");

	// A response built by the daemon must round-trip through the parser.
	auto frame = MakeResponse (ResponseStatus::Ok, payload);
	auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header.has_value ());
	assert (header->payloadSize == payload.size ());
	assert (frame.substr (newline + 1) == payload);
}

static void TestAdminCommands ()
{
	assert (ParseRequest ("I2PDTUI/1 ADDRESS-FIND p * 0 *"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-ALIASES p " + std::string (52, 'a') + " 0 *"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN PRIVATE-BIND 42 shadow site.i2p " + std::string (516, 'A')));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN PRIVATE-BIND 42 strict site.i2p"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN PRIVATE-REMOVE 0 strict site.i2p"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN PRIVATE-REMOVE 42 force site.i2p"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN PRIVATE-REMOVE 42 strict site.i2p"));
	assert (ParseRequest ("I2PDTUI/1 ADDRESS-FIND a SITE 0 *"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-FIND a SITE 0 site.i2p"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-FIND x * 0 *"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-CAS 0 site.i2p data"));
	auto update = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-CAS 123 site.i2p data");
	assert (update && update->pageRevision == 123 && update->type == RequestType::AdminAddressReplace);
	assert (ParseRequest ("I2PDTUI/1 LOG-WINDOWS"));
	auto temporary = ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 4 5 900");
	assert (temporary && temporary->adminValue == 45900);
	assert (ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 1 4 0"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 7 5 1"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 8 5 1"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 1 2 300"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 1 5 901"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN LOG-WINDOW 1 5 12 junk"));
	auto reseed = ParseRequest ("I2PDTUI/1 ADMIN RESEED");
	auto accountReload = ParseRequest ("I2PDTUI/1 ADMIN HTTP-ACCOUNTS-RELOAD");
	assert (accountReload && accountReload->type == RequestType::AdminHttpAccountsReload);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN HTTP-ACCOUNTS-RELOAD file"));
	auto samReload = ParseRequest ("I2PDTUI/1 ADMIN SAM-ACCOUNTS-RELOAD");
	assert (samReload && samReload->type == RequestType::AdminSamAccountsReload);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SAM-ACCOUNTS-RELOAD file"));
	auto blockReload = ParseRequest ("I2PDTUI/1 ADMIN BLOCKLIST-RELOAD");
	assert (blockReload && blockReload->type == RequestType::AdminBlocklistReload);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN BLOCKLIST-RELOAD file"));
	const auto serviceSet = ParseRequest ("I2PDTUI/1 ADMIN SERVICE-SET i2pcontrol OFF");
	assert (serviceSet && serviceSet->type == RequestType::AdminServiceSet && !serviceSet->enabled
		&& serviceSet->adminService == AdminServiceId::I2PControl);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SERVICE-SET I2PControl OFF").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SERVICE-SET sam maybe").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SERVICE-SET sam ON extra").has_value ());
	const auto sybilRun = ParseRequest ("I2PDTUI/1 ADMIN SYBIL-RUN");
	assert (sybilRun && sybilRun->type == RequestType::AdminSybilRun && sybilRun->adminValue == 0);
	const auto sybilAll = ParseRequest ("I2PDTUI/1 ADMIN SYBIL-RUN ALL");
	assert (sybilAll && sybilAll->type == RequestType::AdminSybilRun && sybilAll->adminValue == 1);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SYBIL-RUN some").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SYBIL-RUN ALL extra").has_value ());
	assert (reseed.has_value () && reseed->type == RequestType::AdminReseed && !reseed->enabled);
	auto localReseed = ParseRequest ("I2PDTUI/1 ADMIN RESEED-LOCAL");
	assert (ParseRequest ("I2PDTUI/1 ADMIN RESEED-EXPORT ACK-CACHE-DISCLOSURE"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-EXPORT"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-EXPORT ACK-CACHE-DISCLOSURE /tmp/other"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN RESEED-CANCEL 0123456789abcdef0123456789abcdef"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-CANCEL 0123456789abcdef0123456789abcdef more"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-CANCEL"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-CANCEL 0"));
	assert (localReseed && localReseed->type == RequestType::AdminReseed && localReseed->enabled);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-LOCAL /tmp/other"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED-LOCAL https://example.invalid"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED now").has_value ());

	const auto restartRequest = ParseRequest ("I2PDTUI/1 ADMIN RESTART GRACEFUL 0");
	assert (restartRequest && restartRequest->type == RequestType::AdminRestart && !restartRequest->enabled
		&& restartRequest->argument == "0");
	const auto quick = ParseRequest ("I2PDTUI/1 ADMIN RESTART IMMEDIATE 18446744073709551615");
	assert (quick && quick->enabled);
	for (const char * invalid : { "GRACEFUL", "GRACEFUL 00", "CANCEL 0", "GRACEFUL 7 8", "IMMEDIATE -1",
			 "IMMEDIATE 18446744073709551616", "IMMEDIATE /bin/router" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN RESTART ") + invalid));
	auto graceful = ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN GRACEFUL");
	assert (graceful.has_value () && graceful->type == RequestType::AdminShutdown);
	assert (graceful->shutdownMode == AdminShutdownMode::Graceful);
	auto immediate = ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN IMMEDIATE");
	assert (immediate.has_value () && immediate->shutdownMode == AdminShutdownMode::Immediate);
	auto cancel = ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN CANCEL");
	assert (cancel.has_value () && cancel->shutdownMode == AdminShutdownMode::Cancel);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN NOW").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN graceful").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN CANCEL now").has_value ());

	auto retirement = ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-RETIRE "
									"v1|0123456789abcdef0123456789abcdef|1|site|server|12000|80|-|1|0");
	assert (retirement && retirement->type == RequestType::AdminRetireTunnel);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-RETIRE site"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-RETIRE ../site"));
	{
		const std::string ticket (32, 'f');
		const std::string preview = "I2PDTUI/1 ADMIN POOL-PREVIEW " + ticket + ":";
		assert (ParseRequest ("I2PDTUI/1 POOL-LIST 0"));
		assert (!ParseRequest ("I2PDTUI/1 POOL-LIST 65536"));
		assert (ParseRequest ("I2PDTUI/1 ADMIN POOL-APPLY " + ticket));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN POOL-APPLY " + ticket + " extra"));
		assert (ParseRequest (preview + "7,8,-6,-7,16,16"));
		assert (ParseRequest (preview + "1,1,0,0,1,1"));
		for (auto bad : { "0,1,0,0,1,1", "3,3,-3,0,1,1", "3,8,0,1,1,1", "7,8,1,0,1,1", "2,2,0,0,17,1", "2,2,0,0,1,1,",
				 "2,2,0,0,1,01", "2,2,0,0,1", "2,2,0,-0,1,1" })
			assert (!ParseRequest (preview + bad));
	}
	{
		const auto key = [] (const std::string & row) -> std::string_view { return row; };
		std::vector<std::string> rows (17);
		ServiceReview review;
		assert (review.End (rows, key) == 16);
		assert (review.Record (17, 16, "asfasfasfasfasfa"));
		assert (!review.Record (17, 16, "asfasfasfasfasfa"));
		assert (review.End (rows, key) == 17);
		assert (review.Record (17, 17, "f"));
		assert (review.results == "asfasfasfasfasfaf");

		rows.resize (33);
		rows[15] = rows[16] = "shared";
		ServiceReview interrupted;
		assert (interrupted.End (rows, key) == 15);
		assert (interrupted.Record (33, 15, "asfasfasfasfasf"));
		assert (interrupted.End (rows, key) == 31);
		assert (!interrupted.Record (33, 31, "a"));
		assert (interrupted.results == "asfasfasfasfasf" + std::string (16, 'u') + "nn");
		assert (interrupted.End (rows, key) == 33);
		assert (!interrupted.Record (33, 33, "aa"));
		ServiceReview pending;
		assert (!pending.Record (33, 15, "accepted"));
		assert (pending.results == std::string (15, 'p') + std::string (18, 'n'));
		rows.resize (65);
		ServiceReview invalid;
		assert (invalid.End (rows, key) == 0);
		assert (!invalid.Record (65, 16, "asfasfasfasfasfa"));
	}
	{
		const std::string prefix = "I2PDTUI/1 ADMIN TUNNEL-BATCH ";
		std::string group = prefix + "restart:";
		for (char value : std::string_view ("0123456789abcdef"))
		{
			if (value != '0') group += ',';
			group += std::string (32, value);
		}
		assert (ParseRequest (group));
		assert (!ParseRequest (group + ",0123456789abcdef0123456789abcdef"));
		assert (!ParseRequest (prefix + "start:" + std::string (32, '1') + "," + std::string (32, '1')));
		assert (!ParseRequest (prefix + "stop:" + std::string (32, '1') + ","));
		assert (!ParseRequest (prefix + "remove:" + std::string (32, '1')));
	}
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-OFFLINE ../key"));
	assert (ParseRequest ("I2PDTUI/1 TUNNEL-OFFLINE 0123456789abcdef0123456789abcdef"));
	{
		const std::string prefix = "I2PDTUI/1 ADMIN HTTP-AGENT ";
		const std::string id (32, 'f');
		assert (ParseRequest (prefix + "main"));
		assert (ParseRequest (prefix + id));
		assert (ParseRequest (prefix + id + ":i2p:anonymous"));
		assert (ParseRequest (prefix + id + ":exit:omit"));
		assert (ParseRequest (prefix + id + ":exit:browser"));
		assert (HTTPAgent::Parse (id + "|original|anonymous", true));
		assert (!HTTPAgent::Parse (id + "|omit|anonymous|omit", true));
		assert (!ParseRequest (prefix + "main:exit:omit"));
		for (auto suffix : { ":i2p:original", ":exit:default", ":other:omit", ":i2p:omit extra", ":exit:omit\n" })
			assert (!ParseRequest (prefix + id + suffix));
	}
	{
		const std::string prefix = "I2PDTUI/1 ADMIN HTTP-GZIP ";
		const std::string id (32, 'f');
		assert (ParseRequest (prefix + "main"));
		assert (ParseRequest (prefix + id));
		assert (ParseRequest (prefix + "on:" + id));
		assert (ParseRequest (prefix + "off:" + id));
		assert (!ParseRequest (prefix + "on:main"));
		assert (!ParseRequest (prefix + "off:" + id + " extra"));
		assert (!ParseRequest (prefix + "toggle:" + id));
		const auto report = id + "|1|18446744073709551615|0";
		const auto parsed = HTTPGzipReport::Parse (report);
		assert (parsed && parsed->ticket == id && parsed->enabled && parsed->encoded == "0");
		assert (HTTPGzipReport::Parse (id + "|0|0|0"));
		assert (!HTTPGzipReport::Parse (id + "|0|0|18446744073709551616"));
		assert (!HTTPGzipReport::Parse (id + "|0|01|0"));
		assert (!HTTPGzipReport::Parse (report + "|0"));
		assert (!HTTPGzipReport::Parse (id + "|2|0|0"));
	}
	for (auto mode : { "PREVIEW", "APPLY" })
	{
		const auto verb = std::string ("I2PDTUI/1 ADMIN TUNNEL-TLS-") + mode + " ";
		assert (ParseRequest (verb + std::string (32, 'f')));
		assert (!ParseRequest (verb + std::string (32, 'g')));
		assert (!ParseRequest (verb + std::string (64, 'a')));
		assert (!ParseRequest (verb + std::string (32, 'a') + " extra"));
		assert (!ParseRequest (verb + "../tunnel.key"));
	}
	assert (ParseRequest ("I2PDTUI/1 TUNNEL-CERT 0123456789abcdef0123456789abcdef"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-CERT ../tunnel.key"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-CERT 0123456789abcdef0123456789abcdef foo"));
	assert (ParseRequest ("I2PDTUI/1 TUNNEL-LIST 16"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-LIST 65536"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-LIST"));
	{
		for (const std::string operand : { "irc 1024 0 test.i2p", "mail 65535 65535 x.y.i2p" })
		{
			const auto routeQuery = ParseRequest ("I2PDTUI/1 APP-ROUTE " + operand);
			assert (routeQuery && routeQuery->type == RequestType::ApplicationRoute && routeQuery->route);
			assert (routeQuery->route->Encode () == operand);
		}
		for (const std::string operand : { "smtp 7660 110 a.i2p", "mail 0 25 a.i2p", "mail 7660 -1 test.i2p",
				 "irc 65536 0 test.i2p", "irc 07660 0 test.i2p", "mail 7659 25 domain.test", "mail 7659 25 .i2p",
				 "irc 1024 1 host.i2p other", "irc 1024 0 router.i2p", "irc 1024  0 test.i2p", "irc 1024" })
			assert (!ParseRequest ("I2PDTUI/1 APP-ROUTE " + operand));
		assert (ParseRequest ("I2PDTUI/1 APP-ROUTE irc 1024 0 " + std::string (52, 'a') + ".b32.i2p"));
		assert (!ParseRequest ("I2PDTUI/1 APP-ROUTE irc 1024 0 " + std::string (52, 'b') + ".b32.i2p"));
	}
	assert (ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SET start 0123456789abcdef0123456789abcdef"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SET delete 0123456789abcdef0123456789abcdef"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SET start web"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SET stop 0123456789abcdef0123456789abcdef foo"));
	assert (ParseRequest ("I2PDTUI/1 TUNNEL-PROFILE MySite_1"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-PROFILE ../site"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-PROFILE site extra"));
	assert (ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SAVE v2|new|0|chat|socks|12000|0|-|0|1|64|3|3|5|5|0|off"));
	{
		const std::string prefix = "I2PDTUI/1 ADMIN TUNNEL-SAVE "
								   "v3|new|0|site|http|12000|80|-|1|1|4|3|3|5|5|0|off|6|1|60|1200|0|";
		assert (ParseRequest (prefix + "_http._tcp=80,service=web:80"));
		for (auto bad : { "a=", "=b", "a=x,", "a=x,a=y", "a=x,,b=y", "a=x|b", "a=b=c", "a=../b", "sam.port=80",
				 "I2CP.key=x", "Secret=x", "PassWord=x", "apiToken=x", "a=host:80@peer" })
			assert (!ParseRequest (prefix + bad));
		const auto full
			= "a=" + std::string (253, 'x') + ",b=" + std::string (253, 'y') + ",c=" + std::string (126, 'z');
		assert (full.size () == 640 && ParseRequest (prefix + full));
		assert (!ParseRequest (prefix + full + "x"));
		assert (!ParseRequest (prefix + "a=" + std::string (254, 'x')));
	}
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SAVE v2|new|0|chat|client|12000|80|example.i2p|0|1"));
	{
		const std::string prefix = "I2PDTUI/1 ADMIN TUNNEL-SAVE v4|new|0|chat|client|12000|80|example.i2p|0|1|"
								   "64|3|3|5|5|0|off|";
		assert (ParseRequest (prefix + "30|86400"));
		for (const auto * bad : { "29|60", "60|60", "61|60", "30|86401", "30|40|", "30|0|1" })
			assert (!ParseRequest (prefix + bad));
		for (const auto * demand : { "active", "reduced", "suspended" })
		{
			assert (ClientDemand ("tlsircclient", demand) && ClientDemand ("socksproxy", demand));
			assert (!ClientDemand ("http", demand) && !ClientDemand ("udpclient", demand));
		}
		assert (!ClientDemand ("client", "0"));
	}
	assert (ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SAVE v1|new|0|chat|client|12000|80|example.i2p|0|1"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SAVE v1|new|0|../chat|client|12000|80|example.i2p|0|1"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-SAVE v1|new|0|chat|client|12000|80|example.i2p|0|1|x"));
	auto preview = ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-PREVIEW");
	assert (preview && preview->type == RequestType::AdminPreviewTunnels);
	auto apply = ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-APPLY 2147483647");
	assert (apply && apply->type == RequestType::AdminApplyTunnels && apply->adminValue == 2147483647);
	auto report = ParseRequest ("I2PDTUI/1 TUNNEL-REPORT 37 16");
	assert (report && report->type == RequestType::TunnelReport && report->adminValue == 37 && report->after == 16);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-PREVIEW file"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-APPLY 0"));
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-APPLY 2147483648"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-REPORT 1 2049"));
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-REPORT 1 0 file"));
	auto reload = ParseRequest ("I2PDTUI/1 ADMIN RELOAD TUNNELS");
	assert (reload.has_value () && reload->type == RequestType::AdminReloadTunnels);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RELOAD").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RELOAD CONFIG").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RELOAD /etc/i2pd.conf").has_value ());

	auto bandwidth = ParseRequest ("I2PDTUI/1 ADMIN BANDWIDTH L");
	assert (bandwidth.has_value () && bandwidth->type == RequestType::AdminBandwidth);
	assert (bandwidth->adminValue == static_cast<uint32_t> ('L'));
	for (auto token : { "K", "L", "M", "N", "O", "P", "X" })
		assert (ParseRequest (std::string ("I2PDTUI/1 ADMIN BANDWIDTH ") + token).has_value ());
	for (auto token : { "k", "Q", "LL", "1", "1000", "L/s", "" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN BANDWIDTH ") + token).has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN BANDWIDTH L extra").has_value ());

	for (int percent = 0; percent <= 100; ++percent)
	{
		auto share = ParseRequest ("I2PDTUI/1 ADMIN SHARE " + std::to_string (percent));
		assert (share.has_value () && share->type == RequestType::AdminShare);
		assert (share->adminValue == static_cast<uint32_t> (percent));
	}
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHARE 101").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHARE -1").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHARE 50%").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHARE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHARE 10 extra").has_value ());

	auto addressBook = ParseRequest ("I2PDTUI/1 ADDRESSBOOK 20");
	assert (addressBook.has_value () && addressBook->type == RequestType::AddressBook);
	assert (addressBook->limit == 20);
	assert (!ParseRequest ("I2PDTUI/1 ADDRESSBOOK 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADDRESSBOOK 20 extra").has_value ());

	auto addressAdd = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p AAAA");
	assert (addressAdd.has_value () && addressAdd->type == RequestType::AdminAddressAdd);
	assert (addressAdd->argument == "site.i2p" && addressAdd->argument2 == "AAAA");
	{
		const std::string ticket (32, 'f'), firstHash (52, 'a'), secondHash (52, 'b');
		assert (ParseRequest ("I2PDTUI/1 HOSTS-BEGIN 262144"));
		assert (!ParseRequest ("I2PDTUI/1 HOSTS-BEGIN 0"));
		assert (!ParseRequest ("I2PDTUI/1 HOSTS-BEGIN 262145"));
		const auto part = "I2PDTUI/1 HOSTS-PART " + ticket;
		auto uploaded = ParseRequest (part + " 448 " + EncodeHostsPart ("#\r\n"));
		assert (uploaded && uploaded->argument2 == "#\r\n" && uploaded->pageOffset == 448);
		assert (!ParseRequest (part + " 1 61"));
		assert (!ParseRequest (part + " 0 00"));
		assert (!ParseRequest (part + " 0 az"));
		assert (!ParseRequest (part + " 0 " + std::string (898, 'a')));
		assert (ParseRequest ("I2PDTUI/1 HOSTS-EXPORT f all *"));
		assert (!ParseRequest ("I2PDTUI/1 HOSTS-EXPORT p primary *"));
		assert (!ParseRequest ("I2PDTUI/1 HOSTS-EXPORT a all ../hosts.txt"));
		assert (ParseRequest ("I2PDTUI/1 HOSTS-READ " + ticket + " 4096"));
		assert (!ParseRequest ("I2PDTUI/1 HOSTS-READ " + ticket + " 1048576"));
		assert (ParseRequest ("I2PDTUI/1 HOSTS-CANCEL " + ticket));
		assert (ParseRequest ("I2PDTUI/1 ADMIN HOSTS-APPLY " + ticket));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN HOSTS-APPLY " + ticket + " other"));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN HOSTS-APPLY x"));
		assert (ParseRequest ("I2PDTUI/1 ADDRESS-PENDING"));
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-PENDING extra"));
		assert (ParseRequest ("I2PDTUI/1 ADDRESS-CHOICES test.i2p"));
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CHOICES"));
		const auto aliases = ParseRequest ("I2PDTUI/1 ADDRESS-ALIASES f " + firstHash + " 3 test.i2p");
		assert (aliases && aliases->type == RequestType::AddressAliases && aliases->pageRevision == 3);
		assert (aliases->argument == firstHash && aliases->argument2 == "test.i2p" && aliases->adminValue == 'f');
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-ALIASES a * 0 *"));
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-ALIASES a " + firstHash + " 0 test.i2p"));
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-ALIASES a " + secondHash + " 0 *"));
		const auto binding = "test.i2p " + firstHash;
		assert (ParseRequest ("I2PDTUI/1 ADDRESS-NOTE " + binding));
		assert (!ParseRequest ("I2PDTUI/1 ADDRESS-NOTE " + binding + " extra"));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-NOTE 0 " + binding + " *"));
		const auto edit = "I2PDTUI/1 ADMIN ADDRESS-NOTE 11 " + binding + " ";
		const auto clear = ParseRequest (edit + "*");
		assert (clear && clear->argument2 == firstHash && clear->pageRevision == 11);
		const auto noteText = std::string (" \xc3\xb1 ") + std::string (251, 'x');
		const auto saved = ParseRequest (edit + EncodeAddressNote (noteText));
		assert (saved && saved->type == RequestType::AdminAddressNote && saved->argument2 == firstHash + noteText);
		assert (EncodeAddressNote (noteText + "x").empty ());
		assert (!ParseRequest (edit + std::string (512, '2')));
		for (const auto * invalid : { "", "0a", "00", "1", "GG", "20 20" }) assert (!ParseRequest (edit + invalid));
		assert (ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-APPROVE " + ticket));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-APPROVE " + ticket + " extra"));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REJECT " + ticket + "f"));
		const auto selectRequest
			= ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SELECT test.i2p " + firstHash + " " + secondHash);
		assert (selectRequest && selectRequest->argument2 == "S" + firstHash + secondHash);
		assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-DROP test.i2p " + firstHash + " " + firstHash));
		assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SELECT test.i2p " + firstHash));
	}
	auto addressRemove = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REMOVE site.i2p");
	assert (addressRemove.has_value () && addressRemove->type == RequestType::AdminAddressRemove);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p AAAA extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p AAAA\nQUIT").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REMOVE site.i2p extra").has_value ());
	auto addressBlock = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-BLOCK *spam*.i2p");
	assert (addressBlock.has_value () && addressBlock->type == RequestType::AdminAddressBlock);
	assert (addressBlock->argument == "*spam*.i2p");
	auto addressUnblock = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-UNBLOCK *spam*.i2p");
	assert (addressUnblock.has_value () && addressUnblock->type == RequestType::AdminAddressUnblock);
	auto blocked = ParseRequest ("I2PDTUI/1 ADDRESSBOOK-BLOCKED 12");
	assert (blocked.has_value () && blocked->type == RequestType::AddressBookBlocked);
	assert (blocked->limit == 12);

	// Address-book subscription sources are read as a bounded list and
	// edited through typed ADMIN verbs; a URL is one whitespace-free
	// token.
	auto subscriptions = ParseRequest ("I2PDTUI/1 ADDRESSBOOK-SUBSCRIPTIONS 16");
	assert (subscriptions.has_value () && subscriptions->type == RequestType::AddressBookSubscriptions);
	assert (subscriptions->limit == 16);
	auto clampedSubscriptions = ParseRequest ("I2PDTUI/1 ADDRESSBOOK-SUBSCRIPTIONS 17");
	assert (clampedSubscriptions.has_value ());
	assert (clampedSubscriptions->limit == i2p::tui::MAX_SUBSCRIPTION_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 ADDRESSBOOK-SUBSCRIPTIONS 0").has_value ());
	auto subAdd = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SUB-ADD http://reg.i2p/hosts.txt");
	assert (subAdd.has_value () && subAdd->type == RequestType::AdminAddressSubAdd);
	assert (subAdd->argument == "http://reg.i2p/hosts.txt");
	auto subRemove = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SUB-REMOVE http://reg.i2p/hosts.txt");
	assert (subRemove.has_value () && subRemove->type == RequestType::AdminAddressSubRemove);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SUB-ADD").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SUB-ADD http://a/ http://b/").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-SUB-ADD bad\nurl").has_value ());

	// Operator blocklist: counters plus the in-memory runtime ban list.
	// The
	// router hash is a bounded base64 token.
	auto blocklist = ParseRequest ("I2PDTUI/1 BLOCKLIST 200");
	assert (blocklist.has_value () && blocklist->type == RequestType::Blocklist);
	assert (blocklist->limit == 200);
	auto clampedBlocklist = ParseRequest ("I2PDTUI/1 BLOCKLIST 201");
	assert (clampedBlocklist.has_value ());
	assert (clampedBlocklist->limit == i2p::tui::MAX_BLOCKLIST_RECORDS_PER_REQUEST);
	auto sybil = ParseRequest ("I2PDTUI/1 SYBIL 200");
	assert (sybil.has_value () && sybil->type == RequestType::Sybil && sybil->limit == 200);
	auto clampedSybil = ParseRequest ("I2PDTUI/1 SYBIL 201");
	assert (clampedSybil.has_value ());
	assert (clampedSybil->limit == i2p::tui::MAX_SYBIL_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 SYBIL 0").has_value ());
	auto netDbBan = ParseRequest ("I2PDTUI/1 ADMIN NETDB-BAN AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
	assert (netDbBan.has_value () && netDbBan->type == RequestType::AdminNetDbBan);
	auto banStatus = ParseRequest ("I2PDTUI/1 NETDB-BAN-STATUS " + netDbBan->argument);
	assert (banStatus && banStatus->type == RequestType::NetDbBanStatus && banStatus->argument == netDbBan->argument);
	assert (!ParseRequest ("I2PDTUI/1 NETDB-BAN-STATUS " + netDbBan->argument + " 1"));
	assert (!ParseRequest ("I2PDTUI/1 NETDB-BAN-STATUS x"));
	assert (!ParseRequest ("I2PDTUI/1 NETDB-BAN-STATUS " + std::string (44, '=')));
	assert (netDbBan->argument == "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
	auto netDbUnban = ParseRequest ("I2PDTUI/1 ADMIN NETDB-UNBAN AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
	assert (netDbUnban.has_value () && netDbUnban->type == RequestType::AdminNetDbUnban);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NETDB-BAN").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NETDB-BAN hash extra").has_value ());
	std::string longHash (i2p::tui::MAX_ROUTER_HASH_TEXT_LENGTH + 1, 'A');
	assert (!ParseRequest ("I2PDTUI/1 ADMIN NETDB-BAN " + longHash).has_value ());

	auto commentsEnable = ParseRequest ("I2PDTUI/1 TORRENT-COMMENTS 0 3 ON");
	assert (commentsEnable && commentsEnable->type == RequestType::TorrentCommentsEnable);
	assert (commentsEnable->argument == "ON");
	auto commentAdd = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3 4 author|text");
	assert (commentAdd && commentAdd->type == RequestType::TorrentCommentAdd);
	assert (commentAdd->argument == "4 author|text");
	auto commentHide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 42");
	assert (commentHide && commentHide->type == RequestType::TorrentCommentHide);
	assert (commentHide->argument == "42");
	auto commentUnhide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3 42");
	assert (commentUnhide && commentUnhide->type == RequestType::TorrentCommentUnhide);
	assert (commentUnhide->argument == "42");
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-ADD 0 3").has_value ());
	auto metaComment = ParseRequest ("I2PDTUI/1 TORRENT-META-COMMENT 0 3 hello world");
	assert (metaComment.has_value () && metaComment->type == RequestType::TorrentSetComment);
	assert (metaComment->torrentId == 3 && metaComment->argument == "hello world");
	auto metaCreated = ParseRequest ("I2PDTUI/1 TORRENT-META-CREATED-BY 0 3 openi2pd");
	assert (metaCreated.has_value () && metaCreated->type == RequestType::TorrentSetCreatedBy);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-META-COMMENT 0 0 text").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-META-CREATED-BY 0 3 bad\nvalue").has_value ());

	// Existing typed admin operations now carry a canonical level index.
	auto logLevel = ParseRequest ("I2PDTUI/1 ADMIN LOGLEVEL warn");
	assert (logLevel.has_value () && logLevel->type == RequestType::AdminLogLevel);
	assert (logLevel->adminValue == 3 && logLevel->argument == "warn");

	// No generic option or file/URL carrying forms exist.
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SET bandwidth L").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN BANDWIDTH").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RELOAD https://example.invalid/").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN SHUTDOWN GRACEFUL;reboot").has_value ());
}

static void TestTunnelAndReseedAdminVerbs ()
{
	// One configured tunnel, addressed by its bounded, whitespace-free
	// service
	// name. Both verbs accept exactly one token and no trailing data.
	auto start = ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START web");
	assert (start.has_value () && start->type == RequestType::AdminTunnelStart);
	assert (start->argument == "web");
	auto stop = ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-STOP web");
	assert (stop.has_value () && stop->type == RequestType::AdminTunnelStop);
	assert (stop->argument == "web");
	auto longest = std::string ("I2PDTUI/1 ADMIN TUNNEL-START ") + std::string (MAX_TUNNEL_SERVICE_NAME_LENGTH, 'a');
	assert (ParseRequest (longest).has_value ());
	assert (!ParseRequest (longest + "a").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START web extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START ").has_value ());
	// A name is one line: no whitespace, control characters, NUL or a
	// hidden second request can ride along.
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START two words").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START web\tname").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START web\nQUIT").has_value ());
	assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN TUNNEL-START web") + '\0' + "QUIT").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START web\x01name").has_value ());
	// Only the closed verb set exists: no generic tunnel writer. The
	// argument is a lookup key and never a file path or URL the daemon
	// would open, so a path-shaped name simply resolves to "unknown".
	assert (!ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-RESTART web").has_value ());
	assert (ParseRequest ("I2PDTUI/1 ADMIN TUNNEL-START /etc/i2pd/tunnels.conf").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TUNNEL-START web").has_value ());

	// Reseed never carries an argument: the daemon reports the typed
	// outcome.
	auto reseed = ParseRequest ("I2PDTUI/1 ADMIN RESEED");
	assert (reseed.has_value () && reseed->type == RequestType::AdminReseed);
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED now").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN RESEED ON").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 RESEED").has_value ());

	// The typed outcome tokens are the protocol vocabulary; the reseed and
	// tunnel verbs are the only producers of these spellings.
	using i2p::tui::AdminOutcome;
	assert (AdminOutcomeName (AdminOutcome::None).empty ());
	assert (AdminOutcomeName (AdminOutcome::Started) == "started");
	assert (AdminOutcomeName (AdminOutcome::Stopped) == "stopped");
	assert (AdminOutcomeName (AdminOutcome::AlreadyRunning) == "already-running");
	assert (AdminOutcomeName (AdminOutcome::AlreadyStopped) == "already-stopped");
	assert (AdminOutcomeName (AdminOutcome::Unknown) == "unknown");
	assert (AdminOutcomeName (AdminOutcome::Disabled) == "disabled");
	assert (AdminOutcomeName (AdminOutcome::Exists) == "exists");
	// Every token is one lowercase word, so a client never has to
	// translate or guess a spelling and a token can never carry
	// whitespace.
	for (auto outcome : { AdminOutcome::Started, AdminOutcome::Stopped, AdminOutcome::AlreadyRunning,
			 AdminOutcome::AlreadyStopped, AdminOutcome::Unknown, AdminOutcome::Disabled, AdminOutcome::Exists })
	{
		const auto token = AdminOutcomeName (outcome);
		assert (!token.empty () && token.size () <= MAX_FIELD_NAME);
		for (char ch : token) assert ((ch >= 'a' && ch <= 'z') || ch == '-');
	}

	// The reseed status and tunnel list field names must fit the wire
	// limit, including the largest indexed variant a bounded snapshot can
	// produce.
	for (auto name : { "netdb.reseed.phase", "netdb.reseed.enabled", "netdb.reseed.attempts", "netdb.reseed.succeeded",
			 "netdb.reseed.last_attempt_ms", "netdb.reseed.last_success_ms", "netdb.reseed.last_error",
			 "tunnel.service", "tunnel.service.count", "outcome", "running" })
		assert (std::string_view (name).size () <= MAX_FIELD_NAME);

	// A tunnel row and an admin reply must survive framing and escaping.
	std::string payload;
	AppendField (payload, "tunnel.service", "web|client|1|127.0.0.1:4444|site.i2p");
	AppendField (payload, "tunnel.service.count", 1);
	AppendField (payload, "outcome", "already-running");
	AppendField (payload, "running", true);
	auto frame = MakeResponse (ResponseStatus::Ok, payload);
	auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header.has_value ());
	assert (header->payloadSize == payload.size ());
	assert (frame.substr (newline + 1) == payload);
}

static void TestAddressReplaceVerbs ()
{
	// ADDRESS-ADD never re-points an existing name; ADDRESS-REPLACE is the
	// explicit overwrite verb. Both carry the same bounded pair.
	auto add = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p AAAA");
	assert (add.has_value () && add->type == RequestType::AdminAddressAdd);
	assert (add->argument == "site.i2p" && add->argument2 == "AAAA");
	auto replace = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p BBBB");
	assert (replace.has_value () && replace->type == RequestType::AdminAddressReplace);
	assert (replace->argument == "site.i2p" && replace->argument2 == "BBBB");
	assert (RequestType::AdminAddressAdd != RequestType::AdminAddressReplace);

	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p AAAA extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p AAAA\nQUIT").has_value ());
	assert (!ParseRequest (
		"I2PDTUI/1 ADMIN ADDRESS-REPLACE " + std::string (MAX_ADDRESS_ADD_NAME_LENGTH + 1, 'a') + " AAAA")
			.has_value ());
	std::string longDestination (MAX_ADDRESS_DESTINATION_LENGTH + 1, 'A');
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p " + longDestination).has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p " + longDestination).has_value ());
	// Exactly the declared destination bound is accepted; the address book
	// still validates that it is a full base64 destination.
	std::string atBound (MAX_ADDRESS_DESTINATION_LENGTH, 'A');
	assert (ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p " + atBound).has_value ());
	// The stored-name verbs keep the wider name bound.
	std::string longName (MAX_ADDRESS_NAME_LENGTH, 'a');
	assert (ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REMOVE " + longName).has_value ());
	assert (!ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-REMOVE " + longName + "a").has_value ());

	// The add/replace result codes are a closed set too.
	using i2p::tui::AdminResultCode;
	assert (AdminResultCodeName (AdminResultCode::Ok) == "ok");
	assert (AdminResultCodeName (AdminResultCode::Accepted) == "accepted");
	assert (AdminResultCodeName (AdminResultCode::Invalid) == "invalid");
	assert (AdminResultCodeName (AdminResultCode::Unavailable) == "unavailable");
	assert (AdminResultCodeName (AdminResultCode::QueueFull) == "queue-full");
	assert (AdminResultCodeName (AdminResultCode::Failed) == "failed");
}

static void TestAddressConflictVerbs ()
{
	static_assert (size_t (53) <= sizeof (AdminCommand::destination),
		"ADDRESS-CONFLICT offered label must fit AdminCommand::destination");
	assert (AddressHostName ("site.i2p"));
	assert (AddressHostName ("xn--e1afmkfd.i2p"));
	assert (!AddressHostName ("site"));
	assert (!AddressHostName ("http://site.i2p"));
	assert (!AddressHostName ("site.i2p/path"));
	assert (!AddressHostName ("a--b.i2p"));
	assert (!AddressHostName ("site.b32.i2p"));
	assert (!AddressHostName (std::string (64, 'a') + ".i2p"));

	const std::string offered (52, 'a');
	auto conflicts = ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS");
	assert (conflicts && conflicts->type == RequestType::AddressConflicts);
	assert (conflicts->limit == MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST);
	auto one = ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 1");
	assert (one && one->limit == 1);
	auto maxConflicts = ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 200");
	assert (maxConflicts && maxConflicts->limit == 200);
	auto clamped = ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 201");
	assert (clamped && clamped->limit == MAX_ADDRESS_CONFLICT_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 0"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS -1"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS x"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 1 extra"));
	assert (!ParseRequest ("I2PDTUI/1 ADDRESS-CONFLICTS 18446744073709551616"));

	auto adopt = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-CONFLICT-ADOPT 42 site.i2p " + offered);
	assert (adopt && adopt->type == RequestType::AdminAddressConflict);
	assert (adopt->enabled && adopt->pageRevision == 42);
	assert (adopt->argument == "site.i2p" && adopt->argument2 == offered);
	auto keep = ParseRequest ("I2PDTUI/1 ADMIN ADDRESS-CONFLICT-KEEP 18446744073709551615 site.i2p " + offered);
	assert (keep && keep->type == RequestType::AdminAddressConflict && !keep->enabled);
	assert (keep->pageRevision == 18446744073709551615ULL);
	assert (keep->argument == "site.i2p" && keep->argument2 == offered);
	assert (RequestType::AdminAddressConflict != RequestType::AdminAddressChoice);

	const auto prefix = std::string ("I2PDTUI/1 ADMIN ADDRESS-CONFLICT-");
	assert (!ParseRequest (prefix + "ADOPT 0 site.i2p " + offered));
	assert (!ParseRequest (prefix + "KEEP 0 site.i2p " + offered));
	assert (!ParseRequest (prefix + "ADOPT site.i2p " + offered));
	assert (!ParseRequest (prefix + "ADOPT 1 site.i2p"));
	assert (!ParseRequest (prefix + "KEEP 1 " + offered));
	assert (!ParseRequest (prefix + "ADOPT 1 site.i2p " + offered + " extra"));
	assert (!ParseRequest (prefix + "ADOPT 1 site.i2p " + offered + "\nQUIT"));
	assert (!ParseRequest (prefix + "adopt 1 site.i2p " + offered));
	assert (!ParseRequest (prefix + " 1 site.i2p " + offered));
	assert (!ParseRequest (prefix + "ADOPT 1 http://site.i2p " + offered));
	assert (!ParseRequest (prefix + "ADOPT 1 site " + offered));
	assert (!ParseRequest (prefix + "KEEP 1 site.i2p " + std::string (51, 'a')));
	assert (!ParseRequest (prefix + "KEEP 1 site.i2p " + std::string (53, 'a')));
	assert (!ParseRequest (prefix + "KEEP 1 site.i2p " + std::string (52, 'A')));
	assert (!ParseRequest (prefix + "KEEP 1 site.i2p " + std::string (51, 'a') + "1"));
	assert (!ParseRequest (prefix + "KEEP 1 site.i2p " + std::string (51, 'a') + "b"));
	assert (!ParseRequest (prefix + "ADOPT 1 site.i2p " + std::string (516, 'A')));
	assert (!ParseRequest (prefix + "ADOPT 1 " + std::string (64, 'a') + ".i2p " + offered));
}

static void TestConfigRequests ()
{
	auto config = ParseRequest ("I2PDTUI/1 CONFIG");
	assert (config.has_value ());
	assert (config->type == RequestType::Config);

	// The snapshot command takes no section selector, option name or
	// value.
	auto extra = ParseRequest ("I2PDTUI/1 CONFIG 1");
	assert (!extra.has_value ());
	assert (extra.error ().code == ErrorCode::BadArgument);
	assert (!ParseRequest ("I2PDTUI/1 CONFIG bandwidth").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 CONFIG ").has_value ());
	assert (!ParseRequest ("I2PDTUI/2 CONFIG").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 config").has_value ());

	// Version 1 has no generic configuration writer. It must stay an
	// unknown command so a client cannot mistake a rejection for a
	// partial update.
	auto write = ParseRequest ("I2PDTUI/1 CONFIG-SET bandwidth L");
	assert (!write.has_value ());
	assert (write.error ().code == ErrorCode::UnknownCommand);
	auto applyWrite = ParseRequest ("I2PDTUI/1 CONFIG-APPLY bandwidth L");
	assert (!applyWrite.has_value ());
	assert (applyWrite.error ().code == ErrorCode::UnknownCommand);

	// CONFIG-PREVIEW carries one allowlisted key and one bounded value.
	for (const auto * preview : { "share 50", "bandwidth L", "notransit on", "loglevel info", "netid 2", "port 65535",
			 "family example", "limits.transittunnels 25000" })
	{
		auto previewRequest = ParseRequest (std::string ("I2PDTUI/1 CONFIG-PREVIEW ") + preview);
		assert (previewRequest.has_value ());
		assert (previewRequest->type == RequestType::ConfigPreview);
		assert (!previewRequest->argument.empty () && !previewRequest->argument2.empty ());
	}
	for (const auto * invalid :
		{ "", "share", "share ", "unknown 1", "share 50 extra", "share 50 ", "bandwidth L\nQUIT", "nonet 1" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 CONFIG-PREVIEW ") + invalid).has_value ());
	std::string longValue = "share " + std::string (MAX_CONFIG_VALUE_LENGTH + 1, '1');
	assert (!ParseRequest ("I2PDTUI/1 CONFIG-PREVIEW " + longValue).has_value ());

	// Live apply accepts only a random ticket, never a key/value pair.
	const std::string ticket (32, 'a');
	auto apply = ParseRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + ticket);
	assert (apply.has_value ());
	assert (apply->type == RequestType::AdminConfigApply);
	assert (apply->argument == ticket);
	for (const auto * invalid :
		{ "", "abc", "0123456789abcdef0123456789abcdef extra", "0123456789ABCDEF0123456789abcdef" })
		assert (!ParseRequest (std::string ("I2PDTUI/1 ADMIN CONFIG-APPLY ") + invalid).has_value ());

	// The compiled metadata distinguishes live and restart actions and
	// validates typed grammar and bounds.
	const auto * bandwidth = FindConfigOption ("bandwidth");
	assert (bandwidth && bandwidth->action == ConfigAction::Live);
	assert (bandwidth->parser == ConfigValueParser::BandwidthClass);
	const auto * share = FindConfigOption ("share");
	assert (share && share->action == ConfigAction::Live && share->minimum == 0 && share->maximum == 100);
	const auto * transit = FindConfigOption ("notransit");
	assert (transit && transit->action == ConfigAction::Live);
	const auto * loglevel = FindConfigOption ("loglevel");
	assert (loglevel && loglevel->action == ConfigAction::Live);
	const auto * netid = FindConfigOption ("netid");
	assert (netid && netid->action == ConfigAction::RestartRequired);
	assert (!FindConfigOption ("conf") && !FindConfigOption ("datadir"));
	assert (!FindConfigOption ("logfile") && !FindConfigOption ("httpproxy.outproxy"));
	assert (!FindConfigOption ("httpproxy.auth.password") && !FindConfigOption ("reseed.urls"));
	assert (!FindConfigOption ("privsep.user"));
	std::string normalized;
	assert (ParseConfigValue (*share, "50", normalized) && normalized == "50");
	assert (!ParseConfigValue (*share, "101", normalized));
	assert (!ParseConfigValue (*share, "-1", normalized));
	assert (!ParseConfigValue (*share, "+1", normalized));
	assert (!ParseConfigValue (*share, "050 ", normalized));
	assert (ParseConfigValue (*bandwidth, "L", normalized) && normalized == "L");
	assert (!ParseConfigValue (*bandwidth, "Q", normalized));
	assert (!ParseConfigValue (*bandwidth, "LL", normalized));
	assert (ParseConfigValue (*transit, "off", normalized) && normalized == "0");
	assert (ParseConfigValue (*transit, "true", normalized) && normalized == "1");
	assert (!ParseConfigValue (*transit, "TRUE", normalized));
	assert (!ParseConfigValue (*transit, "maybe", normalized));
	assert (ParseConfigValue (*loglevel, "warn", normalized) && normalized == "warn");
	assert (!ParseConfigValue (*loglevel, "trace", normalized));
	const auto * port = FindConfigOption ("port");
	assert (port && ParseConfigValue (*port, "65535", normalized));
	assert (!ParseConfigValue (*port, "65536", normalized));
	assert (!ParseConfigValue (*port, "-1", normalized));
	const auto * family = FindConfigOption ("family");
	assert (family && family->action == ConfigAction::RestartRequired);
	assert (ParseConfigValue (*family, "example", normalized) && normalized == "example");
	assert (ParseConfigValue (*family, "-", normalized) && normalized.empty ());
	assert (!ParseConfigValue (*family, "../path", normalized));
	assert (ConfigActionName (ConfigAction::Live) == "live");
	assert (ConfigActionName (ConfigAction::RestartRequired) == "restart-required");
	assert (ConfigTicket (ticket) && !ConfigTicket ("abc"));
	assert (CONFIG_OPTION_COUNT <= MAX_CONFIG_RECORDS_PER_REQUEST);

	// A typed record must survive framing and escaping unchanged.
	std::string payload;
	AppendField (payload, "config.schema", 1);
	AppendField (payload, "config.readonly", true);
	AppendField (payload, "config.count", 1);
	AppendField (payload, "config.option.0.name", "share");
	AppendField (payload, "config.option.0.type", "int");
	AppendField (payload, "config.option.0.value", 100);
	auto frame = MakeResponse (ResponseStatus::Ok, payload);
	auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header.has_value ());
	assert (header->payloadSize == payload.size ());
	assert (frame.substr (newline + 1) == payload);

	// The worst-case indexed field name must fit the wire field-name
	// limit.
	const auto largest
		= std::string ("config.option.") + std::to_string (MAX_CONFIG_RECORDS_PER_REQUEST - 1) + ".value";
	assert (largest.size () <= MAX_FIELD_NAME);
	assert (MAX_CONFIG_VALUE_LENGTH > 0);
}

static void TestTorrentRequests ()
{
	auto tunnels = ParseRequest ("I2PDTUI/1 TORRENT-TUNNELS");
	assert (tunnels.has_value () && tunnels->type == RequestType::TorrentTunnels);

	auto list = ParseRequest ("I2PDTUI/1 TORRENTS 0 200");
	assert (list.has_value () && list->type == RequestType::Torrents);
	assert (list->tunnelIndex == 0 && list->limit == 200);
	assert (!ParseRequest ("I2PDTUI/1 TORRENTS").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENTS 0 0").has_value ());

	auto detail = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 1 7");
	assert (detail.has_value () && detail->type == RequestType::TorrentDetail);
	assert (detail->tunnelIndex == 1 && detail->torrentId == 7);
	// Without page arguments the historic request is preserved exactly:
	// page
	// one, newest records first.
	assert (detail->commentOffset == 0);
	assert (detail->commentLimit == MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 1 0").has_value ());

	// TORRENT-DETAIL accepts an optional trailing comment page
	// `[offset] [limit]`: offset 0..255, limit 1..16.
	auto detailPage = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 16 8");
	assert (detailPage.has_value () && detailPage->type == RequestType::TorrentDetail);
	assert (detailPage->tunnelIndex == 0 && detailPage->torrentId == 7);
	assert (detailPage->commentOffset == 16 && detailPage->commentLimit == 8);
	auto detailOffsetOnly = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 16");
	assert (detailOffsetOnly.has_value () && detailOffsetOnly->commentOffset == 16);
	assert (detailOffsetOnly->commentLimit == MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
	auto detailFullPage = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 240 16");
	assert (detailFullPage.has_value () && detailFullPage->commentOffset == 240);
	assert (detailFullPage->commentLimit == MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
	auto detailSingle = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 1");
	assert (detailSingle.has_value () && detailSingle->commentOffset == 0 && detailSingle->commentLimit == 1);
	auto detailLastPage = ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 255 16");
	assert (detailLastPage.has_value () && detailLastPage->commentOffset == MAX_TORRENT_COMMENT_OFFSET);
	// Out-of-range, negative, non-numeric and extra tokens are rejected
	// rather
	// than clamped: a client must learn that its page request was invalid.
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 17").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 256").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 256 16").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 -1").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 -1").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 1x").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 x").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 0 8 extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DETAIL 0 7 8 8 8").has_value ());
	// The page arguments belong to TORRENT-DETAIL alone.
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-PAUSE 0 7 8").has_value ());

	auto pause = ParseRequest ("I2PDTUI/1 TORRENT-PAUSE 0 3");
	assert (pause.has_value () && pause->type == RequestType::TorrentPause);
	assert (pause->tunnelIndex == 0 && pause->torrentId == 3);
	auto resume = ParseRequest ("I2PDTUI/1 TORRENT-RESUME 0 3");
	assert (resume.has_value () && resume->type == RequestType::TorrentResume);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-PAUSE 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-RESUME 0 3 extra").has_value ());

	auto recheck = ParseRequest ("I2PDTUI/1 TORRENT-RECHECK 0 3");
	assert (recheck.has_value () && recheck->type == RequestType::TorrentRecheck);
	assert (recheck->tunnelIndex == 0 && recheck->torrentId == 3);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-RECHECK 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-RECHECK 0 3 extra").has_value ());

	auto remove = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE 0 3 files");
	assert (remove.has_value () && remove->type == RequestType::TorrentRemove);
	assert (remove->deleteFiles);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE 0 3 all").has_value ());

	const auto reviewed = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE 0 3 if-revision 16");
	assert (reviewed && reviewed->pageRevision == 16 && reviewed->torrentId == 3 && !reviewed->deleteFiles);
	const auto withData = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE 0 3 if-revision 16 files");
	assert (withData && withData->pageRevision == 16 && withData->deleteFiles);
	for (const auto * suffix : { "if-revision", "if-revision 0", "if-revision -1", "if-revision 9223372036854775808",
			 "if-revision 2 data", "if-revision 2 files files", "files if-revision 2", "if-revision 1 if-revision 1" })
	{
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-REMOVE 0 3 ") + suffix));
		assert (!ParseRequest (std::string ("I2PDTUI/1 TORRENT-REMOVE-ALL 0 ") + suffix));
	}
	const auto reviewedAll = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 4 if-revision 9223372036854775807 files");
	assert (reviewedAll && reviewedAll->type == RequestType::TorrentRemoveAll && reviewedAll->deleteFiles
		&& reviewedAll->pageRevision == 9223372036854775807ULL && reviewedAll->tunnelIndex == 4);
	// Legacy session-wide requests still have no per-torrent ID.
	auto removeAll = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 2");
	assert (removeAll.has_value () && removeAll->type == RequestType::TorrentRemoveAll);
	assert (removeAll->tunnelIndex == 2 && !removeAll->deleteFiles && removeAll->torrentId == 0);
	auto removeAllFiles = ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 2 files");
	assert (removeAllFiles.has_value () && removeAllFiles->type == RequestType::TorrentRemoveAll);
	assert (removeAllFiles->tunnelIndex == 2 && removeAllFiles->deleteFiles);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 2 Files").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 2 files extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 2 5").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL -1").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE-ALL 4294967296").has_value ());

	// Comment hide/unhide carry the bounded local comment id as their
	// argument.
	auto commentHide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-HIDE 0 3 42");
	assert (commentHide.has_value () && commentHide->type == RequestType::TorrentCommentHide);
	assert (commentHide->tunnelIndex == 0 && commentHide->torrentId == 3 && commentHide->argument == "42");
	auto commentUnhide = ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3 42");
	assert (commentUnhide.has_value () && commentUnhide->type == RequestType::TorrentCommentUnhide);
	assert (commentUnhide->tunnelIndex == 0 && commentUnhide->torrentId == 3 && commentUnhide->argument == "42");
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-COMMENT-UNHIDE 0 3").has_value ());

	assert (IsBareInfoHash ("000102030405060708090a0b0c0d0e0f10111213"));
	assert (IsBareInfoHash ("AAAQEAYEAUDAOCAJBIFQYDIOB4IBCEQT"));
	assert (!IsBareInfoHash (std::string (32, '0')));
	assert (!IsBareInfoHash (std::string (40, 'g')));
	assert (!IsBareInfoHash (std::string (32, 'a') + "&dn=test"));
	assert (!IsBareInfoHash (std::string (40, 'a') + " "));
	auto add = ParseRequest ("I2PDTUI/1 TORRENT-ADD-MAGNET 0 magnet:?xt=urn:btih:abc");
	assert (add.has_value () && add->type == RequestType::TorrentAddMagnet);
	assert (add->argument == "magnet:?xt=urn:btih:abc");

	auto file = ParseRequest ("I2PDTUI/1 TORRENT-ADD-FILE 0 /tmp/a.torrent");
	assert (file.has_value () && file->type == RequestType::TorrentAddFile);
	assert (file->argument == "/tmp/a.torrent");

	auto tooLong = std::string ("I2PDTUI/1 TORRENT-ADD-MAGNET 0 ");
	tooLong.append (MAX_TORRENT_ARGUMENT_LENGTH + 1, 'x');
	assert (!ParseRequest (tooLong).has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-START 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-START 0 1 extra").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-ADD-FILE 0 bad\nvalue").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-ADD-FILE 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REMOVE 0 1 files extra").has_value ());

	auto session = ParseRequest ("I2PDTUI/1 TORRENT-SESSION 2");
	assert (session.has_value () && session->type == RequestType::TorrentSession);
	auto dht = ParseRequest ("I2PDTUI/1 TORRENT-DHT 2");
	assert (dht.has_value () && dht->type == RequestType::TorrentDht);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-SESSION").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-DHT 2 extra").has_value ());

	auto startAll = ParseRequest ("I2PDTUI/1 TORRENT-START-ALL 3");
	assert (startAll.has_value () && startAll->type == RequestType::TorrentStartAll);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-STOP-ALL").has_value ());

	// Single-torrent lifecycle verbs used by the TUI and the Android
	// detail
	// actions; each binds a tunnel index and a positive engine id.
	auto startOne = ParseRequest ("I2PDTUI/1 TORRENT-START 1 9");
	assert (startOne.has_value () && startOne->type == RequestType::TorrentStart);
	assert (startOne->tunnelIndex == 1 && startOne->torrentId == 9);
	auto stopOne = ParseRequest ("I2PDTUI/1 TORRENT-STOP 1 9");
	assert (stopOne.has_value () && stopOne->type == RequestType::TorrentStop);
	assert (stopOne->tunnelIndex == 1 && stopOne->torrentId == 9);
	auto reannounceOne = ParseRequest ("I2PDTUI/1 TORRENT-REANNOUNCE 1 9");
	assert (reannounceOne.has_value () && reannounceOne->type == RequestType::TorrentReannounce);
	assert (reannounceOne->tunnelIndex == 1 && reannounceOne->torrentId == 9);
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-START 0 0").has_value ());
	assert (!ParseRequest ("I2PDTUI/1 TORRENT-REANNOUNCE 0 3 files").has_value ());
}

static void TestCommentPageBounds ()
{
#ifndef NO_TORRENTS
	using i2p::torrents::SliceCommentPage;
	// The snapshot retains up to 256 records while one response emits at
	// most 16; the pure slice is what both the daemon and the clients rely
	// on. The per-torrent comments.visible/hidden/local counters are
	// produced by TorrentsTunnel::GetControlSnapshot and need a live
	// torrent fixture, so they are not exercised by this protocol test.
	assert (i2p::torrents::MAX_COMMENT_PAGE == MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);

	auto first = SliceCommentPage (40, 0, MAX_TORRENT_COMMENT_RECORDS_PER_REQUEST);
	assert (first.offset == 0u && first.limit == 16u && first.count == 16u && first.total == 40u);
	assert (first.truncated);

	auto middle = SliceCommentPage (40, 16, 16);
	assert (middle.offset == 16u && middle.count == 16u && middle.truncated);

	auto last = SliceCommentPage (40, 32, 16);
	assert (last.offset == 32u && last.count == 8u && !last.truncated);

	auto exact = SliceCommentPage (16, 0, 16);
	assert (exact.count == 16u && !exact.truncated);

	auto single = SliceCommentPage (256, 255, 16);
	assert (single.offset == 255u && single.count == 1u && !single.truncated);

	auto empty = SliceCommentPage (0, 0, 16);
	assert (empty.count == 0u && empty.truncated == false);

	// A page size outside 1..16 is clamped, never honoured as given.
	auto clamped = SliceCommentPage (40, 0, 4096);
	assert (clamped.limit == 16u && clamped.count == 16u && clamped.truncated);
	auto zeroLimit = SliceCommentPage (40, 0, 0);
	assert (zeroLimit.limit == 1u && zeroLimit.count == 1u && zeroLimit.truncated);

	// An offset past the retained records is an empty page with a truthful
	// total; it never reads out of range and never fails.
	auto beyond = SliceCommentPage (5, 255, 16);
	assert (beyond.total == 5u && beyond.offset == 5u && beyond.count == 0u);
	assert (!beyond.truncated);
#endif
}

static std::string SampleIdentityArtRendered (int interiorLines = 9)
{
	std::string rendered = "+--[ SHA  256]----+\n";
	for (int i = 0; i < interiorLines; ++i) rendered += "|" + std::string (17, '.') + "|\n";
	rendered += "+" + std::string (17, '-') + "+\n";
	return rendered;
}

static void TestIdentityArt ()
{
	static_assert (IDENTITY_ART_LINE_COUNT == 11);
	static_assert (IDENTITY_ART_LINE_COLUMNS == 19);
	static_assert (IDENTITY_ART_MAX_RENDERED_BYTES <= IDENTITY_ART_MAX_RESPONSE_BYTES);
	static_assert (IDENTITY_ART_MAX_RESPONSE_BYTES < MAX_RESPONSE_PAYLOAD);
	assert (IsPublicIdentityArtServiceKind ("server"));
	assert (IsPublicIdentityArtServiceKind ("http"));
	assert (IsPublicIdentityArtServiceKind ("irc"));
	assert (IsPublicIdentityArtServiceKind ("httpbidirserver"));
	assert (IsPublicIdentityArtServiceKind ("udpserver"));
	assert (IsPublicIdentityArtServiceKind ("streamrserver"));
	for (const auto kind : { "client", "ircclient", "httpproxy", "socksproxy", "sam", "torrents", "" })
		assert (!IsPublicIdentityArtServiceKind (kind));

	// Strict read-only request grammar. Service rows use the live opaque
	// ticket; arbitrary hashes, destinations and keys are never accepted.
	const std::string ticket (32, 'a');
	auto router = ParseRequest ("I2PDTUI/1 IDENTITY-ART router");
	assert (router && router->type == RequestType::IdentityArt);
	assert (router->identityArtSubject == IdentityArtSubject::Router && router->argument.empty ());
	auto service = ParseRequest ("I2PDTUI/1 IDENTITY-ART service " + ticket);
	assert (service && service->type == RequestType::IdentityArt);
	assert (service->identityArtSubject == IdentityArtSubject::Service);
	assert (service->argument == ticket);
	const std::string marker = "SECRET_OPERAND_MARKER";
	const std::string b32 (52, 'a');
	const std::string upperTicket (32, 'A');
	const std::string base64Identity = std::string (43, 'A') + "=";
	const std::string destination (516, 'A');
	for (const auto & bad :
		{ std::string (), std::string ("router extra"), std::string ("ROUTER"), std::string ("service"),
			std::string ("service " + ticket + " extra"), std::string ("service " + upperTicket),
			std::string ("service " + std::string (31, 'a')), std::string ("service " + std::string (33, 'a')),
			std::string ("service " + b32), std::string ("service " + base64Identity),
			std::string ("service " + destination), std::string ("service " + marker),
			std::string ("service ") + marker, std::string ("service " + ticket + "\nQUIT") })
	{
		auto rejected = ParseRequest ("I2PDTUI/1 IDENTITY-ART " + bad);
		assert (!rejected);
		assert (rejected.error ().message.find (marker) == std::string_view::npos);
		assert (rejected.error ().message.find (ticket) == std::string_view::npos);
	}
	std::string overlong = "I2PDTUI/1 IDENTITY-ART service ";
	overlong.append (MAX_REQUEST_LINE, 'a');
	auto tooLong = ParseRequest (overlong);
	assert (!tooLong && tooLong.error ().code == ErrorCode::MalformedRequest);

	// The response is a strict bounded encoding of the 11x19 renderer.
	const std::string rendered = SampleIdentityArtRendered ();
	const std::string serviceIdentity (52, 'a');
	const std::string routerIdentity = std::string (43, 'A') + "=";
	auto servicePayload = EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, rendered);
	assert (servicePayload && servicePayload->size () <= IDENTITY_ART_MAX_RESPONSE_BYTES);
	assert (servicePayload->starts_with ("art.subject=service\nart.identity=" + serviceIdentity + "\nart.count=11\n"));
	auto parsedService = ParseIdentityArtPayload (*servicePayload);
	assert (parsedService && parsedService->subject == IdentityArtSubject::Service);
	assert (parsedService->identity == serviceIdentity);
	assert (parsedService->lines[0] == "+--[ SHA  256]----+");
	assert (parsedService->lines[10] == "+" + std::string (17, '-') + "+");
	for (const auto & line : parsedService->lines) assert (IdentityArtResponse::ValidLine (line));
	auto routerPayload = EncodeIdentityArtPayload (IdentityArtSubject::Router, routerIdentity, rendered);
	assert (routerPayload && routerPayload->size () <= IDENTITY_ART_MAX_RESPONSE_BYTES);
	auto parsedRouter = ParseIdentityArtPayload (*routerPayload);
	assert (parsedRouter && parsedRouter->subject == IdentityArtSubject::Router);
	assert (parsedRouter->identity == routerIdentity);

	// Canonical identity encodings only.
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Router, serviceIdentity, rendered));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, routerIdentity, rendered));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, std::string (51, 'a') + "b", rendered));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, std::string (52, 'A'), rendered));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Router, std::string (42, 'A') + "B=", rendered));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Router, std::string (43, 'A'), rendered));

	// Renderer output bounds: exact line count/width, printable ASCII,
	// LF termination and the 4096-byte ceiling.
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, ""));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, SampleIdentityArtRendered (8)));
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, SampleIdentityArtRendered (10)));
	std::string noTerminator = rendered;
	noTerminator.pop_back ();
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, noTerminator));
	std::string crlf = rendered;
	for (size_t pos = 0; (pos = crlf.find ('\n', pos)) != std::string::npos; pos += 2) crlf.replace (pos, 1, "\r\n");
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, crlf));
	std::string shortLine = rendered;
	shortLine.replace (shortLine.find ("|.................|"), 19, "|................|");
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, shortLine));
	std::string ansiLine = rendered;
	ansiLine[ansiLine.find ("|.................|") + 1] = '\x1b';
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, ansiLine));
	std::string nonAscii = rendered;
	nonAscii[nonAscii.find ("|.................|") + 1] = '\x80';
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, nonAscii));
	std::string oversized = rendered;
	oversized.append (5000, 'x');
	assert (!EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, oversized));
	// Printable markup is data, not interpreted, and survives unchanged.
	std::string htmlRendered = rendered;
	htmlRendered.replace (htmlRendered.find ("|.................|"), 19, "|" + std::string (17, '<') + "|");
	auto htmlPayload = EncodeIdentityArtPayload (IdentityArtSubject::Service, serviceIdentity, htmlRendered);
	assert (htmlPayload);
	auto htmlParsed = ParseIdentityArtPayload (*htmlPayload);
	assert (htmlParsed && htmlParsed->lines[1] == "|" + std::string (17, '<') + "|");

	// Malformed responses fail closed: missing/duplicate/unknown fields,
	// wrong count, broken lines, CRLF, truncation and payload overflow.
	const auto replaceOnce = [] (std::string text, std::string_view from, std::string_view to)
	{
		const auto pos = text.find (from);
		assert (pos != std::string::npos);
		text.replace (pos, from.size (), to);
		return text;
	};
	for (const auto & bad : { std::string (), replaceOnce (*servicePayload, "art.count=11\n", ""),
			 replaceOnce (*servicePayload, "art.count=11\n", "art.count=12\n"),
			 replaceOnce (*servicePayload, "art.count=11\n", "art.count=11\nextra=1\n"),
			 replaceOnce (*servicePayload, "art.subject=service\n", "art.subject=bad\n"),
			 replaceOnce (*servicePayload, "art.identity=" + serviceIdentity, "art.identity=" + routerIdentity),
			 replaceOnce (*servicePayload, serviceIdentity, std::string (52, 'A')),
			 replaceOnce (*servicePayload, "\n", "\r\n"),
			 replaceOnce (*servicePayload, "|.................|", "|................|"),
			 (*servicePayload).substr (0, servicePayload->size () - 1),
			 std::string (IDENTITY_ART_MAX_RESPONSE_BYTES + 1, 'a') })
		assert (!ParseIdentityArtPayload (bad));
	std::string duplicate = *servicePayload;
	duplicate += "art.subject=service\n";
	assert (!ParseIdentityArtPayload (duplicate));
	std::string ansiPayload = *servicePayload;
	const auto interior = ansiPayload.find (std::string (17, '.'));
	assert (interior != std::string::npos);
	ansiPayload[interior] = '\x1b';
	assert (!ParseIdentityArtPayload (ansiPayload));

	// Framing stays well below the protocol payload ceiling.
	auto frame = MakeResponse (ResponseStatus::Ok, *routerPayload);
	const auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header && header->payloadSize == routerPayload->size ());
	assert (header->payloadSize <= MAX_RESPONSE_PAYLOAD);
	assert (frame.substr (newline + 1) == *routerPayload);
}

static IdentityIconResponse MakeSampleIdentityIconResponse (
	IdentityArtSubject subject, const std::string & identity, bool stroke = true)
{
	IdentityIconResponse response;
	response.subject = subject;
	response.identity = identity;
	response.size = IDENTITY_ICON_SIZE;
	response.foreground = 0x123456;
	response.background = 0xffffff;
	response.hasStroke = stroke;
	response.strokeColor = stroke ? 0xedcba9 : 0;
	IdentityIconPatch patch;
	patch.type = 1;
	patch.rotation = 2;
	patch.invert = true;
	patch.stroked = stroke;
	patch.vertexCount = 3;
	patch.vertices[0] = IdentityIconPoint { 0, 4 };
	patch.vertices[1] = IdentityIconPoint { 4, 0 };
	patch.vertices[2] = IdentityIconPoint { 0, 0 };
	for (auto & row : response.patches)
		for (auto & item : row) item = patch;
	return response;
}

static IdentityIconResponse MakeNativeIdentityIconResponse (IdentityArtSubject subject, const std::string & identity)
{
	std::array<uint8_t, 32> digest { };
	for (size_t i = 0; i < digest.size (); ++i) digest[i] = static_cast<uint8_t> (i * 7 + 3);
	const auto code = i2p::identicon::JavaArraysHashCode (digest);
	const auto descriptor = i2p::identicon::DescribeIdenticon (code, IDENTITY_ICON_SIZE);
	const auto colorValue = [] (i2p::identicon::IdenticonColor color) -> uint32_t
	{
		return (static_cast<uint32_t> (color.red) << 16) | (static_cast<uint32_t> (color.green) << 8)
			| static_cast<uint32_t> (color.blue);
	};
	IdentityIconResponse response;
	response.subject = subject;
	response.identity = identity;
	response.size = descriptor.size;
	response.foreground = colorValue (descriptor.foreground);
	response.background = colorValue (descriptor.background);
	response.hasStroke = descriptor.hasStroke;
	response.strokeColor = descriptor.hasStroke ? colorValue (descriptor.stroke) : 0;
	for (size_t row = 0; row < 3; ++row)
	{
		for (size_t column = 0; column < 3; ++column)
		{
			const auto geometry = i2p::identicon::DescribeIdenticonPatch (descriptor, row, column);
			assert (geometry);
			auto & patch = response.patches[row][column];
			patch.type = geometry->type;
			patch.rotation = geometry->rotation;
			patch.invert = geometry->invert;
			patch.stroked = geometry->stroked;
			patch.vertexCount = geometry->vertexCount;
			for (size_t i = 0; i < geometry->vertexCount; ++i)
				patch.vertices[i] = IdentityIconPoint { geometry->vertices[i].x, geometry->vertices[i].y };
		}
	}
	return response;
}

static void TestIdentityIcon ()
{
	static_assert (IDENTITY_ICON_MIN_SIZE == 16);
	static_assert (IDENTITY_ICON_MAX_SIZE == 512);
	static_assert (IDENTITY_ICON_SIZE >= IDENTITY_ICON_MIN_SIZE && IDENTITY_ICON_SIZE <= IDENTITY_ICON_MAX_SIZE);
	static_assert (IDENTITY_ICON_PATCH_COUNT == 9);
	static_assert (IDENTITY_ICON_MAX_RESPONSE_BYTES < MAX_RESPONSE_PAYLOAD);

	// Strict read-only request grammar, matching IDENTITY-ART.
	const std::string ticket (32, 'a');
	auto router = ParseRequest ("I2PDTUI/1 IDENTITY-ICON router");
	assert (router && router->type == RequestType::IdentityIcon);
	assert (router->identityArtSubject == IdentityArtSubject::Router && router->argument.empty ());
	auto service = ParseRequest ("I2PDTUI/1 IDENTITY-ICON service " + ticket);
	assert (service && service->type == RequestType::IdentityIcon);
	assert (service->identityArtSubject == IdentityArtSubject::Service);
	assert (service->argument == ticket);
	const std::string marker = "SECRET_OPERAND_MARKER";
	const std::string b32 (52, 'a');
	const std::string upperTicket (32, 'A');
	const std::string base64Identity = std::string (43, 'A') + "=";
	const std::string destination (516, 'A');
	for (const auto & bad :
		{ std::string (), std::string ("router extra"), std::string ("ROUTER"), std::string ("service"),
			std::string ("service " + ticket + " extra"), std::string ("service " + upperTicket),
			std::string ("service " + std::string (31, 'a')), std::string ("service " + std::string (33, 'a')),
			std::string ("service " + b32), std::string ("service " + base64Identity),
			std::string ("service " + destination), std::string ("service " + marker),
			std::string ("service ") + marker, std::string ("service " + ticket + "\nQUIT") })
	{
		auto rejected = ParseRequest ("I2PDTUI/1 IDENTITY-ICON " + bad);
		assert (!rejected);
		assert (rejected.error ().message.find (marker) == std::string_view::npos);
		assert (rejected.error ().message.find (ticket) == std::string_view::npos);
	}
	std::string overlong = "I2PDTUI/1 IDENTITY-ICON service ";
	overlong.append (MAX_REQUEST_LINE, 'a');
	auto tooLong = ParseRequest (overlong);
	assert (!tooLong && tooLong.error ().code == ErrorCode::MalformedRequest);
	// IDENTITY-ART remains the separate request type.
	auto art = ParseRequest ("I2PDTUI/1 IDENTITY-ART router");
	assert (art && art->type == RequestType::IdentityArt);

	// Canonical response encoding for both public subjects.
	const std::string serviceIdentity (52, 'a');
	const std::string routerIdentity = std::string (43, 'A') + "=";
	const auto serviceSample = MakeSampleIdentityIconResponse (IdentityArtSubject::Service, serviceIdentity);
	const auto servicePayload = EncodeIdentityIconPayload (serviceSample);
	assert (servicePayload && servicePayload->size () <= IDENTITY_ICON_MAX_RESPONSE_BYTES);
	assert (servicePayload->starts_with ("icon.subject=service\nicon.identity=" + serviceIdentity
		+ "\nicon.size=128\nicon.foreground=123456\nicon.background=ffffff\n"
		+ "icon.stroke=1\nicon.strokecolor=edcba9\n"));
	assert (servicePayload->find ("icon.patch.0=1,2,1,1,3,0:4,4:0,0:0\n") != std::string::npos);
	assert (servicePayload->find ("icon.patch.8=1,2,1,1,3,0:4,4:0,0:0\n") != std::string::npos);
	const auto parsedService = ParseIdentityIconPayload (*servicePayload);
	assert (parsedService && *parsedService == serviceSample);
	const auto routerSample = MakeSampleIdentityIconResponse (IdentityArtSubject::Router, routerIdentity);
	const auto routerPayload = EncodeIdentityIconPayload (routerSample);
	assert (routerPayload && routerPayload->size () <= IDENTITY_ICON_MAX_RESPONSE_BYTES);
	const auto parsedRouter = ParseIdentityIconPayload (*routerPayload);
	assert (parsedRouter && *parsedRouter == routerSample);

	// Stroke-free payloads omit the optional stroke color.
	const auto plainSample = MakeSampleIdentityIconResponse (IdentityArtSubject::Service, serviceIdentity, false);
	const auto plainPayload = EncodeIdentityIconPayload (plainSample);
	assert (plainPayload);
	assert (plainPayload->find ("icon.stroke=0\n") != std::string::npos);
	assert (plainPayload->find ("icon.strokecolor=") == std::string::npos);
	const auto parsedPlain = ParseIdentityIconPayload (*plainPayload);
	assert (parsedPlain && *parsedPlain == plainSample);

	// Geometry derived by the native renderer survives the protocol.
	const auto derivedSample = MakeNativeIdentityIconResponse (IdentityArtSubject::Service, serviceIdentity);
	const auto derivedPayload = EncodeIdentityIconPayload (derivedSample);
	assert (derivedPayload && derivedPayload->size () <= IDENTITY_ICON_MAX_RESPONSE_BYTES);
	const auto parsedDerived = ParseIdentityIconPayload (*derivedPayload);
	assert (parsedDerived && *parsedDerived == derivedSample);
	assert (parsedDerived->size == IDENTITY_ICON_SIZE);
	assert (static_cast<size_t> (parsedDerived->patches[1][1].type) < i2p::identicon::IDENTICON_PATCH_COUNT);

	// Canonical identity encodings only.
	auto invalid = serviceSample;
	invalid.subject = IdentityArtSubject::Router;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.identity = routerIdentity;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.identity = std::string (51, 'a') + "b";
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.identity = std::string (52, 'A');
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = routerSample;
	invalid.identity = std::string (42, 'A') + "B=";
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = routerSample;
	invalid.identity = std::string (43, 'A');
	assert (!EncodeIdentityIconPayload (invalid));

	// Size, color and patch geometry bounds in the encoder.
	invalid = serviceSample;
	invalid.size = IDENTITY_ICON_MIN_SIZE - 1;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.size = IDENTITY_ICON_MAX_SIZE + 1;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.foreground = 0x1000000;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.background = 0x1000000;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.strokeColor = 0x1000000;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.hasStroke = false;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].type = 16;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].rotation = 4;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].vertexCount = 2;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].vertexCount = 8;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].stroked = false;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].vertices[0].x = 5;
	assert (!EncodeIdentityIconPayload (invalid));
	invalid = serviceSample;
	invalid.patches[0][0].vertices[0].y = 5;
	assert (!EncodeIdentityIconPayload (invalid));

	// Strict payload parsing: missing, duplicate, unknown, malformed,
	// CRLF, controls, oversized fields and geometry bounds fail closed.
	const auto replaceOnce = [] (std::string text, std::string_view from, std::string_view to)
	{
		const auto pos = text.find (from);
		assert (pos != std::string::npos);
		text.replace (pos, from.size (), to);
		return text;
	};
	const auto & base = *servicePayload;
	const std::string patchRow = "1,2,1,1,3,0:4,4:0,0:0";
	for (const auto & bad :
		{ std::string (), replaceOnce (base, "icon.size=128\n", ""),
			replaceOnce (base, "icon.size=128\n", "icon.size=15\n"),
			replaceOnce (base, "icon.size=128\n", "icon.size=513\n"),
			replaceOnce (base, "icon.size=128\n", "icon.size=0128\n"),
			replaceOnce (base, "icon.foreground=123456\n", ""), replaceOnce (base, "icon.background=ffffff\n", ""),
			replaceOnce (base, "icon.stroke=1\n", "icon.stroke=2\n"),
			replaceOnce (base, "icon.stroke=1\n", "icon.stroke=0\n"),
			replaceOnce (base, "icon.strokecolor=edcba9\n", ""),
			replaceOnce (base, "icon.subject=service\n", "icon.subject=bad\n"),
			replaceOnce (base, "icon.subject=service\n", "icon.subject=router\n"),
			replaceOnce (base, serviceIdentity, std::string (52, 'A')),
			replaceOnce (base, "icon.foreground=123456\n", "icon.foreground=1234567\n"),
			replaceOnce (base, "icon.foreground=123456\n", "icon.foreground=ABCDEF\n"),
			replaceOnce (base, "icon.foreground=123456\n", "icon.foreground=#12345\n"),
			replaceOnce (base, "icon.background=ffffff\n", "icon.background=fffff\n"),
			replaceOnce (base, "icon.strokecolor=edcba9\n", "icon.strokecolor=GGGGGG\n"),
			replaceOnce (base, "icon.patch.0=", "icon.patch.9="), replaceOnce (base, "icon.patch.0=", "icon.patch.00="),
			replaceOnce (base, "icon.patch.8=", "icon.patch.09="),
			replaceOnce (base, patchRow, "1,2,1,1,3,0:4,4:0,5:0"), replaceOnce (base, patchRow, "1,2,1,1,3,0:4,4:0"),
			replaceOnce (base, patchRow, patchRow + ",0:0"), replaceOnce (base, patchRow, "16,2,1,1,3,0:4,4:0,0:0"),
			replaceOnce (base, patchRow, "1,4,1,1,3,0:4,4:0,0:0"),
			replaceOnce (base, patchRow, "1,2,1,0,3,0:4,4:0,0:0"),
			replaceOnce (base, patchRow, "1,2,2,1,3,0:4,4:0,0:0"),
			replaceOnce (base, patchRow, "1,2,1,1,3,0:4,40:0,0:0"),
			replaceOnce (base, patchRow, "1,2,1,1,3,0,4:4:0,0:0"), replaceOnce (base, "\n", "\r\n"),
			replaceOnce (base, "icon.subject=service\n", "icon.subject=service\nextra=1\n"),
			replaceOnce (base, "icon.background=ffffff\n", "icon.background=ffffff\nicon.background=ffffff\n"),
			base.substr (0, base.size () - 1), std::string (IDENTITY_ICON_MAX_RESPONSE_BYTES + 1, 'a') })
		assert (!ParseIdentityIconPayload (bad));
	std::string missingPatch = base;
	const auto patchLine = missingPatch.find ("icon.patch.8=");
	assert (patchLine != std::string::npos);
	const auto patchEnd = missingPatch.find ('\n', patchLine);
	missingPatch.erase (patchLine, patchEnd - patchLine + 1);
	assert (!ParseIdentityIconPayload (missingPatch));
	std::string duplicatePatch = base;
	duplicatePatch += "icon.patch.0=" + patchRow + "\n";
	assert (!ParseIdentityIconPayload (duplicatePatch));
	std::string plainWithColor = *plainPayload;
	plainWithColor = replaceOnce (plainWithColor, "icon.stroke=0\n", "icon.stroke=0\nicon.strokecolor=000000\n");
	assert (!ParseIdentityIconPayload (plainWithColor));
	std::string control = base;
	control[control.find ("icon.subject=service")] = '\x1b';
	assert (!ParseIdentityIconPayload (control));
	std::string del = base;
	del[del.find ("icon.size=128")] = '\x7f';
	assert (!ParseIdentityIconPayload (del));
	std::string bidi = base;
	bidi.insert (bidi.find ("icon.size=128"), "\xE2\x80\xAE");
	assert (!ParseIdentityIconPayload (bidi));

	// Framing stays well below the protocol payload ceiling.
	auto frame = MakeResponse (ResponseStatus::Ok, *routerPayload);
	const auto newline = frame.find ('\n');
	assert (newline != std::string::npos);
	auto header = ParseResponseHeader (std::string_view (frame).substr (0, newline));
	assert (header && header->payloadSize == routerPayload->size ());
	assert (header->payloadSize <= MAX_RESPONSE_PAYLOAD);
	assert (frame.substr (newline + 1) == *routerPayload);
}

int main ()
{
	// Flush constant phase names before executing each check. A native
	// heap exception may leave no assertion output; these markers locate
	// the active phase without retaining any parsed input or credentials.
	const auto run = [] (const char * phase, void (*test) ())
	{
		std::fputs ("[tui-protocol] ", stderr);
		std::fputs (phase, stderr);
		std::fputc ('\n', stderr);
		std::fflush (stderr);
		test ();
	};
	run ("decimal-fields", &TestDecimalFields);
	run ("requests", &TestRequests);
	run ("torrent-create-v3", &TestTorrentCreateV3);
	run ("request-line-feed", &TestRequestLineFeed);
	run ("comment-requests", &TestCommentRequests);
	run ("bounded-container-writes", &TestBoundedContainerWrites);
	run ("admin-commands", &TestAdminCommands);
	run ("tunnel-reseed-admin", &TestTunnelAndReseedAdminVerbs);
	run ("address-replace", &TestAddressReplaceVerbs);
	run ("address-conflict", &TestAddressConflictVerbs);
	run ("config-requests", &TestConfigRequests);
	run ("torrent-requests", &TestTorrentRequests);
	run ("comment-page-bounds", &TestCommentPageBounds);
	run ("identity-art", &TestIdentityArt);
	run ("identity-icon", &TestIdentityIcon);
	run ("response-header", &TestResponseHeader);
	run ("framing", &TestFraming);
	run ("clock-diagnostics", &TestClockDiagnostics);
	run ("fields", &TestFields);
	std::fputs ("[tui-protocol] complete\n", stderr);
	std::fflush (stderr);
	return 0;
}
