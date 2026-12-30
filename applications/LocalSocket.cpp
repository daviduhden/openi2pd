/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded nonblocking loopback socket for optional desktop clients.
 */

#include "LocalSocket.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <limits>
#include <mutex>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace i2p::app
{
namespace
{
#ifdef _WIN32
	bool InitializeWinsock () noexcept
	{
		// Keep a successful runtime initialization for the process lifetime.
		// Unloading Winsock while another socket or thread is still in flight
		// is not safe; the OS releases the runtime on process exit. A failed
		// attempt may be retried by a later independent socket.
		static std::mutex mutex;
		static bool ready = false;
		std::lock_guard lock (mutex);
		if (!ready)
		{
			WSADATA data { };
			ready = WSAStartup (MAKEWORD (2, 2), &data) == 0;
		}
		return ready;
	}

	int SocketError () noexcept
	{
		return WSAGetLastError ();
	}

	bool Interrupted (int error) noexcept
	{
		return error == WSAEINTR;
	}

	bool WouldBlock (int error) noexcept
	{
		return error == WSAEWOULDBLOCK || error == WSAEINTR;
	}

	bool InProgress (int error) noexcept
	{
		return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEINTR;
	}

	SOCKET Native (std::uintptr_t value) noexcept
	{
		return static_cast<SOCKET> (value);
	}

	bool SelectReady (SOCKET handle, bool read, bool write, std::chrono::milliseconds timeout, int & result) noexcept
	{
		fd_set reads, writes, errors;
		FD_ZERO (&reads);
		FD_ZERO (&writes);
		FD_ZERO (&errors);
		if (read) FD_SET (handle, &reads);
		if (write) FD_SET (handle, &writes);
		FD_SET (handle, &errors);
		timeval interval { };
		if (timeout.count () > 0)
		{
			const auto seconds = timeout.count () / 1000;
			interval.tv_sec = static_cast<long> (std::min<long long> (seconds, LONG_MAX));
			interval.tv_usec = static_cast<long> ((timeout.count () % 1000) * 1000);
		}
		result = ::select (0, read ? &reads : nullptr, write ? &writes : nullptr, &errors, &interval);
		if (result <= 0) return false;
		return (read && FD_ISSET (handle, &reads)) || (write && FD_ISSET (handle, &writes))
			|| FD_ISSET (handle, &errors);
	}
#else
	bool InitializeWinsock () noexcept { return true; }

	int SocketError () noexcept { return errno; }

	bool Interrupted (int error) noexcept
	{
		return error == EINTR;
	}

	bool WouldBlock (int error) noexcept
	{
		return error == EAGAIN || error == EWOULDBLOCK || error == EINTR;
	}

	bool InProgress (int error) noexcept
	{
		return error == EINPROGRESS || error == EINTR;
	}

	int Native (std::uintptr_t value) noexcept
	{
		return static_cast<int> (value);
	}

	bool SelectReady (int descriptor, bool read, bool write, std::chrono::milliseconds timeout, int & result) noexcept
	{
		pollfd item { descriptor, static_cast<short> ((read ? POLLIN : 0) | (write ? POLLOUT : 0)), 0 };
		const auto milliseconds = std::min<long long> (timeout.count (), INT_MAX);
		result = ::poll (&item, 1, static_cast<int> (milliseconds));
		if (result <= 0) return false;
		return (read && (item.revents & POLLIN)) || (write && (item.revents & POLLOUT))
			|| (item.revents & (POLLERR | POLLHUP | POLLNVAL));
	}
#endif

	std::chrono::milliseconds WaitInterval (std::chrono::steady_clock::time_point deadline) noexcept
	{
		using namespace std::chrono_literals;
		const auto now = std::chrono::steady_clock::now ();
		if (deadline <= now) return 0ms;
		if (deadline == std::chrono::steady_clock::time_point::max ()) return 200ms;
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now);
		if (remaining <= 0ms) return 1ms;
		// Wake periodically so cancellation does not have to wait for the
		// complete remote timeout.
		return std::min (remaining, 200ms);
	}
}

LocalSocket::LocalSocket (LocalSocket && other) noexcept
	: m_Handle (std::exchange (other.m_Handle, InvalidHandle ()))
{
}

LocalSocket & LocalSocket::operator= (LocalSocket && other) noexcept
{
	if (this != &other)
	{
		Close ();
		m_Handle = std::exchange (other.m_Handle, InvalidHandle ());
	}
	return *this;
}

