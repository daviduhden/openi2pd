/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Daemon.
 *
 * Implements router initialisation, subsystem sequencing, shutdown and
 * the optional privilege-separated log path. Startup parses
 * configuration, starts NetDB,
 * transports, tunnels, clients, TUI IPC, I2PControl, UPnP and NTP;
 * shutdown stops observers before the state they read. A monitor thread
 * replaces a dead log supervisor with bounded backoff where exec
 * remains available, and logging never falls back to a local file.
 *
 */

#include <thread>
#include <optional>
#include <cstring>
#include <stdexcept>
#include <memory>
#include <regex>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include "Expected.h"
#include <iostream>
#include <signal.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <pthread.h>
#include <unistd.h>
#endif

#ifdef __OpenBSD__
#include <unistd.h>
#include <limits.h>
#include <stdexcept>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <sstream>
#endif

#include "Daemon.h"
#include "DaemonInit.h"
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ProgressMonitor.h"
#include "MemoryPressure.h"
#include <boost/asio/post.hpp>

#include "Config.h"
#include "Log.h"
#include "FS.h"
#include "CPU.h"
#include "Base.h"
#include "util.h"
#include "version.h"
#include "Transports.h"
#include "RouterInfo.h"
#include "RouterContext.h"
#include "RouterEvents.h"
#include "NetworkPlanStore.h"
#include "PersistentStorage.h"
#include "Tunnel.h"
#include "HTTP.h"
#include "NetDb.hpp"
#include "LeaseAccess.h"
#include "PrivateInput.h"
#include "Blocklist.h"
#include "Garlic.h"
#include "Streaming.h"
#include "Destination.h"
#include "I2PControl.h"
#include "SybilAdapter.h"
#include "SybilService.h"
#if !defined(__ANDROID__)
#include "TuiServer.h"
#endif
#include "TuiServerCommon.h"
#include "TuiProtocol.h"
#if defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
#include "privsep/WindowsSupervisor.h"
#include "privsep/ReseedVerifier.h"
#include "privsep/LogWorker.h"
#endif
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
#include <fstream>
#include "privsep/LogWorker.h"
#include "privsep/Supervisor.h"
#include "privsep/Worker.h"
#include "privsep/RouterStorage.h"
#include "privsep/DataStorage.h"
#include "privsep/Network.h"
#include "privsep/RouterSigner.h"
#include "privsep/ReseedVerifier.h"
#include "privsep/Credentials.h"
#include "PersistentStorage.h"
#endif
#include "ClientContext.h"
#include "HTTPProxy.h"
#include "SAM.h"
#include "Crypto.h"
#include "UPnP.h"
#include "Timestamp.h"
#include "I18N.h"

#ifdef __ANDROID__
namespace i2p::android { bool PrepareReseedVerifier (); }
#endif

namespace i2p
{
namespace util
{
#ifdef __OpenBSD__
	// Keep paths stable across DaemonUnix::start()'s chdir(). The leaf
	// need not exist yet (log files, for example), so realpath() is
	// unsuitable.
	static std::string AbsolutePath (const std::string & path)
	{
		// reseed.file may be an HTTPS URL, not a filesystem path.
		if (path.empty () || path.front () == '/' || path.find ("://") != std::string::npos) return path;
		char cwd[PATH_MAX];
		if (!getcwd (cwd, sizeof (cwd))) throw std::runtime_error ("Daemon: Can't resolve working directory");
		return std::string (cwd) + "/" + path;
	}
#endif

	// Initialization writes router keys before the Unix PID file
	// exists. Hold a separate lock across initialization, any daemon
	// fork and final persistence. Never unlink the shared lock inode.
	class DataDirectoryLock final
	{
	public:
		DataDirectoryLock () = default;
		DataDirectoryLock (const DataDirectoryLock &) = delete;
		DataDirectoryLock & operator= (const DataDirectoryLock &) = delete;
		~DataDirectoryLock ()
		{
#ifdef _WIN32
			if (m_Handle != INVALID_HANDLE_VALUE) CloseHandle (m_Handle);
#else
			if (m_Fd >= 0) close (m_Fd);
#endif
		}

		// One attempt per guard. Failed admission is terminal.
		bool Acquire ()
		{
			const std::filesystem::path path (i2p::fs::DataDirPath ("i2pd.lock"));
#ifdef _WIN32
			m_Handle = CreateFileW (path.c_str (), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
				FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			BY_HANDLE_FILE_INFORMATION info {};
			return m_Handle != INVALID_HANDLE_VALUE && GetFileType (m_Handle) == FILE_TYPE_DISK
				&& GetFileInformationByHandle (m_Handle, &info) && info.nNumberOfLinks == 1
				&& !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
				&& !info.nFileSizeHigh && !info.nFileSizeLow;
#else
			m_Fd = open (path.c_str (), O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOCTTY, 0600);
			if (m_Fd < 0) return false;
			if (m_Fd < 6)
			{
				const int reserved = m_Fd;
				m_Fd = fcntl (reserved, F_DUPFD_CLOEXEC, 6);
				close (reserved);
				if (m_Fd < 0) return false;
			}
			struct stat st {}, named {};
			return fstat (m_Fd, &st) == 0 && S_ISREG (st.st_mode) && st.st_uid == geteuid ()
				&& st.st_nlink == 1 && st.st_size == 0 && flock (m_Fd, LOCK_EX | LOCK_NB) == 0
				&& lstat (path.c_str (), &named) == 0 && named.st_nlink == 1
				&& st.st_dev == named.st_dev && st.st_ino == named.st_ino;
#endif
		}

	private:
#ifdef _WIN32
		HANDLE m_Handle = INVALID_HANDLE_VALUE;
#else
		int m_Fd = -1;
#endif
	};

	// Startup owns the decision to retain local traffic history.
	// Keep storage waits off network, UI and watchdog threads.
	static std::jthread StartTrafficArchive ()
	{
		using Record = i2p::transport::TrafficHistory::Archive;
		static_assert (Record::Size == i2p::data::TRAFFIC_ARCHIVE_SIZE);
		constexpr auto kind = i2p::data::StorageArtifact::TrafficArchive;
		constexpr const char * leaf = i2p::data::TRAFFIC_ARCHIVE_LEAF;
		bool enabled = false;
		i2p::config::GetOption ("trafficarchive", enabled);
		if (!enabled)
		{
			if (!i2p::data::RemoveArtifact (kind, leaf))
				LogPrint (eLogError, "Daemon: Traffic history purge failed");
			return {};
		}
		std::optional<Record::Bytes> previous;
		try
		{
			const bool delegated = i2p::data::RequiresArtifactStorage ();
			std::error_code ec;
			if (!delegated && std::filesystem::symlink_status (i2p::fs::DataDirPath (leaf), ec).type ()
				== std::filesystem::file_type::not_found)
				i2p::transport::transports.EnableTrafficArchive ({});
			else
			{
				const bool ok = i2p::fs::ReadPrivateLeaf (leaf, Record::Size, [&] (std::string_view bytes)
				{
					if (delegated && bytes == i2p::data::TRAFFIC_ARCHIVE_ABSENT)
						return i2p::transport::transports.EnableTrafficArchive ({});
					if (bytes.size () != Record::Size || !i2p::transport::transports.EnableTrafficArchive (bytes))
						return false;
					auto & record = previous.emplace ();
					std::memcpy (record.data (), bytes.data (), record.size ());
					return true;
				});
				if (!ok)
				{
					LogPrint (eLogWarning, "Daemon: Traffic history record rejected");
					return {};
				}
			}
		}
		catch (const std::runtime_error &)
		{
			// A refused or interrupted read grants no replacement.
			LogPrint (eLogWarning, "Daemon: Traffic history unavailable");
			return {};
		}
		return std::jthread ([previous] (std::stop_token stop) mutable
		{
			for (;;)
			{
				const bool last = stop.stop_requested ();
				const auto next = i2p::transport::transports.GetHistory ().ArchiveRecord ();
				if (next != previous)
				{
					try
					{
						constexpr auto target = i2p::data::StorageArtifact::TrafficArchive;
						constexpr const char * name = i2p::data::TRAFFIC_ARCHIVE_LEAF;
						// A lost acknowledgment does not prove a
						// failed write. Wait for a new snapshot.
						previous = next;
						if (!(next ? i2p::data::WriteArtifact (target, name, *next)
							: i2p::data::RemoveArtifact (target, name)))
							LogPrint (eLogError, "Daemon: Traffic history update was not confirmed");
					}
					catch (const std::exception &)
					{
						LogPrint (eLogError, "Daemon: Traffic history update failed");
					}
				}
				if (last) break;
				for (int tick = 0; tick < 60 && !stop.stop_requested (); ++tick)
					std::this_thread::sleep_for (std::chrono::seconds (1));
			}
		});
	}

	class Daemon_Singleton::Daemon_Singleton_Private
	{
	public:
		std::unique_ptr<DataDirectoryLock> directoryLock;
		std::jthread progress, trafficArchive;
		Daemon_Singleton_Private () { };
		~Daemon_Singleton_Private ()
		{
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			// A joinable std::thread would terminate the process on destruction.
			logSupervisorStop.store (true, std::memory_order_relaxed);
			if (logSupervisor.joinable ()) logSupervisor.join ();
#endif
		};

#if !defined(__ANDROID__)
		std::unique_ptr<i2p::tui::Server> tuiServer;
#endif
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		std::shared_ptr<i2p::privsep::RouterStorageClient> routerStorage;
		std::shared_ptr<i2p::privsep::DataStorageClient> dataStorage;
		std::unique_ptr<i2p::privsep::LogSink> logSink;
		std::unique_ptr<i2p::privsep::ChildProcess> logWorker;
		std::thread logSupervisor;
		std::atomic<bool> logSupervisorStop { false };
		std::chrono::steady_clock::time_point logWorkerStarted;
		bool privsepLog = false, rotateLog = false;
		bool verifierPrepared = false;
		bool privsepArtifacts = false;
		bool privsepSyslog = false;
		bool privsepCanRestart = true;
		std::string privsepLogPath;
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		std::wstring windowsLogPath;
		bool verifierPrepared = false;
		std::shared_ptr<i2p::privsep::WindowsWorkerSupervisor> windowsLog, windowsStorage;
#endif
		// Serializes runtime I2PControl start/stop with status reads and
		// the daemon shutdown path.
		mutable std::mutex i2pControlMutex;
		std::unique_ptr<i2p::client::I2PControlService> m_I2PControlService;
		mutable std::mutex sybilMutex;
		std::unique_ptr<i2p::daemon::SybilService> sybilService;
		std::unique_ptr<i2p::transport::UPnP> UPnP;
		std::unique_ptr<i2p::util::NTPTimeSync> m_NTPSync;
	};

	namespace
	{
		constexpr std::array<std::string_view, 6> ADMIN_LOG_LEVEL_NAMES
			= { "none", "critical", "error", "warn", "info", "debug" };

		// Bounded view of a NUL-terminated fixed buffer. Unlike string_view's
		// char* constructor this never scans past the array, so a malformed
		// embedder submission cannot over-read.
		std::string_view BoundedAdminText (const char * buffer, size_t size)
		{
			const auto end = std::find (buffer, buffer + size, '\0');
			return std::string_view (buffer, static_cast<size_t> (end - buffer));
		}

		void SetAdminResultMessage (i2p::tui::AdminCommandResult & result, const char * message)
		{
			const int written = std::snprintf (result.message, sizeof (result.message), "%s", message ? message : "");
			result.messageLength
				= written > 0 ? std::min<size_t> (static_cast<size_t> (written), sizeof (result.message) - 1) : 0;
		}

		i2p::tui::RuntimeServiceAvailability DaemonI2PControlStatus ()
		{
			const auto state = Daemon.GetI2PControlRuntimeState ();
			return { state.running, state.configured };
		}

		i2p::daemon::SybilServiceStatus DaemonSybilStatus ()
		{
			return Daemon.GetSybilStatus ();
		}

		bool DaemonSybilReport (i2p::data::SybilReport & report)
		{
			return Daemon.GetSybilReport (report);
		}

