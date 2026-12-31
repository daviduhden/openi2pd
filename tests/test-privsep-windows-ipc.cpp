/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep windows ipc.
 *
 * Windows-only checks for the worker pipe transport: role
 * authorization, private DACL derivation with an optional AppContainer
 * SID, spawn-nonce and WorkerHello binding, identity-bound accept with
 * rejection and re-arm, frame bounds, descriptor refusal, delivery of
 * the typed refusal to a bound worker, cancellation delivery and
 * reconnect behavior.
 *
 */

#ifndef _WIN32
#error "test-privsep-windows-ipc is a Windows-only test"
#endif

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
// The CMake target already supplies these as compile definitions; only
// provide them when the test is compiled standalone.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#ifndef SECURITY_MANDATORY_LOW_RID
#define SECURITY_MANDATORY_LOW_RID 0x00001000
#endif

#include <cassert>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "privsep/WindowsIpc.h"
#include "privsep/WindowsIsolation.h"
#include "privsep/ReseedVerifier.h"
#include "TemporaryDirectory.h"
#include "Modern.h"

using namespace i2p::privsep;

namespace i2p::privsep
{
// Declaration-only test seams implemented with the production command-
// line parser in privsep/WindowsIpc.cpp.
i2p::expected<DWORD, std::string> ParseWindowsWorkerProcessIdArgument (std::string_view text);
i2p::expected<DWORD, std::string> ParseWindowsWorkerSessionArgument (std::string_view text);
}

namespace
{
/*
 * A nonce-shaped 32-byte pattern; the value never has to be secret here.
 */
std::string TestNonce ()
{
	std::string nonce (WINDOWS_WORKER_NONCE_SIZE, '\0');
	for (size_t i = 0; i < nonce.size (); ++i) nonce[i] = static_cast<char> (0x40 + i);
	return nonce;
}

std::wstring TestNonceHexA ()
{
	return EncodeWindowsWorkerNonce (TestNonce ());
}

std::wstring OtherNonceHex ()
{
	std::string nonce (WINDOWS_WORKER_NONCE_SIZE, '\0');
	for (size_t i = 0; i < nonce.size (); ++i) nonce[i] = static_cast<char> (0x80 + i);
	return EncodeWindowsWorkerNonce (nonce);
}

/* Narrow the ASCII hex accepted by DecodeWindowsWorkerNonce. */
std::string NarrowHex (const std::wstring & hex)
{
	std::string narrow;
	narrow.reserve (hex.size ());
	for (const wchar_t c : hex) narrow.push_back (static_cast<char> (c));
	return narrow;
}

DWORD CurrentSessionId ()
{
	DWORD session = 0;
	// The query has a side effect, so it must never live inside the
	// assertion.
	const BOOL resolved = ProcessIdToSessionId (GetCurrentProcessId (), &session);
	(void)resolved;
	assert (resolved);
	return session;
}

std::wstring CurrentUserSidText ()
{
	HANDLE token = nullptr;
	assert (OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token));
	DWORD size = 0;
	GetTokenInformation (token, TokenUser, nullptr, 0, &size);
	assert (GetLastError () == ERROR_INSUFFICIENT_BUFFER && size >= sizeof (TOKEN_USER));
	std::vector<BYTE> buffer (size);
	assert (GetTokenInformation (token, TokenUser, buffer.data (), size, &size));
	LPWSTR text = nullptr;
	assert (ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER *> (buffer.data ())->User.Sid, &text));
	std::wstring result (text);
	LocalFree (text);
	CloseHandle (token);
	return result;
}

std::vector<BYTE> QueryTokenBuffer (HANDLE token, TOKEN_INFORMATION_CLASS infoClass)
{
	DWORD size = 0;
	if (!GetTokenInformation (token, infoClass, nullptr, 0, &size))
		assert (GetLastError () == ERROR_INSUFFICIENT_BUFFER);
	if (size < 512) size = 512;
	for (unsigned attempt = 0; attempt < 4; ++attempt)
	{
		std::vector<BYTE> buffer (size);
		DWORD returned = size;
		if (GetTokenInformation (token, infoClass, buffer.data (), size, &returned)) return buffer;
		assert (GetLastError () == ERROR_INSUFFICIENT_BUFFER);
		if (returned <= size) size *= 2;
		else size = returned;
	}
	assert (false);
	return { };
}

bool SidInWellKnown (PSID sid, WELL_KNOWN_SID_TYPE type)
{
	BYTE buffer[SECURITY_MAX_SID_SIZE] { };
	DWORD size = static_cast<DWORD> (sizeof (buffer));
	return CreateWellKnownSid (type, nullptr, buffer, &size) && EqualSid (sid, buffer);
}

