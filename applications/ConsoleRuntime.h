/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: portable process/console startup for optional desktop clients.
 */

#pragma once

#include <atomic>
#include <string>
#include <vector>
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

namespace i2p::app
{
/// Owns process startup state that must be restored on every exit path:
/// POSIX core-dump/signal policy or Windows console code page and control
/// handler. It deliberately does not initialize the terminal backend; callers
/// still create the shared Terminal session afterwards.
class ConsoleProcess final
{
public:
	ConsoleProcess () = default;
	~ConsoleProcess ();
	ConsoleProcess (const ConsoleProcess &) = delete;
	ConsoleProcess & operator= (const ConsoleProcess &) = delete;

	/// Reject redirected POSIX descriptors, disable core dumps and install
	/// stop handlers when @a stop is non-null. On Windows configure UTF-8
	/// console code pages and install a console control handler that only
	/// publishes @a stop; TerminalWin32 validates the actual console handles.
	bool Prepare (std::atomic<bool> * stop = nullptr) noexcept;

	/// Establish a UTF-8-capable C locale before text/terminal work.
	bool SetUtf8Locale () noexcept;

	void Shutdown () noexcept;

private:
	bool m_Prepared = false;
#ifdef _WIN32
	bool m_StopHandler = false;
	unsigned int m_OldOutputCodePage = 0;
	unsigned int m_OldInputCodePage = 0;
#else
	using SignalHandler = void (*) (int);
	void RestorePosix () noexcept;
	rlimit m_OldCore { };
	bool m_CoreSaved = false;
	SignalHandler m_OldSigpipe = nullptr;
	SignalHandler m_OldSigterm = nullptr;
	SignalHandler m_OldSighup = nullptr;
	SignalHandler m_OldSigint = nullptr;
	bool m_SigpipeSaved = false;
	bool m_SigtermSaved = false;
	bool m_SighupSaved = false;
	bool m_SigintSaved = false;
#endif
};

/// Authoritative UTF-8 arguments. On Windows the wide command line is parsed
/// with CommandLineToArgvW and converted with WC_ERR_INVALID_CHARS so paths,
/// account labels and arguments do not pass through the ANSI code page. On
/// POSIX argv is copied unchanged. Returns an empty vector on conversion or
/// allocation failure.
std::vector<std::string> CommandLineArguments (int argc, char ** argv);
}
