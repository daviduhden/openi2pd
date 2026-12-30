/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: native credential-protection adapters for optional applications.
 */

#include "CredentialStore.h"
#include "PlatformCapabilities.h"
#include "../libi2pd/Modern.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <utility>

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
#include <wincrypt.h>
#include <wincred.h>
#endif

namespace i2p::app
{
namespace
{
	constexpr std::size_t MaxProtectedBytes = 4096;
#ifdef _WIN32
	constexpr std::size_t MaxCredentialBlob = CRED_MAX_CREDENTIAL_BLOB_SIZE;
#else
	constexpr std::size_t MaxCredentialBlob = 2560;
#endif

	void WipeRaw (void * data, std::size_t size) noexcept
	{
		if (!data || !size) return;
#ifdef _WIN32
		SecureZeroMemory (data, size);
#else
		volatile unsigned char * bytes = static_cast<volatile unsigned char *> (data);
		for (std::size_t i = 0; i < size; ++i) bytes[i] = 0;
#endif
	}

	bool ValidTarget (std::string_view target) noexcept
	{
		if (target.empty () || target.size () > 128) return false;
		for (const auto raw : target)
		{
			const auto ch = static_cast<unsigned char> (raw);
			if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || raw == '.'
					|| raw == '_' || raw == '-' || raw == '/'))
				return false;
		}
		return true;
	}

#ifdef _WIN32
	struct FreeLocal
	{
		void operator() (void * pointer) const noexcept
		{
			if (pointer) LocalFree (pointer);
		}
	};
	using LocalMemory = std::unique_ptr<void, FreeLocal>;

	template <typename Function>
	Function ModuleFunction (const wchar_t * moduleName, const char * exportName) noexcept
	{
		if (!moduleName || !exportName) return nullptr;
		HMODULE module = GetModuleHandleW (moduleName);
		if (!module) module = LoadLibraryExW (moduleName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!module) return nullptr;
		const FARPROC address = GetProcAddress (module, exportName);
		if (!address) return nullptr;
		static_assert (sizeof (Function) == sizeof (address));
		Function function = nullptr;
		std::memcpy (&function, &address, sizeof (function));
		return function;
	}

	using ProtectData = BOOL (WINAPI *) (DATA_BLOB *, LPCWSTR, DATA_BLOB *, LPVOID, CRYPTPROTECT_PROMPTSTRUCT *,
		DWORD, DATA_BLOB *);
	using UnprotectData = BOOL (WINAPI *) (DATA_BLOB *, LPWSTR *, DATA_BLOB *, LPVOID,
		CRYPTPROTECT_PROMPTSTRUCT *, DWORD, DATA_BLOB *);
	using CredWriteFunction = BOOL (WINAPI *) (PCREDENTIALW, DWORD);
	using CredReadFunction = BOOL (WINAPI *) (LPCWSTR, DWORD, DWORD, PCREDENTIALW *);
	using CredFreeFunction = VOID (WINAPI *) (PVOID);
	using CredDeleteFunction = BOOL (WINAPI *) (LPCWSTR, DWORD, DWORD);
#endif
}

void ProtectedCredential::Wipe () noexcept
{
	if (!m_Bytes.empty ())
	{
		WipeRaw (m_Bytes.data (), m_Bytes.size ());
		m_Bytes.clear ();
	}
}

void WipeCredential (std::span<unsigned char> bytes) noexcept
{
	WipeRaw (bytes.data (), bytes.size ());
}

bool CredentialProtectionAvailable () noexcept
{
#ifdef _WIN32
	const auto capabilities = DetectRuntimeCapabilities ();
	return capabilities.dpapi || capabilities.credentialManager;
#else
	return false;
#endif
}

CredentialStatus ProtectWithDpapi (std::span<const unsigned char> plaintext, ProtectedCredential & output) noexcept
{
	output.Wipe ();
	if (plaintext.empty () || plaintext.size () > MaxProtectedBytes) return CredentialStatus::Invalid;
#ifdef _WIN32
	const auto protect = ModuleFunction<ProtectData> (L"crypt32.dll", "CryptProtectData");
	if (!protect) return CredentialStatus::Unavailable;
	DATA_BLOB input { static_cast<DWORD> (plaintext.size ()), const_cast<BYTE *> (plaintext.data ()) };
	DATA_BLOB protectedData { };
	if (!protect (&input, L"openi2pd", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &protectedData)
		|| !protectedData.pbData)
		return CredentialStatus::Failed;
	LocalMemory release (protectedData.pbData);
	std::vector<unsigned char> bytes;
	try
	{
		bytes.assign (protectedData.pbData, protectedData.pbData + protectedData.cbData);
	}
	catch (...)
	{
		WipeRaw (protectedData.pbData, protectedData.cbData);
		return CredentialStatus::Failed;
	}
	WipeRaw (protectedData.pbData, protectedData.cbData);
	output = ProtectedCredential (std::move (bytes));
	return CredentialStatus::Ok;
#else
	(void)output;
	return CredentialStatus::Unavailable;
#endif
}

