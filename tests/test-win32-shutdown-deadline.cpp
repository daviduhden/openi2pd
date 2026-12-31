/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Win32 host teardown, service controls and shutdown deadlines.
 *
 */

#include <cassert>
#include <cstdint>
#include <latch>
#include <limits>
#include <thread>

#include "Win32/GracefulShutdown.h"
#include "Win32/ServiceControl.h"
#include "Win32/Win32App.h"

static void TestDesktopSessionEnd ()
{
	using i2p::win32::DesktopSessionEnd;
	DesktopSessionEnd session;
	assert (session.AllowQuery ());
	// A canceled session end leaves the desktop running and does not
	// consume the one close request.
	assert (!session.RequestClose (false));
	assert (session.RequestClose (true));
	assert (!session.RequestClose (true));
}

static void TestHostShutdown ()
{
	using i2p::win32::HostShutdown;
	for (const bool clean : { false, true })
	{
		HostShutdown host;
		int drains = 0;
		const auto result = host.Stop ([&]
		{
			++drains;
			// A reentrant rollback has no successful verdict yet.
			assert (!host.Stop ([&] { ++drains; return true; }));
			return clean;
		});
		assert (result == clean);
		assert (host.Stop ([&] { ++drains; return !clean; }) == clean);
		assert (drains == 1);
	}

	HostShutdown failed;
	struct DrainFailure {};
	volatile bool throwOnDrain = true;
	try
	{
		failed.Stop ([&] () -> bool
		{
			if (throwOnDrain) throw DrainFailure {};
			return true;
		});
		assert (false);
	}
	catch (const DrainFailure &)
	{
	}
	assert (!failed.Stop ([] { return true; }));
}

static void TestServiceControl ()
{
	using i2p::win32::ServiceControl;
	using Request = ServiceControl::Request;
	ServiceControl requests;
	assert (!requests.CanRun (false));
	assert (requests.CanRun (true));
	assert (!requests.Post (Request::None));
	assert (requests.Next (true) == Request::None);
	assert (requests.Post (Request::Pause));
	assert (requests.Post (Request::Resume));
	assert (requests.CanRun (true));
	assert (requests.Next (true) == Request::Resume);
	assert (requests.Next (true) == Request::None);
	assert (requests.Post (Request::Pause));
	assert (requests.Next (false) == Request::Stop);
	assert (!requests.CanRun (true));
	assert (!requests.Post (Request::Resume));
	assert (requests.Next (true) == Request::Stop);

	ServiceControl machine;
	assert (machine.Post (Request::Shutdown));
	assert (!machine.CanRun (true));
	assert (!machine.Post (Request::Stop));
	assert (machine.Next (false) == Request::Shutdown);

	// An SCM stop and a router health stop racing the control callback
	// select one terminal reason. A late resume cannot reopen the slot.
	for (int round = 0; round < 16; ++round)
	{
		ServiceControl racing;
		std::latch ready (2);
		std::jthread dispatcher ([&racing, &ready]
		{
			assert (racing.Post (Request::Pause));
			ready.arrive_and_wait ();
			racing.Post (Request::Shutdown);
			assert (!racing.Post (Request::Resume));
		});
		ready.arrive_and_wait ();
		const auto finalRequest = racing.Next (false);
		assert (ServiceControl::Terminal (finalRequest));
		dispatcher.join ();
		assert (!racing.CanRun (true));
		assert (!racing.Post (Request::Pause));
		assert (racing.Next (true) == finalRequest);
	}
}

int main ()
{
	TestDesktopSessionEnd ();
	TestHostShutdown ();
	TestServiceControl ();
	using i2p::win32::GetGracefulShutdownRemainingMilliseconds;
	using i2p::win32::GRACEFUL_SHUTDOWN_TIMEOUT_MS;

	constexpr uint32_t now = 1000U;
	assert (GetGracefulShutdownRemainingMilliseconds (now + GRACEFUL_SHUTDOWN_TIMEOUT_MS, now)
		== GRACEFUL_SHUTDOWN_TIMEOUT_MS);
	assert (GetGracefulShutdownRemainingMilliseconds (now - 1U, now) == 0U);
	assert (GetGracefulShutdownRemainingMilliseconds (now + GRACEFUL_SHUTDOWN_TIMEOUT_MS + 1U, now) == 0U);

	constexpr uint32_t wrapNow = std::numeric_limits<uint32_t>::max () - 4000U;
	constexpr uint32_t wrapDeadline = wrapNow + 8000U;
	assert (GetGracefulShutdownRemainingMilliseconds (wrapDeadline, wrapNow) == 8000U);
	assert (GetGracefulShutdownRemainingMilliseconds (wrapDeadline, wrapDeadline + 1U) == 0U);
	return 0;
}
