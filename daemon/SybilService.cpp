/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilService.
 *
 * Implements the bounded schedule, single-flight manual trigger and
 * stop/join lifecycle for Sybil analysis. All scoring and snapshot
 * parsing stays in the supplied callbacks and SybilAnalysis.
 *
 */

#include <algorithm>
#include <chrono>
#include <exception>
#include <limits>
#include <utility>

#include "Log.h"
#include "SybilService.h"

namespace i2p
{
namespace daemon
{
	namespace
	{
		constexpr uint64_t MIN_INTERVAL_MS = 60ULL * 60 * 1000;
		constexpr uint64_t MAX_BLOCK_MS = 720ULL * 60 * 60 * 1000;

		uint64_t SaturatingAdd (uint64_t left, uint64_t right)
		{
			const uint64_t maximum = std::numeric_limits<uint64_t>::max ();
			return left > maximum - right ? maximum : left + right;
		}
	}

	uint64_t SybilService::NowMilliseconds ()
	{
		return static_cast<uint64_t> (
			std::chrono::duration_cast<std::chrono::milliseconds> (
				std::chrono::system_clock::now ().time_since_epoch ())
				.count ());
	}

	uint64_t SybilService::ClampIntervalMs (uint64_t requestedMs)
	{
		// Frequency 0 disables scheduled work at the configuration
		// boundary; a nonzero enabled interval is raised to one hour.
		if (!requestedMs) return 0;
		return std::max (requestedMs, MIN_INTERVAL_MS);
	}

	uint64_t SybilService::ClampBlockMs (uint64_t requestedMs)
	{
		return std::clamp<uint64_t> (requestedMs, 60ULL * 1000, MAX_BLOCK_MS);
	}

	uint64_t SybilService::ComputeInitialDelayMs (const SybilServiceConfig & config,
		uint64_t uptimeMs)
	{
		const uint64_t uptimeDelay
			= config.minUptimeMs > uptimeMs ? config.minUptimeMs - uptimeMs : 0;
		return std::max (config.initialDelayMs, uptimeDelay);
	}

	uint64_t SybilService::ComputeScheduledDelayMs (const SybilServiceConfig & config,
		uint64_t uptimeMs, uint64_t nowMs)
	{
		const uint64_t baseDelay = ComputeInitialDelayMs (config, uptimeMs);
		if (!config.persistReports || !config.latestPersistedReportMs
			|| !config.intervalMs)
			return baseDelay;
		// Resume the persisted cadence at latest + interval instead of
		// restarting a full interval from process start.
		const uint64_t nextRun = SaturatingAdd (
			config.latestPersistedReportMs, config.intervalMs);
		if (nextRun <= nowMs) return baseDelay;
		return std::max (baseDelay, nextRun - nowMs);
	}

	uint64_t SybilService::ComputeInitialDelayMs (const SybilServiceConfig & config,
		uint64_t uptimeMs, uint64_t nowMs)
	{
		return ComputeScheduledDelayMs (config, uptimeMs, nowMs);
	}

	SybilService::SybilService (SybilAnalyzerFunction analyzer,
		SybilBlockFunction blocker,
		SybilReportPersistFunction reportPersist,
		SybilBlocklistPersistFunction blocklistPersist)
		: m_Analyze (std::move (analyzer))
		, m_Block (std::move (blocker))
		, m_PersistReport (std::move (reportPersist))
		, m_PersistBlocklist (std::move (blocklistPersist))
	{
	}

	SybilService::~SybilService ()
	{
		Stop ();
	}

	void SybilService::Start (const SybilServiceConfig & config, uint64_t uptimeMs,
		uint64_t nowMs)
	{
		Stop ();
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_Config = config;
		m_Config.intervalMs = ClampIntervalMs (m_Config.intervalMs);
		m_Config.blockMs = ClampBlockMs (m_Config.blockMs);
		m_Config.enabled = m_Config.enabled && m_Config.intervalMs != 0 && !!m_Analyze;
		m_Report.reset ();
		m_LastRunTimeMs = 0;
		m_Generation = 0;
		m_LastRunSuccess = false;
		m_ManualPending = false;
		m_ManualIncludeAll = false;
		m_Running = false;
		m_Stopped = !m_Config.enabled;
		if (!m_Config.enabled) return;
		const auto delay = ComputeInitialDelayMs (m_Config, uptimeMs, nowMs);
		m_NextRun = std::chrono::steady_clock::now ()
			+ std::chrono::milliseconds (delay);
		m_Thread = std::jthread ([this] () { Run (); });
	}

	void SybilService::Stop ()
	{
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_Stopped = true;
			m_Config.enabled = false;
			m_ManualPending = false;
			m_Condition.notify_all ();
		}
		if (m_Thread.joinable ())
		{
			if (m_Thread.get_id () == std::this_thread::get_id ())
			{
				// The worker must never join itself; the owner joins from
				// the daemon lifecycle thread after requesting stop.
				return;
			}
			m_Thread.join ();
		}
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_Running = false;
		m_Report.reset ();
	}

