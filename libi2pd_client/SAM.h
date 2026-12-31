/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SAM.
 *
 * Declares the SAM protocol constants, session and master/subsession
 * objects, the socket state machine, the bounded control-input framer
 * and the bridge owning the TCP acceptor and UDP endpoint. The header
 * also holds the pure grammar helpers: parameter parsing (duplicate
 * keys, bare boolean tokens), HELLO VERSION negotiation,
 * LISTEN_PORT/LISTEN_PROTOCOL resolution and the per-style effective
 * receive protocol.
 *
 */

#ifndef SAM_H__
#define SAM_H__

#include <inttypes.h>
#include <charconv>
#include <chrono>
#include <concepts>
#include <string>
#include <string_view>
#include <map>
#include <list>
#include <deque>
#include <set>
#include <vector>
#include <utility>
#include <atomic>
#include <functional>
#include <thread>
#include <mutex>
#include <optional>
#include <memory>
#include <algorithm>
#include <boost/asio.hpp>
#include "util.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Streaming.h"
#include "Blinding.h"
#include "Destination.h" // PROTOCOL_TYPE_* for the SAM 3.3 style listen protocol
#include "Datagram.h"
#include "Expected.h"
#include "LocalClientAuth.h"
#include "LocalClientTLS.h"

namespace i2p
{
namespace client
{
	// Command/frame buffer must hold the largest SAM payload (32 KiB) plus
	// a base64 destination and command line. The old 8 KiB buffer caused a
	// zero-length read loop for valid RAW/DATAGRAM SEND frames.
	const size_t SAM_SOCKET_BUFFER_SIZE = 49152;
	const size_t SAM_STREAM_BUFFER_SIZE = 65536;
	const size_t SAM_STREAM_MAX_SEND_BUFFER_SIZE = 65536;
	// Bound per-send overhead even when each TCP read returns one byte.
	const size_t SAM_STREAM_MAX_PENDING_SENDS = 128;
	// One spare byte lets an ACCEPT at the control buffer limit
	// distinguish an immediate EOF from more application data.
	const size_t SAM_PENDING_ACCEPT_CAPACITY = SAM_SOCKET_BUFFER_SIZE + 1;
	static_assert (SAM_PENDING_ACCEPT_CAPACITY <= SAM_STREAM_MAX_SEND_BUFFER_SIZE);
	const int SAM_SOCKET_CONNECTION_MAX_IDLE = 3600; // in seconds
	const int SAM_SESSION_READINESS_CHECK_INTERVAL = 3; // in seconds
	const int SAM_SESSION_CLEANUP_CHECK_INTERVAL = 5; // in seconds
	const size_t SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE = 50;
	// Bound on concurrent TCP control connections. A SAM client needs one
	// control connection per session, accept and forward socket; the cap
	// is admission-only and further connections are closed immediately.
	const size_t SAM_MAX_CONTROL_CONNECTIONS = 64;
	// A persistent FORWARD listener can hand off many streams without
	// opening more control sockets. Bound pending local connects too.
	inline constexpr size_t SAM_MAX_PENDING_FORWARDS = 64;
	// Each queued receive owns at most MAX_DATAGRAM_SIZE bytes (the
	// 61 KiB direct datagram ceiling). The fixed post count bounds the
	// per-socket receive queue; UDP forwarding also needs room for the
	// SAM sender header.
	inline constexpr size_t SAM_MAX_DATAGRAM_POSTS = 64;
	inline constexpr size_t SAM_MAX_UDP_SENDS = 128;
	inline constexpr size_t SAM_MAX_UDP_BYTES = 1024 * 1024;
	// Control-connection deadlines. SAMHandlerFactory closes a connection
	// that stays silent before HELLO (HELLO_TIMEOUT 60 s) and then
	// disables the socket timeout. Idle sessions stay open unless the
	// operator enables active probes and a matching PONG is missing.
	// The second deadline only bounds a partially
	// received command line, so a slow or stalled sender cannot hold the
	// parser indefinitely.
	const int SAM_CONTROL_HELLO_TIMEOUT = 60; // in seconds
	const int SAM_CONTROL_PARTIAL_TIMEOUT = 180; // in seconds

	const char SAM_HANDSHAKE[] = "HELLO VERSION";
	const char SAM_HANDSHAKE_REPLY[] = "HELLO REPLY RESULT=OK VERSION=%s\n";
	constexpr std::string_view SAM_HANDSHAKE_NOVERSION { "HELLO REPLY RESULT=NOVERSION\n" };
	const char SAM_HANDSHAKE_I2P_ERROR[] = "HELLO REPLY RESULT=I2P_ERROR\n";
	// A malformed HELLO (missing fields or unparsable version numbers) is
	// answered before the connection is closed.
	const char SAM_HANDSHAKE_I2P_ERROR_MESSAGE[] = "HELLO REPLY RESULT=I2P_ERROR MESSAGE=\"%s\"\n";
	const char SAM_SESSION_CREATE[] = "SESSION CREATE";
	const char SAM_SESSION_CREATE_REPLY_OK[] = "SESSION STATUS RESULT=OK DESTINATION=%s\n";
	const char SAM_SUBSESSION_STATUS_OK[] = "SESSION STATUS RESULT=OK ID=\"%s\"\n";
	const char SAM_SUBSESSION_STATUS_ERROR[] = "SESSION STATUS RESULT=I2P_ERROR ID=\"%s\" MESSAGE=\"%s\"\n";
	constexpr std::string_view SAM_SESSION_CREATE_DUPLICATED_ID { "SESSION STATUS RESULT=DUPLICATED_ID\n" };
	constexpr std::string_view SAM_SESSION_CREATE_DUPLICATED_DEST { "SESSION STATUS RESULT=DUPLICATED_DEST\n" };
	constexpr std::string_view SAM_SESSION_CREATE_INVALID_ID { "SESSION STATUS RESULT=INVALID_ID\n" };
	constexpr std::string_view SAM_SESSION_STATUS_INVALID_KEY { "SESSION STATUS RESULT=INVALID_KEY\n" };
	const char SAM_SESSION_STATUS_I2P_ERROR[] = "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"%s\"\n";
	const char SAM_SESSION_ADD[] = "SESSION ADD";
	const char SAM_SESSION_REMOVE[] = "SESSION REMOVE";
	const char SAM_STREAM_CONNECT[] = "STREAM CONNECT";
	constexpr std::string_view SAM_STREAM_STATUS_OK { "STREAM STATUS RESULT=OK\n" };
	constexpr std::string_view SAM_STREAM_STATUS_INVALID_ID { "STREAM STATUS RESULT=INVALID_ID\n" };
	constexpr std::string_view SAM_STREAM_STATUS_INVALID_KEY { "STREAM STATUS RESULT=INVALID_KEY\n" };
	const char SAM_STREAM_STATUS_CANT_REACH_PEER[] = "STREAM STATUS RESULT=CANT_REACH_PEER MESSAGE=\"%s\"\n";
	const char SAM_STREAM_STATUS_I2P_ERROR[] = "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"%s\"\n";
	// SAM v3 distinguishes an expired connect from an unreachable peer.
	constexpr std::string_view SAM_STREAM_STATUS_TIMEOUT { "STREAM STATUS RESULT=TIMEOUT\n" };
	// Java acknowledges ACCEPT before the session detects a forwarder.
	// Emit both lines in one write so a failed ACCEPT never becomes a stream.
	constexpr std::string_view SAM_STREAM_STATUS_ALREADY_ACCEPTING {
		"STREAM STATUS RESULT=OK\nSTREAM STATUS RESULT=ALREADY_ACCEPTING "
		"MESSAGE=\"a forwarding server is already defined for this destination\"\n"
	};
	// Java SAMStreamSession rejects connect on a receive-only session with
	// SAMInvalidDirectionException, reported as INVALID_DIRECTION.
	constexpr std::string_view SAM_STREAM_STATUS_INVALID_DIRECTION { "STREAM STATUS RESULT=INVALID_DIRECTION\n" };
	// Closed token grammar for the domain echoed in an unknown-command
	// reply. Operands and control bytes are never echoed.
	constexpr size_t SAM_MAX_DOMAIN_TOKEN_LENGTH = 32;
	// Provisioning belongs to the operator. Even authenticated
	// applications cannot change the listener policy with AUTH.
	constexpr std::string_view SAM_AUTH_STATUS_I2P_ERROR {
		"AUTH STATUS RESULT=I2P_ERROR MESSAGE=\"AUTH is not supported\"\n"
	};
	const char SAM_STREAM_ACCEPT[] = "STREAM ACCEPT";
	const char SAM_STREAM_FORWARD[] = "STREAM FORWARD";
	const char SAM_DATAGRAM_SEND[] = "DATAGRAM SEND";
	const char SAM_RAW_SEND[] = "RAW SEND";
	const char SAM_DEST_GENERATE[] = "DEST GENERATE";
	const char SAM_DEST_REPLY[] = "DEST REPLY PUB=%s PRIV=%s\n";
	const char SAM_DEST_REPLY_I2P_ERROR[] = "DEST REPLY RESULT=I2P_ERROR\n";
	const char SAM_NAMING_LOOKUP[] = "NAMING LOOKUP";
	/// Build one complete SAM naming response. Only verified public
	/// properties belong here. Invalid names and oversize responses
	/// yield an error line without echoing any client operands.
	std::string MakeSAMNamingReply (
		std::string_view name, std::string_view base64, const i2p::util::Mapping * properties = nullptr);
	// SAM 3.2 adds the port fields. Do not advertise them when the
	// negotiated version is older
	// (SAMv1Handler.receiveDatagramBytes/receiveRawBytes).
	const char SAM_DATAGRAM_RECEIVED[] = "DATAGRAM RECEIVED DESTINATION=%s SIZE=%lu\n";
	const char SAM_DATAGRAM_RECEIVED_PORTS[] = "DATAGRAM RECEIVED DESTINATION=%s SIZE=%lu FROM_PORT=%u TO_PORT=%u\n";
	const char SAM_RAW_RECEIVED[] = "RAW RECEIVED SIZE=%lu\n";
	const char SAM_RAW_RECEIVED_PORTS[] = "RAW RECEIVED SIZE=%lu PROTOCOL=%u FROM_PORT=%u TO_PORT=%u\n";
	const char SAM_PARAM_MIN[] = "MIN";
	const char SAM_PARAM_MAX[] = "MAX";
	const char SAM_PARAM_STYLE[] = "STYLE";
	const char SAM_PARAM_DIRECTION[] = "DIRECTION";
	const char SAM_PARAM_ID[] = "ID";
	const char SAM_PARAM_SILENT[] = "SILENT";
	const char SAM_PARAM_DESTINATION[] = "DESTINATION";
	const char SAM_PARAM_NAME[] = "NAME";
	const char SAM_PARAM_SIGNATURE_TYPE[] = "SIGNATURE_TYPE";
	const char SAM_PARAM_CRYPTO_TYPE[] = "CRYPTO_TYPE";
	const char SAM_PARAM_SIZE[] = "SIZE";
	const char SAM_PARAM_HOST[] = "HOST";
	const char SAM_PARAM_LISTEN_PORT[] = "LISTEN_PORT";
	const char SAM_PARAM_LISTEN_PROTOCOL[] = "LISTEN_PROTOCOL";
	const char SAM_PARAM_PORT[] = "PORT";
	const char SAM_PARAM_FROM_PORT[] = "FROM_PORT";
	const char SAM_PARAM_TO_PORT[] = "TO_PORT";
	const char SAM_PARAM_PROTOCOL[] = "PROTOCOL";
	const char SAM_PARAM_HEADER[] = "HEADER";
	const char SAM_PARAM_SSL[] = "SSL";
	const char SAM_VALUE_TRANSIENT[] = "TRANSIENT";
	const char SAM_VALUE_TRUE[] = "true";
	const char SAM_VALUE_FALSE[] = "false";

