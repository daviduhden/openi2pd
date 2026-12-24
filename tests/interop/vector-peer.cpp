/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: differential interoperability vectors.
 *
 * Runs the checked-in Java-derived I2NP, I2CP and SAM vectors through
 * the production parsers and prints one normalized JSON object for
 * tests/interop/check-vectors.pl --binary. It opens no socket, starts
 * no router and does not read the clock.
 *
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <openssl/sha.h>

#include "I2CP.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "NetDb.hpp"
#include "SAM.h"

namespace
{
using namespace i2p;

constexpr size_t MAX_VECTOR_SIZE = 1024 * 1024;

std::string Hex (const uint8_t * data, size_t len)
{
	std::string out;
	out.reserve (len * 2);
	static constexpr char digits[] = "0123456789abcdef";
	for (size_t i = 0; i < len; i++)
	{
		out.push_back (digits[data[i] >> 4]);
		out.push_back (digits[data[i] & 0x0f]);
	}
	return out;
}

std::string JsonString (std::string_view value)
{
	std::string out ("\"");
	for (unsigned char ch : value)
	{
		switch (ch)
		{
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\b': out += "\\b"; break;
			case '\f': out += "\\f"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (ch < 0x20)
				{
					char buffer[7];
					std::snprintf (buffer, sizeof (buffer), "\\u%04x", ch);
					out += buffer;
				}
				else
					out.push_back (static_cast<char> (ch));
		}
	}
	out.push_back ('"');
	return out;
}

bool ReadVector (const char * path, std::vector<uint8_t> & bytes)
{
	if (!path || !*path) return false;
	std::ifstream input (path, std::ios::binary);
	if (!input) return false;
	input.seekg (0, std::ios::end);
	const std::streamoff length = input.tellg ();
	if (length < 0 || static_cast<uint64_t> (length) > MAX_VECTOR_SIZE) return false;
	input.seekg (0, std::ios::beg);
	bytes.resize (static_cast<size_t> (length));
	if (!bytes.empty ()
		&& !input.read (reinterpret_cast<char *> (bytes.data ()), static_cast<std::streamsize> (bytes.size ())))
		return false;
	return true;
}

const char * LookupTypeName (uint8_t type)
{
	switch (type)
	{
		case DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP: return "LS";
		case DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP: return "RI";
		case DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP: return "EXPL";
		default: return "ANY";
	}
}

void AppendHexArray (std::string & out, const std::vector<data::IdentHash> & hashes)
{
	out += '[';
	for (size_t i = 0; i < hashes.size (); i++)
	{
		if (i) out += ',';
		out += '"';
		out += Hex (hashes[i].data (), 32);
		out += '"';
	}
	out += ']';
}

bool BuildDatabaseLookup (const uint8_t * payload, size_t len, std::string & out)
{
	if (!payload || len < 67) return false;
	const data::IdentHash key (payload);
	const data::IdentHash from (payload + 32);
	if (key.IsZero () || from.IsZero ()) return false;
	const uint8_t flags = payload[64];
	const uint8_t lookupType = flags & DATABASE_LOOKUP_TYPE_FLAGS_MASK;
	size_t offset = 65;
	bool hasTunnel = false;
	uint32_t tunnelID = 0;
	if (flags & DATABASE_LOOKUP_DELIVERY_FLAG)
	{
		if (len < offset + 4 + 2) return false;
		tunnelID = bufbe32toh (payload + offset);
		offset += 4;
		hasTunnel = true;
	}
	if (len < offset + 2) return false;
	const size_t numPeers = bufbe16toh (payload + offset);
	offset += 2;
	if (numPeers > DATABASE_LOOKUP_MAX_NUM_PEERS || numPeers > (len - offset) / 32) return false;
	std::vector<data::IdentHash> peers;
	peers.reserve (numPeers);
	for (size_t i = 0; i < numPeers; i++)
	{
		peers.emplace_back (payload + offset + i * 32);
		if (peers.back ().IsZero ()) return false;
	}
	offset += numPeers * 32;
	const bool encryptReply = flags & DATABASE_LOOKUP_ENCRYPTION_FLAG;
	const bool ratchetReply = flags & DATABASE_LOOKUP_RATCHET_FLAG;
	data::DatabaseLookupReplyKey replyKey;
	const uint8_t * replyBlock = payload + offset;
	const size_t replyAvailable = len - offset;
	if (encryptReply || ratchetReply)
	{
		// The production handler rejects 0x12 (derived-key ratchet)
		// fail-closed; ParseDatabaseLookupReplyKey models that decision.
		if (!data::ParseDatabaseLookupReplyKey (replyBlock, replyAvailable, flags, replyKey))
			return false;
	}
	out += "{\"excluded_peers\":";
	AppendHexArray (out, peers);
	out += ",\"flags\":" + std::to_string (flags);
	out += ",\"from_hash\":\"" + Hex (from.data (), 32) + "\"";
	out += ",\"lookup_type\":\"" + std::string (LookupTypeName (lookupType)) + "\"";
	out += ",\"reply\":";
	if (!encryptReply && !ratchetReply)
		out += "null";
	else if (ratchetReply && !encryptReply)
		out += "{\"key\":\"" + Hex (replyKey.key.data (), 32) + "\",\"kind\":\"ratchet_tag\",\"num_tags\":"
			+ std::to_string (replyBlock[32]) + ",\"tag\":\"" + Hex (replyKey.tag.data (), 8) + "\"}";
	else
		out += "{\"key\":\"" + Hex (replyKey.key.data (), 32) + "\",\"kind\":\"elgamal\",\"num_tags\":"
			+ std::to_string (replyBlock[32]) + ",\"tag\":\"" + Hex (replyKey.tag.data (), 32) + "\"}";
	out += ",\"reply_tunnel\":";
	out += hasTunnel ? std::to_string (tunnelID) : "null";
	out += ",\"search_key\":\"" + Hex (key.data (), 32) + "\"}";
	return true;
}

bool BuildI2NP (const std::vector<uint8_t> & bytes, std::string & out)
{
	if (bytes.size () < I2NP_HEADER_SIZE)
	{
		out = "{\"ok\":false}";
		return true;
	}
	const size_t declared = bufbe16toh (bytes.data () + I2NP_HEADER_SIZE_OFFSET);
	if (bytes.size () - I2NP_HEADER_SIZE != declared
		|| !ValidateFullI2NPMessage (std::span<const uint8_t> (bytes), I2NPReadMode::Typed))
	{
		out = "{\"ok\":false}";
		return true;
	}
	const uint8_t type = bytes[I2NP_HEADER_TYPEID_OFFSET];
	const uint32_t messageID = bufbe32toh (bytes.data () + I2NP_HEADER_MSGID_OFFSET);
	const uint64_t expiration = bufbe64toh (bytes.data () + I2NP_HEADER_EXPIRATION_OFFSET);
	const uint8_t * payload = bytes.data () + I2NP_HEADER_SIZE;
	const size_t payloadLen = bytes.size () - I2NP_HEADER_SIZE;
	uint8_t digest[SHA256_DIGEST_LENGTH] {};
	const bool checksumValid
		= SHA256 (payload, payloadLen, digest) && digest[0] == bytes[I2NP_HEADER_CHKS_OFFSET];
	const std::string checksum = checksumValid ? "true" : "false";
	std::string trailer = ",\"expiration\":" + std::to_string (expiration)
		+ ",\"message_id\":" + std::to_string (messageID) + ",\"size\":" + std::to_string (declared)
		+ ",\"type\":" + std::to_string (type) + "}";
	if (type == eI2NPDatabaseLookup)
	{
		std::string lookup;
		if (!BuildDatabaseLookup (payload, payloadLen, lookup))
		{
			out = "{\"ok\":false}";
			return true;
		}
		out = "{\"ok\":true,\"value\":{\"checksum_valid\":" + checksum + ",\"database_lookup\":" + lookup
			+ trailer + "}";
		return true;
	}
	if (type == eI2NPDatabaseSearchReply)
	{
		DatabaseSearchReply reply;
		if (!ParseDatabaseSearchReply (payload, payloadLen, reply) || reply.key.IsZero () || reply.from.IsZero ())
		{
			out = "{\"ok\":false}";
			return true;
		}
		out = std::string ("{\"ok\":true,\"value\":{\"checksum_valid\":") + checksum
			+ ",\"database_search_reply\":{\"from\":\"" + Hex (reply.from.data (), 32) + "\",\"key\":\""
			+ Hex (reply.key.data (), 32) + "\",\"peers\":";
		AppendHexArray (out, reply.peers);
		out += "}" + trailer + "}";
		return true;
	}
	return false;
}

bool BuildI2CP (const std::vector<uint8_t> & bytes, std::string & out)
{
	if (bytes.size () < 5) return false;
	const uint32_t length = bufbe32toh (bytes.data ());
	if (length != bytes.size () - 5) return false;
	const uint8_t type = bytes[4];
	const uint8_t * payload = bytes.data () + 5;
	if (type == client::I2CP_HOST_LOOKUP_MESSAGE)
	{
		client::I2CPHostLookupRequest request;
		if (client::ParseI2CPHostLookupMessage (payload, length, request) != client::I2CPHostLookupParse::Ok)
		{
			out = "{\"ok\":false}";
			return true;
		}
		out = "{\"ok\":true,\"value\":{\"host_lookup\":{\"hash\":\"" + Hex (request.hash.data (), 32)
			+ "\",\"lookup_type\":" + std::to_string (request.lookupType)
			+ ",\"request_id\":" + std::to_string (request.requestID)
			+ ",\"session_id\":" + std::to_string (request.sessionID)
			+ ",\"timeout\":" + std::to_string (request.timeout)
			+ "},\"length\":" + std::to_string (length) + ",\"type\":" + std::to_string (type) + "}}";
		return true;
	}
	if (type == client::I2CP_BLINDING_INFO_MESSAGE)
	{
		client::I2CPBlindingInfo info;
		std::string error;
		if (client::ParseI2CPBlindingInfoMessage (payload, length, info, error)
			!= client::eI2CPBlindingInfoOk)
		{
			out = "{\"ok\":false}";
			return true;
		}
		if (info.endpointType != client::eI2CPBlindingEndpointHash || length < 42)
		{
			out = "{\"ok\":false}";
			return true;
		}
		const uint16_t sessionID = bufbe16toh (payload);
		out = "{\"ok\":true,\"value\":{\"blinding_info\":{\"auth_type\":"
			+ std::to_string (static_cast<unsigned> (info.authType))
			+ ",\"blind_type\":" + std::to_string (static_cast<unsigned> (info.blindType))
			+ ",\"endpoint_type\":" + std::to_string (static_cast<unsigned> (info.endpointType))
			+ ",\"expiration_seconds\":" + std::to_string (info.expiration / 1000)
			+ ",\"hash\":\"" + Hex (payload + 10, 32) + "\",\"session_id\":" + std::to_string (sessionID)
			+ "},\"length\":" + std::to_string (length) + ",\"type\":" + std::to_string (type) + "}}";
		return true;
	}
	return false;
}

bool BuildSAM (const std::vector<uint8_t> & bytes, std::string & out)
{
	const std::string_view line (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	int version = 0;
	const auto result = client::NegotiateSAMHandshake (line, version);
	if (result == client::SAMHandshakeResult::eSAMHandshakeInvalid)
	{
		out = "{\"ok\":false}";
		return true;
	}
	std::string reply;
	if (result == client::SAMHandshakeResult::eSAMHandshakeOk)
	{
		reply = "HELLO REPLY RESULT=OK VERSION=3.";
		reply += std::to_string (version % 10);
		reply += '\n';
	}
	else
		reply = "HELLO REPLY RESULT=NOVERSION\n";
	out = "{\"ok\":true,\"value\":{\"sam_reply\":" + JsonString (reply) + "}}";
	return true;
}
} // namespace

int main (int argc, char ** argv)
{
	if (argc != 4 || std::strcmp (argv[1], "--case") != 0)
	{
		std::cerr << "usage: interop-vector-peer --case CASE_ID INPUT\n";
		return 2;
	}
	const std::string_view caseID (argv[2]);
	std::vector<uint8_t> bytes;
	if (!ReadVector (argv[3], bytes))
	{
		std::cerr << "cannot read vector input\n";
		return 2;
	}
	std::string output;
	bool ok = false;
	if (caseID.starts_with ("i2np-"))
		ok = BuildI2NP (bytes, output);
	else if (caseID.starts_with ("i2cp-"))
		ok = BuildI2CP (bytes, output);
	else if (caseID.starts_with ("sam-"))
		ok = BuildSAM (bytes, output);
	if (!ok)
	{
		std::cerr << "unsupported vector case\n";
		return 2;
	}
	std::cout << output << '\n';
	return 0;
}
