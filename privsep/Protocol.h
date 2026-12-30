/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Protocol.
 *
 * Defines the versioned worker frame, bounded payload and text codecs,
 * the typed log/storage/status encodings shared by every transport and
 * the per-endpoint operation allowlist. Decoders reject bad magic,
 * versions, types, oversized lengths, truncation, trailing bytes and
 * embedded NULs in path fields. Encoders are fallible for path fields
 * so a value is never silently truncated to a different filesystem
 * object.
 * Version 3 adds the data-storage frame family
 * (configure/request/reply) for hash-named runtime artifacts. Version 4
 * adds the shared MessageSpec registry (per-type roles, direction,
 * minimum version, payload ceiling and descriptor policy) and the
 * advisory Cancel frame. Version 5 adds Windows WorkerHello. Version
 * 6 adds Linux direct UDP and TCP network worker operations. Version 7
 * adds the Unix fixed-router-file read family. Version 8 adds the
 * data-storage Sybil report list family and the 96-byte private-input
 * selector ceiling. Versions 1..8 remain decodable. A type whose
 * minimum version is newer than the frame is rejected rather than
 * interpreted with different semantics; legacy v6/v7 private-input
 * frames retain their original 62/8258-byte ceilings.
 */

#ifndef I2PD_PRIVSEP_PROTOCOL_H__
#define I2PD_PRIVSEP_PROTOCOL_H__

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include "Expected.h"
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace i2p::privsep
{
inline constexpr uint32_t PROTOCOL_MAGIC = 0x49503250; // "IP2P"
// Version 2 adds the typed Error message and the shared role allowlist,
// while version 3 adds the data-storage frames. Version 4 adds the
// message registry and advisory Cancel, version 5 the Windows worker
// identity handshake, version 6 the direct network worker frames,
// version 7 the fixed-router-file read family and version 8 the
// data-storage Sybil report list family and enlarged private-input
// selector ceiling. Older frames stay readable so a worker from an
// earlier build cannot be silently starved of its own protocol.
inline constexpr uint16_t MIN_PROTOCOL_VERSION = 1;
inline constexpr uint16_t PROTOCOL_VERSION = 8;
/// Header fields are big-endian: magic at 0 (u32), version at 4 (u16),
/// type at 6 (u16), request id at 8 (u32), and payload length at 12
/// (u32). One transport record carries exactly this header and its
/// declared payload; see docs/security/ipc-protocol.md for per-type
/// authority and descriptor rules.
inline constexpr size_t HEADER_SIZE = 16;
inline constexpr size_t MAX_MESSAGE_SIZE = 64 * 1024;
inline constexpr size_t MAX_TEXT_SIZE = 8 * 1024;
inline constexpr size_t MAX_PATH_SIZE = 4096;
inline constexpr size_t MAX_ERROR_DETAIL = 256;
/*
 * Artifact names are canonical identities, typed key names or
 * fixed state files. The bound applies to each encoded payload,
 * including the extent header for chunked artifacts.
 */
inline constexpr size_t MAX_ARTIFACT_NAME_SIZE = 80;
inline constexpr size_t MAX_ARTIFACT_PAYLOAD_SIZE = 16 * 1024;
inline constexpr size_t MAX_ROUTER_STORAGE_FILE_SIZE = 32768;
inline constexpr uint8_t MAX_ROUTER_STORAGE_FILE_ID = 4;
/// Private input request: u32 generation, u32 offset, u8 kind, bounded
/// string. Version 6 allowed 49 selector bytes; version 8 allows 96.
inline constexpr size_t MAX_PRIVATE_INPUT_SELECTOR_SIZE = 96;
inline constexpr size_t PRIVATE_INPUT_V6_MAX_SELECTOR_SIZE = 49;
inline constexpr size_t DATA_STORAGE_CHUNK_SIZE = 8192;
inline constexpr size_t MAX_PRIVATE_INPUT_REQUEST_SIZE = 4 + 4 + 1 + 4 + MAX_PRIVATE_INPUT_SELECTOR_SIZE;
inline constexpr size_t PRIVATE_INPUT_V6_MAX_REQUEST_SIZE = 4 + 4 + 1 + 4 + PRIVATE_INPUT_V6_MAX_SELECTOR_SIZE;
inline constexpr size_t MAX_PRIVATE_INPUT_REPLY_SIZE = MAX_PRIVATE_INPUT_REQUEST_SIZE + 4 + DATA_STORAGE_CHUNK_SIZE;
inline constexpr size_t PRIVATE_INPUT_V6_MAX_REPLY_SIZE
	= PRIVATE_INPUT_V6_MAX_REQUEST_SIZE + 4 + DATA_STORAGE_CHUNK_SIZE;
/// Data-storage report list: u32 generation | u8 kind; reply fixed
/// header 10 bytes plus count u64 epochs (0..1024).
inline constexpr size_t MAX_DATA_STORAGE_LIST_ENTRIES = 1024;
inline constexpr size_t DATA_STORAGE_LIST_REQUEST_SIZE = 5;
inline constexpr size_t DATA_STORAGE_LIST_REPLY_HEADER_SIZE = 10;
inline constexpr size_t MAX_DATA_STORAGE_LIST_REPLY_SIZE
	= DATA_STORAGE_LIST_REPLY_HEADER_SIZE + 8 * MAX_DATA_STORAGE_LIST_ENTRIES;
inline constexpr uint8_t DATA_STORAGE_LIST_KIND_SYBIL_REPORT = 16;

enum class MessageType : uint16_t
{
	ConfigureLog = 1,
	LogRecord = 2,
	Shutdown = 3,
	Ping = 4,
	Pong = 5,
	/*
	 * Same payload as ConfigureLog, but a file sink MUST be accompanied by
	 * exactly one SCM_RIGHTS descriptor for an already-open log file. This
	 * lets the worker drop wpath/cpath and retain only stdio/rpath.
	 */
	ConfigureLogFd = 6,
	ConfigureTorrentStorage = 7,
	TorrentStorageRequest = 8,
	TorrentStorageReply = 9,
	SpawnTorrentStorage = 10,
	TorrentStorageSupervisorReply = 11,
	ConfigureRouterStorage = 12,
	RouterStorageRequest = 13,
	RouterStorageReply = 14,
	/*
	 * Typed rejection/status reply. The frame requestId identifies the
	 * rejected request; the payload is u16 offending-type, u8 ErrorCode
	 * and one bounded UTF-8/byte detail string. It never carries a
	 * descriptor.
	 */
	Error = 15,
	/*
	 * OpenBSD broker configuration for a delegated storage subdirectory.
	 * The pre-pledge worker inherits its exact root at fd 4.
	 * Payload: absolute delegated path, "." for that root,
	 * expected dev, expected ino.
	 */
	ConfigureTorrentStorageSupervised = 16,
	/*
	 * Data-storage configuration. Payload: absolute delegated root path,
	 * expected dev, expected ino, u32 client generation. On the Linux
	 * transport exactly one SCM_RIGHTS descriptor for the validated root
	 * is attached; the OpenBSD worker receives the root as inherited fd 4.
	 */
	ConfigureDataStorage = 17,
	/*
	 * One artifact operation. Payload: u8 kind, u8 nameLen, name bytes,
	 * u32 payloadLen, payload bytes. A zero payloadLen is a removal
	 * request. Kinds 1..3 retain the original one-frame encoding.
	 * Kinds 4..8 use u32 total, u32 offset, up to 8192 data bytes.
	 * A zero-length state write carries an eight-byte header.
	 */
	DataStorageRequest = 18,
	/*
	 * Reply to ConfigureDataStorage or DataStorageRequest. Payload:
	 * u8 status (0 ok, 1 rejected, 2 busy), u8 artifact kind (0 for the
	 * configuration reply) and u32 generation echoed from the configure
	 * request so a client can fence replies that belong to an older
	 * worker.
	 */
	DataStorageReply = 19,
	/*
	 * Abort one in-flight request. Payload: u32 requestId. It is advisory:
	 * the worker may have completed the side effect already, so a client
	 * must never treat a cancel as a rollback and must never replay an
	 * ambiguous write. `Busy`/`Error` remain the only replies.
	 */
	Cancel = 20,
	/*
	 * First frame a Windows worker sends after connecting to its
	 * supervisor. Payload: u8 worker role, u8 nonce length (32), 32 CSPRNG
	 * nonce bytes that the spawner generated and passed on the worker
	 * command line. The nonce binds the accepted pipe connection to a
	 * spawn. It is passed on the command line and is not secret from a
	 * same-user process; PID/session and SID checks remain part of
	 * authorization. The receiver is always the core: no worker endpoint
	 * may receive a handshake.
	 */
	WorkerHello = 21,
	ConfigureNetwork = 22,
	NetworkExchange = 23,
	NetworkReply = 24,
	// Child-local append handle, volume serial and file index.
	ConfigureWindowsLog = 25,
	// Fixed router file, read-only mapping and writable staging file.
	WindowsRouterWrite = 26,
	ConfigureRouterSigner = 27,
	SignRouterInfo = 28,
	RouterSignature = 29,
	ReseedBegin = 30,
	ReseedChunk = 31,
	ReseedExtract = 32,
	ReseedNext = 33,
	ReseedReply = 34,
	ReadPrivateInput = 35,
	PrivateInputReply = 36,
	WindowsRouterRead = 37,
	ConfigureRouterSignerSSU2 = 38,
	SignSSU2 = 39,
	ConfigureStream = 40,
	StreamExchange = 41,
	StreamReply = 42,
	StreamSession = 43,
	ConfigureRotatingLog = 44,
	LogDelivery = 45,
	/*
	 * Fixed-router-file read. Payload: u32 generation, u8 fixed-file id
	 * (1..4), u32 transfer limit (0 queries the length only, otherwise
	 * 1..32768). Reply: u8 status, u8 file id, u32 generation echoed,
	 * u32 complete length, u32 data length and exactly that many bytes.
	 */
	RouterStorageReadRequest = 46,
	RouterStorageReadReply = 47,
	/*
	 * Data-storage Sybil report listing. Request: u32 generation,
	 * u8 kind (only SybilReport = 16). Reply: u8 status, u8 kind,
	 * u32 generation, u16 count, u8 truncated, u8 reserved (0), then
	 * count u64 epochs newest-first strictly descending.
	 */
	DataStorageListRequest = 48,
	DataStorageListReply = 49
};

inline constexpr uint16_t MAX_MESSAGE_TYPE = static_cast<uint16_t> (MessageType::DataStorageListReply);

/// Range check only: it answers "this build has a row for the type",
/// never "this endpoint may receive it". Authorization is
/// `AllowsOperation`, which reads the registry below.
inline bool IsKnownMessageType (uint16_t type)
{
	return type >= static_cast<uint16_t> (MessageType::ConfigureLog) && type <= MAX_MESSAGE_TYPE;
}

/*
 * One decoded frame. `payload` owns its bytes, so a handler may keep a
 * Message after the wire buffer is released; the field accessors of
 * `PayloadReader` only borrow, so a decoded sub-field must be copied to
 * outlive it.
 * `requestId` is echoed unchanged in the reply: a reply whose id does
 * not match the request the sender is waiting for is dropped (or
 * refused) by the client, and `0` is reserved for fire-and-forget
 * frames such as `Shutdown` and `LogRecord`.
 */
struct Message
{
	MessageType type = MessageType::Ping;
	uint32_t requestId = 0;
	std::string payload;
};

enum class ErrorCode : uint8_t
{
	None = 0,
	Malformed = 1,
	TooLarge = 2,
	UnsupportedVersion = 3,
	UnknownType = 4,
	BadField = 5,
	NotAuthorized = 6,
	/* A transient worker-side failure (allocation/IO/child spawn). */
	Internal = 7,
	/* A bounded resource or concurrency limit was reached. */
	Busy = 8
};

inline bool IsKnownErrorCode (uint8_t code)
{
	return code <= static_cast<uint8_t> (ErrorCode::Busy);
}

/*
 * Per-endpoint operation allowlist. It is deliberately defined next to
 * the frame type so a role cannot silently gain an operation because a
 * dispatch switch changed. Clients use their own reply checks.
 */
enum class EndpointRole : uint8_t
{
	Supervisor,
	Log,
	RouterStorage,
	TorrentStorage,
	StorageBroker,
	DataStorage,
	/* The request-issuing side (router core or a supervisor client). */
	Core,
	Network,
	RouterSigner,
	ReseedVerifier,
	Count
};

/* Direction of a message from the sender's point of view. */
enum class MessageDirection : uint8_t
{
	Request = 0,
	Reply = 1
};

/*
 * Kind and requiredness of a side-channel descriptor. A descriptor is
 * part of the capability boundary, so it is declared per message type
 * here instead of being re-derived by each handler.
 */
enum class DescriptorPolicy : uint8_t
{
	None = 0,
	OptionalFile,
	RequiredFile,
	OptionalDirectory,
	RequiredDirectory,
	OptionalSocket,
	RequiredSocket
};

constexpr uint16_t RoleBit (EndpointRole role)
{
	return static_cast<uint16_t> (1u << static_cast<unsigned> (role));
}

constexpr uint16_t kAllWorkersMask = RoleBit (EndpointRole::Supervisor) | RoleBit (EndpointRole::Log)
	| RoleBit (EndpointRole::RouterStorage) | RoleBit (EndpointRole::TorrentStorage)
	| RoleBit (EndpointRole::StorageBroker) | RoleBit (EndpointRole::DataStorage) | RoleBit (EndpointRole::Network)
	| RoleBit (EndpointRole::RouterSigner) | RoleBit (EndpointRole::ReseedVerifier);
/// Every endpoint, including the requesting side. Only the typed
/// `Error` refusal is addressed this broadly.
constexpr uint16_t kAnyReceiverMask = kAllWorkersMask | RoleBit (EndpointRole::Core);
/*
 * Worker roles that only ever receive requests. The supervisor and the
 * storage broker are also clients: they issue their own requests, so
 * they receive the correlated reply (and the broker's accepted socket
 * hand-off). A pure worker that could receive a reply would be able to
 * forge the answer to a request it never received.
 */
constexpr uint16_t kPureWorkerMask = RoleBit (EndpointRole::Log) | RoleBit (EndpointRole::RouterStorage)
	| RoleBit (EndpointRole::TorrentStorage) | RoleBit (EndpointRole::DataStorage) | RoleBit (EndpointRole::Network)
	| RoleBit (EndpointRole::RouterSigner) | RoleBit (EndpointRole::ReseedVerifier);

/*
 * One row of the protocol registry. It is the single authority for
 * whether a type exists, which role may receive it, its direction, the
 * minimum protocol version that may carry it, its payload ceiling
 * (never the global 64 KiB) and the descriptor kind it may carry.
 * Encoders, decoders, channel descriptor checks, worker loops and tests
 * all read this table.
 */
struct MessageSpec
{
	MessageType type;
	uint16_t minVersion;
	MessageDirection direction;
	uint16_t receivers;
	size_t maxPayload;
	DescriptorPolicy descriptors;
};

inline constexpr MessageSpec kMessageSpecs[] = {
	{ MessageType::ConfigureLog, 1, MessageDirection::Request,
		RoleBit (EndpointRole::Supervisor) | RoleBit (EndpointRole::Log), 12297, DescriptorPolicy::None },
	{ MessageType::LogRecord, 1, MessageDirection::Request,
		RoleBit (EndpointRole::Supervisor) | RoleBit (EndpointRole::Log), 8205, DescriptorPolicy::None },
	{ MessageType::Shutdown, 1, MessageDirection::Request, kAllWorkersMask, 0, DescriptorPolicy::None },
	// Workers only. A worker never drives the requesting side, so the
	// core does not accept a Ping: the keepalive it needs is Pong, which
	// a worker sends only in answer to a Ping. The pre-dispatch
	// `WorkerHello` below is the single request the accepting side reads.
	{ MessageType::Ping, 1, MessageDirection::Request, kAllWorkersMask, 0, DescriptorPolicy::None },
	{ MessageType::Pong, 1, MessageDirection::Reply, RoleBit (EndpointRole::Core), 0, DescriptorPolicy::None },
	{ MessageType::ConfigureLogFd, 1, MessageDirection::Request, RoleBit (EndpointRole::Log), 12297,
		DescriptorPolicy::RequiredFile },
	{ MessageType::ConfigureTorrentStorage, 1, MessageDirection::Request,
		RoleBit (EndpointRole::StorageBroker) | RoleBit (EndpointRole::TorrentStorage), 8200,
		DescriptorPolicy::OptionalDirectory },
	{ MessageType::TorrentStorageRequest, 1, MessageDirection::Request, RoleBit (EndpointRole::TorrentStorage), 16401,
		DescriptorPolicy::None },
	{ MessageType::TorrentStorageReply, 1, MessageDirection::Reply, RoleBit (EndpointRole::Core), 16385,
		DescriptorPolicy::None },
	{ MessageType::SpawnTorrentStorage, 1, MessageDirection::Request, RoleBit (EndpointRole::StorageBroker), 4116,
		DescriptorPolicy::None },
	// Dual use: the broker acknowledges its own configuration without a
	// descriptor, and the supervisor hands one accepted worker socket to
	// the core. The core requires the descriptor itself before adopting
	// it.
	{ MessageType::TorrentStorageSupervisorReply, 1, MessageDirection::Reply,
		RoleBit (EndpointRole::Core) | RoleBit (EndpointRole::StorageBroker), 0, DescriptorPolicy::OptionalSocket },
	{ MessageType::ConfigureRouterStorage, 1, MessageDirection::Request, RoleBit (EndpointRole::RouterStorage), 4116,
		DescriptorPolicy::OptionalDirectory },
	{ MessageType::RouterStorageRequest, 1, MessageDirection::Request, RoleBit (EndpointRole::RouterStorage), 32769,
		DescriptorPolicy::None },
	{ MessageType::RouterStorageReply, 1, MessageDirection::Reply, RoleBit (EndpointRole::Core), 1,
		DescriptorPolicy::None },
	// The typed refusal is exempt from the request/reply direction rule.
	// A worker whose frame was refused has to be able to read the Error
	// that names the refusal; otherwise it would answer the refusal with
	// another refusal until the violation budget closed the channel. It
	// never carries a descriptor and its detail is bounded.
	{ MessageType::Error, 2, MessageDirection::Reply, kAnyReceiverMask, 263, DescriptorPolicy::None },
	{ MessageType::ConfigureTorrentStorageSupervised, 1, MessageDirection::Request,
		RoleBit (EndpointRole::TorrentStorage), 8300, DescriptorPolicy::None },
	{ MessageType::ConfigureDataStorage, 3, MessageDirection::Request, RoleBit (EndpointRole::DataStorage), 4200,
		DescriptorPolicy::OptionalDirectory },
	{ MessageType::DataStorageRequest, 3, MessageDirection::Request, RoleBit (EndpointRole::DataStorage), 16470,
		DescriptorPolicy::None },
	{ MessageType::DataStorageReply, 3, MessageDirection::Reply, RoleBit (EndpointRole::Core), 6,
		DescriptorPolicy::None },
	// Only the single-flight storage workers can honour a cancel; a log or
	// supervisor endpoint has no request table to abort.
	{ MessageType::Cancel, 4, MessageDirection::Request,
		RoleBit (EndpointRole::RouterStorage) | RoleBit (EndpointRole::TorrentStorage)
			| RoleBit (EndpointRole::DataStorage),
		4, DescriptorPolicy::None },
	// The Windows worker handshake: one role byte, one length byte and the
	// 32-byte spawn nonce. Only the accepting core receives it, and it is
	// the only request the requesting side ever reads; a bound worker may
	// neither send nor receive one.
	{ MessageType::WorkerHello, 5, MessageDirection::Request, RoleBit (EndpointRole::Core), 34,
		DescriptorPolicy::None },
	{ MessageType::ConfigureNetwork, 6, MessageDirection::Request, RoleBit (EndpointRole::Network), 47,
		DescriptorPolicy::None },
	{ MessageType::NetworkExchange, 6, MessageDirection::Request, RoleBit (EndpointRole::Network), 12177,
		DescriptorPolicy::None },
	{ MessageType::NetworkReply, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 12178,
		DescriptorPolicy::None },
	// The authenticated parent duplicates a file into this process
	// first. A numerical value on its own never transfers a handle.
	{ MessageType::ConfigureWindowsLog, 6, MessageDirection::Request, RoleBit (EndpointRole::Log), 20,
		DescriptorPolicy::None },
	{ MessageType::WindowsRouterWrite, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterStorage), 31,
		DescriptorPolicy::None },
	// Provision one read-only descriptor before admitting any body.
	// Requests carry a generation and one unsigned RouterInfo.
	{ MessageType::ConfigureRouterSigner, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterSigner), 36,
		DescriptorPolicy::RequiredFile },
	{ MessageType::SignRouterInfo, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterSigner), 4036,
		DescriptorPolicy::None },
	{ MessageType::RouterSignature, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 68,
		DescriptorPolicy::None },
	// Generation-bound public key, sequential bytes, extract and pull.
	{ MessageType::ReseedBegin, 6, MessageDirection::Request, RoleBit (EndpointRole::ReseedVerifier), 2048,
		DescriptorPolicy::None },
	{ MessageType::ReseedChunk, 6, MessageDirection::Request, RoleBit (EndpointRole::ReseedVerifier), 8200,
		DescriptorPolicy::None },
	{ MessageType::ReseedExtract, 6, MessageDirection::Request, RoleBit (EndpointRole::ReseedVerifier), 4,
		DescriptorPolicy::None },
	{ MessageType::ReseedNext, 6, MessageDirection::Request, RoleBit (EndpointRole::ReseedVerifier), 8,
		DescriptorPolicy::None },
	{ MessageType::ReseedReply, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 4106,
		DescriptorPolicy::None },
	// generation, offset, class and one bounded selector. The reply
	// echoes all four and adds the total size plus a single chunk.
	{ MessageType::ReadPrivateInput, 6, MessageDirection::Request, RoleBit (EndpointRole::DataStorage),
		MAX_PRIVATE_INPUT_REQUEST_SIZE, DescriptorPolicy::None },
	{ MessageType::PrivateInputReply, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core),
		MAX_PRIVATE_INPUT_REPLY_SIZE, DescriptorPolicy::None },
	{ MessageType::WindowsRouterRead, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterStorage), 31,
		DescriptorPolicy::None },
	{ MessageType::ConfigureRouterSignerSSU2, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterSigner), 36,
		DescriptorPolicy::RequiredFile },
	// Generation, purpose, up to two hashes, up to 32 field bytes.
	{ MessageType::SignSSU2, 6, MessageDirection::Request, RoleBit (EndpointRole::RouterSigner), 101,
		DescriptorPolicy::None },
	{ MessageType::ConfigureStream, 6, MessageDirection::Request, RoleBit (EndpointRole::Network), 47,
		DescriptorPolicy::None },
	{ MessageType::StreamExchange, 6, MessageDirection::Request, RoleBit (EndpointRole::Network), 35,
		DescriptorPolicy::None },
	{ MessageType::StreamReply, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 16, DescriptorPolicy::None },
	{ MessageType::StreamSession, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 43,
		DescriptorPolicy::RequiredSocket },
	{ MessageType::ConfigureRotatingLog, 6, MessageDirection::Request,
		RoleBit (EndpointRole::Supervisor) | RoleBit (EndpointRole::Log), 12297, DescriptorPolicy::None },
	{ MessageType::LogDelivery, 6, MessageDirection::Reply, RoleBit (EndpointRole::Core), 1, DescriptorPolicy::None },
	{ MessageType::RouterStorageReadRequest, 7, MessageDirection::Request, RoleBit (EndpointRole::RouterStorage), 9,
		DescriptorPolicy::None },
	{ MessageType::RouterStorageReadReply, 7, MessageDirection::Reply, RoleBit (EndpointRole::Core),
		14 + MAX_ROUTER_STORAGE_FILE_SIZE, DescriptorPolicy::None },
	{ MessageType::DataStorageListRequest, 8, MessageDirection::Request, RoleBit (EndpointRole::DataStorage),
		DATA_STORAGE_LIST_REQUEST_SIZE, DescriptorPolicy::None },
	{ MessageType::DataStorageListReply, 8, MessageDirection::Reply, RoleBit (EndpointRole::Core),
		MAX_DATA_STORAGE_LIST_REPLY_SIZE, DescriptorPolicy::None },
};