	constexpr std::string_view SAM_VALUE_STREAM { "STREAM" };
	constexpr std::string_view SAM_VALUE_DATAGRAM { "DATAGRAM" };
	constexpr std::string_view SAM_VALUE_DATAGRAM2 { "DATAGRAM2" };
	constexpr std::string_view SAM_VALUE_DATAGRAM3 { "DATAGRAM3" };
	constexpr std::string_view SAM_VALUE_RAW { "RAW" };
	constexpr std::string_view SAM_VALUE_MASTER { "MASTER" };
	constexpr std::string_view SAM_VALUE_PRIMARY { "PRIMARY" };
	constexpr std::string_view SAM_VALUE_BOTH { "BOTH" };
	constexpr std::string_view SAM_VALUE_CREATE { "CREATE" };
	constexpr std::string_view SAM_VALUE_RECEIVE { "RECEIVE" };

	// SAM 3.3 LISTEN_PROTOCOL. A RAW subsession receives an exact I2CP
	// payload protocol; 0 is the catch-all and 6 is reserved for
	// streaming, which is not a raw payload protocol (SAMv3 PrimarySession
	// rejects it).
	constexpr uint8_t SAM_LISTEN_PROTOCOL_ANY = 0;
	constexpr uint8_t SAM_LISTEN_PROTOCOL_STREAMING = 6;

	constexpr std::string_view SAM_PING { "PING" };
	constexpr std::string_view SAM_PONG { "PONG\n" };
	// SAMv3Handler.handle(): HELP is answered and the session is kept
	// open.
	constexpr std::string_view SAM_HELP_REPLY { "HELP STATUS RESULT=OK MESSAGE=https://i2p.net/en/docs/api/samv3\n" };

	// Largest payload accepted by DATAGRAM SEND and RAW SEND, matching
	// SAMv1Handler.checkDatagramSize()/checkSize(). These SAM wire limits
	// stay unchanged and remain separate from the 61 KiB direct Datagram2/
	// Datagram3/I2PDatagramMaker ceiling in Datagram.h.
	constexpr size_t SAM_DATAGRAM_SEND_MAX_SIZE = 31744;
	constexpr size_t SAM_RAW_SEND_MAX_SIZE = 32768;
	// SAMv3DatagramServer reserves 1024 bytes above RAW and
	// limits the opening line separately for smaller payloads.
	constexpr size_t SAM_UDP_PACKET_LIMIT = SAM_RAW_SEND_MAX_SIZE + 1024;
	constexpr size_t SAM_UDP_HEADER_LIMIT = 2048; // including LF

	constexpr int MAKE_SAM_VERSION_NUMBER (int major, int minor)
	{
		return major * 10 + minor;
	}
	constexpr int MAX_SAM_VERSION_VALUE
		= 99999; // stop parsing digits above that, any such version is out of range anyway
	constexpr int MIN_SAM_VERSION = MAKE_SAM_VERSION_NUMBER (3, 0);
	constexpr int MAX_SAM_VERSION = MAKE_SAM_VERSION_NUMBER (3, 3);
	constexpr int SAM_VERSION_32 = MAKE_SAM_VERSION_NUMBER (3, 2); // SAM 3.2
	constexpr int SAM_VERSION_33 = MAKE_SAM_VERSION_NUMBER (3, 3); // SAM 3.3
	// SAMv3StreamSession.connect(): default I2PSocket connect timeout
	constexpr int SAM_STREAM_CONNECT_TIMEOUT = 60 * 1000; // milliseconds
	// Local forward HOST names resolve asynchronously before a command
	// commits. The deadline covers the complete resolver lifetime.
	constexpr int SAM_HOST_RESOLUTION_TIMEOUT = 60 * 1000; // milliseconds

	// One-word control commands accepted by SAMv3Handler.handle() before
	// the two-word SAM dispatch. Java's SAMUtils.parseParams() upper-cases
	// the COMMAND token, so the classification is ASCII case-insensitive.
	enum class SAMControlCommand
	{
		eSAMControlCommandNone, // a two-word SAM command
		eSAMControlCommandUnknown, // a single word that is not a control command
		eSAMControlCommandPing,
		eSAMControlCommandPong,
		eSAMControlCommandHelp,
		eSAMControlCommandAuth,
		eSAMControlCommandQuit,
		eSAMControlCommandStop,
		eSAMControlCommandExit
	};

	inline bool SAMCommandEquals (std::string_view word, std::string_view expected)
	{
		if (word.size () != expected.size ()) return false;
		for (size_t i = 0; i < word.size (); i++)
		{
			auto ch = word[i];
			auto expectedCh = expected[i];
			if (ch >= 'a' && ch <= 'z') ch = static_cast<char> (ch - 'a' + 'A');
			if (expectedCh >= 'a' && expectedCh <= 'z') expectedCh = static_cast<char> (expectedCh - 'a' + 'A');
			if (ch != expectedCh) return false;
		}
		return true;
	}

	inline std::string ToUpperSAMCommand (std::string_view word)
	{
		std::string upper (word);
		for (auto & ch : upper)
			if (ch >= 'a' && ch <= 'z') ch = static_cast<char> (ch - 'a' + 'A');
		return upper;
	}

