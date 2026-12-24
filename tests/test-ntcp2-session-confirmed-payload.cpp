/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test ntcp2 session confirmed payload.
 *
 * Validates NTCP2 SessionConfirmed block ordering and lengths:
 * RouterInfo first, optional Options, terminal Padding, and rejection
 * of duplicates, unknown blocks and overruns.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <vector>

#include "I2PEndian.h"
#include "NTCP2.h"

namespace
{
using Payload = std::vector<uint8_t>;

void AppendBe16 (Payload & out, uint16_t value)
{
	out.push_back (static_cast<uint8_t> (value >> 8));
	out.push_back (static_cast<uint8_t> (value));
}

void AppendBlock (Payload & out, uint8_t type, const Payload & data)
{
	assert (data.size () <= 0xFFFF);
	out.push_back (type);
	AppendBe16 (out, static_cast<uint16_t> (data.size ()));
	out.insert (out.end (), data.begin (), data.end ());
}

void AppendRouterInfoBlock (Payload & out, size_t riSize = 3)
{
	Payload data (riSize, 0); // first byte is the RouterInfo flag
	assert (!data.empty ());
	out.push_back (i2p::transport::eNTCP2BlkRouterInfo);
	AppendBe16 (out, static_cast<uint16_t> (data.size ()));
	out.insert (out.end (), data.begin (), data.end ());
}

bool Validate (const Payload & payload, size_t & riDataSize)
{
	return i2p::transport::ValidateNTCP2SessionConfirmedPayload (payload.data (), payload.size (), riDataSize);
}

bool Validate (const Payload & payload)
{
	size_t ignored = 0;
	return Validate (payload, ignored);
}

void TestNegotiatedPadding ()
{
	using namespace i2p::transport;
	using Range = NTCP2Padding::Range;
	std::array<uint8_t, 15> block;
	block.fill (0xff);
	NTCP2Padding::WriteOffer (block);
	// Java 2.14.1 OutboundNTCP2State, NTCP2Options.merge and
	// NTCPConnection.getPaddingSize. Limits include both ends.
	const std::array<uint8_t, 15> expected { 1, 0, 12, 0, 1, 0, 1 };
	assert (block == expected);
	NTCP2Padding policy;
	assert ((policy.SendRange (12, 19) == Range { 0, 16 }));
	assert ((policy.SendRange (4096, 4096) == Range { 0, 128 }));
	assert ((policy.SendRange (4096, 11) == Range { 0, 8 }));
	assert (!policy.SendRange (64, 3));
	constexpr auto maximum = NTCP2_UNENCRYPTED_FRAME_MAX_SIZE;
	assert (!policy.SendRange (maximum, 100));
	assert (!policy.SendRange (maximum - 3, 100));
	assert ((policy.SendRange (maximum - 4, 100) == Range { 0, 1 }));

	// The peer sends at zero and requests at least two sixteenths.
	// Our ceiling wins, then the 16-byte variation lowers the floor.
	Payload extended (13, 0xff);
	extended[0] = extended[1] = 0;
	extended[2] = 2;
	Payload frame;
	AppendRouterInfoBlock (frame);
	AppendBlock (frame, eNTCP2BlkOptions, extended);
	size_t ri = 0;
	assert (i2p::transport::ValidateNTCP2SessionConfirmedPayload (frame.data (), frame.size (), ri, &policy));
	assert ((policy.ReceiveRatios () == Range { 0, 0 }));
	assert ((policy.SendRange (4096, 1000) == Range { 240, 256 }));
	assert ((policy.SendRange (4096, 103) == Range { 84, 100 }));
	policy = policy.Merge (Payload (11, 0));
	assert ((policy.SendRange (4096, 1000) == Range { 240, 256 }));
	// Replacements use the original local limits, even after zero.
	policy = policy.Merge (Payload (12, 0));
	assert ((policy.SendRange (4096, 1000) == Range { 0, 0 }));
	policy = policy.Merge (NTCP2Padding::Offer);
	assert ((policy.ReceiveRatios () == Range { 0, 1 }));
	assert ((policy.SendRange (4096, 1000) == Range { 0, 128 }));
	// Reject a malformed suffix before publishing a negotiated value.
	frame.push_back (eNTCP2BlkPadding);
	assert (!i2p::transport::ValidateNTCP2SessionConfirmedPayload (frame.data (), frame.size (), ri, &policy));
	assert (ri == 0);
	assert ((policy.SendRange (4096, 1000) == Range { 0, 128 }));

	// A short Options block is accepted by Java's handshake callback
	// as a no-op (NTCP2Options.fromByteArray returns null); it must
	// not alter the previous padding snapshot.
	Payload shortOptions;
	AppendRouterInfoBlock (shortOptions);
	AppendBlock (shortOptions, eNTCP2BlkOptions, Payload (11, 0xFF));
	assert (i2p::transport::ValidateNTCP2SessionConfirmedPayload (
		std::span<const uint8_t> (shortOptions.data (), shortOptions.size ()), ri, &policy));
	assert ((policy.ReceiveRatios () == Range { 0, 1 }));
	assert ((policy.SendRange (4096, 1000) == Range { 0, 128 }));
	// A default snapshot cannot distinguish preservation from reset.
	policy = policy.Merge (extended);
	assert (i2p::transport::ValidateNTCP2SessionConfirmedPayload (
		shortOptions.data (), shortOptions.size (), ri, &policy));
	assert ((policy.ReceiveRatios () == Range { 0, 0 }));
	assert ((policy.SendRange (4096, 1000) == Range { 240, 256 }));
	Payload absent;
	AppendRouterInfoBlock (absent);
	assert (i2p::transport::ValidateNTCP2SessionConfirmedPayload (absent.data (), absent.size (), ri, &policy));
	assert ((policy.ReceiveRatios () == Range { 0, 1 }));
	assert ((policy.SendRange (4096, 1000) == Range { 0, 128 }));
}

void TestBlockReader ()
{
	using namespace i2p::transport;
	Payload frame;
	AppendBlock (frame, eNTCP2BlkDateTime, Payload { 1, 2, 3, 4 });
	AppendBlock (frame, eNTCP2BlkOptions, Payload { 0, 1, 0, 1 });
	AppendBlock (frame, 200, Payload { 0x55 });
	NTCP2BlockReader reader (std::span<const uint8_t> (frame.data (), frame.size ()));
	const auto first = reader.Next ();
	assert (first && first->type == eNTCP2BlkDateTime && first->headerOffset == 0);
	assert (first->payload.size () == 4 && first->payload.data () == frame.data () + 3);
	assert (first->payload[0] == 1 && first->payload[3] == 4);
	const auto second = reader.Next ();
	assert (second && second->type == eNTCP2BlkOptions && second->headerOffset == 7);
	assert (second->payload.size () == 4 && second->payload[3] == 1);
	const auto third = reader.Next ();
	assert (third && third->type == 200 && third->headerOffset == 14);
	assert (third->payload.size () == 1 && third->payload[0] == 0x55);
	assert (reader.Done ());
	const auto end = reader.Next ();
	assert (!end && end.error () == NTCP2BlockError::End);

	// Truncated headers keep the offset unchanged and report no payload.
	// Each fixture backs a short span with a full header of storage so
	// GCC 13 cannot infer an out-of-bounds header access from the span
	// length while the reader still sees only the truncated prefix.
	for (size_t trailing = 1; trailing < 3; ++trailing)
	{
		std::array<uint8_t, NTCP2_BLOCK_HEADER_SIZE> truncated { };
		NTCP2BlockReader shortReader (std::span<const uint8_t> (truncated.data (), trailing));
		const auto result = shortReader.Next ();
		assert (!result && result.error () == NTCP2BlockError::TruncatedHeader);
		assert (!shortReader.Done () && shortReader.Offset () == 0);

		// A complete first block leaves the same short prefix at a
		// nonzero cursor. Preserve the last complete header.
		std::array<uint8_t, 2 * NTCP2_BLOCK_HEADER_SIZE> suffix { };
		suffix[0] = eNTCP2BlkOptions;
		suffix[1] = 0;
		suffix[2] = 0;
		for (size_t i = 0; i < trailing; ++i)
			suffix[NTCP2_BLOCK_HEADER_SIZE + i] = 0xff;
		NTCP2BlockReader afterBlock (
			std::span<const uint8_t> (suffix.data (), NTCP2_BLOCK_HEADER_SIZE + trailing));
		assert (afterBlock.Next ());
		const auto tail = afterBlock.Next ();
		assert (!tail && tail.error () == NTCP2BlockError::TruncatedHeader);
		assert (afterBlock.Offset () == NTCP2_BLOCK_HEADER_SIZE);
		assert (afterBlock.LastType () == eNTCP2BlkOptions && afterBlock.LastDeclaredSize () == 0);
	}

	// A declared length past the end is rejected before exposing a view.
	Payload overflow { static_cast<uint8_t> (eNTCP2BlkPadding), 0, 10, 0 };
	NTCP2BlockReader overflowReader (std::span<const uint8_t> (overflow.data (), overflow.size ()));
	const auto over = overflowReader.Next ();
	assert (!over && over.error () == NTCP2BlockError::LengthOverflow);
	assert (overflowReader.LastType () == eNTCP2BlkPadding && overflowReader.LastDeclaredSize () == 10);

	// An empty payload is exhausted immediately.
	const std::span<const uint8_t> emptyPayload;
	NTCP2BlockReader emptyReader (emptyPayload);
	assert (emptyReader.Done ());
	const auto empty = emptyReader.Next ();
	assert (!empty && empty.error () == NTCP2BlockError::End);

	// A max-size frame cannot produce an overflow or an out-of-range span.
	Payload large;
	AppendBlock (large, eNTCP2BlkPadding, Payload (i2p::transport::NTCP2_UNENCRYPTED_FRAME_MAX_SIZE - 3, 0));
	NTCP2BlockReader largeReader (std::span<const uint8_t> (large.data (), large.size ()));
	const auto block = largeReader.Next ();
	assert (block && block->type == eNTCP2BlkPadding);
	assert (block->payload.size () == i2p::transport::NTCP2_UNENCRYPTED_FRAME_MAX_SIZE - 3);
	assert (block->payload.data () == large.data () + 3 && largeReader.Done ());
}
}

