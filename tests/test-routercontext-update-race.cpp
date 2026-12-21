/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test routercontext update race.
 *
 * Overlaps SetFamily/UpdateTimestamp with property reads and RouterInfo
 * snapshots to exercise RouterContext locking under TSan. A separate
 * signed fixture controls persistence failure and lifecycle drains.
 *
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
#include "PersistentStorage.h"
#include "version.h"
#include <cstdint>
#include <string>
#include <thread>
#include "RouterContext.h"

namespace i2p
{
struct RouterPersistenceTestAccess
{
	using Bytes = std::vector<uint8_t>;

	static Bytes Publish (RouterContext & router, const std::string & tag)
	{
		std::lock_guard lock (router.m_RouterInfoMutex);
		auto & info = router.m_RouterInfo;
		info.SetProperty ("test", tag);
		assert (router.UpdateRouterInfoLocked ());
		auto buffer = info.GetSharedBuffer ();
		assert (buffer && buffer->GetBufferLen ());
		return Bytes (buffer->data (), buffer->data () + buffer->GetBufferLen ());
	}

	static void CheckReads ()
	{
		using File = data::RouterPersistentFile;
		for (unsigned failure : { 1u, 2u, 3u, 4u, 5u, 0u })
		{
			RouterContext router;
			unsigned count = 0;
			data::InstallRouterPersistenceReader ([&] (File file, std::span<uint8_t> bytes) -> std::optional<size_t>
			{
				assert (++count == static_cast<unsigned> (file));
				assert (bytes.empty () == (file != File::RouterKeys));
				if (failure == count) return std::nullopt;
				if (failure == 5 && file == File::RouterInfo) return 32;
				return 0;
			});
			bool failed = false;
			try
			{
				const bool loaded = router.Load ();
				assert (!loaded);
			}
			catch (const std::runtime_error &) { failed = true; }
			data::InstallRouterPersistenceReader ({});
			assert (failed == (failure != 0));
			assert (count == (failure == 5 ? 2u : failure ? failure : 4u));
		}
	}

	static void CheckDrain ()
	{
		using File = data::RouterPersistentFile;
		using namespace std::chrono_literals;
		RouterContext router;
		{
			std::lock_guard lock (router.m_RouterInfoMutex);
			assert (!router.UpdateRouterInfoLocked ());
			assert (!router.m_SavingRouterInfo.valid ());
		}
		router.m_Keys = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		auto & info = router.m_RouterInfo;
		info.SetRouterIdentity (router.m_Keys.GetPublic ());
		info.SetProperty ("netId", "2");
		info.SetProperty ("router.version", I2P_VERSION);
		info.SetProperty ("caps", "L");

		std::promise<void> blocked, release;
		auto ready = blocked.get_future ();
		auto resume = release.get_future ();
		std::vector<Bytes> attempts;
		data::InstallRouterPersistenceWriter ([&] (File file, std::span<const uint8_t> bytes)
		{
			assert (file == File::RouterInfo);
			attempts.emplace_back (bytes.begin (), bytes.end ());
			if (attempts.size () == 1)
			{
				blocked.set_value ();
				assert (resume.wait_for (15s) == std::future_status::ready);
				return false;
			}
			// A drain may not hold the router lock during storage.
			assert (router.GetFamily ().empty ());
			return true;
		});
		const auto first = Publish (router, "first");
		assert (ready.wait_for (10s) == std::future_status::ready);
		const auto latest = Publish (router, "latest");
		assert (latest != first);
		const auto busy = router.GetPersistenceLatency ();
		assert (busy.wait.count == 1 && !busy.run.count);
		release.set_value ();
		assert (router.DrainPersistence ());
		assert (attempts.size () == 2 && attempts.front () == first && attempts.back () == latest);
		assert (router.DrainPersistence () && attempts.size () == 2);
		const auto drained = router.GetPersistenceLatency ();
		assert (drained.wait.count == 2 && drained.run.count == 2);

		// Exception, refusal and explicit recovery all observe the
		// same pending bytes. No rejected write falls back to disk.
		attempts.clear ();
		data::InstallRouterPersistenceWriter ([&] (File file, std::span<const uint8_t> bytes)
		{
			assert (file == File::RouterInfo);
			attempts.emplace_back (bytes.begin (), bytes.end ());
			if (attempts.size () <= 2) throw std::runtime_error ("injected writer failure");
			return attempts.size () == 4;
		});
		const auto pending = Publish (router, "retry");
		assert (!router.DrainPersistence () && attempts.size () == 2);
		assert (!router.DrainPersistence () && attempts.size () == 3);
		assert (router.DrainPersistence () && attempts.size () == 4);
		assert (router.GetPersistenceLatency ().run.count == 6);
		for (const auto & bytes : attempts) assert (bytes == pending);

		const auto rejected = Publish (router, "rollback");
		router.ResetAfterFailedInit ();
		assert (attempts.size () == 5 && attempts.back () == rejected);
		assert (router.DrainPersistence () && attempts.size () == 5);
		data::InstallRouterPersistenceWriter ({});
	}
};
}

int main ()
{
	i2p::RouterPersistenceTestAccess::CheckReads ();
	i2p::RouterPersistenceTestAccess::CheckDrain ();
	i2p::RouterContext router;
	std::atomic<bool> start (false), failed (false);
	constexpr int NUM_ITERATIONS = 256;

	auto waitForStart = [&start] ()
	{
		while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
	};

	std::thread mutator (
		[&] ()
		{
			waitForStart ();
			for (int i = 0; i < NUM_ITERATIONS; i++)
			{
				router.SetFamily ("");
				// If the timestamp advances, UpdateTimestamp() takes the locked
				// RouterInfo rebuild path. 1<<62 stays ahead of any real epoch so
				// every iteration enters it.
				router.UpdateTimestamp (1ULL << 62);
			}
		});
	std::thread reader (
		[&] ()
		{
			waitForStart ();
			for (int i = 0; i < NUM_ITERATIONS; i++)
			{
				if (!router.GetFamily ().empty ()) failed.store (true, std::memory_order_relaxed);
				(void)router.SupportsV4 ();
				(void)router.SupportsV6 ();
				(void)router.SupportsMesh ();
				(void)router.IsUnreachable ();
			}
		});
	std::thread snapshotter (
		[&] ()
		{
			waitForStart ();
			for (int i = 0; i < NUM_ITERATIONS; i++) (void)router.CopyRouterInfoBuffer ();
		});

	start.store (true, std::memory_order_release);
	mutator.join ();
	reader.join ();
	snapshotter.join ();

	return failed.load (std::memory_order_relaxed) ? 1 : 0;
}