constexpr const MessageSpec * FindMessageSpec (uint16_t type)
{
	for (const auto & spec : kMessageSpecs)
		if (static_cast<uint16_t> (spec.type) == type) return &spec;
	return nullptr;
}

constexpr bool IsRequestType (MessageType type)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec && spec->direction == MessageDirection::Request;
}

constexpr bool IsReplyType (MessageType type)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec && spec->direction == MessageDirection::Reply;
}

/*
 * True for the request-direction frame read before any worker role
 * exists: the Windows `WorkerHello` spawn proof.
 *
 * This is the sole exception to receiving replies on the requesting
 * side. The receiver cannot assign role authority before authenticating
 * the frame. All other requests belong to worker endpoints.
 */
constexpr bool IsPreDispatchHandshake (MessageType type)
{
	return type == MessageType::WorkerHello;
}

/*
 * What each side may put on the wire, derived from the registry instead
 * of a second hand-written direction switch. A bound worker sends only
 * replies; it writes its pre-dispatch handshake before the role binds.
 *
 * The requesting side sends requests and the typed `Error` refusal, but
 * never the spawn proof, which only a worker connection may send.
 */
constexpr bool WorkerMaySend (MessageType type)
{
	return IsReplyType (type);
}

constexpr bool RequesterMaySend (MessageType type)
{
	return type == MessageType::Error || (IsRequestType (type) && !IsPreDispatchHandshake (type));
}

