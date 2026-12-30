/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TuiServerWin32.
 *
 * Implements the Windows TUI transport as a bounded multi-instance
 * byte-mode named pipe with a protected DACL admitting only the daemon
 * user, SYSTEM and Administrators, and rejects remote clients. A fixed
 * worker pool serves up to PIPE_MAX_CLIENTS simultaneous connections with
 * the UNIX transport's request, idle and connection-duration budgets.
 */

#include "TuiServer.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <aclapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "FS.h"
#include "Log.h"
#include "TuiProtocol.h"
#include "TuiServerCommon.h"
#include "TuiWin32Ipc.h"
#include "util.h"

namespace i2p
{
namespace tui
{
	namespace
	{
		// The UNIX transport uses 5 second receive/send timeouts. Keep the
		// same bound for one overlapped read or write; Stop() is checked
		// every PIPE_POLL_MS even while an operation is outstanding.
		constexpr DWORD PIPE_IO_TIMEOUT_MS = 5000;
		constexpr DWORD PIPE_POLL_MS = 250;
		constexpr DWORD PIPE_BUFFER_SIZE = 64 * 1024;
		// One fixed worker lane owns one pipe instance. The kernel instance
		// ceiling, the worker count and the per-connection request budget are
		// all fixed so local clients cannot grow the server without bound.
		constexpr size_t PIPE_MAX_CLIENTS = 8;
		// Per-connection budgets mirror the UNIX transport: a client cannot
		// hold an IPC instance forever or issue unlimited requests.
		constexpr size_t PIPE_MAX_REQUESTS_PER_CONNECTION = 4096;
		constexpr auto PIPE_MAX_CONNECTION_DURATION = std::chrono::minutes (30);
		// A response must be drained within this budget, independent of
		// the whole-connection expiration.
		constexpr auto PIPE_SEND_TIMEOUT = std::chrono::seconds (5);
		// Recreation budget. A local squatter, a rejected instance or a
		// transient close can leave the name unowned; retry with a bounded
		// 250 ms -> 5 s backoff and report one diagnostic per streak, not
		// one per second, so a permanently denied name cannot flood the log
		// while the console keeps reconnecting every two seconds.
		constexpr DWORD PIPE_REOPEN_MIN_MS = 250;
		constexpr DWORD PIPE_REOPEN_MAX_MS = 5000;

		struct LocalFreeDeleter
		{
			void operator() (void * pointer) const
			{
				if (pointer) LocalFree (pointer);
			}
		};
		using LocalPtr = std::unique_ptr<void, LocalFreeDeleter>;

		struct HandleDeleter
		{
			void operator() (void * handle) const
			{
				if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle (handle);
			}
		};
		using HandlePtr = std::unique_ptr<void, HandleDeleter>;

		std::string Win32ErrorText (DWORD error)
		{
			char * message = nullptr;
			DWORD length = FormatMessageA (
				FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
				error, MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPSTR> (&message), 0, nullptr);
			if (!length || !message) return "Windows error " + std::to_string (error);

			std::string text (message, length);
			LocalFree (message);
			while (!text.empty () && (text.back () == '\r' || text.back () == '\n' || text.back () == ' '))
				text.pop_back ();
			return text;
		}

		std::string ToUtf8 (const std::wstring & text)
		{
			if (text.empty ()) return { };
			int size = WideCharToMultiByte (
				CP_UTF8, 0, text.data (), static_cast<int> (text.size ()), nullptr, 0, nullptr, nullptr);
			if (size <= 0) return { };
			std::string result (static_cast<size_t> (size), '\0');
			WideCharToMultiByte (
				CP_UTF8, 0, text.data (), static_cast<int> (text.size ()), result.data (), size, nullptr, nullptr);
			return result;
		}

