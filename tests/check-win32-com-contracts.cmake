# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Win32 COM and tray lifetime source contract.
#
# Checks the Windows COM apartment balance, connectivity mapping, COM
# pointer cleanup, tray notification initialization and WM_CLOSE
# cleanup shapes that the GUI runtime lane cannot prove on non-Windows
# hosts. The script only reads checked-in source text; it never
# configures, compiles, links, runs a binary or touches a live desktop.

cmake_policy(SET CMP0012 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(check_win32_com_contracts netstate_cpp netstate_h app_cpp out_valid out_reason)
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
      "inline bool IsNetworkConnectivityOnline (NLM_CONNECTIVITY connectivity) noexcept"
      "inline bool IsInternetConnectedFlag (VARIANT_BOOL isConnected) noexcept")
    string(FIND "${netstate_h}" "${required}" position)
    if(position EQUAL -1)
      list(APPEND failures "Win32NetState.h is missing COM contract: ${required}")
    endif()
  endforeach()
  if(NOT netstate_h MATCHES
      "if \\(!IsNetworkConnectivityOnline \\(newConnectivity\\)\\)")
    list(APPEND failures "ConnectivityChanged must derive offline state from the connectivity helper")
  endif()

  foreach(required IN ITEMS
      "memset (&nid, 0, sizeof (nid));"
      "nid.cbSize = sizeof (nid);"
      "nid.hWnd = hWnd;"
      "nid.uID = ID_TRAY_ICON;")
    string(FIND "${app_cpp}" "${required}" position)
    if(position EQUAL -1)
      list(APPEND failures "Win32App.cpp tray data missing field: ${required}")
    endif()
  endforeach()
  string(REGEX MATCHALL "InitializeNotifyIconData \\(nid, hWnd\\)"
    tray_init_calls "${app_cpp}")
  list(LENGTH tray_init_calls tray_init_count)
  if(tray_init_count LESS 2)
    list(APPEND failures "AddTrayIcon and RemoveTrayIcon must share InitializeNotifyIconData")
  endif()
  if(NOT app_cpp MATCHES
      "case WM_CLOSE:[ \t\r\n]*\\{[^}]*if \\(!g_isWinService\\) UnSubscribeFromEvents \\(\\);")
    list(APPEND failures "WM_CLOSE must release the COM network-state subscription")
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

check_win32_com_contracts("${netstate_cpp}" "${netstate_h}" "${app_cpp}" valid reason)
if(NOT valid)
  message(FATAL_ERROR "Win32 COM/tray contract: ${reason}")
endif()

foreach(mutation IN ITEMS
    coinitialize com-uninit sink-null online-mapping query-null
    tray-init tray-cbsize close-unsubscribe)
  set(mutated_cpp "${netstate_cpp}")
  set(mutated_header "${netstate_h}")
  set(mutated_app "${app_cpp}")
  if(mutation STREQUAL "coinitialize")
    string(REPLACE
      "HRESULT Result = CoInitialize (NULL);\n\tif (FAILED (Result))"
      "HRESULT Result = CoInitialize (NULL);\n\t(void)Result;\n\tif (true)"
      mutated_cpp "${mutated_cpp}")
    if(mutated_cpp STREQUAL netstate_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "com-uninit")
    string(REPLACE "if (g_ComInitialized)" "if (true)" mutated_cpp "${mutated_cpp}")
    if(mutated_cpp STREQUAL netstate_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "sink-null")
    string(REPLACE "std::exchange (pNetEvent, nullptr)" "pNetEvent" mutated_cpp "${mutated_cpp}")
    if(mutated_cpp STREQUAL netstate_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "online-mapping")
    string(REPLACE "i2p::transport::transports.SetOnline (online);"
      "i2p::transport::transports.SetOnline (true);" mutated_cpp "${mutated_cpp}")
    if(mutated_cpp STREQUAL netstate_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "query-null")
    string(REPLACE "if (!ppvObject) return E_POINTER;"
      "if (!ppvObject) return E_INVALIDARG;" mutated_header "${mutated_header}")
    if(mutated_header STREQUAL netstate_h)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "tray-init")
    string(REPLACE
      "NOTIFYICONDATA nid;\n\t\tInitializeNotifyIconData (nid, hWnd);\n\t\tif (!Shell_NotifyIcon (NIM_DELETE"
      "NOTIFYICONDATA nid;\n\t\tif (!Shell_NotifyIcon (NIM_DELETE"
      mutated_app "${mutated_app}")
    if(mutated_app STREQUAL app_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "tray-cbsize")
    string(REPLACE "nid.cbSize = sizeof (nid);" "" mutated_app "${mutated_app}")
    if(mutated_app STREQUAL app_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  elseif(mutation STREQUAL "close-unsubscribe")
    string(REPLACE "if (!g_isWinService) UnSubscribeFromEvents ();"
      "if (!g_isWinService) (void) 0;" mutated_app "${mutated_app}")
    if(mutated_app STREQUAL app_cpp)
      message(FATAL_ERROR "Win32 COM mutation changed nothing: ${mutation}")
    endif()
  endif()

  check_win32_com_contracts(
    "${mutated_cpp}" "${mutated_header}" "${mutated_app}" accepted reason)
  if(accepted)
    message(FATAL_ERROR "Win32 COM/tray contract accepts mutation: ${mutation}")
  endif()
endforeach()

message(STATUS "win32-com-contracts: OK")
