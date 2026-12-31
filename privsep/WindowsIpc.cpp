/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: WindowsIpc.
 *
 * Implements Windows IPC and confinement: private-DACL named-pipe
 * creation,
 * identity-bound accept, message-mode framed send and receive with
 * correct
 * cancellation reporting, peer identity lookup, and worker spawning
 * with a
 * restricted token or an AppContainer plus a Job Object. An accept is
 * bound to
 * one spawn by PID, session, AppContainer SID and a CSPRNG nonce that
 * the
 * worker proves with a WorkerHello frame before any request is served.
 *
 */

#include "WindowsIpc.h"

#ifdef _WIN32

// The isolation model declares the role table and the AppContainer
// object this
// translation unit consumes. It includes this header itself, so the
// cycle is
// resolved by the include guard.
#include "WindowsIsolation.h"
#include "ReseedVerifier.h"
#include "LogWorker.h"
#include "Modern.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>

#ifndef LUA_TOKEN
#define LUA_TOKEN 0x00000004
#endif
#ifndef JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION
#define JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION 0x00000400
#endif
#ifndef SECURITY_MANDATORY_LOW_RID
#define SECURITY_MANDATORY_LOW_RID 0x00001000
#endif
#ifndef SE_GROUP_INTEGRITY
#define SE_GROUP_INTEGRITY 0x00000020L
#endif
#ifndef SYSTEM_MANDATORY_LABEL_NO_WRITE_UP
#define SYSTEM_MANDATORY_LABEL_NO_WRITE_UP 0x1L
#endif
#ifndef LABEL_SECURITY_INFORMATION
#define LABEL_SECURITY_INFORMATION 0x00000010L
#endif
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

// Mitigation bits and process-creation attributes that older SDK
// headers do
// not name. They are optional hardening: the OS ignores a value it does
// not
// implement, so a fallback definition never weakens another protection.
#ifndef PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON (0x00000001ULL << 12)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON (0x00000001ULL << 16)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON (0x00000001ULL << 20)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON (0x00000001ULL << 24)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON (0x00000001ULL << 32)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON (0x00000001ULL << 36)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE
#define PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE 0x00000001ULL
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_SEHOP_ENABLE
#define PROCESS_CREATION_MITIGATION_POLICY_SEHOP_ENABLE 0x00000004ULL
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_FORCE_RELOCATE_IMAGES_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_FORCE_RELOCATE_IMAGES_ALWAYS_ON (0x00000001ULL << 8)
#endif
#ifndef PROCESS_CREATION_MITIGATION_POLICY_CONTROL_FLOW_GUARD_ALWAYS_ON
#define PROCESS_CREATION_MITIGATION_POLICY_CONTROL_FLOW_GUARD_ALWAYS_ON (0x00000001ULL << 40)
#endif
#ifndef PROC_THREAD_ATTRIBUTE_JOB_LIST
#define PROC_THREAD_ATTRIBUTE_JOB_LIST ProcThreadAttributeValue (13, FALSE, TRUE, FALSE)
#endif
#ifndef PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES
#define PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES ProcThreadAttributeValue (9, FALSE, TRUE, FALSE)
#endif
#ifndef PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY
#define PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY ProcThreadAttributeValue (15, FALSE, TRUE, FALSE)
#endif
#ifndef PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT
#define PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT 0x00000001
#endif
#if defined(NTDDI_WIN10_RS5) && defined(NTDDI_VERSION) && NTDDI_VERSION >= NTDDI_WIN10_RS5
#define I2PD_TOKEN_IS_LESS_PRIVILEGED_APPCONTAINER TokenIsLessPrivilegedAppContainer
#else
// TokenIsLessPrivilegedAppContainer was added in the Windows 10 1809
// SDK. The
// information class value is stable ABI, and a failed query is treated
// as
// "not a low-privilege container" rather than as a fatal error.
#define I2PD_TOKEN_IS_LESS_PRIVILEGED_APPCONTAINER static_cast<TOKEN_INFORMATION_CLASS> (46)
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include <type_traits>
#include <vector>

