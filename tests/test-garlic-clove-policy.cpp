/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: garlic clove grammar and session concurrency.
 *
 * Checks the shared clove walker decision (deliver, skip a stale clove
 * and continue, skip a clove for another destination, stop on broken
 * framing), the clove-count bound, the destination-hash check, the
 * bounded clove replay filter, the per-thread HKDF context and the
 * serialized ElGamal wrapping path. No sockets and no sleeps are used;
 * the concurrency checks are deterministic and TSan-ready.
 *
 */

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "Crypto.h"
#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Garlic.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Tag.h"
#include "Timestamp.h"
#include "TunnelPool.h"

namespace
{
using namespace i2p;

void TestClassifyCloveMatrix ()
{
	using garlic::ClassifyGarlicClove;
	using garlic::GarlicCloveDisposition;

	// Broken framing stops the walk: the remaining payload cannot be
	// located.
	assert (ClassifyGarlicClove (false, true, true) == GarlicCloveDisposition::RejectMessage);
	assert (ClassifyGarlicClove (false, false, true) == GarlicCloveDisposition::RejectMessage);
	assert (ClassifyGarlicClove (false, true, false) == GarlicCloveDisposition::RejectMessage);

	// A well-framed stale clove is skipped and the walk continues with the
	// next clove of the same payload.
	assert (ClassifyGarlicClove (true, false, true) == GarlicCloveDisposition::SkipStale);
	// A clove addressed to another destination is skipped for the same
	// reason.
	assert (ClassifyGarlicClove (true, true, false) == GarlicCloveDisposition::SkipWrongDestination);
	// A well-framed, fresh, locally addressed clove is delivered.
	assert (ClassifyGarlicClove (true, true, true) == GarlicCloveDisposition::Deliver);
}

void TestCloveCountBound ()
{
	assert (!garlic::IsValidCloveCount (0));
	assert (garlic::IsValidCloveCount (1));
	assert (garlic::IsValidCloveCount (static_cast<unsigned int> (I2NP_MAX_CLOVES)));
	assert (!garlic::IsValidCloveCount (static_cast<unsigned int> (I2NP_MAX_CLOVES) + 1));
	assert (!garlic::IsValidCloveCount (255)); // one-byte count field
}

void TestCloveDestinationCheck ()
{
	uint8_t localBytes[i2p::data::IdentHash::len] = { };
	i2p::data::IdentHash local (localBytes);
	uint8_t same[i2p::data::IdentHash::len] = { };
	assert (garlic::IsCloveForDestination (same, local));
	uint8_t other[i2p::data::IdentHash::len] = { };
	other[i2p::data::IdentHash::len - 1] = 1;
	assert (!garlic::IsCloveForDestination (other, local));
	assert (!garlic::IsCloveForDestination (nullptr, local));
}

void TestCloveReplayFilterIsSeparated ()
{
	// A destination-scoped clove filter must not see a router-scoped key
	// as a duplicate even for identical message IDs and expirations.
	I2NPDuplicateFilter cloveFilter (8, 300);
	const uint64_t expiration = i2p::util::GetMillisecondsSinceEpoch ();
	const uint32_t routerKey = GetI2NPDuplicateKey (7, expiration, I2NP_DUPLICATE_SALT_ROUTER);
	const uint32_t cloveKey = GetI2NPDuplicateKey (7, expiration, I2NP_DUPLICATE_SALT_DESTINATION);
	assert (routerKey != cloveKey);
	assert (!cloveFilter.CheckAndInsert (cloveKey, 1000));
	assert (cloveFilter.CheckAndInsert (cloveKey, 1000));
	// The same ID with a different expiration is a different clove.
	assert (!cloveFilter.CheckAndInsert (
		GetI2NPDuplicateKey (7, expiration + 1000, I2NP_DUPLICATE_SALT_DESTINATION), 1000));
}

void TestThreadLocalHKDFContext ()
{
	// The provider derivation context is stateful and not reentrant. Every
	// thread must observe its own instance and produce the reference
	// output.
	constexpr int NUM_THREADS = 4;
	auto makeSalt = [] (int index)
	{
		std::array<uint8_t, 32> salt { };
		for (size_t i = 0; i < salt.size (); i++)
			salt[i] = (i == 0) ? static_cast<uint8_t> (index) : static_cast<uint8_t> (i + 1);
		return salt;
	};
	std::array<uint8_t, 32> key { };
	for (size_t i = 0; i < key.size (); i++) key[i] = static_cast<uint8_t> (0x80 + i);

	// Reference output per thread index, derived on the main thread.
	std::vector<std::array<uint8_t, 64>> reference (NUM_THREADS);
	for (int i = 0; i < NUM_THREADS; i++)
	{
		const auto salt = makeSalt (i);
		garlic::GetThreadLocalHKDFContext () (
			salt.data (), key.data (), key.size (), "RatchetTagSet", reference[i].data (), reference[i].size ());
	}
	// The main thread always sees the same context object.
	i2p::crypto::HKDFContext * mainContext = &garlic::GetThreadLocalHKDFContext ();
	assert (mainContext == &garlic::GetThreadLocalHKDFContext ());

	std::atomic<int> mismatches { 0 };
	std::vector<const void *> contexts (NUM_THREADS, nullptr);
	std::vector<std::thread> threads;
	for (int i = 0; i < NUM_THREADS; i++)
	{
		threads.emplace_back (
			[i, &reference, &mismatches, &contexts, &key, makeSalt] ()
			{
				i2p::crypto::HKDFContext & ctx = garlic::GetThreadLocalHKDFContext ();
				contexts[i] = &ctx;
				assert (&ctx == &garlic::GetThreadLocalHKDFContext ());
				const auto salt = makeSalt (i);
				// Several rounds so an unsynchronized shared context would
				// interleave its provider state across threads.
				for (int round = 0; round < 32; round++)
				{
					std::array<uint8_t, 64> out { };
					ctx (salt.data (), key.data (), key.size (), "RatchetTagSet", out.data (), out.size ());
					if (out != reference[i]) mismatches.fetch_add (1);
				}
			});
	}
	for (auto & t : threads) t.join ();
	assert (mismatches.load () == 0);
	assert (mainContext == &garlic::GetThreadLocalHKDFContext ());
	assert (contexts[0] != mainContext);
	for (int i = 0; i < NUM_THREADS; i++)
		for (int j = i + 1; j < NUM_THREADS; j++) assert (contexts[i] != contexts[j]);
}

void TestElGamalWrapIsSerialized ()
{
	// One session tag can be consumed exactly once. Concurrent wrapping on
	// the same session must therefore produce exactly one message and must
	// not corrupt the tag list, the CBC state or the IV.
	uint8_t sessionKey[32];
	for (int i = 0; i < 32; i++) sessionKey[i] = static_cast<uint8_t> (i * 3 + 1);
	uint8_t tagBytes[32];
	for (int i = 0; i < 32; i++) tagBytes[i] = static_cast<uint8_t> (0x40 + i);
	garlic::SessionTag tag (tagBytes);
	garlic::ElGamalAESSession session (sessionKey, tag);
	assert (session.GetNumOutgoingTags () == 1);

	const uint8_t payload[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
	auto msg = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x01020304);
	assert (msg);

	constexpr int NUM_THREADS = 4;
	std::atomic<int> wrapped { 0 };
	std::vector<std::thread> threads;
	for (int i = 0; i < NUM_THREADS; i++)
	{
		threads.emplace_back (
			[&session, &msg, &wrapped] ()
			{
				auto out = session.WrapSingleMessage (msg);
				if (out) wrapped.fetch_add (1);
			});
	}
	for (auto & t : threads) t.join ();
	assert (wrapped.load () == 1);
	assert (session.GetNumOutgoingTags () == 0);
}

void TestSecondWrapFailsClosed ()
{
	// A session whose only tag was consumed must not fall back to a shared
	// generator or emit a second message: without a destination the
	// ElGamal path is unavailable, so the wrap fails closed instead of
	// reusing state.
	uint8_t sessionKey[32] = { };
	uint8_t tagBytes[32] = { };
	garlic::SessionTag tag (tagBytes);
	garlic::ElGamalAESSession session (sessionKey, tag);
	const uint8_t payload[8] = { 0 };
	auto msg = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x05060708);
	assert (msg);
	assert (session.WrapSingleMessage (msg) != nullptr);
	assert (session.WrapSingleMessage (msg) == nullptr);
}

