/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep protocol.
 *
 * Checks privilege-separation framing and field bounds:
 * magic/version/type/length validation, exact maximum sizes, log-record
 * string limits, SOCK_SEQPACKET channel behavior with peer credentials,
 * the per-type descriptor authority and the endpoint refusal rules: an
 * attributable fault is answered once with a decodable typed Error, while
 * a frame this build cannot name stays fatal.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <initializer_list>
#include <limits>
#include <poll.h>
#include <span>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "privsep/Channel.h"
#include "privsep/DataStorage.h"
#include "privsep/Protocol.h"
#include "privsep/Network.h"
#include "privsep/RouterStorage.h"
#include "privsep/Worker.h"
#include "PersistentStorage.h"
#include "TemporaryDirectory.h"

using namespace i2p::privsep;

namespace
{
#if defined(__FreeBSD__)
constexpr int RECORD_FLAGS = MSG_EOR;
#else
constexpr int RECORD_FLAGS = 0;
#endif

void CheckDescriptorHygiene ()
{
#ifndef _WIN32
	// PinStandardDescriptors is the worker entry point for manual and
	// exec'ed workers. It must keep the fixed 0..5 slots while closing
	// every foreign descriptor at or above 6 (close_range/closefrom or the
	// bounded fallback), even when the child inherited an arbitrary high
	// descriptor.
	const pid_t pid = ::fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		for (int fd = 0; fd <= 5; ++fd) ::close (fd);
		const int nullFd = ::open ("/dev/null", O_RDWR);
		if (nullFd < 0) ::_exit (2);
		for (int fd = 0; fd <= 5; ++fd)
			if (::dup2 (nullFd, fd) < 0) ::_exit (3);
		if (nullFd > 5) ::close (nullFd);
		const int foreign = ::open ("/dev/null", O_RDONLY);
		if (foreign < 6) ::_exit (4);
		const int moved = ::fcntl (foreign, F_DUPFD_CLOEXEC, 10);
		::close (foreign);
		if (moved < 10) ::_exit (5);
		if (!PinStandardDescriptors ()) ::_exit (6);
		for (int fd = 0; fd <= 5; ++fd)
			if (::fcntl (fd, F_GETFD) < 0) ::_exit (7);
		errno = 0;
		if (::fcntl (moved, F_GETFD) != -1 || errno != EBADF) ::_exit (8);
		::_exit (0);
	}
	int status = 0;
	assert (::waitpid (pid, &status, 0) == pid);
	assert (WIFEXITED (status) && WEXITSTATUS (status) == 0);
#endif
}

void CheckFailedStorageStart ()
{
	// No worker image is registered in this process. Both clients
	// acquire a private directory and then fail before creating a child.
	if (!::geteuid () || !::getegid ()) return;
	assert (ExecutablePath ().empty ());
	const i2p::test::TemporaryDirectory temporary;
	const auto root = temporary.CreateWorkerRoot ();
	RouterStorageClient router;
	DataStorageClient artifacts;
	std::string error;
	const auto slot = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	assert (slot >= 0 && !::close (slot));
	const auto released = [slot] { return ::fcntl (slot, F_GETFD) == -1 && errno == EBADF; };
	assert (!router.Start (root, error) && !error.empty ());
	assert (released () && router.WorkerPid () < 0);
	assert (!artifacts.Start (root, error) && !error.empty ());
	assert (released () && artifacts.WorkerPid () < 0 && artifacts.Generation () == 0);

	// Throw after the client takes ownership, before the spawn call.
	struct ClockFailure { };
	artifacts.SetClockForTesting ([] () -> std::chrono::steady_clock::time_point { throw ClockFailure { }; });
	bool caught = false;
	try
	{
		(void)artifacts.Start (root, error);
	}
	catch (const ClockFailure &)
	{
		caught = true;
	}
	artifacts.SetClockForTesting ({ });
	assert (caught && released () && artifacts.WorkerPid () < 0 && artifacts.Generation () == 0);
}

std::string LogConfig (bool useSyslog, std::string_view path, std::string_view tag)
{
	auto encoded = EncodeLogConfig (useSyslog, path, tag);
	assert (encoded.has_value ());
	return *encoded;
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

void ExpectDecodeError (const std::string & frame, ErrorCode expected)
{
	auto decoded = Decode (frame);
	assert (!decoded.has_value ());
	assert (decoded.error ().code == expected);
}

void SendAttributableMalformed (Channel & sender, uint32_t requestId)
{
	// Ping accepts no payload, but the known header is complete, so the
	// frame is attributable and recoverable rather than fatal.
	std::string raw
		= Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, static_cast<uint16_t> (MessageType::Ping), requestId, 1);
	raw += 'x';
	assert (::send (sender.Fd (), raw.data (), raw.size (), RECORD_FLAGS) == static_cast<ssize_t> (raw.size ()));
}

/*
 * ReceiveWithFd()'s attributable framing refusals and worker semantic
 * refusals share one channel-owned violation budget. Each category has a
 * control proving it still exhausts at MAX_PROTOCOL_VIOLATIONS alone, and
 * the mixed case terminates on the ninth fault while preserving a valid
 * frame and correlated refusal request ids.
 */
void CheckUnifiedProtocolViolationBudget ()
{
	// Category control: explicit semantic charges alone saturate and close.
	{
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		for (unsigned attempt = 0; attempt < Channel::MAX_PROTOCOL_VIOLATIONS; ++attempt)
			assert (pair->second.ChargeProtocolViolation ());
		assert (pair->second.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS);
		assert (pair->second.IsOpen ());
		assert (!pair->second.ChargeProtocolViolation ());
		assert (!pair->second.IsOpen ());
		assert (pair->second.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS + 1);
	}

	// Category control: framing refusals alone still allow eight and close
	// the ninth with no further Error reply.
	{
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		auto & sender = pair->first;
		auto & receiver = pair->second;
		receiver.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		for (unsigned attempt = 0; attempt < Channel::MAX_PROTOCOL_VIOLATIONS; ++attempt)
		{
			SendAttributableMalformed (sender, 2200 + attempt);
			auto idle = receiver.ReceiveWithFd (0);
			assert (idle.has_value () && !idle->has_value ());
			auto refusal = sender.Receive (1000);
			assert (refusal.has_value () && refusal->has_value ());
			assert ((*refusal)->type == MessageType::Error);
			assert ((*refusal)->requestId == 2200 + attempt);
			assert (receiver.ProtocolViolations () == attempt + 1);
		}
		SendAttributableMalformed (sender, 2300);
		auto terminal = receiver.ReceiveWithFd (0);
		assert (!terminal.has_value ());
		assert (!receiver.IsOpen ());
		assert (receiver.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS + 1);
		// Closing the endpoint makes the peer observe EOF, not a timeout.
		// Peek without consuming to prove no ninth refusal frame was queued.
		char byte = 0;
		ssize_t peeked;
		do peeked = ::recv (sender.Fd (), &byte, 1, MSG_PEEK);
		while (peeked < 0 && errno == EINTR);
		assert (peeked == 0);
		sender.Close ();
	}

	// Mixed categories: four attributable malformed channel refusals plus
	// four semantic refusals are tolerated; the fifth semantic refusal is
	// the ninth fault and closes the endpoint. A valid frame in between
	// proves request ids and the record stream stayed synchronized.
	{
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		auto & sender = pair->first;
		auto & receiver = pair->second;
		receiver.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		for (unsigned attempt = 0; attempt < 4; ++attempt)
		{
			SendAttributableMalformed (sender, 2400 + attempt);
			auto idle = receiver.ReceiveWithFd (0);
			assert (idle.has_value () && !idle->has_value ());
			auto refusal = sender.Receive (1000);
			assert (refusal.has_value () && refusal->has_value ());
			assert ((*refusal)->type == MessageType::Error);
			assert ((*refusal)->requestId == 2400 + attempt);
			assert (receiver.ProtocolViolations () == attempt + 1);
		}
		assert (sender.Send (Message { MessageType::Ping, 2500, { } }).has_value ());
		auto valid = receiver.ReceiveWithFd (1000);
		assert (valid.has_value () && valid->has_value ());
		assert ((*valid)->message.type == MessageType::Ping);
		assert ((*valid)->message.requestId == 2500);
		for (unsigned attempt = 0; attempt < 4; ++attempt) assert (receiver.ChargeProtocolViolation ());
		assert (receiver.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS);
		assert (receiver.IsOpen ());
		assert (!receiver.ChargeProtocolViolation ());
		assert (!receiver.IsOpen ());
		assert (receiver.ProtocolViolations () == Channel::MAX_PROTOCOL_VIOLATIONS + 1);
	}
}
}