		/*
		 * Execute one typed administrator command.
		 *
		 * This runs on the daemon-owned administrative thread started by
		 * Daemon_Singleton::start(), never on the local-IPC thread. Reseed is
		 * already single-flight in NetDb; ReloadConfig is the same path
		 * SIGHUP uses; bandwidth, share and transit only touch atomic
		 * RouterContext state; the log level only touches the logger's atomic
		 * threshold.
		 */
		void ExecuteAdminCommand (const i2p::tui::AdminCommand & command, i2p::tui::AdminCommandResult & result)
		{
			using i2p::tui::AdminCommandKind;
			using i2p::tui::AdminOutcome;
			using i2p::tui::AdminResultCode;

			result = i2p::tui::AdminCommandResult { };
			result.code = AdminResultCode::Ok;
			switch (command.kind)
			{
			case AdminCommandKind::LeaseAccess:
			{
				auto & ring = i2p::data::GetLeaseAccess ();
				bool applied = false;
				if (!command.enabled)
					applied = ring.Revoke (BoundedAdminText (command.name, sizeof (command.name)));
#ifndef __ANDROID__
				else if (ring.Consume (BoundedAdminText (command.name, sizeof (command.name))))
				{
					try
					{
						applied = i2p::fs::ReadPrivateLeaf ("lease-access", 512,
							[&ring] (std::string_view input) { return ring.Import (input); });
					}
					catch (const std::exception &) { applied = false; }
				}
#endif
				if (!applied) result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, applied ? "applied" : "refused");
				break;
			}
			case AdminCommandKind::SamAccountsReload:
			{
				const auto * bridge = i2p::client::context.GetSAMBridge ();
				const bool queued = bridge && bridge->RequestAccountReload ();
				result.code = queued ? AdminResultCode::Accepted : AdminResultCode::Failed;
				SetAdminResultMessage (result, queued ? "accepted" : "refused");
				break;
			}
			case AdminCommandKind::ServiceSet:
			{
				const auto service = command.service;
				const std::string_view id = i2p::tui::AdminServiceName (service);
				if (id.empty ())
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid admin service");
					break;
				}
				enum class Change { Started, Stopped, AlreadyRunning, AlreadyStopped, Failed };
				auto mapClientChange = [] (i2p::client::RuntimeServiceTransition change)
				{
					switch (change)
					{
					case i2p::client::RuntimeServiceTransition::Started: return Change::Started;
					case i2p::client::RuntimeServiceTransition::Stopped: return Change::Stopped;
					case i2p::client::RuntimeServiceTransition::AlreadyRunning:
						return Change::AlreadyRunning;
					case i2p::client::RuntimeServiceTransition::AlreadyStopped:
						return Change::AlreadyStopped;
					case i2p::client::RuntimeServiceTransition::Failed: return Change::Failed;
					}
					return Change::Failed;
				};
				auto mapControlChange = [] (Daemon_Singleton::RuntimeServiceChange change)
				{
					switch (change)
					{
					case Daemon_Singleton::RuntimeServiceChange::Started: return Change::Started;
					case Daemon_Singleton::RuntimeServiceChange::Stopped: return Change::Stopped;
					case Daemon_Singleton::RuntimeServiceChange::AlreadyRunning:
						return Change::AlreadyRunning;
					case Daemon_Singleton::RuntimeServiceChange::AlreadyStopped:
						return Change::AlreadyStopped;
					case Daemon_Singleton::RuntimeServiceChange::Failed: return Change::Failed;
					}
					return Change::Failed;
				};
				std::string error;
				Change change = Change::Failed;
				if (service == i2p::tui::AdminServiceId::I2PControl)
					change = mapControlChange (Daemon.SetI2PControlRuntime (command.enabled, error));
				else
				{
					i2p::client::RuntimeService target = i2p::client::RuntimeService::I2CP;
					if (service == i2p::tui::AdminServiceId::Sam)
						target = i2p::client::RuntimeService::Sam;
					else if (service == i2p::tui::AdminServiceId::Bob)
						target = i2p::client::RuntimeService::Bob;
					change = mapClientChange (i2p::client::context.SetRuntimeService (target, command.enabled, error));
				}
				if (change == Change::Failed)
				{
					result.code = AdminResultCode::Failed;
					bool running = false;
					if (service == i2p::tui::AdminServiceId::I2PControl)
						running = Daemon.GetI2PControlRuntimeState ().running;
					else
					{
						const auto states = i2p::client::context.GetRuntimeServiceStates ();
						if (service == i2p::tui::AdminServiceId::Sam)
							running = states.sam.running;
						else if (service == i2p::tui::AdminServiceId::Bob)
							running = states.bob.running;
						else
							running = states.i2cp.running;
					}
					result.enabled = running;
					result.value = running ? 1 : 0;
					SetAdminResultMessage (result, error.empty () ? "service command failed" : error.c_str ());
					break;
				}
				result.code = AdminResultCode::Ok;
				result.enabled = change == Change::Started || change == Change::AlreadyRunning;
				result.value = result.enabled ? 1 : 0;
				std::string message (id);
				switch (change)
				{
				case Change::Started: message += " started"; break;
				case Change::Stopped: message += " stopped"; break;
				case Change::AlreadyRunning: message += " already running"; break;
				case Change::AlreadyStopped: message += " already stopped"; break;
				default: message += " failed"; break;
				}
				SetAdminResultMessage (result, message.c_str ());
				switch (change)
				{
				case Change::Started: result.outcome = AdminOutcome::Started; break;
				case Change::Stopped: result.outcome = AdminOutcome::Stopped; break;
				case Change::AlreadyRunning: result.outcome = AdminOutcome::AlreadyRunning; break;
				case Change::AlreadyStopped: result.outcome = AdminOutcome::AlreadyStopped; break;
				default: break;
				}
				break;
			}
			case AdminCommandKind::SybilRun:
			{
				const auto run = Daemon.RequestSybilRun (command.value == 1);
				if (run == i2p::daemon::SybilRunResult::Stopped)
				{
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "sybil service unavailable");
					break;
				}
				switch (run)
				{
				case i2p::daemon::SybilRunResult::Started:
					result.code = AdminResultCode::Ok;
					result.outcome = AdminOutcome::Started;
					SetAdminResultMessage (result, "sybil analysis started");
					break;
				case i2p::daemon::SybilRunResult::AlreadyRunning:
					result.code = AdminResultCode::Ok;
					result.outcome = AdminOutcome::AlreadyRunning;
					SetAdminResultMessage (result, "sybil analysis already running");
					break;
				case i2p::daemon::SybilRunResult::Disabled:
					result.code = AdminResultCode::Failed;
					result.outcome = AdminOutcome::Disabled;
					SetAdminResultMessage (result, "sybil analysis disabled");
					break;
				case i2p::daemon::SybilRunResult::Stopped:
				case i2p::daemon::SybilRunResult::Failed:
				default:
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "sybil analysis failed");
					break;
				}
				break;
			}
			case AdminCommandKind::BlocklistReload:
			{
				const bool applied = i2p::data::ReloadOperatorBlocklist ();
				if (!applied) result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, applied ? "applied" : "refused");
				break;
			}
			case AdminCommandKind::HttpAccountsReload:
			{
				const bool applied = i2p::proxy::HTTPProxy::ReloadAccounts ();
				if (!applied) result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, applied ? "applied" : "refused");
				break;
			}
			case AdminCommandKind::CancelReseed:
			{
				const auto request = BoundedAdminText (command.name, sizeof (command.name));
				const bool cancelled = i2p::data::netdb.CancelReseed (request);
				if (!cancelled) result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, cancelled ? "applied" : "refused");
				break;
			}
			case AdminCommandKind::Reseed:
			{
				// Never blocks the administrative thread. RequestReseed() starts
				// the owned, cancellable NetDb job and returns immediately, so
				// a slow mirror cannot stall the local-IPC thread or delay
				// shutdown (NetDb::Stop() cancels and joins the job).
				if (command.enabled ? i2p::data::netdb.RequestLocalReseed (i2p::data::ReseedSource::Inbox)
									: i2p::data::netdb.RequestReseed ())
				{
					result.outcome = AdminOutcome::Started;
					result.value = 1;
					SetAdminResultMessage (result, "reseed started");
				}
				else if (i2p::data::netdb.IsReseeding ())
				{
					result.outcome = AdminOutcome::AlreadyRunning;
					result.value = 1;
					SetAdminResultMessage (result, "reseed already in progress");
				}
				else
				{
					result.code = AdminResultCode::Unavailable;
					result.outcome = AdminOutcome::Disabled;
					result.value = 0;
					SetAdminResultMessage (result, "reseed is disabled");
				}
				break;
			}
			case AdminCommandKind::TunnelStart:
			case AdminCommandKind::TunnelStop:
			{
				// One configured client or server tunnel, resolved by its
				// unique service name. The name is already bounded by the
				// parser and by the fixed command buffer.
				const auto name = BoundedAdminText (command.name, sizeof (command.name));
				const bool start = command.kind == AdminCommandKind::TunnelStart;
				if (name.empty ())
				{
					result.code = AdminResultCode::Invalid;
					result.outcome = AdminOutcome::Unknown;
					SetAdminResultMessage (result, "invalid tunnel service name");
					break;
				}
				bool found = false;
				bool running = false;
				for (const auto & service : i2p::client::context.GetTunnelServices ())
					if (service.name == name)
					{
						found = true;
						running = service.running;
						break;
					}
				if (!found)
				{
					result.code = AdminResultCode::Failed;
					result.outcome = AdminOutcome::Unknown;
					result.value = 0;
					SetAdminResultMessage (result, "unknown tunnel service name");
					break;
				}
				if (start && running)
				{
					result.outcome = AdminOutcome::AlreadyRunning;
					result.enabled = true;
					result.value = 1;
					SetAdminResultMessage (result, "tunnel is already running");
					break;
				}
				if (!start && !running)
				{
					result.outcome = AdminOutcome::AlreadyStopped;
					result.enabled = false;
					result.value = 0;
					SetAdminResultMessage (result, "tunnel is already stopped");
					break;
				}
				std::string error;
				const bool changed = start ? i2p::client::context.StartTunnel (name, error)
										   : i2p::client::context.StopTunnel (name, error);
				if (!changed)
				{
					result.code = AdminResultCode::Failed;
					result.enabled = running;
					result.value = running ? 1 : 0;
					SetAdminResultMessage (result, error.empty () ? "tunnel command failed" : error.c_str ());
					break;
				}
				bool nowRunning = start;
				for (const auto & service : i2p::client::context.GetTunnelServices ())
					if (service.name == name)
					{
						nowRunning = service.running;
						break;
					}
				result.enabled = nowRunning;
				result.value = nowRunning ? 1 : 0;
				result.outcome = start ? AdminOutcome::Started : AdminOutcome::Stopped;
				SetAdminResultMessage (result, start ? "tunnel started" : "tunnel stopped");
				break;
			}
			case AdminCommandKind::Restart:
				if (!Daemon.RequestRestart (BoundedAdminText (command.name, sizeof (command.name)), command.enabled))
					result.code = AdminResultCode::Unavailable;
				SetAdminResultMessage (result, result.code == AdminResultCode::Ok ? "requested" : "unavailable");
				break;
			case AdminCommandKind::ShutdownGraceful:
				if (!Daemon.BeginGracefulShutdown ())
				{
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "graceful shutdown is not supported");
				}
				else
				{
					result.value = Daemon.GetGracefulShutdownInterval ();
					SetAdminResultMessage (result, "graceful shutdown started");
				}
				break;
			case AdminCommandKind::ShutdownImmediate:
				Daemon.RequestImmediateShutdown ();
				SetAdminResultMessage (result, "immediate shutdown requested");
				break;
			case AdminCommandKind::ShutdownCancel:
				if (!Daemon.CancelGracefulShutdown ())
				{
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "graceful shutdown is not supported");
				}
				else
					SetAdminResultMessage (result, "graceful shutdown cancelled");
				break;
			case AdminCommandKind::PreviewPool:
			case AdminCommandKind::ApplyPool:
			{
				const auto text = BoundedAdminText (command.destination, sizeof (command.destination));
				if (command.kind == AdminCommandKind::ApplyPool)
				{
					if (!i2p::client::context.ApplyPool (text)) result.code = AdminResultCode::Failed;
					break;
				}
				const auto edit = i2p::tui::PoolEdit::Parse (text);
				if (!edit)
				{
					result.code = AdminResultCode::Invalid;
					break;
				}
				const auto & v = edit->values;
				const auto ticket = i2p::client::context.PreviewPool (
					edit->ticket, { v[0], v[1], v[2], v[3], v[4], v[5] });
				if (ticket.empty ()) result.code = AdminResultCode::Failed;
				else SetAdminResultMessage (result, ticket.c_str ());
				break;
			}
			case AdminCommandKind::HTTPAgent:
			{
				const auto operation = i2p::tui::HTTPAgent::Parse (BoundedAdminText (command.name, sizeof (command.name)));
				if (!operation)
				{
					result.code = AdminResultCode::Invalid;
					break;
				}
				const auto state = i2p::client::context.HTTPAgentState (operation->ticket, operation->first, operation->second);
				if (state.empty ()) result.code = AdminResultCode::Failed;
				else SetAdminResultMessage (result, state.c_str ());
				break;
			}
			case AdminCommandKind::HTTPGzip:
			{
				auto target = BoundedAdminText (command.name, sizeof (command.name));
				if (!i2p::tui::HTTPCompressionOperand (target))
				{
					result.code = AdminResultCode::Invalid;
					break;
				}
				std::optional<bool> edit;
				if (const auto split = target.find (':'); split != target.npos)
				{
					edit = target.starts_with ("on:");
					target = target.substr (split + 1);
				}
				const auto state = i2p::client::context.HTTPCompressionState (target, edit);
				if (state.empty ()) result.code = AdminResultCode::Failed;
				else SetAdminResultMessage (result, state.c_str ());
				break;
			}
			case AdminCommandKind::PreviewListenerTLS:
			case AdminCommandKind::ApplyListenerTLS:
			{
				const auto ticket = BoundedAdminText (command.name, sizeof (command.name));
				if (command.kind == AdminCommandKind::ApplyListenerTLS)
				{
					if (!i2p::client::context.ApplyListenerTLS (ticket)) result.code = AdminResultCode::Failed;
					break;
				}
				const auto preview = i2p::client::context.PreviewListenerTLS (ticket);
				if (preview.size () != 96) result.code = AdminResultCode::Failed;
				else SetAdminResultMessage (result, preview.c_str ());
				break;
			}
			case AdminCommandKind::BatchTunnels:
			{
				const auto batch = i2p::tui::TunnelBatch::Parse (
					BoundedAdminText (command.destination, sizeof (command.destination)));
				if (!batch)
				{
					result.code = AdminResultCode::Invalid;
					break;
				}
				using Action = i2p::client::ClientContext::TunnelAction;
				const auto outcomes = i2p::client::context.ApplyTunnelBatch (
					{ batch->tickets.data (), batch->count },
					batch->action == "start" ? Action::Start : batch->action == "stop" ? Action::Stop : Action::Restart);
				if (outcomes.size () != batch->count) result.code = AdminResultCode::Failed;
				else SetAdminResultMessage (result, outcomes.c_str ());
				break;
			}
			case AdminCommandKind::SetTunnel:
			{
				const auto ticket = BoundedAdminText (command.name, sizeof (command.name));
				if (!i2p::client::context.SetTunnelState (ticket, command.enabled))
					result.code = AdminResultCode::Failed;
				else result.outcome = command.enabled ? AdminOutcome::Started : AdminOutcome::Stopped;
				break;
			}
			case AdminCommandKind::SaveTunnel:
			case AdminCommandKind::RetireTunnel:
			{
				auto draft = BoundedAdminText (command.destination, sizeof (command.destination));
				const bool changed = command.kind == AdminCommandKind::RetireTunnel
					? i2p::client::context.RetireManagedProfile (draft)
					: i2p::client::context.SaveManagedProfile (draft);
				if (!changed) result.code = AdminResultCode::Failed;
				break;
			}
			case AdminCommandKind::PreviewTunnels:
				result.value = i2p::client::context.PreviewTunnelReload ();
				if (result.value <= 0) result.code = AdminResultCode::Failed;
				break;
			case AdminCommandKind::ApplyTunnels:
				if (command.value <= 0)
					result.code = AdminResultCode::Invalid;
				else if (!i2p::client::context.ReloadConfig (command.value))
					result.code = AdminResultCode::Failed;
				result.value = command.value;
				break;
			case AdminCommandKind::ReloadTunnels:
				if (i2p::client::context.ReloadConfig ())
					SetAdminResultMessage (result, "tunnel configuration reloaded");
				else
				{
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "tunnel reload failed");
				}
				break;
			case AdminCommandKind::Bandwidth:
			{
				const auto token = static_cast<char> (command.value);
				if (token != 'K' && token != 'L' && token != 'M' && token != 'N' && token != 'O' && token != 'P'
					&& token != 'X')
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid bandwidth class");
					break;
				}
				i2p::context.SetBandwidth (token);
				result.value = static_cast<int32_t> (i2p::context.GetBandwidthLimit ());
				SetAdminResultMessage (result, "bandwidth class applied");
				break;
			}
			case AdminCommandKind::Share:
				if (command.value < 0 || command.value > 100)
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "share percentage must be 0..100");
					break;
				}
				i2p::context.SetShareRatio (command.value);
				result.value = command.value;
				SetAdminResultMessage (result, "share ratio applied");
				break;
			case AdminCommandKind::Transit:
				i2p::context.SetAcceptsTunnels (command.enabled);
				result.enabled = command.enabled;
				SetAdminResultMessage (
					result, command.enabled ? "transit tunnels enabled" : "transit tunnels disabled");
				break;
			case AdminCommandKind::SetFamily:
			{
				const auto before = BoundedAdminText (command.name, sizeof (command.name));
				const auto after = BoundedAdminText (command.destination, sizeof (command.destination));
				if ((before != "-" && !i2p::data::IsLocalFamilyName (before))
					|| (after != "-" && !i2p::data::IsLocalFamilyName (after)) || before == after)
					result.code = AdminResultCode::Invalid;
				else if (command.enabled)
				{
					if (!i2p::context.SaveFamily (before, after)) result.code = AdminResultCode::Failed;
				}
				else if (!i2p::context.SetFamily (after == "-" ? std::string {} : std::string (after),
					before == "-" ? std::string_view {} : before))
					result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, result.code == AdminResultCode::Ok ? "applied" : "refused");
				break;
			}
			case AdminCommandKind::NetworkPolicy:
			{
				const auto plan = NetworkPlan::Parse (command.name);
				if (!plan) result.code = AdminResultCode::Invalid;
				else if (!NetworkPlanStore::Instance ().Save (*plan))
					result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, result.code == AdminResultCode::Ok
					? "saved for restart" : "not confirmed, check policy state");
				break;
			}
			case AdminCommandKind::PeerTest:
				if (command.value != 4 && command.value != 6) result.code = AdminResultCode::Invalid;
				else if (!i2p::transport::transports.RequestPeerTest (command.value == 4))
					result.code = AdminResultCode::Unavailable;
				SetAdminResultMessage (result, result.code == AdminResultCode::Ok ? "scheduled" : "unavailable");
				break;
			case AdminCommandKind::Online:
				i2p::transport::transports.SetOnline (command.enabled);
				result.enabled = i2p::transport::transports.IsOnline ();
				SetAdminResultMessage (
					result, result.enabled ? "transports online" : "transports offline; the router keeps running");
				break;
			case AdminCommandKind::LogReopen:
				result.enabled = i2p::log::Logger ().Reopen ();
				if (!result.enabled) result.code = AdminResultCode::Failed;
				SetAdminResultMessage (result, result.enabled ? "file opened, awaiting write" : "reopen unavailable");
				break;
			case AdminCommandKind::LogWindow:
			{
				const auto code = static_cast<unsigned> (command.value);
				const auto level = code / 1000u % 10u;
				if (code >= 80000u || level < 3 || level > 5 ||
					!i2p::log::Logger ().SetOverride (code / 10000u, static_cast<LogLevel> (level), code % 1000u))
					result.code = AdminResultCode::Invalid;
				break;
			}
			case AdminCommandKind::LogLevel:
				if (command.value < 0 || command.value >= static_cast<int32_t> (ADMIN_LOG_LEVEL_NAMES.size ()))
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid daemon log level");
					break;
				}
				i2p::log::Logger ().SetLogLevel (
					std::string (ADMIN_LOG_LEVEL_NAMES[static_cast<size_t> (command.value)]));
				result.value = command.value;
				SetAdminResultMessage (result, "daemon log level applied");
				break;
			case AdminCommandKind::AddressAdd:
			{
				// ADDRESS-ADD and ADDRESS-REPLACE share this path. Only the
				// explicit replace verb re-points an existing name; add reports
				// `exists` so a client can offer the replacement instead of
				// silently overwriting.
				auto & book = i2p::client::context.GetAddressBook ();
				const auto outcome = book.AddAddressChecked (BoundedAdminText (command.name, sizeof (command.name)),
					BoundedAdminText (command.destination, sizeof (command.destination)), command.enabled,
					command.addressRevision);
				switch (outcome)
				{
				case i2p::client::AddressAddResult::Ok:
					result.code = AdminResultCode::Ok;
					SetAdminResultMessage (result, command.enabled ? "address replaced" : "address added");
					break;
				case i2p::client::AddressAddResult::InvalidName:
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid address name");
					break;
				case i2p::client::AddressAddResult::InvalidDestination:
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid base64 destination");
					break;
				case i2p::client::AddressAddResult::Exists:
					result.code = AdminResultCode::Failed;
					result.outcome = AdminOutcome::Exists;
					SetAdminResultMessage (result, "address already exists; use replace to overwrite");
					break;
				case i2p::client::AddressAddResult::Unavailable:
					result.code = AdminResultCode::Unavailable;
					SetAdminResultMessage (result, "address book storage is unavailable");
					break;
				}
				break;
			}
			case AdminCommandKind::HostsCommit:
			case AdminCommandKind::AddressReview:
			case AdminCommandKind::PrivateBinding:
			case AdminCommandKind::AddressNote:
			case AdminCommandKind::AddressChoice:
			case AdminCommandKind::AddressConflict:
			case AdminCommandKind::AddressRemove:
			case AdminCommandKind::AddressBlock:
			case AdminCommandKind::AddressUnblock:
			{
				auto & book = i2p::client::context.GetAddressBook ();
				i2p::client::AddressBookMutationResult outcome;
				const char * success = "address updated";
				switch (command.kind)
				{
				case AdminCommandKind::HostsCommit:
					outcome = book.CommitHosts (BoundedAdminText (command.destination, sizeof (command.destination)),
						BoundedAdminText (command.name, sizeof (command.name)))
						? i2p::client::AddressBookMutationResult::Ok : i2p::client::AddressBookMutationResult::Unavailable;
					break;
				case AdminCommandKind::AddressReview:
					outcome = book.ResolveHostAction (BoundedAdminText (command.name, sizeof (command.name)), command.enabled);
					break;
				case AdminCommandKind::PrivateBinding:
				{
					const auto name = BoundedAdminText (command.name, sizeof (command.name));
					const auto value = BoundedAdminText (command.destination, sizeof (command.destination));
					const bool changed = value.empty ()
						? book.RemovePrivate (name, command.addressRevision, command.enabled)
						: book.PutPrivate (name, value, command.addressRevision, command.enabled);
					outcome = changed ? i2p::client::AddressBookMutationResult::Ok
						: i2p::client::AddressBookMutationResult::Unavailable;
					break;
				}
				case AdminCommandKind::AddressNote:
				{
					const auto data = BoundedAdminText (command.destination, sizeof (command.destination));
					const auto name = BoundedAdminText (command.name, sizeof (command.name));
					outcome = data.size () < 52 ? i2p::client::AddressBookMutationResult::InvalidDestination
						: book.SetNote (name, data.substr (0, 52), command.addressRevision, data.substr (52));
					break;
				}
				case AdminCommandKind::AddressChoice:
				{
					const auto pair = BoundedAdminText (command.destination, sizeof (command.destination));
					const auto name = BoundedAdminText (command.name, sizeof (command.name));
					if (pair.size () != 105 || pair.front () != (command.enabled ? 'S' : 'D'))
						outcome = i2p::client::AddressBookMutationResult::InvalidDestination;
					else
						outcome = command.enabled ? book.SelectPrimary (name, pair.substr (1, 52), pair.substr (53))
												  : book.RemoveAlternative (name, pair.substr (1, 52), pair.substr (53));
					break;
				}
				case AdminCommandKind::AddressConflict:
				{
					const auto name = BoundedAdminText (command.name, sizeof (command.name));
					const auto offered = BoundedAdminText (command.destination, sizeof (command.destination));
					outcome = book.ResolveConflict (name, offered, command.addressRevision, command.enabled);
					success = command.enabled ? "address conflict adopted" : "address conflict kept";
					break;
				}
				case AdminCommandKind::AddressRemove:
					outcome = book.RemoveAddress (command.name);
					success = "address removed";
					break;
				case AdminCommandKind::AddressBlock:
					outcome = book.BlockAddress (command.name);
					success = "address blocked";
					break;
				default:
					outcome = book.UnblockAddress (command.name);
					success = "address unblocked";
					break;
				}
				switch (outcome)
				{
				case i2p::client::AddressBookMutationResult::Ok:
					result.code = AdminResultCode::Ok;
					SetAdminResultMessage (result, success);
					break;
				case i2p::client::AddressBookMutationResult::InvalidName:
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid address name");
					break;
				case i2p::client::AddressBookMutationResult::InvalidDestination:
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid base64 destination");
					break;
				case i2p::client::AddressBookMutationResult::Exists:
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "address already exists with another destination");
					break;
				case i2p::client::AddressBookMutationResult::NotFound:
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, "address not found");
					break;
				case i2p::client::AddressBookMutationResult::Unavailable:
					result.code = AdminResultCode::Unavailable;
					SetAdminResultMessage (result, "address book storage is unavailable");
					break;
				}
				break;
			}
			case AdminCommandKind::NetDbBan:
			case AdminCommandKind::NetDbUnban:
			{
				const auto text = BoundedAdminText (command.name, sizeof (command.name));
				i2p::data::IdentHash hash { };
				if (text.empty () || hash.FromBase64 (text) != i2p::data::IdentHash::len)
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid base64 router hash");
					break;
				}
				if (command.kind == AdminCommandKind::NetDbBan)
				{
					using BanResult = i2p::transport::Transports::BanResult;
					const auto admission = i2p::transport::transports.BanRouter (hash);
					if (admission == BanResult::Full)
					{
						result.code = AdminResultCode::Failed;
						SetAdminResultMessage (result, "router ban list is full");
						break;
					}
					if (admission == BanResult::Scheduled)
						SetAdminResultMessage (result, "router banned until restart");
					else
					{
						result.code = AdminResultCode::Failed;
						SetAdminResultMessage (result, "router banned, disconnect not scheduled");
					}
				}
				else
				{
					if (!i2p::transport::transports.UnbanRouter (hash))
					{
						result.code = AdminResultCode::Failed;
						SetAdminResultMessage (result, "router is not in the runtime ban list");
						break;
					}
					SetAdminResultMessage (result, "router unbanned");
				}
				result.value = static_cast<int32_t> (i2p::data::GetRuntimeRouterBanCount ());
				break;
			}
			case AdminCommandKind::AddressSubAdd:
			case AdminCommandKind::AddressSubRemove:
			{
				const auto url = BoundedAdminText (command.destination, sizeof (command.destination));
				if (url.empty ())
				{
					result.code = AdminResultCode::Invalid;
					SetAdminResultMessage (result, "invalid subscription URL");
					break;
				}
				std::string error;
				auto & book = i2p::client::context.GetAddressBook ();
				const bool ok = command.kind == AdminCommandKind::AddressSubAdd ? book.AddSubscription (url, error)
																				: book.RemoveSubscription (url, error);
				if (!ok)
				{
					result.code = AdminResultCode::Failed;
					SetAdminResultMessage (result, error.empty () ? "subscription update failed" : error.c_str ());
					break;
				}
				result.value
					= static_cast<int32_t> (book.GetSubscriptions (i2p::client::MAX_SUBSCRIPTION_URLS).size ());
				SetAdminResultMessage (result,
					command.kind == AdminCommandKind::AddressSubAdd ? "subscription added" : "subscription removed");
				break;
			}
			default:
				result.code = AdminResultCode::Invalid;
				SetAdminResultMessage (result, "unknown admin command");
				break;
			}
		}
	}

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
	namespace
	{
		// Bounded policy for replacing a dead supervisor process. The
		// supervisor process owns only the log worker and its restart
		// loop; storage and network workers have separate lifetimes and
		// are not restarted here.
		constexpr auto LOG_SUPERVISOR_TICK = std::chrono::milliseconds (1000);
		constexpr auto LOG_RESTART_INITIAL_BACKOFF = std::chrono::milliseconds (500);
		constexpr auto LOG_RESTART_MAX_BACKOFF = std::chrono::milliseconds (30000);
		constexpr auto LOG_WORKER_STABLE_PERIOD = std::chrono::milliseconds (60000);
		constexpr unsigned LOG_RESTART_MAX_ATTEMPTS = 8;

		/*
		 * Sleep in bounded slices so shutdown never waits for a full
		 * backoff. */
		bool SleepUnlessStopping (const std::atomic<bool> & stop, std::chrono::milliseconds total)
		{
			const auto deadline = std::chrono::steady_clock::now () + total;
			while (!stop.load (std::memory_order_relaxed))
			{
				const auto left = std::chrono::duration_cast<std::chrono::milliseconds> (
					deadline - std::chrono::steady_clock::now ());
				if (left <= std::chrono::milliseconds (0)) return true;
				std::this_thread::sleep_for (std::min (left, std::chrono::milliseconds (100)));
			}
			return false;
		}

	}
