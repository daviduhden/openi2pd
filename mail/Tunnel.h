/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional local tunnel mail client.
 */

#pragma once

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stop_token>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include "ChannelInput.h"
#include "RouteGuard.h"

namespace i2p::mail
{
/// A single transaction on the dedicated account worker. The entire
/// exchange, including connect, shares one absolute deadline.
/// No hostname, resolver, external socket or alternate endpoint.
class Tunnel final
{
	using Clock = std::chrono::steady_clock;
	struct Socket
	{
		int fd = -1;
		~Socket ()
		{
			if (fd >= 0) close (fd);
		}
	};
	Socket m_Socket;
	std::stop_token m_Stop;
	std::string m_Generation;
	Clock::time_point m_End = Clock::now () + std::chrono::seconds (45);
	ChannelInput m_Input;

	void Wait (short events)
	{
		pollfd item { m_Socket.fd, events, 0 };
		for (;;)
		{
			auto left = std::chrono::ceil<std::chrono::milliseconds> (m_End - Clock::now ()).count ();
			Require (left > 0 && !m_Stop.stop_requested ());
			auto ready = poll (&item, 1, left > 200 ? 200 : static_cast<int> (left));
			if (ready == 0) continue;
			if (ready < 0 && errno == EINTR) continue;
			Require (ready == 1 && (item.revents & events) && Clock::now () < m_End && !m_Stop.stop_requested ());
			return;
		}
	}

	static bool Retry () { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }

	size_t Refill (std::span<char> data)
	{
		for (;;)
		{
			Wait (POLLIN);
			const auto count = recv (m_Socket.fd, data.data (), data.size (), 0);
			if (count < 0 && Retry ()) continue;
			Require (count > 0);
			return static_cast<size_t> (count);
		}
	}

public:
	Tunnel (const app::Endpoint & endpoint, const app::ApplicationRoute & route, std::stop_token stop = { })
		: m_Stop (std::move (stop))
	{
		Require (route.kind == app::ApplicationRoute::Kind::Mail, Reason::InvalidInput);
		app::RouteGuard guard (endpoint, route);
		Require (!m_Stop.stop_requested () && guard.BeforeConnect () && !m_Stop.stop_requested ());
		m_Socket.fd = socket (AF_INET, SOCK_STREAM, 0);
		const int fd = m_Socket.fd;
		Require (fd >= 0 && fcntl (fd, F_SETFD, FD_CLOEXEC) == 0);
#ifdef SO_NOSIGPIPE
		const int enabled = 1;
		Require (setsockopt (fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof (enabled)) == 0);
#endif
		int flags = fcntl (fd, F_GETFL);
		Require (flags >= 0 && fcntl (fd, F_SETFL, flags | O_NONBLOCK) == 0);
		sockaddr_in address { };
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
		address.sin_port = htons (route.local);
		if (connect (fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) < 0)
		{
			Require (errno == EINPROGRESS);
			Wait (POLLOUT);
			int error { };
			socklen_t size = sizeof (error);
			Require (getsockopt (fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && size == sizeof (error) && !error);
		}
		Require (!m_Stop.stop_requested () && guard.AfterConnect () && !m_Stop.stop_requested () && Clock::now () < m_End);
		m_Generation = guard.Generation ();
	}

	Tunnel (const Tunnel &) = delete;
	Tunnel & operator= (const Tunnel &) = delete;
	const std::string & Generation () const noexcept { return m_Generation; }

	/// Send all bytes or fail. The caller ignores SIGPIPE.
	void Send (std::string_view input)
	{
		while (!input.empty ())
		{
			Wait (POLLOUT);
			auto sent = send (m_Socket.fd, input.data (), input.size (), 0);
			if (sent < 0 && Retry ()) continue;
			Require (sent > 0);
			input.remove_prefix (static_cast<size_t> (sent));
		}
	}

	/// Require CRLF and reject EOF or oversized remote lines.
	std::string Line ()
	{
		return m_Input.Line ([this] (auto data) { return Refill (data); });
	}

	/// Borrow the same read buffer and deadline as the framing lines.
	std::string Literal (size_t size)
	{
		return m_Input.Literal (size, [this] (auto data) { return Refill (data); });
	}
};
}
