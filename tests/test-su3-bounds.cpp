/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test su3 bounds.
 *
 * Feeds deliberately malformed SU3 reseed headers to the bounded
 * parser, checking magic, versions, signature type/length, signer and
 * content lengths, and rejection before allocation or decompression.
 *
 */

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <openssl/evp.h>
#include <openssl/ec.h>
#include <openssl/bn.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#include "Config.h"
#include "Crypto.h"
#include "FS.h"
#include "Modern.h"
#include "Reseed.h"
#include "Family.h"
#include "Identity.h"
#include "RouterContext.h"
#include "Transports.h"

namespace
{
void TestRouteHashes ()
{
	using i2p::data::ParseIdentHashes;
	i2p::data::IdentHash first, second, zero;
	first.Fill (1);
	second.Fill (2);
	zero.Fill (0);
	const auto a = first.ToBase64 ();
	const auto b = second.ToBase64 ();
	const auto absent = ParseIdentHashes ("");
	assert (absent && absent->empty ());
	const auto ordered = ParseIdentHashes (b + "," + a);
	assert (ordered && ordered->size () == 2 && ordered->front () == second && ordered->back () == first);
	// With the last octet 0x01, the last sextet is E. F decodes to
	// the same octet but has a nonzero unused bit before padding.
	auto alias = a;
	assert (alias.ends_with ("E="));
	alias[alias.size () - 2] = 'F';
	for (const auto & bad : { std::string ("AQ=="), zero.ToBase64 (), alias, a.substr (0, a.size () - 1),
			 a + "=", "," + a, a + ",", a + ",," + b, a + ", " + b, a + ",AQ==," + b, a + "," + zero.ToBase64 () })
		assert (!ParseIdentHashes (bad));
}

void TestCertificateReload (const std::filesystem::path & directory)
{
	const auto previous = i2p::fs::GetCertsDir ();
	auto restore = i2p::modern::ScopeExit ([&] { i2p::fs::SetCertsDir (previous); });
	const auto root = directory / "trust";
	const auto signers = root / "reseed";
	std::filesystem::create_directories (signers);
	i2p::fs::SetCertsDir (root.string ());
	std::filesystem::copy_file (I2PD_TEST_RESEED_CERT, signers / "usable.crt");
	{
		std::ofstream invalid (signers / "invalid.crt");
		invalid << "not a certificate";
	}
	i2p::data::Reseeder reseeder;
	assert (!reseeder.GetTrustInventory ().attempted);
	assert (reseeder.LoadCertificates () == 1); // malformed files do not count
	const auto inventory = reseeder.GetTrustInventory ();
	assert (inventory.complete && inventory.loaded == 1 && inventory.rejected == 1);
	assert (inventory.entries.size () == 1 && inventory.entries.front ().fingerprint.size () == 64);
	{
		std::ofstream invalid (signers / "revoked.crl");
		invalid << "unreadable list";
	}
	assert (reseeder.LoadCertificates () == 0);
	assert (!reseeder.GetTrustInventory ().complete && !reseeder.GetTrustInventory ().loaded);
	std::filesystem::remove (signers / "revoked.crl");
	{
		std::ofstream oversized (signers / "oversized.crt", std::ios::binary);
		oversized << std::string (256 * 1024 + 1, 'x');
	}
	assert (!reseeder.LoadCertificates () && !reseeder.GetTrustInventory ().complete);
	std::filesystem::remove (signers / "oversized.crt");
	assert (reseeder.LoadCertificates () == 1);
	std::filesystem::create_directory (signers / "unexpected.crl");
	assert (!reseeder.LoadCertificates () && !reseeder.GetTrustInventory ().complete);
	std::filesystem::remove (signers / "unexpected.crl");
	std::filesystem::copy_file (I2PD_TEST_RESEED_CERT, signers / "duplicate.crt");
	assert (reseeder.LoadCertificates () == 1); // one signer, two public certificates
	std::filesystem::remove (signers / "usable.crt");
	std::filesystem::remove (signers / "duplicate.crt");
	assert (reseeder.LoadCertificates () == 0); // removed anchors are revoked
	std::filesystem::copy_file (I2PD_TEST_RESEED_CERT, signers / "restored.crt");
	assert (reseeder.LoadCertificates () == 1);
	std::filesystem::remove_all (signers);
	assert (reseeder.LoadCertificates () == 0); // unreadable directory revokes too
}

std::string WriteCase (
	const std::filesystem::path & directory, const std::string & name, const std::vector<uint8_t> & bytes)
{
	const auto path = directory / name;
	std::ofstream file (path, std::ios::binary | std::ios::trunc);
	assert (file);
	if (!bytes.empty ())
		file.write (reinterpret_cast<const char *> (bytes.data ()), static_cast<std::streamsize> (bytes.size ()));
	file.close ();
	assert (file);
	return path.string ();
}

void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	out.push_back (static_cast<uint8_t> (value >> 8));
	out.push_back (static_cast<uint8_t> (value));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	for (int shift = 56; shift >= 0; shift -= 8) out.push_back (static_cast<uint8_t> (value >> shift));
}

std::vector<uint8_t> HeaderPrefix ()
{
	return { 'I', '2', 'P', 's', 'u', '3' };
}

struct TrustFixtureCertificate
{
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key { nullptr, EVP_PKEY_free };
	std::unique_ptr<X509, decltype (&X509_free)> cert { nullptr, X509_free };
};

TrustFixtureCertificate CreateTrustFixtureCertificate (const std::vector<std::string> & commonNames,
	bool withOrganization, long notBeforeOffset, long notAfterOffset, long serial = 1)
{
	TrustFixtureCertificate result;
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) == 1);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) == 1);
	result.key.reset (raw);
	result.cert.reset (X509_new ());
	assert (result.key && result.cert);
	assert (X509_set_pubkey (result.cert.get (), result.key.get ()) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (result.cert.get ()), serial) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (result.cert.get ()), notBeforeOffset));
	assert (X509_gmtime_adj (X509_getm_notAfter (result.cert.get ()), notAfterOffset));
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	assert (name);
	for (const auto & cn : commonNames)
		assert (X509_NAME_add_entry_by_txt (
					name.get (), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *> (cn.c_str ()), -1, -1, 0)
			== 1);
	if (withOrganization)
		assert (X509_NAME_add_entry_by_txt (
					name.get (), "O", MBSTRING_ASC, reinterpret_cast<const unsigned char *> ("fixture"), -1, -1, 0)
			== 1);
	assert (X509_set_subject_name (result.cert.get (), name.get ()) == 1);
	assert (X509_set_issuer_name (result.cert.get (), name.get ()) == 1);
	assert (X509_sign (result.cert.get (), result.key.get (), nullptr) > 0);
	return result;
}

