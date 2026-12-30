/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book subscription cadence.
 *
 * Offline checks for the bounded subscription update interval, pure
 * due/delay scheduling, private atomic last-fetched persistence, recent
 * skip and stale fetch decisions, corrupt and symlinked sidecar refusal
 * and 304/retry preservation. The resolver uses synthetic destinations
 * and a local send observer. No I2P network is required.
 */

#include <atomic>
#include <cassert>
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "AddressBook.h"
#include "io-context-drain.h"
#include "ClientContext.h"
#include "Config.h"
#include "FS.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "Log.h"
#include "Timestamp.h"

namespace fs = std::filesystem;

namespace i2p::client
{
struct AddressBookCadenceTestAccess
{
	static void StartLookups (AddressBook & book) { book.StartLookups (); }
	static void StopLookups (AddressBook & book) { book.StopLookups (); }
	static auto PendingWait (AddressBook & book)
	{
		std::lock_guard lock (book.m_SubscriptionsMutex);
		return book.NewSubscriptionWaitLocked ();
	}
	static auto WaitToken (AddressBook & book)
	{
		std::lock_guard lock (book.m_SubscriptionsMutex);
		return book.m_SubscriptionWait;
	}
	static auto PendingCompletion (AddressBook & book)
	{
		std::lock_guard lock (book.m_SubscriptionsMutex);
		return book.m_DownloadAdmission;
	}
	static auto ReloadToken (AddressBook & book) { return book.ReloadToken (); }
	static void PostRearm (AddressBook & book) { book.PostSubscriptionsRearm (std::chrono::seconds (1)); }
	static void Restart (AddressBook & book, std::unique_ptr<AddressBookStorage> storage)
	{
		book.Stop ();
		book.m_Storage = std::move (storage);
		book.Start ();
	}
	static int Retries (const AddressBook & book) { return book.m_NumRetries.load (); }
	static std::chrono::seconds ApplyDownload (AddressBook & book, AddressBookDownloadResult result,
		const i2p::data::IdentHash & identity, const std::string & etag = { }, const std::string & lastModified = { })
	{
		return book.ApplyDownloadResult (result, identity, etag, lastModified);
	}
	static uint64_t ComputeNext (AddressBook & book, uint64_t now, bool & dueNow)
	{
		return book.ComputeNextSubscriptionUpdateDelaySeconds (now, &dueNow);
	}
	static std::shared_ptr<AddressBookSubscription> Select (AddressBook & book,
		const std::vector<std::shared_ptr<AddressBookSubscription>> & subscriptions, const std::string & forcedURL,
		bool bootstrap, const std::string & defaultSubURL, std::chrono::seconds & nextDelay, bool & waitingForDue)
	{
		return book.SelectSubscriptionForUpdate (
			subscriptions, forcedURL, bootstrap, defaultSubURL, nextDelay, waitingForDue);
	}
	static void ForceRefresh (AddressBook & book, const std::string & url)
	{
		std::lock_guard<std::mutex> lock (book.m_SubscriptionsMutex);
		book.m_ForcedRefreshURL = url;
	}
	static void SetThrowingDownload (AddressBook & book)
	{
		book.m_ThrowSubscriptionDownloadForTesting.store (true, std::memory_order_release);
	}
	static bool HasDownloading (const AddressBook & book) { return book.HasActiveSubscriptionDownload (); }
	static bool StartDownload (AddressBook & book, const std::string & url)
	{
		auto subscription = std::make_shared<AddressBookSubscription> (url);
		return book.StartSubscriptionDownload (subscription);
	}
	static void HandleSubscriptionTimer (AddressBook & book)
	{
		book.HandleSubscriptionsUpdateTimer (boost::system::error_code { });
	}
	static std::chrono::steady_clock::time_point TimerExpiry (const AddressBook & book)
	{
		assert (book.m_SubscriptionsUpdateTimer);
		return book.m_SubscriptionsUpdateTimer->expiry ();
	}
	static void SetSharedDestination (std::shared_ptr<ClientDestination> destination)
	{
		std::lock_guard<std::mutex> lock (context.m_DestinationsMutex);
		context.m_SharedLocalDestination = std::move (destination);
	}
};
}

