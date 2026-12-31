/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: WindowsSupervisor.
 *
 * Implements the Windows worker supervisor: per-role identity
 * validation and AppContainer setup, a fresh private listener per
 * generation, spawn and authenticated accept bound to the spawned
 * PID/session/role/nonce, restart under the shared ladder with a
 * bounded backoff, an opt-in background monitor that observes idle
 * worker death, and a stop that signals and joins the monitor before
 * sending the advisory Shutdown frame, closing the channel, terminating
 * the Job Object and waiting with the caller's budget. Every failure
 * releases its handles before it returns, so a refused spawn leaves no
 * process and no handle behind.
 */

#include "WindowsSupervisor.h"
#include "LogWorker.h"
#include "Modern.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <utility>

namespace i2p::privsep
{
namespace
{
	using Clock = std::chrono::steady_clock;

	/*
	 * Identifies the monitor thread of the owning supervisor so Stop can
	 * refuse a self-join defensively. The monitor never calls Stop; this
	 * guard only prevents undefined behavior if a future path does.
	 */
	thread_local const WindowsWorkerSupervisor * currentMonitorOwner = nullptr;

	std::string Win32ErrorText (DWORD error)
	{
		char * message = nullptr;
		const DWORD length = FormatMessageA (
			FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error,
			MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPSTR> (&message), 0, nullptr);
		if (!length || !message) return "Windows error " + std::to_string (error);
		std::string text (message, length);
		LocalFree (message);
		while (!text.empty () && (text.back () == '\r' || text.back () == '\n' || text.back () == ' '))
			text.pop_back ();
		return text;
	}

	uint64_t ElapsedMs (Clock::time_point since)
	{
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds> (Clock::now () - since).count ();
		return elapsed > 0 ? static_cast<uint64_t> (elapsed) : 0;
	}

	// Session zero is both the service session and a valid pipe-binding
	// value. Keep the lookup failure separate from that value so a failed
	// query can never be mistaken for a legitimate session-zero peer.
	i2p::expected<DWORD, std::string> CurrentProcessSessionId ()
	{
		DWORD session = 0;
		if (!ProcessIdToSessionId (GetCurrentProcessId (), &session))
		{
			const DWORD error = GetLastError ();
			return i2p::unexpected ("ProcessIdToSessionId: " + Win32ErrorText (error));
		}
		return session;
	}
}

bool IsCurrentProcessInJobObject ()
{
	BOOL insideJob = FALSE;
	return IsProcessInJob (GetCurrentProcess (), nullptr, &insideJob) && insideJob != FALSE;
}

WindowsWorkerSupervisor::WindowsWorkerSupervisor (
	std::string workerName, WindowsWorkerSupervisorConfig config, SupervisorStatus & status)
	: m_Name (std::move (workerName))
	, m_Config (std::move (config))
	, m_Status (status)
{
	BOOL insideJob = FALSE;
	if (IsProcessInJob (GetCurrentProcess (), nullptr, &insideJob)) m_InsideJob = insideJob != FALSE;
	m_JobDiagnostic = std::string (NestedJobDiagnostic (m_InsideJob));
	HANDLE stopEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
	if (!stopEvent)
		SetDiagnostic ("CreateEvent(stop): " + Win32ErrorText (GetLastError ()));
	else
		m_StopEvent.Reset (stopEvent);
}

WindowsWorkerSupervisor::~WindowsWorkerSupervisor ()
{
	(void)Stop (m_Config.stopBudgetMs);
}

i2p::expected<void, std::string> WindowsWorkerSupervisor::Start ()
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (m_StartAttempted) return i2p::unexpected ("windows worker supervisor already started");
	if (StopRequested () || IsTerminal ()) return i2p::unexpected ("windows worker supervisor is stopped");
	m_StartAttempted = true;
	if (m_Config.executable.empty ())
		return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "empty worker executable");
	if (!IsAbsoluteWindowsExecutablePath (m_Config.executable))
		return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "worker executable path is not absolute");
	if (m_Config.executable.find (L'"') != std::wstring::npos)
		return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "worker executable path must not contain a quote");
	if (!m_Config.pipeName.empty ())
	{
		if (!IsLocalWindowsPipeName (m_Config.pipeName))
			return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "worker pipe name is not local");
		if (!IsSafeWindowsCommandLineToken (m_Config.pipeName))
			return FailTerminal (
				WindowsWorkerFailureKind::Spawn, 0, "worker pipe name must not contain quotes or whitespace");
	}
	if (!WindowsWorkerRoleHasBackend (m_Config.role))
		return FailTerminal (
			WindowsWorkerFailureKind::Spawn, 0, "Windows worker role has no implemented backend");
	if (!m_StopEvent.IsValid ()) return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "stop event unavailable");
	const auto isolation = GetWindowsRoleIsolation (m_Config.role);
	// Validate and open the delegated write root before creating the
	// AppContainer profile: a configuration error must not leave a durable
	// profile or one-time userenv/runtime handles behind. The test measures
	// exactly this fail-closed path.
	if (isolation.persistentWrites)
	{
		if (m_Config.persistentWriteRoot.empty ())
			return FailTerminal (
				WindowsWorkerFailureKind::Spawn, 0, "role requires an explicitly delegated persistent-write root");
		if (!isolation.appContainer)
			return FailTerminal (WindowsWorkerFailureKind::Spawn, 0,
				"role requires an AppContainer identity and cannot run with a restricted token");
		if (m_Config.role == WindowsWorkerRole::Log)
		{
			auto file = OpenWindowsLogFile (m_Config.persistentWriteRoot);
			if (!file) return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, file.error ());
			m_LogFile = std::move (*file);
		}
		else if (m_Config.role == WindowsWorkerRole::Storage)
		{
			if (!m_RouterFiles.emplace ().Bind (m_Config.persistentWriteRoot))
				return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, "invalid router storage directory");
		}
	}
	if (isolation.appContainer)
	{
		auto container = CreateWindowsAppContainer (m_Config.role);
		if (!container) return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, container.error ());
		auto validated = ValidateWindowsAppContainerForRole (*container, m_Config.role);
		if (!validated) return FailTerminal (WindowsWorkerFailureKind::Spawn, 0, validated.error ());
		m_Container.emplace (std::move (*container));
	}
	const uint32_t generation = m_Policy.BeginGeneration ();
	return SpawnGeneration (generation);
}

