/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SSU2 control signature domains.
 */
#ifndef I2PD_SSU2_SIGNATURE_H
#define I2PD_SSU2_SIGNATURE_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include "I2PEndian.h"

namespace i2p::data
{
/// SSU2Util relay and peer test transcripts. The worker reconstructs
/// the 16-byte domain from the purpose. Neither a domain supplied by
/// the caller nor a trailing signature or relay token is accepted.
class SSU2SignatureInput final
{
public:
	enum class Purpose : uint8_t
	{
		RelayRequest = 1, BobReject, CharlieReject, CharlieAccept, AliceTest, CharlieTest
	};

	/// Bind peer roles to the local identity, wire version, exact
	/// field lengths and the SSU2 two-minute freshness window.
	/// Nonces are opaque. Zero is a possible random nonce.
	static std::optional<SSU2SignatureInput> Decode (Purpose kind, std::span<const uint8_t> payload,
		std::span<const uint8_t> local, uint64_t now) noexcept
	{
		std::string_view domain;
		switch (kind)
		{
		case Purpose::RelayRequest: domain = "RelayRequestData"; break;
		case Purpose::BobReject:
		case Purpose::CharlieReject:
		case Purpose::CharlieAccept: domain = "RelayAgreementOK"; break;
		case Purpose::AliceTest:
		case Purpose::CharlieTest: domain = "PeerTestValidate"; break;
		default: return {};
		}
		const auto nonzero = [] (std::span<const uint8_t> bytes)
		{
			return std::any_of (bytes.begin (), bytes.end (), [] (uint8_t b) { return b != 0; });
		};
		const bool request = kind == Purpose::RelayRequest;
		const bool test = kind == Purpose::AliceTest || kind == Purpose::CharlieTest;
		const bool reject = kind == Purpose::BobReject || kind == Purpose::CharlieReject;
		const size_t hashes = request || kind == Purpose::CharlieTest ? 64 : 32;
		const size_t fixed = request ? 14 : 10;
		if (local.size () != 32 || !nonzero (local) || payload.size () < hashes + fixed
			|| payload.size () > 96 || !nonzero (payload.first (32))
			|| (std::memcmp (payload.data (), local.data (), 32) == 0) != (kind == Purpose::BobReject))
			return {};
		if (hashes == 64 && (!nonzero (payload.subspan (32, 32))
			|| !std::memcmp (payload.data () + 32, local.data (), 32)
			|| !std::memcmp (payload.data (), payload.data () + 32, 32))) return {};
		const auto fields = payload.subspan (hashes);
		const auto size = fields[fixed - 1];
		// Charlie preserves Alice's version from PeerTest message 2.
		// Match IsSSU2OutOfSessionVersionAccepted for this copy only.
		const auto version = fields[test ? 0 : fixed - 2];
		const bool validVersion = kind == Purpose::CharlieTest
			? version >= 2 && version <= 4 : version == 2;
		if (fields.size () != fixed + size || !validVersion
			|| (request && !bufbe32toh (fields.data () + 4))
			|| (reject ? size != 0 : (size != 6 && size != 18))) return {};
		if (size && (!bufbe16toh (fields.data () + fixed) || !nonzero (fields.subspan (fixed + 2))))
			return {};
		const uint64_t timestamp = bufbe32toh (fields.data () + (test ? 5 : request ? 8 : 4));
		if ((timestamp > now ? timestamp - now : now - timestamp) > 120) return {};
		SSU2SignatureInput result;
		result.m_Kind = kind;
		result.m_Size = domain.size () + payload.size ();
		std::memcpy (result.m_Body.data (), domain.data (), domain.size ());
		std::memcpy (result.m_Body.data () + domain.size (), payload.data (), payload.size ());
		return result;
	}

	Purpose Kind () const noexcept { return m_Kind; }
	/// Borrow the exact transcript for signing or verification.
	std::span<const uint8_t> Body () const noexcept { return { m_Body.data (), m_Size }; }
	/// Only the hash and field bytes travel through local IPC.
	std::span<const uint8_t> Payload () const noexcept { return Body ().subspan (16); }

private:
	SSU2SignatureInput () = default;
	std::array<uint8_t, 112> m_Body {};
	size_t m_Size = 0;
	Purpose m_Kind = Purpose::RelayRequest;
};
}
#endif
