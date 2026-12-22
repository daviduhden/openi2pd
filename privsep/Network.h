/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: authenticated network worker batches.
 */

#ifndef I2PD_PRIVSEP_NETWORK_H
#define I2PD_PRIVSEP_NETWORK_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include "DatagramTransport.h"
#include "StreamTransport.h"
#include "Protocol.h"

namespace i2p::privsep
{
/// A decoded batch borrows its datagram bytes from the message.
/// The caller must retain the message until consumption ends.
struct NetworkBatch
{
	using Address = i2p::transport::DatagramAddress;
	struct Entry
	{
		Address address;
		std::string_view bytes;
	};
	uint64_t generation = 0;
	uint8_t count = 0;
	uint8_t sentMask = 0;
	std::array<Entry, 8> entries { };

	/// Encode a trusted, previously bounded batch.
	std::string EncodePayload (MessageType type) const
	{
		PayloadWriter writer;
		writer.WriteU64BE (generation);
		writer.WriteU8 (count);
		if (type == MessageType::NetworkReply) writer.WriteU8 (sentMask);
		for (size_t i = 0; i < count && i < entries.size (); ++i)
		{
			const auto & item = entries[i];
			writer.WriteU8 (item.address.v6 ? 6 : 4);
			writer.WriteU16 (item.address.port);
			writer.WriteBytes (item.address.ip);
			if (type != MessageType::ConfigureNetwork && type != MessageType::ConfigureStream)
			{
				writer.WriteU16 (static_cast<uint16_t> (item.bytes.size ()));
				writer.WriteRaw (item.bytes);
			}
		}
		return writer.Data ();
	}

	/*
	 * Family, port and address-byte shape shared by wire decoding and the
	 * local datagram admission path. An IPv4 address must be right-padded
	 * with zeroes; an IPv6 address must not use the IPv4-mapped prefix.
	 */
	static bool IsWellFormedAddress (const Address & address)
	{
		if (!address.port) return false;
		const auto zero = [] (uint8_t b) { return b == 0; };
		if (!address.v6)
			return std::all_of (address.ip.begin () + 4, address.ip.end (), zero);
		return !(std::all_of (address.ip.begin (), address.ip.begin () + 10, zero) && address.ip[10] == 255
			&& address.ip[11] == 255);
	}

	/// Validate every entry before authorizing any socket operation.
	static std::optional<NetworkBatch> Parse (
		const Message & message, MessageType type, uint32_t request, uint64_t expectedGeneration, uint8_t submitted = 0)
	{
		if (!request || message.requestId != request || message.type != type || submitted > 8) return { };
		const bool stream = type == MessageType::ConfigureStream;
		const bool configure = type == MessageType::ConfigureNetwork || stream;
		if (!configure && type != MessageType::NetworkReply && type != MessageType::NetworkExchange) return { };
		PayloadReader reader (message.payload);
		auto generationId = reader.ReadU64BE ();
		auto size = reader.ReadU8 ();
		if (!generationId || !*generationId || (!configure && *generationId != expectedGeneration) || !size || *size > 8
			|| (configure && ((!stream && !*size) || *size > 2)))
			return { };
		NetworkBatch result;
		result.generation = *generationId;
		result.count = *size;
		if (type == MessageType::NetworkReply)
		{
			auto sent = reader.ReadU8 ();
			if (!sent || (*sent >> submitted)) return { };
			result.sentMask = *sent;
		}
		for (size_t i = 0; i < result.count; ++i)
		{
			auto family = reader.ReadU8 ();
			auto port = reader.ReadU16 ();
			auto ip = reader.ReadRaw (16);
			if (!family || (*family != 4 && *family != 6) || !port || !ip) return { };
			auto & item = result.entries[i];
			auto & address = item.address;
			address.v6 = *family == 6;
			address.port = *port;
			std::memcpy (address.ip.data (), ip->data (), 16);
			if (!IsWellFormedAddress (address)) return { };
			if (configure)
			{
				if (i && address.v6 == result.entries[0].address.v6) return { };
				continue;
			}
			auto length = reader.ReadU16 ();
			if (!length || *length < 32 || *length > 1500) return { };
			auto bytes = reader.ReadRaw (*length);
			if (!bytes) return { };
			item.bytes = *bytes;
		}
		if (!reader.Done ()) return { };
		return result;
	}
};

#if defined(__linux__)
/// Allocate an unstarted, single-use Linux UDP worker client.
std::shared_ptr<i2p::transport::DatagramTransport> MakeNetworkTransport ();
/// Adopt the authenticated child channel. No file delegation.
int RunNetworkWorker (int fd);
/// Allocate a single-use client for a separate TCP worker.
std::shared_ptr<i2p::transport::StreamTransport> MakeStreamTransport ();
class Channel;
/// Enter only from the sandboxed, authenticated network worker.
int RunStreamWorker (Channel & channel, const Message & first);
#endif
}
#endif
