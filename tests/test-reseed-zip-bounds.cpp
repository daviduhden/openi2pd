/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test reseed zip bounds.
 *
 * Checks the reseed ZIP reader's local-header and descriptor bounds,
 * deflate/CRC handling, proposal-147 netid URL composition, DSA-SHA1
 * SU3 verification (raw r||s, SHA-1 digest, wrong key/digest
 * rejection) and rejection of oversized, truncated or inconsistent
 * entries before AddRouterInfo.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <zlib.h>

#include "Crypto.h"
#include "FS.h"
#include "Identity.h"
#include "Reseed.h"

namespace
{
void AppendLe16 (std::vector<uint8_t> & out, uint16_t value)
{
	out.push_back (static_cast<uint8_t> (value));
	out.push_back (static_cast<uint8_t> (value >> 8));
}

void AppendLe32 (std::vector<uint8_t> & out, uint32_t value)
{
	for (int shift = 0; shift < 32; shift += 8) out.push_back (static_cast<uint8_t> (value >> shift));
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

std::vector<uint8_t> LocalFileHeader (uint32_t compressedSize, uint32_t uncompressedSize, uint16_t fileNameLength,
	uint16_t compressionMethod = 0, uint16_t bitFlag = 0, uint32_t crc32 = 0)
{
	std::vector<uint8_t> out;
	AppendLe32 (out, 0x04034B50); // local file header signature
	AppendLe16 (out, 20); // version needed
	AppendLe16 (out, bitFlag); // flags
	AppendLe16 (out, compressionMethod); // compression: stored or deflate
	AppendLe16 (out, 0); // modification time
	AppendLe16 (out, 0); // modification date
	AppendLe32 (out, crc32);
	AppendLe32 (out, compressedSize);
	AppendLe32 (out, uncompressedSize);
	AppendLe16 (out, fileNameLength);
	AppendLe16 (out, 0); // extra field length
	return out;
}

// A single final stored block is valid raw deflate and needs no zlib
// helper in the test. It lets the fixture reach inflate, CRC and
// AddRouterInfo without embedding precomputed compressed bytes.
std::vector<uint8_t> RawDeflateStored (const std::vector<uint8_t> & data)
{
	assert (data.size () <= 0xFFFF);
	const auto length = static_cast<uint16_t> (data.size ());
	std::vector<uint8_t> out;
	out.push_back (0x01); // BFINAL = 1, BTYPE = 00 (stored)
	AppendLe16 (out, length);
	AppendLe16 (out, static_cast<uint16_t> (~length));
	out.insert (out.end (), data.begin (), data.end ());
	return out;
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

std::vector<uint8_t> BuildStoredZip (const std::string & name, const std::vector<uint8_t> & payload)
{
	auto bytes = LocalFileHeader (static_cast<uint32_t> (payload.size ()), static_cast<uint32_t> (payload.size ()),
		static_cast<uint16_t> (name.size ()), 0, 0,
		static_cast<uint32_t> (crc32 (0, payload.data (), static_cast<uInt> (payload.size ()))));
	bytes.insert (bytes.end (), name.begin (), name.end ());
	bytes.insert (bytes.end (), payload.begin (), payload.end ());
	AppendLe32 (bytes, 0x02014B50); // central directory header signature
	return bytes;
}

struct DsaFixture
{
	std::array<uint8_t, i2p::crypto::DSA_PRIVATE_KEY_LENGTH> priv { };
	std::array<uint8_t, i2p::crypto::DSA_PUBLIC_KEY_LENGTH> pub { };
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key { nullptr, EVP_PKEY_free };
	DsaFixture () = default;
	DsaFixture (const DsaFixture &) = delete;
	DsaFixture & operator= (const DsaFixture &) = delete;
	DsaFixture (DsaFixture &&) noexcept = default;
	DsaFixture & operator= (DsaFixture &&) noexcept = default;
	~DsaFixture () { OPENSSL_cleanse (priv.data (), priv.size ()); }
};

DsaFixture MakeDsaFixture ()
{
	DsaFixture fixture;
	assert (i2p::crypto::CreateDSARandomKeys (fixture.priv.data (), fixture.pub.data ()));
	BIGNUM * pub = BN_bin2bn (fixture.pub.data (), static_cast<int> (fixture.pub.size ()), nullptr);
	BIGNUM * priv = BN_bin2bn (fixture.priv.data (), static_cast<int> (fixture.priv.size ()), nullptr);
	assert (pub && priv);
#ifndef LIBRESSL_VERSION_NUMBER
	fixture.key.reset (i2p::crypto::CreateDSA (pub, priv));
	BN_free (pub);
	BN_clear_free (priv);
#else
	std::unique_ptr<DSA, decltype (&DSA_free)> dsa (i2p::crypto::CreateDSA (), DSA_free);
	assert (dsa && DSA_set0_key (dsa.get (), pub, priv) == 1);
	EVP_PKEY * raw = EVP_PKEY_new ();
	assert (raw && EVP_PKEY_set1_DSA (raw, dsa.get ()) == 1);
	fixture.key.reset (raw);
#endif
	assert (fixture.key);
	return fixture;
}

std::vector<uint8_t> PublicKeyDer (EVP_PKEY * key)
{
	const int length = i2d_PUBKEY (key, nullptr);
	assert (length > 0);
	std::vector<uint8_t> der (static_cast<size_t> (length));
	auto out = der.data ();
	assert (i2d_PUBKEY (key, &out) == length);
	return der;
}

void SignDsaDigest (const DsaFixture & fixture, const std::array<uint8_t, 20> & digest,
	std::array<uint8_t, i2p::crypto::DSA_SIGNATURE_LENGTH> & signature)
{
	signature.fill (0);
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> ctx (
		EVP_PKEY_CTX_new (fixture.key.get (), nullptr), EVP_PKEY_CTX_free);
	assert (ctx && EVP_PKEY_sign_init (ctx.get ()) == 1
		&& EVP_PKEY_CTX_set_signature_md (ctx.get (), EVP_sha1 ()) > 0);
	std::vector<uint8_t> der (256);
	size_t derLength = der.size ();
	assert (EVP_PKEY_sign (ctx.get (), der.data (), &derLength, digest.data (), digest.size ()) == 1
		&& derLength > 0 && derLength <= der.size ());
	const uint8_t * cursor = der.data ();
	std::unique_ptr<DSA_SIG, decltype (&DSA_SIG_free)> pair (
		d2i_DSA_SIG (nullptr, &cursor, static_cast<long> (derLength)), DSA_SIG_free);
	assert (pair && cursor == der.data () + derLength);
	const BIGNUM * r = nullptr, * s = nullptr;
	DSA_SIG_get0 (pair.get (), &r, &s);
	const int rLength = r ? BN_num_bytes (r) : 0;
	const int sLength = s ? BN_num_bytes (s) : 0;
	const int half = static_cast<int> (signature.size () / 2);
	assert (rLength > 0 && rLength <= half && sLength > 0 && sLength <= half);
	assert (BN_bn2bin (r, signature.data () + half - rLength) == rLength);
	assert (BN_bn2bin (s, signature.data () + signature.size () - sLength) == sLength);
}

std::string SignDsaSu3 (const DsaFixture & fixture, const std::vector<uint8_t> & content, bool doubleHash = false)
{
	auto bytes = std::vector<uint8_t> { 'I', '2', 'P', 's', 'u', '3' };
	bytes.push_back (0); // unused
	bytes.push_back (0); // file version
	AppendBe16 (bytes, static_cast<uint16_t> (i2p::data::SIGNING_KEY_TYPE_DSA_SHA1));
	AppendBe16 (bytes, static_cast<uint16_t> (i2p::crypto::DSA_SIGNATURE_LENGTH));
	bytes.push_back (0); // unused
	bytes.push_back (16); // version length
	bytes.push_back (0); // unused
	bytes.push_back (7); // signer length
	AppendBe64 (bytes, content.size ());
	bytes.push_back (0); // unused
	bytes.push_back (0); // zip file type
	bytes.push_back (0); // unused
	bytes.push_back (3); // reseed content type
	bytes.resize (40, 0);
	constexpr char publication[] = "1700000000";
	bytes.insert (bytes.end (), publication, publication + sizeof (publication) - 1);
	bytes.resize (56, 0);
	constexpr char signer[] = "fixture";
	bytes.insert (bytes.end (), signer, signer + sizeof (signer) - 1);
	bytes.insert (bytes.end (), content.begin (), content.end ());
	std::array<uint8_t, 20> digest { };
	unsigned int digestLength = 0;
	assert (EVP_Digest (bytes.data (), bytes.size (), digest.data (), &digestLength, EVP_sha1 (), nullptr) == 1
		&& digestLength == digest.size ());
	if (doubleHash)
	{
		std::array<uint8_t, 20> inner { };
		unsigned int innerLength = 0;
		assert (EVP_Digest (digest.data (), digest.size (), inner.data (), &innerLength, EVP_sha1 (), nullptr) == 1
			&& innerLength == inner.size ());
		digest = inner;
	}
	std::array<uint8_t, i2p::crypto::DSA_SIGNATURE_LENGTH> signature { };
	SignDsaDigest (fixture, digest, signature);
	bytes.insert (bytes.end (), signature.begin (), signature.end ());
	return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
}

void WriteDsaCertificate (const std::filesystem::path & directory, const DsaFixture & fixture, const char * commonName)
{
	std::filesystem::create_directories (directory);
	std::unique_ptr<X509, decltype (&X509_free)> cert (X509_new (), X509_free);
	assert (cert && X509_set_version (cert.get (), 2) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), 1) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (cert.get ()), -60));
	assert (X509_gmtime_adj (X509_getm_notAfter (cert.get ()), 3600));
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	const auto * text = reinterpret_cast<const unsigned char *> (commonName);
	assert (name && X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, text, -1, -1, 0) == 1);
	assert (X509_set_subject_name (cert.get (), name.get ()) == 1);
	assert (X509_set_issuer_name (cert.get (), name.get ()) == 1);
	assert (X509_set_pubkey (cert.get (), fixture.key.get ()) == 1);
	assert (X509_sign (cert.get (), fixture.key.get (), EVP_sha1 ()) > 0);
	assert (X509_verify (cert.get (), fixture.key.get ()) == 1);
	const auto path = directory / "fixture.crt";
	std::unique_ptr<BIO, decltype (&BIO_free)> bio (BIO_new_file (path.string ().c_str (), "w"), BIO_free);
	assert (bio && PEM_write_bio_X509 (bio.get (), cert.get ()) == 1);
}

