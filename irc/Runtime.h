/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ownership boundary between the terminal and IRC sessions.
 */

#pragma once

#include "Workspace.h"
#include "../applications/RouteGuard.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace openi2pd::irc
{
struct Activity
{
	Phase phase = Phase::Offline;
	std::uint64_t last = 0;
	bool routeRefused = false;
	bool provider = false;
	bool operator== (const Activity &) const = default;
};

struct View
{
	enum class Result { Idle, Accepted, Refused, Changed };
	std::vector<Activity> networks;
	Selection selection;
	std::vector<std::string> channels, queries, capabilities;
	std::vector<Member> members;
	std::string topic, localFingerprint;
	SmpStatus smp;
	bool complete = false;
	std::shared_ptr<const std::deque<Event>> events;
	std::uint64_t completed = 0;
	Result result = Result::Idle;
};

/// One owner for all IRC state and process-wide libotr operations.
/// The UI can hold an immutable snapshot. It never waits for a socket
/// or enqueues a second command behind an unresolved submission.
class Runtime final
{
public:
	Runtime (Preferences prefs, i2p::app::Endpoint endpoint);
	~Runtime ();
	Runtime (const Runtime &) = delete;
	Runtime & operator= (const Runtime &) = delete;
	std::shared_ptr<const View> Snapshot ();
	bool Failed ();
	bool Switch (std::size_t network);
	bool Submit (const Selection & selection, std::string_view input, Review approved);

private:
	struct Request;
	bool Enqueue (std::unique_ptr<Request> request);
	void Run (std::stop_token token);
	const Preferences m_Prefs;
	const i2p::app::Endpoint m_Endpoint;
	std::mutex m_Mutex;
	std::condition_variable m_Ready;
	std::unique_ptr<Request> m_Request;
	std::shared_ptr<const View> m_View;
	bool m_Busy = false, m_Failed = false;
	std::jthread m_Owner;
};
}
