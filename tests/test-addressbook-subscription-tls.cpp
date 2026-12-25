/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book subscription TLS policy.
 *
 * Offline checks for the subscription TLS context, operator trust
 * directory bounds, hostname verification, validity windows and TLS 1.2
 * floor. Handshakes run over in-memory BIOs with a temporary test CA
 * and leaf; no socket, destination or network is used.
 */

#include <cassert>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "AddressBook.h"
#include "BoostStream.h"
#include "FS.h"

namespace
{
using Key = std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)>;
using Cert = std::unique_ptr<X509, decltype (&X509_free)>;
using Session = std::unique_ptr<SSL, decltype (&SSL_free)>;

static_assert (std::is_same_v<boost::asio::ssl::stream<i2p::client::BoostAsyncStream>::lowest_layer_type,
	i2p::client::BoostAsyncStream>);
static_assert (std::is_constructible_v<boost::asio::ssl::stream<i2p::client::BoostAsyncStream>,
	i2p::client::BoostAsyncStream, boost::asio::ssl::context &>);
static_assert (requires (i2p::client::BoostAsyncStream & stream) { stream.lowest_layer (); });

Key GenerateKey ()
{
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) > 0);
	assert (EVP_PKEY_CTX_set_rsa_keygen_bits (generator.get (), 2048) > 0);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) > 0);
	return Key (raw, EVP_PKEY_free);
}

void AddExtension (X509 * cert, int nid, std::string value)
{
	std::vector<char> mutableValue (value.begin (), value.end ());
	mutableValue.push_back ('\0');
	std::unique_ptr<X509_EXTENSION, decltype (&X509_EXTENSION_free)> extension (
		X509V3_EXT_nconf_nid (nullptr, nullptr, nid, mutableValue.data ()), X509_EXTENSION_free);
	assert (extension && X509_add_ext (cert, extension.get (), -1) == 1);
}

Cert MakeCert (const std::string & commonName, EVP_PKEY * subjectKey, X509 * issuerCert,
	EVP_PKEY * issuerKey, long notBeforeOffset, long notAfterOffset, bool isCA, long serial,
	const std::string & dnsName = {})
{
	Cert cert (X509_new (), X509_free);
	assert (cert && X509_set_version (cert.get (), 2) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), serial) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (cert.get ()), notBeforeOffset) != nullptr);
	assert (X509_gmtime_adj (X509_getm_notAfter (cert.get ()), notAfterOffset) != nullptr);
	assert (X509_set_pubkey (cert.get (), subjectKey) == 1);
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	assert (name);
	assert (X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC,
				reinterpret_cast<const unsigned char *> (commonName.data ()),
				static_cast<int> (commonName.size ()), -1, 0)
		== 1);
	assert (X509_set_subject_name (cert.get (), name.get ()) == 1);
	assert (X509_set_issuer_name (cert.get (), issuerCert ? X509_get_subject_name (issuerCert) : name.get ())
		== 1);
	if (isCA)
	{
		AddExtension (cert.get (), NID_basic_constraints, "critical,CA:TRUE");
		AddExtension (cert.get (), NID_key_usage, "critical,keyCertSign,cRLSign");
	}
	else
	{
		AddExtension (cert.get (), NID_basic_constraints, "critical,CA:FALSE");
		if (!dnsName.empty ()) AddExtension (cert.get (), NID_subject_alt_name, "DNS:" + dnsName);
	}
	EVP_PKEY * signer = issuerKey ? issuerKey : subjectKey;
	assert (X509_sign (cert.get (), signer, EVP_sha256 ()) > 0);
	return cert;
}

std::string ToPem (X509 * cert)
{
	std::unique_ptr<BIO, decltype (&BIO_free)> bio (BIO_new (BIO_s_mem ()), BIO_free);
	assert (bio && PEM_write_bio_X509 (bio.get (), cert) == 1);
	char * data = nullptr;
	const long length = BIO_get_mem_data (bio.get (), &data);
	assert (length > 0 && data);
	return std::string (data, static_cast<size_t> (length));
}