void TestDsaSu3 (const std::filesystem::path & directory)
{
	using namespace i2p::data;
	using namespace i2p::crypto;
	auto fixture = MakeDsaFixture ();
	auto other = MakeDsaFixture ();
	const auto spki = PublicKeyDer (fixture.key.get ());
	const std::string spkiView (reinterpret_cast<const char *> (spki.data ()), spki.size ());
	const auto otherSpki = PublicKeyDer (other.key.get ());
	const std::string otherView (reinterpret_cast<const char *> (otherSpki.data ()), otherSpki.size ());
	const std::vector<uint8_t> marker { 'D', 'S', 'A', '!' };
	const auto archive = BuildStoredZip ("routerInfo-dsa.dat", marker);
	const auto document = SignDsaSu3 (fixture, archive);
	auto extracted = Reseeder::ExtractSigned ("fixture", spkiView, document, false);
	assert (extracted && *extracted == ReseedBatch { marker });

	std::string badSignature = document;
	badSignature.back () ^= 1;
	assert (!Reseeder::ExtractSigned ("fixture", spkiView, badSignature, false));
	std::string badContent = document;
	const auto contentOffset = document.size () - archive.size () - DSA_SIGNATURE_LENGTH;
	assert (contentOffset > 0 && badContent[contentOffset] == static_cast<char> (archive.front ()));
	badContent[contentOffset] ^= 1;
	assert (!Reseeder::ExtractSigned ("fixture", spkiView, badContent, false));
	assert (!Reseeder::ExtractSigned ("fixture", otherView, document, false));
	const auto doubleHashed = SignDsaSu3 (fixture, archive, true);
	assert (!Reseeder::ExtractSigned ("fixture", spkiView, doubleHashed, false));

	const auto previous = i2p::fs::GetCertsDir ();
	const auto trust = directory / "dsa-trust";
	WriteDsaCertificate (trust / "reseed", fixture, "fixture");
	i2p::fs::SetCertsDir (trust.string ());
	Reseeder reader;
	assert (reader.LoadCertificates () == 1);
	reader.SetClockForTesting ([] { return uint64_t { 1700000000000ULL }; });
	const std::vector<uint8_t> truncated { 'P', 'K', 3, 4 };
	const auto certDocument = SignDsaSu3 (fixture, truncated);
	assert (reader.ImportLocal (ReseedSource::Document, certDocument, { }).error == "protocol");
	std::string badCertDocument = certDocument;
	badCertDocument.back () ^= 1;
	assert (reader.ImportLocal (ReseedSource::Document, badCertDocument, { }).error == "signature");
	i2p::fs::SetCertsDir (previous);
}
}

