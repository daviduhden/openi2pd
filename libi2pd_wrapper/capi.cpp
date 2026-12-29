/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: capi.
 *
 * The host owns the process. Do not let C++ exceptions unwind through
 * C or Go frames, or let concurrent callers replace a live router.
 *
 */

#include <atomic>
#include "../libi2pd/RouterAPI.h"
#include "capi.h"

namespace
{
	enum class Phase
	{
		Idle,
		Ready,
		Running,
		NeedsStop
	};

	std::atomic_flag busy = ATOMIC_FLAG_INIT;
	Phase phase = Phase::Idle;

	// A callback may reenter the binding during teardown. Refuse concurrent
	// calls instead of waiting for an operation that may be joining its caller.
	template <typename Action>
	int Apply (Action action) noexcept
	{
		if (busy.test_and_set (std::memory_order_acquire)) return 0;
		bool success = false;
		try
		{
			success = action ();
		}
		catch (...)
		{
			// A diagnostic from a dependency may contain host arguments.
		}
		busy.clear (std::memory_order_release);
		return success ? 1 : 0;
	}
}

extern "C"
{
	int C_TryInitI2P (int argc, char * argv[], const char * appName)
	{
		return Apply ([=] {
			if (phase != Phase::Idle) return false;
			i2p::api::InitI2P (argc, argv, appName);
			phase = Phase::Ready;
			return true;
		});
	}

	int C_TryTerminateI2P ()
	{
		return Apply ([] {
			if (phase != Phase::Ready) return false;
			i2p::api::TerminateI2P ();
			phase = Phase::Idle;
			return true;
		});
	}

	int C_TryStartI2P ()
	{
		return Apply ([] {
			if (phase != Phase::Ready) return false;
			// An exceptional rollback may itself fail. Require a completed
			// stop before the caller can release crypto in that case.
			phase = Phase::NeedsStop;
			const bool started = i2p::api::TryStartI2P ();
			phase = started ? Phase::Running : Phase::Ready;
			return started;
		});
	}

	int C_TryStopI2P ()
	{
		return Apply ([] {
			if (phase != Phase::Running && phase != Phase::NeedsStop) return false;
			phase = Phase::NeedsStop;
			i2p::api::StopI2P ();
			phase = Phase::Ready;
			return true;
		});
	}

	int C_TryRunPeerTest ()
	{
		return Apply ([] {
			if (phase != Phase::Running) return false;
			i2p::api::RunPeerTest ();
			return true;
		});
	}

	void C_InitI2P (int argc, char * argv[], const char * appName) { C_TryInitI2P (argc, argv, appName); }
	void C_TerminateI2P () { C_TryTerminateI2P (); }
	void C_StartI2P () { C_TryStartI2P (); }
	void C_StopI2P () { C_TryStopI2P (); }
	void C_RunPeerTest () { C_TryRunPeerTest (); }
}
