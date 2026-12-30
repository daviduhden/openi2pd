/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book subscription redirect policy.
 *
 * Offline checks for URL parsing, Location resolution, redirect hop
 * limits, HTTPS downgrade refusal, host changes and log redaction. No
 * socket, destination, TLS context or timer runs; the only filesystem
 * use is an isolated temporary data directory.
 */

#include <cassert>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "AddressBook.h"
#include "FS.h"
#include "Identity.h"
#include "Log.h"

namespace
{
class FakeStorage final : public i2p::client::AddressBookStorage
{
public:
	std::shared_ptr<const i2p::data::IdentityEx> GetAddress (const i2p::data::IdentHash &) override { return nullptr; }

	void AddAddress (std::shared_ptr<const i2p::data::IdentityEx>) override { }
	void RemoveAddress (const i2p::data::IdentHash &) override { }
	void CleanUpCache () override { }
	bool Init () override { return true; }
	int Load (Addresses &) override { return 0; }
	int LoadLocal (Addresses &) override { return 0; }
	int Save (const Addresses &) override { return 0; }
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }
};

void TestResponseClassification ()
{
	using i2p::client::ClassifySubscriptionResponse;
	using i2p::client::SubscriptionResponseAction;
	assert (ClassifySubscriptionResponse (200) == SubscriptionResponseAction::Success);
	assert (ClassifySubscriptionResponse (304) == SubscriptionResponseAction::NotModified);
	for (unsigned status : { 301u, 302u, 303u, 307u, 308u })
		assert (ClassifySubscriptionResponse (status) == SubscriptionResponseAction::Redirect);
	for (unsigned status : { 0u, 201u, 204u, 206u, 300u, 305u, 306u, 400u, 404u, 500u })
		assert (ClassifySubscriptionResponse (status) == SubscriptionResponseAction::Failure);
}

void TestURLParsing ()
{
	using i2p::client::ParseSubscriptionURL;
	using i2p::client::SubscriptionURL;
	std::string error;
	SubscriptionURL url;
	assert (ParseSubscriptionURL ("http://stats.i2p/hosts", url, error) && error.empty ());
	assert (!url.https && url.host == "stats.i2p" && url.port == 0);
	assert (url.EffectivePort () == 80 && url.HostHeader () == "stats.i2p");
	assert (url.RequestTarget () == "/hosts" && url.ToString () == "http://stats.i2p/hosts");

	assert (ParseSubscriptionURL ("HTTPS://Sub.Home.I2P:8443/hosts?format=hosts", url, error));
	assert (url.https && url.host == "Sub.Home.I2P" && url.port == 8443);
	assert (url.EffectivePort () == 8443 && url.HostHeader () == "Sub.Home.I2P:8443");
	assert (url.RequestTarget () == "/hosts?format=hosts");
	assert (url.ToString () == "https://Sub.Home.I2P:8443/hosts?format=hosts");

	assert (ParseSubscriptionURL ("https://stats.i2p:443", url, error));
	assert (url.EffectivePort () == 443 && url.HostHeader () == "stats.i2p");
	assert (url.RequestTarget () == "/" && url.ToString () == "https://stats.i2p:443/");

	assert (ParseSubscriptionURL ("http://stats.i2p?x=1", url, error));
	assert (url.EffectivePort () == 80 && url.RequestTarget () == "/?x=1");
	assert (url.ToString () == "http://stats.i2p/?x=1");

	for (const char * invalid : { "", "stats.i2p/hosts", "ftp://stats.i2p/hosts", "http://user@stats.i2p/hosts",
			 "http://stats.i2p:0/hosts", "http://example.com/hosts", "http://stats.i2p/hosts#frag" })
	{
		assert (!ParseSubscriptionURL (invalid, url, error));
		assert (!error.empty ());
	}
}