void WritePemCertificate (const std::filesystem::path & path, X509 * cert)
{
	std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (path.string ().c_str (), "w"), BIO_free);
	assert (file && PEM_write_bio_X509 (file.get (), cert) == 1);
}

void WritePemCrl (const std::filesystem::path & path, X509_CRL * list)
{
	std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (path.string ().c_str (), "w"), BIO_free);
	assert (file && PEM_write_bio_X509_CRL (file.get (), list) == 1);
}

std::vector<uint8_t> BuildSignedTestBundle (EVP_PKEY * key, const std::string & signer)
{
	constexpr char publication[] = "1700000000";
	constexpr uint8_t content[] = { 'P', 'K', 3, 4 };
	auto bytes = HeaderPrefix ();
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, 7); // Ed25519
	AppendBe16 (bytes, 64);
	AppendBe16 (bytes, 16); // version length
	AppendBe16 (bytes, static_cast<uint16_t> (signer.size ()));
	AppendBe64 (bytes, sizeof (content));
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, 3);
	bytes.resize (40, 0);
	bytes.insert (bytes.end (), publication, publication + sizeof (publication) - 1);
	bytes.resize (56, 0);
	bytes.insert (bytes.end (), signer.begin (), signer.end ());
	bytes.insert (bytes.end (), content, content + sizeof (content));
	std::array<uint8_t, 64> digest { };
	unsigned int digestLength = 0;
	assert (EVP_Digest (bytes.data (), bytes.size (), digest.data (), &digestLength, EVP_sha512 (), nullptr) == 1);
	assert (digestLength == digest.size ());
	std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> ctx (EVP_MD_CTX_new (), EVP_MD_CTX_free);
	assert (ctx && EVP_DigestSignInit (ctx.get (), nullptr, nullptr, nullptr, key) == 1);
	std::array<uint8_t, 64> signature { };
	size_t signatureLength = signature.size ();
	assert (EVP_DigestSign (ctx.get (), signature.data (), &signatureLength, digest.data (), digestLength) == 1);
	assert (signatureLength == signature.size ());
	bytes.insert (bytes.end (), signature.begin (), signature.end ());
	return bytes;
}

std::string BundleDocument (const std::vector<uint8_t> & bytes)
{
	return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
}

