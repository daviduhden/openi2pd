/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PControlHandlers.
 *
 * Declares the I2PControl method handlers that expose router status,
 * tunnel, transport, NetDb and client-destination data and apply
 * bandwidth settings. Handlers append JSON fields through type-specific
 * InsertParam overloads. The header also owns the header-only JSON-RPC
 * envelope and parameter helpers, so escaping, request-id typing and
 * bandwidth validation have one implementation shared by the service
 * and its regression test.
 */

#ifndef I2P_CONTROL_HANDLERS_H__
#define I2P_CONTROL_HANDLERS_H__

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/property_tree/ptree.hpp>
#include <boost/system/error_code.hpp>
#include "SupervisedRestart.h"
#include "TrafficHistory.h"
#include "TuiServerCommon.h"

namespace i2p
{
namespace client
{
	/// Select the last complete aggregate. Missing samples yield the
	/// empty Java rate value. Unknown series never allocate a new rate.
	inline std::optional<double> ControlRate (
		const boost::property_tree::ptree & params, const i2p::transport::TrafficHistory & history)
	{
		using Catalog = i2p::transport::TrafficHistory;
		if (params.count ("Stat") != 1 || params.count ("Period") != 1) return std::nullopt;
		const auto & stat = params.get_child ("Stat");
		const auto & period = params.get_child ("Period");
		if (!stat.empty () || !period.empty ()) return std::nullopt;
		for (size_t j = 0; j < Catalog::Periods.size (); ++j)
		{
			if (period.data () != std::to_string (Catalog::Periods[j])) continue;
			for (size_t i = 0; i < Catalog::Names.size (); ++i)
				if (stat.data () == Catalog::Names[i])
				{
					const auto sample = history.Snapshot ()[j].values.back ();
					return sample ? (*sample)[i] : 0.0;
				}
			for (size_t i = 0; i < Catalog::DelayNames.size (); ++i)
				if (stat.data () == Catalog::DelayNames[i])
					return history.Snapshot ()[j].delays.back ()[i].value_or (0.0);
			break;
		}
		return std::nullopt;
	}

	/*
	 * JSON-RPC 2.0 error codes.
	 *
	 * -32001..-32006 are the documented I2PControl values and are reused
	 * verbatim so an existing Java or Perl client sees the same failures.
	 * -32007 is this implementation's authentication throttle; a failed
	 * CSPRNG uses the standard INTERNAL_ERROR.
	 */
	constexpr int I2P_CONTROL_ERROR_PARSE = -32700;
	constexpr int I2P_CONTROL_ERROR_INVALID_REQUEST = -32600;
	constexpr int I2P_CONTROL_ERROR_METHOD_NOT_FOUND = -32601;
	constexpr int I2P_CONTROL_ERROR_INVALID_PARAMS = -32602;
	constexpr int I2P_CONTROL_ERROR_INTERNAL = -32603;
	constexpr int I2P_CONTROL_ERROR_INVALID_PASSWORD = -32001;
	constexpr int I2P_CONTROL_ERROR_NO_TOKEN = -32002;
	constexpr int I2P_CONTROL_ERROR_UNKNOWN_TOKEN = -32003;
	constexpr int I2P_CONTROL_ERROR_EXPIRED_TOKEN = -32004;
	constexpr int I2P_CONTROL_ERROR_API_UNSPECIFIED = -32005;
	constexpr int I2P_CONTROL_ERROR_API_UNSUPPORTED = -32006;
	constexpr int I2P_CONTROL_ERROR_RATE_LIMITED = -32007;

	// The only API version this service implements, matching Java 2.14.1.
	constexpr unsigned I2P_CONTROL_SUPPORTED_API = 1;

	// Java-shaped error messages for the documented I2PControl codes.
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_INVALID_PASSWORD = "Invalid password provided.";
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_NO_TOKEN = "No authentication token presented.";
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_UNKNOWN_TOKEN = "Authentication token doesn't exist.";
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_EXPIRED_TOKEN
		= "Provided authentication token was expired and will be removed.";
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_API_UNSPECIFIED
		= "The version of the I2PControl API wasn't specified, but is required to be specified.";
	inline constexpr std::string_view I2P_CONTROL_MESSAGE_API_UNSUPPORTED
		= "The version of the I2PControl API specified is not supported by I2PControl.";

	// Registered top-level JSON-RPC methods. Java AdvancedSettings and the
	// update actions stay deliberately absent because they would expose a
	// generic configuration writer or updater outside the closed native
	// administration boundary.
	inline constexpr std::string_view I2P_CONTROL_METHOD_AUTHENTICATE = "Authenticate";
	inline constexpr std::string_view I2P_CONTROL_METHOD_ECHO = "Echo";
	inline constexpr std::string_view I2P_CONTROL_METHOD_GET_RATE = "GetRate";
	inline constexpr std::string_view I2P_CONTROL_METHOD_I2PCONTROL = "I2PControl";
	inline constexpr std::string_view I2P_CONTROL_METHOD_ROUTER_INFO = "RouterInfo";
	inline constexpr std::string_view I2P_CONTROL_METHOD_ROUTER_MANAGER = "RouterManager";
	inline constexpr std::string_view I2P_CONTROL_METHOD_NETWORK_SETTING = "NetworkSetting";
	inline constexpr std::string_view I2P_CONTROL_METHOD_CLIENT_SERVICES_INFO = "ClientServicesInfo";
	inline constexpr std::string_view I2P_CONTROL_METHOD_LOCAL_DESTINATION_INFO = "LocalDestinationInfo";
	inline constexpr std::array<std::string_view, 9> I2P_CONTROL_METHODS { I2P_CONTROL_METHOD_AUTHENTICATE,
		I2P_CONTROL_METHOD_ECHO, I2P_CONTROL_METHOD_GET_RATE, I2P_CONTROL_METHOD_I2PCONTROL,
		I2P_CONTROL_METHOD_ROUTER_INFO, I2P_CONTROL_METHOD_ROUTER_MANAGER, I2P_CONTROL_METHOD_NETWORK_SETTING,
		I2P_CONTROL_METHOD_CLIENT_SERVICES_INFO, I2P_CONTROL_METHOD_LOCAL_DESTINATION_INFO };

