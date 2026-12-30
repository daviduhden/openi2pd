/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PService.
 *
 * Declares the base class for client services, its handler lifetime
 * protocol and the bidirectional socket pipe used by tunnel
 * implementations. It also defines the readiness and idle-close policy
 * shared by acceptors.
 *
 */

#ifndef I2PSERVICE_H__
#define I2PSERVICE_H__

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_set>
#include <memory>
#include <stdexcept>
#include <functional>
#include <vector>
#include <string>
#include <string_view>
#include <utility>
#include <boost/asio.hpp>
#include "Destination.h"
#include "Identity.h"
#include "AddressBook.h"
#include "Log.h"

namespace i2p
{
namespace client
{
	constexpr int I2P_SERVICE_READINESS_CHECK_INTERVAL = 1; // in seconds
	constexpr uint64_t I2P_SERVICE_MIN_CLOSE_IDLE_TIME = 30000; // in milliseconds
	constexpr size_t MAX_SERVICE_READY_CALLBACKS = 1024;
	constexpr size_t MAX_ACCEPTED_HANDLERS = 1024;

	struct HTTPGzipStats;
	class I2PServiceHandler;
	/// Shared owner for a client destination and its active service
	/// handlers. Handler entries retain shared ownership; handlers refer
	/// back weakly so the registry does not itself create an ownership
	/// cycle.
	class I2PService : public std::enable_shared_from_this<I2PService>
	{
	public:
		typedef std::function<void (const boost::system::error_code &)> ReadyCallback;

	public:
		I2PService (std::shared_ptr<ClientDestination> localDestination = nullptr);
		I2PService (i2p::data::SigningKeyType kt);
		virtual ~I2PService ();

		/// Optional HTTP content coding policy and counters. A
		/// snapshot can outlive its service. Null means unsupported.
		virtual std::shared_ptr<HTTPGzipStats> HTTPCompression () const { return { }; }
		/// Change future negotiations only. Unsupported listeners
		/// return false and never advertise the coding.
		bool SetHTTPCompression (bool enabled);

		/// Configure an additional per-listener cap before Start.
		/// Zero preserves the existing service admission policy.
		void SetSessionLimit (size_t limit)
		{
			if (IsRunning () || limit > MAX_ACCEPTED_HANDLERS)
				throw std::invalid_argument ("Invalid listener session limit");
			m_SessionLimit = limit;
		}
		size_t SessionLimit () const { return m_SessionLimit; }

		/// Charge new sessions under the publication lock. Existing
		/// handler handoffs keep their original admission. The admitted
		/// handler records the current lifecycle generation.
		bool AdmitSession (const std::shared_ptr<I2PServiceHandler> & conn);
		/// Admit a newly created handler in the current running
		/// generation. Returns false without taking ownership when the
		/// service is not running or the handler is already registered;
		/// the caller must terminate the unadmitted candidate.
		bool AddHandler (std::shared_ptr<I2PServiceHandler> conn);
		/// Admit a successor handed over by a handler registered in
		/// @a generation. A callback from an older run (before Stop or
		/// restart) is refused even when the service is running again.
		/// The caller retains the candidate and must terminate it on
		/// refusal.
		bool AddHandler (std::shared_ptr<I2PServiceHandler> conn, uint64_t generation);
		/// Current handler admission generation. It changes on Stop(),
		/// ClearHandlers() and destruction; zero is never admitted.
		uint64_t GetHandlerGeneration () const;
		/// Transfer a live registration under the same barrier as
		/// ClearHandlers. The caller retains both owners and closes
		/// the successor on failure. A restart cannot revive an
		/// already detached handoff; the prior handler must belong to
		/// the current generation.
		bool ReplaceHandler (std::shared_ptr<I2PServiceHandler> prior, std::shared_ptr<I2PServiceHandler> next);
		inline void RemoveHandler (std::shared_ptr<I2PServiceHandler> conn)
		{
			std::unique_lock<std::mutex> l (m_HandlersMutex);
			m_Handlers.erase (conn);
		}
		/// Close handler admission for the current generation, detach a
		/// snapshot under the registry lock, then terminate its handlers
		/// outside that lock because termination can re-enter
		/// RemoveHandler(). Destination-service handlers are serialized
		/// on the destination's owning executor when it can still run;
		/// an executor-thread caller and a stopped/unavailable service
		/// terminate directly. Retire earlier readiness requests and
		/// stream publication authority without reopening a stopped
		/// service.
		void ClearHandlers ();
		size_t GetNumHandlers () const
		{
			std::unique_lock<std::mutex> l (m_HandlersMutex);
			return m_Handlers.size ();
		}