namespace
{
std::string ReadFile (const fs::path & path)
{
	std::ifstream file (path, std::ios::binary);
	assert (file.is_open ());
	return std::string (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ());
}

void WriteFile (const fs::path & path, const std::string & contents)
{
	std::ofstream file (path, std::ios::binary | std::ios::trunc);
	assert (file.is_open ());
	file.write (contents.data (), static_cast<std::streamsize> (contents.size ()));
	file.close ();
	assert (file);
}

i2p::data::PrivateKeys MakeKeys ()
{
	return i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
}

std::string Base64 (const i2p::data::PrivateKeys & keys)
{
	return keys.GetPublic ()->ToBase64 ();
}

void TestLookupListenerOwnership (bool offline)
{
	using namespace i2p::client;
	using Access = AddressBookCadenceTestAccess;
	boost::asio::io_context service;
	auto keys = MakeKeys ();
	if (offline) keys = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, UINT32_MAX);
	assert (keys.IsOfflineSignature () == offline);
	auto local = std::make_shared<ClientDestination> (service, keys, false);
	Access::SetSharedDestination (local);
	auto datagrams = local->CreateDatagramDestination (false, i2p::datagram::eDatagramV3);
	assert (datagrams);
	auto resolver = MakeKeys ();
	AddressBook book;
	book.InsertAddress ("resolver.i2p", Base64 (resolver));
	auto session = datagrams->GetSession (resolver.GetPublic ()->GetIdentHash ());
	assert (session);
	unsigned sent = 0;
	session->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg)
		{
			assert (msg.GetPayloadLength () >= 14);
			const auto * header = msg.GetPayload () + 4;
			assert (header[9] == (offline ? PROTOCOL_TYPE_DATAGRAM2 : PROTOCOL_TYPE_DATAGRAM));
			assert (bufbe16toh (header + 4) == ADDRESS_RESPONSE_DATAGRAM_PORT);
			assert (bufbe16toh (header + 6) == ADDRESS_RESOLVER_DATAGRAM_PORT);
			++sent;
		});
	auto conflict = datagrams->ClaimReceiver ([] (auto...) { }, ADDRESS_RESPONSE_DATAGRAM_PORT,
		PROTOCOL_TYPE_DATAGRAM);
	assert (conflict);
	Access::StartLookups (book);
	book.LookupAddress ("host.resolver.i2p");
	assert (!sent && conflict.Reset ());
	Access::StartLookups (book);
	book.LookupAddress ("host.resolver.i2p");
	book.LookupAddress ("host.resolver.i2p");
	assert (sent == 1);
	Access::StopLookups (book);
	book.LookupAddress ("host.resolver.i2p");
	assert (sent == 1);
	Access::StartLookups (book);
	book.LookupAddress ("host.resolver.i2p");
	assert (sent == 2);
	book.Stop ();
	session->SetSendObserverForTesting (nullptr);
	{
		AddressResolver first (local), second (local);
		assert (first.IsRegistered () && !second.IsRegistered ());
	}
	auto released = datagrams->ClaimReceiver ([] (auto...) { }, ADDRESS_RESOLVER_DATAGRAM_PORT,
		PROTOCOL_TYPE_DATAGRAM);
	assert (released && released.Reset ());
	Access::SetSharedDestination (nullptr);
	service.stop ();
	local->Stop ();
}

size_t CountStagingFiles (const fs::path & directory)
{
	std::error_code error;
	size_t staging = 0;
	for (const auto & entry : fs::directory_iterator (directory, error))
		if (entry.path ().filename ().string ().find (".tmp-") != std::string::npos) staging++;
	return staging;
}

fs::path FindFetchSidecar (const fs::path & etagsPath, const std::string & etagName)
{
	std::error_code error;
	for (const auto & entry : fs::directory_iterator (etagsPath, error))
		if (entry.is_regular_file () && entry.path ().filename ().string () != etagName) return entry.path ();
	return { };
}

void InitializeConfig (const fs::path & root, const std::string & intervalLine)
{
	i2p::config::Init ();
	const auto path = root / "i2p.conf";
	WriteFile (path, intervalLine + "addressbook.subscriptions =\n");
	i2p::config::ParseConfig (path.string ());
	i2p::config::Finalize ();
}

void InitializeSubscriptionConfig (
	const fs::path & root, const std::string & intervalLine, const std::vector<std::string> & urls)
{
	i2p::config::Init ();
	std::string joined;
	for (size_t i = 0; i < urls.size (); ++i)
	{
		if (i) joined.push_back (',');
		joined.append (urls[i]);
	}
	const auto path = root / "subscriptions.conf";
	WriteFile (path, intervalLine + "addressbook.subscriptions = " + joined + "\n");
	i2p::config::ParseConfig (path.string ());
	i2p::config::Finalize ();
}

std::string MakeSubscriptionURL (const i2p::data::PrivateKeys & keys)
{
	return "http://" + keys.GetPublic ()->GetIdentHash ().ToBase32 () + ".b32.i2p/hosts.txt";
}