void CheckRestrictedTokenHardening (HANDLE token)
{
	const std::wstring userSidText = CurrentUserSidText ();
	PSID expectedUser = nullptr;
	assert (ConvertStringSidToSidW (userSidText.c_str (), &expectedUser));
	auto releaseUser = i2p::modern::ScopeExit ([expectedUser] { LocalFree (expectedUser); });

	DWORD integrity = 0;
	{
		const auto buffer = QueryTokenBuffer (token, TokenIntegrityLevel);
		auto * label = reinterpret_cast<const TOKEN_MANDATORY_LABEL *> (buffer.data ());
		assert (label->Label.Sid && IsValidSid (label->Label.Sid));
		const auto * count = GetSidSubAuthorityCount (label->Label.Sid);
		assert (count && *count > 0);
		integrity = *GetSidSubAuthority (label->Label.Sid, *count - 1);
	}
	assert (integrity == SECURITY_MANDATORY_LOW_RID);

	// LUA_TOKEN on an elevated parent may retain TokenElevation; the
	// restriction contract is verified through privileges, group state,
	// restricting SIDs, low integrity and the default DACL instead.
	{
		const auto buffer = QueryTokenBuffer (token, TokenGroups);
		auto * groups = reinterpret_cast<const TOKEN_GROUPS *> (buffer.data ());
		for (DWORD index = 0; index < groups->GroupCount; ++index)
		{
			PSID sid = groups->Groups[index].Sid;
			assert (sid && IsValidSid (sid));
			const bool adminGroup = SidInWellKnown (sid, WinBuiltinAdministratorsSid)
				|| SidInWellKnown (sid, WinBuiltinPowerUsersSid);
			if (adminGroup)
				assert ((groups->Groups[index].Attributes & SE_GROUP_USE_FOR_DENY_ONLY) != 0
					|| (groups->Groups[index].Attributes & SE_GROUP_ENABLED) == 0);
		}
	}

	{
		const auto buffer = QueryTokenBuffer (token, TokenPrivileges);
		auto * privileges = reinterpret_cast<const TOKEN_PRIVILEGES *> (buffer.data ());
		LUID changeNotify { };
		assert (LookupPrivilegeValueW (nullptr, L"SeChangeNotifyPrivilege", &changeNotify));
		bool changeNotifyFound = false;
		for (DWORD index = 0; index < privileges->PrivilegeCount; ++index)
		{
			const auto & entry = privileges->Privileges[index];
			assert (entry.Luid.LowPart == changeNotify.LowPart && entry.Luid.HighPart == changeNotify.HighPart);
			assert ((entry.Attributes & SE_PRIVILEGE_ENABLED) != 0);
			changeNotifyFound = true;
		}
		assert (changeNotifyFound);
	}

	{
		const auto buffer = QueryTokenBuffer (token, TokenRestrictedSids);
		auto * groups = reinterpret_cast<const TOKEN_GROUPS *> (buffer.data ());
		bool userFound = false;
		bool usersFound = false;
		bool worldFound = false;
		bool restrictedFound = false;
		for (DWORD index = 0; index < groups->GroupCount; ++index)
		{
			PSID sid = groups->Groups[index].Sid;
			assert (sid && IsValidSid (sid));
			if (EqualSid (sid, expectedUser))
				userFound = true;
			else if (SidInWellKnown (sid, WinBuiltinUsersSid))
				usersFound = true;
			else if (SidInWellKnown (sid, WinWorldSid))
				worldFound = true;
			else if (SidInWellKnown (sid, WinRestrictedCodeSid))
				restrictedFound = true;
			else
				assert (false);
		}
		assert (userFound && usersFound && worldFound && restrictedFound);
	}

	{
		const auto buffer = QueryTokenBuffer (token, TokenDefaultDacl);
		auto * info = reinterpret_cast<const TOKEN_DEFAULT_DACL *> (buffer.data ());
		assert (info->DefaultDacl);
		ACL_SIZE_INFORMATION aclInfo { };
		assert (GetAclInformation (info->DefaultDacl, &aclInfo, sizeof (aclInfo), AclSizeInformation));
		bool userFound = false;
		bool systemFound = false;
		for (DWORD index = 0; index < aclInfo.AceCount; ++index)
		{
			void * raw = nullptr;
			assert (GetAce (info->DefaultDacl, index, &raw));
			auto * ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
			assert (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
			PSID sid = reinterpret_cast<PSID> (&ace->SidStart);
			const bool isUser = EqualSid (sid, expectedUser) != FALSE;
			const bool isSystem = SidInWellKnown (sid, WinLocalSystemSid);
			if (isUser) userFound = true;
			if (isSystem) systemFound = true;
			assert (isUser || isSystem);
		}
		assert (userFound && systemFound);
	}
}

std::wstring MakeTestPipeName (const wchar_t * suffix)
{
	static std::atomic<unsigned> counter { 0 };
	std::wstring name = L"\\\\.\\pipe\\openi2pd-worker-test-";
	name += std::to_wstring (GetCurrentProcessId ());
	name += L"-";
	name += std::to_wstring (GetTickCount64 ());
	name += L"-";
	name += std::to_wstring (counter.fetch_add (1));
	name += L"-";
	name += suffix;
	return name;
}

bool IsWellKnown (const void * sid, WELL_KNOWN_SID_TYPE type)
{
	BYTE buffer[SECURITY_MAX_SID_SIZE] { };
	DWORD size = sizeof (buffer);
	return CreateWellKnownSid (type, nullptr, buffer, &size) && EqualSid (const_cast<void *> (sid), buffer);
}

/*
 * The DACL must stay protected, must not contain a
 * world/authenticated/anonymous ACE and must contain exactly the
 * expected number of allow ACEs, with `expectedSid` present when it is
 * not empty.
 */
void CheckDacl (HANDLE pipe, const std::wstring & expectedSid, DWORD expectedAces)
{
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	PACL dacl = nullptr;
	const DWORD result = GetSecurityInfo (
		pipe, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor);
	assert (result == ERROR_SUCCESS);
	assert (descriptor && dacl);

	SECURITY_DESCRIPTOR_CONTROL control = 0;
	DWORD revision = 0;
	assert (GetSecurityDescriptorControl (descriptor, &control, &revision));
	assert ((control & SE_DACL_PROTECTED) != 0);

	ACL_SIZE_INFORMATION sizeInfo { };
	assert (GetAclInformation (dacl, &sizeInfo, sizeof (sizeInfo), AclSizeInformation));
	assert (sizeInfo.AceCount == expectedAces);
	bool extraFound = false;
	for (DWORD i = 0; i < sizeInfo.AceCount; ++i)
	{
		void * raw = nullptr;
		assert (GetAce (dacl, i, &raw));
		auto * ace = static_cast<ACCESS_ALLOWED_ACE *> (raw);
		assert (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
		assert (!IsWellKnown (&ace->SidStart, WinWorldSid));
		assert (!IsWellKnown (&ace->SidStart, WinAuthenticatedUserSid));
		assert (!IsWellKnown (&ace->SidStart, WinAnonymousSid));
		if (!expectedSid.empty ())
		{
			LPWSTR text = nullptr;
			if (ConvertSidToStringSidW (&ace->SidStart, &text))
			{
				if (expectedSid == text) extraFound = true;
				LocalFree (text);
			}
		}
	}
	if (!expectedSid.empty ()) assert (extraFound);
	LocalFree (descriptor);
}

/*
 * Connect as the trusted test process and run `handshake` on the channel.
 */
std::thread StartTestWorker (const std::wstring & pipeName, std::function<void (WindowsChannel &)> handshake,
	std::unique_ptr<WindowsChannel> & channel)
{
	return std::thread (
		[&pipeName, handshake = std::move (handshake), &channel]
		{
			auto connected = WindowsChannel::ConnectBound (pipeName, GetCurrentProcessId (), CurrentSessionId (), 5000);
			if (!connected) return;
			channel = std::make_unique<WindowsChannel> (std::move (*connected));
			handshake (*channel);
		});
}

void SendHello (WindowsChannel & channel, WindowsWorkerRole role, const std::string & nonce, uint32_t requestId = 1)
{
	auto payload = EncodeWorkerHelloFrame (role, nonce);
	assert (payload.has_value ());
	assert (channel.Send ({ MessageType::WorkerHello, requestId, *payload }, 5000).has_value ());
}

/* Write one raw message-mode record, bypassing the frame encoders. */
void WriteRawRecord (HANDLE pipe, const std::string & record)
{
	DWORD written = 0;
	HANDLE event = CreateEventW (nullptr, TRUE, FALSE, nullptr);
	assert (event != nullptr);
	OVERLAPPED overlapped { };
	overlapped.hEvent = event;
	BOOL result = WriteFile (pipe, record.data (), static_cast<DWORD> (record.size ()), &written, &overlapped);
	if (!result && GetLastError () == ERROR_IO_PENDING)
		result = GetOverlappedResult (pipe, &overlapped, &written, TRUE);
	assert (result);
	assert (written == record.size ());
	CloseHandle (event);
}

void TestPolicyAndRoles ()
{
	static constexpr WindowsWorkerRole kRoles[] = { WindowsWorkerRole::Supervisor, WindowsWorkerRole::Log,
		WindowsWorkerRole::Storage, WindowsWorkerRole::Network, WindowsWorkerRole::Crypto, WindowsWorkerRole::Admin,
		WindowsWorkerRole::ReseedVerifier };

	for (auto role : kRoles)
	{
		const auto policy = GetWindowsWorkerPolicy (role);
		assert (policy.memoryLimit == 64ull * 1024ull * 1024ull);
		assert (policy.useJobObject);
		assert (policy.useRestrictedToken);
		assert (!policy.allowLan);
		assert (policy.persistentWriteRoot.empty ());
		assert (policy.allowNetwork == (role == WindowsWorkerRole::Network));
		assert (policy.allowPersistentWrites == (role == WindowsWorkerRole::Storage || role == WindowsWorkerRole::Log));
		assert (policy.processLimit == (role == WindowsWorkerRole::Supervisor ? 2u : 1u));
		const auto isolation = GetWindowsRoleIsolation (role);
		assert (policy.useAppContainer == isolation.appContainer);
		assert (policy.useLowPrivilegeAppContainer == isolation.lowPrivilegeAppContainer);
		assert (policy.lowIntegrity && isolation.lowIntegrity);

		// Every worker accepts control frames. A handshake and a core
		// reply are never receivable by a worker endpoint. The typed Error
		// refusal is the one reply it must be able to read.
		assert (WindowsAllowsOperation (role, MessageType::WindowsRouterRead) == (role == WindowsWorkerRole::Storage));
		for (auto type :
			{ MessageType::ReseedBegin, MessageType::ReseedChunk, MessageType::ReseedExtract, MessageType::ReseedNext })
			assert (WindowsAllowsOperation (role, type) == (role == WindowsWorkerRole::ReseedVerifier));
		assert (!WindowsAllowsOperation (role, MessageType::ReseedReply));
		assert (!WindowsAllowsOperation (role, MessageType::ConfigureRotatingLog));
		assert (!WindowsAllowsOperation (role, MessageType::LogDelivery));
		assert (WindowsAllowsOperation (role, MessageType::Ping));
		assert (WindowsAllowsOperation (role, MessageType::Shutdown));
		assert (WindowsAllowsOperation (role, MessageType::Error));
		assert (!WindowsAllowsOperation (role, MessageType::WorkerHello));
		assert (!WindowsAllowsOperation (role, MessageType::Pong));
	}

	// A Windows storage worker owns only fixed-file operations.
	assert (WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::WindowsRouterWrite));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::RouterStorageRequest));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::TorrentStorageRequest));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::DataStorageRequest));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::WindowsRouterWrite));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::LogRecord));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::DataStorageReply));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::RouterStorageReply));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::ConfigureLog));

	// The log worker never receives the descriptor variant.
	assert (WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::LogRecord));
	assert (WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::ConfigureWindowsLog));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::ConfigureLog));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Storage, MessageType::ConfigureWindowsLog));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::ConfigureLogFd));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Log, MessageType::TorrentStorageRequest));

	// The supervisor configures the log worker but owns no storage
	// operation.
	assert (WindowsAllowsOperation (WindowsWorkerRole::Supervisor, MessageType::ConfigureLog));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Supervisor, MessageType::ConfigureLogFd));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Supervisor, MessageType::DataStorageRequest));

	// A role without a Windows data plane is control-only.
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Network, MessageType::LogRecord));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Crypto, MessageType::ConfigureDataStorage));
	assert (!WindowsAllowsOperation (WindowsWorkerRole::Admin, MessageType::DataStorageRequest));

	const auto support = ProbeWindowsIsolation ();
	assert (support.messageModePipes);
	assert (support.restrictedTokens);
	assert (support.jobObjects);

	// AppContainer roles never degrade to a restricted token, and a policy
	// that disables the restricted token is refused.
	assert (!CreateRestrictedWorkerToken (GetWindowsWorkerPolicy (WindowsWorkerRole::Storage)).has_value ());
	auto unrestricted = GetWindowsWorkerPolicy (WindowsWorkerRole::Supervisor);
	unrestricted.useRestrictedToken = false;
	assert (!CreateRestrictedWorkerToken (unrestricted).has_value ());
	auto token = CreateRestrictedWorkerToken (GetWindowsWorkerPolicy (WindowsWorkerRole::Supervisor));
	assert (token.has_value ());
	assert (token->IsValid ());
	CheckRestrictedTokenHardening (token->Native ());
	assert (ValidateWindowsWorkerTokenForRole (token->Native (), WindowsWorkerRole::Supervisor).has_value ());
	// A restricted token cannot satisfy an AppContainer role and a normal
	// process token is not admitted as a restricted worker token.
	assert (!ValidateWindowsWorkerTokenForRole (token->Native (), WindowsWorkerRole::Storage).has_value ());
	assert (!ValidateWindowsWorkerTokenForRole (token->Native (), WindowsWorkerRole::Network).has_value ());
	assert (!ValidateWindowsWorkerTokenForRole (nullptr, WindowsWorkerRole::Supervisor).has_value ());
	assert (!ValidateCurrentWindowsWorkerToken (WindowsWorkerRole::Supervisor).has_value ());
	auto job = CreateWorkerJobObject (GetWindowsWorkerPolicy (WindowsWorkerRole::Storage));
	assert (job.has_value ());
	assert (job->IsValid ());
}