		bool IsAbsoluteEndpoint (const std::string & path)
		{
			if (path.size () >= 3 && path[1] == ':'
				&& ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
				&& (path[2] == '\\' || path[2] == '/'))
				return true; // drive-qualified, e.g. C:\...
			if (path.size () >= 2 && (path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/'))
				return true; // UNC, e.g. \\server\share
			return false;
		}

		bool CopyTokenSid (HANDLE token, TOKEN_INFORMATION_CLASS informationClass, LocalPtr & sid)
		{
			DWORD size = 0;
			GetTokenInformation (token, informationClass, nullptr, 0, &size);
			if (size == 0) return false;

			LocalPtr buffer (LocalAlloc (LPTR, size));
			if (!buffer) return false;
			if (!GetTokenInformation (token, informationClass, buffer.get (), size, &size)) return false;

			PSID tokenSid = nullptr;
			if (informationClass == TokenUser)
				tokenSid = static_cast<TOKEN_USER *> (buffer.get ())->User.Sid;
			else if (informationClass == TokenPrimaryGroup)
				tokenSid = static_cast<TOKEN_PRIMARY_GROUP *> (buffer.get ())->PrimaryGroup;
			if (!tokenSid) return false;

			const DWORD sidSize = GetLengthSid (tokenSid);
			LocalPtr copy (LocalAlloc (LPTR, sidSize));
			if (!copy || !CopySid (sidSize, copy.get (), tokenSid)) return false;
			sid = std::move (copy);
			return true;
		}

		/*
		 * Build a self-relative security descriptor for the pipe.
		 *
		 * Policy (documented in TuiServer.h and the design report):
		 *   - owner: the daemon process user, from the process token;
		 *   - group: the process token primary group;
		 *   - DACL: full control for that user, SYSTEM and the built-in
		 *     Administrators group only;
		 *   - no Everyone, no Authenticated Users, no anonymous ACE, and
		 *     SE_DACL_PROTECTED so parent inheritance cannot broaden it.
		 *
		 * The descriptor is self-relative so CreateNamedPipeW keeps its
		 * ACL/SID data after the temporary absolute structures are freed.
		 */
		bool BuildPipeSecurity (LocalPtr & descriptor, std::string & error)
		{
			HANDLE token = nullptr;
			if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token))
			{
				error = "OpenProcessToken: " + Win32ErrorText (GetLastError ());
				return false;
			}

			LocalPtr userSid;
			LocalPtr groupSid;
			bool tokenOk
				= CopyTokenSid (token, TokenUser, userSid) && CopyTokenSid (token, TokenPrimaryGroup, groupSid);
			CloseHandle (token);
			if (!tokenOk)
			{
				error = "can't read the process token user/group";
				return false;
			}

			std::array<BYTE, SECURITY_MAX_SID_SIZE> systemSid { };
			DWORD systemSidSize = static_cast<DWORD> (systemSid.size ());
			if (!CreateWellKnownSid (WinLocalSystemSid, nullptr, systemSid.data (), &systemSidSize))
			{
				error = "CreateWellKnownSid(SYSTEM): " + Win32ErrorText (GetLastError ());
				return false;
			}

			std::array<BYTE, SECURITY_MAX_SID_SIZE> administratorsSid { };
			DWORD administratorsSidSize = static_cast<DWORD> (administratorsSid.size ());
			if (!CreateWellKnownSid (
					WinBuiltinAdministratorsSid, nullptr, administratorsSid.data (), &administratorsSidSize))
			{
				error = "CreateWellKnownSid(Administrators): " + Win32ErrorText (GetLastError ());
				return false;
			}

			EXPLICIT_ACCESS_W entries[3] { };
			entries[0].grfAccessPermissions = FILE_ALL_ACCESS;
			entries[0].grfAccessMode = GRANT_ACCESS;
			entries[0].grfInheritance = NO_INHERITANCE;
			entries[0].Trustee.TrusteeForm = TRUSTEE_IS_SID;
			entries[0].Trustee.TrusteeType = TRUSTEE_IS_USER;
			entries[0].Trustee.ptstrName = static_cast<LPWSTR> (userSid.get ());

			entries[1].grfAccessPermissions = FILE_ALL_ACCESS;
			entries[1].grfAccessMode = GRANT_ACCESS;
			entries[1].grfInheritance = NO_INHERITANCE;
			entries[1].Trustee.TrusteeForm = TRUSTEE_IS_SID;
			entries[1].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
			entries[1].Trustee.ptstrName = reinterpret_cast<LPWSTR> (systemSid.data ());

			entries[2].grfAccessPermissions = FILE_ALL_ACCESS;
			entries[2].grfAccessMode = GRANT_ACCESS;
			entries[2].grfInheritance = NO_INHERITANCE;
			entries[2].Trustee.TrusteeForm = TRUSTEE_IS_SID;
			entries[2].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
			entries[2].Trustee.ptstrName = reinterpret_cast<LPWSTR> (administratorsSid.data ());

			PACL rawAcl = nullptr;
			DWORD aclResult = SetEntriesInAclW (3, entries, nullptr, &rawAcl);
			LocalPtr acl (rawAcl);
			if (aclResult != ERROR_SUCCESS)
			{
				error = "SetEntriesInAcl: " + Win32ErrorText (aclResult);
				return false;
			}

			SECURITY_DESCRIPTOR absolute { };
			if (!InitializeSecurityDescriptor (&absolute, SECURITY_DESCRIPTOR_REVISION))
			{
				error = "InitializeSecurityDescriptor: " + Win32ErrorText (GetLastError ());
				return false;
			}
			if (!SetSecurityDescriptorOwner (&absolute, userSid.get (), FALSE))
			{
				error = "SetSecurityDescriptorOwner: " + Win32ErrorText (GetLastError ());
				return false;
			}
			if (!SetSecurityDescriptorGroup (&absolute, groupSid.get (), FALSE))
			{
				error = "SetSecurityDescriptorGroup: " + Win32ErrorText (GetLastError ());
				return false;
			}
			if (!SetSecurityDescriptorDacl (&absolute, TRUE, static_cast<PACL> (acl.get ()), FALSE))
			{
				error = "SetSecurityDescriptorDacl: " + Win32ErrorText (GetLastError ());
				return false;
			}
			if (!SetSecurityDescriptorControl (&absolute, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
			{
				error = "SetSecurityDescriptorControl: " + Win32ErrorText (GetLastError ());
				return false;
			}

			DWORD descriptorSize = 0;
			MakeSelfRelativeSD (&absolute, nullptr, &descriptorSize);
			if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || descriptorSize == 0)
			{
				error = "MakeSelfRelativeSD(size): " + Win32ErrorText (GetLastError ());
				return false;
			}

			LocalPtr selfRelative (LocalAlloc (LPTR, descriptorSize));
			if (!selfRelative)
			{
				error = "can't allocate the pipe security descriptor";
				return false;
			}
			if (!MakeSelfRelativeSD (&absolute, selfRelative.get (), &descriptorSize))
			{
				error = "MakeSelfRelativeSD: " + Win32ErrorText (GetLastError ());
				return false;
			}

			descriptor = std::move (selfRelative);
			return true;
		}
	}

