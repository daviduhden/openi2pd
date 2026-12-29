/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Family.
 *
 * Loads P-256 family certificates from the certificates/family
 * directory, extracts the CN family name and verifies ECDSA-SHA256
 * signatures over the family name concatenated with the router
 * identity. It also generates the corresponding base64 signature from
 * the family private key; certificates on other curves and duplicate
 * family names are rejected.
 *
 */

#include <array>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>
#include <openssl/ecdsa.h>
#include <openssl/pem.h>
#include <openssl/objects.h>
#include "Crypto.h"
#include "FS.h"
#include "Log.h"
#include "Family.h"
#include "PrivateInput.h"
#include "Config.h"

namespace i2p
{
namespace data
{
	namespace
	{
		using BioPtr = std::unique_ptr<BIO, decltype (&BIO_free)>;
		using X509Ptr = std::unique_ptr<X509, decltype (&X509_free)>;
		using PkeyPtr = std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)>;
		using MdCtxPtr = std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)>;
		using EcdsaSigPtr = std::unique_ptr<ECDSA_SIG, decltype (&ECDSA_SIG_free)>;
		using BnPtr = std::unique_ptr<BIGNUM, decltype (&BN_free)>;

		std::string GetFamilyName (X509 * cert)
		{
			if (!cert) return { };
			// Use the bounded X.509 accessor instead of the legacy
			// X509_NAME_oneline() text format, which truncates long names and
			// confuses escaped separators.
			std::array<char, 256> name { };
			const int length = i2p::crypto::GetX509NameTextByNID (
				X509_get_issuer_name (cert), NID_commonName, name.data (), static_cast<int> (name.size ()));
			if (length <= 0) return { };
			std::string_view view (name.data (), static_cast<size_t> (length));
			constexpr std::string_view suffix = ".family.i2p.net";
			if (view.ends_with (suffix))
				view.remove_suffix (suffix.size ());
			else if (const auto pos = view.find (".family"); pos != std::string_view::npos)
				view = view.substr (0, pos);
			return std::string (view);
		}

