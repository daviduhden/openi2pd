/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ephemeral hybrid Noise peer for manual Java interop.
 *
 * Exchange fixed-width messages only through the harness pipes.
 * No daemon state, credentials, key files or network listeners.
 */

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "NTCP2.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "PostQuantum.h"
#include "SSU2Session.h"

namespace
{
#if OPENSSL_PQ
using namespace i2p::crypto;
using Bytes = std::span<uint8_t>;

void Require (bool ok)
{
	if (!ok) throw std::runtime_error ("hybrid exchange failed");
}

void Transfer (bool send, Bytes bytes)
{
	if (send)
		Require (std::fwrite (bytes.data (), 1, bytes.size (), stdout) == bytes.size () && !std::fflush (stdout));
	else
		Require (std::fread (bytes.data (), 1, bytes.size (), stdin) == bytes.size ());
}

template <size_t Size> struct Secret
{
	uint8_t bytes[Size] { };
	~Secret () { OPENSSL_cleanse (bytes, Size); }
};

// The Java endpoint drives the canonical pattern. Exercise the
// native state and provider without creating network sockets.
void Exchange ()
{
	std::array<uint8_t, 4> spec { };
	Transfer (false, spec);
	const auto [family, rank, initiate, padded] = spec;
	Require (family <= 2 && rank <= 2 && !(family == 1 && rank == 2) && initiate <= 1 && padded <= 1);
	const bool alice = initiate != 0, ik = family == 2;
	const auto type = static_cast<i2p::data::CryptoKeyType> (5 + rank);
	auto kem = CreateMLKEMKeys (type);
	Require (kem && CanPublishPQ (3 + rank));
	X25519Keys local, ephemeral;
	Require (local.GenerateKeys () && ephemeral.GenerateKeys ());
	std::array<uint8_t, 32> bob { }, remote { }, peerStatic { };
	if (!alice) std::memcpy (bob.data (), local.GetPublicKey (), bob.size ());
	Transfer (!alice, bob);
	NoiseSymmetricState state;
	Require (ik		 ? InitNoiseIKStateMLKEM (state, type, bob.data ())
			: family ? InitNoiseXKStateMLKEM1 (state, type, bob.data ())
					 : InitNoiseXKStateMLKEM (state, type, bob.data ()));
	auto agree = [&] (X25519Keys & pair, const uint8_t * key)
	{
		Secret<32> shared;
		Require (pair.Agree (key, shared.bytes) && state.MixKey (shared.bytes));
	};
	auto field = [&] (bool send, Bytes clear)
	{
		std::vector<uint8_t> wire (clear.size () + 16);
		if (send) Require (state.Encrypt (clear.data (), wire.data (), clear.size ()));
		Transfer (send, wire);
		if (!send) Require (state.Decrypt (wire.data (), clear.data (), clear.size ()));
		state.MixHash (wire.data (), wire.size ());
	};
	for (int step = 1; step <= (ik ? 2 : 3); ++step)
	{
		const bool send = (step != 2) == alice;
		if (step <= 2)
		{
			std::array<uint8_t, 32> key { };
			if (send) std::memcpy (key.data (), ephemeral.GetPublicKey (), key.size ());
			Transfer (send, key);
			if (!send) remote = key;
			state.MixHash (key.data (), key.size ());
			if (step == 1)
			{
				agree (alice ? ephemeral : local, alice ? bob.data () : remote.data ());
				std::vector<uint8_t> pub (kem->GetKeyLen ());
				if (alice) Require (kem->GenerateKeys () && kem->GetPublicKey (pub.data ()));
				field (send, pub);
				if (!alice) Require (kem->SetPublicKey (pub.data ()));
			}
			else
			{
				agree (ephemeral, remote.data ());
				Secret<32> shared;
				std::vector<uint8_t> ciphertext (kem->GetCTLen ());
				if (!alice) Require (kem->Encaps (ciphertext.data (), shared.bytes));
				field (send, ciphertext);
				if (alice) Require (kem->Decaps (ciphertext.data (), shared.bytes));
				Require (state.MixKey (shared.bytes));
			}
		}
		if (step == (ik ? 1 : 3))
		{
			if (alice) std::memcpy (peerStatic.data (), local.GetPublicKey (), peerStatic.size ());
			field (send, peerStatic);
			if (ik) agree (local, alice ? bob.data () : peerStatic.data ());
		}
		if (step == (ik ? 2 : 3)) agree (alice ? local : ephemeral, alice ? remote.data () : peerStatic.data ());

		std::array<uint8_t, 16> payload { };
		const auto marker = static_cast<uint8_t> (step);
		if (send) payload.fill (marker);
		field (send, payload);
		for (auto byte : payload) Require (byte == marker);
		if (!family && padded && step <= 2)
		{
			std::vector<uint8_t> padding (i2p::transport::NTCP2GetMaxHandshakePadding (3 + rank, step == 2));
			Transfer (send, padding);
			state.MixHash (padding.data (), padding.size ());
		}
	}
	Secret<64> split;
	Require (HKDF (state.m_CK, nullptr, 0, "", split.bytes));
	for (size_t direction = 0; direction < 2; ++direction)
	{
		const bool send = alice == (direction == 0);
		const auto * key = split.bytes + 32 * direction;
		Secret<64> ssu;
		std::array<uint8_t, 32> intro { };
		std::vector<size_t> sizes { 3, 16, 1024, ik ? 4U : 12U };
		if (family == 1)
		{
			i2p::transport::SSU2PathMtu path;
			// SSU2 uses two 12-byte samples including the 16-byte tag.
			sizes = { 8 };
			Require (HKDF (key, nullptr, 0, "HKDFSSU2DataKeys", ssu.bytes));
			key = ssu.bytes;
			intro.fill (static_cast<uint8_t> (1 + direction));
			const auto version = static_cast<uint8_t> (3 + rank);
			// Compare actual Java payload delivery at each native
			// plateau, not identical timing or congestion algorithms.
			for (bool ipv6 : { true, false })
			{
				path.Reset (1500, ipv6, version, 0, false);
				const auto ceiling = path.Current ();
				for (int n = 0; n < 8; ++n) path.Timeout (128, ceiling);
				Require (path.Current () == ceiling);
				sizes.push_back (path.Current ());
				path.Ack (1, 128);
				for (int n = 0; n < 3; ++n) path.Timeout (ceiling, ceiling);
				Require (path.Current () < ceiling);
				sizes.push_back (path.Current ());
				path.Reset (1300, ipv6, version, 128, true);
				const auto floor = path.Current ();
				for (uint32_t n = 0; n < 128; ++n) path.Ack (n, floor);
				Require (path.Current () == floor);
				sizes.push_back (floor);
				for (uint32_t n = 128; n < 256; ++n)
				{
					path.Ack (n, path.Current ());
					Require (path.Current () <= 1300);
				}
				Require (path.Current () == 1300);
				sizes.push_back (path.Current ());
			}
			sizes.push_back (12);
		}
		for (size_t sequence = 0; sequence < sizes.size (); ++sequence)
		{
			// Noise uses four zero bytes and a little-endian counter.
			uint8_t nonce[12] { };
			i2p::transport::CreateNonce (sequence, nonce);
			std::vector<uint8_t> expected (sizes[sequence]);
			const bool close = sequence + 1 == sizes.size ();
			expected[0] = close ? (family == 1 ? 6 : 4) : 254;
			expected[1] = static_cast<uint8_t> ((expected.size () - 3) >> 8);
			expected[2] = static_cast<uint8_t> (expected.size () - 3);
			if (close && !ik) expected[10] = static_cast<uint8_t> (sequence);
			std::vector<uint8_t> plain (expected.size ());
			if (send) plain = expected;
			std::array<uint8_t, 16> header { };
			header[7] = static_cast<uint8_t> (1 + direction);
			header[11] = static_cast<uint8_t> (sequence);
			header[12] = i2p::transport::eSSU2Data;
			const size_t adSize = family == 1 ? header.size () : 0;
			auto encoded = header;
			std::vector<uint8_t> wire (plain.size () + 16);
			if (send)
				Require (AEADChaCha20Poly1305 (plain.data (), plain.size (), header.data (), adSize, key, nonce,
					wire.data (), wire.size (), true));
			if (!send && adSize) Transfer (false, encoded);
			if (!send) Transfer (false, wire);
			if (adSize)
			{
				Require (wire.size () >= 24);
				const auto * tail = wire.data () + wire.size ();
				const std::array masks { i2p::transport::CreateHeaderMask (intro.data (), tail - 24),
					i2p::transport::CreateHeaderMask (ssu.bytes + 32, tail - 12) };
				Require (masks[0] && masks[1]);
				auto transform = [&masks] (std::array<uint8_t, 16> value)
				{
					const auto bytes = std::as_bytes (std::span (masks));
					for (size_t i = 0; i < value.size (); ++i) value[i] ^= std::to_integer<uint8_t> (bytes[i]);
					return value;
				};
				if (send)
				{
					encoded = transform (header);
					Transfer (true, encoded);
				}
				else
				{
					for (auto offset : { 0U, 15U })
					{
						auto modified = encoded;
						modified[offset] ^= 1;
						const auto trial = transform (modified);
						Require (trial != header);
						Require (!AEADChaCha20Poly1305 (wire.data (), plain.size (), trial.data (), adSize, key, nonce,
							plain.data (), plain.size (), false));
					}
					const auto recovered = transform (encoded);
					Require (recovered == header);
					header = recovered;
				}
			}
			if (send)
				Transfer (true, wire);
			else
			{
				auto damaged = wire;
				damaged.back () ^= 1;
				Require (!AEADChaCha20Poly1305 (damaged.data (), plain.size (), header.data (), adSize, key, nonce,
					plain.data (), plain.size (), false));
				Require (AEADChaCha20Poly1305 (wire.data (), plain.size (), header.data (), adSize, key, nonce,
					plain.data (), plain.size (), false));
				Require (plain == expected);
				if (ik) Require (i2p::garlic::ValidateRatchetPayload (plain.data (), plain.size ()));
			}
		}
	}
}
#endif
}

int main ()
{
#if OPENSSL_PQ
	try
	{
		if (!i2p::crypto::InitCrypto (false)) return 1;
		Exchange ();
		i2p::crypto::TerminateCrypto ();
		return 0;
	}
	catch (...)
	{
		return 1;
	}
#else
	// The required provider lane cannot pass without hybrid support.
	return 1;
#endif
}
