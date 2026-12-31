/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2cp session lifecycle.
 *
 * Exercises I2CP session allocation, collision handling, idempotent
 * termination and self-stop joins on loopback port 0, without a router
 * or external network.
 *
 */

#include <array>
#include <barrier>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <string_view>
#include <utility>
#include <openssl/sha.h>
#include <vector>

#include <boost/asio.hpp>

#include "I2CP.h"
#include "Log.h"
#include "Config.h"
#include "Destination.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "RouterContext.h"
#include "Timestamp.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "version.h"
#include "Blinding.h"
#include "i2cp-meta-fixture.h"

namespace i2p
{
namespace tunnel
{
	struct TunnelPoolTestAccess
	{
		static void AddInbound (TunnelPool & pool, std::shared_ptr<InboundTunnel> tunnel)
		{
			std::lock_guard<std::mutex> l (pool.m_InboundTunnelsMutex);
			pool.m_InboundTunnels.insert (std::move (tunnel));
		}
		static void AddOutbound (TunnelPool & pool, std::shared_ptr<OutboundTunnel> tunnel)
		{
			std::lock_guard<std::mutex> l (pool.m_OutboundTunnelsMutex);
			pool.m_OutboundTunnels.insert (std::move (tunnel));
		}
	};
} // tunnel
} // i2p

namespace i2p::client
{
// Admit requests on the real destination executor without requiring
// a remote floodfill. Replies take the production DatabaseStore path.
struct LeaseSetLookupTestAccess
{
	static auto Pin (I2CPSession & session) { return session.PinDestination (); }

	static void CheckPrivateBlinding (I2CPSession & first, I2CPSession & child, I2CPSession & separate,
		const data::PrivateKeys & peer)
	{
		using namespace i2p::data;
		// The signer is valid, but this encrypted Meta has neither
		// secret nor client auth. Only one connection requires both.
		const auto now = static_cast<uint32_t> (util::GetSecondsSinceEpoch ());
		const auto payload = MakeMeta (peer, now);
		auto inner = std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_META_LEASESET2, peer.GetPublic (),
			payload.data () + DATABASE_STORE_HEADER_SIZE, payload.size () - DATABASE_STORE_HEADER_SIZE);
		inner->SetExpirationTime ((static_cast<uint64_t> (now) + 300) * 1000);
		LocalEncryptedLeaseSet2 outer (inner, peer);
		assert (outer.GetBuffer () && outer.GetBufferLen ());
		auto target = std::make_shared<BlindedPublicKey> (peer.GetPublic ());
		LeaseSet2 candidate (outer.GetBuffer (), outer.GetBufferLen (), target);
		assert (candidate.HasEncryptedOuter () && candidate.GetStoreType () == NETDB_STORE_TYPE_META_LEASESET2);
		assert (!Pin (first)->MatchesConfiguredPeer (candidate));
		assert (!Pin (child)->MatchesConfiguredPeer (candidate));
		assert (Pin (separate)->MatchesConfiguredPeer (candidate));
	}

	static std::shared_ptr<data::LeaseSet2> OpenPrivateReply (I2CPDestination & destination,
		const data::PrivateKeys & peer, const std::shared_ptr<data::LocalLeaseSet2> & inner, std::string_view secret)
	{
		using namespace i2p::data;
		auto clients = std::make_shared<std::vector<AuthPublicKey>> (1);
		clients->front ().Fill (0x42);
		LocalEncryptedLeaseSet2 outer (inner, peer, ENCRYPTED_LEASESET_AUTH_TYPE_PSK, clients, secret);
		assert (outer.GetBuffer () && outer.GetBufferLen ());
		LeaseSet2 signedOuter (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer.GetBuffer (), outer.GetBufferLen (), false);
		assert (signedOuter.IsValid ());
		const auto target = std::make_shared<BlindedPublicKey> (peer.GetPublic (), true, secret);
		const auto run = destination.ReplyKeyGeneration ();
		const LeaseSetDestination::BlindedLookup lookup (destination, target, run, signedOuter.GetPublishedTimestamp ());
		assert (lookup.IsCurrent (destination) && lookup.StoreHash () == outer.GetStoreHash ());
		auto pending = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService (), run);
		pending->blinded = lookup;
		pending->authSecret.assign (clients->front ().data (), 32);
		std::shared_ptr<LeaseSet2> answer;
		pending->requestComplete.push_back ({ [&] (auto record)
			{ answer = std::dynamic_pointer_cast<LeaseSet2> (record); }, { }, { } });
		assert (destination.m_LeaseSetRequests.emplace (lookup.StoreHash (), pending).second);
		std::vector<uint8_t> payload (DATABASE_STORE_HEADER_SIZE, 0);
		std::memcpy (payload.data () + DATABASE_STORE_KEY_OFFSET, lookup.StoreHash ().data (), IdentHash::len);
		payload[DATABASE_STORE_TYPE_OFFSET] = NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
		payload.insert (payload.end (), outer.GetBuffer (), outer.GetBuffer () + outer.GetBufferLen ());
		destination.HandleDatabaseStoreMessage (payload.data (), payload.size (), nullptr);
		assert (answer && !destination.m_LeaseSetRequests.contains (lookup.StoreHash ()));
		assert (destination.BindBlindedReply (lookup, true) (answer));
		SecureBytes supplied (clients->front ().data (), 32);
		assert (destination.FindSendLeaseSet (answer->GetIdentHash (), lookup, supplied) == answer);
		supplied[0] ^= 1;
		assert (!destination.FindSendLeaseSet (answer->GetIdentHash (), lookup, supplied));
		return answer;
	}

	static bool AcceptsPrivateReply (I2CPSession & session, const data::LeaseSet2 & reply)
	{
		return Pin (session)->MatchesConfiguredPeer (reply);
	}

	static void Install (I2CPDestination & destination, std::shared_ptr<const data::LocalLeaseSet> leases)
	{
		destination.SetLeaseSet (std::move (leases));
	}

	// Retain the lookup while its own timer publishes expiration.
	// Call the late completions only after observing that frame.
	static uint32_t Reserve (I2CPDestination & destination, uint32_t nonce)
	{
		I2CPSendPolicy future { I2CPSendPolicy::Clock::now () + std::chrono::minutes (1) };
		uint32_t token = 0;
		I2CPMessageStatus failure = eI2CPMessageStatusGuaranteedFailure;
		assert (destination.BeginDelivery (nonce, future, token, failure));
		assert (token != 0);
		return token;
	}

	static std::function<void ()> HoldExpired (I2CPDestination & destination, const data::IdentHash & identity)
	{
		auto message = std::make_shared<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> ();
		std::weak_ptr<I2NPMessage> payload = message;
		const auto token = Reserve (destination, 8);
		auto completion = destination.MakeSendCompletion (
			std::move (message), identity, 8, { I2CPSendPolicy::Clock::now () }, token);
		return [completion = std::move (completion), payload, identity]
		{
			assert (payload.expired () && completion.cancel.stop_requested ());
			completion.complete (nullptr);
			completion.onMeta (identity);
			completion.onNoTunnels ();
		};
	}

	static void ExpireInQueue (I2CPDestination & destination, const data::IdentHash & identity)
	{
		// The executor is still in this handler. Expiry must win
		// even before the ready timer gets its turn.
		const I2CPSendPolicy expired { I2CPSendPolicy::Clock::now () };
		const auto token9 = Reserve (destination, 9);
		auto late = destination.MakeSendCompletion (nullptr, identity, 9, expired, token9);
		late.complete (nullptr);
		late.onNoTunnels ();
		auto noNonce = destination.MakeSendCompletion (nullptr, identity, 0, expired, 0);
		noNonce.onMeta (identity);
		const auto token10 = Reserve (destination, 10);
		auto ready = destination.MakeSendCompletion (
			nullptr, identity, 10, { I2CPSendPolicy::Clock::now () + std::chrono::minutes (1) }, token10);
		ready.onMeta (identity);
		ready.complete (nullptr);
	}

	static i2p::SecureBytes PrivateKeyOf (I2CPDestination & destination, data::CryptoKeyType keyType)
	{
		std::lock_guard lock (destination.m_EncryptionKeysMutex);
		auto it = destination.m_EncryptionKeys.find (keyType);
		if (it == destination.m_EncryptionKeys.end () || !it->second) return { };
		return it->second->priv;
	}

	static std::shared_ptr<const data::LocalLeaseSet> PublishedLeaseSet (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetMutex);
		return destination.m_LeaseSet;
	}

	static void Deliver (I2CPDestination & destination, const data::PrivateKeys & keys)
	{
		using namespace i2p::data;
		const auto now = static_cast<uint32_t> (util::GetSecondsSinceEpoch ());
		const auto & identity = keys.GetPublic ()->GetIdentHash ();
		auto admit = [&] (const IdentHash & key, uint32_t nonce)
		{
			auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
				destination.GetService (), destination.ReplyKeyGeneration ());
			auto msg = std::make_shared<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> ();
			assert (msg);
			const auto token = nonce ? Reserve (destination, nonce) : 0;
			request->requestComplete.push_back (
				destination.MakeSendCompletion (msg, identity, nonce, I2CPSendPolicy { }, token));
			assert (destination.m_LeaseSetRequests.emplace (key, request).second);
			return request;
		};
		auto reply = [&] (const std::vector<uint8_t> & payload)
		{ destination.HandleDatabaseStoreMessage (payload.data (), payload.size (), nullptr); };

		// An invalid Meta cannot preempt expiry. A stale timeout and a
		// late valid reply cannot emit another terminal record.
		const auto valid = MakeMeta (keys, now);
		auto bad = valid;
		assert (bad.size () > DATABASE_STORE_HEADER_SIZE);
		bad.back () ^= 1;
		auto first = admit (identity, 2);
		reply (bad);
		assert (destination.m_LeaseSetRequests.contains (identity));
		destination.HandleRequestTimeoutTimer ({ }, identity);
		destination.HandleRequestTimeoutTimer ({ }, identity);
		reply (valid);
		assert (first->requestComplete.empty ());

		auto direct = admit (identity, 3);
		direct->requestComplete.push_back (
			destination.MakeSendCompletion (nullptr, identity, 0, I2CPSendPolicy { }, 0));
		reply (valid);
		reply (valid);
		assert (direct->requestComplete.empty () && !destination.FindLeaseSet (identity));

		// A signed outer layer alone cannot authenticate a damaged
		// inner Meta. Keep the same request available for a good reply.
		auto seal = [&] (const std::vector<uint8_t> & store)
		{
			auto inner = std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_META_LEASESET2, keys.GetPublic (),
				store.data () + DATABASE_STORE_HEADER_SIZE, store.size () - DATABASE_STORE_HEADER_SIZE);
			inner->SetExpirationTime ((static_cast<uint64_t> (now) + 300) * 1000);
			LocalEncryptedLeaseSet2 outer (inner, keys);
			assert (outer.GetBuffer () && outer.GetBufferLen ());
			std::vector<uint8_t> payload (DATABASE_STORE_HEADER_SIZE, 0);
			std::memcpy (payload.data () + DATABASE_STORE_KEY_OFFSET, outer.GetStoreHash ().data (), IdentHash::len);
			payload[DATABASE_STORE_TYPE_OFFSET] = NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
			payload.insert (payload.end (), outer.GetBuffer (), outer.GetBuffer () + outer.GetBufferLen ());
			return payload;
		};
		auto invalid = seal (bad);
		auto expired = seal (MakeMeta (keys, now - 900));
		auto encrypted = seal (valid);
		IdentHash key (encrypted.data () + DATABASE_STORE_KEY_OFFSET);
		auto blinded = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
		const LeaseSet2 outer (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, encrypted.data () + DATABASE_STORE_HEADER_SIZE,
			encrypted.size () - DATABASE_STORE_HEADER_SIZE, false);
		assert (outer.IsValid () && outer.IsStoreKey (key));
		const auto published = outer.GetPublishedTimestamp ();
		const auto lookup = LeaseSetDestination::BlindedLookup (
			destination, blinded, destination.ReplyKeyGeneration (), published);
		assert (lookup.StoreHash () == key);
		auto pending = admit (key, 4);
		// Even a valid encrypted Meta reply must match this request's
		// daily address before it can settle any coalesced send.
		pending->blinded = LeaseSetDestination::BlindedLookup (
			destination, blinded, destination.ReplyKeyGeneration (), published - 86400);
		reply (encrypted);
		assert (destination.m_LeaseSetRequests.contains (key) && !pending->requestComplete.empty ());
		pending->blinded = lookup;
		IdentHash other = identity;
		other.Fill (0x23);
		assert (other != identity && other != key);
		const auto token5 = Reserve (destination, 5);
		pending->requestComplete.push_back (
			destination.MakeSendCompletion (nullptr, other, 5, I2CPSendPolicy { }, token5));
		reply (invalid);
		reply (expired);
		auto corrupt = encrypted;
		assert (corrupt.size () > DATABASE_STORE_HEADER_SIZE);
		corrupt.back () ^= 1;
		reply (corrupt);
		assert (destination.m_LeaseSetRequests.contains (key));
		reply (encrypted);
		reply (encrypted);
		assert (pending->requestComplete.empty () && !destination.FindLeaseSet (key));
		assert (!destination.FindLeaseSet (identity));

		// A valid ciphertext for another store key is not a reply.
		auto mismatch = admit (other, 6);
		mismatch->blinded = lookup;
		std::memcpy (encrypted.data () + DATABASE_STORE_KEY_OFFSET, other.data (), IdentHash::len);
		reply (encrypted);
		assert (destination.m_LeaseSetRequests.contains (other));
		destination.HandleRequestTimeoutTimer ({ }, other);
		assert (mismatch->requestComplete.empty ());

		// Losing local tunnels before the queued lookup runs reports
		// a different error from a completed remote miss.
		const uint8_t byte = 1;
		destination.SendMsgTo (&byte, 1, identity, 7);
	}
};

struct I2CPLeaseSetRequestTestAccess
{
	static uint64_t PendingGeneration (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_PendingLeaseSetRequest ? destination.m_PendingLeaseSetRequest->generation : 0;
	}

	static bool HasPending (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_PendingLeaseSetRequest.has_value ();
	}

	static uint32_t FailureCount (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_ConsecutiveLeaseSetFailures;
	}

	static bool RetryArmed (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_LeaseSetRetryArmed;
	}

	static bool UsesLS2Fudge (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_LeaseSetRequestMappingIsLS2;
	}

	static size_t PendingLeaseCount (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		return destination.m_PendingLeaseSetRequest->requested.count;
	}

