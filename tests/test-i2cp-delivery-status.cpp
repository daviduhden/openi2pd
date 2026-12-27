/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2cp delivery status parity.
 *
 * Exercises the I2CP pending-delivery state machine over real loopback
 * sockets and deterministic in-process garlic sessions. No router,
 * tunnel or external network is used.
 *
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

#include "I2CP.h"
#include "ClientContext.h"
#include "Config.h"
#include "Crypto.h"
#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Garlic.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Log.h"
#include "RouterContext.h"
#include "Timestamp.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelConfig.h"
#include "TunnelPool.h"
#include "version.h"

namespace i2p
{
namespace tunnel
{
	// The test owns a real pool so I2CP readiness checks see explicit
	// established inbound/outbound tunnels without a running router.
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
} // namespace tunnel

namespace garlic
{
	// Existing test access name is already a friend of the ratchet session.
	struct RatchetSessionKeyTestAccess
	{
		static size_t DeliveryAckCount (const ECIESX25519AEADRatchetSession & session)
		{
			std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
			return session.m_DeliveryAcks.size ();
		}
	};
} // namespace garlic

namespace client
{
	struct LeaseSetLookupTestAccess
	{
		static auto Pin (I2CPSession & session) { return session.PinDestination (); }

		static void InstallLocalLeaseSet (I2CPDestination & destination)
		{
			using namespace i2p::data;
			auto identity = destination.GetIdentity ();
			assert (identity);
			std::array<uint8_t, 256> encryptionKey { };
			if (const uint8_t * key = identity->GetEncryptionPublicKey ())
				memcpy (encryptionKey.data (), key, encryptionKey.size ());
			auto leaseSet = std::make_shared<LocalLeaseSet> (
				identity, encryptionKey.data (), std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> { });
			// Check the LS1 storage before publishing the base pointer.
			assert (leaseSet->LocalLeaseSet::GetBuffer ());
			assert (leaseSet->LocalLeaseSet::GetBufferLen ());
			leaseSet->SetExpirationTime ((static_cast<uint64_t> (i2p::util::GetSecondsSinceEpoch ()) + 300) * 1000ULL);
			destination.SetPublic (false);
			destination.SetLeaseSet (leaseSet);
		}

		static void SetRoutingSession (I2CPSession & owner, const data::IdentHash & key,
			std::shared_ptr<i2p::garlic::GarlicRoutingSession> session)
		{
			std::lock_guard lock (owner.m_RoutingSessionsMutex);
			owner.m_RoutingSessions[key] = std::move (session);
		}

		static void ClearRoutingSessions (I2CPSession & owner)
		{
			std::lock_guard lock (owner.m_RoutingSessionsMutex);
			owner.m_RoutingSessions.clear ();
		}
	};

	struct I2CPDeliveryTestAccess
	{
		static std::optional<I2CPMessageStatus> CheckRemote (
			I2CPDestination & destination, const i2p::data::LeaseSet & leaseSet, const i2p::data::IdentHash & expected)
		{
			return destination.CheckRemoteLeaseSetFailure (leaseSet, expected);
		}
	};
} // namespace client
} // namespace i2p

namespace
{
using namespace i2p::client;
using namespace i2p::data;
using Socket = boost::asio::ip::tcp::socket;

bool WaitUntil (const std::function<bool ()> & predicate, std::chrono::milliseconds timeout)
{
	auto deadline = std::chrono::steady_clock::now () + timeout;
	while (std::chrono::steady_clock::now () < deadline)
	{
		if (predicate ()) return true;
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	return predicate ();
}

PrivateKeys MakeKeys (CryptoKeyType crypto = CRYPTO_KEY_TYPE_ELGAMAL)
{
	return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, crypto, true);
}

void SendFrame (Socket & socket, uint8_t type, const uint8_t * data, size_t len)
{
	auto frame = CreateI2CPMessageFrame (type, data, len);
	assert (frame);
	boost::asio::write (socket, boost::asio::buffer (frame->buf, frame->len));
}

std::vector<uint8_t> ReadFrameOfType (Socket & socket, uint8_t expectedType)
{
	std::array<uint8_t, I2CP_HEADER_SIZE> header { };
	assert (WaitUntil ([&] { return socket.available () >= header.size (); }, std::chrono::seconds (3)));
	boost::asio::read (socket, boost::asio::buffer (header));
	assert (header[4] == expectedType);
	const auto length = bufbe32toh (header.data ());
	assert (length <= I2CP_MAX_MESSAGE_LENGTH);
	std::vector<uint8_t> message (length);
	assert (WaitUntil ([&] { return socket.available () >= length; }, std::chrono::seconds (3)));
	boost::asio::read (socket, boost::asio::buffer (message));
	return message;
}

std::vector<uint8_t> ReadStatusFrame (Socket & socket, uint16_t sessionID, uint32_t nonce, uint8_t code)
{
	auto frame = ReadFrameOfType (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	assert (frame.size () == 15);
	assert (bufbe16toh (frame.data ()) == sessionID);
	assert (frame[6] == code);
	assert (bufbe32toh (frame.data () + 11) == nonce);
	return frame;
}

void Barrier (Socket & socket)
{
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrameOfType (socket, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);
}

uint16_t CreateSession (Socket & socket, const PrivateKeys & keys, bool reliabilityNone = false, bool fast = false,
	const uint8_t * sharedEncryptionKey = nullptr)
{
	std::array<uint8_t, 2048> body { };
	auto size = keys.GetPublic ()->ToBuffer (body.data (), body.size ());
	assert (size);
	if (sharedEncryptionKey) memcpy (body.data (), sharedEncryptionKey, 256);
	i2p::util::Mapping params;
	if (reliabilityNone) assert (params.Insert ("i2cp.messageReliability", "none"));
	if (fast) assert (params.Insert ("i2cp.fastReceive", "true"));
	size += params.ToBuffer (body.data () + size, body.size () - size);
	htobe64buf (body.data () + size, i2p::util::GetMillisecondsSinceEpoch ());
	size += 8;
	assert (size + keys.GetPublic ()->GetSignatureLen () <= body.size ());
	assert (keys.SignVerified ({ body.data (), size }, { body.data () + size, keys.GetSignatureLen () }));
	SendFrame (socket, I2CP_CREATE_SESSION_MESSAGE, body.data (), size + keys.GetPublic ()->GetSignatureLen ());
	auto status = ReadFrameOfType (socket, I2CP_SESSION_STATUS_MESSAGE);
	assert (status.size () == 3 && status[2] == eI2CPSessionStatusCreated);
	return bufbe16toh (status.data ());
}

std::vector<uint8_t> MakeSendTo (uint16_t sessionID, const IdentityEx & target, const std::vector<uint8_t> & payload,
	uint32_t nonce, bool expires = false, uint16_t flags = 0, uint64_t expiration = 0)
{
	std::vector<uint8_t> message (2, 0);
	htobe16buf (message.data (), sessionID);
	std::array<uint8_t, 1024> identity { };
	const auto identityLen = target.ToBuffer (identity.data (), identity.size ());
	assert (identityLen);
	message.insert (message.end (), identity.data (), identity.data () + identityLen);
	std::array<uint8_t, 4> length { };
	htobe32buf (length.data (), static_cast<uint32_t> (payload.size ()));
	message.insert (message.end (), length.begin (), length.end ());
	message.insert (message.end (), payload.begin (), payload.end ());
	std::array<uint8_t, 4> nonceBuf { };
	htobe32buf (nonceBuf.data (), nonce);
	message.insert (message.end (), nonceBuf.begin (), nonceBuf.end ());
	if (expires)
	{
		std::array<uint8_t, 2> flagBuf { };
		htobe16buf (flagBuf.data (), flags);
		message.insert (message.end (), flagBuf.begin (), flagBuf.end ());
		for (int i = 5; i >= 0; --i) message.push_back (static_cast<uint8_t> (expiration >> (i * 8)));
	}
	return message;
}

class CaptureOutboundTunnel final : public i2p::tunnel::OutboundTunnel
{
public:
	CaptureOutboundTunnel ()
		: OutboundTunnel (std::make_shared<i2p::tunnel::ZeroHopsTunnelConfig> ())
	{
		SetState (i2p::tunnel::eTunnelStateEstablished);
	}

	void SendTunnelDataMsgs (const std::vector<i2p::tunnel::TunnelMessageBlock> & msgs) override
	{
		std::lock_guard lock (m_Mutex);
		for (const auto & msg : msgs)
			if (msg.data) ++m_Count;
	}

	size_t Count () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Count;
	}

private:
	mutable std::mutex m_Mutex;
	size_t m_Count = 0;
};

class CaptureRoutingSession final : public i2p::garlic::GarlicRoutingSession
{
public:
	CaptureRoutingSession (i2p::garlic::GarlicDestination * owner, std::shared_ptr<i2p::garlic::GarlicRoutingPath> path)
		: GarlicRoutingSession (owner, false)
	{
		SetSharedRoutingPath (std::move (path));
	}

