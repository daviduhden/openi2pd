/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: portable capability classification for optional applications.
 */

#pragma once

#include <cstddef>
#include <optional>
#include <string_view>

namespace i2p::app
{
/// Hardware/operating-system family used by the capability report.
enum class PlatformFamily
{
	Linux,
	OpenBSD,
	Windows,
	ReactOS,
	Android,
	FreeBSD,
	NetBSD,
	MacOS,
	FreeDOS,
	Unknown
};

/// Allowed implementation states for the component/platform matrix. The
/// vocabulary is intentionally identical to the human documentation so a
/// capability never appears more complete in code than in the matrix.
enum class Availability
{
	NotEvaluated,
	Planned,
	Partial,
	Implemented,
	StaticallyReviewed,
	ExperimentalUntested,
	RemoteBackendRequired,
	BlockedByPlatform,
	BlockedBySecurity,
	NotApplicable
};

enum class Component
{
	Router,
	Cli,
	Tui,
	DefaultKeymap,
	ViKeymap,
	EmacsKeymap,
	Torrents,
	Mail,
	Smtp,
	Pop3,
	Imap,
	OpenPgp,
	Irc,
	IrcV3,
	Otr,
	Ipc,
	Storage,
	CredentialProtection,
	PrivilegeSeparation,
	Count
};

constexpr std::size_t COMPONENT_COUNT = static_cast<std::size_t> (Component::Count);

const char * PlatformName (PlatformFamily family) noexcept;
const char * AvailabilityName (Availability availability) noexcept;
const char * ComponentName (Component component) noexcept;

/// Runtime evidence for optional APIs. A version number alone never sets a
/// capability: Windows entries are established by resolving the documented
/// export before use, while unavailable declarations stay false so callers
/// fail closed instead of importing a missing API eagerly.
struct RuntimeCapabilities
{
	PlatformFamily family = PlatformFamily::Unknown;
	bool reactosRegistry = false;
	bool experimentalReactosCompat = false;
	bool winsock = false;
	bool namedPipes = false;
	bool namedPipePeerIdentity = false;
	bool restrictedTokens = false;
	bool jobObjects = false;
	bool processMitigations = false;
	bool appContainer = false;
	bool lowPrivilegeAppContainer = false;
	bool dpapi = false;
	bool credentialManager = false;
	bool bcryptRandom = false;
	bool legacyRandom = false;
	bool consoleVt = false;
	bool pseudoConsole = false;
	bool longPaths = false;
	bool persistentAcls = false;
	bool extendedFileInformation = false;
	bool networkListManager = false;
	/*
	 * macOS mechanisms have no public, non-invasive runtime probe in this
	 * layer. They stay false so callers fail closed; an experimental launchd
	 * or entitlement template is not runtime evidence of confinement.
	 */
	bool macAppSandbox = false;
	bool macXpcService = false;
	bool macKeychainCredentials = false;
};

/// Probe the current process. Does not initialize Winsock, COM or a
/// credentials provider and never loads a library that the process would
/// otherwise avoid importing; optional Windows exports are resolved from
/// already-loaded modules or a temporary LoadLibraryW probe.
RuntimeCapabilities DetectRuntimeCapabilities ();

/// True only when the named Windows DLL/module exports @a name. A missing
/// module or export is a normal false result, not an error.
bool WindowsExportAvailable (std::wstring_view module, std::string_view name) noexcept;

/// Implementation status of one component on @a family. The result describes
/// the checked-in architecture only; it is not runtime validation.
Availability ComponentAvailability (PlatformFamily family, Component component);

/// Human-readable capability matrix row for the active family.
constexpr Component ComponentAt (std::size_t index) noexcept
{
	return static_cast<Component> (index);
}
}
