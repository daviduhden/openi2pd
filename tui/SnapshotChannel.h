/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: serial, background IPC for console snapshots.
 */
#ifndef OPENI2PD_TUI_SNAPSHOT_CHANNEL_H
#define OPENI2PD_TUI_SNAPSHOT_CHANNEL_H

#include "TuiClient.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>

namespace i2p::tui
{
enum class SnapshotSource
{
	Idle, State, Logs, Primary, RuntimeServices, Directory, Bans, Blocklist, Sybil, Addresses,
	Sessions, Transfers, Detail, Rates, Dht
};

/// Choose the oldest eligible deadline. Equal deadlines retain insertion
/// order (e.g. discover tunnels before requesting their transfers). Advancing
/// only the selected source lets a slow connection still deliver every page.
class SnapshotSchedule
{
	using Time = std::chrono::steady_clock::time_point;

public:
	explicit SnapshotSchedule (Time now) : m_Now (now) { }
	void Include (SnapshotSource source, Time due)
	{
		if (due <= m_Now && (m_Next == SnapshotSource::Idle || due < m_Earliest))
		{
			m_Earliest = due;
			m_Next = source;
		}
	}
	[[nodiscard]] SnapshotSource Next () const { return m_Next; }

private:
	Time m_Now, m_Earliest { };
	SnapshotSource m_Next = SnapshotSource::Idle;
};

/// Exactly one reader can borrow the client. A caller that needs an
/// administrative exchange must collect and discard any outstanding
/// snapshot first. No command, reply or selected row is replayed after
/// reconnection. The worker never accesses the presentation model.
template <class Transport> class SnapshotChannel
{
public:
	using Reply = i2p::expected<std::string, RequestError>;

	explicit SnapshotChannel (Transport & client)
		: m_Client (client), m_Worker ([this] (std::stop_token token) { Run (token); })
	{
	}
	~SnapshotChannel ()
	{
		// Stop queued work. An already running read has a transport
		// deadline. The jthread joins before any of its dependencies die.
		{
			std::lock_guard lock (m_Mutex);
			m_Worker.request_stop ();
		}
		m_Ready.notify_one ();
	}

	bool Busy () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Busy;
	}

	bool Connect () { return Submit ({ true, { } }); }
	bool Read (std::string command)
	{
		return !command.empty () && Submit ({ false, std::move (command) });
	}

	std::optional<Reply> Take (bool wait)
	{
		std::unique_lock lock (m_Mutex);
		if (!m_Busy) return std::nullopt;
		if (wait) m_Done.wait (lock, [this] { return m_Response.has_value (); });
		if (!m_Response) return std::nullopt;
		m_Busy = false;
		return std::exchange (m_Response, std::nullopt);
	}

private:
	struct Job { bool connect; std::string command; };
	bool Submit (Job job)
	{
		{
			std::lock_guard lock (m_Mutex);
			if (m_Busy) return false;
			m_Busy = true;
			m_Job = std::move (job);
		}
		m_Ready.notify_one ();
		return true;
	}

	Reply Exchange (const Job & job)
	{
		try
		{
			if (!job.connect) return m_Client.Request (job.command);
			auto connected = m_Client.Connect ();
			if (!connected)
				return i2p::unexpected (RequestError { RequestErrorKind::Transport, connected.error () });
			return std::string { };
		}
		catch (...)
		{
			m_Client.Disconnect ();
			return i2p::unexpected (RequestError { RequestErrorKind::Transport, "IPC interrupted" });
		}
	}

	void Run (std::stop_token token)
	{
		for (;;)
		{
			std::unique_lock lock (m_Mutex);
			m_Ready.wait (lock, [&] { return token.stop_requested () || m_Job.has_value (); });
			if (token.stop_requested ()) return;
			Job job = std::move (*m_Job);
			m_Job.reset ();
			lock.unlock ();
			auto reply = Exchange (job);
			lock.lock ();
			m_Response.emplace (std::move (reply));
			lock.unlock ();
			m_Done.notify_one ();
		}
	}

	Transport & m_Client;
	mutable std::mutex m_Mutex;
	std::condition_variable m_Ready, m_Done;
	bool m_Busy = false;
	std::optional<Job> m_Job;
	std::optional<Reply> m_Response;
	std::jthread m_Worker;
};
}
#endif
