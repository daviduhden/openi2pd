/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: shared optional-application capability and private-storage
 * contracts on portable desktop hosts.
 */

#include "applications/PlatformCapabilities.h"
#include "applications/PrivateStorage.h"
#include "TemporaryDirectory.h"
#include <cassert>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace
{
using namespace i2p::app;

std::string Utf8Path (const std::filesystem::path & path)
{
	const auto bytes = path.u8string ();
	return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
}

void CapabilityMatrix ()
{
	using Family = PlatformFamily;
	using Component = i2p::app::Component;
	using Availability = i2p::app::Availability;
	assert (ComponentAvailability (Family::Windows, Component::Mail) == Availability::StaticallyReviewed);
	assert (ComponentAvailability (Family::Windows, Component::OpenPgp) == Availability::StaticallyReviewed);
	assert (ComponentAvailability (Family::Windows, Component::Otr) == Availability::StaticallyReviewed);
	assert (ComponentAvailability (Family::ReactOS, Component::Router) == Availability::ExperimentalUntested);
	assert (ComponentAvailability (Family::ReactOS, Component::Otr) == Availability::BlockedBySecurity);
	assert (ComponentAvailability (Family::FreeDOS, Component::Router) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::FreeDOS, Component::Mail) == Availability::RemoteBackendRequired);
	assert (ComponentAvailability (Family::FreeDOS, Component::Otr) == Availability::BlockedBySecurity);
	// macOS is a source-only experimental development platform: no
	// component may claim the implemented tier and isolated workers are
	// unavailable.
	assert (ComponentAvailability (Family::MacOS, Component::Router) == Availability::ExperimentalUntested);
	assert (ComponentAvailability (Family::MacOS, Component::Mail) == Availability::ExperimentalUntested);
	assert (ComponentAvailability (Family::MacOS, Component::PrivilegeSeparation) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::MacOS, Component::CredentialProtection) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::Android, Component::CredentialProtection) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::Android, Component::Otr) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::Android, Component::OpenPgp) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::Android, Component::PrivilegeSeparation) == Availability::Partial);
	assert (ComponentAvailability (Family::Linux, Component::CredentialProtection) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::Linux, Component::PrivilegeSeparation) == Availability::Partial);
	assert (ComponentAvailability (Family::OpenBSD, Component::CredentialProtection) == Availability::BlockedByPlatform);
	assert (ComponentAvailability (Family::OpenBSD, Component::PrivilegeSeparation) == Availability::Partial);
	for (std::size_t i = 0; i < COMPONENT_COUNT; ++i)
	{
		assert (ComponentName (ComponentAt (i)) != nullptr);
		assert (ComponentAvailability (Family::Windows, ComponentAt (i)) != Availability::NotEvaluated);
		assert (ComponentAvailability (Family::MacOS, ComponentAt (i)) != Availability::NotEvaluated);
		const auto mac = ComponentAvailability (Family::MacOS, ComponentAt (i));
		assert (mac != Availability::Implemented && mac != Availability::StaticallyReviewed);
	}
	assert (std::string_view (AvailabilityName (Availability::BlockedBySecurity)) == "BLOCKED_BY_SECURITY");
	assert (std::string_view (PlatformName (Family::ReactOS)) == "ReactOS");
	assert (std::string_view (PlatformName (Family::FreeDOS)) == "FreeDOS");
}

void RuntimeCapabilityContract ()
{
	const auto capabilities = DetectRuntimeCapabilities ();
	// FreeDOS is selected at compile time for DJGPP only; other hosts must
	// never report it through the runtime probe.
#ifdef __DJGPP__
	assert (capabilities.family == PlatformFamily::FreeDOS);
#else
	assert (capabilities.family != PlatformFamily::FreeDOS);
#endif
	// These macOS mechanisms have no validated runtime probe or signed
	// configuration yet; they must stay false so callers fail closed.
	assert (!capabilities.macAppSandbox);
	assert (!capabilities.macXpcService);
	assert (!capabilities.macKeychainCredentials);
}

