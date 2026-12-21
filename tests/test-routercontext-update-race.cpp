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
#include <array>
#include <algorithm>
#include "Timestamp.h"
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

	static void CheckControlSignature ()
	{
		RouterContext router;
		router.m_Keys = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		using Input = data::SSU2SignatureInput;
		using Purpose = Input::Purpose;
		const auto & local = router.GetIdentHash ();
		const std::span<const uint8_t> self (local.data (), local.len);
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::array<uint8_t, 42> reply {};
		std::copy (self.begin (), self.end (), reply.begin ());
		htobe32buf (reply.data () + 36, static_cast<uint32_t> (now));
		reply[40] = 2;
		const auto input = Input::Decode (Purpose::BobReject, reply, self, now);
		std::array<uint8_t, 64> signature {};
		assert (input && router.SignSSU2 (*input, signature));
		assert (router.GetIdentity ()->Verify (input->Body ().data (), input->Body ().size (), signature.data ()));
		signature.front () ^= 1;
		assert (!router.GetIdentity ()->Verify (input->Body ().data (), input->Body ().size (), signature.data ()));
		assert (router.SignSSU2 (*input, signature));
		assert (!router.SignSSU2 (*input, std::span (signature).first (63)));
		struct Broken final : data::RouterInfoSigner
		{
			bool Load (data::PrivateKeys &) override { return false; }
			bool Sign (std::span<const uint8_t>, std::span<uint8_t>) noexcept override { return false; }
			bool AllowsSSU2 () const noexcept override { return true; }
			bool SignSSU2 (const Input &, std::span<uint8_t> out) noexcept override
			{
				std::fill (out.begin (), out.end (), 7);
				return success;
			}
			void Stop () noexcept override {}
			bool success = true;
		};
		auto broken = std::make_shared<Broken> ();
		router.m_RouterSigner = broken;
		// Even a context with working local keys cannot fall back.
		assert (!router.SignSSU2 (*input, signature));
		assert (std::all_of (signature.begin (), signature.end (), [] (uint8_t v) { return !v; }));
		broken->success = false;
		assert (!router.SignSSU2 (*input, signature));
		assert (router.GetSignerRejections () == 2);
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

	static void CheckForcedFirewalled ()
	{
		data::InstallRouterPersistenceWriter (
			[] (data::RouterPersistentFile, std::span<const uint8_t>) { return true; });
		const auto prepare = [] (RouterContext & router)
		{
			router.m_Keys = data::PrivateKeys::CreateRandomKeys (
				data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
			auto & info = router.m_RouterInfo;
			info.SetRouterIdentity (router.m_Keys.GetPublic ());
			info.SetProperty ("netId", std::to_string (router.GetNetID ()));
			info.SetProperty ("router.version", I2P_VERSION);
			info.SetProperty ("caps", "L");
			const uint8_t staticKey[32] = { 0x11 };
			const uint8_t introKey[32] = { 0x22 };
			info.AddSSU2Address (
				staticKey, introKey, boost::asio::ip::make_address ("8.8.4.4"), 12345);
			info.AddSSU2Address (
				staticKey, introKey, boost::asio::ip::make_address ("2606:4700:4700::1111"), 12345);
			info.UpdateSupportedTransports ();
			std::lock_guard lock (router.m_RouterInfoMutex);
			assert (router.UpdateRouterInfoLocked ());
			assert (info.IsPublished (true));
			assert (info.IsPublished (false));
		};

		// Forced IPv4 firewalled at startup: IPv4 status and publication
		// change, IPv6 status and publication stay untouched.
		{
			RouterContext router;
			prepare (router);
			router.SetForcedFirewalled (true, false);
			assert (router.IsForcedFirewalled (true));
			assert (!router.IsForcedFirewalled (false));
			assert (router.GetStatus () == eRouterStatusFirewalled);
			assert (router.GetStatusV6 () == eRouterStatusUnknown);
			auto & info = router.GetRouterInfo ();
			auto v4 = info.GetSSU2V4Address ();
			auto v6 = info.GetSSU2V6Address ();
			assert (v4 && !v4->published);
			assert (v6 && v6->published);
			assert (!info.IsPublished (true));
			assert (info.IsPublished (false));
			assert (!(info.GetCaps () & data::RouterInfo::eUnreachable));

			// A successful peer test may not restore OK or republish IPv4.
			router.SetStatus (eRouterStatusOK);
			router.SetStatus (eRouterStatusUnknown);
			assert (router.GetStatus () == eRouterStatusFirewalled);
			assert (!info.GetSSU2V4Address ()->published);
			router.SetStatusV6 (eRouterStatusOK);
			assert (router.GetStatusV6 () == eRouterStatusOK);
			assert (router.GetStatus () == eRouterStatusFirewalled);
			assert (!info.GetSSU2V4Address ()->published);
			assert (info.GetSSU2V6Address ()->published);
			assert (info.GetCaps () & data::RouterInfo::eReachable);
			assert (!(info.GetCaps () & data::RouterInfo::eUnreachable));
			const auto snapshot = router.GetRouterInfoSnapshot ();
			assert (snapshot);
			assert (!snapshot->IsPublished (true));
			assert (snapshot->IsPublished (false));
			assert (router.DrainPersistence ());
		}

		// Forced IPv6 only mirrors the same isolation in the other direction.
		{
			RouterContext router;
			prepare (router);
			router.SetForcedFirewalled (false, true);
			assert (router.GetStatus () == eRouterStatusUnknown);
			assert (router.GetStatusV6 () == eRouterStatusFirewalled);
			auto & info = router.GetRouterInfo ();
			assert (info.GetSSU2V4Address ()->published);
			assert (!info.GetSSU2V6Address ()->published);
			assert (info.IsPublished (true));
			assert (!info.IsPublished (false));
			router.SetStatus (eRouterStatusOK);
			assert (router.GetStatus () == eRouterStatusOK);
			assert (router.GetStatusV6 () == eRouterStatusFirewalled);
			assert (!info.GetSSU2V6Address ()->published);
			assert (info.GetCaps () & data::RouterInfo::eReachable);
			assert (router.DrainPersistence ());
		}

		// Both families forced: the router-wide unreachable flag and
		// unpublished state remain even after successful test attempts.
		{
			RouterContext router;
			prepare (router);
			router.SetForcedFirewalled (true, true);
			assert (router.GetStatus () == eRouterStatusFirewalled);
			assert (router.GetStatusV6 () == eRouterStatusFirewalled);
			auto & info = router.GetRouterInfo ();
			assert (!info.GetSSU2V4Address ()->published);
			assert (!info.GetSSU2V6Address ()->published);
			assert (info.GetCaps () & data::RouterInfo::eUnreachable);
			assert (!info.IsPublished (true));
			assert (!info.IsPublished (false));
			router.SetStatus (eRouterStatusOK);
			router.SetStatusV6 (eRouterStatusOK);
			assert (router.GetStatus () == eRouterStatusFirewalled);
			assert (router.GetStatusV6 () == eRouterStatusFirewalled);
			assert (info.GetCaps () & data::RouterInfo::eUnreachable);
			assert (router.DrainPersistence ());
		}

		// Option off/disabled behavior leaves status and publication normal.
		{
			RouterContext router;
			prepare (router);
			router.SetForcedFirewalled (false, false);
			assert (router.GetStatus () == eRouterStatusUnknown);
			assert (router.GetStatusV6 () == eRouterStatusUnknown);
			router.SetStatus (eRouterStatusOK);
			router.SetStatusV6 (eRouterStatusOK);
			assert (router.GetStatus () == eRouterStatusOK);
			assert (router.GetStatusV6 () == eRouterStatusOK);
			auto & info = router.GetRouterInfo ();
			assert (info.GetSSU2V4Address ()->published);
			assert (info.GetSSU2V6Address ()->published);
			assert (info.GetCaps () & data::RouterInfo::eReachable);
			assert (!(info.GetCaps () & data::RouterInfo::eUnreachable));
			const auto snapshot = router.GetRouterInfoSnapshot ();
			assert (snapshot && snapshot->IsPublished (true) && snapshot->IsPublished (false));
			assert (router.DrainPersistence ());
		}

		// Hidden mode and Proxy/Stan statuses preserve their publication
		// and are not overwritten by the forced override.
		{
			RouterContext router;
			prepare (router);
			router.SetHidden (true);
			router.SetForcedFirewalled (true, true);
			assert (router.GetStatus () == eRouterStatusUnknown);
			assert (router.GetStatusV6 () == eRouterStatusUnknown);
			assert (router.GetRouterInfo ().GetSSU2V4Address ()->published);
			assert (router.GetRouterInfo ().GetSSU2V6Address ()->published);
			assert (router.DrainPersistence ());
		}
		{
			RouterContext router;
			prepare (router);
			router.SetStatus (eRouterStatusProxy);
			router.SetStatusV6 (eRouterStatusProxy);
			router.SetForcedFirewalled (true, true);
			assert (router.GetStatus () == eRouterStatusProxy);
			assert (router.GetStatusV6 () == eRouterStatusProxy);
			router.SetStatus (eRouterStatusOK);
			router.SetStatusV6 (eRouterStatusOK);
			assert (router.GetStatus () == eRouterStatusProxy);
			assert (router.GetStatusV6 () == eRouterStatusProxy);
			assert (router.GetRouterInfo ().GetSSU2V4Address ()->published);
			assert (router.GetRouterInfo ().GetSSU2V6Address ()->published);
			assert (router.DrainPersistence ());
		}
		data::InstallRouterPersistenceWriter ({});
	}
};
}

int main ()
{
	i2p::RouterPersistenceTestAccess::CheckControlSignature ();
	i2p::RouterPersistenceTestAccess::CheckReads ();
	i2p::RouterPersistenceTestAccess::CheckDrain ();
	i2p::RouterPersistenceTestAccess::CheckForcedFirewalled ();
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
