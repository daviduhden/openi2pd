/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Log.
 *
 * Implements the asynchronous logger: level filtering, timestamp and
 * level formatting, ANSI coloring, and output to stdout, a file/stream
 * or syslog on a dedicated worker thread. A bounded, sanitized
 * recent-record ring serves read-only TUI queries, and start/stop
 * drains, flushes and joins the writer.
 *
 */

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <list>
#include <sstream>
#include <time.h>
#include <vector>

#ifdef _WIN32
#include <aclapi.h>
#include <sddl.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "Log.h"
#include "AtomicSharedPtr.h"
#include "LogText.h"
#include "Modern.h"
#include "util.h"

namespace i2p
{
namespace log
{
	namespace
	{
		class NativeLogFile
		{
		public:
#ifdef _WIN32
			explicit NativeLogFile (HANDLE handle = INVALID_HANDLE_VALUE)
				: m_Handle (handle)
			{
			}
			NativeLogFile (NativeLogFile && other) noexcept
				: m_Handle (std::exchange (other.m_Handle, INVALID_HANDLE_VALUE))
			{
			}
			NativeLogFile & operator= (NativeLogFile && other) noexcept
			{
				if (this != &other)
				{
					Reset ();
					m_Handle = std::exchange (other.m_Handle, INVALID_HANDLE_VALUE);
				}
				return *this;
			}
			~NativeLogFile () { Reset (); }
			HANDLE Get () const { return m_Handle; }
			void Reset ()
			{
				if (m_Handle != INVALID_HANDLE_VALUE) CloseHandle (std::exchange (m_Handle, INVALID_HANDLE_VALUE));
			}

		private:
			HANDLE m_Handle;
#else
			explicit NativeLogFile (int fd = -1)
				: m_Fd (fd)
			{
			}
			NativeLogFile (NativeLogFile && other) noexcept
				: m_Fd (std::exchange (other.m_Fd, -1))
			{
			}
			NativeLogFile & operator= (NativeLogFile && other) noexcept
			{
				if (this != &other)
				{
					Reset ();
					m_Fd = std::exchange (other.m_Fd, -1);
				}
				return *this;
			}
			~NativeLogFile () { Reset (); }
			int Get () const { return m_Fd; }
			void Reset ()
			{
				if (m_Fd >= 0) close (std::exchange (m_Fd, -1));
			}

		private:
			int m_Fd;
#endif
			NativeLogFile (const NativeLogFile &) = delete;
			NativeLogFile & operator= (const NativeLogFile &) = delete;
		};

		class AppendLogBuffer final : public std::streambuf
		{
		public:
			explicit AppendLogBuffer (NativeLogFile file)
				: m_File (std::move (file))
			{
			}

		protected:
			std::streamsize xsputn (const char * data, std::streamsize size) override
			{
				if (size <= 0) return 0;
				// Recheck the live descriptor after external rotation.
				// One logger owns the file and submits complete records.
#ifdef _WIN32
				BY_HANDLE_FILE_INFORMATION info { };
				if (!GetFileInformationByHandle (m_File.Get (), &info) || info.nNumberOfLinks != 1
					|| (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
					return 0;
				const auto used = (uint64_t (info.nFileSizeHigh) << 32) | info.nFileSizeLow;
#else
				struct stat st { };
				if (fstat (m_File.Get (), &st) || st.st_size < 0 || !S_ISREG (st.st_mode)
					|| st.st_uid != geteuid () || st.st_nlink != 1 || (st.st_mode & 0077))
					return 0;
				const auto used = static_cast<uint64_t> (st.st_size);
#endif
				if (used >= Log::FileLimit || static_cast<uint64_t> (size) > Log::FileLimit - used) return 0;
				std::streamsize written = 0;
				while (written < size)
				{
#ifdef _WIN32
					const auto remaining = static_cast<uint64_t> (size - written);
					const DWORD count = static_cast<DWORD> (std::min<uint64_t> (remaining, MAXDWORD));
					DWORD actual = 0;
					if (!WriteFile (m_File.Get (), data + written, count, &actual, nullptr) || !actual) break;
					written += static_cast<std::streamsize> (actual);
#else
					const auto remaining = static_cast<uint64_t> (size - written);
					const auto count = static_cast<size_t> (
						std::min<uint64_t> (remaining, static_cast<uint64_t> (std::numeric_limits<ssize_t>::max ())));
					const ssize_t actual = write (m_File.Get (), data + written, count);
					if (actual < 0 && errno == EINTR) continue;
					if (actual <= 0) break;
					written += static_cast<std::streamsize> (actual);
#endif
				}
				return written;
			}

			int_type overflow (int_type value) override
			{
				if (traits_type::eq_int_type (value, traits_type::eof ())) return traits_type::not_eof (value);
				const char ch = traits_type::to_char_type (value);
				return xsputn (&ch, 1) == 1 ? value : traits_type::eof ();
			}

			int sync () override { return 0; }

		private:
			NativeLogFile m_File;
		};

		class AppendLogStream final : public std::ostream
		{
		public:
			explicit AppendLogStream (NativeLogFile file)
				: std::ostream (nullptr)
				, m_Buffer (std::move (file))
			{
				rdbuf (&m_Buffer);
			}
			~AppendLogStream ()
			{
				flush ();
				rdbuf (nullptr);
			}

		private:
			AppendLogBuffer m_Buffer;
		};

#ifdef _WIN32
		bool CurrentUserSid (std::vector<BYTE> & buffer, PSID & sid)
		{
			HANDLE token = nullptr;
			if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) return false;
			const auto closeToken = i2p::modern::ScopeExit ([&] { CloseHandle (token); });
			DWORD size = 0;
			GetTokenInformation (token, TokenUser, nullptr, 0, &size);
			if (GetLastError () != ERROR_INSUFFICIENT_BUFFER || !size) return false;
			buffer.resize (size);
			if (!GetTokenInformation (token, TokenUser, buffer.data (), size, &size)) return false;
			sid = reinterpret_cast<TOKEN_USER *> (buffer.data ())->User.Sid;
			return IsValidSid (sid) != FALSE;
		}