i2p::expected<void, std::string> WindowsWorkerSupervisor::StartMonitor ()
{
	std::lock_guard<std::mutex> monitorLock (m_MonitorMutex);
	if (m_Monitor.joinable ()) return i2p::unexpected ("windows worker monitor already running");
	std::lock_guard<std::mutex> lifecycleLock (m_LifecycleMutex);
	if (m_Config.role == WindowsWorkerRole::ReseedVerifier)
		return i2p::unexpected ("reseed verifier supervisor is one-shot");
	if (StopRequested () || IsTerminal ()) return i2p::unexpected ("windows worker supervisor is stopped");
	if (!m_StartAttempted) return i2p::unexpected ("windows worker supervisor has not started");
	m_MonitorRunning.store (true, std::memory_order_release);
	try
	{
		m_Monitor = std::jthread ([this] (std::stop_token token) { RunMonitorThread (std::move (token)); });
	}
	catch (...)
	{
		m_MonitorRunning.store (false, std::memory_order_release);
		return i2p::unexpected ("windows worker monitor thread creation failed");
	}
	return { };
}

// One generation owns exactly one listener and one nonce: the pipe is
// created here (random per spawn unless a test pins the name), the DACL
// carries the role's AppContainer SID, and the accept is bound to this
// child's PID, session, role and nonce. After a successful accept the
// server object is dropped because the single pipe instance now belongs
// to the channel; the next generation creates a new one.
i2p::expected<void, std::string> WindowsWorkerSupervisor::SpawnGeneration (uint32_t generation)
{
	m_State.store (SupervisorWorkerState::Starting, std::memory_order_release);
	PublishWindowsWorkerTransition (
		m_Status, m_Name, SupervisorWorkerState::Starting, generation, m_Policy.Restarts ());

	const auto session = CurrentProcessSessionId ();
	if (!session) return FailTerminal (WindowsWorkerFailureKind::Spawn, generation, session.error ());
	const DWORD currentProcessId = GetCurrentProcessId ();
	std::wstring pipeName = m_Config.pipeName;
	if (pipeName.empty ())
	{
		auto randomName = MakeRandomPipeName ();
		if (!randomName) return FailTerminal (WindowsWorkerFailureKind::Spawn, generation, randomName.error ());
		pipeName = *randomName;
	}
	const WindowsAppContainer * container = m_Container ? &*m_Container : nullptr;
	const std::wstring containerSid = WindowsAppContainerSidString (container);
	const auto isolation = GetWindowsRoleIsolation (m_Config.role);
	auto server = WindowsServer::Create (pipeName, containerSid, isolation.lowIntegrity);
	if (!server) return FailTerminal (WindowsWorkerFailureKind::Spawn, generation, server.error ());
	m_Server.emplace (std::move (*server));
	m_PipeName = pipeName;

	// The WindowsIpc helper owns the 32-byte CSPRNG nonce and its hex
	// codec.
	auto nonce = GenerateWindowsWorkerNonce ();
	if (!nonce) return FailTerminal (WindowsWorkerFailureKind::Spawn, generation, nonce.error ());

	auto policy = GetWindowsWorkerPolicy (m_Config.role);
	policy.persistentWriteRoot = m_Config.persistentWriteRoot;
	auto spawned = SpawnWindowsWorker (
		m_Config.executable, m_Config.role, pipeName, currentProcessId, *session, *nonce, container, policy);
	if (!spawned)
	{
		// A nested-job topology is the usual cause of a rejected assignment,
		// so report it with the spawn error instead of leaving the operator
		// with a bare Win32 code.
		std::string detail = spawned.error ();
		if (m_InsideJob)
		{
			detail += " (";
			detail += std::string (NestedJobDiagnostic (true));
			detail += ")";
		}
		return FailTerminal (WindowsWorkerFailureKind::Spawn, generation, std::move (detail));
	}

	m_Worker = std::make_unique<WindowsWorkerProcess> (std::move (*spawned));
	m_ProcessId = m_Worker->processId;
	if (!m_Worker->jobUiRestrictions)
	{
		// The worker is contained by its Job Object, but a nested job
		// cannot also carry the anti-interference UI restrictions. Report
		// the reduction once instead of failing a worker that is still
		// inside KILL_ON_JOB_CLOSE and the resource limits.
		std::cerr << "windows worker supervisor (" << m_Name << "): " << NestedJobUiDiagnostic (false) << std::endl;
	}
	// The spawn helper is authoritative for the value the child actually
	// received; fall back to the requested value when it reports none.
	const std::wstring acceptedNonce = m_Worker->nonceHex.empty () ? *nonce : m_Worker->nonceHex;
	auto accepted = m_Server->AcceptBound (
		m_Config.acceptTimeoutMs, m_Worker->processId, *session, m_Config.role, acceptedNonce, container);
	if (!accepted)
	{
		// Sample liveness before FailTerminal terminates the job. Only the
		// numeric exit status is retained: the command line carries a nonce.
		std::string detail = accepted.error ();
		const DWORD state = WaitForSingleObject (m_Worker->process.Native (), 0);
		if (state == WAIT_OBJECT_0)
		{
			DWORD exitCode = 0;
			if (GetExitCodeProcess (m_Worker->process.Native (), &exitCode))
				detail += " (worker exited before authentication; code " + std::to_string (exitCode) + ")";
			else
				detail += " (worker exited before authentication; exit status unavailable)";
		}
		else if (state == WAIT_TIMEOUT)
			detail += " (worker still running before authentication teardown)";
		else
			detail += " (worker liveness query failed before authentication teardown)";
		// The child exists but never authenticated: terminate the Job Object
		// and wait for the process before returning, so nothing outlives this
		// call.
		return FailTerminal (WindowsWorkerFailureKind::Accept, generation, std::move (detail));
	}
	m_Channel = std::make_unique<WindowsChannel> (std::move (*accepted));
	// The accepted instance uses the channel's duplicate; the listener's
	// original handle is already closed and must not disconnect that pipe.
	m_Server.reset ();

	if (m_Config.role == WindowsWorkerRole::Log)
	{
		// Transfer authority only after AcceptBound verified the
		// launched PID, session, user, container, role and nonce.
		BY_HANDLE_FILE_INFORMATION info { };
		DWORD logHandleFlags = 0;
		HANDLE remote = nullptr;
		if (!GetFileInformationByHandle (m_LogFile.Native (), &info) || info.nNumberOfLinks != 1
			|| !GetHandleInformation (m_LogFile.Native (), &logHandleFlags)
			|| (logHandleFlags & HANDLE_FLAG_INHERIT) != 0
			|| !DuplicateHandle (GetCurrentProcess (), m_LogFile.Native (), m_Worker->process.Native (), &remote,
				FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FALSE, 0))
			return FailTerminal (WindowsWorkerFailureKind::Accept, generation, "log file delegation failed");
		// A failed setup retires the Job, including the remote
		// handle. Its numeric value is never local authority.
		PayloadWriter setup;
		setup.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (remote)));
		setup.WriteU32 (info.dwVolumeSerialNumber);
		setup.WriteU64BE ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow);
		const auto deadline = Clock::now () + std::chrono::milliseconds (WINDOWS_WORKER_SEND_TIMEOUT_MS);
		if (!m_Channel->SendUntil ({ MessageType::ConfigureWindowsLog, 1, setup.Data () }, deadline)
			|| !m_Channel->SendUntil ({ MessageType::Ping, 2, { } }, deadline))
			return FailTerminal (WindowsWorkerFailureKind::Accept, generation, "log setup failed");
		auto pong = m_Channel->ReceiveUntil (deadline);
		if (!pong || !*pong || (**pong).type != MessageType::Pong || (**pong).requestId != 2
			|| !(**pong).payload.empty () || Clock::now () >= deadline)
			return FailTerminal (WindowsWorkerFailureKind::Accept, generation, "log setup acknowledgement failed");
	}
	m_Policy.NoteReady (Clock::now ());
	m_State.store (SupervisorWorkerState::Ready, std::memory_order_release);
	m_Running.store (true, std::memory_order_release);
	PublishWindowsWorkerTransition (m_Status, m_Name, SupervisorWorkerState::Ready, generation, m_Policy.Restarts ());
	return { };
}

