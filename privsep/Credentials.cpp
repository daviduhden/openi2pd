/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Credentials.
 *
 * Resolves the worker service identity once, before any sandbox is
 * installed, publishes it for the spawn helpers and drops to it in the
 * forked child. Only fixed, non-secret diagnostics leave this
 * translation unit: an account name, a password field, a home directory
 * or a group list is never echoed, formatted, logged or retained.
 *
 */

#include "Credentials.h"

#ifndef _WIN32

#include <array>
#include <cerrno>
#include <cstddef>
#include <grp.h>
#include <openssl/crypto.h>
#include "Modern.h"
#include <mutex>
#include <pwd.h>
#include <string_view>
#include <sys/types.h>
#include <unistd.h>

namespace i2p::privsep
{
namespace
{
	/*
	 * Account and group names are bounded well below any NSS record
	 * size. */
	constexpr size_t MAX_IDENTITY_NAME_SIZE = 256;
	/*
	 * Fixed NSS scratch buffer. The first attempt uses half of it and one
	 * ERANGE retry uses all of it, so a hostile or broken account database
	 * cannot make the lookup grow without a limit. The scratch copy can
	 * contain account fields (including a password field on some NSS
	 * backends), so it is wiped before the lookup returns even though
	 * only the numeric ids are retained.
	 */
	constexpr size_t LOOKUP_BUFFER_SIZE = 16384;

	/*
	 * Reject NUL, an embedded control character and an oversized name. A
	 * truncated account name would silently resolve to a different
	 * identity.
	 */
	bool IsValidIdentityName (std::string_view name)
	{
		if (name.empty () || name.size () >= MAX_IDENTITY_NAME_SIZE) return false;
		for (auto character : name)
		{
			const auto value = static_cast<unsigned char> (character);
			if (value == 0 || value < 0x20 || value == 0x7f) return false;
		}
		return true;
	}

