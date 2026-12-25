/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SybilService.
 *
 * Owns the bounded background Sybil analysis schedule and the
 * single-flight manual trigger. Scoring itself stays in the pure
 * SybilAnalysis module; callbacks supply snapshots and optional
 * hash-only blocking without touching persisted operator state.
 *
 */

#ifndef SYBIL_SERVICE_H__
#define SYBIL_SERVICE_H__

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

#include "SybilAnalysis.h"

namespace i2p
{
namespace daemon
{
	struct SybilServiceConfig
	{
		bool enabled = false;
		uint64_t intervalMs = 24ULL * 60 * 60 * 1000;
		uint64_t initialDelayMs = 15ULL * 1000;
		uint64_t minUptimeMs = 75ULL * 60 * 1000;
		bool includeAll = false;
		bool enableBlocking = false;
		double threshold = i2p::data::SYBIL_DEFAULT_BLOCK_THRESHOLD;
		uint64_t blockMs = 7ULL * 24 * 60 * 60 * 1000;
	};

	struct SybilServiceStatus
	{
		bool enabled = false;
		bool running = false;
		bool haveReport = false;
		bool lastRunSuccess = false;
		bool enableBlocking = false;
		uint64_t generation = 0;
		uint64_t lastRunTimeMs = 0;
		uint64_t nextRunInMs = 0;
		size_t entryCount = 0;
		size_t overThresholdCount = 0;
	};

	enum class SybilRunResult : uint8_t
	{
		Started = 0,
		AlreadyRunning,
		Disabled,
		Stopped,
		Failed
	};

	/// Runs the pure analyzer on a worker thread. The callback must be
	/// self-contained and must not access daemon state after Stop()
	/// joins the worker. Returning nullopt reports a failed run.
	using SybilAnalyzerFunction
		= std::function<std::optional<i2p::data::SybilReport> (bool includeAll)>;

	/// Applies optional hash-only bans for report entries at or above
	/// the report threshold. It must not write operator blocklists or
	/// resolve hostnames. Called only while the service is running.
	using SybilBlockFunction
		= std::function<void (const i2p::data::SybilReport &, uint64_t nowMs, uint64_t blockMs)>;

	class SybilService
	{
	public:
		explicit SybilService (SybilAnalyzerFunction analyzer,
			SybilBlockFunction blocker = {});
		~SybilService ();

		SybilService (const SybilService &) = delete;
		SybilService & operator= (const SybilService &) = delete;

		/// Stop any previous generation, publish the new configuration
		/// and start the worker when enabled. `uptimeMs` is used only to
		/// apply the Java minimum-uptime delay; `nowMs` is accepted for
		/// diagnostics and testability.
		void Start (const SybilServiceConfig & config, uint64_t uptimeMs,
			uint64_t nowMs);
		/// Request worker termination and join it. Idempotent.
		void Stop ();

		/// Queue one manual run. Returns Started only when the worker is
		/// enabled and idle; a second request is AlreadyRunning.
		SybilRunResult RequestRun (std::optional<bool> includeAll = std::nullopt);

		SybilServiceStatus GetStatus () const;
		std::optional<i2p::data::SybilReport> GetReport () const;

		static uint64_t ClampIntervalMs (uint64_t requestedMs);
		static uint64_t ClampBlockMs (uint64_t requestedMs);
		static uint64_t ComputeInitialDelayMs (const SybilServiceConfig & config,
			uint64_t uptimeMs);

	private:
		void Run ();
		static uint64_t NowMilliseconds ();

	private:
		SybilAnalyzerFunction m_Analyze;
		SybilBlockFunction m_Block;
		mutable std::mutex m_Mutex;
		std::condition_variable m_Condition;
		std::jthread m_Thread;
		SybilServiceConfig m_Config;
		std::optional<i2p::data::SybilReport> m_Report;
		std::chrono::steady_clock::time_point m_NextRun {};
		uint64_t m_LastRunTimeMs = 0;
		uint64_t m_Generation = 0;
		bool m_Stopped = true;
		bool m_Running = false;
		bool m_ManualPending = false;
		bool m_ManualIncludeAll = false;
		bool m_LastRunSuccess = false;
	};
}
}

#endif