constexpr size_t MaxPayloadFor (MessageType type)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec ? spec->maxPayload : 0;
}

constexpr uint16_t MinVersionFor (MessageType type)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec ? spec->minVersion : PROTOCOL_VERSION;
}

constexpr DescriptorPolicy DescriptorPolicyFor (MessageType type)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec ? spec->descriptors : DescriptorPolicy::None;
}

/*
 * Presence half of the descriptor policy, exposed so tests and backends
 * can assert it without an OS call. Kind validation (regular file,
 * directory, socket) stays in the transport because it needs `fstat`.
 */
constexpr bool DescriptorPresenceAllowed (MessageType type, bool present)
{
	switch (DescriptorPolicyFor (type))
	{
	case DescriptorPolicy::None: return !present;
	case DescriptorPolicy::OptionalFile:
	case DescriptorPolicy::OptionalDirectory:
	case DescriptorPolicy::OptionalSocket: return true;
	case DescriptorPolicy::RequiredFile:
	case DescriptorPolicy::RequiredDirectory:
	case DescriptorPolicy::RequiredSocket: return present;
	}
	return false;
}

constexpr bool IsKnownMessageDirection (MessageDirection direction)
{
	switch (direction)
	{
	case MessageDirection::Request:
	case MessageDirection::Reply: return true;
	}
	return false;
}