#endif

	/*
	 * Spawn, configure and install one worker. Any previous worker is
	 * stopped and reaped first, so at most one live child exists at any
	 * time even when a caller skips the supervisor's reap step.
	 */
	bool Daemon_Singleton::PreparePrivsepWorkers ()
	{
#if defined(I2PD_NO_PRIVSEP)
		return true;
#elif !defined(_WIN32)
#if defined(__OpenBSD__) || (defined(__linux__) && !defined(__ANDROID__))
		bool verifier = false;
		i2p::config::GetOption ("privsep.reseedverifier", verifier);
		if (verifier && !d->verifierPrepared)
		{
			auto owner = i2p::privsep::MakeReseedVerifier ();
			if (!owner || !i2p::data::netdb.SetReseedVerifier (std::move (owner))) return false;
			d->verifierPrepared = true;
		}
#endif
		if (!d->privsepLog || d->logWorker) return true;
		return StartPrivsepLogWorker ();
#else
		return true;
#endif
	}

	void Daemon_Singleton::StopPrivsepWorkers ()
	{
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->verifierPrepared)
		{
			i2p::data::netdb.SetReseedVerifier ({});
			d->verifierPrepared = false;
		}
		// Unix startup can fail after init() has installed these backends.
		// Revoke callbacks before reaping their workers; delegated writes
		// must fail closed rather than retain a stopped storage authority.
		if (d->dataStorage)
		{
			i2p::data::ClearArtifactStorage ();
			d->dataStorage->Stop ();
			d->dataStorage.reset ();
		}
		if (d->routerStorage)
		{
			i2p::data::InstallRouterPersistenceWriter ([] (auto, auto) { return false; });
			i2p::data::InstallRouterPersistenceReader ([] (auto, auto) { return std::nullopt; });
			d->routerStorage->Stop ();
			d->routerStorage.reset ();
		}
		if (d->privsepLog) StopPrivsepLogWorker ();
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->verifierPrepared)
		{
			i2p::data::netdb.SetReseedVerifier ({});
			d->verifierPrepared = false;
		}
		if (d->windowsStorage)
		{
			i2p::data::InstallRouterPersistenceReader ([] (auto, auto) { return std::nullopt; });
			i2p::data::InstallRouterPersistenceWriter ([] (auto, auto) { return false; });
			d->windowsStorage->Stop ();
			d->windowsStorage.reset ();
		}