	// Closed domain-token grammar for replies. A client-supplied domain is
	// echoed only when it is a bounded ASCII identifier; otherwise a fixed
	// placeholder is used so control bytes and operands never reach the
	// reply line.
	inline bool IsValidSAMDomainToken (std::string_view token)
	{
		if (token.empty () || token.size () > SAM_MAX_DOMAIN_TOKEN_LENGTH) return false;
		auto isAlpha = [] (char ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'); };
		if (!isAlpha (token.front ())) return false;
		for (char ch : token)
		{
			if (isAlpha (ch) || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') continue;
			return false;
		}
		return true;
	}

	inline std::string SAMReplyDomainToken (std::string_view word)
	{
		if (IsValidSAMDomainToken (word)) return ToUpperSAMCommand (word);
		return "SAM";
	}

	// SAMUtils.parseParams() treats these ASCII bytes as field separators
	// (space, backspace, form feed and tab) and ignores CR/LF inside a
	// command line.
	inline bool IsSAMFieldSeparator (char ch)
	{
		return ch == ' ' || ch == '\t' || ch == '\f' || ch == '\b';
	}

	// First two command words and the remaining parameter list. Leading
	// separators are ignored, repeated separators collapse between words,
	// and the parameter list starts after the second word's separator.
	struct SAMCommandTokens
	{
		std::string_view first;
		std::string_view second;
		std::string_view params;
	};

	inline SAMCommandTokens ParseSAMCommandTokens (std::string_view line)
	{
		SAMCommandTokens tokens;
		auto isIgnorable = [] (char ch) { return IsSAMFieldSeparator (ch) || ch == '\r' || ch == '\n'; };
		size_t pos = 0;
		while (pos < line.size () && isIgnorable (line[pos])) ++pos;
		const size_t firstStart = pos;
		while (pos < line.size () && !isIgnorable (line[pos])) ++pos;
		tokens.first = line.substr (firstStart, pos - firstStart);
		while (pos < line.size () && isIgnorable (line[pos])) ++pos;
		const size_t secondStart = pos;
		while (pos < line.size () && !isIgnorable (line[pos])) ++pos;
		tokens.second = line.substr (secondStart, pos - secondStart);
		if (!tokens.second.empty ())
		{
			while (pos < line.size () && isIgnorable (line[pos])) ++pos;
			tokens.params = line.substr (pos);
		}
		return tokens;
	}

	// Classifies the first token of a control line. `argument` receives
	// the remainder after the first separator; SAMv3Handler keeps the rest
	// of a PING/PONG line verbatim instead of parsing key=value fields.
	// AUTH is a one-word command whose argument may carry credentials, so
	// callers must not log it.
	inline SAMControlCommand ParseSAMControlCommand (std::string_view line, std::string_view & argument)
	{
		argument = { };
		size_t pos = 0;
		while (pos < line.size () && IsSAMFieldSeparator (line[pos])) ++pos;
		auto rest = line.substr (pos);
		size_t separator = 0;
		while (separator < rest.size () && !IsSAMFieldSeparator (rest[separator])) ++separator;
		auto word = rest.substr (0, separator);
		if (separator < rest.size ()) argument = rest.substr (separator + 1);
		if (SAMCommandEquals (word, "PING")) return SAMControlCommand::eSAMControlCommandPing;
		if (SAMCommandEquals (word, "PONG")) return SAMControlCommand::eSAMControlCommandPong;
		if (SAMCommandEquals (word, "HELP")) return SAMControlCommand::eSAMControlCommandHelp;
		if (SAMCommandEquals (word, "AUTH")) return SAMControlCommand::eSAMControlCommandAuth;
		if (SAMCommandEquals (word, "QUIT")) return SAMControlCommand::eSAMControlCommandQuit;
		if (SAMCommandEquals (word, "STOP")) return SAMControlCommand::eSAMControlCommandStop;
		if (SAMCommandEquals (word, "EXIT")) return SAMControlCommand::eSAMControlCommandExit;
		if (separator >= rest.size ()) return SAMControlCommand::eSAMControlCommandUnknown;
		return SAMControlCommand::eSAMControlCommandNone;
	}

	// Builds the reply line for a one-word control command. Returns an
	// empty string when no reply must be written (PONG, ordinary
	// commands). `word` is the token as received; replies use the
	// upper-case spelling that Java derives from parseParams().
	inline std::string MakeSAMControlReply (SAMControlCommand command, std::string_view word, std::string_view argument)
	{
		std::string reply;
		switch (command)
		{
		case SAMControlCommand::eSAMControlCommandPing:
			if (argument.empty ())
			{
				reply = SAM_PONG;
				break;
			}
			reply = "PONG ";
			reply.append (argument);
			reply.push_back ('\n');
			break;
		case SAMControlCommand::eSAMControlCommandHelp: reply = SAM_HELP_REPLY; break;
		case SAMControlCommand::eSAMControlCommandAuth: reply = SAM_AUTH_STATUS_I2P_ERROR; break;
		case SAMControlCommand::eSAMControlCommandQuit:
		case SAMControlCommand::eSAMControlCommandStop:
		case SAMControlCommand::eSAMControlCommandExit:
			reply = ToUpperSAMCommand (word);
			reply.append (" STATUS RESULT=OK MESSAGE=bye\n");
			break;
		case SAMControlCommand::eSAMControlCommandUnknown:
			reply = SAMReplyDomainToken (word);
			reply.append (" STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, "
						  "enter HELP for help\"\n");
			break;
		default: break;
		}
		return reply;
	}

	// Safe reply for an unmatched two-word command or a trailing-space
	// missing subcommand. Only a validated domain token is echoed and the
	// rest of the line (including secrets) is never copied.
	inline std::string MakeSAMUnknownCommandReply (std::string_view line)
	{
		auto isSeparator = [] (char ch) { return IsSAMFieldSeparator (ch) || ch == '\r' || ch == '\n'; };
		size_t pos = 0;
		while (pos < line.size () && isSeparator (line[pos])) ++pos;
		const size_t start = pos;
		while (pos < line.size () && !isSeparator (line[pos])) ++pos;
		auto domain = line.substr (start, pos - start);
		while (pos < line.size () && isSeparator (line[pos])) ++pos;
		const bool hasSubcommand = pos < line.size ();
		std::string reply = SAMReplyDomainToken (domain);
		if (!hasSubcommand)
			reply.append (" STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, "
						  "enter HELP for help\"\n");
		else
			reply.append (" STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
		return reply;
	}

	enum class SAMFrameStatus
	{
		eSAMFrameComplete,
		eSAMFrameNeedMore,
		eSAMFrameTooLong // the bounded control buffer cannot hold the frame
	};

	/// Offsets in the bounded control input: a newline-terminated command
	/// can be followed immediately by SIZE bytes for DATAGRAM/RAW SEND.
	/// The payload is not another command, even when it contains a
	/// newline.
	struct SAMFrame
	{
		size_t lineLength = 0; // command line including the '\n' terminator
		size_t frameLength = 0; // command line plus SEND payload
		size_t payloadLength = 0; // SEND payload (DATAGRAM SEND/RAW SEND only)
	};

	inline bool IsSAMSendCommand (std::string_view line)
	{
		auto tokens = ParseSAMCommandTokens (line);
		return (SAMCommandEquals (tokens.first, "DATAGRAM") || SAMCommandEquals (tokens.first, "RAW"))
			&& SAMCommandEquals (tokens.second, "SEND");
	}

	// Returns the value of a `NAME=value` field in a SAM parameter list.
	// Like Java's parseParams(), only whole fields match, quoted values
	// are returned without their outer quotes, and spaces/tabs/form feeds/
	// backspaces delimit fields. An empty value stays empty here so tests
	// and callers can distinguish it from an absent field; ParseSAMParams
	// maps both bare and empty fields to Java's "true".
	inline std::string_view FindSAMParam (std::string_view params, std::string_view name)
	{
		auto isSeparator = [] (char ch) { return IsSAMFieldSeparator (ch) || ch == '\r' || ch == '\n'; };
		size_t pos = 0;
		while (pos < params.size ())
		{
			while (pos < params.size () && isSeparator (params[pos])) ++pos;
			if (pos >= params.size ()) break;
			const size_t keyStart = pos;
			while (pos < params.size () && params[pos] != '=' && !isSeparator (params[pos])) ++pos;
			const bool hasValue = pos < params.size () && params[pos] == '=';
			auto key = params.substr (keyStart, pos - keyStart);
			if (hasValue) ++pos;
			std::string_view value;
			if (pos < params.size () && params[pos] == '"')
			{
				const size_t start = ++pos;
				bool escaped = false;
				while (pos < params.size ())
				{
					const char ch = params[pos];
					if (escaped)
					{
						escaped = false;
						++pos;
						continue;
					}
					if (ch == '\\')
					{
						escaped = true;
						++pos;
						continue;
					}
					if (ch == '"') break;
					++pos;
				}
				value = params.substr (start, pos - start);
				if (pos < params.size () && params[pos] == '"') ++pos;
				while (pos < params.size () && !isSeparator (params[pos])) ++pos;
			}
			else if (hasValue)
			{
				const size_t valueStart = pos;
				bool escaped = false;
				while (pos < params.size ())
				{
					const char ch = params[pos];
					if (escaped)
					{
						escaped = false;
						++pos;
						continue;
					}
					if (ch == '\\')
					{
						escaped = true;
						++pos;
						continue;
					}
					if (isSeparator (ch)) break;
					++pos;
				}
				value = params.substr (valueStart, pos - valueStart);
			}
			else
				value = { };
			if (hasValue && key.size () == name.size () && SAMCommandEquals (key, name)) return value;
			if (!hasValue && key.empty ()) break;
		}
		return { };
	}

	// SAM 3.2 port, protocol and SIZE fields must be complete decimal
	// numbers. Unlike Mapping::Get, this rejects trailing garbage instead
	// of silently truncating it.
	template <std::integral T> bool ParseSAMNumber (std::string_view s, T & value)
	{
		if (s.empty ()) return false;
		auto res = std::from_chars (s.data (), s.data () + s.size (), value);
		return res.ec == std::errc () && res.ptr == s.data () + s.size ();
	}

	// A parsed SAM parameter list. Java's SAMUtils.parseParams() throws
	// when the same key appears twice, which closes the control connection,
	// so duplicate and malformed conditions are reported to the command
	// handlers instead of silently keeping one value or guessing.
	struct SAMParams
	{
		i2p::util::Mapping values;
		bool duplicate = false;
		bool malformedQuote = false;
		bool malformed = false;
	};

	// SAM's own parameter names are matched case-insensitively (the local
	// compatibility extension), while I2CP and streaming option keys are
	// preserved byte-for-byte: the SAM specification forbids upper-casing
	// them because I2CP option names are case-sensitive. Values are never
	// case-folded.
	inline bool IsSAMCanonicalParameter (std::string_view key)
	{
		static constexpr std::string_view names[] = { "MIN", "MAX", "USER", "PASSWORD", "STYLE", "DIRECTION", "ID",
			"SILENT", "DESTINATION", "NAME", "SIGNATURE_TYPE", "CRYPTO_TYPE", "SIZE", "HOST", "LISTEN_PORT",
			"LISTEN_PROTOCOL", "PORT", "FROM_PORT", "TO_PORT", "PROTOCOL", "HEADER", "OPTIONS", "KEY", "SSL",
			"SEND_TAGS", "TAG_THRESHOLD", "EXPIRES", "SEND_LEASESET" };
		for (auto name : names)
			if (SAMCommandEquals (key, name)) return true;
		return false;
	}

	inline std::string CanonicalSAMParamKey (std::string_view key)
	{
		if (IsSAMCanonicalParameter (key)) return ToUpperSAMCommand (key);
		return std::string (key);
	}

	// Parses a SAM parameter list like SAMUtils.parseParams(): spaces,
	// tabs, form feeds and backspaces separate fields; CR and LF are
	// ignored; a backslash escapes the next byte inside or outside quotes;
	// quoted values preserve separators and `=`; and a bare or empty value
	// becomes "true" (SAMUtils.getBool semantics). A key seen twice, an
	// unterminated quote/escape, an empty key or text adjacent to a closing
	// quote marks the list invalid instead of accepting a partial value.
	inline SAMParams ParseSAMParams (std::string_view buf)
	{
		SAMParams result;
		std::string key, value;
		bool sawEquals = false;
		bool quoted = false;
		bool quoteStarted = false;
		bool quoteEnded = false;
		bool escaped = false;
		auto commit = [&] ()
		{
			if (!key.empty ())
			{
				if (!sawEquals)
				{
					if (!result.values.Insert (CanonicalSAMParamKey (key), SAM_VALUE_TRUE)) result.duplicate = true;
				}
				else
				{
					const auto stored = CanonicalSAMParamKey (key);
					if (!result.values.Insert (stored, value.empty () ? SAM_VALUE_TRUE : value))
						result.duplicate = true;
				}
			}
			key.clear ();
			value.clear ();
			sawEquals = false;
			quoted = false;
			quoteStarted = false;
			quoteEnded = false;
			escaped = false;
		};

		for (char ch : buf)
		{
			if (escaped)
			{
				(sawEquals ? value : key).push_back (ch);
				escaped = false;
				continue;
			}
			if (ch == '\\')
			{
				if (!quoted && quoteEnded)
				{
					result.malformed = true;
					result.malformedQuote = true;
					continue;
				}
				escaped = true;
				continue;
			}
			if (ch == '\r' || ch == '\n') continue;
			if (ch == '"')
			{
				if (!sawEquals)
				{
					result.malformed = true;
					result.malformedQuote = true;
					continue;
				}
				if (!quoted)
				{
					if (quoteStarted || !value.empty ())
					{
						result.malformed = true;
						result.malformedQuote = true;
					}
					else
					{
						quoted = true;
						quoteStarted = true;
					}
				}
				else
				{
					quoted = false;
					quoteEnded = true;
				}
				continue;
			}
			if (!quoted && IsSAMFieldSeparator (ch))
			{
				commit ();
				continue;
			}
			if (!quoted && sawEquals && quoteEnded)
			{
				result.malformed = true;
				result.malformedQuote = true;
				continue;
			}
			if (!quoted && !sawEquals && ch == '=')
			{
				if (key.empty ()) result.malformed = true;
				sawEquals = true;
				continue;
			}
			if (!sawEquals)
				key.push_back (ch);
			else
				value.push_back (ch);
		}
		if (escaped) result.malformed = true;
		if (quoted)
		{
			result.malformed = true;
			result.malformedQuote = true;
		}
		if (!escaped && !quoted)
		{
			if (sawEquals && key.empty ()) result.malformed = true;
			commit ();
		}
		return result;
	}

	// Java SAMUtils.getBool(): a present parameter is true when it carries
	// no value (`SILENT`) or the value is "true" (case-insensitive). An
	// explicit `SILENT=false` therefore stays false.
	inline bool SAMIsParamTrue (const i2p::util::Mapping & params, std::string_view name)
	{
		if (!params.Contains (name)) return false;
		auto value = params[name];
		return value.empty () || SAMCommandEquals (value, SAM_VALUE_TRUE);
	}

	// STREAM FORWARD boolean parameters use the same grammar as SILENT:
	// a bare token or "true" (case-insensitive) is true; "false" and any
	// other value stay false.
	inline bool ResolveSAMStreamForwardSSL (const i2p::util::Mapping & params)
	{
		return SAMIsParamTrue (params, SAM_PARAM_SSL);
	}

	// Local endpoint HOST names (STREAM FORWARD and UDP forward) use the
	// IP-literal fast path in the command handler and this bounded ASCII
	// hostname grammar otherwise. I2P destination names are never sent to
	// the system resolver, and the caller resolves the name asynchronously
	// with a deadline.
	inline bool IsValidSAMForwardHostname (std::string_view host)
	{
		if (host.empty () || host.size () > 253) return false;
		if (host.size () >= 4 && SAMCommandEquals (host.substr (host.size () - 4), ".i2p")) return false;
		if (host.size () >= 8 && SAMCommandEquals (host.substr (host.size () - 8), ".i2p.alt")) return false;
		const auto numericLabel = [] (std::string_view label)
		{
			const bool hex = label.size () > 2 && label[0] == '0' && (label[1] == 'x' || label[1] == 'X');
			for (std::size_t i = hex ? 2 : 0; i < label.size (); ++i)
			{
				const unsigned char c = label[i];
				const bool digit = c >= '0' && c <= '9';
				const bool hexDigit = digit || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
				if (hex ? !hexDigit : !digit) return false;
			}
			return true;
		};
		bool numericLike = true;
		std::size_t start = 0;
		for (;;)
		{
			const auto dot = host.find ('.', start);
			const auto end = dot == std::string_view::npos ? host.size () : dot;
			const auto length = end - start;
			if (!length || length > 63) return false;
			if (host[start] == '-' || host[end - 1] == '-') return false;
			if (!numericLabel (host.substr (start, length))) numericLike = false;
			for (std::size_t i = start; i < end; ++i)
			{
				const unsigned char c = host[i];
				if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
					return false;
			}
			if (dot == std::string_view::npos) return !numericLike;
			start = end + 1;
			if (start >= host.size ()) return false;
		}
	}

	// Case-insensitive lookup for SAM defaults that share names with I2CP
	// options (`crypto.tagsToSend`, `clientMessageTimeout`, ...) whose key
	// spelling is preserved in the destination option mapping.
	inline const std::string * FindSAMOption (const i2p::util::Mapping & params, std::string_view name)
	{
		const std::string * fallback = nullptr;
		for (const auto & [key, value] : params.GetOptions ())
		{
			if (key.size () == name.size () && std::equal (key.begin (), key.end (), name.begin ())) return &value;
			if (!fallback && SAMCommandEquals (key, name)) fallback = &value;
		}
		return fallback;
	}

	// SAM key files are exact PrivateKeyFile blocks (destination, private
	// key, signing private key, optional verified offline section and/or
	// bound b33 offline keys). Trailing garbage is refused instead of being
	// ignored by PrivateKeys::FromBase64().
	bool ParseSAMPrivateDestination (std::string_view encoded, i2p::data::PrivateKeys & keys);
	// Same exact-consumption rule for a public base64 Destination.
	bool ParseSAMDestinationIdentity (std::string_view encoded, i2p::data::IdentityEx & identity);
	// Resolves BlindingInfo client-auth material for a b33 destination.
	// Returns false only when the blinded address requires client auth and
	// no usable 32-byte secret is registered; never logs key material.
	bool ResolveSAMBlindedAuthSecret (const i2p::data::BlindedPublicKey & blinded, std::vector<uint8_t> & secret);
	// Resolve both the secret-bound blind key and the separate 32-byte
	// client-auth secret. Fails closed when the b33 requires a blinding
	// secret or client authentication that is not registered; never logs
	// secret material.
	bool ResolveSAMBlindedDestination (
		std::shared_ptr<const i2p::data::BlindedPublicKey> & blinded, std::vector<uint8_t> & secret);

	// SAM version components are compared numerically, component by
	// component, like Java's VersionComparator. Concatenating the digits
	// (the previous approach) mis-orders versions such as "3.2.1".
	// The dotted depth is not fixed, as in Java: a bound with more than
	// two components keeps every component for the comparison.
	inline bool ParseSAMVersionComponents (std::string_view ver, std::vector<uint64_t> & components)
	{
		components.clear ();
		if (ver.empty ()) return false;
		size_t pos = 0;
		while (pos <= ver.size ())
		{
			auto dot = ver.find ('.', pos);
			auto end = dot == std::string_view::npos ? ver.size () : dot;
			if (end == pos) return false;
			uint64_t value = 0;
			for (size_t i = pos; i < end; i++)
			{
				auto ch = ver[i];
				if (ch < '0' || ch > '9') return false;
				// No supported version has a component this large, and
				// checking before the multiply keeps a long digit run
				// from overflowing the accumulator.
				if (value > MAX_SAM_VERSION_VALUE) return false;
				value = value * 10 + (ch - '0');
			}
			components.push_back (value);
			if (dot == std::string_view::npos) break;
			pos = dot + 1;
		}
		return !components.empty ();
	}

	inline int CompareSAMVersion (int candidate, const std::vector<uint64_t> & other)
	{
		// Java's VersionComparator orders equal prefixes by length,
		// including when the next component is zero.
		const uint64_t parts[] = { static_cast<uint64_t> (candidate / 10), static_cast<uint64_t> (candidate % 10) };
		for (size_t i = 0; i < 2; i++)
		{
			if (i == other.size ()) return 1;
			if (parts[i] < other[i]) return -1;
			if (parts[i] > other[i]) return 1;
		}
		return other.size () > 2 ? -1 : 0;
	}

	inline int ChooseSAMVersion (
		bool hasMin, const std::vector<uint64_t> & minVer, bool hasMax, const std::vector<uint64_t> & maxVer)
	{
		static constexpr int candidates[] = { MAKE_SAM_VERSION_NUMBER (3, 3), MAKE_SAM_VERSION_NUMBER (3, 2),
			MAKE_SAM_VERSION_NUMBER (3, 1), MAKE_SAM_VERSION_NUMBER (3, 0) };
		for (auto candidate : candidates)
		{
			if (hasMin && CompareSAMVersion (candidate, minVer) < 0) continue;
			// SAMHandlerFactory compares 3.0 as "3" against MAX only.
			const bool bareMax3 = candidate == MAKE_SAM_VERSION_NUMBER (3, 0)
				&& maxVer.size () == 1 && maxVer.front () == 3;
			if (hasMax && !bareMax3 && CompareSAMVersion (candidate, maxVer) > 0) continue;
			return candidate;
		}
		return -1;
	}

	enum class SAMHandshakeResult
	{
		eSAMHandshakeOk,
		// Malformed HELLO: HELLO REPLY RESULT=I2P_ERROR MESSAGE=... then
		// close.
		eSAMHandshakeInvalid,
		// Well-formed but unsupported range: HELLO REPLY RESULT=NOVERSION.
		eSAMHandshakeNoVersion
	};

	// Parses "HELLO VERSION [MIN=x.y] [MAX=x.y]" and selects the version
	// to answer with. The first line of a control connection is always the
	// HELLO line, so a malformed line can never be dispatched as a SAM
	// command.
	inline SAMHandshakeResult NegotiateSAMHandshake (std::string_view line, int & version)
	{
		// SAMUtils.parseParams treats spaces, tabs and form feeds as
		// separators and normalises command case. Tokenise the handshake the
		// same way instead of requiring exactly one literal space.
		auto nextToken = [] (std::string_view & rest, std::string_view & token)
		{
			auto isIgnorable = [] (char ch) { return IsSAMFieldSeparator (ch) || ch == '\r' || ch == '\n'; };
			while (!rest.empty () && isIgnorable (rest.front ())) rest.remove_prefix (1);
			if (rest.empty ()) return false;
			size_t pos = 0;
			while (pos < rest.size () && !isIgnorable (rest[pos])) ++pos;
			token = rest.substr (0, pos);
			rest.remove_prefix (pos);
			return !token.empty ();
		};

		std::string_view rest = line, hello, versionWord;
		if (!nextToken (rest, hello) || !nextToken (rest, versionWord) || !SAMCommandEquals (hello, "HELLO")
			|| !SAMCommandEquals (versionWord, "VERSION"))
			return SAMHandshakeResult::eSAMHandshakeInvalid;

		auto parsed = ParseSAMParams (rest);
		if (parsed.duplicate || parsed.malformed || parsed.malformedQuote)
			return SAMHandshakeResult::eSAMHandshakeInvalid;
		const auto & params = parsed.values;

		bool hasMin = false, hasMax = false;
		std::vector<uint64_t> minVer, maxVer;
		if (params.Contains (SAM_PARAM_MAX))
		{
			hasMax = true;
			// Native bounds require dotted decimal components even where
			// Java tolerates separators. Refuse malformed bounds with NOVERSION.
			if (!ParseSAMVersionComponents (params[SAM_PARAM_MAX], maxVer))
				return SAMHandshakeResult::eSAMHandshakeNoVersion;
		}
		if (params.Contains (SAM_PARAM_MIN))
		{
			hasMin = true;
			if (!ParseSAMVersionComponents (params[SAM_PARAM_MIN], minVer))
				return SAMHandshakeResult::eSAMHandshakeNoVersion;
		}
		auto selected = ChooseSAMVersion (hasMin, minVer, hasMax, maxVer);
		if (selected < 0) return SAMHandshakeResult::eSAMHandshakeNoVersion;
		version = selected;
		return SAMHandshakeResult::eSAMHandshakeOk;
	}

	// A control socket executes no SAM command before a successful HELLO
	// VERSION exchange, so a command pipelined behind HELLO cannot run
	// first.
	inline bool SAMCanDispatchCommands (bool handshakeDone)
	{
		return handshakeDone;
	}

	// I2CP receive port of a single session. SAM v3 (SESSION CREATE)
	// defines PORT as the local UDP forward endpoint of a RAW/DATAGRAM
	// session and LISTEN_PORT as the receive port, which defaults to 0
	// (PORT_ANY). Using PORT here made a session with PORT= unable to
	// receive anything.
	inline bool ResolveSAMSessionListenPort (const i2p::util::Mapping & params, uint16_t & listenPort)
	{
		listenPort = 0;
		if (!params.Contains (SAM_PARAM_LISTEN_PORT)) return true;
		return ParseSAMNumber (params[SAM_PARAM_LISTEN_PORT], listenPort);
	}

	// SESSION CREATE, SESSION ADD and SESSION REMOVE echo the
	// client-chosen session identifier in the quoted `ID="..."` field of
	// SESSION STATUS. An identifier that cannot be represented there would
	// split the reply line, so it is refused before it can be registered:
	// the characters SAMv3Handler's session handling rejects plus every C0
	// control byte, which a tab/fixed-width tokenizer can leave inside a
	// value. Whitespace cannot appear because parameters are
	// space-separated.
	inline bool IsAcceptableSAMSessionName (std::string_view str)
	{
		for (char ch : str)
		{
			if (ch == '<' || ch == '>' || ch == '"' || ch == '\'' || ch == '/') return false;
			if (static_cast<unsigned char> (ch) < 0x20) return false;
		}
		return true;
	}

	// Non-secret summary of a control line that names no known command.
	// The whole line is client input: a mistyped or tab-separated SESSION
	// CREATE still carries DESTINATION (base64 private keys) and an AUTH
	// line carries credentials, so only the size and the field count are
	// reported and the content never reaches a log record.
	inline std::string MakeSAMUnexpectedMessageLogLine (std::string_view line)
	{
		auto isSeparator = [] (char ch) { return IsSAMFieldSeparator (ch) || ch == '\r' || ch == '\n'; };
		size_t fields = 0, pos = 0;
		while (pos < line.size ())
		{
			while (pos < line.size () && isSeparator (line[pos])) ++pos;
			if (pos >= line.size ()) break;
			++fields;
			while (pos < line.size () && !isSeparator (line[pos])) ++pos;
		}
		std::string result ("SAM: Unexpected message, ");
		result.append (std::to_string (line.size ()));
		result.append (" bytes, ");
		result.append (std::to_string (fields));
		result.append (" field(s)");
		return result;
	}

	// Non-secret summary of SESSION CREATE for the log: the canonical
	// style name and the ID presence only. DESTINATION is a base64
	// private-key blob and never reaches the log; an unrecognized STYLE is
	// reported as "unknown" so a client cannot inject arbitrary log
	// content either.
	inline std::string MakeSAMSessionCreateLogLine (std::string_view style, bool hasId)
	{
		std::string line ("SAM: Session create, STYLE=");
		if (SAMCommandEquals (style, SAM_VALUE_STREAM))
			line.append (SAM_VALUE_STREAM);
		else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM))
			line.append (SAM_VALUE_DATAGRAM);
		else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM2))
			line.append (SAM_VALUE_DATAGRAM2);
		else if (SAMCommandEquals (style, SAM_VALUE_DATAGRAM3))
			line.append (SAM_VALUE_DATAGRAM3);
		else if (SAMCommandEquals (style, SAM_VALUE_RAW))
			line.append (SAM_VALUE_RAW);
		else if (SAMCommandEquals (style, SAM_VALUE_MASTER))
			line.append (SAM_VALUE_MASTER);
		else if (SAMCommandEquals (style, SAM_VALUE_PRIMARY))
			line.append (SAM_VALUE_PRIMARY);
		else
			line.append ("unknown");
		line.append (hasId ? ", id present" : ", id missing");
		return line;
	}