int main ()
{
	TestNegotiatedPadding ();
	TestBlockReader ();
	static_assert (i2p::transport::NTCP2_SESSION_CONFIRMED_PART2_MIN_SIZE == 459,
		"Java 2.14.0 InboundEstablishState.MSG3P2_MIN is 459");
	static_assert (i2p::transport::NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE == 4048,
		"Java 2.14.0 InboundEstablishState.MSG3P2_MAX is 4096 - 48");

	// RouterInfo block only.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		size_t riDataSize = 0;
		assert (Validate (payload, riDataSize));
		assert (riDataSize == 16);
	}

	// RouterInfo followed by optional Options and a final Padding block.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkOptions, Payload (12, 0));
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload (7, 0));
		assert (Validate (payload));
	}

	// Span overload matches the pointer overload.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		size_t riDataSize = 0;
		assert (i2p::transport::ValidateNTCP2SessionConfirmedPayload (
			std::span<const uint8_t> (payload.data (), payload.size ()), riDataSize));
		assert (riDataSize == 16);

		// Neither overload may retain a length from a previous frame.
		payload.pop_back ();
		assert (!i2p::transport::ValidateNTCP2SessionConfirmedPayload (
			std::span<const uint8_t> (payload), riDataSize));
		assert (riDataSize == 0);
		riDataSize = 16;
		assert (!Validate (payload, riDataSize));
		assert (riDataSize == 0);
	}

	// RouterInfo + Padding (Options is optional).
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload ());
		assert (Validate (payload));
	}

	// Largest RouterInfo block accepted by the common RouterInfo limit.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, i2p::data::MAX_RI_BUFFER_SIZE + 1);
		assert (Validate (payload));
	}

	// Wrong first block type.
	{
		Payload payload;
		AppendBlock (payload, i2p::transport::eNTCP2BlkOptions, Payload (12, 0));
		assert (!Validate (payload));
	}

	// Empty or truncated RouterInfo block.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 1);
		payload.pop_back ();
		assert (!Validate (payload));
	}
	{
		Payload payload;
		AppendBlock (payload, i2p::transport::eNTCP2BlkRouterInfo, Payload ());
		assert (!Validate (payload));
	}

	// RouterInfo block larger than MAX_RI_BUFFER_SIZE + flag.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, i2p::data::MAX_RI_BUFFER_SIZE + 2);
		assert (!Validate (payload));
	}

	// Blocks that are not allowed in the handshake.
	const uint8_t illegalBlocks[] = { static_cast<uint8_t> (i2p::transport::eNTCP2BlkDateTime),
		static_cast<uint8_t> (i2p::transport::eNTCP2BlkI2NPMessage),
		static_cast<uint8_t> (i2p::transport::eNTCP2BlkTermination), 200 };
	for (uint8_t type : illegalBlocks)
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, type, Payload (16, 0));
		assert (!Validate (payload));
	}

	// Options after Padding.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload ());
		AppendBlock (payload, i2p::transport::eNTCP2BlkOptions, Payload (12, 0));
		assert (!Validate (payload));
	}

	// Duplicate Options.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkOptions, Payload (12, 0));
		AppendBlock (payload, i2p::transport::eNTCP2BlkOptions, Payload (12, 0));
		assert (!Validate (payload));
	}

	// Duplicate Padding (the first Padding is not last).
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload ());
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload ());
		assert (!Validate (payload));
	}

	// Padding followed by arbitrary trailing bytes is not a valid block.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload ());
		payload.push_back (0);
		assert (!Validate (payload));
	}

	// Truncated block header after RouterInfo.
	for (size_t trailing = 1; trailing < 3; ++trailing)
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		payload.insert (payload.end (), trailing, 0);
		assert (!Validate (payload));
	}

	// Block length runs past the end of the frame.
	{
		Payload payload;
		AppendRouterInfoBlock (payload, 16);
		payload.push_back (i2p::transport::eNTCP2BlkOptions);
		AppendBe16 (payload, 100);
		payload.push_back (0);
		assert (!Validate (payload));
	}

	// RouterInfo block length runs past the end of the frame.
	{
		Payload payload;
		payload.push_back (i2p::transport::eNTCP2BlkRouterInfo);
		AppendBe16 (payload, 100);
		payload.push_back (0);
		assert (!Validate (payload));
	}

	// Empty payload and null pointer are rejected without touching memory.
	{
		Payload payload;
		assert (!Validate (payload));
		size_t riDataSize = 123;
		assert (!i2p::transport::ValidateNTCP2SessionConfirmedPayload (nullptr, 0, riDataSize));
		assert (riDataSize == 0);
	}

	return 0;
}