	// Java RouterInfo NetDb extensions and bounded snapshot scan.
	inline constexpr std::string_view I2P_CONTROL_NETDB_FAST_PEERS = "i2p.router.netdb.fastpeers";
	inline constexpr std::string_view I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS = "i2p.router.netdb.highcapacitypeers";
	inline constexpr std::string_view I2P_CONTROL_NETDB_IS_RESEEDING = "i2p.router.netdb.isreseeding";
	inline constexpr size_t I2P_CONTROL_NETDB_PEER_SNAPSHOT_LIMIT = 1024;

	// RouterManager methods added for Java parity. Update methods remain
	// deliberately absent.
	inline constexpr std::string_view I2P_CONTROL_ROUTER_MANAGER_RESTART = "Restart";
	inline constexpr std::string_view I2P_CONTROL_ROUTER_MANAGER_RESTART_GRACEFUL = "RestartGraceful";
	inline constexpr std::array<std::string_view, 5> I2P_CONTROL_ROUTER_MANAGER_METHODS { "Reseed", "Shutdown",
		"ShutdownGraceful", I2P_CONTROL_ROUTER_MANAGER_RESTART, I2P_CONTROL_ROUTER_MANAGER_RESTART_GRACEFUL };

	namespace json
	{
		/*
		 * Kind of the request id. JSON-RPC allows a string, a number or null;
		 * property_tree discards the distinction, so the bounded request body
		 * is scanned separately to keep an integer id an integer and to
		 * escape a string id instead of emitting it verbatim.
		 */
		enum class JSONIdKind : uint8_t
		{
			Missing = 0, // absent, or the request is not a JSON object
			Integer,
			Float, // any other number literal; rejected by the dispatcher
			String,
			Boolean,
			Null,
			Structured, // object or array
			Invalid // malformed value
		};

		struct JSONRequestId
		{
			JSONIdKind kind = JSONIdKind::Missing;
			// Decoded string value, or the verbatim literal for the other kinds.
			std::string value;
		};

		// JSON-RPC request params type. Java JSONRPC2Helper accepts named
		// parameters only, so an absent or non-object params member is an
		// invalid-params error before token or operand checks.
		enum class JSONParamsKind : uint8_t
		{
			Missing = 0,
			Object,
			Array,
			Scalar,
			Duplicate,
			Invalid
		};

		struct JSONRequestEnvelope
		{
			JSONRequestId id;
			JSONParamsKind params = JSONParamsKind::Missing;
			// Top-level params members whose raw value is the JSON literal
			// null. property_tree represents both null and the string "null"
			// as "null", so callers that distinguish a query from an operand
			// consult this list instead of the tree text.
			std::vector<std::string> nullParams;
		};

		/*
		 * Validates and copies one UTF-8 sequence. Rejects a lone
		 * continuation byte, an overlong form, a UTF-16 surrogate and a value
		 * above U+10FFFF.
		 */
		inline bool AppendUTF8Sequence (std::string & output, std::string_view value, size_t & index)
		{
			const auto byte = static_cast<unsigned char> (value[index]);
			if (byte < 0x80)
			{
				output.push_back (static_cast<char> (byte));
				++index;
				return true;
			}
			size_t length = 0;
			uint32_t codePoint = 0;
			if ((byte & 0xE0) == 0xC0)
			{
				length = 2;
				codePoint = byte & 0x1F;
			}
			else if ((byte & 0xF0) == 0xE0)
			{
				length = 3;
				codePoint = byte & 0x0F;
			}
			else if ((byte & 0xF8) == 0xF0)
			{
				length = 4;
				codePoint = byte & 0x07;
			}
			else
				return false;
			if (index + length > value.size ()) return false;
			for (size_t i = 1; i < length; ++i)
			{
				const auto continuation = static_cast<unsigned char> (value[index + i]);
				if ((continuation & 0xC0) != 0x80) return false;
				codePoint = (codePoint << 6) | (continuation & 0x3F);
			}
			if ((length == 2 && codePoint < 0x80) || (length == 3 && codePoint < 0x800)
				|| (length == 4 && codePoint < 0x10000) || codePoint > 0x10FFFF
				|| (codePoint >= 0xD800 && codePoint <= 0xDFFF))
				return false;
			output.append (value.substr (index, length));
			index += length;
			return true;
		}

		/*
		 * Appends one quoted, escaped JSON string.
		 *
		 * Returns false for invalid UTF-8 (a lone continuation byte, an
		 * overlong form, a UTF-16 surrogate or a value above U+10FFFF)
		 * without modifying `output`, so a caller never publishes malformed
		 * JSON.
		 */
		inline bool AppendQuoted (std::string & output, std::string_view value)
		{
			std::string escaped;
			escaped.reserve (value.size () + 2);
			escaped.push_back ('"');
			size_t index = 0;
			while (index < value.size ())
			{
				const auto byte = static_cast<unsigned char> (value[index]);
				switch (byte)
				{
				case '"':
					escaped.append ("\\\"");
					++index;
					continue;
				case '\\':
					escaped.append ("\\\\");
					++index;
					continue;
				case '\b':
					escaped.append ("\\b");
					++index;
					continue;
				case '\t':
					escaped.append ("\\t");
					++index;
					continue;
				case '\n':
					escaped.append ("\\n");
					++index;
					continue;
				case '\f':
					escaped.append ("\\f");
					++index;
					continue;
				case '\r':
					escaped.append ("\\r");
					++index;
					continue;
				default: break;
				}
				if (byte < 0x20)
				{
					static constexpr char hex[] = "0123456789abcdef";
					escaped.append ("\\u00");
					escaped.push_back (hex[byte >> 4]);
					escaped.push_back (hex[byte & 0x0F]);
					++index;
					continue;
				}
				if (!AppendUTF8Sequence (escaped, value, index)) return false;
			}
			escaped.push_back ('"');
			output.append (escaped);
			return true;
		}

		// Quoted string, or the JSON literal null when the bytes are not
		// UTF-8.
		inline std::string Quote (std::string_view value)
		{
			std::string result;
			if (!AppendQuoted (result, value)) return "null";
			return result;
		}

		/// Build the Java-compatible JSON-RPC error envelope, including the
		/// top-level API version that JSONRPC2Servlet appends to every reply.
		inline std::string MakeErrorResponse (std::string_view idText, int code, std::string_view message)
		{
			std::ostringstream out;
			out << "{\"id\":";
			if (idText.empty ())
				out << "null";
			else
				out << idText;
			out << ",\"error\":{\"code\":" << code << ",\"message\":" << Quote (message)
				<< "},\"jsonrpc\":\"2.0\",\"API\":" << I2P_CONTROL_SUPPORTED_API << "}\n";
			return out.str ();
		}