	std::shared_ptr<i2p::I2NPMessage> WrapSingleMessage (
		std::shared_ptr<const i2p::I2NPMessage> msg, i2p::garlic::GarlicDeliveryOptions options) override
	{
		std::lock_guard lock (m_Mutex);
		++m_Wrapped;
		m_Tokens.push_back (options.deliveryToken);
		assert (msg);
		return i2p::NewI2NPMessage ();
	}

	bool IsReadyToSend () const override { return true; }

	std::vector<uint32_t> Tokens () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Tokens;
	}
	size_t Wrapped () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Wrapped;
	}

private:
	mutable std::mutex m_Mutex;
	std::vector<uint32_t> m_Tokens;
	size_t m_Wrapped = 0;
};

std::shared_ptr<i2p::garlic::GarlicRoutingPath> MakeCapturePath (std::shared_ptr<CaptureOutboundTunnel> tunnel)
{
	auto lease = std::make_shared<Lease> ();
	lease->tunnelGateway.Fill (0x44);
	lease->tunnelID = 0x1234;
	lease->endDate = i2p::util::GetMillisecondsSinceEpoch () + 60 * 1000;
	lease->isUpdated = false;
	return std::make_shared<i2p::garlic::GarlicRoutingPath> (
		i2p::garlic::GarlicRoutingPath { tunnel, lease, 10000, 0 });
}

void InstallListener (I2CPDestination & destination)
{
	LeaseSetLookupTestAccess::InstallLocalLeaseSet (destination);
	auto pool = destination.GetTunnelPool ();
	assert (pool);
	auto inbound = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	inbound->SetState (i2p::tunnel::eTunnelStateEstablished);
	auto outbound = std::make_shared<CaptureOutboundTunnel> ();
	i2p::tunnel::TunnelPoolTestAccess::AddInbound (*pool, inbound);
	i2p::tunnel::TunnelPoolTestAccess::AddOutbound (*pool, outbound);
}

// ElGamal routing destination backed by a signed LS1 with a live lease.
std::vector<uint8_t> BuildLeaseSet1 (const PrivateKeys & keys, uint64_t leaseEnd)
{
	std::vector<uint8_t> buffer;
	std::array<uint8_t, 1024> identity { };
	const auto identityLen = keys.GetPublic ()->ToBuffer (identity.data (), identity.size ());
	assert (identityLen);
	buffer.insert (buffer.end (), identity.data (), identity.data () + identityLen);
	const uint8_t * encryptionKey = keys.GetPublic ()->GetEncryptionPublicKey ();
	assert (encryptionKey);
	buffer.insert (buffer.end (), encryptionKey, encryptionKey + 256);
	buffer.resize (buffer.size () + keys.GetPublic ()->GetSigningPublicKeyLen (), 0);
	buffer.push_back (1);
	buffer.resize (buffer.size () + 32, 0x21);
	std::array<uint8_t, 4> tunnelID { };
	htobe32buf (tunnelID.data (), 0x2000);
	buffer.insert (buffer.end (), tunnelID.begin (), tunnelID.end ());
	std::array<uint8_t, 8> end { };
	htobe64buf (end.data (), leaseEnd);
	buffer.insert (buffer.end (), end.begin (), end.end ());
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ()));
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