	static uint32_t PendingTunnelID (I2CPDestination & destination, size_t index)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		const auto & requested = destination.m_PendingLeaseSetRequest->requested;
		if (index >= requested.count) return 0;
		return requested.leases[index].tunnelID;
	}

	static uint64_t PendingLeaseEndDate (I2CPDestination & destination, size_t index)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		const auto & requested = destination.m_PendingLeaseSetRequest->requested;
		if (index >= requested.count) return 0;
		return requested.leases[index].endDate;
	}

	static uint64_t PendingEarliestEndDate (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		return destination.m_PendingLeaseSetRequest->requested.earliestEndDate;
	}

	static uint64_t PendingLatestEndDate (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		return destination.m_PendingLeaseSetRequest->requested.latestEndDate;
	}

	static uint64_t PendingCommonEndDate (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		if (!destination.m_PendingLeaseSetRequest) return 0;
		return destination.m_PendingLeaseSetRequest->commonEndDate;
	}

	static bool PendingVariableFormat (I2CPDestination & destination)
	{
		std::lock_guard lock (destination.m_LeaseSetRequestMutex);
		return destination.m_PendingLeaseSetRequest && destination.m_PendingLeaseSetRequest->requestVariable;
	}

	static void PostCreate (
		I2CPDestination & destination, std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels)
	{
		destination.PostCreateNewLeaseSet (std::move (tunnels));
	}

	static void TriggerTimeout (I2CPDestination & destination, uint64_t generation)
	{
		destination.HandleLeaseSetRequestTimeout (generation);
	}

	static void TriggerRetry (I2CPDestination & destination)
	{
		uint64_t serial = 0;
		{
			std::lock_guard lock (destination.m_LeaseSetRequestMutex);
			if (!destination.m_LeaseSetRetryArmed) return;
			serial = destination.m_LeaseSetRetrySerial;
		}
		destination.HandleLeaseSetRetryTimer (serial);
	}

	static uint64_t ComputeEndTime (
		bool isLeaseSet2, uint64_t requestedEarliest, uint64_t currentEarliest, uint64_t nowMilliseconds)
	{
		return I2CPDestination::ComputeLeaseSetRequestEndTime (
			isLeaseSet2, requestedEarliest, currentEarliest, nowMilliseconds);
	}

	static std::vector<uint64_t> FudgeEndDates (
		bool isLeaseSet2, const std::vector<uint64_t> & dates, uint64_t currentEarliest, uint64_t nowMilliseconds)
	{
		I2CPDestination::LeaseSetLeaseSnapshot snapshot;
		assert (dates.size () <= i2p::data::MAX_NUM_LEASES);
		snapshot.count = dates.size ();
		for (size_t i = 0; i < dates.size (); ++i)
		{
			snapshot.leases[i].endDate = dates[i];
			if (!i || dates[i] < snapshot.earliestEndDate) snapshot.earliestEndDate = dates[i];
			if (dates[i] > snapshot.latestEndDate) snapshot.latestEndDate = dates[i];
		}
		I2CPDestination::ApplyLeaseSetRequestFudge (isLeaseSet2, snapshot, currentEarliest, nowMilliseconds);
		std::vector<uint64_t> result;
		for (size_t i = 0; i < snapshot.count; ++i) result.push_back (snapshot.leases[i].endDate);
		return result;
	}

	static std::chrono::seconds RetryDelay (uint32_t failures)
	{
		return I2CPDestination::GetLeaseSetRetryDelay (failures);
	}
};
}

namespace
{
bool WaitUntil (const std::function<bool ()> & predicate, std::chrono::milliseconds timeout)
{
	auto deadline = std::chrono::steady_clock::now () + timeout;
	while (std::chrono::steady_clock::now () < deadline)
	{
		if (predicate ()) return true;
		std::this_thread::sleep_for (std::chrono::milliseconds (10));
	}
	return predicate ();
}

std::shared_ptr<i2p::data::IdentityEx> MakeIdentity ()
{
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	return std::make_shared<i2p::data::IdentityEx> (keys.GetPublic ()->GetStandardIdentity ());
}

class TestRunnableI2CPDestination final : public i2p::client::RunnableI2CPDestination
{
public:
	using RunnableI2CPDestination::RunnableI2CPDestination;
	void QueueLeaseSetCreation () { CreateNewLeaseSet ({ }); }
};

struct LeaseSet2CreateFixture
{
	std::vector<std::pair<i2p::data::CryptoKeyType, std::vector<uint8_t>>> sections;
	std::vector<std::pair<i2p::data::CryptoKeyType, std::vector<uint8_t>>> privateKeys;
};

std::vector<uint8_t> BuildLeaseSet2CreateMessage (uint16_t sessionID, const i2p::data::PrivateKeys & keys,
	const LeaseSet2CreateFixture & fixture, uint32_t published, uint16_t expires = 300)
{
	using namespace i2p::data;
	auto append16 = [&] (std::vector<uint8_t> & buf, uint16_t value)
	{
		buf.push_back ((uint8_t)(value >> 8));
		buf.push_back ((uint8_t)value);
	};
	auto append32 = [&] (std::vector<uint8_t> & buf, uint32_t value)
	{
		buf.push_back ((uint8_t)(value >> 24));
		buf.push_back ((uint8_t)(value >> 16));
		buf.push_back ((uint8_t)(value >> 8));
		buf.push_back ((uint8_t)value);
	};
	auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	const size_t identityLen = identity->GetFullLen ();
	const size_t identityOffset = 1;
	std::vector<uint8_t> body (identityOffset + identityLen);
	body[0] = NETDB_STORE_TYPE_STANDARD_LEASESET2;
	assert (identity->ToBuffer (body.data () + identityOffset, identityLen) == identityLen);
	append32 (body, published);
	append16 (body, expires);
	append16 (body, 0); // flags
	append16 (body, 0); // empty properties
	assert (fixture.sections.size () <= 255);
	body.push_back ((uint8_t)fixture.sections.size ());
	for (const auto & section : fixture.sections)
	{
		append16 (body, section.first);
		append16 (body, static_cast<uint16_t> (section.second.size ()));
		body.insert (body.end (), section.second.begin (), section.second.end ());
	}
	body.push_back (1); // one lease
	body.resize (body.size () + 32, 0x33); // gateway
	append32 (body, 0x2000); // tunnel ID
	append32 (body, published + expires); // end date
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (body.data (), static_cast<int> (body.size ()), signature.data ()));
	body.insert (body.end (), signature.begin (), signature.end ());

	std::vector<uint8_t> message;
	append16 (message, sessionID);
	message.push_back (body[0]); // store type
	message.insert (message.end (), body.begin () + 1, body.end ());
	assert (fixture.privateKeys.size () <= 255);
	message.push_back ((uint8_t)fixture.privateKeys.size ());
	for (const auto & key : fixture.privateKeys)
	{
		append16 (message, key.first);
		append16 (message, static_cast<uint16_t> (key.second.size ()));
		message.insert (message.end (), key.second.begin (), key.second.end ());
	}
	return message;
}

std::pair<std::vector<uint8_t>, std::vector<uint8_t>> MakeX25519Pair ()
{
	std::vector<uint8_t> priv (32), pub (32);
	assert (i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (priv.data (), pub.data ()));
	return { std::move (priv), std::move (pub) };
}

std::pair<std::vector<uint8_t>, std::vector<uint8_t>> MakeElGamalPair ()
{
	std::vector<uint8_t> priv (256), pub (256);
	assert (i2p::data::PrivateKeys::GenerateCryptoKeyPairInto (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, priv, pub));
	return { std::move (priv), std::move (pub) };
}

std::vector<uint8_t> MakeNonZeroKey (size_t len, uint8_t seed)
{
	std::vector<uint8_t> key (len);
	for (size_t i = 0; i < len; ++i) key[i] = static_cast<uint8_t> (seed + i);
	return key;
}

void AssertClosed (boost::asio::ip::tcp::socket & socket)
{
	socket.non_blocking (true);
	assert (WaitUntil (
		[&]
		{
			char byte;
			boost::system::error_code error;
			socket.read_some (boost::asio::buffer (&byte, 1), error);
			if (error == boost::asio::error::would_block || error == boost::asio::error::try_again) return false;
			assert (error == boost::asio::error::eof || error == boost::asio::error::connection_reset);
			return true;
		},
		std::chrono::seconds (2)));
}

using Socket = boost::asio::ip::tcp::socket;

void SendFrame (Socket & socket, uint8_t type, const uint8_t * data, size_t length)
{
	auto frame = i2p::client::CreateI2CPMessageFrame (type, data, length);
	assert (frame);
	boost::asio::write (socket, boost::asio::buffer (frame->buf, frame->len));
}

std::vector<uint8_t> ReadFrame (Socket & socket, uint8_t type)
{
	std::array<uint8_t, i2p::client::I2CP_HEADER_SIZE> header { };
	assert (WaitUntil ([&] { return socket.available () >= header.size (); }, std::chrono::seconds (3)));
	boost::asio::read (socket, boost::asio::buffer (header));
	assert (header[4] == type);
	const auto length = bufbe32toh (header.data ());
	assert (length <= i2p::client::I2CP_MAX_MESSAGE_LENGTH);
	std::vector<uint8_t> message (length);
	assert (WaitUntil ([&] { return socket.available () >= length; }, std::chrono::seconds (3)));
	boost::asio::read (socket, boost::asio::buffer (message));
	return message;
}

void SendVersionlessDate (Socket & socket)
{
	SendFrame (socket, i2p::client::I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrame (socket, i2p::client::I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8 && bufbe64toh (date.data ()) > 0);
}

void SendClientVersion (Socket & socket, std::string_view version)
{
	std::array<uint8_t, 300> request { };
	const auto requestSize = i2p::util::Mapping::WriteString (version, request.data (), request.size ());
	SendFrame (socket, i2p::client::I2CP_GET_DATE_MESSAGE, request.data (), requestSize);
	auto reply = ReadFrame (socket, i2p::client::I2CP_SET_DATE_MESSAGE);
	constexpr std::string_view routerVersion (I2P_VERSION);
	assert (reply.size () == 8 + 1 + routerVersion.size ());
	assert (bufbe64toh (reply.data ()) > 0);
	assert (reply[8] == static_cast<uint8_t> (routerVersion.size ()));
	assert (
		std::string_view (reinterpret_cast<const char *> (reply.data () + 9), routerVersion.size ()) == routerVersion);
}

uint16_t CreateSession (Socket & socket, const i2p::data::PrivateKeys & keys, bool fast,
	const uint8_t * sharedEncryptionKey = nullptr,
	i2p::client::I2CPSessionStatus expected = i2p::client::eI2CPSessionStatusCreated, bool corrupt = false,
	std::string_view token = { }, bool expectClosed = false, const i2p::util::Mapping * extra = nullptr)
{
	using namespace i2p::client;
	std::array<uint8_t, 2048> body { };
	auto size = keys.GetPublic ()->ToBuffer (body.data (), body.size ());
	assert (size);
	// Each Ed25519 signer authenticates the same ElGamal public key.
	if (sharedEncryptionKey) std::memcpy (body.data (), sharedEncryptionKey, 256);
	i2p::util::Mapping params;
	if (!token.empty ())
	{
		assert (params.Insert ("i2cp.username", "one"));
		assert (params.Insert ("i2cp.password", token));
	}
	if (fast) assert (params.Insert ("i2cp.fastReceive", "TrUe"));
	if (extra)
		for (const auto & [name, value] : extra->GetOptions ()) assert (params.Insert (name, value));
	const auto encoded = params.ToBufferExact (std::span (body).subspan (size));
	assert (encoded);
	size += *encoded;
	htobe64buf (body.data () + size, i2p::util::GetMillisecondsSinceEpoch ());
	size += 8;
	assert (size + keys.GetPublic ()->GetSignatureLen () <= body.size ());
	assert (keys.SignVerified ({ body.data (), size }, { body.data () + size, keys.GetSignatureLen () }));
	if (corrupt) body[size] ^= 1;
	SendFrame (socket, I2CP_CREATE_SESSION_MESSAGE, body.data (), size + keys.GetPublic ()->GetSignatureLen ());
	if (expectClosed)
	{
		AssertClosed (socket);
		return 0xFFFF;
	}
	const auto status = ReadFrame (socket, I2CP_SESSION_STATUS_MESSAGE);
	assert (status.size () == 3 && status[2] == expected);
	return bufbe16toh (status.data ());
}

void TestHostLookupProtocolAndLogPrivacy ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	auto & logger = i2p::log::Logger ();
	LogPrint (eLogWarning, "i2cp-redaction-capture-begin");
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	assert (!before.empty ());
	assert (before.back ().text == "i2cp-redaction-capture-begin");
	const auto sequence = before.back ().sequence;

	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));

	auto append16 = [] (std::vector<uint8_t> & buf, uint16_t value)
	{
		buf.push_back ((uint8_t)(value >> 8));
		buf.push_back ((uint8_t)value);
	};
	auto append32 = [] (std::vector<uint8_t> & buf, uint32_t value)
	{
		buf.push_back ((uint8_t)(value >> 24));
		buf.push_back ((uint8_t)(value >> 16));
		buf.push_back ((uint8_t)(value >> 8));
		buf.push_back ((uint8_t)value);
	};
	auto makeHostLookup = [&] (uint16_t sessionID, uint32_t requestID, uint8_t type)
	{
		std::vector<uint8_t> body;
		append16 (body, sessionID);
		append32 (body, requestID);
		append32 (body, 1000);
		body.push_back (type);
		return body;
	};

	// An unsupported lookup type returns proposal 167 result 7.
	{
		auto body = makeHostLookup (0xFFFF, 0x11223344, 5);
		SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, body.data (), body.size ());
		auto reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
		assert (reply.size () == 7 && reply[6] == eI2CPHostReplyLookupTypeUnsupported);
		assert (bufbe16toh (reply.data ()) == 0xFFFF && bufbe32toh (reply.data () + 2) == 0x11223344);
	}
	// A truncated hash lookup returns generic failure without closing the
	// connection.
	{
		auto body = makeHostLookup (0xFFFF, 0x55667788, 0);
		body.resize (body.size () + 10);
		SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, body.data (), body.size ());
		auto reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
		assert (reply.size () == 7 && reply[6] == eI2CPHostReplyFailure);
		assert (bufbe32toh (reply.data () + 2) == 0x55667788);
	}

	// A b33 address carrying the per-client-auth flag needs a BlindingInfo
	// record before decryption; without one the reply is KEY_REQUIRED.
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto id = CreateSession (socket, keys, false);
	{
		const auto b33 = BlindedPublicKey (keys.GetPublic (), true).ToB33 ();
		assert (!b33.empty ());
		const std::string host = b33 + ".b33.i2p";
		auto body = makeHostLookup (id, 0x01020304, 1);
		body.push_back (static_cast<uint8_t> (host.size ()));
		body.insert (body.end (), host.begin (), host.end ());
		SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, body.data (), body.size ());
		auto reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
		assert (reply.size () == 7 && reply[6] == eI2CPHostReplyKeyRequired);
		assert (bufbe16toh (reply.data ()) == id && bufbe32toh (reply.data () + 2) == 0x01020304);
	}

	// Type 4 returns the client-supplied destination directly (with empty
	// LS2 options when no local LeaseSet exists), matching LookupDestJob.
	// Signing keys whose public buffer exceeds the fixed 128-byte field are
	// valid destinations here and must not require GetSigningPublicKeyBuffer.
	{
		uint32_t requestID = 0x05060708;
		for (auto signingType : { SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, SIGNING_KEY_TYPE_RSA_SHA256_2048,
				 SIGNING_KEY_TYPE_ECDSA_SHA512_P521 })
		{
			auto targetKeys = signingType == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
				? keys
				: PrivateKeys::CreateRandomKeys (signingType, CRYPTO_KEY_TYPE_ELGAMAL, true);
			assert (targetKeys.GetPublic () && targetKeys.GetPublic ()->GetSigningKeyType () == signingType);
			if (targetKeys.GetPublic ()->GetSigningPublicKeyLen () > 128)
				assert (targetKeys.GetPublic ()->GetSigningPublicKeyBuffer () == nullptr);
			std::vector<uint8_t> identity (targetKeys.GetPublic ()->GetFullLen ());
			assert (targetKeys.GetPublic ()->ToBuffer (identity.data (), identity.size ()) == identity.size ());
			auto body = makeHostLookup (id, requestID, 4);
			body.insert (body.end (), identity.begin (), identity.end ());
			SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, body.data (), body.size ());
			auto reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
			assert (reply.size () == 7 + identity.size () + 2);
			assert (reply[6] == eI2CPHostReplySuccess);
			assert (bufbe16toh (reply.data ()) == id && bufbe32toh (reply.data () + 2) == requestID);
			i2p::data::IdentityEx parsed (reply.data () + 7, identity.size ());
			assert (parsed.IsValid () && parsed.GetIdentHash () == targetKeys.GetPublic ()->GetIdentHash ());
			assert (parsed.GetSigningKeyType () == signingType);
			assert (reply[reply.size () - 2] == 0 && reply[reply.size () - 1] == 0);

			// A truncated destination is rejected without closing the
			// connection and returns the generic failure layout.
			auto truncated = body;
			truncated.pop_back ();
			SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, truncated.data (), truncated.size ());
			reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
			assert (reply.size () == 7 && reply[6] == eI2CPHostReplyFailure);
			assert (bufbe16toh (reply.data ()) == id && bufbe32toh (reply.data () + 2) == requestID);
			++requestID;
		}
	}

	// DestLookup requires exactly 32 bytes. A longer body must not reply
	// or consume a destination lookup; the following GetDate barrier proves
	// no DestReply frame was queued.
	{
		std::vector<uint8_t> oversized (33, 0x5A);
		SendFrame (socket, I2CP_DEST_LOOKUP_MESSAGE, oversized.data (), oversized.size ());
		SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
		const auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
		assert (date.size () == 8);
	}

	// Hostnames in BlindingInfo diagnostics are untrusted operands and
	// must never reach the log. HostLookup name misses are covered after
	// the address book stops logging raw lookup names.
	const std::string sentinel = "redaction-host-sentinel";
	{
		std::vector<uint8_t> body;
		append16 (body, id);
		body.push_back (0); // auth none
		body.push_back (eI2CPBlindingEndpointHost);
		append16 (body, 7); // EdDSA blind type
		append32 (body, 0);
		body.push_back (static_cast<uint8_t> (sentinel.size ()));
		body.insert (body.end (), sentinel.begin (), sentinel.end ());
		SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, body.data (), body.size ());
	}

	bool outcome = false, authOutcome = false;
	assert (WaitUntil (
		[&]
		{
			const auto records = logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY);
			for (const auto & record : records)
			{
				assert (record.text.find (sentinel) == std::string::npos);
				if (record.text.find ("I2CP: BlindingInfo endpoint type 1 is not supported") != std::string::npos)
					outcome = true;
				if (record.text.find ("I2CP: Blinded LeaseSet needs client auth type") != std::string::npos)
					authOutcome = true;
			}
			return outcome && authOutcome;
		},
		std::chrono::seconds (3)));
	server.Stop ();
}