	/// Frame the bounded SAM control input. DATAGRAM/RAW SEND adds SIZE
	/// bytes after the line; a split payload needs more input rather than
	/// becoming a second command. A zero @a sendLimit or invalid SIZE
	/// completes the line for the handler to reject, without waiting for
	/// an unusable payload.
	/// @see https://i2p.net/en/docs/specs/samv3/
	inline SAMFrameStatus GetSAMNextFrame (std::string_view input, size_t sendLimit, SAMFrame & frame)
	{
		frame = { };
		auto newline = input.find ('\n');
		if (newline == std::string_view::npos)
			return input.size () >= SAM_SOCKET_BUFFER_SIZE ? SAMFrameStatus::eSAMFrameTooLong
														   : SAMFrameStatus::eSAMFrameNeedMore;
		frame.lineLength = newline + 1;
		frame.frameLength = frame.lineLength;
		auto line = input.substr (0, newline);
		if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
		std::string normalized;
		if (line.find ('\r') != std::string_view::npos)
		{
			normalized.assign (line);
			std::erase (normalized, '\r');
			line = normalized;
		}
		if (!IsSAMSendCommand (line)) return SAMFrameStatus::eSAMFrameComplete;
		if (!sendLimit) return SAMFrameStatus::eSAMFrameComplete; // no SEND-capable session
		auto tokens = ParseSAMCommandTokens (line);
		if (tokens.params.empty ()) return SAMFrameStatus::eSAMFrameComplete;
		// The SIZE field uses the same quoted/escaped parameter grammar as
		// the handler; a SIZE= token inside another quoted value must not
		// choose the payload length.
		auto parsed = ParseSAMParams (tokens.params);
		if (parsed.duplicate || parsed.malformed || parsed.malformedQuote)
			return SAMFrameStatus::eSAMFrameComplete; // the handler rejects the line
		size_t size = 0;
		if (!ParseSAMNumber (parsed.values[SAM_PARAM_SIZE], size) || !size || size > sendLimit)
			return SAMFrameStatus::eSAMFrameComplete; // the handler validates and reports it
		if (input.size () - frame.lineLength < size)
			return input.size () >= SAM_SOCKET_BUFFER_SIZE ? SAMFrameStatus::eSAMFrameTooLong
														   : SAMFrameStatus::eSAMFrameNeedMore;
		frame.payloadLength = size;
		frame.frameLength = frame.lineLength + size;
		return SAMFrameStatus::eSAMFrameComplete;
	}

