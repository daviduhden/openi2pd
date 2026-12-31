/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: scripted loopback peer for the IRC socket adapter.
 * The peer uses an ephemeral port and never contacts a router.
 */

#include "irc/Tunnel.h"

#include <array>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace
{
using namespace openi2pd::irc;
using namespace std::chrono_literals;

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket InvalidSocket = INVALID_SOCKET;
using SocketLength = int;
#else
using NativeSocket = int;
constexpr NativeSocket InvalidSocket = -1;
using SocketLength = socklen_t;
#endif

int LastSocketError () noexcept
{
#ifdef _WIN32
	return WSAGetLastError ();
#else
	return errno;
#endif
}

bool Retryable (int error) noexcept
{
#ifdef _WIN32
	return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
	return error == EWOULDBLOCK || error == EAGAIN || error == EINTR;
#endif
}

void CloseSocket (NativeSocket handle) noexcept
{
#ifdef _WIN32
	closesocket (handle);
#else
	close (handle);
#endif
}

void ShutdownWrite (NativeSocket handle) noexcept
{
#ifdef _WIN32
	assert (shutdown (handle, SD_SEND) == 0);
#else
	assert (shutdown (handle, SHUT_WR) == 0);
#endif
}

#ifdef _WIN32
struct WinsockRuntime
{
	WSADATA data { };
	WinsockRuntime () { assert (WSAStartup (MAKEWORD (2, 2), &data) == 0); }
	~WinsockRuntime () { WSACleanup (); }
};
#endif

enum class WaitFor
{
	Read,
	Write
};

struct Descriptor
{
	NativeSocket value;
	explicit Descriptor (NativeSocket fd) : value (fd)
	{
		assert (value != InvalidSocket);
#ifdef _WIN32
		u_long mode = 1;
		assert (ioctlsocket (value, FIONBIO, &mode) == 0);
#else
		const int flags = fcntl (value, F_GETFL);
		assert (flags >= 0 && fcntl (value, F_SETFL, flags | O_NONBLOCK) == 0);
#endif
	}
	Descriptor (const Descriptor &) = delete;
	Descriptor & operator= (const Descriptor &) = delete;
	~Descriptor () { CloseSocket (value); }
};

struct Peer
{
	Descriptor listener { socket (AF_INET, SOCK_STREAM, IPPROTO_TCP) };
	std::uint16_t port;
	const Session::Time deadline = Session::Clock::now () + 20s;

	explicit Peer (bool listening = true)
	{
		sockaddr_in address { };
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
		SocketLength length = static_cast<SocketLength> (sizeof (address));
		assert (bind (listener.value, reinterpret_cast<sockaddr *> (&address), length) == 0);
		if (listening) assert (listen (listener.value, 1) == 0);
		assert (getsockname (listener.value, reinterpret_cast<sockaddr *> (&address), &length) == 0);
		assert (length == static_cast<SocketLength> (sizeof (address)));
		port = ntohs (address.sin_port);
		assert (port >= 1024);
	}

	void Wait (NativeSocket fd, WaitFor direction) const
	{
		assert (Session::Clock::now () < deadline);
#ifdef _WIN32
		fd_set reads, writes;
		FD_ZERO (&reads);
		FD_ZERO (&writes);
		if (direction == WaitFor::Read) FD_SET (fd, &reads);
		else FD_SET (fd, &writes);
		timeval interval { };
		interval.tv_usec = 5000;
		const int ready = select (0, direction == WaitFor::Read ? &reads : nullptr,
			direction == WaitFor::Write ? &writes : nullptr, nullptr, &interval);
		assert (ready >= 0 || LastSocketError () == WSAEINTR);
#else
		pollfd item { fd, static_cast<short> (direction == WaitFor::Read ? POLLIN : POLLOUT), 0 };
		const int ready = poll (&item, 1, 5);
		assert (ready >= 0 || errno == EINTR);
#endif
	}

	NativeSocket Accept (Tunnel & tunnel, Session & session, std::stop_token stop = { }) const
	{
		assert (session.Command ("/connect"));
		for (;;)
		{
			tunnel.Poll (session, stop);
			Wait (listener.value, WaitFor::Read);
			sockaddr_in remote { };
			SocketLength length = static_cast<SocketLength> (sizeof (remote));
			const NativeSocket fd = accept (listener.value, reinterpret_cast<sockaddr *> (&remote), &length);
			if (fd == InvalidSocket)
			{
				assert (Retryable (LastSocketError ()));
				continue;
			}
			assert (length == static_cast<SocketLength> (sizeof (remote)) && remote.sin_family == AF_INET);
			assert (remote.sin_addr.s_addr == htonl (INADDR_LOOPBACK));
			return fd;
		}
	}

	void Expect (NativeSocket fd, Tunnel & tunnel, Session & session, std::string_view expected) const
	{
		std::array<char, 1024> scratch { };
		while (!expected.empty ())
		{
			tunnel.Poll (session);
			Wait (fd, WaitFor::Read);
#ifdef _WIN32
			const int count = recv (fd, scratch.data (), static_cast<int> (scratch.size ()), 0);
#else
			const auto count = recv (fd, scratch.data (), scratch.size (), 0);
#endif
			if (count < 0 && Retryable (LastSocketError ())) continue;
			assert (count > 0);
			const auto received = static_cast<std::size_t> (count);
			assert (expected.starts_with (std::string_view (scratch.data (), received)));
			expected.remove_prefix (received);
		}
	}

	void Send (NativeSocket fd, std::string_view input) const
	{
		while (!input.empty ())
		{
			Wait (fd, WaitFor::Write);
#ifdef _WIN32
			const int count = send (fd, input.data (), static_cast<int> (input.size ()), 0);
#else
			const auto count = send (fd, input.data (), input.size (), 0);
#endif
			if (count < 0 && Retryable (LastSocketError ())) continue;
			assert (count > 0);
			input.remove_prefix (static_cast<std::size_t> (count));
		}
	}
};

void Exchange ()
{
	Peer peer;
	Session session ({ "irc.test.i2p", peer.port, "Fixture", { "#test" }, false, Privacy::Block, { } });
	unsigned int checks = 0;
	Tunnel tunnel ([&] (const Configuration & config, bool connected)
		{
			assert (config.port == peer.port && config.destination == "irc.test.i2p");
			assert (connected == (checks % 2 == 1) && session.Pending ().empty ());
			assert (session.State () == Phase::Connecting);
			++checks;
			return true;
		});
	constexpr std::string_view registration = "CAP LS 302\r\nNICK Fixture\r\nUSER guest 0 * :guest\r\n";
	{
		Descriptor client (peer.Accept (tunnel, session));
		peer.Expect (client.value, tunnel, session, registration);
		assert (checks == 2);
		peer.Send (client.value, "PING :probe\r");
		tunnel.Poll (session);
		assert (session.State () == Phase::Registering);
		peer.Send (client.value, "\n:srv 001 Fixture :ok\r\n");
		peer.Expect (client.value, tunnel, session, "PONG :probe\r\nJOIN #test\r\n");
		peer.Send (client.value, ":Fixture JOIN #test\r\n:Peer PRIVMSG #test :final\r\n:Peer PRIVMSG #test :partial");
		ShutdownWrite (client.value);
		while (session.State () == Phase::Online)
		{
			tunnel.Poll (session);
			peer.Wait (client.value, WaitFor::Read);
		}
		assert (session.State () == Phase::Offline && session.Target ().empty ());
		assert (!session.Events ().empty () && session.Events ().back ().text == "final");
	}
	{
		Descriptor client (peer.Accept (tunnel, session));
		peer.Expect (client.value, tunnel, session, registration);
		assert (checks == 4);
		peer.Send (client.value, ":srv 001 Fixture :ok\r\n");
		peer.Expect (client.value, tunnel, session, "JOIN #test\r\n");
		assert (session.Command ("/quit"));
		peer.Expect (client.value, tunnel, session, "QUIT :leaving\r\n");
		assert (session.State () == Phase::Closed && session.Pending ().empty ());
	}
}

void BeforeConnectRefused ()
{
	Peer peer;
	const Configuration config { "irc.test.i2p", peer.port, "Fixture", { }, false, Privacy::Block, { } };
	enum class Reason { Absent, Denied, Unavailable, Stopped };
	for (const auto reason : { Reason::Absent, Reason::Denied, Reason::Unavailable, Reason::Stopped })
	{
		Session session (config);
		std::stop_source stop;
		unsigned int calls = 0;
		Tunnel::Verify verify;
		if (reason != Reason::Absent)
			verify = [&] (const Configuration &, bool connected)
			{
				assert (!connected);
				++calls;
				if (reason == Reason::Unavailable) throw 1;
				if (reason == Reason::Stopped) stop.request_stop ();
				return reason == Reason::Stopped;
			};
		Tunnel tunnel (verify);
		assert (session.Command ("/connect"));
		tunnel.Poll (session, stop.get_token ());
		assert (calls == (reason == Reason::Absent ? 0u : 1u));
		assert (session.State () == Phase::Offline && session.Pending ().empty ());
		fd_set reads;
		FD_ZERO (&reads);
		FD_SET (peer.listener.value, &reads);
		timeval zero { };
#ifdef _WIN32
		const int nfds = 0;
#else
		const int nfds = peer.listener.value + 1;
#endif
		assert (select (nfds, &reads, nullptr, nullptr, &zero) == 0);
	}
}

void AfterConnectRefused (bool cancel)
{
	Peer peer;
	const Configuration config { "irc.test.i2p", peer.port, "Fixture", { }, false, Privacy::Block, { } };
	std::stop_source stop;
	Session changed (config);
	unsigned int calls = 0;
	Tunnel tunnel ([&] (const Configuration &, bool connected)
		{
			assert (changed.Pending ().empty () && changed.State () == Phase::Connecting);
			++calls;
			if (connected && cancel) stop.request_stop ();
			return !connected || cancel;
		});
	Descriptor client (peer.Accept (tunnel, changed, stop.get_token ()));
	while (changed.State () == Phase::Connecting)
	{
		tunnel.Poll (changed, stop.get_token ());
		peer.Wait (client.value, WaitFor::Read);
	}
	assert (calls == 2 && changed.State () == Phase::Offline && changed.Pending ().empty ());
	// A refused second check must close without sending even the initial
	// CAP line. Observe actual EOF, independent of scheduler timing.
	for (;;)
	{
		peer.Wait (client.value, WaitFor::Read);
		char byte = 0;
		const auto read = recv (client.value, &byte, 1, 0);
		if (read < 0 && Retryable (LastSocketError ())) continue;
		assert (read == 0);
		break;
	}
}

void Replacement ()
{
	Peer peer;
	const Configuration config { "irc.test.i2p", peer.port, "Fixture", { }, false, Privacy::Block, { } };
	std::optional<Session> slot;
	unsigned int checks = 0;
	Tunnel tunnel ([&] (const Configuration &, bool connected)
		{
			assert (connected == (checks % 2 == 1));
			++checks;
			return true;
		});
	constexpr std::string_view registration = "CAP LS 302\r\nNICK Fixture\r\nUSER guest 0 * :guest\r\n";
	auto & first = slot.emplace (config);
	Descriptor previous (peer.Accept (tunnel, first));
	peer.Expect (previous.value, tunnel, first, registration);
	// Construct a new session in the same storage. Its first connection
	// has the same numeric epoch, but must obtain a different socket.
	auto & second = slot.emplace (config);
	Descriptor current (peer.Accept (tunnel, second));
	peer.Expect (current.value, tunnel, second, registration);
	assert (checks == 4);
}

void ConnectionFailure ()
{
	// Retain the bound TCP port without listening. No process can take
	// the route between selecting the port and observing a failed dial.
	Peer peer (false);
	Session session ({ "irc.test.i2p", peer.port, "Fixture", { }, false, Privacy::Block, { } });
	unsigned int checks = 0;
	Tunnel tunnel ([&] (const Configuration &, bool connected)
		{
			assert (!connected);
			++checks;
			return true;
		});
	assert (session.Command ("/connect"));
	while (session.State () == Phase::Connecting)
	{
		tunnel.Poll (session);
		std::this_thread::sleep_for (1ms);
	}
	assert (checks == 1 && session.State () == Phase::Offline && session.Pending ().empty ());
}
}

int main ()
{
#ifdef _WIN32
	WinsockRuntime winsock;
#else
	std::signal (SIGPIPE, SIG_IGN);
#endif
	Exchange ();
	BeforeConnectRefused ();
	AfterConnectRefused (false);
	AfterConnectRefused (true);
	Replacement ();
	ConnectionFailure ();
}
