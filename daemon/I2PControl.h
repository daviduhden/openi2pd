/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PControl.
 *
 * Declares the TLS I2PControl service: an asynchronous JSON-RPC
 * dispatcher over TCP or a local stream socket, with bounded request
 * buffers, expiring tokens and the RouterManager method tables.
 *
 */

#ifndef I2P_CONTROL_H__
#define I2P_CONTROL_H__

#include <inttypes.h>
#include <atomic>
#include <thread>
#include <memory>
#include <array>
#include <chrono>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sstream>
#include <map>
#include <set>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/property_tree/ptree.hpp>
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS) && !defined(_WIN32)
#include "UnixPeer.h"
#include "UnixSocketPath.h"
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif
#include "I2PControlHandlers.h"
#include "I2PControlCredential.h"
#include "I2PControlCertificate.h"

namespace i2p
{
namespace client
{
	const size_t I2P_CONTROL_MAX_REQUEST_SIZE = 1024;
	typedef std::array<char, I2P_CONTROL_MAX_REQUEST_SIZE> I2PControlBuffer;
	const size_t I2P_CONTROL_MAX_CONNECTIONS = 64;
	const size_t I2P_CONTROL_MAX_TOKENS = 128;
	const size_t I2P_CONTROL_MAX_AUTHENTICATIONS_PER_MINUTE = 32;
	const std::chrono::seconds I2P_CONTROL_OPERATION_TIMEOUT { 15 };

	const uint64_t I2P_CONTROL_TOKEN_LIFETIME = 60 * 60; // 1 hour, in seconds
	const long I2P_CONTROL_CERTIFICATE_VALIDITY = 365 * 10; // 10 years
	const char I2P_CONTROL_CERTIFICATE_COMMON_NAME[] = "i2pd.i2pcontrol";
	const char I2P_CONTROL_CERTIFICATE_ORGANIZATION[] = "openi2pd";

	/*
	 * A method handler failure that must reach the client as a JSON-RPC
	 * error object instead of an empty successful result.
	 *
	 * Handlers throw before writing any member, so the dispatcher can
	 * discard the partial result and publish the exact code and message.
	 * The message is never built from a password or token.
	 */
	class I2PControlError : public std::runtime_error
	{
	public:
		I2PControlError (int code, std::string_view message)
			: std::runtime_error (std::string (message))
			, m_Code (code)
		{
		}
		int GetCode () const { return m_Code; }

	private:
		int m_Code;
	};

#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS) && !defined(_WIN32)
	/*
	 * AF_UNIX listener path hygiene.
	 *
	 * I2PControl and TUI share the same pathname policy. The directory
	 * must be protected against untrusted renames. Retain the identity
	 * across bind, mode restriction and teardown.
	 */
	namespace localcontrol
	{
		using i2p::ipc::IdentifySocketPath;
		using i2p::ipc::PrepareSocketPath;
		using i2p::ipc::RemoveSocketPath;
		using i2p::ipc::RestrictSocketPath;
		using i2p::ipc::SocketIdentity;

		inline bool IsSameUserPeer (int fd)
		{
			return i2p::ipc::SameUnixUser (fd);
		}

		inline constexpr bool HAS_PEER_CREDENTIALS = i2p::ipc::HasUnixPeerCredentials;

		/// The path and open descriptor form one lifetime. Publish only
		/// after setting the owner-only mode. Release the path first so
		/// the recorded inode cannot be reused during the identity check.
		class Listener final
		{
		public:
			Listener (boost::asio::io_context & service, const std::string & path)
				: m_Path (path), m_Acceptor (service)
			{
				std::string error;
				if (!PrepareSocketPath (m_Path, error)) throw std::invalid_argument (error);
				const boost::asio::local::stream_protocol::endpoint endpoint (m_Path);
				m_Acceptor.open (endpoint.protocol ());
				m_Acceptor.bind (endpoint);
				m_Identity = IdentifySocketPath (m_Path);
				try
				{
					if (!RestrictSocketPath (m_Path, m_Identity, error)) throw std::invalid_argument (error);
					m_Acceptor.listen ();
				}
				catch (...)
				{
					RemoveSocketPath (m_Path, m_Identity);
					throw;
				}
			}

			~Listener () { RemoveSocketPath (m_Path, m_Identity); }
			Listener (const Listener &) = delete;
			Listener & operator= (const Listener &) = delete;
			boost::asio::local::stream_protocol::acceptor & Acceptor () { return m_Acceptor; }

		private:
			const std::string m_Path;
			SocketIdentity m_Identity;
			boost::asio::local::stream_protocol::acceptor m_Acceptor;
		};
	}
#endif

	/// TLS JSON-RPC service with bounded connection, token and request
	/// state. A per-connection token owns registry admission until its
	/// async chain ends; timers and close callbacks let Stop() cancel
	/// accepted connections.
	/// @warning The service owns the event loop and must outlive its
	/// callbacks. Stop() joins the control thread on every caller that is
	/// not itself running on it; a Stop() issued by a control handler
	/// leaves the thread object in place, so the owner's Stop() or the
	/// destructor completes the join and destruction on the control
	/// thread itself remains unsupported.
	class I2PControlService : public I2PControlHandlers
	{
	public:
		I2PControlService (const std::string & address, int port);
		~I2PControlService ();

		void Start ();
		void Stop ();

	private:
		/// Shared with connection-token deleters, so registry cleanup does
		/// not depend on the lifetime of an individual socket or deadline
		/// timer.
		struct ConnectionRegistry
		{
			struct Entry
			{
				std::function<void ()> close;
				std::weak_ptr<boost::asio::steady_timer> deadline;
			};
			std::mutex mutex;
			std::map<uint64_t, Entry> entries;
			uint64_t nextID { 0 };
		};