		bool BuildPrivateLogDacl (PSECURITY_DESCRIPTOR & descriptor, PACL & dacl)
		{
			std::vector<BYTE> userBuffer;
			PSID userSid = nullptr;
			if (!CurrentUserSid (userBuffer, userSid)) return false;
			LPWSTR sidText = nullptr;
			if (!ConvertSidToStringSidW (userSid, &sidText)) return false;
			const auto freeSidText = i2p::modern::ScopeExit ([&] { LocalFree (sidText); });
			const std::wstring sddl = L"D:P(A;;FA;;;" + std::wstring (sidText) + L")(A;;FA;;;SY)";
			if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
					sddl.c_str (), SDDL_REVISION_1, &descriptor, nullptr))
				return false;
			BOOL present = FALSE, defaulted = FALSE;
			if (!GetSecurityDescriptorDacl (descriptor, &present, &dacl, &defaulted) || !present || !dacl)
			{
				LocalFree (descriptor);
				descriptor = nullptr;
				return false;
			}
			return true;
		}

		bool IsPrivateLogOwner (HANDLE handle, PSID expectedOwner)
		{
			PSID owner = nullptr;
			PSECURITY_DESCRIPTOR descriptor = nullptr;
			const DWORD result = GetSecurityInfo (
				handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &descriptor);
			const bool valid = result == ERROR_SUCCESS && owner && EqualSid (owner, expectedOwner);
			if (descriptor) LocalFree (descriptor);
			return valid;
		}

		bool IsRegularLogFile (HANDLE handle, BY_HANDLE_FILE_INFORMATION & info)
		{
			return GetFileType (handle) == FILE_TYPE_DISK && GetFileInformationByHandle (handle, &info)
				&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
				&& info.nNumberOfLinks == 1;
		}