	class Server::Impl
	{
	public:
		explicit Impl (std::string endpoint)
			: m_Endpoint (std::move (endpoint))
		{
		}

		~Impl () { Stop (); }

		Impl (const Impl &) = delete;
		Impl & operator= (const Impl &) = delete;

		bool Start ();
		void Stop ();

	private:
		HANDLE CreatePipeInstance (std::string & error);
		void ClosePipeInstance (HANDLE & pipe);
		bool ConnectClient (HANDLE pipe);
		void HandleClient (HANDLE pipe);
		bool WaitForIo (
			HANDLE pipe, OVERLAPPED & overlapped, DWORD timeoutMs, DWORD & transferred, bool logTimeout = true);
		bool SendAll (
			HANDLE pipe, HANDLE ioEvent, std::string_view data, std::chrono::steady_clock::time_point deadline);
		void RunWorker (HANDLE initialPipe);

		std::string m_Endpoint;
		std::wstring m_PipeName;
		LocalPtr m_Security;
		HANDLE m_StopEvent { nullptr };
		std::array<std::thread, PIPE_MAX_CLIENTS> m_Workers;
		std::atomic<bool> m_Stop { false };
		std::mutex m_PipeMutex;
		size_t m_LiveInstances { 0 };
	};

	HANDLE Server::Impl::CreatePipeInstance (std::string & error)
	{
		if (!m_Security)
		{
			error = "pipe security descriptor is not initialized";
			return INVALID_HANDLE_VALUE;
		}

		SECURITY_ATTRIBUTES security { };
		security.nLength = sizeof (security);
		security.lpSecurityDescriptor = m_Security.get ();
		security.bInheritHandle = FALSE;

		// Serialize creation and closure so the flag decision and the owned
		// instance count cannot race across workers. FILE_FLAG_FIRST_PIPE_INSTANCE
		// makes creation fail if another process already owns the name. The
		// first live instance of this server uses it to prevent a squatter
		// from claiming the name; additional instances omit it because Windows
		// rejects the flag when any instance exists. While the mutex is held a
		// successful close cannot remove the last live instance before a
		// non-first creation runs, and if all instances are lost the next
		// creation uses the flag again and fails closed. PIPE_REJECT_REMOTE_CLIENTS
		// refuses SMB clients.
		std::lock_guard<std::mutex> lock (m_PipeMutex);
		if (m_LiveInstances >= PIPE_MAX_CLIENTS)
		{
			error = "named pipe instance limit reached";
			return INVALID_HANDLE_VALUE;
		}
		DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
		if (m_LiveInstances == 0) openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;
		HANDLE pipe = CreateNamedPipeW (m_PipeName.c_str (), openMode,
			PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
			static_cast<DWORD> (PIPE_MAX_CLIENTS), PIPE_BUFFER_SIZE, PIPE_BUFFER_SIZE, 0, &security);
		if (pipe == INVALID_HANDLE_VALUE)
		{
			error = "CreateNamedPipe: " + Win32ErrorText (GetLastError ());
			return INVALID_HANDLE_VALUE;
		}
		++m_LiveInstances;
		return pipe;
	}

