/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAdapter.
 *
 * Bridges the pure Sybil analyzer and persistence codecs with daemon
 * snapshots, configuration and the bounded memory-only hash/address
 * ban sets. Storage access uses the installed artifact/private-input
 * capabilities only and fails closed without DNS or direct fallback.
 *
 */

#ifndef SYBIL_ADAPTER_H__
#define SYBIL_ADAPTER_H__

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <boost/asio/ip/address.hpp>

#include "SybilAnalysis.h"
#include "SybilPersistence.h"
#include "SybilService.h"

namespace i2p
{
namespace daemon
{
	/// Aggregate outcome of loading the persisted Sybil blocklist.
	/// Only counts are exposed; keys, hashes and addresses are never
	/// logged or returned as diagnostics.
	struct SybilBlocklistLoadResult
	{
		size_t hashesApplied = 0;
		size_t addressesApplied = 0;
		size_t skipped = 0;
		size_t expired = 0;
		size_t invalid = 0;
		bool absent = false;
		bool ioFailed = false;
	};

	/// Aggregate outcome of applying already-parsed blocklist records.
	struct SybilBlocklistApplyResult
	{
		size_t hashesApplied = 0;
		size_t addressesApplied = 0;
		size_t skipped = 0;
		size_t expired = 0;
		size_t invalid = 0;
	};

	/// Read the registered sybil.* options and clamp them to the service
	/// and protocol bounds. A frequency of zero disables the service.
	SybilServiceConfig LoadSybilServiceConfig ();

	/// Snapshot NetDb, our router/destinations and local context, then
	/// run the pure analyzer. Returns nullopt when local context is not
	/// available or the bounded snapshot cannot be built.
	std::optional<i2p::data::SybilReport> RunSybilAnalysis (bool includeAll,
		const SybilServiceConfig & config, uint64_t nowMs);
	std::optional<i2p::data::SybilReport> RunSybilAnalysis (bool includeAll,
		const SybilServiceConfig & config);

	/// Apply timed router-hash bans and bounded eligible literal-address
	/// bans for entries at or above the report threshold. Never resolves
	/// hosts or logs operands. Returns the number of newly accepted hash
	/// and address ban entries.
	size_t ApplySybilBlocking (const i2p::data::SybilReport & report,
		uint64_t nowMs, uint64_t blockMs);
	/// Same blocking behavior, additionally collecting the exact
	/// accepted canonical blocklist records for opt-in persistence.
	size_t ApplySybilBlocking (const i2p::data::SybilReport & report,
		uint64_t nowMs, uint64_t blockMs,
		std::vector<i2p::data::SybilBlocklistRecord> & accepted);

	/// Apply parsed typed records to the bounded in-memory ban tables.
	/// Hostnames are skipped without DNS; reserved, private and own
	/// literal addresses are refused, nonpositive or expired entries are
	/// counted, and table caps refuse new entries without eviction.
	SybilBlocklistApplyResult ApplySybilBlocklistRecords (
		std::span<const i2p::data::SybilBlocklistRecord> records,
		uint64_t nowMs,
		std::span<const boost::asio::ip::address> ownAddresses =
			std::span<const boost::asio::ip::address> {});

	/// Load sybil-analysis/blocklist-sybil.txt through the delegated or
	/// direct private-input capability. The SYB0 marker and genuine
	/// direct absence mean empty; read, parse, size or capability
	/// refusals fail closed and apply nothing.
	SybilBlocklistLoadResult LoadPersistedSybilBlocklist (uint64_t nowMs);

	/// Pure merge step: parse existing text with the Java five-minute
	/// grace, merge additions by maximum expiry and format canonical
	/// target text. Existing text with unrepresentable/malformed lines,
	/// oversize input or merge/format failure returns false and clears
	/// the output.
	bool BuildMergedSybilBlocklistDocument (std::string_view existingText,
		uint64_t nowMs,
		std::span<const i2p::data::SybilBlocklistRecord> additions,
		std::string & serialized);

	/// Merge accepted additions into the persisted blocklist artifact.
	/// Absence starts empty; read, parse, malformed or write failures fail
	/// closed without overwriting or falling back to direct filesystem
	/// access when writes are delegated.
	bool PersistSybilBlocklistAdditions (
		std::span<const i2p::data::SybilBlocklistRecord> additions,
		uint64_t nowMs);

	/// Persist a non-empty report as sybil-<generatedAt>.txt.gz and, when
	/// retentionMs is positive, apply PlanSybilReportRetention and remove
	/// selected reports through the artifact remover. Returns false when
	/// skipped (empty/invalid) or encoding, writing or retention failed.
	bool PersistSybilReport (const i2p::data::SybilReport & report,
		uint64_t frequencyMs, int64_t retentionMs);

	/// Newest persisted report epoch, or nullopt when empty, unavailable
	/// or listing fails closed. Used to resume the persisted cadence.
	std::optional<uint64_t> GetLatestPersistedSybilReportMs ();
}
}

#endif
