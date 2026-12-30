/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: local IRC socket ownership and partial I/O.
 */

#include "Tunnel.h"

#include <array>
#include <cerrno>
#include <utility>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <openssl/crypto.h>

namespace openi2pd::irc
{
namespace
{
bool Retry () { return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK; }

struct Scratch
{
	std::array<char, 4096> input;
	~Scratch () { OPENSSL_cleanse (input.data (), input.size ()); }
};
}

Tunnel::Tunnel (Verify verify) : m_Verify (std::move (verify)) { }
Tunnel::~Tunnel () { Close (); }

void Tunnel::Close ()
{
	if (m_Fd >= 0) close (m_Fd);
	m_Fd = -1;
	m_Connecting = false;
}

bool Tunnel::Verified (Session & session, bool connected, const std::stop_token & stop)
{
	bool accepted = false;
	try
	{
		accepted = !stop.stop_requested () && m_Verify && m_Verify (session.Config (), connected);
	}
	catch (...)
	{
		// Treat any unavailable route proof as a refusal.
	}
	const auto now = Session::Clock::now ();
	session.Tick (now);
	if (session.Epoch () == m_Epoch && session.State () == Phase::Connecting)
	{
		// A supervisor request can outlive a terminal shutdown request.
		if (accepted && !stop.stop_requested ()) return true;
		session.Lost (now);
	}
	Close ();
	return false;
}

bool Tunnel::Start (const Configuration & config)
{
	if (!Valid (config)) return false;
	m_Fd = socket (AF_INET, SOCK_STREAM, 0);
	if (m_Fd < 0 || fcntl (m_Fd, F_SETFD, FD_CLOEXEC) < 0) return false;
	const int flags = fcntl (m_Fd, F_GETFL);
	if (flags < 0 || fcntl (m_Fd, F_SETFL, flags | O_NONBLOCK) < 0) return false;
#ifdef SO_NOSIGPIPE
	const int enabled = 1;
	if (setsockopt (m_Fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof (enabled)) < 0) return false;
#endif
	sockaddr_in address { };
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
	address.sin_port = htons (config.port);
	if (connect (m_Fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) == 0) return true;
	m_Connecting = errno == EINPROGRESS;
	return m_Connecting;
}

void Tunnel::Poll (Session & session, std::stop_token stop)
{
	using Clock = Session::Clock;
	if (stop.stop_requested ()) return;
	session.Tick (Clock::now ());
	if (m_Owner.lock () != session.m_Lifetime || m_Epoch != session.Epoch ())
	{
		Close ();
		m_Owner = session.m_Lifetime;
		m_Epoch = session.Epoch ();
	}
	const auto phase = session.State ();
	if (phase == Phase::Offline || phase == Phase::Closed || phase == Phase::Waiting) return Close ();
	auto lost = [&]
	{
		Close ();
		session.Lost (Clock::now ());
	};
	if (m_Fd < 0)
	{
		if (phase != Phase::Connecting) return lost ();
		if (!Verified (session, false, stop)) return;
		if (!Start (session.Config ())) return lost ();
		if (!m_Connecting)
		{
			if (!Verified (session, true, stop)) return;
			session.Opened (Clock::now ());
		}
		if (m_Epoch != session.Epoch ()) return Close ();
	}
	pollfd item { m_Fd, 0, 0 };
	if (!m_Connecting && phase != Phase::Closing) item.events |= POLLIN;
	if (m_Connecting || !session.Pending ().empty ()) item.events |= POLLOUT;
	const int ready = poll (&item, 1, 0);
	if (!ready || (ready < 0 && errno == EINTR)) return;
	if (ready < 0 || (item.revents & (POLLERR | POLLNVAL))) return lost ();
	if (m_Connecting)
	{
		int error = 0;
		socklen_t length = sizeof (error);
		if (!(item.revents & POLLOUT) || (item.revents & POLLHUP)
			|| getsockopt (m_Fd, SOL_SOCKET, SO_ERROR, &error, &length) < 0 || length != sizeof (error) || error)
			return lost ();
		m_Connecting = false;
		if (!Verified (session, true, stop)) return;
		session.Opened (Clock::now ());
		if (m_Epoch != session.Epoch ()) return Close ();
	}
	if (stop.stop_requested ()) return;
	if (item.revents & POLLIN)
	{
		Scratch scratch;
		const auto count = recv (m_Fd, scratch.input.data (), scratch.input.size (), 0);
		if (count < 0 && Retry ()) return;
		if (count <= 0) return lost ();
		if (!session.Feed ({ scratch.input.data (), static_cast<std::size_t> (count) }, Clock::now ())) return Close ();
		// A hangup can accompany a final partial read. Drain remaining
		// bytes on later polls, without writing into a closing stream.
		if (item.revents & POLLHUP) return;
	}
	else if (item.revents & POLLHUP) return lost ();
	if (item.revents & POLLOUT)
	{
		for (unsigned int attempt = 0; attempt < 4; ++attempt)
		{
			session.Tick (Clock::now ());
			if (m_Epoch != session.Epoch ()) return Close ();
			if (stop.stop_requested ()) return;
			const auto bytes = session.Pending ();
			if (bytes.empty ()) break;
#ifdef MSG_NOSIGNAL
			constexpr int flags = MSG_NOSIGNAL;
#else
			constexpr int flags = 0;
#endif
			const auto count = send (m_Fd, bytes.data (), bytes.size (), flags);
			if (count < 0 && Retry ()) return;
			if (count <= 0) return lost ();
			session.Consume (static_cast<std::size_t> (count));
			if (m_Epoch != session.Epoch ()) return Close ();
		}
	}
}
}