	void Server::Impl::ClosePipeInstance (HANDLE & pipe)
	{
		if (pipe == INVALID_HANDLE_VALUE) return;
		{
			std::lock_guard<std::mutex> lock (m_PipeMutex);
			CloseHandle (pipe);
			if (m_LiveInstances > 0) --m_LiveInstances;
		}
		pipe = INVALID_HANDLE_VALUE;
	}

	bool Server::Impl::Start ()
	{
		if (m_StopEvent) return true;
		if (m_Endpoint.empty ())
		{
			LogPrint (eLogError, "TUI: Empty local IPC endpoint");
			return false;
		}

		// Match the client's config resolution: a relative tui.socket is
		// relative to the data directory, not to the service's working
		// directory (which is often System32).
		std::string endpoint = m_Endpoint;
		if (!IsAbsoluteEndpoint (endpoint)) endpoint = i2p::fs::DataDirPath (endpoint);
		m_PipeName = MakeWin32PipeName (endpoint);
		if (m_PipeName.size () >= 256)
		{
			LogPrint (eLogError, "TUI: Named pipe name is too long");
			return false;
		}

		std::string error;
		if (!BuildPipeSecurity (m_Security, error))
		{
			LogPrint (eLogError, "TUI: Can't build named pipe DACL: ", error);
			return false;
		}

		m_StopEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
		if (!m_StopEvent)
		{
			LogPrint (eLogError, "TUI: Can't create stop event: ", Win32ErrorText (GetLastError ()));
			m_Security.reset ();
			return false;
		}

		m_Stop.store (false, std::memory_order_relaxed);
		HANDLE firstPipe = CreatePipeInstance (error);
		if (firstPipe == INVALID_HANDLE_VALUE)
		{
			LogPrint (eLogError, "TUI: Can't create named pipe ", ToUtf8 (m_PipeName), ": ", error);
			CloseHandle (m_StopEvent);
			m_StopEvent = nullptr;
			m_Security.reset ();
			return false;
		}

		std::array<HANDLE, PIPE_MAX_CLIENTS> initialPipes { };
		initialPipes.fill (INVALID_HANDLE_VALUE);
		initialPipes[0] = firstPipe;
		size_t started = 0;
		try
		{
			// Precreate the remaining instances so the whole bounded client
			// capacity is available when Start() returns. A failed extra
			// creation stays invalid and its lane retries with the reopen
			// backoff while firstPipe keeps the name owned.
			for (size_t i = 1; i < PIPE_MAX_CLIENTS; ++i)
			{
				std::string createError;
				initialPipes[i] = CreatePipeInstance (createError);
			}
			for (size_t i = 0; i < PIPE_MAX_CLIENTS; ++i)
			{
				const HANDLE initialPipe = initialPipes[i];
				m_Workers[i] = std::thread ([this, initialPipe] { RunWorker (initialPipe); });
				++started;
			}
		}
		catch (...)
		{
			// Join every worker that did start so no thread outlives the
			// failed Start(). Started lanes own and close their initial
			// handles; close the remaining unowned precreated instances.
			for (size_t i = started; i < PIPE_MAX_CLIENTS; ++i)
			{
				if (initialPipes[i] != INVALID_HANDLE_VALUE) ClosePipeInstance (initialPipes[i]);
			}
			m_Stop.store (true, std::memory_order_relaxed);
			if (m_StopEvent) SetEvent (m_StopEvent);
			for (size_t i = 0; i < started; ++i)
			{
				if (m_Workers[i].joinable ()) m_Workers[i].join ();
			}
			if (m_StopEvent)
			{
				CloseHandle (m_StopEvent);
				m_StopEvent = nullptr;
			}
			m_Security.reset ();
			LogPrint (eLogError, "TUI: Can't start the named pipe worker thread");
			return false;
		}

		LogPrint (eLogInfo, "TUI: Listening on named pipe ", ToUtf8 (m_PipeName));
		return true;
	}

