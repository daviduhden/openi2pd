/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: DaemonWin32.
 *
 * Implements the Win32 daemon hooks around the shared Daemon singleton:
 * startup locale selection, service dispatch when running as
 * a service, and GUI start, stop and message-loop handling when built
 * with WIN32_APP. It also applies the insomnia execution-state request
 * and hides standard handles when file logging is active.
 *
 */

#include <chrono>
#include <clocale>
#include <memory>
#include <thread>
#include "Config.h"
#include "Daemon.h"
#include "Modern.h"
#include "util.h"
#include "Log.h"

#ifdef _WIN32
#include "Win32Service.h"
#ifdef WIN32_APP
#include <windows.h>
#include "Win32App.h"
#endif

namespace i2p
{
namespace util
{
	bool DaemonWin32::init (int argc, char * argv[])
	{
		// Pin timestamps before shared initialization. The desktop
		// uses UTF-16 and does not own the caller's console encoding.
		setlocale (LC_CTYPE, "");
		setlocale (LC_TIME, "C");

		if (!Daemon_Singleton::init (argc, argv)) return false;

		// The dispatcher owns this entire lifetime. Distinguish a
		// normal service exit from both startup failure and GUI mode.
		if (isDaemon)
		{
			// A refused dispatcher or handler registration can leave
			// init's storage workers alive without entering ServiceMain.
			auto rollback = i2p::modern::ScopeExit ([this] () noexcept { RollbackStartup (); });
			LogPrint (eLogDebug, "Daemon: running as service");
			const auto service = std::make_shared<I2PService> (SERVICE_NAME);
			if (!I2PService::Run (service))
			{
				const auto error = GetLastError ();
				LogPrint (eLogCritical, "Daemon: service dispatcher failed, code ", error);
				return false;
			}
			rollback.dismiss ();
			m_ServiceCompleted = true;
		}

		return true;
	}

	bool DaemonWin32::start ()
	{
		// In service mode ServiceMain owns rollback and the status
		// transition. The desktop has no other caller on failed startup.
		auto rollback = i2p::modern::ScopeExit ([this] () noexcept
		{
			if (!isDaemon) RollbackStartup ();
		});
#ifdef WIN32_APP
		// The SCM dispatches controls without a desktop message loop.
		if (!isDaemon && !i2p::win32::StartWin32App ()) return false;
		// A diagnostic callback can run on a worker thread. Post a
		// fixed event without forwarding any diagnostic bytes.
		if (!isDaemon)
			i2p::log::SetThrowFunction ([] (const std::string &) { i2p::win32::NotifyRouterError (); });
#endif
		if (!Daemon_Singleton::start ()) return false;
		if (i2p::log::Logger ().GetLogType () == eLogFile)
		{
			// The file sink is active. Do not duplicate its output on
			// handles inherited from the launcher.
			SetStdHandle (STD_OUTPUT_HANDLE, INVALID_HANDLE_VALUE);
			SetStdHandle (STD_ERROR_HANDLE, INVALID_HANDLE_VALUE);
		}
		bool insomnia;
		i2p::config::GetOption ("insomnia", insomnia);
		// Execution-state request, not a security control: it may be ignored
		// by the OS or overridden by a later power policy.
		if (insomnia) SetThreadExecutionState (ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
		rollback.dismiss ();
		return true;
	}

	void DaemonWin32::RollbackStartup () noexcept
	{
		try
		{
			stop ();
		}
		catch (...)
		{
			// The caller is already returning a startup failure.
			LogPrint (eLogCritical, "Daemon: Windows startup cleanup failed");
		}
	}

	bool DaemonWin32::stop ()
	{
		return m_Shutdown.Stop ([this]
		{
			RequestImmediateShutdown ();
#ifdef WIN32_APP
			// Release the window and its apartment before the router.
			if (!isDaemon) i2p::win32::StopWin32App ();
#endif
			return Daemon_Singleton::stop ();
		});
	}

	void DaemonWin32::run ()
	{
#ifdef WIN32_APP
		m_MessageLoopFailed = i2p::win32::RunWin32App () != 0;
#else
		// Console/service builds have no message loop to own; wait in bounded
		// slices so a requested shutdown is observed promptly.
		while (running)
		{
			std::this_thread::sleep_for (std::chrono::seconds (1));
		}
#endif
	}

	int DaemonWin32::GetGracefulShutdownInterval () const
	{
#ifdef WIN32_APP
		return i2p::win32::GetGracefulShutdownRemainingTime ();
#else
		return Daemon_Singleton::GetGracefulShutdownInterval ();
#endif
	}
}
}
#endif //_WIN32
