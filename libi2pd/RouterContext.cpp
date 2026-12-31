/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: RouterContext.
 *
 * Implements the process-wide router context: key/identity loading or
 * generation, RouterInfo construction with NTCP2 and SSU2 addresses,
 * capabilities, family and congestion data, publication and router.info
 * persistence. Status, bandwidth and reachability updates are made safe
 * for concurrent transport/tunnel access under locks and atomics, with
 * timers on the context's asio service.
 *
 */

#include <cstring>
#include "PersistentStorage.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <span>
#include <stdexcept>
#include <vector>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include "Config.h"
#include "Profiling.h"
#include "Crypto.h"
#include "Random.h"
#include "Ed25519.h"
#include "Timestamp.h"
#include "I2NPProtocol.h"
#include "Gzip.h"
#include "Modern.h"
#include "SecureBytes.h"
#include "NetDb.hpp"
#include "FS.h"
#include "util.h"
#include "version.h"
#include "Log.h"
#include "Family.h"
#include "PrivateInput.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Transports.h"
#include "Tunnel.h"
#include "CryptoKey.h"
#include "RouterContext.h"
#include "RouterEvents.h"

i2p::util::RouterEvents & i2p::util::Events ()
{
	static RouterEvents ring;
	return ring;
}

namespace i2p
{
struct RouterContext::Persistence
{
	/*
	 * One retained fixed-file write after a failed isolated persistence
	 * attempt.
	 *
	 * `router.keys`, `ntcp2.keys` and `ssu2.keys` are only written when
	 * the material is (re)generated, so a dropped write would silently
	 * leave the process running with key material that is not durable.
	 * Exactly one serialized record is retained; the next save tick
	 * retries it and a successful write wipes the copy.
	 *
	 * This is deliberately not a general write queue: it never grows,
	 * never retries in a loop and never falls back to a local filesystem
	 * write.
	 */
	class PendingFixedWrite
	{
	public:
		bool Write (i2p::data::RouterPersistentFile file, std::span<const uint8_t> bytes)
		{
			if (bytes.empty ()) return false;
			std::lock_guard lock (m_Mutex);
			// A different file cannot displace the only retained record.
			// For the same file retire stale bytes before submitting a
			// replacement, even if the writer throws after publication.
			if (!m_Bytes.empty () && m_File != file) return false;
			m_Bytes.clear ();
			if (i2p::data::WriteRouterPersistentFile (file, bytes)) return true;
			// Publish the slot only after the private copy succeeds.
			m_Bytes.assign (bytes.data (), bytes.size ());
			m_File = file;
			// Allow one immediate retry after an explicit refusal.
			return FlushLocked ();
		}

		/* Retry the retained write once. True when nothing is pending. */
		bool Flush ()
		{
			std::lock_guard lock (m_Mutex);
			return FlushLocked ();
		}

		/*
		 * Drop the retained record without writing. Used when initialization
		 * is rolled back: no later tick may publish key material from a
		 * failed start attempt.
		 */
		void Discard ()
		{
			std::lock_guard lock (m_Mutex);
			m_Bytes.clear ();
		}

	private:
		bool FlushLocked ()
		{
			if (m_Bytes.empty ()) return true;
			if (!i2p::data::WriteRouterPersistentFile (m_File, m_Bytes.view ())) return false;
			m_Bytes.clear ();
			return true;
		}

		std::mutex m_Mutex;
		i2p::data::RouterPersistentFile m_File = i2p::data::RouterPersistentFile::RouterKeys;
		i2p::SecureBytes m_Bytes;
	};

	PendingFixedWrite fixed;
	std::mutex mutex;
	std::shared_ptr<const i2p::data::RouterInfo::Buffer> latest;
	util::OperationLatency::Clock::time_point queued { };
	util::OperationLatency latency;

	// Exactly one consumer. Keep the candidate published until
	// storage confirms success, even when the writer throws.
	bool Flush ()
	{
		if (!fixed.Flush ()) return false;
		for (;;)
		{
			decltype (latest) candidate;
			decltype (queued) submitted;
			{
				std::lock_guard lock (mutex);
				candidate = latest;
				submitted = queued;
			}
			if (!candidate) return true;
			util::OperationLatency::Operation timing (latency, submitted);
			if (!i2p::data::WriteRouterPersistentFile (
					i2p::data::RouterPersistentFile::RouterInfo, { candidate->data (), candidate->GetBufferLen () }))
				return false;
			std::lock_guard lock (mutex);
			if (latest == candidate) latest.reset ();
		}
	}
};
RouterContext context;

util::OperationLatency::Snapshot RouterContext::GetPersistenceLatency () const noexcept
{
	return m_Persistence->latency.Read ();
}

namespace
{
	// Origin of the garlic currently being decrypted on this thread.
	// RouterContext::ProcessGarlicMessage() posts to the router service
	// and PostGarlicMessage() decrypts synchronously there, so every clove
	// callback of that garlic runs on the same thread before the enclosing
	// call returns. A garlic clove cannot carry another garlic message;
	// HandleCloveI2NPMessage rejects nested garlic to stop recursive
	// processing. Java makes the same distinction between
	// HandleGarlicMessageJob and InboundMessageDistributor.
	thread_local bool g_IncomingGarlicFromTunnel = false;
	// A garlic received directly from an authenticated transport may
	// carry netDb messages whose replies must stay bound to that outer
	// peer. Tunnel-delivered garlic leaves both values empty.
	thread_local std::weak_ptr<i2p::transport::TransportSession> g_IncomingGarlicTransport;
	thread_local std::shared_ptr<const i2p::data::IdentityEx> g_IncomingGarlicPeer;
}

RouterContext::RouterContext ()
	: m_LastUpdateTime (0)
	, m_AcceptsTunnels (true)
	, m_IsFloodfill (false)
	, m_StartupTime (0)
	, m_BandwidthLimit (0)
	, m_ShareRatio (100)
	, m_Status (eRouterStatusUnknown)
	, m_StatusV6 (eRouterStatusUnknown)
	, m_ForcedFirewalled4 (false)
	, m_ForcedFirewalled6 (false)
	, m_Error (eRouterErrorNone)
	, m_ErrorV6 (eRouterErrorNone)
	, m_Testing (false)
	, m_TestingV6 (false)
	, m_NetID (I2PD_NET_ID)
	, m_IsHiddenMode (false)
	, m_Persistence (std::make_shared<Persistence> ())
{
	// Router/session teardown must precede shared profile destruction.
	i2p::data::PrepareProfilesRuntime ();
}

RouterContext::~RouterContext ()
{
	Stop ();
	// Destruction cannot assume a storage backend is still installed.
	JoinPersistence ();
	// The provider owns its imported keys. The router also retains
	// the original serialized records across stop and restart.
	if (m_NTCP2Keys) OPENSSL_cleanse (m_NTCP2Keys.get (), sizeof (NTCP2PrivateKeys));
	if (m_SSU2Keys) OPENSSL_cleanse (m_SSU2Keys.get (), sizeof (SSU2PrivateKeys));
}

void RouterContext::JoinPersistence () noexcept
{
	if (!m_SavingRouterInfo.valid ()) return;
	try
	{
		m_SavingRouterInfo.get ();
	}
	catch (...)
	{
		LogPrint (eLogError, "Router: asynchronous persistence failed");
	}
}

bool RouterContext::DrainPersistence () noexcept
{
	JoinPersistence ();
	try
	{
		return m_Persistence->Flush ();
	}
	catch (...)
	{
		return false;
	}
}

void RouterContext::Init (std::shared_ptr<i2p::data::RouterInfoSigner> signer)
{
	// Randomness comes from the CSPRNG-backed helpers; no process-global
	// seed.
	m_StartupTime.store (i2p::util::GetMonotonicSeconds (), std::memory_order_relaxed);
	m_PreviousPublicationMs.store (0);

	// Read the forced-firewalled policy before the initial RouterInfo is
	// built so its addresses and publication never appear reachable for
	// the selected family. Hidden mode keeps its existing behaviour.
	bool forced4 = false, forced6 = false;
	i2p::config::GetOption ("ssu2.firewalled4", forced4);
	i2p::config::GetOption ("ssu2.firewalled6", forced6);
	bool trust = false, hidden = false;
	i2p::config::GetOption ("trust.enabled", trust);
	if (trust) i2p::config::GetOption ("trust.hidden", hidden);
	SetHidden (hidden);
	if (hidden)
	{
		forced4 = false;
		forced6 = false;
	}
	m_ForcedFirewalled4.store (forced4, std::memory_order_relaxed);
	m_ForcedFirewalled6.store (forced6, std::memory_order_relaxed);

	bool requireSigner = false;
	i2p::config::GetOption ("privsep.routersigner", requireSigner);
	if (requireSigner && !signer) throw std::runtime_error ("Router: required signing worker unavailable");
	bool requireStorage = false;
	i2p::config::GetOption ("privsep.routerstorage", requireStorage);
	// Delegated signing or storage never falls back to direct key reads.
	if ((requireStorage || requireSigner || signer) && !i2p::data::GetRouterPersistenceReader ())
		throw std::runtime_error ("Router: delegated router storage reader unavailable");
	if (signer)
	{
		bool useSSU2 = true;
		i2p::config::GetOption ("ssu2.enabled", useSSU2);
		if (useSSU2 != signer->AllowsSSU2 ()) throw std::runtime_error ("Router: mismatched SSU2 signing authority");
	}
	m_RouterSigner = std::move (signer);
	m_DelegatesSSU2.store (m_RouterSigner && m_RouterSigner->AllowsSSU2 ());
	m_SignerRejections.store (0);
	m_SignerState.store (m_RouterSigner ? SignerState::Unavailable : SignerState::Local);
	if (m_RouterSigner)
	{
		if (!m_RouterSigner->Load (m_Keys) || !Load ())
			throw std::runtime_error ("Router: delegated signing setup failed");
	}
	else if (!Load ())
		CreateNewRouter ();
	ApplyForcedFirewalled ();
	m_Decryptor = m_Keys.CreateDecryptor (nullptr);
	m_TunnelDecryptor = m_Keys.CreateDecryptor (nullptr);
	if (!m_Decryptor || !m_TunnelDecryptor) throw std::runtime_error ("Router: key initialization failed");
	{
		std::lock_guard lock (m_RouterInfoMutex);
		if (!UpdateRouterInfoLocked ()) throw std::runtime_error ("Router: startup signature failed");
	}
	i2p::crypto::InitNoiseNState (m_InitialNoiseState, GetIdentity ()->GetEncryptionPublicKey ());
	m_ECIESSession = std::make_shared<i2p::garlic::RouterIncomingRatchetSession> (m_InitialNoiseState);
}

void RouterContext::ResetAfterFailedInit ()
{
	// Wait for admitted I/O without starting another transaction.
	// Retire all pending snapshots before replacing the backend.
	JoinPersistence ();
	{
		std::lock_guard lock (m_Persistence->mutex);
		m_Persistence->latest.reset ();
	}
	m_Persistence->fixed.Discard ();
	Stop ();
	if (m_RouterSigner) m_Keys = i2p::data::PrivateKeys { };
	m_ECIESSession.reset ();
	m_Decryptor.reset ();
	m_TunnelDecryptor.reset ();
	m_InitialNoiseState = i2p::crypto::NoiseSymmetricState { };
	// Do not discard persisted identity or transport keys. Init may have
	// generated them successfully before a later phase failed; these
	// durable files remain authoritative for a retry against the same data
	// directory.
}

void RouterContext::Start ()
{
	std::lock_guard<std::mutex> lifecycle (m_ServiceLifecycleMutex);
	if (m_Service.Load ()) return;
	auto service = std::make_shared<RouterService> ();
	// Keep every timer inside its executor's lifetime on unwind.
	auto makeTimer = [&] { return std::make_unique<boost::asio::steady_timer> (service->GetService ()); };
	auto verify = makeTimer (), publish = makeTimer (), congestion = makeTimer (), cleanup = makeTimer ();
	m_VerifiedStartup = false;
	m_VerifyTimer = std::move (verify);
	m_PublishTimer = std::move (publish);
	m_CongestionUpdateTimer = std::move (congestion);
	m_CleanupTimer = std::move (cleanup);
	// Publish the service before scheduling so timer handlers that run
	// once the worker starts observe a consistent object.
	m_Service.Store (service);
	ScheduleInitialPublish ();
	ScheduleCongestionUpdate ();
	ScheduleCleanupTimer ();
	service->Start ();
}

void RouterContext::Stop ()
{
	std::lock_guard<std::mutex> lifecycle (m_ServiceLifecycleMutex);
	auto retireSigner = i2p::modern::ScopeExit (
		[this] () noexcept
		{
			if (m_RouterSigner)
			{
				m_RouterSigner->Stop ();
				m_SignerState.store (SignerState::Unavailable);
			}
		});
	auto service = m_Service.Exchange (std::shared_ptr<RouterService> { });
	if (!service)
	{
		// A partially initialised context may still own timers.
		m_VerifyTimer.reset ();
		m_PublishTimer.reset ();
		m_CongestionUpdateTimer.reset ();
		m_CleanupTimer.reset ();
		return;
	}
	// StopIOService() is the documented cross-thread-safe operation and
	// joins the router thread. Cancel the timers only afterwards, when no
	// handler can be using them concurrently.
	service->Stop ();
	RetireVerification ();
	m_VerifyTimer.reset ();
	m_PublishAttempt.reset ();
	m_PublishExcluded.clear ();
	if (m_PublishTimer) m_PublishTimer->cancel ();
	if (m_CongestionUpdateTimer) m_CongestionUpdateTimer->cancel ();
	if (m_CleanupTimer) m_CleanupTimer->cancel ();
	CleanUp (); // GarlicDestination
	// Release the stopped service and its timers. Start() can then create
	// a fresh io_context for a later start/stop cycle instead of silently
	// keeping a permanently stopped service. Posters hold their own
	// shared_ptr snapshot, so an in-flight post cannot outlive the object.
	m_PublishTimer.reset ();
	m_CongestionUpdateTimer.reset ();
	m_CleanupTimer.reset ();
}

std::shared_ptr<i2p::data::RouterInfo::Buffer> RouterContext::CopyRouterInfoBuffer () const
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	return m_RouterInfo.CopyBuffer ();
}