	bool SybilService::IsStopped () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Stopped;
	}

	SybilRunResult SybilService::RequestRun (std::optional<bool> includeAll)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (m_Stopped || !m_Config.enabled) return SybilRunResult::Disabled;
		if (!m_Analyze) return SybilRunResult::Failed;
		if (m_Running || m_ManualPending) return SybilRunResult::AlreadyRunning;
		m_ManualPending = true;
		m_ManualIncludeAll = includeAll.value_or (m_Config.includeAll);
		m_Condition.notify_all ();
		return SybilRunResult::Started;
	}

	SybilServiceStatus SybilService::GetStatus () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		SybilServiceStatus status;
		status.enabled = m_Config.enabled && !m_Stopped;
		status.running = m_Running || m_ManualPending;
		status.haveReport = m_Report.has_value ();
		status.lastRunSuccess = m_LastRunSuccess;
		status.enableBlocking = m_Config.enableBlocking;
		status.generation = m_Generation;
		status.lastRunTimeMs = m_LastRunTimeMs;
		if (status.enabled && !m_Running)
		{
			const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (
				m_NextRun - std::chrono::steady_clock::now ())
									   .count ();
			if (remaining > 0) status.nextRunInMs = static_cast<uint64_t> (remaining);
		}
		if (m_Report)
		{
			status.entryCount = m_Report->entries.size ();
			status.overThresholdCount = m_Report->overThresholdCount;
		}
		return status;
	}

	std::optional<i2p::data::SybilReport> SybilService::GetReport () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Report;
	}

	void SybilService::Run ()
	{
		while (true)
		{
			bool manual = false;
			bool includeAll = false;
			bool scheduled = false;
			{
				std::unique_lock<std::mutex> lock (m_Mutex);
				m_Condition.wait_until (lock, m_NextRun, [this] () {
					return m_Stopped || m_ManualPending
						|| std::chrono::steady_clock::now () >= m_NextRun;
				});
				if (m_Stopped) break;
				if (m_ManualPending)
				{
					m_ManualPending = false;
					manual = true;
					includeAll = m_ManualIncludeAll;
				}
				else
				{
					scheduled = true;
					includeAll = m_Config.includeAll;
				}
				m_Running = true;
			}

			uint64_t nowMs = NowMilliseconds ();
			std::optional<i2p::data::SybilReport> report;
			try
			{
				if (m_Analyze) report = m_Analyze (includeAll);
			}
			catch (const std::exception &)
			{
				LogPrint (eLogWarning, "Sybil: Analysis callback failed");
			}
			catch (...)
			{
				LogPrint (eLogWarning, "Sybil: Analysis callback failed");
			}

			bool applyBlocking = false;
			uint64_t blockMs = 0;
			{
				std::lock_guard<std::mutex> lock (m_Mutex);
				// Do not start blocking after Stop().
				if (!m_Stopped && report && m_Config.enableBlocking && m_Block)
				{
					applyBlocking = true;
					blockMs = m_Config.blockMs;
				}
			}
			bool blockingSucceeded = !applyBlocking;
			if (applyBlocking && !IsStopped ())
			{
				try
				{
					m_Block (*report, nowMs, blockMs);
					blockingSucceeded = true;
				}
				catch (...)
				{
					LogPrint (eLogWarning, "Sybil: Blocking callback failed");
				}
			}
			if (applyBlocking && report && blockingSucceeded
				&& m_PersistBlocklist && !IsStopped ())
			{
				try
				{
					m_PersistBlocklist (*report, nowMs, blockMs);
				}
				catch (...)
				{
					LogPrint (eLogWarning, "Sybil: Blocklist persistence failed");
				}
			}
			if (report && m_PersistReport && !IsStopped ())
			{
				try
				{
					m_PersistReport (*report);
				}
				catch (...)
				{
					LogPrint (eLogWarning, "Sybil: Report persistence failed");
				}
			}
			{
				std::unique_lock<std::mutex> lock (m_Mutex);
				if (m_Stopped) break;
				m_Running = false;
				if (report)
				{
					m_Report = *report;
					m_LastRunSuccess = true;
				}
				else
					m_LastRunSuccess = false;
				++m_Generation;
				m_LastRunTimeMs = nowMs;
				// Manual and scheduled runs both restart the cadence from
				// completion so a long analysis cannot immediately rearm.
				if (scheduled || manual)
					m_NextRun = std::chrono::steady_clock::now ()
						+ std::chrono::milliseconds (m_Config.intervalMs);
				m_Condition.notify_all ();
			}
		}
	}
}
}