#endif
	}

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
	bool Daemon_Singleton::StartPrivsepLogWorker ()
	{
		// Enforce single ownership even if a future caller forgets to reap
		// the previous worker first.
		if (d->logWorker) d->logWorker->Stop (500);
		auto spawned = i2p::privsep::SpawnSupervisor ();
		if (!spawned)
		{
			std::cerr << "Daemon: cannot spawn privilege-separated supervisor: " << spawned.error () << std::endl;
			return false;
		}
		auto worker = std::make_unique<i2p::privsep::ChildProcess> (std::move (*spawned));
		auto channel = std::move (worker->ChannelFd ());
		i2p::expected<void, std::string> configured;
		if (!d->logSink)
		{
			d->logSink = std::make_unique<i2p::privsep::LogSink> (std::move (channel));
			configured = d->logSink->ConfigureProxy (d->privsepSyslog, d->privsepLogPath, "open-i2pd", d->rotateLog);
			if (!configured)
			{
				std::cerr << "Daemon: cannot configure supervisor: " << configured.error () << std::endl;
				d->logSink.reset ();
				worker->Stop (500);
				return false;
			}
		}
		else
		{
			configured = d->logSink->ReattachProxy (std::move (channel));
			if (!configured)
			{
				std::cerr << "Daemon: cannot reattach supervisor: " << configured.error () << std::endl;
				worker->Stop (500);
				return false;
			}
		}
		d->logWorker = std::move (worker);
		d->logWorkerStarted = std::chrono::steady_clock::now ();
		return true;
	}

	void Daemon_Singleton::StopPrivsepLogWorker ()
	{
		d->logSupervisorStop.store (true, std::memory_order_relaxed);
		// Join the monitor before touching the sink or worker: it may be in
		// StartPrivsepLogWorker() and about to replace d->logWorker. The stop
		// flag makes it return at the next bounded sleep. The worker itself
		// keeps running, so the graceful shutdown below can still flush.
		if (d->logSupervisor.joinable ()) d->logSupervisor.join ();
		// Central safety net: no path may destroy the sink while the logger
		// still holds a callback that captures its address. Normal stop and
		// start-failure paths already clear it; clearing here also covers an
		// early destructor or a future caller.
		i2p::log::Logger ().SetSink (nullptr);
		if (d->logSink) (void)d->logSink->Shutdown ();
		if (d->logSink) d->logSink.reset ();
		if (d->logWorker)
		{
			d->logWorker->Stop ();
			d->logWorker.reset ();
		}
	}

	void Daemon_Singleton::RunPrivsepLogSupervisor ()
	{
		i2p::util::SetThreadName ("privsep-mon");
		// Never steal process-directed shutdown signals from the main thread.
		// The worker child resets its mask after fork.
		sigset_t allSignals;
		sigfillset (&allSignals);
		pthread_sigmask (SIG_BLOCK, &allSignals, nullptr);
		unsigned attempts = 0;
		auto backoff = LOG_RESTART_INITIAL_BACKOFF;
		while (!d->logSupervisorStop.load (std::memory_order_relaxed))
		{
			if (!SleepUnlessStopping (d->logSupervisorStop, LOG_SUPERVISOR_TICK)) return;
			if (!d->logSink || !d->logWorker) continue;

			const bool running = d->logWorker->IsRunning ();
			const bool open = d->logSink->IsOpen ();
			if (running && open)
			{
				if (attempts != 0
					&& std::chrono::steady_clock::now () - d->logWorkerStarted >= LOG_WORKER_STABLE_PERIOD)
				{
					attempts = 0;
					backoff = LOG_RESTART_INITIAL_BACKOFF;
				}
				continue;
			}

			d->logWorker->Stop (500); // reap and release the old channel
			if (d->logSupervisorStop.load (std::memory_order_relaxed)) return;
			if (!d->privsepCanRestart || i2p::privsep::IsProcessCreationForbidden ())
			{
				// The OpenBSD runtime policy has proc only for reaping/signalling
				// and no exec; or the process-creation barrier is already set.
				// A dead supervisor cannot be replaced without widening the
				// core's capability set, and logging is terminal without a local
				// fallback.
				std::cerr << "Daemon: supervisor exited; core cannot replace it under the active sandbox"
						  << std::endl;
				return;
			}
			std::cerr << "Daemon: supervisor " << (running ? "channel closed" : "exited") << "; restarting"
					  << std::endl;
			if (attempts >= LOG_RESTART_MAX_ATTEMPTS)
			{
				std::cerr << "Daemon: supervisor restart limit reached; "
							 "log records are dropped (no local fallback)"
						  << std::endl;
				return;
			}
			if (!SleepUnlessStopping (d->logSupervisorStop, backoff)) return;
			++attempts;
			backoff = std::min (backoff * 2, LOG_RESTART_MAX_BACKOFF);
			if (!StartPrivsepLogWorker ())
			{
				std::cerr << "Daemon: supervisor restart failed (attempt " << attempts << ")" << std::endl;
			}
		}
	}
#endif

	Daemon_Singleton::Daemon_Singleton ()
		: isDaemon (false)
		, running (true)
		, d (std::make_unique<Daemon_Singleton_Private> ())
	{
	}
	Daemon_Singleton::~Daemon_Singleton ()
	{
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d && d->routerStorage) d->routerStorage->Stop ();
		if (d && d->logSink)
		{
			// Normal shutdown calls stop(), but an early exit or a failed
			// start must not leave the logger thread invoking a sink whose
			// owner is about to be destroyed with this object.
			i2p::log::Logger ().Stop ();
			i2p::log::Logger ().SetSink (nullptr);
			StopPrivsepLogWorker ();
		}
#endif
	}

	bool Daemon_Singleton::IsService () const
	{
		bool service = false;
		i2p::config::GetOption ("service", service);
		return service;
	}

	bool Daemon_Singleton::RequestRestart (std::string_view generation, bool immediate)
	{
		std::lock_guard lock (m_DrainMutex);
		if (!SupportsGracefulShutdown () || !running || GetGracefulShutdownInterval () > 0
			|| !RestartPolicy ().Arm (generation)) return false;
		StartDrainLocked (immediate);
		return true;
	}

	bool Daemon_Singleton::BeginGracefulShutdown ()
	{
		std::lock_guard lock (m_DrainMutex);
		if (!SupportsGracefulShutdown ()) return false;
		if (!running)
		{
			RestartPolicy ().Stop ();
			return false;
		}
		RestartPolicy ().Cancel ();
		// Signal-driven and IPC-driven requests are idempotent: a second
		// request while the drain is active must not restart the countdown.
		if (GetGracefulShutdownInterval () > 0) return true;
		StartDrainLocked (false);
		return true;
	}

	void Daemon_Singleton::StartDrainLocked (bool immediate)
	{

		m_GracefulTransitRestore = i2p::context.AcceptsTunnels ();
		i2p::context.SetAcceptsTunnels (false);
		int timeout = immediate ? 1 : i2p::tunnel::tunnels.GetTransitTunnelsExpirationTimeout ();
		if (timeout <= 0) timeout = 10 * 60;
		SetGracefulShutdownInterval (timeout);
		LogPrint (eLogInfo, "Daemon: Graceful shutdown after ", timeout, " seconds");
	}

	bool Daemon_Singleton::AdvanceDrain ()
	{
		std::lock_guard lock (m_DrainMutex);
		const int left = GetGracefulShutdownInterval ();
		if (!running || left <= 0) return false;
		SetGracefulShutdownInterval (left - 1);
		if (left > 1 && i2p::tunnel::tunnels.CountTransitTunnels ()) return false;
		running.store (false);
		RestartPolicy ().Drained ();
		return true;
	}

	bool Daemon_Singleton::CancelGracefulShutdown ()
	{
		std::lock_guard lock (m_DrainMutex);
		if (!SupportsGracefulShutdown () || !running) return false;
		RestartPolicy ().Cancel ();
		if (GetGracefulShutdownInterval () <= 0) return true;
		SetGracefulShutdownInterval (0);
		i2p::context.SetAcceptsTunnels (m_GracefulTransitRestore);
		m_GracefulTransitRestore = false;
		LogPrint (eLogInfo, "Daemon: Graceful shutdown cancelled");
		return true;
	}

	Daemon_Singleton::I2PControlRuntimeState Daemon_Singleton::GetI2PControlRuntimeState () const
	{
		I2PControlRuntimeState state;
		i2p::config::GetOption ("i2pcontrol.enabled", state.configured);
		std::lock_guard lock (d->i2pControlMutex);
		state.running = static_cast<bool> (d->m_I2PControlService);
		return state;
	}

	Daemon_Singleton::RuntimeServiceChange Daemon_Singleton::SetI2PControlRuntime (
		bool enabled, std::string & error)
	{
		error.clear ();
		std::lock_guard lock (d->i2pControlMutex);
		if (!enabled)
		{
			if (!d->m_I2PControlService) return RuntimeServiceChange::AlreadyStopped;
			try
			{
				d->m_I2PControlService->Stop ();
				d->m_I2PControlService.reset ();
				return RuntimeServiceChange::Stopped;
			}
			catch (const std::exception & e)
			{
				error = e.what ();
			}
			catch (...)
			{
				error = "I2PControl stop failed";
			}
			return RuntimeServiceChange::Failed;
		}
		if (d->m_I2PControlService) return RuntimeServiceChange::AlreadyRunning;
		try
		{
			std::string address;
			i2p::config::GetOption ("i2pcontrol.address", address);
			uint16_t port = 0;
			i2p::config::GetOption ("i2pcontrol.port", port);
			auto candidate = std::make_unique<i2p::client::I2PControlService> (address, port);
			candidate->Start ();
			d->m_I2PControlService = std::move (candidate);
			return RuntimeServiceChange::Started;
		}
		catch (const std::exception & e)
		{
			error = e.what ();
		}
		catch (...)
		{
			error = "I2PControl start failed";
		}
		return RuntimeServiceChange::Failed;
	}

	i2p::daemon::SybilServiceStatus Daemon_Singleton::GetSybilStatus () const
	{
		std::lock_guard lock (d->sybilMutex);
		if (!d->sybilService) return {};
		return d->sybilService->GetStatus ();
	}

	bool Daemon_Singleton::GetSybilReport (i2p::data::SybilReport & report) const
	{
		std::lock_guard lock (d->sybilMutex);
		if (!d->sybilService) return false;
		auto value = d->sybilService->GetReport ();
		if (!value) return false;
		report = std::move (*value);
		return true;
	}

	i2p::daemon::SybilRunResult Daemon_Singleton::RequestSybilRun (bool includeAll)
	{
		std::lock_guard lock (d->sybilMutex);
		if (!d->sybilService) return i2p::daemon::SybilRunResult::Stopped;
		return d->sybilService->RequestRun (includeAll ? std::optional<bool> (true)
														: std::optional<bool> ());
	}

	void Daemon_Singleton::setDataDir (std::string_view path)
	{
		if (!path.empty ()) DaemonDataDir = path;
	}

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
	namespace
	{
		/*
		 * A torrent tunnel may request isolated payload storage. The option
		 * is per tunnel section in tunnels.conf and tunnels.d (one .conf per
		 * tunnel) and is parsed by ClientContext much later, so the
		 * credential gate - which must run before the first pledge and the
		 * first spawn - needs a bounded pre-scan. Only an explicit true
		 * counts; ClientContext remains the authority for the value that is
		 * actually used, and the torrent storage worker/adoption path
		 * re-validates the delegated root independently.
		 */
		constexpr size_t MAX_TUNNEL_SCAN_FILES = 64;
		constexpr size_t MAX_TUNNEL_SCAN_BYTES = 256 * 1024;

		std::string_view TrimScanText (std::string_view text)
		{
			const auto first = text.find_first_not_of (" \t\r");
			if (first == std::string_view::npos) return { };
			const auto last = text.find_last_not_of (" \t\r");
			return text.substr (first, last - first + 1);
		}

		std::string LowerScanText (std::string_view text)
		{
			std::string lowered (text);
			for (auto & character : lowered)
				if (character >= 'A' && character <= 'Z') character = static_cast<char> (character - 'A' + 'a');
			return lowered;
		}

		bool TunnelFileRequestsIsolatedStorage (const std::string & path)
		{
			std::ifstream file (path);
			if (!file) return false;
			size_t budget = MAX_TUNNEL_SCAN_BYTES;
			std::string line;
			while (std::getline (file, line))
			{
				if (line.size () >= budget) return false;
				budget -= line.size ();
				const auto separator = line.find_first_of ("=:");
				if (separator == std::string::npos) continue;
				const auto key = LowerScanText (TrimScanText (std::string_view (line).substr (0, separator)));
				if (key != "isolatedstorage") continue;
				const auto value = LowerScanText (TrimScanText (std::string_view (line).substr (separator + 1)));
				if (value == "true" || value == "1" || value == "yes") return true;
			}
			return false;
		}

		bool InstalledTunnelsRequestIsolatedStorage ()
		{
			std::string tunnelsConfig;
			i2p::config::GetOption ("tunconf", tunnelsConfig);
			if (tunnelsConfig.empty ()) tunnelsConfig = i2p::fs::DataDirPath ("tunnels.conf");
			if (i2p::fs::Exists (tunnelsConfig) && TunnelFileRequestsIsolatedStorage (tunnelsConfig)) return true;

			std::string tunnelsDir;
			i2p::config::GetOption ("tunnelsdir", tunnelsDir);
			if (tunnelsDir.empty ()) tunnelsDir = i2p::fs::DataDirPath ("tunnels.d");
			std::error_code ec;
			if (!std::filesystem::is_directory (tunnelsDir, ec)) return false;
			size_t scanned = 0;
			std::filesystem::directory_iterator iterator (tunnelsDir, ec);
			const std::filesystem::directory_iterator end;
			while (!ec && iterator != end && scanned < MAX_TUNNEL_SCAN_FILES)
			{
				if (iterator->path ().extension () == ".conf")
				{
					++scanned;
					if (TunnelFileRequestsIsolatedStorage (iterator->path ().string ())) return true;
				}
				iterator.increment (ec);
			}
			return false;
		}

		/*
		 * The isolation switches that require a worker identity.
		 *
		 * They are read independently: `privsep.enabled` selects the log
		 * supervisor (still gated by `privsep.log`), `privsep.routerstorage`
		 * the fixed-file writer, `privsep.artifacts` the hash-named artifact
		 * writer, and an installed tunnel that requests `isolatedstorage` the
		 * torrent payload worker. Any() therefore decides whether a root core
		 * without a configured `privsep.user` must refuse startup, not
		 * whether a specific worker is configured.
		 */
		struct PrivsepFeatures
		{
			bool enabled = false;
			bool routerStorage = false;
			bool artifacts = false;
			bool network = false;
			bool signer = false;
			bool verifier = false;
			bool isolatedTorrentStorage = false;

			bool Any () const
			{
				return enabled || routerStorage || artifacts || network || signer || verifier || isolatedTorrentStorage;
			}
		};

		PrivsepFeatures ReadPrivsepFeatures ()
		{
			PrivsepFeatures features;
			i2p::config::GetOption ("privsep.enabled", features.enabled);
			i2p::config::GetOption ("privsep.routerstorage", features.routerStorage);
			i2p::config::GetOption ("privsep.artifacts", features.artifacts);
			i2p::config::GetOption ("privsep.network", features.network);
			bool tcp = false;
			i2p::config::GetOption ("privsep.ntcp2", tcp);
			features.network |= tcp;
			i2p::config::GetOption ("privsep.routersigner", features.signer);
			i2p::config::GetOption ("privsep.reseedverifier", features.verifier);
			features.isolatedTorrentStorage = InstalledTunnelsRequestIsolatedStorage ();
			return features;
		}

		/*
		 * Resolve and install the worker identity.
		 *
		 * Runs before the first pledge (name-service lookups need ambient
		 * filesystem access), before the logger thread and before the first
		 * spawn. A root core with any isolation feature enabled and no
		 * configured `privsep.user` fails startup: silently continuing would
		 * give the workers root's ambient authority while claiming isolation.
		 * No chroot is attempted; credential drop happens in the forked
		 * child.
		 */
		bool PreparePrivsepIdentity ()
		{
			std::string user, group;
			i2p::config::GetOption ("privsep.user", user);
			i2p::config::GetOption ("privsep.group", group);
			auto resolved = i2p::privsep::ResolveWorkerCredentials (user, group);
			if (!resolved)
			{
				std::cerr << "Daemon: privsep identity: " << resolved.error () << std::endl;
				return false;
			}
			// An unprivileged core cannot switch a child to a different uid/gid:
			// setuid/setgid would fail after fork, so reject the configuration
			// now with an explicit message instead of failing the first spawn.
			if (resolved->configured && ::geteuid () != 0
				&& (resolved->uid != static_cast<uint32_t> (::geteuid ())
					|| resolved->gid != static_cast<uint32_t> (::getegid ())))
			{
				std::cerr << "Daemon: privsep identity: an unprivileged daemon cannot switch to another "
							 "uid/gid"
						  << std::endl;
				return false;
			}
			// The resolver rejects uid/gid 0 for a configured identity, so the
			// installed pair is either the current identity or unprivileged.
			i2p::privsep::SetWorkerCredentials (*resolved);
			if (!ReadPrivsepFeatures ().Any ()) return true;
			if (::geteuid () == 0 && !resolved->configured)
			{
				std::cerr << "Daemon: worker isolation requires an unprivileged identity; "
							 "configure privsep.user or run as a dedicated user"
						  << std::endl;
				return false;
			}
			return true;
		}
	}
