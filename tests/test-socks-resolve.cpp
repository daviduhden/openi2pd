/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test SOCKS resolve cache and success replies.
 *
 * Exercises the bounded, expiring torsocks RESOLVE mapping (fake IPv4
 * derivation, determinism, key isolation, expiry and eviction) and the
 * SOCKS5 success replies, which must never carry a wildcard address. No
 * socket, listener or peer is used.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <boost/asio.hpp>

#include "SOCKS.h"

namespace
{
using i2p::proxy::BuildSocksUDPReply;
using i2p::proxy::IsSocksUDPAssociateTargetAllowed;
using i2p::proxy::IsSocksUDPRequestTargetAllowed;
using i2p::proxy::IsValidSocksMappingDomain;
using i2p::proxy::ParseSocksMappingIpv4;
using i2p::proxy::ParseSocksUDPRequest;
using i2p::proxy::SOCKS5_CONNECT_REPLY_PORT;
using i2p::proxy::SOCKS5_REPLY_LOOPBACK_ADDRESS;
using i2p::proxy::SOCKS5_RESOLVE_REPLY_PORT;
using i2p::proxy::SOCKS5ConnectSuccessReply;
using i2p::proxy::SOCKS5UdpAssociateReply;
using i2p::proxy::SOCKS_IP_MAPPING_MAX_ENTRIES;
using i2p::proxy::SOCKS_IP_MAPPING_PREFIX;
using i2p::proxy::SOCKS_RESOLVE_CACHE_MAX_ENTRIES;
using i2p::proxy::SOCKS_RESOLVE_CACHE_TTL_MS;
using i2p::proxy::SOCKS_RESOLVE_FAKE_PREFIX;
using i2p::proxy::SOCKS_UDP_HEADER_MAX_SIZE;
using i2p::proxy::SOCKS_UDP_MAX_PACKET_SIZE;
using i2p::proxy::SOCKS_UDP_MAX_REPLY_MAPPINGS;
using i2p::proxy::SOCKS_UDP_REPLY_MAPPING_TTL_MS;
using i2p::proxy::SocksFakeIPv4Address;
using i2p::proxy::SocksIpMapping;
using i2p::proxy::SocksResolveCache;
using i2p::proxy::SocksUDPReplyMap;
using i2p::proxy::SocksUDPRequest;

constexpr std::uint64_t NOW = 1'700'000'000'000;

std::array<std::uint8_t, 16> MakeKey (std::uint8_t seed)
{
	std::array<std::uint8_t, 16> key { };
	for (std::size_t i = 0; i < key.size (); ++i) key[i] = static_cast<std::uint8_t> (seed + i);
	return key;
}

void TestFakeAddressSpace ()
{
	const auto key = MakeKey (0x11);

	// The fake address always lives in the reserved 255/8 block, so it can
	// never collide with a routable clearnet address.
	for (const char * name : { "example.i2p", "a.b32.i2p", "x", "", "very-long-destination.example.i2p", "255.1.2.3" })
	{
		const auto address = SocksFakeIPv4Address (name, key);
		assert ((address.to_uint () & 0xff000000u) == SOCKS_RESOLVE_FAKE_PREFIX);
		assert (!address.is_unspecified ());
	}

	// Determinism: the same name and key always give the same address.
	const auto first = SocksFakeIPv4Address ("example.i2p", key);
	assert (SocksFakeIPv4Address ("example.i2p", key) == first);

	// Key isolation: a different process key remaps the name (checked over
	// several names so a single hash collision cannot fail the assertion).
	const auto otherKey = MakeKey (0x91);
	bool differs = false;
	for (const char * name : { "one.i2p", "two.i2p", "three.i2p", "four.i2p", "five.i2p", "six.i2p" })
		if (SocksFakeIPv4Address (name, key) != SocksFakeIPv4Address (name, otherKey)) differs = true;
	assert (differs);

	// Different destinations map to different addresses in practice.
	bool namesDiffer = false;
	if (SocksFakeIPv4Address ("one.i2p", key) != SocksFakeIPv4Address ("two.i2p", key)) namesDiffer = true;
	assert (namesDiffer);
}

void TestInsertAndLookup ()
{
	SocksResolveCache cache (MakeKey (0x23));
	assert (cache.Size () == 0);
	assert (cache.Lookup (boost::asio::ip::address_v4 (0x7f000001), NOW).empty ());

	const auto fake = cache.Insert ("example.i2p", NOW);
	assert (cache.Size () == 1);
	assert (cache.Lookup (fake, NOW) == "example.i2p");

	// Re-inserting the same name refreshes the existing entry.
	assert (cache.Insert ("example.i2p", NOW + 1000) == fake);
	assert (cache.Size () == 1);

	// An unrelated address is never resolved.
	assert (cache.Lookup (boost::asio::ip::address_v4 (0x0a000001), NOW).empty ());

	cache.Clear ();
	assert (cache.Size () == 0);
	assert (cache.Lookup (fake, NOW).empty ());
}

void TestExpiry ()
{
	SocksResolveCache cache (MakeKey (0x37));
	const auto fake = cache.Insert ("expiring.i2p", NOW);

	// Live just before the deadline, expired at and after it.
	assert (cache.Lookup (fake, NOW + SOCKS_RESOLVE_CACHE_TTL_MS - 1) == "expiring.i2p");
	assert (cache.Lookup (fake, NOW + SOCKS_RESOLVE_CACHE_TTL_MS).empty ());
	// The expired entry was removed, not retained.
	assert (cache.Size () == 0);

	// A re-resolve after expiry restores the same deterministic address.
	cache.Insert ("expiring.i2p", NOW + SOCKS_RESOLVE_CACHE_TTL_MS + 5);
	assert (cache.Lookup (fake, NOW + SOCKS_RESOLVE_CACHE_TTL_MS + 6) == "expiring.i2p");
}

void TestBoundAndEviction ()
{
	SocksResolveCache cache (MakeKey (0x41));
	assert (SOCKS_RESOLVE_CACHE_MAX_ENTRIES == 256);

	for (std::size_t i = 0; i < SOCKS_RESOLVE_CACHE_MAX_ENTRIES + 100; ++i)
	{
		const auto address = cache.Insert ("host" + std::to_string (i) + ".i2p", NOW + i);
		assert ((address.to_uint () & 0xff000000u) == SOCKS_RESOLVE_FAKE_PREFIX);
		// The cache never exceeds its documented bound.
		assert (cache.Size () <= SOCKS_RESOLVE_CACHE_MAX_ENTRIES);
	}
	assert (cache.Size () == SOCKS_RESOLVE_CACHE_MAX_ENTRIES);

	// The most recent insertion is still resolvable.
	const auto latest = SocksFakeIPv4Address (
		"host" + std::to_string (SOCKS_RESOLVE_CACHE_MAX_ENTRIES + 99) + ".i2p", MakeKey (0x41));
	assert (cache.Lookup (latest, NOW + 1000) == "host355.i2p");

	// Expired entries are dropped before eviction, so re-inserting after
	// the lifetime starts from a small cache instead of evicting live
	// entries.
	cache.Insert ("fresh.i2p", NOW + SOCKS_RESOLVE_CACHE_TTL_MS * 4);
	assert (cache.Size () == 1);
}

void TestIpMapping ()
{
	// Canonical dotted-decimal IPv4 only; shorthand, leading zeros,
	// whitespace, IPv6 and out-of-range parts are rejected without any
	// name lookup.
	std::uint32_t address = 0;
	assert (ParseSocksMappingIpv4 ("192.0.2.1", address));
	assert (address == 0xc0000201u);
	assert (ParseSocksMappingIpv4 ("0.0.0.0", address));
	assert (ParseSocksMappingIpv4 ("255.255.255.255", address));
	for (const char * bad : { "", "192.0.2", "192.0.2.256", "192.0.02.1", "192.0.2.1.", " 192.0.2.1", "192.0.2.1 ",
			 "::1", "127.1", "2130706433", "192.0.2.1:80" })
		assert (!ParseSocksMappingIpv4 (bad, address));

	// Domains are validated syntactically and never resolved.
	assert (IsValidSocksMappingDomain ("example.i2p"));
	assert (IsValidSocksMappingDomain ("Sub.Example.I2P"));
	assert (IsValidSocksMappingDomain ("a-b.c0.i2p"));
	for (const char * bad : { "", ".example.i2p", "example.i2p.", "example..i2p", "exa mple.i2p", "example.i2p\n",
			 "example/i2p", "example:80", "192.0.2.1", "123", "-bad.i2p", "bad-.i2p", "a..b" })
		assert (!IsValidSocksMappingDomain (bad));
	assert (!IsValidSocksMappingDomain (std::string (64, 'a') + ".i2p"));
	assert (!IsValidSocksMappingDomain (std::string (256, 'a')));

	SocksIpMapping mappings;
	assert (mappings.Empty ());
	assert (mappings.Add ("192.0.2.1", "first.i2p"));
	assert (mappings.Add ("198.51.100.7", "second.i2p"));
	assert (mappings.Size () == 2);
	assert (mappings.Lookup ("192.0.2.1") == "first.i2p");
	assert (mappings.Lookup ("198.51.100.7") == "second.i2p");
	assert (mappings.Lookup ("203.0.113.9").empty ());
	assert (mappings.Lookup ("192.0.02.1").empty ());

	// A duplicate key replaces the value without growing the table. An
	// invalid update leaves the previous entry intact.
	assert (mappings.Add ("192.0.2.1", "replacement.i2p"));
	assert (mappings.Size () == 2);
	assert (mappings.Lookup ("192.0.2.1") == "replacement.i2p");
	assert (!mappings.Add ("192.0.2.1", "bad domain"));
	assert (mappings.Lookup ("192.0.2.1") == "replacement.i2p");

	// Section option handling is case-insensitive on the prefix, ignores
	// unrelated options and rejects malformed matched values.
	bool matched = true;
	assert (mappings.AddOption ("unrelated", "value", matched));
	assert (!matched);
	assert (mappings.AddOption ("IPMapping.203.0.113.9", "third.i2p", matched));
	assert (matched && mappings.Lookup ("203.0.113.9") == "third.i2p");
	assert (!mappings.AddOption (std::string (SOCKS_IP_MAPPING_PREFIX) + "203.0.113.10", "bad domain", matched));
	assert (matched && mappings.Lookup ("203.0.113.10").empty ());
	assert (!mappings.AddOption ("ipmapping.", "example.i2p", matched));
	assert (matched);
	assert (SOCKS_IP_MAPPING_PREFIX == "ipmapping.");

	// The table is bounded; replacing an existing entry still succeeds
	// while full.
	SocksIpMapping bounded;
	for (std::size_t i = 0; i < SOCKS_IP_MAPPING_MAX_ENTRIES; ++i)
	{
		const std::string ip = "10." + std::to_string ((i >> 16) & 0xff) + "." + std::to_string ((i >> 8) & 0xff) + "."
			+ std::to_string (i & 0xff);
		assert (bounded.Add (ip, "host" + std::to_string (i) + ".i2p"));
	}
	assert (bounded.Size () == SOCKS_IP_MAPPING_MAX_ENTRIES);
	assert (!bounded.Add ("192.0.2.1", "overflow.i2p"));
	assert (bounded.Add ("10.0.0.0", "updated.i2p"));
	assert (bounded.Size () == SOCKS_IP_MAPPING_MAX_ENTRIES);
	assert (bounded.Lookup ("10.0.0.0") == "updated.i2p");

	mappings.Clear ();
	assert (mappings.Empty ());
	assert (mappings.Lookup ("203.0.113.9").empty ());
}

void TestSuccessReplies ()
{
	// CONNECT: 05 00 00 01 7F 00 00 01 00 01 (I2P Java
	// confirmConnection()).
	const auto connectReply = SOCKS5ConnectSuccessReply ();
	assert (connectReply.size () == 10);
	assert (connectReply[0] == 0x05);
	assert (connectReply[1] == 0x00); // succeeded
	assert (connectReply[2] == 0x00); // reserved
	assert (connectReply[3] == 0x01); // IPv4
	assert (connectReply[4] == 127 && connectReply[5] == 0 && connectReply[6] == 0 && connectReply[7] == 1);
	assert (connectReply[8] == 0x00 && connectReply[9] == SOCKS5_CONNECT_REPLY_PORT);
	assert (SOCKS5_CONNECT_REPLY_PORT == 1);
	// Java's Tor RESOLVE reply uses the same fixed BND.PORT=1 rather than
	// echoing the requested service port.
	assert (SOCKS5_RESOLVE_REPLY_PORT == 1);

	// UDP ASSOCIATE: the relay port is carried, the address is loopback.
	for (const std::uint16_t port : { static_cast<std::uint16_t> (0), static_cast<std::uint16_t> (1),
			 static_cast<std::uint16_t> (9050), static_cast<std::uint16_t> (65535) })
	{
		const auto reply = SOCKS5UdpAssociateReply (port);
		assert (reply.size () == 10);
		assert (reply[0] == 0x05 && reply[1] == 0x00 && reply[3] == 0x01);
		assert (reply[4] == 127 && reply[5] == 0 && reply[6] == 0 && reply[7] == 1);
		assert (reply[8] == static_cast<std::uint8_t> (port >> 8));
		assert (reply[9] == static_cast<std::uint8_t> (port & 0xff));
	}

	// Both replies must never carry the wildcard address.
	const auto address = boost::asio::ip::address_v4 (SOCKS5_REPLY_LOOPBACK_ADDRESS);
	assert (address.is_loopback ());
	assert (!address.is_unspecified ());
	assert (SOCKS5_REPLY_LOOPBACK_ADDRESS != 0);
	// 0.0.0.0 must be absent from the encoded replies.
	for (const auto & reply : { SOCKS5ConnectSuccessReply (), SOCKS5UdpAssociateReply (1234) })
		assert (!(reply[4] == 0 && reply[5] == 0 && reply[6] == 0 && reply[7] == 0));
}

std::vector<std::uint8_t> MakeDomainUDPHeader (std::string_view host, std::uint16_t port)
{
	assert (!host.empty () && host.size () <= 255);
	std::vector<std::uint8_t> header { 0, 0, 0, 3, static_cast<std::uint8_t> (host.size ()) };
	header.insert (header.end (), host.begin (), host.end ());
	header.push_back (static_cast<std::uint8_t> (port >> 8));
	header.push_back (static_cast<std::uint8_t> (port & 0xff));
	return header;
}

i2p::data::IdentHash MakeUDPIdentity (std::uint8_t seed)
{
	i2p::data::IdentHash identity;
	identity.Fill (seed);
	return identity;
}

void AppendUDPHeaderPort (std::vector<std::uint8_t> & header, std::uint16_t port)
{
	header.push_back (static_cast<std::uint8_t> (port >> 8));
	header.push_back (static_cast<std::uint8_t> (port & 0xff));
}

void TestSocksUDPRequestParser ()
{
	// IPv4 request with payload.
	std::vector<std::uint8_t> ipv4 { 0, 0, 0, 1, 127, 0, 0, 1, 0, 53, 'a', 'b' };
	SocksUDPRequest request;
	assert (ParseSocksUDPRequest (ipv4, request));
	assert (request.host == "127.0.0.1");
	assert (request.port == 53);
	assert (request.headerLength == 10);
	assert (std::equal (request.header.begin (), request.header.begin () + request.headerLength, ipv4.begin ()));
	assert (request.payload.size () == 2 && request.payload[0] == 'a' && request.payload[1] == 'b');

	// IPv6 request with an empty payload is complete.
	std::vector<std::uint8_t> ipv6 { 0, 0, 0, 4 };
	ipv6.resize (4 + 16, 0);
	ipv6.back () = 1;
	AppendUDPHeaderPort (ipv6, 5353);
	assert (ParseSocksUDPRequest (ipv6, request));
	assert (request.host == "::1");
	assert (request.port == 5353);
	assert (request.headerLength == 22 && request.payload.empty ());

	// Domain request.
	const auto domainHeader = MakeDomainUDPHeader ("example.i2p", 443);
	auto domain = domainHeader;
	domain.push_back ('x');
	assert (ParseSocksUDPRequest (domain, request));
	assert (request.host == "example.i2p");
	assert (request.port == 443);
	assert (request.headerLength == domainHeader.size ());
	assert (request.payload.size () == 1 && request.payload[0] == 'x');

	// Reserved byte and fragmentation are mandatory zero.
	for (std::size_t index : { std::size_t (0), std::size_t (1) })
	{
		auto malformed = ipv4;
		malformed[index] = 1;
		assert (!ParseSocksUDPRequest (malformed, request));
		assert (request.host.empty () && request.payload.empty ());
	}
	auto fragmented = ipv4;
	fragmented[2] = 1;
	assert (!ParseSocksUDPRequest (fragmented, request));
	auto unknownType = ipv4;
	unknownType[3] = 2;
	assert (!ParseSocksUDPRequest (unknownType, request));

	// Truncated headers and bad domain lengths.
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0 }, request));
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 1, 1, 2, 3, 4, 0 }, request));
	for (std::size_t length = 0; length < 22; ++length)
	{
		std::vector<std::uint8_t> truncated (ipv6.begin (), ipv6.begin () + length);
		assert (!ParseSocksUDPRequest (truncated, request));
	}
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 3 }, request));
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 3, 0 }, request));
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 3, 4, 'a', 'b' }, request));
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 3, 4, 'a', 'b', 'c', 0, 80 }, request));
	assert (!ParseSocksUDPRequest (std::vector<std::uint8_t> { 0, 0, 0, 3, 4, 'a', 'b', 'c', 'd', 0 }, request));

	// Embedded NUL/control/space bytes in a domain name are refused.
	for (const char * invalid : { "bad\0host.i2p", "bad host.i2p", "bad\nhost.i2p" })
	{
		const std::string name (invalid, invalid[3] == '\0' ? 12 : std::char_traits<char>::length (invalid));
		auto header = MakeDomainUDPHeader (name, 80);
		assert (!ParseSocksUDPRequest (header, request));
	}

	// Oversized datagrams are refused before header decoding.
	std::vector<std::uint8_t> oversized (SOCKS_UDP_MAX_PACKET_SIZE + 1, 0);
	oversized[3] = 1;
	oversized[8] = 0;
	oversized[9] = 80;
	assert (!ParseSocksUDPRequest (oversized, request));

	// Only .i2p per-datagram destinations with a valid port pass.
	assert (IsSocksUDPRequestTargetAllowed ("example.i2p", 80));
	assert (IsSocksUDPRequestTargetAllowed ("Sub.Example.I2P", 443));
	assert (!IsSocksUDPRequestTargetAllowed ("example.i2p", 0));
	assert (!IsSocksUDPRequestTargetAllowed ("example.com", 80));
	assert (!IsSocksUDPRequestTargetAllowed ("127.0.0.1", 80));
	assert (!IsSocksUDPRequestTargetAllowed ("10.0.0.1", 80));
	assert (!IsSocksUDPRequestTargetAllowed ("[::1]", 80));
	assert (!IsSocksUDPRequestTargetAllowed ("bad host.i2p", 80));

	// 0.0.0.0/:: ASSOCIATE targets are accepted bind hints.
	assert (IsSocksUDPAssociateTargetAllowed ("0.0.0.0"));
	assert (IsSocksUDPAssociateTargetAllowed ("::"));
	assert (IsSocksUDPAssociateTargetAllowed ("127.0.0.1"));
	assert (!IsSocksUDPAssociateTargetAllowed (""));
	assert (!IsSocksUDPAssociateTargetAllowed (std::string (256, 'a')));
	assert (!IsSocksUDPAssociateTargetAllowed ("bad\nhost"));
}

