/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAdapter.
 *
 * Builds bounded router/destination facts from live daemon snapshots
 * and forwards opt-in hash bans to the memory-only Blocklist table.
 *
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <boost/asio/ip/address.hpp>

#include "Blocklist.h"
#include "ClientContext.h"
#include "Config.h"
#include "Destination.h"
#include "IdentMetrics.h"
#include "Log.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "Timestamp.h"
#include "version.h"
#include "SybilAdapter.h"

namespace i2p
{
namespace daemon
{
	namespace
	{
		constexpr uint64_t MILLISECONDS_PER_HOUR = 60ULL * 60 * 1000;
		// Automatic exact-address bans are bounded per router and across
		// the whole report before the stricter Blocklist family caps.
		constexpr size_t SYBIL_MAX_BLOCKED_ADDRESSES_PER_ROUTER = 8;
		constexpr size_t SYBIL_MAX_BLOCKED_ADDRESSES_COLLECTED
			= i2p::data::SYBIL_MAX_REPORT_ENTRIES * SYBIL_MAX_BLOCKED_ADDRESSES_PER_ROUTER;

		boost::asio::ip::address NormalizeSybilAddress (const boost::asio::ip::address & address)
		{
			if (!address.is_v6 ()) return address;
			const auto v6 = address.to_v6 ();
			if (!v6.is_v4_mapped ()) return address;
			const auto bytes = v6.to_bytes ();
			const boost::asio::ip::address_v4::bytes_type v4 { bytes[12], bytes[13], bytes[14], bytes[15] };
			return boost::asio::ip::address_v4 (v4);
		}

		bool ContainsAddress (const std::vector<boost::asio::ip::address> & addresses,
			const boost::asio::ip::address & candidate)
		{
			return std::ranges::find (addresses, candidate) != addresses.end ();
		}

		i2p::data::SybilVersion ParseVersionText (std::string_view text)
		{
			i2p::data::SybilVersion result;
			uint32_t values[3] = { 0, 0, 0 };
			size_t part = 0;
			size_t offset = 0;
			while (offset <= text.size () && part < 3)
			{
				const auto dot = text.find ('.', offset);
				const auto token = text.substr (offset, dot == std::string_view::npos ? std::string_view::npos : dot - offset);
				if (token.empty ()) return result;
				uint32_t value = 0;
				for (const char ch : token)
				{
					if (ch < '0' || ch > '9') return result;
					if (value > 1000) return result;
					value = value * 10 + static_cast<uint32_t> (ch - '0');
				}
				values[part++] = value;
				if (dot == std::string_view::npos) break;
				offset = dot + 1;
			}
			if (part == 3) result = { values[0], values[1], values[2] };
			return result;
		}

		i2p::data::SybilFamilyStatus MapFamilyStatus (i2p::data::FamilyVerificationStatus status)
		{
			switch (status)
			{
				case i2p::data::FamilyVerificationStatus::NoFamily: return i2p::data::SybilFamilyStatus::NoFamily;
				case i2p::data::FamilyVerificationStatus::NoSignature: return i2p::data::SybilFamilyStatus::NoSignature;
				case i2p::data::FamilyVerificationStatus::UnknownFamily: return i2p::data::SybilFamilyStatus::UnknownFamily;
				case i2p::data::FamilyVerificationStatus::VerifiedKnownKey: return i2p::data::SybilFamilyStatus::VerifiedKnownKey;
				case i2p::data::FamilyVerificationStatus::BadSignature: return i2p::data::SybilFamilyStatus::BadSignature;
				case i2p::data::FamilyVerificationStatus::UnsupportedKey: return i2p::data::SybilFamilyStatus::UnsupportedKey;
			}
			return i2p::data::SybilFamilyStatus::UnknownFamily;
		}

		void ExtractAddresses (const i2p::data::RouterInfo & router,
			std::optional<std::array<uint8_t, 4>> & ipv4,
			std::optional<std::array<uint8_t, 16>> & ipv6)
		{
			auto addresses = router.GetAddresses ();
			if (!addresses) return;
			for (const auto & address : *addresses)
			{
				if (!address || address->host.is_unspecified ()) continue;
				if (!ipv4 && address->host.is_v4 ())
				{
					const auto bytes = address->host.to_v4 ().to_bytes ();
					ipv4 = std::array<uint8_t, 4> { bytes[0], bytes[1], bytes[2], bytes[3] };
				}
				else if (!ipv6 && address->host.is_v6 ())
				{
					const auto bytes = address->host.to_v6 ().to_bytes ();
					std::array<uint8_t, 16> value {};
					std::copy (bytes.begin (), bytes.end (), value.begin ());
					ipv6 = value;
				}
				if (ipv4 && ipv6) break;
			}
		}

