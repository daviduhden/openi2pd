/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: bounded nonblocking loopback socket for optional desktop clients.
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <string_view>

namespace i2p::app
{
/// Single-owner, nonblocking IPv4 loopback stream socket. It never resolves a
/// host name and never binds a listener. The backend is POSIX sockets on Unix
/// and Winsock2 on Windows; both use the same absolute deadline contract.
class LocalSocket final
{
public:
	using Clock = std::chrono::steady_clock;

	enum class StartResult
	{
		Connected,
		InProgress,
		Failed
	};

	enum class WaitResult
	{
		Ready,
		Timeout,
		Stopped,
		Failed
	};

	enum class IoResult
	{
		Ok,
		WouldBlock,
		Closed,
		Failed
	};

	LocalSocket () = default;
	~LocalSocket () { Close (); }
	LocalSocket (const LocalSocket &) = delete;
	LocalSocket & operator= (const LocalSocket &) = delete;
	LocalSocket (LocalSocket && other) noexcept;
	LocalSocket & operator= (LocalSocket && other) noexcept;

	/// Create a nonblocking, non-inheritable IPv4 stream socket. The Winsock
	/// runtime is initialized once, before the first socket is created.
	bool Open () noexcept;
	void Close () noexcept;
	bool IsOpen () const noexcept { return m_Handle != InvalidHandle (); }

	/// Begin connecting to numeric 127.0.0.1 on @a port.
	StartResult StartConnect (std::uint16_t port) noexcept;

	/// Wait until any requested direction is ready, the deadline expires or
	/// @a stop is requested. A deadline at or before now polls once.
	WaitResult Wait (bool read, bool write, Clock::time_point deadline,
		const std::stop_token & stop = { }) noexcept;

	/// Read the pending SO_ERROR after a writable notification. Zero means
	/// the connection succeeded; a nonzero value is an OS error code.
	int FinishConnect () const noexcept;

	/// Return Ok/WouldBlock/Closed/Failed and fill @a count only for Ok.
	IoResult Receive (std::span<char> buffer, std::size_t & count) noexcept;
	IoResult Send (std::string_view data, std::size_t & count) noexcept;

private:
	// INVALID_SOCKET on Windows and a negative descriptor on Unix both
	// convert to a value outside the valid handle range.
	static constexpr std::uintptr_t InvalidHandle () noexcept { return ~std::uintptr_t { 0 }; }
	std::uintptr_t m_Handle = InvalidHandle ();
};
}