void TestSocksUDPAssociation ()
{
	using boost::asio::ip::make_address;
	using Endpoint = boost::asio::ip::udp::endpoint;
	using i2p::proxy::NextSocksUDPPort;
	using i2p::proxy::SocksUDPClient;
	const auto client = make_address ("192.0.2.3");
	const auto v6 = make_address ("2001:db8::4");
	SocksUDPClient dynamic (client, 0);
	assert (!dynamic.Bind (Endpoint (make_address ("192.0.2.4"), 32000)));
	assert (!dynamic.Accepts (Endpoint (client, 0)));
	assert (dynamic.Accepts (Endpoint (client, 32000)));
	assert (dynamic.Bind (Endpoint (client, 32001)));
	assert (!dynamic.Bind (Endpoint (client, 32000)));
	assert (dynamic.Accepts (Endpoint (client, 32001)));
	SocksUDPClient fixed (v6, 10001);
	assert (!fixed.Accepts (Endpoint (client, 10001)));
	assert (!fixed.Accepts (Endpoint (v6, 10002)));
	assert (fixed.Bind (Endpoint (v6, 10001)));

	std::array<uint8_t, 22> response { };
	assert (!SOCKS5UdpAssociateReply (Endpoint (client, 0), response));
	assert (!SOCKS5UdpAssociateReply (Endpoint (make_address ("::"), 1234), response));
	assert (!SOCKS5UdpAssociateReply (Endpoint (v6, 1234), std::span (response).first (21)));
	assert (SOCKS5UdpAssociateReply (Endpoint (client, 0x1234), response) == 10);
	assert (response[3] == 1 && response[4] == 192 && response[7] == 3 && response[8] == 0x12 && response[9] == 0x34);
	assert (SOCKS5UdpAssociateReply (Endpoint (v6, 0x4567), response) == 22);
	assert (response[3] == 4 && response[4] == 0x20 && response[19] == 4 && response[20] == 0x45 && response[21] == 0x67);
	assert (NextSocksUDPPort (65535, { 65535, 1024 }) == 1025);
	assert (NextSocksUDPPort (80, { }) == 1024);
	std::set<uint16_t> all;
	for (unsigned port = 1024; port <= 65535; ++port) all.insert (static_cast<uint16_t> (port));
	assert (!NextSocksUDPPort (65535, all));
}