std::shared_ptr<const i2p::data::RouterInfo> RouterContext::GetRouterInfoSnapshot () const
{
	auto buffer = CopyRouterInfoBuffer ();
	if (!buffer) return nullptr;
	return std::make_shared<i2p::data::RouterInfo> (buffer->data (), buffer->GetBufferLen ());
}

boost::asio::ip::address RouterContext::GetSSU2Host (bool v4) const
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	const auto addresses = m_RouterInfo.GetAddresses ();
	if (!addresses) return { };
	const auto & entry = (*addresses)[v4 ? i2p::data::RouterInfo::eSSU2V4Idx : i2p::data::RouterInfo::eSSU2V6Idx];
	return entry ? entry->host : boost::asio::ip::address ();
}

void RouterContext::CreateNewRouter ()
{
	m_Keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	SaveKeys ();
	NewRouterInfo ();
}

void RouterContext::NewRouterInfo ()
{
	i2p::data::LocalRouterInfo routerInfo;
	routerInfo.SetRouterIdentity (GetIdentity ());
	uint16_t port;
	i2p::config::GetOption ("port", port);
	if (!port) port = SelectRandomPort ();
	bool ipv4;
	i2p::config::GetOption ("ipv4", ipv4);
	bool ipv6;
	i2p::config::GetOption ("ipv6", ipv6);
	bool ntcp2;
	i2p::config::GetOption ("ntcp2.enabled", ntcp2);
	bool ssu2;
	i2p::config::GetOption ("ssu2.enabled", ssu2);
	bool ygg;
	i2p::config::GetOption ("meshnets.yggdrasil", ygg);
	bool nat;
	i2p::config::GetOption ("nat", nat);

	if ((ntcp2 || ygg) && !m_NTCP2Keys) NewNTCP2Keys ();
	if (ssu2 && !m_SSU2Keys) NewSSU2Keys ();
	const bool ntcp2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2);
	const bool ssu2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
	uint8_t caps = 0;
	if (ipv4)
	{
		std::string host;
		if (!nat)
			// we have no NAT so set external address from local address
			i2p::config::GetOption ("address4", host);
		if (host.empty ()) i2p::config::GetOption ("host", host);

		if (ntcp2)
		{
			uint16_t ntcp2Port;
			i2p::config::GetOption ("ntcp2.port", ntcp2Port);
			if (!ntcp2Port) ntcp2Port = port;
			if (ntcp2Published && ntcp2Port && !m_ForcedFirewalled4.load (std::memory_order_relaxed))
			{
				boost::asio::ip::address addr;
				if (!host.empty ()) addr = boost::asio::ip::make_address (host);
				if (!addr.is_v4 ()) addr = boost::asio::ip::address_v4 ();
				routerInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, addr, ntcp2Port);
			}
			else
			{
				// add non-published NTCP2 address
				uint8_t addressCaps = i2p::data::RouterInfo::AddressCaps::eV4;
				if (ipv6) addressCaps |= i2p::data::RouterInfo::AddressCaps::eV6;
				routerInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, ntcp2Port, addressCaps);
			}
		}
		if (ssu2)
		{
			uint16_t ssu2Port;
			i2p::config::GetOption ("ssu2.port", ssu2Port);
			if (!ssu2Port) ssu2Port = port;
			if (ssu2Published && ssu2Port && !m_ForcedFirewalled4.load (std::memory_order_relaxed))
			{
				boost::asio::ip::address addr;
				if (!host.empty ()) addr = boost::asio::ip::make_address (host);
				if (!addr.is_v4 ()) addr = boost::asio::ip::address_v4 ();
				routerInfo.AddSSU2Address (m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, addr, ssu2Port);
			}
			else
			{
				uint8_t addressCaps = i2p::data::RouterInfo::AddressCaps::eV4;
				if (ipv6) addressCaps |= i2p::data::RouterInfo::AddressCaps::eV6;
				routerInfo.AddSSU2Address (m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, ssu2Port, addressCaps);
			}
		}
	}
	if (ipv6)
	{
		auto ipv6addr = i2p::util::net::GetClearnetIPV6Address ();
		if (!ipv6addr.is_unspecified ())
		{
			std::string host;
			i2p::config::GetOption ("address6", host);
			if (host.empty () && !ipv4)
				i2p::config::GetOption ("host", host); // use host for ipv6 only if ipv4 is not presented

			if (ntcp2)
			{
				uint16_t ntcp2Port;
				i2p::config::GetOption ("ntcp2.port", ntcp2Port);
				if (!ntcp2Port) ntcp2Port = port;
				if (ntcp2Published && ntcp2Port && !m_ForcedFirewalled6.load (std::memory_order_relaxed))
				{
					std::string ntcp2Host;
					if (!i2p::config::IsDefault ("ntcp2.addressv6"))
						i2p::config::GetOption ("ntcp2.addressv6", ntcp2Host);
					else
						ntcp2Host = host;
					boost::asio::ip::address addr;
					if (!ntcp2Host.empty ()) addr = boost::asio::ip::make_address (ntcp2Host);
					if (!addr.is_v6 ()) addr = boost::asio::ip::address_v6 ();
					routerInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, addr, ntcp2Port);
				}
				else
				{
					if (!ipv4) // no other ntcp2 addresses yet
						routerInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, ntcp2Port,
							i2p::data::RouterInfo::AddressCaps::eV6);
				}
			}
			if (ssu2)
			{
				uint16_t ssu2Port;
				i2p::config::GetOption ("ssu2.port", ssu2Port);
				if (!ssu2Port) ssu2Port = port;
				if (ssu2Published && ssu2Port && !m_ForcedFirewalled6.load (std::memory_order_relaxed))
				{
					boost::asio::ip::address addr;
					if (!host.empty ()) addr = boost::asio::ip::make_address (host);
					if (!addr.is_v6 ()) addr = boost::asio::ip::address_v6 ();
					routerInfo.AddSSU2Address (m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, addr, ssu2Port);
				}
				else
				{
					if (!ipv4) // no other ssu2 addresses yet
						routerInfo.AddSSU2Address (m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, ssu2Port,
							i2p::data::RouterInfo::AddressCaps::eV6);
				}
			}
		}
	}
	if (ygg)
	{
		auto yggaddr = i2p::util::net::GetYggdrasilAddress ();
		if (!yggaddr.is_unspecified ())
			routerInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, yggaddr, port);
	}

	routerInfo.UpdateCaps (caps); // caps + L
	routerInfo.SetProperty ("netId", std::to_string (m_NetID.load (std::memory_order_relaxed)));
	routerInfo.SetProperty ("router.version", I2P_VERSION);
	if (!SignRouterInfo (routerInfo)) throw std::runtime_error ("Unable to sign initial RouterInfo");
	{
		std::lock_guard<std::mutex> l (m_RouterInfoMutex);
		m_RouterInfo.SetRouterIdentity (GetIdentity ());
		if (!m_RouterInfo.Update (routerInfo.GetBuffer (), routerInfo.GetBufferLen ()))
			throw std::runtime_error ("Router: invalid initial RouterInfo");
		m_RouterInfo.SetUnreachable (false);
	}
}

uint16_t RouterContext::SelectRandomPort () const
{
	uint16_t port;
	do
	{
		port = static_cast<uint16_t> (i2p::crypto::RandomBelow (30777 - 9111) + 9111); // I2P network ports range
	} while (i2p::util::net::IsPortInReservedRange (port));

	return port;
}

bool RouterContext::SignSSU2 (const i2p::data::SSU2SignatureInput & input, std::span<uint8_t> signature)
{
	const auto identity = GetIdentity ();
	if (!identity || signature.size () != identity->GetSignatureLen () || m_Keys.IsOfflineSignature ()) return false;
	const auto & local = identity->GetIdentHash ();
	if (!i2p::data::SSU2SignatureInput::Decode (
			input.Kind (), input.Payload (), { local.data (), local.len }, i2p::util::GetSecondsSinceEpoch ()))
		return false;
	const auto body = input.Body ();
	if (!m_RouterSigner) return m_Keys.SignVerified (body, signature).has_value ();
	const bool verified = m_RouterSigner->SignSSU2 (input, signature)
		&& identity->Verify (body.data (), body.size (), signature.data ());
	if (!verified)
	{
		OPENSSL_cleanse (signature.data (), signature.size ());
		m_SignerRejections.fetch_add (1);
	}
	return verified;
}

bool RouterContext::SignRouterInfo (i2p::data::LocalRouterInfo & info)
{
	const bool success = info.CreateBuffer (m_Keys, m_RouterSigner.get ());
	if (m_RouterSigner)
	{
		m_SignerState.store (success ? SignerState::Ready : SignerState::Unavailable);
		if (!success) m_SignerRejections.fetch_add (1);
	}
	return success;
}

bool RouterContext::UpdateRouterInfoLocked ()
{
	if (!SignRouterInfo (m_RouterInfo)) return false;
	SaveSignedRouterInfoLocked ();
	return true;
}

void RouterContext::SaveSignedRouterInfoLocked ()
{
	// LocalRouterInfo installs a fresh signed buffer. Own a separate
	// immutable copy without borrowing the netDb buffer pool.
	auto signedBuffer = m_RouterInfo.GetSharedBuffer ();
	if (!signedBuffer) throw std::runtime_error ("Router: missing signed RouterInfo");
	auto copy = std::make_shared<i2p::data::RouterInfo::Buffer> (*signedBuffer);
	{
		std::lock_guard lock (m_Persistence->mutex);
		m_Persistence->latest = std::move (copy);
		m_Persistence->queued = util::OperationLatency::Clock::now ();
	}
	// The future is the only writer admission flag. A snapshot
	// posted between worker exit and readiness remains available
	// for the next update or the lifecycle owner's final drain.
	if (!m_SavingRouterInfo.valid ()
		|| m_SavingRouterInfo.wait_for (std::chrono::seconds (0)) == std::future_status::ready)
	{
		JoinPersistence ();
		try
		{
			m_SavingRouterInfo = std::async (std::launch::async,
				[state = m_Persistence]
				{
					if (!state->Flush ())
						LogPrint (eLogError, "Router: persistence rejected, latest snapshot retained");
				});
		}
		catch (...)
		{
			LogPrint (eLogError, "Router: writer launch failed, latest snapshot retained");
		}
	}
	m_LastUpdateTime.store (i2p::util::GetSecondsSinceEpoch (), std::memory_order_relaxed);
}

void RouterContext::UpdateRouterInfo ()
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	UpdateRouterInfoLocked ();
}

void RouterContext::UpdateCapsLocked (uint8_t caps)
{
	m_RouterInfo.UpdateCaps (caps);
}

void RouterContext::UpdateCaps (uint8_t caps)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	UpdateCapsLocked (caps);
}

void RouterContext::NewNTCP2Keys ()
{
	std::lock_guard<std::mutex> l (m_StaticKeysMutex);
	if (m_NTCP2Keys)
	{
		if (!m_NTCP2StaticKeys) throw std::runtime_error ("Router: missing NTCP2 static key");
		return;
	}
	auto staticKeys = std::make_unique<i2p::crypto::X25519Keys> ();
	if (!staticKeys->GenerateKeys ()) throw std::runtime_error ("Router: NTCP2 static key generation failed");
	auto keys = std::make_unique<NTCP2PrivateKeys> ();
	auto cleanseCandidate = i2p::modern::ScopeExit (
		[&keys]
		{
			if (keys) OPENSSL_cleanse (keys.get (), sizeof (NTCP2PrivateKeys));
		});
	if (!staticKeys->GetPrivateKey (keys->staticPrivateKey))
		throw std::runtime_error ("Router: NTCP2 static key export failed");
	memcpy (keys->staticPublicKey, staticKeys->GetPublicKey (), 32);
	i2p::crypto::FillRandomBytes (std::span { keys->iv, 16 });
	// save
	if (!m_Persistence->fixed.Write (i2p::data::RouterPersistentFile::NTCP2Keys,
			std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (keys.get ()), sizeof (NTCP2PrivateKeys))))
		throw std::runtime_error ("Router: NTCP2 key persistence failed");
	m_NTCP2StaticKeys = std::move (staticKeys);
	m_NTCP2Keys = std::move (keys);
}

void RouterContext::NewSSU2Keys ()
{
	std::lock_guard<std::mutex> l (m_StaticKeysMutex);
	if (m_SSU2Keys)
	{
		if (!m_SSU2StaticKeys) throw std::runtime_error ("Router: missing SSU2 static key");
		return;
	}
	auto staticKeys = std::make_unique<i2p::crypto::X25519Keys> ();
	if (!staticKeys->GenerateKeys ()) throw std::runtime_error ("Router: SSU2 static key generation failed");
	auto keys = std::make_unique<SSU2PrivateKeys> ();
	auto cleanseCandidate = i2p::modern::ScopeExit (
		[&keys]
		{
			if (keys) OPENSSL_cleanse (keys.get (), sizeof (SSU2PrivateKeys));
		});
	if (!staticKeys->GetPrivateKey (keys->staticPrivateKey))
		throw std::runtime_error ("Router: SSU2 static key export failed");
	memcpy (keys->staticPublicKey, staticKeys->GetPublicKey (), 32);
	i2p::crypto::FillRandomBytes (std::span { keys->intro, 32 });
	// save
	if (!m_Persistence->fixed.Write (i2p::data::RouterPersistentFile::SSU2Keys,
			std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (keys.get ()), sizeof (SSU2PrivateKeys))))
		throw std::runtime_error ("Router: SSU2 key persistence failed");
	m_SSU2StaticKeys = std::move (staticKeys);
	m_SSU2Keys = std::move (keys);
}