#endif

	bool Daemon_Singleton::init (int argc, char * argv[])
	{
		return init (argc, argv, nullptr);
	}

	bool Daemon_Singleton::init (int argc, char * argv[], std::shared_ptr<std::ostream> logstream)
	{
		auto rollbackPhase = [this] (DaemonInitPhase phase)
		{
			// The private-data access below is compiled out on Windows, Android
			// and I2PD_NO_PRIVSEP builds; keep the capture used there too.
			(void)d;
			switch (phase)
			{
			case DaemonInitPhase::Logging:
				// init() owns the destination setup; the logger worker starts
				// later in start(). Reset only this component, not the daemon.
				i2p::log::Logger ().Stop ();
				(void)i2p::log::Logger ().ResetDestination ();
				break;
			case DaemonInitPhase::RouterContext: i2p::context.ResetAfterFailedInit (); break;
			case DaemonInitPhase::RouterStorage:
				// Replace the callbacks before stopping their authority. A failed
				// isolated initialization must never fall back to core access.
				i2p::data::InstallRouterPersistenceWriter ([] (auto, auto) { return false; });
#if defined(_WIN32) || (!defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP))
				i2p::data::InstallRouterPersistenceReader ([] (auto, auto) { return std::nullopt; });
#endif
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
				if (d->routerStorage)
				{
					d->routerStorage->Stop ();
					d->routerStorage.reset ();
				}
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
				StopPrivsepWorkers ();
#endif
				break;
			case DaemonInitPhase::DataStorage:
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
				// Revoke artifact authority before stopping the worker that owns
				// it, for the same reason as the fixed files.
				i2p::data::ClearArtifactStorage ();
				if (d->dataStorage)
				{
					d->dataStorage->Stop ();
					d->dataStorage.reset ();
				}
#endif
				break;
			case DaemonInitPhase::Crypto: i2p::crypto::TerminateCrypto (); break;
			}
		};
		// Rollback must finish before releasing the directory.
		if (d->directoryLock) return false;
		auto directoryLock = std::make_unique<DataDirectoryLock> ();
		DaemonInitTransaction initTransaction (rollbackPhase);

		i2p::config::Init ();
		i2p::config::ParseCmdline (argc, argv);

		std::string config;
		i2p::config::GetOption ("conf", config);
		std::string datadir;
		if (DaemonDataDir != "")
		{
			datadir = DaemonDataDir;
		}
		else
		{
			i2p::config::GetOption ("datadir", datadir);
		}

		i2p::fs::DetectDataDir (datadir, IsService ());
#ifdef __OpenBSD__
		i2p::fs::DetectDataDir (AbsolutePath (i2p::fs::GetDataDir ()), IsService ());
#else
#ifndef _WIN32
		// Keep the lock and all later data paths anchored across chdir.
		if (!i2p::fs::GetDataDir ().empty ())
			i2p::fs::DetectDataDir (std::filesystem::absolute (i2p::fs::GetDataDir ()).string (), IsService ());
#endif
		i2p::fs::Init ();
#endif

		datadir = i2p::fs::GetDataDir ();

		if (config == "")
		{
			config = i2p::fs::DataDirPath ("i2pd.conf");
			if (!i2p::fs::Exists (config))
			{
				// use i2pd.conf only if exists
				config = ""; /* reset */
			}
		}

		i2p::config::ParseConfig (config);
		i2p::config::Finalize ();

		bool privsepEnabled = false, privsepArtifacts = false;
		i2p::config::GetOption ("privsep.enabled", privsepEnabled);
		i2p::config::GetOption ("privsep.artifacts", privsepArtifacts);
#if (defined(__linux__) || defined(__OpenBSD__)) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
		constexpr bool artifactPlatform = true;
#else
		constexpr bool artifactPlatform = false;
#endif
		if (!i2p::data::SupportsArtifactConfiguration (privsepArtifacts, privsepEnabled, artifactPlatform))
		{
			std::cerr << "Daemon: privsep.artifacts requires privsep.enabled and data worker support" << std::endl;
			return false;
		}

#ifdef __OpenBSD__
		// A datadir in the configuration is not available during config
		// lookup.
		std::string configuredDataDir = DaemonDataDir;
		if (configuredDataDir.empty ()) i2p::config::GetOption ("datadir", configuredDataDir);
		i2p::fs::DetectDataDir (configuredDataDir, IsService ());
		i2p::fs::DetectDataDir (AbsolutePath (i2p::fs::GetDataDir ()), IsService ());
		datadir = i2p::fs::GetDataDir ();
		i2p::fs::Init ();
		i2p::config::SetOption ("conf", AbsolutePath (config));
		for (const char * option :
			{ "tunconf", "tunnelsdir", "certsdir", "logfile", "pidfile", "reseed.file", "reseed.zipfile",
				"addressbook.hostsfile", "tui.socket", "openbsd.pledge_file", "openbsd.unveil_file" })
		{
			std::string path;
			i2p::config::GetOption (option, path);
			if (!path.empty ()) i2p::config::SetOption (option, AbsolutePath (path));
		}
#endif

		if (!directoryLock->Acquire ())
		{
			std::cerr << "Daemon: Data directory lock unavailable" << std::endl;
			return false;
		}
		if (!i2p::data::LoadRegionPolicy ())
		{
			LogPrint (eLogCritical, "Daemon: Invalid offline region policy");
			return false;
		}
		if (!NetworkPlanStore::Instance ().Load ())
		{
			LogPrint (eLogCritical, "Daemon: Invalid network policy");
			return false;
		}
		i2p::config::GetOption ("daemon", isDaemon);
		bool foreground = false;
		i2p::config::GetOption ("foreground", foreground);
		// A service manager must retain the process. --foreground overrides a
		// daemon=true directive that a local administrator may have left in
		// the configuration file.
		if (foreground) isDaemon = false;

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		// The worker identity must be resolved and installed before the
		// first pledge (name-service lookups), before the logger thread
		// starts and before any spawn helper runs. A root core with isolation
		// requested and no configured `privsep.user` fails here instead of
		// degrading silently.
		if (!PreparePrivsepIdentity ()) return false;
#endif

		std::string certsdir;
		i2p::config::GetOption ("certsdir", certsdir);
		i2p::fs::SetCertsDir (certsdir);

		certsdir = i2p::fs::GetCertsDir ();

		std::string logs = "";
		i2p::config::GetOption ("log", logs);
		std::string logfile = "";
		i2p::config::GetOption ("logfile", logfile);
		std::string loglevel = "";
		i2p::config::GetOption ("loglevel", loglevel);
		bool logclftime;
		i2p::config::GetOption ("logclftime", logclftime);

		/* setup logging */
#if defined(_WIN32) || defined(I2PD_NO_PRIVSEP)
		bool rotateLog = false;
		i2p::config::GetOption ("privsep.logrotate", rotateLog);
		if (rotateLog) return false;
#endif
		initTransaction.Run (DaemonInitPhase::Logging, [] { });
		i2p::log::Logger ().SetTimeFormat (logclftime ? "[%d/%b/%Y:%H:%M:%S %z]" : "%H:%M:%S");

#if defined(WIN32_APP)
		// The Windows GUI logs to a file
		logs = "file";
#else
		if (isDaemon && (logs == "" || logs == "stdout")) logs = "file";
#endif

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		bool privsepLogEnabled = false;
		i2p::config::GetOption ("privsep.logrotate", d->rotateLog);
		i2p::config::GetOption ("privsep.log", privsepLogEnabled);
		d->privsepLog = privsepEnabled && privsepLogEnabled && !logstream;
		// The isolated log worker's standard descriptors are pinned to
		// /dev/null by the spawner, so a foreground/stdout sink would
		// silently discard every record. Require an explicit file or syslog
		// destination instead of accepting a dead sink.
		if (d->privsepLog && logs != "file" && logs != "syslog")
		{
			LogPrint (eLogCritical, "Daemon: privsep.log requires log = file or log = syslog");
			return false;
		}
		if (d->rotateLog && (!d->privsepLog || logs != "file")) return false;
		d->privsepArtifacts = privsepEnabled && privsepArtifacts;
#ifdef __OpenBSD__
		// The runtime policy drops exec; proc is retained only when an
		// owned supervisor or verifier must be reaped. UnixDaemon::start()
		// installs the process-creation barrier only when openbsd pledge or
		// unveil is active, so this decision and the barrier stay coherent.
		bool openbsdPledge = false, openbsdUnveil = false;
		i2p::config::GetOption ("openbsd.pledge_enabled", openbsdPledge);
		i2p::config::GetOption ("openbsd.unveil_enabled", openbsdUnveil);
		d->privsepCanRestart = !(openbsdPledge || openbsdUnveil);
#endif
#endif

#if defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		bool enabled = false, delegateLog = false;
		i2p::config::GetOption ("privsep.enabled", enabled);
		i2p::config::GetOption ("privsep.log", delegateLog);
		d->windowsLogPath.clear ();
		if (enabled && delegateLog && (logs != "file" || logstream))
		{
			LogPrint (eLogCritical, "Windows: Isolated logging requires a dedicated file");
			return false;
		}
#endif
		i2p::log::Logger ().SetLogLevel (loglevel);
		if (logstream)
		{
			LogPrint (eLogInfo, "Log: Sending messages to std::ostream");
			i2p::log::Logger ().SendTo (logstream);
		}
		else if (logs == "file")
		{
			if (logfile == "") logfile = i2p::fs::DataDirPath ("i2pd.log");
#ifdef __OpenBSD__
			i2p::config::SetOption ("logfile", logfile);
#endif
			LogPrint (eLogInfo, "Log: Sending messages to ", logfile);
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			if (d->privsepLog)
				d->privsepLogPath = logfile;
			else
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			if (enabled && delegateLog)
			{
				std::error_code ec;
				auto path = std::filesystem::absolute (logfile, ec);
				if (ec || path.empty ()) return false;
				d->windowsLogPath = path.make_preferred ().native ();
			}
			else
#endif
			{
				i2p::log::Logger ().SendTo (logfile);
			}
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		}
		else if (logs == "syslog")
		{
			LogPrint (eLogInfo, "Log: Sending messages to syslog");
			if (d->privsepLog)
				d->privsepSyslog = true;
			else
			{
				i2p::log::Logger ().SendTo ("open-i2pd", LOG_DAEMON);
			}
#elif !defined(_WIN32)
		}
		else if (logs == "syslog")
		{
			LogPrint (eLogInfo, "Log: Sending messages to syslog");
			i2p::log::Logger ().SendTo ("open-i2pd", LOG_DAEMON);
#endif
		}
		else
		{
			// use stdout -- default
		}

		LogPrint (eLogNone, "openi2pd v", VERSION, " (", I2P_VERSION, ") starting...");
		LogPrint (eLogDebug, "FS: Main config file: ", config);
		LogPrint (eLogDebug, "FS: Data directory: ", datadir);
		LogPrint (eLogDebug, "FS: Certificates directory: ", certsdir);

		bool precomputation;
		i2p::config::GetOption ("precomputation.elgamal", precomputation);
		bool ssu;
		i2p::config::GetOption ("ssu", ssu);
		if (!ssu && i2p::config::IsDefault ("precomputation.elgamal"))
			precomputation = false; // we don't elgamal table if no ssu, unless it's specified explicitly
		// OpenBSD installs its first pledge after every worker has been
		// created, in UnixDaemon::start(). No window therefore needs exec
		// or id; a restricted process never executes another image.
		initTransaction.Run (DaemonInitPhase::Crypto,
			[&]
			{
				if (!i2p::crypto::InitCrypto (precomputation))
					throw std::runtime_error ("Crypto: required libcrypto provider algorithms are unavailable");
			});

		i2p::transport::InitAddressFromIface (); // get address4/6 from interfaces

		int netID;
		i2p::config::GetOption ("netid", netID);
		i2p::context.SetNetID (netID);

		bool checkReserved;
		i2p::config::GetOption ("reservedrange", checkReserved);
		i2p::transport::transports.SetCheckReserved (checkReserved);
		bool diversity = true;
		i2p::config::GetOption ("tunneldiversity", diversity);
		i2p::transport::transports.SetTunnelDiversity (diversity);

		bool routerStorage = false;
		i2p::config::GetOption ("privsep.routerstorage", routerStorage);
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		// UnixDaemon::start() forks for daemon mode only after init(). A
		// storage worker started here would become a child of the parent
		// that exits, so the daemon child would lose wait/reap ownership
		// (and ECHILD would look like a reaped child). Require foreground
		// mode instead of orphaning a worker or exposing configuration in
		// the diagnostic.
		if (isDaemon && (routerStorage || privsepArtifacts))
		{
			LogPrint (eLogCritical, "Daemon: Privilege-separated storage workers require foreground mode");
			return false;
		}
#endif
#if defined(_WIN32) || (!defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP))
		if (routerStorage)
			i2p::data::InstallRouterPersistenceReader ([] (auto, auto) { return std::nullopt; });
		else
			i2p::data::InstallRouterPersistenceReader ({});
#endif
		if (routerStorage)
		{
			const bool storageReady = initTransaction.Run (DaemonInitPhase::RouterStorage,
				[&] ()
				{
					i2p::data::InstallRouterPersistenceWriter ([] (auto, auto) { return false; });
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
					std::string error;
					d->routerStorage = std::make_shared<i2p::privsep::RouterStorageClient> ();
					if (!d->routerStorage->Start (i2p::fs::GetDataDir (), error))
					{
						LogPrint (eLogError, "Daemon: Required router storage failed: ", error);
						return false;
					}
					i2p::data::InstallRouterPersistenceWriter (
						[worker = d->routerStorage] (auto file, auto bytes) { return worker->Write (file, bytes); });
					i2p::data::InstallRouterPersistenceReader (
						[worker = d->routerStorage] (auto file, auto output) -> std::optional<size_t>
						{ return worker->Read (file, output); });
					return true;
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
					using namespace i2p::privsep;
					std::error_code ec;
					auto root = std::filesystem::absolute (i2p::fs::GetDataDir (), ec);
					if (ec || root.empty ()) return false;
					std::wstring image (32768, L'\0');
					const auto length = GetModuleFileNameW (nullptr, image.data (), static_cast<DWORD> (image.size ()));
					if (!length || length >= image.size ()) return false;
					image.resize (length);
					WindowsWorkerSupervisorConfig workerConfig;
					workerConfig.executable = std::move (image);
					workerConfig.role = WindowsWorkerRole::Storage;
					workerConfig.persistentWriteRoot = root.make_preferred ().native ();
					auto worker = std::make_shared<WindowsWorkerSupervisor> ("windows-storage", std::move (workerConfig));
					if (!worker->Start ()) return false;
					if (!worker->StartMonitor ())
					{
						LogPrint (eLogError, "Daemon: Windows router storage monitor unavailable");
						return false;
					}
					d->windowsStorage = worker;
					i2p::data::InstallRouterPersistenceReader (
						[target = std::weak_ptr (worker)] (auto file, auto output) -> std::optional<size_t>
						{
							auto live = target.lock ();
							if (!live) return std::nullopt;
							return live->ReadRouterFile (static_cast<uint8_t> (file), output);
						});
					i2p::data::InstallRouterPersistenceWriter (
						[target = std::weak_ptr (worker)] (auto file, auto bytes)
						{
							auto live = target.lock ();
							return live && live->WriteRouterFile (static_cast<uint8_t> (file), bytes);
						});
					return true;
#else
					LogPrint (eLogError, "Daemon: Router storage worker unavailable on this platform");
					return false;
#endif
				});
			if (!storageReady) return false;
		}
		else
		{
			i2p::data::InstallRouterPersistenceWriter ({ });
#if defined(_WIN32) || (!defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP))
			i2p::data::InstallRouterPersistenceReader ({ });
#endif
		}

#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->privsepArtifacts)
		{
			// The data worker joins the same isolation phase as the fixed-file
			// router storage: both are persistence authority, and a rollback
			// must revoke both before either process is stopped.
			initTransaction.Run (DaemonInitPhase::DataStorage,
				[&] ()
				{
					// Fail closed until the isolated writer is actually installed.
					i2p::data::ClearArtifactStorage ();
#if !defined(__ANDROID__)
					std::string error;
					d->dataStorage = std::make_shared<i2p::privsep::DataStorageClient> ();
					if (!d->dataStorage->Start (i2p::fs::GetDataDir (), error))
					{
						// Refuse startup without exposing input names.
						LogPrint (eLogError, "Daemon: Data storage worker unavailable");
						d->dataStorage->Stop ();
						d->dataStorage.reset ();
						i2p::data::ClearArtifactStorage ();
						return;
					}
					auto client = d->dataStorage;
					i2p::data::InstallArtifactStorage ([client] (i2p::data::StorageArtifact kind, std::string_view name,
														   std::span<const uint8_t> bytes)
						{ return client->Write (kind, name, bytes); },
						[client] (i2p::data::StorageArtifact kind, std::string_view name)
						{ return client->Remove (kind, name); },
						[client] (std::string_view name, std::span<char> output)
						{ return client->ReadPrivate (name, output); },
						[client] (std::vector<uint64_t> & epochs, bool & truncated)
						{ return client->ListReports (epochs, truncated); });
					LogPrint (eLogInfo, "Daemon: Artifact writes and registered private reads are delegated");
#else
				LogPrint (eLogError, "Daemon: Data storage worker unavailable on this platform");
#endif
				});
			if (!i2p::data::IsArtifactStorageInstalled ()) return false;
		}
#endif

		std::shared_ptr<i2p::data::RouterInfoSigner> routerSigner;
		bool delegateSigning = false;
		i2p::config::GetOption ("privsep.routersigner", delegateSigning);
		if (delegateSigning)
		{
#if defined(__linux__) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
			bool useSSU2 = true;
			std::string configuredFamily;
			i2p::config::GetOption ("ssu2.enabled", useSSU2);
			i2p::config::GetOption ("family", configuredFamily);
			if (isDaemon || !configuredFamily.empty () || netID != I2PD_NET_ID)
			{
				LogPrint (eLogCritical, "Router signer requires foreground, no family and the default network");
				return false;
			}
			if (!routerStorage || !i2p::data::GetRouterPersistenceReader ())
			{
				LogPrint (eLogCritical, "Router signer requires delegated router storage");
				return false;
			}
			routerSigner = i2p::privsep::MakeRouterSigner (i2p::fs::DataDirPath (i2p::ROUTER_KEYS), useSSU2);
#else
			LogPrint (eLogCritical, "Router signer unavailable on this platform");
			return false;
#endif
		}
		initTransaction.Run (DaemonInitPhase::RouterContext,
			[&routerSigner] { i2p::context.Init (std::move (routerSigner)); });

		i2p::transport::InitTransports ();

		bool isFloodfill;
		i2p::config::GetOption ("floodfill", isFloodfill);
		if (isFloodfill)
		{
			LogPrint (eLogInfo, "Daemon: Router configured as floodfill");
			i2p::context.SetFloodfill (true);
		}
		else
			i2p::context.SetFloodfill (false);

		bool transit;
		i2p::config::GetOption ("notransit", transit);
		i2p::context.SetAcceptsTunnels (!transit);
		uint32_t transitTunnels;
		i2p::config::GetOption ("limits.transittunnels", transitTunnels);
		if (transitTunnels < 2) transitTunnels = 2;
		if (isFloodfill && i2p::config::IsDefault ("limits.transittunnels"))
			transitTunnels *= 2; // double default number of transit tunnels for floodfill
		i2p::tunnel::tunnels.SetMaxNumTransitTunnels (transitTunnels);

		/* this section also honors 'floodfill' flag, if set above */
		std::string bandwidth;
		i2p::config::GetOption ("bandwidth", bandwidth);
		if (bandwidth.length () > 0)
		{
			const auto NumBandwithRegex = std::regex (R"(^\d+$)");
			const auto BandwithRegex = std::regex (R"((\d+)(b|kb|mb|gb))");
			std::smatch bandWithMatch;

			if (bandwidth.length () == 1 && ((bandwidth[0] >= 'K' && bandwidth[0] <= 'P') || bandwidth[0] == 'X'))
			{
				i2p::context.SetBandwidth (bandwidth[0]);
				LogPrint (eLogInfo, "Daemon: Bandwidth set to ", i2p::context.GetBandwidthLimit (), "KBps");
			}
			else if (std::regex_match (bandwidth, bandWithMatch, BandwithRegex))
			{
				const auto number = bandWithMatch[1].str ();
				const auto unit = bandWithMatch[2].str ();
				int limit = std::atoi (number.c_str ());
				if (unit == "b")
				{
					limit /= 1000;
				}
				else if (unit == "mb")
				{
					limit *= 1000;
				}
				else if (unit == "gb")
				{
					limit *= 1000000;
				}
				// if limit more than 32 bits then its will be negative
				if (limit < 0)
				{
					LogPrint (eLogInfo, "Daemon: Unexpected bandwidth ", bandwidth, ". Set to 'low'");
					i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_LOW_BANDWIDTH2);
				}
				else
				{
					i2p::context.SetBandwidth (limit);
				}
			}
			else if (std::regex_search (bandwidth, NumBandwithRegex))
			{
				auto value = std::atoi (bandwidth.c_str ());
				if (value > 0)
				{
					i2p::context.SetBandwidth (value);
					LogPrint (eLogInfo, "Daemon: Bandwidth set to ", i2p::context.GetBandwidthLimit (), " KBps");
				}
				else
				{
					LogPrint (eLogInfo, "Daemon: Unexpected bandwidth ", bandwidth, ". Set to 'low'");
					i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_LOW_BANDWIDTH2);
				}
			}
		}
		else if (isFloodfill)
		{
			LogPrint (eLogInfo, "Daemon: Floodfill bandwidth set to 'extra'");
			i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_EXTRA_BANDWIDTH2);
		}
		else
		{
#if IS_X86_64
			if (std::thread::hardware_concurrency () >= 4) // quad core or more
			{
				LogPrint (eLogInfo, "Daemon: bandwidth set to 'extra'");
				i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_EXTRA_BANDWIDTH1);
			}
			else
			{
				LogPrint (eLogInfo, "Daemon: bandwidth set to 'high'");
				i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_HIGH_BANDWIDTH);
			}
