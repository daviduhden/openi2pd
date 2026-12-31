/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: UnixDaemon.
 *
 * Implements the UNIX daemon lifecycle: optional fork/setsid
 * daemonisation with a readiness pipe, pidfile locking and rlimit
 * setup, signal-driven reload and shutdown, and graceful tunnel
 * draining. On OpenBSD it spawns every privilege-separated worker while
 * the core is still unpledged, installs a first pledge with "unveil",
 * applies the validated unveil rules, and then drops to the fixed
 * runtime pledge. No phase grants "exec" or "error": a restricted
 * process never executes another image. The runtime promise set is
 * built from the same table and must be a subset of the first set;
 * `openbsd.pledge_file` selects a validated subset of the runtime base
 * that must retain the promises required by the configured window.
 */

#include "Daemon.h"

#ifndef _WIN32

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include "Random.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <thread>
#include <chrono>
#include <utility>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/resource.h>

#ifdef __OpenBSD__
#include <algorithm>
#include <filesystem>
#include <string_view>
#include <fstream>
#include <vector>
#include <cerrno>
#include <limits.h>
#include <map>
#include <syslog.h>
#include <pthread.h>
#endif

#include "Config.h"
#include "FS.h"
#include "Log.h"
#include "Tunnel.h"
#include "RouterContext.h"
#include "ClientContext.h"
#include "Transports.h"
#include "util.h"
#ifndef I2PD_NO_PRIVSEP
#include "../privsep/Worker.h"
#endif
#ifdef __OpenBSD__
// These declarations are platform-free and remain available in an
// I2PD_NO_PRIVSEP build: the runtime pledge, the promise table and the
// worker identity are still part of the core's own sandbox contract.
#include "../privsep/OpenBSDSandbox.h"
#include "../privsep/Supervisor.h"
#if !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
#include "../privsep/TorrentStorage.h"
#endif
#endif

namespace
{
// Owns a short-lived file descriptor for the daemon startup paths. It
// is local to this translation unit: the daemon only needs
// deterministic close-on-return, not a general-purpose global
// descriptor type.
class UniqueFd
{
public:
	UniqueFd () = default;
	explicit UniqueFd (int fd)
		: m_Fd (fd)
	{
	}
	~UniqueFd () { Reset (); }

	UniqueFd (const UniqueFd &) = delete;
	UniqueFd & operator= (const UniqueFd &) = delete;

	UniqueFd (UniqueFd && other) noexcept
		: m_Fd (other.Release ())
	{
	}
	UniqueFd & operator= (UniqueFd && other) noexcept
	{
		if (this != &other) Reset (other.Release ());
		return *this;
	}

	int Get () const { return m_Fd; }
	bool IsValid () const { return m_Fd >= 0; }
	int Release ()
	{
		int fd = m_Fd;
		m_Fd = -1;
		return fd;
	}
	void Reset (int fd = -1)
	{
		if (m_Fd >= 0) close (m_Fd);
		m_Fd = fd;
	}

private:
	int m_Fd = -1;
};
}

#ifdef __OpenBSD__
// Blocked before service threads are created; consumed only by run().
static sigset_t daemonSignals;

static bool SignalError (const char * operation, int error)
{
	std::cerr << "Daemon: " << operation << ": " << strerror (error) << std::endl;
	syslog (LOG_DAEMON | LOG_ERR, "Daemon: %s: %s", operation, strerror (error));
	return false;
}

// Bounded, non-secret startup notice. The logger thread has not started
// yet, so stderr and syslog are the only destinations available.
static void WarnBeforeLogger (const std::string & message)
{
	std::cerr << message << std::endl;
	syslog (LOG_DAEMON | LOG_WARNING, "%s", message.c_str ());
}
#endif

// A handler may run on a different thread from the daemon loop.
// Only lock-free atomic operations are safe inside a signal handler.
static_assert (std::atomic<bool>::is_always_lock_free);
static constinit std::atomic<bool> g_PendingSignals[NSIG] { };

/*
 * Async-signal-safe handler shared by the daemon's installed
 * dispositions.
 * The handler records the signal and restores errno. Effects (reload, log
 * reopen, graceful drain, exit) run in HandlePendingSignals()
 * on the daemon loop. Coalescing repeated signals into one slot is
 * intentional: a signal storm must not queue unbounded work, and the
 * loop re-checks router state before acting.
 */
void handle_signal (int sig)
{
	int savedErrno = errno;
	if (sig > 0 && sig < NSIG) g_PendingSignals[sig].store (true, std::memory_order_relaxed);
	errno = savedErrno;
}

// Remove the PID file only if the path still names the inode we locked.
// A stale path may have been replaced by a symlink or an unrelated file
// while the daemon was starting or shutting down.
static bool RemovePidFile (int fd, const std::string & path)
{
	if (fd < 0 || path.empty ()) return false;
	struct stat opened { }, named { };
	if (fstat (fd, &opened) != 0 || lstat (path.c_str (), &named) != 0) return false;
	if (!S_ISREG (opened.st_mode) || !S_ISREG (named.st_mode) || opened.st_dev != named.st_dev
		|| opened.st_ino != named.st_ino)
		return false;
	return unlink (path.c_str ()) == 0;
}

