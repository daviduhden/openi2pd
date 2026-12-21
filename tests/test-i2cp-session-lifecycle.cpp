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
#include <memory>
#include <mutex>
#include <thread>
#include <string_view>
#include <openssl/sha.h>
#include <vector>

#include <boost/asio.hpp>

#include "I2CP.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "Timestamp.h"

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
	{
		auto socket = connect ();
		// Strict policy denies direct CREATE. The compatibility
		// path still requires the correct SessionConfig signature.
		CreateSession (socket, keys, true, nullptr, eI2CPSessionStatusCreated, !strict, token, true);
	}
	assert (server.GetSessionsList ().empty () && server.GetAuthenticationFailures () >= 7);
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

	// A destination stopping itself from its own worker must defer the
	// join to a different thread. Reaching the destructor with a joinable
	// thread would terminate the process.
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
	TestServerLifecycle ();
	TestAuth (true);
	TestAuth (false);
	TestDelivery (false);
	TestDelivery (true);
	TestSubsessions (true);
	TestSubsessions (false);
	return 0;
}