	/*
	 * Run one bounded NSS lookup (getpwnam_r/getgrnam_r share this
	 * shape). The result is consumed before the scratch buffer is wiped,
	 * and the buffer never escapes to the caller.
	 */
	template <typename Lookup, typename Consume> int LookupBounded (Lookup && lookup, Consume && consume)
	{
		std::array<char, LOOKUP_BUFFER_SIZE> buffer { };
		auto wipe = i2p::modern::ScopeExit ([&] () noexcept
			{ OPENSSL_cleanse (buffer.data (), buffer.size ()); });
		int error = lookup (buffer.data (), buffer.size () / 2);
		if (error == ERANGE) error = lookup (buffer.data (), buffer.size ());
		if (error == 0) consume ();
		return error;
	}
}

i2p::expected<WorkerCredentials, std::string> ResolveWorkerCredentials (std::string_view user, std::string_view group)
{
	WorkerCredentials credentials;
	credentials.uid = static_cast<uint32_t> (::geteuid ());
	credentials.gid = static_cast<uint32_t> (::getegid ());
	credentials.configured = false;
	// No override: keep the effective identity of the daemon. Such a
	// daemon cannot raise or lower privilege and needs no account database
	// lookup.
	if (user.empty () && group.empty ()) return credentials;
	// A group without a user would change the group while keeping the
	// daemon's uid, which is never a coherent service identity.
	if (user.empty ()) return i2p::unexpected (std::string ("privsep.group requires privsep.user"));
	if (!IsValidIdentityName (user)) return i2p::unexpected (std::string ("privsep.user is not a valid account name"));
	if (!group.empty () && !IsValidIdentityName (group))
		return i2p::unexpected (std::string ("privsep.group is not a valid group name"));

	const std::string userName (user);
	struct passwd userEntry { };
	struct passwd * userResult = nullptr;
	bool userFound = false;
	uint32_t resolvedUid = 0;
	uint32_t resolvedGid = 0;
	const int userError = LookupBounded (
		[&] (char * buffer, size_t size)
		{
			userResult = nullptr;
			return ::getpwnam_r (userName.c_str (), &userEntry, buffer, size, &userResult);
		},
		[&] ()
		{
			userFound = userResult != nullptr;
			if (userFound)
			{
				resolvedUid = static_cast<uint32_t> (userEntry.pw_uid);
				resolvedGid = static_cast<uint32_t> (userEntry.pw_gid);
			}
		});
	if (userError != 0) return i2p::unexpected (std::string ("cannot resolve privsep.user"));
	if (!userFound) return i2p::unexpected (std::string ("privsep.user does not exist"));
	// A worker must never run with superuser authority: uid 0 or gid 0
	// would let a sandbox bypass become a full privilege compromise.
	if (resolvedUid == 0) return i2p::unexpected (std::string ("privsep.user must not be the superuser"));
	if (resolvedGid == 0)
		return i2p::unexpected (std::string ("privsep.user primary group must not be the superuser group"));
	credentials.uid = resolvedUid;
	credentials.gid = resolvedGid;

	if (!group.empty ())
	{
		const std::string groupName (group);
		struct group groupEntry { };
		struct group * groupResult = nullptr;
		bool groupFound = false;
		uint32_t resolvedGidExplicit = 0;
		const int groupError = LookupBounded (
			[&] (char * buffer, size_t size)
			{
				groupResult = nullptr;
				return ::getgrnam_r (groupName.c_str (), &groupEntry, buffer, size, &groupResult);
			},
			[&] ()
			{
				groupFound = groupResult != nullptr;
				if (groupFound) resolvedGidExplicit = static_cast<uint32_t> (groupEntry.gr_gid);
			});
		if (groupError != 0) return i2p::unexpected (std::string ("cannot resolve privsep.group"));
		if (!groupFound) return i2p::unexpected (std::string ("privsep.group does not exist"));
		if (resolvedGidExplicit == 0)
			return i2p::unexpected (std::string ("privsep.group must not be the superuser group"));
		credentials.gid = resolvedGidExplicit;
	}
	credentials.configured = true;
	return credentials;
}

namespace
{
	std::mutex g_CredentialsMutex;
	WorkerCredentials g_Credentials;
	bool g_CredentialsInitialized = false;
}

void SetWorkerCredentials (const WorkerCredentials & credentials)
{
	std::lock_guard lock (g_CredentialsMutex);
	g_Credentials = credentials;
	g_CredentialsInitialized = true;
}

WorkerCredentials GetWorkerCredentials ()
{
	// Return a value snapshot under the lock: no caller can retain a
	// reference into shared thread-local state that a later call would
	// overwrite, and concurrent Set cannot produce a torn read. Returning
	// by value stays source-compatible with callers that bind const auto &.
	std::lock_guard lock (g_CredentialsMutex);
	if (!g_CredentialsInitialized)
	{
		// Unconfigured default: the daemon's own effective identity. It is
		// sampled on first use so no static initializer calls geteuid().
		g_Credentials.configured = false;
		g_Credentials.uid = static_cast<uint32_t> (::geteuid ());
		g_Credentials.gid = static_cast<uint32_t> (::getegid ());
		g_CredentialsInitialized = true;
	}
	return g_Credentials;
}

uint32_t WorkerUid ()
{
	return GetWorkerCredentials ().uid;
}

bool IsAllowedParentUid (uint32_t peerUid)
{
	const uint32_t self = static_cast<uint32_t> (::geteuid ());
	if (peerUid == self) return true;
	// A root core that keeps its authority and delegates only the worker
	// role is a valid parent for an unprivileged worker.
	return self != 0 && peerUid == 0;
}

namespace
{
	/*
	 * systemd's User=/Group= can seed the primary group into the
	 * supplementary set. That duplicates the primary group and grants no
	 * additional filesystem authority, so accept an empty list or one
	 * containing only primaryGid; reject every foreign group. Fixed-size
	 * stack storage only: this runs in the forked child and must not
	 * allocate. A lookup failure or an oversized list fails closed.
	 */
	constexpr int MAX_INSPECTED_SUPPLEMENTARY_GROUPS = 64;

