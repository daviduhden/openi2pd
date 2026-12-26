/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test data-storage client restart behaviour.
 *
 * Simulates worker death with a real child: the failing write is
 * reported and never replayed, the retry is scheduled by the injected
 * clock (250 ms then 500 ms), the replacement worker gets a new
 * generation, stale replies cannot be applied, and request-id exhaustion
 * is a Busy refusal that keeps the client usable. Skipped when the kernel
 * cannot provide the storage sandbox or the process is privileged.
 * Prepared for manual CI only.
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <stop_token>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "Base.h"
#include "privsep/DataStorage.h"
#include "privsep/LinuxSandbox.h"
#include "privsep/RunWorker.h"

using namespace i2p::privsep;
using i2p::data::StorageArtifact;

namespace
{
std::string Identity (uint8_t seed)
{
	std::array<uint8_t, 32> identity { };
	for (size_t i = 0; i < identity.size (); ++i) identity[i] = static_cast<uint8_t> (seed * 13 + i);
	return i2p::data::ByteStreamToBase64 (identity.data (), identity.size ());
}

std::vector<uint8_t> Bytes (uint8_t seed, size_t size)
{
	std::vector<uint8_t> bytes (size);
	for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t> (seed + i);
	return bytes;
}

bool ReadBack (const std::filesystem::path & path, std::vector<uint8_t> & bytes)
{
	std::ifstream input (path, std::ios::binary);
	if (!input) return false;
	bytes.assign (std::istreambuf_iterator<char> (input), std::istreambuf_iterator<char> ());
	return true;
}

#if defined(__linux__) && !defined(__ANDROID__)
/*
 * Observe SIGKILL completion without consuming child wait status.
 * Observe death within one second, then require one failed write.
 * Never mutate an unexpectedly live worker.
 */
bool WaitForFailure (DataStorageClient & client, StorageArtifact kind, std::string_view name)
{
	const long worker = client.WorkerPid ();
	if (worker <= 0) return false;
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (1);
	while (std::chrono::steady_clock::now () < deadline)
	{
		siginfo_t status { };
		if (::waitid (P_PID, static_cast<id_t> (worker), &status, WEXITED | WNOHANG | WNOWAIT) < 0)
		{
			if (errno == EINTR) continue;
			return false;
		}
		if (status.si_pid)
		{
			if (status.si_pid != worker || status.si_code != CLD_KILLED || status.si_status != SIGKILL) return false;
			return !client.Write (kind, name, Bytes (9, 8));
		}
		std::this_thread::sleep_until (
			std::min (deadline, std::chrono::steady_clock::now () + std::chrono::milliseconds (10)));
	}
	return false;
}
#endif
}