void RouterContext::SetTesting (bool testing)
{
	if (m_Testing.exchange (testing, std::memory_order_relaxed) != testing && testing)
		m_Error.store (eRouterErrorNone, std::memory_order_relaxed);
}

void RouterContext::SetTestingV6 (bool testing)
{
	if (m_TestingV6.exchange (testing, std::memory_order_relaxed) != testing && testing)
		m_ErrorV6.store (eRouterErrorNone, std::memory_order_relaxed);
}

void RouterContext::SetForcedFirewalled (bool v4, bool v6)
{
	m_ForcedFirewalled4.store (v4, std::memory_order_relaxed);
	m_ForcedFirewalled6.store (v6, std::memory_order_relaxed);
	ApplyForcedFirewalled ();
}

void RouterContext::ApplyForcedFirewalled ()
{
	if (!GetIdentity () || IsHidden ()) return;
	const bool forced4 = m_ForcedFirewalled4.load (std::memory_order_relaxed);
	const bool forced6 = m_ForcedFirewalled6.load (std::memory_order_relaxed);
	if (!forced4 && !forced6) return;
	if (forced4 && SupportsV4 ())
	{
		const auto status = GetStatus ();
		if (status != eRouterStatusProxy && status != eRouterStatusStan && status != eRouterStatusMesh)
			SetStatus (eRouterStatusFirewalled);
	}
	if (forced6 && SupportsV6 ())
	{
		const auto status = GetStatusV6 ();
		if (status != eRouterStatusProxy && status != eRouterStatusStan && status != eRouterStatusMesh)
			SetStatusV6 (eRouterStatusFirewalled);
	}
}

RouterStatus RouterContext::EffectiveStatus (bool v4, RouterStatus requested, RouterStatus previous) const
{
	const bool forced = v4 ? m_ForcedFirewalled4.load (std::memory_order_relaxed)
						   : m_ForcedFirewalled6.load (std::memory_order_relaxed);
	if (!forced || IsHidden ()) return requested;
	if (requested != eRouterStatusOK && requested != eRouterStatusUnknown) return requested;
	switch (previous)
	{
	case eRouterStatusProxy:
	case eRouterStatusStan:
	case eRouterStatusMesh: return previous;
	default: return eRouterStatusFirewalled;
	}
}

void RouterContext::SetStatus (RouterStatus status)
{
	status = EffectiveStatus (true, status, m_Status.load (std::memory_order_relaxed));
	SetTesting (false);
	auto previous = m_Status.exchange (status, std::memory_order_relaxed);
	if (previous != status)
	{
		util::Events ().Record (util::RouterEvents::Kind::IPv4, previous, status);
		LogPrint (eLogInfo, "Router: network status v4 changed ", ROUTER_STATUS_NAMES[previous], " -> ",
			ROUTER_STATUS_NAMES[status]);
		switch (status)
		{
		case eRouterStatusOK:
			SetReachable (true, false); // ipv4
			break;
		case eRouterStatusFirewalled:
			SetUnreachable (true, false); // ipv4
			break;
		case eRouterStatusMesh:
		{
			std::lock_guard<std::mutex> l (m_RouterInfoMutex);
			UpdateCapsLocked (m_RouterInfo.GetCaps () | i2p::data::RouterInfo::eReachable);
			break;
		}
		case eRouterStatusProxy:
		case eRouterStatusStan:
		{
			std::lock_guard<std::mutex> l (m_RouterInfoMutex);
			UpdateCapsLocked (
				(m_RouterInfo.GetCaps () | i2p::data::RouterInfo::eUnreachable) & ~i2p::data::RouterInfo::eReachable);
			break;
		}
		default:;
		}
	}
}

void RouterContext::SetStatusV6 (RouterStatus status)
{
	status = EffectiveStatus (false, status, m_StatusV6.load (std::memory_order_relaxed));
	SetTestingV6 (false);
	auto previous = m_StatusV6.exchange (status, std::memory_order_relaxed);
	if (previous != status)
	{
		util::Events ().Record (util::RouterEvents::Kind::IPv6, previous, status);
		LogPrint (eLogInfo, "Router: network status v6 changed ", ROUTER_STATUS_NAMES[previous], " -> ",
			ROUTER_STATUS_NAMES[status]);
		switch (status)
		{
		case eRouterStatusOK:
			SetReachable (false, true); // ipv6
			break;
		case eRouterStatusFirewalled:
			SetUnreachable (false, true); // ipv6
			break;
		default:;
		}
	}
}

void RouterContext::UpdateReachabilityCapsLocked ()
{
	const bool v4Supported = m_RouterInfo.IsV4 ();
	const bool v6Supported = m_RouterInfo.IsV6 ();
	const bool forced4 = m_ForcedFirewalled4.load (std::memory_order_relaxed);
	const bool forced6 = m_ForcedFirewalled6.load (std::memory_order_relaxed);
	const auto status4 = m_Status.load (std::memory_order_relaxed);
	const auto status6 = m_StatusV6.load (std::memory_order_relaxed);
	const auto reachable = [&] (bool v4)
	{
		if (v4 ? forced4 : forced6) return false;
		const auto status = v4 ? status4 : status6;
		return status == eRouterStatusOK || status == eRouterStatusMesh;
	};
	const auto blocked = [&] (bool v4)
	{
		if (v4 ? forced4 : forced6) return true;
		const auto status = v4 ? status4 : status6;
		return status == eRouterStatusFirewalled || status == eRouterStatusProxy || status == eRouterStatusStan;
	};
	const bool anySupported = v4Supported || v6Supported;
	const bool anyReachable = (v4Supported && reachable (true)) || (v6Supported && reachable (false));
	const bool allBlocked = anySupported && (!v4Supported || blocked (true)) && (!v6Supported || blocked (false));
	uint8_t caps = m_RouterInfo.GetCaps ();
	if (anyReachable)
	{
		caps &= ~i2p::data::RouterInfo::eUnreachable;
		caps |= i2p::data::RouterInfo::eReachable;
		if (m_IsFloodfill.load (std::memory_order_relaxed)) caps |= i2p::data::RouterInfo::eFloodfill;
	}
	else if (allBlocked)
	{
		caps &= ~i2p::data::RouterInfo::eReachable;
		caps |= i2p::data::RouterInfo::eUnreachable;
		caps &= ~i2p::data::RouterInfo::eFloodfill;
	}
	else
	{
		// One family is still undecided or reachable while the other is
		// explicitly unavailable. Do not set the router-wide U flag and
		// hide the unaffected family's published address.
		caps &= ~i2p::data::RouterInfo::eReachable;
		caps &= ~i2p::data::RouterInfo::eUnreachable;
	}
	if (caps != m_RouterInfo.GetCaps ()) UpdateCapsLocked (caps);
}

void RouterContext::UpdatePort (int port)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	bool updated = false;
	for (auto & address : *addresses)
	{
		if (address && address->port != port)
		{
			address->port = port;
			updated = true;
		}
	}
	if (updated)
	{
		m_RouterInfo.InstallAddresses (std::move (addresses));
		UpdateRouterInfoLocked ();
	}
}

void RouterContext::PublishNTCP2Address (
	std::shared_ptr<i2p::data::RouterInfo::Address> address, int port, bool publish, int version) const
{
	if (!address) return;
	if (!port && !address->port) port = SelectRandomPort ();
	if (port) address->port = port;
	address->published = publish;
	address->v = version;
	memcpy (address->i, m_NTCP2Keys->iv, 16);
}

bool RouterContext::PublishNTCP2AddressLocked (int port, bool publish, bool v4, bool v6, bool ygg, int version)
{
	if (!m_NTCP2Keys) return false;
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return false;
	const bool updated = PublishNTCP2AddressSnapshotLocked (*addresses, port, publish, v4, v6, ygg, version);
	if (updated) m_RouterInfo.InstallAddresses (std::move (addresses));
	return updated;
}

bool RouterContext::PublishNTCP2AddressSnapshotLocked (
	i2p::data::RouterInfo::Addresses & addresses, int port, bool publish, bool v4, bool v6, bool ygg, int version)
{
	if (!m_NTCP2Keys) return false;
	const bool publishV4 = publish && !m_ForcedFirewalled4.load (std::memory_order_relaxed);
	const bool publishV6 = publish && !m_ForcedFirewalled6.load (std::memory_order_relaxed);
	bool updated = false;
	if (v4)
	{
		auto addr = addresses[i2p::data::RouterInfo::eNTCP2V4Idx];
		if (addr && (addr->port != port || addr->published != publishV4 || addr->v != version))
		{
			PublishNTCP2Address (addr, port, publishV4, version);
			updated = true;
		}
	}
	if (v6)
	{
		auto addr = addresses[i2p::data::RouterInfo::eNTCP2V6Idx];
		if (addr && (addr->port != port || addr->published != publishV6 || addr->v != version))
		{
			PublishNTCP2Address (addr, port, publishV6, version);
			updated = true;
		}
	}
	if (ygg)
	{
		auto addr = addresses[i2p::data::RouterInfo::eNTCP2V6MeshIdx];
		if (addr && (addr->port != port || addr->published != publish))
		{
			PublishNTCP2Address (addr, port, publish, 2);
			updated = true;
		}
	}

	return updated;
}

void RouterContext::PublishNTCP2Address (int port, bool publish, bool v4, bool v6, bool ygg, int version)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (PublishNTCP2AddressLocked (port, publish, v4, v6, ygg, version)) UpdateRouterInfoLocked ();
}

void RouterContext::UpdateNTCP2Keys ()
{
	if (!m_NTCP2Keys) return;
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	bool updated = false;
	for (auto & it : *addresses)
	{
		if (it && it->IsNTCP2 ())
		{
			if (std::memcmp (it->s.data (), m_NTCP2Keys->staticPublicKey, 32) != 0
				|| std::memcmp (it->i.data (), m_NTCP2Keys->iv, 16) != 0)
				updated = true;
			it->s = m_NTCP2Keys->staticPublicKey;
			std::memcpy (it->i, m_NTCP2Keys->iv, 16);
		}
	}
	if (updated) m_RouterInfo.InstallAddresses (std::move (addresses));
}

void RouterContext::PublishSSU2Address (int port, bool publish, bool v4, bool v6, int version)
{
	if (!m_SSU2Keys) return;
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	int newPort = 0;
	if (!port)
	{
		for (const auto & address : *addresses)
			if (address && address->port)
			{
				newPort = address->port;
				break;
			}
		if (!newPort) newPort = SelectRandomPort ();
	}
	bool updated = false;
	for (auto & address : *addresses)
	{
		if (!address || !address->IsSSU2 ()) continue;
		if (!((v4 && address->IsV4 ()) || (v6 && address->IsV6 ()))) continue;
		const bool forced = (address->IsV4 () && m_ForcedFirewalled4.load (std::memory_order_relaxed))
			|| (address->IsV6 () && m_ForcedFirewalled6.load (std::memory_order_relaxed));
		const bool effectivePublish = publish && !forced;
		// Keep the B cap when publishing was requested even if an override
		// removes the direct endpoint, matching a discovered Firewalled state.
		const bool wantTesting = publish;
		const bool wantIntroducer = effectivePublish && !m_IsFloodfill.load (std::memory_order_relaxed);
		if (!address->port || address->port != port || address->published != effectivePublish
			|| address->v != version
			// A loaded RouterInfo may already have the right port/published/
			// version but lack the current B/C caps (older builds did not
			// publish B on non-published addresses). Refresh them too.
			|| address->IsPeerTesting () != wantTesting || address->IsIntroducer () != wantIntroducer
			|| (!effectivePublish && address->ssu && address->ssu->HasIntroducers ()))
		{
			if (port)
				address->port = port;
			else if (!address->port)
				address->port = newPort;
			address->published = effectivePublish;
			address->v = version;
			UpdateSSU2AddressCapsTesting (address, wantTesting);
			UpdateSSU2AddressCapsIntroducer (address, wantIntroducer);
			if (!effectivePublish)
			{
				// Unpublishing must also drop introducers. Otherwise
				// IsReachableSSU() would still report the address as reachable
				// through stale introducers even though no host/port is
				// serialized.
				if (address->ssu)
				{
					std::lock_guard<std::mutex> lock (address->ssu->mutex);
					address->ssu->introducers.clear ();
				}
			}
			updated = true;
		}
	}
	if (updated)
	{
		m_RouterInfo.InstallAddresses (std::move (addresses));
		// Keep supported/reachable transports in sync with the per-address
		// state changed above (SetReachable()/SetUnreachable() do the same).
		m_RouterInfo.UpdateSupportedTransports ();
		UpdateRouterInfoLocked ();
	}
}

void RouterContext::UpdateSSU2AddressCapsIntroducer (
	std::shared_ptr<i2p::data::RouterInfo::Address> address, bool isIntroducer) const
{
	// Caller holds m_RouterInfoMutex (or owns the address during setup).
	if (address)
	{
		if (isIntroducer)
			address->caps |= i2p::data::RouterInfo::eSSUIntroducer;
		else
			address->caps &= ~i2p::data::RouterInfo::eSSUIntroducer;
	}
}

void RouterContext::UpdateSSU2AddressCapsTesting (
	std::shared_ptr<i2p::data::RouterInfo::Address> address, bool isTesting) const
{
	// Caller holds m_RouterInfoMutex (or owns the address during setup).
	if (address)
	{
		if (isTesting)
			address->caps |= i2p::data::RouterInfo::eSSUTesting;
		else
			address->caps &= ~i2p::data::RouterInfo::eSSUTesting;
	}
}