void TestCreateLeaseSet2KeyInstall ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto id = CreateSession (socket, keys, true);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	const auto published = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto send = [&] (const LeaseSet2CreateFixture & fixture)
	{
		auto payload = BuildLeaseSet2CreateMessage (id, keys, fixture, published);
		SendFrame (socket, I2CP_CREATE_LEASESET2_MESSAGE, payload.data (), payload.size ());
		// Frames are handled in order on the single service thread; this
		// barrier proves the key-install handler completed before inspection.
		SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
		auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
		assert (date.size () == 8);
	};

	// Baseline single legacy ElGamal publication.
	const auto [elgamalA, publicA] = MakeElGamalPair ();
	const auto [elgamalB, publicB] = MakeElGamalPair ();
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, publicA } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ELGAMAL, elgamalA } };
		send (fixture);
	}
	assert (destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ELGAMAL));
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ELGAMAL) == elgamalA);
	const auto * activeA = destination->GetEncryptionPublicKey (CRYPTO_KEY_TYPE_ELGAMAL);
	assert (activeA && !memcmp (activeA, publicA.data (), publicA.size ()));
	auto lease1 = LeaseSetLookupTestAccess::PublishedLeaseSet (*destination);
	assert (lease1);
	// Both halves are well-formed, but the client signed the wrong
	// public key. An already installed key cannot authorize this record.
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, publicB } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ELGAMAL, elgamalA } };
		send (fixture);
		assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);
		assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ELGAMAL) == elgamalA);
	}

	// [valid ECIES-X25519, all-zero ElGamal] is rejected atomically; the
	// prior key map and published LeaseSet remain unchanged and no partial
	// ECIES key is installed.
	auto x25519 = MakeX25519Pair ();
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, x25519.second },
			{ CRYPTO_KEY_TYPE_ELGAMAL, std::vector<uint8_t> (256, 0x44) } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, x25519.first },
			{ CRYPTO_KEY_TYPE_ELGAMAL, std::vector<uint8_t> (256, 0) } };
		send (fixture);
	}
	assert (!destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD).empty ());
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ELGAMAL) == elgamalA);
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);

	// A pre-existing valid ElGamal key must not mask an invalid all-zero
	// replacement as success or publish a new LeaseSet.
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, std::vector<uint8_t> (256, 0x55) } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ELGAMAL, std::vector<uint8_t> (256, 0) } };
		send (fixture);
	}
	assert (destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ELGAMAL));
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ELGAMAL) == elgamalA);
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);

	// An unavailable ML-KEM type is rejected without mutating state. On
	// providers where ML-KEM is available, the reserved EC type still has
	// no install path and is rejected before any map change.
	const auto mlkem = CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD;
	if (!IsSelectableLS2EncryptionKeyType (mlkem))
	{
		auto mlkemPair = MakeX25519Pair ();
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { mlkem, mlkemPair.second } };
		fixture.privateKeys = { { mlkem, mlkemPair.first } };
		send (fixture);
		assert (!destination->SupportsEncryptionType (mlkem));
		assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, mlkem).empty ());
		assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);
	}
	const auto reserved = MakeNonZeroKey (32, 0x77);
	{
		// Type 1 has a defined 64-byte public encoding but Java does
		// not support installing its private scalar for a publication.
		const auto ec = CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC;
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { ec, MakeNonZeroKey (64, 0x32) } };
		fixture.privateKeys = { { ec, reserved } };
		send (fixture);
		assert (!destination->SupportsEncryptionType (ec));
		assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);
	}
	assert (!IsSelectableLS2EncryptionKeyType (static_cast<CryptoKeyType> (2)));
	assert (
		!destination->PrepareEncryptionPrivateKey (static_cast<CryptoKeyType> (2), reserved.data (), reserved.size ()));
	destination->SetECIESx25519EncryptionPrivateKey (
		static_cast<CryptoKeyType> (2), reserved.data (), reserved.size ());
	assert (!destination->SupportsEncryptionType (static_cast<CryptoKeyType> (2)));
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == lease1);

	// Positive multi-key install replaces ElGamal and adds X25519.
	auto x25519B = MakeX25519Pair ();
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, publicB },
			{ CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, x25519B.second } };
		fixture.privateKeys
			= { { CRYPTO_KEY_TYPE_ELGAMAL, elgamalB }, { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, x25519B.first } };
		send (fixture);
	}
	assert (destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ELGAMAL));
	assert (destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ELGAMAL) == elgamalB);
	assert (LeaseSetLookupTestAccess::PrivateKeyOf (*destination, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) == x25519B.first);
	const auto * activeB = destination->GetEncryptionPublicKey (CRYPTO_KEY_TYPE_ELGAMAL);
	assert (activeB && !memcmp (activeB, publicB.data (), publicB.size ()));
	const auto publicKey = destination->GetEncryptionPublicKey (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (publicKey && !memcmp (publicKey, x25519B.second.data (), x25519B.second.size ()));
	auto lease2 = LeaseSetLookupTestAccess::PublishedLeaseSet (*destination);
	assert (lease2 && lease2 != lease1);
	// A complete replacement that no longer advertises X25519 must
	// remove it from both the preferred key and the decryptor map.
	{
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, publicB } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ELGAMAL, elgamalB } };
		send (fixture);
	}
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) != lease2);
	assert (destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ELGAMAL));
	assert (!destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (!destination->GetEncryptionPublicKey (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	std::array<uint8_t, 514> input { };
	std::array<uint8_t, 222> output;
	output.fill (0x4f);
	const auto unchanged = output;
	assert (!destination->Decrypt (input.data (), output.data (), CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (output == unchanged);
	server.Stop ();
}

void TestGetDateConditional ()
{
	using namespace i2p::client;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	auto connect = [&]
	{
		Socket socket (clients);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		return socket;
	};
	constexpr std::string_view routerVersion (I2P_VERSION);
	auto checkDate = [] (const std::vector<uint8_t> & frame) { assert (bufbe64toh (frame.data ()) > 0); };
	auto socket = connect ();
	// No version field in the request: Java replies with the date alone.
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);
	checkDate (date);
	// A non-empty version field makes the router echo its version.
	std::array<uint8_t, 300> request { };
	const auto requestSize = i2p::util::Mapping::WriteString ("2.14.1", request.data (), request.size ());
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, request.data (), requestSize);
	auto versioned = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (versioned.size () == 8 + 1 + routerVersion.size ());
	checkDate (versioned);
	assert (versioned[8] == static_cast<uint8_t> (routerVersion.size ()));
	assert (std::string_view (reinterpret_cast<const char *> (versioned.data () + 9), routerVersion.size ())
		== routerVersion);
	// An empty version string is still a present version.
	const std::array<uint8_t, 1> emptyVersion { 0 };
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, emptyVersion.data (), emptyVersion.size ());
	versioned = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (versioned.size () == 8 + 1 + routerVersion.size ());
	// Options after the version remain accepted by the unauthenticated
	// path as well.
	i2p::util::Mapping options;
	assert (options.Insert ("a", "b"));
	std::array<uint8_t, 512> withOptions { };
	auto withOptionsSize = i2p::util::Mapping::WriteString ("client", withOptions.data (), withOptions.size ());
	withOptionsSize += options.ToBuffer (withOptions.data () + withOptionsSize, withOptions.size () - withOptionsSize);
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, withOptions.data (), withOptionsSize);
	versioned = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (versioned.size () == 8 + 1 + routerVersion.size ());

	auto expectMalformed = [&] (const uint8_t * data, size_t size)
	{
		auto malformed = connect ();
		SendFrame (malformed, I2CP_GET_DATE_MESSAGE, data, size);
		AssertClosed (malformed);
	};
	// Truncated version string.
	const std::array<uint8_t, 1> truncatedVersion { 5 };
	expectMalformed (truncatedVersion.data (), truncatedVersion.size ());
	// Version followed by a truncated options length prefix.
	std::array<uint8_t, 32> truncatedOptions { };
	auto truncatedSize = i2p::util::Mapping::WriteString ("2.14.1", truncatedOptions.data (), truncatedOptions.size ());
	truncatedOptions[truncatedSize++] = 0;
	expectMalformed (truncatedOptions.data (), truncatedSize);
	// Declared mapping length exceeds the body.
	std::array<uint8_t, 32> oversizedOptions { };
	auto oversizedSize = i2p::util::Mapping::WriteString ("2.14.1", oversizedOptions.data (), oversizedOptions.size ());
	htobe16buf (oversizedOptions.data () + oversizedSize, 4);
	oversizedSize += 2;
	expectMalformed (oversizedOptions.data (), oversizedSize);
	// Malformed mapping syntax inside an otherwise complete frame.
	auto badSyntax = withOptions;
	badSyntax[withOptionsSize - 1] = '!';
	expectMalformed (badSyntax.data (), withOptionsSize);

	// SetDate remains available after the rejected requests.
	auto after = connect ();
	SendFrame (after, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	date = ReadFrame (after, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);
	server.Stop ();
}

void TestBandwidthLimits ()
{
	using namespace i2p::client;
	auto setOption = [] (const char * name, uint32_t value)
	{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
	auto clearOption = [] (const char * name) { i2p::config::m_Options.erase (name); };
	const auto previousBandwidth = i2p::context.GetBandwidthLimit ();
	i2p::context.SetBandwidth (300);
	clearOption ("transport.inboundkib");
	clearOption ("transport.outboundkib");
	clearOption ("transport.burstkib");
	assert (i2p::config::TransportBurstKiB () == 256);
	setOption ("transport.burstkib", 0);
	assert (i2p::config::TransportBurstKiB () == 0);
	setOption ("transport.burstkib", 512);
	setOption ("i2cp.inboundlimit", 180);
	setOption ("i2cp.outboundlimit", 90);

	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto field = [] (const std::vector<uint8_t> & frame, size_t index)
	{
		assert (frame.size () == 64);
		return bufbe32toh (frame.data () + index * 4);
	};
	auto readLimits = [&]
	{
		SendFrame (socket, I2CP_GET_BANDWIDTH_LIMITS_MESSAGE, nullptr, 0);
		auto frame = ReadFrame (socket, I2CP_BANDWIDTH_LIMITS_MESSAGE);
		assert (frame.size () == 64);
		return frame;
	};
	// Keep changes to the global option map on the same executor
	// as the handler. Socket delivery alone is not a memory fence.
	auto configure = [&server] (auto change)
	{
		std::packaged_task<void ()> task (std::move (change));
		auto done = task.get_future ();
		boost::asio::post (server.GetService (), [task = std::move (task)] () mutable { task (); });
		assert (done.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
		done.get ();
	};
	auto frame = readLimits ();
	assert (field (frame, 0) == 180);
	assert (field (frame, 1) == 90);
	assert (field (frame, 2) == 300);
	assert (field (frame, 3) == 512);
	assert (field (frame, 4) == 300);
	assert (field (frame, 5) == 512);
	assert (field (frame, 6) == 1);
	for (size_t i = 7; i < 16; ++i) assert (field (frame, i) == 0);

	// Unset client overrides use Java's router * 2 / 3 rule. A burst rate
	// below the steady limit is clamped up to it.
	configure (
		[clearOption, setOption]
		{
			clearOption ("i2cp.inboundlimit");
			clearOption ("i2cp.outboundlimit");
			setOption ("transport.burstkib", 128);
		});
	frame = readLimits ();
	assert (field (frame, 0) == 200);
	assert (field (frame, 1) == 200);
	assert (field (frame, 2) == 300);
	assert (field (frame, 3) == 300);
	assert (field (frame, 4) == 300);
	assert (field (frame, 5) == 300);
	assert (field (frame, 6) == 1);
	for (size_t i = 7; i < 16; ++i) assert (field (frame, i) == 0);

	// Values are clamped to the positive 32-bit range and never truncated.
	configure ([setOption] { setOption ("i2cp.inboundlimit", std::numeric_limits<uint32_t>::max ()); });
	frame = readLimits ();
	assert (field (frame, 0) == static_cast<uint32_t> (std::numeric_limits<int32_t>::max ()));
	configure ([clearOption] { clearOption ("i2cp.inboundlimit"); });

	// Active bursts can differ. The other direction retains its
	// own configured fallback until its budget starts.
	i2p::transport::transports.Budget (true).Reset (600, 900);
	frame = readLimits ();
	assert (field (frame, 0) == 400 && field (frame, 1) == 200);
	assert (field (frame, 2) == 600 && field (frame, 3) == 900);
	assert (field (frame, 4) == 300 && field (frame, 5) == 300);
	i2p::transport::transports.Budget (false).Reset (450, 700);
	frame = readLimits ();
	assert (field (frame, 1) == 300 && field (frame, 4) == 450);
	assert (field (frame, 3) == 900 && field (frame, 5) == 700);
	server.Stop ();
	clearOption ("i2cp.outboundlimit");
	clearOption ("transport.burstkib");
	if (previousBandwidth) i2p::context.SetBandwidth (static_cast<int> (previousBandwidth));
}

template <typename Function> void RunOnService (boost::asio::io_context & service, Function && function);

void TestAuth (bool strict)
{
	using namespace i2p::client;
	const std::string token (64, 'c');
	const std::string prefix = "i2cp:one:";
	const auto text = prefix + token;
	std::array<unsigned char, 32> hash { };
	assert (SHA256 (reinterpret_cast<const unsigned char *> (text.data ()), text.size (), hash.data ()));
	std::string record = prefix;
	constexpr char hex[] = "0123456789abcdef";
	for (auto ch : hash)
	{
		record += hex[ch >> 4];
		record += hex[ch & 15];
	}
	auto auth = std::make_shared<LocalClientAuth> (LocalClientAuth::Service::I2CP, record + "\n");
	boost::asio::io_context ctx;
	I2CPServer server ("127.0.0.1", 0, true, auth, strict);
	server.Start ();
	auto connect = [&]
	{
		Socket socket (ctx);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		return socket;
	};
	for (auto type : { I2CP_GET_DATE_MESSAGE, I2CP_HOST_LOOKUP_MESSAGE, I2CP_DEST_LOOKUP_MESSAGE,
			 I2CP_GET_BANDWIDTH_LIMITS_MESSAGE, I2CP_BLINDING_INFO_MESSAGE })
	{
		auto socket = connect ();
		if (!strict && type == I2CP_DEST_LOOKUP_MESSAGE)
		{
			std::array<uint8_t, 32> hash { };
			SendFrame (socket, type, hash.data (), hash.size ());
			auto reply = ReadFrame (socket, I2CP_DEST_REPLY_MESSAGE);
			assert (reply.size () == hash.size ());
			continue;
		}
		if (!strict && type == I2CP_GET_BANDWIDTH_LIMITS_MESSAGE)
		{
			SendFrame (socket, type, nullptr, 0);
			auto reply = ReadFrame (socket, I2CP_BANDWIDTH_LIMITS_MESSAGE);
			assert (reply.size () == 64);
			continue;
		}
		SendFrame (socket, type, nullptr, 0);
		AssertClosed (socket);
	}
	std::array<uint8_t, 512> date { };
	const auto offset = i2p::util::Mapping::WriteString ("2.14.1", date.data (), date.size ());
	i2p::util::Mapping options;
	assert (options.Insert ("i2cp.username", "one"));
	assert (options.Insert ("i2cp.password", token));
	const auto end = offset + options.ToBuffer (date.data () + offset, date.size () - offset);
	for (bool duplicate : { false, true })
	{
		auto socket = connect ();
		auto wrong = date;
		auto size = end;
		if (duplicate)
		{
			size += i2p::util::Mapping::WriteOption ("i2cp.username", "one", wrong.data () + end, wrong.size () - end);
			htobe16buf (wrong.data () + offset, static_cast<uint16_t> (size - offset - 2));
		}
		else
			wrong[offset + 2 + 1 + std::string_view ("i2cp.password").size () + 2] ^= 1;
		SendFrame (socket, I2CP_GET_DATE_MESSAGE, wrong.data (), size);
		AssertClosed (socket);
	}
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	{
		auto socket = connect ();
		// Strict policy denies direct CREATE before parsing the body. The
		// compatibility path authenticates the login options but rejects a
		// corrupt SessionConfig signature without creating a session.
		CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, !strict, token, true);
	}
	assert (server.GetSessionsList ().empty ()
		&& server.GetAuthenticationFailures () == static_cast<uint64_t> (strict ? 8 : 5));
	auto socket = connect ();
	if (strict)
	{
		SendFrame (socket, I2CP_GET_DATE_MESSAGE, date.data (), end);
		ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	}
	const auto id = CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, false, token);
	assert (server.FindSessionByID (id));
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	ReadFrame (socket, I2CP_SET_DATE_MESSAGE);

	// A typed registration belongs to this connection, including its
	// subsessions. The same account on a second connection cannot use
	// the secret or discover the cached destination through the b33.
	using namespace i2p::data;
	auto makeKeys = []
	{ return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true); };
	auto childKeys = makeKeys ();
	const auto childID = CreateSession (socket, childKeys, true, keys.GetPublic ()->GetEncryptionPublicKey (),
		eI2CPSessionStatusCreated, false, token);
	auto other = connect ();
	SendFrame (other, I2CP_GET_DATE_MESSAGE, date.data (), end);
	ReadFrame (other, I2CP_SET_DATE_MESSAGE);
	auto otherKeys = makeKeys ();
	const auto otherID = CreateSession (other, otherKeys, true, nullptr, eI2CPSessionStatusCreated, false, token);
	auto peer = makeKeys ();
	const auto identity = peer.GetPublic ();
	std::vector<uint8_t> bytes (identity->GetFullLen ());
	assert (identity->ToBuffer (bytes.data (), bytes.size ()) == bytes.size ());
	constexpr std::string_view secret = "synthetic-connection-only";
	const BlindedPublicKey target (identity, true, secret);
	assert (target.IsValid () && target.RequiresClientAuth () && target.RequiresSecret ());
	std::vector<uint8_t> registration (10, 0);
	htobe16buf (registration.data (), id);
	registration[2] = 0x10 | eI2CPBlindingAuthPSK;
	registration[3] = eI2CPBlindingEndpointDestination;
	htobe16buf (registration.data () + 4, SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	registration.insert (registration.end (), bytes.begin (), bytes.end ());
	registration.insert (registration.end (), 32, 0x42);
	registration.push_back (static_cast<uint8_t> (secret.size ()));
	registration.insert (registration.end (), secret.begin (), secret.end ());
	SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	auto lookup = [&] (Socket & client, uint16_t sessionID, const std::string & host, uint8_t expected)
	{
		std::vector<uint8_t> request (12, 0);
		htobe16buf (request.data (), sessionID);
		htobe32buf (request.data () + 2, 0x10203040);
		htobe32buf (request.data () + 6, 1000);
		request[10] = 1;
		request[11] = static_cast<uint8_t> (host.size ());
		request.insert (request.end (), host.begin (), host.end ());
		SendFrame (client, I2CP_HOST_LOOKUP_MESSAGE, request.data (), request.size ());
		const auto reply = ReadFrame (client, I2CP_HOST_REPLY_MESSAGE);
		assert (reply.size () == 7 + (expected == eI2CPHostReplySuccess ? bytes.size () : 0));
		assert (bufbe16toh (reply.data ()) == sessionID && bufbe32toh (reply.data () + 2) == 0x10203040);
		assert (reply[6] == expected);
		if (expected == eI2CPHostReplySuccess)
			assert (!std::memcmp (reply.data () + 7, bytes.data (), bytes.size ()));
	};
	lookup (socket, id, target.ToB33 () + ".b33.i2p", eI2CPHostReplySuccess);
	lookup (socket, childID, target.ToB33 () + ".b32.i2p", eI2CPHostReplySuccess);
	auto primary = server.FindSessionByID (id);
	auto child = server.FindSessionByID (childID);
	auto separate = server.FindSessionByID (otherID);
	assert (primary && child && separate);
	LeaseSetLookupTestAccess::CheckPrivateBlinding (*primary, *child, *separate, peer);
	I2CPBlindingInfo shared;
	assert (!FindI2CPBlindingInfoByBlindedKey (target, shared));
	lookup (other, otherID, target.ToB33 () + ".b33.i2p", eI2CPHostReplySecretAndKeyRequired);
	assert (!FindI2CPBlindingInfoByBlindedKey (target, shared));
	SendFrame (socket, I2CP_DEST_LOOKUP_MESSAGE, identity->GetIdentHash ().data (), IdentHash::len);
	assert (ReadFrame (socket, I2CP_DEST_REPLY_MESSAGE) == bytes);
	// Verify a signed response through the actual request path. Even
	// equal credentials on a second connection have a different owner.
	const auto published = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	LeaseSet2CreateFixture fixture;
	fixture.sections = { { CRYPTO_KEY_TYPE_ELGAMAL, MakeElGamalPair ().second } };
	const auto message = BuildLeaseSet2CreateMessage (id, peer, fixture, published);
	assert (message.size () > 4 && message.back () == 0);
	auto inner = std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_STANDARD_LEASESET2,
		identity, message.data () + 3, message.size () - 4);
	inner->SetExpirationTime ((static_cast<uint64_t> (published) + 300) * 1000);
	using Access = LeaseSetLookupTestAccess;
	std::shared_ptr<LeaseSet2> answer;
	RunOnService (server.GetService (), [&] { answer = Access::OpenPrivateReply (*Access::Pin (*primary), peer, inner, secret); });
	assert (Access::AcceptsPrivateReply (*primary, *answer) && Access::AcceptsPrivateReply (*child, *answer));
	assert (!Access::AcceptsPrivateReply (*separate, *answer));
	htobe16buf (registration.data (), otherID);
	SendFrame (other, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	lookup (other, otherID, target.ToB33 () + ".b33.i2p", eI2CPHostReplySuccess);
	assert (!Access::AcceptsPrivateReply (*separate, *answer));
	htobe16buf (registration.data (), childID);
	SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	lookup (socket, id, target.ToB33 () + ".b33.i2p", eI2CPHostReplySuccess);
	assert (Access::AcceptsPrivateReply (*primary, *answer));
	registration.at (10 + bytes.size ()) ^= 1;
	SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	lookup (socket, id, target.ToB33 () + ".b33.i2p", eI2CPHostReplySuccess);
	assert (!Access::AcceptsPrivateReply (*primary, *answer) && !Access::AcceptsPrivateReply (*child, *answer));
	assert (!Access::Pin (*primary)->FindLeaseSet (identity->GetIdentHash ()));
	registration.at (10 + bytes.size ()) ^= 1;
	SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	lookup (socket, id, target.ToB33 () + ".b33.i2p", eI2CPHostReplySuccess);
	assert (!Access::AcceptsPrivateReply (*primary, *answer));
	// Empty FLAG_SECRET revokes the old binding, including on a
	// hash-only request from another subsession.
	registration.resize (registration.size () - secret.size ());
	registration.back () = 0;
	htobe16buf (registration.data (), childID);
	SendFrame (socket, I2CP_BLINDING_INFO_MESSAGE, registration.data (), registration.size ());
	lookup (socket, id, target.ToB33 () + ".i2p", eI2CPHostReplySecretRequired);
	lookup (socket, childID, identity->GetIdentHash ().ToBase32 () + ".b32.i2p", eI2CPHostReplySecretRequired);
	assert (!FindI2CPBlindingInfoByBlindedKey (target, shared));
	server.Stop ();
}

void TestSendStatuses ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto makeKeys = []
	{ return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true); };
	auto local = makeKeys ();
	const auto id = CreateSession (socket, local, true);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination == session->GetDestination ());
	assert (destination);
	auto status = [&] (uint32_t nonce, uint8_t code)
	{
		auto frame = ReadFrame (socket, I2CP_MESSAGE_STATUS_MESSAGE);
		assert (frame.size () == 15 && bufbe16toh (frame.data ()) == id);
		assert (frame[6] == code && bufbe32toh (frame.data () + 11) == nonce);
	};

	// Real SendMessage without a local LeaseSet. Zero nonce suppresses
	// every status and the following nonce receives Accepted followed by
	// the typed LocalLeaseSet failure.
	auto remote = makeKeys ();
	const auto size = remote.GetPublic ()->GetFullLen ();
	std::vector<uint8_t> send (2 + size + 4 + 1 + 4, 0);
	htobe16buf (send.data (), id);
	assert (remote.GetPublic ()->ToBuffer (send.data () + 2, size) == size);
	htobe32buf (send.data () + 2 + size, 1);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, send.data (), send.size ());
	htobe32buf (send.data () + send.size () - 4, 1);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, send.data (), send.size ());
	status (1, eI2CPMessageStatusAccepted);
	status (1, eI2CPMessageStatusLocalLeaseSet);

	boost::asio::post (destination->GetService (),
		[destination, remote = std::move (remote)] { LeaseSetLookupTestAccess::Deliver (*destination, remote); });
	status (2, 21);
	status (3, 22);
	status (4, 22);
	status (5, 21);
	status (6, 21);
	status (7, eI2CPMessageStatusAccepted);
	status (7, 16);
	const auto identity = local.GetPublic ()->GetIdentHash ();
	auto late = LeaseSetLookupTestAccess::HoldExpired (*destination, identity);
	status (8, eI2CPMessageStatusSendFailureExpired);
	boost::asio::post (destination->GetService (),
		[destination, identity, late = std::move (late)]
		{
			late ();
			LeaseSetLookupTestAccess::ExpireInQueue (*destination, identity);
		});
	status (9, eI2CPMessageStatusSendFailureExpired);
	status (10, eI2CPMessageStatusMetaLeaseSet);
	// An ordered response acts as a barrier for unexpected duplicates.
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	server.Stop ();
}

