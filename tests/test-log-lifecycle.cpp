/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test log lifecycle.
 *
 * Exercises logger start/stop/reopen, sink replacement and destruction
 * while the writer thread runs, requiring records to be drained and the
 * output file to close before removal.
 *
 */

#include <atomic>
#include <array>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <aclapi.h>
#include <windows.h>
#endif

#include "Log.h"
#include "Modern.h"

namespace
{
void Append (i2p::log::Log & log, const std::string & text, LogLevel level = eLogInfo)
{
	auto msg = std::make_shared<i2p::log::LogMsg> (level, 1234567890, std::string (text));
	log.Append (msg);
}

size_t CountLines (const std::string & text)
{
	size_t lines = 0;
	for (char ch : text)
		if (ch == '\n') ++lines;
	return lines;
}

std::string ReadFile (const std::filesystem::path & path)
{
	std::ifstream file (path);
	return std::string (std::istreambuf_iterator<char> (file), std::istreambuf_iterator<char> ());
}

std::filesystem::path UniquePath (std::string_view prefix)
{
	const auto unique = std::chrono::steady_clock::now ().time_since_epoch ().count ()
		^ static_cast<long long> (std::random_device { }());
	return std::filesystem::temp_directory_path () / (std::string (prefix) + std::to_string (unique) + ".log");
}

struct DelayedField
{
	std::promise<void> & entered;
	std::future<void> & release;
};

std::ostream & operator<< (std::ostream & stream, DelayedField field)
{
	field.entered.set_value ();
	field.release.wait ();
	return stream << "delayed";
}

void TestDelayedProducer (bool delayFormatting)
{
	std::promise<void> entered, resume;
	auto ready = entered.get_future ();
	auto release = resume.get_future ();
	auto oldOutput = std::make_shared<std::ostringstream> ();
	auto newOutput = std::make_shared<std::ostringstream> ();
	i2p::log::Log log;
	log.SendTo (oldOutput);
	if (!delayFormatting)
		log.SetSynchronousSink ([&] (LogLevel, std::time_t, std::string_view text)
			{
				if (text != "delayed") return;
				entered.set_value ();
				release.wait ();
			});
	log.Start ();
	std::thread producer ([&]
		{
			if (delayFormatting)
				log.AppendFormatted (eLogInfo, DelayedField { entered, release });
			else
				Append (log, "delayed");
		});
	const bool blocked = ready.wait_for (std::chrono::seconds (5)) == std::future_status::ready;
	log.Stop ();
	log.SendTo (newOutput);
	log.Start ();
	resume.set_value ();
	producer.join ();
	assert (blocked);
	Append (log, "current");
	log.Stop ();
	assert (oldOutput->str ().empty ());
	assert (CountLines (newOutput->str ()) == 1 && newOutput->str ().find ("current") != std::string::npos);
	assert (log.GetDroppedCount () == 1 && !log.GetQueueDrops ());
	const auto recent = log.GetRecent (0, 2);
	assert (recent.size () == (delayFormatting ? 1u : 2u) && recent.back ().text == "current");
	if (!delayFormatting) assert (recent.front ().text == "delayed");
}

void TestFailingDestinations ()
{
	struct RejectFlush final : std::stringbuf
	{
		int sync () override { return -1; }
	} buffer;
	auto out = std::make_shared<std::ostream> (&buffer);
	out->exceptions (std::ios::badbit | std::ios::failbit);
	int diagnostic = 0, delivered = 0;
	i2p::log::Log log;
	log.SendTo (out);
	log.Start ();
	Append (log, "failed");
	log.Stop ();
	assert (log.GetDroppedCount () == 1);

	// Copying a callback may throw or call back into the owner. A
	// published snapshot must be usable without copying the target.
	struct Callback
	{
		int & calls;
		explicit Callback (int & count) : calls (count) { }
		Callback (Callback &&) noexcept = default;
		Callback (const Callback & other) : calls (other.calls) { throw std::runtime_error ("unexpected copy"); }
		void operator() (LogLevel, std::time_t, std::string_view) const { ++calls; }
	};
	log.SetSynchronousSink (Callback (diagnostic));
	log.SetSink (Callback (delivered));
	const auto path = UniquePath ("openi2pd-log-delegated-");
	assert (!log.TrySendTo (path.string ()) && !std::filesystem::exists (path));
	assert (!log.Reopen () && std::string_view (log.FileStatus ()) == "delegated");
	log.Start ();
	Append (log, "recovered");
	log.Stop ();
	assert (diagnostic == 1 && delivered == 1 && log.GetDroppedCount () == 1);
}

void TestAnchoredFile ()
{
	const auto root = UniquePath ("openi2pd-log-directory-");
	const auto original = std::filesystem::current_path ();
	if (!std::filesystem::create_directory (root)) throw std::runtime_error ("cannot create log test directory");
	const auto cleanup = i2p::modern::ScopeExit ([&]
		{
			std::error_code error;
			std::filesystem::current_path (original, error);
			std::filesystem::remove (root / "chosen.log", error);
			std::filesystem::remove (root / "second", error);
			std::filesystem::remove (root, error);
		});
	std::filesystem::create_directory (root / "second");
	std::filesystem::current_path (root);
	i2p::log::Log log;
	assert (log.TrySendTo ("chosen.log"));
	std::filesystem::current_path (root / "second");
	assert (log.Reopen ());
	assert (!log.TrySendTo (std::string ("other\0.log", 10)));
#ifdef _WIN32
	assert (!log.TrySendTo ((root / "chosen.log").string () + ":alternate"));
#else
	// Lexically removing the alias and ".." before the no-follow walk
	// would silently accept a redirected parent component.
	std::filesystem::create_directory_symlink (root / "second", root / "alias");
	assert (!log.TrySendTo ((root / "alias" / ".." / "other").string ()));
	assert (!std::filesystem::exists (root / "other"));
	std::filesystem::remove (root / "alias");
#endif
	assert (!std::filesystem::exists ("other"));
	log.Start ();
	Append (log, "anchored");
	log.Stop ();
	assert (!std::filesystem::exists ("chosen.log"));
	assert (ReadFile (root / "chosen.log").find ("anchored") != std::string::npos);
}

void TestAbandonedStartup ()
{
	i2p::log::Log log;
	auto output = std::make_shared<std::ostringstream> ();
	Append (log, "abandoned");
	const auto old = log.GetRecent (0, 1);
	assert (old.size () == 1 && log.ResetDestination ());
	assert (log.GetRecent (0, 1).empty () && log.GetDroppedCount () == 1 && !log.GetQueueDrops ());
	log.SendTo (output);
	log.SetTimeFormat ("prefix\npsk=synthetic");
	Append (log, "retry");
	log.Start ();
	log.Stop ();
	const auto recent = log.GetRecent (old.front ().sequence, 1);
	assert (recent.size () == 1 && recent.front ().text == "retry");
	assert (CountLines (output->str ()) == 1 && output->str ().find ("retry") != std::string::npos);
	assert (output->str ().starts_with ("prefix psk=<redacted>@"));
}

#ifndef _WIN32
void TestLinkAfterOpen ()
{
	const auto path = UniquePath ("openi2pd-log-first-");
	const auto link = UniquePath ("openi2pd-log-second-");
	{
		i2p::log::Log log;
		assert (log.TrySendTo (path.string ()));
		std::filesystem::create_hard_link (path, link);
		assert (!log.Reopen ());
		log.Start ();
		Append (log, "refused");
		log.Stop ();
		assert (log.GetDroppedCount () == 1 && std::string_view (log.FileStatus ()) == "degraded");
		assert (std::filesystem::file_size (link) == 0);
	}
	std::filesystem::remove (link);
	std::filesystem::remove (path);
}
#endif

#ifdef _WIN32
bool HasPrivateWindowsDacl (const std::filesystem::path & path)
{
	HANDLE handle = CreateFileW (path.c_str (), READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return false;
	const auto closeHandle = i2p::modern::ScopeExit ([&] { CloseHandle (handle); });

	PACL dacl = nullptr;
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if (GetSecurityInfo (
			handle, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor)
		!= ERROR_SUCCESS)
		return false;
	const auto freeDescriptor = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
	SECURITY_DESCRIPTOR_CONTROL control = 0;
	DWORD revision = 0;
	if (!GetSecurityDescriptorControl (descriptor, &control, &revision) || !(control & SE_DACL_PROTECTED) || !dacl)
		return false;
	ACL_SIZE_INFORMATION aclInfo { };
	if (!GetAclInformation (dacl, &aclInfo, sizeof (aclInfo), AclSizeInformation) || aclInfo.AceCount != 2)
		return false;

	HANDLE token = nullptr;
	if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
	const auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
	DWORD tokenSize = 0;
	GetTokenInformation (token, TokenUser, nullptr, 0, &tokenSize);
	if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !tokenSize) return false;
	std::vector<BYTE> tokenBuffer (tokenSize);
	if (!GetTokenInformation (token, TokenUser, tokenBuffer.data (), tokenSize, &tokenSize)) return false;
	const PSID userSid = reinterpret_cast<TOKEN_USER *> (tokenBuffer.data ())->User.Sid;
	std::array<BYTE, SECURITY_MAX_SID_SIZE> systemBuffer { };
	DWORD systemSize = static_cast<DWORD> (systemBuffer.size ());
	if (!CreateWellKnownSid (WinLocalSystemSid, nullptr, systemBuffer.data (), &systemSize)) return false;
	bool hasUser = false, hasSystem = false;
	for (DWORD index = 0; index < aclInfo.AceCount; ++index)
	{
		LPVOID rawAce = nullptr;
		if (!GetAce (dacl, index, &rawAce)) return false;
		const auto * ace = static_cast<const ACCESS_ALLOWED_ACE *> (rawAce);
		if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || ace->Mask != FILE_ALL_ACCESS) return false;
		const PSID sid = const_cast<DWORD *> (&ace->SidStart);
		if (EqualSid (sid, userSid))
			hasUser = true;
		else if (EqualSid (sid, systemBuffer.data ()))
			hasSystem = true;
		else
			return false;
	}
	return hasUser && hasSystem;
}
#endif