		void SetConnectTimeout (uint64_t timeout);
		/// Configure before Start. Zero disables reduction. If the
		/// close threshold comes first, skip the reduced phase.
		void SetReduceIdleTime (uint64_t milliseconds);
		void SetCloseIdleTime (uint64_t idleTime);
		void SetNewDestOnResume (bool newDestOnResume) { m_NewDestOnResume = newDestOnResume; }
		/// Snapshot the actual pool demand, including sharing overrides.
		i2p::tunnel::PoolDemand GetIdleDemand () const;
		/// Configuration only. Sharing can still keep the pool active.
		bool HasIdlePolicy () const { return m_CloseIdleTime.load () || m_ReduceIdleTime.load (); }
		/// Before Start, allow idle checks across a managed listener
		/// swap. Only an exclusive owner may reduce pool demand.
		void EnableIdleHandover () { m_IdleHandover = true; }
		void UpdateLastActivityTime ();

		/*
		 * Await destination readiness in the current lifecycle generation.
		 * A constructed service accepts requests before Start(). Stop(),
		 * restart and ClearHandlers() retire earlier requests; cancellation
		 * completes on the destination executor when its queue is drained.
		 * At most MAX_SERVICE_READY_CALLBACKS wait per generation; excess
		 * or closed-generation requests are refused synchronously outside
		 * locks, with no_buffer_space or operation_aborted respectively.
		 * Callback exceptions are contained so other requests still finish.
		 * Timer arming/selection failure completes affected pending requests
		 * with no_buffer_space; already selected outcomes remain unchanged.
		 * @param cb non-empty callback; reentrant registration is allowed
		 */
		void AddReadyCallback (ReadyCallback cb);

		inline std::shared_ptr<ClientDestination> GetLocalDestination () { return m_LocalDestination; }
		inline std::shared_ptr<const ClientDestination> GetLocalDestination () const { return m_LocalDestination; }
		inline void SetLocalDestination (std::shared_ptr<ClientDestination> dest)
		{
			if (m_LocalDestination) m_LocalDestination->Release ();
			if (dest) dest->Acquire ();
			m_LocalDestination = dest;
		}
		/// Resolve @a dest through the address book and open one I2P stream.
		/// The name comes from a local client or proxy request and is
		/// therefore untrusted: an unresolvable or invalid name completes
		/// with `nullptr` instead of throwing. Admission failures complete
		/// synchronously; accepted work completes on the destination's
		/// io_context. A b33/blinded name takes the
		/// blinded-key path rather than being looked up as a b32 hash.
		/// @param streamRequestComplete completion retained by value and
		///        invoked exactly once with the opened stream, or with
		///        `nullptr` when the name cannot be resolved; it must not
		///        be empty
		/// @param dest full base64 destination, `.i2p` host name or b33 label
		/// @param port destination port, 0 when the service supplies it
		void CreateStream (StreamRequestComplete streamRequestComplete, std::string_view dest, uint16_t port = 0);
		/// Same as above for an address that was already resolved by the
		/// caller. When a connect timeout is configured and the destination
		/// is not yet ready, the request waits on a readiness callback that
		/// retains revocable generation authority. A stopped or restarted
		/// generation detected at completion yields `nullptr` and closes
		/// the returned stream. This is a check-time stale-result guard,
		/// not atomic handler publication against concurrent Stop().
		/// This revokes result publication, not an already-issued lookup or
		/// remote side effect. Admission refusal completes synchronously.
		/// @param complete completion retained by value and invoked exactly
		///        once with the opened stream or with `nullptr`; it must not
		///        be empty
		/// @param address resolved address; it must not be null, and its
		///        identity selects the ident-hash or blinded-key path
		/// @param port destination port passed through unchanged
		void CreateStream (StreamRequestComplete complete, std::shared_ptr<const Address> address, uint16_t port);
		auto & GetService () { return m_LocalDestination->GetService (); }

		virtual void Start ();
		virtual void Stop ();

