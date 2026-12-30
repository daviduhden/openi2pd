/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: WindowsSupervisor.
 *
 * Declares the production consumer of the Windows worker spawn
 * primitive: one supervisor object owns one worker role, creates the
 * per-generation listener, authenticates the spawned child, replaces it
 * under the shared LogWorkerRestartBudget and publishes the
 * platform-free SupervisorStatus snapshot. The restart classifier, the
 * status publisher, the failure classification and the stop budgets are
 * header-only and clock-injected, so the unit tests exercise the exact
 * production state machine without a live Windows service. The Win32
 * part is compiled only on Windows.
 */

#ifndef I2PD_PRIVSEP_WINDOWS_SUPERVISOR_H__
#define I2PD_PRIVSEP_WINDOWS_SUPERVISOR_H__

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>

#include "Supervisor.h"
// Both headers are self-guarded by _WIN32; including them here keeps
// every declaration inside the project namespace instead of nesting
// headers in it.
#include "WindowsIpc.h"
#include "WindowsIsolation.h"

namespace i2p::privsep
{
/*
 * Bounded budgets, all in milliseconds. These are local deadlines,
 * never wire values. `ACCEPT` bounds how long an authenticated child
 * may take to connect, `STOP` bounds the drain of one worker,
 * `SHUTDOWN_SEND` bounds the one advisory Shutdown frame, `POLL` bounds
 * one monitor slice and the two service values are the SCM wait hints.
 */
inline constexpr uint32_t WINDOWS_WORKER_ACCEPT_TIMEOUT_MS = 5000;
inline constexpr uint32_t WINDOWS_WORKER_SEND_TIMEOUT_MS = 5000;
inline constexpr uint32_t WINDOWS_WORKER_STOP_BUDGET_MS = 5000;
inline constexpr uint32_t WINDOWS_WORKER_SHUTDOWN_SEND_MS = 250;
/*
 * Graceful window after the Shutdown frame before the Job Object is
 * used. */
inline constexpr uint32_t WINDOWS_WORKER_GRACEFUL_STOP_MS = 1000;
inline constexpr uint32_t WINDOWS_WORKER_POLL_MS = 250;
inline constexpr uint32_t WINDOWS_SERVICE_START_WAIT_HINT_MS = 30000;
inline constexpr uint32_t WINDOWS_SERVICE_STOP_WAIT_HINT_MS = 30000;
inline constexpr uint32_t WINDOWS_SERVICE_DRAIN_BUDGET_MS = 30000;

/*
 * Time left inside a caller-supplied budget. A zero result means the
 * budget is spent: the caller may not perform another blocking step on
 * that budget.
 */
constexpr uint32_t RemainingBudgetMs (uint64_t elapsedMs, uint32_t budgetMs)
{
	return elapsedMs >= budgetMs ? 0 : budgetMs - static_cast<uint32_t> (elapsedMs);
}

/*
 * A pending SCM state must never be reported with a zero wait hint: the
 * SCM then applies its own short default timeout. Clamp to at least 1
 * ms.
 */
constexpr uint32_t NonZeroWaitHint (uint32_t requestedMs)
{
	return requestedMs == 0 ? 1 : requestedMs;
}

/*
 * Static, non-secret diagnostic for a supervisor that runs inside an
 * existing Job Object. `AssignProcessToJobObject` can fail inside a
 * restrictive parent job, so the topology is reported *before* the
 * spawn instead of guessing from the assignment error afterwards. Empty
 * when the process is not in a job.
 */
inline constexpr std::string_view WINDOWS_NESTED_JOB_DIAGNOSTIC
	= "the service process already belongs to a Job Object; a nested worker job can be rejected by a restrictive "
	  "parent job";

constexpr std::string_view NestedJobDiagnostic (bool insideJobObject)
{
	return insideJobObject ? WINDOWS_NESTED_JOB_DIAGNOSTIC : std::string_view { };
}

/*
 * Static, non-secret note for a worker Job Object created inside an
 * existing job hierarchy. A nested job may not set UI limits, so the
 * worker job is created without JobObjectBasicUIRestrictions; process
 * containment, KILL_ON_JOB_CLOSE and every resource limit are unchanged
 * and the spawn is never failed for this reduction.
 */
inline constexpr std::string_view WINDOWS_NESTED_JOB_UI_DIAGNOSTIC
	= "the worker Job Object is nested inside an existing job; its UI restrictions cannot be applied";

constexpr std::string_view NestedJobUiDiagnostic (bool uiRestrictionsApplied)
{
	return uiRestrictionsApplied ? std::string_view { } : WINDOWS_NESTED_JOB_UI_DIAGNOSTIC;
}

/* Why the current worker generation ended. */
enum class WindowsWorkerFailureKind : uint8_t
{
	/* Token, job-object or process creation failed. */
	Spawn,
	/* The process exists but job assignment or resume failed. */
	Assign,
	/* The spawned child never authenticated the pipe. */
	Accept,
	/* A failed fixed-file transaction invalidates both capabilities. */
	Storage,
	LogDelivery,
	/* The authenticated worker left. The only restartable kind. */
	Exit,
	/* The restart ladder is exhausted for this supervisor. */
	Budget
};

/*
 * Only a worker that was authenticated and then exited is replaced.
 * Setup failures are terminal for the current supervisor: respawning
 * would repeat the same failure and could mask a policy or identity
 * defect.
 */
constexpr bool IsTerminalWindowsWorkerFailure (WindowsWorkerFailureKind kind)
{
	return kind != WindowsWorkerFailureKind::Exit;
}

/*
 * Static text for the published supervisor reason. The detailed
 * diagnostic (which may contain a path) never reaches the snapshot.
 */
constexpr std::string_view WindowsWorkerFailureReason (WindowsWorkerFailureKind kind)
{
	switch (kind)
	{
	case WindowsWorkerFailureKind::Spawn: return "worker spawn failed";
	case WindowsWorkerFailureKind::Assign: return "worker job assignment failed";
	case WindowsWorkerFailureKind::Accept: return "worker authentication failed";
	case WindowsWorkerFailureKind::Storage: return "storage transaction failed";
	case WindowsWorkerFailureKind::LogDelivery: return "log write unconfirmed";
	case WindowsWorkerFailureKind::Exit: return "worker exited";
	case WindowsWorkerFailureKind::Budget: return "restart budget exhausted";
	}
	return "worker failure";
}

/*
 * Restart ladder of one supervised worker. It reuses the single
 * LogWorkerRestartBudget (250 ms doubling to 30 s, at most 8 restarts,
 * reset after 60 s of stable service) and owns the monotonic spawn
 * generation, so the delay schedule and the reported generation cannot
 * drift apart.
 * Every entry point takes the caller's `now`, which keeps the
 * progression deterministic in tests and identical in production.
 */
class WindowsWorkerRestartPolicy
{
public:
	using Clock = std::chrono::steady_clock;