void PathSyntax ()
{
	assert (IsSafeLeafName ("message.txt"));
	assert (IsSafeLeafName (".openi2pd-mail.part"));
	assert (!IsSafeLeafName ("") && !IsSafeLeafName (".") && !IsSafeLeafName (".."));
	assert (!IsSafeLeafName ("../x") && !IsSafeLeafName ("a/b") && !IsSafeLeafName ("a\\b"));
	assert (!IsSafeLeafName ("CON") && !IsSafeLeafName ("con.txt") && !IsSafeLeafName ("COM1"));
	assert (!IsSafeLeafName ("trailing.") && !IsSafeLeafName ("x:stream"));
#ifdef _WIN32
	assert (IsAbsoluteLocalPath ("C:\\private\\mail"));
	assert (IsAbsoluteLocalPath ("C:/private/mail"));
	assert (!IsAbsoluteLocalPath ("C:\\private\\..\\mail"));
	assert (!IsAbsoluteLocalPath ("C:\\private\\mail\\"));
	assert (!IsAbsoluteLocalPath ("\\\\server\\share\\mail"));
	assert (!IsAbsoluteLocalPath ("relative"));
	assert (PathsOverlap ("C:\\Private\\Mail", "c:\\private\\mail\\drafts"));
	assert (!PathsOverlap ("C:\\private\\mail", "C:\\private\\mailbox"));
#else
	assert (IsAbsoluteLocalPath ("/private/mail"));
	assert (!IsAbsoluteLocalPath ("/private/../mail"));
	assert (!IsAbsoluteLocalPath ("/private/mail/"));
	assert (!IsAbsoluteLocalPath ("relative"));
	assert (PathsOverlap ("/private/mail", "/private/mail/drafts"));
	assert (!PathsOverlap ("/private/mail", "/private/mailbox"));
#endif
}

void StorageRoundTrip ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto path = Utf8Path (temporary.Path ());
	PrivateDirectory directory;
	assert (directory.Open (path) == StorageStatus::Ok);
	assert ((directory.IsOpen () && directory.Id () != PrivateDirectory::Identity { 0, 0 }));
	std::string data;
	assert (directory.Read ("missing", 1024, data) == StorageStatus::Missing && data.empty ());
	assert (directory.Publish ("note.txt", ".openi2pd-mail.part", false, "first", { }) == StorageStatus::Ok);
	assert (directory.Read ("note.txt", 64, data) == StorageStatus::Ok && data == "first");
	assert (directory.Publish ("note.txt", ".openi2pd-mail.part", false, "second", { })
		== StorageStatus::Changed);
	assert (directory.Read ("note.txt", 64, data) == StorageStatus::Ok && data == "first");
	assert (directory.Publish ("note.txt", ".openi2pd-mail.part", true, "second", { }) == StorageStatus::Ok);
	assert (directory.Read ("note.txt", 64, data) == StorageStatus::Ok && data == "second");
	bool exists = false;
	assert (directory.Exists ("note.txt", exists) == StorageStatus::Ok && exists);
	assert (directory.Exists ("absent", exists) == StorageStatus::Ok && !exists);
	std::vector<std::string> names;
	assert (directory.List (names) == StorageStatus::Ok);
	assert (names.size () == 1 && names.front () == "note.txt");
	assert (directory.LockExclusive () == StorageStatus::Ok);
	PrivateDirectory second;
	assert (second.Open (path) == StorageStatus::Ok);
	assert (second.LockExclusive () != StorageStatus::Ok);
	assert (directory.Recheck () == StorageStatus::Ok);
	assert (directory.Read ("../note.txt", 64, data) == StorageStatus::Invalid);
	const auto child = path + "/child";
	PrivateDirectory created;
	bool createdNow = false;
	assert (created.Open (child, true, { }, &createdNow) == StorageStatus::Ok
		&& created.IsOpen () && createdNow);
	created = PrivateDirectory ();
	createdNow = true;
	assert (created.Open (child, true, { }, &createdNow) == StorageStatus::Ok
		&& created.IsOpen () && !createdNow);
	assert (created.Read ("note.txt", 64, data) == StorageStatus::Missing);
}
}

int main ()
{
	CapabilityMatrix ();
	RuntimeCapabilityContract ();
	PathSyntax ();
	StorageRoundTrip ();
}
