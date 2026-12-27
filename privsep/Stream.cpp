/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: delegated Linux TCP streams.
 *
 * The network worker owns listener and outbound TCP sockets, while the
 * core receives one anonymous AF_UNIX stream pair per accepted or
 * connected peer. Only opaque relay bytes and numeric endpoints cross
 * the control channel; the worker limits attempts to 64 and active
 * streams to 1024 and drains a 4 KiB relay chunk within 30 seconds.
 * Every session handoff carries a local socket descriptor that the core
 * revalidates before use.
 */
#if defined(__linux__)
#include "Network.h"
#include "Credentials.h"
#include "LinuxSandbox.h"
#include "Worker.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <deque>
#include <fcntl.h>
#include <limits>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <vector>

namespace i2p::privsep
{
namespace
{
	using Address = NetworkBatch::Address;
	using Handle = i2p::transport::StreamHandle;
	using Transport = i2p::transport::StreamTransport;
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	constexpr size_t MaxAttempts = 64, MaxStreams = 1024;
	constexpr int Flags = SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK;

	void EncodePeer (PayloadWriter & writer, const Address & peer)
	{
		writer.WriteU8 (peer.v6 ? 6 : 4);
		writer.WriteU16 (peer.port);
		writer.WriteBytes (peer.ip);
	}

	bool ValidPeer (const Address & peer)
	{
		if (!peer.port) return false;
		const auto & ip = peer.ip;
		const auto zero = [] (uint8_t b) { return !b; };
		if (!peer.v6) return ip[0] && ip[0] < 224 && std::all_of (ip.begin () + 4, ip.end (), zero);
		return ip[0] != 255 && !std::all_of (ip.begin (), ip.end (), zero)
			&& !(std::all_of (ip.begin (), ip.begin () + 10, zero) && ip[10] == 255 && ip[11] == 255)
			&& !(ip[0] == 0xfe && (ip[1] & 0xc0) == 0x80);
	}

	bool DecodePeer (PayloadReader & reader, Address & peer)
	{
		auto family = reader.ReadU8 ();
		auto port = reader.ReadU16 ();
		auto ip = reader.ReadRaw (16);
		if (!family || (*family != 4 && *family != 6) || !port || !ip || !reader.Done ()) return false;
		peer.v6 = *family == 6;
		peer.port = *port;
		std::memcpy (peer.ip.data (), ip->data (), 16);
		return ValidPeer (peer);
	}

	// A socket kind check alone would admit an external TCP socket.
	// Only anonymous pairs created by this worker can cross.
	bool LocalPair (int fd, pid_t pid)
	{
		const auto flags = fcntl (fd, F_GETFL);
		const auto descriptor = fcntl (fd, F_GETFD);
		if (flags < 0 || descriptor < 0 || !(flags & O_NONBLOCK) || !(descriptor & FD_CLOEXEC)) return false;
		int type = 0;
		socklen_t length = sizeof (type);
		if (getsockopt (fd, SOL_SOCKET, SO_TYPE, &type, &length) || type != SOCK_STREAM) return false;
		sockaddr_un name { };
		length = sizeof (name);
		if (getsockname (fd, reinterpret_cast<sockaddr *> (&name), &length) || name.sun_family != AF_UNIX
			|| length != offsetof (sockaddr_un, sun_path))
			return false;
		length = sizeof (name);
		if (getpeername (fd, reinterpret_cast<sockaddr *> (&name), &length) || name.sun_family != AF_UNIX
			|| length != offsetof (sockaddr_un, sun_path))
			return false;
		ucred peer { };
		length = sizeof (peer);
		return !getsockopt (fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) && length == sizeof (peer) && peer.pid == pid
			&& peer.uid == WorkerUid () && peer.gid == GetWorkerCredentials ().gid;
	}

	struct Pump
	{
		ChildProcess worker;
		std::mutex mutex;
		std::deque<std::pair<uint64_t, Address>> pending;
		std::deque<Transport::Event> events;
		std::array<bool, 2> listening { };
		std::map<uint64_t, Address> submitted;
		std::atomic<bool> ready { false };
		uint64_t generation = 0, lastAdmission = 0, lastSession = 0;
		uint32_t request = 0;