void TestNonceCodec ()
{
	const std::string nonce = TestNonce ();
	const std::wstring hex = EncodeWindowsWorkerNonce (nonce);
	assert (hex.size () == WINDOWS_WORKER_NONCE_SIZE * 2);
	const std::string text = NarrowHex (hex);
	auto decoded = DecodeWindowsWorkerNonce (text);
	assert (decoded.has_value ());
	assert (*decoded == nonce);

	auto generated = GenerateWindowsWorkerNonce ();
	assert (generated.has_value ());
	assert (generated->size () == WINDOWS_WORKER_NONCE_SIZE * 2);
	const std::string generatedText = NarrowHex (*generated);
	auto generatedBytes = DecodeWindowsWorkerNonce (generatedText);
	assert (generatedBytes.has_value ());
	assert (generatedBytes->size () == WINDOWS_WORKER_NONCE_SIZE);

	assert (!DecodeWindowsWorkerNonce ("").has_value ());
	assert (!DecodeWindowsWorkerNonce (std::string (32, 'a')).has_value ());
	assert (!DecodeWindowsWorkerNonce (std::string (WINDOWS_WORKER_NONCE_SIZE * 2, '0')).has_value ());
	assert (!DecodeWindowsWorkerNonce (std::string (WINDOWS_WORKER_NONCE_SIZE * 2, 'z')).has_value ());
	// A nonce-shaped value with a trailing byte is refused, not truncated.
	assert (!DecodeWindowsWorkerNonce (text + "a").has_value ());
	assert (EncodeWindowsWorkerNonce (std::string (8, 'a')).empty ());
}

void TestWorkerHelloCodec ()
{
	const std::string nonce = TestNonce ();
	auto payload = EncodeWorkerHelloFrame (WindowsWorkerRole::Storage, nonce);
	assert (payload.has_value ());
	assert (payload->size () == 1 + 1 + WINDOWS_WORKER_NONCE_SIZE);
	assert (payload->size () <= MaxPayloadFor (MessageType::WorkerHello));

	Message hello { MessageType::WorkerHello, 5, *payload };
	auto decoded = DecodeWorkerHelloFrame (hello);
	assert (decoded.has_value ());
	assert (decoded->first == WindowsWorkerRole::Storage);
	assert (decoded->second == nonce);

	// A frame of the wrong type is not a handshake.
	assert (!DecodeWorkerHelloFrame ({ MessageType::Ping, 5, *payload }).has_value ());
	// An unknown role is refused by the encoder and the decoder.
	assert (!EncodeWorkerHelloFrame (static_cast<WindowsWorkerRole> (9), nonce).has_value ());
	{
		PayloadWriter writer;
		writer.WriteU8 (9);
		writer.WriteU8 (WINDOWS_WORKER_NONCE_SIZE);
		writer.WriteRaw (nonce);
		assert (!DecodeWorkerHelloFrame ({ MessageType::WorkerHello, 6, writer.Data () }).has_value ());
	}
	// Wrong nonce length, truncated nonce, trailing data and an all-zero
	// nonce.
	{
		PayloadWriter writer;
		writer.WriteU8 (static_cast<uint8_t> (WindowsWorkerRole::Storage));
		writer.WriteU8 (16);
		writer.WriteRaw (std::string (16, 'a'));
		assert (!DecodeWorkerHelloFrame ({ MessageType::WorkerHello, 6, writer.Data () }).has_value ());
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (static_cast<uint8_t> (WindowsWorkerRole::Storage));
		writer.WriteU8 (WINDOWS_WORKER_NONCE_SIZE);
		writer.WriteRaw (nonce.substr (0, 16));
		assert (!DecodeWorkerHelloFrame ({ MessageType::WorkerHello, 6, writer.Data () }).has_value ());
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (static_cast<uint8_t> (WindowsWorkerRole::Storage));
		writer.WriteU8 (WINDOWS_WORKER_NONCE_SIZE);
		writer.WriteRaw (nonce);
		writer.WriteU8 (0);
		assert (!DecodeWorkerHelloFrame ({ MessageType::WorkerHello, 6, writer.Data () }).has_value ());
	}
	{
		PayloadWriter writer;
		writer.WriteU8 (static_cast<uint8_t> (WindowsWorkerRole::Storage));
		writer.WriteU8 (WINDOWS_WORKER_NONCE_SIZE);
		writer.WriteRaw (std::string (WINDOWS_WORKER_NONCE_SIZE, '\0'));
		assert (!DecodeWorkerHelloFrame ({ MessageType::WorkerHello, 6, writer.Data () }).has_value ());
	}
	// The whole frame is bounded by the registry, not by the 64 KiB
	// maximum.
	assert (Encode (Message {
						MessageType::WorkerHello, 1, std::string (MaxPayloadFor (MessageType::WorkerHello) + 1, 'x') })
				.error ()
				.code
		== ErrorCode::TooLarge);
}

void TestPrivatePipeNameAndSquatting ()
{
	auto name = MakePrivatePipeName ("C:\\ProgramData\\openi2pd");
	assert (name.has_value ());
	assert (name->rfind (L"\\\\.\\pipe\\openi2pd-worker-", 0) == 0);
	auto remote = WindowsServer::Create (L"\\\\remote\\pipe\\openi2pd");
	assert (!remote.has_value ());
	auto randomOne = MakeRandomPipeName ();
	auto randomTwo = MakeRandomPipeName ();
	assert (randomOne.has_value () && randomTwo.has_value ());
	assert (*randomOne != *randomTwo);
	assert (randomOne->rfind (L"\\\\.\\pipe\\openi2pd-worker-", 0) == 0);

	// A name that is already listening must not be joined: the worker
	// would
	// otherwise connect to a squatted listener instead of its supervisor.
	const std::wstring squatted = MakeTestPipeName (L"squatted");
	HANDLE squatter = CreateNamedPipeW (squatted.c_str (), PIPE_ACCESS_DUPLEX,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, nullptr);
	assert (squatter != INVALID_HANDLE_VALUE);
	auto server = WindowsServer::Create (squatted);
	assert (!server.has_value ());
	CloseHandle (squatter);
}

