/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Worker.
 *
 * Declares the child-process owner used by the core and supervisor,
 * with bounded spawn/reap, optional pidfd tracking and channel
 * ownership. Also declares the log-worker and supervisor spawn helpers,
 * the frozen executable path, the one-way process-creation barrier and
 * the per-spawn identity handshake that binds the exec'ed role and its
 * uid/gid to the process that forked it.
 *
 */

#ifndef I2PD_PRIVSEP_WORKER_H__
#define I2PD_PRIVSEP_WORKER_H__

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#ifndef _WIN32
#include <sys/types.h>
#endif
#include <vector>

#include "Channel.h"

#ifndef _WIN32
#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <type_traits>
#include <utility>
#include <sys/stat.h>
#include <cerrno>
#include <chrono>
#include <limits>
#include <poll.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#endif

namespace i2p::privsep
{
struct ChildStopBudget;
#ifdef _WIN32
// Windows has no POSIX pid_t. ChildProcess is a POSIX only spawn owner;
// the alias keeps this public header parseable for the Windows daemon,
// which includes it for the shared worker-identity declarations but
// never adopts a POSIX child.
using worker_pid_t = int;
#else
using worker_pid_t = pid_t;
#endif

/*
 * Worker roles as an enumerated identity. The spawner declares the role
 * both on the command line and in the identity hello written to the
 * child's descriptor 5; RunWorker refuses a process whose argv role and
 * hello role do not agree, so a hand-started executable cannot select a
 * role by itself.
 */
enum class WorkerRole : uint8_t
{
	Log = 1,
	Supervisor = 2,
	RouterStorage = 3,
	RouterStorageInherited = 4,
	TorrentStorage = 5,
	TorrentStorageInherited = 6,
	TorrentStorageSupervisor = 7,
	DataStorage = 8,
	DataStorageInherited = 9,
	Network = 10,
	RouterSigner = 11,
	ReseedVerifier = 12
};

const char * WorkerRoleName (WorkerRole role);

/// Check the host policy before socket creation and again in the
/// exec'ed image. On FreeBSD the parent must own the child throughout
/// its lifetime and bind the sole directory before capability mode.
constexpr bool PermitsUnixWorker ([[maybe_unused]] WorkerRole role, [[maybe_unused]] bool detached) noexcept
{
#if defined(__FreeBSD__)
	return !detached && (role == WorkerRole::RouterStorageInherited || role == WorkerRole::DataStorageInherited);
#elif defined(__OpenBSD__) || (defined(__linux__) && !defined(__ANDROID__))
	// The production dispatch table checks individual role capabilities.
	return true;
#else
	return false;
#endif
}

/*
 * True for roles that receive an inherited storage root at descriptor
 * 4. A role outside this set must never be spawned with a root fd, and
 * every role in it must receive one; the spawn helper enforces both
 * directions.
 */
bool WorkerRoleTakesInheritedRoot (WorkerRole role);
/*
 * True for roles whose spawn child attempts an optional empty network
 * namespace on Linux while it is still privileged, before the
 * capability drop, and whose role policy expects that namespace.
 * Supervisor is intentionally included here because
 * ApplyLinuxSupervisorSandbox runs after exec has already dropped
 * capabilities; its own namespace retry is only a best-effort fallback.
 * Exposed beside WorkerRoleTakesInheritedRoot so production and
 * regression tests share one role table without a test-only override.
 */
bool WorkerRoleWantsNetworkNamespace (WorkerRole role);
std::optional<WorkerRole> WorkerRoleFromName (std::string_view name);

inline constexpr size_t WORKER_HELLO_NONCE_SIZE = 16;
/* A big-endian 32-bit uid followed by a big-endian 32-bit gid. */
inline constexpr size_t WORKER_HELLO_IDENTITY_SIZE = 8;
/*
 * One role byte, the 16-byte nonce and the identity of the process that
 * will serve the channel: `[role u8 | nonce 16 | uid u32 BE | gid u32
 * BE]`, a fixed 25-byte record. The uid/gid are written by the forked
 * child after its credential drop, so the exec'ed worker can prove both
 * the spawner and the identity it was started with.
 */
inline constexpr size_t WORKER_HELLO_SIZE = 1 + WORKER_HELLO_NONCE_SIZE + WORKER_HELLO_IDENTITY_SIZE;

/*
 * Decoded spawn identity: the role and the identity the worker must
 * have. */
struct WorkerHelloRecord
{
	WorkerRole role = WorkerRole::Log;
	uint32_t uid = 0;
	uint32_t gid = 0;
};

/*
 * Build the hello record for one spawn from an explicit nonce and
 * identity.
 * Returns nullopt for an unknown role, a zero nonce, a nonce of the
 * wrong size or uid 0: a predictable or partial nonce would make the
 * handshake worthless, and a uid-0 record must never be produced.
 */
std::optional<std::vector<uint8_t>> EncodeWorkerHello (
	WorkerRole role, std::span<const uint8_t> nonce, uint32_t uid, uint32_t gid);
/*
 * Validate a complete hello record. Requires exactly WORKER_HELLO_SIZE
 * bytes, a known role id, a non-zero nonce and a non-zero uid. Errors
 * never contain the nonce.
 */
std::optional<WorkerHelloRecord> DecodeWorkerHello (std::span<const uint8_t> hello);
/*
 * Generate a fresh 16-byte nonce from the platform CSPRNG and build the
 * hello for an explicit identity. Fails closed (nullopt) when the
 * provider cannot supply randomness.
 */
std::optional<std::vector<uint8_t>> CreateWorkerHello (WorkerRole role, uint32_t uid, uint32_t gid);
/*
 * Read, validate and consume the hello from @a fd, then close it.
 *
 * Reads are nonblocking and share one five-second steady deadline,
 * including partial records and interrupted polls.
 *
 * Exactly WORKER_HELLO_SIZE bytes are read and one further byte is
 * peeked with a non-blocking read: a missing descriptor, an empty/short
 * record, a second or duplicated record (one extra byte, or a writer
 * that is still open), an unknown role, uid 0 or gid 0 all return nullopt. The
 * nonce is never logged, formatted or retained.
 */
std::optional<WorkerHelloRecord> ReadWorkerHello (int fd);

#ifndef _WIN32
/*
 * Close inherited standard descriptors that are sockets. A foreground
 * service or socket-activated wrapper can otherwise hand the
 * log/supervisor worker a live network descriptor that seccomp/Landlock
 * will not revoke.
 */
inline void SanitizeInheritedStdio ()
{
	for (int fd = 0; fd <= 2; ++fd)
	{
		struct stat status { };
		if (::fstat (fd, &status) == 0 && S_ISSOCK (status.st_mode)) ::close (fd);
	}
}

/*
 * Rebind descriptors 0, 1 and 2 to /dev/null.
 *
 * A worker must never write to the operator's terminal, a
 * service-manager log pipe or a socket-activation descriptor it merely
 * inherited, and it must not read the operator's stdin. /dev/null is
 * opened once and duplicated onto each differing descriptor. The
 * worker contract preserves only descriptors 0..5; foreign descriptors
 * at and above 6 are closed with close_range/closefrom (or a bounded
 * close loop fallback) so a manually started or inherited worker cannot
 * carry sockets or writable files past startup. Returns false when
 * /dev/null cannot be opened or duplicated; callers must treat that as
 * fatal instead of continuing with the inherited descriptors.
 */
bool PinStandardDescriptors ();

/*
 * Outcome of one bounded wait/reap observation.
 *
 * TimedOut: the deadline expired while the process was still live.
 * Reaped: waitpid() returned the child pid, or waitpid() reported ECHILD
 * and a pidfd proved the process exited (the status was consumed
 * elsewhere, so no further reap is needed).
 * WaitAuthorityLost: waitpid() reported ECHILD and no pidfd exit
 * confirmation was available. ECHILD only says this process has no wait
 * authority for the PID (for example it was reparented or reaped
 * elsewhere); it does not prove exit, and the numeric PID may already be
 * reused. Callers must not signal it or clear retained ownership as a
 * confirmed reap.
 */
enum class ChildWaitResult : uint8_t
{
	TimedOut = 0,
	Reaped = 1,
	WaitAuthorityLost = 2
};

namespace detail
{
	/*
	 * Nonblocking pidfd exit probe: true only for a terminal pidfd event,
	 * never for a live process or an invalid descriptor. */
	inline bool PidFdReportsExit (int pidFd) noexcept
	{
		if (pidFd < 0) return false;
		pollfd probe { pidFd, POLLIN, 0 };
		int result;
		do result = ::poll (&probe, 1, 0);
		while (result < 0 && errno == EINTR);
		if (result <= 0 || (probe.revents & POLLNVAL)) return false;
		return (probe.revents & (POLLIN | POLLERR | POLLHUP)) != 0;
	}
}

/*
 * Poll for child exit against one absolute steady-clock deadline.
 * Scheduler and kernel stalls can delay return; reaping is nonblocking.
 *
 * @param pid child process id; a non-positive value is treated as
 *        already reaped so the function returns Reaped at once.
 * @param pidFd an optional pidfd for @a pid, or -1 when pidfd_open is
 *        unavailable. When present it is polled for exit before falling
 *        back to WNOHANG and is the only safe way to confirm exit after
 *        ECHILD. The caller owns and closes the descriptor.
 * @param deadline absolute steady-clock cutoff. An expired cutoff still
 *        allows one non-blocking reap attempt.
 * @param waitAuthorityLost skip waitpid after a prior ECHILD and rely
 *        only on pidfd exit confirmation.
 * @return Reaped when the child status was consumed or a pidfd confirmed
 *         exit, WaitAuthorityLost on ECHILD without confirmation,
 *         TimedOut otherwise.
 * This is deliberately header-inline so the bounded-reap regression can
 * use the production logic without linking the daemon-only Worker.cpp.
 * A task in uninterruptible sleep (D state) can exceed any deadline;
 * callers must treat TimedOut as "not reaped yet" and retry later rather
 * than block. A WaitAuthorityLost caller must retain unsignalled
 * ownership until a verified exit is available.
 */
inline ChildWaitResult WaitForChildExitResult (
	pid_t pid, int pidFd, std::chrono::steady_clock::time_point deadline, bool waitAuthorityLost = false) noexcept
{
	if (pid <= 0) return ChildWaitResult::Reaped;
	bool usePidFd = pidFd >= 0;
	bool lostWaitAuthority = waitAuthorityLost;
	while (true)
	{
		if (lostWaitAuthority)
		{
			if (!usePidFd) return ChildWaitResult::WaitAuthorityLost;
			if (detail::PidFdReportsExit (pidFd)) return ChildWaitResult::Reaped;
		}
		else
		{
			int status = 0;
			pid_t result;
			do result = ::waitpid (pid, &status, WNOHANG);
			while (result < 0 && errno == EINTR && std::chrono::steady_clock::now () < deadline);
			if (result == pid) return ChildWaitResult::Reaped;
			if (result < 0 && errno == ECHILD)
			{
				// ECHILD is loss of wait authority, not proof that the
				// process exited. A live pidfd still bound to the process
				// can confirm actual exit; without one neither waiting nor
				// signalling is safe because the numeric PID may already be
				// reused. Never call waitpid on that PID again afterwards.
				lostWaitAuthority = true;
				if (!usePidFd) return ChildWaitResult::WaitAuthorityLost;
				if (detail::PidFdReportsExit (pidFd)) return ChildWaitResult::Reaped;
			}
		}

		const auto now = std::chrono::steady_clock::now ();
		if (now >= deadline) return lostWaitAuthority ? ChildWaitResult::WaitAuthorityLost : ChildWaitResult::TimedOut;
		const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count ();

		if (usePidFd)
		{
			pollfd pfd { pidFd, POLLIN, 0 };
			const int waitMs = static_cast<int> (
				std::min<int64_t> (std::max<int64_t> (remainingMs, 1), std::numeric_limits<int>::max ()));
			const int polled = ::poll (&pfd, 1, waitMs);
			// Recompute remaining time after interruption, never repeat
			// poll with the previous full relative timeout.
			if (polled < 0 && errno == EINTR) continue;
			if (polled > 0)
			{
				if (pfd.revents & POLLNVAL)
					usePidFd = false; // keep the caller's descriptor, fall back below
				else if (pfd.revents & (POLLIN | POLLERR | POLLHUP))
				{
					if (lostWaitAuthority) return ChildWaitResult::Reaped;
					continue; // exit (or terminal condition): loop and reap
				}
			}
			else if (polled == 0)
				continue; // deadline reached at the loop head
		}
		if (lostWaitAuthority) return ChildWaitResult::WaitAuthorityLost;
		// poll's empty set is a bounded, allocation-free pause. Recompute
		// the absolute budget after interruption rather than sleeping again.
		(void)::poll (nullptr, 0, static_cast<int> (std::min<int64_t> (std::max<int64_t> (remainingMs, 1), 20)));
	}
}

/*
 * Bounded compatibility wrapper: true only for a confirmed reap, false
 * on timeout or lost wait authority. */
inline bool WaitForChildExitUntil (pid_t pid, int pidFd, std::chrono::steady_clock::time_point deadline) noexcept
{
	return WaitForChildExitResult (pid, pidFd, deadline) == ChildWaitResult::Reaped;
}

/* Relative-time convenience wrapper; owners of phases use Until. */
inline bool WaitForChildExitBounded (pid_t pid, int pidFd, int timeoutMs) noexcept
{
	return WaitForChildExitUntil (
		pid, pidFd, std::chrono::steady_clock::now () + std::chrono::milliseconds (std::max (timeoutMs, 0)));
}
#endif

#ifndef _WIN32
namespace detail
{
	/**
 * Fixed ownership slots reserved before fork and retained after bounded
 * stop. Only the owner of a Reserved slot may publish its child. Drain
 * claims each retired slot before inspecting its metadata; callbacks may
 * only reap/close, never signal a PID or block. No operation allocates.
 */
	template <size_t Capacity> class ChildRetirementRegistry
	{
	public:
		static constexpr size_t NO_SLOT = Capacity;
		std::optional<size_t> Reserve () noexcept
		{
			for (size_t i = 0; i < Capacity; ++i)
			{
				auto expected = State::Free;
				if (m_Slots[i].state.compare_exchange_strong (
						expected, State::Reserved, std::memory_order_acquire, std::memory_order_relaxed))
					return i;
			}
			return std::nullopt;
		}
		void Release (size_t index) noexcept
		{
			if (index >= Capacity) return;
			auto expected = State::Reserved;
			(void)m_Slots[index].state.compare_exchange_strong (
				expected, State::Free, std::memory_order_release, std::memory_order_relaxed);
		}
		void Retire (size_t index, worker_pid_t pid, int pidFd, bool waitAuthorityLost = false) noexcept
		{
			// A live child always owns its pre-fork reservation. Violating
			// that internal invariant must not silently lose reap authority.
			if (index >= Capacity || pid <= 0) std::terminate ();
			auto expected = State::Reserved;
			if (!m_Slots[index].state.compare_exchange_strong (
					expected, State::Publishing, std::memory_order_relaxed, std::memory_order_relaxed))
				std::terminate ();
			auto & slot = m_Slots[index];
			slot.pid = pid;
			slot.pidFd = pidFd;
			slot.waitAuthorityLost = waitAuthorityLost;
			slot.state.store (State::Retired, std::memory_order_release);
		}
		template <typename Probe, typename Close>
			requires (std::is_nothrow_invocable_r_v<bool, Probe &, worker_pid_t, int>
						 || std::is_nothrow_invocable_r_v<bool, Probe &, worker_pid_t, int, bool &>)
			&& std::is_nothrow_invocable_v<Close &, int>
		size_t Drain (Probe && probe, Close && close) noexcept
		{
			size_t reaped = 0;
			for (auto & slot : m_Slots)
			{
				auto expected = State::Retired;
				if (!slot.state.compare_exchange_strong (
						expected, State::Draining, std::memory_order_acquire, std::memory_order_relaxed))
					continue;
				bool exited;
				if constexpr (std::is_nothrow_invocable_r_v<bool, Probe &, worker_pid_t, int, bool &>)
					exited = probe (slot.pid, slot.pidFd, slot.waitAuthorityLost);
				else
					exited = probe (slot.pid, slot.pidFd);
				if (exited)
				{
					if (slot.pidFd >= 0) close (slot.pidFd);
					slot.pid = -1;
					slot.pidFd = -1;
					slot.waitAuthorityLost = false;
					slot.state.store (State::Free, std::memory_order_release);
					++reaped;
				}
				else
					slot.state.store (State::Retired, std::memory_order_release);
			}
			return reaped;
		}

	private:
		enum class State : uint8_t
		{
			Free,
			Reserved,
			Publishing,
			Retired,
			Draining
		};
		struct Slot
		{
			std::atomic<State> state { State::Free };
			worker_pid_t pid = -1;
			int pidFd = -1;
			bool waitAuthorityLost = false;
		};
		std::array<Slot, Capacity> m_Slots { };
	};
}

/*
 * Reap each retired child at most once, without waiting or signalling.
 * A waitpid ECHILD result is not exit proof: a pidfd terminal event may
 * confirm exit, otherwise the slot stays retired until a verified exit
 * is available. A child with lost wait authority is never signalled or
 * reported as reaped.
 */
size_t DrainRetiredChildren () noexcept;
#endif

class ChildProcess
{
public:
	ChildProcess () = default;
	~ChildProcess ();
	ChildProcess (ChildProcess && other) noexcept;
	ChildProcess & operator= (ChildProcess && other) noexcept;
	ChildProcess (const ChildProcess &) = delete;
	ChildProcess & operator= (const ChildProcess &) = delete;

#ifndef _WIN32
	static constexpr size_t MAX_OWNED_CHILDREN = 64;
	/**
	 * Move-only pre-fork ownership reservation. Destruction releases an
	 * unused slot without allocating or touching a child process.
	 */
	class Admission
	{
	public:
		~Admission ();
		Admission (Admission && other) noexcept;
		Admission & operator= (Admission && other) noexcept;
		Admission (const Admission &) = delete;
		Admission & operator= (const Admission &) = delete;