void WindowsWorkerSupervisor::RunMonitor ()
{
	while (!StopRequested () && !IsTerminal ())
	{
		if (!PumpOnce (m_Config.pollIntervalMs)) return;
	}
}

void WindowsWorkerSupervisor::RunMonitorThread (std::stop_token token)
{
	const auto previousOwner = currentMonitorOwner;
	currentMonitorOwner = this;
	auto restoreOwner = i2p::modern::ScopeExit ([previousOwner] () noexcept { currentMonitorOwner = previousOwner; });
	auto clearRunning
		= i2p::modern::ScopeExit ([this] () noexcept { m_MonitorRunning.store (false, std::memory_order_release); });
	// A zero configured interval would spin; use the default bounded
	// slice instead.
	const uint32_t interval = m_Config.pollIntervalMs > 0 ? m_Config.pollIntervalMs : WINDOWS_WORKER_POLL_MS;
	while (!token.stop_requested () && !StopRequested () && !IsTerminal ())
	{
		if (!PumpOnce (interval)) break;
	}
}

void WindowsWorkerSupervisor::SignalStopEvent () noexcept
{
	std::lock_guard<std::mutex> lock (m_StopEventMutex);
	if (m_StopEvent.IsValid ()) SetEvent (m_StopEvent.Native ());
}