void RouterContext::UpdateSSU2Keys ()
{
	if (!m_SSU2Keys) return;
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	bool updated = false;
	for (auto & it : *addresses)
	{
		if (it && it->IsSSU2 ())
		{
			if (std::memcmp (it->s.data (), m_SSU2Keys->staticPublicKey, 32) != 0
				|| std::memcmp (it->i.data (), m_SSU2Keys->intro, 32) != 0)
				updated = true;
			it->s = m_SSU2Keys->staticPublicKey;
			it->i = m_SSU2Keys->intro;
		}
	}
	if (updated) m_RouterInfo.InstallAddresses (std::move (addresses));
}

void RouterContext::UpdateAddress (const boost::asio::ip::address & host)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	bool updated = false;
	if (host.is_v4 ())
	{
		auto addr = (*addresses)[i2p::data::RouterInfo::eNTCP2V4Idx];
		if (addr && addr->host != host)
		{
			addr->host = host;
			updated = true;
		}
		addr = (*addresses)[i2p::data::RouterInfo::eSSU2V4Idx];
		if (addr && addr->ssu && addr->host != host)
		{
			addr->host = host;
			// Same policy as the IPv6 path below: only probe the interface MTU
			// for a local address, so a NAT external address (which is not in
			// getifaddrs()) cannot fall back to the Unix 620-byte default and
			// make the published SSU2 address unusable. Honour ssu2.mtu4 and
			// skip proxy mode. Probe only when the host changed, not on every
			// Address block, to avoid re-signing our RouterInfo continuously.
			uint16_t configuredMTU;
			i2p::config::GetOption ("ssu2.mtu4", configuredMTU);
			if (!configuredMTU && m_Status.load (std::memory_order_relaxed) != eRouterStatusProxy
				&& i2p::util::net::IsLocalAddress (host))
			{
				auto mtu = i2p::util::net::GetMTU (host);
				if (mtu < 1280)
					mtu = 1280; // SSU2 minimum (SSU2 spec, MTU)
				else if (mtu > 1500)
					mtu = 1500;
				LogPrint (eLogDebug, "Router: Our v4 MTU=", mtu);
				addr->ssu->mtu = mtu;
			}
			updated = true;
		}
	}
	else if (host.is_v6 ())
	{
		auto addr = (*addresses)[i2p::data::RouterInfo::eNTCP2V6Idx];
		if (addr && addr->host != host)
		{
			addr->host = host;
			updated = true;
		}
		addr = (*addresses)[i2p::data::RouterInfo::eSSU2V6Idx];
		if (addr && addr->ssu && addr->host != host)
		{
			addr->host = host;
			const auto statusV6 = m_StatusV6.load (std::memory_order_relaxed);
			// The address came from an Address block/peer test, i.e. it is the
			// peer-observed external address. Only query the interface MTU when
			// the address is actually local: getifaddrs() falls back to 1280
			// for NAT66/privacy/tunnel addresses, which would wrongly limit the
			// published ML-KEM preference. Honour an explicitly configured MTU
			// on every platform, not only OpenBSD, and skip proxy mode where
			// the SOCKS5 encapsulation already caps the packet size.
			uint16_t configuredMTU;
			i2p::config::GetOption ("ssu2.mtu6", configuredMTU);
			if (!configuredMTU && statusV6 != eRouterStatusProxy && i2p::util::net::IsLocalAddress (host))
			{
				// update MTU
				auto mtu = i2p::util::net::GetMTU (host);
				if (mtu)
				{
					LogPrint (eLogDebug, "Router: Our v6 MTU=", mtu);
					if (mtu < (int)i2p::transport::SSU2_MIN_PACKET_SIZE)
						mtu = i2p::transport::SSU2_MIN_PACKET_SIZE; // SSU2 minimum (SSU2 spec, MTU)
					int maxMTU = i2p::util::net::GetMaxMTU (host.to_v6 ());
					if (mtu > maxMTU)
					{
						mtu = maxMTU;
						LogPrint (eLogWarning, "Router: MTU dropped to upper limit of ", maxMTU, " bytes");
					}
					// Java caps published IPv6 SSU2 MTU at 1488: IPv6 routers do
					// not fragment, so advertising 1500 on a 1480/1488 path would
					// drop our largest datagrams.
					if (mtu > (int)i2p::transport::SSU2_MAX_IPV6_MTU) mtu = i2p::transport::SSU2_MAX_IPV6_MTU;
					addr->ssu->mtu = mtu;
				}
			}
			updated = true;
		}
	}

	if (updated) m_RouterInfo.InstallAddresses (std::move (addresses));
	auto ts = i2p::util::GetSecondsSinceEpoch ();
	if (updated || ts > m_LastUpdateTime.load (std::memory_order_relaxed) + ROUTER_INFO_UPDATE_INTERVAL)
		UpdateRouterInfoLocked ();
}

bool RouterContext::AddSSU2Introducer (const i2p::data::RouterInfo::Introducer & introducer, bool v4)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	bool ret = m_RouterInfo.AddSSU2Introducer (introducer, v4);
	if (ret) UpdateRouterInfoLocked ();
	return ret;
}

void RouterContext::RemoveSSU2Introducer (const i2p::data::IdentHash & h, bool v4)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (m_RouterInfo.RemoveSSU2Introducer (h, v4)) UpdateRouterInfoLocked ();
}

void RouterContext::UpdateSSU2Introducer (const i2p::data::IdentHash & h, bool v4, uint32_t iTag, uint32_t iExp)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (m_RouterInfo.UpdateSSU2Introducer (h, v4, iTag, iExp)) UpdateRouterInfoLocked ();
}

void RouterContext::ClearSSU2Introducers (bool v4)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (m_RouterInfo.ClearSSU2Introducers (v4)) UpdateRouterInfoLocked ();
}

void RouterContext::SetFloodfill (bool floodfill)
{
	std::lock_guard lock (m_RouterInfoMutex);
	const bool previous = IsFloodfill ();
	if (previous == floodfill && m_RouterInfo.IsDeclaredFloodfill () == floodfill) return;
	try
	{
		SetFloodfillPropertiesLocked (floodfill);
		if (!SignRouterInfo (m_RouterInfo)) throw std::runtime_error ("Unable to sign floodfill transition");
	}
	catch (...)
	{
		SetFloodfillPropertiesLocked (previous);
		throw;
	}
	m_IsFloodfill.store (floodfill, std::memory_order_release);
	SaveSignedRouterInfoLocked ();
}

void RouterContext::SetFloodfillPropertiesLocked (bool floodfill)
{
	auto addresses = m_RouterInfo.CloneAddresses ();
	bool addressesUpdated = false;
	auto setIntroducer = [&] (const std::shared_ptr<i2p::data::RouterInfo::Address> & addr, bool enabled)
	{
		if (!addr) return;
		if (addr->IsIntroducer () != enabled) addressesUpdated = true;
		UpdateSSU2AddressCapsIntroducer (addr, enabled);
	};
	if (floodfill)
	{
		m_RouterInfo.UpdateFloodfillProperty (true);
		if (addresses)
		{
			// disable introducer for all floodfill's SSU2 addresses
			setIntroducer ((*addresses)[i2p::data::RouterInfo::eSSU2V4Idx], false);
			setIntroducer ((*addresses)[i2p::data::RouterInfo::eSSU2V6Idx], false);
		}
	}
	else
	{
		m_RouterInfo.UpdateFloodfillProperty (false);
		// we don't publish number of routers and leaseset for non-floodfill
		m_RouterInfo.DeleteProperty (i2p::data::ROUTER_INFO_PROPERTY_LEASESETS);
		m_RouterInfo.DeleteProperty (i2p::data::ROUTER_INFO_PROPERTY_ROUTERS);
		if (addresses)
		{
			// enable introducers for published non-floodfill's SSU2 addresses
			auto addr = (*addresses)[i2p::data::RouterInfo::eSSU2V4Idx];
			if (addr && addr->published) setIntroducer (addr, true);
			addr = (*addresses)[i2p::data::RouterInfo::eSSU2V6Idx];
			if (addr && addr->published) setIntroducer (addr, true);
		}
	}
	if (addresses && addressesUpdated) m_RouterInfo.InstallAddresses (std::move (addresses));
}

std::string RouterContext::GetFamily () const
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	return m_RouterInfo.GetProperty (i2p::data::ROUTER_INFO_PROPERTY_FAMILY);
}

std::string RouterContext::GetRouterInfoProperty (const std::string & key) const
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	return m_RouterInfo.GetProperty (key);
}

std::string RouterContext::SavedFamily () const
{
	std::lock_guard lock (m_SavedFamilyMutex);
	return m_SavedFamily;
}

bool RouterContext::RestoreFamily (const std::string & configured, bool explicitOption)
{
	std::lock_guard lock (m_SavedFamilyMutex);
	m_SavedFamily.clear ();
	if (explicitOption || !configured.empty () || m_RouterSigner) return SetFamily (configured);
	constexpr auto leaf = i2p::data::FAMILY_REFERENCE_LEAF;
	const bool delegated = i2p::data::RequiresArtifactStorage ();
	std::error_code ec;
	if (!delegated
		&& std::filesystem::symlink_status (i2p::fs::DataDirPath (leaf), ec).type ()
			== std::filesystem::file_type::not_found)
	{
		m_SavedFamily = "-";
		return SetFamily ({ });
	}
	try
	{
		return i2p::fs::ReadPrivateLeaf (leaf, i2p::data::FAMILY_REFERENCE_MAX,
			[&] (std::string_view record)
			{
				if (delegated && record == i2p::data::FAMILY_REFERENCE_ABSENT)
				{
					m_SavedFamily = "-";
					return SetFamily ({ });
				}
				if (record.size () < 70 || !record.starts_with ("FAM1")) return false;
				const auto delimiter = record.size () - 65;
				const auto name = record.substr (4, delimiter - 4);
				const auto pin = record.substr (delimiter + 1);
				if (record[delimiter] != ':' || !i2p::data::IsLocalFamilyName (name)
					|| pin.find_first_not_of ("0123456789abcdef") != pin.npos)
					return false;
				// A stale enrollment remains removable after a key
				// change. It cannot authorize a different certificate.
				m_SavedFamily = name;
				return SetFamily (m_SavedFamily, std::nullopt, pin);
			});
	}
	catch (const std::runtime_error &)
	{
		return false;
	}
}

bool RouterContext::SaveFamily (std::string_view expected, std::string_view target)
{
	if (m_RouterSigner || expected.empty () || expected == target || SavedFamily () != expected
		|| (target != "-" && !i2p::data::IsLocalFamilyName (target)))
		return false;
	std::string next (target), record;
	if (target != "-")
	{
		if (!m_Keys.GetPublic ()) return false;
		std::string pin;
		if (i2p::data::CreateFamilySignature (next, GetIdentHash (), { }, &pin).empty () || pin.size () != 64)
			return false;
		record = "FAM1" + next + ":" + pin;
	}
	{
		std::lock_guard lock (m_SavedFamilyMutex);
		if (m_SavedFamily != expected) return false;
		// Invalidate admission before I/O. A lost reply leaves
		// the result ambiguous until the next startup read.
		m_SavedFamily.clear ();
	}
	constexpr auto leaf = i2p::data::FAMILY_REFERENCE_LEAF;
	constexpr auto kind = i2p::data::StorageArtifact::FamilyReference;
	if (target == "-")
	{
		if (!i2p::data::RemoveArtifact (kind, leaf)) return false;
	}
	else if (!i2p::data::WriteArtifact (
				 kind, leaf, { reinterpret_cast<const uint8_t *> (record.data ()), record.size () }))
		return false;
	std::lock_guard lock (m_SavedFamilyMutex);
	m_SavedFamily.swap (next);
	return true;
}

bool RouterContext::SetFamily (
	const std::string & family, std::optional<std::string_view> expected, std::string_view pin)
{
	std::string signature;
	i2p::data::FamilyID id = 0;
	if (!family.empty ())
	{
		if (m_RouterSigner || !m_Keys.GetPublic () || !i2p::data::IsLocalFamilyName (family)) return false;
		signature = i2p::data::CreateFamilySignature (family, GetIdentHash (), pin);
		if (signature.empty ()) return false;
		id = i2p::data::netdb.GetFamilies ().GetFamilyID (family);
	}
	std::lock_guard lock (m_RouterInfoMutex);
	const auto current = m_RouterInfo.GetProperty (i2p::data::ROUTER_INFO_PROPERTY_FAMILY);
	if (expected && current != *expected) return false;
	if (family.empty () && current.empty ()) return true;
	if (m_RouterSigner || !m_RouterInfo.CommitFamily (m_Keys, family, signature, id)) return false;
	SaveSignedRouterInfoLocked ();
	return true;
}

void RouterContext::SetBandwidth (char L)
{
	uint32_t limit = 0;
	enum
	{
		low,
		high,
		extra,
		unlim
	} type = high;
	/* detect parameters */
	switch (L)
	{
	case i2p::data::CAPS_FLAG_LOW_BANDWIDTH1:
		limit = 12;
		type = low;
		break;
	case i2p::data::CAPS_FLAG_LOW_BANDWIDTH2:
		limit = i2p::data::LOW_BANDWIDTH_LIMIT;
		type = low;
		break; // 48
	case i2p::data::CAPS_FLAG_LOW_BANDWIDTH3:
		limit = 64;
		type = low;
		break;
	case i2p::data::CAPS_FLAG_LOW_BANDWIDTH4:
		limit = 128;
		type = low;
		break;
	case i2p::data::CAPS_FLAG_HIGH_BANDWIDTH:
		limit = i2p::data::HIGH_BANDWIDTH_LIMIT;
		type = high;
		break; // 256
	case i2p::data::CAPS_FLAG_EXTRA_BANDWIDTH1:
		limit = i2p::data::EXTRA_BANDWIDTH_LIMIT;
		type = extra;
		break; // 2048
	case i2p::data::CAPS_FLAG_EXTRA_BANDWIDTH2:
		limit = 1000000;
		type = unlim;
		break; // 1Gbyte/s
	default: limit = i2p::data::LOW_BANDWIDTH_LIMIT; type = low; // 48
	}
	/* update caps & flags in RI */
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto caps = m_RouterInfo.GetCaps ();
	caps &= ~i2p::data::RouterInfo::eHighBandwidth;
	caps &= ~i2p::data::RouterInfo::eExtraBandwidth;
	switch (type)
	{
	case low: /* not set */; break;
	case extra: caps |= i2p::data::RouterInfo::eExtraBandwidth; break; // 'P'
	case unlim: caps |= i2p::data::RouterInfo::eExtraBandwidth; [[fallthrough]];
	// no break here, extra + high means 'X'
	case high: caps |= i2p::data::RouterInfo::eHighBandwidth; break;
	}
	UpdateCapsLocked (caps);
	UpdateRouterInfoLocked ();
	m_BandwidthLimit.store (limit, std::memory_order_relaxed);
}