		/// Build a successful JSON-RPC envelope with the same API member.
		inline std::string MakeResultResponse (std::string_view idText, std::string_view results)
		{
			std::ostringstream out;
			out << "{\"id\":";
			if (idText.empty ())
				out << "null";
			else
				out << idText;
			out << ",\"result\":{" << results << "},\"jsonrpc\":\"2.0\",\"API\":" << I2P_CONTROL_SUPPORTED_API
				<< "}\n";
			return out.str ();
		}

		namespace detail
		{
			inline void SkipWhitespace (std::string_view document, size_t & index)
			{
				while (index < document.size ()
					&& (document[index] == ' ' || document[index] == '\t' || document[index] == '\n'
						|| document[index] == '\r'))
					++index;
			}

			inline int HexDigit (char value)
			{
				if (value >= '0' && value <= '9') return value - '0';
				if (value >= 'a' && value <= 'f') return value - 'a' + 10;
				if (value >= 'A' && value <= 'F') return value - 'A' + 10;
				return -1;
			}

			inline void AppendCodePoint (std::string & output, uint32_t codePoint)
			{
				if (codePoint < 0x80)
					output.push_back (static_cast<char> (codePoint));
				else if (codePoint < 0x800)
				{
					output.push_back (static_cast<char> (0xC0 | (codePoint >> 6)));
					output.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
				else if (codePoint < 0x10000)
				{
					output.push_back (static_cast<char> (0xE0 | (codePoint >> 12)));
					output.push_back (static_cast<char> (0x80 | ((codePoint >> 6) & 0x3F)));
					output.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
				else
				{
					output.push_back (static_cast<char> (0xF0 | (codePoint >> 18)));
					output.push_back (static_cast<char> (0x80 | ((codePoint >> 12) & 0x3F)));
					output.push_back (static_cast<char> (0x80 | ((codePoint >> 6) & 0x3F)));
					output.push_back (static_cast<char> (0x80 | (codePoint & 0x3F)));
				}
			}

			// Decodes one JSON string token (including its quotes). Rejects raw
			// control bytes, invalid escapes and lone UTF-16 surrogates.
			inline bool ParseString (std::string_view document, size_t & index, std::string & output)
			{
				if (index >= document.size () || document[index] != '"') return false;
				++index;
				while (index < document.size ())
				{
					const auto byte = static_cast<unsigned char> (document[index]);
					if (byte == '"')
					{
						++index;
						return true;
					}
					if (byte < 0x20) return false;
					if (byte != '\\')
					{
						if (!AppendUTF8Sequence (output, document, index)) return false;
						continue;
					}
					++index;
					if (index >= document.size ()) return false;
					const char escape = document[index++];
					switch (escape)
					{
					case '"': output.push_back ('"'); break;
					case '\\': output.push_back ('\\'); break;
					case '/': output.push_back ('/'); break;
					case 'b': output.push_back ('\b'); break;
					case 'f': output.push_back ('\f'); break;
					case 'n': output.push_back ('\n'); break;
					case 'r': output.push_back ('\r'); break;
					case 't': output.push_back ('\t'); break;
					case 'u':
					{
						if (index + 4 > document.size ()) return false;
						uint32_t codePoint = 0;
						for (int i = 0; i < 4; ++i)
						{
							const int digit = HexDigit (document[index + i]);
							if (digit < 0) return false;
							codePoint = (codePoint << 4) | static_cast<uint32_t> (digit);
						}
						index += 4;
						if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
						{
							// A high surrogate must be followed by a low one.
							if (index + 6 > document.size () || document[index] != '\\' || document[index + 1] != 'u')
								return false;
							uint32_t low = 0;
							for (int i = 0; i < 4; ++i)
							{
								const int digit = HexDigit (document[index + 2 + i]);
								if (digit < 0) return false;
								low = (low << 4) | static_cast<uint32_t> (digit);
							}
							if (low < 0xDC00 || low > 0xDFFF) return false;
							index += 6;
							codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
						}
						else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
							return false;
						AppendCodePoint (output, codePoint);
						break;
					}
					default: return false;
					}
				}
				return false;
			}

			// Skips one value of any kind. Iterative with an explicit bound so
			// a hostile nesting depth cannot exhaust the control thread stack.
			inline bool SkipValue (std::string_view document, size_t & index)
			{
				constexpr size_t MAX_DEPTH = 32;
				size_t depth = 0;
				bool inString = false;
				bool escaped = false;
				while (index < document.size ())
				{
					const char value = document[index];
					if (inString)
					{
						++index;
						if (escaped)
							escaped = false;
						else if (value == '\\')
							escaped = true;
						else if (value == '"')
							inString = false;
						continue;
					}
					switch (value)
					{
					case '"':
						inString = true;
						++index;
						break;
					case '{':
					case '[':
						if (++depth > MAX_DEPTH) return false;
						++index;
						break;
					case '}':
					case ']':
						if (depth == 0) return true; // end of the enclosing object
						--depth;
						++index;
						if (depth == 0) return true;
						break;
					case ',':
						if (depth == 0) return true;
						++index;
						break;
					default: ++index; break;
					}
				}
				return false;
			}

			// Scans a params object (index at '{') and records the names whose
			// value is the JSON literal null. Consumes the closing brace.
			inline bool ScanNullParams (std::string_view document, size_t & index, std::vector<std::string> & nulls)
			{
				if (index >= document.size () || document[index] != '{') return false;
				++index;
				bool afterComma = false;
				for (;;)
				{
					SkipWhitespace (document, index);
					if (index >= document.size ()) return false;
					if (document[index] == '}')
					{
						if (afterComma) return false;
						++index;
						return true;
					}
					std::string name;
					if (!ParseString (document, index, name)) return false;
					SkipWhitespace (document, index);
					if (index >= document.size () || document[index] != ':') return false;
					++index;
					SkipWhitespace (document, index);
					if (index >= document.size ()) return false;
					if (document[index] == 'n')
					{
						if (index + 4 > document.size () || document.substr (index, 4) != "null") return false;
						nulls.push_back (std::move (name));
					}
					if (!SkipValue (document, index)) return false;
					SkipWhitespace (document, index);
					if (index >= document.size ()) return false;
					if (document[index] == ',')
					{
						++index;
						afterComma = true;
						continue;
					}
					if (document[index] == '}')
					{
						++index;
						return true;
					}
					return false;
				}
			}
		}

		/*
		 * Locates the top-level "id" and "params" members of a bounded
		 * JSON-RPC request. The request body has already been accepted by the
		 * property_tree parser; this scan only recovers the members' JSON
		 * types without trusting the lossy tree representation.
		 */
		inline JSONRequestEnvelope ParseRequestEnvelope (std::string_view document)
		{
			JSONRequestEnvelope result;
			size_t index = 0;
			detail::SkipWhitespace (document, index);
			if (index >= document.size () || document[index] != '{') return result;
			++index;
			bool afterComma = false;
			for (;;)
			{
				detail::SkipWhitespace (document, index);
				if (index >= document.size ())
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				if (document[index] == '}')
				{
					// A trailing comma is not valid JSON.
					if (afterComma) return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
					++index;
					return result;
				}
				std::string name;
				if (!detail::ParseString (document, index, name))
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				detail::SkipWhitespace (document, index);
				if (index >= document.size () || document[index] != ':')
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				++index;
				detail::SkipWhitespace (document, index);
				if (index >= document.size ())
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };

				JSONIdKind kind = JSONIdKind::Invalid;
				std::string value;
				const char first = document[index];
				if (first == '"')
				{
					kind = JSONIdKind::String;
					if (!detail::ParseString (document, index, value))
						return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				}
				else if (first == '{' || first == '[')
				{
					kind = JSONIdKind::Structured;
					if (first == '{' && name == "params" && result.params == JSONParamsKind::Missing)
					{
						if (!detail::ScanNullParams (document, index, result.nullParams))
							return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
					}
					else if (!detail::SkipValue (document, index))
						return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				}
				else if (first == 't' || first == 'f' || first == 'n')
				{
					const auto start = index;
					while (index < document.size () && document[index] >= 'a' && document[index] <= 'z') ++index;
					value.assign (document.substr (start, index - start));
					if (value == "true" || value == "false")
						kind = JSONIdKind::Boolean;
					else if (value == "null")
						kind = JSONIdKind::Null;
					else
						return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				}
				else if (first == '-' || (first >= '0' && first <= '9'))
				{
					const auto start = index;
					bool integral = true;
					while (index < document.size ())
					{
						const char digit = document[index];
						if (digit == '.' || digit == 'e' || digit == 'E')
							integral = false;
						else if (digit != '-' && digit != '+' && (digit < '0' || digit > '9'))
							break;
						++index;
					}
					if (index == start)
						return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
					value.assign (document.substr (start, index - start));
					kind = integral ? JSONIdKind::Integer : JSONIdKind::Float;
				}
				else
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };

				if (name == "id")
				{
					result.id.kind = kind;
					result.id.value = std::move (value);
				}
				else if (name == "params")
				{
					if (result.params != JSONParamsKind::Missing)
						result.params = JSONParamsKind::Duplicate;
					else if (kind == JSONIdKind::Structured)
						result.params = first == '{' ? JSONParamsKind::Object : JSONParamsKind::Array;
					else
						result.params = JSONParamsKind::Scalar;
				}

				detail::SkipWhitespace (document, index);
				if (index >= document.size ())
					return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
				if (document[index] == ',')
				{
					++index;
					afterComma = true;
					continue;
				}
				if (document[index] == '}')
				{
					++index;
					return result;
				}
				return { JSONRequestId { JSONIdKind::Invalid, { } }, JSONParamsKind::Invalid, { } };
			}
		}

