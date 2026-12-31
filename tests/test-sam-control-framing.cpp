/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test sam control framing.
 *
 * Exercises the bounded SAM control framer and the one-word command
 * grammar:
 * pipelined commands, split lines and SEND payloads across reads, CRLF,
 * buffer limits, PING/PONG/HELP/AUTH/QUIT classification, the exact
 * reply lines
 * of SAMv3Handler, the HELLO VERSION negotiation, duplicate-parameter
 * rejection, bare boolean tokens, the non-secret SESSION CREATE log
 * summary, the non-secret unexpected-message summary and the session
 * identifier rule that keeps the quoted ID field parsable.
 * No socket, router or session is created.
 *
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Base.h"
#include "Config.h"
#include "Crypto.h"
#include "I2CP.h"
#include "Modern.h"
#include "SAM.h"

namespace
{
using namespace i2p::client;

SAMFrameStatus Frame (std::string_view input, SAMFrame & frame, size_t sendLimit = SAM_RAW_SEND_MAX_SIZE)
{
	return GetSAMNextFrame (input, sendLimit, frame);
}

void TestSingleAndPipelinedLines ()
{
	SAMFrame frame;

	// One complete line.
	assert (Frame ("PING\n", frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == 5);
	assert (frame.frameLength == 5);
	assert (frame.payloadLength == 0);

	// A partial line is preserved by the caller, not parsed.
	assert (Frame ("PIN", frame) == SAMFrameStatus::eSAMFrameNeedMore);
	assert (Frame ("", frame) == SAMFrameStatus::eSAMFrameNeedMore);

	// CRLF counts the '\r' in the consumed line.
	assert (Frame ("HELP\r\n", frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == 6);
	assert (frame.frameLength == 6);

	// Two pipelined commands in one read: the first frame stops at its
	// '\n',
	// and the second one is framed from the remainder.
	const std::string two = "PING\nDEST GENERATE\n";
	assert (Frame (two, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == 5);
	const auto second = std::string_view (two).substr (frame.frameLength);
	assert (Frame (second, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == second.size ());
	assert (second == "DEST GENERATE\n");

	// HELLO and a command in the same read: the HELLO line is one frame
	// and the command survives in the remaining input.
	const std::string hello = "HELLO VERSION MIN=3.0 MAX=3.3\nPING\n";
	assert (Frame (hello, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == std::string_view ("HELLO VERSION MIN=3.0 MAX=3.3\n").size ());
	const auto afterHello = std::string_view (hello).substr (frame.frameLength);
	assert (Frame (afterHello, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (afterHello == "PING\n");

	// An empty line is a complete line (the parser ignores it).
	assert (Frame ("\n", frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == 1);
}

void TestSendFraming ()
{
	SAMFrame frame;

	// A complete DATAGRAM SEND: line plus exactly SIZE payload bytes.
	const std::string send = "DATAGRAM SEND DESTINATION=abc SIZE=3\nxyz";
	assert (Frame (send, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 3);
	assert (frame.frameLength == send.size ());
	assert (frame.lineLength == send.size () - 3);
	assert (std::string_view (send).substr (frame.lineLength) == "xyz");

	// Repeated spaces between the command words still identify the payload
	// boundary and cannot make the parser treat binary bytes as commands.
	const std::string spaced = "DATAGRAM  SEND DESTINATION=abc SIZE=3\nxyz";
	assert (Frame (spaced, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 3);
	assert (frame.frameLength == spaced.size ());

	// A split payload is incomplete: it must not be parsed as commands.
	assert (Frame (send.substr (0, send.size () - 1), frame) == SAMFrameStatus::eSAMFrameNeedMore);
	assert (Frame ("RAW SEND DESTINATION=abc SIZE=3\n", frame) == SAMFrameStatus::eSAMFrameNeedMore);

	// A complete frame followed by the next pipelined command: only the
	// frame is consumed and the trailing command stays framed.
	const std::string pipelined = send + "PING\n";
	assert (Frame (pipelined, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.frameLength == send.size ());
	assert (
		Frame (std::string_view (pipelined).substr (frame.frameLength), frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == 5);

	// Binary payloads may contain newlines and spaces without changing the
	// frame, and cannot spoof SIZE (only whole parameter fields match).
	const std::string binary = "RAW SEND DESTINATION=abc SIZE=5\nPING\n";
	assert (Frame (binary, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 5);
	assert (frame.frameLength == binary.size ());
	assert (frame.lineLength == std::string_view ("RAW SEND DESTINATION=abc SIZE=5\n").size ());

	// An invalid or oversized SIZE completes the line so the SEND handler
	// reports it and closes instead of buffering attacker-chosen lengths.
	assert (Frame ("DATAGRAM SEND DESTINATION=abc SIZE=0\n", frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 0);
	assert (Frame ("DATAGRAM SEND DESTINATION=abc SIZE=abc\n", frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (Frame ("DATAGRAM SEND DESTINATION=abc SIZE=31745\n", frame, SAM_DATAGRAM_SEND_MAX_SIZE)
		== SAMFrameStatus::eSAMFrameComplete);
	assert (Frame ("RAW SEND DESTINATION=abc SIZE=32769\n", frame) == SAMFrameStatus::eSAMFrameComplete);

	// A socket without a DATAGRAM/RAW session (sendLimit 0) completes the
	// line without waiting for a payload the client may never send.
	assert (Frame ("DATAGRAM SEND DESTINATION=abc SIZE=3\n", frame, 0) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 0);
	assert (frame.frameLength == frame.lineLength);

	// The raw limit accepts a full-sized payload and the datagram limit
	// rejects one byte more.
	std::string raw = "RAW SEND DESTINATION=abc SIZE=32768\n";
	raw.append (SAM_RAW_SEND_MAX_SIZE, 'x');
	assert (Frame (raw, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == SAM_RAW_SEND_MAX_SIZE);
	assert (frame.frameLength == raw.size ());
	std::string datagram = "DATAGRAM SEND DESTINATION=abc SIZE=31745\n";
	datagram.append (31745, 'x');
	assert (Frame (datagram, frame, SAM_DATAGRAM_SEND_MAX_SIZE) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 0);
}

void TestBufferLimits ()
{
	SAMFrame frame;

	// No newline and a full buffer cannot become a valid command line.
	const std::string full (SAM_SOCKET_BUFFER_SIZE, 'a');
	assert (Frame (full, frame) == SAMFrameStatus::eSAMFrameTooLong);

	// A line that fits exactly (content plus '\n') is still accepted.
	std::string maxLine (SAM_SOCKET_BUFFER_SIZE - 1, 'a');
	maxLine.push_back ('\n');
	assert (Frame (maxLine, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.lineLength == SAM_SOCKET_BUFFER_SIZE);

	// An incomplete SEND payload in a full buffer is rejected instead of
	// looping on a zero-length read. The line is long enough that the
	// buffer cannot also hold the declared 32 KiB payload.
	std::string longLine = "RAW SEND DESTINATION=";
	longLine.append (SAM_SOCKET_BUFFER_SIZE - longLine.size () - 32, 'a');
	longLine.append (" SIZE=32768\n");
	assert (longLine.size () < SAM_SOCKET_BUFFER_SIZE);
	assert (Frame (longLine, frame) == SAMFrameStatus::eSAMFrameNeedMore);
	std::string raw = longLine;
	raw.append (SAM_SOCKET_BUFFER_SIZE - raw.size (), 'x');
	assert (raw.size () == SAM_SOCKET_BUFFER_SIZE);
	assert (Frame (raw, frame) == SAMFrameStatus::eSAMFrameTooLong);

	// A partial command line is still incomplete, not too long, while the
	// buffer has room.
	assert (Frame (raw.substr (0, SAM_SOCKET_BUFFER_SIZE / 2), frame) == SAMFrameStatus::eSAMFrameNeedMore);
}

void TestParameterLookup ()
{
	// Whole fields only: a payload cannot inject or override parameters.
	assert (FindSAMParam ("DESTINATION=abc SIZE=3", "SIZE") == "3");
	assert (FindSAMParam ("XSIZE=3", "SIZE").empty ());
	assert (FindSAMParam ("SIZE=1 SIZE=2", "SIZE") == "1");
	assert (FindSAMParam (" DESTINATION=abc", "DESTINATION") == "abc");
	assert (FindSAMParam ("", "SIZE").empty ());
	assert (FindSAMParam ("SIZE=", "SIZE").empty ());

	// SAMUtils.parseParams() tokenizes quoted values and normalizes only the
	// closed SAM parameter vocabulary; I2CP/streaming option keys keep their
	// exact spelling because those option names are case-sensitive.
	auto params = SAMSocket::ExtractParams ("id=MySession name=\"two words\" path=\"a\\\"b\" bare");
	assert (params["ID"] == "MySession");
	assert (params["NAME"] == "two words");
	assert (params["path"] == "a\"b");
	assert (!params.Contains ("PATH"));
	assert (params.Contains ("i2cp.leaseSetEncType") == false);
	// A bare token is a present parameter with the value "true"
	// (SAMUtils.getBool treats KEY/SILENT/HEADER without '=' as true).
	assert (params.Contains ("bare"));
	assert (params["bare"] == SAM_VALUE_TRUE);

	uint16_t port = 0;
	assert (ParseSAMNumber ("1234", port) && port == 1234);
	assert (!ParseSAMNumber ("12x", port));
	assert (!ParseSAMNumber ("", port));
	size_t size = 0;
	assert (ParseSAMNumber ("31744", size) && size == 31744);
}

void TestBooleanParameters ()
{
	// SAMUtils.getBool(): a bare key is true, "true" (any case) is true,
	// an explicit "false" and an absent key are false.
	auto enabled = ParseSAMParams ("SILENT HEADER=true key=TrUe off=false").values;
	assert (SAMIsParamTrue (enabled, SAM_PARAM_SILENT));
	assert (SAMIsParamTrue (enabled, SAM_PARAM_HEADER));
	assert (SAMIsParamTrue (enabled, "KEY"));
	assert (!SAMIsParamTrue (enabled, "OFF"));
	assert (!SAMIsParamTrue (enabled, "MISSING"));
	assert (!SAMIsParamTrue (ParseSAMParams ("").values, SAM_PARAM_SILENT));

	// A bare key and an explicit key with an empty value are both true.
	assert (SAMIsParamTrue (ParseSAMParams ("SILENT=").values, SAM_PARAM_SILENT));
	// Any other value is not a boolean true.
	assert (!SAMIsParamTrue (ParseSAMParams ("SILENT=yes").values, SAM_PARAM_SILENT));
}

void TestDuplicateParameter ()
{
	// A repeated key is reported, whatever the value form is (Java
	// SAMUtils.parseParams throws, which closes the control connection).
	assert (ParseSAMParams ("ID=a ID=b").duplicate);
	assert (ParseSAMParams ("ID=a id=b").duplicate);
	assert (ParseSAMParams ("STYLE=RAW STYLE=STREAM").duplicate);
	assert (ParseSAMParams ("SILENT SILENT").duplicate);
	assert (ParseSAMParams ("SILENT SILENT=true").duplicate);
	assert (ParseSAMParams ("SIZE=1").duplicate == false);

	// The duplicate is not silently merged away: the first value is kept
	// so a diagnostic can name the key.
	auto parsed = ParseSAMParams ("ID=first ID=second");
	assert (parsed.duplicate);
	assert (parsed.values["ID"] == "first");

	// The UDP first-line option parser keeps its historical last-wins-free
	// behaviour; only the duplicate flag is additive.
	assert (!SAMSocket::ExtractParams ("FROM_PORT=1 TO_PORT=2").Contains ("ID"));
}

void TestHandshakeNegotiation ()
{
	int version = 0;

	// A normal 3.x client selects the newest version in its range.
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.0 MAX=3.3", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.0 MAX=3.1", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAKE_SAM_VERSION_NUMBER (3, 1));
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.0 MAX=9.9", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);

	// MIN only, MAX only, case-insensitive words and tab separators.
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.2", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);
	assert (NegotiateSAMHandshake ("hello version max=3.0", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAKE_SAM_VERSION_NUMBER (3, 0));
	assert (NegotiateSAMHandshake ("HELLO\tVERSION\tMIN=3.0\tMAX=3.2", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == SAM_VERSION_32);

	// A bare MAX=3 still admits 3.0, even with an explicit MIN=3.0.
	for (const char * line : { "HELLO VERSION MIN=3 MAX=3", "HELLO VERSION MIN=3.0 MAX=3" })
	{
		assert (NegotiateSAMHandshake (line, version) == SAMHandshakeResult::eSAMHandshakeOk);
		assert (version == MAKE_SAM_VERSION_NUMBER (3, 0));
	}
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.3.0", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.2.0 MAX=3.2", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.2.0 MAX=3.3", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.2 MAX=3.2.0", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == SAM_VERSION_32);

	// A well-formed range that selects nothing is NOVERSION.
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.4 MAX=3.9", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.3 MAX=3.0", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=2.0 MAX=2.9", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	// A component above the newest version is a well-formed range that
	// selects nothing, not a syntax error.
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.3.1", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.3.0.0.0.1", version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	// An arbitrarily long but in-range bound is not malformed. Java's
	// SAMHandlerFactory.chooseBestVersion() compares MIN/MAX with
	// net.i2p.util.VersionComparator, which reads every dotted component
	// numerically, so "3.0.0...0.1" falls below 3.1 and a MIN-only handshake answers
	// OK VERSION=3.3.
	assert (NegotiateSAMHandshake ("HELLO VERSION MIN=3.0.0.0.0.0.0.0.0.0.0.0.1", version)
		== SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);

	// Malformed HELLO lines (not a HELLO VERSION command at all, or a
	// duplicate parameter key) get I2P_ERROR, as SAMHandlerFactory throws
	// on them.
	for (const char * line : { "", "HELLO", "HELLO VERSIONX", "VERSION MIN=3.0", "HELLO VERSION MIN=3.0 MIN=3.1" })
	{
		version = 0;
		assert (NegotiateSAMHandshake (line, version) == SAMHandshakeResult::eSAMHandshakeInvalid);
	}
	// A present but unparsable/empty bound matches no supported version.
	// SAMHandlerFactory does not validate the syntax either; it answers
	// NOVERSION rather than I2P_ERROR. The numeric comparison here is
	// stricter than Java: VersionComparator ignores non-digit characters
	// inside a component (so it reads "3.x" as 3 and "-1" as 1), while a
	// local component must be plain decimal digits.
	for (const char * line : { "HELLO VERSION MIN=x", "HELLO VERSION MAX=3.x", "HELLO VERSION MIN= 3.0",
			 "HELLO VERSION MIN=-1", "HELLO VERSION MAX=" })
	{
		version = 0;
		assert (NegotiateSAMHandshake (line, version) == SAMHandshakeResult::eSAMHandshakeNoVersion);
	}

	// A bare HELLO VERSION (no MIN/MAX) still selects the newest version,
	// as the previous implementation did.
	assert (NegotiateSAMHandshake ("HELLO VERSION", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAX_SAM_VERSION);

	// Trailing components still compare numerically: 3.1.5 lies between
	// 3.1 and 3.2, so the newest selectable version stays 3.1
	// (VersionComparator.comp("3.2", "3.1.5") is positive).
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.0.0 MAX=3.1.5", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == MAKE_SAM_VERSION_NUMBER (3, 1));
	// A trailing component above the minor version lifts the bound to the
	// next candidate.
	assert (
		NegotiateSAMHandshake ("HELLO VERSION MIN=3.0.0 MAX=3.2.5", version) == SAMHandshakeResult::eSAMHandshakeOk);
	assert (version == SAM_VERSION_32);
}

void TestHandshakePrecedesCommands ()
{
	// The first complete frame of a control connection is consumed as
	// HELLO (SAMSocket::ProcessOneBufferedFrame), so no
	// SESSION/STREAM/DEST command can execute before a successful HELLO
	// VERSION exchange.
	assert (!SAMCanDispatchCommands (false));
	assert (SAMCanDispatchCommands (true));

	// A command line is not a HELLO line: the handshake parser refuses it,
	// so a pipelined command cannot be mistaken for the handshake.
	int version = 0;
	for (const char * line :
		{ "SESSION CREATE STYLE=STREAM SILENT=true", "DEST GENERATE", "STREAM ACCEPT ID=x", "AUTH", "PING" })
	{
		assert (NegotiateSAMHandshake (line, version) == SAMHandshakeResult::eSAMHandshakeInvalid);
	}
}

void TestSecretRedaction ()
{
	// The SESSION CREATE log line never carries DESTINATION (base64
	// private
	// keys) or any other operand value, and an unrecognized STYLE cannot
	// inject
	// log content either.
	const std::string raw = MakeSAMSessionCreateLogLine ("RAW", true);
	assert (raw == "SAM: Session create, STYLE=RAW, id present");
	assert (raw.find ("DESTINATION") == std::string::npos);
	assert (raw.find ("PRIV") == std::string::npos);
	assert (MakeSAMSessionCreateLogLine ("datagram3", false) == "SAM: Session create, STYLE=DATAGRAM3, id missing");
	assert (MakeSAMSessionCreateLogLine ("primary", true) == "SAM: Session create, STYLE=PRIMARY, id present");
	assert (MakeSAMSessionCreateLogLine ("Master", true) == "SAM: Session create, STYLE=MASTER, id present");
	const std::string injected = MakeSAMSessionCreateLogLine ("RAW DESTINATION=secret\nPASSWORD=x", true);
	assert (injected == "SAM: Session create, STYLE=unknown, id present");
	assert (injected.find ("secret") == std::string::npos);
	assert (injected.find ('\n') == std::string::npos);

	// The reply builders never include a secret operand in the fixed part;
	// the DESTINATION reply is formatted separately and is not logged.
	assert (std::string_view (SAM_AUTH_STATUS_I2P_ERROR).find ("PASSWORD") == std::string_view::npos);
	assert (std::string_view (SAM_HANDSHAKE_NOVERSION) == "HELLO REPLY RESULT=NOVERSION\n");
}

void TestUnexpectedMessageLogLine ()
{
	// A control line that names no known command is never logged verbatim:
	// a tab-separated or mistyped SESSION CREATE still carries DESTINATION
	// (base64 private keys) and an AUTH line carries credentials.
	const std::string keys = "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAprivatekeymaterial";
	const std::string create = "SESSION\tCREATE\tid\tDESTINATION=" + keys;
	auto summary = MakeSAMUnexpectedMessageLogLine (create);
	assert (summary.find (keys) == std::string::npos);
	assert (summary.find ("DESTINATION") == std::string::npos);
	assert (summary.find ("SESSION") == std::string::npos);
	assert (summary.find ('\n') == std::string::npos);
	assert (summary.find ('\t') == std::string::npos);
	assert (summary == "SAM: Unexpected message, " + std::to_string (create.size ()) + " bytes, 4 field(s)");

	auto auth = MakeSAMUnexpectedMessageLogLine ("AUTH USER=alice PASSWORD=hunter2");
	assert (auth.find ("alice") == std::string::npos);
	assert (auth.find ("hunter2") == std::string::npos);
	assert (auth.find ("PASSWORD") == std::string::npos);

	// Control bytes are counted, never reproduced: a log line stays one
	// line whatever the client sent.
	auto escaped = MakeSAMUnexpectedMessageLogLine ("XYZ\x1b[31m");
	assert (escaped.find ('\x1b') == std::string::npos);
	assert (MakeSAMUnexpectedMessageLogLine ("") == "SAM: Unexpected message, 0 bytes, 0 field(s)");
	assert (MakeSAMUnexpectedMessageLogLine ("   ") == "SAM: Unexpected message, 3 bytes, 0 field(s)");
}

void TestSessionNameRule ()
{
	// The identifier is echoed in the quoted ID="..." field of SESSION
	// STATUS, so only names that cannot split that line are registered by
	// SESSION CREATE, SESSION ADD and SESSION REMOVE.
	assert (IsAcceptableSAMSessionName ("my-session_1"));
	assert (IsAcceptableSAMSessionName (""));
	assert (!IsAcceptableSAMSessionName ("a\"b"));
	assert (!IsAcceptableSAMSessionName ("a<b"));
	assert (!IsAcceptableSAMSessionName ("a>b"));
	assert (!IsAcceptableSAMSessionName ("a/b"));
	assert (!IsAcceptableSAMSessionName ("a'b"));
	// A C0 byte can survive the tab/space tokenizer inside a value.
	assert (!IsAcceptableSAMSessionName (std::string_view ("a\rb", 3)));
	assert (!IsAcceptableSAMSessionName (std::string_view ("a\nb", 3)));
}

void TestControlGrammar ()
{
	using Command = SAMControlCommand;
	std::string_view argument;

	assert (ParseSAMControlCommand ("PING", argument) == Command::eSAMControlCommandPing);
	assert (argument.empty ());
	assert (ParseSAMControlCommand ("PING 123", argument) == Command::eSAMControlCommandPing);
	assert (argument == "123");
	assert (ParseSAMControlCommand ("ping 123", argument) == Command::eSAMControlCommandPing);
	assert (argument == "123");
	assert (ParseSAMControlCommand ("PiNg  1 2", argument) == Command::eSAMControlCommandPing);
	assert (argument == " 1 2");

	assert (ParseSAMControlCommand ("PONG", argument) == Command::eSAMControlCommandPong);
	assert (argument.empty ());
	assert (ParseSAMControlCommand ("pong 42", argument) == Command::eSAMControlCommandPong);
	assert (argument == "42");

	assert (ParseSAMControlCommand ("HELP", argument) == Command::eSAMControlCommandHelp);
	assert (ParseSAMControlCommand ("help me", argument) == Command::eSAMControlCommandHelp);
	assert (ParseSAMControlCommand ("QUIT", argument) == Command::eSAMControlCommandQuit);
	assert (ParseSAMControlCommand ("quit now", argument) == Command::eSAMControlCommandQuit);
	assert (ParseSAMControlCommand ("STOP", argument) == Command::eSAMControlCommandStop);
	assert (ParseSAMControlCommand ("EXIT", argument) == Command::eSAMControlCommandExit);
	assert (ParseSAMControlCommand ("exit", argument) == Command::eSAMControlCommandExit);

	// AUTH is a one-word control command, with or without a credential
	// argument. The argument is never logged.
	assert (ParseSAMControlCommand ("AUTH", argument) == Command::eSAMControlCommandAuth);
	assert (argument.empty ());
	assert (ParseSAMControlCommand ("auth USER=x PASSWORD=y", argument) == Command::eSAMControlCommandAuth);
	assert (argument == "USER=x PASSWORD=y");
	// openi2pd deliberately refuses every AUTH command fail-closed, while
	// Java 2.14.1 implements AUTH ENABLE/DISABLE/ADD/REMOVE. The first token
	// still wins over the subcommand in the local parser.
	assert (ParseSAMControlCommand ("AUTH ENABLE", argument) == Command::eSAMControlCommandAuth);
	assert (argument == "ENABLE");
	assert (ParseSAMControlCommand ("AUTH ADD USER=alice PASSWORD=hunter2", argument)
		== Command::eSAMControlCommandAuth);
	assert (argument == "ADD USER=alice PASSWORD=hunter2");

	// Two-word SAM commands are not control commands, and a lone unknown
	// word
	// is reported without dropping the session.
	assert (ParseSAMControlCommand ("SESSION CREATE STYLE=STREAM", argument) == Command::eSAMControlCommandNone);
	assert (ParseSAMControlCommand ("STREAM CONNECT ID=x", argument) == Command::eSAMControlCommandNone);
	assert (ParseSAMControlCommand ("PINGX", argument) == Command::eSAMControlCommandUnknown);
	assert (ParseSAMControlCommand ("", argument) == Command::eSAMControlCommandUnknown);
}

void TestControlReplies ()
{
	using Command = SAMControlCommand;

	// Bare PING works and has no trailing space, like
	// execPingMessage(null).
	assert (MakeSAMControlReply (Command::eSAMControlCommandPing, "PING", "") == "PONG\n");
	assert (MakeSAMControlReply (Command::eSAMControlCommandPing, "ping", "123") == "PONG 123\n");
	assert (MakeSAMControlReply (Command::eSAMControlCommandPing, "PING", " a b") == "PONG  a b\n");

	// PONG is silent and must not close the session.
	assert (MakeSAMControlReply (Command::eSAMControlCommandPong, "PONG", "123").empty ());
	assert (MakeSAMControlReply (Command::eSAMControlCommandNone, "SESSION", "").empty ());

	// HELP keeps the session open.
	assert (MakeSAMControlReply (Command::eSAMControlCommandHelp, "HELP", "")
		== "HELP STATUS RESULT=OK MESSAGE=https://i2p.net/en/docs/api/samv3\n");

	// QUIT/STOP/EXIT are acknowledged and then close the control socket.
	assert (MakeSAMControlReply (Command::eSAMControlCommandQuit, "quit", "") == "QUIT STATUS RESULT=OK MESSAGE=bye\n");
	assert (MakeSAMControlReply (Command::eSAMControlCommandStop, "STOP", "") == "STOP STATUS RESULT=OK MESSAGE=bye\n");
	assert (MakeSAMControlReply (Command::eSAMControlCommandExit, "exit", "") == "EXIT STATUS RESULT=OK MESSAGE=bye\n");

	// A single unknown word is answered with an error but keeps the
	// session.
	assert (MakeSAMControlReply (Command::eSAMControlCommandUnknown, "foo", "")
		== "FOO STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
		   "for help\"\n");

	// AUTH is refused without closing the connection, and the reply never
	// echoes the credential argument.
	assert (MakeSAMControlReply (Command::eSAMControlCommandAuth, "AUTH", "USER=x PASSWORD=y")
		== std::string (SAM_AUTH_STATUS_I2P_ERROR));
	assert (MakeSAMControlReply (Command::eSAMControlCommandAuth, "auth", "").find ("PASSWORD") == std::string::npos);
	const auto authAdd
		= MakeSAMControlReply (Command::eSAMControlCommandAuth, "AUTH", "ADD USER=alice PASSWORD=hunter2");
	assert (authAdd == std::string (SAM_AUTH_STATUS_I2P_ERROR));
	assert (authAdd.find ("alice") == std::string::npos && authAdd.find ("hunter2") == std::string::npos);
}

void TestUnknownCommandReplies ()
{
	// Domain token validation keeps arbitrary operands and control bytes
	// out of replies.
	assert (IsValidSAMDomainToken ("FOO"));
	assert (IsValidSAMDomainToken ("dest_-1"));
	assert (IsValidSAMDomainToken (std::string (SAM_MAX_DOMAIN_TOKEN_LENGTH, 'A')));
	assert (!IsValidSAMDomainToken (""));
	assert (!IsValidSAMDomainToken ("1ABC"));
	assert (!IsValidSAMDomainToken (std::string (SAM_MAX_DOMAIN_TOKEN_LENGTH + 1, 'A')));
	std::string controlled = "evil";
	controlled.push_back ('\x1b');
	controlled += "word";
	assert (!IsValidSAMDomainToken (controlled));
	assert (!IsValidSAMDomainToken ("A B"));
	assert (!IsValidSAMDomainToken ("A=B"));

	// Unknown domain with an opcode: Java SAMv3Handler replies with
	// unsupported command and keeps the connection open.
	const std::string unknown = MakeSAMUnknownCommandReply ("bogus op DESTINATION=privatekeymaterial PASSWORD=hunter2");
	assert (unknown == "BOGUS STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
	assert (unknown.find ("privatekeymaterial") == std::string::npos);
	assert (unknown.find ("PASSWORD") == std::string::npos);
	assert (unknown.find ("hunter2") == std::string::npos);

	// Missing subcommand, including a line with trailing spaces.
	assert (MakeSAMUnknownCommandReply ("SESSION")
		== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
		   "for help\"\n");
	assert (MakeSAMUnknownCommandReply ("SESSION   ")
		== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
		   "for help\"\n");
	assert (MakeSAMUnknownCommandReply ("stReam ")
		== "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
		   "for help\"\n");

	// Invalid control bytes and oversized tokens use the sanitized
	// placeholder and still produce a bounded line.
	const std::string invalid = MakeSAMUnknownCommandReply (controlled + " op SECRET=value");
	assert (invalid == "SAM STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
	assert (invalid.find ('\x1b') == std::string::npos);
	assert (invalid.find ("SECRET") == std::string::npos);
	const std::string oversized = std::string (128, 'A') + " op SECRET=value";
	const std::string bounded = MakeSAMUnknownCommandReply (oversized);
	assert (bounded == "SAM STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
	assert (bounded.size () < 128);
	assert (bounded.find ("AAAA") == std::string::npos);
	assert (bounded.find ("SECRET") == std::string::npos);
	assert (bounded.find ('\n') == bounded.size () - 1);

	// One-word unknown commands keep their original message and now share
	// the domain sanitization.
	const auto oneWord
		= MakeSAMControlReply (SAMControlCommand::eSAMControlCommandUnknown, std::string ("bad\x1bword", 8), "");
	assert (oneWord
		== "SAM STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
		   "for help\"\n");
	assert (oneWord.find ('\x1b') == std::string::npos);
}

void TestSessionProbe ()
{
	using Probe = SAMSessionProbe;
	constexpr auto session = SAMSocketType::eSAMSocketTypeSession;
	assert (!Probe::Enabled (0, SAM_VERSION_33, session));
	assert (!Probe::Enabled (180, MAKE_SAM_VERSION_NUMBER (3, 1), session));
	assert (Probe::Enabled (180, SAM_VERSION_32, session));
	assert (Probe::Enabled (180, SAM_VERSION_33, session));
	assert (!Probe::Enabled (180, SAM_VERSION_33, SAMSocketType::eSAMSocketTypeStream));
	assert (!Probe::Enabled (180, SAM_VERSION_33, SAMSocketType::eSAMSocketTypeUnknown));
	assert (!Probe::Enabled (180, SAM_VERSION_33, SAMSocketType::eSAMSocketTypeTerminated));
	Probe probe;
	const auto now = Probe::Clock::time_point { };
	const auto limit = now + std::chrono::seconds (180);
	assert (!probe.Accept ("", now));
	assert (probe.Begin (limit));
	const auto first = probe.expected;
	assert (!probe.Begin (limit + std::chrono::seconds (1)));
	assert (probe.expires == limit);
	assert (!probe.Accept ("wrong", now));
	assert (probe.Accept (first, now));
	assert (!probe.Accept (first, now));
	assert (probe.Begin (limit));
	assert (!probe.Accept (first, now));
	const auto second = probe.expected;
	assert (second != first && !probe.Accept (second, limit));
	assert (probe.expected == second);
}

void TestNamingOptions ()
{
	i2p::util::Mapping properties;
	assert (properties.Insert ("service", "a\\b\"c\r\nd\t"));
	assert (properties.Insert ("a", "metadata"));
	assert (properties.Insert ("=feed", "metadata"));
	assert (properties.Insert ("i2cp.password", "private"));
	assert (properties.Insert ("bad key", "invalid"));
	assert (properties.Insert ("bad\nline", "invalid"));
	const std::string plain = "NAMING REPLY RESULT=OK NAME=test.i2p VALUE=abcd";
	assert (MakeSAMNamingReply ("test.i2p", "abcd") == plain + "\n");
	assert (MakeSAMNamingReply ("test.i2p", "abcd", &properties) == plain + " OPTION:service=\"a\\\\b\\\"c  d \"\n");
	assert (
		MakeSAMNamingReply ("abc.B32.I2P", "abcd", &properties).find (" OPTION:a=\"metadata\"") != std::string::npos);
	assert (MakeSAMNamingReply ("abc\nPING", "abcd") == "NAMING REPLY RESULT=INVALID_KEY NAME=\"\"\n");
	assert (MakeSAMNamingReply ("test.i2p", { }, &properties) == "NAMING REPLY RESULT=KEY_NOT_FOUND NAME=test.i2p\n");
	i2p::util::Mapping large;
	for (int i = 0; i < 128; ++i) assert (large.Insert (std::to_string (i), std::string (255, '\\')));
	assert (MakeSAMNamingReply ("test.i2p", "abcd", &large) == "NAMING REPLY RESULT=I2P_ERROR NAME=\"\"\n");
}

void TestSendCommandDetection ()
{
	assert (IsSAMSendCommand ("DATAGRAM SEND DESTINATION=abc SIZE=1"));
	assert (IsSAMSendCommand ("RAW SEND DESTINATION=abc SIZE=1"));
	assert (IsSAMSendCommand ("DATAGRAM SEND"));
	assert (IsSAMSendCommand ("DATAGRAM  SEND SIZE=1"));
	assert (!IsSAMSendCommand ("DATAGRAM SENDX SIZE=1"));
	assert (!IsSAMSendCommand ("DATAGRAM SENDS SIZE=1"));
	assert (!IsSAMSendCommand ("SESSION CREATE STYLE=RAW"));
}

void TestExactParameterGrammar ()
{
	// I2CP/streaming keys keep their case-sensitive spelling while the closed
	// SAM parameter names remain case-insensitive.
	auto options = ParseSAMParams ("i2cp.leaseSetEncType=6,4 crypto.tagsToSend=125 clientMessageTimeout=750 "
								   "shouldBundleReplyInfo=false SECRET_TOKEN=value");
	assert (!options.duplicate && !options.malformed && !options.malformedQuote);
	assert (options.values["i2cp.leaseSetEncType"] == "6,4");
	assert (!options.values.Contains ("I2CP.LEASESETENCTYPE"));
	assert (options.values["crypto.tagsToSend"] == "125");
	assert (options.values["clientMessageTimeout"] == "750");
	assert (*FindSAMOption (options.values, "CLIENTMESSAGETIMEOUT") == "750");
	assert (options.values.Contains ("SECRET_TOKEN"));

	// Tabs, backspaces and form feeds separate fields and CR is ignored;
	// escaped separators and quotes are literal; empty and bare values
	// are "true".
	auto grammar = ParseSAMParams ("STYLE=RAW\tID=\"a b\" NAME=\"x\\\"y\\\\z\" PATH=a\\ b EMPTY= BARE \r\n"
								   "FROM_PORT=7");
	assert (!grammar.duplicate && !grammar.malformed && !grammar.malformedQuote);
	assert (grammar.values["STYLE"] == "RAW");
	assert (grammar.values["ID"] == "a b");
	assert (grammar.values["NAME"] == "x\"y\\z");
	assert (grammar.values["PATH"] == "a b");
	assert (grammar.values["EMPTY"] == SAM_VALUE_TRUE);
	assert (grammar.values["BARE"] == SAM_VALUE_TRUE);
	assert (grammar.values["FROM_PORT"] == "7");

	// A tab, backspace or form feed after a bare token starts a separate
	// bare field instead of appending to the previous value.
	auto separated = ParseSAMParams ("STYLE\tRAW\bBARE\fSECOND \r\nTHIRD\r\n");
	assert (!separated.duplicate && !separated.malformed && !separated.malformedQuote);
	assert (separated.values["STYLE"] == SAM_VALUE_TRUE);
	assert (separated.values["RAW"] == SAM_VALUE_TRUE);
	assert (separated.values["BARE"] == SAM_VALUE_TRUE);
	assert (separated.values["SECOND"] == SAM_VALUE_TRUE);
	assert (separated.values["THIRD"] == SAM_VALUE_TRUE);

	// Malformed lists are reported instead of accepting a truncated value.
	assert (ParseSAMParams ("ID=\"unterminated").malformedQuote);
	assert (ParseSAMParams ("ID=\"unterminated").malformed);
	assert (ParseSAMParams ("ID=\"a\"junk").malformedQuote);
	assert (ParseSAMParams ("=value").malformed);
	assert (ParseSAMParams ("ID=value\\").malformed);
	assert (!ParseSAMParams ("ID=\"a b\" SIZE=3").malformed);

	auto tokens = ParseSAMCommandTokens ("\tSESSION\t  CREATE \t ID=x");
	assert (tokens.first == "SESSION" && tokens.second == "CREATE");
	assert (tokens.params == "ID=x");
	auto pingTokens = ParseSAMCommandTokens ("SESSION");
	assert (pingTokens.first == "SESSION" && pingTokens.second.empty ());

	std::string_view argument;
	assert (ParseSAMControlCommand ("PING\t123", argument) == SAMControlCommand::eSAMControlCommandPing);
	assert (argument == "123");
	assert (ParseSAMControlCommand ("PING  a\tb", argument) == SAMControlCommand::eSAMControlCommandPing);
	assert (argument == " a\tb");

	// Quoted SIZE values and tab separators frame the SEND payload, and a
	// SIZE= token inside another quoted parameter cannot spoof the length.
	SAMFrame frame;
	const std::string quoted = "RAW SEND DESTINATION=\"SIZE=99\" SIZE=\"3\"\nxyz";
	assert (GetSAMNextFrame (quoted, SAM_RAW_SEND_MAX_SIZE, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 3 && frame.frameLength == quoted.size ());
	const std::string spoofed = "RAW SEND DESTINATION=\" SIZE=9 \" SIZE=3\nxyz";
	assert (GetSAMNextFrame (spoofed, SAM_RAW_SEND_MAX_SIZE, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 3 && frame.frameLength == spoofed.size ());
	const std::string tabbed = "RAW\tSEND\tSIZE=3\nxyz";
	assert (GetSAMNextFrame (tabbed, SAM_RAW_SEND_MAX_SIZE, frame) == SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 3 && frame.frameLength == tabbed.size ());
	assert (GetSAMNextFrame ("RAW SEND SIZE=1 SIZE=2\nx", SAM_RAW_SEND_MAX_SIZE, frame)
		== SAMFrameStatus::eSAMFrameComplete);
	assert (frame.payloadLength == 0);
}

void TestDestinationAndOfflineParsing ()
{
	using i2p::data::ByteStreamToBase64;
	using i2p::data::IdentityEx;
	using i2p::data::PrivateKeys;

	auto keys = PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const std::string normal = keys.ToBase64 ();
	PrivateKeys parsed;
	assert (ParseSAMPrivateDestination (normal, parsed));
	assert (parsed.GetPublic () && parsed.GetPublic ()->GetIdentHash () == keys.GetPublic ()->GetIdentHash ());
	assert (!parsed.IsOfflineSignature ());

	// Trailing bytes after a valid key file are rejected.
	std::vector<uint8_t> raw (keys.GetFullLen ());
	assert (keys.ToBuffer (raw.data (), raw.size ()) == raw.size ());
	raw.push_back (0x42);
	const std::string trailing = ByteStreamToBase64 (raw.data (), raw.size ());
	assert (!ParseSAMPrivateDestination (trailing, parsed));
	assert (!ParseSAMPrivateDestination (normal.substr (0, normal.size () - 4), parsed));
	assert (!ParseSAMPrivateDestination ("not-base64", parsed));

	// An offline-signed destination round-trips with its delegation intact;
	// an expired delegation is refused during parsing.
	auto offline = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, UINT32_MAX);
	assert (offline.IsOfflineSignature ());
	PrivateKeys parsedOffline;
	assert (ParseSAMPrivateDestination (offline.ToBase64 (), parsedOffline));
	assert (parsedOffline.IsOfflineSignature ());
	assert (parsedOffline.GetOfflineSignature () == offline.GetOfflineSignature ());
	assert (parsedOffline.GetPublic ()->GetIdentHash () == offline.GetPublic ()->GetIdentHash ());
	auto expired = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, 1);
	assert (expired.IsOfflineSignature ());
	assert (!ParseSAMPrivateDestination (expired.ToBase64 (), parsedOffline));

	// Public Destination parsing also requires exact consumption.
	IdentityEx identity;
	const std::string publicDest = keys.GetPublic ()->ToBase64 ();
	assert (ParseSAMDestinationIdentity (publicDest, identity));
	assert (identity.GetIdentHash () == keys.GetPublic ()->GetIdentHash ());
	std::vector<uint8_t> identityRaw (keys.GetPublic ()->GetFullLen ());
	assert (keys.GetPublic ()->ToBuffer (identityRaw.data (), identityRaw.size ()) == identityRaw.size ());
	identityRaw.push_back (0);
	assert (!ParseSAMDestinationIdentity (ByteStreamToBase64 (identityRaw.data (), identityRaw.size ()), identity));
}

void TestBlindingInfoResolution ()
{
	using i2p::data::BlindedPublicKey;
	ClearI2CPBlindingInfos ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto identity = keys.GetPublic ();
	BlindedPublicKey blinded (identity, true);
	assert (blinded.IsValid () && blinded.RequiresClientAuth ());
	BlindedPublicKey decoded (blinded.ToB33 ());
	assert (decoded.IsValid () && decoded.RequiresClientAuth ());

	// Missing client-auth material fails closed for a b33 that requires it.
	std::vector<uint8_t> secret (1, 1);
	assert (!ResolveSAMBlindedAuthSecret (decoded, secret));
	assert (secret.empty ());

	// The destination helper also preserves a secret-bound b33 and
	// returns the separate 32-byte auth secret. The full-resolve path
	// fails closed until both obligations are registered and satisfied.
	{
		const std::string rawSecret = "sam-helper-secret";
		BlindedPublicKey bound (identity, rawSecret, true);
		assert (bound.IsValid () && bound.RequiresSecret () && bound.HasSecret ());
		BlindedPublicKey parsedBound (bound.ToB33 (), rawSecret);
		assert (parsedBound.IsValid () && parsedBound.RequiresSecret () && parsedBound.HasSecret ());
		std::shared_ptr<const BlindedPublicKey> target = std::make_shared<BlindedPublicKey> (parsedBound);
		std::vector<uint8_t> auth (1, 1);
		assert (!ResolveSAMBlindedDestination (target, auth));
		assert (target && target->HasSecret ());
		assert (auth.empty ());

		I2CPBlindingInfo boundInfo;
		boundInfo.endpointType = eI2CPBlindingEndpointDestination;
		boundInfo.identity = identity;
		boundInfo.signingKeyType = identity->GetSigningKeyType ();
		boundInfo.signingKey.assign (identity->GetSigningPublicKeyBuffer (),
			identity->GetSigningPublicKeyBuffer () + identity->GetSigningPublicKeyLen ());
		boundInfo.authType = eI2CPBlindingAuthDH;
		boundInfo.authPrivateKey.assign (32, 0x5a);
		StoreI2CPBlindingInfo (boundInfo);
		assert (ResolveSAMBlindedDestination (target, auth));
		assert (target && target->HasSecret ());
		assert (auth.size () == 32 && auth == boundInfo.authPrivateKey);
		ClearI2CPBlindingInfos ();
	}

	// A registered 32-byte DH/PSK secret is returned for the matching b33.
	I2CPBlindingInfo info;
	info.endpointType = eI2CPBlindingEndpointDestination;
	info.identity = identity;
	info.signingKeyType = identity->GetSigningKeyType ();
	info.signingKey.assign (identity->GetSigningPublicKeyBuffer (),
		identity->GetSigningPublicKeyBuffer () + identity->GetSigningPublicKeyLen ());
	info.authType = eI2CPBlindingAuthDH;
	info.authPrivateKey.assign (32, 0x5a);
	StoreI2CPBlindingInfo (info);
	assert (ResolveSAMBlindedAuthSecret (decoded, secret));
	assert (secret.size () == 32 && secret == info.authPrivateKey);

	const std::vector<uint8_t> expected = info.authPrivateKey;
	info.WipeSecrets ();
	assert (expected != info.authPrivateKey);
	ClearI2CPBlindingInfos ();
	assert (!ResolveSAMBlindedAuthSecret (decoded, secret));
}
} // namespace

int main ()
{
	i2p::config::Init ();
	if (!i2p::crypto::InitCrypto (false)) return 1;
	auto cryptoCleanup = i2p::modern::ScopeExit ([] { i2p::crypto::TerminateCrypto (); });
	TestSingleAndPipelinedLines ();
	TestSendFraming ();
	TestBufferLimits ();
	TestParameterLookup ();
	TestBooleanParameters ();
	TestDuplicateParameter ();
	TestHandshakeNegotiation ();
	TestHandshakePrecedesCommands ();
	TestSecretRedaction ();
	TestUnexpectedMessageLogLine ();
	TestSessionNameRule ();
	TestControlGrammar ();
	TestControlReplies ();
	TestUnknownCommandReplies ();
	TestSessionProbe ();
	TestNamingOptions ();
	TestSendCommandDetection ();
	TestExactParameterGrammar ();
	TestDestinationAndOfflineParsing ();
	TestBlindingInfoResolution ();
	return 0;
}