bool LocalSocket::Open () noexcept
{
	Close ();
	if (!InitializeWinsock ()) return false;
#ifdef _WIN32
	SOCKET handle = WSASocketW (AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
		WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
	if (handle == INVALID_SOCKET && SocketError () == WSAEINVAL)
	{
		handle = WSASocketW (AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
		if (handle != INVALID_SOCKET
			&& !SetHandleInformation (reinterpret_cast<HANDLE> (handle), HANDLE_FLAG_INHERIT, 0))
		{
			closesocket (handle);
			return false;
		}
	}
	if (handle == INVALID_SOCKET) return false;
	u_long mode = 1;
	if (ioctlsocket (handle, FIONBIO, &mode) != 0)
	{
		closesocket (handle);
		return false;
	}
	m_Handle = static_cast<std::uintptr_t> (handle);
	return true;
#else
	const int descriptor = ::socket (AF_INET, SOCK_STREAM, 0);
	if (descriptor < 0) return false;
	const int descriptorFlags = ::fcntl (descriptor, F_GETFD);
	const int statusFlags = ::fcntl (descriptor, F_GETFL);
	if (descriptorFlags < 0 || statusFlags < 0
		|| ::fcntl (descriptor, F_SETFD, descriptorFlags | FD_CLOEXEC) != 0
		|| ::fcntl (descriptor, F_SETFL, statusFlags | O_NONBLOCK) != 0)
	{
		::close (descriptor);
		return false;
	}
#ifdef SO_NOSIGPIPE
	const int enabled = 1;
	if (::setsockopt (descriptor, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof (enabled)) != 0)
	{
		::close (descriptor);
		return false;
	}
#endif
	m_Handle = static_cast<std::uintptr_t> (descriptor);
	return true;
#endif
}

void LocalSocket::Close () noexcept
{
	if (!IsOpen ()) return;
#ifdef _WIN32
	closesocket (Native (m_Handle));
#else
	::close (Native (m_Handle));
#endif
	m_Handle = InvalidHandle ();
}

LocalSocket::StartResult LocalSocket::StartConnect (std::uint16_t port) noexcept
{
	if (!IsOpen () || port == 0) return StartResult::Failed;
	sockaddr_in address { };
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
	address.sin_port = htons (port);
#ifdef _WIN32
	const int length = static_cast<int> (sizeof (address));
#else
	const socklen_t length = static_cast<socklen_t> (sizeof (address));
#endif
	const auto result = ::connect (Native (m_Handle), reinterpret_cast<const sockaddr *> (&address), length);
	if (result == 0) return StartResult::Connected;
	const auto error = SocketError ();
	return InProgress (error) ? StartResult::InProgress : StartResult::Failed;
}

LocalSocket::WaitResult LocalSocket::Wait (bool read, bool write, Clock::time_point deadline,
	const std::stop_token & stop) noexcept
{
	if (!IsOpen ()) return WaitResult::Failed;
	if (!read && !write) return WaitResult::Timeout;
	const auto now = Clock::now ();
	const bool immediate = deadline != Clock::time_point::max () && deadline <= now;
	for (;;)
	{
		if (stop.stop_requested ()) return WaitResult::Stopped;
		const auto interval = immediate ? std::chrono::milliseconds (0) : WaitInterval (deadline);
		int ready = 0;
		(void)SelectReady (Native (m_Handle), read, write, interval, ready);
		if (ready > 0) return WaitResult::Ready;
		if (ready < 0)
		{
			if (Interrupted (SocketError ()))
			{
				if (stop.stop_requested ()) return WaitResult::Stopped;
				if (immediate) return WaitResult::Timeout;
				continue;
			}
			if (!stop.stop_requested ()) return WaitResult::Failed;
			return WaitResult::Stopped;
		}
		if (immediate) return WaitResult::Timeout;
		if (deadline != Clock::time_point::max () && Clock::now () >= deadline) return WaitResult::Timeout;
		if (stop.stop_requested ()) return WaitResult::Stopped;
	}
}

int LocalSocket::FinishConnect () const noexcept
{
	if (!IsOpen ()) return 1;
	int error = 0;
#ifdef _WIN32
	int length = static_cast<int> (sizeof (error));
	if (::getsockopt (Native (m_Handle), SOL_SOCKET, SO_ERROR, reinterpret_cast<char *> (&error), &length) != 0)
		return SocketError () == 0 ? 1 : SocketError ();
#else
	socklen_t length = static_cast<socklen_t> (sizeof (error));
	if (::getsockopt (Native (m_Handle), SOL_SOCKET, SO_ERROR, &error, &length) != 0)
		return SocketError () == 0 ? 1 : SocketError ();
#endif
	return length == static_cast<decltype (length)> (sizeof (error)) ? error : 1;
}

LocalSocket::IoResult LocalSocket::Receive (std::span<char> buffer, std::size_t & count) noexcept
{
	count = 0;
	if (!IsOpen () || buffer.empty () || buffer.size () > static_cast<std::size_t> (INT_MAX)) return IoResult::Failed;
#ifdef _WIN32
	const int received = ::recv (Native (m_Handle), buffer.data (), static_cast<int> (buffer.size ()), 0);
#else
	const auto received = ::recv (Native (m_Handle), buffer.data (), buffer.size (), 0);
#endif
	if (received > 0)
	{
		count = static_cast<std::size_t> (received);
		return IoResult::Ok;
	}
	if (received == 0) return IoResult::Closed;
	const auto error = SocketError ();
	return WouldBlock (error) ? IoResult::WouldBlock : IoResult::Failed;
}

LocalSocket::IoResult LocalSocket::Send (std::string_view data, std::size_t & count) noexcept
{
	count = 0;
	if (!IsOpen () || data.empty () || data.size () > static_cast<std::size_t> (INT_MAX)) return IoResult::Failed;
#ifdef _WIN32
	const int sent = ::send (Native (m_Handle), data.data (), static_cast<int> (data.size ()), 0);
#else
#ifdef MSG_NOSIGNAL
	constexpr int flags = MSG_NOSIGNAL;
#else
	constexpr int flags = 0;
#endif
	const auto sent = ::send (Native (m_Handle), data.data (), data.size (), flags);
#endif
	if (sent > 0)
	{
		count = static_cast<std::size_t> (sent);
		return IoResult::Ok;
	}
	const auto error = SocketError ();
	return WouldBlock (error) ? IoResult::WouldBlock : IoResult::Failed;
}
}