// Generate an ephemeral signer. Only its public certificate and
// the signed fixture reach disk. A truncated ZIP header witnesses
// entry into the extractor independently of netDb admission.
void TestMandatorySignature (const std::filesystem::path & directory, uint16_t type = 7, int curve = NID_undef,
	uint16_t width = 32, const EVP_MD * md = nullptr)
{
	const auto previous = i2p::fs::GetCertsDir ();
	auto restore = i2p::modern::ScopeExit ([&] { i2p::fs::SetCertsDir (previous); });
	const auto root = directory / ("signature-" + std::to_string (type));
	std::filesystem::create_directories (root / "reseed");
	i2p::fs::SetCertsDir (root.string ());
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (md ? EVP_PKEY_EC : EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) == 1);
	if (md) assert (EVP_PKEY_CTX_set_ec_paramgen_curve_nid (generator.get (), curve) > 0);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) == 1);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (raw, EVP_PKEY_free);
	std::unique_ptr<X509, decltype (&X509_free)> cert (X509_new (), X509_free);
	assert (cert && X509_set_pubkey (cert.get (), key.get ()) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), 1) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (cert.get ()), -60));
	assert (X509_gmtime_adj (X509_getm_notAfter (cert.get ()), 3600));
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	constexpr unsigned char signer[] = "fixture";
	assert (name && X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, signer, -1, -1, 0) == 1);
	assert (X509_set_subject_name (cert.get (), name.get ()) == 1);
	// This fixture deliberately has a different issuer.
	name.reset (X509_NAME_new ());
	constexpr unsigned char issuer[] = "list-authority";
	assert (name && X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, issuer, -1, -1, 0) == 1);
	assert (X509_set_issuer_name (cert.get (), name.get ()) == 1);
	assert (X509_sign (cert.get (), key.get (), md) > 0);
	const auto observed = i2p::data::TrustEntry::Observe (cert.get ());
	assert (observed.current && observed.expiresSoon && observed.fingerprint.size () == 64);
	const auto now = std::time (nullptr);
	i2p::data::TrustInventory view;
	view.Add (observed);
	view.Refresh (now + 86400);
	assert (!view.entries.front ().current && view.warnings == 1 && observed.current);
	view.Refresh (now);
	assert (view.entries.front ().current && view.entries.front ().expiryOrder > 0);
	view.Refresh (now - 86400);
	assert (!view.entries.front ().current);
	assert (!i2p::data::TrustEntry::Observe (cert.get (), now - 86400).current);
	assert (!i2p::data::TrustEntry::Observe (cert.get (), now + 86400).current);
	{
		const auto path = (root / "reseed" / "fixture.crt").string ();
		std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (path.c_str (), "w"), BIO_free);
		assert (file && PEM_write_bio_X509 (file.get (), cert.get ()) == 1);
	}
	std::filesystem::create_directories (root / "family");
	std::filesystem::copy_file (root / "reseed" / "fixture.crt", root / "family" / "fixture.crt",
		std::filesystem::copy_options::overwrite_existing);
	i2p::data::Families families;
	families.LoadCertificates ();
	const auto familyTrust = families.GetTrustInventory ();
	assert (familyTrust.complete);
	assert (familyTrust.loaded == (curve == NID_X9_62_prime256v1 ? 1u : 0u));
	assert (familyTrust.loaded + familyTrust.rejected == 1);
	assert (!families.CanPublish ("list-authority"));
	if (curve == NID_X9_62_prime256v1)
	{
		const auto home = root / "local";
		std::filesystem::create_directories (home / "family");
		i2p::fs::DetectDataDir (home.string ());
		const auto keyPath = home / "family" / "team.key";
		std::unique_ptr<BIO, decltype (&BIO_free)> pem (BIO_new (BIO_s_mem ()), BIO_free);
		assert (pem && PEM_write_bio_PrivateKey (pem.get (), key.get (), nullptr, nullptr, 0, nullptr, nullptr) == 1);
		char * data = nullptr;
		const auto length = BIO_get_mem_data (pem.get (), &data);
		assert (length > 0 && data);
		assert (i2p::fs::AtomicWritePrivate (keyPath.string (), { data, static_cast<size_t> (length) }));
		OPENSSL_cleanse (data, static_cast<size_t> (length));
		std::unique_ptr<X509, decltype (&X509_free)> localCert (X509_dup (cert.get ()), X509_free);
		std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> localName (X509_NAME_new (), X509_NAME_free);
		constexpr unsigned char cn[] = "team.family.i2p.net";
		assert (localCert && localName
			&& X509_NAME_add_entry_by_txt (localName.get (), "CN", MBSTRING_ASC, cn, -1, -1, 0) == 1);
		assert (X509_set_subject_name (localCert.get (), localName.get ()) == 1);
		assert (X509_set_issuer_name (localCert.get (), localName.get ()) == 1);
		assert (X509_sign (localCert.get (), key.get (), md) > 0);
		const auto anchor = root / "family" / "team.crt";
		{
			std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (anchor.string ().c_str (), "w"), BIO_free);
			assert (file && PEM_write_bio_X509 (file.get (), localCert.get ()) == 1);
		}
		assert (!families.GetRouteFamilyID ("team"));
		families.LoadCertificates ();
		const auto team = families.GetFamilyID ("team");
		assert (team && families.GetRouteFamilyID ("team") == team);
		assert (!families.GetRouteFamilyID ("missing"));
		families.LoadCertificates ();
		assert (families.GetRouteFamilyID ("team") == team);
		// The synthetic registry is local to this fixture. Remove its
		// policy before the global transport can select a peer by ID.
		auto & routes = i2p::transport::transports;
		assert (routes.ConfigureTrustedRoutes (true, "TEAM", "", families));
		assert (routes.RoutesRestricted ());
		assert (!routes.ConfigureTrustedRoutes (true, "team,missing", "", families));
		assert (routes.RoutesRestricted ());
		i2p::data::IdentHash trusted;
		trusted.Fill (3);
		assert (routes.ConfigureTrustedRoutes (true, "team", trusted.ToBase64 (), families));
		assert (routes.IsTrustedRouter (trusted));
		assert (routes.ConfigureTrustedRoutes (false, "", "", families));
		assert (!routes.RoutesRestricted () && !routes.IsTrustedRouter (trusted));
		i2p::RouterContext router;
		router.Init ();
		assert (!router.SetFamily ("other"));
		assert (router.RestoreFamily ("", true) && router.SavedFamily ().empty ());
		assert (!router.SaveFamily ("-", "team"));
		assert (router.RestoreFamily ("", false) && router.SavedFamily () == "-");
		assert (!router.SaveFamily ("stale", "team") && !router.SaveFamily ("-", "../key"));
		assert (router.SaveFamily ("-", "team"));
		assert (router.GetFamily ().empty () && router.SavedFamily () == "team");
		assert (router.RestoreFamily ("", false) && router.GetFamily () == "team");
		assert (router.SetFamily ("", "team"));
		// Reissuing the same public key changes the pinned cert.
		assert (ASN1_INTEGER_set (X509_get_serialNumber (localCert.get ()), 2) == 1);
		assert (X509_sign (localCert.get (), key.get (), md) > 0);
		{
			std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (anchor.string ().c_str (), "w"), BIO_free);
			assert (file && PEM_write_bio_X509 (file.get (), localCert.get ()) == 1);
		}
		families.LoadCertificates ();
		assert (families.GetFamilyID ("team") == team && !families.GetRouteFamilyID ("team"));
		assert (!router.RestoreFamily ("", false) && router.GetFamily ().empty ());
		assert (router.GetRouterInfoProperty ("family.sig").empty ());
		assert (!router.SaveFamily ("-", "team"));
		assert (router.SaveFamily ("team", "-") && !std::filesystem::exists (home / "family-membership-v1"));
		assert (router.RestoreFamily ("", false) && router.SavedFamily () == "-");
		assert (router.SetFamily ("team", std::string_view { }));
		assert (router.GetFamily () == "team");
		i2p::data::Families loaded;
		loaded.LoadCertificates ();
		assert (loaded.CanPublish ("team"));
		assert (loaded.MatchingAnchor ("team", key.get ()).size () == 64);
		EVP_PKEY * otherRaw = nullptr;
		assert (EVP_PKEY_keygen (generator.get (), &otherRaw) == 1);
		std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> otherKey (otherRaw, EVP_PKEY_free);
		assert (loaded.MatchingAnchor ("team", otherKey.get ()).empty ());
		assert (loaded.VerifyFamily (
			"team", router.GetIdentity ()->GetIdentHash (), router.GetRouterInfoProperty ("family.sig")));
		const auto previousBody = router.GetRouterInfo ().GetSharedBuffer ();
		assert (previousBody);
		assert (!router.SetFamily ("", "stale"));
		const auto duplicate = root / "family" / "duplicate.crt";
		const auto retained = loaded.GetFamilyID ("team");
		assert (retained && loaded.GetRouteFamilyID ("team") == retained);
		std::filesystem::copy_file (anchor, duplicate);
		loaded.LoadCertificates ();
		assert (!loaded.GetRouteFamilyID ("team"));
		assert (!router.SetFamily ("team"));
		std::filesystem::remove (duplicate);
		loaded.LoadCertificates ();
		assert (loaded.GetRouteFamilyID ("team") == retained);
		std::filesystem::remove (keyPath);
		assert (!router.SetFamily ("team"));
		assert (router.GetRouterInfo ().GetSharedBuffer () == previousBody);
		assert (router.SetFamily ("", "team"));
		assert (router.GetFamily ().empty () && router.GetRouterInfoProperty ("family.sig").empty ());
		assert (router.GetRouterInfo ().GetSharedBuffer () != previousBody);
		std::filesystem::remove (anchor);
		loaded.LoadCertificates ();
		assert (loaded.GetFamilyID ("team") == retained && !loaded.GetRouteFamilyID ("team"));
		assert (X509_gmtime_adj (X509_getm_notBefore (localCert.get ()), -3600));
		assert (X509_gmtime_adj (X509_getm_notAfter (localCert.get ()), -60));
		assert (X509_sign (localCert.get (), key.get (), md) > 0);
		{
			std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (anchor.string ().c_str (), "w"), BIO_free);
			assert (file && PEM_write_bio_X509 (file.get (), localCert.get ()) == 1);
		}
		i2p::data::Families expired;
		expired.LoadCertificates ();
		assert (expired.GetFamilyID ("team") && !expired.GetRouteFamilyID ("team"));
		std::filesystem::rename (root / "family", root / "offline-family");
		loaded.LoadCertificates ();
		assert (!loaded.GetTrustInventory ().complete && !loaded.GetRouteFamilyID ("team"));
	}
	auto bytes = HeaderPrefix ();
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, type);
	AppendBe16 (bytes, static_cast<uint16_t> (width * 2));
	AppendBe16 (bytes, 16);
	AppendBe16 (bytes, 7);
	AppendBe64 (bytes, 4);
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, 3);
	bytes.resize (40, 0);
	constexpr char publication[] = "1700000000";
	bytes.insert (bytes.end (), publication, publication + 10);
	bytes.resize (56, 0);
	bytes.insert (bytes.end (), signer, signer + 7);
	bytes.insert (bytes.end (), { 'P', 'K', 3, 4 });
	unsigned char digest[64] { };
	unsigned int length = 0;
	assert (EVP_Digest (bytes.data (), bytes.size (), digest, &length, EVP_sha512 (), nullptr) == 1);
	assert (length == sizeof (digest));
	std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> ctx (EVP_MD_CTX_new (), EVP_MD_CTX_free);
	assert (ctx && EVP_DigestSignInit (ctx.get (), nullptr, md, nullptr, key.get ()) == 1);
	size_t size = static_cast<size_t> (width) * 2;
	const auto offset = bytes.size ();
	bytes.resize (offset + size);
	if (md)
	{
		// Sign the original message to detect double hashing.
		unsigned char der[160] { };
		size_t used = sizeof (der);
		assert (EVP_DigestSign (ctx.get (), der, &used, bytes.data (), offset) == 1);
		const unsigned char * cursor = der;
		std::unique_ptr<ECDSA_SIG, decltype (&ECDSA_SIG_free)> pair (
			d2i_ECDSA_SIG (nullptr, &cursor, static_cast<long> (used)), ECDSA_SIG_free);
		assert (pair && cursor == der + used);
		const BIGNUM *r = nullptr, *s = nullptr;
		ECDSA_SIG_get0 (pair.get (), &r, &s);
		assert (r && s && BN_num_bytes (r) <= width && BN_num_bytes (s) <= width);
		assert (BN_bn2bin (r, bytes.data () + offset + width - BN_num_bytes (r)) == BN_num_bytes (r));
		assert (BN_bn2bin (s, bytes.data () + bytes.size () - BN_num_bytes (s)) == BN_num_bytes (s));
	}
	else
		assert (EVP_DigestSign (ctx.get (), bytes.data () + offset, &size, digest, length) == 1 && size == 64);
	i2p::data::Reseeder reader;
	assert (reader.LoadCertificates () == 1);
	const auto valid = WriteCase (directory, "signed.su3", bytes);
	using i2p::data::ReseedSource;
	const auto document = [&] { return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()); };
	reader.SetClockForTesting ([] { return uint64_t { 1700000000000ULL }; });
	// A valid signature reaches the intentionally truncated ZIP.
	assert (reader.ImportLocal (ReseedSource::Document, document (), { }).error == "protocol");
	// Only authenticated input may reach the installed verifier.
	// Losing it cannot silently retry the ZIP in the caller.
	struct Unavailable final : i2p::data::ReseedVerifier
	{
		int calls = 0;
		std::optional<i2p::data::ReseedBatch> Extract (std::string_view identity, std::span<const uint8_t> der,
			std::string_view payload, std::span<const uint8_t> sig, bool fresh, const std::stop_token &) override
		{
			assert (identity == "fixture" && !der.empty () && !payload.empty () && !sig.empty () && fresh);
			++calls;
			return { };
		}
	};
	auto unavailable = std::make_shared<Unavailable> ();
	i2p::data::Reseeder isolated (unavailable);
	isolated.SetClockForTesting ([] { return uint64_t { 1700000000000ULL }; });
	assert (isolated.LoadCertificates () == 1);
	assert (isolated.ImportLocal (ReseedSource::Document, document (), { }).error == "verifier");
	assert (isolated.ReadZIPFile (valid.c_str ()).error == "signature");
	assert (unavailable->calls == 1);
	assert (reader.ImportLocal (ReseedSource::Configured, document (), { }).error == "bounds");
	assert (
		reader.ImportLocal (ReseedSource::Document, std::string (i2p::data::MAX_LOCAL_RESEED_BYTES + 1, 'x'), { }).error
		== "bounds");
	std::stop_source cancellation;
	cancellation.request_stop ();
	assert (reader.ImportLocal (ReseedSource::Document, document (), cancellation.get_token ()).cancelled);
	reader.SetClockForTesting ([] { return uint64_t { 1703000000000ULL }; });
	assert (reader.ImportLocal (ReseedSource::Document, document (), { }).error == "stale bundle");
	reader.SetClockForTesting ([] { return uint64_t { 1699999699000ULL }; });
	assert (reader.ImportLocal (ReseedSource::Document, document (), { }).error == "stale bundle");
	reader.SetClockForTesting ([] { return uint64_t { 1700000000000ULL }; });
	bytes.at (offset) ^= 1;
	const auto invalid = WriteCase (directory, "bad-signature.su3", bytes);
	assert (reader.ImportLocal (ReseedSource::Document, document (), { }).error == "signature");
	assert (isolated.ImportLocal (ReseedSource::Document, document (), { }).error == "signature");
	assert (unavailable->calls == 1);
	bytes.at (offset) ^= 1;
	bytes.at (offset - 1) ^= 1;
	const auto changed = WriteCase (directory, "changed-content.su3", bytes);
	bytes.at (offset - 1) ^= 1;
	bytes.push_back (0);
	const auto trailing = WriteCase (directory, "trailing.su3", bytes);
	assert (reader.ReadSU3File (valid.c_str ()).error == "protocol");
	assert (reader.ReadSU3File (invalid.c_str ()).error == "signature");
	assert (reader.ReadSU3File (changed.c_str ()).error == "signature");
	assert (reader.ReadSU3File (trailing.c_str ()).error == "protocol");