void TestPipeSddlAndMandatoryLabel ()
{
	const std::wstring userSid = CurrentUserSidText ();
	const auto plain = BuildWindowsPipeSddl (userSid, std::wstring { }, false);
	assert (plain.has_value ());
	assert (plain->find (L"D:P(A;;GA;;;" + userSid + L")(A;;GA;;;SY)") != std::wstring::npos);
	assert (plain->find (L"(ML;;NW;;;LW)") == std::wstring::npos);

	const auto low = BuildWindowsPipeSddl (userSid, std::wstring { }, true);
	assert (low.has_value ());
	assert (low->find (L"S:(ML;;NW;;;LW)") != std::wstring::npos);

	const std::wstring appSid
		= L"S-1-15-2-1234567890-123456789-1234567890-1234567890-1234567890-1234567890-1234567890";
	const auto container = BuildWindowsPipeSddl (userSid, appSid, false);
	assert (container.has_value ());
	assert (container->find (appSid) != std::wstring::npos);
	assert (container->find (L"S:(ML;;NW;;;LW)") != std::wstring::npos);

	// Broad groups, application-package groups and malformed values never
	// reach the SDDL parser as an extra ACE.
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-1-0", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-5-11", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-5-7", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-15-2-1", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-15-2-2", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, L"S-1-5-21-1111111111-2222222222-3333333333-1001", true).has_value ());
	assert (!BuildWindowsPipeSddl (userSid, appSid + L")(A;;GA;;;WD", true).has_value ());
	assert (!BuildWindowsPipeSddl (L"S-1-1-0", std::wstring { }, false).has_value ());
	assert (!BuildWindowsPipeSddl (L"S-1-5-32-544", std::wstring { }, false).has_value ());
	assert (!BuildWindowsPipeSddl (L"S-1-5-32-545", std::wstring { }, false).has_value ());
	assert (!BuildWindowsPipeSddl (L"S-1-5-4", std::wstring { }, false).has_value ());
	assert (!BuildWindowsPipeSddl (L"S-1-01-0", std::wstring { }, false).has_value ());
	assert (!BuildWindowsPipeSddl (L"", std::wstring { }, false).has_value ());
}

void TestDaclWithExtraSid ()
{
	const std::wstring extraSid
		= L"S-1-15-2-1234567890-123456789-1234567890-1234567890-1234567890-1234567890-1234567890";
	const std::wstring name = MakeTestPipeName (L"dacl");
	auto server = WindowsServer::Create (name, extraSid);
	assert (server.has_value ());
	CheckDacl (server->Native (), extraSid, 3);

	// The default DACL stays at the service user and SYSTEM.
	const std::wstring plainName = MakeTestPipeName (L"dacl-plain");
	auto plain = WindowsServer::Create (plainName);
	assert (plain.has_value ());
	CheckDacl (plain->Native (), std::wstring { }, 2);

	// An SDDL injection must never reach ConvertStringSecurityDescriptor
	// and a value that is not a SID string is refused outright.
	auto injected = WindowsServer::Create (MakeTestPipeName (L"dacl-inject"), L"S-1-5-21-1)(A;;GA;;;WD");
	assert (!injected.has_value ());
	auto notSid = WindowsServer::Create (MakeTestPipeName (L"dacl-notsid"), L"WD");
	assert (!notSid.has_value ());
	auto withSemicolon = WindowsServer::Create (MakeTestPipeName (L"dacl-semicolon"), L"S-1-5-21-1;A");
	assert (!withSemicolon.has_value ());
	auto broadPackage = WindowsServer::Create (MakeTestPipeName (L"dacl-app-packages"), L"S-1-15-2-1");
	assert (!broadPackage.has_value ());
	auto broadEveryone = WindowsServer::Create (MakeTestPipeName (L"dacl-everyone"), L"S-1-1-0");
	assert (!broadEveryone.has_value ());
}

void TestBindRequiresExplicitIdentity ()
{
	const std::wstring name = MakeTestPipeName (L"bind-identity");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::wstring nonce = TestNonceHexA ();
	// A zero PID is a programming error, never "any peer".
	assert (
		!server->AcceptBoundTestPeer (100, 0, CurrentSessionId (), WindowsWorkerRole::Storage, nonce, nullptr).has_value ());
	// Production strict accept requires an expected AppContainer for a
	// container role and cannot skip the low-integrity spawn boundary.
	auto strictContainer = server->AcceptBound (
		100, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonce, nullptr);
	assert (!strictContainer.has_value ());
	assert (strictContainer.error ().find ("expected container") != std::string::npos);
	// Session zero is the valid service session: it passes identity
	// validation and reaches the listener wait instead of being rejected
	// as an omitted value. A zero-ms budget returns the timeout error.
	auto zeroSession = server->AcceptBoundTestPeer (0, GetCurrentProcessId (), 0, WindowsWorkerRole::Storage, nonce, nullptr);
	assert (!zeroSession.has_value ());
	assert (zeroSession.error ().find ("requires the spawn PID") == std::string::npos);
	assert (zeroSession.error ().find ("accept timeout") != std::string::npos);
	// A malformed nonce is refused before the listener is touched.
	assert (!server
			->AcceptBoundTestPeer (
				100, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, L"abcd", nullptr)
			.has_value ());
	assert (!server
			->AcceptBoundTestPeer (100, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage,
				std::wstring (WINDOWS_WORKER_NONCE_SIZE * 2, '0'), nullptr)
			.has_value ());
}

void TestSessionZeroArgumentParsing ()
{
	// Session zero is accepted exactly as a numeric value; omitted,
	// empty, malformed and overflowing values are refused. The parent
	// PID remains strictly nonzero.
	auto zero = ParseWindowsWorkerSessionArgument ("0");
	assert (zero.has_value () && *zero == 0);
	auto service = ParseWindowsWorkerSessionArgument ("3");
	assert (service.has_value () && *service == 3);
	assert (!ParseWindowsWorkerSessionArgument ("").has_value ());
	assert (!ParseWindowsWorkerSessionArgument ("abc").has_value ());
	assert (!ParseWindowsWorkerSessionArgument ("-1").has_value ());
	assert (!ParseWindowsWorkerSessionArgument ("4294967296").has_value ());
	auto process = ParseWindowsWorkerProcessIdArgument ("42");
	assert (process.has_value () && *process == 42);
	assert (!ParseWindowsWorkerProcessIdArgument ("0").has_value ());
	assert (!ParseWindowsWorkerProcessIdArgument ("").has_value ());
	assert (!ParseWindowsWorkerProcessIdArgument ("+42").has_value ());
}

void TestAcceptBoundHappyPath ()
{
	const std::wstring name = MakeTestPipeName (L"bound");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();

	std::unique_ptr<WindowsChannel> client;
	std::thread worker (StartTestWorker (
		name,
		[&nonce] (WindowsChannel & channel)
		{
			// Keep the connection without a queued message long enough to
			// prove the server reads the bounded first frame before
			// ImpersonateNamedPipeClient; impersonation before a read fails
			// with ERROR_CANNOT_IMPERSONATE.
			Sleep (500);
			SendHello (channel, WindowsWorkerRole::Storage, nonce, 7);
		},
		client));
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);
	assert (accepted->IsOpen ());
	assert (accepted->RoleSet ());
	assert (accepted->Role () == WindowsWorkerRole::Storage);
	// The test connector sent the worker hello, so bind it to the worker
	// side
	// of the same request/reply direction enforced by production workers.
	client->SetRole (WindowsWorkerRole::Storage);

	// The handshake was consumed: the core sends the first request and the
	// worker returns its reply through the authenticated channel.
	assert (accepted->Send ({ MessageType::Ping, 11, { } }).has_value ());
	auto ping = client->Receive (2000);
	assert (ping.has_value ());
	assert (ping->has_value ());
	assert ((*ping)->type == MessageType::Ping);
	assert ((*ping)->requestId == 11);
	assert (client->Send ({ MessageType::Pong, 11, { } }).has_value ());
	auto pong = accepted->Receive (2000);
	assert (pong.has_value () && pong->has_value ());
	assert ((*pong)->type == MessageType::Pong);

	accepted->Close ();
	client->Close ();
}