	void Server::Impl::Stop ()
	{
		m_Stop.store (true, std::memory_order_relaxed);
		if (m_StopEvent) SetEvent (m_StopEvent);
		for (auto & worker : m_Workers)
		{
			if (worker.joinable ()) worker.join ();
		}
		if (m_StopEvent)
		{
			CloseHandle (m_StopEvent);
			m_StopEvent = nullptr;
		}
		m_Security.reset ();
	}

	void Server::Impl::RunWorker (HANDLE initialPipe)
	{
		i2p::util::SetThreadName ("i2pd-tui-ipc");
		HANDLE pipe = initialPipe;
		DWORD reopenDelay = PIPE_REOPEN_MIN_MS;
		size_t reopenFailures = 0;
		std::string lastReopenError;
		try
		{
			while (!m_Stop.load (std::memory_order_relaxed))
			{
				if (pipe == INVALID_HANDLE_VALUE)
				{
					std::string error;
					pipe = CreatePipeInstance (error);
					if (pipe == INVALID_HANDLE_VALUE)
					{
						if (m_Stop.load (std::memory_order_relaxed)) break;
						++reopenFailures;
						// The same failure repeating is one condition, not a
						// stream of events: report it when it starts or changes,
						// then wait the backoff before trying again.
						if (error != lastReopenError)
						{
							lastReopenError = error;
							LogPrint (eLogWarning, "TUI: Can't recreate named pipe: ", error);
						}
						WaitForSingleObject (m_StopEvent, reopenDelay);
						reopenDelay = std::min (reopenDelay * 2, PIPE_REOPEN_MAX_MS);
						continue;
					}
					if (reopenFailures)
						LogPrint (eLogInfo, "TUI: Named pipe serving again after ", reopenFailures, " failed attempts");
					reopenFailures = 0;
					lastReopenError.clear ();
					reopenDelay = PIPE_REOPEN_MIN_MS;
				}

				bool connected = ConnectClient (pipe);
				if (connected)
				{
					HandleClient (pipe);
					// Reuse the instance for the next client. Closing and
					// recreating it would leave the pipe name unowned for a
					// short interval, during which another local user could
					// squat the name and deny the TUI service. The name stays
					// continuously owned on the normal path.
					if (!DisconnectNamedPipe (pipe))
					{
						const DWORD error = GetLastError ();
						ClosePipeInstance (pipe);
						LogPrint (
							eLogWarning, "TUI: Can't reset named pipe instance: ", Win32ErrorText (error));
					}
				}
				else
				{
					// The instance was aborted before a client connected (or
					// ConnectNamedPipe failed). Do not reuse a partially
					// completed overlapped state.
					ClosePipeInstance (pipe);
					if (!m_Stop.load (std::memory_order_relaxed)) WaitForSingleObject (m_StopEvent, 100);
				}
			}
		}
		catch (...)
		{
			// A worker allocation failure must not unwind through std::thread
			// and terminate the daemon.
		}
		ClosePipeInstance (pipe);
	}

