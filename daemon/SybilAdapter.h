/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilAdapter.
 *
 * Bridges the pure Sybil analyzer with daemon snapshots, configuration
 * and the bounded memory-only hash/exact-address ban sets. No operator
 * blocklist file is read or written here.
 *
 */

#ifndef SYBIL_ADAPTER_H__
#define SYBIL_ADAPTER_H__

#include <cstdint>
#include <optional>

#include "SybilAnalysis.h"
#include "SybilService.h"

namespace i2p
{
namespace daemon
{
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
	/// bans for entries at or above the report threshold. Never touches
	/// the operator blocklist, resolves hosts or logs operands. Returns
	/// the number of newly accepted hash and address ban entries.
	size_t ApplySybilBlocking (const i2p::data::SybilReport & report,
		uint64_t nowMs, uint64_t blockMs);
}
}

#endif
