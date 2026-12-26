/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep capabilities.
 *
 * Pins the role/capability matrix: the "no external network together
 * with persistent writes" invariant, the documented per-role masks, the
 * recorded migration state of the core, and the structural self-check
 * used by the supervisor at startup. No process, sandbox or socket is
 * involved.
 *
 */

#include <cassert>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "privsep/Capabilities.h"

using namespace i2p::privsep;

namespace
{
/* Human-readable mask for assertion diagnostics. */
std::string MaskText (CapabilityMask mask)
{
	std::string text;
	for (size_t index = 0; index < CAPABILITY_COUNT; ++index)
	{
		const auto capability = static_cast<Capability> (index);
		if (!mask.Has (capability)) continue;
		if (!text.empty ()) text += '|';
		text += CapabilityName (capability);
	}
	if (text.empty ()) text = "<none>";
	return text;
}

void TestMatrixValidates ()
{
	const auto validation = ValidateCapabilityMatrix ();
	assert (validation.valid);
	assert (validation.error.empty ());
	assert (ROLE_CAPABILITY_ROW_COUNT >= PROCESS_ROLE_COUNT);
	const auto windows = ValidateWindowsRoleMapping ();
	assert (windows.valid);
	assert (windows.error.empty ());
	assert (WindowsRoleToProcessRole (WindowsIsolationRole::Admin) == ProcessRole::Admin);
}

void TestNamesCoverEveryEnumerator ()
{
	for (size_t index = 0; index < CAPABILITY_COUNT; ++index)
	{
		const auto name = std::string_view (CapabilityName (static_cast<Capability> (index)));
		assert (!name.empty ());
		assert (name != "unknown");
	}
	assert (std::string_view (CapabilityName (Capability::Count)) == "unknown");
	for (size_t index = 0; index < PROCESS_ROLE_COUNT; ++index)
	{
		const auto name = std::string_view (ProcessRoleName (static_cast<ProcessRole> (index)));
		assert (!name.empty ());
		assert (name != "unknown");
	}
	assert (std::string_view (ProcessRoleName (ProcessRole::Count)) == "unknown");
}

void TestEveryTargetRejectsNetworkPlusWrite ()
{
	for (size_t index = 0; index < PROCESS_ROLE_COUNT; ++index)
	{
		const auto role = static_cast<ProcessRole> (index);
		const auto mask = TargetMask (role);
		assert (mask.has_value ());
		assert (!(mask->Has (Capability::ExternalNetwork) && mask->Has (Capability::PersistentWrite)));
		assert (IsRoleCapabilitySafe (role));
	}
	// The invariant itself, independent of the table.
	const auto unsafeMask = NETWORK_CAPABILITIES.With (Capability::PersistentWrite);
	assert (!SatisfiesCapabilityInvariant (unsafeMask));
	assert (unsafeMask.Has (Capability::ExternalNetwork) && unsafeMask.Has (Capability::PersistentWrite));
	assert (SatisfiesCapabilityInvariant (CapabilityMask ()));
}

void TestCoreMigrationState ()
{
	// The target is network + control only: every durable write must move
	// to a storage role, so the target mask has no persistent-write bit.
	const auto target = TargetMask (ProcessRole::Core);
	assert (target.has_value ());
	assert (*target == CORE_TARGET_CAPABILITIES);
	assert (target->Has (Capability::ExternalNetwork));
	assert (!target->Has (Capability::PersistentWrite));
	assert (IsRoleCapabilitySafe (ProcessRole::Core));

	// The legacy row records today's reality and must still violate the
	// invariant, otherwise the documented migration gap would be wrong.
	const auto legacy = LegacyMask (ProcessRole::Core);
	assert (legacy.has_value ());
	assert (*legacy == CORE_LEGACY_CAPABILITIES);
	assert (legacy->Has (Capability::PersistentWrite));
	assert (legacy->Has (Capability::ExternalNetwork));
	assert (!SatisfiesCapabilityInvariant (*legacy));
	assert (!(*legacy == *target));

	// Only the core carries a legacy row; every other role is already
	// declared
	// at its target.
	for (size_t index = 0; index < PROCESS_ROLE_COUNT; ++index)
	{
		const auto role = static_cast<ProcessRole> (index);
		if (role == ProcessRole::Core) continue;
		assert (!LegacyMask (role).has_value ());
	}
}

void TestNetworkFreeRoles ()
{
	// Storage, log, supervisor, broker, crypto and admin never reach the
	// network.
	const ProcessRole networkFree[] = { ProcessRole::Log, ProcessRole::RouterStorage, ProcessRole::DataStorage,
		ProcessRole::TorrentStorage, ProcessRole::StorageBroker, ProcessRole::Crypto, ProcessRole::Admin };
	for (const auto role : networkFree)
	{
		const auto mask = TargetMask (role);
		assert (mask.has_value ());
		assert (!mask->Has (Capability::ExternalNetwork));
	}

	// The network worker may not write anything durably; the Linux stream
	// relay also needs local descriptor handoff, not descriptor receive.
	const auto network = TargetMask (ProcessRole::Network);
	assert (network.has_value ());
	assert (network->Has (Capability::ExternalNetwork));
	assert (network->Has (Capability::FdPassSend));
	assert (!network->Has (Capability::FdPassReceive));
	assert (!network->Has (Capability::PersistentWrite));
	const auto verifier = TargetMask (ProcessRole::ReseedVerifier);
	assert (verifier && verifier->Bits () == CapabilityMask::Bit (Capability::Ipc));
	const auto crypto = TargetMask (ProcessRole::Crypto);
	assert (crypto.has_value ());
	assert (*crypto == CRYPTO_CAPABILITIES);
	assert (crypto->Bits () == CapabilityMask::Bit (Capability::Ipc));
	const auto admin = TargetMask (ProcessRole::Admin);
	assert (admin.has_value ());
	assert (*admin == ADMIN_CAPABILITIES);
	assert (admin->Bits () == CapabilityMask::Bit (Capability::Ipc));
	assert (!admin->Has (Capability::ExternalNetwork));
	assert (!admin->Has (Capability::PersistentWrite));
	assert (!admin->Has (Capability::Exec));

	// No role may carry the Exec capability: OpenBSD pledge(2) never
	// grants exec, and every worker is created before its first pledge.
	const auto supervisor = TargetMask (ProcessRole::Supervisor);
	assert (supervisor.has_value ());
	assert (!supervisor->Has (Capability::Exec));
	const auto broker = TargetMask (ProcessRole::StorageBroker);
	assert (broker.has_value ());
	assert (!broker->Has (Capability::Exec));

	// Storage workers write only a delegated root, so they carry the write
	// bit
	// and never the network bit.
	for (const auto role : { ProcessRole::RouterStorage, ProcessRole::DataStorage, ProcessRole::TorrentStorage })
	{
		const auto mask = TargetMask (role);
		assert (mask.has_value ());
		assert (mask->Has (Capability::PersistentWrite));
		assert (mask->Has (Capability::FilesystemRead));
		assert (!mask->Has (Capability::ExternalNetwork));
		assert (*mask == STORAGE_CAPABILITIES);
	}

	// The broker may send and receive descriptors; only the Linux stream
	// relay on Network may also send one, and no other role passes them.
	for (size_t index = 0; index < PROCESS_ROLE_COUNT; ++index)
	{
		const auto role = static_cast<ProcessRole> (index);
		const auto mask = TargetMask (role);
		assert (mask.has_value ());
		if (role == ProcessRole::StorageBroker)
		{
			assert (mask->Has (Capability::FdPassSend));
			assert (mask->Has (Capability::FdPassReceive));
			continue;
		}
		if (role == ProcessRole::Network)
		{
			assert (mask->Has (Capability::FdPassSend));
			assert (!mask->Has (Capability::FdPassReceive));
			continue;
		}
		assert (!mask->Has (Capability::FdPassSend));
		assert (!mask->Has (Capability::FdPassReceive));
	}
}

void TestMasksAreDistinctAndDocumented ()
{
	std::vector<uint32_t> distinct;
	for (const auto & row : ROLE_CAPABILITY_MATRIX)
	{
		assert (!row.rationale.empty ());
		assert (row.mask.Bits () != 0);
		assert ((row.mask.Bits () & ~ALL_CAPABILITY_BITS) == 0);
		bool known = false;
		for (const auto bits : distinct)
		{
			if (bits == row.mask.Bits ()) known = true;
		}
		if (!known) distinct.push_back (row.mask.Bits ());
	}
	// core-legacy, core-target, supervisor, log, storage, broker, network
	// and crypto are eight distinct capability sets. Admin, reseed
	// verification and crypto share the Ipc-only set, and the three
	// storage roles share one on purpose: they differ in their delegated
	// root and protocol, not in what they may do.
	assert (distinct.size () == 8);

	// Exec remains representable so forbidden grants can be rejected, but
	// no documented role receives it. Other capabilities have consumers;
	// only the universal framed IPC channel is granted to every role.
	for (size_t index = 0; index < CAPABILITY_COUNT; ++index)
	{
		const auto capability = static_cast<Capability> (index);
		size_t granted = 0;
		size_t withheld = 0;
		for (const auto & row : ROLE_CAPABILITY_MATRIX)
		{
			if (row.mask.Has (capability))
				++granted;
			else
				++withheld;
		}
		if (capability == Capability::Exec)
		{
			assert (granted == 0);
			assert (withheld == ROLE_CAPABILITY_MATRIX.size ());
			continue;
		}
		assert (granted > 0);
		if (capability == Capability::Ipc)
			assert (withheld == 0);
		else
			assert (withheld > 0);
	}

	// Masks are composable and subtraction is exact.
	const auto combined = LOG_CAPABILITIES | STORAGE_CAPABILITIES;
	assert (combined.Has (Capability::PersistentWrite));
	assert (combined.Has (Capability::FilesystemRead));
	assert (!combined.Has (Capability::ExternalNetwork));
	assert (
		combined.Without (Capability::PersistentWrite) == STORAGE_CAPABILITIES.Without (Capability::PersistentWrite));
	assert (combined.Without (Capability::FilesystemRead) == LOG_CAPABILITIES);
	assert (MaskText (CapabilityMask ()) == "<none>");
}
}

int main ()
{
	TestMatrixValidates ();
	TestNamesCoverEveryEnumerator ();
	TestEveryTargetRejectsNetworkPlusWrite ();
	TestCoreMigrationState ();
	TestNetworkFreeRoles ();
	TestMasksAreDistinctAndDocumented ();
	return 0;
}
