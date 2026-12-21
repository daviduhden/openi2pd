/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional external datagram transport.
 */

#ifndef I2P_DATAGRAM_TRANSPORT_H
#define I2P_DATAGRAM_TRANSPORT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace i2p::transport
{
/// Network-order address bytes, zero padded for IPv4.
/// Scope identifiers and host names cannot cross this interface.
struct DatagramAddress
{
	std::array<uint8_t, 16> ip { };
	uint16_t port = 0;
	bool v6 = false;
};

/// A single transport generation. No keys or session state cross
/// this boundary. Start and Stop must be externally serialized.
class DatagramTransport
{
public:
	using Bytes = std::span<const uint8_t>;
	using Receiver = std::function<void (const DatagramAddress &, Bytes)>;
	using Sent = std::function<void (size_t)>;
	virtual ~DatagramTransport () = default;

	/// Bind once. Address and byte spans are borrowed only during
	/// each call. Callbacks run on the I/O thread until Stop.
	virtual bool Start (std::span<const DatagramAddress> local, Receiver receive, Sent sent) = 0;
	/// Queue a copy without waiting for I/O. True means admitted.
	virtual bool Send (const DatagramAddress & remote, Bytes packet) = 0;
	/// Return zero on failure or for an unbound family.
	virtual uint16_t Port (bool v6) const noexcept = 0;
	/// Revoke admission and join I/O outside callbacks.
	virtual void Stop () = 0;
};
}
#endif