#include "privsep-test-executable.h"
#include "capability-skip.h"

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return 77;
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	const auto support = i2p::privsep::ProbeLinuxIsolation ();
	if (!support.filesystem || !support.seccompFilter) return 77;
	const auto root
		= std::filesystem::temp_directory_path () / ("openi2pd-data-client-" + std::to_string (::getpid ()));
	std::filesystem::create_directory (root);
	struct Cleanup
	{
		std::filesystem::path path;
		~Cleanup ()
		{
			std::error_code ec;
			std::filesystem::remove_all (path, ec);
		}
	} cleanup { root };

	auto now = std::chrono::steady_clock::now ();
	DataStorageClient client;
	client.SetClockForTesting ([&now] { return now; });
	std::string error;
	assert (client.Start (root, error));
	assert (client.Generation () == 1);
	assert (client.WorkerPid () > 0);

	const auto name = Identity (1);
	const auto path = root / ArtifactRelativePath (StorageArtifact::RouterInfoCache, name);
	const auto baseline = Bytes (1, 32);
	assert (client.Write (StorageArtifact::RouterInfoCache, name, baseline));
	assert (client.LastStatus () == DataStorageStatus::Ok);

	// The fixed private credential leaf round trips through the same
	// generation-fenced client and reports absence on removal.
	{
		const auto credentialName = i2p::data::I2P_CONTROL_CREDENTIAL_LEAF;
		const auto credential = Bytes (21, 180);
		assert (client.Write (StorageArtifact::I2PControlCredential, credentialName, credential));
		assert (client.LastStatus () == DataStorageStatus::Ok);
		std::array<char, i2p::data::I2P_CONTROL_CREDENTIAL_MAX> record {};
		assert (client.ReadPrivate (credentialName, record) == credential.size ());
		assert (std::string_view (record.data (), credential.size ())
			== std::string_view (reinterpret_cast<const char *> (credential.data ()), credential.size ()));
		assert (client.Remove (StorageArtifact::I2PControlCredential, credentialName));
		const auto marker = i2p::data::I2P_CONTROL_CREDENTIAL_ABSENT;
		assert (client.ReadPrivate (credentialName, record) == marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
	}

	// The fixed blind-cache leaf shares chunked framing and the same
	// generation-fenced client with a single absence marker.
	{
		const auto blindName = std::string (i2p::data::BLIND_CACHE_STORAGE_LEAF);
		const auto blind = Bytes (22, 20000);
		assert (client.Write (StorageArtifact::BlindCacheFile, blindName, blind));
		assert (client.LastStatus () == DataStorageStatus::Ok);
		std::vector<char> record (i2p::data::BLIND_CACHE_STORAGE_MAX);
		assert (client.ReadPrivate (blindName, std::span<char> (record)) == blind.size ());
		assert (std::equal (blind.begin (), blind.end (), record.begin (),
			[] (uint8_t left, char right)
			{ return left == static_cast<uint8_t> (right); }));
		assert (client.Remove (StorageArtifact::BlindCacheFile, blindName));
		const auto marker = i2p::data::BLIND_CACHE_STORAGE_ABSENT;
		assert (client.ReadPrivate (blindName, std::span<char> (record))
			== marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
	}

	// Sybil artifacts use chunked writes and the report lister shares
	// the same generation-fenced client.
	{
		const auto blocklistName = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF);
		const auto blocklistSelector = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR);
		const auto blocklist = Bytes (31, 70000);
		assert (client.Write (StorageArtifact::SybilBlocklist, blocklistName, blocklist));
		std::vector<char> blocklistRead (i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX);
		assert (client.ReadPrivate (blocklistSelector, std::span<char> (blocklistRead))
			== blocklist.size ());
		assert (std::equal (blocklist.begin (), blocklist.end (), blocklistRead.begin (),
			[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); }));
		assert (client.Remove (StorageArtifact::SybilBlocklist, blocklistName));
		const auto marker = i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT;
		assert (client.ReadPrivate (blocklistSelector, std::span<char> (blocklistRead))
			== marker.size ());
		assert (std::string_view (blocklistRead.data (), marker.size ()) == marker);

		const auto reportA = "sybil-2000.txt.gz";
		const auto reportB = "sybil-1000.txt.gz";
		assert (client.Write (StorageArtifact::SybilReport, reportA, Bytes (32, 96)));
		assert (client.Write (StorageArtifact::SybilReport, reportB, Bytes (33, 96)));
		std::vector<uint64_t> epochs;
		bool truncated = true;
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 2000, 1000 }) && !truncated);
		assert (client.Remove (StorageArtifact::SybilReport, reportB));
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 2000 }) && !truncated);
		std::stop_source cancelled;
		cancelled.request_stop ();
		epochs = { 5 };
		truncated = true;
		assert (!client.ListReports (epochs, truncated, cancelled.get_token ()));
		assert (epochs.empty () && !truncated);
		assert (client.LastStatus () == DataStorageStatus::Busy);
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 2000 }) && !truncated);
	}

	// Worker death: the in-flight write fails and is never replayed, so
	// the artifact still holds the last durable content.
	const long firstWorker = client.WorkerPid ();
	assert (firstWorker > 0);
	assert (::kill (static_cast<pid_t> (firstWorker), SIGKILL) == 0);
	assert (WaitForFailure (client, StorageArtifact::RouterInfoCache, name));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	{
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == baseline);
	}
	const auto firstFailure = now;
	assert (client.Generation () == 1);
	// Failed RPCs close authority without starting a new reap wait. The
	// retired child stays owned until restart or explicit Stop cleanup.
	assert (client.WorkerPid () == firstWorker);

	// Before the 250 ms backoff expires no replacement is spawned and the
	// refusal is Busy, not a silent success.
	now = firstFailure + std::chrono::milliseconds (100);
	std::array<char, 512> privateBytes;
	privateBytes.fill ('x');
	assert (!client.ReadPrivate ("lease-access", privateBytes));
	assert (std::ranges::all_of (privateBytes, [] (char byte) { return !byte; }));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	{
		std::vector<uint64_t> epochs { 5 };
		bool truncated = true;
		assert (!client.ListReports (epochs, truncated));
		assert (epochs.empty () && !truncated);
		assert (client.LastStatus () == DataStorageStatus::Busy);
	}
	assert (!client.Write (StorageArtifact::RouterInfoCache, name, Bytes (2, 16)));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	assert (client.Generation () == 1);
	assert (client.WorkerPid () == firstWorker);
	{
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == baseline);
	}

	// At the deadline the client respawns, reconfigures with generation 2
	// and serves the new request; the abandoned one is gone.
	now = firstFailure + std::chrono::milliseconds (250);
	const auto secondContent = Bytes (3, 24);
	assert (client.Write (StorageArtifact::RouterInfoCache, name, secondContent));
	assert (client.LastStatus () == DataStorageStatus::Ok);
	assert (client.Generation () == 2);
	assert (client.WorkerPid () > 0);
	{
		std::vector<uint64_t> epochs { 5 };
		bool truncated = true;
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 2000 }) && !truncated);
	}
	// Configure reaps the retired child before adopting a successor.
	errno = 0;
	assert (::waitpid (static_cast<pid_t> (firstWorker), nullptr, WNOHANG) == -1);
	assert (errno == ECHILD);
	{
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == secondContent);
	}

	// A second failure backs off twice as long: the retry is refused at
	// 250 ms and allowed at 500 ms, again with a new generation.
	const long secondWorker = client.WorkerPid ();
	assert (secondWorker > 0);
	assert (::kill (static_cast<pid_t> (secondWorker), SIGKILL) == 0);
	assert (WaitForFailure (client, StorageArtifact::RouterInfoCache, name));
	const auto secondFailure = now;
	now = secondFailure + std::chrono::milliseconds (250);
	assert (!client.Write (StorageArtifact::RouterInfoCache, name, Bytes (4, 16)));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	assert (client.Generation () == 2);
	now = secondFailure + std::chrono::milliseconds (500);
	assert (client.Write (StorageArtifact::RouterInfoCache, name, Bytes (5, 16)));
	assert (client.Generation () == 3);

	// Only an operation reply from one generation after a full stable
	// interval restores the minimum delay, never the replacement handshake.
	now += StorageClientRestart::STABLE_PERIOD;
	assert (client.Write (StorageArtifact::RouterInfoCache, name, Bytes (5, 16)));
	assert (::kill (static_cast<pid_t> (client.WorkerPid ()), SIGKILL) == 0);
	assert (WaitForFailure (client, StorageArtifact::RouterInfoCache, name));
	const auto stableFailure = now;
	now += std::chrono::milliseconds (249);
	assert (!client.Write (StorageArtifact::RouterInfoCache, name, Bytes (5, 16)));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	now = stableFailure + std::chrono::milliseconds (250);
	assert (client.Write (StorageArtifact::RouterInfoCache, name, Bytes (5, 16)));
	assert (client.Generation () == 4);

	// Pure correlation checks: replies from older workers/requests cannot
	// be applied to the current operation. Invalid live replies also retire
	// the channel; the compile-free authority contract pins that branch
	// because this fixture has no reply-injection seam.
	assert (IsCurrentDataStorageReply (3, 42, 3, 42));
	assert (!IsCurrentDataStorageReply (2, 42, 3, 42));
	assert (!IsCurrentDataStorageReply (3, 41, 3, 42));

	// Request-id exhaustion is a local Busy refusal: the client stays
	// usable
	// and a later request with an id the worker has not seen still
	// succeeds.
	client.SetRequestIdForTesting (std::numeric_limits<uint32_t>::max ());
	assert (!client.Write (StorageArtifact::RouterInfoCache, name, Bytes (6, 8)));
	assert (client.LastStatus () == DataStorageStatus::Busy);
	assert (client.WorkerPid () > 0);
	assert (client.Generation () == 4);
	client.SetRequestIdForTesting (100);
	const auto lastContent = Bytes (7, 12);
	assert (client.Write (StorageArtifact::RouterInfoCache, name, lastContent));
	assert (client.LastStatus () == DataStorageStatus::Ok);
	{
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == lastContent);
	}

	// A stopped client refuses without attempting to respawn.
	client.Stop ();
	const auto stoppedGeneration = client.Generation ();
	now += std::chrono::seconds (60);
	assert (!client.Write (StorageArtifact::RouterInfoCache, name, Bytes (8, 8)));
	assert (client.LastStatus () == DataStorageStatus::Rejected);
	{
		std::vector<uint64_t> epochs { 5 };
		bool truncated = true;
		assert (!client.ListReports (epochs, truncated));
		assert (epochs.empty () && !truncated);
		assert (client.LastStatus () == DataStorageStatus::Rejected);
	}
	assert (client.Generation () == stoppedGeneration);
	assert (client.WorkerPid () <= 0);

	// Explicit Stop also reaps retained authority without restarting.
	DataStorageClient retired;
	assert (retired.Start (root, error));
	const long retiredWorker = retired.WorkerPid ();
	assert (retiredWorker > 0);
	assert (::kill (static_cast<pid_t> (retiredWorker), SIGKILL) == 0);
	assert (WaitForFailure (retired, StorageArtifact::RouterInfoCache, name));
	assert (retired.WorkerPid () == retiredWorker);
	retired.Stop ();
	assert (retired.WorkerPid () <= 0);
	errno = 0;
	assert (::waitpid (static_cast<pid_t> (retiredWorker), nullptr, WNOHANG) == -1);
	assert (errno == ECHILD);
#endif
	return 0;
}
