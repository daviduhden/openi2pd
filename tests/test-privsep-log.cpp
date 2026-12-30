/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep log.
 *
 * Exercises the isolated log worker: bounded text sanitization,
 * descriptor-based configuration with exactly one regular file,
 * malformed records, level bounds and bounded child shutdown.
 *
 */

#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#ifdef __linux__
#include <dirent.h>
#include <sys/syscall.h>
#endif

#include "privsep/Channel.h"
#include "privsep/LogWorker.h"
#include "privsep/Protocol.h"
#include "privsep/Worker.h"

using namespace i2p::privsep;

namespace
{
std::string LogConfig (bool useSyslog, std::string_view path, std::string_view tag)
{
	auto encoded = EncodeLogConfig (useSyslog, path, tag);
	assert (encoded.has_value ());
	return *encoded;
}
bool WaitForExit (pid_t pid, int & status, int timeoutMs)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeoutMs);
	while (std::chrono::steady_clock::now () < deadline)
	{
		const pid_t result = waitpid (pid, &status, WNOHANG);
		if (result == pid) return true;
		if (result < 0 && errno == EINTR) continue;
		if (result < 0) return false;
		std::this_thread::sleep_for (std::chrono::milliseconds (10));
	}
	kill (pid, SIGKILL);
	waitpid (pid, &status, 0);
	return false;
}

/*
	 * Fork one worker, run the parent-side exchange and wait for exit. The
	 * worker is a plain fork of the test process so the credential check
	 * is exercised for the current uid (cross-uid rejection needs root).
	 */
template <typename Exchange>
void RunScenario (Exchange exchange, int expectedExit, [[maybe_unused]] bool postSandboxFd = false)
{
	auto pair = Channel::CreatePair ();
	assert (pair.has_value ());
	pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		pair->first.Close ();
		// _exit avoids running the pair destructor after RunLogWorker has
		// already closed the adopted descriptor.
		_exit (RunLogWorker (pair->second.Fd ()));
	}
	pair->second.Close ();
	exchange (pair->first);
	pair->first.Close ();

	int status = 0;
	assert (WaitForExit (pid, status, 5000));
	if (WIFEXITED (status))
	{
		assert (WEXITSTATUS (status) == expectedExit);
		return;
	}
	// OpenBSD can enforce the missing recvfd promise in the kernel.
	// Only the case sending a descriptor after pledge admits this exit.
#ifdef __OpenBSD__
	assert (postSandboxFd && WIFSIGNALED (status) && WTERMSIG (status) == SIGABRT);
#else
	assert (false);
#endif
}

std::string ReadFile (const std::string & path)
{
	std::ifstream file (path);
	return std::string (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ());
}

int CountChar (const std::string & text, char needle)
{
	int count = 0;
	for (char ch : text)
		if (ch == needle) ++count;
	return count;
}

bool WaitForFile (const std::string & path, int timeoutMs)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeoutMs);
	while (std::chrono::steady_clock::now () < deadline)
	{
		struct stat info { };
		if (stat (path.c_str (), &info) == 0) return true;
		std::this_thread::sleep_for (std::chrono::milliseconds (10));
	}
	return false;
}

bool WaitForContent (const std::string & path, const std::string & needle, int timeoutMs)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeoutMs);
	while (std::chrono::steady_clock::now () < deadline)
	{
		if (ReadFile (path).find (needle) != std::string::npos) return true;
		std::this_thread::sleep_for (std::chrono::milliseconds (10));
	}
	return false;
}