	/* The worker of the current generation authenticated at @a now. */
	void NoteReady (Clock::time_point now) { m_Budget.NoteReady (now); }

	/* Start a new generation and return its 1-based number. */
	uint32_t BeginGeneration () { return ++m_Generation; }

	/*
	 * Account one authenticated worker exit; nullopt when the budget is
	 * spent. */
	std::optional<std::chrono::milliseconds> NoteExit (Clock::time_point now) { return m_Budget.NoteFailure (now); }

	/*
	 * Reset the ladder when the current worker served the stable
	 * period. */
	bool NoteStable (Clock::time_point now) { return m_Budget.NoteStable (now); }

	void Reset ()
	{
		m_Budget.Reset ();
		m_Generation = 0;
	}

	uint32_t Generation () const { return m_Generation; }
	uint32_t Restarts () const { return m_Budget.Restarts (); }
	bool Exhausted () const { return m_Budget.Exhausted (); }
	std::chrono::milliseconds NextDelay () const { return m_Budget.NextDelay (); }

private:
	LogWorkerRestartBudget m_Budget;
	uint32_t m_Generation = 0;
};

/* One decision of the restart classifier. */
struct WindowsWorkerFailureOutcome
{
	SupervisorWorkerState state = SupervisorWorkerState::Failed;
	/* Terminal failures are published as Failed and never respawned. */
	bool terminal = true;
	/*
	 * Generation to publish; the next one for a restart, the last for
	 * Failed. */
	uint32_t generation = 0;
	uint32_t restarts = 0;
	/*
	 * Bounded backoff before the next spawn; zero for a terminal
	 * failure. */
	std::chrono::milliseconds delay { 0 };
	/* Static reason, never derived from a payload, path or credential. */
	std::string_view reason;
};

/*
 * The single restart classifier. A restartable exit first offers the
 * stable reset, then charges the ladder, then allocates the next
 * generation. A spent budget becomes `Budget` (terminal). Setup
 * failures are terminal immediately and leave the generation untouched.
 */
inline WindowsWorkerFailureOutcome PlanWindowsWorkerFailure (
	WindowsWorkerRestartPolicy & policy, WindowsWorkerFailureKind kind, std::chrono::steady_clock::time_point now)
{
	WindowsWorkerFailureOutcome outcome;
	outcome.generation = policy.Generation ();
	outcome.restarts = policy.Restarts ();
	outcome.reason = WindowsWorkerFailureReason (kind);
	if (IsTerminalWindowsWorkerFailure (kind)) return outcome;

	// A worker that served STABLE_PERIOD forgets its earlier failures
	// first; this is the only path that leaves the terminal state.
	(void)policy.NoteStable (now);
	const auto delay = policy.NoteExit (now);
	if (!delay)
	{
		outcome.restarts = policy.Restarts ();
		outcome.reason = WindowsWorkerFailureReason (WindowsWorkerFailureKind::Budget);
		return outcome;
	}
	outcome.state = SupervisorWorkerState::Restarting;
	outcome.terminal = false;
	outcome.generation = policy.BeginGeneration ();
	outcome.restarts = policy.Restarts ();
	outcome.delay = *delay;
	return outcome;
}

/*
 * Publish one transition into a SupervisorStatus. This is the only
 * place that maps a state onto the snapshot writer, so the production
 * supervisor and the unit tests share one publisher. A repeated Failed
 * publication stays a single entry with a stable reason.
 */
inline void PublishWindowsWorkerTransition (SupervisorStatus & status, std::string_view worker,
	SupervisorWorkerState state, uint32_t generation, uint32_t restarts, std::string_view reason = { })
{
	switch (state)
	{
	case SupervisorWorkerState::Starting: status.NoteStarting (worker, generation, reason); return;
	case SupervisorWorkerState::Ready: status.NoteReady (worker, generation, restarts); return;
	case SupervisorWorkerState::Restarting: status.NoteRestarting (worker, generation, restarts, reason); return;
	case SupervisorWorkerState::Failed: status.NoteFailed (worker, generation, restarts, reason); return;
	}
}

#ifdef _WIN32

/*
 * A role needs the AppContainer identity when it holds external network
 * access or persistent writes: a restricted token alone is a privilege
 * reduction, not a network/filesystem boundary.
 */
inline bool WindowsRoleNeedsAppContainer (WindowsWorkerRole role)
{
	// The isolation table is the single authority; do not duplicate a
	// subset.
	return GetWindowsRoleIsolation (role).appContainer;
}

/*
 * Storage and log additionally need an explicitly delegated write
 * root. */
inline bool WindowsRoleNeedsWriteRoot (WindowsWorkerRole role)
{
	return GetWindowsRoleIsolation (role).persistentWrites;
}

/*
 * Stable snapshot name of a role; bounded to
 * SupervisorStatus::MAX_WORKER_NAME. */
constexpr std::string_view WindowsWorkerSupervisorName (WindowsWorkerRole role)
{
	switch (role)
	{
	case WindowsWorkerRole::Supervisor: return "windows-supervisor";
	case WindowsWorkerRole::Log: return "windows-log";
	case WindowsWorkerRole::Storage: return "windows-storage";
	case WindowsWorkerRole::Network: return "windows-network";
	case WindowsWorkerRole::Crypto: return "windows-crypto";
	case WindowsWorkerRole::Admin: return "windows-admin";
	case WindowsWorkerRole::ReseedVerifier: return "windows-reseed-verifier";
	}
	return "windows-worker";
}

struct WindowsWorkerSupervisorConfig
{
	/* Worker image; it is passed to CreateProcess as an absolute path. */
	std::wstring executable;
	WindowsWorkerRole role = WindowsWorkerRole::Admin;
	/*
	 * Delegated write root for a role that needs persistent writes. The
	 * log role uses the exact local file, never its parent directory.
	 * The supervisor refuses to start without an explicit target.
	 */
	std::wstring persistentWriteRoot;
	/* Test pipe name; empty selects a per-spawn random name. */
	std::wstring pipeName;
	uint32_t acceptTimeoutMs = WINDOWS_WORKER_ACCEPT_TIMEOUT_MS;
	uint32_t stopBudgetMs = WINDOWS_WORKER_STOP_BUDGET_MS;
	uint32_t pollIntervalMs = WINDOWS_WORKER_POLL_MS;
};

/*
 * Stable observation of the authenticated channel owned by a
 * supervisor. It never exposes the channel object or its lifetime.
 */
struct WindowsWorkerChannelSnapshot
{
	bool open = false;
	bool roleSet = false;
	bool coreSide = false;
	WindowsWorkerRole role = WindowsWorkerRole::Admin;
};

/*
 * Owns exactly one worker role for its lifetime: creates the listener
 * with the AppContainer SID of the role, spawns the child, accepts only
 * that child (PID, session, role and nonce) and exposes the
 * authenticated channel through serialized operation methods and
 * snapshots.
 * Lifecycle: `Start()` publishes Starting, authenticates generation 1
 * and publishes Ready. `RunMonitor()` or repeated `PumpOnce()` slices
 * replace an exited worker under the restart ladder, publishing
 * Restarting with the next generation, and publish Failed once when
 * the budget is spent or a setup step fails. `StartMonitor()` is the
 * opt-in background driver for daemon-owned supervisors; one-shot
 * callers such as the reseed verifier keep synchronous channel use and
 * never start it. The monitor pumps bounded slices and observes idle
 * worker death without waiting for traffic. `Stop()` signals and wakes
 * the monitor, joins its thread before resetting worker, channel,
 * container, pipe or name state, then sends the advisory Shutdown
 * frame, closes the channel, terminates the Job Object and waits
 * within the supplied budget; KILL_ON_JOB_CLOSE remains the backstop
 * if the wait expires.
 * Threading: status accessors are lock-free (atomics), while mutable
 * policy, channel and worker observations return lock-guarded
 * snapshots. Start/PumpOnce/RunMonitor/Stop/Send/SendUntil/Receive/
 * ReceiveUntil/CloseChannel, router-file, log and monitor operations
 * share one lifecycle mutex, so channel or worker state is never used
 * concurrently outside these guarded snapshots. Monitor start and join
 * are serialized by a separate monitor mutex; the lock order is monitor
 * mutex then lifecycle mutex. The monitor thread never takes the
 * monitor mutex and must never call Stop on itself. Stop waits for a
 * running slice, and a slice can be inside the accept of a replacement
 * generation or a bounded worker release, so the caller's budget starts
 * after that wait and should be sized above one slice. The type posts
 * no callback; its owned monitor thread captures `this` only until
 * Stop() or the destructor joins it, so no completion can outlive the
 * object. The caller must not invoke methods concurrently with
 * destruction; the destructor stops and joins the monitor through the
 * same path.
 */
class WindowsWorkerSupervisor
{
public:
	using Clock = std::chrono::steady_clock;

