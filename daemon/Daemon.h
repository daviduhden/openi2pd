/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Daemon.
 *
 * Declares the platform-neutral Daemon_Singleton lifecycle (init,
 * start, run and stop), the per-platform daemon singletons and the
 * optional privilege-separated log supervisor. The private
 * implementation owns the TUI, I2PControl, UPnP and NTP helpers.
 *
 */

#ifndef DAEMON_H__
#define DAEMON_H__

#include <atomic>
#include <cstdint>
#include <mutex>
#include "SupervisedRestart.h"
#include "SybilService.h"
#if defined(_WIN32) && !defined(QT_GUI_LIB)
#include "Win32/ServiceControl.h"
#endif
#include <memory>
#include <string>
#include <string_view>
#include <ostream>
#include <sstream>

namespace i2p
{
namespace util
{
	class Daemon_Singleton_Private;
	/// Process-wide router lifecycle shared by platform daemon front ends.
	/// init() prepares configuration and core state, start() starts
	/// services, and stop() tears them down in dependency order. Platform
	/// run() owns the main wait loop; requesting shutdown does not itself
	/// perform teardown.
	class Daemon_Singleton
	{
	public:
		/// Initialize router state, rolling back completed initialization
		/// phases when a later phase fails. The optional log stream remains
		/// shared.
		virtual bool init (int argc, char * argv[], std::shared_ptr<std::ostream> logstream);
		virtual bool init (int argc, char * argv[]);
		/// Start the initialized router and auxiliary services.
		virtual bool start ();
		/// Stop control clients and service threads before router state and
		/// logging.
		virtual bool stop ();
		virtual void run () { };

		virtual int GetGracefulShutdownInterval () const { return 0; };
		virtual void SetGracefulShutdownInterval (int seconds) { (void)seconds; };
		virtual bool SupportsGracefulShutdown () const { return false; };

		/*
		 * Begin or cancel a graceful drain without going through a signal
		 * handler. The implementation only changes the tunnel-acceptance flag
		 * and the platform shutdown countdown; the daemon loop remains the
		 * owner of the actual exit.
		 */
		bool BeginGracefulShutdown ();
		bool CancelGracefulShutdown ();
		/// Arm one successor for this service generation. The daemon
		/// thread owns teardown, even for an immediate restart.
		bool RequestRestart (std::string_view generation, bool immediate);

		/// Runtime I2PControl lifecycle outside ClientContext. The closed
		/// ADMIN SERVICE-SET path uses the same guarded state for its
		/// status provider and its start/stop transition.
		struct I2PControlRuntimeState
		{
			bool running = false;
			bool configured = false;
		};
		enum class RuntimeServiceChange : uint8_t
		{
			Started = 0,
			Stopped,
			AlreadyRunning,
			AlreadyStopped,
			Failed
		};
		I2PControlRuntimeState GetI2PControlRuntimeState () const;
		/// Start or stop I2PControl for this run only. The caller serializes
		/// against daemon shutdown (the admin queue is stopped first).
		/// Configuration is never modified; failures are caught and reported
		/// as a non-secret description in `error`.
		RuntimeServiceChange SetI2PControlRuntime (bool enabled, std::string & error);

		/// Bounded read/trigger surface for the daemon-owned Sybil service.
		/// Reports and status are immutable copies; no raw worker state or
		/// addresses escape through these calls.
		i2p::daemon::SybilServiceStatus GetSybilStatus () const;
		bool GetSybilReport (i2p::data::SybilReport & report) const;
		i2p::daemon::SybilRunResult RequestSybilRun (bool includeAll);

		void RequestImmediateShutdown ()
		{
			RestartPolicy ().Stop ();
			running.store (false, std::memory_order_release);
		}
		/// A health failure can race an administrative stop. Preserve the
		/// failure through the Windows host's final process and SCM status.
		void RequestHealthShutdown ()
		{
#if defined(_WIN32) && !defined(QT_GUI_LIB)
			m_HealthFailed.store (true, std::memory_order_release);
#endif
			RequestImmediateShutdown ();
		}
		void setDataDir (std::string_view path);

	public:
		bool isDaemon;
		std::atomic<bool> running;

	protected:
		Daemon_Singleton ();
		virtual ~Daemon_Singleton ();

