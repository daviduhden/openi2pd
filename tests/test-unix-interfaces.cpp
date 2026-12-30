/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercise the Unix interface inventory and MTU lookup without
 * sending traffic or reporting local interface names and addresses.
 */

#include "Modern.h"
#include "util.h"
#include "capability-skip.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <sys/types.h>
#include <sys/socket.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>

namespace
{
int Fail (const char * reason)
{
	std::fprintf (stderr, "test-unix-interfaces: %s failed\n", reason);
	return 1;
}

bool CheckLoopback (const ifaddrs & entry, bool ipv6)
{
	using namespace i2p::util::net;
	// Each lookup owns a new list. Compare against the independent
	// snapshot after that list has already been released.
	for (int attempt = 0; attempt < 4; ++attempt)
	{
		const auto address = GetInterfaceAddress (entry.ifa_name, ipv6);
		if (address.is_v6 () != ipv6) return false;
		if (ipv6)
		{
			const auto * native = reinterpret_cast<const sockaddr_in6 *> (entry.ifa_addr);
			const auto bytes = address.to_v6 ().to_bytes ();
			if (std::memcmp (bytes.data (), &native->sin6_addr, bytes.size ())) return false;
		}
		else
		{
			const auto * native = reinterpret_cast<const sockaddr_in *> (entry.ifa_addr);
			const auto bytes = address.to_v4 ().to_bytes ();
			if (std::memcmp (bytes.data (), &native->sin_addr, bytes.size ())) return false;
		}
		// IsLocalAddress uses a zero fallback, so an unavailable MTU
		// cannot pass just because GetMTU returns a positive default.
		if (!IsLocalAddress (address) || GetMTU (address) <= 0) return false;
	}
	return true;
}
}

int main ()
try
{
	const std::string missing (IFNAMSIZ, 'x');
	const auto fallback4 = i2p::util::net::GetInterfaceAddress (missing, false);
	const auto fallback6 = i2p::util::net::GetInterfaceAddress (missing, true);
	if (!fallback4.is_v4 () || fallback4.to_v4 () != boost::asio::ip::address_v4::loopback ()
		|| !fallback6.is_v6 () || fallback6.to_v6 () != boost::asio::ip::address_v6::loopback ())
		return Fail ("missing interface fallback");

	ifaddrs * entries = nullptr;
	if (::getifaddrs (&entries) != 0) return Fail ("interface inventory");
	auto release = i2p::modern::ScopeExit ([entries] { if (entries) ::freeifaddrs (entries); });
	bool checked4 = false, checked6 = false;
	for (auto * entry = entries; entry; entry = entry->ifa_next)
	{
		if (!entry->ifa_name || !entry->ifa_addr || !(entry->ifa_flags & IFF_LOOPBACK)
			|| !(entry->ifa_flags & IFF_UP))
			continue;
		// Use the first address of each available family. In particular
		// a host with IPv6 disabled can still exercise its IPv4 path.
		const auto family = entry->ifa_addr->sa_family;
		if (family != AF_INET && family != AF_INET6) continue;
		bool & checked = family == AF_INET6 ? checked6 : checked4;
		if (checked) continue;
		if (!CheckLoopback (*entry, family == AF_INET6)) return Fail ("loopback lookup");
		checked = true;
	}
	if (!checked4 && !checked6) return i2p::test::SkipCapability ("no active loopback address");
	return 0;
}
catch (...)
{
	return Fail ("interface fixture");
}