// A configured PID path may name unrelated data. Only reuse an
// empty file or a complete decimal record emitted by the daemon.
static bool CanReusePidFile (int fd, const struct stat & named)
{
	struct stat guard { };
	const auto path = i2p::fs::DataDirPath ("i2pd.lock");
	if (lstat (path.c_str (), &guard) != 0 || (guard.st_dev == named.st_dev && guard.st_ino == named.st_ino))
		return false;
	if (named.st_size == 0) return true;
	char previous[16] { };
	if (named.st_size < 2 || named.st_size > static_cast<off_t> (sizeof (previous))) return false;
	const auto size = static_cast<size_t> (named.st_size);
	if (pread (fd, previous, size, 0) != named.st_size || previous[size - 1] != '\n') return false;
	for (size_t i = 0; i + 1 < size; ++i)
		if (previous[i] < '0' || previous[i] > '9') return false;
	return true;
}

static void HandlePendingSignals ()
{
	// A pending stop takes precedence over a simultaneous reload.
	if (g_PendingSignals[SIGTERM].exchange (false, std::memory_order_relaxed))
	{
		i2p::util::RestartPolicy ().Stop ();
		Daemon.running = 0;
		return;
	}
	for (int sig = 1; sig < NSIG; sig++)
	{
		if (!g_PendingSignals[sig].exchange (false, std::memory_order_relaxed)) continue;
		switch (sig)
		{
		case SIGHUP:
			LogPrint (eLogInfo, "Daemon: Got SIGHUP, reopening tunnel configuration...");
			i2p::client::context.ReloadConfig ();
			break;
		case SIGUSR1:
			LogPrint (eLogInfo, "Daemon: Got SIGUSR1, reopening logs...");
			i2p::log::Logger ().Reopen ();
			break;
		case SIGINT:
			i2p::util::RestartPolicy ().Stop ();
			if (i2p::context.AcceptsTunnels () && Daemon.gracefulShutdownInterval.load () == 0)
			{
				// Route the signal-driven drain through the shared entry point so
				// the transit policy that was in force is recorded: a later
				// ADMIN SHUTDOWN CANCEL then restores it instead of leaving
				// transit acceptance disabled for the rest of the run.
				if (!Daemon.BeginGracefulShutdown ()) Daemon.running = 0; // Exit loop
			}
			else
				Daemon.running = 0;
			break;
		case SIGTERM:
			i2p::util::RestartPolicy ().Stop ();
			// Prompt ordered shutdown: stop accepting work, stop the owned
			// workers and flush state. SIGINT is the slower transit-tunnel
			// drain. SIGABRT is deliberately not handled: an abort must keep
			// its default disposition so a crash exits as a failure and the
			// service manager can restart it.
			Daemon.running = 0; // Exit loop
			break;
		case SIGPIPE: LogPrint (eLogInfo, "SIGPIPE received"); break;
		case SIGTSTP:
			LogPrint (eLogInfo, "Daemon: Got SIGTSTP, disconnecting from network...");
			i2p::transport::transports.SetOnline (false);
			break;
		case SIGCONT:
			LogPrint (eLogInfo, "Daemon: Got SIGCONT, restoring connection to network...");
			i2p::transport::transports.SetOnline (true);
			break;
		}
	}
}

// The self-daemonizing parent waits for a single status byte from the
// child. The child only reports success after the pidfile lock, sandbox
// setup, logger startup and Daemon_Singleton::start() have all
// completed. The first NetDb start can synchronously reseed, so the
// timeout must cover a slow network download rather than killing a
// healthy but still-starting router.
static constexpr int DAEMON_READY_TIMEOUT_MS = 5 * 60 * 1000;

enum class DaemonReadyStatus
{
	Ready,
	Failed,
	TimedOut
};

static DaemonReadyStatus WaitForDaemonReady (int fd)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (DAEMON_READY_TIMEOUT_MS);
	for (;;)
	{
		auto remaining
			= std::chrono::duration_cast<std::chrono::milliseconds> (deadline - std::chrono::steady_clock::now ())
				  .count ();
		if (remaining <= 0)
		{
			std::cerr << "i2pd: daemon startup timed out" << std::endl;
			return DaemonReadyStatus::TimedOut;
		}
		struct pollfd pfd { };
		pfd.fd = fd;
		pfd.events = POLLIN;
		int result = poll (&pfd, 1, static_cast<int> (remaining));
		if (result == 0)
		{
			std::cerr << "i2pd: daemon startup timed out" << std::endl;
			return DaemonReadyStatus::TimedOut;
		}
		if (result < 0)
		{
			if (errno == EINTR) continue;
			std::cerr << "i2pd: daemon readiness wait: " << strerror (errno) << std::endl;
			return DaemonReadyStatus::Failed;
		}

		char status = 0;
		ssize_t n;
		do n = read (fd, &status, 1);
		while (n < 0 && errno == EINTR);
		if (n == 1)
		{
			if (status == '1') return DaemonReadyStatus::Ready;
			std::cerr << "i2pd: daemon failed to start; see syslog for details" << std::endl;
			return DaemonReadyStatus::Failed;
		}
		if (n < 0)
			std::cerr << "i2pd: daemon readiness read: " << strerror (errno) << std::endl;
		else
			std::cerr << "i2pd: daemon exited before reporting readiness" << std::endl;
		return DaemonReadyStatus::Failed;
	}
}

