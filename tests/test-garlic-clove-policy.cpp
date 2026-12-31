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
 * serialized ElGamal wrapping path. Reply keys are checked across
 * service replacement, tag pressure and the in-memory storage snapshot.
 * No sockets and no sleeps are used;
 * the concurrency checks are deterministic and TSan-ready.
 *
 */

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "Crypto.h"
#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Garlic.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "LeaseSet.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "Tag.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelPool.h"

namespace i2p::garlic
{
struct RatchetTagPublicationTestAccess
{
	static void CheckStaleRegistration (GarlicDestination & destination, const std::shared_ptr<const void> & oldRun)
	{
		auto session = std::make_shared<ElGamalAESSession> (&destination, nullptr, 1, false);
		std::lock_guard lock (session->m_StateMutex);
		ElGamalAESSession::PreparedPayload prepared;
		prepared.owner = session->GetOwner ();
		prepared.replyRun = oldRun;
		prepared.replyKey.Fill (0x71);
		prepared.replyTag.Fill (0x72);
		prepared.msgID = 73;
		prepared.statusClove = true;
		prepared.tags = std::make_unique<ElGamalAESSession::UnconfirmedTags> (1);
		assert (!session->CommitPreparedPayload (prepared));
		assert (!session->m_UnconfirmedTagsMsgs.contains (prepared.msgID));
		assert (!destination.HasDeliveryStatusToken (prepared.msgID));
		assert (!destination.GetNumIncomingTags ());
	}

	static void CheckStorageSnapshot (GarlicDestination & destination)
	{
		std::vector<uint8_t> records;
		destination.CollectPersistentTags (records);
		assert (records.empty ());
		const auto created = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		const std::array<uint8_t, 32> tag { 0x35 }, key { 0x36 };
		const SessionTag negotiated (tag.data (), created);
		{
			std::lock_guard<std::mutex> l (destination.m_TagsMutex);
			assert (destination.m_Tags.emplace (negotiated, std::make_shared<AESDecryption> (key.data ())).second);
		}
		destination.CollectPersistentTags (records);
		assert (records.size () == 68);
		assert (!std::memcmp (records.data (), &created, sizeof (created)));
		assert (!std::memcmp (records.data () + 4, tag.data (), tag.size ()));
		assert (!std::memcmp (records.data () + 36, key.data (), key.size ()));
		OPENSSL_cleanse (records.data (), records.size ());
		std::lock_guard<std::mutex> l (destination.m_TagsMutex);
		assert (destination.m_Tags.erase (negotiated) == 1);
	}

	static void AddIncomingTag (GarlicDestination & destination, const uint8_t * key, const uint8_t * tag)
	{
		const auto created = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		const SessionTag sessionTag (tag, created);
		std::lock_guard<std::mutex> l (destination.m_TagsMutex);
		assert (destination.m_Tags.emplace (sessionTag, std::make_shared<AESDecryption> (key)).second);
	}
};

struct RatchetKeyTransactionTestAccess
{
	static uint32_t CompactGarlicCloveExpirationSeconds (
		ECIESX25519AEADRatchetSession & session, const std::shared_ptr<const I2NPMessage> & msg, bool alwaysLocal)
	{
		std::array<uint8_t, 256> buf { };
		const auto written = session.CreateGarlicClove (msg, buf.data (), buf.size (), alwaysLocal);
		assert (written >= 13);
		return bufbe32toh (buf.data () + 9);
	}

	static uint32_t CompactLeaseSetCloveExpirationSeconds (ECIESX25519AEADRatchetSession & session,
		const std::shared_ptr<const i2p::data::LocalLeaseSet> & leaseSet, uint64_t ts)
	{
		std::array<uint8_t, 1024> buf { };
		const auto written = session.CreateLeaseSetClove (leaseSet, ts, buf.data (), buf.size ());
		assert (written >= 13);
		return bufbe32toh (buf.data () + 9);
	}
};
}

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void Initialize (const data::PrivateKeys & keys)
	{
		assert (keys.GetPublic ());
		context.m_Keys = keys;
		context.GetRouterInfo ().SetRouterIdentity (context.m_Keys.GetPublic ());
		assert (context.GetIdentity () && context.GetIdentHash () == context.GetRouterInfo ().GetIdentHash ());
	}

	static void WithdrawKeys ()
	{
		context.m_Keys = data::PrivateKeys { };
	}
};

namespace data
{
struct NetDbLifecycleTestAccess
{
	static void OpenAdmission (NetDb & database)
	{
		std::lock_guard lock (database.m_QueueAdmissionMutex);
		database.m_AcceptMessages = true;
	}
	static std::list<std::shared_ptr<const I2NPMessage>> Drain (NetDb & database)
	{
		std::list<std::shared_ptr<const I2NPMessage>> queued;
		database.m_Queue.GetWholeQueue (queued);
		return queued;
	}
};
}

namespace tunnel
{
struct TunnelPoolTestAccess
{
	static void AddOutbound (TunnelPool & pool, std::shared_ptr<OutboundTunnel> tunnel)
	{
		std::lock_guard lock (pool.m_OutboundTunnelsMutex);
		pool.m_OutboundTunnels.insert (std::move (tunnel));
	}
};
}
}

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
	const auto length = msg->len;
	msg->len = msg->offset + I2NP_HEADER_SIZE - 1;
	assert (!session.WrapSingleMessage (msg));
	assert (session.GetNumOutgoingTags () == 1);
	assert (!garlic::WrapECIESX25519Message (msg, sessionKey, 1));
	assert (!garlic::WrapECIESX25519MessageForRouter (msg, sessionKey));
	msg->len = length;
	assert (session.WrapSingleMessage (msg) != nullptr);
	assert (session.WrapSingleMessage (msg) == nullptr);
}