		// Construct before publishing the entry. Stack unwinding after
		// admission then releases the slot even if an allocation fails.
		struct ConnectionLease
		{
			explicit ConnectionLease (const std::shared_ptr<ConnectionRegistry> & owner) : registry (owner) { }
			ConnectionLease (const ConnectionLease &) = delete;
			ConnectionLease & operator= (const ConnectionLease &) = delete;
			~ConnectionLease ()
			{
				if (id)
				{
					std::lock_guard lock (registry->mutex);
					registry->entries.erase (id);
				}
			}
			std::shared_ptr<ConnectionRegistry> registry;
			uint64_t id = 0;
		};

		// Outcome of presenting a session token. Missing, unknown and expired
		// are distinct protocol errors, so the distinction is kept here.
		enum class TokenCheck
		{
			Valid = 0,
			Missing,
			Unknown,
			Expired
		};

		void Run ();
		void Accept ();
		template <typename ssl_socket>
		void HandleAccepted (const boost::system::error_code & ecode, std::shared_ptr<ssl_socket> newSocket);
		template <typename ssl_socket>
		void Handshake (std::shared_ptr<ssl_socket> socket, std::shared_ptr<boost::asio::steady_timer> deadline,
			std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void ReadRequest (std::shared_ptr<ssl_socket> socket, std::shared_ptr<boost::asio::steady_timer> deadline,
			std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void HandleRequestReceived (const boost::system::error_code & ecode, size_t bytes_transferred,
			std::shared_ptr<ssl_socket> socket, std::shared_ptr<I2PControlBuffer> buf,
			std::shared_ptr<boost::asio::steady_timer> deadline, std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void ReadRawRequestBody (std::shared_ptr<ssl_socket> socket, std::shared_ptr<std::string> request,
			std::shared_ptr<I2PControlBuffer> buffer, std::shared_ptr<boost::asio::steady_timer> deadline,
			std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void ProcessRequest (std::shared_ptr<ssl_socket> socket, std::shared_ptr<std::string> request, bool isHtml,
			std::shared_ptr<boost::asio::steady_timer> deadline, std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void HandleHttpRequest (std::shared_ptr<ssl_socket> socket, std::shared_ptr<std::string> request,
			std::shared_ptr<boost::asio::steady_timer> deadline, std::shared_ptr<void> connection);
		template <typename ssl_socket>
		void SendResponse (std::shared_ptr<ssl_socket> socket, std::ostringstream & response, bool isHtml,
			std::shared_ptr<boost::asio::steady_timer> deadline, std::shared_ptr<void> connection);

		I2PControlCertificateCreateOutcome CreateCertificate (const char * crt_path, const char * key_path);
		void OpenListener ();
		void RetireConnections ();

	private:
		// methods
		typedef void (I2PControlService::*MethodHandler) (
			const boost::property_tree::ptree & params, std::ostringstream & results);

		void AuthenticateHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void EchoHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void I2PControlHandler (const boost::property_tree::ptree & params, std::ostringstream & results);
		void RouterManagerHandler (const boost::property_tree::ptree & params, std::ostringstream & results);

		// I2PControl
		typedef bool (I2PControlService::*I2PControlRequestHandler) (const std::string & value);
		bool PasswordHandler (const std::string & value);

		// RouterManager
		typedef void (I2PControlService::*RouterManagerRequestHandler) (std::ostringstream & results);
		void ShutdownHandler (std::ostringstream & results);
		void ShutdownGracefulHandler (std::ostringstream & results);
		void RestartHandler (std::ostringstream & results);
		void RestartGracefulHandler (std::ostringstream & results);
		void ReseedHandler (std::ostringstream & results);
		void RequestSupervisedRestart (bool immediate, std::string_view responseName, std::ostringstream & results);

	private:
		// All credential, token and throttle state is owned by the single
		// control io_context thread. Password changes therefore complete
		// between authentication requests without a second lock.
		I2PControlCredentialState m_CredentialState;
		std::string m_CredentialPath;
		bool m_DefaultPassword { false };
		const std::string m_Address;
		const int m_Port;
		std::atomic<bool> m_IsRunning;
		std::unique_ptr<std::thread> m_Thread;

		boost::asio::io_context m_Service;
		std::unique_ptr<boost::asio::ip::tcp::acceptor> m_Acceptor;
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS) && !defined(_WIN32)
		std::unique_ptr<localcontrol::Listener> m_LocalListener;
#elif defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
		std::unique_ptr<boost::asio::local::stream_protocol::acceptor> m_LocalAcceptor;
#endif
		boost::asio::ssl::context m_SSLContext;
		boost::asio::steady_timer m_ShutdownTimer;
		std::map<std::string, uint64_t> m_Tokens; // token -> expiration time in seconds since epoch
		uint64_t m_AuthenticationWindowStart { 0 };
		size_t m_AuthenticationsInWindow { 0 };
		std::shared_ptr<ConnectionRegistry> m_Connections { std::make_shared<ConnectionRegistry> () };
		void PurgeExpiredTokens (uint64_t now);
		TokenCheck CheckToken (const std::string & token);

		std::map<std::string, MethodHandler> m_MethodHandlers;
		std::map<std::string, I2PControlRequestHandler> m_I2PControlHandlers;
		std::map<std::string, RouterManagerRequestHandler> m_RouterManagerHandlers;
	};
}
}

#endif