	bool Server::Impl::ConnectClient (HANDLE pipe)
	{
		HandlePtr event (CreateEventW (nullptr, TRUE, FALSE, nullptr));
		if (!event)
		{
			LogPrint (eLogWarning, "TUI: Can't create connect event: ", Win32ErrorText (GetLastError ()));
			return false;
		}
		OVERLAPPED overlapped { };
		overlapped.hEvent = event.get ();

		BOOL result = ConnectNamedPipe (pipe, &overlapped);
		if (result) return true;

		DWORD error = GetLastError ();
		if (error == ERROR_PIPE_CONNECTED) return true;
		if (error != ERROR_IO_PENDING)
		{
			LogPrint (eLogWarning, "TUI: ConnectNamedPipe: ", Win32ErrorText (error));
			return false;
		}

		bool connected = false;
		for (;;)
		{
			HANDLE handles[2] = { overlapped.hEvent, m_StopEvent };
			DWORD wait = WaitForMultipleObjects (2, handles, FALSE, PIPE_POLL_MS);
			if (wait == WAIT_OBJECT_0)
			{
				DWORD transferred = 0;
				if (GetOverlappedResult (pipe, &overlapped, &transferred, FALSE))
					connected = true;
				else
				{
					error = GetLastError ();
					if (error != ERROR_OPERATION_ABORTED && error != ERROR_PIPE_NOT_CONNECTED)
						LogPrint (eLogWarning, "TUI: ConnectNamedPipe completion: ", Win32ErrorText (error));
				}
				break;
			}
			if (wait == WAIT_OBJECT_0 + 1)
			{
				CancelIoEx (pipe, &overlapped);
				DWORD transferred = 0;
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				break;
			}
			if (wait == WAIT_FAILED)
			{
				const DWORD waitError = GetLastError ();
				CancelIoEx (pipe, &overlapped);
				DWORD transferred = 0;
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				LogPrint (eLogWarning, "TUI: WaitForMultipleObjects(connect): ", Win32ErrorText (waitError));
				break;
			}
		}

		return connected;
	}