constexpr bool IsKnownDescriptorPolicy (DescriptorPolicy policy)
{
	switch (policy)
	{
	case DescriptorPolicy::None:
	case DescriptorPolicy::OptionalFile:
	case DescriptorPolicy::RequiredFile:
	case DescriptorPolicy::OptionalDirectory:
	case DescriptorPolicy::RequiredDirectory:
	case DescriptorPolicy::OptionalSocket:
	case DescriptorPolicy::RequiredSocket: return true;
	}
	return false;
}

/*
 * Validate one registry row in isolation. This is the single structural
 * check used by `ValidateMessageRegistry` and by negative fixtures that
 * mutate one field at a time.
 */
constexpr bool ValidateMessageSpec (const MessageSpec & spec)
{
	if (!IsKnownMessageDirection (spec.direction)) return false;
	if (!IsKnownDescriptorPolicy (spec.descriptors)) return false;
	if (spec.receivers == 0) return false;
	if ((spec.receivers & static_cast<uint16_t> (~kAnyReceiverMask)) != 0) return false;
	if (spec.maxPayload > MAX_MESSAGE_SIZE - HEADER_SIZE) return false;
	if (spec.maxPayload > std::numeric_limits<uint32_t>::max ()) return false;
	if (spec.minVersion < MIN_PROTOCOL_VERSION || spec.minVersion > PROTOCOL_VERSION) return false;
	return true;
}

/*
 * Authorize one received frame for a receiving role. A sender cannot
 * claim a different role on the wire, a reply type is not accepted by a
 * pure worker role because the registry gives replies to the requesting
 * side, and a request type is not accepted by the requesting side. The
 * typed `Error` refusal and the Windows pre-dispatch handshake are the
 * two documented exceptions; `ValidateDirectionInvariants` pins both.
 */
constexpr bool AllowsOperation (EndpointRole role, MessageType type)
{
	if (role == EndpointRole::Count) return false;
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (type));
	return spec && (spec->receivers & RoleBit (role)) != 0;
}

/*
 * Compile-time direction invariant over the registry, so the runtime
 * authorization test and every transport share one authority:
 * - a request is received by worker endpoints only, except the
 *   pre-dispatch spawn proof the accepting side must read;
 * - a reply reaches the requesting side, never a pure worker role,
 *   except the typed `Error` refusal a refused worker must read;
 * - only the storage broker receives another reply, because it issues
 *   its own requests and consumes the dual-use supervisor reply.
 *
 * A violation changes the topology: it decides whether a worker can
 * drive the router or forge another client's reply.
 */
constexpr bool ValidateDirectionInvariants ()
{
	for (const auto & spec : kMessageSpecs)
	{
		if (!ValidateMessageSpec (spec)) return false;
		if (spec.direction == MessageDirection::Request)
		{
			if (IsPreDispatchHandshake (spec.type))
			{
				if (spec.receivers != RoleBit (EndpointRole::Core)) return false;
				continue;
			}
			if ((spec.receivers & RoleBit (EndpointRole::Core)) != 0) return false;
			if ((spec.receivers & static_cast<uint16_t> (~kAllWorkersMask)) != 0) return false;
			continue;
		}
		// Every reply reaches the requesting side. The broker's dual-use
		// acknowledgement is the only one a worker-side client also reads.
		if ((spec.receivers & RoleBit (EndpointRole::Core)) == 0) return false;
		if (spec.type == MessageType::Error) continue;
		if ((spec.receivers & kPureWorkerMask) != 0) return false;
		const uint16_t permitted = RoleBit (EndpointRole::Core) | RoleBit (EndpointRole::StorageBroker);
		if ((spec.receivers & static_cast<uint16_t> (~permitted)) != 0) return false;
		if ((spec.receivers & RoleBit (EndpointRole::StorageBroker)) != 0
			&& spec.type != MessageType::TorrentStorageSupervisorReply)
			return false;
	}
	return true;
}

static_assert (ValidateDirectionInvariants (), "message direction violates the request/reply topology");

constexpr bool ValidateMessageRegistry ()
{
	size_t expected = static_cast<size_t> (MessageType::ConfigureLog);
	for (const auto & spec : kMessageSpecs)
	{
		if (static_cast<size_t> (spec.type) != expected) return false;
		if (!ValidateMessageSpec (spec)) return false;
		++expected;
	}
	return expected == static_cast<size_t> (MAX_MESSAGE_TYPE) + 1;
}

static_assert (ValidateMessageRegistry (), "message registry is incomplete or out of order");
static_assert (MaxPayloadFor (MessageType::RouterStorageRequest) <= MAX_MESSAGE_SIZE - HEADER_SIZE,
	"per-type ceiling exceeds the frame maximum");
static_assert (MaxPayloadFor (MessageType::RouterStorageReadRequest) == 9, "router storage read request ceiling");
static_assert (MaxPayloadFor (MessageType::RouterStorageReadReply) == 14 + MAX_ROUTER_STORAGE_FILE_SIZE,
	"router storage read reply ceiling");
static_assert (MAX_PRIVATE_INPUT_SELECTOR_SIZE == 96, "private input selector ceiling");
static_assert (MAX_PRIVATE_INPUT_REQUEST_SIZE == 109, "private input request ceiling");
static_assert (MAX_PRIVATE_INPUT_REPLY_SIZE == 8305, "private input reply ceiling");
static_assert (MaxPayloadFor (MessageType::ReadPrivateInput) == MAX_PRIVATE_INPUT_REQUEST_SIZE,
	"private input request registry ceiling");
static_assert (MaxPayloadFor (MessageType::PrivateInputReply) == MAX_PRIVATE_INPUT_REPLY_SIZE,
	"private input reply registry ceiling");
static_assert (MAX_DATA_STORAGE_LIST_REPLY_SIZE == 8202, "data storage list reply ceiling");
static_assert (MaxPayloadFor (MessageType::DataStorageListRequest) == DATA_STORAGE_LIST_REQUEST_SIZE,
	"data storage list request ceiling");
static_assert (MaxPayloadFor (MessageType::DataStorageListReply) == MAX_DATA_STORAGE_LIST_REPLY_SIZE,
	"data storage list reply registry ceiling");

struct ProtocolError
{
	ErrorCode code;
	std::string_view text;
};

/// Owns encoded payload bytes. Multi-byte integers use network byte
/// order. Data() borrows the string; later writes change its contents
/// and can invalidate views or iterators into its storage.
///
/// A writer has no internal synchronization or aggregate payload cap.
/// Serialize access externally and let the message encoder enforce its
/// registry ceiling before publishing bytes to a channel.
class PayloadWriter
{
public:
	void WriteU8 (uint8_t value) { m_Data.push_back (static_cast<char> (value)); }
	void WriteU16 (uint16_t value)
	{
		WriteU8 (value >> 8);
		WriteU8 (value & 0xff);
	}
	void WriteU32 (uint32_t value)
	{
		WriteU16 (static_cast<uint16_t> (value >> 16));
		WriteU16 (static_cast<uint16_t> (value & 0xffff));
	}
	void WriteU64BE (uint64_t value)
	{
		WriteU32 (static_cast<uint32_t> (value >> 32));
		WriteU32 (static_cast<uint32_t> (value & 0xffffffff));
	}
	// Bounded by MAX_TEXT_SIZE. Log records therefore truncate rather
	// than copy unbounded text supplied by a router thread.
	void WriteString (std::string_view value)
	{
		const auto size = std::min (value.size (), MAX_TEXT_SIZE);
		WriteU32 (static_cast<uint32_t> (size));
		m_Data.append (value.substr (0, size));
	}
	/*
	 * Append one length-prefixed field without truncation. A false result
	 * leaves the writer unchanged; a successful append can invalidate
	 * outstanding views into Data().
	 *
	 * The caller supplies a protocol field limit representable in u32.
	 * This helper checks that limit, not the enclosing message ceiling.
	 */
	bool WriteStringBounded (std::string_view value, size_t limit)
	{
		if (value.size () > limit) return false;
		WriteU32 (static_cast<uint32_t> (value.size ()));
		m_Data.append (value);
		return true;
	}
	/* Path fields have no embedded NUL and are bounded before framing. */
	bool WritePath (std::string_view value)
	{
		return value.find ('\0') == std::string_view::npos && WriteStringBounded (value, MAX_PATH_SIZE);
	}
	/*
	 * Raw bytes with no length prefix. Used by the data-storage request
	 * family, whose name/payload lengths are already explicit u8/u32
	 * fields. The caller is responsible for the bound; the encoder checks
	 * it. An empty span writes nothing: a removal request has no bytes.
	 * Appending a zero-length range from a null pointer must not be
	 * expressed as a string operation at all.
	 */
	void WriteBytes (std::span<const uint8_t> bytes)
	{
		if (bytes.empty ()) return;
		m_Data.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	}
	/*
	 * Unchecked append for values whose length prefix was written
	 * separately. Nothing here enforces a bound, so the caller must have
	 * validated the size against the type's registry ceiling first; a
	 * wrong count desynchronises the decoder instead of being reported.
	 */
	void WriteRaw (std::string_view bytes) { m_Data.append (bytes); }
	const std::string & Data () const { return m_Data; }
	/// Transfer the completed buffer to its sole owner. The caller
	/// must clear any sensitive payload after the final use.
	[[nodiscard]] std::string TakeData () && noexcept { return std::move (m_Data); }

private:
	std::string m_Data;
};