#ifndef _WIN32
	// Local SU3 snapshots reject a symlink or hard-linked leaf instead of
	// reopening a pathname that can change between size and hash.
	{
		const auto link = directory / "linked.su3";
		std::error_code linkError;
		std::filesystem::create_symlink (valid, link, linkError);
		if (!linkError)
		{
			assert (reader.ReadSU3File (link.string ().c_str ()).error == "file");
			std::filesystem::remove (link, linkError);
		}
		const auto hard = directory / "hardlinked.su3";
		std::filesystem::create_hard_link (valid, hard, linkError);
		if (!linkError)
		{
			assert (reader.ReadSU3File (hard.string ().c_str ()).error == "file");
			std::filesystem::remove (hard, linkError);
		}
	}
#endif
	// A CRL whose issuer does not match must not revoke the anchor.
	{
		std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> other (X509_NAME_new (), X509_NAME_free);
		constexpr unsigned char otherIssuer[] = "other-authority";
		assert (other && X509_NAME_add_entry_by_txt (other.get (), "CN", MBSTRING_ASC, otherIssuer, -1, -1, 0) == 1);
		std::unique_ptr<X509_CRL, decltype (&X509_CRL_free)> wrong (X509_CRL_new (), X509_CRL_free);
		assert (wrong && X509_CRL_set_issuer_name (wrong.get (), other.get ()) == 1);
		assert (X509_CRL_set1_lastUpdate (wrong.get (), X509_getm_notBefore (cert.get ())) == 1);
		assert (X509_CRL_set1_nextUpdate (wrong.get (), X509_getm_notAfter (cert.get ())) == 1);
		auto otherEntry = X509_REVOKED_new ();
		assert (otherEntry && X509_REVOKED_set_serialNumber (otherEntry, X509_get_serialNumber (cert.get ())) == 1);
		assert (X509_REVOKED_set_revocationDate (otherEntry, X509_getm_notBefore (cert.get ())) == 1);
		assert (X509_CRL_add0_revoked (wrong.get (), otherEntry) == 1);
		assert (X509_CRL_sign (wrong.get (), key.get (), md) > 0);
		std::filesystem::create_directories (root / "revocations");
		const auto path = (root / "revocations" / "other-issuer.crl").string ();
		std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (path.c_str (), "w"), BIO_free);
		assert (file && PEM_write_bio_X509_CRL (file.get (), wrong.get ()) == 1);
	}
	assert (reader.LoadCertificates () == 1);
	assert (std::filesystem::remove (root / "revocations" / "other-issuer.crl"));
	std::unique_ptr<X509_CRL, decltype (&X509_CRL_free)> list (X509_CRL_new (), X509_CRL_free);
	assert (list && X509_CRL_set_issuer_name (list.get (), name.get ()) == 1);
	assert (X509_CRL_set1_lastUpdate (list.get (), X509_getm_notBefore (cert.get ())) == 1);
	assert (X509_CRL_set1_nextUpdate (list.get (), X509_getm_notAfter (cert.get ())) == 1);
	auto entry = X509_REVOKED_new ();
	assert (entry && X509_REVOKED_set_serialNumber (entry, X509_get_serialNumber (cert.get ())) == 1);
	assert (X509_REVOKED_set_revocationDate (entry, X509_getm_notBefore (cert.get ())) == 1);
	assert (X509_CRL_add0_revoked (list.get (), entry) == 1);
	assert (X509_CRL_sign (list.get (), key.get (), md) > 0);
	{
		const auto path = (root / "revocations" / "deny.crl").string ();
		std::unique_ptr<BIO, decltype (&BIO_free)> file (BIO_new_file (path.c_str (), "w"), BIO_free);
		assert (file && PEM_write_bio_X509_CRL (file.get (), list.get ()) == 1);
	}
	assert (reader.LoadCertificates () == 0);
	const auto denied = reader.GetTrustInventory ();
	assert (denied.complete && denied.revoked == 1 && denied.loaded == 0);
	assert (denied.rejected == 1 && denied.entries.empty ());
	assert (reader.ReadSU3File (valid.c_str ()).error == "signature");
	assert (std::filesystem::remove (root / "revocations" / "deny.crl"));
}
}

