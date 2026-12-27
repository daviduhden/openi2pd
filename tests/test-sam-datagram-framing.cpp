/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test sam datagram framing.
 *
 * Parses SAM 3.x datagram first lines, supporting versioned and legacy
 * forms, per-datagram ports, raw protocol and repeated spaces while
 * rejecting missing nickname/destination and computing resume offsets
 * for split sends.
 *
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

#include "SAM.h"
#include "Datagram.h"

int main ()
{
	using namespace i2p::client;
	static_assert (i2p::datagram::DATAGRAM_MAX_WIRE_SIZE == 61 * 1024);
	static_assert (i2p::datagram::MAX_DATAGRAM_SIZE == i2p::datagram::DATAGRAM_MAX_WIRE_SIZE);
	static_assert (SAM_DATAGRAM_SEND_MAX_SIZE == 31744);
	static_assert (SAM_RAW_SEND_MAX_SIZE == 32768);

	SAMDatagramHeader header;
	std::string_view payload;
	const std::string prefix = "3.3 nick dest";
	std::string packet = prefix + "\n" + std::string (32768, '\0');
	assert (ParseSAMUDPFrame (packet, header, payload));
	assert (header.destination == "dest" && payload.size () == SAM_RAW_SEND_MAX_SIZE);
	packet += 'x';
	assert (!ParseSAMUDPFrame (packet, header, payload));
	assert (header.destination.empty () && payload.empty ());
	packet = prefix + std::string (1023 - prefix.size (), ' ') + "\n" + std::string (32768, 'x');
	assert (packet.size () == SAM_UDP_PACKET_LIMIT && ParseSAMUDPFrame (packet, header, payload));
	packet.insert (prefix.size (), 1, ' ');
	assert (!ParseSAMUDPFrame (packet, header, payload)); // silent truncation
	packet = prefix + std::string (2047 - prefix.size (), ' ') + "\n" + std::string (31744, 'x');
	assert (ParseSAMUDPFrame (packet, header, payload));
	assert (payload.size () == SAM_DATAGRAM_SEND_MAX_SIZE);
	packet.pop_back ();
	packet.insert (prefix.size (), 1, ' ');
	assert (!ParseSAMUDPFrame (packet, header, payload));
	assert (!ParseSAMUDPFrame (prefix, header, payload));
	assert (!ParseSAMUDPFrame (prefix + '\0' + "\n", header, payload));
	assert (ParseSAMDatagramHeader (
		"3.2 session123 "
		"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
		header));
	assert (header.version == "3.2");
	assert (header.sessionID == "session123");
	assert (header.options.empty ());
	assert (header.destination.size () > 32);

	// SAM 3.2 per-datagram ports and raw protocol.
	assert (ParseSAMDatagramHeader ("3.2 nick dest FROM_PORT=1234 TO_PORT=5678 PROTOCOL=18", header));
	assert (header.version == "3.2");
	assert (header.sessionID == "nick");
	assert (header.destination == "dest");
	assert (header.options == "FROM_PORT=1234 TO_PORT=5678 PROTOCOL=18");
	uint16_t from = 1, to = 2;
	uint8_t protocol = 3;
	assert (ResolveSAMDatagramOptions (header.options, true, from, to, protocol));
	assert (from == 1234 && to == 5678 && protocol == 18);
	// Any malformed override rejects the entire datagram, even if a
	// preceding field was valid or a duplicate used another case.
	for (const auto * bad : { "FROM_PORT=-1", "FROM_PORT=65536", "TO_PORT=", "FROM_PORT=1 TO_PORT=65536",
			 "FROM_PORT=1 TO_PORT=2 PROTOCOL=256", "PROTOCOL=18x", "TO_PORT", "FROM_PORT=1 from_port=2",
			 "PROTOCOL=1 protocol=1", "TO_PORT=\"4", "TO_PORT=\"4\"x" })
	{
		assert (!ResolveSAMDatagramOptions (bad, true, from, to, protocol));
		assert (!ResolveSAMDatagramOptions (bad, false, from, to, protocol));
		assert (from == 1234 && to == 5678 && protocol == 18);
	}
	assert (ResolveSAMDatagramOptions ("TO_PORT=0 PROTOCOL=33", false, from, to, protocol));
	assert (from == 1234 && !to && protocol == 18);
	assert (ResolveSAMDatagramOptions ("FROM_PORT=65535 PROTOCOL=0", true, from, to, protocol));
	assert (ResolveSAMDatagramOptions ("", true, from, to, protocol));
	assert (from == 65535 && !to && !protocol);

	SAMDeliveryOptions defaults;
	assert (defaults.ApplyDefaults (ParseSAMParams ("crypto.tagsToSend=125 clientMessageTimeout=750").values));
	auto first = defaults;
	assert (ResolveSAMDatagramOptions (
		"SEND_TAGS=52 TAG_THRESHOLD=2 SEND_LEASESET=false EXPIRES=2", true, from, to, protocol, first));
	assert (first.garlic.tags == 51 && first.garlic.threshold == 2 && !first.garlic.bundleLeaseSet);
	const auto admitted = SAMDeliveryOptions::Clock::time_point { };
	// SAM EXPIRES seconds and clientMessageTimeout milliseconds feed the
	// I2CPSendPolicy relative window, which clamps active deadlines to
	// 8..90 seconds; zero remains disabled.
	assert (!first.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (7999)));
	assert (first.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (8000)));
	assert (!defaults.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (7999)));
	assert (defaults.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (8000)));
	auto capped = defaults;
	assert (ResolveSAMDatagramOptions ("EXPIRES=120", true, from, to, protocol, capped));
	assert (!capped.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (89999)));
	assert (capped.ForSend (admitted).Expired (admitted + std::chrono::milliseconds (90000)));
	assert (defaults.garlic.tags == 125 && defaults.garlic.bundleLeaseSet);
	auto second = defaults;
	assert (ResolveSAMDatagramOptions (
		"SEND_TAGS=0 SEND_LEASESET=true TAG_THRESHOLD=2147483647 EXPIRES=0", false, from, to, protocol, second));
	assert (second.garlic.bundleLeaseSet && !second.garlic.tags && second.garlic.threshold == 192);
	assert (!second.ForSend (admitted).Expired (SAMDeliveryOptions::Clock::time_point::max ()));
	for (const auto * bad : { "SEND_TAGS=-2", "SEND_TAGS=3 SEND_TAGS=2", "EXPIRES=2147483648", "TAG_THRESHOLD=5x",
			 "TO_PORT=1 SEND_TAGS=1 SEND_LEASESET=no", "EXPIRES=" })
	{
		assert (!ResolveSAMDatagramOptions (bad, true, from, to, protocol, defaults));
		assert (!to && defaults.garlic.tags == 125 && defaults.timeoutMillis == 750);
	}
	assert (defaults.ApplyDefaults (ParseSAMParams ("shouldBundleReplyInfo=false").values));
	assert (ResolveSAMDatagramOptions ("SEND_LEASESET=true", false, from, to, protocol, defaults));
	assert (!defaults.garlic.bundleLeaseSet);
	// A UDP per-datagram SEND_LEASESET=true cannot re-enable a session's
	// explicit privacy restriction.
	assert (ResolveSAMDatagramOptions ("SEND_LEASESET=true", true, from, to, protocol, defaults));
	assert (!defaults.garlic.bundleLeaseSet);
	auto permissive = SAMDeliveryOptions ();
	assert (permissive.garlic.bundleLeaseSet);
	assert (ResolveSAMDatagramOptions ("SEND_LEASESET=false", true, from, to, protocol, permissive));
	assert (!permissive.garlic.bundleLeaseSet);
	assert (ResolveSAMDatagramOptions ("SEND_LEASESET=true", true, from, to, protocol, permissive));
	assert (!permissive.garlic.bundleLeaseSet);

	// Any 3.x version is accepted on the first line.
	assert (ParseSAMDatagramHeader ("3.0 nick dest", header));
	assert (header.version == "3.0");
	assert (ParseSAMDatagramHeader ("3.99 nick dest", header));
	assert (header.version == "3.99");

	// Legacy form retained for older local clients.
	assert (ParseSAMDatagramHeader ("nick dest FROM_PORT=1", header));
	assert (header.version.empty ());
	assert (header.sessionID == "nick");
	assert (header.destination == "dest");
	assert (header.options == "FROM_PORT=1");

	// SAM 3.2 allows repeated spaces between fields.
	assert (ParseSAMDatagramHeader ("3.2   nick    dest   TO_PORT=7", header));
	assert (header.sessionID == "nick");
	assert (header.destination == "dest");
	assert (header.options == "TO_PORT=7");

	// Missing nickname or destination is not a usable header.
	assert (!ParseSAMDatagramHeader ("3.2 nick", header));
	assert (!ParseSAMDatagramHeader ("nick", header));
	assert (!ParseSAMDatagramHeader ("", header));

	// Resume offset for a DATAGRAM SEND split across reads. A partial
	// payload must keep the complete command line (offset inside the
	// socket buffer), not only the bytes after the parameters. A complete
	// frame with trailing bytes keeps just the trailing fragment.
	const size_t paramsOffset = 14; // "DATAGRAM SEND "
	assert (GetSAMSendResumeOffset (paramsOffset, 100, 0) == paramsOffset + 100);
	assert (GetSAMSendResumeOffset (paramsOffset, 100, 40) == 60);
	assert (GetSAMSendResumeOffset (paramsOffset, 100, 100) == 0);
	assert (GetSAMSendResumeOffset (paramsOffset, 0, 0) == 0);

	// The SAM 3.3 LISTEN_PROTOCOL contract and the DatagramDestination
	// dispatch
	// contract must agree: streaming (6) and the typed datagram protocols
	// (17/19/20) are consumed by their own handlers and are never RAW
	// payloads,
	// while PROTO_UNSPECIFIED (0) and ordinary payload protocols are.
	for (const uint8_t reserved :
		{ SAM_LISTEN_PROTOCOL_STREAMING, PROTOCOL_TYPE_DATAGRAM, PROTOCOL_TYPE_DATAGRAM2, PROTOCOL_TYPE_DATAGRAM3 })
	{
		assert (IsSAMReservedRawListenProtocol (reserved));
		assert (i2p::datagram::IsReservedRawProtocol (reserved));
		assert (i2p::datagram::IsTypedDatagramProtocol (reserved) == (reserved != SAM_LISTEN_PROTOCOL_STREAMING));
	}
	for (const uint8_t allowed : { (uint8_t)0, (uint8_t)PROTOCOL_TYPE_RAW, (uint8_t)33 })
	{
		assert (!IsSAMReservedRawListenProtocol (allowed));
		assert (!i2p::datagram::IsReservedRawProtocol (allowed));
	}
	assert (i2p::datagram::DATAGRAM_RAW_PROTOCOL == PROTOCOL_TYPE_RAW);

	return 0;
}