void TestSocksUDPReplyWrapper ()
{
	const auto header = MakeDomainUDPHeader ("example.i2p", 53);
	const std::vector<std::uint8_t> payload { 1, 2, 3, 4 };
	std::vector<std::uint8_t> output { 0xff };
	assert (BuildSocksUDPReply (header, payload, output));
	assert (output.size () == header.size () + payload.size ());
	assert (std::equal (header.begin (), header.end (), output.begin ()));
	assert (std::equal (payload.begin (), payload.end (), output.begin () + header.size ()));

	// Empty payload still carries the header.
	assert (BuildSocksUDPReply (header, std::span<const std::uint8_t> (), output));
	assert (output.size () == header.size ());
	assert (std::equal (header.begin (), header.end (), output.begin ()));

	// Invalid headers and oversized results clear the output.
	std::vector<std::uint8_t> bad = header;
	bad[0] = 1;
	assert (!BuildSocksUDPReply (bad, payload, output));
	assert (output.empty ());
	bad = header;
	bad[2] = 1;
	assert (!BuildSocksUDPReply (bad, payload, output));
	bad = header;
	bad.push_back (0);
	assert (!BuildSocksUDPReply (bad, payload, output));
	assert (!BuildSocksUDPReply (std::span<const std::uint8_t> (), payload, output));
	std::vector<std::uint8_t> oversized (SOCKS_UDP_MAX_PACKET_SIZE, 1);
	assert (!BuildSocksUDPReply (header, oversized, output));
	assert (!BuildSocksUDPReply (std::vector<std::uint8_t> (SOCKS_UDP_HEADER_MAX_SIZE + 1, 0), payload, output));
}