	bool Server::Impl::WaitForIo (
		HANDLE pipe, OVERLAPPED & overlapped, DWORD timeoutMs, DWORD & transferred, bool logTimeout)
	{
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeoutMs);
		for (;;)
		{
			if (m_Stop.load (std::memory_order_relaxed))
			{
				CancelIoEx (pipe, &overlapped);
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				return false;
			}

			auto remaining
				= std::chrono::duration_cast<std::chrono::milliseconds> (deadline - std::chrono::steady_clock::now ())
					  .count ();
			if (remaining <= 0)
			{
				CancelIoEx (pipe, &overlapped);
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				if (logTimeout) LogPrint (eLogWarning, "TUI: Named pipe I/O timed out");
				return false;
			}

			DWORD waitMs = static_cast<DWORD> (std::min<int64_t> (remaining, PIPE_POLL_MS));
			HANDLE handles[2] = { overlapped.hEvent, m_StopEvent };
			DWORD wait = WaitForMultipleObjects (2, handles, FALSE, waitMs);
			if (wait == WAIT_OBJECT_0)
			{
				if (GetOverlappedResult (pipe, &overlapped, &transferred, FALSE)) return true;
				DWORD error = GetLastError ();
				if (error != ERROR_OPERATION_ABORTED && error != ERROR_BROKEN_PIPE && error != ERROR_PIPE_NOT_CONNECTED
					&& error != ERROR_NO_DATA)
					LogPrint (eLogWarning, "TUI: Named pipe I/O: ", Win32ErrorText (error));
				return false;
			}
			if (wait == WAIT_OBJECT_0 + 1)
			{
				CancelIoEx (pipe, &overlapped);
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				return false;
			}
			if (wait == WAIT_FAILED)
			{
				const DWORD waitError = GetLastError ();
				CancelIoEx (pipe, &overlapped);
				GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
				LogPrint (eLogWarning, "TUI: WaitForMultipleObjects(I/O): ", Win32ErrorText (waitError));
				return false;
			}
		}
	}

	bool Server::Impl::SendAll (
		HANDLE pipe, HANDLE ioEvent, std::string_view data, std::chrono::steady_clock::time_point deadline)
	{
		while (!data.empty ())
		{
			if (m_Stop.load (std::memory_order_relaxed)) return false;
			const auto now = std::chrono::steady_clock::now ();
			if (now >= deadline) return false;
			const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count ();
			if (remaining <= 0) return false;
			const DWORD ioTimeout = static_cast<DWORD> (
				std::min<int64_t> (std::max<int64_t> (remaining, 1), static_cast<int64_t> (PIPE_IO_TIMEOUT_MS)));

			OVERLAPPED overlapped { };
			overlapped.hEvent = ioEvent;
			ResetEvent (ioEvent);

			DWORD written = 0;
			BOOL result = WriteFile (pipe, data.data (), static_cast<DWORD> (data.size ()), &written, &overlapped);
			if (!result)
			{
				DWORD error = GetLastError ();
				if (error != ERROR_IO_PENDING)
				{
					if (error != ERROR_BROKEN_PIPE && error != ERROR_PIPE_NOT_CONNECTED && error != ERROR_NO_DATA
						&& error != ERROR_OPERATION_ABORTED)
						LogPrint (eLogWarning, "TUI: Named pipe write: ", Win32ErrorText (error));
					return false;
				}
				if (!WaitForIo (pipe, overlapped, ioTimeout, written)) return false;
			}
			if (!written) return false;
			data.remove_prefix (static_cast<size_t> (written));
		}
		return true;
	}

