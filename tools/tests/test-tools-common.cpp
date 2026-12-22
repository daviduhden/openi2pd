/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tools common.
 *
 * Host-side regression for the shared tool helpers: bounded parsing,
 * record-name grammar, signature-type names, secure-buffer ownership
 * and same-file validation. It does not touch the network or read
 * secrets.
 */

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/key.hpp"
#include "common/keys.hpp"

int main ()
{
	// Bounded integer parsing rejects empty, trailing, sign and
	// out-of-range text instead of truncating it.
	assert (ParseBounded<int> ("365", 1, 3650) == 365);
	assert (ParseBounded<int> ("1", 1, 3650) == 1);
	assert (ParseBounded<int> ("3650", 1, 3650) == 3650);
	assert (!ParseBounded<int> ("", 1, 3650));
	assert (!ParseBounded<int> ("0", 1, 3650));
	assert (!ParseBounded<int> ("3651", 1, 3650));
	assert (!ParseBounded<int> ("-1", 1, 3650));
	assert (!ParseBounded<int> ("+1", 1, 3650));
	assert (!ParseBounded<int> ("1x", 1, 3650));
	assert (!ParseBounded<int> (" 1", 1, 3650));
	assert (!ParseBounded<int> ("999999999999999999999999", 1, 3650));

	// Record names keep the documented grammar and byte limit.
	assert (!ValidateRecordName ("example.i2p"));
	assert (ValidateRecordName ("") == RecordNameError::Empty);
	assert (ValidateRecordName (std::string (256, 'a')) == RecordNameError::TooLong);
	assert (ValidateRecordName ("name with space") == RecordNameError::Control);
	assert (ValidateRecordName (std::string ("name\0tail", 9)) == RecordNameError::Control);
	assert (ValidateRecordName ("name#tail") == RecordNameError::Separator);
	assert (ValidateRecordName ("name=tail") == RecordNameError::Separator);
	assert (ValidateRecordName ("name\\tail") == RecordNameError::Separator);
	assert (std::string (RecordNameErrorMessage (RecordNameError::TooLong)).find ("255") != std::string::npos);

	// Signature type spellings accept the historical names, aliases and
	// short numbers while refusing unknown, padded and out-of-range input.
	assert (NameToSigType ("ED25519-SHA512") == i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	assert (NameToSigType ("eDdSa_sHa512_eD25519") == i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	assert (NameToSigType ("ECDSA-P256") == i2p::data::SIGNING_KEY_TYPE_ECDSA_SHA256_P256);
	assert (NameToSigType ("7") == i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	assert (!NameToSigType (""));
	assert (!NameToSigType ("007"));
	assert (!NameToSigType ("NOPE"));
	assert (SigTypeToName (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519) == "ED25519-SHA512");
	assert (SigTypeToName (static_cast<uint16_t> (0xffff)) == "unknown: 65535");
	assert (IsBlindableSigningKeyType (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519));
	assert (IsBlindableSigningKeyType (i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519));
	assert (!IsBlindableSigningKeyType (i2p::data::SIGNING_KEY_TYPE_ECDSA_SHA256_P256));

	// SecureBuffer clears bytes when moving ownership and the moved-from
	// object cannot retain a second copy.
	{
		std::vector<uint8_t> bytes { 1, 2, 3, 4 };
		i2p::tools::Wipe (bytes);
		assert (bytes.empty ());
	}
	{
		i2p::tools::SecureBuffer source (4);
		for (size_t i = 0; i < source.size (); ++i) source.data ()[i] = static_cast<uint8_t> (0xa0 + i);
		i2p::tools::SecureBuffer moved (std::move (source));
		assert (source.empty ());
		assert (moved.size () == 4);
		assert (moved.data ()[0] == 0xa0 && moved.data ()[3] == 0xa3);
		i2p::tools::SecureBuffer assigned (2);
		assigned = std::move (moved);
		assert (moved.empty ());
		assert (assigned.size () == 4);
		assert (assigned.data ()[0] == 0xa0);
	}

	// SameFile recognizes textual aliases, refuses invalid NUL paths and
	// distinguishes unrelated names.
	assert (i2p::tools::SameFile ("same-tools-path", "same-tools-path"));
	assert (!i2p::tools::SameFile ("same-tools-path", "other-tools-path"));
	assert (!i2p::tools::SameFile ("", "same-tools-path"));
	assert (!i2p::tools::SameFile (std::string ("a\0b", 3), std::string ("a\0b", 3)));
	assert (!i2p::tools::SavePrivateKeys (std::string ("a\0b", 3), std::span<const uint8_t> ()));
	{
		i2p::data::PrivateKeys keys;
		const auto loaded = i2p::tools::LoadPrivateKeys ("missing-tools-key-file", keys);
		assert (!loaded);
	}

	std::puts ("tools-common: all checks passed");
	return 0;
}
