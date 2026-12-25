/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: delegated private input regression.
 */
#ifndef I2PD_PRIVATE_INPUT_WORKER_FIXTURE_H
#define I2PD_PRIVATE_INPUT_WORKER_FIXTURE_H

#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <sys/stat.h>
#include <unistd.h>
#include "PrivateInput.h"
#include "Identity.h"
#include "LeaseAccess.h"
#include "privsep/DataStorage.h"

namespace
{
	void ExercisePrivateInputs (i2p::privsep::DataStorageClient & worker, const std::filesystem::path & directory)
	{
		namespace fs = std::filesystem;
		const auto store = [&] (const char * name, std::string_view contents)
		{
			assert (i2p::fs::AtomicWritePrivate ((directory / name).string (), contents));
		};
		const auto refused = [&] (std::string_view name, size_t limit)
		{
			std::vector<char> bytes (limit, 'x');
			assert (!worker.ReadPrivate (name, bytes));
			assert (std::ranges::all_of (bytes, [] (char byte) { return !byte; }));
		};
		std::string chain (65536, 'c');
		for (size_t i = 0; i < chain.size (); ++i) chain[i] = static_cast<char> (i % 127);
		store ("sam.crt", chain);
		store ("sam.key", "nested");
		refused ("sam.crt", chain.size () - 1);
		store ("i2cp.crt", chain + 'x');
		refused ("i2cp.crt", chain.size ());
		refused ("router.keys", 512);
		const auto leaf = directory / "lease-access";
		store ("lease-access", std::string (513, 'a'));
		refused ("lease-access", 512);
		store ("lease-access", std::string (512, 'a'));
		assert (!::chmod (leaf.c_str (), 0644));
		refused ("lease-access", 512);
		assert (!::chmod (leaf.c_str (), 0600));
		fs::create_hard_link (leaf, directory / "alias");
		refused ("lease-access", 512);
		assert (fs::remove (directory / "alias"));
		std::array<char, 512> bytes {};
		assert (worker.ReadPrivate ("lease-access", bytes) == bytes.size ());
		assert (std::ranges::all_of (bytes, [] (char byte) { return byte == 'a'; }));
		assert (fs::remove (leaf));
		fs::create_symlink ("sam.key", leaf);
		refused ("lease-access", 512);
		assert (fs::remove (leaf));
		assert (!::mkfifo (leaf.c_str (), 0600));
		refused ("lease-access", 512);
		assert (fs::remove (leaf));
		fs::create_directory_symlink (".", directory / "family");
		refused ("family/sam.key", 16384);
		assert (fs::remove (directory / "family"));
		assert (fs::create_directory (directory / "family"));
		store ("family/sam.key", "member");
		assert (worker.ReadPrivate ("family/sam.key", bytes) == 6);
		assert (std::string_view (bytes.data (), 6) == "member");

		const auto identity = "managed-" + std::string (32, '9') + ".identity";
		const std::array<uint8_t, 4> record { 1, 0, 3, 5 };
		assert (worker.Write (i2p::data::StorageArtifact::TunnelIdentity, identity, record));
		assert (worker.ReadPrivate (identity, bytes) == record.size ());
		assert (std::equal (record.begin (), record.end (), bytes.begin ()));

		// Cache lookups never create missing shards. Both classes
		// derive disjoint full paths from the same canonical hash.
		const auto hash = std::string (43, 'A') + '=';
		const auto info = "ri-" + hash;
		const auto profile = "pp-" + hash;
		const auto netShard = directory / "netDb" / "rA";
		const auto peerShard = directory / "peerProfiles" / "pA";
		refused (info, 4096);
		refused (profile, 16384);
		assert (worker.Remove (i2p::data::StorageArtifact::RouterInfoCache, hash));
		assert (worker.Remove (i2p::data::StorageArtifact::PeerProfile, hash));
		assert (!fs::exists (netShard) && !fs::exists (peerShard));
		const std::vector<uint8_t> ri (4096, 12), ini (16384, 34);
		assert (worker.Write (i2p::data::StorageArtifact::RouterInfoCache, hash, ri));
		assert (worker.Write (i2p::data::StorageArtifact::PeerProfile, hash, record));
		// Provision the upper bound without relying on a single
		// maximum-size write IPC record on every supported OS.
		const auto profileFile = peerShard / ("profile-" + hash + ".txt");
		assert (i2p::fs::AtomicWritePrivate (profileFile.string (),
			std::string_view (reinterpret_cast<const char *> (ini.data ()), ini.size ())));
		std::vector<char> cache (16384);
		assert (worker.ReadPrivate (info, std::span (cache).first (4096)) == ri.size ());
		assert (std::equal (ri.begin (), ri.end (), cache.begin ()));
		assert (worker.ReadPrivate (profile, cache) == ini.size ());
		assert (std::equal (ini.begin (), ini.end (), cache.begin ()));
		const auto target = netShard / ("routerInfo-" + hash + ".dat");
		assert (!::chmod (netShard.c_str (), 0770));
		refused (info, 4096);
		assert (!worker.Remove (i2p::data::StorageArtifact::RouterInfoCache, hash));
		assert (!::chmod (netShard.c_str (), 0755));
		assert (!::chmod (target.c_str (), 0644));
		assert (worker.ReadPrivate (info, std::span (cache).first (4096)) == ri.size ());
		fs::create_hard_link (target, directory / "alias");
		refused (info, 4096);
		assert (!worker.Remove (i2p::data::StorageArtifact::RouterInfoCache, hash));
		assert (fs::remove (directory / "alias"));
		fs::rename (netShard, directory / "held");
		fs::create_directory_symlink (directory / "held", netShard);
		refused (info, 4096);
		assert (!worker.Remove (i2p::data::StorageArtifact::RouterInfoCache, hash));
		assert (fs::remove (netShard));
		fs::rename (directory / "held", netShard);
		assert (worker.Remove (i2p::data::StorageArtifact::RouterInfoCache, hash));
		assert (!fs::exists (target));
		assert (worker.Remove (i2p::data::StorageArtifact::PeerProfile, hash));
		refused (profile, 16384);

		// Sybil selectors use classes 22/23 and the raised private-input
		// ceiling; a 70 KiB blocklist exercises multi-frame reads.
		{
			const auto blocklistName = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF);
			const auto blocklistSelector = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR);
			const std::string blocklist (70000, 's');
			assert (worker.Write (i2p::data::StorageArtifact::SybilBlocklist, blocklistName,
				std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (blocklist.data ()),
					blocklist.size ())));
			std::vector<char> sybilRead (i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX);
			assert (worker.ReadPrivate (blocklistSelector, std::span<char> (sybilRead))
				== blocklist.size ());
			assert (std::string_view (sybilRead.data (), blocklist.size ()) == blocklist);
			assert (worker.Remove (i2p::data::StorageArtifact::SybilBlocklist, blocklistName));
			const auto marker = i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT;
			assert (worker.ReadPrivate (blocklistSelector, std::span<char> (sybilRead))
				== marker.size ());
			assert (std::string_view (sybilRead.data (), marker.size ()) == marker);
			const auto reportName = i2p::data::FormatSybilStorageReportName (7);
			const auto reportSelector
				= std::string (i2p::data::SYBIL_STORAGE_REPORT_SELECTOR_PREFIX) + reportName;
			const std::string report ("sybil-report");
			assert (worker.Write (i2p::data::StorageArtifact::SybilReport, reportName,
				std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (report.data ()),
					report.size ())));
			assert (worker.ReadPrivate (reportSelector, std::span<char> (sybilRead))
				== report.size ());
			assert (std::string_view (sybilRead.data (), report.size ()) == report);
			assert (worker.Remove (i2p::data::StorageArtifact::SybilReport, reportName));
		}

		// Nested reads pin the lock boundary of the TLS callbacks.
		i2p::data::InstallArtifactStorage ({}, {}, [&worker] (auto name, auto output)
			{ return worker.ReadPrivate (name, output); });
		const bool nested = i2p::fs::ReadPrivateLeaf ("sam.crt", 65536, [&] (std::string_view input)
		{
			assert (input == chain);
			return i2p::fs::ReadPrivateLeaf ("sam.key", 16384, [&] (std::string_view key)
				{ return key == "nested" && input == chain; });
		});
		assert (nested);

		// Exercise the daemon's fixed-leaf import and ticket
		// revocation. Importing grants no deletion of the file.
		using namespace i2p::data;
		auto keys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		const BlindedPublicKey authorized (keys.GetPublic (), true);
		const auto local = keys.GetPublic ()->GetIdentHash ();
		store ("lease-access", "v1 sample " + local.ToBase32 () + " " + authorized.ToB33 () + " psk "
			+ std::to_string (i2p::util::GetSecondsSinceEpoch () + 600) + "\n" + std::string (32, 'x'));
		LeaseAccess ring;
		assert (ring.Prepare ("fixture"));
		const auto readPermit = ring.Claim ("fixture");
		assert (ring.Consume (readPermit));
		assert (i2p::fs::ReadPrivateLeaf ("lease-access", 512,
			[&ring] (std::string_view input) { return ring.Import (input); }));
		assert (!ring.Consume (readPermit));
		const auto active = ring.Acquire (local, authorized, authorized.GetStoreHash ());
		assert (active && ring.Revoke (active->label.ticket));
		assert (!ring.Acquire (local, authorized, authorized.GetStoreHash ()));
		assert (fs::exists (leaf));
		i2p::data::ClearArtifactStorage ();
	}
}
#endif