void TestDelivery (bool fast)
{
	using namespace i2p::client;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto id = CreateSession (socket, keys, fast);
	auto session = server.FindSessionByID (id);
	assert (session);
	const uint8_t payload[] { 1, 2, 3 };
	session->SendMessagePayloadMessage (payload, sizeof (payload));
	if (!fast)
	{
		auto status = ReadFrame (socket, I2CP_MESSAGE_STATUS_MESSAGE);
		assert (status.size () == 15 && status[6] == eI2CPMessageStatusAvailable);
		assert (bufbe16toh (status.data ()) == id && bufbe32toh (status.data () + 2) == 0);
		assert (bufbe32toh (status.data () + 7) == 3 && bufbe32toh (status.data () + 11) == 1);
		status[0] ^= 1;
		SendFrame (socket, I2CP_RECEIVE_BEGIN_MESSAGE, status.data (), 6);
		SendFrame (socket, I2CP_RECEIVE_END_MESSAGE, status.data (), 6);
		status[0] ^= 1;
		SendFrame (socket, I2CP_RECEIVE_BEGIN_MESSAGE, status.data (), 5);
		SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
		ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
		for (auto type : { I2CP_RECEIVE_BEGIN_MESSAGE, I2CP_RECEIVE_END_MESSAGE })
			for (int i = 0; i < 2; ++i) SendFrame (socket, type, status.data (), 6);
	}
	auto data = ReadFrame (socket, I2CP_MESSAGE_PAYLOAD_MESSAGE);
	assert (data.size () == 13 && bufbe16toh (data.data ()) == id);
	assert (bufbe32toh (data.data () + 2) == 0 && bufbe32toh (data.data () + 6) == 3);
	assert (data[10] == 1 && data[11] == 2 && data[12] == 3);
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	if (!fast)
	{
		for (size_t n = 0; n <= I2CP_MAX_RECEIVE_RECORDS; ++n)
			session->SendMessagePayloadMessage (payload, sizeof (payload));
		assert (session->GetReceiveDrops () == 1);
	}
	server.Stop ();
	assert (server.GetSessionsList ().empty ());
}

