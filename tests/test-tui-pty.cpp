/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Drive the native terminal backends in a private pseudoterminal.
 * The only child under test is the i2pd-tui executable built by CMake.
 */

#include "TemporaryDirectory.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <bit>
#include <shellapi.h>
#if defined(PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE)
#define OPENI2PD_TEST_CONPTY
#endif
#elif defined(__linux__) || defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__APPLE__)
#define OPENI2PD_TEST_UNIX_PTY
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

#if defined(OPENI2PD_TEST_UNIX_PTY) || defined(OPENI2PD_TEST_CONPTY)
namespace
{
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using i2p::modern::ScopeExit;

struct Failure { const char * reason; };

void Require (bool ok, const char * reason)
{
	if (!ok) throw Failure { reason };
}

// Keep draining even after the byte limit. In particular older ConPTY hosts
// can block during resize or shutdown if the output pipe fills. Match only
// fixed UI text and mode sequences. Never copy a transcript into a CI log.
class Output final
{
public:
	explicit Output (auto read)
		: m_Buffer (256 * 1024)
		, m_Reader ([this, read] (std::stop_token stop)
			{
				std::array<char, 8192> bytes;
				while (!stop.stop_requested ())
				{
					const auto count = read (bytes);
					if (count == 0)
					{
						std::this_thread::sleep_for (5ms);
						continue;
					}
					std::lock_guard lock (m_Mutex);
					if (count < 0 || static_cast<size_t> (count) > m_Buffer.size () - m_Size)
						m_Failed = true;
					else
					{
						std::copy_n (bytes.data (), count, m_Buffer.data () + m_Size);
						m_Size += static_cast<size_t> (count);
					}
					m_Changed.notify_one ();
					if (count < 0) return;
				}
			})
	{
	}

	// Advance past every matched marker. A stale screen from the previous
	// interaction cannot satisfy the next wait, even across split reads.
	void Expect (std::string_view marker, const char * phase)
	{
		std::unique_lock lock (m_Mutex);
		size_t found = std::string_view::npos;
		const bool ready = m_Changed.wait_until (lock, m_Deadline, [&]
		{
			found = std::string_view (m_Buffer.data (), m_Size).find (marker, m_Offset);
			return m_Failed || found != std::string_view::npos;
		});
		Require (ready && !m_Failed, phase);
		m_Offset = found + marker.size ();
	}