void RouterContext::SetBandwidth (int limit)
{
	if (limit > (int)i2p::data::EXTRA_BANDWIDTH_LIMIT)
	{
		SetBandwidth ('X');
	}
	else if (limit > (int)i2p::data::HIGH_BANDWIDTH_LIMIT)
	{
		SetBandwidth ('P');
	}
	else if (limit > 128)
	{
		SetBandwidth ('O');
	}
	else if (limit > 64)
	{
		SetBandwidth ('N');
	}
	else if (limit > (int)i2p::data::LOW_BANDWIDTH_LIMIT)
	{
		SetBandwidth ('M');
	}
	else if (limit > 12)
	{
		SetBandwidth ('L');
	}
	else
	{
		SetBandwidth ('K');
	}

	LogPrint (eLogInfo, "RouterContext: Set bandwidth ", limit, ". kb/s");
	m_BandwidthLimit.store (limit, std::memory_order_relaxed); // set precise limit
}

void RouterContext::SetShareRatio (int percents)
{
	if (percents < 0) percents = 0;
	if (percents > 100) percents = 100;
	m_ShareRatio.store (percents, std::memory_order_relaxed);
}

bool RouterContext::IsUnreachable () const
{
	return m_RouterInfo.GetCaps () & i2p::data::RouterInfo::eUnreachable;
}

void RouterContext::SetUnreachable (bool v4, bool v6)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	uint16_t port = 0;
	bool addressesUpdated = false;
	// delete previous introducers
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (addresses)
	{
		for (auto & addr : *addresses)
			if (addr && addr->ssu && ((v4 && addr->IsV4 ()) || (v6 && addr->IsV6 ())))
			{
				addr->published = false;
				UpdateSSU2AddressCapsIntroducer (addr, false); // can't be introducer
				{
					std::lock_guard<std::mutex> lock (addr->ssu->mutex);
					addr->ssu->introducers.clear ();
				}
				port = static_cast<uint16_t> (addr->port);
				addressesUpdated = true;
			}
		// unpublish NTCP2 addresses
		bool ntcp2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		if (ntcp2)
		{
			int ntcp2version = 2;
#if OPENSSL_PQ
			i2p::config::GetOption ("ntcp2.version", ntcp2version);
#ifdef LIBRESSL_VERSION_NUMBER
			if (ntcp2version == 3) ntcp2version = 2; // ML-KEM-512 is unavailable
#endif
#endif
			addressesUpdated
				|= PublishNTCP2AddressSnapshotLocked (*addresses, port, false, v4, v6, false, ntcp2version);
		}
		if (addressesUpdated) m_RouterInfo.InstallAddresses (std::move (addresses));
	}
	// update
	m_RouterInfo.UpdateSupportedTransports ();
	UpdateReachabilityCapsLocked ();
	UpdateRouterInfoLocked ();
}

void RouterContext::SetReachable (bool v4, bool v6)
{
	const bool allowV4 = v4 && !m_ForcedFirewalled4.load (std::memory_order_relaxed);
	const bool allowV6 = v6 && !m_ForcedFirewalled6.load (std::memory_order_relaxed);
	if (!allowV4 && !allowV6) return;
	const bool publishTCP = i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2);
	const bool publishUDP = i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
	if (!publishTCP && !publishUDP) return;
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	// update caps
	uint8_t caps = m_RouterInfo.GetCaps ();
	caps &= ~i2p::data::RouterInfo::eUnreachable;
	caps |= i2p::data::RouterInfo::eReachable;
	if (m_IsFloodfill.load (std::memory_order_relaxed)) caps |= i2p::data::RouterInfo::eFloodfill;
	UpdateCapsLocked (caps);
	uint16_t port = 0;
	bool addressesUpdated = false;
	// delete previous introducers
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (addresses)
	{
		for (auto & addr : *addresses)
			if (addr && addr->ssu && publishUDP && ((allowV4 && addr->IsV4 ()) || (allowV6 && addr->IsV6 ())))
			{
				addr->published = true;
				UpdateSSU2AddressCapsIntroducer (addr, !m_IsFloodfill.load (std::memory_order_relaxed));
				{
					std::lock_guard<std::mutex> lock (addr->ssu->mutex);
					addr->ssu->introducers.clear ();
				}
				if (addr->port) port = static_cast<uint16_t> (addr->port);
				addressesUpdated = true;
			}
		// publish NTCP2
		if (publishTCP)
		{
			uint16_t ntcp2Port;
			i2p::config::GetOption ("ntcp2.port", ntcp2Port);
			if (!ntcp2Port) ntcp2Port = port;
			int ntcp2version = 2;
#if OPENSSL_PQ
			i2p::config::GetOption ("ntcp2.version", ntcp2version);
#ifdef LIBRESSL_VERSION_NUMBER
			if (ntcp2version == 3) ntcp2version = 2; // ML-KEM-512 is unavailable
#endif
#endif
			addressesUpdated |= PublishNTCP2AddressSnapshotLocked (
				*addresses, ntcp2Port, true, allowV4, allowV6, false, ntcp2version);
		}
		if (addressesUpdated) m_RouterInfo.InstallAddresses (std::move (addresses));
	}
	// update
	m_RouterInfo.UpdateSupportedTransports ();
	UpdateRouterInfoLocked ();
}

void RouterContext::SetSupportsV6 (bool supportsV6)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (supportsV6)
	{
		// insert v6 addresses if necessary
		bool foundNTCP2 = false, foundSSU2 = false;
		uint16_t port = 0;
		auto addresses = m_RouterInfo.GetAddresses ();
		if (addresses)
		{
			for (auto & addr : *addresses)
			{
				if (addr && addr->IsV6 () && !i2p::util::net::IsYggdrasilAddress (addr->host))
				{
					switch (addr->transportStyle)
					{
					case i2p::data::RouterInfo::eTransportNTCP2: foundNTCP2 = true; break;
					case i2p::data::RouterInfo::eTransportSSU2: foundSSU2 = true; break;
					default:;
					}
				}
				if (addr) port = static_cast<uint16_t> (addr->port);
			}
		}
		if (!port)
		{
			i2p::config::GetOption ("port", port);
			if (!port) port = SelectRandomPort ();
		}
		// NTCP2
		bool ntcp2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		if (ntcp2)
		{
			if (!foundNTCP2)
			{
				uint16_t ntcp2Port;
				i2p::config::GetOption ("ntcp2.port", ntcp2Port);
				if (!ntcp2Port) ntcp2Port = port;
				bool added = false;
				const bool ntcp2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2);
				if (ntcp2Published && !m_ForcedFirewalled6.load (std::memory_order_relaxed))
				{
					std::string ntcp2Host;
					if (!i2p::config::IsDefault ("ntcp2.addressv6"))
						i2p::config::GetOption ("ntcp2.addressv6", ntcp2Host);
					else
						i2p::config::GetOption ("host", ntcp2Host);
					if (!ntcp2Host.empty () && ntcp2Port)
					{
						auto addr = boost::asio::ip::make_address (ntcp2Host);
						if (addr.is_v6 ())
						{
							m_RouterInfo.AddNTCP2Address (
								m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, addr, ntcp2Port);
							added = true;
						}
					}
				}
				if (!added)
					m_RouterInfo.AddNTCP2Address (
						m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, ntcp2Port, i2p::data::RouterInfo::eV6);
			}
		}
		else
			m_RouterInfo.RemoveNTCP2Address (false);
		// SSU2
		bool ssu2;
		i2p::config::GetOption ("ssu2.enabled", ssu2);
		if (ssu2)
		{
			if (!foundSSU2)
			{
				uint16_t ssu2Port;
				i2p::config::GetOption ("ssu2.port", ssu2Port);
				if (!ssu2Port) ssu2Port = port;
				bool added = false;
				const bool ssu2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
				if (ssu2Published && ssu2Port && !m_ForcedFirewalled6.load (std::memory_order_relaxed))
				{
					std::string host;
					i2p::config::GetOption ("host", host);
					if (!host.empty ())
					{
						auto addr = boost::asio::ip::make_address (host);
						if (addr.is_v6 ())
						{
							m_RouterInfo.AddSSU2Address (
								m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, addr, ssu2Port);
							added = true;
						}
					}
				}
				if (!added)
					m_RouterInfo.AddSSU2Address (
						m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, ssu2Port, i2p::data::RouterInfo::eV6);
			}
		}
		else
			m_RouterInfo.RemoveSSU2Address (false);
		if (ntcp2 || ssu2) m_RouterInfo.EnableV6 ();
	}
	else
		m_RouterInfo.DisableV6 ();
	UpdateRouterInfoLocked ();
}

void RouterContext::SetSupportsV4 (bool supportsV4)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (supportsV4)
	{
		bool foundNTCP2 = false, foundSSU2 = false;
		uint16_t port = 0;
		auto addresses = m_RouterInfo.GetAddresses ();
		if (addresses)
		{
			for (auto & addr : *addresses)
			{
				if (addr && addr->IsV4 ())
				{
					switch (addr->transportStyle)
					{
					case i2p::data::RouterInfo::eTransportNTCP2: foundNTCP2 = true; break;
					case i2p::data::RouterInfo::eTransportSSU2: foundSSU2 = true; break;
					default:;
					}
				}
				if (addr && addr->port) port = static_cast<uint16_t> (addr->port);
			}
		}
		if (!port)
		{
			i2p::config::GetOption ("port", port);
			if (!port) port = SelectRandomPort ();
		}
		// NTCP2
		bool ntcp2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		if (ntcp2)
		{
			if (!foundNTCP2)
			{
				uint16_t ntcp2Port;
				i2p::config::GetOption ("ntcp2.port", ntcp2Port);
				if (!ntcp2Port) ntcp2Port = port;
				bool added = false;
				const bool ntcp2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2);
				if (ntcp2Published && ntcp2Port && !m_ForcedFirewalled4.load (std::memory_order_relaxed))
				{
					std::string host;
					i2p::config::GetOption ("host", host);
					if (!host.empty ())
					{
						auto addr = boost::asio::ip::make_address (host);
						if (addr.is_v4 ())
						{
							m_RouterInfo.AddNTCP2Address (
								m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, addr, ntcp2Port);
							added = true;
						}
					}
				}
				if (!added)
					m_RouterInfo.AddNTCP2Address (
						m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, ntcp2Port, i2p::data::RouterInfo::eV4);
			}
		}
		else
			m_RouterInfo.RemoveNTCP2Address (true);
		// SSU2
		bool ssu2;
		i2p::config::GetOption ("ssu2.enabled", ssu2);
		if (ssu2)
		{
			if (!foundSSU2)
			{
				uint16_t ssu2Port;
				i2p::config::GetOption ("ssu2.port", ssu2Port);
				if (!ssu2Port) ssu2Port = port;
				bool added = false;
				const bool ssu2Published = i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
				std::string host;
				i2p::config::GetOption ("host", host);
				if (ssu2Published && ssu2Port && !m_ForcedFirewalled4.load (std::memory_order_relaxed))
				{
					if (!host.empty ())
					{
						auto addr = boost::asio::ip::make_address (host);
						if (addr.is_v4 ())
						{
							m_RouterInfo.AddSSU2Address (
								m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, addr, ssu2Port);
							added = true;
						}
					}
				}
				if (!added)
					m_RouterInfo.AddSSU2Address (
						m_SSU2Keys->staticPublicKey, m_SSU2Keys->intro, ssu2Port, i2p::data::RouterInfo::eV4);
			}
		}
		else
			m_RouterInfo.RemoveSSU2Address (true);
		if (ntcp2 || ssu2) m_RouterInfo.EnableV4 ();
	}
	else
		m_RouterInfo.DisableV4 ();
	UpdateRouterInfoLocked ();
}

void RouterContext::SetSupportsMesh (bool supportsmesh, const boost::asio::ip::address_v6 & host)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	if (supportsmesh)
	{
		auto addresses = m_RouterInfo.GetAddresses ();
		if (!addresses) return;
		m_RouterInfo.EnableMesh ();
		if ((*addresses)[i2p::data::RouterInfo::eNTCP2V6MeshIdx]) return; // we have mesh address already
		uint16_t port = 0;
		i2p::config::GetOption ("ntcp2.port", port);
		if (!port) i2p::config::GetOption ("port", port);
		if (!port)
		{
			for (auto & addr : *addresses)
			{
				if (addr && addr->port)
				{
					port = static_cast<uint16_t> (addr->port);
					break;
				}
			}
		}
		if (!port) port = SelectRandomPort ();
		m_RouterInfo.AddNTCP2Address (m_NTCP2Keys->staticPublicKey, m_NTCP2Keys->iv, host, port);
	}
	else
		m_RouterInfo.DisableMesh ();
	UpdateRouterInfoLocked ();
}