void CheckAdoptValidatedRejectsPendingInput ()
{
	// A handed-off channel with a queued record could carry the broker's
	// credentials into the worker before the first genuine reply.
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	assert (pair->first.Send (Message { MessageType::Ping, 901, { } }).has_value ());
	const int fd = pair->second.Release ();
	assert (fd >= 0);
	auto adopted = Channel::AdoptValidated (fd, static_cast<uint32_t> (geteuid ()));
	assert (!adopted.has_value ());
#if defined(__FreeBSD__)
	// FreeBSD has no SO_PEERCRED before the first authenticated record,
	// so adoption is refused at the peer-identity check on this path.
	// The explicit pending-record error is checked on the other UNIX
	// transports.
	assert (adopted.error ().find ("unexpected uid") != std::string::npos);
#else
	assert (adopted.error ().find ("pending record") != std::string::npos);
#endif
	// The rejected descriptor is closed exactly once by AdoptValidated.
	assert (::fcntl (fd, F_GETFD) == -1 && errno == EBADF);
	pair->first.Close ();
}

static void CheckNetworkBatches ()
{
	NetworkBatch::Address address;
	address.port = 4000;
	assert (NetworkBatch::IsWellFormedAddress (address));
	address.ip[4] = 1;
	assert (!NetworkBatch::IsWellFormedAddress (address));
	address = { };
	address.port = 4001;
	address.v6 = true;
	address.ip[15] = 1;
	assert (NetworkBatch::IsWellFormedAddress (address));
	address.ip[10] = 0xff;
	address.ip[11] = 0xff;
	assert (!NetworkBatch::IsWellFormedAddress (address));
	address.ip[10] = address.ip[11] = 0;
	address.port = 0;
	assert (!NetworkBatch::IsWellFormedAddress (address));

	NetworkBatch config;
	config.generation = 15;
	config.count = 2;
	config.entries[0].address.port = 4000;
	config.entries[1].address.port = 4001;
	config.entries[1].address.v6 = true;
	const auto setup = MessageType::ConfigureNetwork;
	Message first { setup, 1, config.EncodePayload (setup) };
	assert (first.payload.size () == MaxPayloadFor (setup));
	assert (NetworkBatch::Parse (first, setup, 1, 0));
	config.entries[1].address.v6 = false;
	first.payload = config.EncodePayload (setup);
	assert (!NetworkBatch::Parse (first, setup, 1, 0));

	NetworkBatch batch;
	batch.generation = 15;
	batch.count = 8;
	const std::string full (1500, 'd');
	for (auto & item : batch.entries)
	{
		item.address.port = 4000;
		item.bytes = full;
	}
	for (auto type : { MessageType::NetworkExchange, MessageType::NetworkReply })
	{
		Message message { type, 2, batch.EncodePayload (type) };
		assert (message.payload.size () == MaxPayloadFor (type));
		assert (NetworkBatch::Parse (message, type, 2, 15, 8));
		assert (!NetworkBatch::Parse (message, type, 2, 16, 8));
		assert (!NetworkBatch::Parse (message, type, 1, 15, 8));
		message.payload.pop_back ();
		assert (!NetworkBatch::Parse (message, type, 2, 15, 8));
	}
	batch.count = 0;
	batch.sentMask = 2;
	const auto reply = MessageType::NetworkReply;
	Message result { reply, 3, batch.EncodePayload (reply) };
	assert (!NetworkBatch::Parse (result, reply, 3, 15, 1));
	assert (NetworkBatch::Parse (result, reply, 3, 15, 2));
	batch.sentMask = 0xff;
	Message fullMask { reply, 4, batch.EncodePayload (reply) };
	assert (!NetworkBatch::Parse (fullMask, reply, 4, 15, 7));
	assert (NetworkBatch::Parse (fullMask, reply, 4, 15, 8));
}

