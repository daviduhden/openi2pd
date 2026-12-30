/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: portable process/console startup for optional desktop clients.
 */

#include "ConsoleRuntime.h"
#include "../tui/TerminalText.h"

#include <climits>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace i2p::app
{
namespace
{
	std::atomic<std::atomic<bool> *> g_Stop { nullptr };
	static_assert (std::atomic<std::atomic<bool> *>::is_always_lock_free,
		"console stop publication requires a lock-free atomic pointer");

	void RequestStop () noexcept
	{
		if (auto * stop = g_Stop.load (std::memory_order_relaxed))
			stop->store (true, std::memory_order_relaxed);
	}

#ifdef _WIN32
	BOOL WINAPI ConsoleControlHandler (DWORD type)
	{
		// Restore the console through the normal shutdown path. Ctrl-C is
		// normally consumed as a raw key by TerminalWin32; close/logoff and
		// Ctrl-Break still arrive here.
		if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT
			|| type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT)
			RequestStop ();
		return TRUE;
	}

	bool WideToUtf8 (const wchar_t * value, std::size_t length, std::string & output)
	{
		if (!value) return false;
		if (!length)
		{
			output.clear ();
			return true;
		}
		if (length > static_cast<std::size_t> (INT_MAX)) return false;
		const int size = WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, value, static_cast<int> (length),
			nullptr, 0, nullptr, nullptr);
		if (size <= 0) return false;
		output.resize (static_cast<std::size_t> (size));
		return WideCharToMultiByte (CP_UTF8, WC_ERR_INVALID_CHARS, value, static_cast<int> (length), output.data (),
				   size, nullptr, nullptr)
			== size;
	}
#else
	void PosixStopHandler (int)
	{
		RequestStop ();
	}
#endif
}

ConsoleProcess::~ConsoleProcess ()
{
	Shutdown ();
}

bool ConsoleProcess::Prepare (std::atomic<bool> * stop) noexcept
{
	if (m_Prepared) return true;
#ifdef _WIN32
	g_Stop.store (stop, std::memory_order_relaxed);
	if (stop && !SetConsoleCtrlHandler (ConsoleControlHandler, TRUE))
	{
		g_Stop.store (nullptr, std::memory_order_relaxed);
		return false;
	}
	if (stop) m_StopHandler = true;
	m_OldOutputCodePage = GetConsoleOutputCP ();
	m_OldInputCodePage = GetConsoleCP ();
	if (m_OldOutputCodePage) (void)SetConsoleOutputCP (CP_UTF8);
	if (m_OldInputCodePage) (void)SetConsoleCP (CP_UTF8);
	m_Prepared = true;
	return true;
#else
	if (!::isatty (STDIN_FILENO) || !::isatty (STDOUT_FILENO)) return false;
	rlimit disabled { 0, 0 };
	if (::getrlimit (RLIMIT_CORE, &m_OldCore) != 0) return false;
	if (::setrlimit (RLIMIT_CORE, &disabled) != 0) return false;
	m_CoreSaved = true;
	const auto previousPipe = std::signal (SIGPIPE, SIG_IGN);
	if (previousPipe == SIG_ERR)
	{
		RestorePosix ();
		return false;
	}
	m_OldSigpipe = previousPipe;
	m_SigpipeSaved = true;
	if (stop)
	{
		g_Stop.store (stop, std::memory_order_relaxed);
		const auto previousTerm = std::signal (SIGTERM, PosixStopHandler);
		if (previousTerm == SIG_ERR)
		{
			RestorePosix ();
			return false;
		}
		m_OldSigterm = previousTerm;
		m_SigtermSaved = true;
		const auto previousHup = std::signal (SIGHUP, PosixStopHandler);
		if (previousHup == SIG_ERR)
		{
			RestorePosix ();
			return false;
		}
		m_OldSighup = previousHup;
		m_SighupSaved = true;
		const auto previousInt = std::signal (SIGINT, PosixStopHandler);
		if (previousInt == SIG_ERR)
		{
			RestorePosix ();
			return false;
		}
		m_OldSigint = previousInt;
		m_SigintSaved = true;
	}
	m_Prepared = true;
	return true;
#endif
}

