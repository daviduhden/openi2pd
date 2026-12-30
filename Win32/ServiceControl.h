/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Windows service control handoff.
 */

#ifndef OPENI2PD_WIN32_SERVICE_CONTROL_H
#define OPENI2PD_WIN32_SERVICE_CONTROL_H

#include <atomic>
#include <cstdint>

namespace i2p::win32
{
/// Only the owning host thread drains the router. A configured control
/// service can fail inside start() and call the virtual stop() itself.
/// A later rollback must preserve that result, even if teardown threw.
class HostShutdown final
{
public:
	template <typename Drain> bool Stop (Drain && drain)
	{
		if (!m_Started)
		{
			m_Started = true;
			m_Clean = drain ();
		}
		return m_Clean;
	}

private:
	bool m_Started = false;
	bool m_Clean = false;
};

/// Keep service state on ServiceMain. The control dispatcher only
/// publishes requests. Pause and resume describe a desired state, so
/// the last one wins. A terminal request cannot be superseded.
class ServiceControl final
{
public:
	enum class Request : std::uint8_t { None, Pause, Resume, Stop, Shutdown };

	bool Post (Request request) noexcept
	{
		if (request == Request::None) return false;
		auto current = m_Pending.load (std::memory_order_relaxed);
		while (!Terminal (current))
			if (m_Pending.compare_exchange_weak (current, request, std::memory_order_release,
					std::memory_order_relaxed))
				return true;
		return false;
	}

	/// Recheck after OnStart. Preserve pending pause/resume for Monitor.
	bool CanRun (bool running) const noexcept
	{
		return running && !Terminal (m_Pending.load (std::memory_order_acquire));
	}

	/// An internal stop (health monitor or authorized IPC) also retires
	/// the dispatcher slot. ServiceMain must leave its loop after the
	/// first terminal result and drain the daemon exactly once.
	Request Next (bool running) noexcept
	{
		if (!running) Post (Request::Stop);
		auto current = m_Pending.load (std::memory_order_acquire);
		while (!Terminal (current) && current != Request::None)
			if (m_Pending.compare_exchange_weak (current, Request::None, std::memory_order_acq_rel,
					std::memory_order_acquire))
				break;
		return current;
	}

	static constexpr bool Terminal (Request request) noexcept
	{
		return request == Request::Stop || request == Request::Shutdown;
	}

private:
	std::atomic<Request> m_Pending { Request::None };
};
}

#endif