class ElGamalOwner final : public i2p::garlic::GarlicDestination
{
public:
	explicit ElGamalOwner (bool addInbound)
		: m_Pool (std::make_shared<i2p::tunnel::TunnelPool> (2, 2, 1, 1, 0, 0, false))
	{
		if (addInbound)
		{
			auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
			tunnel->SetState (i2p::tunnel::eTunnelStateEstablished);
			i2p::tunnel::TunnelPoolTestAccess::AddInbound (*m_Pool, tunnel);
		}
		auto keys = MakeKeys ();
		m_Identity = keys.GetPublic ();
	}

	bool Decrypt (const uint8_t *, uint8_t *, CryptoKeyType) const override { return false; }
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	std::shared_ptr<const LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return m_Pool; }

	void HandleDeliveryStatusAcknowledgement (uint32_t token) override
	{
		std::lock_guard lock (m_AckMutex);
		m_Acks.push_back (token);
	}

	void DeliverToken (uint32_t token) { HandleDeliveryStatusMessage (token); }
	std::vector<uint32_t> Acks () const
	{
		std::lock_guard lock (m_AckMutex);
		return m_Acks;
	}

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }
	bool HandleCloveI2NPMessage (
		i2p::I2NPMessageType, const uint8_t *, size_t, uint32_t, i2p::garlic::ECIESX25519AEADRatchetSession *) override
	{
		return false;
	}

private:
	std::shared_ptr<i2p::tunnel::TunnelPool> m_Pool;
	std::shared_ptr<const IdentityEx> m_Identity;
	mutable std::mutex m_AckMutex;
	std::vector<uint32_t> m_Acks;
};

// Small ECIES destination used to complete a real ratchet exchange and
// observe the callback token.
class RatchetDestination final : public i2p::garlic::GarlicDestination
{
public:
	RatchetDestination ()
	{
		m_Keys.GenerateKeys ();
		std::array<uint8_t, 32> signing { };
		for (size_t i = 0; i < signing.size (); ++i) signing[i] = static_cast<uint8_t> (0x50 + i);
		m_Identity = std::make_shared<IdentityEx> (m_Keys.GetPublicKey (), signing.data (),
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	}

	const uint8_t * GetPublicKey () const { return m_Keys.GetPublicKey (); }
	bool Decrypt (const uint8_t * encrypted, uint8_t * data, CryptoKeyType) const override
	{
		return m_Keys.Agree (encrypted, data);
	}
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	bool SupportsEncryptionType (CryptoKeyType type) const override
	{
		return type == CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	}
	const uint8_t * GetEncryptionPublicKey (CryptoKeyType type) const override
	{
		return SupportsEncryptionType (type) ? m_Keys.GetPublicKey () : nullptr;
	}
	CryptoKeyType GetRatchetsHighestCryptoType () const override { return CRYPTO_KEY_TYPE_ECIES_X25519_AEAD; }
	std::shared_ptr<const LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return nullptr; }

	void HandleDeliveryStatusAcknowledgement (uint32_t token) override
	{
		std::lock_guard lock (m_Mutex);
		m_Acks.push_back (token);
	}
	std::vector<uint32_t> Acks () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Acks;
	}
	size_t ReceivedCount () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Received;
	}
	void ClearAcks ()
	{
		std::lock_guard lock (m_Mutex);
		m_Acks.clear ();
	}

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }
	bool HandleCloveI2NPMessage (
		i2p::I2NPMessageType, const uint8_t *, size_t, uint32_t, i2p::garlic::ECIESX25519AEADRatchetSession *) override
	{
		std::lock_guard lock (m_Mutex);
		++m_Received;
		return true;
	}

private:
	mutable i2p::crypto::X25519Keys m_Keys;
	std::shared_ptr<const IdentityEx> m_Identity;
	mutable std::mutex m_Mutex;
	std::vector<uint32_t> m_Acks;
	size_t m_Received = 0;
};

class RatchetRoutingDestination final : public i2p::data::RoutingDestination
{
public:
	RatchetRoutingDestination (std::shared_ptr<const IdentityEx> identity, const uint8_t * key)
		: m_Identity (std::move (identity))
	{
		memcpy (m_Key, key, sizeof (m_Key));
	}
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	bool Encrypt (const uint8_t *, uint8_t * encrypted) const override
	{
		if (!encrypted) return false;
		memcpy (encrypted, m_Key, sizeof (m_Key));
		return true;
	}
	bool IsDestination () const override { return true; }
	CryptoKeyType GetEncryptionType () const override { return CRYPTO_KEY_TYPE_ECIES_X25519_AEAD; }

private:
	std::shared_ptr<const IdentityEx> m_Identity;
	uint8_t m_Key[32] = { };
};

std::shared_ptr<i2p::I2NPMessage> DataMessage (uint8_t tag)
{
	const std::array<uint8_t, 1> body { tag };
	return i2p::CreateI2NPMessage (i2p::eI2NPData, body.data (), body.size (), 0x11000000u + tag);
}

struct RatchetPeer
{
	std::unique_ptr<RatchetDestination> destination;
	std::shared_ptr<RatchetRoutingDestination> routing;
	std::shared_ptr<i2p::garlic::ECIESX25519AEADRatchetSession> session;
};

RatchetPeer MakeRatchetPeer ()
{
	RatchetPeer peer;
	peer.destination = std::make_unique<RatchetDestination> ();
	peer.routing = std::make_shared<RatchetRoutingDestination> (
		peer.destination->GetIdentity (), peer.destination->GetPublicKey ());
	return peer;
}

void EstablishRatchet (RatchetPeer & alice, RatchetPeer & bob)
{
	using Session = i2p::garlic::ECIESX25519AEADRatchetSession;
	alice.session = std::static_pointer_cast<Session> (alice.destination->GetRoutingSession (bob.routing, true));
	assert (alice.session);
	alice.session->SetRemoteStaticKey (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, bob.destination->GetPublicKey ());
	alice.session->SetDestination (bob.destination->GetIdentHash ());
	auto ns = alice.session->WrapSingleMessage (DataMessage (0x01));
	assert (ns);
	bob.destination->ProcessGarlicMessage (ns);
	bob.session = std::static_pointer_cast<Session> (bob.destination->GetRoutingSession (alice.routing, false));
	assert (bob.session);
	auto nsr = bob.session->WrapSingleMessage (DataMessage (0x02));
	assert (nsr);
	alice.destination->ProcessGarlicMessage (nsr);
	auto es = alice.session->WrapSingleMessage (DataMessage (0x03));
	assert (es);
	bob.destination->ProcessGarlicMessage (es);
	assert (alice.session->GetState () == 4 && bob.session->GetState () == 4);
}

