/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: sybil integration regression.
 *
 * Exercises the daemon Sybil integration seams with injected
 * callbacks and artifact storage: option defaults/clamps, persisted
 * cadence and stop-gated persistence callbacks, persisted blocklist
 * load/apply eligibility/caps/no-DNS, fail-closed blocklist merge
 * writes, and report naming/gzip/retention selection. No network,
 * DNS, live peer, daemon start or real secret is used.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio/ip/address.hpp>
#include <boost/program_options/variables_map.hpp>

#include "Blocklist.h"
#include "Config.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "PrivateInput.h"
#include "SybilAnalysis.h"
#include "SybilPersistence.h"
#include "Timestamp.h"
#include "daemon/SybilAdapter.h"
#include "daemon/SybilService.h"

namespace fs = std::filesystem;
using namespace i2p::data;

namespace
{
uint64_t NowMs ()
{
	return static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ());
}

IdentHash MakeHash (uint8_t value)
{
	IdentHash hash;
	hash.Fill (0);
	auto * bytes = hash ();
	bytes[0] = value;
	bytes[31] = 1;
	return hash;
}

class ScopedOptions
{
public:
	~ScopedOptions ()
	{
		for (const auto & [name, value] : m_Saved)
		{
			if (value) i2p::config::m_Options.insert_or_assign (name, *value);
			else i2p::config::m_Options.erase (name);
		}
	}

	template <typename T> void Set (const char * name, const T & value)
	{
		Save (name);
		i2p::config::m_Options.insert_or_assign (name,
			boost::program_options::variable_value (value, false));
	}

private:
	void Save (const char * name)
	{
		const std::string key (name);
		if (m_Saved.find (key) != m_Saved.end ()) return;
		const auto found = i2p::config::m_Options.find (key);
		if (found == i2p::config::m_Options.end ())
			m_Saved.emplace (key, std::nullopt);
		else
			m_Saved.emplace (key, found->second);
	}

private:
	std::map<std::string, std::optional<boost::program_options::variable_value>> m_Saved;
};

struct TempRoot
{
	fs::path path;

	explicit TempRoot (const char * label)
	{
		const auto stamp = std::chrono::steady_clock::now ()
			.time_since_epoch ().count ();
		path = fs::temp_directory_path ()
			/ (std::string ("openi2pd-sybil-") + label + "-"
				+ std::to_string (static_cast<long long> (stamp)));
		std::error_code ec;
		fs::create_directories (path, ec);
		assert (!ec && fs::is_directory (path));
	}

	~TempRoot ()
	{
		std::error_code ec;
		fs::remove_all (path, ec);
	}
};

bool WriteTextArtifact (StorageArtifact kind, std::string_view name,
	std::string_view text)
{
	const std::span<const uint8_t> bytes (
		reinterpret_cast<const uint8_t *> (text.data ()), text.size ());
	return WriteArtifact (kind, name, bytes);
}

bool ReadBlocklistViaLeaf (std::string & text, bool & absent)
{
	text.clear ();
	absent = false;
	try
	{
		const std::string selector (SYBIL_STORAGE_BLOCKLIST_SELECTOR);
		i2p::fs::ReadPrivateLeaf (selector.c_str (),
			SYBIL_STORAGE_BLOCKLIST_MAX,
			[&] (std::string_view bytes) -> bool
			{
				if (bytes == SYBIL_STORAGE_BLOCKLIST_ABSENT)
				{
					absent = true;
					return true;
				}
				text.assign (bytes.data (), bytes.size ());
				return true;
			});
		return true;
	}
	catch (...)
	{
		return false;
	}
}

SybilBlocklistRecord MakeRecord (std::string_view keyText, int64_t expiry)
{
	SybilBlocklistRecord record;
	record.key = ParseSybilBlocklistKey (keyText);
	record.expiresAtMs = expiry;
	return record;
}