		bool Exchange (Message message)
		{
			auto & channel = worker.ChannelFd ();
			const bool startup = request == 1;
			const auto deadline = Clock::now () + (startup ? 5s : 1s);
			if (!channel.SendUntil (message, deadline)) return false;
			auto reply = channel.ReceiveWithFdUntil (deadline);
			if (!reply || !*reply) return false;
			Handle fd ((**reply).fd);
			const auto & result = (**reply).message;
			if (result.requestId != request) return false;
			PayloadReader reader (result.payload);
			auto epoch = reader.ReadU64BE ();
			auto attempt = reader.ReadU64BE ();
			if (!epoch || *epoch != generation || !attempt) return false;
			Address peer;
			if (result.type == MessageType::StreamReply)
			{
				if (!reader.Done () || fd.Get () >= 0) return false;
				if (!*attempt) return true;
				if (startup) return false;
			}
			else
			{
				if (startup || result.type != MessageType::StreamSession || !LocalPair (fd.Get (), worker.Pid ()))
					return false;
				auto id = reader.ReadU64BE ();
				if (!id || *id <= lastSession || !DecodePeer (reader, peer)) return false;
				lastSession = *id;
				if (!*attempt && !listening[peer.v6]) return false;
			}
			if (*attempt)
			{
				auto match = submitted.extract (*attempt);
				if (!match) return false;
				const auto & expected = match.mapped ();
				if (fd.Get () >= 0 && (peer.ip != expected.ip || peer.port != expected.port || peer.v6 != expected.v6))
					return false;
				peer = expected;
			}
			std::lock_guard lock (mutex);
			if (!ready.load ()) return false;
			// Incoming floods may lose admissions, never outbound
			// completions. Their combined ceiling is twice the cap.
			if (!*attempt && events.size () >= MaxAttempts) return true;
			if (events.size () >= MaxAttempts * 2) return false;
			events.push_back ({ *attempt, peer, std::move (fd) });
			return true;
		}

		bool Step ()
		{
			if (request == std::numeric_limits<uint32_t>::max ()) return false;
			PayloadWriter writer;
			writer.WriteU64BE (generation);
			{
				std::lock_guard lock (mutex);
				if (!ready.load ()) return false;
				if (!pending.empty () && submitted.size () < MaxAttempts)
				{
					const auto & [attempt, peer] = pending.front ();
					writer.WriteU64BE (attempt);
					EncodePeer (writer, peer);
					submitted.emplace (attempt, peer);
					pending.pop_front ();
				}
				else
					writer.WriteU64BE (0);
			}
			return Exchange ({ MessageType::StreamExchange, ++request, writer.Data () });
		}
	};

	// One client owns one pump thread and one child for its lifetime.
	// m_Run->mutex guards pending and events; the listening flags are
	// frozen before the pump starts, and only the pump thread touches
	// the control channel, child and request state.
	class Client final : public Transport
	{
	public:
		~Client () override { Stop (); }

		bool Start (std::span<const Address> local) override
		{
			if (local.size () > 2 || m_Run->generation) return false;
			std::array<bool, 2> families { };
			for (const auto & address : local)
			{
				if (!NetworkBatch::IsWellFormedAddress (address) || families[address.v6]) return false;
				families[address.v6] = true;
			}
			static std::atomic<uint64_t> next { 0 };
			auto previous = next.load ();
			do
			{
				if (previous == std::numeric_limits<uint64_t>::max ()) return false;
			} while (!next.compare_exchange_weak (previous, previous + 1));
			NetworkBatch config;
			config.generation = m_Run->generation = previous + 1;
			for (const auto & address : local)
			{
				m_Run->listening[address.v6] = true;
				config.entries[config.count++].address = address;
			}
			auto child = SpawnWorker ("network", { });
			if (!child) return false;
			m_Run->worker = std::move (*child);
			const auto type = MessageType::ConfigureStream;
			if (!m_Run->Exchange ({ type, ++m_Run->request, config.EncodePayload (type) }))
			{
				Stop ();
				return false;
			}
			m_Run->ready.store (true);
			m_Pump = std::jthread (
				[run = m_Run] (std::stop_token stop)
				{
					try
					{
						while (!stop.stop_requested () && run->Step ())
						{
						}
					}
					catch (...)
					{
					}
					run->ready.store (false);
					run->worker.ChannelFd ().Close ();
					run->worker.Stop ();
				});
			return true;
		}

		bool Connect (uint64_t attempt, Address remote) override
		{
			std::lock_guard lock (m_Run->mutex);
			if (!Running () || attempt <= m_Run->lastAdmission || !ValidPeer (remote)
				|| m_Run->pending.size () >= MaxAttempts)
				return false;
			m_Run->pending.emplace_back (attempt, remote);
			m_Run->lastAdmission = attempt;
			return true;
		}