void TestEnumAndImmediateChecks ()
{
	// Complete Java wire table.
	assert (static_cast<int> (eI2CPMessageStatusAvailable) == 0);
	assert (static_cast<int> (eI2CPMessageStatusAccepted) == 1);
	assert (static_cast<int> (eI2CPMessageStatusBestEffortSuccess) == 2);
	assert (static_cast<int> (eI2CPMessageStatusBestEffortFailure) == 3);
	assert (static_cast<int> (eI2CPMessageStatusGuaranteedSuccess) == 4);
	assert (static_cast<int> (eI2CPMessageStatusGuaranteedFailure) == 5);
	assert (static_cast<int> (eI2CPMessageStatusLocalSuccess) == 6);
	assert (static_cast<int> (eI2CPMessageStatusLocalFailure) == 7);
	assert (static_cast<int> (eI2CPMessageStatusRouterFailure) == 8);
	assert (static_cast<int> (eI2CPMessageStatusNetworkFailure) == 9);
	assert (static_cast<int> (eI2CPMessageStatusBadSession) == 10);
	assert (static_cast<int> (eI2CPMessageStatusBadMessage) == 11);
	assert (static_cast<int> (eI2CPMessageStatusBadOptions) == 12);
	assert (static_cast<int> (eI2CPMessageStatusOverflow) == 13);
	assert (static_cast<int> (eI2CPMessageStatusSendFailureExpired) == 14);
	assert (static_cast<int> (eI2CPMessageStatusLocalLeaseSet) == 15);
	assert (static_cast<int> (eI2CPMessageStatusNoLocalTunnels) == 16);
	assert (static_cast<int> (eI2CPMessageStatusUnsupportedEncryption) == 17);
	assert (static_cast<int> (eI2CPMessageStatusDestinationFailure) == 18);
	assert (static_cast<int> (eI2CPMessageStatusBadLeaseSet) == 19);
	assert (static_cast<int> (eI2CPMessageStatusExpiredLeaseSet) == 20);
	assert (static_cast<int> (eI2CPMessageStatusNoLeaseSet) == 21);
	assert (static_cast<int> (eI2CPMessageStatusMetaLeaseSet) == 22);
	assert (static_cast<int> (eI2CPMessageStatusLoopback) == 23);
	assert (!IsI2CPTerminalMessageStatus (eI2CPMessageStatusAvailable));
	assert (!IsI2CPTerminalMessageStatus (eI2CPMessageStatusAccepted));
	assert (IsI2CPTerminalMessageStatus (eI2CPMessageStatusBestEffortFailure));
	assert (IsI2CPRetryableMessageStatus (eI2CPMessageStatusBestEffortFailure));

	auto keys = MakeKeys ();
	auto target = keys.GetPublic ();
	std::vector<uint8_t> payload { 1, 2, 3, 4 };
	auto makeRequest = [&] (uint64_t expiration, uint16_t flags, size_t payloadLen)
	{
		std::vector<uint8_t> buf;
		std::array<uint8_t, 16> tmp { };
		htobe16buf (tmp.data (), 0x0102);
		buf.insert (buf.end (), tmp.begin (), tmp.begin () + 2);
		const auto identityLen = target->GetFullLen ();
		std::vector<uint8_t> identity (identityLen);
		assert (target->ToBuffer (identity.data (), identity.size ()) == identity.size ());
		buf.insert (buf.end (), identity.begin (), identity.end ());
		htobe32buf (tmp.data (), static_cast<uint32_t> (payloadLen));
		buf.insert (buf.end (), tmp.begin (), tmp.begin () + 4);
		buf.insert (buf.end (), payload.begin (), payload.begin () + payloadLen);
		htobe32buf (tmp.data (), 0x11223344);
		buf.insert (buf.end (), tmp.begin (), tmp.begin () + 4);
		htobe16buf (tmp.data (), flags);
		buf.insert (buf.end (), tmp.begin (), tmp.begin () + 2);
		for (int i = 5; i >= 0; --i) buf.push_back (static_cast<uint8_t> (expiration >> (i * 8)));
		return buf;
	};

	I2CPSendMessageRequest request;
	auto badFlags = makeRequest (0, 0x0800, 4);
	assert (ParseI2CPSendMessage (badFlags.data (), badFlags.size (), true, request));
	assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::BadOptions);

	auto emptyPayload = makeRequest (0, 0, 0);
	assert (ParseI2CPSendMessage (emptyPayload.data (), emptyPayload.size (), true, request));
	assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::BadMessage);

	auto expired = makeRequest (500, 0, 4);
	assert (ParseI2CPSendMessage (expired.data (), expired.size (), true, request));
	assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::Ok);
	expired = makeRequest (5000, 0, 4);
	assert (ParseI2CPSendMessage (expired.data (), expired.size (), true, request));
	assert (CheckI2CPSendMessage (request, 0x0102, true, 5000) == I2CPSendMessageCheck::Ok);

	// BuildLeaseSet1 is declared below and exercised in the remote
	// classification test.
}

void TestReliabilityNoneAndNonceZero ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto local = MakeKeys ();
	const auto primaryID = CreateSession (socket, local, true, true);
	auto primary = server.FindSessionByID (primaryID);
	assert (primary && !primary->IsSendAccepted ());
	// Primary reliability=none and fastReceive are inherited by a
	// subsession.
	auto childKeys = MakeKeys ();
	const auto encryption = local.GetPublic ()->GetEncryptionPublicKey ();
	const auto childID = CreateSession (socket, childKeys, false, true, encryption);
	auto child = server.FindSessionByID (childID);
	assert (child && !child->IsSendAccepted ());

	// Local delivery still occurs without any MessageStatus frame.
	auto childIdentity = child->GetDestination () ? child->GetDestination ()->GetIdentity () : nullptr;
	assert (childIdentity);
	const uint8_t payload[] { 1, 2, 3 };
	auto message = MakeSendTo (primaryID, *childIdentity, std::vector<uint8_t> (payload, payload + 3), 50);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, message.data (), message.size ());
	auto frame = ReadFrameOfType (socket, I2CP_MESSAGE_PAYLOAD_MESSAGE);
	assert (frame.size () == 13 && bufbe16toh (frame.data ()) == childID);
	assert (bufbe32toh (frame.data () + 6) == 3);
	assert (frame[10] == payload[0] && frame[11] == payload[1] && frame[12] == payload[2]);
	Barrier (socket);
	server.Stop ();
}