void TestSignedPeerLists (bool singleThread)
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, singleThread);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	IdentHash peer;
	peer.Fill (7);
	const auto encoded = peer.ToBase64 ();
	// Malformed visibility or client credentials must return INVALID
	// before spending a session ID, even with a valid signature.
	using i2p::util::Mapping;
	for (const auto & bad : { Mapping { { I2CP_PARAM_LEASESET_TYPE, "3x" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "0" } },
			 Mapping { { I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, "4suffix" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "2" } },
			 Mapping { { "i2cp.leaseSetOfflineExpiration", "" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "2x" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_AUTH_TYPE, "3" } },
			 Mapping { { I2CP_PARAM_LEASESET_TYPE, "5" }, { I2CP_PARAM_LEASESET_SECRET, "AQ==" } },
			 Mapping { { I2CP_PARAM_LEASESET_PRIV_KEY, "AQ==" } },
			 Mapping { { std::string (I2CP_PARAM_LEASESET_CLIENT_PSK) + ".0", encoded } },
			 Mapping { { I2CP_PARAM_ENABLE_BLACKLIST, "true!" } },
			 Mapping { { I2CP_PARAM_DONT_PUBLISH_LEASESET, "0x" } } })
	{
		assert (CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusInvalid, false, { }, false, &bad)
			== 0xFFFF);
		assert (server.GetSessionsList ().empty () && !server.FindSessionByIdentHash (ident));
	}
	// Sign the entire malformed mapping. A valid first entry must not
	// hide a truncated second hash or consume the destination's slot.
	for (const auto * option : { I2CP_PARAM_EXPLICIT_PEERS, I2CP_PARAM_TRUSTED_ROUTERS })
	{
		i2p::util::Mapping options;
		assert (options.Insert (option, encoded + ",AQ=="));
		assert (CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusInvalid, false, { }, false, &options)
			== 0xFFFF);
		assert (server.GetSessionsList ().empty () && !server.FindSessionByIdentHash (ident));
	}
	i2p::util::Mapping valid;
	assert (valid.Insert (I2CP_PARAM_TRUSTED_ROUTERS, encoded));
	const auto id = CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, false, { }, false, &valid);
	// Sign exactly the SessionConfig, excluding the routing session ID.
	auto reconfigure = [&] (std::string_view visibility, I2CPSessionStatus expected, bool corrupt = false,
						   bool reversed = false, uint64_t date = i2p::util::GetMillisecondsSinceEpoch (),
						   std::string_view extra = { }, std::string_view value = { })
	{
		std::array<uint8_t, 2048> body { };
		htobe16buf (body.data (), id);
		auto config = std::span (body).subspan (sizeof (id));
		auto pos = keys.GetPublic ()->ToBuffer (config.data (), config.size ());
		assert (pos);
		const auto start = pos;
		pos += 2;
		auto put = [&] (std::string_view name, std::string_view option)
		{
			const auto bytes = Mapping::WriteOption (name, option, config.data () + pos, config.size () - pos);
			assert (bytes);
			pos += bytes;
		};
		if (reversed) put (I2CP_PARAM_TRUSTED_ROUTERS, encoded);
		put (I2CP_PARAM_DONT_PUBLISH_LEASESET, visibility);
		if (!extra.empty ()) put (extra, value);
		htobe16buf (config.data () + start, static_cast<uint16_t> (pos - start - 2));
		htobe64buf (config.data () + pos, date);
		pos += 8;
		assert (keys.SignVerified (config.first (pos), config.subspan (pos, keys.GetSignatureLen ())));
		if (corrupt) config[pos] ^= 1;
		SendFrame (socket, I2CP_RECONFIGURE_SESSION_MESSAGE, body.data (), sizeof (id) + pos + keys.GetSignatureLen ());
		const auto response = ReadFrame (socket, I2CP_SESSION_STATUS_MESSAGE);
		assert (response.size () == 3 && bufbe16toh (response.data ()) == id && response[2] == expected);
	};
	{
		const auto session = server.FindSessionByID (id);
		assert (id != 0xFFFF && session && session == server.FindSessionByIdentHash (ident));
		const auto destination = LeaseSetLookupTestAccess::Pin (*session);
		assert (destination);
		const auto pool = destination->GetTunnelPool ();
		assert (pool && pool->IsActive () && pool->MatchesPeerLists (std::string_view { }, std::string_view (encoded)));
		assert (destination->IsPublic ());
		reconfigure ("true", eI2CPSessionStatusInvalid, true);
		reconfigure ("true", eI2CPSessionStatusInvalid, false, true);
		reconfigure ("true", eI2CPSessionStatusInvalid, false, false, uint64_t { 1 } << 63);
		reconfigure ("true!", eI2CPSessionStatusInvalid);
		const auto date = i2p::util::GetMillisecondsSinceEpoch ();
		reconfigure ("true", eI2CPSessionStatusInvalid, false, false, date, I2CP_PARAM_INBOUND_TUNNEL_LENGTH, "0x");
		reconfigure ("true", eI2CPSessionStatusInvalid, false, false, date, I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, "4x");
		reconfigure ("true", eI2CPSessionStatusInvalid, false, false, date, I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, "4");
		reconfigure ("true", eI2CPSessionStatusInvalid, false, false, date,
			std::string (I2CP_PARAM_LEASESET_CLIENT_PSK) + ".0", encoded);
		assert (destination->IsPublic ());
		reconfigure ("TrUe", eI2CPSessionStatusUpdated);
		reconfigure ("false!", eI2CPSessionStatusInvalid);
		assert (!destination->IsPublic ());
	}
	// A child's explicit first hop must match the inherited trusted list.
	auto child = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto encryption = keys.GetPublic ()->GetEncryptionPublicKey ();
	peer.Fill (8);
	i2p::util::Mapping conflict;
	assert (conflict.Insert (I2CP_PARAM_EXPLICIT_PEERS, peer.ToBase64 ()));
	assert (CreateSession (socket, child, true, encryption, eI2CPSessionStatusInvalid, false, { }, false, &conflict)
		== 0xFFFF);
	assert (server.GetSessionsList ().size () == 1 && server.FindSessionByID (id));
	i2p::util::Mapping compatible;
	assert (compatible.Insert (I2CP_PARAM_EXPLICIT_PEERS, encoded));
	const auto childID
		= CreateSession (socket, child, true, encryption, eI2CPSessionStatusCreated, false, { }, false, &compatible);
	assert (childID != 0xFFFF && childID != id && server.GetSessionsList ().size () == 2);
	auto inherited = server.FindSessionByID (childID);
	assert (inherited);
	auto childDestination = LeaseSetLookupTestAccess::Pin (*inherited);
	assert (childDestination && !childDestination->IsPublic ());
	server.Stop ();
	assert (server.GetSessionsList ().empty ());
}

