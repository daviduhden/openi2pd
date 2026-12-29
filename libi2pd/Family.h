/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Family.
 *
 * Handles I2P family certificates: loads trusted family signing keys
 * and verifies that a destination identity and signature belong to a
 * named family. Also creates the family signature attached to published
 * destinations.
 *
 */

#ifndef FAMILY_H__
#define FAMILY_H__

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <memory>
#include <shared_mutex>
#include <openssl/evp.h>
#include "Identity.h"
#include "FamilyName.h"
#include "TrustInventory.h"

namespace i2p
{
namespace data
{
	typedef int FamilyID;

	struct FamilySigningKey
	{
		std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> pkey { nullptr, EVP_PKEY_free };
		FamilyID id = 0;
		TrustEntry trust { };
		bool localIssuer = false;
	};

	/// Strict family verification classification. Only a signature
	/// verified with a trusted installed family anchor is
	/// VerifiedKnownKey; RI-supplied family keys are never trusted.
	enum class FamilyVerificationStatus : uint8_t
	{
		NoFamily = 0,
		NoSignature,
		UnknownFamily,
		VerifiedKnownKey,
		BadSignature,
		UnsupportedKey
	};

	class Families
	{
	public:
		Families ();
		~Families ();
		void LoadCertificates ();
		/// Copy the last load result under the family registry lock.
		TrustInventory GetTrustInventory () const;
		/// Classify an untrusted RouterInfo family claim without
		/// weakening the compatibility semantics of VerifyFamily().
		FamilyVerificationStatus ClassifyFamily (
			const std::string & family, const IdentHash & ident, std::string_view signature) const;
		bool VerifyFamily (const std::string & family, const IdentHash & ident, std::string_view signature,
			const char * key = nullptr) const;
		FamilyID GetFamilyID (const std::string & family) const;
		/// Resolve explicit trust only when the latest complete scan found
		/// one current certificate matching the retained verification key.
		FamilyID GetRouteFamilyID (const std::string & family) const;
		/// A fresh registry can authorize local publication only for
		/// a unique current self-signed anchor with matching names.
		bool CanPublish (const std::string & family) const;
		/// Return the current unique certificate fingerprint for
		/// a matching borrowed signing key. Empty means refusal.
		std::string MatchingAnchor (const std::string & family, EVP_PKEY * key) const;

	private:
		void LoadCertificate (const std::string & filename);

	private:
		mutable std::shared_mutex m_SigningKeysMutex;
		TrustInventory m_Trust;
		std::map<std::string, FamilySigningKey> m_SigningKeys; // family -> verification key and id
		// Current scan only. An empty fingerprint marks an unusable or
		// ambiguous name, including duplicates of the same certificate.
		std::map<std::string, std::string> m_RouteFingerprints;
	};

	/// Read installed material and verify the resulting signature.
	/// Returns an empty string on any failure. No private export.
	/// A supplied pin must match before signing. On success
	/// observed receives the public certificate fingerprint.
	std::string CreateFamilySignature (const std::string & family, const IdentHash & ident, std::string_view pin = { },
		std::string * observed = nullptr);
}
}

#endif