class OwnerLifetimeDestination final : public garlic::GarlicDestination
{
public:
	std::atomic<int> deliveredCloves { 0 };
	std::shared_ptr<const void> run;
	std::shared_ptr<const void> ReplyKeyGeneration () const override { return run; }

	bool Decrypt (const uint8_t *, uint8_t *, i2p::data::CryptoKeyType) const override { return false; }
	std::shared_ptr<const i2p::data::IdentityEx> GetIdentity () const override { return nullptr; }
	std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return nullptr; }

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { deliveredCloves.fetch_add (1); }
	bool HandleCloveI2NPMessage (
		i2p::I2NPMessageType, const uint8_t *, size_t, uint32_t, garlic::ECIESX25519AEADRatchetSession *) override
	{
		deliveredCloves.fetch_add (1, std::memory_order_relaxed);
		return false;
	}
};

class RouterCloveDestination final : public garlic::GarlicDestination
{
public:
	struct Delivered
	{
		i2p::I2NPMessageType typeID;
		uint32_t msgID;
		std::optional<uint64_t> expiration;
		std::vector<uint8_t> payload;
	};

	std::shared_ptr<const void> run = std::make_shared<const int> (1);
	std::vector<Delivered> delivered;
	std::shared_ptr<const i2p::data::IdentityEx> identity;
	std::shared_ptr<i2p::tunnel::TunnelPool> pool;

	std::shared_ptr<const void> ReplyKeyGeneration () const override { return run; }
	bool Decrypt (const uint8_t *, uint8_t *, i2p::data::CryptoKeyType) const override { return false; }
	std::shared_ptr<const i2p::data::IdentityEx> GetIdentity () const override { return identity; }
	std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return pool; }

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }
	bool HandleCloveI2NPMessage (i2p::I2NPMessageType typeID, const uint8_t * payload, size_t len, uint32_t msgID,
		garlic::ECIESX25519AEADRatchetSession *) override
	{
		delivered.push_back (
			Delivered { typeID, msgID, i2p::GetCurrentI2NPCloveExpiration (),
				std::vector<uint8_t> (payload, payload + len) });
		return true;
	}
};

class CaptureOutboundTunnel final : public tunnel::OutboundTunnel
{
public:
	struct Block
	{
		tunnel::TunnelDeliveryType deliveryType;
		i2p::data::IdentHash hash;
		uint32_t tunnelID;
		std::shared_ptr<I2NPMessage> data;
	};

	CaptureOutboundTunnel ()
		: tunnel::OutboundTunnel (std::make_shared<tunnel::ZeroHopsTunnelConfig> ())
	{
		SetState (tunnel::eTunnelStateEstablished);
	}

	void SendTunnelDataMsgs (const std::vector<tunnel::TunnelMessageBlock> & msgs) override
	{
		std::lock_guard lock (m_Mutex);
		for (const auto & msg : msgs)
			if (msg.data)
				m_Captured.push_back (Block { msg.deliveryType, msg.hash, msg.tunnelID, msg.data });
	}

	std::vector<Block> Captured () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Captured;
	}

	void Clear ()
	{
		std::lock_guard lock (m_Mutex);
		m_Captured.clear ();
	}

private:
	mutable std::mutex m_Mutex;
	std::vector<Block> m_Captured;
};

void TestReplyKeyGenerations ()
{
	OwnerLifetimeDestination destination;
	const std::array<uint8_t, 32> key { 0x31 }, tag { 0x32 };
	const garlic::SessionTag aesTag (tag.data ());
	uint32_t id = 0x17350000;
	auto admit = [&]
	{
		auto run = destination.ReplyKeyGeneration ();
		assert (run);
		assert (destination.AddSessionKey (key.data (), aesTag, run));
		assert (destination.AddECIESx25519Key (key.data (), 17, run));
	};
	auto receive = [&]
	{
		const uint8_t payload[] { 0x73, 0x74 };
		garlic::ElGamalAESSession aes (key.data (), aesTag);
		auto first = aes.WrapSingleMessage (CreateI2NPMessage (eI2NPData, payload, sizeof (payload), ++id));
		auto second = garlic::WrapECIESX25519Message (
			CreateI2NPMessage (eI2NPData, payload, sizeof (payload), ++id), key.data (), 17);
		assert (first && second);
		destination.ProcessGarlicMessage (first);
		destination.ProcessGarlicMessage (second);
		assert (!destination.GetNumIncomingTags () && !destination.GetNumIncomingECIESx25519Tags ());
	};
	destination.run = std::make_shared<const int> (1);
	admit ();
	garlic::RatchetTagPublicationTestAccess::CheckStorageSnapshot (destination);
	// A posted callback may still hold the old service after replacement.
	const auto previous = destination.run;
	destination.run = std::make_shared<const int> (2);
	receive ();
	assert (!destination.deliveredCloves.load ());
	garlic::RatchetTagPublicationTestAccess::CheckStaleRegistration (destination, previous);
	admit ();
	receive ();
	assert (destination.deliveredCloves.load () == 2);
	admit ();
	std::weak_ptr<const void> retired = destination.run;
	destination.run.reset ();
	assert (retired.expired ());
	receive ();
	assert (destination.deliveredCloves.load () == 2);
	destination.run = std::make_shared<const int> (3);
	assert (!destination.AddSessionKey (key.data (), aesTag, previous));
	assert (!destination.AddECIESx25519Key (key.data (), 17, previous));
	admit ();
	destination.run.reset ();
	destination.CleanupExpiredTags ();
	assert (!destination.GetNumIncomingTags () && !destination.GetNumIncomingECIESx25519Tags ());
}