void WindowsWorkerSupervisor::ResetStopEvent () noexcept
{
	std::lock_guard<std::mutex> lock (m_StopEventMutex);
	m_StopEvent.Reset ();
}

bool WindowsWorkerSupervisor::PumpOnce (uint32_t maxWaitMs)
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (IsTerminal ()) return false;
	if (StopRequested ()) return false;

	const auto now = Clock::now ();
	if (m_RestartPending)
	{
		if (now < m_RestartDue)
		{
			const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (m_RestartDue - now).count ();
			// Never sleep through a stop request and never block past the
			// caller's slice.
			const auto sleep = std::min<int64_t> (
				static_cast<int64_t> (std::max<uint32_t> (maxWaitMs, 1)), std::max<int64_t> (remaining, 1));
			if (m_StopEvent.IsValid ())
				WaitForSingleObject (m_StopEvent.Native (), static_cast<DWORD> (sleep));
			else
				Sleep (static_cast<DWORD> (sleep));
			return !IsTerminal () && !StopRequested ();
		}
		m_RestartPending = false;
		const uint32_t generation = m_PendingGeneration;
		m_PendingGeneration = 0;
		return SpawnGeneration (generation).has_value ();
	}

	if (!m_Worker) return false;

	HANDLE handles[2] { };
	DWORD handleCount = 0;
	if (m_Worker->process.IsValid ()) handles[handleCount++] = m_Worker->process.Native ();
	if (m_StopEvent.IsValid ()) handles[handleCount++] = m_StopEvent.Native ();
	if (handleCount == 0)
	{
		(void)FailTerminal (
			WindowsWorkerFailureKind::Assign, m_Policy.Generation (), "worker process handle is invalid");
		return false;
	}

	const DWORD wait = WaitForMultipleObjects (handleCount, handles, FALSE, maxWaitMs);
	if (wait == WAIT_TIMEOUT) return true;
	if (wait == WAIT_FAILED)
	{
		(void)FailTerminal (WindowsWorkerFailureKind::Assign, m_Policy.Generation (),
			"WaitForMultipleObjects(worker): " + Win32ErrorText (GetLastError ()));
		return false;
	}
	if (wait == WAIT_OBJECT_0 && m_Worker && m_Worker->process.IsValid () && handles[0] == m_Worker->process.Native ())
	{
		HandleWorkerExit ();
		return !IsTerminal ();
	}
	// The stop event was signalled (or an unexpected index arrived): the
	// caller observes StopRequested() and leaves the loop.
	return false;
}