		// True between a successful Start() and Stop(). ServiceAcceptor,
		// client and server tunnels update it through the base methods so the
		// administrative inventory can report a disabled or stopped tunnel.
		bool IsRunning () const { return m_Running.load (); }

		virtual const char * GetName () const { return "Generic I2P Service"; }

	protected:
		template <typename Callback> void IterateHandlers (Callback && callback)
		{
			std::unique_lock<std::mutex> l (m_HandlersMutex);
			for (auto it : m_Handlers) callback (it);
		}

	private:
		struct ReadyWait
		{
		};
		enum class ReadyCheckpoint
		{
			WaitAllocation,
			WaitRegistration,
			SelectionAllocation
		};
		struct ReadyGeneration
		{
			explicit ReadyGeneration (std::shared_ptr<ClientDestination> dest)
				: destination (dest)
				, timer (dest->GetService ())
			{
			}
			ClientDestination::SessionRun Session () const
			{
				const auto owner = destination.lock ();
				return owner ? owner->GetSessionRun () : nullptr;
			}
			std::weak_ptr<ClientDestination> destination;
			boost::asio::steady_timer timer;
			std::mutex mutex;
			std::atomic<bool> accepting { true };
			std::atomic<size_t> pendingResume { 0 };
			std::vector<std::pair<ReadyCallback, uint64_t>> callbacks;
			std::shared_ptr<ReadyWait> wait;
			void (*checkpointForTesting) (ReadyCheckpoint) = nullptr;
			// Selection-only fixture clock, accessed under this mutex.
			uint64_t (*nowForTesting) () = nullptr;
		};
		// Publication precedes generation locking. Completion never calls
		// user code under either lock. Timers retain neither service nor
		// destination; canceled completions still require executor drainage.
		std::shared_ptr<ReadyGeneration> GetReadyGeneration () const;
		void OpenStream (const std::shared_ptr<ReadyGeneration> & generation, StreamRequestComplete complete,
			std::shared_ptr<const Address> address, uint16_t port);
		void ResetReadyGeneration (bool accepting, bool preserveClosed = false);
		void RegisterReadyCallback (const std::shared_ptr<ReadyGeneration> & generation, ReadyCallback cb);
		// Called with generation->mutex held. Publish wait authority only
		// after async registration succeeds; failures leave wait empty.
		static void TriggerReadyCheckTimer (const std::shared_ptr<ReadyGeneration> & generation);
		static void HandleReadyCheckTimer (const boost::system::error_code & ec,
			const std::shared_ptr<ReadyGeneration> & generation, const std::shared_ptr<ReadyWait> & wait);
		static StreamRequestComplete GuardStreamCompletion (const std::shared_ptr<ReadyGeneration> & generation,
			const ClientDestination::SessionRun & run, StreamRequestComplete complete);
		static void InvokeReadyCallback (ReadyCallback & callback, const boost::system::error_code & ec);
		friend struct I2PServiceReadinessTestAccess;
		struct IdleWait
		{
		};
		struct ResumeAttempt
		{
			std::weak_ptr<ReadyGeneration> service;
			ClientDestination::SuspensionPtr suspension;
		};
		// Timer mutation and wait identity share this gate. Callbacks borrow
		// the service and cannot retain its destination or owned executor.
		void ScheduleIdleCheckTimer ();
		static boost::asio::steady_timer::time_point IdleDeadline (
			boost::asio::steady_timer::time_point now, uint64_t idleTime);
		void ScheduleIdleCheckTimerLocked ();
		uint64_t NextIdleThresholdLocked () const;
		void ApplyIdleLocked (uint64_t elapsed);
		void RetireIdleCheckTimer ();
		void HandleIdleCheckTimer (const boost::system::error_code & ec, const std::shared_ptr<IdleWait> & wait);
		void UpdateLastActivityTime (const std::shared_ptr<ReadyGeneration> & generation);
		void Resume (const std::shared_ptr<ReadyGeneration> & generation);
		void RenewIdleIdentity (const std::shared_ptr<ResumeAttempt> & token);