void TestReplyKeyCapacity ()
{
	OwnerLifetimeDestination destination;
	destination.run = std::make_shared<const int> (1);
	const std::array<uint8_t, 32> key { 0x41 }, root { 0x42 };
	constexpr uint64_t limit = 8192;
	for (uint64_t tag = 1; tag <= limit; ++tag)
		assert (destination.AddECIESx25519Key (key.data (), tag, destination.run));
	assert (!destination.AddECIESx25519Key (key.data (), limit + 1, destination.run));
	auto session = std::make_shared<garlic::ECIESX25519AEADRatchetSession> (&destination, false);
	auto window = std::make_shared<garlic::ReceiveRatchetTagSet> (session);
	assert (window->DHInitialize (root.data (), key.data ()));
	assert (window->NextSessionTagRatchet ());
	assert (!destination.AddECIESx25519SessionNextTag (window));
	assert (destination.GetNumIncomingECIESx25519Tags () == limit);
	const uint8_t payload[] { 0x51 };
	auto reply = garlic::WrapECIESX25519Message (
		CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x17360001), key.data (), 1);
	assert (reply);
	destination.ProcessGarlicMessage (reply);
	assert (destination.deliveredCloves.load () == 1);
	assert (destination.AddECIESx25519SessionNextTag (window));
	assert (!destination.AddECIESx25519SessionNextTag (window));
	assert (window->GetNextIndex () == 1);
	assert (destination.AddECIESx25519Key (key.data (), limit + 1, destination.run));
	assert (destination.GetNumIncomingECIESx25519Tags () == limit);
	destination.run = std::make_shared<const int> (2);
	assert (destination.AddECIESx25519Key (key.data (), limit + 2, destination.run));
	assert (destination.GetNumIncomingECIESx25519Tags () == 1);
}

std::vector<uint8_t> BuildSymmetricKeyCloveMessage (const uint8_t * key, uint32_t msgID, uint64_t expirationSeconds,
	uint8_t flag, const std::vector<uint8_t> & instructionFields, i2p::I2NPMessageType typeID = i2p::eI2NPData,
	const std::vector<uint8_t> & body = { }, uint64_t symmetricTag = 0)
{
	std::vector<uint8_t> clove;
	clove.push_back (flag);
	clove.insert (clove.end (), instructionFields.begin (), instructionFields.end ());
	if (flag & 0x10) clove.insert (clove.end (), 4, 0); // delivery delay, unused
	clove.push_back (static_cast<uint8_t> (typeID));
	std::array<uint8_t, 4> encoded { };
	htobe32buf (encoded.data (), msgID);
	clove.insert (clove.end (), encoded.begin (), encoded.end ());
	htobe32buf (encoded.data (), static_cast<uint32_t> (expirationSeconds));
	clove.insert (clove.end (), encoded.begin (), encoded.end ());
	clove.insert (clove.end (), body.begin (), body.end ());
	std::vector<uint8_t> plaintext (3 + clove.size ());
	plaintext[0] = i2p::garlic::eECIESx25519BlkGalicClove;
	htobe16buf (plaintext.data () + 1, static_cast<uint16_t> (clove.size ()));
	memcpy (plaintext.data () + 3, clove.data (), clove.size ());
	std::vector<uint8_t> msg (8 + plaintext.size () + 16);
	if (symmetricTag)
		memcpy (msg.data (), &symmetricTag, sizeof (symmetricTag));
	else
		for (size_t i = 0; i < 8; i++) msg[i] = static_cast<uint8_t> (0xA0 + i);
	uint8_t nonce[12] = { };
	const bool encrypted = i2p::crypto::AEADChaCha20Poly1305 (plaintext.data (), plaintext.size (), msg.data (), 8, key,
		nonce, msg.data () + 8, plaintext.size () + 16, true);
	assert (encrypted);
	return msg;
}

std::vector<uint8_t> BuildSymmetricKeyMessage (
	const uint8_t * key, uint32_t msgID, uint64_t expirationSeconds, bool withDelay = false)
{
	return BuildSymmetricKeyCloveMessage (
		key, msgID, expirationSeconds, withDelay ? 0x10 : 0x00, { }, i2p::eI2NPData, { });
}

std::shared_ptr<I2NPMessage> BuildGarlicEnvelope (
	const std::vector<uint8_t> & symmetricMessage, uint32_t msgID, bool fromTunnel)
{
	std::vector<uint8_t> payload (4 + symmetricMessage.size ());
	htobe32buf (payload.data (), static_cast<uint32_t> (symmetricMessage.size ()));
	memcpy (payload.data () + 4, symmetricMessage.data (), symmetricMessage.size ());
	auto msg = CreateI2NPMessage (eI2NPGarlic, payload.data (), payload.size (), msgID);
	assert (msg);
	msg->fromTunnel = fromTunnel;
	return msg;
}