	WindowsWorkerSupervisor (std::string workerName, WindowsWorkerSupervisorConfig config,
		SupervisorStatus & status = GetSupervisorStatus ());
	~WindowsWorkerSupervisor ();

	WindowsWorkerSupervisor (const WindowsWorkerSupervisor &) = delete;
	WindowsWorkerSupervisor & operator= (const WindowsWorkerSupervisor &) = delete;

	/*
	 * Validate the role policy and identity, create the stop event, then
	 * spawn and authenticate generation 1. Any failure is terminal and
	 * published. Single-use: a second call, or a call after Stop(),
	 * returns a typed error without changing state or the live worker.
	 */
	i2p::expected<void, std::string> Start ();

	/*
	 * Start the opt-in background monitor thread. Single-use, so a
	 * duplicate call is refused. Requires a successful Start and a
	 * supervisor that is neither stopped nor terminal. The thread pumps
	 * bounded slices and restarts an exited worker without traffic.
	 */
	i2p::expected<void, std::string> StartMonitor ();
	bool IsMonitorRunning () const noexcept { return m_MonitorRunning.load (std::memory_order_acquire); }

	/*
	 * Drain until Stop() or a terminal failure. Bounded by
	 * pollIntervalMs. Synchronous callers keep exclusive channel use and
	 * do not call StartMonitor concurrently. */
	void RunMonitor ();