class TestStorage : public i2p::client::AddressBookStorage
{
public:
	std::shared_ptr<const i2p::data::IdentityEx> GetAddress (const i2p::data::IdentHash &) override { return nullptr; }
	void AddAddress (std::shared_ptr<const i2p::data::IdentityEx>) override { }
	void RemoveAddress (const i2p::data::IdentHash &) override { }
	void CleanUpCache () override { }
	bool Init () override { return true; }
	int Load (Addresses &) override { return -1; } // no index: m_IsLoaded stays false
	int LoadLocal (Addresses &) override { return 0; }
	int Save (const Addresses &) override { return 0; }
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }
	bool LoadSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t & fetchedAt) override
	{
		fetchedAt = 0;
		loadCount.fetch_add (1);
		std::lock_guard<std::mutex> lock (mutex);
		auto it = fetched.find (subscription);
		if (it == fetched.end ()) return false;
		fetchedAt = it->second;
		return true;
	}
	bool SaveSubscriptionFetched (const i2p::data::IdentHash & subscription, uint64_t fetchedAt) override
	{
		saveCount.fetch_add (1);
		if (!saveResult.load ()) return false;
		std::lock_guard<std::mutex> lock (mutex);
		fetched[subscription] = fetchedAt;
		return true;
	}

	std::atomic<int> loadCount { 0 };
	std::atomic<int> saveCount { 0 };
	std::atomic<bool> saveResult { true };
	std::mutex mutex;
	std::map<i2p::data::IdentHash, uint64_t> fetched;
};

