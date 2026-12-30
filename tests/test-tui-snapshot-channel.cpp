/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ownership and backpressure of the console's IPC reader.
 */
#include "tui/SnapshotChannel.h"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>

namespace
{
using namespace i2p::tui;
void SlowLink ()
{
	using namespace std::chrono_literals;
	using Source = SnapshotSource;
	const auto epoch = std::chrono::steady_clock::time_point { };
	SnapshotSchedule first (epoch);
	first.Include (Source::Logs, epoch + 1s);
	assert (first.Next () == Source::Idle);
	first.Include (Source::State, epoch);
	first.Include (Source::Sessions, epoch);
	first.Include (Source::Transfers, epoch);
	assert (first.Next () == Source::State);
	// Each read takes longer than the STATE polling interval. The older
	// tunnel and list deadlines still get the next two slots.
	SnapshotSchedule second (epoch + 3s);
	second.Include (Source::State, epoch + 2s);
	second.Include (Source::Sessions, epoch);
	second.Include (Source::Transfers, epoch);
	assert (second.Next () == Source::Sessions);
	SnapshotSchedule third (epoch + 6s);
	third.Include (Source::State, epoch + 2s);
	third.Include (Source::Sessions, epoch + 8s);
	third.Include (Source::Transfers, epoch);
	assert (third.Next () == Source::Transfers);
	SnapshotSchedule fourth (epoch + 9s);
	fourth.Include (Source::State, epoch + 2s);
	fourth.Include (Source::Sessions, epoch + 8s);
	fourth.Include (Source::Transfers, epoch + 8s);
	assert (fourth.Next () == Source::State);
	SnapshotSchedule services (epoch + 2s);
	services.Include (Source::State, epoch + 1s);
	services.Include (Source::Primary, epoch + 1s);
	services.Include (Source::RuntimeServices, epoch);
	assert (services.Next () == Source::RuntimeServices);
}

struct Transport
{
	i2p::expected<void, std::string> Connect ()
	{
		if (++attempts == 1) return i2p::unexpected (std::string ("offline"));
		return { };
	}
	void Disconnect () { ++disconnects; }
	i2p::expected<std::string, RequestError> Request (const std::string & command)
	{
		if (command == "interrupt") throw std::runtime_error ("local exception");
		std::unique_lock lock (mutex);
		active = true;
		ready.notify_all ();
		ready.wait (lock, [&] { return complete; });
		return command;
	}
	std::mutex mutex;
	std::condition_variable ready;
	bool active = false;
	bool complete = false;
	int attempts = 0, disconnects = 0;
};
}

int main ()
{
	SlowLink ();
	Transport transport;
	{
		SnapshotChannel<Transport> channel (transport);
		assert (!channel.Take (false));
		assert (!channel.Read ({ }));
		assert (channel.Connect ());
		auto offline = channel.Take (true);
		assert (offline && !*offline && offline->error ().message == "offline");
		assert (channel.Connect ());
		auto connected = channel.Take (true);
		assert (connected && *connected);
		assert (channel.Read ("STATE"));
		{
			std::unique_lock lock (transport.mutex);
			transport.ready.wait (lock, [&] { return transport.active; });
			// A paused producer must not block a key event or admit a
			// second consumer for this unnumbered request.
			assert (channel.Busy ());
			assert (!channel.Take (false));
			assert (!channel.Read ("CONFIG"));
			assert (!channel.Connect ());
			transport.complete = true;
		}
		transport.ready.notify_all ();
		auto first = channel.Take (true);
		assert (first && *first && **first == "STATE");
		assert (!channel.Busy ());
		assert (!channel.Take (true));
		assert (channel.Read ("interrupt"));
		auto failed = channel.Take (true);
		assert (failed && !*failed && failed->error ().kind == RequestErrorKind::Transport);
		assert (transport.disconnects == 1);
		assert (channel.Connect ());
		auto next = channel.Take (true);
		assert (next && *next && transport.attempts == 3);
		assert (channel.Read ("CONFIG"));
		// Destruction may cancel queued work or join a completed reader.
	}
	return 0;
}