	enum class SAMSocketType
	{
		eSAMSocketTypeUnknown,
		eSAMSocketTypeSession,
		eSAMSocketTypeStream,
		eSAMSocketTypeAcceptor,
		eSAMSocketTypeForward,
		eSAMSocketTypeTerminated
	};

	/// Per-socket correlation on the SAM executor. An unanswered
	/// probe retains its original deadline across unrelated traffic.
	struct SAMSessionProbe
	{
		using Clock = std::chrono::steady_clock;
		std::string expected;
		Clock::time_point expires { };
		uint64_t sequence = 0;

		static bool Enabled (uint16_t interval, int version, SAMSocketType type)
		{
			return interval && version >= SAM_VERSION_32 && type == SAMSocketType::eSAMSocketTypeSession;
		}

		bool Begin (Clock::time_point deadline)
		{
			if (!expected.empty ()) return false;
			expires = deadline;
			expected = std::to_string (++sequence);
			return true;
		}

		bool Accept (std::string_view argument, Clock::time_point now)
		{
			if (expected.empty () || now >= expires || argument != expected) return false;
			expected.clear ();
			return true;
		}
	};

	enum class SAMSessionType
	{
		eSAMSessionTypeUnknown,
		eSAMSessionTypeStream,
		eSAMSessionTypeDatagram,
		eSAMSessionTypeRaw,
		eSAMSessionTypeMaster
	};

	// STREAM DIRECTION from SAMv1Handler/SAMStreamSession. CONNECT is
	// allowed unless RECEIVE; incoming accepts/forwarding are allowed
	// unless CREATE.
	enum class SAMStreamDirection
	{
		eSAMStreamDirectionBoth,
		eSAMStreamDirectionCreate,
		eSAMStreamDirectionReceive
	};

	class SAMBridge;
	struct SAMSession;
	struct SAMMasterSession;
	/// One SAM TCP control or stream socket. Its Asio objects borrow
	/// the bridge executor. Only local operations may retain the socket.
	/// Foreign callbacks post through a revocable gate and acquire the
	/// socket on the SAM executor.
	class SAMSocket : public std::enable_shared_from_this<SAMSocket>
	{
	public:
		typedef boost::asio::ip::tcp::socket Socket_t;
		SAMSocket (SAMBridge & owner);
		~SAMSocket ();

		Socket_t & GetSocket () { return m_Socket; };
		/// Copy the connected peer without touching the service socket.
		/// Pending forwards have no peer until connect succeeds.
		std::optional<Socket_t::endpoint_type> GetConnectedPeer () const
		{
			std::lock_guard lock (m_IDMutex);
			return m_ConnectedPeer;
		}
		void ReceiveHandshake ();
		void SetSocketType (SAMSocketType socketType) { m_SocketType = socketType; };
		SAMSocketType GetSocketType () const { return m_SocketType; };
		// Listen port an ACCEPT/FORWARD socket is armed on. Used to re-arm
		// the next queued ACCEPT of that port and to reset only its acceptor.
		uint16_t GetAcceptListenPort () const { return m_ListenPort; };
		// Read only while the accept queue holds this socket.
		bool IsWaitingOn (const std::shared_ptr<i2p::stream::StreamingDestination> & listener) const
		{
			return m_ArmedAcceptorDestination.lock () == listener;
		}
		// Set once the bridge admitted this socket against
		// SAM_MAX_CONTROL_CONNECTIONS; Terminate() or the destructor releases
		// the slot through the bridge's shared counter.
		void MarkControlConnectionCounted (const std::shared_ptr<std::atomic<std::size_t>> & counter)
		{
			m_ControlConnectionCounter = counter;
			m_IsControlConnectionCounted = true;
		};

		void Terminate (const char * reason);

		bool IsSession (std::string_view id, LocalClientAuth::Principal principal) const;

		static i2p::util::Mapping ExtractParams (std::string_view buf);

	private:
		friend struct SAMDatagramTestAccess;
		friend class SAMBridge;
		void SetID (std::string_view id);

		struct SAMSessionCreateRequest
		{
			std::string id;
			SAMSessionType type = SAMSessionType::eSAMSessionTypeUnknown;
			SAMStreamDirection direction = SAMStreamDirection::eSAMStreamDirectionBoth;
			i2p::datagram::DatagramVersion datagramVersion = i2p::datagram::eDatagramV1;
			i2p::util::Mapping params;
			uint16_t fromPort = 0, toPort = 0, listenPort = 0;
			uint8_t protocol = 0, receiveProtocol = 0;
			bool header = false;
		};

		struct SAMSubsessionAddRequest
		{
			std::weak_ptr<SAMMasterSession> master;
			std::string id;
			SAMSessionType type = SAMSessionType::eSAMSessionTypeUnknown;
			i2p::datagram::DatagramVersion datagramVersion = i2p::datagram::eDatagramV1;
			i2p::util::Mapping params;
			uint16_t fromPort = 0, toPort = 0, listenPort = 0;
			uint8_t protocol = 0, receiveProtocol = 0;
			bool header = false;
		};

		struct SAMUdpForwardPending
		{
			enum class Operation
			{
				eCreate,
				eAdd
			};

			Operation operation = Operation::eCreate;
			std::string host;
			uint16_t port = 0;
			SAMSessionCreateRequest create;
			SAMSubsessionAddRequest add;
		};

		enum class UdpForwardTargetResult
		{
			Ok,
			Disabled,
			InvalidPort,
			InvalidHost,
			RemoteEndpoint
		};

