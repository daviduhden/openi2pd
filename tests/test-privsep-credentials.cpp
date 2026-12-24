/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep worker credentials.
 *
 * Checks the worker service identity contract on Linux and OpenBSD:
 * bounded account and group resolution, refusal of uid 0 and gid 0,
 * refusal of a group without a user, bounded rejection of malformed
 * names, the fixed non-secret diagnostic, snapshot-valued credential
 * reads, and the forked credential drop (real/effective ids equal to the
 * requested pair, and either no supplementary groups or only the primary
 * group when systemd seeds it; foreign groups are rejected). The default
 * cases use the current non-root identity or a nonexistent name. The
 * OpenBSD VM additionally selects the privileged drop mode with an
 * explicitly provisioned non-root account. Prepared for manual CI only;
 * this file must not be executed locally.
 */

#if !defined(__OpenBSD__) && !defined(__linux__)

#include <cstdio>

int main ()
{
	std::fprintf (stderr, "test-privsep-credentials: Unix only, skipping\n");
	return 77;
}

#else

#include <array>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <grp.h>
#include <limits>
#include <pwd.h>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "privsep/Credentials.h"
#include "capability-skip.h"

using namespace i2p::privsep;

namespace
{
constexpr int MAX_TEST_SUPPLEMENTARY_GROUPS = 64;

std::string NonexistentName (const char * prefix)
{
	return std::string (prefix) + "-openi2pd-" + std::to_string (::getpid ()) + "-" + std::to_string (::geteuid ());
}

bool SupplementaryGroupsAllowed (gid_t expectedPrimary)
{
	const int count = ::getgroups (0, nullptr);
	if (count == 0) return true;
	if (count < 0 || count > MAX_TEST_SUPPLEMENTARY_GROUPS) return false;
	std::array<gid_t, MAX_TEST_SUPPLEMENTARY_GROUPS> groups { };
	if (::getgroups (count, groups.data ()) != count) return false;
	for (int index = 0; index < count; ++index)
		if (groups[index] != expectedPrimary) return false;
	return true;
}

void CheckCredentialDrop (const WorkerCredentials & credentials, bool shouldDrop, const gid_t * seededGroups = nullptr,
	int seededCount = 0)
{
	const pid_t pid = ::fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		if (seededGroups)
		{
			if (::setgroups (seededCount, seededGroups) != 0)
				_exit (3);
			if (seededCount > 0 && ::getgroups (0, nullptr) != seededCount) _exit (3);
		}
		const bool dropped = DropWorkerCredentialsInChild (credentials);
		if (dropped != shouldDrop) _exit (1);
		if (dropped
			&& (static_cast<uint32_t> (::getuid ()) != credentials.uid
				|| static_cast<uint32_t> (::geteuid ()) != credentials.uid
				|| static_cast<uint32_t> (::getgid ()) != credentials.gid
				|| static_cast<uint32_t> (::getegid ()) != credentials.gid
				|| !SupplementaryGroupsAllowed (static_cast<gid_t> (credentials.gid))))
			_exit (2);
		_exit (0);
	}
	int status = 0;
	assert (::waitpid (pid, &status, 0) == pid);
	assert (WIFEXITED (status) && WEXITSTATUS (status) == 0);
}

// Root-only: become the target identity with a controlled supplementary
// list, then exercise the already-at-target path that systemd User=
// creates.
void CheckPreDroppedSupplementary (const WorkerCredentials & target, const gid_t * groups, int count, bool shouldDrop)
{
	assert (target.configured && target.uid != 0);
	const pid_t pid = ::fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		if (::setgroups (count, groups) != 0 || ::getgroups (0, nullptr) != count) _exit (3);
		if (::setgid (static_cast<gid_t> (target.gid)) != 0) _exit (3);
		if (::setuid (static_cast<uid_t> (target.uid)) != 0) _exit (3);
		if (static_cast<uint32_t> (::geteuid ()) != target.uid) _exit (3);
		const bool dropped = DropWorkerCredentialsInChild (target);
		if (dropped != shouldDrop) _exit (1);
		if (dropped && !SupplementaryGroupsAllowed (static_cast<gid_t> (target.gid))) _exit (2);
		_exit (0);
	}
	int status = 0;
	assert (::waitpid (pid, &status, 0) == pid);
	assert (WIFEXITED (status) && WEXITSTATUS (status) == 0);
}