void TestSubsessions (bool singleThread)
{
	using namespace i2p::client;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, singleThread);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto makeKeys = []
	{
		return i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	};
	auto first = makeKeys (), second = makeKeys ();
	const auto encryption = first.GetPublic ()->GetEncryptionPublicKey ();
	const auto primaryID = CreateSession (socket, first, false);
	auto primary = server.FindSessionByID (primaryID);
	assert (primary);
	assert (CreateSession (socket, first, false, nullptr, eI2CPSessionStatusDuplicate) == 0xFFFF);
	assert (CreateSession (socket, second, true, nullptr, eI2CPSessionStatusInvalid) == 0xFFFF);
	assert (CreateSession (socket, second, true, encryption, eI2CPSessionStatusInvalid, true) == 0xFFFF);
	assert (server.GetSessionsList ().size () == 1);
	const auto childID = CreateSession (socket, second, true, encryption);
	auto child = server.FindSessionByID (childID);
	assert (child && child != primary && childID != primaryID);
	assert (child->GetDestination () != primary->GetDestination ());
	assert (server.GetNumConnections () == 1);

	// The primary negotiated deferred delivery for both destinations.
	const uint8_t a = 1, b = 2;
	primary->SendMessagePayloadMessage (&a, 1);
	child->SendMessagePayloadMessage (&b, 1);
	auto one = ReadFrame (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	auto two = ReadFrame (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	assert (one.size () == 15 && two.size () == 15);
	assert (bufbe16toh (one.data ()) == primaryID && bufbe16toh (two.data ()) == childID);
	assert (bufbe32toh (one.data () + 2) != bufbe32toh (two.data () + 2));
	htobe16buf (two.data (), primaryID);
	SendFrame (socket, I2CP_RECEIVE_BEGIN_MESSAGE, two.data (), 6);
	htobe16buf (two.data (), childID);
	SendFrame (socket, I2CP_RECEIVE_BEGIN_MESSAGE, two.data (), 6);
	SendFrame (socket, I2CP_RECEIVE_BEGIN_MESSAGE, one.data (), 6);
	auto reply = ReadFrame (socket, I2CP_MESSAGE_PAYLOAD_MESSAGE);
	assert (reply.size () == 11 && bufbe16toh (reply.data ()) == childID && reply.back () == b);
	reply = ReadFrame (socket, I2CP_MESSAGE_PAYLOAD_MESSAGE);
	assert (reply.size () == 11 && bufbe16toh (reply.data ()) == primaryID && reply.back () == a);
	SendFrame (socket, I2CP_DESTROY_SESSION_MESSAGE, two.data (), 2);
	auto status = ReadFrame (socket, I2CP_SESSION_STATUS_MESSAGE);
	assert (status.size () == 3 && status[2] == eI2CPSessionStatusDestroyed && bufbe16toh (status.data ()) == childID);
	SendFrame (socket, I2CP_DESTROY_SESSION_MESSAGE, two.data (), 2);
	const auto replacement = CreateSession (socket, second, true, encryption);
	assert (child->GetSessionID () == 0xFFFF && replacement != childID && !server.FindSessionByID (childID));
	child->SendMessagePayloadMessage (&b, 1);
	for (size_t i = 1; i < I2CP_MAX_SUBSESSIONS; ++i)
		assert (CreateSession (socket, makeKeys (), false, encryption) != 0xFFFF);
	assert (CreateSession (socket, makeKeys (), false, encryption, eI2CPSessionStatusRefused) == 0xFFFF);
	assert (server.GetSessionsList ().size () == I2CP_MAX_SUBSESSIONS + 1);
	auto current = server.FindSessionByID (replacement);
	assert (current);
	current->SendMessagePayloadMessage (&b, 1);
	ReadFrame (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	SendFrame (socket, I2CP_DESTROY_SESSION_MESSAGE, one.data (), 2);
	status = ReadFrame (socket, I2CP_SESSION_STATUS_MESSAGE);
	assert (
		status.size () == 3 && status[2] == eI2CPSessionStatusDestroyed && bufbe16toh (status.data ()) == primaryID);
	AssertClosed (socket);
	assert (WaitUntil ([&] { return server.GetSessionsList ().empty (); }, std::chrono::seconds (3)));
	assert (current->GetSessionID () == 0xFFFF && !current->GetDestination ());
	server.Stop ();
}

void TestServerLifecycle ()
{
	using namespace i2p::client;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	const auto endpoint = server.GetEndpoint ();
	server.Start ();
	server.Start ();
	boost::asio::ip::tcp::socket silent (clients), partial (clients);
	silent.connect (endpoint);
	partial.connect (endpoint);
	const std::array<uint8_t, 3> prefix { I2CP_PROTOCOL_BYTE, 0, 0 };
	boost::asio::write (partial, boost::asio::buffer (prefix));
	assert (WaitUntil ([&] { return server.GetNumConnections () == 2; }, std::chrono::seconds (2)));
	assert (server.GetSessionsList ().empty ());
	server.Stop ();
	assert (server.GetNumConnections () == 0);
	AssertClosed (silent);
	AssertClosed (partial);
	server.Stop ();
	server.GetService ().restart ();
	assert (server.GetService ().poll () == 0); // all canceled handlers drained
	server.GetService ().stop ();
	server.Start ();

	// Hold the old executor while the controller closes admission. Start
	// must wait for that generation's join and drain before publishing work.
	std::mutex mutex;
	std::condition_variable changed;
	bool entered = false, release = false;
	boost::asio::post (server.GetService (),
		[&]
		{
			std::unique_lock lock (mutex);
			entered = true;
			changed.notify_all ();
			changed.wait (lock, [&] { return release; });
		});
	{
		std::unique_lock lock (mutex);
		assert (changed.wait_for (lock, std::chrono::seconds (2), [&] { return entered; }));
	}
	// This duplicate owner-thread Stop will execute during the later drain;
	// it must not interrupt that drain or strand its queued cleanup callback.
	boost::asio::post (server.GetService (), [&] { server.Stop (); });
	std::thread stopper ([&] { server.Stop (); });
	assert (WaitUntil ([&] { return server.IsStopping (); }, std::chrono::seconds (2)));
	std::thread starter ([&] { server.Start (); });
	{
		std::lock_guard lock (mutex);
		release = true;
	}
	changed.notify_all ();
	stopper.join ();
	starter.join ();
	assert (!server.IsStopping ());
	boost::asio::ip::tcp::socket restarted (clients);
	restarted.connect (endpoint);
	assert (WaitUntil ([&] { return server.GetNumConnections () == 1; }, std::chrono::seconds (2)));

	// A service-thread shutdown leaves its join to the control thread.
	std::promise<void> stopped;
	auto future = stopped.get_future ();
	boost::asio::post (server.GetService (),
		[&]
		{
			server.Stop ();
			stopped.set_value ();
		});
	assert (future.wait_for (std::chrono::seconds (2)) == std::future_status::ready);
	server.Start ();
	assert (server.GetNumConnections () == 0);
	AssertClosed (restarted);
	server.Stop ();

	// A public session snapshot can outlive the facade. Its terminated
	// session must retain the executor until its timer/socket destructors run.
	std::shared_ptr<I2CPSession> retained;
	{
		auto owner = std::make_unique<I2CPServer> ("127.0.0.1", 0, true);
		owner->Start ();
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (owner->GetService ());
		retained = std::make_shared<I2CPSession> (*owner, socket);
		assert (owner->InsertSession (retained, 0x1234));
		auto snapshot = owner->GetSessionsList ();
		assert (snapshot.size () == 1 && snapshot.front ().second == retained);
		// External publication and retirement share lifetime authority.
		// Race these paths under the sanitizer lanes without fixed sleeps.
		std::barrier retireGate (2);
		std::jthread publisher (
			[&]
			{
				retireGate.arrive_and_wait ();
				for (unsigned i = 0; i < 64; ++i) retained->SendI2CPMessage (I2CP_SET_DATE_MESSAGE, nullptr, 0);
				retained->Stop ();
			});
		retireGate.arrive_and_wait ();
		owner.reset ();
		publisher.join ();
		assert (retained->GetSessionID () == 0xFFFF);
	}
	retained->Stop ();
	retained->SendI2CPMessage (I2CP_SET_DATE_MESSAGE, nullptr, 0);
	retained.reset ();
}

template <typename Function> void RunOnService (boost::asio::io_context & service, Function && function)
{
	std::packaged_task<void ()> task (std::forward<Function> (function));
	auto done = task.get_future ();
	boost::asio::post (service, [task = std::move (task)] () mutable { task (); });
	assert (done.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	done.get ();
}

std::shared_ptr<i2p::tunnel::InboundTunnel> MakeInboundTunnel ()
{
	auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	tunnel->SetState (i2p::tunnel::eTunnelStateEstablished);
	return tunnel;
}

void AttachLeaseTunnels (i2p::client::I2CPDestination & destination,
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels)
{
	auto pool = destination.GetTunnelPool ();
	assert (pool);
	for (const auto & tunnel : tunnels) i2p::tunnel::TunnelPoolTestAccess::AddInbound (*pool, tunnel);
	if (!pool->HasOutboundTunnels ())
	{
		auto outbound = std::make_shared<i2p::tunnel::ZeroHopsOutboundTunnel> ();
		outbound->SetState (i2p::tunnel::eTunnelStateEstablished);
		i2p::tunnel::TunnelPoolTestAccess::AddOutbound (*pool, outbound);
	}
}

std::vector<uint8_t> ReadLeaseSetRequestFrame (Socket & socket, uint16_t sessionID, size_t expectedLeases = 1)
{
	auto frame = ReadFrame (socket, i2p::client::I2CP_REQUEST_VARIABLE_LEASESET_MESSAGE);
	assert (frame.size () >= 3 && bufbe16toh (frame.data ()) == sessionID);
	const size_t numLeases = frame[2];
	assert (numLeases == expectedLeases && frame.size () == 3 + i2p::data::LEASE_SIZE * numLeases);
	return frame;
}

std::vector<uint8_t> ReadLegacyLeaseSetRequestFrame (Socket & socket, uint16_t sessionID, size_t expectedLeases = 1)
{
	auto frame = ReadFrame (socket, i2p::client::I2CP_REQUEST_LEASESET_MESSAGE);
	assert (frame.size () == 3 + (32 + 4) * expectedLeases + 8);
	assert (bufbe16toh (frame.data ()) == sessionID);
	assert (frame[2] == static_cast<uint8_t> (expectedLeases));
	return frame;
}

std::vector<uint8_t> BuildLeaseSet1CreateMessage (
	uint16_t sessionID, const i2p::data::PrivateKeys & keys, const std::shared_ptr<i2p::tunnel::InboundTunnel> & tunnel,
	const std::pair<std::vector<uint8_t>, std::vector<uint8_t>> & encryption)
{
	using namespace i2p::data;
	auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	assert (identity->GetCryptoKeyType () == CRYPTO_KEY_TYPE_ELGAMAL);
	assert (identity->GetSigningKeyType () == SIGNING_KEY_TYPE_DSA_SHA1);
	auto append16 = [&] (std::vector<uint8_t> & buf, uint16_t value)
	{
		buf.push_back (static_cast<uint8_t> (value >> 8));
		buf.push_back (static_cast<uint8_t> (value));
	};
	auto append32 = [&] (std::vector<uint8_t> & buf, uint32_t value)
	{
		buf.push_back (static_cast<uint8_t> (value >> 24));
		buf.push_back (static_cast<uint8_t> (value >> 16));
		buf.push_back (static_cast<uint8_t> (value >> 8));
		buf.push_back (static_cast<uint8_t> (value));
	};
	auto append64 = [&] (std::vector<uint8_t> & buf, uint64_t value)
	{
		for (int shift = 56; shift >= 0; shift -= 8) buf.push_back (static_cast<uint8_t> (value >> shift));
	};
	std::vector<uint8_t> leaseSet (identity->GetFullLen ());
	assert (identity->ToBuffer (leaseSet.data (), leaseSet.size ()) == leaseSet.size ());
	assert (encryption.first.size () == 256 && encryption.second.size () == 256);
	leaseSet.insert (leaseSet.end (), encryption.second.begin (), encryption.second.end ());
	const size_t signingPublicLen = identity->GetSigningPublicKeyLen ();
	leaseSet.resize (leaseSet.size () + signingPublicLen, 0);
	leaseSet.push_back (1); // one lease
	const auto & gateway = tunnel->GetNextIdentHash ();
	leaseSet.insert (leaseSet.end (), gateway.data (), gateway.data () + 32);
	append32 (leaseSet, tunnel->GetNextTunnelID ());
	append64 (leaseSet, i2p::util::GetMillisecondsSinceEpoch () + 300000);
	const size_t signedSize = leaseSet.size ();
	const size_t signatureLen = keys.GetSignatureLen ();
	leaseSet.resize (signedSize + signatureLen);
	assert (keys.SignVerified ({ leaseSet.data (), signedSize }, { leaseSet.data () + signedSize, signatureLen }));
	std::vector<uint8_t> message;
	append16 (message, sessionID);
	const auto signingPrivate = MakeNonZeroKey (identity->GetSigningPrivateKeyLen (), 0x11);
	message.insert (message.end (), signingPrivate.begin (), signingPrivate.end ());
	message.insert (message.end (), encryption.first.begin (), encryption.first.end ());
	message.insert (message.end (), leaseSet.begin (), leaseSet.end ());
	return message;
}

std::vector<uint8_t> ExtractLeaseSet2RawBody (
	const std::vector<uint8_t> & message, const LeaseSet2CreateFixture & fixture)
{
	// Message layout: sessionID(2), storeType(1), raw LS2 body, then the
	// private-key count and length-prefixed private-key sections.
	size_t trailing = 1;
	for (const auto & key : fixture.privateKeys) trailing += 4 + key.second.size ();
	assert (message.size () > 3 + trailing);
	return std::vector<uint8_t> (message.begin () + 3, message.end () - trailing);
}

void TestLeaseSetRequestFudgeFormula ()
{
	using Access = i2p::client::I2CPLeaseSetRequestTestAccess;
	// LS2 raises the requested earliest date to current earliest + 1 s.
	assert (Access::ComputeEndTime (true, 1000000, 500000, 900000) == 1000000);
	assert (Access::ComputeEndTime (true, 1000000, 1000000, 900000) == 1001000);
	assert (Access::ComputeEndTime (true, 1000000, 999500, 900000) == 1000500);
	// LS1 adds MAX_FUDGE (2 s) scaled by the remaining lifetime.
	assert (Access::ComputeEndTime (false, 60000, 0, 60000) == 62000);
	assert (Access::ComputeEndTime (false, 360000, 0, 60000) == 361000);
	assert (Access::ComputeEndTime (false, 660000, 0, 60000) == 660000);
	auto dates = Access::FudgeEndDates (false, { 60000, 90000, 61000 }, 0, 60000);
	assert (dates.size () == 3 && dates[0] == 62000 && dates[1] == 90000 && dates[2] == 62000);
	auto ls2 = Access::FudgeEndDates (true, { 500000, 600000 }, 900000, 900000);
	assert (ls2.size () == 2 && ls2[0] == 901000 && ls2[1] == 901000);
	assert (Access::RetryDelay (1) == std::chrono::seconds (1));
	assert (Access::RetryDelay (2) == std::chrono::seconds (2));
	assert (Access::RetryDelay (3) == std::chrono::seconds (4));
	assert (Access::RetryDelay (4) == std::chrono::seconds (8));
	assert (Access::RetryDelay (100) == std::chrono::seconds (i2p::client::I2CP_LEASESET_RETRY_MAX_DELAY));
}

void TestLeaseSetRequestReceiptAndStaleCompletion ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::util::Mapping options;
	assert (options.Insert ("i2cp.leaseSetType", "3"));
	const auto id = CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, false, { }, false, &options);
	SendClientVersion (socket, "2.14.1");
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	assert (I2CPLeaseSetRequestTestAccess::UsesLS2Fudge (*destination));

	auto inbound1 = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> list1 { inbound1 };
	AttachLeaseTunnels (*destination, list1);
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list1); });
	const auto firstGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	assert (firstGeneration != 0 && I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (I2CPLeaseSetRequestTestAccess::PendingLeaseCount (*destination) == 1);
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 0);
	auto frame = ReadLeaseSetRequestFrame (socket, id);
	assert (!memcmp (frame.data () + 3, inbound1->GetNextIdentHash ().data (), 32));
	assert (bufbe32toh (frame.data () + 3 + 32) == inbound1->GetNextTunnelID ());
	assert (
		bufbe64toh (frame.data () + 3 + 36) == I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, 0));

	// A timeout fails the active request, increments the ladder, and arms
	// a bounded rerequest instead of terminating on the first timeout.
	RunOnService (destination->GetService (),
		[&] { I2CPLeaseSetRequestTestAccess::TriggerTimeout (*destination, firstGeneration); });
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 1);
	assert (I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::TriggerRetry (*destination); });
	const auto secondGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	assert (secondGeneration > firstGeneration);
	assert (I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 1);
	assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
	ReadLeaseSetRequestFrame (socket, id);

	auto pair = MakeX25519Pair ();
	LeaseSet2CreateFixture fixture;
	fixture.sections = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pair.second } };
	fixture.privateKeys = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pair.first } };
	const auto published = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto payload = BuildLeaseSet2CreateMessage (id, keys, fixture, published);
	auto rawBody = ExtractLeaseSet2RawBody (payload, fixture);
	const uint64_t expiration = (static_cast<uint64_t> (published) + 300) * 1000ULL;

	// A completion belonging to the older generation cannot clear the
	// newer pending request.
	RunOnService (destination->GetService (),
		[&]
		{
			destination->LeaseSet2Created (
				NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, firstGeneration);
		});
	assert (I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination) == secondGeneration);
	assert (!LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));

	// The wire handler captures the active generation and settles it.
	SendFrame (socket, I2CP_CREATE_LEASESET2_MESSAGE, payload.data (), payload.size ());
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 0);
	assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
	auto installed = LeaseSetLookupTestAccess::PublishedLeaseSet (*destination);
	assert (installed);

	// Repeated or older completions after settlement leave the installed
	// LeaseSet untouched.
	RunOnService (destination->GetService (),
		[&]
		{
			destination->LeaseSet2Created (
				NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, secondGeneration);
			destination->LeaseSet2Created (
				NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, firstGeneration);
		});
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == installed);

	// A new request is pending when Stop cleans all request state.
	auto inbound2 = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> list2 { inbound2 };
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list2); });
	const auto thirdGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	assert (thirdGeneration > secondGeneration);
	ReadLeaseSetRequestFrame (socket, id);
	server.Stop ();
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 0);
	I2CPLeaseSetRequestTestAccess::TriggerTimeout (*destination, thirdGeneration);
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	destination->LeaseSet2Created (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, thirdGeneration);
	assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == installed);
}

void TestLeaseSetRequestFailureLadder ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto id = CreateSession (socket, keys, true);
	SendClientVersion (socket, "2.14.1");
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	assert (!I2CPLeaseSetRequestTestAccess::UsesLS2Fudge (*destination));
	auto inbound = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { inbound };
	AttachLeaseTunnels (*destination, tunnels);
	RunOnService (
		destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, tunnels); });

	uint64_t generation = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	for (uint32_t failure = 1; failure <= I2CP_MAX_LEASE_FAILS; ++failure)
	{
		assert (generation != 0);
		ReadLeaseSetRequestFrame (socket, id);
		RunOnService (destination->GetService (),
			[&] { I2CPLeaseSetRequestTestAccess::TriggerTimeout (*destination, generation); });
		if (failure < I2CP_MAX_LEASE_FAILS)
		{
			assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == failure);
			assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
			assert (I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
			assert (server.FindSessionByID (id) != nullptr);
			RunOnService (
				destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::TriggerRetry (*destination); });
			const auto next = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
			assert (next > generation);
			assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == failure);
			generation = next;
		}
		else
		{
			assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
			assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
			assert (WaitUntil ([&] { return server.FindSessionByID (id) == nullptr; }, std::chrono::seconds (3)));
			AssertClosed (socket);
		}
	}
	server.Stop ();
}

