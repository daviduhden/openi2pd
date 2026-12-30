/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ownership of a torrent's removable storage grant.
 */
#ifndef OPENI2PD_TORRENT_GRANT_H
#define OPENI2PD_TORRENT_GRANT_H

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>

namespace i2p::torrents
{
/// A removal owns its (tunnel, hash) until the disk worker has finished
/// using the old tree. Android uses a single grant map and a single SAF
/// writer. Refuse a concurrent picker instead of making either service
/// wait for a provider. No mutex is held across a provider or IPC call.
class TorrentGrant final
{
public:
	using Match = std::function<bool (const std::string &, const std::string &, bool)>;
	using Release = std::function<bool (const std::string &, const std::string &)>;

private:
	using Key = std::pair<std::string, std::string>;
	struct Callbacks { Match match; Release release; };
	struct State
	{
		std::mutex mutex;
		std::shared_ptr<const Callbacks> callbacks;
		std::set<Key> removing;
		std::uint64_t epoch = 0, changing = 0;
	};

	// Leases may outlive the daemon's global owners during process exit.
	static const std::shared_ptr<State> & Shared ()
	{
		static const auto state = std::make_shared<State> ();
		return state;
	}

	explicit TorrentGrant (Key key) : m_Key (std::move (key)), m_State (Shared ()) { }

public:
	TorrentGrant (const TorrentGrant &) = delete;
	TorrentGrant & operator= (const TorrentGrant &) = delete;
	~TorrentGrant ()
	{
		if (!m_Registered) return;
		std::lock_guard lock (m_State->mutex);
		m_State->removing.erase (m_Key);
	}

	/// Called by the Android bridge before startup. Already admitted
	/// removals keep the callbacks from their original bridge.
	static void Install (Match match, Release release)
	{
		auto callbacks = std::make_shared<Callbacks> (Callbacks { std::move (match), std::move (release) });
		const auto & state = Shared ();
		std::lock_guard lock (state->mutex);
		state->callbacks = std::move (callbacks);
	}

	/// Tokens are positive signed Java longs. A lost or late completion
	/// cannot unlock another picker's change. Commit failures also expire
	/// old list reviews since SharedPreferences can change in memory first.
	static std::uint64_t BeginChange ()
	{
		const auto & state = Shared ();
		std::lock_guard lock (state->mutex);
		if (!state->callbacks || state->changing || !state->removing.empty ()
			|| state->epoch >= static_cast<std::uint64_t> (std::numeric_limits<std::int64_t>::max ()))
			return 0;
		state->changing = state->epoch + 1;
		return state->changing;
	}

	static bool EndChange (std::uint64_t ticket)
	{
		const auto & state = Shared ();
		std::lock_guard lock (state->mutex);
		if (!ticket || ticket != state->changing) return false;
		state->epoch = std::exchange (state->changing, 0);
		return true;
	}

	static bool Changing (std::uint64_t ticket)
	{
		const auto & state = Shared ();
		std::lock_guard lock (state->mutex);
		return ticket && state->changing == ticket;
	}

	static std::uint64_t Epoch ()
	{
		const auto & state = Shared ();
		std::lock_guard lock (state->mutex);
		return state->epoch;
	}

	/// Acquire before tombstoning or while probing a changed mapping.
	/// A probe only observes the backend and never calls Retire().
	/// A desktop tunnel with no grant broker retains its path leases.
	static std::shared_ptr<TorrentGrant> Removing (const std::string & tunnel, const std::string & hash)
	{
		auto owner = std::shared_ptr<TorrentGrant> (new TorrentGrant ({ tunnel, hash }));
		auto & state = *owner->m_State;
		std::lock_guard lock (state.mutex);
		if (!state.callbacks) return owner;
		if (state.changing || !state.removing.insert (owner->m_Key).second) return { };
		owner->m_Registered = true;
		owner->m_Callbacks = state.callbacks;
		return owner;
	}

	/// Disk worker only. Refuse file deletion if a newly selected tree
	/// has not yet been installed on the current transfer.
	bool MatchesBackend (bool documents) const
	{
		if (m_Retired) return false;
		return !m_Callbacks || (m_Callbacks->match && m_Callbacks->match (m_Key.first, m_Key.second, documents));
	}

	/// The UI may disappear after admission. Only a successful disk
	/// cleanup may release a persisted mapping, never a destructor.
	bool Retire ()
	{
		if (std::exchange (m_Retired, true)) return false;
		return !m_Callbacks || (m_Callbacks->release && m_Callbacks->release (m_Key.first, m_Key.second));
	}

private:
	Key m_Key;
	std::shared_ptr<State> m_State;
	std::shared_ptr<const Callbacks> m_Callbacks;
	bool m_Registered = false, m_Retired = false;
};
}
#endif