namespace i2p::privsep
{
bool IsAbsoluteWindowsExecutablePath (const std::wstring & path)
{
	if (path.size () < 3 || path.find (L'\0') != std::wstring::npos) return false;
	const auto asciiLetter = [] (wchar_t ch) { return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z'); };
	if (asciiLetter (path[0]) && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) return true;
	if (path[0] != L'\\' || path[1] != L'\\') return false;
	if (path.size () >= 4 && path[2] == L'?' && path[3] == L'\\')
	{
		if (path.size () >= 7 && asciiLetter (path[4]) && path[5] == L':' && (path[6] == L'\\' || path[6] == L'/'))
			return true;
		return path.size () >= 8 && path.compare (4, 4, L"UNC\\") == 0;
	}
	if (path.size () >= 4 && path[2] == L'.' && path[3] == L'\\') return false;
	const auto separator = path.find (L'\\', 2);
	return separator != std::wstring::npos && separator != 2;
}

bool WindowsWorkerRoleHasBackend (WindowsWorkerRole role) noexcept
{
	return role == WindowsWorkerRole::Supervisor || role == WindowsWorkerRole::Log
		|| role == WindowsWorkerRole::Storage || role == WindowsWorkerRole::ReseedVerifier;
}

namespace
{
	constexpr DWORD PIPE_BUFFER_SIZE = 64 * 1024;
	constexpr DWORD PIPE_MAX_INSTANCES = 1;
	/* A hostile same-user connect must never exhaust the accept loop. */
	constexpr unsigned MAX_REJECTED_CONNECTIONS = 16;
	constexpr DWORD REJECTED_CONNECTION_BACKOFF_MS = 25;
	constexpr DWORD WORKER_HELLO_TIMEOUT_MS = 5000;
	constexpr DWORD WORKER_CONTROL_TIMEOUT_MS = 5000;
	constexpr DWORD WORKER_CONNECT_TIMEOUT_MS = 10000;

	WindowsDeadline DeadlineAfter (DWORD timeoutMs)
	{
		return timeoutMs == INFINITE ? WindowsDeadline::max ()
									 : std::chrono::steady_clock::now () + std::chrono::milliseconds (timeoutMs);
	}

	/* Floor the unspent part of a caller-supplied DWORD time budget. */
	DWORD RemainingDeadlineMs (WindowsDeadline deadline)
	{
		if (deadline == WindowsDeadline::max ()) return INFINITE;
		const auto now = std::chrono::steady_clock::now ();
		if (now >= deadline) return 0;
		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (deadline - now).count ();
		// A finite deadline must never turn into the INFINITE sentinel.
		return static_cast<DWORD> (std::min<std::chrono::milliseconds::rep> (remaining, INFINITE - 1));
	}

	struct LocalFreeDeleter
	{
		void operator() (void * pointer) const
		{
			if (pointer) LocalFree (pointer);
		}
	};
	using LocalPtr = std::unique_ptr<void, LocalFreeDeleter>;

	struct HandleCloser
	{
		void operator() (void * handle) const
		{
			if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle (static_cast<HANDLE> (handle));
		}
	};
	using ScopedHandle = std::unique_ptr<void, HandleCloser>;

	bool SidMatchesWellKnownSid (PSID sid, const wchar_t * stringSid)
	{
		if (!sid || !stringSid || !IsValidSid (sid)) return false;
		PSID expected = nullptr;
		if (!ConvertStringSidToSidW (stringSid, &expected)) return false;
		LocalPtr guard (expected);
		return expected && EqualSid (sid, expected) != FALSE;
	}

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

	bool IsLocalPipeName (const std::wstring & name)
	{
		const wchar_t prefix[] = L"\\\\.\\pipe\\";
		if (name.size () < sizeof (prefix) / sizeof (prefix[0]) - 1) return false;
		return CompareStringOrdinal (name.c_str (), static_cast<int> (sizeof (prefix) / sizeof (prefix[0]) - 1), prefix,
				   static_cast<int> (sizeof (prefix) / sizeof (prefix[0]) - 1), TRUE)
			== CSTR_EQUAL;
	}

	/*
	 * True when a value can be interpolated into a single command-line
	 * token.
	 * A quote would break the quoting of the executable and whitespace
	 * would
	 * split the token, so a pipe name or role containing either is refused
	 * before a command line is built.
	 */
	bool IsSafeCommandLineToken (const std::wstring & token)
	{
		if (token.empty ()) return false;
		for (wchar_t ch : token)
		{
			if (ch <= 0x20 || ch == 0x7f) return false;
			if (ch == L'"' || ch == L'\'') return false;
		}
		return true;
	}

	i2p::expected<std::string, std::string> NarrowAscii (const std::wstring & text)
	{
		std::string out;
		out.reserve (text.size ());
		for (wchar_t ch : text)
		{
			if (ch <= 0 || ch > 0x7f) return i2p::unexpected ("value is not ASCII");
			out.push_back (static_cast<char> (ch));
		}
		return out;
	}

	i2p::expected<std::wstring, std::string> WidenAscii (std::string_view text)
	{
		std::wstring out;
		out.reserve (text.size ());
		for (char ch : text)
		{
			const auto value = static_cast<unsigned char> (ch);
			if (value == 0 || value > 0x7f) return i2p::unexpected ("value is not ASCII");
			out.push_back (static_cast<wchar_t> (value));
		}
		return out;
	}

	const wchar_t * RoleName (WindowsWorkerRole role)
	{
		switch (role)
		{
		case WindowsWorkerRole::Supervisor: return L"supervisor";
		case WindowsWorkerRole::Log: return L"log";
		case WindowsWorkerRole::Storage: return L"storage";
		case WindowsWorkerRole::Network: return L"network";
		case WindowsWorkerRole::Crypto: return L"crypto";
		case WindowsWorkerRole::Admin: return L"admin";
		case WindowsWorkerRole::ReseedVerifier: return L"reseed-verifier";
		}
		return L"unknown";
	}

	bool IsKnownRole (WindowsWorkerRole role)
	{
		switch (role)
		{
		case WindowsWorkerRole::Supervisor:
		case WindowsWorkerRole::Log:
		case WindowsWorkerRole::Storage:
		case WindowsWorkerRole::Network:
		case WindowsWorkerRole::Crypto:
		case WindowsWorkerRole::Admin:
		case WindowsWorkerRole::ReseedVerifier: return true;
		}
		return false;
	}

	std::optional<WindowsWorkerRole> RoleFromName (std::string_view name)
	{
		static constexpr std::pair<std::string_view, WindowsWorkerRole> roles[] = {
			{ "supervisor", WindowsWorkerRole::Supervisor },
			{ "log", WindowsWorkerRole::Log },
			{ "storage", WindowsWorkerRole::Storage },
			{ "network", WindowsWorkerRole::Network },
			{ "crypto", WindowsWorkerRole::Crypto },
			{ "admin", WindowsWorkerRole::Admin },
			{ "reseed-verifier", WindowsWorkerRole::ReseedVerifier },
		};
		for (const auto & entry : roles)
			if (entry.first == name) return entry.second;
		return std::nullopt;
	}

	std::wstring CurrentUserSid (std::string & error)
	{
		HANDLE token = nullptr;
		if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token))
		{
			error = "OpenProcessToken: " + Win32ErrorText (GetLastError ());
			return { };
		}
		ScopedHandle tokenGuard (token);
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || size == 0)
		{
			error = "GetTokenInformation(TokenUser,size): " + Win32ErrorText (GetLastError ());
			return { };
		}
		std::vector<BYTE> buffer (size);
		if (!GetTokenInformation (token, TokenUser, buffer.data (), size, &size))
		{
			error = "GetTokenInformation(TokenUser): " + Win32ErrorText (GetLastError ());
			return { };
		}
		auto * user = reinterpret_cast<TOKEN_USER *> (buffer.data ());
		LPWSTR sidString = nullptr;
		if (!ConvertSidToStringSidW (user->User.Sid, &sidString))
		{
			error = "ConvertSidToStringSid: " + Win32ErrorText (GetLastError ());
			return { };
		}
		LocalPtr sidGuard (sidString);
		return std::wstring (sidString);
	}

	/*
	 * Validate one SID string before it is interpolated into an SDDL DACL.
	 * The SDDL grammar is text, so a `)` or `;` in the value would close
	 * the
	 * ACE and let a caller inject unrelated access.
	 */
	bool IsValidSidString (const std::wstring & sid)
	{
		if (sid.size () < 4 || sid.size () > 184) return false;
		if (sid.compare (0, 4, L"S-1-") != 0) return false;
		for (wchar_t ch : sid)
		{
			if (ch == L'(' || ch == L')' || ch == L';' || ch == L'"' || ch == L'\'' || ch <= 0x20 || ch == 0x7f)
				return false;
		}
		return true;
	}

	bool HasLowIntegrityMandatoryLabel (PACL sacl)
	{
		if (!sacl) return false;
		ACL_SIZE_INFORMATION info { };
		if (!GetAclInformation (sacl, &info, sizeof (info), AclSizeInformation)) return false;
		bool lowLabel = false;
		for (DWORD index = 0; index < info.AceCount; ++index)
		{
			void * raw = nullptr;
			if (!GetAce (sacl, index, &raw) || !raw) return false;
			const auto * header = static_cast<const ACE_HEADER *> (raw);
			if (header->AceType != SYSTEM_MANDATORY_LABEL_ACE_TYPE) return false;
			const auto * ace = static_cast<const SYSTEM_MANDATORY_LABEL_ACE *> (raw);
			PSID labelSid = reinterpret_cast<PSID> (const_cast<DWORD *> (&ace->SidStart));
			if ((ace->Mask & SYSTEM_MANDATORY_LABEL_NO_WRITE_UP) == 0
				|| !SidMatchesWellKnownSid (labelSid, L"S-1-16-4096"))
				continue;
			lowLabel = true;
		}
		return lowLabel;
	}

	bool BuildPipeSecurity (const std::wstring & userSid, const std::wstring & extraSid, bool lowIntegrityPeer,
		PSECURITY_DESCRIPTOR & descriptor, std::string & error)
	{
		auto sddl = BuildWindowsPipeSddl (userSid, extraSid, lowIntegrityPeer);
		if (!sddl)
		{
			error = sddl.error ();
			return false;
		}
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				sddl->c_str (), SDDL_REVISION_1, &descriptor, nullptr))
		{
			error = "ConvertStringSecurityDescriptorToSecurityDescriptor: " + Win32ErrorText (GetLastError ());
			return false;
		}
		BOOL present = FALSE;
		BOOL defaulted = FALSE;
		PACL dacl = nullptr;
		if (!GetSecurityDescriptorDacl (descriptor, &present, &dacl, &defaulted) || !present || !dacl)
		{
			error = "pipe security descriptor has no DACL";
			LocalFree (descriptor);
			descriptor = nullptr;
			return false;
		}
		// The SDDL "D:P" prefix has already marked the DACL protected. Do not
		// call SetSecurityDescriptorControl on a self-relative descriptor;
		// the
		// API expects an absolute descriptor.
		SECURITY_DESCRIPTOR_CONTROL control = 0;
		DWORD revision = 0;
		if (!GetSecurityDescriptorControl (descriptor, &control, &revision) || !(control & SE_DACL_PROTECTED))
		{
			error = "pipe security descriptor DACL is not protected";
			LocalFree (descriptor);
			descriptor = nullptr;
			return false;
		}
		if (lowIntegrityPeer || !extraSid.empty ())
		{
			BOOL saclPresent = FALSE;
			BOOL saclDefaulted = FALSE;
			PACL sacl = nullptr;
			if (!GetSecurityDescriptorSacl (descriptor, &saclPresent, &sacl, &saclDefaulted) || !saclPresent || !sacl)
			{
				error = "pipe security descriptor has no low-integrity SACL";
				LocalFree (descriptor);
				descriptor = nullptr;
				return false;
			}
			bool lowLabel = false;
			ACL_SIZE_INFORMATION info { };
			if (!GetAclInformation (sacl, &info, sizeof (info), AclSizeInformation))
			{
				error = "pipe security descriptor SACL is unreadable";
				LocalFree (descriptor);
				descriptor = nullptr;
				return false;
			}
			for (DWORD index = 0; index < info.AceCount; ++index)
			{
				void * raw = nullptr;
				if (!GetAce (sacl, index, &raw) || !raw)
				{
					error = "pipe security descriptor SACL ACE is unreadable";
					LocalFree (descriptor);
					descriptor = nullptr;
					return false;
				}
				const auto * header = static_cast<const ACE_HEADER *> (raw);
				if (header->AceType != SYSTEM_MANDATORY_LABEL_ACE_TYPE)
				{
					error = "pipe security descriptor SACL contains a non-label ACE";
					LocalFree (descriptor);
					descriptor = nullptr;
					return false;
				}
				const auto * ace = static_cast<const SYSTEM_MANDATORY_LABEL_ACE *> (raw);
				PSID labelSid = reinterpret_cast<PSID> (const_cast<DWORD *> (&ace->SidStart));
				if ((ace->Mask & SYSTEM_MANDATORY_LABEL_NO_WRITE_UP) == 0
					|| !SidMatchesWellKnownSid (labelSid, L"S-1-16-4096"))
					continue;
				lowLabel = true;
			}
			if (!lowLabel)
			{
				error = "pipe security descriptor lacks the low-integrity no-write-up label";
				LocalFree (descriptor);
				descriptor = nullptr;
				return false;
			}
		}
		return true;
	}

	std::wstring NormalizeEndpoint (std::string_view endpoint)
	{
		while (!endpoint.empty () && (endpoint.front () == ' ' || endpoint.front () == '\t'))
			endpoint.remove_prefix (1);
		while (!endpoint.empty () && (endpoint.back () == ' ' || endpoint.back () == '\t')) endpoint.remove_suffix (1);
		std::wstring result;
		result.reserve (endpoint.size ());
		for (unsigned char ch : endpoint)
		{
			if (ch == '/') ch = '\\';
			if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char> (ch - 'A' + 'a');
			result.push_back (static_cast<wchar_t> (ch));
		}
		while (!result.empty () && result.back () == L'\\') result.pop_back ();
		return result;
	}

	i2p::expected<void, std::string> SetPipeMessageMode (HANDLE pipe)
	{
		DWORD mode = PIPE_READMODE_MESSAGE;
		if (!SetNamedPipeHandleState (pipe, &mode, nullptr, nullptr))
			return i2p::unexpected ("SetNamedPipeHandleState: " + Win32ErrorText (GetLastError ()));
		return { };
	}

	/*
	 * Outcome of one overlapped operation.
	 *
	 * `completed` means the operation finished successfully with
	 * `transferred`
	 * bytes and the record must be delivered. `cancelled` means the
	 * deadline
	 * expired and the operation was reaped without data. Anything else
	 * sets
	 * `error`.
	 */
	struct OverlappedOutcome
	{
		bool completed = false;
		bool cancelled = false;
		DWORD transferred = 0;
		DWORD error = 0;
	};

	/*
	 * Wait for one overlapped pipe operation and reap it before returning.
	 *
	 * A record that completed in the same instant as its deadline must not
	 * be
	 * discarded: message-mode pipes transfer whole records, so a
	 * completion
	 * observed after CancelIoEx is real data rather than a partial write.
	 * Only
	 * ERROR_OPERATION_ABORTED, ERROR_NOT_FOUND or a successful completion
	 * with
	 * zero bytes map to `cancelled`, and `emptyCompletionIsSuccess` marks
	 * the
	 * operations (ConnectNamedPipe) whose successful completion transfers
	 * no
	 * bytes at all.
	 *
	 * The OVERLAPPED and the caller's buffer stay owned by the kernel
	 * until the
	 * operation is reaped, so the post-cancel wait is unconditional:
	 * returning
	 * earlier would hand the kernel a dangling stack object.
	 */
	OverlappedOutcome WaitOverlappedUntil (
		HANDLE pipe, OVERLAPPED & overlapped, WindowsDeadline deadline, bool emptyCompletionIsSuccess = false)
	{
		OverlappedOutcome outcome;
		const DWORD wait = WaitForSingleObject (overlapped.hEvent, RemainingDeadlineMs (deadline));
		if (wait == WAIT_OBJECT_0)
		{
			if (GetOverlappedResult (pipe, &overlapped, &outcome.transferred, FALSE))
			{
				outcome.completed = true;
				return outcome;
			}
			outcome.error = GetLastError ();
			return outcome;
		}
		// A failed wait does not complete the I/O. Save that diagnostic
		// before cancellation changes GetLastError, then reap the operation
		// before releasing its OVERLAPPED and caller-owned buffer.
		const DWORD waitError = wait == WAIT_FAILED ? GetLastError () : ERROR_SUCCESS;
		// Cancellation races with completion; ERROR_NOT_FOUND from
		// CancelIoEx alone does not prove the operation has been reaped.
		(void)CancelIoEx (pipe, &overlapped);
		DWORD transferred = 0;
		const BOOL completed = GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
		const DWORD completionError = completed ? ERROR_SUCCESS : GetLastError ();
		if (waitError != ERROR_SUCCESS)
		{
			outcome.error = waitError;
			return outcome;
		}
		if (completed)
		{
			if (transferred > 0 || emptyCompletionIsSuccess)
			{
				outcome.completed = true;
				outcome.transferred = transferred;
			}
			else
				outcome.cancelled = true;
			return outcome;
		}
		if (completionError == ERROR_OPERATION_ABORTED || completionError == ERROR_NOT_FOUND)
		{
			outcome.cancelled = true;
			return outcome;
		}
		outcome.error = completionError;
		return outcome;
	}

	/*
	 * The Windows pipe transport has no descriptor channel, so a type
	 * whose
	 * registry row requires a descriptor can never be satisfied here.
	 */
	bool RequiresDescriptorChannel (MessageType type)
	{
		switch (DescriptorPolicyFor (type))
		{
		case DescriptorPolicy::RequiredFile:
		case DescriptorPolicy::RequiredDirectory:
		case DescriptorPolicy::RequiredSocket: return true;
		case DescriptorPolicy::None:
		case DescriptorPolicy::OptionalFile:
		case DescriptorPolicy::OptionalDirectory:
		case DescriptorPolicy::OptionalSocket: return false;
		}
		return false;
	}

	/* Compare nonces without early exit on a differing byte. */
	bool ConstantTimeEqual (std::string_view left, std::string_view right)
	{
		if (left.size () != right.size ()) return false;
		unsigned char difference = 0;
		for (size_t i = 0; i < left.size (); ++i)
			difference |= static_cast<unsigned char> (left[i]) ^ static_cast<unsigned char> (right[i]);
		return difference == 0;
	}

	bool SidToString (const void * sid, std::wstring & out)
	{
		if (!sid) return false;
		LPWSTR text = nullptr;
		if (!ConvertSidToStringSidW (const_cast<PSID> (sid), &text)) return false;
		LocalPtr guard (text);
		out.assign (text);
		return true;
	}

	bool TokenUserSid (HANDLE token, std::wstring & out)
	{
		DWORD size = 0;
		GetTokenInformation (token, TokenUser, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || size == 0) return false;
		std::vector<BYTE> buffer (size);
		if (!GetTokenInformation (token, TokenUser, buffer.data (), size, &size)) return false;
		auto * user = reinterpret_cast<TOKEN_USER *> (buffer.data ());
		return SidToString (user->User.Sid, out);
	}

	bool TokenDword (HANDLE token, TOKEN_INFORMATION_CLASS infoClass, DWORD & value)
	{
		DWORD size = sizeof (value);
		return GetTokenInformation (token, infoClass, &value, size, &size) != FALSE;
	}

	bool TokenAppContainerSid (HANDLE token, std::wstring & out)
	{
		DWORD size = 0;
		GetTokenInformation (token, ::TokenAppContainerSid, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || size == 0) return false;
		std::vector<BYTE> buffer (size);
		if (!GetTokenInformation (token, ::TokenAppContainerSid, buffer.data (), size, &size)) return false;
		auto * info = reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION *> (buffer.data ());
		return SidToString (info->TokenAppContainer, out);
	}

	bool TokenIntegrityLevel (HANDLE token, DWORD & rid)
	{
		DWORD size = 0;
		GetTokenInformation (token, ::TokenIntegrityLevel, nullptr, 0, &size);
		if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || size == 0) return false;
		std::vector<BYTE> buffer (size);
		if (!GetTokenInformation (token, ::TokenIntegrityLevel, buffer.data (), size, &size)) return false;
		auto * label = reinterpret_cast<TOKEN_MANDATORY_LABEL *> (buffer.data ());
		if (!label->Label.Sid) return false;
		const auto * count = GetSidSubAuthorityCount (label->Label.Sid);
		if (!count || *count == 0) return false;
		const auto * subAuthority = GetSidSubAuthority (label->Label.Sid, *count - 1);
		if (!subAuthority) return false;
		rid = *subAuthority;
		return true;
	}

	bool SidMatchesWellKnownType (PSID sid, WELL_KNOWN_SID_TYPE type)
	{
		if (!sid || !IsValidSid (sid)) return false;
		BYTE buffer[SECURITY_MAX_SID_SIZE] { };
		DWORD size = static_cast<DWORD> (sizeof (buffer));
		return CreateWellKnownSid (type, nullptr, buffer, &size) && EqualSid (sid, buffer) != FALSE;
	}

	/*
	 * Require the benign SeChangeNotifyPrivilege enabled (Windows named-pipe
	 * CreateFile requires it) and reject every other retained privilege: the
	 * worker must not be able to re-enable a useful privilege by opening its
	 * own token.
	 */
	bool TokenHasNoPrivileges (HANDLE token, std::string & error)
	{
		DWORD size = 0;
		if (!GetTokenInformation (token, ::TokenPrivileges, nullptr, 0, &size))
		{
			const DWORD code = GetLastError ();
			if (code != ERROR_INSUFFICIENT_BUFFER)
			{
				error = "GetTokenInformation(TokenPrivileges,size): " + Win32ErrorText (code);
				return false;
			}
		}
		if (size < sizeof (TOKEN_PRIVILEGES)) size = sizeof (TOKEN_PRIVILEGES);
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		if (!GetTokenInformation (token, ::TokenPrivileges, buffer.data (), size, &returned))
		{
			error = "GetTokenInformation(TokenPrivileges): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (returned < offsetof (TOKEN_PRIVILEGES, Privileges))
		{
			error = "worker token privilege list is truncated";
			return false;
		}
		const auto * privileges = reinterpret_cast<const TOKEN_PRIVILEGES *> (buffer.data ());
		const size_t maximumCount = (returned - offsetof (TOKEN_PRIVILEGES, Privileges)) / sizeof (LUID_AND_ATTRIBUTES);
		if (privileges->PrivilegeCount > maximumCount)
		{
			error = "worker token privilege list is malformed";
			return false;
		}
		LUID changeNotify { };
		if (!LookupPrivilegeValueW (nullptr, L"SeChangeNotifyPrivilege", &changeNotify))
		{
			error = "LookupPrivilegeValue(SeChangeNotifyPrivilege): " + Win32ErrorText (GetLastError ());
			return false;
		}
		bool changeNotifyFound = false;
		for (DWORD index = 0; index < privileges->PrivilegeCount; ++index)
		{
			const auto & entry = privileges->Privileges[index];
			if (entry.Luid.LowPart == changeNotify.LowPart && entry.Luid.HighPart == changeNotify.HighPart)
			{
				if ((entry.Attributes & SE_PRIVILEGE_ENABLED) == 0)
				{
					error = "worker token SeChangeNotifyPrivilege is not enabled";
					return false;
				}
				changeNotifyFound = true;
				continue;
			}
			error = "worker token retained one or more usable privileges";
			return false;
		}
		if (!changeNotifyFound)
		{
			error = "worker token is missing SeChangeNotifyPrivilege";
			return false;
		}
		return true;
	}

	bool TokenHasSafeRestrictingSids (HANDLE token, PSID userSid, std::string & error)
	{
		if (!userSid || !IsValidSid (userSid))
		{
			error = "worker token has no valid user SID";
			return false;
		}
		BYTE usersBuffer[SECURITY_MAX_SID_SIZE] { };
		DWORD usersSize = static_cast<DWORD> (sizeof (usersBuffer));
		if (!CreateWellKnownSid (WinBuiltinUsersSid, nullptr, usersBuffer, &usersSize))
		{
			error = "CreateWellKnownSid(Users): " + Win32ErrorText (GetLastError ());
			return false;
		}
		BYTE worldBuffer[SECURITY_MAX_SID_SIZE] { };
		DWORD worldSize = static_cast<DWORD> (sizeof (worldBuffer));
		if (!CreateWellKnownSid (WinWorldSid, nullptr, worldBuffer, &worldSize))
		{
			error = "CreateWellKnownSid(Everyone): " + Win32ErrorText (GetLastError ());
			return false;
		}
		BYTE restrictedBuffer[SECURITY_MAX_SID_SIZE] { };
		DWORD restrictedSize = static_cast<DWORD> (sizeof (restrictedBuffer));
		if (!CreateWellKnownSid (WinRestrictedCodeSid, nullptr, restrictedBuffer, &restrictedSize))
		{
			error = "CreateWellKnownSid(Restricted): " + Win32ErrorText (GetLastError ());
			return false;
		}
		DWORD size = 0;
		if (!GetTokenInformation (token, ::TokenRestrictedSids, nullptr, 0, &size)
			&& GetLastError () != ERROR_INSUFFICIENT_BUFFER)
		{
			error = "GetTokenInformation(TokenRestrictedSids,size): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (size < sizeof (TOKEN_GROUPS))
		{
			error = "worker restricted token has no restricting SID list";
			return false;
		}
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		if (!GetTokenInformation (token, ::TokenRestrictedSids, buffer.data (), size, &returned))
		{
			error = "GetTokenInformation(TokenRestrictedSids): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (returned < sizeof (TOKEN_GROUPS))
		{
			error = "worker restricted SID list is truncated";
			return false;
		}
		const auto * groups = reinterpret_cast<const TOKEN_GROUPS *> (buffer.data ());
		const size_t maximumCount = (returned - offsetof (TOKEN_GROUPS, Groups)) / sizeof (SID_AND_ATTRIBUTES);
		if (groups->GroupCount > maximumCount)
		{
			error = "worker restricted SID list is malformed";
			return false;
		}
		bool userFound = false;
		bool usersFound = false;
		bool worldFound = false;
		bool restrictedFound = false;
		for (DWORD index = 0; index < groups->GroupCount; ++index)
		{
			PSID sid = groups->Groups[index].Sid;
			if (!sid || !IsValidSid (sid))
			{
				error = "worker restricted SID entry is invalid";
				return false;
			}
			if (EqualSid (sid, userSid))
			{
				userFound = true;
				continue;
			}
			if (EqualSid (sid, reinterpret_cast<PSID> (usersBuffer)))
			{
				usersFound = true;
				continue;
			}
			if (EqualSid (sid, reinterpret_cast<PSID> (worldBuffer)))
			{
				worldFound = true;
				continue;
			}
			if (EqualSid (sid, reinterpret_cast<PSID> (restrictedBuffer)))
			{
				restrictedFound = true;
				continue;
			}
			error = "worker restricted SID list contains an unexpected SID";
			return false;
		}
		if (!userFound || !usersFound || !worldFound || !restrictedFound)
		{
			error = "worker restricted token does not carry the user, Users, Everyone and Restricted restricting SIDs";
			return false;
		}
		return true;
	}

	bool TokenHasPrivateDefaultDacl (HANDLE token, PSID userSid, std::string & error)
	{
		if (!userSid || !IsValidSid (userSid))
		{
			error = "worker token has no valid user SID";
			return false;
		}
		DWORD size = 0;
		if (!GetTokenInformation (token, ::TokenDefaultDacl, nullptr, 0, &size)
			&& GetLastError () != ERROR_INSUFFICIENT_BUFFER)
		{
			error = "GetTokenInformation(TokenDefaultDacl,size): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (size < sizeof (TOKEN_DEFAULT_DACL))
		{
			error = "worker token has no default DACL";
			return false;
		}
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		if (!GetTokenInformation (token, ::TokenDefaultDacl, buffer.data (), size, &returned))
		{
			error = "GetTokenInformation(TokenDefaultDacl): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (returned < sizeof (TOKEN_DEFAULT_DACL))
		{
			error = "worker token default DACL is truncated";
			return false;
		}
		const auto * info = reinterpret_cast<const TOKEN_DEFAULT_DACL *> (buffer.data ());
		PACL dacl = info->DefaultDacl;
		if (!dacl)
		{
			error = "worker token default DACL is null";
			return false;
		}
		ACL_SIZE_INFORMATION aclInfo { };
		if (!GetAclInformation (dacl, &aclInfo, sizeof (aclInfo), AclSizeInformation))
		{
			error = "worker token default DACL is unreadable";
			return false;
		}
		bool userFound = false;
		bool systemFound = false;
		for (DWORD index = 0; index < aclInfo.AceCount; ++index)
		{
			void * raw = nullptr;
			if (!GetAce (dacl, index, &raw) || !raw)
			{
				error = "worker token default DACL ACE is unreadable";
				return false;
			}
			const auto * ace = static_cast<const ACCESS_ALLOWED_ACE *> (raw);
			if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE)
			{
				error = "worker token default DACL contains a non-allow ACE";
				return false;
			}
			PSID sid = reinterpret_cast<PSID> (const_cast<DWORD *> (&ace->SidStart));
			const bool isUser = EqualSid (sid, userSid) != FALSE;
			const bool isSystem = SidMatchesWellKnownSid (sid, L"S-1-5-18");
			if (isUser) userFound = true;
			if (isSystem) systemFound = true;
			if (!isUser && !isSystem)
			{
				error = "worker token default DACL grants an unexpected principal";
				return false;
			}
		}
		if (!userFound || !systemFound)
		{
			error = "worker token default DACL must grant both the user and SYSTEM";
			return false;
		}
		return true;
	}

	bool TokenCapabilitiesMatch (HANDLE token, bool expectInternet, bool expectPrivateNetwork, std::string & error)
	{
		DWORD size = 0;
		const BOOL sized = GetTokenInformation (token, ::TokenCapabilities, nullptr, 0, &size);
		if (!sized && GetLastError () != ERROR_INSUFFICIENT_BUFFER)
		{
			error = "GetTokenInformation(TokenCapabilities,size): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (sized && size == 0)
		{
			if (expectInternet || expectPrivateNetwork)
			{
				error = "worker token capability SIDs do not match the role policy";
				return false;
			}
			return true;
		}
		if (size < offsetof (TOKEN_GROUPS, Groups)) size = offsetof (TOKEN_GROUPS, Groups);
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		bool read = false;
		for (unsigned attempt = 0; attempt < 2; ++attempt)
		{
			if (GetTokenInformation (token, ::TokenCapabilities, buffer.data (), size, &returned))
			{
				read = true;
				break;
			}
			if (GetLastError () != ERROR_INSUFFICIENT_BUFFER) break;
			if (returned < offsetof (TOKEN_GROUPS, Groups)) returned = offsetof (TOKEN_GROUPS, Groups);
			size = returned;
			buffer.resize (size);
		}
		if (!read)
		{
			error = "GetTokenInformation(TokenCapabilities): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (returned == 0)
		{
			if (expectInternet || expectPrivateNetwork)
			{
				error = "worker token capability SIDs do not match the role policy";
				return false;
			}
			return true;
		}
		if (returned < offsetof (TOKEN_GROUPS, Groups))
		{
			error = "worker token capability list is truncated";
			return false;
		}
		const auto * groups = reinterpret_cast<const TOKEN_GROUPS *> (buffer.data ());
		const size_t maximumCount = (returned - offsetof (TOKEN_GROUPS, Groups)) / sizeof (SID_AND_ATTRIBUTES);
		if (groups->GroupCount > maximumCount)
		{
			error = "worker token capability list is malformed";
			return false;
		}
		unsigned internetCount = 0;
		unsigned privateNetworkCount = 0;
		for (DWORD index = 0; index < groups->GroupCount; ++index)
		{
			const auto & entry = groups->Groups[index];
			PSID sid = entry.Sid;
			if (!sid || !IsValidSid (sid))
			{
				error = "worker token capability entry is invalid";
				return false;
			}
			const bool internet = SidMatchesWellKnownType (sid, WinCapabilityInternetClientSid);
			const bool privateNetwork = SidMatchesWellKnownType (sid, WinCapabilityPrivateNetworkClientServerSid);
			if (!internet && !privateNetwork)
			{
				error = "worker token carries an unexpected capability SID";
				return false;
			}
			if ((entry.Attributes & SE_GROUP_ENABLED) == 0 || (entry.Attributes & SE_GROUP_USE_FOR_DENY_ONLY) != 0)
			{
				error = "worker token capability is not enabled";
				return false;
			}
			if (internet) ++internetCount;
			if (privateNetwork) ++privateNetworkCount;
		}
		const unsigned expectedInternet = expectInternet ? 1u : 0u;
		const unsigned expectedPrivateNetwork = expectPrivateNetwork ? 1u : 0u;
		if (internetCount != expectedInternet || privateNetworkCount != expectedPrivateNetwork)
		{
			error = "worker token capability SIDs do not match the role policy";
			return false;
		}
		return true;
	}

	bool TokenHasNoEnabledAdminSids (HANDLE token, std::string & error)
	{
		DWORD size = 0;
		const BOOL sized = GetTokenInformation (token, ::TokenGroups, nullptr, 0, &size);
		if (!sized && GetLastError () != ERROR_INSUFFICIENT_BUFFER)
		{
			error = "GetTokenInformation(TokenGroups,size): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (sized && size == 0) return true;
		if (size < offsetof (TOKEN_GROUPS, Groups)) size = offsetof (TOKEN_GROUPS, Groups);
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		bool read = false;
		for (unsigned attempt = 0; attempt < 2; ++attempt)
		{
			if (GetTokenInformation (token, ::TokenGroups, buffer.data (), size, &returned))
			{
				read = true;
				break;
			}
			if (GetLastError () != ERROR_INSUFFICIENT_BUFFER) break;
			if (returned < offsetof (TOKEN_GROUPS, Groups)) returned = offsetof (TOKEN_GROUPS, Groups);
			size = returned;
			buffer.resize (size);
		}
		if (!read)
		{
			error = "GetTokenInformation(TokenGroups): " + Win32ErrorText (GetLastError ());
			return false;
		}
		if (returned == 0) return true;
		if (returned < offsetof (TOKEN_GROUPS, Groups))
		{
			error = "worker token group list is truncated";
			return false;
		}
		const auto * groups = reinterpret_cast<const TOKEN_GROUPS *> (buffer.data ());
		const size_t maximumCount = (returned - offsetof (TOKEN_GROUPS, Groups)) / sizeof (SID_AND_ATTRIBUTES);
		if (groups->GroupCount > maximumCount)
		{
			error = "worker token group list is malformed";
			return false;
		}
		for (DWORD index = 0; index < groups->GroupCount; ++index)
		{
			const auto & entry = groups->Groups[index];
			PSID sid = entry.Sid;
			if (!sid || !IsValidSid (sid))
			{
				error = "worker token group entry is invalid";
				return false;
			}
			const bool elevatedGroup = SidMatchesWellKnownSid (sid, L"S-1-5-32-544")
				|| SidMatchesWellKnownSid (sid, L"S-1-5-32-547");
			if (elevatedGroup && (entry.Attributes & SE_GROUP_ENABLED) != 0
				&& (entry.Attributes & SE_GROUP_USE_FOR_DENY_ONLY) == 0)
			{
				error = "worker token retains an enabled administrative group";
				return false;
			}
		}
		return true;
	}

	/*
	 * Read the identity of the client end of a connected message-mode
	 * pipe.
	 *
	 * The caller must have read the client's bounded first frame before
	 * calling: ImpersonateNamedPipeClient adopts the security context of the
	 * last message read from the pipe. Impersonation is limited to the level
	 * the client granted (the Windows channel connects with
	 * SECURITY_IDENTIFICATION), which is enough to identify the client but
	 * not to act on its behalf. OpenThreadToken uses OpenAsSelf=TRUE so the
	 * token handle is opened against the server process context; the
	 * identification-level client token still yields only identification, and
	 * only TOKEN_QUERY is requested. RevertToSelf always runs before this
	 * function returns; a failure to revert is reported as fatal because the
	 * calling thread would otherwise keep the client identity.
	 */
	i2p::expected<WindowsPeer, std::string> QueryPipeClient (HANDLE pipe, bool & fatal)
	{
		fatal = false;
		WindowsPeer peer;
		if (!GetNamedPipeClientProcessId (pipe, &peer.processId))
			return i2p::unexpected ("GetNamedPipeClientProcessId: " + Win32ErrorText (GetLastError ()));
		if (!GetNamedPipeClientSessionId (pipe, &peer.sessionId))
			return i2p::unexpected ("GetNamedPipeClientSessionId: " + Win32ErrorText (GetLastError ()));
		if (!ImpersonateNamedPipeClient (pipe))
			return i2p::unexpected ("ImpersonateNamedPipeClient: " + Win32ErrorText (GetLastError ()));
		HANDLE token = nullptr;
		const BOOL opened = OpenThreadToken (GetCurrentThread (), TOKEN_QUERY, TRUE, &token);
		const DWORD openError = opened ? 0 : GetLastError ();
		if (!RevertToSelf ())
		{
			if (opened && token) CloseHandle (token);
			fatal = true;
			return i2p::unexpected ("RevertToSelf: " + Win32ErrorText (GetLastError ()));
		}
		if (!opened || !token) return i2p::unexpected ("OpenThreadToken(worker peer): " + Win32ErrorText (openError));
		ScopedHandle tokenGuard (token);

		if (!TokenUserSid (token, peer.userSid))
			return i2p::unexpected ("GetTokenInformation(peer user): " + Win32ErrorText (GetLastError ()));
		DWORD flag = 0;
		peer.appContainer = TokenDword (token, TokenIsAppContainer, flag) && flag != 0;
		peer.lowPrivilegeAppContainer
			= TokenDword (token, I2PD_TOKEN_IS_LESS_PRIVILEGED_APPCONTAINER, flag) && flag != 0;
		if (peer.appContainer && !TokenAppContainerSid (token, peer.appContainerSid))
			return i2p::unexpected ("GetTokenInformation(peer AppContainer SID): " + Win32ErrorText (GetLastError ()));
		if (!TokenIntegrityLevel (token, peer.integrityLevel))
			return i2p::unexpected ("worker peer integrity level is unavailable");
		TOKEN_ELEVATION elevation { };
		DWORD elevationSize = sizeof (elevation);
		peer.elevated = GetTokenInformation (token, TokenElevation, &elevation, elevationSize, &elevationSize)
			&& elevation.TokenIsElevated != 0;
		return peer;
	}

	struct WorkerHelloClaim
	{
		WindowsWorkerRole role = WindowsWorkerRole::Supervisor;
		std::string nonce;
	};

	/*
	 * Read the accepted connection's bounded first frame before any
	 * impersonation. ImpersonateNamedPipeClient adopts the security context of
	 * the last message read from the pipe, so a read must precede it. Parsing
	 * the frame here grants no dispatch authority; identity is checked first
	 * and a mismatch rejects the candidate without a response.
	 */
	bool ReceiveWorkerHelloClaim (WindowsChannel & channel, WindowsDeadline deadline, WorkerHelloClaim & claim,
		std::string & error)
	{
		auto received = channel.ReceiveUntil (deadline);
		if (!received)
		{
			error = received.error ();
			return false;
		}
		if (!received->has_value ())
		{
			error = "worker did not send an identity handshake";
			return false;
		}
		auto decoded = DecodeWorkerHelloFrame (**received);
		if (!decoded)
		{
			error = "worker identity handshake: " + decoded.error ();
			return false;
		}
		claim.role = decoded->first;
		claim.nonce = std::move (decoded->second);
		return true;
	}

	bool MatchesWorkerHello (const WorkerHelloClaim & claim, WindowsWorkerRole expectedRole, std::string_view nonce,
		std::string & error)
	{
		if (claim.role != expectedRole)
		{
			error = "worker identity role does not match the spawned role";
			return false;
		}
		if (!ConstantTimeEqual (claim.nonce, nonce))
		{
			error = "worker identity nonce does not match the spawn nonce";
			return false;
		}
		return true;
	}
}

i2p::expected<std::wstring, std::string> BuildWindowsPipeSddl (
	const std::wstring & userSid, const std::wstring & extraSid, bool lowIntegrityPeer)
{
	if (userSid.empty ()) return i2p::unexpected ("empty process user SID");
	if (!IsValidSidString (userSid)) return i2p::unexpected ("invalid process user SID");
	auto canonical = [] (PSID sid, std::wstring & text) -> bool
	{
		if (!sid || !IsValidSid (sid)) return false;
		LPWSTR encoded = nullptr;
		if (!ConvertSidToStringSidW (sid, &encoded) || !encoded) return false;
		text.assign (encoded);
		LocalFree (encoded);
		return !text.empty ();
	};
	auto broad = [] (PSID sid) -> bool
	{
		for (const wchar_t * wellKnown : { L"S-1-1-0", L"S-1-5-7", L"S-1-5-11", L"S-1-5-4", L"S-1-5-2",
				 L"S-1-2-0", L"S-1-5-32-544", L"S-1-5-32-545", L"S-1-5-32-546", L"S-1-5-32-547", L"S-1-15-2-1",
				 L"S-1-15-2-2" })
			if (SidMatchesWellKnownSid (sid, wellKnown)) return true;
		return false;
	};
	PSID parsedUser = nullptr;
	if (!ConvertStringSidToSidW (userSid.c_str (), &parsedUser) || !parsedUser)
		return i2p::unexpected ("pipe DACL user SID cannot be parsed");
	LocalPtr userGuard (parsedUser);
	if (!IsValidSid (parsedUser)) return i2p::unexpected ("pipe DACL user SID is malformed");
	if (broad (parsedUser)) return i2p::unexpected ("pipe DACL user SID is a broad well-known group");
	std::wstring canonicalUser;
	if (!canonical (parsedUser, canonicalUser)) return i2p::unexpected ("pipe DACL user SID cannot be encoded");
	std::wstring canonicalExtra;
	if (!extraSid.empty ())
	{
		if (!IsValidSidString (extraSid)) return i2p::unexpected ("invalid extra pipe DACL SID");
		PSID parsed = nullptr;
		if (!ConvertStringSidToSidW (extraSid.c_str (), &parsed) || !parsed)
			return i2p::unexpected ("extra pipe DACL SID cannot be parsed");
		LocalPtr guard (parsed);
		if (!IsValidSid (parsed)) return i2p::unexpected ("extra pipe DACL SID is malformed");
		const SID_IDENTIFIER_AUTHORITY * authority = GetSidIdentifierAuthority (parsed);
		const auto * count = GetSidSubAuthorityCount (parsed);
		if (!authority || !count || *count < 8 || authority->Value[5] != 15
			|| *GetSidSubAuthority (parsed, 0) != 2)
			return i2p::unexpected ("extra pipe DACL SID is not an AppContainer package SID");
		if (broad (parsed)) return i2p::unexpected ("extra pipe DACL SID is a broad application package SID");
		if (!canonical (parsed, canonicalExtra))
			return i2p::unexpected ("extra pipe DACL SID cannot be encoded");
	}
	// Protected DACL: only the service user, SYSTEM and at most one
	// AppContainer package SID. There is no Everyone, Authenticated Users,
	// anonymous or ALL APPLICATION PACKAGES ACE. A low-integrity peer needs
	// an explicit low mandatory label with no-write-up; without it the
	// kernel rejects its writes to a default medium-integrity pipe.
	std::wstring sddl = L"D:P(A;;GA;;;" + canonicalUser + L")(A;;GA;;;SY)";
	if (!canonicalExtra.empty ()) sddl += L"(A;;GA;;;" + canonicalExtra + L")";
	if (lowIntegrityPeer || !canonicalExtra.empty ()) sddl += L"S:(ML;;NW;;;LW)";
	return sddl;
}

WindowsHandle::~WindowsHandle ()
{
	Reset ();
}

WindowsHandle::WindowsHandle (WindowsHandle && other) noexcept
	: m_Handle (other.m_Handle)
{
	other.m_Handle = INVALID_HANDLE_VALUE;
}

WindowsHandle & WindowsHandle::operator= (WindowsHandle && other) noexcept
{
	if (this != &other)
	{
		Reset ();
		m_Handle = other.m_Handle;
		other.m_Handle = INVALID_HANDLE_VALUE;
	}
	return *this;
}

void WindowsHandle::Reset (HANDLE handle)
{
	if (IsValid ()) CloseHandle (m_Handle);
	m_Handle = handle;
}

static i2p::expected<std::vector<WindowsHandle>, std::string> PinParents (const std::wstring & path)
{
	if (path.size () < 8 || path.size () >= MAX_PATH || path[1] != L':' || path[2] != L'\\'
		|| path.find (L'\0') != std::wstring::npos || path.find (L':', 2) != std::wstring::npos
		|| path.find (L'/') != std::wstring::npos || GetDriveTypeW (path.substr (0, 3).c_str ()) != DRIVE_FIXED)
		return i2p::unexpected ("expected absolute local path");
	// Keep every ancestor pinned against rename across leaf creation.
	std::vector<WindowsHandle> pins;
	for (size_t pos = 3;;)
	{
		const auto end = path.find (L'\\', pos);
		if (end == pos || (end != std::wstring::npos && (path[end - 1] == L'.' || path[end - 1] == L' ')))
			return i2p::unexpected ("noncanonical directory");
		if (end == std::wstring::npos) break;
		WindowsHandle directory (
			CreateFileW (path.substr (0, end).c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
		BY_HANDLE_FILE_INFORMATION info { };
		if (!directory.IsValid () || !GetFileInformationByHandle (directory.Native (), &info)
			|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
			return i2p::unexpected ("unsafe directory");
		pins.push_back (std::move (directory));
		pos = end + 1;
	}
	return pins;
}

static bool IsPrivateFile (HANDLE file, const std::wstring & sid)
{
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (file) != FILE_TYPE_DISK || !GetFileInformationByHandle (file, &info) || info.nNumberOfLinks != 1
		|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
		return false;
	PSECURITY_DESCRIPTOR actual = nullptr;
	PSID fileOwner = nullptr;
	PACL acl = nullptr;
	if (GetSecurityInfo (file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &fileOwner,
			nullptr, &acl, nullptr, &actual)
		!= ERROR_SUCCESS)
		return false;
	LocalPtr fileSecurity (actual);
	SECURITY_DESCRIPTOR_CONTROL control = 0;
	DWORD revision = 0;
	if (!GetSecurityDescriptorControl (actual, &control, &revision) || !(control & SE_DACL_PROTECTED)) return false;
	std::wstring name;
	if (!acl || !SidToString (fileOwner, name) || name != sid) return false;
	for (DWORD i = 0; i < acl->AceCount; ++i)
	{
		void * raw = nullptr;
		if (!GetAce (acl, i, &raw) || !raw || static_cast<ACE_HEADER *> (raw)->AceType != ACCESS_ALLOWED_ACE_TYPE
			|| !SidToString (&static_cast<ACCESS_ALLOWED_ACE *> (raw)->SidStart, name)
			|| (name != sid && name != L"S-1-5-18"))
			return false;
	}
	return true;
}

static bool IsPrivateDirectory (HANDLE directory, const std::wstring & sid)
{
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (directory) != FILE_TYPE_DISK || !GetFileInformationByHandle (directory, &info)
		|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
		return false;
	PSECURITY_DESCRIPTOR actual = nullptr;
	PSID owner = nullptr;
	PACL acl = nullptr;
	if (GetSecurityInfo (directory, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
			nullptr, &acl, nullptr, &actual)
		!= ERROR_SUCCESS)
		return false;
	LocalPtr guard (actual);
	SECURITY_DESCRIPTOR_CONTROL control = 0;
	DWORD revision = 0;
	if (!GetSecurityDescriptorControl (actual, &control, &revision) || !(control & SE_DACL_PROTECTED)) return false;
	std::wstring name;
	if (!acl || !SidToString (owner, name) || name != sid) return false;
	bool sawUser = false;
	for (DWORD i = 0; i < acl->AceCount; ++i)
	{
		void * raw = nullptr;
		if (!GetAce (acl, i, &raw) || !raw) return false;
		const auto * ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
		if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE
			|| (ace->Header.AceFlags & ~(OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE)) != 0
			|| (ace->Mask & FILE_ALL_ACCESS) != FILE_ALL_ACCESS
			|| !SidToString (&ace->SidStart, name) || (name != sid && name != L"S-1-5-18"))
			return false;
		if (name == sid) sawUser = true;
	}
	return sawUser;
}

static bool IsNonInheritableHandle (HANDLE handle)
{
	DWORD flags = 0;
	return handle && handle != INVALID_HANDLE_VALUE && GetHandleInformation (handle, &flags)
		&& (flags & HANDLE_FLAG_INHERIT) == 0;
}

static i2p::expected<WindowsHandle, std::string> OpenPrivateFile (const std::wstring & path, bool stage)
{
	std::string error;
	const auto sid = CurrentUserSid (error);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	const auto permissions = L"O:" + sid + L"D:P(A;;GA;;;" + sid + L")(A;;GA;;;SY)";
	if (sid.empty ()
		|| !ConvertStringSecurityDescriptorToSecurityDescriptorW (
			permissions.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
		return i2p::unexpected ("cannot build private file ACL");
	LocalPtr owner (descriptor);
	SECURITY_ATTRIBUTES security { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	const DWORD access = stage ? GENERIC_WRITE | DELETE : FILE_APPEND_DATA;
	WindowsHandle file (CreateFileW (path.c_str (), access | FILE_READ_ATTRIBUTES | READ_CONTROL | SYNCHRONIZE,
		stage ? 0 : FILE_SHARE_READ, &security, stage ? CREATE_NEW : OPEN_ALWAYS,
		FILE_FLAG_OPEN_REPARSE_POINT | (stage ? 0u : FILE_FLAG_WRITE_THROUGH), nullptr));
	if (!file.IsValid () || !IsPrivateFile (file.Native (), sid))
		return i2p::unexpected ("unsafe or unavailable private file");
	return file;
}

i2p::expected<WindowsHandle, std::string> OpenWindowsLogFile (const std::wstring & path)
{
	if (!path.ends_with (L".log")) return i2p::unexpected ("expected a log file");
	auto pins = PinParents (path);
	if (!pins) return i2p::unexpected (pins.error ());
	return OpenPrivateFile (path, false);
}

static const wchar_t * RouterSlot (uint8_t id)
{
	switch (id)
	{
	case 1: return L"router.keys";
	case 2: return L"router.info";
	case 3: return L"ntcp2.keys";
	case 4: return L"ssu2.keys";
	default: return nullptr;
	}
}

bool WindowsRouterStorage::Bind (const std::wstring & directory)
{
	if (!m_Root.empty () || directory.size () <= 3) return false;
	auto pins = PinParents (directory + L"\\.openi2pd-router.keys.new");
	if (!pins || pins->empty ()) return false;
	std::string error;
	const auto sid = CurrentUserSid (error);
	if (sid.empty ()) return false;
	WindowsHandle root (CreateFileW (directory.c_str (), FILE_READ_ATTRIBUTES | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
	if (!root.IsValid () || !IsPrivateDirectory (root.Native (), sid)) return false;
	m_Root = directory + L"\\";
	m_Pins = std::move (*pins);
	m_Pins.push_back (std::move (root));
	return true;
}

bool WindowsRouterStorage::Commit (uint8_t id, std::span<const uint8_t> bytes, HANDLE process, uint32_t request,
	const std::function<bool (const Message &)> & exchange) const
{
	const auto name = RouterSlot (id);
	if (m_Root.empty () || !name || bytes.empty () || bytes.size () > 32768 || !process || !request || !exchange)
		return false;
	const auto finalName = m_Root + name;
	std::string error;
	const auto sid = CurrentUserSid (error);
	if (sid.empty ()) return false;
	{
		WindowsHandle previous (CreateFileW (finalName.c_str (), FILE_READ_ATTRIBUTES | READ_CONTROL, FILE_SHARE_READ,
			nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
		if (previous.IsValid () ? !IsPrivateFile (previous.Native (), sid) : GetLastError () != ERROR_FILE_NOT_FOUND)
			return false;
	}
	// The fixed slot is never reused or unlinked by name. A crash
	// residue requires offline inspection by the service operator.
	auto stage = OpenPrivateFile (m_Root + L".openi2pd-" + name + L".new", true);
	if (!stage) return false;
	auto discard = i2p::modern::ScopeExit (
		[&] () noexcept
		{
			FILE_DISPOSITION_INFO removal { TRUE };
			(void)SetFileInformationByHandle (stage->Native (), FileDispositionInfo, &removal, sizeof (removal));
		});
	// Never place key bytes in a pipe frame. Only the worker gets a
	// read-only view, closed before the correlated acknowledgement.
	WindowsHandle section (CreateFileMappingW (
		INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD> (bytes.size ()), nullptr));
	if (!section.IsValid ()) return false;
	auto memory = MapViewOfFile (section.Native (), FILE_MAP_WRITE, 0, 0, bytes.size ());
	if (!memory) return false;
	auto erase = i2p::modern::ScopeExit (
		[&] () noexcept
		{
			SecureZeroMemory (memory, bytes.size ());
			UnmapViewOfFile (memory);
		});
	std::memcpy (memory, bytes.data (), bytes.size ());
	BY_HANDLE_FILE_INFORMATION info { };
	HANDLE file = nullptr, view = nullptr;
	if (!GetFileInformationByHandle (stage->Native (), &info) || info.nNumberOfLinks != 1
		|| !DuplicateHandle (
			GetCurrentProcess (), stage->Native (), process, &file, FILE_GENERIC_WRITE | FILE_READ_ATTRIBUTES, FALSE, 0)
		|| !DuplicateHandle (GetCurrentProcess (), section.Native (), process, &view, FILE_MAP_READ, FALSE, 0))
		return false;
	PayloadWriter payload;
	payload.WriteU8 (id);
	payload.WriteU16 (static_cast<uint16_t> (bytes.size ()));
	payload.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (file)));
	payload.WriteU32 (info.dwVolumeSerialNumber);
	payload.WriteU64BE ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow);
	payload.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (view)));
	if (!exchange ({ MessageType::WindowsRouterWrite, request, payload.Data () })) return false;

	if (!GetFileInformationByHandle (stage->Native (), &info) || info.nNumberOfLinks != 1 || info.nFileSizeHigh
		|| info.nFileSizeLow != bytes.size () || !IsPrivateFile (stage->Native (), sid))
		return false;
	// Publish only the validated staging handle, never a path that
	// could name another file after the worker acknowledged.
	const auto length = static_cast<DWORD> (finalName.size () * sizeof (wchar_t));
	const auto capacity = static_cast<DWORD> (sizeof (FILE_RENAME_INFO) + length);
	LocalPtr buffer (LocalAlloc (LPTR, capacity));
	if (!buffer) return false;
	auto renameInfo = static_cast<FILE_RENAME_INFO *> (buffer.get ());
	renameInfo->ReplaceIfExists = TRUE;
	renameInfo->FileNameLength = length;
	std::memcpy (renameInfo->FileName, finalName.data (), length);
	if (!SetFileInformationByHandle (stage->Native (), FileRenameInfo, renameInfo, capacity)) return false;
	discard.dismiss ();
	return true;
}

std::optional<size_t> WindowsRouterStorage::Read (uint8_t id, std::span<uint8_t> bytes, HANDLE process,
	uint32_t request, const std::function<bool (const Message &)> & exchange) const
{
	const auto name = RouterSlot (id);
	if (m_Root.empty () || !name || !process || !request || !exchange) return std::nullopt;
	const DWORD access = FILE_READ_ATTRIBUTES | SYNCHRONIZE | (bytes.empty () ? 0u : FILE_READ_DATA);
	const auto path = m_Root + name;
	WindowsHandle source (CreateFileW (path.c_str (), access | READ_CONTROL, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
	if (!source.IsValid ())
	{
		if (GetLastError () != ERROR_FILE_NOT_FOUND) return std::nullopt;
		// Require a live, correlated worker even on first startup.
		std::string absent (31, '\0');
		absent[0] = static_cast<char> (id);
		if (!exchange ({ MessageType::WindowsRouterRead, request, absent })) return std::nullopt;
		return 0;
	}
	std::string error;
	const auto sid = CurrentUserSid (error);
	BY_HANDLE_FILE_INFORMATION info { };
	if (sid.empty () || !IsPrivateFile (source.Native (), sid) || !GetFileInformationByHandle (source.Native (), &info)
		|| info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > 32768
		|| (!bytes.empty () && info.nFileSizeLow > bytes.size ()))
		return std::nullopt;

	const auto length = info.nFileSizeLow;
	WindowsHandle section;
	void * memory = nullptr;
	auto wipe = i2p::modern::ScopeExit (
		[&] () noexcept
		{
			if (!memory) return;
			SecureZeroMemory (memory, length);
			UnmapViewOfFile (memory);
		});
	HANDLE file = nullptr, view = nullptr;
	if (!bytes.empty ())
	{
		section.Reset (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, length, nullptr));
		if (!section.IsValid ()) return std::nullopt;
		memory = MapViewOfFile (section.Native (), FILE_MAP_WRITE, 0, 0, length);
		if (!memory
			|| !DuplicateHandle (GetCurrentProcess (), section.Native (), process, &view, FILE_MAP_WRITE, FALSE, 0))
			return std::nullopt;
	}
	if (!DuplicateHandle (GetCurrentProcess (), source.Native (), process, &file, access, FALSE, 0))
		return std::nullopt;
	PayloadWriter payload;
	payload.WriteU8 (id);
	payload.WriteU16 (static_cast<uint16_t> (length));
	payload.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (file)));
	payload.WriteU32 (info.dwVolumeSerialNumber);
	payload.WriteU64BE ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow);
	payload.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (view)));
	if (!exchange ({ MessageType::WindowsRouterRead, request, payload.Data () })
		|| !IsPrivateFile (source.Native (), sid) || !GetFileInformationByHandle (source.Native (), &info)
		|| info.nFileSizeHigh || info.nFileSizeLow != length)
		return std::nullopt;
	if (memory) std::memcpy (bytes.data (), memory, length);
	return length;
}

bool WindowsRouterStorage::Serve (const Message & message, uint32_t & lastRequest)
{
	const bool reading = message.type == MessageType::WindowsRouterRead;
	if ((!reading && message.type != MessageType::WindowsRouterWrite) || message.requestId <= lastRequest) return false;
	PayloadReader reader (message.payload);
	const auto id = reader.ReadU8 ();
	const auto length = reader.ReadU16 ();
	const auto file = reader.ReadU64BE ();
	const auto volume = reader.ReadU32 ();
	const auto index = reader.ReadU64BE ();
	const auto view = reader.ReadU64BE ();
	const auto valid = [] (uint64_t raw) { return raw && static_cast<uint64_t> (static_cast<uintptr_t> (raw)) == raw; };
	if (!id || !RouterSlot (*id) || !length || *length > 32768 || !file || !volume || !index || !view
		|| !reader.Done ())
		return false;
	if (reading && !*length && !*file && !*volume && !*index && !*view)
	{
		lastRequest = message.requestId;
		return true;
	}
	if (!*length || !valid (*file) || ((!reading || *view) && !valid (*view)) || *file == *view) return false;
	lastRequest = message.requestId;
	WindowsHandle output (reinterpret_cast<HANDLE> (static_cast<uintptr_t> (*file)));
	WindowsHandle section (reinterpret_cast<HANDLE> (static_cast<uintptr_t> (*view)));
	if (!IsNonInheritableHandle (output.Native ()) || (*view && !IsNonInheritableHandle (section.Native ())))
		return false;
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (output.Native ()) != FILE_TYPE_DISK || !GetFileInformationByHandle (output.Native (), &info)
		|| info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow != (reading ? *length : 0u)
		|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		|| info.dwVolumeSerialNumber != *volume
		|| ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow) != *index)
		return false;
	if (reading && !*view) return true;
	auto memory = MapViewOfFile (section.Native (), reading ? FILE_MAP_WRITE : FILE_MAP_READ, 0, 0, *length);
	if (!memory) return false;
	auto unmap = i2p::modern::ScopeExit ([memory] () noexcept { UnmapViewOfFile (memory); });
	if (reading)
	{
		DWORD received = 0;
		return ReadFile (output.Native (), memory, *length, &received, nullptr) && received == *length;
	}
	DWORD written = 0;
	return WriteFile (output.Native (), memory, *length, &written, nullptr) && written == *length
		&& FlushFileBuffers (output.Native ());
}

bool WindowsLogSink::Configure (const Message & message)
{
	if (message.type != MessageType::ConfigureWindowsLog || m_File.IsValid () || message.requestId != 1) return false;
	PayloadReader reader (message.payload);
	auto value = reader.ReadU64BE ();
	auto volume = reader.ReadU32 ();
	auto index = reader.ReadU64BE ();
	if (!value || !*value || static_cast<uint64_t> (static_cast<uintptr_t> (*value)) != *value || !volume || !index
		|| !reader.Done ())
		return false;
	auto handle = reinterpret_cast<HANDLE> (static_cast<uintptr_t> (*value));
	if (!IsNonInheritableHandle (handle)) return false;
	BY_HANDLE_FILE_INFORMATION info { };
	if (GetFileType (handle) != FILE_TYPE_DISK || !GetFileInformationByHandle (handle, &info)
		|| info.nNumberOfLinks != 1
		|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		|| info.dwVolumeSerialNumber != *volume
		|| ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow) != *index)
		return false;
	m_File.Reset (handle);
	return true;
}

WindowsLogWriteResult WindowsLogSink::Write (const Message & message)
{
	if (message.type != MessageType::LogRecord || message.requestId != 0 || !m_File.IsValid ())
		return WindowsLogWriteResult::Failed;
	auto record = DecodeLogRecord (message.payload);
	if (!record || std::get<0> (*record) > 5) return WindowsLogWriteResult::Failed;
	const auto & [level, timestamp, text] = *record;
	auto line = std::to_string (timestamp) + " [" + std::to_string (level) + "] "
		+ SanitizeLogText (RedactLogSecrets (text)) + "\r\n";
	BY_HANDLE_FILE_INFORMATION info { };
	if (!GetFileInformationByHandle (m_File.Native (), &info) || info.nNumberOfLinks != 1)
		return WindowsLogWriteResult::Failed;
	if (!FitsLogSinkBudget ((static_cast<uint64_t> (info.nFileSizeHigh) << 32) | info.nFileSizeLow, line.size ()))
		return WindowsLogWriteResult::Capped;
	DWORD written = 0;
	if (!WriteFile (m_File.Native (), line.data (), static_cast<DWORD> (line.size ()), &written, nullptr)
		|| written != line.size ())
		return WindowsLogWriteResult::Failed;
	return WindowsLogWriteResult::Written;
}

std::wstring EncodeWindowsWorkerNonce (std::string_view nonce)
{
	if (nonce.size () != WINDOWS_WORKER_NONCE_SIZE) return { };
	std::wstring out;
	out.reserve (nonce.size () * 2);
	const wchar_t digits[] = L"0123456789abcdef";
	for (char raw : nonce)
	{
		const auto byte = static_cast<unsigned char> (raw);
		out.push_back (digits[byte >> 4]);
		out.push_back (digits[byte & 0x0f]);
	}
	return out;
}

i2p::expected<std::string, std::string> DecodeWindowsWorkerNonce (std::string_view hex)
{
	if (hex.size () != WINDOWS_WORKER_NONCE_SIZE * 2)
		return i2p::unexpected ("worker nonce must be 32 hex-encoded bytes");
	auto nibble = [] (char ch) -> int
	{
		if (ch >= '0' && ch <= '9') return ch - '0';
		if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
		if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
		return -1;
	};
	std::string out;
	out.reserve (WINDOWS_WORKER_NONCE_SIZE);
	bool nonZero = false;
	for (size_t i = 0; i < hex.size (); i += 2)
	{
		const int high = nibble (hex[i]);
		const int low = nibble (hex[i + 1]);
		if (high < 0 || low < 0) return i2p::unexpected ("worker nonce is not hexadecimal");
		const auto byte = static_cast<unsigned char> ((high << 4) | low);
		nonZero = nonZero || byte != 0;
		out.push_back (static_cast<char> (byte));
	}
	// An all-zero nonce is predictable and would make the handshake
	// worthless.
	if (!nonZero) return i2p::unexpected ("worker nonce must not be all zero");
	return out;
}

i2p::expected<std::wstring, std::string> GenerateWindowsWorkerNonce ()
{
	std::string nonce (WINDOWS_WORKER_NONCE_SIZE, '\0');
	const NTSTATUS status = BCryptGenRandom (nullptr, reinterpret_cast<PUCHAR> (nonce.data ()),
		static_cast<ULONG> (nonce.size ()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	if (status < 0) return i2p::unexpected ("BCryptGenRandom failed");
	// Reject an all-zero draw instead of shipping a predictable nonce.
	bool nonZero = false;
	for (char byte : nonce) nonZero = nonZero || byte != 0;
	if (!nonZero) return i2p::unexpected ("random worker nonce was all zero");
	const std::wstring hex = EncodeWindowsWorkerNonce (nonce);
	if (hex.empty ()) return i2p::unexpected ("cannot encode worker nonce");
	return hex;
}

i2p::expected<std::string, std::string> EncodeWorkerHelloFrame (WindowsWorkerRole role, std::string_view nonce)
{
	if (!IsKnownRole (role)) return i2p::unexpected ("unknown worker role");
	if (nonce.size () != WINDOWS_WORKER_NONCE_SIZE) return i2p::unexpected ("worker hello nonce must be 32 bytes");
	bool nonZero = false;
	for (char byte : nonce) nonZero = nonZero || byte != 0;
	if (!nonZero) return i2p::unexpected ("worker hello nonce must not be all zero");
	// The payload is built here rather than by a shared Protocol helper
	// because
	// only the Windows pipe transport carries it; the frame bound itself
	// comes
	// from the message registry.
	PayloadWriter writer;
	writer.WriteU8 (static_cast<uint8_t> (role));
	writer.WriteU8 (static_cast<uint8_t> (nonce.size ()));
	writer.WriteRaw (nonce);
	return writer.Data ();
}

i2p::expected<std::pair<WindowsWorkerRole, std::string>, std::string> DecodeWorkerHelloFrame (const Message & message)
{
	if (message.type != MessageType::WorkerHello) return i2p::unexpected ("frame is not a worker hello");
	PayloadReader reader (message.payload);
	auto role = reader.ReadU8 ();
	if (!role) return i2p::unexpected ("worker hello is truncated");
	auto length = reader.ReadU8 ();
	if (!length) return i2p::unexpected ("worker hello is truncated");
	if (*length != WINDOWS_WORKER_NONCE_SIZE) return i2p::unexpected ("worker hello nonce length is invalid");
	auto nonce = reader.ReadRaw (*length);
	if (!nonce) return i2p::unexpected ("worker hello nonce is truncated");
	if (!reader.Done ()) return i2p::unexpected ("worker hello has trailing data");
	if (!IsKnownRole (static_cast<WindowsWorkerRole> (*role))) return i2p::unexpected ("worker hello role is unknown");
	bool nonZero = false;
	for (char byte : *nonce) nonZero = nonZero || byte != 0;
	if (!nonZero) return i2p::unexpected ("worker hello nonce is all zero");
	return std::pair { static_cast<WindowsWorkerRole> (*role), std::string (*nonce) };
}

WindowsServer::~WindowsServer ()
{
	if (m_Pipe != INVALID_HANDLE_VALUE)
	{
		DisarmListener ();
		CloseHandle (m_Pipe);
	}
	if (m_Security) LocalFree (m_Security);
}

// The listener handle has exactly one owner: this object. Disconnecting it
// is what re-arms the single instance after a rejected connection, so every
// caller goes through this one place instead of repeating the call and
// leaving the ownership of a mid-handshake pipe to the reader.
void WindowsServer::DisarmListener ()
{
	if (m_Pipe == INVALID_HANDLE_VALUE) return;
	(void)DisconnectNamedPipe (m_Pipe);
}

WindowsServer::WindowsServer (WindowsServer && other) noexcept
	: m_Pipe (other.m_Pipe)
	, m_Name (std::move (other.m_Name))
	, m_UserSid (std::move (other.m_UserSid))
	, m_Security (other.m_Security)
{
	other.m_Pipe = INVALID_HANDLE_VALUE;
	other.m_Security = nullptr;
}

WindowsServer & WindowsServer::operator= (WindowsServer && other) noexcept
{
	if (this != &other)
	{
		if (m_Pipe != INVALID_HANDLE_VALUE)
		{
			DisarmListener ();
			CloseHandle (m_Pipe);
			m_Pipe = INVALID_HANDLE_VALUE;
		}
		if (m_Security) LocalFree (m_Security);
		m_Pipe = other.m_Pipe;
		m_Name = std::move (other.m_Name);
		m_UserSid = std::move (other.m_UserSid);
		m_Security = other.m_Security;
		other.m_Pipe = INVALID_HANDLE_VALUE;
		other.m_Security = nullptr;
	}
	return *this;
}

i2p::expected<WindowsServer, std::string> WindowsServer::Create (
	const std::wstring & pipeName, const std::wstring & extraSid, bool lowIntegrityPeer)
{
	if (!IsLocalPipeName (pipeName)) return i2p::unexpected ("worker pipe name is not local \\\\.\\pipe\\...");
	std::string error;
	const std::wstring userSid = CurrentUserSid (error);
	if (userSid.empty ()) return i2p::unexpected (error);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (!BuildPipeSecurity (userSid, extraSid, lowIntegrityPeer, descriptor, error)) return i2p::unexpected (error);

	SECURITY_ATTRIBUTES attributes { };
	attributes.nLength = sizeof (attributes);
	attributes.lpSecurityDescriptor = descriptor;
	attributes.bInheritHandle = FALSE;

	const DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
	const DWORD pipeMode = PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
	// nOutBufferSize is the buffer for records the client sends. One byte
	// above
	// the frame maximum lets the receiver distinguish "exactly the maximum
	// frame" from "one byte too large" without a dead zone.
	const HANDLE pipe = CreateNamedPipeW (pipeName.c_str (), openMode, pipeMode, PIPE_MAX_INSTANCES, PIPE_BUFFER_SIZE,
		PIPE_BUFFER_SIZE + 1, 0, &attributes);
	if (pipe == INVALID_HANDLE_VALUE)
	{
		LocalFree (descriptor);
		return i2p::unexpected ("CreateNamedPipe: " + Win32ErrorText (GetLastError ()));
	}
	if (lowIntegrityPeer || !extraSid.empty ())
	{
		// A new object's SACL requires SeSecurityPrivilege, which the
		// medium-integrity service does not keep enabled. Apply the mandatory
		// label explicitly instead. The first-instance pipe handle carries
		// WRITE_OWNER (the FILE_FLAG_FIRST_PIPE_INSTANCE bit is overloaded in
		// dwOpenMode), and SetSecurityInfo with LABEL_SECURITY_INFORMATION
		// needs WRITE_OWNER rather than SeSecurityPrivilege.
		BOOL saclPresent = FALSE;
		BOOL saclDefaulted = FALSE;
		PACL sacl = nullptr;
		if (!GetSecurityDescriptorSacl (descriptor, &saclPresent, &sacl, &saclDefaulted) || !saclPresent || !sacl)
		{
			CloseHandle (pipe);
			LocalFree (descriptor);
			return i2p::unexpected ("pipe security descriptor has no low-integrity SACL");
		}
		const DWORD labelError = SetSecurityInfo (
			pipe, SE_KERNEL_OBJECT, LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, sacl);
		if (labelError != ERROR_SUCCESS)
		{
			CloseHandle (pipe);
			LocalFree (descriptor);
			return i2p::unexpected ("SetSecurityInfo(pipe low label): " + Win32ErrorText (labelError));
		}
		PSECURITY_DESCRIPTOR readDescriptor = nullptr;
		PACL readSacl = nullptr;
		const DWORD readError = GetSecurityInfo (
			pipe, SE_KERNEL_OBJECT, LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, &readSacl, &readDescriptor);
		LocalPtr readGuard (readDescriptor);
		if (readError != ERROR_SUCCESS || !HasLowIntegrityMandatoryLabel (readSacl))
		{
			CloseHandle (pipe);
			LocalFree (descriptor);
			return i2p::unexpected ("pipe low-integrity label readback failed");
		}
	}
	return WindowsServer (pipe, pipeName, userSid, descriptor);
}

i2p::expected<bool, std::string> WindowsServer::WaitForConnectionUntil (WindowsDeadline deadline)
{
	ScopedHandle event (CreateEventW (nullptr, TRUE, FALSE, nullptr));
	if (!event) return i2p::unexpected ("CreateEvent(pipe accept): " + Win32ErrorText (GetLastError ()));

	OVERLAPPED overlapped { };
	overlapped.hEvent = event.get ();
	BOOL connected = ConnectNamedPipe (m_Pipe, &overlapped);
	if (!connected)
	{
		const DWORD error = GetLastError ();
		if (error == ERROR_PIPE_CONNECTED) return true;
		if (error != ERROR_IO_PENDING) return i2p::unexpected ("ConnectNamedPipe: " + Win32ErrorText (error));
		const auto outcome = WaitOverlappedUntil (m_Pipe, overlapped, deadline, true /* no connection bytes */);
		if (!outcome.completed)
		{
			DisarmListener ();
			if (outcome.cancelled) return false;
			return i2p::unexpected ("worker pipe accept: " + Win32ErrorText (outcome.error));
		}
	}
	return true;
}

i2p::expected<WindowsChannel, std::string> WindowsServer::Accept (DWORD timeoutMs)
{
	// Test-only legacy path: it binds the peer user SID and nothing else.
	// Every
	// production caller uses AcceptBound(), which also proves the spawn
	// nonce,
	// the PID/session and the AppContainer identity.
	if (m_Pipe == INVALID_HANDLE_VALUE) return i2p::unexpected ("worker pipe is closed");
	const auto deadline = DeadlineAfter (timeoutMs);
	unsigned rejected = 0;
	while (true)
	{
		const auto now = std::chrono::steady_clock::now ();
		if (now >= deadline) return i2p::unexpected ("worker pipe accept timeout");
		auto connected = WaitForConnectionUntil (deadline);
		if (!connected) return i2p::unexpected (connected.error ());
		if (!*connected) return i2p::unexpected ("worker pipe accept timeout");

		// The candidate owns a distinct handle. A terminal receive failure
		// may close it without invalidating the listener's re-arm authority.
		HANDLE candidatePipe = INVALID_HANDLE_VALUE;
		if (!DuplicateHandle (
				GetCurrentProcess (), m_Pipe, GetCurrentProcess (), &candidatePipe, 0, FALSE, DUPLICATE_SAME_ACCESS))
			return i2p::unexpected ("DuplicateHandle(worker pipe): " + Win32ErrorText (GetLastError ()));
		WindowsChannel candidate (candidatePipe, true);
		auto peer = candidate.Peer ();
		if (!peer)
		{
			candidate.Close ();
			DisarmListener ();
			return i2p::unexpected (peer.error ());
		}
		if (peer->userSid != m_UserSid)
		{
			// Reject this connection but keep the listener usable for the real
			// worker; a hostile same-user connect must not be a DoS, and the
			// rejection budget bounds the work it can cause.
			candidate.Close ();
			DisarmListener ();
			if (++rejected >= MAX_REJECTED_CONNECTIONS) return i2p::unexpected ("too many rejected worker connections");
			const DWORD backoff = std::min (REJECTED_CONNECTION_BACKOFF_MS, RemainingDeadlineMs (deadline));
			if (!backoff) return i2p::unexpected ("worker pipe accept timeout");
			Sleep (backoff);
			continue;
		}
		// Close only the listener's handle, leaving the accepted instance
		// connected through the candidate's independently owned duplicate.
		CloseHandle (m_Pipe);
		m_Pipe = INVALID_HANDLE_VALUE;
		return candidate;
	}
}

// Identity is checked in a fixed order, and each step is an independent
// boundary: the pipe-reported PID/session name the connecting process,
// the
// impersonated client token proves the user SID and the AppContainer
// identity,
// and only then does the WorkerHello nonce prove that this is the child
// the
// supervisor spawned for this generation. A rejected connection is
// closed and
// the listener is re-armed, because a same-user squatter must not be
// able to
// deny the real worker; the rejection budget bounds how much work that
// costs.
i2p::expected<WindowsChannel, std::string> WindowsServer::AcceptBound (DWORD timeoutMs, DWORD expectedProcessId,
	DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
	const WindowsAppContainer * container)
{
	return AcceptBoundInternal (timeoutMs, expectedProcessId, expectedSessionId, role, nonceHex, container, false);
}

i2p::expected<WindowsChannel, std::string> WindowsServer::AcceptBoundTestPeer (DWORD timeoutMs,
	DWORD expectedProcessId, DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
	const WindowsAppContainer *)
{
	return AcceptBoundInternal (timeoutMs, expectedProcessId, expectedSessionId, role, nonceHex, nullptr, true);
}

i2p::expected<WindowsChannel, std::string> WindowsServer::AcceptBoundInternal (DWORD timeoutMs,
	DWORD expectedProcessId, DWORD expectedSessionId, WindowsWorkerRole role, const std::wstring & nonceHex,
	const WindowsAppContainer * container, bool testUnconfinedPeer)
{
	if (m_Pipe == INVALID_HANDLE_VALUE) return i2p::unexpected ("worker pipe is closed");
	// The PID is mandatory: zero would silently accept any same-user
	// process that guessed the pipe name. Session zero is the valid
	// service session and is matched exactly rather than treated as
	// unset.
	if (expectedProcessId == 0) return i2p::unexpected ("worker accept requires the spawn PID");
	if (!IsKnownRole (role)) return i2p::unexpected ("worker accept requires a known worker role");
	const auto nonceText = NarrowAscii (nonceHex);
	if (!nonceText) return i2p::unexpected ("worker accept nonce is not ASCII hex");
	auto nonce = DecodeWindowsWorkerNonce (*nonceText);
	if (!nonce) return i2p::unexpected ("worker accept nonce: " + nonce.error ());
	if (container && !container->IsValid ()) return i2p::unexpected ("expected worker AppContainer is not valid");
	const bool containerExpected = container != nullptr;
	const auto roleIsolation = GetWindowsRoleIsolation (role);
	if (!testUnconfinedPeer)
	{
		if (roleIsolation.appContainer && !container)
			return i2p::unexpected ("AppContainer worker role requires an expected container");
		if (!roleIsolation.appContainer && container)
			return i2p::unexpected ("restricted-token worker role must not expect an AppContainer");
	}

	const auto deadline = DeadlineAfter (timeoutMs);
	unsigned rejected = 0;
	std::string lastRejection;
	auto timeoutMessage = [&lastRejection] () {
		std::string message = "worker pipe accept timeout";
		if (!lastRejection.empty ())
		{
			message += " (last rejection: ";
			message += lastRejection;
			message += ")";
		}
		return message;
	};
	while (true)
	{
		const auto now = std::chrono::steady_clock::now ();
		if (now >= deadline) return i2p::unexpected (timeoutMessage ());
		auto connected = WaitForConnectionUntil (deadline);
		if (!connected) return i2p::unexpected (connected.error ());
		if (!*connected) return i2p::unexpected (timeoutMessage ());

		// Receive may close a malformed candidate. Its duplicate must never
		// invalidate the listener handle used for the next authenticated try.
		HANDLE candidatePipe = INVALID_HANDLE_VALUE;
		if (!DuplicateHandle (
				GetCurrentProcess (), m_Pipe, GetCurrentProcess (), &candidatePipe, 0, FALSE, DUPLICATE_SAME_ACCESS))
			return i2p::unexpected ("DuplicateHandle(worker pipe): " + Win32ErrorText (GetLastError ()));
		WindowsChannel candidate (candidatePipe, true);
		// The first frame and peer inspection share the original accept
		// budget. Never grant a fresh five seconds to a late connection.
		const auto helloDeadline = std::min (deadline, DeadlineAfter (WORKER_HELLO_TIMEOUT_MS));
		if (std::chrono::steady_clock::now () >= helloDeadline)
		{
			candidate.Close ();
			DisarmListener ();
			return i2p::unexpected (timeoutMessage ());
		}
		WorkerHelloClaim claim { };
		std::string rejection;
		if (ReceiveWorkerHelloClaim (candidate, helloDeadline, claim, rejection))
		{
			bool fatal = false;
			auto peer = QueryPipeClient (candidate.Native (), fatal);
			if (!peer)
			{
				if (fatal)
				{
					// The thread could not leave the client identity, so this
					// listener cannot continue safely.
					candidate.Close ();
					DisarmListener ();
					return i2p::unexpected (peer.error ());
				}
				rejection = peer.error ();
			}
			else
			{
				if (peer->userSid != m_UserSid)
					rejection = "worker pipe peer user does not match the service user";
				else if (peer->processId != expectedProcessId)
					rejection = "worker pipe peer PID does not match the spawned worker";
				else if (peer->sessionId != expectedSessionId)
					rejection = "worker pipe peer session does not match the spawned worker";
				else if (!testUnconfinedPeer && peer->appContainer != containerExpected)
					rejection = "worker pipe peer AppContainer state does not match the spawn policy";
				else if (containerExpected && peer->lowPrivilegeAppContainer != container->LowPrivilege ())
					rejection = "worker pipe peer AppContainer privilege level does not match";
				else if (containerExpected && peer->appContainerSid != container->SidString ())
					rejection = "worker pipe peer AppContainer SID does not match";
				else if (!testUnconfinedPeer && peer->integrityLevel != SECURITY_MANDATORY_LOW_RID)
					rejection = "worker pipe peer integrity level does not match the spawn policy";
				if (rejection.empty ())
				{
					std::string helloError;
					if (!MatchesWorkerHello (claim, role, *nonce, helloError)) rejection = helloError;
				}
			}
		}
		if (!rejection.empty ())
		{
			lastRejection = rejection;
			candidate.Close ();
			DisarmListener ();
			if (++rejected >= MAX_REJECTED_CONNECTIONS) return i2p::unexpected (rejection);
			const DWORD backoff = std::min (REJECTED_CONNECTION_BACKOFF_MS, RemainingDeadlineMs (deadline));
			if (!backoff) return i2p::unexpected (timeoutMessage ());
			Sleep (backoff);
			continue;
		}
		// Record the spawned role for diagnostics, but authorize this side as
		// the request-issuing endpoint: it receives replies (Pong/Error), not
		// the worker's request types.
		candidate.SetRole (role);
		candidate.SetCoreRole ();
		CloseHandle (m_Pipe);
		m_Pipe = INVALID_HANDLE_VALUE;
		return candidate;
	}
}

WindowsChannel::~WindowsChannel ()
{
	Close ();
}

WindowsChannel::WindowsChannel (WindowsChannel && other) noexcept
	: m_Pipe (other.m_Pipe)
	, m_ServerSide (other.m_ServerSide)
	, m_Role (other.m_Role)
	, m_RoleSet (other.m_RoleSet)
	, m_CoreSide (other.m_CoreSide)
	, m_ReadEvent (std::move (other.m_ReadEvent))
	, m_ReadBuffer (std::move (other.m_ReadBuffer))
	, m_ProtocolViolations (other.m_ProtocolViolations)
{
	other.m_Pipe = INVALID_HANDLE_VALUE;
	other.m_ServerSide = false;
	other.m_RoleSet = false;
	other.m_CoreSide = false;
	other.m_ProtocolViolations = 0;
}

WindowsChannel & WindowsChannel::operator= (WindowsChannel && other) noexcept
{
	if (this != &other)
	{
		Close ();
		m_Pipe = other.m_Pipe;
		m_ServerSide = other.m_ServerSide;
		m_ReadEvent = std::move (other.m_ReadEvent);
		m_ReadBuffer = std::move (other.m_ReadBuffer);
		m_Role = other.m_Role;
		m_RoleSet = other.m_RoleSet;
		m_CoreSide = other.m_CoreSide;
		m_ProtocolViolations = other.m_ProtocolViolations;
		other.m_Pipe = INVALID_HANDLE_VALUE;
		other.m_ServerSide = false;
		other.m_RoleSet = false;
		other.m_CoreSide = false;
		other.m_ProtocolViolations = 0;
	}
	return *this;
}

void WindowsChannel::Close ()
{
	if (m_Pipe != INVALID_HANDLE_VALUE)
	{
		// Take ownership first: the handle is closed exactly once even when
		// Close() is reached twice (an explicit close after a failed send,
		// then the destructor).
		const HANDLE pipe = m_Pipe;
		m_Pipe = INVALID_HANDLE_VALUE;
		// DisconnectNamedPipe is a server-side operation. It is a no-op on
		// the client end, so only the accepting side disconnects before
		// closing; neither side calls FlushFileBuffers, which can block
		// indefinitely against a peer that stopped reading.
		if (m_ServerSide) (void)DisconnectNamedPipe (pipe);
		CloseHandle (pipe);
	}
	m_ReadEvent.Reset ();
	m_ReadBuffer.clear ();
}

i2p::expected<WindowsChannel, std::string> WindowsChannel::Connect (const std::wstring & pipeName, DWORD timeoutMs)
{
	return ConnectBound (pipeName, 0, 0, timeoutMs);
}

// Connect() passes zero PID and session to leave the server identity
// unbound for local tests and tools. Every worker passes a nonzero
// parent PID and an explicit session; session zero is the valid service
// session and is compared exactly, never used as "disabled", whenever a
// PID or session is supplied. The retry loop keeps the same absolute
// deadline across WaitNamedPipe and CreateFile, so a busy or not-yet-
// created pipe cannot extend the caller's budget, and any other error
// is terminal instead of retried.
i2p::expected<WindowsChannel, std::string> WindowsChannel::ConnectBound (
	const std::wstring & pipeName, DWORD expectedServerProcessId, DWORD expectedSessionId, DWORD timeoutMs)
{
	if (!IsLocalPipeName (pipeName)) return i2p::unexpected ("worker pipe name is not local");
	const auto deadline = DeadlineAfter (timeoutMs);
	HANDLE pipe = INVALID_HANDLE_VALUE;
	DWORD lastError = ERROR_FILE_NOT_FOUND;
	while (true)
	{
		// SECURITY_IDENTIFICATION lets the server identify this process (and
		// read its token) but never act on its behalf.
		pipe = CreateFileW (pipeName.c_str (), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
			FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
		if (pipe != INVALID_HANDLE_VALUE) break;
		lastError = GetLastError ();
		if (std::chrono::steady_clock::now () >= deadline) break;
		if (lastError != ERROR_PIPE_BUSY && lastError != ERROR_FILE_NOT_FOUND)
			return i2p::unexpected (
				"CreateFile(worker pipe) error " + std::to_string (lastError) + ": " + Win32ErrorText (lastError));
		const DWORD remaining = RemainingDeadlineMs (deadline);
		if (!remaining) break;
		WaitNamedPipeW (pipeName.c_str (), std::min<DWORD> (remaining, 100));
		const DWORD retryBudget = RemainingDeadlineMs (deadline);
		if (!retryBudget) break;
		Sleep (std::min<DWORD> (retryBudget, 10));
	}
	if (pipe == INVALID_HANDLE_VALUE)
		return i2p::unexpected ("WaitNamedPipe/CreateFile: " + Win32ErrorText (lastError));
	WindowsChannel channel (pipe);
	auto mode = SetPipeMessageMode (pipe);
	if (!mode)
	{
		channel.Close ();
		return i2p::unexpected (mode.error ());
	}
	if (expectedServerProcessId != 0 || expectedSessionId != 0)
	{
		// The client already has the server PID/session from the pipe
		// handle. Reading them directly avoids opening the supervisor
		// process or its token, which a low-privilege AppContainer worker
		// may not be allowed to query.
		DWORD serverProcessId = 0;
		DWORD serverSessionId = 0;
		if (!GetNamedPipeServerProcessId (pipe, &serverProcessId))
		{
			const DWORD error = GetLastError ();
			channel.Close ();
			return i2p::unexpected ("GetNamedPipeServerProcessId: " + Win32ErrorText (error));
		}
		if (!GetNamedPipeServerSessionId (pipe, &serverSessionId))
		{
			const DWORD error = GetLastError ();
			channel.Close ();
			return i2p::unexpected ("GetNamedPipeServerSessionId: " + Win32ErrorText (error));
		}
		if ((expectedServerProcessId != 0 && serverProcessId != expectedServerProcessId)
			|| serverSessionId != expectedSessionId)
		{
			channel.Close ();
			return i2p::unexpected ("worker pipe server PID/session does not match the expected supervisor");
		}
	}
	return channel;
}

i2p::expected<void, std::string> WindowsChannel::Send (const Message & message, DWORD timeoutMs)
{
	return SendUntil (message, DeadlineAfter (timeoutMs));
}

i2p::expected<void, std::string> WindowsChannel::SendUntil (const Message & message, WindowsDeadline deadline)
{
	if (!IsOpen ()) return i2p::unexpected ("worker pipe is closed");
	// Direction is part of the role contract: the request-issuing side
	// sends
	// requests and a bound worker sends replies. A core endpoint may also
	// send
	// typed Error refusals; WorkerHello is written before the worker role
	// binds, so it is never sendable once a role is set on either side.
	if (m_RoleSet)
	{
		const bool allowed = m_CoreSide ? RequesterMaySend (message.type) : WorkerMaySend (message.type);
		if (!allowed) return i2p::unexpected ("message direction is not allowed on this endpoint");
	}
	auto encoded = Encode (message);
	if (!encoded) return i2p::unexpected (encoded.error ().text);
	ScopedHandle event (CreateEventW (nullptr, TRUE, FALSE, nullptr));
	if (!event) return i2p::unexpected ("CreateEvent(send): " + Win32ErrorText (GetLastError ()));
	OVERLAPPED overlapped { };
	overlapped.hEvent = event.get ();
	DWORD written = 0;
	BOOL result = WriteFile (m_Pipe, encoded->data (), static_cast<DWORD> (encoded->size ()), &written, &overlapped);
	if (!result)
	{
		const DWORD error = GetLastError ();
		if (error != ERROR_IO_PENDING)
		{
			Close ();
			return i2p::unexpected ("WriteFile(worker pipe): " + Win32ErrorText (error));
		}
		const auto outcome = WaitOverlappedUntil (m_Pipe, overlapped, deadline);
		if (outcome.completed)
			written = outcome.transferred;
		else if (outcome.cancelled)
		{
			// A cancelled message-mode write is never retried on a fresh
			// channel: the record may already have been delivered, and a
			// second copy would desynchronize the request/reply correlation.
			Close ();
			return i2p::unexpected ("worker pipe send timeout");
		}
		else
		{
			Close ();
			return i2p::unexpected ("worker pipe send: " + Win32ErrorText (outcome.error));
		}
	}
	if (static_cast<size_t> (written) != encoded->size ())
	{
		Close ();
		return i2p::unexpected ("worker pipe short message write");
	}
	return { };
}

i2p::expected<std::optional<Message>, std::string> WindowsChannel::Receive (DWORD timeoutMs)
{
	return ReceiveUntil (DeadlineAfter (timeoutMs));
}

i2p::expected<std::optional<Message>, std::string> WindowsChannel::ReceiveUntil (WindowsDeadline deadline)
{
	if (!IsOpen ()) return i2p::unexpected ("worker pipe is closed");
	// The receive buffer is exactly one maximum legal frame. A larger
	// message-mode record therefore raises ERROR_MORE_DATA and is
	// terminal instead of becoming a valid prefix plus a separate tail.
	if (m_ReadBuffer.size () != MAX_MESSAGE_SIZE) m_ReadBuffer.assign (MAX_MESSAGE_SIZE, '\0');
	if (!m_ReadEvent.IsValid ())
	{
		m_ReadEvent.Reset (CreateEventW (nullptr, TRUE, FALSE, nullptr));
		if (!m_ReadEvent.IsValid ())
		{
			Close ();
			return i2p::unexpected ("CreateEvent(receive): " + Win32ErrorText (GetLastError ()));
		}
	}
	if (!ResetEvent (m_ReadEvent.Native ()))
	{
		const DWORD error = GetLastError ();
		Close ();
		return i2p::unexpected ("ResetEvent(receive): " + Win32ErrorText (error));
	}

	OVERLAPPED overlapped { };
	overlapped.hEvent = m_ReadEvent.Native ();
	DWORD read = 0;
	BOOL result
		= ReadFile (m_Pipe, m_ReadBuffer.data (), static_cast<DWORD> (m_ReadBuffer.size ()), &read, &overlapped);
	if (!result)
	{
		const DWORD error = GetLastError ();
		if (error == ERROR_MORE_DATA)
		{
			Close ();
			return i2p::unexpected ("worker pipe message is too large");
		}
		if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED)
		{
			Close ();
			return i2p::unexpected ("worker pipe closed");
		}
		if (error != ERROR_IO_PENDING)
		{
			Close ();
			return i2p::unexpected ("ReadFile(worker pipe): " + Win32ErrorText (error));
		}
		const auto outcome = WaitOverlappedUntil (m_Pipe, overlapped, deadline);
		if (outcome.completed)
			read = outcome.transferred;
		else if (outcome.cancelled)
		{
			// An idle pipe is not a broken pipe. Every worker polls with a
			// finite timeout, so closing here would terminate it after one
			// quiet period. A record that completed during the cancellation is
			// reported as `completed` above and was not discarded.
			return std::optional<Message> { };
		}
		else if (outcome.error == ERROR_MORE_DATA)
		{
			Close ();
			return i2p::unexpected ("worker pipe message is too large");
		}
		else if (outcome.error == ERROR_BROKEN_PIPE || outcome.error == ERROR_PIPE_NOT_CONNECTED)
		{
			Close ();
			return i2p::unexpected ("worker pipe closed");
		}
		else
		{
			Close ();
			return i2p::unexpected ("worker pipe receive: " + Win32ErrorText (outcome.error));
		}
	}
	if (read == 0)
	{
		Close ();
		return i2p::unexpected ("worker pipe closed");
	}
	const std::string_view frame (m_ReadBuffer.data (), read);
	auto decoded = Decode (frame);
	if (!decoded)
	{
		// Match the POSIX endpoint contract: an attributable frame fault is
		// answered once with a typed Error and the channel stays usable, up
		// to a bounded budget. A corrupt header or a credential failure is
		// still terminal.
		const auto inspection = InspectFrame (frame);
		const bool attributable = inspection.headerPresent && inspection.magicValid
			&& inspection.version >= MIN_PROTOCOL_VERSION && inspection.version <= PROTOCOL_VERSION
			&& inspection.lengthConsistent && IsKnownMessageType (inspection.rawType);
		if (attributable && IsRecoverableFrameFault (decoded.error ())
			&& ++m_ProtocolViolations <= MAX_WINDOWS_PROTOCOL_VIOLATIONS)
		{
			const auto offending = static_cast<MessageType> (inspection.rawType);
			const auto sentRefusal
				= SendUntil ({ MessageType::Error, inspection.requestId,
								 EncodeError (offending, decoded.error ().code, decoded.error ().text) },
					std::min (deadline, DeadlineAfter (250)));
			if (!sentRefusal)
			{
				Close ();
				return i2p::unexpected ("worker pipe refusal: " + sentRefusal.error ());
			}
			return std::optional<Message> { };
		}
		Close ();
		return i2p::unexpected ("protocol: " + std::string (decoded.error ().text));
	}
	// Authorization happens after framing: a type this endpoint may not
	// receive, or one that requires a descriptor channel the Windows
	// transport
	// does not have, is a bounded typed refusal rather than a silent drop.
	std::string_view refusal;
	const bool duplicateHello = m_CoreSide && IsPreDispatchHandshake (decoded->type);
	const bool unauthorized = m_RoleSet
		&& (duplicateHello
			|| !(m_CoreSide ? AllowsOperation (EndpointRole::Core, decoded->type)
							: WindowsAllowsOperation (m_Role, decoded->type)));
	if (RequiresDescriptorChannel (decoded->type))
		refusal = "descriptor-carrying messages are not supported on the Windows pipe transport";
	else if (unauthorized)
		refusal = "operation is not allowed on this endpoint";
	if (!refusal.empty ())
	{
		if (++m_ProtocolViolations <= MAX_WINDOWS_PROTOCOL_VIOLATIONS)
		{
			const auto sentRefusal = SendUntil ({ MessageType::Error, decoded->requestId,
													EncodeError (decoded->type, ErrorCode::NotAuthorized, refusal) },
				std::min (deadline, DeadlineAfter (250)));
			if (!sentRefusal)
			{
				Close ();
				return i2p::unexpected ("worker pipe authorization refusal: " + sentRefusal.error ());
			}
			return std::optional<Message> { };
		}
		Close ();
		return i2p::unexpected ("worker pipe authorization: " + std::string (refusal));
	}
	return std::optional<Message> (std::move (*decoded));
}

i2p::expected<WindowsPeer, std::string> WindowsChannel::Peer () const
{
	if (!IsOpen ()) return i2p::unexpected ("worker pipe is closed");
	DWORD processId = 0;
	const BOOL processOk = m_ServerSide ? GetNamedPipeClientProcessId (m_Pipe, &processId)
										: GetNamedPipeServerProcessId (m_Pipe, &processId);
	if (!processOk) return i2p::unexpected ("GetNamedPipePeerProcessId: " + Win32ErrorText (GetLastError ()));
	DWORD sessionId = 0;
	const BOOL sessionOk = m_ServerSide ? GetNamedPipeClientSessionId (m_Pipe, &sessionId)
										: GetNamedPipeServerSessionId (m_Pipe, &sessionId);
	// Session zero is a valid peer session (services). A failed query
	// must reject the peer instead of defaulting to that value.
	if (!sessionOk) return i2p::unexpected ("GetNamedPipePeerSessionId: " + Win32ErrorText (GetLastError ()));
	HANDLE process = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
	if (!process) return i2p::unexpected ("OpenProcess(peer): " + Win32ErrorText (GetLastError ()));
	ScopedHandle processGuard (process);
	HANDLE token = nullptr;
	if (!OpenProcessToken (process, TOKEN_QUERY, &token))
		return i2p::unexpected ("OpenProcessToken(peer): " + Win32ErrorText (GetLastError ()));
	ScopedHandle tokenGuard (token);

	WindowsPeer peer;
	peer.processId = processId;
	peer.sessionId = sessionId;
	if (!TokenUserSid (token, peer.userSid))
		return i2p::unexpected ("GetTokenInformation(peer user): " + Win32ErrorText (GetLastError ()));
	DWORD flag = 0;
	peer.appContainer = TokenDword (token, TokenIsAppContainer, flag) && flag != 0;
	peer.lowPrivilegeAppContainer = TokenDword (token, I2PD_TOKEN_IS_LESS_PRIVILEGED_APPCONTAINER, flag) && flag != 0;
	if (peer.appContainer && !TokenAppContainerSid (token, peer.appContainerSid))
		return i2p::unexpected ("GetTokenInformation(peer AppContainer SID): " + Win32ErrorText (GetLastError ()));
	(void)TokenIntegrityLevel (token, peer.integrityLevel);
	TOKEN_ELEVATION elevation { };
	DWORD elevationSize = sizeof (elevation);
	peer.elevated = GetTokenInformation (token, TokenElevation, &elevation, elevationSize, &elevationSize)
		&& elevation.TokenIsElevated != 0;
	return peer;
}

bool WindowsAllowsOperation (WindowsWorkerRole role, MessageType type)
{
	// Rotation delegates two worker-opened POSIX files. Neither
	// the Windows supervisor nor its log worker has that authority.
	if (type == MessageType::ConfigureRotatingLog) return false;
	// The shared registry is the single policy: keep only the
	// Windows-specific
	// limitations here instead of a second hand-maintained switch.
	switch (role)
	{
	case WindowsWorkerRole::Supervisor: return AllowsOperation (EndpointRole::Supervisor, type);
	case WindowsWorkerRole::ReseedVerifier: return AllowsOperation (EndpointRole::ReseedVerifier, type);
	case WindowsWorkerRole::Log:
		// ConfigureLogFd promises one descriptor. The Windows pipe transport
		// has no descriptor channel, so accepting it would silently drop the
		// capability; use the bound handle and file identity instead.
		if (type == MessageType::ConfigureLogFd || type == MessageType::ConfigureLog) return false;
		return AllowsOperation (EndpointRole::Log, type);
	case WindowsWorkerRole::Storage:
		// This worker has only fixed-file authority. Additional
		// storage classes must have distinct worker roles.
		return AllowsOperation (EndpointRole::RouterStorage, type)
			&& (type == MessageType::WindowsRouterWrite || type == MessageType::WindowsRouterRead
				|| type == MessageType::Ping || type == MessageType::Shutdown || type == MessageType::Error);
	case WindowsWorkerRole::Network:
	case WindowsWorkerRole::Crypto:
	case WindowsWorkerRole::Admin:
		// No typed Windows backend exists yet; control-plane messages only,
		// plus the shared typed refusal so a refused frame reaches the
		// worker instead of being refused again.
		return type == MessageType::Ping || type == MessageType::Shutdown || type == MessageType::Error;
	}
	return false;
}

i2p::expected<void, std::string> ValidateWindowsWorkerTokenForRole (HANDLE token, WindowsWorkerRole role)
{
	if (!token || token == INVALID_HANDLE_VALUE)
		return i2p::unexpected ("worker token handle is invalid");
	if (!IsKnownRole (role)) return i2p::unexpected ("worker token validation requires a known role");
	const auto isolation = GetWindowsRoleIsolation (role);
	DWORD userBytes = 0;
	GetTokenInformation (token, TokenUser, nullptr, 0, &userBytes);
	if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || userBytes < sizeof (TOKEN_USER))
		return i2p::unexpected ("GetTokenInformation(TokenUser,size): " + Win32ErrorText (GetLastError ()));
	std::vector<unsigned char> userBuffer (userBytes);
	if (!GetTokenInformation (token, TokenUser, userBuffer.data (), userBytes, &userBytes))
		return i2p::unexpected ("GetTokenInformation(TokenUser): " + Win32ErrorText (GetLastError ()));
	auto * user = reinterpret_cast<TOKEN_USER *> (userBuffer.data ());
	if (!user->User.Sid || !IsValidSid (user->User.Sid))
		return i2p::unexpected ("worker token has no valid user SID");
	TOKEN_TYPE tokenType = TokenPrimary;
	DWORD typeLength = sizeof (tokenType);
	if (!GetTokenInformation (token, TokenType, &tokenType, typeLength, &typeLength) || tokenType != TokenPrimary)
		return i2p::unexpected ("worker token is not a primary token");
	// Do not use TokenElevation as the restriction boundary: a restricted
	// LUA_TOKEN created from an elevated parent can retain TokenElevation=1.
	// Validate the effective privileges, administrative group state,
	// restricting SIDs, integrity and default DACL instead.
	DWORD integrity = 0;
	if (!TokenIntegrityLevel (token, integrity) || integrity != SECURITY_MANDATORY_LOW_RID)
		return i2p::unexpected ("worker token integrity is not the low mandatory level");
	DWORD flag = 0;
	const bool appContainer = TokenDword (token, TokenIsAppContainer, flag) && flag != 0;
	if (isolation.appContainer)
	{
		if (!appContainer)
			return i2p::unexpected ("AppContainer role requires a lowbox worker token");
		DWORD lowFlag = 0;
		const bool lowPrivilege = TokenDword (token, I2PD_TOKEN_IS_LESS_PRIVILEGED_APPCONTAINER, lowFlag) && lowFlag != 0;
		if (lowPrivilege != isolation.lowPrivilegeAppContainer)
			return i2p::unexpected ("worker token LPAC state does not match the role policy");
		std::wstring appContainerSid;
		if (!TokenAppContainerSid (token, appContainerSid))
			return i2p::unexpected ("worker token has no readable AppContainer SID");
		auto expectedSid = DeriveWindowsAppContainerSidString (role);
		if (!expectedSid) return i2p::unexpected (expectedSid.error ());
		if (appContainerSid != *expectedSid)
			return i2p::unexpected ("worker token AppContainer SID does not match the role profile");
		std::string capabilityError;
		if (!TokenCapabilitiesMatch (
				token, isolation.internetClient, isolation.privateNetworkClientServer, capabilityError))
			return i2p::unexpected (capabilityError);
		return { };
	}
	if (appContainer)
		return i2p::unexpected ("restricted-token role must not run inside an AppContainer");
	std::string error;
	if (!TokenHasNoPrivileges (token, error)) return i2p::unexpected (error);
	if (!TokenHasNoEnabledAdminSids (token, error)) return i2p::unexpected (error);
	if (!TokenHasSafeRestrictingSids (token, user->User.Sid, error)) return i2p::unexpected (error);
	if (!TokenHasPrivateDefaultDacl (token, user->User.Sid, error)) return i2p::unexpected (error);
	return { };
}

i2p::expected<void, std::string> ValidateCurrentWindowsWorkerToken (WindowsWorkerRole role)
{
	HANDLE token = nullptr;
	if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token) || !token)
		return i2p::unexpected ("OpenProcessToken(worker): " + Win32ErrorText (GetLastError ()));
	ScopedHandle guard (token);
	return ValidateWindowsWorkerTokenForRole (token, role);
}

WindowsWorkerPolicy GetWindowsWorkerPolicy (WindowsWorkerRole role)
{
	WindowsWorkerPolicy policy;
	// Bound committed process and job memory to 64 MiB. Commit requests
	// exceeding either limit fail without automatic Job termination.
	policy.memoryLimit = 64ull * 1024ull * 1024ull;
	switch (role)
	{
	case WindowsWorkerRole::Supervisor:
		policy.allowNetwork = false;
		policy.allowPersistentWrites = false;
		policy.useJobObject = true;
		// Supervisor may own a log child; do not set ActiveProcessLimit=1.
		policy.processLimit = 2;
		break;
	case WindowsWorkerRole::Log:
		policy.allowNetwork = false;
		policy.allowPersistentWrites = true;
		policy.useJobObject = true;
		// One process: a log worker never spawns a child.
		policy.processLimit = 1;
		break;
	case WindowsWorkerRole::Storage:
		// A worker writes only its delegated staging object.
		policy.allowNetwork = false;
		policy.allowPersistentWrites = true;
		policy.useJobObject = true;
		policy.processLimit = 1;
		break;
	case WindowsWorkerRole::Network:
		// Networking needs external sockets but no persistent file
		// capability.
		policy.allowNetwork = true;
		policy.allowPersistentWrites = false;
		policy.useJobObject = true;
		policy.processLimit = 1;
		break;
	case WindowsWorkerRole::Crypto:
	case WindowsWorkerRole::Admin:
	case WindowsWorkerRole::ReseedVerifier:
		policy.allowNetwork = false;
		policy.allowPersistentWrites = false;
		policy.useJobObject = true;
		policy.processLimit = 1;
		break;
	}
	const auto isolation = GetWindowsRoleIsolation (role);
	policy.useRestrictedToken = isolation.restrictedToken;
	policy.useAppContainer = isolation.appContainer;
	policy.useLowPrivilegeAppContainer = isolation.lowPrivilegeAppContainer;
	policy.lowIntegrity = isolation.lowIntegrity;
	return policy;
}

WindowsIsolationSupport ProbeWindowsIsolation ()
{
	WindowsIsolationSupport support;
	const HMODULE kernel = GetModuleHandleW (L"kernel32.dll");
	const HMODULE advapi = GetModuleHandleW (L"advapi32.dll");
	const HMODULE userenv = LoadLibraryExW (L"userenv.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	support.restrictedTokens = advapi && GetProcAddress (advapi, "CreateRestrictedToken");
	support.jobObjects = kernel && GetProcAddress (kernel, "CreateJobObjectW");
	support.appContainer = userenv && GetProcAddress (userenv, "CreateAppContainerProfile")
		&& GetProcAddress (userenv, "DeriveAppContainerSidFromAppContainerName");
	// LPAC requires a capability-free AppContainer plus a host-verified
	// mitigation profile. The presence of userenv exports is necessary but
	// not
	// sufficient, so do not report LPAC as available until it is
	// exercised.
	support.lowPrivilegeAppContainer = false;
	support.mitigationPolicies = kernel && GetProcAddress (kernel, "InitializeProcThreadAttributeList")
		&& GetProcAddress (kernel, "UpdateProcThreadAttribute");
	if (userenv) FreeLibrary (userenv);
	support.messageModePipes = true;
	return support;
}

i2p::expected<WindowsHandle, std::string> CreateRestrictedWorkerToken (const WindowsWorkerPolicy & policy)
{
	if (!policy.useRestrictedToken) return i2p::unexpected ("worker token policy requires a restricted token");
	if (policy.useAppContainer || policy.useLowPrivilegeAppContainer)
		return i2p::unexpected (
			"AppContainer/LPAC worker token creation is not implemented; refusing to weaken the policy");
	HANDLE token = nullptr;
	if (!OpenProcessToken (GetCurrentProcess (),
			TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_PRIVILEGES,
			&token))
		return i2p::unexpected ("OpenProcessToken: " + Win32ErrorText (GetLastError ()));
	ScopedHandle original (token);
	// Enumerate and delete every privilege explicitly except the benign
	// SeChangeNotifyPrivilege, which the worker needs enabled to open its
	// supervisor named pipe. DISABLE_MAX_PRIVILEGE only disables privileges,
	// and failing to read the list must not leave the parent's privileges.
	DWORD privilegeBytes = 0;
	if (!GetTokenInformation (token, ::TokenPrivileges, nullptr, 0, &privilegeBytes)
		&& GetLastError () != ERROR_INSUFFICIENT_BUFFER)
		return i2p::unexpected ("GetTokenInformation(TokenPrivileges,size): " + Win32ErrorText (GetLastError ()));
	if (privilegeBytes < sizeof (TOKEN_PRIVILEGES)) privilegeBytes = sizeof (TOKEN_PRIVILEGES);
	std::vector<LUID_AND_ATTRIBUTES> privileges;
	{
		std::vector<unsigned char> buffer (privilegeBytes);
		DWORD returned = privilegeBytes;
		if (!GetTokenInformation (token, ::TokenPrivileges, buffer.data (), privilegeBytes, &returned))
			return i2p::unexpected ("GetTokenInformation(TokenPrivileges): " + Win32ErrorText (GetLastError ()));
		if (returned < offsetof (TOKEN_PRIVILEGES, Privileges))
			return i2p::unexpected ("GetTokenInformation(TokenPrivileges) returned a truncated list");
		auto * tokenPrivileges = reinterpret_cast<TOKEN_PRIVILEGES *> (buffer.data ());
		const size_t maximumCount
			= (returned - offsetof (TOKEN_PRIVILEGES, Privileges)) / sizeof (LUID_AND_ATTRIBUTES);
		if (tokenPrivileges->PrivilegeCount > maximumCount)
			return i2p::unexpected ("GetTokenInformation(TokenPrivileges) returned a malformed list");
		privileges.assign (tokenPrivileges->Privileges, tokenPrivileges->Privileges + tokenPrivileges->PrivilegeCount);
	}
	LUID changeNotify { };
	if (!LookupPrivilegeValueW (nullptr, L"SeChangeNotifyPrivilege", &changeNotify))
		return i2p::unexpected ("LookupPrivilegeValue(SeChangeNotifyPrivilege): " + Win32ErrorText (GetLastError ()));
	privileges.erase (std::remove_if (privileges.begin (), privileges.end (),
						  [&changeNotify] (const LUID_AND_ATTRIBUTES & entry) {
							  return entry.Luid.LowPart == changeNotify.LowPart
								  && entry.Luid.HighPart == changeNotify.HighPart;
						  }),
		privileges.end ());
	// Read the token user SID once; it anchors both the restricting SID set
	// and the protected default DACL for objects the worker creates.
	DWORD userBytes = 0;
	GetTokenInformation (token, TokenUser, nullptr, 0, &userBytes);
	if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || userBytes < sizeof (TOKEN_USER))
		return i2p::unexpected ("GetTokenInformation(TokenUser,size): " + Win32ErrorText (GetLastError ()));
	std::vector<unsigned char> userBuffer (userBytes);
	if (!GetTokenInformation (token, TokenUser, userBuffer.data (), userBytes, &userBytes))
		return i2p::unexpected ("GetTokenInformation(TokenUser): " + Win32ErrorText (GetLastError ()));
	auto * user = reinterpret_cast<TOKEN_USER *> (userBuffer.data ());
	if (!user->User.Sid || !IsValidSid (user->User.Sid))
		return i2p::unexpected ("worker token has no valid user SID");
	std::wstring userSidText;
	if (!SidToString (user->User.Sid, userSidText))
		return i2p::unexpected ("ConvertSidToStringSid(worker user): " + Win32ErrorText (GetLastError ()));
	BYTE usersSidBuffer[SECURITY_MAX_SID_SIZE] { };
	DWORD usersSidSize = static_cast<DWORD> (sizeof (usersSidBuffer));
	if (!CreateWellKnownSid (WinBuiltinUsersSid, nullptr, usersSidBuffer, &usersSidSize))
		return i2p::unexpected ("CreateWellKnownSid(Users): " + Win32ErrorText (GetLastError ()));
	BYTE worldSidBuffer[SECURITY_MAX_SID_SIZE] { };
	DWORD worldSidSize = static_cast<DWORD> (sizeof (worldSidBuffer));
	if (!CreateWellKnownSid (WinWorldSid, nullptr, worldSidBuffer, &worldSidSize))
		return i2p::unexpected ("CreateWellKnownSid(Everyone): " + Win32ErrorText (GetLastError ()));
	BYTE restrictedSidBuffer[SECURITY_MAX_SID_SIZE] { };
	DWORD restrictedSidSize = static_cast<DWORD> (sizeof (restrictedSidBuffer));
	if (!CreateWellKnownSid (WinRestrictedCodeSid, nullptr, restrictedSidBuffer, &restrictedSidSize))
		return i2p::unexpected ("CreateWellKnownSid(Restricted): " + Win32ErrorText (GetLastError ()));
	// \KnownDlls grants only Everyone and Restricted Code, not Users, so the
	// Windows loader exits STATUS_ACCESS_DENIED before main without those
	// restricting SIDs. Keep the private default DACL and pipe DACL free of
	// Everyone/Restricted; this list only admits world-readable system objects
	// that the loader needs and preserves the user/Users restrictions.
	// CreateRestrictedToken requires SidsToRestrict Attributes to be zero;
	// restricting SIDs are enabled for access checks by the API itself.
	SID_AND_ATTRIBUTES restricting[4] { };
	restricting[0].Sid = user->User.Sid;
	restricting[0].Attributes = 0;
	restricting[1].Sid = reinterpret_cast<PSID> (usersSidBuffer);
	restricting[1].Attributes = 0;
	restricting[2].Sid = reinterpret_cast<PSID> (worldSidBuffer);
	restricting[2].Attributes = 0;
	restricting[3].Sid = reinterpret_cast<PSID> (restrictedSidBuffer);
	restricting[3].Attributes = 0;

	DWORD flags = 0;
	TOKEN_ELEVATION elevation { };
	DWORD elevationLength = sizeof (elevation);
	if (GetTokenInformation (token, TokenElevation, &elevation, elevationLength, &elevationLength)
		&& elevation.TokenIsElevated)
		flags |= LUA_TOKEN;
	HANDLE restricted = nullptr;
	if (!CreateRestrictedToken (token, flags, 0, nullptr, static_cast<DWORD> (privileges.size ()),
			privileges.empty () ? nullptr : privileges.data (), 4, restricting, &restricted))
		return i2p::unexpected ("CreateRestrictedToken: " + Win32ErrorText (GetLastError ()));
	if (!restricted) return i2p::unexpected ("CreateRestrictedToken returned no token");
	WindowsHandle result (restricted);
	{
		// Named pipe CreateFile requires the restrictive traversal privilege
		// enabled; no other privilege is retained.
		TOKEN_PRIVILEGES enable { };
		enable.PrivilegeCount = 1;
		enable.Privileges[0].Luid = changeNotify;
		enable.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
		if (!AdjustTokenPrivileges (result.Native (), FALSE, &enable, 0, nullptr, nullptr))
			return i2p::unexpected ("AdjustTokenPrivileges(SeChangeNotifyPrivilege): " + Win32ErrorText (GetLastError ()));
		if (GetLastError () == ERROR_NOT_ALL_ASSIGNED)
			return i2p::unexpected ("SeChangeNotifyPrivilege was not retained by the restricted worker token");
	}
	// Replace the inherited default DACL with a protected user/SYSTEM DACL.
	// Objects the worker creates then cannot inherit broader launcher ACEs.
	{
		const std::wstring defaultSddl = L"D:P(A;;GA;;;" + userSidText + L")(A;;GA;;;SY)";
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
				defaultSddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
			return i2p::unexpected (
				"ConvertStringSecurityDescriptorToSecurityDescriptor(default DACL): " + Win32ErrorText (GetLastError ()));
		LocalPtr guard (descriptor);
		BOOL present = FALSE;
		BOOL defaulted = FALSE;
		PACL dacl = nullptr;
		if (!descriptor || !GetSecurityDescriptorDacl (descriptor, &present, &dacl, &defaulted) || !present || !dacl)
			return i2p::unexpected ("worker default DACL has no user/SYSTEM ACL");
		TOKEN_DEFAULT_DACL info { };
		info.DefaultDacl = dacl;
		if (!SetTokenInformation (result.Native (), ::TokenDefaultDacl, &info, sizeof (info)))
			return i2p::unexpected ("SetTokenInformation(TokenDefaultDacl): " + Win32ErrorText (GetLastError ()));
	}
	if (policy.lowIntegrity)
	{
		PSID lowSid = nullptr;
		if (!ConvertStringSidToSidW (L"S-1-16-4096", &lowSid) || !lowSid)
			return i2p::unexpected ("cannot build the low-integrity label SID");
		LocalPtr guard (lowSid);
		const DWORD sidLength = GetLengthSid (lowSid);
		const DWORD labelSize = static_cast<DWORD> (sizeof (TOKEN_MANDATORY_LABEL) + sidLength);
		std::vector<unsigned char> labelBuffer (labelSize);
		auto * label = reinterpret_cast<TOKEN_MANDATORY_LABEL *> (labelBuffer.data ());
		label->Label.Attributes = SE_GROUP_INTEGRITY;
		label->Label.Sid = reinterpret_cast<PSID> (labelBuffer.data () + sizeof (TOKEN_MANDATORY_LABEL));
		if (!CopySid (sidLength, label->Label.Sid, lowSid))
			return i2p::unexpected ("CopySid(low integrity): " + Win32ErrorText (GetLastError ()));
		if (!SetTokenInformation (result.Native (), ::TokenIntegrityLevel, label, labelSize))
			return i2p::unexpected ("SetTokenInformation(TokenIntegrityLevel): " + Win32ErrorText (GetLastError ()));
	}
	return result;
}

// Creation fails closed: a job that cannot carry the limits is closed
// and reported instead of being used as a bare container.
// KILL_ON_JOB_CLOSE is the stop backstop (closing the last job handle
// terminates the tree), DIE_ON_UNHANDLED_EXCEPTION turns a worker crash
// into a diagnosable exit, and the active-process limit is what makes
// "this role never spawns a child" enforceable rather than
// conventional. The UI restrictions are conditional: a nested job may
// not carry them (see the nesting rule below), and dropping the whole
// job for that reason would trade a mandatory containment boundary for
// an optional anti-interference one.
i2p::expected<WindowsHandle, std::string> CreateWorkerJobObject (
	const WindowsWorkerPolicy & policy, bool * uiRestrictionsApplied)
{
	HANDLE job = CreateJobObjectW (nullptr, nullptr);
	if (!job) return i2p::unexpected ("CreateJobObject: " + Win32ErrorText (GetLastError ()));
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits { };
	limits.BasicLimitInformation.LimitFlags
		= JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
	if (policy.processLimit > 0)
	{
		// With a process limit of one, a child process creation inside the
		// worker fails: storage, log, crypto and admin workers have no reason
		// to spawn anything.
		limits.BasicLimitInformation.ActiveProcessLimit = policy.processLimit;
		limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
	}
	if (policy.memoryLimit > 0)
	{
		limits.ProcessMemoryLimit = static_cast<SIZE_T> (policy.memoryLimit);
		limits.JobMemoryLimit = static_cast<SIZE_T> (policy.memoryLimit);
		limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_JOB_MEMORY;
	}
	if (!SetInformationJobObject (job, JobObjectExtendedLimitInformation, &limits, sizeof (limits)))
	{
		const DWORD error = GetLastError ();
		CloseHandle (job);
		return i2p::unexpected ("SetInformationJobObject: " + Win32ErrorText (error));
	}
	// Nesting rule: a process that is already in a Job Object can only
	// join another job when neither job sets UI limits. A service host
	// (the SCM, a CI runner, a container runtime) usually owns the
	// router in a job already, so demanding UI restrictions there makes
	// the spawn impossible. The containment flags above
	// (KILL_ON_JOB_CLOSE, DIE_ON_UNHANDLED_EXCEPTION, memory and process
	// limits) are unaffected and are never dropped; only the
	// anti-interference UI restrictions are skipped, and the caller
	// reports that reduction.
	BOOL insideJob = FALSE;
	const bool nested = IsProcessInJob (GetCurrentProcess (), nullptr, &insideJob) && insideJob != FALSE;
	const bool uiRestricted = !nested;
	if (uiRestricted)
	{
		JOBOBJECT_BASIC_UI_RESTRICTIONS ui { };
		ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS
			| JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS | JOB_OBJECT_UILIMIT_HANDLES
			| JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS
			| JOB_OBJECT_UILIMIT_WRITECLIPBOARD;
		if (!SetInformationJobObject (job, JobObjectBasicUIRestrictions, &ui, sizeof (ui)))
		{
			const DWORD error = GetLastError ();
			CloseHandle (job);
			return i2p::unexpected ("SetInformationJobObject(UI): " + Win32ErrorText (error));
		}
	}
	if (uiRestrictionsApplied) *uiRestrictionsApplied = uiRestricted;
	return WindowsHandle (job);
}

// Failure handling: every handle here is RAII-owned, so a rejected
// attribute or a failed CreateProcess leaves no process and no handle
// behind, while a failure after creation terminates the job, terminates
// the process and waits before returning. The child is created
// suspended and resumed only after the Job Object attribute or its
// fallback assignment succeeded, so no worker instruction runs outside
// the job. The attribute list is rebuilt for the one retry, so no
// deleted list or dangling attribute value can reach a second
// CreateProcess call.
namespace
{
	enum class WindowsSpawnMode
	{
		Worker,
		StartupProbe,
		StartupProbeNoWindow
	};

	bool ReadTrustedSystemPath (UINT (WINAPI * query) (LPWSTR, UINT), std::wstring & path, std::string & error)
	{
		std::vector<wchar_t> buffer (32768, L'\0');
		const UINT length = query (buffer.data (), static_cast<UINT> (buffer.size ()));
		if (length == 0 || length >= buffer.size ())
		{
			error = "cannot resolve a trusted Windows system path";
			return false;
		}
		path.assign (buffer.data (), length);
		if (path.size () >= 3 && (path.back () == L'\\' || path.back () == L'/')) path.pop_back ();
		if (path.size () < 3 || (path[1] != L':' && !(path[0] == L'\\' && path[1] == L'\\'))
			|| path.find (L'\0') != std::wstring::npos)
		{
			error = "trusted Windows system path is not absolute";
			return false;
		}
		return true;
	}

	// The worker receives no inherited environment or current directory. Its
	// environment contains only trusted system paths the loader or CRT may
	// consult, and its current directory is the system directory rather than
	// the service or launcher directory.
	bool BuildMinimalWorkerEnvironment (std::vector<wchar_t> & block, std::wstring & workingDirectory, std::string & error)
	{
		std::wstring windowsDirectory;
		if (!ReadTrustedSystemPath (GetWindowsDirectoryW, windowsDirectory, error)) return false;
		std::wstring systemDirectory;
		if (!ReadTrustedSystemPath (GetSystemDirectoryW, systemDirectory, error)) return false;
		if (windowsDirectory.size () < 2 || windowsDirectory[1] != L':')
		{
			error = "Windows directory is not on a local drive";
			return false;
		}
		const DWORD attributes = GetFileAttributesW (systemDirectory.c_str ());
		if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
			|| (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
		{
			error = "trusted system working directory is unavailable";
			return false;
		}
		const std::pair<std::wstring, std::wstring> entries[] = {
			{ L"SystemDrive", windowsDirectory.substr (0, 2) },
			{ L"SystemRoot", windowsDirectory },
			{ L"windir", windowsDirectory },
		};
		block.clear ();
		for (const auto & entry : entries)
		{
			if (entry.second.find (L'\0') != std::wstring::npos)
			{
				error = "system environment value contains an embedded NUL";
				return false;
			}
			block.insert (block.end (), entry.first.begin (), entry.first.end ());
			block.push_back (L'=');
			block.insert (block.end (), entry.second.begin (), entry.second.end ());
			block.push_back (L'\0');
		}
		block.push_back (L'\0');
		workingDirectory = std::move (systemDirectory);
		return true;
	}

	// The probe changes only the fixed command grammar, not containment.
	// It has no pipe, authentication nonce or operation-dispatch authority.
	i2p::expected<WindowsWorkerProcess, std::string> SpawnContainedWindowsProcess (WindowsSpawnMode mode,
		const std::wstring & executable, WindowsWorkerRole role, const std::wstring & pipeName, DWORD parentProcessId,
		DWORD parentSessionId, const std::wstring & nonceHex, const WindowsAppContainer * container,
		const WindowsWorkerPolicy & policy)
	{
		const bool workerMode = mode == WindowsSpawnMode::Worker;
		if (executable.empty ()) return i2p::unexpected ("empty worker executable");
		if (!IsAbsoluteWindowsExecutablePath (executable))
			return i2p::unexpected ("worker executable path must be an absolute path without NUL");
		if (executable.find (L'"') != std::wstring::npos)
			return i2p::unexpected ("worker executable path must not contain a quote");
		if (workerMode)
		{
			if (!IsLocalPipeName (pipeName)) return i2p::unexpected ("worker pipe name is not local");
			if (!IsSafeCommandLineToken (pipeName))
				return i2p::unexpected ("worker pipe name must not contain quotes or whitespace");
			// The parent PID must be nonzero; session zero is the valid
			// service session and is recorded explicitly on the command line.
			if (parentProcessId == 0) return i2p::unexpected ("worker spawn requires the supervisor PID");
		}
		else if (role != WindowsWorkerRole::Supervisor || !pipeName.empty () || parentProcessId || parentSessionId
			|| !nonceHex.empty () || container)
			return i2p::unexpected ("invalid startup probe authority");
		if (!IsKnownRole (role) || !IsSafeCommandLineToken (RoleName (role)))
			return i2p::unexpected ("unknown or unusable worker role");
		if (workerMode && !WindowsWorkerRoleHasBackend (role))
			return i2p::unexpected ("Windows worker role has no implemented backend");
		// Containment is not an option: a worker outside a Job Object cannot be
		// stopped as a tree, cannot be bounded and is not covered by
		// KILL_ON_JOB_CLOSE. Refuse the policy instead of spawning an
		// uncontained process.
		if (!policy.useJobObject) return i2p::unexpected ("worker spawn requires a Job Object");

		std::wstring nonce = nonceHex;
		if (workerMode)
		{
			if (nonce.empty ())
			{
				auto generated = GenerateWindowsWorkerNonce ();
				if (!generated) return i2p::unexpected (generated.error ());
				nonce = std::move (*generated);
			}
			const auto nonceText = NarrowAscii (nonce);
			if (!nonceText) return i2p::unexpected ("worker nonce is not ASCII hex");
			auto nonceBytes = DecodeWindowsWorkerNonce (*nonceText);
			if (!nonceBytes) return i2p::unexpected ("worker nonce: " + nonceBytes.error ());
		}

		// The isolation table, not the caller, decides which mechanism a role
		// uses
		// and whether it may reach the network or the filesystem. A mismatch
		// fails
		// closed instead of silently degrading to a weaker boundary.
		const WindowsRoleIsolation isolation = GetWindowsRoleIsolation (role);
		if (isolation.restrictedToken != policy.useRestrictedToken
			|| isolation.appContainer != policy.useAppContainer
			|| isolation.lowPrivilegeAppContainer != policy.useLowPrivilegeAppContainer
			|| isolation.lowIntegrity != policy.lowIntegrity
			|| isolation.internetClient != policy.allowNetwork
			|| isolation.persistentWrites != policy.allowPersistentWrites)
			return i2p::unexpected ("worker policy does not match the role isolation table");
		const bool useContainer = container != nullptr;
		if (isolation.appContainer || isolation.lowPrivilegeAppContainer)
		{
			if (!useContainer)
				return i2p::unexpected ("worker role requires an AppContainer process; refusing to spawn without one");
		}
		else if (useContainer)
			return i2p::unexpected ("worker role does not accept an AppContainer process");
		if (useContainer)
		{
			if (!container->IsValid ()) return i2p::unexpected ("worker AppContainer is not valid");
			auto validated = ValidateWindowsAppContainerForRole (*container, role);
			if (!validated) return i2p::unexpected (validated.error ());
		}
		if (isolation.internetClient && !useContainer)
			return i2p::unexpected ("network worker requires an AppContainer with an Internet capability");
		if (isolation.persistentWrites)
		{
			if (!useContainer) return i2p::unexpected ("persistent-write worker requires an AppContainer");
			if (policy.persistentWriteRoot.empty ())
				return i2p::unexpected ("persistent-write worker has no delegated root");
			// Do not grant the AppContainer a directory. The parent
			// delegates one object after authenticated admission.
		}
		const bool lowPrivilege = useContainer && (container->LowPrivilege () || isolation.lowPrivilegeAppContainer);

		// Every Windows worker is contained by a Job Object; the policy check
		// above makes that unconditional, so the only acceptable outcome here
		// is a valid Job Object handle. The flag reports the nested-topology
		// variant (no UI restrictions) so the caller can publish it.
		bool jobUiRestrictions = true;
		auto job = CreateWorkerJobObject (policy, &jobUiRestrictions);
		if (!job) return i2p::unexpected (job.error ());
		// A job handle that is not valid would silently skip both the atomic
		// JOB_LIST attribute and the fallback assignment, so the worker would
		// run outside its containment boundary. Fail closed instead.
		if (!job->IsValid ()) return i2p::unexpected ("worker Job Object is not valid");
		WindowsHandle token;
		if (!useContainer)
		{
			auto created = CreateRestrictedWorkerToken (policy);
			if (!created) return i2p::unexpected (created.error ());
			token = std::move (*created);
		}

		std::vector<wchar_t> environmentBlock;
		std::wstring workingDirectory;
		std::string environmentError;
		if (!BuildMinimalWorkerEnvironment (environmentBlock, workingDirectory, environmentError))
			return i2p::unexpected (environmentError);

		const std::wstring commandLine = workerMode
			? L"\"" + executable + L"\" --privsep-worker " + RoleName (role) + L" " + pipeName + L" "
				+ std::to_wstring (parentProcessId) + L" " + std::to_wstring (parentSessionId) + L" " + nonce
			: L"\"" + executable + L"\" --windows-startup-probe";

		// STARTF_USESTDHANDLES requires inheritable handles and enabled
		// inheritance. An explicit handle list delegates only these NUL
		// handles, never service consoles, log pipes or process handles.
		SECURITY_ATTRIBUTES standardAttributes { };
		standardAttributes.nLength = sizeof (standardAttributes);
		standardAttributes.bInheritHandle = TRUE;
		ScopedHandle nullInput (CreateFileW (
			L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &standardAttributes, OPEN_EXISTING, 0, nullptr));
		ScopedHandle nullOutput (CreateFileW (
			L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &standardAttributes, OPEN_EXISTING, 0, nullptr));
		ScopedHandle nullError (CreateFileW (
			L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &standardAttributes, OPEN_EXISTING, 0, nullptr));
		if (!nullInput || !nullOutput || !nullError)
			return i2p::unexpected ("CreateFile(NUL): " + Win32ErrorText (GetLastError ()));

		// Attribute-list ownership: each attempt owns one buffer, freed
		// exactly once. Every value handed to UpdateProcThreadAttribute must
		// stay alive until DeleteProcThreadAttributeList, because the API
		// stores the pointer and the kernel reads the value during the
		// CreateProcess call. Keeping the value storage in this object (and
		// not in the builder's stack frame) is load-bearing: a dangling
		// attribute value is undefined behavior, and for
		// PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES it makes CreateProcess
		// fail with ERROR_INVALID_PARAMETER for every image.
		struct AttributeList
		{
			std::vector<BYTE> buffer;
			LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
			HANDLE jobHandle = nullptr;
			HANDLE standardHandles[3] { };
			DWORD64 mitigation = 0;
			SECURITY_CAPABILITIES capabilities { };
			DWORD allApplicationPackages = 0;
			/* True when JOB_LIST was accepted by UpdateProcThreadAttribute. */
			bool jobAttributeAdded = false;

			AttributeList () = default;
			AttributeList (const AttributeList &) = delete;
			AttributeList & operator= (const AttributeList &) = delete;
			~AttributeList ()
			{
				if (list) DeleteProcThreadAttributeList (list);
			}
		};

		STARTUPINFOEXW startup { };
		startup.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = nullInput.get ();
		startup.StartupInfo.hStdOutput = nullOutput.get ();
		startup.StartupInfo.hStdError = nullError.get ();

		// Build one attribute list. `includeJob` selects the atomic job
		// attribute; every other mechanism is mandatory for this spawn and a
		// failure to add it aborts the attempt instead of silently spawning a
		// weaker worker. The handle list is mandatory on both attempts; the
		// job fallback must not turn scoped inheritance into general
		// inheritance.
		auto buildAttributeList = [&] (AttributeList & attributes, bool includeJob, std::string & error) -> bool
		{
			DWORD attributeCount = 1; // mandatory standard-handle list
			if (policy.useMitigationPolicy) ++attributeCount;
			if (includeJob && job->IsValid ()) ++attributeCount;
			if (useContainer) ++attributeCount;
			if (lowPrivilege) ++attributeCount;
			SIZE_T attributeSize = 0;
			// The first call is expected to fail with ERROR_INSUFFICIENT_BUFFER
			// and reports the required size; only a zero size is an error.
			(void)InitializeProcThreadAttributeList (nullptr, attributeCount, 0, &attributeSize);
			if (attributeSize == 0)
			{
				error = "InitializeProcThreadAttributeList: " + Win32ErrorText (GetLastError ());
				return false;
			}
			// std::vector storage comes from operator new, so the buffer is
			// aligned for LPPROC_THREAD_ATTRIBUTE_LIST without extra work.
			attributes.buffer.resize (attributeSize);
			attributes.list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (attributes.buffer.data ());
			if (!InitializeProcThreadAttributeList (attributes.list, attributeCount, 0, &attributeSize))
			{
				error = "InitializeProcThreadAttributeList: " + Win32ErrorText (GetLastError ());
				attributes.list = nullptr;
				return false;
			}
			attributes.standardHandles[0] = nullInput.get ();
			attributes.standardHandles[1] = nullOutput.get ();
			attributes.standardHandles[2] = nullError.get ();
			if (!UpdateProcThreadAttribute (attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
					attributes.standardHandles, sizeof (attributes.standardHandles), nullptr, nullptr))
			{
				error = "UpdateProcThreadAttribute(standard handles): " + Win32ErrorText (GetLastError ());
				return false;
			}

			if (policy.useMitigationPolicy)
			{
				// Keep DEP, SEHOP, mandatory ASLR, heap termination and strict
				// handle checks enabled, disable legacy extension points and
				// dynamic code (every Windows worker is a native image, none of
				// them is Python or a JIT host), and require CFG for the images
				// that support it. The DEP-ATL compatibility emulation bit is
				// deliberately not set; it would weaken DEP and is not defined by
				// the MinGW headers.
				attributes.mitigation = PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE
					| PROCESS_CREATION_MITIGATION_POLICY_SEHOP_ENABLE
					| PROCESS_CREATION_MITIGATION_POLICY_FORCE_RELOCATE_IMAGES_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON
					| PROCESS_CREATION_MITIGATION_POLICY_CONTROL_FLOW_GUARD_ALWAYS_ON;
				if (!UpdateProcThreadAttribute (attributes.list, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY,
						&attributes.mitigation, sizeof (attributes.mitigation), nullptr, nullptr))
				{
					error = "UpdateProcThreadAttribute(mitigation): " + Win32ErrorText (GetLastError ());
					return false;
				}
			}

			if (includeJob && job->IsValid ())
			{
				attributes.jobHandle = job->Native ();
				// The process is created suspended either way, so the fallback
				// assignment below also happens before the first instruction
				// runs. A rejected update simply leaves the attribute out.
				attributes.jobAttributeAdded
					= UpdateProcThreadAttribute (attributes.list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
						  &attributes.jobHandle, sizeof (attributes.jobHandle), nullptr, nullptr)
					!= FALSE;
			}

			if (useContainer)
			{
				if (!container->Sid ())
				{
					error = "worker AppContainer has no SID";
					return false;
				}
				attributes.capabilities.AppContainerSid = container->Sid ();
				attributes.capabilities.Capabilities
					= const_cast<SID_AND_ATTRIBUTES *> (container->Capabilities ().data ());
				attributes.capabilities.CapabilityCount = static_cast<DWORD> (container->Capabilities ().size ());
				attributes.capabilities.Reserved = 0;
				// The container owns the SID and the capability array, and it
				// outlives this call, so only the descriptors need to persist.
				if (!UpdateProcThreadAttribute (attributes.list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
						&attributes.capabilities, sizeof (attributes.capabilities), nullptr, nullptr))
				{
					error = "UpdateProcThreadAttribute(security capabilities): " + Win32ErrorText (GetLastError ());
					return false;
				}

				if (lowPrivilege)
				{
					// A low-privilege AppContainer is the same profile without
					// the implicit all-application-packages capability.
					attributes.allApplicationPackages = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
					if (!UpdateProcThreadAttribute (attributes.list, 0,
							PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &attributes.allApplicationPackages,
							sizeof (attributes.allApplicationPackages), nullptr, nullptr))
					{
						error = "UpdateProcThreadAttribute(low privilege): " + Win32ErrorText (GetLastError ());
						return false;
					}
				}
			}
			return true;
		};

		// Two bounded attempts. The first asks the kernel to place the
		// suspended child in the Job Object atomically; a service host that
		// already owns this process in a Job Object can refuse a nested job,
		// which surfaces as ERROR_INVALID_PARAMETER (or ERROR_ACCESS_DENIED /
		// ERROR_NOT_SUPPORTED) from CreateProcess. The second attempt creates
		// the same suspended process without that attribute and assigns it
		// below, still before the first instruction runs. Containment is
		// identical: a process that cannot be assigned is terminated and the
		// spawn fails.
		PROCESS_INFORMATION processInfo { };
		BOOL created = FALSE;
		bool jobInAttributeList = false;
		std::string lastCreateError;
		for (const bool includeJob : { true, false })
		{
			AttributeList attributes;
			std::string attributeError;
			if (!buildAttributeList (attributes, includeJob, attributeError)) return i2p::unexpected (attributeError);

			// CreateProcessW is documented to modify the mutable command-line
			// buffer it is given, so every attempt builds its own copy from the
			// immutable string. Reusing one buffer would let a rejected first
			// attempt hand a truncated or rewritten command line to the second,
			// which would start the wrong process arguments while still
			// reporting a successful spawn.
			std::vector<wchar_t> mutableCommandLine (commandLine.begin (), commandLine.end ());
			mutableCommandLine.push_back (L'\0');

			const bool extended = attributes.list != nullptr;
			// STARTUPINFOEXW.cb must be sizeof(STARTUPINFO) unless
			// EXTENDED_STARTUPINFO_PRESENT is set, so the two values always move
			// together.
			startup.StartupInfo.cb = static_cast<DWORD> (extended ? sizeof (startup) : sizeof (STARTUPINFOW));
			startup.lpAttributeList = attributes.list;
			const bool noWindowProbe = mode == WindowsSpawnMode::StartupProbeNoWindow;
			const DWORD consoleFlag = noWindowProbe ? CREATE_NO_WINDOW : DETACHED_PROCESS;
			const DWORD creationFlags = consoleFlag | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT
				| (extended ? EXTENDED_STARTUPINFO_PRESENT : 0u);
			if (useContainer)
				created = CreateProcessW (executable.c_str (), mutableCommandLine.data (), nullptr, nullptr, TRUE,
					creationFlags, environmentBlock.data (), workingDirectory.c_str (), &startup.StartupInfo,
					&processInfo);
			else
				created = CreateProcessAsUserW (token.Native (), executable.c_str (), mutableCommandLine.data (),
					nullptr, nullptr, TRUE, creationFlags, environmentBlock.data (), workingDirectory.c_str (),
					&startup.StartupInfo, &processInfo);
			// The list dies with this iteration; CreateProcess has copied what
			// it needs by the time it returns.
			startup.lpAttributeList = nullptr;
			if (created)
			{
				jobInAttributeList = attributes.jobAttributeAdded;
				break;
			}
			const DWORD error = GetLastError ();
			lastCreateError = "CreateProcess(worker): " + Win32ErrorText (error);
			// Only a rejected job attribute is worth a second attempt: an
			// inaccessible image, a token problem or a policy rejection would
			// fail identically.
			const bool jobRejected = includeJob && job->IsValid ()
				&& (error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED || error == ERROR_NOT_SUPPORTED);
			if (!jobRejected) return i2p::unexpected (lastCreateError);
		}
		if (!created) return i2p::unexpected (lastCreateError);

		WindowsWorkerProcess worker;
		worker.process.Reset (processInfo.hProcess);
		worker.thread.Reset (processInfo.hThread);
		// Closing handles cannot stop a suspended child that has not yet
		// joined the Job. Guard allocating metadata/error paths as well.
		auto terminateUnpublished = i2p::modern::ScopeExit (
			[&worker] () noexcept { (void)worker.TerminateAndWait (2000, ERROR_PROCESS_ABORTED); });
		worker.job = std::move (*job);
		worker.processId = processInfo.dwProcessId;
		worker.nonceHex = nonce;
		worker.jobUiRestrictions = jobUiRestrictions;
		// PROC_THREAD_ATTRIBUTE_JOB_LIST already placed the suspended process
		// in the job; the fallback assigns it before the first instruction
		// runs.
		if (!jobInAttributeList && worker.job.IsValid ()
			&& !AssignProcessToJobObject (worker.job.Native (), worker.process.Native ()))
		{
			const std::string error = "AssignProcessToJobObject: " + Win32ErrorText (GetLastError ());
			return i2p::unexpected (error);
		}
		if (ResumeThread (worker.thread.Native ()) == static_cast<DWORD> (-1))
		{
			const std::string error = "ResumeThread: " + Win32ErrorText (GetLastError ());
			return i2p::unexpected (error);
		}
		// Publication moves only handles and metadata, without allocation.
		static_assert (std::is_nothrow_move_constructible_v<WindowsWorkerProcess>);
		terminateUnpublished.dismiss ();
		return worker;
	}
}

bool IsLocalWindowsPipeName (const std::wstring & name)
{
	return IsLocalPipeName (name);
}

bool IsSafeWindowsCommandLineToken (const std::wstring & token)
{
	return IsSafeCommandLineToken (token);
}

i2p::expected<WindowsWorkerProcess, std::string> SpawnWindowsWorker (const std::wstring & executable,
	WindowsWorkerRole role, const std::wstring & pipeName, DWORD parentProcessId, DWORD parentSessionId,
	const std::wstring & nonceHex, const WindowsAppContainer * container, const WindowsWorkerPolicy & policy)
{
	return SpawnContainedWindowsProcess (WindowsSpawnMode::Worker, executable, role, pipeName, parentProcessId,
		parentSessionId, nonceHex, container, policy);
}

i2p::expected<WindowsWorkerProcess, std::string> SpawnWindowsWorkerStartupProbe (
	const std::wstring & executable, WindowsStartupProbeConsole console)
{
	const bool noWindow = console == WindowsStartupProbeConsole::NoWindow;
	const auto mode = noWindow ? WindowsSpawnMode::StartupProbeNoWindow : WindowsSpawnMode::StartupProbe;
	return SpawnContainedWindowsProcess (mode, executable, WindowsWorkerRole::Supervisor, { }, 0, 0, { }, nullptr,
		GetWindowsWorkerPolicy (WindowsWorkerRole::Supervisor));
}

bool WindowsWorkerProcess::Wait (DWORD timeoutMs) const
{
	return WaitUntil (DeadlineAfter (timeoutMs));
}

bool WindowsWorkerProcess::WaitUntil (WindowsDeadline deadline) const
{
	return process.IsValid ()
		&& WaitForSingleObject (process.Native (), RemainingDeadlineMs (deadline)) == WAIT_OBJECT_0;
}

DWORD WindowsWorkerProcess::ExitCode () const
{
	DWORD code = 0;
	if (!process.IsValid () || !GetExitCodeProcess (process.Native (), &code)) return ERROR_PROCESS_ABORTED;
	return code;
}

// Termination order is job first, process second, wait last: the job
// covers
// every process the worker created, and the wait keeps the process
// handle alive
// until the kernel is done with it. A timeout returns false and leaves
// the
// KILL_ON_JOB_CLOSE backstop to finish the teardown when the handles go
// away.
bool WindowsWorkerProcess::TerminateAndWait (DWORD timeoutMs, UINT exitCode)
{
	return TerminateAndWaitUntil (DeadlineAfter (timeoutMs), exitCode);
}

bool WindowsWorkerProcess::TerminateAndWaitUntil (WindowsDeadline deadline, UINT exitCode)
{
	// The job owns every process the worker created; closing the job first
	// prevents an orphaned child from outliving its parent.
	if (job.IsValid ()) (void)TerminateJobObject (job.Native (), exitCode);
	if (!process.IsValid ()) return true;
	(void)TerminateProcess (process.Native (), exitCode);
	return WaitForSingleObject (process.Native (), RemainingDeadlineMs (deadline)) == WAIT_OBJECT_0;
}

bool WindowsWorkerProcess::Stop (DWORD timeoutMs)
{
	return StopUntil (DeadlineAfter (timeoutMs));
}

bool WindowsWorkerProcess::StopUntil (WindowsDeadline deadline)
{
	if (!process.IsValid ()) return true;
	if (WaitForSingleObject (process.Native (), RemainingDeadlineMs (deadline)) == WAIT_OBJECT_0) return true;
	// A graceful timeout consumes the budget; forcing exit cannot start
	// another equally long wait. Job close remains the teardown backstop.
	return TerminateAndWaitUntil (deadline);
}

// Deterministic name for tests and local tools: it is derived from the
// configured endpoint, so it is guessable by any local process.
// Authorization
// is the protected DACL plus the PID/session/token/nonce accept, never
// the
// name; a production supervisor uses MakeRandomPipeName() so two
// generations
// cannot collide or be anticipated.
i2p::expected<std::wstring, std::string> MakePrivatePipeName (std::string_view endpoint)
{
	const std::wstring normalized = NormalizeEndpoint (endpoint);
	if (normalized.empty ()) return i2p::unexpected ("empty worker endpoint");
	uint64_t hash = 14695981039346656037ULL;
	for (wchar_t ch : normalized)
	{
		hash ^= static_cast<uint64_t> (ch);
		hash *= 1099511628211ULL;
	}
	std::wostringstream name;
	name << L"\\\\.\\pipe\\openi2pd-worker-" << std::hex << std::nouppercase << std::setw (16) << std::setfill (L'0')
		 << hash;
	return name.str ();
}

i2p::expected<std::wstring, std::string> MakeRandomPipeName ()
{
	unsigned char random[16] { };
	const NTSTATUS status = BCryptGenRandom (nullptr, random, sizeof (random), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	if (status < 0) return i2p::unexpected ("BCryptGenRandom failed");
	std::wostringstream name;
	name << L"\\\\.\\pipe\\openi2pd-worker-" << std::hex << std::nouppercase << std::setfill (L'0');
	for (unsigned char byte : random) name << std::setw (2) << static_cast<unsigned int> (byte);
	return name.str ();
}

namespace
{
	/* A worker has no log sink before its channel is configured. */
	void WorkerFault (const char * text)
	{
		OutputDebugStringA (text);
		OutputDebugStringA ("\n");
	}

	bool InheritedWorkerStandardHandlesAreSafeSink ()
	{
		// The supervisor's explicit handle list supplies NUL handles. A
		// directly invoked worker must not keep an operator terminal, console,
		// pipe or file here. NUL and similar character devices are not
		// consoles; GetConsoleMode rejects an interactive terminal.
		STARTUPINFOW startup { };
		GetStartupInfoW (&startup);
		if (!(startup.dwFlags & STARTF_USESTDHANDLES)) return false;
		const HANDLE handles[] = { startup.hStdInput, startup.hStdOutput, startup.hStdError };
		for (HANDLE handle : handles)
		{
			if (!handle || handle == INVALID_HANDLE_VALUE) return false;
			DWORD flags = 0;
			if (!GetHandleInformation (handle, &flags)) return false;
			if (GetFileType (handle) != FILE_TYPE_CHAR) return false;
			DWORD mode = 0;
			if (GetConsoleMode (handle, &mode)) return false;
		}
		return true;
	}

	bool PinWorkerStandardHandles ()
	{
		// A directly invoked worker must not inherit the operator's terminal
		// or a service-manager log pipe. There is no descriptor channel on
		// Windows, so stdio is a pure liability for every role. The worker
		// runs at low mandatory integrity; \Device\Null is unlabelled
		// (medium) on some Windows builds, so opening it can be denied there.
		// In that case accept the supervisor's inherited NUL handles only after
		// validating all three as non-console character-device handles. The
		// worker never writes stdio, so a read-only NUL output handle is also a
		// fail-closed fallback when a fresh open succeeds only for reading.
		SECURITY_ATTRIBUTES attributes { };
		attributes.nLength = sizeof (attributes);
		attributes.bInheritHandle = FALSE;
		auto openNull = [&attributes] (DWORD access) {
			return CreateFileW (L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0,
				nullptr);
		};
		HANDLE input = openNull (GENERIC_READ);
		if (input == INVALID_HANDLE_VALUE) return InheritedWorkerStandardHandlesAreSafeSink ();
		HANDLE output = openNull (GENERIC_WRITE);
		if (output == INVALID_HANDLE_VALUE && GetLastError () == ERROR_ACCESS_DENIED) output = openNull (GENERIC_READ);
		if (output == INVALID_HANDLE_VALUE)
		{
			CloseHandle (input);
			return InheritedWorkerStandardHandlesAreSafeSink ();
		}
		if (!SetStdHandle (STD_INPUT_HANDLE, input) || !SetStdHandle (STD_OUTPUT_HANDLE, output)
			|| !SetStdHandle (STD_ERROR_HANDLE, output))
		{
			CloseHandle (input);
			CloseHandle (output);
			return false;
		}
		return true;
	}

	i2p::expected<DWORD, std::string> ParseUnsignedDword (std::string_view text)
	{
		if (text.empty () || text.size () > 10) return i2p::unexpected ("invalid numeric worker argument");
		DWORD value = 0;
		for (char ch : text)
		{
			if (ch < '0' || ch > '9') return i2p::unexpected ("invalid numeric worker argument");
			const DWORD digit = static_cast<DWORD> (ch - '0');
			if (value > (std::numeric_limits<DWORD>::max () - digit) / 10)
				return i2p::unexpected ("numeric worker argument is out of range");
			value = value * 10 + digit;
		}
		return value;
	}
}

// Parser seams for the worker command-line identity. They stay separate
// from the anonymous helpers so the Windows-only tests can witness that
// service session zero is accepted while an omitted or malformed value
// and a zero parent PID are refused.
i2p::expected<DWORD, std::string> ParseWindowsWorkerProcessIdArgument (std::string_view text)
{
	auto value = ParseUnsignedDword (text);
	if (!value) return value;
	if (*value == 0) return i2p::unexpected ("numeric worker argument must not be zero");
	return value;
}

i2p::expected<DWORD, std::string> ParseWindowsWorkerSessionArgument (std::string_view text)
{
	return ParseUnsignedDword (text);
}

int RunWindowsWorker (std::string_view roleArgument, std::string_view pipeName, std::string_view parentPid,
	std::string_view parentSession, std::string_view nonceHex)
{
	if (!PinWorkerStandardHandles ())
	{
		WorkerFault ("privsep worker: cannot pin standard handles");
		return 10;
	}
	// The command line is only a claim: the pipe connection is bound to
	// the
	// supervisor PID/session and the nonce below, so a hand-started worker
	// cannot serve a role it was not spawned for.
	const auto role = RoleFromName (roleArgument);
	if (!role)
	{
		WorkerFault ("privsep worker: unknown role");
		return 11;
	}
	if (!WindowsWorkerRoleHasBackend (*role))
	{
		WorkerFault ("privsep worker: role has no Windows backend");
		return 12;
	}
	if (!ValidateCurrentWindowsWorkerToken (*role))
	{
		WorkerFault ("privsep worker: token does not match the role isolation policy");
		return 13;
	}
	const auto pid = ParseWindowsWorkerProcessIdArgument (parentPid);
	const auto session = ParseWindowsWorkerSessionArgument (parentSession);
	const auto name = WidenAscii (pipeName);
	if (!pid || !session || !name || !IsLocalPipeName (*name))
	{
		WorkerFault ("privsep worker: invalid supervisor pipe or parent identity");
		return 14;
	}
	DWORD ownSession = 0;
	if (!ProcessIdToSessionId (GetCurrentProcessId (), &ownSession) || ownSession != *session)
	{
		WorkerFault ("privsep worker: worker session does not match the supervisor");
		return 15;
	}
	const auto nonce = DecodeWindowsWorkerNonce (nonceHex);
	if (!nonce)
	{
		WorkerFault ("privsep worker: invalid spawn nonce");
		return 16;
	}
	auto connected = WindowsChannel::ConnectBound (*name, *pid, *session, WORKER_CONNECT_TIMEOUT_MS);
	if (!connected)
	{
		WorkerFault ("privsep worker: cannot connect to the supervisor pipe");
		const std::string & error = connected.error ();
		static constexpr const char * createPrefix = "CreateFile(worker pipe) error ";
		if (error.rfind (createPrefix, 0) == 0)
		{
			unsigned long code = 0;
			bool haveDigit = false;
			for (size_t index = std::char_traits<char>::length (createPrefix); index < error.size () && error[index] != ':';
				 ++index)
			{
				if (error[index] < '0' || error[index] > '9') return 26;
				code = code * 10 + static_cast<unsigned long> (error[index] - '0');
				if (code > 999) return 26;
				haveDigit = true;
			}
			return haveDigit ? static_cast<int> (1000 + code) : 26;
		}
		if (error.find ("WaitNamedPipe/CreateFile") != std::string::npos) return 20;
		if (error.find ("SetNamedPipeHandleState") != std::string::npos) return 21;
		if (error.find ("GetNamedPipeServerProcessId") != std::string::npos) return 22;
		if (error.find ("GetNamedPipeServerSessionId") != std::string::npos) return 23;
		if (error.find ("server PID/session") != std::string::npos) return 24;
		if (error.find ("not local") != std::string::npos) return 25;
		return 17;
	}
	auto & channel = *connected;
	auto hello = EncodeWorkerHelloFrame (*role, *nonce);
	if (!hello || !channel.Send ({ MessageType::WorkerHello, 0, std::move (*hello) }, WORKER_HELLO_TIMEOUT_MS))
	{
		WorkerFault ("privsep worker: cannot send the identity handshake");
		return 18;
	}
	// The handshake is consumed and accepted before the role applies: the
	// registry lets only the core receive WorkerHello.
	channel.SetRole (*role);
	if (*role == WindowsWorkerRole::ReseedVerifier) return RunWindowsReseedVerifier (channel);
	WindowsLogSink logFile;
	bool cappedRecord = false;
	uint32_t storageRequest = 0;
	while (true)
	{
		auto received = channel.Receive (1000);
		if (!received)
		{
			WorkerFault ("privsep worker: supervisor channel closed");
			return 1;
		}
		if (!received->has_value ()) continue; // idle poll or a refused frame
		const Message & message = **received;
		switch (message.type)
		{
		case MessageType::Ping:
			if (*role == WindowsWorkerRole::Log && !logFile.Ready ()) return 1;
			if (!message.payload.empty ())
			{
				WorkerFault ("privsep worker: invalid ping");
				return 1;
			}
			if (*role == WindowsWorkerRole::Log && cappedRecord)
			{
				cappedRecord = false;
				if (!channel.Send ({ MessageType::Error, message.requestId,
										EncodeError (MessageType::LogRecord, ErrorCode::Busy,
											"log sink byte budget reached") },
						WORKER_CONTROL_TIMEOUT_MS))
				{
					WorkerFault ("privsep worker: cannot send capped-log reply");
					return 1;
				}
				break;
			}
			if (!channel.Send ({ MessageType::Pong, message.requestId, { } }, WORKER_CONTROL_TIMEOUT_MS))
			{
				WorkerFault ("privsep worker: cannot send pong");
				return 1;
			}
			break;
		case MessageType::WindowsRouterRead:
		case MessageType::WindowsRouterWrite:
			if (*role != WindowsWorkerRole::Storage || !WindowsRouterStorage::Serve (message, storageRequest)) return 1;
			if (!channel.Send ({ MessageType::RouterStorageReply, message.requestId, std::string (1, '\0') }, 1000))
				return 1;
			break;
		case MessageType::ConfigureWindowsLog:
			if (*role != WindowsWorkerRole::Log || !logFile.Configure (message)) return 1;
			cappedRecord = false;
			break;
		case MessageType::LogRecord:
		{
			if (*role != WindowsWorkerRole::Log) return 1;
			const auto result = logFile.Write (message);
			if (result == WindowsLogWriteResult::Failed) return 1;
			cappedRecord = result == WindowsLogWriteResult::Capped;
			break;
		}
		case MessageType::Shutdown: return 0;
		case MessageType::Error: WorkerFault ("privsep worker: supervisor refused a frame"); return 1;
		default:
			// A role without a corresponding backend may not consume a
			// data frame. Send a typed refusal and exit
			// instead of silently ignoring it or starting the router here.
			(void)channel.Send ({ MessageType::Error, message.requestId,
									EncodeError (message.type, ErrorCode::NotAuthorized,
										"no Windows worker backend is implemented for this role") },
				WORKER_CONTROL_TIMEOUT_MS);
			WorkerFault ("privsep worker: no Windows worker backend for this role");
			return 1;
		}
	}
}

}

#endif