void TestConfigOptions ()
{
	ScopedOptions options;
	for (const char * name : { "sybil.frequencyhours", "sybil.threshold",
			 "sybil.analyzeall", "sybil.enableblocking", "sybil.blockhours",
			 "sybil.persistreports", "sybil.retentionhours",
			 "sybil.loadblocklist", "sybil.persistblocklist" })
		assert (i2p::config::IsDefault (name));

	const auto defaults = i2p::daemon::LoadSybilServiceConfig ();
	assert (defaults.enabled);
	assert (defaults.intervalMs == 24ULL * 60 * 60 * 1000);
	assert (defaults.threshold == SYBIL_DEFAULT_BLOCK_THRESHOLD);
	assert (!defaults.includeAll && !defaults.enableBlocking);
	assert (defaults.blockMs == 168ULL * 60 * 60 * 1000);
	assert (!defaults.persistReports);
	assert (!defaults.loadBlocklist);
	assert (!defaults.persistBlocklist);
	assert (defaults.retentionMs == 0);
	assert (defaults.latestPersistedReportMs == 0);

	options.Set ("sybil.frequencyhours", static_cast<uint32_t> (0));
	assert (!i2p::daemon::LoadSybilServiceConfig ().enabled);

	options.Set ("sybil.frequencyhours", static_cast<uint32_t> (2));
	options.Set ("sybil.analyzeall", true);
	options.Set ("sybil.enableblocking", true);
	options.Set ("sybil.blockhours", static_cast<uint32_t> (4));
	options.Set ("sybil.persistreports", true);
	options.Set ("sybil.loadblocklist", true);
	options.Set ("sybil.persistblocklist", true);
	options.Set ("sybil.retentionhours", static_cast<uint32_t> (2));
	const auto configured = i2p::daemon::LoadSybilServiceConfig ();
	assert (configured.enabled);
	assert (configured.intervalMs == 2ULL * 60 * 60 * 1000);
	assert (configured.includeAll && configured.enableBlocking);
	assert (configured.blockMs == 4ULL * 60 * 60 * 1000);
	assert (configured.persistReports && configured.loadBlocklist
		&& configured.persistBlocklist);
	assert (configured.retentionMs == 2LL * 60 * 60 * 1000);

	options.Set ("sybil.retentionhours", static_cast<uint32_t> (0));
	assert (i2p::daemon::LoadSybilServiceConfig ().retentionMs == 0);
	options.Set ("sybil.retentionhours", static_cast<uint32_t> (99999));
	assert (i2p::daemon::LoadSybilServiceConfig ().retentionMs
		== 8760LL * 60 * 60 * 1000);
	options.Set ("sybil.retentionhours", static_cast<uint32_t> (1));
	assert (i2p::daemon::LoadSybilServiceConfig ().retentionMs
		== 60LL * 60 * 1000);
	options.Set ("sybil.blockhours", static_cast<uint32_t> (0));
	assert (i2p::daemon::LoadSybilServiceConfig ().blockMs == 60ULL * 1000);
}

