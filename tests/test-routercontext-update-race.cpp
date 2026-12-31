/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test routercontext update race.
 *
 * Overlaps SetFamily/UpdateTimestamp with property reads and RouterInfo
 * snapshots to exercise RouterContext locking under TSan. Retained
 * address snapshots and concurrent address mutators are checked for
 * copy-on-write publication. A separate signed fixture controls
 * persistence failure and lifecycle drains.
 *
 */

#include <atomic>
#include <array>
#include <algorithm>
#include "Timestamp.h"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>
#include "Config.h"
#include "Modern.h"
#include "PersistentStorage.h"
#include "SecureBytes.h"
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
		std::array<uint8_t, 42> reply { };
		std::copy (self.begin (), self.end (), reply.begin ());
		htobe32buf (reply.data () + 36, static_cast<uint32_t> (now));
		reply[40] = 2;
		const auto input = Input::Decode (Purpose::BobReject, reply, self, now);
		std::array<uint8_t, 64> signature { };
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
			void Stop () noexcept override { }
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
			data::InstallRouterPersistenceReader (
				[&] (File file, std::span<uint8_t> bytes) -> std::optional<size_t>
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
			catch (const std::runtime_error &)
			{
				failed = true;
			}
			data::InstallRouterPersistenceReader ({ });
			assert (failed == (failure != 0));
			assert (count == (failure == 5 ? 2u : failure ? failure : 4u));
		}
	}

	static void CheckDelegatedStorageGuard ()
	{
		using File = data::RouterPersistentFile;
		InitDefaultConfig ();
		data::InstallRouterPersistenceReader ({ });
		const auto expectFailure = [&] (const char * option)
		{
			assert (i2p::config::SetOption (option, true));
			RouterContext guarded;
			bool failed = false;
			try
			{
				(void)guarded.Load ();
			}
			catch (const std::runtime_error &)
			{
				failed = true;
			}
			assert (failed);
			assert (i2p::config::SetOption (option, false));
		};
		expectFailure ("privsep.routerstorage");
		expectFailure ("privsep.routersigner");
		// An installed reader satisfies the delegation gate; the empty
		// answer is accepted as absence, not replaced by a direct read.
		data::InstallRouterPersistenceReader (
			[] (File file, std::span<uint8_t> bytes) -> std::optional<size_t>
			{
				assert (bytes.empty () == (file != File::RouterKeys));
				return 0;
			});
		assert (i2p::config::SetOption ("privsep.routerstorage", true));
		{
			RouterContext delegated;
			assert (!delegated.Load ());
		}
		assert (i2p::config::SetOption ("privsep.routerstorage", false));
		data::InstallRouterPersistenceReader ({ });
	}

	static void CheckFixedKeyWrites ()
	{
		using File = data::RouterPersistentFile;
		const auto mark = [] (const char * phase)
		{
			std::fprintf (stderr, "test-routercontext-update-race: fixed key %s\n", phase);
			std::fflush (stderr);
		};
		mark ("pending");
		// Only the retry owns a retained copy. Observe its full
		// capacity after erasure, without keeping any private bytes.
		static const uint8_t * retained = nullptr;
		static size_t capacity = 0;
		SecureBytes::SetWipeObserverForTest (
			[] (const uint8_t * storage, size_t length) noexcept
			{
				if (storage != retained) return;
				assert (length == capacity);
				for (size_t i = 0; i < length; ++i) assert (!storage[i]);
				retained = nullptr;
			});
		auto clearObserver = modern::ScopeExit ([] { SecureBytes::SetWipeObserverForTest (nullptr); });
		File expected = File::NTCP2Keys;
		unsigned attempts = 0;
		bool accept = false, throwOnReplacement = false;
		std::array<uint8_t, 32> publicKey { };
		data::InstallRouterPersistenceWriter (
			[&] (File file, std::span<const uint8_t> bytes)
			{
				assert (file == expected);
				const auto recordSize = file == File::NTCP2Keys ? sizeof (RouterContext::NTCP2PrivateKeys)
					: sizeof (RouterContext::SSU2PrivateKeys);
				assert (bytes.size () == recordSize);
				if (++attempts == 2)
				{
					assert (!std::memcmp (publicKey.data (), bytes.data (), publicKey.size ()));
					retained = bytes.data ();
					capacity = bytes.size ();
				}
				if (attempts == 3 && throwOnReplacement)
				{
					assert (!retained);
					throw std::runtime_error ("synthetic key writer lost the acknowledgment");
				}
				if (attempts == 3 && retained) assert (retained == bytes.data ());
				std::memcpy (publicKey.data (), bytes.data (), publicKey.size ());
				return accept;
			});
		auto clearWriter = modern::ScopeExit ([] { data::InstallRouterPersistenceWriter ({ }); });
		RouterContext router;
		auto refused = [&] (File file)
		{
			try
			{
				if (file == File::NTCP2Keys)
					(void)router.GetNTCP2StaticKeys ();
				else
					(void)router.GetSSU2StaticKeys ();
			}
			catch (const std::runtime_error &)
			{
				return true;
			}
			return false;
		};
		assert (refused (File::NTCP2Keys) && attempts == 2 && retained);
		assert (!router.m_NTCP2Keys && !router.m_NTCP2StaticKeys);
		// A second file cannot take the slot while the first is pending.
		mark ("slot");
		assert (refused (File::SSU2Keys) && attempts == 2 && retained);
		assert (!router.m_SSU2Keys && !router.m_SSU2StaticKeys);
		accept = true;
		mark ("install");
		const auto & installed = router.GetNTCP2StaticKeys ();
		assert (!retained && attempts == 3 && installed.HasPrivateKey ());
		assert (!std::memcmp (installed.GetPublicKey (), publicKey.data (), publicKey.size ()));
		assert (router.DrainPersistence () && attempts == 3);

		// Rollback wipes an unacknowledged write without sending it.
		mark ("rollback");
		expected = File::SSU2Keys;
		attempts = 0;
		accept = false;
		assert (refused (expected) && attempts == 2 && retained);
		router.ResetAfterFailedInit ();
		assert (!retained && router.DrainPersistence () && attempts == 2);

		// If a replacement throws after submission, never replay the old key.
		mark ("replacement");
		attempts = 0;
		throwOnReplacement = true;
		assert (refused (expected) && attempts == 2 && retained);
		assert (refused (expected) && attempts == 3 && !retained);
		assert (!router.m_SSU2Keys && !router.m_SSU2StaticKeys);
		assert (router.DrainPersistence () && attempts == 3);
		throwOnReplacement = false;

		// A successful explicit drain retires exactly one copy.
		mark ("drain");
		attempts = 0;
		assert (refused (expected) && attempts == 2 && retained);
		accept = true;
		assert (router.DrainPersistence () && attempts == 3 && !retained);
		assert (router.DrainPersistence () && attempts == 3);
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
		data::InstallRouterPersistenceWriter (
			[&] (File file, std::span<const uint8_t> bytes)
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
		data::InstallRouterPersistenceWriter (
			[&] (File file, std::span<const uint8_t> bytes)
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
		data::InstallRouterPersistenceWriter ({ });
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
			info.AddSSU2Address (staticKey, introKey, boost::asio::ip::make_address ("8.8.4.4"), 12345);
			info.AddSSU2Address (staticKey, introKey, boost::asio::ip::make_address ("2606:4700:4700::1111"), 12345);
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

		// A positive reachability event must not restore a proxied
		// transport's old direct addresses, even before status is Proxy.
		{
			RouterContext router;
			prepare (router);
			router.SetUnreachable (true, true);
			assert (config::SetOption ("ssu2.proxy", std::string ("socks://127.0.0.1:1080")));
			router.SetReachable (true, true);
			auto & info = router.GetRouterInfo ();
			assert (!info.GetSSU2V4Address ()->published);
			assert (!info.GetSSU2V6Address ()->published);
			assert (config::SetOption ("ssu2.proxy", std::string ()));
			router.SetReachable (true, true);
			assert (info.GetSSU2V4Address ()->published);
			assert (info.GetSSU2V6Address ()->published);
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
		data::InstallRouterPersistenceWriter ({ });
	}

	using Fingerprint = std::array<uint64_t, static_cast<size_t> (data::RouterInfo::eNumTransports)>;

	static Fingerprint HashAddresses (const data::RouterInfo::Addresses & addresses)
	{
		Fingerprint result { };
		for (size_t i = 0; i < result.size (); ++i)
		{
			uint64_t hash = 1469598103934665603ULL;
			auto mix = [&hash] (uint64_t value)
			{
				hash ^= value;
				hash *= 1099511628211ULL;
			};
			const auto & address = addresses[i];
			if (!address)
			{
				mix (0x9e3779b97f4a7c15ULL);
				result[i] = hash;
				continue;
			}
			mix (static_cast<uint64_t> (address->transportStyle));
			mix (address->host.is_v4 () ? 4u : address->host.is_v6 () ? 6u : 0u);
			mix (address->host.is_unspecified () ? 1u : 0u);
			if (address->host.is_v4 ())
				mix (address->host.to_v4 ().to_uint ());
			else if (address->host.is_v6 ())
			{
				const auto bytes = address->host.to_v6 ().to_bytes ();
				for (size_t b = 0; b < bytes.size (); ++b) mix (bytes[b]);
			}
			for (size_t b = 0; b < 32; ++b) mix (address->s.data ()[b]);
			for (size_t b = 0; b < 32; ++b) mix (address->i.data ()[b]);
			mix (static_cast<uint64_t> (address->v));
			mix (static_cast<uint64_t> (address->pqVersions));
			mix (static_cast<uint64_t> (address->port));
			mix (address->date);
			mix (static_cast<uint64_t> (address->caps));
			mix (address->published ? 1u : 0u);
			if (address->ssu)
			{
				mix (static_cast<uint64_t> (address->ssu->mtu));
				const auto introducers = address->ssu->GetIntroducers ();
				mix (static_cast<uint64_t> (introducers.size ()));
				for (const auto & introducer : introducers)
				{
					mix (static_cast<uint64_t> (introducer.iTag));
					mix (static_cast<uint64_t> (introducer.iExp));
					for (size_t b = 0; b < 32; ++b) mix (introducer.iH.data ()[b]);
				}
			}
			else
				mix (0xfeedfaceULL);
			result[i] = hash;
		}
		return result;
	}

	static void PrepareRouter (RouterContext & router)
	{
		router.m_Keys = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		assert (router.m_Keys.GetPublic ());
		assert (router.GetNTCP2StaticPublicKey () == nullptr);
		(void)router.GetNTCP2StaticKeys ();
		(void)router.GetSSU2StaticKeys ();
		auto & info = router.m_RouterInfo;
		info.SetRouterIdentity (router.m_Keys.GetPublic ());
		info.SetProperty ("netId", std::to_string (router.GetNetID ()));
		info.SetProperty ("router.version", I2P_VERSION);
		info.UpdateCaps (data::RouterInfo::eReachable);
		const uint8_t ntcp2Static[32] = { 0x11 };
		const uint8_t ntcp2Iv[16] = { 0x22 };
		const uint8_t ssu2Static[32] = { 0x33 };
		const uint8_t ssu2Intro[32] = { 0x44 };
		info.AddNTCP2Address (ntcp2Static, ntcp2Iv, boost::asio::ip::make_address ("8.8.4.4"), 12345);
		info.AddNTCP2Address (ntcp2Static, ntcp2Iv, boost::asio::ip::make_address ("2606:4700:4700::1111"), 12345);
		info.AddSSU2Address (ssu2Static, ssu2Intro, boost::asio::ip::make_address ("8.8.4.4"), 12345);
		info.AddSSU2Address (ssu2Static, ssu2Intro, boost::asio::ip::make_address ("2606:4700:4700::1111"), 12345);
		data::RouterInfo::Introducer introducer;
		introducer.iTag = 7;
		introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600);
		introducer.iH.Fill (0x55);
		assert (info.AddSSU2Introducer (introducer, true));
		introducer.iTag = 8;
		introducer.iH.Fill (0x66);
		assert (info.AddSSU2Introducer (introducer, false));
		std::lock_guard lock (router.m_RouterInfoMutex);
		assert (router.UpdateRouterInfoLocked ());
	}

	static void UpdateTransportKeys (RouterContext & router)
	{
		router.UpdateNTCP2Keys ();
		router.UpdateSSU2Keys ();
	}

	static void InitDefaultConfig ()
	{
		i2p::config::Init ();
		char program[] = "test-routercontext-update-race";
		char * argv[] = { program, nullptr };
		i2p::config::ParseCmdline (1, argv);
		i2p::config::Finalize ();
	}

	static void CheckAddressSnapshotIsolation ()
	{
		InitDefaultConfig ();
		data::InstallRouterPersistenceWriter (
			[] (data::RouterPersistentFile, std::span<const uint8_t>) { return true; });
		{
			RouterContext router;
			PrepareRouter (router);
			auto & info = router.GetRouterInfo ();
			const auto initialV4 = boost::asio::ip::make_address ("8.8.4.4");
			const auto updatedV4 = boost::asio::ip::make_address ("9.9.9.9");
			const auto initialV6 = boost::asio::ip::make_address ("2606:4700:4700::1111");
			const auto updatedV6 = boost::asio::ip::make_address ("2001:4860:4860::8888");
			const auto laterV6 = boost::asio::ip::make_address ("2001:4860:4860::8844");
			const auto original = info.GetAddresses ();
			assert (original);
			const auto originalHash = HashAddresses (*original);
			const auto verifyRetained
				= [&] (const data::RouterInfo::AddressesPtr & snapshot, const Fingerprint & snapshotHash)
			{
				assert (HashAddresses (*original) == originalHash);
				assert (snapshot && HashAddresses (*snapshot) == snapshotHash);
			};

			{
				auto previous = info.GetAddresses ();
				assert (previous);
				const auto previousHash = HashAddresses (*previous);
				router.UpdatePort (23456);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				for (const auto & address : *current)
					if (address) assert (address->port == 23456);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->port == 12345);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.UpdateAddress (updatedV4);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				assert ((*current)[data::RouterInfo::eNTCP2V4Idx]->host == updatedV4);
				assert ((*current)[data::RouterInfo::eSSU2V4Idx]->host == updatedV4);
				assert ((*current)[data::RouterInfo::eNTCP2V6Idx]->host == initialV6);
				assert ((*current)[data::RouterInfo::eSSU2V6Idx]->host == initialV6);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->host == initialV4);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.UpdateAddress (updatedV6);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				assert ((*current)[data::RouterInfo::eNTCP2V6Idx]->host == updatedV6);
				assert ((*current)[data::RouterInfo::eSSU2V6Idx]->host == updatedV6);
				assert ((*current)[data::RouterInfo::eNTCP2V4Idx]->host == updatedV4);
				assert ((*previous)[data::RouterInfo::eSSU2V6Idx]->host == initialV6);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetMTU (1400, true);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				assert ((*current)[data::RouterInfo::eSSU2V4Idx]->ssu->mtu == 1400);
				assert ((*current)[data::RouterInfo::eSSU2V6Idx]->ssu->mtu == 0);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->ssu->mtu == 0);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetMTU (1380, false);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				assert ((*current)[data::RouterInfo::eSSU2V4Idx]->ssu->mtu == 1400);
				assert ((*current)[data::RouterInfo::eSSU2V6Idx]->ssu->mtu == 1380);
				assert ((*previous)[data::RouterInfo::eSSU2V6Idx]->ssu->mtu == 0);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				const auto * const ntcpPublic = router.GetNTCP2StaticPublicKey ();
				const auto * const ntcpIv = router.GetNTCP2IV ();
				const auto * const ssuPublic = router.GetSSU2StaticPublicKey ();
				const auto * const ssuIntro = router.GetSSU2IntroKey ();
				assert (ntcpPublic && ntcpIv && ssuPublic && ssuIntro);
				UpdateTransportKeys (router);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ntcp4 = (*current)[data::RouterInfo::eNTCP2V4Idx];
				const auto ntcp6 = (*current)[data::RouterInfo::eNTCP2V6Idx];
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ntcp4 && ntcp6 && ssu4 && ssu6);
				assert (std::memcmp (ntcp4->s.data (), ntcpPublic, 32) == 0);
				assert (std::memcmp (ntcp6->s.data (), ntcpPublic, 32) == 0);
				assert (std::memcmp (ntcp4->i.data (), ntcpIv, 16) == 0);
				assert (std::memcmp (ntcp6->i.data (), ntcpIv, 16) == 0);
				assert (std::memcmp (ssu4->s.data (), ssuPublic, 32) == 0);
				assert (std::memcmp (ssu6->s.data (), ssuPublic, 32) == 0);
				assert (std::memcmp (ssu4->i.data (), ssuIntro, 32) == 0);
				assert (std::memcmp (ssu6->i.data (), ssuIntro, 32) == 0);
				assert ((*previous)[data::RouterInfo::eNTCP2V4Idx]->s.data ()[0] == 0x11);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->s.data ()[0] == 0x33);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetUnreachable (true, false);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ssu4 && ssu4->ssu && ssu6 && ssu6->ssu);
				assert (!ssu4->published && !ssu4->IsIntroducer ());
				assert (ssu4->ssu->GetNumIntroducers () == 0);
				assert (ssu6->published && ssu6->IsIntroducer ());
				assert (ssu6->ssu->GetNumIntroducers () == 1);
				const auto ntcp4 = (*current)[data::RouterInfo::eNTCP2V4Idx];
				const auto ntcp6 = (*current)[data::RouterInfo::eNTCP2V6Idx];
				assert (ntcp4 && !ntcp4->published);
				assert (ntcp6 && ntcp6->published);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->published);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () == 1);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.ClearSSU2Introducers (false);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ssu6 && ssu6->ssu && ssu6->ssu->GetNumIntroducers () == 0);
				assert (ssu6->published && ssu6->IsIntroducer ());
				assert ((*previous)[data::RouterInfo::eSSU2V6Idx]->ssu->GetNumIntroducers () == 1);
			}
			{
				data::RouterInfo::Introducer introducer;
				introducer.iTag = 9;
				introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3600);
				introducer.iH.Fill (0x77);
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				assert (router.AddSSU2Introducer (introducer, true));
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				assert (ssu4 && ssu4->ssu && ssu4->ssu->GetNumIntroducers () == 1);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () == 0);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetReachable (true, false);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ssu4 && ssu4->ssu);
				assert (ssu4->published && ssu4->IsIntroducer ());
				assert (ssu4->ssu->GetNumIntroducers () == 0);
				assert (ssu6 && ssu6->published && ssu6->ssu && ssu6->ssu->GetNumIntroducers () == 0);
				const auto ntcp4 = (*current)[data::RouterInfo::eNTCP2V4Idx];
				assert (ntcp4 && ntcp4->published);
				assert (!(*previous)[data::RouterInfo::eSSU2V4Idx]->published);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->ssu->GetNumIntroducers () == 1);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.PublishSSU2Address (25678, true, true, false, 2);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (
					ssu4 && ssu4->port == 25678 && ssu4->published && ssu4->IsPeerTesting () && ssu4->IsIntroducer ());
				assert (ssu6 && ssu6->port == 23456);
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->port == 23456);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.PublishNTCP2Address (25679, true, true, false, false, 2);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ntcp4 = (*current)[data::RouterInfo::eNTCP2V4Idx];
				assert (ntcp4 && ntcp4->port == 25679 && ntcp4->published && ntcp4->v == 2);
				assert (std::memcmp (ntcp4->i.data (), router.GetNTCP2IV (), 16) == 0);
				assert ((*previous)[data::RouterInfo::eNTCP2V4Idx]->port == 23456);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.UpdateNTCP2V6Address (laterV6);
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ntcp6 = (*current)[data::RouterInfo::eNTCP2V6Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ntcp6 && ntcp6->host == laterV6);
				assert (ssu6 && ssu6->host == updatedV6);
				assert ((*previous)[data::RouterInfo::eNTCP2V6Idx]->host == updatedV6);
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetFloodfill (true);
				assert (router.IsFloodfill ());
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ssu4 && ssu4->published && !ssu4->IsIntroducer ());
				assert (ssu6 && ssu6->published && !ssu6->IsIntroducer ());
				assert ((*previous)[data::RouterInfo::eSSU2V4Idx]->IsIntroducer ());
				assert ((*previous)[data::RouterInfo::eSSU2V6Idx]->IsIntroducer ());
			}
			{
				auto previous = info.GetAddresses ();
				const auto previousHash = HashAddresses (*previous);
				router.SetFloodfill (false);
				assert (!router.IsFloodfill ());
				verifyRetained (previous, previousHash);
				auto current = info.GetAddresses ();
				assert (current && current != previous);
				const auto ssu4 = (*current)[data::RouterInfo::eSSU2V4Idx];
				const auto ssu6 = (*current)[data::RouterInfo::eSSU2V6Idx];
				assert (ssu4 && ssu4->published && ssu4->IsIntroducer ());
				assert (ssu6 && ssu6->published && ssu6->IsIntroducer ());
				assert (!(*previous)[data::RouterInfo::eSSU2V4Idx]->IsIntroducer ());
				assert (!(*previous)[data::RouterInfo::eSSU2V6Idx]->IsIntroducer ());
			}
			assert (router.DrainPersistence ());
		}
		data::InstallRouterPersistenceWriter ({ });
	}

	static void CheckAddressSnapshotConcurrency ()
	{
		InitDefaultConfig ();
		data::InstallRouterPersistenceWriter (
			[] (data::RouterPersistentFile, std::span<const uint8_t>) { return true; });
		{
			RouterContext router;
			PrepareRouter (router);
			auto & info = router.GetRouterInfo ();
			constexpr int NUM_READERS = 2;
			constexpr int NUM_ITERATIONS = 7 * 8;
			// Use a condition-variable gate instead of std::barrier: the
			// sanitizer runtime mixes thread barriers with an instrumented
			// standard library and atomic wait/notify is not a portable TSan
			// synchronization primitive. Every wait is also bounded so a broken
			// peer reports a failure instead of consuming the CTest timeout.
			class Gate
			{
			public:
				explicit Gate (int participants)
					: m_Participants (participants)
				{
				}
				bool Wait ()
				{
					std::unique_lock lock (m_Mutex);
					const int generation = m_Generation;
					if (++m_Arrived == m_Participants)
					{
						m_Arrived = 0;
						++m_Generation;
						m_Condition.notify_all ();
						return true;
					}
					return m_Condition.wait_for (lock, std::chrono::seconds (30),
						[&] () { return m_Generation != generation; });
				}

			private:
				const int m_Participants;
				std::mutex m_Mutex;
				std::condition_variable m_Condition;
				int m_Arrived = 0;
				int m_Generation = 0;
			};
			Gate phase (NUM_READERS + 1);
			std::atomic<bool> failed { false };
			std::atomic<bool> mutationDone { false };
			const auto reader = [&] ()
			{
				for (int i = 0; i < NUM_ITERATIONS; ++i)
				{
					auto snapshot = info.GetAddresses ();
					if (!snapshot) failed.store (true, std::memory_order_relaxed);
					Fingerprint before { };
					if (snapshot) before = HashAddresses (*snapshot);
					if (!phase.Wait ())
					{
						failed.store (true, std::memory_order_relaxed);
						return;
					}
					const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
					while (!mutationDone.load (std::memory_order_acquire))
					{
						if (snapshot && HashAddresses (*snapshot) != before)
							failed.store (true, std::memory_order_relaxed);
						if (std::chrono::steady_clock::now () >= deadline)
						{
							failed.store (true, std::memory_order_relaxed);
							return;
						}
						std::this_thread::yield ();
					}
					if (snapshot && HashAddresses (*snapshot) != before) failed.store (true, std::memory_order_relaxed);
					if (!phase.Wait ())
					{
						failed.store (true, std::memory_order_relaxed);
						return;
					}
				}
			};
			std::vector<std::thread> readers;
			readers.reserve (NUM_READERS);
			for (int i = 0; i < NUM_READERS; ++i) readers.emplace_back (reader);
			for (int i = 0; i < NUM_ITERATIONS; ++i)
			{
				mutationDone.store (false, std::memory_order_release);
				if (!phase.Wait ())
				{
					failed.store (true, std::memory_order_relaxed);
					break;
				}
				const int cycle = i / 7;
				try
				{
					switch (i % 7)
					{
					case 0:
						router.UpdateAddress (boost::asio::ip::make_address ((cycle % 2 == 0) ? "9.9.9.9" : "8.8.4.4"));
						break;
					case 1:
						router.UpdateAddress (boost::asio::ip::make_address (
							(cycle % 2 == 0) ? "2001:4860:4860::8888" : "2606:4700:4700::1111"));
						break;
					case 2: router.SetMTU ((cycle % 2 == 0) ? 1400 : 1420, true); break;
					case 3: UpdateTransportKeys (router); break;
					case 4:
						if (cycle % 2 == 0)
							router.SetUnreachable (true, false);
						else
							router.SetReachable (true, false);
						break;
					case 5: router.SetFloodfill (cycle % 2 == 0); break;
					default: router.UpdatePort ((cycle % 2 == 0) ? 23456 : 23457); break;
					}
				}
				catch (...)
				{
					failed.store (true, std::memory_order_relaxed);
				}
				mutationDone.store (true, std::memory_order_release);
				if (!phase.Wait ())
				{
					failed.store (true, std::memory_order_relaxed);
					break;
				}
			}
			for (auto & thread : readers) thread.join ();
			assert (!failed.load (std::memory_order_relaxed));
			assert (router.DrainPersistence ());
		}
		data::InstallRouterPersistenceWriter ({ });
	}
};
}

int main ()
{
	const auto mark = [] (const char * phase)
	{
		std::fprintf (stderr, "test-routercontext-update-race: %s\n", phase);
		std::fflush (stderr);
	};
	mark ("control signature");
	i2p::RouterPersistenceTestAccess::CheckControlSignature ();
	mark ("reads");
	i2p::RouterPersistenceTestAccess::CheckReads ();
	mark ("delegated storage guard");
	i2p::RouterPersistenceTestAccess::CheckDelegatedStorageGuard ();
	mark ("fixed key writes");
	i2p::RouterPersistenceTestAccess::CheckFixedKeyWrites ();
	mark ("drain");
	i2p::RouterPersistenceTestAccess::CheckDrain ();
	mark ("forced firewalled");
	i2p::RouterPersistenceTestAccess::CheckForcedFirewalled ();
	mark ("locking race");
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
	if (failed.load (std::memory_order_relaxed)) return 1;

	mark ("address isolation");
	i2p::RouterPersistenceTestAccess::CheckAddressSnapshotIsolation ();
	mark ("address concurrency");
	i2p::RouterPersistenceTestAccess::CheckAddressSnapshotConcurrency ();
	mark ("complete");
	return 0;
}
