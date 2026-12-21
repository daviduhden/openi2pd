/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: fixed-authority router persistence regressions.
 * Prepared for manual CI only; this file must not be executed locally.
 */
#include "../privsep/RouterStorage.h"
#include "../privsep/RouterSigner.h"
#include <span>
#include <vector>
#include "../privsep/RunWorker.h"
#include "../privsep/LinuxSandbox.h"
#include "FS.h"
#include <array>
#include <cassert>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include "privsep-test-executable.h"

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return 77;
	const auto support = i2p::privsep::ProbeLinuxIsolation ();
	if (!support.filesystem || !support.seccompFilter) return 77;
	auto root = std::filesystem::temp_directory_path () / ("openi2pd-router-storage-" + std::to_string (::getpid ()));
	assert (std::filesystem::create_directory (root));
	struct Cleanup
	{
		std::filesystem::path path;
		~Cleanup ()
		{
			std::error_code ec;
			std::filesystem::remove_all (path, ec);
		}
	} cleanup { root };
	{
		using namespace i2p::data;
		const auto keyPath = (root / "router.keys").string ();
		auto signer = i2p::privsep::MakeRouterSigner (keyPath);
		PrivateKeys encryption;
		{
			// Destroy the fixture's signer before the real worker
			// launches. Production never loads this entire file.
			auto keys = PrivateKeys::CreateRandomKeys (
				SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
			std::vector<uint8_t> file (keys.GetFullLen ());
			assert (file.size () == DEFAULT_IDENTITY_SIZE + 68);
			assert (keys.ToBuffer (file.data (), file.size ()) == file.size ());
			assert (i2p::fs::AtomicWritePrivate (keyPath,
				std::string_view (reinterpret_cast<const char *> (file.data ()), file.size ())));
			OPENSSL_cleanse (file.data (), file.size ());
		}
		assert (signer->Load (encryption));
		assert (!signer->Load (encryption));
		std::array<uint8_t, 64> signature { };
		assert (!encryption.SignVerified (signature, signature));
		LocalRouterInfo ri;
		ri.SetRouterIdentity (encryption.GetPublic ());
		ri.SetProperty ("netId", "2");
		ri.SetProperty ("router.version", "2.50.0");
		ri.SetProperty ("caps", "L");
		const uint8_t key[32] = { 0x11 }, iv[16] = { 0x22 };
		ri.AddNTCP2Address (key, iv, 12345, RouterInfo::AddressCaps::eV4);
		assert (!ri.CreateBuffer (encryption));
		assert (ri.CreateBuffer (encryption, signer.get ()));
		struct FalseSigner final : RouterInfoSigner
		{
			bool Load (PrivateKeys &) override { return false; }
			bool Sign (std::span<const uint8_t>, std::span<uint8_t>) noexcept override { return true; }
			void Stop () noexcept override { }
		} invalid;
		auto saved = ri.GetSharedBuffer ();
		assert (!ri.CreateBuffer (encryption, &invalid));
		assert (ri.GetSharedBuffer () == saved);
		auto published = ri.CopyBuffer ();
		assert (published && published->GetBufferLen () > 64);
		const std::span body (published->data (), published->GetBufferLen () - 64);
		assert (encryption.GetPublic ()->Verify (body.data (), body.size (), body.data () + body.size ()));
		assert (RouterInfo::ValidSigningBody (encryption.GetPublic (), body, ri.GetTimestamp ()));
		assert (!RouterInfo::ValidSigningBody (encryption.GetPublic (), body, ri.GetTimestamp () + 120001));
		body.front () ^= 1;
		assert (!RouterInfo::ValidSigningBody (encryption.GetPublic (), body, ri.GetTimestamp ()));
		assert (!signer->Sign (body, signature));
		body.front () ^= 1;
		assert (!signer->Sign (body, signature));
		signer->Stop ();
		assert (!ri.CreateBuffer (encryption, signer.get ()));
		assert (std::filesystem::remove (keyPath));
		PrivateKeys missing;
		auto unavailable = i2p::privsep::MakeRouterSigner (keyPath);
		assert (!unavailable->Load (missing));
		unavailable->Stop ();
	}
	i2p::privsep::RouterStorageClient client;
	std::string error;
	assert (client.Start (root, error));
	const std::array<uint8_t, 5> bytes { 1, 0, 2, 0, 3 };
	using File = i2p::data::RouterPersistentFile;
	for (auto file : { File::RouterKeys, File::RouterInfo, File::NTCP2Keys, File::SSU2Keys })
	{
		assert (client.Write (file, bytes));
		auto path = root / i2p::data::RouterPersistentFileName (file);
		struct stat status { };
		assert (::stat (path.c_str (), &status) == 0 && (status.st_mode & 0777) == 0600);
		std::ifstream input (path, std::ios::binary);
		std::array<uint8_t, 5> read { };
		input.read (reinterpret_cast<char *> (read.data ()), read.size ());
		assert (input && read == bytes);
	}
	assert (!client.Write (static_cast<File> (255), bytes));
	assert (!client.Write (File::RouterKeys, { }));
	// A worker-level rejection (here an unsafe symlink target) must not
	// poison the channel: the following request uses the same ready
	// worker.
	std::filesystem::remove (root / "router.keys");
	std::filesystem::create_symlink ("/etc/passwd", root / "router.keys");
	assert (!client.Write (File::RouterKeys, bytes));
	std::filesystem::remove (root / "router.keys");
	assert (client.Write (File::RouterKeys, bytes));
	client.Stop ();
	assert (!client.Write (File::RouterKeys, bytes));
	// A failed transport must not cause core dispatch to write a local key
	// file.
	i2p::data::InstallRouterPersistenceWriter ([] (File, std::span<const uint8_t>) { return false; });
	assert (!i2p::data::WriteRouterPersistentFile (File::RouterKeys, bytes));
	i2p::data::InstallRouterPersistenceWriter ({ });
	// The direct fallback must create a private file atomically. Replacing
	// a symlink leaf must not write through to its target.
	i2p::fs::DetectDataDir (root.string (), false);
	const auto directPath = root / "router.keys";
	const auto outsidePath = root / "outside-keys";
	{
		std::ofstream outside (outsidePath);
		outside << "unchanged";
	}
	std::filesystem::remove (directPath);
	std::filesystem::create_symlink (outsidePath, directPath);
	assert (i2p::data::WriteRouterPersistentFile (File::RouterKeys, bytes));
	assert (!std::filesystem::is_symlink (directPath));
	std::ifstream outside (outsidePath);
	std::string outsideContents;
	outside >> outsideContents;
	assert (outsideContents == "unchanged");
	struct stat directStatus { };
	assert (::stat (directPath.c_str (), &directStatus) == 0 && (directStatus.st_mode & 0777) == 0600);
	// Link substitution is rejected; the outside object remains unchanged.
	std::filesystem::remove (root / "router.keys");
	std::filesystem::create_symlink ("/etc/passwd", root / "router.keys");
	assert (client.Start (root, error));
	assert (!client.Write (File::RouterKeys, bytes));
	client.Stop ();
#endif
}
