/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Linux network worker for direct SSU2 datagrams and
 * delegated NTCP2 TCP streams.
 */

#if defined(__linux__)
#include "Network.h"
#include "Credentials.h"
#include "LinuxSandbox.h"
#include "Worker.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <utility>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace i2p::privsep
{
namespace
{
	using Address = NetworkBatch::Address;
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	struct Socket
	{
		int fd = -1;
		Socket () = default;
		Socket (const Socket &) = delete;
		Socket & operator= (const Socket &) = delete;
		~Socket ()
		{
			if (fd >= 0) ::close (fd);
		}
	};

	template <typename Action> auto WithAddress (const Address & address, Action action)
	{
		if (address.v6)
		{
			sockaddr_in6 endpoint { };
			endpoint.sin6_family = AF_INET6;
			endpoint.sin6_port = htons (address.port);
			std::memcpy (&endpoint.sin6_addr, address.ip.data (), 16);
			return action (reinterpret_cast<const sockaddr *> (&endpoint), sizeof (endpoint));
		}
		sockaddr_in endpoint { };
		endpoint.sin_family = AF_INET;
		endpoint.sin_port = htons (address.port);
		std::memcpy (&endpoint.sin_addr, address.ip.data (), 4);
		return action (reinterpret_cast<const sockaddr *> (&endpoint), sizeof (endpoint));
	}

	bool Bind (Socket & socket, const Address & address)
	{
		socket.fd = ::socket (address.v6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		if (socket.fd < 0) return false;
		const int one = 1;
		if (address.v6 && setsockopt (socket.fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof (one))) return false;
		return WithAddress (
			address, [&socket] (const sockaddr * ep, socklen_t len) { return ::bind (socket.fd, ep, len) == 0; });
	}

	using Cell = std::array<char, 1500>;
	bool ReadPacket (int fd, NetworkBatch::Entry & entry, Cell & cell)
	{
		sockaddr_storage from { };
		socklen_t len = sizeof (from);
		const auto size = recvfrom (
			fd, cell.data (), cell.size (), MSG_TRUNC | MSG_DONTWAIT, reinterpret_cast<sockaddr *> (&from), &len);
		if (size < 32 || static_cast<size_t> (size) > cell.size ()) return false;
		Address address;
		if (from.ss_family == AF_INET6 && len == sizeof (sockaddr_in6))
		{
			sockaddr_in6 ep { };
			std::memcpy (&ep, &from, sizeof (ep));
			if (ep.sin6_scope_id || IN6_IS_ADDR_V4MAPPED (&ep.sin6_addr)) return false;
			address.v6 = true;
			address.port = ntohs (ep.sin6_port);
			std::memcpy (address.ip.data (), &ep.sin6_addr, 16);
		}
		else if (from.ss_family == AF_INET && len == sizeof (sockaddr_in))
		{
			sockaddr_in ep { };
			std::memcpy (&ep, &from, sizeof (ep));
			address.port = ntohs (ep.sin_port);
			std::memcpy (address.ip.data (), &ep.sin_addr, 4);
		}
		else
			return false;
		if (!address.port) return false;
		entry = { address, std::string_view (cell.data (), static_cast<size_t> (size)) };
		return true;
	}

	// All mutable I/O state belongs to this run. The client joins
	// the pump before retiring the channel and child.
	struct Run
	{
		ChildProcess worker;
		std::array<uint16_t, 2> ports { };
		std::atomic<bool> ready { false };
		std::mutex mutex;
		std::deque<std::pair<Address, std::string>> pending;
		uint64_t generation = 0;
		uint32_t request = 0;

		bool Exchange (const NetworkBatch & batch, MessageType type,
			const i2p::transport::DatagramTransport::Receiver & receive,
			const i2p::transport::DatagramTransport::Sent & sent)
		{
			if (request == std::numeric_limits<uint32_t>::max ()) return false;
			const auto deadline = Clock::now () + (request ? 1s : 5s);
			auto & channel = worker.ChannelFd ();
			if (!channel.SendUntil ({ type, ++request, batch.EncodePayload (type) }, deadline)) return false;
			auto reply = channel.ReceiveUntil (deadline);
			if (!reply || !*reply) return false;
			auto result = NetworkBatch::Parse (**reply, MessageType::NetworkReply, request, generation,
				type == MessageType::ConfigureNetwork ? 0 : batch.count);
			if (!result) return false;
			if (type == MessageType::ConfigureNetwork) return result->count == 0;
			for (size_t i = 0; i < result->count; ++i)
				if (!ports[result->entries[i].address.v6]) return false;
			for (size_t i = 0; i < batch.count; ++i)
				if (result->sentMask & (1U << i)) sent (batch.entries[i].bytes.size ());
			for (size_t i = 0; i < result->count; ++i)
			{
				const auto & item = result->entries[i];
				receive (item.address, { reinterpret_cast<const uint8_t *> (item.bytes.data ()), item.bytes.size () });
			}
			return true;
		}

		bool Pump (const i2p::transport::DatagramTransport::Receiver & receive,
			const i2p::transport::DatagramTransport::Sent & sent)
		{
			NetworkBatch batch;
			batch.generation = generation;
			std::array<std::string, 8> owners;
			{
				std::lock_guard lock (mutex);
				while (!pending.empty () && batch.count < batch.entries.size ())
				{
					const auto i = batch.count++;
					owners[i] = std::move (pending.front ().second);
					batch.entries[i] = { pending.front ().first, owners[i] };
					pending.pop_front ();
				}
			}
			// A lost reply is ambiguous. Never replay a batch.
			return Exchange (batch, MessageType::NetworkExchange, receive, sent);
		}
	};

	class NetworkTransport final : public i2p::transport::DatagramTransport
	{
	public:
		~NetworkTransport () override { Stop (); }

		bool Start (std::span<const Address> local, Receiver receive, Sent sent) override
		{
			if (local.empty () || local.size () > 2 || !receive || !sent || m_Run->generation) return false;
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
			m_Run->generation = previous + 1;
			NetworkBatch config;
			config.generation = m_Run->generation;
			for (const auto & address : local)
			{
				m_Run->ports[address.v6] = address.port;
				config.entries[config.count++].address = address;
			}
			auto child = SpawnWorker ("network", { });
			if (!child) return false;
			m_Run->worker = std::move (*child);
			if (!m_Run->Exchange (config, MessageType::ConfigureNetwork, receive, sent))
			{
				Stop ();
				return false;
			}
			m_Run->ready.store (true);
			m_Pump = std::jthread (
				[run = m_Run, receive = std::move (receive), sent = std::move (sent)] (std::stop_token stop)
				{
					try
					{
						while (!stop.stop_requested () && run->Pump (receive, sent))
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

		bool Send (const Address & remote, Bytes packet) override
		{
			if (packet.size () < 32 || packet.size () > 1500 || !NetworkBatch::IsWellFormedAddress (remote)
				|| !Port (remote.v6))
				return false;
			std::lock_guard lock (m_Run->mutex);
			if (!m_Run->ready.load () || m_Run->pending.size () >= 256) return false;
			m_Run->pending.emplace_back (
				remote, std::string (reinterpret_cast<const char *> (packet.data ()), packet.size ()));
			return true;
		}

		uint16_t Port (bool v6) const noexcept override { return m_Run->ready.load () ? m_Run->ports[v6] : 0; }

		void Stop () override
		{
			{
				std::lock_guard lock (m_Run->mutex);
				m_Run->ready.store (false);
				m_Run->pending.clear ();
			}
			if (m_Pump.joinable ())
			{
				m_Pump.request_stop ();
				m_Pump.join ();
			}
			// Closing the channel also handles setup failures before
			// the pump was started, without allocating a Shutdown frame.
			m_Run->worker.ChannelFd ().Close ();
			m_Run->worker.Stop ();
		}

	private:
		std::shared_ptr<Run> m_Run = std::make_shared<Run> ();
		std::jthread m_Pump;
	};
}

std::shared_ptr<i2p::transport::DatagramTransport> MakeNetworkTransport ()
{
	return std::make_shared<NetworkTransport> ();
}

int RunNetworkWorker (int fd)
{
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	auto peer = channel.PeerUid ();
	if (!peer || !IsAllowedParentUid (*peer) || !::geteuid ()) return 1;
	if (!ApplyLinuxSandbox (GetLinuxSandboxProfile (WorkerClass::Network))) return 1;
	unsigned violations = 0;
	auto reject = [&] (const Message & message, ErrorCode code, std::string_view detail) -> bool
	{
		if (++violations > Channel::MAX_PROTOCOL_VIOLATIONS) return false;
		return channel.Send ({ MessageType::Error, message.requestId, EncodeError (message.type, code, detail) }, 1000)
			.has_value ();
	};
	NetworkBatch config;
	bool configured = false;
	const auto startupDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!configured)
	{
		auto first = channel.ReceiveUntil (startupDeadline);
		if (!first || !*first) return 1;
		const auto & message = **first;
		if (message.type == MessageType::Error) return 1;
		if (message.type == MessageType::Shutdown) return 0;
		if (message.type == MessageType::Ping)
		{
			if (!channel.Send ({ MessageType::Pong, message.requestId, { } }, 1000)) return 1;
			continue;
		}
		// The first configuration frame selects the transport:
		// ConfigureNetwork binds UDP sockets here, while ConfigureStream
		// enters the stream worker.
		if (message.type == MessageType::ConfigureStream) return RunStreamWorker (channel, message);
		if (message.type != MessageType::ConfigureNetwork)
		{
			const bool allowed = AllowsOperation (EndpointRole::Network, message.type);
			if (!reject (message, allowed ? ErrorCode::BadField : ErrorCode::NotAuthorized,
					allowed ? "network worker is not configured" : "operation is not allowed on the network endpoint"))
				return 1;
			if (std::chrono::steady_clock::now () >= startupDeadline) return 1;
			continue;
		}
		auto parsed = NetworkBatch::Parse (message, MessageType::ConfigureNetwork, 1, 0);
		if (!parsed) return 1;
		config = std::move (*parsed);
		configured = true;
	}
	std::array<Socket, 2> sockets;
	for (size_t i = 0; i < config.count; ++i)
	{
		const auto & address = config.entries[i].address;
		if (!Bind (sockets[address.v6], address)) return 1;
	}
	if (!SealDatagramWorker ()) return 1;
	NetworkBatch ack;
	ack.generation = config.generation;
	if (!channel.Send ({ MessageType::NetworkReply, 1, ack.EncodePayload (MessageType::NetworkReply) }, 1000)) return 1;
	uint32_t last = 1;
	size_t turn = 0;
	std::array<Cell, 8> cells;
	for (;;)
	{
		auto next = channel.Receive (1000);
		if (!next) return 1;
		if (!*next) continue;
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
		if (message.type == MessageType::ConfigureNetwork || message.type == MessageType::ConfigureStream)
		{
			if (!reject (message, ErrorCode::BadField, "network worker is already configured")) return 1;
			continue;
		}
		auto batch = NetworkBatch::Parse (message, MessageType::NetworkExchange, last + 1, config.generation);
		if (!batch) return 1;
		++last;
		for (size_t i = 0; i < batch->count; ++i)
			if (sockets[batch->entries[i].address.v6].fd < 0) return 1;
		NetworkBatch reply;
		reply.generation = config.generation;
		for (size_t i = 0; i < batch->count; ++i)
		{
			const auto & item = batch->entries[i];
			const auto sent = WithAddress (item.address,
				[&] (const sockaddr * ep, socklen_t len)
				{
					return sendto (sockets[item.address.v6].fd, item.bytes.data (), item.bytes.size (),
						MSG_DONTWAIT | MSG_NOSIGNAL, ep, len);
				});
			if (sent >= 0 && static_cast<size_t> (sent) == item.bytes.size ())
				reply.sentMask |= static_cast<uint8_t> (1U << i);
		}
		pollfd listeners[] { { sockets[0].fd, POLLIN, 0 }, { sockets[1].fd, POLLIN, 0 } };
		if (poll (listeners, 2, batch->count ? 0 : 10) > 0)
		{
			for (size_t attempts = 0; attempts < 16 && reply.count < cells.size (); ++attempts)
			{
				const auto & source = listeners[turn];
				turn ^= 1;
				if ((source.revents & POLLIN) && ReadPacket (source.fd, reply.entries[reply.count], cells[reply.count]))
					++reply.count;
			}
		}
		if (!channel.Send ({ MessageType::NetworkReply, last, reply.EncodePayload (MessageType::NetworkReply) }, 1000))
			return 1;
	}
}
}
#endif
