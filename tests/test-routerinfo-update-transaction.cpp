/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test routerinfo update transaction.
 *
 * Exercises RouterInfo update atomicity: only a newer, correctly
 * signed, same-identity body replaces state, while malformed,
 * wrong-netId or file-loaded bodies leave the old snapshot intact. Also
 * checks local v4/v6 address serialization and that an offline
 * (transient) signer cannot sign our own descriptor.
 *
 */

#include "version.h"
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Base.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "TemporaryDirectory.h"
#include "Timestamp.h"

namespace
{
using namespace i2p::data;

void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	uint8_t encoded[8];
	htobe64buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendString (std::vector<uint8_t> & out, std::string_view value)
{
	assert (value.size () <= 255);
	out.push_back (static_cast<uint8_t> (value.size ()));
	out.insert (out.end (), value.begin (), value.end ());
}

void AppendParam (std::string & out, std::string_view key, std::string_view value)
{
	assert (key.size () <= 255 && value.size () <= 255);
	out.push_back (static_cast<char> (key.size ()));
	out.append (key);
	out.push_back ('=');
	out.push_back (static_cast<char> (value.size ()));
	out.append (value);
	out.push_back (';');
}

using Params = std::vector<std::pair<std::string, std::string>>;

struct AddressSpec
{
	std::string style = "SSU2";
	uint8_t cost = 8;
	uint64_t date = 0;
	Params options;
};

struct RouterSpec
{
	uint64_t timestamp = 1700000000000ULL;
	std::vector<AddressSpec> addresses;
	Params properties;
	bool trailingByte = false;
};

std::vector<uint8_t> BuildBody (const RouterSpec & spec)
{
	std::vector<uint8_t> body;
	AppendBe64 (body, spec.timestamp);
	body.push_back (static_cast<uint8_t> (spec.addresses.size ()));
	for (const auto & address : spec.addresses)
	{
		body.push_back (address.cost);
		AppendBe64 (body, address.date);
		AppendString (body, address.style);
		std::string options;
		for (const auto & [key, value] : address.options) AppendParam (options, key, value);
		AppendBe16 (body, static_cast<uint16_t> (options.size ()));
		body.insert (body.end (), options.begin (), options.end ());
	}
	body.push_back (0); // peers
	std::string properties;
	for (const auto & [key, value] : spec.properties) AppendParam (properties, key, value);
	AppendBe16 (body, static_cast<uint16_t> (properties.size ()));
	body.insert (body.end (), properties.begin (), properties.end ());
	if (spec.trailingByte) body.push_back (0);
	return body;
}

std::vector<uint8_t> IdentityBuffer (const PrivateKeys & keys)
{
	auto identity = keys.GetPublic ();
	assert (identity);
	std::vector<uint8_t> buffer (identity->GetFullLen ());
	assert (identity->ToBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	return buffer;
}

std::vector<uint8_t> SignRouterInfo (const PrivateKeys & keys, const std::vector<uint8_t> & body,
	const std::vector<uint8_t> * identityOverride = nullptr)
{
	std::vector<uint8_t> buffer = identityOverride ? *identityOverride : IdentityBuffer (keys);
	buffer.insert (buffer.end (), body.begin (), body.end ());
	std::vector<uint8_t> signature (keys.GetPublic ()->GetSignatureLen ());
	keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

std::string Base64Key (uint8_t fill, size_t len)
{
	std::vector<uint8_t> data (len, fill);
	return ByteStreamToBase64 (data.data (), data.size ());
}

Params StandardProperties (const std::string & caps = "O")
{
	return { { "caps", caps }, { "netId", std::to_string (i2p::context.GetNetID ()) }, { "router.version", "2.50.0" } };
}

Params SSU2Options (const std::string & port)
{
	return { { "host", "8.8.8.8" }, { "i", Base64Key (0x22, 32) }, { "port", port }, { "s", Base64Key (0x11, 32) },
		{ "v", "2" } };
}

RouterSpec MakeSpec (uint64_t timestamp, const std::string & port, const std::string & caps = "O")
{
	RouterSpec spec;
	spec.timestamp = timestamp;
	spec.addresses = { { "SSU2", 8, 0, SSU2Options (port) } };
	spec.properties = StandardProperties (caps);
	return spec;
}

void ExpectSameState (const RouterInfo & router, uint64_t timestamp, uint16_t port, int version)
{
	assert (router.GetTimestamp () == timestamp);
	assert (router.GetVersion () == version);
	auto address = router.GetSSU2V4Address ();
	assert (address);
	assert (address->port == port);
}
}

int main ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (keys.GetPublic ());

	const uint64_t timestamp = 1700000000000ULL;

	// A refused span must not become a persistable prefix or expose
	// unused bytes of a pooled descriptor to the identity parser.
	{
		const auto first = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		for (auto length : { size_t { 0 }, first.size (), MAX_RI_BUFFER_SIZE + 1 })
		{
			RouterInfo::Buffer missing (nullptr, length);
			assert (missing.GetBufferLen () == 0);
			RouterInfo invalid (nullptr, length);
			assert (invalid.IsUnreachable () && !invalid.IsUpdated () && !invalid.GetSharedBuffer ());
			assert (invalid.GetAddresses () && !invalid.GetRouterIdentity ());
		}
		std::vector<uint8_t> oversized (MAX_RI_BUFFER_SIZE + 1, 0);
		RouterInfo::Buffer rejected (oversized.data (), oversized.size ());
		assert (rejected.GetBufferLen () == 0);
		rejected.SetBufferLen (rejected.size ());
		assert (rejected.GetBufferLen () == MAX_RI_BUFFER_SIZE);
		rejected.SetBufferLen (oversized.size ());
		assert (rejected.GetBufferLen () == 0);
		auto snapshot = std::make_shared<RouterInfo::Buffer> (first.data (), first.size ());
		for (auto length : { first.size () - 1, first.size () + 1 })
		{
			auto alias = snapshot;
			RouterInfo invalid (std::move (alias), length);
			assert (invalid.IsUnreachable () && !invalid.IsUpdated () && !invalid.GetSharedBuffer ());
			assert (snapshot->GetBufferLen () == first.size ());
		}
		RouterInfo accepted (std::move (snapshot), first.size ());
		assert (!accepted.IsUnreachable () && accepted.IsUpdated ());
		ExpectSameState (accepted, timestamp, 12345, 25000);
	}

	// IsNewer() is a strict timestamp comparison and needs the full
	// identity in the supplied buffer.
	{
		const auto first = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo router (first.data (), first.size ());
		assert (!router.IsUnreachable ());

		const auto newer = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp + 1, "12345")));
		assert (router.IsNewer (newer.data (), newer.size ()));
		const auto equal = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		assert (!router.IsNewer (equal.data (), equal.size ()));
		const auto older = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp - 1, "12345")));
		assert (!router.IsNewer (older.data (), older.size ()));
		assert (!router.IsNewer (newer.data (), 10));
		assert (!router.IsNewer (nullptr, 0));
	}

	// A valid newer body replaces the state and buffer, and marks the
	// object for persistence.
	{
		const auto first = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo router (first.data (), first.size ());
		assert (!router.IsUnreachable ());
		router.SetUpdated (false);
		const auto oldSnapshot = router.GetSharedBuffer ();
		assert (oldSnapshot && oldSnapshot->GetBufferLen () == first.size ());

		const auto second = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp + 10, "22222", "OP")));
		assert (router.Update (second.data (), second.size ()));
		assert (!router.IsUnreachable ());
		assert (router.IsUpdated ());
		ExpectSameState (router, timestamp + 10, 22222, 25000);
		assert (router.IsExtraBandwidth ());
		assert (router.GetBufferLen () == second.size ());
		assert (std::memcmp (router.GetBuffer (), second.data (), second.size ()) == 0);
		// Existing shared snapshots keep the previous immutable bytes.
		assert (router.GetSharedBuffer () != oldSnapshot);
		assert (oldSnapshot->GetBufferLen () == first.size ());
		assert (std::memcmp (oldSnapshot->data (), first.data (), first.size ()) == 0);

		// A late cleanup of the first publication must not consume
		// the second publication's dirty bytes.
		router.ScheduleBufferToDelete ();
		bool deleted = true;
		std::shared_ptr<RouterInfo::Buffer> claimed;
		assert (router.TakeUpdatedBuffer (claimed, deleted));
		assert (!deleted && claimed && !router.IsUpdated () && !router.IsBufferScheduledToDelete ());
		assert (claimed != router.GetSharedBuffer () && claimed->GetBufferLen () == second.size ());
		assert (std::memcmp (claimed->data (), second.data (), second.size ()) == 0);

		// A signed body with trailing bytes is malformed. Update() must fail
		// without touching the state, the buffer or the updated flag.
		auto bad = MakeSpec (timestamp + 20, "33333");
		bad.trailingByte = true;
		const auto malformed = SignRouterInfo (keys, BuildBody (bad));
		assert (!router.Update (malformed.data (), malformed.size ()));
		assert (!router.IsUpdated ());
		ExpectSameState (router, timestamp + 10, 22222, 25000);
		assert (router.GetBufferLen () == second.size ());
		assert (std::memcmp (router.GetBuffer (), second.data (), second.size ()) == 0);

		// Signed body with a wrong netId is syntactically valid but not
		// suitable for this network. It must not evict the cached entry.
		auto wrongNetId = MakeSpec (timestamp + 30, "44444");
		wrongNetId.properties[1].second = std::to_string (i2p::context.GetNetID () + 1);
		const auto netIdBuffer = SignRouterInfo (keys, BuildBody (wrongNetId));
		assert (!router.Update (netIdBuffer.data (), netIdBuffer.size ()));
		ExpectSameState (router, timestamp + 10, 22222, 25000);
		assert (!router.HasForeignNetId ());

		// A signature valid under the cached key but over a different
		// identity prefix must not replace the cached descriptor bytes.
		auto mutatedIdentity = IdentityBuffer (keys);
		assert (!mutatedIdentity.empty ());
		mutatedIdentity[0] ^= 0x01;
		const auto badPrefix
			= SignRouterInfo (keys, BuildBody (MakeSpec (timestamp + 35, "55555", "OP")), &mutatedIdentity);
		assert (!router.Update (badPrefix.data (), badPrefix.size ()));
		assert (!router.IsUpdated ());
		ExpectSameState (router, timestamp + 10, 22222, 25000);
		assert (router.GetBufferLen () == second.size ());
		assert (std::memcmp (router.GetBuffer (), second.data (), second.size ()) == 0);

		// A signature-valid body whose only address is unusable must not be
		// treated as malformed: Java keeps a fresh zero-usable-address
		// RouterInfo storable-but-unselectable for 54 minutes (DB-119), so
		// Update() installs it and the entry simply stops being selectable.
		// A body that is genuinely malformed still has to leave the cached
		// snapshot untouched, which the duplicate-address-option case below
		// pins.
		RouterSpec empty;
		empty.timestamp = timestamp + 40;
		empty.properties = StandardProperties ();
		const auto emptyBuffer = SignRouterInfo (keys, BuildBody (empty));
		assert (router.Update (emptyBuffer.data (), emptyBuffer.size ()));
		assert (!router.IsUnreachable ());
		assert (!router.HasValidAddresses ());
		assert (router.GetSSU2V4Address () == nullptr);
		assert (!router.IsReachableBy (RouterInfo::eSSU2V4));
		assert (router.GetBufferLen () == emptyBuffer.size ());

		// Re-install the selectable snapshot, then verify that a body with a
		// duplicate address option is refused and leaves it intact.
		const auto restored = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp + 50, "22222", "OP")));
		assert (router.Update (restored.data (), restored.size ()));
		ExpectSameState (router, timestamp + 50, 22222, 25000);
		router.SetUpdated (false);
		auto duplicateOption = MakeSpec (timestamp + 60, "33333");
		duplicateOption.addresses[0].options.emplace_back ("v", "2");
		const auto malformedAddress = SignRouterInfo (keys, BuildBody (duplicateOption));
		assert (!router.Update (malformedAddress.data (), malformedAddress.size ()));
		assert (!router.IsUpdated ());
		ExpectSameState (router, timestamp + 50, 22222, 25000);
		assert (router.GetBufferLen () == restored.size ());
		assert (std::memcmp (router.GetBuffer (), restored.data (), restored.size ()) == 0);
	}

	// Signature/identity binding: a valid RouterInfo for another identity
	// and an oversized buffer are both refused.
	{
		const auto first = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo router (first.data (), first.size ());
		assert (!router.IsUnreachable ());

		auto otherKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto other = SignRouterInfo (otherKeys, BuildBody (MakeSpec (timestamp + 10, "22222")));
		assert (!router.Update (other.data (), other.size ()));
		ExpectSameState (router, timestamp, 12345, 25000);

		std::vector<uint8_t> oversized (MAX_RI_BUFFER_SIZE + 1, 0);
		assert (!router.Update (oversized.data (), oversized.size ()));
		assert (!router.Update (nullptr, 0));
		ExpectSameState (router, timestamp, 12345, 25000);

		// Flip one signature byte: verification fails and the old state
		// stays.
		auto tampered = first;
		assert (!tampered.empty ());
		tampered.at (tampered.size () - 1) ^= 0x01;
		assert (!router.Update (tampered.data (), tampered.size ()));
		ExpectSameState (router, timestamp, 12345, 25000);
	}

	// Buffer ownership: CopyBuffer() is a deep copy, GetSharedBuffer()
	// aliases the internal buffer, DeleteBuffer() releases it,
	// LoadBuffer() verifies a separate snapshot before installing
	// bytes for the same identity and signed timestamp.
	{
		const auto buffer = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo router (buffer.data (), buffer.size ());
		assert (!router.IsUnreachable ());

		auto shared = router.GetSharedBuffer ();
		assert (shared);
		assert (shared->data () == router.GetBuffer ());

		auto copy = router.CopyBuffer ();
		assert (copy);
		assert (copy != shared);
		assert (copy->GetBufferLen () == router.GetBufferLen ());
		assert (std::memcmp (copy->data (), router.GetBuffer (), router.GetBufferLen ()) == 0);
		copy->data ()[0] ^= 0xFF; // must not alias
		assert (router.GetBuffer ()[0] != copy->data ()[0]);

		i2p::test::TemporaryDirectory temporary;
		const auto path = temporary.Path () / "snapshot.dat";
		assert (router.SaveToFile (path.string ()));

		auto snapshot = router.GetSharedBuffer ();
		assert (snapshot && snapshot->GetBufferLen () == buffer.size ());
		router.DeleteBuffer ();
		assert (router.GetBuffer () == nullptr);
		assert (router.GetBufferLen () == 0);
		// A caller that took GetSharedBuffer() keeps a valid owned snapshot
		// after DeleteBuffer(); this is the invariant used by DatabaseStore
		// serialization.
		assert (snapshot->GetBufferLen () == buffer.size ());
		assert (snapshot->data () != nullptr);
		assert (router.GetSSU2V4Address () != nullptr); // parsed state remains

		const auto replacement = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp + 1, "22222")));
		assert (RouterInfo::SaveToFile (path.string (),
			std::make_shared<RouterInfo::Buffer> (replacement.data (), replacement.size ())));
		assert (!router.LoadBuffer (path.string ()) && !router.GetSharedBuffer ());
		ExpectSameState (router, timestamp, 12345, 25000);
		assert (RouterInfo::SaveToFile (path.string (), snapshot));
		assert (router.LoadBuffer (path.string ()) != nullptr);
		assert (router.GetBufferLen () == buffer.size ());
		assert (std::memcmp (router.GetBuffer (), buffer.data (), buffer.size ()) == 0);
		std::filesystem::remove (path);
	}

	// The cache artifact name is the identity hash of the bytes being
	// stored. A descriptor written under another router's name would be
	// classified as a foreign cache file by the loader, so the writer binds
	// the two and refuses a mismatched pair before touching the
	// filesystem (no data directory is configured in this test, which is
	// why only the refusal paths are exercised here).
	{
		const auto buffer = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		auto shared = std::make_shared<RouterInfo::Buffer> (buffer.data (), buffer.size ());
		assert (shared->GetBufferLen () == buffer.size ());
		const auto ownName = keys.GetPublic ()->GetIdentHash ().ToBase64 ();
		assert (ownName.size () == 44);

		auto otherKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		assert (otherKeys.GetPublic ());
		auto foreignName = otherKeys.GetPublic ()->GetIdentHash ().ToBase64 ();
		assert (foreignName != ownName);
		assert (!RouterInfo::SaveToArtifact (foreignName, shared)); // name of another identity
		assert (!RouterInfo::SaveToArtifact ("", shared));
		assert (!RouterInfo::SaveToArtifact (std::string (44, 'A'), shared)); // canonical shape, wrong hash
		assert (!RouterInfo::SaveToArtifact ("not-a-hash", shared));
		assert (!RouterInfo::SaveToArtifact (ownName, nullptr));
		assert (!RouterInfo::SaveToArtifact (ownName, std::make_shared<RouterInfo::Buffer> ()));
		assert (!RouterInfo::ReadFromArtifact ("not-a-hash"));
		assert (!RouterInfo::ReadFromArtifact (std::string (44, 'A')));
	}

	// File round-trip: the constructor now verifies the signature on load
	// (Java PersistentDataStore.readBytes(in, true)). A corrupted file
	// must be rejected instead of being inserted into the netDb.
	{
		const auto buffer = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo original (buffer.data (), buffer.size ());
		assert (!original.IsUnreachable ());

		i2p::test::TemporaryDirectory temporary;
		const auto path = temporary.Path () / "descriptor.dat";
		assert (original.SaveToFile (path.string ()));

		RouterInfo loaded (path.string ());
		assert (!loaded.IsUnreachable ());
		assert (loaded.GetIdentHash () == original.GetIdentHash ());
		ExpectSameState (loaded, timestamp, 12345, 25000);

		auto corrupted = buffer;
		assert (!corrupted.empty ());
		corrupted.at (corrupted.size () - 1) ^= 0x80;
		{
			std::ofstream out (path.string (), std::ofstream::binary | std::ofstream::trunc);
			assert (out.is_open ());
			out.write (reinterpret_cast<const char *> (corrupted.data ()), corrupted.size ());
		}
		RouterInfo bad (path.string ());
		assert (bad.IsUnreachable ());

		// Truncated files are rejected by the size check.
		{
			std::ofstream out (path.string (), std::ofstream::binary | std::ofstream::trunc);
			out.write (reinterpret_cast<const char *> (buffer.data ()), 20);
		}
		RouterInfo truncated (path.string ());
		assert (truncated.IsUnreachable ());
		std::filesystem::remove (path);
	}

	// Local published addresses must also reject IPv4-mapped/embedded IPv6
	// hosts instead of storing an unusable endpoint.
	for (const char * host : { "::ffff:8.8.8.8", "::192.0.2.1", "::ffff:0:192.0.2.1", "::ffff:808:808" })
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t iv[16] = { 0x22 };
		const uint8_t introKey[32] = { 0x33 };
		local.AddNTCP2Address (staticKey, iv, boost::asio::ip::make_address (host), 12345);
		assert (local.GetNTCP2V4Address () == nullptr);
		assert (local.GetNTCP2V6Address () == nullptr);
		local.AddSSU2Address (staticKey, introKey, boost::asio::ip::make_address (host), 12345);
		assert (local.GetSSU2V4Address () == nullptr);
		assert (local.GetSSU2V6Address () == nullptr);
		assert (!local.HasValidAddresses ());
	}

	// Local SSU2 Yggdrasil entries stay diagnostic-only: they are serialized
	// in the legacy slot but never count as eSSU2V6 or become selectable.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t introKey[32] = { 0x33 };
		local.AddSSU2Address (
			staticKey, introKey, boost::asio::ip::make_address ("0300::1"), 12350);
		assert (!local.IsSSU2V6 ());
		assert (!local.HasValidAddresses ());
		assert (local.SelectAddress (RouterInfo::eSSU2V6) == nullptr);
		assert (local.GetSSU2V6Address () == nullptr);
		auto addresses = local.GetAddresses ();
		assert (addresses && (*addresses)[RouterInfo::eSSU2V6Idx]);
		assert (local.GetDiagnosticSSU2V6Address () == (*addresses)[RouterInfo::eSSU2V6Idx]);
	}

	// Local generation: a firewalled NTCP2 address with caps "46" must
	// become two independent objects. Mutating the v4 endpoint must not
	// change the v6 endpoint. The serialized buffer must still contain
	// both families and the RouterAddress expiration must be big-endian.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t iv[16] = { 0x22 };
		local.AddNTCP2Address (staticKey, iv, 12345, RouterInfo::AddressCaps::eV4 | RouterInfo::AddressCaps::eV6);
		auto addresses = local.GetAddresses ();
		assert (addresses);
		auto v4 = (*addresses)[RouterInfo::eNTCP2V4Idx];
		auto v6 = (*addresses)[RouterInfo::eNTCP2V6Idx];
		assert (v4 && v6);
		assert (v4 != v6); // distinct per-family objects

		// A later v4 host update must not leak into the v6 slot.
		v4->host = boost::asio::ip::make_address ("8.8.4.4");
		assert (v6->host.is_unspecified ());
		assert (v6->IsV6 ());
		assert (!v6->IsV4 ());

		// The local writer emits the RouterAddress expiration as a 64-bit
		// big-endian value.
		const uint64_t date = 0x0102030405060708ULL;
		v4->date = date;

		local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
		local.SetProperty ("router.version", I2P_VERSION);
		local.SetProperty ("caps", "L");
		local.CreateBuffer (keys);
		auto buffer = local.GetSharedBuffer ();
		assert (buffer && buffer->GetBufferLen () > 0);

		RouterInfo parsed (buffer->data (), buffer->GetBufferLen ());
		assert (!parsed.IsUnreachable ());
		assert (parsed.GetVersion () == I2P_VERSION_NUMBER);
		assert (!parsed.HasForeignNetId ());
		assert (parsed.GetNTCP2V4Address () != nullptr);
		assert (parsed.GetNTCP2V6Address () != nullptr);
		assert (parsed.GetNTCP2V4Address ()->date == date);
		assert (parsed.GetNTCP2V6Address ()->IsV6 ());
		assert (!parsed.GetNTCP2V6Address ()->IsV4 ());
		// Firewalled addresses do not serialize host, but the v4 mutation
		// must not have turned the v6 entry into a v4 one.
		assert (parsed.GetNTCP2V4Address ()->IsV4 ());
		assert (parsed.GetNTCP2V6Address ()->host.is_unspecified ());

		// The two serialized NTCP2 entries are independent; the writer must
		// not drop the v6 address because of pointer equality anymore.
		assert (parsed.GetAddresses ());
	}

	// An unmodified dual-stack firewalled NTCP2 endpoint is still
	// serialized as one RouterAddress with caps "46" (the pre-split
	// bytes), even though the in-memory state uses two independent
	// objects.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t iv[16] = { 0x22 };
		local.AddNTCP2Address (staticKey, iv, 12345, RouterInfo::AddressCaps::eV4 | RouterInfo::AddressCaps::eV6);
		local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
		local.SetProperty ("router.version", "2.50.0");
		local.SetProperty ("caps", "L");
		local.CreateBuffer (keys);
		auto buffer = local.GetSharedBuffer ();
		assert (buffer && buffer->GetBufferLen () > 0);
		size_t ntcp2Entries = 0;
		// Length-prefixed transport-style string ("\5NTCP2"); an unanchored
		// "NTCP2" search could match random identity bytes.
		const char needle[] = "\x05"
							  "NTCP2";
		for (size_t i = 0; i + sizeof (needle) - 1 <= buffer->GetBufferLen (); i++)
			if (std::memcmp (buffer->data () + i, needle, sizeof (needle) - 1) == 0) ntcp2Entries++;
		assert (ntcp2Entries == 1);
		RouterInfo parsed (buffer->data (), buffer->GetBufferLen ());
		assert (!parsed.IsUnreachable ());
		assert (parsed.GetNTCP2V4Address () != nullptr);
		assert (parsed.GetNTCP2V6Address () != nullptr);
	}

	// Local SSU2 introducers: indices are limited to 0..2 and tag 0 is not
	// a valid introducer (Java UDPAddress requires tag > 0).
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t introKey[32] = { 0x22 };
		local.AddSSU2Address (staticKey, introKey, 12345, RouterInfo::AddressCaps::eV4);
		assert (local.GetSSU2V4Address () != nullptr);

		RouterInfo::Introducer introducer;
		introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600);
		introducer.iTag = 0;
		introducer.iH.Fill (0x10);
		assert (!local.AddSSU2Introducer (introducer, true));

		int accepted = 0;
		for (uint32_t i = 1; i <= MAX_RI_INTRODUCERS + 1; i++)
		{
			introducer.iTag = i;
			introducer.iH.Fill (static_cast<uint8_t> (0x10 + i));
			if (local.AddSSU2Introducer (introducer, true)) accepted++;
		}
		assert (accepted == MAX_RI_INTRODUCERS);
		auto address = local.GetSSU2V4Address ();
		assert (address);
		assert (address->ssu);
		assert (address->ssu->introducers.size () == MAX_RI_INTRODUCERS);
	}

	// A RouterInfo has exactly one trailing signature, and every reader
	// takes its length from the identity's own signing key type. A
	// router.keys file may carry an offline (transient) section of another
	// type, whose signer writes a different number of bytes; CreateBuffer()
	// must refuse that instead of writing past the fixed-size buffer and
	// publishing a descriptor no peer can verify.
	{
		const auto primarySignatureLen = keys.GetPublic ()->GetSignatureLen ();
		auto offlineKeys = keys.CreateOfflineKeys (
			SIGNING_KEY_TYPE_ECDSA_SHA512_P521, static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600));
		assert (offlineKeys.IsOfflineSignature ());
		assert (offlineKeys.GetSignatureLen () != primarySignatureLen);
		assert (offlineKeys.GetSignatureLen () > primarySignatureLen); // would overrun the slot

		// Round-trip through the wire layout a router.keys file uses, so the
		// test covers the parsed object and not only the generated one.
		std::vector<uint8_t> encoded (offlineKeys.GetFullLen ());
		assert (!encoded.empty ());
		assert (offlineKeys.ToBuffer (encoded.data (), encoded.size ()) == encoded.size ());
		PrivateKeys reloaded;
		assert (reloaded.FromBuffer (encoded.data (), encoded.size ()) == encoded.size ());
		assert (reloaded.IsOfflineSignature ());
		assert (reloaded.GetPublic ()->GetIdentHash () == keys.GetPublic ()->GetIdentHash ());

		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t iv[16] = { 0x22 };
		local.AddNTCP2Address (staticKey, iv, 12345, RouterInfo::AddressCaps::eV4);
		local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
		local.SetProperty ("router.version", "2.50.0");
		local.SetProperty ("caps", "L");

		// Nothing is installed by a refused signer.
		assert (!local.CreateBuffer (reloaded));
		assert (local.GetBufferLen () == 0);
		assert (local.GetBuffer () == nullptr);

		// The primary signer still produces a descriptor that a reader
		// accepts, and a later refusal leaves it byte-identical.
		assert (local.CreateBuffer (keys));
		const size_t goodLen = local.GetBufferLen ();
		assert (goodLen > 0);
		const uint64_t goodTimestamp = local.GetTimestamp ();
		{
			const auto buffer = local.GetSharedBuffer ();
			assert (buffer);
			RouterInfo parsed (buffer->data (), buffer->GetBufferLen ());
			assert (!parsed.IsUnreachable ());
			assert (parsed.GetIdentHash () == keys.GetPublic ()->GetIdentHash ());
		}
		assert (!local.CreateBuffer (reloaded));
		assert (local.GetBufferLen () == goodLen);
		assert (local.GetTimestamp () == goodTimestamp);
	}

	// Address snapshots are immutable: RouterInfo mutators copy-on-write
	// the container and address objects instead of modifying shared state.
	{
		const auto buffer = SignRouterInfo (keys, BuildBody (MakeSpec (timestamp, "12345")));
		RouterInfo router (buffer.data (), buffer.size ());
		assert (!router.IsUnreachable ());
		auto snapshot = router.GetAddresses ();
		assert (snapshot && (*snapshot)[RouterInfo::eSSU2V4Idx]);
		const auto original = (*snapshot)[RouterInfo::eSSU2V4Idx];
		const auto originalPort = original->port;
		const auto originalCaps = original->caps;
		router.RemoveSSU2Address (true);
		assert (router.GetSSU2V4Address () == nullptr);
		assert ((*snapshot)[RouterInfo::eSSU2V4Idx] == original);
		assert (original->port == originalPort && original->caps == originalCaps);

		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t introKey[32] = { 0x22 };
		router.AddSSU2Address (staticKey, introKey, 23456, RouterInfo::AddressCaps::eV4);
		auto current = router.GetAddresses ();
		assert (current && current != snapshot);
		assert ((*current)[RouterInfo::eSSU2V4Idx]);
		assert ((*current)[RouterInfo::eSSU2V4Idx]->port == 23456);
		assert ((*snapshot)[RouterInfo::eSSU2V4Idx] == original && original->port == originalPort);

		auto capsSnapshot = router.GetAddresses ();
		const auto beforeCaps = (*capsSnapshot)[RouterInfo::eSSU2V4Idx]->caps;
		router.SetUnreachableAddressesTransportCaps (0);
		assert ((*capsSnapshot)[RouterInfo::eSSU2V4Idx]->caps == beforeCaps);
		assert ((*router.GetAddresses ())[RouterInfo::eSSU2V4Idx]->caps != beforeCaps);
	}

	// Local SSU2 introducer updates use the same COW snapshot rule.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t introKey[32] = { 0x22 };
		local.AddSSU2Address (staticKey, introKey, 12345, RouterInfo::AddressCaps::eV4);
		auto before = local.GetAddresses ();
		auto beforeAddr = (*before)[RouterInfo::eSSU2V4Idx];
		assert (beforeAddr && beforeAddr->ssu);
		RouterInfo::Introducer introducer;
		introducer.iTag = 7;
		introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600);
		introducer.iH.Fill (0x33);
		assert (local.AddSSU2Introducer (introducer, true));
		assert (beforeAddr->ssu->GetNumIntroducers () == 0);
		auto after = local.GetAddresses ();
		assert (after && after != before);
		assert ((*after)[RouterInfo::eSSU2V4Idx] != beforeAddr);
		assert ((*after)[RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () == 1);
		{
			const auto added = (*after)[RouterInfo::eSSU2V4Idx]->ssu->GetIntroducers ();
			assert (added.size () == 1 && added[0].iTag == 7);
		}
		// Updating an introducer also installs a new COW snapshot and must not
		// hold the address lock while recomputing reachability.
		assert (local.UpdateSSU2Introducer (introducer.iH, true, 9, introducer.iExp + 1));
		auto updated = local.GetAddresses ();
		assert (updated && updated != after);
		{
			const auto original = (*after)[RouterInfo::eSSU2V4Idx]->ssu->GetIntroducers ();
			assert (original.size () == 1 && original[0].iTag == 7);
			const auto changed = (*updated)[RouterInfo::eSSU2V4Idx]->ssu->GetIntroducers ();
			assert (changed.size () == 1 && changed[0].iTag == 9);
		}
		auto retained = local.GetAddresses ();
		assert (local.RemoveSSU2Introducer (introducer.iH, true));
		{
			const auto retainedList = (*retained)[RouterInfo::eSSU2V4Idx]->ssu->GetIntroducers ();
			assert (retainedList.size () == 1 && retainedList[0].iTag == 9);
		}
		assert ((*local.GetAddresses ())[RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () == 0);
	}

	// Oversized properties fail CreateBuffer without advancing the
	// timestamp or replacing the previous signed buffer.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t iv[16] = { 0x22 };
		local.AddNTCP2Address (staticKey, iv, 12345, RouterInfo::AddressCaps::eV4);
		local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
		local.SetProperty ("router.version", "2.50.0");
		local.SetProperty ("caps", "L");
		assert (local.CreateBuffer (keys));
		const auto saved = local.GetSharedBuffer ();
		const auto savedTimestamp = local.GetTimestamp ();
		const size_t savedLen = local.GetBufferLen ();
		local.SetProperty ("oversized", std::string (256, 'x'));
		assert (!local.CreateBuffer (keys));
		assert (local.GetSharedBuffer () == saved);
		assert (local.GetTimestamp () == savedTimestamp);
		assert (local.GetBufferLen () == savedLen);
	}

	// Concurrent COW address updates and CreateBuffer keep every signer
	// snapshot internally consistent.
	{
		LocalRouterInfo local;
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t staticKey[32] = { 0x11 };
		const uint8_t introKey[32] = { 0x22 };
		local.AddSSU2Address (staticKey, introKey, 12345, RouterInfo::AddressCaps::eV4);
		local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
		local.SetProperty ("router.version", "2.50.0");
		local.SetProperty ("caps", "L");
		assert (local.CreateBuffer (keys));
		std::atomic<bool> failed { false };
		std::jthread signer (
			[&] ()
			{
				for (int i = 0; i < 64; i++)
					if (!local.CreateBuffer (keys)) failed.store (true, std::memory_order_relaxed);
			});
		std::jthread introducers (
			[&] ()
			{
				for (int i = 0; i < 64; i++)
				{
					RouterInfo::Introducer introducer;
					introducer.iTag = static_cast<uint32_t> (i + 1);
					introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600);
					introducer.iH.Fill (static_cast<uint8_t> (0x40 + i));
					if (!local.AddSSU2Introducer (introducer, true)) failed.store (true, std::memory_order_relaxed);
					auto snap = local.GetAddresses ();
					if (!snap || !(*snap)[RouterInfo::eSSU2V4Idx] || !(*snap)[RouterInfo::eSSU2V4Idx]->ssu)
						failed.store (true, std::memory_order_relaxed);
					if (!local.UpdateSSU2Introducer (introducer.iH, true, introducer.iTag + 100, introducer.iExp))
						failed.store (true, std::memory_order_relaxed);
					auto updated = local.GetAddresses ();
					if (!updated || !(*updated)[RouterInfo::eSSU2V4Idx] || !(*updated)[RouterInfo::eSSU2V4Idx]->ssu
						|| (*updated)[RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () != 1)
						failed.store (true, std::memory_order_relaxed);
					if (!local.RemoveSSU2Introducer (introducer.iH, true))
						failed.store (true, std::memory_order_relaxed);
				}
			});
		signer.join ();
		introducers.join ();
		assert (!failed.load ());
	}

	return 0;
}
