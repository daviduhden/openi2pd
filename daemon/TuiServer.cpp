/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiServer.
 *
 * Implements the UNIX TUI transport: a 0600 AF_UNIX listener that
 * accepts only same-UID peers, enforces per-operation and
 * whole-connection budgets, and dispatches newline-delimited requests
 * sequentially across a bounded set of peers. The socket path is
 * replaced only after stale-owner checks and is removed only while
 * the recorded inode still matches.
 *
 */

#include "TuiServer.h"

#ifndef _WIN32

#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <stop_token>
#include <thread>
#include <unistd.h>
#include <utility>

#include "Log.h"
#include "TuiProtocol.h"
#include "UnixPeer.h"
#include "UnixSocketPath.h"
#include "TuiServerCommon.h"
#include "util.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef MSG_DONTWAIT
#define MSG_DONTWAIT 0
#endif

namespace i2p
{
namespace tui
{
	namespace
	{
		using SteadyClock = std::chrono::steady_clock;

		// Bound per-client idle time, total connection duration and the
		// number of requests a single connection may issue. A client that
		// exceeds a budget is closed, at most after one final error frame.
		constexpr int CLIENT_POLL_MS = 200;
		constexpr auto CLIENT_IDLE_TIMEOUT = std::chrono::seconds (5);
		// A stalled reader retains at most one frame until its send deadline.
		constexpr auto CLIENT_SEND_TIMEOUT = std::chrono::seconds (5);
		constexpr size_t MAX_REQUESTS_PER_CONNECTION = 4096;
		constexpr auto MAX_CONNECTION_DURATION = std::chrono::minutes (30);
		constexpr size_t MAX_CLIENTS = 8;

		// A slot owns the descriptor, its authority and any pipelined input.
		// Destruction on EOF, failure or Stop discards all three together.
		class Peer
		{
		public:
			explicit Peer (int fd) noexcept : m_Fd (fd) { }
			~Peer () { ::close (m_Fd); }
			Peer (const Peer &) = delete;
			Peer & operator= (const Peer &) = delete;

			bool Admit ();
			pollfd Descriptor () const noexcept
			{
				return { m_Fd, static_cast<short> (m_Response.empty () ? POLLIN : POLLOUT), 0 };
			}
			bool Buffered () const noexcept { return m_Response.empty () && m_First < m_Last; }
			bool Advance (short events);

		private:
			bool Read ();
			bool Write ();
			int m_Fd;
			std::string m_Owner;
			std::array<char, 1024> m_Buffer { };
			size_t m_First = 0, m_Last = 0, m_Requests = 0, m_Sent = 0;
			std::string m_Pending, m_Response;
			bool m_Close = false;
			const SteadyClock::time_point m_End = SteadyClock::now () + MAX_CONNECTION_DURATION;
			SteadyClock::time_point m_Deadline = SteadyClock::now () + CLIENT_IDLE_TIMEOUT;
		};
	}

	class Server::Impl
	{
	public:
		explicit Impl (std::string socketPath)
			: m_Path (std::move (socketPath))
		{
		}

		~Impl () { Stop (); }

		Impl (const Impl &) = delete;
		Impl & operator= (const Impl &) = delete;

		bool Start ();
		void Stop ();

	private:
		void Run (std::stop_token token);

		std::string m_Path;
		int m_ListenFd { -1 };
		i2p::ipc::SocketIdentity m_Identity;
		std::jthread m_Thread;
	};

