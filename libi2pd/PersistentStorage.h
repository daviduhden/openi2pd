/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: fixed-authority router persistence interface.
 * Keeps protocol code independent of worker and platform transports.
 */
#ifndef I2PD_PERSISTENT_STORAGE_H
#define I2PD_PERSISTENT_STORAGE_H
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>
#include "FamilyName.h"
#include <span>
#include <string_view>
namespace i2p::data
{
enum class RouterPersistentFile : uint8_t
{
	RouterKeys = 1,
	RouterInfo,
	NTCP2Keys,
	SSU2Keys
};
using RouterPersistenceWriter = std::function<bool (RouterPersistentFile, std::span<const uint8_t>)>;
// Install before router initialization. An installed writer failure
// never falls back to a filesystem write in the network process.
// Replacement is synchronized.
void InstallRouterPersistenceWriter (RouterPersistenceWriter writer);
/// Empty output queries the size only. Zero denotes a missing leaf.
/// An absent result is terminal, including on metadata probes.
using RouterPersistenceReader = std::function<std::optional<size_t> (RouterPersistentFile, std::span<uint8_t>)>;
/// Install before initialization. Readers snapshot their authority
/// for the full load. An empty callback selects direct access.
void InstallRouterPersistenceReader (RouterPersistenceReader reader);
/// Snapshot under the dispatch lock. Invoke outside the lock.
RouterPersistenceReader GetRouterPersistenceReader ();
/// Snapshot of the installed callback, independent of worker health.
bool HasRouterPersistenceWriter ();
bool WriteRouterPersistentFile (RouterPersistentFile file, std::span<const uint8_t> bytes);
const char * RouterPersistentFileName (RouterPersistentFile file);

/*
 * Typed runtime artifacts.
 *
 * The name is the only authority for the destination path; it is
 * canonical and therefore cannot select a directory outside the
 * artifact root: - RouterInfoCache: 44-character base64 identity hash
 * ("netDb/r&lt;shard&gt;/routerInfo-&lt;name&gt;.dat") - PeerProfile:
 * 44-character base64 identity hash
 * ("peerProfiles/p&lt;shard&gt;/profile-&lt;name&gt;.txt") -
 * DestinationKeys: 52-character lowercase base32 identity, then '.',
 * then the decimal CryptoKeyType ("destinations/&lt;name&gt;.dat")
 *
 * Both storage modes use the same file names and byte layouts.
 * The private read registry independently restricts which entries
 * a worker may return.
 */
enum class StorageArtifact : uint8_t
{
	RouterInfoCache = 1,
	PeerProfile = 2,
	DestinationKeys = 3,
	GarlicTags,
	AddressIdentity,
	AddressBookState,
	AddressEtag,
	Subscriptions,
	NetworkPlan,
	TunnelProfile,
	TunnelIdentity,
	TrafficArchive,
	FamilyReference,
	I2PControlCredential,
	SybilBlocklist = 15,
	SybilReport = 16,
	BlindCacheFile = 17
};
inline constexpr char FAMILY_REFERENCE_LEAF[] = "family-membership-v1";
inline constexpr size_t FAMILY_REFERENCE_MAX = 4 + 32 + 1 + 64;
inline constexpr std::string_view FAMILY_REFERENCE_ABSENT = "FAM0";
inline constexpr char TRAFFIC_ARCHIVE_LEAF[] = "traffic-history-v1";
inline constexpr size_t TRAFFIC_ARCHIVE_SIZE = 392;
inline constexpr std::string_view TRAFFIC_ARCHIVE_ABSENT = "OIH0";
/// Fixed private leaf for the hashed I2PControl credential. The
/// worker synthesizes the absence marker only for ENOENT at the leaf
/// and rejects a stored file with that exact content.
inline constexpr char I2P_CONTROL_CREDENTIAL_LEAF[] = "i2pcontrol.passwd";
inline constexpr size_t I2P_CONTROL_CREDENTIAL_MAX = 1024;
inline constexpr std::string_view I2P_CONTROL_CREDENTIAL_ABSENT = "I2P0";
/// Fixed blind-cache leaf. Persisted entries may carry secret and
/// client-auth key material, so writes are private and atomic. The
/// worker synthesizes the absence marker only for ENOENT at this leaf
/// and rejects a stored file with that exact content.
inline constexpr char BLIND_CACHE_STORAGE_LEAF[] = "router.blindcache.dat";
inline constexpr size_t BLIND_CACHE_STORAGE_MAX = 64 * 1024;
inline constexpr std::string_view BLIND_CACHE_STORAGE_ABSENT = "BLC0";
inline constexpr std::string_view BLIND_CACHE_STORAGE_SELECTOR = "router.blindcache.dat";
/// Sybil analysis artifacts share one fixed directory and canonical
/// timestamp leaf. Names stay synchronized with SybilPersistence.h
/// without creating a storage-module dependency.
inline constexpr char SYBIL_STORAGE_DIR[] = "sybil-analysis";
inline constexpr char SYBIL_STORAGE_BLOCKLIST_LEAF[] = "blocklist-sybil.txt";
inline constexpr size_t SYBIL_STORAGE_BLOCKLIST_MAX = 1024 * 1024;
inline constexpr std::string_view SYBIL_STORAGE_BLOCKLIST_ABSENT = "SYB0";
inline constexpr char SYBIL_STORAGE_REPORT_DIR[] = "sybil-analysis/results";
inline constexpr char SYBIL_STORAGE_REPORT_SUBDIR[] = "results";
inline constexpr char SYBIL_STORAGE_REPORT_PREFIX[] = "sybil-";
inline constexpr char SYBIL_STORAGE_REPORT_SUFFIX[] = ".txt.gz";
inline constexpr size_t SYBIL_STORAGE_REPORT_MAX = 1024 * 1024;
/// Bound enumeration output and total directory entries scanned.
inline constexpr size_t SYBIL_STORAGE_REPORT_LIST_LIMIT = 1024;
inline constexpr size_t SYBIL_STORAGE_REPORT_SCAN_LIMIT = 4096;
inline constexpr std::string_view SYBIL_STORAGE_BLOCKLIST_SELECTOR = "sybil-analysis/blocklist-sybil.txt";
inline constexpr std::string_view SYBIL_STORAGE_REPORT_SELECTOR_PREFIX = "sybil-analysis/results/";
/// Highest private input class limit (1 MiB).
inline constexpr size_t MAX_PRIVATE_INPUT_LIMIT = 1024 * 1024;

/// Parse a canonical sybil-&lt;uint64&gt;.txt.gz leaf. Leading zeros,
/// overflow, other prefixes/suffixes and separators are rejected.
constexpr std::optional<uint64_t> ParseSybilStorageReportEpoch (std::string_view name)
{
	const std::string_view prefix (SYBIL_STORAGE_REPORT_PREFIX);
	const std::string_view suffix (SYBIL_STORAGE_REPORT_SUFFIX);
	if (name.size () <= prefix.size () + suffix.size ()) return std::nullopt;
	if (!name.starts_with (prefix) || !name.ends_with (suffix)) return std::nullopt;
	const std::string_view digits = name.substr (prefix.size (), name.size () - prefix.size () - suffix.size ());
	if (digits.empty ()) return std::nullopt;
	if (digits.size () > 1 && digits.front () == '0') return std::nullopt;
	uint64_t value = 0;
	for (const char ch : digits)
	{
		if (ch < '0' || ch > '9') return std::nullopt;
		const uint64_t digit = static_cast<uint64_t> (ch - '0');
		if (value > (std::numeric_limits<uint64_t>::max () - digit) / 10) return std::nullopt;
		value = value * 10 + digit;
	}
	return value;
}

constexpr bool IsCanonicalSybilStorageReportName (std::string_view name)
{
	return ParseSybilStorageReportEpoch (name).has_value ();
}

inline std::string FormatSybilStorageReportName (uint64_t epoch)
{
	return std::string (SYBIL_STORAGE_REPORT_PREFIX) + std::to_string (epoch) + SYBIL_STORAGE_REPORT_SUFFIX;
}

using ArtifactWriter
	= std::function<bool (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)>;
using ArtifactRemover = std::function<bool (StorageArtifact kind, std::string_view name)>;
using ArtifactLister = std::function<bool (std::vector<uint64_t> & epochs, bool & truncated)>;

/// Original classes use a single unframed payload.
constexpr size_t MAX_ARTIFACT_SIZE = 16 * 1024;
constexpr size_t MAX_STORED_TAGS = 4096;
constexpr size_t STORED_TAG_BYTES = 68;
/// RouterInfo cache leaves are bounded by the RouterInfo wire cap.
constexpr size_t ROUTER_CACHE_LIMIT = 4096;
constexpr size_t PROFILE_CACHE_LIMIT = 16384;

/// New classes use an explicit extent, even for empty writes.
constexpr bool UsesArtifactChunks (StorageArtifact kind)
{
	return kind >= StorageArtifact::GarlicTags && kind <= StorageArtifact::BlindCacheFile;
}

/// Managed identities and profile tombstones survive retirement.
constexpr bool IsManagedArtifact (StorageArtifact kind)
{
	return kind == StorageArtifact::TunnelProfile || kind == StorageArtifact::TunnelIdentity;
}

/// Key creation is distinct from updating a mutable profile. Recheck
/// this on the side that owns the filesystem operation.
constexpr bool RequiresNewArtifact (StorageArtifact kind) noexcept
{
	return kind == StorageArtifact::DestinationKeys || kind == StorageArtifact::TunnelIdentity;
}

/// Only service-generated IDs can name a managed leaf. Validate the
/// complete typed name at both the writer and the worker.
constexpr bool IsManagedLeaf (StorageArtifact kind, std::string_view name)
{
	if (!IsManagedArtifact (kind) || !name.starts_with ("managed-")) return false;
	const std::string_view suffix = kind == StorageArtifact::TunnelProfile ? ".profile" : ".identity";
	if (name.size () != 40 + suffix.size () || !name.ends_with (suffix)) return false;
	return name.substr (8, 32).find_first_not_of ("0123456789abcdef") == std::string_view::npos;
}

inline constexpr std::string_view ADDRESS_NOTES_HEADER = "#openi2pd-address-notes-v1\n";
inline constexpr size_t ADDRESS_NOTES_LIMIT = 65536;
inline constexpr std::string_view PRIVATE_BOOK_HEADER = "#openi2pd-private-v1\n";
inline constexpr size_t PRIVATE_BOOK_LIMIT = 65536;
inline constexpr std::string_view MERGE_CONFLICTS_HEADER = "#openi2pd-merge-conflicts-v1\n";
inline constexpr size_t MERGE_CONFLICTS_LIMIT = 512 * 1024;

/// Independent of the write registry. A private input grants no
/// creation, replacement or removal operation. Selectors longer
/// than 49 bytes require IPC v8.
struct PrivateInputSpec
{
	uint8_t kind;
	size_t limit;
};

/// The hash selects a cache entry, never a path. Shards are
/// derived from the canonical identity by the worker.
inline constexpr std::string_view ROUTER_CACHE_INPUT = "ri-";
inline constexpr std::string_view PROFILE_CACHE_INPUT = "pp-";
/// Class 15 only. The worker observed a missing shard or leaf below
/// the validated profile root. A read failure never grants first use.
inline constexpr std::string_view PROFILE_CACHE_ABSENT = "PP00";

// Private input 25 covers the implemented LeaseSet encryption layouts.
// The write namespace also understands reserved numeric key IDs. Those
// IDs must not turn into new read capabilities by accident.
inline constexpr std::string_view DESTINATION_KEY_INPUT_PREFIX = "destinations/";
inline constexpr std::string_view DESTINATION_KEY_ABSENT = "DK00";
inline constexpr size_t DESTINATION_KEY_LIMIT = 512;
inline constexpr size_t DESTINATION_KEY_NAME_SIZE = 52 + 2;
inline constexpr std::string_view DESTINATION_KEY_TYPES = "04567";

constexpr bool IsDestinationKeyInput (std::string_view selector) noexcept
{
	if (!selector.starts_with (DESTINATION_KEY_INPUT_PREFIX)) return false;
	selector.remove_prefix (DESTINATION_KEY_INPUT_PREFIX.size ());
	if (selector.size () != DESTINATION_KEY_NAME_SIZE + 4 || !selector.ends_with (".dat") || selector[52] != '.')
		return false;
	// A 32-byte identity ends with one significant bit and four zero bits.
	return (selector[51] == 'a' || selector[51] == 'q')
		&& selector.substr (0, 52).find_first_not_of ("abcdefghijklmnopqrstuvwxyz234567") == selector.npos
		&& DESTINATION_KEY_TYPES.find (selector[53]) != selector.npos;
}

/// Exact public/private record sizes for supported destination keys.
/// Only type 4 has both compact and legacy padded records.
constexpr bool ValidDestinationKeySize (char type, size_t size) noexcept
{
	switch (type)
	{
	case '0': return size == DESTINATION_KEY_LIMIT;
	case '4': return size == 64 || size == DESTINATION_KEY_LIMIT;
	case '5':
	case '6':
	case '7': return size == 64;
	default: return false;
	}
}

/// Check a class 25 file before returning it to a consumer. Both
/// readers synthesize the absence marker only for a missing leaf.
constexpr bool ValidDestinationKeyRecord (std::string_view selector, size_t size) noexcept
{
	constexpr size_t type = DESTINATION_KEY_INPUT_PREFIX.size () + DESTINATION_KEY_NAME_SIZE - 1;
	if (!IsDestinationKeyInput (selector)) return false;
	return selector.size () > type && ValidDestinationKeySize (selector[type], size);
}

/// Closed selectors for the data worker. Only fixed directories
/// (family, addressbook, sybil-analysis, destinations) are accepted.
constexpr PrivateInputSpec ClassifyPrivateInput (std::string_view name) noexcept
{
	if (IsDestinationKeyInput (name)) return { 25, DESTINATION_KEY_LIMIT };
	if (name == SYBIL_STORAGE_BLOCKLIST_SELECTOR) return { 22, SYBIL_STORAGE_BLOCKLIST_MAX };
	if (name.starts_with (SYBIL_STORAGE_REPORT_SELECTOR_PREFIX)
		&& IsCanonicalSybilStorageReportName (name.substr (SYBIL_STORAGE_REPORT_SELECTOR_PREFIX.size ())))
		return { 23, SYBIL_STORAGE_REPORT_MAX };
	if (name == BLIND_CACHE_STORAGE_SELECTOR) return { 24, BLIND_CACHE_STORAGE_MAX };
	if (name == I2P_CONTROL_CREDENTIAL_LEAF) return { 21, I2P_CONTROL_CREDENTIAL_MAX };
	if (name == FAMILY_REFERENCE_LEAF) return { 20, FAMILY_REFERENCE_MAX };
	if (name == TRAFFIC_ARCHIVE_LEAF) return { 19, TRAFFIC_ARCHIVE_SIZE };
	if (name == "lease-access") return { 1, 512 };
	if (name == "tunnel-filter.b32") return { 16, 16384 };
	if (name == "addressbook/notes-v1.txt") return { 17, ADDRESS_NOTES_LIMIT };
	if (name == "addressbook/private-v1.txt") return { 18, PRIVATE_BOOK_LIMIT };
	if (name == "managed-server-ports") return { 2, 1024 };
	if (IsManagedLeaf (StorageArtifact::TunnelProfile, name)) return { 3, 1024 };
	if (IsManagedLeaf (StorageArtifact::TunnelIdentity, name)) return { 4, 4096 };
	if (name == "sam.auth") return { 5, 8192 };
	if (name == "i2cp.auth") return { 6, 8192 };
	if (name == "sam.crt") return { 7, 65536 };
	if (name == "i2cp.crt") return { 8, 65536 };
	if (name == "tunnel.crt") return { 9, 65536 };
	if (name == "sam.key") return { 10, 16384 };
	if (name == "i2cp.key") return { 11, 16384 };
	if (name == "tunnel.key") return { 12, 16384 };
	if (name.starts_with ("family/") && name.ends_with (".key")
		&& IsLocalFamilyName (name.substr (7, name.size () - 11)))
		return { 13, 16384 };
	// A 32-byte identity uses 43 symbols followed by '='. The
	// last symbol's low two bits must be zero. The worker also
	// decodes and re-encodes before deriving any path component.
	if (name.size () == 47 && name.back () == '='
		&& (name.starts_with (ROUTER_CACHE_INPUT) || name.starts_with (PROFILE_CACHE_INPUT)))
	{
		constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-~";
		const auto hash = name.substr (3, 43);
		if (hash.find_first_not_of (alphabet) == name.npos && alphabet.find (hash.back ()) % 4 == 0)
		{
			if (name.starts_with (ROUTER_CACHE_INPUT)) return { 14, ROUTER_CACHE_LIMIT };
			return { 15, PROFILE_CACHE_LIMIT };
		}
	}
	return { 0, 0 };
}

using PrivateInputReader = std::function<size_t (std::string_view name, std::span<char> output)>;

/// Return nullopt only in direct mode. Zero refuses the operation.
/// The caller owns and scrubs output, including after a failed read.
std::optional<size_t> ReadDelegatedInput (std::string_view name, std::span<char> output);

enum class BlindCacheStorageReadStatus : uint8_t
{
	Loaded = 0,
	Absent,
	Error
};

/// Read the fixed blind-cache leaf through the installed private-input
/// reader, or directly while no delegated capability is present. The
/// returned bytes may contain secret auth material; the caller must
/// cleanse them after use. Missing bytes and the worker-synthesized
/// absence marker are Absent. A stored marker, link, foreign file,
/// loose mode, oversize payload, refusal or unavailable delegated
/// reader is Error and never reads or overwrites a direct replacement.
BlindCacheStorageReadStatus ReadBlindCacheStorage (std::vector<uint8_t> & bytes);

/// Closed path inventory shared by both ends of the channel.
constexpr bool IsAddressBookState (std::string_view name)
{
	return name == "addresses.csv" || name == "addresses.csv.previous" || name == "deleted.txt"
		|| name == "entry-sources.txt" || name == "notes-v1.txt" || name == "private-v1.txt"
		|| name == "merge-conflicts.txt";
}

/// Check the entire replacement size before accepting any bytes.
/// Callers independently authenticate the class and canonical name.
constexpr bool ValidArtifactSize (StorageArtifact kind, std::string_view name, size_t size)
{
	switch (kind)
	{
	case StorageArtifact::GarlicTags:
		return size && size <= MAX_STORED_TAGS * STORED_TAG_BYTES && size % STORED_TAG_BYTES == 0;
	case StorageArtifact::AddressBookState:
		if (name == "deleted.txt") return size <= 64 * 1024;
		if (name == "entry-sources.txt") return size <= 1024 * 1024;
		if (name == "notes-v1.txt") return size >= ADDRESS_NOTES_HEADER.size () && size <= ADDRESS_NOTES_LIMIT;
		if (name == "private-v1.txt") return size >= PRIVATE_BOOK_HEADER.size () && size <= PRIVATE_BOOK_LIMIT;
		if (name == "merge-conflicts.txt")
			return size >= MERGE_CONFLICTS_HEADER.size () && size <= MERGE_CONFLICTS_LIMIT;
		return IsAddressBookState (name) && size <= 32 * 1024 * 1024;
	case StorageArtifact::TunnelProfile: return IsManagedLeaf (kind, name) && size > 0 && size <= 1024;
	case StorageArtifact::TunnelIdentity: return IsManagedLeaf (kind, name) && size > 0 && size <= 4096;
	case StorageArtifact::FamilyReference:
		return name == FAMILY_REFERENCE_LEAF && size >= 70 && size <= FAMILY_REFERENCE_MAX;
	case StorageArtifact::TrafficArchive: return name == TRAFFIC_ARCHIVE_LEAF && size == TRAFFIC_ARCHIVE_SIZE;
	case StorageArtifact::I2PControlCredential:
		return name == I2P_CONTROL_CREDENTIAL_LEAF && size > 0 && size <= I2P_CONTROL_CREDENTIAL_MAX;
	case StorageArtifact::BlindCacheFile:
		return name == BLIND_CACHE_STORAGE_LEAF && size > 0 && size <= BLIND_CACHE_STORAGE_MAX;
	case StorageArtifact::SybilBlocklist:
		return name == SYBIL_STORAGE_BLOCKLIST_LEAF && size > 0 && size <= SYBIL_STORAGE_BLOCKLIST_MAX;
	case StorageArtifact::SybilReport:
		return IsCanonicalSybilStorageReportName (name) && size > 0 && size <= SYBIL_STORAGE_REPORT_MAX;
	case StorageArtifact::NetworkPlan: return name == "network-plan-v1" && size > 0 && size <= 128;
	case StorageArtifact::Subscriptions: return size <= 64 * 1024;
	case StorageArtifact::RouterInfoCache: return size && size <= ROUTER_CACHE_LIMIT;
	case StorageArtifact::PeerProfile: return size && size <= PROFILE_CACHE_LIMIT;
	case StorageArtifact::AddressEtag:
	case StorageArtifact::AddressIdentity: return size && size <= MAX_ARTIFACT_SIZE;
	case StorageArtifact::DestinationKeys:
		if (name.size () == DESTINATION_KEY_NAME_SIZE && DESTINATION_KEY_TYPES.find (name.back ()) != name.npos)
			return ValidDestinationKeySize (name.back (), size);
		// Preserve the legacy opaque artifact contract for other numeric
		// IDs. These never qualify as a private destination key input.
		return size && size <= MAX_ARTIFACT_SIZE;
	}
	return false;
}

/*
 * Process capability invariant.
 *
 * A process that owns transport sockets and router keys must never also
 * hold artifact-write authority, and a delegated artifact has exactly
 * one write path: the installed writer. These predicates are
 * compile-time so the rule can be pinned by a regression without a
 * build configuration.
 */
enum class ProcessCapability : uint8_t
{
	Network = 0,
	ArtifactWrite = 1
};
using CapabilityMask = uint32_t;
constexpr CapabilityMask CapabilityBit (ProcessCapability capability)
{
	return CapabilityMask (1) << static_cast<CapabilityMask> (capability);
}
/*
 * true when a capability set does not combine Network and ArtifactWrite
 */
constexpr bool IsCapabilitySetCompatible (CapabilityMask mask)
{
	return (mask & CapabilityBit (ProcessCapability::Network)) == 0
		|| (mask & CapabilityBit (ProcessCapability::ArtifactWrite)) == 0;
}
/// Startup must reject a requested boundary that cannot be installed.
/// Platform support also requires a successful worker handshake.
constexpr bool SupportsArtifactConfiguration (bool requested, bool enabled, bool platform) noexcept
{
	return !requested || (enabled && platform);
}

/*
 * true while the direct data-directory writer may still be used.
 * Enabling privsep.artifacts makes the installed writer the only write
 * path, so a missing or failing worker must never be retried through
 * the filesystem.
 */
constexpr bool IsDirectArtifactFallbackAllowed (bool artifactsDelegated)
{
	return !artifactsDelegated;
}

/*
 * true when "privsep.artifacts" delegates artifact writes to a worker
 */
bool AreArtifactWritesDelegated ();
/*
 * Replace the artifact backend. Install before the storage users start;
 * the caller owns the worker lifecycle. A missing reader refuses
 * private inputs once a writer, remover or lister is installed. There
 * is no direct fallback when privsep.artifacts is enabled.
 */
void InstallArtifactStorage (
	ArtifactWriter writer, ArtifactRemover remover, PrivateInputReader reader = { }, ArtifactLister lister = { });
/*
 * Drop the installed backend. Direct access still requires
 * privsep.artifacts to be disabled.
 */
void ClearArtifactStorage ();
/* true when an explicit (worker) backend is installed */
bool IsArtifactStorageInstalled ();
/// True for requested isolation even before installation and
/// after teardown, or for any installed artifact capability.
bool RequiresArtifactStorage ();
/*
 * Write one artifact through the installed writer, or through the
 * direct backend while privsep.artifacts is disabled. The backend
 * must publish destination keys and managed identities only if
 * absent. Other artifacts support atomic replacement. Failure
 * includes uncertain durability after publication. Never retry
 * through the filesystem after a delegated failure.
 */
bool WriteArtifact (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes);
/// Remove a supported artifact. Absence is an idempotent success.
/// A managed identity is never removable. Explicit destination key
/// removal requires a private, single-link file in a validated directory.
bool RemoveArtifact (StorageArtifact kind, std::string_view name);
/*
 * List existing Sybil report epochs newest-first. Use the installed
 * lister when present; fail closed while any artifact capability is
 * installed or privsep.artifacts is enabled without a lister. Direct
 * mode scans the validated results directory; a missing directory is
 * an empty success.
 */
bool ListSybilReports (std::vector<uint64_t> & epochs, bool & truncated);
/*
 * stable log/protocol token for a kind, or nullptr for an unknown value
 */
const char * StorageArtifactName (StorageArtifact kind);
/*
 * true when name is the canonical identifier format required for kind
 */
bool IsValidArtifactName (StorageArtifact kind, std::string_view name);
}
#endif