void TestTrustValidityPolicy (const std::filesystem::path & directory)
{
	using i2p::data::ReseedSource;
	const auto previous = i2p::fs::GetCertsDir ();
	auto restore = i2p::modern::ScopeExit ([&] { i2p::fs::SetCertsDir (previous); });
	const auto base = directory / "trust-policy";
	const auto selectTrust = [&] (const std::string & name)
	{
		const auto root = base / name;
		std::error_code error;
		std::filesystem::remove_all (root, error);
		const auto signers = root / "reseed";
		std::filesystem::create_directories (signers, error);
		assert (!error);
		i2p::fs::SetCertsDir (root.string ());
		return signers;
	};
	const auto clock = [] { return uint64_t { 1700000000000ULL }; };

	// A current anchor with a comfortable validity window loads and
	// verifies; the signature reaches the intentionally truncated ZIP.
	{
		const auto signers = selectTrust ("valid");
		auto fixture = CreateTrustFixtureCertificate ({ "fixture" }, false, -60, 90L * 24 * 3600);
		const auto path = signers / "fixture.crt";
		WritePemCertificate (path, fixture.cert.get ());
		const auto document = BundleDocument (BuildSignedTestBundle (fixture.key.get (), "fixture"));
		i2p::data::Reseeder reseeder;
		reseeder.SetClockForTesting (clock);
		assert (reseeder.LoadCertificates () == 1);
		const auto inventory = reseeder.GetTrustInventory ();
		assert (inventory.complete && inventory.loaded == 1 && inventory.rejected == 0);
		assert (inventory.revoked == 0 && inventory.warnings == 0);
		assert (inventory.entries.size () == 1 && inventory.entries.front ().current);
		assert (inventory.entries.front ().fingerprint.size () == 64);
		assert (reseeder.ImportLocal (ReseedSource::Document, document, { }).error == "protocol");
	}

	// Expired and not-yet-valid anchors are still observed by the
	// trust inventory but never authorize a bundle.
	const auto checkOutsideWindow = [&] (const std::string & name, long beginOffset, long endOffset)
	{
		const auto signers = selectTrust (name);
		auto fixture = CreateTrustFixtureCertificate ({ "fixture" }, false, beginOffset, endOffset);
		const auto path = signers / "fixture.crt";
		WritePemCertificate (path, fixture.cert.get ());
		const auto document = BundleDocument (BuildSignedTestBundle (fixture.key.get (), "fixture"));
		i2p::data::Reseeder reseeder;
		reseeder.SetClockForTesting (clock);
		assert (reseeder.LoadCertificates () == 0);
		const auto inventory = reseeder.GetTrustInventory ();
		assert (inventory.complete && inventory.loaded == 1 && inventory.rejected == 0);
		assert (inventory.revoked == 0 && inventory.warnings == 1);
		assert (inventory.entries.size () == 1 && !inventory.entries.front ().current);
		assert (inventory.entries.front ().fingerprint.size () == 64);
		assert (std::filesystem::exists (path));
		assert (reseeder.ImportLocal (ReseedSource::Document, document, { }).error == "signature");
	};
	checkOutsideWindow ("expired", -7200, -3600);
	checkOutsideWindow ("not-yet-valid", 3600, 7200);

	// An anchor loaded while valid must stop verifying once it expires.
	{
		const auto signers = selectTrust ("expiring");
		bool exercised = false;
		for (int attempt = 0; attempt < 3 && !exercised; ++attempt)
		{
			auto fixture = CreateTrustFixtureCertificate ({ "fixture" }, false, -60, 1);
			const auto path = signers / "fixture.crt";
			WritePemCertificate (path, fixture.cert.get ());
			const auto document = BundleDocument (BuildSignedTestBundle (fixture.key.get (), "fixture"));
			i2p::data::Reseeder reseeder;
			reseeder.SetClockForTesting (clock);
			if (reseeder.LoadCertificates () != 1) continue;
			const auto * start = X509_get0_notBefore (fixture.cert.get ());
			const auto * end = X509_get0_notAfter (fixture.cert.get ());
			const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (4);
			while (i2p::crypto::X509TimeWindow (start, end) && std::chrono::steady_clock::now () < deadline)
				std::this_thread::sleep_for (std::chrono::milliseconds (10));
			assert (!i2p::crypto::X509TimeWindow (start, end));
			const auto inventory = reseeder.GetTrustInventory ();
			assert (inventory.complete && inventory.loaded == 1);
			assert (reseeder.ImportLocal (ReseedSource::Document, document, { }).error == "signature");
			exercised = true;
		}
		assert (exercised);
	}

	// Malformed subjects and conflicting CN anchors are rejected
	// without deleting operator files.
	{
		const auto signers = selectTrust ("malformed-cn");
		auto noCn = CreateTrustFixtureCertificate ({ }, true, -60, 3600);
		WritePemCertificate (signers / "no-cn.crt", noCn.cert.get ());
		auto duplicateCn = CreateTrustFixtureCertificate ({ "first", "second" }, false, -60, 3600);
		WritePemCertificate (signers / "duplicate-cn.crt", duplicateCn.cert.get ());
		i2p::data::Reseeder reseeder;
		reseeder.SetClockForTesting (clock);
		assert (reseeder.LoadCertificates () == 0);
		const auto inventory = reseeder.GetTrustInventory ();
		assert (inventory.complete && inventory.loaded == 0 && inventory.rejected == 2);
		assert (inventory.entries.empty ());
		assert (std::filesystem::exists (signers / "no-cn.crt"));
		assert (std::filesystem::exists (signers / "duplicate-cn.crt"));
	}
	{
		const auto signers = selectTrust ("conflicting-cn");
		auto first = CreateTrustFixtureCertificate ({ "conflict" }, false, -60, 3600, 1);
		auto second = CreateTrustFixtureCertificate ({ "conflict" }, false, -60, 3600, 2);
		const auto firstPath = signers / "first.crt";
		const auto secondPath = signers / "second.crt";
		WritePemCertificate (firstPath, first.cert.get ());
		WritePemCertificate (secondPath, second.cert.get ());
		i2p::data::Reseeder reseeder;
		reseeder.SetClockForTesting (clock);
		assert (reseeder.LoadCertificates () == 0);
		const auto inventory = reseeder.GetTrustInventory ();
		assert (inventory.complete && inventory.loaded == 0 && inventory.rejected == 2);
		assert (inventory.revoked == 0 && inventory.entries.empty ());
		assert (std::filesystem::exists (firstPath));
		assert (std::filesystem::exists (secondPath));
		assert (std::filesystem::remove (secondPath));
		assert (reseeder.LoadCertificates () == 1);
		assert (reseeder.GetTrustInventory ().loaded == 1);
	}

	// An out-of-window CRL fails the snapshot closed and leaves both
	// operator files in place.
	{
		const auto signers = selectTrust ("expired-crl");
		auto fixture = CreateTrustFixtureCertificate ({ "fixture" }, false, -60, 3600);
		WritePemCertificate (signers / "fixture.crt", fixture.cert.get ());
		std::unique_ptr<X509_CRL, decltype (&X509_CRL_free)> list (X509_CRL_new (), X509_CRL_free);
		assert (list && X509_CRL_set_issuer_name (list.get (), X509_get_subject_name (fixture.cert.get ())) == 1);
		const auto now = std::time (nullptr);
		std::unique_ptr<ASN1_TIME, decltype (&ASN1_TIME_free)> last (
			ASN1_TIME_set (nullptr, now - 7200), ASN1_TIME_free);
		std::unique_ptr<ASN1_TIME, decltype (&ASN1_TIME_free)> next (
			ASN1_TIME_set (nullptr, now - 3600), ASN1_TIME_free);
		assert (last && next && X509_CRL_set1_lastUpdate (list.get (), last.get ()) == 1);
		assert (X509_CRL_set1_nextUpdate (list.get (), next.get ()) == 1);
		assert (X509_CRL_sign (list.get (), fixture.key.get (), nullptr) > 0);
		WritePemCrl (signers / "expired.crl", list.get ());
		const auto document = BundleDocument (BuildSignedTestBundle (fixture.key.get (), "fixture"));
		i2p::data::Reseeder reseeder;
		reseeder.SetClockForTesting (clock);
		assert (reseeder.LoadCertificates () == 0);
		const auto inventory = reseeder.GetTrustInventory ();
		assert (!inventory.complete && inventory.loaded == 0);
		assert (std::filesystem::exists (signers / "fixture.crt"));
		assert (std::filesystem::exists (signers / "expired.crl"));
		assert (reseeder.ImportLocal (ReseedSource::Document, document, { }).error == "signature");
	}
}

