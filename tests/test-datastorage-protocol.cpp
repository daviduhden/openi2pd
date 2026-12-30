/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test data-storage protocol.
 *
 * Checks the version-3 data-storage frame family, the canonical
 * artifact name
 * matrix, payload/name bounds, exact-length framing, the endpoint
 * allowlist,
 * the generation-fenced reply predicate and the restart backoff
 * schedule.
 * No socket, worker process or live router is involved.
 * Prepared for manual CI only; this file must not be executed locally.
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Base.h"
#include "PersistentStorage.h"
#include "privsep/DataStorage.h"
#include "privsep/Protocol.h"

using namespace i2p::privsep;
using i2p::data::StorageArtifact;

namespace
{
/*
 * Borrow the bytes of @a bytes as an unsigned byte span.
 *
 * The payload parameter of EncodeDataStorageRequest is a byte span, so a
 * char-based container must be reinterpreted instead of converted. No
 * copy is made: the caller must keep @a bytes alive until the whole
 * expression that consumes the span completes. That includes a
 * temporary argument, whose lifetime ends after the enclosing full
 * expression has been evaluated.
 */
std::span<const uint8_t> Bytes (const std::string & bytes)
{
	return std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ());
}

std::string Header (uint32_t magic, uint16_t version, uint16_t type, uint32_t requestId, uint32_t length)
{
	PayloadWriter writer;
	writer.WriteU32 (magic);
	writer.WriteU16 (version);
	writer.WriteU16 (type);
	writer.WriteU32 (requestId);
	writer.WriteU32 (length);
	return writer.Data ();
}

std::string Base64Name (uint8_t seed)
{
	std::array<uint8_t, 32> identity { };
	for (size_t i = 0; i < identity.size (); ++i) identity[i] = static_cast<uint8_t> (seed + i);
	return i2p::data::ByteStreamToBase64 (identity.data (), identity.size ());
}

std::string Base32Name (uint8_t seed)
{
	std::array<uint8_t, 32> identity { };
	for (size_t i = 0; i < identity.size (); ++i) identity[i] = static_cast<uint8_t> (seed * 3 + i);
	return i2p::data::ByteStreamToBase32 (identity.data (), identity.size ());
}

std::string BuildRequest (uint8_t kind, std::string_view name, std::string_view payload)
{
	PayloadWriter writer;
	writer.WriteU8 (kind);
	writer.WriteU8 (static_cast<uint8_t> (name.size ()));
	writer.WriteRaw (name);
	writer.WriteU32 (static_cast<uint32_t> (payload.size ()));
	writer.WriteRaw (payload);
	return writer.Data ();
}
}