std::shared_ptr<I2NPMessage> BuildElGamalRouterCloveEnvelope (const uint8_t * sessionKey, const uint8_t * tag,
	const uint8_t * routerHash, std::shared_ptr<I2NPMessage> innerMsg, uint32_t cloveID,
	uint64_t cloveExpiration, bool fromTunnel)
{
	assert (sessionKey && tag && routerHash && innerMsg);
	std::vector<uint8_t> clove;
	clove.push_back (static_cast<uint8_t> (garlic::eGarlicDeliveryTypeRouter << 5));
	clove.insert (clove.end (), routerHash, routerHash + i2p::data::IdentHash::len);
	clove.insert (clove.end (), innerMsg->GetBuffer (), innerMsg->GetBuffer () + innerMsg->GetLength ());
	std::array<uint8_t, 4> encoded4 { };
	htobe32buf (encoded4.data (), cloveID);
	clove.insert (clove.end (), encoded4.begin (), encoded4.end ());
	std::array<uint8_t, 8> encoded8 { };
	htobe64buf (encoded8.data (), cloveExpiration);
	clove.insert (clove.end (), encoded8.begin (), encoded8.end ());
	clove.insert (clove.end (), 3, 0); // certificate

	std::vector<uint8_t> garlicPayload;
	garlicPayload.push_back (1); // one clove
	garlicPayload.insert (garlicPayload.end (), clove.begin (), clove.end ());

	constexpr size_t blockHeader = 2 + 4 + 32 + 1;
	std::vector<uint8_t> plaintext (blockHeader + garlicPayload.size (), 0);
	htobe16buf (plaintext.data (), 0); // no announced tags
	htobe32buf (plaintext.data () + 2, static_cast<uint32_t> (garlicPayload.size ()));
	assert (SHA256 (garlicPayload.data (), garlicPayload.size (), plaintext.data () + 6));
	plaintext[38] = 0; // no rekey flag
	memcpy (plaintext.data () + 39, garlicPayload.data (), garlicPayload.size ());
	const size_t padded = (plaintext.size () + 15) & ~size_t (15);
	plaintext.resize (padded, 0);

	uint8_t iv[32];
	assert (SHA256 (tag, 32, iv));
	std::vector<uint8_t> ciphertext (plaintext.size ());
	i2p::crypto::CBCEncryption encryption;
	encryption.SetKey (sessionKey);
	assert (encryption.EncryptChecked (plaintext.data (), plaintext.size (), iv, ciphertext.data ()));

	std::vector<uint8_t> payload (4 + 32 + ciphertext.size ());
	htobe32buf (payload.data (), static_cast<uint32_t> (32 + ciphertext.size ()));
	memcpy (payload.data () + 4, tag, 32);
	memcpy (payload.data () + 36, ciphertext.data (), ciphertext.size ());
	auto outer = CreateI2NPMessage (
		eI2NPGarlic, payload.data (), payload.size (), innerMsg->GetMsgID () ^ 0x51000000);
	assert (outer);
	outer->fromTunnel = fromTunnel;
	return outer;
}

void TestSymmetricKeyTagSetOwnerRetirement ()
{
	OwnerLifetimeDestination destination;
	uint8_t key[32];
	for (size_t i = 0; i < sizeof (key); i++) key[i] = static_cast<uint8_t> (0x30 + i);
	const uint32_t expiration = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 60);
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
	const uint32_t expiration = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 60);
	auto tagset = std::make_shared<garlic::SymmetricKeyTagSet> (&destination, key);
	auto delayed = BuildSymmetricKeyMessage (key, 0x55555555, expiration, true);
	assert (tagset->HandleNextMessage (delayed.data (), delayed.size (), 0));
	assert (destination.deliveredCloves.load (std::memory_order_relaxed) == 1);
}

