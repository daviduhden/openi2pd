/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test blinding secret.
 *
 * Offline checks for secret-blinded b33 addresses, i2cp.leaseSetSecret
 * parsing and redaction, encrypted LeaseSet2 store-key derivation and
 * I2CP BlindingInfo auth-vs-secret separation. Java Blinding.java
 * generateAlpha() and BlindData semantics are the reference formulas;
 * no socket, destination, thread or Java run is started.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <openssl/sha.h>
#include <openssl/crypto.h>

#include "Base.h"
#include "Blinding.h"
#include "Crypto.h"
#include "Destination.h"
#include "I2CP.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "LeaseSet.h"
#include "Log.h"
#include "Modern.h"
#include "Timestamp.h"
#include "Tunnel.h"

namespace
{
using namespace i2p::data;

uint32_t Crc32 (const uint8_t * data, size_t len)
{
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; ++i)
	{
		crc ^= data[i];
		for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

uint8_t B33Flags (const std::string & b33)
{
	std::array<uint8_t, 64> raw { };
	const size_t len = i2p::data::Base32ToByteStream (b33, raw.data (), raw.size ());
	assert (len == 35);
	const uint32_t checksum = Crc32 (raw.data () + 3, len - 3);
	raw[0] ^= (uint8_t)checksum;
	raw[1] ^= (uint8_t)(checksum >> 8);
	raw[2] ^= (uint8_t)(checksum >> 16);
	return raw[0];
}

PrivateKeys MakeKeys ()
{
	return PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
}

std::string Base64 (std::string_view bytes)
{
	return i2p::data::ByteStreamToBase64 (
		std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ()));
}

// Independent implementation of Java Blinding.generateAlpha() plus
// public-key blinding for the expected key. The date is exactly eight
// ASCII bytes, followed by the UTF-8 secret bytes only when present.
std::array<uint8_t, 32> ReferenceBlindedKey (
	const IdentityEx & identity, const char * date, std::string_view secret)
{
	const uint8_t * publicKey = identity.GetSigningPublicKeyBuffer ();
	const size_t publicKeyLen = identity.GetSigningPublicKeyLen ();
	assert (publicKey && publicKeyLen == 32);
	const uint16_t stA = htobe16 ((uint16_t)identity.GetSigningKeyType ());
	const uint16_t stA1 = htobe16 ((uint16_t)SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	std::vector<uint8_t> input;
	static constexpr char label[] = "I2PGenerateAlpha";
	input.insert (input.end (), label, label + sizeof (label) - 1);
	input.insert (input.end (), publicKey, publicKey + publicKeyLen);
	const uint8_t typeBytes[4]
		= { (uint8_t)(stA >> 8), (uint8_t)stA, (uint8_t)(stA1 >> 8), (uint8_t)stA1 };
	input.insert (input.end (), typeBytes, typeBytes + sizeof (typeBytes));
	uint8_t salt[32];
	SHA256 (input.data (), input.size (), salt);

	std::vector<uint8_t> data (date, date + 8);
	data.insert (data.end (), secret.begin (), secret.end ());
	uint8_t seed[64] { };
	assert (i2p::crypto::HKDF (salt, data.data (), data.size (), "i2pblinding1", seed));
	auto cleanse = i2p::modern::ScopeExit (
		[&] ()
		{
			OPENSSL_cleanse (seed, sizeof (seed));
			if (!data.empty ()) OPENSSL_cleanse (data.data (), data.size ());
		});
	std::array<uint8_t, 32> blinded { };
	assert (i2p::crypto::GetEd25519 ()->BlindPublicKey (publicKey, seed, blinded.data ()));
	return blinded;
}

IdentHash ReferenceStoreHash (const std::array<uint8_t, 32> & blinded)
{
	uint8_t input[34];
	htobe16buf (input, SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	memcpy (input + 2, blinded.data (), blinded.size ());
	IdentHash hash;
	SHA256 (input, sizeof (input), hash);
	return hash;
}

void AssertStoreHashMatchesReference (const BlindedPublicKey & key, const IdentityEx & identity,
	const char * date, std::string_view secret)
{
	const auto expectedKey = ReferenceBlindedKey (identity, date, secret);
	uint8_t actualKey[32] { };
	assert (key.GetBlindedKey (date, actualKey) == 32);
	assert (!memcmp (actualKey, expectedKey.data (), sizeof (actualKey)));
	const auto expectedHash = ReferenceStoreHash (expectedKey);
	const auto actualHash = key.GetStoreHash (date);
	assert (actualHash == expectedHash);
	assert (!actualHash.IsZero ());
}

void TestGoldenAlphaDerivation ()
{
	auto keys = MakeKeys ();
	const auto identity = keys.GetPublic ();
	const char * date = "20260101";
	const std::string utf8Secret = "caf\xC3\xA9-\xE2\x98\x83";

	BlindedPublicKey noSecret (identity);
	assert (noSecret.IsValid ());
	assert (!noSecret.HasSecret () && !noSecret.RequiresSecret ());
	AssertStoreHashMatchesReference (noSecret, *identity, date, { });

	BlindedPublicKey withSecret (identity, false, std::string_view (utf8Secret));
	assert (withSecret.IsValid ());
	assert (withSecret.HasSecret () && withSecret.RequiresSecret ());
	AssertStoreHashMatchesReference (withSecret, *identity, date, utf8Secret);

	// The overload with a literal secret must select the secret, not the
	// boolean clientAuth parameter.
	BlindedPublicKey literalSecret (identity, "secret-literal");
	assert (literalSecret.IsValid ());
	assert (literalSecret.HasSecret () && literalSecret.RequiresSecret ());
	AssertStoreHashMatchesReference (literalSecret, *identity, date, "secret-literal");

	// Wrong secret changes every derived key, including a wrong secret
	// that is valid UTF-8 text.
	BlindedPublicKey wrongSecret (identity, false, "different-secret");
	assert (wrongSecret.IsValid ());
	AssertStoreHashMatchesReference (wrongSecret, *identity, date, "different-secret");
	assert (wrongSecret.GetStoreHash (date) != withSecret.GetStoreHash (date));
	assert (noSecret.GetStoreHash (date) != withSecret.GetStoreHash (date));
	assert (wrongSecret.GetBlindedKey (date, nullptr) == 0);

	// Empty secret is the historical no-secret derivation and does not
	// advertise a secret requirement.
	BlindedPublicKey emptySecret (identity, false, std::string_view { });
	assert (emptySecret.IsValid ());
	assert (!emptySecret.HasSecret () && !emptySecret.RequiresSecret ());
	assert (emptySecret.GetStoreHash (date) == noSecret.GetStoreHash (date));

	// A secret bound after construction updates alpha and ToB33 flags.
	auto rebound = noSecret.WithSecret (utf8Secret);
	assert (rebound && rebound->IsValid () && rebound->HasSecret () && rebound->RequiresSecret ());
	assert (rebound->GetStoreHash (date) == withSecret.GetStoreHash (date));
	assert (!noSecret.WithSecret ({ }));
	assert (!noSecret.WithSecret (std::string (MAX_BLINDING_SECRET_LENGTH + 1, 'a')));

	// Oversized secrets fail closed in the constructor.
	const std::string oversized (MAX_BLINDING_SECRET_LENGTH + 1, 'x');
	BlindedPublicKey tooLong (identity, false, std::string_view (oversized));
	assert (!tooLong.IsValid ());
	assert (tooLong.ToB33 ().empty ());
	assert (tooLong.GetStoreHash (date).IsZero ());
}

void TestB33SecretFlags ()
{
	auto keys = MakeKeys ();
	const auto identity = keys.GetPublic ();
	const char * date = "20260101";
	const std::string secret = "b33-secret-\xC3\xB1";

	BlindedPublicKey secretKey (identity, false, secret);
	assert (secretKey.IsValid () && secretKey.RequiresSecret () && secretKey.HasSecret ());
	const std::string secretB33 = secretKey.ToB33 ();
	assert (!secretB33.empty ());
	assert (B33Flags (secretB33) == 0x02);

	// A secret-flag b33 is invalid and unusable without a secret.
	BlindedPublicKey missing (secretB33);
	assert (!missing.IsValid ());
	assert (missing.RequiresSecret () && !missing.HasSecret ());
	assert (missing.ToB33 ().empty ());
	assert (missing.GetStoreHash (date).IsZero ());
	BlindedPublicKey empty (secretB33, std::string_view { });
	assert (!empty.IsValid ());
	assert (empty.ToB33 ().empty ());
	assert (empty.GetStoreHash (date).IsZero ());

	// The correct secret parses and round-trips the same canonical b33.
	BlindedPublicKey parsed (secretB33, secret);
	assert (parsed.IsValid ());
	assert (parsed.HasSecret () && parsed.RequiresSecret () && !parsed.RequiresClientAuth ());
	assert (parsed.ToB33 () == secretB33);
	AssertStoreHashMatchesReference (parsed, *identity, date, secret);
	assert (parsed.GetStoreHash (date) == secretKey.GetStoreHash (date));

	// A wrong secret is accepted as a different derivation; it must not
	// resolve to the correct secret's store key.
	BlindedPublicKey wrong (secretB33, "wrong-secret");
	assert (wrong.IsValid ());
	assert (wrong.RequiresSecret () && wrong.HasSecret ());
	assert (wrong.GetStoreHash (date) != secretKey.GetStoreHash (date));
	AssertStoreHashMatchesReference (wrong, *identity, date, "wrong-secret");

	// Combined secret + per-client-auth flags (0x06) survive encoding.
	BlindedPublicKey both (identity, true, secret);
	assert (both.IsValid () && both.RequiresClientAuth ());
	const std::string bothB33 = both.ToB33 ();
	assert (B33Flags (bothB33) == 0x06);
	BlindedPublicKey bothParsed (bothB33, secret);
	assert (bothParsed.IsValid ());
	assert (bothParsed.RequiresClientAuth () && bothParsed.RequiresSecret () && bothParsed.HasSecret ());
	assert (bothParsed.ToB33 () == bothB33);

	// An explicit secret passed for a non-secret b33 is ignored so the
	// canonical unsecreted address derivation is preserved.
	BlindedPublicKey plain (identity);
	const std::string plainB33 = plain.ToB33 ();
	BlindedPublicKey plainWithExtra (plainB33, secret);
	assert (plainWithExtra.IsValid ());
	assert (!plainWithExtra.RequiresSecret () && !plainWithExtra.HasSecret ());
	assert (plainWithExtra.GetStoreHash (date) == plain.GetStoreHash (date));

	// Oversized secret in the b33 parse path fails closed as well.
	BlindedPublicKey tooLong (secretB33, std::string (MAX_BLINDING_SECRET_LENGTH + 1, 'y'));
	assert (!tooLong.IsValid ());
	assert (tooLong.ToB33 ().empty ());
}

void TestLeaseSetSecretOption ()
{
	using i2p::client::ParseLeaseSetSecretOption;

	std::string decoded;
	assert (ParseLeaseSetSecretOption ("", decoded));
	assert (decoded.empty ());

	decoded.assign ("stale");
	assert (ParseLeaseSetSecretOption ("", decoded));
	assert (decoded.empty ());

	const std::string plain = "hello-secret";
	assert (ParseLeaseSetSecretOption (Base64 (plain), decoded));
	assert (decoded == plain);

	const std::string utf8 = "caf\xC3\xA9-\xE2\x98\x83";
	assert (ParseLeaseSetSecretOption (Base64 (utf8), decoded));
	assert (decoded == utf8);

	// Bounds: exactly 255 decoded bytes are accepted; longer input is
	// rejected before the decoded buffer is written.
	const std::string maxSecret (MAX_BLINDING_SECRET_LENGTH, 'm');
	assert (ParseLeaseSetSecretOption (Base64 (maxSecret), decoded));
	assert (decoded == maxSecret);
	decoded.assign ("secret-marker");
	assert (!ParseLeaseSetSecretOption (Base64 (maxSecret + "x"), decoded));
	assert (decoded.empty ());

	// Malformed base64, non-canonical length and padding are rejected.
	decoded.assign ("marker");
	assert (!ParseLeaseSetSecretOption ("not base64!", decoded));
	assert (decoded.empty ());
	assert (!ParseLeaseSetSecretOption ("A", decoded));
	assert (!ParseLeaseSetSecretOption ("AA=A", decoded));
	assert (!ParseLeaseSetSecretOption ("====AAAA", decoded));

	// Controls, NUL, DEL, C0/C1 and invalid UTF-8 are rejected.
	const std::string controls[] = { std::string ("bad\nsecret", 10), std::string ("bad\0secret", 10),
		std::string ("bad\x7fsecret", 10), std::string ("\xC2\x85", 2), std::string ("\xC0\xAF", 2),
		std::string ("\xE0\x80\xAF", 3), std::string ("\xED\xA0\x80", 3), std::string ("\xF4\x90\x80\x80", 4) };
	for (const auto & value : controls)
	{
		decoded.assign ("previous-secret");
		assert (!ParseLeaseSetSecretOption (Base64 (value), decoded));
		assert (decoded.empty ());
	}

	// Neither the encoded operand nor decoded secret bytes reach the log.
	auto & logger = i2p::log::Logger ();
	LogPrint (eLogWarning, "blinding-secret-redaction-capture-begin");
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	assert (!before.empty ());
	const uint64_t sequence = before.back ().sequence;
	const std::string marker = "SECRET-LOG-MARKER-7f3a";
	const std::string invalidSecret = marker + "\n";
	const std::string encodedMarker = Base64 (invalidSecret);
	assert (!ParseLeaseSetSecretOption (encodedMarker, decoded));
	for (const auto & record : logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
	{
		assert (record.text.find (marker) == std::string::npos);
		assert (record.text.find (encodedMarker) == std::string::npos);
	}
}

void TestEncryptedLeaseSetSecret ()
{
	auto keys = MakeKeys ();
	const auto identity = keys.GetPublic ();
	const std::string secret = "lease-set-secret-\xC3\xA9";
	auto encryptionKey = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	encryptionKey->pub.assign (32, 0x44);
	LocalLeaseSet2::EncryptionKeys sections { encryptionKey };
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto now = static_cast<uint32_t> (nowMs / 1000);
	char date[9] {};
	i2p::util::GetDateString (now, date);
	auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	tunnel->SetCreationTime (now);
	std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels { tunnel };
	auto inner = std::make_shared<LocalLeaseSet2> (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, keys, sections, tunnels, true, now);
	assert (inner->GetBuffer () && inner->GetBufferLen ());

	LocalEncryptedLeaseSet2 withSecret (
		inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_NONE, nullptr, std::string_view (secret));
	assert (withSecret.GetBuffer () && withSecret.GetBufferLen ());
	assert (withSecret.GetInnerLeaseSet () == inner);
	const auto expectedSecretHash = BlindedPublicKey (identity, false, secret).GetStoreHash (date);
	const auto expectedPlainHash = BlindedPublicKey (identity).GetStoreHash (date);
	assert (!expectedSecretHash.IsZero ());
	assert (expectedSecretHash != expectedPlainHash);
	assert (withSecret.GetStoreHash () == expectedSecretHash);

	// Decrypting with the secret-bound key succeeds; the unsecreted key
	// fails closed and cannot recover the inner LeaseSet.
	LeaseSet2 parsed (withSecret.GetBuffer (), withSecret.GetBufferLen (),
		std::make_shared<BlindedPublicKey> (identity, false, secret));
	assert (parsed.IsValid ());
	LeaseSet2 withoutSecret (withSecret.GetBuffer (), withSecret.GetBufferLen (),
		std::make_shared<BlindedPublicKey> (identity));
	assert (!withoutSecret.IsValid ());

	// The I2CP constructor takes the session secret and derives the same
	// store hash; without it the inner layer is not extracted.
	LocalEncryptedLeaseSet2 reparse (identity, withSecret.GetBuffer (), withSecret.GetBufferLen (), secret);
	assert (reparse.GetInnerLeaseSet ());
	assert (reparse.GetStoreHash () == expectedSecretHash);
	LocalEncryptedLeaseSet2 reparseNoSecret (identity, withSecret.GetBuffer (), withSecret.GetBufferLen ());
	assert (!reparseNoSecret.GetInnerLeaseSet ());
}

void TestI2CPAuthSecretSeparation ()
{
	using namespace i2p::client;
	auto keys = MakeKeys ();
	const auto identity = keys.GetPublic ();
	const std::string secretText = "blinding-secret-value";
	std::string authKey;
	for (int i = 0; i < 32; ++i) authKey.push_back ((char)(0x20 + i));

	// Build a destination BlindingInfo with PSK auth plus FLAG_SECRET.
	std::vector<uint8_t> payload;
	auto append16 = [&] (uint16_t value)
	{
		payload.push_back ((uint8_t)(value >> 8));
		payload.push_back ((uint8_t)value);
	};
	auto append32 = [&] (uint32_t value)
	{
		payload.push_back ((uint8_t)(value >> 24));
		payload.push_back ((uint8_t)((value >> 16) & 0xFF));
		payload.push_back ((uint8_t)((value >> 8) & 0xFF));
		payload.push_back ((uint8_t)value);
	};
	append16 (0x1234);
	payload.push_back (0x10 | eI2CPBlindingAuthPSK);
	payload.push_back (eI2CPBlindingEndpointDestination);
	append16 ((uint16_t)SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	append32 (0);
	std::vector<uint8_t> identityBytes (identity->GetFullLen ());
	assert (identity->ToBuffer (identityBytes.data (), identityBytes.size ()) == identityBytes.size ());
	payload.insert (payload.end (), identityBytes.begin (), identityBytes.end ());
	payload.insert (payload.end (), authKey.begin (), authKey.end ());
	payload.push_back ((uint8_t)secretText.size ());
	payload.insert (payload.end (), secretText.begin (), secretText.end ());

	I2CPBlindingInfo info;
	std::string error;
	assert (ParseI2CPBlindingInfoMessage (payload.data (), payload.size (), info, error) == eI2CPBlindingInfoOk);
	assert (info.authType == eI2CPBlindingAuthPSK);
	assert (info.hasSecret && info.secret == secretText);
	const auto auth = GetI2CPBlindingAuthSecret (info);
	assert (auth.size () == 32);
	assert (std::string (auth.begin (), auth.end ()) == authKey);
	assert (std::string (auth.begin (), auth.end ()) != secretText);

	// Auth key bytes are not the blinding secret input.
	const auto secretBound = BlindedPublicKey (identity, true, secretText);
	const auto authBound = BlindedPublicKey (
		identity, true, std::string_view (reinterpret_cast<const char *> (auth.data ()), auth.size ()));
	assert (secretBound.IsValid () && authBound.IsValid ());
	assert (B33Flags (secretBound.ToB33 ()) == 0x06);
	assert (B33Flags (authBound.ToB33 ()) == 0x06);
	assert (secretBound.GetStoreHash ("20260101") != authBound.GetStoreHash ("20260101"));

	// HostReply result distinguishes missing secret, missing auth key and
	// both missing, matching Java LookupDestJob/HostReplyMessage.
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthNone, false, false, false, false)
		== eI2CPHostReplySuccess);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthNone, false, false, true, false)
		== eI2CPHostReplySecretRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthDH, true, false, false, false)
		== eI2CPHostReplyKeyRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthDH, true, false, true, false)
		== eI2CPHostReplySecretAndKeyRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthDH, true, false, true, true)
		== eI2CPHostReplyKeyRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthDH, true, true, true, false)
		== eI2CPHostReplySecretRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthPSK, true, true, true, true)
		== eI2CPHostReplySuccess);
	assert (GetI2CPHostReplyResultForBlinding (2, false, true, false, true) == eI2CPHostReplyFailure);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthNone, true, false, false, false)
		== eI2CPHostReplyKeyRequired);

	// FLAG_SECRET with a zero-length value is still secret-required but
	// has no usable secret; the auth key remains separate.
	std::vector<uint8_t> emptySecret = payload;
	emptySecret[payload.size () - secretText.size () - 1] = 0;
	emptySecret.resize (payload.size () - secretText.size ());
	I2CPBlindingInfo emptyInfo;
	assert (ParseI2CPBlindingInfoMessage (emptySecret.data (), emptySecret.size (), emptyInfo, error)
		== eI2CPBlindingInfoOk);
	assert (emptyInfo.hasSecret && emptyInfo.secret.empty ());
	assert (GetI2CPBlindingAuthSecret (emptyInfo) == auth);
	assert (GetI2CPHostReplyResultForBlinding (
				emptyInfo.authType, true, GetI2CPBlindingAuthSecret (emptyInfo).size () == 32, emptyInfo.hasSecret,
				!emptyInfo.secret.empty ())
		== eI2CPHostReplySecretRequired);
	assert (GetI2CPHostReplyResultForBlinding (eI2CPBlindingAuthPSK, true, false, emptyInfo.hasSecret,
				!emptyInfo.secret.empty ())
		== eI2CPHostReplySecretAndKeyRequired);

	// Destructive copy/move of secret-bearing records still wipes the
	// temporary copies used for registry lookups.
	{
		I2CPBlindingInfo copy = info;
		assert (copy.secret == secretText);
		I2CPBlindingInfo moved = std::move (copy);
		assert (moved.secret == secretText);
		moved.WipeSecrets ();
		assert (moved.secret.empty () && moved.authPrivateKey.empty ());
	}
}
} // namespace

int main ()
{
	TestGoldenAlphaDerivation ();
	TestB33SecretFlags ();
	TestLeaseSetSecretOption ();
	TestEncryptedLeaseSetSecret ();
	TestI2CPAuthSecretSeparation ();
	return 0;
}