// Each logger owns a fixed array of queue timestamps. Keep independent
// groups off the same stack frame even in unoptimized builds.
void TestWriterLifecycle ()
{
	// Repeated Start()/Stop() must not replace a joinable thread or lose
	// the records queued in each cycle.
	{
		auto out = std::make_shared<std::ostringstream> ();
		i2p::log::Log log;
		log.SendTo (out);
		assert (log.GetLogType () == eLogStream);

		for (int round = 0; round < 3; ++round)
		{
			log.Start ();
			log.Start (); // idempotent while already running
			Append (log, "round-" + std::to_string (round));
			log.Stop ();
			log.Stop (); // idempotent after the writer has been joined
		}

		const std::string contents = out->str ();
		assert (CountLines (contents) == 3);
		assert (contents.find ("round-0") != std::string::npos);
		assert (contents.find ("round-2") != std::string::npos);
	}

	// Failed initialization resets a stopped logger to stdout and releases
	// the configured stream. The operation must refuse to replace a live
	// destination.
	{
		i2p::log::Log log;
		auto out = std::make_shared<std::ostringstream> ();
		std::weak_ptr<std::ostringstream> weakOut = out;
		log.SendTo (out);
		out.reset ();
		assert (!weakOut.expired ());
		log.Start ();
		const bool resetWhileRunning = log.ResetDestination ();
		assert (!resetWhileRunning);
		log.Stop ();
		const bool resetStopped = log.ResetDestination ();
		assert (resetStopped);
		assert (log.GetLogType () == eLogStdout);
		assert (weakOut.expired ());
	}

	// Reset also closes a file destination before the logger object is
	// destroyed.
	{
		const auto unique = std::chrono::steady_clock::now ().time_since_epoch ().count ()
			^ static_cast<long long> (std::random_device { }());
		const auto path
			= std::filesystem::temp_directory_path () / ("openi2pd-log-reset-" + std::to_string (unique) + ".log");
		i2p::log::Log log;
		assert (log.TrySendTo (path.string ()));
		assert (log.GetLogType () == eLogFile);
		const bool reset = log.ResetDestination ();
		assert (reset);
		assert (log.GetLogType () == eLogStdout);
		std::error_code error;
		const bool removed = std::filesystem::remove (path, error);
		assert (removed && !error);
	}
}

