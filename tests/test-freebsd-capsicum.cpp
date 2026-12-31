/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: native FreeBSD storage confinement and client regressions.
 */
#include "capability-skip.h"

#if defined(__FreeBSD__)
#include "TemporaryDirectory.h"
#include "privsep-test-executable.h"
#include "privsep/DataStorage.h"
#include "privsep/FreeBSDSandbox.h"
#include "privsep/RouterStorage.h"
#include "privsep/RunWorker.h"
#include "privsep/Worker.h"
#include "private-input-worker-fixture.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/capsicum.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <unistd.h>

namespace
{
using namespace i2p::privsep;
using i2p::data::RouterPersistentFile;
using i2p::data::StorageArtifact;

enum class Probe
{
	Normal,
	PathOnly,
	MissingCredentials,
	ReducedRoot,
	ReducedChannel,
	WrongChannelType,
	WritableRoot,
	RegularRoot
};

bool Denied (int result)
{
	return result == -1 && (errno == ECAPMODE || errno == ENOTCAPABLE);
}

bool CheckLeafRights ()
{
	constexpr auto name = "capsicum-probe";
	cap_rights_t rights { };
	// The inherited root directory has CAP_CREATE, but the new leaf must
	// be narrowed to sequential staging before any write.
	const int output = ::openat (4, name, FREEBSD_STORAGE_STAGE_FLAGS, 0600);
	if (output < 0 || !LimitFreeBSDStorageAccess (output, FreeBSDStorageAccess::StageFile)
		|| cap_rights_get (output, &rights)
		|| !cap_rights_is_set (&rights, CAP_WRITE, CAP_FSYNC, CAP_FSTAT) || cap_rights_is_set (&rights, CAP_SEEK)
		|| cap_rights_is_set (&rights, CAP_READ) || cap_rights_is_set (&rights, CAP_CREATE)
		|| ::write (output, "X", 1) != 1 || !Denied (::pwrite (output, "Y", 1, 0))
		|| !Denied (::ftruncate (output, 0)) || ::fsync (output) || ::close (output))
		return false;
	const int input = ::openat (4, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	char byte = 0;
	return LimitFreeBSDStorageAccess (input, FreeBSDStorageAccess::ReadFile) && cap_rights_get (input, &rights) == 0
		&& cap_rights_is_set (&rights, CAP_READ, CAP_FSTAT) && !cap_rights_is_set (&rights, CAP_WRITE)
		&& !cap_rights_is_set (&rights, CAP_LOOKUP) && ::read (input, &byte, 1) == 1 && byte == 'X'
		&& ::close (input) == 0 && ::unlinkat (4, name, 0) == 0;
}

// Each irreversible experiment has its own process. The parent retains
// the other endpoint, the private scratch tree and cleanup authority.
int ProbeInChild (int socket, int directory, WorkerRole role, Probe probe)
{
	const int ipc = ::fcntl (socket, F_DUPFD_CLOEXEC, 6);
	const int duplicate = ::fcntl (directory, F_DUPFD_CLOEXEC, 6);
	if (ipc < 0 || duplicate < 0 || ::dup2 (ipc, 3) < 0 || ::dup2 (duplicate, 4) < 0) return 1;
	if (VerifyFreeBSDStorageSandbox (role, 3, 4) || LimitFreeBSDStorageAccess (duplicate, FreeBSDStorageAccess::ReadFile))
		return 2;
	if (EnterFreeBSDStorageSandbox (WorkerRole::Network, 3, 4) || EnterFreeBSDStorageSandbox (role, 4, 3)
		|| EnterFreeBSDStorageSandbox (role, 3, -1))
		return 3;

	cap_rights_t rights { };
	if (probe == Probe::MissingCredentials)
		return EnterFreeBSDStorageSandbox (role, 3, 4) ? 21 : 0;
	if (probe == Probe::PathOnly)
	{
		const int path = ::openat (4, ".", O_DIRECTORY | O_PATH | O_CLOEXEC);
		if (path < 0 || ::dup2 (path, 4) < 0) return 18;
		return EnterFreeBSDStorageSandbox (role, 3, 4) ? 19 : 0;
	}
	if (probe == Probe::WrongChannelType)
	{
		int stream[2] { };
		if (::socketpair (AF_UNIX, SOCK_STREAM, 0, stream) != 0) return 22;
		if (stream[0] != 3 && ::dup2 (stream[0], 3) < 0) return 22;
		if (stream[0] != 3) ::close (stream[0]);
		::close (ipc);
		return EnterFreeBSDStorageSandbox (role, 3, 4) ? 23 : 0;
	}
	if (probe == Probe::RegularRoot)
	{
		const int regular = ::open ("/dev/null", O_RDONLY | O_CLOEXEC);
		if (regular < 0 || (regular != 4 && ::dup2 (regular, 4) < 0)) return 24;
		if (regular != 4) ::close (regular);
		return EnterFreeBSDStorageSandbox (role, 3, 4) ? 25 : 0;
	}
	if (probe == Probe::WritableRoot)
	{
		if (::fchmod (4, 0770) != 0) return 26;
		if (EnterFreeBSDStorageSandbox (role, 3, 4)) return 27;
		if (::fchmod (4, 0700) != 0) return 26;
		return 0;
	}
	if (probe != Probe::Normal)
	{
		// Leave the checks of descriptor type and ownership possible.
		// Applying the full policy must fail instead of recovering rights.
		if (probe == Probe::ReducedRoot)
			cap_rights_init (&rights, CAP_FCNTL, CAP_FSTATAT, CAP_READ);
		else
			cap_rights_init (&rights, CAP_GETPEERNAME, CAP_GETSOCKOPT, CAP_RECV, CAP_SEND);
		if (::cap_rights_limit (probe == Probe::ReducedRoot ? 4 : 3, &rights) != 0) return 4;
		return EnterFreeBSDStorageSandbox (role, 3, 4) ? 5 : 0;
	}

	if (!EnterFreeBSDStorageSandbox (role, 3, 4) || !VerifyFreeBSDStorageSandbox (role, 3, 4)) return 6;
	// Entering twice must fail closed: capability mode and the reduced
	// descriptor rights are irreversible.
	if (EnterFreeBSDStorageSandbox (role, 3, 4)) return 6;
	const bool data = role == WorkerRole::DataStorageInherited;
	if (VerifyFreeBSDStorageSandbox (data ? WorkerRole::RouterStorageInherited : WorkerRole::DataStorageInherited, 3, 4))
		return 7;
	for (int fd : { 0, 1, 2, ipc, duplicate })
		if (::fcntl (fd, F_GETFD) != -1 || errno != EBADF) return 8;
	if (cap_rights_get (3, &rights) || !cap_rights_is_set (&rights, CAP_EVENT, CAP_RECV, CAP_SEND)
		|| cap_rights_is_set (&rights, CAP_CONNECT) || cap_rights_is_set (&rights, CAP_GETSOCKOPT))
		return 9;
	int pending = 0;
	if (!Denied (::fcntl (3, F_GETFL)) || !Denied (::ioctl (3, FIONREAD, &pending))) return 10;
	if (!Denied (::open ("/", O_RDONLY | O_DIRECTORY)) || !Denied (::openat (4, "..", O_RDONLY | O_DIRECTORY))
		|| !Denied (::fchmod (4, 0700)))
		return 11;
	if (cap_rights_get (4, &rights) || cap_rights_is_set (&rights, CAP_FEXECVE) || cap_rights_is_set (&rights, CAP_SEEK)
		|| cap_rights_is_set (&rights, CAP_FTRUNCATE) || cap_rights_is_set (&rights, CAP_CONNECTAT)
		|| cap_rights_is_set (&rights, CAP_BINDAT) || cap_rights_is_set (&rights, CAP_MKDIRAT) != data
		|| cap_rights_is_set (&rights, CAP_LINKAT_SOURCE) != data
		|| cap_rights_is_set (&rights, CAP_LINKAT_TARGET) != data)
		return 12;

	// FreeBSD can create an unconnected socket in capability mode.
	// The relevant denials are global address binding and connection.
	const int network = ::socket (AF_INET, SOCK_DGRAM, 0);
	if (network < 0)
	{
		if (!Denied (network)) return 13;
	}
	else
	{
		sockaddr_in local { };
		local.sin_len = sizeof (local);
		local.sin_family = AF_INET;
		local.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
		if (!Denied (::bind (network, reinterpret_cast<sockaddr *> (&local), sizeof (local)))) return 14;
		local.sin_port = htons (9);
		if (!Denied (::connect (network, reinterpret_cast<sockaddr *> (&local), sizeof (local)))) return 15;
		::close (network);
	}
	if (LimitFreeBSDStorageAccess (3, FreeBSDStorageAccess::ReadDirectory)
		|| LimitFreeBSDStorageAccess (4, FreeBSDStorageAccess::ReadFile)
		|| LimitFreeBSDStorageAccess (-1, FreeBSDStorageAccess::ReadFile))
		return 16;
	const int subdirectory = ::openat (4, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (subdirectory < 0 || !LimitFreeBSDStorageAccess (subdirectory, FreeBSDStorageAccess::ReadDirectory))
		return 16;
	if (!Denied (::openat (subdirectory, "unexpected", O_WRONLY | O_CREAT | O_EXCL, 0600)))
		return 16;
	// A limited descriptor can never be widened back to directory
	// creation or replacement rights, and the failed attempt must leave
	// its existing rights untouched.
	if (LimitFreeBSDStorageAccess (subdirectory, FreeBSDStorageAccess::ReplaceInDirectory))
		return 16;
	if (!cap_rights_get (subdirectory, &rights) || !cap_rights_is_set (&rights, CAP_READ, CAP_FSTATAT)
		|| cap_rights_is_set (&rights, CAP_CREATE) || cap_rights_is_set (&rights, CAP_RENAMEAT_SOURCE))
		return 16;
	if (LimitFreeBSDStorageAccess (subdirectory, static_cast<FreeBSDStorageAccess> (255)))
		return 16;
	::close (subdirectory);
	// A fresh descriptor inherits the directory capability and can be
	// narrowed to the replacement operation.
	const int replacement = ::openat (4, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (replacement < 0
		|| !LimitFreeBSDStorageAccess (replacement, FreeBSDStorageAccess::ReplaceInDirectory)
		|| !cap_rights_get (replacement, &rights)
		|| !cap_rights_is_set (&rights, CAP_FSTATAT, CAP_CREATE, CAP_WRITE, CAP_FSYNC, CAP_UNLINKAT,
			CAP_RENAMEAT_SOURCE, CAP_RENAMEAT_TARGET)
		|| cap_rights_is_set (&rights, CAP_READ) || cap_rights_is_set (&rights, CAP_SEEK)
		|| cap_rights_is_set (&rights, CAP_FTRUNCATE))
		return 16;
	::close (replacement);
	if (data)
	{
		const int publishing = ::openat (4, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (publishing < 0 || !LimitFreeBSDStorageAccess (publishing, FreeBSDStorageAccess::PublishInDirectory)
			|| !cap_rights_get (publishing, &rights)
			|| !cap_rights_is_set (&rights, CAP_FSTATAT, CAP_CREATE, CAP_WRITE, CAP_FSYNC, CAP_UNLINKAT,
				CAP_LINKAT_SOURCE, CAP_LINKAT_TARGET)
			|| cap_rights_is_set (&rights, CAP_READ) || cap_rights_is_set (&rights, CAP_RENAMEAT_SOURCE))
			return 28;
		::close (publishing);
	}
	const int removing = ::openat (4, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (removing < 0 || !LimitFreeBSDStorageAccess (removing, FreeBSDStorageAccess::RemoveInDirectory)
		|| !cap_rights_get (removing, &rights)
		|| !cap_rights_is_set (&rights, CAP_FSTATAT, CAP_UNLINKAT, CAP_FSYNC)
		|| cap_rights_is_set (&rights, CAP_CREATE) || cap_rights_is_set (&rights, CAP_WRITE)
		|| cap_rights_is_set (&rights, CAP_READ))
		return 29;
	::close (removing);
	if (!CheckLeafRights ()) return 20;
	// The readiness check must notice a revoked right even in cap mode.
	cap_rights_init (&rights, CAP_READ, CAP_FSTATAT);
	if (::cap_rights_limit (4, &rights) || VerifyFreeBSDStorageSandbox (role, 3, 4)) return 17;
	return 0;
}

void ReapProbe (pid_t child)
{
	int status = 0;
	pid_t reaped;
	do reaped = ::waitpid (child, &status, 0);
	while (reaped < 0 && errno == EINTR);
	if (reaped == child && WIFEXITED (status) && WEXITSTATUS (status) != 0)
		std::fprintf (stderr, "FreeBSD storage probe failed at step %d\n", WEXITSTATUS (status));
	assert (reaped == child && WIFEXITED (status) && WEXITSTATUS (status) == 0);
}

void CheckSandbox (int root, WorkerRole role, Probe probe)
{
	int sockets[2] { };
	assert (::socketpair (AF_UNIX, SOCK_SEQPACKET, 0, sockets) == 0);
	const int persistent = probe == Probe::MissingCredentials ? 0 : 1;
	assert (!::setsockopt (sockets[1], SOL_LOCAL, LOCAL_CREDS_PERSISTENT, &persistent, sizeof (persistent)));
	const auto child = ::fork ();
	assert (child >= 0);
	if (!child) ::_exit (ProbeInChild (sockets[1], root, role, probe));
	::close (sockets[1]);
	ReapProbe (child);
	if (probe == Probe::WritableRoot) assert (::fchmod (root, 0700) == 0);
	::close (sockets[0]);
}

// Exercise both ends. The production sender must refuse locally, then a
// raw record must reach the worker to exercise its independent check.
void SendUnexpectedDescriptor (Channel & channel, const Message & message, int root)
{
	assert (!channel.SendWithFd (message, root, 0));
	auto bytes = Encode (message);
	assert (bytes);
	iovec payload { bytes->data (), bytes->size () };
	alignas (cmsghdr) char control[CMSG_SPACE (sizeof (root))] { };
	msghdr packet { };
	packet.msg_iov = &payload;
	packet.msg_iovlen = 1;
	packet.msg_control = control;
	packet.msg_controllen = sizeof (control);
	auto * header = CMSG_FIRSTHDR (&packet);
	assert (header);
	header->cmsg_level = SOL_SOCKET;
	header->cmsg_type = SCM_RIGHTS;
	header->cmsg_len = CMSG_LEN (sizeof (root));
	std::memcpy (CMSG_DATA (header), &root, sizeof (root));
	const auto sent = ::sendmsg (channel.Fd (), &packet, MSG_DONTWAIT | MSG_NOSIGNAL | MSG_EOR);
	assert (sent == static_cast<ssize_t> (bytes->size ()));
}

void RejectConfiguration (const std::filesystem::path & path, int root, bool extraDescriptor)
{
	struct stat status { };
	assert (::fstat (root, &status) == 0);
	auto worker = SpawnWorkerWithRoot ("data-storage-inherited", { }, root);
	assert (worker);
	const auto setup = EncodeConfigureDataStorage (path.string (), static_cast<uint64_t> (status.st_dev),
		static_cast<uint64_t> (status.st_ino) ^ (extraDescriptor ? 0U : 1U), 1);
	assert (setup);
	auto & channel = worker->ChannelFd ();
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	const Message configuration { MessageType::ConfigureDataStorage, 1, *setup };
	if (extraDescriptor)
		SendUnexpectedDescriptor (channel, configuration, root);
	else
		assert (channel.SendUntil (configuration, deadline));
	assert (!channel.ReceiveUntil (deadline));
	assert (worker->WaitForExitUntil (deadline));
	assert (std::filesystem::is_empty (path));
}

void RejectAfterConfiguration (const std::filesystem::path & path, int root, bool extraDescriptor)
{
	struct stat status { };
	assert (::fstat (root, &status) == 0);
	auto worker = SpawnWorkerWithRoot ("router-storage-inherited", { }, root);
	assert (worker);
	auto & channel = worker->ChannelFd ();
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	PayloadWriter setup;
	assert (setup.WritePath (path.string ()));
	setup.WriteU64BE (static_cast<uint64_t> (status.st_dev));
	setup.WriteU64BE (static_cast<uint64_t> (status.st_ino));
	assert (channel.SendUntil ({ MessageType::ConfigureRouterStorage, 1, setup.Data () }, deadline));
	auto ack = channel.ReceiveUntil (deadline);
	assert (ack && *ack && (**ack).type == MessageType::RouterStorageReply && (**ack).requestId == 1
		&& (**ack).payload == std::string (1, '\0'));
	assert (channel.SendUntil ({ MessageType::Ping, 2, { } }, deadline));
	auto pong = channel.ReceiveUntil (deadline);
	assert (pong && *pong && (**pong).type == MessageType::Pong && (**pong).requestId == 2);

	const Message ping { MessageType::Ping, 3, { } };
	if (extraDescriptor)
		SendUnexpectedDescriptor (channel, ping, root);
	else
	{
		// Inheriting the sender's open socket and UID does not grant a
		// second process permission to use this worker.
		const pid_t sender = ::fork ();
		assert (sender >= 0);
		if (!sender) ::_exit (channel.SendUntil (ping, deadline) ? 0 : 1);
		ReapProbe (sender);
	}
	assert (!channel.ReceiveUntil (deadline));
	assert (worker->WaitForExitUntil (deadline));
}

void RetireWorker (pid_t worker)
{
	// A diagnostic PID is insufficient authority to signal. This
	// fixture has no concurrent waiters. With default SIGCHLD behavior
	// even an exit between the two calls retains the child's PID.
	struct sigaction disposition { };
	assert (worker > 0 && ::sigaction (SIGCHLD, nullptr, &disposition) == 0);
	assert (disposition.sa_handler == SIG_DFL && !(disposition.sa_flags & SA_NOCLDWAIT));
	siginfo_t before { };
	int ownership;
	do ownership = ::waitid (P_PID, static_cast<id_t> (worker), &before, WEXITED | WNOHANG | WNOWAIT);
	while (ownership < 0 && errno == EINTR);
	assert (ownership == 0 && !before.si_pid);
	assert (::kill (worker, SIGKILL) == 0);
	// Observe exit without taking wait authority away from the client.
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (std::chrono::steady_clock::now () < deadline)
	{
		siginfo_t status { };
		if (::waitid (P_PID, static_cast<id_t> (worker), &status, WEXITED | WNOHANG | WNOWAIT) < 0)
		{
			assert (errno == EINTR);
			continue;
		}
		if (status.si_pid)
		{
			assert (status.si_pid == worker && status.si_code == CLD_KILLED && status.si_status == SIGKILL);
			return;
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (10));
	}
	assert (false && "storage worker exit deadline exceeded");
}

void ExerciseClients (const std::filesystem::path & root)
{
	std::string error;
	auto now = std::chrono::steady_clock::now ();
	RouterStorageClient router;
	DataStorageClient artifacts;
	artifacts.SetClockForTesting ([&now] { return now; });
	assert (::chmod (root.c_str (), 0770) == 0);
	assert (!router.Start (root, error) && !artifacts.Start (root, error));
	assert (::chmod (root.c_str (), 0700) == 0);
	assert (router.Start (root, error) && router.WorkerPid () > 0);
	assert (artifacts.Start (root, error) && artifacts.WorkerPid () > 0 && artifacts.Generation () == 1);
	assert (router.WorkerPid () != artifacts.WorkerPid ());
	// Includes class 15. A missing shard or leaf returns PP00, while
	// unsafe directories and a marker stored on disk are rejected.
	ExercisePrivateInputs (artifacts, root);

	// Exercise full-size records in both directions, including replacement
	// of an existing target and directory synchronization.
	constexpr auto file = RouterPersistentFile::RouterInfo;
	std::vector<uint8_t> bytes (MAX_ROUTER_STORAGE_FILE_SIZE, 42);
	assert (router.Write (file, bytes));
	bytes.front () = 17;
	assert (router.Write (file, bytes));
	std::vector<uint8_t> read (bytes.size ());
	assert (router.Read (file, read) == bytes.size () && read == bytes);
	bytes.push_back (0);
	assert (!router.Write (file, bytes));
	const auto outside = root.parent_path () / "outside";
	std::filesystem::create_symlink (outside, root / "router.keys");
	assert (!router.Write (RouterPersistentFile::RouterKeys, read));
	assert (!std::filesystem::exists (outside));

	const std::array<uint8_t, 64> record { 9, 3, 7 };
	const auto profile = std::string (43, 'A') + '=';
	assert (artifacts.Write (StorageArtifact::PeerProfile, profile, record));
	assert (artifacts.Remove (StorageArtifact::PeerProfile, profile));
	const auto name = std::string (52, 'a') + ".4";
	const auto selector = "destinations/" + name + ".dat";
	assert (artifacts.Write (StorageArtifact::DestinationKeys, name, record));
	assert (!artifacts.Write (StorageArtifact::DestinationKeys, name, record));
	std::array<char, i2p::data::DESTINATION_KEY_LIMIT> output { };
	assert (artifacts.ReadPrivate (selector, output) == record.size ());
	assert (std::equal (record.begin (), record.end (), output.begin ()));
	assert (artifacts.Remove (StorageArtifact::DestinationKeys, name));

	const auto report = i2p::data::FormatSybilStorageReportName (23);
	assert (artifacts.Write (StorageArtifact::SybilReport, report, bytes));
	std::vector<uint64_t> epochs;
	bool truncated = true;
	assert (artifacts.ListReports (epochs, truncated) && !truncated && epochs == std::vector<uint64_t> { 23 });
	assert (artifacts.Remove (StorageArtifact::SybilReport, report));
	assert (artifacts.Write (StorageArtifact::NetworkPlan, "network-plan-v1", record));
	assert (artifacts.Remove (StorageArtifact::NetworkPlan, "network-plan-v1"));

	// A replacement worker must inherit the same directory object even
	// when the configured pathname now leads to a different directory.
	const auto held = root.parent_path () / "held-root";
	std::filesystem::rename (root, held);
	assert (std::filesystem::create_directory (root, held));
	const auto firstWorker = static_cast<pid_t> (artifacts.WorkerPid ());
	RetireWorker (firstWorker);
	assert (!artifacts.Write (StorageArtifact::PeerProfile, profile, record));
	assert (artifacts.LastStatus () == DataStorageStatus::Busy);
	const auto profileInput = "pp-" + profile;
	output.fill ('x');
	assert (!artifacts.ReadPrivate (profileInput, output));
	assert (std::ranges::all_of (output, [] (char byte) { return byte == 0; }));
	assert (artifacts.Generation () == 1 && artifacts.WorkerPid () == firstWorker);
	now += StorageClientRestart::MIN_BACKOFF;
	const auto absent = i2p::data::PROFILE_CACHE_ABSENT;
	assert (artifacts.ReadPrivate (profileInput, output) == absent.size ());
	assert (std::string_view (output.data (), absent.size ()) == absent);
	assert (artifacts.Generation () == 2 && artifacts.WorkerPid () > 0);
	assert (artifacts.Write (StorageArtifact::PeerProfile, profile, record));
	assert (std::filesystem::exists (held / ArtifactRelativePath (StorageArtifact::PeerProfile, profile)));
	assert (std::filesystem::is_empty (root));
	artifacts.Stop ();
	router.Stop ();
	assert (artifacts.WorkerPid () < 0 && router.WorkerPid () < 0);
	assert (!artifacts.Remove (StorageArtifact::PeerProfile, profile));
	assert (!router.Write (file, record));
	assert (std::filesystem::is_empty (root));
}
}

int main (int argc, char ** argv)
{
	using i2p::privsep::WorkerRole;
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("storage workers require a non-root identity with only the primary group");

	i2p::privsep::PinTestExecutable (argv[0]);
	const i2p::test::TemporaryDirectory temporary;
	const auto root = temporary.CreateWorkerRoot ();
	const int directory = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	assert (directory >= 0);
	for (auto role : { WorkerRole::RouterStorageInherited, WorkerRole::DataStorageInherited })
		for (auto probe : { Probe::Normal, Probe::PathOnly, Probe::MissingCredentials, Probe::ReducedRoot,
				 Probe::ReducedChannel, Probe::WrongChannelType, Probe::WritableRoot, Probe::RegularRoot })
			CheckSandbox (directory, role, probe);
	for (const bool extraDescriptor : { false, true })
	{
		RejectConfiguration (root, directory, extraDescriptor);
		RejectAfterConfiguration (root, directory, extraDescriptor);
	}
	assert (::close (directory) == 0);
	ExerciseClients (root);
	return 0;
}
#else
int main ()
{
	return i2p::test::SkipCapability ("requires FreeBSD Capsicum");
}
#endif
