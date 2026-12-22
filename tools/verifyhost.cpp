/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: verifyhost.
 *
 * Verifies the destination signature of a host-registration record and,
 * when present, the old destination's counter-signature for an
 * `olddest` transition. The `Valid destination` verdict is the only
 * stdout data; usage and every rejection diagnostic go to stderr.
 *
 */

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Base.h"
#include "Crypto.h"
#include "Identity.h"
#include "common/crypto.hpp"

namespace
{
struct PropertyMatch
{
	size_t valueStart = 0;
	std::string_view value;
	size_t prefixEnd = 0;
};

/*
 * Locate a record property by its exact `key=value` name at a property
 * boundary (# or #!). The signed prefix ends before the `#` (or legacy
 * bare `!`) marker, and the value stops at a field delimiter so an
 * `oldsig` value can be followed by the final `sig` field. A field name
 * embedded in another value or a host label is not a property.
 */
std::optional<PropertyMatch> FindProperty (std::string_view record, std::string_view key)
{
	size_t search = 0;
	while (search < record.size ())
	{
		const auto position = record.find (key, search);
		if (position == std::string_view::npos) return std::nullopt;
		search = position + 1;
		if (position == 0) continue;
		const char marker = record[position - 1];
		if (marker != '#' && marker != '!') continue;
		size_t prefixEnd = position - 1;
		if (marker == '!' && position >= 2 && record[position - 2] == '#') prefixEnd = position - 2;
		const size_t valueStart = position + key.size ();
		auto end = record.find_first_of ("#\r\n", valueStart);
		if (end == std::string_view::npos) end = record.size ();
		return PropertyMatch { valueStart, record.substr (valueStart, end - valueStart), prefixEnd };
	}
	return std::nullopt;
}
}

/// @brief Verify the `#sig=`/`!sig=` signature on an address-book
/// record.
/// Input is the whole record as one argument:
/// `host=destination#!sig=...` optionally carrying
/// `olddest=`/`oldsig=` for a destination rotation. The primary
/// signature covers the record text before its `#sig=`/`!sig=` marker,
/// including any earlier rotation fields; the old signature covers the
/// text before `#oldsig=`, which excludes the later `#sig=` suffix.
/// CMake and the Windows text-mode toolchain can hand the tool CRLF
/// while the signer canonicalized LF; signatures cover the logical
/// record, so line endings are normalized before any verification.
/// `FindProperty` matches exact field names at `#`/`#!` boundaries and
/// stops values at `#`, CR and LF, so a field-like substring inside a
/// host label or value is not treated as a signature or old-destination
/// field. Both destination and signature base64 encodings must be
/// canonical; a non-canonical spelling that decodes to the same bytes
/// is rejected as malformed.
///
/// @return 0 when every present signature verifies, 1 on a malformed
/// record, missing/invalid encoding, or a failed verification.
/// @post `Valid destination` is the only line written to stdout. The
/// usage line and every rejection diagnostic are written to stderr, so
/// a caller can treat an empty stdout as "not verified" even when it
/// ignores the exit status.
int main (int argc, char * argv[])
{
	if (argc < 2 || argc > 2)
	{
		std::cerr << "Usage: verifyhost '<host record>'" << std::endl;
		return 1;
	}

	i2p::tools::CryptoGuard guard;
	if (!guard)
	{
		std::cerr << "Crypto initialization failed" << std::endl;
		return 1;
	}
	i2p::data::IdentityEx identity, oldIdentity;
	std::string record (argv[1]);
	// Normalize CRLF and bare CR to LF before parsing or verification;
	// the signer canonicalized LF and signatures cover the logical
	// record.
	if (record.find ('\r') != std::string::npos)
	{
		std::string normalized;
		normalized.reserve (record.size ());
		for (size_t i = 0; i < record.size (); ++i)
		{
			if (record[i] == '\r')
			{
				if (i + 1 < record.size () && record[i + 1] == '\n') continue;
				normalized.push_back ('\n');
			}
			else
				normalized.push_back (record[i]);
		}
		record = std::move (normalized);
	}

	const auto command = record.find ("#!");
	const std::string_view hostRecord = std::string_view (record).substr (0, command);
	const auto equals = hostRecord.find ('=');
	if (equals == std::string_view::npos)
	{
		std::cerr << "Invalid destination record." << std::endl;
		return 1;
	}
	const auto hostBase64 = hostRecord.substr (equals + 1);
	if (!identity.FromBase64 (hostBase64) || !identity.IsValid () || identity.ToBase64 () != hostBase64)
	{
		std::cerr << "Invalid destination base64." << std::endl;
		return 1;
	}

	const auto primary = FindProperty (record, "sig=");
	if (!primary)
	{
		std::cerr << "Destination signature not found." << std::endl;
		return 1;
	}
	const std::string_view hostNoSig = std::string_view (record).substr (0, primary->prefixEnd);
	const std::string_view signatureText = std::string_view (record).substr (primary->valueStart);
	std::vector<uint8_t> signature (identity.GetSignatureLen ());
	if (i2p::data::Base64ToByteStream (signatureText, signature) != signature.size ()
		|| i2p::data::ByteStreamToBase64 (signature.data (), signature.size ()) != signatureText)
	{
		std::cerr << "Invalid destination signature encoding." << std::endl;
		return 1;
	}
	if (!identity.Verify (reinterpret_cast<const uint8_t *> (hostNoSig.data ()), hostNoSig.size (), signature.data ()))
	{
		std::cerr << "Invalid destination signature." << std::endl;
		return 1;
	}

	if (const auto oldDest = FindProperty (record, "olddest="))
	{
		if (!oldIdentity.FromBase64 (oldDest->value) || !oldIdentity.IsValid ()
			|| oldIdentity.ToBase64 () != oldDest->value)
		{
			std::cerr << "Invalid old destination base64." << std::endl;
			return 1;
		}

		const auto oldSig = FindProperty (record, "oldsig=");
		if (!oldSig)
		{
			std::cerr << "Old destination signature not found." << std::endl;
			return 1;
		}

		const std::string_view hostNoOldSig = std::string_view (record).substr (0, oldSig->prefixEnd);
		std::vector<uint8_t> oldSignature (oldIdentity.GetSignatureLen ());
		if (oldSignature.empty ()
			|| i2p::data::Base64ToByteStream (oldSig->value, oldSignature) != oldSignature.size ()
			|| i2p::data::ByteStreamToBase64 (oldSignature.data (), oldSignature.size ()) != oldSig->value
			|| !oldIdentity.Verify (
				reinterpret_cast<const uint8_t *> (hostNoOldSig.data ()), hostNoOldSig.size (), oldSignature.data ()))
		{
			std::cerr << "Invalid old destination signature." << std::endl;
			return 1;
		}
	}

	std::cout << "Valid destination" << std::endl;
	return 0;
}
