/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: blocklist enforcement regression.
 *
 * Exercises immutable snapshot matching for IPv4/IPv6/router hashes,
 * the bounded runtime-ban set, timed Sybil hash and exact-address
 * bans, IsBlockedAddress(), IsRouterBanned() integration and
 * transactional replacement of the startup list.
 *
 */

#include <array>
#include <cassert>
#include <atomic>
#include <chrono>
#include <limits>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio/ip/address.hpp>
#include <boost/program_options/variables_map.hpp>

#include "Blocklist.h"
#include "Config.h"
#include "FS.h"
#include "Profiling.h"

using namespace i2p::data;

namespace
{
std::shared_ptr<const OperatorBlocklistSnapshot> BuildSnapshot (IdentHash & routerHash)
{
	routerHash.Fill (0x77);
	OperatorBlocklistBuilder builder;
	assert (builder.AddLine ("10.0.0.0/8"));
	assert (builder.AddLine ("192.168.1.5"));
	assert (builder.AddLine ("203.0.113.0-203.0.113.15"));
	assert (builder.AddLine ("2001;db8;;1"));
	assert (builder.AddLine (routerHash.ToBase64 ()));
	assert (builder.AddLine ("example.com")); // documented skip
	assert (builder.GetSkippedHostnames () == 1);
	return builder.Build ();
}

IdentHash MakeHash (uint32_t value)
{
	IdentHash hash;
	hash.Fill (0);
	auto * bytes = hash ();
	bytes[0] = static_cast<uint8_t> (value & 0xFF);
	bytes[1] = static_cast<uint8_t> ((value >> 8) & 0xFF);
	bytes[2] = static_cast<uint8_t> ((value >> 16) & 0xFF);
	bytes[3] = static_cast<uint8_t> ((value >> 24) & 0xFF);
	return hash;
}

void TestSnapshotAddresses ()
{
	IdentHash routerHash;
	auto snapshot = BuildSnapshot (routerHash);
	assert (snapshot->GetNumIPv4Ranges () == 3);
	assert (snapshot->GetNumIPv6Addresses () == 1);
	assert (snapshot->GetNumRouterHashes () == 1);

	auto address = [] (const char * value) { return boost::asio::ip::make_address (value); };

	assert (snapshot->IsAddressBlocked (address ("10.0.0.1")));
	assert (snapshot->IsAddressBlocked (address ("10.255.255.255")));
	assert (!snapshot->IsAddressBlocked (address ("9.255.255.255")));
	assert (!snapshot->IsAddressBlocked (address ("11.0.0.0")));

	assert (snapshot->IsAddressBlocked (address ("192.168.1.5")));
	assert (!snapshot->IsAddressBlocked (address ("192.168.1.6")));

	assert (snapshot->IsAddressBlocked (address ("203.0.113.7")));
	assert (!snapshot->IsAddressBlocked (address ("203.0.113.16")));

	assert (snapshot->IsAddressBlocked (address ("2001:db8::1")));
	assert (!snapshot->IsAddressBlocked (address ("2001:db8::2")));
	// An IPv4-mapped IPv6 peer must not bypass an IPv4 range.
	assert (snapshot->IsAddressBlocked (address ("::ffff:10.1.2.3")));

	assert (snapshot->ContainsRouter (routerHash));
	IdentHash other;
	other.Fill (0x11);
	assert (!snapshot->ContainsRouter (other));

	// Empty snapshots block nothing.
	OperatorBlocklistBuilder emptyBuilder;
	auto empty = emptyBuilder.Build ();
	assert (!empty->IsAddressBlocked (address ("10.0.0.1")));
	assert (empty->GetNumIPv4Ranges () == 0);
	assert (empty->GetNumRouterHashes () == 0);
}

void TestRuntimeBans ()
{
	// The test process owns this global state; leave it empty afterwards.
	assert (GetRuntimeRouterBanCount () == 0);
	const auto first = MakeHash (1);
	const auto second = MakeHash (2);
	const auto third = MakeHash (3);

	assert (AddRuntimeRouterBan (first));
	assert (AddRuntimeRouterBan (first)); // idempotent
	assert (AddRuntimeRouterBan (second));
	assert (AddRuntimeRouterBan (third));
	assert (GetRuntimeRouterBanCount () == 3);
	assert (IsRuntimeRouterBanned (first));
	assert (i2p::data::IsRouterBanned (first)); // Profiling integration

	std::vector<IdentHash> out;
	assert (GetRuntimeRouterBans (out, 2) == 2);
	assert (out.size () == 2);
	assert (GetRuntimeRouterBans (out, 10) == 3);
	assert (out.size () == 3);

	assert (RemoveRuntimeRouterBan (second));
	assert (!RemoveRuntimeRouterBan (second));
	assert (GetRuntimeRouterBanCount () == 2);
	assert (!IsRuntimeRouterBanned (second));
	assert (!i2p::data::IsRouterBanned (second)); // empty profile map, no ban

	assert (RemoveRuntimeRouterBan (first));
	assert (RemoveRuntimeRouterBan (third));
	assert (GetRuntimeRouterBanCount () == 0);
	assert (!i2p::data::IsRouterBanned (first));
}

void TestSybilBans ()
{
	assert (GetSybilRouterBanCount () == 0);
	const auto now = static_cast<uint64_t> (
		std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::system_clock::now ().time_since_epoch ())
			.count ());
	const auto first = MakeHash (0x101);
	const auto second = MakeHash (0x102);
	assert (!AddSybilRouterBan (first, now - 1));
	assert (AddSybilRouterBan (first, now + 60000));
	assert (AddSybilRouterBan (first, now + 60000)); // idempotent refresh
	assert (AddSybilRouterBan (second, now + 60000));
	assert (GetSybilRouterBanCount () == 2);
	assert (IsSybilRouterBanned (first));
	assert (IsRuntimeRouterBanned (first));
	assert (i2p::data::IsRouterBanned (first));
	assert (RemoveSybilRouterBan (second));
	assert (!RemoveSybilRouterBan (second));
	assert (!IsRuntimeRouterBanned (second));
	assert (ClearSybilRouterBans () == 1);
	assert (GetSybilRouterBanCount () == 0);
	assert (!IsRuntimeRouterBanned (first));
}