		bool OpenLogDirectoryNoReparse (const std::filesystem::path & path, NativeLogFile & directory)
		{
			HANDLE handle = CreateFileW (path.c_str (), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (handle == INVALID_HANDLE_VALUE) return false;
			NativeLogFile candidate (handle);
			BY_HANDLE_FILE_INFORMATION info { };
			if (!GetFileInformationByHandle (candidate.Get (), &info)
				|| !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				|| (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
				return false;
			directory = std::move (candidate);
			return true;
		}

		bool SameFile (const BY_HANDLE_FILE_INFORMATION & left, const BY_HANDLE_FILE_INFORMATION & right)
		{
			return left.dwVolumeSerialNumber == right.dwVolumeSerialNumber
				&& left.nFileIndexHigh == right.nFileIndexHigh && left.nFileIndexLow == right.nFileIndexLow;
		}
#endif

		std::shared_ptr<std::ostream> OpenPrivateAppendLog (const std::string & path, std::string & error)
		{
			if (path.empty () || path.find ('\0') != std::string::npos)
			{
				error = "invalid path";
				return nullptr;
			}
			const std::filesystem::path target (path);
			if (!target.is_absolute () || target.filename ().empty () || target.filename () == "."
				|| target.filename () == "..")
			{
				error = "invalid path";
				return nullptr;
			}
#ifdef _WIN32
			// A named data stream shares the base file's security.
			if (target.relative_path ().native ().find (L':') != std::wstring::npos)
			{
				error = "invalid path";
				return nullptr;
			}
			std::vector<NativeLogFile> parentHandles;
			NativeLogFile directory;
			auto current = target.root_path ();
			if (current.empty () || !OpenLogDirectoryNoReparse (current, directory))
			{
				error = "can't securely open parent directory";
				return nullptr;
			}
			parentHandles.push_back (std::move (directory));
			for (const auto & component : target.parent_path ().relative_path ())
			{
				if (component.empty () || component == L".") continue;
				current /= component;
				NativeLogFile next;
				if (!OpenLogDirectoryNoReparse (current, next))
				{
					error = "parent path contains a non-directory or reparse point";
					return nullptr;
				}
				parentHandles.push_back (std::move (next));
			}

			PSECURITY_DESCRIPTOR descriptor = nullptr;
			PACL dacl = nullptr;
			if (!BuildPrivateLogDacl (descriptor, dacl))
			{
				error = "can't build private file security";
				return nullptr;
			}
			const auto freeDescriptor = i2p::modern::ScopeExit ([&] { LocalFree (descriptor); });
			SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
			HANDLE handle
				= CreateFileW (target.c_str (), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | READ_CONTROL | WRITE_DAC,
					FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &attributes, OPEN_ALWAYS,
					FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (handle == INVALID_HANDLE_VALUE)
			{
				error = "can't open file without following reparse points";
				return nullptr;
			}
			NativeLogFile file (handle);
			std::vector<BYTE> userBuffer;
			PSID userSid = nullptr;
			BY_HANDLE_FILE_INFORMATION info { };
			if (!CurrentUserSid (userBuffer, userSid) || !IsRegularLogFile (file.Get (), info)
				|| !IsPrivateLogOwner (file.Get (), userSid))
			{
				error = "file is not a private regular file owned by this user";
				return nullptr;
			}
			HANDLE namedHandle = CreateFileW (target.c_str (), FILE_READ_ATTRIBUTES,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			NativeLogFile named (namedHandle);
			BY_HANDLE_FILE_INFORMATION namedInfo { };
			if (namedHandle == INVALID_HANDLE_VALUE || !IsRegularLogFile (named.Get (), namedInfo)
				|| !SameFile (info, namedInfo))
			{
				error = "file path changed during secure open";
				return nullptr;
			}
			if (SetSecurityInfo (file.Get (), SE_FILE_OBJECT,
					DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, dacl, nullptr)
				!= ERROR_SUCCESS)
			{
				error = "can't apply private file security";
				return nullptr;
			}
			return std::make_shared<AppendLogStream> (std::move (file));
#else
			int directoryFlags = O_RDONLY;
#ifdef O_DIRECTORY
			directoryFlags |= O_DIRECTORY;
#else
			error = "directory no-follow support is unavailable";
			return nullptr;
#endif
#ifdef O_NOFOLLOW
			directoryFlags |= O_NOFOLLOW;
#else
			error = "path no-follow support is unavailable";
			return nullptr;
#endif
#ifdef O_CLOEXEC
			directoryFlags |= O_CLOEXEC;
#endif
			const auto root = target.root_path ();
			int directory = open (root.c_str (), directoryFlags);
			if (directory < 0)
			{
				error = "can't securely open root directory";
				return nullptr;
			}
			NativeLogFile parent (directory);
			for (const auto & component : target.parent_path ().relative_path ())
			{
				if (component.empty () || component == ".") continue;
				const auto name = component.string ();
				const int next = openat (parent.Get (), name.c_str (), directoryFlags);
				if (next < 0)
				{
					error = "parent path contains a non-directory or symlink";
					return nullptr;
				}
				parent = NativeLogFile (next);
			}
			int fileFlags = O_WRONLY | O_CREAT | O_APPEND | O_NONBLOCK;
#ifdef O_NOCTTY
			fileFlags |= O_NOCTTY;
#endif
#ifdef O_CLOEXEC
			fileFlags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
			fileFlags |= O_NOFOLLOW;
#endif
			const auto leaf = target.filename ().string ();
			const int fd = openat (parent.Get (), leaf.c_str (), fileFlags, S_IRUSR | S_IWUSR);
			if (fd < 0)
			{
				error = "can't open file without following symlinks";
				return nullptr;
			}
			NativeLogFile file (fd);
			struct stat descriptor { };
			struct stat named { };
			if (fstat (fd, &descriptor) != 0 || !S_ISREG (descriptor.st_mode) || descriptor.st_uid != geteuid ()
				|| descriptor.st_nlink != 1)
			{
				error = "file is not a private regular file owned by this user";
				return nullptr;
			}
			if (fstatat (parent.Get (), leaf.c_str (), &named, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG (named.st_mode)
				|| named.st_dev != descriptor.st_dev || named.st_ino != descriptor.st_ino
				|| named.st_uid != descriptor.st_uid || named.st_nlink != 1)
			{
				error = "file path changed during secure open";
				return nullptr;
			}
			if (fchmod (fd, S_IRUSR | S_IWUSR) != 0)
			{
				error = "can't apply private file mode";
				return nullptr;
			}
			return std::make_shared<AppendLogStream> (std::move (file));
#endif
		}
	} // namespace

	/*
	 * @brief Maps our loglevel to their symbolic name
	 */
	static const char * g_LogLevelStr[eNumLogLevels] = {
		"none", // eLogNone
		"critical", // eLogCritical
		"error", // eLogError
		"warn", // eLogWarning
		"info", // eLogInfo
		"debug" // eLogDebug
	};

	/*
	 * @brief Colorize log output -- array of terminal control sequences
	 * @note Using ISO 6429 (ANSI) color sequences
	 */
#ifdef _WIN32
	static const char * LogMsgColors[] = { "", "", "", "", "", "", "" };
#else /* UNIX */
	static const char * LogMsgColors[] = {
		"\033[1;32m", /* none:    green */
		"\033[1;41m", /* critical: red background */
		"\033[1;31m", /* error:   red */
		"\033[1;33m", /* warning: yellow */
		"\033[1;36m", /* info:    cyan */
		"\033[1;34m", /* debug:   blue */
		"\033[0m" /* reset */
	};
#endif

#ifndef _WIN32
	/*
	 * @brief Maps our log levels to syslog one
	 * @return syslog priority LOG_*, as defined in syslog.h
	 */
	static inline int GetSyslogPrio (enum LogLevel l)
	{
		int priority = LOG_DEBUG;
		switch (l)
		{
		case eLogNone: priority = LOG_CRIT; break;
		case eLogCritical: priority = LOG_CRIT; break;
		case eLogError: priority = LOG_ERR; break;
		case eLogWarning: priority = LOG_WARNING; break;
		case eLogInfo: priority = LOG_INFO; break;
		case eLogDebug: priority = LOG_DEBUG; break;
		default: priority = LOG_DEBUG; break;
		}
		return priority;
	}
#endif

	Log::Log ()
		: m_Destination (eLogStdout)
		, m_MinLevel (eLogInfo)
		, m_LogStream (nullptr)
		, m_Logfile ("")
		, m_TimeFormat ("%H:%M:%S")
		, m_IsRunning (false)
		, m_Thread (nullptr)
		, m_StartRequested (false)
		, m_RecentSequence (0)
	{
	}

	Log::~Log ()
	{
		// A logger that was never explicitly stopped must not leave a
		// joinable thread behind or lose its final buffered records.
		Stop ();
	}

	bool Log::SetOverride (size_t component, LogLevel level, unsigned seconds, Clock::time_point now) noexcept
	{
		if (component >= m_Overrides.size () || seconds > 900 || level < eLogWarning || level > eLogDebug) return false;
		const auto ticks = std::chrono::duration_cast<std::chrono::milliseconds> (now.time_since_epoch ()).count ();
		if (ticks < 0 || static_cast<uint64_t> (ticks) > (UINT64_MAX >> 8) - 900000u) return false;
		const auto expiry = static_cast<uint64_t> (ticks) + seconds * 1000u;
		m_Overrides[component].store (seconds ? (expiry << 8) | static_cast<uint64_t> (level) : 0);
		return true;
	}

	std::pair<LogLevel, unsigned> Log::Override (size_t component, Clock::time_point now) const noexcept
	{
		const auto packed = component < m_Overrides.size () ? m_Overrides[component].load () : 0;
		const auto ticks = std::chrono::duration_cast<std::chrono::milliseconds> (now.time_since_epoch ()).count ();
		if (ticks >= 0 && (packed >> 8) > static_cast<uint64_t> (ticks))
		{
			const auto ms = (packed >> 8) - static_cast<uint64_t> (ticks);
			if (ms <= 900000u)
				return { static_cast<LogLevel> (packed & 255u), static_cast<unsigned> ((ms + 999u) / 1000u) };
		}
		return { GetLogLevel (), 0u };
	}

	void Log::Start ()
	{
		std::lock_guard<std::mutex> l (m_LifecycleMutex);
		if (m_Thread || m_IsRunning.load (std::memory_order_relaxed)) return;
		for (auto & slot : m_Overrides) slot.store (0);
		{
			// The previous writer was joined before this generation starts.
			// Re-arm publication: a stale true value lets the new writer
			// drain and exit before Start publishes its running authority.
			std::lock_guard<std::mutex> start (m_StartMutex);
			m_StartRequested = false;
		}
		// Create the thread first, then publish the running flag. Run() waits
		// on m_StartCondition so it cannot observe a false flag and exit
		// early.
		m_Thread = std::make_unique<std::thread> (std::bind (&Log::Run, this));
		{
			std::lock_guard<std::mutex> start (m_StartMutex);
			m_StartRequested = true;
			m_IsRunning.store (true, std::memory_order_release);
		}
		m_StartCondition.notify_all ();
	}

	void Log::Stop ()
	{
		std::lock_guard<std::mutex> lifecycle (m_LifecycleMutex);
		for (auto & slot : m_Overrides) slot.store (0);
		const bool draining = static_cast<bool> (m_Thread);
		{
			std::lock_guard<std::mutex> start (m_StartMutex);
			// A producer either publishes before this point or loses
			// admission. Never hold this mutex while joining the writer.
			if (draining) m_AdmissionEpoch.fetch_add (1, std::memory_order_release);
			m_IsRunning.store (false, std::memory_order_relaxed);
		}
		m_StartCondition.notify_all ();
		m_Queue.WakeForStop ();
		if (m_Thread)
		{
			if (m_Thread->joinable ()) m_Thread->join ();
			m_Thread.reset ();
		}

		LogType destination;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			destination = m_Destination;
		}
		switch (destination)
		{
#ifndef _WIN32
		case eLogSyslog: closelog (); break;
#endif
		case eLogFile:
		case eLogStream: FlushStream (); break;
		default:
			/* do nothing */
			break;
		}
		if (draining) m_AdmissionEpoch.fetch_add (1, std::memory_order_release);
	}

	bool Log::ResetDestination ()
	{
		// Keep the same lifecycle -> destination lock order as
		// Start()/Stop(). The sink and stream may own external resources, so
		// release their last references after dropping m_LogMutex.
		std::shared_ptr<std::ostream> previousStream;
		SinkSnapshot previousSink;
		std::list<std::shared_ptr<LogMsg>> discarded;
		std::string defaultTimeFormat = "%H:%M:%S";
		std::lock_guard<std::mutex> lifecycle (m_LifecycleMutex);
		if (m_Thread || m_IsRunning.load (std::memory_order_acquire)) return false;
#ifndef _WIN32
		bool closeSyslog = false;
#endif
		{
			// A failed init can have queued records without ever starting
			// a writer. They must not be sent to a different destination
			// or become visible to the next administrative session.
			std::lock_guard admission (m_StartMutex);
			std::lock_guard recent (m_RecentMutex);
			std::lock_guard<std::mutex> destination (m_LogMutex);
			m_AdmissionEpoch.fetch_add (2, std::memory_order_release);
			m_Queue.GetWholeQueue (discarded);
			m_LocalDropped.fetch_add (discarded.size (), std::memory_order_relaxed);
			m_Recent.clear ();
#ifndef _WIN32
			closeSyslog = m_Destination == eLogSyslog;
#endif
			previousStream = std::move (m_LogStream);
			previousSink = std::move (m_Sink);
			m_Destination = eLogStdout;
			m_Logfile.clear ();
			m_TimeFormat.swap (defaultTimeFormat);
		}
#ifndef _WIN32
		if (closeSyslog) closelog ();
#endif
		(void)previousStream;
		(void)previousSink;
		return true;
	}

	void Log::SetLogLevel (const std::string & level)
	{
		static constexpr std::array<std::pair<std::string_view, LogLevel>, 6> levels { {
			{ "none", eLogNone },
			{ "critical", eLogCritical },
			{ "error", eLogError },
			{ "warn", eLogWarning },
			{ "info", eLogInfo },
			{ "debug", eLogDebug },
		} };
		const auto found = std::ranges::find_if (levels, [&level] (const auto & entry)
			{ return level.size () == entry.first.size () && text::detail::EqualKey (level, entry.first); });
		if (found == levels.end ())
		{
			LogPrint (eLogCritical, "Log: Unknown log level");
			return;
		}
		m_MinLevel.store (found->second, std::memory_order_relaxed);
		LogPrint (eLogInfo, "Log: Logging level set to ", found->first);
	}

	std::string Log::TimeAsString (std::time_t t)
	{
		std::string format;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			format = m_TimeFormat;
		}
		if (format.empty ()) return { };
		struct tm caltime { };
#ifdef _WIN32
		const bool converted = localtime_s (&caltime, &t) == 0;
#else
		const bool converted = localtime_r (&t, &caltime) != nullptr;
#endif
		char rendered[64] { };
		if (!converted || !strftime (rendered, sizeof (rendered), format.c_str (), &caltime))
			return std::to_string (static_cast<long long> (t));
		return text::Flatten (text::Redact (rendered), sizeof (rendered) - 1, false);
	}

	// Append hands the writer an independent, bounded copy. Snapshot
	// the destination under the mutex and release it before calling a
	// sink or touching the filesystem.
	void Log::Process (std::shared_ptr<LogMsg> msg) noexcept
	try
	{
		if (!msg) return;

		// Snapshot the destination under the lock, then release it before any
		// formatting or I/O. Reopen() can swap the stream concurrently
		// without waiting on the sink or a slow log device.
		SinkSnapshot sink;
		LogType destination;
		std::shared_ptr<std::ostream> stream;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			sink = m_Sink;
			destination = m_Destination;
			stream = m_LogStream;
		}
		if (sink)
		{
			(*sink) (msg->level, msg->timestamp, msg->text);
			return;
		}
		std::hash<std::thread::id> hasher;
		const auto short_tid = static_cast<unsigned> (hasher (msg->tid) % 1000);
		switch (destination)
		{
#ifndef _WIN32
		case eLogSyslog: syslog (GetSyslogPrio (msg->level), "[%03u] %s", short_tid, msg->text.c_str ()); break;
#endif
		case eLogFile:
			if (stream)
			{
				try
				{
					std::ostringstream line;
					line << TimeAsString (msg->timestamp) << "@" << short_tid << "/" << g_LogLevelStr[msg->level]
						 << " - " << msg->text << '\n';
					if (line) *stream << line.str () << std::flush;
					if (!line || !*stream) RecordLocalDrop ();
					std::lock_guard<std::mutex> lock (m_LogMutex);
					if (m_LogStream == stream) m_FileStatus = line && *stream ? "writing" : "degraded";
				}
				catch (...)
				{
					std::lock_guard lock (m_LogMutex);
					if (m_LogStream == stream) m_FileStatus = "degraded";
					RecordLocalDrop ();
				}
			}
			break;
		case eLogStream:
			if (stream)
				*stream << TimeAsString (msg->timestamp) << "@" << short_tid << "/" << g_LogLevelStr[msg->level]
						<< " - " << msg->text << std::endl;
			if (!stream || !*stream) RecordLocalDrop ();
			break;
		case eLogStdout:
		default:
			std::cout << TimeAsString (msg->timestamp) << "@" << short_tid << "/" << LogMsgColors[msg->level]
					  << g_LogLevelStr[msg->level] << LogMsgColors[eNumLogLevels] << " - " << msg->text << std::endl;
			if (!std::cout) RecordLocalDrop ();
			break;
		} // switch
	}
	catch (...)
	{
		// A formatter, ostream or external sink can throw. The delivery
		// is uncertain, so never retry it or choose another destination.
		RecordLocalDrop ();
	}

	void Log::FlushStream () noexcept
	try
	{
		std::shared_ptr<std::ostream> stream;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			stream = m_LogStream;
		}
		if (stream) stream->flush ();
	}
	catch (...)
	{
		// A failed stream may throw again during the final flush.
		// Its records are counted once at the point of delivery.
	}

	void Log::Run ()
	{
		i2p::util::SetThreadName ("Logging");

		{
			std::unique_lock<std::mutex> l (m_StartMutex);
			// A Stop() racing with thread creation must not leave Run() waiting
			// forever for a running flag that was already cleared. The request
			// bit stays true within this run; a later Start re-arms it only
			// after this writer has been joined.
			m_StartCondition.wait (l, [this] () { return m_StartRequested; });
		}

		Reopen ();
		while (m_IsRunning.load (std::memory_order_relaxed))
		{
			std::shared_ptr<LogMsg> msg;
			while ((msg = m_Queue.Get ())) Process (msg);
			FlushStream ();
			// WaitForData observes both queued records and m_IsRunning, so a
			// record queued before this call or a stop notification racing
			// with the check above cannot be missed.
			if (m_IsRunning.load (std::memory_order_relaxed))
				m_Queue.WaitForData (std::chrono::seconds (1), m_IsRunning);
		}

		// Stop() wakes the thread after clearing m_IsRunning. Drain and flush
		// messages queued during shutdown before the logger is joined.
		std::shared_ptr<LogMsg> msg;
		while ((msg = m_Queue.Get ())) Process (msg);
		FlushStream ();
	}

	std::string detail::FilterMessage (std::string_view input)
	{
		static_assert (LOG_QUEUE_MAX_TEXT == text::MaxInput);
		return text::Flatten (text::Redact (input), LOG_QUEUE_MAX_TEXT, true, text::Truncated);
	}

	// The writer, ring and synchronous diagnostic sink all consume a
	// filtered snapshot. Never retain the producer's shared string. A
	// small logical size can otherwise keep a large allocation alive, and
	// a caller retaining an alias could mutate an admitted record.
	void Log::Append (std::shared_ptr<i2p::log::LogMsg> & source) noexcept
	{
		AppendSnapshot (source.get (), m_AdmissionEpoch.load (std::memory_order_acquire));
	}

	void Log::AppendSnapshot (const LogMsg * source, uint64_t epoch) noexcept
	try
	{
		if (!source || static_cast<unsigned> (source->level) >= eNumLogLevels)
		{
			RecordLocalDrop ();
			return;
		}
		auto msg = std::make_shared<LogMsg> (source->level, source->timestamp,
			detail::FilterMessage (source->text));
		msg->tid = source->tid;
		const std::string diagnosticText = text::Flatten (msg->text, LOG_RECENT_TEXT_LIMIT, true);
		LogRecord record { 0, msg->timestamp, msg->level, diagnosticText };
		{
			std::lock_guard<std::mutex> l (m_RecentMutex);
			if (epoch != m_AdmissionEpoch.load (std::memory_order_acquire))
			{
				RecordLocalDrop ();
				return;
			}
			record.sequence = m_RecentSequence + 1;
			m_Recent.push_back (std::move (record));
			++m_RecentSequence;
			while (m_Recent.size () > LOG_RECENT_CAPACITY) m_Recent.pop_front ();
		}
		// The test diagnostic sink runs before the queue so a later abort
		// still leaves the record in the CI log. It is copied under the
		// lock and invoked after releasing it: the callback is not allowed
		// to call back into Log, but it must not be able to deadlock the
		// logging path either.
		SinkSnapshot diagnostic;
		if (m_HasSynchronousSink.load (std::memory_order_relaxed))
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			diagnostic = m_SynchronousSink;
		}
		if (diagnostic)
		{
			try
			{
				(*diagnostic) (msg->level, msg->timestamp, diagnosticText);
			}
			catch (...)
			{
				// A diagnostic sink must never be able to fail logging.
			}
		}
		std::lock_guard admission (m_StartMutex);
		if ((epoch & 1u) || epoch != m_AdmissionEpoch.load (std::memory_order_acquire))
			RecordLocalDrop ();
		else if (!m_Queue.PutIfBelow (std::move (msg), LOG_QUEUE_MAX_RECORDS))
		{
			RecordLocalDrop ();
			m_QueueDropped.fetch_add (1, std::memory_order_relaxed);
		}
	}
	catch (...)
	{
		RecordLocalDrop ();
	}