		/// Locates only the top-level "id" member; existing callers keep the
		/// original contract while the dispatcher uses the full envelope.
		inline JSONRequestId ParseRequestId (std::string_view document)
		{
			return ParseRequestEnvelope (document).id;
		}

		/// Serialize a valid JSON-RPC request id for response echoing. Java
		/// preserves integer, float, boolean, null and string ids; structured
		/// and malformed ids are refused.
		inline bool FormatControlRequestId (const JSONRequestId & id, std::string & output)
		{
			output.clear ();
			switch (id.kind)
			{
			case JSONIdKind::Integer:
			case JSONIdKind::Float:
			case JSONIdKind::Boolean:
			case JSONIdKind::Null: output = id.value; return !output.empty ();
			case JSONIdKind::String: return AppendQuoted (output, id.value);
			default: return false;
			}
		}

		inline bool HasNullControlParameter (const JSONRequestEnvelope & envelope, std::string_view name)
		{
			for (const auto & item : envelope.nullParams)
				if (item == name) return true;
			return false;
		}

		/// True once a complete top-level JSON object or array is present.
		/// The property_tree parser still validates its full grammar.
		inline bool IsCompleteJsonDocument (std::string_view document)
		{
			size_t index = 0;
			detail::SkipWhitespace (document, index);
			if (index >= document.size () || (document[index] != '{' && document[index] != '[')) return false;
			return detail::SkipValue (document, index);
		}
	}

	inline constexpr std::size_t I2P_CONTROL_MAX_CONTENT_LENGTH = 65536;

	/// Parse the bounded request head through the last field's CRLF.
	/// The control service reads exactly one fixed-length body.
	inline std::optional<std::size_t> ParseControlContentLength (std::string_view head)
	{
		std::optional<std::size_t> length;
		bool requestLine = true;
		while (!head.empty ())
		{
			const auto end = head.find ("\r\n");
			if (end == head.npos || !end) return std::nullopt;
			const auto line = head.substr (0, end);
			head.remove_prefix (end + 2);
			if (line.find_first_of ("\r\n\0", 0, 3) != line.npos) return std::nullopt;
			if (requestLine)
			{
				requestLine = false;
				continue;
			}
			const auto colon = line.find (':');
			if (colon == line.npos || !colon) return std::nullopt;
			const auto name = line.substr (0, colon);
			constexpr std::string_view tokenChars
				= "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'*+-.^_`|~";
			if (name.find_first_not_of (tokenChars) != name.npos
				|| boost::iequals (name, "Transfer-Encoding", std::locale::classic ()))
				return std::nullopt;
			if (!boost::iequals (name, "Content-Length", std::locale::classic ())) continue;
			if (length) return std::nullopt;
			const auto value = line.substr (colon + 1);
			const auto first = value.find_first_not_of (" \t");
			if (first == value.npos) return std::nullopt;
			const auto * last = value.data () + value.find_last_not_of (" \t") + 1;
			std::size_t parsed = 0;
			const auto result = std::from_chars (value.data () + first, last, parsed);
			if (result.ec != std::errc () || result.ptr != last || parsed > I2P_CONTROL_MAX_CONTENT_LENGTH)
				return std::nullopt;
			length = parsed;
		}
		return length;
	}

