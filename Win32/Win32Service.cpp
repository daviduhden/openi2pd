/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Windows service lifecycle.
 *
 * State transitions and the router drain run on ServiceMain. The
 * dispatcher remains available while storage and workers shut down.
 */

#include "Win32Service.h"
#include "AtomicSharedPtr.h"
#include "Daemon.h"
#include "privsep/WindowsSupervisor.h"

namespace
{
	i2p::util::AtomicSharedPtr<I2PService> activeService;
	// Also observe a router stop that did not come from the SCM.
	constexpr DWORD ROUTER_STATE_INTERVAL_MS = 250;

	DWORD LastServiceError () noexcept
	{
		const auto error = GetLastError ();
		return error ? error : ERROR_GEN_FAILURE;
	}
}

BOOL I2PService::isService ()
{
	// A caller can influence window station visibility. Never use it
	// to authenticate the operator or grant access to a service.
	const auto station = GetProcessWindowStation ();
	USEROBJECTFLAGS flags {};
	DWORD length = 0;
	return station && GetUserObjectInformationA (station, UOI_FLAGS, &flags, sizeof (flags), &length)
		&& !(flags.dwFlags & WSF_VISIBLE);
}

I2PService::I2PService (const char * name, BOOL canStop, BOOL canShutdown, BOOL canPauseContinue)
	: m_Name (name ? name : "")
{
	if (canStop) m_Accepted |= SERVICE_ACCEPT_STOP;
	if (canShutdown) m_Accepted |= SERVICE_ACCEPT_SHUTDOWN;
	if (canPauseContinue) m_Accepted |= SERVICE_ACCEPT_PAUSE_CONTINUE;
	// Auto-reset. A signal posted before the next wait remains pending.
	// Even without this optimization, the bounded wait observes a stop.
	m_Changed = CreateEventW (nullptr, FALSE, FALSE, nullptr);
}

I2PService::~I2PService ()
{
	if (m_Changed) CloseHandle (m_Changed);
}

