/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: fixed-authority router persistence regressions.
 * Prepared for manual CI only; this file must not be executed locally.
 */
#include "../privsep/RouterStorage.h"
#include "../privsep/RouterSigner.h"
#include "../privsep/ReseedVerifier.h"
#include "../privsep/Worker.h"
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__OpenBSD__)
#include "../tools/reseed.hpp"
#include <openssl/x509.h>
#endif
#include <span>
#include <vector>
#include "../privsep/RunWorker.h"
#include "../privsep/LinuxSandbox.h"
#include "FS.h"
#include "Timestamp.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <fstream>
#include <optional>
#include <string_view>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "privsep-test-executable.h"
#include "capability-skip.h"
#ifdef __OpenBSD__
#include <cstdlib>
#include "private-input-worker-fixture.h"
#endif

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__OpenBSD__)
namespace
{
// Send multiple chunks and require the exact candidate bytes in
// order. These markers must never pass independent netDb admission.
void ExerciseVerifier ()
{
	auto verifier = i2p::privsep::MakeReseedVerifier ();
	assert (verifier);
	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) == 1);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) == 1);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (raw, EVP_PKEY_free);
	const int length = i2d_PUBKEY (key.get (), nullptr);
	assert (length > 0 && length <= 1024);
	std::vector<uint8_t> der (static_cast<size_t> (length));
	auto * cursor = der.data ();
	assert (i2d_PUBKEY (key.get (), &cursor) == length);

	i2p::tools::reseed::detail::Archive zip;
	i2p::data::ReseedBatch expected;
	for (uint8_t marker = 1; marker <= 3; ++marker)
	{
		expected.emplace_back (3500, marker);
		zip.Add (std::string (44, static_cast<char> ('a' + marker)), expected.back ());
	}
	const auto archive = std::move (zip).Finish ();
	std::string body ("I2Psu3");
	body.resize (40, 0);
	body[9] = 7;
	body[11] = 64;
	body[13] = 16;
	body[15] = 7;
	for (unsigned i = 0; i < 8; ++i)
		body[23 - i] = static_cast<char> ((static_cast<uint64_t> (archive.size ()) >> (8 * i)) & 255);
	body[27] = 3;
	body.append ("1700000000");
	body.resize (56, 0);
	body.append ("fixture").append (archive);
	std::array<uint8_t, 64> digest { }, signature { };
	unsigned used = 0;
	assert (EVP_Digest (body.data (), body.size (), digest.data (), &used, EVP_sha512 (), nullptr) == 1);
	std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> sign (EVP_MD_CTX_new (), EVP_MD_CTX_free);
	assert (sign && EVP_DigestSignInit (sign.get (), nullptr, nullptr, nullptr, key.get ()) == 1);
	size_t size = signature.size ();
	assert (EVP_DigestSign (sign.get (), signature.data (), &size, digest.data (), digest.size ()) == 1);
	assert (size == signature.size ());
	assert (!verifier->Extract ("other", der, body, signature, false, { }));
	assert (!verifier->Extract ("fixture", der, body.substr (0, body.size () - 1), signature, false, { }));
	signature.front () ^= 1;
	assert (!verifier->Extract ("fixture", der, body, signature, false, { }));
	signature.front () ^= 1;
	std::stop_source cancelled;
	cancelled.request_stop ();
	assert (!verifier->Extract ("fixture", der, body, signature, false, cancelled.get_token ()));
	// A second successful epoch requires the preceding terminal ACK.
	for (int i = 0; i < 2; ++i) assert (verifier->Extract ("fixture", der, body, signature, false, { }) == expected);
	verifier.reset ();

	// Interrupt an acknowledged partial batch. An early extract
	// must close the worker with no record or count reply.
	using namespace i2p::privsep;
	auto child = SpawnWorker ("reseed-verifier", { });
	assert (child);
	auto & channel = child->ChannelFd ();
	assert (channel.Send ({ MessageType::Ping, 1, { } }));
	auto ready = channel.Receive (5000);
	assert (ready && *ready && (**ready).type == MessageType::Pong);
	PayloadWriter setup;
	setup.WriteU32 (1);
	setup.WriteU32 (static_cast<uint32_t> (body.size () + signature.size ()));
	setup.WriteU8 (0);
	setup.WriteString ("fixture");
	setup.WriteBytes (der);
	assert (channel.Send ({ MessageType::ReseedBegin, 2, setup.Data () }));
	auto ack = channel.Receive (5000);
	assert (ack && *ack && (**ack).requestId == 2);
	PayloadWriter chunk;
	chunk.WriteU32 (1);
	chunk.WriteU32 (0);
	chunk.WriteRaw (body.substr (0, 100));
	assert (channel.Send ({ MessageType::ReseedChunk, 3, chunk.Data () }));
	ack = channel.Receive (5000);
	assert (ack && *ack && (**ack).requestId == 3);
	PayloadWriter finish;
	finish.WriteU32 (1);
	assert (channel.Send ({ MessageType::ReseedExtract, 4, finish.Data () }));
	assert (!channel.Receive (5000));
	child->Stop ();
}
}
#endif

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
#if defined(__OpenBSD__)
	if (::geteuid () == 0) return 77;
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	ExerciseVerifier ();
	char folder[] = "/tmp/openi2pd-private-XXXXXX";
	assert (::mkdtemp (folder));
	i2p::privsep::DataStorageClient storage;
	std::string storageError;
	assert (storage.Start (folder, storageError));
	ExercisePrivateInputs (storage, folder);
	storage.Stop ();
	std::filesystem::remove_all (folder);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return 77;
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	const auto support = i2p::privsep::ProbeLinuxIsolation ();
	if (!support.filesystem || !support.seccompFilter) return 77;
	ExerciseVerifier ();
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
			assert (i2p::fs::AtomicWritePrivate (
				keyPath, std::string_view (reinterpret_cast<const char *> (file.data ()), file.size ())));
			OPENSSL_cleanse (file.data (), file.size ());
		}
		std::shared_ptr<i2p::data::RouterInfoSigner> noSigner;
		assert (i2p::privsep::RouterSignerWorkerPid (noSigner) < 0);
		assert (signer->Load (encryption));
		const long signerPid = i2p::privsep::RouterSignerWorkerPid (signer);
		assert (signerPid > 0);
		assert (!signer->Load (encryption));
		std::array<uint8_t, 64> signature { };
		assert (!encryption.SignVerified (signature, signature));
		using Control = SSU2SignatureInput;
		using Purpose = Control::Purpose;
		const auto & local = encryption.GetPublic ()->GetIdentHash ();
		const std::span<const uint8_t> self (local.data (), local.len);
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::array<uint8_t, 48> test { 1 };
		test[32] = 2;
		htobe32buf (test.data () + 37, static_cast<uint32_t> (now));
		test[41] = 6;
		htobe16buf (test.data () + 42, 12345);
		test[44] = 9;
		test[47] = 1;
		const auto input = Control::Decode (Purpose::AliceTest, test, self, now);
		assert (input && input->Body ().size () == 64);
		assert (!signer->SignSSU2 (*input, signature));
		assert (!Control::Decode (Purpose::CharlieTest, test, self, now));
		assert (!Control::Decode (Purpose::AliceTest, test, self, now + 121));
		assert (!Control::Decode (Purpose::AliceTest, test, std::span (test).first (32), now));
		assert (!Control::Decode (Purpose::AliceTest, std::span (test).first (47), self, now));
		PrivateKeys delegatedKeys;
		auto control = i2p::privsep::MakeRouterSigner (keyPath, true);
		assert (control->Load (delegatedKeys));
		const long controlPid = i2p::privsep::RouterSignerWorkerPid (control);
		assert (controlPid > 0);
		std::array<uint8_t, 42> reject { 1 };
		htobe32buf (reject.data () + 36, static_cast<uint32_t> (now));
		reject[40] = 2;
		// The client-side local identity is deliberately wrong.
		// The worker must check its own pinned identity.
		const auto wrong = Control::Decode (Purpose::BobReject, reject, std::span (reject).first (32), now);
		assert (wrong && !control->SignSSU2 (*wrong, signature));
		assert (control->SignSSU2 (*input, signature));
		assert (encryption.GetPublic ()->Verify (input->Body ().data (), input->Body ().size (), signature.data ()));
		assert (!encryption.GetPublic ()->Verify (test.data (), test.size (), signature.data ()));
		control->Stop ();
		assert (i2p::privsep::RouterSignerWorkerPid (control) < 0);
		errno = 0;
		assert (::waitpid (static_cast<pid_t> (controlPid), nullptr, WNOHANG) == -1 && errno == ECHILD);
		assert (!control->SignSSU2 (*input, signature));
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
		assert (i2p::privsep::RouterSignerWorkerPid (signer) == signerPid);
		assert (!signer->Sign (body, signature));
		// A failed reply retires and reaps the worker immediately under
		// the bounded stop budget, and retains the terminal failed state.
		assert (i2p::privsep::RouterSignerWorkerPid (signer) < 0);
		errno = 0;
		assert (::waitpid (static_cast<pid_t> (signerPid), nullptr, WNOHANG) == -1 && errno == ECHILD);
		body.front () ^= 1;
		assert (!signer->Sign (body, signature));
		signer->Stop ();
		assert (i2p::privsep::RouterSignerWorkerPid (signer) < 0);
		errno = 0;
		assert (::waitpid (static_cast<pid_t> (signerPid), nullptr, WNOHANG) == -1 && errno == ECHILD);
		assert (!ri.CreateBuffer (encryption, signer.get ()));

		// A failed Load after the worker spawned must stop that child and
		// release the object's generation so a later Load can retry. The
		// key file appears only after the first failed attempt.
		const auto retryPath = (root / "retry.keys").string ();
		auto retry = i2p::privsep::MakeRouterSigner (retryPath, true);
		PrivateKeys retryKeys;
		assert (!retry->Load (retryKeys));
		assert (i2p::privsep::RouterSignerWorkerPid (retry) < 0);
		assert (!retryKeys.GetPublic ());
		assert (std::filesystem::copy_file (keyPath, retryPath));
		std::filesystem::permissions (retryPath,
			std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
			std::filesystem::perm_options::replace);
		assert (retry->Load (retryKeys));
		assert (retryKeys.GetPublic ());
		const long retryPid = i2p::privsep::RouterSignerWorkerPid (retry);
		assert (retryPid > 0);
		assert (retry->SignSSU2 (*input, signature));
		assert (encryption.GetPublic ()->Verify (input->Body ().data (), input->Body ().size (), signature.data ()));
		assert (!retry->Load (retryKeys));
		retry->Stop ();
		assert (i2p::privsep::RouterSignerWorkerPid (retry) < 0);
		errno = 0;
		assert (::waitpid (static_cast<pid_t> (retryPid), nullptr, WNOHANG) == -1 && errno == ECHILD);
		assert (!retry->Load (retryKeys));
		assert (std::filesystem::remove (retryPath));

		assert (std::filesystem::remove (keyPath));
		PrivateKeys missing;
		auto unavailable = i2p::privsep::MakeRouterSigner (keyPath);
		assert (!unavailable->Load (missing));
		assert (i2p::privsep::RouterSignerWorkerPid (unavailable) < 0);
		unavailable->Stop ();
	}
	i2p::privsep::RouterStorageClient client;
	std::string error;
	assert (client.Start (root, error));
	const long storagePid = client.WorkerPid ();
	assert (storagePid > 0);
	const std::array<uint8_t, 5> bytes { 1, 0, 2, 0, 3 };
	using File = i2p::data::RouterPersistentFile;
	const auto cleared = [] (std::span<const uint8_t> data)
	{ return std::all_of (data.begin (), data.end (), [] (uint8_t byte) { return !byte; }); };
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
		auto metadata = client.Read (file, { });
		assert (metadata && *metadata == bytes.size ());
		std::array<uint8_t, 5> output { };
		auto full = client.Read (file, output);
		assert (full && *full == bytes.size () && output == bytes);
		std::array<uint8_t, 4> small { 9, 9, 9, 9 };
		assert (!client.Read (file, small));
		assert (cleared (small));
	}
	assert (!client.Write (static_cast<File> (255), bytes));
	assert (!client.Write (File::RouterKeys, { }));
	std::array<uint8_t, 5> output { 9, 9, 9, 9, 9 };
	assert (!client.Read (static_cast<File> (255), output));
	assert (cleared (output));
	// Absence is zero; failures and rejections are nullopt and scrub.
	std::filesystem::remove (root / "ntcp2.keys");
	auto absent = client.Read (File::NTCP2Keys, { });
	assert (absent && *absent == 0);
	output = { 9, 9, 9, 9, 9 };
	auto absentData = client.Read (File::NTCP2Keys, output);
	assert (absentData && *absentData == 0);
	assert (cleared (output));
	assert (client.Write (File::NTCP2Keys, bytes));
	// Empty, oversized, hard-linked, directory and symlink targets fail
	// closed without poisoning the channel.
	std::filesystem::remove (root / "ssu2.keys");
	{
		std::ofstream empty (root / "ssu2.keys", std::ios::binary);
		assert (empty);
	}
	assert (!client.Read (File::SSU2Keys, { }));
	output = { 9, 9, 9, 9, 9 };
	assert (!client.Read (File::SSU2Keys, output));
	assert (cleared (output));
	std::filesystem::remove (root / "ssu2.keys");
	{
		std::ofstream oversized (root / "ssu2.keys", std::ios::binary);
		std::string content (32769, 'x');
		oversized.write (content.data (), content.size ());
		assert (oversized);
	}
	assert (!client.Read (File::SSU2Keys, { }));
	output = { 9, 9, 9, 9, 9 };
	assert (!client.Read (File::SSU2Keys, output));
	assert (cleared (output));
	std::filesystem::remove (root / "ssu2.keys");
	assert (client.Write (File::SSU2Keys, bytes));
	std::filesystem::create_hard_link (root / "router.keys", root / "router-alias");
	assert (!client.Read (File::RouterKeys, { }));
	output = { 9, 9, 9, 9, 9 };
	assert (!client.Read (File::RouterKeys, output));
	assert (cleared (output));
	assert (std::filesystem::remove (root / "router-alias"));
	auto restored = client.Read (File::RouterKeys, { });
	assert (restored && *restored == bytes.size ());
	std::filesystem::remove (root / "router.keys");
	assert (std::filesystem::create_directory (root / "router.keys"));
	assert (!client.Read (File::RouterKeys, { }));
	assert (std::filesystem::remove (root / "router.keys"));
	assert (client.Write (File::RouterKeys, bytes));
	// A worker-level rejection (here an unsafe symlink target) must not
	// poison the channel: the following request uses the same ready
	// worker.
	std::filesystem::remove (root / "router.keys");
	std::filesystem::create_symlink ("/etc/passwd", root / "router.keys");
	assert (!client.Read (File::RouterKeys, { }));
	output = { 9, 9, 9, 9, 9 };
	assert (!client.Read (File::RouterKeys, output));
	assert (cleared (output));
	assert (!client.Write (File::RouterKeys, bytes));
	std::filesystem::remove (root / "router.keys");
	assert (client.Write (File::RouterKeys, bytes));
	client.Stop ();
	assert (client.WorkerPid () < 0);
	output = { 9, 9, 9, 9, 9 };
	assert (!client.Read (File::RouterKeys, output));
	assert (cleared (output));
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
	i2p::data::InstallRouterPersistenceReader (
		[] (File, std::span<uint8_t>) -> std::optional<size_t> { return std::nullopt; });
	assert (!i2p::data::WriteRouterPersistentFile (File::RouterKeys, bytes));
	i2p::data::InstallRouterPersistenceReader ({ });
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