void TestResolverStorageLifetime ()
{
	struct PausedStorage final : TestStorage
	{
		std::promise<void> entered;
		std::shared_future<void> resume;
		std::shared_ptr<int> lifetime = std::make_shared<int> (0);

		int LoadLocal (Addresses &) override
		{
			auto wait = resume;
			entered.set_value ();
			assert (wait.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
			return 0;
		}
	};

	std::promise<void> release;
	auto storage = std::make_unique<PausedStorage> ();
	auto entered = storage->entered.get_future ();
	storage->resume = release.get_future ().share ();
	std::weak_ptr<int> lifetime = storage->lifetime;
	i2p::client::AddressBook book (std::move (storage));
	std::thread reader ([&] { book.StartResolvers (); });
	assert (entered.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	book.Stop ();
	assert (!lifetime.expired ());
	release.set_value ();
	reader.join ();
	assert (lifetime.expired ());
}

void TestIntervalBounds (const fs::path & root)
{
	using namespace i2p::config;
	assert (ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MIN == 1);
	assert (ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MAX == 168);
	assert (ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT == 12);
	assert (IsValidAddressBookUpdateIntervalHours (1));
	assert (IsValidAddressBookUpdateIntervalHours (168));
	assert (!IsValidAddressBookUpdateIntervalHours (0));
	assert (!IsValidAddressBookUpdateIntervalHours (169));

	using i2p::client::SubscriptionUpdateIntervalSeconds;
	assert (SubscriptionUpdateIntervalSeconds (0) == 3600);
	assert (SubscriptionUpdateIntervalSeconds (1) == 3600);
	assert (SubscriptionUpdateIntervalSeconds (12) == 43200);
	assert (SubscriptionUpdateIntervalSeconds (168) == 604800);
	assert (SubscriptionUpdateIntervalSeconds (169) == 604800);

	InitializeConfig (root, "");
	assert (GetAddressBookUpdateIntervalHours () == 12);

	InitializeConfig (root, "addressbook.updateintervalhours = 168\n");
	assert (GetAddressBookUpdateIntervalHours () == 168);

	InitializeConfig (root, "addressbook.updateintervalhours = 1\n");
	assert (GetAddressBookUpdateIntervalHours () == 1);

	for (const char * bad : { "0", "169", "-1" })
	{
		i2p::config::Init ();
		const auto path = root / "bad.conf";
		WriteFile (path, std::string ("addressbook.updateintervalhours = ") + bad + "\n");
		i2p::config::ParseConfig (path.string ());
		bool rejected = false;
		try
		{
			i2p::config::Finalize ();
		}
		catch (const std::invalid_argument &)
		{
			rejected = true;
		}
		assert (rejected);
	}
}

void TestSchedulingHelpers ()
{
	using namespace i2p::client;
	assert (IsSubscriptionUpdateDue (0, 1000, 3600));
	assert (!IsSubscriptionUpdateDue (1000, 1000, 3600));
	assert (!IsSubscriptionUpdateDue (1000, 4599, 3600));
	assert (IsSubscriptionUpdateDue (1000, 4600, 3600));
	assert (IsSubscriptionUpdateDue (1000, 5000, 3600));
	// A future timestamp is not trusted to suppress fetching.
	assert (IsSubscriptionUpdateDue (5000, 1000, 3600));
	assert (IsSubscriptionUpdateDue (1000, 5000, 0));
	assert (SubscriptionUpdateDelaySeconds (1000, 1000, 3600) == 3600);
	assert (SubscriptionUpdateDelaySeconds (1000, 4599, 3600) == 1);
	assert (SubscriptionUpdateDelaySeconds (1000, 4600, 3600) == 0);
	assert (SubscriptionUpdateDelaySeconds (5000, 1000, 3600) == 0);
}

void TestPersistenceAndGating (const fs::path & root)
{
	InitializeConfig (root, "addressbook.updateintervalhours = 12\n");
	i2p::fs::DetectDataDir (root.string (), false);
	const auto storageRoot = root / "addressbook";
	const auto etagsPath = storageRoot / "etags";
	const auto keys = MakeKeys ();
	const auto hash = keys.GetPublic ()->GetIdentHash ();
	const auto hashB32 = hash.ToBase32 ();
	const std::string mixedSubscription = "HTTP://STATS.I2P/hosts/V1?Case=Keep";

	uint64_t firstFetched = 0;
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.AddAddressChecked ("Stats.I2P", Base64 (keys), false) == i2p::client::AddressAddResult::Ok);
		std::string error;
		assert (book.AddSubscription (mixedSubscription, error));
		assert (error.empty ());

		book.DownloadComplete (i2p::client::AddressBookDownloadResult::Updated, hash, "\"etag-1\"", "last-modified-1");
		assert (CountStagingFiles (storageRoot) == 0);
		assert (CountStagingFiles (etagsPath) == 0);
		const auto etagPath = etagsPath / (hashB32 + ".txt");
		assert (ReadFile (etagPath) == "\"etag-1\"\nlast-modified-1\n");
		std::string etag, lastModified;
		assert (book.GetEtag (hash, etag, lastModified));
		assert (etag == "\"etag-1\"" && lastModified == "last-modified-1");

		// Metadata can become HTTP request fields. Reject malformed or
		// surplus lines without returning either partial field.
		WriteFile (etagPath, "\"bad\"\rfield\nmodified\n");
		assert (!book.GetEtag (hash, etag, lastModified));
		WriteFile (etagPath, "\"bad\"\nmodified\nextra\n");
		assert (!book.GetEtag (hash, etag, lastModified));
		assert (etag == "\"etag-1\"" && lastModified == "last-modified-1");
		WriteFile (etagPath, "\"etag-1\"\r\nlast-modified-1\r\n");
		assert (book.GetEtag (hash, etag, lastModified));
		assert (etag == "\"etag-1\"" && lastModified == "last-modified-1");
		WriteFile (etagPath, "\"etag-1\"\nlast-modified-1\n");

		const auto sidecar = FindFetchSidecar (etagsPath, hashB32 + ".txt");
		assert (!sidecar.empty () && fs::is_regular_file (sidecar));
#ifndef _WIN32
		const auto permissions = fs::symlink_status (sidecar).permissions ();
		assert ((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
		const auto sidecarText = ReadFile (sidecar);
		assert (!sidecarText.empty () && sidecarText.back () == '\n');

		assert (book.GetSubscriptionLastFetched (hash, firstFetched) && firstFetched > 0);
		const uint64_t interval = book.GetSubscriptionUpdateIntervalSeconds ();
		assert (interval == 43200);
		assert (!book.IsSubscriptionFetchDue (hash, firstFetched + 100));
		assert (book.IsSubscriptionFetchDue (hash, firstFetched + interval + 1));
		assert (i2p::client::AddressBookCadenceTestAccess::Retries (book) == 0);

		// A 304 keeps the stored validators and refresh cadence, resets the
		// retry ladder and refreshes the successful fetch timestamp.
		book.DownloadComplete (i2p::client::AddressBookDownloadResult::NotModified, hash, "\"ignored\"", "ignored");
		uint64_t secondFetched = 0;
		assert (book.GetSubscriptionLastFetched (hash, secondFetched) && secondFetched >= firstFetched);
		etag.clear ();
		lastModified.clear ();
		assert (book.GetEtag (hash, etag, lastModified));
		assert (etag == "\"etag-1\"" && lastModified == "last-modified-1");
		assert (i2p::client::AddressBookCadenceTestAccess::Retries (book) == 0);

		// A failed request advances the retry ladder without moving the
		// successful fetch timestamp or turning 304 metadata into failure.
		book.DownloadComplete (i2p::client::AddressBookDownloadResult::Failed, hash, "", "");
		uint64_t failedFetched = 0;
		assert (book.GetSubscriptionLastFetched (hash, failedFetched) && failedFetched == secondFetched);
		assert (i2p::client::AddressBookCadenceTestAccess::Retries (book) == 1);
		book.DownloadComplete (i2p::client::AddressBookDownloadResult::NotModified, hash, "\"ignored\"", "ignored");
		assert (i2p::client::AddressBookCadenceTestAccess::Retries (book) == 0);
		book.Stop ();
	}

	// Reloaded state keeps the last-fetched timestamp and gates the source.
	{
		i2p::client::AddressBook book;
		book.Start ();
		uint64_t persisted = 0;
		assert (book.GetSubscriptionLastFetched (hash, persisted) && persisted >= firstFetched);
		assert (!book.IsSubscriptionFetchDue (hash, persisted + 100));
		assert (book.IsSubscriptionFetchDue (hash, persisted + 43201));
		book.Stop ();
	}

	// Corrupt, future-dated and foreign sidecars are refused instead of
	// suppressing fetching.
	const auto etagName = hashB32 + ".txt";
	const auto sidecar = FindFetchSidecar (etagsPath, etagName);
	assert (!sidecar.empty ());
	WriteFile (sidecar, "not-a-timestamp\n");
	{
		i2p::client::AddressBook book;
		book.Start ();
		uint64_t fetched = 123;
		assert (!book.GetSubscriptionLastFetched (hash, fetched) && fetched == 0);
		assert (book.IsSubscriptionFetchDue (hash, i2p::util::GetSecondsSinceEpoch ()));
		book.Stop ();
	}
	WriteFile (sidecar, "999999999999\n");
	{
		i2p::client::AddressBook book;
		book.Start ();
		uint64_t fetched = 0;
		const bool loaded = book.GetSubscriptionLastFetched (hash, fetched);
		assert (!loaded || fetched == 999999999999ULL);
		assert (book.IsSubscriptionFetchDue (hash, i2p::util::GetSecondsSinceEpoch ()));
		book.Stop ();
	}
#ifndef _WIN32
	const auto victim = root / "victim-fetch.txt";
	WriteFile (victim, "123\n");
	std::error_code ignored;
	fs::remove (sidecar, ignored);
	ignored.clear ();
	fs::create_symlink (victim, sidecar, ignored);
	assert (!ignored);
	{
		i2p::client::AddressBook book;
		book.Start ();
		uint64_t fetched = 123;
		assert (!book.GetSubscriptionLastFetched (hash, fetched) && fetched == 0);
		assert (book.IsSubscriptionFetchDue (hash, i2p::util::GetSecondsSinceEpoch ()));
		book.Stop ();
	}
	assert (ReadFile (victim) == "123\n");
#endif
}

void TestSchedulingCacheAndFailedPersistence (const fs::path & root)
{
	using namespace i2p::client;
	const auto dir = root / "scheduling-cache";
	fs::create_directories (dir);
	// One b32 source so identity resolution needs no hosts file.
	auto keys = MakeKeys ();
	const auto identity = keys.GetPublic ()->GetIdentHash ();
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { MakeSubscriptionURL (keys) });
	i2p::fs::DetectDataDir (dir.string (), false);

	auto storage = std::make_unique<TestStorage> ();
	TestStorage * view = storage.get ();
	view->saveResult.store (false);
	AddressBook book (std::move (storage));
	book.Start ();
	const int loadsAfterStart = view->loadCount.load ();
	assert (loadsAfterStart >= 1);

	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	bool dueNow = true;
	uint64_t delay = AddressBookCadenceTestAccess::ComputeNext (book, now, dueNow);
	assert (!dueNow);
	assert (delay == 43200); // unknown timestamp backs off instead of spinning at 1 s

	// Failed persistence still caches the fetch time in memory and backs off
	// for the configured interval rather than turning into a 1 s refetch loop.
	auto scheduled = AddressBookCadenceTestAccess::ApplyDownload (
		book, AddressBookDownloadResult::Updated, identity, "\"etag\"", "last-modified");
	assert (scheduled.count () >= 40000 && scheduled.count () <= 43200);
	assert (view->saveCount.load () == 1);
	assert (view->loadCount.load () == loadsAfterStart); // scheduling never touched storage

	uint64_t cached = 0;
	assert (book.GetSubscriptionLastFetched (identity, cached) && cached >= now);
	assert (!book.IsSubscriptionFetchDue (identity, cached + 10));
	for (int i = 0; i < 3; ++i)
	{
		bool due = true;
		delay = AddressBookCadenceTestAccess::ComputeNext (book, cached + 10, due);
		assert (!due && delay > 60);
		assert (view->loadCount.load () == loadsAfterStart);
	}
	book.Stop ();
}

void TestFirstDownloadDueAndForced (const fs::path & root)
{
	using namespace i2p::client;
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	auto keysA = MakeKeys ();
	auto keysB = MakeKeys ();
	const auto hashA = keysA.GetPublic ()->GetIdentHash ();
	const auto hashB = keysB.GetPublic ()->GetIdentHash ();
	const auto urlA = MakeSubscriptionURL (keysA);
	const auto urlB = MakeSubscriptionURL (keysB);

	// An explicit due source must be picked up after the first successful
	// bootstrap download even though m_IsLoaded was false before it.
	{
		const auto dir = root / "first-due";
		fs::create_directories (dir);
		InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { urlA, urlB });
		i2p::fs::DetectDataDir (dir.string (), false);
		auto storage = std::make_unique<TestStorage> ();
		TestStorage * view = storage.get ();
		view->fetched[hashA] = now >= 50000 ? now - 50000 : 0;
		view->fetched[hashB] = now;
		AddressBook book (std::move (storage));
		book.Start ();
		bool dueNow = false;
		const auto dueDelay = AddressBookCadenceTestAccess::ComputeNext (book, now, dueNow);
		assert (dueNow && dueDelay == 0);
		const auto next = AddressBookCadenceTestAccess::ApplyDownload (
			book, AddressBookDownloadResult::Updated, hashB, "\"etag\"", "lm");
		assert (next == std::chrono::seconds (1));
		book.Stop ();
	}

	// A forced refresh wins before bootstrap fallback and is included in the
	// next-delay calculation even when every stored timestamp is current.
	{
		const auto dir = root / "forced-bootstrap";
		fs::create_directories (dir);
		InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { urlA, urlB });
		i2p::fs::DetectDataDir (dir.string (), false);
		auto storage = std::make_unique<TestStorage> ();
		TestStorage * view = storage.get ();
		view->fetched[hashA] = now;
		view->fetched[hashB] = now;
		AddressBook book (std::move (storage));
		book.Start ();
		AddressBookCadenceTestAccess::ForceRefresh (book, urlB);
		auto subA = std::make_shared<AddressBookSubscription> (urlA);
		auto subB = std::make_shared<AddressBookSubscription> (urlB);
		std::vector<std::shared_ptr<AddressBookSubscription>> subs { subA, subB };
		std::chrono::seconds next (5);
		bool waiting = true;
		auto chosen = AddressBookCadenceTestAccess::Select (
			book, subs, urlB, true, "http://invalid.example.i2p", next, waiting);
		assert (chosen == subB && !waiting);
		const auto forcedDelay = AddressBookCadenceTestAccess::ApplyDownload (
			book, AddressBookDownloadResult::Updated, hashA, "\"etag\"", "lm");
		assert (forcedDelay == std::chrono::seconds (1));
		book.Stop ();
	}
}

