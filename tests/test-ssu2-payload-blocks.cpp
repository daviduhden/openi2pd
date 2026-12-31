/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test SSU2 payload blocks.
 *
 * Negative framing matrix for the pure SSU2 decrypted-payload
 * validator: truncated headers, DateTime size, termination size/order,
 * padding order, PathChallenge/PathResponse lengths, the per-state block
 * whitelist and the RouterInfo block size boundary. No socket is opened;
 * the RouterInfo fit check uses a bare session object.
 *
 */

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <memory>
#include <vector>

#include "SSU2Session.h"
#include "SSU2.h"

namespace i2p::transport
{
struct SSU2PayloadBlockTestAccess
{
	static size_t CreateRouterInfoBlock (SSU2Session & session, uint8_t * buf, size_t len,
		std::shared_ptr<const i2p::data::RouterInfo::Buffer> ri)
	{
		return session.CreateRouterInfoBlock (buf, len, std::move (ri));
	}
};
} // namespace i2p::transport

namespace
{
std::vector<uint8_t> Block (uint8_t type, const std::vector<uint8_t> & payload)
{
	std::vector<uint8_t> out;
	out.push_back (type);
	out.push_back (static_cast<uint8_t> ((payload.size () >> 8) & 0xFF));
	out.push_back (static_cast<uint8_t> (payload.size () & 0xFF));
	out.insert (out.end (), payload.begin (), payload.end ());
	return out;
}

void Append (std::vector<uint8_t> & out, const std::vector<uint8_t> & block)
{
	out.insert (out.end (), block.begin (), block.end ());
}

bool Validate (i2p::transport::SSU2SessionState state, const std::vector<uint8_t> & payload)
{
	return i2p::transport::ValidateSSU2PayloadBlocks (state, payload.data (), payload.size ());
}
} // namespace