void WindowsWorkerSupervisor::HandleWorkerExit ()
{
	// The exit code is diagnostic only (never a secret operand). It comes
	// from the retained process handle, not from the PID.
	DWORD exitCode = ERROR_PROCESS_ABORTED;
	if (m_Worker && m_Worker->process.IsValid ()) (void)GetExitCodeProcess (m_Worker->process.Native (), &exitCode);
	// Release the dead generation first: the next spawn needs the pipe
	// name and the Job Object back, and the handles must be closed only
	// after the wait.
	ReleaseWorker (m_Config.stopBudgetMs);
	if (StopRequested ()) return;

	const auto now = Clock::now ();
	const auto outcome = PlanWindowsWorkerFailure (m_Policy, WindowsWorkerFailureKind::Exit, now);
	m_State.store (outcome.state, std::memory_order_release);
	if (outcome.terminal)
	{
		m_LogFile.Reset ();
		m_RouterFiles.reset ();
		ResetStopEvent ();
		if (m_Container) m_Container.reset ();
		m_Terminal.store (true, std::memory_order_release);
		m_Running.store (false, std::memory_order_release);
		m_RestartPending = false;
		m_PendingGeneration = 0;
		PublishFailedOnce (outcome);
		std::cerr << "windows worker supervisor (" << m_Name << "): " << outcome.reason << " (exit code " << exitCode
				  << ")" << std::endl;
		return;
	}

	m_Running.store (false, std::memory_order_release);
	m_RestartPending = true;
	m_PendingGeneration = outcome.generation;
	m_RestartDue = now + outcome.delay;
	PublishWindowsWorkerTransition (
		m_Status, m_Name, outcome.state, outcome.generation, outcome.restarts, outcome.reason);
	std::cerr << "windows worker supervisor (" << m_Name << "): " << outcome.reason << " (exit code " << exitCode
			  << "); restarting generation " << outcome.generation << " in " << outcome.delay.count () << " ms"
			  << std::endl;
}

void WindowsWorkerSupervisor::ReleaseWorker (uint32_t budgetMs)
{
	if (m_Channel)
	{
		// Close the channel before the job is released: the peer must never
		// see a channel whose process is already being torn down.
		m_Channel->Close ();
		m_Channel.reset ();
	}
	if (m_Worker)
	{
		// Terminate the whole Job Object first so no grandchild survives,
		// then reap and wait on the process handle. The handles stay alive
		// until the wait returns; closing the job is the KILL_ON_JOB_CLOSE
		// backstop.
		if (m_Worker->job.IsValid ()) (void)TerminateJobObject (m_Worker->job.Native (), ERROR_PROCESS_ABORTED);
		(void)m_Worker->Stop (budgetMs);
		m_Worker.reset ();
	}
	// A listener that was never consumed belongs to the same generation as
	// the worker: dropping it here means a released generation cannot leave
	// an armed pipe name behind for the next spawn to join or collide with.
	m_Server.reset ();
	m_PipeName.clear ();
	m_ProcessId = 0;
	m_Running.store (false, std::memory_order_release);
}