class OwnerLifetimeDestination final : public garlic::GarlicDestination
{
public:
	std::atomic<int> deliveredCloves { 0 };

	bool Decrypt (const uint8_t *, uint8_t *, i2p::data::CryptoKeyType) const override { return false; }
	std::shared_ptr<const i2p::data::IdentityEx> GetIdentity () const override { return nullptr; }
	std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return nullptr; }

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }
	bool HandleCloveI2NPMessage (i2p::I2NPMessageType, const uint8_t *, size_t, uint32_t,
		garlic::ECIESX25519AEADRatchetSession *) override
	{
		deliveredCloves.fetch_add (1, std::memory_order_relaxed);
		return false;
	}
};

std::vector<uint8_t> BuildSymmetricKeyMessage (
	const uint8_t * key, uint32_t msgID, uint64_t expirationSeconds, bool withDelay = false)
{
	std::vector<uint8_t> clove;
	clove.push_back (withDelay ? 0x10 : 0x00); // local delivery, optional delay
	if (withDelay) clove.insert (clove.end (), 4, 0);
	clove.push_back (static_cast<uint8_t> (eI2NPData));
	std::array<uint8_t, 4> encoded {};
	htobe32buf (encoded.data (), msgID);
	clove.insert (clove.end (), encoded.begin (), encoded.end ());
	htobe32buf (encoded.data (), static_cast<uint32_t> (expirationSeconds));
	clove.insert (clove.end (), encoded.begin (), encoded.end ());
	std::vector<uint8_t> plaintext (3 + clove.size ());
	plaintext[0] = i2p::garlic::eECIESx25519BlkGalicClove;
	htobe16buf (plaintext.data () + 1, static_cast<uint16_t> (clove.size ()));
	memcpy (plaintext.data () + 3, clove.data (), clove.size ());
	std::vector<uint8_t> msg (8 + plaintext.size () + 16);
	for (size_t i = 0; i < 8; i++) msg[i] = static_cast<uint8_t> (0xA0 + i);
	uint8_t nonce[12] = { };
	const bool encrypted = i2p::crypto::AEADChaCha20Poly1305 (
		plaintext.data (), plaintext.size (), msg.data (), 8, key, nonce,
		msg.data () + 8, plaintext.size () + 16, true);
	assert (encrypted);
	return msg;
}