	bool SupplementaryGroupsMatchPrimary (gid_t primaryGid) noexcept
	{
		if (primaryGid == 0) return false;
		const int count = ::getgroups (0, nullptr);
		if (count == 0) return true;
		if (count < 0 || count > MAX_INSPECTED_SUPPLEMENTARY_GROUPS) return false;
		std::array<gid_t, MAX_INSPECTED_SUPPLEMENTARY_GROUPS> groups { };
		const int listed = ::getgroups (count, groups.data ());
		if (listed != count) return false;
		for (int index = 0; index < count; ++index)
			if (groups[index] != primaryGid) return false;
		return true;
	}
}

bool DropWorkerCredentialsInChild (const WorkerCredentials & credentials)
{
	// Never launch a worker with superuser authority, including a root
	// daemon with no configured identity.
	if (credentials.uid == 0 || credentials.gid == 0) return false;
	// An unconfigured identity keeps the daemon's effective uid/gid, but
	// a worker must still not inherit supplementary groups beyond that
	// primary group. Check this even when no privilege drop is needed.
	if (!credentials.configured)
		return SupplementaryGroupsMatchPrimary (static_cast<gid_t> (::getegid ()));
	// Already at the requested identity with only its primary group in
	// the supplementary set: there is nothing to drop. Both real and
	// effective ids must match; a saved/real identity difference is not
	// a complete drop. Skipping the calls keeps a worker that is already
	// past its pledge (the supervisor) working, because setgroups needs
	// superuser authority and, on OpenBSD, every one of these calls needs
	// the id promise.
	if (static_cast<uint32_t> (::getuid ()) == credentials.uid
		&& static_cast<uint32_t> (::geteuid ()) == credentials.uid
		&& static_cast<uint32_t> (::getgid ()) == credentials.gid
		&& static_cast<uint32_t> (::getegid ()) == credentials.gid
		&& SupplementaryGroupsMatchPrimary (static_cast<gid_t> (credentials.gid)))
		return true;
	// setgroups(2) is restricted to the superuser. A child that is already
	// unprivileged cannot clear supplementary groups; the verification
	// below still fails closed when any foreign group remains.
	if (::geteuid () == 0 && ::setgroups (0, nullptr) != 0) return false;
	// gid before uid: dropping the uid first would remove the authority
	// that the group change needs.
	if (::setgid (static_cast<gid_t> (credentials.gid)) != 0) return false;
	if (::setuid (static_cast<uid_t> (credentials.uid)) != 0) return false;
	if (static_cast<uint32_t> (::getuid ()) != credentials.uid) return false;
	if (static_cast<uint32_t> (::geteuid ()) != credentials.uid) return false;
	if (static_cast<uint32_t> (::getgid ()) != credentials.gid) return false;
	if (static_cast<uint32_t> (::getegid ()) != credentials.gid) return false;
	// Only an empty supplementary set or the primary group itself is
	// acceptable; a lookup failure or any foreign group is a mismatch.
	if (!SupplementaryGroupsMatchPrimary (static_cast<gid_t> (credentials.gid))) return false;
	return true;
}

std::string DescribeWorkerCredentials (const WorkerCredentials & credentials)
{
	// Identity numbers only: no name, no password field, no home directory
	// and no supplementary group list.
	return "uid=" + std::to_string (credentials.uid) + " gid=" + std::to_string (credentials.gid);
}
}

#else // _WIN32

#include <string_view>

namespace i2p::privsep
{
/*
 * Windows stub set. The Windows backend has no uid/gid worker identity:
 * a worker is proved by the named-pipe peer token, the spawn
 * PID/session and the WorkerHello nonce (see privsep/WindowsIpc.h).
 * Every function here therefore reports the absence of POSIX
 * credentials instead of a permissive default: `WorkerUid()` is 0 and
 * `DropWorkerCredentialsInChild()` is false, so callers that require a
 * real unprivileged identity (for example the storage clients) refuse
 * to start rather than run unseparated.
 */
i2p::expected<WorkerCredentials, std::string> ResolveWorkerCredentials (std::string_view, std::string_view)
{
	return i2p::unexpected (std::string ("worker credentials are not supported on this platform"));
}

void SetWorkerCredentials (const WorkerCredentials &) { }

WorkerCredentials GetWorkerCredentials ()
{
	return WorkerCredentials { };
}

uint32_t WorkerUid ()
{
	return 0;
}

bool IsAllowedParentUid (uint32_t)
{
	return false;
}

bool DropWorkerCredentialsInChild (const WorkerCredentials &)
{
	// There is no worker process to drop into on this platform.
	return false;
}

std::string DescribeWorkerCredentials (const WorkerCredentials &)
{
	return { };
}
}

#endif