	private:
		std::shared_ptr<ClientDestination> m_LocalDestination;
		std::unordered_set<std::shared_ptr<I2PServiceHandler>> m_Handlers;
		size_t m_SessionLimit = 0;
		uint64_t m_HandlerGeneration = 1;
		mutable std::mutex m_HandlersMutex;
		mutable std::mutex m_ReadinessMutex;
		std::shared_ptr<ReadyGeneration> m_ReadyGeneration;
		std::atomic<uint64_t> m_ConnectTimeout; // in seconds
		std::atomic<uint64_t> m_CloseIdleTime; // in milliseconds
		std::atomic<uint64_t> m_ReduceIdleTime { 0 };
		bool m_IdleHandover = false;
		std::atomic<bool> m_NewDestOnResume;
		std::atomic<uint64_t> m_LastActivityTime; // monotonic milliseconds
		mutable std::mutex m_IdleMutex;
		std::unique_ptr<boost::asio::steady_timer> m_IdleCheckTimer;
		std::shared_ptr<IdleWait> m_IdleWait;
		std::shared_ptr<ResumeAttempt> m_ResumeToken;
		std::atomic<bool> m_Running { false };

		static constexpr size_t NEVER_TIMES_OUT = 0;
	};

	/// Base for a service-owned handler. Kill() makes derived teardown
	/// idempotent; Done() removes the handler if its weak owner still
	/// exists.
	class I2PServiceHandler
	{
	public:
		I2PServiceHandler (std::shared_ptr<I2PService> parent)
			: m_Service (parent)
		{
		}
		virtual ~I2PServiceHandler () { }
		//If you override this make sure you call it from the children
		virtual void Handle () { }; //Start handling the socket
		virtual void Start () { };

		// Virtual: a derived handler owns the resource that must actually be
		// released (socket, stream, TLS object). ClearHandlers dispatches
		// through this base, so a non-virtual Terminate used to set m_Dead
		// first and make the real teardown a no-op, leaking every live
		// connection of a stopping service.
		virtual void Terminate () { Kill (); };

	protected:
		// Generation captured when the owner admitted this handler.
		// Handover callbacks pass it to AddHandler() so a late callback
		// from an earlier run cannot publish into a restarted service.
		inline uint64_t GetAdmissionGeneration () const noexcept
		{
			return m_AdmissionGeneration.load (std::memory_order_acquire);
		}
		// Call when terminating or handing over to avoid race conditions
		inline bool Kill () { return m_Dead.test_and_set (); }
		// Call when done to clean up (make sure Kill is called first)
		inline void Done (std::shared_ptr<I2PServiceHandler> me)
		{
			auto owner = GetOwner ();
			if (owner) owner->RemoveHandler (me);
		}
		// Call to talk with the owner
		// the owner may be destroyed while a handler is still working on
		// another thread, so it is only reachable through a weak pointer
		inline std::shared_ptr<I2PService> GetOwner () const { return m_Service.lock (); }

	private:
		friend class I2PService;
		void SetAdmissionGeneration (uint64_t generation) noexcept
		{
			m_AdmissionGeneration.store (generation, std::memory_order_release);
		}

		std::weak_ptr<I2PService> m_Service;
		std::atomic_flag m_Dead; //To avoid cleaning up multiple times
		std::atomic<uint64_t> m_AdmissionGeneration { 0 };
	};

	const size_t SOCKETS_PIPE_BUFFER_SIZE = 8192 * 8;

