/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Windows desktop mail OpenPGP provider binding.
 *
 * The optional Windows build keeps GPGME and the local offline engine in the
 * standalone mail process. Private homes are pinned with the shared Win32
 * private-directory checks; provider calls still require the same explicit
 * account, fingerprint, offline/no-passphrase and bounded-payload policy as
 * the POSIX helper. No network callback, shell, private-key export or
 * arbitrary path operand exists in this interface.
 */

#include "OpenPgpWorker.h"
#include "PgpMime.h"
#include "StoreAttachments.h"
#include "../applications/PrivateStorage.h"
#include "../libi2pd/Modern.h"

#include <openssl/crypto.h>
#include <type_traits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace i2p::mail::pgp
{
namespace
{
	void CheckEntity (std::string_view entity, bool signedData)
	{
		mime::CheckLines (entity, signedData);
		const auto headers = mime::ReadHeaders (entity);
		Require (!detail::PgpEnvelope (headers), Reason::Protection);
	}

#ifdef _WIN32
	bool RemoveEnvironment (const wchar_t * name) noexcept
	{
		if (GetEnvironmentVariableW (name, nullptr, 0) == 0 && GetLastError () == ERROR_ENVVAR_NOT_FOUND)
			return true;
		if (SetEnvironmentVariableW (name, nullptr)) return true;
		return GetLastError () == ERROR_ENVVAR_NOT_FOUND;
	}
#endif
}

struct ProviderWorker::State final
{
	class Proxy;

	std::string root;
	workspace::PrivateDirectory rootPin;
	std::atomic_bool leased { false };
	std::atomic_bool closing { false };
	std::mutex transaction;

	explicit State (std::string_view value) : root (value), rootPin (value)
	{
		Require (!root.empty () && rootPin.IsOpen (), Reason::Protection);
	}
};

class ProviderWorker::State::Proxy final : public Provider
{
	std::shared_ptr<State> m_State;
	const std::string m_Account;
	std::stop_token m_Stop;

	template <class Operation> auto Call (Operation operation) -> decltype (operation (std::declval<Provider &> ()))
	try
	{
		Require (!m_State->closing.load (std::memory_order_acquire) && !m_Stop.stop_requested (),
			Reason::Protection);
		std::unique_lock lock (m_State->transaction, std::try_to_lock);
		Require (lock.owns_lock () && !m_State->closing.load (std::memory_order_acquire)
				&& !m_Stop.stop_requested (),
			Reason::Protection);
		Require (m_State->rootPin.Native ().Recheck (m_Stop) == i2p::app::StorageStatus::Ok, Reason::Protection);
		std::stop_source cancel;
		std::stop_callback bridge (m_Stop, [&cancel] { cancel.request_stop (); });
		std::mutex monitorMutex;
		std::condition_variable_any monitorDone;
		bool finished = false;
		std::jthread deadline ([&] (std::stop_token stop)
		{
			std::unique_lock monitorLock (monitorMutex);
			const bool expired = !monitorDone.wait_for (monitorLock, stop, std::chrono::seconds (30),
				[&] { return finished; });
			if (expired && !stop.stop_requested () && !finished) cancel.request_stop ();
		});
		auto finish = i2p::modern::ScopeExit ([&]
		{
			{
				std::lock_guard monitorLock (monitorMutex);
				finished = true;
			}
			monitorDone.notify_all ();
			deadline.request_stop ();
			deadline.join ();
		});
		auto provider = LocalProvider (m_State->root, m_Account, cancel.get_token ());
		Require (provider != nullptr && !cancel.stop_requested () && !m_Stop.stop_requested (), Reason::Protection);
		auto result = operation (*provider);
		if (cancel.stop_requested () || m_Stop.stop_requested ())
		{
			// Cancellation can arrive after the provider produced plaintext;
			// wipe an opened entity before converting success into failure.
			if constexpr (std::is_same_v<decltype (result), Opened>)
				if (!result.entity.empty ()) OPENSSL_cleanse (result.entity.data (), result.entity.size ());
			throw Failure { Reason::Protection };
		}
		return result;
	}
	catch (...)
	{
		throw Failure { Reason::Protection };
	}

public:
	Proxy (std::shared_ptr<State> state, std::string_view owner, std::stop_token stop)
		: m_State (std::move (state)), m_Account (owner), m_Stop (std::move (stop))
	{
		Require (m_State && m_State->rootPin.IsOpen () && !m_State->closing.load (std::memory_order_acquire)
				&& !m_Stop.stop_requested () && !m_State->leased.exchange (true),
			Reason::Protection);
	}

	~Proxy () override
	{
		if (m_State) m_State->leased.store (false, std::memory_order_release);
	}

	std::vector<Key> Keys (std::string_view account) override
	{
		Require (account.empty () || Account (account), Reason::Protection);
		return Call ([&] (Provider & provider) { return provider.Keys (account); });
	}

	Key Inspect (std::string_view publicArmor) override
	{
		Require (PublicArmor (publicArmor), Reason::Protection);
		return Call ([&] (Provider & provider) { return provider.Inspect (publicArmor); });
	}

	void Import (std::string_view publicArmor, std::string_view fingerprint) override
	{
		Require (PublicArmor (publicArmor) && Fingerprint (fingerprint), Reason::Protection);
		(void)Call ([&] (Provider & provider)
		{
			provider.Import (publicArmor, fingerprint);
			return true;
		});
	}

	std::string Export (std::string_view fingerprint) override
	{
		Require (Fingerprint (fingerprint), Reason::Protection);
		auto armor = Call ([&] (Provider & provider) { return provider.Export (fingerprint); });
		Require (PublicArmor (armor), Reason::Protection);
		return armor;
	}

	Detached Sign (std::string_view entity, const Binding & signer) override
	{
		Require (Account (signer.account) && signer.account == m_Account && Fingerprint (signer.fingerprint),
			Reason::Protection);
		CheckEntity (entity, true);
		return Call ([&] (Provider & provider) { return provider.Sign (entity, signer); });
	}

	std::string Encrypt (std::string_view entity, std::span<const Binding> recipients,
		const Binding * signer) override
	{
		Require (!recipients.empty () && recipients.size () <= MaxRecipients, Reason::Protection);
		for (std::size_t i = 0; i < recipients.size (); ++i)
		{
			const auto & item = recipients[i];
			Require (Account (item.account) && Fingerprint (item.fingerprint), Reason::Protection);
			for (const auto & earlier : recipients.first (i))
				Require (detail::Lower (earlier.account) != detail::Lower (item.account), Reason::Protection);
		}
		if (signer) Require (Account (signer->account) && signer->account == m_Account
				&& Fingerprint (signer->fingerprint), Reason::Protection);
		CheckEntity (entity, true);
		return Call ([&] (Provider & provider) { return provider.Encrypt (entity, recipients, signer); });
	}

	Signature Verify (std::string_view entity, std::string_view signature) override
	{
		CheckEntity (entity, true);
		(void)mime::Armor (signature, true);
		return Call ([&] (Provider & provider) { return provider.Verify (entity, signature); });
	}

	Opened Decrypt (std::string_view ciphertext) override
	{
		(void)mime::Armor (ciphertext, false);
		auto opened = Call ([&] (Provider & provider) { return provider.Decrypt (ciphertext); });
		auto cleanse = i2p::modern::ScopeExit ([&]
		{
			if (!opened.entity.empty ()) OPENSSL_cleanse (opened.entity.data (), opened.entity.size ());
		});
		CheckEntity (opened.entity, !opened.signature.fingerprint.empty ());
		cleanse.dismiss ();
		return opened;
	}
};

ProviderWorker::ProviderWorker (std::string_view root) try : m_State (std::make_shared<State> (root))
{
#ifdef _WIN32
	// The process is still single-threaded here. Remove provider overrides
	// instead of passing desktop diagnostics, home or agent settings to
	// GPGME/GnuPG. The selected account home is configured per operation.
	for (const auto * name : { L"GPGME_DEBUG", L"GPG_AGENT_INFO", L"GPG_TTY", L"GNUPGHOME", L"GPGHOME" })
		Require (RemoveEnvironment (name), Reason::Protection);
#endif
}
catch (...)
{
	throw Failure { Reason::Protection };
}

ProviderWorker::~ProviderWorker ()
{
	if (!m_State) return;
	m_State->closing.store (true, std::memory_order_release);
	std::lock_guard lock (m_State->transaction);
}

std::unique_ptr<Provider> ProviderWorker::For (std::string_view account, std::stop_token stop)
{
	try
	{
		Require (Account (account) && m_State, Reason::Protection);
		return std::make_unique<State::Proxy> (m_State, account, std::move (stop));
	}
	catch (...)
	{
		throw Failure { Reason::Protection };
	}
}
}