void TestPrivateFiles ()
{
	// A path whose final component is a symlink must be rejected without
	// replacing the target or installing the linked file as the log sink.
	{
		const auto target = UniquePath ("openi2pd-log-link-target-");
		const auto link = UniquePath ("openi2pd-log-link-");
		{
			std::ofstream output (target);
			output << "preserve-target\n";
		}
		std::error_code error;
		std::filesystem::create_symlink (target, link, error);
#ifndef _WIN32
		assert (!error);
#endif
		if (!error)
		{
			i2p::log::Log log;
			assert (!log.TrySendTo (link.string ()));
			assert (log.GetLogType () == eLogStdout);
			assert (ReadFile (target) == "preserve-target\n");
		}
		std::filesystem::remove (link, error);
		std::filesystem::remove (target, error);
	}

#ifndef _WIN32
	// A symlink in a parent component must also be rejected; no directory
	// traversal step may resolve through a redirected path.
	{
		const auto directory = UniquePath ("openi2pd-log-parent-target-");
		const auto link = UniquePath ("openi2pd-log-parent-link-");
		std::error_code error;
		std::filesystem::create_directory (directory, error);
		assert (!error);
		std::filesystem::create_directory_symlink (directory, link, error);
		assert (!error);
		i2p::log::Log log;
		log.SendTo ((link / "redirected.log").string ());
		assert (log.GetLogType () == eLogStdout);
		assert (!std::filesystem::exists (directory / "redirected.log"));
		std::filesystem::remove (link, error);
		std::filesystem::remove (directory, error);
	}
#endif

	// Hard-linked files are rejected so a log path cannot mutate another
	// pathname through the same inode.
	{
		const auto target = UniquePath ("openi2pd-log-hardlink-target-");
		const auto link = UniquePath ("openi2pd-log-hardlink-");
		{
			std::ofstream output (target);
			output << "preserve-hardlink\n";
		}
		std::error_code error;
		std::filesystem::create_hard_link (target, link, error);
		assert (!error);
		i2p::log::Log log;
		log.SendTo (link.string ());
		assert (log.GetLogType () == eLogStdout);
		assert (ReadFile (target) == "preserve-hardlink\n");
		std::filesystem::remove (link, error);
		std::filesystem::remove (target, error);
	}

	// The opened descriptor, not a pathname re-open, is tightened to private
	// mode for both newly created and pre-existing files.
	{
		const auto newPath = UniquePath ("openi2pd-log-private-new-");
		{
			i2p::log::Log log;
			log.SendTo (newPath.string ());
#ifdef _WIN32
			assert (HasPrivateWindowsDacl (newPath));
#else
			struct stat created { };
			assert (stat (newPath.c_str (), &created) == 0);
			assert ((created.st_mode & 0777) == 0600);
#endif
		}
		std::error_code error;
		std::filesystem::remove (newPath, error);

		const auto path = UniquePath ("openi2pd-log-private-");
		{
			std::ofstream output (path);
			output << "existing\n";
		}
#ifndef _WIN32
		assert (chmod (path.c_str (), 0644) == 0);
#endif
		i2p::log::Log log;
		log.SendTo (path.string ());
#ifndef _WIN32
		struct stat info { };
		assert (stat (path.c_str (), &info) == 0);
		assert ((info.st_mode & 0777) == 0600);
		log.Reopen ();
		assert (stat (path.c_str (), &info) == 0);
		assert ((info.st_mode & 0777) == 0600);
#else
		assert (HasPrivateWindowsDacl (path));
#endif
		std::filesystem::remove (path, error);
	}
}

