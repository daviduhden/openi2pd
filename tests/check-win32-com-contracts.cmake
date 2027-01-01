# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Win32 COM and tray lifetime source contract.
#
# Checks the Windows COM apartment balance, connectivity mapping, COM
# pointer cleanup, tray notification initialization, Unicode labels and
# message loop cleanup that the GUI runtime lane cannot prove on non-Windows
# hosts. The script only reads checked-in source text; it never
# configures, compiles, links, runs a binary or touches a live desktop.

cmake_policy(SET CMP0012 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(check_win32_com_contracts netstate_cpp netstate_h app_cpp daemon_cpp out_valid out_reason)
  set(failures)

  if(NOT netstate_cpp MATCHES
      "HRESULT Result = CoInitialize \\(NULL\\);[ \t\r\n]+if \\(FAILED \\(Result\\)\\)")
    list(APPEND failures "Win32NetState.cpp does not check the CoInitialize result")
  endif()

  string(FIND "${netstate_cpp}" "void UnSubscribeFromEvents ()" unsubscribe_pos)
  if(unsubscribe_pos EQUAL -1)
    list(APPEND failures "Win32NetState.cpp is missing UnSubscribeFromEvents")
  else()
    string(SUBSTRING "${netstate_cpp}" ${unsubscribe_pos} -1 unsubscribe_body)
    if(NOT unsubscribe_body MATCHES
        "if \\(g_ComInitialized\\)[ \t\r\n]*\\{[^}]*CoUninitialize \\(\\)[^}]*g_ComInitialized = false;")
      list(APPEND failures "UnSubscribeFromEvents must balance only its own CoInitialize")
    endif()
  endif()

  string(REGEX MATCHALL "CoUninitialize \\(\\)" uninit_calls "${netstate_cpp}")
  list(LENGTH uninit_calls uninit_count)
  string(REGEX MATCHALL
    "if \\(g_ComInitialized\\)[ \t\r\n]*\\{[^}]*CoUninitialize \\(\\)"
    guarded_uninit_calls "${netstate_cpp}")
  list(LENGTH guarded_uninit_calls guarded_uninit_count)
  if(uninit_count EQUAL 0 OR NOT guarded_uninit_count EQUAL uninit_count)
    list(APPEND failures "Win32NetState.cpp has an unbalanced or unguarded CoUninitialize")
  endif()

  if(NOT netstate_cpp MATCHES
      "const bool online = IsInternetConnectedFlag \\(IsConnect\\);")
    list(APPEND failures "initial connectivity must use IsInternetConnectedFlag")
  endif()
  string(FIND "${netstate_cpp}"
    "i2p::transport::transports.SetOnline (online);" online_call)
  if(online_call EQUAL -1)
    list(APPEND failures "initial connectivity must not hard-code transports online")
  endif()
  string(FIND "${netstate_cpp}" "pConnectPoint->Advise (" advise)
  string(FIND "${netstate_cpp}" "pNetEvent->SetActive (true);" activate)
  string(FIND "${netstate_cpp}" "else if (!pNetEvent->ReceivedUpdate ())" snapshot)
  string(FIND "${netstate_cpp}" "if (pNetEvent) pNetEvent->SetActive (false);" retire)
  string(FIND "${netstate_cpp}" "pConnectPoint->Unadvise (Cookie)" unadvise)
  if(advise LESS 0 OR activate LESS_EQUAL advise OR snapshot LESS_EQUAL activate
      OR online_call LESS_EQUAL snapshot OR retire LESS 0 OR unadvise LESS_EQUAL retire)
    list(APPEND failures "Activate before the initial query and retire before unadvising")
  endif()

  foreach(required IN ITEMS
      "if (Cookie != 0)"
      "pConnectPoint->Unadvise (Cookie)"
      "std::exchange (pConnectPoint, nullptr)"
      "std::exchange (pNetEvent, nullptr)"
      "std::exchange (pCPContainer, nullptr)"
      "std::exchange (pNetworkListManager, nullptr)"
      "std::exchange (pUnknown, nullptr)"
      "Cookie = 0;"
      "GetCurrentThreadId () != g_ComThreadId"
      "!g_ComInitialized && !g_Subscribed")
    string(FIND "${netstate_cpp}" "${required}" position)
    if(position EQUAL -1)
      list(APPEND failures "Win32NetState.cpp is missing reuse guard: ${required}")
    endif()
  endforeach()

  foreach(required IN ITEMS
      "if (!ppvObject) return E_POINTER;"
      "*ppvObject = nullptr;"
      "ConnectivityChanged (NLM_CONNECTIVITY newConnectivity) noexcept override"
      "if (!m_Active) return S_OK;"
      "const bool online = IsNetworkConnectivityOnline (newConnectivity);"
      "i2p::transport::transports.SetOnline (online);"
      "m_ReceivedUpdate = true;"
      "return E_FAIL;"
      "inline bool IsNetworkConnectivityOnline (NLM_CONNECTIVITY connectivity) noexcept"
      "inline bool IsInternetConnectedFlag (VARIANT_BOOL isConnected) noexcept")
    string(FIND "${netstate_h}" "${required}" position)
    if(position EQUAL -1)
      list(APPEND failures "Win32NetState.h is missing COM contract: ${required}")
    endif()
  endforeach()

  foreach(required IN ITEMS
      "memset (&nid, 0, sizeof (nid));"
      "nid.cbSize = sizeof (nid);"
      "nid.hWnd = hWnd;"
      "nid.uID = ID_TRAY_ICON;"
      "Shell_NotifyIconW (NIM_ADD, &nid)"
      "Shell_NotifyIconW (NIM_DELETE, &nid)"
      "static constexpr wchar_t WindowTitle[] = L\"OpenI2Pd\";"
      "FindWindowW (I2PD_WIN32_CLASSNAME, WindowTitle)"
      "CreateWindowW (I2PD_WIN32_CLASSNAME, WindowTitle,"
      "g_Window.store (window);"
      "return g_Window.load () == window;"
      "if (!window || !SetTimer (window, IDT_ROUTER_STATE_TIMER, 250, nullptr)) return -1;"
      "while (Daemon.running.load (std::memory_order_acquire) && g_Window.load () == window)"
      "if (result == WAIT_FAILED) return -1;"
      "if (g_Window.load () != hWnd || !Daemon.running.load (std::memory_order_acquire)) return 0;"
      "return window && g_Window.load () != window ? 0 : result;"
      "Daemon.RequestHealthShutdown ();"
      "const auto window = g_Window.load ();"
      "owner != GetCurrentProcessId ()"
      "if (const auto window = OwnedWindow ()) PostMessageW (window, WM_ROUTER_ERROR, 0, 0);"
      "CopyWindowText (nid.szInfo, tr (\"OpenI2Pd encountered an error. Check the local log.\"))"
      "Shell_NotifyIconW (NIM_MODIFY, &nid)"
      "i2p::log::SetThrowFunction ({ });"
      "DestroyWindow (window);"
      "action.fMask = SEE_MASK_FLAG_NO_UI;"
      "ShellExecuteExA (&action)"
      "g_RestoreTransit = i2p::context.AcceptsTunnels ();"
      "i2p::context.SetAcceptsTunnels (g_RestoreTransit);"
      "if (end && (GetTickCount64 () >= end ||"
      "if (cmd && g_Window.load () == hWnd) SendMessageW (hWnd, WM_COMMAND,"
      "CopyWindowText (text, label)"
      "AppendMenuW (hPopup,"
      "MessageBoxW (window, text, WindowTitle, flags)"
      "DrawTextW (hDC, text,"
      "reloaded = i2p::client::context.ReloadConfig ();"
      "if (reloaded)")
    string(FIND "${app_cpp}" "${required}" position)
    if(position EQUAL -1)
      list(APPEND failures "Win32App.cpp missing desktop contract: ${required}")
    endif()
  endforeach()
  string(REGEX MATCHALL "FindWindow[A-Za-z]*[ \t]*\\(" probes "${app_cpp}")
  list(LENGTH probes probe_count)
  if(NOT probe_count EQUAL 1)
    list(APPEND failures "Only the desktop single-instance check may search for a window")
  endif()
  if(app_cpp MATCHES "close\\.(c_str|data)[ \t]*\\("
      OR app_cpp MATCHES "ShowMessage[ \t]*\\([ \t]*hWnd,[ \t]*close[ \t]*[,)]")
    list(APPEND failures "A rejected close setting is private configuration")
  endif()
  # Registration belongs to the desktop start path, after parsing
  # and service dispatch. Do not retain or present diagnostic bytes.
  string(REGEX MATCHALL "SetThrowFunction[ \t]*\\(" callbacks "${daemon_cpp}")
  list(LENGTH callbacks callback_count)
  string(CONCAT desktop_callback
    "#ifdef WIN32_APP[^#]*if \\(!isDaemon && !i2p::win32::StartWin32App \\(\\)\\) return false;[^#]*"
    "if \\(!isDaemon\\)[ \t\r\n]+i2p::log::SetThrowFunction "
    "\\(\\[\\] \\(const std::string &\\)[ \t\r\n]*\\{[ \t\r\n]*"
    "i2p::win32::NotifyRouterError \\(\\);[ \t\r\n]*\\}")
  if(NOT callback_count EQUAL 1 OR daemon_cpp MATCHES "MessageBox"
      OR NOT daemon_cpp MATCHES "${desktop_callback}")
    list(APPEND failures "Windows error notification must use a fixed desktop-only translation")
  endif()
  if(daemon_cpp MATCHES "SetConsole(Output)?CP[ \t]*\\(")
    list(APPEND failures "The router must preserve inherited console code pages")
  endif()
  string(REGEX MATCHALL "if \\(!isDaemon\\) i2p::win32::StopWin32App \\(\\)" stops "${daemon_cpp}")
  list(LENGTH stops stop_count)
  if(NOT stop_count EQUAL 1 OR NOT daemon_cpp MATCHES "rollback\\.dismiss \\(\\);"
      OR NOT daemon_cpp MATCHES "if \\(!isDaemon\\) RollbackStartup \\(\\);"
      OR NOT daemon_cpp MATCHES "return m_Shutdown\\.Stop \\("
      OR NOT daemon_cpp MATCHES "m_MessageLoopFailed = i2p::win32::RunWin32App \\(\\) != 0;")
    list(APPEND failures "Desktop rollback and loop failure must reach ordered teardown once")
  endif()
  string(REGEX MATCHALL "InitializeNotifyIconData \\(nid, hWnd\\)"
    tray_init_calls "${app_cpp}")
  list(LENGTH tray_init_calls tray_init_count)
  if(tray_init_count LESS 2)
    list(APPEND failures "AddTrayIcon and RemoveTrayIcon must share InitializeNotifyIconData")
  endif()
  if(NOT app_cpp MATCHES
      "case WM_DESTROY:[ \t\r\n]*\\{[^}]*g_Window.store \\(nullptr\\);[^}]*KillTimer \\(hWnd, IDT_ROUTER_STATE_TIMER\\);"
      OR NOT app_cpp MATCHES
      "case WM_TIMER:[^}]*if \\(!Daemon.running.load \\(std::memory_order_acquire\\)\\)[^}]*EndMenu \\(\\);[^}]*DestroyWindow \\(hWnd\\);")
    list(APPEND failures "Menu and dialog loops must observe host shutdown and retire their timer")
  endif()
  string(FIND "${app_cpp}" "void StopWin32App ()" stop_app)
  string(FIND "${app_cpp}" "DestroyWindow (window);" destroy)
  string(FIND "${app_cpp}" "UnSubscribeFromEvents ();" unsubscribe)
  if(stop_app LESS 0 OR destroy LESS_EQUAL stop_app OR unsubscribe LESS_EQUAL destroy)
    list(APPEND failures "Release COM after the window, outside reentrant WM_DESTROY")
  endif()

  list(LENGTH failures failure_count)
  if(failure_count GREATER 0)
    list(GET failures 0 reason)
    set(${out_valid} FALSE PARENT_SCOPE)
    set(${out_reason} "${reason}" PARENT_SCOPE)
  else()
    set(${out_valid} TRUE PARENT_SCOPE)
    set(${out_reason} "" PARENT_SCOPE)
  endif()
endfunction()

file(READ "${PROJECT_ROOT}/Win32/Win32NetState.cpp" netstate_cpp)
file(READ "${PROJECT_ROOT}/Win32/Win32NetState.h" netstate_h)
file(READ "${PROJECT_ROOT}/Win32/Win32App.cpp" app_cpp)
file(READ "${PROJECT_ROOT}/Win32/DaemonWin32.cpp" daemon_cpp)
file(READ "${PROJECT_ROOT}/Win32/Win32App.h" app_h)
file(READ "${PROJECT_ROOT}/Win32/Win32Service.h" service_h)
string(FIND "${app_h}" [=[#define I2PD_WIN32_CLASSNAME L"i2pd main window"]=] window_class)
string(FIND "${service_h}" [=[#define SERVICE_NAME "i2pdService"]=] service_name)
if(window_class EQUAL -1 OR service_name EQUAL -1)
  message(FATAL_ERROR "Keep Windows desktop and SCM identities stable")
endif()

check_win32_com_contracts("${netstate_cpp}" "${netstate_h}" "${app_cpp}" "${daemon_cpp}" valid reason)
if(NOT valid)
  message(FATAL_ERROR "Win32 COM/tray contract: ${reason}")
endif()

foreach(mutation IN ITEMS
    coinitialize com-uninit sink-null online-mapping query-null event-retirement event-snapshot
    event-inactive event-failure modal-timer modal-stop stale-dialog loop-result rollback-once
    tray-init tray-cbsize close-unsubscribe tray-ansi reload-result close-value
    error-service error-data error-modal error-owner error-stop desktop-service desktop-stop
    title foreign-window startup-rollback folder-dialog restore-transit stale-timer stale-menu console-code-page)
  set(mutated_cpp "${netstate_cpp}")
  set(mutated_header "${netstate_h}")
  set(mutated_app "${app_cpp}")
  set(mutated_daemon "${daemon_cpp}")
  if(mutation STREQUAL "coinitialize")
    string(REPLACE
      "HRESULT Result = CoInitialize (NULL);\n\tif (FAILED (Result))"
      "HRESULT Result = CoInitialize (NULL);\n\t(void)Result;\n\tif (true)"
      mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "com-uninit")
    string(REPLACE "if (g_ComInitialized)" "if (true)" mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "sink-null")
    string(REPLACE "std::exchange (pNetEvent, nullptr)" "pNetEvent" mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "online-mapping")
    string(REPLACE "i2p::transport::transports.SetOnline (online);"
      "i2p::transport::transports.SetOnline (true);" mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "query-null")
    string(REPLACE "if (!ppvObject) return E_POINTER;"
      "if (!ppvObject) return E_INVALIDARG;" mutated_header "${mutated_header}")
  elseif(mutation STREQUAL "event-retirement")
    string(REPLACE "pNetEvent->SetActive (false);" "" mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "event-snapshot")
    string(REPLACE "else if (!pNetEvent->ReceivedUpdate ())" "else" mutated_cpp "${mutated_cpp}")
  elseif(mutation STREQUAL "event-inactive")
    string(REPLACE "if (!m_Active) return S_OK;" "" mutated_header "${mutated_header}")
  elseif(mutation STREQUAL "event-failure")
    string(REPLACE "return E_FAIL;" "throw;" mutated_header "${mutated_header}")
  elseif(mutation STREQUAL "modal-timer")
    string(REPLACE "SetTimer (window, IDT_ROUTER_STATE_TIMER, 250, nullptr)" "true" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "modal-stop")
    string(REPLACE "EndMenu ();" "" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "stale-dialog")
    string(REPLACE "window && g_Window.load () != window ? 0 : result" "result" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "loop-result")
    string(REPLACE "m_MessageLoopFailed =" "(void)" mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "rollback-once")
    string(REPLACE "return m_Shutdown.Stop (" "return (" mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "tray-init")
    string(REPLACE
      "NOTIFYICONDATAW nid;\n\t\tInitializeNotifyIconData (nid, hWnd);\n\t\tif (!Shell_NotifyIconW (NIM_DELETE"
      "NOTIFYICONDATAW nid;\n\t\tif (!Shell_NotifyIconW (NIM_DELETE"
      mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "tray-cbsize")
    string(REPLACE "nid.cbSize = sizeof (nid);" "" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "close-unsubscribe")
    string(REPLACE "UnSubscribeFromEvents ();" "(void) 0;" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "tray-ansi")
    string(REPLACE "AppendMenuW (hPopup," "AppendMenuA (hPopup," mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "reload-result")
    string(REPLACE "if (reloaded)" "if (true)" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "close-value")
    string(REPLACE [=[tr ("Invalid 'close' setting. Use 'ask', 'minimize' or 'exit'.")]=]
      "close" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "error-service")
    string(REPLACE "if (!isDaemon)\n\t\t\ti2p::log::SetThrowFunction"
      "if (true)\n\t\t\ti2p::log::SetThrowFunction" mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "error-data")
    string(REPLACE "[] (const std::string &)" "[] (const std::string & data)"
      mutated_daemon "${mutated_daemon}")
    string(REPLACE "NotifyRouterError ();" "NotifyRouterError (data);" mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "error-modal")
    string(APPEND mutated_daemon "\nMessageBoxW (nullptr, text, title, MB_OK);\n")
  elseif(mutation STREQUAL "error-owner")
    string(REPLACE "owner != GetCurrentProcessId ()" "false" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "error-stop")
    string(REPLACE "i2p::log::SetThrowFunction ({ });" "(void) 0;" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "desktop-service")
    string(REPLACE "!isDaemon && !i2p::win32::StartWin32App" "!i2p::win32::StartWin32App"
      mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "desktop-stop")
    string(REPLACE "if (!isDaemon) i2p::win32::StopWin32App" "i2p::win32::StopWin32App"
      mutated_daemon "${mutated_daemon}")
  elseif(mutation STREQUAL "title")
    string(REPLACE [=[WindowTitle[] = L"OpenI2Pd"]=] [=[WindowTitle[] = L"Other"]=]
      mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "foreign-window")
    string(REPLACE "const auto window = OwnedWindow ();"
      "const auto window = FindWindowW (I2PD_WIN32_CLASSNAME, WindowTitle);" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "startup-rollback")
    string(REPLACE "DestroyWindow (window);" "PostMessageW (window, WM_CLOSE, 0, 0);"
      mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "folder-dialog")
    string(REPLACE "action.fMask = SEE_MASK_FLAG_NO_UI;" "action.fMask = 0;" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "restore-transit")
    string(REPLACE "SetAcceptsTunnels (g_RestoreTransit)" "SetAcceptsTunnels (true)" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "stale-timer")
    string(REPLACE "if (end && (GetTickCount64" "if ((GetTickCount64" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "stale-menu")
    string(REPLACE "if (cmd && g_Window.load () == hWnd)" "if (cmd)" mutated_app "${mutated_app}")
  elseif(mutation STREQUAL "console-code-page")
    string(APPEND mutated_daemon "\nSetConsoleOutputCP (1251);\n")
  endif()
  if(mutated_app STREQUAL app_cpp AND mutated_cpp STREQUAL netstate_cpp
      AND mutated_header STREQUAL netstate_h AND mutated_daemon STREQUAL daemon_cpp)
    message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
  endif()

  check_win32_com_contracts(
    "${mutated_cpp}" "${mutated_header}" "${mutated_app}" "${mutated_daemon}" accepted reason)
  if(accepted)
    message(FATAL_ERROR "Win32 COM/tray contract accepts mutation: ${mutation}")
  endif()
endforeach()

message(STATUS "win32-com-contracts: OK")