	// Strict unsigned decimal parser: no sign, no whitespace, no trailing
	// bytes.
	inline bool ParseUnsignedDecimal (std::string_view text, unsigned & value)
	{
		value = 0;
		if (text.empty () || text.size () > 10) return false;
		unsigned parsed = 0;
		const auto * const first = text.data ();
		const auto * const last = first + text.size ();
		const auto result = std::from_chars (first, last, parsed);
		if (result.ec != std::errc () || result.ptr != last) return false;
		value = parsed;
		return true;
	}

	/*
	 * Bandwidth-setting operands are in KiB/s, the unit RouterContext
	 * stores. Zero is accepted and leaves the router default in force; the
	 * upper bound is the value RouterContext itself uses for "unlimited"
	 * ('X', 1 GiB/s).
	 */
	constexpr unsigned I2P_CONTROL_MAX_BANDWIDTH_LIMIT = 1000000;

	enum class BandwidthLimitResult : uint8_t
	{
		Ok = 0,
		Invalid,
		OutOfRange
	};

	inline BandwidthLimitResult ParseBandwidthLimit (std::string_view value, unsigned & limit)
	{
		limit = 0;
		if (value.empty ()) return BandwidthLimitResult::Invalid;
		// Anything this long is beyond the accepted range: reject before the
		// conversion so a hostile operand cannot drive a long digit scan.
		if (value.size () > 16) return BandwidthLimitResult::OutOfRange;
		unsigned parsed = 0;
		const auto * const first = value.data ();
		const auto * const last = first + value.size ();
		const auto result = std::from_chars (first, last, parsed);
		if (result.ec == std::errc::result_out_of_range) return BandwidthLimitResult::OutOfRange;
		if (result.ec != std::errc () || result.ptr != last) return BandwidthLimitResult::Invalid;
		if (parsed > I2P_CONTROL_MAX_BANDWIDTH_LIMIT) return BandwidthLimitResult::OutOfRange;
		limit = parsed;
		return BandwidthLimitResult::Ok;
	}

	inline constexpr std::string_view I2P_CONTROL_SHARE_INVALID = "Invalid bandwidth share";
	inline constexpr std::string_view I2P_CONTROL_SHARE_OUT_OF_RANGE = "Bandwidth share out of range";
	inline constexpr std::string_view I2P_CONTROL_CONFIG_INVALID = "Invalid network setting value";
	inline constexpr std::string_view I2P_CONTROL_CONFIG_RESTART
		= "Network setting requires a configuration change and restart";
	inline constexpr unsigned I2P_CONTROL_MAX_SHARE_PERCENTAGE = 100;

	enum class ShareRatioResult : uint8_t
	{
		Ok = 0,
		Invalid,
		OutOfRange
	};

	/// Parse a strict unsigned share in the closed 0..100 range.
	inline ShareRatioResult ParseShareRatio (std::string_view value, unsigned & ratio)
	{
		ratio = 0;
		if (value.empty ()) return ShareRatioResult::Invalid;
		if (value.size () > 16) return ShareRatioResult::OutOfRange;
		unsigned parsed = 0;
		const auto * const first = value.data ();
		const auto * const last = first + value.size ();
		const auto result = std::from_chars (first, last, parsed);
		if (result.ec == std::errc::result_out_of_range) return ShareRatioResult::OutOfRange;
		if (result.ec != std::errc () || result.ptr != last) return ShareRatioResult::Invalid;
		if (parsed > I2P_CONTROL_MAX_SHARE_PERCENTAGE) return ShareRatioResult::OutOfRange;
		ratio = parsed;
		return ShareRatioResult::Ok;
	}

	/// Parse a strict TCP/UDP port in the closed 1..65535 range.
	inline bool ParseControlPort (std::string_view value, uint16_t & port)
	{
		unsigned parsed = 0;
		if (!ParseUnsignedDecimal (value, parsed) || parsed == 0 || parsed > 65535) return false;
		port = static_cast<uint16_t> (parsed);
		return true;
	}

	/// Parse the native boolean spelling for restart-required settings.
	inline bool ParseControlBool (std::string_view value, bool & result)
	{
		if (value == "true")
		{
			result = true;
			return true;
		}
		if (value == "false")
		{
			result = false;
			return true;
		}
		return false;
	}

	enum class ControlApiVersionResult : uint8_t
	{
		Ok = 0,
		Unspecified,
		Unsupported
	};

	/// Validate a JSON-RPC Authenticate API operand. A negative decimal is
	/// still a JSON number (unsupported), while a non-numeric spelling is
	/// the Java unspecified-version error.
	inline ControlApiVersionResult ValidateControlApiVersion (std::string_view value, unsigned & api)
	{
		api = 0;
		if (ParseUnsignedDecimal (value, api))
			return api == I2P_CONTROL_SUPPORTED_API ? ControlApiVersionResult::Ok : ControlApiVersionResult::Unsupported;
		if (value.size () > 1 && value.size () <= 11 && value.front () == '-')
		{
			bool digits = true;
			for (size_t i = 1; i < value.size (); ++i)
				if (value[i] < '0' || value[i] > '9') digits = false;
			if (digits) return ControlApiVersionResult::Unsupported;
		}
		return ControlApiVersionResult::Unspecified;
	}

	inline std::string ControlUnsupportedApiMessage (unsigned api)
	{
		return "The provided API version '" + std::to_string (api) + "' is not supported. The supported versions are, 1.";
	}

	inline std::string ControlUnsupportedNegativeApiMessage (std::string_view value)
	{
		return "The provided API version '" + std::string (value) + "' is not supported. The supported versions are, 1.";
	}

	/// Java JSONRPC2Helper requires the named parameter object and reports
	/// missing required names in declaration order.
	template <size_t N>
	inline std::optional<std::string> ValidateControlRequiredParameters (
		const boost::property_tree::ptree & params, const std::array<std::string_view, N> & required)
	{
		std::string missing;
		std::string duplicate;
		for (const auto name : required)
		{
			const auto count = params.count (std::string (name));
			if (count == 0)
			{
				if (!missing.empty ()) missing += ",";
				missing.append (name);
			}
			else if (count > 1)
			{
				if (!duplicate.empty ()) duplicate += ",";
				duplicate.append (name);
			}
		}
		if (!missing.empty ()) return std::string ("Missing parameter(s): ") + missing;
		if (!duplicate.empty ()) return std::string ("Duplicate parameter(s): ") + duplicate;
		return std::nullopt;
	}