	/// Bidirectional asynchronous pipe with one fixed buffer per
	/// direction. Each read is followed by a complete write before reusing
	/// that buffer; callbacks retain the pipe and both endpoints while IO
	/// is in flight.
	/// Destruction closes both endpoints without acquiring a shared owner.
	/// Active termination also unregisters the handler while an owner exists.
	template <typename SocketUpstream, typename SocketDownstream>
	class SocketsPipe : public I2PServiceHandler,
						public std::enable_shared_from_this<SocketsPipe<SocketUpstream, SocketDownstream>>
	{
	public:
		SocketsPipe (std::shared_ptr<I2PService> owner, std::shared_ptr<SocketUpstream> upstream,
			std::shared_ptr<SocketDownstream> downstream)
			: I2PServiceHandler (owner)
			, m_up (upstream)
			, m_down (downstream)
		{
			try
			{
				boost::asio::socket_base::receive_buffer_size option (SOCKETS_PIPE_BUFFER_SIZE);
				upstream->set_option (option);
				downstream->set_option (option);
			}
			catch (boost::system::system_error & ex)
			{
				std::string name;
				if (GetOwner ()) name = GetOwner ()->GetName ();
				LogPrint (eLogWarning, "SocketsPipe: ", name, " failed to set receive buffer size: ", ex.what ());
			}
		}
		~SocketsPipe () { CloseSockets (); }

		void Start () override
		{
			Transfer (m_up, m_down, m_upstream_to_down_buf, SOCKETS_PIPE_BUFFER_SIZE); // receive from upstream
			Transfer (m_down, m_up, m_downstream_to_up_buf, SOCKETS_PIPE_BUFFER_SIZE); // receive from upstream
		}

	private:
		void Terminate () override
		{
			if (Kill ()) return;
			CloseSockets ();
			if (auto self = SocketsPipe<SocketUpstream, SocketDownstream>::weak_from_this ().lock ())
				Done (std::move (self));
		}

		// Also used after the last shared owner has gone. Descriptor close
		// failures cannot throw through a destructor or strand the peer.
		void CloseSockets () noexcept
		{
			boost::system::error_code ignored;
			if (m_up)
			{
				m_up->close (ignored);
				m_up = nullptr;
			}
			if (m_down)
			{
				m_down->close (ignored);
				m_down = nullptr;
			}
		}

		template <typename From, typename To>
		void Transfer (std::shared_ptr<From> from, std::shared_ptr<To> to, uint8_t * buf, size_t len)
		{
			if (!from || !to || !buf) return;
			auto s = SocketsPipe<SocketUpstream, SocketDownstream>::shared_from_this ();
			from->async_read_some (boost::asio::buffer (buf, len),
				[from, to, s, buf, len] (const boost::system::error_code & ecode, std::size_t transferred)
				{
					if (ecode == boost::asio::error::operation_aborted) return;
					if (!ecode)
					{
						boost::asio::async_write (*to, boost::asio::buffer (buf, transferred),
							boost::asio::transfer_all (),
							[from, to, s, buf, len] (const boost::system::error_code & ecode, std::size_t transferred)
							{
								(void)transferred;
								if (ecode == boost::asio::error::operation_aborted) return;
								if (!ecode)
									s->Transfer (from, to, buf, len);
								else
								{
									LogPrint (eLogWarning, "SocketsPipe: Write error:", ecode.message ());
									s->Terminate ();
								}
							});
					}
					else
					{
						LogPrint (eLogWarning, "SocketsPipe: Read error:", ecode.message ());
						s->Terminate ();
					}
				});
		}

	private:
		uint8_t m_upstream_to_down_buf[SOCKETS_PIPE_BUFFER_SIZE], m_downstream_to_up_buf[SOCKETS_PIPE_BUFFER_SIZE];
		std::shared_ptr<SocketUpstream> m_up;
		std::shared_ptr<SocketDownstream> m_down;
	};

	template <typename SocketUpstream, typename SocketDownstream>
	std::shared_ptr<I2PServiceHandler> CreateSocketsPipe (std::shared_ptr<I2PService> owner,
		std::shared_ptr<SocketUpstream> upstream, std::shared_ptr<SocketDownstream> downstream)
	{
		return std::make_shared<SocketsPipe<SocketUpstream, SocketDownstream>> (owner, upstream, downstream);
	}

	// A local listener must not let an unauthenticated peer allocate
	// handlers without bound. The cap is per listener and applies to every
	// accepted socket, including those still in a proxy handshake.