#else
			LogPrint (eLogInfo, "Daemon: bandwidth set to 'low'");
			i2p::context.SetBandwidth (i2p::data::CAPS_FLAG_LOW_BANDWIDTH2);
#endif
		}

		int shareRatio;
		i2p::config::GetOption ("share", shareRatio);
		i2p::context.SetShareRatio (shareRatio);

		std::string family;
		i2p::config::GetOption ("family", family);
		const bool explicitFamily = !i2p::config::IsDefault ("family");
		if (!i2p::context.RestoreFamily (family, explicitFamily))
		{
			LogPrint (eLogError, "Daemon: Router family enrollment failed");
			if (explicitFamily || !family.empty () || !i2p::context.GetFamily ().empty ()) return false;
		}

		bool trust;
		i2p::config::GetOption ("trust.enabled", trust);
		if (trust)
		{
			LogPrint (eLogInfo, "Daemon: Explicit trust enabled");
			std::string f;
			i2p::config::GetOption ("trust.family", f);
			std::string_view fam (f);
			std::string routers;
			i2p::config::GetOption ("trust.routers", routers);
			bool restricted = false;
			if (fam.length () > 0)
			{
				std::vector<std::string_view> fams;
				size_t pos = 0, comma;
				do
				{
					comma = fam.find (',', pos);
					fams.push_back (fam.substr (pos, comma != std::string::npos ? comma - pos : std::string::npos));
					pos = comma + 1;
				} while (comma != std::string::npos);
				i2p::transport::transports.RestrictRoutesToFamilies (fams);
				restricted = fams.size () > 0;
			}
			if (!routers.empty ())
			{
				auto idents = i2p::data::ExtractIdentHashes (routers);
				LogPrint (eLogInfo, "Daemon: Setting restricted routes to use ", idents.size (), " trusted routers");
				i2p::transport::transports.RestrictRoutesToRouters (idents);
				restricted = idents.size () > 0;
			}
			if (!restricted) LogPrint (eLogError, "Daemon: No trusted routers of families specified");
			bool hidden;
			i2p::config::GetOption ("trust.hidden", hidden);
			if (hidden)
			{
				LogPrint (eLogInfo, "Daemon: Hidden mode enabled");
				i2p::context.SetHidden (true);
			}
		}

		std::string language;
		i2p::config::GetOption ("lang", language);
		i2p::i18n::SetLanguage (language);

		// No asynchronous writer may cross the daemon fork.
		if (!i2p::context.DrainPersistence ()) return false;
		d->directoryLock = std::move (directoryLock);
		initTransaction.Commit ();
		return true;
	}

	bool Daemon_Singleton::start ()
	{
		Events ().Record (RouterEvents::Kind::Start, 0, 1);
		RouterMemoryPressure ().Reset ();
		i2p::transport::RecentVersions ().Reset ();
		bool requireVerifier = false;
		i2p::config::GetOption ("privsep.reseedverifier", requireVerifier);
		if (requireVerifier)
		{
#if defined(__linux__) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
			// The Unix daemon has completed its optional fork here.
			if (!PreparePrivsepWorkers ()) return false;
#elif defined(__OpenBSD__) && !defined(I2PD_NO_PRIVSEP)
			if (!d->verifierPrepared) return false;
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			auto owner = i2p::privsep::MakeReseedVerifier ();
			if (!owner || !i2p::data::netdb.SetReseedVerifier (std::move (owner))) return false;
			d->verifierPrepared = true;
#elif defined(__ANDROID__)
			if (!i2p::android::PrepareReseedVerifier ()) return false;
#else
			LogPrint (eLogCritical, "Reseed verifier unavailable on this platform");
			return false;
#endif
		}
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->privsepLog)
		{
			// The supervisor is normally prepared before the OpenBSD runtime
			// sandbox is installed. Keep the lazy path for non-OpenBSD builds
			// and for callers that did not use PreparePrivsepWorkers().
			if (!d->logWorker && !StartPrivsepLogWorker ()) return false;
			if (!d->logSink) return false;
			// The sink object lives until the logger thread is stopped, so the
			// callback below never observes a replaced or freed sink.
			auto * sink = d->logSink.get ();
			i2p::log::Logger ().SetSink ([sink] (LogLevel level, std::time_t timestamp, std::string_view text)
				{
					const auto slot = sink->Write (static_cast<uint8_t> (level), timestamp, text);
					auto & logger = i2p::log::Logger ();
					if (!slot) logger.RecordWorkerDrop ();
					else
					{
						logger.RecordWorkerDelivery (slot != 3);
						if (slot != 3) logger.RecordWorkerSlot (slot);
					}
				});
		}
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (!d->windowsLogPath.empty ())
		{
			using namespace i2p::privsep;
			std::wstring image (32768, L'\0');
			const auto length = GetModuleFileNameW (nullptr, image.data (), static_cast<DWORD> (image.size ()));
			if (!length || length >= image.size ()) return false;
			image.resize (length);
			WindowsWorkerSupervisorConfig workerConfig;
			workerConfig.executable = std::move (image);
			workerConfig.role = WindowsWorkerRole::Log;
			workerConfig.persistentWriteRoot = d->windowsLogPath;
			auto sink = std::make_shared<WindowsWorkerSupervisor> ("windows-log", std::move (workerConfig));
			if (!sink->Start ()) return false;
			if (!sink->StartMonitor ())
			{
				LogPrint (eLogError, "Daemon: Windows log monitor unavailable");
				return false;
			}
			d->windowsLog = sink;
			// The logger's bounded consumer queue serializes deliveries.
			// An ambiguous send is dropped, never retried or redirected.
			i2p::log::Logger ().SetSink ([sink] (LogLevel level, std::time_t timestamp, std::string_view text)
				{
					using Delivery = i2p::privsep::WindowsWorkerSupervisor::Delivery;
					const auto delivery = sink->WriteLog (static_cast<uint8_t> (level), timestamp, text);
					if (delivery == Delivery::Rejected) i2p::log::Logger ().RecordWorkerDrop ();
					else i2p::log::Logger ().RecordWorkerDelivery (delivery == Delivery::Confirmed);
				});
		}