	/// Java HostCheckHandler DNS-rebinding guard: a missing Host is allowed
	/// for HTTP/1.0, while a present Host must name localhost or an IP
	/// literal (port optional). Arbitrary DNS names are refused.
	inline bool IsAllowedControlHost (std::string_view host)
	{
		if (host.empty () || host.find_first_of (" \t\r\n") != std::string_view::npos) return false;
		auto hostname = host;
		bool bracketed = false;
		if (hostname.front () == '[')
		{
			bracketed = true;
			const auto close = hostname.find (']');
			if (close == std::string_view::npos || close <= 1) return false;
			const auto rest = hostname.substr (close + 1);
			if (!rest.empty ())
			{
				if (rest.size () < 2 || rest.front () != ':') return false;
				uint16_t port = 0;
				if (!ParseControlPort (rest.substr (1), port)) return false;
			}
			hostname = hostname.substr (1, close - 1);
		}
		else
		{
			const auto colon = hostname.find (':');
			if (colon != std::string_view::npos)
			{
				if (hostname.find (':', colon + 1) != std::string_view::npos) return false;
				uint16_t port = 0;
				if (!ParseControlPort (hostname.substr (colon + 1), port)) return false;
				hostname = hostname.substr (0, colon);
			}
		}
		if (hostname.empty ()) return false;
		if (boost::iequals (hostname, "localhost", std::locale::classic ())) return !bracketed;
		if (hostname.find ('%') != std::string_view::npos) return false;
		boost::system::error_code ec;
		const auto address = boost::asio::ip::make_address (std::string (hostname), ec);
		if (ec) return false;
		return bracketed ? address.is_v6 () : (address.is_v4 () || address.is_v6 ());
	}

	enum class ControlHostValidation : uint8_t
	{
		Allowed = 0,
		Missing,
		Rejected
	};

	/// Inspect the validated HTTP request head for one bounded Host field.
	inline ControlHostValidation ValidateControlRequestHost (std::string_view head)
	{
		bool requestLine = true;
		bool found = false;
		while (!head.empty ())
		{
			const auto end = head.find ("\r\n");
			if (end == std::string_view::npos) return ControlHostValidation::Rejected;
			const auto line = head.substr (0, end);
			head.remove_prefix (end + 2);
			if (requestLine)
			{
				if (line.empty ()) return ControlHostValidation::Rejected;
				requestLine = false;
				continue;
			}
			// A complete HTTP head may retain its blank-line terminator.
			if (line.empty ()) return found ? ControlHostValidation::Allowed : ControlHostValidation::Missing;
			const auto colon = line.find (':');
			if (colon == std::string_view::npos || !colon) return ControlHostValidation::Rejected;
			if (!boost::iequals (line.substr (0, colon), "Host", std::locale::classic ())) continue;
			if (found) return ControlHostValidation::Rejected;
			auto value = line.substr (colon + 1);
			const auto first = value.find_first_not_of (" \t");
			if (first == std::string_view::npos) return ControlHostValidation::Rejected;
			const auto last = value.find_last_not_of (" \t");
			value = value.substr (first, last - first + 1);
			if (!IsAllowedControlHost (value)) return ControlHostValidation::Rejected;
			found = true;
		}
		return found ? ControlHostValidation::Allowed : ControlHostValidation::Missing;
	}

	/// Java I2PControl RouterInfoHandler.NETWORK_STATUS ordinals. The
	/// native RouterStatus enum has different numeric values, so the
	/// JSON handler must translate instead of exporting its own ordinal.
	enum class I2PControlNetworkStatus : int
	{
		Ok = 0,
		Testing = 1,
		Firewalled = 2,
		Hidden = 3,
		WarnFirewalledAndFast = 4,
		WarnFirewalledAndFloodfill = 5,
		WarnFirewalledWithInboundTcp = 6,
		WarnFirewalledWithUdpDisabled = 7,
		ErrorI2cp = 8,
		ErrorClockSkew = 9,
		ErrorPrivateTcpAddress = 10,
		ErrorSymmetricNat = 11,
		ErrorUdpPortInUse = 12,
		ErrorNoActivePeers = 13,
		ErrorUdpDisabledAndTcpUnset = 14
	};

	/// Map a native RouterStatus ordinal (0 OK, 1 Firewalled, 2 Unknown,
	/// 3 Proxy, 4 Mesh, 5 Stan) onto Java's NETWORK_STATUS ordinals.
	/// Java's firewalled warning variants follow the published address,
	/// floodfill role and fast/extra bandwidth capability.
	inline I2PControlNetworkStatus I2PControlNetworkStatusFor (
		int nativeStatus, bool hidden, bool hasInboundTcp = false, bool floodfill = false, bool fast = false)
	{
		if (hidden) return I2PControlNetworkStatus::Hidden;
		switch (nativeStatus)
		{
		case 0: // eRouterStatusOK
			return I2PControlNetworkStatus::Ok;
		case 1: // eRouterStatusFirewalled
			if (hasInboundTcp) return I2PControlNetworkStatus::WarnFirewalledWithInboundTcp;
			if (floodfill) return I2PControlNetworkStatus::WarnFirewalledAndFloodfill;
			if (fast) return I2PControlNetworkStatus::WarnFirewalledAndFast;
			return I2PControlNetworkStatus::Firewalled;
		case 2: // eRouterStatusUnknown
			return I2PControlNetworkStatus::Testing;
		case 3: // eRouterStatusProxy
		case 5: // eRouterStatusStan
			return I2PControlNetworkStatus::Firewalled;
		case 4: // eRouterStatusMesh
			return I2PControlNetworkStatus::Ok;
		default: return I2PControlNetworkStatus::Testing;
		}
	}

	/// A queued share command is accepted even though its result was
	/// dropped.
	inline bool IsControlShareApplyAccepted (i2p::tui::AdminResultCode code)
	{
		return code == i2p::tui::AdminResultCode::Ok || code == i2p::tui::AdminResultCode::Accepted;
	}