	void Server::Impl::HandleClient (HANDLE pipe)
	{
		HandlePtr ioEvent (CreateEventW (nullptr, TRUE, FALSE, nullptr));
		if (!ioEvent)
		{
			LogPrint (eLogWarning, "TUI: Can't create client I/O event: ", Win32ErrorText (GetLastError ()));
			return;
		}

		// A per-client allocation failure must not escape into std::thread
		// and terminate the daemon. Dispatch() already contains subsystem
		// exceptions; this guard covers buffering and response framing.
		try
		{
			// A pipe instance serves successive clients authorized by the
			// pipe DACL at connect time; the HANDLE alone cannot identify
			// a live connection.
			const auto owner = NewHostsOwner ();
			const auto connectionDeadline = std::chrono::steady_clock::now () + PIPE_MAX_CONNECTION_DURATION;
			const auto sendDeadline = [&connectionDeadline] ()
			{ return std::min (connectionDeadline, std::chrono::steady_clock::now () + PIPE_SEND_TIMEOUT); };
			size_t requests = 0;
			std::string pending;
			pending.reserve (MAX_REQUEST_LINE);
			std::array<char, 1024> buffer { };
			const auto handleLine = [&] (std::string_view line) -> bool
			{
				if (m_Stop.load (std::memory_order_relaxed)) return false;
				if (std::chrono::steady_clock::now () >= connectionDeadline) return false;
				if (++requests > PIPE_MAX_REQUESTS_PER_CONNECTION)
				{
					SendAll (pipe, ioEvent.get (),
						MakeErrorResponse (ErrorCode::Internal, "connection request limit reached"), sendDeadline ());
					return false;
				}
				auto response = Dispatch (line, owner);
				if (!SendAll (pipe, ioEvent.get (), response.response, sendDeadline ())) return false;
				return !response.closeConnection;
			};
			while (!m_Stop.load (std::memory_order_relaxed))
			{
				const auto now = std::chrono::steady_clock::now ();
				if (now >= connectionDeadline) break;
				const auto remaining
					= std::chrono::duration_cast<std::chrono::milliseconds> (connectionDeadline - now).count ();
				const DWORD readTimeout = static_cast<DWORD> (
					std::min<int64_t> (std::max<int64_t> (remaining, 1), static_cast<int64_t> (PIPE_IO_TIMEOUT_MS)));

				OVERLAPPED overlapped { };
				overlapped.hEvent = ioEvent.get ();
				ResetEvent (ioEvent.get ());

				DWORD received = 0;
				BOOL result
					= ReadFile (pipe, buffer.data (), static_cast<DWORD> (buffer.size ()), &received, &overlapped);
				if (!result)
				{
					DWORD error = GetLastError ();
					if (error != ERROR_IO_PENDING)
					{
						if (error != ERROR_BROKEN_PIPE && error != ERROR_PIPE_NOT_CONNECTED && error != ERROR_NO_DATA
							&& error != ERROR_OPERATION_ABORTED)
							LogPrint (eLogWarning, "TUI: Named pipe read: ", Win32ErrorText (error));
						break;
					}
					// An idle read timeout is the normal per-client idle close,
					// not a transport fault; only write timeouts are logged.
					if (!WaitForIo (pipe, overlapped, readTimeout, received, false)) break;
				}
				if (!received) break;

				const auto feed = FeedRequestLines (
					pending, std::string_view (buffer.data (), static_cast<size_t> (received)), handleLine);
				if (feed == RequestLineFeed::Stopped) break;
				if (feed == RequestLineFeed::TooLong)
				{
					SendAll (pipe, ioEvent.get (),
						MakeErrorResponse (ErrorCode::MalformedRequest, "request too long"), sendDeadline ());
					break;
				}
			}
		}
		catch (...)
		{
			// The pipe is disconnected by RunWorker(). Do not log from here: a
			// second allocation failure while formatting would terminate.
		}
	}

	Server::Server (std::string endpoint)
		: m_Impl (std::make_unique<Impl> (std::move (endpoint)))
	{
	}

	Server::~Server ()
	{
		Stop ();
	}

	bool Server::Start ()
	{
		return m_Impl && m_Impl->Start ();
	}

	void Server::Stop ()
	{
		if (m_Impl) m_Impl->Stop ();
	}
}
}

#endif // _WIN32