	Clock::time_point Deadline () const { return m_Deadline; }

#ifdef OPENI2PD_TEST_UNIX_PTY
	void CheckRestoration ()
	{
		std::lock_guard lock (m_Mutex);
		const std::string_view bytes (m_Buffer.data (), m_Size);
		auto paired = [&] (std::string_view enter, std::string_view leave)
		{
			const auto begin = bytes.rfind (enter);
			const auto end = bytes.rfind (leave);
			return begin != bytes.npos && end != bytes.npos && begin < end;
		};
		Require (!m_Failed && paired ("\x1b[?1049h", "\x1b[?1049l"), "restore primary screen");
		Require (paired ("\x1b[?25l", "\x1b[?25h"), "restore visible cursor");
	}
#endif

private:
	const Clock::time_point m_Deadline = Clock::now () + 20s;
	std::vector<char> m_Buffer;
	size_t m_Size = 0, m_Offset = 0;
	bool m_Failed = false;
	std::mutex m_Mutex;
	std::condition_variable m_Changed;
	std::jthread m_Reader;
};

// Keep a command open across both resizes. Its diagnostic must survive
// the suspended layout. Only after canceling it can F2 open preferences.
void Exercise (Output & output, std::string_view profile, auto send, auto resize)
{
	output.Expect ("openi2pd", "initial frame");
	output.Expect (profile == "vi" ? "NORMAL" : profile, "keyboard profile");
	// Vi reserves digits for counts. Emacs can still use the legacy
	// shortcut prefix. All three profiles should reach the offline view.
	send (profile == "vi" ? "gi" : profile == "emacs" ? "\\4" : "4");
	output.Expect ("torrent state is unavailable", "disconnected torrent view");
	send (":");
	output.Expect ("COMMAND", "command editor");
#ifdef OPENI2PD_TEST_UNIX_PTY
	// This PTY advertises bracketed paste. A framed quit followed
	// by Enter cannot execute, and only Delete clears the refusal.
	send ("\x1b[200~q\x1b[201~\r");
	output.Expect ("Input rejected", "reject a pasted command");
	send ("\x1b[3~");
	// A partial control string consumes its payload until
	// cancellation. Ctrl-C must not also close the editor.
	send ("\x1b]title;q\r\x03");
	output.Expect ("Input rejected", "cancel an incomplete control string");
	send ("\x1b[3~");
#endif
	send ("xyzq\r");
	output.Expect ("arguments.", "invalid command");
	resize (32, 5);
	output.Expect ("Terminal too small", "suspended layout");
	resize (110, 30);
	output.Expect ("arguments.", "restored command editor");
	resize (32, 5);
	output.Expect ("Terminal too small", "suspend an active edit");
	send ("q");
	output.Expect ("Input rejected", "discard a suspended edit");
	resize (110, 30);
	output.Expect ("COMMAND", "restore the rejected editor");
	send ("\x07\x1bOQ"); // C-g, F2
	output.Expect ("Sequence", "preferences after cancellation");
	send ("s");
	output.Expect ("disabled", "disabled preference save");
	send ("\x07\x1b[23~"); // C-g, F11
	output.Expect ("F11 or C-g", "privacy screen");
	send ("\x07");
	output.Expect ("openi2pd", "privacy recovery");
	if (profile == "emacs")
	{
		send ("\x18" "b");
		output.Expect ("Command palette", "Emacs C-x b");
		send ("\x07\x18\x03"); // C-g, C-x C-c
	}
	else if (profile == "vi")
		send (":q\r");
	else
		send ("\x1b[21~"); // F10
}

#ifdef OPENI2PD_TEST_UNIX_PTY
termios Modes (int fd)
{
	termios modes { };
	Require (::tcgetattr (fd, &modes) == 0, "read PTY modes");
	return modes;
}

// Keep the slave open after exec so that the test can inspect the modes
// left by endwin(). Comparing the master's settings is not equivalent.
void Session (const fs::path & executable, const fs::path & home, const char * profile, bool interrupt = false)
{
	// Use the POSIX interface. The BSD and Darwin openpty declarations
	// share a header name with libi2pd/util.h on the test include path.
	const int master = ::posix_openpt (O_RDWR | O_NOCTTY);
	Require (master >= 0, "open PTY master");
	auto closeMaster = ScopeExit ([&] { ::close (master); });
	Require (::grantpt (master) == 0 && ::unlockpt (master) == 0, "prepare PTY slave");
	// Consume the library's borrowed name before starting any threads.
	const auto * name = ::ptsname (master);
	Require (name != nullptr, "identify PTY slave");
	const int slave = ::open (name, O_RDWR | O_NOCTTY);
	Require (slave >= 0, "open PTY slave");
	auto closeSlave = ScopeExit ([&] { ::close (slave); });
	winsize size { };
	size.ws_col = 120;
	size.ws_row = 32;
	Require (::ioctl (slave, TIOCSWINSZ, &size) == 0, "initial PTY size");
	const int flags = ::fcntl (master, F_GETFL);
	Require (flags >= 0 && ::fcntl (master, F_SETFL, flags | O_NONBLOCK) == 0, "nonblocking PTY");
	const auto before = Modes (slave);
	constexpr tcflag_t cooked = ECHO | ICANON | ISIG;
	Require ((before.c_lflag & cooked) == cooked, "initial PTY must be in cooked mode");

	const auto child = ::fork ();
	Require (child >= 0, "fork terminal client");
	if (!child)
	{
		::close (master);
		// A controlling process exiting on OpenBSD revokes access to its
		// terminal. Stay detached and deliver SIGWINCH explicitly instead.
		// Keep stderr on CTest's pipe so child sanitizer reports are visible.
		if (::setsid () < 0 || ::chdir (home.c_str ()) < 0) ::_exit (126);
		for (int fd = 0; fd <= STDOUT_FILENO; ++fd)
			if (::dup2 (slave, fd) < 0) ::_exit (126);
		if (slave > STDOUT_FILENO) ::close (slave);
		::execl (executable.c_str (), "i2pd-tui", "--lang=en", "--ascii", "--no-mouse", "--no-preferences",
			"--datadir=.", "--socket=missing/test.sock", "--keymap", profile, static_cast<char *> (nullptr));
		::_exit (127);
	}
	bool owned = true;
	int status = 0;
	auto reap = [&] (Clock::time_point until)
	{
		while (Clock::now () < until)
		{
			const auto result = ::waitpid (child, &status, WNOHANG);
			if (result == child) { owned = false; return true; }
			if (result < 0 && errno != EINTR)
			{
				if (errno == ECHILD) owned = false;
				return false;
			}
			std::this_thread::sleep_for (5ms);
		}
		return false;
	};
	auto stop = ScopeExit ([&]
	{
		if (!owned) return;
		::kill (child, SIGKILL);
		(void)reap (Clock::now () + 2s);
	});
	Output output ([master] (auto & bytes) -> int
	{
		const auto n = ::read (master, bytes.data (), bytes.size ());
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 0;
		return n > 0 ? static_cast<int> (n) : -1;
	});
	auto send = [&] (std::string_view keys)
	{
		while (!keys.empty () && Clock::now () < output.Deadline ())
		{
			const auto n = ::write (master, keys.data (), keys.size ());
			if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
			{
				std::this_thread::sleep_for (5ms);
				continue;
			}
			Require (n > 0, "write PTY keys");
			keys.remove_prefix (static_cast<size_t> (n));
		}
		Require (keys.empty (), "PTY input deadline");
	};
	auto resize = [&] (unsigned short columns, unsigned short rows)
	{
		size.ws_col = columns;
		size.ws_row = rows;
		Require (::ioctl (slave, TIOCSWINSZ, &size) == 0 && ::kill (child, SIGWINCH) == 0, "resize PTY");
	};
	output.Expect ("\x1b[?2004h", "enable bracketed paste");
	Require (!(Modes (slave).c_lflag & cooked), "raw PTY input");
	if (interrupt)
	{
		output.Expect ("openi2pd", "signal test startup");
		send (":");
		output.Expect ("COMMAND", "signal in editor");
		Require (::kill (child, SIGTERM) == 0, "signal terminal client");
	}
	else Exercise (output, profile, send, resize);
	output.Expect ("\x1b[?2004l", "disable bracketed paste");
	output.Expect ("\x1b[?1049l", "leave alternate screen");
	Require (reap (output.Deadline ()) && WIFEXITED (status) && WEXITSTATUS (status) == 0, "clean PTY client exit");
	output.CheckRestoration ();
	const auto after = Modes (slave);
	Require (before.c_lflag == after.c_lflag && before.c_iflag == after.c_iflag
		&& before.c_oflag == after.c_oflag && before.c_cflag == after.c_cflag
		&& ::cfgetispeed (&before) == ::cfgetispeed (&after) && ::cfgetospeed (&before) == ::cfgetospeed (&after)
		&& std::equal (std::begin (before.c_cc), std::end (before.c_cc), std::begin (after.c_cc)),
		"restore PTY modes and control characters");
}
#else
// This observer runs in the pseudoconsole and stays attached while the
// real TUI starts and exits. A ConPTY host on the other side of the pipes
// cannot inspect its client's input, output or cursor modes directly.
int Observe (const fs::path & executable, std::wstring_view profile)
{
	Require (profile == L"default" || profile == L"vi" || profile == L"emacs", "observer profile");
	const auto input = GetStdHandle (STD_INPUT_HANDLE), output = GetStdHandle (STD_OUTPUT_HANDLE);
	DWORD inputMode = 0, outputMode = 0;
	CONSOLE_CURSOR_INFO cursor { };
	Require (GetConsoleMode (input, &inputMode) && GetConsoleMode (output, &outputMode)
		&& GetConsoleCursorInfo (output, &cursor), "initial console modes");
	if (profile == L"vi")
	{
		// Exercise restoration of a cursor hidden by the caller.
		cursor.bVisible = FALSE;
		Require (SetConsoleCursorInfo (output, &cursor) != FALSE, "hide observer cursor");
	}
	std::wstring command = L"\"" + executable.native () + L"\" --lang=en --ascii --no-mouse --no-preferences"
		L" --datadir=. --socket=missing/test.sock --keymap=";
	command += profile;
	STARTUPINFOW startup { };
	startup.cb = sizeof (startup);
	PROCESS_INFORMATION process { };
	Require (CreateProcessW (executable.c_str (), command.data (), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
		&startup, &process) != FALSE, "start console client");
	CloseHandle (process.hThread);
	auto close = ScopeExit ([&] { CloseHandle (process.hProcess); });
	DWORD code = 1;
	Require (WaitForSingleObject (process.hProcess, 22000) == WAIT_OBJECT_0
		&& GetExitCodeProcess (process.hProcess, &code) && !code, "clean console client exit");
	DWORD current = 0;
	CONSOLE_CURSOR_INFO restored { };
	Require (GetConsoleMode (input, &current) && current == inputMode && GetConsoleMode (output, &current)
		&& current == outputMode && GetConsoleCursorInfo (output, &restored) && restored.dwSize == cursor.dwSize
		&& restored.bVisible == cursor.bVisible, "restore console modes and cursor");
	return 0;
}

// Resolve by name so an older Windows host reaches the explicit CTest
// skip instead of failing to load the test image before main().
struct ConPty
{
	HMODULE kernel = GetModuleHandleW (L"kernel32.dll");
	decltype (&CreatePseudoConsole) create = std::bit_cast<decltype (create)> (GetProcAddress (kernel, "CreatePseudoConsole"));
	decltype (&ResizePseudoConsole) resize = std::bit_cast<decltype (resize)> (GetProcAddress (kernel, "ResizePseudoConsole"));
	decltype (&ClosePseudoConsole) close = std::bit_cast<decltype (close)> (GetProcAddress (kernel, "ClosePseudoConsole"));
};

struct Pipe
{
	HANDLE reader = nullptr, writer = nullptr;
	Pipe () { Require (CreatePipe (&reader, &writer, nullptr, 4096) != FALSE, "create console pipe"); }
	Pipe (const Pipe &) = delete;
	Pipe & operator= (const Pipe &) = delete;
	~Pipe () { Close (reader); Close (writer); }
	static void Close (HANDLE & handle)
	{
		if (handle) CloseHandle (handle);
		handle = nullptr;
	}
};

void Session (const ConPty & api, const fs::path & observer, const fs::path & executable, const fs::path & home,
	std::string_view profile)
{
	Pipe input, output;
	HPCON console = nullptr;
	Require (SUCCEEDED (api.create ({ 120, 32 }, input.reader, output.writer, 0, &console)), "create ConPTY");
	auto shutdown = ScopeExit ([&]
	{
		// The output reader joins before this guard. Close its pipe before
		// ClosePseudoConsole to avoid blocking on older versions of Windows.
		Pipe::Close (output.reader);
		Pipe::Close (input.writer);
		api.close (console);
	});
	SIZE_T bytes = 0;
	InitializeProcThreadAttributeList (nullptr, 1, 0, &bytes);
	Require (bytes != 0, "size ConPTY attributes");
	std::vector<BYTE> storage (bytes);
	STARTUPINFOEXW startup { };
	startup.StartupInfo.cb = sizeof (startup);
	// With STARTF_USESTDHANDLES and NULL handles the kernel does not
	// duplicate this test process's redirected stdout/stderr into the
	// observer; ConPTY supplies the pseudo console handles instead.
	startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (storage.data ());
	Require (InitializeProcThreadAttributeList (startup.lpAttributeList, 1, 0, &bytes) != FALSE, "ConPTY attributes");
	auto release = ScopeExit ([&] { DeleteProcThreadAttributeList (startup.lpAttributeList); });
	Require (UpdateProcThreadAttribute (startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
		console, sizeof (console), nullptr, nullptr) != FALSE, "attach ConPTY");

	// Both observer and client must die if the driver times out. Assign
	// the suspended observer before allowing it to create its child.
	const auto job = CreateJobObjectW (nullptr, nullptr);
	Require (job != nullptr, "create terminal job");
	auto close = ScopeExit ([&] { CloseHandle (job); });
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy { };
	policy.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	Require (SetInformationJobObject (job, JobObjectExtendedLimitInformation, &policy, sizeof (policy)) != FALSE,
		"contain console processes");
	auto command = L"\"" + observer.native () + L"\" --observe \"" + executable.native () + L"\" "
		+ std::wstring (profile.begin (), profile.end ());
	PROCESS_INFORMATION process { };
	Require (CreateProcessW (observer.c_str (), command.data (), nullptr, nullptr, FALSE,
		EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED, nullptr, home.c_str (), &startup.StartupInfo, &process)
		!= FALSE, "start console observer");
	auto stop = ScopeExit ([&]
	{
		if (WaitForSingleObject (process.hProcess, 0) != WAIT_OBJECT_0)
		{
			TerminateJobObject (job, 1);
			TerminateProcess (process.hProcess, 1);
			WaitForSingleObject (process.hProcess, 2000);
		}
		CloseHandle (process.hThread);
		CloseHandle (process.hProcess);
	});
	Pipe::Close (input.reader);
	Pipe::Close (output.writer);
	Output transcript ([&] (auto & buffer) -> int
	{
		DWORD available = 0, count = 0;
		if (!PeekNamedPipe (output.reader, nullptr, 0, nullptr, &available, nullptr)) return -1;
		if (!available) return 0;
		const auto size = std::min (available, static_cast<DWORD> (buffer.size ()));
		return ReadFile (output.reader, buffer.data (), size, &count, nullptr) ? static_cast<int> (count) : -1;
	});
	Require (AssignProcessToJobObject (job, process.hProcess) && ResumeThread (process.hThread) != static_cast<DWORD> (-1),
		"start contained observer");
	auto send = [&] (std::string_view keys)
	{
		// The entire script fits in the 4096-byte pipe without a read.
		DWORD written = 0;
		Require (WriteFile (input.writer, keys.data (), static_cast<DWORD> (keys.size ()), &written, nullptr)
			&& written == keys.size (), "write ConPTY keys");
	};
	auto resize = [&] (SHORT columns, SHORT rows)
	{
		Require (SUCCEEDED (api.resize (console, { columns, rows })), "resize ConPTY");
	};
	Exercise (transcript, profile, send, resize);
	const auto remaining = std::chrono::ceil<std::chrono::milliseconds> (transcript.Deadline () - Clock::now ());
	DWORD code = 1;
	Require (remaining > 0ms && WaitForSingleObject (process.hProcess, static_cast<DWORD> (remaining.count ())) == WAIT_OBJECT_0
		&& GetExitCodeProcess (process.hProcess, &code) && !code, "console client exit and mode restoration");
}
#endif
} // namespace