void TestHelloRejectionsAndRearm ()
{
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();
	const std::wstring otherNonce = OtherNonceHex ();
	// Create exposes one pipe instance. Queue the small hello in its inbound
	// buffer before AcceptBound so the candidate cannot lose a scheduling
	// race to the real worker or miss the identity rejection deadline.
	auto connectCandidate = [] (const std::wstring & name)
	{
		auto candidate = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
		assert (candidate.has_value ());
		return std::move (*candidate);
	};
	auto checkRearm = [&] (const std::wstring & name, auto sendInvalidHello)
	{
		auto server = WindowsServer::Create (name);
		assert (server.has_value ());
		auto impostor = connectCandidate (name);
		sendInvalidHello (impostor);

		std::unique_ptr<WindowsChannel> client;
		std::thread good (StartTestWorker (
			name, [&nonce] (WindowsChannel & channel) { SendHello (channel, WindowsWorkerRole::Storage, nonce); },
			client));
		auto accepted = server->AcceptBoundTestPeer (
			5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
		good.join ();
		assert (accepted.has_value ());
		assert (client);
		impostor.Close ();
		accepted->Close ();
		client->Close ();
	};

	checkRearm (MakeTestPipeName (L"bad-nonce"),
		[&otherNonce] (WindowsChannel & channel)
		{
			auto bytes = DecodeWindowsWorkerNonce (NarrowHex (otherNonce));
			assert (bytes.has_value ());
			SendHello (channel, WindowsWorkerRole::Storage, *bytes);
		});
	checkRearm (MakeTestPipeName (L"short-hello"),
		[] (WindowsChannel & channel)
		{
			PayloadWriter writer;
			writer.WriteU8 (static_cast<uint8_t> (WindowsWorkerRole::Storage));
			writer.WriteU8 (16);
			writer.WriteRaw (std::string (16, 'a'));
			assert (channel.Send ({ MessageType::WorkerHello, 1, writer.Data () }, 5000).has_value ());
		});
	checkRearm (MakeTestPipeName (L"wrong-role"),
		[&nonce] (WindowsChannel & channel) { SendHello (channel, WindowsWorkerRole::Network, nonce); });

	// A wrong expected PID is rejected without accepting the connection.
	{
		const std::wstring name = MakeTestPipeName (L"wrong-pid");
		auto server = WindowsServer::Create (name);
		assert (server.has_value ());
		auto client = connectCandidate (name);
		SendHello (client, WindowsWorkerRole::Storage, nonce);
		auto accepted = server->AcceptBoundTestPeer (
			500, GetCurrentProcessId () + 1, CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
		assert (!accepted.has_value ());
		assert (accepted.error ().find ("last rejection") != std::string::npos);
		assert (accepted.error ().find ("PID") != std::string::npos);
	}
	// A wrong expected session is rejected on the same grounds.
	{
		const std::wstring name = MakeTestPipeName (L"wrong-session");
		auto server = WindowsServer::Create (name);
		assert (server.has_value ());
		auto client = connectCandidate (name);
		SendHello (client, WindowsWorkerRole::Storage, nonce);
		auto accepted = server->AcceptBoundTestPeer (
			500, GetCurrentProcessId (), CurrentSessionId () + 1, WindowsWorkerRole::Storage, nonceHex, nullptr);
		assert (!accepted.has_value ());
		assert (accepted.error ().find ("last rejection") != std::string::npos);
		assert (accepted.error ().find ("session") != std::string::npos);
	}
}

void TestMalformedHelloRearmsListener ()
{
	const std::wstring name = MakeTestPipeName (L"malformed-hello-rearm");
	const std::string nonce = TestNonce ();
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	std::unique_ptr<WindowsChannel> client;
	std::thread worker (
		[&] ()
		{
			auto malformed = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			assert (malformed.has_value ());
			auto hello = EncodeWorkerHelloFrame (WindowsWorkerRole::Storage, nonce);
			assert (hello.has_value ());
			auto frame = Encode ({ MessageType::WorkerHello, 0, *hello });
			assert (frame.has_value ());
			// Invalid magic takes Receive's terminal-close path, unlike a
			// well-framed hello rejected later for its role or nonce.
			(*frame)[0] ^= 1;
			WriteRawRecord (malformed->Native (), *frame);
			// Keep the first peer alive through the server's rejection.
			// Early disconnect could bypass the invalid magic check.
			auto connected = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			assert (connected.has_value ());
			malformed->Close ();
			SendHello (*connected, WindowsWorkerRole::Storage, nonce);
			client = std::make_unique<WindowsChannel> (std::move (*connected));
		});
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, TestNonceHexA (), nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);
	client->SetRole (WindowsWorkerRole::Storage);
	assert (accepted->Send ({ MessageType::Ping, 63, { } }, 2000).has_value ());
	auto ping = client->Receive (2000);
	assert (ping.has_value () && ping->has_value ());
	assert ((*ping)->type == MessageType::Ping);
	assert ((*ping)->requestId == 63);
	assert (client->Send ({ MessageType::Pong, 63, { } }, 2000).has_value ());
	auto pong = accepted->Receive (2000);
	assert (pong.has_value () && pong->has_value ());
	assert ((*pong)->type == MessageType::Pong);
	assert ((*pong)->requestId == 63);
	accepted->Close ();
	client->Close ();
}

void TestDuplicateHelloIsRefused ()
{
	const std::wstring name = MakeTestPipeName (L"duplicate-hello");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();

	std::unique_ptr<WindowsChannel> client;
	std::thread worker (StartTestWorker (
		name,
		[&nonce] (WindowsChannel & channel)
		{
			SendHello (channel, WindowsWorkerRole::Storage, nonce, 1);
			// A second handshake must never be mistaken for a request.
			SendHello (channel, WindowsWorkerRole::Storage, nonce, 2);
		},
		client));
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);

	// The duplicate is not dispatchable: it is answered with one typed
	// refusal
	// and the channel stays open.
	auto duplicate = accepted->Receive (2000);
	assert (duplicate.has_value ());
	assert (!duplicate->has_value ());
	auto refusal = client->Receive (2000);
	assert (refusal.has_value () && refusal->has_value ());
	assert ((*refusal)->type == MessageType::Error);
	auto decoded = DecodeError ((*refusal)->payload);
	assert (decoded.has_value ());
	assert (std::get<0> (*decoded) == MessageType::WorkerHello);
	assert (std::get<1> (*decoded) == ErrorCode::NotAuthorized);

	// The connection stays usable for a legal worker frame. A bound worker
	// sends replies only, so Pong is that frame; a repeated handshake is
	// refused by the sender-side gate before it can reach the wire.
	auto secondHello = EncodeWorkerHelloFrame (WindowsWorkerRole::Storage, nonce);
	assert (secondHello.has_value ());
	client->SetRole (WindowsWorkerRole::Storage);
	assert (!client->Send ({ MessageType::WorkerHello, 22, *secondHello }, 5000).has_value ());
	assert (client->Send ({ MessageType::Pong, 21, { } }).has_value ());
	auto pong = accepted->Receive (2000);
	assert (pong.has_value () && pong->has_value ());
	assert ((*pong)->type == MessageType::Pong);
	assert ((*pong)->requestId == 21);

	accepted->Close ();
	client->Close ();
}

void TestAuthorizationAndDescriptorRefusal ()
{
	const std::wstring name = MakeTestPipeName (L"authorization");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();

	std::unique_ptr<WindowsChannel> client;
	std::thread worker (StartTestWorker (
		name, [&nonce] (WindowsChannel & channel) { SendHello (channel, WindowsWorkerRole::Storage, nonce); }, client));
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);

	// A log record is not a storage operation.
	const std::string logRecord = EncodeLogRecord (1, 2, "secret-free");
	assert (client->Send ({ MessageType::LogRecord, 31, logRecord }).has_value ());
	auto refused = accepted->Receive (2000);
	assert (refused.has_value () && !refused->has_value ());
	auto refusal = client->Receive (2000);
	assert (refusal.has_value () && refusal->has_value ());
	assert ((*refusal)->requestId == 31);
	auto decoded = DecodeError ((*refusal)->payload);
	assert (decoded.has_value ());
	assert (std::get<0> (*decoded) == MessageType::LogRecord);
	assert (std::get<1> (*decoded) == ErrorCode::NotAuthorized);

	// A data-storage reply is a valid worker-to-core frame.
	assert (client->Send ({ MessageType::DataStorageReply, 32, EncodeDataStorageReply (0, 1, 9) }).has_value ());
	auto reply = accepted->Receive (2000);
	assert (reply.has_value () && reply->has_value ());
	assert ((*reply)->type == MessageType::DataStorageReply);
	assert ((*reply)->requestId == 32);
	auto replyDecoded = DecodeDataStorageReply ((*reply)->payload);
	assert (replyDecoded.has_value ());
	assert (std::get<2> (*replyDecoded) == 9);

	// ConfigureLogFd requires a descriptor channel, which the pipe
	// transport does not have, so it is refused instead of silently
	// dropping the sink.
	auto logConfig = EncodeLogConfig (false, "C:\\openi2pd\\router.log", "openi2pd");
	assert (logConfig.has_value ());
	assert (client->Send ({ MessageType::ConfigureLogFd, 33, *logConfig }).has_value ());
	auto fdRefused = accepted->Receive (2000);
	assert (fdRefused.has_value () && !fdRefused->has_value ());
	auto fdRefusal = client->Receive (2000);
	assert (fdRefusal.has_value () && fdRefusal->has_value ());
	assert ((*fdRefusal)->requestId == 33);
	auto fdDecoded = DecodeError ((*fdRefusal)->payload);
	assert (fdDecoded.has_value ());
	assert (std::get<0> (*fdDecoded) == MessageType::ConfigureLogFd);
	assert (std::get<1> (*fdDecoded) == ErrorCode::NotAuthorized);

	// The core can still receive a valid worker reply after two refusals.
	assert (client->Send ({ MessageType::Pong, 34, { } }).has_value ());
	auto pong = accepted->Receive (2000);
	assert (pong.has_value () && pong->has_value ());
	assert ((*pong)->type == MessageType::Pong);

	// A *bound* worker must receive the core's typed refusal. Error is the
	// one reply exempt from the direction rule; without that exemption the
	// worker would refuse the refusal and the channel would die in a loop.
	// The offending frame bypasses the sender-side gate on purpose, like a
	// peer that writes its own header.
	client->SetRole (WindowsWorkerRole::Storage);
	PayloadWriter raw;
	raw.WriteU32 (PROTOCOL_MAGIC);
	raw.WriteU16 (PROTOCOL_VERSION);
	raw.WriteU16 (static_cast<uint16_t> (MessageType::LogRecord));
	raw.WriteU32 (35);
	const std::string rawRecord = EncodeLogRecord (1, 2, "secret-free");
	raw.WriteU32 (static_cast<uint32_t> (rawRecord.size ()));
	raw.WriteRaw (rawRecord);
	WriteRawRecord (client->Native (), raw.Data ());
	auto boundRefused = accepted->Receive (2000);
	assert (boundRefused.has_value () && !boundRefused->has_value ());
	auto boundRefusal = client->Receive (2000);
	assert (boundRefusal.has_value () && boundRefusal->has_value ());
	assert ((*boundRefusal)->type == MessageType::Error);
	assert ((*boundRefusal)->requestId == 35);
	auto boundDecoded = DecodeError ((*boundRefusal)->payload);
	assert (boundDecoded.has_value ());
	assert (std::get<0> (*boundDecoded) == MessageType::LogRecord);
	assert (std::get<1> (*boundDecoded) == ErrorCode::NotAuthorized);

	// Receiving the refusal must not kill the worker side either: the
	// worker answers the next request on the same channel. A refusal that
	// closed the channel would turn one bad frame into a dead worker.
	assert (accepted->Send ({ MessageType::Ping, 36, { } }).has_value ());
	auto stillPing = client->Receive (2000);
	assert (stillPing.has_value () && stillPing->has_value ());
	assert ((*stillPing)->type == MessageType::Ping);
	assert ((*stillPing)->requestId == 36);
	assert (client->Send ({ MessageType::Pong, 36, { } }).has_value ());
	auto stillPong = accepted->Receive (2000);
	assert (stillPong.has_value () && stillPong->has_value ());
	assert ((*stillPong)->type == MessageType::Pong);

	accepted->Close ();
	client->Close ();
}