// Every terminal path funnels through here so the object ends
// handle-neutral: worker, channel, listener, stop event and container
// are released before the single Failed snapshot is published, and the
// detail is kept only in the bounded diagnostic (it may contain a path,
// never a secret operand). The supervisor stays terminal for its
// lifetime; only a new object may try again.
i2p::expected<void, std::string> WindowsWorkerSupervisor::FailTerminal (
	WindowsWorkerFailureKind kind, uint32_t generation, std::string detail)
{
	ReleaseWorker (m_Config.stopBudgetMs);
	// The listener, the stop event and the container are not needed after
	// a terminal failure; releasing them keeps a failed spawn
	// handle-neutral.
	m_Server.reset ();
	m_LogFile.Reset ();
	m_RouterFiles.reset ();
	ResetStopEvent ();
	if (m_Container) m_Container.reset ();
	m_ProcessId = 0;
	m_RestartPending = false;
	m_PendingGeneration = 0;
	m_Terminal.store (true, std::memory_order_release);
	m_Running.store (false, std::memory_order_release);
	m_State.store (SupervisorWorkerState::Failed, std::memory_order_release);
	SetDiagnostic (detail);
	const WindowsWorkerFailureOutcome outcome { SupervisorWorkerState::Failed, true, generation, m_Policy.Restarts (),
		std::chrono::milliseconds { 0 }, WindowsWorkerFailureReason (kind) };
	PublishFailedOnce (outcome);
	std::cerr << "windows worker supervisor (" << m_Name << "): " << outcome.reason << ": " << detail << std::endl;
	return i2p::unexpected (std::move (detail));
}

void WindowsWorkerSupervisor::PublishFailedOnce (const WindowsWorkerFailureOutcome & outcome)
{
	// Terminal state is published once: a repeated failure of the same
	// generation must not turn into an unbounded stream of snapshots.
	if (m_FailedPublished) return;
	m_FailedPublished = true;
	PublishWindowsWorkerTransition (
		m_Status, m_Name, SupervisorWorkerState::Failed, outcome.generation, outcome.restarts, outcome.reason);
}

// Stop is idempotent and serialized by m_MonitorMutex. The stop flag
// and event are published before monitor join so a waiting slice wakes;
// the monitor thread is joined before lifecycle state is reset. The
// teardown order remains: advisory Shutdown frame, short graceful
// window with the channel still open, channel close, Job Object
// termination, bounded wait. The Job Object remains the authority; a
// worker that ignores the frame is terminated. After lifecycle
// ownership is acquired, child waits share one deadline. Kernel
// cancellation and reaping can outlast the wait budget when needed to
// retain the lifetime of an outstanding operation's storage.
bool WindowsWorkerSupervisor::Stop (uint32_t budgetMs)
{
	if (currentMonitorOwner == this)
	{
		// The monitor never calls Stop. Refuse a self-join and leave
		// state cleanup to an external owner.
		m_StopRequested.store (true, std::memory_order_release);
		SignalStopEvent ();
		return false;
	}

	m_StopRequested.store (true, std::memory_order_release);
	SignalStopEvent ();
	std::lock_guard<std::mutex> monitorLock (m_MonitorMutex);
	if (m_Monitor.joinable ())
	{
		if (m_Monitor.get_id () == std::this_thread::get_id ()) return false;
		m_Monitor.request_stop ();
		m_Monitor.join ();
		m_MonitorRunning.store (false, std::memory_order_release);
	}

	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	m_StopRequested.store (true, std::memory_order_release);
	SignalStopEvent ();

	const auto started = Clock::now ();
	const auto deadline = started + std::chrono::milliseconds (budgetMs);
	bool clean = true;

	// One bounded, advisory Shutdown frame. The worker may already be
	// gone; a failed send is not an error because the Job Object is the
	// authority.
	if (m_Channel && m_Channel->IsOpen ())
	{
		const auto sendDeadline
			= std::min (deadline, Clock::now () + std::chrono::milliseconds (WINDOWS_WORKER_SHUTDOWN_SEND_MS));
		if (Clock::now () < sendDeadline) (void)m_Channel->SendUntil ({ MessageType::Shutdown, 0, { } }, sendDeadline);
	}
	if (m_Worker)
	{
		// Graceful window: an authenticated worker normally leaves on the
		// Shutdown frame. The channel stays open for it, and the wait uses
		// the process handle (never the PID).
		const uint32_t remaining = RemainingBudgetMs (ElapsedMs (started), budgetMs);
		if (remaining > WINDOWS_WORKER_GRACEFUL_STOP_MS && m_Worker->process.IsValid ())
		{
			const auto gracefulDeadline
				= std::min (deadline, Clock::now () + std::chrono::milliseconds (WINDOWS_WORKER_GRACEFUL_STOP_MS));
			(void)m_Worker->WaitUntil (gracefulDeadline);
		}
	}
	if (m_Channel)
	{
		m_Channel->Close ();
		m_Channel.reset ();
	}
	if (m_Worker)
	{
		// Forced path: terminate the whole Job Object (no grandchild
		// survives), then reap and wait with what is left of the caller's
		// budget. Closing the job afterwards is the KILL_ON_JOB_CLOSE
		// backstop. A worker that already left is a clean stop even if the
		// forced reap reports nothing left to terminate.
		const bool alreadyExited
			= m_Worker->process.IsValid () && WaitForSingleObject (m_Worker->process.Native (), 0) == WAIT_OBJECT_0;
		if (m_Worker->job.IsValid ()) (void)TerminateJobObject (m_Worker->job.Native (), ERROR_PROCESS_ABORTED);
		if (!m_Worker->StopUntil (deadline) && !alreadyExited)
		{
			clean = false;
			std::cerr << "windows worker supervisor (" << m_Name
					  << "): worker did not leave within the stop budget; closing the Job Object" << std::endl;
		}
		m_Worker.reset ();
	}
	m_Server.reset ();
	m_LogFile.Reset ();
	m_RouterFiles.reset ();
	ResetStopEvent ();
	if (m_Container) m_Container.reset ();
	m_PipeName.clear ();
	m_ProcessId = 0;
	m_RestartPending = false;
	m_PendingGeneration = 0;
	m_Running.store (false, std::memory_order_release);
	return clean;
}