	/// Listener that creates one service handler per accepted socket.
	/// Serialize lifecycle calls. Admission takes the accept lock
	/// before handler publication and initial asynchronous setup.
	/// A handler must not re-enter Start or Stop synchronously.
	template <typename Protocol> class ServiceAcceptor : public I2PService
	{
	public:
		ServiceAcceptor (const typename Protocol::endpoint & localEndpoint,
			std::shared_ptr<ClientDestination> localDestination = nullptr)
			: I2PService (localDestination)
			, m_LocalEndpoint (localEndpoint)
		{
		}

		virtual ~ServiceAcceptor () { Stop (); }
		void Start () override
		{
			// Bind before publishing the running state. In particular,
			// a failed bidirectional proxy must leave no live listener.
			auto listener
				= std::make_shared<typename Protocol::acceptor> (GetService (), GetLocalEndpoint (), ReuseAddress ());
			try
			{
				I2PService::Start ();
				std::lock_guard admission (m_AcceptMutex);
				m_LocalEndpoint = listener->local_endpoint ();
				m_ListenerTicket.clear ();
				m_Acceptor = std::move (listener);
				Accept ();
			}
			catch (...)
			{
				ServiceAcceptor::Stop ();
				throw;
			}
		}
		void Stop () override
		{
			{
				std::lock_guard admission (m_AcceptMutex);
				if (m_Acceptor)
				{
					boost::system::error_code ignored;
					m_Acceptor->close (ignored);
					m_Acceptor.reset ();
					m_ListenerTicket.clear ();
				}
			}
			// Retire the accept generation before snapshotting handlers.
			I2PService::Stop ();
			ClearHandlers ();
		}
		typename Protocol::endpoint GetLocalEndpoint () const
		{
			std::lock_guard admission (m_AcceptMutex);
			return m_LocalEndpoint;
		}

		/// Identify a live bind, even when the same service object stops
		/// and starts between two observations. This identifier cannot
		/// authorize a tunnel mutation. The issuer only obtains randomness.
		std::string ListenerTicket (const typename Protocol::endpoint & expected, std::string (*issue) ())
		{
			std::lock_guard admission (m_AcceptMutex);
			if (!m_Acceptor || !IsRunning () || expected != m_LocalEndpoint || !issue) return { };
			if (m_ListenerTicket.empty ()) m_ListenerTicket = issue ();
			return m_ListenerTicket;
		}

		const char * GetName () const override { return "Generic TCP/IP accepting daemon"; }

	protected:
		/// Paired listeners may require exclusive local binding.
		virtual bool ReuseAddress () const { return true; }
		virtual std::shared_ptr<I2PServiceHandler> CreateHandler (std::shared_ptr<typename Protocol::socket> socket)
			= 0;

	private:
		void Accept ()
		{
			auto newSocket = std::make_shared<typename Protocol::socket> (GetService ());
			// The pending accept outlives a stop/destroy of this service, so the
			// completion must not dereference a raw owner. Accept() runs from
			// Start() on an already shared service; before that the weak form
			// keeps the historical behaviour.
			std::weak_ptr<ServiceAcceptor> weakSelf
				= std::static_pointer_cast<ServiceAcceptor> (weak_from_this ().lock ());
			std::weak_ptr<typename Protocol::acceptor> generation = m_Acceptor;
			m_Acceptor->async_accept (*newSocket,
				[newSocket, weakSelf, generation] (const boost::system::error_code & ecode)
				{
					auto self = weakSelf.lock ();
					if (!self)
					{
						boost::system::error_code ignored;
						newSocket->close (ignored);
						return;
					}
					std::lock_guard admission (self->m_AcceptMutex);
					if (!self->m_Acceptor || generation.lock () != self->m_Acceptor
						|| ecode == boost::asio::error::operation_aborted)
						return;
					if (!ecode)
					{
						if (self->GetNumHandlers () >= MAX_ACCEPTED_HANDLERS
							|| (self->SessionLimit () && self->GetNumHandlers () >= self->SessionLimit ()))
						{
							LogPrint (eLogWarning, "ServiceAcceptor: ", self->GetName (),
								" rejected a connection at the active handler limit");
							boost::system::error_code ignored;
							newSocket->close (ignored);
							self->Accept ();
							return;
						}
						LogPrint (eLogDebug, "ServiceAcceptor: ", self->GetName (), " accepted");
						auto handler = self->CreateHandler (newSocket);
						if (handler && self->AdmitSession (handler))
							handler->Handle ();
						else
							newSocket->close ();
						self->Accept ();
					}
					else
						LogPrint (eLogError, "ServiceAcceptor: ", self->GetName (),
							" closing socket on accept because: ", ecode.message ());
				});
		}

	private:
		typename Protocol::endpoint m_LocalEndpoint;
		mutable std::mutex m_AcceptMutex;
		std::shared_ptr<typename Protocol::acceptor> m_Acceptor;
		std::string m_ListenerTicket;
	};

	class TCPIPAcceptor : public ServiceAcceptor<boost::asio::ip::tcp>
	{
	public:
		TCPIPAcceptor (
			const std::string & address, uint16_t port, std::shared_ptr<ClientDestination> localDestination = nullptr)
			: ServiceAcceptor (
				  boost::asio::ip::tcp::endpoint (boost::asio::ip::make_address (address), port), localDestination)
		{
		}
	};
}
}

#endif