void TestPendingStateAndTimeout ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = MakeKeys ();
	const auto id = CreateSession (socket, keys, false, false);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	InstallListener (*destination);

	// Accepted is emitted by the session path; the pending table makes
	// success wait for the matching ACK. Bounded state is observed via the
	// real hook that ElGamal delivery status uses.
	const auto policy = I2CPSendPolicy::FromEpoch (0, 0, I2CPSendPolicy::Clock::now ());
	uint32_t token = 0;
	I2CPMessageStatus failure = eI2CPMessageStatusGuaranteedFailure;
	assert (destination->BeginDelivery (100, policy, token, failure));
	assert (token != 0 && destination->GetPendingDeliveryCount () == 1);
	session->SendMessageStatusMessage (100, eI2CPMessageStatusAccepted);
	assert (destination->MarkDeliverySent (token));
	ReadStatusFrame (socket, id, 100, eI2CPMessageStatusAccepted);
	Barrier (socket);
	destination->HandleDeliveryStatusAcknowledgement (token);
	ReadStatusFrame (socket, id, 100, eI2CPMessageStatusGuaranteedSuccess);
	destination->HandleDeliveryStatusAcknowledgement (token);
	Barrier (socket);
	assert (destination->GetPendingDeliveryCount () == 0);

	// Wrong token and malformed DeliveryStatus do not settle a pending
	// send.
	uint32_t pendingToken = 0;
	assert (destination->BeginDelivery (101, policy, pendingToken, failure));
	assert (destination->MarkDeliverySent (pendingToken));
	destination->HandleDeliveryStatusAcknowledgement (pendingToken ^ 1u);
	Barrier (socket);
	auto malformed = i2p::CreateI2NPMessage (i2p::eI2NPDeliveryStatus, reinterpret_cast<const uint8_t *> ("x"), 1, 1);
	assert (malformed);
	destination->ProcessDeliveryStatusMessage (malformed);
	Barrier (socket);
	assert (destination->GetPendingDeliveryCount () == 1);
	auto receipt = i2p::CreateDeliveryStatusMsg (0);
	assert (receipt);
	htobe32buf (receipt->GetPayload () + i2p::DELIVERY_STATUS_MSGID_OFFSET, pendingToken);
	destination->ProcessDeliveryStatusMessage (receipt);
	ReadStatusFrame (socket, id, 101, eI2CPMessageStatusGuaranteedSuccess);
	assert (destination->GetPendingDeliveryCount () == 0);

	// Timeout while queued settles once as BestEffortFailure and ignores
	// a late ACK.
	const auto shortPolicy = I2CPSendPolicy { I2CPSendPolicy::Clock::now () + std::chrono::milliseconds (80) };
	uint32_t timeoutToken = 0;
	assert (destination->BeginDelivery (102, shortPolicy, timeoutToken, failure));
	session->SendMessageStatusMessage (102, eI2CPMessageStatusAccepted);
	assert (destination->MarkDeliverySent (timeoutToken));
	ReadStatusFrame (socket, id, 102, eI2CPMessageStatusAccepted);
	assert (WaitUntil ([&] { return destination->GetPendingDeliveryCount () == 0; }, std::chrono::seconds (2)));
	ReadStatusFrame (socket, id, 102, eI2CPMessageStatusBestEffortFailure);
	destination->HandleDeliveryStatusAcknowledgement (timeoutToken);
	Barrier (socket);

	// Overflow and duplicate active nonce refusal are typed and bounded.
	std::vector<uint32_t> tokens;
	for (size_t i = 0; i < i2p::client::I2CP_MAX_PENDING_DELIVERIES; ++i)
	{
		uint32_t t = 0;
		assert (destination->BeginDelivery (1000 + static_cast<uint32_t> (i), policy, t, failure));
		assert (t != 0);
		tokens.push_back (t);
	}
	assert (destination->GetPendingDeliveryCount () == i2p::client::I2CP_MAX_PENDING_DELIVERIES);
	uint32_t refused = 0;
	assert (!destination->BeginDelivery (5000, policy, refused, failure));
	assert (refused == 0 && failure == eI2CPMessageStatusOverflow);
	assert (!destination->BeginDelivery (1000, policy, refused, failure));
	assert (failure == eI2CPMessageStatusOverflow);

	// Stop clears pending state and suppresses late settlement.
	server.Stop ();
	assert (!destination->FailDelivery (tokens.front (), eI2CPMessageStatusBestEffortFailure));
	assert (destination->GetPendingDeliveryCount () == 0);
}