int OpenLogDescriptor (const std::string & path)
{
	const int fd = open (path.c_str (), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	assert (fd >= 0);
	return fd;
}

#ifdef __linux__
/*
 * Count descriptors owned by this process. The directory descriptor
 * used for the scan is included in every measurement. Returns -1
 * without /proc so a non-procfs Linux build skips the comparison
 * instead of failing.
 */
int CountOpenFds ()
{
	DIR * dir = opendir ("/proc/self/fd");
	if (!dir) return -1;
	int count = 0;
	while (struct dirent * entry = readdir (dir))
	{
		if (entry->d_name[0] != '.') ++count;
	}
	closedir (dir);
	return count;
}
#endif

void TestLogTextSanitization ()
{
	std::string text = "line1\nline2\r";
	text.push_back ('\x1b');
	text += "\ttab";
	text.push_back ('\0');
	text += "nul";

	const std::string sanitized = SanitizeLogText (text);
	assert (sanitized.size () == text.size ());
	assert (sanitized.find ('\n') == std::string::npos);
	assert (sanitized.find ('\r') == std::string::npos);
	assert (sanitized.find ('\x1b') == std::string::npos);
	assert (sanitized.find ('\0') == std::string::npos);
	assert (sanitized.find ('\t') != std::string::npos);

	// The same bound is applied before the text reaches a file or syslog.
	const std::string oversized (MAX_TEXT_SIZE * 2, 'a');
	assert (SanitizeLogText (oversized).size () == MAX_TEXT_SIZE);
}

/*
 * The sanitizer matrix: UTF-8 awareness, C1 neutralization and the
 * bound.
 */
void TestLogSanitizerMatrix ()
{
	// C0 controls other than tab, DEL and NUL are neutralized one for one.
	std::string controls = "a\tb\nc\rd";
	controls.push_back ('\x1b');
	controls.push_back ('\x7f');
	controls.push_back ('\0');
	const std::string sanitized = SanitizeLogText (controls);
	assert (sanitized.size () == controls.size ());
	assert (sanitized.find ('\n') == std::string::npos);
	assert (sanitized.find ('\r') == std::string::npos);
	assert (sanitized.find ('\x1b') == std::string::npos);
	assert (sanitized.find ('\x7f') == std::string::npos);
	assert (sanitized.find ('\0') == std::string::npos);
	assert (sanitized[0] == 'a');
	assert (sanitized[1] == '\t');
	assert (sanitized[2] == 'b');

	// The single-byte C1 CSI (0x9B) is not valid UTF-8 and must not
	// survive.
	std::string csi;
	csi.push_back ('\x9b');
	csi += "[31mred";
	const std::string csiSanitized = SanitizeLogText (csi);
	assert (csiSanitized.find ('\x9b') == std::string::npos);
	assert (csiSanitized == "?[31mred");

	// U+009B (bytes C2 9B) is the encoded C1 CSI. The whole sequence
	// becomes
	// one space so the output stays valid UTF-8 and no sequence is split.
	const std::string encodedCsi = "\xC2\x9B"
								   "[31mred";
	const std::string encodedSanitized = SanitizeLogText (encodedCsi);
	assert (encodedSanitized == " [31mred");
	assert (encodedSanitized.size () == encodedCsi.size () - 1);

	// Valid multi-byte text survives byte for byte.
	const std::string valid = "h\xC3\xA9llo \xF0\x9F\x98\x80";
	assert (SanitizeLogText (valid) == valid);

	// Invalid UTF-8 becomes one replacement byte per offending byte and is
	// never copied as a partial sequence.
	assert (SanitizeLogText ("a\xE2\x82") == "a??"); // truncated 3-byte sequence
	assert (SanitizeLogText ("a\xC0\x80") == "a??"); // overlong encoding
	assert (SanitizeLogText ("a\xED\xA0\x80") == "a???"); // surrogate
	assert (SanitizeLogText ("a\xF0\x9F\x98") == "a???"); // truncated 4-byte sequence

	// Cutting at the bound happens on a sequence boundary and is marked,
	// with the marker inside the bound.
	const std::string oversized = std::string (MAX_TEXT_SIZE, 'a') + "\xF0\x9F\x98\x80";
	const std::string truncated = SanitizeLogText (oversized);
	assert (truncated.size () == MAX_TEXT_SIZE);
	assert (truncated.ends_with (LOG_TRUNCATION_MARKER));
	assert (truncated.find (static_cast<char> ('\xF0')) == std::string::npos);

	// A sequence straddling the bound is dropped rather than split.
	const std::string straddling = std::string (MAX_TEXT_SIZE - 1, 'a') + "\xC3\xA9";
	const std::string straddled = SanitizeLogText (straddling);
	assert (straddled.size () == MAX_TEXT_SIZE);
	assert (straddled.ends_with (LOG_TRUNCATION_MARKER));
	assert (straddled.find (static_cast<char> ('\xC3')) == std::string::npos);

	// Reserve space for the marker only on overflow. When inserting
	// the marker, rewind past an entire scalar at the new boundary.
	const auto exact = std::string (MAX_TEXT_SIZE - 2, 'x') + "\xC3\xA9";
	assert (SanitizeLogText (exact) == exact);
	const std::string prefix (MAX_TEXT_SIZE - LOG_TRUNCATION_MARKER.size () - 1, 'x');
	const auto clipped = SanitizeLogText (prefix + "\xC3\xA9" + std::string (32, 'y'));
	assert (clipped == prefix + std::string (LOG_TRUNCATION_MARKER));

	// Short text is never marked.
	assert (SanitizeLogText ("short").find (LOG_TRUNCATION_MARKER) == std::string::npos);
}

/*
 * The compiled-in sensitive-key list and its bounded, exact
 * redaction.
 */
void TestLogRedaction ()
{
	assert (RedactLogSecrets ("password=hunter2") == "password=<redacted>");
	assert (RedactLogSecrets ("password = hunter2") == "password = <redacted>");
	assert (RedactLogSecrets ("Password:Hunter2") == "Password:<redacted>");
	assert (RedactLogSecrets ("TOKEN=abc") == "TOKEN=<redacted>");
	assert (RedactLogSecrets ("secret=\"a b\"") == "secret=<redacted>");
	assert (RedactLogSecrets (R"({"Token": "a\" b", "id": 7})") == R"({"Token": <redacted>, "id": 7})");
	assert (RedactLogSecrets (R"('secret'='a\' b' next=1)") == "'secret'=<redacted> next=1");
	assert (RedactLogSecrets (R"("password"="a\\" next=1)") == R"("password"=<redacted> next=1)");
	assert (RedactLogSecrets (R"(token="a\" without closing quote)") == "token=<redacted>");
	assert (RedactLogSecrets ("privateKey: abc123;next=1") == "privateKey: <redacted>;next=1");
	assert (RedactLogSecrets ("private key=abc") == "private key=<redacted>");
	assert (RedactLogSecrets ("private_key=abc api-key=def") == "private_key=<redacted> api-key=<redacted>");
	assert (RedactLogSecrets ("Authorization: Bearer synthetic") == "Authorization: <redacted>");
	assert (RedactLogSecrets ("Set-Cookie: id=a; second=b") == "Set-Cookie: <redacted>");
	assert (SanitizeLogText ("safe\xE2\x80\xA8" "next") == "safe next");
	assert (RedactLogSecrets ("passphrase=topsecret rest") == "passphrase=<redacted> rest");
	assert (RedactLogSecrets (R"({"auth_token":"first", "id":1})") == R"({"auth_token":<redacted>, "id":1})");
	assert (RedactLogSecrets (R"({"Proxy-Authorization":"Basic first", "id":1})")
		== R"({"Proxy-Authorization":<redacted>)");
	assert (RedactLogSecrets (R"(token=one\ two left=1)") == "token=<redacted> left=1");
	assert (RedactLogSecrets (R"(token="one"suffix item=1)") == "token=<redacted> item=1");
	assert (RedactLogSecrets (R"(secret=["first","second"] item=1)") == "secret=<redacted>");
	assert (RedactLogSecrets (R"(secret={"nested":"first"} item=1)") == "secret=<redacted>");
	assert (RedactLogSecrets ("password=first\r\nitem=1") == "password=<redacted>\r\nitem=1");
	assert (RedactLogSecrets ("apiKey=a accessToken=b refreshToken=c psk=d passwd=e")
		== "apiKey=<redacted> accessToken=<redacted> refreshToken=<redacted> psk=<redacted> passwd=<redacted>");
	assert (SanitizeLogText (RedactLogSecrets ("psk\xC2\x9B=\xEF\xBB\xBF value")) == "psk =  <redacted>");
	assert (SanitizeLogText (RedactLogSecrets ("psk=\xFF value")) == "psk=? <redacted>");
	const auto cut = RedactLogSecrets ("password=" + std::string (MAX_TEXT_SIZE * 2, 'x'));
	assert (cut == "password=<redacted>...[truncated]" && RedactLogSecrets (cut) == cut);

	// Non-secret text is never touched.
	for (const std::string_view plain : { "user=david tokens=5 passwordless=1", "path=/var/lib/i2pd/router.info",
			 "assertion failed: value=3", "key exchange started" })
	{
		assert (RedactLogSecrets (plain) == plain);
	}

	// A key inside a longer identifier is not a key, but a separated
	// prefix is.
	assert (RedactLogSecrets ("sessiontoken=abc") == "sessiontoken=abc");
	assert (RedactLogSecrets ("auth_token=abc") == "auth_token=<redacted>");
	assert (RedactLogSecrets ("client_secret:abc") == "client_secret:<redacted>");

	// Multiple pairs in one line are all redacted.
	assert (RedactLogSecrets ("password=a token=b") == "password=<redacted> token=<redacted>");

	// The pass is capped, so hostile input cannot make it expensive.
	std::string many;
	for (size_t index = 0; index < MAX_LOG_REDACTIONS * 4; ++index) many += "token=x ";
	const std::string capped = RedactLogSecrets (many);
	size_t redactions = 0;
	for (size_t offset = capped.find (LOG_REDACTED_VALUE); offset != std::string::npos;
		offset = capped.find (LOG_REDACTED_VALUE, offset + LOG_REDACTED_VALUE.size ()))
	{
		++redactions;
	}
	assert (redactions == MAX_LOG_REDACTIONS);
	assert (capped.find ("token=x") == std::string::npos);
	assert (capped.ends_with (LOG_TRUNCATION_MARKER));
	assert (RedactLogSecrets (capped) == capped);
}

/*
 * The file-sink byte budget decision, independent of the 64 MiB
 * default.
 */
void TestLogSinkBudget ()
{
	const std::string maximumPath (MAX_PATH_SIZE - 5, 'x');
	assert (IsValidRotatingLog (false, maximumPath));
	assert (!IsValidRotatingLog (false, maximumPath + "x"));
	assert (!IsValidRotatingLog (false, ""));
	assert (!IsValidRotatingLog (true, maximumPath));
	assert (MAX_LOG_SINK_BYTES == 64u * 1024u * 1024u);
	assert (FitsLogSinkBudget (0, 10, 100));
	assert (FitsLogSinkBudget (90, 10, 100));
	assert (!FitsLogSinkBudget (91, 10, 100));
	assert (!FitsLogSinkBudget (100, 1, 100));
	assert (!FitsLogSinkBudget (101, 0, 100));
	assert (FitsLogSinkBudget (0, 0, 0));
	// A budget that is already exceeded never accepts another record.
	assert (!FitsLogSinkBudget (MAX_LOG_SINK_BYTES, 1));
	assert (FitsLogSinkBudget (MAX_LOG_SINK_BYTES - 1, 1));
}

/*
 * A log peer that pauses after configuration until the parent releases
 * the drain. Once released it consumes every queued record, so socket
 * readiness thresholds do not depend on per-record scheduling delays.
 */
void RunSlowLogPeer (int fd, int drainControl)
{
	Channel channel = Channel::Adopt (fd);
	auto configure = channel.Receive (2000);
	if (!configure || !*configure) _exit (1);
	auto ping = channel.Receive (2000);
	if (!ping || !*ping) _exit (1);
	if (!channel.Send (Message { MessageType::Pong, (**ping).requestId, { } })) _exit (1);
	char command = 0;
	ssize_t received;
	do received = read (drainControl, &command, 1);
	while (received < 0 && errno == EINTR);
	close (drainControl);
	if (received != 1 || command != 'd') _exit (1);
	while (true)
	{
		auto record = channel.Receive (2000);
		if (!record) _exit (0);
		if (!*record) continue;
		if ((**record).type == MessageType::Shutdown) _exit (0);
	}
}

void TestBoundedChildStop ()
{
	// A child that ignores SIGTERM must not make the production wait
	// helper perform an unbounded waitpid. The helper is header-inline so
	// this test exercises the production absolute-deadline reap logic
	// without linking the daemon-only Worker.cpp.
	{
		pid_t pid = fork ();
		assert (pid >= 0);
		if (pid == 0)
		{
			std::signal (SIGTERM, SIG_IGN);
			for (;;) pause ();
		}

		const auto started = std::chrono::steady_clock::now ();
		int pidFd = -1;
#if defined(__linux__) && defined(SYS_pidfd_open)
		pidFd = static_cast<int> (syscall (SYS_pidfd_open, pid, 0));
#endif
		assert (!WaitForChildExitBounded (pid, pidFd, 100));
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (elapsed < std::chrono::seconds (3));

		kill (pid, SIGKILL);
		assert (WaitForChildExitBounded (pid, pidFd, 2000));
		if (pidFd >= 0) close (pidFd);
		assert (kill (pid, 0) == -1);
		assert (errno == ESRCH);
	}

	// The fast path must reap an already-exited child without sleeping for
	// the full timeout.
	{
		pid_t pid = fork ();
		assert (pid >= 0);
		if (pid == 0) _exit (0);

		const auto started = std::chrono::steady_clock::now ();
		assert (WaitForChildExitBounded (pid, -1, 2000));
		const auto elapsed = std::chrono::steady_clock::now () - started;
		assert (elapsed < std::chrono::seconds (2));
		assert (kill (pid, 0) == -1);
		assert (errno == ESRCH);
	}
}

void TestLogWireRedaction ()
{
	const std::string exact (MAX_TEXT_SIZE, 'x');
	auto pair = Channel::CreatePair ();
	assert (pair);
	LogSink sink (std::move (pair->first));
	std::thread peer ([&]
	{
		auto configure = pair->second.Receive (2000);
		assert (configure && *configure && (**configure).type == MessageType::ConfigureLog);
		auto ping = pair->second.Receive (2000);
		assert (ping && *ping && (**ping).type == MessageType::Ping);
		assert (pair->second.Send ({ MessageType::Pong, (**ping).requestId, { } }));
		auto record = pair->second.Receive (2000);
		assert (record && *record && (**record).type == MessageType::LogRecord);
		auto decoded = DecodeLogRecord ((**record).payload);
		assert (decoded && std::get<2> (*decoded) == R"({"Token": <redacted>} next)");
		for (const auto & expected : { exact, std::string ("password=<redacted>...[truncated]") })
		{
			auto next = pair->second.Receive (2000);
			assert (next && *next && (**next).type == MessageType::LogRecord && !(**next).requestId);
			auto parsed = DecodeLogRecord ((**next).payload);
			assert (parsed && std::get<2> (*parsed) == expected);
		}
		auto stop = pair->second.Receive (2000);
		assert (stop && *stop && (**stop).type == MessageType::Shutdown);
	});
	assert (sink.ConfigureProxy (true, "", "test"));
	assert (!sink.Write (6, 1, "invalid level"));
	assert (sink.Write (4, 1, R"({"Token": "a\" b"})" "\nnext") == 3);
	assert (sink.Write (4, 2, exact) == 3);
	assert (sink.Write (4, 3, "password=" + exact) == 3);
	assert (sink.Shutdown () && sink.Shutdown ());
	peer.join ();
	assert (!sink.Write (4, 4, "closed"));
	assert (!sink.IsOpen () && sink.IsShutdown () && sink.DroppedCount () == 2 && !sink.GetWorkerDroppedCount ());
}

void TestLogReplacement ()
{
	auto original = Channel::CreatePair ();
	auto candidate = Channel::CreatePair ();
	assert (original && candidate);
	LogSink sink (std::move (original->first));
	auto probe = [] (Channel & peer)
	{
		const auto setup = peer.Receive (3000);
		assert (setup && *setup && (**setup).type == MessageType::ConfigureLog);
		const auto ping = peer.Receive (3000);
		assert (ping && *ping && (**ping).type == MessageType::Ping);
		return (**ping).requestId;
	};
	auto configure = std::async (std::launch::async, [&] { return sink.ConfigureProxy (true, "", "test"); });
	const auto firstId = probe (original->second);
	assert (original->second.Send ({ MessageType::Pong, firstId, { } }));
	assert (configure.get ());

	// A send-only record must not cross the replacement handshake.
	// Status and drop counters stay readable while Pong is outstanding.
	auto replacing = std::async (std::launch::async, [&] { return sink.ReattachProxy (std::move (candidate->first)); });
	const auto secondId = probe (candidate->second);
	assert (secondId > firstId && sink.IsOpen ());
	assert (!sink.Write (4, 1, "during replacement"));
	assert (sink.DroppedCount () == 1 && !sink.GetWorkerDroppedCount ());
	auto pending = original->second.Receive (0);
	assert (pending && !*pending);
	assert (candidate->second.Send ({ MessageType::Pong, secondId, { } }));
	assert (replacing.get ());
	assert (sink.Write (4, 2, "current") == 3);
	auto record = candidate->second.Receive (3000);
	assert (record && *record && (**record).type == MessageType::LogRecord);
	const auto parsed = DecodeLogRecord ((**record).payload);
	assert (parsed && std::get<2> (*parsed) == "current");
	assert (sink.Shutdown ());
}

void TestDeliveryReceipts (const std::string & directory)
{
	auto pair = Channel::CreatePair ();
	assert (pair);
	LogSink sink (std::move (pair->first));
	std::thread peer ([&]
		{
			const auto setup = pair->second.Receive (3000);
			assert (setup && *setup && (**setup).type == MessageType::ConfigureRotatingLog);
			const auto ping = pair->second.Receive (3000);
			assert (ping && *ping && (**ping).type == MessageType::Ping);
			auto last = (**ping).requestId;
			assert (pair->second.Send ({ MessageType::Pong, last, { } }));
			for (const char slot : { '\0', '\1', '\2' })
			{
				const auto record = pair->second.Receive (3000);
				assert (record && *record && (**record).type == MessageType::LogRecord);
				assert ((**record).requestId > last);
				const auto id = slot == 2 ? last : (**record).requestId;
				assert (pair->second.Send ({ MessageType::LogDelivery, id, std::string (1, slot) }));
				last = (**record).requestId;
			}
			// A stale receipt leaves delivery uncertain. The sender must
			// withdraw this channel without replaying the record.
			assert (!pair->second.Receive (3000));
		});
	assert (sink.ConfigureProxy (false, directory + "/unused.log", "test", true));
	assert (!sink.Write (4, 1, "capacity") && sink.IsOpen ());
	assert (sink.Write (4, 2, "confirmed") == 1);
	assert (!sink.Write (4, 3, "uncertain") && !sink.IsOpen ());
	assert (sink.DroppedCount () == 2 && sink.GetWorkerDroppedCount () == 2);
	peer.join ();
}

void TestLogSetupRefusals (const std::string & directory)
{
	const auto file = directory + "/private.log";
	struct stat info { };
	for (const auto tag : { "line\nsuffix", "token=synthetic", "bad\xFF" })
	{
		auto pair = Channel::CreatePair ();
		assert (pair);
		LogSink sink (std::move (pair->first));
		assert (!sink.Configure (false, file, tag) && !sink.IsOpen ());
		RunScenario ([&] (Channel & channel)
			{
				assert (channel.Send ({ MessageType::ConfigureLog, 1, LogConfig (false, file, tag) }));
				assert (!channel.Receive (3000));
			}, 1);
		assert (lstat (file.c_str (), &info) == -1 && errno == ENOENT);
	}

	// Parent traversal is refused before any component is opened, for
	// both fixed and rotating log configurations.
	{
		const auto traversal = directory + "/sub/../private.log";
		auto pair = Channel::CreatePair ();
		assert (pair);
		LogSink sink (std::move (pair->first));
		assert (!sink.Configure (false, traversal, "test") && !sink.IsOpen ());
		for (const auto type : { MessageType::ConfigureLog, MessageType::ConfigureRotatingLog })
			RunScenario ([&] (Channel & channel)
				{
					assert (channel.Send ({ type, 1, LogConfig (false, traversal, "test") }));
					assert (!channel.Receive (3000));
				}, 1);
		assert (lstat (file.c_str (), &info) == -1 && errno == ENOENT);
	}

	const auto alias = directory + "/alias";
	const auto redirected = alias + "/private.log";
	assert (symlink (directory.c_str (), alias.c_str ()) == 0);
	auto pair = Channel::CreatePair ();
	assert (pair);
	LogSink sink (std::move (pair->first));
	assert (!sink.Configure (false, redirected, "test"));
	for (const auto type : { MessageType::ConfigureLog, MessageType::ConfigureRotatingLog })
		RunScenario ([&] (Channel & channel)
			{
				assert (channel.Send ({ type, 1, LogConfig (false, redirected, "test") }));
				assert (!channel.Receive (3000));
			}, 1);
	assert (lstat (file.c_str (), &info) == -1 && errno == ENOENT);
	assert (lstat ((file + ".next").c_str (), &info) == -1 && errno == ENOENT);

	// The supplied descriptor points to the exact inode reached through
	// the alias. Reject the path before changing that inode's mode.
	const int fd = OpenLogDescriptor (file);
	assert (fchmod (fd, 0640) == 0);
	RunScenario ([&] (Channel & channel)
		{
			assert (channel.SendWithFd ({ MessageType::ConfigureLogFd, 1, LogConfig (false, redirected, "test") }, fd));
			assert (!channel.Receive (3000));
		}, 1);
	assert (fstat (fd, &info) == 0 && (info.st_mode & 0777) == 0640 && info.st_size == 0);
	close (fd);
	assert (unlink (alias.c_str ()) == 0);

	// Refuse a hard link before transferring any writable authority.
	assert (link (file.c_str (), alias.c_str ()) == 0);
	auto direct = Channel::CreatePair ();
	assert (direct);
	LogSink linked (std::move (direct->first));
	assert (!linked.Configure (false, alias, "test"));
	assert (!direct->second.ReceiveWithFd (3000));
	assert (lstat (file.c_str (), &info) == 0 && (info.st_mode & 0777) == 0640 && info.st_size == 0);
	assert (unlink (alias.c_str ()) == 0 && unlink (file.c_str ()) == 0);
}

void TestRetainedDescriptor (const std::string & directory)
{
	const auto file = directory + "/retained.log";
	const auto alias = file + ".alias";
	const int fd = OpenLogDescriptor (file);
	RunScenario ([&] (Channel & channel)
		{
			assert (channel.SendWithFd ({ MessageType::ConfigureLogFd, 1, LogConfig (false, file, "test") }, fd));
			assert (channel.Send ({ MessageType::Ping, 2, { } }));
			const auto ready = channel.Receive (3000);
			assert (ready && *ready && (**ready).type == MessageType::Pong && (**ready).requestId == 2);
			assert (link (file.c_str (), alias.c_str ()) == 0);
			assert (channel.Send ({ MessageType::LogRecord, 3, EncodeLogRecord (4, 1, "unsafe") }));
			assert (channel.Send ({ MessageType::Shutdown, 4, { } }));
		}, 0);
	struct stat info { };
	assert (fstat (fd, &info) == 0 && info.st_nlink == 2 && info.st_size == 0);
	close (fd);
	assert (unlink (alias.c_str ()) == 0 && unlink (file.c_str ()) == 0);
}

void TestLostWaitAuthority ()
{
	// ECHILD on a positive PID is loss of wait authority, not exit proof.
	// Reap a real child out from under the helper so the remaining PID is
	// no longer a waitable child.
	{
		pid_t pid = fork ();
		assert (pid >= 0);
		if (pid == 0) _exit (0);
		int status = 0;
		assert (::waitpid (pid, &status, 0) == pid);
		const auto now = std::chrono::steady_clock::now ();
		assert (WaitForChildExitResult (pid, -1, now) == ChildWaitResult::WaitAuthorityLost);
		assert (!WaitForChildExitUntil (pid, -1, now));
		// Nonpositive owners stay the legitimate already-reaped sentinel.
		assert (WaitForChildExitResult (-1, -1, now) == ChildWaitResult::Reaped);
		assert (WaitForChildExitResult (0, -1, now) == ChildWaitResult::Reaped);
	}

	// A live pidfd proves the numeric PID was not reaped: waitpid ECHILD
	// plus a running process (this test process, not our child) must not
	// be interpreted as confirmed exit even before the deadline.
#if defined(__linux__) && defined(SYS_pidfd_open)
	{
		const int ownPidFd = static_cast<int> (syscall (SYS_pidfd_open, ::getpid (), 0));
		if (ownPidFd >= 0)
		{
			const auto started = std::chrono::steady_clock::now ();
			const auto result
				= WaitForChildExitResult (::getpid (), ownPidFd, started + std::chrono::milliseconds (50));
			assert (result == ChildWaitResult::WaitAuthorityLost);
			assert (std::chrono::steady_clock::now () - started < std::chrono::seconds (2));
			assert (kill (::getpid (), 0) == 0);
			close (ownPidFd);
		}
	}
#endif
}
}