void RouterContext::SetMTU (int mtu, bool v4)
{
	if (mtu < 1280 || mtu > 1500) return;
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	bool updated = false;
	for (auto & addr : *addresses)
	{
		if (addr && addr->ssu && ((v4 && addr->IsV4 ()) || (!v4 && addr->IsV6 ())) && addr->ssu->mtu != mtu)
		{
			addr->ssu->mtu = mtu;
			LogPrint (eLogDebug, "Router: MTU for ", v4 ? "ipv4" : "ipv6", " address ",
				i2p::util::net::FormatAddress (addr->host), " is set to ", mtu);
			updated = true;
		}
	}
	// The MTU controls the published "mtu" option and whether "pq" may
	// offer ML-KEM-768. Persist it now: Start() sets the MTU after the
	// last RouterInfo rebuild, so without this the first published RI
	// would still advertise the old (or absent) MTU.
	if (updated)
	{
		m_RouterInfo.InstallAddresses (std::move (addresses));
		UpdateRouterInfoLocked ();
	}
}

void RouterContext::UpdateNTCP2V6Address (const boost::asio::ip::address & host)
{
	std::lock_guard<std::mutex> l (m_RouterInfoMutex);
	auto addresses = m_RouterInfo.CloneAddresses ();
	if (!addresses) return;
	std::shared_ptr<i2p::data::RouterInfo::Address> addr;
	if (i2p::util::net::IsYggdrasilAddress (host)) // yggdrasil
		addr = (*addresses)[i2p::data::RouterInfo::eNTCP2V6MeshIdx];
	else if (host.is_v6 ())
		addr = (*addresses)[i2p::data::RouterInfo::eNTCP2V6Idx];
	if (addr && addr->IsPublishedNTCP2 () && addr->host != host)
	{
		addr->host = host;
		m_RouterInfo.InstallAddresses (std::move (addresses));
		UpdateRouterInfoLocked ();
	}
}

void RouterContext::UpdateStats ()
{
	if (m_IsFloodfill.load (std::memory_order_relaxed))
	{
		// Update the properties under the same mutex used by CreateBuffer();
		// otherwise a transport-thread address update can serialize a map
		// while these properties are being inserted.
		std::lock_guard<std::mutex> l (m_RouterInfoMutex);
		if (!IsFloodfill ()) return; // Demoted while waiting.
		m_RouterInfo.SetProperty (
			i2p::data::ROUTER_INFO_PROPERTY_LEASESETS, std::to_string (i2p::data::netdb.GetNumLeaseSets ()));
		m_RouterInfo.SetProperty (
			i2p::data::ROUTER_INFO_PROPERTY_ROUTERS, std::to_string (i2p::data::netdb.GetNumRouters ()));
		UpdateRouterInfoLocked ();
	}
}

void RouterContext::UpdateTimestamp (uint64_t ts)
{
	if (ts > m_LastUpdateTime.load (std::memory_order_relaxed) + ROUTER_INFO_UPDATE_INTERVAL) UpdateRouterInfo ();
}

bool RouterContext::Load ()
{
	// Derive the public half with the configured provider before
	// installing a stored pair or advertising it to peers.
	auto validatePair = [] (const uint8_t * secret, const uint8_t * published)
	{
		i2p::crypto::X25519Keys pair (secret, published);
		if (!published || !pair.HasPrivateKey ()) throw std::runtime_error ("Router: invalid stored encryption key");
		return pair;
	};
	using Slot = i2p::data::RouterPersistentFile;
	const auto reader = i2p::data::GetRouterPersistenceReader ();
	bool requireStorage = false, requireSigner = false;
	i2p::config::GetOption ("privsep.routerstorage", requireStorage);
	i2p::config::GetOption ("privsep.routersigner", requireSigner);
	// A configured isolation mode must not fall through to direct reads.
	if (!reader && (requireStorage || requireSigner || m_RouterSigner))
		throw std::runtime_error ("Router: delegated router storage reader unavailable");
	const auto load = [&] (Slot file, std::span<uint8_t> output) -> size_t
	{
		if (reader)
		{
			const auto size = reader (file, output);
			if (!size || (!output.empty () && *size > output.size ()))
				throw std::runtime_error ("Router: delegated storage read failed");
			return *size;
		}
		const auto path = i2p::fs::DataDirPath (i2p::data::RouterPersistentFileName (file));
		if (output.empty ())
			return std::filesystem::symlink_status (path).type () != std::filesystem::file_type::not_found;
		return i2p::fs::ReadRouterKeyFile (path, output);
	};
	auto loadTransport = [&]<typename Record> (
		Slot file, std::unique_ptr<Record> & installed, std::unique_ptr<const i2p::crypto::X25519Keys> & agreement)
	{
		auto record = std::make_unique<Record> ();
		auto wipe = i2p::modern::ScopeExit (
			[&]
			{
				if (record) OPENSSL_cleanse (record.get (), sizeof (Record));
			});
		const auto size = load (file, { reinterpret_cast<uint8_t *> (record.get ()), sizeof (Record) });
		std::unique_ptr<const i2p::crypto::X25519Keys> verified;
		if (size)
		{
			if (size != sizeof (Record)) throw std::runtime_error ("Router: invalid transport key length");
			verified = std::make_unique<const i2p::crypto::X25519Keys> (
				validatePair (record->staticPrivateKey, record->staticPublicKey));
		}
		std::lock_guard lock (m_StaticKeysMutex);
		// Handshakes can still hold references to the original pair.
		if (installed)
		{
			if (!agreement || !size || CRYPTO_memcmp (installed.get (), record.get (), sizeof (Record)))
				throw std::runtime_error ("Router: transport keys changed across restart");
		}
		else if (size)
		{
			// Keep the verified import. A second import during the
			// first handshake could fail after publication.
			agreement = std::move (verified);
			installed = std::move (record);
		}
	};
	if (!m_RouterSigner)
	{
		std::vector<uint8_t> bytes (65536);
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		const auto len = load (Slot::RouterKeys, bytes);
		if (!len)
		{
			{
				std::lock_guard lock (m_StaticKeysMutex);
				if (m_NTCP2Keys || m_SSU2Keys || m_Keys.GetPublic ())
					throw std::runtime_error ("Router: identity disappeared across restart");
			}
			for (const auto file : { Slot::RouterInfo, Slot::NTCP2Keys, Slot::SSU2Keys })
			{
				if (load (file, { })) throw std::runtime_error ("Router: missing identity in existing data directory");
			}
			return false;
		}
		if (len == sizeof (i2p::data::Keys))
		{
			i2p::data::Keys legacy { };
			auto clear = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (&legacy, sizeof (legacy)); });
			std::memcpy (&legacy, bytes.data (), sizeof (legacy));
			m_Keys = legacy;
		}
		else if (m_Keys.FromBuffer (bytes.data (), len) != len)
			throw std::runtime_error ("Router: malformed identity file");
		if (!m_Keys.GetPublic () || m_Keys.IsOfflineSignature () || m_Keys.GetB33OfflineKeys ().GetLen ())
			throw std::runtime_error ("Router: invalid local identity");

		// A size match alone cannot authorize legacy migration.
		// Require the installed signing provider to verify the pair.
		constexpr uint8_t probe[] = "openi2pd router key consistency";
		std::vector<uint8_t> signature (m_Keys.GetSignatureLen ());
		if (signature.empty () || !m_Keys.SignVerified (probe, signature))
			throw std::runtime_error ("Router: invalid stored signing key");
		const auto type = m_Keys.GetPublic ()->GetCryptoKeyType ();
		if (type >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			&& type <= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD)
			validatePair (m_Keys.GetPrivateKey (), m_Keys.GetPublic ()->GetEncryptionPublicKey ());
	}
	if (!m_Keys.GetPublic ()) throw std::runtime_error ("Router: missing public identity");
	loadTransport (Slot::NTCP2Keys, m_NTCP2Keys, m_NTCP2StaticKeys);
	loadTransport (Slot::SSU2Keys, m_SSU2Keys, m_SSU2StaticKeys);
	std::shared_ptr<const i2p::data::IdentityEx> oldIdentity;
	if (m_Keys.GetPublic ()->GetSigningKeyType () == i2p::data::SIGNING_KEY_TYPE_DSA_SHA1
		|| m_Keys.GetPublic ()->GetCryptoKeyType () == i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)
	{
		// update keys
		LogPrint (eLogInfo, "Router: router keys are obsolete. Creating new");
		oldIdentity = m_Keys.GetPublic ();
		m_Keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		SaveKeys ();
	}
	// Both constructors verify the RouterInfo signature. Only a
	// direct backend may open a pathname here.
	std::optional<i2p::data::RouterInfo> routerInfo;
	if (!reader)
		routerInfo.emplace (i2p::fs::DataDirPath (ROUTER_INFO));
	else
	{
		std::array<uint8_t, i2p::data::MAX_RI_BUFFER_SIZE> bytes { };
		const auto len = load (Slot::RouterInfo, bytes);
		if (len) routerInfo.emplace (bytes.data (), len);
	}
	// Rebuild the first delegated descriptor with current transport
	// settings. Never import an earlier SSU2 advertisement.
	const auto expected = oldIdentity ? oldIdentity : GetIdentity ();
	// Read time evidence before rebuilding the descriptor, including
	// when the signer owns the key. Never trust a file mtime.
	if (routerInfo && !routerInfo->IsUnreachable () && routerInfo->GetIdentity () && expected
		&& routerInfo->GetIdentHash () == expected->GetIdentHash ())
		m_PreviousPublicationMs.store (routerInfo->GetTimestamp ());
	auto restore = [&] () -> bool
	{
		if (m_RouterSigner || !routerInfo || !expected || routerInfo->IsUnreachable () || !routerInfo->GetIdentity ()
			|| routerInfo->GetIdentHash () != expected->GetIdentHash ())
			return false;
		// Load can sign and persist the restored snapshot before InitTransports
		// reconciles addresses. Rebuild stale public endpoints and introducers
		// with the loaded keys if the operator has withdrawn publication.
		using RI = i2p::data::RouterInfo;
		if ((routerInfo->IsPublishedOn (RI::eNTCP2V4 | RI::eNTCP2V6)
				 && !i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2))
			|| (routerInfo->IsReachableBy (RI::eSSU2V4 | RI::eSSU2V6)
				&& !i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2)))
			return false;
		std::lock_guard<std::mutex> l (m_RouterInfoMutex);
		m_RouterInfo.SetRouterIdentity (expected);
		if (!m_RouterInfo.Update (routerInfo->GetBuffer (), routerInfo->GetBufferLen ())) return false;
		if (oldIdentity) m_RouterInfo.SetRouterIdentity (GetIdentity ()); // from new keys
		m_IsFloodfill.store (m_RouterInfo.IsDeclaredFloodfill (), std::memory_order_relaxed);
		m_RouterInfo.SetProperty ("router.version", I2P_VERSION);
		m_RouterInfo.DeleteProperty ("coreVersion"); // drop retired property before re-signing
		// The cached descriptor cannot authorize a new membership.
		// Startup must verify the configured name and installed pair.
		m_RouterInfo.DeleteProperty (i2p::data::ROUTER_INFO_PROPERTY_FAMILY);
		m_RouterInfo.DeleteProperty (i2p::data::ROUTER_INFO_PROPERTY_FAMILY_SIG);
		m_RouterInfo.DeleteProperty ("family.key");
		return true;
	};
	if (!restore ())
	{
		if (!m_RouterSigner) LogPrint (eLogWarning, "Router: rebuilding cached RouterInfo");
		NewRouterInfo ();
	}

	if (IsUnreachable ())
		SetReachable (true, true); // we assume reachable until we discover firewall through peer tests

	bool updated = false;
	// update NTCP2 keys in RouterInfo
	bool ntcp2;
	i2p::config::GetOption ("ntcp2.enabled", ntcp2);
	bool ygg;
	i2p::config::GetOption ("meshnets.yggdrasil", ygg);
	if (ntcp2 || ygg)
	{
		if (!m_NTCP2Keys) NewNTCP2Keys (); // create new NTCP2 keys
		UpdateNTCP2Keys ();
		updated = true;
	}
	// update SSU2 keys in RouterInfo
	bool ssu2;
	i2p::config::GetOption ("ssu2.enabled", ssu2);
	if (ssu2)
	{
		if (!m_SSU2Keys) NewSSU2Keys (); // create new SSU2 keys
		UpdateSSU2Keys ();
		updated = true;
	}
	{
		std::lock_guard<std::mutex> l (m_RouterInfoMutex);
		if (m_RouterInfo.UpdateCongestion (i2p::data::RouterInfo::eLowCongestion)) updated = true;
		if (updated) UpdateRouterInfoLocked ();
	}

	return true;
}

void RouterContext::SaveKeys ()
{
	// Preserve the exact existing key serialization; only IO authority
	// changes.
	std::vector<uint8_t> buffer (m_Keys.GetFullLen ());
	if (m_RouterSigner || buffer.empty () || m_Keys.ToBuffer (buffer.data (), buffer.size ()) != buffer.size ())
	{
		if (!buffer.empty ()) OPENSSL_cleanse (buffer.data (), buffer.size ());
		throw std::runtime_error ("Router: invalid local key export");
	}
	auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (buffer.data (), buffer.size ()); });
	const bool saved = m_Persistence->fixed.Write (i2p::data::RouterPersistentFile::RouterKeys, buffer);
	if (!saved) throw std::runtime_error ("Router: identity key persistence failed");
}

std::shared_ptr<i2p::tunnel::TunnelPool> RouterContext::GetTunnelPool () const
{
	return i2p::tunnel::tunnels.GetExploratoryPool ();
}

int RouterContext::GetCongestionLevel (bool longTerm) const
{
	return std::max (
		i2p::tunnel::tunnels.GetCongestionLevel (), i2p::transport::transports.GetCongestionLevel (longTerm));
}

