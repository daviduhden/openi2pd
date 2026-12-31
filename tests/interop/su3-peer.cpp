/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: CI-only verifier of Java-generated ECDSA and DSA-SHA1 SU3
 * files.
 */
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <unistd.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

#include "FS.h"
#include "Modern.h"
#include "Reseed.h"

namespace
{
using namespace i2p::data;

// CI-only certificate provisioning. Input is a single ephemeral
// PKCS#8 key from Java. Emit only its self-signed public X.509
// certificate. Never open a key file or dump provider errors.
bool IssueCertificate ()
{
	std::array<unsigned char, 1024> bytes { };
	auto wipe = i2p::modern::ScopeExit ([&] () noexcept { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
	size_t used = 0;
	while (used < bytes.size ())
	{
		const auto count = ::read (STDIN_FILENO, bytes.data () + used, bytes.size () - used);
		if (count < 0 && errno == EINTR) continue;
		if (count < 0) return false;
		if (!count) break;
		used += static_cast<size_t> (count);
	}
	if (!used || used == bytes.size ()) return false;
	const unsigned char * cursor = bytes.data ();
	std::unique_ptr<PKCS8_PRIV_KEY_INFO, decltype (&PKCS8_PRIV_KEY_INFO_free)> input (
		d2i_PKCS8_PRIV_KEY_INFO (nullptr, &cursor, static_cast<long> (used)), PKCS8_PRIV_KEY_INFO_free);
	if (!input || cursor != bytes.data () + used) return false;
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (EVP_PKCS82PKEY (input.get ()), EVP_PKEY_free);
	if (!key) return false;
	const auto family = EVP_PKEY_base_id (key.get ());
	const auto bits = EVP_PKEY_bits (key.get ());
	const EVP_MD * md = nullptr;
	if (family == EVP_PKEY_EC)
		md = bits == 256 ? EVP_sha256 () : bits == 384 ? EVP_sha384 () : bits == 521 ? EVP_sha512 () : nullptr;
	else if (family == EVP_PKEY_DSA && bits == 1024)
		md = EVP_sha1 ();
	if (!md) return false;
	std::unique_ptr<X509, decltype (&X509_free)> cert (X509_new (), X509_free);
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	constexpr unsigned char signer[] = "fixture.invalid";
	return cert && name && X509_set_version (cert.get (), 2) == 1
		&& ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), 1) == 1
		&& X509_gmtime_adj (X509_getm_notBefore (cert.get ()), -60)
		&& X509_gmtime_adj (X509_getm_notAfter (cert.get ()), 3600)
		&& X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, signer, -1, -1, 0) == 1
		&& X509_set_subject_name (cert.get (), name.get ()) == 1 && X509_set_issuer_name (cert.get (), name.get ()) == 1
		&& X509_set_pubkey (cert.get (), key.get ()) == 1 && X509_sign (cert.get (), key.get (), md) > 0
		&& X509_verify (cert.get (), key.get ()) == 1 && PEM_write_X509 (stdout, cert.get ()) == 1
		&& std::fflush (stdout) == 0;
}

// Use the worker's actual extraction entry point in process.
// Only the test consumes the marker. Never publish it to netDb.
struct Observe final : ReseedVerifier
{
	unsigned calls = 0;
	std::string publicKey;
	std::optional<ReseedBatch> extracted;

	std::optional<ReseedBatch> Extract (std::string_view signer, std::span<const uint8_t> key, std::string_view body,
		std::span<const uint8_t> signature, bool fresh, const std::stop_token & token) override
	{
		++calls;
		if (token.stop_requested () || !fresh || signer != "fixture.invalid" || key.empty ()) return { };
		publicKey.assign (reinterpret_cast<const char *> (key.data ()), key.size ());
		std::string document (body);
		document.append (reinterpret_cast<const char *> (signature.data ()), signature.size ());
		extracted = Reseeder::ExtractSigned (std::string (signer), publicKey, std::move (document), fresh);
		if (!extracted) return { };
		return ReseedBatch { };
	}
};

std::string Load (const char * name)
{
	std::ifstream input (name, std::ios::binary | std::ios::ate);
	const std::streamoff length = input.tellg ();
	if (length <= 0 || length > 8192 || !input.seekg (0)) return { };
	std::string bytes (static_cast<size_t> (length), '\0');
	if (!input.read (bytes.data (), static_cast<std::streamsize> (length))) return { };
	return bytes;
}

bool Check (uint8_t code)
{
	const auto root = std::filesystem::current_path ();
	i2p::fs::SetCertsDir ((root / "certificates").string ());
	auto observer = std::make_shared<Observe> ();
	Reseeder reader (observer);
	if (reader.LoadCertificates () != 1) return false;
	const auto bytes = Load ("signed.su3");
	constexpr std::array<size_t, 4> sizes { 40, 64, 96, 132 };
	if (code > 3 || bytes.size () < 1024 || bytes[8] || static_cast<uint8_t> (bytes[9]) != code || bytes[10]
		|| static_cast<uint8_t> (bytes[11]) != sizes[code])
		return false;
	std::puts ("SU3 native trust and extraction");
	const auto result = reader.ImportLocal (ReseedSource::Document, bytes, { });
	if (!result.error.empty () || result.imported || observer->calls != 1 || !observer->extracted
		|| *observer->extracted != ReseedBatch { std::vector<uint8_t> (1024, code) })
		return false;

	// Authentication must stop both mutations before even one
	// extraction call. Test the second verifier independently.
	for (const auto * name : { "content.su3", "signature.su3" })
	{
		std::puts (name);
		const auto altered = Load (name);
		if (altered.size () != bytes.size () || altered == bytes
			|| reader.ImportLocal (ReseedSource::Document, altered, { }).error != "signature" || observer->calls != 1
			|| Reseeder::ExtractSigned ("fixture.invalid", observer->publicKey, altered, true))
			return false;
	}
	std::puts ("SU3 native signature extent");
	for (const auto & malformed : { bytes.substr (0, bytes.size () - 1), bytes + '\0' })
		if (reader.ImportLocal (ReseedSource::Document, malformed, { }).error != "protocol" || observer->calls != 1)
			return false;

	// A second valid certificate has the same CN on a different
	// curve. A successful reload rules out an empty trust store.
	std::puts ("SU3 native wrong curve");
	i2p::fs::SetCertsDir ((root / "other").string ());
	return reader.LoadCertificates () == 1
		&& reader.ImportLocal (ReseedSource::Document, bytes, { }).error == "signature" && observer->calls == 1;
}
}

int main (int argc, char ** argv)
{
	if (argc == 2 && std::string_view (argv[1]) == "--certificate") return IssueCertificate () ? 0 : 1;
	if (argc != 2 || std::string_view (argv[1]).size () != 1 || argv[1][0] < '0' || argv[1][0] > '3') return 2;
	if (!Check (static_cast<uint8_t> (argv[1][0] - '0')))
	{
		std::fputs ("Java SU3 differential failed\n", stderr);
		return 1;
	}
	return 0;
}
