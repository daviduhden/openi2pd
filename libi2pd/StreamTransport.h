/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional delegated NTCP2 byte streams.
 */
#ifndef I2P_STREAM_TRANSPORT_H
#define I2P_STREAM_TRANSPORT_H

#include "DatagramTransport.h"
#include <optional>
#include <utility>
#if defined(__linux__)
#include <unistd.h>
#endif

namespace i2p::transport
{
/// Own one anonymous local socket until NTCP2 takes it.
class StreamHandle
{
public:
	explicit StreamHandle (int fd = -1) noexcept
		: m_Fd (fd)
	{
	}
	StreamHandle (const StreamHandle &) = delete;
	StreamHandle (StreamHandle && other) noexcept
		: m_Fd (other.Release ())
	{
	}
	StreamHandle & operator= (StreamHandle other) noexcept
	{
		std::swap (m_Fd, other.m_Fd);
		return *this;
	}
	~StreamHandle ()
	{
#if defined(__linux__)
		if (m_Fd >= 0) ::close (m_Fd);
#endif
	}
	int Get () const noexcept { return m_Fd; }
	/// Transfer ownership to the caller.
	int Release () noexcept { return std::exchange (m_Fd, -1); }

private:
	int m_Fd;
};

/// One generation, externally serialized startup and shutdown.
/// All queue operations are nonblocking with respect to network I/O.
class StreamTransport
{
public:
	struct Event
	{
		uint64_t attempt; // Zero for an incoming stream.
		DatagramAddress peer;
		StreamHandle handle; // Invalid on an outbound refusal.
	};
	virtual ~StreamTransport () = default;
	/// Bind zero to two listeners. The span is borrowed for this call.
	virtual bool Start (std::span<const DatagramAddress> local) = 0;
	/// Admit one increasing, nonzero attempt or return false.
	virtual bool Connect (uint64_t attempt, DatagramAddress remote) = 0;
	/// Take one completion. Destroying it discards the connection.
	virtual std::optional<Event> Next () = 0;
	virtual bool Running () const noexcept = 0;
	/// Close admission immediately. The pump retires asynchronously.
	virtual void Revoke () noexcept = 0;
	/// Join the pump and revoke every stream of this generation.
	virtual void Stop () = 0;
};
}
#endif