int main ()
{
	const auto directory = std::filesystem::temp_directory_path () / "openi2pd-reseed-zip-bounds";
	std::error_code error;
	std::filesystem::remove_all (directory, error);
	std::filesystem::create_directories (directory, error);
	assert (!error);

	i2p::data::Reseeder reseeder;
	std::vector<std::string> cases;

	// Both declared sizes exceed MAX_RESEED_FILE_SIZE. The parser must
	// reject them before allocating the compressed/uncompressed buffers.
	cases.push_back (WriteCase (directory, "oversized.zip", LocalFileHeader (0xFFFFFFFFu, 0xFFFFFFFFu, 0)));

	// A 255-byte name is rejected by the fixed-size name buffer.
	{
		auto bytes = LocalFileHeader (1, 1, 255);
		bytes.resize (bytes.size () + 255, 'a');
		cases.push_back (WriteCase (directory, "long-name.zip", bytes));
	}

	// The header claims 10 stored bytes but the file has none.
	{
		auto bytes = LocalFileHeader (10, 10, 0);
		cases.push_back (WriteCase (directory, "truncated-data.zip", bytes));
	}

	// A truncated header must not be accepted either.
	cases.push_back (WriteCase (directory, "truncated-header.zip", { 0x50, 0x4B, 0x03, 0x04, 20 }));

	// A stored entry reaches the uncompressed AddRouterInfo path. The
	// payload
	// is not a RouterInfo, so the parser must reject it after the buffers
	// have
	// been allocated and released.
	{
		auto bytes = LocalFileHeader (4, 4, 4);
		const uint8_t name[4] = { 't', 'e', 's', 't' };
		bytes.insert (bytes.end (), name, name + sizeof (name));
		const uint8_t payload[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
		bytes.insert (bytes.end (), payload, payload + sizeof (payload));
		cases.push_back (WriteCase (directory, "stored-payload.zip", bytes));
	}

	// A complete deflate stream with a wrong CRC exercises the
	// uncompressed buffer and the CRC failure path.
	{
		const std::vector<uint8_t> payload (32, 'A');
		const auto deflated = RawDeflateStored (payload);
		auto bytes = LocalFileHeader (static_cast<uint32_t> (deflated.size ()), static_cast<uint32_t> (payload.size ()),
			0, 8 /* deflate */, 0, 0 /* wrong CRC */);
		bytes.insert (bytes.end (), deflated.begin (), deflated.end ());
		cases.push_back (WriteCase (directory, "deflated-bad-crc.zip", bytes));
	}

	// A truncated deflate stream must not reach CRC32/AddRouterInfo and
	// must release both buffers on the error path.
	{
		const std::vector<uint8_t> payload (32, 'A');
		auto deflated = RawDeflateStored (payload);
		deflated.resize (deflated.size () - 8); // cut into the stored block
		auto bytes = LocalFileHeader (
			static_cast<uint32_t> (deflated.size ()), static_cast<uint32_t> (payload.size ()), 0, 8 /* deflate */);
		bytes.insert (bytes.end (), deflated.begin (), deflated.end ());
		cases.push_back (WriteCase (directory, "deflated-truncated.zip", bytes));
	}

	// Streaming entry: the local header has zero sizes and the real values
	// are in the trailing data descriptor. The descriptor signature is
	// consumed as part of the compressed data, as the reader has always
	// done.
	{
		const std::vector<uint8_t> payload { 'n', 'o', 't', 'a', 'r', 'o', 'u', 't', 'e', 'r' };
		auto bytes = LocalFileHeader (0, 0, 0, 0, 0x0008 /* data descriptor */);
		bytes.insert (bytes.end (), payload.begin (), payload.end ());
		AppendLe32 (bytes, 0x08074B50); // data descriptor signature
		AppendLe32 (bytes, 0); // CRC32
		AppendLe32 (bytes, static_cast<uint32_t> (payload.size ())); // compressed size
		AppendLe32 (bytes, static_cast<uint32_t> (payload.size ())); // uncompressed size
		cases.push_back (WriteCase (directory, "data-descriptor.zip", bytes));
	}

	// The descriptor sizes are attacker controlled as well. A value that
	// would wrap when the 4-byte signature is added must be rejected
	// before the buffers are allocated.
	{
		auto bytes = LocalFileHeader (0, 0, 0, 0, 0x0008 /* data descriptor */);
		bytes.push_back ('x'); // one byte before the descriptor
		AppendLe32 (bytes, 0x08074B50); // data descriptor signature
		AppendLe32 (bytes, 0); // CRC32
		AppendLe32 (bytes, 0xFFFFFFFEu); // compressed size; +4 would wrap
		AppendLe32 (bytes, 0); // uncompressed size
		cases.push_back (WriteCase (directory, "data-descriptor-oversized.zip", bytes));
	}

	for (const auto & path : cases) assert (reseeder.ProcessZIPFile (path.c_str ()) == 0);

	TestDsaSu3 (directory);

	// Proposal 147: the router network ID is appended without destroying
	// an existing query string, and an explicit netid is never duplicated.
	assert (i2p::data::AppendReseedNetId ("https://example.invalid/i2pseeds.su3", 2)
		== "https://example.invalid/i2pseeds.su3?netid=2");
	assert (i2p::data::AppendReseedNetId ("https://example.invalid/i2pseeds.su3?x=1", 2)
		== "https://example.invalid/i2pseeds.su3?x=1&netid=2");
	assert (i2p::data::AppendReseedNetId ("https://example.invalid/i2pseeds.su3?netid=7", 2)
		== "https://example.invalid/i2pseeds.su3?netid=7");

	std::filesystem::remove_all (directory, error);
	return 0;
}