	private:
		friend class ChildProcess;
		explicit Admission (size_t slot) noexcept
			: m_Slot (slot)
		{
		}
		void Release () noexcept;
		size_t m_Slot;
	};
	/// Reserve before fork; refusal means no child may be created.
	/// The MAX_OWNED_CHILDREN registry is the process-wide admission
	/// bound; spawn helpers reserve before allocating the nonce, channel
	/// pair or inherited-root duplicate.
	static std::optional<Admission> Reserve () noexcept;
	/// Adopt a positive child using its still-valid pre-fork admission.
	/// No allocation or fallible initialization follows child creation.
	static ChildProcess Adopt (Admission && admission, worker_pid_t pid, Channel channel) noexcept;
	/// Own IPC for a detached process whose reaping belongs to init.
	static ChildProcess AdoptChannel (Channel channel) noexcept;
	/*
	 * Wait/reap this owned child until one absolute deadline. Returns
	 * true only for a confirmed reap; ECHILD without pidfd confirmation
	 * sets HasLostWaitAuthority() and retains the PID and reservation. */
	bool WaitForExitUntil (std::chrono::steady_clock::time_point deadline) noexcept;
#endif

	bool IsRunning ();
	/*
	 * Stop and reap the child within a bounded time.
	 *
	 * Advisory send, graceful exit, TERM and KILL reaping share one
	 * timeout budget. Nonpositive values use the two-second default.
	 * Up to 500 ms is reserved for each escalation phase, rather than
	 * adding new waits after the graceful period expires.
	 *
	 * After SIGTERM/SIGKILL the wait is still bounded by an absolute
	 * deadline (pidfd or WNOHANG polling); it never performs an unbounded
	 * waitpid(). A task stuck in uninterruptible sleep (D state) cannot
	 * run its exit path even after SIGKILL, so blocking until the kernel
	 * schedules it could stall the daemon indefinitely. In that case the
	 * PID and pidfd are retained and a later Stop()/IsRunning() retries
	 * the non-blocking reap. A running or unreaped child retains its PID.
	 * Destruction or replacement transfers that ownership into a reserved
	 * process-local retirement slot for later nonblocking reaping.
	 *
	 * If waitpid reports ECHILD without a pidfd exit confirmation, wait
	 * authority is lost: the PID and reservation stay retained, Stop()
	 * does not signal a possibly reused numeric PID, and IsRunning()
	 * does not report the child dead without observing exit.
	 */
	void Stop (int timeoutMs = 2000);
	/*
	 * Close this IPC owner without signalling. A positive child remains
	 * owned by the process-local retirement registry until reaped; this
	 * is not a transfer of waitpid authority to a second owner. Detached
	 * channel-only owners have no child reservation to retain.
	 */
	void Disown ()
	{
		m_Channel.Close ();
#ifndef _WIN32
		if (m_Pid > 0)
		{
			RetireUnreaped ();
			return;
		}
#endif
		ClosePidFd ();
		m_Pid = -1;
		m_WaitAuthorityLost = false;
#ifndef _WIN32
		ReleaseAdmission ();
#endif
	}

