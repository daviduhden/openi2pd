/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: one-use restart contract with the service manager.
 */
#ifndef I2PD_SUPERVISED_RESTART_H
#define I2PD_SUPERVISED_RESTART_H

#include <atomic>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace i2p::util
{
	/// The generation is public correlation data. The local service
	/// channel independently authenticates the operator.
	class SupervisedRestart
	{
	public:
		static constexpr int ExitStatus = 75;
		enum class State { Disabled, Starting, Ready, Pending, Drained, Stopped };

		static bool ValidGeneration (std::string_view text)
		{
			if (text.empty () || (text.front () == '0' && text.size () > 1)) return false;
			uint64_t value = 0;
			auto result = std::from_chars (text.data (), text.data () + text.size (), value);
			return result.ec == std::errc {} && result.ptr == text.data () + text.size ();
		}

		static bool SystemdContract (bool foregroundService, bool directChild,
			std::string_view mode, std::string_view invocation)
		{
			return foregroundService && directChild && mode == "systemd-v1" && invocation.size () == 32
				&& invocation.find_first_not_of ("0123456789abcdef") == invocation.npos
				&& invocation.find_first_not_of ('0') != invocation.npos;
		}

		/// Called once before any control reader is started. The caller
		/// checks the supervisor contract and owns random generation.
		void Enable (uint64_t generation)
		{
			m_Generation = std::to_string (generation);
			m_State.store (State::Starting);
		}

		/// Publish the generation only after service startup and PID
		/// lock transfer. A concurrent stop cannot be undone.
		void PublishReady () noexcept
		{
			State starting = State::Starting;
			m_State.compare_exchange_strong (starting, State::Ready);
		}

		State Get () const noexcept { return m_State.load (); }
		std::string_view Generation () const noexcept { return m_Generation; }

		/// The drain owner serializes Arm, Cancel and Drained with
		/// countdown changes. Stop independently wins any race.
		bool Arm (std::string_view generation)
		{
			State ready = State::Ready;
			return generation == m_Generation && m_State.compare_exchange_strong (ready, State::Pending);
		}

		void Cancel () noexcept
		{
			State pending = State::Pending;
			m_State.compare_exchange_strong (pending, State::Ready);
		}
		void Drained () noexcept
		{
			State pending = State::Pending;
			m_State.compare_exchange_strong (pending, State::Drained);
		}
		void Stop () noexcept { m_State.store (State::Stopped); }

		/// Only after ordered shutdown. Never repeat a failed launch.
		bool Consume (bool clean) noexcept
		{
			return m_State.exchange (State::Stopped) == State::Drained && clean;
		}

	private:
		std::string m_Generation;
		std::atomic<State> m_State { State::Disabled };
	};

	inline SupervisedRestart & RestartPolicy ()
	{
		static SupervisedRestart policy;
		return policy;
	}
}
#endif