BOOL I2PService::Run (const std::shared_ptr<I2PService> & service)
{
	if (!service || service->m_Name.empty ())
	{
		SetLastError (ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	std::shared_ptr<I2PService> expected;
	if (!activeService.CompareExchangeStrong (expected, service))
	{
		SetLastError (ERROR_SERVICE_ALREADY_RUNNING);
		return FALSE;
	}
	SERVICE_TABLE_ENTRYA table[] = { { service->m_Name.data (), ServiceMain }, { nullptr, nullptr } };
	const DWORD status = StartServiceCtrlDispatcherA (table)
		? service->m_Result.load (std::memory_order_acquire) : LastServiceError ();
	activeService.Store ({});
	if (status != NO_ERROR) SetLastError (status);
	return status == NO_ERROR;
}

void WINAPI I2PService::ServiceMain (DWORD argc, PSTR * argv)
{
	try
	{
		const auto service = activeService.Load ();
		if (!service) return;
		service->m_StatusHandle = RegisterServiceCtrlHandlerA (service->m_Name.c_str (), ServiceCtrlHandler);
		if (!service->m_StatusHandle)
		{
			service->m_Result.store (LastServiceError (), std::memory_order_release);
			return;
		}
		service->Start (argc, argv);
	}
	catch (...)
	{
		// Never propagate C++ exceptions through the SCM callback.
		SetLastError (ERROR_GEN_FAILURE);
	}
}

void WINAPI I2PService::ServiceCtrlHandler (DWORD control)
{
	try
	{
		const auto service = activeService.Load ();
		if (!service) return;
		switch (control)
		{
		case SERVICE_CONTROL_STOP:
			if (service->m_Accepted & SERVICE_ACCEPT_STOP) service->Stop ();
			break;
		case SERVICE_CONTROL_SHUTDOWN:
			if (service->m_Accepted & SERVICE_ACCEPT_SHUTDOWN) service->Post (Control::Request::Shutdown);
			break;
		case SERVICE_CONTROL_INTERROGATE:
			// SCM already holds the last status. This control changes none.
			break;
		case SERVICE_CONTROL_PAUSE:
		case SERVICE_CONTROL_CONTINUE:
			if (service->m_Accepted & SERVICE_ACCEPT_PAUSE_CONTINUE)
				service->Post (control == SERVICE_CONTROL_PAUSE ? Control::Request::Pause : Control::Request::Resume);
			break;
		default: break;
		}
	}
	catch (...)
	{
		SetLastError (ERROR_GEN_FAILURE);
	}
}

void I2PService::Post (Control::Request request) noexcept
{
	if (m_Control.Post (request) && m_Changed) SetEvent (m_Changed);
}

void I2PService::Stop () noexcept
{
	Post (Control::Request::Stop);
}

void I2PService::Start (DWORD argc, PSTR * argv) noexcept
{
	DWORD failure = SetServiceStatus (SERVICE_START_PENDING, NO_ERROR,
		i2p::privsep::WINDOWS_SERVICE_START_WAIT_HINT_MS);
	const bool attempted = failure == NO_ERROR;
	if (attempted)
	{
		try
		{
			OnStart (argc, argv);
			if (m_Control.CanRun (Daemon.running.load (std::memory_order_acquire)))
			{
				failure = SetServiceStatus (SERVICE_RUNNING);
				if (failure == NO_ERROR) failure = Monitor ();
			}
		}
		catch (DWORD error)
		{
			failure = error ? error : ERROR_GEN_FAILURE;
		}
		catch (...)
		{
			failure = ERROR_GEN_FAILURE;
		}

	}

	// init() already acquired the directory and any storage workers.
	// Drain them before STOPPED even if the first status report failed.
	const auto request = m_Control.Next (false);
	if (attempted)
	{
		const auto pending = SetServiceStatus (SERVICE_STOP_PENDING, NO_ERROR,
			i2p::privsep::WINDOWS_SERVICE_STOP_WAIT_HINT_MS);
		if (!failure) failure = pending;
	}
	try
	{
		if (request == Control::Request::Shutdown) OnShutdown ();
		else OnStop ();
	}
	catch (DWORD error)
	{
		if (!failure) failure = error ? error : ERROR_GEN_FAILURE;
	}
	catch (...)
	{
		if (!failure) failure = ERROR_GEN_FAILURE;
	}
	// The dispatcher can return as soon as the SCM observes STOPPED.
	// Publish the result first and never send a second terminal report.
	m_Result.store (failure, std::memory_order_release);
	if (const auto failed = SetServiceStatus (SERVICE_STOPPED, failure))
		m_Result.store (failed, std::memory_order_release);
}

DWORD I2PService::Monitor ()
{
	for (;;)
	{
		const auto request = m_Control.Next (Daemon.running.load (std::memory_order_acquire));
		if (Control::Terminal (request)) return NO_ERROR;
		const bool pause = request == Control::Request::Pause;
		const bool resume = request == Control::Request::Resume;
		if ((pause && m_Status.dwCurrentState == SERVICE_RUNNING)
			|| (resume && m_Status.dwCurrentState == SERVICE_PAUSED))
		{
			const auto previous = m_Status.dwCurrentState;
			const auto pending = SetServiceStatus (pause ? SERVICE_PAUSE_PENDING : SERVICE_CONTINUE_PENDING,
				NO_ERROR, i2p::privsep::WINDOWS_SERVICE_STOP_WAIT_HINT_MS);
			if (pending) return pending;
			DWORD next = pause ? SERVICE_PAUSED : SERVICE_RUNNING;
			try
			{
				if (pause) OnPause ();
				else OnContinue ();
			}
			catch (...)
			{
				next = previous;
			}
			if (const auto failed = SetServiceStatus (next)) return failed;
		}
		if (m_Changed)
		{
			if (WaitForSingleObject (m_Changed, ROUTER_STATE_INTERVAL_MS) == WAIT_FAILED)
				return LastServiceError ();
		}
		else Sleep (ROUTER_STATE_INTERVAL_MS);
	}
}

void I2PService::OnStart (DWORD, PSTR *)
{
	if (!Daemon.start ()) throw static_cast<DWORD> (ERROR_GEN_FAILURE);
}

void I2PService::OnStop ()
{
	if (!Daemon.stop ()) throw static_cast<DWORD> (ERROR_WRITE_FAULT);
	if (Daemon.HostFailed ()) throw static_cast<DWORD> (ERROR_GEN_FAILURE);
}

void I2PService::OnPause () {}
void I2PService::OnContinue () {}

void I2PService::OnShutdown ()
{
	OnStop ();
}

DWORD I2PService::SetServiceStatus (DWORD state, DWORD error, DWORD waitHint) noexcept
{
	const bool stable = state == SERVICE_RUNNING || state == SERVICE_PAUSED;
	const bool pending = !stable && state != SERVICE_STOPPED;
	m_Status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
	m_Status.dwCurrentState = state;
	m_Status.dwControlsAccepted = stable ? m_Accepted : 0;
	m_Status.dwWin32ExitCode = error;
	m_Status.dwWaitHint = pending ? i2p::privsep::NonZeroWaitHint (waitHint) : 0;
	m_Status.dwCheckPoint = pending ? m_Status.dwCheckPoint + 1 : 0;
	return ::SetServiceStatus (m_StatusHandle, &m_Status) ? NO_ERROR : LastServiceError ();
}
