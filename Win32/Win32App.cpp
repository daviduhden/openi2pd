/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32App.
 *
 * Implements the Win32 desktop shell: a hidden main window with tray
 * icon and popup menu, About, exit, reload, transit and datadir
 * actions, and a periodically repainted status window. Timers drive
 * frame updates and graceful shutdown, which stops accepting tunnels
 * and exits when transit tunnels drain or ten minutes elapse; COM
 * network-state monitoring starts only outside service mode.
 *
 */

#include <stdio.h>
#include <string.h>
#include <sstream>
#include <string>
#include <windows.h>
#include <shellapi.h>
#include "ClientContext.h"
#include "Config.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "Transports.h"
#include "Tunnel.h"
#include "version.h"
#include "resource.h"
#include "Daemon.h"
#include "Win32App.h"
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

#define IDT_GRACEFUL_SHUTDOWN_TIMER 2100
#define FRAME_UPDATE_TIMER 2101
#define IDT_GRACEFUL_TUNNELCHECK_TIMER 2102

namespace i2p
{
namespace win32
{
	static DWORD g_GracefulShutdownEndtime = 0;
	bool g_isWinService;

	// InsertMenu appends the new item when uPosition is (UINT)-1.
	static constexpr UINT MENU_APPEND_POSITION = static_cast<UINT> (-1);

	// Copy the fixed notification texts with an explicit bound. This
	// avoids the deprecated strcpy without depending on the optional MSVC
	// _s extensions in the MinGW build.
	static void CopyFixedString (char * dest, size_t size, const char * src)
	{
		if (!size) return;
		size_t len = strlen (src);
		if (len >= size) len = size - 1;
		memcpy (dest, src, len);
		dest[len] = '\0';
	}

