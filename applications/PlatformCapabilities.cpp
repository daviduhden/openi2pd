/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: portable capability classification for optional applications.
 */

#include "PlatformCapabilities.h"

#include <array>
#include <initializer_list>
#include <string>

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
#endif

namespace i2p::app
{
const char * PlatformName (PlatformFamily family) noexcept
{
	switch (family)
	{
	case PlatformFamily::Linux: return "Linux";
	case PlatformFamily::OpenBSD: return "OpenBSD";
	case PlatformFamily::Windows: return "Windows";
	case PlatformFamily::ReactOS: return "ReactOS";
	case PlatformFamily::Android: return "Android";
	case PlatformFamily::FreeBSD: return "FreeBSD";
	case PlatformFamily::NetBSD: return "NetBSD";
	case PlatformFamily::MacOS: return "macOS";
	case PlatformFamily::FreeDOS: return "FreeDOS";
	case PlatformFamily::Unknown: break;
	}
	return "Unknown";
}

const char * AvailabilityName (Availability availability) noexcept
{
	switch (availability)
	{
	case Availability::NotEvaluated: return "NOT_EVALUATED";
	case Availability::Planned: return "PLANNED";
	case Availability::Partial: return "PARTIAL";
	case Availability::Implemented: return "IMPLEMENTED";
	case Availability::StaticallyReviewed: return "STATICALLY_REVIEWED";
	case Availability::ExperimentalUntested: return "EXPERIMENTAL_UNTESTED";
	case Availability::RemoteBackendRequired: return "REMOTE_BACKEND_REQUIRED";
	case Availability::BlockedByPlatform: return "BLOCKED_BY_PLATFORM";
	case Availability::BlockedBySecurity: return "BLOCKED_BY_SECURITY";
	case Availability::NotApplicable: return "NOT_APPLICABLE";
	}
	return "NOT_EVALUATED";
}

const char * ComponentName (Component component) noexcept
{
	switch (component)
	{
	case Component::Router: return "Router";
	case Component::Cli: return "CLI";
	case Component::Tui: return "TUI";
	case Component::DefaultKeymap: return "Default keymap";
	case Component::ViKeymap: return "Vi keymap";
	case Component::EmacsKeymap: return "Emacs keymap";
	case Component::Torrents: return "I2PSnark";
	case Component::Mail: return "Mail";
	case Component::Smtp: return "SMTP";
	case Component::Pop3: return "POP3";
	case Component::Imap: return "IMAP";
	case Component::OpenPgp: return "OpenPGP";
	case Component::Irc: return "IRC";
	case Component::IrcV3: return "IRCv3";
	case Component::Otr: return "OTR";
	case Component::Ipc: return "IPC";
	case Component::Storage: return "Storage";
	case Component::CredentialProtection: return "Credential protection";
	case Component::PrivilegeSeparation: return "Privilege separation";
	case Component::Count: break;
	}
	return "Unknown";
}

namespace
{
#ifdef _WIN32
	bool ExportInModule (HMODULE module, const char * name) noexcept
	{
		return module && name && GetProcAddress (module, name) != nullptr;
	}

	bool ProbeExport (const wchar_t * moduleName, const char * name) noexcept
	{
		if (!moduleName || !name) return false;
		if (HMODULE loaded = GetModuleHandleW (moduleName)) return ExportInModule (loaded, name);
		HMODULE module = LoadLibraryExW (moduleName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!module) return false;
		const bool present = ExportInModule (module, name);
		// A probe only observes the export. Do not keep an extra reference or
		// resolve a DLL from the application directory.
		FreeLibrary (module);
		return present;
	}

	bool ProbeAll (const wchar_t * moduleName, std::initializer_list<const char *> names) noexcept
	{
		if (!moduleName || names.size () == 0) return false;
		for (const auto * name : names)
			if (!ProbeExport (moduleName, name)) return false;
		return true;
	}

