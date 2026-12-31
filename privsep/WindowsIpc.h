/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: WindowsIpc.
 *
 * Declares the Windows confinement and IPC layer: restricted worker
 * tokens, AppContainer/LPAC delegation, Job Objects with a mitigation
 * policy, the message-mode named-pipe server and channel that carry the
 * shared Protocol frames, and the exec'ed worker entry point. A worker
 * inherits no IPC handle (only its three NUL standard handles): it
 * reconnects by name, proves a per-spawn CSPRNG nonce with a
 * WorkerHello frame and is bound to the spawned PID, session and
 * AppContainer SID before a single request frame is served.
 *
 */

#ifndef I2PD_PRIVSEP_WINDOWS_IPC_H__
#define I2PD_PRIVSEP_WINDOWS_IPC_H__

#include <chrono>
#include <functional>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Expected.h"
#include "Protocol.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace i2p::privsep
{
/// Absolute wait budget; max() represents the Win32 INFINITE timeout.
using WindowsDeadline = std::chrono::steady_clock::time_point;

/*
 * AppContainer profile and SID owner, declared by WindowsIsolation.h.
 * It is
 * only forward declared here so this header stays independent of the
 * isolation
 * model that includes it; callers that spawn an isolated worker include
 * WindowsIsolation.h themselves.
 */
class WindowsAppContainer;

/*
 * Identity of one pipe peer. `appContainer` and `appContainerSid` are
 * filled
 * from the client impersonation token on the accepting side, so an
 * accepted
 * connection is bound to a container SID rather than to a PID alone.
 */
struct WindowsPeer
{
	DWORD processId = 0;
	DWORD sessionId = 0;
	std::wstring userSid;
	bool elevated = false;
	bool appContainer = false;
	bool lowPrivilegeAppContainer = false;
	std::wstring appContainerSid;
	/* Integrity level RID (SECURITY_MANDATORY_*), 0 when unavailable. */
	DWORD integrityLevel = 0;
};

enum class WindowsWorkerRole : uint8_t
{
	Supervisor,
	Log,
	Storage,
	Network,
	Crypto,
	Admin,
	ReseedVerifier
};

/*
 * Spawn policy for one worker. The isolation mechanism itself
 * (AppContainer
 * versus restricted token, capability set, Internet access) is decided
 * by
 * `GetWindowsRoleIsolation()` in WindowsIsolation.h; this structure
 * only
 * carries the operator-visible delegation and the Job Object limits.
 */
struct WindowsWorkerPolicy
{
	bool allowNetwork = false;
	/* Secondary (LAN) reach; never implied by allowNetwork. */
	bool allowLan = false;
	bool allowPersistentWrites = false;
	/*
	 * Absolute target. For log workers this is a single file
	 * delegated by handle after authentication. A write role is
	 * refused when this is empty; there is no implicit current directory.
	 */
	std::wstring persistentWriteRoot;
	bool useRestrictedToken = true;
	bool useAppContainer = false;
	bool useLowPrivilegeAppContainer = false;
	/*
	 * Request the low mandatory integrity level for a restricted token.
	 * AppContainer tokens already carry low integrity; the supervisor's
	 * restricted token is reduced explicitly instead of inheriting the
	 * caller's integrity level.
	 */
	bool lowIntegrity = false;
	bool useJobObject = true;
	bool useMitigationPolicy = true;
	uint64_t memoryLimit = 0;
	uint32_t processLimit = 1;
};

/*
 * Job Object, token and mitigation policy of one role. These are the
 * operator-visible limits; the isolation mechanism itself (AppContainer
 * versus
 * restricted token, Internet capability, delegated root) is owned by
 * `GetWindowsRoleIsolation()` and must not be widened here.
 */
WindowsWorkerPolicy GetWindowsWorkerPolicy (WindowsWorkerRole role);
/*
 * Whether one Windows worker role may receive @a type.
 *
 * The shared message registry is the policy; this function adds only
 * the
 * limitations of this transport (no descriptor channel, so
 * descriptor-bearing
 * types are refused) and the fact that a role without a data-plane
 * backend
 * accepts control frames only. It is not an authorization substitute:
 * the
 * receiving channel still enforces the registry and answers a
 * wrong-role frame
 * with a bounded typed refusal.
 */
bool WindowsAllowsOperation (WindowsWorkerRole role, MessageType type);

/*
 * Build the protected pipe SDDL descriptor text. The DACL contains only
 * the process user, local SYSTEM and an optional AppContainer package SID.
 * A low-integrity mandatory label with no-write-up is attached when the
 * peer is a low-integrity AppContainer or restricted-token worker.
 */
i2p::expected<std::wstring, std::string> BuildWindowsPipeSddl (
	const std::wstring & userSid, const std::wstring & extraSid, bool lowIntegrityPeer);

/*
 * Validate one process token against the role isolation policy. The token
 * must carry the expected AppContainer identity/capability SIDs or the
 * restricted token's low integrity, restricting SIDs and default DACL.
 * Unknown roles, missing mechanisms and malformed tokens fail closed.
 */
i2p::expected<void, std::string> ValidateWindowsWorkerTokenForRole (HANDLE token, WindowsWorkerRole role);
i2p::expected<void, std::string> ValidateCurrentWindowsWorkerToken (WindowsWorkerRole role);

/* Nonce size of the WorkerHello frame, in bytes. */
inline constexpr size_t WINDOWS_WORKER_NONCE_SIZE = 32;

/* Lowercase hex encoding; empty for a wrong-sized nonce. */
std::wstring EncodeWindowsWorkerNonce (std::string_view nonce);
/* Decode 64 hex chars into WINDOWS_WORKER_NONCE_SIZE bytes. */
i2p::expected<std::string, std::string> DecodeWindowsWorkerNonce (std::string_view hex);
/* Fresh hex CSPRNG nonce; empty if the provider fails. */
i2p::expected<std::wstring, std::string> GenerateWindowsWorkerNonce ();

/*
 * Build the WorkerHello payload: `u8 role | u8 nonce length (32) |
 * nonce`.
 * Rejects an unknown role, a wrong-sized nonce and an all-zero nonce.
 */
i2p::expected<std::string, std::string> EncodeWorkerHelloFrame (WindowsWorkerRole role, std::string_view nonce);
/*
 * Validate one received WorkerHello frame. The nonce is returned as raw
 * bytes
 * and is never included in an error message.
 */
i2p::expected<std::pair<WindowsWorkerRole, std::string>, std::string> DecodeWorkerHelloFrame (const Message & message);

struct WindowsIsolationSupport
{
	bool restrictedTokens = false;
	bool jobObjects = false;
	bool appContainer = false;
	bool lowPrivilegeAppContainer = false;
	bool mitigationPolicies = false;
	bool messageModePipes = true;
};

/// Report available entry points for worker isolation. Spawn still
/// has to configure each mechanism and handle any failures. This
/// probe leaves LPAC unavailable because the exports alone cannot
/// confirm the required mitigation profile.
WindowsIsolationSupport ProbeWindowsIsolation ();

/* Owns one Win32 handle; closes it exactly once. */
class WindowsHandle
{
public:
	WindowsHandle () = default;
	explicit WindowsHandle (HANDLE handle)
		: m_Handle (handle)
	{
	}
	~WindowsHandle ();
	WindowsHandle (WindowsHandle && other) noexcept;
	WindowsHandle & operator= (WindowsHandle && other) noexcept;
	WindowsHandle (const WindowsHandle &) = delete;
	WindowsHandle & operator= (const WindowsHandle &) = delete;

	/// Borrow the handle for the lifetime of the current ownership.
	HANDLE Native () const { return m_Handle; }
	bool IsValid () const { return m_Handle && m_Handle != INVALID_HANDLE_VALUE; }
	void Reset (HANDLE handle = INVALID_HANDLE_VALUE);

private:
	HANDLE m_Handle = INVALID_HANDLE_VALUE;
};

/// Pin a single append-only local log. Reject reparse points,
/// multiple links, and files outside the service's private ACL.
i2p::expected<WindowsHandle, std::string> OpenWindowsLogFile (const std::wstring & path);

/// Single-flight parent authority. Hold the root and all ancestors
/// against replacement until worker retirement. Stage exactly one
/// fixed router file per operation. The caller must retire the
/// worker on any failure after handle delegation, including unwind.
class WindowsRouterStorage final
{
public:
	/// Bind once to a fixed local directory. Reject reparse points.
	bool Bind (const std::wstring & directory);
	/// Keep the mapping alive until synchronous acknowledgement.
	/// Publish the named slot atomically only on confirmed success.
	bool Commit (uint8_t id, std::span<const uint8_t> bytes, HANDLE process, uint32_t request,
		const std::function<bool (const Message &)> & exchange) const;
	/// Inspect one fixed leaf. An empty span requests metadata only.
	/// Zero means confirmed absence. An error leaves output intact
	/// and requires terminating the worker before another request.
	std::optional<size_t> Read (uint8_t id, std::span<uint8_t> bytes, HANDLE process, uint32_t request,
		const std::function<bool (const Message &)> & exchange) const;
	/// Consume a single authenticated delegation in the worker.
	/// The caller must exit on failure. Never retry a request id.
	static bool Serve (const Message & message, uint32_t & lastRequest);

private:
	std::wstring m_Root;
	std::vector<WindowsHandle> m_Pins;
};

/// Single-threaded receiver for one authenticated log generation.
/// Configure adopts a process-local handle only after validation.
/// A failed operation requires retirement of the entire worker.
enum class WindowsLogWriteResult
{
	Failed,
	Written,
	Capped
};

class WindowsLogSink final
{
public:
	bool Configure (const Message & message);
	WindowsLogWriteResult Write (const Message & message);
	bool Ready () const noexcept { return m_File.IsValid (); }

private:
	WindowsHandle m_File;
};

/*
 * Restricted token for a non-AppContainer worker role.
 *
 * Every privilege the parent holds is deleted (not merely disabled) except
 * SeChangeNotifyPrivilege, which remains enabled because named-pipe
 * CreateFile requires it, the restricting SID set is narrowed to the user,
 * Builtin Users, Everyone and Restricted Code (the latter two are required
 * for the Windows loader to open \KnownDlls), the default DACL is replaced
 * with a protected user/SYSTEM DACL, low mandatory integrity is applied when
 * requested, and LUA_TOKEN is added when the parent is elevated, so the
 * worker cannot re-enable a privilege or inherit a broad object default. An
 * AppContainer or LPAC policy is refused here: those roles must be created
 * through their real container identity, never by silently degrading to a
 * restricted token.
 */
i2p::expected<WindowsHandle, std::string> CreateRestrictedWorkerToken (const WindowsWorkerPolicy & policy);
/*
 * Job Object for one worker. KILL_ON_JOB_CLOSE is the backstop for any
 * stop
 * path that cannot wait, DIE_ON_UNHANDLED_EXCEPTION turns a crash into
 * a
 * diagnosable exit, and the configured process/memory limits and
 * desktop/clipboard
 * UI restrictions are applied before the worker is assigned. A role
 * that is
 * allowed to spawn a child (the supervisor) must not set a process
 * limit of one.
 *
 * A process that already belongs to a Job Object can only be joined to
 * a nested job when neither job sets UI limits, so on such a host the
 * worker job is created without JobObjectBasicUIRestrictions. Process
 * containment, KILL_ON_JOB_CLOSE and every resource limit are
 * unchanged; @a uiRestrictionsApplied reports which variant was created
 * (false for the nested variant, untouched when the parameter is null).
 */
i2p::expected<WindowsHandle, std::string> CreateWorkerJobObject (
	const WindowsWorkerPolicy & policy, bool * uiRestrictionsApplied = nullptr);

struct WindowsWorkerProcess
{
	WindowsHandle process;
	WindowsHandle thread;
	WindowsHandle job;
	DWORD processId = 0;
	/*
	 * Hex nonce that was passed on the worker command line: the supervisor
	 * must
	 * hand the same value to WindowsServer::AcceptBound().
	 */
	std::wstring nonceHex;
	/*
	 * False when the worker Job Object had to be created without
	 * JobObjectBasicUIRestrictions because this process is already in a
	 * job (a nested job may not set UI limits). Containment,
	 * KILL_ON_JOB_CLOSE and the resource limits are unaffected; the
	 * caller reports the reduced mitigation instead of failing the
	 * spawn.
	 */
	bool jobUiRestrictions = true;

	/* Bounded wait; false on timeout or an invalid handle. */
	bool Wait (DWORD timeoutMs) const;
	/// Wait without rebasing an enclosing lifecycle operation's budget.
	bool WaitUntil (WindowsDeadline deadline) const;
	DWORD ExitCode () const;
	/* Terminate the job and process, then wait for exit. */
	bool TerminateAndWait (DWORD timeoutMs, UINT exitCode = ERROR_PROCESS_ABORTED);
	/// Terminate, then reap using only the original deadline's remainder.
	bool TerminateAndWaitUntil (WindowsDeadline deadline, UINT exitCode = ERROR_PROCESS_ABORTED);
	/* Wait for a graceful exit within the budget, then terminate. */
	bool Stop (DWORD timeoutMs = 2000);
	/// Graceful and forced waits share one absolute deadline.
	bool StopUntil (WindowsDeadline deadline);
};

/*
 * Spawn a worker bound to one supervisor.
 *
 * The child receives
 * `--privsep-worker &lt;role&gt; &lt;pipe&gt; &lt;parentPid&gt;
 * &lt;parentSession&gt; &lt;nonceHex&gt;` and
 * inherits three NUL standard handles via an explicit allowlist.
 * It reconnects to the named pipe by name. The process is
 * created suspended, placed in a Job Object with per-role limits and
 * then
 * resumed. A role that the isolation table marks as AppContainer-based
 * is
 * spawned with PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES; a role that
 * needs
 * persistent writes additionally requires `policy.persistentWriteRoot`
 * with no directory grant for the log role. There is no silent
 * fallback to an unseparated token. Every failure terminates the
 * child and closes its handles.
 *
 * Job membership is attempted atomically through
 * PROC_THREAD_ATTRIBUTE_JOB_LIST. When the kernel rejects that
 * attribute (a service host that already owns this process in a Job
 * Object can refuse a nested job at creation time) the spawn is retried
 * once without it and the still-suspended process is assigned with
 * AssignProcessToJobObject before its initial thread runs. A failed
 * assignment terminates the child: a worker never runs outside its Job
 * Object. A policy with `useJobObject == false` is therefore refused
 * instead of silently producing an uncontained worker, and each attempt
 * rebuilds its own command-line and attribute storage because
 * CreateProcessW may modify the mutable command line it is given.
 *
 * Exceptions before publication trigger child termination, including
 * the suspended fallback before Job assignment. Cleanup is
 * bounded; a failed OS termination/wait is not proof of process exit.
 *
 * An empty `nonceHex` makes the helper generate one (returned in
 * `WindowsWorkerProcess::nonceHex`); a supplied value must be 64 hex
 * characters.
 */
i2p::expected<WindowsWorkerProcess, std::string> SpawnWindowsWorker (const std::wstring & executable,
	WindowsWorkerRole role, const std::wstring & pipeName, DWORD parentProcessId, DWORD parentSessionId,
	const std::wstring & nonceHex, const WindowsAppContainer * container, const WindowsWorkerPolicy & policy);

/// Whether one executable path is a local drive, UNC or extended-length
/// absolute path without embedded NUL or device-namespace ambiguity.
bool IsAbsoluteWindowsExecutablePath (const std::wstring & path);

/// Whether a worker pipe name is a local \\.\pipe\ name that can be
/// interpolated into the authenticated worker command line as one token.
bool IsLocalWindowsPipeName (const std::wstring & name);
bool IsSafeWindowsCommandLineToken (const std::wstring & token);

/// Whether this build has an actual worker loop for the role. Policy-only
/// roles (Network, Crypto, Admin) are refused before spawning instead of
/// reporting a successful control-only worker.
bool WindowsWorkerRoleHasBackend (WindowsWorkerRole role) noexcept;

enum class WindowsStartupProbeConsole
{
	WorkerDefault,
	NoWindow
};

/** Spawn a nonsecret diagnostic child under the supervisor policy.
 *
 * The image receives only --windows-startup-probe, with no pipe, nonce
 * or authentication authority. The caller must provide a fixture image
 * implementing that flag and retain the returned process/job until exit
 * or bounded termination. The production worker grammar is unchanged.
 * Token, Job memory/process limits, mitigations and NUL handle transfer
 * match SpawnWindowsWorker with the default supervisor policy. NoWindow
 * varies only the console creation flag for this diagnostic.
 */
i2p::expected<WindowsWorkerProcess, std::string> SpawnWindowsWorkerStartupProbe (
	const std::wstring & executable, WindowsStartupProbeConsole console);

/*
 * Windows local transport for the same versioned Message frames used by
 * the
 * UNIX backend. It is a message-mode named pipe, never TCP or an
 * undocumented
 * ALPC interface. No IPC handle is inherited by the worker: the child
 * reconnects
 * by name to a pipe whose protected DACL contains the service user,
 * SYSTEM and
 * optionally one explicitly supplied AppContainer SID.
 */
class WindowsServer
{
public:
	WindowsServer () = default;
	~WindowsServer ();
	WindowsServer (WindowsServer && other) noexcept;
	WindowsServer & operator= (WindowsServer && other) noexcept;
	WindowsServer (const WindowsServer &) = delete;
	WindowsServer & operator= (const WindowsServer &) = delete;

	/*
	 * Create the single pipe instance. `extraSid` is an AppContainer
	 * package SID string (`S-1-15-2-...`) granted full access in addition
	 * to the service user and SYSTEM; an empty value keeps the two-ACE
	 * DACL. `lowIntegrityPeer` adds the low-integrity mandatory label with
	 * no-write-up; an AppContainer SID always requires that label because a
	 * lowbox client cannot write to a medium-integrity object. The label is
	 * applied explicitly with SetSecurityInfo(LABEL_SECURITY_INFORMATION) on
	 * the first-instance handle (which also carries WRITE_OWNER) and read back
	 * before listening, so no SeSecurityPrivilege is required. The name must
	 * be free:
	 * FILE_FLAG_FIRST_PIPE_INSTANCE fails instead of joining a squatted name.
	 *
	 * Exactly one instance exists and a successful accept consumes it: a
	 * replacement worker needs a new server (and, in production, a new
	 * pipe
	 * name), which is what keeps one listener bound to one spawn.
	 */
	static i2p::expected<WindowsServer, std::string> Create (
		const std::wstring & pipeName, const std::wstring & extraSid = { }, bool lowIntegrityPeer = false);

	/*
	 * Test-only legacy accept. It binds the same user SID but verifies no
	 * spawn
	 * nonce, PID, session or AppContainer identity; production callers
	 * must use
	 * AcceptBound().
	 */
	i2p::expected<class WindowsChannel, std::string> Accept (DWORD timeoutMs);

	/*
	 * Accept only the expected spawned worker.
	 *
	 * The expected PID must be nonzero; session zero is the valid Windows
	 * service session and is matched exactly. The server reads the bounded
	 * first frame before impersonating the client, because named-pipe
	 * impersonation adopts the last message read. The client identity is then
	 * read from the pipe impersonation token, so the connection must come from
	 * the same user, the expected PID/session and, when @a container is
	 * given, the exact AppContainer SID; an AppContainer peer is refused when
	 * no container is expected, and a non-AppContainer peer is refused when
	 * one is. That first frame must be a WorkerHello carrying the expected
	 * role and nonce; it is consumed before the channel is returned. Rejected
	 * connections are closed, re-armed with a short backoff and bounded to 16
	 * per call; timeout diagnostics retain the last rejection.
	 */
	i2p::expected<class WindowsChannel, std::string> AcceptBound (DWORD timeoutMs, DWORD expectedProcessId,
		DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
		const WindowsAppContainer * container);
	/*
	 * Test-only same-process peer accept. It keeps the user SID,
	 * PID/session, nonce and WorkerHello checks but skips the
	 * AppContainer-identity and low-integrity spawn requirements that a
	 * real spawned worker must satisfy. Production must never call it.
	 */
	i2p::expected<class WindowsChannel, std::string> AcceptBoundTestPeer (DWORD timeoutMs,
		DWORD expectedProcessId, DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
		const WindowsAppContainer * ignored = nullptr);

	HANDLE Native () const { return m_Pipe; }
	const std::wstring & Name () const { return m_Name; }

private:
	explicit WindowsServer (HANDLE pipe, std::wstring name, std::wstring userSid, PSECURITY_DESCRIPTOR security)
		: m_Pipe (pipe)
		, m_Name (std::move (name))
		, m_UserSid (std::move (userSid))
		, m_Security (security)
	{
	}

	i2p::expected<class WindowsChannel, std::string> AcceptBoundInternal (DWORD timeoutMs,
		DWORD expectedProcessId, DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
		const WindowsAppContainer * container, bool testUnconfinedPeer);

	/* One bounded ConnectNamedPipe() on the armed instance. */
	i2p::expected<bool, std::string> WaitForConnectionUntil (WindowsDeadline deadline);
	/*
	 * Disconnect the armed listener so the one instance can be re-armed
	 * after a rejected connection or a cancelled accept. The handle stays
	 * owned and open: only the destructor closes it, exactly once. Safe
	 * for an instance that is already disconnected.
	 */
	void DisarmListener ();

	HANDLE m_Pipe = INVALID_HANDLE_VALUE;
	std::wstring m_Name;
	std::wstring m_UserSid;
	PSECURITY_DESCRIPTOR m_Security = nullptr;
};

class WindowsChannel
{
public:
	WindowsChannel () = default;
	~WindowsChannel ();
	WindowsChannel (WindowsChannel && other) noexcept;
	WindowsChannel & operator= (WindowsChannel && other) noexcept;
	WindowsChannel (const WindowsChannel &) = delete;
	WindowsChannel & operator= (const WindowsChannel &) = delete;

	/*
	 * Connect without binding the server identity.
	 *
	 * This is the unbound form and exists for local tests and tools: it
	 * accepts
	 * whichever process created the pipe name. The worker path uses
	 * `ConnectBound` with the supervisor PID and session, because a worker
	 * that
	 * trusts a guessed name would accept a foreign supervisor.
	 */
	static i2p::expected<WindowsChannel, std::string> Connect (const std::wstring & pipeName, DWORD timeoutMs);
	/* Connect and authenticate the expected server process/session. */
	static i2p::expected<WindowsChannel, std::string> ConnectBound (
		const std::wstring & pipeName, DWORD expectedServerProcessId, DWORD expectedSessionId, DWORD timeoutMs);

	bool IsOpen () const { return m_Pipe != INVALID_HANDLE_VALUE; }
	HANDLE Native () const { return m_Pipe; }
	/* Detach the handle without closing it. */
	HANDLE Release ()
	{
		HANDLE h = m_Pipe;
		m_Pipe = INVALID_HANDLE_VALUE;
		return h;
	}
	void Close ();

	/*
	 * Bind this endpoint to one worker role. Once set, Receive()
	 * authorizes
	 * every decoded frame against the shared registry plus the Windows
	 * descriptor limitation: an unauthorized type is answered with one
	 * typed
	 * Error(NotAuthorized) and closes the channel after the bounded
	 * violation
	 * budget. A WorkerHello handshake must be consumed before the role is
	 * set,
	 * because the registry lets only the core receive it.
	 */
	void SetRole (WindowsWorkerRole role)
	{
		m_Role = role;
		m_RoleSet = true;
		m_CoreSide = false;
	}
	/*
	 * Bind this endpoint as the request-issuing side. It then receives
	 * only
	 * reply-direction types (Pong/Error/storage replies). The initial
	 * WorkerHello must already have been consumed by AcceptBound; later
	 * hello
	 * frames are refused as duplicate handshakes.
	 */
	void SetCoreRole ()
	{
		m_RoleSet = true;
		m_CoreSide = true;
	}
	WindowsWorkerRole Role () const { return m_Role; }
	bool RoleSet () const { return m_RoleSet; }
	bool IsCoreSide () const { return m_CoreSide; }

	/*
	 * Send exactly one frame.
	 *
	 * Direction is checked first when the endpoint has a role: the
	 * request-issuing side sends requests, a bound worker sends replies,
	 * and a
	 * WorkerHello is only sendable before the role is bound. A timeout,
	 * short write or pipe I/O failure closes the channel and is reported
	 * as a failure, because the record may already have been delivered;
	 * the caller must not retry it on a replacement channel.
	 */
	i2p::expected<void, std::string> Send (const Message & message, DWORD timeoutMs = 5000);
	/*
	 * Send with a caller-owned absolute wait deadline. Encoding and event
	 * setup cannot create a fresh wait budget. An expired deadline allows
	 * immediate completion only; cancellation still reaps kernel-owned
	 * OVERLAPPED state, so cleanup may outlast the wait deadline.
	 */
	i2p::expected<void, std::string> SendUntil (const Message & message, WindowsDeadline deadline);
	/*
	 * Receive one frame. A deadline expiry that cancels a read is reported
	 * as
	 * an empty optional *only* when no record completed: a record that
	 * finished
	 * while the cancellation was in flight is delivered rather than
	 * discarded.
	 * A record larger than one maximum legal frame is terminal. A pipe
	 * read failure closes the channel; only an idle timeout leaves it
	 * open. Receive() must not be called concurrently on the same channel.
	 */
	i2p::expected<std::optional<Message>, std::string> Receive (DWORD timeoutMs = 1000);
	/*
	 * Receive with an inherited absolute wait deadline. Refusal writes
	 * share that deadline and retain their separate 250ms cap. Completed
	 * records racing cancellation remain deliverable; kernel reaping can
	 * outlast the deadline and never releases live OVERLAPPED storage.
	 */
	i2p::expected<std::optional<Message>, std::string> ReceiveUntil (WindowsDeadline deadline);
	i2p::expected<WindowsPeer, std::string> Peer () const;

private:
	friend class WindowsServer;
	explicit WindowsChannel (HANDLE pipe, bool serverSide = false)
		: m_Pipe (pipe)
		, m_ServerSide (serverSide)
	{
	}

	HANDLE m_Pipe = INVALID_HANDLE_VALUE;
	bool m_ServerSide = false;
	WindowsWorkerRole m_Role = WindowsWorkerRole::Admin;
	bool m_RoleSet = false;
	bool m_CoreSide = false;
	/* Reusable OVERLAPPED state; Receive() is single-threaded. */
	WindowsHandle m_ReadEvent;
	std::vector<char> m_ReadBuffer;
	/* Bounded tolerance for frame faults, matching Channel. */
	static constexpr unsigned MAX_WINDOWS_PROTOCOL_VIOLATIONS = 8;
	unsigned m_ProtocolViolations = 0;
};

/* Build a deterministic local pipe name for an endpoint (tests). */
i2p::expected<std::wstring, std::string> MakePrivatePipeName (std::string_view endpoint);
/* Build a per-spawn, CSPRNG-scoped local pipe name. */
i2p::expected<std::wstring, std::string> MakeRandomPipeName ();

/*
 * Entry point of an exec'ed Windows worker. It pins standard descriptors to
 * NUL (falling back to a read-only NUL handle or validated inherited
 * non-console character-device handles when a low-integrity fresh open is
 * denied), connects to the supervisor pipe bound to the given parent
 * PID/session, sends the WorkerHello frame with the spawn nonce, binds the
 * role and serves only control frames. It never initialises or runs the
 * router: a role without a Windows data-plane backend answers a data frame
 * with a typed Error and exits instead of silently ignoring it.
 */
int RunWindowsWorker (std::string_view role, std::string_view pipeName, std::string_view parentPid,
	std::string_view parentSession, std::string_view nonceHex);

/// Parse a mandatory nonzero worker parent PID argument.
i2p::expected<DWORD, std::string> ParseWindowsWorkerProcessIdArgument (std::string_view text);
/// Parse a mandatory worker session argument; zero is valid Session 0.
i2p::expected<DWORD, std::string> ParseWindowsWorkerSessionArgument (std::string_view text);
}

#endif // _WIN32

#endif