/// Cursor over a borrowed frame or payload. Views returned by
/// ReadString and ReadRaw borrow the original buffer, which must
/// outlive both reader and view. A failed multi-byte read can advance
/// the cursor; abandon the reader on error.
///
/// Each reader is one mutable parsing cursor, not shared thread state.
/// Done() proves exact field consumption only; semantic validation,
/// peer identity and operation authorization remain caller duties.
class PayloadReader
{
public:
	explicit PayloadReader (std::string_view data)
		: m_Data (data)
	{
	}

	i2p::expected<uint8_t, ProtocolError> ReadU8 ()
	{
		if (m_Pos >= m_Data.size ()) return Bad ("truncated u8");
		return static_cast<uint8_t> (m_Data[m_Pos++]);
	}
	i2p::expected<uint16_t, ProtocolError> ReadU16 ()
	{
		auto hi = ReadU8 ();
		if (!hi) return i2p::unexpected (hi.error ());
		auto lo = ReadU8 ();
		if (!lo) return i2p::unexpected (lo.error ());
		return static_cast<uint16_t> ((*hi << 8) | *lo);
	}
	i2p::expected<uint32_t, ProtocolError> ReadU32 ()
	{
		auto hi = ReadU16 ();
		if (!hi) return i2p::unexpected (hi.error ());
		auto lo = ReadU16 ();
		if (!lo) return i2p::unexpected (lo.error ());
		return (static_cast<uint32_t> (*hi) << 16) | *lo;
	}
	i2p::expected<uint64_t, ProtocolError> ReadU64BE ()
	{
		auto hi = ReadU32 ();
		if (!hi) return i2p::unexpected (hi.error ());
		auto lo = ReadU32 ();
		if (!lo) return i2p::unexpected (lo.error ());
		return (static_cast<uint64_t> (*hi) << 32) | *lo;
	}
	i2p::expected<std::string_view, ProtocolError> ReadString ()
	{
		auto size = ReadU32 ();
		if (!size) return i2p::unexpected (size.error ());
		if (*size > MAX_TEXT_SIZE || *size > m_Data.size () - m_Pos) return Bad ("invalid string length");
		auto value = m_Data.substr (m_Pos, *size);
		m_Pos += *size;
		return value;
	}
	/*
	 * Raw bytes of an explicitly declared length, never beyond the
	 * buffer. */
	i2p::expected<std::string_view, ProtocolError> ReadRaw (size_t length)
	{
		if (length > Remaining ()) return Bad ("truncated field");
		auto value = m_Data.substr (m_Pos, length);
		m_Pos += length;
		return value;
	}
	size_t Remaining () const { return m_Data.size () - m_Pos; }
	bool Done () const { return m_Pos == m_Data.size (); }

private:
	static i2p::unexpected<ProtocolError> Bad (std::string_view text)
	{
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, text });
	}
	std::string_view m_Data;
	size_t m_Pos = 0;
};

/*
 * Encode only the 16-byte header. A transport that can scatter/gather
 * sends the header and the caller-owned payload as two iovecs, so the
 * hot path does not concatenate a second copy of every frame. `Encode`
 * remains the contiguous form used by tests and the native adapters.
 */
inline i2p::expected<std::string, ProtocolError> EncodeHeader (const Message & message)
{
	const auto * spec = FindMessageSpec (static_cast<uint16_t> (message.type));
	if (!spec) return i2p::unexpected (ProtocolError { ErrorCode::UnknownType, "unknown message type" });
	if (message.payload.size () > spec->maxPayload)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "message too large for its type" });
	if (message.payload.size () > MAX_MESSAGE_SIZE - HEADER_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "message too large" });

	PayloadWriter header;
	header.WriteU32 (PROTOCOL_MAGIC);
	header.WriteU16 (PROTOCOL_VERSION);
	header.WriteU16 (static_cast<uint16_t> (message.type));
	header.WriteU32 (message.requestId);
	header.WriteU32 (static_cast<uint32_t> (message.payload.size ()));
	return header.Data ();
}

inline i2p::expected<std::string, ProtocolError> Encode (const Message & message)
{
	auto header = EncodeHeader (message);
	if (!header) return i2p::unexpected (header.error ());
	std::string out = std::move (*header);
	out.append (message.payload);
	return out;
}

/*
 * Header-level view of a received record. It exists so a transport can
 * answer a recoverable framing fault with a typed `Error` reply -
 * correlated by `requestId` - instead of tearing down the channel. Only
 * a record whose magic, version and declared length are consistent may
 * be answered; anything else is unattributable and stays fatal.
 */
struct FrameInspection
{
	bool headerPresent = false;
	bool magicValid = false;
	uint16_t version = 0;
	uint16_t rawType = 0;
	uint32_t requestId = 0;
	uint32_t declaredLength = 0;
	bool lengthConsistent = false;
};

inline FrameInspection InspectFrame (std::string_view frame)
{
	FrameInspection out;
	if (frame.size () < HEADER_SIZE) return out;
	PayloadReader reader (frame.substr (0, HEADER_SIZE));
	auto magic = reader.ReadU32 ();
	auto version = reader.ReadU16 ();
	auto type = reader.ReadU16 ();
	auto request = reader.ReadU32 ();
	auto length = reader.ReadU32 ();
	if (!magic || !version || !type || !request || !length) return out;
	out.headerPresent = true;
	out.magicValid = *magic == PROTOCOL_MAGIC;
	out.version = *version;
	out.rawType = *type;
	out.requestId = *request;
	out.declaredLength = *length;
	out.lengthConsistent = out.magicValid && out.declaredLength == frame.size () - HEADER_SIZE;
	return out;
}

/*
 * True for a decode failure that describes the frame rather than the
 * peer connection. A transport may answer it once, keep the channel,
 * and apply a bounded violation budget; a credential or ancillary-data
 * failure is never recoverable.
 */
inline bool IsRecoverableFrameFault (const ProtocolError & error)
{
	switch (error.code)
	{
	case ErrorCode::UnknownType:
	case ErrorCode::UnsupportedVersion:
	case ErrorCode::TooLarge:
	case ErrorCode::Malformed: return true;
	default: return false;
	}
}

/*
 * Decode one complete transport record into owned payload bytes.
 * No views into frame escape on success, so the receive buffer may be
 * reused once this call returns. Framing errors carry constant
 * diagnostic text rather than bytes supplied by the peer.
 *
 * This verifies framing and registry limits, not payload semantics or
 * sender authority. The channel must authenticate its peer and validate
 * attached descriptors. The endpoint must authorize the message type
 * and decode its payload before performing a side effect.
 */
inline i2p::expected<Message, ProtocolError> Decode (std::string_view frame)
{
	if (frame.size () < HEADER_SIZE) return i2p::unexpected (ProtocolError { ErrorCode::Malformed, "short frame" });
	PayloadReader reader (frame.substr (0, HEADER_SIZE));
	auto magic = reader.ReadU32 ();
	if (!magic) return i2p::unexpected (magic.error ());
	auto version = reader.ReadU16 ();
	if (!version) return i2p::unexpected (version.error ());
	auto type = reader.ReadU16 ();
	if (!type) return i2p::unexpected (type.error ());
	auto request = reader.ReadU32 ();
	if (!request) return i2p::unexpected (request.error ());
	auto length = reader.ReadU32 ();
	if (!length) return i2p::unexpected (length.error ());
	if (*magic != PROTOCOL_MAGIC) return i2p::unexpected (ProtocolError { ErrorCode::Malformed, "bad magic" });
	if (*version < MIN_PROTOCOL_VERSION || *version > PROTOCOL_VERSION)
		return i2p::unexpected (ProtocolError { ErrorCode::UnsupportedVersion, "bad version" });
	const auto * spec = FindMessageSpec (*type);
	if (!spec) return i2p::unexpected (ProtocolError { ErrorCode::UnknownType, "unknown type" });
	// A type introduced in a later version must not arrive in an older
	// frame: accepting it would let a peer downgrade the header while
	// using the new semantics.
	if (*version < spec->minVersion)
		return i2p::unexpected (ProtocolError { ErrorCode::UnsupportedVersion, "type requires a newer version" });
	if (*length > spec->maxPayload)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "payload too large for its type" });
	if (*length > MAX_MESSAGE_SIZE - HEADER_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "payload too large" });
	// Version 8 raised the private-input ceilings. A v6/v7 header may
	// not carry a selector or reply above the original bounds.
	if (*version < 8)
	{
		if (*type == static_cast<uint16_t> (MessageType::ReadPrivateInput)
			&& *length > PRIVATE_INPUT_V6_MAX_REQUEST_SIZE)
			return i2p::unexpected (
				ProtocolError { ErrorCode::UnsupportedVersion, "private input selector requires a newer version" });
		if (*type == static_cast<uint16_t> (MessageType::PrivateInputReply)
			&& *length > PRIVATE_INPUT_V6_MAX_REPLY_SIZE)
			return i2p::unexpected (
				ProtocolError { ErrorCode::UnsupportedVersion, "private input reply requires a newer version" });
	}
	// One SOCK_SEQPACKET record is one frame. A short/long frame is a
	// framing error, not a size limit violation.
	if (*length != frame.size () - HEADER_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::Malformed, "length mismatch" });
	return Message { static_cast<MessageType> (*type), *request, std::string (frame.substr (HEADER_SIZE, *length)) };
}

