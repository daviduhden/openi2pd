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
#include <thread>
#include <string_view>
#include <utility>
#include <openssl/sha.h>
#include <vector>

#include <boost/asio.hpp>

#include "I2CP.h"
#include "Log.h"
#include "Config.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "RouterContext.h"
#include "Timestamp.h"
#include "Transports.h"
#include "version.h"
#include "Blinding.h"
#include "i2cp-meta-fixture.h"

namespace i2p::client
{
// Admit requests on the real destination executor without requiring
// a remote floodfill. Replies take the production DatabaseStore path.
struct LeaseSetLookupTestAccess
{
	static auto Pin (I2CPSession & session) { return session.PinDestination (); }

	// Retain the lookup while its own timer publishes expiration.
	// Call the late completions only after observing that frame.
	static std::function<void ()> HoldExpired (I2CPDestination & destination, const data::IdentHash & identity)
	{
		auto message = std::make_shared<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> ();
		std::weak_ptr<I2NPMessage> payload = message;
		auto completion = destination.MakeSendCompletion (std::move (message), identity, 8,
			{ I2CPSendPolicy::Clock::now () });
		return [completion = std::move (completion), payload, identity]
		{
			assert (payload.expired ());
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
		auto late = destination.MakeSendCompletion (nullptr, identity, 9, expired);
		late.complete (nullptr);
		late.onNoTunnels ();
		auto noNonce = destination.MakeSendCompletion (nullptr, identity, 0, expired);
		noNonce.onMeta (identity);
		auto ready = destination.MakeSendCompletion (nullptr, identity, 10,
			{ I2CPSendPolicy::Clock::now () + std::chrono::minutes (1) });
		ready.onMeta (identity);
		ready.complete (nullptr);
	}

	static void Deliver (I2CPDestination & destination, const data::PrivateKeys & keys)
	{
		using namespace i2p::data;
		const auto now = static_cast<uint32_t> (util::GetSecondsSinceEpoch ());
		const auto & identity = keys.GetPublic ()->GetIdentHash ();
		auto admit = [&] (const IdentHash & key, uint32_t nonce)
		{
			auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService ());
			auto msg = std::make_shared<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> ();
			assert (msg);
			request->requestComplete.push_back (destination.MakeSendCompletion (msg, identity, nonce));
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
		direct->requestComplete.push_back (destination.MakeSendCompletion (nullptr, identity, 0));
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
		auto pending = admit (key, 4);
		pending->requestedBlindedKey = blinded;
		IdentHash other = identity;
		other.Fill (0x23);
		assert (other != identity && other != key);
		pending->requestComplete.push_back (destination.MakeSendCompletion (nullptr, other, 5));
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
		mismatch->requestedBlindedKey = blinded;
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
	std::array<uint8_t, i2p::client::I2CP_HEADER_SIZE> header {};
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

uint16_t CreateSession (Socket & socket, const i2p::data::PrivateKeys & keys, bool fast,
	const uint8_t * sharedEncryptionKey = nullptr,
	i2p::client::I2CPSessionStatus expected = i2p::client::eI2CPSessionStatusCreated, bool corrupt = false,
	std::string_view token = {}, bool expectClosed = false)
{
	using namespace i2p::client;
	std::array<uint8_t, 2048> body {};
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
	size += params.ToBuffer (body.data () + size, body.size () - size);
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
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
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
	{
		std::vector<uint8_t> identity (keys.GetPublic ()->GetFullLen ());
		assert (keys.GetPublic ()->ToBuffer (identity.data (), identity.size ()) == identity.size ());
		auto body = makeHostLookup (id, 0x05060708, 4);
		body.insert (body.end (), identity.begin (), identity.end ());
		SendFrame (socket, I2CP_HOST_LOOKUP_MESSAGE, body.data (), body.size ());
		auto reply = ReadFrame (socket, I2CP_HOST_REPLY_MESSAGE);
		assert (reply.size () == 7 + identity.size () + 2);
		assert (reply[6] == eI2CPHostReplySuccess);
		assert (bufbe16toh (reply.data ()) == id && bufbe32toh (reply.data () + 2) == 0x05060708);
		i2p::data::IdentityEx parsed (reply.data () + 7, identity.size ());
		assert (parsed.IsValid () && parsed.GetIdentHash () == keys.GetPublic ()->GetIdentHash ());
		assert (reply[reply.size () - 2] == 0 && reply[reply.size () - 1] == 0);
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
	assert (WaitUntil ([&]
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
	auto checkDate = [] (const std::vector<uint8_t> & frame)
	{
		assert (bufbe64toh (frame.data ()) > 0);
	};
	auto socket = connect ();
	// No version field in the request: Java replies with the date alone.
	SendFrame (socket, I2CP_GET_DATE_MESSAGE, nullptr, 0);
	auto date = ReadFrame (socket, I2CP_SET_DATE_MESSAGE);
	assert (date.size () == 8);
	checkDate (date);
	// A non-empty version field makes the router echo its version.
	std::array<uint8_t, 300> request {};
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
	std::array<uint8_t, 512> withOptions {};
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
	std::array<uint8_t, 32> truncatedOptions {};
	auto truncatedSize = i2p::util::Mapping::WriteString ("2.14.1", truncatedOptions.data (), truncatedOptions.size ());
	truncatedOptions[truncatedSize++] = 0;
	expectMalformed (truncatedOptions.data (), truncatedSize);
	// Declared mapping length exceeds the body.
	std::array<uint8_t, 32> oversizedOptions {};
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
	{
		i2p::config::m_Options.insert_or_assign (
			name, boost::program_options::variable_value (value, false));
	};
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
	configure ([clearOption, setOption]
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
	if (previousBandwidth)
		i2p::context.SetBandwidth (static_cast<int> (previousBandwidth));
}

void TestAuth (bool strict)
{
	using namespace i2p::client;
	const std::string token (64, 'c');
	const std::string prefix = "i2cp:one:";
	const auto text = prefix + token;
	std::array<unsigned char, 32> hash {};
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
			std::array<uint8_t, 32> hash {};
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
	std::array<uint8_t, 512> date {};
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
	if (strict)
	{
		auto socket = connect ();
		// Strict policy denies direct CREATE before parsing the body.
		assert (CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, false, token, true)
			== 0xFFFF);
	}
	else
	{
		auto socket = connect ();
		// The compatibility path authenticates the login options but still
		// rejects a corrupt SessionConfig signature with INVALID status and
		// keeps the control connection usable.
		assert (CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusInvalid, true, token) == 0xFFFF);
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
	auto makeKeys = [] { return PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true); };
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

	// Real SendMessage without local tunnels. Zero nonce suppresses
	// every status and the following nonce must receive exactly 16.
	auto remote = makeKeys ();
	const auto size = remote.GetPublic ()->GetFullLen ();
	std::vector<uint8_t> send (2 + size + 4 + 1 + 4, 0);
	htobe16buf (send.data (), id);
	assert (remote.GetPublic ()->ToBuffer (send.data () + 2, size) == size);
	htobe32buf (send.data () + 2 + size, 1);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, send.data (), send.size ());
	htobe32buf (send.data () + send.size () - 4, 1);
	SendFrame (socket, I2CP_SEND_MESSAGE_MESSAGE, send.data (), send.size ());
	status (1, 16);

	boost::asio::post (destination->GetService (), [destination, remote = std::move (remote)]
		{ LeaseSetLookupTestAccess::Deliver (*destination, remote); });
	status (2, 21);
	status (3, 22);
	status (4, 22);
	status (5, 21);
	status (6, 21);
	status (7, 16);
	const auto identity = local.GetPublic ()->GetIdentHash ();
	auto late = LeaseSetLookupTestAccess::HoldExpired (*destination, identity);
	status (8, eI2CPMessageStatusSendFailureExpired);
	boost::asio::post (destination->GetService (), [destination, identity, late = std::move (late)]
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
	assert (status.size () == 3 && status[2] == eI2CPSessionStatusDestroyed && bufbe16toh (status.data ()) == primaryID);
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
	TestGetDateConditional ();
	TestServerLifecycle ();
	TestAuth (true);
	TestAuth (false);
	TestSendStatuses ();
	TestDelivery (false);
	TestDelivery (true);
	TestSubsessions (true);
	TestSubsessions (false);
	// This fixture initializes process-wide transport budgets.
	TestBandwidthLimits ();
	return 0;
}