int main ()
{
	using i2p::transport::eSSU2SessionStateEstablished;
	using i2p::transport::eSSU2SessionStateSessionCreatedReceived;
	const std::vector<uint8_t> four (4, 0);

	// DateTime must be exactly four bytes.
	assert (Validate (eSSU2SessionStateEstablished, Block (i2p::transport::eSSU2BlkDateTime, four)));
	assert (!Validate (eSSU2SessionStateEstablished, Block (i2p::transport::eSSU2BlkDateTime, { 0, 0, 0 })));

	// A termination block is at least nine bytes and must be last except
	// for padding.
	assert (!Validate (
		eSSU2SessionStateEstablished, Block (i2p::transport::eSSU2BlkTermination, std::vector<uint8_t> (8, 0))));
	assert (Validate (
		eSSU2SessionStateEstablished, Block (i2p::transport::eSSU2BlkTermination, std::vector<uint8_t> (9, 0))));

	std::vector<uint8_t> afterTermination;
	Append (afterTermination, Block (i2p::transport::eSSU2BlkTermination, std::vector<uint8_t> (9, 0)));
	Append (afterTermination, Block (i2p::transport::eSSU2BlkDateTime, four));
	assert (!Validate (eSSU2SessionStateEstablished, afterTermination));

	std::vector<uint8_t> terminationThenPadding;
	Append (terminationThenPadding, Block (i2p::transport::eSSU2BlkTermination, std::vector<uint8_t> (9, 0)));
	Append (terminationThenPadding, Block (i2p::transport::eSSU2BlkPadding, { 0 }));
	assert (Validate (eSSU2SessionStateEstablished, terminationThenPadding));

	// Padding must be the final block; anything after it is rejected.
	std::vector<uint8_t> paddingThenDateTime;
	Append (paddingThenDateTime, Block (i2p::transport::eSSU2BlkPadding, { 0 }));
	Append (paddingThenDateTime, Block (i2p::transport::eSSU2BlkDateTime, four));
	assert (!Validate (eSSU2SessionStateEstablished, paddingThenDateTime));

	// Truncated block header and declared size overrun are rejected.
	assert (!Validate (eSSU2SessionStateEstablished, { i2p::transport::eSSU2BlkPadding }));
	assert (!Validate (eSSU2SessionStateEstablished, { i2p::transport::eSSU2BlkPadding, 0 }));
	std::vector<uint8_t> overrun = { i2p::transport::eSSU2BlkPadding, 0, 4, 0 };
	assert (!Validate (eSSU2SessionStateEstablished, overrun));

	// A block that is not permitted in the SessionCreated state is
	// rejected even when its frame is otherwise well formed (Termination
	// is only valid in the request/retry states).
	assert (!Validate (eSSU2SessionStateSessionCreatedReceived,
		Block (i2p::transport::eSSU2BlkTermination, std::vector<uint8_t> (9, 0))));

	// Empty payload is a valid block list (the caller decides whether a
	// state requires at least one block).
	assert (Validate (eSSU2SessionStateEstablished, { }));

	// Per-block minimum/exact lengths are rejected before any handler can
	// observe a later block in the same payload.
	using namespace i2p::transport;
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAddress, std::vector<uint8_t> (5, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAddress, std::vector<uint8_t> (6, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAddress, std::vector<uint8_t> (18, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAddress, std::vector<uint8_t> (7, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkNewToken, std::vector<uint8_t> (11, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkNewToken, std::vector<uint8_t> (12, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayTag, std::vector<uint8_t> (3, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayTag, std::vector<uint8_t> (4, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRouterInfo, std::vector<uint8_t> (1, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRouterInfo, { 0, 0 })));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRouterInfo, { 0, 1 })));
	assert (!Validate (eSSU2SessionStateSessionConfirmedSent, Block (eSSU2BlkRouterInfo, { 0, 0x12 })));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkI2NPMessage, std::vector<uint8_t> (8, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkI2NPMessage, std::vector<uint8_t> (9, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkFirstFragment, std::vector<uint8_t> (9, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkFirstFragment, std::vector<uint8_t> (10, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkFollowOnFragment, std::vector<uint8_t> (5, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkFollowOnFragment, std::vector<uint8_t> (6, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, std::vector<uint8_t> (4, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, std::vector<uint8_t> (6, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, std::vector<uint8_t> (5, 0))));
	// No ACK range may cross packet zero or consume zero positions.
	// A terminal NACK-only range can consume the last missing number.
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, { 0, 0, 0, 1, 2 })));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 0, 0 })));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 2, 2 })));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 2, 1, 1, 0 })));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 3, 0 })));

	// The range below a NACK gap acknowledges packet 0 only if its
	// count is nonzero. The same ACK cannot confirm an unsent packet.
	auto first = Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 2, 1 });
	SSU2PayloadInfo info;
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionConfirmedSent, first.data (), first.size (), &info));
	assert (info.ConfirmsSession (4) && !info.ConfirmsSession (3));
	Append (first, Block (eSSU2BlkTermination, std::vector<uint8_t> (9, 0)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionConfirmedSent, first.data (), first.size (), &info));
	assert (!info.ConfirmsSession (4) && info.termination == 0);
	first = Block (eSSU2BlkAck, { 0, 0, 0, 3, 0, 3, 0 });
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionConfirmedSent, first.data (), first.size (), &info));
	assert (!info.ConfirmsSession (4));
	// Java accepts any framed PathChallenge/PathResponse length; the
	// handlers bound forwarding and only an exact 8-byte response completes
	// migration. The global frame overrun checks still apply.
	for (size_t pathSize : { size_t { 0 }, size_t { 7 }, size_t { 8 }, size_t { 9 }, size_t { 64 } })
	{
		assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathChallenge, std::vector<uint8_t> (pathSize, 0))));
		assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathResponse, std::vector<uint8_t> (pathSize, 0))));
	}
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayRequest, std::vector<uint8_t> (60, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayRequest, std::vector<uint8_t> (61, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayResponse, std::vector<uint8_t> (51, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayResponse, std::vector<uint8_t> (52, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayIntro, std::vector<uint8_t> (92, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayIntro, std::vector<uint8_t> (93, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPeerTest, std::vector<uint8_t> (18, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPeerTest, std::vector<uint8_t> (19, 0))));

	// Java SSU2Payload clears request-flood when the decompressed RI is at
	// least 3 KiB; only a newly accepted/updated RouterInfo is forwarded.
	static_assert (SSU2_ROUTER_INFO_MAX_FLOOD_SIZE == 3 * 1024);
	assert (IsSSU2RouterInfoFloodAllowed (true, true, SSU2_ROUTER_INFO_MAX_FLOOD_SIZE - 1));
	assert (!IsSSU2RouterInfoFloodAllowed (true, true, SSU2_ROUTER_INFO_MAX_FLOOD_SIZE));
	assert (!IsSSU2RouterInfoFloodAllowed (true, true, SSU2_ROUTER_INFO_MAX_FLOOD_SIZE + 1));
	assert (!IsSSU2RouterInfoFloodAllowed (false, true, 128));
	assert (!IsSSU2RouterInfoFloodAllowed (true, false, 128));

	// An uncompressed RouterInfo block that exactly fills the supplied
	// capacity must be copied without gzip. One byte short must not be
	// misreported as an uncompressed exact fit.
	{
		std::vector<uint8_t> raw (256);
		uint32_t state = 0x12345678;
		for (auto & byte : raw)
		{
			state = state * 1664525u + 1013904223u;
			byte = static_cast<uint8_t> (state >> 24);
		}
		auto ri = std::make_shared<i2p::data::RouterInfo::Buffer> (raw.data (), raw.size ());
		i2p::transport::SSU2Server server;
		i2p::transport::SSU2Session session (server);
		std::vector<uint8_t> out (raw.size () + 16, 0xA5);
		const size_t exact = i2p::transport::SSU2PayloadBlockTestAccess::CreateRouterInfoBlock (
			session, out.data (), raw.size () + 5, ri);
		assert (exact == raw.size () + 5);
		assert (out[0] == i2p::transport::eSSU2BlkRouterInfo);
		assert (out[3] == 0);
		assert (out[4] == i2p::transport::SSU2_ROUTER_INFO_FRAG_SINGLE);
		assert (bufbe16toh (out.data () + 1) == raw.size () + 2);
		assert (std::equal (raw.begin (), raw.end (), out.begin () + 5));
		assert (out[exact] == 0xA5);

		std::fill (out.begin (), out.end (), 0xA5);
		const size_t tooSmall = i2p::transport::SSU2PayloadBlockTestAccess::CreateRouterInfoBlock (
			session, out.data (), raw.size () + 4, ri);
		assert (tooSmall == 0);
		assert (out[0] == 0xA5);
	}

	return 0;
}