		bool Running () const noexcept override { return m_Run->ready.load (); }

		std::optional<Event> Next () override
		{
			std::lock_guard lock (m_Run->mutex);
			if (!Running () || m_Run->events.empty ()) return { };
			auto item = std::move (m_Run->events.front ());
			m_Run->events.pop_front ();
			return item;
		}

		void Revoke () noexcept override { m_Run->ready.store (false); }

		void Stop () override
		{
			{
				std::lock_guard lock (m_Run->mutex);
				m_Run->ready.store (false);
				m_Run->events.clear ();
				m_Run->pending.clear ();
			}
			if (m_Pump.joinable ())
			{
				m_Pump.request_stop ();
				m_Pump.join ();
			}
			m_Run->worker.ChannelFd ().Close ();
			m_Run->worker.Stop ();
		}

	private:
		std::shared_ptr<Pump> m_Run = std::make_shared<Pump> ();
		std::jthread m_Pump;
	};

	template <typename Action> int WithPeer (const Address & peer, Action action)
	{
		if (peer.v6)
		{
			sockaddr_in6 ep { };
			ep.sin6_family = AF_INET6;
			ep.sin6_port = htons (peer.port);
			std::memcpy (&ep.sin6_addr, peer.ip.data (), 16);
			return action (reinterpret_cast<const sockaddr *> (&ep), sizeof (ep));
		}
		sockaddr_in ep { };
		ep.sin_family = AF_INET;
		ep.sin_port = htons (peer.port);
		std::memcpy (&ep.sin_addr, peer.ip.data (), 4);
		return action (reinterpret_cast<const sockaddr *> (&ep), sizeof (ep));
	}

	struct Buffer
	{
		std::array<char, 4096> bytes;
		size_t start = 0, size = 0;
		Clock::time_point deadline { };

		bool Transfer (const pollfd & from, const pollfd & to)
		{
			if (!size && (from.revents & (POLLIN | POLLHUP)))
			{
				const auto n = recv (from.fd, bytes.data (), bytes.size (), MSG_DONTWAIT);
				if (n < 0) return errno == EAGAIN || errno == EINTR;
				if (!n) return false;
				start = 0;
				size = static_cast<size_t> (n);
				deadline = Clock::now () + 30s;
			}
			if (size && Clock::now () >= deadline) return false;
			if (size && (to.revents & POLLOUT))
			{
				const auto n = send (to.fd, bytes.data () + start, size, MSG_NOSIGNAL | MSG_DONTWAIT);
				if (n < 0) return errno == EAGAIN || errno == EINTR;
				if (!n) return false;
				start += static_cast<size_t> (n);
				size -= static_cast<size_t> (n);
			}
			return true;
		}
	};

	struct Relay
	{
		Handle tcp, local;
		Buffer inbound, outbound;
		// Stop reading each side until its previous chunk drains.
		void Watch (pollfd & wire, pollfd & core) const
		{
			wire = { tcp.Get (), static_cast<short> ((!inbound.size ? POLLIN : 0) | (outbound.size ? POLLOUT : 0)), 0 };
			core = { local.Get (), static_cast<short> ((!outbound.size ? POLLIN : 0) | (inbound.size ? POLLOUT : 0)),
				0 };
			if (!wire.events) wire.fd = -1;
			if (!core.events) core.fd = -1;
		}

		bool Forward (const pollfd & wire, const pollfd & core)
		{
			if ((wire.revents | core.revents) & (POLLERR | POLLNVAL)) return false;
			if ((wire.revents & POLLHUP) && inbound.size && !(wire.revents & POLLOUT)) return false;
			if ((core.revents & POLLHUP) && outbound.size && !(core.revents & POLLOUT)) return false;
			return inbound.Transfer (wire, core) && outbound.Transfer (core, wire);
		}
	};

	struct Attempt
	{
		uint64_t id;
		Address peer;
		Handle tcp;
		Clock::time_point deadline;
	};

	class Streams
	{
	public:
		Streams (Channel & channel, uint64_t generation)
			: m_Channel (channel)
			, m_Generation (generation)
		{
			m_Relays.reserve (MaxStreams);
			m_Attempts.reserve (MaxAttempts);
			m_Watch.reserve (2 + MaxAttempts + MaxStreams * 2);
		}