void RouterContext::HandleI2NPMessage (const uint8_t * buf, size_t len)
{
	auto msg = CreateI2NPMessage (buf, GetI2NPMessageLength (buf, len));
	if (msg)
	{
		msg->fromClove = true;
		// The enclosing garlic's tunnel pointer is not visible here; the
		// decrypt entry point recorded it for the duration of this call.
		msg->fromTunnel = g_IncomingGarlicFromTunnel;
		if (!msg->fromTunnel)
		{
			msg->immediateTransport = g_IncomingGarlicTransport;
			msg->directPeer = g_IncomingGarlicPeer;
		}
	}
	else
	{
		static I2NPDropCounter cloveAllocationDrops;
		if (cloveAllocationDrops.Record ())
			LogPrint (eLogError, "Router: Can't allocate a clove message of ", len, " bytes (",
				cloveAllocationDrops.GetCount (), " dropped)");
		return;
	}
	i2p::HandleI2NPMessage (msg);
}

bool RouterContext::HandleCloveI2NPMessage (I2NPMessageType typeID, const uint8_t * payload, size_t len, uint32_t msgID,
	i2p::garlic::ECIESX25519AEADRatchetSession * /* from */)
{
	// A garlic clove must not carry another garlic message. Rejecting it
	// before allocation stops recursive garlic processing and bounds the
	// clove dispatch path.
	if (typeID == eI2NPGarlic)
	{
		static I2NPDropCounter nestedGarlicDrops;
		if (nestedGarlicDrops.Record ())
			LogPrint (eLogWarning, "Router: Nested garlic clove rejected (", nestedGarlicDrops.GetCount (),
				" such cloves)");
		return false;
	}
	if (typeID == eI2NPTunnelTest)
	{
		// TunnelTest payloads carry msgID and timestamp; a garlic clove can
		// be shorter than the fixed offsets and the generic clove header does
		// not guarantee the payload length.
		if (!payload || len != TUNNEL_TEST_SIZE) return false;
		// try tunnel test
		auto pool = GetTunnelPool ();
		return pool
			&& pool->ProcessTunnelTest (
				bufbe32toh (payload + TUNNEL_TEST_MSGID_OFFSET), bufbe64toh (payload + TUNNEL_TEST_TIMESTAMP_OFFSET));
	}
	auto msg = CreateI2NPMessage (typeID, payload, len, msgID);
	if (!msg)
	{
		static I2NPDropCounter cloveAllocationDrops;
		if (cloveAllocationDrops.Record ())
			LogPrint (eLogError, "Router: Can't allocate clove message type ", (int)typeID, " of ", len, " bytes (",
				cloveAllocationDrops.GetCount (), " dropped)");
		return false;
	}
	msg->fromClove = true;
	msg->fromTunnel = g_IncomingGarlicFromTunnel;
	if (!msg->fromTunnel)
	{
		msg->immediateTransport = g_IncomingGarlicTransport;
		msg->directPeer = g_IncomingGarlicPeer;
	}
	i2p::HandleI2NPMessage (msg);
	return true;
}

void RouterContext::ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg)
{
	auto service = m_Service.Load (std::memory_order_acquire);
	if (service)
		boost::asio::post (service->GetService (), std::bind (&RouterContext::PostGarlicMessage, this, msg));
	else
		LogPrint (eLogError, "Router: service is NULL");
}

void RouterContext::PostGarlicMessage (std::shared_ptr<I2NPMessage> msg)
{
	const size_t payloadLength = msg && msg->GetLength () >= I2NP_HEADER_SIZE ? msg->GetPayloadLength () : 0;
	if (payloadLength < 4)
	{
		LogPrint (eLogWarning, "Router: garlic message is shorter than its length prefix");
		return;
	}
	uint8_t * buf = msg->GetPayload ();
	const uint32_t len = bufbe32toh (buf);
	if (len < 8 || len > payloadLength - 4)
	{
		LogPrint (eLogWarning, "Router: garlic message length ", len, " exceeds payload length ", payloadLength - 4);
		return;
	}
	buf += 4;
	// Publish the enclosing garlic's delivery path for the clove callbacks
	// below. Direct transport garlic has no InboundTunnel; a
	// tunnel-delivered one is marked so a clove cannot be mistaken for a
	// direct message. Nested garlic cloves are rejected by
	// HandleCloveI2NPMessage; keep the origin marker correct for every
	// permitted clove type.
	const bool previousOrigin = g_IncomingGarlicFromTunnel;
	const auto previousTransport = g_IncomingGarlicTransport;
	const auto previousPeer = g_IncomingGarlicPeer;
	g_IncomingGarlicFromTunnel = msg->from != nullptr || msg->fromTunnel;
	if (g_IncomingGarlicFromTunnel)
	{
		g_IncomingGarlicTransport.reset ();
		g_IncomingGarlicPeer.reset ();
	}
	else if (msg->directPeer)
	{
		g_IncomingGarlicTransport = msg->immediateTransport;
		g_IncomingGarlicPeer = msg->directPeer;
	}
	auto restoreOrigin = i2p::modern::ScopeExit (
		[&]
		{
			g_IncomingGarlicFromTunnel = previousOrigin;
			g_IncomingGarlicTransport = previousTransport;
			g_IncomingGarlicPeer = previousPeer;
		});
	if (!HandleECIESx25519TagMessage (buf, len)) // try tag first
	{
		// then Noise_N one-time decryption
		if (m_ECIESSession)
			m_ECIESSession->HandleNextMessage (buf, len);
		else
			LogPrint (eLogError, "Router: Session is not set for ECIES router");
	}
}

void RouterContext::ProcessDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg)
{
	auto service = m_Service.Load (std::memory_order_acquire);
	if (service)
		boost::asio::post (service->GetService (), std::bind (&RouterContext::PostDeliveryStatusMessage, this, msg));
	else
		LogPrint (eLogError, "Router: service is NULL");
}

void RouterContext::PostDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg)
{
	// Java DeliveryStatusMessage is exactly msgID (4) + timestamp (8). A
	// different length means the layout is not the one this handler reads.
	if (!msg || msg->GetLength () < I2NP_HEADER_SIZE || !IsValidDeliveryStatusPayload (msg->GetPayloadLength ()))
	{
		static I2NPDropCounter badDeliveryStatus;
		if (badDeliveryStatus.Record ())
			LogPrint (eLogWarning, "Router: DeliveryStatus message is not ", DELIVERY_STATUS_SIZE, " bytes (",
				badDeliveryStatus.GetCount (), " such messages)");
		return;
	}
	const auto token = bufbe32toh (msg->GetPayload () + DELIVERY_STATUS_MSGID_OFFSET);
	if (token && m_PublishAttempt && m_PublishAttempt->replyToken == token)
	{
		LogPrint (eLogInfo, "Router: Publication acknowledged");
		++m_Acknowledged;
		m_PublishExcluded.clear ();
		auto acknowledged = std::exchange (m_PublishAttempt, nullptr);
		SchedulePublish ();
		if (!m_VerifiedStartup && m_VerifyTimer && acknowledged->snapshot && GetUptime () < 90 * 60 && !IsHidden ()
			&& !IsLimitedConnectivity ())
		{
			m_Verification = std::move (acknowledged);
			m_VerifyPending.store (true);
			ScheduleVerification (std::chrono::milliseconds (18000 + i2p::crypto::RandomBelow (8001)));
		}
	}
	else
		i2p::garlic::GarlicDestination::ProcessDeliveryStatusMessage (msg);
}

std::shared_ptr<const void> RouterContext::ReplyKeyGeneration () const
{
	// Stop withdraws this token before draining the service or clearing
	// tags. Never take the lifecycle mutex while publishing a reply key.
	return m_Service.Load (std::memory_order_acquire);
}

bool RouterContext::SubmitECIESx25519Key (const uint8_t * key, uint64_t tag)
{
	auto run = ReplyKeyGeneration ();
	return run && AddECIESx25519Key (key, tag, run);
}

bool RouterContext::SubmitSessionKey (const uint8_t * key, const uint8_t * tag)
{
	auto run = ReplyKeyGeneration ();
	return run && AddSessionKey (key, tag, run);
}

uint32_t RouterContext::GetUptime () const
{
	return static_cast<uint32_t> (i2p::util::GetMonotonicSeconds () - m_StartupTime.load (std::memory_order_relaxed));
}

bool RouterContext::Decrypt (
	const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType /* preferredCrypto */) const
{
	return m_Decryptor ? m_Decryptor->Decrypt (encrypted, data) : false;
}

bool RouterContext::DecryptTunnelBuildRecord (
	const uint8_t * encrypted, uint8_t * data, i2p::crypto::NoiseSymmetricState & noiseState)
{
	return DecryptECIESTunnelBuildRecord (encrypted, data, ECIES_BUILD_REQUEST_RECORD_CLEAR_TEXT_SIZE, noiseState);
}

bool RouterContext::DecryptECIESTunnelBuildRecord (
	const uint8_t * encrypted, uint8_t * data, size_t clearTextSize, i2p::crypto::NoiseSymmetricState & noiseState)
{
	// The caller owns this scratch state; never share it between
	// concurrent build records arriving on different transport threads.
	if (!encrypted || !data || !m_TunnelDecryptor) return false;
	noiseState = m_InitialNoiseState;
	noiseState.MixHash (encrypted, 32); // h = SHA256(h || sepk)
	uint8_t sharedSecret[32] {};
	const i2p::ScopedByteCleanse secret (sharedSecret);
	if (!m_TunnelDecryptor->Decrypt (encrypted, sharedSecret))
	{
		LogPrint (eLogWarning, "Router: Incorrect ephemeral public key");
		return false;
	}
	if (!noiseState.MixKey (sharedSecret)) return false;
	secret.Clear ();
	encrypted += 32;
	uint8_t nonce[12] {};
	if (!i2p::crypto::AEADChaCha20Poly1305 (encrypted, clearTextSize, noiseState.m_H, 32, noiseState.m_CK + 32, nonce,
			data, clearTextSize, false)) // decrypt
	{
		LogPrint (eLogWarning, "Router: Tunnel record AEAD decryption failed");
		return false;
	}
	noiseState.MixHash (encrypted, clearTextSize + 16); // h = SHA256(h || ciphertext)
	return true;
}

bool RouterContext::DecryptTunnelShortRequestRecord (
	const uint8_t * encrypted, uint8_t * data, i2p::crypto::NoiseSymmetricState & noiseState)
{
	return DecryptECIESTunnelBuildRecord (encrypted, data, SHORT_REQUEST_RECORD_CLEAR_TEXT_SIZE, noiseState);
}

const i2p::crypto::X25519Keys & RouterContext::GetNTCP2StaticKeys ()
{
	std::call_once (m_NTCP2KeysOnce, &RouterContext::NewNTCP2Keys, this);
	return *m_NTCP2StaticKeys;
}

const i2p::crypto::X25519Keys & RouterContext::GetSSU2StaticKeys ()
{
	std::call_once (m_SSU2KeysOnce, &RouterContext::NewSSU2Keys, this);
	return *m_SSU2StaticKeys;
}

void RouterContext::ScheduleInitialPublish ()
{
	if (m_PublishTimer)
	{
		m_PublishTimer->expires_after (std::chrono::seconds (ROUTER_INFO_INITIAL_PUBLISH_INTERVAL));
		m_PublishTimer->async_wait (std::bind (&RouterContext::HandleInitialPublishTimer, this, std::placeholders::_1));
	}
	else
		LogPrint (eLogError, "Router: Publish timer is NULL");
}

void RouterContext::HandleInitialPublishTimer (const boost::system::error_code & ecode)
{
	if (ecode != boost::asio::error::operation_aborted)
	{
		if (m_RouterInfo.IsReachableBy (i2p::data::RouterInfo::eAllTransports))
		{
			UpdateCongestion ();
			HandlePublishTimer (ecode);
		}
		else
		{
			UpdateTimestamp (i2p::util::GetSecondsSinceEpoch ());
			ScheduleInitialPublish ();
		}
	}
}

void RouterContext::SchedulePublish ()
{
	if (m_PublishTimer)
	{
		m_PublishTimer->cancel ();
		m_PublishTimer->expires_after (
			std::chrono::seconds (ROUTER_INFO_PUBLISH_INTERVAL + GetRng () () % ROUTER_INFO_PUBLISH_INTERVAL_VARIANCE));
		m_PublishTimer->async_wait (std::bind (&RouterContext::HandlePublishTimer, this, std::placeholders::_1));
	}
	else
		LogPrint (eLogError, "Router: Publish timer is NULL");
}

void RouterContext::HandlePublishTimer (const boost::system::error_code & ecode)
{
	if (ecode != boost::asio::error::operation_aborted)
	{
		UpdateTimestamp (i2p::util::GetSecondsSinceEpoch ());
		if (!m_IsHiddenMode.load (std::memory_order_relaxed) && !IsLimitedConnectivity ())
		{
			m_PublishExcluded.clear ();
			m_PublishAttempt.reset ();
			if (IsFloodfill ())
			{
				UpdateStats (); // for floodfill
				m_PublishExcluded.insert (i2p::context.GetIdentHash ()); // don't publish to ourselves
			}
			SchedulePublishResend (Publish ());
		}
		else
			SchedulePublish ();
	}
}