// Official reseed anchors are RSA certificates. Sign the SHA-256 digest
// with raw PKCS#1 v1.5 padding (Java NONEwithRSA) and check the native
// verifier reaches the authenticated archive before reporting its
// intentionally truncated ZIP content.
void TestMandatoryRsaSignature (const std::filesystem::path & directory)
{
	using i2p::data::ReseedSource;
	const auto previous = i2p::fs::GetCertsDir ();
	auto restore = i2p::modern::ScopeExit ([&] { i2p::fs::SetCertsDir (previous); });
	const auto root = directory / "rsa-signature";
	std::filesystem::create_directories (root / "reseed");
	i2p::fs::SetCertsDir (root.string ());

	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) == 1);
	assert (EVP_PKEY_CTX_set_rsa_keygen_bits (generator.get (), 2048) > 0);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) == 1);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (raw, EVP_PKEY_free);
	std::unique_ptr<X509, decltype (&X509_free)> cert (X509_new (), X509_free);
	assert (cert && X509_set_pubkey (cert.get (), key.get ()) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), 1) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (cert.get ()), -60));
	assert (X509_gmtime_adj (X509_getm_notAfter (cert.get ()), 3600));
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	constexpr unsigned char signer[] = "fixture";
	assert (name && X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, signer, -1, -1, 0) == 1);
	assert (X509_set_subject_name (cert.get (), name.get ()) == 1);
	assert (X509_set_issuer_name (cert.get (), name.get ()) == 1);
	assert (X509_sign (cert.get (), key.get (), EVP_sha256 ()) > 0);
	WritePemCertificate (root / "reseed" / "fixture.crt", cert.get ());

	auto bytes = HeaderPrefix ();
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, 4); // RSA_SHA256_2048
	AppendBe16 (bytes, 256);
	AppendBe16 (bytes, 16);
	AppendBe16 (bytes, sizeof (signer) - 1);
	AppendBe64 (bytes, 4);
	AppendBe16 (bytes, 0);
	AppendBe16 (bytes, 3);
	bytes.resize (40, 0);
	constexpr char publication[] = "1700000000";
	bytes.insert (bytes.end (), publication, publication + 10);
	bytes.resize (56, 0);
	bytes.insert (bytes.end (), signer, signer + sizeof (signer) - 1);
	bytes.insert (bytes.end (), { 'P', 'K', 3, 4 });
	std::array<uint8_t, 32> digest { };
	unsigned int digestLength = 0;
	assert (EVP_Digest (bytes.data (), bytes.size (), digest.data (), &digestLength, EVP_sha256 (), nullptr) == 1);
	assert (digestLength == digest.size ());
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> signerContext (
		EVP_PKEY_CTX_new (key.get (), nullptr), EVP_PKEY_CTX_free);
	std::array<uint8_t, 256> signature { };
	size_t signatureLength = signature.size ();
	assert (signerContext && EVP_PKEY_sign_init (signerContext.get ()) == 1
		&& EVP_PKEY_CTX_set_rsa_padding (signerContext.get (), RSA_PKCS1_PADDING) > 0
		&& EVP_PKEY_sign (signerContext.get (), signature.data (), &signatureLength, digest.data (), digestLength) == 1
		&& signatureLength == signature.size ());
	bytes.insert (bytes.end (), signature.begin (), signature.end ());

	i2p::data::Reseeder reader;
	assert (reader.LoadCertificates () == 1);
	reader.SetClockForTesting ([] { return uint64_t { 1700000000000ULL }; });
	const auto document = std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	assert (reader.ImportLocal (ReseedSource::Document, document, { }).error == "protocol");
	std::string altered = document;
	altered.back () ^= 1;
	assert (reader.ImportLocal (ReseedSource::Document, std::move (altered), { }).error == "signature");
}