#endif
		i2p::log::Logger ().Start ();
		LogPrint (eLogInfo, "Daemon: Starting NetDB");
		i2p::data::netdb.Start ();

		bool upnp;
		i2p::config::GetOption ("upnp.enabled", upnp);
		if (upnp)
		{
			d->UPnP = std::make_unique<i2p::transport::UPnP> ();
			d->UPnP->Start ();
		}

		bool nettime;
		i2p::config::GetOption ("nettime.enabled", nettime);
		if (nettime)
		{
			d->m_NTPSync = std::make_unique<i2p::util::NTPTimeSync> ();
			d->m_NTPSync->Start ();
		}

		bool ntcp2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		bool ssu2;
		i2p::config::GetOption ("ssu2.enabled", ssu2);
		LogPrint (eLogInfo, "Daemon: Starting Transports");
		if (!ssu2) LogPrint (eLogInfo, "Daemon: SSU2 disabled");
		if (!ntcp2) LogPrint (eLogInfo, "Daemon: NTCP2 disabled");

		bool delegateUDP = false, delegateTCP = false;
		i2p::config::GetOption ("privsep.ntcp2", delegateTCP);
		std::shared_ptr<i2p::transport::StreamTransport> stream;
		i2p::config::GetOption ("privsep.network", delegateUDP);
		std::shared_ptr<i2p::transport::DatagramTransport> network;
		bool started = false;
		try
		{
#if defined(__linux__) && !defined(I2PD_NO_PRIVSEP)
#if defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (delegateTCP && ntcp2 && !i2p::context.SupportsMesh ())
			{
				std::string proxy, address4, address6;
				i2p::config::GetOption ("ntcp2.proxy", proxy);
				i2p::config::GetOption ("address4", address4);
				i2p::config::GetOption ("address6", address6);
				if (proxy.empty () && address4.empty () && address6.empty ())
					stream = i2p::privsep::MakeStreamTransport ();
			}
#endif
			if (delegateUDP && ssu2)
			{
				std::string proxy;
				i2p::config::GetOption ("ssu2.proxy", proxy);
				if (proxy.empty ()) network = i2p::privsep::MakeNetworkTransport ();
			}
#endif
			if ((!delegateUDP || network) && (!delegateTCP || stream))
			{
				i2p::transport::transports.Start (ntcp2, ssu2, network, stream);
				started = network ? (network->Port (false) || network->Port (true))
					: (i2p::transport::transports.IsBoundSSU2 () || i2p::transport::transports.IsBoundNTCP2 ());
				if (stream && !stream->Running ()) started = false;
			}
		}
		catch (...)
		{
			if (!delegateUDP && !delegateTCP) throw;
		}
		if (delegateTCP && !started)
			LogPrint (eLogCritical, "Daemon: Isolated direct NTCP2 unavailable");
		if (delegateUDP && !started)
			LogPrint (eLogCritical, "Daemon: Isolated direct SSU2 unavailable");
		if (started)
			LogPrint (eLogInfo, "Daemon: Transports started");
		else
		{
			LogPrint (eLogCritical, "Daemon: Failed to start Transports");
			// UPnP and NTP own threads too. start() is not followed by stop()
			// on failure, so tear them down here before their observers.
			if (d->UPnP)
			{
				d->UPnP->Stop ();
				d->UPnP = nullptr;
			}
			if (d->m_NTPSync)
			{
				d->m_NTPSync->Stop ();
				d->m_NTPSync = nullptr;
			}
			/* shut down netdb right away */
			i2p::transport::transports.Stop ();
			i2p::data::netdb.Stop ();
			if (!i2p::context.DrainPersistence ()) LogPrint (eLogError, "Daemon: Router persistence failed");
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			if (d->privsepLog)
			{
				// start() is not followed by stop() on failure; tear the sink
				// down here so the logger callback cannot dangle.
				i2p::log::Logger ().Stop ();
				i2p::log::Logger ().SetSink (nullptr);
				StopPrivsepLogWorker ();
			}
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
			if (d->windowsLog)
			{
				i2p::log::Logger ().Stop ();
				i2p::log::Logger ().SetSink (nullptr);
				d->windowsLog->Stop ();
				d->windowsLog.reset ();
			}
#endif
			return false;
		}

		LogPrint (eLogInfo, "Daemon: Starting Tunnels");
		i2p::tunnel::tunnels.Start ();

		LogPrint (eLogInfo, "Daemon: Starting Router context");
		i2p::context.Start ();

		LogPrint (eLogInfo, "Daemon: Starting Client");
		i2p::client::context.Start ();

		// I2P Control Protocol. Start the configured control service before
		// the administrative queue and TUI socket are exposed, so no
		// SERVICE-SET or SERVICES request can observe a half-initialized
		// control service. Later runtime transitions use the same state.
		bool i2pcontrol;
		i2p::config::GetOption ("i2pcontrol.enabled", i2pcontrol);
		if (i2pcontrol)
		{
			std::string i2pcpAddr;
			i2p::config::GetOption ("i2pcontrol.address", i2pcpAddr);
			uint16_t i2pcpPort;
			i2p::config::GetOption ("i2pcontrol.port", i2pcpPort);
			LogPrint (eLogInfo, "Daemon: Starting I2PControl at ", i2pcpAddr, ":", i2pcpPort);
			try
			{
				auto candidate = std::make_unique<i2p::client::I2PControlService> (i2pcpAddr, i2pcpPort);
				candidate->Start ();
				std::lock_guard lock (d->i2pControlMutex);
				d->m_I2PControlService = std::move (candidate);
			}
			catch (std::exception & ex)
			{
				// ThrowFatal only forwards to a platform throw function, which
				// exists in the Windows build alone. A configured control service
				// that cannot bind its endpoint, resolve its address or load its
				// certificate must therefore fail the start explicitly: skipping
				// it would run the router without the administration channel the
				// operator asked for and still report a successful start.
				LogPrint (eLogCritical, "Daemon: Failed to start I2PControl: ", ex.what ());
				ThrowFatal ("Unable to start I2PControl service at ", i2pcpAddr, ":", i2pcpPort, ": ", ex.what ());
				{
					std::lock_guard lock (d->i2pControlMutex);
					d->m_I2PControlService.reset ();
				}
				// Client/router contexts, tunnels, transports and NetDb are
				// already live. Tear them down in the normal order; the caller
				// turns the failed start into a nonzero exit.
				//
				// Android is the exception: its lifecycle helper owns exactly
				// one rollback stop after a failed start, so stopping here would
				// violate that contract and run teardown twice.
#if !defined(__ANDROID__)
				LogPrint (eLogError, "Daemon: Startup failed, stopping the services that already started");
				stop ();
#endif
				return false;
			}
		}
		i2p::tui::SetI2PControlStatusProvider (&DaemonI2PControlStatus);
		try
		{
			auto sybilConfig = i2p::daemon::LoadSybilServiceConfig ();
			const uint64_t sybilNowMs = static_cast<uint64_t> (
				i2p::util::GetMillisecondsSinceEpoch ());
			// Explicit load applies even when scheduled analysis is
			// disabled; failures leave the in-memory tables unchanged.
			if (sybilConfig.loadBlocklist)
			{
				try
				{
					i2p::daemon::LoadPersistedSybilBlocklist (sybilNowMs);
				}
				catch (...)
				{
					LogPrint (eLogWarning,
						"Daemon: Sybil persisted blocklist load failed closed");
				}
			}
			if (sybilConfig.persistReports && sybilConfig.enabled)
			{
				try
				{
					if (auto latest
						= i2p::daemon::GetLatestPersistedSybilReportMs ())
						sybilConfig.latestPersistedReportMs = *latest;
				}
				catch (...)
				{
					LogPrint (eLogWarning,
						"Daemon: Sybil persisted report listing failed");
				}
			}
			i2p::daemon::SybilReportPersistFunction reportPersist;
			if (sybilConfig.persistReports)
			{
				reportPersist = [sybilConfig] (const i2p::data::SybilReport & report)
				{
					i2p::daemon::PersistSybilReport (report,
						sybilConfig.intervalMs, sybilConfig.retentionMs);
				};
			}
			auto service = std::make_unique<i2p::daemon::SybilService> (
				[sybilConfig] (bool includeAll)
				{ return i2p::daemon::RunSybilAnalysis (includeAll, sybilConfig); },
				[sybilConfig] (const i2p::data::SybilReport & report,
					uint64_t nowMs, uint64_t blockMs)
				{
					std::vector<i2p::data::SybilBlocklistRecord> accepted;
					i2p::daemon::ApplySybilBlocking (
						report, nowMs, blockMs, accepted);
					if (sybilConfig.persistBlocklist && !accepted.empty ())
						i2p::daemon::PersistSybilBlocklistAdditions (
							accepted, nowMs);
				},
				std::move (reportPersist));
			service->Start (sybilConfig,
				static_cast<uint64_t> (i2p::context.GetUptime ()) * 1000ULL,
				sybilNowMs);
			{
				std::lock_guard lock (d->sybilMutex);
				d->sybilService = std::move (service);
			}
			i2p::tui::SetSybilProviders (&DaemonSybilStatus, &DaemonSybilReport);
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "Daemon: Sybil service unavailable");
			i2p::tui::SetSybilProviders (nullptr, nullptr);
		}
		catch (...)
		{
			LogPrint (eLogWarning, "Daemon: Sybil service unavailable");
			i2p::tui::SetSybilProviders (nullptr, nullptr);
		}

		// Destructive and router-wide TUI operations are serialized on this
		// daemon-owned executor, not executed on the local-IPC thread.
		if (!i2p::tui::StartAdminCommandQueue (&ExecuteAdminCommand))
			LogPrint (eLogWarning, "Daemon: Admin command queue unavailable");

