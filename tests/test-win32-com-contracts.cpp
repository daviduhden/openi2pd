/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test win32 com contracts.
 *
 * Windows-only checks for connectivity mapping and tray text.
 * No COM object, desktop session or live network is required.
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
#include <array>
#include <cassert>
#include <string_view>

#include "Win32/Win32NetState.h"
#include "Win32/WindowText.h"

namespace
{
void TestConnectivityMapping ()
{
	// The MinGW netlistmgr.h used by the Windows Clang64 lane omits the
	// LOCAL enum members, so use the universally declared non-Internet
	// subnet capability bits for the same offline-mapping contract.
	const int nonInternet
		= static_cast<int> (NLM_CONNECTIVITY_IPV4_SUBNET) | static_cast<int> (NLM_CONNECTIVITY_IPV6_SUBNET);
	const int internet
		= static_cast<int> (NLM_CONNECTIVITY_IPV4_INTERNET) | static_cast<int> (NLM_CONNECTIVITY_IPV6_INTERNET);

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

void TestWindowText ()
{
	using i2p::win32::CopyWindowText;
	wchar_t label[4];
	assert (CopyWindowText (label, "\xC3\xB1\xD0\xAF\xE4\xB8\xAD"));
	assert (std::wstring_view (label) == L"\u00F1\u042F\u4E2D");
	assert (CopyWindowText (label, "A\xF0\x9F\x8C\x90"));
	assert (std::wstring_view (label) == L"A\U0001F310");
	assert (!CopyWindowText (label, "AB\xF0\x9F\x8C\x90"));
	assert (label[0] == L'\0');
	assert (!CopyWindowText (label, std::string_view ("A\0B", 3)));
	assert (label[0] == L'\0');
	assert (!CopyWindowText (label, "A\xC0\x80"));
	assert (label[0] == L'\0');
	assert (!CopyWindowText (label, "\xED\xA0\x80"));
	assert (label[0] == L'\0');
	assert (!CopyWindowText (label, "A\nB"));
	assert (label[0] == L'\0');
	using i2p::win32::WindowTextLayout;
	assert (CopyWindowText (label, "A\nB", WindowTextLayout::Multiline));
	assert (std::wstring_view (label) == L"A\nB");
	constexpr std::array controls { "\t", "\r", "\x1b", "\x7f", "\xC2\x9B", "\xD8\x9C", "\xE2\x80\x8F",
		"\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAE", "\xE2\x81\xA8", "\xEF\xBB\xBF" };
	for (const auto * control : controls)
	{
		assert (CopyWindowText (label, "old"));
		assert (!CopyWindowText (label, control, WindowTextLayout::Multiline));
		assert (label[0] == L'\0');
	}
	assert (CopyWindowText (label, ""));
	assert (label[0] == L'\0');
}
}

int main ()
{
	TestConnectivityMapping ();
	TestWindowText ();
	return 0;
}
