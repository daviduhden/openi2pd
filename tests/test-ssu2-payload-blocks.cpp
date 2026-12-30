/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test SSU2 payload blocks.
 *
 * Negative framing matrix for the pure SSU2 decrypted-payload
 * validator: truncated headers, DateTime size, termination size/order,
 * padding order and the per-state block whitelist. No socket or session
 * is created.
 *
 */

#include <cassert>
#include <cstdint>
#include <vector>

#include "SSU2Session.h"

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
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathChallenge, std::vector<uint8_t> (7, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathChallenge, std::vector<uint8_t> (9, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathChallenge, std::vector<uint8_t> (8, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathResponse, std::vector<uint8_t> (7, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathResponse, std::vector<uint8_t> (9, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPathResponse, std::vector<uint8_t> (8, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayRequest, std::vector<uint8_t> (60, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayRequest, std::vector<uint8_t> (61, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayResponse, std::vector<uint8_t> (51, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayResponse, std::vector<uint8_t> (52, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayIntro, std::vector<uint8_t> (92, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkRelayIntro, std::vector<uint8_t> (93, 0))));
	assert (!Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPeerTest, std::vector<uint8_t> (18, 0))));
	assert (Validate (eSSU2SessionStateEstablished, Block (eSSU2BlkPeerTest, std::vector<uint8_t> (19, 0))));

	return 0;
}