void TestWireDeliveryStatuses ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto local = MakeKeys ();
	const auto id = CreateSession (socket, local, false, false);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);

	// Protocol-level rejections have no Accepted prefix.
	const auto remote = MakeKeys ();
	const uint8_t payload[] { 1, 2, 3 };
	auto send = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 1);
	// Bad session.
	auto badSession = MakeSendTo (id + 1, *remote.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 2);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, badSession.data (), badSession.size ());
	auto status = ReadFrameOfType (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	assert (status.size () == 15 && bufbe16toh (status.data ()) == id + 1 && status[6] == eI2CPMessageStatusBadSession
		&& bufbe32toh (status.data () + 11) == 2);

	// Bad message: zero-length payload.
	auto badMessage = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> { }, 3);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, badMessage.data (), badMessage.size ());
	ReadStatusFrame (socket, id, 3, eI2CPMessageStatusBadMessage);

	// Bad options: reserved flag.
	auto badOptions
		= MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 4, true, 0x0800, 0);
	SendFrame (socket, I2CP_SEND_MESSAGE_EXPIRES_MESSAGE, badOptions.data (), badOptions.size ());
	ReadStatusFrame (socket, id, 4, eI2CPMessageStatusBadOptions);

	// Expired timestamp.
	auto expired = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 5, true, 0,
		i2p::util::GetMillisecondsSinceEpoch () - 1000);
	SendFrame (socket, I2CP_SEND_MESSAGE_EXPIRES_MESSAGE, expired.data (), expired.size ());
	ReadStatusFrame (socket, id, 5, eI2CPMessageStatusSendFailureExpired);

	// Destination failure: a length-consistent key certificate that is
	// structurally invalid (extended length 2 < 4).
	std::array<uint8_t, 1024> validIdentity { };
	const auto identityLen = remote.GetPublic ()->ToBuffer (validIdentity.data (), validIdentity.size ());
	assert (identityLen >= 389);
	std::vector<uint8_t> badIdentity (validIdentity.begin (), validIdentity.begin () + 387);
	badIdentity[384] = 5; // CERTIFICATE_TYPE_KEY
	htobe16buf (badIdentity.data () + 385, 2);
	badIdentity.push_back (0);
	badIdentity.push_back (0);
	std::vector<uint8_t> crafted (2, 0);
	htobe16buf (crafted.data (), id);
	crafted.insert (crafted.end (), badIdentity.begin (), badIdentity.end ());
	std::array<uint8_t, 4> plen { };
	htobe32buf (plen.data (), 3);
	crafted.insert (crafted.end (), plen.begin (), plen.end ());
	crafted.insert (crafted.end (), payload, payload + 3);
	std::array<uint8_t, 4> nonce { };
	htobe32buf (nonce.data (), 6);
	crafted.insert (crafted.end (), nonce.begin (), nonce.end ());
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, crafted.data (), crafted.size ());
	ReadStatusFrame (socket, id, 6, eI2CPMessageStatusDestinationFailure);

	// Local Loopback status for the sender's own destination.
	auto loopback = MakeSendTo (id, *local.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 7);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, loopback.data (), loopback.size ());
	ReadStatusFrame (socket, id, 7, eI2CPMessageStatusAccepted);
	ReadStatusFrame (socket, id, 7, eI2CPMessageStatusLoopback);

	// Local LeaseSet missing: Accepted then LocalLeaseSet.
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, send.data (), send.size ());
	ReadStatusFrame (socket, id, 1, eI2CPMessageStatusAccepted);
	ReadStatusFrame (socket, id, 1, eI2CPMessageStatusLocalLeaseSet);

	// Install a local LeaseSet but no tunnels: NoTunnels.
	LeaseSetLookupTestAccess::InstallLocalLeaseSet (*destination);
	auto noTunnels = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> (payload, payload + 3), 8);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, noTunnels.data (), noTunnels.size ());
	ReadStatusFrame (socket, id, 8, eI2CPMessageStatusAccepted);
	ReadStatusFrame (socket, id, 8, eI2CPMessageStatusNoLocalTunnels);
	server.Stop ();
}

void TestReliabilityNoneAndAckE2E ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));

	auto local = MakeKeys ();
	const auto id = CreateSession (socket, local, true, true);
	auto session = server.FindSessionByID (id);
	assert (session && !session->IsSendAccepted ());
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	InstallListener (*destination);
	auto pool = destination->GetTunnelPool ();
	auto outboundCapture = std::static_pointer_cast<CaptureOutboundTunnel> (pool->GetOutboundTunnelsList ().front ());
	auto remote = MakeKeys ();
	std::vector<uint8_t> remoteBytes (remote.GetPublic ()->GetFullLen ());
	assert (remote.GetPublic ()->ToBuffer (remoteBytes.data (), remoteBytes.size ()) == remoteBytes.size ());
	const auto remoteIdent = GetI2CPRoutingSessionKey (remoteBytes.data (), remoteBytes.size ());
	auto routingSession
		= std::make_shared<CaptureRoutingSession> (destination.get (), MakeCapturePath (outboundCapture));
	LeaseSetLookupTestAccess::SetRoutingSession (*session, remoteIdent, routingSession);

	// reliability=none suppresses all statuses but still queues the
	// payload with no forced I2CP acknowledgement token.
	auto noneSend = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> { 9, 9 }, 30);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, noneSend.data (), noneSend.size ());
	assert (WaitUntil ([&] { return outboundCapture->Count () == 1; }, std::chrono::seconds (2)));
	assert (routingSession->Tokens ().size () == 1 && routingSession->Tokens ().front () == 0);
	Barrier (socket);
	server.Stop ();
}