	private:
		// Control-protocol parsing. The SAM service thread is the only owner
		// of the input buffer; every entry point appends at most
		// SAM_SOCKET_BUFFER_SIZE bytes and then drains complete frames.
		void HandleMessage (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void ProcessBufferedCommands ();
		bool ProcessOneBufferedFrame ();
		void ProcessControlLine (std::string_view line, size_t lineLength);
		void ProcessHandshakeLine (std::string_view line);
		// Parses the parameters of a command. A duplicate key terminates the
		// control connection (SAMUtils.parseParams throws); returns false
		// then.
		bool GetCommandParams (std::string_view buf, i2p::util::Mapping & params);
		void ConsumeInput (size_t len);
		// Move a completed control/ACCEPT/probe read from its original
		// m_ControlReadOffset after any still-buffered prefix. Returns false
		// after terminating on a bound violation.
		bool AppendControlRead (std::size_t bytes_transferred);
		void ContinueProcessing ();
		size_t GetSAMSendLimit () const;

		// Cancellable deadline for HELLO and for a partially received
		// command. An established idle session may remain open between
		// commands.
		void ArmControlDeadline (int seconds, const char * reason);
		void CancelControlDeadline ();
		void ArmSessionProbe ();
		void HandleSessionProbe (uint64_t generation);
		void HandleControlDeadline (const boost::system::error_code & ecode);
		void ReleaseControlConnection ();

		// Arms one pending ACCEPT on the session's port-scoped streaming
		// destination. Must run on the SAM service.
		static bool ArmAcceptorOnService (
			const std::shared_ptr<SAMSession> & session, const std::shared_ptr<SAMSocket> & socket);
		static void ArmQueuedAcceptOnService (const std::shared_ptr<SAMSession> & session, uint16_t listenPort);
		void RearmQueuedAccept (uint16_t listenPort);

		void SendMessageReply (std::string_view msg, bool close);
		void HandleMessageReplySent (
			const boost::system::error_code & ecode, std::size_t bytes_transferred, bool close);
		void Receive ();
		void HandleReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		bool CanSendStreamData () const;
		void SendStreamData (const uint8_t * data, size_t len);
		// Forwarders do not parse commands, but they must observe control
		// connection EOF so the armed acceptor and session count are released.
		void ReceiveForwardMonitor ();
		void HandleForwardMonitor (const boost::system::error_code & ecode, std::size_t bytes_transferred);

		void I2PReceive ();
		// Build callbacks on SAM. A destination can retain its copy past
		// session removal, bridge shutdown and replacement.
		i2p::stream::StreamingDestination::Acceptor MakeStreamAcceptor (const std::shared_ptr<SAMSession> & session,
			std::optional<boost::asio::ip::tcp::endpoint> forward = { });
		template <typename Handler>
		auto MakeDatagramReceiver (const std::shared_ptr<SAMSession> & session, Handler handler);
		using RawDatagramCallback = std::function<void (uint8_t, uint16_t, uint16_t, const uint8_t *, size_t)>;
		RawDatagramCallback MakeRawDatagramReceiver (const std::shared_ptr<SAMSession> & session);
		bool BindDatagramReceiver (const std::shared_ptr<SAMSession> & session, uint8_t receiveProtocol);
		bool RegisterDatagramReceiver (const std::shared_ptr<SAMSession> & session,
			const std::shared_ptr<i2p::datagram::DatagramDestination> & destination, uint8_t receiveProtocol);

		// SAM-service-only implementations.
		void HandleI2PReceiveOnService (std::shared_ptr<uint8_t[]> data,
			const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleI2PAcceptOnService (std::shared_ptr<i2p::stream::Stream> stream);
		// Transfer one reservation through both executors. Destruction
		// releases it even when a queued handler never runs.
		struct PendingForward
		{
			std::shared_ptr<std::atomic<size_t>> count;
			PendingForward () = default;
			PendingForward (PendingForward &&) noexcept = default;
			~PendingForward ()
			{
				if (count) count->fetch_sub (1);
			}
		};
		void HandleI2PForwardOnService (std::shared_ptr<i2p::stream::Stream> stream,
			boost::asio::ip::tcp::endpoint ep, PendingForward pending);
		void HandleI2PDatagramReceiveOnService (std::string sessionID, const i2p::data::IdentityEx & from,
			uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload);
		void HandleI2PDatagram3ReceiveOnService (std::string sessionID, const i2p::data::IdentHash & from,
			uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload);
		void HandleI2PRawDatagramReceiveOnService (
			std::string sessionID, uint8_t protocol, uint16_t fromPort, uint16_t toPort, std::vector<uint8_t> payload);

		void ProcessSessionCreate (std::string_view buf);
		void CompleteSessionCreate (SAMSessionCreateRequest request,
			std::shared_ptr<boost::asio::ip::udp::endpoint> forward);
		void CompleteSubsessionAdd (SAMSubsessionAddRequest request,
			std::shared_ptr<boost::asio::ip::udp::endpoint> forward);
		UdpForwardTargetResult PrepareUdpForwardTarget (const i2p::util::Mapping & params, uint16_t & port,
			std::shared_ptr<boost::asio::ip::udp::endpoint> & endpoint, std::string & hostname,
			bool & needsResolution);
		void StartUdpForwardResolution (SAMUdpForwardPending pending);
		bool FinishUdpForwardOperation (uint64_t generation);
		void HandleUdpForwardResolved (uint64_t generation, std::optional<boost::asio::ip::address> address);
		void HandleUdpForwardResolveTimeout (uint64_t generation);
		void CancelUdpForwardResolution ();
		void ProcessStreamConnect (std::string_view buf, const char * payload, size_t rem);
		void ProcessStreamAccept (std::string_view buf);
		void ProcessStreamForward (std::string_view buf);
		std::shared_ptr<i2p::stream::StreamingDestination> PrepareForwardDestination (
			const std::shared_ptr<SAMSession> & session, uint16_t listenPort);
		uint64_t ArmForwardDeadline ();
		bool FinishForwardOperation (uint64_t generation);
		void HandleForwardTimeout (uint64_t generation);
		void CompleteStreamForward (const std::shared_ptr<SAMSession> & session, uint16_t listenPort,
			const std::string & id, bool silent, const boost::asio::ip::tcp::endpoint & ep);
		void HandleStreamForwardResolved (std::weak_ptr<SAMSession> session, uint16_t listenPort, const std::string & id,
			bool silent, uint64_t generation, std::optional<boost::asio::ip::tcp::endpoint> endpoint);
		void ProcessDestGenerate (std::string_view buf);
		void ProcessNamingLookup (std::string_view buf);
		void ProcessSessionAdd (std::string_view buf);
		void ProcessSessionRemove (std::string_view buf);
		bool TrackDatagramReceiver (
			std::string_view sessionID, i2p::datagram::DatagramDestination::ReceiverRegistration registration);
		void ResetDatagramReceivers (std::string_view sessionID);
		void ResetAllDatagramReceivers ();
		void ProcessPing (std::string_view text);
		void SendReplyWithMessage (const char * reply, const std::string & msg, bool close);
		// SESSION STATUS for a subsession. The identifier is client input
		// and is placed in a quoted field: one that cannot be represented
		// there is reported empty rather than splitting the reply line.
		void SendSubsessionStatusOk (std::string_view id);
		void SendSubsessionError (std::string_view id, std::string_view msg);
		// SESSION CREATE failures leave the control connection usable (Java
		// keeps the handler loop alive); parser faults close it.
		void SendSessionI2PError (const std::string & msg, bool close = false);
		void SendStreamI2PError (const std::string & msg);
		void SendStreamCantReachPeer (const std::string & msg);
		// Returns the payload bytes consumed (0 when the payload is not
		// buffered yet). `line` is the parameter list after the command
		// words, `payload` the bytes following the line terminator.
		size_t ProcessDatagramSend (std::string_view line, const char * payload, size_t available);

		void Connect (std::shared_ptr<const i2p::data::LeaseSet> remote, std::shared_ptr<SAMSession> session = nullptr);
		using LookupCallback = std::function<void (std::shared_ptr<i2p::data::LeaseSet>)>;
		LookupCallback MakeConnectCallback (const std::shared_ptr<SAMSession> & session,
			LeaseSetDestination::BlindedReplyCheck check = { });
		LookupCallback MakeNamingCallback (std::string name, bool options, bool plain,
			const std::shared_ptr<SAMSession> & session, LeaseSetDestination::BlindedReplyCheck check = { });
		void SendNamingLookupReply (
			const std::string & name, const std::shared_ptr<i2p::data::LeaseSet> & leaseSet, bool options);
		void HandleSessionReadinessCheckTimer (const boost::system::error_code & ecode);
		void AbortPendingConnect ();
		void ScheduleConnectCheck (std::chrono::steady_clock::time_point when);
		void HandleStreamConnectTimer (const boost::system::error_code & ecode);
		void SendSessionCreateReplyOk ();

		// Single in-flight write queue for data sent to the SAM client. The
		// completion handler keeps the owning buffer alive.
		void WriteI2PData (size_t sz);
		void QueueI2PData (const uint8_t * data, size_t len);
		void QueueI2PData (std::shared_ptr<uint8_t[]> buff, size_t len);
		void QueueI2PWrite (std::shared_ptr<uint8_t[]> buff, size_t len,
			std::function<void (const boost::system::error_code &)> && onSent);
		void StartNextI2PWrite ();
		void HandleI2PWriteCompleted (const boost::system::error_code & ec, std::size_t bytes_transferred);

	private:
		SAMBridge & m_Owner;
		std::atomic<LocalClientAuth::Principal> m_Principal { 0 };
		Socket_t m_Socket;
		LocalClientStream m_Wire;
		boost::asio::steady_timer m_Timer;
		// Separate timer for the HELLO/inter-command deadline: m_Timer is
		// used by the connect poll, the readiness check and the stream
		// lifecycle, and must not be overwritten by a control deadline.
		boost::asio::steady_timer m_ControlDeadline;
		boost::asio::steady_timer m_ProbeTimer;
		boost::asio::steady_timer m_ResolverTimer;
		SAMSessionProbe m_Probe;
		uint64_t m_ProbeGeneration = 0;
		uint64_t m_DeadlineGeneration = 0;
		std::chrono::steady_clock::time_point m_HandshakeDeadline { };
		const char * m_ControlDeadlineReason = nullptr;
		// Scratch buffer for replies and for the STREAM CONNECT pre-connect
		// payload (m_BufferOffset bytes).
		char m_Buffer[SAM_SOCKET_BUFFER_SIZE + 1];
		size_t m_BufferOffset; // pending STREAM CONNECT payload
		// Bounded control input, retained across reads so that pipelined
		// commands and split lines are parsed without dropping bytes.
		// After STREAM ACCEPT only binary payload may accumulate here.
		char m_InputBuffer[SAM_PENDING_ACCEPT_CAPACITY];
		size_t m_InputSize; // pending bytes at the start of m_InputBuffer
		// Datagram framing scratch space. Async stream reads own their bytes.
		uint8_t m_StreamBuffer[SAM_STREAM_BUFFER_SIZE];

		struct OutputBuffer
		{
			std::shared_ptr<uint8_t[]> data;
			size_t length;
			std::function<void (const boost::system::error_code &)> onSent;
		};
		std::deque<OutputBuffer> m_WriteQueue; // SAM service thread only
		bool m_IsWriting; // SAM service thread only

		std::atomic<SAMSocketType> m_SocketType;
		mutable std::mutex m_IDMutex; // protects ID and peer snapshots
		std::optional<Socket_t::endpoint_type> m_ConnectedPeer;
		std::string m_ID; // nickname
		bool m_IsSilent;
		bool m_IsAccepting; // armed acceptor/forwarder owns the streaming acceptor
		bool m_IsReceiving; // for eSAMSocketTypeStream only
		// Include sends posted to the stream executor before it queues them.
		size_t m_PendingStreamSendBytes = 0;
		size_t m_PendingStreamSends = 0;
		std::shared_ptr<uint8_t[]> m_StreamReadBuffer;
		bool m_IsI2PReceiving = false; // one outstanding I2P-side read
		bool m_I2PReadDeferred = false; // wait for preceding TCP/TLS writes
		bool m_IsReading = false; // one outstanding control or ACCEPT read
		// The outstanding read is the teardown probe armed while a hostname
		// resolution is pending. Its target starts at m_ControlReadOffset,
		// so buffered complete commands before that offset may still parse.
		bool m_IsProbeRead = false;
		// The ACCEPT read (or a pending-resolution probe) may finish after
		// parsing consumed the buffered prefix. The tail still starts at
		// this original offset.
		size_t m_ControlReadOffset = 0;
		bool m_IsHandshakeDone = false;
		bool m_IsDispatching = false; // inside ProcessBufferedCommands
		bool m_IsContinueRequested = false;
		bool m_IsReplyQueued = false; // a control reply is being written
		bool m_IsCommandPending = false; // a command with a deferred reply is in flight
		// Listen port this socket accepts/forwards on (0 is the default
		// streaming destination), recorded when ACCEPT/FORWARD is armed.
		uint16_t m_ListenPort = 0;
		// STREAM FORWARD races resolution or a target connection against
		// its own timer. The winner and Terminate retire the generation.
		std::shared_ptr<boost::asio::ip::tcp::resolver> m_ForwardResolver;
		uint64_t m_ForwardGeneration = 0;
		// SESSION CREATE/ADD UDP-forward host resolution. The resolver,
		// timer and pending operands are owned only while the command is
		// awaiting its reply; cancellation retires the generation.
		std::shared_ptr<boost::asio::ip::tcp::resolver> m_UdpForwardResolver;
		uint64_t m_UdpForwardGeneration = 0;
		std::optional<SAMUdpForwardPending> m_UdpForwardPending;
		// Both the FORWARD listener and its callback use weak owners.
		// A stale token never clears a successor's registration.
		std::weak_ptr<i2p::stream::StreamingDestination> m_ForwardAcceptorDestination;
		i2p::stream::StreamingDestination::AcceptorToken m_ForwardAcceptorToken = 0;
		// Bind ACCEPT to a listener before queuing. Only an armed
		// one-shot has a token. Never transfer a waiter on port reuse.
		std::weak_ptr<i2p::stream::StreamingDestination> m_ArmedAcceptorDestination;
		i2p::stream::StreamingDestination::AcceptorToken m_ArmedAcceptorToken = 0;
		// Admission slot of this control connection: a shared counter so the
		// release is safe even if the bridge is already gone, and an atomic
		// flag so the slot is released exactly once.
		std::shared_ptr<std::atomic<std::size_t>> m_ControlConnectionCounter;
		std::atomic<bool> m_IsControlConnectionCounted { false };
		std::map<std::string, std::vector<i2p::datagram::DatagramDestination::ReceiverRegistration>, std::less<>>
			m_DatagramReceivers;
		std::shared_ptr<i2p::stream::Stream> m_Stream;
		int m_Version;
		// One deadline covers lookup, SYN and completion on the SAM executor.
		std::optional<std::chrono::steady_clock::time_point> m_ConnectDeadline;
		uint16_t m_ConnectFromPort, m_ConnectToPort;
	};

	// First line of a datagram sent to the SAM UDP port. SAM 3.x clients
	// send "3.x $nickname $destination [options]" (SAMv3Handler's UDP
	// listener); accept the legacy openi2pd/i2pd form without the version
	// token as well.
	struct SAMDatagramHeader
	{
		std::string_view version; // empty for the legacy form
		std::string_view sessionID;
		std::string_view destination;
		std::string_view options; // may be empty
	};

	bool ParseSAMDatagramHeader (std::string_view line, SAMDatagramHeader & header);

	/// Split one complete UDP packet into borrowed views. Clear
	/// both outputs on rejection. The active session must still
	/// enforce its format-specific payload limit before dispatch.
	bool ParseSAMUDPFrame (std::string_view packet, SAMDatagramHeader & header, std::string_view & payload);

	/// Per-session defaults. Copy before applying UDP overrides.
	struct SAMDeliveryOptions
	{
		using Clock = i2p::datagram::DatagramDelivery::Clock;
		uint64_t timeoutMillis = 0;
		i2p::garlic::GarlicDeliveryOptions garlic { };

		/// Apply normalized SAM session properties atomically.
		bool ApplyDefaults (const i2p::util::Mapping & params);
		/// Start one monotonic budget before destination lookup.
		i2p::datagram::DatagramDelivery ForSend (Clock::time_point now = Clock::now ()) const;
	};

	/// Invalid or repeated fields leave all defaults unchanged.
	/// Only RAW can override the session protocol.
	bool ResolveSAMDatagramOptions (std::string_view options, bool raw, uint16_t & fromPort, uint16_t & toPort,
		uint8_t & protocol, SAMDeliveryOptions & delivery);
	inline bool ResolveSAMDatagramOptions (
		std::string_view options, bool raw, uint16_t & fromPort, uint16_t & toPort, uint8_t & protocol)
	{
		SAMDeliveryOptions defaults;
		return ResolveSAMDatagramOptions (options, raw, fromPort, toPort, protocol, defaults);
	}

	// Byte offset the former single-buffer parser preserved between reads
	// for a DATAGRAM SEND/RAW SEND frame. The socket now keeps an explicit
	// bounded input buffer (SAMFrame), so this helper is retained only for
	// the datagram-framing regression vector. `paramsOffset` is the start
	// of the parameters inside the old socket buffer, `len` the bytes from
	// there to the end of the buffer and `processed` the former frame
	// parser result.
	inline size_t GetSAMSendResumeOffset (size_t paramsOffset, size_t len, size_t processed)
	{
		if (processed >= len) return 0;
		if (processed > 0) return len - processed;
		return paramsOffset + len;
	}

	inline bool ParseSAMStreamDirection (std::string_view value, SAMStreamDirection & direction)
	{
		direction = SAMStreamDirection::eSAMStreamDirectionBoth;
		if (value == SAM_VALUE_BOTH)
		{
			direction = SAMStreamDirection::eSAMStreamDirectionBoth;
			return true;
		}
		if (value == SAM_VALUE_CREATE)
		{
			direction = SAMStreamDirection::eSAMStreamDirectionCreate;
			return true;
		}
		if (value == SAM_VALUE_RECEIVE)
		{
			direction = SAMStreamDirection::eSAMStreamDirectionReceive;
			return true;
		}
		return false;
	}

	inline bool ResolveSAMStreamDirection (const i2p::util::Mapping & params, SAMStreamDirection & direction)
	{
		direction = SAMStreamDirection::eSAMStreamDirectionBoth;
		if (!params.Contains (SAM_PARAM_DIRECTION)) return true;
		return ParseSAMStreamDirection (params[SAM_PARAM_DIRECTION], direction);
	}

	inline bool SAMStreamDirectionAllowsCreate (SAMStreamDirection direction)
	{
		return direction != SAMStreamDirection::eSAMStreamDirectionReceive;
	}

	inline bool SAMStreamDirectionAllowsReceive (SAMStreamDirection direction)
	{
		return direction != SAMStreamDirection::eSAMStreamDirectionCreate;
	}

	// SAM 3.3 primary-subsession identity. Two subsessions collide when
	// their STYLE, listen port and listen protocol are equal (Java 2.14.0
	// PrimarySession). The protocol is the *effective* receive protocol:
	// RAW uses LISTEN_PROTOCOL, DATAGRAM/DATAGRAM2/DATAGRAM3 use the I2CP
	// datagram protocols 17/19/20 and STREAM has none (0). Keeping the
	// datagram protocol in the key lets the three datagram styles share
	// one listen port and still stay distinct subsessions.
	struct SAMSubsessionKey
	{
		SAMSessionType type = SAMSessionType::eSAMSessionTypeUnknown;
		uint8_t protocol = 0;
		uint16_t port = 0;
	};

	inline bool operator== (const SAMSubsessionKey & lhs, const SAMSubsessionKey & rhs)
	{
		return lhs.type == rhs.type && lhs.protocol == rhs.protocol && lhs.port == rhs.port;
	}

	inline bool operator!= (const SAMSubsessionKey & lhs, const SAMSubsessionKey & rhs)
	{
		return !(lhs == rhs);
	}

	// `listenProtocol` is the effective receive protocol from
	// SAMStyleListenProtocol(), not the raw LISTEN_PROTOCOL option.
	inline SAMSubsessionKey MakeSAMSubsessionKey (SAMSessionType type, uint8_t listenProtocol, uint16_t listenPort)
	{
		SAMSubsessionKey key;
		key.type = type;
		key.protocol = listenProtocol;
		key.port = listenPort;
		return key;
	}

	// Effective SAM 3.3 receive protocol of a session style (Java 2.14.0
	// PrimarySession): DATAGRAM/DATAGRAM2/DATAGRAM3 subsessions are
	// selected by the I2CP datagram protocols 17/19/20, RAW by
	// LISTEN_PROTOCOL and STREAM by nothing. `rawListenProtocol` is
	// ignored for the other styles.
	inline uint8_t SAMStyleListenProtocol (
		SAMSessionType type, i2p::datagram::DatagramVersion version, uint8_t rawListenProtocol)
	{
		switch (type)
		{
		case SAMSessionType::eSAMSessionTypeDatagram:
			if (version == i2p::datagram::eDatagramV3) return PROTOCOL_TYPE_DATAGRAM3;
			if (version == i2p::datagram::eDatagramV2) return PROTOCOL_TYPE_DATAGRAM2;
			return PROTOCOL_TYPE_DATAGRAM;
		case SAMSessionType::eSAMSessionTypeRaw: return rawListenProtocol;
		default: return 0;
		}
	}

	// A RAW receive key can never name streaming (6) or a datagram style
	// protocol (17/19/20): DatagramDestination routes those protocols to
	// the datagram handlers, so such a registration could never receive
	// anything (SAMv3 PrimarySession).
	inline bool IsSAMReservedRawListenProtocol (uint8_t protocol)
	{
		return protocol == SAM_LISTEN_PROTOCOL_STREAMING || protocol == PROTOCOL_TYPE_DATAGRAM
			|| protocol == PROTOCOL_TYPE_DATAGRAM2 || protocol == PROTOCOL_TYPE_DATAGRAM3;
	}

	// Resolves LISTEN_PROTOCOL. On RAW sessions and subsessions the option
	// selects the receive protocol (default: PROTOCOL, 0 is the catch-all)
	// and is rejected when it names streaming or a datagram protocol. Java
	// only interprets LISTEN_PROTOCOL for RAW, but a DATAGRAM subsession
	// must accept (validate and ignore) it because the style itself
	// selects 17/19/20; STREAM and PRIMARY reject the option.
	// `sendProtocol` is the already parsed/defaulted PROTOCOL value. On a
	// RAW session `listenProtocol` receives the effective receive key; a
	// DATAGRAM session ignores it because SAMStyleListenProtocol()
	// supplies 17/19/20.
	inline bool ResolveSAMListenProtocol (
		const i2p::util::Mapping & params, SAMSessionType type, uint8_t sendProtocol, uint8_t & listenProtocol)
	{
		listenProtocol = sendProtocol; // SAM 3.3: LISTEN_PROTOCOL defaults to PROTOCOL
		const bool present = params.Contains (SAM_PARAM_LISTEN_PROTOCOL);
		if (type != SAMSessionType::eSAMSessionTypeRaw)
		{
			if (!present) return true;
			uint8_t ignored = 0;
			if (!ParseSAMNumber (params[SAM_PARAM_LISTEN_PROTOCOL], ignored)) return false;
			return type == SAMSessionType::eSAMSessionTypeDatagram;
		}
		if (!present) return !IsSAMReservedRawListenProtocol (listenProtocol);
		uint8_t value = 0;
		if (!ParseSAMNumber (params[SAM_PARAM_LISTEN_PROTOCOL], value)) return false;
		if (IsSAMReservedRawListenProtocol (value)) return false;
		listenProtocol = value;
		return true;
	}

	/// Session state shared by the bridge and admitted sockets. The bridge
	/// is a borrowed owner; the accept queue and forwarder registry share
	/// one mutex.
	struct SAMSession
	{
		SAMBridge & m_Bridge;
		LocalClientAuth::Principal principal = 0;
		std::string Name;
		SAMSessionType Type;
		SAMStreamDirection Direction = SAMStreamDirection::eSAMStreamDirectionBoth;
		i2p::datagram::DatagramVersion DatagramVersion;

		std::shared_ptr<boost::asio::ip::udp::endpoint> UDPEndpoint;
		// Effective listen port selecting the I2CP receivers and the
		// port-scoped streaming destination: LISTEN_PORT for a single session
		// (default 0, PORT only names the local UDP forward endpoint) and
		// inPort for a subsession.
		uint16_t ListenPort = 0;
		// Pending STREAM ACCEPT sockets, guarded by acceptQueueMutex. Use the
		// transfer API below; the list itself is an implementation detail.
		mutable std::mutex acceptQueueMutex;
		std::list<std::pair<std::shared_ptr<SAMSocket>, uint64_t>> acceptQueue; // socket, receive time in seconds
		// Installed STREAM FORWARD acceptors per listen port, guarded by
		// acceptQueueMutex. A port carries at most one forwarder and refuses
		// a concurrent ACCEPT for the same port (RESULT=ALREADY_ACCEPTING).
		std::map<uint16_t, std::size_t> forwardAcceptors;
		uint16_t FromPort = 0, ToPort = 0;
		uint8_t Protocol = i2p::datagram::DATAGRAM_RAW_PROTOCOL;
		SAMDeliveryOptions Delivery;
		bool Header = false; // raw UDP forwarding: prepend PROTOCOL/FROM/TO

		// Async destination callbacks (b33 send lookup) retain this weak
		// token instead of a raw SAMSession pointer; Close() retires it
		// even while a cleanup timer still owns the session object.
		std::shared_ptr<std::atomic<bool>> lifetime = std::make_shared<std::atomic<bool>> (false);
		std::atomic<bool> closed { false };

		SAMSession (SAMBridge & parent, std::string_view name, SAMSessionType type);
		virtual ~SAMSession () = default;

		virtual std::shared_ptr<ClientDestination> GetLocalDestination () = 0;
		virtual void StopLocalDestination () = 0;
		virtual void Close ()
		{
			closed.store (true);
			if (lifetime) lifetime->store (true);
			CloseStreams ();
		};

		void CloseStreams ();

		// Accept-queue transfer API. All methods are safe to call from the
		// SAM service thread and from destination callbacks.
		bool EnqueueAccept (const std::shared_ptr<SAMSocket> & socket, uint64_t now);
		void RemoveAccept (const std::shared_ptr<SAMSocket> & socket);
		// Returns the oldest queued acceptor (or nullptr). Acceptors do not
		// expire with age, matching Java; the arguments are retained for
		// source compatibility with the former expiry implementation.
		std::shared_ptr<SAMSocket> TakeNextAccept (uint64_t now, std::list<std::shared_ptr<SAMSocket>> & expired);
		// Leave eligible waiters queued while their listener is busy.
		std::shared_ptr<SAMSocket> TakeNextAcceptOnPort (
			uint16_t port, const std::shared_ptr<i2p::stream::StreamingDestination> & busy = nullptr);
		bool HasQueuedAcceptOnPort (uint16_t port) const;
		std::size_t GetAcceptQueueSize () const;

		// STREAM FORWARD tracking, guarded like the accept queue.
		bool IsForwarding (uint16_t port) const;
		bool IsForwardingAnyPort () const;
		void AddForwardAcceptor (uint16_t port);
		void RemoveForwardAcceptor (uint16_t port);

		/// Current SAM payload ceiling before any destination
		/// resolution. Zero means no usable datagram sender.
		[[nodiscard]] size_t DatagramSendLimit ();

		// Resolves a datagram destination - a full base64 destination, a
		// plain b32 or a blinded b33 .i2p host - the same way a stream
		// connect does, then sends the payload. A b33 lookup is async, so the
		// payload is copied.
		void SendDatagram (std::string_view destination, const uint8_t * payload, size_t len, uint16_t fromPort,
			uint16_t toPort, uint8_t protocol, i2p::datagram::DatagramDelivery delivery);
	};

	struct SAMSingleSession : public SAMSession
	{
		std::shared_ptr<ClientDestination> localDestination;

		SAMSingleSession (
			SAMBridge & parent, std::string_view name, SAMSessionType type, std::shared_ptr<ClientDestination> dest);
		~SAMSingleSession () override;

		std::shared_ptr<ClientDestination> GetLocalDestination () override { return localDestination; }
		void StopLocalDestination () override;
	};

	struct SAMMasterSession : public SAMSingleSession
	{
		std::set<std::string, std::less<>> subsessions;
		SAMMasterSession (SAMBridge & parent, std::string_view name, std::shared_ptr<ClientDestination> dest)
			: SAMSingleSession (parent, name, SAMSessionType::eSAMSessionTypeMaster, dest) { };
		void Close () override;
	};

	struct SAMSubSession : public SAMSession
	{
		std::shared_ptr<SAMMasterSession> masterSession;
		uint16_t inPort;
		// Effective SAM 3.3 receive protocol of the subsession:
		// LISTEN_PROTOCOL for RAW (0 is the catch-all), 17/19/20 for
		// DATAGRAM/DATAGRAM2/DATAGRAM3 and 0 for STREAM
		// (SAMStyleListenProtocol).
		uint8_t inProtocol = 0;

		SAMSubSession (std::shared_ptr<SAMMasterSession> master, std::string_view name, SAMSessionType type,
			uint16_t port, uint8_t listenProtocol = 0);
		~SAMSubSession () override;
		bool AcquireListenPort ();
		// implements SAMSession
		std::shared_ptr<ClientDestination> GetLocalDestination () override;
		void StopLocalDestination () override;

	private:
		// The port can be registered again before delayed session cleanup.
		// Only the object that won admission may detach that generation.
		std::shared_ptr<i2p::stream::StreamingDestination> m_Listener;
	};

	enum class SAMSessionCreateError
	{
		InvalidDestination,
		DuplicateId,
		DirectionConflict
	};
	using SAMSessionCreateResult = i2p::expected<std::shared_ptr<SAMSession>, SAMSessionCreateError>;

	/// Owns the SAM listener, datagram endpoint and session/socket
	/// registries. Destination callbacks marshal socket work onto the SAM
	/// service thread.
	class SAMBridge : private i2p::util::RunnableService
	{
	public:
		SAMBridge (const std::string & address, uint16_t portTCP, uint16_t portUDP, bool singleThread,
			std::shared_ptr<LocalClientAuth> auth = nullptr, std::shared_ptr<LocalClientTLS> tls = nullptr,
			uint16_t pingInterval = 0);
		bool RequiresAuthentication () const { return static_cast<bool> (m_Auth); }
		bool RequiresTLS () const { return static_cast<bool> (m_TLS); }
		bool IsStopping () const { return m_Stopping.load (); }
		bool IsCertificateCurrent () const { return m_TLS && m_TLS->ValidNow (); }
		uint64_t GetAuthenticationFailures () const { return m_Auth ? m_Auth->Failures () : 0; }
		size_t AccountCount () const { return m_Auth ? m_Auth->Count () : 0; }
		uint64_t AccountRevision () const { return m_Revision.load (); }
		/// The caller retains bridge lifetime through this call.
		/// True means a valid file was queued. Only a revision
		/// advance confirms revocation on the SAM executor.
		bool RequestAccountReload () const;
		auto GetEndpoint () const { return m_Acceptor.local_endpoint (); }
		~SAMBridge ();

		void Start ();
		void Stop ();

		auto & GetService () { return GetIOService (); };
		bool IsInServiceThread () const
		{
			std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
			return m_ServiceThreadID == std::this_thread::get_id ();
		}
		/// Build a session for a validated SESSION CREATE.
		///
		/// @param id          client-chosen session name (unique per bridge)
		/// @param type validated STYLE; MASTER creates a master session
		/// @param destination base64 private keys, or empty for a transient
		///   identity created from SIGNATURE_TYPE/CRYPTO_TYPE
		/// @param params other options, applied only to a new destination
		/// @param principal verified listener identity, zero if disabled
		/// @param direction STREAM publish/receive capability; BOTH by default
		/// @return a newly registered session, or a typed failure for invalid
		///   destination material/orphaned state or an occupied session ID.
		///
		/// The destination reference of the returned session is acquired here
		/// and released by SAMSession::StopLocalDestination(). Key material
		/// and the options mapping are never logged.
		SAMSessionCreateResult CreateSession (std::string_view id, SAMSessionType type,
			std::string_view destination, // empty string means transient
			const i2p::util::Mapping & params, LocalClientAuth::Principal principal = 0,
			SAMStreamDirection direction = SAMStreamDirection::eSAMStreamDirectionBoth);
		/// Insert a session under its ID and report whether the ID was free.
		/// Used for SESSION ADD subsessions after the caller has checked the
		/// (style, receive protocol, listen port) key; an already used ID
		/// fails and the caller answers SESSION STATUS instead of sharing
		/// state.
		bool AddSession (std::shared_ptr<SAMSession> session);
		void CloseSession (std::string_view id, LocalClientAuth::Principal principal = 0);
		std::shared_ptr<SAMSession> FindSession (std::string_view id, LocalClientAuth::Principal principal = 0) const;

		std::list<std::shared_ptr<SAMSocket>> ListSockets (
			std::string_view id, LocalClientAuth::Principal principal = 0) const;

		/// Copy one UDP record for serialized delivery by the service.
		/// Callers must keep the bridge and buffers alive for this
		/// call. False means refusal. Admission is not delivery.
		bool SendTo (const std::vector<boost::asio::const_buffer> & bufs, const boost::asio::ip::udp::endpoint & ep);

		void AddSocket (std::shared_ptr<SAMSocket> socket);
		void RemoveSocket (const std::shared_ptr<SAMSocket> & socket);

		// Bounded TCP admission. Each admitted socket holds the counter and
		// releases its slot once, from Terminate() or destruction.
		bool TryAddControlConnection ();
		std::size_t GetControlConnectionCount () const { return m_ControlConnections->load (); };

		bool ResolveSignatureType (std::string_view name, i2p::data::SigningKeyType & type) const;

	private:
		void Accept ();
		void HandleAccept (const boost::system::error_code & ecode, std::shared_ptr<SAMSocket> socket);

		void ReceiveDatagram ();
		void HandleReceivedDatagram (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void CloseSessions ();

		void ScheduleSessionCleanupTimer (std::shared_ptr<SAMSession> session);
		void HandleSessionCleanupTimer (const boost::system::error_code & ecode, std::shared_ptr<SAMSession> session,
			std::shared_ptr<boost::asio::steady_timer> timer);

	private:
		friend class SAMSocket;
		friend struct SAMSession;
		friend struct SAMDatagramTestAccess;
		// One gate per bridge. Stop permanently retires the executor
		// before it closes registrations or waits for a destination.
		struct CallbackGate;
		const std::shared_ptr<CallbackGate> m_Callbacks;
		struct ReloadGate
		{
			std::mutex mutex;
			SAMBridge * owner = nullptr;
			bool pending = false;
		};
		bool ApplyAccounts (LocalClientAuth & candidate);
		std::atomic<uint64_t> m_Revision { 0 };
		const std::shared_ptr<ReloadGate> m_Reload = std::make_shared<ReloadGate> ();
		const std::shared_ptr<LocalClientAuth> m_Auth;
		const std::shared_ptr<LocalClientTLS> m_TLS;
		const uint16_t m_PingInterval;
		std::atomic<bool> m_Stopping { false };
		bool m_IsSingleThread;
		boost::asio::ip::tcp::acceptor m_Acceptor;
		boost::asio::ip::udp::endpoint m_DatagramEndpoint, m_SenderEndpoint;
		boost::asio::ip::udp::socket m_DatagramSocket;
		mutable std::mutex m_SessionsMutex;
		std::map<std::string, std::shared_ptr<SAMSession>, std::less<>> m_Sessions;
		// Declared before the socket list and shared with every admitted
		// SAMSocket, so a late handler may destroy a socket after the bridge
		// without accessing bridge state.
		std::shared_ptr<std::atomic<std::size_t>> m_ControlConnections = std::make_shared<std::atomic<std::size_t>> (0);
		mutable std::mutex m_OpenSocketsMutex;
		std::list<std::shared_ptr<SAMSocket>> m_OpenSockets;
		uint8_t m_DatagramReceiveBuffer[SAM_UDP_PACKET_LIMIT + 1]; // truncation sentinel

		struct DatagramSender;
		std::shared_ptr<DatagramSender> m_DatagramSender;
		const std::shared_ptr<std::atomic<size_t>> m_DatagramPosts = std::make_shared<std::atomic<size_t>> (0);
		mutable std::mutex m_ServiceThreadMutex;
		std::thread::id m_ServiceThreadID;

		const std::map<std::string_view, i2p::data::SigningKeyType> m_SignatureTypes;

	public:
		// HTTP snapshot; returned storage is independent of the session lock.
		std::vector<std::pair<std::string, std::shared_ptr<SAMSession>>> GetSessionsList () const
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			return std::vector<std::pair<std::string, std::shared_ptr<SAMSession>>> (
				m_Sessions.begin (), m_Sessions.end ());
		}
	};
}
}

#endif
