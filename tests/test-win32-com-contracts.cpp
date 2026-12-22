/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test win32 com contracts.
 *
 * Windows-only checks for the Network List Manager connectivity mapping
 * helpers. It does not create a COM object, touch the desktop tray or
 * require a live network state.
 */

#ifndef _WIN32
#error "test-win32-com-contracts is a Windows-only test"
#endif

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <cassert>

#include "Win32/Win32NetState.h"

namespace
{
void TestConnectivityMapping ()
{
	// The MinGW netlistmgr.h used by the Windows Clang64 lane omits the
	// LOCAL enum members, so use the universally declared non-Internet
	// subnet capability bits for the same offline-mapping contract.
	const int nonInternet = static_cast<int> (NLM_CONNECTIVITY_IPV4_SUBNET)
		| static_cast<int> (NLM_CONNECTIVITY_IPV6_SUBNET);
	const int internet = static_cast<int> (NLM_CONNECTIVITY_IPV4_INTERNET)
		| static_cast<int> (NLM_CONNECTIVITY_IPV6_INTERNET);

	assert (!IsNetworkConnectivityOnline (NLM_CONNECTIVITY_DISCONNECTED));
	assert (!IsNetworkConnectivityOnline (NLM_CONNECTIVITY_IPV4_SUBNET));
	assert (!IsNetworkConnectivityOnline (NLM_CONNECTIVITY_IPV6_SUBNET));
	assert (!IsNetworkConnectivityOnline (static_cast<NLM_CONNECTIVITY> (nonInternet)));
	assert (IsNetworkConnectivityOnline (NLM_CONNECTIVITY_IPV4_INTERNET));
	assert (IsNetworkConnectivityOnline (NLM_CONNECTIVITY_IPV6_INTERNET));
	assert (IsNetworkConnectivityOnline (static_cast<NLM_CONNECTIVITY> (internet)));

	assert (!IsInternetConnectedFlag (VARIANT_FALSE));
	assert (IsInternetConnectedFlag (VARIANT_TRUE));
}
}

int main ()
{
	TestConnectivityMapping ();
	return 0;
}
