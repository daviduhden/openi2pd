/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAdapter.
 *
 * Builds bounded router/destination facts from live daemon snapshots,
 * applies opt-in hash/address bans to the memory-only Blocklist tables
 * and persists reports/blocklist updates through the installed artifact
 * and private-input capabilities. No DNS or direct fallback exists.
 *
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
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
#include "PersistentStorage.h"
#include "PrivateInput.h"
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
		constexpr uint32_t MAX_RETENTION_HOURS = 8760;
		// Automatic exact-address bans are bounded per router and across
		// the whole report before the stricter Blocklist family caps.
		constexpr size_t SYBIL_MAX_BLOCKED_ADDRESSES_PER_ROUTER = 8;
		constexpr size_t SYBIL_MAX_BLOCKED_ADDRESSES_COLLECTED
			= i2p::data::SYBIL_MAX_REPORT_ENTRIES * SYBIL_MAX_BLOCKED_ADDRESSES_PER_ROUTER;

		uint64_t EffectiveNowMs (uint64_t nowMs)
		{
			return nowMs ? nowMs : static_cast<uint64_t> (
				i2p::util::GetMillisecondsSinceEpoch ());
		}

		// Direct mode may legitimately have no sybil-analysis directory
		// yet. Delegated mode must use the installed reader/absence marker
		// instead of probing the core filesystem.
		bool IsDirectSybilBlocklistAbsent ()
		{
			if (i2p::data::RequiresArtifactStorage ()) return false;
			std::error_code ec;
			// Only probe the parent. ReadPrivateLeaf validates existing
			// directories and handles an absent leaf without following links.
			const auto path = i2p::fs::DataDirPath (i2p::data::SYBIL_STORAGE_DIR);
			const auto status = std::filesystem::symlink_status (path, ec);
			return status.type () == std::filesystem::file_type::not_found
				&& (!ec || ec == std::errc::no_such_file_or_directory);
		}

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

		std::vector<boost::asio::ip::address> CollectOwnSybilAddresses ()
		{
			// Own published addresses are never candidates. The snapshot
			// returns owned copies; no router lock is held while
			// classifying addresses.
			std::vector<boost::asio::ip::address> ownAddresses;
			if (auto selfInfo = i2p::context.GetRouterInfoSnapshot ())
			{
				if (auto addresses = selfInfo->GetAddresses ())
				{
					for (const auto & address : *addresses)
					{
						if (!address || address->host.is_unspecified ()) continue;
						const auto normalized = NormalizeSybilAddress (address->host);
						if (!ContainsAddress (ownAddresses, normalized))
							ownAddresses.push_back (normalized);
					}
				}
			}
			return ownAddresses;
		}

		i2p::data::SybilBlocklistKey MakeSybilBlocklistKey (
			const boost::asio::ip::address & address)
		{
			i2p::data::SybilBlocklistKey key;
			if (address.is_v4 ())
			{
				key.kind = i2p::data::SybilBlocklistKeyKind::Ipv4;
				const auto bytes = address.to_v4 ().to_bytes ();
				std::copy (bytes.begin (), bytes.end (), key.ipv4.begin ());
			}
			else if (address.is_v6 ())
			{
				key.kind = i2p::data::SybilBlocklistKeyKind::Ipv6;
				const auto bytes = address.to_v6 ().to_bytes ();
				std::copy (bytes.begin (), bytes.end (), key.ipv6.begin ());
			}
			return key;
		}

		int64_t ClampRecordExpiry (uint64_t expiresAtMs)
		{
			const uint64_t maximum = static_cast<uint64_t> (
				std::numeric_limits<int64_t>::max ());
			return expiresAtMs > maximum
				? std::numeric_limits<int64_t>::max ()
				: static_cast<int64_t> (expiresAtMs);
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

		void ApplySybilBlockingCore (const i2p::data::SybilReport & report,
			uint64_t nowMs, uint64_t blockMs,
			std::vector<i2p::data::SybilBlocklistRecord> * accepted,
			size_t & hashApplied, size_t & addressApplied)
		{
			hashApplied = 0;
			addressApplied = 0;
			if (accepted) accepted->clear ();
			if (!report.threshold || report.entries.empty ()) return;
			const uint64_t now = EffectiveNowMs (nowMs);
			const uint64_t block = std::max<uint64_t> (blockMs, 1000);
			const uint64_t expiresAt = now > std::numeric_limits<uint64_t>::max () - block
				? std::numeric_limits<uint64_t>::max ()
				: now + block;
			const int64_t recordExpiry = ClampRecordExpiry (expiresAt);

			std::unordered_set<i2p::data::IdentHash> wanted;
			for (const auto & entry : report.entries)
				if (entry.points >= report.threshold) wanted.insert (entry.hash);
			if (wanted.empty ()) return;

			const auto ownAddresses = CollectOwnSybilAddresses ();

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

			for (const auto & entry : report.entries)
			{
				if (entry.points < report.threshold) continue;
				if (!i2p::data::AddSybilRouterBan (entry.hash, expiresAt)) continue;
				++hashApplied;
				if (accepted)
				{
					i2p::data::SybilBlocklistRecord record;
					record.key.kind = i2p::data::SybilBlocklistKeyKind::RouterHash;
					record.key.routerHash = entry.hash;
					record.expiresAtMs = recordExpiry;
					accepted->push_back (record);
				}
			}
			const std::span<const boost::asio::ip::address> ownSpan (ownAddresses);
			for (const auto & address : addresses)
			{
				if (!i2p::data::AddSybilAddressBan (address, expiresAt, ownSpan)) continue;
				++addressApplied;
				if (accepted)
				{
					i2p::data::SybilBlocklistRecord record;
					record.key = MakeSybilBlocklistKey (address);
					record.expiresAtMs = recordExpiry;
					accepted->push_back (record);
				}
			}
		}
	}

	SybilServiceConfig LoadSybilServiceConfig ()
	{
		SybilServiceConfig config;
		uint32_t frequencyHours = 24;
		uint32_t blockHours = 168;
		uint32_t retentionHours = 0;
		i2p::config::GetOption ("sybil.frequencyhours", frequencyHours);
		i2p::config::GetOption ("sybil.threshold", config.threshold);
		i2p::config::GetOption ("sybil.analyzeall", config.includeAll);
		i2p::config::GetOption ("sybil.enableblocking", config.enableBlocking);
		i2p::config::GetOption ("sybil.blockhours", blockHours);
		i2p::config::GetOption ("sybil.persistreports", config.persistReports);
		i2p::config::GetOption ("sybil.retentionhours", retentionHours);
		i2p::config::GetOption ("sybil.loadblocklist", config.loadBlocklist);
		i2p::config::GetOption ("sybil.persistblocklist", config.persistBlocklist);
		config.intervalMs = SybilService::ClampIntervalMs (
			static_cast<uint64_t> (frequencyHours) * MILLISECONDS_PER_HOUR);
		config.enabled = config.intervalMs != 0;
		config.blockMs = SybilService::ClampBlockMs (
			static_cast<uint64_t> (blockHours) * MILLISECONDS_PER_HOUR);
		config.retentionMs = retentionHours > 0
			? static_cast<int64_t> (
				static_cast<uint64_t> (
					std::clamp<uint32_t> (retentionHours, 1, MAX_RETENTION_HOURS))
				* MILLISECONDS_PER_HOUR)
			: 0;
		config.minUptimeMs = 75ULL * 60 * 1000;
		config.initialDelayMs = 15ULL * 1000;
		config.latestPersistedReportMs = 0;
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
		size_t hashApplied = 0;
		size_t addressApplied = 0;
		ApplySybilBlockingCore (report, nowMs, blockMs, nullptr,
			hashApplied, addressApplied);
		// Report aggregate counts only: never log address operands,
		// router hashes or RouterInfo contents.
		if (hashApplied || addressApplied)
			LogPrint (eLogWarning, "Sybil: Applied ", hashApplied, " timed hash ban(s), ",
				addressApplied, " timed address ban(s)");
		return hashApplied + addressApplied;
	}

	size_t ApplySybilBlocking (const i2p::data::SybilReport & report,
		uint64_t nowMs, uint64_t blockMs,
		std::vector<i2p::data::SybilBlocklistRecord> & accepted)
	{
		size_t hashApplied = 0;
		size_t addressApplied = 0;
		ApplySybilBlockingCore (report, nowMs, blockMs, &accepted,
			hashApplied, addressApplied);
		if (hashApplied || addressApplied)
			LogPrint (eLogWarning, "Sybil: Applied ", hashApplied, " timed hash ban(s), ",
				addressApplied, " timed address ban(s)");
		return hashApplied + addressApplied;
	}

	SybilBlocklistApplyResult ApplySybilBlocklistRecords (
		std::span<const i2p::data::SybilBlocklistRecord> records,
		uint64_t nowMs,
		std::span<const boost::asio::ip::address> ownAddresses)
	{
		SybilBlocklistApplyResult result;
		const uint64_t effectiveNow = EffectiveNowMs (nowMs);
		for (const auto & record : records)
		{
			const auto kind = record.key.kind;
			if (kind == i2p::data::SybilBlocklistKeyKind::HostnameSkipped)
			{
				++result.skipped;
				continue;
			}
			if (kind == i2p::data::SybilBlocklistKeyKind::Invalid)
			{
				++result.invalid;
				continue;
			}
			if (kind != i2p::data::SybilBlocklistKeyKind::Ipv4
				&& kind != i2p::data::SybilBlocklistKeyKind::Ipv6
				&& kind != i2p::data::SybilBlocklistKeyKind::RouterHash)
			{
				++result.invalid;
				continue;
			}
			if (record.expiresAtMs <= 0
				|| static_cast<uint64_t> (record.expiresAtMs) <= effectiveNow)
			{
				++result.expired;
				continue;
			}
			const uint64_t expiresAt = static_cast<uint64_t> (record.expiresAtMs);
			if (kind == i2p::data::SybilBlocklistKeyKind::RouterHash)
			{
				if (i2p::data::AddSybilRouterBan (record.key.routerHash, expiresAt))
					++result.hashesApplied;
				else
					++result.skipped;
				continue;
			}
			boost::asio::ip::address address;
			if (kind == i2p::data::SybilBlocklistKeyKind::Ipv4)
				address = boost::asio::ip::address_v4 (record.key.ipv4);
			else
				address = boost::asio::ip::address_v6 (record.key.ipv6);
			const auto normalized = NormalizeSybilAddress (address);
			if (!i2p::data::IsSybilAddressBanEligible (normalized))
			{
				++result.skipped;
				continue;
			}
			if (i2p::data::AddSybilAddressBan (normalized, expiresAt, ownAddresses))
				++result.addressesApplied;
			else
				++result.skipped;
		}
		return result;
	}

	SybilBlocklistLoadResult LoadPersistedSybilBlocklist (uint64_t nowMs)
	{
		SybilBlocklistLoadResult result;
		if (IsDirectSybilBlocklistAbsent ())
		{
			result.absent = true;
			return result;
		}
		const uint64_t effectiveNow = EffectiveNowMs (nowMs);
		enum class ReadState { Failed, Absent, Parsed };
		ReadState state = ReadState::Failed;
		std::vector<i2p::data::SybilBlocklistRecord> records;
		i2p::data::SybilBlocklistParseStats parseStats;
		try
		{
			const std::string selector (i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR);
			i2p::fs::ReadPrivateLeaf (selector.c_str (),
				i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX,
				[&] (std::string_view bytes) -> bool
				{
					if (bytes == i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT)
					{
						state = ReadState::Absent;
						return true;
					}
					if (i2p::data::ParseSybilBlocklist (
						bytes, effectiveNow, records, &parseStats))
						state = ReadState::Parsed;
					return true;
				});
		}
		catch (...)
		{
			// Count-only diagnostics: never log blocklist operands.
			LogPrint (eLogWarning,
				"Sybil: Persisted blocklist read failed closed");
			result.ioFailed = true;
			return result;
		}
		if (state == ReadState::Absent)
		{
			result.absent = true;
			return result;
		}
		if (state != ReadState::Parsed)
		{
			LogPrint (eLogWarning,
				"Sybil: Persisted blocklist rejected; applying nothing");
			result.ioFailed = true;
			return result;
		}
		const auto ownAddresses = CollectOwnSybilAddresses ();
		const std::span<const boost::asio::ip::address> ownSpan (ownAddresses);
		const auto applied = ApplySybilBlocklistRecords (
			records, effectiveNow, ownSpan);
		result.hashesApplied = applied.hashesApplied;
		result.addressesApplied = applied.addressesApplied;
		result.skipped = parseStats.skippedLines
			+ parseStats.hostnameSkipped + applied.skipped;
		result.expired = parseStats.expiredEntries + applied.expired;
		result.invalid = parseStats.invalidKeys + applied.invalid;
		LogPrint (eLogInfo, "Sybil: Loaded persisted blocklist: ",
			result.hashesApplied, " hash ban(s), ",
			result.addressesApplied, " address ban(s), ",
			result.skipped, " skipped, ", result.expired, " expired, ",
			result.invalid, " invalid");
		return result;
	}

	bool BuildMergedSybilBlocklistDocument (std::string_view existingText,
		uint64_t nowMs,
		std::span<const i2p::data::SybilBlocklistRecord> additions,
		std::string & serialized)
	{
		serialized.clear ();
		const uint64_t effectiveNow = EffectiveNowMs (nowMs);
		std::vector<i2p::data::SybilBlocklistRecord> existing;
		i2p::data::SybilBlocklistParseStats stats;
		if (!i2p::data::ParseSybilBlocklist (
			existingText, effectiveNow, existing, &stats))
			return false;
		// Refuse to rewrite a file containing lines this build cannot
		// represent; only expired lines are dropped by the grace filter.
		if (stats.skippedLines || stats.hostnameSkipped || stats.invalidKeys)
			return false;
		std::vector<i2p::data::SybilBlocklistRecord> merged;
		if (!i2p::data::MergeSybilBlocklist (existing, additions, merged))
			return false;
		if (!i2p::data::FormatSybilBlocklist (merged, serialized))
		{
			serialized.clear ();
			return false;
		}
		return true;
	}

	bool PersistSybilBlocklistAdditions (
		std::span<const i2p::data::SybilBlocklistRecord> additions,
		uint64_t nowMs)
	{
		if (additions.empty ()) return true;
		enum class ReadState { Failed, Absent, Present };
		ReadState state = IsDirectSybilBlocklistAbsent ()
			? ReadState::Absent : ReadState::Failed;
		std::string existing;
		try
		{
			if (state != ReadState::Absent)
			{
				const std::string selector (i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR);
				i2p::fs::ReadPrivateLeaf (selector.c_str (),
					i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX,
					[&] (std::string_view bytes) -> bool
					{
						if (bytes == i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT)
						{
							state = ReadState::Absent;
							return true;
						}
						existing.assign (bytes.data (), bytes.size ());
						state = ReadState::Present;
						return true;
					});
			}
		}
		catch (...)
		{
			LogPrint (eLogWarning,
				"Sybil: Persisted blocklist read failed; refusing overwrite");
			return false;
		}
		if (state == ReadState::Failed)
		{
			LogPrint (eLogWarning,
				"Sybil: Persisted blocklist unavailable; refusing overwrite");
			return false;
		}
		const uint64_t effectiveNow = EffectiveNowMs (nowMs);
		const std::string_view existingText = state == ReadState::Present
			? std::string_view (existing) : std::string_view ();
		std::string serialized;
		if (!BuildMergedSybilBlocklistDocument (
			existingText, effectiveNow, additions, serialized))
		{
			LogPrint (eLogWarning,
				"Sybil: Persisted blocklist malformed; refusing overwrite");
			return false;
		}
		const std::span<const uint8_t> bytes (
			reinterpret_cast<const uint8_t *> (serialized.data ()),
			serialized.size ());
		if (!i2p::data::WriteArtifact (i2p::data::StorageArtifact::SybilBlocklist,
			i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF, bytes))
		{
			LogPrint (eLogWarning, "Sybil: Persisted blocklist write failed");
			return false;
		}
		LogPrint (eLogInfo, "Sybil: Persisted blocklist update (",
			additions.size (), " accepted record(s))");
		return true;
	}

	bool PersistSybilReport (const i2p::data::SybilReport & report,
		uint64_t frequencyMs, int64_t retentionMs)
	{
		if (report.entries.empty ()) return false;
		if (!report.generatedAt)
		{
			LogPrint (eLogWarning, "Sybil: Report has no valid timestamp");
			return false;
		}
		const std::string name = i2p::data::FormatSybilStorageReportName (
			report.generatedAt);
		if (!i2p::data::IsCanonicalSybilStorageReportName (name))
		{
			LogPrint (eLogWarning, "Sybil: Report name rejected");
			return false;
		}
		std::vector<uint8_t> compressed;
		if (!i2p::data::EncodeSybilReportGzip (report, compressed)
			|| compressed.empty ())
		{
			LogPrint (eLogWarning, "Sybil: Report encoding failed");
			return false;
		}
		if (!i2p::data::WriteArtifact (i2p::data::StorageArtifact::SybilReport,
			name, compressed))
		{
			LogPrint (eLogWarning, "Sybil: Report persistence failed");
			return false;
		}
		LogPrint (eLogInfo, "Sybil: Persisted analysis report with ",
			report.entries.size (), " entries");
		if (retentionMs > 0)
		{
			std::vector<uint64_t> epochs;
			bool truncated = false;
			if (!i2p::data::ListSybilReports (epochs, truncated))
			{
				LogPrint (eLogWarning,
					"Sybil: Report listing failed; retention skipped");
				return false;
			}
			const auto plan = i2p::data::PlanSybilReportRetention (
				report.generatedAt, retentionMs, frequencyMs, epochs);
			if (plan.deletionEnabled && !plan.deleteTimestamps.empty ())
			{
				size_t removed = 0;
				for (const uint64_t epoch : plan.deleteTimestamps)
				{
					const std::string removeName
						= i2p::data::FormatSybilStorageReportName (epoch);
					if (!i2p::data::RemoveArtifact (
						i2p::data::StorageArtifact::SybilReport, removeName))
					{
						LogPrint (eLogWarning,
							"Sybil: Report retention stopped after ",
							removed, " removal(s)");
						return false;
					}
					++removed;
				}
				LogPrint (eLogInfo, "Sybil: Removed ", removed,
					" old analysis report(s)");
			}
		}
		return true;
	}

	std::optional<uint64_t> GetLatestPersistedSybilReportMs ()
	{
		std::vector<uint64_t> epochs;
		bool truncated = false;
		if (!i2p::data::ListSybilReports (epochs, truncated))
		{
			LogPrint (eLogWarning, "Sybil: Persisted report listing failed");
			return std::nullopt;
		}
		if (epochs.empty ()) return std::nullopt;
		return epochs.front ();
	}
}
}