	bool ProbeReactosRegistry () noexcept
	{
		HKEY key = nullptr;
		const auto result = RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\ReactOS", 0, KEY_QUERY_VALUE, &key);
		if (key) RegCloseKey (key);
		return result == ERROR_SUCCESS;
	}
#endif
}

bool WindowsExportAvailable (std::wstring_view module, std::string_view name) noexcept
{
#ifdef _WIN32
	if (module.empty () || name.empty () || name.find ('\0') != name.npos
		|| module.find (L'\0') != module.npos)
		return false;
	const std::wstring moduleName (module);
	const std::string exportName (name);
	return ProbeExport (moduleName.c_str (), exportName.c_str ());
#else
	(void)module;
	(void)name;
	return false;
#endif
}

RuntimeCapabilities DetectRuntimeCapabilities ()
{
	RuntimeCapabilities capabilities;
#ifdef _WIN32
	const bool reactosKey = ProbeReactosRegistry ();
	capabilities.reactosRegistry = reactosKey;
#ifdef I2PD_EXPERIMENTAL_REACTOS
	capabilities.experimentalReactosCompat = true;
#endif
	capabilities.family = reactosKey ? PlatformFamily::ReactOS : PlatformFamily::Windows;

	capabilities.winsock
		= ProbeAll (L"ws2_32.dll", { "WSAStartup", "socket", "connect", "select", "closesocket" });
	capabilities.namedPipes
		= ProbeAll (L"kernel32.dll", { "CreateNamedPipeW", "ConnectNamedPipe", "WaitNamedPipeW" });
	capabilities.namedPipePeerIdentity
		= ProbeAll (L"kernel32.dll", { "GetNamedPipeServerProcessId", "GetNamedPipeClientProcessId" });
	capabilities.restrictedTokens
		= ProbeAll (L"advapi32.dll", { "CreateRestrictedToken", "CreateProcessAsUserW" });
	capabilities.jobObjects = ProbeAll (L"kernel32.dll",
		{ "CreateJobObjectW", "SetInformationJobObject", "AssignProcessToJobObject" });
	capabilities.processMitigations = ProbeAll (L"kernel32.dll",
		{ "InitializeProcThreadAttributeList", "UpdateProcThreadAttribute", "DeleteProcThreadAttributeList",
			"SetProcessMitigationPolicy" });
	capabilities.appContainer = ProbeAll (L"userenv.dll",
		{ "CreateAppContainerProfile", "DeriveAppContainerSidFromAppContainerName", "DeleteAppContainerProfile" })
		&& ProbeAll (L"kernel32.dll",
			{ "CreateProcessW", "InitializeProcThreadAttributeList", "UpdateProcThreadAttribute",
				"DeleteProcThreadAttributeList" });
	// An export alone cannot establish LPAC token enforcement. Keep this false
	// for fail-closed policy decisions until a documented runtime probe exists.
	capabilities.lowPrivilegeAppContainer = false;
	capabilities.dpapi = ProbeAll (L"crypt32.dll", { "CryptProtectData", "CryptUnprotectData" });
	capabilities.credentialManager
		= ProbeAll (L"advapi32.dll", { "CredWriteW", "CredReadW", "CredFree", "CredDeleteW" });
	capabilities.bcryptRandom = ProbeAll (L"bcrypt.dll", { "BCryptGenRandom" });
	capabilities.legacyRandom = ProbeAll (L"advapi32.dll", { "SystemFunction036" });
	capabilities.consoleVt = ProbeAll (L"kernel32.dll",
		{ "GetConsoleMode", "SetConsoleMode", "ReadConsoleInputW", "WriteConsoleW" });
	capabilities.pseudoConsole = ProbeAll (L"kernel32.dll",
		{ "CreatePseudoConsole", "ResizePseudoConsole", "ClosePseudoConsole" });
	capabilities.extendedFileInformation
		= ProbeAll (L"kernel32.dll", { "GetFileInformationByHandleEx", "SetFileInformationByHandle" });
	capabilities.longPaths = capabilities.extendedFileInformation;
	capabilities.persistentAcls = ProbeAll (L"kernel32.dll", { "GetVolumeInformationByHandleW" });
	// Network List Manager is a COM class, not a documented DLL export. Keep
	// this false rather than inferring COM support from file APIs.
	capabilities.networkListManager = false;
#else
	// Compile-time families match TuiServerCommon's security.platform labels
	// and PlatformName(); ReactOS remains a Windows runtime probe.
#if defined(__ANDROID__)
	capabilities.family = PlatformFamily::Android;
#elif defined(__OpenBSD__)
	capabilities.family = PlatformFamily::OpenBSD;
#elif defined(__FreeBSD__)
	capabilities.family = PlatformFamily::FreeBSD;
#elif defined(__NetBSD__)
	capabilities.family = PlatformFamily::NetBSD;
#elif defined(__APPLE__)
	capabilities.family = PlatformFamily::MacOS;
#elif defined(__linux__)
	capabilities.family = PlatformFamily::Linux;
#elif defined(__DJGPP__)
	capabilities.family = PlatformFamily::FreeDOS;
#else
	capabilities.family = PlatformFamily::Unknown;
#endif
#endif
	return capabilities;
}

Availability ComponentAvailability (PlatformFamily family, Component component)
{
	if (component == Component::Count) return Availability::NotEvaluated;
	using A = Availability;
	using C = Component;
	switch (family)
	{
	case PlatformFamily::Windows:
		switch (component)
		{
		case C::Router:
		case C::Cli:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
		case C::Torrents:
		case C::Ipc:
		case C::Storage:
			return A::Implemented;
		case C::PrivilegeSeparation:
			return A::Partial;
		case C::Mail:
		case C::Smtp:
		case C::Pop3:
		case C::Imap:
		case C::OpenPgp:
		case C::Irc:
		case C::IrcV3:
		case C::Otr:
		case C::CredentialProtection:
			return A::StaticallyReviewed;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::ReactOS:
		switch (component)
		{
		case C::Router:
		case C::Cli:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
		case C::Torrents:
		case C::Mail:
		case C::Smtp:
		case C::Pop3:
		case C::Imap:
		case C::Irc:
		case C::IrcV3:
			return A::ExperimentalUntested;
		case C::OpenPgp:
		case C::Otr:
		case C::CredentialProtection:
		case C::PrivilegeSeparation:
			return A::BlockedBySecurity;
		case C::Ipc:
		case C::Storage:
			return A::Partial;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::FreeDOS:
		switch (component)
		{
		case C::Router:
		case C::Torrents:
		case C::Storage:
		case C::PrivilegeSeparation:
			return A::BlockedByPlatform;
		case C::Cli:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
			return A::Planned;
		case C::Mail:
		case C::Smtp:
		case C::Pop3:
		case C::Imap:
		case C::Irc:
		case C::IrcV3:
		case C::Ipc:
			return A::RemoteBackendRequired;
		case C::OpenPgp:
		case C::Otr:
		case C::CredentialProtection:
			return A::BlockedBySecurity;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::Android:
		switch (component)
		{
		case C::Router:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
		case C::Torrents:
		case C::Mail:
		case C::Irc:
		case C::Ipc:
		case C::Storage:
			return A::Implemented;
		case C::Otr:
		case C::OpenPgp:
			return A::BlockedByPlatform;
		case C::PrivilegeSeparation:
			return A::Partial;
		case C::CredentialProtection:
			return A::BlockedByPlatform;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::Linux:
	case PlatformFamily::OpenBSD:
	case PlatformFamily::FreeBSD:
	case PlatformFamily::NetBSD:
		switch (component)
		{
		case C::Router:
		case C::Cli:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
		case C::Torrents:
		case C::Ipc:
		case C::Storage:
			return A::Implemented;
		case C::PrivilegeSeparation:
		case C::Mail:
		case C::Smtp:
		case C::Pop3:
		case C::Imap:
		case C::OpenPgp:
		case C::Irc:
		case C::IrcV3:
		case C::Otr:
			return A::Partial;
		case C::CredentialProtection:
			return A::BlockedByPlatform;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::MacOS:
		// macOS is an experimental source-only development path. It has no
		// enabled worker isolation profile and no native build/runtime
		// validation; keep every claim below the implemented tier.
		switch (component)
		{
		case C::Router:
		case C::Cli:
		case C::Tui:
		case C::DefaultKeymap:
		case C::ViKeymap:
		case C::EmacsKeymap:
		case C::Torrents:
		case C::Ipc:
		case C::Storage:
		case C::Mail:
		case C::Smtp:
		case C::Pop3:
		case C::Imap:
		case C::OpenPgp:
		case C::Irc:
		case C::IrcV3:
		case C::Otr:
			return A::ExperimentalUntested;
		case C::CredentialProtection:
			// No validated Keychain/native credential adapter exists on
			// this experimental path; mail/IRC keep secrets in memory only.
			return A::BlockedByPlatform;
		case C::PrivilegeSeparation:
			return A::BlockedByPlatform;
		default: return A::NotEvaluated;
		}
	case PlatformFamily::Unknown:
	default:
		return A::NotEvaluated;
	}
}
}