// Writes a failure status unless the child reaches the successful ready
// point. This makes every early return in start() propagate to the
// waiting parent. The notifier owns the write end, so closing it is not
// duplicated elsewhere.
class DaemonReadyNotifier
{
public:
	explicit DaemonReadyNotifier (UniqueFd fd)
		: m_Fd (std::move (fd))
	{
	}
	~DaemonReadyNotifier () { Notify ('0'); }

	DaemonReadyNotifier (const DaemonReadyNotifier &) = delete;
	DaemonReadyNotifier & operator= (const DaemonReadyNotifier &) = delete;

	void Ready () { Notify ('1'); }

private:
	void Notify (char status)
	{
		if (!m_Fd.IsValid ()) return;
		ssize_t written;
		do written = write (m_Fd.Get (), &status, 1);
		while (written < 0 && errno == EINTR);
		m_Fd.Reset ();
	}

	UniqueFd m_Fd;
};

namespace i2p
{
namespace util
{
	bool DaemonUnix::start ()
	{
		pidFH = -1; // no PID lock yet
		UniqueFd readyFd;
		if (isDaemon)
		{
			int readyPipe[2];
			if (pipe (readyPipe) != 0)
			{
				LogPrint (eLogError, "Daemon: Could not create readiness pipe: ", strerror (errno));
				std::cerr << "i2pd: Could not create readiness pipe: " << strerror (errno) << std::endl;
				return false;
			}
			UniqueFd readEnd (readyPipe[0]);
			UniqueFd writeEnd (readyPipe[1]);
			for (int fd : readyPipe)
			{
				if (fcntl (fd, F_SETFD, FD_CLOEXEC) != -1) continue;
				LogPrint (eLogError, "Daemon: Could not set close-on-exec on readiness pipe: ", strerror (errno));
				std::cerr << "i2pd: Could not set close-on-exec on readiness pipe: " << strerror (errno) << std::endl;
				return false;
			}

			pid_t pid = fork ();
			if (pid > 0) // parent
			{
				// The child owns the write end; close ours before waiting so
				// the read reports EOF if the child exits without reporting.
				writeEnd.Reset ();
				DaemonReadyStatus status = WaitForDaemonReady (readEnd.Get ());
				readEnd.Reset ();
				if (status == DaemonReadyStatus::TimedOut)
				{
					// Startup can block before the daemon installs its signal
					// handling. SIGKILL guarantees a timed-out child cannot
					// keep running after the parent reported failure.
					kill (pid, SIGKILL);
				}
				// Do not run atexit handlers or flush duplicated buffers in
				// the parent after fork; the child owns the service state.
				_exit (status == DaemonReadyStatus::Ready ? EXIT_SUCCESS : EXIT_FAILURE);
			}

			if (pid < 0) // error
			{
				int error = errno;
				readEnd.Reset ();
				writeEnd.Reset ();
				LogPrint (eLogError, "Daemon: Could not fork: ", strerror (error));
				std::cerr << "i2pd: Could not fork: " << strerror (error) << std::endl;
				return false;
			}

			readEnd.Reset ();
			readyFd = std::move (writeEnd);
		}
		// A daemon child only reports success after
		// Daemon_Singleton::start(). The notifier is created before the
		// remaining daemonization steps, so a setsid(), chdir() or freopen()
		// failure also reaches the waiting parent instead of leaving it to
		// time out.
		DaemonReadyNotifier ready (std::move (readyFd));

		if (isDaemon)
		{
			// child
			umask (S_IWGRP | S_IRWXO); // 0027
			int sid = setsid ();
			if (sid < 0)
			{
				LogPrint (eLogError, "Daemon: Could not create process group.");
				std::cerr << "i2pd: Could not create process group." << std::endl;
				return false;
			}
			std::string d = i2p::fs::GetDataDir ();
			if (chdir (d.c_str ()) != 0)
			{
				LogPrint (eLogError, "Daemon: Could not chdir: ", strerror (errno));
				std::cerr << "i2pd: Could not chdir: " << strerror (errno) << std::endl;
				return false;
			}

			// point std{in,out,err} descriptors to /dev/null
			if (!freopen ("/dev/null", "r", stdin) || !freopen ("/dev/null", "w", stdout)
				|| !freopen ("/dev/null", "w", stderr))
			{
				LogPrint (eLogError, "Daemon: Could not redirect standard descriptors: ", strerror (errno));
				return false;
			}
		}

		// set proc limits
		struct rlimit limit;
		uint16_t nfiles;
		i2p::config::GetOption ("limits.openfiles", nfiles);
		if (getrlimit (RLIMIT_NOFILE, &limit) != 0)
		{
			LogPrint (eLogError, "Daemon: Can't get max number of open files: ", strerror (errno));
		}
		else if (nfiles == 0)
		{
			LogPrint (eLogInfo, "Daemon: Using system limit in ", limit.rlim_cur, " max open files");
		}
		else if (nfiles <= limit.rlim_max)
		{
			limit.rlim_cur = nfiles;
			if (setrlimit (RLIMIT_NOFILE, &limit) == 0)
			{
				LogPrint (eLogInfo, "Daemon: Set max number of open files to ", nfiles, " (system limit is ",
					limit.rlim_max, ")");
			}
			else
			{
				LogPrint (eLogError, "Daemon: Can't set max number of open files: ", strerror (errno));
			}
		}
		else
		{
			LogPrint (eLogError, "Daemon: limits.openfiles exceeds system limit: ", limit.rlim_max);
		}
		uint32_t cfsize;
		i2p::config::GetOption ("limits.coresize", cfsize);
		if (cfsize) // core file size set
		{
			uint64_t coreSize = (uint64_t)cfsize * 1024;
			if (getrlimit (RLIMIT_CORE, &limit) != 0)
				LogPrint (eLogError, "Daemon: Can't get max size of coredump: ", strerror (errno));
			else if (coreSize <= limit.rlim_max)
			{
				limit.rlim_cur = coreSize;
				if (setrlimit (RLIMIT_CORE, &limit) != 0)
				{
					LogPrint (eLogError, "Daemon: Can't set max size of coredump: ", strerror (errno));
				}
				else
				{
					LogPrint (eLogInfo, "Daemon: Set max size of core files to ", cfsize, "Kb");
				}
			}
			else
			{
				LogPrint (eLogError, "Daemon: limits.coresize exceeds system limit: ", limit.rlim_max);
			}
		}

		// Pidfile
		// The descriptor must stay open for the lifetime of the daemon
		// because closing any descriptor for the same file can release
		// this process's traditional record locks.

		// Until startup succeeds the pidfile descriptor is owned by this
		// guard; every early return closes it without duplicating close()
		// calls.
		UniqueFd pidFile;

		// Close and remove the PID file if startup fails after locking it.
		auto abortStart = [this, &pidFile] ()
		{
			// If startup failed after Log::Start(), join the logger thread
			// here. Log::~Log() deletes a joinable std::thread, which would
			// call std::terminate() during exit.
			i2p::log::Logger ().Stop ();
#if defined(__OpenBSD__) && !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
			i2p::privsep::ClearPreparedTorrentStorage ();
#endif
			StopPrivsepWorkers ();
			if (pidFile.IsValid ())
			{
				// Keep the descriptor open until the identity check is done.
				RemovePidFile (pidFile.Get (), pidfile);
				pidFile.Reset ();
			}
			return false;
		};

		i2p::config::GetOption ("pidfile", pidfile);
		if (pidfile == "")
		{
			pidfile = i2p::fs::DataDirPath ("i2pd.pid");
		}
		if (pidfile != "")
		{
			if (pidfile.find ('\0') != pidfile.npos)
			{
				LogPrint (eLogError, "Daemon: Invalid pid file path");
				std::cerr << "i2pd: Invalid pid file path" << std::endl;
				return false;
			}
			int flags = O_RDWR | O_CREAT | O_CLOEXEC | O_NONBLOCK | O_NOCTTY;
#ifdef O_NOFOLLOW
			// Do not follow a symlink planted in a writable directory.
			flags |= O_NOFOLLOW;
#endif
			pidFile.Reset (open (pidfile.c_str (), flags, 0600));
			if (!pidFile.IsValid ())
			{
				const auto error = errno;
				LogPrint (eLogError, "Daemon: Could not create pid file: ", strerror (error));
				std::cerr << "i2pd: Could not create pid file: " << strerror (error) << std::endl;
				return false;
			}

			// Never chmod or truncate another owner's file or an alias.
			struct stat pidStat;
			if (fstat (pidFile.Get (), &pidStat) != 0 || !S_ISREG (pidStat.st_mode) || pidStat.st_uid != geteuid ()
				|| pidStat.st_nlink != 1)
			{
				LogPrint (eLogError, "Daemon: Unsafe pid file");
				std::cerr << "i2pd: Unsafe pid file" << std::endl;
				return false;
			}

#ifndef ANDROID
			if (lockf (pidFile.Get (), F_TLOCK, 0) != 0)
#else
			struct flock fl { };
			fl.l_len = 0;
			fl.l_type = F_WRLCK;
			fl.l_whence = SEEK_SET;
			fl.l_start = 0;

			if (fcntl (pidFile.Get (), F_SETLK, &fl) != 0)
#endif
			{
				const auto error = errno;
				LogPrint (eLogError, "Daemon: Could not lock pid file: ", strerror (error));
				std::cerr << "i2pd: Could not lock pid file: " << strerror (error) << std::endl;
				// Another instance owns the file, so do not unlink it.
				return false;
			}

			struct stat named { };
			if (lstat (pidfile.c_str (), &named) != 0 || !S_ISREG (named.st_mode) || named.st_nlink != 1
				|| named.st_dev != pidStat.st_dev || named.st_ino != pidStat.st_ino
				|| !CanReusePidFile (pidFile.Get (), named) || fchmod (pidFile.Get (), 0600) != 0)
			{
				std::cerr << "i2pd: Could not secure locked pid file" << std::endl;
				return false;
			}
			char pid[16];
			int pidLen = snprintf (pid, sizeof (pid), "%d\n", getpid ());
			if (pidLen <= 0 || pidLen >= (int)sizeof (pid) || ftruncate (pidFile.Get (), 0) != 0)
			{
				LogPrint (eLogCritical, "Daemon: Could not initialize pid file");
				std::cerr << "i2pd: Could not initialize pid file" << std::endl;
				return abortStart ();
			}
			size_t written = 0;
			while (written < (size_t)pidLen)
			{
				ssize_t n = pwrite (pidFile.Get (), pid + written, pidLen - written, written);
				if (n < 0 && errno == EINTR) continue;
				if (n <= 0) break;
				written += n;
			}
			if (written != (size_t)pidLen)
			{
				LogPrint (eLogCritical, "Daemon: Could not write pid file");
				std::cerr << "i2pd: Could not write pid file" << std::endl;
				return abortStart ();
			}
		}
		gracefulShutdownInterval = 0; // not specified
#if defined(__linux__) && !defined(__ANDROID__)
		// The unit explicitly claims the exit protocol. Never send
		// its invocation identifier to the presentation channel.
		const char * mode = std::getenv ("OPENI2PD_RESTART");
		const char * invocation = std::getenv ("INVOCATION_ID");
		if (mode && invocation
			&& SupervisedRestart::SystemdContract (!isDaemon && IsService (), getppid () == 1, mode, invocation))
		{
			const uint64_t high = i2p::crypto::RandomUInt32 ();
			RestartPolicy ().Enable ((high << 32) | i2p::crypto::RandomUInt32 ());
		}
#endif

		// handle signal TSTP
		bool handleTSTP = false;
		i2p::config::GetOption ("unix.handle_sigtstp", handleTSTP);

#ifdef __OpenBSD__
		// ReloadConfig() can stop and join destination threads. Never run
		// it from an asynchronous handler on an arbitrary service thread.
		sigemptyset (&daemonSignals);
		for (int sig : { SIGHUP, SIGUSR1, SIGTERM, SIGINT, SIGPIPE }) sigaddset (&daemonSignals, sig);
		if (handleTSTP)
		{
			sigaddset (&daemonSignals, SIGTSTP);
			sigaddset (&daemonSignals, SIGCONT);
		}
		int error = pthread_sigmask (SIG_BLOCK, &daemonSignals, nullptr);
		if (error)
		{
			SignalError ("pthread_sigmask", error);
			return abortStart ();
		}
		// Inherited SIG_IGN dispositions could discard a blocked signal.
		struct sigaction sa { };
		sa.sa_handler = SIG_DFL;
		sigemptyset (&sa.sa_mask);
		for (int sig = 1; sig < NSIG; ++sig)
			if (sigismember (&daemonSignals, sig) == 1 && sigaction (sig, &sa, nullptr) == -1)
			{
				SignalError ("sigaction", errno);
				return abortStart ();
			}
#else
		// Signal handler
		struct sigaction sa { };
		sa.sa_handler = handle_signal;
		sigemptyset (&sa.sa_mask);
		sa.sa_flags = SA_RESTART;
		// SIGABRT is intentionally absent: a crash must not be converted
		// into a clean shutdown with exit status 0.
		for (int sig : { SIGHUP, SIGUSR1, SIGTERM, SIGINT, SIGPIPE })
			if (sigaction (sig, &sa, nullptr) == -1)
			{
				LogPrint (eLogError, "Daemon: Can't install handler for signal ", sig, ": ", strerror (errno));
				return abortStart ();
			}
		if (handleTSTP)
		{
			if (sigaction (SIGTSTP, &sa, nullptr) == -1 || sigaction (SIGCONT, &sa, nullptr) == -1)
			{
				LogPrint (eLogError, "Daemon: Can't install handler for job-control signals: ", strerror (errno));
				return abortStart ();
			}
		}

#endif

#ifdef __OpenBSD__
		// Spawn supervisor/log workers while the core is still unpledged.
		// Each worker installs its role policy after exec. The core
		// closes the spawn path before applying its first pledge below.
		if (!PreparePrivsepWorkers ()) return abortStart ();
		// Resolve/read sandbox policy before the first unveil hides it.
		bool useUnveil, usePledge;
		i2p::config::GetOption ("openbsd.unveil_enabled", useUnveil);
		i2p::config::GetOption ("openbsd.pledge_enabled", usePledge);
		if (!usePledge)
			WarnBeforeLogger ("Daemon: openbsd.pledge_enabled is false; the router runs without a pledge policy");
		if (!useUnveil)
			WarnBeforeLogger ("Daemon: openbsd.unveil_enabled is false; the router runs without unveil rules");
		bool privsepEnabled = false, privsepLog = false;
		i2p::config::GetOption ("privsep.enabled", privsepEnabled);
		i2p::config::GetOption ("privsep.log", privsepLog);
		bool upnp;
		i2p::config::GetOption ("upnp.enabled", upnp);
		// The runtime window is built from the same table as the startup
		// window in Daemon::init():
		// stdio/rpath/wpath/cpath/fattr/inet/dns/unix/flock/recvfd, plus
		// proc only when privsep.log or privsep.reseedverifier owns a child
		// that must be reaped. It never contains exec, id, chown, unveil or
		// any privileged ioctl promise.
		i2p::privsep::OpenBSDPledgeWindow runtimeWindow;
		runtimeWindow.upnp = upnp;
		bool reseedVerifier = false;
		i2p::config::GetOption ("privsep.reseedverifier", reseedVerifier);
		runtimeWindow.reapChildren = (privsepEnabled && privsepLog) || reseedVerifier;
		runtimeWindow.descriptorReception = true;
		auto promises
			= i2p::privsep::OpenBSDPledgePromiseList (i2p::privsep::OpenBSDPledgePhase::Runtime, runtimeWindow);
		std::vector<std::string> extraPaths;
		auto fail = [] (const std::string & message)
		{
			std::cerr << message << std::endl;
			// The logger thread has not started, and daemon stderr is /dev/null.
			syslog (LOG_DAEMON | LOG_ERR, "%s", message.c_str ());
			return false;
		};
		auto readPolicy = [&fail] (const char * option, std::vector<std::string> & lines)
		{
			std::string path;
			i2p::config::GetOption (option, path);
			if (path.empty ()) return true;
			std::ifstream f (path);
			if (!f)
			{
				return fail (std::string ("Daemon: Can't open ") + option + ": " + path);
			}
			std::string line;
			// Keep every line, including empty and whitespace-only ones: the
			// caller rejects them instead of silently dropping a rule.
			while (std::getline (f, line)) lines.push_back (line);
			if (f.bad ())
			{
				return fail (std::string ("Daemon: Can't read ") + option + ": " + path);
			}
			return true;
		};
#if !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
		std::string torrentRoots;
		i2p::config::GetOption ("privsep.torrentroots", torrentRoots);
		if (!torrentRoots.empty ())
		{
			if (!privsepEnabled || !usePledge || !useUnveil)
			{
				fail ("Daemon: storage reservations require privsep, pledge and unveil");
				return abortStart ();
			}
			std::error_code ec;
			const auto base = std::filesystem::canonical (i2p::fs::GetDataDir (), ec) / "torrents";
			if (ec || base == "/torrents")
			{
				fail ("Daemon: invalid storage base");
				return abortStart ();
			}
			std::string_view remaining (torrentRoots);
			for (;;)
			{
				const auto end = remaining.find (',');
				const auto relative = remaining.substr (0, end);
				if (relative != "." && !i2p::privsep::SafeStoragePath (relative))
				{
					fail ("Daemon: invalid torrent storage reservation");
					return abortStart ();
				}
				const auto root = relative == "." ? base : base / std::string (relative);
				std::string error;
				if (!i2p::privsep::PrepareTorrentStorageSupervisor (root.string (), error))
				{
					fail ("Daemon: torrent storage reservation failed: " + error);
					return abortStart ();
				}
				if (end == std::string_view::npos) break;
				remaining.remove_prefix (end + 1);
			}
		}
#endif
		if (usePledge)
		{
			std::string policy;
			i2p::config::GetOption ("openbsd.pledge_file", policy);
			if (!policy.empty ())
			{
				std::vector<std::string_view> allowed;
				allowed.reserve (promises.size ());
				for (const auto & promise : promises) allowed.emplace_back (promise);
				auto selected
					= i2p::privsep::ParseOpenBSDPledgeFile (policy, allowed, i2p::privsep::OpenBSDPledgePhase::Runtime);
				if (!selected)
				{
					fail ("Daemon: openbsd.pledge_file: " + selected.error ());
					return abortStart ();
				}
				auto supported = i2p::privsep::ValidateOpenBSDRuntimePromises (*selected, runtimeWindow);
				if (!supported)
				{
					fail ("Daemon: openbsd.pledge_file: " + supported.error ());
					return abortStart ();
				}
				// Apply the selection as a true subset of the runtime base,
				// keeping the canonical base order instead of merging tokens
				// back into the full baseline.
				std::vector<std::string> narrowed;
				narrowed.reserve (selected->size ());
				for (const auto & promise : promises)
					if (std::find (selected->begin (), selected->end (), promise) != selected->end ())
						narrowed.push_back (promise);
				promises = std::move (narrowed);
			}
		}
		// The first pledge is installed after every worker has been created
		// and before unveil rules are added. It is the runtime set plus
		// "unveil"; the final pledge then drops that promise. No phase
		// carries exec or id: spawn helpers ran while the core was still
		// unpledged, and a restricted process never executes another image.
		if (useUnveil && !usePledge)
		{
			fail ("Daemon: openbsd.unveil_enabled requires openbsd.pledge_enabled");
			return abortStart ();
		}
		std::string pledgePromises;
		for (const auto & promise : promises)
		{
			if (!pledgePromises.empty ()) pledgePromises += ' ';
			pledgePromises += promise;
		}
		i2p::privsep::OpenBSDPledgeWindow startupWindow;
		startupWindow.unveil = useUnveil;
		startupWindow.upnp = upnp;
		startupWindow.reapChildren = runtimeWindow.reapChildren;
		startupWindow.descriptorReception = runtimeWindow.descriptorReception;
		const auto startupPromises
			= i2p::privsep::BuildOpenBSDPledgePromises (i2p::privsep::OpenBSDPledgePhase::Startup, startupWindow);
		if (!i2p::privsep::IsPledgePromiseSubset (pledgePromises, startupPromises))
		{
			fail ("Daemon: internal pledge policy error: the runtime promise set is not a subset of the "
				  "startup set");
			return abortStart ();
		}
		// Every allowed worker already exists. Fail closed in-process as
		// well, so a future code path cannot fork/exec merely because the
		// platform sandbox is not installed yet. The barrier tracks the
		// active runtime sandbox: with both pledge and unveil disabled the
		// daemon keeps its bounded supervisor restart path, matching
		// Daemon's privsepCanRestart decision.
		if (usePledge || useUnveil) i2p::privsep::ForbidProcessCreation ();
		if (usePledge && pledge (startupPromises.c_str (), i2p::privsep::OPENBSD_PLEDGE_EXECPROMISES) == -1)
		{
			fail (std::string ("Daemon: first pledge: ") + strerror (errno));
			return abortStart ();
		}
		if (useUnveil && !readPolicy ("openbsd.unveil_file", extraPaths)) return abortStart ();
		if (useUnveil)
		{
			// Coalesce aliases before unveil: repeated rules may only reduce
			// permissions. For example, certsdir may equal datadir.
			std::map<std::string, std::string> rules;
			auto allow = [&rules, &fail] (std::string path, const char * permissions)
			{
				if (path.empty ()) return true;
				while (path.size () > 1 && path.back () == '/') path.pop_back ();
				if (path == "/") return fail ("Daemon: refusing to unveil the whole filesystem");
				// realpath() intentionally resolves a configured datadir or
				// certificate symlink: unveil() matches the resolved path, and a
				// configured symlink is an explicit administrator choice.
				char resolved[PATH_MAX];
				if (realpath (path.c_str (), resolved))
				{
					path = resolved;
					if (path == "/") return fail ("Daemon: refusing to unveil the whole filesystem");
				}
				else
				{
					if (errno != ENOENT) return fail ("Daemon: resolve " + path + ": " + strerror (errno));
					// A missing leaf is remembered in its existing parent by
					// unveil, without giving access to sibling files.
					auto slash = path.find_last_of ('/');
					std::string parent = slash == std::string::npos ? "." : path.substr (0, slash + 1);
					if (!realpath (parent.c_str (), resolved))
						return fail ("Daemon: resolve parent of " + path + ": " + strerror (errno));
					path = std::string (resolved) + "/" + path.substr (slash == std::string::npos ? 0 : slash + 1);
				}
				auto & mask = rules[path];
				for (const char * p = permissions; *p; ++p)
					if (mask.find (*p) == std::string::npos) mask += *p;
				return true;
			};
			// Operator rules are validated before they are resolved: a trimmed
			// absolute path only, no NUL, and never the filesystem root.
			for (auto & path : extraPaths)
			{
				const auto first = path.find_first_not_of (" \t\r");
				const auto last = path.find_last_not_of (" \t\r");
				path = first == std::string::npos ? std::string () : path.substr (first, last - first + 1);
				if (path.empty ())
				{
					fail ("Daemon: openbsd.unveil_file requires an absolute path");
					return abortStart ();
				}
				if (path.find ('\0') != std::string::npos || path.front () != '/')
				{
					fail ("Daemon: openbsd.unveil_file requires an absolute path");
					return abortStart ();
				}
			}
			if (!allow (i2p::fs::GetDataDir (), "rwc") || !allow (i2p::fs::GetCertsDir (), "r")
				|| !allow (pidfile, "rwc"))
				return abortStart ();
			for (const char * option : { "conf", "tunconf", "tunnelsdir", "reseed.file", "reseed.zipfile" })
			{
				std::string path;
				i2p::config::GetOption (option, path);
				// reseed.file accepts an HTTPS URL; a URL is not a path and
				// must not abort startup by failing realpath().
				if (path.find ("://") != std::string::npos) continue;
				if (!allow (path, "r")) return abortStart ();
			}
			// A relative blocklist path is covered by the datadir rule above;
			// only an absolute path can point outside it. Resolving the relative
			// default here would depend on the pre-chdir working directory.
			std::string blocklistFile;
			i2p::config::GetOption ("blocklist.file", blocklistFile);
			if (std::filesystem::path (blocklistFile).is_absolute () && !allow (blocklistFile, "r"))
				return abortStart ();
			// Mirror Daemon_Singleton::init(): a daemon with no explicit
			// destination logs to a file, otherwise stdout stays stdout.
			std::string logDestination;
			i2p::config::GetOption ("log", logDestination);
			const bool logToFile
				= logDestination == "file" || (isDaemon && (logDestination.empty () || logDestination == "stdout"));
			// When the log worker owns the sink, the core must not retain a
			// write rule for the log file (or /dev/log). The supervisor path
			// is configured before this runtime sandbox is installed.
			const bool privsepOwnsLog = privsepEnabled && privsepLog;
			if (logToFile && !privsepOwnsLog)
			{
				std::string path;
				i2p::config::GetOption ("logfile", path);
				if (!allow (path, "rwc")) return abortStart ();
			}
			bool tuiEnabled = false;
			i2p::config::GetOption ("tui.enabled", tuiEnabled);
			if (tuiEnabled)
			{
				std::string path;
				i2p::config::GetOption ("tui.socket", path);
				if (!allow (path, "rwc")) return abortStart ();
			}
			bool persistAddressbook = false;
			i2p::config::GetOption ("persist.addressbook", persistAddressbook);
			if (persistAddressbook)
			{
				std::string path;
				i2p::config::GetOption ("addressbook.hostsfile", path);
				if (!allow (path, "rwc")) return abortStart ();
			}
			// unveil(2) gates connect(2) to AF_UNIX sockets by path; the
			// "unix" pledge alone does not grant the filesystem lookup.
			if (logDestination == "syslog" && !privsepOwnsLog && !allow ("/dev/log", "w")) return abortStart ();
			bool control;
			i2p::config::GetOption ("i2pcontrol.enabled", control);
			if (control)
			{
				std::string certificatePath;
				std::string keyPath;
				i2p::config::GetOption ("i2pcontrol.cert", certificatePath);
				i2p::config::GetOption ("i2pcontrol.key", keyPath);
				if (!certificatePath.empty () && certificatePath.front () != '/')
					certificatePath = i2p::fs::DataDirPath (certificatePath);
				if (!keyPath.empty () && keyPath.front () != '/') keyPath = i2p::fs::DataDirPath (keyPath);
				auto leafPresent = [] (const std::string & path)
				{
					if (path.empty ()) return false;
					if (path.find ('\0') != path.npos) return true;
					struct stat status { };
					return lstat (path.c_str (), &status) == 0;
				};
				const bool bothAbsent = !certificatePath.empty () && !keyPath.empty ()
					&& certificatePath != keyPath && !leafPresent (certificatePath) && !leafPresent (keyPath);
				bool delegatedArtifacts = false;
				i2p::config::GetOption ("privsep.artifacts", delegatedArtifacts);
				// The core creates TLS leaves only when both are absent and
				// storage is direct. Existing, partial and delegated leaves
				// stay read-only so a provisioned identity cannot be replaced.
				const bool canCreate = bothAbsent && !(privsepEnabled && delegatedArtifacts);
				const char * permissions = canCreate ? "rwc" : "r";
				for (const auto & path : { certificatePath, keyPath })
					if (!path.empty () && !allow (path, permissions)) return abortStart ();
				uint16_t port;
				i2p::config::GetOption ("i2pcontrol.port", port);
				if (!port)
				{
					std::string path;
					i2p::config::GetOption ("i2pcontrol.address", path);
					if (!allow (path, "rwc")) return abortStart ();
				}
			}
			bool outproxy;
			i2p::config::GetOption ("socksproxy.outproxy.enabled", outproxy);
			uint16_t port;
			i2p::config::GetOption ("socksproxy.outproxyport", port);
			if (outproxy && !port)
			{
				std::string path;
				i2p::config::GetOption ("socksproxy.outproxy", path);
				if (!allow (path, "w")) return abortStart ();
			}
			// miniupnpc consults MiniSSDPD before multicast discovery.
			if (upnp && !allow ("/var/run/minissdpd.sock", "w")) return abortStart ();
			for (const auto & path : extraPaths)
				if (!allow (path, "rwc")) return abortStart ();
			for (const auto & rule : rules)
				if (unveil (rule.first.c_str (), rule.second.c_str ()) == -1)
				{
					fail ("Daemon: unveil " + rule.first + ": " + strerror (errno));
					return abortStart ();
				}
			if (unveil (nullptr, nullptr) == -1)
			{
				fail (std::string ("Daemon: unveil lock: ") + strerror (errno));
				return abortStart ();
			}
		}
		// unveil is locked and every worker exists. The final runtime
		// pledge drops "unveil" and any startup-only promise; proc survives
		// only for reaping an owned supervisor. No phase has exec or id.
		if (usePledge && pledge (pledgePromises.c_str (), i2p::privsep::OPENBSD_PLEDGE_EXECPROMISES) == -1)
		{
			fail (std::string ("Daemon: runtime pledge: ") + strerror (errno));
			return abortStart ();
		}
#endif

		if (!Daemon_Singleton::start ()) return abortStart ();
		// Startup completed: the long-lived PID lock moves to the member that
		// stop() uses. Before this point the local guard owns the descriptor.
		pidFH = pidFile.Release ();
		ready.Ready ();
		LogPrint (eLogInfo, "Daemon: Startup complete");
		RestartPolicy ().PublishReady ();
		return true;
	}