	/*
	 * One monitor slice: honour a pending backoff, spawn when due, or wait
	 * for the worker to exit. Returns false once the supervisor is
	 * terminal.
	 */
	bool PumpOnce (uint32_t maxWaitMs);

	/*
	 * Lock-guarded observation of the current channel identity, or
	 * nullopt when no generation owns a channel. Never exposes a raw
	 * channel pointer that Stop/ReleaseWorker could invalidate.
	 */
	std::optional<WindowsWorkerChannelSnapshot> ChannelSnapshot () const;

	/// Serialize one fixed-file transaction with worker retirement.
	/// Consume the input before returning, without replay or fallback.
	bool WriteRouterFile (uint8_t id, std::span<const uint8_t> bytes) noexcept;
	/// Synchronous read, or size query for an empty output span.
	/// Zero means absent. Never retry a failed transaction.
	std::optional<size_t> ReadRouterFile (uint8_t id, std::span<uint8_t> output) noexcept;

	enum class Delivery
	{
		Rejected,
		Capped,
		Unconfirmed,
		Confirmed
	};

	/// Each batch contains one record. The same worker must process
	/// its ordered barrier before the absolute deadline. An uncertain
	/// record must never be resubmitted.
	Delivery WriteLog (uint8_t level, int64_t timestamp, std::string_view text) noexcept;