void TestAcceptedOnlyAckAndLocalDelivery ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));

	auto local = MakeKeys ();
	const auto id = CreateSession (socket, local, false, false);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	InstallListener (*destination);
	auto pool = destination->GetTunnelPool ();
	auto outboundCapture = std::static_pointer_cast<CaptureOutboundTunnel> (pool->GetOutboundTunnelsList ().front ());
	auto remote = MakeKeys ();
	std::vector<uint8_t> remoteBytes (remote.GetPublic ()->GetFullLen ());
	assert (remote.GetPublic ()->ToBuffer (remoteBytes.data (), remoteBytes.size ()) == remoteBytes.size ());
	const auto remoteIdent = GetI2CPRoutingSessionKey (remoteBytes.data (), remoteBytes.size ());
	auto routing = std::make_shared<CaptureRoutingSession> (destination.get (), MakeCapturePath (outboundCapture));
	LeaseSetLookupTestAccess::SetRoutingSession (*session, remoteIdent, routing);

	// Two concurrent sends: Accepted only, then each matching ACK emits
	// exactly one GuaranteedSuccess even when duplicated/reordered.
	auto m1 = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> { 1 }, 40);
	auto m2 = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> { 2 }, 41);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, m1.data (), m1.size ());
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, m2.data (), m2.size ());
	ReadStatusFrame (socket, id, 40, eI2CPMessageStatusAccepted);
	ReadStatusFrame (socket, id, 41, eI2CPMessageStatusAccepted);
	assert (routing->Wrapped () == 2 && routing->Tokens ().size () == 2);
	assert (routing->Tokens ()[0] != 0 && routing->Tokens ()[1] != 0 && routing->Tokens ()[0] != routing->Tokens ()[1]);
	Barrier (socket); // no immediate GuaranteedSuccess
	destination->HandleDeliveryStatusAcknowledgement (routing->Tokens ()[1]);
	ReadStatusFrame (socket, id, 41, eI2CPMessageStatusGuaranteedSuccess);
	destination->HandleDeliveryStatusAcknowledgement (routing->Tokens ()[1]);
	destination->HandleDeliveryStatusAcknowledgement (routing->Tokens ()[0] ^ 1u);
	Barrier (socket);
	destination->HandleDeliveryStatusAcknowledgement (routing->Tokens ()[0]);
	ReadStatusFrame (socket, id, 40, eI2CPMessageStatusGuaranteedSuccess);
	assert (destination->GetPendingDeliveryCount () == 0);

	// Local delivery to another session on the same connection.
	auto childKeys = MakeKeys ();
	const auto encryption = local.GetPublic ()->GetEncryptionPublicKey ();
	const auto childID = CreateSession (socket, childKeys, false, false, encryption);
	auto child = server.FindSessionByID (childID);
	assert (child);
	auto childIdentity = child->GetDestination () ? child->GetDestination ()->GetIdentity () : nullptr;
	assert (childIdentity);
	auto localSend = MakeSendTo (id, *childIdentity, std::vector<uint8_t> { 7, 8 }, 42);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, localSend.data (), localSend.size ());
	ReadStatusFrame (socket, id, 42, eI2CPMessageStatusAccepted);
	// New primary/child deferred receive sends AVAILABLE on the child.
	auto available = ReadFrameOfType (socket, I2CP_MESSAGE_STATUS_MESSAGE);
	assert (available.size () == 15 && bufbe16toh (available.data ()) == childID
		&& available[6] == eI2CPMessageStatusAvailable);
	ReadStatusFrame (socket, id, 42, eI2CPMessageStatusLocalSuccess);
	(void)child;

	// Local failure: a registered local destination with no handler.
	auto localKeys = MakeKeys ();
	boost::asio::io_context localService;
	auto localDestination = i2p::client::context.CreateNewLocalDestination (localService, localKeys, false, nullptr);
	assert (localDestination);
	localService.stop ();
	std::vector<uint8_t> unhandled (10, 0);
	unhandled[9] = 0x7e; // no datagram destination registered
	auto failSend = MakeSendTo (id, *localKeys.GetPublic (), unhandled, 43);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, failSend.data (), failSend.size ());
	ReadStatusFrame (socket, id, 43, eI2CPMessageStatusAccepted);
	ReadStatusFrame (socket, id, 43, eI2CPMessageStatusLocalFailure);
	i2p::client::context.DeleteLocalDestination (localDestination);

	// Nonce zero suppresses states but still queues the payload.
	const size_t before = outboundCapture->Count ();
	auto zeroSend = MakeSendTo (id, *remote.GetPublic (), std::vector<uint8_t> { 3 }, 0);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, zeroSend.data (), zeroSend.size ());
	assert (WaitUntil ([&] { return outboundCapture->Count () == before + 1; }, std::chrono::seconds (2)));
	Barrier (socket);
	server.Stop ();
}

void TestPublicationTokenIsNotAnI2CPToken ()
{
	// The publication path is owned by LeaseSetDestination and still
	// consumes only publication tokens. Pending I2CP tokens are distinct
	// and do not remove publication state.
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto keys = MakeKeys ();
	const auto id = CreateSession (socket, keys);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);
	// An incoming publication token does not create an I2CP pending entry.
	auto receipt = i2p::CreateDeliveryStatusMsg (0);
	assert (receipt);
	htobe32buf (receipt->GetPayload () + i2p::DELIVERY_STATUS_MSGID_OFFSET, 0x12345678);
	destination->ProcessDeliveryStatusMessage (receipt);
	Barrier (socket);
	assert (destination->GetPendingDeliveryCount () == 0);
	server.Stop ();
}

void TestElGamalAcknowledgementCorrelation ()
{
	auto owner = std::make_unique<ElGamalOwner> (true);
	auto destinationKeys = MakeKeys (CRYPTO_KEY_TYPE_ELGAMAL);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	auto bytes = BuildLeaseSet1 (destinationKeys, nowMs + 300 * 1000);
	auto route = std::make_shared<LeaseSet> (bytes.data (), bytes.size (), true);
	assert (route->IsValid () && !route->IsExpired ());
	std::shared_ptr<const i2p::data::RoutingDestination> routing = route;
	auto session = std::make_shared<i2p::garlic::ElGamalAESSession> (owner.get (), routing, 32, true);

	const uint32_t token1 = 0x11112222;
	const uint32_t token2 = 0x33334444;
	i2p::garlic::GarlicDeliveryOptions first;
	first.deliveryToken = token1;
	auto m1 = session->WrapSingleMessage (DataMessage (0x11), first);
	assert (m1);
	assert (owner->HasDeliveryStatusToken (token1));
	i2p::garlic::GarlicDeliveryOptions second;
	second.deliveryToken = token2;
	auto m2 = session->WrapSingleMessage (DataMessage (0x12), second);
	assert (m2);
	assert (owner->HasDeliveryStatusToken (token1) && owner->HasDeliveryStatusToken (token2));
	owner->DeliverToken (token1);
	assert (!owner->HasDeliveryStatusToken (token1));
	assert (owner->HasDeliveryStatusToken (token2));
	assert (owner->Acks ().size () == 1 && owner->Acks ().front () == token1);
	owner->DeliverToken (token2);
	assert (!owner->HasDeliveryStatusToken (token2));
	assert (owner->Acks ().size () == 2 && owner->Acks ().back () == token2);
	(void)m1;
	(void)m2;

	// With no inbound tunnel the forced DeliveryStatus clove cannot be
	// created; the wrap fails closed and leaves no correlation entry.
	auto noInboundOwner = std::make_unique<ElGamalOwner> (false);
	auto session2 = std::make_shared<i2p::garlic::ElGamalAESSession> (noInboundOwner.get (), routing, 32, true);
	i2p::garlic::GarlicDeliveryOptions failed;
	failed.deliveryToken = 0x55556666;
	assert (!session2->WrapSingleMessage (DataMessage (0x13), failed));
	assert (!noInboundOwner->HasDeliveryStatusToken (failed.deliveryToken));
}