	/// Live values used to validate and stage NetworkSetting writes.
	struct NetworkSettingValues
	{
		uint64_t bandwidthLimit = 0;
		int shareRatio = 0;
		uint16_t ntcpPort = 0;
		uint16_t ssuPort = 0;
		bool upnp = false;
	};

	/// Staged runtime writes; nothing applies until all keys validate.
	struct NetworkSettingPlan
	{
		bool hasBandwidthLimit = false;
		unsigned bandwidthLimit = 0;
		bool hasShareRatio = false;
		unsigned shareRatio = 0;
	};

	enum class NetworkSettingValidation : uint8_t
	{
		Ok = 0,
		InvalidBandwidth,
		BandwidthOutOfRange,
		InvalidShare,
		ShareOutOfRange,
		InvalidPort,
		InvalidBool,
		RestartRequired
	};

	/// Validate one operand without touching live router state.
	inline NetworkSettingValidation ValidateNetworkSettingOperand (
		std::string_view name, std::string_view value, const NetworkSettingValues & current, NetworkSettingPlan & plan)
	{
		if (name == "i2p.router.net.bw.in" || name == "i2p.router.net.bw.out")
		{
			if (value == "null") return NetworkSettingValidation::Ok;
			unsigned limit = 0;
			switch (ParseBandwidthLimit (value, limit))
			{
			case BandwidthLimitResult::Ok:
				// Native RouterContext has one aggregate bandwidth limit.
				// Reject ambiguous conflicting in/out operands instead of
				// silently applying whichever member is visited last.
				if (plan.hasBandwidthLimit && plan.bandwidthLimit != limit)
					return NetworkSettingValidation::InvalidBandwidth;
				plan.hasBandwidthLimit = true;
				plan.bandwidthLimit = limit;
				return NetworkSettingValidation::Ok;
			case BandwidthLimitResult::OutOfRange: return NetworkSettingValidation::BandwidthOutOfRange;
			case BandwidthLimitResult::Invalid:
			default: return NetworkSettingValidation::InvalidBandwidth;
			}
		}
		if (name == "i2p.router.net.bw.share")
		{
			if (value == "null") return NetworkSettingValidation::Ok;
			unsigned share = 0;
			switch (ParseShareRatio (value, share))
			{
			case ShareRatioResult::Ok:
				if (plan.hasShareRatio && plan.shareRatio != share) return NetworkSettingValidation::InvalidShare;
				plan.hasShareRatio = true;
				plan.shareRatio = share;
				return NetworkSettingValidation::Ok;
			case ShareRatioResult::OutOfRange: return NetworkSettingValidation::ShareOutOfRange;
			case ShareRatioResult::Invalid:
			default: return NetworkSettingValidation::InvalidShare;
			}
		}
		if (name == "i2p.router.net.ntcp.port" || name == "i2p.router.net.ssu.port")
		{
			if (value == "null") return NetworkSettingValidation::Ok;
			uint16_t port = 0;
			if (!ParseControlPort (value, port)) return NetworkSettingValidation::InvalidPort;
			const bool ntcp = name == "i2p.router.net.ntcp.port";
			if (port != (ntcp ? current.ntcpPort : current.ssuPort)) return NetworkSettingValidation::RestartRequired;
			return NetworkSettingValidation::Ok;
		}
		if (name == "i2p.router.net.upnp")
		{
			if (value == "null") return NetworkSettingValidation::Ok;
			bool enabled = false;
			if (!ParseControlBool (value, enabled)) return NetworkSettingValidation::InvalidBool;
			if (enabled != current.upnp) return NetworkSettingValidation::RestartRequired;
			return NetworkSettingValidation::Ok;
		}
		return NetworkSettingValidation::Ok;
	}

	/// Validate every request member before any live state is changed.
	inline NetworkSettingValidation StageNetworkSettingWrites (
		const boost::property_tree::ptree & params, const NetworkSettingValues & current, NetworkSettingPlan & plan)
	{
		NetworkSettingPlan staged;
		for (const auto & entry : params)
		{
			if (entry.first == "Token") continue;
			const auto result = ValidateNetworkSettingOperand (entry.first, entry.second.data (), current, staged);
			if (result != NetworkSettingValidation::Ok) return result;
		}
		plan = staged;
		return NetworkSettingValidation::Ok;
	}

	enum class ControlNetworkSettingType : uint8_t
	{
		BandwidthLimit,
		ShareRatio,
		Port,
		Bool
	};

	enum class ControlNetworkSettingEffect : uint8_t
	{
		Runtime,
		RestartRequired
	};

	struct ControlNetworkSettingSpec
	{
		std::string_view name;
		std::string_view configKey;
		ControlNetworkSettingType type;
		ControlNetworkSettingEffect effect;
	};

	// Closed typed settings model. Java hostname/autoip/detectedip and
	// laptop-mode keys have no native runtime/config equivalent and stay
	// outside this table, as does every generic configuration write.
	inline constexpr std::array<ControlNetworkSettingSpec, 6> I2P_CONTROL_NETWORK_SETTINGS { {
		{ "i2p.router.net.bw.in", "", ControlNetworkSettingType::BandwidthLimit, ControlNetworkSettingEffect::Runtime },
		{ "i2p.router.net.bw.out", "", ControlNetworkSettingType::BandwidthLimit,
			ControlNetworkSettingEffect::Runtime },
		{ "i2p.router.net.bw.share", "", ControlNetworkSettingType::ShareRatio, ControlNetworkSettingEffect::Runtime },
		{ "i2p.router.net.ntcp.port", "ntcp2.port", ControlNetworkSettingType::Port,
			ControlNetworkSettingEffect::RestartRequired },
		{ "i2p.router.net.ssu.port", "ssu2.port", ControlNetworkSettingType::Port,
			ControlNetworkSettingEffect::RestartRequired },
		{ "i2p.router.net.upnp", "upnp.enabled", ControlNetworkSettingType::Bool,
			ControlNetworkSettingEffect::RestartRequired },
	} };

	inline const ControlNetworkSettingSpec * FindControlNetworkSettingSpec (std::string_view name)
	{
		for (const auto & spec : I2P_CONTROL_NETWORK_SETTINGS)
			if (spec.name == name) return &spec;
		return nullptr;
	}

	/// Java-compatible NetworkSetting response state and JSON members.
	struct NetworkSettingState
	{
		bool first = true;
		bool settingsSaved = false;
		bool restartNeeded = false;

