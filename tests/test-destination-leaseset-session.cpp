/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Pins LeaseSet provenance, Meta reply handling and cache expiration.
 */

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <boost/asio.hpp>

#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "I2CP.h"
#include "LeaseSet.h"
#include "Timestamp.h"

namespace i2p::client
{
// Admit both kinds of waiter without running a tunnel or a floodfill.
struct LeaseSetLookupTestAccess
{
	static void Admit (
		LeaseSetDestination & destination, const data::IdentHash & key, int & direct, int & meta, int & legacy)
	{
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService ());
		request->requestComplete.push_back ({ [&direct] (auto) { ++direct; }, [&meta] { ++meta; } });
		request->requestComplete.push_back ({ [&legacy] (auto ls)
			{
				assert (!ls);
				++legacy;
			},
			{ } });
		assert (destination.m_LeaseSetRequests.emplace (key, request).second);
	}
};
}

namespace
{
std::vector<uint8_t> MakeMeta (const i2p::data::PrivateKeys & keys, uint32_t published)
{
	using namespace i2p::data;
	auto identity = keys.GetPublic ();
	const auto size = identity->GetFullLen ();
	// The signed prefix includes type 7. The store payload omits it.
	std::vector<uint8_t> body (1 + size + 8 + 2 + 1 + 40 + 1, 0);
	body[0] = NETDB_STORE_TYPE_META_LEASESET2;
	assert (identity->ToBuffer (body.data () + 1, size) == size);
	auto header = body.data () + 1 + size;
	htobe32buf (header, published);
	htobe16buf (header + 4, 300);
	header[10] = 1;
	auto entry = header + 11;
	std::memset (entry, 0x42, 32);
	entry[34] = NETDB_STORE_TYPE_STANDARD_LEASESET2;
	htobe32buf (entry + 36, published + 300);
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (body.data (), static_cast<int> (body.size ()), signature.data ()));
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, identity->GetIdentHash ().data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = body[0];
	payload.insert (payload.end (), body.begin () + 1, body.end ());
	payload.insert (payload.end (), signature.begin (), signature.end ());
	return payload;
}
class DestinationFixture : public i2p::client::ClientDestination
{
public:
	using ClientDestination::ClientDestination;
	void Store (const std::vector<uint8_t> & payload, i2p::garlic::ECIESX25519AEADRatchetSession * session)
	{
		assert (HandleCloveI2NPMessage (i2p::eI2NPDatabaseStore, payload.data (), payload.size (), 1, session));
	}
};

std::vector<uint8_t> MakeStore (const i2p::data::PrivateKeys & keys, uint64_t expiration)
{
	auto identity = keys.GetPublic ();
	std::vector<uint8_t> leaseSet (identity->GetFullLen ());
	assert (identity->ToBuffer (leaseSet.data (), leaseSet.size ()) == leaseSet.size ());
	const auto * encryptionKey = identity->GetEncryptionPublicKey ();
	leaseSet.insert (leaseSet.end (), encryptionKey, encryptionKey + 256);
	leaseSet.resize (leaseSet.size () + identity->GetSigningPublicKeyLen (), 0);
	leaseSet.push_back (1);
	leaseSet.resize (leaseSet.size () + i2p::data::IdentHash::len, 0x42);
	auto offset = leaseSet.size ();
	leaseSet.resize (offset + 12);
	htobe32buf (leaseSet.data () + offset, 37);
	htobe64buf (leaseSet.data () + offset + 4, expiration);
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (leaseSet.data (), static_cast<int> (leaseSet.size ()), signature.data ()));
	leaseSet.insert (leaseSet.end (), signature.begin (), signature.end ());
	i2p::data::LeaseSet parsed (leaseSet.data (), leaseSet.size ());
	assert (parsed.IsValid ());

	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (
		payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, identity->GetIdentHash ().data (), i2p::data::IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = i2p::data::NETDB_STORE_TYPE_LEASESET;
	payload.insert (payload.end (), leaseSet.begin (), leaseSet.end ());
	return payload;
}
}

int main ()
{
	using namespace i2p::data;
	boost::asio::io_context service;
	auto localKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto remoteKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<DestinationFixture> (service, localKeys, false);
	auto session = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (destination.get (), false);
	const auto & remote = remoteKeys.GetPublic ()->GetIdentHash ();
	const auto expires = i2p::util::GetMillisecondsSinceEpoch () + 300000;
	auto payload = MakeStore (remoteKeys, expires);

	static_assert (i2p::client::eI2CPMessageStatusMetaLeaseSet == 22);
	static_assert (i2p::client::eI2CPMessageStatusNoLeaseSet == 21);
	static_assert (i2p::client::eI2CPMessageStatusNoLocalTunnels == 16);
	const auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	int direct = 0, meta = 0, legacy = 0;
	i2p::client::LeaseSetLookupTestAccess::Admit (*destination, remote, direct, meta, legacy);
	const auto valid = MakeMeta (remoteKeys, now);
	auto corrupt = valid;
	const auto signatureSize = remoteKeys.GetSignatureLen ();
	assert (signatureSize && corrupt.size () > i2p::DATABASE_STORE_HEADER_SIZE + signatureSize);
	const auto signatureStart = corrupt.size () - signatureSize;
	corrupt.at (signatureStart) ^= 1;
	assert (corrupt.at (signatureStart) != valid.at (signatureStart));
	destination->Store (corrupt, nullptr);
	auto trailing = valid;
	trailing.push_back (0);
	destination->Store (trailing, nullptr);
	auto mismatch = MakeMeta (localKeys, now);
	std::memcpy (mismatch.data () + i2p::DATABASE_STORE_KEY_OFFSET, remote.data (), IdentHash::len);
	destination->Store (mismatch, nullptr);
	destination->Store (MakeMeta (remoteKeys, now - 900), nullptr);
	destination->Store (valid, session.get ());
	assert (direct == 0 && meta == 0 && legacy == 0);
	assert (!session->GetDestinationPtr ());
	destination->Store (valid, nullptr);
	destination->Store (valid, nullptr);
	assert (direct == 0 && meta == 1 && legacy == 1);
	assert (!destination->FindLeaseSet (remote));

	// Even a signature-valid LS1 cannot identify an ECIES session peer.
	destination->Store (payload, session.get ());
	assert (!destination->FindLeaseSet (remote));
	assert (!session->GetDestinationPtr ());

	// Ordinary LS1 delivery remains accepted for an ElGamal destination.
	destination->Store (payload, nullptr);
	auto cached = destination->FindLeaseSet (remote);
	assert (cached && cached->IsValid () && !cached->IsIncompatibleCrypto ());

	// A newer authenticated-session advertisement cannot replace it,
	// including when future DatabaseStore option bits are set.
	auto newer = MakeStore (remoteKeys, expires + 1000);
	newer[i2p::DATABASE_STORE_TYPE_OFFSET] |= 0x80;
	destination->Store (newer, session.get ());
	assert (destination->FindLeaseSet (remote) == cached);
	assert (!session->GetDestinationPtr ());

	// Explicit expiry avoids a timer-based fixture. The retained old
	// snapshot becomes expired without affecting a later publication.
	cached->ExpireLease ();
	assert (cached->IsExpired ());
	assert (!destination->FindLeaseSet (remote));
	destination->Store (newer, nullptr);
	auto successor = destination->FindLeaseSet (remote);
	assert (successor && successor != cached && !successor->IsExpired ());
	return 0;
}