CredentialStatus UnprotectWithDpapi (const ProtectedCredential & input, std::vector<unsigned char> & plaintext) noexcept
{
	WipeRaw (plaintext.data (), plaintext.size ());
	plaintext.clear ();
	if (input.Bytes ().empty () || input.Bytes ().size () > MaxProtectedBytes) return CredentialStatus::Invalid;
#ifdef _WIN32
	const auto unprotect = ModuleFunction<UnprotectData> (L"crypt32.dll", "CryptUnprotectData");
	if (!unprotect) return CredentialStatus::Unavailable;
	DATA_BLOB protectedData { static_cast<DWORD> (input.Bytes ().size ()),
		const_cast<BYTE *> (input.Bytes ().data ()) };
	DATA_BLOB clear { };
	if (!unprotect (&protectedData, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear)
		|| !clear.pbData)
		return CredentialStatus::Failed;
	LocalMemory release (clear.pbData);
	try
	{
		plaintext.assign (clear.pbData, clear.pbData + clear.cbData);
	}
	catch (...)
	{
		WipeRaw (plaintext.data (), plaintext.size ());
		plaintext.clear ();
		WipeRaw (clear.pbData, clear.cbData);
		return CredentialStatus::Failed;
	}
	WipeRaw (clear.pbData, clear.cbData);
	return CredentialStatus::Ok;
#else
	(void)input;
	return CredentialStatus::Unavailable;
#endif
}

CredentialStatus StoreSystemCredential (std::string_view target, std::span<const unsigned char> secret) noexcept
{
	if (!ValidTarget (target)) return CredentialStatus::Invalid;
	if (secret.empty ()) return CredentialStatus::Invalid;
	if (secret.size () > MaxCredentialBlob) return CredentialStatus::TooLarge;
#ifdef _WIN32
	const auto write = ModuleFunction<CredWriteFunction> (L"advapi32.dll", "CredWriteW");
	if (!write) return CredentialStatus::Unavailable;
	std::wstring wideTarget;
	try
	{
		wideTarget = L"openi2pd/";
		for (const auto ch : target) wideTarget.push_back (static_cast<wchar_t> (static_cast<unsigned char> (ch)));
	}
	catch (...)
	{
		return CredentialStatus::Failed;
	}
	CREDENTIALW credential { };
	credential.Type = CRED_TYPE_GENERIC;
	credential.TargetName = wideTarget.data ();
	credential.Comment = const_cast<LPWSTR> (L"openi2pd optional application secret");
	credential.CredentialBlobSize = static_cast<DWORD> (secret.size ());
	credential.CredentialBlob = const_cast<LPBYTE> (secret.data ());
	credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
	credential.UserName = nullptr;
	if (!write (&credential, 0)) return CredentialStatus::Failed;
	return CredentialStatus::Ok;
#else
	return CredentialStatus::Unavailable;
#endif
}

CredentialStatus LoadSystemCredential (std::string_view target, std::vector<unsigned char> & secret) noexcept
{
	WipeRaw (secret.data (), secret.size ());
	secret.clear ();
	if (!ValidTarget (target)) return CredentialStatus::Invalid;
#ifdef _WIN32
	const auto read = ModuleFunction<CredReadFunction> (L"advapi32.dll", "CredReadW");
	const auto freeCredential = ModuleFunction<CredFreeFunction> (L"advapi32.dll", "CredFree");
	if (!read || !freeCredential) return CredentialStatus::Unavailable;
	std::wstring wideTarget;
	try
	{
		wideTarget = L"openi2pd/";
		for (const auto ch : target) wideTarget.push_back (static_cast<wchar_t> (static_cast<unsigned char> (ch)));
	}
	catch (...)
	{
		return CredentialStatus::Failed;
	}
	PCREDENTIALW credential = nullptr;
	if (!read (wideTarget.c_str (), CRED_TYPE_GENERIC, 0, &credential))
		return GetLastError () == ERROR_NOT_FOUND ? CredentialStatus::NotFound : CredentialStatus::Failed;
	auto release = i2p::modern::ScopeExit ([&]
	{
		if (credential)
		{
			if (credential->CredentialBlob && credential->CredentialBlobSize)
				WipeRaw (credential->CredentialBlob, credential->CredentialBlobSize);
			freeCredential (credential);
		}
	});
	if (!credential || !credential->CredentialBlob || !credential->CredentialBlobSize)
		return CredentialStatus::Failed;
	if (credential->CredentialBlobSize > MaxCredentialBlob) return CredentialStatus::TooLarge;
	try
	{
		secret.assign (credential->CredentialBlob, credential->CredentialBlob + credential->CredentialBlobSize);
	}
	catch (...)
	{
		WipeRaw (secret.data (), secret.size ());
		secret.clear ();
		return CredentialStatus::Failed;
	}
	return CredentialStatus::Ok;
#else
	return CredentialStatus::Unavailable;
#endif
}

CredentialStatus EraseSystemCredential (std::string_view target) noexcept
{
	if (!ValidTarget (target)) return CredentialStatus::Invalid;
#ifdef _WIN32
	const auto erase = ModuleFunction<CredDeleteFunction> (L"advapi32.dll", "CredDeleteW");
	if (!erase) return CredentialStatus::Unavailable;
	std::wstring wideTarget;
	try
	{
		wideTarget = L"openi2pd/";
		for (const auto ch : target) wideTarget.push_back (static_cast<wchar_t> (static_cast<unsigned char> (ch)));
	}
	catch (...)
	{
		return CredentialStatus::Failed;
	}
	if (!erase (wideTarget.c_str (), CRED_TYPE_GENERIC, 0))
		return GetLastError () == ERROR_NOT_FOUND ? CredentialStatus::NotFound : CredentialStatus::Failed;
	return CredentialStatus::Ok;
#else
	return CredentialStatus::Unavailable;
#endif
}
}