void TestLeaseSetUnchangedAndRefresh ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto id = CreateSession (socket, keys, true);
	SendClientVersion (socket, "2.14.1");
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	auto inbound1 = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> list1 { inbound1 };
	AttachLeaseTunnels (*destination, list1);

	std::array<uint8_t, 256> encryptionKey { };
	if (const uint8_t * key = destination->GetIdentity ()->GetEncryptionPublicKey ())
		memcpy (encryptionKey.data (), key, encryptionKey.size ());
	auto installed = std::make_shared<LocalLeaseSet> (destination->GetIdentity (), encryptionKey.data (), list1);
	assert (installed->LocalLeaseSet::GetBuffer () && installed->LocalLeaseSet::GetBufferLen ());
	LeaseSetLookupTestAccess::Install (*destination, installed);

	// Same ordered tunnels and a fresh installed LeaseSet: no request is
	// sent (GET_DATE returns before any unexpected frame).
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list1); });
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);

	// Near expiry, the same tunnels force a refresh request.
	const auto identity = destination->GetIdentity ();
	const size_t leaseOffset = identity->GetFullLen () + 256 + identity->GetSigningPublicKeyLen ();
	uint8_t * buffer = installed->LocalLeaseSet::GetBuffer ();
	assert (buffer && buffer[leaseOffset] == 1);
	const uint64_t nearExpiry = i2p::util::GetMillisecondsSinceEpoch () + 30000;
	htobe64buf (buffer + leaseOffset + 1 + 36, nearExpiry);
	installed->SetExpirationTime (nearExpiry);
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list1); });
	const auto firstGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	assert (firstGeneration != 0);
	auto firstFrame = ReadLeaseSetRequestFrame (socket, id);
	assert (!memcmp (firstFrame.data () + 3, inbound1->GetNextIdentHash ().data (), 32));
	assert (bufbe32toh (firstFrame.data () + 3 + 32) == inbound1->GetNextTunnelID ());
	RunOnService (destination->GetService (),
		[&] { I2CPLeaseSetRequestTestAccess::TriggerTimeout (*destination, firstGeneration); });
	assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 1);
	assert (I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));

	// A changed tunnel snapshot issues a new request to the active pool
	// snapshot and cancels the pending retry.
	auto inbound2 = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> list2 { inbound2 };
	RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list2); });
	const auto secondGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
	assert (secondGeneration > firstGeneration);
	assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
	auto secondFrame = ReadLeaseSetRequestFrame (socket, id);
	assert (!memcmp (secondFrame.data () + 3, inbound2->GetNextIdentHash ().data (), 32));
	assert (bufbe32toh (secondFrame.data () + 3 + 32) == inbound2->GetNextTunnelID ());
	assert (bufbe32toh (secondFrame.data () + 3 + 32) != bufbe32toh (firstFrame.data () + 3 + 32));
	server.Stop ();
	assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
}

void TestClientVersionComparatorAndState ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	assert (CompareI2CPClientVersion ("0.9.7", "0.9.7") == 0);
	// Java VersionComparator compares string lengths before parsing the next
	// component, so a trailing separator/digit or suffix makes a string sort
	// after its prefix even when the extra component is empty or zero.
	assert (CompareI2CPClientVersion ("0.9.7-rc", "0.9.7") > 0);
	assert (CompareI2CPClientVersion ("0.9.7_rc", "0.9.7") > 0);
	assert (CompareI2CPClientVersion ("0.9.7", "0.9.7-rc") < 0);
	assert (CompareI2CPClientVersion ("0_9-7", "0.9.7") == 0);
	assert (CompareI2CPClientVersion ("0.9.7.0", "0.9.7") > 0);
	assert (CompareI2CPClientVersion ("0.9.7", "0.9.7.0") < 0);
	assert (CompareI2CPClientVersion ("", "0") < 0);
	assert (CompareI2CPClientVersion ("0", "") > 0);
	assert (CompareI2CPClientVersion ("0.9.6", "0.9.7") < 0);
	assert (CompareI2CPClientVersion ("0.9", "0.9.7") < 0);
	assert (CompareI2CPClientVersion ("0.9.70", "0.9.7") > 0);
	assert (CompareI2CPClientVersion ("2.14.1", "0.9.7") > 0);
	assert (CompareI2CPClientVersion ("1.x2", "1.2") == 0);
	assert (CompareI2CPClientVersion ("1.rc-2", "1.2") == 0);
	assert (CompareI2CPClientVersion ("1.rc-2", "1.1") > 0);
	assert (CompareI2CPClientVersion ("999999999999999999999999999999", "1") < 0);
	assert (CompareI2CPClientVersion ("1", "999999999999999999999999999999") > 0);
	assert (!I2CPClientSupportsVariableLeaseSet (
		std::optional<std::string_view> (std::string_view ("999999999999999999999999999999"))));
	assert (!I2CPClientSupportsVariableLeaseSet (std::nullopt));
	assert (!I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> ()));
	assert (!I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view { })));
	assert (!I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("0.9.6"))));
	assert (!I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("0.9"))));
	assert (I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("0.9.7"))));
	assert (I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("0.9.7-rc"))));
	assert (I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("0.9.70"))));
	assert (I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view ("2.14.1"))));

	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto id = CreateSession (socket, keys, true);
	auto session = server.FindSessionByID (id);
	assert (session);
	assert (!session->GetClientVersion ());
	assert (!session->SupportsVariableLeaseSet ());
	SendClientVersion (socket, "0.9.7");
	assert (session->GetClientVersion () == std::optional<std::string> ("0.9.7"));
	assert (session->SupportsVariableLeaseSet ());
	// A versionless GetDate leaves the stored version unchanged.
	SendVersionlessDate (socket);
	assert (session->GetClientVersion () == std::optional<std::string> ("0.9.7"));
	assert (session->SupportsVariableLeaseSet ());
	// An empty version field is present but selects the legacy format.
	SendClientVersion (socket, "");
	{
		auto version = session->GetClientVersion ();
		assert (version && version->empty ());
		assert (!session->SupportsVariableLeaseSet ());
	}
	SendVersionlessDate (socket);
	{
		auto version = session->GetClientVersion ();
		assert (version && version->empty ());
	}
	SendClientVersion (socket, "0.9.6");
	assert (session->GetClientVersion () == std::optional<std::string> ("0.9.6"));
	assert (!session->SupportsVariableLeaseSet ());
	assert (!session->SetClientVersion (std::string (I2CP_MAX_CLIENT_VERSION_LENGTH + 1, '9')));
	assert (session->GetClientVersion () == std::optional<std::string> ("0.9.6"));
	const std::string maxVersion (I2CP_MAX_CLIENT_VERSION_LENGTH, '9');
	assert (session->SetClientVersion (maxVersion));
	assert (session->GetClientVersion () == maxVersion);

	// Malformed options after a bounded version string terminate the
	// connection without updating the previously stored version.
	SendClientVersion (socket, "0.9.6");
	i2p::util::Mapping options;
	assert (options.Insert ("a", "b"));
	std::array<uint8_t, 512> withOptions { };
	auto withOptionsSize = i2p::util::Mapping::WriteString ("2.14.1", withOptions.data (), withOptions.size ());
	withOptionsSize += options.ToBuffer (withOptions.data () + withOptionsSize, withOptions.size () - withOptionsSize);
	withOptions[withOptionsSize - 1] = '!';
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, withOptions.data (), withOptionsSize);
	AssertClosed (socket);
	assert (session->GetClientVersion () == std::optional<std::string> ("0.9.6"));
	assert (!session->SupportsVariableLeaseSet ());
	server.Stop ();
}

void TestClientVersionSubsessionInheritance ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto first = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto second = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto encryption = first.GetPublic ()->GetEncryptionPublicKey ();
	SendClientVersion (socket, "0.9.7");
	const auto primaryID = CreateSession (socket, first, false);
	const auto childID = CreateSession (socket, second, true, encryption);
	auto primary = server.FindSessionByID (primaryID);
	auto child = server.FindSessionByID (childID);
	assert (primary && child && child != primary);
	assert (primary->GetClientVersion () == std::optional<std::string> ("0.9.7"));
	assert (child->GetClientVersion () == std::optional<std::string> ("0.9.7"));
	assert (child->SupportsVariableLeaseSet ());
	// A connection-level GetDate update reaches existing children.
	SendClientVersion (socket, "0.9.6");
	assert (primary->GetClientVersion () == std::optional<std::string> ("0.9.6"));
	assert (child->GetClientVersion () == std::optional<std::string> ("0.9.6"));
	assert (!child->SupportsVariableLeaseSet ());
	auto destination = LeaseSetLookupTestAccess::Pin (*child);
	assert (destination);
	auto inbound = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { inbound };
	AttachLeaseTunnels (*destination, tunnels);
	RunOnService (
		destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, tunnels); });
	assert (!I2CPLeaseSetRequestTestAccess::PendingVariableFormat (*destination));
	ReadLegacyLeaseSetRequestFrame (socket, childID);
	server.Stop ();
}

void TestLeaseSetRequestFormatSelection ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	const std::string_view emptyVersion;
	struct VersionCase
	{
		std::optional<std::string_view> version;
		bool variable;
	};
	const VersionCase cases[] = {
		{ std::nullopt, false },
		{ std::optional<std::string_view> (emptyVersion), false },
		{ std::optional<std::string_view> (std::string_view ("invalid")), false },
		{ std::optional<std::string_view> (std::string_view ("0.9.6")), false },
		{ std::optional<std::string_view> (std::string_view ("0.9")), false },
		{ std::optional<std::string_view> (std::string_view ("0.9.7")), true },
		{ std::optional<std::string_view> (std::string_view ("0.9.7-rc")), true },
		{ std::optional<std::string_view> (std::string_view ("0.9.70")), true },
		{ std::optional<std::string_view> (std::string_view ("2.14.1")), true },
	};
	for (const auto & entry : cases)
	{
		Socket socket (clients);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		if (entry.version) SendClientVersion (socket, *entry.version);
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		const auto id = CreateSession (socket, keys, true);
		auto session = server.FindSessionByID (id);
		assert (session);
		assert (session->SupportsVariableLeaseSet () == entry.variable);
		if (entry.version)
			assert (session->GetClientVersion () == std::optional<std::string> (std::string (*entry.version)));
		else
			assert (!session->GetClientVersion ());
		auto destination = LeaseSetLookupTestAccess::Pin (*session);
		assert (destination);
		auto inbound = MakeInboundTunnel ();
		const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { inbound };
		AttachLeaseTunnels (*destination, tunnels);
		RunOnService (
			destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, tunnels); });
		assert (I2CPLeaseSetRequestTestAccess::PendingVariableFormat (*destination) == entry.variable);
		if (entry.variable)
		{
			auto frame = ReadLeaseSetRequestFrame (socket, id);
			assert (!memcmp (frame.data () + 3, inbound->GetNextIdentHash ().data (), 32));
			assert (bufbe32toh (frame.data () + 3 + 32) == inbound->GetNextTunnelID ());
			assert (bufbe64toh (frame.data () + 3 + 36)
				== I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, 0));
		}
		else
		{
			auto frame = ReadLegacyLeaseSetRequestFrame (socket, id);
			assert (!memcmp (frame.data () + 3, inbound->GetNextIdentHash ().data (), 32));
			assert (bufbe32toh (frame.data () + 3 + 32) == inbound->GetNextTunnelID ());
			assert (bufbe64toh (frame.data () + frame.size () - 8)
				== I2CPLeaseSetRequestTestAccess::PendingCommonEndDate (*destination));
		}
	}
	server.Stop ();
}

void TestLeaseSetRequestPayloadFormats ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	auto run = [&] (bool variable)
	{
		Socket socket (clients);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		if (variable) SendClientVersion (socket, "0.9.7");
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		const auto id = CreateSession (socket, keys, true);
		auto session = server.FindSessionByID (id);
		assert (session);
		auto destination = LeaseSetLookupTestAccess::Pin (*session);
		assert (destination);
		const uint32_t nowSec = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto inbound1 = MakeInboundTunnel ();
		auto inbound2 = MakeInboundTunnel ();
		inbound1->SetCreationTime (nowSec - 500);
		inbound2->SetCreationTime (nowSec - 100);
		const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { inbound1, inbound2 };
		AttachLeaseTunnels (*destination, tunnels);
		RunOnService (
			destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, tunnels); });
		assert (I2CPLeaseSetRequestTestAccess::PendingVariableFormat (*destination) == variable);
		assert (I2CPLeaseSetRequestTestAccess::PendingLeaseCount (*destination) == 2);
		const uint64_t firstEnd = I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, 0);
		const uint64_t secondEnd = I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, 1);
		assert (firstEnd != secondEnd && firstEnd < secondEnd);
		if (variable)
		{
			auto frame = ReadLeaseSetRequestFrame (socket, id, 2);
			for (size_t i = 0; i < 2; ++i)
			{
				const auto & tunnel = i == 0 ? inbound1 : inbound2;
				const size_t offset = 3 + i * LEASE_SIZE;
				assert (!memcmp (frame.data () + offset, tunnel->GetNextIdentHash ().data (), 32));
				assert (bufbe32toh (frame.data () + offset + 32) == tunnel->GetNextTunnelID ());
				assert (bufbe64toh (frame.data () + offset + 36)
					== I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, i));
			}
		}
		else
		{
			auto frame = ReadLegacyLeaseSetRequestFrame (socket, id, 2);
			size_t offset = 3;
			for (size_t i = 0; i < 2; ++i)
			{
				const auto & tunnel = i == 0 ? inbound1 : inbound2;
				assert (!memcmp (frame.data () + offset, tunnel->GetNextIdentHash ().data (), 32));
				offset += 32;
				assert (bufbe32toh (frame.data () + offset) == tunnel->GetNextTunnelID ());
				offset += 4;
			}
			const uint64_t commonEndDate = bufbe64toh (frame.data () + offset);
			assert (commonEndDate == I2CPLeaseSetRequestTestAccess::PendingCommonEndDate (*destination));
			assert (commonEndDate == firstEnd);
			assert (commonEndDate < secondEnd);
		}
	};
	run (false);
	run (true);
	server.Stop ();
}

