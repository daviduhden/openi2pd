/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test routercontext static keys.
 *
 * Spawns 16 threads racing NTCP2/SSU2 static-key access, requiring
 * call-once initialization to yield one key object with stable public
 * bytes and no regeneration on later reads. The data directory stays
 * exclusively locked until the router has been destroyed.
 *
 */

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <span>
#include <stop_token>
#include <stdexcept>
#include <thread>
#include <vector>
#include <openssl/crypto.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "Crypto.h"
#include "FS.h"
#include "Identity.h"
#include "Modern.h"
#include "PersistentStorage.h"
#include "RouterContext.h"
#include "SecureBytes.h"
#include "TemporaryDirectory.h"

static bool CheckFile (const std::filesystem::path & path, std::uintmax_t expectedSize)
{
	if (!std::filesystem::is_regular_file (std::filesystem::symlink_status (path))
		|| std::filesystem::hard_link_count (path) != 1 || std::filesystem::file_size (path) != expectedSize)
		return false;
#ifdef _WIN32
	// The zero-length lock inherits the private directory's ACL. Each key
	// gets its own protected user/SYSTEM DACL at creation.
	if (!expectedSize) return true;
	const auto handle = CreateFileW (path.c_str (), READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return false;
	auto close = i2p::modern::ScopeExit ([handle] { CloseHandle (handle); });
	return i2p::fs::IsPrivateLeaseInput (handle);
#else
	struct stat info { };
	return !::lstat (path.c_str (), &info) && info.st_uid == ::geteuid () && (info.st_mode & 0777) == 0600;
#endif
}

static void CheckHandshake (const i2p::crypto::X25519Keys & local, i2p::crypto::X25519Keys & peer)
{
	uint8_t expected[32] {}, received[32] {};
	const i2p::ScopedByteCleanse clearExpected (expected);
	const i2p::ScopedByteCleanse clearReceived (received);
	if (!peer.Agree (local.GetPublicKey (), expected)
		|| !local.AgreeWithFreshContext (peer.GetPublicKey (), received)
		|| CRYPTO_memcmp (expected, received, sizeof (received)) != 0)
		throw std::runtime_error ("transport agreement failed for concurrent synthetic peers");
}

namespace i2p
{
struct RouterPersistenceTestAccess
{
	// Stop the synthetic load at RouterInfo. This exercises the
	// retry boundary without starting a service or publishing a route.
	static bool CheckReload (const RouterContext & source)
	{
		using File = data::RouterPersistentFile;
		if (!source.m_NTCP2Keys || !source.m_SSU2Keys) return false;
		const auto identity = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		if (!identity.GetPublic ()) return false;
		RouterContext loaded;
		auto interrupted = [&] (File stop)
		{
			File last = File::RouterKeys;
			data::InstallRouterPersistenceReader (
				[&] (File file, std::span<uint8_t> bytes) -> std::optional<std::size_t>
				{
					last = file;
					if (file == File::RouterKeys) return identity.ToBuffer (bytes.data (), bytes.size ());
					if (file == File::RouterInfo) return std::nullopt;
					if (file == File::NTCP2Keys && bytes.size () == sizeof (RouterContext::NTCP2PrivateKeys))
						std::memcpy (bytes.data (), source.m_NTCP2Keys.get (), bytes.size ());
					else if (file == File::SSU2Keys && bytes.size () == sizeof (RouterContext::SSU2PrivateKeys))
						std::memcpy (bytes.data (), source.m_SSU2Keys.get (), bytes.size ());
					else
						return std::nullopt;
					// Change only the IV or introduction key. The pair
					// remains valid but the stored record has changed.
					if (file == stop) bytes.back () ^= 1;
					return bytes.size ();
				});
			auto detach = modern::ScopeExit ([] { data::InstallRouterPersistenceReader ({ }); });
			try
			{
				(void)loaded.Load ();
			}
			catch (const std::runtime_error &)
			{
				return last == stop;
			}
			return false;
		};
		if (!interrupted (File::RouterInfo)) return false;
		const auto * ntcp2 = loaded.m_NTCP2StaticKeys.get ();
		const auto * ssu2 = loaded.m_SSU2StaticKeys.get ();
		if (!ntcp2 || !ssu2 || &loaded.GetNTCP2StaticKeys () != ntcp2 || &loaded.GetSSU2StaticKeys () != ssu2)
			return false;
		if (std::memcmp (ntcp2->GetPublicKey (), source.GetNTCP2StaticPublicKey (), 32)
			|| std::memcmp (ssu2->GetPublicKey (), source.GetSSU2StaticPublicKey (), 32))
			return false;
		crypto::X25519Keys peer;
		if (!peer.GenerateKeys ()) return false;
		for (auto stop : { File::NTCP2Keys, File::SSU2Keys, File::RouterInfo })
		{
			if (!interrupted (stop) || &loaded.GetNTCP2StaticKeys () != ntcp2 || &loaded.GetSSU2StaticKeys () != ssu2)
				return false;
			CheckHandshake (*ntcp2, peer);
			CheckHandshake (*ssu2, peer);
		}
		return true;
	}
};
}

static int TestStaticKeys ()
{
	i2p::RouterContext router;

	constexpr std::size_t NUM_THREADS = 16;
	std::atomic<bool> start { false };
	std::vector<const i2p::crypto::X25519Keys *> ntcp2 (NUM_THREADS, nullptr);
	std::vector<const i2p::crypto::X25519Keys *> ssu2 (NUM_THREADS, nullptr);
	std::array<std::exception_ptr, NUM_THREADS> failures { };
	std::vector<std::jthread> threads;
	threads.reserve (NUM_THREADS);

	for (std::size_t i = 0; i < NUM_THREADS; i++)
	{
		threads.emplace_back (
			[&, i] (std::stop_token stop)
			{
				while (!start.load (std::memory_order_acquire))
				{
					if (stop.stop_requested ()) return; // A later thread failed to start.
					std::this_thread::yield ();
				}
				try
				{
					ntcp2[i] = &router.GetNTCP2StaticKeys ();
					ssu2[i] = &router.GetSSU2StaticKeys ();
					i2p::crypto::X25519Keys peer;
					if (!peer.GenerateKeys ()) throw std::runtime_error ("synthetic peer creation failed");
					for (int round = 0; round < 4; ++round)
					{
						CheckHandshake (*ntcp2[i], peer);
						CheckHandshake (*ssu2[i], peer);
					}
				}
				catch (...)
				{
					failures[i] = std::current_exception ();
				}
			});
	}

	start.store (true, std::memory_order_release);
	for (auto & thread : threads) thread.join ();
	for (const auto & failure : failures)
		if (failure) std::rethrow_exception (failure);

	for (std::size_t i = 1; i < NUM_THREADS; i++)
	{
		if (ntcp2[i] != ntcp2[0] || ssu2[i] != ssu2[0])
		{
			std::cerr << "static key object was reset concurrently" << std::endl;
			return 1;
		}
	}

	auto checkPublicKey = [] (const uint8_t * key) -> bool
	{
		if (!key) return false;
		for (int i = 0; i < 32; i++)
			if (key[i] != 0) return true;
		return false;
	};

	if (!checkPublicKey (router.GetNTCP2StaticKeys ().GetPublicKey ())
		|| !checkPublicKey (router.GetSSU2StaticKeys ().GetPublicKey ()))
	{
		std::cerr << "static keys are empty" << std::endl;
		return 1;
	}

	// Repeated access must not regenerate the keys.
	auto * ntcp2Key = &router.GetNTCP2StaticKeys ();
	auto * ssu2Key = &router.GetSSU2StaticKeys ();
	if (ntcp2Key != ntcp2[0] || ssu2Key != ssu2[0])
	{
		std::cerr << "Get*StaticKeys() replaced an existing object" << std::endl;
		return 1;
	}
	if (!i2p::RouterPersistenceTestAccess::CheckReload (router))
	{
		std::cerr << "invalid transport key ownership after interrupted startup\n";
		return 1;
	}

	return 0;
}

int main () try
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	if (std::filesystem::path (i2p::fs::GetDataDir ()) != root) return 1;
	const auto lock = root / "i2pd.lock";
#ifndef _WIN32
	// A lock attempt must leave a dangling link and its missing target intact.
	std::filesystem::create_symlink ("missing.lock", lock);
	{
		i2p::fs::DataDirectoryLock redirected;
		if (redirected.Acquire ()) return 1;
	}
	if (!std::filesystem::is_symlink (lock) || std::filesystem::exists (root / "missing.lock")
		|| !std::filesystem::remove (lock))
		return 1;
#endif
	{
		i2p::fs::DataDirectoryLock owner;
		if (!owner.Acquire () || owner.Acquire ())
		{
			std::cerr << "expected one successful lock acquisition per owner\n";
			return 1;
		}
		i2p::fs::DataDirectoryLock contender;
		if (contender.Acquire ())
		{
			std::cerr << "concurrent data directory lock accepted\n";
			return 1;
		}
		if (!i2p::fs::Init () || TestStaticKeys ()) return 1;
		// Each key file contains the public and private keys plus the IV or introduction key.
		if (!CheckFile (root / i2p::NTCP2_KEYS, 32 + 32 + 16) || !CheckFile (root / i2p::SSU2_KEYS, 32 + 32 + 32))
		{
			std::cerr << "unexpected static key file type, size or permissions\n";
			return 1;
		}
	}
	// A successor may reacquire the existing lock only after its second name is removed.
	if (!CheckFile (lock, 0)) return 1;
	const auto alias = root / "alias.lock";
	std::filesystem::create_hard_link (lock, alias);
	{
		i2p::fs::DataDirectoryLock linked;
		if (linked.Acquire ()) return 1;
	}
	if (!std::filesystem::equivalent (lock, alias) || !std::filesystem::remove (alias) || !CheckFile (lock, 0))
		return 1;
	i2p::fs::DataDirectoryLock successor;
	return successor.Acquire () ? 0 : 1;
}
catch (const std::exception & error)
{
	std::cerr << error.what () << '\n';
	return 1;
}