	static void ShowPopupMenu (HWND hWnd, POINT * curpos, int /*wDefaultItem*/)
	{
		HMENU hPopup = CreatePopupMenu ();
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_DATADIR, "Open &datadir");
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_APP, "&Show app");
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_ABOUT, "&About...");
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_SEPARATOR, 0, NULL);
		if (!i2p::context.AcceptsTunnels ())
			InsertMenu (hPopup, MENU_APPEND_POSITION,
				i2p::util::DaemonWin32::Instance ().isGraceful ? MF_BYPOSITION | MF_STRING | MF_GRAYED
															   : MF_BYPOSITION | MF_STRING,
				ID_ACCEPT_TRANSIT, "Accept &transit");
		else
			InsertMenu (
				hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_DECLINE_TRANSIT, "Decline &transit");
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_RELOAD, "&Reload tunnels config");
		if (!i2p::util::DaemonWin32::Instance ().isGraceful)
			InsertMenu (
				hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_GRACEFUL_SHUTDOWN, "&Graceful shutdown");
		else
			InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_STOP_GRACEFUL_SHUTDOWN,
				"Stop &graceful shutdown");
		InsertMenu (hPopup, MENU_APPEND_POSITION, MF_BYPOSITION | MF_STRING, ID_EXIT, "E&xit");
		SetMenuDefaultItem (hPopup, ID_APP, FALSE);
		SendMessage (hWnd, WM_INITMENUPOPUP, (WPARAM)hPopup, 0);

		POINT p;
		if (!curpos)
		{
			GetCursorPos (&p);
			curpos = &p;
		}

		UINT cmd = static_cast<UINT> (TrackPopupMenu (hPopup,
			TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, curpos->x, curpos->y, 0, hWnd, NULL));
		SendMessage (hWnd, WM_COMMAND, cmd, 0);

		DestroyMenu (hPopup);
	}

	/*
	 * Initialize every field Shell_NotifyIcon() reads. NIM_DELETE uses
	 * the same structure identity as NIM_ADD; an uninitialized cbSize or
	 * hWnd makes the call fail or target the wrong notification item.
	 */
	static void InitializeNotifyIconData (NOTIFYICONDATA & nid, HWND hWnd)
	{
		memset (&nid, 0, sizeof (nid));
		nid.cbSize = sizeof (nid);
		nid.hWnd = hWnd;
		nid.uID = ID_TRAY_ICON;
	}

	static void AddTrayIcon (HWND hWnd, bool notify = false)
	{
		NOTIFYICONDATA nid;
		InitializeNotifyIconData (nid, hWnd);
		nid.uFlags = notify ? NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_INFO : NIF_ICON | NIF_MESSAGE | NIF_TIP;
		nid.uCallbackMessage = WM_TRAYICON;
		nid.hIcon = LoadIcon (GetModuleHandle (NULL), MAKEINTRESOURCE (MAINICON));
		CopyFixedString (nid.szTip, sizeof (nid.szTip), "openi2pd");
		if (notify) CopyFixedString (nid.szInfo, sizeof (nid.szInfo), "openi2pd is starting");
		if (!Shell_NotifyIcon (NIM_ADD, &nid))
			LogPrint (eLogWarning, "Win32App: Unable to add tray icon");
	}

	static void RemoveTrayIcon (HWND hWnd)
	{
		NOTIFYICONDATA nid;
		InitializeNotifyIconData (nid, hWnd);
		if (!Shell_NotifyIcon (NIM_DELETE, &nid))
			LogPrint (eLogWarning, "Win32App: Unable to remove tray icon");
	}

	/*
	 * Window procedure for the hidden main window.
	 *
	 * All router interaction from outside this thread is expressed as a
	 * posted command (ID_EXIT, ID_GRACEFUL_SHUTDOWN, ...), never as a
	 * direct call into the daemon from another thread. WM_CLOSE removes
	 * the tray icon, releases the COM network-state subscription on
	 * this thread, kills every timer and posts the quit message, so the
	 * message loop - not the window procedure - decides when run()
	 * returns.
	 */
	static LRESULT CALLBACK WndProc (HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		static UINT s_uTaskbarRestart;

		switch (uMsg)
		{
		case WM_CREATE:
		{
			s_uTaskbarRestart = RegisterWindowMessage (TEXT ("TaskbarCreated"));
			AddTrayIcon (hWnd, true);
			break;
		}
		case WM_CLOSE:
		{
			RemoveTrayIcon (hWnd);
			if (!g_isWinService) UnSubscribeFromEvents ();
			KillTimer (hWnd, FRAME_UPDATE_TIMER);
			KillTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER);
			KillTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER);
			PostQuitMessage (0);
			break;
		}
		case WM_COMMAND:
		{
			switch (LOWORD (wParam))
			{
			case ID_ABOUT:
			{
				std::stringstream text;
				text << "Version: " << I2PD_VERSION << " " << CODENAME;
				MessageBox (hWnd, TEXT (text.str ().c_str ()), TEXT ("openi2pd"), MB_ICONINFORMATION | MB_OK);
				return 0;
			}
			case ID_EXIT:
			{
				PostMessage (hWnd, WM_CLOSE, 0, 0);
				return 0;
			}
			case ID_ACCEPT_TRANSIT:
			{
				i2p::context.SetAcceptsTunnels (true);
				std::stringstream text;
				text << "openi2pd now accept transit tunnels";
				MessageBox (hWnd, TEXT (text.str ().c_str ()), TEXT ("openi2pd"), MB_ICONINFORMATION | MB_OK);
				return 0;
			}
			case ID_DECLINE_TRANSIT:
			{
				i2p::context.SetAcceptsTunnels (false);
				std::stringstream text;
				text << "openi2pd now decline new transit tunnels";
				MessageBox (hWnd, TEXT (text.str ().c_str ()), TEXT ("openi2pd"), MB_ICONINFORMATION | MB_OK);
				return 0;
			}
			case ID_GRACEFUL_SHUTDOWN:
			{
				i2p::context.SetAcceptsTunnels (false);
				SetTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER, GRACEFUL_SHUTDOWN_TIMEOUT_MS, nullptr);
				SetTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER, 1000, nullptr); // check tunnels every second
				g_GracefulShutdownEndtime = GetTickCount () + GRACEFUL_SHUTDOWN_TIMEOUT_MS;
				i2p::util::DaemonWin32::Instance ().isGraceful = true;
				return 0;
			}
			case ID_STOP_GRACEFUL_SHUTDOWN:
			{
				i2p::context.SetAcceptsTunnels (true);
				KillTimer (hWnd, IDT_GRACEFUL_SHUTDOWN_TIMER);
				KillTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER);
				g_GracefulShutdownEndtime = 0;
				i2p::util::DaemonWin32::Instance ().isGraceful = false;
				return 0;
			}
			case ID_RELOAD:
			{
				i2p::client::context.ReloadConfig ();
				std::stringstream text;
				text << "openi2pd reloading configs...";
				MessageBox (hWnd, TEXT (text.str ().c_str ()), TEXT ("openi2pd"), MB_ICONINFORMATION | MB_OK);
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
				std::string datadir (i2p::fs::GetDataDir ());
				ShellExecute (NULL, "explore", datadir.c_str (), NULL, NULL, SW_SHOWNORMAL);
				return 0;
			}
			}
			break;
		}
		case WM_SYSCOMMAND:
		{
			switch (wParam)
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
				if (0 == close.compare ("ask"))
					switch (::MessageBox (hWnd,
						"Would you like to minimize instead of exiting?"
						" You can add 'close' configuration option. Valid values are: ask, minimize, exit.",
						"Minimize instead of exiting?", MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON1))
					{
					case IDYES: close = "minimize"; break;
					case IDNO: close = "exit"; break;
					default: return 0;
					}
				if (0 == close.compare ("minimize"))
				{
					ShowWindow (hWnd, SW_HIDE);
					KillTimer (hWnd, FRAME_UPDATE_TIMER);
					return 0;
				}
				if (0 != close.compare ("exit"))
				{
					::MessageBox (hWnd, close.c_str (), "Unknown close action in config", MB_OK | MB_ICONWARNING);
					return 0;
				}
			}
			}
			[[fallthrough]];
		}
		case WM_TRAYICON:
		{
			if (wParam != ID_TRAY_ICON) break;
			switch (lParam)
			{
			case WM_LBUTTONUP:
			case WM_RBUTTONUP:
			{
				SetForegroundWindow (hWnd);
				ShowPopupMenu (hWnd, NULL, -1);
				PostMessage (hWnd, WM_APP + 1, 0, 0);
				break;
			}
			}
			break;
		}
		case WM_TIMER:
		{
			switch (wParam)
			{
			case IDT_GRACEFUL_SHUTDOWN_TIMER:
			{
				g_GracefulShutdownEndtime = 0;
				PostMessage (hWnd, WM_CLOSE, 0, 0); // exit
				return 0;
			}
			case IDT_GRACEFUL_TUNNELCHECK_TIMER:
			{
				if (i2p::tunnel::tunnels.CountTransitTunnels () == 0)
					PostMessage (hWnd, WM_CLOSE, 0, 0);
				else
					SetTimer (hWnd, IDT_GRACEFUL_TUNNELCHECK_TIMER, 1000, nullptr);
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
			HDC hDC;
			PAINTSTRUCT ps;
			RECT rp;
			HFONT hFont;
			std::stringstream s;
			i2p::util::PrintMainWindowText (s);
			hDC = BeginPaint (hWnd, &ps);
			GetClientRect (hWnd, &rp);
			SetTextColor (hDC, 0x00D43B69);
			hFont = CreateFont (18, 0, 0, 0, 0, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, TEXT ("Times New Roman"));
			SelectObject (hDC, hFont);
			DrawText (
				hDC, TEXT (s.str ().c_str ()), static_cast<int> (s.str ().length ()), &rp, DT_CENTER | DT_VCENTER);
			DeleteObject (hFont);
			EndPaint (hWnd, &ps);
			break;
		}
		default:
		{
			if (uMsg == s_uTaskbarRestart) AddTrayIcon (hWnd, false);
			break;
		}
		}
		return DefWindowProc (hWnd, uMsg, wParam, lParam);
	}

	bool StartWin32App (bool isWinService)
	{
		g_isWinService = isWinService;
		if (FindWindow (I2PD_WIN32_CLASSNAME, TEXT ("openi2pd")))
		{
			MessageBox (NULL, TEXT ("openi2pd is running already"), TEXT ("Warning"), MB_OK);
			return false;
		}
		// register main window
		auto hInst = GetModuleHandle (NULL);
		WNDCLASSEX wclx;
		memset (&wclx, 0, sizeof (wclx));
		wclx.cbSize = sizeof (wclx);
		wclx.style = 0;
		wclx.lpfnWndProc = WndProc;
		//wclx.cbClsExtra = 0;
		//wclx.cbWndExtra = 0;
		wclx.hInstance = hInst;
		wclx.hIcon = LoadIcon (hInst, MAKEINTRESOURCE (MAINICON));
		wclx.hCursor = LoadCursor (NULL, IDC_ARROW);
		//wclx.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
		wclx.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
		wclx.lpszMenuName = NULL;
		wclx.lpszClassName = I2PD_WIN32_CLASSNAME;
		RegisterClassEx (&wclx);
		// create new window
		if (!CreateWindow (I2PD_WIN32_CLASSNAME, TEXT ("openi2pd"),
				WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 100, 100, 350, 210, NULL, NULL, hInst, NULL))
		{
			MessageBox (NULL, "Failed to create main window", TEXT ("Warning!"), MB_ICONERROR | MB_OK | MB_TOPMOST);
			return false;
		}
		// COM requires message loop to work, which is not implemented in
		// service mode
		if (!g_isWinService) SubscribeToEvents ();
		return true;
	}

	int RunWin32App ()
	{
		MSG msg;
		while (GetMessage (&msg, NULL, 0, 0))
		{
			TranslateMessage (&msg);
			DispatchMessage (&msg);
		}
		return static_cast<int> (msg.wParam);
	}

	void StopWin32App ()
	{
		HWND hWnd = FindWindow (I2PD_WIN32_CLASSNAME, TEXT ("openi2pd"));
		if (hWnd)
			PostMessage (hWnd, WM_COMMAND, MAKEWPARAM (ID_EXIT, 0), 0);
		else if (!g_isWinService)
			UnSubscribeFromEvents ();
		UnregisterClass (I2PD_WIN32_CLASSNAME, GetModuleHandle (NULL));
	}

	bool GracefulShutdown ()
	{
		HWND hWnd = FindWindow (I2PD_WIN32_CLASSNAME, TEXT ("openi2pd"));
		if (hWnd) PostMessage (hWnd, WM_COMMAND, MAKEWPARAM (ID_GRACEFUL_SHUTDOWN, 0), 0);
		return hWnd;
	}

	bool StopGracefulShutdown ()
	{
		HWND hWnd = FindWindow (I2PD_WIN32_CLASSNAME, TEXT ("openi2pd"));
		if (hWnd) PostMessage (hWnd, WM_COMMAND, MAKEWPARAM (ID_STOP_GRACEFUL_SHUTDOWN, 0), 0);
		return hWnd;
	}

	int GetGracefulShutdownRemainingTime ()
	{
		if (!g_GracefulShutdownEndtime) return 0;
		// Unsigned subtraction is wrap-safe for a deadline less than half
		// the DWORD range away; values above the original budget are expired.
		const auto remainsMs = GetGracefulShutdownRemainingMilliseconds (g_GracefulShutdownEndtime, GetTickCount ());
		return static_cast<int> (remainsMs / 1000U);
	}
}
}