void TestLegacyLeaseSetRequestLS2Fudge ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	i2p::util::Mapping options;
	assert (options.Insert ("i2cp.leaseSetType", "3"));
	const auto id = CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, false, { }, false, &options);
	auto session = server.FindSessionByID (id);
	assert (session && !session->SupportsVariableLeaseSet ());
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	assert (I2CPLeaseSetRequestTestAccess::UsesLS2Fudge (*destination));
	auto installedTunnel = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> installedList { installedTunnel };
	AttachLeaseTunnels (*destination, installedList);
	std::array<uint8_t, 256> encryptionKey { };
	if (const uint8_t * key = destination->GetIdentity ()->GetEncryptionPublicKey ())
		memcpy (encryptionKey.data (), key, encryptionKey.size ());
	auto installed
		= std::make_shared<LocalLeaseSet> (destination->GetIdentity (), encryptionKey.data (), installedList);
	assert (installed->LocalLeaseSet::GetBuffer () && installed->LocalLeaseSet::GetBufferLen ());
	const auto identity = destination->GetIdentity ();
	const size_t leaseOffset = identity->GetFullLen () + 256 + identity->GetSigningPublicKeyLen ();
	uint8_t * buffer = installed->LocalLeaseSet::GetBuffer ();
	assert (buffer && buffer[leaseOffset] == 1);
	const uint64_t installedEnd = i2p::util::GetMillisecondsSinceEpoch () + 3600000;
	const uint64_t expectedCommon = installedEnd + 1000;
	htobe64buf (buffer + leaseOffset + 1 + 36, installedEnd);
	installed->SetExpirationTime (installedEnd);
	LeaseSetLookupTestAccess::Install (*destination, installed);
	auto requestedTunnel = MakeInboundTunnel ();
	const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> requestedList { requestedTunnel };
	RunOnService (
		destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, requestedList); });
	assert (!I2CPLeaseSetRequestTestAccess::PendingVariableFormat (*destination));
	auto frame = ReadLegacyLeaseSetRequestFrame (socket, id);
	assert (!memcmp (frame.data () + 3, requestedTunnel->GetNextIdentHash ().data (), 32));
	assert (bufbe32toh (frame.data () + 3 + 32) == requestedTunnel->GetNextTunnelID ());
	assert (bufbe64toh (frame.data () + frame.size () - 8) == expectedCommon);
	assert (I2CPLeaseSetRequestTestAccess::PendingCommonEndDate (*destination) == expectedCommon);
	assert (I2CPLeaseSetRequestTestAccess::PendingLeaseEndDate (*destination, 0) == expectedCommon);
	assert (I2CPLeaseSetRequestTestAccess::PendingEarliestEndDate (*destination) == expectedCommon);
	assert (I2CPLeaseSetRequestTestAccess::PendingLatestEndDate (*destination) == expectedCommon);
	server.Stop ();
}

void TestLegacyLeaseSetRequestResponses ()
{
	using namespace i2p::client;
	using namespace i2p::data;
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	{
		Socket socket (clients);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		auto keys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		const auto id = CreateSession (socket, keys, true);
		auto session = server.FindSessionByID (id);
		assert (session && !session->SupportsVariableLeaseSet ());
		auto destination = LeaseSetLookupTestAccess::Pin (*session);
		assert (destination);
		auto inbound1 = MakeInboundTunnel ();
		const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> list1 { inbound1 };
		AttachLeaseTunnels (*destination, list1);
		RunOnService (
			destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, list1); });
		const auto firstGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
		assert (firstGeneration != 0);
		ReadLegacyLeaseSetRequestFrame (socket, id);
		RunOnService (destination->GetService (),
			[&] { I2CPLeaseSetRequestTestAccess::TriggerTimeout (*destination, firstGeneration); });
		assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
		assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 1);
		assert (I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));

		auto pair = MakeX25519Pair ();
		LeaseSet2CreateFixture fixture;
		fixture.sections = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pair.second } };
		fixture.privateKeys = { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pair.first } };
		const auto published = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto payload = BuildLeaseSet2CreateMessage (id, keys, fixture, published);
		auto rawBody = ExtractLeaseSet2RawBody (payload, fixture);
		const uint64_t expiration = (static_cast<uint64_t> (published) + 300) * 1000ULL;

		// A completion for the timed-out generation is stale while no
		// successor is pending, both internally and on the wire.
		RunOnService (destination->GetService (),
			[&]
			{
				destination->LeaseSet2Created (
					NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, firstGeneration);
			});
		assert (!LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));
		SendFrame (socket, I2CP_CREATE_LEASESET2_MESSAGE, payload.data (), payload.size ());
		SendVersionlessDate (socket);
		assert (!LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));
		assert (I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
		assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));

		// The retry creates a successor. Internal stale completions are
		// fenced by generation; a late wire response cannot be matched
		// to a request and settles the active successor.
		RunOnService (destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::TriggerRetry (*destination); });
		const auto secondGeneration = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
		assert (secondGeneration > firstGeneration);
		ReadLegacyLeaseSetRequestFrame (socket, id);
		RunOnService (destination->GetService (),
			[&]
			{
				destination->LeaseSet2Created (
					NETDB_STORE_TYPE_STANDARD_LEASESET2, rawBody.data (), rawBody.size (), expiration, firstGeneration);
			});
		assert (!LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));
		assert (I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination) == secondGeneration);
		SendFrame (socket, I2CP_CREATE_LEASESET2_MESSAGE, payload.data (), payload.size ());
		SendVersionlessDate (socket);
		assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
		assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 0);
		assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
		auto installed = LeaseSetLookupTestAccess::PublishedLeaseSet (*destination);
		assert (installed);

		// Repeated settlement of the same response is rejected.
		SendFrame (socket, I2CP_CREATE_LEASESET2_MESSAGE, payload.data (), payload.size ());
		SendVersionlessDate (socket);
		assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination) == installed);
		assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
	}
	// CreateLeaseSet (type 4) is accepted for both request formats.
	for (bool variable : { false, true })
	{
		Socket socket (clients);
		socket.connect (server.GetEndpoint ());
		boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
		if (variable) SendClientVersion (socket, "0.9.7");
		auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_DSA_SHA1, CRYPTO_KEY_TYPE_ELGAMAL, true);
		const auto id = CreateSession (socket, keys, true);
		auto session = server.FindSessionByID (id);
		assert (session && session->SupportsVariableLeaseSet () == variable);
		auto destination = LeaseSetLookupTestAccess::Pin (*session);
		assert (destination);
		auto inbound = MakeInboundTunnel ();
		const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { inbound };
		AttachLeaseTunnels (*destination, tunnels);
		RunOnService (
			destination->GetService (), [&] { I2CPLeaseSetRequestTestAccess::PostCreate (*destination, tunnels); });
		const auto generation = I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination);
		assert (generation != 0);
		if (variable)
			ReadLeaseSetRequestFrame (socket, id);
		else
			ReadLegacyLeaseSetRequestFrame (socket, id);
		const auto encryption = MakeElGamalPair ();
		auto payload = BuildLeaseSet1CreateMessage (id, keys, inbound, encryption);
		// Changing only the private half must neither settle the pending
		// request nor let this destination install a decryptor.
		const auto privateOffset = 2 + keys.GetPublic ()->GetSigningPrivateKeyLen ();
		payload[privateOffset] ^= 1;
		SendFrame (socket, I2CP_CREATE_LEASESET_MESSAGE, payload.data (), payload.size ());
		SendVersionlessDate (socket);
		assert (I2CPLeaseSetRequestTestAccess::PendingGeneration (*destination) == generation);
		assert (!LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));
		assert (!destination->SupportsEncryptionType (CRYPTO_KEY_TYPE_ELGAMAL));
		payload[privateOffset] ^= 1;
		SendFrame (socket, I2CP_CREATE_LEASESET_MESSAGE, payload.data (), payload.size ());
		SendVersionlessDate (socket);
		assert (!I2CPLeaseSetRequestTestAccess::HasPending (*destination));
		assert (I2CPLeaseSetRequestTestAccess::FailureCount (*destination) == 0);
		assert (!I2CPLeaseSetRequestTestAccess::RetryArmed (*destination));
		assert (LeaseSetLookupTestAccess::PublishedLeaseSet (*destination));
		const auto * active = destination->GetEncryptionPublicKey (CRYPTO_KEY_TYPE_ELGAMAL);
		assert (active && !memcmp (active, encryption.second.data (), encryption.second.size ()));
	}
	server.Stop ();
}
} // namespace

int main ()
{
	using namespace i2p::client;

	I2CPServer server ("127.0.0.1", 0, true);

	// Sentinel and collision handling. The identifier is assigned only
	// when the insertion succeeds.
	{
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto session = std::make_shared<I2CPSession> (server, socket);
		assert (session->GetSessionID () == 0xFFFF);
		assert (!server.InsertSession (session, 0xFFFF));
		assert (session->GetSessionID () == 0xFFFF);
		assert (server.InsertSession (session, 0x1234));
		assert (session->GetSessionID () == 0x1234);
		assert (server.FindSessionByID (0x1234) == session);

		auto otherSocket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto other = std::make_shared<I2CPSession> (server, otherSocket);
		assert (!server.InsertSession (other, 0x1234));
		assert (other->GetSessionID () == 0xFFFF);
		assert (server.InsertSession (other, 0x4321));
		assert (other->GetSessionID () == 0x4321);

		// Removing the first session must not disturb the second one.
		server.RemoveSession (0x1234);
		assert (server.FindSessionByID (0x1234) == nullptr);
		assert (server.FindSessionByID (0x4321) == other);
		server.RemoveSession (0x4321);
	}

	server.Start ();

	// Idempotent termination, marshalled from the test thread to the
	// service thread, must remove exactly the inserted identifier.
	{
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto session = std::make_shared<I2CPSession> (server, socket);
		assert (server.InsertSession (session, 0x2222));
		uint16_t id = session->GetSessionID ();
		session->Stop ();
		session->Stop ();
		assert (WaitUntil ([&] { return server.FindSessionByID (id) == nullptr; }, std::chrono::seconds (2)));
		assert (session->GetSessionID () == 0xFFFF);
	}

	// A destination stopping itself from its own worker must stop its
	// executor without self-joining or detaching; a later external Stop()
	// joins the worker and releases the self-reference.
	{
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto owner = std::make_shared<I2CPSession> (server, socket);
		i2p::util::Mapping params;
		auto destination = std::make_shared<RunnableI2CPDestination> (owner, MakeIdentity (), false, params);
		destination->Start ();
		auto & service = destination->GetService ();
		boost::asio::post (service, [destination] () { destination->Stop (); });
		assert (WaitUntil ([&] { return service.stopped (); }, std::chrono::seconds (2)));
		// Repeated calls after self-stop must not self-join or re-enter stop.
		destination->Stop ();
		destination->Stop ();
		// Drop the caller's ownership and prove the stopped context's timer
		// handlers do not keep the destination alive.
		std::weak_ptr<RunnableI2CPDestination> stoppedDestination = destination;
		destination.reset ();
		assert (WaitUntil ([&] { return stoppedDestination.expired (); }, std::chrono::seconds (30)));
	}

	// A queued LeaseSet callback must not keep a stopped destination alive
	// through the destination-owned io_context. Hold the service thread in a
	// blocker so Stop() can stop the context while the callback remains queued.
	{
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto owner = std::make_shared<I2CPSession> (server, socket);
		i2p::util::Mapping params;
		auto destination = std::make_shared<TestRunnableI2CPDestination> (owner, MakeIdentity (), false, params);
		destination->Start ();
		auto & service = destination->GetService ();
		std::mutex mutex;
		std::condition_variable changed;
		bool entered = false;
		bool release = false;
		boost::asio::post (service,
			[&]
			{
				std::unique_lock<std::mutex> lock (mutex);
				entered = true;
				changed.notify_all ();
				changed.wait (lock, [&] { return release; });
			});
		{
			std::unique_lock<std::mutex> lock (mutex);
			assert (changed.wait_for (lock, std::chrono::seconds (2), [&] { return entered; }));
		}
		destination->QueueLeaseSetCreation ();
		std::weak_ptr<TestRunnableI2CPDestination> weak = destination;
		std::thread stopper ([&] { destination->Stop (); });
		assert (WaitUntil ([&] { return service.stopped (); }, std::chrono::seconds (2)));
		{
			std::lock_guard<std::mutex> lock (mutex);
			release = true;
		}
		changed.notify_all ();
		stopper.join ();
		destination.reset ();
		assert (weak.expired ());
	}

	// The concurrent-connection counter is charged only by HandleAccept: a
	// session built directly never releases an uncharged slot, so repeated
	// termination cannot underflow the counter.
	assert (server.GetNumConnections () == 0);
	{
		auto socket = std::make_shared<boost::asio::ip::tcp::socket> (server.GetService ());
		auto session = std::make_shared<I2CPSession> (server, socket);
		session->Stop ();
		session->Stop ();
	}
	assert (server.GetNumConnections () == 0);
	assert (server.GetAdmissionPolicy ().maxConnections >= 1);
	assert (server.GetAdmissionPolicy ().maxSessions >= 1);

	server.Stop ();
	TestHostLookupProtocolAndLogPrivacy ();
	TestCreateLeaseSet2KeyInstall ();
	TestGetDateConditional ();
	TestServerLifecycle ();
	TestAuth (true);
	TestAuth (false);
	TestSendStatuses ();
	TestDelivery (false);
	TestDelivery (true);
	TestSignedPeerLists (true);
	TestSignedPeerLists (false);
	TestSubsessions (true);
	TestSubsessions (false);
	TestLeaseSetRequestFudgeFormula ();
	TestLeaseSetRequestReceiptAndStaleCompletion ();
	TestLeaseSetRequestFailureLadder ();
	TestLeaseSetUnchangedAndRefresh ();
	TestClientVersionComparatorAndState ();
	TestClientVersionSubsessionInheritance ();
	TestLeaseSetRequestFormatSelection ();
	TestLeaseSetRequestPayloadFormats ();
	TestLegacyLeaseSetRequestLS2Fudge ();
	TestLegacyLeaseSetRequestResponses ();
	// This fixture initializes process-wide transport budgets.
	TestBandwidthLimits ();
	assert (GetI2CPHostLookupTimeoutMilliseconds (0) == 15000);
	assert (GetI2CPHostLookupTimeoutMilliseconds (1000) == 1000);
	assert (GetI2CPHostLookupTimeoutMilliseconds (1500) == 1500);
	assert (GetI2CPHostLookupTimeoutMilliseconds (1501) == 1001);
	assert (GetI2CPHostLookupTimeoutMilliseconds (15000) == 14500);
	return 0;
}