void TestECIESAcknowledgementCorrelation ()
{
	RatchetPeer alice = MakeRatchetPeer ();
	RatchetPeer bob = MakeRatchetPeer ();
	EstablishRatchet (alice, bob);
	auto aliceSession = alice.session;
	assert (aliceSession);

	const uint32_t token1 = 0x77778888;
	const uint32_t token2 = 0x9999aaaa;
	i2p::garlic::GarlicDeliveryOptions first;
	first.deliveryToken = token1;
	auto m1 = aliceSession->WrapSingleMessage (DataMessage (0x21), first);
	assert (m1);
	i2p::garlic::GarlicDeliveryOptions second;
	second.deliveryToken = token2;
	auto m2 = aliceSession->WrapSingleMessage (DataMessage (0x22), second);
	assert (m2);
	assert (i2p::garlic::RatchetSessionKeyTestAccess::DeliveryAckCount (*aliceSession) == 2);
	bob.destination->ClearAcks ();
	bob.destination->ProcessGarlicMessage (m1);
	bob.destination->ProcessGarlicMessage (m2);
	// Bob received two ACK_REQUEST blocks; the next message returns both
	// ACK entries in one block.
	auto reply = bob.session->WrapSingleMessage (DataMessage (0x23));
	assert (reply);
	alice.destination->ProcessGarlicMessage (reply);
	auto acks = alice.destination->Acks ();
	assert (acks.size () == 2);
	assert (std::find (acks.begin (), acks.end (), token1) != acks.end ());
	assert (std::find (acks.begin (), acks.end (), token2) != acks.end ());
	assert (i2p::garlic::RatchetSessionKeyTestAccess::DeliveryAckCount (*aliceSession) == 0);

	// A correlation token on a New Session is confirmed by the first
	// authenticated New Session Reply.
	RatchetPeer carol = MakeRatchetPeer ();
	RatchetPeer dave = MakeRatchetPeer ();
	carol.session = std::static_pointer_cast<i2p::garlic::ECIESX25519AEADRatchetSession> (
		carol.destination->GetRoutingSession (dave.routing, true));
	assert (carol.session);
	carol.session->SetRemoteStaticKey (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, dave.destination->GetPublicKey ());
	carol.session->SetDestination (dave.destination->GetIdentHash ());
	i2p::garlic::GarlicDeliveryOptions newToken;
	newToken.deliveryToken = 0xbbbbcccc;
	auto ns = carol.session->WrapSingleMessage (DataMessage (0x31), newToken);
	assert (ns);
	dave.destination->ProcessGarlicMessage (ns);
	dave.session = std::static_pointer_cast<i2p::garlic::ECIESX25519AEADRatchetSession> (
		dave.destination->GetRoutingSession (carol.routing, false));
	assert (dave.session);
	auto nsr = dave.session->WrapSingleMessage (DataMessage (0x32));
	assert (nsr);
	carol.destination->ClearAcks ();
	carol.destination->ProcessGarlicMessage (nsr);
	auto newAcks = carol.destination->Acks ();
	assert (newAcks.size () == 1 && newAcks.front () == newToken.deliveryToken);
}

void TestRemoteClassificationAndLocalStatuses ()
{
	boost::asio::io_context clients;
	I2CPServer server ("127.0.0.1", 0, true);
	server.Start ();
	Socket socket (clients);
	socket.connect (server.GetEndpoint ());
	boost::asio::write (socket, boost::asio::buffer (&I2CP_PROTOCOL_BYTE, 1));
	auto local = MakeKeys ();
	const auto id = CreateSession (socket, local);
	auto session = server.FindSessionByID (id);
	assert (session);
	auto destination = LeaseSetLookupTestAccess::Pin (*session);
	assert (destination);

	// Construct a valid remote LS1 and classify bad/expired/unsupported.
	std::vector<uint8_t> invalidBytes (1, 0);
	LeaseSet invalid (invalidBytes.data (), invalidBytes.size (), false);
	auto invalidStatus = I2CPDeliveryTestAccess::CheckRemote (*destination, invalid, IdentHash { });
	assert (invalidStatus && *invalidStatus == eI2CPMessageStatusBadLeaseSet);
	auto remote = MakeKeys (CRYPTO_KEY_TYPE_ELGAMAL);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	auto bytes = BuildLeaseSet1 (remote, nowMs + 300 * 1000);
	LeaseSet valid (bytes.data (), bytes.size (), true);
	assert (valid.IsValid ());
	assert (!I2CPDeliveryTestAccess::CheckRemote (*destination, valid, remote.GetPublic ()->GetIdentHash ()));
	LeaseSet expired (bytes.data (), bytes.size (), true);
	assert (expired.IsValid ());
	expired.ExpireLease ();
	assert (expired.IsExpired ());
	auto status = I2CPDeliveryTestAccess::CheckRemote (*destination, expired, remote.GetPublic ()->GetIdentHash ());
	assert (status && *status == eI2CPMessageStatusExpiredLeaseSet);
	LeaseSet unsupported (bytes.data (), bytes.size (), true);
	assert (unsupported.IsValid ());
	unsupported.SetIsIncompatibleCrypto (true);
	status = I2CPDeliveryTestAccess::CheckRemote (*destination, unsupported, remote.GetPublic ()->GetIdentHash ());
	assert (status && *status == eI2CPMessageStatusUnsupportedEncryption);
	// Wrong target identity is a bad LeaseSet rather than a local claim.
	IdentHash other = remote.GetPublic ()->GetIdentHash ();
	other.Fill (0x77);
	status = I2CPDeliveryTestAccess::CheckRemote (*destination, valid, other);
	assert (status && *status == eI2CPMessageStatusBadLeaseSet);
	server.Stop ();
}
} // namespace

int main ()
{
	TestEnumAndImmediateChecks ();
	TestReliabilityNoneAndNonceZero ();
	TestPendingStateAndTimeout ();
	TestWireDeliveryStatuses ();
	TestReliabilityNoneAndAckE2E ();
	TestAcceptedOnlyAckAndLocalDelivery ();
	TestPublicationTokenIsNotAnI2CPToken ();
	TestElGamalAcknowledgementCorrelation ();
	TestECIESAcknowledgementCorrelation ();
	TestRemoteClassificationAndLocalStatuses ();
	return 0;
}