void WriteText (const std::filesystem::path & path, std::string_view contents)
{
	std::ofstream file (path, std::ios::binary | std::ios::trunc);
	assert (file.is_open ());
	file.write (contents.data (), static_cast<std::streamsize> (contents.size ()));
	file.close ();
	assert (file);
}

struct CertsDirOverride
{
	std::string previous;
	explicit CertsDirOverride (const std::filesystem::path & root)
		: previous (i2p::fs::GetCertsDir ())
	{
		i2p::fs::SetCertsDir (root.string ());
	}
	~CertsDirOverride () { i2p::fs::SetCertsDir (previous); }
};

std::filesystem::path MakeRoot (const char * name)
{
	const auto root = std::filesystem::temp_directory_path ()
		/ (std::string ("openi2pd-") + name + "-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	std::filesystem::create_directories (root);
	return root;
}

void ConfigureServer (boost::asio::ssl::context & server, X509 * cert, EVP_PKEY * key)
{
	assert (SSL_CTX_set_min_proto_version (server.native_handle (), TLS1_2_VERSION) == 1);
	assert (SSL_CTX_use_certificate (server.native_handle (), cert) == 1);
	assert (SSL_CTX_use_PrivateKey (server.native_handle (), key) == 1);
}

bool Handshake (boost::asio::ssl::context & clientContext, boost::asio::ssl::context & serverContext,
	const std::string & host, int & verifyResult)
{
	verifyResult = -1;
	Session client (SSL_new (clientContext.native_handle ()), SSL_free);
	Session server (SSL_new (serverContext.native_handle ()), SSL_free);
	if (!client || !server || !i2p::client::ConfigureSubscriptionTLSHost (client.get (), host)) return false;
	SSL_set_connect_state (client.get ());
	SSL_set_accept_state (server.get ());
	for (SSL * endpoint : { client.get (), server.get () })
	{
		BIO * in = BIO_new (BIO_s_mem ());
		BIO * out = BIO_new (BIO_s_mem ());
		assert (in && out);
		SSL_set_bio (endpoint, in, out);
	}
	bool clientDone = false, serverDone = false;
	for (int step = 0; step < 128 && !(clientDone && serverDone); ++step)
	{
		SSL * from = (step % 2) ? server.get () : client.get ();
		SSL * to = (step % 2) ? client.get () : server.get ();
		bool & done = (from == client.get ()) ? clientDone : serverDone;
		if (!done)
		{
			ERR_clear_error ();
			const int rc = SSL_do_handshake (from);
			if (rc == 1)
				done = true;
			else
			{
				const int error = SSL_get_error (from, rc);
				if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
				{
					if (from == client.get ()) verifyResult = SSL_get_verify_result (from);
					ERR_clear_error ();
					return false;
				}
			}
		}
		char buffer[4096];
		while (BIO_ctrl_pending (SSL_get_wbio (from)) > 0)
		{
			const int count = BIO_read (SSL_get_wbio (from), buffer, sizeof (buffer));
			if (count <= 0) break;
			assert (BIO_write (SSL_get_rbio (to), buffer, count) == count);
		}
	}
	verifyResult = SSL_get_verify_result (client.get ());
	return clientDone && serverDone && verifyResult == X509_V_OK;
}

bool CreateContext (std::shared_ptr<boost::asio::ssl::context> & context)
{
	context.reset ();
	std::string error;
	const bool created = i2p::client::CreateSubscriptionTLSContext (context, error);
	assert (created == static_cast<bool> (context));
	assert (created == error.empty ());
	return created;
}

void TestValidAnchorAndHandshake (const Cert & ca, EVP_PKEY * caKey, const Cert & leaf, EVP_PKEY * leafKey,
	const Cert & leafExpired, const Cert & leafFuture, const Cert & otherCa, EVP_PKEY * otherCaKey)
{
	const auto root = MakeRoot ("addressbook-tls-valid");
	CertsDirOverride overrideDir (root);
	const auto sslDir = root / "ssl";
	std::filesystem::create_directories (sslDir);
	WriteText (sslDir / "ca.pem", ToPem (ca.get ()));
	WriteText (sslDir / ".ignored.pem", "not a certificate\n");
	WriteText (sslDir / "notes.txt", "ignored\n");

	std::shared_ptr<boost::asio::ssl::context> context;
	assert (CreateContext (context));
	assert (context);
	const auto * native = context->native_handle ();
	assert (SSL_CTX_get_min_proto_version (native) == TLS1_2_VERSION);
	assert ((SSL_CTX_get_verify_mode (native) & SSL_VERIFY_PEER) != 0);

	boost::asio::ssl::context server (boost::asio::ssl::context::tls_server);
	ConfigureServer (server, leaf.get (), leafKey);
	int verifyResult = -1;
	assert (Handshake (*context, server, "stats.i2p", verifyResult));
	assert (verifyResult == X509_V_OK);
	assert (!Handshake (*context, server, "other.i2p", verifyResult));
	assert (verifyResult != X509_V_OK);

	boost::asio::ssl::context expiredServer (boost::asio::ssl::context::tls_server);
	ConfigureServer (expiredServer, leafExpired.get (), leafKey);
	assert (!Handshake (*context, expiredServer, "stats.i2p", verifyResult));
	assert (verifyResult != X509_V_OK);

	boost::asio::ssl::context futureServer (boost::asio::ssl::context::tls_server);
	ConfigureServer (futureServer, leafFuture.get (), leafKey);
	assert (!Handshake (*context, futureServer, "stats.i2p", verifyResult));
	assert (verifyResult != X509_V_OK);

	// An unrelated anchor does not trust the leaf; no plaintext fallback
	// exists for HTTPS subscription fetches.
	std::filesystem::remove (sslDir / "ca.pem");
	WriteText (sslDir / "other.pem", ToPem (otherCa.get ()));
	assert (CreateContext (context));
	assert (context);
	assert (!Handshake (*context, server, "stats.i2p", verifyResult));
	assert (verifyResult != X509_V_OK);

	// An absent ssl directory is allowed, but trusts only system CAs.
	std::filesystem::remove_all (sslDir);
	assert (CreateContext (context));
	assert (context);
	assert (!Handshake (*context, server, "stats.i2p", verifyResult));
	assert (verifyResult != X509_V_OK);

	// Host validation rejects clearnet and malformed hosts.
	Session probe (SSL_new (context->native_handle ()), SSL_free);
	assert (probe);
	assert (!i2p::client::ConfigureSubscriptionTLSHost (probe.get (), "example.com"));
	assert (!i2p::client::ConfigureSubscriptionTLSHost (probe.get (), "stats.i2p/path"));
	assert (!i2p::client::ConfigureSubscriptionTLSHost (probe.get (), "stats.i2p bad"));
	assert (i2p::client::ConfigureSubscriptionTLSHost (probe.get (), "stats.i2p"));

	// The redirect policy never downgrades an HTTPS fetch to HTTP.
	std::string next, error;
	assert (!i2p::client::ResolveSubscriptionRedirect (
		"https://stats.i2p/hosts", "http://stats.i2p/hosts", 0, next, error));
	assert (next.empty () && !error.empty ());

	std::error_code ignored;
	std::filesystem::remove_all (root, ignored);
	(void)caKey;
	(void)otherCaKey;
}

void TestTrustDirectorySafety (const Cert & ca, const Cert & expiredLeaf)
{
	const auto root = MakeRoot ("addressbook-tls-safety");
	CertsDirOverride overrideDir (root);
	const auto sslDir = root / "ssl";
	const std::string caPem = ToPem (ca.get ());
	auto reset = [&] () -> std::filesystem::path &
	{
		std::error_code ignored;
		std::filesystem::remove_all (sslDir, ignored);
		std::filesystem::create_directories (sslDir);
		return sslDir;
	};
	auto expectRejected = [&] ()
	{
		std::shared_ptr<boost::asio::ssl::context> context;
		assert (!CreateContext (context));
		assert (!context);
	};

	// A regular file at certificates/ssl is not a trust directory.
	{
		reset ();
		std::filesystem::remove_all (sslDir);
		WriteText (sslDir, caPem);
		expectRejected ();
		std::filesystem::remove (sslDir);
	}

	// Malformed and unsafe entries fail closed.
	{
		reset ();
		WriteText (sslDir / "bad.crt", "not a certificate\n");
		expectRejected ();
	}
	{
		reset ();
		std::filesystem::create_directories (sslDir / "nested");
		expectRejected ();
	}
	{
		reset ();
		std::filesystem::create_directories (sslDir / "bad.crt");
		expectRejected ();
	}
	{
		reset ();
		WriteText (sslDir / "expired.crt", ToPem (expiredLeaf.get ()));
		expectRejected ();
	}
	{
		reset ();
		std::string oversized = caPem;
		oversized.append (
			i2p::client::MAX_SUBSCRIPTION_TLS_TRUST_FILE_BYTES + 1 - oversized.size (), ' ');
		WriteText (sslDir / "large.pem", oversized);
		expectRejected ();
	}
	{
		reset ();
		WriteText (sslDir / "ca.crt", caPem);
		std::string padded = caPem;
		padded.append (i2p::client::MAX_SUBSCRIPTION_TLS_TRUST_FILE_BYTES - caPem.size (), ' ');
		for (size_t i = 0; i < 5; ++i)
			WriteText (sslDir / ("anchor" + std::to_string (i) + ".pem"), padded);
		expectRejected ();
	}
	{
		reset ();
		for (size_t i = 0; i < i2p::client::MAX_SUBSCRIPTION_TLS_TRUST_FILES + 1; ++i)
			WriteText (sslDir / ("ca" + std::to_string (i) + ".crt"), caPem);
		expectRejected ();
	}
#ifndef _WIN32
	{
		reset ();
		const auto target = root / "target-ca.pem";
		WriteText (target, caPem);
		std::error_code linkError;
		std::filesystem::create_symlink (target, sslDir / "link.pem", linkError);
		assert (!linkError);
		expectRejected ();
	}
	{
		reset ();
		const auto target = root / "hard-ca.pem";
		WriteText (target, caPem);
		std::error_code linkError;
		std::filesystem::create_hard_link (target, sslDir / "hard.pem", linkError);
		assert (!linkError);
		expectRejected ();
	}
#endif

	// Dotfiles and disallowed extensions are ignored when a valid anchor
	// is present.
	{
		reset ();
		WriteText (sslDir / "ca.pem", caPem);
		WriteText (sslDir / ".hidden", "garbage\n");
		WriteText (sslDir / "README.txt", "ignored\n");
		std::shared_ptr<boost::asio::ssl::context> context;
		assert (CreateContext (context));
		assert (context);
	}

	std::error_code ignored;
	std::filesystem::remove_all (root, ignored);
}
} // namespace

int main ()
{
	Key caKey = GenerateKey ();
	Cert ca = MakeCert ("OpenI2PD subscription test CA", caKey.get (), nullptr, nullptr, -86400, 86400, true, 2);
	Key leafKey = GenerateKey ();
	Cert leaf = MakeCert ("stats.i2p", leafKey.get (), ca.get (), caKey.get (), -3600, 3600, false, 1, "stats.i2p");
	Cert leafExpired
		= MakeCert ("stats.i2p", leafKey.get (), ca.get (), caKey.get (), -7200, -3600, false, 3, "stats.i2p");
	Cert leafFuture
		= MakeCert ("stats.i2p", leafKey.get (), ca.get (), caKey.get (), 3600, 7200, false, 4, "stats.i2p");
	Key otherCaKey = GenerateKey ();
	Cert otherCa = MakeCert (
		"OpenI2PD other test CA", otherCaKey.get (), nullptr, nullptr, -86400, 86400, true, 5);

	TestValidAnchorAndHandshake (ca, caKey.get (), leaf, leafKey.get (), leafExpired, leafFuture, otherCa,
		otherCaKey.get ());
	TestTrustDirectorySafety (ca, leafExpired);
	return 0;
}
