/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: BOB.
 *
 * Implements the line-oriented BOB command protocol for creating
 * nicknamed destinations and their TCP-to-I2P tunnels, including key,
 * lookup, ping and proxy commands. Operands are parsed with
 * fixed-length bounds on the command channel's service thread.
 *
 */

#include <string.h>
#include <algorithm>
#include <charconv>
#include <cerrno>
#include <chrono>
#include <vector>
#include "Log.h"
#include "ClientContext.h"
#include "Config.h"
#include "util.h"
#include "BOB.h"
#include "Random.h"

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace i2p
{
namespace client
{
	// A completed line is stored separately from the pending tail so a read
	// that completes a near-limit line still preserves the next line. Both
	// buffers are bounded: a completed line holds at most
	// BOB_MAX_COMMAND_LINE+1 bytes and the pending tail at most the same.
	BOBCommandLineReader::Result BOBCommandLineReader::Feed (std::string_view bytes)
	{
		constexpr size_t capacity = BOB_MAX_COMMAND_LINE + 1;
		const bool hasQueuedLine = m_HasCompletedLine || m_Pending.find ('\n') != std::string::npos;
		if (hasQueuedLine)
		{
			// The caller normally takes a completed line before feeding
			// again; if it does not, refuse input that would exceed the
			// bounded tail rather than silently dropping bytes.
			if (m_Pending.size () > capacity || bytes.size () > capacity - m_Pending.size ()) return Result::Overflow;
			m_Pending.append (bytes);
			return Result::Complete;
		}

		const auto newline = bytes.find ('\n');
		if (newline == std::string_view::npos)
		{
			if (m_Pending.size () > BOB_MAX_COMMAND_LINE || bytes.size () > BOB_MAX_COMMAND_LINE - m_Pending.size ())
			{
				// Keep the stored prefix bounded for diagnostics and tests.
				const size_t room = m_Pending.size () < capacity ? capacity - m_Pending.size () : 0;
				m_Pending.append (bytes.substr (0, std::min (room, bytes.size ())));
				return Result::Overflow;
			}
			m_Pending.append (bytes);
			return Result::Incomplete;
		}

		// A line longer than the limit is rejected even if it does end.
		if (m_Pending.size () > BOB_MAX_COMMAND_LINE || newline > BOB_MAX_COMMAND_LINE - m_Pending.size ())
		{
			const size_t room = m_Pending.size () < capacity ? capacity - m_Pending.size () : 0;
			m_Pending.append (bytes.substr (0, std::min (room, bytes.size ())));
			return Result::Overflow;
		}

		const auto tail = bytes.substr (newline + 1);
		if (tail.size () > capacity
			|| (tail.find ('\n') == std::string_view::npos && tail.size () > BOB_MAX_COMMAND_LINE))
			return Result::Overflow;

		m_CompletedLine.assign (m_Pending);
		m_CompletedLine.append (bytes.substr (0, newline + 1));
		m_HasCompletedLine = true;
		m_Pending.assign (tail);
		return Result::Complete;
	}

	std::string BOBCommandLineReader::TakeLine ()
	{
		if (m_HasCompletedLine)
		{
			std::string line = std::move (m_CompletedLine);
			m_CompletedLine.clear ();
			m_HasCompletedLine = false;
			if (!line.empty () && line.back () == '\n') line.pop_back ();
			// Strip the optional CR of a CRLF peer (Transmission does this).
			if (!line.empty () && line.back () == '\r') line.pop_back ();
			return line;
		}
		const auto newline = m_Pending.find ('\n');
		if (newline == std::string::npos) return { };
		std::string line = m_Pending.substr (0, newline);
		m_Pending.erase (0, newline + 1);
		// Strip the optional CR of a CRLF peer (Transmission does this).
		if (!line.empty () && line.back () == '\r') line.pop_back ();
		return line;
	}

	BOBPortResult ParseBOBPort (std::string_view operand, uint16_t & port)
	{
		port = 0;
		if (operand.empty ()) return BOBPortResult::Empty;
		if (operand.size () > 5) return BOBPortResult::OutOfRange;
		unsigned value = 0;
		const auto * const first = operand.data ();
		const auto * const last = first + operand.size ();
		const auto result = std::from_chars (first, last, value);
		if (result.ec == std::errc::result_out_of_range) return BOBPortResult::OutOfRange;
		if (result.ec != std::errc () || result.ptr != last) return BOBPortResult::Invalid;
		if (value > 65535) return BOBPortResult::OutOfRange;
		port = static_cast<uint16_t> (value);
		return BOBPortResult::Ok;
	}

	bool IsValidBOBHostname (std::string_view host)
	{
		if (host.empty () || host.size () > 253) return false;
		if (IsI2PHost (host)) return false;
		const auto numericLabel = [] (std::string_view label)
		{
			const bool hex = label.size () > 2 && label[0] == '0' && (label[1] == 'x' || label[1] == 'X');
			for (std::size_t i = hex ? 2 : 0; i < label.size (); ++i)
			{
				const unsigned char c = label[i];
				const bool digit = c >= '0' && c <= '9';
				const bool hexDigit = digit || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
				if (hex ? !hexDigit : !digit) return false;
			}
			return true;
		};
		bool numericLike = true;
		std::size_t start = 0;
		for (;;)
		{
			const auto dot = host.find ('.', start);
			const auto end = dot == std::string_view::npos ? host.size () : dot;
			const auto length = end - start;
			if (!length || length > 63) return false;
			if (host[start] == '-' || host[end - 1] == '-') return false;
			if (!numericLabel (host.substr (start, length))) numericLike = false;
			for (std::size_t i = start; i < end; ++i)
			{
				const unsigned char c = host[i];
				if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
					return false;
			}
			if (dot == std::string_view::npos) return !numericLike;
			start = end + 1;
			if (start >= host.size ()) return false;
		}
	}

	BOBHostKind ClassifyBOBHost (std::string_view host, boost::asio::ip::address & address)
	{
		address = boost::asio::ip::address ();
		if (host.empty ()) return BOBHostKind::Empty;
		boost::system::error_code ec;
		auto parsed = boost::asio::ip::make_address (host, ec);
		if (!ec)
		{
			// Some Windows parsers accept numeric shorthand, hexadecimal and
			// leading-zero IPv4 aliases (127.1, 0x7f.0.0.1, 017.0.0.1). Only
			// a canonical dotted quad is a BOB IPv4 literal; reject aliases on
			// every platform instead of relying on the local resolver stack.
			if (parsed.is_v4 () && host != parsed.to_string ()) return BOBHostKind::Invalid;
			address = parsed;
			return BOBHostKind::Literal;
		}
		// Preserve the literal-only refusal for numeric shorthand aliases;
		// they must not silently become a hostname lookup.
		if (host.find (':') != std::string_view::npos) return BOBHostKind::Invalid;
		if (host.find_first_not_of ("0123456789.") == std::string_view::npos) return BOBHostKind::Invalid;
		if (!IsValidBOBHostname (host)) return BOBHostKind::Invalid;
		return BOBHostKind::Hostname;
	}

	bool TryAcquireBOBSession (BOBAdmissionState & state)
	{
		size_t current = state.active.load (std::memory_order_relaxed);
		do
		{
			if (current >= BOB_MAX_CONCURRENT_SESSIONS) return false;
		} while (!state.active.compare_exchange_weak (
			current, current + 1, std::memory_order_acq_rel, std::memory_order_relaxed));
		return true;
	}

	void ReleaseBOBSession (BOBAdmissionState & state)
	{
		size_t current = state.active.load (std::memory_order_relaxed);
		while (current > 0
			&& !state.active.compare_exchange_weak (
				current, current - 1, std::memory_order_acq_rel, std::memory_order_relaxed))
		{
		}
	}

	bool ResolveBOBAllowGetKeys (bool optionFound, bool optionValue)
	{
		return optionFound && optionValue;
	}

	namespace
	{
		// Strict small unsigned parse for the optional key-type operands.
		bool ParseSmallUnsigned (std::string_view text, unsigned & value)
		{
			value = 0;
			if (text.empty () || text.size () > 9) return false;
			unsigned parsed = 0;
			const auto * const first = text.data ();
			const auto * const last = first + text.size ();
			const auto result = std::from_chars (first, last, parsed);
			if (result.ec != std::errc () || result.ptr != last) return false;
			value = parsed;
			return true;
		}

		// The command listener is an INET socket, so a per-user peer
		// credential is not universally available. Linux enforces
		// same-effective-UID through SO_PEERCRED (falling back only when
		// the kernel reports that the socket family lacks it); every
		// accepted peer must be loopback. The private-key reply also
		// needs an explicit operator opt-in.
		bool IsTrustedCommandPeer (boost::asio::ip::tcp::socket & socket)
		{
			boost::system::error_code ec;
			const auto peer = socket.remote_endpoint (ec);
			if (ec || !peer.address ().is_loopback ()) return false;
#if defined(__linux__)
			struct ucred credentials { };
			socklen_t length = sizeof (credentials);
			if (getsockopt (socket.native_handle (), SOL_SOCKET, SO_PEERCRED, &credentials, &length) == 0)
			{
				if (length != sizeof (credentials) || credentials.uid != geteuid ()) return false;
			}
			else
			{
				// EOPNOTSUPP/ENOPROTOOPT: this socket family does not expose a
				// peer credential here. The loopback check above is then the
				// only admission rule, which is why the private-key reply also
				// needs an explicit operator opt-in.
				if (errno != EOPNOTSUPP && errno != ENOPROTOOPT) return false;
			}
#endif
			return true;
		}
	}

	void BOBI2PTunnelIncomingConnection::Established ()
	{
		auto stream = GetStream ();
		if (!stream)
		{
			LogPrint (eLogError, "BOB: Established connection has no stream");
			Terminate ();
			return;
		}
		if (m_IsQuiet)
			StreamReceive ();
		else
		{
			// send destination first like received from I2P
			auto identity = stream->GetRemoteIdentity ();
			if (!identity)
			{
				LogPrint (eLogError, "BOB: Remote identity is missing");
				Terminate ();
				return;
			}
			const std::string dest = identity->ToBase64 () + "\n";
			// The guard must cover the buffer that is actually filled and
			// forwarded: the identity line is copied into m_StreamBuffer
			// (I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE bytes), not into the
			// smaller socket receive buffer. Forwarding dest.size() after a
			// skipped copy would publish stale bytes from the stream buffer.
			if (dest.size () > I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE)
			{
				LogPrint (eLogError, "BOB: Remote identity does not fit the stream buffer");
				Terminate ();
				return;
			}
			memcpy (GetStreamBuffer (), dest.data (), dest.size ());
			HandleStreamReceive (boost::system::error_code (), dest.size ());
		}
		Receive ();
	}

	BOBI2PInboundTunnel::BOBI2PInboundTunnel (
		const boost::asio::ip::tcp::endpoint & ep, std::shared_ptr<ClientDestination> localDestination)
		: BOBI2PTunnel (localDestination)
		, m_Acceptor (localDestination->GetService (), ep)
	{
	}

	BOBI2PInboundTunnel::~BOBI2PInboundTunnel ()
	{
		Stop ();
	}

	void BOBI2PInboundTunnel::Start ()
	{
		if (!m_Stopped.exchange (false, std::memory_order_acq_rel)) return;
		m_Acceptor.listen ();
		I2PService::Start ();
		Accept ();
	}

	void BOBI2PInboundTunnel::Stop ()
	{
		std::vector<std::shared_ptr<AddressReceiver>> receivers;
		{
			std::lock_guard lock (m_AdmissionMutex);
			if (m_Stopped.exchange (true, std::memory_order_acq_rel)) return;
			receivers.assign (m_Receivers.begin (), m_Receivers.end ());
			m_Receivers.clear ();
		}
		boost::system::error_code ec;
		m_Acceptor.cancel (ec);
		m_Acceptor.close (ec);
		for (const auto & receiver : receivers)
			if (receiver && receiver->socket) receiver->socket->close (ec);
		I2PService::Stop ();
		ClearHandlers ();
	}

	void BOBI2PInboundTunnel::Accept ()
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		auto receiver = std::make_shared<AddressReceiver> ();
		receiver->socket = std::make_shared<boost::asio::ip::tcp::socket> (GetService ());
		{
			std::lock_guard lock (m_AdmissionMutex);
			if (m_Stopped.load (std::memory_order_acquire)) return;
			m_Receivers.insert (receiver);
		}
		auto weak = std::weak_ptr<BOBI2PInboundTunnel> (
			std::static_pointer_cast<BOBI2PInboundTunnel> (I2PService::shared_from_this ()));
		m_Acceptor.async_accept (*receiver->socket,
			[weak, receiver] (const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock ()) self->HandleAccept (ecode, receiver);
			});
	}

	void BOBI2PInboundTunnel::HandleAccept (
		const boost::system::error_code & ecode, std::shared_ptr<AddressReceiver> receiver)
	{
		if (!ecode && !m_Stopped.load (std::memory_order_acquire))
		{
			Accept ();
			ReceiveAddress (receiver);
		}
		else
			CloseReceiver (receiver);
	}

	void BOBI2PInboundTunnel::ReceiveAddress (std::shared_ptr<AddressReceiver> receiver)
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		auto weak = std::weak_ptr<BOBI2PInboundTunnel> (
			std::static_pointer_cast<BOBI2PInboundTunnel> (I2PService::shared_from_this ()));
		receiver->socket->async_read_some (boost::asio::buffer (receiver->buffer + receiver->bufferOffset,
											   BOB_COMMAND_BUFFER_SIZE - receiver->bufferOffset),
			[weak, receiver] (const boost::system::error_code & ecode, std::size_t transferred)
			{
				if (auto self = weak.lock ()) self->HandleReceivedAddress (ecode, transferred, receiver);
			});
	}

	void BOBI2PInboundTunnel::HandleReceivedAddress (const boost::system::error_code & ecode,
		std::size_t bytes_transferred, std::shared_ptr<AddressReceiver> receiver)
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		if (ecode)
		{
			LogPrint (eLogError, "BOB: Inbound tunnel read error: ", ecode.message ());
			CloseReceiver (receiver);
		}
		else
		{
			receiver->bufferOffset += bytes_transferred;
			receiver->buffer[receiver->bufferOffset] = 0;
			char * eol = strchr (receiver->buffer, '\n');
			if (eol)
			{
				*eol = 0;
				if (eol != receiver->buffer && eol[-1] == '\r')
					eol[-1] = 0; // workaround for Transmission, it sends '\r\n' terminated address
				receiver->data = (uint8_t *)eol + 1;
				receiver->dataLen = receiver->bufferOffset - (eol - receiver->buffer + 1);
				auto addr = context.GetAddressBook ().GetAddress (receiver->buffer);
				if (!addr)
				{
					LogPrint (eLogError, "BOB: Inbound address not found");
					CloseReceiver (receiver);
					return;
				}
				if (addr->IsIdentHash ())
				{
					auto leaseSet = GetLocalDestination ()->FindLeaseSet (addr->identHash);
					if (leaseSet)
						CreateConnection (receiver, leaseSet);
					else
					{
						auto weak = std::weak_ptr<BOBI2PInboundTunnel> (
							std::static_pointer_cast<BOBI2PInboundTunnel> (I2PService::shared_from_this ()));
						// Stop() removes and closes pending receivers. Do not
						// let a lookup keep the socket alive after that cleanup.
						auto weakReceiver = std::weak_ptr<AddressReceiver> (receiver);
						GetLocalDestination ()->RequestDestination (addr->identHash,
							[weak, weakReceiver] (std::shared_ptr<i2p::data::LeaseSet> result)
							{
								auto self = weak.lock ();
								auto pending = weakReceiver.lock ();
								if (self && pending)
									self->HandleDestinationRequestComplete (std::move (result), std::move (pending));
							});
					}
				}
				else
				{
					auto weak = std::weak_ptr<BOBI2PInboundTunnel> (
						std::static_pointer_cast<BOBI2PInboundTunnel> (I2PService::shared_from_this ()));
					// Match the plain lookup's cancellation ownership.
					auto weakReceiver = std::weak_ptr<AddressReceiver> (receiver);
					GetLocalDestination ()->RequestDestinationWithEncryptedLeaseSet (addr->blindedPublicKey,
						[weak, weakReceiver] (std::shared_ptr<i2p::data::LeaseSet> result)
						{
							auto self = weak.lock ();
							auto pending = weakReceiver.lock ();
							if (self && pending)
								self->HandleDestinationRequestComplete (std::move (result), std::move (pending));
						});
				}
			}
			else
			{
				if (receiver->bufferOffset < BOB_COMMAND_BUFFER_SIZE)
					ReceiveAddress (receiver);
				else
				{
					LogPrint (eLogError, "BOB: Missing inbound address");
					CloseReceiver (receiver);
				}
			}
		}
	}

	void BOBI2PInboundTunnel::HandleDestinationRequestComplete (
		std::shared_ptr<i2p::data::LeaseSet> leaseSet, std::shared_ptr<AddressReceiver> receiver)
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		if (leaseSet)
			CreateConnection (receiver, leaseSet);
		else
		{
			LogPrint (eLogError, "BOB: LeaseSet for inbound destination not found");
			CloseReceiver (receiver);
		}
	}

	void BOBI2PInboundTunnel::CreateConnection (
		std::shared_ptr<AddressReceiver> receiver, std::shared_ptr<const i2p::data::LeaseSet> leaseSet)
	{
		std::shared_ptr<I2PTunnelConnection> connection;
		std::shared_ptr<I2PTunnelConnection> rejected;
		{
			std::lock_guard lock (m_AdmissionMutex);
			if (!m_Stopped.load (std::memory_order_acquire))
			{
				LogPrint (eLogDebug, "BOB: New inbound connection");
				auto candidate
					= std::make_shared<I2PTunnelConnection> (shared_from_this (), receiver->socket, leaseSet);
				if (AddHandler (candidate))
					connection = std::move (candidate);
				else
					rejected = std::move (candidate);
			}
			m_Receivers.erase (receiver);
		}
		if (connection)
			connection->I2PConnect (receiver->data, receiver->dataLen);
		else if (rejected)
			rejected->Terminate ();
		else
		{
			boost::system::error_code ec;
			receiver->socket->close (ec);
		}
	}

	void BOBI2PInboundTunnel::CloseReceiver (const std::shared_ptr<AddressReceiver> & receiver)
	{
		if (!receiver) return;
		{
			std::lock_guard lock (m_AdmissionMutex);
			m_Receivers.erase (receiver);
		}
		if (receiver->socket)
		{
			boost::system::error_code ec;
			receiver->socket->close (ec);
		}
	}

	BOBI2POutboundTunnel::BOBI2POutboundTunnel (
		const std::string & outhost, uint16_t port, std::shared_ptr<ClientDestination> localDestination, bool quiet)
		: BOBI2PTunnel (localDestination)
		, m_Endpoint (boost::asio::ip::make_address (outhost), port)
		, m_IsQuiet (quiet)
	{
	}

	void BOBI2POutboundTunnel::Start ()
	{
		if (!m_Stopped.exchange (false, std::memory_order_acq_rel)) return;
		I2PService::Start ();
		Accept ();
	}

	void BOBI2POutboundTunnel::Stop ()
	{
		{
			std::lock_guard lock (m_AdmissionMutex);
			if (m_Stopped.exchange (true, std::memory_order_acq_rel)) return;
		}
		auto localDestination = GetLocalDestination ();
		if (localDestination) localDestination->StopAcceptingStreams ();
		I2PService::Stop ();
		ClearHandlers ();
	}

	void BOBI2POutboundTunnel::Accept ()
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		auto localDestination = GetLocalDestination ();
		if (localDestination)
		{
			auto weak = std::weak_ptr<BOBI2POutboundTunnel> (
				std::static_pointer_cast<BOBI2POutboundTunnel> (I2PService::shared_from_this ()));
			localDestination->AcceptStreams (
				[weak] (std::shared_ptr<i2p::stream::Stream> stream)
				{
					if (auto self = weak.lock ())
						self->HandleAccept (std::move (stream));
					else if (stream)
						stream->AsyncClose ();
				});
		}
		else
			LogPrint (eLogError, "BOB: Local destination not set for server tunnel");
	}

	void BOBI2POutboundTunnel::HandleAccept (std::shared_ptr<i2p::stream::Stream> stream)
	{
		std::shared_ptr<BOBI2PTunnelIncomingConnection> conn;
		std::shared_ptr<BOBI2PTunnelIncomingConnection> rejected;
		{
			std::lock_guard lock (m_AdmissionMutex);
			if (!m_Stopped.load (std::memory_order_acquire) && stream)
			{
				auto candidate = std::make_shared<BOBI2PTunnelIncomingConnection> (
					shared_from_this (), stream, m_Endpoint, m_IsQuiet);
				if (AddHandler (candidate))
					conn = std::move (candidate);
				else
					rejected = std::move (candidate);
			}
		}
		if (conn)
			conn->Connect ();
		else if (rejected)
			rejected->Terminate ();
		else if (stream)
			stream->AsyncClose ();
	}

	BOBDestination::BOBDestination (std::shared_ptr<ClientDestination> localDestination, const std::string & nickname,
		const std::string & inhost, const std::string & outhost, const uint16_t inport, const uint16_t outport,
		const bool quiet)
		: m_LocalDestination (localDestination)
		, m_OutboundTunnel (nullptr)
		, m_InboundTunnel (nullptr)
		, m_Nickname (nickname)
		, m_InHost (inhost)
		, m_OutHost (outhost)
		, m_InPort (inport)
		, m_OutPort (outport)
		, m_Quiet (quiet)
		, m_IsRunning (false)
	{
	}

	BOBDestination::~BOBDestination ()
	{
		i2p::client::context.DeleteLocalDestination (m_LocalDestination);
	}

	void BOBDestination::Start ()
	{
		if (m_OutboundTunnel) m_OutboundTunnel->Start ();
		if (m_InboundTunnel) m_InboundTunnel->Start ();
		m_IsRunning = true;
	}

	void BOBDestination::Stop ()
	{
		StopTunnels ();
		m_LocalDestination->Stop ();
	}

	void BOBDestination::StopTunnels ()
	{
		m_IsRunning = false;
		if (m_OutboundTunnel)
		{
			m_OutboundTunnel->Stop ();
			m_OutboundTunnel = nullptr;
		}
		if (m_InboundTunnel)
		{
			m_InboundTunnel->Stop ();
			m_InboundTunnel = nullptr;
		}
	}

	void BOBDestination::CreateInboundTunnel (
		uint16_t port, const std::string & inhost, const std::string & resolvedInhost)
	{
		if (!m_InboundTunnel)
		{
			// update inport and inhost (user can stop tunnel and change)
			m_InPort = port;
			m_InHost = inhost;
			boost::asio::ip::tcp::endpoint ep (boost::asio::ip::tcp::v4 (), port);
			if (!resolvedInhost.empty ())
			{
				boost::system::error_code ec;
				auto addr = boost::asio::ip::make_address (resolvedInhost, ec);
				if (!ec)
					ep.address (addr);
				else
					LogPrint (eLogError, "BOB: Invalid resolved inhost address");
			}
			m_InboundTunnel = std::make_shared<BOBI2PInboundTunnel> (ep, m_LocalDestination);
		}
	}

	void BOBDestination::CreateOutboundTunnel (
		const std::string & outhost, const std::string & resolvedOuthost, uint16_t port, bool quiet)
	{
		if (!m_OutboundTunnel)
		{
			// update outport and outhost (user can stop tunnel and change)
			m_OutPort = port;
			m_OutHost = outhost;
			m_OutboundTunnel
				= std::make_shared<BOBI2POutboundTunnel> (resolvedOuthost, port, m_LocalDestination, quiet);
		}
	}

	BOBCommandSession::BOBCommandSession (BOBCommandChannel & owner)
		: m_Owner (owner)
		, m_Socket (m_Owner.GetService ())
		, m_ResolveTimer (m_Owner.GetService ())
		, m_ReadBuffer { }
		, m_IsOpen (true)
		, m_IsQuiet (false)
		, m_IsActive (false)
		, m_InPort (0)
		, m_OutPort (0)
		, m_CurrentDestination (nullptr)
		, m_TunnelType (TunnelType::STANDARD)
	{
	}

	BOBCommandSession::~BOBCommandSession ()
	{
		CancelStartResolution (false);
		if (m_Admitted && m_Admission) ReleaseBOBSession (*m_Admission);
	}

	bool BOBCommandSession::Admit (const std::shared_ptr<BOBAdmissionState> & admission)
	{
		if (!admission) return false;
		if (!TryAcquireBOBSession (*admission)) return false;
		m_Admission = admission;
		m_Admitted = true;
		return true;
	}

	void BOBCommandSession::Terminate ()
	{
		CancelStartResolution (true);
		ClearQueuedReplies ();
		boost::system::error_code ignored;
		m_Socket.close (ignored);
		m_IsOpen = false;
	}

	void BOBCommandSession::Receive ()
	{
		// A pipelined command that already sits in the reader is executed
		// before another socket read, so the accumulator cannot grow past one
		// bounded line while the session is waiting for a reply to be sent.
		if (m_LineReader.HasCompleteLine ())
		{
			HandleLine ();
			return;
		}
		Read ();
	}

	void BOBCommandSession::Read ()
	{
		if (m_ReadInFlight || !m_IsOpen) return;
		m_ReadInFlight = true;
		m_Socket.async_read_some (boost::asio::buffer (m_ReadBuffer),
			std::bind (&BOBCommandSession::HandleReceivedBytes, shared_from_this (), std::placeholders::_1,
				std::placeholders::_2));
	}

	void BOBCommandSession::HandleReceivedBytes (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		m_ReadInFlight = false;
		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogDebug, "BOB: Command channel read closed");
			if (ecode != boost::asio::error::operation_aborted) Terminate ();
			return;
		}
		const auto result = m_LineReader.Feed (std::string_view (m_ReadBuffer.data (), bytes_transferred));
		if (result == BOBCommandLineReader::Result::Overflow)
		{
			// A newline-free flood: close instead of buffering more input.
			LogPrint (eLogWarning, "BOB: Command line limit exceeded, closing session");
			Terminate ();
			return;
		}
		// While start resolves a hostname, or a reply write is outstanding,
		// keep at most one bounded read and buffer the next line; dispatch
		// resumes after the write and resolution handoff complete.
		if (m_PendingStart || m_WriteInFlight) return;
		Receive ();
	}

	void BOBCommandSession::HandleLine ()
	{
		std::string line = m_LineReader.TakeLine ();

		std::string command, operand;
		std::istringstream iss (line);
		iss >> command >> operand;

		// process command
		auto & handlers = m_Owner.GetCommandHandlers ();
		auto it = handlers.find (command);
		if (it != handlers.end ())
		{
			(this->*(it->second)) (operand.c_str (), operand.length ());
		}
		else
		{
			// A malformed first token can itself be a key or password.
			// Report the outcome without retaining any command input.
			LogPrint (eLogError, "BOB: Unknown command");
			SendReplyError ("unknown command");
		}
	}

	void BOBCommandSession::Send ()
	{
		if (!m_ReplyDraft.empty ())
		{
			if (m_ReplyDraft.size () > BOB_MAX_REPLY_SIZE
				|| m_PendingReplyBytes > BOB_MAX_REPLY_SIZE - m_ReplyDraft.size ())
			{
				// The protocol bounds pending response bytes; a peer that
				// triggers an unbounded asynchronous reply backlog is closed.
				Terminate ();
				return;
			}
			m_PendingReplyBytes += m_ReplyDraft.size ();
			m_ReplyQueue.emplace_back (std::move (m_ReplyDraft));
			m_ReplyDraft.clear ();
		}
		StartNextReplyWrite ();
	}

	void BOBCommandSession::StartNextReplyWrite ()
	{
		if (m_WriteInFlight || m_ReplyQueue.empty ()) return;
		m_ActiveReply = std::move (m_ReplyQueue.front ());
		m_ReplyQueue.pop_front ();
		m_WriteInFlight = true;
		boost::asio::async_write (m_Socket, boost::asio::buffer (m_ActiveReply), boost::asio::transfer_all (),
			std::bind (
				&BOBCommandSession::HandleSent, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
	}

	void BOBCommandSession::ClearQueuedReplies ()
	{
		m_ReplyDraft.clear ();
		for (const auto & reply : m_ReplyQueue)
			if (m_PendingReplyBytes >= reply.size ()) m_PendingReplyBytes -= reply.size ();
		m_ReplyQueue.clear ();
	}

	void BOBCommandSession::HandleSent (const boost::system::error_code & ecode, std::size_t)
	{
		m_WriteInFlight = false;
		if (m_PendingReplyBytes >= m_ActiveReply.size ()) m_PendingReplyBytes -= m_ActiveReply.size ();
		else m_PendingReplyBytes = 0;
		m_ActiveReply.clear ();
		if (ecode)
		{
			LogPrint (eLogError, "BOB: Command channel send error: ", ecode.message ());
			if (ecode != boost::asio::error::operation_aborted) Terminate ();
		}
		else
		{
			if (!m_ReplyQueue.empty ())
				StartNextReplyWrite ();
			else if (m_IsOpen)
				Receive ();
			else
				Terminate ();
		}
	}

	void BOBCommandSession::SendReplyOK (std::string_view msg)
	{
		m_ReplyDraft += "OK";
		if (!msg.empty ())
		{
			m_ReplyDraft.push_back (' ');
			m_ReplyDraft.append (msg);
		}
		m_ReplyDraft.push_back ('\n');
		Send ();
	}

	void BOBCommandSession::SendReplyOK (const std::vector<std::string_view> & strings)
	{
		m_ReplyDraft += "OK";
		if (!strings.empty ()) m_ReplyDraft.push_back (' ');
		for (auto & it : strings) m_ReplyDraft.append (it);
		m_ReplyDraft.push_back ('\n');
		Send ();
	}

	void BOBCommandSession::SendReplyError (std::string_view msg)
	{
		m_ReplyDraft += "ERROR ";
		m_ReplyDraft.append (msg);
		m_ReplyDraft.push_back ('\n');
		Send ();
	}

	void BOBCommandSession::SendVersion ()
	{
		m_ReplyDraft += "BOB 00.00.10\n";
		SendReplyOK (std::string_view ()); // empty string
	}

	void BOBCommandSession::SendRaw (std::string_view data)
	{
		m_ReplyDraft.append (data);
		m_ReplyDraft.push_back ('\n');
	}

	std::string BOBCommandSession::BuildStatusLine (bool currentTunnel, std::shared_ptr<BOBDestination> dest)
	{
		// helper lambdas
		constexpr auto issetStr
			= [] (const std::string & str) { return !str.empty () ? str : "not_set"; }; // for inhost, outhost
		const auto issetNum = [] (int p) { return p ? std::to_string (p) : "not_set"; }; // for inport, outport

		// tunnel info
		auto nickname = currentTunnel ? m_Nickname : (dest ? dest->GetNickname () : "");
		bool quiet = currentTunnel ? m_IsQuiet : (dest ? dest->GetQuiet () : true);
		auto inhost = issetStr (currentTunnel ? m_InHost : (dest ? dest->GetInHost () : ""));
		auto outhost = issetStr (currentTunnel ? m_OutHost : (dest ? dest->GetOutHost () : ""));
		auto inport = issetNum (currentTunnel ? m_InPort : (dest ? dest->GetInPort () : 0));
		auto outport = issetNum (currentTunnel ? m_OutPort : (dest ? dest->GetOutPort () : 0));
		bool keys = (bool)dest; // key must exist when destination is created
		bool starting = dest && !dest->IsRunning ();
		bool running = dest && dest->IsRunning ();

		auto [proxy, proxyType] = m_Owner.GetProxy (nickname);
		// build line
		std::stringstream ss;
		ss << "DATA "
		   << "NICKNAME: " << nickname << " " << "STARTING: " << std::boolalpha << starting << " "
		   << "RUNNING: " << std::boolalpha << running << " " << "STOPPING: " << "false "
		   << "KEYS: " << std::boolalpha << keys << " " << "QUIET: " << std::boolalpha << quiet << " "
		   << "INPORT: " << inport << " " << "INHOST: " << inhost << " "
		   << "OUTPORT: " << outport << " " << "OUTHOST: " << outhost << " "
		   << "PROXYTYPE: " << proxyType << " " << "PROXYSTART: " << std::boolalpha << (bool)proxy;
		return ss.str ();
	}

	void BOBCommandSession::ZapCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: zap");
		Terminate ();
	}

	void BOBCommandSession::QuitCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: quit");
		m_IsOpen = false;
		SendReplyOK ("Bye!");
	}

	void BOBCommandSession::StartCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: start");
		if (m_IsActive)
		{
			SendReplyError ("tunnel is active");
			return;
		}
		if (m_PendingStart)
		{
			SendReplyError ("host resolution already pending");
			return;
		}
		if (!m_Keys.GetPublic ()) // keys are set ?
		{
			SendReplyError ("Keys must be set.");
			return;
		}
		if (m_InPort == 0 && m_OutHost.empty () && m_OutPort == 0)
		{
			SendReplyError ("(inhost):inport or outhost:outport must be set.");
			return;
		}
		HostResolution resolution;
		if (!PrepareStartHosts (resolution)) return;

		if (m_Options.Contains (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE)
			&& !i2p::stream::ParseStreamingMessageSize (m_Options[I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE]))
		{
			SendReplyError ("Invalid Streaming payload ceiling");
			return;
		}
		if (resolution.needIn || resolution.needOut)
		{
			StartHostResolution (std::move (resolution));
			return;
		}
		CompleteStart (std::move (resolution));
	}

	bool BOBCommandSession::PrepareStartHosts (HostResolution & resolution)
	{
		auto classify = [this] (const std::string & host, bool inbound, bool & needResolution,
								std::string & resolvedAddress, std::string & unresolvedHost)
		{
			boost::asio::ip::address address;
			const auto kind = ClassifyBOBHost (host, address);
			if (kind == BOBHostKind::Empty)
			{
				resolvedAddress.clear ();
				return true;
			}
			if (kind == BOBHostKind::Literal)
			{
				resolvedAddress = host;
				return true;
			}
			if (kind == BOBHostKind::Hostname)
			{
				needResolution = true;
				unresolvedHost = host;
				return true;
			}
			SendReplyError (inbound ? "inhost must be a valid IP address or hostname."
									: "outhost must be a valid IP address or hostname.");
			return false;
		};
		if (!classify (m_InHost, true, resolution.needIn, resolution.inAddress, resolution.inHost)) return false;
		if (!classify (m_OutHost, false, resolution.needOut, resolution.outAddress, resolution.outHost)) return false;
		return true;
	}

	void BOBCommandSession::StartHostResolution (HostResolution resolution)
	{
		m_PendingStart = std::move (resolution);
		m_Owner.TrackPendingSession (shared_from_this ());
		const auto generation = ++m_ResolveGeneration;
		m_ResolveTimer.expires_after (std::chrono::milliseconds (BOB_HOST_RESOLUTION_TIMEOUT));
		m_ResolveTimer.async_wait (
			[weak = weak_from_this (), generation] (const boost::system::error_code & ecode)
			{
				if (auto session = weak.lock ()) session->HandleStartHostResolutionTimeout (ecode, generation);
			});
		ResolveNextStartHost (generation);
		if (!m_LineReader.HasCompleteLine ()) Read ();
	}

	void BOBCommandSession::ResolveNextStartHost (uint64_t generation)
	{
		if (generation != m_ResolveGeneration || !m_PendingStart) return;
		if (m_ResolveTimer.expiry () <= std::chrono::steady_clock::now ())
		{
			HandleStartHostResolutionTimeout ({ }, generation);
			return;
		}
		auto & pending = *m_PendingStart;
		bool inbound = false;
		if (pending.needIn && !pending.doneIn)
			inbound = true;
		else if (pending.needOut && !pending.doneOut)
			inbound = false;
		else
		{
			++m_ResolveGeneration;
			m_ResolveTimer.cancel ();
			m_ResolveResolver.reset ();
			auto resolution = std::move (*m_PendingStart);
			m_PendingStart.reset ();
			auto self = shared_from_this ();
			m_Owner.UntrackPendingSession (self);
			CompleteStart (std::move (resolution));
			return;
		}
		const auto host = inbound ? pending.inHost : pending.outHost;
		if (m_DisableResolverLookupForTest)
		{
			if (!m_ResolveResolver)
				m_ResolveResolver = std::make_shared<boost::asio::ip::tcp::resolver> (m_Owner.GetService ());
			return;
		}
		try
		{
			auto resolver = std::make_shared<boost::asio::ip::tcp::resolver> (m_Owner.GetService ());
			m_ResolveResolver = resolver;
			resolver->async_resolve (host, "",
				[weak = weak_from_this (), generation, inbound] (const boost::system::error_code & ecode,
					boost::asio::ip::tcp::resolver::results_type endpoints)
				{
					if (ecode == boost::asio::error::operation_aborted) return;
					if (auto session = weak.lock ())
					{
						std::optional<boost::asio::ip::address> address;
						if (!ecode && !endpoints.empty ())
							address = endpoints.begin ()->endpoint ().address ();
						session->HandleStartHostResult (generation, inbound, address);
					}
				});
		}
		catch (const std::exception &)
		{
			HandleStartHostResult (generation, inbound, std::nullopt);
		}
	}

	void BOBCommandSession::HandleStartHostResult (
		uint64_t generation, bool inbound, std::optional<boost::asio::ip::address> address)
	{
		if (generation != m_ResolveGeneration || !m_PendingStart) return;
		if (m_ResolveTimer.expiry () <= std::chrono::steady_clock::now ())
		{
			HandleStartHostResolutionTimeout ({ }, generation);
			return;
		}
		m_ResolveResolver.reset ();
		if (!address)
		{
			FailStartResolution (generation, inbound ? "inhost resolution failed" : "outhost resolution failed");
			return;
		}
		auto & pending = *m_PendingStart;
		if (inbound)
		{
			pending.doneIn = true;
			pending.inAddress = address->to_string ();
		}
		else
		{
			pending.doneOut = true;
			pending.outAddress = address->to_string ();
		}
		ResolveNextStartHost (generation);
	}

	void BOBCommandSession::HandleStartHostResolutionTimeout (
		const boost::system::error_code & ecode, uint64_t generation)
	{
		if (ecode || generation != m_ResolveGeneration || !m_PendingStart) return;
		FailStartResolution (generation, "host resolution timed out");
	}

	void BOBCommandSession::FailStartResolution (uint64_t generation, std::string_view message)
	{
		if (generation != m_ResolveGeneration || !m_PendingStart) return;
		++m_ResolveGeneration;
		m_ResolveTimer.cancel ();
		if (m_ResolveResolver)
		{
			m_ResolveResolver->cancel ();
			m_ResolveResolver.reset ();
		}
		m_PendingStart.reset ();
		auto self = shared_from_this ();
		m_Owner.UntrackPendingSession (self);
		SendReplyError (message);
	}

	void BOBCommandSession::CancelStartResolution (bool untrack)
	{
		++m_ResolveGeneration;
		m_ResolveTimer.cancel ();
		if (m_ResolveResolver)
		{
			m_ResolveResolver->cancel ();
			m_ResolveResolver.reset ();
		}
		const bool hadPending = m_PendingStart.has_value ();
		m_PendingStart.reset ();
		if (hadPending && untrack)
			if (auto self = weak_from_this ().lock ()) m_Owner.UntrackPendingSession (self);
	}

	void BOBCommandSession::CompleteStart (HostResolution resolution)
	{
		if (!m_IsOpen || !m_Socket.is_open ())
		{
			Terminate ();
			return;
		}
		const auto existing = m_Owner.FindDestination (m_Nickname);
		if ((m_CurrentDestination && existing != m_CurrentDestination) || (!m_CurrentDestination && existing))
		{
			SendReplyError ("nickname is already active");
			return;
		}
		if (m_Owner.GetProxy (m_Nickname).first)
		{
			SendReplyError ("proxy is already active");
			return;
		}
		if (!m_CurrentDestination)
		{
			try
			{
				m_CurrentDestination = std::make_shared<BOBDestination> (
					i2p::client::context.CreateNewLocalDestination (m_Keys, true, &m_Options), // deleted in clear command
					m_Nickname, m_InHost, m_OutHost, m_InPort, m_OutPort, m_IsQuiet);
			}
			catch (const std::exception &)
			{
				SendReplyError ("unable to create destination");
				return;
			}
			m_Owner.AddDestination (m_Nickname, m_CurrentDestination);
		}
		switch (m_TunnelType)
		{
		case TunnelType::STANDARD:
		{
			if (m_InPort) m_CurrentDestination->CreateInboundTunnel (m_InPort, m_InHost, resolution.inAddress);
			if (m_OutPort && !m_OutHost.empty ())
				m_CurrentDestination->CreateOutboundTunnel (
					m_OutHost, resolution.outAddress, m_OutPort, m_IsQuiet);
			m_CurrentDestination->Start ();
			break;
		}
		case TunnelType::SOCKS:
		{
			try
			{
				auto socksProxy = std::make_shared<i2p::proxy::SOCKSProxy> (m_Nickname, resolution.inAddress,
					m_InPort, false, resolution.outAddress, m_OutPort, m_CurrentDestination->GetLocalDestination ());
				socksProxy->Start ();
				m_Owner.AddProxy (m_Nickname, std::move (socksProxy), "SOCKS");
			}
			catch (std::exception & e)
			{
				LogPrint (eLogCritical, "Clients: Exception in SOCKS Proxy: ", e.what ());
				ThrowFatal ("Unable to start SOCKS Proxy at ", m_InHost, ":", m_InPort, ": ", e.what ());
			}
			break;
		}
		case TunnelType::HTTP_PROXY:
		{
			try
			{
				auto httpProxy = std::make_shared<i2p::proxy::HTTPProxy> (m_Nickname, resolution.inAddress,
					m_InPort, resolution.outAddress, true, true, m_CurrentDestination->GetLocalDestination ());
				httpProxy->Start ();
				m_Owner.AddProxy (m_Nickname, std::move (httpProxy), "HTTPPROXY");
			}
			catch (std::exception & e)
			{
				LogPrint (eLogCritical, "Clients: Exception in HTTP Proxy: ", e.what ());
				ThrowFatal ("Unable to start HTTP Proxy at ", m_InHost, ":", m_InPort, ": ", e.what ());
			}
			break;
		}
		default: SendReplyError ("Unsupported tunnel type."); return;
		}
		SendReplyOK ("Tunnel starting");
		m_IsActive = true;
	}

	void BOBCommandSession::StopCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: stop");
		if (!m_IsActive)
		{
			SendReplyError ("tunnel is inactive");
			return;
		}
		auto dest = m_Owner.FindDestination (m_Nickname);
		if (dest)
		{
			dest->StopTunnels ();
			SendReplyOK ("Tunnel stopping");
			auto [proxy, proxyType] = m_Owner.GetProxy (m_Nickname);
			if (proxy) m_Owner.RemoveProxy (m_Nickname);
		}
		else
			SendReplyError ("tunnel not found");
		m_IsActive = false;
	}

	void BOBCommandSession::SetNickCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: setnick");
		if (*operand)
		{
			auto dest = m_Owner.FindDestination (operand);
			if (!dest)
			{
				m_Nickname = operand;
				SendReplyOK ({ "Nickname set to ", m_Nickname });
			}
			else
				SendReplyError ("tunnel is active");
		}
		else
			SendReplyError ("no nickname has been set");
	}

	void BOBCommandSession::GetNickCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: getnick");
		if (*operand)
		{
			m_CurrentDestination = m_Owner.FindDestination (operand);
			if (m_CurrentDestination)
			{
				m_Keys = *m_CurrentDestination->GetKeys ();
				m_IsActive = m_CurrentDestination->IsRunning ();
				if (!m_IsActive)
				{
					auto [proxy, proxyType] = m_Owner.GetProxy (operand);
					if (proxy) m_IsActive = true;
				}
				m_Nickname = operand;
			}
			if (m_Nickname == operand)
				SendReplyOK ({ "Nickname set to ", m_Nickname });
			else
				SendReplyError ("no nickname has been set");
		}
		else
			SendReplyError ("no nickname has been set");
	}

	void BOBCommandSession::NewkeysCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: newkeys");
		i2p::data::SigningKeyType signatureType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
		i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL;
		if (*operand)
		{
			// Parse without throwing: the previous std::stoi could raise
			// std::out_of_range out of a command handler.
			std::string_view types (operand);
			const auto separator = types.find (' ');
			unsigned signature = 0;
			if (!ParseSmallUnsigned (types.substr (0, separator), signature))
			{
				SendReplyError ("invalid signature type");
				return;
			}
			unsigned crypto = 0;
			if (separator != std::string_view::npos && !ParseSmallUnsigned (types.substr (separator + 1), crypto))
			{
				SendReplyError ("invalid crypto type");
				return;
			}
			signatureType = static_cast<i2p::data::SigningKeyType> (signature);
			if (separator != std::string_view::npos) cryptoType = static_cast<i2p::data::CryptoKeyType> (crypto);
		}

		m_Keys = i2p::data::PrivateKeys::CreateRandomKeys (signatureType, cryptoType, true);
		SendReplyOK (m_Keys.GetPublic ()->ToBase64 ());
	}

	void BOBCommandSession::SetkeysCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: setkeys");
		if (*operand && m_Keys.FromBase64 (operand))
			SendReplyOK (m_Keys.GetPublic ()->ToBase64 ());
		else
			SendReplyError ("invalid keys");
	}

	void BOBCommandSession::GetkeysCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: getkeys request");
		// The reply carries a destination's private keys. It is refused
		// unless the operator explicitly enabled the option: BOB itself
		// authenticates nothing beyond the local peer.
		if (!m_Owner.IsGetKeysAllowed ())
		{
			LogPrint (eLogWarning, "BOB: getkeys is disabled; set bob.allowgetkeys=true to enable it");
			SendReplyError ("getkeys is disabled");
			return;
		}
		if (m_Keys.GetPublic ()) // keys are set ?
			SendReplyOK (m_Keys.ToBase64 ());
		else
			SendReplyError ("keys are not set");
	}

	void BOBCommandSession::GetdestCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: getdest");
		if (m_Keys.GetPublic ()) // keys are set ?
			SendReplyOK (m_Keys.GetPublic ()->ToBase64 ());
		else
			SendReplyError ("keys are not set");
	}

	void BOBCommandSession::OuthostCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: outhost");
		if (*operand)
		{
			m_OutHost = operand;
			SendReplyOK ("outhost set");
		}
		else
			SendReplyError ("empty outhost");
	}

	void BOBCommandSession::OutportCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: outport");
		uint16_t port = 0;
		switch (ParseBOBPort (std::string_view (operand), port))
		{
		case BOBPortResult::Ok:
			m_OutPort = port;
			SendReplyOK ("outbound port set");
			return;
		case BOBPortResult::Empty: SendReplyError ("empty outport"); return;
		case BOBPortResult::Invalid: SendReplyError ("invalid port"); return;
		case BOBPortResult::OutOfRange:
		default: SendReplyError ("port out of range"); return;
		}
	}

	void BOBCommandSession::InhostCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: inhost");
		if (*operand)
		{
			m_InHost = operand;
			SendReplyOK ("inhost set");
		}
		else
			SendReplyError ("empty inhost");
	}

	void BOBCommandSession::InportCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: inport");
		uint16_t port = 0;
		switch (ParseBOBPort (std::string_view (operand), port))
		{
		case BOBPortResult::Ok:
			m_InPort = port;
			SendReplyOK ("inbound port set");
			return;
		case BOBPortResult::Empty: SendReplyError ("empty inport"); return;
		case BOBPortResult::Invalid: SendReplyError ("invalid port"); return;
		case BOBPortResult::OutOfRange:
		default: SendReplyError ("port out of range"); return;
		}
	}

	void BOBCommandSession::QuietCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: quiet");
		if (m_Nickname.length () > 0)
		{
			if (!m_IsActive)
			{
				m_IsQuiet = true;
				SendReplyOK ("Quiet set");
			}
			else
				SendReplyError ("tunnel is active");
		}
		else
			SendReplyError ("no nickname has been set");
	}

	void BOBCommandSession::LookupCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: lookup");
		if (*operand)
		{
			auto addr = context.GetAddressBook ().GetAddress (operand);
			if (!addr)
			{
				SendReplyError ("Address Not found");
				return;
			}
			auto localDestination = (m_CurrentDestination && m_CurrentDestination->IsRunning ())
				? m_CurrentDestination->GetLocalDestination ()
				: i2p::client::context.GetSharedLocalDestination ();
			if (!localDestination)
			{
				SendReplyError ("No local destination");
				return;
			}
			if (addr->IsIdentHash ())
			{
				// we might have leaseset already
				auto leaseSet = localDestination->FindLeaseSet (addr->identHash);
				if (leaseSet)
				{
					auto identity = leaseSet->GetIdentity ();
					if (identity)
					{
						SendReplyOK (identity->ToBase64 ());
						return;
					}
				}
			}
			// trying to request
			// The destination stores this callback; BOBCommandSession owns
			// the destination through m_CurrentDestination.
			std::weak_ptr<BOBCommandSession> weak = shared_from_this ();
			auto requestCallback = [weak] (std::shared_ptr<i2p::data::LeaseSet> ls)
			{
				if (auto s = weak.lock ())
				{
					auto identity = ls ? ls->GetIdentity () : nullptr;
					if (identity)
						s->SendReplyOK (identity->ToBase64 ());
					else
						s->SendReplyError ("LeaseSet Not found");
				}
			};
			if (addr->IsIdentHash ())
				localDestination->RequestDestination (addr->identHash, requestCallback);
			else
				localDestination->RequestDestinationWithEncryptedLeaseSet (addr->blindedPublicKey, requestCallback);
		}
		else
			SendReplyError ("empty lookup address");
	}

	void BOBCommandSession::LookupLocalCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: lookup local");
		if (*operand)
		{
			auto addr = context.GetAddressBook ().GetAddress (operand);
			if (!addr)
			{
				SendReplyError ("Address Not found");
				return;
			}
			auto ls = i2p::data::netdb.FindLeaseSet (addr->identHash);
			auto identity = ls ? ls->GetIdentity () : nullptr;
			if (identity)
				SendReplyOK (identity->ToBase64 ());
			else
				SendReplyError ("Local LeaseSet Not found");
		}
		else
			SendReplyError ("empty lookup address");
	}

	void BOBCommandSession::PingCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: ping");
		if (*operand)
		{
			auto addr = context.GetAddressBook ().GetAddress (operand);
			if (!addr)
			{
				SendReplyError ("Address Not found");
				return;
			}
			auto localDestination = (m_CurrentDestination && m_CurrentDestination->IsRunning ())
				? m_CurrentDestination->GetLocalDestination ()
				: i2p::client::context.GetSharedLocalDestination ();
			if (!localDestination)
			{
				SendReplyError ("No local destination");
				return;
			}
			auto streaming = localDestination->GetStreamingDestination ();
			if (!streaming)
			{
				SendReplyError ("No streaming destination");
				return;
			}
			// The command executor retains the session until its
			// deadline. Lookup and probe keep only weak authority.
			using Timer = boost::asio::steady_timer;
			auto timer = std::make_shared<Timer> (m_Owner.GetService ());
			const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (BOB_PING_TIMEOUT);
			timer->expires_at (deadline);
			timer->async_wait (
				[self = shared_from_this (), timer] (const boost::system::error_code & ec)
				{
					if (!ec && self->m_IsOpen && timer->expiry () <= std::chrono::steady_clock::now ())
						self->SendReplyError ("timeout");
				});
			using Destination = i2p::stream::StreamingDestination;
			std::weak_ptr<Destination> weakStreaming = streaming;
			std::weak_ptr<BOBCommandSession> weakSession = shared_from_this ();
			auto complete = [weakSession, weakTimer = std::weak_ptr<Timer> (timer), deadline,
								executor = timer->get_executor ()] (std::optional<Destination::ProbeReply> result)
			{
				if (!weakTimer.expired ())
					boost::asio::post (executor,
						[weakSession, weakTimer, result, deadline]
						{
							auto session = weakSession.lock ();
							auto alarm = weakTimer.lock ();
							if (!session || !session->m_IsOpen || !alarm
								|| std::chrono::steady_clock::now () >= deadline || !alarm->cancel ())
								return;
							if (!result)
								session->SendReplyError ("ping failed");
							else
								session->SendReplyOK (
									{ "pong: time=", std::to_string (result->elapsed.count ()), " ms" });
						});
			};
			auto requestCallback = [weakStreaming, deadline, complete] (std::shared_ptr<const i2p::data::LeaseSet> ls)
			{
				auto destination = weakStreaming.lock ();
				const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (
					deadline - std::chrono::steady_clock::now ());
				if (remaining.count () <= 0) return;
				try
				{
					std::array<uint8_t, 16> challenge { };
					i2p::crypto::FillRandomBytes (challenge);
					if (destination && ls && destination->Probe (ls, challenge, remaining, complete)) return;
				}
				catch (...)
				{ /* Refuse without exposing diagnostic data. */
				}
				complete (std::nullopt);
			};
			if (addr->IsIdentHash ())
			{
				if (auto lease = localDestination->FindLeaseSet (addr->identHash))
					boost::asio::post (
						localDestination->GetService (), [requestCallback, lease] { requestCallback (lease); });
				else
					localDestination->RequestDestination (addr->identHash, requestCallback);
			}
			else
				localDestination->RequestDestinationWithEncryptedLeaseSet (addr->blindedPublicKey, requestCallback);
		}
		else
			SendReplyError ("empty ping address");
	}

	void BOBCommandSession::ClearCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: clear");
		m_Owner.DeleteDestination (m_Nickname);
		m_Nickname = "";
		SendReplyOK ("cleared");
	}

	void BOBCommandSession::ListCommandHandler (const char *, size_t)
	{
		LogPrint (eLogDebug, "BOB: list");
		bool sentCurrent = false;
		const auto & destinations = m_Owner.GetDestinations ();
		for (const auto & it : destinations)
		{
			SendRaw (BuildStatusLine (false, it.second));
			if (m_Nickname.compare (it.second->GetNickname ()) == 0) sentCurrent = true;
		}
		if (!sentCurrent && !m_Nickname.empty ())
			// add the current tunnel to the list.
			// this is for the incomplete tunnel which has not been started yet.
			SendRaw (BuildStatusLine (true, m_CurrentDestination));

		SendReplyOK ("Listing done");
	}

	void BOBCommandSession::OptionCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: option");
		const char * value = strchr (operand, '=');
		if (value)
		{
			*(const_cast<char *> (value)) = 0;
			m_Options.Insert (operand, value + 1);
			SendReplyOK ({ "option ", operand, " set to ", value + 1 });
			*(const_cast<char *> (value)) = '=';
		}
		else
			SendReplyError ("malformed");
	}

	void BOBCommandSession::StatusCommandHandler (const char * operand, size_t)
	{
		LogPrint (eLogDebug, "BOB: status");
		const std::string name = operand;

		// always prefer destination
		auto dest = m_Owner.FindDestination (name);
		if (dest)
			// tunnel destination exists
			SendReplyOK (BuildStatusLine (false, dest));
		else
		{
			if (m_Nickname == name && !name.empty ())
				// tunnel is incomplete / has not been started yet
				SendReplyOK (BuildStatusLine (true, nullptr));
			else
				SendReplyError ("no nickname has been set");
		}
	}
	void BOBCommandSession::HelpCommandHandler (const char * operand, size_t)
	{
		auto helpStrings = m_Owner.GetHelpStrings ();
		if (!*operand)
		{
			std::stringstream ss;
			ss << "COMMANDS:";
			for (auto const & x : helpStrings)
			{
				ss << " " << x.first;
			}
			SendReplyOK (ss.str ());
		}
		else
		{
			auto it = helpStrings.find (operand);
			if (it != helpStrings.end ())
			{
				SendReplyOK (it->second);
				return;
			}
			SendReplyError ("No such command");
		}
	}

	void BOBCommandSession::SetTunnelTypeCommandHandler (const char * operand, size_t len)
	{
		std::string_view sv (operand, len);
		LogPrint (eLogDebug, "BOB: settunneltype");
		if (sv == "socks")
		{
			m_TunnelType = TunnelType::SOCKS;
			SendReplyOK ("tunnel type set to SOCKS");
		}
		else if (sv == "httpproxy")
		{
			m_TunnelType = TunnelType::HTTP_PROXY;
			SendReplyOK ("tunnel type set to HTTP proxy");
		}
		else
		{
			m_TunnelType = TunnelType::STANDARD;
			SendReplyError ("no tunnel type has been set");
		}
	}

	BOBCommandChannel::BOBCommandChannel (const std::string & address, uint16_t port)
		: RunnableService ("BOB")
		, m_Acceptor (GetIOService (), boost::asio::ip::tcp::endpoint (boost::asio::ip::make_address (address), port))
	{
		// command -> handler
		m_CommandHandlers[BOB_COMMAND_ZAP] = &BOBCommandSession::ZapCommandHandler;
		m_CommandHandlers[BOB_COMMAND_QUIT] = &BOBCommandSession::QuitCommandHandler;
		m_CommandHandlers[BOB_COMMAND_START] = &BOBCommandSession::StartCommandHandler;
		m_CommandHandlers[BOB_COMMAND_STOP] = &BOBCommandSession::StopCommandHandler;
		m_CommandHandlers[BOB_COMMAND_SETNICK] = &BOBCommandSession::SetNickCommandHandler;
		m_CommandHandlers[BOB_COMMAND_GETNICK] = &BOBCommandSession::GetNickCommandHandler;
		m_CommandHandlers[BOB_COMMAND_NEWKEYS] = &BOBCommandSession::NewkeysCommandHandler;
		m_CommandHandlers[BOB_COMMAND_GETKEYS] = &BOBCommandSession::GetkeysCommandHandler;
		m_CommandHandlers[BOB_COMMAND_SETKEYS] = &BOBCommandSession::SetkeysCommandHandler;
		m_CommandHandlers[BOB_COMMAND_GETDEST] = &BOBCommandSession::GetdestCommandHandler;
		m_CommandHandlers[BOB_COMMAND_OUTHOST] = &BOBCommandSession::OuthostCommandHandler;
		m_CommandHandlers[BOB_COMMAND_OUTPORT] = &BOBCommandSession::OutportCommandHandler;
		m_CommandHandlers[BOB_COMMAND_INHOST] = &BOBCommandSession::InhostCommandHandler;
		m_CommandHandlers[BOB_COMMAND_INPORT] = &BOBCommandSession::InportCommandHandler;
		m_CommandHandlers[BOB_COMMAND_QUIET] = &BOBCommandSession::QuietCommandHandler;
		m_CommandHandlers[BOB_COMMAND_LOOKUP] = &BOBCommandSession::LookupCommandHandler;
		m_CommandHandlers[BOB_COMMAND_LOOKUP_LOCAL] = &BOBCommandSession::LookupLocalCommandHandler;
		m_CommandHandlers[BOB_COMMAND_PING] = &BOBCommandSession::PingCommandHandler;
		m_CommandHandlers[BOB_COMMAND_CLEAR] = &BOBCommandSession::ClearCommandHandler;
		m_CommandHandlers[BOB_COMMAND_LIST] = &BOBCommandSession::ListCommandHandler;
		m_CommandHandlers[BOB_COMMAND_OPTION] = &BOBCommandSession::OptionCommandHandler;
		m_CommandHandlers[BOB_COMMAND_STATUS] = &BOBCommandSession::StatusCommandHandler;
		m_CommandHandlers[BOB_COMMAND_HELP] = &BOBCommandSession::HelpCommandHandler;
		m_CommandHandlers[BOB_COMMAND_SETTUNNELTYPE] = &BOBCommandSession::SetTunnelTypeCommandHandler;
		// command -> help string
		m_HelpStrings[BOB_COMMAND_ZAP] = BOB_HELP_ZAP;
		m_HelpStrings[BOB_COMMAND_QUIT] = BOB_HELP_QUIT;
		m_HelpStrings[BOB_COMMAND_START] = BOB_HELP_START;
		m_HelpStrings[BOB_COMMAND_STOP] = BOB_HELP_STOP;
		m_HelpStrings[BOB_COMMAND_SETNICK] = BOB_HELP_SETNICK;
		m_HelpStrings[BOB_COMMAND_GETNICK] = BOB_HELP_GETNICK;
		m_HelpStrings[BOB_COMMAND_NEWKEYS] = BOB_HELP_NEWKEYS;
		m_HelpStrings[BOB_COMMAND_GETKEYS] = BOB_HELP_GETKEYS;
		m_HelpStrings[BOB_COMMAND_SETKEYS] = BOB_HELP_SETKEYS;
		m_HelpStrings[BOB_COMMAND_GETDEST] = BOB_HELP_GETDEST;
		m_HelpStrings[BOB_COMMAND_OUTHOST] = BOB_HELP_OUTHOST;
		m_HelpStrings[BOB_COMMAND_OUTPORT] = BOB_HELP_OUTPORT;
		m_HelpStrings[BOB_COMMAND_INHOST] = BOB_HELP_INHOST;
		m_HelpStrings[BOB_COMMAND_INPORT] = BOB_HELP_INPORT;
		m_HelpStrings[BOB_COMMAND_QUIET] = BOB_HELP_QUIET;
		m_HelpStrings[BOB_COMMAND_LOOKUP] = BOB_HELP_LOOKUP;
		m_HelpStrings[BOB_COMMAND_LOOKUP_LOCAL] = BOB_HELP_LOOKUP_LOCAL;
		m_HelpStrings[BOB_COMMAND_CLEAR] = BOB_HELP_CLEAR;
		m_HelpStrings[BOB_COMMAND_LIST] = BOB_HELP_LIST;
		m_HelpStrings[BOB_COMMAND_OPTION] = BOB_HELP_OPTION;
		m_HelpStrings[BOB_COMMAND_STATUS] = BOB_HELP_STATUS;
		m_HelpStrings[BOB_COMMAND_SETTUNNELTYPE] = BOB_HELP_SETTUNNELTYPE;
		m_HelpStrings[BOB_COMMAND_PING] = BOB_HELP_PING;
		m_HelpStrings[BOB_COMMAND_HELP] = BOB_HELP_HELP;
		// Fail closed: an absent or false option leaves the private-key reply
		// disabled, and reading an unregistered option is safe here.
		bool allowGetKeys = BOB_DEFAULT_ALLOW_GETKEYS;
		const bool found = i2p::config::GetOption (std::string (BOB_OPTION_ALLOW_GETKEYS), allowGetKeys);
		m_AllowGetKeys = ResolveBOBAllowGetKeys (found, allowGetKeys);
		if (m_AllowGetKeys) LogPrint (eLogWarning, "BOB: getkeys is enabled by configuration");
	}

	BOBCommandChannel::~BOBCommandChannel ()
	{
		if (IsRunning ()) Stop ();
	}

	void BOBCommandChannel::Start ()
	{
		Accept ();
		StartIOService ();
	}

	void BOBCommandChannel::Stop ()
	{
		// Join the service thread before touching destination, proxy or
		// pending-session state that handlers mutate.
		StopIOService ();
		m_Acceptor.cancel ();
		decltype (m_PendingSessions) pending;
		{
			std::lock_guard lock (m_PendingSessionsMutex);
			pending.swap (m_PendingSessions);
		}
		for (const auto & session : pending)
			if (session) session->CancelStartResolution (false);
		for (auto & it : m_Destinations) it.second->Stop ();
	}

	void BOBCommandChannel::TrackPendingSession (const std::shared_ptr<BOBCommandSession> & session)
	{
		if (!session) return;
		std::lock_guard lock (m_PendingSessionsMutex);
		m_PendingSessions.insert (session);
	}

	void BOBCommandChannel::UntrackPendingSession (const std::shared_ptr<BOBCommandSession> & session)
	{
		if (!session) return;
		std::lock_guard lock (m_PendingSessionsMutex);
		m_PendingSessions.erase (session);
	}

	void BOBCommandChannel::AddDestination (const std::string & name, std::shared_ptr<BOBDestination> dest)
	{
		m_Destinations.emplace (name, dest);
	}

	void BOBCommandChannel::DeleteDestination (const std::string & name)
	{
		auto it = m_Destinations.find (name);
		if (it != m_Destinations.end ())
		{
			it->second->Stop ();
			m_Destinations.erase (it);
		}
	}

	std::shared_ptr<BOBDestination> BOBCommandChannel::FindDestination (const std::string & name)
	{
		auto it = m_Destinations.find (name);
		if (it != m_Destinations.end ()) return it->second;
		return nullptr;
	}

	void BOBCommandChannel::AddProxy (
		const std::string & name, std::shared_ptr<I2PService> && proxy, std::string_view type)
	{
		m_Proxies.emplace (name, std::make_pair (std::move (proxy), type));
	}

	std::pair<std::shared_ptr<I2PService>, std::string> BOBCommandChannel::GetProxy (const std::string & name) const
	{
		auto it = m_Proxies.find (name);
		if (it != m_Proxies.end () && it->second.first) return it->second;
		return { nullptr, "" };
	}

	void BOBCommandChannel::RemoveProxy (const std::string & name)
	{
		m_Proxies.erase (name);
	}

	void BOBCommandChannel::Accept ()
	{
		auto newSession = std::make_shared<BOBCommandSession> (*this);
		m_Acceptor.async_accept (newSession->GetSocket (),
			std::bind (&BOBCommandChannel::HandleAccept, this, std::placeholders::_1, newSession));
	}

	void BOBCommandChannel::HandleAccept (
		const boost::system::error_code & ecode, std::shared_ptr<BOBCommandSession> session)
	{
		if (ecode != boost::asio::error::operation_aborted) Accept ();

		if (ecode)
		{
			LogPrint (eLogError, "BOB: Accept error: ", ecode.message ());
			return;
		}
		if (!IsTrustedCommandPeer (session->GetSocket ()))
		{
			// Never log the rejected operand: this path only reports the rule.
			LogPrint (eLogWarning, "BOB: Rejected a command connection that is not a local same-user peer");
			session->Terminate ();
			return;
		}
		if (!session->Admit (m_Admission))
		{
			LogPrint (eLogWarning, "BOB: Concurrent command session limit reached");
			session->Terminate ();
			return;
		}
		LogPrint (eLogInfo, "BOB: New command connection");
		session->SendVersion ();
	}
}
}