#if !defined(__ANDROID__)
		// Android has no AF_UNIX TUI client. The in-app bridge calls the
		// shared request dispatcher directly; do not start an unused local
		// listener inside the app sandbox.
		bool tuiEnabled;
		i2p::config::GetOption ("tui.enabled", tuiEnabled);
		if (tuiEnabled)
		{
			std::string socketPath;
			i2p::config::GetOption ("tui.socket", socketPath);
			if (socketPath.empty ()) socketPath = i2p::fs::DataDirPath ("i2pd-tui.sock");
			// The TUI is optional: a failure to create its local IPC
			// endpoint must never prevent the router from running headless.
			d->tuiServer = std::make_unique<i2p::tui::Server> (socketPath);
			if (!d->tuiServer->Start ())
			{
				LogPrint (eLogWarning, "Daemon: TUI IPC disabled, router continues without it");
				d->tuiServer.reset ();
			}
		}
#endif
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->privsepLog && d->logSink && d->logWorker && !d->logSupervisor.joinable ())
		{
			// The monitor starts last so every earlier failure path can tear
			// down the worker without also having to stop a thread.
			d->logSupervisorStop.store (false, std::memory_order_relaxed);
			d->logSupervisor = std::thread ([this] { RunPrivsepLogSupervisor (); });
		}
#endif
		using Executor = boost::asio::io_context;
		d->trafficArchive = StartTrafficArchive ();
		d->progress = std::jthread ([network, stream] (std::stop_token stop)
		{
			using Clock = ProgressProbe::Clock;
			std::array<ProgressProbe, 3> probes;
			std::array<Executor *, 3> previousExecutors { nullptr, nullptr, nullptr };
			std::array<std::optional<QueueHealth>, 4> previous {};
			std::array<Clock::time_point, 4> changed {};
			auto last = Clock::now ();
			while (!stop.stop_requested ())
			{
				if (RouterMemoryPressure ().Current () == MemoryPressure::Emergency
					|| (stream && !stream->Running ()) || (network && !network->Port (false) && !network->Port (true)))
				{
					Daemon.RequestImmediateShutdown ();
					break;
				}
				const auto now = Clock::now ();
				const std::array<Executor *, 3> executors { &i2p::transport::transports.GetService (),
					i2p::client::context.SAMExecutor (), i2p::client::context.I2CPExecutor () };
				unsigned flags = 0;
				for (size_t i = 0; i < probes.size (); ++i)
				{
					if (executors[i] != previousExecutors[i])
					{
						probes[i] = ProgressProbe { };
						previousExecutors[i] = executors[i];
					}
					if (!executors[i]) continue;
					const auto state = probes[i].Observe (now,
						[io = executors[i]] (auto receipt) { boost::asio::post (*io, std::move (receipt)); });
					if (state != ProgressProbe::State::Waiting)
						flags |= 1U << (i + 8U * (static_cast<unsigned> (state) - 1U));
				}
				const auto & tunnels = i2p::tunnel::tunnels;
				const std::array current { i2p::data::netdb.GetQueueHealth (), tunnels.GetQueueHealth (),
					tunnels.GetBuildQueueHealth (), i2p::log::Logger ().GetQueueHealth () };
				auto pressure = MemoryPressure::Normal;
				bool complete = true;
				for (size_t i = 0; i < current.size (); ++i)
				{
					const auto bit = 1U << (i + 3);
					if (!current[i])
					{
						flags |= bit << 16;
						complete = false;
						continue;
					}
					pressure = std::max (pressure, MemoryPressure::Occupancy (current[i]->depth, current[i]->limit));
					if (!previous[i] || current[i]->polls != previous[i]->polls
						|| current[i]->completed != previous[i]->completed || now - last > std::chrono::seconds (6))
						changed[i] = now;
					previous[i] = current[i];
					if (!current[i]->polls && !current[i]->depth) continue;
					const auto age = now - changed[i];
					if (age >= std::chrono::seconds (30)) flags |= bit << 8;
					else if (age >= std::chrono::seconds (15)) flags |= bit;
				}
				last = now;
				RouterMemoryPressure ().Observe (pressure, complete);
				progressFlags.store (flags, std::memory_order_release);
				progressSequence.fetch_add (1, std::memory_order_release);
				for (int tick = 0; tick < 10 && !stop.stop_requested (); ++tick)
					std::this_thread::sleep_for (std::chrono::milliseconds (200));
			}
		});
		return true;
	}

	bool Daemon_Singleton::stop ()
	{
		Events ().Record (RouterEvents::Kind::Stop, 1, 0);
		if (d->progress.joinable ())
		{
			d->progress.request_stop ();
			d->progress.join ();
		}
		if (d->trafficArchive.joinable ())
		{
			d->trafficArchive.request_stop ();
			d->trafficArchive.join ();
		}
		progressFlags.store (0, std::memory_order_release);
		progressSequence.store (0, std::memory_order_release);
		LogPrint (eLogInfo, "Daemon: Shutting down");
		// These two own threads and read router state, so they must stop
		// before the subsystems they observe are torn down.
#if !defined(__ANDROID__)
		if (d->tuiServer)
		{
			LogPrint (eLogInfo, "Daemon: Stopping TUI IPC");
			d->tuiServer->Stop ();
			d->tuiServer = nullptr;
		}
#endif
		// No IPC thread can submit after the server above has been joined.
		i2p::tui::StopAdminCommandQueue ();
		i2p::tui::SetI2PControlStatusProvider (nullptr);
		i2p::tui::SetSybilProviders (nullptr, nullptr);
		{
			std::lock_guard lock (d->sybilMutex);
			if (d->sybilService)
			{
				d->sybilService->Stop ();
				d->sybilService.reset ();
			}
		}
		{
			std::lock_guard lock (d->i2pControlMutex);
			if (d->m_I2PControlService)
			{
				LogPrint (eLogInfo, "Daemon: Stopping I2PControl");
				d->m_I2PControlService->Stop ();
				d->m_I2PControlService.reset ();
			}
		}

		// UPnP and NTP read router state from their own threads, so stop them
		// before the router context and its io_service are torn down.
		if (d->UPnP)
		{
			d->UPnP->Stop ();
			d->UPnP = nullptr;
		}

		if (d->m_NTPSync)
		{
			d->m_NTPSync->Stop ();
			d->m_NTPSync = nullptr;
		}

		LogPrint (eLogInfo, "Daemon: Stopping Client");
		i2p::client::context.Stop ();
		i2p::data::GetLeaseAccess ().Clear ();
		LogPrint (eLogInfo, "Daemon: Stopping Router context");
		i2p::context.Stop ();
		LogPrint (eLogInfo, "Daemon: Stopping Tunnels");
		i2p::tunnel::tunnels.Stop ();

		LogPrint (eLogInfo, "Daemon: Stopping Transports");
		i2p::transport::transports.Stop ();
		LogPrint (eLogInfo, "Daemon: Stopping NetDB");
		i2p::data::netdb.Stop ();
		const bool persisted = i2p::context.DrainPersistence ();
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		// Revoke artifact authority before the worker that owns it is stopped
		// and before the data directory is torn down. A write that arrives
		// after this point fails closed instead of reaching a dying channel.
		i2p::data::ClearArtifactStorage ();
		if (d->dataStorage)
		{
			d->dataStorage->Stop ();
			d->dataStorage.reset ();
		}
		if (d->routerStorage)
		{
			i2p::data::InstallRouterPersistenceWriter ([] (auto, auto) { return false; });
			i2p::data::InstallRouterPersistenceReader ([] (auto, auto) { return std::nullopt; });
			d->routerStorage->Stop ();
		}
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		StopPrivsepWorkers ();
#endif
		i2p::crypto::TerminateCrypto ();
		// Keep the worker and its monitor alive while the logger drains the
		// queue. StopPrivsepLogWorker then joins the monitor before sending
		// the graceful shutdown to the worker.
		i2p::log::Logger ().Stop ();
		i2p::log::Logger ().SetSink (nullptr);
#if !defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->privsepLog) StopPrivsepLogWorker ();
#elif defined(_WIN32) && !defined(I2PD_NO_PRIVSEP)
		if (d->windowsLog)
		{
			d->windowsLog->Stop ();
			d->windowsLog.reset ();
		}
#endif
		d->directoryLock.reset ();
		return persisted;
	}

	static void ShowUptime (std::stringstream & s, int seconds)
	{
		int num;

		if ((num = seconds / 86400) > 0)
		{
			s << num << " days, ";
			seconds -= num * 86400;
		}
		if ((num = seconds / 3600) > 0)
		{
			s << num << " hours, ";
			seconds -= num * 3600;
		}
		if ((num = seconds / 60) > 0)
		{
			s << num << " min, ";
			seconds -= num * 60;
		}
		s << seconds << " seconds\n";
	}

	static void ShowTransfered (std::stringstream & s, size_t transfer)
	{
		auto bytes = transfer & 0x03ff;
		transfer >>= 10;
		auto kbytes = transfer & 0x03ff;
		transfer >>= 10;
		auto mbytes = transfer & 0x03ff;
		transfer >>= 10;
		auto gbytes = transfer;

		if (gbytes) s << gbytes << " GB, ";
		if (mbytes) s << mbytes << " MB, ";
		if (kbytes) s << kbytes << " KB, ";
		s << bytes << " Bytes\n";
	}

	static void ShowNetworkStatus (std::stringstream & s, RouterStatus status, bool testing, RouterError error)
	{
		switch (status)
		{
		case eRouterStatusOK: s << "OK"; break;
		case eRouterStatusFirewalled: s << "FW"; break;
		case eRouterStatusUnknown: s << "Unk"; break;
		case eRouterStatusProxy: s << "Proxy"; break;
		case eRouterStatusMesh: s << "Mesh"; break;
		case eRouterStatusStan: s << "Stan"; break;
		default: s << "Unk";
		};
		if (testing) s << " (Test)";
		if (error != eRouterErrorNone)
		{
			switch (error)
			{
			case eRouterErrorClockSkew: s << " - " << tr ("Clock skew"); break;
			case eRouterErrorOffline: s << " - " << tr ("Offline"); break;
			case eRouterErrorSymmetricNAT: s << " - " << tr ("Symmetric NAT"); break;
			case eRouterErrorFullConeNAT: s << " - " << tr ("Full cone NAT"); break;
			case eRouterErrorNoDescriptors: s << " - " << tr ("No Descriptors"); break;
			default:;
			}
		}
	}

	void PrintMainWindowText (std::stringstream & s)
	{
		s << "\n";
		s << "Status: ";
		ShowNetworkStatus (s, i2p::context.GetStatus (), i2p::context.GetTesting (), i2p::context.GetError ());
		if (i2p::context.SupportsV6 ())
		{
			s << " / ";
			ShowNetworkStatus (
				s, i2p::context.GetStatusV6 (), i2p::context.GetTestingV6 (), i2p::context.GetErrorV6 ());
		}
		s << "; ";
		s << "Caps: " << i2p::context.GetRouterInfoProperty ("caps") << "; ";
		s << "Success Rate: " << i2p::tunnel::tunnels.GetTunnelCreationSuccessRate () << "%\n";
		s << "Uptime: ";
		ShowUptime (s, i2p::context.GetUptime ());
		auto gracefulTimeLeft = Daemon.GetGracefulShutdownInterval ();
		if (gracefulTimeLeft > 0)
		{
			s << "Graceful shutdown, time left: ";
			ShowUptime (s, gracefulTimeLeft);
		}
		else
			s << "\n";
		s << "Inbound: " << i2p::transport::transports.GetInBandwidth () / 1024 << " KiB/s; ";
		s << "Outbound: " << i2p::transport::transports.GetOutBandwidth () / 1024 << " KiB/s\n";
		s << "Received: ";
		ShowTransfered (s, i2p::transport::transports.GetTotalReceivedBytes ());
		s << "Sent: ";
		ShowTransfered (s, i2p::transport::transports.GetTotalSentBytes ());
		s << "\n";
		s << "Routers: " << i2p::data::netdb.GetNumRouters () << "; ";
		s << "Floodfills: " << i2p::data::netdb.GetNumFloodfills () << "; ";
		s << "LeaseSets: " << i2p::data::netdb.GetNumLeaseSets () << "\n";
		s << "Tunnels: ";
		s << "In: " << i2p::tunnel::tunnels.CountInboundTunnels () << "; ";
		s << "Out: " << i2p::tunnel::tunnels.CountOutboundTunnels () << "; ";
		s << "Transit: " << i2p::tunnel::tunnels.CountTransitTunnels () << "\n";
		s << "\n";
	}
}
}