	static bool ConfirmsLog (const Message & reply, uint32_t barrier) noexcept
	{
		return barrier > 2 && reply.type == MessageType::Pong && reply.requestId == barrier && reply.payload.empty ();
	}

	static bool CappedLog (const Message & reply, uint32_t barrier) noexcept
	{
		if (barrier <= 2 || reply.type != MessageType::Error || reply.requestId != barrier) return false;
		const auto decoded = DecodeError (reply.payload);
		return decoded && std::get<0> (*decoded) == MessageType::LogRecord
			&& std::get<1> (*decoded) == ErrorCode::Busy;
	}
	uint64_t LogDrops () const noexcept { return m_LogDrops.load (std::memory_order_relaxed); }

	/*
	 * Serialized channel operations. A stopped, terminal or channel-less
	 * supervisor returns a typed error without touching a retired
	 * channel.
	 */
	i2p::expected<void, std::string> Send (const Message & message);
	i2p::expected<void, std::string> SendUntil (const Message & message, WindowsDeadline deadline);
	i2p::expected<std::optional<Message>, std::string> Receive (uint32_t timeoutMs);
	i2p::expected<std::optional<Message>, std::string> ReceiveUntil (WindowsDeadline deadline);
	/* Close the current channel without terminating its worker. */
	void CloseChannel () noexcept;

	/* Stop with the caller's budget; idempotent. */
	bool Stop (uint32_t budgetMs);
	bool Stop () { return Stop (m_Config.stopBudgetMs); }

	bool IsRunning () const { return m_Running.load (std::memory_order_acquire); }
	bool IsTerminal () const { return m_Terminal.load (std::memory_order_acquire); }
	bool StopRequested () const { return m_StopRequested.load (std::memory_order_acquire); }
	SupervisorWorkerState State () const { return m_State.load (std::memory_order_acquire); }
	uint32_t Generation () const;
	uint32_t Restarts () const;
	/*
	 * Lock-guarded copy; not a destructor barrier: the caller must stop
	 * before dropping the supervisor.
	 */
	WindowsWorkerRestartPolicy Policy () const;
	const std::string & Name () const { return m_Name; }
	/*
	 * Copy of the pipe name of the current generation. It is cleared
	 * together with the worker, so an empty value means no generation
	 * owns a listener (a failed spawn, a released generation or a
	 * completed stop).
	 */
	std::wstring PipeName () const;
	DWORD WorkerProcessId () const;
	bool IsInsideJobObject () const { return m_InsideJob; }