void CheckUnconfiguredSupplementary (const gid_t * groups, int count, bool shouldDrop)
{
	const pid_t pid = ::fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		if (::setgroups (count, groups) != 0 || (count > 0 && ::getgroups (0, nullptr) != count)) _exit (3);
		const WorkerCredentials credentials { false, static_cast<uint32_t> (::geteuid ()),
			static_cast<uint32_t> (::getegid ()) };
		if (DropWorkerCredentialsInChild (credentials) != shouldDrop) _exit (1);
		_exit (0);
	}
	int status = 0;
	assert (::waitpid (pid, &status, 0) == pid);
	assert (WIFEXITED (status) && WEXITSTATUS (status) == 0);
}
}

int main (int argc, char ** argv)
{
	if (argc == 3 && std::string_view (argv[1]) == "--verify-privileged-drop")
	{
		assert (::getuid () == 0 && ::geteuid () == 0);
		const auto target = ResolveWorkerCredentials (argv[2], "");
		assert (target && target->configured && target->uid != 0 && target->gid != 0);
		const gid_t rootGroup = 0;
		CheckCredentialDrop (*target, true, &rootGroup, 1);
		const gid_t targetGroup = static_cast<gid_t> (target->gid);
		CheckCredentialDrop (*target, true, &targetGroup, 1);
		CheckPreDroppedSupplementary (*target, &targetGroup, 1, true);
		const gid_t foreignGroup = targetGroup == 0 ? 1 : 0;
		const std::array<gid_t, 2> mixedGroups { targetGroup, foreignGroup };
		CheckPreDroppedSupplementary (*target, mixedGroups.data (), static_cast<int> (mixedGroups.size ()), false);
		const gid_t rootPrimary = 0;
		CheckUnconfiguredSupplementary (&rootPrimary, 1, false);
		const gid_t rootForeign = 1;
		CheckUnconfiguredSupplementary (&rootForeign, 1, false);
		const struct group * rootGroupEntry = ::getgrgid (0);
		if (rootGroupEntry && rootGroupEntry->gr_name && *rootGroupEntry->gr_name)
		{
			const std::string rootGroupName (rootGroupEntry->gr_name);
			const auto resolved = ResolveWorkerCredentials (argv[2], rootGroupName);
			assert (!resolved.has_value ());
			assert (resolved.error ().find (rootGroupName) == std::string::npos);
		}
		return 0;
	}
	assert (argc == 1);
	// A root test runner would exercise the privilege-raising path and can
	// never reach the unprivileged expectations below.
	if (::geteuid () == 0) return i2p::test::SkipCapability ("worker credentials require a non-root runner");
	// Skip rather than guessing when the account database cannot describe
	// the identity the test itself runs as.
	const struct passwd * self = ::getpwuid (::geteuid ());
	if (!self || !self->pw_name || !*self->pw_name)
		return i2p::test::SkipCapability ("runner user is absent from the account database");
	const struct group * selfGroup = ::getgrgid (::getegid ());
	if (!selfGroup || !selfGroup->gr_name || !*selfGroup->gr_name)
		return i2p::test::SkipCapability ("runner group is absent from the account database");
	const std::string user (self->pw_name);
	const std::string selfGroupName (selfGroup->gr_name);

	// No override keeps the daemon's own effective identity and is
	// explicitly unconfigured, so no privilege call is attempted at all.
	{
		const auto resolved = ResolveWorkerCredentials ("", "");
		assert (resolved.has_value ());
		assert (!resolved->configured);
		assert (resolved->uid == static_cast<uint32_t> (::geteuid ()));
		assert (resolved->gid == static_cast<uint32_t> (::getegid ()));
	}

	// The current account resolves to itself and its primary group is used
	// when
	// no group is configured.
	{
		const auto resolved = ResolveWorkerCredentials (user, "");
		assert (resolved.has_value ());
		assert (resolved->configured);
		assert (resolved->uid == static_cast<uint32_t> (self->pw_uid));
		assert (resolved->gid == static_cast<uint32_t> (self->pw_gid));
	}

	// An explicit group replaces the primary group of the account.
	{
		const auto resolved = ResolveWorkerCredentials (user, selfGroupName);
		assert (resolved.has_value ());
		assert (resolved->configured);
		assert (resolved->uid == static_cast<uint32_t> (self->pw_uid));
		assert (resolved->gid == static_cast<uint32_t> (selfGroup->gr_gid));
	}

	// Unknown names, a group without a user and malformed names fail
	// closed.
	// The diagnostics are fixed strings: the account name never appears.
	{
		const std::string missing = NonexistentName ("account");
		const auto unknownUser = ResolveWorkerCredentials (missing, "");
		assert (!unknownUser.has_value ());
		assert (unknownUser.error ().find (missing) == std::string::npos);
		const auto unknownGroup = ResolveWorkerCredentials (user, missing);
		assert (!unknownGroup.has_value ());
		assert (unknownGroup.error ().find (missing) == std::string::npos);
		const auto groupOnly = ResolveWorkerCredentials ("", selfGroupName);
		assert (!groupOnly.has_value ());
		assert (!ResolveWorkerCredentials (std::string ("ro\0ot", 5), "").has_value ());
		assert (!ResolveWorkerCredentials (std::string ("ro\tot"), "").has_value ());
		assert (!ResolveWorkerCredentials (std::string (4096, 'a'), "").has_value ());
		assert (!ResolveWorkerCredentials (user, std::string (4096, 'a')).has_value ());
	}

	// A name that resolves to uid 0 must be refused; skip when the account
	// database does not expose a root name at all.
	{
		const struct passwd * superuser = ::getpwuid (0);
		if (superuser && superuser->pw_name && *superuser->pw_name)
		{
			const auto resolved = ResolveWorkerCredentials (superuser->pw_name, "");
			assert (!resolved.has_value ());
		}
	}

	// A group that resolves to gid 0 must be refused even for a non-root
	// user, and the diagnostic must not echo the group name.
	{
		const struct group * superuserGroup = ::getgrgid (0);
		if (superuserGroup && superuserGroup->gr_name && *superuserGroup->gr_name)
		{
			const std::string rootGroupName (superuserGroup->gr_name);
			const auto resolved = ResolveWorkerCredentials (user, rootGroupName);
			assert (!resolved.has_value ());
			assert (resolved.error ().find (rootGroupName) == std::string::npos);
		}
	}

	// The diagnostic carries the identity numbers and nothing else.
	{
		const WorkerCredentials credentials { true, 1234, 5678 };
		assert (DescribeWorkerCredentials (credentials) == "uid=1234 gid=5678");
	}

	// Parent authorization accepts only this unprivileged worker identity
	// or uid 0 (the delegating root core), never a foreign uid.
	{
		const uint32_t self = static_cast<uint32_t> (::geteuid ());
		assert (self != 0);
		assert (IsAllowedParentUid (self));
		assert (IsAllowedParentUid (0));
		const uint32_t foreign = self == std::numeric_limits<uint32_t>::max () ? 1 : self + 1;
		assert (!IsAllowedParentUid (foreign));
	}

	// A different identity cannot be adopted by an unprivileged process:
	// the setuid must fail and the drop must report it instead of
	// continuing.
	{
		const uint32_t foreignUid = static_cast<uint32_t> (::geteuid ()) + 1;
		if (foreignUid != 0)
		{
			const WorkerCredentials foreign { true, foreignUid, static_cast<uint32_t> (::getegid ()) };
			CheckCredentialDrop (foreign, false);
		}
	}

	// The drop verifies the real/effective ids and accepts an empty
	// supplementary set or only the primary group (as systemd User=
	// seeds). Any foreign supplementary group must fail closed, for a
	// configured identity and for the unconfigured daemon identity. Gid 0
	// is always refused.
	const bool currentSupplementaryAllowed
		= SupplementaryGroupsAllowed (static_cast<gid_t> (::getegid ()));
	const WorkerCredentials credentials { true, static_cast<uint32_t> (::geteuid ()),
		static_cast<uint32_t> (::getegid ()) };
	CheckCredentialDrop (credentials, currentSupplementaryAllowed);
	const WorkerCredentials unconfigured { false, static_cast<uint32_t> (::geteuid ()),
		static_cast<uint32_t> (::getegid ()) };
	CheckCredentialDrop (unconfigured, currentSupplementaryAllowed);
	const WorkerCredentials zeroGroupConfigured { true, static_cast<uint32_t> (::geteuid ()), 0 };
	CheckCredentialDrop (zeroGroupConfigured, false);
	const WorkerCredentials zeroGroupUnconfigured { false, static_cast<uint32_t> (::geteuid ()), 0 };
	CheckCredentialDrop (zeroGroupUnconfigured, false);

	// GetWorkerCredentials returns a value snapshot: a later Set must not
	// rewrite a retained snapshot, and const-reference binding extends the
	// temporary's lifetime safely.
	{
		SetWorkerCredentials (WorkerCredentials { true, 1234, 5678 });
		const auto & retainedReference = GetWorkerCredentials ();
		const auto heldSnapshot = GetWorkerCredentials ();
		SetWorkerCredentials (WorkerCredentials { true, 4321, 8765 });
		assert (retainedReference.configured && retainedReference.uid == 1234 && retainedReference.gid == 5678);
		assert (heldSnapshot.configured && heldSnapshot.uid == 1234 && heldSnapshot.gid == 5678);
		const auto replaced = GetWorkerCredentials ();
		assert (replaced.configured && replaced.uid == 4321 && replaced.gid == 8765);
	}
	return 0;
}

#endif