		bool MatchesLocalName (const X509_NAME * name, const std::string & family)
		{
			if (!name) return false;
			const int first = X509_NAME_get_index_by_NID (name, NID_commonName, -1);
			if (first < 0 || X509_NAME_get_index_by_NID (name, NID_commonName, first) >= 0) return false;
			std::array<char, 256> cn { };
			const int length
				= i2p::crypto::GetX509NameTextByNID (name, NID_commonName, cn.data (), static_cast<int> (cn.size ()));
			return length > 0
				&& std::string_view (cn.data (), static_cast<size_t> (length)) == family + ".family.i2p.net";
		}
	}

	static int GetFamilyKeyCurve (EVP_PKEY * pkey)
	{
#if I2PD_HAVE_EVP_PKEY_IS_A && I2PD_HAVE_EVP_PKEY_GROUP_NAME
		if (!pkey || EVP_PKEY_is_a (pkey, "EC") != 1) return -1;
		char groupName[80];
		size_t groupLength = 0;
		if (EVP_PKEY_get_group_name (pkey, groupName, sizeof (groupName), &groupLength) != 1 || groupLength == 0)
			return -1;
		return OBJ_txt2nid (groupName);
#else
		if (!pkey) return -1;
		const EC_KEY * ec = EVP_PKEY_get0_EC_KEY (pkey);
		const EC_GROUP * group = ec ? EC_KEY_get0_group (ec) : nullptr;
		return group ? EC_GROUP_get_curve_name (group) : -1;
#endif
	}

	Families::Families () = default;
	Families::~Families () = default;

	void Families::LoadCertificate (const std::string & filename)
	{
		BioPtr bio (BIO_new_file (filename.c_str (), "r"), BIO_free);
		X509Ptr cert (bio ? PEM_read_bio_X509 (bio.get (), nullptr, nullptr, nullptr) : nullptr, X509_free);
		if (!cert)
		{
			LogPrint (eLogError, "Family: Can't open certificate file ", filename);
			return;
		}

		const std::string family = GetFamilyName (cert.get ());
		if (family.empty () || family.find_first_of ("/\\\r\n") != std::string::npos)
		{
			LogPrint (eLogWarning, "Family: Invalid family name in ", filename);
			return;
		}

		// Count names before checking the key so a second certificate
		// with an unsupported key cannot leave the first one authorized.
		auto [route, unique] = m_RouteFingerprints.try_emplace (family);
		if (!unique) route->second.clear ();
		PkeyPtr pkey (X509_get_pubkey (cert.get ()), EVP_PKEY_free);
		if (!pkey) return;
		const int curve = GetFamilyKeyCurve (pkey.get ());
		if (curve != NID_X9_62_prime256v1)
		{
			LogPrint (eLogWarning, "Family: elliptic curve ", curve, " is not supported");
			return;
		}

		const bool local = IsLocalFamilyName (family) && MatchesLocalName (X509_get_subject_name (cert.get ()), family)
			&& MatchesLocalName (X509_get_issuer_name (cert.get ()), family)
			&& X509_verify (cert.get (), pkey.get ()) == 1;
		FamilySigningKey entry { std::move (pkey), static_cast<FamilyID> (m_SigningKeys.size () + 1),
			TrustEntry::Observe (cert.get ()), local };
		if (unique && entry.trust.current) route->second = entry.trust.fingerprint;
		auto [it, inserted] = m_SigningKeys.emplace (family, std::move (entry));
		if (!inserted)
		{
			it->second.localIssuer = false;
			LogPrint (eLogError, "Family: Duplicated family name ", family);
		}
	}

	TrustInventory Families::GetTrustInventory () const
	{
		std::shared_lock lock (m_SigningKeysMutex);
		auto result = m_Trust;
		const auto now = std::time (nullptr);
		size_t additional = 0;
		if (result.loaded > result.entries.size ())
		{
			// Count warnings beyond the public detail limit too.
			size_t index = 0;
			for (const auto & item : m_SigningKeys)
			{
				if (index++ < result.entries.size ()) continue;
				auto row = item.second.trust;
				row.Refresh (now);
				if (!row.current || row.expiresSoon || row.fingerprint.empty ()) ++additional;
			}
		}
		lock.unlock ();
		result.Refresh (now);
		result.warnings += additional;
		return result;
	}

	void Families::LoadCertificates ()
	{
		std::unique_lock lock (m_SigningKeysMutex);
		std::string certDir = i2p::fs::GetCertsDir () + i2p::fs::dirSep + "family";

		std::vector<std::string> files;
		const auto previousCount = m_SigningKeys.size ();
		m_Trust.attempted = true;
		m_Trust.complete = false;
		m_Trust.rejected = 0;
		m_RouteFingerprints.clear ();

		bool readable = false;
		try
		{
			readable = i2p::fs::ReadDir (certDir, files);
		}
		catch (const std::filesystem::filesystem_error &)
		{
			// A partial listing cannot authorize any configured family.
		}
		if (!readable)
		{
			LogPrint (eLogWarning, "Family: Can't load family certificates from ", certDir);
			return;
		}

		for (const std::string & file : files)
		{
			if (file.size () < 4 || file.compare (file.size () - 4, 4, ".crt") != 0)
			{
				LogPrint (eLogWarning, "Family: ignoring file ", file);
				continue;
			}
			const auto count = m_SigningKeys.size ();
			LoadCertificate (file);
			if (count == m_SigningKeys.size ()) ++m_Trust.rejected;
		}
		TrustInventory trust;
		trust.attempted = trust.complete = true;
		trust.rejected = m_Trust.rejected;
		for (const auto & item : m_SigningKeys) trust.Add (item.second.trust);
		m_Trust = std::move (trust);
		LogPrint (eLogInfo, "Family: ", m_SigningKeys.size () - previousCount, " new signing identities loaded; ",
			m_SigningKeys.size (), " retained");
	}

	FamilyVerificationStatus Families::ClassifyFamily (
		const std::string & family, const IdentHash & ident, std::string_view signature) const
	{
		if (family.empty ()) return FamilyVerificationStatus::NoFamily;
		std::array<uint8_t, 100> buf { };
		const size_t familyLength = family.length ();
		if (familyLength + IdentHash::len > buf.size ()) return FamilyVerificationStatus::BadSignature;

		std::shared_lock lock (m_SigningKeysMutex);
		auto it = m_SigningKeys.find (family);
		if (it == m_SigningKeys.end ()) return FamilyVerificationStatus::UnknownFamily;
		if (!it->second.pkey) return FamilyVerificationStatus::UnsupportedKey;
		if (signature.empty ()) return FamilyVerificationStatus::NoSignature;

		std::array<uint8_t, 64> signatureBuf { };
		const auto signatureBufLen = Base64ToByteStream (signature, signatureBuf);
		if (signatureBufLen != signatureBuf.size ()) return FamilyVerificationStatus::BadSignature;

		std::memcpy (buf.data (), family.data (), familyLength);
		std::memcpy (buf.data () + familyLength, ident.data (), IdentHash::len);
		const size_t messageLength = familyLength + IdentHash::len;

		EcdsaSigPtr sig (ECDSA_SIG_new (), ECDSA_SIG_free);
		BnPtr r (BN_bin2bn (signatureBuf.data (), 32, nullptr), BN_free);
		BnPtr s (BN_bin2bn (signatureBuf.data () + 32, 32, nullptr), BN_free);
		if (!sig || !r || !s || ECDSA_SIG_set0 (sig.get (), r.get (), s.get ()) != 1)
			return FamilyVerificationStatus::BadSignature;
		(void)r.release ();
		(void)s.release ();

		const int derLength = i2d_ECDSA_SIG (sig.get (), nullptr);
		if (derLength <= 0) return FamilyVerificationStatus::BadSignature;
		std::vector<uint8_t> der (static_cast<size_t> (derLength));
		uint8_t * derPos = der.data ();
		if (i2d_ECDSA_SIG (sig.get (), &derPos) != derLength) return FamilyVerificationStatus::BadSignature;

		MdCtxPtr ctx (EVP_MD_CTX_new (), EVP_MD_CTX_free);
		if (!ctx || EVP_DigestVerifyInit (ctx.get (), nullptr, EVP_sha256 (), nullptr, it->second.pkey.get ()) != 1)
			return FamilyVerificationStatus::BadSignature;
		return EVP_DigestVerify (ctx.get (), der.data (), der.size (), buf.data (), messageLength) == 1
			? FamilyVerificationStatus::VerifiedKnownKey
			: FamilyVerificationStatus::BadSignature;
	}

	bool Families::VerifyFamily (
		const std::string & family, const IdentHash & ident, std::string_view signature, const char * /* key */) const
	{
		const auto status = ClassifyFamily (family, ident, signature);
		if (status == FamilyVerificationStatus::UnknownFamily || status == FamilyVerificationStatus::NoFamily)
			return true;
		if (status == FamilyVerificationStatus::UnsupportedKey || status == FamilyVerificationStatus::NoSignature)
			return false;
		return status == FamilyVerificationStatus::VerifiedKnownKey;
	}

	FamilyID Families::GetFamilyID (const std::string & family) const
	{
		std::shared_lock lock (m_SigningKeysMutex);
		auto it = m_SigningKeys.find (family);
		if (it != m_SigningKeys.end ()) return it->second.id;
		return 0;
	}

	FamilyID Families::GetRouteFamilyID (const std::string & family) const
	{
		std::shared_lock lock (m_SigningKeysMutex);
		if (!m_Trust.complete) return 0;
		const auto route = m_RouteFingerprints.find (family);
		if (route == m_RouteFingerprints.end () || route->second.size () != 64) return 0;
		const auto retained = m_SigningKeys.find (family);
		if (retained == m_SigningKeys.end () || retained->second.trust.fingerprint != route->second) return 0;
		const auto & trust = retained->second.trust;
		if (!i2p::crypto::X509TimeWindow (trust.begins.get (), trust.ends.get (), std::time (nullptr))) return 0;
		return retained->second.id;
	}

	bool Families::CanPublish (const std::string & family) const
	{
		std::shared_lock lock (m_SigningKeysMutex);
		auto it = m_SigningKeys.find (family);
		return m_Trust.complete && it != m_SigningKeys.end () && it->second.localIssuer && it->second.trust.current
			&& !it->second.trust.fingerprint.empty ();
	}

	std::string Families::MatchingAnchor (const std::string & family, EVP_PKEY * key) const
	{
		std::shared_lock lock (m_SigningKeysMutex);
		auto it = m_SigningKeys.find (family);
		if (!key || !m_Trust.complete || it == m_SigningKeys.end () || !it->second.localIssuer || !it->second.pkey)
			return { };
		auto entry = it->second.trust;
		entry.Refresh (std::time (nullptr));
		if (!entry.current || entry.fingerprint.size () != 64) return { };
#ifdef LIBRESSL_VERSION_NUMBER
		const auto * ec = EVP_PKEY_get0_EC_KEY (key);
		if (!ec || EVP_PKEY_cmp (key, it->second.pkey.get ()) != 1 || EC_KEY_check_key (ec) != 1) return { };
#else
		if (EVP_PKEY_eq (key, it->second.pkey.get ()) != 1) return { };
		std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> check (
			EVP_PKEY_CTX_new_from_pkey (nullptr, key, nullptr), EVP_PKEY_CTX_free);
		if (!check || EVP_PKEY_pairwise_check (check.get ()) != 1) return { };
#endif
		return entry.fingerprint;
	}

	std::string CreateFamilySignature (
		const std::string & family, const IdentHash & ident, std::string_view pin, std::string * observed)
	{
		if (!IsLocalFamilyName (family)) return { };
		// Publication must use the current on-disk anchors. The
		// remote verification cache deliberately retains old keys.
		Families installed;
		installed.LoadCertificates ();
		if (!installed.CanPublish (family)) return { };
		PkeyPtr pkey (nullptr, EVP_PKEY_free);
		try
		{
			// Private input selectors use '/' even on Windows.
			const auto leaf = "family/" + family + ".key";
			pkey = i2p::fs::ReadPrivateLeaf (leaf.c_str (), 16384,
				[] (std::string_view key)
				{
					BioPtr bio (BIO_new_mem_buf (key.data (), static_cast<int> (key.size ())), BIO_free);
					auto refusePassword = [] (char *, int, int, void *) { return 0; };
					return PkeyPtr (
						bio ? PEM_read_bio_PrivateKey (bio.get (), nullptr, refusePassword, nullptr) : nullptr,
						EVP_PKEY_free);
				});
		}
		catch (const std::runtime_error &)
		{
			return { };
		}
		if (!pkey) return { };
		const int curve = GetFamilyKeyCurve (pkey.get ());
		if (curve != NID_X9_62_prime256v1)
		{
			LogPrint (eLogWarning, "Family: elliptic curve ", curve, " is not supported");
			return { };
		}

		const auto anchor = installed.MatchingAnchor (family, pkey.get ());
		if (anchor.empty () || (!pin.empty () && anchor != pin)) return { };
		std::array<uint8_t, 100> buf { };
		std::memcpy (buf.data (), family.data (), family.size ());
		std::memcpy (buf.data () + family.size (), ident.data (), IdentHash::len);
		const size_t messageLength = family.size () + IdentHash::len;

		MdCtxPtr mdCtx (EVP_MD_CTX_new (), EVP_MD_CTX_free);
		if (!mdCtx || EVP_DigestSignInit (mdCtx.get (), nullptr, EVP_sha256 (), nullptr, pkey.get ()) != 1) return { };

		std::array<uint8_t, 72> der { };
		size_t derLength = der.size ();
		if (EVP_DigestSign (mdCtx.get (), der.data (), &derLength, buf.data (), messageLength) != 1 || derLength == 0
			|| derLength > der.size ())
			return { };

		const uint8_t * derPos = der.data ();
		EcdsaSigPtr sig (d2i_ECDSA_SIG (nullptr, &derPos, static_cast<long> (derLength)), ECDSA_SIG_free);
		if (!sig || derPos != der.data () + derLength) return { };
		const BIGNUM *r = nullptr, *s = nullptr;
		ECDSA_SIG_get0 (sig.get (), &r, &s);
		std::array<uint8_t, 64> signature { };
		if (!r || !s || !i2p::crypto::bn2buf (r, signature.data (), 32)
			|| !i2p::crypto::bn2buf (s, signature.data () + 32, 32))
			return { };
		auto encoded = ByteStreamToBase64 (signature.data (), signature.size ());
		if (!installed.VerifyFamily (family, ident, encoded)) return { };
		if (observed) *observed = anchor;
		return encoded;
	}
}
}
