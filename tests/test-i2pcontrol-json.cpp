/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2pcontrol json.
 *
 * Regression for I2PControl HTTP framing and the request envelope:
 * request-id typing, string escaping (including a SAM nickname that
 * tries to inject a member), the documented JSON-RPC error codes and
 * the bandwidth operand parser. No socket, certificate, router or
 * daemon is created.
 *
 */

#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include <boost/property_tree/json_parser.hpp>

#include "../daemon/I2PControlHandlers.h"

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}

namespace json = i2p::client::json;
using i2p::client::BandwidthLimitResult;
using i2p::client::ControlHostValidation;
using i2p::client::I2P_CONTROL_ERROR_API_UNSPECIFIED;
using i2p::client::I2P_CONTROL_ERROR_API_UNSUPPORTED;
using i2p::client::I2P_CONTROL_ERROR_EXPIRED_TOKEN;
using i2p::client::I2P_CONTROL_ERROR_INTERNAL;
using i2p::client::I2P_CONTROL_ERROR_INVALID_PARAMS;
using i2p::client::I2P_CONTROL_ERROR_INVALID_PASSWORD;
using i2p::client::I2P_CONTROL_ERROR_INVALID_REQUEST;
using i2p::client::I2P_CONTROL_ERROR_METHOD_NOT_FOUND;
using i2p::client::I2P_CONTROL_ERROR_NO_TOKEN;
using i2p::client::I2P_CONTROL_ERROR_PARSE;
using i2p::client::I2P_CONTROL_ERROR_RATE_LIMITED;
using i2p::client::I2P_CONTROL_ERROR_UNKNOWN_TOKEN;
using i2p::client::I2P_CONTROL_MAX_BANDWIDTH_LIMIT;
using i2p::client::I2P_CONTROL_SUPPORTED_API;
using i2p::client::IsAllowedControlHost;
using i2p::client::ParseBandwidthLimit;
using i2p::client::ParseUnsignedDecimal;
using i2p::client::ValidateControlRequestHost;

// The reply is only accepted when it is real JSON.
bool Parses (const std::string & document, boost::property_tree::ptree * result = nullptr)
{
	std::istringstream stream (document);
	boost::property_tree::ptree tree;
	try
	{
		boost::property_tree::read_json (stream, tree);
	}
	catch (const std::exception &)
	{
		return false;
	}
	if (result) *result = tree;
	return true;
}

void CheckIdKind (std::string_view document, json::JSONIdKind expected, const std::string & what)
{
	const auto id = json::ParseRequestId (document);
	Check (id.kind == expected, what);
}

void CheckBandwidth (std::string_view operand, BandwidthLimitResult expected, const std::string & what)
{
	unsigned limit = 12345;
	const auto result = ParseBandwidthLimit (operand, limit);
	Check (result == expected, what);
	if (result == BandwidthLimitResult::Ok) Check (limit <= I2P_CONTROL_MAX_BANDWIDTH_LIMIT, what + " (in range)");
}

// Builds the same error object the dispatcher emits.
std::string BuildError (const std::string & id, int code, std::string_view message)
{
	return json::MakeErrorResponse (id, code, message);
}
}

