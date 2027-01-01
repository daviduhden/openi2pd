/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32App.
 *
 * Implements the Win32 desktop shell: a hidden main window with tray
 * icon and popup menu, About, exit, reload, transit and datadir
 * actions, and a periodically repainted status window. Timers drive
 * frame updates and graceful shutdown. COM network-state monitoring
 * starts only outside service mode.
 *
 */

#include <atomic>
#include <string.h>
#include <sstream>
#include <string>
#include <string_view>
#include <windows.h>
#include <shellapi.h>
#include "ClientContext.h"
#include "Config.h"
#include "FS.h"
#include "I18N.h"
#include "Modern.h"
#include "RouterContext.h"
#include "Tunnel.h"
#include "version.h"
#include "resource.h"
#include "Daemon.h"
#include "Win32App.h"
#include "WindowText.h"
#include "GracefulShutdown.h"
#include "Win32NetState.h"
#include "Log.h"

#define ID_ABOUT 2000
#define ID_EXIT 2001
#define ID_APP 2003
#define ID_GRACEFUL_SHUTDOWN 2004
#define ID_STOP_GRACEFUL_SHUTDOWN 2005
#define ID_RELOAD 2006
#define ID_ACCEPT_TRANSIT 2007
#define ID_DECLINE_TRANSIT 2008
#define ID_DATADIR 2009

#define ID_TRAY_ICON 2050
#define WM_TRAYICON (WM_USER + 1)
#define WM_ROUTER_ERROR (WM_APP + 2)

#define IDT_GRACEFUL_SHUTDOWN_TIMER 2100
#define FRAME_UPDATE_TIMER 2101
#define IDT_GRACEFUL_TUNNELCHECK_TIMER 2102
#define IDT_ROUTER_STATE_TIMER 2103

namespace i2p
{
namespace win32
{
	static std::atomic<HWND> g_Window { nullptr };
	static std::atomic<ULONGLONG> g_GracefulShutdownEndtime { 0 };
	static bool g_RestoreTransit = false;
	static DesktopSessionEnd g_SessionEnd;

	// The title also identifies the single-instance window.
	static constexpr wchar_t WindowTitle[] = L"OpenI2Pd";

	static int ShowMessage (HWND window, std::string_view message, UINT flags = MB_ICONINFORMATION | MB_OK)
	{
		wchar_t text[512];
		if (!CopyWindowText (text, message, WindowTextLayout::Multiline) || !text[0]) return 0;
		const auto result = MessageBoxW (window, text, WindowTitle, flags);
		// The message box can return after its owner has been destroyed.
		return window && g_Window.load () != window ? 0 : result;
	}

	static void ShowPopupMenu (HWND hWnd)
	{
		POINT position;
		if (!GetCursorPos (&position)) return;
		HMENU hPopup = CreatePopupMenu ();
		if (!hPopup) return;
		auto cleanup = i2p::modern::ScopeExit ([hPopup] { DestroyMenu (hPopup); });
		bool complete = true;
		auto item = [&] (UINT id, std::string_view label, UINT state = MF_ENABLED)
		{
			wchar_t text[128];
			if (!CopyWindowText (text, label) || !text[0] || !AppendMenuW (hPopup, MF_STRING | state, id, text))
				complete = false;
		};
		const bool graceful = i2p::util::DaemonWin32::Instance ().isGraceful;
		item (ID_DATADIR, tr ("Open &data folder"));
		item (ID_APP, tr ("Show &status"));
		item (ID_ABOUT, tr ("&About OpenI2Pd"));
		if (!AppendMenuW (hPopup, MF_SEPARATOR, 0, nullptr)) return;
		if (i2p::context.AcceptsTunnels ())
			item (ID_DECLINE_TRANSIT, tr ("Decline &new transit tunnels"));
		else
			item (ID_ACCEPT_TRANSIT, tr ("Accept &transit tunnels"), graceful ? MF_GRAYED : MF_ENABLED);
		item (ID_RELOAD, tr ("&Reload tunnel settings"));
		if (graceful)
			item (ID_STOP_GRACEFUL_SHUTDOWN, tr ("&Cancel graceful shutdown"));
		else
			item (ID_GRACEFUL_SHUTDOWN, tr ("Shut down &gracefully"));
		item (ID_EXIT, tr ("E&xit now"));
		if (!complete) return;
		SetMenuDefaultItem (hPopup, ID_APP, FALSE);
		SendMessageW (hWnd, WM_INITMENUPOPUP, reinterpret_cast<WPARAM> (hPopup), 0);
		const auto cmd = TrackPopupMenu (hPopup, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
			position.x, position.y, 0, hWnd, nullptr);
		// The popup runs a nested loop. A drain can finish while the
		// user is choosing a command.
		if (cmd && g_Window.load () == hWnd) SendMessageW (hWnd, WM_COMMAND, static_cast<WPARAM> (cmd), 0);
	}