void TestFrameBounds ()
{
	const std::wstring name = MakeTestPipeName (L"frame-bounds");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();

	std::unique_ptr<WindowsChannel> client;
	std::thread worker (StartTestWorker (
		name, [&nonce] (WindowsChannel & channel) { SendHello (channel, WindowsWorkerRole::Storage, nonce); }, client));
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);

	// One frame exactly at the per-type ceiling is delivered intact.
	const size_t ceiling = MaxPayloadFor (MessageType::RouterStorageRequest);
	Message maximum { MessageType::RouterStorageRequest, 41, std::string (ceiling, 'z') };
	assert (accepted->Send (maximum).has_value ());
	auto delivered = client->Receive (2000);
	assert (delivered.has_value () && delivered->has_value ());
	assert ((*delivered)->payload.size () == ceiling);

	// One byte above the per-type ceiling is a size fault: it is answered
	// with one typed Error and the channel survives.
	PayloadWriter oversized;
	oversized.WriteU32 (PROTOCOL_MAGIC);
	oversized.WriteU16 (PROTOCOL_VERSION);
	oversized.WriteU16 (static_cast<uint16_t> (MessageType::RouterStorageRequest));
	oversized.WriteU32 (42);
	oversized.WriteU32 (static_cast<uint32_t> (ceiling + 1));
	oversized.WriteRaw (std::string (ceiling + 1, 'y'));
	const std::string oversizedFrame = oversized.Data ();
	assert (oversizedFrame.size () < MAX_MESSAGE_SIZE);
	WriteRawRecord (client->Native (), oversizedFrame);

	auto tooLarge = accepted->Receive (2000);
	assert (tooLarge.has_value () && !tooLarge->has_value ());
	auto sizeRefusal = client->Receive (2000);
	assert (sizeRefusal.has_value () && sizeRefusal->has_value ());
	assert ((*sizeRefusal)->requestId == 42);
	auto sizeDecoded = DecodeError ((*sizeRefusal)->payload);
	assert (sizeDecoded.has_value ());
	assert (std::get<1> (*sizeDecoded) == ErrorCode::TooLarge);

	// One record larger than any legal frame is terminal. The handle is
	// snapshotted before the writer thread starts: the channel object must
	// not be read from two threads even when only the handle value is used.
	const HANDLE clientPipe = client->Native ();
	std::vector<char> beyond (HEADER_SIZE + MAX_MESSAGE_SIZE + 64, 'x');
	std::thread writer (
		[&beyond, clientPipe]
		{
			HANDLE writerEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
			assert (writerEvent != nullptr);
			OVERLAPPED overlapped { };
			overlapped.hEvent = writerEvent;
			DWORD count = 0;
			BOOL result
				= WriteFile (clientPipe, beyond.data (), static_cast<DWORD> (beyond.size ()), &count, &overlapped);
			if (!result && GetLastError () == ERROR_IO_PENDING)
				GetOverlappedResult (clientPipe, &overlapped, &count, TRUE);
			CloseHandle (writerEvent);
		});
	auto terminal = accepted->Receive (2000);
	assert (!terminal.has_value ());
	assert (!accepted->IsOpen ());
	writer.join ();
	client->Close ();
}

void TestMaximumFrameBoundary ()
{
	const std::wstring name = MakeTestPipeName (L"frame-max");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	const std::string nonce = TestNonce ();
	const std::wstring nonceHex = TestNonceHexA ();
	std::unique_ptr<WindowsChannel> client;
	std::thread worker (StartTestWorker (
		name, [&nonce] (WindowsChannel & channel) { SendHello (channel, WindowsWorkerRole::Storage, nonce); }, client));
	auto accepted = server->AcceptBoundTestPeer (
		5000, GetCurrentProcessId (), CurrentSessionId (), WindowsWorkerRole::Storage, nonceHex, nullptr);
	worker.join ();
	assert (accepted.has_value ());
	assert (client);

	// A record one byte above MAX_MESSAGE_SIZE must exceed the receive
	// buffer itself and terminate the channel; it cannot be decoded as an
	// attributable oversized frame and answered with a typed refusal.
	PayloadWriter oversized;
	oversized.WriteU32 (PROTOCOL_MAGIC);
	oversized.WriteU16 (PROTOCOL_VERSION);
	oversized.WriteU16 (static_cast<uint16_t> (MessageType::RouterStorageRequest));
	oversized.WriteU32 (60);
	oversized.WriteU32 (static_cast<uint32_t> (MAX_MESSAGE_SIZE + 1 - HEADER_SIZE));
	oversized.WriteRaw (std::string (MAX_MESSAGE_SIZE + 1 - HEADER_SIZE, 'x'));
	const std::string record = oversized.Data ();
	assert (record.size () == MAX_MESSAGE_SIZE + 1);
	const HANDLE clientPipe = client->Native ();
	std::thread writer (
		[&record, clientPipe]
		{
			HANDLE writerEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
			assert (writerEvent != nullptr);
			OVERLAPPED overlapped { };
			overlapped.hEvent = writerEvent;
			DWORD count = 0;
			BOOL result
				= WriteFile (clientPipe, record.data (), static_cast<DWORD> (record.size ()), &count, &overlapped);
			if (!result && GetLastError () == ERROR_IO_PENDING)
				GetOverlappedResult (clientPipe, &overlapped, &count, TRUE);
			CloseHandle (writerEvent);
		});
	auto terminal = accepted->Receive (3000);
	assert (!terminal.has_value ());
	assert (!accepted->IsOpen ());
	writer.join ();
	client->Close ();
}