int main ()
{
	{
		using History = i2p::transport::TrafficHistory;
		History history;
		boost::property_tree::ptree args;
		args.put ("Stat", "bw.sendRate");
		args.put ("Period", 60000);
		Check (i2p::client::ControlRate (args, history) == 0.0, "Empty rate");
		args.put ("Token", "authenticated-token");
		Check (i2p::client::ControlRate (args, history) == 0.0, "Extra Token operand ignored");
		args.erase ("Token");
		{
			boost::property_tree::ptree missingPeriod;
			missingPeriod.put ("Stat", "bw.sendRate");
			Check (!i2p::client::ControlRate (missingPeriod, history), "Missing Period rejected");
			boost::property_tree::ptree missingStat;
			missingStat.put ("Period", 60000);
			Check (!i2p::client::ControlRate (missingStat, history), "Missing Stat rejected");
		}
		for (int tick = 0; tick <= 60; ++tick)
		{
			history.ObserveTunnel (tick % 2 ? 2000 : 3000);
			history.Sample ({ 0, static_cast<uint64_t> (tick * 5), 0 },
				History::Clock::time_point { } + std::chrono::seconds (tick), 9, { });
		}
		Check (i2p::client::ControlRate (args, history) == 5.0, "Average bytes per second");
		args.put ("Stat", "tunnel.testSuccessTime");
		Check (i2p::client::ControlRate (args, history) == 2.5, "Average successful round trip");
		args.put ("Stat", "netDb.queueAge");
		Check (i2p::client::ControlRate (args, history) == 9.0, "Average observed queue age");
		args.put ("Stat", "tunnel.queueAge");
		Check (i2p::client::ControlRate (args, history) == 0.0, "No queue sample");
		args.put ("Period", -1);
		Check (!i2p::client::ControlRate (args, history), "Reject unsupported rate period");
		args.put ("Period", 60000);
		args.put ("Stat", "custom");
		Check (!i2p::client::ControlRate (args, history), "Reject unknown statistic");
		args.add ("Stat", "bw.recvRate");
		Check (!i2p::client::ControlRate (args, history), "Reject duplicate statistic");
	}
	// --- request id typing
	// -------------------------------------------------
	{
		auto id = json::ParseRequestId (R"({"id":1,"method":"Echo","params":{}})");
		Check (id.kind == json::JSONIdKind::Integer, "integer id is an integer");
		Check (id.value == "1", "integer id keeps its literal");

		id = json::ParseRequestId ("{ \"method\" : \"Echo\" ,\n \"id\" : 42 }");
		Check (id.kind == json::JSONIdKind::Integer && id.value == "42", "integer id after other members");

		id = json::ParseRequestId (R"({"id":"abc"})");
		Check (id.kind == json::JSONIdKind::String && id.value == "abc", "string id");

		id = json::ParseRequestId (R"({"id":""})");
		Check (id.kind == json::JSONIdKind::String && id.value.empty (), "empty string id");

		// The hostile id must be decoded, escaped and re-emitted as one
		// string.
		id = json::ParseRequestId (R"({"id":"\",\"x\":1","method":"Echo"})");
		Check (id.kind == json::JSONIdKind::String, "hostile id is a string");
		Check (id.value == "\",\"x\":1", "hostile id is decoded, not split");
		{
			const auto quoted = json::Quote (id.value);
			const std::string document = "{\"id\":" + quoted + ",\"result\":{},\"jsonrpc\":\"2.0\"}";
			boost::property_tree::ptree parsed;
			Check (Parses (document, &parsed), "hostile string id produces valid JSON");
			Check (parsed.get_child ("id").data () == "\",\"x\":1", "hostile string id round-trips");
			Check (!parsed.get_child_optional ("x"), "hostile string id injects no member");
		}

		id = json::ParseRequestId (R"({"id":"\u00e9"})");
		Check (id.kind == json::JSONIdKind::String && id.value == "\xc3\xa9", "unicode escape id");

		id = json::ParseRequestId (R"({"id":"\ud83d\ude00"})");
		Check (id.kind == json::JSONIdKind::String && id.value == "\xf0\x9f\x98\x80", "surrogate pair id");

		CheckIdKind (R"({"id":true})", json::JSONIdKind::Boolean, "boolean id");
		CheckIdKind (R"({"id":false})", json::JSONIdKind::Boolean, "false id");
		CheckIdKind (R"({"id":null})", json::JSONIdKind::Null, "null id");
		CheckIdKind (R"({"id":1.5})", json::JSONIdKind::Float, "float id");
		CheckIdKind (R"({"id":1e3})", json::JSONIdKind::Float, "exponent id");
		CheckIdKind (R"({"id":[1,2]})", json::JSONIdKind::Structured, "array id");
		CheckIdKind (R"({"id":{"a":1}})", json::JSONIdKind::Structured, "object id");
		CheckIdKind (R"({"method":"Echo"})", json::JSONIdKind::Missing, "missing id");
		CheckIdKind (R"([1,2,3])", json::JSONIdKind::Missing, "non-object request");
		CheckIdKind (R"({"id":})", json::JSONIdKind::Invalid, "malformed id value");
		CheckIdKind (R"({"id":1,})", json::JSONIdKind::Invalid, "trailing comma request");

		Check (json::IsCompleteJsonDocument (R"({"id":1,"method":"Echo"})"), "complete JSON object");
		Check (json::IsCompleteJsonDocument ("  [1,2,3]\r\n"), "complete JSON array with whitespace");
		Check (!json::IsCompleteJsonDocument (R"({"id":1,"method":"Echo")"), "truncated JSON object");
		Check (!json::IsCompleteJsonDocument (R"({"id":"a\"})"), "unterminated escaped JSON string");
		Check (!json::IsCompleteJsonDocument (R"(not-json)"), "non-JSON text is not complete");
		Check (json::IsCompleteJsonDocument (R"({"id":"a\"}b"})"), "escaped quote inside complete object");

		std::string formatted;
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":true})"), formatted) && formatted == "true",
			"boolean true id is echoed");
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":false})"), formatted)
				&& formatted == "false",
			"boolean false id is echoed");
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":null})"), formatted)
				&& formatted == "null",
			"null id is echoed");
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":1.5})"), formatted) && formatted == "1.5",
			"float id is echoed");
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":1e3})"), formatted) && formatted == "1e3",
			"exponent id is echoed");
		Check (json::FormatControlRequestId (json::ParseRequestId (R"({"id":"a\"b"})"), formatted)
				&& formatted == "\"a\\\"b\"",
			"string id remains escaped");
		Check (!json::FormatControlRequestId (json::ParseRequestId (R"({"id":[1]})"), formatted),
			"array id rejected");
		Check (!json::FormatControlRequestId (json::ParseRequestId (R"({"id":{"a":1}})"), formatted),
			"object id rejected");
		Check (!json::FormatControlRequestId (json::ParseRequestId (R"({"method":"Echo"})"), formatted),
			"missing id rejected");
		Check (!json::FormatControlRequestId (json::ParseRequestId (R"({"id":})"), formatted),
			"malformed id rejected");

		auto envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":{"Echo":"x"}})");
		Check (envelope.id.kind == json::JSONIdKind::Integer, "envelope keeps integer id");
		Check (envelope.params == json::JSONParamsKind::Object, "named params object classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":[]})");
		Check (envelope.params == json::JSONParamsKind::Array, "positional params array classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":"x"})");
		Check (envelope.params == json::JSONParamsKind::Scalar, "scalar params classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":1})");
		Check (envelope.params == json::JSONParamsKind::Scalar, "numeric params classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":null})");
		Check (envelope.params == json::JSONParamsKind::Scalar, "null params classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo"})");
		Check (envelope.params == json::JSONParamsKind::Missing, "missing params classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":{},"params":{}})");
		Check (envelope.params == json::JSONParamsKind::Duplicate, "duplicate params classified");
		envelope = json::ParseRequestEnvelope (R"({"id":1,"method":"Echo","params":{}})");
		Check (envelope.id.kind == json::JSONIdKind::Integer, "params scan preserves id");

		envelope = json::ParseRequestEnvelope (
			R"({"id":1,"method":"I2PControl","params":{"Token":"t","i2pcontrol.password":null}})");
		Check (envelope.params == json::JSONParamsKind::Object, "I2PControl params object");
		Check (json::HasNullControlParameter (envelope, "i2pcontrol.password"),
			"literal null password recorded as query");
		envelope = json::ParseRequestEnvelope (
			R"({"id":1,"method":"I2PControl","params":{"Token":"t","i2pcontrol.password":"null"}})");
		Check (!json::HasNullControlParameter (envelope, "i2pcontrol.password"),
			"string null password is not a literal null query");
		envelope = json::ParseRequestEnvelope (
			R"({"id":1,"method":"I2PControl","params":{"i2pcontrol.password":{"x":null}}})");
		Check (!json::HasNullControlParameter (envelope, "i2pcontrol.password"),
			"nested null does not make password member null");
		envelope = json::ParseRequestEnvelope (
			R"({"id":1,"method":"I2PControl","params":{"Token":null,"i2pcontrol.password":"new"}})");
		Check (json::HasNullControlParameter (envelope, "Token"), "null token recorded separately");
		Check (!json::HasNullControlParameter (envelope, "i2pcontrol.password"),
			"string password remains an update candidate");
	}

	// --- string escaping
	// ---------------------------------------------------
	{
		std::string quoted;
		Check (json::AppendQuoted (quoted, std::string_view ("a\"b\\c\nd\te")), "escaping valid UTF-8");
		Check (quoted == "\"a\\\"b\\\\c\\nd\\te\"", "quote, backslash, newline and tab are escaped");
		Check (Parses ("{\"v\":" + quoted + "}"), "escaped string is valid JSON");

		quoted.clear ();
		Check (json::AppendQuoted (quoted, std::string_view ("\x01\x1f", 2)), "escaping control bytes");
		Check (quoted == "\"\\u0001\\u001f\"", "control bytes use \\u00XX");

		quoted.clear ();
		Check (json::AppendQuoted (quoted, std::string_view ("caf\xc3\xa9", 5)), "escaping multi-byte UTF-8");
		Check (quoted == "\"caf\xc3\xa9\"", "valid UTF-8 passes through");

		// Invalid UTF-8 must never produce malformed JSON.
		Check (!json::AppendQuoted (quoted, std::string_view ("\xff", 1)), "lone 0xff rejected");
		Check (!json::AppendQuoted (quoted, std::string_view ("\xed\xa0\x80", 3)), "UTF-16 surrogate bytes rejected");
		Check (!json::AppendQuoted (quoted, std::string_view ("\xc0\xaf", 2)), "overlong form rejected");
		Check (json::Quote (std::string_view ("\xff", 1)) == "null", "invalid UTF-8 becomes null");

		// A SAM nickname is caller-supplied and is inserted as a value.
		const std::string nickname = "nick\",\"x\":1";
		const std::string document = "{\"name\":" + json::Quote (nickname) + "}";
		boost::property_tree::ptree parsed;
		Check (Parses (document, &parsed), "SAM nickname produces valid JSON");
		Check (parsed.get<std::string> ("name") == nickname, "SAM nickname round-trips");
		Check (!parsed.get_child_optional ("x"), "SAM nickname cannot inject a member");
	}

	// --- documented error codes
	// -------------------------------------------
	{
		// Values from the I2PControl API documentation; a client matches
		// them.
		Check (I2P_CONTROL_ERROR_PARSE == -32700, "parse error code");
		Check (I2P_CONTROL_ERROR_INVALID_REQUEST == -32600, "invalid request code");
		Check (I2P_CONTROL_ERROR_METHOD_NOT_FOUND == -32601, "method not found code");
		Check (I2P_CONTROL_ERROR_INVALID_PARAMS == -32602, "invalid params code");
		Check (I2P_CONTROL_ERROR_INTERNAL == -32603, "internal error code");
		Check (I2P_CONTROL_ERROR_INVALID_PASSWORD == -32001, "invalid password code");
		Check (I2P_CONTROL_ERROR_NO_TOKEN == -32002, "missing token code");
		Check (I2P_CONTROL_ERROR_UNKNOWN_TOKEN == -32003, "unknown token code");
		Check (I2P_CONTROL_ERROR_EXPIRED_TOKEN == -32004, "expired token code");
		Check (I2P_CONTROL_ERROR_API_UNSPECIFIED == -32005, "unspecified API code");
		Check (I2P_CONTROL_ERROR_API_UNSUPPORTED == -32006, "unsupported API code");
		Check (I2P_CONTROL_ERROR_RATE_LIMITED == -32007, "rate limited code");
		Check (I2P_CONTROL_SUPPORTED_API == 1, "supported API version");

		for (const auto code : { I2P_CONTROL_ERROR_PARSE, I2P_CONTROL_ERROR_INVALID_REQUEST,
				 I2P_CONTROL_ERROR_METHOD_NOT_FOUND, I2P_CONTROL_ERROR_INVALID_PARAMS, I2P_CONTROL_ERROR_INTERNAL,
				 I2P_CONTROL_ERROR_INVALID_PASSWORD, I2P_CONTROL_ERROR_NO_TOKEN, I2P_CONTROL_ERROR_RATE_LIMITED })
		{
			boost::property_tree::ptree parsed;
			Check (Parses (BuildError ("1", code, "quote \" inside"), &parsed), "error object is valid JSON");
			Check (parsed.get<int> ("error.code") == code, "error object carries the code");
			Check (parsed.get<std::string> ("error.message") == "quote \" inside", "error message round-trips");
			Check (parsed.get<int> ("API") == static_cast<int> (I2P_CONTROL_SUPPORTED_API),
				"error object carries API version");
			Check (!parsed.get_child_optional ("result"), "error object has no result");
		}
		const std::string resultDocument = json::MakeResultResponse ("7", "\"Result\":\"ok\"");
		boost::property_tree::ptree resultTree;
		Check (Parses (resultDocument, &resultTree), "result object is valid JSON");
		Check (resultTree.get<int> ("id") == 7, "result id preserved");
		Check (resultTree.get<std::string> ("result.Result") == "ok", "result member preserved");
		Check (resultTree.get<std::string> ("jsonrpc") == "2.0", "result jsonrpc version");
		Check (resultTree.get<int> ("API") == static_cast<int> (I2P_CONTROL_SUPPORTED_API),
			"result object carries API version");
	}

	{
		using i2p::client::ParseControlContentLength;
		const std::string prefix = "POST / HTTP/1.1\r\nHost: localhost\r\n";
		Check (ParseControlContentLength (prefix + "Content-Length: 0\r\n") == 0u, "zero length");
		Check (ParseControlContentLength (prefix + "coNTent-LENGTH:\t065536 \t\r\n") == 65536u, "maximum length");
		Check (!ParseControlContentLength (prefix), "missing length");
		for (const auto * value : { "", " \t", "-0", "+1", "1x", "1 2", "\v1", "65537", "18446744073709551616" })
			Check (!ParseControlContentLength (prefix + "Content-Length: " + value + "\r\n"), "invalid length");
		const auto framed = prefix + "Content-Length: 0\r\n";
		Check (!ParseControlContentLength (framed + "content-length: 0\r\n"), "duplicate zero length");
		Check (!ParseControlContentLength (framed + "Transfer-Encoding: chunked\r\n"), "conflicting framing");
		Check (!ParseControlContentLength (framed + "Content-Length : 1\r\n"), "space before colon");
		Check (!ParseControlContentLength (framed + "\t1\r\n"), "folded field");
	}

	// --- Host header DNS-rebinding guard
	// ------------------------------------
	{
		Check (IsAllowedControlHost ("localhost"), "localhost Host allowed");
		Check (IsAllowedControlHost ("LOCALHOST:7650"), "case-insensitive localhost with port allowed");
		Check (IsAllowedControlHost ("127.0.0.1:7650"), "IPv4 loopback Host allowed");
		Check (IsAllowedControlHost ("[::1]:7650"), "bracketed IPv6 Host allowed");
		Check (IsAllowedControlHost ("[::1]"), "bracketed IPv6 without port allowed");
		Check (!IsAllowedControlHost (""), "empty Host rejected");
		Check (!IsAllowedControlHost (" "), "blank Host rejected");
		Check (!IsAllowedControlHost ("evil.example:7650"), "arbitrary DNS Host rejected");
		Check (!IsAllowedControlHost ("localhost:0"), "zero Host port rejected");
		Check (!IsAllowedControlHost ("localhost:65536"), "overflow Host port rejected");
		Check (!IsAllowedControlHost ("localhost:"), "empty Host port rejected");
		Check (!IsAllowedControlHost ("localhost:abc"), "non-numeric Host port rejected");
		Check (!IsAllowedControlHost ("::1"), "unbracketed IPv6 Host rejected");
		Check (!IsAllowedControlHost ("[127.0.0.1]"), "bracketed IPv4 Host rejected");
		Check (!IsAllowedControlHost ("local host"), "space inside Host rejected");
		Check (!IsAllowedControlHost ("[::1]evil"), "trailing bracketed Host bytes rejected");

		const auto post = [](std::string_view headers) {
			return ValidateControlRequestHost (std::string ("POST / HTTP/1.1\r\n") + std::string (headers));
		};
		Check (post ("Host: localhost:7650\r\nContent-Length: 0\r\n\r\n") == ControlHostValidation::Allowed,
			"loopback Host accepted");
		Check (post ("Content-Length: 0\r\n\r\n") == ControlHostValidation::Missing, "HTTP/1.0 Host may be absent");
		Check (post ("Host: rebind.example:7650\r\nContent-Length: 0\r\n\r\n") == ControlHostValidation::Rejected,
			"DNS rebinding Host rejected");
		Check (post ("Host: localhost\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Rejected,
			"duplicate Host rejected");
		Check (post ("Host:\r\nContent-Length: 0\r\n\r\n") == ControlHostValidation::Rejected, "empty Host rejected");
		Check (post ("Host: localhost\r\nContent-Length: 0") == ControlHostValidation::Rejected,
			"incomplete header head rejected");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n")
				== ControlHostValidation::Allowed,
			"trimmed header head accepted");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n\r\n")
				== ControlHostValidation::Allowed,
			"full header head with blank terminator accepted");
		Check (ValidateControlRequestHost ("POST / HTTP/1.1\r\n\r\n") == ControlHostValidation::Missing,
			"complete header head without Host accepted");
		Check (ValidateControlRequestHost ("\r\nHost: localhost\r\n\r\n") == ControlHostValidation::Rejected,
			"leading blank line rejected");
	}

	// --- API / token operand parsing
	// ---------------------------------------
	{
		unsigned value = 0;
		Check (ParseUnsignedDecimal ("1", value) && value == 1, "API 1 parses");
		Check (!ParseUnsignedDecimal ("", value), "empty API rejected");
		Check (!ParseUnsignedDecimal ("-1", value), "negative API rejected");
		Check (!ParseUnsignedDecimal ("1x", value), "trailing API bytes rejected");
		Check (!ParseUnsignedDecimal (" 1", value), "leading space rejected");
	}

	// --- bandwidth operand matrix
	// ------------------------------------------
	{
		CheckBandwidth ("", BandwidthLimitResult::Invalid, "empty bandwidth rejected");
		CheckBandwidth ("-1", BandwidthLimitResult::Invalid, "negative bandwidth rejected");
		CheckBandwidth ("abc", BandwidthLimitResult::Invalid, "non-numeric bandwidth rejected");
		CheckBandwidth ("1x", BandwidthLimitResult::Invalid, "trailing bytes rejected");
		CheckBandwidth (" 5", BandwidthLimitResult::Invalid, "leading space rejected");
		CheckBandwidth ("5 ", BandwidthLimitResult::Invalid, "trailing space rejected");
		CheckBandwidth ("999999999999999999999", BandwidthLimitResult::OutOfRange, "overflow rejected");
		CheckBandwidth ("1000001", BandwidthLimitResult::OutOfRange, "above the maximum rejected");
		CheckBandwidth ("0", BandwidthLimitResult::Ok, "zero accepted as router default");
		CheckBandwidth ("48", BandwidthLimitResult::Ok, "low bandwidth accepted");
		CheckBandwidth ("256", BandwidthLimitResult::Ok, "high bandwidth accepted");
		CheckBandwidth ("1000000", BandwidthLimitResult::Ok, "maximum accepted");

		unsigned limit = 0;
		Check (ParseBandwidthLimit ("0", limit) == BandwidthLimitResult::Ok && limit == 0, "zero parses to zero");
		Check (ParseBandwidthLimit ("1000000", limit) == BandwidthLimitResult::Ok && limit == 1000000,
			"maximum parses exactly");
	}

	if (failures)
	{
		std::cerr << failures << " I2PControl JSON checks failed" << std::endl;
		return 1;
	}
	std::cout << "I2PControl JSON checks passed" << std::endl;
	return 0;
}