	void Log::SetSink (SinkFunction sink)
	{
		// Never copy or destroy a user-defined target under m_LogMutex.
		auto snapshot = sink ? std::make_shared<const SinkFunction> (std::move (sink)) : nullptr;
		std::lock_guard lock (m_LogMutex);
		m_Sink.swap (snapshot);
	}

	void Log::SetSynchronousSink (SinkFunction sink)
	{
		auto snapshot = sink ? std::make_shared<const SinkFunction> (std::move (sink)) : nullptr;
		std::lock_guard lock (m_LogMutex);
		m_SynchronousSink.swap (snapshot);
		m_HasSynchronousSink.store (static_cast<bool> (m_SynchronousSink), std::memory_order_relaxed);
	}

	std::vector<LogRecord> Log::GetRecent (uint64_t after, size_t max) const
	{
		std::vector<LogRecord> result;
		if (!max) return result;
		std::lock_guard<std::mutex> l (m_RecentMutex);
		result.reserve ((std::min) (max, m_Recent.size ()));
		for (const auto & record : m_Recent)
		{
			if (record.sequence <= after) continue;
			result.push_back (record);
			if (result.size () >= max) break;
		}
		return result;
	}

	void Log::SendTo (const std::string & path)
	{
		(void)TrySendTo (path);
	}

