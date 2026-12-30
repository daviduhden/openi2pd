/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: development Unix role and channel contracts.
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <utility>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "privsep/Channel.h"
#include "privsep/Protocol.h"
#include "privsep/Worker.h"

namespace
{
	using namespace i2p::privsep;

	void CheckLaunchPolicy ()
	{
		constexpr std::array roles { WorkerRole::Log, WorkerRole::Supervisor, WorkerRole::RouterStorage,
			WorkerRole::RouterStorageInherited, WorkerRole::TorrentStorage, WorkerRole::TorrentStorageInherited,
			WorkerRole::TorrentStorageSupervisor, WorkerRole::DataStorage, WorkerRole::DataStorageInherited,
			WorkerRole::Network, WorkerRole::RouterSigner, WorkerRole::ReseedVerifier };
		for (const auto role : roles)
		{
			assert (!PermitsUnixWorker (role, true));
			assert (!SpawnDetachedWorker (WorkerRoleName (role)));
#ifdef __FreeBSD__
			const bool supported = role == WorkerRole::RouterStorageInherited || role == WorkerRole::DataStorageInherited;
			assert (PermitsUnixWorker (role, false) == supported);
			if (supported) assert (WorkerRoleTakesInheritedRoot (role));
#else
			assert (!PermitsUnixWorker (role, false));
#endif
			// Even an authorized FreeBSD role has no ambient-root variant.
			assert (!SpawnWorker (WorkerRoleName (role), {}));
		}
		assert (!PermitsUnixWorker (static_cast<WorkerRole> (0), false));
	}

#ifdef __FreeBSD__
	void CheckRecordIdentity ()
	{
		auto pair = Channel::CreatePair ();
		assert (pair);
		for (const auto fd : { pair->first.Fd (), pair->second.Fd () })
		{
			int persistent = 0;
			socklen_t size = sizeof (persistent);
			assert (!::getsockopt (fd, SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &persistent, &size));
			assert (size == sizeof (persistent) && persistent == 1);
			for (const auto option : { SO_RCVBUF, SO_SNDBUF })
			{
				int capacity = 0;
				size = sizeof (capacity);
				assert (!::getsockopt (fd, SOL_SOCKET, option, &capacity, &size));
				assert (size == sizeof (capacity) && capacity >= static_cast<int> (MAX_MESSAGE_SIZE));
			}
		}

		auto & sender = pair->first;
		auto & receiver = pair->second;
		assert (!receiver.Credentials ());
		const Message ping { MessageType::Ping, 23, {} };
		assert (sender.Send (ping));
		auto accepted = receiver.Receive (1000);
		assert (accepted && *accepted && (**accepted).requestId == ping.requestId);
		auto actual = receiver.Credentials ();
		assert (actual && actual->uid == ::geteuid () && actual->gid == ::getegid ()
			&& actual->pid == static_cast<uint32_t> (::getpid ()));
		// Adjacent frames retain independent credentials and boundaries.
		assert (sender.Send ({ MessageType::Ping, 24, { } }));
		assert (sender.Send ({ MessageType::Ping, 25, { } }));
		for (uint32_t id : { 24U, 25U })
		{
			auto next = receiver.Receive (1000);
			assert (next && *next && (**next).requestId == id);
		}

		receiver.RestrictToInheritedDescriptors ();
		Channel moved (std::move (receiver));
		assert (!receiver.Credentials ());
		assert (moved.Credentials () && !moved.SendWithFd (ping, sender.Fd ()));
		// Revoking kernel delivery after one successful record must not
		// turn the previously authenticated credentials into a fallback.
		const int disabled = 0;
		assert (!::setsockopt (moved.Fd (), SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &disabled, sizeof (disabled)));
		assert (sender.Send (ping));
		assert (!moved.Receive (1000));
		assert (!moved.IsOpen () && !moved.Credentials ());

		// Even an otherwise valid, authenticated header cannot be
		// dispatched until the transport marks the end of the record.
		auto partial = Channel::CreatePair ();
		const auto frame = Encode (ping);
		assert (partial && frame);
		assert (::send (partial->first.Fd (), frame->data (), frame->size (), MSG_DONTWAIT | MSG_NOSIGNAL)
			== static_cast<ssize_t> (frame->size ()));
		assert (!partial->second.Receive (1000));
		assert (!partial->second.IsOpen () && !partial->second.Credentials ());
	}
#endif
}

int main ()
{
	CheckLaunchPolicy ();
#ifdef __FreeBSD__
	CheckRecordIdentity ();
#endif
	return 0;
}