		void Separate (std::ostringstream & results)
		{
			if (!first) results << ",";
			first = false;
		}

		void AppendStringMember (std::ostringstream & results, std::string_view name, std::string_view value)
		{
			Separate (results);
			results << json::Quote (name) << ":";
			if (value.empty ())
				results << "null";
			else
				results << json::Quote (value);
		}

		void AppendIntMember (std::ostringstream & results, std::string_view name, int value)
		{
			Separate (results);
			results << json::Quote (name) << ":" << value;
		}

		void AppendBoolMember (std::ostringstream & results, std::string_view name, bool value)
		{
			Separate (results);
			results << json::Quote (name) << ":" << (value ? "true" : "false");
		}

		void AppendStatus (std::ostringstream & results)
		{
			AppendBoolMember (results, "SettingsSaved", settingsSaved);
			AppendBoolMember (results, "RestartNeeded", restartNeeded);
		}
	};

	struct RouterInfoNetDbStats
	{
		int fastPeers = 0;
		int highCapacityPeers = 0;
		bool isReseeding = false;
	};

	/// Java RouterInfoHandler excludes the local router from knownpeers.
	inline size_t I2PControlKnownPeers (size_t knownRouters)
	{
		return knownRouters ? knownRouters - 1 : 0;
	}

	/// Emit one Java RouterInfo NetDb field with its JSON scalar type.
	inline bool AppendRouterInfoNetDbStat (
		std::ostringstream & results, std::string_view field, const RouterInfoNetDbStats & stats)
	{
		if (field == I2P_CONTROL_NETDB_FAST_PEERS)
		{
			results << json::Quote (field) << ":" << stats.fastPeers;
			return true;
		}
		if (field == I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS)
		{
			results << json::Quote (field) << ":" << stats.highCapacityPeers;
			return true;
		}
		if (field == I2P_CONTROL_NETDB_IS_RESEEDING)
		{
			results << json::Quote (field) << ":" << (stats.isReseeding ? "true" : "false");
			return true;
		}
		return false;
	}

	/// Restart requires a published generation and no active drain.
	inline bool CanRequestControlRestart (
		const i2p::util::SupervisedRestart & policy, bool running, bool supportsGraceful, int gracefulSeconds)
	{
		return running && supportsGraceful && gracefulSeconds <= 0
			&& policy.Get () == i2p::util::SupervisedRestart::State::Ready && !policy.Generation ().empty ();
	}

	class I2PControlHandlers
	{
	public:
		I2PControlHandlers ();

		// methods
		void RouterInfoHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		/// Authenticated GetRate for the fixed traffic catalog.
		void GetRateHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void NetworkSettingHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void ClientServicesInfoHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void LocalDestinationInfoHandler (const boost::property_tree::ptree & params, std::ostringstream & results);

	protected:
		void InsertParam (std::ostringstream & ss, const std::string & name, int value) const;
		void InsertParam (std::ostringstream & ss, const std::string & name, double value) const;
		void InsertParam (
			std::ostringstream & ss, const std::string & name, const std::string & value, bool quotes = true) const;
		void InsertParam (
			std::ostringstream & ss, const std::string & name, const boost::property_tree::ptree & value) const;

	private:
		// RouterInfo
		typedef void (I2PControlHandlers::*RouterInfoRequestHandler) (std::ostringstream & results);
		void UptimeHandler (std::ostringstream & results);
		void VersionHandler (std::ostringstream & results);
		void StatusHandler (std::ostringstream & results);
		void NetDbKnownPeersHandler (std::ostringstream & results);
		void NetDbActivePeersHandler (std::ostringstream & results);
		void NetDbFloodfillsHandler (std::ostringstream & results);
		void NetDbLeaseSetsHandler (std::ostringstream & results);
		void NetDbFastPeersHandler (std::ostringstream & results);
		void NetDbHighCapacityPeersHandler (std::ostringstream & results);
		void NetDbIsReseedingHandler (std::ostringstream & results);
		void NetStatusHandler (std::ostringstream & results);
		void NetStatusV6Handler (std::ostringstream & results);
		void NetErrorHandler (std::ostringstream & results);
		void NetErrorV6Handler (std::ostringstream & results);
		void NetTestingHandler (std::ostringstream & results);
		void NetTestingV6Handler (std::ostringstream & results);
		void TunnelsParticipatingHandler (std::ostringstream & results);
		void TunnelsInboundHandler (std::ostringstream & results);
		void TunnelsOutboundHandler (std::ostringstream & results);
		void TunnelsSuccessRateHandler (std::ostringstream & results);
		void TunnelsTotalSuccessRateHandler (std::ostringstream & results);
		void TunnelsQueueHandler (std::ostringstream & results);
		void TunnelsTBMQueueHandler (std::ostringstream & results);
		void InboundBandwidth1S (std::ostringstream & results);
		void InboundBandwidth15S (std::ostringstream & results);
		void OutboundBandwidth1S (std::ostringstream & results);
		void OutboundBandwidth15S (std::ostringstream & results);
		void TransitBandwidth15S (std::ostringstream & results);
		void NetTotalReceivedBytes (std::ostringstream & results);
		void NetTotalSentBytes (std::ostringstream & results);
		void NetTotalTransitBytes (std::ostringstream & results);

		// NetworkSetting
		typedef void (I2PControlHandlers::*NetworkSettingRequestHandler) (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void InboundBandwidthLimit (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void OutboundBandwidthLimit (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void BandwidthShareLimit (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void NtcpPortSetting (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void SsuPortSetting (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);
		void UpnpSetting (
			const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results);

		// ClientServicesInfo
		typedef void (I2PControlHandlers::*ClientServicesInfoRequestHandler) (std::ostringstream & results);
		void I2PTunnelInfoHandler (std::ostringstream & results);
		void HTTPProxyInfoHandler (std::ostringstream & results);
		void SOCKSInfoHandler (std::ostringstream & results);
		void SAMInfoHandler (std::ostringstream & results);
		void BOBInfoHandler (std::ostringstream & results);
		void I2CPInfoHandler (std::ostringstream & results);

	private:
		std::map<std::string, RouterInfoRequestHandler> m_RouterInfoHandlers;
		std::map<std::string, NetworkSettingRequestHandler> m_NetworkSettingHandlers;
		std::map<std::string, ClientServicesInfoRequestHandler> m_ClientServicesInfoHandlers;
	};
}
}

#endif