void TestRevokedSubscriptionWait (const fs::path & root)
{
	using namespace i2p::client;
	using Access = AddressBookCadenceTestAccess;
	const auto dir = root / "timer-generation";
	fs::create_directories (dir);
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { MakeSubscriptionURL (MakeKeys ()) });
	i2p::fs::DetectDataDir (dir.string (), false);
	boost::asio::io_context service;
	auto keys = MakeKeys ();
	auto destination = std::make_shared<ClientDestination> (service, keys, false);
	Access::SetSharedDestination (destination);
	// Deliver a successful completion after its timer has been canceled.
	// No network activity is needed. The synthetic destination stays idle.
	auto book = std::make_unique<AddressBook> (std::make_unique<TestStorage> ());
	book->Start ();
	const auto replaced = Access::PendingWait (*book);
	const auto token = Access::ReloadToken (*book);
	Access::PostRearm (*book);
	book->ResetTimers ();
	assert (token && !token->load () && Access::ReloadToken (*book) != token);
	const auto current = Access::WaitToken (*book);
	assert (current);
	replaced ({});
	service.poll ();
	assert (Access::WaitToken (*book) == current);
	const auto canceled = Access::PendingWait (*book);
	canceled (boost::asio::error::operation_aborted);
	assert (!Access::WaitToken (*book));
	canceled ({});
	assert (!Access::WaitToken (*book));
	const auto superseded = Access::PendingWait (*book);
	const auto previous = Access::PendingWait (*book);
	const auto before = Access::WaitToken (*book);
	superseded ({});
	assert (Access::WaitToken (*book) == before);
	const auto completion = Access::PendingCompletion (*book);
	assert (completion);
	const auto hash = keys.GetPublic ()->GetIdentHash ();
	completion->Complete (AddressBookDownloadResult::Failed, hash, { }, { });
	assert (Access::Retries (*book) == 1);
	Access::Restart (*book, std::make_unique<TestStorage> ());
	const auto restarted = Access::WaitToken (*book);
	assert (restarted && restarted != before);
	previous ({});
	completion->Complete (AddressBookDownloadResult::Updated, hash, "retired", "retired");
	completion->Complete (AddressBookDownloadResult::Failed, hash, { }, { });
	service.poll ();
	uint64_t fetched = 0;
	assert (!book->GetSubscriptionLastFetched (hash, fetched));
	assert (Access::Retries (*book) == 0);
	assert (Access::WaitToken (*book) == restarted);
	assert (!Access::HasDownloading (*book));
	const auto retired = Access::PendingWait (*book);
	const auto retiredCompletion = Access::PendingCompletion (*book);
	assert (retiredCompletion && retiredCompletion != completion);
	book.reset ();
	retired ({});
	retiredCompletion->Complete (AddressBookDownloadResult::Failed, hash, { }, { });
	service.stop ();
	destination->Stop ();
	i2p::test::DrainReadyHandlers (service);
	Access::SetSharedDestination (nullptr);
}