int main (int argc, char ** argv)
try
{
#ifdef OPENI2PD_TEST_CONPTY
	(void)argv;
	auto args = CommandLineToArgvW (GetCommandLineW (), &argc);
	Require (args != nullptr, "read Windows arguments");
	auto free = ScopeExit ([&] { LocalFree (args); });
	if (argc == 4 && std::wstring_view (args[1]) == L"--observe") return Observe (args[2], args[3]);
	const ConPty api;
	if (!api.create || !api.resize || !api.close)
	{
		std::fputs ("SKIP: Windows host lacks ConPTY support\n", stderr);
		return 77;
	}
	Require (argc == 2, "expected path to i2pd-tui");
	const auto executable = fs::absolute (args[1]);
	const auto observer = fs::absolute (args[0]);
#else
	Require (argc == 2, "expected path to i2pd-tui");
	const auto executable = fs::absolute (argv[1]);
#endif
	const i2p::test::TemporaryDirectory temporary;
	const auto & home = temporary.Path ();
#ifdef OPENI2PD_TEST_CONPTY
	for (const auto * variable : { L"LOCALAPPDATA", L"APPDATA", L"USERPROFILE", L"HOME" })
		Require (SetEnvironmentVariableW (variable, home.c_str ()) != FALSE, "private Windows profile");
#else
	// A numeric PID remains ours to signal only until waitpid reaps it.
	// Do not inherit an auto-reaping SIGCHLD disposition from a launcher.
	struct sigaction lifecycle { };
	lifecycle.sa_handler = SIG_DFL;
	Require (::sigemptyset (&lifecycle.sa_mask) == 0 && ::sigaction (SIGCHLD, &lifecycle, nullptr) == 0,
		"retain PTY child wait authority");
	Require (::setenv ("HOME", home.c_str (), 1) == 0 && ::setenv ("XDG_CONFIG_HOME", home.c_str (), 1) == 0
		&& ::setenv ("TERM", "xterm-256color", 1) == 0 && ::unsetenv ("LINES") == 0 && ::unsetenv ("COLUMNS") == 0
		&& ::unsetenv ("TERMINFO") == 0 && ::unsetenv ("TERMINFO_DIRS") == 0 && ::unsetenv ("TERMCAP") == 0,
		"private Unix terminal environment");
#endif
	for (const char * profile : { "default", "vi", "emacs" })
	{
		std::fprintf (stderr, "test-tui-pty: %s\n", profile);
#ifdef OPENI2PD_TEST_CONPTY
		Session (api, observer, executable, home, profile);
#else
		Session (executable, home, profile);
#endif
	}
#ifdef OPENI2PD_TEST_UNIX_PTY
	std::fputs ("test-tui-pty: SIGTERM\n", stderr);
	Session (executable, home, "default", true);
#endif
	Require (fs::is_empty (home), "unexpected writes in private profile");
	return 0;
}
catch (const Failure & failure)
{
	std::fprintf (stderr, "test-tui-pty: %s failed\n", failure.reason);
	return 1;
}
catch (...)
{
	std::fputs ("test-tui-pty: terminal fixture failed\n", stderr);
	return 1;
}
#else
int main ()
{
	std::fputs ("SKIP: this platform or SDK lacks a supported PTY interface\n", stderr);
	return 77;
}
#endif