void TestRedirectResolution ()
{
	using i2p::client::ResolveSubscriptionRedirect;
	std::string next, error;
	const std::string httpsCurrent = "https://stats.i2p/hosts/old?keep=1";
	auto accept = [&] (const std::string & current, const std::string & location, const std::string & expected)
	{
		next.clear ();
		error.clear ();
		assert (ResolveSubscriptionRedirect (current, location, 0, next, error));
		assert (error.empty ());
		assert (next == expected);
	};
	accept (httpsCurrent, "https://other.i2p/new?x=2", "https://other.i2p/new?x=2");
	accept ("http://stats.i2p/hosts", "https://stats.i2p/secure", "https://stats.i2p/secure");
	accept (httpsCurrent, "//other.i2p/path?q=1", "https://other.i2p/path?q=1");
	accept ("http://stats.i2p/hosts", "//other.i2p/path", "http://other.i2p/path");
	accept (httpsCurrent, "/new?x=1", "https://stats.i2p/new?x=1");
	accept (httpsCurrent, "?next=2", "https://stats.i2p/hosts/old?next=2");
	accept (httpsCurrent, "sibling.txt?x=1", "https://stats.i2p/hosts/sibling.txt?x=1");
	accept (httpsCurrent, "../up.txt", "https://stats.i2p/up.txt");
	accept (httpsCurrent, "./same.txt", "https://stats.i2p/hosts/same.txt");
	accept ("https://stats.i2p:8443/hosts", "/other", "https://stats.i2p:8443/other");
	accept ("https://stats.i2p/hosts", "https://other.i2p", "https://other.i2p/");

	auto reject = [&] (const std::string & current, const std::string & location)
	{
		next = "unchanged";
		error.clear ();
		assert (!ResolveSubscriptionRedirect (current, location, 0, next, error));
		assert (!error.empty ());
		assert (next.empty ());
	};
	reject (httpsCurrent, "");
	reject (httpsCurrent, "/bad path");
	reject (httpsCurrent, "/bad\tpath");
	reject (httpsCurrent, "/bad\r\nX: y");
	reject (httpsCurrent, std::string ("/bad\0x", 6));
	reject (httpsCurrent, "/bad\x7f");
	reject (httpsCurrent, std::string ("/") + std::string (513, 'a'));
	reject (httpsCurrent, "/x#frag");
	reject (httpsCurrent, "https://user:pass@other.i2p/x");
	reject (httpsCurrent, "https://example.com/x");
	reject (httpsCurrent, "//example.com/x");
	reject (httpsCurrent, "ftp://stats.i2p/x");
	reject (httpsCurrent, "javascript:alert(1)");
	reject (httpsCurrent, "https://other.i2p:0/x");
	reject (httpsCurrent, "https://other.i2p:70000/x");
	reject (httpsCurrent, "https://other.i2p:abc/x");
	reject (httpsCurrent, "https://other.i2p:/x");
	reject (httpsCurrent, "http://stats.i2p/SECRETPATH?token=SECRET123");
	assert (error.find ("SECRETPATH") == std::string::npos);
	assert (error.find ("SECRET123") == std::string::npos);
	assert (error.find ("token=") == std::string::npos);
	reject ("http://stats.i2p/hosts", "http://example.com/SECRETPATH");
	assert (error.find ("SECRETPATH") == std::string::npos);

	// The sixth redirect (five already followed) is refused.
	std::string current = "https://stats.i2p/0";
	for (size_t hop = 0; hop < i2p::client::MAX_SUBSCRIPTION_REDIRECTS; ++hop)
	{
		std::string resolved;
		assert (ResolveSubscriptionRedirect (current, "/" + std::to_string (hop + 1), hop, resolved, error));
		assert (error.empty ());
		current = std::move (resolved);
	}
	assert (!ResolveSubscriptionRedirect (current, "/" + std::to_string (i2p::client::MAX_SUBSCRIPTION_REDIRECTS + 1),
		i2p::client::MAX_SUBSCRIPTION_REDIRECTS, next, error));
	assert (next.empty () && !error.empty ());

	// A self-loop is bounded by the same hop cap.
	current = "https://stats.i2p/loop";
	for (size_t hop = 0; hop < i2p::client::MAX_SUBSCRIPTION_REDIRECTS; ++hop)
	{
		std::string resolved;
		assert (ResolveSubscriptionRedirect (current, "/loop", hop, resolved, error));
		current = std::move (resolved);
	}
	assert (!ResolveSubscriptionRedirect (current, "/loop", i2p::client::MAX_SUBSCRIPTION_REDIRECTS, next, error));
}

void TestLogRedaction ()
{
	const auto root = std::filesystem::temp_directory_path ()
		/ ("openi2pd-addressbook-redirect-log-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	std::filesystem::create_directories (root);
	i2p::fs::DetectDataDir (root.string (), false);
	auto & logger = i2p::log::Logger ();
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	const uint64_t sequence = before.empty () ? 0 : before.back ().sequence;
	{
		i2p::client::AddressBook book (std::make_unique<FakeStorage> ());
		std::string error;
		const std::string url = "https://stats.i2p/SECRETPATH?token=SECRET123";
		assert (book.AddSubscription (url, error));
		assert (error.empty ());
		assert (book.GetSubscriptions (16).size () == 1);
		assert (book.RemoveSubscription (url, error));
		assert (error.empty ());
	}
	const bool infoEnabled = logger.GetLogLevel () <= eLogInfo;
	bool sawAdd = false, sawRemoval = false;
	for (const auto & record : logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
	{
		assert (record.text.find ("SECRETPATH") == std::string::npos);
		assert (record.text.find ("SECRET123") == std::string::npos);
		assert (record.text.find ("token=") == std::string::npos);
		assert (record.text.find ("stats.i2p") == std::string::npos);
		if (record.text.find ("Added subscription") != std::string::npos) sawAdd = true;
		if (record.text.find ("Removed subscription") != std::string::npos) sawRemoval = true;
	}
	if (infoEnabled) assert (sawAdd && sawRemoval);
	std::error_code ignored;
	std::filesystem::remove_all (root, ignored);
}
} // namespace

int main ()
{
	TestResponseClassification ();
	TestURLParsing ();
	TestRedirectResolution ();
	TestLogRedaction ();
	return 0;
}