	/*
	 * Copy of the last diagnostic (may contain a path; never a secret
	 * operand). */
	std::string Diagnostic () const;
	/* Nested-job diagnostic of this process, empty when not in a job. */
	std::string JobDiagnostic () const;

private:
	std::optional<size_t> TransferRouterFile (
		uint8_t id, std::span<const uint8_t> input, std::span<uint8_t> output, bool write) noexcept;
	/*
	 * The generation helpers below require m_LifecycleMutex to be held.
	 */
	void RunMonitorThread (std::stop_token token);
	void SignalStopEvent () noexcept;
	void ResetStopEvent () noexcept;
	i2p::expected<void, std::string> SpawnGeneration (uint32_t generation);
	void HandleWorkerExit ();
	/*
	 * Publish Failed once, remember the diagnostic, release every
	 * handle. */
	i2p::expected<void, std::string> FailTerminal (
		WindowsWorkerFailureKind kind, uint32_t generation, std::string detail);
	/* Terminal publication is idempotent for the supervisor lifetime. */
	void PublishFailedOnce (const WindowsWorkerFailureOutcome & outcome);
	/*
	 * Close the channel, terminate the Job Object and wait before
	 * returning. */
	void ReleaseWorker (uint32_t budgetMs = WINDOWS_WORKER_STOP_BUDGET_MS);
	void SetDiagnostic (std::string detail);

	std::string m_Name;
	WindowsWorkerSupervisorConfig m_Config;
	SupervisorStatus & m_Status;
	WindowsWorkerRestartPolicy m_Policy;

	std::atomic<bool> m_StopRequested { false };
	std::atomic<bool> m_Terminal { false };
	std::atomic<bool> m_Running { false };
	std::atomic<SupervisorWorkerState> m_State { SupervisorWorkerState::Starting };

	std::optional<WindowsAppContainer> m_Container;
	std::optional<WindowsServer> m_Server;
	std::unique_ptr<WindowsWorkerProcess> m_Worker;
	std::unique_ptr<WindowsChannel> m_Channel;
	std::atomic<uint64_t> m_LogDrops { 0 };
	uint32_t m_LogBarrier = 2;
	WindowsHandle m_LogFile;
	std::optional<WindowsRouterStorage> m_RouterFiles;
	uint32_t m_NextRouterRequest = 0;
	WindowsHandle m_StopEvent;
	DWORD m_ProcessId = 0;
	std::wstring m_PipeName;
	bool m_InsideJob = false;

	Clock::time_point m_RestartDue { };
	uint32_t m_PendingGeneration = 0;
	bool m_RestartPending = false;
	/*
	 * A Failed snapshot is published at most once per supervisor
	 * lifetime. */
	bool m_FailedPublished = false;
	/* Start is single-use and serialized by the lifecycle mutex. */
	bool m_StartAttempted = false;

	mutable std::mutex m_Mutex;
	std::string m_Diagnostic;
	std::string m_JobDiagnostic;
	/*
	 * Serialises the generation state between start, the monitor, channel
	 * operations and a control stop. */
	mutable std::mutex m_LifecycleMutex;
	/*
	 * Serializes monitor thread start and join. Lock order is
	 * m_MonitorMutex before m_LifecycleMutex; the monitor thread never
	 * takes m_MonitorMutex.
	 */
	mutable std::mutex m_MonitorMutex;
	std::jthread m_Monitor;
	std::atomic<bool> m_MonitorRunning { false };
	/*
	 * Guards SignalStopEvent against a concurrent reset under
	 * m_LifecycleMutex. All resets happen under m_LifecycleMutex; a
	 * signal may run before Stop acquires it.
	 */
	mutable std::mutex m_StopEventMutex;
};

/* Dynamic Job Object topology probe used by the spawn preflight. */
bool IsCurrentProcessInJobObject ();

#endif // _WIN32

}

#endif