	worker_pid_t Pid () const { return m_Pid; }
	Channel & ChannelFd () { return m_Channel; }
	/*
	 * True once waitpid reported ECHILD without a pidfd exit
	 * confirmation. The PID and admission reservation remain retained
	 * and Stop() will not signal a possibly reused numeric PID. */
	bool HasLostWaitAuthority () const { return m_WaitAuthorityLost; }

private:
	friend i2p::expected<ChildProcess, std::string> SpawnLogWorker (std::string_view executable);
	/*
	 * Reap without blocking. Returns true only when the child no longer
	 * exists (WaitForChildExitResult() == Reaped). ECHILD without a
	 * pidfd confirmation marks lost wait authority and retains ownership
	 * instead of reporting a reap. */
	bool ReapNoHang ();
#ifndef _WIN32
	void StopWithoutNotification (int timeoutMs) noexcept;
	void StopChild (const ChildStopBudget & budget) noexcept;
	void RetireUnreaped () noexcept;
	void ReleaseAdmission () noexcept;
	size_t m_Admission = MAX_OWNED_CHILDREN;
#endif
	void ClosePidFd ();
	worker_pid_t m_Pid = -1;
	int m_PidFd = -1;
	/*
	 * Set when waitpid lost authority for m_Pid. The PID and pidfd
	 * remain owned but must never be signalled by numeric PID. */
	bool m_WaitAuthorityLost = false;
	Channel m_Channel;
};

/*
 * Spawn a log worker. On OpenBSD the supervisor resolves the executable
 * path before applying its own pledge policy and passes it here, so the
 * supervisor does not need rpath after the sandbox is installed.
 */
i2p::expected<ChildProcess, std::string> SpawnLogWorker (std::string_view executable = { });
/*
 * Spawn the supervisor process that owns the log worker.
 *
 * The child is bound to a fresh CSPRNG nonce over descriptor 5 and
 * drops to the configured service identity before execve; the caller
 * keeps the channel end and must Reattach/Configure it with a LogSink.
 * On OpenBSD this must run before the core's runtime pledge drops exec;
 * `proc` is kept only when an owned supervisor or verifier must be
 * reaped.
 */
i2p::expected<ChildProcess, std::string> SpawnSupervisor ();
/*
 * Spawn one worker role with no inherited storage root.
 *
 * Descriptor contract for the exec'ed child: 3 = control channel, 5 =
 * one-shot identity record, 0/1/2 pinned to /dev/null, 4 closed. The
 * caller receives the parent endpoint with a peer expectation of the
 * configured uid/gid and this child's pid. Fails closed when process
 * creation has been forbidden, when the worker identity is unresolved
 * (uid 0 or gid 0), when the frozen executable is not usable, or when the CSPRNG
 * fails.
 * @param role role name accepted by WorkerRoleFromName; it must not
 * require an inherited root.
 * @param executableOverride empty to use the frozen ExecutablePath();
 * the override is still validated as a spawnable path.
 */
i2p::expected<ChildProcess, std::string> SpawnWorker (const char * role, std::string_view executableOverride);
// Pre-sandbox only: orphan the supervisor via a reaped intermediate
// process. The returned channel is its lifetime token; no proc promise
// is needed later.
i2p::expected<Channel, std::string> SpawnDetachedWorker (const char * role);
/*
 * Pre-pledge startup only; inherited fd4, channel EOF owns worker
 * lifetime.
 * The worker is double-forked so it is not the daemon's child, so only
 * the configured uid/gid (not a pid) can be bound on the channel.
 * Closing the returned descriptor is the worker's lifetime signal, and
 * the caller must not expect a waitable child.
 */
i2p::expected<Channel, std::string> SpawnDetachedWorkerWithRoot (const char * role, int rootFd);
/*
 * Spawn a worker role that takes the delegated storage root as fd4.
 *
 * @param role role name accepted by WorkerRoleFromName; the pairing
 * with a delegated root is checked below.
 * @param executable frozen executable image to exec; the override is
 * validated as a spawnable path exactly as in SpawnWorker().
 * @param rootFd validated directory owned by the worker identity; it is
 * duplicated above descriptor 5 and closed in the parent, so the
 * child's capability cannot alias the identity record or the channel.
 * @pre The role must be one of the `*-inherited` roles; any other
 * pairing is refused rather than silently downgraded.
 */
i2p::expected<ChildProcess, std::string> SpawnWorkerWithRoot (
	const char * role, std::string_view executable, int rootFd);

/*
 * Freeze the executable used for every spawn.
 *
 * Called once during startup with the resolved `argv[0]`. The candidate
 * must be absolute, free of NUL, a regular file owned by root or this
 * process, without group/world write permission, executable and of
 * bounded size; the stored value is the canonical `realpath()`. An
 * unusable candidate clears the value, so ExecutablePath() returns
 * empty and every spawn fails closed. There is no `$PATH` search and no
 * `/proc/self/exe` fallback: on OpenBSD that fallback was an invalid
 * path, and a PATH search is a substitution surface.
 * The process-wide process-creation gate consulted by every spawn
 * helper is declared in Supervisor.h (`ForbidProcessCreation()` /
 * `IsProcessCreationForbidden()`): one flag, one owner, one definition.
 */
void SetExecutablePath (std::string path);
/* Frozen executable path, or empty when it was never validated. */
std::string ExecutablePath ();
}

#endif