		bool IsService () const;
#if defined(_WIN32) && !defined(QT_GUI_LIB)
		std::atomic<bool> m_HealthFailed { false };
#endif
		/// Advance an active drain on the daemon thread. Stop
		/// accepting cancellation once the final tick commits.
		bool AdvanceDrain ();

		/*
		 * Prepare workers before the parent installs its runtime sandbox.
		 * OpenBSD starts them before the first pledge. Each worker applies
		 * its own policy after exec; the core cannot spawn replacements
		 * after the process-creation barrier.
		 */
		bool PreparePrivsepWorkers ();
		/* Revoke installed storage callbacks and reap prepared workers
		 * during Unix startup rollback, including workers started by init().
		 */
		void StopPrivsepWorkers ();

		// d-pointer for the optional IPC service and UPnP/NTP helpers
		class Daemon_Singleton_Private;
		std::unique_ptr<Daemon_Singleton_Private> d;

	private:
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		// Start the separate supervisor that owns the log worker, and replace
		// it with bounded backoff if the supervisor process dies.
		bool StartPrivsepLogWorker ();
		void StopPrivsepLogWorker ();
		void RunPrivsepLogSupervisor ();
#endif

		// Transit acceptance observed when a graceful drain started, so a
		// cancellation restores the configured policy instead of forcing ON.
		std::atomic<bool> m_GracefulTransitRestore { false };
		std::mutex m_DrainMutex;
		void StartDrainLocked (bool immediate);

		std::string DaemonDataDir;
	};

	void PrintMainWindowText (std::stringstream & s); // for GUI

#if defined(QT_GUI_LIB) // check if QT
#define Daemon i2p::util::DaemonQT::Instance ()
	// dummy, invoked from RunQT
	class DaemonQT : public i2p::util::Daemon_Singleton
	{
	public:
		static DaemonQT & Instance ()
		{
			static DaemonQT instance;
			return instance;
		}
	};

#elif defined(_WIN32)
#define Daemon i2p::util::DaemonWin32::Instance ()
	class DaemonWin32 : public Daemon_Singleton
	{
	public:
		static DaemonWin32 & Instance ()
		{
			static DaemonWin32 instance;
			return instance;
		}

		bool init (int argc, char * argv[]) override;
		bool start () override;
		bool stop () override;
		void run () override;

		int GetGracefulShutdownInterval () const override;
		/// The SCM ran the complete lifecycle inside init(). The process
		/// entry point must not start a second desktop router.
		bool CompletedService () const noexcept { return m_ServiceCompleted; }
		/// Query after stop() has joined the health monitor.
		bool HostFailed () const noexcept
		{
			return m_MessageLoopFailed || m_HealthFailed.load (std::memory_order_acquire);
		}

	public:
		bool isGraceful;

	private:
		void RollbackStartup () noexcept;
		bool m_ServiceCompleted = false;
		bool m_MessageLoopFailed = false;
		i2p::win32::HostShutdown m_Shutdown;
		DaemonWin32 ()
			: isGraceful (false)
		{
		}
	};
#elif (defined(ANDROID) && !defined(ANDROID_BINARY))
#define Daemon i2p::util::DaemonAndroid::Instance ()
	// dummy, invoked from android/jni/DaemonAndroid.*
	class DaemonAndroid : public i2p::util::Daemon_Singleton
	{
	public:
		static DaemonAndroid & Instance ()
		{
			static DaemonAndroid instance;
			return instance;
		}
	};
#else // Unix-like systems, including Linux
	class DaemonUnix : public Daemon_Singleton
	{
	public:
		static DaemonUnix & Instance ()
		{
			static DaemonUnix instance;
			return instance;
		}

		bool start () override;
		bool stop () override;
		void run () override;

		bool SupportsGracefulShutdown () const override { return true; }
		void SetGracefulShutdownInterval (int seconds) override
		{
			gracefulShutdownInterval.store (seconds, std::memory_order_release);
		}
		int GetGracefulShutdownInterval () const override
		{
			return gracefulShutdownInterval.load (std::memory_order_acquire);
		};

	private:
		std::string pidfile;
		int pidFH = -1;

	public:
		std::atomic<int> gracefulShutdownInterval { 0 }; // in seconds
	};
#define Daemon i2p::util::DaemonUnix::Instance ()

#endif
}
}

#endif // DAEMON_H__