// Exercise the actual verifier service over a local pipe. The
// malformed DER yields a parser refusal. Require an explicit close
// before allowing another epoch and reject a mismatched close.
void TestVerifierBatchClosure ()
{
	const auto name = MakeTestPipeName (L"su3-batch");
	auto server = WindowsServer::Create (name);
	assert (server);
	int status = -1;
	std::thread worker (
		[&]
		{
			auto pipe = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			assert (pipe);
			pipe->SetRole (WindowsWorkerRole::Crypto);
			assert (RunWindowsReseedVerifier (*pipe) == 1);
			pipe->SetRole (WindowsWorkerRole::ReseedVerifier);
			status = RunWindowsReseedVerifier (*pipe);
		});
	auto pipe = server->Accept (5000);
	assert (pipe);
	pipe->SetRole (WindowsWorkerRole::ReseedVerifier);
	pipe->SetCoreRole ();
	assert (RunWindowsReseedVerifier (*pipe) == 1);
	assert (pipe->Send ({ MessageType::Ping, 1, { } }));
	auto pong = pipe->Receive (10000);
	assert (pong && *pong && (**pong).type == MessageType::Pong);
	uint32_t request = 1;
	for (uint32_t epoch : { 1U, 2U })
	{
		auto exchange = [&] (MessageType operation, PayloadWriter & fields, bool count)
		{
			assert (pipe->Send ({ operation, ++request, fields.Data () }));
			auto reply = pipe->Receive (5000);
			assert (reply && *reply && (**reply).type == MessageType::ReseedReply);
			assert ((**reply).requestId == request);
			PayloadWriter expected;
			expected.WriteU32 (epoch);
			expected.WriteU16 (static_cast<uint16_t> (operation));
			if (count) expected.WriteU32 (UINT32_MAX);
			assert ((**reply).payload == expected.Data ());
		};
		PayloadWriter begin;
		begin.WriteU32 (epoch);
		begin.WriteU32 (1);
		begin.WriteU8 (0);
		begin.WriteString ("fixture");
		begin.WriteRaw ("x");
		exchange (MessageType::ReseedBegin, begin, false);
		PayloadWriter chunk;
		chunk.WriteU32 (epoch);
		chunk.WriteU32 (0);
		chunk.WriteRaw ("x");
		exchange (MessageType::ReseedChunk, chunk, false);
		PayloadWriter extract;
		extract.WriteU32 (epoch);
		exchange (MessageType::ReseedExtract, extract, true);
		PayloadWriter terminal;
		terminal.WriteU32 (epoch);
		terminal.WriteU32 (epoch == 1 ? UINT32_MAX : 0U);
		if (epoch == 1)
			exchange (MessageType::ReseedNext, terminal, true);
		else
		{
			assert (pipe->Send ({ MessageType::ReseedNext, ++request, terminal.Data () }));
			assert (!pipe->Receive (5000));
		}
	}
	worker.join ();
	assert (status == 1);
}

void TestLegacyAcceptRoundTripAndTimeout ()
{
	const std::wstring name = MakeTestPipeName (L"legacy");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	std::unique_ptr<WindowsChannel> client;
	std::thread connector (
		[&name, &client]
		{
			auto connected = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			if (connected) client = std::make_unique<WindowsChannel> (std::move (*connected));
		});
	auto accepted = server->Accept (5000);
	connector.join ();
	assert (accepted.has_value ());
	assert (client);

	// A quiet pipe is a timeout, not a failure, and the same channel is
	// reused for the next record.
	auto idle = accepted->Receive (25);
	assert (idle.has_value ());
	assert (!idle->has_value ());
	assert (accepted->IsOpen ());

	// Expired inherited deadlines retain nonblocking receive semantics.
	// Cancellation must reap the read and leave the channel reusable.
	auto expired = accepted->ReceiveUntil (std::chrono::steady_clock::now () - std::chrono::milliseconds (1));
	assert (expired.has_value () && !expired->has_value ());
	assert (accepted->IsOpen ());
	assert (
		client->SendUntil ({ MessageType::Ping, 50, { } }, std::chrono::steady_clock::now () + std::chrono::seconds (2))
			.has_value ());
	auto absolute = accepted->ReceiveUntil ((WindowsDeadline::max)());
	assert (absolute.has_value () && absolute->has_value ());
	assert ((*absolute)->type == MessageType::Ping);
	assert ((*absolute)->requestId == 50);

	assert (client->Send ({ MessageType::Ping, 51, { } }).has_value ());
	auto received = accepted->Receive (2000);
	assert (received.has_value () && received->has_value ());
	assert ((*received)->type == MessageType::Ping);
	assert ((*received)->requestId == 51);

	const auto peer = accepted->Peer ();
	assert (peer.has_value ());
	assert (peer->processId == GetCurrentProcessId ());
	assert (peer->sessionId == CurrentSessionId ());
	assert (!peer->userSid.empty ());
	assert (!peer->appContainer);

	// A frame with an unattributable header (bad magic) is terminal: it
	// cannot even be answered, because a corrupt header must not choose a
	// request id.
	PayloadWriter bogus;
	bogus.WriteU32 (0xdeadbeef);
	bogus.WriteU16 (PROTOCOL_VERSION);
	bogus.WriteU16 (static_cast<uint16_t> (MessageType::Ping));
	bogus.WriteU32 (52);
	bogus.WriteU32 (0);
	WriteRawRecord (client->Native (), bogus.Data ());
	auto malformed = accepted->Receive (2000);
	assert (!malformed.has_value ());
	assert (!accepted->IsOpen ());

	accepted->Close ();
	client->Close ();
}

void TestCompletedRecordDuringCancel ()
{
	const std::wstring name = MakeTestPipeName (L"cancel");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	std::unique_ptr<WindowsChannel> client;
	std::thread connector (
		[&name, &client]
		{
			auto connected = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			if (connected) client = std::make_unique<WindowsChannel> (std::move (*connected));
		});
	auto accepted = server->Accept (5000);
	connector.join ();
	assert (accepted.has_value ());
	assert (client);

	// A record that completes while the deadline is cancelling the read
	// must be delivered: the cancellation only wins when no bytes arrived.
	// The window is swept because it is inherently a race.
	bool delivered = false;
	bool failed = false;
	for (int attempt = 0; attempt < 64 && !delivered; ++attempt)
	{
		std::thread reader (
			[&]
			{
				auto received = accepted->Receive (1);
				if (!received)
				{
					failed = true;
					return;
				}
				if (received->has_value () && (*received)->type == MessageType::Ping) delivered = true;
			});
		std::this_thread::sleep_for (std::chrono::microseconds (100 * (attempt % 16)));
		const auto sent = client->Send ({ MessageType::Ping, static_cast<uint32_t> (100 + attempt), { } }, 2000);
		assert (sent.has_value ());
		reader.join ();
	}
	assert (!failed);
	assert (delivered);
	accepted->Close ();
	client->Close ();
}

void TestReconnectAfterClose ()
{
	const std::wstring name = MakeTestPipeName (L"recovery");
	auto server = WindowsServer::Create (name);
	assert (server.has_value ());
	std::unique_ptr<WindowsChannel> client;
	std::thread connector (
		[&name, &client]
		{
			auto connected = WindowsChannel::ConnectBound (name, GetCurrentProcessId (), CurrentSessionId (), 5000);
			if (connected) client = std::make_unique<WindowsChannel> (std::move (*connected));
		});
	auto accepted = server->Accept (5000);
	connector.join ();
	assert (accepted.has_value ());
	assert (client);
	// A failed write after the peer closes must retire the local channel
	// instead of leaving an apparently open transport.
	client->Close ();
	auto broken = accepted->Send ({ MessageType::Ping, 1, { } }, 1000);
	assert (!broken.has_value ());
	assert (!accepted->IsOpen ());
	accepted->Close ();

	// The closed pair is unusable and the old name accepts no new worker.
	assert (!accepted->IsOpen ());
	assert (!client->IsOpen ());
	assert (!accepted->Send ({ MessageType::Ping, 1, { } }).has_value ());
	assert (!WindowsChannel::Connect (name, 100).has_value ());

	// A fresh listener on a fresh name is independent of the closed pair.
	const std::wstring replacementName = MakeTestPipeName (L"replacement");
	auto replacement = WindowsServer::Create (replacementName);
	assert (replacement.has_value ());
	std::unique_ptr<WindowsChannel> replacementClient;
	std::thread replacementConnector (
		[&replacementName, &replacementClient]
		{
			auto connected
				= WindowsChannel::ConnectBound (replacementName, GetCurrentProcessId (), CurrentSessionId (), 5000);
			if (connected) replacementClient = std::make_unique<WindowsChannel> (std::move (*connected));
		});
	auto replacementAccepted = replacement->Accept (5000);
	replacementConnector.join ();
	assert (replacementAccepted.has_value ());
	assert (replacementClient);
	replacementAccepted->Close ();
	replacementClient->Close ();
}
}