		i2p::data::SybilVersion LocalVersion ()
		{
			i2p::data::SybilVersion version;
			version.major = I2P_VERSION_MAJOR;
			version.minor = I2P_VERSION_MINOR;
			version.micro = I2P_VERSION_MICRO;
			return version;
		}
	}

	SybilServiceConfig LoadSybilServiceConfig ()
	{
		SybilServiceConfig config;
		uint32_t frequencyHours = 24;
		uint32_t blockHours = 168;
		i2p::config::GetOption ("sybil.frequencyhours", frequencyHours);
		i2p::config::GetOption ("sybil.threshold", config.threshold);
		i2p::config::GetOption ("sybil.analyzeall", config.includeAll);
		i2p::config::GetOption ("sybil.enableblocking", config.enableBlocking);
		i2p::config::GetOption ("sybil.blockhours", blockHours);
		config.intervalMs = SybilService::ClampIntervalMs (
			static_cast<uint64_t> (frequencyHours) * MILLISECONDS_PER_HOUR);
		config.enabled = config.intervalMs != 0;
		config.blockMs = SybilService::ClampBlockMs (
			static_cast<uint64_t> (blockHours) * MILLISECONDS_PER_HOUR);
		config.minUptimeMs = 75ULL * 60 * 1000;
		config.initialDelayMs = 15ULL * 1000;
		return config;
	}

	std::optional<i2p::data::SybilReport> RunSybilAnalysis (bool includeAll,
		const SybilServiceConfig & config, uint64_t nowMs)
	{
		auto selfInfo = i2p::context.GetRouterInfoSnapshot ();
		if (!selfInfo) return std::nullopt;
		const auto selfHash = selfInfo->GetIdentHash ();

		i2p::data::SybilAnalysisRequest request;
		request.includeAll = includeAll;
		request.threshold = config.threshold;
		request.selfHash = selfHash;
		request.ourFamilyName = i2p::context.GetFamily ();
		request.ourVersion = LocalVersion ();
		request.generatedAt = nowMs;
		request.localRoutingKeyToday = i2p::data::CreateRoutingKey (selfHash, false);
		request.localRoutingKeyTomorrow = i2p::data::CreateRoutingKey (selfHash, true);
		ExtractAddresses (*selfInfo, request.localIpv4, request.localIpv6);

		const auto destinations = i2p::client::context.GetDestinationsList ();
		for (const auto & [hash, destination] : destinations)
		{
			if (request.localDestinations.size () >= i2p::data::SYBIL_MAX_LOCAL_DESTINATIONS) break;
			if (!destination) continue;
			i2p::data::SybilLocalDestination item;
			item.hash = hash;
			item.routingKeyToday = i2p::data::CreateRoutingKey (hash, false);
			item.routingKeyTomorrow = i2p::data::CreateRoutingKey (hash, true);
			request.localDestinations.push_back (std::move (item));
		}

		const auto routers = i2p::data::netdb.GetRouterInfosSnapshot (i2p::data::SYBIL_MAX_ROUTERS + 1);
		std::vector<i2p::data::SybilRouterFacts> facts;
		facts.reserve (std::min (routers.size (), i2p::data::SYBIL_MAX_ROUTERS));
		for (const auto & router : routers)
		{
			if (!router) continue;
			if (facts.size () >= i2p::data::SYBIL_MAX_ROUTERS) break;
			i2p::data::SybilRouterFacts item;
			item.hash = router->GetIdentHash ();
			item.isFloodfill = router->IsFloodfill ();
			item.hasReachableCapability = (router->GetCaps () & i2p::data::RouterInfo::eReachable) != 0;
			item.version = ParseVersionText (router->GetVersionString ());
			item.family.status = MapFamilyStatus (router->GetFamilyStatus ());
			item.family.name = router->GetFamilyName ();
			item.runtimeBanned = i2p::data::IsRuntimeRouterBanned (item.hash);
			ExtractAddresses (*router, item.ipv4, item.ipv6);
			// Non-creating, lock-only observation of resident profile
			// state. Absence is normal and never loads or creates a
			// profile from the analyzer path.
			if (auto profile = i2p::data::GetRouterProfileIfExists (item.hash))
			{
				const auto snapshot = profile->Snapshot (nowMs);
				item.firstHeardAtMs = snapshot.firstHeardAtMs;
				item.lookupFailures = snapshot.lookupFailures;
				item.lookupEvents = snapshot.lookupEvents;
			}
			facts.push_back (std::move (item));
		}
		return i2p::data::AnalyzeSybil (request, facts);
	}