void TestDownloadExceptionRearmsRetry (const fs::path & root)
{
	using namespace i2p::client;
	const auto dir = root / "download-exception";
	fs::create_directories (dir);
	auto keys = MakeKeys ();
	const auto url = MakeSubscriptionURL (keys);
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { url });
	i2p::fs::DetectDataDir (dir.string (), false);
	boost::asio::io_context service;
	auto storage = std::make_unique<TestStorage> ();
	AddressBook book (std::move (storage));
	auto destinationKeys = MakeKeys ();
	auto destination = std::make_shared<ClientDestination> (service, destinationKeys, false);
	AddressBookCadenceTestAccess::SetSharedDestination (destination);
	book.Start ();
	AddressBookCadenceTestAccess::SetThrowingDownload (book);
	auto & logger = i2p::log::Logger ();
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	assert (!before.empty ());
	const uint64_t sequence = before.back ().sequence;
	const auto armedAt = std::chrono::steady_clock::now ();
	assert (AddressBookCadenceTestAccess::StartDownload (book, url));
	const auto expectedRetry = std::chrono::seconds (CONTINIOUS_SUBSCRIPTION_RETRY_TIMEOUT * 60);
	const auto deadline = armedAt + std::chrono::seconds (5);
	while (std::chrono::steady_clock::now () < deadline)
	{
		service.poll ();
		if (!AddressBookCadenceTestAccess::HasDownloading (book) && AddressBookCadenceTestAccess::Retries (book) == 1
			&& AddressBookCadenceTestAccess::TimerExpiry (book) - armedAt >= expectedRetry)
			break;
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	assert (!AddressBookCadenceTestAccess::HasDownloading (book));
	assert (AddressBookCadenceTestAccess::Retries (book) == 1);
	const auto delay = AddressBookCadenceTestAccess::TimerExpiry (book) - armedAt;
	assert (delay >= expectedRetry && delay < expectedRetry + std::chrono::seconds (5));
	bool logged = false;
	for (const auto & record : logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
	{
		assert (record.text.find ("secret-worker-detail") == std::string::npos);
		if (record.text.find ("Subscription download failed") != std::string::npos) logged = true;
	}
	assert (logged);
	book.Stop ();
	service.stop ();
	destination->Stop (); // breaks the DatagramDestination owner cycle
	// Drain chained cancellation handlers while the book is alive.
	i2p::test::DrainReadyHandlers (service);
	AddressBookCadenceTestAccess::SetSharedDestination (nullptr);
}

void TestHttpsSubscriptionCancellation (const fs::path & root)
{
	using namespace i2p::client;
	const auto dir = root / "https-cancellation";
	fs::create_directories (dir);
	auto keys = MakeKeys ();
	const std::string url
		= "https://" + keys.GetPublic ()->GetIdentHash ().ToBase32 () + ".b32.i2p/SECRETPATH?token=SECRET123";
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { url });
	i2p::fs::DetectDataDir (dir.string (), false);
	auto & logger = i2p::log::Logger ();
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	const uint64_t sequence = before.empty () ? 0 : before.back ().sequence;
	{
		boost::asio::io_context service;
		AddressBook book (std::make_unique<TestStorage> ());
		auto destinationKeys = MakeKeys ();
		auto destination = std::make_shared<ClientDestination> (service, destinationKeys, false);
		AddressBookCadenceTestAccess::SetSharedDestination (destination);
		book.Start ();
		// An HTTPS source stays pending on the destination path and is
		// cancelled by the same bounded stop sequence as HTTP.
		assert (AddressBookCadenceTestAccess::StartDownload (book, url));
		assert (AddressBookCadenceTestAccess::HasDownloading (book));
		const auto started = std::chrono::steady_clock::now ();
		book.Stop ();
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (elapsed < std::chrono::seconds (3));
		assert (!AddressBookCadenceTestAccess::HasDownloading (book));
		service.stop ();
		destination->Stop ();
		i2p::test::DrainReadyHandlers (service);
		AddressBookCadenceTestAccess::SetSharedDestination (nullptr);
		for (const auto & record : logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
		{
			assert (record.text.find ("SECRETPATH") == std::string::npos);
			assert (record.text.find ("SECRET123") == std::string::npos);
			assert (record.text.find ("token=") == std::string::npos);
		}
	}
}

void TestMetadataKeyedToOriginalIdentity (const fs::path & root)
{
	using namespace i2p::client;
	const auto dir = root / "https-metadata-identity";
	fs::create_directories (dir);
	auto original = MakeKeys ();
	auto target = MakeKeys ();
	const auto originalHash = original.GetPublic ()->GetIdentHash ();
	const auto targetHash = target.GetPublic ()->GetIdentHash ();
	const std::string url = "https://" + originalHash.ToBase32 () + ".b32.i2p/hosts";
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { url });
	i2p::fs::DetectDataDir (dir.string (), false);
	AddressBook book;
	book.Start ();
	const auto scheduled = AddressBookCadenceTestAccess::ApplyDownload (
		book, AddressBookDownloadResult::Updated, originalHash, "\"redirect-target-etag\"", "redirect-target-lm");
	assert (scheduled.count () >= 1);
	std::string etag, lastModified;
	assert (book.GetEtag (originalHash, etag, lastModified));
	assert (etag == "\"redirect-target-etag\"" && lastModified == "redirect-target-lm");
	etag.clear ();
	lastModified.clear ();
	assert (!book.GetEtag (targetHash, etag, lastModified));
	uint64_t fetched = 0;
	assert (book.GetSubscriptionLastFetched (originalHash, fetched) && fetched > 0);
	uint64_t targetFetched = 0;
	assert (!book.GetSubscriptionLastFetched (targetHash, targetFetched) || targetFetched == 0);
	book.Stop ();
}