static void TestRouterFileDelegation ()
{
	namespace fs = std::filesystem;
	const i2p::test::TemporaryDirectory temporary;
	const auto root = temporary.CreateWorkerRoot ();
	const auto second = root / "second";
	temporary.CreatePrivateSubdirectory (second);
	// A directory with inherited, non-protected DACL is refused.
	const auto inherited = root / "inherited";
	assert (fs::create_directory (inherited));
	{
		WindowsRouterStorage a, b, c;
		assert (!c.Bind (inherited.native ()));
		assert (!a.Bind ((root / "..").native ()));
		assert (a.Bind (root.native ()));
		assert (!a.Bind (second.native ()));
		assert (b.Bind (second.native ()));
		uint32_t last = 0;
		const auto serve = [&] (const Message & msg)
		{
			assert (msg.type == MessageType::WindowsRouterWrite);
			assert (msg.payload.size () == 31);
			if (!WindowsRouterStorage::Serve (msg, last)) return false;
			assert (!WindowsRouterStorage::Serve (msg, last));
			return true;
		};
		const auto read = [] (const fs::path & path)
		{
			std::ifstream stream (path, std::ios::binary);
			return std::string { std::istreambuf_iterator<char> (stream), std::istreambuf_iterator<char> () };
		};
		const auto process = GetCurrentProcess ();
		const uint8_t before[] { 'o', 'l', 'd' }, after[] { 'n', 'e', 'w' };
		assert (!a.Commit (0, before, process, 1, serve));
		assert (!a.Commit (5, before, process, 1, serve));
		assert (!a.Commit (1, { }, process, 1, serve));
		assert (a.Commit (1, before, process, 1, serve));
		assert (b.Commit (1, before, process, 2, serve));
		assert (a.Commit (1, after, process, 3, serve));
		assert (read (root / "router.keys") == "new");
		assert (read (second / "router.keys") == "old");
		const auto lostReply = [&] (const Message & msg)
		{
			assert (serve (msg));
			return false;
		};
		assert (!a.Commit (1, before, process, 4, lostReply));
		assert (read (root / "router.keys") == "new");
		assert (!fs::exists (root / ".openi2pd-router.keys.new"));
		fs::create_hard_link (root / "router.keys", root / "alias");
		assert (!a.Commit (1, before, process, 5, serve));
		assert (read (root / "alias") == "new");
		const auto inspect = [&] (const Message & msg)
		{
			assert (msg.type == MessageType::WindowsRouterRead);
			assert (msg.payload.size () == 31);
			if (!WindowsRouterStorage::Serve (msg, last)) return false;
			assert (!WindowsRouterStorage::Serve (msg, last));
			return true;
		};
		uint8_t contents[4] { 0, 0, 0, 42 };
		assert (!a.Read (1, contents, process, 6, inspect));
		assert (!a.Read (1, { }, process, 6, inspect));
		assert (fs::remove (root / "alias"));
		assert (!a.Read (5, contents, process, 6, inspect));
		assert (!a.Read (1, std::span<uint8_t> (contents, 2), process, 6, inspect));
		WindowsHandle denied (OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentProcessId ()));
		assert (denied.IsValid ());
		assert (!a.Read (1, contents, denied.Native (), 6, inspect));
		assert (last == 4);
		assert (a.Read (1, { }, process, 6, inspect) == 3);
		assert (a.Read (1, contents, process, 7, inspect) == 3);
		assert (std::string (reinterpret_cast<char *> (contents), 4) == "new*");
		assert (!b.Read (1, contents, process, 8,
			[&] (const Message & msg)
			{
				assert (inspect (msg));
				return false;
			}));
		assert (std::string (reinterpret_cast<char *> (contents), 4) == "new*");
		assert (b.Read (1, contents, process, 9, inspect) == 3);
		assert (std::string (reinterpret_cast<char *> (contents), 4) == "old*");
		assert (a.Read (2, contents, process, 10, inspect) == 0);
		assert (!a.Read (2, { }, process, 11, [] (const Message &) { return false; }));
		assert (std::string (reinterpret_cast<char *> (contents), 4) == "old*");
		if (CreateSymbolicLinkW ((root / "router.info").c_str (), (second / "router.keys").c_str (), 0))
		{
			assert (!a.Read (2, contents, process, 12, inspect));
			assert (!a.Read (2, { }, process, 12, inspect));
			assert (fs::remove (root / "router.info"));
		}
		assert (last == 10);
		assert (fs::remove (root / "router.keys"));
		assert (fs::remove (second / "router.keys"));
	}
	assert (fs::remove (inherited));
	assert (fs::remove (second));
	assert (fs::is_empty (root));
}

static void TestLogFileDelegation ()
{
	namespace fs = std::filesystem;
	const i2p::test::TemporaryDirectory temporary;
	const auto root = temporary.CreateWorkerRoot ();
	auto path = root / "worker.log";
	assert (!OpenWindowsLogFile (path.native () + L":ads.log"));
	assert (!OpenWindowsLogFile ((root / ".." / "escape.log").native ()));
	{
		auto file = OpenWindowsLogFile (path.native ());
		assert (file);
		BY_HANDLE_FILE_INFORMATION info { };
		assert (GetFileInformationByHandle (file->Native (), &info));
		HANDLE duplicate = nullptr;
		assert (DuplicateHandle (GetCurrentProcess (), file->Native (), GetCurrentProcess (), &duplicate,
			FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FALSE, 0));
		const auto setup = [&] (HANDLE handle, DWORD volume)
		{
			PayloadWriter payload;
			payload.WriteU64BE (static_cast<uint64_t> (reinterpret_cast<uintptr_t> (handle)));
			payload.WriteU32 (volume);
			payload.WriteU64BE ((static_cast<uint64_t> (info.nFileIndexHigh) << 32) | info.nFileIndexLow);
			return Message { MessageType::ConfigureWindowsLog, 1, payload.Data () };
		};
		WindowsLogSink sink;
		Message record { MessageType::LogRecord, 0, EncodeLogRecord (3, 10, "line\npassword=fixture") };
		assert (sink.Write (record) == WindowsLogWriteResult::Failed);
		assert (!sink.Configure (setup (duplicate, info.dwVolumeSerialNumber ^ 1U)));
		CloseHandle (duplicate);
		HANDLE duplicateAgain = nullptr;
		assert (DuplicateHandle (GetCurrentProcess (), file->Native (), GetCurrentProcess (), &duplicateAgain,
			FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FALSE, 0));
		assert (!sink.Configure (setup (duplicateAgain, info.dwVolumeSerialNumber ^ 1U)));
		CloseHandle (duplicateAgain);
		HANDLE inherited = nullptr;
		assert (DuplicateHandle (GetCurrentProcess (), file->Native (), GetCurrentProcess (), &inherited,
			FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, TRUE, 0));
		WindowsLogSink inheritedSink;
		assert (!inheritedSink.Configure (setup (inherited, info.dwVolumeSerialNumber)));
		CloseHandle (inherited);
		HANDLE sinkHandle = nullptr;
		assert (DuplicateHandle (GetCurrentProcess (), file->Native (), GetCurrentProcess (), &sinkHandle,
			FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FALSE, 0));
		assert (sink.Configure (setup (sinkHandle, info.dwVolumeSerialNumber)));
		HANDLE secondHandle = nullptr;
		assert (DuplicateHandle (GetCurrentProcess (), file->Native (), GetCurrentProcess (), &secondHandle,
			FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FALSE, 0));
		assert (!sink.Configure (setup (secondHandle, info.dwVolumeSerialNumber)));
		CloseHandle (secondHandle);
		assert (sink.Write ({ MessageType::LogRecord, 0, "invalid" }) == WindowsLogWriteResult::Failed);
		assert (sink.Write (record) == WindowsLogWriteResult::Written);
	}
	{
		std::ifstream stream (path, std::ios::binary);
		const std::string line { std::istreambuf_iterator<char> (stream), std::istreambuf_iterator<char> () };
		assert (line.starts_with ("10 [3] line"));
		assert (line.ends_with ("password=<redacted>\r\n"));
		assert (line.find ("fixture") == std::string::npos);
		assert (line.find ('\n') == line.size () - 1);
	}
	const auto link = root / "alias.log";
	fs::create_hard_link (path, link);
	assert (!OpenWindowsLogFile (path.native ()));
	assert (fs::remove (link));
	assert (OpenWindowsLogFile (path.native ()));
	assert (fs::remove (path));
	assert (fs::is_empty (root));
}

int main ()
{
	TestLogFileDelegation ();
	TestRouterFileDelegation ();
	TestPolicyAndRoles ();
	TestVerifierBatchClosure ();
	TestNonceCodec ();
	TestWorkerHelloCodec ();
	TestPrivatePipeNameAndSquatting ();
	TestPipeSddlAndMandatoryLabel ();
	TestDaclWithExtraSid ();
	TestBindRequiresExplicitIdentity ();
	TestSessionZeroArgumentParsing ();
	TestAcceptBoundHappyPath ();
	TestHelloRejectionsAndRearm ();
	TestMalformedHelloRearmsListener ();
	TestDuplicateHelloIsRefused ();
	TestAuthorizationAndDescriptorRefusal ();
	TestFrameBounds ();
	TestMaximumFrameBoundary ();
	TestLegacyAcceptRoundTripAndTimeout ();
	TestCompletedRecordDuringCancel ();
	TestReconnectAfterClose ();
	return 0;
}