bool WindowsWorkerSupervisor::WriteRouterFile (uint8_t id, std::span<const uint8_t> bytes) noexcept
{
	return TransferRouterFile (id, bytes, { }, true).has_value ();
}

std::optional<size_t> WindowsWorkerSupervisor::ReadRouterFile (uint8_t id, std::span<uint8_t> output) noexcept
{
	return TransferRouterFile (id, { }, output, false);
}

std::optional<size_t> WindowsWorkerSupervisor::TransferRouterFile (
	uint8_t id, std::span<const uint8_t> input, std::span<uint8_t> output, bool write) noexcept
{
	try
	{
		if (m_Config.role != WindowsWorkerRole::Storage || !PumpOnce (0)) return std::nullopt;
		std::lock_guard lock (m_LifecycleMutex);
		if (StopRequested () || !IsRunning () || !m_RouterFiles || !m_Worker || !m_Channel || !m_Channel->IsOpen ()
			|| m_NextRouterRequest == UINT32_MAX)
			return std::nullopt;
		// On unwind, close admission before unlocking. A duplicated
		// child handle might already exist when allocation fails.
		auto revoke
			= i2p::modern::ScopeExit ([this] () noexcept { m_StopRequested.store (true, std::memory_order_release); });
		const auto exchange = [this] (const Message & request)
		{
			const auto deadline = Clock::now () + std::chrono::seconds (5);
			if (!m_Channel->SendUntil (request, deadline)) return false;
			auto reply = m_Channel->ReceiveUntil (deadline);
			return reply && *reply && (**reply).type == MessageType::RouterStorageReply
				&& (**reply).requestId == request.requestId && (**reply).payload.size () == 1
				&& (**reply).payload[0] == '\0' && Clock::now () < deadline && !StopRequested ();
		};
		const auto process = m_Worker->process.Native ();
		const auto next = ++m_NextRouterRequest;
		std::optional<size_t> result;
		if (!write)
			result = m_RouterFiles->Read (id, output, process, next, exchange);
		else if (m_RouterFiles->Commit (id, input, process, next, exchange))
			result = input.size ();
		if (result)
		{
			revoke.dismiss ();
			return result;
		}
		// Kill any unconsumed duplicates before releasing admission.
		(void)FailTerminal (WindowsWorkerFailureKind::Storage, m_Policy.Generation (), "router storage failed");
	}
	catch (...)
	{
		try
		{
			(void)Stop ();
		}
		catch (...)
		{
		}
	}
	return std::nullopt;
}