/*
 * Log-record payload: `u8 level | u64 timestamp (Unix seconds) | text`.
 * The text is bounded and truncated by `WriteString`, so an encoder can
 * never produce a record above the registry ceiling; the level is a
 * transport value that the worker validates, not a translated label.
 */
inline std::string EncodeLogRecord (uint8_t level, int64_t timestamp, std::string_view text)
{
	PayloadWriter writer;
	writer.WriteU8 (level);
	writer.WriteU64BE (static_cast<uint64_t> (timestamp));
	writer.WriteString (text);
	return writer.Data ();
}

/// Decode one log record. Trailing bytes are a framing fault, so a
/// decoder never silently drops part of a record.
inline i2p::expected<std::tuple<uint8_t, int64_t, std::string>, ProtocolError> DecodeLogRecord (
	std::string_view payload)
{
	PayloadReader reader (payload);
	auto level = reader.ReadU8 ();
	if (!level) return i2p::unexpected (level.error ());
	auto timestamp = reader.ReadU64BE ();
	if (!timestamp) return i2p::unexpected (timestamp.error ());
	auto text = reader.ReadString ();
	if (!text) return i2p::unexpected (text.error ());
	if (!reader.Done ()) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "trailing log data" });
	return std::tuple { *level, static_cast<int64_t> (*timestamp), std::string (*text) };
}

inline i2p::expected<std::string, ProtocolError> EncodeLogConfig (
	bool useSyslog, std::string_view path, std::string_view tag)
{
	PayloadWriter writer;
	writer.WriteU8 (useSyslog ? 1 : 0);
	if (!writer.WritePath (path))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "log path too large or NUL" });
	if (tag.find ('\0') != std::string_view::npos || !writer.WriteStringBounded (tag, MAX_TEXT_SIZE))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "log tag too large or NUL" });
	return writer.Data ();
}

inline i2p::expected<std::tuple<bool, std::string, std::string>, ProtocolError> DecodeLogConfig (
	std::string_view payload)
{
	PayloadReader reader (payload);
	auto syslog = reader.ReadU8 ();
	if (!syslog) return i2p::unexpected (syslog.error ());
	auto path = reader.ReadString ();
	if (!path) return i2p::unexpected (path.error ());
	auto tag = reader.ReadString ();
	if (!tag) return i2p::unexpected (tag.error ());
	if (!reader.Done () || *syslog > 1)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid log config" });
	// These become null-terminated path/ident arguments. An embedded NUL
	// would make the worker act on a different path than the parent meant.
	if (path->size () > MAX_PATH_SIZE || tag->find ('\0') != std::string_view::npos
		|| path->find ('\0') != std::string_view::npos)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid log path/tag" });
	return std::tuple { *syslog != 0, std::string (*path), std::string (*tag) };
}
/*
 * Typed error payload: `u16 offending type | u8 ErrorCode | bounded
 * detail`. Supply only nonsecret detail. The encoder bounds the size
 * but cannot redact credentials. Match both request id and operation
 * before accepting a refusal. The frame never carries a descriptor.
 */
inline std::string EncodeError (MessageType offendingType, ErrorCode code, std::string_view detail)
{
	PayloadWriter writer;
	writer.WriteU16 (static_cast<uint16_t> (offendingType));
	writer.WriteU8 (static_cast<uint8_t> (code));
	writer.WriteStringBounded (detail.substr (0, MAX_ERROR_DETAIL), MAX_ERROR_DETAIL);
	return writer.Data ();
}

/// Decode a typed error. An unknown offending type, an unknown code, a
/// detail above the bound or trailing bytes are rejected, because a
/// receiver must not act on a refusal it cannot attribute or classify.
inline i2p::expected<std::tuple<MessageType, ErrorCode, std::string>, ProtocolError> DecodeError (
	std::string_view payload)
{
	if (payload.size () < 3) return i2p::unexpected (ProtocolError { ErrorCode::Malformed, "short error payload" });
	PayloadReader reader (payload);
	auto type = reader.ReadU16 ();
	if (!type) return i2p::unexpected (type.error ());
	auto code = reader.ReadU8 ();
	if (!code) return i2p::unexpected (code.error ());
	auto detail = reader.ReadString ();
	if (!detail) return i2p::unexpected (detail.error ());
	if (!reader.Done () || !IsKnownMessageType (*type) || !IsKnownErrorCode (*code)
		|| detail->size () > MAX_ERROR_DETAIL)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid error payload" });
	return std::tuple { static_cast<MessageType> (*type), static_cast<ErrorCode> (*code), std::string (*detail) };
}

/// Match a descriptor-free refusal to one pending request. Never
/// expose worker-provided detail as an application diagnostic.
[[nodiscard]] inline bool IsCorrelatedError (const Message & reply, MessageType operation, uint32_t requestId)
{
	if (!requestId || reply.requestId != requestId || reply.type != MessageType::Error) return false;
	const auto decoded = DecodeError (reply.payload);
	return decoded && std::get<0> (*decoded) == operation && std::get<1> (*decoded) != ErrorCode::None;
}

/*
 * Wire status of one data-storage operation. A correlated `Busy` reply
 * is a bounded worker refusal and leaves the channel usable. Client
 * LastStatus also uses Busy for local admission or transport failure;
 * it alone does not establish channel health or write completion.
 */
enum class DataStorageStatus : uint8_t
{
	Ok = 0,
	Rejected = 1,
	Busy = 2
};

inline bool IsKnownDataStorageStatus (uint8_t status)
{
	return status <= static_cast<uint8_t> (DataStorageStatus::Busy);
}

struct DataStorageRequestFrame
{
	uint8_t kind = 0;
	std::string name;
	std::string payload;
};

inline i2p::expected<std::string, ProtocolError> EncodeConfigureDataStorage (
	std::string_view path, uint64_t device, uint64_t inode, uint32_t generation)
{
	if (generation == 0) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "zero data storage generation" });
	if (path.empty () || path.front () != '/')
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "data storage root must be absolute" });
	PayloadWriter writer;
	if (!writer.WritePath (path))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "data storage root too large or NUL" });
	writer.WriteU64BE (device);
	writer.WriteU64BE (inode);
	writer.WriteU32 (generation);
	return writer.Data ();
}

inline i2p::expected<std::tuple<std::string, uint64_t, uint64_t, uint32_t>, ProtocolError> DecodeConfigureDataStorage (
	std::string_view payload)
{
	PayloadReader reader (payload);
	auto path = reader.ReadString ();
	if (!path) return i2p::unexpected (path.error ());
	auto device = reader.ReadU64BE ();
	if (!device) return i2p::unexpected (device.error ());
	auto inode = reader.ReadU64BE ();
	if (!inode) return i2p::unexpected (inode.error ());
	auto generation = reader.ReadU32 ();
	if (!generation) return i2p::unexpected (generation.error ());
	if (!reader.Done () || path->empty () || path->front () != '/' || path->size () > MAX_PATH_SIZE
		|| path->find ('\0') != std::string_view::npos || *generation == 0)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage configuration" });
	return std::tuple { std::string (*path), *device, *inode, *generation };
}

/*
 * Encode one artifact operation. Structural bounds only: the canonical
 * name/kind semantics belong to the data-storage layer so the framing
 * codec stays independent of the libi2p artifact enum.
 */
inline i2p::expected<std::string, ProtocolError> EncodeDataStorageRequest (
	uint8_t kind, std::string_view name, std::span<const uint8_t> payload)
{
	if (kind == 0) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "zero artifact kind" });
	if (name.empty () || name.size () > MAX_ARTIFACT_NAME_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "artifact name length" });
	if (name.find ('\0') != std::string_view::npos)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "artifact name NUL" });
	if (payload.size () > MAX_ARTIFACT_PAYLOAD_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "artifact payload too large" });
	PayloadWriter writer;
	writer.WriteU8 (kind);
	writer.WriteU8 (static_cast<uint8_t> (name.size ()));
	writer.WriteRaw (name);
	writer.WriteU32 (static_cast<uint32_t> (payload.size ()));
	writer.WriteBytes (payload);
	return std::move (writer).TakeData ();
}