void TestStoppedSubscriptionStopBounded (const fs::path & root)
{
	using namespace i2p::client;
	const auto dir = root / "stopped-subscription";
	fs::create_directories (dir);
	auto keys = MakeKeys ();
	const auto url = MakeSubscriptionURL (keys);
	InitializeSubscriptionConfig (dir, "addressbook.updateintervalhours = 12\n", { url });
	i2p::fs::DetectDataDir (dir.string (), false);

	// A service that never runs leaves the stream-creation callback queued.
	// Stop must cancel and join the subscription worker without waiting for
	// the destination executor or the worker's stream lookup deadline.
	{
		boost::asio::io_context service;
		AddressBook book (std::make_unique<TestStorage> ());
		auto destinationKeys = MakeKeys ();
		auto destination = std::make_shared<ClientDestination> (service, destinationKeys, false);
		AddressBookCadenceTestAccess::SetSharedDestination (destination);
		book.Start ();
		assert (AddressBookCadenceTestAccess::StartDownload (book, url));
		assert (AddressBookCadenceTestAccess::HasDownloading (book));
		const auto started = std::chrono::steady_clock::now ();
		book.Stop ();
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (elapsed < std::chrono::seconds (3));
		assert (!AddressBookCadenceTestAccess::HasDownloading (book));
		service.stop ();
		destination->Stop ();
		i2p::test::DrainReadyHandlers (service);
		AddressBookCadenceTestAccess::SetSharedDestination (nullptr);
	}

	// A stopped destination completes stream creation with a null result
	// instead of dropping the posted callback, and Stop remains bounded.
	{
		boost::asio::io_context service;
		service.stop ();
		AddressBook book (std::make_unique<TestStorage> ());
		auto destinationKeys = MakeKeys ();
		auto destination = std::make_shared<ClientDestination> (service, destinationKeys, false);
		AddressBookCadenceTestAccess::SetSharedDestination (destination);
		book.Start ();
		assert (AddressBookCadenceTestAccess::StartDownload (book, url));
		const auto started = std::chrono::steady_clock::now ();
		book.Stop ();
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (elapsed < std::chrono::seconds (3));
		assert (!AddressBookCadenceTestAccess::HasDownloading (book));
		destination->Stop ();
		i2p::test::DrainReadyHandlers (service);
		AddressBookCadenceTestAccess::SetSharedDestination (nullptr);
	}
}
} // namespace

int main ()
{
	const auto root = fs::temp_directory_path ()
		/ ("openi2pd-addressbook-cadence-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	fs::create_directories (root);

	TestIntervalBounds (root);
	TestSchedulingHelpers ();
	TestPersistenceAndGating (root);
	TestSchedulingCacheAndFailedPersistence (root);
	TestFirstDownloadDueAndForced (root);
	TestLookupListenerOwnership (false);
	TestLookupListenerOwnership (true);
	TestResolverStorageLifetime ();
	TestRevokedSubscriptionWait (root);
	TestDownloadExceptionRearmsRetry (root);
	TestHttpsSubscriptionCancellation (root);
	TestMetadataKeyedToOriginalIdentity (root);
	TestStoppedSubscriptionStopBounded (root);

	std::error_code ignored;
	fs::remove_all (root, ignored);
	return 0;
}
