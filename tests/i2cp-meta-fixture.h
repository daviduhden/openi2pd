/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Signed MetaLeaseSet DatabaseStore fixture for I2CP lookup tests.
 */

#pragma once

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

#include "I2PEndian.h"
#include "I2NPProtocol.h"
#include "Identity.h"
#include "LeaseSet.h"

namespace
{
std::vector<uint8_t> MakeMeta (const i2p::data::PrivateKeys & keys, uint32_t published)
{
	using namespace i2p::data;
	auto identity = keys.GetPublic ();
	const auto size = identity->GetFullLen ();
	// The signed prefix includes type 7. The store payload omits it.
	std::vector<uint8_t> body (1 + size + 8 + 2 + 1 + 40 + 1, 0);
	body[0] = NETDB_STORE_TYPE_META_LEASESET2;
	assert (identity->ToBuffer (body.data () + 1, size) == size);
	auto header = body.data () + 1 + size;
	htobe32buf (header, published);
	htobe16buf (header + 4, 300);
	header[10] = 1;
	auto entry = header + 11;
	std::memset (entry, 0x42, 32);
	entry[34] = NETDB_STORE_TYPE_STANDARD_LEASESET2;
	htobe32buf (entry + 36, published + 300);
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (body.data (), static_cast<int> (body.size ()), signature.data ()));
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, identity->GetIdentHash ().data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = body[0];
	payload.insert (payload.end (), body.begin () + 1, body.end ());
	payload.insert (payload.end (), signature.begin (), signature.end ());
	return payload;
}
}