void TestSocksUDPReplyMap ()
{
	SocksUDPReplyMap map;
	const auto first = MakeUDPIdentity (0x11), second = MakeUDPIdentity (0x22);
	const auto firstHeader = MakeDomainUDPHeader ("one.i2p", 53);
	const auto secondHeader = MakeDomainUDPHeader ("two.i2p", 1234);
	const boost::asio::ip::udp::endpoint client1 (boost::asio::ip::address_v4::loopback (), 40001);
	const boost::asio::ip::udp::endpoint client2 (boost::asio::ip::address_v4::loopback (), 40002);
	constexpr std::uint64_t NOW = 1'700'000'000'000;

	// Multiple destinations (and the same port on distinct identities).
	assert (map.Bind (first, 53, firstHeader, client1, NOW));
	assert (map.Bind (second, 53, secondHeader, client2, NOW + 10));
	assert (map.Bind (second, 1234, secondHeader, client2, NOW + 10));
	assert (map.Size () == 3);
	SocksUDPReplyMap::Entry entry;
	assert (map.Lookup (first, 53, entry, NOW));
	assert (entry.header == firstHeader && entry.client == client1);
	assert (entry.updatedMs == NOW);
	assert (map.Lookup (second, 53, entry, NOW));
	assert (entry.header == secondHeader && entry.client == client2);
	assert (map.Lookup (second, 1234, entry, NOW));
	assert (!map.Lookup (second, 54, entry, NOW));

	// Rebinding the same key updates the header and return endpoint.
	const auto updatedHeader = MakeDomainUDPHeader ("three.i2p", 53);
	assert (map.Bind (first, 53, updatedHeader, client2, NOW + 1));
	assert (map.Size () == 3);
	assert (map.Lookup (first, 53, entry, NOW + 1));
	assert (entry.header == updatedHeader && entry.client == client2);

	// Expiry is deterministic at the documented TTL.
	assert (map.Lookup (first, 53, entry, NOW + 1 + SOCKS_UDP_REPLY_MAPPING_TTL_MS - 1));
	assert (!map.Lookup (first, 53, entry, NOW + 1 + SOCKS_UDP_REPLY_MAPPING_TTL_MS));
	assert (map.Size () == 2);

	// Stop cleanup clears every mapping and leaves no stale endpoint.
	assert (map.Remove (second, 53));
	assert (!map.Remove (second, 53));
	map.Clear ();
	assert (map.Size () == 0);
	assert (!map.Lookup (second, 1234, entry, NOW));

	// Invalid header bytes are refused and do not allocate an entry.
	assert (!map.Bind (first, 53, std::span<const std::uint8_t> (), client1, NOW));
	assert (!map.Bind (first, 53, std::vector<std::uint8_t> { 1, 0, 0, 1, 0, 0, 0, 0, 0, 80 }, client1, NOW));
	assert (map.Size () == 0);

	// The map is bounded and evicts the oldest entry when full.
	for (std::size_t i = 0; i < SOCKS_UDP_MAX_REPLY_MAPPINGS + 8; ++i)
	{
		const auto identity = MakeUDPIdentity (static_cast<std::uint8_t> (i));
		const auto header = MakeDomainUDPHeader ("host" + std::to_string (i) + ".i2p", 53);
		assert (map.Bind (identity, 53, header, client1, NOW + i));
		assert (map.Size () <= SOCKS_UDP_MAX_REPLY_MAPPINGS);
	}
	assert (map.Size () == SOCKS_UDP_MAX_REPLY_MAPPINGS);
	const auto newest = MakeUDPIdentity (static_cast<std::uint8_t> (SOCKS_UDP_MAX_REPLY_MAPPINGS + 7));
	assert (map.Lookup (newest, 53, entry, NOW + SOCKS_UDP_MAX_REPLY_MAPPINGS + 7));
	assert (!map.Lookup (MakeUDPIdentity (0), 53, entry, NOW));
	map.Clear ();
	assert (map.Size () == 0);
}
}

int main ()
{
	TestFakeAddressSpace ();
	TestInsertAndLookup ();
	TestExpiry ();
	TestBoundAndEviction ();
	TestIpMapping ();
	TestSuccessReplies ();
	TestSocksUDPRequestParser ();
	TestSocksUDPAssociation ();
	TestSocksUDPReplyWrapper ();
	TestSocksUDPReplyMap ();
	return 0;
}