int main ()
{
	CheckDescriptorHygiene ();
	CheckFailedStorageStart ();
	CheckNetworkBatches ();
	// Round trip preserves type, request id and the bounded log fields.
	Message message { MessageType::LogRecord, 42, EncodeLogRecord (4, 123456789, "hello\nworld") };
	auto frame = Encode (message);
	assert (frame.has_value ());
	assert (frame->size () <= MAX_MESSAGE_SIZE);
	auto decoded = Decode (*frame);
	assert (decoded.has_value ());
	assert (decoded->type == MessageType::LogRecord);
	assert (decoded->requestId == 42);
	auto record = DecodeLogRecord (decoded->payload);
	assert (record.has_value ());
	assert (std::get<0> (*record) == 4);
	assert (std::get<1> (*record) == 123456789);
	assert (std::get<2> (*record) == "hello\nworld");

	// Golden header vector: network byte order, magic "IP2P", current
	// version and 16-byte layout are wire-visible and must not drift.
	{
		const Message empty { MessageType::Ping, 0x01020304u, { } };
		auto header = EncodeHeader (empty);
		assert (header.has_value ());
		assert (header->size () == HEADER_SIZE);
		const unsigned char expected[HEADER_SIZE] = { 0x49, 0x50, 0x32, 0x50, 0x00,
			static_cast<unsigned char> (PROTOCOL_VERSION), 0x00, 0x04, 0x01, 0x02, 0x03, 0x04, 0x00, 0x00, 0x00, 0x00 };
		assert (*header == std::string (reinterpret_cast<const char *> (expected), sizeof (expected)));
		auto combined = Encode (empty);
		assert (combined.has_value () && *combined == *header);
		assert (!EncodeHeader ({ static_cast<MessageType> (MAX_MESSAGE_TYPE + 1), 0, { } }).has_value ());
		Message oversized { MessageType::Ping, 0, std::string (1, 'x') };
		assert (!EncodeHeader (oversized).has_value ());
	}

	// Header validation: magic, version, type and length are checked
	// before
	// the payload is dispatched.
	ExpectDecodeError (Header (0, PROTOCOL_VERSION, 2, 0, 0), ErrorCode::Malformed);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION + 1, 2, 0, 0), ErrorCode::UnsupportedVersion);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, MIN_PROTOCOL_VERSION - 1, 2, 0, 0), ErrorCode::UnsupportedVersion);
	// Version 1 frames remain readable.
	assert (Decode (Header (PROTOCOL_MAGIC, MIN_PROTOCOL_VERSION, 2, 0, 0)).has_value ());
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 0, 0, 0), ErrorCode::UnknownType);
	// Error is a known type; the data-storage family follows it and the
	// boundary above the last known type is refused.
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 15, 0, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 16, 0, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 17, 0, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 18, 0, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 19, 0, 0)).has_value ());
	// Cancel is the version-4 type; the same header at version 3 is
	// refused instead of being interpreted with older semantics.
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 20, 0, 0)).has_value ());
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 3, 20, 0, 0), ErrorCode::UnsupportedVersion);
	// The Windows worker handshake is the version-5 type and is refused by
	// an older header and at the boundary above it.
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 21, 0, 0)).has_value ());
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 4, 21, 0, 0), ErrorCode::UnsupportedVersion);
	// The fixed-router-file read family is version 7 only.
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 46, 1, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 47, 1, 0)).has_value ());
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 6, 46, 1, 0), ErrorCode::UnsupportedVersion);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 6, 47, 1, 0), ErrorCode::UnsupportedVersion);
	// The data-storage list family is version 8 only.
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 48, 1, 0)).has_value ());
	assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 49, 1, 0)).has_value ());
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 7, 48, 1, 0), ErrorCode::UnsupportedVersion);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, 7, 49, 1, 0), ErrorCode::UnsupportedVersion);
	assert (MAX_MESSAGE_TYPE == 49);
	assert (AllowsOperation (EndpointRole::Supervisor, MessageType::ConfigureRotatingLog));
	assert (!AllowsOperation (EndpointRole::Log, MessageType::LogDelivery));
	assert (AllowsOperation (EndpointRole::Network, MessageType::ConfigureStream));
	assert (!AllowsOperation (EndpointRole::Core, MessageType::StreamExchange));
	assert (AllowsOperation (EndpointRole::Core, MessageType::StreamSession));
	assert (!AllowsOperation (EndpointRole::Network, MessageType::StreamSession));
	assert (!DescriptorPresenceAllowed (MessageType::StreamReply, true));
	assert (!DescriptorPresenceAllowed (MessageType::StreamSession, false));
	assert (DescriptorPresenceAllowed (MessageType::StreamSession, true));
	assert (AllowsOperation (EndpointRole::RouterSigner, MessageType::SignSSU2));
	assert (!AllowsOperation (EndpointRole::Network, MessageType::SignSSU2));
	assert (!AllowsOperation (EndpointRole::RouterStorage, MessageType::ConfigureRouterSignerSSU2));
	assert (!DescriptorPresenceAllowed (MessageType::ConfigureRouterSignerSSU2, false));
	assert (DescriptorPresenceAllowed (MessageType::ConfigureRouterSignerSSU2, true));
	assert (!DescriptorPresenceAllowed (MessageType::SignSSU2, true));
	assert (!DescriptorPresenceAllowed (MessageType::ReseedBegin, true));
	assert (!Encode ({ MessageType::ReseedChunk, 1, std::string (8201, 'x') }));
	assert (Encode ({ MessageType::ReseedChunk, 1, std::string (8200, 'x') }));
	assert (!DescriptorPresenceAllowed (MessageType::ConfigureRouterSigner, false));
	assert (DescriptorPresenceAllowed (MessageType::ConfigureRouterSigner, true));
	assert (!DescriptorPresenceAllowed (MessageType::SignRouterInfo, true));
	assert (!Encode ({ MessageType::SignRouterInfo, 1, std::string (4037, 'x') }));
	assert (AllowsOperation (EndpointRole::RouterStorage, MessageType::WindowsRouterRead));
	assert (!AllowsOperation (EndpointRole::Core, MessageType::WindowsRouterRead));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::WindowsRouterRead));
	assert (!AllowsOperation (EndpointRole::TorrentStorage, MessageType::WindowsRouterRead));
	assert (!DescriptorPresenceAllowed (MessageType::WindowsRouterRead, true));
	assert (AllowsOperation (EndpointRole::RouterStorage, MessageType::WindowsRouterWrite));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::WindowsRouterWrite));
	assert (!AllowsOperation (EndpointRole::TorrentStorage, MessageType::WindowsRouterWrite));
	assert (!Encode ({ MessageType::WindowsRouterWrite, 1, std::string (32, 'x') }));
	assert (AllowsOperation (EndpointRole::Log, MessageType::ConfigureWindowsLog));
	assert (!AllowsOperation (EndpointRole::Core, MessageType::ConfigureWindowsLog));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::ConfigureWindowsLog));
	assert (!Encode ({ MessageType::ConfigureWindowsLog, 1, std::string (21, 'x') }));
	for (uint16_t type = 22; type <= MAX_MESSAGE_TYPE; ++type)
		ExpectDecodeError (Header (PROTOCOL_MAGIC, 5, type, 1, 0), ErrorCode::UnsupportedVersion);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, MAX_MESSAGE_TYPE + 1, 0, 0), ErrorCode::UnknownType);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 0xffff, 0, 0), ErrorCode::UnknownType);

	// Configuration and supervisor types are accepted by framing;
	// role-specific payload and descriptor authorization belongs to
	// dispatch. Empty payload is legal for control messages, so the
	// boundary is accepted before dispatch.
	{
		auto fdConfig
			= Encode (Message { MessageType::ConfigureLogFd, 8, LogConfig (false, "/tmp/router.log", "test") });
		assert (fdConfig.has_value ());
		auto decodedConfig = Decode (*fdConfig);
		assert (decodedConfig.has_value ());
		assert (decodedConfig->type == MessageType::ConfigureLogFd);
		assert (decodedConfig->requestId == 8);
		assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 6, 0, 0)).has_value ());
		for (uint16_t type = 7; type <= MAX_MESSAGE_TYPE; ++type)
			assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, type, 1, 0)).has_value ());
		assert (Decode (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 3, 0, 0)).has_value ());
	}

	// Every truncated header prefix is malformed, never a partially parsed
	// message with default fields.
	{
		const auto complete = Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 5, 0);
		for (size_t length = 0; length < HEADER_SIZE; ++length)
		{
			auto truncated = Decode (std::string_view (complete).substr (0, length));
			assert (!truncated.has_value ());
			assert (truncated.error ().code == ErrorCode::Malformed);
		}
	}

	// A declared payload above the frame limit is a size error; a mismatch
	// between the declared and actual length is a framing error.
	ExpectDecodeError (
		Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, static_cast<uint32_t> (MAX_MESSAGE_SIZE)), ErrorCode::TooLarge);
	// Off-by-one on the documented limit: the largest legal declared
	// length is MAX_MESSAGE_SIZE - HEADER_SIZE; one more byte is rejected
	// as a size error even though the frame is short.
	ExpectDecodeError (
		Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, static_cast<uint32_t> (MAX_MESSAGE_SIZE - HEADER_SIZE + 1)),
		ErrorCode::TooLarge);
	ExpectDecodeError (
		Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, std::numeric_limits<uint32_t>::max ()), ErrorCode::TooLarge);
	// A type-2 frame above its own ceiling is a size error even when the
	// declared length would fit the global frame maximum: the per-type
	// bound, not the transport maximum, is what authorizes the payload.
	ExpectDecodeError (
		Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, static_cast<uint32_t> (MAX_MESSAGE_SIZE - HEADER_SIZE)),
		ErrorCode::TooLarge);
	// A header-only record one byte over the type ceiling is a size error
	// too.
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0,
						   static_cast<uint32_t> (MaxPayloadFor (MessageType::LogRecord) + 1)),
		ErrorCode::TooLarge);
	// A header that declares the per-type maximum but carries no payload
	// is a framing error: the length is legal for the type but absent.
	ExpectDecodeError (
		Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, static_cast<uint32_t> (MaxPayloadFor (MessageType::LogRecord))),
		ErrorCode::Malformed);
	ExpectDecodeError (Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, 1), ErrorCode::Malformed);
	{
		// Declared zero payload with trailing bytes.
		auto zeroLength = Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, 2, 0, 0);
		zeroLength.push_back ('x');
		ExpectDecodeError (zeroLength, ErrorCode::Malformed);
	}
	auto trailing = *frame;
	trailing.push_back ('x');
	ExpectDecodeError (trailing, ErrorCode::Malformed);
	assert (!Decode ("short").has_value ());
	assert (!Decode ("").has_value ());
	assert (!Decode (std::string (MAX_MESSAGE_SIZE + HEADER_SIZE, 'x')).has_value ());

	// A frame exactly at the largest per-type ceiling is accepted.
	static_assert (MaxPayloadFor (MessageType::RouterStorageRequest) < MAX_MESSAGE_SIZE - HEADER_SIZE,
		"no type may reach the transport maximum");
	Message maximum { MessageType::RouterStorageRequest, 7,
		std::string (MaxPayloadFor (MessageType::RouterStorageRequest), 'z') };
	auto maximumFrame = Encode (maximum);
	assert (maximumFrame.has_value ());
	assert (maximumFrame->size () == HEADER_SIZE + MaxPayloadFor (MessageType::RouterStorageRequest));
	auto maximumDecoded = Decode (*maximumFrame);
	assert (maximumDecoded.has_value ());
	assert (maximumDecoded->payload.size () == MaxPayloadFor (MessageType::RouterStorageRequest));

	// Encode refuses one byte above the type ceiling and an unknown type.
	Message tooLarge { MessageType::RouterStorageRequest, 0,
		std::string (MaxPayloadFor (MessageType::RouterStorageRequest) + 1, 'x') };
	auto tooLargeFrame = Encode (tooLarge);
	assert (!tooLargeFrame.has_value ());
	assert (tooLargeFrame.error ().code == ErrorCode::TooLarge);
	Message unknownType { static_cast<MessageType> (MAX_MESSAGE_TYPE + 1), 0, { } };
	auto unknownFrame = Encode (unknownType);
	assert (!unknownFrame.has_value ());
	assert (unknownFrame.error ().code == ErrorCode::UnknownType);

	// The version-7 fixed-router-file read family has its own narrow
	// role, descriptor and payload contract.
	{
		assert (PROTOCOL_VERSION >= 7);
		assert (MinVersionFor (MessageType::RouterStorageReadRequest) == 7);
		assert (MinVersionFor (MessageType::RouterStorageReadReply) == 7);
		assert (AllowsOperation (EndpointRole::RouterStorage, MessageType::RouterStorageReadRequest));
		assert (!AllowsOperation (EndpointRole::RouterStorage, MessageType::RouterStorageReadReply));
		assert (AllowsOperation (EndpointRole::Core, MessageType::RouterStorageReadReply));
		assert (!AllowsOperation (EndpointRole::Core, MessageType::RouterStorageReadRequest));
		for (auto role : { EndpointRole::Log, EndpointRole::Supervisor, EndpointRole::TorrentStorage,
				 EndpointRole::StorageBroker, EndpointRole::DataStorage, EndpointRole::Network,
				 EndpointRole::RouterSigner, EndpointRole::ReseedVerifier })
		{
			assert (!AllowsOperation (role, MessageType::RouterStorageReadRequest));
			assert (!AllowsOperation (role, MessageType::RouterStorageReadReply));
		}
		assert (!DescriptorPresenceAllowed (MessageType::RouterStorageReadRequest, true));
		assert (!DescriptorPresenceAllowed (MessageType::RouterStorageReadReply, true));
		assert (DescriptorPolicyFor (MessageType::RouterStorageReadRequest) == DescriptorPolicy::None);
		assert (DescriptorPolicyFor (MessageType::RouterStorageReadReply) == DescriptorPolicy::None);
		assert (MaxPayloadFor (MessageType::RouterStorageReadRequest) == 9);
		assert (MaxPayloadFor (MessageType::RouterStorageReadReply) == 14 + 32768);
		assert (Encode ({ MessageType::RouterStorageReadRequest, 1, std::string (9, 'x') }));
		assert (!Encode ({ MessageType::RouterStorageReadRequest, 1, std::string (10, 'x') }));
		assert (Encode ({ MessageType::RouterStorageReadReply, 1, std::string (32782, 'x') }));
		assert (!Encode ({ MessageType::RouterStorageReadReply, 1, std::string (32783, 'x') }));

		auto request = EncodeRouterStorageReadRequest (5, 2, 0);
		assert (request.has_value ());
		auto decodedRequest = DecodeRouterStorageReadRequest (*request);
		assert (decodedRequest && decodedRequest->generation == 5 && decodedRequest->file == 2
			&& decodedRequest->limit == 0);
		assert (EncodeRouterStorageReadRequest (std::numeric_limits<uint32_t>::max (), 4, 32768).has_value ());
		assert (!EncodeRouterStorageReadRequest (0, 2, 0).has_value ());
		assert (!EncodeRouterStorageReadRequest (5, 0, 0).has_value ());
		assert (!EncodeRouterStorageReadRequest (5, 5, 0).has_value ());
		assert (EncodeRouterStorageReadRequest (5, 2, 32769).error ().code == ErrorCode::TooLarge);
		assert (!DecodeRouterStorageReadRequest ("").has_value ());
		assert (!DecodeRouterStorageReadRequest (request->substr (0, 8)).has_value ());
		assert (!DecodeRouterStorageReadRequest (*request + "x").has_value ());
		{
			PayloadWriter zeroGeneration;
			zeroGeneration.WriteU32 (0);
			zeroGeneration.WriteU8 (2);
			zeroGeneration.WriteU32 (0);
			assert (!DecodeRouterStorageReadRequest (zeroGeneration.Data ()).has_value ());
			PayloadWriter zeroFile;
			zeroFile.WriteU32 (5);
			zeroFile.WriteU8 (0);
			zeroFile.WriteU32 (0);
			assert (!DecodeRouterStorageReadRequest (zeroFile.Data ()).has_value ());
			PayloadWriter badFile;
			badFile.WriteU32 (5);
			badFile.WriteU8 (5);
			badFile.WriteU32 (0);
			assert (!DecodeRouterStorageReadRequest (badFile.Data ()).has_value ());
			PayloadWriter tooLargeLimit;
			tooLargeLimit.WriteU32 (5);
			tooLargeLimit.WriteU8 (2);
			tooLargeLimit.WriteU32 (32769);
			auto rejected = DecodeRouterStorageReadRequest (tooLargeLimit.Data ());
			assert (!rejected && rejected.error ().code == ErrorCode::TooLarge);
		}

		const std::array<uint8_t, 3> body { 0x11, 0x22, 0x33 };
		auto metadata
			= EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 5, 3, std::span<const uint8_t> { });
		assert (metadata.has_value ());
		auto decodedMetadata = DecodeRouterStorageReadReply (*metadata);
		assert (decodedMetadata && decodedMetadata->status == RouterStorageReadStatus::Ok && decodedMetadata->file == 2
			&& decodedMetadata->generation == 5 && decodedMetadata->length == 3 && decodedMetadata->data.empty ());
		auto full
			= EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 5, 3, std::span<const uint8_t> (body));
		assert (full.has_value ());
		auto decodedFull = DecodeRouterStorageReadReply (*full);
		assert (decodedFull && decodedFull->status == RouterStorageReadStatus::Ok && decodedFull->file == 2
			&& decodedFull->generation == 5 && decodedFull->length == 3 && decodedFull->data.size () == 3
			&& std::equal (body.begin (), body.end (), decodedFull->data.begin ()));
		for (auto status : { RouterStorageReadStatus::Missing, RouterStorageReadStatus::Rejected })
		{
			auto empty = EncodeRouterStorageReadReply (status, 2, 5, 0, std::span<const uint8_t> { });
			assert (empty.has_value ());
			auto decoded = DecodeRouterStorageReadReply (*empty);
			assert (decoded && decoded->status == status && decoded->length == 0 && decoded->data.empty ());
			assert (!EncodeRouterStorageReadReply (status, 2, 5, 1, std::span<const uint8_t> { }).has_value ());
			assert (!EncodeRouterStorageReadReply (status, 2, 5, 0, std::span<const uint8_t> (body)).has_value ());
		}
		assert (!EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 5, 0, std::span<const uint8_t> { })
				.has_value ());
		assert (!EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 0, 5, 3, std::span<const uint8_t> { })
				.has_value ());
		assert (!EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 0, 3, std::span<const uint8_t> { })
				.has_value ());
		assert (!EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 5, 4, std::span<const uint8_t> (body))
				.has_value ());
		assert (!EncodeRouterStorageReadReply (
			static_cast<RouterStorageReadStatus> (3), 2, 5, 0, std::span<const uint8_t> { })
				.has_value ());
		assert (!EncodeRouterStorageReadReply (RouterStorageReadStatus::Ok, 2, 5, 32769, std::span<const uint8_t> { })
				.has_value ());
		assert (!DecodeRouterStorageReadReply ("").has_value ());
		assert (!DecodeRouterStorageReadReply (metadata->substr (0, 13)).has_value ());
		assert (!DecodeRouterStorageReadReply (*metadata + "x").has_value ());
		auto corruptFull = *full;
		corruptFull.back () ^= 1;
		auto truncatedFull = corruptFull.substr (0, corruptFull.size () - 1);
		assert (!DecodeRouterStorageReadReply (truncatedFull).has_value ());
		{
			PayloadWriter missingWithLength;
			missingWithLength.WriteU8 (static_cast<uint8_t> (RouterStorageReadStatus::Missing));
			missingWithLength.WriteU8 (2);
			missingWithLength.WriteU32 (5);
			missingWithLength.WriteU32 (2);
			missingWithLength.WriteU32 (0);
			assert (!DecodeRouterStorageReadReply (missingWithLength.Data ()).has_value ());
		}
		{
			PayloadWriter okZero;
			okZero.WriteU8 (static_cast<uint8_t> (RouterStorageReadStatus::Ok));
			okZero.WriteU8 (2);
			okZero.WriteU32 (5);
			okZero.WriteU32 (0);
			okZero.WriteU32 (0);
			assert (!DecodeRouterStorageReadReply (okZero.Data ()).has_value ());
		}
		{
			PayloadWriter mismatch;
			mismatch.WriteU8 (static_cast<uint8_t> (RouterStorageReadStatus::Ok));
			mismatch.WriteU8 (2);
			mismatch.WriteU32 (5);
			mismatch.WriteU32 (3);
			mismatch.WriteU32 (2);
			mismatch.WriteRaw ("ab");
			assert (!DecodeRouterStorageReadReply (mismatch.Data ()).has_value ());
		}
	}

	// Version 8 adds the data-storage Sybil report list family and the
	// enlarged private-input selector ceiling with legacy version fences.
	{
		assert (PROTOCOL_VERSION == 8);
		assert (MinVersionFor (MessageType::DataStorageListRequest) == 8);
		assert (MinVersionFor (MessageType::DataStorageListReply) == 8);
		assert (AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageListRequest));
		assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageListReply));
		assert (AllowsOperation (EndpointRole::Core, MessageType::DataStorageListReply));
		assert (!AllowsOperation (EndpointRole::Core, MessageType::DataStorageListRequest));
		for (auto role :
			{ EndpointRole::Log, EndpointRole::Supervisor, EndpointRole::TorrentStorage, EndpointRole::StorageBroker,
				EndpointRole::Network, EndpointRole::RouterSigner, EndpointRole::ReseedVerifier })
		{
			assert (!AllowsOperation (role, MessageType::DataStorageListRequest));
			assert (!AllowsOperation (role, MessageType::DataStorageListReply));
		}
		assert (!DescriptorPresenceAllowed (MessageType::DataStorageListRequest, true));
		assert (!DescriptorPresenceAllowed (MessageType::DataStorageListReply, true));
		assert (MaxPayloadFor (MessageType::DataStorageListRequest) == 5);
		assert (MaxPayloadFor (MessageType::DataStorageListReply) == 10 + 8 * 1024);
		assert (MaxPayloadFor (MessageType::ReadPrivateInput) == 109);
		assert (MaxPayloadFor (MessageType::PrivateInputReply) == 8305);

		auto listRequest = EncodeDataStorageListRequest (5, DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (listRequest.has_value ());
		auto decodedListRequest = DecodeDataStorageListRequest (*listRequest);
		assert (decodedListRequest && decodedListRequest->generation == 5
			&& decodedListRequest->kind == DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (!EncodeDataStorageListRequest (0, DATA_STORAGE_LIST_KIND_SYBIL_REPORT).has_value ());
		assert (!EncodeDataStorageListRequest (5, 15).has_value ());
		assert (!DecodeDataStorageListRequest ("").has_value ());
		assert (!DecodeDataStorageListRequest (*listRequest + "x").has_value ());

		const std::array<uint64_t, 3> epochs { 9, 5, 1 };
		auto listReply
			= EncodeDataStorageListReply (DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 7, epochs, true);
		assert (listReply.has_value ());
		auto decodedListReply = DecodeDataStorageListReply (*listReply);
		assert (decodedListReply && decodedListReply->status == DataStorageStatus::Ok
			&& decodedListReply->kind == DATA_STORAGE_LIST_KIND_SYBIL_REPORT && decodedListReply->generation == 7
			&& decodedListReply->truncated && decodedListReply->epochs.size () == epochs.size ()
			&& std::equal (epochs.begin (), epochs.end (), decodedListReply->epochs.begin ()));
		const std::array<uint64_t, 2> duplicate { 5, 5 };
		const std::array<uint64_t, 2> ascending { 1, 5 };
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 7, duplicate, false)
				.has_value ());
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 7, ascending, false)
				.has_value ());
		assert (!EncodeDataStorageListReply (
			DataStorageStatus::Rejected, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 7, epochs, false)
				.has_value ());
		std::vector<uint64_t> tooMany (MAX_DATA_STORAGE_LIST_ENTRIES + 1);
		for (size_t i = 0; i < tooMany.size (); ++i) tooMany[i] = tooMany.size () - i;
		assert (
			!EncodeDataStorageListReply (DataStorageStatus::Ok, DATA_STORAGE_LIST_KIND_SYBIL_REPORT, 7, tooMany, true)
				.has_value ());

		const std::string sybilSelector = "sybil-analysis/results/sybil-18446744073709551615.txt.gz";
		assert (sybilSelector.size () <= MAX_PRIVATE_INPUT_SELECTOR_SIZE);
		auto privateRead = EncodeReadPrivateInput (5, 0, 23, sybilSelector);
		assert (privateRead.has_value ());
		auto decodedRead = DecodeReadPrivateInput (*privateRead);
		assert (decodedRead && decodedRead->generation == 5 && decodedRead->offset == 0 && decodedRead->kind == 23
			&& decodedRead->name == sybilSelector);
		const std::string blindSelector (i2p::data::BLIND_CACHE_STORAGE_SELECTOR);
		auto blindRead = EncodeReadPrivateInput (5, 0, 24, blindSelector);
		assert (blindRead.has_value ());
		auto decodedBlindRead = DecodeReadPrivateInput (*blindRead);
		assert (decodedBlindRead && decodedBlindRead->generation == 5 && decodedBlindRead->offset == 0
			&& decodedBlindRead->kind == 24 && decodedBlindRead->name == blindSelector);
		assert (!EncodeReadPrivateInput (0, 0, 23, sybilSelector).has_value ());
		assert (
			!EncodeReadPrivateInput (5, 0, 23, std::string (MAX_PRIVATE_INPUT_SELECTOR_SIZE + 1, 'a')).has_value ());
		// Legacy v6/v7 headers retain the original 62/8258-byte ceilings.
		ExpectDecodeError (Header (PROTOCOL_MAGIC, 7, static_cast<uint16_t> (MessageType::ReadPrivateInput), 1,
							   PRIVATE_INPUT_V6_MAX_REQUEST_SIZE + 1)
				+ std::string (PRIVATE_INPUT_V6_MAX_REQUEST_SIZE + 1, 'x'),
			ErrorCode::UnsupportedVersion);
		ExpectDecodeError (Header (PROTOCOL_MAGIC, 7, static_cast<uint16_t> (MessageType::PrivateInputReply), 1,
							   PRIVATE_INPUT_V6_MAX_REPLY_SIZE + 1)
				+ std::string (PRIVATE_INPUT_V6_MAX_REPLY_SIZE + 1, 'x'),
			ErrorCode::UnsupportedVersion);
	}

	// Log-record field bounds: truncation on encode and rejection on
	// decode.
	std::string oversized (MAX_TEXT_SIZE + 100, 'a');
	auto oversizedPayload = EncodeLogRecord (5, 1, oversized);
	auto oversizedRecord = DecodeLogRecord (oversizedPayload);
	assert (oversizedRecord.has_value ());
	assert (std::get<2> (*oversizedRecord).size () == MAX_TEXT_SIZE);

	assert (!DecodeLogRecord ("").has_value ()); // missing level
	{
		PayloadWriter writer;
		writer.WriteU8 (4);
		assert (!DecodeLogRecord (writer.Data ()).has_value ()); // missing timestamp
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (4);
		writer.WriteU64BE (1);
		assert (!DecodeLogRecord (writer.Data ()).has_value ()); // missing length
	}
	{
		// String length larger than the remaining buffer.
		PayloadWriter writer;
		writer.WriteU8 (4);
		writer.WriteU64BE (1);
		writer.WriteU32 (5);
		writer.WriteU8 ('x');
		assert (!DecodeLogRecord (writer.Data ()).has_value ());
	}
	{
		// String length above MAX_TEXT_SIZE is rejected before allocation.
		PayloadWriter writer;
		writer.WriteU8 (4);
		writer.WriteU64BE (1);
		writer.WriteU32 (MAX_TEXT_SIZE + 1);
		auto malformed = DecodeLogRecord (writer.Data ());
		assert (!malformed.has_value ());
		assert (malformed.error ().code == ErrorCode::BadField);
	}
	{
		// Trailing bytes after a complete record are rejected.
		PayloadWriter writer;
		writer.WriteU8 (4);
		writer.WriteU64BE (1);
		writer.WriteString ("ok");
		writer.WriteU8 (0);
		auto malformed = DecodeLogRecord (writer.Data ());
		assert (!malformed.has_value ());
		assert (malformed.error ().code == ErrorCode::BadField);
	}

	// Log configuration validation.
	auto goodConfig = LogConfig (false, "/tmp/router.log", "open-i2pd");
	auto parsedConfig = DecodeLogConfig (goodConfig);
	assert (parsedConfig.has_value ());
	assert (!std::get<0> (*parsedConfig));
	assert (std::get<1> (*parsedConfig) == "/tmp/router.log");
	{
		PayloadWriter writer;
		writer.WriteU8 (2); // invalid bool encoding
		writer.WriteString ("");
		writer.WriteString ("tag");
		auto invalid = DecodeLogConfig (writer.Data ());
		assert (!invalid.has_value ());
		assert (invalid.error ().code == ErrorCode::BadField);
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (1);
		writer.WriteString ("/tmp/router.log");
		writer.WriteString ("tag");
		writer.WriteU8 (0); // trailing byte
		auto invalid = DecodeLogConfig (writer.Data ());
		assert (!invalid.has_value ());
		assert (invalid.error ().code == ErrorCode::BadField);
	}
	{
		// Embedded NUL would truncate the path in the worker's C APIs.
		PayloadWriter writer;
		writer.WriteU8 (0);
		writer.WriteString (std::string ("/tmp/bad\0name", 13));
		writer.WriteString ("tag");
		auto invalid = DecodeLogConfig (writer.Data ());
		assert (!invalid.has_value ());
		assert (invalid.error ().code == ErrorCode::BadField);
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (1);
		writer.WriteString ("");
		writer.WriteString (std::string ("ta\0g", 4));
		auto invalid = DecodeLogConfig (writer.Data ());
		assert (!invalid.has_value ());
		assert (invalid.error ().code == ErrorCode::BadField);
	}

	// Encoders reject an over-long path instead of truncating it to a
	// different filesystem object. The maximum is inclusive.
	assert (EncodeLogConfig (false, std::string (MAX_PATH_SIZE + 1, 'a'), "tag").error ().code == ErrorCode::BadField);
	assert (EncodeLogConfig (false, std::string ("/tmp/\0hidden", 12), "tag").error ().code == ErrorCode::BadField);
	assert (EncodeLogConfig (false, std::string (MAX_PATH_SIZE, 'a'), std::string (MAX_TEXT_SIZE, 't')).has_value ());

	// Typed Error replies round-trip and reject unknown/oversized fields.
	{
		const std::string payload = EncodeError (MessageType::TorrentStorageRequest, ErrorCode::Busy, "capacity");
		auto decodedError = DecodeError (payload);
		assert (decodedError.has_value ());
		assert (std::get<0> (*decodedError) == MessageType::TorrentStorageRequest);
		assert (std::get<1> (*decodedError) == ErrorCode::Busy);
		assert (std::get<2> (*decodedError) == "capacity");
		Message refusal { MessageType::Error, 7, payload };
		assert (IsCorrelatedError (refusal, MessageType::TorrentStorageRequest, 7));
		assert (!IsCorrelatedError (refusal, MessageType::TorrentStorageRequest, 8));
		assert (!IsCorrelatedError (refusal, MessageType::SpawnTorrentStorage, 7));
		refusal.payload = EncodeError (MessageType::SpawnTorrentStorage, ErrorCode::Busy, "capacity");
		assert (IsCorrelatedError (refusal, MessageType::SpawnTorrentStorage, 7));
		refusal.payload.push_back ('x');
		assert (!IsCorrelatedError (refusal, MessageType::SpawnTorrentStorage, 7));
		refusal.payload = EncodeError (MessageType::SpawnTorrentStorage, ErrorCode::None, "");
		assert (!IsCorrelatedError (refusal, MessageType::SpawnTorrentStorage, 7));
		for (auto operation : { MessageType::ReadPrivateInput, MessageType::DataStorageRequest })
		{
			refusal.payload = EncodeError (operation, ErrorCode::BadField, "rejected");
			assert (IsCorrelatedError (refusal, operation, 7));
			assert (!IsCorrelatedError (refusal, MessageType::SpawnTorrentStorage, 7));
			refusal.type = MessageType::DataStorageReply;
			assert (!IsCorrelatedError (refusal, operation, 7));
			refusal.type = MessageType::Error;
		}
		PayloadWriter badType;
		badType.WriteU16 (0xffff);
		badType.WriteU8 (static_cast<uint8_t> (ErrorCode::BadField));
		badType.WriteString ("x");
		assert (!DecodeError (badType.Data ()).has_value ());
		PayloadWriter badCode;
		badCode.WriteU16 (static_cast<uint16_t> (MessageType::Ping));
		badCode.WriteU8 (0xff);
		badCode.WriteString ("x");
		assert (!DecodeError (badCode.Data ()).has_value ());
		// The encoder clips the detail to MAX_ERROR_DETAIL, and the
		// decoder accepts the maximum while rejecting one more byte.
		const std::string clipped = EncodeError (
			MessageType::TorrentStorageRequest, ErrorCode::BadField, std::string (MAX_ERROR_DETAIL + 100, 'd'));
		auto clippedDecoded = DecodeError (clipped);
		assert (clippedDecoded.has_value ());
		assert (std::get<2> (*clippedDecoded).size () == MAX_ERROR_DETAIL);
		PayloadWriter overDetail;
		overDetail.WriteU16 (static_cast<uint16_t> (MessageType::Ping));
		overDetail.WriteU8 (static_cast<uint8_t> (ErrorCode::BadField));
		overDetail.WriteString (std::string (MAX_ERROR_DETAIL + 1, 'd'));
		assert (!DecodeError (overDetail.Data ()).has_value ());
	}

	// The operation matrix is shared by every transport and endpoint.
	assert (AllowsOperation (EndpointRole::Log, MessageType::LogRecord));
	assert (AllowsOperation (EndpointRole::Supervisor, MessageType::ConfigureLog));
	assert (AllowsOperation (EndpointRole::TorrentStorage, MessageType::TorrentStorageRequest));
	assert (!AllowsOperation (EndpointRole::TorrentStorage, MessageType::ConfigureRouterStorage));
	assert (!AllowsOperation (EndpointRole::RouterStorage, MessageType::LogRecord));
	assert (!AllowsOperation (EndpointRole::StorageBroker, MessageType::LogRecord));
	// The data-storage endpoint owns artifact operations only.
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::DataStorageRequest));
	assert (AllowsOperation (EndpointRole::DataStorage, MessageType::ConfigureDataStorage));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::LogRecord));
	assert (!AllowsOperation (EndpointRole::DataStorage, MessageType::RouterStorageRequest));
	assert (!AllowsOperation (EndpointRole::Log, MessageType::DataStorageRequest));
	assert (!AllowsOperation (EndpointRole::Supervisor, MessageType::DataStorageReply));

	// Descriptor authority is per type, and a sink must choose its frame
	// type by capability: ConfigureLogFd transfers a file and therefore
	// requires one, while ConfigureLog never carries one. Sending
	// ConfigureLogFd without a descriptor is refused before the payload is
	// parsed, which is why a syslog/foreground LogSink uses ConfigureLog.
	assert (!DescriptorPresenceAllowed (MessageType::ConfigureLogFd, false));
	assert (DescriptorPresenceAllowed (MessageType::ConfigureLogFd, true));
	assert (DescriptorPresenceAllowed (MessageType::ConfigureLog, false));
	assert (!DescriptorPresenceAllowed (MessageType::ConfigureLog, true));

	// Channel behavior: SOCK_SEQPACKET only, peer credentials, timeout
	// versus
	// peer close, and use after close.
	auto pair = Channel::CreatePair ();
