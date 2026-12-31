/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */

#ifndef I2PD_TEST_CAPABILITY_SKIP_H
#define I2PD_TEST_CAPABILITY_SKIP_H

#include <cstdio>
#if defined(__unix__) || defined(__APPLE__)
#include <sys/types.h>
#include <unistd.h>
#endif

namespace i2p::test
{
/* Emit a static, non-secret reason before CTest's capability skip code. */
inline int SkipCapability (const char * reason)
{
	std::fputs ("SKIP: ", stderr);
	std::fputs (reason, stderr);
	std::fputc ('\n', stderr);
	return 77;
}

/*
 * Worker spawning rejects a root identity and any supplementary group
 * beyond the primary one. Test helpers that spawn a real worker must
 * skip on a runner whose group set does not satisfy that production
 * precondition instead of failing the handshake.
 */
inline bool CurrentIdentityAllowsWorkerSpawn ()
{
#if defined(__unix__) || defined(__APPLE__)
	if (::geteuid () == 0 || ::getegid () == 0) return false;
#if defined(__FreeBSD__)
	uid_t realUser = 0, effectiveUser = 0, savedUser = 0;
	gid_t realGroup = 0, effectiveGroup = 0, savedGroup = 0;
	if (::getresuid (&realUser, &effectiveUser, &savedUser) != 0 || realUser != effectiveUser
		|| savedUser != effectiveUser || effectiveUser != ::geteuid ())
		return false;
	if (::getresgid (&realGroup, &effectiveGroup, &savedGroup) != 0 || realGroup != effectiveGroup
		|| savedGroup != effectiveGroup || effectiveGroup != ::getegid ())
		return false;
#endif
	const int count = ::getgroups (0, nullptr);
	if (count < 0) return false;
	if (count == 0) return true;
	if (count > 64) return false;
	gid_t groups[64] { };
	if (::getgroups (count, groups) != count) return false;
	const auto primary = static_cast<gid_t> (::getegid ());
	for (int index = 0; index < count; ++index)
		if (groups[index] != primary) return false;
	return true;
#else
	return true;
#endif
}
}

#endif