inline i2p::expected<DataStorageRequestFrame, ProtocolError> DecodeDataStorageRequest (std::string_view payload)
{
	PayloadReader reader (payload);
	auto kind = reader.ReadU8 ();
	if (!kind) return i2p::unexpected (kind.error ());
	auto nameLength = reader.ReadU8 ();
	if (!nameLength) return i2p::unexpected (nameLength.error ());
	if (*kind == 0) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "zero artifact kind" });
	if (*nameLength == 0 || *nameLength > MAX_ARTIFACT_NAME_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "artifact name length" });
	auto name = reader.ReadRaw (*nameLength);
	if (!name) return i2p::unexpected (name.error ());
	if (name->find ('\0') != std::string_view::npos)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "artifact name NUL" });
	auto payloadLength = reader.ReadU32 ();
	if (!payloadLength) return i2p::unexpected (payloadLength.error ());
	if (*payloadLength > MAX_ARTIFACT_PAYLOAD_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "artifact payload too large" });
	// Exact-length: the declared payload must be the whole remainder, so a
	// truncated or trailing-byte request is a framing error, not a short
	// write.
	if (reader.Remaining () != *payloadLength)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "artifact length mismatch" });
	auto bytes = reader.ReadRaw (*payloadLength);
	if (!bytes) return i2p::unexpected (bytes.error ());
	if (!reader.Done ()) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "trailing artifact data" });
	return DataStorageRequestFrame { *kind, std::string (*name), std::string (*bytes) };
}

struct ReadPrivateInputRequestFrame
{
	uint32_t generation = 0;
	uint32_t offset = 0;
	uint8_t kind = 0;
	std::string name;
};

/*
 * Registered private-input read: u32 generation | u32 offset | u8
 * class | u32 name length | selector bytes. Selectors are bounded by
 * MAX_PRIVATE_INPUT_SELECTOR_SIZE; empty names and embedded NULs are
 * rejected before any worker lookup.
 */
inline i2p::expected<std::string, ProtocolError> EncodeReadPrivateInput (
	uint32_t generation, uint32_t offset, uint8_t kind, std::string_view name)
{
	if (!generation || !kind)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input request" });
	if (name.empty () || name.size () > MAX_PRIVATE_INPUT_SELECTOR_SIZE || name.find ('\0') != std::string_view::npos)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input selector" });
	PayloadWriter writer;
	writer.WriteU32 (generation);
	writer.WriteU32 (offset);
	writer.WriteU8 (kind);
	if (!writer.WriteStringBounded (name, MAX_PRIVATE_INPUT_SELECTOR_SIZE))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input selector" });
	if (writer.Data ().size () > MAX_PRIVATE_INPUT_REQUEST_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "private input request too large" });
	return writer.Data ();
}

inline i2p::expected<ReadPrivateInputRequestFrame, ProtocolError> DecodeReadPrivateInput (std::string_view payload)
{
	if (payload.size () < 13 || payload.size () > MAX_PRIVATE_INPUT_REQUEST_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input request length" });
	PayloadReader reader (payload);
	auto generation = reader.ReadU32 ();
	auto offset = reader.ReadU32 ();
	auto kind = reader.ReadU8 ();
	auto nameLength = reader.ReadU32 ();
	if (!generation || !offset || !kind || !nameLength || !*generation || !*kind)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input request" });
	if (*nameLength == 0 || *nameLength > MAX_PRIVATE_INPUT_SELECTOR_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input selector length" });
	if (reader.Remaining () != *nameLength)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "private input selector length mismatch" });
	auto name = reader.ReadRaw (*nameLength);
	if (!name || !reader.Done () || name->find ('\0') != std::string_view::npos)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid private input selector" });
	return ReadPrivateInputRequestFrame { *generation, *offset, *kind, std::string (*name) };
}

/// Fixed six-byte reply: `u8 status | u8 kind | u32 generation`. The
/// generation is echoed from the configure request so a client can
/// fence a reply that belongs to a replaced worker; the decoder rejects
/// generation 0, so the encoder must never be called with an unset
/// generation.
inline std::string EncodeDataStorageReply (uint8_t status, uint8_t kind, uint32_t generation)
{
	PayloadWriter writer;
	writer.WriteU8 (status);
	writer.WriteU8 (kind);
	writer.WriteU32 (generation);
	return writer.Data ();
}

/// One synchronous storage worker owns this sequence for the
/// lifetime of its configured channel. Cancellation can suppress
/// one pending operation and never rolls back an admitted operation.
class StorageRequestSequence final
{
public:
	enum class Result
	{
		Admitted,
		Cancelled,
		Stale
	};

	/// Start after the acknowledged configuration request.
	explicit constexpr StorageRequestSequence (uint32_t configured) noexcept
		: m_Last (configured)
	{
	}

	/// Retain only the first live cancellation; later advice cannot
	/// displace a pending cancellation or cancel a second future ID.
	constexpr void Cancel (uint32_t id) noexcept
	{
		if (id > m_Last && !m_Cancelled) m_Cancelled = id;
	}

	/// Consume a fresh ID even when cancellation prevents execution.
	[[nodiscard]] constexpr Result Admit (uint32_t id) noexcept
	{
		if (id <= m_Last) return Result::Stale;
		m_Last = id;
		const bool cancelled = m_Cancelled == id;
		if (m_Cancelled <= id) m_Cancelled = 0;
		return cancelled ? Result::Cancelled : Result::Admitted;
	}

private:
	uint32_t m_Last;
	uint32_t m_Cancelled = 0;
};

inline std::string EncodeCancel (uint32_t requestId)
{
	PayloadWriter writer;
	writer.WriteU32 (requestId);
	return writer.Data ();
}

inline i2p::expected<uint32_t, ProtocolError> DecodeCancel (std::string_view payload)
{
	if (payload.size () != 4) return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid cancel length" });
	PayloadReader reader (payload);
	auto requestId = reader.ReadU32 ();
	if (!requestId) return i2p::unexpected (requestId.error ());
	if (*requestId == 0 || !reader.Done ())
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid cancel request id" });
	return *requestId;
}

enum class RouterStorageReadStatus : uint8_t
{
	Ok = 0,
	Missing = 1,
	Rejected = 2
};

inline bool IsKnownRouterStorageReadStatus (uint8_t status)
{
	return status <= static_cast<uint8_t> (RouterStorageReadStatus::Rejected);
}

struct RouterStorageReadRequestFrame
{
	uint32_t generation = 0;
	uint8_t file = 0;
	uint32_t limit = 0;
};

struct RouterStorageReadReplyFrame
{
	RouterStorageReadStatus status = RouterStorageReadStatus::Rejected;
	uint8_t file = 0;
	uint32_t generation = 0;
	uint32_t length = 0;
	std::string_view data;
};

/*
 * Fixed-file read request: `u32 generation | u8 file id | u32 limit`.
 * A zero limit queries only the complete file length; a nonzero limit
 * requests 1..limit data bytes and never exceeds the fixed file cap.
 * The reply echoes generation and file id so a replaced worker or an
 * unrelated response cannot satisfy an in-flight read.
 */
inline i2p::expected<std::string, ProtocolError> EncodeRouterStorageReadRequest (
	uint32_t generation, uint8_t file, uint32_t limit)
{
	if (!generation || !file || file > MAX_ROUTER_STORAGE_FILE_ID)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read request" });
	if (limit > MAX_ROUTER_STORAGE_FILE_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "router storage read limit too large" });
	PayloadWriter writer;
	writer.WriteU32 (generation);
	writer.WriteU8 (file);
	writer.WriteU32 (limit);
	return writer.Data ();
}

inline i2p::expected<RouterStorageReadRequestFrame, ProtocolError> DecodeRouterStorageReadRequest (
	std::string_view payload)
{
	if (payload.size () != 9)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read request length" });
	PayloadReader reader (payload);
	auto generation = reader.ReadU32 ();
	auto file = reader.ReadU8 ();
	auto limit = reader.ReadU32 ();
	if (!generation || !file || !limit || !reader.Done () || !*generation || !*file
		|| *file > MAX_ROUTER_STORAGE_FILE_ID)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read request" });
	if (*limit > MAX_ROUTER_STORAGE_FILE_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "router storage read limit too large" });
	return RouterStorageReadRequestFrame { *generation, *file, *limit };
}

/*
 * Fixed-file read reply: `u8 status | u8 file id | u32 generation |
 * u32 length | u32 dataLength | data`. `length` is the complete file
 * size (zero for missing or rejected), while `dataLength` is zero for a
 * length-only query and equals `length` for a full read. The decoder
 * borrows its data view from the payload; keep the payload alive while
 * inspecting it.
 */
