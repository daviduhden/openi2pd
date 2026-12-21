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
#include <sys/socket.h>
#include <unistd.h>
#include "Mail.h"

namespace i2p::mail
{
	/// A single transaction on the dedicated UI thread. The entire
	/// exchange, including connect, shares one absolute deadline.
	/// No hostname, resolver, external socket or alternate endpoint.
	class Tunnel final
	{
		using Clock = std::chrono::steady_clock;
		struct Socket
		{
			int fd = socket (AF_INET, SOCK_STREAM, 0);
			~Socket () { if (fd >= 0) close (fd); }
		};
		Socket m_Socket;
		Clock::time_point m_End = Clock::now () + std::chrono::seconds (45);
		std::array<char, 4096> m_Input {};
		size_t m_Next = 0, m_EndInput = 0;

		void Wait (short events)
		{
			pollfd item { m_Socket.fd, events, 0 };
			for (;;)
			{
				auto left = std::chrono::ceil<std::chrono::milliseconds> (m_End - Clock::now ()).count ();
				Require (left > 0);
				auto ready = poll (&item, 1, static_cast<int> (left));
				if (ready < 0 && errno == EINTR) continue;
				Require (ready == 1 && (item.revents & events) && Clock::now () < m_End);
				return;
			}
		}

		static bool Retry () { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }

	public:
		explicit Tunnel (Service service)
		{
			const int fd = m_Socket.fd;
			Require (fd >= 0 && fcntl (fd, F_SETFD, FD_CLOEXEC) == 0);
			int flags = fcntl (fd, F_GETFL);
			Require (flags >= 0 && fcntl (fd, F_SETFL, flags | O_NONBLOCK) == 0);
			sockaddr_in address {};
			address.sin_family = AF_INET;
			address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
			address.sin_port = htons (service == Service::POP3 ? 7660 : 7659);
			if (connect (fd, reinterpret_cast<sockaddr *> (&address), sizeof (address)) < 0)
			{
				Require (errno == EINPROGRESS);
				Wait (POLLOUT);
				int error {};
				socklen_t size = sizeof (error);
				Require (getsockopt (fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && size == sizeof (error) && !error);
			}
		}

		Tunnel (const Tunnel &) = delete;
		Tunnel & operator= (const Tunnel &) = delete;
		~Tunnel () { OPENSSL_cleanse (m_Input.data (), m_Input.size ()); }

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
			std::string line;
			while (line.size () <= 2048)
			{
				if (m_Next == m_EndInput)
				{
					Wait (POLLIN);
					auto count = recv (m_Socket.fd, m_Input.data (), m_Input.size (), 0);
					if (count < 0 && Retry ()) continue;
					Require (count > 0);
					m_Next = 0;
					m_EndInput = static_cast<size_t> (count);
				}
				char c = m_Input[m_Next++];
				if (c == '\n')
				{
					Require (line.ends_with ('\r'));
					line.pop_back ();
					return line;
				}
				Require (c && !line.ends_with ('\r'));
				line += c;
			}
			throw Failure {};
		}
	};
}
