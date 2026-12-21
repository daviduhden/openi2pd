/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional server TLS for the SAM and I2CP listeners.
 */

#ifndef I2PD_LOCAL_CLIENT_TLS_H
#define I2PD_LOCAL_CLIENT_TLS_H

#include <chrono>
#include <memory>
#include <string_view>
#include <utility>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include "LocalClientAuth.h"

namespace i2p::client
{
	/// Listener-owned service identity. Load before opening TCP.
	/// PEM inputs are borrowed only during construction. Missing,
	/// expired or mismatched credentials prevent startup.
	class LocalClientTLS final
	{
	public:
		using Service = LocalClientAuth::Service;
		static std::shared_ptr<LocalClientTLS> Load (Service service);
		LocalClientTLS (Service service, std::string_view chain, std::string_view key);
		/// Configure an unpublished server context from borrowed PEM
		/// views. Throw on provider, key-pair or validity failure.
		static void Configure (boost::asio::ssl::context & context, std::string_view chain, std::string_view key);
		bool ValidNow ();
		Service GetService () const { return m_Service; }

	private:
		friend class LocalClientStream;
		const Service m_Service;
		boost::asio::ssl::context m_Context { boost::asio::ssl::context::tls_server };
	};

	/// The owning socket session serializes all initiations and keeps
	/// the socket and adapter alive through the final completion.
	/// TLS selection is permanent. A failed handshake closes TCP.
	class LocalClientStream final
	{
	public:
		using Socket = boost::asio::ip::tcp::socket;

		template <typename Handler>
		void Handshake (Socket & socket, LocalClientTLS & identity, Handler && handler)
		{
			m_Stream = std::make_unique<boost::asio::ssl::stream<Socket &>> (socket, identity.m_Context);
			m_Stream->async_handshake (boost::asio::ssl::stream_base::server, std::forward<Handler> (handler));
		}

		template <typename Handler>
		void ReadSome (Socket & socket, boost::asio::mutable_buffer bytes, Handler && handler)
		{
			if (m_Stream) m_Stream->async_read_some (bytes, std::forward<Handler> (handler));
			else socket.async_read_some (bytes, std::forward<Handler> (handler));
		}

		template <typename Handler>
		void Read (Socket & socket, boost::asio::mutable_buffer bytes, Handler && handler)
		{
			if (m_Stream) boost::asio::async_read (*m_Stream, bytes, std::forward<Handler> (handler));
			else boost::asio::async_read (socket, bytes, std::forward<Handler> (handler));
		}

		/// One active write per session. Dropping this timer
		/// revokes even a successful expiry already queued.
		template <typename Handler>
		void ArmWrite (Socket & socket, Handler timeout)
		{
			using Timer = boost::asio::steady_timer;
			auto timer = std::make_shared<Timer> (socket.get_executor (), std::chrono::seconds (60));
			timer->async_wait ([active = std::weak_ptr<Timer> (timer), timeout = std::move (timeout)]
				(const boost::system::error_code & ec)
				{ if (!ec && active.lock ()) timeout (); });
			m_WriteDeadline = std::move (timer);
		}

		void CancelWrite () { m_WriteDeadline.reset (); }

		template <typename Handler>
		void Write (Socket & socket, boost::asio::const_buffer bytes, Handler && handler)
		{
			if (m_Stream) boost::asio::async_write (*m_Stream, bytes, std::forward<Handler> (handler));
			else boost::asio::async_write (socket, bytes, std::forward<Handler> (handler));
		}

	private:
		std::unique_ptr<boost::asio::ssl::stream<Socket &>> m_Stream;
		std::shared_ptr<boost::asio::steady_timer> m_WriteDeadline;
	};
}

#endif