static void CheckTimeWindow ()
{
	using i2p::crypto::X509TimeWindow;
	using Time = std::unique_ptr<ASN1_TIME, decltype (&ASN1_TIME_free)>;
	constexpr std::time_t now = 1700000000;
	Time start (ASN1_TIME_set (nullptr, now), ASN1_TIME_free);
	Time end (ASN1_TIME_set (nullptr, now + 60), ASN1_TIME_free);
	assert (start && end);
	assert (X509TimeWindow (start.get (), end.get (), now));
	assert (X509TimeWindow (start.get (), end.get (), now + 59));
	assert (!X509TimeWindow (start.get (), end.get (), now - 1));
	assert (!X509TimeWindow (start.get (), end.get (), now + 60));
	assert (!X509TimeWindow (nullptr, end.get (), now));
	assert (!X509TimeWindow (start.get (), nullptr, now));
	assert (!X509TimeWindow (start.get (), end.get (), std::time_t (-1)));
	const auto setTime = [&start] (const char * text)
	{
#if !defined(LIBRESSL_VERSION_NUMBER) && OPENSSL_VERSION_NUMBER >= 0x40100000L
		return ASN1_STRING_set1_string (start.get (), text);
#else
		return ASN1_STRING_set (start.get (), text, -1);
#endif
	};
	assert (setTime ("231331000000Z") == 1);
	assert (!X509TimeWindow (start.get (), end.get (), now));
	assert (setTime ("2311010000Z") == 1);
	assert (!X509TimeWindow (start.get (), end.get (), now));
}