int main ()
{
	// Versioning is per type: the data-storage family only exists from
	// version 3, and a version-1/2 header must not carry it.
	assert (PROTOCOL_VERSION == 8);
	assert (MIN_PROTOCOL_VERSION == 1);
	for (uint16_t version : { uint16_t { 1 }, uint16_t { 2 } })
	{
		auto refused
			= Decode (Header (PROTOCOL_MAGIC, version, static_cast<uint16_t> (MessageType::DataStorageRequest), 1, 0));
		assert (!refused && refused.error ().code == ErrorCode::UnsupportedVersion);
	}
	for (uint16_t version :
		{ uint16_t { 3 }, uint16_t { 4 }, uint16_t { 5 }, uint16_t { 6 }, uint16_t { 7 }, uint16_t { 8 } })
		assert (Decode (Header (PROTOCOL_MAGIC, version, static_cast<uint16_t> (MessageType::DataStorageRequest), 1, 0))
				.has_value ());
	// Cancel is version 4 only.
	assert (!Decode (Header (PROTOCOL_MAGIC, 3, static_cast<uint16_t> (MessageType::Cancel), 0, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, 4, static_cast<uint16_t> (MessageType::Cancel), 0, 0)).has_value ());
	// The new types are known and the boundary above them is not.
	for (uint16_t type = static_cast<uint16_t> (MessageType::ConfigureTorrentStorageSupervised);
		type <= static_cast<uint16_t> (MessageType::DataStorageReply); ++type)
		assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, type, 1, 0)).has_value ());
	assert (MAX_MESSAGE_TYPE == static_cast<uint16_t> (MessageType::DataStorageListReply));
	assert (MAX_PRIVATE_INPUT_SELECTOR_SIZE == 96);
	assert (MAX_PRIVATE_INPUT_REQUEST_SIZE == 109);
	assert (MAX_PRIVATE_INPUT_REPLY_SIZE == 8305);
	assert (DATA_STORAGE_LIST_REQUEST_SIZE == 5);
	assert (MAX_DATA_STORAGE_LIST_REPLY_SIZE == 8202);
	assert (DATA_STORAGE_LIST_KIND_SYBIL_REPORT == static_cast<uint8_t> (StorageArtifact::SybilReport));
	{
		auto check = [] (MessageType type, size_t limit)
		{
			assert (Encode ({ type, 1, std::string (limit, 'x') }));
			assert (!Encode ({ type, 1, std::string (limit + 1, 'x') }));
			assert (!Decode (Header (PROTOCOL_MAGIC, 5, static_cast<uint16_t> (type), 1, 0)));
		};
		check (MessageType::ReadPrivateInput, 13 + MAX_PRIVATE_INPUT_SELECTOR_SIZE);
		check (MessageType::PrivateInputReply, MAX_PRIVATE_INPUT_REPLY_SIZE);
		check (MessageType::WindowsRouterRead, 31);
		check (MessageType::ConfigureRouterSignerSSU2, 36);
		check (MessageType::SignSSU2, 101);
		check (MessageType::ConfigureStream, 47);
		check (MessageType::StreamExchange, 35);
		check (MessageType::StreamReply, 16);
		check (MessageType::StreamSession, 43);
		check (MessageType::ConfigureRotatingLog, 12297);
		check (MessageType::LogDelivery, 1);
		check (MessageType::RouterStorageReadRequest, 9);
		check (MessageType::RouterStorageReadReply, 14 + 32768);
		check (MessageType::DataStorageListRequest, 5);
		check (MessageType::DataStorageListReply, 8202);
		auto checkMinimumVersion = [] (MessageType type, uint16_t minimum)
		{
			assert (MinVersionFor (type) == minimum);
			for (uint16_t version = 1; version < minimum; ++version)
			{
				auto refused = Decode (Header (PROTOCOL_MAGIC, version, static_cast<uint16_t> (type), 1, 0));
				assert (!refused && refused.error ().code == ErrorCode::UnsupportedVersion);
			}
		};
		checkMinimumVersion (MessageType::RouterStorageReadRequest, 7);
		checkMinimumVersion (MessageType::RouterStorageReadReply, 7);
		checkMinimumVersion (MessageType::DataStorageListRequest, 8);
		checkMinimumVersion (MessageType::DataStorageListReply, 8);
		assert (
			Decode (Header (PROTOCOL_MAGIC, 7, static_cast<uint16_t> (MessageType::RouterStorageReadRequest), 1, 0)));
		assert (Decode (Header (PROTOCOL_MAGIC, 7, static_cast<uint16_t> (MessageType::RouterStorageReadReply), 1, 0)));
		assert (Decode (Header (
			PROTOCOL_MAGIC, PROTOCOL_VERSION, static_cast<uint16_t> (MessageType::RouterStorageReadRequest), 1, 0)));
		assert (Decode (Header (
			PROTOCOL_MAGIC, PROTOCOL_VERSION, static_cast<uint16_t> (MessageType::RouterStorageReadReply), 1, 0)));
		assert (Decode (Header (PROTOCOL_MAGIC, 8, static_cast<uint16_t> (MessageType::DataStorageListRequest), 1, 0)));
		assert (Decode (Header (PROTOCOL_MAGIC, 8, static_cast<uint16_t> (MessageType::DataStorageListReply), 1, 0)));
		// Legacy v6/v7 private-input frames keep the original ceilings.
		const auto v6Frame = [] (uint16_t version, MessageType type, size_t size)
		{
			return Header (PROTOCOL_MAGIC, version, static_cast<uint16_t> (type), 1, static_cast<uint32_t> (size))
				+ std::string (size, 'x');
		};
		assert (Decode (v6Frame (6, MessageType::ReadPrivateInput, 62)).has_value ());
		auto oldSelectorOver = Decode (v6Frame (7, MessageType::ReadPrivateInput, 63));
		assert (!oldSelectorOver && oldSelectorOver.error ().code == ErrorCode::UnsupportedVersion);
		assert (Decode (v6Frame (7, MessageType::PrivateInputReply, 8258)).has_value ());
		auto oldReplyOver = Decode (v6Frame (7, MessageType::PrivateInputReply, 8259));
		assert (!oldReplyOver && oldReplyOver.error ().code == ErrorCode::UnsupportedVersion);
		assert (Decode (v6Frame (8, MessageType::ReadPrivateInput, 109)).has_value ());
		assert (Decode (v6Frame (8, MessageType::PrivateInputReply, 8305)).has_value ());
		const auto base = "managed-" + std::string (32, '9');
		const auto hash = std::string (43, 'A') + '=';
		const auto keyPrefix = "destinations/" + std::string (51, 'a');
		const std::array<std::string, 25> valid { "lease-access", "managed-server-ports", base + ".profile",
			base + ".identity", "sam.auth", "i2cp.auth", "sam.crt", "i2cp.crt", "tunnel.crt", "sam.key", "i2cp.key",
			"tunnel.key", "family/member.key", "ri-" + hash, "pp-" + hash, "tunnel-filter.b32",
			"addressbook/notes-v1.txt", "addressbook/private-v1.txt", "traffic-history-v1", "family-membership-v1",
			"i2pcontrol.passwd", "sybil-analysis/blocklist-sybil.txt",
			"sybil-analysis/results/sybil-18446744073709551615.txt.gz", "router.blindcache.dat", keyPrefix + "q.4.dat" };
		constexpr std::array<size_t, 25> limits { 512, 1024, 1024, 4096, 8192, 8192, 65536, 65536, 65536, 16384, 16384,
			16384, 16384, 4096, 16384, 16384, 65536, 65536, 392, 101, 1024, 1024 * 1024, 1024 * 1024, 64 * 1024, 512 };
		for (const char digit : std::string_view ("04567"))
			assert (i2p::data::ClassifyPrivateInput (keyPrefix + "a." + digit + ".dat").kind == 25);
		auto encodedKeyRead = EncodeReadPrivateInput (7, 0, 25, valid.back ());
		assert (encodedKeyRead && encodedKeyRead->size () == 13 + valid.back ().size ());
		auto decodedKeyRead = DecodeReadPrivateInput (*encodedKeyRead);
		assert (decodedKeyRead && decodedKeyRead->kind == 25 && decodedKeyRead->name == valid.back ()
			&& decodedKeyRead->generation == 7 && decodedKeyRead->offset == 0);
		assert (!Decode (v6Frame (7, MessageType::ReadPrivateInput, encodedKeyRead->size ())));
		assert (Decode (v6Frame (8, MessageType::ReadPrivateInput, encodedKeyRead->size ())));
		for (const auto * suffix : { "a.3.dat", "b.4.dat", "a.04.dat", "a.4", "A.4.dat", "q/4.dat", "a.4.dat/" })
			assert (!i2p::data::ClassifyPrivateInput (keyPrefix + suffix).kind);
		assert (!i2p::data::ClassifyPrivateInput ("../" + valid.back ()).kind);
		assert (!i2p::data::ClassifyPrivateInput ("destinations/!" + std::string (51, 'a') + ".4.dat").kind);
		assert (!i2p::data::ClassifyPrivateInput ("../family-membership-v1").kind);
		assert (!i2p::data::ClassifyPrivateInput ("family\\member.key").kind);
		assert (!i2p::data::ClassifyPrivateInput ("../traffic-history-v1").kind);
		assert (!i2p::data::ClassifyPrivateInput ("../i2pcontrol.passwd").kind);
		assert (!i2p::data::ClassifyPrivateInput ("../router.blindcache.dat").kind);
		assert (!i2p::data::ClassifyPrivateInput ("router.blindcache.dat/").kind);
		assert (!i2p::data::ClassifyPrivateInput ("I2P-control/router.blindcache.dat").kind);
		assert (i2p::data::ClassifyPrivateInput ("router.blindcache.dat").limit == i2p::data::BLIND_CACHE_STORAGE_MAX);
		assert (!i2p::data::ClassifyPrivateInput ("i2pcontrol.passwd/").kind);
		assert (!i2p::data::ClassifyPrivateInput ("I2Pcontrol.passwd").kind);
		assert (!i2p::data::ClassifyPrivateInput ("sub/i2pcontrol.passwd").kind);
		assert (i2p::data::ClassifyPrivateInput ("i2pcontrol.passwd").limit == i2p::data::I2P_CONTROL_CREDENTIAL_MAX);
		assert (!i2p::data::ClassifyPrivateInput ("addressbook/../private-v1.txt").kind);
		assert (!i2p::data::ClassifyPrivateInput ("private-v1.txt").kind);
		assert (!i2p::data::ClassifyPrivateInput ("addressbook/../notes-v1.txt").kind);
		assert (!i2p::data::ClassifyPrivateInput ("notes-v1.txt").kind);
		assert (!i2p::data::ClassifyPrivateInput ("../tunnel-filter.b32").kind);
		assert (!i2p::data::ClassifyPrivateInput ("sybil-analysis/results/../sybil-0.txt.gz").kind);
		assert (!i2p::data::ClassifyPrivateInput ("sybil-analysis/results/sybil-00.txt.gz").kind);
		assert (!i2p::data::ClassifyPrivateInput ("sybil-analysis/results/sybil-1.txt.gz/").kind);
		assert (!i2p::data::ClassifyPrivateInput ("/sybil-analysis/blocklist-sybil.txt").kind);
		assert (!i2p::data::ClassifyPrivateInput ("sybil-analysis/blocklist-sybil.txt/").kind);
		for (const auto & bad : { "ri-" + std::string (42, 'A') + "B=", "pp-" + hash + "/", "pp-" + hash.substr (1),
				 "pp/" + hash, "ri-/" + hash.substr (1), "dk-" + hash })
			assert (!i2p::data::ClassifyPrivateInput (bad).kind);
		for (size_t i = 0; i < valid.size (); ++i)
		{
			const auto spec = i2p::data::ClassifyPrivateInput (valid[i]);
			assert (spec.kind == i + 1 && spec.limit == limits[i]);
		}
		for (const auto * invalid : { "router.keys", "sam.auth/", "family/.key", "family/../a.key", "family/UPPER.key",
				 "family/../sam.key", "family/aux.key", "managed-9.identity",
				 "managed-FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF.profile", "network-plan-v1", "/sam.auth" })
			assert (!i2p::data::ClassifyPrivateInput (invalid).kind);
		assert (!i2p::data::ClassifyPrivateInput (std::string_view ("sam.auth\0extra", 14)).kind);
	}
	assert (!Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, MAX_MESSAGE_TYPE + 1, 1, 0)).has_value ());

	// The data-storage endpoint can neither log nor touch the fixed router
	// files, and the other endpoints cannot submit artifact operations.
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::ConfigureDataStorage));
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageRequest));
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::ReadPrivateInput));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::PrivateInputReply));
	assert (AllowsOperation (EndpointRole::Core, MessageType::PrivateInputReply));
	assert (!AllowsOperation (EndpointRole::Core, MessageType::ReadPrivateInput));
	assert (!AllowsOperation (EndpointRole::RouterStorage, MessageType::ReadPrivateInput));
	assert (!AllowsOperation (EndpointRole::Log, MessageType::PrivateInputReply));
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::Ping));
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::Shutdown));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::LogRecord));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::ConfigureLog));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::RouterStorageRequest));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::ConfigureRouterStorage));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::TorrentStorageRequest));
	// The typed Error refusal is the one reply every endpoint may receive,
	// this one included: a worker whose own frame was refused has to be
	// able to read the refusal that names it (see test-privsep-authorization
	// and the kAnyReceiverMask row in privsep/Protocol.h). Every other reply
	// stays unreachable here, so a worker cannot inject another client's
	// answer, and the requesting side never receives an artifact request.
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::Error));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageReply));
	assert (!AllowsOperation (EndpointRole::Core, MessageType::DataStorageRequest));
	assert (!AllowsOperation (EndpointRole::Log, MessageType::DataStorageRequest));
	assert (!AllowsOperation (EndpointRole::RouterStorage, MessageType::DataStorageRequest));
	assert (!AllowsOperation (EndpointRole::Supervisor, MessageType::ConfigureDataStorage));

	// Artifact kinds are exactly the hash-named artifacts.
	assert (IsKnownArtifactKind (static_cast<uint8_t> (StorageArtifact::RouterInfoCache)));
	assert (IsKnownArtifactKind (static_cast<uint8_t> (StorageArtifact::PeerProfile)));
	assert (IsKnownArtifactKind (static_cast<uint8_t> (StorageArtifact::DestinationKeys)));
	assert (!IsKnownArtifactKind (0));
	for (uint8_t kind = 4; kind <= 17; ++kind) assert (IsKnownArtifactKind (kind));
	assert (!IsKnownArtifactKind (18));
	assert (ArtifactRelativePath (StorageArtifact::FamilyReference, "family-membership-v1") == "family-membership-v1");
	assert (!IsCanonicalArtifactName (StorageArtifact::FamilyReference, "family/team.key"));
	assert (ArtifactRelativePath (StorageArtifact::TrafficArchive, "traffic-history-v1") == "traffic-history-v1");
	assert (!IsCanonicalArtifactName (StorageArtifact::TrafficArchive, "router.keys"));
	assert (ArtifactRelativePath (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd") == "i2pcontrol.passwd");
	assert (IsCanonicalArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd"));
	assert (!IsCanonicalArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.cert"));
	assert (!IsCanonicalArtifactName (StorageArtifact::I2PControlCredential, "../i2pcontrol.passwd"));
	assert (!IsCanonicalArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd/"));
	assert (std::string_view (ArtifactDirectory (StorageArtifact::I2PControlCredential)) == ".");
	assert (ArtifactRelativePath (StorageArtifact::BlindCacheFile, "router.blindcache.dat") == "router.blindcache.dat");
	assert (IsCanonicalArtifactName (StorageArtifact::BlindCacheFile, "router.blindcache.dat"));
	assert (!IsCanonicalArtifactName (StorageArtifact::BlindCacheFile, "blindcache.dat"));
	assert (!IsCanonicalArtifactName (StorageArtifact::BlindCacheFile, "../router.blindcache.dat"));
	assert (!IsCanonicalArtifactName (StorageArtifact::BlindCacheFile, "router.blindcache.dat/"));
	assert (std::string_view (ArtifactDirectory (StorageArtifact::BlindCacheFile)) == ".");
	assert (ArtifactSubdirectory (StorageArtifact::BlindCacheFile) == nullptr);
	assert (std::string_view (ArtifactDirectory (StorageArtifact::SybilBlocklist)) == "sybil-analysis");
	assert (std::string_view (ArtifactDirectory (StorageArtifact::SybilReport)) == "sybil-analysis");
	assert (ArtifactSubdirectory (StorageArtifact::SybilBlocklist) == nullptr);
	assert (std::string_view (ArtifactSubdirectory (StorageArtifact::SybilReport)) == "results");
	assert (ArtifactSubdirectory (StorageArtifact::I2PControlCredential) == nullptr);
	assert (ArtifactRelativePath (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt")
		== "sybil-analysis/blocklist-sybil.txt");
	const auto reportLeaf = std::string ("sybil-") + std::to_string (std::numeric_limits<uint64_t>::max ()) + ".txt.gz";
	assert (reportLeaf == "sybil-18446744073709551615.txt.gz");
	assert (ArtifactRelativePath (StorageArtifact::SybilReport, "sybil-0.txt.gz")
		== "sybil-analysis/results/sybil-0.txt.gz");
	assert (ArtifactRelativePath (StorageArtifact::SybilReport, reportLeaf) == "sybil-analysis/results/" + reportLeaf);
	assert (IsCanonicalArtifactName (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilBlocklist, "blocklist-sybil"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilBlocklist, "sybil-1.txt.gz"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilBlocklist, "../blocklist-sybil.txt"));
	assert (IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-0.txt.gz"));
	assert (IsCanonicalArtifactName (StorageArtifact::SybilReport, reportLeaf));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-01.txt.gz"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-.txt.gz"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-1.txt"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-18446744073709551616.txt.gz"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "../sybil-1.txt.gz"));
	assert (!IsCanonicalArtifactName (StorageArtifact::SybilReport, "sybil-analysis/results/sybil-1.txt.gz"));
	assert (ArtifactRelativePath (StorageArtifact::SybilReport, "../sybil-1.txt.gz").empty ());
	const auto managed = "managed-" + std::string (32, '9');
	assert (ArtifactRelativePath (StorageArtifact::TunnelProfile, managed + ".profile") == managed + ".profile");
	assert (ArtifactRelativePath (StorageArtifact::TunnelIdentity, managed + ".identity") == managed + ".identity");
	assert (!IsCanonicalArtifactName (StorageArtifact::TunnelProfile, managed + ".identity"));
	assert (!IsCanonicalArtifactName (StorageArtifact::TunnelIdentity, "../" + managed + ".identity"));
	assert (ArtifactRelativePath (StorageArtifact::NetworkPlan, "network-plan-v1") == "network-plan-v1");
	assert (!IsCanonicalArtifactName (StorageArtifact::NetworkPlan, "i2pd.conf"));
	assert (!IsKnownArtifactKind (255));
	assert (std::string_view (ArtifactDirectory (StorageArtifact::RouterInfoCache)) == "netDb");
	assert (std::string_view (ArtifactDirectory (StorageArtifact::PeerProfile)) == "peerProfiles");
	assert (std::string_view (ArtifactDirectory (StorageArtifact::DestinationKeys)) == "destinations");

	// Canonical name matrix.
	{
		const auto base64 = Base64Name (1);
		const auto base32 = Base32Name (1);
		assert (base64.size () == 44);
		assert (base32.size () == 52);
		assert (ArtifactRelativePath (StorageArtifact::GarlicTags, base32) == "tags/" + base32 + ".tags");
		assert (ArtifactRelativePath (StorageArtifact::AddressIdentity, base32)
			== "addressbook/b" + base32.substr (0, 1) + "/" + base32 + ".b32");
		assert (ArtifactRelativePath (StorageArtifact::AddressEtag, base32) == "addressbook/etags/" + base32 + ".txt");
		assert (
			ArtifactRelativePath (StorageArtifact::AddressBookState, "addresses.csv") == "addressbook/addresses.csv");
		assert (ArtifactRelativePath (StorageArtifact::Subscriptions, "subscriptions.txt") == "subscriptions.txt");
		assert (!IsCanonicalArtifactName (StorageArtifact::AddressBookState, "local.csv"));
		assert (!IsCanonicalArtifactName (StorageArtifact::Subscriptions, "router.keys"));
		assert (!IsCanonicalArtifactName (StorageArtifact::GarlicTags, base32 + ".tags"));
		assert (IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, base64));
		assert (IsCanonicalArtifactName (StorageArtifact::PeerProfile, base64));
		// The fields of a canonical name are fixed: a name of the wrong
		// length, an upper-case base32 identity, path syntax, ':' and NUL are
		// refused.
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, base64.substr (0, 43)));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, base64 + "A"));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, ""));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, base64.substr (0, 40) + "AA=="));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, base64.substr (0, 40) + "A==="));
		assert (!IsCanonicalArtifactName (StorageArtifact::PeerProfile, base32));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (base64).replace (1, 1, "/")));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (base64).replace (1, 1, "\\")));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (base64).replace (1, 1, ":")));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (base64).replace (1, 1, ".")));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, ".." + std::string (42, 'A')));
		assert (!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (base64).replace (2, 1, "\0")));
		assert (
			!IsCanonicalArtifactName (StorageArtifact::RouterInfoCache, std::string (MAX_ARTIFACT_NAME_SIZE + 1, 'A')));
		// Destination keys: <52 base32>.<decimal key type>, key type 0 is
		// ElGamal; a leading zero or any non-decimal spelling is refused.
		assert (IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".0"));
		assert (IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".1"));
		assert (IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".3"));
		assert (IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".65535"));
		assert (!ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".0", 64));
		assert (ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".0", 512));
		assert (ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".4", 512));
		assert (ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".4", 64));
		assert (!ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".4", 513));
		assert (!ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".5", 512));
		assert (ValidArtifactSize (StorageArtifact::DestinationKeys, base32 + ".6", 64));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".65536"));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".00"));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".01"));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + "."));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".3x"));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ".-3"));
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, base32 + ". 3"));
		std::string upper = base32;
		for (auto & ch : upper) ch = static_cast<char> (ch - 'a' + 'A');
		assert (!IsCanonicalArtifactName (StorageArtifact::DestinationKeys, upper + ".3"));
		// The derived path stays inside the kind directory.
		assert (ArtifactRelativePath (StorageArtifact::RouterInfoCache, base64)
			== "netDb/r" + std::string (1, base64[0]) + "/routerInfo-" + base64 + ".dat");
		assert (ArtifactRelativePath (StorageArtifact::PeerProfile, base64)
			== "peerProfiles/p" + std::string (1, base64[0]) + "/profile-" + base64 + ".txt");
		assert (ArtifactRelativePath (StorageArtifact::DestinationKeys, base32 + ".3")
			== "destinations/" + base32 + ".3.dat");
		assert (ArtifactRelativePath (StorageArtifact::RouterInfoCache, "../escape").empty ());
	}

	// Target metadata gate: regular, same owner and exactly one link.
	assert (AcceptsArtifactTarget (true, 1000, 1000, 1));
	assert (!AcceptsArtifactTarget (false, 1000, 1000, 1)); // directory/symlink/other
	assert (!AcceptsArtifactTarget (true, 1001, 1000, 1)); // foreign owner
	assert (!AcceptsArtifactTarget (true, 1000, 1000, 2)); // hard link

	// Request codec round trip and bounds.
	{
		const auto base64 = Base64Name (7);
		const std::string payload (32, 'x');
		auto encoded = EncodeDataStorageRequest (
			static_cast<uint8_t> (StorageArtifact::RouterInfoCache), base64, Bytes (payload));
		assert (encoded.has_value ());
		auto decoded = DecodeDataStorageRequest (*encoded);
		assert (decoded.has_value ());
		assert (decoded->kind == static_cast<uint8_t> (StorageArtifact::RouterInfoCache));
		assert (decoded->name == base64);
		assert (decoded->payload == payload);
		// Zero payload is the removal form: the encoder must emit exactly
		// the header fields and a zero u32 length, with no payload bytes.
		auto removal = EncodeDataStorageRequest (static_cast<uint8_t> (StorageArtifact::DestinationKeys), base64, { });
		assert (removal.has_value ());
		assert (removal->size () == 1 + 1 + base64.size () + 4);
		auto removed = DecodeDataStorageRequest (*removal);
		assert (removed.has_value () && removed->payload.empty ());
		// Name bounds: empty is refused, the documented maximum is inclusive.
		assert (!EncodeDataStorageRequest (1, "", Bytes (payload)).has_value ());
		assert (EncodeDataStorageRequest (1, std::string (MAX_ARTIFACT_NAME_SIZE, 'a'), Bytes (payload)).has_value ());
		assert (
			!EncodeDataStorageRequest (1, std::string (MAX_ARTIFACT_NAME_SIZE + 1, 'a'), Bytes (payload)).has_value ());
		assert (!EncodeDataStorageRequest (0, base64, Bytes (payload)).has_value ());
		assert (!EncodeDataStorageRequest (1, std::string ("bad\0name", 8), Bytes (payload)).has_value ());
		// Payload cap: the limit is accepted, one byte more is TooLarge.
		// The temporary string outlives the call, so the borrowed span is
		// valid for the whole full expression.
		assert (
			EncodeDataStorageRequest (1, base64, Bytes (std::string (MAX_ARTIFACT_PAYLOAD_SIZE, 'p'))).has_value ());
		auto tooLargePayload
			= EncodeDataStorageRequest (1, base64, Bytes (std::string (MAX_ARTIFACT_PAYLOAD_SIZE + 1, 'p')));
		assert (!tooLargePayload.has_value ());
		assert (tooLargePayload.error ().code == ErrorCode::TooLarge);
	}

	// Decoder framing: truncation, trailing bytes, mismatched lengths,
	// zero
	// kind/name and an oversized declared payload are all rejected.
	{
		const auto base64 = Base64Name (9);
		const auto request = BuildRequest (static_cast<uint8_t> (StorageArtifact::PeerProfile), base64, "abc");
		assert (DecodeDataStorageRequest (request).has_value ());
		assert (!DecodeDataStorageRequest ("").has_value ());
		assert (!DecodeDataStorageRequest (request.substr (0, request.size () - 1)).has_value ());
		assert (!DecodeDataStorageRequest (request + "x").has_value ());
		// Trailing bytes after a declared payload that fits are rejected.
		auto trailing = BuildRequest (1, base64, "abc");
		trailing.push_back ('x');
		auto trailingDecoded = DecodeDataStorageRequest (trailing);
		assert (!trailingDecoded.has_value ());
		assert (trailingDecoded.error ().code == ErrorCode::BadField);
		// Declared payload length disagrees with the remaining bytes.
		PayloadWriter mismatched;
		mismatched.WriteU8 (1);
		mismatched.WriteU8 (static_cast<uint8_t> (base64.size ()));
		mismatched.WriteRaw (base64);
		mismatched.WriteU32 (4);
		mismatched.WriteRaw ("abc");
		assert (!DecodeDataStorageRequest (mismatched.Data ()).has_value ());
		// Zero kind and zero name length.
		assert (!DecodeDataStorageRequest (BuildRequest (0, base64, "abc")).has_value ());
		assert (!DecodeDataStorageRequest (BuildRequest (1, "", "abc")).has_value ());
		// Name length one past the bound.
		PayloadWriter overlong;
		overlong.WriteU8 (1);
		overlong.WriteU8 (static_cast<uint8_t> (MAX_ARTIFACT_NAME_SIZE + 1));
		overlong.WriteRaw (std::string (MAX_ARTIFACT_NAME_SIZE + 1, 'a'));
		overlong.WriteU32 (0);
		assert (!DecodeDataStorageRequest (overlong.Data ()).has_value ());
		// Embedded NUL in a name is a field error, not a truncation.
		PayloadWriter nul;
		nul.WriteU8 (1);
		nul.WriteU8 (5);
		nul.WriteRaw (std::string ("a\0bcd", 5));
		nul.WriteU32 (0);
		assert (!DecodeDataStorageRequest (nul.Data ()).has_value ());
		// Declared payload above the cap is TooLarge before allocation.
		PayloadWriter oversized;
		oversized.WriteU8 (1);
		oversized.WriteU8 (1);
		oversized.WriteRaw ("a");
		oversized.WriteU32 (MAX_ARTIFACT_PAYLOAD_SIZE + 1);
		auto oversizedDecoded = DecodeDataStorageRequest (oversized.Data ());
		assert (!oversizedDecoded.has_value ());
		assert (oversizedDecoded.error ().code == ErrorCode::TooLarge);
	}

	// Reply codec: exactly six bytes, known status, non-zero generation.
	{
		const auto reply = EncodeDataStorageReply (static_cast<uint8_t> (DataStorageStatus::Ok), 2, 9);
		auto decoded = DecodeDataStorageReply (reply);
		assert (decoded.has_value ());
		assert (std::get<0> (*decoded) == static_cast<uint8_t> (DataStorageStatus::Ok));
		assert (std::get<1> (*decoded) == 2);
		assert (std::get<2> (*decoded) == 9);
		assert (!DecodeDataStorageReply (reply.substr (0, 5)).has_value ());
		assert (!DecodeDataStorageReply (reply + "x").has_value ());
		assert (!DecodeDataStorageReply (EncodeDataStorageReply (3, 1, 1)).has_value ());
		assert (!DecodeDataStorageReply (EncodeDataStorageReply (0, 1, 0)).has_value ());
	}

	// Configuration codec: absolute path, identity and a non-zero
	// generation.
	{
		auto encoded = EncodeConfigureDataStorage ("/var/lib/openi2pd", 12, 34, 7);
		assert (encoded.has_value ());
		auto decoded = DecodeConfigureDataStorage (*encoded);
		assert (decoded.has_value ());
		assert (std::get<0> (*decoded) == "/var/lib/openi2pd");
		assert (std::get<1> (*decoded) == 12);
		assert (std::get<2> (*decoded) == 34);
		assert (std::get<3> (*decoded) == 7);
		assert (!EncodeConfigureDataStorage ("/var/lib/openi2pd", 12, 34, 0).has_value ());
		assert (!EncodeConfigureDataStorage ("", 12, 34, 7).has_value ());
		assert (!EncodeConfigureDataStorage ("relative", 12, 34, 7).has_value ());
		assert (!DecodeConfigureDataStorage (*encoded + "x").has_value ());
		// A relative or empty root is refused by the decoder as well.
		PayloadWriter relative;
		relative.WriteString ("relative");
		relative.WriteU64BE (1);
		relative.WriteU64BE (2);
		relative.WriteU32 (1);
		assert (!DecodeConfigureDataStorage (relative.Data ()).has_value ());
		PayloadWriter zeroGeneration;
		zeroGeneration.WriteString ("/tmp");
		zeroGeneration.WriteU64BE (1);
		zeroGeneration.WriteU64BE (2);
		zeroGeneration.WriteU32 (0);
		assert (!DecodeConfigureDataStorage (zeroGeneration.Data ()).has_value ());
	}

	// The v8 list family has a narrow role, descriptor and version
	// contract.
	{
		assert (MinVersionFor (MessageType::DataStorageListRequest) == 8);
		assert (MinVersionFor (MessageType::DataStorageListReply) == 8);
		assert (AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageListRequest));
		assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageListReply));
		assert (AllowsOperation (EndpointRole::Core, MessageType::DataStorageListReply));
		assert (!AllowsOperation (EndpointRole::Core, MessageType::DataStorageListRequest));
		for (auto role : { EndpointRole::Log, EndpointRole::Supervisor, EndpointRole::TorrentStorage,
				 EndpointRole::StorageBroker, EndpointRole::Network, EndpointRole::RouterSigner,
				 EndpointRole::RouterStorage, EndpointRole::ReseedVerifier })
		{
			assert (!AllowsOperation (role, MessageType::DataStorageListRequest));
			assert (!AllowsOperation (role, MessageType::DataStorageListReply));
		}
		assert (DescriptorPolicyFor (MessageType::DataStorageListRequest) == DescriptorPolicy::None);
		assert (DescriptorPolicyFor (MessageType::DataStorageListReply) == DescriptorPolicy::None);
		assert (!DescriptorPresenceAllowed (MessageType::DataStorageListRequest, true));
		assert (!DescriptorPresenceAllowed (MessageType::DataStorageListReply, true));
		assert (MaxPayloadFor (MessageType::DataStorageListRequest) == 5);
		assert (MaxPayloadFor (MessageType::DataStorageListReply) == 8202);
	}

	// Private-input request codec accepts the wider selector and rejects
	// every malformed framing variant before worker lookup.
	{
		const std::string maximum (MAX_PRIVATE_INPUT_SELECTOR_SIZE, 'a');
		auto encoded = EncodeReadPrivateInput (3, 8192, 22, maximum);
		assert (encoded && encoded->size () == 13 + MAX_PRIVATE_INPUT_SELECTOR_SIZE);
		auto decoded = DecodeReadPrivateInput (*encoded);
		assert (decoded && decoded->generation == 3 && decoded->offset == 8192 && decoded->kind == 22
			&& decoded->name == maximum);
		const auto selector = "sybil-analysis/results/sybil-18446744073709551615.txt.gz";
		assert (std::string_view (selector).size () == 56);
		auto blocklist = EncodeReadPrivateInput (1, 0, 22, "sybil-analysis/blocklist-sybil.txt");
		assert (blocklist);
		auto blocklistDecoded = DecodeReadPrivateInput (*blocklist);
		assert (blocklistDecoded && blocklistDecoded->kind == 22
			&& blocklistDecoded->name == "sybil-analysis/blocklist-sybil.txt");
		auto report = EncodeReadPrivateInput (1, 0, 23, selector);
		assert (report && DecodeReadPrivateInput (*report));
		auto blindCache = EncodeReadPrivateInput (1, 0, 24, "router.blindcache.dat");
		assert (blindCache);
		auto blindCacheDecoded = DecodeReadPrivateInput (*blindCache);
		assert (
			blindCacheDecoded && blindCacheDecoded->kind == 24 && blindCacheDecoded->name == "router.blindcache.dat");
		assert (!EncodeReadPrivateInput (0, 0, 22, maximum));
		assert (!EncodeReadPrivateInput (1, 0, 0, maximum));
		assert (!EncodeReadPrivateInput (1, 0, 22, ""));
		assert (!EncodeReadPrivateInput (1, 0, 22, std::string (MAX_PRIVATE_INPUT_SELECTOR_SIZE + 1, 'a')));
		assert (!EncodeReadPrivateInput (1, 0, 22, std::string ("a\0b", 3)));
		assert (!DecodeReadPrivateInput (""));
		assert (!DecodeReadPrivateInput (encoded->substr (0, encoded->size () - 1)));
		assert (!DecodeReadPrivateInput (*encoded + "x"));
		PayloadWriter shortName;
		shortName.WriteU32 (1);
		shortName.WriteU32 (0);
		shortName.WriteU8 (22);
		shortName.WriteU32 (5);
		shortName.WriteRaw ("abcd");
		assert (!DecodeReadPrivateInput (shortName.Data ()));
	}

	// List request/reply codecs enforce exact framing, ordering and caps.
	{
		auto request = EncodeDataStorageListRequest (7, DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (request && request->size () == DATA_STORAGE_LIST_REQUEST_SIZE);
		auto decodedRequest = DecodeDataStorageListRequest (*request);
		assert (decodedRequest && decodedRequest->generation == 7
			&& decodedRequest->kind == DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (!EncodeDataStorageListRequest (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT));
		assert (!EncodeDataStorageListRequest (7, 0));
		assert (!EncodeDataStorageListRequest (7, 15));
		assert (!DecodeDataStorageListRequest (""));
		assert (!DecodeDataStorageListRequest (request->substr (0, 4)));
		assert (!DecodeDataStorageListRequest (*request + "x"));
		PayloadWriter wrongKind;
		wrongKind.WriteU32 (7);
		wrongKind.WriteU8 (15);
		assert (!DecodeDataStorageListRequest (wrongKind.Data ()));
		PayloadWriter zeroGeneration;
		zeroGeneration.WriteU32 (0);
		zeroGeneration.WriteU8 (DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (!DecodeDataStorageListRequest (zeroGeneration.Data ()));

		const std::vector<uint64_t> epochs { 30, 20, 10 };
		auto reply
			= EncodeDataStorageListReply (DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, epochs, true);
		assert (reply && reply->size () == 10 + 3 * 8);
		auto decodedReply = DecodeDataStorageListReply (*reply);
		assert (decodedReply && decodedReply->status == DataStorageStatus::Ok
			&& decodedReply->kind == DATA_STORAGE_LIST_KIND_SYBIL_REPORT && decodedReply->generation == 9
			&& decodedReply->truncated && decodedReply->epochs == epochs);
		const std::vector<uint64_t> ascending { 10, 20 };
		const std::vector<uint64_t> duplicate { 20, 20 };
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, ascending, false));
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, duplicate, false));
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Rejected, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, epochs, true));
		assert (
			!EncodeDataStorageListReply (DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 0, epochs, false));
		assert (!EncodeDataStorageListReply (DataStorageStatus::Ok, 15, 9, epochs, false));
		auto rejected = EncodeDataStorageListReply (
			DataStorageStatus::Rejected, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, std::span<const uint64_t> { }, false);
		assert (rejected && rejected->size () == 10);
		auto decodedRejected = DecodeDataStorageListReply (*rejected);
		assert (decodedRejected && decodedRejected->status == DataStorageStatus::Rejected
			&& decodedRejected->epochs.empty () && !decodedRejected->truncated);

		auto rawReply = [] (uint8_t status, uint8_t kind, uint32_t generation, uint16_t count, uint8_t truncated,
							uint8_t reserved, const std::vector<uint64_t> & values)
		{
			PayloadWriter writer;
			writer.WriteU8 (status);
			writer.WriteU8 (kind);
			writer.WriteU32 (generation);
			writer.WriteU16 (count);
			writer.WriteU8 (truncated);
			writer.WriteU8 (reserved);
			for (const auto value : values) writer.WriteU64BE (value);
			return writer.Data ();
		};
		const auto validRaw = rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 2, 0, 0, { 20, 10 });
		assert (DecodeDataStorageListReply (validRaw).has_value ());
		assert (!DecodeDataStorageListReply (validRaw.substr (0, 9)).has_value ());
		assert (!DecodeDataStorageListReply (validRaw + "x").has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 3, 0, 0, { 20, 10 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 2, 0, 0, { 20, 20 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 2, 0, 0, { 10, 20 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 2, 2, 0, { 20, 10 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 2, 0, 1, { 20, 10 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (3, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 0, 0, 0, { }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, 15, 9, 0, 0, 0, { })).has_value ());
		assert (!DecodeDataStorageListReply (rawReply (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 0, 0, 0, 0, { }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (1, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 1, 0, 0, { 20 }))
				.has_value ());
		assert (!DecodeDataStorageListReply (rawReply (1, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 0, 1, 0, { }))
				.has_value ());
		assert (DecodeDataStorageListReply (rawReply (1, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, 0, 0, 0, { }))
				.has_value ());
		std::vector<uint64_t> maximumEpochs (MAX_DATA_STORAGE_LIST_ENTRIES);
		for (size_t i = 0; i < maximumEpochs.size (); ++i) maximumEpochs[i] = MAX_DATA_STORAGE_LIST_ENTRIES - i;
		auto maximumReply = EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, maximumEpochs, true);
		assert (maximumReply && maximumReply->size () == 8202);
		auto maximumDecoded = DecodeDataStorageListReply (*maximumReply);
		assert (maximumDecoded && maximumDecoded->epochs == maximumEpochs);
		maximumEpochs.push_back (0);
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 9, maximumEpochs, true));
	}

	// Generation/id fencing: only the in-flight request of the current
	// generation is accepted.
	assert (IsCurrentDataStorageReply (4, 11, 4, 11));
	assert (!IsCurrentDataStorageReply (3, 11, 4, 11)); // stale generation
	assert (!IsCurrentDataStorageReply (5, 11, 4, 11)); // future generation
	assert (!IsCurrentDataStorageReply (4, 10, 4, 11)); // abandoned request
	assert (!IsCurrentDataStorageReply (0, 11, 4, 11));

	// Restart delays never replenish an unstable-generation budget.
	{
		const auto start = std::chrono::steady_clock::time_point (std::chrono::seconds (1000));
		StorageClientRestart policy;
		policy.Reset (start);
		assert (policy.Attempts () == 0);
		assert (policy.CanAttempt (start));
		std::chrono::milliseconds delay (250);
		auto now = start;
		for (unsigned attempt = 1; attempt <= 7; ++attempt)
		{
			assert (policy.RecordFailure (now));
			assert (policy.Attempts () == attempt);
			// The recorded failure schedules the retry after the current delay
			// and only then doubles it.
			assert (policy.NextAttempt () == now + delay);
			assert (!policy.CanAttempt (now));
			assert (policy.CanAttempt (now + delay));
			delay = std::min (delay * 2, std::chrono::milliseconds (30000));
			assert (policy.Backoff () == delay);
			now = policy.NextAttempt ();
		}
		// The eighth failure exhausts the owner budget: no further attempt
		// is allowed even after the delay has elapsed.
		assert (!policy.RecordFailure (now));
		assert (policy.Attempts () == 8);
		assert (!policy.CanAttempt (now + std::chrono::seconds (31)));
		// The cap never exceeds 30 s.
		assert (policy.Backoff () == std::chrono::milliseconds (30000));
		const auto late = now + std::chrono::hours (1);
		assert (!policy.CanAttempt (late));
		policy.NoteReady (late);
		assert (!policy.NoteStable (late + StorageClientRestart::STABLE_PERIOD));
		assert (!policy.RecordFailure (late));
		assert (policy.Attempts () == 8);
		policy.Reset (late); // only explicit owner restart revives exhaustion
		assert (policy.Attempts () == 0);
		assert (policy.CanAttempt (late));
	}
	{
		const auto start = std::chrono::steady_clock::time_point (std::chrono::seconds (1000));
		StorageClientRestart policy;
		policy.Reset (start);
		auto now = start;
		for (unsigned attempt = 1; attempt <= StorageClientRestart::MAX_ATTEMPTS; ++attempt)
		{
			policy.NoteReady (now);
			now += StorageClientRestart::STABLE_PERIOD - std::chrono::milliseconds (1);
			assert (!policy.NoteStable (now));
			assert (policy.RecordFailure (now) == (attempt < StorageClientRestart::MAX_ATTEMPTS));
			assert (policy.Attempts () == attempt);
			now = policy.NextAttempt ();
		}
		// Minutes of aggregate uptime and backoff are not one stable worker.
		assert (!policy.CanAttempt (now + std::chrono::hours (1)));
	}
	{
		const auto start = std::chrono::steady_clock::time_point (std::chrono::seconds (1000));
		StorageClientRestart policy;
		policy.Reset (start);
		assert (policy.RecordFailure (start));
		const auto ready = start + std::chrono::minutes (10);
		assert (policy.CanAttempt (ready));
		assert (policy.Attempts () == 1);
		assert (!policy.NoteStable (ready)); // no configured worker yet
		policy.NoteReady (ready);
		assert (!policy.NoteStable (ready)); // handshake time is not service
		assert (!policy.NoteStable (ready - std::chrono::milliseconds (1)));
		assert (!policy.NoteStable (ready + StorageClientRestart::STABLE_PERIOD - std::chrono::milliseconds (1)));
		assert (policy.Attempts () == 1);
		assert (policy.NoteStable (ready + StorageClientRestart::STABLE_PERIOD));
		assert (policy.Attempts () == 0);
		assert (policy.Backoff () == StorageClientRestart::MIN_BACKOFF);
		const auto failure = ready + StorageClientRestart::STABLE_PERIOD + std::chrono::milliseconds (1);
		assert (policy.RecordFailure (failure));
		assert (policy.NextAttempt () == failure + StorageClientRestart::MIN_BACKOFF);
		policy.NoteReady (failure + std::chrono::milliseconds (250));
		// A worker may have died unnoticed while idle. Failure observation
		// alone must not credit healthy service, even much later.
		assert (policy.RecordFailure (failure + std::chrono::hours (1)));
		assert (policy.Attempts () == 2);
	}
	return 0;
}