uint64_t RouterContext::Publish ()
{
	// Even an offline retry supersedes any previous confirmation.
	RetireVerification ();
	m_PublishAttempt = std::make_shared<PublishAttempt> (PublishAttempt { *this });
	if (!i2p::transport::transports.IsOnline ()) return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
	if (m_PublishExcluded.size () > ROUTER_INFO_MAX_PUBLISH_EXCLUDED_FLOODFILLS)
	{
		LogPrint (eLogError, "Router: Couldn't publish our RouterInfo to ", ROUTER_INFO_MAX_PUBLISH_EXCLUDED_FLOODFILLS,
			" closest routers. Try again");
		m_PublishExcluded.clear ();
		UpdateTimestamp (i2p::util::GetSecondsSinceEpoch ());
	}

	uint64_t publishConfirmationTimeout = ROUTER_INFO_CONFIRMATION_TIMEOUT;
	auto floodfill = i2p::data::netdb.GetClosestFloodfill (i2p::context.GetIdentHash (), m_PublishExcluded);
	if (floodfill)
	{
		// Zero omits the reply instructions from a DatabaseStore.
		const uint32_t replyToken = 1U + i2p::crypto::RandomBelow (UINT32_MAX);
		auto snapshot = GetRouterInfoSnapshot ();
		if (!snapshot || snapshot->IsUnreachable () || !snapshot->GetRouterIdentity ())
			return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
		m_PublishAttempt->snapshot = snapshot;
		m_PublishAttempt->recipient = floodfill->GetIdentHash ();
		LogPrint (eLogInfo, "Router: Publishing our RouterInfo to ",
			i2p::data::GetIdentHashAbbreviation (floodfill->GetIdentHash ()));
		// SendMessage may open a fresh connection after dispatch. A peer
		// record cannot grant permission to bypass the current route policy.
		if (!IsLimitedConnectivity () && !i2p::transport::transports.RoutesRestricted ()
			&& floodfill->IsReachableFrom (i2p::context.GetRouterInfo ()))
		{
			// send directly
			auto msg = CreateDatabaseStoreMsg (snapshot, replyToken);
			if (!msg) return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
			msg->onDrop = MakePublishDrop ();
			if (!i2p::transport::transports.SendMessage (floodfill->GetIdentHash (), msg).valid ())
				return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
		}
		else
		{
			// otherwise through exploratory
			auto exploratoryPool = i2p::tunnel::tunnels.GetExploratoryPool ();
			auto outbound = exploratoryPool
				? exploratoryPool->GetNextOutboundTunnel (nullptr, floodfill->GetCompatibleTransports (false))
				: nullptr;
			auto inbound = exploratoryPool
				? exploratoryPool->GetNextInboundTunnel (nullptr, floodfill->GetCompatibleTransports (true))
				: nullptr;
			if (inbound && outbound)
			{
				// encrypt for floodfill
				auto msg = CreateDatabaseStoreMsg (snapshot, replyToken, inbound);
				if (!msg) return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
				msg = i2p::data::WrapForFloodfill (floodfill, std::move (msg));
				if (!msg) return ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
				msg->onDrop = MakePublishDrop ();
				outbound->SendTunnelDataMsgTo (floodfill->GetIdentHash (), 0, msg);
				publishConfirmationTimeout += inbound->LatencyIsKnown ()
					? (uint64_t)(inbound->GetMeanLatency ()) / 1000LL
					: inbound->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
				publishConfirmationTimeout += outbound->LatencyIsKnown ()
					? (uint64_t)(outbound->GetMeanLatency ()) / 1000LL
					: outbound->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
			}
			else
			{
				publishConfirmationTimeout = ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
				LogPrint (eLogWarning, "Router: Can't publish our RouterInfo. No tunnels. Try again in ",
					publishConfirmationTimeout, " milliseconds");
				return publishConfirmationTimeout;
			}
		}
		m_PublishExcluded.insert (floodfill->GetIdentHash ());
		m_PublishAttempt->replyToken = replyToken;
	}
	else
	{
		publishConfirmationTimeout = ROUTER_INFO_INITIAL_PUBLISH_INTERVAL * 1000LL;
		LogPrint (eLogWarning, "Router: Can't find floodfill to publish our RouterInfo");
	}
	return publishConfirmationTimeout;
}

RouterContext::PublicationStats RouterContext::GetPublicationStats () const
{
	return { m_Acknowledged.load (), m_Verified.load (), m_VerifyUnavailable.load (), m_VerifyTimeouts.load (),
		m_VerifyResends.load (), m_VerifyPending.load () };
}

void RouterContext::RetireVerification ()
{
	m_Receipt.Store (nullptr);
	m_Verification.reset ();
	m_VerifyPending.store (false);
}

void RouterContext::ScheduleVerification (std::chrono::milliseconds delay)
{
	m_VerifyTimer->expires_after (delay);
	std::weak_ptr<PublishAttempt> authority = m_Verification;
	m_VerifyTimer->async_wait (
		[authority] (const boost::system::error_code & ec)
		{
			if (!ec)
				if (auto attempt = authority.lock ()) attempt->owner.VerifyPublication (attempt);
		});
}

void RouterContext::VerifyPublication (const std::shared_ptr<PublishAttempt> & attempt)
{
	if (m_Verification != attempt || !m_Service.Load ()) return;
	// A rebuild can replace the signed bytes in the same millisecond.
	const auto current = CopyRouterInfoBuffer ();
	if (!current || !attempt->snapshot || current->GetBufferLen () != attempt->snapshot->GetBufferLen ()
		|| std::memcmp (current->data (), attempt->snapshot->GetBuffer (), current->GetBufferLen ()) || IsHidden ()
		|| IsLimitedConnectivity () || !transport::transports.IsOnline ())
	{
		RetireVerification ();
		return;
	}
	if (const auto receipt = m_Receipt.Exchange (nullptr))
	{
		if (receipt->observed.load ())
		{
			++m_Verified;
			m_VerifiedStartup = true;
		}
		else
		{
			++m_VerifyTimeouts;
			// A single redundant copy, without arming another
			// confirmation chain or disturbing the normal timer.
			if (SendVerification (*attempt, true)) ++m_VerifyResends;
		}
	}
	else if (SendVerification (*attempt, false))
		return;
	else
		++m_VerifyUnavailable;
	RetireVerification ();
}

bool RouterContext::SendVerification (PublishAttempt & attempt, bool resend)
{
	const auto & key = attempt.snapshot->GetIdentHash ();
	std::unordered_set<data::IdentHash> excluded { key, attempt.recipient };
	if (resend) excluded.insert (attempt.verifier);
	const auto peer = data::netdb.GetClosestFloodfill (key, excluded);
	const auto pool = tunnel::tunnels.GetExploratoryPool ();
	if (!peer || !pool || excluded.contains (peer->GetIdentHash ())) return false;
	auto outbound = pool->GetNextOutboundTunnel (nullptr, peer->GetCompatibleTransports (false));
	if (!outbound || !outbound->GetNumHops ()) return false;
	std::shared_ptr<I2NPMessage> message;
	std::shared_ptr<VerificationReceipt> receipt;
	if (resend)
		message = CreateDatabaseStoreMsg (attempt.snapshot, 0);
	else
	{
		auto inbound = pool->GetNextInboundTunnel (nullptr, peer->GetCompatibleTransports (true));
		if (!inbound || !inbound->GetNumHops () || !inbound->GetNextTunnelID ()) return false;
		message = CreateRouterInfoDatabaseLookupMsg (key, inbound->GetNextIdentHash (), inbound->GetNextTunnelID ());
		attempt.verifier = peer->GetIdentHash ();
		receipt = std::make_shared<VerificationReceipt> ();
		receipt->path = inbound;
		receipt->snapshot = attempt.snapshot;
	}
	if (!message) return false;
	message = data::WrapForFloodfill (peer, std::move (message));
	if (!message) return false;
	if (receipt)
	{
		constexpr auto wait = std::chrono::seconds (15);
		receipt->deadline = std::chrono::steady_clock::now () + wait;
		ScheduleVerification (wait);
		m_Receipt.Store (std::move (receipt));
	}
	outbound->SendTunnelDataMsgTo (peer->GetIdentHash (), 0, message);
	return true;
}

void RouterContext::ObservePublication (const I2NPMessage & message)
{
	// A DSM does not authenticate the responding floodfill. Bind
	// evidence to the requested tunnel, signed identity and window.
	// NetDb borrows no attempt, timer or router executor.
	const auto receipt = m_Receipt.Load ();
	if (!receipt || !message.from || message.fromClove || message.from != receipt->path.lock ()
		|| receipt->observed.load () || std::chrono::steady_clock::now () >= receipt->deadline)
		return;
	const auto len = message.GetPayloadLength ();
	const auto * buf = message.GetPayload ();
	if (len < DATABASE_STORE_HEADER_SIZE + 2 || (buf[DATABASE_STORE_TYPE_OFFSET] & DATABASE_STORE_TYPE_MASK)
		|| bufbe32toh (buf + DATABASE_STORE_REPLY_TOKEN_OFFSET)
		|| data::IdentHash (buf + DATABASE_STORE_KEY_OFFSET) != receipt->snapshot->GetIdentHash ())
		return;
	const size_t size = bufbe16toh (buf + DATABASE_STORE_HEADER_SIZE);
	if (!size || size > data::MAX_RI_BUFFER_SIZE || size != len - DATABASE_STORE_HEADER_SIZE - 2) return;
	uint8_t raw[data::MAX_RI_BUFFER_SIZE];
	data::GzipInflator inflator;
	size_t bytes = 0;
	if (!inflator.InflateChecked (buf + DATABASE_STORE_HEADER_SIZE + 2, size, raw, sizeof (raw), bytes) || !bytes)
		return;
	const auto identitySize = receipt->snapshot->GetRouterIdentity ()->GetFullLen ();
	if (bytes <= identitySize || std::memcmp (raw, receipt->snapshot->GetBuffer (), identitySize)) return;
	const data::RouterInfo candidate (raw, bytes);
	if (candidate.IsUnreachable () || !candidate.GetRouterIdentity ()
		|| candidate.GetIdentHash () != receipt->snapshot->GetIdentHash ()
		|| candidate.GetTimestamp () < receipt->snapshot->GetTimestamp ()
		|| candidate.GetTimestamp () > util::GetMillisecondsSinceEpoch () + 2 * 60 * 1000)
		return;
	if (candidate.GetTimestamp () == receipt->snapshot->GetTimestamp ()
		&& (bytes != receipt->snapshot->GetBufferLen () || std::memcmp (raw, receipt->snapshot->GetBuffer (), bytes)))
		return;
	if (std::chrono::steady_clock::now () < receipt->deadline) receipt->observed.store (true);
}

std::function<void ()> RouterContext::MakePublishDrop () const
{
	// A transport can return a drop after confirmation or restart.
	// Never look up a successor executor from a transport thread.
	const std::weak_ptr<RouterService> service = m_Service.Load (std::memory_order_acquire);
	const std::weak_ptr<PublishAttempt> attempt = m_PublishAttempt;
	return [service, attempt]
	{
		if (auto run = service.lock (); run && !attempt.expired ())
			boost::asio::post (run->GetService (), [attempt] { RetryPublish (attempt); });
	};
}

void RouterContext::SchedulePublishResend (uint64_t publishConfirmationTimeout)
{
	if (m_PublishTimer)
	{
		m_PublishTimer->cancel ();
		m_PublishTimer->expires_after (std::chrono::milliseconds (publishConfirmationTimeout));
		const std::weak_ptr<PublishAttempt> attempt = m_PublishAttempt;
		m_PublishTimer->async_wait (
			[attempt] (const boost::system::error_code & error)
			{
				if (!error) RetryPublish (attempt);
			});
	}
	else
		LogPrint (eLogError, "Router: Publish timer is NULL");
}

void RouterContext::RetryPublish (const std::weak_ptr<PublishAttempt> & attempt)
{
	const auto current = attempt.lock ();
	if (!current) return;
	auto & owner = current->owner;
	if (owner.m_PublishAttempt != current || !owner.m_Service.Load ()) return;
	owner.m_PublishAttempt.reset ();
	owner.UpdateTimestamp (i2p::util::GetSecondsSinceEpoch ());
	owner.SchedulePublishResend (owner.Publish ());
}

void RouterContext::ScheduleCongestionUpdate ()
{
	if (m_CongestionUpdateTimer)
	{
		m_CongestionUpdateTimer->cancel ();
		m_CongestionUpdateTimer->expires_after (std::chrono::seconds (
			ROUTER_INFO_CONGESTION_UPDATE_INTERVAL + GetRng () () % ROUTER_INFO_CONGESTION_UPDATE_INTERVAL_VARIANCE));
		m_CongestionUpdateTimer->async_wait (
			std::bind (&RouterContext::HandleCongestionUpdateTimer, this, std::placeholders::_1));
	}
	else
		LogPrint (eLogError, "Router: Congestion update timer is NULL");
}

void RouterContext::HandleCongestionUpdateTimer (const boost::system::error_code & ecode)
{
	if (ecode != boost::asio::error::operation_aborted)
	{
		UpdateCongestion ();
		ScheduleCongestionUpdate ();
	}
}

void RouterContext::UpdateCongestion ()
{
	auto c = i2p::data::RouterInfo::eLowCongestion;
	if (!AcceptsTunnels () || !m_ShareRatio.load (std::memory_order_relaxed))
		c = i2p::data::RouterInfo::eRejectAll;
	else
	{
		int congestionLevel = GetCongestionLevel (true);
		if (congestionLevel > CONGESTION_LEVEL_HIGH)
			c = i2p::data::RouterInfo::eHighCongestion;
		else if (congestionLevel > CONGESTION_LEVEL_MEDIUM)
			c = i2p::data::RouterInfo::eMediumCongestion;
	}
	bool updated = false;
	{
		std::lock_guard<std::mutex> l (m_RouterInfoMutex);
		updated = m_RouterInfo.UpdateCongestion (c);
		if (updated) UpdateRouterInfoLocked ();
	}
}

void RouterContext::ScheduleCleanupTimer ()
{
	if (m_CleanupTimer)
	{
		m_CleanupTimer->cancel ();
		m_CleanupTimer->expires_after (std::chrono::seconds (ROUTER_INFO_CLEANUP_INTERVAL));
		m_CleanupTimer->async_wait (std::bind (&RouterContext::HandleCleanupTimer, this, std::placeholders::_1));
	}
	else
		LogPrint (eLogError, "Router: Cleanup timer is NULL");
}

void RouterContext::HandleCleanupTimer (const boost::system::error_code & ecode)
{
	if (ecode != boost::asio::error::operation_aborted)
	{
		try
		{
			CleanupExpiredTags ();
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Router: Cleanup failed; rearming timer");
		}
		catch (...)
		{
			LogPrint (eLogError, "Router: Cleanup failed; rearming timer");
		}
		ScheduleCleanupTimer ();
	}
}
}
