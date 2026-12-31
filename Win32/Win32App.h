/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32App.
 *
 * Declares the desktop integration used by the Windows GUI build:
 * start, stop and message-loop entry points for the hidden main window,
 * graceful-shutdown controls, and the shutdown countdown queried by the
 * daemon.
 */

#ifndef WIN32APP_H__
#define WIN32APP_H__

#define I2PD_WIN32_CLASSNAME L"i2pd main window"

namespace i2p
{
namespace win32
{
	/*
	 * Session-end handling for the desktop window procedure.
	 * WM_QUERYENDSESSION permits the session change; only a committed
	 * WM_ENDSESSION (wParam TRUE) requests one window close so the
	 * entry point can run the ordered daemon stop.
	 */
	class DesktopSessionEnd final
	{
	public:
		static constexpr bool AllowQuery () noexcept { return true; }
		constexpr bool RequestClose (bool ending) noexcept
		{
			if (!ending || m_Requested) return false;
			m_Requested = true;
			return true;
		}

	private:
		bool m_Requested = false;
	};

	/// Create the desktop window and subscribe to network events.
	/// Call on the thread that will run RunWin32App(), outside SCM
	/// service mode. Return false on a matching instance or failure
	/// to register the class or create its window.
	bool StartWin32App ();
	/// Request a generic notification from any thread. Delivery is
	/// best effort and requires an active desktop message loop.
	void NotifyRouterError () noexcept;
	/// Release the desktop on the creating thread, including when
	/// router startup fails before the message loop starts. A call
	/// from another thread only requests a close on the owner thread.
	void StopWin32App ();
	/*
	 * Run until the router stops, the owner window closes or WM_QUIT
	 * arrives. Return zero for a clean stop, a posted quit code or -1
	 * when the desktop cannot arm its monitor or wait for input.
	 * @pre StartWin32App() succeeded on this thread.
	 */
	int RunWin32App ();
	/// Return whether the desktop queued a shutdown request.
	bool GracefulShutdown ();
	/// Return whether the desktop queued a cancellation request.
	bool StopGracefulShutdown ();
	/*
	 * Remaining graceful-drain seconds, or 0 when no countdown is armed.
	 * The value uses the current GetTickCount64() reading and rounds
	 * down to whole seconds.
	 */
	int GetGracefulShutdownRemainingTime ();
}
}
#endif // WIN32APP_H__