	bool DaemonUnix::stop ()
	{
		// Keep the PID lock while router data is still being saved. The
		// identity check also prevents removing an unrelated file that
		// replaced the pidfile path during the daemon's lifetime.
		bool stopped = Daemon_Singleton::stop ();
#if defined(__OpenBSD__) && !defined(I2PD_NO_PRIVSEP) && !defined(NO_TORRENTS)
		i2p::privsep::ClearPreparedTorrentStorage ();
#endif
		RemovePidFile (pidFH, pidfile);
		if (pidFH >= 0)
		{
			close (pidFH);
			pidFH = -1;
		}
		// A stop received during teardown overrides the restart.
		if (g_PendingSignals[SIGINT] || g_PendingSignals[SIGTERM]) RestartPolicy ().Stop ();
		return stopped;
	}

	void DaemonUnix::run ()
	{
		i2p::util::SetThreadName ("i2pd-daemon");
		while (running)
		{
			std::this_thread::sleep_for (std::chrono::seconds (1));
#ifndef I2PD_NO_PRIVSEP
			// Reap retired children even when no worker is being restarted.
			// This scan never waits, signals or creates another process.
			i2p::privsep::DrainRetiredChildren ();
#endif
#ifdef __OpenBSD__
			// Poll at the existing one-second shutdown tick. Only this thread
			// consumes these signals, so a pending signal cannot be stolen
			// between sigpending() and sigwait().
			sigset_t pending;
			if (sigpending (&pending) == -1)
			{
				SignalError ("sigpending", errno);
				running = false;
				break;
			}
			for (int sig = 1; sig < NSIG; ++sig)
				if (sigismember (&daemonSignals, sig) == 1 && sigismember (&pending, sig) == 1)
				{
					sigset_t one;
					sigemptyset (&one);
					sigaddset (&one, sig);
					int received;
					int error = sigwait (&one, &received);
					if (error)
					{
						SignalError ("sigwait", error);
						running = false;
						break;
					}
					g_PendingSignals[(received > 0 && received < NSIG) ? received : sig].store (
						true, std::memory_order_relaxed);
					if (!running) break;
				}
			if (!running) break;
#endif
			HandlePendingSignals ();
			if (AdvanceDrain ())
			{
				LogPrint (eLogInfo, "Graceful shutdown");
				return;
			}
		}
	}
}
}
#endif