inline i2p::expected<std::string, ProtocolError> EncodeRouterStorageReadReply (
	RouterStorageReadStatus status, uint8_t file, uint32_t generation, uint32_t length, std::span<const uint8_t> data)
{
	const bool ok = status == RouterStorageReadStatus::Ok;
	if (!IsKnownRouterStorageReadStatus (static_cast<uint8_t> (status)) || !file || file > MAX_ROUTER_STORAGE_FILE_ID
		|| !generation)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply" });
	if (!ok && (length || !data.empty ()))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "non-ok router read reply carries data" });
	if (ok && (!length || length > MAX_ROUTER_STORAGE_FILE_SIZE))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read length" });
	if (data.size () > MAX_ROUTER_STORAGE_FILE_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "router storage read data too large" });
	if (!data.empty () && (!ok || data.size () != length))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "router storage read data length mismatch" });
	PayloadWriter writer;
	writer.WriteU8 (static_cast<uint8_t> (status));
	writer.WriteU8 (file);
	writer.WriteU32 (generation);
	writer.WriteU32 (length);
	writer.WriteU32 (static_cast<uint32_t> (data.size ()));
	writer.WriteBytes (data);
	return writer.Data ();
}

inline i2p::expected<RouterStorageReadReplyFrame, ProtocolError> DecodeRouterStorageReadReply (std::string_view payload)
{
	if (payload.size () < 14)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply length" });
	PayloadReader reader (payload);
	auto status = reader.ReadU8 ();
	auto file = reader.ReadU8 ();
	auto generation = reader.ReadU32 ();
	auto length = reader.ReadU32 ();
	auto dataLength = reader.ReadU32 ();
	if (!status || !file || !generation || !length || !dataLength)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply" });
	if (!IsKnownRouterStorageReadStatus (*status) || !*file || *file > MAX_ROUTER_STORAGE_FILE_ID || !*generation)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply" });
	if (*length > MAX_ROUTER_STORAGE_FILE_SIZE || *dataLength > MAX_ROUTER_STORAGE_FILE_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "router storage read reply too large" });
	const bool ok = static_cast<RouterStorageReadStatus> (*status) == RouterStorageReadStatus::Ok;
	if (!ok && (*length || *dataLength))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "non-ok router read reply carries data" });
	if (ok && (!*length || (*dataLength && *dataLength != *length)))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply length" });
	if (reader.Remaining () != *dataLength)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "router storage read reply length mismatch" });
	auto data = reader.ReadRaw (*dataLength);
	if (!data || !reader.Done ())
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid router storage read reply data" });
	return RouterStorageReadReplyFrame { static_cast<RouterStorageReadStatus> (*status), *file, *generation, *length,
		*data };
}

inline i2p::expected<std::tuple<uint8_t, uint8_t, uint32_t>, ProtocolError> DecodeDataStorageReply (
	std::string_view payload)
{
	if (payload.size () != 6)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage reply length" });
	PayloadReader reader (payload);
	auto status = reader.ReadU8 ();
	if (!status) return i2p::unexpected (status.error ());
	auto kind = reader.ReadU8 ();
	if (!kind) return i2p::unexpected (kind.error ());
	auto generation = reader.ReadU32 ();
	if (!generation) return i2p::unexpected (generation.error ());
	if (!reader.Done () || !IsKnownDataStorageStatus (*status) || *generation == 0)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage reply" });
	return std::tuple { *status, *kind, *generation };
}

struct DataStorageListRequestFrame
{
	uint32_t generation = 0;
	uint8_t kind = 0;
};

struct DataStorageListReplyFrame
{
	DataStorageStatus status = DataStorageStatus::Rejected;
	uint8_t kind = 0;
	uint32_t generation = 0;
	bool truncated = false;
	std::vector<uint64_t> epochs;
};

/*
 * Data-storage report list request: u32 generation | u8 kind. Only
 * the SybilReport kind (16, synchronized with StorageArtifact) is
 * accepted in v8. The reply echoes the worker generation so a client
 * can fence a stale worker and reject an uncorrelated list.
 */
inline i2p::expected<std::string, ProtocolError> EncodeDataStorageListRequest (uint32_t generation, uint8_t kind)
{
	if (!generation || kind != DATA_STORAGE_LIST_KIND_SYBIL_REPORT)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list request" });
	PayloadWriter writer;
	writer.WriteU32 (generation);
	writer.WriteU8 (kind);
	return writer.Data ();
}

inline i2p::expected<DataStorageListRequestFrame, ProtocolError> DecodeDataStorageListRequest (std::string_view payload)
{
	if (payload.size () != DATA_STORAGE_LIST_REQUEST_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list request length" });
	PayloadReader reader (payload);
	auto generation = reader.ReadU32 ();
	auto kind = reader.ReadU8 ();
	if (!generation || !kind || !reader.Done () || *generation == 0 || *kind != DATA_STORAGE_LIST_KIND_SYBIL_REPORT)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list request" });
	return DataStorageListRequestFrame { *generation, *kind };
}

/*
 * Reply: u8 status | u8 kind | u32 generation | u16 count |
 * u8 truncated | u8 reserved (0) | count u64 epochs. Epochs are
 * newest-first and strictly descending; non-Ok replies carry no
 * epochs and truncated is false. The exact payload length follows
 * from count.
 */
inline i2p::expected<std::string, ProtocolError> EncodeDataStorageListReply (
	DataStorageStatus status, uint8_t kind, uint32_t generation, std::span<const uint64_t> epochs, bool truncated)
{
	if (!IsKnownDataStorageStatus (static_cast<uint8_t> (status)) || !generation
		|| kind != DATA_STORAGE_LIST_KIND_SYBIL_REPORT)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list reply" });
	if (epochs.size () > MAX_DATA_STORAGE_LIST_ENTRIES)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "data storage list too large" });
	if (status != DataStorageStatus::Ok && (!epochs.empty () || truncated))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "non-ok list reply carries results" });
	for (size_t i = 1; i < epochs.size (); ++i)
		if (epochs[i] >= epochs[i - 1])
			return i2p::unexpected (ProtocolError { ErrorCode::BadField, "list epochs must be strictly descending" });
	PayloadWriter writer;
	writer.WriteU8 (static_cast<uint8_t> (status));
	writer.WriteU8 (kind);
	writer.WriteU32 (generation);
	writer.WriteU16 (static_cast<uint16_t> (epochs.size ()));
	writer.WriteU8 (truncated ? 1 : 0);
	writer.WriteU8 (0);
	for (const uint64_t epoch : epochs) writer.WriteU64BE (epoch);
	if (writer.Data ().size () > MAX_DATA_STORAGE_LIST_REPLY_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "data storage list reply too large" });
	return writer.Data ();
}

inline i2p::expected<DataStorageListReplyFrame, ProtocolError> DecodeDataStorageListReply (std::string_view payload)
{
	if (payload.size () < DATA_STORAGE_LIST_REPLY_HEADER_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list reply length" });
	if (payload.size () > MAX_DATA_STORAGE_LIST_REPLY_SIZE)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "data storage list reply too large" });
	PayloadReader reader (payload);
	auto status = reader.ReadU8 ();
	auto kind = reader.ReadU8 ();
	auto generation = reader.ReadU32 ();
	auto count = reader.ReadU16 ();
	auto truncated = reader.ReadU8 ();
	auto reserved = reader.ReadU8 ();
	if (!status || !kind || !generation || !count || !truncated || !reserved || !IsKnownDataStorageStatus (*status)
		|| *kind != DATA_STORAGE_LIST_KIND_SYBIL_REPORT || *generation == 0 || *truncated > 1 || *reserved != 0)
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "invalid data storage list reply" });
	if (*count > MAX_DATA_STORAGE_LIST_ENTRIES)
		return i2p::unexpected (ProtocolError { ErrorCode::TooLarge, "data storage list too large" });
	if (reader.Remaining () != static_cast<size_t> (*count) * sizeof (uint64_t))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "data storage list length mismatch" });
	DataStorageListReplyFrame frame;
	frame.status = static_cast<DataStorageStatus> (*status);
	frame.kind = *kind;
	frame.generation = *generation;
	frame.truncated = *truncated != 0;
	frame.epochs.reserve (*count);
	uint64_t previous = 0;
	bool havePrevious = false;
	for (uint16_t i = 0; i < *count; ++i)
	{
		auto epoch = reader.ReadU64BE ();
		if (!epoch) return i2p::unexpected (epoch.error ());
		if (havePrevious && *epoch >= previous)
			return i2p::unexpected (ProtocolError { ErrorCode::BadField, "list epochs must be strictly descending" });
		previous = *epoch;
		havePrevious = true;
		frame.epochs.push_back (*epoch);
	}
	if (!reader.Done ())
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "trailing data storage list data" });
	if (frame.status != DataStorageStatus::Ok && (!frame.epochs.empty () || frame.truncated))
		return i2p::unexpected (ProtocolError { ErrorCode::BadField, "non-ok list reply carries results" });
	return frame;
}

}

#endif
