/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: b33offlinekeys.
 *
 * Generates a daily b33 offline-key batch from a destination key file
 * and writes the combined online/b33 key file that the router is given.
 * The batch is bounded by the 16-bit day count, and plaintext private
 * material is cleansed.
 *
 */

#include <iostream>
#include <stdlib.h>
#include <inttypes.h>
#include <charconv>
#include <limits>
#include <vector>
#include <string.h>
#include <memory>
#include <array>
#include <openssl/crypto.h>
#include "Blinding.h"
#include "I2PEndian.h"
#include "Crypto.h"
#include "Identity.h"
#include "Modern.h"
#include "Timestamp.h"
#include "common/file.hpp"
#include "common/key.hpp"
#include "common/keys.hpp"
#include "common/crypto.hpp"
#include "common/secret.hpp"

const int kMaxDays = 0xFFFF; // the number of keys in the batch is two bytes

/// @brief Build the daily b33 offline-key batch for a destination.
///
/// Layout (unchanged): `version || identHash || numKeys || per-day
/// records`, where each record is `expires || transientSigType ||
/// transientPublicKey || signature by the blinded key ||
/// transientPrivateKey`. Day `i` expires at the end of that UTC day,
/// and the batch day count is bounded by the two-byte count field, so
/// the allocation is `header + days * keyLen` and stays small.
/// Every transient key is blinded and signed by the destination's
/// blinded signing key, which is what lets a b33 address rotate daily
/// while the destination private key stays offline. Intermediate
/// private material is owned by SecureBuffer and wiped on every path;
/// the batch is also rejected when the last expiry would overflow the
/// 32-bit Unix timestamp field.
///
/// @param keys Destination private keys; must not itself hold offline
/// keys.
/// @param blindedKey Validated bound key for the destination, carrying the
/// configured leaseSetSecret when the destination is secret-blinded.
/// @param transientSigType Signature type for the daily transient keys.
/// @param days 1..65535 days to cover.
/// @return Packed batch, or an empty vector when any step fails.
/// @warning The result contains private keys; the caller must wipe it.
static std::vector<uint8_t> createB33OfflineKeys (const i2p::data::PrivateKeys & keys,
	const i2p::data::BlindedPublicKey & blindedKey, i2p::data::SigningKeyType transientSigType, int days)
{
	std::vector<uint8_t> buf;
	if (days < 1 || days > kMaxDays) return buf;
	auto identity = keys.GetPublic ();
	if (!identity || !keys.GetSigningPrivateKey ()) return buf;
	if (!blindedKey.IsValid ()) return buf;
	std::unique_ptr<i2p::crypto::Verifier> transientVerifier (i2p::data::IdentityEx::CreateVerifier (transientSigType));
	std::unique_ptr<i2p::crypto::Verifier> blindedVerifier (
		i2p::data::IdentityEx::CreateVerifier (blindedKey.GetBlindedSigType ()));
	if (!transientVerifier || !blindedVerifier) return buf;
	const size_t blindedSignatureLen = blindedVerifier->GetSignatureLen ();
	const size_t transientPublicKeyLen = transientVerifier->GetPublicKeyLen ();
	const size_t signedDataLen = i2p::data::OFFLINE_SIGNATURE_HEADER_LENGTH + transientPublicKeyLen;
	const size_t keyLen = signedDataLen + blindedSignatureLen + transientVerifier->GetPrivateKeyLen ();
	if (!keyLen) return buf;

	const uint64_t midnight
		= (i2p::util::GetSecondsSinceEpoch () / i2p::data::SECONDS_PER_DAY) * i2p::data::SECONDS_PER_DAY;
	if (midnight > std::numeric_limits<uint32_t>::max ()
		|| static_cast<uint64_t> (days)
			> (std::numeric_limits<uint32_t>::max () - midnight) / i2p::data::SECONDS_PER_DAY)
		return buf;

	buf.resize (i2p::data::B33_OFFLINE_KEYS_HEADER_LENGTH + static_cast<size_t> (days) * keyLen);
	size_t offset = 0;
	buf[offset] = i2p::data::B33_OFFLINE_KEYS_VERSION;
	offset++;
	memcpy (buf.data () + offset, identity->GetIdentHash (), 32);
	offset += 32;
	htobe16buf (buf.data () + offset, days);
	offset += 2;
	for (int i = 0; i < days; i++)
	{
		char date[9];
		const uint64_t dayStart = midnight + static_cast<uint64_t> (i) * i2p::data::SECONDS_PER_DAY;
		const uint64_t expires = dayStart + i2p::data::SECONDS_PER_DAY;
		if (expires > std::numeric_limits<uint32_t>::max ())
		{
			i2p::tools::Wipe (buf);
			return buf;
		}
		i2p::util::GetDateString (dayStart, date);
		uint8_t * signedData = buf.data () + offset;
		htobe32buf (signedData, static_cast<uint32_t> (expires)); // expires at the end of that day
		htobe16buf (signedData + 4, transientSigType);
		i2p::tools::SecureBuffer blindedPriv (32);
		std::array<uint8_t, 32> blindedPub { };
		if (!blindedKey.BlindPrivateKey (keys.GetSigningPrivateKey (), date, blindedPriv.data (), blindedPub.data ()))
		{
			i2p::tools::Wipe (buf);
			return buf;
		}
		std::unique_ptr<i2p::crypto::Signer> blindedSigner (
			i2p::data::PrivateKeys::CreateSigner (blindedKey.GetBlindedSigType (), blindedPriv.data ()));
		if (!blindedSigner)
		{
			i2p::tools::Wipe (buf);
			return buf;
		}
		blindedVerifier->SetPublicKey (blindedPub.data ());
		if (!i2p::data::PrivateKeys::GenerateSigningKeyPair (transientSigType,
				signedData + signedDataLen + blindedSignatureLen,
				signedData + i2p::data::OFFLINE_SIGNATURE_HEADER_LENGTH)
			|| !blindedSigner->SignVerified (
				{ signedData, signedDataLen }, { signedData + signedDataLen, blindedSignatureLen }, *blindedVerifier))
		{
			i2p::tools::Wipe (buf);
			return buf;
		}
		offset += keyLen;
	}
	return buf;
}