WindowsWorkerSupervisor::Delivery WindowsWorkerSupervisor::WriteLog (
	uint8_t level, int64_t timestamp, std::string_view text) noexcept
{
	auto result = Delivery::Rejected;
	try
	{
		if (m_Config.role == WindowsWorkerRole::Log && level <= 5 && PumpOnce (0))
		{
			// The bounded redactor also needs to know if input was lost.
			auto payload = EncodeLogRecord (level, timestamp, SanitizeLogText (RedactLogSecrets (text)));
			std::lock_guard lock (m_LifecycleMutex);
			if (!StopRequested () && IsRunning () && m_Channel && m_Channel->IsOpen () && m_LogBarrier != UINT32_MAX)
			{
				const auto deadline = Clock::now () + std::chrono::milliseconds (100);
				const auto barrier = ++m_LogBarrier;
				auto revoke = i2p::modern::ScopeExit (
					[this] () noexcept { m_StopRequested.store (true, std::memory_order_release); });
				result = Delivery::Unconfirmed;
				if (m_Channel->SendUntil ({ MessageType::LogRecord, 0, std::move (payload) }, deadline)
					&& m_Channel->SendUntil ({ MessageType::Ping, barrier, { } }, deadline))
				{
					auto reply = m_Channel->ReceiveUntil (deadline);
					if (reply && *reply && Clock::now () < deadline)
					{
						if (ConfirmsLog (**reply, barrier))
						{
							revoke.dismiss ();
							return Delivery::Confirmed;
						}
						if (CappedLog (**reply, barrier))
						{
							revoke.dismiss ();
							result = Delivery::Capped;
						}
					}
				}
				if (result != Delivery::Capped)
					(void)FailTerminal (
						WindowsWorkerFailureKind::LogDelivery, m_Policy.Generation (), "log write unconfirmed");
			}
		}
	}
	catch (...)
	{
		// Avoid recursive logging. Revoke a partially configured
		// replacement before another record can use its channel.
		try
		{
			(void)Stop ();
		}
		catch (...)
		{
		}
	}
	if (result == Delivery::Rejected || result == Delivery::Capped)
		m_LogDrops.fetch_add (1, std::memory_order_relaxed);
	return result;
}

i2p::expected<void, std::string> WindowsWorkerSupervisor::Send (const Message & message)
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (!m_Channel || !m_Channel->IsOpen ()) return i2p::unexpected ("windows worker channel is not open");
	return m_Channel->Send (message, WINDOWS_WORKER_SEND_TIMEOUT_MS);
}

i2p::expected<void, std::string> WindowsWorkerSupervisor::SendUntil (const Message & message, WindowsDeadline deadline)
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (!m_Channel || !m_Channel->IsOpen ()) return i2p::unexpected ("windows worker channel is not open");
	return m_Channel->SendUntil (message, deadline);
}

i2p::expected<std::optional<Message>, std::string> WindowsWorkerSupervisor::Receive (uint32_t timeoutMs)
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (!m_Channel || !m_Channel->IsOpen ()) return i2p::unexpected ("windows worker channel is not open");
	return m_Channel->Receive (timeoutMs);
}

i2p::expected<std::optional<Message>, std::string> WindowsWorkerSupervisor::ReceiveUntil (WindowsDeadline deadline)
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (!m_Channel || !m_Channel->IsOpen ()) return i2p::unexpected ("windows worker channel is not open");
	return m_Channel->ReceiveUntil (deadline);
}

void WindowsWorkerSupervisor::CloseChannel () noexcept
{
	try
	{
		std::lock_guard<std::mutex> lock (m_LifecycleMutex);
		if (m_Channel)
		{
			m_Channel->Close ();
			m_Channel.reset ();
		}
	}
	catch (...)
	{
		// The channel is already closed or unreachable; retirement proceeds
		// through Stop().
	}
}

std::optional<WindowsWorkerChannelSnapshot> WindowsWorkerSupervisor::ChannelSnapshot () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	if (!m_Channel) return std::nullopt;
	WindowsWorkerChannelSnapshot snapshot;
	snapshot.open = m_Channel->IsOpen ();
	snapshot.roleSet = m_Channel->RoleSet ();
	snapshot.coreSide = m_Channel->IsCoreSide ();
	snapshot.role = m_Channel->Role ();
	return snapshot;
}

uint32_t WindowsWorkerSupervisor::Generation () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	return m_Policy.Generation ();
}

uint32_t WindowsWorkerSupervisor::Restarts () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	return m_Policy.Restarts ();
}

WindowsWorkerRestartPolicy WindowsWorkerSupervisor::Policy () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	return m_Policy;
}

std::wstring WindowsWorkerSupervisor::PipeName () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	return m_PipeName;
}

DWORD WindowsWorkerSupervisor::WorkerProcessId () const
{
	std::lock_guard<std::mutex> lock (m_LifecycleMutex);
	return m_ProcessId;
}

void WindowsWorkerSupervisor::SetDiagnostic (std::string detail)
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	m_Diagnostic = std::move (detail);
}

std::string WindowsWorkerSupervisor::Diagnostic () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	return m_Diagnostic;
}

std::string WindowsWorkerSupervisor::JobDiagnostic () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	return m_JobDiagnostic;
}

}

#endif // _WIN32