	/*
	 * Initialize every field Shell_NotifyIcon() reads. NIM_DELETE uses
	 * the same structure identity as NIM_ADD; an uninitialized cbSize or
	 * hWnd makes the call fail or target the wrong notification item.
	 */
	static void InitializeNotifyIconData (NOTIFYICONDATAW & nid, HWND hWnd)
	{
		memset (&nid, 0, sizeof (nid));
		nid.cbSize = sizeof (nid);
		nid.hWnd = hWnd;
		nid.uID = ID_TRAY_ICON;
	}

	static void AddTrayIcon (HWND hWnd, bool notify = false)
	{
		NOTIFYICONDATAW nid;
		InitializeNotifyIconData (nid, hWnd);
		nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
		nid.uCallbackMessage = WM_TRAYICON;
		nid.hIcon = LoadIconW (GetModuleHandleW (nullptr), MAKEINTRESOURCEW (MAINICON));
		CopyWindowText (nid.szTip, "OpenI2Pd");
		if (notify && CopyWindowText (nid.szInfo, tr ("OpenI2Pd is starting."))) nid.uFlags |= NIF_INFO;
		if (!Shell_NotifyIconW (NIM_ADD, &nid)) LogPrint (eLogWarning, "Win32App: Unable to add tray icon");
	}

	static void RemoveTrayIcon (HWND hWnd)
	{
		NOTIFYICONDATAW nid;
		InitializeNotifyIconData (nid, hWnd);
		if (!Shell_NotifyIconW (NIM_DELETE, &nid)) LogPrint (eLogWarning, "Win32App: Unable to remove tray icon");
	}

	// A diagnostic callback can outlive the window. Never rediscover
	// a shutdown or notification target by its public title.
	static HWND OwnedWindow () noexcept
	{
		const auto window = g_Window.load ();
		DWORD owner = 0;
		if (!window || !GetWindowThreadProcessId (window, &owner) || owner != GetCurrentProcessId ()) return nullptr;
		return window;
	}

	void NotifyRouterError () noexcept
	{
		if (const auto window = OwnedWindow ()) PostMessageW (window, WM_ROUTER_ERROR, 0, 0);
	}

	static void ShowRouterError (HWND window)
	{
		NOTIFYICONDATAW nid;
		InitializeNotifyIconData (nid, window);
		if (!CopyWindowText (nid.szInfoTitle, "OpenI2Pd")
			|| !CopyWindowText (nid.szInfo, tr ("OpenI2Pd encountered an error. Check the local log.")))
			return;
		nid.uFlags = NIF_INFO;
		nid.dwInfoFlags = NIIF_ERROR | NIIF_RESPECT_QUIET_TIME;
		Shell_NotifyIconW (NIM_MODIFY, &nid);
	}