#ifndef _WIN32
void ConsoleProcess::RestorePosix () noexcept
{
	if (m_SigintSaved)
	{
		(void)std::signal (SIGINT, m_OldSigint);
		m_SigintSaved = false;
	}
	if (m_SighupSaved)
	{
		(void)std::signal (SIGHUP, m_OldSighup);
		m_SighupSaved = false;
	}
	if (m_SigtermSaved)
	{
		(void)std::signal (SIGTERM, m_OldSigterm);
		m_SigtermSaved = false;
	}
	if (m_SigpipeSaved)
	{
		(void)std::signal (SIGPIPE, m_OldSigpipe);
		m_SigpipeSaved = false;
	}
	if (m_CoreSaved)
	{
		(void)::setrlimit (RLIMIT_CORE, &m_OldCore);
		m_CoreSaved = false;
	}
	g_Stop.store (nullptr, std::memory_order_relaxed);
}
#endif

bool ConsoleProcess::SetUtf8Locale () noexcept
{
#ifdef _WIN32
	// The terminal backend writes UTF-16 through WriteConsoleW; the locale is
	// still needed for CRT character classification and help text.
	if (!std::setlocale (LC_CTYPE, ".UTF-8")) (void)std::setlocale (LC_CTYPE, "");
	return true;
#else
	if (!std::setlocale (LC_CTYPE, "")) return false;
	if (!i2p::tui::terminal::text::HasUtf8Locale ()) (void)std::setlocale (LC_CTYPE, "C.UTF-8");
	if (!i2p::tui::terminal::text::HasUtf8Locale ()) (void)std::setlocale (LC_CTYPE, "en_US.UTF-8");
	return i2p::tui::terminal::text::HasUtf8Locale ();
#endif
}

void ConsoleProcess::Shutdown () noexcept
{
#ifdef _WIN32
	if (m_Prepared)
	{
		if (m_OldOutputCodePage) (void)SetConsoleOutputCP (static_cast<UINT> (m_OldOutputCodePage));
		if (m_OldInputCodePage) (void)SetConsoleCP (static_cast<UINT> (m_OldInputCodePage));
	}
	if (m_StopHandler)
	{
		(void)SetConsoleCtrlHandler (ConsoleControlHandler, FALSE);
		m_StopHandler = false;
	}
#else
	RestorePosix ();
#endif
	g_Stop.store (nullptr, std::memory_order_relaxed);
	m_Prepared = false;
}

std::vector<std::string> CommandLineArguments (int argc, char ** argv)
{
	std::vector<std::string> result;
#ifdef _WIN32
	(void)argc;
	(void)argv;
	int count = 0;
	LPWSTR * wide = CommandLineToArgvW (GetCommandLineW (), &count);
	struct Release
	{
		LPWSTR * value;
		~Release () { if (value) LocalFree (value); }
	} release { wide };
	if (!wide || count <= 0 || count > 4096) return result;
	try
	{
		result.reserve (static_cast<std::size_t> (count));
		for (int i = 0; i < count; ++i)
		{
			const auto length = wcslen (wide[i]);
			std::string value;
			if (!WideToUtf8 (wide[i], length, value)) return { };
			result.push_back (std::move (value));
		}
	}
	catch (...)
	{
		return { };
	}
#else
	if (argc <= 0 || argc > 4096 || !argv) return result;
	try
	{
		result.reserve (static_cast<std::size_t> (argc));
		for (int i = 0; i < argc; ++i)
		{
			if (!argv[i]) return { };
			result.emplace_back (argv[i]);
		}
	}
	catch (...)
	{
		return { };
	}
#endif
	return result;
}
}
