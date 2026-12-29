/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test torrents magnet.
 *
 * Parses BTIH magnets in hex and Base32, normalizing names,
 * deduplicating trackers, rejecting unsafe schemes, fragments, escapes
 * and oversized arguments.
 *
 */

#include <cassert>
#include <initializer_list>
#include <string>
#include "TorrentsControl.h"
#ifndef NO_TORRENTS
using namespace i2p::torrents;
int main ()
{
	const std::string topic = "magnet:?xt=urn:btih:" + std::string (40, '0');
	auto parsed = ParseTorrentMagnet (topic
		+ "&dn=hello%20world&tr=http%3A%2F%2Fa.i2p%2Fa"
		  "&tr=http%3A%2F%2Fa.i2p%2Fb&tr=http%3A%2F%2Fa.i2p%2Fa&tr=http%3A%2F%2Fpublic.example%2Fa");
	assert (parsed && parsed->name == "hello world");
	assert (parsed->trackers.size () == 2);
	assert (parsed->trackers[0] == "http://a.i2p/a");
	assert (parsed->trackers[1] == "http://a.i2p/b");
	auto base32 = ParseTorrentMagnet ("magnet:?xt=urn%3Abtih%3A" + std::string (32, 'A'));
	assert (base32 && base32->infoHash == parsed->infoHash);
	const std::string hash = "000102030405060708090a0b0c0d0e0f10111213";
	const auto canonical = ParseTorrentMagnet ("magnet:?xt=urn:btih:" + hash);
	assert (canonical);
	for (const auto raw : { hash.c_str (), "000102030405060708090A0B0C0D0E0F10111213",
			 "AAAQEAYEAUDAOCAJBIFQYDIOB4IBCEQT", "aaaqeayeaudaocajbifqydiob4ibceqt" })
	{
		auto bare = ParseTorrentMagnet (raw);
		assert (bare && bare->infoHash == canonical->infoHash && bare->trackers.empty () && bare->name.empty ());
		const auto legacy = std::string ("maggot://") + raw;
		for (const auto & link : { legacy, legacy + ":" + std::string (40, 'F') })
		{
			const auto imported = ParseTorrentMagnet (link);
			assert (imported && imported->infoHash == canonical->infoHash && imported->trackers.empty ()
				&& imported->name.empty ());
		}
		for (const auto suffix : { ":", ":bad", "?tr=http://example.i2p/", ":1234:5678", " " })
			assert (!ParseTorrentMagnet (legacy + suffix));
		assert (!ParseTorrentMagnet (legacy + ":" + std::string (40, 'g')));
		assert (!ParseTorrentMagnet ("maggot://:" + hash));
		assert (!ParseTorrentMagnet (std::string (raw).substr (1)));
		assert (!ParseTorrentMagnet (std::string (raw) + "0"));
		assert (!ParseTorrentMagnet (std::string (raw) + "&dn=not-a-topic"));
		assert (!ParseTorrentMagnet (" " + std::string (raw)));
		assert (!ParseTorrentMagnet (std::string (raw) + '\0'));
	}
	assert (!ParseTorrentMagnet (std::string (32, '0')));
	assert (!ParseTorrentMagnet (std::string (40, 'g')));
	assert (!ParseTorrentMagnet (std::string (31, 'A') + "%41"));
	assert (!ParseTorrentMagnet (std::string (31, 'A') + '\xF0'));
	assert (!ParseTorrentMagnet (std::string (32, 'A') + "&dn=test"));
	assert (!ParseTorrentMagnet (std::string (52, 'a') + ".b32.i2p"));
	assert (ParseTorrentMagnet (topic + "&xt=urn:btih:" + std::string (32, 'a')));
	assert (!ParseTorrentMagnet (topic + "&xt=urn:btih:" + std::string (40, '1')));
	assert (!ParseTorrentMagnet (topic + "&xt=urn:btih:bad"));
	assert (!ParseTorrentMagnet (topic + "&dn=%"));
	assert (!ParseTorrentMagnet (topic + "&dn=%0Ainjection"));
	assert (!ParseTorrentMagnet (topic + "&dn=%00"));
	// C1 controls, DEL and malformed UTF-8 must not enter the display name.
	assert (!ParseTorrentMagnet (topic + "&dn=%C2%85"));
	assert (!ParseTorrentMagnet (topic + "&dn=%C2%9B"));
	assert (!ParseTorrentMagnet (topic + "&dn=%7F"));
	assert (!ParseTorrentMagnet (topic + "&dn=%C0%AF"));
	assert (!ParseTorrentMagnet (topic + "&tr=http%3A%2F%2Fa.i2p%2F%C2%9B"));
	assert (ParseTorrentMagnet (topic + "&dn=Se%C3%B1al"));
	assert (!ParseTorrentMagnet (topic + "#fragment"));
	assert (!ParseTorrentMagnet ("magnet:?xt=urn:btmh:1220abcd"));
	assert (!ParseTorrentMagnet ("magnet:?xt=urn:btih:" + std::string (32, '8')));
	assert (!ParseTorrentMagnet (topic + "&dn=" + std::string (MAX_CONTROL_ARGUMENT, 'x')));
	auto unsafe = ParseTorrentMagnet (topic
		+ "&tr=http://user@tracker.i2p/a&tr=https://tracker.i2p/a"
		  "&tr=udp://tracker.i2p:6881/a");
	assert (unsafe && unsafe->trackers.size () == 1);
	return 0;
}
#else
int main ()
{
	return 0;
}
#endif