#ifdef __APPLE__
	// XNU provides local stream and datagram sockets. Never emulate
	// sequenced packets by dropping the record boundary.
	assert (!pair);
	return 0;
#endif
	if (!pair)
	{
		// A platform without SOCK_SEQPACKET must not silently use a weaker
		// transport; the test fails rather than accepting a fallback.
		return 2;
	}
#if defined(__FreeBSD__) || defined(__NetBSD__)
	// A socket pair has no pathname connect handshake on these systems.
	assert (!pair->first.PeerUid ());
#ifdef __FreeBSD__
	assert (pair->second.Send ({ MessageType::Ping, 401, {} }));
	auto firstRecord = pair->first.Receive (1000);
	assert (firstRecord && *firstRecord && (**firstRecord).requestId == 401);
	auto recordUid = pair->first.PeerUid ();
	assert (recordUid && *recordUid == geteuid ());
#endif
#else
	auto uid = pair->first.PeerUid ();
	assert (uid.has_value ());
	assert (*uid == geteuid ());
#endif
	CheckUnifiedProtocolViolationBudget ();
	CheckAdoptValidatedRejectsPendingInput ();

	// A frame whose type has no registry row cannot be answered: the typed
	// Error names the offending type, and DecodeError rejects an unknown
	// one, so the refusal would be unreadable by the peer it is addressed
	// to. Such a frame is fatal, and the peer receives no answer at all.
	{
		auto unknown = Channel::CreatePair ();
		assert (unknown.has_value ());
		unknown->second.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		const std::string raw
			= Header (PROTOCOL_MAGIC, PROTOCOL_VERSION, static_cast<uint16_t> (MAX_MESSAGE_TYPE + 1), 900, 0);
		assert (::send (unknown->first.Fd (), raw.data (), raw.size (), RECORD_FLAGS) == static_cast<ssize_t> (raw.size ()));
		auto received = unknown->second.ReceiveWithFd (500);
		assert (!received.has_value ());
		pollfd pending { unknown->first.Fd (), POLLIN, 0 };
		assert (::poll (&pending, 1, 0) == 0);
		unknown->first.Close ();
		unknown->second.Close ();
	}

	// A known type carrying a forbidden descriptor is attributable, so the
	// endpoint answers it once with a typed Error that the far side can
	// decode and correlate by request id, and the channel stays usable.
	{
		auto attributable = Channel::CreatePair ();
		assert (attributable.has_value ());
		attributable->second.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		auto config = EncodeLogConfig (false, "/tmp/openi2pd-channel.log", "test");
		assert (config.has_value ());
		const int fd = ::open ("/dev/null", O_RDONLY);
		assert (fd >= 0);
		assert (attributable->first.SendWithFd (Message { MessageType::ConfigureLog, 4, *config }, fd).has_value ());
		::close (fd);
		auto idle = attributable->second.ReceiveWithFd (200);
		assert (idle.has_value () && !idle->has_value ());
		auto refusal = attributable->first.Receive (1000);
		assert (refusal.has_value () && refusal->has_value ());
		assert ((*refusal)->type == MessageType::Error);
		assert ((*refusal)->requestId == 4);
		auto decodedError = DecodeError ((*refusal)->payload);
		assert (decodedError.has_value ());
		assert (std::get<0> (*decodedError) == MessageType::ConfigureLog);
		assert (std::get<1> (*decodedError) == ErrorCode::BadField);
		attributable->second.Close ();
		attributable->first.Close ();
	}

	// A required descriptor that is absent, or present with the wrong
	// kind, is an attributable BadField refusal on the serving endpoint.
	{
		auto descriptorPair = Channel::CreatePair ();
		assert (descriptorPair.has_value ());
		descriptorPair->second.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		auto config = EncodeLogConfig (false, "/tmp/openi2pd-channel-missing.log", "test");
		assert (config.has_value ());
		assert (descriptorPair->first.Send (Message { MessageType::ConfigureLogFd, 5, *config }).has_value ());
		auto idle = descriptorPair->second.ReceiveWithFd (100);
		assert (idle.has_value () && !idle->has_value ());
		auto missing = descriptorPair->first.Receive (1000);
		assert (missing.has_value () && missing->has_value ());
		assert ((*missing)->type == MessageType::Error && (*missing)->requestId == 5);
		auto missingError = DecodeError ((*missing)->payload);
		assert (missingError.has_value ());
		assert (std::get<0> (*missingError) == MessageType::ConfigureLogFd);
		assert (std::get<1> (*missingError) == ErrorCode::BadField);

		const int wrongKind = ::open ("/dev/null", O_RDONLY);
		assert (wrongKind >= 0);
		assert (descriptorPair->first.SendWithFd (Message { MessageType::ConfigureLogFd, 6, *config }, wrongKind)
				.has_value ());
		::close (wrongKind);
		auto wrongIdle = descriptorPair->second.ReceiveWithFd (100);
		assert (wrongIdle.has_value () && !wrongIdle->has_value ());
		auto wrong = descriptorPair->first.Receive (1000);
		assert (wrong.has_value () && wrong->has_value ());
		assert ((*wrong)->type == MessageType::Error && (*wrong)->requestId == 6);
		auto wrongError = DecodeError ((*wrong)->payload);
		assert (wrongError.has_value ());
		assert (std::get<1> (*wrongError) == ErrorCode::BadField);
		assert (descriptorPair->second.IsOpen ());
		descriptorPair->second.Close ();
		descriptorPair->first.Close ();
	}

	// A tolerated refusal must not shrink the receive buffer: the frame
	// storage keeps its full capacity for the whole call, so the next
	// legitimate record is still delivered intact instead of being
	// truncated into a fatal ancillary-data fault. The refused frame here
	// is header-only (a descriptor on a zero-payload Ping), so a shrunk
	// buffer would be sixteen bytes. One byte beyond the header proves the
	// receive buffer was restored without assuming a kernel-specific
	// maximum SOCK_SEQPACKET record size; the maximum payload is covered by
	// the codec tests above.
	{
		auto recovery = Channel::CreatePair ();
		assert (recovery.has_value ());
		recovery->second.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		const int refusedFd = ::open ("/dev/null", O_RDONLY);
		assert (refusedFd >= 0);
		assert (recovery->first.SendWithFd (Message { MessageType::Ping, 11, { } }, refusedFd).has_value ());
		::close (refusedFd);
		auto refused = recovery->second.ReceiveWithFd (200);
		assert (refused.has_value () && !refused->has_value ());
		auto refusal = recovery->first.Receive (1000);
		assert (refusal.has_value () && refusal->has_value ());
		assert ((*refusal)->type == MessageType::Error);
		assert ((*refusal)->requestId == 11);
		Message large { MessageType::RouterStorageRequest, 12, std::string (1, 'v') };
		assert (recovery->first.Send (large).has_value ());
		auto delivered = recovery->second.ReceiveWithFd (2000);
		assert (delivered.has_value () && delivered->has_value ());
		assert ((*delivered)->fd < 0);
		assert ((*delivered)->message.type == MessageType::RouterStorageRequest);
		assert ((*delivered)->message.requestId == 12);
		assert ((*delivered)->message.payload == large.payload);
		recovery->second.Close ();
		recovery->first.Close ();
	}

	auto timeout = pair->second.Receive (50);
	assert (timeout.has_value ());
	assert (!timeout->has_value ());

	auto sent = pair->first.Send (message);
	assert (sent.has_value ());
	auto received = pair->second.Receive (1000);
	assert (received.has_value ());
	assert (received->has_value ());
	assert ((*received)->type == MessageType::LogRecord);
	assert ((*received)->requestId == 42);

	// Closing the peer is reported as an error, never as a timeout: a
	// worker that treats EOF as a timeout would spin forever.
	pair->first.Close ();
	auto closed = pair->second.Receive (1000);
	assert (!closed.has_value ());

	auto sendClosed = pair->first.Send (message);
	assert (!sendClosed.has_value ());
	assert (!pair->first.PeerUid ().has_value ());

	return 0;
}