	bool Server::Impl::Start ()
	{
		if (m_ListenFd >= 0) return true;
		std::string pathError;
		if (!i2p::ipc::PrepareSocketPath (m_Path, pathError))
		{
			LogPrint (eLogError, "TUI: ", pathError);
			return false;
		}

#ifdef SOCK_CLOEXEC
		int fd = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
#else
		int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
#endif
		if (fd < 0)
		{
			LogPrint (eLogError, "TUI: Can't create socket: ", strerror (errno));
			return false;
		}
		const int flags = fcntl (fd, F_GETFD);
		if (flags < 0 || fcntl (fd, F_SETFD, flags | FD_CLOEXEC) != 0)
		{
			const int error = errno;
			close (fd);
			LogPrint (eLogError, "TUI: Cannot protect listener: ", strerror (error));
			return false;
		}
		// accept() is only called after poll() reports a pending connection,
		// but a client that resets before accept can still block a blocking
		// listener. Keep the listener non-blocking so Stop() is bounded.
		const int statusFlags = fcntl (fd, F_GETFL);
		if (statusFlags < 0 || fcntl (fd, F_SETFL, statusFlags | O_NONBLOCK) != 0)
		{
			const int error = errno;
			close (fd);
			LogPrint (eLogError, "TUI: Cannot configure listener: ", strerror (error));
			return false;
		}

		sockaddr_un address { };
		address.sun_family = AF_UNIX;
		std::memcpy (address.sun_path, m_Path.c_str (), m_Path.size () + 1);

		// Do not touch the process-wide umask: another thread may be creating
		// files concurrently. The path is chmod'ed immediately after bind.
		// The short pre-chmod window does not grant access on its own,
		// because Peer::Admit rejects every UID but the daemon's.
		if (bind (fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) != 0)
		{
			LogPrint (eLogError, "TUI: Can't bind local socket: ", strerror (errno));
			close (fd);
			return false;
		}
		m_ListenFd = fd;
		m_Identity = i2p::ipc::IdentifySocketPath (m_Path);
		if (!i2p::ipc::RestrictSocketPath (m_Path, m_Identity, pathError))
		{
			Stop ();
			LogPrint (eLogError, "TUI: ", pathError);
			return false;
		}
		if (listen (fd, 4) != 0)
		{
			const int error = errno;
			Stop ();
			LogPrint (eLogError, "TUI: Can't listen on local socket: ", strerror (error));
			return false;
		}
		try
		{
			m_Thread = std::jthread ([this] (std::stop_token token) { Run (token); });
		}
		catch (...)
		{
			// A listener without a worker is never served, and an escaping
			// exception would abort the whole daemon start for an optional
			// channel. Release the endpoint and report the failure; Stop() is
			// safe here because no thread was created.
			Stop ();
			LogPrint (eLogError, "TUI: Can't start the IPC thread");
			return false;
		}
		LogPrint (eLogInfo, "TUI: Local IPC listener ready");
		return true;
	}

	void Server::Impl::Stop ()
	{
		if (m_Thread.joinable ()) m_Thread.request_stop ();
		if (m_Thread.joinable ()) m_Thread.join ();
		if (m_ListenFd >= 0)
		{
			// Keep the inode alive while checking the pathname.
			if (m_Identity.valid) i2p::ipc::RemoveSocketPath (m_Path, m_Identity);
			m_Identity = { };
			close (m_ListenFd);
			m_ListenFd = -1;
		}
	}

	bool Peer::Admit ()
	{
		const int client = m_Fd;
		const int clientFlags = fcntl (client, F_GETFD);
		if (clientFlags < 0 || fcntl (client, F_SETFD, clientFlags | FD_CLOEXEC) != 0) return false;
		const int status = fcntl (client, F_GETFL);
		if (status < 0 || fcntl (client, F_SETFL, status | O_NONBLOCK) != 0) return false;
#ifdef SO_NOSIGPIPE
		const int enabled = 1;
		if (setsockopt (client, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof (enabled)) != 0) return false;
#endif
		if (!i2p::ipc::SameUnixUser (client)) return false;
		m_Owner = NewHostsOwner ();
		m_Pending.reserve (MAX_REQUEST_LINE);
		return true;
	}

	bool Peer::Read ()
	{
		if (!Buffered ())
		{
			const auto received = ::recv (m_Fd, m_Buffer.data (), m_Buffer.size (), MSG_DONTWAIT);
			if (received < 0) return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
			if (!received) return false;
			m_First = 0;
			m_Last = static_cast<size_t> (received);
			m_Deadline = SteadyClock::now () + CLIENT_IDLE_TIMEOUT;
		}

		// Give each ready peer one line per poll round. Keep a pipelined
		// suffix here until the previous response has drained completely.
		std::string_view chunk (m_Buffer.data () + m_First, m_Last - m_First);
		const auto end = chunk.find ('\n');
		if (end != chunk.npos) chunk = chunk.substr (0, end + 1);
		m_First += chunk.size ();
		const auto feed = FeedRequestLines (m_Pending, chunk, [this] (std::string_view line)
		{
			if (++m_Requests > MAX_REQUESTS_PER_CONNECTION)
			{
				m_Response = MakeErrorResponse (ErrorCode::Internal, "connection request limit reached");
				m_Close = true;
			}
			else
			{
				auto result = Dispatch (line, m_Owner);
				m_Response = std::move (result.response);
				m_Close = result.closeConnection;
			}
			return true;
		});
		if (feed == RequestLineFeed::TooLong)
		{
			m_Response = MakeErrorResponse (ErrorCode::MalformedRequest, "request too long");
			m_Close = true;
		}
		if (!m_Response.empty ()) m_Deadline = SteadyClock::now () + CLIENT_SEND_TIMEOUT;
		return !m_Response.empty () || end == chunk.npos;
	}

