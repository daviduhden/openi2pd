/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ownership of document grants across admission and disk IO.
 */
#include "libi2pd_client/TorrentGrant.h"
#include <cassert>
#include <string>
#include <thread>
#include <utility>
#include <vector>

int main ()
{
	using Grant = i2p::torrents::TorrentGrant;
	const std::string first (40, '1'), second (40, '2');
	{
		auto native = Grant::Removing ("desktop", first);
		assert (native && native->MatchesBackend (false));
		assert (native->Retire ());
		assert (!native->Retire ());
		assert (!Grant::BeginChange ());
	}
	std::vector<std::string> retired;
	Grant::Install (
		[&] (const std::string & tunnel, const std::string & hash, bool documents)
		{
			// A callback may consult bookkeeping without reentering its lock.
			assert (!Grant::BeginChange ());
			return tunnel == "downloads" && hash == first && documents;
		},
		[&] (const std::string & tunnel, const std::string & hash)
		{
			assert (tunnel == "downloads" && !Grant::BeginChange ());
			retired.push_back (hash);
			return hash == first;
		});
	const auto original = Grant::Epoch ();
	const auto picker = Grant::BeginChange ();
	assert (picker && !Grant::BeginChange ());
	assert (Grant::Changing (picker) && !Grant::Changing (0) && !Grant::Changing (picker + 1));
	assert (!Grant::Removing ("downloads", first));
	assert (!Grant::EndChange (0) && !Grant::EndChange (picker + 1));
	assert (Grant::Changing (picker) && Grant::Epoch () == original);
	assert (Grant::EndChange (picker) && Grant::Epoch () != original);
	const auto next = Grant::BeginChange ();
	assert (next && !Grant::Changing (picker) && Grant::Changing (next) && !Grant::EndChange (picker));
	assert (!Grant::Removing ("downloads", first));
	assert (Grant::EndChange (next));
	{
		auto canceled = Grant::Removing ("downloads", first);
		assert (canceled && !Grant::Removing ("downloads", first));
		// Dropping a queued operation must not touch the retained mapping.
	}
	assert (retired.empty ());
	auto a = Grant::Removing ("downloads", first);
	auto b = Grant::Removing ("downloads", second);
	assert (a && b);
	assert (a->MatchesBackend (true) && !a->MatchesBackend (false));
	assert (!Grant::BeginChange ());
	// A replacement bridge must never retire a predecessor's mapping.
	Grant::Install (
		[] (const auto &, const auto &, bool) { return false; },
		[] (const auto &, const auto &) { return false; });
	std::thread disk ([admission = std::move (a)]
	{
		assert (admission->Retire ());
		assert (!admission->MatchesBackend (true));
		assert (!admission->Retire ());
	});
	disk.join ();
	assert (retired.size () == 1 && retired.front () == first);
	assert (!Grant::BeginChange ());
	assert (!b->Retire ());
	assert (!b->Retire ());
	b.reset ();
	assert (retired.size () == 2 && retired.back () == second);
	const auto after = Grant::BeginChange ();
	assert (after && Grant::EndChange (after));
	auto replacement = Grant::Removing ("downloads", first);
	assert (replacement && !replacement->Retire ());
	assert (retired.size () == 2);
}
