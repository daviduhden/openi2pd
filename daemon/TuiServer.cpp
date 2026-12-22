/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiServer.
 *
 * Implements the UNIX TUI transport: a 0600 AF_UNIX listener that
 * accepts only same-UID peers, enforces per-operation and
 * whole-connection budgets, and dispatches newline-delimited requests
 * sequentially. The socket path is replaced only after stale-owner
 * checks and is removed only while the recorded inode still matches.
 *
 */

#include "TuiServer.h"

#ifndef _WIN32

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <stop_token>
#include <thread>
#include <unistd.h>
#include <utility>

#include "Log.h"
#include "TuiProtocol.h"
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
		// One response frame must be drained by a reading client within this
		// budget; a stalled reader cannot hold the single IPC path until the
		// whole-connection expiration.
		constexpr auto CLIENT_SEND_TIMEOUT = std::chrono::seconds (5);
		constexpr size_t MAX_REQUESTS_PER_CONNECTION = 4096;
		constexpr auto MAX_CONNECTION_DURATION = std::chrono::minutes (30);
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
		void HandleClient (int clientFd, std::stop_token token);
		bool SendAll (int fd, std::string_view data, SteadyClock::time_point deadline, std::stop_token token);
		bool IsTrustedPeer (int clientFd) const;

		std::string m_Path;
		int m_ListenFd { -1 };
		dev_t m_Device { 0 };
		ino_t m_Inode { 0 };
		bool m_HasIdentity { false };
		std::jthread m_Thread;
	};

	bool Server::Impl::Start ()
	{
		if (m_ListenFd >= 0) return true;
		m_HasIdentity = false;
		if (m_Path.empty ())
		{
			LogPrint (eLogError, "TUI: Empty socket path");
			return false;
		}
		if (m_Path.size () >= sizeof (sockaddr_un { }.sun_path))
		{
			LogPrint (eLogError, "TUI: Socket path is too long: ", m_Path);
			return false;
		}

		// Refuse to unlink anything that is not a stale socket owned by us.
		// lstat/unlink/bind is not atomic. If an attacker with write access
		// to the parent directory wins the race, bind() fails with EADDRINUSE
		// and this function returns without unlinking the replacement. The
		// inode/dev identity recorded below is also what Stop() verifies
		// before removing the path, so a replaced socket is never deleted.
		struct stat st { };
		if (lstat (m_Path.c_str (), &st) == 0)
		{
			if (!S_ISSOCK (st.st_mode) || st.st_uid != geteuid ())
			{
				LogPrint (eLogError, "TUI: Refusing to replace ", m_Path, ": not an owned socket");
				return false;
			}
			if (unlink (m_Path.c_str ()) != 0 && errno != ENOENT)
			{
				LogPrint (eLogError, "TUI: Can't remove stale socket ", m_Path, ": ", strerror (errno));
				return false;
			}
		}
		else if (errno != ENOENT)
		{
			LogPrint (eLogError, "TUI: Can't inspect ", m_Path, ": ", strerror (errno));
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
		// because IsTrustedPeer() rejects every uid but the daemon's.
		if (bind (fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) != 0)
		{
			LogPrint (eLogError, "TUI: Can't bind ", m_Path, ": ", strerror (errno));
			close (fd);
			return false;
		}
		if (chmod (m_Path.c_str (), S_IRUSR | S_IWUSR) != 0)
		{
			LogPrint (eLogError, "TUI: Can't restrict permissions on ", m_Path, ": ", strerror (errno));
			close (fd);
			unlink (m_Path.c_str ());
			return false;
		}
		if (listen (fd, 4) != 0)
		{
			LogPrint (eLogError, "TUI: Can't listen on ", m_Path, ": ", strerror (errno));
			close (fd);
			unlink (m_Path.c_str ());
			return false;
		}
		if (lstat (m_Path.c_str (), &st) == 0)
		{
			m_Device = st.st_dev;
			m_Inode = st.st_ino;
			m_HasIdentity = true;
		}

		m_ListenFd = fd;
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
		LogPrint (eLogInfo, "TUI: Listening on ", m_Path);
		return true;
	}

	void Server::Impl::Stop ()
	{
		if (m_Thread.joinable ()) m_Thread.request_stop ();
		if (m_Thread.joinable ()) m_Thread.join ();
		if (m_ListenFd >= 0)
		{
			close (m_ListenFd);
			m_ListenFd = -1;
		}
		if (!m_Path.empty ())
		{
			// Only remove the socket if it is still the one we created.
			struct stat st { };
			if (m_HasIdentity && lstat (m_Path.c_str (), &st) == 0 && S_ISSOCK (st.st_mode) && st.st_dev == m_Device
				&& st.st_ino == m_Inode)
				unlink (m_Path.c_str ());
			m_HasIdentity = false;
		}
	}

	void Server::Impl::Run (std::stop_token token)
	{
		i2p::util::SetThreadName ("i2pd-tui-ipc");
		try
		{
			while (!token.stop_requested ())
			{
				pollfd pfd { m_ListenFd, POLLIN, 0 };
				int result = poll (&pfd, 1, 200);
				if (result < 0)
				{
					if (errno == EINTR) continue;
					LogPrint (eLogError, "TUI: poll: ", strerror (errno));
					return;
				}
				if (result == 0) continue;
				if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
				{
					LogPrint (eLogError, "TUI: Listener poll error");
					return;
				}
				if (!(pfd.revents & POLLIN)) continue;

#if defined(__linux__) || defined(__OpenBSD__)
				int client = accept4 (m_ListenFd, nullptr, nullptr, SOCK_CLOEXEC);
#else
				int client = accept (m_ListenFd, nullptr, nullptr);
#endif
				if (client < 0)
				{
					if (errno != EINTR && errno != EAGAIN)
						LogPrint (eLogWarning, "TUI: accept: ", strerror (errno));
					continue;
				}
				int clientFlags = fcntl (client, F_GETFD);
				if (clientFlags < 0 || fcntl (client, F_SETFD, clientFlags | FD_CLOEXEC) != 0)
				{
					close (client);
					continue;
				}
				HandleClient (client, token);
				close (client);
			}
		}
		catch (...)
		{
			// A listener-thread allocation failure must not unwind through
			// std::jthread and terminate the router.
		}
	}

	bool Server::Impl::IsTrustedPeer (int clientFd) const
	{
#if defined(__linux__)
		struct ucred credentials { };
		socklen_t length = sizeof (credentials);
		if (getsockopt (clientFd, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0
			|| length != sizeof (credentials)) return false;
		return credentials.uid == geteuid ();
#elif defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__APPLE__)
		uid_t uid = 0;
		gid_t gid = 0;
		if (getpeereid (clientFd, &uid, &gid) != 0) return false;
		return uid == geteuid ();
#else
		// No portable peer credential API here. Fail closed: the TUI exposes
		// router state and torrent control, so an unauthenticated transport
		// must not be accepted merely because the socket happens to be 0600.
		(void)clientFd;
		return false;
#endif
	}

	bool Server::Impl::SendAll (int fd, std::string_view data, SteadyClock::time_point deadline, std::stop_token token)
	{
		while (!data.empty ())
		{
			if (token.stop_requested ()) return false;
			const auto now = SteadyClock::now ();
			if (now >= deadline) return false;
			const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count ();
			if (remaining <= 0) return false;

			pollfd pfd { fd, POLLOUT, 0 };
			int result;
			do result = ::poll (&pfd, 1, static_cast<int> (std::min<int64_t> (remaining, CLIENT_POLL_MS)));
			while (result < 0 && errno == EINTR);
			if (result < 0) return false;
			if (result == 0) continue;
			if (pfd.revents & POLLNVAL) return false;
			if (pfd.revents & (POLLERR | POLLHUP)) return false;
			if (!(pfd.revents & POLLOUT)) continue;

			auto sent = ::send (fd, data.data (), data.size (), MSG_NOSIGNAL | MSG_DONTWAIT);
			if (sent < 0)
			{
				if (errno == EINTR || errno == EAGAIN) continue;
				return false;
			}
			if (!sent) return false;
			data.remove_prefix (static_cast<size_t> (sent));
		}
		return true;
	}

	void Server::Impl::HandleClient (int clientFd, std::stop_token token)
	{
		// A per-client allocation failure (bad_alloc from the request
		// accumulator or a snapshot) must not unwind into std::thread and
		// terminate the router. Dispatch() already contains subsystem
		// exceptions; this guard covers the transport itself.
		try
		{
			if (!IsTrustedPeer (clientFd))
			{
				LogPrint (eLogWarning, "TUI: Rejected connection from a different user");
				return;
			}

			const auto owner = NewHostsOwner ();
			timeval receiveTimeout { 5, 0 };
			timeval sendTimeout { 5, 0 };
			setsockopt (clientFd, SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout, sizeof (receiveTimeout));
			setsockopt (clientFd, SOL_SOCKET, SO_SNDTIMEO, &sendTimeout, sizeof (sendTimeout));

			const auto connectionDeadline = SteadyClock::now () + MAX_CONNECTION_DURATION;
			auto lastActivity = SteadyClock::now ();
			size_t requests = 0;
			std::string pending;
			pending.reserve (MAX_REQUEST_LINE);
			std::array<char, 1024> buffer { };
			const auto sendDeadline = [&connectionDeadline] ()
			{
				return std::min (connectionDeadline, SteadyClock::now () + CLIENT_SEND_TIMEOUT);
			};
			const auto handleLine = [&] (std::string_view line) -> bool
			{
				if (token.stop_requested ()) return false;
				if (SteadyClock::now () >= connectionDeadline) return false;
				if (++requests > MAX_REQUESTS_PER_CONNECTION)
				{
					SendAll (clientFd,
						MakeErrorResponse (ErrorCode::Internal, "connection request limit reached"),
						sendDeadline (), token);
					return false;
				}
				auto result = Dispatch (line, owner);
				if (!SendAll (clientFd, result.response, sendDeadline (), token)) return false;
				return !result.closeConnection;
			};
			while (!token.stop_requested ())
			{
				const auto now = SteadyClock::now ();
				if (now >= connectionDeadline) return;
				if (now - lastActivity >= CLIENT_IDLE_TIMEOUT) return;

				const auto idleRemaining
					= std::chrono::duration_cast<std::chrono::milliseconds> (lastActivity + CLIENT_IDLE_TIMEOUT - now)
						  .count ();
				const auto connectionRemaining
					= std::chrono::duration_cast<std::chrono::milliseconds> (connectionDeadline - now).count ();
				const auto waitMs = std::min<int64_t> ({ CLIENT_POLL_MS, std::max<int64_t> (idleRemaining, 1),
					std::max<int64_t> (connectionRemaining, 1) });

				pollfd pfd { clientFd, POLLIN, 0 };
				int ready;
				do ready = ::poll (&pfd, 1, static_cast<int> (waitMs));
				while (ready < 0 && errno == EINTR);
				if (ready < 0) return;
				if (ready == 0) continue;
				if (pfd.revents & POLLNVAL) return;
				if ((pfd.revents & (POLLERR | POLLHUP)) && !(pfd.revents & POLLIN)) return;
				if (!(pfd.revents & POLLIN)) continue;

				auto received = ::recv (clientFd, buffer.data (), buffer.size (), MSG_DONTWAIT);
				if (received < 0)
				{
					if (errno == EINTR || errno == EAGAIN) continue;
					return;
				}
				if (received == 0) return;
				lastActivity = SteadyClock::now ();

				const auto feed = FeedRequestLines (
					pending, std::string_view (buffer.data (), static_cast<size_t> (received)), handleLine);
				if (feed == RequestLineFeed::Stopped) return;
				if (feed == RequestLineFeed::TooLong)
				{
					SendAll (clientFd, MakeErrorResponse (ErrorCode::MalformedRequest, "request too long"),
						sendDeadline (), token);
					return;
				}
			}
		}
		catch (...)
		{
			// The client is closed by Run(). Never log from here: a second
			// allocation failure while formatting would terminate anyway.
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