void TestBundledReseedAnchor (const char * path, const char * expectedSerial, const char * expectedCommonName)
{
	BIO * raw = BIO_new_file (path, "rb");
	assert (raw);
	std::unique_ptr<BIO, decltype (&BIO_free)> bio (raw, BIO_free);
	std::unique_ptr<X509, decltype (&X509_free)> cert (
		PEM_read_bio_X509 (bio.get (), nullptr, nullptr, nullptr), X509_free);
	assert (cert);
	const ASN1_INTEGER * serial = X509_get_serialNumber (cert.get ());
	std::unique_ptr<BIGNUM, decltype (&BN_free)> number (ASN1_INTEGER_to_BN (serial, nullptr), BN_free);
	assert (number);
	char * hex = BN_bn2hex (number.get ());
	assert (hex);
	const std::string actualSerial (hex);
	OPENSSL_free (hex);
	// BN_bn2hex omits leading zeroes; these anchor serials are full width.
	assert (std::string (expectedSerial).ends_with (actualSerial));
	assert (actualSerial.size () <= std::string (expectedSerial).size ());
	char commonName[128] = { };
	const int length = i2p::crypto::GetX509NameTextByNID (
		X509_get_subject_name (cert.get ()), NID_commonName, commonName, sizeof (commonName));
	assert (length > 0);
	assert (std::string (commonName, static_cast<size_t> (length)) == expectedCommonName);
}

int main ()
{
	TestRouteHashes ();
	CheckTimeWindow ();
	TestBundledReseedAnchor (
		I2PD_TEST_RESEED_TIDEPEERS_CERT, "4C6BCE5AD82673D643B1BE271FC1BAD1", "operator@tidepeers.org");
	TestBundledReseedAnchor (I2PD_TEST_RESEED_CREATIVECOWPAT_CERT, "2324573B7F2FDF93A6", "creativecowpat@mail.i2p");
	// A per-run directory name keeps two concurrent CTest workers (or a
	// leftover fixture from an aborted run) from sharing this tree; the
	// fixed name is what the openi2pd-fixed-tmp resource lock exists for.
	const auto directory = std::filesystem::temp_directory_path ()
		/ ("openi2pd-su3-bounds-" + std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	std::error_code error;
	std::filesystem::remove_all (directory, error);
	std::filesystem::create_directories (directory, error);
	assert (!error);
	TestCertificateReload (directory);
	TestTrustValidityPolicy (directory);

	std::vector<std::string> cases;

	// Empty and short files.
	cases.push_back (WriteCase (directory, "empty.su3", { }));
	cases.push_back (WriteCase (directory, "short-magic.su3", { 'I', '2', 'P', 's', 'u' }));

	// Valid magic followed by a deliberately truncated fixed header.
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // unused byte
		cases.push_back (WriteCase (directory, "truncated-header.su3", bytes));
	}

	// Java validates the byte after the unused one as FILE_VERSION (0).
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // unused
		bytes.push_back (1); // unsupported file version
		cases.push_back (WriteCase (directory, "bad-file-version.su3", bytes));
	}

	// Valid prefix, then a signature type/length mismatch. This must be
	// rejected before any signature-sized allocation.
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // unused
		bytes.push_back (0); // file version
		AppendBe16 (bytes, 0); // DSA-SHA1
		AppendBe16 (bytes, 41); // DSA signatures are 40 bytes
		cases.push_back (WriteCase (directory, "mismatched-signature-length.su3", bytes));
	}

	// Java rejects an empty signer id and an empty content length.
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // unused
		bytes.push_back (0); // file version
		AppendBe16 (bytes, 0); // signature type
		AppendBe16 (bytes, 40); // signature length
		bytes.push_back (0); // unused
		bytes.push_back (16); // version length
		bytes.push_back (0); // unused
		bytes.push_back (0); // empty signer id
		AppendBe64 (bytes, 1); // content length
		cases.push_back (WriteCase (directory, "empty-signer.su3", bytes));
	}

	// Valid prefix, then an impossible content length.  The parser must
	// not reserve or seek based on this value.
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // format version
		AppendBe16 (bytes, 0); // signature type
		AppendBe16 (bytes, 0); // signature length
		bytes.push_back (0); // unused
		bytes.push_back (0); // version length
		bytes.push_back (0); // unused
		bytes.push_back (0); // signer id length
		AppendBe64 (bytes, 128ULL * 1024 * 1024 + 1); // > MAX_RESEED_CONTENT_LENGTH
		cases.push_back (WriteCase (directory, "oversized-content.su3", bytes));
	}

	// Wrong signer/file/content version paths must fail closed too.
	{
		auto bytes = HeaderPrefix ();
		bytes.push_back (0); // format version
		AppendBe16 (bytes, 0); // signature type
		AppendBe16 (bytes, 0); // signature length
		bytes.push_back (0); // unused
		bytes.push_back (0); // version length
		bytes.push_back (0); // unused
		bytes.push_back (0); // signer id length
		AppendBe64 (bytes, 0); // content length
		bytes.push_back (0); // unused
		bytes.push_back (1); // unsupported file type
		cases.push_back (WriteCase (directory, "bad-file-type.su3", bytes));
	}

	i2p::data::Reseeder reseeder;
	for (const auto & path : cases) assert (reseeder.ProcessSU3File (path.c_str ()) == 0);

	// Java's reseed path verifies SU3. The compiled default must be
	// fail-closed when the configuration does not mention reseed.verify at
	// all.
	{
		i2p::config::Init ();
		const auto configPath = directory / "empty.conf";
		{
			std::ofstream file (configPath, std::ios::trunc);
			assert (file);
			file << "# reseed.verify intentionally omitted\n";
			file.close ();
			assert (file);
		}
		i2p::config::ParseConfig (configPath.string ());
		i2p::config::Finalize ();
		bool verify = false;
		assert (i2p::config::GetOption ("reseed.verify", verify));
		assert (verify);
	}

	TestMandatorySignature (directory);
	TestMandatorySignature (directory, 1, NID_X9_62_prime256v1, 32, EVP_sha256 ());
	TestMandatorySignature (directory, 2, NID_secp384r1, 48, EVP_sha384 ());
	TestMandatorySignature (directory, 3, NID_secp521r1, 66, EVP_sha512 ());
	TestMandatoryRsaSignature (directory);
	for (const bool enabled : { true, false })
	{
		i2p::config::Init ();
		const auto path = directory / "explicit.conf";
		{
			std::ofstream out (path);
			out << "[reseed]\nverify = " << (enabled ? "true" : "false") << '\n';
			out.close ();
			assert (out);
		}
		i2p::config::ParseConfig (path.string ());
		bool rejected = false;
		try
		{
			i2p::config::Finalize ();
		}
		catch (const std::invalid_argument &)
		{
			rejected = true;
		}
		assert (rejected == !enabled);
		TestMandatorySignature (directory);
	}
	std::filesystem::remove_all (directory, error);
	return 0;
}