void TestServiceSchedulingAndCallbacks ()
{
	using i2p::daemon::SybilService;
	using i2p::daemon::SybilRunResult;
	using i2p::daemon::SybilServiceConfig;

	SybilServiceConfig config;
	config.enabled = true;
	config.intervalMs = 60ULL * 60 * 1000;
	config.initialDelayMs = 15ULL * 1000;
	config.minUptimeMs = 75ULL * 60 * 1000;
	assert (SybilService::ComputeInitialDelayMs (config, 0)
		== config.minUptimeMs);
	assert (SybilService::ComputeInitialDelayMs (config, config.minUptimeMs)
		== config.initialDelayMs);
	assert (SybilService::ComputeScheduledDelayMs (config,
		config.minUptimeMs, 1000000) == config.initialDelayMs);

	config.persistReports = true;
	const uint64_t now = 10000000ULL;
	config.latestPersistedReportMs = now - 1000;
	const uint64_t expected = config.latestPersistedReportMs
		+ config.intervalMs - now;
	assert (expected > config.initialDelayMs);
	assert (SybilService::ComputeScheduledDelayMs (config,
		config.minUptimeMs, now) == expected);
	config.latestPersistedReportMs = now - config.intervalMs - 1;
	assert (SybilService::ComputeScheduledDelayMs (config,
		config.minUptimeMs, now) == config.initialDelayMs);
	assert (SybilService::ComputeScheduledDelayMs (config, 0, now)
		== config.minUptimeMs);
	config.latestPersistedReportMs
		= std::numeric_limits<uint64_t>::max () - 10;
	config.intervalMs = 60ULL * 60 * 1000;
	assert (SybilService::ComputeScheduledDelayMs (config,
		config.minUptimeMs, now)
		== std::numeric_limits<uint64_t>::max () - now);

	// Start honors the persisted cadence instead of restarting it.
	{
		SybilServiceConfig cadence;
		cadence.enabled = true;
		cadence.intervalMs = 60ULL * 60 * 1000;
		cadence.initialDelayMs = 0;
		cadence.minUptimeMs = 0;
		cadence.persistReports = true;
		const uint64_t startNow = NowMs ();
		cadence.latestPersistedReportMs = startNow - 1000;
		SybilService idle ([] (bool)
			{ return std::optional<SybilReport> (); });
		idle.Start (cadence, 0, startNow);
		const auto status = idle.GetStatus ();
		assert (status.enabled);
		assert (status.nextRunInMs > 3000000);
		assert (status.nextRunInMs <= 3600000);
		idle.Stop ();
	}

	// Successful callbacks run once on the worker in a fixed order.
	{
		std::mutex mutex;
		std::condition_variable condition;
		std::vector<int> order;
		bool reportDone = false;
		int blockCalls = 0;
		int blockPersistCalls = 0;
		SybilServiceConfig runConfig;
		runConfig.enabled = true;
		runConfig.intervalMs = 60ULL * 60 * 1000;
		runConfig.initialDelayMs = 0;
		runConfig.minUptimeMs = 0;
		runConfig.enableBlocking = true;
		runConfig.blockMs = 10ULL * 60 * 1000;
		SybilService service (
			[&] (bool)
			{
				std::lock_guard lock (mutex);
				order.push_back (1);
				SybilReport report;
				report.generatedAt = NowMs ();
				report.threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
				SybilEntry entry;
				entry.hash = MakeHash (0x77);
				entry.points = 60.0;
				entry.reasons = { "fixture" };
				entry.reasonPoints = { 60.0 };
				report.entries.push_back (entry);
				report.overThresholdCount = 1;
				return std::optional<SybilReport> (report);
			},
			[&] (const SybilReport &, uint64_t, uint64_t)
			{
				std::lock_guard lock (mutex);
				order.push_back (2);
				++blockCalls;
			},
			[&] (const SybilReport &)
			{
				std::lock_guard lock (mutex);
				order.push_back (4);
				reportDone = true;
				condition.notify_all ();
			},
			[&] (const SybilReport &, uint64_t, uint64_t)
			{
				std::lock_guard lock (mutex);
				order.push_back (3);
				++blockPersistCalls;
			});
		service.Start (runConfig, 0, NowMs ());
		{
			std::unique_lock lock (mutex);
			assert (condition.wait_for (lock, std::chrono::seconds (5),
				[&] { return reportDone; }));
		}
		service.Stop ();
		assert (blockCalls == 1);
		assert (blockPersistCalls == 1);
		assert ((order == std::vector<int> { 1, 2, 3, 4 }));
	}

	// A throwing blocker skips blocklist persistence but still catches
	// the exception and allows report persistence.
	{
		std::mutex mutex;
		std::condition_variable condition;
		bool reportDone = false;
		int reportCalls = 0;
		int blockPersistCalls = 0;
		SybilServiceConfig runConfig;
		runConfig.enabled = true;
		runConfig.intervalMs = 60ULL * 60 * 1000;
		runConfig.initialDelayMs = 0;
		runConfig.minUptimeMs = 0;
		runConfig.enableBlocking = true;
		SybilService service (
			[&] (bool)
			{
				SybilReport report;
				report.generatedAt = NowMs ();
				report.threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
				return std::optional<SybilReport> (report);
			},
			[&] (const SybilReport &, uint64_t, uint64_t)
			{ throw std::runtime_error ("fixture failure"); },
			[&] (const SybilReport &)
			{
				std::lock_guard lock (mutex);
				++reportCalls;
				reportDone = true;
				condition.notify_all ();
			},
			[&] (const SybilReport &, uint64_t, uint64_t)
			{
				std::lock_guard lock (mutex);
				++blockPersistCalls;
			});
		service.Start (runConfig, 0, NowMs ());
		{
			std::unique_lock lock (mutex);
			assert (condition.wait_for (lock, std::chrono::seconds (5),
				[&] { return reportDone; }));
		}
		service.Stop ();
		assert (reportCalls == 1);
		assert (blockPersistCalls == 0);
	}

	// Stop sets the gate while analysis is blocked and joins; no
	// persistence callback may start after the gate.
	{
		std::mutex mutex;
		std::condition_variable condition;
		bool entered = false;
		bool release = false;
		int callbacks = 0;
		SybilServiceConfig stopConfig;
		stopConfig.enabled = true;
		stopConfig.intervalMs = 60ULL * 60 * 1000;
		stopConfig.initialDelayMs = 0;
		stopConfig.minUptimeMs = 0;
		stopConfig.enableBlocking = true;
		SybilService service (
			[&] (bool)
			{
				std::unique_lock lock (mutex);
				entered = true;
				condition.notify_all ();
				condition.wait (lock, [&] { return release; });
				SybilReport report;
				report.generatedAt = NowMs ();
				report.threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
				return std::optional<SybilReport> (report);
			},
			[&] (const SybilReport &, uint64_t, uint64_t)
			{ ++callbacks; },
			[&] (const SybilReport &) { ++callbacks; },
			[&] (const SybilReport &, uint64_t, uint64_t)
			{ ++callbacks; });
		service.Start (stopConfig, 0, NowMs ());
		{
			std::unique_lock lock (mutex);
			assert (condition.wait_for (lock, std::chrono::seconds (5),
				[&] { return entered; }));
		}
		std::thread stopper ([&] { service.Stop (); });
		for (int spin = 0; spin < 1000000
			&& service.GetStatus ().enabled; ++spin)
			std::this_thread::yield ();
		assert (!service.GetStatus ().enabled);
		{
			std::lock_guard lock (mutex);
			release = true;
			condition.notify_all ();
		}
		stopper.join ();
		assert (callbacks == 0);
		assert (service.RequestRun () == SybilRunResult::Disabled);
	}
}