	bool Log::TrySendTo (const std::string & path) noexcept
	try
	{
		{
			std::lock_guard lock (m_LogMutex);
			if (m_Sink) return false;
		}
		// Resolve once before daemonization can change the working
		// directory. Preserve the components for the no-follow walk.
		if (path.empty () || path.find ('\0') != std::string::npos) return false;
		std::error_code pathError;
		const auto target = std::filesystem::absolute (std::filesystem::path (path), pathError);
		if (pathError || !target.is_absolute ()) return false;
		const auto absolute = target.string ();
		std::string error;
		auto os = OpenPrivateAppendLog (absolute, error);
		if (!os)
		{
			LogPrint (eLogCritical, "Log: Can't securely open file: ", error);
			return false;
		}
		return InstallFileStream (absolute, std::move (os), { });
	}
	catch (...)
	{
		// Path conversion can fail before the operating system call.
		return false;
	}

	bool Log::InstallFileStream (
		const std::string & path, std::shared_ptr<std::ostream> stream, const std::shared_ptr<std::ostream> & expected)
	{
		std::shared_ptr<std::ostream> previous;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			// Reopen() must not override a destination that another thread
			// installed while the replacement file was being opened.
			if (m_Sink || (expected && (m_Destination != eLogFile || m_Logfile != path || m_LogStream != expected)))
				return false;
			m_Logfile = path;
			m_FileStatus = "pending";
			previous = std::move (m_LogStream);
			m_Destination = eLogFile;
			m_LogStream = std::move (stream);
		}
		// previous is destroyed outside the lock so closing a slow log device
		// cannot stall a concurrent Reopen().
		return true;
	}