int main ()
{
	char dirTemplate[] = "/tmp/i2pd-privsep-log-XXXXXX";
	char * dir = mkdtemp (dirTemplate);
	assert (dir);
	TestLogWireRedaction ();
	TestLogReplacement ();
	TestDeliveryReceipts (dir);
	TestLogSetupRefusals (dir);
	TestRetainedDescriptor (dir);

	// Baseline: configure, record, clean shutdown, file mode 0600.
	{
		const std::string path = std::string (dir) + "/router.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				assert (channel
						.Send (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 12345, "hello from worker") })
						.has_value ());
				assert (channel.Send (Message { MessageType::Shutdown, 3, { } }).has_value ());
			},
			0);

		const std::string contents = ReadFile (path);
		assert (contents.find ("hello from worker") != std::string::npos);
		assert (CountChar (contents, '\n') == 1);
		struct stat info { };
		assert (stat (path.c_str (), &info) == 0);
		assert ((info.st_mode & 0777) == 0600);
		unlink (path.c_str ());
	}

	// ConfigureLogFd is the production path used by LogSink: the parent
	// opens the sink and transfers exactly one descriptor. The worker must
	// adopt it, and the parent must keep (and close) its own copy.
	{
		const std::string path = std::string (dir) + "/preopened.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				const int fd = OpenLogDescriptor (path);
				assert (
					channel.SendWithFd (Message { MessageType::ConfigureLogFd, 1, LogConfig (false, path, "test") }, fd)
						.has_value ());
				// SCM_RIGHTS duplicates the descriptor; sending does not move
				// ownership away from the parent.
				assert (fcntl (fd, F_GETFD) >= 0);
				close (fd);
				assert (channel.Send (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 1, "preopened record") })
						.has_value ());
				assert (channel.Send (Message { MessageType::Shutdown, 3, { } }).has_value ());
			},
			0);

		const std::string contents = ReadFile (path);
		assert (contents.find ("preopened record") != std::string::npos);
		struct stat info { };
		assert (stat (path.c_str (), &info) == 0);
		assert ((info.st_mode & 0777) == 0600);
		unlink (path.c_str ());
	}

	// A new sink owns a channel but must not publish a record before
	// configuration. The raw worker independently rejects early records.
	{
		auto pair = Channel::CreatePair ();
		assert (pair);
		LogSink sink (std::move (pair->first));
		assert (!sink.IsOpen ());
		assert (sink.Write (4, 1, "before readiness") == 0);
		assert (sink.GetWorkerDroppedCount () == 1);
		auto pending = pair->second.Receive (0);
		assert (pending && !*pending);
	}
	{
		const std::string path = std::string (dir) + "/early.log";
		RunScenario (
			[] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::LogRecord, 1, EncodeLogRecord (4, 1, "too early") })
						.has_value ());
			},
			1);
		unlink (path.c_str ());
	}

	// A duplicate cannot change the sink. Observe the correlated refusal
	// and delivery through the original descriptor before a clean stop.
	{
		const std::string path = std::string (dir) + "/duplicate.log";
		const auto replacement = path + ".replacement";
		RunScenario (
			[&] (Channel & channel)
			{
				const Message configure { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") };
				assert (channel.Send (configure).has_value ());
				assert (channel.Send ({ MessageType::Ping, 2, { } }));
				const auto ready = channel.Receive (3000);
				assert (ready && *ready && (**ready).type == MessageType::Pong && (**ready).requestId == 2);
				assert (channel.Send ({ MessageType::ConfigureLog, 3, LogConfig (false, replacement, "test") }));
				const auto refusal = channel.Receive (3000);
				assert (refusal && *refusal && IsCorrelatedError (**refusal, MessageType::ConfigureLog, 3));
				const auto error = DecodeError ((**refusal).payload);
				assert (error && std::get<1> (*error) == ErrorCode::BadField);
				assert (channel.Send ({ MessageType::LogRecord, 4, EncodeLogRecord (4, 1, "original sink") }));
				assert (channel.Send ({ MessageType::Shutdown, 5, { } }));
			},
			0);
		assert (ReadFile (path).find ("original sink") != std::string::npos);
		struct stat info { };
		assert (lstat (replacement.c_str (), &info) == -1 && errno == ENOENT);
		assert (unlink (path.c_str ()) == 0);
	}

	// Malformed record payloads are rejected.
	{
		const std::string path = std::string (dir) + "/malformed.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				PayloadWriter writer;
				writer.WriteU8 (4); // level only: missing timestamp and text
				assert (channel.Send (Message { MessageType::LogRecord, 2, writer.Data () }).has_value ());
			},
			1);
		unlink (path.c_str ());
	}

	// Descriptor policy: ConfigureLogFd requires exactly one regular-file
	// descriptor for a file sink, legacy ConfigureLog must not carry one,
	// and a non-file sink must not carry one either. Most of these are now
	// rejected by the channel's endpoint enforcement (registry
	// DescriptorPolicy) with a typed Error, before the worker switch runs;
	// the worker's own checks remain as defence in depth. Either way the
	// descriptor is closed and a closed control channel then terminates
	// the worker with a non-zero status.
	{
		// 1. Descriptor mode without a descriptor.
		const std::string path = std::string (dir) + "/missing-fd.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLogFd, 1, LogConfig (false, path, "test") })
						.has_value ());
			},
			1);
		unlink (path.c_str ());
	}
	{
		// 2. Legacy path mode with a descriptor.
		const std::string path = std::string (dir) + "/legacy-fd.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				const int fd = OpenLogDescriptor (path);
				assert (
					channel.SendWithFd (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") }, fd)
						.has_value ());
				close (fd);
			},
			1);
		unlink (path.c_str ());
	}
	{
		// 3. Descriptor mode with a non-regular descriptor: fstat must reject
		// a character device before it is adopted as the log stream.
		const std::string path = std::string (dir) + "/char-device.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				const int fd = open ("/dev/null", O_RDWR | O_CLOEXEC);
				assert (fd >= 0);
				assert (
					channel.SendWithFd (Message { MessageType::ConfigureLogFd, 1, LogConfig (false, path, "test") }, fd)
						.has_value ());
				close (fd);
			},
			1);
		unlink (path.c_str ());
	}
	{
		// 4. Descriptor mode for a non-file sink (syslog) must reject the
		// descriptor instead of silently ignoring it.
		RunScenario (
			[] (Channel & channel)
			{
				const int fd = open ("/dev/null", O_RDWR | O_CLOEXEC);
				assert (fd >= 0);
				assert (
					channel.SendWithFd (Message { MessageType::ConfigureLogFd, 1, LogConfig (true, "", "test") }, fd)
						.has_value ());
				close (fd);
			},
			1);
	}

	// A regular file with the correct pathname is insufficient. Descriptor
	// passing shares the open file description, so an invalid mode must
	// fail before fdopen can enable append or fchmod can alter the file.
	for (const int mode : { O_RDONLY, O_WRONLY, O_RDWR | O_APPEND })
	{
		const std::string path = std::string (dir) + "/wrong-mode.log";
		const int fd = open (path.c_str (), mode | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		assert (fd >= 0);
		assert (fchmod (fd, 0640) == 0);
		const int originalFlags = fcntl (fd, F_GETFL);
		assert (originalFlags >= 0);
		RunScenario (
			[&path, fd] (Channel & channel)
			{
				assert (channel.SendWithFd ({ MessageType::ConfigureLogFd, 1, LogConfig (false, path, "test") }, fd));
				// A successful configure would wait for the next request.
				// The invalid descriptor must instead cause immediate EOF.
				assert (!channel.Receive (3000));
			},
			1);
		struct stat info { };
		assert (fstat (fd, &info) == 0 && (info.st_mode & 0777) == 0640 && info.st_size == 0);
		assert (fcntl (fd, F_GETFL) == originalFlags);
		close (fd);
		assert (unlink (path.c_str ()) == 0);
	}

	// Out-of-range levels are rejected by the worker.
	{
		const std::string path = std::string (dir) + "/level.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				PayloadWriter writer;
				writer.WriteU8 (6);
				writer.WriteU64BE (1);
				writer.WriteString ("bad level");
				assert (channel.Send (Message { MessageType::LogRecord, 2, writer.Data () }).has_value ());
			},
			1);
		unlink (path.c_str ());
	}

	// A descriptor attached to a log record is a protocol violation:
	// records
	// carry no descriptors, and the worker must close and reject it.
	{
		const std::string path = std::string (dir) + "/record-fd.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				assert (WaitForFile (path, 1000));
				const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
				assert (fd >= 0);
				assert (channel
						.SendWithFd (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 1, "fd on record") }, fd)
						.has_value ());
				close (fd);
			},
			1, true);
		// The rejected record must not have been written.
		assert (ReadFile (path).find ("fd on record") == std::string::npos);
		unlink (path.c_str ());
	}

	// Oversized text is truncated at the protocol bound; control
	// characters
	// (including newline) are flattened so one record cannot inject lines.
	{
		const std::string path = std::string (dir) + "/oversized.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				std::string text (MAX_TEXT_SIZE * 2, 'a');
				text[10] = '\n';
				text[11] = '\x1b';
				text += "TRAILING-MARKER";
				assert (
					channel.Send (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 1, text) }).has_value ());
				assert (channel.Send (Message { MessageType::Shutdown, 3, { } }).has_value ());
			},
			0);

		const std::string contents = ReadFile (path);
		assert (CountChar (contents, '\n') == 1); // only the record terminator
		assert (contents.find ("TRAILING-MARKER") == std::string::npos);
		assert (contents.find ('\x1b') == std::string::npos);
		assert (contents.size () < MAX_TEXT_SIZE + 64);
		unlink (path.c_str ());
	}

	// A NUL byte in the configured path is rejected before it can truncate
	// a C path argument in the worker.
	{
		RunScenario (
			[] (Channel & channel)
			{
				PayloadWriter writer;
				writer.WriteU8 (0);
				writer.WriteString (std::string ("/tmp/bad\0name", 13));
				writer.WriteString ("test");
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, writer.Data () }).has_value ());
			},
			1);
	}

	// The direct sender must validate before creating a file, even when
	// the malformed field is the tag and the path itself is valid.
	for (const bool invalidPath : { true, false })
	{
		const auto target = std::string (dir) + "/rejected-before-open.log";
		const std::string suffix ("\0ignored", 8);
		auto pair = Channel::CreatePair ();
		assert (pair);
		LogSink sink (std::move (pair->first));
		assert (!sink.Configure (false, invalidPath ? target + suffix : target, invalidPath ? "test" : "test" + suffix));
		struct stat info { };
		assert (lstat (target.c_str (), &info) == -1 && errno == ENOENT);
	}

	// Control messages are safe before configuration: Ping gets a Pong and
	// Shutdown before Configure is a clean exit rather than a protocol
	// error.
	{
		RunScenario (
			[] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::Ping, 77, { } }).has_value ());
				auto pong = channel.Receive (1000);
				assert (pong.has_value ());
				assert (pong->has_value ());
				assert ((*pong)->type == MessageType::Pong);
				assert ((*pong)->requestId == 77);
				assert (channel.Send (Message { MessageType::Shutdown, 78, { } }).has_value ());
			},
			0);
	}

	// Configuration is not successful merely because the frame was queued.
	// A peer that exits before acknowledging the readiness Ping must make
	// Configure fail and close the sink.
	{
		const std::string path = std::string (dir) + "/handshake-failure.log";
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		pid_t pid = fork ();
		assert (pid >= 0);
		if (pid == 0)
		{
			pair->first.Close ();
			_exit (1);
		}
		pair->second.Close ();
		LogSink sink (std::move (pair->first));
		assert (!sink.Configure (false, path, "test").has_value ());
		assert (!sink.IsOpen ());
		int status = 0;
		assert (WaitForExit (pid, status, 5000));
		unlink (path.c_str ());
	}

	// A descriptor on a control probe is not part of any defined
	// operation:
	// it is closed and the worker fails closed instead of answering Pong.
	{
		RunScenario (
			[] (Channel & channel)
			{
				const int fd = open ("/dev/null", O_RDONLY | O_CLOEXEC);
				assert (fd >= 0);
				assert (channel.SendWithFd (Message { MessageType::Ping, 201, { } }, fd).has_value ());
				close (fd);
			},
			1);
	}

	// Reattach: the sink keeps its configuration and can replace a dead
	// worker's channel without constructing a second sink object. This is
	// the primitive the bounded restart monitor uses.
	{
		const std::string path = std::string (dir) + "/reattach.log";
		auto first = Channel::CreatePair ();
		assert (first.has_value ());
		pid_t firstPid = fork ();
		assert (firstPid >= 0);
		if (firstPid == 0)
		{
			first->first.Close ();
			_exit (RunLogWorker (first->second.Fd ()));
		}
		first->second.Close ();

		{
#ifdef __linux__
			// Configure() opens the log file, transfers a duplicate and must
			// close its own copy. A leak or a double close changes the count.
			const int descriptorsBeforeConfigure = CountOpenFds ();
#endif
			LogSink sink (std::move (first->first));
			assert (sink.Configure (false, path, "test").has_value ());
#ifdef __linux__
			if (descriptorsBeforeConfigure >= 0) assert (CountOpenFds () == descriptorsBeforeConfigure);
#endif
			assert (!sink.Configure (false, path, "test").has_value ()); // once
			{
				auto wrong = Channel::CreatePair ();
				assert (wrong && !sink.ReattachProxy (std::move (wrong->first)));
			}
			assert (sink.IsOpen ());
			sink.Write (4, 1, "first worker");
			assert (WaitForContent (path, "first worker", 1000));

			// Simulate an unexpected worker death; the sink write must close
			// the channel rather than falling back to a local file.
			kill (firstPid, SIGKILL);
			int firstStatus = 0;
			assert (WaitForExit (firstPid, firstStatus, 5000));
			sink.Write (4, 2, "lost record");
			assert (!sink.IsOpen ());
			assert (sink.DroppedCount () >= 1);

			auto second = Channel::CreatePair ();
			assert (second.has_value ());
			pid_t secondPid = fork ();
			assert (secondPid >= 0);
			if (secondPid == 0)
			{
				second->first.Close ();
				_exit (RunLogWorker (second->second.Fd ()));
			}
			second->second.Close ();
			assert (sink.Reattach (std::move (second->first)).has_value ());
			assert (sink.IsOpen ());
			sink.Write (4, 3, "second worker");
			assert (sink.Shutdown ().has_value ());

			int secondStatus = 0;
			assert (WaitForExit (secondPid, secondStatus, 5000));
			assert (WIFEXITED (secondStatus));
			assert (WEXITSTATUS (secondStatus) == 0);
		}

		const std::string contents = ReadFile (path);
		assert (contents.find ("first worker") != std::string::npos);
		assert (contents.find ("second worker") != std::string::npos);
		assert (contents.find ("lost record") == std::string::npos);
		unlink (path.c_str ());
	}

	// Redaction and C1 neutralization happen before a record reaches the
	// sink. A secret value must never be written, and the C1 CSI byte must
	// not reach the file or a terminal that later displays it.
	{
		const std::string path = std::string (dir) + "/redacted.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send (Message { MessageType::ConfigureLog, 1, LogConfig (false, path, "test") })
						.has_value ());
				std::string text = "login password=hunter2 user=david ";
				text.push_back ('\x9b'); // raw C1 CSI byte
				text += "[31mred";
				assert (
					channel.Send (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 1, text) }).has_value ());
				assert (channel.Send (Message { MessageType::Shutdown, 3, { } }).has_value ());
			},
			0);

		const std::string contents = ReadFile (path);
		assert (contents.find ("hunter2") == std::string::npos);
		assert (contents.find ("password=<redacted>") != std::string::npos);
		assert (contents.find ("user=david") != std::string::npos);
		assert (contents.find (static_cast<char> ('\x9b')) == std::string::npos);
		assert (CountChar (contents, '\n') == 1);
		unlink (path.c_str ());
	}

	// OpenBSD configures the standby before the active worker appends.
	// Simulate reaching the cap between configuration and promotion.
	{
		const std::string path = std::string (dir) + "/standby.log";
		RunScenario (
			[&path] (Channel & channel)
			{
				assert (channel.Send ({ MessageType::ConfigureLog, 1, LogConfig (false, path, "test") }));
				assert (channel.Send ({ MessageType::Ping, 2, { } }));
				const auto ready = channel.Receive (3000);
				assert (ready && *ready && (**ready).type == MessageType::Pong && (**ready).requestId == 2);
				assert (truncate (path.c_str (), static_cast<off_t> (MAX_LOG_SINK_BYTES)) == 0);
				assert (channel.Send ({ MessageType::LogRecord, 3, EncodeLogRecord (4, 1, "standby") }));
				assert (channel.Send ({ MessageType::Shutdown, 4, { } }));
			},
			0);
		struct stat info { };
		assert (stat (path.c_str (), &info) == 0 && static_cast<uint64_t> (info.st_size) == MAX_LOG_SINK_BYTES);
		assert (unlink (path.c_str ()) == 0);
	}

	// The file sink stops appending at its byte budget. The test presents
	// the file already at the cap (a sparse file, so no real bytes are
	// written) and the worker must discard the record instead of growing
	// it. There is no rotation and no rewrite of existing content.
	{
		const std::string path = std::string (dir) + "/capped.log";
		{
			const int fd = OpenLogDescriptor (path);
			assert (ftruncate (fd, static_cast<off_t> (MAX_LOG_SINK_BYTES)) == 0);
			close (fd);
		}
		RunScenario (
			[&path] (Channel & channel)
			{
				const int fd = OpenLogDescriptor (path);
				assert (
					channel.SendWithFd (Message { MessageType::ConfigureLogFd, 1, LogConfig (false, path, "test") }, fd)
						.has_value ());
				close (fd);
				assert (channel.Send (Message { MessageType::LogRecord, 2, EncodeLogRecord (4, 1, "capped record") })
						.has_value ());
				assert (channel.Send (Message { MessageType::Shutdown, 3, { } }).has_value ());
			},
			0);

		struct stat info { };
		assert (stat (path.c_str (), &info) == 0);
		assert (static_cast<uint64_t> (info.st_size) == MAX_LOG_SINK_BYTES);
		const auto next = path + ".next";
		auto exercise = [&path] (char expected)
		{
			RunScenario (
				[&path, expected] (Channel & channel)
				{
					assert (channel.Send ({ MessageType::ConfigureRotatingLog, 1, LogConfig (false, path, "test") }));
					assert (channel.Send ({ MessageType::LogRecord, 2, EncodeLogRecord (4, 1, "rotate") }));
					auto response = channel.Receive (3000);
					assert (response && *response && (**response).requestId == 2);
					assert ((**response).type == MessageType::LogDelivery);
					assert ((**response).payload == std::string (1, expected));
					assert (channel.Send ({ MessageType::Shutdown, 3, { } }));
				},
				0);
		};
		exercise (2);
		assert (stat (next.c_str (), &info) == 0 && info.st_size > 0);
		assert (truncate (next.c_str (), static_cast<off_t> (MAX_LOG_SINK_BYTES)) == 0);
		exercise (0);
		assert (stat (path.c_str (), &info) == 0 && static_cast<uint64_t> (info.st_size) == MAX_LOG_SINK_BYTES);
		unlink (next.c_str ());
		unlink (path.c_str ());
	}

	// A sink that owns no file capability must use the descriptor-free
	// ConfigureLog frame. ConfigureLogFd is declared RequiredFile, so the
	// worker refuses that type without a descriptor before the payload is
	// read (see the descriptor-policy block above); a syslog sink would
	// therefore never complete the handshake if the sink always chose the
	// descriptor form. Both configuration entry points derive the frame
	// type from the capability actually attached.
	{
		auto syslogPair = Channel::CreatePair ();
		assert (syslogPair.has_value ());
		pid_t syslogPid = fork ();
		assert (syslogPid >= 0);
		if (syslogPid == 0)
		{
			syslogPair->first.Close ();
			_exit (RunLogWorker (syslogPair->second.Fd ()));
		}
		syslogPair->second.Close ();
		{
			LogSink sink (std::move (syslogPair->first));
			assert (sink.Configure (true, "", "open-i2pd-test").has_value ());
			assert (sink.IsOpen ());
			assert (sink.Shutdown ().has_value ());
			assert (!sink.IsOpen ());
		}
		int syslogStatus = 0;
		assert (WaitForExit (syslogPid, syslogStatus, 5000));
		assert (WIFEXITED (syslogStatus));
		assert (WEXITSTATUS (syslogStatus) == 0);
	}

	// The proxy path is what the supervisor uses: the sink never opens the
	// log path locally, the worker opens it itself, and a replacement
	// worker is attached with ReattachProxy. Keep that authority and
	// the acknowledged slot behavior unchanged across replacement.
	for (const bool rotate : { false, true })
	{
		const std::string path = std::string (dir) + "/proxy.log";
		auto first = Channel::CreatePair ();
		assert (first.has_value ());
		pid_t firstPid = fork ();
		assert (firstPid >= 0);
		if (firstPid == 0)
		{
			first->first.Close ();
			_exit (RunLogWorker (first->second.Fd ()));
		}
		first->second.Close ();

		{
			LogSink sink (std::move (first->first));
			assert (sink.ConfigureProxy (false, path, "test", rotate).has_value ());
			assert (sink.IsOpen ());
			assert (!sink.ConfigureProxy (false, path, "test").has_value ()); // once
			{
				auto wrong = Channel::CreatePair ();
				assert (wrong && !sink.Reattach (std::move (wrong->first)));
			}
			// A stale Pong followed by a refusal cannot replace a live sink.
			{
				auto refused = Channel::CreatePair ();
				assert (refused && refused->second.Send ({ MessageType::Pong, 123, { } }));
				const auto type = rotate ? MessageType::ConfigureRotatingLog : MessageType::ConfigureLog;
				assert (refused->second.Send (
					{ MessageType::Error, 3, EncodeError (type, ErrorCode::BadField, "rejected") }));
				assert (!sink.ReattachProxy (std::move (refused->first)));
			}
			assert (sink.IsOpen ());
			assert (sink.Write (4, 1, "proxy first") == (rotate ? 1 : 3));
			assert (WaitForContent (path, "proxy first", 1000));

			auto second = Channel::CreatePair ();
			assert (second.has_value ());
			pid_t secondPid = fork ();
			assert (secondPid >= 0);
			if (secondPid == 0)
			{
				second->first.Close ();
				_exit (RunLogWorker (second->second.Fd ()));
			}
			second->second.Close ();
			assert (sink.ReattachProxy (std::move (second->first)).has_value ());
			assert (sink.IsOpen ());
			assert (sink.Write (4, 2, "proxy second") == (rotate ? 1 : 3));
			assert (WaitForContent (path, "proxy second", 1000));
			assert (sink.Shutdown ().has_value ());

			int firstStatus = 0;
			assert (WaitForExit (firstPid, firstStatus, 5000));
			int secondStatus = 0;
			assert (WaitForExit (secondPid, secondStatus, 5000));
			assert (WIFEXITED (secondStatus));
			assert (WEXITSTATUS (secondStatus) == 0);
		}

		const std::string contents = ReadFile (path);
		assert (contents.find ("proxy first") != std::string::npos);
		assert (contents.find ("proxy second") != std::string::npos);
		unlink (path.c_str ());
		if (rotate) assert (unlink ((path + ".next").c_str ()) == 0);
	}

	// A slow worker must not hold the router's log mutex: Write()
	// snapshots the channel under the lock and performs the bounded send
	// outside it. A port that kept the send inside the lock would make
	// this counter read wait for the whole send.
	{
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		int drainControl[2];
		assert (pipe (drainControl) == 0);
		pid_t pid = fork ();
		assert (pid >= 0);
		if (pid == 0)
		{
			close (drainControl[1]);
			pair->first.Close ();
			RunSlowLogPeer (pair->second.Fd (), drainControl[0]);
			_exit (1);
		}
		close (drainControl[0]);
		pair->second.Close ();

		// The duplicate fills the same outbound queue without calling the
		// sink's one-second send. Only zero-budget EAGAIN proves saturation.
		const int fillFd = dup (pair->first.Fd ());
		assert (fillFd >= 0);
		Channel filler = Channel::Adopt (fillFd);
		LogSink sink (std::move (pair->first));
		assert (sink.Configure (true, "", "mutex").has_value ());
		assert (sink.IsOpen ());

		const std::string record (MAX_TEXT_SIZE, 'm');
		const Message queued { MessageType::LogRecord, 0, EncodeLogRecord (4, 1, record) };
		bool saturated = false;
		for (int attempt = 0; attempt < 1024 && !saturated; ++attempt)
		{
			const auto sent = filler.Send (queued, 0);
			if (!sent)
			{
				assert (sent.error () == "send timeout");
				saturated = true;
			}
		}
		filler.Close ();
		assert (saturated);

		std::promise<void> entered;
		auto ready = entered.get_future ();
		auto slow = std::async (std::launch::async,
			[&sink, &record, &entered]
			{
				entered.set_value ();
				sink.Write (4, 2, record);
			});
		ready.get ();
		const bool waiting = slow.wait_for (std::chrono::milliseconds (100)) == std::future_status::timeout;
		auto counter = std::async (std::launch::async, [&sink] { return sink.GetDroppedCount (); });
		const bool counterReady = counter.wait_for (std::chrono::milliseconds (250)) == std::future_status::ready;
		const char command = 'd';
		ssize_t released;
		do released = write (drainControl[1], &command, 1);
		while (released < 0 && errno == EINTR);
		close (drainControl[1]);
		// Release the peer and join before asserting: a failing mutex
		// regression must not strand a thread borrowing the stack sink.
		slow.get ();
		const uint64_t dropped = counter.get ();

		kill (pid, SIGKILL);
		int status = 0;
		assert (WaitForExit (pid, status, 5000));
		assert (released == 1);
		assert (waiting);
		assert (counterReady);
		assert (sink.IsOpen ());
		assert (dropped == 0);
		assert (sink.GetDroppedCount () == 0);
		assert (sink.GetWorkerDroppedCount () == dropped);
	}

	// Peer credentials are readable and match the worker's expected uid.
	{
		auto pair = Channel::CreatePair ();
		assert (pair.has_value ());
		auto uid = pair->first.PeerUid ();
		assert (uid.has_value ());
		assert (*uid == geteuid ());
	}

	TestLogTextSanitization ();
	TestLogSanitizerMatrix ();
	TestLogRedaction ();
	TestLogSinkBudget ();
	TestBoundedChildStop ();
	TestLostWaitAuthority ();

	rmdir (dir);
	return 0;
}