void TestAdapterLoadAndApply ()
{
	using i2p::daemon::ApplySybilBlocklistRecords;
	using i2p::daemon::LoadPersistedSybilBlocklist;

	ClearSybilRouterBans ();
	ClearSybilAddressBans ();
	ClearArtifactStorage ();
	TempRoot root ("load");
	ScopedOptions options;
	options.Set ("privsep.artifacts", false);
	i2p::fs::DetectDataDir (root.path.string (), false);

	const uint64_t now = NowMs ();
	// A fresh direct data directory has no sybil-analysis tree yet;
	// that is genuine absence rather than a read failure.
	const auto freshAbsent = LoadPersistedSybilBlocklist (now);
	assert (freshAbsent.absent && !freshAbsent.ioFailed);
	// A regular file in place of the directory must fail closed.
	const auto parentPath = i2p::fs::DataDirPath (SYBIL_STORAGE_DIR);
	assert (i2p::fs::AtomicWritePrivate (parentPath, "invalid parent"));
	const auto invalidParent = LoadPersistedSybilBlocklist (now);
	assert (!invalidParent.absent && invalidParent.ioFailed);
	assert (fs::remove (parentPath));
	const uint64_t expiry = now + 600000;
	const uint64_t shortExpiry = now + 60000;
	const auto hash = MakeHash (0xA1);
	std::string text = "# Format (one per line)\n";
	text += "8.8.8.8," + std::to_string (expiry) + "\n";
	text += "::ffff:1.1.1.1," + std::to_string (expiry) + "\n";
	text += "2606:4700:4700::1111," + std::to_string (expiry) + "\n";
	text += "192.0.2.1," + std::to_string (expiry) + "\n";
	text += "example.com," + std::to_string (expiry) + "\n";
	text += "bad_key," + std::to_string (expiry) + "\n";
	text += "8.8.4.4," + std::to_string (shortExpiry) + "\n";
	text += hash.ToBase64 () + "," + std::to_string (expiry) + "\n";
	assert (WriteTextArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF, text));
	const auto loaded = LoadPersistedSybilBlocklist (now);
	assert (!loaded.ioFailed && !loaded.absent);
	assert (loaded.hashesApplied == 1);
	assert (loaded.addressesApplied == 3);
	assert (loaded.skipped == 2);
	assert (loaded.invalid == 1);
	assert (loaded.expired == 1);
	assert (IsSybilRouterBanned (hash));
	assert (IsBlockedAddress (
		boost::asio::ip::make_address ("8.8.8.8")));
	assert (IsBlockedAddress (
		boost::asio::ip::make_address ("1.1.1.1")));
	assert (IsBlockedAddress (
		boost::asio::ip::make_address ("2606:4700:4700::1111")));
	assert (!IsSybilAddressBanned (
		boost::asio::ip::make_address ("192.0.2.1")));
	assert (!IsSybilAddressBanned (
		boost::asio::ip::make_address ("8.8.4.4")));

	// Genuine absence is empty; malformed/oversized input fails closed.
	assert (RemoveArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF));
	const auto absent = LoadPersistedSybilBlocklist (now);
	assert (absent.absent && !absent.ioFailed);
	assert (absent.hashesApplied == 0 && absent.addressesApplied == 0);

	ClearSybilRouterBans ();
	ClearSybilAddressBans ();
	const auto otherHash = MakeHash (0xA2);
	std::string malformed = otherHash.ToBase64 () + ","
		+ std::to_string (NowMs () + 900000) + "\n";
	malformed += std::string (
		SYBIL_PERSIST_MAX_BLOCKLIST_LINE_BYTES + 1, '#');
	assert (WriteTextArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF, malformed));
	const auto rejected = LoadPersistedSybilBlocklist (NowMs ());
	assert (rejected.ioFailed && !rejected.absent);
	assert (rejected.hashesApplied == 0 && rejected.addressesApplied == 0);
	assert (!IsSybilRouterBanned (otherHash));

	// Delegated absence marker and worker refusal handling.
	{
		bool markerRead = false;
		InstallArtifactStorage (
			[] (StorageArtifact, std::string_view,
				std::span<const uint8_t>) { return false; },
			[] (StorageArtifact, std::string_view) { return false; },
			[&] (std::string_view name, std::span<char> output) -> size_t
			{
				if (name != SYBIL_STORAGE_BLOCKLIST_SELECTOR) return 0;
				const auto marker = SYBIL_STORAGE_BLOCKLIST_ABSENT;
				if (output.size () < marker.size ()) return 0;
				std::copy (marker.begin (), marker.end (), output.begin ());
				markerRead = true;
				return marker.size ();
			});
		const auto delegatedAbsent = LoadPersistedSybilBlocklist (NowMs ());
		assert (markerRead);
		assert (delegatedAbsent.absent && !delegatedAbsent.ioFailed);
		ClearArtifactStorage ();
		InstallArtifactStorage (
			[] (StorageArtifact, std::string_view,
				std::span<const uint8_t>) { return false; },
			[] (StorageArtifact, std::string_view) { return false; },
			[] (std::string_view, std::span<char>) -> size_t { return 0; });
		const auto refused = LoadPersistedSybilBlocklist (NowMs ());
		assert (refused.ioFailed && !refused.absent);
		ClearArtifactStorage ();
	}

	// Typed record application: own-address, reserved and hostname
	// exclusions, expiry and invalid classifications.
	ClearSybilRouterBans ();
	ClearSybilAddressBans ();
	{
		const uint64_t applyNow = NowMs ();
		const uint64_t future = applyNow + 900000;
		const auto recordHash = MakeHash (0xB1);
		std::vector<boost::asio::ip::address> own {
			boost::asio::ip::make_address ("8.8.8.8")
		};
		std::vector<SybilBlocklistRecord> records;
		records.push_back (MakeRecord ("8.8.8.8",
			static_cast<int64_t> (future)));
		records.push_back (MakeRecord ("1.1.1.1",
			static_cast<int64_t> (future)));
		records.push_back (MakeRecord ("192.0.2.1",
			static_cast<int64_t> (future)));
		records.push_back (MakeRecord ("2606:4700:4700::1111",
			static_cast<int64_t> (future)));
		records.push_back (MakeRecord (recordHash.ToBase64 (),
			static_cast<int64_t> (future)));
		records.push_back (MakeRecord ("example.com",
			static_cast<int64_t> (future)));
		SybilBlocklistRecord zero;
		zero.key = ParseSybilBlocklistKey ("9.9.9.9");
		zero.expiresAtMs = 0;
		records.push_back (zero);
		SybilBlocklistRecord invalid;
		invalid.key = SybilBlocklistKey {};
		invalid.expiresAtMs = static_cast<int64_t> (future);
		records.push_back (invalid);
		const auto applied = ApplySybilBlocklistRecords (
			records, applyNow, own);
		assert (applied.addressesApplied == 2);
		assert (applied.hashesApplied == 1);
		assert (applied.skipped == 3);
		assert (applied.expired == 1);
		assert (applied.invalid == 1);
		assert (!IsSybilAddressBanned (
			boost::asio::ip::make_address ("8.8.8.8")));
		assert (IsSybilAddressBanned (
			boost::asio::ip::make_address ("1.1.1.1")));
		assert (IsSybilAddressBanned (
			boost::asio::ip::make_address ("2606:4700:4700::1111")));
		assert (!IsSybilAddressBanned (
			boost::asio::ip::make_address ("192.0.2.1")));
		assert (IsSybilRouterBanned (recordHash));
	}
	ClearSybilRouterBans ();

	// Family caps refuse new records without evicting existing bans.
	ClearSybilAddressBans ();
	{
		const uint64_t future = NowMs () + 900000;
		for (size_t i = 0; i < OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS; ++i)
			assert (AddSybilAddressBan (
				boost::asio::ip::address_v4 (
					static_cast<uint32_t> (0x0B000001u + i)),
				future));
		assert (GetSybilAddressBanCount ()
			== OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS);
		const std::vector<SybilBlocklistRecord> overflow {
			MakeRecord ("12.0.0.1", static_cast<int64_t> (future))
		};
		const auto capped = ApplySybilBlocklistRecords (
			overflow, NowMs ());
		assert (capped.addressesApplied == 0);
		assert (capped.skipped == 1);
		assert (!IsSybilAddressBanned (
			boost::asio::ip::make_address ("12.0.0.1")));
		assert (ClearSybilAddressBans ()
			== OPERATOR_BLOCKLIST_MAX_SYBIL_IPV4_BANS);
	}
	ClearArtifactStorage ();
}