		bool Bind (const Address & local)
		{
			const int fd = socket (local.v6 ? AF_INET6 : AF_INET, Flags, 0);
			if (fd < 0) return false;
			m_Listeners[local.v6] = Handle (fd);
			const int one = 1;
			if (setsockopt (fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof (one))) return false;
			if (local.v6 && setsockopt (fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof (one))) return false;
			return !WithPeer (local, [fd] (const sockaddr * ep, socklen_t len) { return bind (fd, ep, len); })
				&& !listen (fd, 64);
		}

		bool Reply (uint64_t failure)
		{
			PayloadWriter writer;
			writer.WriteU64BE (m_Generation);
			writer.WriteU64BE (failure);
			return m_Channel.Send ({ MessageType::StreamReply, m_Request, writer.Data () }, 1000).has_value ();
		}

		bool Exchange (const Message & message)
		{
			if (message.type != MessageType::StreamExchange || m_Request == UINT32_MAX
				|| message.requestId != ++m_Request)
				return false;
			PayloadReader reader (message.payload);
			auto generation = reader.ReadU64BE ();
			auto attempt = reader.ReadU64BE ();
			if (!generation || *generation != m_Generation || !attempt) return false;
			if (*attempt)
			{
				Address peer;
				if (*attempt <= m_LastAttempt || !DecodePeer (reader, peer)) return false;
				m_LastAttempt = *attempt;
				if (!Available () || m_Attempts.size () >= MaxAttempts) return Reply (*attempt);
				Handle fd (socket (peer.v6 ? AF_INET6 : AF_INET, Flags, 0));
				if (fd.Get () < 0) return Reply (*attempt);
				const int result = WithPeer (
					peer, [&fd] (const sockaddr * ep, socklen_t len) { return connect (fd.Get (), ep, len); });
				if (result && errno != EINPROGRESS) return Reply (*attempt);
				m_Attempts.push_back ({ *attempt, peer, std::move (fd), Clock::now () + 10s });
			}
			else if (!reader.Done ())
				return false;
			const auto end = Clock::now () + 10ms;
			do
			{
				m_Watch.clear ();
				for (const auto & fd : m_Listeners) m_Watch.push_back ({ Available () ? fd.Get () : -1, POLLIN, 0 });
				for (const auto & item : m_Attempts) m_Watch.push_back ({ item.tcp.Get (), POLLOUT, 0 });
				const auto offset = m_Watch.size ();
				m_Watch.resize (offset + m_Relays.size () * 2);
				for (size_t i = 0; i < m_Relays.size (); ++i)
					m_Relays[i]->Watch (m_Watch[offset + 2 * i], m_Watch[offset + 2 * i + 1]);
				if (poll (m_Watch.data (), m_Watch.size (), *attempt ? 0 : 10) < 0)
				{
					if (errno == EINTR) continue;
					return false;
				}
				for (size_t i = m_Relays.size (); i-- > 0;)
					if (!m_Relays[i]->Forward (m_Watch[offset + 2 * i], m_Watch[offset + 2 * i + 1]))
					{
						if (i + 1 != m_Relays.size ()) m_Relays[i] = std::move (m_Relays.back ());
						m_Relays.pop_back ();
					}
				for (size_t i = 0; i < m_Attempts.size (); ++i)
				{
					const bool expired = m_Attempts[i].deadline <= Clock::now ();
					const auto flags = m_Watch[2 + i].revents;
					if (!flags && !expired) continue;
					auto item = std::move (m_Attempts[i]);
					m_Attempts.erase (m_Attempts.begin () + static_cast<std::ptrdiff_t> (i));
					int error = 0;
					socklen_t length = sizeof (error);
					if (expired || !(flags & POLLOUT) || (flags & (POLLHUP | POLLERR | POLLNVAL))
						|| getsockopt (item.tcp.Get (), SOL_SOCKET, SO_ERROR, &error, &length) || error)
						return Reply (item.id);
					return Deliver (item.id, item.peer, std::move (item.tcp));
				}
				for (size_t i = 0; i < 2; ++i)
				{
					m_Turn ^= 1;
					const auto & source = m_Watch[m_Turn];
					if (source.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
					if (source.revents & POLLIN) return Accept (source.fd);
				}
			} while (!*attempt && Clock::now () < end);
			return Reply (0);
		}

	private:
		bool Available () const { return m_Attempts.size () + m_Relays.size () < MaxStreams; }

		bool Accept (int listener)
		{
			sockaddr_storage from { };
			socklen_t length = sizeof (from);
			Handle fd (accept4 (listener, reinterpret_cast<sockaddr *> (&from), &length, SOCK_NONBLOCK | SOCK_CLOEXEC));
			if (fd.Get () < 0) return Reply (0);
			Address peer;
			if (from.ss_family == AF_INET6 && length == sizeof (sockaddr_in6))
			{
				sockaddr_in6 ep { };
				std::memcpy (&ep, &from, sizeof (ep));
				if (ep.sin6_scope_id) return Reply (0);
				peer.v6 = true;
				peer.port = ntohs (ep.sin6_port);
				std::memcpy (peer.ip.data (), &ep.sin6_addr, 16);
			}
			else if (from.ss_family == AF_INET && length == sizeof (sockaddr_in))
			{
				sockaddr_in ep { };
				std::memcpy (&ep, &from, sizeof (ep));
				peer.port = ntohs (ep.sin_port);
				std::memcpy (peer.ip.data (), &ep.sin_addr, 4);
			}
			else
				return Reply (0);
			if (!ValidPeer (peer)) return Reply (0);
			return Deliver (0, peer, std::move (fd));
		}

		bool Deliver (uint64_t attempt, const Address & peer, Handle tcp)
		{
			if (m_Session == UINT64_MAX) return false;
			int pair[2];
			if (socketpair (AF_UNIX, Flags, 0, pair)) return Reply (attempt);
			Handle local (pair[0]), remote (pair[1]);
			auto relay = std::make_unique<Relay> ();
			relay->tcp = std::move (tcp);
			relay->local = std::move (local);
			m_Relays.push_back (std::move (relay));
			PayloadWriter writer;
			writer.WriteU64BE (m_Generation);
			writer.WriteU64BE (attempt);
			writer.WriteU64BE (++m_Session);
			EncodePeer (writer, peer);
			return m_Channel.SendWithFd ({ MessageType::StreamSession, m_Request, writer.Data () }, remote.Get (), 1000)
				.has_value ();
		}

		Channel & m_Channel;
		const uint64_t m_Generation;
		uint64_t m_LastAttempt = 0, m_Session = 0;
		uint32_t m_Request = 1;
		size_t m_Turn = 0;
		std::array<Handle, 2> m_Listeners;
		std::vector<Attempt> m_Attempts;
		std::vector<std::unique_ptr<Relay>> m_Relays;
		std::vector<pollfd> m_Watch;
	};
}

std::shared_ptr<i2p::transport::StreamTransport> MakeStreamTransport ()
{
	return std::make_shared<Client> ();
}

int RunStreamWorker (Channel & channel, const Message & first)
{
	auto config = NetworkBatch::Parse (first, MessageType::ConfigureStream, 1, 0);
	if (!config) return 1;
	Streams worker (channel, config->generation);
	for (size_t i = 0; i < config->count; ++i)
		if (!worker.Bind (config->entries[i].address)) return 1;
	if (!SealStreamWorker () || !worker.Reply (0)) return 1;
	auto reject = [&] (const Message & message, ErrorCode code, std::string_view detail) -> bool
	{
		if (!channel.ChargeProtocolViolation ()) return false;
		return channel.Send ({ MessageType::Error, message.requestId, EncodeError (message.type, code, detail) }, 1000)
			.has_value ();
	};
	for (;;)
	{
		auto next = channel.Receive (5000);
		if (!next) return 1;
		if (!*next) continue; // idle timeout leaves the channel usable
		const auto & message = **next;
		if (!AllowsOperation (EndpointRole::Network, message.type))
		{
			if (!reject (message, ErrorCode::NotAuthorized, "operation is not allowed on the network endpoint"))
				return 1;
			continue;
		}
		if (message.type == MessageType::Error) return 1;
		if (message.type == MessageType::Shutdown) return 0;
		if (message.type == MessageType::Ping)
		{
			if (!channel.Send ({ MessageType::Pong, message.requestId, { } }, 1000)) return 1;
			continue;
		}
		if (message.type == MessageType::ConfigureNetwork || message.type == MessageType::ConfigureStream
			|| message.type == MessageType::NetworkExchange)
		{
			if (!reject (message, ErrorCode::BadField, "operation is not valid on the stream transport")) return 1;
			continue;
		}
		if (!worker.Exchange (message)) return 1;
	}
}
}
#endif