uint64_t NowMilliseconds ()
{
	return static_cast<uint64_t> (
		std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::system_clock::now ().time_since_epoch ())
			.count ());
}

void TestSybilAddressBans ()
{
	assert (ClearSybilAddressBans () == 0);
	assert (GetSybilAddressBanCount () == 0);
	auto address = [] (const char * value) { return boost::asio::ip::make_address (value); };
	const auto now = NowMilliseconds ();

	// Reserved, local, multicast and unspecified addresses are refused;
	// no DNS/hostname or subnet syntax exists in this API.
	const char * rejected[] = {
		"0.0.0.0",
		"127.0.0.1",
		"10.0.0.1",
		"169.254.1.1",
		"172.16.0.1",
		"192.168.1.1",
		"192.0.2.1",
		"224.0.0.1",
		"240.0.0.1",
		"255.255.255.255",
		"::",
		"::1",
		"fc00::1",
		"fe80::1",
		"ff02::1",
		"2001:db8::1",
		"::ffff:192.168.1.1",
	};
	for (const char * value : rejected)
	{
		assert (!IsSybilAddressBanEligible (address (value)));
		assert (!AddSybilAddressBan (address (value), now + 60000));
	}
	assert (GetSybilAddressBanCount () == 0);

	// The caller's own addresses are rejected after IPv4-mapped
	// normalization.
	const std::array<boost::asio::ip::address, 2> own { address ("8.8.8.8"), address ("2606:4700:4700::1111") };
	assert (!AddSybilAddressBan (address ("8.8.8.8"), now + 60000, own));
	assert (!AddSybilAddressBan (address ("::ffff:8.8.8.8"), now + 60000, own));
	assert (!AddSybilAddressBan (address ("2606:4700:4700::1111"), now + 60000, own));
	assert (AddSybilAddressBan (address ("1.1.1.1"), now + 60000, own));
	assert (ClearSybilAddressBans () == 1);

	// Timed add, refresh, max-expiry precedence, IPv4-mapped
	// normalization, removal, clear and combined predicate.
	const auto first = address ("8.8.8.8");
	const auto second = address ("8.8.4.4");
	assert (!AddSybilAddressBan (first, now - 1));
	assert (AddSybilAddressBan (first, now + 60000));
	assert (AddSybilAddressBan (first, now + 30000)); // max expiry wins
	assert (AddSybilAddressBan (second, now + 60000));
	const auto mapped = address ("::ffff:8.8.4.4");
	assert (IsSybilAddressBanned (first));
	assert (IsSybilAddressBanned (second));
	assert (IsSybilAddressBanned (mapped));
	assert (IsBlockedAddress (first));
	assert (!IsOperatorBlockedAddress (first));
	assert (GetSybilAddressBanCount () == 2);
	assert (AddSybilAddressBan (address ("::ffff:9.9.9.9"), now + 60000));
	assert (IsSybilAddressBanned (address ("9.9.9.9")));
	assert (GetSybilAddressBanCount () == 3);
	assert (RemoveSybilAddressBan (mapped));
	assert (!RemoveSybilAddressBan (mapped));
	assert (!IsSybilAddressBanned (second));
	assert (ClearSybilAddressBans () == 2);
	assert (GetSybilAddressBanCount () == 0);
	assert (!IsBlockedAddress (first));

	// Expiry is lazy and a shorter refresh cannot shorten a ban.
	assert (AddSybilAddressBan (first, NowMilliseconds () + 200));
	assert (AddSybilAddressBan (address ("1.0.0.1"), NowMilliseconds () + 10000));
	assert (AddSybilAddressBan (address ("1.0.0.1"), NowMilliseconds () + 300));
	std::this_thread::sleep_for (std::chrono::milliseconds (500));
	assert (!IsSybilAddressBanned (first));
	assert (IsSybilAddressBanned (address ("1.0.0.1")));
	assert (ClearSybilAddressBans () == 1);

	// Family caps refuse new entries without evicting unexpired bans.
	for (size_t i = 0; i < OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS; ++i)
		assert (AddSybilAddressBan (
			boost::asio::ip::address_v4 (static_cast<uint32_t> (0x0B000001u + i)), NowMilliseconds () + 600000));
	assert (GetSybilAddressBanCount () == OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS);
	const auto overflowV4 = boost::asio::ip::address_v4 (0x0C000001u);
	assert (!AddSybilAddressBan (overflowV4, NowMilliseconds () + 600000));
	assert (!IsSybilAddressBanned (overflowV4));
	assert (GetSybilAddressBanCount () == OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS);
	const auto firstV4 = boost::asio::ip::address_v4 (0x0B000001u);
	assert (IsSybilAddressBanned (firstV4));
	assert (AddSybilAddressBan (firstV4, NowMilliseconds () + 1200000)); // refresh at cap
	assert (ClearSybilAddressBans () == OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS);

	auto v6 = [] (uint32_t suffix)
	{
		std::array<uint8_t, 16> bytes { 0x26, 0x06, 0x47, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		bytes[12] = static_cast<uint8_t> ((suffix >> 24) & 0xFF);
		bytes[13] = static_cast<uint8_t> ((suffix >> 16) & 0xFF);
		bytes[14] = static_cast<uint8_t> ((suffix >> 8) & 0xFF);
		bytes[15] = static_cast<uint8_t> (suffix & 0xFF);
		return boost::asio::ip::address_v6 (bytes);
	};
	for (size_t i = 0; i < OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS; ++i)
		assert (AddSybilAddressBan (v6 (static_cast<uint32_t> (i + 1)), NowMilliseconds () + 600000));
	assert (GetSybilAddressBanCount () == OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS);
	const auto overflowV6 = v6 (0x1000);
	assert (!AddSybilAddressBan (overflowV6, NowMilliseconds () + 600000));
	assert (!IsSybilAddressBanned (overflowV6));
	assert (IsSybilAddressBanned (v6 (1)));
	assert (ClearSybilAddressBans () == OPERATOR_BLOCKLIST_MAX_SYBIL_IPV6_BANS);
	assert (GetSybilAddressBanCount () == 0);
}

void TestRuntimeBanCap ()
{
	assert (GetRuntimeRouterBanCount () == 0);
	for (size_t i = 0; i < OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS; ++i)
		assert (AddRuntimeRouterBan (MakeHash (static_cast<uint32_t> (i))));
	assert (GetRuntimeRouterBanCount () == OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS);

	// The set refuses rather than evicting an existing administrative ban.
	const auto overflow = MakeHash (0x00FFFFFFu);
	assert (!AddRuntimeRouterBan (overflow));
	assert (!IsRuntimeRouterBanned (overflow));
	assert (GetRuntimeRouterBanCount () == OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS);

	for (size_t i = 0; i < OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS; ++i)
		assert (RemoveRuntimeRouterBan (MakeHash (static_cast<uint32_t> (i))));
	assert (GetRuntimeRouterBanCount () == 0);
}

void TestUnloadedStats ()
{
	// LoadOperatorBlocklist() is not called here, so no file was read and
	// the published table is absent.
	auto stats = GetOperatorBlocklistStats ();
	assert (!stats.loaded);
	assert (stats.ipv4Ranges == 0);
	assert (stats.ipv6Addresses == 0);
	assert (stats.routerHashes == 0);
}

void TestReload ()
{
	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path ()
		/ ("openi2pd-reload-" + std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	assert (fs::create_directory (dir));
	const auto list = dir / "operators.txt";
	const auto alternative = dir / "elsewhere.txt";
	auto configure = [] (const fs::path & file)
	{
		i2p::config::m_Options.insert_or_assign (
			"blocklist.file", boost::program_options::variable_value (file.string (), false));
	};
	configure (list);
	assert (!ReloadOperatorBlocklist ());
	assert (!LoadOperatorBlocklist ());
	assert (GetOperatorBlocklistStats ().enabled);
	const auto banned = MakeHash (5);
	const auto first = banned.ToBase64 () + "\n10.0.0.1\n";
	const std::string second = "192.0.2.1\n192.0.2.3\n";
	assert (i2p::fs::AtomicWrite (alternative.string (), second));
	configure (alternative);
	auto replace = [&] (const std::string & text)
	{
		assert (i2p::fs::AtomicWrite (list.string (), text));
		return ReloadOperatorBlocklist ();
	};
	assert (replace (first));
	assert (IsRouterBanned (banned));
	auto snapshot = GetOperatorBlocklistSnapshot ();
	assert (snapshot && snapshot->ContainsRouter (banned));
	const auto combined = boost::asio::ip::make_address ("9.9.9.9");
	assert (!IsBlockedAddress (combined));
	assert (!IsOperatorBlockedAddress (combined));
	assert (AddSybilAddressBan (combined, NowMilliseconds () + 60000));
	assert (IsBlockedAddress (combined));
	assert (!IsOperatorBlockedAddress (combined));
	assert (IsBlockedAddress (boost::asio::ip::make_address ("10.0.0.1")));
	assert (ClearSybilAddressBans () == 1);
	assert (!IsBlockedAddress (combined));
	assert (!replace (""));
	assert (!replace ("# ignored\n"));
	assert (!replace ("example.com\n"));
	assert (!replace ("192.0.2.1"));
	assert (!replace (second + "192.0.2.999\n"));
	assert (!replace (second + std::string (1, '\0') + "\n"));
	assert (!replace (second + std::string (OPERATOR_BLOCKLIST_MAX_LINE_LENGTH + 1, '#') + "\n"));
	fs::resize_file (list, OPERATOR_BLOCKLIST_MAX_FILE_SIZE + 1);
	assert (!ReloadOperatorBlocklist ());
	assert (fs::remove (list));
	assert (!ReloadOperatorBlocklist ());
#ifndef _WIN32
	fs::create_symlink (alternative, list);
	assert (!ReloadOperatorBlocklist ());
	assert (fs::remove (list));
	fs::create_hard_link (alternative, list);
	assert (!ReloadOperatorBlocklist ());
	assert (fs::remove (list));
#endif
	assert (GetOperatorBlocklistSnapshot () == snapshot);
	std::promise<void> retained;
	auto ready = retained.get_future ();
	std::atomic<bool> done { false };
	std::jthread reader (
		[&]
		{
			const auto old = GetOperatorBlocklistSnapshot ();
			assert (old == snapshot);
			retained.set_value ();
			while (!done.load ())
			{
				const auto stats = GetOperatorBlocklistStats ();
				assert (stats.loaded && stats.enabled);
				assert ((stats.ipv4Ranges == 1 && stats.routerHashes == 1)
					|| (stats.ipv4Ranges == 2 && !stats.routerHashes));
				std::this_thread::yield ();
			}
			assert (old->ContainsRouter (banned));
		});
	assert (ready.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	assert (replace (second));
	done.store (true);
	reader.join ();
	assert (!IsRouterBanned (banned));
	assert (GetOperatorBlocklistStats ().ipv4Ranges == 2);
	StopOperatorBlocklist ();
	assert (!GetOperatorBlocklistStats ().enabled);
	assert (!replace (first));
	i2p::config::m_Options.insert_or_assign ("blocklist.enable", boost::program_options::variable_value (false, false));
	assert (LoadOperatorBlocklist ());
	assert (!ReloadOperatorBlocklist ());
	assert (!GetOperatorBlocklistSnapshot ());
	StopOperatorBlocklist ();
	fs::remove_all (dir);
}
} // namespace

int main ()
{
	// Snapshot membership is pure; runtime bans and the Profiling
	// predicate
	// need no router context, configuration or profile files.
	TestSnapshotAddresses ();
	TestRuntimeBans ();
	TestRuntimeBanCap ();
	TestSybilBans ();
	TestSybilAddressBans ();
	TestUnloadedStats ();
	TestReload ();
	return 0;
}