void TestECIESCloveExpirationAndRouterDelivery ()
{
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::RouterPublicationTestAccess::Initialize (keys);
	const auto localHash = i2p::context.GetIdentHash ();
	std::vector<uint8_t> localRouterFields (localHash.data (), localHash.data () + localHash.len);
	std::vector<uint8_t> remoteRouterFields = localRouterFields;
	remoteRouterFields[0] ^= 0x01;
	const i2p::data::IdentHash remoteHash (remoteRouterFields.data ());
	assert (remoteRouterFields != localRouterFields);

	uint8_t key[32];
	for (size_t i = 0; i < sizeof (key); i++) key[i] = static_cast<uint8_t> (0x70 + i);
	const auto nowSeconds = i2p::util::GetSecondsSinceEpoch ();
	const uint32_t expirationSeconds = static_cast<uint32_t> (nowSeconds + 60);
	const uint64_t expectedExpiration = i2p::GetCompactI2NPExpiration (expirationSeconds);
	const uint32_t oldExpirationSeconds = static_cast<uint32_t> (nowSeconds - 70);
	const uint64_t oldExpiration = i2p::GetCompactI2NPExpiration (oldExpirationSeconds);
	assert (i2p::IsFreshI2NPExpiration (oldExpiration, i2p::util::GetMillisecondsSinceEpoch ()));

	RouterCloveDestination destination;
	destination.identity = i2p::context.GetIdentity ();
	auto capture = std::make_shared<CaptureOutboundTunnel> ();
	destination.pool = std::make_shared<i2p::tunnel::TunnelPool> (1, 1, 1, 1, 0, 0, false);
	i2p::tunnel::TunnelPoolTestAccess::AddOutbound (*destination.pool, capture);

	uint64_t nextTag = 0x7100000000000001ULL;
	auto deliverGarlic = [&] (uint32_t cloveMsgID, uint64_t expirationSecondsValue, uint8_t flag,
							  const std::vector<uint8_t> & fields, I2NPMessageType typeID,
							  const std::vector<uint8_t> & body, bool fromTunnel)
	{
		const uint64_t tag = nextTag++;
		auto raw = BuildSymmetricKeyCloveMessage (
			key, cloveMsgID, expirationSecondsValue, flag, fields, typeID, body, tag);
		assert (destination.AddECIESx25519Key (key, tag, destination.run));
		destination.ProcessGarlicMessage (BuildGarlicEnvelope (raw, cloveMsgID ^ 0x40000000, fromTunnel));
	};
	const uint8_t routerFlag = static_cast<uint8_t> (garlic::eGarlicDeliveryTypeRouter << 5);
	const uint8_t destinationFlag = static_cast<uint8_t> (garlic::eGarlicDeliveryTypeDestination << 5);
	const uint8_t tunnelFlag = static_cast<uint8_t> (garlic::eGarlicDeliveryTypeTunnel << 5);

	struct ForwardCapture
	{
		i2p::data::IdentHash target;
		uint32_t tunnelID;
		i2p::I2NPCloveForwardPath path;
		uint64_t expiration;
		uint8_t typeID;
		uint32_t msgID;
	};
	std::vector<ForwardCapture> forwards;
	auto observeForwards = [&] (auto && action)
	{
		i2p::I2NPCloveForwardObserverScope observer (
			[&] (const i2p::I2NPCloveForwardEvent & event)
			{
				assert (event.targetHash && event.message);
				forwards.push_back (ForwardCapture { i2p::data::IdentHash (event.targetHash), event.targetTunnel,
					event.path, event.message->GetExpiration (), event.message->GetTypeID (),
					event.message->GetMsgID () });
			});
		action ();
	};

	// LOCAL delivery preserves Java's compact seconds * 1000 + 500
	// expiration in the handler scope and passes the body unchanged.
	const std::vector<uint8_t> localBody { 1, 2, 3 };
	deliverGarlic (0x60000001, expirationSeconds, 0x00, { }, i2p::eI2NPData, localBody, false);
	assert (destination.delivered.size () == 1);
	assert (destination.delivered.back ().typeID == i2p::eI2NPData);
	assert (destination.delivered.back ().msgID == 0x60000001);
	assert (destination.delivered.back ().expiration == expectedExpiration);
	assert (destination.delivered.back ().payload == localBody);

	// A 70 s old but still fresh LOCAL clove is delivered with its original
	// expiration, not the tunnel-forwarding extension.
	destination.delivered.clear ();
	deliverGarlic (0x6000001C, oldExpirationSeconds, 0x00, { }, i2p::eI2NPData, { 0x21 }, false);
	assert (destination.delivered.size () == 1);
	assert (destination.delivered.back ().expiration == oldExpiration);

	// DatabaseSearchReply remains an allowed local clove.
	destination.delivered.clear ();
	deliverGarlic (0x60000002, expirationSeconds, 0x00, { }, i2p::eI2NPDatabaseSearchReply, { 0x44 }, false);
	assert (destination.delivered.size () == 1);
	assert (destination.delivered.back ().typeID == i2p::eI2NPDatabaseSearchReply);
	assert (destination.delivered.back ().expiration == expectedExpiration);

	// ROUTER targeting the local router delivers an allowed type locally
	// through the clove handler, including the optional delay instruction.
	destination.delivered.clear ();
	const std::vector<uint8_t> routerBody { 9, 8, 7 };
	deliverGarlic (0x60000003, expirationSeconds, routerFlag | 0x10, localRouterFields,
		i2p::eI2NPDeliveryStatus, routerBody, false);
	assert (destination.delivered.size () == 1);
	assert (destination.delivered.back ().typeID == i2p::eI2NPDeliveryStatus);
	assert (destination.delivered.back ().msgID == 0x60000003);
	assert (destination.delivered.back ().expiration == expectedExpiration);
	assert (destination.delivered.back ().payload == routerBody);

	// DatabaseSearchReply is also accepted through a local ROUTER clove.
	destination.delivered.clear ();
	deliverGarlic (0x6000000B, expirationSeconds, routerFlag, localRouterFields,
		i2p::eI2NPDatabaseSearchReply, { 0x45 }, false);
	assert (destination.delivered.size () == 1);
	assert (destination.delivered.back ().typeID == i2p::eI2NPDatabaseSearchReply);
	assert (destination.delivered.back ().expiration == expectedExpiration);

	// DataMessage and DatabaseLookup are discarded for ROUTER dispatch even
	// when the target is the local router, before the clove handler.
	destination.delivered.clear ();
	const uint64_t disallowedBefore = i2p::GetI2NPDispatchCounters ().disallowedCloveType.load ();
	deliverGarlic (0x60000010, expirationSeconds, routerFlag, localRouterFields, i2p::eI2NPData, { 0x10 }, false);
	deliverGarlic (0x60000011, expirationSeconds, routerFlag, localRouterFields, i2p::eI2NPDatabaseLookup,
		std::vector<uint8_t> (67, 0), false);
	assert (destination.delivered.empty ());
	assert (i2p::GetI2NPDispatchCounters ().disallowedCloveType.load () == disallowedBefore + 2);

	// ROUTER targeting another router forwards an allowed type directly
	// with its original expiration when the enclosing garlic was direct.
	destination.delivered.clear ();
	forwards.clear ();
	observeForwards (
		[&]
		{
			deliverGarlic (0x60000004, expirationSeconds, routerFlag, remoteRouterFields,
				i2p::eI2NPDeliveryStatus, { 0x11 }, false);
		});
	assert (destination.delivered.empty ());
	assert (capture->Captured ().empty ());
	assert (forwards.size () == 1);
	assert (forwards.back ().target == remoteHash && forwards.back ().tunnelID == 0);
	assert (forwards.back ().path == i2p::I2NPCloveForwardPath::Direct);
	assert (forwards.back ().typeID == i2p::eI2NPDeliveryStatus);
	assert (forwards.back ().msgID == 0x60000004);
	assert (forwards.back ().expiration == expectedExpiration);

	// A 70 s old direct ROUTER clove keeps its original expiration on the
	// direct path as well.
	forwards.clear ();
	observeForwards (
		[&]
		{
			deliverGarlic (0x6000001D, oldExpirationSeconds, routerFlag, remoteRouterFields,
				i2p::eI2NPDeliveryStatus, { 0x22 }, false);
		});
	assert (forwards.size () == 1 && forwards.back ().expiration == oldExpiration);

	// Direct ROUTER disallowed types never reach transport forwarding.
	forwards.clear ();
	const uint64_t disallowedDirectBefore = i2p::GetI2NPDispatchCounters ().disallowedCloveType.load ();
	observeForwards (
		[&]
		{
			deliverGarlic (0x60000012, expirationSeconds, routerFlag, remoteRouterFields, i2p::eI2NPData,
				{ 0x12 }, false);
			deliverGarlic (0x60000013, expirationSeconds, routerFlag, remoteRouterFields, i2p::eI2NPDatabaseLookup,
				std::vector<uint8_t> (67, 0), false);
		});
	assert (forwards.empty ());
	assert (i2p::GetI2NPDispatchCounters ().disallowedCloveType.load () == disallowedDirectBefore + 2);

	// Tunnel-origin ROUTER forwarding uses the outbound tunnel and extends
	// a 70 s old valid clove to at least now + 20 s.
	destination.delivered.clear ();
	capture->Clear ();
	const uint64_t beforeOldForward = i2p::util::GetMillisecondsSinceEpoch ();
	deliverGarlic (0x60000005, oldExpirationSeconds, routerFlag, remoteRouterFields,
		i2p::eI2NPDeliveryStatus, { 0x12 }, true);
	const uint64_t afterOldForward = i2p::util::GetMillisecondsSinceEpoch ();
	auto captured = capture->Captured ();
	assert (destination.delivered.empty ());
	assert (captured.size () == 1);
	assert (captured.back ().deliveryType == i2p::tunnel::eDeliveryTypeRouter);
	assert (captured.back ().hash == remoteHash && captured.back ().tunnelID == 0);
	assert (captured.back ().data && captured.back ().data->GetTypeID () == i2p::eI2NPDeliveryStatus);
	assert (captured.back ().data->GetExpiration () >= beforeOldForward + 20'000);
	assert (captured.back ().data->GetExpiration () <= afterOldForward + 20'000);
	assert (captured.back ().data->GetExpiration () > oldExpiration);

	// Tunnel-origin ROUTER with a future expiration above now + 20 s keeps
	// the original expiration.
	capture->Clear ();
	deliverGarlic (0x6000001E, expirationSeconds, routerFlag, remoteRouterFields,
		i2p::eI2NPDeliveryStatus, { 0x23 }, true);
	captured = capture->Captured ();
	assert (captured.size () == 1 && captured.back ().data->GetExpiration () == expectedExpiration);

	// Tunnel-origin ROUTER disallowed types never reach the tunnel pool.
	capture->Clear ();
	const uint64_t disallowedTunnelBefore = i2p::GetI2NPDispatchCounters ().disallowedCloveType.load ();
	deliverGarlic (0x60000014, expirationSeconds, routerFlag, remoteRouterFields, i2p::eI2NPData, { 0x14 }, true);
	deliverGarlic (0x60000015, expirationSeconds, routerFlag, remoteRouterFields, i2p::eI2NPDatabaseLookup,
		std::vector<uint8_t> (67, 0), true);
	assert (capture->Captured ().empty ());
	assert (i2p::GetI2NPDispatchCounters ().disallowedCloveType.load () == disallowedTunnelBefore + 2);

	// TUNNEL forwarding extends an old valid clove to now + 20 s and uses
	// the requested gateway hash and tunnel ID.
	std::vector<uint8_t> tunnelFields = remoteRouterFields;
	const uint32_t targetTunnel = 0x12345678;
	std::array<uint8_t, 4> encodedTunnel { };
	htobe32buf (encodedTunnel.data (), targetTunnel);
	tunnelFields.insert (tunnelFields.end (), encodedTunnel.begin (), encodedTunnel.end ());
	capture->Clear ();
	const uint64_t beforeTunnelForward = i2p::util::GetMillisecondsSinceEpoch ();
	deliverGarlic (0x60000016, oldExpirationSeconds, tunnelFlag, tunnelFields, i2p::eI2NPDeliveryStatus,
		{ 0x16 }, true);
	const uint64_t afterTunnelForward = i2p::util::GetMillisecondsSinceEpoch ();
	captured = capture->Captured ();
	assert (captured.size () == 1);
	assert (captured.back ().deliveryType == i2p::tunnel::eDeliveryTypeTunnel);
	assert (captured.back ().hash == remoteHash && captured.back ().tunnelID == targetTunnel);
	assert (captured.back ().data->GetExpiration () >= beforeTunnelForward + 20'000);
	assert (captured.back ().data->GetExpiration () <= afterTunnelForward + 20'000);
	assert (captured.back ().data->GetExpiration () > oldExpiration);

	// TUNNEL disallowed types are rejected before any tunnel dispatch.
	capture->Clear ();
	const uint64_t disallowedTunnelMessageBefore = i2p::GetI2NPDispatchCounters ().disallowedCloveType.load ();
	deliverGarlic (0x60000017, expirationSeconds, tunnelFlag, tunnelFields, i2p::eI2NPData, { 0x17 }, true);
	deliverGarlic (0x60000018, expirationSeconds, tunnelFlag, tunnelFields, i2p::eI2NPDatabaseLookup,
		std::vector<uint8_t> (67, 0), true);
	assert (capture->Captured ().empty ());
	assert (i2p::GetI2NPDispatchCounters ().disallowedCloveType.load () == disallowedTunnelMessageBefore + 2);

	// Nested garlic is rejected before any clove handler runs.
	destination.delivered.clear ();
	deliverGarlic (0x60000006, expirationSeconds, routerFlag, localRouterFields, i2p::eI2NPGarlic, { }, false);
	assert (destination.delivered.empty ());

	// A DESTINATION clove for another destination is still skipped.
	std::vector<uint8_t> foreignDestination = localRouterFields;
	foreignDestination[0] ^= 0x02;
	deliverGarlic (0x60000007, expirationSeconds, destinationFlag, foreignDestination, i2p::eI2NPData,
		{ 0x13 }, false);
	assert (destination.delivered.empty ());

	// A stale compact clove is skipped before delivery.
	deliverGarlic (0x60000008, static_cast<uint32_t> (nowSeconds - I2NP_DISPATCH_MAX_AGE / 1000 - 1), 0x00,
		{ }, i2p::eI2NPData, { 0x14 }, false);
	assert (destination.delivered.empty ());

	// A destination-owned garlic addressed to the local router injects into
	// the shared router dispatcher (observable through netDb admission)
	// instead of delivering to the client, and propagates fromTunnel.
	using DbAccess = i2p::data::NetDbLifecycleTestAccess;
	auto & database = i2p::data::netdb;
	DbAccess::OpenAdmission (database);
	DbAccess::Drain (database);
	destination.delivered.clear ();
	destination.identity = nullptr;
	capture->Clear ();
	const std::vector<uint8_t> databaseStore (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	deliverGarlic (0x60000020, expirationSeconds, routerFlag, localRouterFields, i2p::eI2NPDatabaseStore,
		databaseStore, false);
	assert (destination.delivered.empty ());
	auto queued = DbAccess::Drain (database);
	assert (queued.size () == 1);
	auto queuedMsg = queued.front ();
	assert (queuedMsg && queuedMsg->GetTypeID () == i2p::eI2NPDatabaseStore);
	assert (queuedMsg->GetMsgID () == 0x60000020);
	assert (queuedMsg->GetExpiration () == expectedExpiration);
	assert (queuedMsg->fromClove && !queuedMsg->fromTunnel);

	deliverGarlic (0x60000021, expirationSeconds, routerFlag, localRouterFields, i2p::eI2NPDatabaseStore,
		databaseStore, true);
	assert (destination.delivered.empty ());
	queued = DbAccess::Drain (database);
	assert (queued.size () == 1);
	queuedMsg = queued.front ();
	assert (queuedMsg && queuedMsg->GetTypeID () == i2p::eI2NPDatabaseStore);
	assert (queuedMsg->GetMsgID () == 0x60000021);
	assert (queuedMsg->GetExpiration () == expectedExpiration);
	assert (queuedMsg->fromClove && queuedMsg->fromTunnel);

	i2p::RouterPublicationTestAccess::WithdrawKeys ();
}

void TestElGamalRouterLocalTargetDelivery ()
{
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::RouterPublicationTestAccess::Initialize (keys);
	const auto localHash = i2p::context.GetIdentHash ();
	std::vector<uint8_t> localRouterFields (localHash.data (), localHash.data () + localHash.len);

	RouterCloveDestination destination;
	destination.identity = i2p::context.GetIdentity ();
	auto capture = std::make_shared<CaptureOutboundTunnel> ();
	destination.pool = std::make_shared<i2p::tunnel::TunnelPool> (1, 1, 1, 1, 0, 0, false);
	i2p::tunnel::TunnelPoolTestAccess::AddOutbound (*destination.pool, capture);
	auto incoming = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	incoming->SetTunnelPool (destination.pool);

	uint8_t sessionKey[32], tag[32];
	for (size_t i = 0; i < sizeof (sessionKey); i++)
	{
		sessionKey[i] = static_cast<uint8_t> (0x90 + i);
		tag[i] = static_cast<uint8_t> (0xA0 + i);
	}
	const uint64_t nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const uint64_t cloveExpiration = nowMs + 60'000;
	const uint64_t originalExpiration = nowMs - 60'000;
	const std::vector<uint8_t> databaseStore (i2p::DATABASE_STORE_HEADER_SIZE, 0);

	using DbAccess = i2p::data::NetDbLifecycleTestAccess;
	auto & database = i2p::data::netdb;
	DbAccess::OpenAdmission (database);
	DbAccess::Drain (database);
	uint32_t cloveID = 0x72000001;
	uint32_t innerID = 0x73000001;
	for (const bool tunnelOrigin : { false, true })
	{
		auto inner = CreateI2NPMessage (
			eI2NPDatabaseStore, databaseStore.data (), databaseStore.size (), innerID, originalExpiration);
		assert (inner);
		auto outer = BuildElGamalRouterCloveEnvelope (sessionKey, tag, localRouterFields.data (), inner, cloveID,
			cloveExpiration, false);
		if (tunnelOrigin) outer->from = incoming;
		garlic::RatchetTagPublicationTestAccess::AddIncomingTag (destination, sessionKey, tag);
		capture->Clear ();
		size_t forwarded = 0;
		{
			i2p::I2NPCloveForwardObserverScope observer (
				[&] (const i2p::I2NPCloveForwardEvent &) { ++forwarded; });
			destination.ProcessGarlicMessage (outer);
		}
		assert (forwarded == 0);
		assert (capture->Captured ().empty ());
		assert (destination.delivered.empty ());
		auto queued = DbAccess::Drain (database);
		assert (queued.size () == 1);
		auto queuedMsg = queued.front ();
		assert (queuedMsg && queuedMsg->GetTypeID () == i2p::eI2NPDatabaseStore);
		assert (queuedMsg->GetMsgID () == innerID);
		assert (queuedMsg->GetExpiration () == originalExpiration);
		assert (queuedMsg->fromClove && queuedMsg->fromTunnel == tunnelOrigin);
		++cloveID;
		++innerID;
	}

	i2p::RouterPublicationTestAccess::WithdrawKeys ();
}

void TestCompactCloveWriterRounding ()
{
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	RouterCloveDestination destination;
	garlic::ECIESX25519AEADRatchetSession session (&destination, false);
	const uint8_t payload[4] = { 1, 2, 3, 4 };
	// Keep the writer test fresh for the receiving clove check while
	// preserving the +200/+700 ms residues and distinct rounded seconds.
	const uint64_t baseSecond = i2p::util::GetSecondsSinceEpoch () + 60;
	const uint64_t baseMs = baseSecond * 1000ULL;
	const uint64_t expirations[] = { baseMs + 200, baseMs + 700 };
	assert (i2p::GetCompactI2NPExpirationSeconds (expirations[0])
		== i2p::GetCompactI2NPExpirationSeconds (expirations[1]) - 1);
	for (const auto expiration : expirations)
	{
		auto msg = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x12345678, expiration);
		assert (msg);
		assert (garlic::RatchetKeyTransactionTestAccess::CompactGarlicCloveExpirationSeconds (session, msg, true)
			== i2p::GetCompactI2NPExpirationSeconds (expiration));

		const uint64_t leaseSetNow = expiration - i2p::I2NP_MESSAGE_EXPIRATION_TIMEOUT;
		const uint8_t leaseSetBody[4] = { 5, 6, 7, 8 };
		auto leaseSet = std::make_shared<i2p::data::LocalLeaseSet2> (
			i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2, keys.GetPublic (), leaseSetBody, sizeof (leaseSetBody));
		assert (garlic::RatchetKeyTransactionTestAccess::CompactLeaseSetCloveExpirationSeconds (
					session, leaseSet, leaseSetNow)
			== i2p::GetCompactI2NPExpirationSeconds (expiration));

		// CreateGarlicPayload writer round-trip through the reader.
		uint8_t key[32];
		for (size_t i = 0; i < sizeof (key); i++) key[i] = static_cast<uint8_t> (0x80 + i);
		const uint64_t tag = 0x55AA55AA00000000ULL + (expiration & 0xff);
		auto outer = garlic::WrapECIESX25519Message (msg, key, tag);
		assert (outer);
		const uint32_t payloadLen = bufbe32toh (outer->GetPayload ());
		assert (payloadLen > 24);
		auto tagset = std::make_shared<garlic::SymmetricKeyTagSet> (&destination, key);
		destination.delivered.clear ();
		assert (tagset->HandleNextMessage (outer->GetPayload () + 4, payloadLen, 0));
		assert (destination.delivered.size () == 1);
		assert (destination.delivered.back ().expiration
			== i2p::GetCompactI2NPExpiration (i2p::GetCompactI2NPExpirationSeconds (expiration)));
	}
	assert (garlic::RatchetKeyTransactionTestAccess::CompactLeaseSetCloveExpirationSeconds (
				session,
				std::make_shared<i2p::data::LocalLeaseSet2> (i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2,
					keys.GetPublic (), payload, sizeof (payload)),
				UINT64_MAX)
		== UINT32_MAX);
	auto saturated = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x12345679);
	assert (saturated);
	saturated->SetExpiration (UINT64_MAX);
	assert (garlic::RatchetKeyTransactionTestAccess::CompactGarlicCloveExpirationSeconds (session, saturated, true)
		== UINT32_MAX);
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
	TestReplyKeyGenerations ();
	TestReplyKeyCapacity ();
	TestSymmetricKeyTagSetOwnerRetirement ();
	TestECIESCloveDelayInstruction ();
	TestECIESCloveExpirationAndRouterDelivery ();
	TestElGamalRouterLocalTargetDelivery ();
	TestCompactCloveWriterRounding ();
	TestECIESOwnerRetirementFailsClosed ();
	return 0;
}