void TestBlocklistPersistence ()
{
	using i2p::daemon::PersistSybilBlocklistAdditions;

	ClearSybilRouterBans ();
	ClearSybilAddressBans ();
	ClearArtifactStorage ();
	TempRoot root ("persist");
	ScopedOptions options;
	options.Set ("privsep.artifacts", false);
	i2p::fs::DetectDataDir (root.path.string (), false);

	const uint64_t now = NowMs ();
	const uint64_t baseExpiry = now + 600000;
	const uint64_t laterExpiry = now + 1200000;
	const auto hash = MakeHash (0xC1);
	std::vector<SybilBlocklistRecord> additions {
		MakeRecord ("8.8.8.8", static_cast<int64_t> (laterExpiry)),
		MakeRecord (hash.ToBase64 (), static_cast<int64_t> (laterExpiry))
	};
	std::string existing
		= "# Format (one per line)\n"
		  "# IP or Base64 router hash,expiration (ms)\n";
	existing += "8.8.8.8," + std::to_string (baseExpiry) + "\n";
	existing += "9.9.9.9," + std::to_string (baseExpiry) + "\n";
	assert (WriteTextArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF, existing));
	assert (PersistSybilBlocklistAdditions (additions, now));

	std::string mergedText;
	bool absent = false;
	assert (ReadBlocklistViaLeaf (mergedText, absent));
	assert (!absent);
	std::vector<SybilBlocklistRecord> parsed;
	assert (ParseSybilBlocklist (mergedText, now, parsed));
	assert (parsed.size () == 3);
	bool foundV4 = false;
	bool foundOther = false;
	bool foundHash = false;
	for (const auto & record : parsed)
	{
		std::string keyText;
		assert (FormatSybilBlocklistKey (record.key, keyText));
		if (keyText == "8.8.8.8")
		{
			foundV4 = true;
			assert (record.expiresAtMs == static_cast<int64_t> (laterExpiry));
		}
		else if (keyText == "9.9.9.9")
		{
			foundOther = true;
			assert (record.expiresAtMs == static_cast<int64_t> (baseExpiry));
		}
		else if (keyText == hash.ToBase64 ())
		{
			foundHash = true;
			assert (record.expiresAtMs == static_cast<int64_t> (laterExpiry));
		}
	}
	assert (foundV4 && foundOther && foundHash);

	// Malformed or unrepresentable existing content is never overwritten.
	for (const std::string & bad : {
			 std::string ("malformed-line-without-comma\n"),
			 "example.com," + std::to_string (baseExpiry) + "\n" })
	{
		assert (WriteTextArtifact (StorageArtifact::SybilBlocklist,
			SYBIL_STORAGE_BLOCKLIST_LEAF, bad));
		assert (!PersistSybilBlocklistAdditions (additions, now));
		std::string after;
		bool afterAbsent = false;
		assert (ReadBlocklistViaLeaf (after, afterAbsent));
		assert (!afterAbsent && after == bad);
	}

	// Absence starts empty and creates the canonical document.
	assert (RemoveArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF));
	const std::vector<SybilBlocklistRecord> single {
		MakeRecord ("1.1.1.1", static_cast<int64_t> (laterExpiry))
	};
	assert (PersistSybilBlocklistAdditions (single, now));
	std::string createdText;
	bool createdAbsent = false;
	assert (ReadBlocklistViaLeaf (createdText, createdAbsent));
	assert (!createdAbsent);
	std::vector<SybilBlocklistRecord> created;
	assert (ParseSybilBlocklist (createdText, now, created));
	assert (created.size () == 1);
	std::string createdKey;
	assert (FormatSybilBlocklistKey (created[0].key, createdKey));
	assert (createdKey == "1.1.1.1");
	assert (created[0].expiresAtMs == static_cast<int64_t> (laterExpiry));

	// Delegated writes fail closed without a direct filesystem fallback.
	assert (RemoveArtifact (StorageArtifact::SybilBlocklist,
		SYBIL_STORAGE_BLOCKLIST_LEAF));
	ClearArtifactStorage ();
	options.Set ("privsep.artifacts", true);
	assert (!PersistSybilBlocklistAdditions (single, now));
	const auto directPath = root.path / "sybil-analysis"
		/ std::filesystem::path (SYBIL_STORAGE_BLOCKLIST_LEAF);
	assert (!fs::exists (directPath));

	// A refused delegated read prevents any overwrite attempt.
	bool writerCalled = false;
	InstallArtifactStorage (
		[&] (StorageArtifact, std::string_view,
			std::span<const uint8_t>)
		{
			writerCalled = true;
			return true;
		},
		[] (StorageArtifact, std::string_view) { return true; },
		[] (std::string_view, std::span<char>) -> size_t { return 0; });
	assert (!PersistSybilBlocklistAdditions (single, now));
	assert (!writerCalled);
	ClearArtifactStorage ();

	// A delegated write failure never falls back to a direct file.
	InstallArtifactStorage (
		[&] (StorageArtifact, std::string_view,
			std::span<const uint8_t>)
		{
			writerCalled = true;
			return false;
		},
		[] (StorageArtifact, std::string_view) { return true; },
		[] (std::string_view name, std::span<char> output) -> size_t
		{
			if (name != SYBIL_STORAGE_BLOCKLIST_SELECTOR) return 0;
			const auto marker = SYBIL_STORAGE_BLOCKLIST_ABSENT;
			if (output.size () < marker.size ()) return 0;
			std::copy (marker.begin (), marker.end (), output.begin ());
			return marker.size ();
		});
	assert (!PersistSybilBlocklistAdditions (single, now));
	assert (writerCalled);
	assert (!fs::exists (directPath));
	ClearArtifactStorage ();
}