void TestRecordSnapshots ()
{
	// A retained producer alias must not change an admitted record. The
	// direct sink and the ring both receive the sanitized snapshot.
	{
		i2p::log::Log log;
		auto out = std::make_shared<std::ostringstream> ();
		log.SendTo (out);
		auto msg = std::make_shared<i2p::log::LogMsg> (eLogInfo, 1234567890, "password=first\r\nitem=1");
		log.Append (msg);
		msg->text = "second";
		msg->level = eNumLogLevels;
		log.Append (msg);
		assert (log.GetDroppedCount () == 1);
		auto recent = log.GetRecent (0, 4);
		assert (log.GetRecent (0, 0).empty ());
		assert (recent.size () == 1 && recent.front ().text == "password=<redacted>  item=1");
		log.Start ();
		log.Stop ();
		const auto line = out->str ();
		assert (line.find ("first") == std::string::npos && line.find ("second") == std::string::npos);
		assert (line.find (recent.front ().text) != std::string::npos && CountLines (line) == 1);
	}

	// A throwing external sink cannot unwind the writer, leak its record
	// into a local destination, or stop delivery of the next record.
	{
		i2p::log::Log log;
		auto out = std::make_shared<std::ostringstream> ();
		log.SendTo (out);
		std::string last;
		log.SetSink ([&] (LogLevel, std::time_t, std::string_view value)
			{
				if (value == "fail") throw std::runtime_error ("synthetic failure");
				last.assign (value);
			});
		log.Start ();
		Append (log, "fail");
		Append (log, "token=value");
		log.Stop ();
		assert (last == "token=<redacted>");
		assert (log.GetDroppedCount () == 1 && out->str ().empty ());
	}

	// Sink installation and replacement are observed by the writer thread
	// without leaving a callback pointing at a replaced object.
	{
		i2p::log::Log log;
		std::atomic<int> sinkCount { 0 };
		std::mutex sinkMutex;
		std::string lastText;
		log.SetSink (
			[&] (LogLevel, std::time_t, std::string_view text)
			{
				++sinkCount;
				std::lock_guard<std::mutex> l (sinkMutex);
				lastText.assign (text);
			});

		log.Start ();
		Append (log, "sink-one");
		Append (log, "sink-two");
		log.Stop ();
		assert (sinkCount.load () == 2);
		assert (lastText == "sink-two");

		log.SetSink (nullptr);
		auto out = std::make_shared<std::ostringstream> ();
		log.SendTo (out);
		log.Start ();
		Append (log, "local-after-sink");
		log.Stop ();
		assert (out->str ().find ("local-after-sink") != std::string::npos);
	}

	// Each fresh writer must wait for its own publication even when the
	// previous run's start signal was true. No sleep authorizes the next
	// generation, and each destination must receive its own final record.
	{
		i2p::log::Log log;
		for (int generation = 0; generation < 8; ++generation)
		{
			auto out = std::make_shared<std::ostringstream> ();
			log.SendTo (out);
			log.Start ();
			const auto record = "generation-" + std::to_string (generation);
			Append (log, record);
			log.Stop ();
			assert (CountLines (out->str ()) == 1);
			assert (out->str ().find (record) != std::string::npos);
		}
	}
}