void TestSymmetricKeyTagSetOwnerRetirement ()
{
	OwnerLifetimeDestination destination;
	uint8_t key[32];
	for (size_t i = 0; i < sizeof (key); i++) key[i] = static_cast<uint8_t> (0x30 + i);
	const uint32_t expiration
		= static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 60);
	auto tagset = std::make_shared<garlic::SymmetricKeyTagSet> (&destination, key);

	auto liveMessage = BuildSymmetricKeyMessage (key, 0x11111111, expiration);
	assert (tagset->HandleNextMessage (liveMessage.data (), liveMessage.size (), 0));
	assert (destination.deliveredCloves.load (std::memory_order_relaxed) == 1);

	// CleanUp retires the owner token. A parked tag set must not touch
	// the destination after retirement, while a tag set created after
	// cleanup still delivers.
	destination.CleanUp ();
	auto retiredMessage = BuildSymmetricKeyMessage (key, 0x22222222, expiration);
	assert (tagset->HandleNextMessage (retiredMessage.data (), retiredMessage.size (), 0));
	assert (destination.deliveredCloves.load (std::memory_order_relaxed) == 1);

	auto replacement = std::make_shared<garlic::SymmetricKeyTagSet> (&destination, key);
	auto restartedMessage = BuildSymmetricKeyMessage (key, 0x33333333, expiration);
	assert (replacement->HandleNextMessage (restartedMessage.data (), restartedMessage.size (), 0));
	assert (destination.deliveredCloves.load (std::memory_order_relaxed) == 2);
}