void TestReportPersistenceAndRetention ()
{
	using i2p::daemon::GetLatestPersistedSybilReportMs;
	using i2p::daemon::PersistSybilReport;

	ClearArtifactStorage ();
	int writeCalls = 0;
	int listerCalls = 0;
	int removerCalls = 0;
	StorageArtifact lastKind = StorageArtifact::RouterInfoCache;
	std::string lastName;
	std::vector<uint8_t> lastBytes;
	std::vector<std::string> removed;
	std::vector<uint64_t> mockEpochs;
	bool mockTruncated = false;
	bool listerResult = true;
	bool removerResult = true;
	InstallArtifactStorage (
		[&] (StorageArtifact kind, std::string_view name,
			std::span<const uint8_t> bytes)
		{
			++writeCalls;
			lastKind = kind;
			lastName.assign (name.data (), name.size ());
			lastBytes.assign (bytes.begin (), bytes.end ());
			return true;
		},
		[&] (StorageArtifact kind, std::string_view name)
		{
			++removerCalls;
			assert (kind == StorageArtifact::SybilReport);
			removed.emplace_back (name.data (), name.size ());
			return removerResult;
		},
		[] (std::string_view, std::span<char>) -> size_t { return 0; },
		[&] (std::vector<uint64_t> & epochs, bool & truncated)
		{
			++listerCalls;
			epochs = mockEpochs;
			truncated = mockTruncated;
			return listerResult;
		});
	auto reset = [&]
	{
		writeCalls = 0;
		listerCalls = 0;
		removerCalls = 0;
		lastName.clear ();
		lastBytes.clear ();
		removed.clear ();
		mockEpochs.clear ();
		mockTruncated = false;
		listerResult = true;
		removerResult = true;
	};

	SybilReport report;
	report.generatedAt = NowMs ();
	report.threshold = SYBIL_DEFAULT_BLOCK_THRESHOLD;
	report.overThresholdCount = 1;
	SybilEntry entry;
	entry.hash = MakeHash (0xD1);
	entry.points = 60.0;
	entry.reasons = { "fixture" };
	entry.reasonPoints = { 60.0 };
	report.entries.push_back (entry);

	assert (PersistSybilReport (report, 60ULL * 60 * 1000, 0));
	assert (writeCalls == 1);
	assert (lastKind == StorageArtifact::SybilReport);
	assert (lastName
		== FormatSybilStorageReportName (report.generatedAt));
	assert (listerCalls == 0 && removerCalls == 0);
	std::vector<SybilPersistedEntry> decoded;
	assert (DecodeSybilReportGzip (lastBytes, decoded));
	assert (decoded.size () == 1);
	assert (decoded[0].hash == entry.hash);

	// Empty or zero-timestamp reports are skipped without a write.
	{
		reset ();
		SybilReport empty;
		empty.generatedAt = NowMs ();
		assert (!PersistSybilReport (empty, 60ULL * 60 * 1000, 0));
		assert (writeCalls == 0);
		reset ();
		SybilReport zero = report;
		zero.generatedAt = 0;
		assert (!PersistSybilReport (zero, 60ULL * 60 * 1000, 0));
		assert (writeCalls == 0);
	}

	// Retention selects old epochs oldest-first and uses artifact removal.
	{
		reset ();
		mockEpochs = { report.generatedAt, report.generatedAt - 50000,
			report.generatedAt - 100000 };
		assert (PersistSybilReport (report, 1000, 60000));
		assert (writeCalls == 1);
		assert (listerCalls == 1);
		assert (removerCalls == 1);
		assert (removed.size () == 1);
		assert (removed[0]
			== FormatSybilStorageReportName (report.generatedAt - 100000));
	}

	// Listing failures and removal failures fail closed.
	{
		reset ();
		listerResult = false;
		mockEpochs = { report.generatedAt };
		assert (!PersistSybilReport (report, 1000, 60000));
		assert (writeCalls == 1);
		assert (listerCalls == 1 && removerCalls == 0);
	}
	{
		reset ();
		removerResult = false;
		mockEpochs = { report.generatedAt, report.generatedAt - 100000,
			report.generatedAt - 120000 };
		assert (!PersistSybilReport (report, 1000, 60000));
		assert (writeCalls == 1);
		assert (removerCalls == 1);
		assert (removed.size () == 1);
		assert (removed[0]
			== FormatSybilStorageReportName (report.generatedAt - 120000));
	}

	// Latest epoch resumption helper fails closed.
	{
		reset ();
		mockEpochs = { 5000000, 4000000 };
		const auto latest = GetLatestPersistedSybilReportMs ();
		assert (latest.has_value () && *latest == 5000000);
		reset ();
		listerResult = false;
		mockEpochs = { 5000000 };
		assert (!GetLatestPersistedSybilReportMs ().has_value ());
		reset ();
		mockEpochs.clear ();
		assert (!GetLatestPersistedSybilReportMs ().has_value ());
	}
	ClearArtifactStorage ();
}
}

int main ()
{
	// GetOption clears absent values. Parse an empty command line
	// to exercise the daemon's registered defaults.
	char program[] = "test-sybil-integration";
	char * argv[] = { program, nullptr };
	i2p::config::Init ();
	i2p::config::ParseCmdline (1, argv);
	i2p::config::Finalize ();
	TestConfigOptions ();
	TestServiceSchedulingAndCallbacks ();
	TestAdapterLoadAndApply ();
	TestBlocklistPersistence ();
	TestReportPersistenceAndRetention ();
	ClearSybilRouterBans ();
	ClearSybilAddressBans ();
	ClearArtifactStorage ();
	return 0;
}