	std::optional<i2p::data::SybilReport> RunSybilAnalysis (bool includeAll,
		const SybilServiceConfig & config)
	{
		return RunSybilAnalysis (includeAll, config,
			static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ()));
	}

	size_t ApplySybilBlocking (const i2p::data::SybilReport & report,
		uint64_t nowMs, uint64_t blockMs)
	{
		if (!report.threshold || report.entries.empty ()) return 0;
		const uint64_t now = nowMs ? nowMs : static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ());
		const uint64_t block = std::max<uint64_t> (blockMs, 1000);
		const uint64_t expiresAt = now > std::numeric_limits<uint64_t>::max () - block
			? std::numeric_limits<uint64_t>::max ()
			: now + block;

		std::unordered_set<i2p::data::IdentHash> wanted;
		for (const auto & entry : report.entries)
			if (entry.points >= report.threshold) wanted.insert (entry.hash);
		if (wanted.empty ()) return 0;

		// Own published addresses are never candidates. Snapshot is
		// thread-safe and returns owned copies; no router lock is held
		// while addresses are classified.
		std::vector<boost::asio::ip::address> ownAddresses;
		if (auto selfInfo = i2p::context.GetRouterInfoSnapshot ())
		{
			if (auto addresses = selfInfo->GetAddresses ())
			{
				for (const auto & address : *addresses)
				{
					if (!address || address->host.is_unspecified ()) continue;
					const auto normalized = NormalizeSybilAddress (address->host);
					if (!ContainsAddress (ownAddresses, normalized)) ownAddresses.push_back (normalized);
				}
			}
		}

		// Collect unique published literal addresses from the bounded
		// router snapshot. Only exact addresses eligible for automatic
		// blocking are retained; hostnames never resolve and reserved,
		// local, multicast, loopback and own addresses are skipped.
		std::vector<boost::asio::ip::address> addresses;
		const auto routers = i2p::data::netdb.GetRouterInfosSnapshot (i2p::data::SYBIL_MAX_ROUTERS);
		for (const auto & router : routers)
		{
			if (!router || !wanted.contains (router->GetIdentHash ())) continue;
			auto routerAddresses = router->GetAddresses ();
			if (!routerAddresses) continue;
			size_t perRouter = 0;
			for (const auto & address : *routerAddresses)
			{
				if (perRouter >= SYBIL_MAX_BLOCKED_ADDRESSES_PER_ROUTER) break;
				if (addresses.size () >= SYBIL_MAX_BLOCKED_ADDRESSES_COLLECTED) break;
				if (!address || !address->published || address->host.is_unspecified ()) continue;
				if (!i2p::data::IsSybilAddressBanEligible (address->host)) continue;
				const auto normalized = NormalizeSybilAddress (address->host);
				if (ContainsAddress (ownAddresses, normalized)) continue;
				if (!ContainsAddress (addresses, normalized)) addresses.push_back (normalized);
				++perRouter;
			}
			if (addresses.size () >= SYBIL_MAX_BLOCKED_ADDRESSES_COLLECTED) break;
		}

		size_t hashApplied = 0;
		for (const auto & entry : report.entries)
		{
			if (entry.points < report.threshold) continue;
			if (i2p::data::AddSybilRouterBan (entry.hash, expiresAt)) ++hashApplied;
		}
		size_t addressApplied = 0;
		const std::span<const boost::asio::ip::address> ownSpan (ownAddresses);
		for (const auto & address : addresses)
		{
			if (i2p::data::AddSybilAddressBan (address, expiresAt, ownSpan)) ++addressApplied;
		}
		// Report aggregate counts only: never log address operands,
		// router hashes or RouterInfo contents.
		if (hashApplied || addressApplied)
			LogPrint (eLogWarning, "Sybil: Applied ", hashApplied, " timed hash ban(s), ",
				addressApplied, " timed address ban(s)");
		return hashApplied + addressApplied;
	}
}
}