	/*
	 * Window procedure for the hidden main window.
	 *
	 * All router interaction from outside this thread is expressed as a
	 * posted command (ID_EXIT, ID_GRACEFUL_SHUTDOWN, ...), never as a
	 * direct call into the daemon from another thread. WM_DESTROY
	 * retires the window for both normal close and startup rollback.
	 */
	static LRESULT HandleWindowMessage (HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		static UINT s_uTaskbarRestart;

		switch (uMsg)
		{
		case WM_CREATE:
		{
			s_uTaskbarRestart = RegisterWindowMessageW (L"TaskbarCreated");
			AddTrayIcon (hWnd, true);
			break;
		}
		case WM_ROUTER_ERROR:
		{
			if (g_Window.load () == hWnd) ShowRouterError (hWnd);
			return 0;
		}
		case WM_QUERYENDSESSION:
		{
			// Another application can still cancel the request. Allow the
			// session change and wait for the committed result instead of
			// tearing down a desktop that may keep running.
			return g_SessionEnd.AllowQuery () ? TRUE : FALSE;
		}
		case WM_ENDSESSION:
		{
			// The session owner does not wait for the desktop's graceful
			// timer. Request an immediate stop and close the owner on this
			// thread so RunWin32App() returns; i2pd.cpp then calls
			// Daemon.stop() once to drain and flush state.
			if (g_Window.load () == hWnd && g_SessionEnd.RequestClose (wParam != 0))
			{
				Daemon.RequestImmediateShutdown ();
				EndMenu ();
				DestroyWindow (hWnd);
			}
			return 0;
		}
		case WM_DESTROY:
		{
			g_Window.store (nullptr);
			g_GracefulShutdownEndtime.store (0);
			i2p::util::DaemonWin32::Instance ().isGraceful = false;
			KillTimer (hWnd, IDT_ROUTER_STATE_TIMER);
			KillTimer (hWnd, FRAME_UPDATE_TIMER);
			KillTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER);
			KillTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER);
			RemoveTrayIcon (hWnd);
			PostQuitMessage (0);
			return 0;
		}
		case WM_COMMAND:
		{
			if (g_Window.load () != hWnd || !Daemon.running.load (std::memory_order_acquire)) return 0;
			switch (LOWORD (wParam))
			{
			case ID_ABOUT:
			{
				ShowMessage (hWnd, I2PD_PRODUCT_DISPLAY_NAME " " I2PD_VERSION " (" CODENAME ")");
				return 0;
			}
			case ID_EXIT:
			{
				PostMessageW (hWnd, WM_CLOSE, 0, 0);
				return 0;
			}
			case ID_ACCEPT_TRANSIT:
			{
				if (i2p::util::DaemonWin32::Instance ().isGraceful) return 0;
				i2p::context.SetAcceptsTunnels (true);
				ShowMessage (hWnd, tr ("OpenI2Pd now accepts new transit tunnels."));
				return 0;
			}
			case ID_DECLINE_TRANSIT:
			{
				i2p::context.SetAcceptsTunnels (false);
				ShowMessage (hWnd, tr ("OpenI2Pd now declines new transit tunnels."));
				return 0;
			}
			case ID_GRACEFUL_SHUTDOWN:
			{
				if (i2p::util::DaemonWin32::Instance ().isGraceful) return 0;
				if (!SetTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER, GRACEFUL_SHUTDOWN_TIMEOUT_MS, nullptr)
					|| !SetTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER, 1000, nullptr))
				{
					KillTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER);
					KillTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER);
					ShowMessage (hWnd, tr ("Could not start graceful shutdown."), MB_ICONWARNING | MB_OK);
					return 0;
				}
				g_RestoreTransit = i2p::context.AcceptsTunnels ();
				i2p::context.SetAcceptsTunnels (false);
				g_GracefulShutdownEndtime.store (GetTickCount64 () + GRACEFUL_SHUTDOWN_TIMEOUT_MS);
				i2p::util::DaemonWin32::Instance ().isGraceful = true;
				return 0;
			}
			case ID_STOP_GRACEFUL_SHUTDOWN:
			{
				if (!i2p::util::DaemonWin32::Instance ().isGraceful) return 0;
				i2p::context.SetAcceptsTunnels (g_RestoreTransit);
				KillTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER);
				KillTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER);
				g_GracefulShutdownEndtime.store (0);
				i2p::util::DaemonWin32::Instance ().isGraceful = false;
				return 0;
			}
			case ID_RELOAD:
			{
				bool reloaded = false;
				try
				{
					reloaded = i2p::client::context.ReloadConfig ();
				}
				catch (...)
				{
					// A partial reload can leave changes in effect.
					// Do not display exception text or configuration.
				}
				if (reloaded)
					ShowMessage (hWnd, tr ("Tunnel settings reloaded."));
				else
					ShowMessage (hWnd, tr ("Reload failed. Some settings may have changed."), MB_ICONWARNING | MB_OK);
				return 0;
			}
			case ID_APP:
			{
				ShowWindow (hWnd, SW_SHOW);
				SetTimer (hWnd, FRAME_UPDATE_TIMER, 3000, NULL);
				return 0;
			}
			case ID_DATADIR:
			{
				// Keep the filesystem's native path convention. Suppress
				// shell error dialogs that could disclose a private path.
				const auto & path = i2p::fs::GetDataDir ();
				SHELLEXECUTEINFOA action { };
				action.cbSize = sizeof (action);
				action.fMask = SEE_MASK_FLAG_NO_UI;
				action.hwnd = hWnd;
				action.lpVerb = "explore";
				action.lpFile = path.c_str ();
				action.nShow = SW_SHOWNORMAL;
				if (path.empty () || !ShellExecuteExA (&action))
					ShowMessage (hWnd, tr ("Could not open the data folder."), MB_ICONWARNING | MB_OK);
				return 0;
			}
			}
			break;
		}
		case WM_SYSCOMMAND:
		{
			switch (wParam & 0xFFF0U)
			{
			case SC_MINIMIZE:
			{
				ShowWindow (hWnd, SW_HIDE);
				KillTimer (hWnd, FRAME_UPDATE_TIMER);
				return 0;
			}
			case SC_CLOSE:
			{
				std::string close;
				i2p::config::GetOption ("close", close);
				if (close == "ask")
					switch (ShowMessage (hWnd,
						tr ("Minimize to the notification area and keep OpenI2Pd running?\n\n"
							"Choosing No stops the router."),
						MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON1))
					{
					case IDYES: close = "minimize"; break;
					case IDNO: close = "exit"; break;
					default: return 0;
					}
				if (close == "minimize")
				{
					ShowWindow (hWnd, SW_HIDE);
					KillTimer (hWnd, FRAME_UPDATE_TIMER);
					return 0;
				}
				if (close != "exit")
				{
					ShowMessage (hWnd, tr ("Invalid 'close' setting. Use 'ask', 'minimize' or 'exit'."),
						MB_OK | MB_ICONWARNING);
					return 0;
				}
			}
			}
			break;
		}
		case WM_TRAYICON:
		{
			if (wParam != ID_TRAY_ICON || g_Window.load () != hWnd) break;
			switch (lParam)
			{
			case WM_LBUTTONUP:
			case WM_RBUTTONUP:
			{
				SetForegroundWindow (hWnd);
				ShowPopupMenu (hWnd);
				if (g_Window.load () == hWnd) PostMessageW (hWnd, WM_APP + 1, 0, 0);
				break;
			}
			}
			break;
		}
		case WM_TIMER:
		{
			if (g_Window.load () != hWnd) return 0;
			// Menus and owned dialogs can suspend RunWin32App. Stop the
			// active menu and destroy the owner on this same thread.
			if (!Daemon.running.load (std::memory_order_acquire))
			{
				EndMenu ();
				DestroyWindow (hWnd);
				return 0;
			}
			switch (wParam)
			{
			case IDT_ROUTER_STATE_TIMER: return 0;
			case IDT_GRACEFUL_SHUTDOWN_TIMER:
			case IDT_GRACEFUL_TUNNELCHECK_TIMER:
			{
				// KillTimer leaves queued ticks in place. Check the
				// current drain before acting, including after a restart.
				const auto end = g_GracefulShutdownEndtime.load ();
				if (end && (GetTickCount64 () >= end || i2p::tunnel::tunnels.CountTransitTunnels () == 0))
				{
					EndMenu ();
					DestroyWindow (hWnd);
				}
				return 0;
			}
			case FRAME_UPDATE_TIMER:
			{
				InvalidateRect (hWnd, NULL, TRUE);
				return 0;
			}
			}
			break;
		}
		case WM_PAINT:
		{
			// Finish the snapshot before acquiring paint resources.
			wchar_t text[2048] { };
			try
			{
				std::stringstream status;
				i2p::util::PrintMainWindowText (status);
				if (status) CopyWindowText (text, status.str (), WindowTextLayout::Multiline);
			}
			catch (...)
			{
				// Do not unwind a Windows callback or expose exceptions.
			}
			if (!text[0]) CopyWindowText (text, tr ("Router status unavailable."));

			PAINTSTRUCT ps { };
			auto hDC = BeginPaint (hWnd, &ps);
			if (!hDC) return 0;
			RECT area { };
			GetClientRect (hWnd, &area);
			InflateRect (&area, -16, -12);
			NONCLIENTMETRICSW metrics { };
			metrics.cbSize = sizeof (metrics);
			const auto font = SystemParametersInfoW (SPI_GETNONCLIENTMETRICS, metrics.cbSize, &metrics, 0)
				? CreateFontIndirectW (&metrics.lfMessageFont)
				: nullptr;
			const auto previous = font ? SelectObject (hDC, font) : nullptr;
			SetTextColor (hDC, GetSysColor (COLOR_WINDOWTEXT));
			SetBkColor (hDC, GetSysColor (COLOR_WINDOW));
			DrawTextW (hDC, text, -1, &area, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
			if (previous) SelectObject (hDC, previous);
			if (font) DeleteObject (font);
			EndPaint (hWnd, &ps);
			return 0;
		}
		default:
		{
			if (s_uTaskbarRestart && uMsg == s_uTaskbarRestart) AddTrayIcon (hWnd, false);
			break;
		}
		}
		return DefWindowProcW (hWnd, uMsg, wParam, lParam);
	}

	static LRESULT CALLBACK WndProc (HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) noexcept
	{
		try
		{
			return HandleWindowMessage (hWnd, uMsg, wParam, lParam);
		}
		catch (...)
		{
			// Never unwind through user32 or present a diagnostic operand.
			if (uMsg == WM_CREATE) return -1;
			Daemon.RequestHealthShutdown ();
			return 0;
		}
	}

	bool StartWin32App ()
	{
		if (FindWindowW (I2PD_WIN32_CLASSNAME, WindowTitle))
		{
			ShowMessage (nullptr, tr ("OpenI2Pd is already running."), MB_ICONWARNING | MB_OK);
			return false;
		}
		auto hInst = GetModuleHandleW (nullptr);
		WNDCLASSEXW wclx { };
		wclx.cbSize = sizeof (wclx);
		wclx.style = CS_HREDRAW | CS_VREDRAW;
		wclx.lpfnWndProc = WndProc;
		wclx.hInstance = hInst;
		wclx.hIcon = LoadIconW (hInst, MAKEINTRESOURCEW (MAINICON));
		wclx.hCursor = LoadCursor (nullptr, IDC_ARROW);
		wclx.hbrBackground = GetSysColorBrush (COLOR_WINDOW);
		wclx.lpszClassName = I2PD_WIN32_CLASSNAME;
		const auto registered = RegisterClassExW (&wclx);
		const auto window = registered
			? CreateWindowW (I2PD_WIN32_CLASSNAME, WindowTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
				560, 360, nullptr, nullptr, hInst, nullptr)
			: nullptr;
		if (!window)
		{
			if (registered) UnregisterClassW (I2PD_WIN32_CLASSNAME, hInst);
			ShowMessage (nullptr, tr ("Could not create the OpenI2Pd window."), MB_ICONERROR | MB_OK | MB_TOPMOST);
			return false;
		}
		g_Window.store (window);
		SubscribeToEvents ();
		// STA activation may have processed a close before returning.
		return g_Window.load () == window;
	}

	int RunWin32App ()
	{
		const auto window = OwnedWindow ();
		// Keep checking for an IPC or health stop even while a modal UI
		// owns the thread and the status window is hidden.
		if (!window || !SetTimer (window, IDT_ROUTER_STATE_TIMER, 250, nullptr)) return -1;
		MSG msg { };
		while (Daemon.running.load (std::memory_order_acquire) && g_Window.load () == window)
		{
			// IPC, the health monitor and I2PControl can stop the router
			// without sending a window message. Recheck even on an idle
			// desktop or during a continuous stream of input.
			const auto result = MsgWaitForMultipleObjectsEx (0, nullptr, 250, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
			if (result == WAIT_FAILED) return -1;
			if (result == WAIT_TIMEOUT || !PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE)) continue;
			if (msg.message == WM_QUIT) return static_cast<int> (msg.wParam);
			TranslateMessage (&msg);
			DispatchMessageW (&msg);
		}
		return 0;
	}

	void StopWin32App ()
	{
		if (const auto window = OwnedWindow ())
		{
			if (GetWindowThreadProcessId (window, nullptr) != GetCurrentThreadId ())
			{
				PostMessageW (window, WM_CLOSE, 0, 0);
				return;
			}
			// A failed start has no message pump to dispatch WM_CLOSE.
			DestroyWindow (window);
		}
		i2p::log::SetThrowFunction ({ });
		// COM calls can pump messages. A nested WM_DESTROY during
		// SubscribeToEvents must never reenter its subscription mutex.
		UnSubscribeFromEvents ();
		UnregisterClassW (I2PD_WIN32_CLASSNAME, GetModuleHandleW (nullptr));
	}

	bool GracefulShutdown ()
	{
		const auto window = OwnedWindow ();
		return window && PostMessageW (window, WM_COMMAND, MAKEWPARAM (ID_GRACEFUL_SHUTDOWN, 0), 0);
	}

	bool StopGracefulShutdown ()
	{
		const auto window = OwnedWindow ();
		return window && PostMessageW (window, WM_COMMAND, MAKEWPARAM (ID_STOP_GRACEFUL_SHUTDOWN, 0), 0);
	}

	int GetGracefulShutdownRemainingTime ()
	{
		const auto end = g_GracefulShutdownEndtime.load ();
		const auto now = GetTickCount64 ();
		if (now >= end) return 0;
		// Keep the full deadline to distinguish an unarmed timer from
		// one that expires exactly when the low DWORD wraps to zero.
		const auto remainsMs = GetGracefulShutdownRemainingMilliseconds (
			static_cast<DWORD> (end), static_cast<DWORD> (now));
		return static_cast<int> (remainsMs / 1000U);
	}
}
}