void TestECIESCloveDelayInstruction ()
{
	OwnerLifetimeDestination destination;
	uint8_t key[32];
	for (size_t i = 0; i < sizeof (key); i++) key[i] = static_cast<uint8_t> (0x60 + i);
	const uint32_t expiration
		= static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 60);
	auto tagset = std::make_shared<garlic::SymmetricKeyTagSet> (&destination, key);
	auto delayed = BuildSymmetricKeyMessage (key, 0x55555555, expiration, true);
	assert (tagset->HandleNextMessage (delayed.data (), delayed.size (), 0));
	assert (destination.deliveredCloves.load (std::memory_order_relaxed) == 1);
}

void TestECIESOwnerRetirementFailsClosed ()
{
	OwnerLifetimeDestination destination;
	auto session = std::make_shared<garlic::ECIESX25519AEADRatchetSession> (&destination, true);
	auto lease = session->GetOwner ();
	assert (lease && lease.get () == &destination);
	lease = garlic::GarlicOwnerLease { };
	destination.CleanUp ();
	assert (!session->GetOwner ());
	const uint8_t payload[8] = { 0 };
	auto msg = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x44444444);
	assert (msg);
	assert (session->WrapSingleMessage (msg) == nullptr);
}

void TestOwnerLifetimeAcrossCleanup ()
{
	OwnerLifetimeDestination destination;
	auto session = std::make_shared<garlic::ElGamalAESSession> (&destination, nullptr, 1, false);
	{
		auto owner = session->GetOwner ();
		assert (owner && owner.get () == &destination);
		assert (owner->GetNumTags () == 32);
	}
	assert (!session->IsTerminated ());
	auto lease = session->GetOwner ();
	assert (lease && lease.get () == &destination);

	std::atomic<bool> cleanupDone { false };
	std::thread cleanup (
		[&]
		{
			destination.CleanUp ();
			cleanupDone.store (true, std::memory_order_release);
		});
	// Wait until CleanUp() has retired the session's token. The held
	// lease keeps the non-shared owner active, so cleanup must stay
	// blocked until release.
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (session->GetOwner () && std::chrono::steady_clock::now () < deadline) std::this_thread::yield ();
	assert (!session->GetOwner ());
	assert (!cleanupDone.load (std::memory_order_acquire));
	assert (lease && lease.get () == &destination && lease->GetNumTags () == 32);
	lease = garlic::GarlicOwnerLease { };
	cleanup.join ();
	assert (cleanupDone.load (std::memory_order_acquire));
	assert (session->IsTerminated ());

	// CleanUp installs a fresh token so a restarted destination can
	// create working sessions again.
	auto replacement = std::make_shared<garlic::ElGamalAESSession> (&destination, nullptr, 1, false);
	auto replacementOwner = replacement->GetOwner ();
	assert (replacementOwner && replacementOwner.get () == &destination);
}

void TestSharedOwnerLeasePinsDestination ()
{
	static boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	auto session = std::make_shared<garlic::ElGamalAESSession> (destination.get (), nullptr, 1, false);
	auto lease = session->GetOwner ();
	assert (lease && lease.get () == destination.get ());
	std::weak_ptr<i2p::client::ClientDestination> weak = destination;
	destination.reset ();
	assert (!weak.expired ());
	lease = garlic::GarlicOwnerLease { };
	assert (weak.expired ());
	assert (!session->GetOwner ());
}
} // namespace

int main ()
{
	TestClassifyCloveMatrix ();
	TestCloveCountBound ();
	TestCloveDestinationCheck ();
	TestCloveReplayFilterIsSeparated ();
	TestThreadLocalHKDFContext ();
	TestElGamalWrapIsSerialized ();
	TestSecondWrapFailsClosed ();
	TestOwnerLifetimeAcrossCleanup ();
	TestSharedOwnerLeasePinsDestination ();
	TestSymmetricKeyTagSetOwnerRetirement ();
	TestECIESCloveDelayInstruction ();
	TestECIESOwnerRetirementFailsClosed ();
	return 0;
}