	bool Peer::Write ()
	{
		const auto sent = ::send (m_Fd, m_Response.data () + m_Sent, m_Response.size () - m_Sent,
			MSG_NOSIGNAL | MSG_DONTWAIT);
		if (sent < 0) return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
		if (!sent) return false;
		m_Sent += static_cast<size_t> (sent);
		if (m_Sent < m_Response.size ()) return true;
		if (m_Close) return false;
		m_Response.clear ();
		m_Sent = 0;
		m_Deadline = SteadyClock::now () + CLIENT_IDLE_TIMEOUT;
		return true;
	}

	bool Peer::Advance (short events)
	{
		const auto now = SteadyClock::now ();
		if (now >= m_End || now >= m_Deadline || (events & (POLLERR | POLLNVAL))) return false;
		if (m_Response.empty ())
		{
			if (Buffered () || (events & POLLIN)) return Read ();
		}
		else if (events & POLLOUT)
			return Write ();
		return !(events & POLLHUP);
	}

	void Server::Impl::Run (std::stop_token token)
	{
		i2p::util::SetThreadName ("i2pd-tui-ipc");
		std::array<std::optional<Peer>, MAX_CLIENTS> clients;
		std::array<pollfd, MAX_CLIENTS + 1> descriptors;
		SteadyClock::time_point resumeAccept { };
		try
		{
			while (!token.stop_requested ())
			{
				int wait = CLIENT_POLL_MS;
				size_t freeSlot = clients.size ();
				for (size_t i = 0; i < clients.size (); ++i)
				{
					if (clients[i])
					{
						descriptors[i] = clients[i]->Descriptor ();
						if (clients[i]->Buffered ()) wait = 0;
					}
					else
					{
						descriptors[i] = { -1, 0, 0 };
						freeSlot = i;
					}
				}
				// Apply backpressure at the listener when every slot is in use.
				auto & listener = descriptors.back ();
				const bool accepting = freeSlot < clients.size () && SteadyClock::now () >= resumeAccept;
				listener = { accepting ? m_ListenFd : -1, POLLIN, 0 };
				if (::poll (descriptors.data (), static_cast<nfds_t> (descriptors.size ()), wait) < 0)
				{
					if (errno == EINTR) continue;
					LogPrint (eLogError, "TUI: poll: ", strerror (errno));
					return;
				}
				if (listener.revents & (POLLERR | POLLHUP | POLLNVAL))
				{
					LogPrint (eLogError, "TUI: Listener poll error");
					return;
				}
				for (size_t i = 0; i < clients.size (); ++i)
				{
					if (token.stop_requested ()) return;
					try
					{
						if (clients[i] && !clients[i]->Advance (descriptors[i].revents)) clients[i].reset ();
					}
					catch (...)
					{
						// Allocation failures in one transport must not drop other peers.
						clients[i].reset ();
					}
				}
				if (token.stop_requested () || !(listener.revents & POLLIN) || freeSlot == clients.size ()) continue;
#if defined(__linux__) || defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__)
				int client = accept4 (m_ListenFd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
#else
				// Darwin has no accept4. Peer::Admit verifies both flags
				// before inspecting the peer or dispatching a request.
				int client = accept (m_ListenFd, nullptr, nullptr);
#endif
				if (client < 0)
				{
					if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
					{
						// Descriptor exhaustion can keep the listener readable.
						// Rate-limit retries without sleeping on active peers.
						const int error = errno;
						resumeAccept = SteadyClock::now () + std::chrono::seconds (1);
						LogPrint (eLogWarning, "TUI: accept: ", strerror (error));
					}
					continue;
				}
				auto & slot = clients[freeSlot];
				slot.emplace (client);
				try
				{
					if (!slot->Admit ()) slot.reset ();
				}
				catch (...)
				{
					slot.reset ();
				}
			}
		}
		catch (...)
		{
			// Never unwind through the IPC thread entry point.
		}
	}

	Server::Server (std::string endpoint)
		: m_Impl (std::make_unique<Impl> (std::move (endpoint)))
	{
	}

	Server::~Server ()
	{
		Stop ();
	}

	bool Server::Start ()
	{
		return m_Impl && m_Impl->Start ();
	}

	void Server::Stop ()
	{
		if (m_Impl) m_Impl->Stop ();
	}
}
}

#endif // _WIN32