void TestDrainAndRotation ()
{
	// A logger destroyed without an explicit Stop() must drain, flush and
	// join instead of terminating on a joinable thread.
	{
		auto out = std::make_shared<std::ostringstream> ();
		{
			i2p::log::Log log;
			log.SendTo (out);
			log.Start ();
			Append (log, "destructor-drain");
		}
		assert (out->str ().find ("destructor-drain") != std::string::npos);
	}

	// An unwritable/stalled sink must not grow the queue without bound.
	// The writer is intentionally not started, so every accepted record
	// stays in the queue and records beyond the fixed quota are counted
	// and dropped.
	{
		i2p::log::Log log;
		for (size_t i = 0; i < i2p::log::LOG_QUEUE_MAX_RECORDS; ++i) Append (log, "queued-" + std::to_string (i));
		assert (log.GetDroppedCount () == 0);
		for (int i = 0; i < 5; ++i) Append (log, "dropped-" + std::to_string (i));
		assert (log.GetDroppedCount () == 5 && log.GetQueueDrops () == 5);
		const auto recent = log.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY + 1);
		assert (recent.size () == i2p::log::LOG_RECENT_CAPACITY && recent.back ().text == "dropped-4");
		assert (log.GetWorkerDrops () == 0);
		log.RecordWorkerDrop ();
		assert (log.GetWorkerDrops () == 1);
		assert (log.GetDroppedCount () == 5);
	}

	// Reopen() is called from the signal-handling thread while the writer
	// is active. Every record must reach the same file and no stream swap
	// may deadlock against the writer.
	{
		const auto path = UniquePath ("openi2pd-log-lifecycle-");

		std::string contents;
		{
			i2p::log::Log log;
			log.SendTo (path.string ());
			assert (log.GetLogType () == eLogFile);
			log.Start ();

			std::thread reopener (
				[&log]
				{
					for (int i = 0; i < 50; ++i) log.Reopen ();
				});
			for (int i = 0; i < 200; ++i) Append (log, "reopen-line-" + std::to_string (i));
			reopener.join ();
			log.Stop ();

			contents = ReadFile (path);
		}
		assert (CountLines (contents) == 200);
		assert (contents.find ("reopen-line-0") != std::string::npos);
		assert (contents.find ("reopen-line-199") != std::string::npos);

		// The logger (and its file stream) has been destroyed before removal,
		// which also works on platforms that lock open files.
		std::error_code ignored;
		std::filesystem::remove (path, ignored);
	}

	// A full file must not receive a partial record or signal recovery.
	{
		const auto path = UniquePath ("openi2pd-log-full-");
		{
			i2p::log::Log log;
			assert (!log.Reopen ());
			log.SendTo (path.string ());
			std::filesystem::resize_file (path, i2p::log::Log::FileLimit - 1);
			log.Start ();
			Append (log, "over-limit");
			log.Stop ();
			assert (std::string_view (log.FileStatus ()) == "degraded");
			assert (std::filesystem::file_size (path) == i2p::log::Log::FileLimit - 1);
		}
		std::filesystem::remove (path);
	}

	// Records queued before the writer waits and while it drains must be
	// delivered in order, and Stop() must not lose work still queued.
	{
		i2p::log::Log log;
		std::mutex mutex;
		std::vector<std::string> records;
		log.SetSink (
			[&] (LogLevel, std::time_t, std::string_view text)
			{
				std::lock_guard<std::mutex> l (mutex);
				records.emplace_back (text);
			});
		log.Start ();
		for (int i = 0; i < 64; ++i) Append (log, "burst-" + std::to_string (i));
		log.Stop ();
		assert (records.size () == 64);
		assert (records.front () == "burst-0");
		assert (records.back () == "burst-63");
	}

	// Reopen follows a rotated ordinary file by path, but each file remains
	// an independent append target and no stream swap loses queued records.
	{
		const auto path = UniquePath ("openi2pd-log-rotate-");
		auto rotated = path;
		rotated += ".1";
		{
			i2p::log::Log log;
			log.SendTo (path.string ());
			log.Start ();
			Append (log, "before-rotation");
			log.Stop ();
			std::error_code error;
			std::filesystem::rename (path, rotated, error);
			assert (!error);
			{
				std::ofstream replacement (path);
				replacement << "replacement-header\n";
			}
			assert (log.Reopen ());
			assert (std::string_view (log.FileStatus ()) == "pending");
			log.Start ();
			Append (log, "after-rotation");
			log.Stop ();
			assert (std::string_view (log.FileStatus ()) == "writing");
		}
		const auto oldContents = ReadFile (rotated);
		const auto newContents = ReadFile (path);
		assert (oldContents.find ("before-rotation") != std::string::npos);
		assert (oldContents.find ("after-rotation") == std::string::npos);
		assert (newContents.find ("replacement-header") != std::string::npos);
		assert (newContents.find ("after-rotation") != std::string::npos);
		std::error_code error;
		std::filesystem::remove (path, error);
		std::filesystem::remove (rotated, error);
	}
}
}

int main ()
{
	TestDelayedProducer (true);
	TestDelayedProducer (false);
	TestFailingDestinations ();
	TestAnchoredFile ();
	TestAbandonedStartup ();
#ifndef _WIN32
	TestLinkAfterOpen ();
#endif
	TestWriterLifecycle ();
	TestPrivateFiles ();
	TestRecordSnapshots ();
	TestDrainAndRotation ();
	return 0;
}