	void Log::SendTo (std::shared_ptr<std::ostream> os)
	{
		std::shared_ptr<std::ostream> previous;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			previous = std::move (m_LogStream);
			m_Destination = eLogStream;
			m_LogStream = std::move (os);
		}
	}

#ifndef _WIN32
	void Log::SendTo (const char * name, int facility)
	{
		if (m_MinLevel.load (std::memory_order_relaxed) == eLogNone) return;
		openlog (name, LOG_CONS | LOG_PID, facility);
		std::shared_ptr<std::ostream> previous;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			previous = std::move (m_LogStream);
			m_Destination = eLogSyslog;
			m_LogStream = nullptr;
		}
	}
#endif

	bool Log::Reopen () noexcept
	try
	{
		std::string logfile;
		std::shared_ptr<std::ostream> expected;
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			if (m_Sink || m_Destination != eLogFile || !m_LogStream) return false;
			expected = m_LogStream;
			logfile = m_Logfile;
		}
		if (logfile.empty ()) return false;
		// Open before taking the lock, then re-check the destination so a
		// concurrent SendTo() is never overwritten by this signal-thread
		// path.
		std::string error;
		auto os = OpenPrivateAppendLog (logfile, error);
		if (!os)
		{
			LogPrint (eLogCritical, "Log: Can't securely reopen file: ", error);
			return false;
		}
		return InstallFileStream (logfile, std::move (os), expected);
	}
	catch (...)
	{
		return false;
	}

	Log & Logger ()
	{
		// Intentionally leaked function-local singleton. Log records can be
		// emitted from destructors of other translation units whose order
		// relative to a static Log is unspecified. Keeping the object alive
		// guarantees Logger() remains usable during static destruction.
		static Log * logger = new Log ();
		return *logger;
	}

	static i2p::util::AtomicSharedPtr<const ThrowFunction> g_ThrowFunction;
	ThrowFunction GetThrowFunction ()
	{
		auto snapshot = g_ThrowFunction.Load ();
		return snapshot ? *snapshot : ThrowFunction { };
	}
	void SetThrowFunction (ThrowFunction f)
	{
		g_ThrowFunction.Store (f ? std::make_shared<const ThrowFunction> (std::move (f)) : nullptr);
	}

} // log
} // i2p