/// @brief CLI for creating a b33 offline-key batch.
///
/// Writes the combined online offline-signature block and b33 batch to
/// the output path through SavePrivateKeys(). Refuses to overwrite the
/// destination key file, requires the destination's own (not offline)
/// keys of a blindable type, defaults to 365 days and accepts a
/// 1..65535-day request whose last expiry still fits the 32-bit Unix
/// timestamp field. The intermediate b33 key buffers and serialized
/// output are wiped before exit. Exit status is 0 on success, 1 for
/// usage, same-file refusal or crypto initialization failure, 2/3 for a
/// key read or format failure, 4 for an offline-key input, 5 for an
/// unblindable destination, 6 for invalid days or expiry overflow, 7/8
/// for batch or online key creation/serialization failure and 9 for a
/// failed write.
int main (int argc, char * argv[])
{
	constexpr const char * usage
		= "Usage: b33offlinekeys [--secret-file <file>] <output offline-keys file> <destination keys file> [<days>]\n";
	if (argc == 2 && (std::string_view (argv[1]) == "-h" || std::string_view (argv[1]) == "--help"))
	{
		std::cout << usage;
		return 0;
	}
	std::string secretFile;
	std::vector<std::string> positional;
	for (int i = 1; i < argc; i++)
	{
		const std::string_view option (argv[i]);
		if (option == "--secret-file")
		{
			if (i + 1 >= argc)
			{
				std::cerr << usage;
				return 1;
			}
			secretFile = argv[++i];
		}
		else if (option.starts_with ("--secret-file="))
		{
			secretFile.assign (option.substr (std::string_view ("--secret-file=").size ()));
			if (secretFile.empty ())
			{
				std::cerr << usage;
				return 1;
			}
		}
		else if (option == "-h" || option == "--help" || option.starts_with ("--"))
		{
			std::cerr << usage;
			return 1;
		}
		else
			positional.emplace_back (argv[i]);
	}
	if (positional.size () < 2 || positional.size () > 3)
	{
		std::cerr << usage;
		return 1;
	}
	const std::string & outputPath = positional[0];
	const std::string & fname = positional[1];
	if (i2p::tools::SameFile (outputPath, fname))
	{
		std::cerr << "refusing to overwrite the destination key file" << std::endl;
		return 1;
	}
	i2p::tools::CryptoGuard cryptoGuard;
	if (!cryptoGuard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}
	std::string secret;
	i2p::modern::ScopeExit wipeSecret (
		[&]
		{
			if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
			secret.clear ();
		});
	if (!secretFile.empty ())
	{
		auto loaded = i2p::tools::LoadLeaseSetSecretFile (secretFile, secret);
		if (!loaded)
		{
			std::cerr << loaded.error () << std::endl;
			return 10;
		}
	}

	i2p::data::PrivateKeys keys;
	if (auto loaded = i2p::tools::LoadPrivateKeys (fname, keys); !loaded)
	{
		std::cerr << loaded.error () << std::endl;
		return loaded.error () == "bad keys file format" ? 3 : 2;
	}
	if (keys.IsOfflineSignature ())
	{
		std::cerr << "the destination's own keys are required, " << fname << " holds offline keys" << std::endl;
		return 4;
	}
	const auto publicKeys = keys.GetPublic ();
	if (!publicKeys)
	{
		std::cerr << "bad keys file format" << std::endl;
		return 3;
	}
	// only a blindable destination has a b33 address at all
	i2p::data::BlindedPublicKey blindedKey (publicKeys, false, std::string_view (secret));
	if (!blindedKey.IsValid ())
	{
		std::cerr << fname << " is a " << SigTypeToName (publicKeys->GetSigningKeyType ())
				  << " destination and has no b33 address; ED25519-SHA512 or RED25519-SHA512 is required" << std::endl;
		return 5;
	}

	int days = 365; // 1 year by default
	if (positional.size () > 2)
	{
		auto parsed = ParseBounded<int> (positional[2], 1, kMaxDays);
		if (!parsed)
		{
			std::cerr << "days must be 1.." << kMaxDays << std::endl;
			return 6;
		}
		days = *parsed;
	}
	const uint64_t midnight
		= (i2p::util::GetSecondsSinceEpoch () / i2p::data::SECONDS_PER_DAY) * i2p::data::SECONDS_PER_DAY;
	const uint64_t maxDays = midnight <= std::numeric_limits<uint32_t>::max ()
		? (std::numeric_limits<uint32_t>::max () - midnight) / i2p::data::SECONDS_PER_DAY
		: 0;
	if (static_cast<uint64_t> (days) > maxDays)
	{
		std::cerr << "days exceed the supported 32-bit expiry range (maximum " << maxDays << ")" << std::endl;
		return 6;
	}
	const uint32_t expires
		= static_cast<uint32_t> (midnight + static_cast<uint64_t> (days) * i2p::data::SECONDS_PER_DAY);

	// The outer layer of an encrypted LeaseSet is built on blinded keys,
	// which are RedDSA
	const i2p::data::SigningKeyType type = i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	auto b33Keys = createB33OfflineKeys (keys, blindedKey, type, days);
	i2p::modern::ScopeExit wipeB33Keys ([&] { i2p::tools::Wipe (b33Keys); });
	if (b33Keys.empty ())
	{
		std::cerr << "Can't create b33 offline keys" << std::endl;
		return 7;
	}
	// the transient of the inner LeaseSet lasts exactly as long as the
	// batch
	auto onlineKeys = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, expires);
	if (!onlineKeys.IsOfflineSignature ())
	{
		std::cerr << "cannot create the b33 online offline-signature block" << std::endl;
		return 8;
	}
	std::vector<uint8_t> out (onlineKeys.GetFullLen () + b33Keys.size ());
	i2p::modern::ScopeExit wipeOut ([&] { i2p::tools::Wipe (out); });
	size_t l = onlineKeys.ToBuffer (out.data (), out.size ());
	if (!l || l + b33Keys.size () != out.size ())
	{
		std::cerr << "Can't serialize online keys" << std::endl;
		return 8;
	}
	memcpy (out.data () + l, b33Keys.data (), b33Keys.size ());
	const bool written = i2p::tools::SavePrivateKeys (outputPath, out);
	if (!written)
	{
		std::cerr << "Can't create " << outputPath << ": the path must be a writable regular file" << std::endl;
		return 9;
	}

	std::cout << "Address " << blindedKey.ToB33 () << ".b32.i2p, " << days << " days" << std::endl
			  << "Give the router this file and keep the destination keys offline:" << std::endl
			  << "  keys = " << outputPath << std::endl
			  << "  i2cp.leaseSetType = 5" << std::endl;
	if (!secret.empty ())
		std::cout << "  i2cp.leaseSetSecret = <the base64 value used with --secret-file>" << std::endl;

	return 0;
}
